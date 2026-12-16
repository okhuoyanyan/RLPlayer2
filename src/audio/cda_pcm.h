// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "cda_mci.h"
#include "wasapi_shared.h"
#include "wasapi_out.h"
#include "asio_out.h"
#include "dsp/resampler.h"
#include <array>
#include <cmath>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <winioctl.h>
#include <ntddcdrm.h>

namespace rta::audio {

struct CdaPcmSeekPosition {
    long long frame = 0;
    long long lba = 0;
    size_t skipFrames = 0;
};

inline bool cda_pcm_seek_position(const CdaState& disc, double seconds, CdaPcmSeekPosition& position) {
    if (!std::isfinite(seconds) || disc.firstSector < 0 || disc.lastSector <= disc.firstSector) return false;
    const auto length = disc.lengthFrames();
    seconds = std::max(0.0, std::min(seconds, static_cast<double>(length) / 44100.0));
    position.frame = std::max(0LL, std::min(length, std::llround(seconds * 44100.0)));
    position.lba = disc.firstSector + position.frame / 588;
    position.skipFrames = static_cast<size_t>(position.frame % 588);
    return true;
}

inline long long cda_pcm_presented_frames(size_t written, size_t writtenOrigin, UINT32 padding,
                                          unsigned rate, long long segmentLength) {
    const auto total = written >= writtenOrigin ? written - writtenOrigin : size_t{0};
    const auto consumed = total > padding ? total - padding : size_t{0};
    return std::min(segmentLength, static_cast<long long>(consumed) * 44100 / rate);
}

inline bool cda_endpoint_matches(const std::string& a, const std::string& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char left, unsigned char right) {
        return std::tolower(left) == std::tolower(right);
    });
}

inline std::string cda_resolve_wasapi_endpoint(std::string& endpoint, bool fixture) {
    if (fixture) {
        if (endpoint.empty()) endpoint = "fixture-default";
        for (const char* candidate : {"fixture-default", "fixture-selected", "fixture-no-stream", "fixture-stalled"}) {
            if (cda_endpoint_matches(endpoint, candidate)) { endpoint = candidate; return {}; }
        }
        return "指定的 Windows CD 输出设备不可用：" + endpoint;
    }
    const auto devices = WasapiOutput::enumerate();
    const auto match = std::find_if(devices.begin(), devices.end(), [&](const auto& entry) {
        return endpoint.empty() ? entry.isDefault : cda_endpoint_matches(entry.id, endpoint);
    });
    if (match == devices.end() || !(match->state & DEVICE_STATE_ACTIVE) || match->id.empty())
        return endpoint.empty() ? "Windows 没有可用的默认音频输出设备。"
                                : "指定的 Windows CD 输出设备不可用："
                                      + (match != devices.end() && !match->name.empty() ? match->name + " " : "")
                                      + endpoint;
    endpoint = match->id;
    return {};
}

inline std::string cda_resolve_asio_endpoint(std::string& endpoint, bool fixture) {
    if (endpoint.empty()) return "请先为 CD 播放选择具体的 ASIO 输出设备。";
    if (fixture) {
        if (cda_endpoint_matches(endpoint, "fixture-asio")) { endpoint = "fixture-asio"; return {}; }
        return "指定的 ASIO CD 输出设备不可用：" + endpoint;
    }
    const auto drivers = asio_enum_drivers();
    const auto match = std::find_if(drivers.begin(), drivers.end(), [&](const auto& entry) {
        return cda_endpoint_matches(entry.clsid, endpoint) || entry.name == endpoint;
    });
    if (match == drivers.end() || match->clsid.empty())
        return "指定的 ASIO CD 输出设备不可用：" + endpoint;
    endpoint = match->clsid;
    return {};
}

// The renderer owns this object on its worker thread. A seek resets the same
// stream and only counts frames consumed since that reset.
class CdaPcmOutput {
    using Clock = std::chrono::steady_clock;

public:
    CdaPcmOutput(std::string backend, std::string endpoint, bool fixture)
        : backend_(std::move(backend)), endpoint_(std::move(endpoint)), fixture_(fixture) {}

    ~CdaPcmOutput() {
        asio_.reset();
        if (asioCom_) CoUninitialize();
    }

    std::string open() {
        if (fixture_) {
            if (endpoint_ == "fixture-no-stream") return "测试端点拒绝 CD 音频流";
            return {};
        }
        if (backend_ == "asio") {
            const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            asioCom_ = SUCCEEDED(com);
            if (!asioCom_ && com != RPC_E_CHANGED_MODE) return "无法初始化 ASIO COM";
            asio_ = std::make_unique<AsioDriver>();
            std::string reason;
            if (!asio_->open(endpoint_, 44100, 2, 24, reason, nullptr, false, 32, true)) return reason;
            return {};
        }
        if (backend_ == "wasapi-shared") {
            shared_ = std::make_unique<WasapiSharedOutput>();
            if (!shared_->open(endpoint_, 44100, 2, 16, 240)) return shared_->last_error();
            if (!cda_endpoint_matches(shared_->active_device_id(), endpoint_)) return "无法确认 Windows 打开的输出端点";
            return {};
        }
        exclusive_ = std::make_unique<WasapiOutput>();
        if (!exclusive_->open(endpoint_, 44100, 2, 16, 200)
            && !exclusive_->open(endpoint_, 44100, 2, 24, 200)) {
            return "设备未接受 44.1 kHz 双声道 PCM 独占流：" + exclusive_->last_error();
        }
        return {};
    }

    void describe(CdaState& state) const {
        state.renderBackend = backend_ == "wasapi" ? "wasapi-exclusive" : backend_;
        state.renderEndpoint = endpoint_;
        state.renderRate = shared_ ? shared_->mix_rate() : 44100;
        state.renderChannels = shared_ ? shared_->mix_channels() : 2;
        state.renderBits = shared_ ? shared_->mix_valid_bits() : exclusive_ ? exclusive_->valid_bits() : 16;
        state.renderContainerBits = shared_ ? shared_->mix_bytes() * 8 : exclusive_ ? exclusive_->container_bits() : 16;
        state.renderFormat = shared_ ? shared_->mix_format_name() : exclusive_ ? exclusive_->fmt_note() : "PCM16";
        state.renderEndpointName = shared_ ? shared_->active_device_name()
            : exclusive_ ? exclusive_->active_device_name() : "Offline " + endpoint_;
        if (asio_) {
            const auto left = asio_->channel_type(0), right = asio_->channel_type(1);
            state.renderRate = asio_->cd_sample_rate();
            state.renderBits = std::min(asio_cd_pcm_bits(left), asio_cd_pcm_bits(right));
            state.renderContainerBits = left == right ? state.renderBits : 0;
            state.renderFormat = asio_sample_type_name(left);
            if (left != right) state.renderFormat += std::string(" / ") + asio_sample_type_name(right);
            state.renderEndpointName = asio_->name();
        }
        if (state.renderEndpointName.empty()) state.renderEndpointName = endpoint_;
    }

    size_t packet() const {
        return exclusive_ && exclusive_->init_recipe().find(",event") != std::string::npos
            ? exclusive_->buffer_frames() : 1;
    }
    void setFixtureOrigin(long long absoluteFrame) {
        if (fixture_) fixtureFrame_ = absoluteFrame;
    }
    void setVolume(double db) {
        if (shared_) shared_->set_live_gain_db(db);
        if (exclusive_) exclusive_->set_live_gain_db(db);
        if (asio_) asio_->set_live_gain_db(db);
    }
    bool restartAfterPause() const { return backend_ == "asio"; }
    const std::string& error() const { return error_; }

    bool start() {
        if (shared_) return shared_->start();
        if (exclusive_) return exclusive_->start();
        return resume();
    }
    bool pause() {
        if (shared_) return shared_->pause();
        if (exclusive_) return exclusive_->pause();
        if (asio_) return asio_->stop_cd_pcm(error_);
        advanceFixture();
        fixtureRunning_ = false;
        return true;
    }
    bool resume() {
        if (shared_) return shared_->resume();
        if (exclusive_) return exclusive_->resume();
        if (asio_) { asioArmed_ = true; return true; }
        fixtureTick_ = Clock::now();
        fixtureRunning_ = true;
        return true;
    }
    bool reset() {
        if (shared_) return shared_->reset();
        if (exclusive_) return exclusive_->reset();
        if (asio_) {
            asioArmed_ = asioStarted_ = false;
            return asio_->reset_cd_pcm(error_);
        }
        fixtureQueue_ = 0;
        fixtureCarry_ = 0.0;
        return true;
    }
    size_t written() const {
        if (shared_) return shared_->frames_written();
        if (exclusive_) return exclusive_->frames_written();
        if (asio_) return asioWritten_;
        return fixtureWritten_;
    }
    bool padding(UINT32& pad) {
        if (shared_) return shared_->current_padding(pad);
        if (exclusive_) return exclusive_->current_padding(pad);
        if (asio_) { pad = static_cast<UINT32>(asio_->cd_pending_frames()); return error_.empty(); }
        advanceFixture();
        pad = static_cast<UINT32>(fixtureQueue_);
        return true;
    }
    size_t write(const float* data, size_t frames) {
        if (shared_) return shared_->write_available_f32(data, frames);
        if (exclusive_) {
            const auto count = std::min(frames, exclusive_->buffer_frames());
            pack(data, count, exclusive_->bits());
            return packet() > 1 ? exclusive_->write_one_period(packed_.data(), count)
                                : exclusive_->write_available(packed_.data(), count);
        }
        if (asio_) {
            const size_t period = asio_->buffer_size();
            const auto pending = asio_->cd_pending_frames();
            const auto count = std::min(frames, 4 * period - std::min(4 * period, pending));
            pack(data, count, 24);
            const auto accepted = count ? asio_->push(packed_.data(), count) : 0;
            asioWritten_ += accepted;
            startAsioIfReady(false);
            return accepted;
        }
        advanceFixture();
        const auto accepted = std::min(frames, 4410 - fixtureQueue_);
        for (size_t n = 0; n < accepted * 2; ++n) {
            const auto expected = (fixtureFrame_ * 2 + static_cast<long long>(n) + 32768) % 65536 - 32768;
            if (data[n] != static_cast<float>(expected) / 32768.0f)
                throw std::runtime_error("CD PCM fixture received audio from the wrong sector or frame");
        }
        fixtureFrame_ += accepted;
        fixtureQueue_ += accepted;
        fixtureWritten_ += accepted;
        return accepted;
    }

    bool finishInput() {
        if (!asio_) return true;
        asio_->finish_input();
        return startAsioIfReady(true);
    }

    std::string retire() {
        if (!asio_) return {};
        std::string reason;
        return asio_->close_cd_pcm(reason) ? std::string{} : reason;
    }

private:
    void pack(const float* data, size_t frames, unsigned bits) {
        const auto peak = 1LL << (bits - 1);
        packed_.resize(frames * 2);
        for (size_t i = 0; i < packed_.size(); ++i)
            packed_[i] = static_cast<int32_t>(std::clamp(std::llround(data[i] * peak), -peak, peak - 1));
    }

    bool startAsioIfReady(bool final) {
        if (!error_.empty()) return false;
        if (!asioArmed_ || asioStarted_) return true;
        const auto pending = asio_->cd_pending_frames();
        if (pending == 0 || (!final && pending < 2 * static_cast<size_t>(asio_->buffer_size()))) return true;
        asioStarted_ = asio_->start(error_);
        return asioStarted_;
    }

    void advanceFixture() {
        if (!fixtureRunning_ || endpoint_ == "fixture-stalled") return;
        const auto now = Clock::now();
        const double available = std::chrono::duration<double>(now - fixtureTick_).count() * 44100 + fixtureCarry_;
        const auto consumed = static_cast<size_t>(available);
        fixtureQueue_ -= std::min(fixtureQueue_, consumed);
        fixtureCarry_ = available - consumed;
        fixtureTick_ = now;
    }

    std::string backend_, endpoint_;
    bool fixture_;
    std::unique_ptr<WasapiSharedOutput> shared_;
    std::unique_ptr<WasapiOutput> exclusive_;
    std::unique_ptr<AsioDriver> asio_;
    bool asioCom_ = false, asioArmed_ = false, asioStarted_ = false;
    size_t asioWritten_ = 0;
    std::string error_;
    std::vector<int32_t> packed_;
    size_t fixtureWritten_ = 0, fixtureQueue_ = 0;
    long long fixtureFrame_ = 0;
    Clock::time_point fixtureTick_{};
    bool fixtureRunning_ = false;
    double fixtureCarry_ = 0.0;
};

class CdaPcmPlayer {
    using Clock = std::chrono::steady_clock;
    static constexpr unsigned sectorsPerRead = 16;
    static constexpr unsigned framesPerSector = 588;
    static constexpr unsigned sectorBytes = framesPerSector * 4;

public:
    struct Continuation {
        std::function<bool(int)> choose;
        std::function<void()> publish;
    };

    std::string prepare(const CdaState& disc, const std::string& backend, const std::string& device,
                        double volumeDb, bool fixture, Continuation continuation = {}) {
        using namespace std::chrono_literals;
        if (!close()) return "光驱还在结束上次读取";
        if (!disc.opened || disc.firstSector < 0 || disc.lastSector <= disc.firstSector
            || disc.drive < 'A' || disc.drive > 'Z') return "光驱没有返回可读取的音轨范围";
        std::unique_lock lock(mx_);
        state_ = disc;
        state_.opened = state_.playing = state_.paused = false;
        state_.posMs = 0;
        state_.startDb = state_.volumeDb = state_.volumeDbObserved = volumeDb;
        state_.rawMode = "preparing";
        ready_ = done_ = start_ = wantPause_ = releaseBlocked_ = false;
        releaseRequested_ = releaseAttempted_ = 0;
        seekRequested_ = seekCompleted_ = 0;
        seekFrame_ = 0;
        seekSucceeded_ = false;
        stop_.store(false);
        worker_ = std::thread([this, disc, backend, device, fixture, continuation = std::move(continuation)] {
            run(disc, backend, device, fixture, continuation);
        });
        if (!cv_.wait_for(lock, 4500ms, [&] { return ready_ || done_; })) {
            stop_.store(true);
            cv_.notify_all();
            return "读取 CD 音轨起点超时";
        }
        return ready_ ? std::string{} : state_.error;
    }

    std::string playPrepared() {
        using namespace std::chrono_literals;
        std::unique_lock lock(mx_);
        if (!ready_ || done_ || stop_.load()) return "CD 音轨没有准备好";
        start_ = true;
        cv_.notify_all();
        if (cv_.wait_for(lock, 3800ms, [&] { return state_.renderedFrames > 0 || done_ || releaseBlocked_; }) && !done_ && !releaseBlocked_)
            return {};
        stop_.store(true);
        cv_.notify_all();
        return state_.error.empty() ? "Windows 未确认 CD 音频开始输出" : state_.error;
    }

    bool setPaused(bool paused) {
        using namespace std::chrono_literals;
        std::unique_lock lock(mx_);
        if (!start_ || done_ || releaseBlocked_ || stop_.load()) return false;
        if (state_.paused == paused) return true;
        wantPause_ = paused;
        const auto origin = state_.renderedFrames;
        const auto track = state_.track;
        cv_.notify_all();
        const bool completed = cv_.wait_for(lock, 3800ms, [&] {
            return done_ || releaseBlocked_ || (state_.paused == paused &&
                (paused || state_.track != track || state_.renderedFrames > origin));
        });
        if (!completed) {
            stop_.store(true);
            cv_.notify_all();
        }
        return completed && !releaseBlocked_ &&
            (!done_ || (!paused && state_.error.empty() && origin == state_.lengthFrames()));
    }

    bool seekFraction(double fraction, int expectedTrack = 0) {
        using namespace std::chrono_literals;
        std::unique_lock lock(mx_);
        CdaPcmSeekPosition position;
        if (!start_ || done_ || releaseBlocked_ || stop_.load()
            || (expectedTrack && state_.track != expectedTrack)
            || !cda_pcm_seek_position(state_, fraction * state_.durationSeconds(), position)) return false;
        const auto request = ++seekRequested_;
        seekFrame_ = position.lba * framesPerSector + position.skipFrames;
        cv_.notify_all();
        const bool completed = cv_.wait_for(lock, 3800ms, [&] {
            return seekCompleted_ >= request || done_ || releaseBlocked_ || stop_.load();
        });
        if (!completed) {
            state_.error = "等待 CD 定位后播放超时。";
            stop_.store(true);
            cv_.notify_all();
            return false;
        }
        return seekCompleted_ >= request && seekSucceeded_;
    }

    bool setVolume(double db, int expectedTrack = 0) {
        std::lock_guard lock(mx_);
        if (!ready_ || !start_ || done_ || releaseBlocked_ || stop_.load()
            || (expectedTrack && state_.track != expectedTrack)) return false;
        state_.volumeDb = db;
        cv_.notify_all();
        return true;
    }

    bool close() {
        using namespace std::chrono_literals;
        std::unique_lock lock(mx_);
        if (!worker_.joinable()) return true;
        stop_.store(true);
        const auto request = ++releaseRequested_;
        cv_.notify_all();
        if (!cv_.wait_for(lock, 2s, [&] { return done_ || (releaseBlocked_ && releaseAttempted_ >= request); })
            || !done_) return false;
        lock.unlock();
        worker_.join();
        return true;
    }

    CdaState state() {
        std::lock_guard lock(mx_);
        return state_;
    }

private:
    struct Handle {
        HANDLE value;
        ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
        Handle(const Handle&) = delete;
        Handle& operator=(const Handle&) = delete;
        explicit Handle(HANDLE handle) : value(handle) {}
    };

    using Sectors = std::array<unsigned char, sectorsPerRead * sectorBytes>;

    DWORD control(HANDLE drive, DWORD code, void* request, DWORD requestBytes, void* buffer,
                  DWORD bufferBytes, std::chrono::milliseconds timeout) {
        Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!event.value) return false;
        OVERLAPPED operation{};
        operation.hEvent = event.value;
        DWORD actual = 0;
        if (DeviceIoControl(drive, code, request, requestBytes, buffer, bufferBytes, &actual, &operation))
            return actual;
        if (GetLastError() != ERROR_IO_PENDING) return 0;
        const auto deadline = Clock::now() + timeout;
        while (!stop_.load() && Clock::now() < deadline) {
            const DWORD waited = WaitForSingleObject(event.value, 30);
            if (waited == WAIT_OBJECT_0)
                return GetOverlappedResult(drive, &operation, &actual, FALSE) ? actual : 0;
            if (waited != WAIT_TIMEOUT) break;
        }
        CancelIoEx(drive, &operation);
        // The I/O request owns this stack buffer until Windows acknowledges cancellation.
        GetOverlappedResult(drive, &operation, &actual, TRUE);
        return 0;
    }

    bool read(HANDLE drive, long long lba, unsigned count, Sectors& bytes) {
        RAW_READ_INFO command{};
        command.DiskOffset.QuadPart = lba * 2048;
        command.SectorCount = count;
        command.TrackMode = CDDA;
        const DWORD required = count * sectorBytes;
        return control(drive, IOCTL_CDROM_RAW_READ, &command, sizeof(command), bytes.data(), required,
                       std::chrono::seconds(3)) == required;
    }

    static std::optional<CdaState> next_audio_track(const CdaState& active, const CDROM_TOC& toc, bool fixture) {
        if (active.track >= active.tracks) return std::nullopt;
        CdaState next = active;
        ++next.track;
        next.title = cda_track_name(next.track);
        next.firstSector = active.lastSector;
        if (fixture) {
            next.lastSector = next.firstSector + (active.lastSector - active.firstSector);
        } else {
            const auto at = next.track - toc.FirstTrack;
            if (at <= 0 || next.track > toc.LastTrack || at + 1 >= MAXIMUM_NUMBER_TRACKS
                || toc.TrackData[at].TrackNumber != next.track || (toc.TrackData[at].Control & 4)
                || toc.TrackData[at - 1].TrackNumber != active.track) return std::nullopt;
            const auto lba = [](const TRACK_DATA& entry) {
                return (static_cast<long long>(entry.Address[1]) * 60 + entry.Address[2]) * 75
                    + entry.Address[3] - 150;
            };
            if (lba(toc.TrackData[at - 1]) != active.firstSector || lba(toc.TrackData[at]) != active.lastSector
                || toc.TrackData[at + 1].TrackNumber != (next.track == toc.LastTrack ? 0xAA : next.track + 1))
                return std::nullopt;
            next.lastSector = lba(toc.TrackData[at + 1]);
        }
        if (next.lastSector <= next.firstSector) return std::nullopt;
        next.lenMs = next.lengthFrames() * 1000 / 44100;
        return next;
    }

    static void decode(const Sectors& in, std::array<int32_t, sectorsPerRead * framesPerSector * 2>& out,
                       size_t frames) {
        for (size_t n = 0; n < frames * 2; ++n) {
            const unsigned v = in[2*n] | (static_cast<unsigned>(in[2*n+1]) << 8);
            out[n] = v < 32768 ? static_cast<int32_t>(v) : static_cast<int32_t>(v) - 65536;
        }
    }

    void run(const CdaState& disc, const std::string& backend, const std::string& device, bool fixture,
             const Continuation& continuation) {
        CdaPcmOutput output(backend, device, fixture);
        std::string error;
        try { error = pump(disc, device, fixture, output, continuation); }
        catch (const std::exception& ex) { error = ex.what(); }
        for (;;) {
            unsigned long long request;
            { std::lock_guard lock(mx_); request = releaseRequested_; }
            auto failure = output.retire();
            if (failure.empty()) break;
            std::unique_lock lock(mx_);
            state_.playing = state_.paused = false;
            state_.rawMode = "error";
            state_.error = std::move(failure);
            releaseBlocked_ = true;
            releaseAttempted_ = request;
            cv_.notify_all();
            cv_.wait(lock, [&] { return releaseRequested_ > request; });
        }
        std::lock_guard lock(mx_);
        releaseBlocked_ = false;
        state_.opened = ready_ && !stop_.load();
        state_.playing = state_.paused = false;
        state_.rawMode = error.empty() || stop_.load() ? "stopped" : "error";
        if (!stop_.load()) state_.error = std::move(error);
        done_ = true;
        cv_.notify_all();
    }

    std::string pump(const CdaState& disc, const std::string& device, bool fixture, CdaPcmOutput& output,
                     const Continuation& continuation) {
        using namespace std::chrono_literals;
        wchar_t drivePath[] = L"\\\\.\\X:";
        drivePath[4] = static_cast<wchar_t>(disc.drive);
        Handle drive(fixture ? INVALID_HANDLE_VALUE
            : CreateFileW(drivePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                          OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr));
        if (!fixture && drive.value == INVALID_HANDLE_VALUE)
            return "Windows 无法打开光驱进行 CDDA 音频读取（错误 " + std::to_string(GetLastError()) + "）。";
        Sectors raw{};
        std::array<int32_t, sectorsPerRead * framesPerSector * 2> pcm{};
        auto lba = disc.firstSector;
        size_t frames = 0, used = 0, discard = 0;
        CdaState active = disc;
        std::optional<CdaState> next;
        auto streamEnd = disc.lastSector;
        bool checkedContinuation = false;
        CDROM_TOC toc{};
        if (!fixture && continuation.choose) {
            const auto bytes = control(drive.value, IOCTL_CDROM_READ_TOC, nullptr, 0, &toc, sizeof(toc), 500ms);
            if (toc.LastTrack == 0 || bytes < offsetof(CDROM_TOC, TrackData) +
                    (toc.LastTrack - toc.FirstTrack + 2) * sizeof(TRACK_DATA)) toc = {};
        }
        const auto refill = [&] {
            const auto sectors = static_cast<unsigned>(std::min<long long>(sectorsPerRead, streamEnd - lba));
            if (!sectors) return false;
            if (fixture) {
                for (size_t sample = 0; sample < sectors * framesPerSector * 2; ++sample) {
                    const auto value = static_cast<unsigned>(lba * framesPerSector * 2 + sample) & 0xffff;
                    raw[2 * sample] = static_cast<unsigned char>(value);
                    raw[2 * sample + 1] = static_cast<unsigned char>(value >> 8);
                }
            } else if (!read(drive.value, lba, sectors, raw)) return false;
            lba += sectors;
            frames = sectors * framesPerSector;
            decode(raw, pcm, frames);
            if (discard) {
                frames -= discard;
                std::memmove(pcm.data(), pcm.data() + discard * 2, frames * 2 * sizeof(pcm[0]));
                discard = 0;
            }
            return true;
        };
        if (!refill()) return "Windows 未能读取 CD 音轨的音频扇区";
        {
            std::unique_lock lock(mx_);
            ready_ = true;
            state_.opened = true;
            cv_.notify_all();
            cv_.wait(lock, [&] { return start_ || stop_.load(); });
        }
        if (stop_.load()) return {};
        const auto reason = output.open();
        if (!reason.empty()) return "指定输出设备无法播放 CD（" + device + "）：" + reason;
        output.setFixtureOrigin(disc.firstSector * framesPerSector);
        CdaState outputFormat;
        output.describe(outputFormat);
        const auto rate = outputFormat.renderRate;
        const auto channels = outputFormat.renderChannels;
        if (!rate || channels < 1 || channels > 32) return "Windows 返回了无效 CD 输出格式";
        const auto startFrame = disc.firstSector * framesPerSector;
        const auto sourceLength = [&] { return (streamEnd - disc.firstSector) * framesPerSector; };
        auto target = (sourceLength() * rate + 44099) / 44100;
        dsp::ResamplerConfig config;
        config.inRate = 44100;
        config.outRate = rate;
        config.channels = 2;
        config.minTapsPerInput = 96;
        config.totalTaps = 96 * (rate / std::gcd(rate, 44100u));
        config.attenDb = 110;
        config.transition = .08;
        config.designPhaseMix = 0;
        dsp::PolyphaseResampler converter(config);
        auto skip = std::llround(converter.latencyInputSamples() * rate / 44100.0);
        long long generated = 0;
        std::array<std::vector<double>, 2> input, converted;
        std::vector<float> outputFrames;
        auto convert = [&](bool tail) {
            for (int ch = 0; ch < 2; ++ch) {
                input[ch].resize(frames);
                for (size_t i = 0; i < frames; ++i)
                    input[ch][i] = tail ? 0.0 : pcm[i * 2 + ch] / 32768.0;
                converted[ch].resize(converter.maxOutFrames(frames));
            }
            const double* source[] = {input[0].data(), input[1].data()};
            double* dest[] = {converted[0].data(), converted[1].data()};
            const auto count = static_cast<long long>(converter.process(source, frames, dest));
            const auto trim = std::min(skip, count);
            skip -= trim;
            const auto take = std::min(count - trim, target - generated);
            generated += take;
            outputFrames.erase(outputFrames.begin(), outputFrames.begin() + used * channels);
            const auto offset = outputFrames.size();
            outputFrames.resize(offset + static_cast<size_t>(take) * channels, 0.0f);
            for (long long i = 0; i < take; ++i) {
                const auto left = dest[0][i + trim], right = dest[1][i + trim];
                if (channels == 1) outputFrames[offset + i] = static_cast<float>((left + right) * .5);
                else {
                    outputFrames[offset + i * channels] = static_cast<float>(left);
                    outputFrames[offset + i * channels + 1] = static_cast<float>(right);
                }
            }
            used = 0;
        };
        convert(false);
        if (stop_.load()) return {};
        double appliedVolume;
        {
            std::lock_guard lock(mx_);
            appliedVolume = state_.startDb;
        }
        output.setVolume(appliedVolume);
        if (!output.start()) return "指定输出设备无法启动 CD 音频流（" + device + "）。";
        auto diagnostics = [&] (UINT32 padding) {
            return " mix=" + std::to_string(rate) + "Hz/" + std::to_string(channels)
                + " padding=" + std::to_string(padding) + " written=" + std::to_string(output.written())
                + " readSectors=" + std::to_string(lba - disc.firstSector);
        };
        const auto rawPosition = [&] (long long frame) {
            const auto absolute = disc.firstSector + 150 + frame / framesPerSector;
            char position[40]{};
            std::snprintf(position, sizeof(position), "%02lld:%02lld:%02lld",
                          absolute / 4500, absolute / 75 % 60, absolute % 75);
            return std::string(position);
        };
        {
            std::lock_guard lock(mx_);
            output.describe(state_);
        }
        bool paused = false;
        auto lastProgress = Clock::now();
        long long presented = 0, positionBase = 0;
        size_t writtenOrigin = 0;
        unsigned long long seekHandled = 0, awaitingSeek = 0;
        bool needsPauseReset = false;
        const auto outputError = [&](const char* fallback) {
            return output.error().empty() ? std::string(fallback) : output.error();
        };
        const auto reposition = [&](long long frame) -> std::string {
            if (!output.reset()) return outputError("输出设备未能清除旧 CD 缓冲");
            // A seek/pause reset invalidates lookahead, including sectors already read for the next track.
            next.reset();
            streamEnd = active.lastSector;
            checkedContinuation = false;
            outputFrames.clear();
            converter.reset();
            skip = std::llround(converter.latencyInputSamples() * rate / 44100.0);
            generated = 0;
            positionBase = frame;
            output.setFixtureOrigin(disc.firstSector * framesPerSector + positionBase);
            lba = disc.firstSector + frame / framesPerSector;
            discard = static_cast<size_t>(frame % framesPerSector);
            target = ((sourceLength() - positionBase) * rate + 44099) / 44100;
            presented = 0;
            writtenOrigin = output.written();
            used = frames = 0;
            if (lba < streamEnd && !stop_.load()) {
                if (!refill()) return "定位后读取 CD 音频时中断。" + diagnostics(0);
                convert(false);
            }
            return {};
        };
        while (!stop_.load()) {
            bool requestPause;
            unsigned long long requestSeek;
            long long requestFrame;
            double requestedVolume;
            {
                std::lock_guard lock(mx_);
                requestPause = wantPause_;
                requestSeek = seekRequested_;
                requestFrame = seekFrame_;
                requestedVolume = state_.volumeDb;
            }
            if (requestedVolume != appliedVolume) {
                output.setVolume(requestedVolume);
                appliedVolume = requestedVolume;
            }
            if (requestSeek != seekHandled) {
                if (!paused && !output.pause()) return outputError("输出设备未能停止旧 CD 音频");
                paused = true;
                const auto error = reposition(requestFrame - startFrame);
                if (!error.empty()) return error;
                needsPauseReset = false;
                if (stop_.load()) return {};
                if (!requestPause && !output.resume()) return outputError("输出设备未能从定位点恢复 CD 播放");
                paused = requestPause;
                lastProgress = Clock::now();
                seekHandled = requestSeek;
                {
                    std::lock_guard lock(mx_);
                    state_.paused = paused;
                    state_.playing = false;
                    state_.renderedFrames = positionBase - (active.firstSector - disc.firstSector) * framesPerSector;
                    state_.posMs = state_.renderedFrames * 1000 / 44100;
                    state_.rawMode = paused ? "paused" : "preparing";
                    state_.rawPos = rawPosition(positionBase);
                    awaitingSeek = requestSeek;
                }
            }
            if (requestPause != paused) {
                if (requestPause) {
                    if (!output.pause()) return outputError("输出设备未能暂停 CD 播放");
                    needsPauseReset = output.restartAfterPause();
                } else {
                    if (needsPauseReset) {
                        const auto error = reposition(positionBase + presented);
                        if (!error.empty()) return error;
                        needsPauseReset = false;
                    }
                    if (stop_.load()) return {};
                    if (!output.resume()) return outputError("输出设备未能继续 CD 播放");
                }
                paused = requestPause;
                lastProgress = Clock::now();
            }
            auto available = outputFrames.size() / channels;
            const auto packet = output.packet();
            if (!paused && available - used < packet) {
                if (lba == streamEnd && !next && !checkedContinuation && continuation.choose) {
                    checkedContinuation = true;
                    auto candidate = next_audio_track(active, toc, fixture);
                    if (candidate && continuation.choose(candidate->track)) {
                        streamEnd = candidate->lastSector;
                        target = ((sourceLength() - positionBase) * rate + 44099) / 44100;
                        next = std::move(candidate);
                    }
                }
                if (lba < streamEnd) {
                    if (!refill()) return "读取 CD 音频时中断。" + diagnostics(0);
                    convert(false);
                    continue;
                }
                if (generated < target) {
                    frames = 128;
                    convert(true);
                    continue;
                }
                if (used < available) {
                    available = used + packet;
                    outputFrames.resize(available * channels, 0.0f);
                }
            }
            if (!paused && used < available)
                used += output.write(outputFrames.data() + used * channels, available - used);
            const bool final = !paused && used == available && lba == streamEnd && generated == target;
            if (final && !output.finishInput()) return outputError("输出设备未能播放 CD 最后一个缓冲");
            UINT32 pad = 0;
            if (!output.padding(pad)) return outputError("CD 音频输出设备已断开。") + diagnostics(pad);
            const auto consumed = cda_pcm_presented_frames(output.written(), writtenOrigin, pad, rate,
                                                           sourceLength() - positionBase);
            if (consumed > presented) lastProgress = Clock::now();
            presented = std::max(consumed, presented);
            {
                std::lock_guard lock(mx_);
                state_.volumeDbObserved = appliedVolume;
                // The displayed track changes when the endpoint has consumed the source boundary,
                // after the next sectors have already been queued on the very same render stream.
                const auto absolute = positionBase + presented;
                if (next && absolute >= (next->firstSector - disc.firstSector) * framesPerSector
                    && seekRequested_ == seekHandled) {
                    active = std::move(*next);
                    next.reset();
                    checkedContinuation = false;
                    state_.track = active.track;
                    state_.title = active.title;
                    state_.firstSector = active.firstSector;
                    state_.lastSector = active.lastSector;
                    state_.lenMs = active.lenMs;
                    continuation.publish();
                }
                const auto trackPosition = std::clamp(absolute - (active.firstSector - disc.firstSector) * framesPerSector,
                                                      0LL, active.lengthFrames());
                state_.paused = paused;
                state_.playing = !paused && presented > 0;
                state_.renderedFrames = trackPosition;
                state_.posMs = trackPosition * 1000 / 44100;
                state_.rawMode = paused ? "paused" : (presented ? "playing" : "preparing");
                state_.rawPos = rawPosition(trackPosition);
                if (awaitingSeek && (paused || presented > 0
                    || positionBase == (active.lastSector - disc.firstSector) * framesPerSector)) {
                    seekCompleted_ = awaitingSeek;
                    seekSucceeded_ = true;
                    awaitingSeek = 0;
                }
                cv_.notify_all();
            }
            if (final && pad == 0) {
                std::lock_guard lock(mx_);
                if (seekRequested_ == seekHandled && (!next || stop_.load())) break;
            }
            if (!paused && Clock::now() - lastProgress >= 2500ms)
                return "CD 音频输出设备的播放头没有继续前进。" + diagnostics(pad);
            std::unique_lock lock(mx_);
            cv_.wait_for(lock, 8ms, [&] {
                return stop_.load() || wantPause_ != paused || seekRequested_ != seekHandled
                    || state_.volumeDb != appliedVolume;
            });
        }
        return {};
    }

    std::mutex mx_;
    std::condition_variable cv_;
    std::thread worker_;
    CdaState state_;
    std::atomic_bool stop_{false};
    bool ready_ = false, done_ = true, start_ = false, wantPause_ = false;
    bool releaseBlocked_ = false;
    unsigned long long releaseRequested_ = 0, releaseAttempted_ = 0;
    unsigned long long seekRequested_ = 0, seekCompleted_ = 0;
    long long seekFrame_ = 0;
    bool seekSucceeded_ = false;
};

} // namespace rta::audio
