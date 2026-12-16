// test_audio_convert.cpp — Offline tests for WAV / FLAC / MP3 / DSF conversion
// Covers high PCM rates (1536k / 1736k / 1764k), DSD64 / DSD1024 modulation,
// FLAC sample-rate guard (>655350 Hz), CUE slicing, and demodulated 1 kHz SNR.
#include "audio/converter.h"
#include "audio/dsd_reader.h"
#include "audio/wav.h"
#include "dsp/dsd_integrator.h"
#include "dsp/fft.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace rta::convert;

static void check(bool ok, const std::string& msg) {
    if (!ok) {
        std::cerr << "FAIL: " << msg << "\n";
        std::exit(1);
    }
    std::cout << "  PASS: " << msg << "\n";
}

static double tone_snr_db(const std::vector<double>& x, double fs, double toneHz) {
    if (x.size() < 256) return -999.0;
    const size_t skip = std::min<size_t>(x.size() / 4, (size_t)(fs * 0.05));
    const size_t end = x.size() - std::min<size_t>(x.size() / 8, (size_t)(fs * 0.02));
    if (end <= skip + 64) return -999.0;
    const double w = 2.0 * 3.14159265358979323846 * toneHz / fs;
    double sc = 0.0, ss = 0.0, n2 = 0.0;
    const size_t m = end - skip;
    for (size_t i = skip; i < end; ++i) {
        const double v = x[i];
        sc += v * std::cos(w * (double)i);
        ss += v * std::sin(w * (double)i);
        n2 += v * v;
    }
    const double amp = 2.0 * std::hypot(sc, ss) / (double)m;
    const double sigPow = 0.5 * amp * amp;
    const double totPow = n2 / (double)m;
    const double noisePow = std::max(1e-18, totPow - sigPow);
    return 10.0 * std::log10(sigPow / noisePow);
}

int main() {
    const fs::path root = fs::current_path() / "test_audio_convert_tmp";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root);

    // Build 1.0 s stereo 44100 Hz 24-bit 1 kHz sine wave at -6 dBFS
    const uint32_t inRate = 44100;
    const size_t frames = 44100;
    rta::audio::AudioBuffer src;
    src.rate = inRate;
    src.channels = 2;
    src.bits = 24;
    src.isFloat = false;
    src.raw.resize(frames * 2);
    const double amp = 0.5;
    const double w = 2.0 * 3.14159265358979323846 * 1000.0 / (double)inRate;
    for (size_t i = 0; i < frames; ++i) {
        const double v = amp * std::sin(w * (double)i);
        src.setSample(i, 0, v);
        src.setSample(i, 1, v);
    }
    const std::string srcPath = wide_to_utf8((root / "tone_1khz.wav").wstring());
    rta::audio::write_wav(srcPath, src);
    const std::string outDir = wide_to_utf8((root / "out").wstring());

    // 1. WAV 44.1k -> WAV 1764k (40x) and custom 1736k
    {
        ConvertRequest req;
        req.srcFile = srcPath;
        req.format = "wav";
        req.sampleRate = 1764000;
        req.bits = 24;
        req.filter = "poly-sinc-short-lp";
        req.outDir = outDir;
        req.outName = "out_1764k.wav";
        const ConvertResult r = convert_file_sync(req);
        check(r.ok, "WAV 1764kHz conversion succeeded: " + r.error);
        const auto outWav = rta::audio::read_wav(r.outPath);
        check(outWav.rate == 1764000 && outWav.bits == 24 && outWav.channels == 2, "WAV 1764kHz header exact");
        check(outWav.frames() >= 1700000 && outWav.frames() <= 1820000, "WAV 1764kHz frame count matches ~1.0s");
        std::vector<double> ch0(outWav.frames());
        for (size_t i = 0; i < outWav.frames(); ++i) ch0[i] = outWav.sample(i, 0);
        const double snr = tone_snr_db(ch0, 1764000.0, 1000.0);
        std::cout << "    WAV 1764kHz SNR=" << snr << " dB\n";
        check(snr > 65.0, "WAV 1764kHz preserves clean 1 kHz tone SNR > 65 dB");

        req.sampleRate = 1736000;
        req.outName = "out_1736k.wav";
        const ConvertResult rCustom = convert_file_sync(req);
        check(rCustom.ok && rta::audio::read_wav(rCustom.outPath).rate == 1736000, "Custom WAV 1736kHz rate supported");
    }

    // 2. WAV 44.1k -> WAV 32-bit float
    {
        ConvertRequest req;
        req.srcFile = srcPath;
        req.format = "wav";
        req.sampleRate = 96000;
        req.bits = 32;
        req.isFloat = true;
        req.outDir = outDir;
        req.outName = "out_96k_f32.wav";
        const ConvertResult r = convert_file_sync(req);
        check(r.ok, "WAV 96kHz 32f succeeded");
        const auto wOut = rta::audio::read_wav(r.outPath);
        check(wOut.rate == 96000 && wOut.bits == 32 && wOut.isFloat, "WAV 96kHz 32-bit IEEE float verified");
    }

    // 3. WAV -> FLAC 192k 24-bit + guard >655350 Hz
    {
        ConvertRequest bad;
        bad.srcFile = srcPath;
        bad.format = "flac";
        bad.sampleRate = 1764000;
        bad.bits = 24;
        const ConvertResult badRes = convert_file_sync(bad);
        check(!badRes.ok && badRes.error.find("655,350") != std::string::npos, "FLAC >655350 Hz explicitly rejected");

        ConvertRequest req;
        req.srcFile = srcPath;
        req.format = "flac";
        req.sampleRate = 192000;
        req.bits = 24;
        req.flacLevel = 5;
        req.outDir = outDir;
        req.outName = "out_192k.flac";
        const ConvertResult r = convert_file_sync(req);
        check(r.ok, "FLAC 192kHz 24-bit succeeded: " + r.error);
        std::ifstream f(fs::u8path(r.outPath), std::ios::binary);
        char magic[4] = {};
        f.read(magic, 4);
        check(std::string(magic, 4) == "fLaC" && r.outputBytes > 1000, "FLAC fLaC container magic valid");
    }

    // 4. WAV -> MP3 320 kbps CBR + VBR V0
    {
        ConvertRequest req;
        req.srcFile = srcPath;
        req.format = "mp3";
        req.mp3Quality = "cbr320";
        req.outDir = outDir;
        req.outName = "out_320k.mp3";
        const ConvertResult r = convert_file_sync(req);
        check(r.ok && r.outRate == 44100 && r.outputBytes > 8000, "MP3 320k CBR succeeded");

        req.mp3Quality = "vbr0";
        req.outName = "out_vbr0.mp3";
        const ConvertResult rVbr = convert_file_sync(req);
        check(rVbr.ok && rVbr.outputBytes > 4000, "MP3 VBR V0 succeeded");
    }

    // 5. WAV -> DSF DSD64 & DSD1024 (45.1584 MHz) + streaming demodulation check
    for (int factor : {64, 1024}) {
        ConvertRequest req;
        req.srcFile = srcPath;
        req.format = "dsf";
        req.dsdFactor = factor;
        req.dsdBaseRate = 44100;
        req.modFamily = "dsd";
        req.modOrder = 5;
        req.outDir = outDir;
        req.outName = "out_dsd" + std::to_string(factor) + ".dsf";
        const ConvertResult r = convert_file_sync(req);
        check(r.ok, "DSF DSD" + std::to_string(factor) + " conversion succeeded: " + r.error);

        const auto layout = rta::audio::probe_dsd_layout(r.outPath);
        check(layout.container == "dsf" && layout.rate == 44100u * (uint32_t)factor && layout.channels == 2,
              "DSF DSD" + std::to_string(factor) + " container/rate header exact");
        const uint64_t expectedBits = 44100ULL * (uint64_t)factor;
        std::cout << "    DSD" << factor << " bitsPerCh=" << layout.bitsPerChannel
                  << " (expected ~" << expectedBits << ")\n";
        check(layout.bitsPerChannel >= expectedBits && layout.bitsPerChannel <= expectedBits + expectedBits / 20,
              "DSF DSD" + std::to_string(factor) + " sampleCount matches 1.0s + FIR tail");

        if (factor == 64 || factor == 1024) {
            const auto ds = rta::audio::read_dsd(r.outPath);
            const double density = (double)ds.ones() / (double)(ds.bits * (uint64_t)ds.channels);
            check(density > 0.42 && density < 0.58,
                  "DSD" + std::to_string(factor) + " ones density healthy (not locked at DC)");
            if (factor == 64) {
                const auto icfg = rta::dsp::conversion_integrator(
                    rta::dsp::IntegratorKind::Fir, rta::dsp::DsdConversion::Narrow, ds.rate, 176400u, 120.0, true);
                rta::dsp::DsdDecimator dec(icfg);
                const auto planes = dec.process(ds);
                const size_t N = 65536;
                const size_t start = std::min<size_t>(planes[0].size() > N ? planes[0].size() - N : 0, 17640);
                std::vector<rta::dsp::cplx> spec(N);
                // 4-term Blackman-Harris window (-92 dB sidelobes, 0 leakage at +-5 bins)
                constexpr double kPi = 3.14159265358979323846;
                for (size_t i = 0; i < N; ++i) {
                    const double ph = 2.0 * kPi * (double)i / (double)(N - 1);
                    const double w4 = 0.35875 - 0.48829 * std::cos(ph) + 0.14128 * std::cos(2.0 * ph) - 0.01168 * std::cos(3.0 * ph);
                    spec[i] = rta::dsp::cplx(planes[0][start + i] * w4, 0.0);
                }
                rta::dsp::fft(spec);
                const size_t kTone = (size_t)std::llround(1000.0 / 176400.0 * (double)N);
                const size_t kBand = (size_t)std::llround(20000.0 / 176400.0 * (double)N);
                double pSig = 0.0, pNoise = 0.0;
                for (size_t k = 1; k <= kBand; ++k) {
                    const double p = std::norm(spec[k]);
                    if (std::abs((long long)k - (long long)kTone) <= 5) pSig += p;
                    else pNoise += p;
                }
                const double inBandSnr = 10.0 * std::log10(pSig / std::max(1e-24, pNoise));
                std::cout << "    DSD64 in-band [0..20kHz] SNR=" << inBandSnr << " dB\n";
                check(inBandSnr > 75.0, "DSD64 demodulated in-band [0..20kHz] 1 kHz SNR > 75 dB");
            }
        }
    }

    // 6. CUE segment slicing (0.2s .. 0.7s -> ~0.5s)
    {
        ConvertRequest req;
        req.srcFile = srcPath;
        req.cueStart = 0.2;
        req.cueEnd = 0.7;
        req.format = "wav";
        req.sampleRate = 44100;
        req.bits = 16;
        req.outDir = outDir;
        req.outName = "out_cue.wav";
        const ConvertResult r = convert_file_sync(req);
        check(r.ok, "CUE sliced WAV succeeded");
        const auto wCue = rta::audio::read_wav(r.outPath);
        check(wCue.frames() >= 21000 && wCue.frames() <= 23000, "CUE slice ~0.5s frame count accurate");
    }

    fs::remove_all(root, ec);
    std::cout << "ALL_AUDIO_CONVERT_TESTS_PASSED\n";
    return 0;
}
