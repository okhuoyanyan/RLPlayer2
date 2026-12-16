// wasapi_out.h — WASAPI 独占 + 事件驱动输出后端
//
// 本文件严格照搬第 1 轮在真机上验证过的配方（每一条都是踩坑得来）：
//   1) hnsPeriodicity 必须等于 hnsBufferDuration（传 0 会报 AUDCLNT_E_BUFFER_SIZE_ERROR）
//   2) SetEventHandle 必须在 Initialize 成功【之后】调用
//   3) 开流前必须预填充整个缓冲，再 Start
//   4) 每个事件都必须被"响应"（写入），否则驱动判定饥饿并停止发送事件
//   5) AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED = 0x88890019，需用 GetBufferSize 反算对齐时长后重试
//   6) 计时必须用 QueryPerformanceCounter
#pragma once   // 2026-10-22：wasapi_shared.h 也会包含本文件（复用 hr_name 等），不能重复定义
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// windows.h 默认定义 min/max 宏，会破坏 std::min / std::max
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>        // 2026-11-02：DEVICE_IN_USE 时统计 RLPlayer 实例数（提示"旧版本还开着"）
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>     // 2026-11-02：IAudioSessionManager2（判断端点是否被别人占用）
#include <functiondiscoverykeys_devpkey.h>
#include <cstdio>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "pcm_dump.h"
#include "audio_clock.h"
#include <stdexcept>

namespace rta::audio {

inline const char* hr_name(HRESULT hr) {
    switch ((unsigned)hr) {
        case 0x00000000: return "OK";
        case 0x00000001: return "S_FALSE";
        case 0x88890002: return "ALREADY_INITIALIZED";
        case 0x88890004: return "DEVICE_INVALIDATED";
        case 0x88890006: return "BUFFER_TOO_LARGE";
        case 0x88890008: return "UNSUPPORTED_FORMAT";
        case 0x8889000a: return "DEVICE_IN_USE";
        case 0x8889000e: return "EXCLUSIVE_MODE_NOT_ALLOWED";
        case 0x8889000f: return "ENDPOINT_CREATE_FAILED";
        case 0x88890013: return "BUFDURATION_PERIOD_NOT_EQUAL";
        case 0x88890014: return "EVENTHANDLE_NOT_SET";
        case 0x88890016: return "BUFFER_SIZE_ERROR";
        case 0x88890018: return "BUFFER_ERROR";
        case 0x88890019: return "BUFFER_SIZE_NOT_ALIGNED";
        case 0x88890020: return "INVALID_DEVICE_PERIOD";
        default: return "?";
    }
}

// 声道数 -> WAVEFORMATEXTENSIBLE 的 dwChannelMask。
// 独占模式下多声道必须把布局声明清楚，否则驱动会以 UNSUPPORTED_FORMAT 拒绝。
inline DWORD channel_mask_for(int channels) {
    switch (channels) {
        case 1:  return SPEAKER_FRONT_CENTER;
        case 2:  return SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
        case 4:  return SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT | SPEAKER_BACK_LEFT | SPEAKER_BACK_RIGHT;   // 四声道
        case 6:  return SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT | SPEAKER_FRONT_CENTER |
                        SPEAKER_LOW_FREQUENCY | SPEAKER_BACK_LEFT | SPEAKER_BACK_RIGHT;                       // 5.1
        case 8:  return SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT | SPEAKER_FRONT_CENTER |
                        SPEAKER_LOW_FREQUENCY | SPEAKER_BACK_LEFT | SPEAKER_BACK_RIGHT |
                        SPEAKER_SIDE_LEFT | SPEAKER_SIDE_RIGHT;                                              // 7.1
        default: return 0;   // 不认识的布局交给驱动自己判断
    }
}

struct DeviceInfo {
    std::string name;
    std::string id;
    DWORD       state = 0;
    bool        isDefault = false;
};

// open() 失败时的结构化原因（HF-01/02 地基）：UNSUPPORTED_FORMAT 不再是唯一信息。
// 只在失败路径填充；open() 的出参指针默认为 nullptr，旧调用完全不变。
struct OpenFail {
    std::string request;         // 请求格式，如 "rate=44100 ch=2 bits=24 buf=100.0ms"
    std::string supportedList;   // 该 bits/channels 下独占支持的采样率，"44100/48000/…"；空=探测为空或端点不可用
    std::string hresultText;     // 如 "0x88890008 UNSUPPORTED_FORMAT"
    std::string deviceId;        // 实际使用的端点 id（空=默认端点）
};

// 结构化能力探测（HF-01/02 地基，只读）：16/24/32-bit 各自的独占支持率列表。
// 纯探测：不开流、不发声、不接管设备；不做任何回退/降级决策（决策在 rtaweb 接线）。
struct FormatProbe {
    std::vector<uint32_t> rates16, rates24, rates32;
    std::string deviceId;
    bool        endpointAlive = false;   // DEVICE_STATE_ACTIVE 才为 true
    std::string friendlyName;
};

enum class ExclusiveFormatPolicy { Legacy, ExactPcm, Dop };

struct ExclusiveContainer {
    int contBytes, valid;
    bool flt;
    const char* tag;
};
inline constexpr ExclusiveContainer exclusive_formats[] = {
    {2, 16, false, "PCM16/EXT16"},
    {3, 24, false, "EXT24/24 紧凑(3字节)"},
    {4, 24, false, "EXT32容器/24有效"},
    {4, 32, false, "EXT32/32 int"},
    {4, 32, true, "EXT32/32 float"}
};

inline bool supports_exclusive_format(const ExclusiveContainer& format, int bits, ExclusiveFormatPolicy policy) {
    const int precision = format.flt ? 24 : format.valid;
    return precision >= bits && (policy != ExclusiveFormatPolicy::Dop || !format.flt);
}

inline WAVEFORMATEXTENSIBLE exclusive_format(const ExclusiveContainer& f, uint32_t rate, int channels) {
    WAVEFORMATEXTENSIBLE wfx{};
    wfx.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wfx.Format.nChannels = static_cast<WORD>(channels);
    wfx.Format.nSamplesPerSec = rate;
    wfx.Format.wBitsPerSample = static_cast<WORD>(f.contBytes * 8);
    wfx.Format.nBlockAlign = static_cast<WORD>(channels * f.contBytes);
    wfx.Format.nAvgBytesPerSec = rate * wfx.Format.nBlockAlign;
    wfx.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    wfx.Samples.wValidBitsPerSample = static_cast<WORD>(f.valid);
    wfx.dwChannelMask = channel_mask_for(channels);
    wfx.SubFormat = f.flt ? KSDATAFORMAT_SUBTYPE_IEEE_FLOAT : KSDATAFORMAT_SUBTYPE_PCM;
    return wfx;
}

struct ExclusiveFormatRequest {
    uint32_t rate;
    int channels, bits;
    ExclusiveFormatPolicy policy = ExclusiveFormatPolicy::ExactPcm;
};

// ---- 「写不进去」的成因分解（2026-10-22 用户真机反馈 20261022-02）----
// 旧日志只有 w0/wr，而「写不进去」至少有两条互斥成因，w0 把它们混成一个数：
//   ① 设备缓冲满    ⟹ pad == bufferFrames_ ⟹ room == 0
//   ② 手里数据不足一个周期，整周期量化后归零 ⟹ room > 0 但 avail < per
// 现场（96k/100ms，w0=205 wr=41，每次成功恰写 9600 帧整缓冲）区分不了二者，
// 而处置完全不同：①是设备/驱动问题，②是【我们的轮询粒度喂不上】。
// 独立成结构的原因（铁律 3）：判据本体要能被 mock 输入直接驱动，否则只能
// 「打开真设备再看日志」—— 那既违反铁律 1（不放声/不接管设备），也无法复现。
// WasapiOutput::write_available 用的就是这个结构，测试与生产走同一份代码。
struct ZeroAttrib {
    long long padFull = 0;   // ① 设备缓冲满
    long long starved = 0;   // ② 供料不足一个周期
    long long other   = 0;   // ③ 其它（可用空间不足一个周期等）
    int       last    = 0;   // 最近一次：0=写成功/未发生 1=满 2=供料不足 3=其它

    // toWrite     量化后的写入帧数（0 = 这次写不进去）
    // room        设备侧可用空间（整周期量化之前）
    // availFrames 手里待写帧数
    // per         设备周期帧数（0 = 未知，不做整周期量化）
    void classify(size_t toWrite, size_t room, size_t availFrames, size_t per) {
        if (toWrite != 0) { last = 0; return; }
        if (room == 0) { ++padFull; last = 1; }
        else if (per > 0 && availFrames < per) { ++starved; last = 2; }
        else { ++other; last = 3; }
    }
    // 最近一次「写不进去」的成因，一行文字，供 STAT / RENDERFAIL 直接打印
    std::string reason() const {
        if (last == 1) return "pad=full";
        if (last == 2) return "avail<period";
        if (last == 3) return "other";
        return "-";
    }
};

// 独占 GetBuffer 要求周期整数倍：把「想写多少帧」向下取整到周期倍数（方案 §3.2 第 3 条根因）。
// 抽成纯函数只为可测（tests/test_renderfail.cpp 直接驱动，行为与旧内联代码逐字一致）：
//   room 不足一个周期（如 room=4800、per=9600）⟹ 返回 0，这一轮什么也没写，
//   ZeroAttrib 归因为 other —— 不是 padFull（设备缓冲并没有满）。
inline size_t quantize_period_write(size_t toWrite, size_t per, size_t bufferFrames) {
    // ★ P0-3（2026-10-24，1.3.15 真机日志驱动）：只有「≥ 一个周期」时才向下取整到周期倍数。
    // 不足一个周期的余量以前被归零 ⟹ DC-Elite 现场 w0=471 里 387 次（82%）都是这种余量，
    // 白等到缓冲再次变空才写，直接表现为每 100 ms 一次的断音。
    // 独占模式的 GetBuffer 只要求「不超过可用空间」；周期整数倍是 Initialize 缓冲时长的约束，
    // 不是单次 GetBuffer 的约束（个别驱动会拒绝非整周期，write_available 里有失败回退）。
    if (per > 1 && per <= bufferFrames && toWrite >= per && (toWrite % per) != 0)
        toWrite = (toWrite / per) * per;
    return toWrite;
}

// =====================================================================================
// 实时节流上限（2026-11-13，ZiSan UAC2 真机：1.536 MHz 独占时 GetCurrentPadding 不节流）
// =====================================================================================
// 现场（本机 ZiSan UAC2，WASAPI 独占，源=目标率，不做重采样）：
//   rate=1411200  8 s 素材 → 8.25 s 播完（0.97×，正常）
//   rate=768000   8 s 素材 → 8.18 s 播完（0.98×，正常）
//   rate=1536000  8 s 素材 → **3.23 s 播完（2.47×）**；缓冲 20 ms → 0.45 s（17.9×）
//                                      缓冲 200 ms → 0.65 s（12.3×）
//                                      缓冲 500 ms → 8.24 s（0.97×，正常）
// 判据（铁律 3）：同一段 8 s 音频在 3.2 s 内「播完」在物理上不可能 —— DAC 只能按自己的
// 时钟消费 rate_ 帧/秒。所以这不是"设备很快"，而是**驱动报告的 padding 没有起节流作用**：
// write_available 每拍都算得出「缓冲是空的」，于是把整个文件一口气灌进去；播放进度按
// 写入帧数推进，进度条冲到 100%，听感上是极短的一截 + 大段丢失。
//
// 修法：给写入加一道**物理上限** —— 已写帧数不允许超过「设备按自己的时钟最多能消费的帧数
// + 一个缓冲的余量」。这与驱动是否如实报告 padding 无关，因此对所有后端形态都成立。
// 5% 容差留给真实时钟偏差（本机实测 devrate 100.1~100.4%），再加一个缓冲的启动余量，
// 正常设备永远不会被这道闸卡到（它本来就写不这么快）。
//
// 抽成纯函数只为可测（铁律 3）：tests/test_pace_guard.cpp 直接喂输入，不需要真设备。
//   written        本次写入前已写帧数
//   elapsedSec     本次流从 Start 起的秒数
//   rate           设备采样率（帧/秒）
//   bufferFrames   独占缓冲帧数
// 返回本拍最多还能写多少帧；<0 表示"不限"（参数不足，不做节流）。
inline long long pace_budget(size_t written, double elapsedSec, uint32_t rate,
                             size_t bufferFrames, double tolerance = 1.01) {
    if (rate == 0 || bufferFrames == 0) return -1;
    if (!(elapsedSec >= 0.0) || elapsedSec > 1.0e7) return -1;   // NaN/离谱值：不节流
    const double allowed = elapsedSec * (double)rate * tolerance + (double)bufferFrames;
    if (allowed <= 0.0) return 0;
    const long long budget = (long long)allowed - (long long)written;
    return budget > 0 ? budget : 0;
}

// 设备时钟背压（2026-11-13 ZiSan 1.536 MHz 现场定案）。
// 现场证据（RLPLAYER_CLK_LOG=1，同一端点、同一 30 s 静音素材）：
//   1411200 Hz：devpos 每秒 +1411200，backlog（已写−设备已播）**恒为 141312 = 一个缓冲**
//   1536000 Hz：devpos 每秒 +1536000（设备确实跑在这个率），但 backlog 每秒涨 ~77,000 帧，
//                8 s 从 0 涨到 791,880；同期 GetCurrentPadding 只报 2 万~10 万 ⟹ **padding 严重偏小**。
// 结论：设备没错、率没错，是驱动在 1.5M 档把 padding 报小了，我们的写入只受 5% 容差限制，
// 每秒多写 5%，积压无界增长 ⟹ 跑久了必然在驱动内部溢出丢样（听感=隔一阵「跳」一下）。
//
// 所以补一道**以设备时钟为准的背压**：在飞帧数（已写−设备已播）不得超过 k 个缓冲。
// 取 k=2（而不是 1）是刻意的：正常设备稳态就在 1 个缓冲附近（1411200 实测恒 141312），
// 留一个缓冲的余量才能既兜住积压增长、又不会把正常播放卡成欠载。
// 抽成纯函数只为可测（铁律 3）：tests/test_pace_guard.cpp 直接喂输入，不开设备。
// ★ 额度必须带**时间下限**（2026-11-13 现场第二次踩坑）：
// 只按「2 个缓冲」封顶时，20 ms 缓冲的额度只有 40 ms，而 IAudioClock 位置在某些驱动上
// 按周期/百毫秒量化，一次更新就能让 inflight 瞬间超过额度 ⟹ 每拍都判"满了" ⟹ 流被饿死。
// 实测 1411/20ms 被压到 35.6%（RATECHECK ok=0，devrate=502110），这就是判据本身造成的假故障。
// 因此额度取 max(k×缓冲, rate×0.25s)：既兜住"每秒多写 5%"的无界增长，
// 又给时钟量化留足余量（250 ms 远大于任何合理的量化粒度）。
inline long long clock_room(long long inflight, size_t bufferFrames, uint32_t rate,
                            int k = 2, double minSec = 0.5) {
    if (bufferFrames == 0 || k <= 0) return -1;      // 参数不足 ⟹ 不启用
    long long cap = (long long)bufferFrames * (long long)k;
    if (rate > 0 && minSec > 0.0) {
        const long long floorCap = (long long)((double)rate * minSec);
        if (floorCap > cap) cap = floorCap;
    }
    if (inflight >= cap) return 0;                    // 在飞已满 ⟹ 本拍不写，等设备播
    return cap - inflight;
}

// 最近一次 write_available 的现场数字（WFAIL 明细用；只读，不改变行为）。
struct WriteDetail {
    long long pad = -1, room = -1, per = -1, avail = -1, toWrite = -1;
    long long gbHr = -999;   // IAudioRenderClient::GetBuffer 的 HRESULT（-999 = 本次未调用）
    long long pace = -1;     // pace_budget 给出的本拍上限（-1 = 未启用/不限）
};

// =====================================================================================
// 独占容器的样本装箱（2026-10-25，外部评审 P0-A：容器/有效位错配 → 电平 −48 dBFS）
// =====================================================================================
// 现场形态（容器由 open() 的『格式阶梯』决定，任一组合 Initialize 成功即采用该档）：
//   请求 bits=16 → 驱动拒收 PCM16 时落到 **EXT32/32 float**（本机 TASCAM 实测如此）
//   请求 bits=24 → 可能落到 EXT32容器/24有效 或 EXT32/32 int
// 旧 pack() 把「容器」当成了「请求位深」：float32 分支硬编码 k = 1/8388608（24-bit 定标），
// int32 分支原样搬 src[i]（24-in-32 本该左移 8 位对齐到容器有效位）。于是只要两者不一致：
//   16-bit → float32：满幅 32767/8388608 = 1/256 ⟹ **−48.16 dBFS**（能放，但极小声）
//   24-bit → 32 int ：写在容器低 24 位，驱动按高 24 位解释 ⟹ 同样 −48 dBFS + 末 8 位截断
//   32-bit → float32：同为 −48.16 dBFS
// 内部所有判据（peak/clip/isp 都按请求位深归一化）全部显示正常 —— 与 2026-10-23 共享路径
// 那个 −48 dB 的坑是同一形态（判据掩盖缺陷，铁律 3）。
//
// 正确口径（与共享路径 wasapi_shared.h: put_shared_sample / shared_pack_int32 完全一致）：
//   1) 管线 int32 按【请求位深 srcBits】右对齐 ⟹ 归一化 x = v / 2^(srcBits−1)，乘增益后钳到 ±1
//   2) 按【实际容器】(字节数 / 有效位 / 是否 float) 量化：float32 直接用 x；整型容器量化到
//      容器有效位后**左对齐**到容器字节宽度（24-in-32 的低 8 位恒 0）
//
// 为什么没有直接 include wasapi_shared.h 复用那几个函数：依赖方向是反的
// （wasapi_shared.h:65 包含本文件，为了复用 hr_name / 端点定位；反过来包含会形成循环，
//  两种 include 顺序里必有一种看不到对方）。因此这里保留**唯一一份**表驱动实现，
// 并由 tests/test_wasapi_shared.cpp §1.3c 与共享路径【逐字节对照】——任一侧改了口径，
// 交叉断言立刻失败，不存在"两份实现悄悄漂移"的空间。
struct ExContainer {
    int  bytes   = 4;      // 每样本容器字节数（2 / 3 / 4）
    int  valid   = 32;     // 容器内有效位（16 / 24 / 32）
    bool isFloat = false;  // 容器是 IEEE float32
};

// 与 open() 的格式阶梯一一对应：PCM16 / 紧凑24 / EXT32-24有效 / EXT32-32int / EXT32-32float
inline bool ex_container_known(const ExContainer& c) {
    if (c.isFloat) return c.bytes == 4;
    if (c.bytes == 2) return c.valid == 16;
    if (c.bytes == 3) return c.valid == 24;
    if (c.bytes == 4) return c.valid == 24 || c.valid == 32;
    return false;
}

// 管线 int32（按 srcBits 右对齐）× 增益 → 归一化 double（钳到 ±1.0；非有限值 → 0）
inline double ex_normalize(int32_t v, int srcBits, double gain) {
    double x = (srcBits <= 0 || srcBits >= 32) ? (double)v / 2147483648.0
                                              : (double)v / (double)(1LL << (srcBits - 1));
    x *= gain;
    if (!std::isfinite(x)) return 0.0;
    if (x >  1.0) return  1.0;
    if (x < -1.0) return -1.0;
    return x;
}

// 归一化 → bits 位有符号整型（四舍五入远离零；饱和到 [−2^(bits−1), 2^(bits−1)−1]）
inline int32_t ex_to_bits(double x, int bits) {
    if (bits <= 0 || bits > 32) return 0;
    if (!std::isfinite(x)) return 0;
    if (x >  1.0) x =  1.0;
    if (x < -1.0) x = -1.0;
    const double lim = std::ldexp(1.0, bits - 1);
    double v = x * lim;
    v = (v >= 0.0) ? std::floor(v + 0.5) : std::ceil(v - 0.5);
    if (v >  lim - 1.0) v =  lim - 1.0;
    if (v < -lim)       v = -lim;
    return (int32_t)v;
}

// 单样本写出（小端）；返回写入字节数（0 = 容器未知/空指针，调用方已在 open 拒绝）
inline int ex_put_sample(const ExContainer& c, double x, unsigned char* dst) {
    if (!dst || !ex_container_known(c)) return 0;
    if (c.isFloat) {
        const float f = (float)x;              // x 已在 ±1.0 内
        std::memcpy(dst, &f, sizeof(f));
        return 4;
    }
    int32_t v = 0;
    if (c.bytes == 2)       v = ex_to_bits(x, 16);
    else if (c.bytes == 3)  v = ex_to_bits(x, 24);
    else if (c.valid == 24) v = (int32_t)((int64_t)ex_to_bits(x, 24) * 256);   // 24-in-32：左对齐，低 8 位补零
    else                    v = ex_to_bits(x, 32);
    const uint32_t u = (uint32_t)v;
    for (int i = 0; i < c.bytes; ++i) dst[i] = (unsigned char)((u >> (8 * i)) & 0xFFu);
    return c.bytes;
}

// ★ 整块交错装箱：生产的 pack() **就是**它（tests/test_wasapi_shared.cpp §1.3c 断言的同一个函数）。
inline void ex_pack_int32(const ExContainer& c, int channels, int srcBits, double gain,
                          unsigned char* dst, const int32_t* src, size_t frames) {
    if (!dst || !src || channels <= 0 || !ex_container_known(c)) return;
    const size_t n = frames * (size_t)channels;
    const size_t b = (size_t)c.bytes;
    for (size_t i = 0; i < n; ++i)
        ex_put_sample(c, ex_normalize(src[i], srcBits, gain), dst + i * b);
}

class WasapiOutput {
    friend struct WasapiOutputTestPeer; // Offline COM adapter; no device enumeration/open.
public:
    WasapiOutput() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        comInit_ = SUCCEEDED(hr);
        if (!comInit_ && hr != RPC_E_CHANGED_MODE) throw std::runtime_error("CoInitializeEx 失败");
    }
    ~WasapiOutput() { close(); if (comInit_) CoUninitialize(); }

    WasapiOutput(const WasapiOutput&) = delete;
    WasapiOutput& operator=(const WasapiOutput&) = delete;

    // 探测某设备在【独占模式】下支持的采样率。
    // 只调用 IsFormatSupported —— 不开流、不发声、不接管设备，完全只读。
    // 用途：设备不支持目标采样率时给出可用的替代值，而不是只报一个错误码。
    // Query the explicitly chosen endpoint once per batch, without opening a stream.
    // The caller owns COM initialization.
    static std::vector<bool> probe_exact_formats(const std::string& id,
                                                 const std::vector<ExclusiveFormatRequest>& requests) {
        std::vector<bool> accepted(requests.size());
        if (id.empty()) return accepted;
        IMMDeviceEnumerator* enumerator = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator))))
            return accepted;
        const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, id.c_str(), -1, nullptr, 0);
        std::wstring wideId(static_cast<size_t>(length), L'\0');
        IMMDevice* device = nullptr;
        if (length > 0 && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, id.c_str(), -1, wideId.data(), length))
            enumerator->GetDevice(wideId.c_str(), &device);
        enumerator->Release();
        if (!device) return accepted;
        IAudioClient* client = nullptr;
        device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
        device->Release();
        if (!client) return accepted;
        for (size_t i = 0; i < requests.size(); ++i) {
            const auto& request = requests[i];
            for (const auto& container : exclusive_formats) {
                if (!supports_exclusive_format(container, request.bits, request.policy)) continue;
                auto format = exclusive_format(container, request.rate, request.channels);
                if (client->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, &format.Format, nullptr) == S_OK) {
                    accepted[i] = true;
                    break;
                }
            }
        }
        client->Release();
        return accepted;
    }

    static std::vector<uint32_t> exclusive_rates(const std::string& deviceId, int bits = 24, int channels = 2) {
        std::vector<uint32_t> ok;
        HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        // S_FALSE = 本线程已初始化（同一模式），此时并没有增加引用计数：再 CoUninitialize
        // 会把播放线程的 COM 直接关掉（后续 Initialize 报 CO_E_NOTINITIALIZED）。
        // 只有 S_OK 才是「本次调用真的初始化了」。
        const bool own = (ci == S_OK);
        if (FAILED(ci) && ci != RPC_E_CHANGED_MODE) return ok;

        IMMDeviceEnumerator* en = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                       __uuidof(IMMDeviceEnumerator), (void**)&en)) && en) {
            IMMDevice* dev = nullptr;
            if (deviceId.empty()) {
                en->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
            } else {
                IMMDeviceCollection* col = nullptr;
                if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) && col) {
                    UINT32 n = 0; col->GetCount(&n);
                    for (UINT32 i = 0; i < n && !dev; ++i) {
                        IMMDevice* d = nullptr;
                        if (FAILED(col->Item(i, &d)) || !d) continue;
                        LPWSTR id = nullptr;
                        if (SUCCEEDED(d->GetId(&id)) && id) {
                            char buf[1024] = {0};
                            WideCharToMultiByte(CP_UTF8, 0, id, -1, buf, sizeof(buf) - 1, nullptr, nullptr);
                            if (deviceId == buf) dev = d; else d->Release();
                            CoTaskMemFree(id);
                        } else d->Release();
                    }
                    col->Release();
                }
            }
            if (dev) {
                IAudioClient* ac = nullptr;
                if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac)) && ac) {
                    // 2026-11-13（ZiSan UAC2 真机）：旧列表漏了 1411200（44.1k 族 32×）。
                    // 用户用 HQPlayer 实测这台机器 1411200 / 1536000 都能出声，而我们的探测
                    // 因为候选表里没有 1411200，永远报“不支持”，随后拒绝播放 —— 这是**查询口径的假上限**，
                    // 与 ASIO 侧 2026-11-01 补 1411200/1536000 是同一个 bug 的 WASAPI 分支。
                    static const uint32_t cand[] = { 44100, 48000, 88200, 96000, 176400, 192000,
                                                     352800, 384000, 705600, 768000,
                                                     1411200, 1536000 };
                    // ★ 2026-10-23 真机 DEBUG（wasapi_ex_probe 实测 TASCAM Portacapture X8）：
                    //   紧凑 24(blockAlign=ch*3) → OK；EXT32/32 float → OK；PCM16/EXT16/EXT32int/EXT32容器24 → UNSUPPORTED
                    // 而 UltraLite-mk5 恰好相反（只认 32 容器 + 24 有效）。**没有一种形态通吃**，
                    // 所以探测也必须是「格式阶梯」：哪种形态在该设备上被接受就用哪种列采样率。
                    struct ProbeFmt { int cont; int valid; bool flt; };
                    std::vector<ProbeFmt> pf;
                    if (bits <= 16) {
                        pf.push_back({ 2, 16, false });
                        pf.push_back({ 4, 32, true });
                    } else {
                        pf.push_back({ 3, 24, false });   // 紧凑 24（本机只认这个）
                        pf.push_back({ 4, 32, true });    // float32
                        pf.push_back({ 4, 24, false });   // 32 容器 + 24 有效（UltraLite）
                        pf.push_back({ 4, 32, false });   // 32 int
                    }
                    for (const auto& f : pf) {
                        if (!ok.empty()) break;           // 已有可用形态，不再试后面的
                        WAVEFORMATEXTENSIBLE wfx{};
                        wfx.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
                        wfx.Format.nChannels = (WORD)channels;
                        wfx.Format.nSamplesPerSec = 48000;
                        wfx.Format.wBitsPerSample = (WORD)(f.flt ? 32 : f.cont * 8);
                        wfx.Format.nBlockAlign = (WORD)(channels * f.cont);
                        wfx.Format.nAvgBytesPerSec = 48000 * wfx.Format.nBlockAlign;
                        wfx.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
                        wfx.Samples.wValidBitsPerSample = (WORD)(f.flt ? 32 : f.valid);
                        wfx.dwChannelMask = channel_mask_for(channels);
                        wfx.SubFormat = f.flt ? KSDATAFORMAT_SUBTYPE_IEEE_FLOAT : KSDATAFORMAT_SUBTYPE_PCM;
                        for (uint32_t r : cand) {
                            wfx.Format.nSamplesPerSec = r;
                            wfx.Format.nAvgBytesPerSec = r * wfx.Format.nBlockAlign;
                            if (ac->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE,
                                                      (WAVEFORMATEX*)&wfx, nullptr) == S_OK) ok.push_back(r);
                        }
                    }
                    ac->Release();
                }
                dev->Release();
            }
            en->Release();
        }
        if (own) CoUninitialize();
        return ok;
    }

    // 结构化格式探测（HF-01/02）：按端点 id 或友好名找设备，检查 DEVICE_STATE，
    // 再对 16/24/32-bit 各跑一遍独占支持率列表（内部复用 exclusive_rates 的只读探测）。
    // 找不到端点时 endpointAlive=false 且三个列表为空，如实返回；不做任何回退决策。
    static FormatProbe probe_formats(const std::string& deviceFriendlyNameOrId) {
        FormatProbe p;
        const auto devs = enumerate(eRender);   // 含 ACTIVE/DISABLED/NOTPRESENT/UNPLUGGED 全状态
        const DeviceInfo* found = nullptr;
        for (const auto& d : devs) {
            if ((!deviceFriendlyNameOrId.empty() && d.id == deviceFriendlyNameOrId) ||
                (!d.name.empty() && d.name == deviceFriendlyNameOrId)) { found = &d; break; }
        }
        if (!found) return p;                    // 找不到：如实返回空探测结果
        p.deviceId     = found->id;
        p.friendlyName = found->name;
        p.endpointAlive = (found->state == DEVICE_STATE_ACTIVE);
        if (!p.endpointAlive) return p;          // 禁用/拔出：支持列表无从谈起
        p.rates16 = exclusive_rates(p.deviceId, 16, 2);
        p.rates24 = exclusive_rates(p.deviceId, 24, 2);
        p.rates32 = exclusive_rates(p.deviceId, 32, 2);
        return p;
    }

    // 输入端点（线路输入 / 麦克风 / 回环）
    static std::vector<DeviceInfo> enumerate_capture() { return enumerate(eCapture); }

    // 2026-11-02（用户 261102-01 #1：「连麦时 RLP 把语音应用切了」）：
    //   独占模式是"抢设备"——一旦拿到，别的程序（会议/语音）的流就被废掉。
    //   这里先问一句"这个端点上还有没有**别人**的活动会话"，有就别抢，改走共享。
    //   返回"其他进程的活动会话数"（不含自己；拿不到会话信息时返回 0 = 不阻拦）。
    static int endpoint_other_active_sessions(const std::string& deviceId) {
        // 2026-11-02：这里曾在实测里恒返回 0 —— 真因是播放线程**没做过 CoInitializeEx**，
        //   CoCreateInstance 直接 CO_E_NOTINITIALIZED（与 261028-01 的 ASIO 枚举失败同源）。
        //   现地补一个 RAII：本线程没初始化就自己初始化，函数结束再撤（已初始化过则不动）。
        struct CoGuard {
            bool own = false;
            CoGuard() {
                const HRESULT h = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                own = SUCCEEDED(h);
            }
            ~CoGuard() { if (own) CoUninitialize(); }
        } coGuard;
        IMMDeviceEnumerator* en = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    __uuidof(IMMDeviceEnumerator), (void**)&en)) || !en) return 0;
        IMMDevice* dev = nullptr;
        HRESULT hr;
        if (deviceId.empty()) {
            hr = en->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
        } else {
            const int wlen = MultiByteToWideChar(CP_UTF8, 0, deviceId.c_str(), -1, nullptr, 0);
            std::wstring wid(wlen > 0 ? (size_t)wlen : 0, L'\0');
            if (wlen > 1) MultiByteToWideChar(CP_UTF8, 0, deviceId.c_str(), -1, wid.data(), wlen);
            hr = en->GetDevice(wid.c_str(), &dev);
        }
        en->Release();
        if (FAILED(hr) || !dev) return 0;

        int busy = 0;
        IAudioSessionManager2* mgr = nullptr;
        if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&mgr)) && mgr) {
            IAudioSessionEnumerator* sess = nullptr;
            if (SUCCEEDED(mgr->GetSessionEnumerator(&sess)) && sess) {
                int cnt = 0;
                sess->GetCount(&cnt);
                const DWORD self = GetCurrentProcessId();
                for (int i = 0; i < cnt; ++i) {
                    IAudioSessionControl* ctl = nullptr;
                    if (FAILED(sess->GetSession(i, &ctl)) || !ctl) continue;
                    AudioSessionState st = AudioSessionStateInactive;
                    ctl->GetState(&st);
                    DWORD pid = 0;
                    IAudioSessionControl2* c2 = nullptr;
                    if (SUCCEEDED(ctl->QueryInterface(__uuidof(IAudioSessionControl2), (void**)&c2)) && c2) {
                        c2->GetProcessId(&pid);
                        c2->Release();
                    }
                    // pid==0 的系统会话（如"系统声音"）不算：它没有独占诉求
                    if (st == AudioSessionStateActive && pid != 0 && pid != self) ++busy;
                    ctl->Release();
                }
                sess->Release();
            }
            mgr->Release();
        }
        dev->Release();
        return busy;
    }

    // flow = eRender（默认，输出端点）或 eCapture（输入端点）
    static std::vector<DeviceInfo> enumerate(EDataFlow flow = eRender) {
        std::vector<DeviceInfo> out;
        // 静态方法不会走构造函数，必须自己初始化 COM（曾因此列出 0 个端点）
        HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        // 同上：S_FALSE 表示已初始化，不能再 CoUninitialize（否则会把播放线程的 COM 关掉）。
        // C3 端点消失检测在播放线程里反复调本函数，这个区分因此变成硬要求。
        const bool own = (ci == S_OK);
        if (FAILED(ci) && ci != RPC_E_CHANGED_MODE) return out;

        IMMDeviceEnumerator* en = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    __uuidof(IMMDeviceEnumerator), (void**)&en))) return out;
        IMMDevice* def = nullptr;
        en->GetDefaultAudioEndpoint(flow, eConsole, &def);
        LPWSTR defId = nullptr;
        if (def) def->GetId(&defId);

        IMMDeviceCollection* col = nullptr;
        if (SUCCEEDED(en->EnumAudioEndpoints(flow,
                DEVICE_STATE_ACTIVE | DEVICE_STATE_DISABLED | DEVICE_STATE_NOTPRESENT | DEVICE_STATE_UNPLUGGED, &col))) {
            UINT32 n = 0; col->GetCount(&n);
            for (UINT32 i = 0; i < n; ++i) {
                IMMDevice* d = nullptr;
                if (FAILED(col->Item(i, &d)) || !d) continue;
                DeviceInfo di;
                d->GetState(&di.state);
                LPWSTR id = nullptr;
                if (SUCCEEDED(d->GetId(&id)) && id) {
                    char buf[1024] = {0};
                    WideCharToMultiByte(CP_UTF8, 0, id, -1, buf, sizeof(buf), nullptr, nullptr);
                    di.id = buf;
                    if (defId && wcscmp(id, defId) == 0) di.isDefault = true;
                }
                IPropertyStore* ps = nullptr;
                if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps))) {
                    PROPVARIANT v; PropVariantInit(&v);
                    if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR) {
                        char buf[512] = {0};
                        WideCharToMultiByte(CP_UTF8, 0, v.pwszVal, -1, buf, sizeof(buf), nullptr, nullptr);
                        di.name = buf;
                    }
                    PropVariantClear(&v);
                    ps->Release();
                }
                out.push_back(std::move(di));
                if (id) CoTaskMemFree(id);
                d->Release();
            }
            col->Release();
        }
        if (defId) CoTaskMemFree(defId);
        if (def) def->Release();
        en->Release();
        if (own) CoUninitialize();
        return out;
    }

    // bits: 16 / 24 / 32（24 为紧凑 3 字节；设备普遍只接受 24 或 32）
    // bufferMs: 缓冲时长；独占模式下必须与周期相等，内部按此实现
    // fail（HF-01/02，可选出参，默认 nullptr）: 失败路径带回请求格式、支持列表、
    //       HRESULT 文本与端点 id —— 错误不再只剩一个 UNSUPPORTED_FORMAT。
    bool open(const std::string& deviceId, uint32_t rate, int channels, int bits, double bufferMs = 100.0,
              OpenFail* fail = nullptr, ExclusiveFormatPolicy policy = ExclusiveFormatPolicy::Legacy) {
        close();
        eventMode_ = false;
        initRecipeIndex_ = -1;
        initRecipe_.clear();
        realigned_ = false;   // 对齐重试只描述本次 open，不能从上次打开残留下来
        rate_ = rate; channels_ = channels; bits_ = bits;

        auto fillFail = [&](const std::string& hrTxt) {
            if (!fail) return;
            char rb[128];
            std::snprintf(rb, sizeof(rb), "rate=%u ch=%d bits=%d buf=%.1fms",
                          (unsigned)rate, channels, bits, bufferMs);
            fail->request = rb;
            fail->hresultText = hrTxt;
            fail->deviceId = deviceId;
            std::string lst;
            for (uint32_t r : exclusive_rates(deviceId, bits, channels)) {
                if (!lst.empty()) lst += "/";
                lst += std::to_string(r);
            }
            fail->supportedList = lst;   // 空 = 该位深下没有独占支持率，或端点不可用
        };

        IMMDeviceEnumerator* en = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                    __uuidof(IMMDeviceEnumerator), (void**)&en))) {
            lastErr_ = "枚举器创建失败"; fillFail(lastErr_); return false;
        }
        IMMDevice* dev = nullptr;
        HRESULT hr;
        if (deviceId.empty()) {
            hr = en->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
        } else {
            int wlen = MultiByteToWideChar(CP_UTF8, 0, deviceId.c_str(), -1, nullptr, 0);
            std::wstring wid((size_t)wlen, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, deviceId.c_str(), -1, wid.data(), wlen);
            hr = en->GetDevice(wid.c_str(), &dev);
        }
        en->Release();
        if (FAILED(hr) || !dev) {
            char hb[64]; std::snprintf(hb, sizeof(hb), "0x%08lX %s(GetDevice/GetDefaultAudioEndpoint)",
                                       (unsigned long)(unsigned)hr, hr_name(hr));
            lastErr_ = "打开端点失败"; fillFail(hb); return false;
        }

        // 用 RAII 持有设备指针：对齐重试（配方 5）需要拿 dev 重新 Activate 一个新 client，
        // 所以不能在 Activate 之后立刻 Release（原实现在这里就释放了，导致那条分支永远无法真正重试）。
        struct DevRel { IMMDevice* d; ~DevRel() { if (d) d->Release(); } } devRel{ dev };
        activeDeviceName_.clear();
        IPropertyStore* properties = nullptr;
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &properties)) && properties) {
            PROPVARIANT name;
            PropVariantInit(&name);
            if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &name)) && name.vt == VT_LPWSTR && name.pwszVal) {
                char value[512]{};
                if (WideCharToMultiByte(CP_UTF8, 0, name.pwszVal, -1, value, sizeof(value), nullptr, nullptr))
                    activeDeviceName_ = value;
            }
            PropVariantClear(&name);
            properties->Release();
        }
        hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac_);
        if (FAILED(hr) || !ac_) {
            char hb[64]; std::snprintf(hb, sizeof(hb), "0x%08lX %s(Activate)",
                                       (unsigned long)(unsigned)hr, hr_name(hr));
            lastErr_ = "Activate(IAudioClient) 失败"; fillFail(hb); return false;
        }

        // ---------------- 独占格式阶梯（2026-10-23 真机 DEBUG 修复）----------------
        // 现场证据（TASCAM Portacapture X8，build\wasapi_ex_probe.exe 实测，只 Initialize 不出声）：
        //   PCM16 / EXT16       44.1k,48k → 0x88890008 UNSUPPORTED_FORMAT
        //   EXT24/24 紧凑(3字节) 44.1k,48k → **S_OK**
        //   EXT32容器/24有效     44.1k,48k → 0x88890008
        //   EXT32/32 int         44.1k,48k → 0x88890008
        //   EXT32/32 float       44.1k,48k → **S_OK**
        // 也就是说：PR #1 那句「独占只认 32 位容器 + 24 位有效」只对 UltraLite-mk5 成立，
        // 对本机 TASCAM 恰好相反 —— 它只认**紧凑 24**（或 float32）。写死单一形态必然有一批设备放不出来，
        // 1.3.x「无法播放」就是这么来的（Initialize 全部配方失败 → 回退共享也被同样格式挡）。
        // 因此这里改成：格式阶梯 × 配方阶梯，任一组合 Initialize 成功即采用，并如实记录选了哪种。
        ExclusiveContainer fmts[5];
        int nFmt = 0;
        if (policy != ExclusiveFormatPolicy::Legacy) {
            for (const auto& container : exclusive_formats)
                if (supports_exclusive_format(container, bits, policy)) fmts[nFmt++] = container;
        } else if (bits <= 16) {
            fmts[nFmt++] = exclusive_formats[0];
            fmts[nFmt++] = exclusive_formats[4];
        } else {
            // 24-bit 源：紧凑 24 优先（多数消费/半专业驱动只认它），再 float32，再 32/24，最后 32 int
            fmts[nFmt++] = exclusive_formats[1];
            fmts[nFmt++] = exclusive_formats[4];
            fmts[nFmt++] = exclusive_formats[2];
            fmts[nFmt++] = exclusive_formats[3];
        }

        // 统计本机 RLPlayer.exe 实例数：DEVICE_IN_USE 时用来提示"旧版本还开着"。
        auto count_player_instances = []() -> int {
            int n = 0;
            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            if (snap == INVALID_HANDLE_VALUE) return 0;
            PROCESSENTRY32W pe{};
            pe.dwSize = sizeof(pe);
            if (Process32FirstW(snap, &pe)) {
                do {
                    // 界面进程与后端进程都要算：独占流在 rtaweb 里，但用户看到的是 RLPlayer
                    if (_wcsicmp(pe.szExeFile, L"RLPlayer.exe") == 0 ||
                        _wcsicmp(pe.szExeFile, L"rtaweb.exe") == 0) ++n;
                } while (Process32NextW(snap, &pe));
            }
            CloseHandle(snap);
            return n;
        };
        ev_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        REFERENCE_TIME dur = (REFERENCE_TIME)(bufferMs * 10000.0);
        struct Try { REFERENCE_TIME buf; REFERENCE_TIME per; DWORD flags; const char* why; };
        // ★ 2026-10-24 真机定案（iBasso DC-Elite，用户确认听感）：
        //   「轮询」优先，「事件回调」降到兜底。理由（全部实测）：
        //   1) 这个驱动的 EVENTCALLBACK 只在**整个缓冲播完**时才发一次事件
        //      （evint 恒等于缓冲时长：100ms 缓冲→100ms，500ms→500ms，而不是设备周期 10ms），
        //      于是每次都必须在缓冲边界整块重填，边界处产生断点 —— 听感「哒哒声」，
        //      且频率与缓冲大小成反比（用户实听确认：500ms 缓冲时明显变慢）。
        //   2) 轮询模式下按可用空间细写（实测平均每次 261 帧，而不是 4800），
        //      缓冲始终不触底（dry=0/dryms=0），用户实听确认「干净了」。
        //   3) 旧的轮询配方其实**从来没成功过**：SetEventHandle 被无条件下调用，
        //      没有事件句柄的流必然失败（见下方配方 2 的守卫修复）。
        // 需要事件模式的场合仍可用：RTA_WASAPI_EVENT=1 时把事件配方提前。
        static const bool preferEvent = [] {
            const char* v = std::getenv("RTA_WASAPI_EVENT");
            return v && v[0] == '1';
        }();
        // ★ 2026-11-02（用户真机：3.1.9「全部配方 DEVICE_IN_USE，无法播放」）：
        //   ① 配方顺序把 periodicity=0 排在最前，而本机 TASCAM 对「buffer=dur, per=0」直接回
        //      DEVICE_IN_USE（wasapi_ex_probe 实测：同格式 per=dur = S_OK，per=0 = 0x8889000A）
        //      ⟹ 第一条就"看起来被独占"，后面能成功的配方永远轮不到。
        //   ② 更关键：MSDN 要求 Initialize 失败后 **Release + 重新 Activate** 才能再 Initialize；
        //      旧实现整轮复用同一个 ac_，第一次失败后所有重试都可能被记成 DEVICE_IN_USE
        //      （对齐分支的注释早就写过同样的坑，只是没修主循环）。
        //   ⟹ 现在：period=dur 的组合排前面，且每次尝试都换新 client。
        const Try triesEventFirst[] = {
            { dur, dur, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, "buffer=period=xxxms,event" },
            { dur, 0,   AUDCLNT_STREAMFLAGS_EVENTCALLBACK, "buffer=xxxms,period=驱动默认,event" },
            { 0,   0,   AUDCLNT_STREAMFLAGS_EVENTCALLBACK, "buffer/period 全默认,event" },
            { dur, dur, 0,                                 "buffer=period=xxxms,轮询" },
            { dur, 0,   0,                                 "buffer=xxxms,period默认,轮询" },
            { 0,   0,   0,                                 "全默认,轮询" },
        };
        const Try triesPollFirst[] = {
            { dur, dur, 0,                                 "buffer=period=xxxms,轮询" },
            { dur, 0,   0,                                 "buffer=xxxms,period默认,轮询" },
            { 0,   0,   0,                                 "全默认,轮询" },
            { dur, dur, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, "buffer=period=xxxms,event" },
            { dur, 0,   AUDCLNT_STREAMFLAGS_EVENTCALLBACK, "buffer=xxxms,period=驱动默认,event" },
            { 0,   0,   AUDCLNT_STREAMFLAGS_EVENTCALLBACK, "buffer/period 全默认,event" },
        };
        const Try* tries = preferEvent ? triesEventFirst : triesPollFirst;
        const int nTries = 6;
        std::string trialLog;
        hr = E_FAIL;
        const char* fmtUsed = "";
        // ★ 2026-10-24 实验：RTA_FORCE_POLL=1 时跳过事件回调配方，只用轮询。
        // DC-Elite 实测事件只在「整个缓冲播完」才来一次（evint 恒等于缓冲时长），
        // 于是每次都必须在边界处整块重填 ⟹ 边界断音。轮询模式下我们自己按余量补写。
        static const bool forcePoll = [] {
            const char* v = std::getenv("RTA_FORCE_POLL");
            return v && v[0] == '1';
        }();
        for (int fi = 0; fi < nFmt; ++fi) {
          const auto& F = fmts[fi];
          wfx_ = exclusive_format(F, rate, channels);
          if (fi > 0) trialLog += std::string("[换格式 ") + F.tag + "] ";
        for (int ti = 0; ti < nTries; ++ti) {
            const Try& t = tries[ti];
            if (forcePoll && (t.flags & AUDCLNT_STREAMFLAGS_EVENTCALLBACK)) continue;   // 只走轮询
            // 每条配方都用**全新的** IAudioClient（MSDN：Initialize 失败后必须 Release+Activate，
            // 复用同一个 client 再 Initialize 会拿到 DEVICE_IN_USE / BUFFER_SIZE_ERROR）。
            if (ti > 0 || fi > 0) {
                if (ac_) { ac_->Release(); ac_ = nullptr; }
                const HRESULT hra = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac_);
                if (FAILED(hra) || !ac_) {
                    char b[96];
                    std::snprintf(b, sizeof(b), "[%s -> Activate 0x%08lX]", t.why, (unsigned long)(unsigned)hra);
                    trialLog += b;
                    hr = hra;
                    continue;
                }
            }
            hr = ac_->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, t.flags, t.buf, t.per,
                                 (WAVEFORMATEX*)&wfx_, nullptr);
            {
                char b[160];
                std::snprintf(b, sizeof(b), "[%s -> 0x%08lX %s] ",
                              t.why, (unsigned long)(unsigned)hr, hr_name(hr));
                trialLog += b;
            }
            if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {        // 配方 5：按实际缓冲对齐后重试
                // ★ 必须换一个**新的** IAudioClient：微软文档要求 Release 后重新 Activate，
                // 复用同一个 client 重试只会得到 AUDCLNT_E_BUFFER_SIZE_ERROR（0x88890016）。
                // 2026-10-23 实测：对齐后 periodicity 仍取对齐时长（不是 0），返回 S_OK。
                UINT32 aligned = 0;
                if (SUCCEEDED(ac_->GetBufferSize(&aligned)) && aligned) {
                    const REFERENCE_TIME d2 =
                        (REFERENCE_TIME)(10000.0 * 1000.0 * (double)aligned / (double)rate + 0.5);
                    ac_->Release();
                    ac_ = nullptr;
                    HRESULT hr2 = E_FAIL;
                    if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac_)) && ac_) {
                        hr2 = ac_->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, t.flags, d2, d2,
                                              (WAVEFORMATEX*)&wfx_, nullptr);
                    }
                    {
                        char b[160];
                        std::snprintf(b, sizeof(b), "[对齐 %u 帧(%lldus),新client -> 0x%08lX %s] ",
                                      (unsigned)aligned, (long long)d2,
                                      (unsigned long)(unsigned)hr2, hr_name(hr2));
                        trialLog += b;
                    }
                    if (hr2 == S_OK) { realigned_ = true; initRecipeIndex_ = ti; hr = S_OK; break; }
                    hr = hr2;
                }
            }
            if (hr == S_OK) { initRecipeIndex_ = ti; break; }
        }
          if (hr == S_OK) { fmtUsed = F.tag; break; }   // 该格式成功 → 不再试后面的格式
        }
        if (hr != S_OK) {
            // 2026-11-02：把"看起来被独占"与"格式不支持"分开说清。
            //   现场：用户只看到 15 段 0x8889000A，以为软件坏了；实际这台设备对
            //   「buffer=dur, per=0」就是回 DEVICE_IN_USE（探测工具同样复现）。
            const bool anyInUse = trialLog.find("DEVICE_IN_USE") != std::string::npos;
            std::string hint;
            if (anyInUse) {
                // 2026-11-02 用户真机：升级后没关旧版本，两个实例抢独占 ⟹ 新实例 15 段全 DEVICE_IN_USE。
                // 启动器对"另一版本"是**故意不接管**的（避免拿旧界面骗人），于是两个实例可能同时在跑。
                const int players = count_player_instances();
                if (players > 1) {
                    hint = "。检测到 " + std::to_string(players) +
                           " 个 RLPlayer 实例在运行 —— 旧版本可能还占着设备，请先退出它";
                } else {
                    hint = "。提示：设备若真被独占，请关掉另一个播放器 / 浏览器 / 会议软件；"
                           "否则请在 设置→输出 换一个端点，或把后端切到「WASAPI 共享」";
                }
            }
            lastErr_ = std::string("Initialize 失败（全部格式×配方）：") + trialLog + hint;
            fillFail(trialLog.c_str());   // HF-01：把请求格式与该位深的实际独占支持列表带出去
            close(); return false;
        }
        // 记下真正被驱动接受的格式（进 note / 日志，避免以后再靠猜）
        {
            for (int fi = 0; fi < nFmt; ++fi) {
                if (std::strcmp(fmts[fi].tag, fmtUsed) == 0) {
                    // 记录【容器】三要素（字节数 / 有效位 / 是否 float），pack() 只认这三个数，
                    // 不再拿 bits_（请求位深）冒充它 —— P0-A 的根因就是这两者被当成了一回事。
                    fmtc_.bytes   = fmts[fi].contBytes;
                    fmtc_.valid   = fmts[fi].valid;
                    fmtc_.isFloat = fmts[fi].flt;
                    break;
                }
            }
            fmtNote_ = std::string("独占格式=") + fmtUsed;
            lastErr_.clear();
        }

        // 配方 2：SetEventHandle 在 Initialize 之后
        // ★ 2026-10-24 真 bug：只有带 EVENTCALLBACK 的流才有事件句柄。
        // 以前无条件调用 ⟹ 轮询配方（flags=0）**必然**在这里失败，
        // 于是「事件模式不可用就退回轮询」这条兜底从来没生效过（实测 DC-Elite：
        // 报 "SetEventHandle 失败"，然后整条独占路径被判死、回退共享）。
        eventMode_ = (tries[initRecipeIndex_].flags & AUDCLNT_STREAMFLAGS_EVENTCALLBACK) != 0;
        if (eventMode_) {
            hr = ac_->SetEventHandle(ev_);
            if (FAILED(hr)) {
                char hb[64]; std::snprintf(hb, sizeof(hb), "0x%08lX %s",
                                           (unsigned long)(unsigned)hr, hr_name(hr));
                lastErr_ = std::string("SetEventHandle 失败: ") + hr_name(hr);
                fillFail(hb); close(); return false;
            }
        }

        ac_->GetBufferSize(&bufferFrames_);
        { REFERENCE_TIME p = 0, mp = 0; ac_->GetDevicePeriod(&p, &mp); period_ = p; }
        // C2：初始化配方必须写【真实毫秒数】。旧实现把配方标签写死成 "buffer=period=100ms"，
        // 于是请求 20ms 时日志里仍显示 100ms —— 这次欠载排查就被它误导过。
        {
            const DWORD fl = (initRecipeIndex_ >= 0) ? tries[initRecipeIndex_].flags : 0u;
            char rb[200];
            std::snprintf(rb, sizeof(rb), "buffer=%.1fms(%u帧),period=%.1fms,%s%s",
                          rate_ ? 1000.0 * (double)bufferFrames_ / (double)rate_ : 0.0,
                          (unsigned)bufferFrames_,
                          (double)period_ / 10000.0,
                          (fl & AUDCLNT_STREAMFLAGS_EVENTCALLBACK) ? "event" : "poll",
                          realigned_ ? ",realigned" : "");
            initRecipe_ = rb;
        }
        if (FAILED(ac_->GetService(__uuidof(IAudioRenderClient), (void**)&rc_)) || !rc_) {
            lastErr_ = "GetService(IAudioRenderClient) 失败"; fillFail(lastErr_); close(); return false;
        }
        ac_->GetService(__uuidof(IAudioClock), (void**)&clock_);   // 可选，用于统计
        return true;
    }

    bool start() {
        if (!ac_ || !rc_) return false;
        // 不做预填充：改用 GetCurrentPadding 驱动写入后，首事件必须能写入数据
        // （预填充会让首事件 padding==bufferFrames ⟹ 可用空间为 0 ⟹ 跳过 ⟹ 流饥饿停摆）
        written_ = 0;
        HRESULT hr = ac_->Start();
        if (FAILED(hr)) { lastErr_ = std::string("Start 失败: ") + hr_name(hr); return false; }
        LARGE_INTEGER f, t; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t);
        qpcFreq_ = f.QuadPart; qpcStart_ = t.QuadPart;
        running_ = true;
        return true;
    }

    // 写入交错整数样本（每样本 int32，按 bits_ 决定取值域）。
    // 返回真正写入的帧数。必须由调用方循环喂满。
    size_t write(const int32_t* interleaved, size_t frames) {
        if (!running_ || frames == 0) return 0;
        size_t done = 0;
        while (done < frames) {
            const size_t chunk = std::min(frames - done, (size_t)bufferFrames_);
            BYTE* data = nullptr;
            if (FAILED(rc_->GetBuffer((UINT32)chunk, &data))) break;
            pack(data, interleaved + done * (size_t)channels_, chunk);
            if (FAILED(rc_->ReleaseBuffer((UINT32)chunk, 0))) break;
            written_ += chunk;
            done += chunk;
            if (chunk == (size_t)bufferFrames_) break;   // 一次事件写一个缓冲
        }
        return done;
    }

    // 暂停 / 继续：用 IAudioClient::Stop / Start。
    // 这与「跳过事件不写」完全不同 —— 后者会让驱动永久停止发事件（Round 6 实测），
    // 而 Stop/Start 是 WASAPI 的合法暂停路径。
    bool pause() { return ac_ && ac_->Stop() == S_OK; }
    bool resume() { return ac_ && ac_->Start() == S_OK; }
    // 清空设备内部缓冲 —— 跳转(seek)前必须先 Reset，否则旧数据会继续播出来
    bool reset() { return ac_ && ac_->Reset() == S_OK; }

    // 实时音量微调（相对"播放起点"的差值，单位 dB）。
    // 之所以做成「差值」而不是绝对值：绝对音量在 DSP 里已经带抖动做过一次（音质正确的那条路），
    // 这里只负责拖动滑块时的即时响应。差值为 0 时 gain_=1.0，pack 完全走原路径，逐位不变。
    void set_live_gain_db(double db) {
        if (db <= -144.0) { gain_ = 0.0; return; }
        gain_ = (db == 0.0) ? 1.0 : std::pow(10.0, db / 20.0);
    }

    // 等待下一次"需要数据"的信号
    bool wait_event(int timeoutMs = 500) {
        if (!ev_) return false;
        return WaitForSingleObject(ev_, (DWORD)timeoutMs) == WAIT_OBJECT_0;
    }

    // ★ 正确模型：按设备【实际消耗】写入，而不是"每个事件写满一个缓冲"。
    //   实测：本机事件间隔约 95 ms，而缓冲时长 100 ms——按事件写满会超额写入约 9%，
    //   多出的数据会被驱动丢弃（等于丢样/跳音）。
    //   这里以 IAudioClock 位置为准：保持"已写入"恰好领先"已播放"一个缓冲深度。
    //   返回本次写入的帧数（0 表示设备尚未消耗、本次无需写入）。
    size_t pump_consumed(const int32_t* src, size_t totalFrames, size_t& cursor) {
        if (!running_) return 0;
        // 用 GetCurrentPadding 求"缓冲里还有多少未被消耗"，据此算出可用空间。
        // 这比 IAudioClock 位置可靠：实测位置计数被量化到缓冲边界，
        // 在事件之间根本不推进，用它做节流会把每个事件都判成"未消耗"而饿死流。
        UINT32 pad = 0;
        if (FAILED(ac_->GetCurrentPadding(&pad))) pad = 0;
        lastPad_ = (long long)pad;
        if (pad > bufferFrames_) pad = bufferFrames_;
        long long toWrite = (long long)bufferFrames_ - (long long)pad;
        if (toWrite <= 0) { skips_++; return 0; }
        if (cursor < totalFrames) {
            const size_t avail = totalFrames - cursor;
            if ((size_t)toWrite > avail) toWrite = (long long)avail;
        }
        if (toWrite <= 0) return 0;

        BYTE* data = nullptr;
        lastTw_ = (long long)toWrite; lastTotal_ = (long long)totalFrames; lastCursor_ = (long long)cursor;
        HRESULT gb = rc_->GetBuffer((UINT32)toWrite, &data);
        lastGbHr_ = (long long)gb;
        if (FAILED(gb)) return 0;
        pack(data, src + cursor * (size_t)channels_, (size_t)toWrite);
        if (FAILED(rc_->ReleaseBuffer((UINT32)toWrite, 0))) return 0;
        written_ += (size_t)toWrite;
        cursor += (size_t)toWrite;
        return (size_t)toWrite;
    }

    // 严格按"一个周期"写。独占 + 事件回调模式下 GetBuffer 的帧数【必须是周期长度的整数倍】，
    // 否则返回 AUDCLNT_E_BUFFER_SIZE_ERROR(0x88890016) 且一个字节都不写 ——
    // 表现为"播放中但进度永远 0 秒"（本轮踩到）。旧版侥幸没触发，是因为它每次正好有整周期数据。
    size_t write_one_period(const int32_t* src, size_t availFrames) {
        if (!running_) return 0;
        UINT32 pad = 0;
        if (FAILED(ac_->GetCurrentPadding(&pad))) pad = 0;
        lastPad_ = (long long)pad;
        if (pad != 0) return 0;                       // 设备还没把上一周期播完
        if (availFrames < (size_t)bufferFrames_) return 0;
        BYTE* data = nullptr;
        const HRESULT gb = rc_->GetBuffer(bufferFrames_, &data);
        lastGbHr_ = (long long)gb;
        if (FAILED(gb) || !data) return 0;
        pack(data, src, (size_t)bufferFrames_);
        if (FAILED(rc_->ReleaseBuffer(bufferFrames_, 0))) return 0;
        written_ += (size_t)bufferFrames_;
        return (size_t)bufferFrames_;
    }

    // 按"设备实际可用空间"写入（write_one_period 只在 pad==0 时写，遇到
    // 设备周期 < 缓冲时长的驱动会频繁写不进去，实测 w0 高达 1000+）。
    // 每次事件尽量把缓冲补满，但保持周期整数倍；返回实际写入帧数。
    size_t write_available(const int32_t* src, size_t availFrames) {
        if (!running_ || !ac_ || !rc_ || availFrames == 0) return 0;
        UINT32 pad = 0;
        if (FAILED(ac_->GetCurrentPadding(&pad))) return 0;
        lastPad_ = (long long)pad;
        if (pad > bufferFrames_) pad = bufferFrames_;
        size_t toWrite = (size_t)bufferFrames_ - (size_t)pad;
        // ★ 2026-10-23 真 bug 修复：某些驱动（MOTU）在 Start 之后会报告 pad == bufferFrames，
        // 此时按 pad 算可用空间恒为 0 → 永远不写 → 流饿死（现场表现：wr 不涨、4 秒后
        // RENDERFAIL、最后回退共享）。首次写入时直接试满缓冲：GetBuffer 若真的没空间
        // 就会失败并返回 0，对正常路径无害。
        if (toWrite == 0 && written_ == 0) toWrite = (size_t)bufferFrames_;
        const size_t room = toWrite;          // 设备侧可用空间（量化之前）
        if (toWrite > availFrames) toWrite = availFrames;
        // ---- 物理节流上限（2026-11-13 ZiSan 1.536 MHz 现场）：见文件上方 pace_budget 注释 ----
        long long pace = -1;
        if (paceGuard_) {
            pace = pace_budget(written_, elapsed_seconds(), rate_, bufferFrames_);
            if (pace >= 0 && (long long)toWrite > pace) toWrite = (size_t)pace;
        }
        // ---- 设备时钟背压（同上现场定案）：padding 偏小时靠「在飞帧数」兜住积压增长 ----
        // 只在 IAudioClock 真的能报位置时启用；报不出来就退化成只有上面那道墙钟闸。
        if (paceGuard_ && clock_) {
            unsigned long long devPos = 0;
            if (device_position(devPos)) {
                const long long inflight = (long long)written_ - (long long)devPos;
                const long long room2 = clock_room(inflight, bufferFrames_, rate_);
                if (room2 >= 0 && (long long)toWrite > room2) toWrite = (size_t)room2;
            }
        }
        // 独占模式的 GetBuffer 要求周期整数倍；向下取整，宁可少写也不报错。
        size_t per = 0;
        if (period_ > 0 && rate_ > 0)
            per = (size_t)((double)period_ * (double)rate_ / 10000000.0 + 0.5);
        toWrite = quantize_period_write(toWrite, per, bufferFrames_);
        // WFAIL 明细（C2）：记录量化【之后】的现场数字。只读，不改变写入决策。
        detail_ = WriteDetail{};
        detail_.pad     = (long long)pad;
        detail_.room    = (long long)room;
        detail_.per     = (long long)per;
        detail_.avail   = (long long)availFrames;
        detail_.toWrite = (long long)toWrite;
        detail_.pace    = pace;
        detail_.gbHr    = lastGbHr_;
        // ---- 归因计数（2026-10-22 用户真机反馈 20261022-02）：只观测，不改变行为 ----
        // 判定本体在 ZeroAttrib::classify（见本文件上方）；这里只把三个观测量喂进去。
        // 独立成结构是为了让 tests/test_renderfail.cpp 能用 mock 输入直接驱动它
        //（真开 WASAPI 才能测的话，既违反铁律 1，也不可复现）。
        zero_.classify(toWrite, room, availFrames, per);
        if (toWrite == 0) return 0;
        BYTE* data = nullptr;
        const HRESULT gb = rc_->GetBuffer((UINT32)toWrite, &data);
        lastGbHr_ = (long long)gb;
        detail_.gbHr = (long long)gb;
        if (FAILED(gb) || !data) {
            // P0-3 回退：上面允许了「不足一个周期」的写入，个别独占驱动会拒绝非整周期。
            // 此时退回周期整数倍再试一次；本次仍失败则照旧返回 0（不改变错误语义）。
            const size_t q = quantize_period_write(toWrite, per, bufferFrames_);
            if (q == 0 || q == toWrite) return 0;
            const HRESULT gb2 = rc_->GetBuffer((UINT32)q, &data);
            lastGbHr_ = (long long)gb2;
            detail_.gbHr = (long long)gb2;
            if (FAILED(gb2) || !data) return 0;
            toWrite = q;
        }
        pack(data, src, toWrite);
        if (FAILED(rc_->ReleaseBuffer((UINT32)toWrite, 0))) return 0;
        written_ += toWrite;
        return toWrite;
    }

    // 写不进去的三类成因计数（2026-10-22 反馈 20261022-02：w0 把它们混成一个数，无法定案）
    //   ① 设备缓冲恒满（pad == bufferFrames_）   ② 供料不足一个周期 + 整周期量化归零
    //   ③ 其它（GetCurrentPadding 失败等）
    long long zero_pad_full() const { return zero_.padFull; }
    long long zero_starved()  const { return zero_.starved; }
    long long zero_other()    const { return zero_.other; }
    // 最近一次「写不进去」的成因，一行文字，供 STAT / RENDERFAIL 直接打印
    std::string last_zero_reason() const { return zero_.reason(); }
    long long skips() const { return skips_; }   // 因"设备未消耗"而跳过的事件数
    long long last_pad() const { return lastPad_; }
    long long last_gb_hr() const { return lastGbHr_; }
    std::string last_gb_name() const {
        char b[64];
        std::snprintf(b, sizeof(b), "%08lX %s", (unsigned long)(unsigned)lastGbHr_, hr_name((HRESULT)lastGbHr_));
        return std::string(b);
    }
    long long last_tw() const { return lastTw_; }
    long long last_total() const { return lastTotal_; }
    long long last_cursor() const { return lastCursor_; }


    // 缓冲积压 = 已写入 - 设备已渲染。稳态下应稳定在一个缓冲深度附近。
    // 若它随时间【持续增长】，说明写入快于渲染 ⟹ 驱动只能丢弃 ⟹ 真实丢样。
    // 若它【收敛到常数】，说明只是位置计数量化 ⟹ 无丢样。
    long long backlog() const {
        if (!clock_) return -1;
        unsigned long long pos = 0;
        if (!device_position(pos)) return -1;
        return (long long)written_ - (long long)pos;
    }

    size_t buffer_frames() const { return bufferFrames_; }
    bool event_mode() const { return eventMode_; }
    bool float_container() const { return fmtc_.isFloat; }
    // C2：设备周期帧数（period_ 以前从未对外暴露，是本次欠载排查的盲点之一）。
    // 0 = 未知（未打开 / GetDevicePeriod 失败）。
    size_t period_frames() const {
        if (period_ <= 0 || rate_ == 0) return 0;
        return (size_t)((double)period_ * (double)rate_ / 10000000.0 + 0.5);
    }
    // 真实初始化配方（"buffer=100.0ms(9600帧),period=10.0ms,event"）；未打开时为空。
    const std::string& init_recipe() const { return initRecipe_; }
    int  init_recipe_index() const { return initRecipeIndex_; }
    const WriteDetail& last_write_detail() const { return detail_; }
    size_t frames_written() const { return written_; }
    bool current_padding(UINT32& frames) const {
        return ac_ && SUCCEEDED(ac_->GetCurrentPadding(&frames));
    }
    // 物理节流闸开关（默认开）。只有"用假 COM 在微秒内跑完整段循环"的 mock 单元测试需要关。
    void set_pace_guard(bool on) { paceGuard_ = on; }
    bool pace_guard() const { return paceGuard_; }
    double elapsed_seconds() const {
        LARGE_INTEGER t; QueryPerformanceCounter(&t);
        return (double)(t.QuadPart - qpcStart_) / (double)qpcFreq_;
    }
    bool device_position(unsigned long long& pos) const {
        return clock_position_frames(clock_,rate_,pos);
    }
    uint32_t rate() const { return rate_; }
    int bits() const { return bits_; }
    int valid_bits() const { return fmtc_.isFloat ? 32 : fmtc_.valid; }
    int container_bits() const { return fmtc_.bytes * 8; }
    // 实际被驱动接受的独占格式说明（"独占格式=EXT24/24 紧凑(3字节)"）；未成功打开时为空。
    const std::string& fmt_note() const { return fmtNote_; }
    int channels() const { return channels_; }
    bool realigned() const { return realigned_; }
    const std::string& last_error() const { return lastErr_; }
    const std::string& active_device_name() const { return activeDeviceName_; }

    void close() {
        if (ac_ && running_) { ac_->Stop(); running_ = false; }
        if (clock_) { clock_->Release(); clock_ = nullptr; }
        if (rc_)    { rc_->Release();    rc_ = nullptr; }
        if (ac_)    { ac_->Release();    ac_ = nullptr; }
        if (ev_)    { CloseHandle(ev_);  ev_ = nullptr; }
    }

private:
    // ★ P0-A（2026-10-25）：单一装箱路径。
    // 旧实现有「快路径/慢路径」两条各自硬编码定标的分叉：float32 恒定 ×1/8388608、
    // 32 容器恒定原样搬 src，于是「请求位深 ≠ 容器有效位」时电平错 2^8（−48.16 dBFS）。
    // 现在两条合流：容器三要素 + 请求位深 + 增益全部交给 ex_pack_int32 处理，
    // 分叉消失 = 不可能再出现"一拖音量/一换驱动电平就变"的形态。
    void pack(BYTE* dst, const int32_t* src, size_t frames) {
        detail::pcm_dump("wasapi-ex", src, frames * (size_t)channels_, bits_);   // 取证（默认关闭）
        ex_pack_int32(fmtc_, channels_, bits_, gain_, (unsigned char*)dst, src, frames);
    }

    bool comInit_ = false, running_ = false, realigned_ = false, eventMode_ = false;
    // 物理节流闸（见 pace_budget）。默认开；仅 mock 驱动的 COM 单元测试会关掉它 ——
    // 那些测试用假 IAudioClient 在微秒内跑完整段渲染循环，真实时间不前进，
    // 开着闸会恒判「设备不可能消费这么快」而饿死，测的就不再是暂停/DoP 语义了。
    bool paceGuard_ = true;
    // 2026-10-23 真机 DEBUG：实际被驱动接受的独占格式（pack 必须按它取样字节数与定标，
    // 否则选到紧凑 24 却按 4 字节写 → 噪声/爆音）。由 open() 的格式阶梯设置。
    // 2026-10-25 P0-A：改为三要素（字节数 / 有效位 / 是否 float）—— 只记字节数与 float
    // 判定是不够的，"EXT32容器/24有效" 与 "EXT32/32 int" 字节数相同而定标差 8 位。
    ExContainer fmtc_{};
    std::string fmtNote_;    // 例："独占格式=EXT24/24 紧凑(3字节)"
    IAudioClient* ac_ = nullptr;
    IAudioRenderClient* rc_ = nullptr;
    IAudioClock* clock_ = nullptr;
    HANDLE ev_ = nullptr;
    WAVEFORMATEXTENSIBLE wfx_{};
    UINT32 bufferFrames_ = 0;
    REFERENCE_TIME period_ = 0;
    uint32_t rate_ = 0;
    int channels_ = 0, bits_ = 0;
    size_t written_ = 0;
    double gain_ = 1.0;          // 1.0 = 未启用微调（逐位原样）
    long long lastPad_ = -1, lastGbHr_ = -999, lastTw_ = -1, lastTotal_ = -1, lastCursor_ = -1;
    long long skips_ = 0;
    // 「写不进去」的成因分解（见文件上方的 ZeroAttrib；分类与计数都在该结构里）
    ZeroAttrib zero_;
    WriteDetail detail_;             // 最近一次 write_available 的现场数字（WFAIL 用）
    std::string initRecipe_;         // 真实初始化配方（C2）
    int initRecipeIndex_ = -1;       // 命中的 tries[] 下标（-1 = 未打开）
    long long qpcFreq_ = 1, qpcStart_ = 0;
    std::string lastErr_, activeDeviceName_;
};

} // namespace rta::audio
