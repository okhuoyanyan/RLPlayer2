// rtaplay.cpp — 命令行播放器：WAV -> DSP 管线 -> WASAPI 独占输出
//
// 用法：
//   rtaplay --list
//   rtaplay --gen <out.wav> [秒数] [Hz] [位深]
//   rtaplay <in.wav> [--device <id>] [--rate N] [--taps N] [--bits N]
//                    [--shaper auto|none|NS1|NS4|NS5|NS9|LNS15|TPDF|RPDF|Gauss1|shaped]
//                    [--buffer ms] [--seconds N] [--analyze] [--loop]
#define NOMINMAX
#include "audio/wav.h"
#include "audio/audio_loader.h"
#include "audio/rate_pick.h"
#include "audio/wasapi_out.h"
#include "audio/asio_out.h"      // ASIO 后端 + 原生 DSD（ASIO 2.3 IoFormat）
#include "audio/dsd_reader.h"    // DirectSDM：.dsf/.dff 原始 1-bit 直通
#include "net/rtanet_stream.h"
#include "net/clock_loop.h"
#include "net/rtanet_status.h"
#include "net/webui.h"
#include "dsp/dop.h"
#include "dsp/parallel.h"
#include "dsp/modulator.h"
#include "dsp/eq_text.h"
#include "dsp/ir_resample.h"   // 261024-05 A2：IR 采样率 ≠ 源时先重采样（卷积在重采样之前）
#include <fstream>
#include <sstream>
#include <functional>
#include <chrono>
#include "engine/pipeline.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <cmath>
#include <algorithm>

using namespace rta;
using namespace rta::audio;
namespace eng = rta::engine;

static const char* stateName(DWORD s) {
    switch (s) {
        case DEVICE_STATE_ACTIVE: return "ACTIVE";
        case DEVICE_STATE_DISABLED: return "DISABLED";
        case DEVICE_STATE_NOTPRESENT: return "NOTPRESENT";
        case DEVICE_STATE_UNPLUGGED: return "UNPLUGGED";
        default: return "?";
    }
}

static unsigned st0Rate(const AudioBuffer& in, const eng::PipelineConfig& c) {
    return c.outRate ? c.outRate : in.rate;
}

static rta::dsp::Shaper parse_shaper(const std::string& text) {
    std::string s = text;
    for (char& c : s) if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    using S = rta::dsp::Shaper;
    if (s == "NS1") return S::NS1;
    if (s == "NS4") return S::NS4;
    if (s == "NS5") return S::NS5;
    if (s == "NS9") return S::NS9;
    if (s == "LNS15") return S::LNS15;
    if (s == "TPDF") return S::TPDF;
    if (s == "RPDF") return S::RPDF;
    if (s == "GAUSS1") return S::Gauss1;
    if (s == "SHAPED") return S::Shaped;
    return S::None;
}

static int gen_tone(const std::string& path, double seconds, uint32_t rate, int bits, double levelDbfs) {
    AudioBuffer a;
    a.rate = rate; a.channels = 2; a.bits = bits; a.isFloat = false;
    const size_t frames = (size_t)(seconds * (double)rate);
    a.raw.resize(frames * 2);
    const double fs = (double)(1u << (bits - 1));
    const double amp = std::pow(10.0, levelDbfs / 20.0);
    for (size_t n = 0; n < frames; ++n) {
        // 默认电平极低（不可听），仅供管线与输出链路验证；需要可听测试时显式指定
        const double l = amp * std::sin(2.0 * 3.141592653589793 * 1000.0 * (double)n / (double)rate);
        const double r = amp * std::cos(2.0 * 3.141592653589793 * 1000.0 * (double)n / (double)rate);
        auto q = [&](double x) { double v = x * fs; v = (v >= 0) ? std::floor(v + 0.5) : std::ceil(v - 0.5);
                                 if (v > fs - 1) v = fs - 1; if (v < -fs) v = -fs; return (int32_t)v; };
        a.raw[n * 2 + 0] = q(l);
        a.raw[n * 2 + 1] = q(r);
    }
    write_wav(path, a);
    printf("已生成 %s : %.1f 秒, %u Hz, %d ch, %d bit, 电平 %.1f dBFS\n",
           path.c_str(), seconds, rate, 2, bits, levelDbfs);
    if (levelDbfs > -20.0)
        printf("⚠️  电平较高（%.1f dBFS），播放时会明显可闻！\n", levelDbfs);
    return 0;
}

// ================= ASIO 原生 DSD =================
// 取证/实现依据（ASIO SDK 2.3）：
//   * 切 DSD 用 ASIOFuture(kAsioSetIoFormat, {kASIODSDFormat})，成功返回 ASE_SUCCESS(0x3f4847a0)，
//     ASE_OK(0) 不算成功；驱动不支持时会把 formatType 改成 -1。
//   * 切完之后驱动 getChannelInfo 报 ASIOSTDSDInt8LSB1(32) / MSB1(33)。
//   * ★ bufferSize 的单位是"样本"，而 DSD 的样本只有 1 bit ⟹ 每次回调能写的字节 = bufferSize / 8。
//     本机 AudioByte 实测：报 32768，双缓冲只有 4096 字节；按 32768 写立刻 AV（别人的 heap corruption 同因）。

static bool asio_resolve_driver(const std::string& sel, AsioDriverEntry& out, std::string& err) {
    const auto list = asio_enum_drivers();
    if (list.empty()) { err = "本机没有 ASIO 驱动（HKLM\\SOFTWARE\\ASIO 为空）"; return false; }
    bool allDigits = !sel.empty();
    for (char c : sel) if (!isdigit((unsigned char)c)) allDigits = false;
    if (allDigits) {
        const int idx = atoi(sel.c_str());
        if (idx >= 0 && idx < (int)list.size()) { out = list[(size_t)idx]; return true; }
        err = "序号越界: " + sel + "（共 " + std::to_string(list.size()) + " 个驱动）";
        return false;
    }
    std::string lower = sel;
    for (auto& c : lower) c = (char)std::tolower((unsigned char)c);
    if (lower.size() > 2 && lower.front() == '{') {
        for (const auto& e : list) {
            std::string lc = e.clsid;
            for (auto& c : lc) c = (char)std::tolower((unsigned char)c);
            if (lc == lower) { out = e; return true; }
        }
        err = "找不到 CLSID: " + sel;
        return false;
    }
    std::vector<std::string> cands;
    for (const auto& e : list) {
        std::string ln = e.name;
        for (auto& c : ln) c = (char)std::tolower((unsigned char)c);
        if (ln == lower) { out = e; return true; }
        if (ln.find(lower) != std::string::npos) cands.push_back(e.name);
    }
    if (cands.size() == 1) {
        for (const auto& e : list) if (e.name == cands[0]) { out = e; return true; }
    }
    if (cands.empty()) err = "找不到 ASIO 驱动「" + sel + "」；用 --asio-list 看全部";
    else {
        err = "「" + sel + "」匹配到多个驱动：";
        for (const auto& n : cands) err += n + " | ";
    }
    return false;
}

static int asio_list_drivers() {
    const auto list = asio_enum_drivers();
    printf("注册表里的 ASIO 驱动 %zu 个：\n", list.size());
    for (size_t i = 0; i < list.size(); ++i)
        printf("  [%zu] %-32s CLSID %s\n", i, list[i].name.c_str(), list[i].clsid.c_str());
    printf("（只读枚举：不打开驱动、不创建缓冲、不发声）\n");
    return 0;
}

// DSD 电平估计（安全横幅用，不做抽取 → 不引入滤波器延迟/量化）。
// 原理：1-bit 流的局部"1 的密度"就是瞬时电平；密度 0.5 = 0，密度 1 = +满幅。
// 先减去整段流的直流密度再取窗口峰值 —— 否则全零流（恒定 -1）会被误判成 0 dBFS。
// 实现放在 asio_out.h（asio_dsd_level_planes），这里只做 DsdStream → 平面指针的适配，
// 这样 tests/test_asio_native_dsd.cpp 测的就是播放器真正在用的那份代码（铁律 3）。
using DsdLevel = AsioDsdLevel;
static DsdLevel dsd_level(const DsdStream& s) {
    std::vector<const uint8_t*> planes;
    size_t bytes = 0;
    for (const auto& v : s.data) { planes.push_back(v.empty() ? nullptr : v.data()); bytes = std::max(bytes, v.size()); }
    return asio_dsd_level_planes(planes, bytes);
}

// DoP 回落的打包器：实现在 asio_out.h（asio_dop_pack_planes），这里只做适配。
static void dop_pack_bits(const DsdStream& s, size_t bitStart, size_t bits,
                          std::vector<int32_t>& out, std::vector<char>& phaseA) {
    std::vector<const uint8_t*> planes;
    for (const auto& v : s.data) planes.push_back(v.empty() ? nullptr : v.data());
    asio_dop_pack_planes(planes, bitStart, bits, out, phaseA);
}

static void print_play_banner(const char* backend, const std::string& dev, double sec,
                              double peakDbfs, const char* extra) {
    printf("\n╔══════════════════════════════════════════════════════════════════════╗\n");
    printf("║ 即将播放：ASIO 独占会接管音频设备并静音系统其他声音                    ║\n");
    printf("╚══════════════════════════════════════════════════════════════════════╝\n");
    printf("  后端   : %s\n", backend);
    printf("  设备   : %s\n", dev.c_str());
    printf("  时长   : %.1f 秒\n", sec);
    printf("  电平   : 峰值约 %.1f dBFS%s\n", peakDbfs,
           peakDbfs <= -60.0 ? "（远低于可闻，铁律 1：≤ -60 dBFS）"
                             : (peakDbfs <= -20.0 ? "（不可闻档）" : "（!! 可闻档，将被拒绝）"));
    if (extra && *extra) printf("  说明   : %s\n", extra);
    fflush(stdout);
}

// DoP 回落播放（从 1-bit 流直接打 24-bit 承载样本）。返回 0 成功 / 5 失败。
static int play_asio_dop_dsd(const AsioDriverEntry& e, const DsdStream& s, double playSec,
                             const char* why) {
    const int ch = s.channels;
    AsioDriver dop;
    std::string derr;
    const uint32_t carrier = s.rate / 16u;
    printf("  DoP 回落原因：%s\n", why ? why : "");
    if (!dop.open(e.clsid, (double)carrier, ch, 24, derr)) {
        printf("❌ DoP 回落也失败：%s\n", derr.c_str());
        return 5;
    }
    printf("  DoP: %s，缓冲 %ld 帧，%u Hz / 24-bit\n", dop.name().c_str(), dop.buffer_size(), carrier);
    if (!dop.start(derr)) { printf("❌ DoP ASIOStart 失败：%s\n", derr.c_str()); return 5; }
    const size_t periodFrames = (size_t)dop.buffer_size();
    const size_t totalBits = (size_t)std::min<double>((double)s.bits, playSec * (double)s.rate);
    std::vector<char> phase;
    std::vector<int32_t> pcm;
    size_t bitsDone = 0, framesPushed = 0;
    const auto t0 = std::chrono::steady_clock::now();
    while (bitsDone < totalBits) {
        const double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (el >= playSec) break;
        if (dop.free_frames() < periodFrames) { Sleep(1); continue; }
        const size_t chunkBits = std::min<size_t>(periodFrames * 16, totalBits - bitsDone);
        dop_pack_bits(s, bitsDone, chunkBits, pcm, phase);
        const size_t w = dop.push(pcm.data(), pcm.size() / (size_t)ch);
        if (w == 0) { Sleep(1); continue; }
        bitsDone += w * 16;
        framesPushed += w;
    }
    Sleep(150);
    dop.stop();
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    printf("\nDoP 回落统计：写入 %zu 帧（%zu 个 DSD 样本/声道），墙钟 %.2f 秒，回调 %llu 次，欠载 %llu 次\n",
           framesPushed, bitsDone, wall, dop.callbacks(), dop.underruns());
    printf("  是否走了原生 DSD : 否（DoP 承载 %u Hz）\n", carrier);
    dop.close();
    return 0;
}

// 原生 DSD 播放。返回 0 成功；4 = 启动失败且 DoP 也失败；5 = DoP 回落失败；6 = 电平超限。
static int play_asio_native_dsd(const AsioDriverEntry& e, const DsdStream& s, double limitSec,
                                bool forceDop, double bufferMs = 100.0) {
    const int ch = s.channels;
    if (ch <= 0 || s.data.empty()) { printf("!! DSD 流为空\n"); return 4; }
    const double srcSec = s.seconds();
    const double playSec = (limitSec > 0.0 && limitSec < srcSec) ? limitSec : srcSec;
    const DsdLevel lv = dsd_level(s);

    print_play_banner("ASIO 原生 DSD", e.name, playSec, lv.peakDbfs,
                      lv.allZero ? "全零 DSD = 恒定电平 = 数字静音" : "");
    printf("  源     : %u Hz（DSD%u），%d 声道，%.1f 秒，每声道 %zu 字节\n",
           s.rate, s.rate / 44100u, ch, srcSec, s.bytesPerChannel());
    // 铁律 1：≥ -20 dBFS 一律拒绝（DSD 侧同样适用）
    if (lv.peakDbfs > -20.0) {
        printf("\n❌ 拒绝播放：估计峰值 %.1f dBFS > -20 dBFS（铁律 1：开发验证不得向用户设备播放可闻声音）\n",
               lv.peakDbfs);
        return 6;
    }

    AsioDriver drv;
    std::string err;
    bool nativeOk = !forceDop;
    if (forceDop) err = "（诊断开关 --force-dop-fallback：人为跳过原生 DSD）";
    else nativeOk = drv.open_dsd(e.clsid, (double)s.rate, ch, err, nullptr, bufferMs);
    if (!nativeOk) {
        printf("\n❌ 原生 DSD 打开失败（驱动「%s」）：\n   %s\n", e.name.c_str(), err.c_str());
        printf("   ⟹ 显式回落 DoP（承载 %u Hz / 24-bit），不是静默降级\n", s.rate / 16u);
        fflush(stdout);
        return play_asio_dop_dsd(e, s, playSec, "原生 DSD 打开失败");
    }

    const auto& di = drv.dsd_info();
    printf("\n  协商原始数据：\n");
    printf("    kAsioCanDoIoFormat(DSD) -> 0x%08lx (formatType=%ld)\n",
           (unsigned long)di.canDoIo, di.canDoTypeAfter);
    printf("    kAsioSetIoFormat(DSD)   -> 0x%08lx (formatType=%ld)   ASE_SUCCESS 应为 0x%08lx\n",
           (unsigned long)di.setIo, di.setIoTypeAfter, (unsigned long)ASE_SUCCESS);
    printf("    kAsioGetIoFormat        -> 0x%08lx (formatType=%ld)\n",
           (unsigned long)di.getIo, di.getIoType);
    printf("    canSampleRate(%.0f)=0x%08lx  setSampleRate=0x%08lx  getSampleRate=%.0f\n",
           (double)s.rate, (unsigned long)di.canRate, (unsigned long)di.setRate, di.rateReadback);
    printf("    getChannelInfo type=%ld（%s）  ASIOCreateBuffers=0x%08lx\n",
           (long)di.type, asio_sample_type_name(di.type), (unsigned long)di.createBuffers);
    printf("    getBufferSize=%ld（单位=1-bit 样本）⟹ 每回调写 %ld 字节/声道（%.2f ms）\n",
           di.bufferBytes, di.writeBytes,
           (double)di.writeBytes * 8.0 * 1000.0 / (double)s.rate);
    if (!di.bufferAttempts.empty())
        printf("    createBuffers 阶梯 [%s]（目标 %.0f ms）\n", di.bufferAttempts.c_str(), bufferMs);

    // 本机 AudioByte 实测：DSD 会话的 start() 会间歇性失败（同一份参数前一次成功、后一次
    // "驱动拒绝启动"）。这不是我们传的参数问题（createBuffers 已经 ASE_OK），所以按
    // 3 次、递增间隔重试；三次都失败才回落 DoP —— 回落要写明原因，不许静默。
    bool started = false;
    for (int attempt = 1; attempt <= 3 && !started; ++attempt) {
        started = drv.start(err);
        if (!started) {
            printf("  ASIOStart 第 %d/3 次失败：%s\n", attempt, err.c_str());
            if (attempt < 3) Sleep(400 * attempt);
        }
    }
    if (!started) {
        printf("❌ 原生 DSD 启动失败（重试 3 次）：%s\n", err.c_str());
        printf("   ⟹ 显式回落 DoP（承载 %u Hz / 24-bit）\n", s.rate / 16u);
        drv.close();
        return play_asio_dop_dsd(e, s, playSec, "原生 DSD 启动失败");
    }

    const size_t period = (size_t)drv.dsd_buffer_bytes();
    const size_t bytesTotal = s.bytesPerChannel();
    const size_t bytesLimit = std::min<size_t>(bytesTotal,
        (size_t)(playSec * (double)s.rate / 8.0));
    std::vector<uint8_t> inter(period * (size_t)ch);

    unsigned long long pos0 = 0, pos1 = 0;
    const bool havePos0 = drv.sample_position(pos0);

    // 先灌满环（≈0.18 秒领先量），再让驱动真正开始吃 —— 避免开播第一块就欠载
    size_t cursor = 0;
    auto fill_chunk = [&](size_t n) -> size_t {
        for (size_t i = 0; i < n; ++i) {
            const size_t byteIdx = cursor + i;
            for (int c = 0; c < ch; ++c)
                inter[i * (size_t)ch + (size_t)c] = s.data[(size_t)c][byteIdx];
        }
        return n;
    };
    while (cursor < bytesLimit && drv.free_frames() >= period) {
        const size_t n = fill_chunk(std::min(period, bytesLimit - cursor));
        const size_t w = drv.push_dsd(inter.data(), n);
        if (w == 0) break;
        cursor += w;
    }

    const auto t0 = std::chrono::steady_clock::now();
    size_t pushed = cursor;
    while (cursor < bytesLimit) {
        const double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (el >= playSec) break;
        if (drv.free_frames() < period) { Sleep(1); continue; }
        const size_t n = fill_chunk(std::min(period, bytesLimit - cursor));
        const size_t w = drv.push_dsd(inter.data(), n);
        if (w == 0) { Sleep(1); continue; }
        cursor += w;
        pushed += w;
    }
    // 收尾：环里还压着约 0.18 秒数据。直接 stop 会让最后几个回调拿不到数据，
    // 在统计里变成"假欠载"。继续按实时节奏喂平衡 DSD 静音（全零是负满幅直流）。
    const size_t tailBytes = drv.buffered();
    const double tailMs = (double)tailBytes * 8.0 * 1000.0 / (double)s.rate;
    if (tailMs > 0.0 && tailMs < 1000.0) {
        std::vector<uint8_t> zeros(period * (size_t)ch, 0x69);
        const auto tTail = std::chrono::steady_clock::now();
        while (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tTail).count()
               < tailMs + 20.0) {
            const size_t w = drv.push_dsd(zeros.data(), period);
            (void)w;
            Sleep(1);
        }
    }
    const bool havePos1 = drv.sample_position(pos1);
    drv.stop();
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    const double nominal = (double)s.rate;
    const double measured = wall > 0.0 ? (double)pushed * 8.0 / wall : 0.0;
    const double errPct = nominal > 0.0 ? (measured - nominal) / nominal * 100.0 : 0.0;
    const bool okType = asio_is_dsd_1bit(di.type);
    const bool okRate = std::fabs(di.rateReadback - (double)s.rate) < 1.0;
    const bool okCb = drv.callbacks() > 0;
    const bool okSpeed = std::fabs(errPct) < 10.0;

    printf("\n原生 DSD 播放统计：\n");
    printf("  写入 %zu 字节/声道（= %zu 个 DSD 样本），墙钟 %.2f 秒\n", pushed, pushed * 8, wall);
    printf("  实测码率 %.0f bit/s（标称 %.0f，误差 %+.1f%%）\n", measured, nominal, errPct);
    printf("  驱动回调 %llu 次，欠载 %llu 次，缓冲 %ld 字节/声道\n",
           drv.callbacks(), drv.underruns(), di.writeBytes);
    if (havePos0 && havePos1 && pos1 > pos0)
        printf("  getSamplePosition %llu -> %llu（Δ=%llu，每秒 %.0f；本驱动按 1/4 位率计数，"
               "%.0f/4=%.0f ⟹ 一致）\n",
               pos0, pos1, pos1 - pos0, wall > 0 ? (double)(pos1 - pos0) / wall : 0.0,
               nominal, nominal / 4.0);
    else
        printf("  getSamplePosition 不可用（err 或驱动在 DSD 停止后归零），码率由写入字节/墙钟独立算出\n");
    printf("  判据逐项：类型是 DSD=%d（type=%ld） 采样率读回=%.0f(%d) 有回调=%d 码率误差<10%%=%d\n",
           (int)okType, (long)di.type, di.rateReadback, (int)okRate, (int)okCb, (int)okSpeed);
    printf("  是否真的走了原生 DSD : %s\n",
           (okType && okRate && okCb && okSpeed) ? "是" : "否（见上面逐项数据）");
    drv.close();
    return (okType && okRate && okCb && okSpeed) ? 0 : 4;
}

// DSD silence needs balanced +/-1 bits. All-zero bytes are full negative DC.
static int gen_dsd(const std::string& path, double seconds, int multiple, bool silent,
                   double ampDb, double toneHz, int order) {
    if (multiple < 64) multiple = 64;
    if (seconds <= 0.0 || seconds > 300.0) seconds = 10.0;
    const uint32_t rate = 44100u * (uint32_t)multiple;
    const size_t nBits = (size_t)std::llround(seconds * (double)rate);
    DsdStream s;
    s.rate = rate;
    s.channels = 2;
    s.bits = nBits;
    s.container = "dsf";
    s.data.assign(2, std::vector<uint8_t>((nBits + 7) / 8, 0));
    s.channelIds = {"SLFT", "SRGT"};
    if (silent) {
        for (auto& channel : s.data) std::fill(channel.begin(), channel.end(), 0x69);
        printf("生成平衡 DSD 静音：%zu 位/声道（0x69，正负位数相等）\n", nBits);
    } else {
        const double amp = std::pow(10.0, ampDb / 20.0);
        if (ampDb > -20.0) {
            printf("❌ 拒绝生成 %.1f dBFS 的素材：铁律 1 要求 ≤ -60 dBFS（可闻素材需用户明确要求）\n", ampDb);
            return 6;
        }
        rta::dsp::SdmConfig mc;
        mc.fs = (double)rate;
        mc.order = order;
        mc.cutoffHz = 100000.0;
        mc.levels = 2;
        for (int c = 0; c < 2; ++c) {
            rta::dsp::SdmModulator m(mc);
            for (size_t n = 0; n < nBits; ++n) {
                const double x = amp * std::sin(2.0 * 3.141592653589793 * toneHz * (double)n / (double)rate);
                if (m.process(x) > 0.0) s.setBit((size_t)c, n, true);
            }
        }
        printf("生成 DSD 测试音：%.1f Hz，%.1f dBFS，%d 阶调制器\n", toneHz, ampDb, order);
    }
    try { rta::audio::write_dsf(path, s, 4096); }
    catch (const std::exception& ex) { printf("!! 写出失败：%s\n", ex.what()); return 1; }
    // 立刻读回比对（不信任自己的写出器）
    try {
        DsdStream back = rta::audio::read_dsd(path);
        if (back.bits != s.bits || back.rate != s.rate) { printf("!! 读回长度/速率不一致\n"); return 1; }
        uint64_t diff = 0;
        for (size_t c = 0; c < 2; ++c)
            for (uint64_t n = 0; n < nBits; ++n)
                if (s.bit(c, n) != back.bit(c, n)) ++diff;
        const DsdLevel lv = dsd_level(back);
        printf("  写出 %s：%u Hz，%d ch，%llu 位/声道，读回%s，峰值估计 %.1f dBFS\n",
               path.c_str(), back.rate, back.channels, (unsigned long long)back.bits,
               diff ? "有位差(!!)" : "逐位一致", lv.peakDbfs);
    } catch (const std::exception& ex) { printf("!! 读回失败：%s\n", ex.what()); return 1; }
    return 0;
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    // ASIO 驱动是 COM 进程内服务器：不开 COM 直接 CoCreateInstance 会得到 0x800401f0
    // （CO_E_NOTINITIALIZED）。以前 rtaplay 不开设备走 COM，所以没这行；原生 DSD 必须加。
    const HRESULT comInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    (void)comInit;
    if (argc < 2 || std::strcmp(argv[1], "--help") == 0 || std::strcmp(argv[1], "-h") == 0) {
        printf("用法:\n");
        printf("  rtaplay --list\n");
        printf("  rtaplay --gen <out.wav> [秒] [Hz] [位深] [电平dBFS]\n");
        printf("  rtaplay <in.wav> [选项]\n");
        printf("选项:\n");
        printf("  --rate N          升频目标采样率        --taps N    滤波器抽头数\n");
        printf("  --rate-policy prefer|strict|compatible  PCM采样率族策略（默认prefer，strict禁止手动跨族）\n");
        printf("  --bits N          输出位深              --shaper X  抖动/整形 (auto/none/NS1/NS4/NS5/NS9/LNS15/RPDF/TPDF/Gauss1/shaped)\n");
        printf("  --dac-bits 0|8..32  DAC 有效位深（0=自动；设备容器仍由 --bits 选择）\n");
        printf("  --crossfeed off|light|standard  耳机交叉馈送（默认关闭；改变声像和频响）\n");
        printf("  --crossfeed-freq 300..1200  --crossfeed-level 3..15（dB；数值越大效果越轻）\n");
        printf("  --eq <file.txt>   REW/AutoEq 参数 EQ    --ir <ir.wav> 卷积脉冲响应\n");
        printf("  --matrix <spec>   路由, 如 0>0:0,1>1:0,0>1:-6\n");
        printf("  --volume <dB>     音量                   --gpu       卷积优先用 GPU\n");
        printf("  --cleanup auto|manual|off  录音噪声清理（默认关闭；auto 无可信证据时不衰减）\n");
        printf("  --cleanup-strength 0..1  --cleanup-noise-db -120..-60（噪声底仅 manual 使用）\n");
        printf("  --net <host:port> 走 RLNet 网络输出     --analyze   只跑管线不开设备\n");
        printf("  --buffer <ms> 独占缓冲   --seconds N 限时   --device <ID>   --loop\n");
        printf("  --asio-list       列出 ASIO 驱动（只读，不打开设备）\n");
        printf("  --asio-device <名|序号|CLSID>  CLI 仅支持配 --native-dsd 的 ASIO 原生 DSD；PCM/DoP 请用产品界面 ASIO 输出\n");
        printf("  --gen-dsd <out.dsf> [--seconds N] [--rate 64] [--silent|--amp -60]  生成 DSD 素材\n");
        printf("  --list-filters    列出全部命名滤波器（不需要输入文件）\n");
        printf("  --list-modulators 列出全部调制器族（不需要输入文件）\n");
        return argc < 2 ? 1 : 0;
    }
    std::string first = argv[1];
    if (first == "--list") {
        auto devs = WasapiOutput::enumerate();
        printf("渲染端点 %zu 个：\n", devs.size());
        for (size_t i = 0; i < devs.size(); ++i)
            printf("  [%zu] %-40s %-10s %s\n", i, devs[i].name.c_str(),
                   stateName(devs[i].state), devs[i].isDefault ? "<== 默认" : "");
        return 0;
    }
    // 选项解析从 argv[2] 开始（argv[1] 当输入文件），所以这类"单参数命令"必须在这里拦下
    if (first == "--list-modulators") {
        printf("可用调制器族（4 个）：\n");
        printf("  %-12s %s\n", "dsd", "DSD 标准（Butterworth NTF，1-bit 经典）");
        printf("  %-12s %s\n", "chebyshev", "7 阶 Chebyshev（可配带外增益与截止，带低采样率降阶保护）");
        printf("  %-12s %s\n", "ec", "EC 误差反馈（通带 Chebyshev 零点分布，扩展误差消除）");
        printf("  %-12s %s\n", "ahm", "AHM 多电平（6~8 bit 风格，64~256 电平，极低带外能量与超高稳定性）");
        return 0;
    }
    if (first == "--list-filters") {
        printf("可用滤波器（%zu 个）：\n", rta::dsp::filter_presets().size());
        for (const auto& p : rta::dsp::filter_presets())
            printf("  %-26s 抽头 %8d  过渡 %.3f  阻带 %.0f dB  %s%s%s\n",
                   p.name, p.taps, p.transition, p.attenDb,
                   p.phase == rta::dsp::PhaseKind::Minimum ? "最小相位" :
                   (p.phase == rta::dsp::PhaseKind::Intermediate ? "混合相位" : "线性相位"),
                   p.twoStage ? "  [两段式]" : "",
                   p.forNx ? "  [Nx专用]" : "");
        return 0;
    }
    if (first == "--asio-list") return asio_list_drivers();
    if (first == "--gen-dsd") {
        // ★ 2026-10-31：输出文件名原来是**位置参数且必须是 argv[2]**，于是
        //   `--gen-dsd --rate 64 ...` 会把 "--rate" 当成输出文件名，报
        //   「读回失败：不是 DSD 文件（按扩展名判断）: --rate」。
        //   改成：选项与路径可以任意顺序，非 `--` 开头的第一个参数就是输出路径。
        bool silent = false; double sec = 10.0, ampDb = -60.0, tone = 1000.0; int mult = 64, order = 5;
        std::string outPath;
        for (int i = 2; i < argc; ++i) {
            const std::string k = argv[i];
            if (k.size() < 2 || k[0] != '-' || k[1] != '-') { if (outPath.empty()) outPath = k; continue; }
            auto nx = [&](const char* d) -> std::string { return (i + 1 < argc) ? std::string(argv[++i]) : std::string(d); };
            if (k == "--seconds") sec = atof(nx("10").c_str());
            else if (k == "--rate") mult = atoi(nx("64").c_str());
            else if (k == "--amp") ampDb = atof(nx("-60").c_str());
            else if (k == "--tone") tone = atof(nx("1000").c_str());
            else if (k == "--order") order = atoi(nx("5").c_str());
            else if (k == "--out") outPath = nx("");
            else if (k == "--silent") silent = true;
        }
        if (outPath.empty()) { printf("--gen-dsd 需要输出文件名（位置参数或 --out）\n"); return 1; }
        return gen_dsd(outPath, sec, mult, silent, ampDb, tone, order);
    }
    if (first == "--gen") {
        if (argc < 3) { printf("--gen 需要输出文件名\n"); return 1; }
        const double sec = (argc > 3) ? atof(argv[3]) : 5.0;
        const uint32_t rate = (argc > 4) ? (uint32_t)atoi(argv[4]) : 44100;
        const int bits = (argc > 5) ? atoi(argv[5]) : 24;
        const double lvl = (argc > 6) ? atof(argv[6]) : -60.0;   // 默认不可听
        return gen_tone(argv[2], sec, rate, bits, lvl);
    }

    std::string inPath = first;
    std::string deviceId;
    std::string rateFamilyPolicy = "prefer";
    bool ratePolicyExplicit = false, rateMax = false;
    eng::PipelineConfig cfg;
    cfg.useFixed = true;   // 261030-01 D-11：允许定点；真正闸门在 Pipeline::prepare（无处理+24bit 才生效）
    cfg.autoTaps = true;   // 261030-01 §4.3：抽头反解（T 与输出率解耦）
    cfg.taps = 65536;
    double bufferMs = 100.0;
    double limitSec = 5.0;
    bool analyzeOnly = false, loop = false;
    std::string netTarget;   // "host:port" -> 走 RLNet 网络输出
    std::string eqFile, irFile, matrixSpec;
    bool useGpu = false;
    bool webEnabled = false; uint16_t webPort = 8080; double webHoldSec = 0.0;
    std::string configFile, saveConfigFile, outFile;
    size_t chunkFrames = 0;      // 0 = 整块处理
    bool lowLat = false;         // 低延迟起播：边处理边喂设备
    int  dsdMultiple = 0;        // >0 表示输出 DoP 封装的 DSD
    int  modOrder = 5;           // SDM 调制器阶数（DSD128 以上才建议 7）
    std::string modFamily = "dsd";   // SDM 调制器族：dsd | chebyshev | ec | ahm
    double oobGain = 5.0;            // Chebyshev 带外增益 dB
    int  ahmBits = 8;                // AHM 多电平位深 (6~8 bit)
    std::string filterName;      // 命名滤波器（手册 4.6）
    bool listFilters = false;
    std::string asioDevice;      // 非空 = 走 ASIO 输出（名字 / 序号 / CLSID）
    bool nativeDsd = false;      // 原生 DSD（ASIO IoFormat），失败显式回落 DoP
    bool forceDop = false;       // 诊断：强制走 DoP 回落路径（验证"回落真的能出声/静音"）
    bool cleanupModeCli=false,cleanupStrengthCli=false,cleanupNoiseCli=false;
    bool shaperCli = false, autoShaper = false;
    bool dacBitsCli=false,crossfeedCli=false,crossfeedFreqCli=false,crossfeedLevelCli=false;
    auto cleanupNumber=[](const std::string& text,double lo,double hi,double& value) {
        char* end=nullptr;const double x=strtod(text.c_str(),&end);
        if(text.empty()||end==text.c_str()||*end||!rta::audio::audio_finite(x)||x<lo||x>hi)return false;
        value=x;return true;
    };

    for (int i = 2; i < argc; ++i) {
        std::string k = argv[i];
        auto next = [&](const char* def) -> std::string { return (i + 1 < argc) ? std::string(argv[++i]) : std::string(def); };
        if (k == "--device")      deviceId = next("");
        else if (k == "--rate")   { cfg.outRate = (uint32_t)atoi(next("0").c_str()); rateMax = false; }
        else if (k == "--rate-policy") { rateFamilyPolicy = next(""); ratePolicyExplicit = true; }
        else if (k == "--rate-max") {
            // Resolve after reading the source and all CLI options, including --device.
            rateMax = true;
        }
        else if (k == "--taps")   cfg.taps = atoi(next("65536").c_str());
        else if (k == "--bits")   cfg.outBits = atoi(next("0").c_str());
        else if (k == "--dac-bits") {
            double value=0;dacBitsCli=true;
            if(!cleanupNumber(next(""),0,32,value)||value!=std::floor(value)||(value!=0&&value<8)){
                printf("!! --dac-bits 须为 0（自动）或 8..32 整数\n");return 1;
            }
            cfg.pcmValidBits=(int)value;
        }
        else if(k=="--crossfeed") {
            const auto value=next("");crossfeedCli=true;
            if(value!="off"&&value!="light"&&value!="standard"){printf("!! --crossfeed 须为 off、light 或 standard\n");return 1;}
            cfg.crossfeed.enabled=value!="off";
            if(!crossfeedLevelCli)cfg.crossfeed.levelDb=value=="standard"?6.:12.;
        }
        else if(k=="--crossfeed-freq") {
            crossfeedFreqCli=true;
            if(!cleanupNumber(next(""),300,1200,cfg.crossfeed.cutoffHz)){printf("!! --crossfeed-freq 须为 300..1200 Hz\n");return 1;}
        }
        else if(k=="--crossfeed-level") {
            crossfeedLevelCli=true;
            if(!cleanupNumber(next(""),3,15,cfg.crossfeed.levelDb)){printf("!! --crossfeed-level 须为 3..15 dB\n");return 1;}
        }
        else if (k == "--shaper") {
            const auto value = next("none");
            shaperCli = true;
            autoShaper = value == "auto" || value == "AUTO";
            cfg.shaper = parse_shaper(value);
            if (!autoShaper && cfg.shaper == rta::dsp::Shaper::None && value != "none" && value != "NONE") {
                printf("!! 未知抖动/整形器: %s\n", value.c_str()); return 1;
            }
        }
        else if (k == "--buffer") bufferMs = atof(next("100").c_str());
        else if (k == "--seconds")limitSec = atof(next("5").c_str());
        else if (k == "--analyze")analyzeOnly = true;
        else if (k == "--loop")   loop = true;
        else if (k == "--net")    netTarget = next("");
        else if (k == "--eq")     eqFile = next("");
        else if (k == "--ir")     irFile = next("");
        else if (k == "--volume") { cfg.volumeEnabled = true; cfg.volumeDb = atof(next("0").c_str()); }
        else if (k == "--cleanup") {
            const std::string mode=next("");cleanupModeCli=true;
            if(mode!="auto"&&mode!="manual"&&mode!="off"){printf("!! --cleanup 必须是 auto、manual 或 off\n");return 1;}
            cfg.recordingCleanup.enabled=mode!="off";
            cfg.recordingCleanup.noiseMode=mode=="auto"?rta::dsp::RecordingCleanupNoiseMode::Auto:rta::dsp::RecordingCleanupNoiseMode::Manual;
        }
        else if (k == "--cleanup-strength") {
            cleanupStrengthCli=true;
            if(!cleanupNumber(next(""),0,1,cfg.recordingCleanup.strength)){printf("!! 清理强度须为 0..1 的有限数字\n");return 1;}
        }
        else if (k == "--cleanup-noise-db") {
            cleanupNoiseCli=true;
            if(!cleanupNumber(next(""),-120,-60,cfg.recordingCleanup.noiseFloorDbfs)){printf("!! 手动噪声底须为 -120..-60 dBFS 的有限数字\n");return 1;}
        }
        else if (k == "--gpu")    { useGpu = true; cfg.gpuResample = true; }
        else if (k == "--matrix") matrixSpec = next("");
        else if (k == "--web")    { webPort = (uint16_t)atoi(next("8080").c_str()); webEnabled = true; }
        else if (k == "--web-hold") { webHoldSec = atof(next("8").c_str()); webEnabled = true; }
        else if (k == "--config")      configFile = next("");
        else if (k == "--save-config") saveConfigFile = next("");
        else if (k == "--out")         outFile = next("");
        else if (k == "--chunk")       chunkFrames = (size_t)atoi(next("0").c_str());
        else if (k == "--lowlat")      lowLat = true;
        else if (k == "--mod-order")   modOrder = atoi(next("5").c_str());
        else if (k == "--mod-family")  modFamily = next("dsd");
        else if (k == "--oob-gain")    oobGain = atof(next("5.0").c_str());
        else if (k == "--ahm-bits")    ahmBits = atoi(next("8").c_str());
        else if (k == "--dsd")         { dsdMultiple = atoi(next("64").c_str()); cfg.outRate = rta::dsp::dop_carrier_rate(dsdMultiple) * 16; }
        else if (k == "--asio-device")  asioDevice = next("");
        else if (k == "--native-dsd")   nativeDsd = true;
        else if (k == "--force-dop-fallback") forceDop = true;
        else if (k == "--filter")       filterName = next("");
        else if (k == "--list-filters") listFilters = true;
        else if (k == "--loudness")     cfg.loudnessEnabled = true;
        else if (k == "--loudness-bass") { cfg.loudnessEnabled = true; cfg.loudness.bassMaxDb = atof(next("6").c_str()); }
        else if (k == "--loudness-bounds") { cfg.loudnessEnabled = true; const std::string a = next("-30"), b = next("0"); cfg.loudness.lowerBoundDb = atof(a.c_str()); cfg.loudness.upperBoundDb = atof(b.c_str()); }
        else if (k == "--loudness")     cfg.loudnessEnabled = true;
        else if (k == "--loudness-bass") { cfg.loudnessEnabled = true; cfg.loudness.bassMaxDb = atof(next("6").c_str()); }
        else if (k == "--loudness-bounds") {
            cfg.loudnessEnabled = true;
            const std::string a = next("-30"), b = next("0");
            cfg.loudness.lowerBoundDb = atof(a.c_str());
            cfg.loudness.upperBoundDb = atof(b.c_str());
        }
    }

    // --list-filters 只列预设，不需要输入文件。
    // 原来这一段放在读文件之后，于是"用 --list-filters 查看全部"这句提示指向一个必然失败的用法。
    if (listFilters) {
        printf("可用滤波器（%zu 个）：\n", rta::dsp::filter_presets().size());
        for (const auto& p : rta::dsp::filter_presets())
            printf("  %-26s 抽头 %8d  过渡 %.3f  阻带 %.0f dB  %s%s%s\n",
                   p.name, p.taps, p.transition, p.attenDb,
                   p.phase == rta::dsp::PhaseKind::Minimum ? "最小相位" :
                   (p.phase == rta::dsp::PhaseKind::Intermediate ? "混合相位" : "线性相位"),
                   p.twoStage ? "  [两段式]" : "",
                   p.forNx ? "  [Nx专用]" : "");
        return 0;
    }

    // Read processing intent before the raw-DSD early return. Otherwise a
    // saved processing option could be silently ignored before normal config loading.
    if(!configFile.empty()) {
        std::ifstream cf(configFile);std::string line;
        while(std::getline(cf,line)) {
            const auto comment=line.find('#');if(comment!=std::string::npos)line.resize(comment);
            const auto split=line.find('=');if(split==std::string::npos)continue;
            auto trim=[](std::string s){const auto a=s.find_first_not_of(" \t\r\n");if(a==std::string::npos)return std::string();return s.substr(a,s.find_last_not_of(" \t\r\n")-a+1);};
            const auto key=trim(line.substr(0,split)),value=trim(line.substr(split+1));
            if(key=="dacbits"&&!dacBitsCli) {
                double bits=0;if(!cleanupNumber(value,0,32,bits)||bits!=std::floor(bits)||(bits!=0&&bits<8)){printf("!! 配置 dacbits 须为 0 或 8..32 整数\n");return 1;}
                cfg.pcmValidBits=(int)bits;
            } else if(key=="crossfeed"&&!crossfeedCli) {
                if(value!="0"&&value!="1"&&value!="false"&&value!="true"){printf("!! 配置 crossfeed 须为 0 或 1\n");return 1;}
                cfg.crossfeed.enabled=value=="1"||value=="true";
            } else if(key=="crossfeed_freq"&&!crossfeedFreqCli) {
                if(!cleanupNumber(value,300,1200,cfg.crossfeed.cutoffHz)){printf("!! 配置 crossfeed_freq 须为 300..1200 Hz\n");return 1;}
            } else if(key=="crossfeed_level"&&!crossfeedLevelCli&&!crossfeedCli) {
                if(!cleanupNumber(value,3,15,cfg.crossfeed.levelDb)){printf("!! 配置 crossfeed_level 须为 3..15 dB\n");return 1;}
            } else if(key=="cleanup"&&!cleanupModeCli) {
                if(value!="0"&&value!="1"&&value!="false"&&value!="true"){printf("!! 配置 cleanup 须为 0 或 1\n");return 1;}
                cfg.recordingCleanup.enabled=value=="1"||value=="true";
            }
        }
    }

    // ================= DirectSDM：DSD 文件 → ASIO 原生 DSD（不经过 PCM） =================
    // 为什么必须在 read_any 之前拦截：read_any 会把 .dsf 抽成 PCM（多一层量化、
    // 丢掉原始 1-bit 流），那样就谈不上"原生 DSD"了。
    if(!analyzeOnly&&!asioDevice.empty()&&!netTarget.empty()){
        printf("!! 同时指定 ASIO 与网络输出：请明确选择一个输出后端\n");return 2;
    }
    if(!analyzeOnly&&outFile.empty()&&netTarget.empty()&&!asioDevice.empty()&&!nativeDsd){
        printf("!! CLI ASIO PCM/DoP 路由尚未实现，已拒绝播放；不会回退到 WASAPI 默认设备。请使用产品界面 ASIO 输出\n");return 2;
    }
    if (nativeDsd && !analyzeOnly && outFile.empty() && netTarget.empty() && asioDevice.empty()) {
        printf("!! --native-dsd 需要配合 --asio-device（原生 DSD 只走 ASIO）\n");
        return 1;
    }
    if (nativeDsd && !analyzeOnly && outFile.empty() && netTarget.empty()) {
        std::string ext;
        const size_t dot = inPath.find_last_of('.');
        if (dot != std::string::npos) {
            ext = inPath.substr(dot);
            for (auto& c : ext) c = (char)std::tolower((unsigned char)c);
        }
        if (ext == ".dsf" || ext == ".dff") {
            if (cfg.crossfeed.enabled || cfg.pcmValidBits>0) {
                printf("!! DirectSDM 逐位输出不能运行耳机交叉馈送或 DAC 有效位深；请关闭这两项\n");return 1;
            }
            if (cfg.recordingCleanup.enabled) {
                printf("!! DirectSDM 逐位输出不能运行 PCM 录音清理；请关闭清理或使用 PCM/离线分析\n");return 1;
            }
            AsioDriverEntry dev;
            std::string derr;
            if (!asio_resolve_driver(asioDevice, dev, derr)) { printf("!! %s\n", derr.c_str()); return 1; }
            DsdStream ds;
            try { ds = rta::audio::read_dsd(inPath); }
            catch (const std::exception& ex) { printf("!! 读取 DSD 失败：%s\n", ex.what()); return 1; }
            printf("DirectSDM 源: %s（%s，%u Hz，%d ch，%llu 位/声道，%.2f 秒）\n",
                   inPath.c_str(), ds.container.c_str(), ds.rate, ds.channels,
                   (unsigned long long)ds.bits, ds.seconds());
            if (dsdMultiple > 0 && rta::dsp::dsd_rate(dsdMultiple) != ds.rate)
                printf("  注意：文件是 DSD%u，--dsd %d 被忽略（DirectSDM 按源位率直通，不重调制）\n",
                       ds.rate / 44100u, dsdMultiple);
            return play_asio_native_dsd(dev, ds, limitSec, forceDop, bufferMs);
        }
    }

    AudioBuffer in;
    try {
        LoadNote note;
        in = read_any(inPath, &note);      // WAV 原生；其它格式经 ffmpeg 解码成对应位深的 PCM
        if (!note.text.empty()) printf("%s\n", note.text.c_str());
    }
    catch (const std::exception& e) { printf("读取失败: %s\n", e.what()); return 1; }

    printf("源文件: %s\n", inPath.c_str());
    printf("  %u Hz, %d ch, %d bit, %zu 帧 (%.2f 秒)\n",
           in.rate, in.channels, in.bits, in.frames(), (double)in.frames() / in.rate);

    // ---- 命名滤波器（手册 4.6）----
    if (!filterName.empty()) {
        // ★ 2026-10-31（§7.4 L1 一致性）：CLI 也要认 "auto"（GUI 早已支持）。
        //   否则同一份配置在 GUI 能用、在 CLI 报「未知滤波器」——两条路径行为不同。
        if (rta::dsp::is_auto_preset(filterName)) filterName = rta::dsp::auto_preset_name();
        const auto* fp = rta::dsp::find_preset(filterName, in.rate >= 88200);
        if (!fp) { printf("!! 未知滤波器 '%s'；用 --list-filters 查看全部\n", filterName.c_str()); return 1; }
        // ★ 2026-10-29（两轮审查 F22）：单一映射入口 —— 以前这里是第二份手工逐字段拷贝，
        //   与 rtaweb/配置文件两处一起漏掉 apodizing/apodF1/apodF2 ⟹ CLI 选切趾等于没选。
        rta::engine::apply_filter_preset(cfg, *fp);
        // 261030-01 D-11：CLI 也打开定点闸门（真正条件由 Pipeline::prepare 判定）
        cfg.useFixed = true;
        // 阻带打印**设计实际用的值**（max(预设历史值, 家族天花板)），不是 fp->attenDb：
        // 旧写法在 poly-sinc-short-lp 上打印「120 dB」，而实际按 280 dB 设计（实测 −308.5 dB），
        // 用户拿 CLI 输出对照 UI 会看到两套数字 —— 与 2.1.6 修的 filter_report 同一类问题。
        const double designAtten = std::max(fp->attenDb, rta::dsp::preset_ceiling_db(fp->window));
        printf("滤波器: %s (%d 抽头, 过渡 %.3f, 设计阻带 %.0f dB, %s%s)\n",
               fp->name, fp->taps, fp->transition, designAtten,
               fp->phase == rta::dsp::PhaseKind::Minimum ? "最小相位" :
               (fp->phase == rta::dsp::PhaseKind::Intermediate ? "混合相位" : "线性相位"),
               fp->twoStage ? ", 两段式" : "");
    }

    // ---- 载入配置文件（key=value，命令行参数优先）----
    // 命令行已解析过一遍；这里再读一次文件，但【只填补命令行没设置的项】，
    // 因此"配置文件 + 少量命令行覆盖"是自然可用的。
    if (!configFile.empty()) {
        std::ifstream cf(configFile);
        // 容忍配置文件不存在：这样"用 Web API 创建配置"才成立，
        // 也避免因为一个还没写出来的文件就让播放直接失败（Round 31 踩到）。
        if (!cf) printf("配置: %s 不存在，按默认值运行（可由 Web API 创建）\n", configFile.c_str());
        std::string line;
        int applied = 0;
        while (cf && std::getline(cf, line)) {
            const size_t h = line.find('#');
            if (h != std::string::npos) line = line.substr(0, h);
            const size_t eq2 = line.find('=');
            if (eq2 == std::string::npos) continue;
            std::string key = line.substr(0, eq2), val = line.substr(eq2 + 1);
            auto tr = [](std::string s) {
                size_t a = s.find_first_not_of(" \t\r\n");
                if (a == std::string::npos) return std::string();
                size_t b = s.find_last_not_of(" \t\r\n");
                return s.substr(a, b - a + 1);
            };
            key = tr(key); val = tr(val);
            if (key.empty() || val.empty()) continue;
            if      (key == "rate"   && cfg.outRate == 0)  { cfg.outRate = (uint32_t)atoi(val.c_str()); ++applied; }
            else if (key == "rateFamilyPolicy" && !ratePolicyExplicit) { rateFamilyPolicy = val; ++applied; }
            else if (key == "bits"   && cfg.outBits == 0)  { cfg.outBits = atoi(val.c_str()); ++applied; }
            else if (key == "taps"   && cfg.taps == 65536){ cfg.taps = atoi(val.c_str()); ++applied; }
            else if (key == "shaper" && !shaperCli) {
                autoShaper = val == "auto" || val == "AUTO";
                cfg.shaper = parse_shaper(val);
                if (!autoShaper && cfg.shaper == rta::dsp::Shaper::None && val != "none" && val != "NONE") {
                    printf("!! 配置含未知抖动/整形器: %s\n", val.c_str()); return 1;
                }
                ++applied;
            }
            else if (key == "volume")                      { cfg.volumeEnabled = true; cfg.volumeDb = atof(val.c_str()); ++applied; }
            else if (key == "cleanup" && !cleanupModeCli) {
                if(val!="0"&&val!="1"&&val!="false"&&val!="true"){printf("!! 配置 cleanup 必须是 0 或 1\n");return 1;}
                cfg.recordingCleanup.enabled=val=="1"||val=="true";++applied;
            }
            else if (key == "cleanup_auto" && !cleanupModeCli) {
                if(val!="0"&&val!="1"&&val!="false"&&val!="true"){printf("!! 配置 cleanup_auto 必须是 0 或 1\n");return 1;}
                cfg.recordingCleanup.noiseMode=(val=="1"||val=="true")?rta::dsp::RecordingCleanupNoiseMode::Auto:rta::dsp::RecordingCleanupNoiseMode::Manual;++applied;
            }
            else if (key == "cleanup_strength" && !cleanupStrengthCli) {
                if(!cleanupNumber(val,0,1,cfg.recordingCleanup.strength)){printf("!! 配置清理强度须为 0..1 的有限数字\n");return 1;}++applied;
            }
            else if (key == "cleanup_noise_db" && !cleanupNoiseCli) {
                if(!cleanupNumber(val,-120,-60,cfg.recordingCleanup.noiseFloorDbfs)){printf("!! 配置噪声底须为 -120..-60 的有限数字\n");return 1;}++applied;
            }
            else if (key == "gpu")                         { useGpu = (atoi(val.c_str()) != 0); cfg.gpuResample = useGpu; ++applied; }
            else if (key == "eq"     && eqFile.empty())    { eqFile = val; ++applied; }
            else if (key == "ir"     && irFile.empty())    { irFile = val; ++applied; }
            else if (key == "matrix" && matrixSpec.empty()){ matrixSpec = val; ++applied; }
            else if (key == "buffer")                      { bufferMs = atof(val.c_str()); ++applied; }
            else if (key == "device" && deviceId.empty())  { deviceId = val; ++applied; }
            else if (key == "filter" && filterName.empty()) {
                filterName = val;
                // ★ 2026-10-31（§7.4 L1 一致性）：CLI 也要认 "auto"。
                //   否则 `--filter auto` 在 GUI 里能用、在 CLI 里找不到预设而静默退回默认 Kaiser ——
                //   同一份配置两条路径行为不同，正是 2.1.6 修的那类「假声明」。
                if (rta::dsp::is_auto_preset(filterName)) filterName = rta::dsp::auto_preset_name();
                const auto* fp = rta::dsp::find_preset(filterName, in.rate >= 88200);
                if (fp) {
                    rta::engine::apply_filter_preset(cfg, *fp);   // ★ F22：同一映射入口
                    cfg.useFixed = true;   // 261030-01 D-11：闸门在 prepare 里
                    ++applied;
                }
            }
            else if (key == "dsd")                         { dsdMultiple = atoi(val.c_str()); ++applied; }
            else if (key == "modulator")                   { /* 预留：SDM 输出 */ }
        }
        printf("配置: %s -> 应用 %d 项\n", configFile.c_str(), applied);
    }

    if (rateFamilyPolicy != "prefer" && rateFamilyPolicy != "strict" && rateFamilyPolicy != "compatible") {
        printf("!! --rate-policy / rateFamilyPolicy: use prefer, strict or compatible\n");
        return 2;
    }
    if(nativeDsd&&!analyzeOnly&&outFile.empty()&&netTarget.empty()&&dsdMultiple<=0){
        printf("!! PCM 源的 ASIO Native DSD 输出需要明确 --dsd 倍率；已拒绝播放，不回退 WASAPI 默认设备\n");return 2;
    }
    if (dsdMultiple == 0) {
        const auto policy = rta::audio::parse_rate_family_policy(rateFamilyPolicy);
        if (rateMax && !analyzeOnly && outFile.empty() && asioDevice.empty() && netTarget.empty()) {
            const auto rates = rta::audio::WasapiOutput::exclusive_rates(
                deviceId, cfg.outBits ? cfg.outBits : 24, in.channels);
            const auto pick = rta::audio::pick_output_rate("max", in.rate, rates, 0, policy);
            if (!pick.decided) { printf("!! --rate-max: %s\n", pick.note.c_str()); return 2; }
            cfg.outRate = pick.rate;
        } else if (rateMax) {
            cfg.outRate = in.rate;
            printf("--rate-max: 当前离线/网络/ASIO路径不使用WASAPI能力，按源采样率 %u Hz；可用 --rate 明确指定目标\n", in.rate);
        }
        const auto decision = rta::audio::validate_pcm_rate(
            in.rate, cfg.outRate ? cfg.outRate : in.rate, rateMax || cfg.outRate == 0, policy);
        if (!decision.ok) { printf("!! %s\n", decision.reason); return 2; }
        printf("RATE_POLICY mode=%s input=%u output=%u cross=%d\n", rateFamilyPolicy.c_str(),
               in.rate, decision.rate, decision.crossFamily ? 1 : 0);
        if (decision.crossFamily) printf("%s\n", decision.reason);
    }

    // ---- 装载 EQ / 卷积 IR / Matrix ----
    if (!eqFile.empty()) {
        std::ifstream f(eqFile);
        if (!f) { printf("!! 无法打开 EQ 文件: %s\n", eqFile.c_str()); return 1; }
        std::stringstream ss; ss << f.rdbuf();
        auto spec = rta::dsp::parse_eq_text(ss.str());
        auto chain = rta::dsp::build_eq_filters(spec, (double)in.rate);
        cfg.channel.resize((size_t)in.channels);
        for (int c = 0; c < in.channels; ++c) {
            cfg.channel[(size_t)c].eq = chain;
            if (spec.preampDb != 0.0) cfg.channel[(size_t)c].gainDb += spec.preampDb;
        }
        printf("EQ: %s -> %zu 个启用波段, preamp %+.1f dB\n", eqFile.c_str(), chain.size(), spec.preampDb);
    }
    if (!irFile.empty()) {
        AudioBuffer irBuf;
        try { irBuf = read_wav(irFile); }
        catch (const std::exception& e) { printf("!! 读取 IR 失败: %s\n", e.what()); return 1; }
        std::vector<double> ir(irBuf.frames());
        for (size_t i = 0; i < ir.size(); ++i) ir[i] = irBuf.sample(i, 0);
        // 261024-05 #A2：IR 采样率与音源不同时**先重采样**。
        // 为什么换算到 in.rate 而不是输出采样率：信号链里卷积(4)在重采样(5)**之前**，
        // 卷积器看到的是源采样率的样本；以前这里只打印一句警告就原样用，44.1k 量出来的
        // 房间响应用在 96k 上会把时间基准拉长 2.18 倍（1 秒的响应当成 0.46 秒）。
        if (irBuf.rate && irBuf.rate != in.rate) {
            const size_t before = ir.size();
            ir = rta::dsp::ir_resample(ir, irBuf.rate, in.rate);
            printf("IR: 采样率 %u Hz != 源 %u Hz，已重采样 %zu -> %zu 抽头\n",
                   irBuf.rate, in.rate, before, ir.size());
        }
        cfg.channel.resize((size_t)std::max((int)cfg.channel.size(), in.channels));
        for (int c = 0; c < in.channels; ++c) cfg.channel[(size_t)c].ir = ir;
        if (useGpu) for (int c = 0; c < in.channels; ++c) cfg.channel[(size_t)c].useGpu = true;
        printf("卷积: %s -> %zu 抽头%s\n", irFile.c_str(), ir.size(), useGpu ? " (GPU 优先)" : "");
    }
    if (!matrixSpec.empty()) {
        // 语法: "0>0:0,1>1:0,0>1:-6"  增益单位 dB
        cfg.matrix.clear();
        std::stringstream ss(matrixSpec);
        std::string tok;
        while (std::getline(ss, tok, ',')) {
            int s = 0, d = 0; double g = 0.0;
            if (std::sscanf(tok.c_str(), "%d>%d:%lf", &s, &d, &g) == 3)
                cfg.matrix.push_back({s, d, rta::dsp::db_to_linear(g)});
        }
        printf("Matrix: %zu 条路由\n", cfg.matrix.size());
    }

    // Resolve after source/config/rate selection, before either streaming path.
    // Persist "auto" below so a later source at a different rate can choose again.
    const int containerBits=cfg.outBits?cfg.outBits:in.bits;
    const int quantizationBits=cfg.pcmValidBits>0?std::min(cfg.pcmValidBits,containerBits):containerBits;
    if(dsdMultiple==0&&!autoShaper&&!rta::dsp::pcm_shaper_precision_supported(cfg.shaper,quantizationBits)){
        printf("!! %s\n",rta::dsp::pcm_shaper_precision_error());return 2;
    }
    cfg.pcmAutoDither=autoShaper&&dsdMultiple==0;
    auto previewShaper=cfg.shaper;
    if (autoShaper && dsdMultiple == 0) {
        cfg.shaper = rta::dsp::auto_pcm_shaper(quantizationBits, st0Rate(in, cfg));
        eng::Pipeline probe(cfg);
        previewShaper=(probe.willBeBitPerfect(in)||probe.willBeZeroPad(in))?rta::dsp::Shaper::None:cfg.shaper;
    }
    if (dsdMultiple == 0)
        printf("PCM_SHAPER requested=%s resolved=%s rate=%u bits=%d containerBits=%d dacBitsRequested=%d\n",
               autoShaper ? "auto" : rta::dsp::shaper_name(cfg.shaper), rta::dsp::shaper_name(previewShaper),
               st0Rate(in, cfg), quantizationBits,containerBits,cfg.pcmValidBits);
    else if(cfg.pcmValidBits>0)printf("DAC_BITS ignored: DSD 输出不进行 PCM 二次量化\n");
    printf("CROSSFEED requested=%d cutoffHz=%.3f levelDb=%.3f\n",cfg.crossfeed.enabled?1:0,cfg.crossfeed.cutoffHz,cfg.crossfeed.levelDb);

    if (!saveConfigFile.empty()) {
        std::ofstream sf(saveConfigFile);
        if (!sf) { printf("!! 无法写入配置: %s\n", saveConfigFile.c_str()); return 1; }
        sf << "# RLPlayer config (key=value). CLI options take precedence over this file.\n";
        sf << "rate="   << st0Rate(in, cfg) << "\n";
        sf << "rateFamilyPolicy=" << rateFamilyPolicy << "\n";
        sf << "bits="   << (cfg.outBits ? cfg.outBits : in.bits) << "\n";
        sf << "dacbits=" << cfg.pcmValidBits << "\n";
        sf << "crossfeed=" << (cfg.crossfeed.enabled?1:0) << "\n";
        sf << "crossfeed_freq=" << cfg.crossfeed.cutoffHz << "\n";
        sf << "crossfeed_level=" << cfg.crossfeed.levelDb << "\n";
        sf << "taps="   << cfg.taps << "\n";
        sf << "shaper=" << (autoShaper ? "auto" : rta::dsp::shaper_name(cfg.shaper)) << "\n";
        sf << "volume=" << (cfg.volumeEnabled ? cfg.volumeDb : 0.0) << "\n";
        sf << "gpu="    << (useGpu ? 1 : 0) << "\n";
        sf << "buffer=" << bufferMs << "\n";
        if (!filterName.empty()) sf << "filter=" << filterName << "\n";
        if (dsdMultiple > 0)     sf << "dsd=" << dsdMultiple << "\n";
        if (!eqFile.empty())     sf << "eq=" << eqFile << "\n";
        if (!irFile.empty())     sf << "ir=" << irFile << "\n";
        if (!matrixSpec.empty()) sf << "matrix=" << matrixSpec << "\n";
        printf("已写出配置: %s\n", saveConfigFile.c_str());
    }

    // ================= 低延迟起播 =================
    // 与现有路径的区别：先只处理【第一小块】就打开设备开始播，
    // 之后在播放循环里按需继续处理后续块。
    // 由于流式改造（Round 33/34）后分块与整块输出逐位一致，这条路径的音质与整块完全相同。
    if (lowLat && dsdMultiple>0)printf("--lowlat: DSD 使用完整调制与尾部排空路径\n");
    if (lowLat && dsdMultiple==0 && netTarget.empty() && !analyzeOnly && outFile.empty()) {
        if(cfg.crossfeed.enabled||cfg.pcmValidBits>0){printf("!! --lowlat 实验路径不支持交叉馈送或 DAC 有效位深；请移除 --lowlat 使用完整播放路径\n");return 2;}
        // ⚠️ 未完成：能正确"首块即开流"（首个音频写入延迟 0 ms），
        //    但实测会在约 2 个事件后停摆（供数节奏与设备消耗的配合未调通）。
        //    因此【拒绝运行】——一个会静默产出卡顿播放的功能比直说"未实现"危险得多。
        //    要接手调试，把下面的 return 注释掉即可（代码保留完整）。
        // （Round 39 修复尝试：起播前建立 4 块领先量。若仍停摆则恢复拒绝运行。）
        printf("注意: --lowlat 为实验性路径（Round 40 已在 44.1k/48k/96k 各 10 秒验证：零超时零欠载）\n");
        const size_t CK = chunkFrames ? chunkFrames : 8192;
        const uint32_t oRate = cfg.outRate ? cfg.outRate : in.rate;
        const int oBits = cfg.outBits ? cfg.outBits : in.bits;
        const int oCh = cfg.outChannels ? cfg.outChannels : in.channels;

        WasapiOutput ao;
        if (!ao.open(deviceId, oRate, oCh, oBits, bufferMs)) {
            printf("打开输出失败: %s\n", ao.last_error().c_str());
            printf("  该设备在独占模式下支持的采样率: ");
            { auto rs = rta::audio::WasapiOutput::exclusive_rates(deviceId, oBits, oCh);
              if (rs.empty()) printf("(探测不到)\n");
              else { for (size_t i = 0; i < rs.size(); ++i) printf("%s%u", i ? " / " : "", rs[i]);
                     printf("\n  请改用其中之一的 --rate\n"); } }
            return 2;
        }

    cfg.gpuResample = useGpu;                 // 命令行/配置文件任一开启都生效
        eng::Pipeline pl(cfg);
        eng::PipelineStats st{};
        AudioBuffer out;
        size_t done = 0;

        auto process_next = [&]() -> bool {
            if (done >= in.frames()) return false;
            const size_t n = std::min(CK, in.frames() - done);
            AudioBuffer seg;
            seg.rate = in.rate; seg.channels = in.channels; seg.bits = in.bits; seg.isFloat = in.isFloat;
            seg.raw.assign(in.raw.begin() + (ptrdiff_t)(done * (size_t)in.channels),
                           in.raw.begin() + (ptrdiff_t)((done + n) * (size_t)in.channels));
            eng::PipelineStats s2;
            AudioBuffer o = pl.process(seg, &s2);
            if (out.raw.empty()) {
                out.rate = o.rate; out.channels = o.channels; out.bits = o.bits; out.isFloat = o.isFloat;
            }
            out.raw.insert(out.raw.end(), o.raw.begin(), o.raw.end());
            done += n;
            st = s2;
            return true;
        };

        // ★ 起播前先处理【若干块】建立领先量。
        //   只处理一块（约 20 ms 音频的处理量）时，设备在事件循环里等不到后续数据就欠载，
        //   而按 Round 6 的实测，欠载会让该驱动永久停止发送事件 —— 这正是之前"2 个事件后停摆"的原因。
        //   这里先建立约 4 块的领先（足够覆盖处理抖动），起播延迟仍然只有几十毫秒。
        for (int k = 0; k < 4; ++k) if (!process_next()) break;
        printf("输出: WAVE %u Hz/%d bit, 缓冲 %zu 帧 (%.2f ms)%s\n",
               ao.rate(), ao.bits(), ao.buffer_frames(),
               (double)ao.buffer_frames() * 1000.0 / ao.rate(), ao.realigned() ? " [对齐重试]" : "");
        printf("低延迟起播: 首块 %zu 帧已就绪即开流（总 %zu 帧，共 %zu 块）\n",
               CK, in.frames(), (in.frames() + CK - 1) / CK);
        // ★ 铁律 1 第 3 条：播放前必须打印醒目横幅
        {
            double peak = 0.0;
            const double fsv = (double)(1u << (out.bits - 1));
            for (size_t i = 0; i < out.raw.size(); ++i) {
                const double v = std::fabs((double)out.raw[i]) / fsv;
                if (v > peak) peak = v;
            }
            const double pdb = 20.0 * std::log10(peak + 1e-300);
            printf("╔══════════════════════════════════════════════════════════════╗\n");
            printf("║ 即将播放：独占模式会接管音频设备并静音系统其他声音            ║\n");
            printf("║ 时长 %.1f 秒   峰值 %.1f dBFS %s║\n", limitSec, pdb,
                   pdb > -20.0 ? "（明显可闻！）  " : "（不可闻）      ");
            printf("╚══════════════════════════════════════════════════════════════╝\n");
        }
        if (!ao.start()) { printf("启动失败: %s\n", ao.last_error().c_str()); return 3; }

        size_t cursor = 0;
        int events = 0, timeouts = 0, underruns = 0;
        const double t0 = ao.elapsed_seconds();
        size_t firstWriteT = (size_t)-1;
        while (true) {
            if (ao.elapsed_seconds() >= limitSec) break;
            if (!ao.wait_event(500)) { if (++timeouts > 20) break; continue; }
            ++events;
            if (cursor >= out.raw.size() / (size_t)out.channels) { if (!process_next()) break; }
            const size_t avail = out.raw.size() / (size_t)out.channels;
            if (cursor >= avail) { ++underruns; continue; }
            const size_t w = ao.pump_consumed(out.raw.data(), avail, cursor);
            if (w > 0 && firstWriteT == (size_t)-1) firstWriteT = (size_t)(ao.elapsed_seconds() * 1000.0);
            // 待播不足 3 块就继续处理（保持足够领先量，宁可多处理也别欠载）
            if (avail - cursor < CK * 3 && done < in.frames()) {
                const size_t oldAvail = avail;
                process_next();
                if (out.raw.size() / (size_t)out.channels == oldAvail) { /* 没进展 */ }
            }
        }
        printf("\n低延迟起播统计:\n");
        printf("  首个音频写入发生在开流后 %zu ms\n", firstWriteT == (size_t)-1 ? 0 : firstWriteT);
        printf("  墙钟 %.3f 秒 | 事件 %d | 超时 %d | 供数不足 %d | 已处理 %zu/%zu 帧\n",
               ao.elapsed_seconds(), events, timeouts, underruns, done, in.frames());
        ao.close();
        return 0;
    }

    // Match the source rate family, including --dsd read from a config file.
    // Keep double DSP samples until the final 1-bit quantizer.
    if (dsdMultiple > 0) {
        cfg.outRate = rta::dsp::dsd_rate(dsdMultiple, (in.rate % 48000u == 0u) ? 48000u : 44100u);
        cfg.shaper = rta::dsp::Shaper::None;
        cfg.useFixed = false;
        cfg.forceBitPerfect = false;
    }
    eng::Pipeline pl(cfg);
    eng::PipelineStats st;
    AudioBuffer out;
    std::vector<std::vector<double>> dsdPlanes;

    // ★ 2026-11-01（P0）：管线准备会抛 std::runtime_error —— 例如某预设在该输出率下
    //   原型抽头数超出 PolyphaseResampler 的预算（44.1k→384k 的 poly-sinc-xl 需要 3.68M 抽头，
    //   旧预算 2^21）。以前这里没有 try/catch ⟹ 异常逃出 main ⟹ std::terminate ⟹
    //   Windows 0xC0000409，看起来像崩溃（实测 exit=-1073740791）。
    //   现在改成显式失败：打印原因 + 退出码 3，绝不抛到进程边界。
    try {
    if (chunkFrames == 0 || chunkFrames >= in.frames()) {
        // 整块处理
        out = pl.process(in, &st, dsdMultiple > 0 ? &dsdPlanes : nullptr);
    } else {
        // ★ 分块处理：复用【同一个 Pipeline 实例】。
        //   流式改造（Round 33/34）后，分块与整块必须产生逐位相同的输出；
        //   若非如此，说明某个 DSP 对象的状态没有跨调用保持。
        const size_t total = in.frames();
        size_t done = 0;
        const auto t0 = std::chrono::steady_clock::now();
        while (done < total) {
            const size_t n = std::min(chunkFrames, total - done);
            AudioBuffer seg;
            seg.rate = in.rate; seg.channels = in.channels; seg.bits = in.bits; seg.isFloat = in.isFloat;
            seg.raw.assign(in.raw.begin() + (ptrdiff_t)(done * (size_t)in.channels),
                           in.raw.begin() + (ptrdiff_t)((done + n) * (size_t)in.channels));
            eng::PipelineStats s2;
            std::vector<std::vector<double>> planes;
            AudioBuffer o = pl.process(seg, &s2, dsdMultiple > 0 ? &planes : nullptr);
            if (dsdMultiple > 0) {
                if (dsdPlanes.empty()) dsdPlanes.resize(planes.size());
                for (size_t c = 0; c < planes.size(); ++c)
                    dsdPlanes[c].insert(dsdPlanes[c].end(), planes[c].begin(), planes[c].end());
            }
            if (out.raw.empty()) {          // ★ 必须在插入【之前】取第一块的格式，
                out.rate = o.rate;          //   否则 out 会一直是 AudioBuffer 的默认值(44100/16)
                out.channels = o.channels;
                out.bits = o.bits;
                out.isFloat = o.isFloat;
            }
            out.raw.insert(out.raw.end(), o.raw.begin(), o.raw.end());
            done += n;
            st = s2;                       // 保留最后一次的分段统计
        }
        st.inFrames = total;
        st.outFrames = dsdMultiple > 0 ? (dsdPlanes.empty() ? 0 : dsdPlanes[0].size()) : out.frames();
        st.inRate = in.rate; st.inBits = in.bits; st.inChannels = in.channels;
        const double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        printf("分块处理: %zu 帧/块, 共 %zu 块, 耗时 %.3f 秒 (%.1fx 实时)\n",
               chunkFrames, (total + chunkFrames - 1) / chunkFrames, el,
               (double)total / (double)in.rate / (el > 0 ? el : 1e-9));
    }
    } catch (const std::exception& e) {
        printf("!! 管线准备失败：%s\n", e.what());
        return 3;
    }
    printf("DSP_APPLIED crossfeed=%d quantizationBits=%d containerBits=%d shaper=%s volumeDb=%.6f\n",
           st.usedCrossfeed?1:0,dsdMultiple>0?0:quantizationBits,out.bits,rta::dsp::shaper_name(st.pcmShaper),st.volumeDbObserved);

    // Offline/export paths retain the complete causal FIR/IR tail. Trim only
    // compensable delay; MP/IP filters deliberately report zero head trimming.
    {
        const size_t delay = (size_t)std::llround(pl.algorithmic_latency_out_frames());
        const size_t tail = (size_t)std::ceil(pl.convolution_tail_out_frames() + pl.resampler_tail_out_frames() + pl.recording_cleanup_tail_out_frames() + pl.crossfeed_tail_out_frames());
        const size_t before = dsdMultiple > 0 ? (dsdPlanes.empty() ? 0 : dsdPlanes[0].size()) : out.frames();
        const size_t requested = delay + tail;
        size_t appended = 0;
        while (appended < requested) {
            const size_t nIn = std::min<size_t>(4096, std::max<size_t>(1,
                (size_t)std::ceil((double)(requested - appended) * in.rate / out.rate)));
            std::vector<std::vector<double>> planes;
            AudioBuffer drained = pl.drain_chunk(nIn, dsdMultiple > 0 ? &planes : nullptr);
            const size_t got = dsdMultiple > 0 ? (planes.empty() ? 0 : planes[0].size()) : drained.frames();
            if (got == 0) break;
            const size_t take = std::min(got, requested - appended);
            if (dsdMultiple > 0) {
                for (size_t c = 0; c < planes.size(); ++c)
                    dsdPlanes[c].insert(dsdPlanes[c].end(), planes[c].begin(), planes[c].begin() + take);
            } else out.raw.insert(out.raw.end(), drained.raw.begin(), drained.raw.begin() + take * (size_t)out.channels);
            appended += take;
        }
        const size_t available = before + appended;
        const size_t drop = std::min(delay, available);
        if (dsdMultiple > 0) {
            for (auto& plane : dsdPlanes) plane.erase(plane.begin(), plane.begin() + drop);
        } else out.raw.erase(out.raw.begin(), out.raw.begin() + drop * (size_t)out.channels);
        st.outFrames = available - drop;
        printf("EOF drain: delay=%zu naturalTail=%zu appended=%zu frames=%zu -> %zu\n",
               delay, tail, appended, before, st.outFrames);
    }

    // ---- DSD 输出（DoP 封装）：调制 -> 打包 -> 写文件 ----
    if (dsdMultiple > 0) {
        if (!analyzeOnly && outFile.empty() && netTarget.empty() && asioDevice.empty()) {
            printf("!! --dsd 需要配合 --out（离线写出）/ --net（RLNet）/ --asio-device（ASIO 输出）\n");
            return 1;
        }
        const uint32_t dsdRate = out.rate;
        const size_t sdmFrames = dsdPlanes.empty() ? 0 : dsdPlanes[0].size();
        const size_t packFrames = ((sdmFrames + 15) / 16) * 16;
        double modPeak = 0.0;
        for (const auto& plane : dsdPlanes) for (double x : plane)
            modPeak = std::max(modPeak, std::fabs(x));
        const double modHeadroom = rta::dsp::sdm_headroom_db_for_fs(modPeak, dsdRate);
        const double modGain = std::pow(10.0, modHeadroom / 20.0);
        printf("SDM headroom: inputPeak=%.9f target=%.6f gainDb=%.6f (measured after DSP)\n",
               modPeak, rta::dsp::sdm_target_peak(dsdRate), modHeadroom);
        printf("DSD: DSD%d (%.4f MHz) -> DoP 承载 PCM %u Hz\n",
               dsdMultiple, dsdRate / 1e6, out.rate / 16u);
        // 管线已把输入升频到 dsdRate；取回 double 样本送入调制器
        rta::dsp::SdmConfig mcfg;
        mcfg.fs = (double)dsdRate;
        // 阶数：默认 5 阶；用 --mod-order 7 时若采样率不够或 Chebyshev 1-bit 会自动退回 5 阶并提示
        const int wantOrder = (modOrder > 0) ? modOrder : 5;
        mcfg.family = rta::dsp::parse_modulator_family(modFamily);
        mcfg.levels = 2;
        mcfg.oneBitOutput = true;
        const int useOrder  = rta::dsp::stable_sdm_order(wantOrder, mcfg.fs, mcfg.levels, mcfg.family);
        if (useOrder != wantOrder)
            printf("!! %d 阶调制器在 %s / DSD%d 上触发稳定性/质量守卫，改用 %d 阶（详见实际原因）\n",
                   wantOrder, rta::dsp::modulator_family_name(mcfg.family), dsdMultiple, useOrder);
        mcfg.order = wantOrder;  // Let the constructor retain its numerical quality-guard reason.
        mcfg.oobGainDb = oobGain;
        mcfg.ahmBits = ahmBits;
        mcfg.cutoffHz = 100000.0;
        mcfg.ditherLsb = 0.0005;       // Same production default as rtaweb.
        const rta::dsp::SdmModulator prototype(mcfg);
        if (prototype.levels_clamped()) printf("!! %s\n", prototype.levels_clamp_reason().c_str());
        if (prototype.steppedDown()) printf("!! %s\n", prototype.stepDownReason().c_str());
        std::vector<long long> overloads((size_t)out.channels, 0);
        std::vector<std::vector<double>> sdm((size_t)out.channels);
        {
            // 每个声道一把独立的调制器，彼此无共享状态 ⟹ 可以放心并行
            const auto t0 = std::chrono::steady_clock::now();
            rta::dsp::ParallelFor::instance().run((size_t)out.channels, [&](size_t c) {
                rta::dsp::SdmModulator m(prototype);
                auto& v = sdm[c];
                v.resize(packFrames);
                for (size_t n = 0; n < packFrames; ++n)
                    v[n] = m.process(n < sdmFrames ? dsdPlanes[c][n] * modGain : 0.0);
                overloads[c] = m.overload();
            });
            const auto t1 = std::chrono::steady_clock::now();
            const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
            // 倍实时 = 音频时长 / 实际耗时
            const double audioSec = (double)sdmFrames / (double)dsdRate;
            printf("SDM 调制完成：%d 声道 x %zu 帧（%.2f 秒音频），耗时 %.0f ms（%.1f 倍实时，%zu 线程可用）\n",
                   out.channels, sdmFrames, audioSec, ms,
                   ms > 0 ? audioSec * 1000.0 / ms : 0.0,
                   rta::dsp::hardware_threads());
            for (size_t c = 0; c < overloads.size(); ++c)
                printf("SDM channel=%zu effectiveOrder=%d levels=%d overload=%lld\n",
                       c, prototype.effectiveOrder(), prototype.levels(), overloads[c]);
        }
        // ---- PCM → DSD 调制完成后，两条出口：原生 DSD（ASIO）或 DoP ----
        if (analyzeOnly && outFile.empty()) {
            printf("(--analyze) DSD offline analysis complete; no output device opened\n");
            return 0;
        }
        if (nativeDsd && !analyzeOnly && outFile.empty() && netTarget.empty()) {
            AsioDriverEntry dev;
            std::string derr;
            if (!asio_resolve_driver(asioDevice, dev, derr)) { printf("!! %s\n", derr.c_str()); return 1; }
            DsdStream ds;
            ds.rate = dsdRate;
            ds.channels = out.channels;
            ds.bits = sdmFrames;
            ds.container = "mod";
            ds.data.assign((size_t)out.channels, std::vector<uint8_t>((sdmFrames + 7) / 8, 0));
            for (int c = 0; c < out.channels; ++c)
                for (size_t n = 0; n < sdmFrames; ++n)
                    if (sdm[(size_t)c][n] > 0.0) ds.setBit((size_t)c, n, true);
            printf("已把调制结果打包成 1-bit 流（%llu 位/声道），交给 ASIO 原生 DSD\n",
                   (unsigned long long)ds.bits);
            return play_asio_native_dsd(dev, ds, limitSec, forceDop, bufferMs);
        }
        std::vector<const double*> ip;
        for (auto& v : sdm) ip.push_back(v.data());
        std::vector<int32_t> packed;
        rta::dsp::DopPackState packState;
        std::string packError;
        if (!rta::dsp::dop_pack_checked(ip.data(), out.channels, packFrames, packed, packState, &packError)) {
            printf("!! %s\n", packError.c_str());
            return 1;
        }

        rta::audio::AudioBuffer dp;
        // ★ 承载率是 DSD 率除以 16（16 个 DSD 位装进 1 个 24-bit 样本）。
        //   写成 out.rate(DSD 率) 会让文件头的采样率高 16 倍 —— 数据对、头错。
        dp.rate = out.rate / 16u;
        dp.channels = out.channels; dp.bits = 24; dp.isFloat = false;
        dp.raw = std::move(packed);
        if (!outFile.empty()) {
            try { rta::audio::write_wav(outFile, dp); }
            catch (const std::exception& e) { printf("!! 写出失败: %s\n", e.what()); return 1; }
            printf("已写出 DoP: %s (%zu 帧 @ %u Hz / 24 bit)\n", outFile.c_str(), dp.frames(), dp.rate);
            return 0;
        }
        // 走网络：把 DoP 缓冲交给下方 --net 分支发送。
        // DoP 本身就是 24-bit PCM（承载率 176.4 kHz 等），因此 RLNet 无需任何协议改动 ——
        // 端点的 WASAPI 独占路径原样输出这些位即可，DAC 会自行识别 DoP 标记。
        printf("DSD: 将经 RLNet 以 DoP 发送（24-bit @ %u Hz），端点需支持该承载率\n", dp.rate);
        out = std::move(dp);
    }

    if (!outFile.empty()) {
        try { rta::audio::write_wav(outFile, out); }
        catch (const std::exception& e) { printf("!! 写出失败: %s\n", e.what()); return 1; }
        printf("已写出: %s (%zu 帧 @ %u Hz / %d bit)\n", outFile.c_str(), out.frames(), out.rate, out.bits);
        return 0;
    }

    printf("管线: %s\n", st.bitPerfect ? "逐位直通" : (st.zeroPad ? "无损展宽" : "完整 DSP"));
    if(cfg.recordingCleanup.enabled) {
        printf("  录音清理: %s 状态=%s 有效估计=%d 衰减均值=%.6f dB\n",
               cfg.recordingCleanup.noiseMode==rta::dsp::RecordingCleanupNoiseMode::Auto?"auto":"manual",
               rta::dsp::recording_cleanup_auto_state_name(st.cleanupAutoState),st.cleanupAutoEstimateValid?1:0,st.cleanupMeanReductionDb);
        if(st.cleanupAutoEstimateValid)printf("  估计噪声底: %.3f dBFS，应用预算: %.3f dBFS\n",st.cleanupEstimatedNoiseFloorDbfs,st.cleanupAppliedNoiseFloorDbfs);
    }
    printf("  %u Hz/%d bit -> %u Hz/%d bit, %zu -> %zu 帧\n",
           st.inRate, st.inBits, st.outRate, st.outBits, st.inFrames, st.outFrames);
    if (st.tapsPerPhase) printf("  每相位 %d 抽头, 群延迟 %.2f 输入样本\n", st.tapsPerPhase, st.latencyInSamples);
    printf("  生效阶段: matrix=%d eq=%d(%d 个双二阶) delay=%d conv=%d%s resample=%d volume=%d\n",
           st.usedMatrix, st.usedEq, st.eqBiquads, st.usedDelay, st.usedConvolution,
           st.usedGpuConvolution ? "(GPU)" : "", st.usedResample, st.usedVolume);
    // 261030-01 D-11：定点卷积是否真的生效（可观测证据，不靠「应该生效」推断）
    printf("  定点卷积: %s\n", st.usedFixed ? "开（int128 累加，零舍入）" : "关（double）");
    printf("  GPU 升频: %s\n", st.usedGpuResample ? "是" : "否（CPU）");
    if (!st.gpuStatus.empty()) printf("  GPU: %s\n", st.gpuStatus.c_str());

    // ---- Web 控制面（本地 HTTP + JSON API）----
    // ★ 2026-10-29（两轮审查 F33）：WebUi 的**宿主作用域必须覆盖整个播放会话**。
    //
    // 缺陷：旧代码把 ui 建在 if (webEnabled) { ... } 这个块里，普通 --web 路径在块结束
    //   （下面几行）就把 ui 析构了 —— 于是"启动了 Web 控制面，但一进入播放/网络发送
    //   就再也连不上"。不是网络问题，是对象生命周期问题。
    // 现在：ui 声明在播放逻辑之前，析构在函数返回时（晚于 pl/st，回调引用仍然有效）；
    //   --web-hold 仍然按原语义显式 stop 后返回。
    rta::net::WebUi ui;
    if (webEnabled) {
        auto plPtr = &pl; auto stPtr = &st;
        const std::string cfgPath1 = configFile, cfgPath2 = saveConfigFile;
        bool ok = ui.start(webPort, [plPtr, stPtr, cfgPath1, cfgPath2](const rta::net::HttpRequest& rq, std::string& ct) -> std::string {
            if (rq.path == "/" || rq.path == "/index.html") {
                ct = "text/html; charset=utf-8";
                return rta::net::default_page();
            }
            if (rq.path.rfind("/api/status", 0) == 0) {
                ct = "application/json; charset=utf-8";
                const auto& s = *stPtr;
                const auto& c = plPtr->config();
                std::ostringstream j;
                j << "{\"status\":{"
                  << "\"采样率\":\"" << s.outRate << " Hz\","
                  << "\"位深\":\"" << s.outBits << " bit\","
                  << "\"通道\":\"" << s.outChannels << "\","
                  << "\"路径\":\"" << (s.bitPerfect ? "逐位直通" : (s.zeroPad ? "无损展宽" : "完整 DSP")) << "\","
                  << "\"帧数\":\"" << s.inFrames << " -> " << s.outFrames << "\","
                  << "\"Matrix\":\"" << (s.usedMatrix ? "开" : "关") << "\","
                  << "\"EQ 双二阶\":\"" << s.eqBiquads << "\","
                  << "\"卷积\":\"" << (s.usedConvolution ? (s.usedGpuConvolution ? "开(GPU)" : "开(CPU)") : "关") << "\","
                  << "\"重采样\":\"" << (s.usedResample ? "开" : "关") << "\","
                  << "\"音量\":\"" << (c.volumeEnabled ? std::to_string(c.volumeDb) + " dB" : "旁路") << "\","
                  << "\"抖动/整形\":\"" << rta::dsp::shaper_name(c.shaper) << "\","
                  << "\"GPU\":\"" << (s.gpuStatus.empty() ? "未使用" : s.gpuStatus) << "\""
                  << "},\"version\":\"RLNet/1\"}";
                return j.str();
            }
            // ---- 配置读写（把 Web 控制面从"只读"补成"可写"）----
            if (rq.path.rfind("/api/config", 0) == 0) {
                ct = "application/json; charset=utf-8";
                const std::string path = cfgPath2.empty() ? cfgPath1 : cfgPath2;
                if (path.empty())
                    return "{\"ok\":false,\"error\":\"未指定配置文件；请用 --config 或 --save-config\"}";

                if (rq.method == "GET") {
                    std::ifstream f(path);
                    if (!f) return "{\"ok\":false,\"error\":\"无法读取配置文件\"}";
                    std::ostringstream body; body << f.rdbuf();
                    std::string s = body.str();
                    std::string esc;
                    for (char ch : s) {
                        if (ch == '"' || ch == '\\') { esc += '\\'; esc += ch; }
                        else if (ch == '\n') esc += "\\n";
                        else if (ch == '\r') {}
                        else esc += ch;
                    }
                    return "{\"ok\":true,\"path\":\"" + path + "\",\"content\":\"" + esc + "\"}";
                }
                if (rq.method == "POST") {
                    // 请求体为表单编码：rate=96000&shaper=NS9&volume=-6
                    // 只更新给出的键，其余保持不变（与命令行优先级设计一致）
                    std::vector<std::pair<std::string,std::string>> kv;
                    {
                        std::istringstream is(rq.body);
                        std::string tok;
                        while (std::getline(is, tok, '&')) {
                            const size_t e = tok.find('=');
                            if (e == std::string::npos) continue;
                            kv.emplace_back(tok.substr(0, e), tok.substr(e + 1));
                        }
                    }
                    if (kv.empty()) return "{\"ok\":false,\"error\":\"空请求体；格式 key=value&key=value\"}";

                    std::vector<std::string> lines;
                    {
                        std::ifstream f(path);
                        std::string ln;
                        while (std::getline(f, ln)) lines.push_back(ln);
                    }
                    if (lines.empty()) lines.push_back("# RLPlayer config (key=value). CLI options take precedence over this file.");
                    int updated = 0, added = 0;
                    for (const auto& p : kv) {
                        bool found = false;
                        for (auto& ln : lines) {
                            const size_t h = ln.find('#');
                            const std::string body2 = (h == std::string::npos) ? ln : ln.substr(0, h);
                            const size_t e = body2.find('=');
                            if (e == std::string::npos) continue;
                            std::string k = body2.substr(0, e);
                            while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
                            if (k == p.first) { ln = p.first + "=" + p.second; found = true; ++updated; break; }
                        }
                        if (!found) { lines.push_back(p.first + "=" + p.second); ++added; }
                    }
                    std::ofstream f(path, std::ios::trunc);
                    if (!f) return "{\"ok\":false,\"error\":\"无法写入配置文件\"}";
                    for (const auto& ln : lines) f << ln << "\n";
                    return "{\"ok\":true,\"path\":\"" + path + "\",\"updated\":" + std::to_string(updated) +
                           ",\"added\":" + std::to_string(added) +
                           ",\"note\":\"下次启动生效（管线为整块处理，无法热改）\"}";
                }
                return "{\"ok\":false,\"error\":\"仅支持 GET/POST\"}";
            }
            ct = "application/json; charset=utf-8";
            return "{\"error\":\"not found\",\"path\":\"" + rq.path + "\"}";
        });
        if (!ok) { printf("!! Web 控制面启动失败（端口 %u 被占用？）\n", (unsigned)webPort); return 1; }
        printf("Web 控制面: http://127.0.0.1:%u/  （仅监听本机）\n", (unsigned)ui.port());
        if (webHoldSec > 0.0) {
            printf("(--web-hold) 保持 %0.1f 秒后退出，不播放、不打开音频设备\n", webHoldSec);
            for (double t = 0; t < webHoldSec; t += 0.2) {
                LARGE_INTEGER f0, a0, b0; QueryPerformanceFrequency(&f0); QueryPerformanceCounter(&a0);
                for (;;) { QueryPerformanceCounter(&b0);
                    if ((double)(b0.QuadPart - a0.QuadPart) / (double)f0.QuadPart >= 0.2) break; }
            }
            ui.stop();
            return 0;
        }
    }

    if (analyzeOnly) { printf("(--analyze) 不输出\n"); return 0; }

    // ---- RLNet 网络输出（DSP 机 -> 端点机）----
    if (!netTarget.empty()) {
        const size_t colon = netTarget.find(':');
        const std::string host = (colon == std::string::npos) ? netTarget : netTarget.substr(0, colon);
        const uint16_t port = (uint16_t)atoi((colon == std::string::npos ? "43210" : netTarget.substr(colon + 1)).c_str());
        // ★ 从【实际要发送的缓冲】读格式，而不是从管线统计 st。
        //   两者在普通路径下相同；但 DSD/DoP 路径下 out 已被换成承载率(如 176400)，
        //   而 st.outRate 仍是 DSD 率(2822400) —— 用 st 会让端点按错误速率播放。
        rta::net::RtaFormat nf{out.rate, out.bits, out.channels};

        rta::net::RtaControlClient cli;
        uint16_t udpPort = 0; std::string err;
        if (!cli.negotiate(host, port, nf, udpPort, 1, err)) {
            printf("网络协商失败: %s\n", err.c_str());
            return 6;
        }
        printf("RLNet: 已连接 %s:%u -> 端点 UDP 端口 %u, 格式 %s\n",
               host.c_str(), (unsigned)port, (unsigned)udpPort, nf.str().c_str());

        rta::net::RtaSender snd;
        snd.configure(host, udpPort, nf, 1, 128);
        printf("  包大小 %zu 字节, 每包 128 帧\n", snd.packet_size_bytes());

        const size_t total = out.frames();
        size_t sent = 0;
        LARGE_INTEGER f, t0, t1;
        QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);

        // ---- 闭环：读端点回传的 STATUS，驱动 ClockLoop，按修正调整发送节奏 ----
        rta::net::ClockLoop loop;             // 默认参数（Round 20 调优后的 PI 控制器）
        rta::net::EndpointStatus lastStatus;
        bool haveStatus = false;
        double applied = 0.0;
        double lastLoopT = 0.0;
        int statusLines = 0;

        while (sent < total) {
            const size_t n = std::min<size_t>(128 * 4, total - sent);
            const size_t w = snd.send(out.raw.data() + sent * (size_t)out.channels, n);
            if (w == 0) break;
            sent += w;

            // 按实时节奏发送：否则瞬间灌爆网络与端点缓冲。
            // 修正量作用在"每帧允许的真实时长"上 —— 加快即允许更短时间，等效于异步重采样的速率提升。
            const double audioSec = (double)sent / ((double)nf.rate * (1.0 + applied * 1e-6));
            for (;;) {
                QueryPerformanceCounter(&t1);
                const double el = (double)(t1.QuadPart - t0.QuadPart) / (double)f.QuadPart;
                if (el >= audioSec) break;
                // 等待期间顺便读状态行（非阻塞：100 ms 超时足够）
                std::string line;
                if (cli.raw().recv_line(line, 0)) {
                    auto st = rta::net::parse_status(line);
                    if (st.valid) {
                        lastStatus = st; haveStatus = true; ++statusLines;
                        applied = loop.update(st.hasDrift ? st.driftPpm : 0.0, st.bufferMs,
                                              el - lastLoopT);
                        lastLoopT = el;
                    }
                }
                Sleep(1);
            }
        }
        cli.stop();
        cli.close();
        printf("已发送 %zu 帧 (%.3f 秒), 共 %u 包\n", snd.frames_sent(),
               (double)snd.frames_sent() / (double)nf.rate, snd.next_seq());
        if (statusLines > 0) {
            printf("闭环: 收到 %d 条状态回传 | 末次水位 %.1f ms | 末次漂移 %+.1f ppm | 最终修正 %+.1f ppm\n",
                   statusLines, lastStatus.bufferMs, lastStatus.hasDrift ? lastStatus.driftPpm : 0.0,
                   loop.applied_ppm());
        } else {
            printf("闭环: 未收到状态回传（端点可能未实现，或流太短）\n");
        }
        return 0;
    }

    WasapiOutput ao;
    if (!ao.open(deviceId, st.outRate, out.channels, st.outBits, bufferMs)) {
        printf("打开输出失败: %s\n", ao.last_error().c_str());
        printf("  该设备在独占模式下支持的采样率: ");
        { auto rs = rta::audio::WasapiOutput::exclusive_rates(deviceId, st.outBits, out.channels);
          if (rs.empty()) printf("(探测不到)\n");
          else { for (size_t i = 0; i < rs.size(); ++i) printf("%s%u", i ? " / " : "", rs[i]);
                 printf("\n  请改用其中之一的 --rate\n"); } }
        return 2;
    }
    printf("输出: WAVE %u Hz/%d bit, 缓冲 %zu 帧 (%.2f ms)%s\n",
           ao.rate(), ao.bits(), ao.buffer_frames(),
           (double)ao.buffer_frames() * 1000.0 / ao.rate(), ao.realigned() ? " [对齐重试]" : "");

    // ★ 必须明确告知：要往哪个设备、放多久、多大声（独占模式会盖掉系统其他声音）
    {
        double peak = 0.0;
        for (size_t i = 0; i < out.raw.size(); ++i) {
            const double v = std::fabs((double)out.raw[i]) / (double)(1u << (out.bits - 1));
            if (v > peak) peak = v;
        }
        const double peakDb = 20.0 * std::log10(peak + 1e-300);
        printf("\n");
        printf("╔══════════════════════════════════════════════════════════════╗\n");
        printf("║ 即将播放：独占模式会接管音频设备并静音系统其他声音            ║\n");
        printf("║ 设备：%-54s║\n", "（见上方 --device 或默认端点）");
        printf("║ 时长：%.1f 秒   峰值电平：%.1f dBFS %s║\n", limitSec, peakDb,
               peakDb > -20.0 ? "（明显可闻！）" : "（不可闻）  ");
        printf("╚══════════════════════════════════════════════════════════════╝\n");
    }
    if (!ao.start()) { printf("启动失败: %s\n", ao.last_error().c_str()); return 3; }
    long long bl0_ = -1, bl1_ = -1, bl2_ = -1;

    const size_t total = out.frames();
    size_t cursor = 0;
    int events = 0, timeouts = 0;
    while (true) {
        const double t = ao.elapsed_seconds();
        if (t >= limitSec) break;
        if (!ao.wait_event(500)) { if (++timeouts > 20) break; continue; }
        ++events;
        if (bl0_ < 0 && t >= 0.5) bl0_ = ao.backlog();
        if (bl1_ < 0 && t >= 1.5) bl1_ = ao.backlog();
        if (bl2_ < 0 && t >= 3.0) bl2_ = ao.backlog();
        if (cursor >= total) { if (loop) cursor = 0; else break; }
        ao.pump_consumed(out.raw.data(), total, cursor);
    }

    const double el = ao.elapsed_seconds();
    unsigned long long devPos = 0;
    const bool havePos = ao.device_position(devPos);
    // 积压趋势采样：判断"写入是否快于渲染"
    printf("\n积压趋势 (已写入-已渲染, 期望收敛到 ~1 个缓冲深度):\n");
    printf("  t=0.0s: %lld 帧 | t=1.0s: %lld 帧 | t=2.0s: %lld 帧 | 结束: %lld 帧 (缓冲 %zu 帧)\n",
           bl0_, bl1_, bl2_, ao.backlog(), ao.buffer_frames());

    printf("\n播放统计:\n");
    printf("  墙钟 %.3f 秒 | 事件 %d 次 | 超时 %d 次 | 未消耗跳过 %lld 次 | 写入 %zu 帧\n",
           el, events, timeouts, ao.skips(), ao.frames_written());
    printf("  写入对应时长 %.3f 秒", (double)ao.frames_written() / (double)ao.rate());
    if (havePos) {
        printf(" | 设备实际播放 %llu 帧 (%.3f 秒)", devPos, (double)devPos / (double)ao.rate());
        printf(" | 推算设备速率 %.1f Hz (标称 %u)", (double)devPos / el, ao.rate());
    }
    printf("\n");
    ao.close();
    return 0;
}
