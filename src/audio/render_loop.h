// render_loop.h — 流式渲染主循环（2026-10-22 从 rtaweb.cpp play_one 抽出）
//
// 为什么抽成头文件：本轮事故（VM 上独占流 GetCurrentPadding 恒满 → 200 次超时
// 静默 break → END pos=0 error=""）的回归测试必须能用 mock sink 真跑这段循环，
// 而 rtaweb.cpp 是带 main 的可执行目标，测试没法链接。抽到头文件后 rtaweb 与
// tests/test_renderfail.cpp 共用同一份实现（铁律 3：测试要测真东西，不测拷贝）。
//
// 迁移原则：循环体逐行照搬，仅把外部引用（ps.* / RQ / g_dbg* / in.* / play_log / dlog）
// 换成 RenderHost 的指针/钩子；唯一的逻辑增量为超时 break 前的 RENDERFAIL 遥测。
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#include "wav.h"        // rta::audio::AudioBuffer
#include "dsp/dop.h"    // ★ F18：DoP 补齐必须用合法 marker（0x05/0xFA），不能补 PCM 零
#include "playback_segment.h"

namespace rta::render {

// ---------------- 输出后端接口（原 rtaweb.cpp OutSink，原样迁出）----------------
// 播放线程只认这一层。WASAPI / 共享 / Null / NAA（RTANet）都是它的实现，
// 这样"取块 → 写一个周期 → 暂停 → 跳转"那套逻辑不必为每个后端复制一遍。
// open 的参数收拢为 SinkOpenOpts：PlayParams 属于 rtaweb，接口层只消费其中
// 与设备相关的三个字段（mock sink 也无须知道完整播放参数）。
struct SinkOpenOpts {
    std::string device;      // WASAPI 端点 id / ASIO 驱动名或 CLSID（空 = 默认）
    std::string naaHost;     // NAA 端点 host:port
    int bufferMs = 100;      // 缓冲毫秒
};
struct OutSink {
    virtual ~OutSink() = default;
    virtual bool   open(const SinkOpenOpts& opts, uint32_t rate, int ch, int bits) = 0;
    virtual bool   start() = 0;
    virtual size_t buffer_frames() const = 0;
    virtual void   set_live_gain_db(double) {}
    // 返回 true = 真的等到了设备事件（超时/共享模式返回 false）。
    // 2026-10-24 C2：返回值只用于 STAT 的 ev/evint 遥测，调用方可以忽略（旧实现是 void）。
    virtual bool   wait_event(int) { return false; }
    virtual long long last_pad() const { return 0; }
    virtual size_t write_one_period(const int32_t* pcm, size_t frames) = 0;
    // WASAPI 用它把设备缓冲补满；其它后端默认退回 write_one_period。
    virtual size_t write_available(const int32_t* pcm, size_t frames) { return write_one_period(pcm, frames); }
    // 后端自己观测到的「实际写出峰值」（float 域，0..1）。默认 0 = 该后端不报。
    // 为什么需要它：管线侧的 peak 是位深域读数，一旦换算与实际写出不一致，
    // 内部所有判据都会显示正常（2026-10-23 共享路径 −48 dB 就是这么被藏住的）。
    virtual double out_peak() const { return 0.0; }
    virtual void   pause() {}
    virtual void   resume() {}
    // USB WASAPI drivers can lose their packet/clock state across Stop/Start.
    // These sinks stay started and receive digital silence while the content
    // cursor is frozen. Stop/close still releases the device normally.
    virtual bool   keep_clock_on_pause() const { return false; }
    // Called only after the final content frame was accepted. Backends with a
    // hardware ring override this to wait for real playback completion.
    virtual bool   drain(int bufferMs, const std::atomic<bool>* stop = nullptr) {
        int remaining=std::max(10,bufferMs);
        while(remaining>0&&!(stop&&stop->load())){const int ms=std::min(remaining,10);Sleep((DWORD)ms);remaining-=ms;}
        return true;
    }
    virtual void   close() {}
    virtual const std::string& last_error() const = 0;
    virtual bool fatal_error() const {return false;}
    // RENDERFAIL 遥测：最近一次 GetBuffer 的 HRESULT（-999 = 从未调过）。
    // 各后端按需覆盖；mock sink 可以返回固定值。
    virtual long long last_gb_hr() const { return -999; }
    // 「写不进去」的成因分解（2026-10-22 反馈 20261022-02）：w0 是个混在一起的数，
    // 分不清「设备缓冲恒满」和「我们喂不上」。默认返回 -1 = 后端不支持该统计。
    virtual long long zero_pad_full() const { return -1; }   // ① 设备缓冲满
    virtual long long zero_starved()  const { return -1; }   // ② 供料不足一个周期
    // ③ 其它（含「有空间但不足一个周期 → 整周期量化归零」）。
    // 1.3.15 真机日志里 DC-Elite 的 w0=471 而 zp=84、zs=0，差的 387 次全在这个桶里，
    // 但 STAT 从来没打印它 —— 看起来像「未归因」。补上它，zp+zs+zo 才能闭合到 w0。
    virtual long long zero_other()    const { return -1; }
    virtual std::string zero_reason() const { return "-"; }  // 最近一次成因

    // ---------------- C2 遥测（2026-10-24 N300 欠载；纯观测，全部带默认值）----------------
    // 为什么默认 -1 / "-" / false：Null / NAA / ASIO 等后端不参与这些统计，UTF-8 打印 "-1" 即
    // 「该后端不报」。渲染循环侧的 dry/dryms/ev/evint/prod 是 STAT 的权威来源（见 §6.3），
    // 这里的同名访问器留给「后端自己在更底层计数」的场景（当前 WASAPI 不覆盖）。
    virtual long long device_period_frames() const { return -1; }        // per：设备周期帧数
    virtual long long dry_events() const { return -1; }                  // dry
    virtual long long dry_ms() const { return -1; }                      // dryms
    virtual long long event_interval_median_ms() const { return -1; }    // evint
    virtual long long prod_stall_max_ms() const { return -1; }           // prod
    // 独占初始化配方（真实毫秒数，不是写死的 "100ms" 文案）与是否走了对齐重试。
    virtual std::string init_recipe() const { return "-"; }
    virtual bool        realigned() const { return false; }

    // ---------------- C3 端点消失（N300 96k 掉 USB）----------------
    // 默认 true：Null / NAA / ASIO 与 WASAPI 端点枚举无关，不参与该判据。
    // WASAPI 独占实现按「端点是否仍在 DEVICE_STATE_ACTIVE」回答（内部自带 ≥0.5s 缓存，
    // 因为端点消失时 EnumAudioEndpoints 可能要几毫秒）。
    virtual bool endpoint_alive() const { return true; }

    // ---------------- C2 写失败明细（WFAIL 前 200 条）----------------
    // pad/room/per/avail/toWrite 是 write_available 量化【之后】的现场数字，
    // gbHr 是最近一次 IAudioRenderClient::GetBuffer 的 HRESULT（-999 = 从未调过）。
    struct WriteAttempt {
        long long pad = -1, room = -1, per = -1, avail = -1, toWrite = -1, gbHr = -999;
    };
    // 返回 false = 该后端不报（WFAIL 行会省略这些字段）。
    virtual bool last_write_attempt(WriteAttempt& out) const { (void)out; return false; }
};

// ---------------- 生产者/消费者队列（原 play_one 局部 RenderQ，原样迁出）----------------
struct RenderQ {
    std::mutex mtx;
    std::condition_variable cv;
    std::deque<std::pair<rta::audio::AudioBuffer, uint64_t>> q;
    size_t cap = 8;
    bool done = false;
    bool error = false;
    std::string err;
    std::atomic<bool>     abort{false};
    std::atomic<uint64_t> epoch{1};        // 消费者每次跳转 +1
    std::atomic<long long> seekFrame{-1};  // 生产者看到就重建管线并从这里继续
    std::atomic<bool>     gpu{false};
    // Producer progress is independent of device progress. These read-only
    // diagnostics distinguish decoder/drain/logging/EOF stalls on a real sink.
    std::atomic<const char*> producerStage{"not-started"};
    std::atomic<uint64_t> eofEpoch{0};

    // A seek's position and epoch are one request. Reading the global epoch
    // after a slow pipeline/DoP reset can otherwise label old audio as new.
    // Keep the public atomic fields for existing callers/tests, but production
    // seek publication and consumption must use this paired mailbox.
    uint64_t publish_seek(long long frame) {
        uint64_t requestedEpoch;
        {
            std::lock_guard<std::mutex> lock(mtx);
            requestedEpoch=epoch.fetch_add(1)+1;
            seekFrame.store(frame);
            done=false; // A new epoch has not reached EOF, even if the old one did.
        }
        cv.notify_all();
        return requestedEpoch;
    }
    std::pair<long long,uint64_t> consume_seek() {
        std::lock_guard<std::mutex> lock(mtx);
        return {seekFrame.exchange(-1),epoch.load()};
    }
    // EOF belongs to an epoch, not to the lifetime of the decoder thread.
    // A short file can be fully produced before the first seek/loop request.
    // Keep that owner available until the renderer explicitly aborts it.
    bool wait_after_eof(uint64_t finishedEpoch) {
        std::unique_lock<std::mutex> lock(mtx);
        if(!error&&epoch.load()!=finishedEpoch&&seekFrame.load()>=0){done=false;return true;}
        done=true;eofEpoch.store(finishedEpoch);producerStage.store("eof-wait");cv.notify_all();
        cv.wait(lock,[&]{return abort.load()||error||seekFrame.load()>=0;});
        if(abort.load()||error)return false;
        done=false;return true;
    }
};

// ---------------- 渲染循环的宿主状态 ----------------
// 指针全部指向 rtaweb 侧的真实状态（PlayerState / g_dbg* / 局部 RQ），
// 测试侧则指向 mock 状态 —— 循环本身两种场景逐字节同一份代码。
struct RenderHost {
    // ---- PlayerState 子集 ----
    std::atomic<bool>*      stop     = nullptr;   // 用户停止/切歌
    std::atomic<bool>*      pauseReq = nullptr;
    std::atomic<bool>*      paused   = nullptr;
    std::atomic<double>*    seekReq  = nullptr;   // 0..1 比例，-1 = 无请求
    std::atomic<size_t>*    played   = nullptr;
    std::atomic<double>*    volDb    = nullptr;
    std::atomic<double>*    startDb  = nullptr;
    std::atomic<long long>* dbgPad   = nullptr;
    bool*                   gpuOut   = nullptr;   // Existing sink ABI. Access via atomic_ref.

    // ---- 队列 ----
    RenderQ* rq = nullptr;
    std::function<rta::audio::PlaybackSegment()> segment;

    // ---- 本次播放的形状（原 play_one 局部量）----
    uint32_t deviceRate = 0;
    int      outBits = 24;
    int      outCh   = 2;
    uint32_t inRate  = 0;
    size_t   inFrames = 0;
    size_t   totalOut = 0;

    // ---- 诊断计数（原 g_dbg* 全局）----
    std::atomic<long long>* dbgW0    = nullptr;
    std::atomic<long long>* dbgWr    = nullptr;
    std::atomic<long long>* dbgPulls = nullptr;
    std::atomic<long long>* dbgClip  = nullptr;
    std::atomic<double>*    dbgPeak  = nullptr;

    // ---- 日志钩子 ----
    std::function<void(const std::string&)> log;    // play_log
    std::function<void(const std::string&)> dlogFn; // 运行日志（跳转等）
    bool logTerminalFailure = true; // Offline callers can log here. The player writes failMsg after closing the sink.

    // ---- RENDERFAIL 归因材料（由调用方填）----
    std::string deviceLabel;        // 设备友好名
    std::string deviceIdDesc;       // 端点 id（空 = 默认端点）
    bool fallbackEligible = false;  // 独占 RENDERFAIL 时是否允许自动回退共享
    bool dop = false;               // DoP/DSD 输出（不能回退共享）
    bool volumeInPipeline = false;  // PCM gain already precedes its final quantizer; never apply it again in the sink.
    bool onShared = false;          // 当前已是共享后端（第二次尝试失败时的文案分支）

    // ---- 吞吐率判据（2026-10-22 用户真机反馈 20261022-02）----
    // 旧判据「连续 200 次写不进去」有个真实盲区：只要设备【偶尔】接受一次数据，
    // timeouts 就被清零，永远攒不到 200 ⟹ 永不归因、永不回退、也不报错，
    // 而听感是每 ~257ms 一次「啵」（实测 96k/100ms 缓冲：246 次尝试只成功 41 次，
    // w0 恰为 wr 的 5 倍，吞吐仅 0.39 —— 4.1s 音频 / 10.55s 墙钟；41 次成功 × 9600 帧
    // = 393600 帧 = 4.1s@96k，与 STAT 的 pos=4.1 吻合；10.55s / 41 = 257ms ≈ 3.9 次/秒。
    // 注意「83%」是【写入失败率】（205/246），不是吞吐 —— 失败率与吞吐率量纲不同、
    // 不可混用，这正是判据必须用「帧/秒 ÷ deviceRate」而不是「写入次数比」的原因。
    // 现场见 反馈和开发\debug\20261022-02）。
    // 这里补一条与「间歇性成功」无关的判据：把【写入帧数 / 应写帧数】按窗口累计，
    // 连续份额不足达 N 秒即判 STARVING。
    //
    // nowSec 抽成钩子只为让这种形态能用虚拟时钟确定性重放（铁律 3：测真东西；
    // 现实路径 nullptr → steady_clock，行为与抽出前一致）。
    std::function<double()> nowSec;      // nullptr = steady_clock
    double starveWindowSec = 1.0;        // 统计窗口长度（秒）
    double starveRatio     = 0.90;       // 窗口内 写入帧/应写帧 低于此值 ⟹ 本窗口「不足」
    double starveSecs      = 3.0;        // 连续不足窗口的标称时长累计达此秒数 ⟹ STARVING
    bool   starveEnabled   = true;       // 供测试/特殊后端关闭

    // ---- 开播自检：设备实时能力（2026-10-24 用户真机 EDIFIER N300 96k/24 独占）----
    // 现场证据（rtaplay 跑的就是本循环）：标称 96000 Hz，墙钟 29.767s 里写循环写进
    // 1689600 帧（=176 次整周期写入），而设备只消费 1680000 帧 ⟹ 实测 56437.7 Hz
    // （标称的 59%），第 29 秒设备直接从 USB 上消失，必须重新插拔才回来；同一设备
    // 48k 正常，5 秒短测里它又能跑 91.4k（95%）——「能不能跑满」会漂，所以
    // IsFormatSupported / 驱动声明的能力都不可信，只能实测。
    //
    // 判据：流真正启动（第一次成功写入）后 rateCheckSec 秒，用
    //     实测速率 = (已写入帧数 - 设备缓冲水位 pad) / 墙钟
    // 算设备真实速率（起播时缓冲为空，这个式子就是「设备这一窗口消费了多少帧」；
    // 与现场推算 1680000 = 1689600 - 9600 的口径完全一致）。
    //   ≥ rateMinRatio × 标称 ⟹ 正常继续（实测值进 STAT 的 devrate= 与 RATECHECK 日志）；
    //   <  rateMinRatio × 标称 ⟹ 【立刻停止】不再写：设备根本追不上这个率，继续写只会
    //   让它长时间跑在带不动的工作点上；真机实测的下场就是设备掉线（比报错严重得多）。
    //
    // 只对能报出设备周期的后端生效（device_period_frames() >= 0）。不报周期的
    // Null/NAA/ASIO/mock 分不清「设备跑不动」与「我们喂不上」，硬套会把健康后端判死；
    // WASAPI 独占（WasapiSink 转发 WasapiOutput::period_frames）是唯一会掉 USB 的路径。
    // deviceGuardEnabled=false 可整体回滚到旧行为（供不可信 pad 的 mock 使用）。
    bool   deviceGuardEnabled = true;   // 开播自检 + 超时熔断的总开关
    double rateCheckSec     = 1.75;     // 自检时刻（任务要求 1.5~2.0s；取中后段降量化误差）
    double rateMinRatio     = 0.97;     // < 标称 97% ⟹ 判「跑不动」
    bool   rateTooSlow      = false;    // true = 自检判跑不动并已停止（上层可据此回退 rateAuto）
    double rateMeasured     = -1.0;     // 实测设备速率（Hz；-1 = 未测/该后端不适用）
    double rateMeasuredPct  = -1.0;     // 实测 / 标称（%）

    // ---- 超时熔断：设备停止响应（不发事件、也不消费帧）----
    // 旧判据要连续 200 次（≈4 秒）才报 RENDERFAIL。现场 29 秒里只有 21 次超时，
    // 说明「21 次」已经是坏消息；而真正死掉的流再空转 200 次只会拖长
    // 「设备已被系统踢掉」的窗口，日志里也只有一堆 WFAIL。
    // 判据：连续 hangTimeouts 次写超时（有数据却写不进去）且期间设备消费帧数【零增长】
    //       ⟹ 立即停止并报「设备停止响应」。消费有增长（设备还在放，只是慢）不归这条管，
    //       那是开播自检 / STARVING 的职责。hangMaxSec 是预算上限：超过 2 秒也不再空转。
    int    hangTimeouts     = 8;        // 连续写超时次数阈值（任务建议 8）
    double hangMaxSec       = 2.0;      // 熔断预算（秒）
    bool   deviceHang       = false;    // true = 熔断触发（与 deviceLost 区分：端点可能还在枚举里）

    // ---- P0：补料时序（2026-10-24 DC-Elite 真机 A/B）----
    // true（默认）=「先按可用空间补写 → 写不进去才等事件」，等待上限 per/2；
    // false = 旧时序「wait_event(20) → 写」。
    // 为什么是 flag 而不是环境变量：真机实测已经证明默认必须走新时序，而既有 dry 用例
    // 的 mock 时钟只在 wait_event 里推进（旧时序模型），它们需要显式关掉这个 flag
    // 才能继续表达「dry 语义」这件事；新时序另有专门用例覆盖。
    bool   fastFeed        = true;

    // ---- C1 L2 起播看门狗（2026-10-24 N300 欠载 / 方案 §5.2）----
    // Start 之后 800 ms 内【手里已有数据】却一个字节都没写进去（MOTU 形态：Initialize
    // 接受但流不推进）⟹ 调 l2Degrade 重开 20 ms。返回 true = 降级并已重新 Start，
    // 循环会用 sink.buffer_frames() 重取 period 并重置统计窗口。nullptr = 不启用。
    std::function<bool()> l2Degrade;
    double l2DeadlineMs = 800.0;

    // ---- C2 遥测导出（可空：测试/其它后端可以不设；STAT 仍会打印循环侧计数）----
    std::atomic<long long>* dbgDry    = nullptr;   // dry 次数
    std::atomic<long long>* dbgDryMs  = nullptr;   // dry 墙钟累计 ms
    std::atomic<long long>* dbgEv     = nullptr;   // wait_event 命中次数
    std::atomic<long long>* dbgEvInt  = nullptr;   // 事件间隔中位数（最近 64 次）
    std::atomic<long long>* dbgProd   = nullptr;   // pull_chunk 单次最长阻塞 ms
    // STAT 输出周期（秒）。生产 = 5s；测试用虚拟时钟时可以调小以便断言 STAT 字段。
    double statPeriodSec = 5.0;

    // ---- C3 端点消失（B 缺陷：N300 96k 从 USB 总线掉线）----
    // 写失败期间每隔 deviceAliveCheckMs 询问一次 sink.endpoint_alive()；false ⟹
    // 如实报 DEVICE_LOST 并停止（不回退共享、不从头重播）。
    double deviceAliveCheckMs = 250.0;

    // ---- 结果 ----
    bool        renderFail = false;  // true = 设备持续不接受数据（RENDERFAIL break）
    bool        normalEnd  = false;  // true = eos 且队列耗尽，正常播完
    bool        deviceLost = false;  // true = C3 端点已消失（调用方不得回退共享/重播）
    std::string failMsg;             // renderFail 时为完整归因文本（调用方原样赋 ps.error）
    double      failThroughput = -1; // STARVING 时的实测吞吐份额（-1 = 未测/非此路径）
};

// 单调秒表。抽成函数是为了让「间歇性成功」这种形态能用虚拟时钟确定性重放
//（真实 WASAPI 上它要 3 秒以上才显形，测试里跑 3 秒纯属浪费且不确定）。
inline double render_now_sec() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

inline void dop_rephase(std::vector<int32_t>& pcm, int channels, bool nextA) {
    for (size_t i=0; i<pcm.size()/(size_t)channels; ++i) {
        const uint32_t marker=(nextA?rta::dsp::DOP_MARKER_A:rta::dsp::DOP_MARKER_B)<<16;
        for(int c=0;c<channels;++c){
            uint32_t v=marker|(uint32_t(pcm[i*(size_t)channels+c])&0xffffu);
            if(v&0x800000u)v|=0xff000000u;
            pcm[i*(size_t)channels+c]=(int32_t)v;
        }
        nextA=!nextA;
    }
}

inline void pause_silence(std::vector<int32_t>& pcm, size_t frames, int channels, bool dop, bool nextA) {
    pcm.assign(frames*(size_t)channels,dop?0x6969:0);
    if(dop)dop_rephase(pcm,channels,nextA);
}

// ---------------- 渲染主循环 ----------------
// 从队列取块 → 20ms 轮询设备水位 → 补满设备缓冲。行为与抽出前逐行一致。
inline void render_loop(OutSink& sink, RenderHost& h) {
    auto& RQ = *h.rq;
    // period 从 const 改成可变：C1 的 L2 起播看门狗降级后重开 20ms，缓冲帧数会变，
    // 必须重取（旧实现只在起播时取一次）。
    size_t period = sink.buffer_frames() ? sink.buffer_frames() : 9600;
    std::vector<int32_t> pend;
    size_t pendFrames = 0;
    size_t played = 0;
    int timeouts = 0;
    // 「这一串连续写不进去」的起点（timeouts 0→1 时记）。
    // ★ 2026-10-25 真 BUG 修复：RENDERFAIL 文案里的秒数原先写成 timeouts*20/1000，
    //   而 20ms 只是【旧时序】的轮询上限。现默认 fastFeed=true，等待上限是 per/2
    //   （96k/per=960 ⟹ 5ms），于是同一句文案把 1.005 秒说成 4.020 秒（实测 +300%）。
    //   归因证据必须等于实测墙钟，否则排障方向会被 4 倍误差带偏（铁律 3）。
    double timeoutT0 = 0.0;
    // ---- 吞吐率判据（STARVING）状态 ----
    // 判据只看「帧/秒」与 deviceRate 的比值 —— 这个量纲与缓冲深度、周期量化、
    // 轮询节奏全都无关。反面教材（已算过，见测试注释）：用「写入次数/轮询次数」
    // 即 duty 做判据，健康独占设备因为一次写满整个缓冲，duty 本来就只有 ~20%，
    // 拿 90% 当门限会把【所有健康设备】判成饥饿 —— 判据必须选无量纲的那个。
    auto nowSec = [&]() { return h.nowSec ? h.nowSec() : render_now_sec(); };

    // ---------------- C2 遥测状态（2026-10-24 N300 欠载；纯观测）----------------
    // 全部是本地计数：不加锁、不分配（evRing 固定 64 槽），不改变写入/调度/DSP。
    const double loopStartT = nowSec();   // 起播时刻（dry 的 500ms 门槛、WFAIL 的 t= 都相对它）
    // 相邻两轮的最大间隔（ms）。用于证明「渲染线程被抢占」这类 dry 看不见的断音：
    // 正常一轮 ≤ 等待上限（per/2 ≈ 5ms）；若出现几十毫秒，就是被系统/DPC 夺走了 CPU。
    double gapMaxMs = 0.0;
    double lastIterT = loopStartT;
    long long dryN      = 0;      // dry：设备缓冲空 + 手里有数据 + 我们一个字节也写不进去
    double    dryAccMs  = 0.0;    // 已结算的 dry 墙钟毫秒
    double    dryEnterT = 0.0;    // 当前 dry 片段起点
    bool      inDry     = false;
    long long evN       = 0;      // wait_event 命中次数
    double    evLastT   = -1.0;   // 上一次事件时刻（算事件间隔）
    double    evRing[64] = {0};
    int       evRingN = 0, evRingPos = 0;
    long long prodMaxMs = 0;      // pull_chunk 单次最长阻塞
    size_t    writtenTotal = 0;   // 已写入帧数（L2 判「零写入」用）
    long long wfailN    = 0;      // 写失败次数（WFAIL 明细只打前 200 条）
    double    lastAliveProbeT = loopStartT - 1.0;  // 首次写失败立即问一次端点存活
    bool      l2Tried   = false;  // L2 看门狗只尝试一次（避免无限重开）
    double    lastLogT  = loopStartT;
    long long lastStatLogMs = 0;        // 上一次同步 STAT 日志回调的墙钟耗时
    double winStart   = nowSec();       // 当前统计窗口起点
    double lastTick   = winStart;       // 上一次累计的时刻（应写帧数按时段累加，不重复计）
    size_t winWritten = 0;              // 窗口内成功写入帧数
    double winShould  = 0.0;           // 窗口内「按 deviceRate 应写」帧数（累计，避免取整误差）
    double starveAcc  = 0.0;            // 连续不足窗口按标称长度累计的秒数
    bool   winFirst   = true;           // 第一个窗口是起播斜坡，只作基线不判罚
    bool pausedNow = false;
    bool eos = false;
    bool padded = false;   // 末尾不足一个周期时只补一次静音（防共享模式无限尾音）
    uint64_t myEpoch = RQ.epoch.load();
    // Device marker phase follows accepted carrier frames, not producer output.
    // Seek may discard an odd number of already-packed frames from pend/RQ.q.
    // Keep this phase across seek; zero/failed writes never advance it.
    bool dopNextMarkerA = true;
    std::vector<int32_t> pausePcm;
    double pauseWriteFailedAt=-1.0;
    bool segmentEnded=false;

    // ---- 开播自检 / 超时熔断状态（2026-10-24 N300 96k 掉 USB）----
    // 全部是本地量：不分配、不加锁、不改变写入调度；只在判罚时提前 break。
    bool      rateArmed   = false;   // 测量窗口已开始计时（= 第一次成功写入之后）
    bool      rateDone    = false;   // 已给出结论（通过/不适用），不再重复测
    double    rateT0      = 0.0;     // 窗口起点（第一次成功写入的时刻）
    long long rateBase    = 0;       // 窗口起点的「设备已消费帧数」基线
    bool      rateSupplyLimited = false;  // 窗口内出现「我们没数据可写」⟹ 放弃判罚
    long long hangN       = 0;       // 连续「写超时且设备零消费」次数
    double    hangT0      = 0.0;     // 这一串的起点
    long long hangConsumed0 = 0;     // 这一串起点的设备消费帧数

    // ---- C2 小工具（只读/只累加本地计数）----
    auto flushDry = [&](double t) {          // 结算当前 dry 片段
        if (!inDry) return;
        dryAccMs += (t - dryEnterT) * 1000.0;
        inDry = false;
    };
    auto dryMsNow = [&](double t) -> long long {   // 累计 dry 毫秒（含未结算的当前片段）
        const double v = dryAccMs + (inDry ? (t - dryEnterT) * 1000.0 : 0.0);
        return (long long)(v + 0.5);
    };
    auto evIntMedian = [&]() -> long long {  // 事件间隔中位数（最近 64 次，固定槽位排序）
        if (evRingN <= 0) return -1;
        double tmp[64];
        for (int i = 0; i < evRingN; ++i) tmp[i] = evRing[i];
        for (int i = 1; i < evRingN; ++i) {
            const double v = tmp[i];
            int j = i - 1;
            while (j >= 0 && tmp[j] > v) { tmp[j + 1] = tmp[j]; --j; }
            tmp[j + 1] = v;
        }
        return (long long)(tmp[evRingN / 2] + 0.5);
    };
    auto note_pull = [&](double sec) {       // pull_chunk 单次阻塞
        const long long ms = (long long)(sec * 1000.0 + 0.5);
        if (ms > prodMaxMs) prodMaxMs = ms;
    };
    auto publish = [&](double t) {           // 导出到主机原子量（可空）
        if (h.dbgDry)   h.dbgDry->store(dryN);
        if (h.dbgDryMs) h.dbgDryMs->store(dryMsNow(t));
        if (h.dbgEv)    h.dbgEv->store(evN);
        if (h.dbgEvInt) h.dbgEvInt->store(evIntMedian());
        if (h.dbgProd)  h.dbgProd->store(prodMaxMs);
    };

    // 从队列取一块并入待写缓冲；返回 false 表示暂时没有数据
    auto pull_chunk = [&](bool block) -> bool {
        const double pullT0 = nowSec();
        std::unique_lock<std::mutex> lk(RQ.mtx);
        if (block)
            RQ.cv.wait_for(lk, std::chrono::milliseconds(200),
                           [&] { return !RQ.q.empty() || RQ.done || RQ.abort.load(); });

        while (!RQ.q.empty()) {
            auto& f = RQ.q.front();
            if (f.second != myEpoch) { RQ.q.pop_front(); continue; }   // 跳转前的旧块
            rta::audio::AudioBuffer b = std::move(f.first);
            RQ.q.pop_front();
            lk.unlock();
            if (!b.raw.empty()) {
                if (h.dop) {
                    bool phaseA = dopNextMarkerA != ((pendFrames & 1u) != 0);
                    for (size_t i = 0; i < b.frames(); ++i) {
                        const uint32_t marker = (phaseA ? rta::dsp::DOP_MARKER_A
                                                       : rta::dsp::DOP_MARKER_B) << 16;
                        for (int c = 0; c < h.outCh; ++c) {
                            auto& sample = b.raw[i * (size_t)h.outCh + (size_t)c];
                            uint32_t v = marker | (uint32_t(sample) & 0xffffu);
                            if (v & 0x800000u) v |= 0xff000000u;
                            sample = (int32_t)v;
                        }
                        phaseA = !phaseA;
                    }
                }
                pend.insert(pend.end(), b.raw.begin(), b.raw.end());
                pendFrames += b.frames();
                if (h.dbgPulls) h.dbgPulls->fetch_add(1);
            }
            RQ.cv.notify_all();
            if (block) note_pull(nowSec() - pullT0);
            return true;
        }
        if (RQ.done) eos = true;
        // ★ 丢弃旧块后必须通知生产者：否则它一直卡在"队列满"的 cv.wait 上，
        //   跳转就永远停在原地（本轮实测的真凶）。
        lk.unlock();
        RQ.cv.notify_all();
        if (block) note_pull(nowSec() - pullT0);
        return false;
    };

    while (!h.stop->load()) {
        // Read the request once: rapid opposing HTTP requests must not make
        // the branch decide with one value and execute with another.
        const bool wantPause=h.pauseReq->load();
        if (wantPause != pausedNow) {
            pausedNow = wantPause;
            if (pausedNow) {
                if(!sink.keep_clock_on_pause())sink.pause();
                pauseWriteFailedAt=-1.0;h.paused->store(true);
            }
            else {
                if(!sink.keep_clock_on_pause())sink.resume();
                // Silence has advanced DoP marker phase, but never its payload.
                if(h.dop&&sink.keep_clock_on_pause())dop_rephase(pend,h.outCh,dopNextMarkerA);
                h.paused->store(false); timeouts = 0;
                // 暂停期间设备不消耗数据，必须把吞吐窗口清零重来，否则恢复瞬间
                // 会被判成「设备不接受数据」（假的 STARVING）。
                winStart = nowSec(); lastTick = winStart;
                winWritten = 0; winShould = 0.0; starveAcc = 0.0; winFirst = true;
                // 暂停期间设备不消费：实测速率窗口与超时串都必须重开，否则恢复瞬间
                // 会把「暂停那段时间」算成设备跑不动（假的 RATE_TOO_SLOW）。
                rateArmed = false; rateDone = false; rateSupplyLimited = false; hangN = 0;
                lastIterT=nowSec();flushDry(lastIterT);lastLogT=lastIterT;
            }
            if(h.log)h.log(std::string(pausedNow?"PAUSE":"RESUME")+
                " strategy="+(sink.keep_clock_on_pause()?"clock-silence":"backend")+
                " content_frame="+std::to_string(played));
        }
        // A seek moves the content cursor while paused, before the silence-only branch.
        double sk = h.seekReq->exchange(-1.0);
        if (!pausedNow && segmentEnded) {
            if (sk < 0.0 && h.segment) {
                const auto segment = h.segment();
                if (segment.enabled && h.totalOut)
                    sk = segment.start * h.deviceRate / static_cast<double>(h.totalOut);
            }
            segmentEnded = false;
        }
        if (sk >= 0.0) {
            segmentEnded = false;
            if (h.dlogFn) h.dlogFn("seek " + std::to_string((int)(sk * 100)) + "%");
            // Clearing device buffers with IAudioClient::Reset() can stall exclusive WASAPI.
            // Previously submitted data drains naturally. Discard all older software blocks.
            myEpoch = RQ.publish_seek((long long)(sk * (double)h.inFrames));
            pend.clear(); pendFrames = 0; eos = false; padded = false;
            played = (size_t)(sk * (double)h.totalOut);
            h.played->store(played);
            timeouts = 0;
            // 跳转会清空待写缓冲，窗口必须重开（否则 0 写入被算成设备饥饿）
            winStart = nowSec(); lastTick = winStart;
            winWritten = 0; winShould = 0.0; starveAcc = 0.0; winFirst = true;
            rateArmed = false; rateDone = false; rateSupplyLimited = false; hangN = 0;
            if (!pausedNow) continue;
        }
        if (pausedNow) {
            if(!sink.keep_clock_on_pause()){Sleep(30);continue;}
            pause_silence(pausePcm,period,h.outCh,h.dop,dopNextMarkerA);
            const size_t w=sink.write_available(pausePcm.data(),period);
            if(w){
                writtenTotal+=w;
                if(h.dop&&(w&1u))dopNextMarkerA=!dopNextMarkerA;
                pauseWriteFailedAt=-1.0;
            }else{
                const double t=nowSec();
                if(pauseWriteFailedAt<0)pauseWriteFailedAt=t;
                if(t-pauseWriteFailedAt>2.0){
                    h.renderFail=true;
                    h.failMsg="PAUSE_WRITE_FAILED 暂停期间输出流持续2秒不接受数字静音；已停止，设备可能已断开";
                    if(h.logTerminalFailure && h.log)h.log(h.failMsg);
                    break;
                }
                const auto per=sink.device_period_frames();
                const int ms=per>0&&h.deviceRate?std::max(1,std::min(20,(int)(500.0*per/h.deviceRate))):5;
                sink.wait_event(ms);
            }
            continue;
        }

        if (RQ.gpu.load() && h.gpuOut)
            std::atomic_ref<bool>(*h.gpuOut).store(true, std::memory_order_relaxed);
        const auto segment=h.segment?h.segment():rta::audio::PlaybackSegment{};
        const size_t segmentEnd=segment.enabled?std::min(h.totalOut,segment.end_frame(h.deviceRate)):h.totalOut;
        if(segment.enabled&&played>=segmentEnd){
            if(segment.repeat)h.seekReq->store(segment.start*h.deviceRate/(double)h.totalOut);
            else {segmentEnded=true;h.pauseReq->store(true);}
            continue;
        }

        // 实时音量：只把「当前请求 - 起播时已应用的」这个差值交给设备层，
        // 差值为 0 时完全走原路径（逐位不变）。
        // ★ 2026-10-29（两轮审查 F04）：DoP 载波上【绝对不能】做 PCM 增益。
        //   24-bit 容器的高 8 位是 DoP marker（0x05 / 0xFA），低 16 位才是 DSD 位；
        //   乘任何增益都会把 marker 改成别的值（实测 0x05aaaa 经 −6 dB 变成 0x02d70e），
        //   接收端要么判非法、要么把噪音当 DSD 播出来 —— 而界面上音量滑块"正常工作"。
        //   DSD 的实时音量只能做在【调制之前】的 PCM 域，由生产者的
        //   Pipeline::set_volume_db() 负责（见 rtaweb 的 dop 分支）。
        if (!h.dop) sink.set_live_gain_db(h.volumeInPipeline ? 0.0 : h.volDb->load() - h.startDb->load());

        // 先把待写缓冲填到至少一个周期（最多预攒 3 个周期，避免占内存）
        while (pendFrames < period * (h.volumeInPipeline ? 1u : 3u) && !eos) {
            if (!pull_chunk(pendFrames < period)) break;
        }
        // 全部取完且不足一个周期：补静音凑满最后一块，然后把剩下的播完就退出。
        // ★ 只补一次（2026-10-22 共享后端 e2e 抓到的无限尾音）：独占模式 pad==0 时一次
        //   就能把整个周期写走，pad 后 pendFrames 立即归零退出；共享模式每 20ms 只腾出
        //   ≈20ms 空间，pendFrames 落回 period 以下若再次补齐，就会每 tick 凭空多出一段
        //   静音、0.5 秒的文件永远播不完（实测 pos 冲到 200 秒还在写）。
        if (eos && pendFrames > 0 && pendFrames < period && !padded) {
            const size_t realFrames = pendFrames;
            pend.resize(period * (size_t)h.outCh, 0);
            // ★ 2026-10-29（两轮审查 F18）：DoP 的补齐必须在 1-bit/DoP 域做。
            //   旧代码无条件 pend.resize(..., 0) —— 对 DoP 而言那等于写入 marker=0x00
            //   的非法帧（既不是 0x05 也不是 0xFA），实测 3 帧合法 DoP + 设备块 16
            //   会补出 13 帧非法 marker，而 normalEnd=1（"正常结束"）。接收端要么丢锁、
            //   要么把这些帧当噪音。这里按规范补「合法 DoP 静音」：
            //     · marker 继续按 A/B 交替（相位从最后一个真实帧推出来，不能重置成 0x05，
            //       否则接收端看到 A,A 判非法）；
            //     · payload 用 DSD 静音字节 0x6969（4 个 0 / 4 个 1，规范定义的 Silence Pattern）。
            if (h.dop) {
                for (int c = 0; c < h.outCh; ++c) {
                    const int32_t last = pend[(realFrames - 1) * (size_t)h.outCh + (size_t)c];
                    bool phaseA = ((((uint32_t)last >> 16) & 0xFFu) == rta::dsp::DOP_MARKER_A);
                    for (size_t i = realFrames; i < period; ++i) {
                        phaseA = !phaseA;
                        const uint32_t mk = (phaseA ? rta::dsp::DOP_MARKER_A
                                                    : rta::dsp::DOP_MARKER_B) << 16;
                        int32_t v = (int32_t)(mk | 0x6969u);
                        if (v & 0x800000) v |= (int32_t)0xFF000000;      // 24-bit 符号扩展
                        pend[i * (size_t)h.outCh + (size_t)c] = v;
                    }
                }
            }
            pendFrames = period;
            padded = true;
        }
        if (pendFrames == 0 && eos) { h.normalEnd = true; break; }

        // 事件只当"节奏提示"，不作为写入的前提。
        // 独占流一旦因为短暂没有数据而停发事件，纯事件驱动的写入循环就会永久卡死
        //（本轮实测：跳转后事件不再到来，进度永远停在原处）。
        // 改成"小睡 + 轮询 padding"：pad==0 就写一个周期，最坏多 20 ms 延迟，CPU 开销可忽略。
        {
            const double full = (double)((int64_t)1 << (h.outBits - 1));
            double pk = 0.0; long long cl = 0;
            for (size_t i = 0; i < pendFrames * (size_t)h.outCh; ++i) {
                const double a = std::fabs((double)pend[i]);
                if (a > pk) pk = a;
                if (a >= full - 0.5) ++cl;
            }
            if (h.dbgPeak) h.dbgPeak->store(pk / full);
            if (cl && h.dbgClip) h.dbgClip->fetch_add(cl);
            // STAT 的节奏用 nowSec()（生产 = steady_clock，与旧实现同一时钟；测试注入虚拟
            // 时钟时才能确定性地断言 STAT 里的 dry/evint 等字段）。
            const double nowT = nowSec();
            if (h.log && nowT - lastLogT >= h.statPeriodSec) {
                lastLogT = nowT;
                std::ostringstream ls;
                ls << "STAT pos=" << (double)played / (double)h.deviceRate
                   << " rate=" << h.deviceRate << " bits=" << h.outBits
                   // devrate = 开播自检实测到的设备速率（Hz；-1 = 未测/该后端不报）。
                   // 与标称 rate= 并列：两者差得远就是「设备跑不动」
                   //（N300 96k 现场：rate=96000 而 devrate≈56438）。
                   << " devrate=" << (h.rateMeasured > 0.0
                                        ? (long long)(h.rateMeasured + 0.5) : -1LL)
                   << " pad=" << h.dbgPad->load()
                   << " peak=" << h.dbgPeak->load() << " clip=" << h.dbgClip->load()
                   // fpeak = 后端实际写出的峰值（float 域）。与 peak（位深域）并列，
                   // 两者不一致就说明换算/位深基准有问题（2026-10-23 共享电平定论用）。
                   << " fpeak=" << sink.out_peak()
                   << " w0=" << h.dbgW0->load() << " wr=" << h.dbgWr->load();
                // ★ 2026-10-22 反馈 20261022-02：w0 混着两种互斥成因，必须分开记。
                //   zp=设备缓冲满（pad 满）  zs=供料不足一个周期（我们喂不上）
                //   实测只要 zs>0 就说明瓶颈在【轮询粒度/供料】，不在设备。
                const long long zp = sink.zero_pad_full(), zs = sink.zero_starved();
                const long long zo = sink.zero_other();
                // ★ 归因闭合（2026-10-24）：旧 STAT 只打 zp/zs，DC-Elite 现场
                // w0=471 / zp=84 / zs=0 时「差 387 次」看似未归因，实际全在 ③ other
                //（有空间但不足一个周期 ⟹ 量化归零）。三项必须同时打印才闭合。
                if (zp >= 0 || zs >= 0)
                    ls << " zp=" << zp << " zs=" << zs << " zo=" << zo
                       << " zr=" << sink.zero_reason();
                // ---- C2（2026-10-24 N300 欠载）：把「设备触底」数字化 ----
                // per = 设备周期帧数（-1 = 该后端不报）；bf = 本循环用的缓冲帧数；
                // dry/dryms = 轮询时设备缓冲已触底（pad==0）的次数与处于该状态的累计毫秒；
                // ev/evint = 事件次数 / 最近 64 次事件间隔中位数；prod = pull_chunk 最长阻塞。
                ls << " per=" << sink.device_period_frames()
                   << " bf=" << (long long)period
                   << " dry=" << dryN
                   << " dryms=" << dryMsNow(nowT)
                   << " ev=" << evN
                   << " evint=" << evIntMedian()
                   << " prod=" << prodMaxMs
                   << " gap=" << (long long)gapMaxMs
                   << " stat_log_ms=" << lastStatLogMs;
                const double logStart = nowSec();
                h.log(ls.str());
                lastStatLogMs = (long long)((nowSec() - logStart) * 1000.0 + 0.5);
                publish(nowT);
            }
        }
        // The producer can publish EOF while diagnostics are being assembled.
        // Never diagnose the previous snapshot as starvation.
        if(pendFrames==0&&!eos){
            std::lock_guard<std::mutex> lock(RQ.mtx);
            if(RQ.done&&RQ.q.empty()&&RQ.epoch.load()==myEpoch)eos=true;
        }
        if(pendFrames==0&&eos){h.normalEnd=true;break;}
        // ★ P0-1/P0-2（2026-10-24 真机 A/B 定案）：旧顺序是「wait_event(20) → 写」，
        // 于是每一次补料都要先等到事件或 20ms 超时；而设备事件实测 100~105ms 才来一次
        //（evint），靠它唤醒等于每 100ms 才补一次。现场 DC-Elite 60s 实测 dry=547、
        // 每次 19.6ms —— 与 20ms 轮询上限完全吻合，即「每次都在下一个轮询才发现缓冲空了」。
        // 新顺序：① 先按当前可用空间补写（不睡）；② 写不进去才阻塞等事件，
        // 等待上限取 per/2（per=480@48k ⟹ 5ms），不再固定 20ms。
        // 2026-10-24 真机转正为默认（h.fastFeed=true）；旧时序仅在 h.fastFeed=false 时保留，
        // 供既有 dry 用例继续用「时钟只在 wait_event 推进」的旧 mock 模型表达 dry 语义。
        const size_t pendBefore = pendFrames;
        size_t w = 0;
        size_t lastRequested = 0;
        long long padBefore = 0;
        // 每次 write_available 调用都记一次 w0/wr（而不是每轮一次）：
        // 新时序下一轮最多调用两次，若仍按轮计，zp（按调用）会大于 w0，M4 的
        // 「zp+zs+zo == w0」就不成立（真机现场 19925 vs 9693 就是这么来的）。
        auto attemptWrite = [&]() -> size_t {
            const size_t permitted=segment.enabled?std::min(pendFrames,segmentEnd-played):pendFrames;
            lastRequested=permitted;
            const size_t got = sink.write_available(pend.data(), permitted);
            if (got > 0) h.dbgWr->fetch_add(1); else h.dbgW0->fetch_add(1);
            return got;
        };
        if (h.fastFeed) {
            // 水位必须与 writtenTotal 同一时刻取（都在写之前），否则开播自检会把这一拍
            // 刚写进去的帧当成"已被消费"，1 个周期 ≈ 5% @1.75s 的偏差直接判死健康设备。
            padBefore = sink.last_pad();            // 本次轮询的水位（写之前）
            w = attemptWrite();
            if (w == 0) {
                const long long perF = sink.device_period_frames();
                const int waitMs = (perF > 0 && h.deviceRate > 0)
                    ? std::max(1, std::min(20,
                          (int)((double)perF * 1000.0 / (double)h.deviceRate / 2.0)))
                    : 20;
                const bool woke = sink.wait_event(waitMs);
                const double evT = nowSec();
                if (woke) {
                    ++evN;
                    if (evLastT >= 0.0) {
                        evRing[evRingPos] = (evT - evLastT) * 1000.0;
                        evRingPos = (evRingPos + 1) % 64;
                        if (evRingN < 64) ++evRingN;
                    }
                    evLastT = evT;
                }
                w = attemptWrite();
            }
        } else {
            const bool waited = sink.wait_event(20);
            const double evT = nowSec();
            if (waited) {
                ++evN;
                if (evLastT >= 0.0) {
                    evRing[evRingPos] = (evT - evLastT) * 1000.0;
                    evRingPos = (evRingPos + 1) % 64;
                    if (evRingN < 64) ++evRingN;
                }
                evLastT = evT;
            }
            padBefore = sink.last_pad();
            w = attemptWrite();
        }
        // 设备已消费帧数 = 已写入 - 设备缓冲里还没播的（pad）。起播时设备缓冲是空的，
        // 所以这个式子在开播窗口内就是「设备真正消费了多少帧」——与 N300 现场
        // 推算 1680000 帧（1689600 写入 - 9600 水位）的口径完全一致。
        // ★ 必须与 writtenTotal 同一时刻取（两者都在本轮写之前）。
        if(sink.fatal_error()){
            h.renderFail=true;h.failMsg="OUTPUT_WRITE_FAILED "+sink.last_error();break;
        }
        const long long padNow      = padBefore;
        const long long consumedNow = (long long)writtenTotal - padNow;
        h.dbgPad->store(padNow);
        const double tAfter = nowSec();
        {
            const double g = (tAfter - lastIterT) * 1000.0;
            if (g > gapMaxMs) gapMaxMs = g;
            lastIterT = tAfter;
        }

        // ---- C2 dry 计数（纯观测，方案 §6.3）----
        // 定义（与方案一致）：起播 500 ms 后，设备缓冲在本次写入前已经触底（pad==0）且
        // 手里有数据 ⟹ 计一次 dry。**不看这一拍是否写成功**：
        //   · 2 个周期的 20ms 缓冲（A 组现场）几乎每次轮询 pad 都是 0 —— 就算紧接着补上，
        //     设备也已经有了一段空窗，这正是听感「啵」的温床；
        //   · 10 个周期的 100ms 缓冲（B 组现场）只有真喂不上时才会触底（现场采样 0%）。
        // 所以 M2 才能用「10 分钟 dry=0」做判据。若改成「只在写失败时计数」，A 组形态
        // 反而会漏掉（pad 触底但补上了）—— 那是把判据改成「看不见」。
        // 只对能报告真实设备周期的后端计数（per<0 的 Null/NAA/共享后端没有 padding 概念）。
        const bool padTouched = (sink.device_period_frames() >= 0 &&
                                 padBefore == 0 && pendBefore > 0);
        if (padTouched) {
            if (tAfter - loopStartT >= 0.5) {
                ++dryN;
                if (!inDry) { inDry = true; dryEnterT = tAfter; }
            }
        } else if (inDry) {
            flushDry(tAfter);
        }

        // ---- C2 WFAIL 明细（只前 200 条；方案 §6.5）----
        // 只记「手里有数据却写不进去」；队列暂时空导致的 0 写入不是写失败。
        if (w == 0 && pendFrames > 0) {
            ++wfailN;
            if (wfailN <= 200 && h.log) {
                std::ostringstream ws;
                ws.setf(std::ios::fixed); ws.precision(3);
                ws << "WFAIL t=" << (tAfter - loopStartT) << " pad=" << sink.last_pad();
                OutSink::WriteAttempt wa;
                if (sink.last_write_attempt(wa))
                    ws << " room=" << wa.room << " per=" << wa.per << " avail=" << wa.avail
                       << " toWrite=" << wa.toWrite << " gb_hr=" << wa.gbHr;
                ws << " zr=" << sink.zero_reason();
                h.log(ws.str());
            }
        }

        if (w > 0) {
            if (h.dop && (w & 1u)) dopNextMarkerA = !dopNextMarkerA;
            pend.erase(pend.begin(), pend.begin() + (long long)(w * (size_t)h.outCh));
            pendFrames -= w;
            played += w;
            writtenTotal += w;
            // ★ 2026-10-29（音质准则 → F17 尾部策略）：progress 表示"源内容播到哪"，
            //   不包含卷积 IR 的混响尾巴。尾部必须完整放出（否则是可听截断），
            //   但它不是源内容 ⟹ 进度条钳在 100%，实际多放的帧数由 END 的 tail= 交代。
            h.played->store((h.totalOut > 0 && played > h.totalOut) ? h.totalOut : played);
            timeouts = 0;
            hangN = 0;          // 写进去了 ⟹ 「停止响应」串清零
            winWritten += w;
        } else if (pendFrames >= period) {
            // ---- C3 端点消失（N300 96k 掉 USB）：如实报错，不静默欠载/回退 ----
            // 触发：写不进去且系统枚举里该端点已不再 ACTIVE。每 250ms 才问一次
            //（端点消失时 EnumAudioEndpoints 可能要几毫秒，不能每 tick 都问）。
            if (tAfter - lastAliveProbeT >= h.deviceAliveCheckMs / 1000.0) {
                lastAliveProbeT = tAfter;
                if (!sink.endpoint_alive()) {
                    std::ostringstream ds;
                    ds.setf(std::ios::fixed); ds.precision(3);
                    ds << "DEVICE_LOST device=\"" << h.deviceLabel << "\""
                       << " id=" << (h.deviceIdDesc.empty() ? "(默认)" : h.deviceIdDesc)
                       << " t=" << (tAfter - loopStartT) << "s"
                       << " w0=" << h.dbgW0->load() << " wr=" << h.dbgWr->load()
                       << " last_pad=" << sink.last_pad()
                       << " 缓冲=" << period << "帧";
                    if (h.log) h.log(ds.str());
                    std::ostringstream fs;
                    fs << "输出设备已断开（USB 掉线/端点已从系统枚举中消失）—— "
                          "设备不再是 ACTIVE 端点，请重新连接后在系统里确认设备恢复再重播。"
                          "已停止播放：不自动回退 WASAPI 共享，也不从头重播"
                          "（用户要 bit-perfect，静默降级比报错更有害）。"
                       << " device=\"" << h.deviceLabel << "\""
                       << " id=" << (h.deviceIdDesc.empty() ? "(默认)" : h.deviceIdDesc)
                       << " w0=" << h.dbgW0->load() << " wr=" << h.dbgWr->load()
                       << " last_pad=" << sink.last_pad()
                       << " 缓冲=" << period << "帧";
                    h.failMsg = fs.str();
                    h.deviceLost = true;
                    h.renderFail = true;
                    if (h.logTerminalFailure && h.log) h.log(h.failMsg);
                    flushDry(tAfter);
                    publish(tAfter);
                    break;
                }
            }
            // 手里有数据却 4 秒写不进去 ⟹ 设备异常。2026-10-22 VM 事故根因：
            // 独占模式在 VM 板载 HD Audio 上 GetCurrentPadding 恒满 → write_available 恒 0。
            // 旧版在这里静默 break，END pos=0 error="" 成悬案；现在必须留下完整归因。
            if (timeouts == 0) timeoutT0 = tAfter;   // 这一串的起点（用于实测时长）
            if (++timeouts > 200) {
                std::ostringstream fs;
                // 时长取【实测墙钟】（tAfter - timeoutT0），不再用「次数 x 20ms」估算：
                // fastFeed 下一轮只等 per/2，两者能差 4 倍。次数本身仍如实带上。
                fs.setf(std::ios::fixed); fs.precision(2);
                fs << "RENDERFAIL 设备流 " << (tAfter - timeoutT0) << " 秒未接受数据"
                   << "（连续 " << timeouts << " 次写入失败）"
                   << "（疑似虚拟声卡/独占模式不可用）"
                   << " w0=" << h.dbgW0->load() << " wr=" << h.dbgWr->load();
                // 与 STAT 同一口径：把「写不进去」的成因一并带出（不支持计数的后端省略）。
                // w0 本身混着「缓冲满」与「喂不上一个周期」两种互斥成因，只看 w0 无法定案。
                const long long zpf = sink.zero_pad_full(), zst = sink.zero_starved();
                if (zpf >= 0 || zst >= 0)
                    fs << " zp=" << zpf << " zs=" << zst << " zr=" << sink.zero_reason();
                fs << " last_pad=" << sink.last_pad()
                   << " 缓冲=" << period << "帧"
                   << " GetBuffer HRESULT=" << sink.last_gb_hr()
                   << " device=\"" << h.deviceLabel << "\""
                   << " id=" << (h.deviceIdDesc.empty() ? "(默认)" : h.deviceIdDesc);
                if (h.fallbackEligible)
                    fs << "。设备独占流持续不接受数据,已自动回退 WASAPI 共享模式(非 bit-perfect)。";
                else if (h.dop)
                    fs << "。DoP/DSD 不能回退共享模式(共享会重采样破坏 DoP 载波),请改用独占可用的设备或 ASIO。";
                else if (h.onShared)
                    fs << "。共享模式也未接受数据(设备/系统混音异常),请检查音频设备状态,或在设置中改用 ASIO/独占。";
                else
                    fs << "。建议在设置中切换「WASAPI 共享」(兼容虚拟机/独占不可用,非 bit-perfect)或改用 ASIO。";
                h.failMsg = fs.str();
                h.renderFail = true;
                if (h.logTerminalFailure && h.log) h.log(h.failMsg);
                break;
            }

            // ---- 超时熔断：设备停止响应（2026-10-24 N300 96k 掉 USB）----
            // 旧判据要连续 200 次（≈4 秒）才报 RENDERFAIL；真正死掉的流再空转 200 次，
            // 只会拖长「设备已被系统踢掉」的窗口，日志里也只有一堆 WFAIL。
            // 判据：连续 hangTimeouts 次写超时（有数据却写不进去）且期间设备消费帧数
            // 【零增长】⟹ 设备已停止响应（不发事件、不消费），立即停止。
            //   · 消费有增长（设备还在放，只是慢）⟹ 归开播自检/STARVING 管，这里只重置计数；
            //   · L2 看门狗优先：起播阶段「流不推进」先让 L2 重开 20ms（MOTU 形态），
            //     L2 试过仍无响应才判死，免得把本来能救回来的流直接掐掉。
            // 只对能报设备周期的后端生效：不报周期的后端无法区分「没消费」与「不报数」。
            if (h.deviceGuardEnabled && h.hangTimeouts > 0 &&
                sink.device_period_frames() >= 0 && !(h.l2Degrade && !l2Tried)) {
                if (hangN == 0) { hangT0 = tAfter; hangConsumed0 = consumedNow; }
                ++hangN;
                if (consumedNow > hangConsumed0) {   // 设备还在消费：不是「停止响应」
                    hangN = 1;
                    hangT0 = tAfter;
                    hangConsumed0 = consumedNow;
                }
                const double hangElapsed = tAfter - hangT0;
                if (hangN >= h.hangTimeouts ||
                    (hangN >= 2 && hangElapsed >= h.hangMaxSec)) {
                    std::ostringstream fs;
                    fs.setf(std::ios::fixed); fs.precision(3);
                    // 文案是现场取证的锚点：设备名 / 标称 / 连续超时 / 消费帧数 / 已写帧数。
                    fs << "RENDERFAIL 设备停止响应（连续 " << hangN << " 次超时、无消费）"
                          "—— 设备没有消费任何一帧、写循环也再拿不到可写空间，已停止播放"
                          "（不再空转等 200 次：继续等只会让设备被系统踢下线；"
                          "ev= 是该窗口内 wait_event 命中次数，可核对事件是否还在来）。"
                       << " device=\"" << h.deviceLabel << "\""
                       << " id=" << (h.deviceIdDesc.empty() ? "(默认)" : h.deviceIdDesc)
                       << " rate=" << h.deviceRate << " bits=" << h.outBits
                       << " 连续超时=" << hangN
                       << " 累计=" << hangElapsed << "s"
                       << " 消费=" << (consumedNow - hangConsumed0) << "帧"
                       << " 已写=" << writtenTotal << "帧"
                       << " 超时总次数=" << timeouts
                       << " ev=" << evN
                       << " w0=" << h.dbgW0->load() << " wr=" << h.dbgWr->load()
                       << " last_pad=" << padNow
                       << " 缓冲=" << period << "帧"
                       << " GetBuffer HRESULT=" << sink.last_gb_hr();
                    if (h.fallbackEligible)
                        fs << "。设备独占流已停止响应,已按既有策略自动回退 WASAPI 共享模式(非 bit-perfect)。";
                    else if (h.dop)
                        fs << "。DoP/DSD 不能回退共享模式(共享会重采样破坏 DoP 载波),请重新连接设备或改用独占可用的设备。";
                    else if (h.onShared)
                        fs << "。共享模式也未接受数据(设备/系统混音异常),请检查音频设备状态,或在设置中改用 ASIO/独占。";
                    else
                        fs << "。请重新连接设备（USB 掉线后需重新插拔）再重播,或在设置中改用 ASIO/共享。";
                    h.failMsg = fs.str();
                    h.deviceHang = true;
                    h.renderFail = true;
                    if (h.logTerminalFailure && h.log) h.log(h.failMsg);
                    flushDry(tAfter);
                    publish(tAfter);
                    break;
                }
            }
        }

        // ---- 开播自检：设备实时能力（2026-10-24 用户真机 EDIFIER N300 96k/24 独占）----
        // 现场：标称 96000 Hz，29.767s 里写入 1689600 帧、设备只消费 1680000 帧
        //（实测 56437.7 Hz = 59%），第 29 秒设备从 USB 上消失；同一设备 48k 正常，
        // 5 秒短测又能跑 91.4k（95%）—— 能力会漂，不能只看 IsFormatSupported。
        // 判据：第一次成功写入后 rateCheckSec 秒，用「设备已消费帧数 / 墙钟」算实测速率；
        //   ≥ rateMinRatio × 标称 ⟹ 继续（实测值进 RATECHECK 日志与 STAT 的 devrate=）；
        //   <  rateMinRatio × 标称 ⟹ 立刻停止，不再写（继续写 = 设备掉线）。
        // 只对能报设备周期的后端生效（不报周期的后端分不清「设备慢」与「我们喂不上」）。
        if (h.deviceGuardEnabled && !rateDone && h.deviceRate > 0 &&
            sink.device_period_frames() >= 0) {
            if (!rateArmed) {
                if (w > 0) {   // 流真正开始推进（而不是「Start 返回成功」）才算窗口起点
                    rateArmed = true;
                    rateT0    = tAfter;
                    rateBase  = consumedNow;
                    rateSupplyLimited = false;
                }
            } else {
                // 「我们没数据可写 + 设备缓冲已空」= 供料不足 ⟹ 不能赖设备
                //（那是 STARVING 的职责；这里若判罚，慢解码/慢网络会被误杀）。
                if (!rateSupplyLimited && pendFrames < period && padNow == 0 && !eos)
                    rateSupplyLimited = true;
                const double rateElapsed = tAfter - rateT0;
                if (rateElapsed >= h.rateCheckSec) {
                    rateDone = true;
                    const double consumed = (double)(consumedNow - rateBase);
                    const double measured = (consumed > 0.0 && rateElapsed > 0.0)
                                          ? consumed / rateElapsed : 0.0;
                    const double pct = h.deviceRate
                                     ? 100.0 * measured / (double)h.deviceRate : 0.0;
                    h.rateMeasured    = measured;
                    h.rateMeasuredPct = pct;
                    const bool tooSlow = !rateSupplyLimited &&
                                         measured < h.rateMinRatio * (double)h.deviceRate;
                    if (h.log) {   // 无论通过与否都留证据（现场下次要能一眼看出实测值）
                        std::ostringstream ls;
                        ls.setf(std::ios::fixed); ls.precision(1);
                        ls << "RATECHECK "
                           << (rateSupplyLimited ? "skip=supply" : (tooSlow ? "ok=0" : "ok=1"))
                           << " device=\"" << h.deviceLabel << "\""
                           << " rate=" << h.deviceRate << " bits=" << h.outBits
                           << " devrate=" << (long long)(measured + 0.5)
                           << " pct=" << pct << "%"
                           << " 窗口=" << rateElapsed << "s"
                           << " 消费=" << (long long)(consumed > 0.0 ? consumed + 0.5 : 0.0) << "帧"
                           << " 已写=" << writtenTotal << "帧"
                           << " w0=" << h.dbgW0->load() << " wr=" << h.dbgWr->load()
                           << " 超时=" << timeouts
                           << " last_pad=" << padNow
                           << " 缓冲=" << period << "帧"
                           << (rateSupplyLimited ? " 说明=供料不足,不判设备" : "");
                        h.log(ls.str());
                    }
                    if (tooSlow) {
                        std::ostringstream fs;
                        fs.setf(std::ios::fixed); fs.precision(1);
                        // ★ 这句是任务要求的固定文案，改动前先看 tests/test_renderfail.cpp 的断言。
                        fs << "RATE_TOO_SLOW 设备无法实时运行 " << h.deviceRate << " Hz（实测 "
                           << pct << "%，已停止：继续播放会触发设备掉线）"
                           << " —— 设备实测只能跑 " << (long long)(measured + 0.5) << " Hz"
                           << "（自检 " << rateElapsed << " 秒内只消费 "
                           << (long long)(consumed + 0.5) << " 帧，标称应消费 "
                           << (long long)((double)h.deviceRate * rateElapsed + 0.5)
                           << " 帧）；设备追不上这个率，继续写只会让它长时间跑在带不动的"
                              "工作点上；真机实测（EDIFIER N300，96k/24 独占）第 29 秒设备直接从 USB 上消失。"
                           << " device=\"" << h.deviceLabel << "\""
                           << " id=" << (h.deviceIdDesc.empty() ? "(默认)" : h.deviceIdDesc)
                           << " rate=" << h.deviceRate << " bits=" << h.outBits
                           << " devrate=" << (long long)(measured + 0.5)
                           << " pct=" << pct << "%"
                           << " 窗口=" << rateElapsed << "s"
                           << " 消费=" << (long long)(consumed + 0.5) << "帧"
                           << " 已写=" << writtenTotal << "帧"
                           << " w0=" << h.dbgW0->load() << " wr=" << h.dbgWr->load()
                           << " 超时=" << timeouts
                           << " last_pad=" << padNow
                           << " 缓冲=" << period << "帧";
                        if (h.fallbackEligible)
                            fs << "。已按既有策略自动回退 WASAPI 共享模式(非 bit-perfect)；"
                                  "若已开 rateAuto（max/follow），上层也可按 devrate 回退到设备真正跑得动的率。";
                        else if (h.dop)
                            fs << "。DoP/DSD 不能回退共享模式,请把采样率改成设备真正跑得动的率（或改用 ASIO）。";
                        else
                            fs << "。请在设置里把采样率改成设备真正跑得动的率（或改成「跟随源/最大」让系统按能力挑）。";
                        h.failMsg = fs.str();
                        h.rateTooSlow = true;
                        h.renderFail = true;
                        if (h.logTerminalFailure && h.log) h.log(h.failMsg);
                        flushDry(tAfter);
                        publish(tAfter);
                        break;
                    }
                }
            }
        }

        // ---- C1 L2 起播看门狗（方案 §5.2）----
        // Start 后 800 ms 内手里已有数据却一个字节也没写进去（MOTU 形态：
        // Initialize 接受、流不推进）⟹ 重开 20 ms 再 Start。只尝试一次。
        // 这比等 4 秒 RENDERFAIL 快得多，而且不会触发「回退共享 + 从头重播」。
        if (h.l2Degrade && !l2Tried && writtenTotal == 0 && pendFrames >= period &&
            (tAfter - loopStartT) * 1000.0 >= h.l2DeadlineMs) {
            l2Tried = true;
            const size_t bfBefore = period;
            if (h.l2Degrade()) {
                const size_t np = sink.buffer_frames();
                if (np > 0) period = np;
                timeouts = 0;
                winStart = tAfter; lastTick = tAfter;
                winWritten = 0; winShould = 0.0; starveAcc = 0.0; winFirst = true;
                // 重开流 = 新的设备缓冲/周期：实测窗口与超时串都必须重来
                rateArmed = false; rateDone = false; rateSupplyLimited = false; hangN = 0;
                flushDry(tAfter);
                if (h.log) {
                    std::ostringstream ls;
                    ls << "BUFPOLICY l2_degraded bf_before=" << bfBefore
                       << " bf_now=" << period
                       << " 原因=Start 后 " << (long long)h.l2DeadlineMs << "ms 有数据但零写入";
                    h.log(ls.str());
                }
                continue;
            }
        }

        // ---- 吞吐率判据：抓「间歇性成功」导致的持续性饥饿 ----
        // 旧判据（上面那段 timeouts > 200）在设备【偶尔】接受一次数据时被清零，
        // 永远攒不到 200。现场 20261022-02 正是这个形态：96k/100ms 缓冲下
        // 246 次尝试只成功 41 次（w0 恰为 wr 的 5 倍），设备其实在放，但每 ~120ms
        // 就断 20ms，用户听感「边播边啵啵啵」，而日志里既没有 RENDERFAIL 也没有 error。
        //
        // 判据用「帧/秒 ÷ deviceRate」而不是「写入次数/轮询次数」：
        // 健康独占设备一次写满整个缓冲，duty 本来就只有 ~20%（20ms 轮询 / 100ms 缓冲），
        // 拿 duty 当门限会把所有正常设备判死。吞吐率则恒等于 1.0，与缓冲深度无关。
        if (h.starveEnabled && h.deviceRate > 0) {
            const double t = nowSec();
            // 应写帧数按【增量】累加：lastTick→t 这一段设备理应消耗 deviceRate×(t-lastTick) 帧。
            // 不能用 (t - winStart) 累加 —— 那会把窗口内每一段重复计一遍。
            const double dt = t - lastTick;
            if (dt > 0.0) { winShould += (double)h.deviceRate * dt; lastTick = t; }
            const double span = t - winStart;          // 窗口已经过去多久（只用于判定窗口是否已满）
            if (span >= h.starveWindowSec) {
                const double got = winShould > 0.0 ? (double)winWritten / winShould : 1.0;
                // 第一个窗口是起播斜坡（设备缓冲从空到满，写入本来就会少于 deviceRate），
                // 只用来建立基线，不判罚 —— 否则每次起播都可能误报。
                if (winFirst) {
                    winFirst = false;
                    starveAcc = 0.0;
                } else if (got < h.starveRatio) {
                    // 一次测量不等于多个连续窗口。调度暂停或同步日志阻塞
                    // 可能让本窗口跨过数秒，但期间没有独立的吞吐观测。
                    starveAcc += h.starveWindowSec;
                    if (starveAcc >= h.starveSecs) {
                        std::ostringstream ss;
                        ss.setf(std::ios::fixed); ss.precision(3);
                        ss << "STARVING 设备吞吐持续不足 " << starveAcc << " 秒（连续采样窗口的标称时长）"
                           << "（实测 " << got << " × 设备率，判据 < " << h.starveRatio
                           << " 达 " << h.starveSecs << " 秒）"
                           << " —— 设备在放但每个周期都断，听感为周期性「啵」声/破音"
                           << " w0=" << h.dbgW0->load() << " wr=" << h.dbgWr->load()
                           << " zp=" << sink.zero_pad_full() << " zs=" << sink.zero_starved()
                           << " last_pad=" << sink.last_pad()
                           << " stat_log_ms=" << lastStatLogMs
                           << " 缓冲=" << period << "帧"
                           << " GetBuffer HRESULT=" << sink.last_gb_hr()
                           << " device=\"" << h.deviceLabel << "\""
                           << " id=" << (h.deviceIdDesc.empty() ? "(默认)" : h.deviceIdDesc);
                        {
                            std::lock_guard<std::mutex> lock(RQ.mtx);
                            ss << " renderState{pend=" << pendFrames << ",pendBefore=" << pendBefore << ",eos=" << eos
                               << ",requested=" << lastRequested << ",written=" << writtenTotal << ",qdone=" << RQ.done
                               << ",qerror=" << RQ.error << ",queued=" << RQ.q.size()
                               << ",epoch=" << myEpoch << ",queueEpoch=" << RQ.epoch.load()
                               << ",eofEpoch=" << RQ.eofEpoch.load() << ",seek=" << RQ.seekFrame.load()
                               << ",producer=" << RQ.producerStage.load() << "}";
                        }
                        // 与 RENDERFAIL 的区别写清楚：这条不是「流死了」，而是「流活着但喂不饱」，
                        // 所以处置建议不同 —— 优先怀疑缓冲/周期配置与实时优先级，而非设备不可用。
                        ss << "。设备流仍在工作但供给不足："
                              "请把设置里的缓冲调大（如 100ms→200ms），关闭其它独占该设备的程序，"
                              "或在设置中切换 WASAPI 共享 / ASIO 以绕开独占周期约束。";
                        h.failMsg = ss.str();
                        h.failThroughput = got;
                        h.renderFail = true;
                        if (h.logTerminalFailure && h.log) h.log(h.failMsg);
                        break;
                    }
                } else {
                    starveAcc = 0.0;   // 恢复了：连续计数清零（但已判罚的窗口不会回滚）
                }
                winStart = t; lastTick = t; winWritten = 0; winShould = 0.0;
            }
        }
    }

    // 退出时结算最后一个 dry 片段并把最终遥测导出给主机（/api/status 用）。
    {
        const double tEnd = nowSec();
        flushDry(tEnd);
        publish(tEnd);
    }
}

} // namespace rta::render
