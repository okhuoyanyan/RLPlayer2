#include "audio/cda_pcm.h"
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>

using namespace std::literals;
static void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

namespace rta::audio {
struct CdAsioFixture final : IASIO {
    static constexpr long period = 16;
    ASIOCallbacks* callbacks = nullptr;
    int16_t output[2][2][period]{};
    ASIOError stopResult = ASE_OK, disposeResult = ASE_OK;
    int starts = 0, stops = 0, disposals = 0, creations = 0;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    ASIOBool init(void*) override { return ASIOTrue; }
    void getDriverName(char*) override {}
    long getDriverVersion() override { return 1; }
    void getErrorMessage(char*) override {}
    ASIOError start() override { ++starts; return ASE_OK; }
    ASIOError stop() override {
        ++stops;
        callbacks->bufferSwitch(1, ASIOFalse);
        return stopResult;
    }
    ASIOError getChannels(long*, long*) override { return ASE_OK; }
    ASIOError getLatencies(long*, long*) override { return ASE_OK; }
    ASIOError getBufferSize(long*, long*, long*, long*) override { return ASE_OK; }
    ASIOError canSampleRate(ASIOSampleRate) override { return ASE_OK; }
    ASIOError getSampleRate(ASIOSampleRate* rate) override { *rate = 44100; return ASE_OK; }
    ASIOError setSampleRate(ASIOSampleRate) override { return ASE_OK; }
    ASIOError getClockSources(ASIOClockSource*, long*) override { return ASE_OK; }
    ASIOError setClockSource(long) override { return ASE_OK; }
    ASIOError getSamplePosition(ASIOSamples*, ASIOTimeStamp*) override { return ASE_OK; }
    ASIOError getChannelInfo(ASIOChannelInfo*) override { return ASE_OK; }
    ASIOError createBuffers(ASIOBufferInfo* info, long channels, long size, ASIOCallbacks* next) override {
        if (channels != 2 || size != period) return ASE_InvalidParameter;
        callbacks = next;
        ++creations;
        for (int channel = 0; channel < 2; ++channel) {
            for (int slot = 0; slot < 2; ++slot) {
                std::fill_n(output[channel][slot], period, int16_t{912});
                info[channel].buffers[slot] = output[channel][slot];
            }
        }
        return ASE_OK;
    }
    ASIOError disposeBuffers() override { ++disposals; return disposeResult; }
    ASIOError controlPanel() override { return ASE_OK; }
    void* future(long, void*) override { return nullptr; }
    ASIOError outputReady() override { return ASE_OK; }
};

struct AsioDriverTestAccess {
    static void injectCd(AsioDriver& driver, CdAsioFixture& fixture) {
        driver.drv_ = &fixture;
        driver.cdPcm_ = true;
        driver.ch_ = 2;
        driver.srcBits_ = 16;
        driver.bufSize_ = driver.minBuf_ = driver.maxBuf_ = driver.prefBuf_ = CdAsioFixture::period;
        driver.types_.assign(2, ASIOSTInt16LSB);
        driver.bufs_.resize(2);
    }
};
}

static void checkAsioCd() {
    using namespace rta::audio;
    CdAsioFixture api;
    AsioDriver driver;
    AsioDriverTestAccess::injectCd(driver, api);
    std::string reason;
    require(driver.reset_cd_pcm(reason) && api.creations == 1, "CD ASIO creates its first buffer generation");
    const auto first = *api.callbacks;
    std::array<int32_t, CdAsioFixture::period * 2> oldPcm, newPcm;
    oldPcm.fill(173);
    newPcm.fill(-313);
    require(driver.push(oldPcm.data(), CdAsioFixture::period) == CdAsioFixture::period, "prime old ASIO audio");
    require(driver.start(reason), "start ASIO CD");
    require(!driver.reset_cd_pcm(reason) && api.disposals == 0, "cannot discard live ASIO buffers");
    first.bufferSwitch(0, ASIOFalse);
    require(api.output[0][0][0] == 173 && driver.played_units() == 0, "ASIO callback submission is not playback");

    api.stopResult = ASE_InvalidMode;
    require(!driver.close_cd_pcm(reason) && api.disposals == 0 && driver.cd_pending_frames() == CdAsioFixture::period,
            "failed ASIO stop keeps ownership and blocks late callbacks");
    api.stopResult = ASE_OK;
    require(driver.stop_cd_pcm(reason), "ASIO stop can be confirmed on retry");
    api.disposeResult = ASE_InvalidMode;
    require(!driver.reset_cd_pcm(reason) && api.creations == 1, "failed disposal cannot install a new ASIO generation");
    api.disposeResult = ASE_OK;
    reason.clear();
    require(driver.reset_cd_pcm(reason) && api.creations == 2 && driver.cd_pending_frames() == 0,
            "ASIO seek clears software and both driver buffers");
    require(api.output[0][0][0] == 0 && api.output[1][1][0] == 0, "new ASIO driver buffers start silent");
    require(driver.push(newPcm.data(), CdAsioFixture::period) == CdAsioFixture::period && driver.start(reason),
            "ASIO same driver restarts with new audio");
    first.bufferSwitch(0, ASIOFalse);
    ASIOTime stamp{};
    require(first.bufferSwitchTimeInfo(&stamp, 1, ASIOFalse) == &stamp, "stale time callback returns its input");
    require(api.output[0][0][0] == 0 && driver.cd_pending_frames() == CdAsioFixture::period && !driver.played_units(),
            "stale ASIO callbacks cannot consume a newly positioned track");
    api.callbacks->bufferSwitch(0, ASIOFalse);
    require(api.output[0][0][0] == -313 && api.output[1][0][0] == -313, "new ASIO callback renders only positioned audio");
    api.callbacks->bufferSwitch(0, ASIOFalse);
    require(driver.played_units() == CdAsioFixture::period && !driver.cd_pending_frames(),
            "ASIO clock advances only on consumed driver buffers");
    require(driver.close_cd_pcm(reason) && api.starts == 2, "ASIO checked stop and close");
}

struct Cd {
    std::string format = "tmsf";
    bool fail_before = false, fail_after = false, playing = false, closed = false;
    bool resume_no_output = false, resume_stalls = false, resumed = false;
    int resume_reads = 0;
    int actual = 0, calls_to_play = 0;
    int legacy_resumes = 0;
    bool operator()(const char* raw, char* output, unsigned long capacity) {
        const auto put = [&](const char* value) {
            if (output && capacity) std::snprintf(output, capacity, "%s", value);
            return true;
        };
        const std::string_view command(raw);
        if (command == "set rlcd time format msf"sv) {
            if (playing && fail_after) return false;
            format = "msf";
        } else if (command == "set rlcd time format tmsf"sv) {
            if (fail_before) return false;
            format = "tmsf";
        } else if (command == "status rlcd number of tracks"sv) return put("6");
        else if (command == "status rlcd position track 2"sv) return put("24:37:33");
        else if (command == "status rlcd position track 3"sv) return put("35:25:73");
        else if (command == "status rlcd position track 6"sv) return put("65:58:33");
        else if (command == "status rlcd length"sv) return put("74:35:74");
        else if (command == "status rlcd length track 6"sv) return put("08:40:00");
        else if (command == "status rlcd mode"sv) return put(playing ? "playing" : "stopped");
        else if (command == "status rlcd position"sv) {
            if (!playing) return put("00:00:00");
            if (resumed) ++resume_reads;
            if (actual == 6) return put(!resumed ? "65:59:33" : resume_reads == 1 || resume_stalls ? "65:59:52" : "65:59:67");
            if (actual == 2) return put(!resumed ? "24:38:33" : resume_reads == 1 || resume_stalls ? "24:38:52" : "24:38:67");
            return put("02:00:00");
        }
        else if (command == "play rlcd from 2 to 3"sv || command == "play rlcd from 6"sv) {
            ++calls_to_play;
            actual = format == "tmsf" ? (command == "play rlcd from 6"sv ? 6 : 2) : 1;
            playing = true;
        } else if (command == "pause rlcd"sv || command == "stop rlcd"sv) playing = false;
        else if (command == "resume rlcd"sv) {
            ++legacy_resumes;
            // MCICDA can acknowledge legacy resume while remaining stationary.
        } else if (command.starts_with("play rlcd from "sv)) {
            require(format == "msf", "resume must use absolute MSF");
            const auto expected = actual == 6 ? "play rlcd from 65:59:33"sv : "play rlcd from 24:38:33 to 35:25:73"sv;
            require(command == expected, "resume shifted frame or changed track bounds");
            resumed = true;
            resume_reads = 0;
            playing = !resume_no_output;
        }
        else if (command == "close rlcd"sv) {
            closed = true;
            playing = false;
        }
        return true;
    }
};
int main() try {
    checkAsioCd();
    require(rta::audio::cda_endpoint_matches("{0.0.0.00000000}.{A0B1}", "{0.0.0.00000000}.{a0b1}")
            && !rta::audio::cda_endpoint_matches("{0.0.0.00000000}.{a0b1}", "{0.0.0.00000000}.{a0b2}"),
            "case cannot change which Windows CD endpoint is selected");
    rta::audio::CdaState pcmDisc;
    pcmDisc.firstSector = 1000;
    pcmDisc.lastSector = 1300;
    rta::audio::CdaPcmSeekPosition seek;
    require(rta::audio::cda_pcm_seek_position(pcmDisc, 0.0, seek)
            && seek.frame == 0 && seek.lba == 1000 && seek.skipFrames == 0, "CD PCM seek to zero");
    require(rta::audio::cda_pcm_seek_position(pcmDisc, 1.25, seek)
            && seek.frame == 55125 && seek.lba == 1093 && seek.skipFrames == 441,
            "CD PCM seek must retain the intra-sector frame offset");
    require(rta::audio::cda_pcm_seek_position(pcmDisc, -1.0, seek) && seek.frame == 0,
            "CD PCM negative seek must clamp to zero");
    require(rta::audio::cda_pcm_seek_position(pcmDisc, 4.0, seek)
            && seek.frame == 176400 && seek.lba == 1300 && seek.skipFrames == 0,
            "CD PCM seek to exact track duration");
    require(rta::audio::cda_pcm_seek_position(pcmDisc, 99.0, seek) && seek.frame == 176400,
            "CD PCM seek beyond duration must clamp to track end");
    require(!rta::audio::cda_pcm_seek_position(pcmDisc, std::numeric_limits<double>::quiet_NaN(), seek)
            && !rta::audio::cda_pcm_seek_position(pcmDisc, std::numeric_limits<double>::infinity(), seek),
            "CD PCM seek must reject non-finite positions");
    require(rta::audio::cda_pcm_presented_frames(12000, 10000, 500, 48000, 176400) == 1378,
            "CD PCM output epoch or resampled progress is wrong");
    require(rta::audio::cda_pcm_presented_frames(9000, 10000, 500, 48000, 176400) == 0
            && rta::audio::cda_pcm_presented_frames(10400, 10000, 500, 48000, 176400) == 0,
            "CD PCM stale counters or padding must not produce negative progress");
    require(rta::audio::cda_pcm_presented_frames(12000, 10000, 500, 48000, 1000) == 1000,
            "CD PCM progress must not exceed the remaining track");
    rta::audio::CdaPcmPlayer inactivePcm;
    require(!inactivePcm.seekFraction(0.0), "CD PCM seek before playback must be rejected");
    require(inactivePcm.close(), "CD PCM close without a worker must remain a no-op");

    rta::audio::CdaState output;
    require(!output.usesSharedPcm() && !output.resamples() && std::string_view(output.bitPerfect()) == "unknown",
            "MCI does not report a measured output");
    output.renderRate = 48000;
    output.renderBackend = "wasapi-shared";
    require(output.usesSharedPcm() && output.resamples() && std::string_view(output.bitPerfect()) == "no",
            "CDDA cross-rate mixer must report non-bit-perfect output");
    output.renderRate = 44100;
    require(output.usesSharedPcm() && !output.resamples() && std::string_view(output.bitPerfect()) == "unknown",
            "same-rate shared playback does not prove bit-perfect output");
    output.renderBackend = "wasapi-exclusive";
    output.opened = output.paused = true;
    require(!output.usesSharedPcm() && output.canSeek() && std::string_view(output.outputAccess()) == "exclusive",
            "paused CDDA keeps its exclusive session and seek capability");
    for (int track : {2,6}) {
        Cd disc;
        rta::audio::CdaMciPlayer cd([&](const char* c,char* o,unsigned long n){return disc(c,o,n);});
        require(cd.prepare(track == 2 ? R"(X:\Track02.cda)" : R"(X:\Track06.cda)").empty(), "prepare");
        require(cd.playPrepared().empty(), "start");
        auto s=cd.state();
        std::cout << "requested=" << track << " actualMockTrack=" << disc.actual << " positionMs=" << s.posMs
                  << " lengthMs=" << s.lenMs << " restoredFormat=" << disc.format << '\n';
        require(disc.actual == track && disc.format == "msf" && s.posMs == 1000, "wrong track or progress origin");
        if (track==6) require(s.lenMs==520000, "wrong last track duration");
        require(cd.pause(), "pause");
        s = cd.state();
        require(s.paused && !s.playing && s.posMs == 1000, "pause lost saved position");
        disc.resume_no_output = true;
        require(!cd.resume(), "driver acknowledged resume without playing");
        s = cd.state();
        require(s.paused && !s.playing && s.posMs == 1000, "false resume changed paused state");
        disc.resume_no_output = false;
        disc.resume_stalls = true;
        require(!cd.resume(), "driver moved once but stalled afterward");
        disc.resume_stalls = false;
        require(cd.resume(), "resume from saved position");
        s = cd.state();
        require(s.playing && !s.paused && s.posMs == 1453 && disc.legacy_resumes == 0, "resume failed to move into same track");
        require(cd.close() && disc.closed && !disc.playing, "close");
    }
    for (bool after : {false,true}) {
        Cd disc;
        disc.fail_before = !after;
        disc.fail_after = after;
        rta::audio::CdaMciPlayer cd([&](const char* c,char* o,unsigned long n){return disc(c,o,n);});
        require(cd.prepare(R"(X:\Track02.cda)").empty(), "prepare before failure");
        require(!cd.playPrepared().empty(), "format failure reported success");
        require(disc.closed && !disc.playing && !cd.mayHaveAudio() && !cd.state().opened, "format failure leaked CD audio");
        require(disc.calls_to_play == static_cast<int>(after), "unexpected call to play");
    }
    std::puts("PASS CD PCM seek mapping and MCI boundaries; ASIO stop/dispose barriers, retired callbacks, and output sample identity");
} catch (const std::exception& err) {
    std::cerr << "FAIL " << err.what() << '\n';
    return 1;
}
