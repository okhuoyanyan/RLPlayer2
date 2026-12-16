#pragma once
#include "mobile_rtanet_pcm.h"
#include <charconv>

namespace mobile_rtanet {
struct OutputSelection {
    std::string backend, device, reason;
    bool supported() const { return reason.empty(); }
    bool exclusive() const { return backend == "wasapi" || backend == "wasapi-exclusive"; }
};

inline OutputSelection selected_output(bool resolveAsio = true) {
    OutputSelection selected{conf_get("backend", "wasapi"), conf_get("device", ""), {}};
    if (selected.backend.empty()) selected.backend = "wasapi";
    if (selected.backend == "null") return selected;
    if (!selected.exclusive() && selected.backend != "wasapi-shared" && selected.backend != "asio")
        selected.reason = "请在电脑选用 WASAPI 或 ASIO 本地输出";
    else if (g_cdOffline)
        selected.reason = "当前离线模式不允许打开音频设备";
    else if (selected.device.empty())
        selected.reason = "请先在电脑明确选定音频输出设备";
    else if (resolveAsio && selected.backend == "asio") {
        std::string resolved;
        if (resolve_asio_selection(selected.device, rta::audio::asio_enum_drivers(), resolved, selected.reason))
            selected.device = std::move(resolved);
    }
    return selected;
}

inline bool can_enable_dop(const OutputSelection& selected) {
    // ASIO 走原生 DSD（驱动自报能力），不需要 DoP；DoP 只用于 WASAPI 独占。
    return selected.supported() && selected.exclusive() && !selected.device.empty();
}

inline auto dop_settings_path() { return fs::u8path(path_in_exe_dir("rlplayer-rlnet-dop.conf")); }

struct DopLimit {
    int maxLevel = 0;
    bool allow48k = false;

    bool accepts(uint32_t bitRate) const {
        const uint32_t family = bitRate % 48000u == 0 ? 48000u : 44100u;
        return maxLevel > 0 && bitRate <= family * static_cast<uint32_t>(maxLevel) &&
            (family != 48000u || allow48k);
    }
};

inline bool valid_dop_level(int level) {
    return level == 64 || level == 128 || level == 256 || level == 512 || level == 1024;
}

inline DopLimit dop_limit(const std::string& device) {
    if (device.empty()) return {};
    const auto path = dop_settings_path();
    std::lock_guard lock(rta::meta::meta_file_mutex(path));
    std::ifstream file(path);
    for (std::string line; std::getline(file, line);) {
        const auto at = line.find('\t');
        if (line.substr(0, at) != device) continue;
        if (at == std::string::npos) return {64, false};
        const auto last = line.find('\t', at + 1);
        if (last == std::string::npos) return {};
        int level = 0;
        const auto* end = line.data() + last;
        const auto parsed = std::from_chars(line.data() + at + 1, end, level);
        if (parsed.ec == std::errc() && parsed.ptr == end && valid_dop_level(level))
            return {level, line.substr(last + 1) == "1"};
        return {};
    }
    return {};
}

inline bool dop_allowed(const std::string& device) { return dop_limit(device).maxLevel > 0; }

inline bool set_dop_allowed(const std::string& device, bool enabled, int maxLevel = 64, bool allow48k = false) {
    if (device.empty() || device.find_first_of("\r\n\t") != std::string::npos ||
        (enabled && !valid_dop_level(maxLevel))) return false;
    const auto path = dop_settings_path();
    std::lock_guard lock(rta::meta::meta_file_mutex(path));
    std::string updated;
    {
        std::ifstream file(path);
        for (std::string line; std::getline(file, line);)
            if (!line.empty() && line.substr(0, line.find('\t')) != device) updated += line + '\n';
        if (file.bad()) return false;
    }
    if (enabled) updated += device + '\t' + std::to_string(maxLevel) + '\t' + (allow48k ? "1\n" : "0\n");
    return rta::meta::meta_write_atomic(path, updated);
}

struct ComScope {
    HRESULT result;
    explicit ComScope(DWORD mode = COINIT_MULTITHREADED) : result(CoInitializeEx(nullptr, mode)) {}
    ~ComScope() { if (SUCCEEDED(result)) CoUninitialize(); }
};

struct DopCarriers {
    int maxLevel{};
    bool allow48k{};
};

// 探测设备实际接受的 DoP 载波（24-bit PCM），自动得出最高档位与是否含 48k 系列。
// 注意：这只能证明“设备接受载波 PCM”，不能证明 DAC 真的解码 DoP；所以仍由用户做一次
// “说明书确认支持 DoP”的安全确认，避免把 DoP 标记当普通 PCM 放出噪声。
inline DopCarriers detect_dop_carriers(const OutputSelection& selected) {
    DopCarriers result;
    if (!selected.exclusive() || selected.device.empty()) return result;
    ComScope com;
    if (FAILED(com.result)) return result;
    std::vector<ExclusiveFormatRequest> formats;
    for (const uint32_t bitRate : sdm_rates)
        formats.push_back({bitRate / 16u, 2, 24, ExclusiveFormatPolicy::Dop});
    const auto accepted = WasapiOutput::probe_exact_formats(selected.device, formats);
    for (size_t i = 0; i < formats.size(); ++i) {
        if (!accepted[i]) continue;
        const uint32_t bitRate = sdm_rates[i];
        const uint32_t family = bitRate % 48000u == 0 ? 48000u : 44100u;
        const int level = int(bitRate / family);
        if (level > result.maxLevel) result.maxLevel = level;
        if (family == 48000u) result.allow48k = true;
    }
    return result;
}

inline bool set_dop_auto(const std::string& device) {
    if (device.empty()) return false;
    OutputSelection selected{"wasapi", device, {}};
    const auto detected = detect_dop_carriers(selected);
    if (detected.maxLevel <= 0) return false;
    return set_dop_allowed(device, true, detected.maxLevel, detected.allow48k);
}

struct SharedLayout {
    uint32_t rate = 0, mask = 0;
    int channels = 0;
    rta::audio::SharedSampleFmt sample = rta::audio::SharedSampleFmt::Unsupported;

    int precision() const {
        return sample == rta::audio::SharedSampleFmt::Float32 ? 24 : rta::audio::shared_fmt_valid_bits(sample);
    }
    bool supports_channels(int source) const {
        return (channels == source && (!mask || mask == (source == 2 ? 0x0003u : 0x0004u))) ||
               stereo_to_standard_surround(source, channels, mask);
    }
};

inline bool query_shared(const std::string& device, SharedLayout& layout) {
    bool isFloat = false;
    std::string why;
    return rta::audio::WasapiSharedOutput::query_mix_format(device, layout.rate, layout.channels, isFloat,
                                                         why, &layout.sample, &layout.mask);
}

struct PcmCapability { uint32_t rate; int channels, bits; };
struct SdmCapability { uint32_t bitRate; const char* encapsulation; };
struct Capabilities {
    std::vector<PcmCapability> pcm;
    std::vector<SdmCapability> sdm;
    std::string reason, sdmReason;
    uint32_t sharedRate = 0;
    int sharedChannels = 0;
};

inline void add_pcm_rate(Capabilities& caps, uint32_t rate, int channels, int precision) {
    for (const int bits : {16, 24, 32})
        if (bits <= precision) caps.pcm.push_back({rate, channels, bits});
}

inline Capabilities probe_asio(const OutputSelection& selected, const std::vector<uint32_t>& rates) {
    using namespace rta::audio;
    Capabilities caps;
    std::unique_lock lock(g_ps.sessionMx, std::try_to_lock);
    if (!lock || g_ps.playing.load() || g_ps.paused.load() || g_cdActive.load()) {
        caps.reason = "电脑正忙，停止当前播放后可重新查询 ASIO";
        return caps;
    }
    ComScope com(COINIT_APARTMENTTHREADED);
    CLSID clsid{};
    std::wstring id(selected.device.begin(), selected.device.end());
    if (FAILED(com.result) || FAILED(CLSIDFromString(id.c_str(), &clsid))) {
        caps.reason = "无法查询所选 ASIO 驱动";
        return caps;
    }
    IASIO* driver = nullptr;
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, clsid, reinterpret_cast<void**>(&driver))) ||
        !driver) {
        caps.reason = "无法查询所选 ASIO 驱动";
        return caps;
    }
    struct Release { IASIO* ptr; ~Release() { ptr->Release(); } } release{driver};
    long inputs = 0, outputs = 0;
    if (!asio_guarded_init(driver, nullptr) || preset_asio_get_channels(driver, &inputs, &outputs) != ASE_OK ||
        outputs < 1) {
        caps.reason = "所选 ASIO 驱动未连接、被占用或没有输出声道";
        return caps;
    }
    std::array<int, 2> precision{};
    for (int i = 0; i < std::min<long>(outputs, 2); ++i) {
        ASIOChannelInfo info{};
        info.channel = i;
        if (asio_guarded_channel_info(driver, &info) == ASE_OK) precision[i] = asio_exact_pcm_bits(info.type);
    }
    for (const auto rate : rates) {
        if (preset_asio_can_sample_rate(driver, rate) != ASE_OK) continue;
        add_pcm_rate(caps, rate, 1, precision[0]);
        add_pcm_rate(caps, rate, 2, std::min(precision[0], precision[1]));
    }
    ASIOIoFormat format{};
    format.formatType = kASIODSDFormat;
    const auto native = asio_guarded_future(driver, kAsioCanDoIoFormat, &format);
    if (outputs >= 2 && reinterpret_cast<intptr_t>(native) == ASE_SUCCESS && format.formatType == kASIODSDFormat) {
        for (const auto rate : sdm_rates)
            if (preset_asio_can_sample_rate(driver, rate) == ASE_OK) caps.sdm.push_back({rate, "native"});
    }
    if (caps.sdm.empty()) caps.sdmReason = "所选 ASIO 驱动未声明可用的原生 DSD 位率";
    return caps;
}

inline Capabilities probe_output(const OutputSelection& selected, uint32_t requestedRate) {
    using namespace rta::audio;
    Capabilities caps;
    if (!selected.supported()) {
        caps.reason = selected.reason;
        return caps;
    }
    std::vector<uint32_t> rates(pcm_rates.begin(), pcm_rates.end());
    if (requestedRate && std::find(rates.begin(), rates.end(), requestedRate) == rates.end())
        rates.push_back(requestedRate);
    if (selected.backend == "null") {
        for (const auto rate : rates)
            for (const int channels : {1, 2}) add_pcm_rate(caps, rate, channels, 32);
        for (const auto rate : sdm_rates) caps.sdm.push_back({rate, "null"});
        return caps;
    }
    if (selected.backend == "asio") return probe_asio(selected, rates);
    ComScope com;
    if (FAILED(com.result)) {
        caps.reason = "无法查询所选 WASAPI 端点";
        return caps;
    }
    if (selected.backend == "wasapi-shared") {
        SharedLayout layout;
        if (!query_shared(selected.device, layout)) {
            caps.reason = "无法查询所选 WASAPI 共享端点";
            return caps;
        }
        caps.sharedRate = layout.rate;
        caps.sharedChannels = layout.channels;
        if (layout.rate >= 8000 && layout.rate <= max_pcm_rate) {
            for (const int channels : {1, 2})
                if (layout.supports_channels(channels)) add_pcm_rate(caps, layout.rate, channels, layout.precision());
        }
        caps.sdmReason = "WASAPI 共享模式无法保持 DoP 标记，请选用支持 DSD 的独占端点";
        return caps;
    }
    std::vector<ExclusiveFormatRequest> formats;
    for (const auto rate : rates)
        for (const int channels : {1, 2})
            for (const int bits : {16, 24, 32}) formats.push_back({rate, channels, bits});
    const auto dop = dop_limit(selected.device);
    for (const auto rate : sdm_rates) {
        if (dop.accepts(rate))
            formats.push_back({rate / 16, 2, 24, ExclusiveFormatPolicy::Dop});
    }
    const auto accepted = WasapiOutput::probe_exact_formats(selected.device, formats);
    for (size_t i = 0; i < formats.size(); ++i) {
        if (!accepted[i]) continue;
        const auto& f = formats[i];
        if (f.policy == ExclusiveFormatPolicy::Dop) caps.sdm.push_back({f.rate * 16, "dop"});
        else caps.pcm.push_back({f.rate, f.channels, f.bits});
    }
    if (caps.sdm.empty()) caps.sdmReason = dop.maxLevel ? "所选端点未接受可完整保留 DoP 的整数载波"
                                                       : "请先在电脑确认所选 DAC 支持 DoP";
    return caps;
}

inline std::string capabilities(const OutputSelection& selected, uint32_t requestedRate) {
    const auto caps = probe_output(selected, requestedRate);
    std::string reason = caps.reason;
    if (reason.empty() && caps.pcm.empty() && caps.sdm.empty()) reason = "所选端点未报告可用的音频格式";
    std::ostringstream out;
    out << "{\"ok\":true,\"protocol\":2,\"maxBatchBytes\":" << batch_limit
        << ",\"backend\":\"" << jesc(selected.backend) << "\",\"reason\":\"" << jesc(reason)
        << "\",\"sdmReason\":\"" << jesc(caps.sdmReason)
        << "\",\"sharedRate\":" << caps.sharedRate << ",\"sharedChannels\":" << caps.sharedChannels
        << ",\"physicalOutput\":" << (selected.backend == "null" ? "false" : "true");
    if (selected.backend == "null") out << ",\"pcmRateRange\":[8000," << max_pcm_rate << ']';
    out << ",\"pcm\":[";
    bool comma = false;
    for (const auto& f : caps.pcm) {
        if (comma) out << ',';
        comma = true;
        out << "{\"rate\":" << f.rate << ",\"bits\":" << f.bits << ",\"channels\":" << f.channels << '}';
    }
    out << "],\"sdm\":[";
    comma = false;
    for (const auto& f : caps.sdm) {
        if (comma) out << ',';
        comma = true;
        out << "{\"bitRate\":" << f.bitRate << ",\"channels\":2,\"encapsulation\":\"" << f.encapsulation << "\"}";
    }
    out << "]}";
    return out.str();
}

inline std::string format_rejection(const OutputSelection& selected, const RtaHeader& f) {
    using namespace rta::audio;
    const bool sdm = is_sdm(f);
    if (selected.backend == "wasapi-shared" && sdm)
        return "WASAPI 共享模式无法保持 DoP 标记，请选用支持 DSD 的独占端点";
    if (selected.exclusive() && sdm) {
        const auto limit = dop_limit(selected.device);
        if (!limit.maxLevel) return "请先在电脑确认所选 DAC 支持 DoP";
        if (!limit.accepts(f.rate * 32u)) return "手机请求的 DSD 位率超出电脑确认的 DAC DoP 范围";
    }
    if (selected.backend == "null" || selected.backend == "asio") return {};
    ComScope com;
    if (FAILED(com.result)) return "无法查询已选 WASAPI 端点";
    if (selected.backend == "wasapi-shared") {
        SharedLayout layout;
        if (!query_shared(selected.device, layout)) return "无法查询已选 WASAPI 共享端点";
        if (layout.rate != f.rate)
            return "共享端点的系统采样率为 " + std::to_string(layout.rate) + " Hz，与手机采样率不一致";
        if (!layout.supports_channels(f.channels) || layout.precision() < f.bits)
            return "共享端点无法保留手机的声道布局或 PCM 有效位深";
        return {};
    }
    const auto checked = WasapiOutput::probe_exact_formats(selected.device,
        {{sdm ? f.rate * 2u : f.rate, f.channels, sdm ? 24 : f.bits,
          sdm ? ExclusiveFormatPolicy::Dop : ExclusiveFormatPolicy::ExactPcm}});
    if (!checked.front()) return sdm ? "已选 WASAPI 独占端点未接受所请求的整数 DoP 载波"
                                      : "已选 WASAPI 独占端点无法保留手机的 PCM 采样率、声道或位深";
    return {};
}
}
