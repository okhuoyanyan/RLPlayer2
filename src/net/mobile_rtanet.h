#pragma once
#include "mobile_rtanet_output.h"
#include <condition_variable>
#include <utility>

// The dedicated mobile HTTP handler owns pairing. This receiver is included
// after rtaweb's player and output definitions so it shares desktop ownership.
namespace mobile_rtanet {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
struct Reply { int status; std::string body; };
inline Reply error(int status, const std::string& text) {
    return {status, "{\"ok\":false,\"error\":\"" + jesc(text) + "\"}"};
}

struct Stream {
    std::mutex mx;
    std::condition_variable ready;
    std::string owner;
    Clock::time_point expiry{}, last{Clock::now()};
    RtaHeader format{};
    std::deque<std::vector<uint8_t>> queue;
    size_t queueOffset = 0;
    uint32_t sequence = 0;
    uint64_t received = 0, rendered = 0, pending = 0;
    uint64_t digest = 14695981039346656037ull;
    Clock::time_point waitingSince{};
    uint64_t sourceWaitEvents = 0, sourceWaitUs = 0;
    uint64_t sharedEmptyPaddingEvents = 0;
    size_t largestAcceptedBatchBytes = 0;
    int outputChannels = 0, outputBits = 0, outputContainerBits = 0;
    uint32_t outputRate = 0;
    uint32_t outputChannelMask = 0;
    std::string stage = "starting", detail, output, encapsulation;
    bool eof = false, done = false, exact = false, paused = false, modern = false;
    std::atomic<bool> cancelled{false};
};
inline std::mutex stream_access;
inline std::shared_ptr<Stream> active;

inline bool cancelled(const Stream& s) {
    return s.cancelled.load() || g_ps.stop.load() || Clock::now() >= s.expiry;
}

inline uint64_t waiting_us(const Stream& s, Clock::time_point now) {
    if (s.waitingSince == Clock::time_point{}) return 0;
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(now - s.waitingSince).count());
}

// The stream mutex covers the current wait and its accumulated duration.
inline bool close_source_wait(Stream& s, Clock::time_point now) {
    if (s.waitingSince == Clock::time_point{}) return false;
    s.sourceWaitUs += waiting_us(s, now);
    s.waitingSince = {};
    return true;
}

inline Reply describe(const Stream& s) {
    const bool sdm = is_sdm(s.format);
    return {200, "{\"ok\":true,\"state\":\"" + s.stage +
        "\",\"detail\":\"" + jesc(s.detail) + "\",\"output\":\"" + jesc(s.output) +
        "\",\"format\":\"" + (sdm ? "sdm" : "pcm") +
        "\",\"encapsulation\":\"" + s.encapsulation + "\"" +
        ",\"dsdBitRate\":" + std::to_string(sdm ? s.format.rate * 32u : 0u) +
        ",\"paused\":" + (s.paused ? "true" : "false") +
        ",\"stream\":" + std::to_string(s.format.streamId) +
        ",\"rate\":" + std::to_string(s.format.rate) +
        ",\"bits\":" + std::to_string(s.format.bits) +
        ",\"channels\":" + std::to_string(s.format.channels) +
        ",\"maxBatchBytes\":" + std::to_string(batch_limit) +
        ",\"largestAcceptedBatchBytes\":" + std::to_string(s.largestAcceptedBatchBytes) +
        ",\"outputChannels\":" + std::to_string(s.outputChannels) +
        ",\"outputChannelMask\":" + std::to_string(s.outputChannelMask) +
        ",\"outputRate\":" + std::to_string(s.outputRate) +
        ",\"outputBits\":" + std::to_string(s.outputBits) +
        ",\"outputContainerBits\":" + std::to_string(s.outputContainerBits) +
        ",\"receivedFrames\":" + std::to_string(s.received) +
        ",\"renderedFrames\":" + std::to_string(s.rendered) +
        ",\"sourceWaitEvents\":" + std::to_string(s.sourceWaitEvents) +
        ",\"sourceWaitUs\":" + std::to_string(s.sourceWaitUs + waiting_us(s, Clock::now())) +
        ",\"sharedEmptyPaddingEvents\":" + std::to_string(s.sharedEmptyPaddingEvents) +
        ",\"transportFnv64\":\"" + std::to_string(s.digest) + "\"" +
        ",\"transportPcmFnv64\":\"" + std::to_string(s.digest) + "\""
        ",\"exactOutput\":" + (s.exact ? "true" : "false") + "}"};
}

inline bool pull(Stream& s, std::vector<uint8_t>& bytes, size_t targetFrames) {
    const size_t target = targetFrames * frame_bytes(s.format);
    while (bytes.size() < target) {
        if (s.queue.empty()) return false;
        const auto& front = s.queue.front();
        const auto count = std::min(target - bytes.size(), front.size() - s.queueOffset);
        const auto first = front.begin() + s.queueOffset;
        bytes.insert(bytes.end(), first, first + count);
        s.queueOffset += count;
        if (s.queueOffset == front.size()) {
            s.queue.pop_front();
            s.queueOffset = 0;
        }
    }
    return true;
}

inline void finish(Stream& s, const std::string& stage, std::string detail) {
    std::lock_guard lock(s.mx);
    close_source_wait(s, Clock::now());
    s.stage = stage;
    s.detail = std::move(detail);
    s.done = true;
    g_mobileCastActive.store(false);
    s.queue.clear();
    s.queueOffset = 0;
    s.pending = 0;
    s.paused = false;
    s.ready.notify_all();
    g_ps.playing.store(false);
    g_ps.paused.store(false);
    std::lock_guard player(g_ps.mtx);
    g_ps.rawVolumeLocked = false;
    g_ps.rlnetOutput = false;
}

inline void render(const std::shared_ptr<Stream>& s, const OutputSelection& selected, int bufferMs) {
    using namespace rta::audio;
    const auto f = s->format;
    const bool sdm = is_sdm(f);
    const bool silent = selected.backend == "null";
    const bool shared = selected.backend == "wasapi-shared";
    const bool useAsio = selected.backend == "asio";
    const bool exclusive = !silent && !shared && !useAsio;
    const bool useDop = sdm && exclusive;
    const unsigned carrierFactor = sdm && !silent ? 2 : 1;
    const auto sinkRate = f.rate * carrierFactor;
    const auto bitRate = sdm ? f.rate * 32u : 0u;
    const auto sinkBits = useDop ? 24 : sdm ? 1 : f.bits;
    const auto formatPolicy = useDop ? ExclusiveFormatPolicy::Dop :
        s->modern ? ExclusiveFormatPolicy::ExactPcm : ExclusiveFormatPolicy::Legacy;
    ComScope com(useAsio ? COINIT_APARTMENTTHREADED : COINIT_MULTITHREADED);
    WasapiOutput output;
    WasapiSharedOutput mixer;
    AsioDriver asio;
    AsioBufferedStream asioStream(asio);
    const auto finish_here = [&](const std::string& phase, std::string detail = {}) {
        output.close();
        mixer.close();
        asio.close();
        finish(*s, phase, std::move(detail));
    };

    size_t deviceFrames = std::max(sinkRate / 100u, 1u);
    size_t minDeviceFrames = deviceFrames;
    int outputChannels = f.channels;
    int outputBits = silent ? 0 : sinkBits;
    int containerBits = 0;
    uint32_t outputMask = 0;
    bool expandStereo = false;
    bool exact = false;
    std::string asioError;
    if (!silent && FAILED(com.result)) {
        finish_here("failed", "无法初始化电脑音频输出");
        return;
    }
    if (shared) {
        SharedLayout layout;
        if (!query_shared(selected.device, layout)) {
            finish_here("failed", "无法查询已选 WASAPI 共享端点");
            return;
        }
        if (layout.rate != f.rate) {
            finish_here("failed", "共享端点混音格式为 " + std::to_string(layout.rate) + " Hz / " +
                        std::to_string(layout.channels) + " 声道，与手机采样率不一致");
            return;
        }
        if (!layout.supports_channels(f.channels) || layout.precision() < f.bits) {
            finish_here("failed", "共享端点的混音格式无法保留手机的声道布局或 PCM 有效位深");
            return;
        }
        outputChannels = layout.channels;
        outputMask = layout.mask;
        expandStereo = stereo_to_standard_surround(f.channels, outputChannels, outputMask);
        if (!mixer.open(selected.device, f.rate, outputChannels, f.bits, bufferMs) ||
            mixer.mix_rate() != f.rate || mixer.mix_channels() != outputChannels ||
            mixer.mix_channel_mask() != outputMask || mixer.mix_format() != layout.sample) {
            finish_here("failed", "无法以手机音频格式打开已选 WASAPI 共享端点");
            return;
        }
        outputBits = layout.precision();
        containerBits = shared_fmt_bytes(layout.sample) * 8;
    } else if (useAsio) {
        if (sdm) {
            if (!asio.open_dsd(selected.device, bitRate, f.channels, asioError, nullptr, bufferMs) ||
                std::abs(asio.dsd_info().rateReadback - bitRate) > 0.5) {
                finish_here("failed", "所选 ASIO 设备无法按目标位率输出原生 DSD" +
                            (asioError.empty() ? std::string() : "：" + asioError));
                return;
            }
            if (asio.channels() == f.channels && asio.channel_type(0) != asio.channel_type(1)) {
                finish_here("failed", "所选 ASIO 设备的两个 DSD 声道位序不一致");
                return;
            }
            containerBits = 1;
        } else {
            if (!asio.open(selected.device, sinkRate, f.channels, sinkBits, asioError, nullptr,
                           false, bufferMs, false, true)) {
                finish_here("failed", "所选 ASIO 设备无法按手机格式输出 PCM：" + asioError);
                return;
            }
            outputBits = asio_exact_pcm_bits(asio.channel_type(0));
            containerBits = asio_cd_pcm_bits(asio.channel_type(0));
            exact = asio.channel_type(0) != ASIOSTFloat32LSB;
            for (int i = 1; i < asio.channels(); ++i) {
                outputBits = std::min(outputBits, asio_exact_pcm_bits(asio.channel_type(i)));
                containerBits = std::min(containerBits, asio_cd_pcm_bits(asio.channel_type(i)));
                exact = exact && asio.channel_type(i) != ASIOSTFloat32LSB;
            }
        }
        if (asio.channels() != f.channels) {
            finish_here("failed", "所选 ASIO 设备没有请求的声道数");
            return;
        }
        asioStream.configure(sdm, sinkRate, f.channels, &g_ps.stop);
        const size_t asioPeriod = sdm ? asio.dsd_buffer_bytes() / 2 : asio.buffer_size();
        minDeviceFrames = std::max<size_t>(1, asioPeriod);
        deviceFrames = std::max(deviceFrames, minDeviceFrames);
        exact = sdm || exact;
    } else if (exclusive) {
        const int bits = useDop ? 24 : f.bits;
        if (!output.open(selected.device, sinkRate, f.channels, bits, bufferMs, nullptr, formatPolicy)) {
            finish_here("failed", "已选 WASAPI 独占端点不接受手机的 " + std::to_string(sinkRate) +
                " Hz / " + std::to_string(bits) + (useDop ? " 位 DoP 载波，或设备被占用" : " 位 PCM，或设备被占用"));
            return;
        }
        outputBits = output.float_container() ? 24 : output.valid_bits();
        containerBits = output.container_bits();
        if (outputBits < bits) {
            finish_here("failed", "已选设备不能保留手机 PCM 的有效位深");
            return;
        }
        deviceFrames = output.buffer_frames();
        minDeviceFrames = s->modern && !output.event_mode()
            ? std::clamp(output.period_frames(), size_t(1), std::max(deviceFrames, size_t(1))) : deviceFrames;
        outputMask = channel_mask_for(f.channels);
        exact = !output.float_container();
    }
    // 硬件缓冲可以合法地大于 500ms（实测 TASCAM Portacapture X8：独占请求 100ms，
    // 驱动实际给 800ms / 35280 帧）。旧判据把 >500ms 当成非法，导致手机投放必然失败。
    // 这里只拦 0 和明显异常的 >2s；起播等待由下面的 prebuffer 决定，不再照抄硬件缓冲。
    const size_t maxDeviceFrames = static_cast<size_t>(sinkRate) * 2u;
    if (!deviceFrames || deviceFrames > maxDeviceFrames) {
        play_log("RLNET_BUFFER backend=" + selected.backend + " device=\"" + selected.device +
                 "\" inRate=" + std::to_string(f.rate) + " sinkRate=" + std::to_string(sinkRate) +
                 " bits=" + std::to_string(f.bits) + " ch=" + std::to_string(f.channels) +
                 " frames=" + std::to_string(deviceFrames) + " recipe=\"" + output.init_recipe() +
                 "\" err=\"" + output.last_error() + "\"");
        finish_here("failed", "已选设备的缓冲周期超出接收范围（" + std::to_string(deviceFrames) +
                    " 帧 / " + std::to_string(sinkRate) + " Hz）");
        return;
    }
    {
        std::unique_lock lock(s->mx);
        // 起播预缓冲最多 500ms：硬件缓冲 800ms 时若照抄 deviceFrames，会要求手机先灌 800ms，
        // 既增加延迟，也逼近服务端 1s 的 pending 上限。
        const size_t prebufferFrames = std::min(deviceFrames, static_cast<size_t>(sinkRate) / 2u);
        const auto need = std::max((prebufferFrames + carrierFactor - 1) / carrierFactor,
                                   static_cast<size_t>(f.rate * 3u / 10u));
        while (!cancelled(*s) && Clock::now() - s->last < 6s &&
               (g_ps.pauseReq.load() || (!s->eof && s->pending < need))) {
            s->paused = g_ps.pauseReq.load();
            s->ready.wait_for(lock, 25ms);
        }
        s->paused = false;
        if (cancelled(*s) || !s->pending || Clock::now() - s->last >= 6s) {
            lock.unlock();
            finish_here(cancelled(*s) ? "stopped" : "failed", "连接已停止或未收到音频");
            return;
        }
    }

    const bool started = silent || (useAsio ? asioStream.start() : shared ? mixer.start() : output.start());
    if (!started) {
        finish_here("failed", "无法启动已选音频端点");
        return;
    }
    const std::string deviceName = silent ? "Null" : useAsio ? asio.name()
                                        : shared ? mixer.active_device_name() : output.active_device_name();
    const std::string backend = silent ? "null" : useAsio ? "asio" : shared ? "wasapi-shared" : "wasapi-exclusive";
    const std::string encapsulation = sdm ? (silent ? "null" : useAsio ? "native" : "dop") : "";
    {
        std::lock_guard lock(g_ps.mtx);
        g_ps.current = sdm ? "RLNet · SDM" : "RLNet · PCM";
        g_ps.error.clear();
        g_ps.info.clear();
        g_ps.actualOutBackend = backend;
        g_ps.actualOutDevice = deviceName;
        g_ps.timelineRate = f.rate;
        g_ps.outRate = silent ? f.rate : sdm && useAsio ? bitRate : sinkRate;
        g_ps.outBits = sdm ? sinkBits : f.bits;
        g_ps.actualInRate = sdm ? bitRate : f.rate;
        g_ps.activeCueStart = -1;
        g_ps.activeCueEnd = -1;
        g_ps.activeQueueIndex = std::string::npos;
        g_ps.outMode = sdm ? (useDop ? "dop" : "native") : "pcm";
        g_ps.outDsdRate = bitRate;
        g_ps.outDsdLevel = bitRate ? static_cast<int>(bitRate / (bitRate % 48000u == 0 ? 48000u : 44100u)) : 0;
        g_ps.outModFamily.clear();
        g_ps.outModOrder = 0;
        g_ps.outFallbackWhy.clear();
        g_ps.rlnetOutput = true;
        g_ps.rlnetChannels = outputChannels;
        g_ps.rlnetContainerBits = containerBits;
        g_ps.gpu = false;
        g_ps.gpuConvUsed.store(false);
        g_ps.pcmObserved.store(false);
        g_ps.quantizationBits.store(0);
        g_ps.crossfeedUsed.store(false);
        g_ps.rgMode = "off";
        g_ps.rgDb = 0.0;
        g_ps.rgClip = false;
        g_ps.rgSource.clear();
        g_ps.bpState = exact ? "direct" : "no";
        g_ps.bpWhy = exact ? "RLNet 手机输出直送所选端点" :
                    shared ? "Windows 系统混音" : silent ? "Null 无物理输出" : "端点使用浮点容器";
    }
    g_outShared.store(shared);
    {
        std::lock_guard lock(s->mx);
        s->output = shared ? deviceName + " · WASAPI 共享（系统混音）" : deviceName;
        if (expandStereo) s->output += " · 2→6（FL/FR，其他声道静音）";
        s->outputChannels = outputChannels;
        s->outputChannelMask = outputMask;
        s->outputRate = silent ? 0 : sdm && useAsio ? bitRate : sinkRate;
        s->outputBits = outputBits;
        s->outputContainerBits = containerBits;
        s->encapsulation = encapsulation;
        s->exact = exact;
    }

    std::vector<uint8_t> wire;
    std::vector<int32_t> samples, mapped;
    const auto stride = frame_bytes(f);
    const auto timeLimit = 3s;
    auto progress = Clock::now();
    auto nullDeadline = progress;
    uint64_t nullRemainder = 0, digest = s->digest;
    size_t carrierPosition = 0, carrierOffset = 0;
    bool paused = false;
    bool sharedAlreadyWrote = false;
    while (!cancelled(*s)) {
        const bool requestedPause = g_ps.pauseReq.load();
        if (requestedPause != paused) {
            bool ok = true;
            if (shared) ok = requestedPause ? mixer.pause() : mixer.resume();
            if (exclusive) ok = requestedPause ? output.pause() : output.resume();
            if (useAsio && asioStream.started()) {
                if (requestedPause) asio.stop();
                else ok = asio.start(asioError);
            }
            if (!ok) {
                finish_here("failed", "已选端点无法暂停或继续");
                return;
            }
            paused = requestedPause;
            sharedAlreadyWrote = false;
            g_ps.paused.store(paused);
            std::lock_guard lock(s->mx);
            s->paused = paused;
            nullDeadline = Clock::now();
            close_source_wait(*s, nullDeadline);
        }
        if (paused) {
            std::unique_lock lock(s->mx);
            if (Clock::now() - s->last >= 6s) {
                lock.unlock();
                finish_here("failed", "手机已断开");
                return;
            }
            s->ready.wait_for(lock, 20ms);
            progress = Clock::now();
            continue;
        }

        size_t contentFrames = 0;
        bool padTail = false;
        {
            std::unique_lock lock(s->mx);
            const size_t available = s->pending * carrierFactor - carrierOffset;
            if (s->eof && !available) break;
            if (available < minDeviceFrames && !s->eof) {
                const auto now = Clock::now();
                if (now - s->last >= 6s) {
                    lock.unlock();
                    finish_here("failed", "手机已断开");
                    return;
                }
                if (s->waitingSince == Clock::time_point{}) {
                    s->waitingSince = now;
                    ++s->sourceWaitEvents;
                }
                s->ready.wait_for(lock, 20ms);
                continue;
            }
            const auto now = Clock::now();
            if (close_source_wait(*s, now)) {
                nullDeadline = now;
                progress = now;
            }
            contentFrames = std::min(deviceFrames, available);
            padTail = exclusive && s->eof && contentFrames < minDeviceFrames;
            const auto networkFrames = (contentFrames + carrierOffset + carrierFactor - 1) / carrierFactor;
            if (!pull(*s, wire, networkFrames)) {
                lock.unlock();
                finish_here("failed", "接收缓冲不连续");
                return;
            }
        }

        const auto writeFrames = padTail ? minDeviceFrames : contentFrames;
        if (!silent) {
            if (sdm) sdm_to_dop(wire.data(), f.channels, carrierOffset, contentFrames, carrierPosition, writeFrames, samples);
            else {
                samples.resize(writeFrames * f.channels);
                rta::net::unpack_samples(samples.data(), wire.data(), contentFrames * f.channels, f.bits);
                if (padTail) std::fill(samples.begin() + contentFrames * f.channels, samples.end(), 0);
            }
        }
        size_t written = 0;
        if (silent) {
            // Accumulate device time instead of rounding each block to a scheduler tick.
            const auto nanos = contentFrames * 1000000000ull + nullRemainder;
            nullDeadline += std::chrono::nanoseconds(nanos / f.rate);
            nullRemainder = nanos % f.rate;
            std::this_thread::sleep_until(nullDeadline);
            written = contentFrames;
        } else if (shared) {
            const auto* source = samples.data();
            if (expandStereo) {
                stereo_to_surround_pcm(source, contentFrames, mapped);
                source = mapped.data();
            }
            written = mixer.write_available(source, contentFrames);
            if (!written) mixer.wait_event(5);
            else {
                if (sharedAlreadyWrote && mixer.last_pad() == 0) {
                    std::lock_guard lock(s->mx);
                    ++s->sharedEmptyPaddingEvents;
                }
                sharedAlreadyWrote = true;
            }
        } else if (useAsio) {
            written = asioStream.write(samples.data(), contentFrames);
            if (asioStream.failed()) {
                finish_here("failed", "ASIO 未确认接收手机音频：" + asioStream.last_error());
                return;
            }
        } else if (output.event_mode() || !s->modern) {
            written = output.write_one_period(samples.data(), writeFrames);
            if (!written) output.wait_event(output.event_mode() ? 20 : 5);
        } else {
            written = output.write_available(samples.data(), writeFrames);
            if (!written) std::this_thread::sleep_for(2ms);
        }
        if (!written) {
            if (Clock::now() - progress < timeLimit) continue;
            finish_here("failed", "已选设备没有接收音频数据");
            return;
        }
        progress = Clock::now();
        carrierPosition += written;
        const auto consumed = std::min(written, contentFrames) + carrierOffset;
        const auto frames = consumed / carrierFactor;
        carrierOffset = consumed % carrierFactor;
        const auto used = frames * stride;
        for (size_t i = 0; i < used; ++i) digest = (digest ^ wire[i]) * 1099511628211ull;
        wire.erase(wire.begin(), wire.begin() + used);
        {
            std::lock_guard lock(s->mx);
            s->digest = digest;
            if (s->stage == "starting" && (!useAsio || asioStream.started())) {
                s->stage = "streaming";
                g_ps.playing.store(true);
            }
            s->rendered += frames;
            s->pending -= frames;
            g_ps.played.store(static_cast<size_t>(s->rendered));
        }
    }
    if (!silent && !cancelled(*s)) {
        if (useAsio) {
            if (!asioStream.drain() && !cancelled(*s)) {
                finish_here("failed", "ASIO 端点未确认尾段已消费：" + asioStream.last_error());
                return;
            }
        } else {
            const auto drainFrames = shared ? mixer.buffer_frames() : deviceFrames;
            const auto until = Clock::now() + std::chrono::microseconds(drainFrames * 1000000ull / sinkRate);
            if (shared) {
                while (!cancelled(*s)) {
                    UINT32 queued = 0;
                    if (!mixer.current_padding(queued) || (queued && Clock::now() >= until + 500ms)) {
                        finish_here("failed", "共享端点未确认尾段已消费");
                        return;
                    }
                    if (!queued) break;
                    std::this_thread::sleep_for(5ms);
                }
            } else {
                while (!cancelled(*s) && Clock::now() < until) std::this_thread::sleep_for(5ms);
            }
        }
    }
    finish_here(cancelled(*s) ? "stopped" : "finished");
}

inline Reply dispatch(const std::string& operation, const std::string& method,
                      const std::string& owner, const std::string& bytes, Clock::time_point expiry,
                      bool modern = false, const std::string& requestedRate = {}) {
    if (operation == "capabilities" && modern) {
        if (method != "GET") return error(405, "请求方法无效");
        uint32_t rate = 0;
        if (!requestedRate.empty()) {
            const auto* end = requestedRate.data() + requestedRate.size();
            const auto parsed = std::from_chars(requestedRate.data(), end, rate);
            if (parsed.ec != std::errc() || parsed.ptr != end || rate < 8000 || rate > max_pcm_rate)
                return error(400, "请求的 PCM 采样率无效");
        }
        auto selected = selected_output();
        if (selected.backend == "asio") {
            std::lock_guard access(stream_access);
            if (active) {
                std::lock_guard lock(active->mx);
                if (!active->done) selected.reason = "电脑正忙，停止当前播放后可重新查询 ASIO";
            }
            return {200, capabilities(selected, rate)};
        }
        return {200, capabilities(selected, rate)};
    }
    const bool pauseControl = modern && (operation == "pause" || operation == "resume");
    if (operation == "status" && method != "GET") return error(405, "请求方法无效");
    if ((operation == "start" || operation == "frames" || operation == "stop" || pauseControl) && method != "POST")
        return error(405, "请求方法无效");
    std::lock_guard access(stream_access);
    if (operation == "start") {
        RtaHeader f{};
        if (!start_header(bytes, f, modern)) return error(400, "RLNet 音频格式不受支持");
        if (active) {
            std::lock_guard lock(active->mx);
            if (!active->done) return error(409, "已有手机音频正在传输");
        }
        std::unique_lock playback(g_ps.sessionMx, std::try_to_lock);
        if (!playback) {
            if (!g_phoneMode.load()) return error(409, "电脑正忙，请先停止当前播放或测量");
            playback.lock();
        }
        if (g_ps.playing.load() || g_ps.paused.load() || g_cdActive.load() ||
            g_roomcorr.running.load() || g_upnpPlayer.load()) {
            // 手机模式下手机投放优先：只抢占本地文件播放；CD/UPnP/测量仍拒绝。
            if (!g_phoneMode.load() || g_cdActive.load() || g_roomcorr.running.load() || g_upnpPlayer.load())
                return error(409, "电脑正忙，请先停止当前播放或测量");
            g_ps.session_stop_join_locked();
            g_ps.playing.store(false);
            g_ps.paused.store(false);
        }
        auto selected = selected_output();
        if (!selected.supported()) return error(409, selected.reason);
        if (modern) {
            const auto why = format_rejection(selected, f);
            if (!why.empty()) return error(409, why);
        }
        auto next = std::make_shared<Stream>();
        next->owner = owner;
        next->expiry = expiry;
        next->format = f;
        next->modern = modern;
        g_ps.session_stop_join_locked();
        g_ps.volDb.store(0.0);
        g_ps.startDb.store(0.0);
        g_ps.volumeDbObserved.store(0.0);
        {
            std::lock_guard state(g_ps.mtx);
            g_ps.rawVolumeLocked = true;
        }
        g_ps.pauseReq.store(false);
        g_ps.played.store(0);
        g_ps.total.store(0);
        const int buffer = std::clamp(std::atoi(conf_get("buffer", "100").c_str()), 20, 500);
        g_mobileCastActive.store(true);
        try {
            g_ps.th = std::thread([next, selected = std::move(selected), buffer] {
                try { render(next, selected, buffer); }
                catch (...) { finish(*next, "failed", "无法继续接收手机音频"); }
            });
        } catch (...) {
            g_mobileCastActive.store(false);
            std::lock_guard state(g_ps.mtx);
            g_ps.rawVolumeLocked = false;
            return error(500, "无法启动手机音频线程");
        }
        active = next;
        std::lock_guard lock(next->mx);
        return describe(*next);
    }
    if (operation != "frames" && operation != "stop" && operation != "status" && !pauseControl)
        return error(404, "RLNet 端点不存在");
    if (!active || active->owner != owner) return error(404, "没有当前配对会话的音频流");
    std::lock_guard lock(active->mx);
    auto& s = *active;
    if (operation == "status") {
        if (g_ps.pauseReq.load() && !s.done) s.last = Clock::now();
        return describe(s);
    }
    if (operation == "stop" || pauseControl) {
        uint32_t stream = 0;
        if (bytes.size() != sizeof(stream)) return error(400, "音频流标识无效");
        std::memcpy(&stream, bytes.data(), sizeof(stream));
        if (stream != s.format.streamId) return error(409, "音频流已更换");
        if (pauseControl) {
            if (s.done || s.cancelled.load()) return error(409, "音频流已关闭");
            g_ps.pauseReq.store(operation == "pause");
            s.last = Clock::now();
        } else s.cancelled.store(true);
        s.ready.notify_all();
        return describe(s);
    }
    if (s.done || s.cancelled.load() || s.eof) return error(409, s.detail.empty() ? "音频流已关闭" : s.detail);
    Batch batch;
    if (!decode_batch(bytes, s.format, s.sequence, s.received, batch))
        return error(400, "音频帧不连续或格式不一致");
    s.last = Clock::now();
    if (s.pending + batch.frames > s.format.rate) return error(429, "接收缓冲已满");
    if (!batch.payload.empty()) s.queue.push_back(std::move(batch.payload));
    s.pending += batch.frames;
    s.largestAcceptedBatchBytes = std::max(s.largestAcceptedBatchBytes, bytes.size());
    s.received += batch.frames;
    s.sequence = batch.next;
    s.eof = batch.eof;
    if (s.eof) g_ps.total.store(static_cast<size_t>(s.received));
    s.ready.notify_all();
    return describe(s);
}

inline void revoke(const std::string& owner) {
    std::lock_guard guard(stream_access);
    if (active && active->owner == owner) {
        active->cancelled.store(true);
        active->ready.notify_all();
    }
}

inline void shutdown() {
    std::shared_ptr<Stream> current;
    {
        std::lock_guard guard(stream_access);
        current = std::exchange(active, {});
    }
    if (!current) return;
    current->cancelled.store(true);
    current->ready.notify_all();
    std::unique_lock lock(current->mx);
    current->ready.wait_for(lock, 1s, [&] { return current->done; });
}
}
