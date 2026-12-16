// converter.h — Streaming high-resolution offline audio converter (WAV / FLAC / MP3 / DSF)
// Uses rta::engine::Pipeline, SdmModulator, libFLAC, libmp3lame, and native WAV/RF64/DSF writers.
// Never opens audio hardware devices or emits audible sound.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "audio/audio_loader.h"
#include "audio/dsd_reader.h"
#include "audio/media_info.h"
#include "audio/wav.h"
#include "dsp/dither.h"
#include "dsp/modulator.h"
#include "dsp/oversample_peak.h"
#include "engine/pipeline.h"
#include "net/json.h"

#include <FLAC/metadata.h>
#include <FLAC/stream_encoder.h>
#include <lame.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace rta::convert {

namespace fs = std::filesystem;

inline std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

inline std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

inline FILE* open_wide_file(const std::string& path, const wchar_t* mode) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, utf8_to_wide(path).c_str(), mode) != 0) return nullptr;
    return f;
}

inline std::string sanitize_filename_component(std::string s) {
    for (char& c : s) {
        const unsigned char u = (unsigned char)c;
        if (u < 32 || c == '\\' || c == '/' || c == ':' || c == '*' ||
            c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            c = '_';
        }
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
    size_t start = 0;
    while (start < s.size() && s[start] == ' ') ++start;
    if (start > 0) s.erase(0, start);
    return s;
}

inline bool valid_utf8_no_ctrl(const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = (unsigned char)s[i];
        if (c < 32 || c == 127) return false;
        size_t len = 0;
        if (c <= 0x7F) len = 1;
        else if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        else return false;
        if (i + len > s.size()) return false;
        for (size_t k = 1; k < len; ++k) {
            if (((unsigned char)s[i + k] & 0xC0) != 0x80) return false;
        }
        i += len;
    }
    return true;
}

inline std::string lower_ascii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    return s;
}

inline std::string format_rate_badge(const std::string& fmt, uint32_t sampleRate, int dsdFactor, int bits, bool isFloat, const std::string& mp3Quality) {
    if (fmt == "dsf") return "DSD" + std::to_string(dsdFactor > 0 ? dsdFactor : 256);
    if (fmt == "mp3") {
        if (mp3Quality == "vbr0") return "MP3 V0";
        if (mp3Quality == "vbr2") return "MP3 V2";
        if (mp3Quality == "cbr192") return "MP3 192k";
        if (mp3Quality == "cbr256") return "MP3 256k";
        return "MP3 320k";
    }
    std::string rTxt;
    if (sampleRate == 0) rTxt = "原采样率";
    else if (sampleRate % 1000u == 0) rTxt = std::to_string(sampleRate / 1000u) + "k";
    else {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.1fk", (double)sampleRate / 1000.0);
        rTxt = buf;
    }
    std::string bTxt = isFloat ? "32f" : (std::to_string(bits) + "bit");
    return (fmt == "flac" ? "FLAC " : "WAV ") + rTxt + " " + bTxt;
}

inline std::string suggest_output_filename(const std::string& srcPath, const std::string& fmt,
                                           uint32_t sampleRate, int dsdFactor, int bits, bool isFloat,
                                           const std::string& mp3Quality) {
    const fs::path p = fs::u8path(srcPath);
    std::string stem = sanitize_filename_component(wide_to_utf8(p.stem().wstring()));
    if (stem.empty()) stem = "converted";
    const std::string ext = (fmt == "flac" || fmt == "mp3" || fmt == "dsf") ? fmt : "wav";
    const std::string badge = format_rate_badge(ext, sampleRate, dsdFactor, bits, isFloat, mp3Quality);
    return stem + " [" + badge + "]." + ext;
}

inline std::string unique_output_path(const std::string& dir, const std::string& filename, const std::string& srcPath) {
    const fs::path baseDir = fs::u8path(dir);
    const fs::path rawName = fs::u8path(filename);
    std::string stem = sanitize_filename_component(wide_to_utf8(rawName.stem().wstring()));
    std::string ext = wide_to_utf8(rawName.extension().wstring());
    if (stem.empty()) stem = "converted";
    std::error_code ec;
    fs::path srcNorm = fs::weakly_canonical(fs::u8path(srcPath), ec);
    for (int idx = 0; idx < 1000; ++idx) {
        const std::string candidateName = idx == 0 ? (stem + ext) : (stem + " (" + std::to_string(idx) + ")" + ext);
        const fs::path cand = baseDir / fs::u8path(candidateName);
        if (fs::exists(cand, ec)) continue;
        fs::path candNorm = fs::weakly_canonical(cand, ec);
        if (!srcNorm.empty() && !candNorm.empty() && candNorm == srcNorm) continue;
        return wide_to_utf8(cand.wstring());
    }
    throw std::runtime_error("无法生成不重名的输出文件路径");
}

struct ConvertWorkbenchSnapshot {
    bool enabled = false;
    rta::dsp::PeqSettings peq;
    std::string eqFile;
    std::string convIr;
    bool convGpu = false;
    bool roomCorrAuto = false;
    bool crossfeed = false;
    double crossfeedFreq = 700.0;
    double crossfeedLevel = 6.0;
    bool cleanup = false;
    bool cleanupAuto = true;
    double cleanupStrength = 0.5;
    double cleanupNoiseDb = -90.0;
    double trim[8] = {0};
};

struct ConvertRequest {
    std::string srcFile;
    double cueStart = -1.0;
    double cueEnd = -1.0;
    std::string format = "wav";      // wav | flac | mp3 | dsf
    uint32_t sampleRate = 0;         // PCM Hz; 0 = keep source (or family default for mp3)
    int dsdFactor = 256;             // 64 | 128 | 256 | 512 | 1024 when format == "dsf"
    uint32_t dsdBaseRate = 44100;    // 44100 (standard SACD) or 48000 (48k DSD family)
    int bits = 24;                   // 16 | 24 | 32
    bool isFloat = false;            // wav 32-bit float
    int flacLevel = 5;               // 0..8
    std::string mp3Quality = "cbr320"; // cbr320 | cbr256 | cbr192 | vbr0 | vbr2
    std::string filter = "auto";
    std::string filterNx;
    std::string shaper = "auto";
    std::string modFamily = "dsd";
    int modOrder = 5;
    double modCutoffKHz = 0.0;
    double modDither = -1.0;
    bool isp = true;
    bool copyTags = true;
    bool applyWorkbench = false;
    std::string outDir;
    std::string outName;

    bool validate(std::string& why) const {
        if (srcFile.empty() || !valid_utf8_no_ctrl(srcFile)) {
            why = "源文件路径无效";
            return false;
        }
        const std::string lowSrc = lower_ascii(srcFile);
        if (lowSrc.rfind("http://", 0) == 0 || lowSrc.rfind("https://", 0) == 0 ||
            lowSrc.rfind("cda://", 0) == 0 || lowSrc.rfind("@", 0) == 0) {
            why = "暂不支持直接转换流媒体、网盘或 CD 音轨，请先选择本地音频文件";
            return false;
        }
        std::error_code ec;
        if (!fs::is_regular_file(fs::u8path(srcFile), ec)) {
            why = "找不到源文件：" + srcFile;
            return false;
        }
        if (format != "wav" && format != "flac" && format != "mp3" && format != "dsf") {
            why = "不支持的目标格式：" + format;
            return false;
        }
        if (!outDir.empty()) {
            if (!valid_utf8_no_ctrl(outDir)) { why = "输出目录包含非法字符"; return false; }
        }
        if (!outName.empty()) {
            if (!valid_utf8_no_ctrl(outName) || outName.find('/') != std::string::npos || outName.find('\\') != std::string::npos) {
                why = "输出文件名不能包含路径分隔符或控制字符";
                return false;
            }
        }
        if (format == "wav") {
            if (bits != 16 && bits != 24 && bits != 32) { why = "WAV 位深须为 16 / 24 / 32"; return false; }
            if (isFloat && bits != 32) { why = "仅 32 bit WAV 支持 IEEE Float"; return false; }
            if (sampleRate != 0 && (sampleRate < 8000u || sampleRate > 3072000u)) {
                why = "WAV 采样率范围须在 8000 ~ 3072000 Hz";
                return false;
            }
        } else if (format == "flac") {
            if (bits != 16 && bits != 24) { why = "FLAC 仅支持 16 bit 或 24 bit 整数"; return false; }
            if (isFloat) { why = "FLAC 不支持浮点样本"; return false; }
            if (flacLevel < 0 || flacLevel > 8) { why = "FLAC 压缩级别须为 0~8"; return false; }
            if (sampleRate != 0 && (sampleRate < 8000u || sampleRate > 655350u)) {
                why = "FLAC 规范最高支持 655,350 Hz；更高采样率（如 768k / 1536k / 1764k）请选择 WAV 或 DSF";
                return false;
            }
        } else if (format == "mp3") {
            if (sampleRate != 0 && sampleRate != 32000u && sampleRate != 44100u && sampleRate != 48000u) {
                why = "MP3 规范仅支持 32000 / 44100 / 48000 Hz（可选自动对齐）";
                return false;
            }
            if (mp3Quality != "cbr320" && mp3Quality != "cbr256" && mp3Quality != "cbr192" &&
                mp3Quality != "vbr0" && mp3Quality != "vbr2") {
                why = "不支持的 MP3 码率模式：" + mp3Quality;
                return false;
            }
        } else if (format == "dsf") {
            if (dsdFactor != 64 && dsdFactor != 128 && dsdFactor != 256 && dsdFactor != 512 && dsdFactor != 1024) {
                why = "DSF 倍率须为 DSD64 / DSD128 / DSD256 / DSD512 / DSD1024";
                return false;
            }
            if (dsdBaseRate != 44100u && dsdBaseRate != 48000u) {
                why = "DSD 基准率须为 44100 或 48000 Hz";
                return false;
            }
            if (modOrder != 5 && modOrder != 7) { why = "DSD 调制阶数须为 5 或 7"; return false; }
            if (modFamily != "dsd" && modFamily != "chebyshev" && modFamily != "ec" && modFamily != "ahm") {
                why = "不支持的 DSD 调制器族：" + modFamily;
                return false;
            }
        }
        if (!filter.empty() && filter != "auto" && !rta::dsp::find_preset(filter)) {
            why = "未找到滤波器：" + filter;
            return false;
        }
        if (!filterNx.empty() && filterNx != "auto" && !rta::dsp::find_preset(filterNx)) {
            why = "未找到 Nx 滤波器：" + filterNx;
            return false;
        }
        if (!shaper.empty() && shaper != "auto" && shaper != "none" &&
            std::string("|NS1|NS4|NS5|NS9|LNS15|RPDF|TPDF|Gauss1|shaped|Shaped|").find('|' + shaper + '|') == std::string::npos) {
            why = "未找到抖动整形器：" + shaper;
            return false;
        }
        return true;
    }
};

namespace detail {

inline void push_le16(std::vector<uint8_t>& o, uint16_t v) {
    o.push_back((uint8_t)(v & 0xFF));
    o.push_back((uint8_t)((v >> 8) & 0xFF));
}
inline void push_le32(std::vector<uint8_t>& o, uint32_t v) {
    o.push_back((uint8_t)(v & 0xFF));
    o.push_back((uint8_t)((v >> 8) & 0xFF));
    o.push_back((uint8_t)((v >> 16) & 0xFF));
    o.push_back((uint8_t)((v >> 24) & 0xFF));
}
inline void push_le64(std::vector<uint8_t>& o, uint64_t v) {
    for (int i = 0; i < 8; ++i) o.push_back((uint8_t)((v >> (i * 8)) & 0xFF));
}

inline std::vector<uint8_t> build_id3v23_tag(const rta::audio::MediaInfo& mi,
                                             const std::vector<uint8_t>& coverBytes,
                                             const std::string& coverMime) {
    std::vector<uint8_t> frames;
    auto appendTextFrame = [&](const char id[4], const std::string& utf8) {
        if (utf8.empty()) return;
        const std::wstring w = utf8_to_wide(utf8);
        if (w.empty()) return;
        const uint32_t payloadSize = (uint32_t)(1 + 2 + w.size() * 2 + 2);
        frames.insert(frames.end(), id, id + 4);
        frames.push_back((uint8_t)((payloadSize >> 24) & 0xFF));
        frames.push_back((uint8_t)((payloadSize >> 16) & 0xFF));
        frames.push_back((uint8_t)((payloadSize >> 8) & 0xFF));
        frames.push_back((uint8_t)(payloadSize & 0xFF));
        frames.push_back(0);
        frames.push_back(0);
        frames.push_back(0x01); // UTF-16 with BOM
        frames.push_back(0xFF);
        frames.push_back(0xFE);
        for (wchar_t ch : w) {
            frames.push_back((uint8_t)(ch & 0xFF));
            frames.push_back((uint8_t)((ch >> 8) & 0xFF));
        }
        frames.push_back(0);
        frames.push_back(0);
    };
    appendTextFrame("TIT2", mi.title);
    appendTextFrame("TPE1", mi.artist);
    appendTextFrame("TALB", mi.album);
    appendTextFrame("TYER", mi.date.size() >= 4 ? mi.date.substr(0, 4) : mi.date);
    appendTextFrame("TRCK", mi.track);
    appendTextFrame("TCON", mi.genre);
    if (!coverBytes.empty() && coverBytes.size() <= 8u * 1024u * 1024u) {
        const std::string mime = coverMime.empty() ? "image/jpeg" : coverMime;
        const uint32_t payloadSize = (uint32_t)(1 + mime.size() + 1 + 1 + 1 + coverBytes.size());
        const char apic[4] = {'A','P','I','C'};
        frames.insert(frames.end(), apic, apic + 4);
        frames.push_back((uint8_t)((payloadSize >> 24) & 0xFF));
        frames.push_back((uint8_t)((payloadSize >> 16) & 0xFF));
        frames.push_back((uint8_t)((payloadSize >> 8) & 0xFF));
        frames.push_back((uint8_t)(payloadSize & 0xFF));
        frames.push_back(0);
        frames.push_back(0);
        frames.push_back(0); // ISO-8859-1 MIME
        frames.insert(frames.end(), mime.begin(), mime.end());
        frames.push_back(0);
        frames.push_back(0x03); // Front cover
        frames.push_back(0);    // Empty description
        frames.insert(frames.end(), coverBytes.begin(), coverBytes.end());
    }
    if (frames.empty()) return {};
    const uint32_t sz = (uint32_t)frames.size();
    std::vector<uint8_t> out;
    out.reserve(10 + sz);
    out.push_back('I'); out.push_back('D'); out.push_back('3');
    out.push_back(3); out.push_back(0); // ID3v2.3.0
    out.push_back(0);
    out.push_back((uint8_t)((sz >> 21) & 0x7F));
    out.push_back((uint8_t)((sz >> 14) & 0x7F));
    out.push_back((uint8_t)((sz >> 7) & 0x7F));
    out.push_back((uint8_t)(sz & 0x7F));
    out.insert(out.end(), frames.begin(), frames.end());
    return out;
}

class IAudioSink {
public:
    virtual ~IAudioSink() = default;
    virtual void writePcm(const rta::audio::AudioBuffer&) {}
    virtual void writeDsd(const std::vector<std::vector<double>>&) {}
    virtual uint64_t outputFrames() const = 0;
    virtual uint64_t bytesWritten() const = 0;
    virtual void finish() = 0;
};

// Streaming WAV writer with automatic RF64 promotion above 4 GiB.
class StreamingWavWriter final : public IAudioSink {
public:
    StreamingWavWriter(const std::string& tmpPath, uint32_t rate, int channels, int bits, bool isFloat)
        : rate_(rate), ch_(channels), bits_(bits), isFloat_(isFloat) {
        fp_ = open_wide_file(tmpPath, L"wb");
        if (!fp_) throw std::runtime_error("无法创建临时 WAV 文件：" + tmpPath);
        bytesPerSample_ = bits_ / 8;
        std::vector<uint8_t> hdr;
        hdr.reserve(80);
        // 0..11: RIFF header
        hdr.insert(hdr.end(), {'R','I','F','F'});
        push_le32(hdr, 0);
        hdr.insert(hdr.end(), {'W','A','V','E'});
        // 12..47: 36-byte JUNK reservation (exact size for RF64 ds64 chunk if promoted)
        hdr.insert(hdr.end(), {'J','U','N','K'});
        push_le32(hdr, 28);
        hdr.resize(48, 0);
        // 48..71: fmt chunk (24 bytes)
        hdr.insert(hdr.end(), {'f','m','t',' '});
        push_le32(hdr, 16);
        push_le16(hdr, isFloat_ ? (uint16_t)3 : (uint16_t)1);
        push_le16(hdr, (uint16_t)ch_);
        push_le32(hdr, rate_);
        push_le32(hdr, rate_ * (uint32_t)ch_ * (uint32_t)bytesPerSample_);
        push_le16(hdr, (uint16_t)(ch_ * bytesPerSample_));
        push_le16(hdr, (uint16_t)bits_);
        // 72..79: data chunk header (8 bytes)
        hdr.insert(hdr.end(), {'d','a','t','a'});
        push_le32(hdr, 0);
        if (std::fwrite(hdr.data(), 1, hdr.size(), fp_) != hdr.size()) {
            throw std::runtime_error("写入 WAV 文件头失败");
        }
    }
    ~StreamingWavWriter() override {
        if (fp_) std::fclose(fp_);
    }

    void writePcm(const rta::audio::AudioBuffer& ab) override {
        if (ab.raw.empty()) return;
        const size_t n = ab.raw.size();
        buf_.clear();
        buf_.reserve(n * (size_t)bytesPerSample_);
        for (int32_t v : ab.raw) {
            if (isFloat_) {
                uint32_t u = 0;
                std::memcpy(&u, &v, 4);
                push_le32(buf_, u);
            } else if (bits_ == 16) {
                push_le16(buf_, (uint16_t)(int16_t)v);
            } else if (bits_ == 24) {
                buf_.push_back((uint8_t)(v & 0xFF));
                buf_.push_back((uint8_t)((v >> 8) & 0xFF));
                buf_.push_back((uint8_t)((v >> 16) & 0xFF));
            } else {
                push_le32(buf_, (uint32_t)v);
            }
        }
        if (std::fwrite(buf_.data(), 1, buf_.size(), fp_) != buf_.size()) {
            throw std::runtime_error("写入 WAV 数据失败（磁盘空间不足？）");
        }
        dataBytes_ += buf_.size();
        frames_ += ab.frames();
    }

    uint64_t outputFrames() const override { return frames_; }
    uint64_t bytesWritten() const override { return 80 + dataBytes_; }

    void finish() override {
        if (!fp_) return;
        if (dataBytes_ & 1ULL) {
            uint8_t pad = 0;
            std::fwrite(&pad, 1, 1, fp_);
            ++dataBytes_;
        }
        const uint64_t riffBody = 72ULL + dataBytes_;
        if (riffBody <= 0xFFFFFFFFULL) {
            std::vector<uint8_t> sz;
            push_le32(sz, (uint32_t)riffBody);
            _fseeki64(fp_, 4, SEEK_SET);
            std::fwrite(sz.data(), 1, 4, fp_);
            sz.clear();
            push_le32(sz, (uint32_t)dataBytes_);
            _fseeki64(fp_, 76, SEEK_SET);
            std::fwrite(sz.data(), 1, 4, fp_);
        } else {
            // Upgrade JUNK in-place to RF64 ds64 chunk per EBU Tech 3306
            std::vector<uint8_t> head;
            head.insert(head.end(), {'R','F','6','4'});
            push_le32(head, 0xFFFFFFFFu);
            head.insert(head.end(), {'W','A','V','E'});
            head.insert(head.end(), {'d','s','6','4'});
            push_le32(head, 28);
            push_le64(head, riffBody);
            push_le64(head, dataBytes_);
            push_le64(head, frames_);
            push_le32(head, 0);
            _fseeki64(fp_, 0, SEEK_SET);
            std::fwrite(head.data(), 1, head.size(), fp_);
            std::vector<uint8_t> max32;
            push_le32(max32, 0xFFFFFFFFu);
            _fseeki64(fp_, 76, SEEK_SET);
            std::fwrite(max32.data(), 1, 4, fp_);
        }
        std::fflush(fp_);
        std::fclose(fp_);
        fp_ = nullptr;
    }

private:
    FILE* fp_ = nullptr;
    uint32_t rate_ = 44100;
    int ch_ = 2;
    int bits_ = 24;
    int bytesPerSample_ = 3;
    bool isFloat_ = false;
    uint64_t dataBytes_ = 0;
    uint64_t frames_ = 0;
    std::vector<uint8_t> buf_;
};

class StreamingFlacWriter final : public IAudioSink {
public:
    StreamingFlacWriter(const std::string& tmpPath, uint32_t rate, int channels, int bits, int level,
                        const rta::audio::MediaInfo* mi, const std::vector<uint8_t>* cover, const std::string* coverMime)
        : path_(tmpPath), ch_(channels), bits_(bits) {
        enc_ = FLAC__stream_encoder_new();
        if (!enc_) throw std::runtime_error("无法初始化 FLAC 编码器");
        bool ok = FLAC__stream_encoder_set_channels(enc_, (unsigned)ch_) &&
                  FLAC__stream_encoder_set_bits_per_sample(enc_, (unsigned)bits_) &&
                  FLAC__stream_encoder_set_sample_rate(enc_, rate) &&
                  FLAC__stream_encoder_set_compression_level(enc_, (unsigned)std::clamp(level, 0, 8));
        if (!ok) throw std::runtime_error("FLAC 编码参数不被支持");

        if (mi) {
            vcBlock_ = FLAC__metadata_object_new(FLAC__METADATA_TYPE_VORBIS_COMMENT);
            if (vcBlock_) {
                auto addTag = [&](const char* k, const std::string& v) {
                    if (v.empty()) return;
                    FLAC__StreamMetadata_VorbisComment_Entry entry;
                    const std::string kv = std::string(k) + "=" + v;
                    entry.length = (FLAC__uint32)kv.size();
                    entry.entry = (FLAC__byte*)kv.c_str();
                    FLAC__metadata_object_vorbiscomment_append_comment(vcBlock_, entry, true);
                };
                addTag("TITLE", mi->title);
                addTag("ARTIST", mi->artist);
                addTag("ALBUM", mi->album);
                addTag("DATE", mi->date);
                addTag("TRACKNUMBER", mi->track);
                addTag("GENRE", mi->genre);
                addTag("ENCODER", "RLPlayer");
                if (vcBlock_->data.vorbis_comment.num_comments > 0) {
                    metaBlocks_.push_back(vcBlock_);
                }
            }
            if (cover && !cover->empty() && cover->size() <= 8u * 1024u * 1024u) {
                picBlock_ = FLAC__metadata_object_new(FLAC__METADATA_TYPE_PICTURE);
                if (picBlock_) {
                    const std::string mime = (coverMime && !coverMime->empty()) ? *coverMime : "image/jpeg";
                    FLAC__metadata_object_picture_set_mime_type(picBlock_, (char*)mime.c_str(), true);
                    picBlock_->data.picture.type = FLAC__STREAM_METADATA_PICTURE_TYPE_FRONT_COVER;
                    if (FLAC__metadata_object_picture_set_data(picBlock_, (FLAC__byte*)cover->data(),
                                                               (FLAC__uint32)cover->size(), true)) {
                        metaBlocks_.push_back(picBlock_);
                    }
                }
            }
            if (!metaBlocks_.empty()) {
                FLAC__stream_encoder_set_metadata(enc_, metaBlocks_.data(), (unsigned)metaBlocks_.size());
            }
        }

        fp_ = open_wide_file(tmpPath, L"wb");
        if (!fp_) throw std::runtime_error("无法创建临时 FLAC 文件：" + tmpPath);
        const FLAC__StreamEncoderInitStatus st = FLAC__stream_encoder_init_FILE(enc_, fp_, nullptr, nullptr);
        if (st != FLAC__STREAM_ENCODER_INIT_STATUS_OK) {
            std::fclose(fp_);
            fp_ = nullptr;
            throw std::runtime_error(std::string("FLAC 编码初始化失败：") + FLAC__StreamEncoderInitStatusString[st]);
        }
        // FLAC__stream_encoder_init_FILE takes ownership of FILE* and closes it on finish().
        fpOwns_ = true;
    }

    ~StreamingFlacWriter() override {
        if (enc_) {
            FLAC__stream_encoder_delete(enc_);
            enc_ = nullptr;
        }
        if (vcBlock_) FLAC__metadata_object_delete(vcBlock_);
        if (picBlock_) FLAC__metadata_object_delete(picBlock_);
    }

    void writePcm(const rta::audio::AudioBuffer& ab) override {
        if (ab.raw.empty()) return;
        const size_t fr = ab.frames();
        if (!FLAC__stream_encoder_process_interleaved(enc_, (const FLAC__int32*)ab.raw.data(), (uint32_t)fr)) {
            throw std::runtime_error("FLAC 编码写入失败（磁盘空间不足或样本越界）");
        }
        frames_ += fr;
    }

    uint64_t outputFrames() const override { return frames_; }
    uint64_t bytesWritten() const override {
        std::error_code ec;
        const auto s = fs::file_size(fs::u8path(path_), ec);
        return ec ? 0 : (uint64_t)s;
    }

    void finish() override {
        if (!enc_) return;
        const FLAC__bool ok = FLAC__stream_encoder_finish(enc_);
        FLAC__stream_encoder_delete(enc_);
        enc_ = nullptr;
        fp_ = nullptr;
        if (!ok) throw std::runtime_error("FLAC 收尾校验失败");
    }

private:
    std::string path_;
    FLAC__StreamEncoder* enc_ = nullptr;
    FILE* fp_ = nullptr;
    bool fpOwns_ = false;
    int ch_ = 2;
    int bits_ = 24;
    uint64_t frames_ = 0;
    FLAC__StreamMetadata* vcBlock_ = nullptr;
    FLAC__StreamMetadata* picBlock_ = nullptr;
    std::vector<FLAC__StreamMetadata*> metaBlocks_;
};

class StreamingMp3Writer final : public IAudioSink {
public:
    StreamingMp3Writer(const std::string& tmpPath, uint32_t rate, int channels, const std::string& quality,
                       const rta::audio::MediaInfo* mi, const std::vector<uint8_t>* cover)
        : path_(tmpPath), ch_(std::clamp(channels, 1, 2)) {
        gfp_ = lame_init();
        if (!gfp_) throw std::runtime_error("无法初始化 LAME MP3 编码器");
        lame_set_num_channels(gfp_, ch_);
        lame_set_in_samplerate(gfp_, (int)rate);
        lame_set_out_samplerate(gfp_, (int)rate);
        lame_set_mode(gfp_, ch_ == 1 ? MONO : JOINT_STEREO);
        lame_set_quality(gfp_, 2); // High quality psychoacoustic model
        if (quality == "vbr0") {
            lame_set_VBR(gfp_, vbr_default);
            lame_set_VBR_q(gfp_, 0);
        } else if (quality == "vbr2") {
            lame_set_VBR(gfp_, vbr_default);
            lame_set_VBR_q(gfp_, 2);
        } else {
            lame_set_VBR(gfp_, vbr_off);
            const int br = (quality == "cbr192") ? 192 : (quality == "cbr256") ? 256 : 320;
            lame_set_brate(gfp_, br);
        }

        if (mi) {
            id3tag_init(gfp_);
            id3tag_add_v2(gfp_);
            auto setTagU16 = [&](const char* fid, const std::string& val) {
                if (val.empty()) return;
                const std::wstring w = utf8_to_wide(val);
                if (w.empty()) return;
                std::vector<unsigned short> u16;
                u16.reserve(w.size() + 2);
                u16.push_back(0xFEFF);
                for (wchar_t ch : w) u16.push_back((unsigned short)ch);
                u16.push_back(0);
                id3tag_set_textinfo_utf16(gfp_, fid, u16.data());
            };
            setTagU16("TIT2", mi->title);
            setTagU16("TPE1", mi->artist);
            setTagU16("TALB", mi->album);
            setTagU16("TYER", mi->date.size() >= 4 ? mi->date.substr(0, 4) : mi->date);
            setTagU16("TRCK", mi->track);
            setTagU16("TCON", mi->genre);
            if (cover && !cover->empty() && cover->size() <= 4u * 1024u * 1024u) {
                id3tag_set_albumart(gfp_, reinterpret_cast<const char*>(cover->data()), cover->size());
            }
        }
        if (lame_init_params(gfp_) < 0) {
            throw std::runtime_error("LAME 参数初始化失败");
        }
        fp_ = open_wide_file(tmpPath, L"w+b");
        if (!fp_) throw std::runtime_error("无法创建临时 MP3 文件：" + tmpPath);
    }

    ~StreamingMp3Writer() override {
        if (fp_) std::fclose(fp_);
        if (gfp_) lame_close(gfp_);
    }

    void writePcm(const rta::audio::AudioBuffer& ab) override {
        if (ab.raw.empty()) return;
        const size_t fr = ab.frames();
        left_.resize(fr);
        if (ch_ == 2) right_.resize(fr);
        for (size_t i = 0; i < fr; ++i) {
            left_[i] = (float)ab.sample(i, 0);
            if (ch_ == 2) {
                right_[i] = (ab.channels >= 2) ? (float)ab.sample(i, 1) : left_[i];
            }
        }
        const size_t need = (size_t)(1.25 * (double)fr) + 7200u;
        if (mp3_.size() < need) mp3_.resize(need);
        const int encBytes = lame_encode_buffer_ieee_float(
            gfp_, left_.data(), ch_ == 2 ? right_.data() : nullptr,
            (int)fr, mp3_.data(), (int)mp3_.size());
        if (encBytes < 0) throw std::runtime_error("MP3 编码错误 code=" + std::to_string(encBytes));
        if (encBytes > 0) {
            if (std::fwrite(mp3_.data(), 1, (size_t)encBytes, fp_) != (size_t)encBytes) {
                throw std::runtime_error("写入 MP3 数据失败");
            }
            bytes_ += (uint64_t)encBytes;
        }
        frames_ += fr;
    }

    uint64_t outputFrames() const override { return frames_; }
    uint64_t bytesWritten() const override { return bytes_; }

    void finish() override {
        if (!fp_ || !gfp_) return;
        if (mp3_.size() < 8192) mp3_.resize(8192);
        const int flushBytes = lame_encode_flush(gfp_, mp3_.data(), (int)mp3_.size());
        if (flushBytes > 0) {
            if (std::fwrite(mp3_.data(), 1, (size_t)flushBytes, fp_) != (size_t)flushBytes) {
                throw std::runtime_error("写入 MP3 尾帧失败");
            }
            bytes_ += (uint64_t)flushBytes;
        }
        lame_mp3_tags_fid(gfp_, fp_);
        std::fflush(fp_);
        std::fclose(fp_);
        fp_ = nullptr;
        lame_close(gfp_);
        gfp_ = nullptr;
    }

private:
    std::string path_;
    lame_global_flags* gfp_ = nullptr;
    FILE* fp_ = nullptr;
    int ch_ = 2;
    uint64_t frames_ = 0;
    uint64_t bytes_ = 0;
    std::vector<float> left_, right_;
    std::vector<unsigned char> mp3_;
};

// Streaming Sony DSF writer using per-channel SdmModulator + 4096-byte interleaved LSB blocks.
class StreamingDsfWriter final : public IAudioSink {
public:
    StreamingDsfWriter(const std::string& tmpPath, uint32_t dsdRate, int channels,
                       const rta::dsp::SdmConfig& mcfg, std::vector<uint8_t> id3Tag)
        : rate_(dsdRate), ch_(channels), id3_(std::move(id3Tag)) {
        if (ch_ < 1 || ch_ > 6) throw std::runtime_error("DSF 仅支持 1~6 声道");
        for (int c = 0; c < ch_; ++c) mods_.push_back(std::make_unique<rta::dsp::SdmModulator>(mcfg));
        chBlocks_.assign((size_t)ch_, std::vector<uint8_t>(kBlockBytes, 0));
        acc_.assign((size_t)ch_, 0);
        bitPos_.assign((size_t)ch_, 0);
        bytePos_.assign((size_t)ch_, 0);

        fp_ = open_wide_file(tmpPath, L"wb");
        if (!fp_) throw std::runtime_error("无法创建临时 DSF 文件：" + tmpPath);
        std::vector<uint8_t> zeroHdr(92, 0);
        if (std::fwrite(zeroHdr.data(), 1, zeroHdr.size(), fp_) != zeroHdr.size()) {
            throw std::runtime_error("写入 DSF 文件头失败");
        }
    }

    ~StreamingDsfWriter() override {
        if (fp_) std::fclose(fp_);
    }

    void writeDsd(const std::vector<std::vector<double>>& planes) override {
        if (planes.empty()) return;
        const size_t n = planes[0].size();
        if (n == 0) return;

        auto pushBit = [&](int c, bool high) {
            if (high) acc_[(size_t)c] |= (uint8_t)(1u << bitPos_[(size_t)c]); // DSF is LSB-first
            if (++bitPos_[(size_t)c] == 8) {
                chBlocks_[(size_t)c][bytePos_[(size_t)c]++] = acc_[(size_t)c];
                acc_[(size_t)c] = 0;
                bitPos_[(size_t)c] = 0;
                if (bytePos_[(size_t)c] == kBlockBytes) {
                    bytePos_[(size_t)c] = 0;
                    if (c == ch_ - 1) flushBlockSet();
                }
            }
        };

        if (ch_ == 2 && planes.size() >= 2) {
            if (rta::dsp::SdmModulator::try_process_binary_stereo_bits_block(
                    *mods_[0], *mods_[1], planes[0].data(), planes[1].data(), n,
                    [&](size_t, bool l, bool r) {
                        pushBit(0, l);
                        pushBit(1, r);
                    })) {
                bitsPerCh_ += n;
                return;
            }
        }
        for (int c = 0; c < ch_; ++c) {
            const auto& src = planes[(size_t)std::min<int>(c, (int)planes.size() - 1)];
            mods_[(size_t)c]->process_binary_block(src.data(), n, [&](size_t, double y) {
                pushBit(c, y > 0.0);
            });
        }
        bitsPerCh_ += n;
    }

    uint64_t outputFrames() const override { return bitsPerCh_; }
    uint64_t bytesWritten() const override { return 92 + payloadBytes_; }

    void finish() override {
        if (!fp_) return;
        const bool anyPartial = std::any_of(bytePos_.begin(), bytePos_.end(), [](size_t p) { return p > 0; }) ||
                                std::any_of(bitPos_.begin(), bitPos_.end(), [](int p) { return p > 0; });
        if (anyPartial) {
            for (int c = 0; c < ch_; ++c) {
                if (bitPos_[(size_t)c] > 0) {
                    // Pad remaining bits in partial byte with 0x69 idle pattern bits
                    for (int b = bitPos_[(size_t)c]; b < 8; ++b) {
                        if ((0x69u >> b) & 1u) acc_[(size_t)c] |= (uint8_t)(1u << b);
                    }
                    chBlocks_[(size_t)c][bytePos_[(size_t)c]++] = acc_[(size_t)c];
                    acc_[(size_t)c] = 0;
                    bitPos_[(size_t)c] = 0;
                }
                while (bytePos_[(size_t)c] < kBlockBytes) {
                    chBlocks_[(size_t)c][bytePos_[(size_t)c]++] = 0x69;
                }
                bytePos_[(size_t)c] = 0;
            }
            flushBlockSet();
        }
        uint64_t metaOffset = 0;
        if (!id3_.empty()) {
            metaOffset = 92ULL + payloadBytes_;
            if (std::fwrite(id3_.data(), 1, id3_.size(), fp_) != id3_.size()) {
                throw std::runtime_error("写入 DSF 元数据失败");
            }
        }
        const uint64_t fileSize = 92ULL + payloadBytes_ + id3_.size();
        const int chanType = (ch_ == 1) ? 1 : (ch_ == 2) ? 2 : (ch_ == 3) ? 3 : (ch_ == 4) ? 5 : (ch_ == 5) ? 6 : 7;
        std::vector<uint8_t> h;
        h.reserve(92);
        h.insert(h.end(), {'D','S','D',' '});
        push_le64(h, 28);
        push_le64(h, fileSize);
        push_le64(h, metaOffset);
        h.insert(h.end(), {'f','m','t',' '});
        push_le64(h, 52);
        push_le32(h, 1);
        push_le32(h, 0);
        push_le32(h, (uint32_t)chanType);
        push_le32(h, (uint32_t)ch_);
        push_le32(h, rate_);
        push_le32(h, 1);
        push_le64(h, bitsPerCh_);
        push_le32(h, kBlockBytes);
        push_le32(h, 0);
        h.insert(h.end(), {'d','a','t','a'});
        push_le64(h, 12ULL + payloadBytes_);
        _fseeki64(fp_, 0, SEEK_SET);
        std::fwrite(h.data(), 1, h.size(), fp_);
        std::fflush(fp_);
        std::fclose(fp_);
        fp_ = nullptr;
    }

private:
    void flushBlockSet() {
        for (int c = 0; c < ch_; ++c) {
            if (std::fwrite(chBlocks_[(size_t)c].data(), 1, kBlockBytes, fp_) != kBlockBytes) {
                throw std::runtime_error("写入 DSF 块失败（磁盘空间不足？）");
            }
        }
        payloadBytes_ += (uint64_t)ch_ * kBlockBytes;
    }

    static constexpr uint32_t kBlockBytes = 4096;
    FILE* fp_ = nullptr;
    uint32_t rate_ = 0;
    int ch_ = 2;
    uint64_t bitsPerCh_ = 0;
    uint64_t payloadBytes_ = 0;
    std::vector<uint8_t> id3_;
    std::vector<std::unique_ptr<rta::dsp::SdmModulator>> mods_;
    std::vector<std::vector<uint8_t>> chBlocks_;
    std::vector<uint8_t> acc_;
    std::vector<int> bitPos_;
    std::vector<size_t> bytePos_;
};

inline std::string json_esc(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 8);
    for (unsigned char c : s) {
        if (c == '"') o += "\\\"";
        else if (c == '\\') o += "\\\\";
        else if (c == '\b') o += "\\b";
        else if (c == '\f') o += "\\f";
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else if (c == '\t') o += "\\t";
        else if (c < 32) {
            char b[8];
            std::snprintf(b, sizeof(b), "\\u%04x", (unsigned)c);
            o += b;
        } else o += (char)c;
    }
    return o;
}

inline rta::dsp::Shaper parse_shaper_str(std::string s) {
    std::string u;
    for (char c : s) u += (char)(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    if (u == "NS1") return rta::dsp::Shaper::NS1;
    if (u == "NS4") return rta::dsp::Shaper::NS4;
    if (u == "NS5") return rta::dsp::Shaper::NS5;
    if (u == "NS9") return rta::dsp::Shaper::NS9;
    if (u == "LNS15") return rta::dsp::Shaper::LNS15;
    if (u == "RPDF") return rta::dsp::Shaper::RPDF;
    if (u == "TPDF") return rta::dsp::Shaper::TPDF;
    if (u == "GAUSS1") return rta::dsp::Shaper::Gauss1;
    if (u == "SHAPED") return rta::dsp::Shaper::Shaped;
    return rta::dsp::Shaper::None;
}

} // namespace detail

struct ConvertProgress {
    double pct = 0.0;
    double speed = 0.0;
    std::string stage = "preparing";
    uint64_t processedInFrames = 0;
    uint64_t totalInFrames = 0;
};

struct ConvertResult {
    bool ok = false;
    bool cancelled = false;
    std::string outPath;
    std::string error;
    uint32_t inRate = 0;
    uint32_t outRate = 0;
    int outBits = 0;
    int outChannels = 0;
    uint64_t outputBytes = 0;
    double elapsedSec = 0.0;
    double speedRatio = 0.0;
};

// Synchronously converts a single local track (or CUE range) cleanly without opening audio devices.
inline ConvertResult convert_file_sync(
    const ConvertRequest& req,
    const std::atomic<bool>* cancelFlag = nullptr,
    std::function<void(const ConvertProgress&)> onProgress = nullptr,
    const ConvertWorkbenchSnapshot* wb = nullptr)
{
    ConvertResult res;
    std::string why;
    if (!req.validate(why)) {
        res.error = why;
        return res;
    }

    const auto tStart = std::chrono::steady_clock::now();
    std::string tmpPath;
    try {
        if (onProgress) onProgress({0.0, 0.0, "decoding", 0, 0});

        const std::string ext = rta::audio::lowerExt(req.srcFile);
        const rta::audio::MediaInfo mi = rta::audio::probe_media(req.srcFile);

        rta::audio::AudioBuffer memBuf;
        std::unique_ptr<rta::audio::DsdPcmStream> dsdStream;
        uint32_t inRate = 0;
        int inCh = 0;
        size_t totalSourceFrames = 0;

        if ((ext == ".dsf" || ext == ".dff") && rta::audio::dsd_streamable(req.srcFile)) {
            dsdStream = std::make_unique<rta::audio::DsdPcmStream>();
            std::string serr;
            if (!dsdStream->open(req.srcFile, rta::audio::dsd_pcm_settings(), &serr)) {
                throw std::runtime_error(serr.empty() ? "无法流式打开 DSD 文件" : serr);
            }
            inRate = dsdStream->rate();
            inCh = dsdStream->channels();
            totalSourceFrames = dsdStream->totalFrames();
        } else {
            memBuf = rta::audio::read_any(req.srcFile);
            inRate = memBuf.rate;
            inCh = memBuf.channels;
            totalSourceFrames = memBuf.frames();
        }
        if (inRate == 0 || inCh <= 0 || totalSourceFrames == 0) {
            throw std::runtime_error("音频文件无有效样本数据");
        }
        res.inRate = inRate;

        size_t srcBase = 0;
        size_t srcCount = totalSourceFrames;
        if (req.cueStart >= 0.0) {
            srcBase = std::min(totalSourceFrames, (size_t)std::llround(req.cueStart * (double)inRate));
            if (req.cueEnd > req.cueStart) {
                const size_t endF = std::min(totalSourceFrames, (size_t)std::llround(req.cueEnd * (double)inRate));
                srcCount = (endF > srcBase) ? (endF - srcBase) : 0;
            } else {
                srcCount = totalSourceFrames - srcBase;
            }
        }
        if (srcCount == 0) throw std::runtime_error("所选曲目时间区间为空");

        const bool isDsf = (req.format == "dsf");
        uint32_t targetRate = inRate;
        int targetBits = req.bits;
        bool targetFloat = (req.format == "wav") && req.isFloat;
        int outCh = inCh;

        if (isDsf) {
            targetRate = req.dsdBaseRate * (uint32_t)req.dsdFactor;
            targetBits = 1;
            if (outCh > 6) outCh = 2;
        } else if (req.format == "mp3") {
            if (req.sampleRate > 0) targetRate = req.sampleRate;
            else if (inRate == 32000u || inRate == 44100u || inRate == 48000u) targetRate = inRate;
            else targetRate = (inRate % 48000u == 0) ? 48000u : 44100u;
            targetBits = 32;
            targetFloat = true;
            if (outCh > 2) outCh = 2;
        } else if (req.format == "flac") {
            targetRate = req.sampleRate > 0 ? req.sampleRate : inRate;
            if (targetRate > 655350u) {
                throw std::runtime_error("源/目标采样率 " + std::to_string(targetRate) +
                                         " Hz 超过 FLAC 标准上限 655,350 Hz；请选择低于 655 kHz 的采样率或改用 WAV/DSF");
            }
        } else {
            targetRate = req.sampleRate > 0 ? req.sampleRate : inRate;
        }

        res.outRate = targetRate;
        res.outBits = targetBits;
        res.outChannels = outCh;

        const std::string outDir = req.outDir.empty()
            ? wide_to_utf8(fs::u8path(req.srcFile).parent_path().wstring())
            : req.outDir;
        std::error_code ec;
        if (!fs::is_directory(fs::u8path(outDir), ec)) {
            if (!fs::create_directories(fs::u8path(outDir), ec)) {
                throw std::runtime_error("无法创建输出目录：" + outDir);
            }
        }
        const std::string desiredName = req.outName.empty()
            ? suggest_output_filename(req.srcFile, req.format, isDsf ? 0u : targetRate, req.dsdFactor, targetBits, targetFloat, req.mp3Quality)
            : req.outName;
        const std::string finalPath = unique_output_path(outDir, desiredName, req.srcFile);
        tmpPath = finalPath + ".rlconv.tmp";

        // ISP peak prescan and SDM headroom computation
        double preAttenDb = 0.0;
        double srcPeak = 0.0;
        double ispPeak = 0.0;
        if (req.isp || isDsf) {
            if (!memBuf.raw.empty()) {
                const size_t kScanBlock = 65536u;
                std::vector<std::vector<double>> scanPlanes((size_t)inCh);
                rta::dsp::IspReport rep;
                for (size_t off = 0; off < srcCount; off += kScanBlock) {
                    const size_t cnt = std::min(kScanBlock, srcCount - off);
                    for (int c = 0; c < inCh; ++c) {
                        scanPlanes[(size_t)c].resize(cnt);
                        for (size_t i = 0; i < cnt; ++i) {
                            const double v = memBuf.sample(srcBase + off + i, c);
                            scanPlanes[(size_t)c][i] = v;
                            const double av = std::fabs(v);
                            if (av > srcPeak) srcPeak = av;
                        }
                    }
                    rep = rta::dsp::detect_isp(scanPlanes, rep);
                }
                ispPeak = rep.peak;
                if (req.isp && rep.peak > 1.0) {
                    const double pf = 20.0 * std::log10(rep.peak);
                    preAttenDb = std::max(-3.0, -std::ceil(pf * 10.0) / 10.0 - 0.1);
                }
            } else if (isDsf) {
                srcPeak = 1.0;
                ispPeak = 1.0;
            }
        }
        if (isDsf) {
            const double peak = std::max(std::max(srcPeak, ispPeak), 1e-9);
            const double afterIsp = peak * std::pow(10.0, preAttenDb / 20.0);
            const double modHeadroom = rta::dsp::sdm_headroom_db_for_fs(afterIsp, (double)targetRate);
            if (modHeadroom < 0.0) preAttenDb += modHeadroom;
            if (preAttenDb < -12.0) preAttenDb = -12.0;
        }

        // Configure DSP Pipeline
        rta::engine::PipelineConfig cfg;
        cfg.outRate = targetRate;
        cfg.outBits = (isDsf || targetFloat) ? 24 : targetBits;
        cfg.outChannels = (outCh != inCh) ? outCh : 0;
        cfg.gpuResample = false;
        cfg.useFixed = !isDsf && !targetFloat && targetBits <= 24;
        cfg.autoTaps = true;
        cfg.preAttenDb = preAttenDb;

        if (!isDsf && !targetFloat) {
            if (req.shaper == "auto" || req.shaper.empty()) {
                cfg.pcmAutoDither = true;
                cfg.shaper = rta::dsp::auto_pcm_shaper(targetBits, targetRate);
            } else {
                cfg.shaper = detail::parse_shaper_str(req.shaper);
            }
        } else {
            cfg.shaper = rta::dsp::Shaper::None;
        }

        std::string fname = (inRate >= 88200u && !req.filterNx.empty()) ? req.filterNx : req.filter;
        if (fname.empty() || rta::dsp::is_auto_preset(fname)) fname = rta::dsp::auto_preset_name();
        if (const auto* fp = rta::dsp::find_preset(fname, inRate >= 88200u)) {
            rta::engine::apply_filter_preset(cfg, *fp);
        }
        rta::engine::apply_resample_purpose(cfg, isDsf ? rta::dsp::ResamplePurpose::Dsd : rta::dsp::ResamplePurpose::Pcm);

        if (wb && wb->enabled) {
            auto peqPtr = std::make_shared<rta::dsp::PeqEngine>();
            peqPtr->set_settings(wb->peq);
            peqPtr->prepare((double)inRate, 8);
            cfg.peq = peqPtr;
            if (wb->crossfeed && inCh == 2 && outCh == 2) {
                cfg.crossfeed.enabled = true;
                cfg.crossfeed.cutoffHz = wb->crossfeedFreq;
                cfg.crossfeed.levelDb = wb->crossfeedLevel;
            }
            if (wb->cleanup) {
                cfg.recordingCleanup.enabled = true;
                cfg.recordingCleanup.noiseMode = wb->cleanupAuto
                    ? rta::dsp::RecordingCleanupNoiseMode::Auto
                    : rta::dsp::RecordingCleanupNoiseMode::Manual;
                cfg.recordingCleanup.strength = wb->cleanupStrength;
                cfg.recordingCleanup.noiseFloorDbfs = wb->cleanupNoiseDb;
            }
            cfg.channel.resize((size_t)outCh);
            for (int c = 0; c < outCh && c < 8; ++c) cfg.channel[(size_t)c].gainDb += wb->trim[c];
        }

        // Metadata + optional album cover
        std::vector<uint8_t> coverBytes;
        std::string coverMime;
        if (req.copyTags) {
            coverBytes = rta::audio::get_cover(req.srcFile, coverMime);
        }
        const rta::audio::MediaInfo* tagPtr = req.copyTags ? &mi : nullptr;

        std::unique_ptr<detail::IAudioSink> sink;
        if (req.format == "wav") {
            sink = std::make_unique<detail::StreamingWavWriter>(tmpPath, targetRate, outCh, targetBits, targetFloat);
        } else if (req.format == "flac") {
            sink = std::make_unique<detail::StreamingFlacWriter>(tmpPath, targetRate, outCh, targetBits, req.flacLevel,
                                                                 tagPtr, &coverBytes, &coverMime);
        } else if (req.format == "mp3") {
            sink = std::make_unique<detail::StreamingMp3Writer>(tmpPath, targetRate, outCh, req.mp3Quality,
                                                                tagPtr, &coverBytes);
        } else {
            rta::dsp::SdmConfig mcfg;
            mcfg.fs = (double)targetRate;
            mcfg.family = rta::dsp::parse_modulator_family(req.modFamily);
            mcfg.levels = 2;
            mcfg.order = req.modOrder;
            mcfg.cutoffHz = (req.modCutoffKHz > 0.0) ? (req.modCutoffKHz * 1000.0) : 100000.0;
            mcfg.ditherLsb = (req.modDither >= 0.0) ? req.modDither : 0.0005;
            mcfg.oneBitOutput = true;
            std::vector<uint8_t> id3;
            if (tagPtr) id3 = detail::build_id3v23_tag(*tagPtr, coverBytes, coverMime);
            sink = std::make_unique<detail::StreamingDsfWriter>(tmpPath, targetRate, outCh, mcfg, std::move(id3));
        }

        const size_t kChunk = isDsf ? 4096u : std::clamp<size_t>(inRate / 25u, 1024u, 8192u);
        auto pl = std::make_unique<rta::engine::Pipeline>(cfg);
        size_t pos = srcBase;
        const size_t segEnd = srcBase + srcCount;
        size_t skipOut = 0;
        size_t drainLeft = 0;
        size_t tailOut = 0;
        size_t resamplerTail = 0;
        bool firstBlock = true;

        const bool wantPlanes = isDsf || targetFloat;
        auto emitChunk = [&](rta::audio::AudioBuffer&& o, std::vector<std::vector<double>>&& dsdPlanes) {
            if (isDsf) {
                if (dsdPlanes.empty()) return;
                const size_t n = dsdPlanes[0].size();
                const size_t drop = std::min(skipOut, n);
                skipOut -= drop;
                if (drop > 0) {
                    if (drop >= n) return;
                    for (auto& pln : dsdPlanes) pln.erase(pln.begin(), pln.begin() + (long long)drop);
                }
                sink->writeDsd(dsdPlanes);
            } else if (targetFloat) {
                if (dsdPlanes.empty()) return;
                const size_t n = dsdPlanes[0].size();
                const size_t drop = std::min(skipOut, n);
                skipOut -= drop;
                if (drop >= n) return;
                const size_t keep = n - drop;
                rta::audio::AudioBuffer flt;
                flt.rate = targetRate;
                flt.channels = outCh;
                flt.bits = 32;
                flt.isFloat = true;
                flt.raw.resize(keep * (size_t)outCh);
                for (size_t i = 0; i < keep; ++i) {
                    for (int c = 0; c < outCh; ++c) {
                        const double v = dsdPlanes[(size_t)std::min<int>(c, (int)dsdPlanes.size() - 1)][drop + i];
                        flt.setSample(i, c, v);
                    }
                }
                sink->writePcm(flt);
            } else {
                if (o.raw.empty()) return;
                if (skipOut > 0) {
                    const size_t drop = std::min(skipOut, o.frames());
                    o.raw.erase(o.raw.begin(), o.raw.begin() + (long long)(drop * (size_t)o.channels));
                    skipOut -= drop;
                }
                sink->writePcm(o);
            }
        };

        auto lastReport = std::chrono::steady_clock::now();
        while (pos < segEnd) {
            if (cancelFlag && cancelFlag->load()) {
                res.cancelled = true;
                throw std::runtime_error("用户已取消转换");
            }
            const size_t n = std::min(kChunk, segEnd - pos);
            rta::audio::AudioBuffer chunk;
            if (dsdStream) {
                const size_t got = dsdStream->read(pos, n, chunk);
                if (got == 0) {
                    std::string serr;
                    if (dsdStream->error(&serr) && !serr.empty()) throw std::runtime_error(serr);
                    break;
                }
                pos += got;
            } else {
                chunk.rate = memBuf.rate;
                chunk.channels = memBuf.channels;
                chunk.bits = memBuf.bits;
                chunk.isFloat = memBuf.isFloat;
                const size_t chSz = (size_t)memBuf.channels;
                chunk.raw.assign(memBuf.raw.begin() + (long long)(pos * chSz),
                                 memBuf.raw.begin() + (long long)((pos + n) * chSz));
                pos += n;
            }

            rta::engine::PipelineStats pst;
            std::vector<std::vector<double>> dsdPlanes;
            rta::audio::AudioBuffer outBuf = pl->process(chunk, &pst, wantPlanes ? &dsdPlanes : nullptr);
            if (firstBlock) {
                firstBlock = false;
                drainLeft = (size_t)(pl->algorithmic_latency_out_frames() + 0.5);
                tailOut = (size_t)std::ceil(pl->convolution_tail_out_frames() +
                                            pl->recording_cleanup_tail_out_frames() +
                                            pl->crossfeed_tail_out_frames());
                resamplerTail = (size_t)std::ceil(pl->resampler_tail_out_frames());
                skipOut = drainLeft;
            }
            emitChunk(std::move(outBuf), std::move(dsdPlanes));

            if (onProgress) {
                const auto now = std::chrono::steady_clock::now();
                if (pos >= segEnd || std::chrono::duration<double, std::milli>(now - lastReport).count() >= 150.0) {
                    lastReport = now;
                    const uint64_t done = (uint64_t)(pos - srcBase);
                    const double pct = std::min(99.0, 100.0 * (double)done / (double)srcCount);
                    const double elapsed = std::max(0.001, std::chrono::duration<double>(now - tStart).count());
                    const double audioSec = (double)done / (double)inRate;
                    onProgress({pct, audioSec / elapsed, "converting", done, (uint64_t)srcCount});
                }
            }
        }

        const size_t drainTotal = drainLeft + tailOut + resamplerTail;
        size_t drained = 0;
        while (drained < drainTotal) {
            if (cancelFlag && cancelFlag->load()) {
                res.cancelled = true;
                throw std::runtime_error("用户已取消转换");
            }
            std::vector<std::vector<double>> dsdPlanes;
            rta::audio::AudioBuffer z = pl->drain_chunk(kChunk, wantPlanes ? &dsdPlanes : nullptr);
            const size_t gotOut = wantPlanes ? (dsdPlanes.empty() ? 0 : dsdPlanes[0].size()) : z.frames();
            if (gotOut == 0) break;
            const size_t take = std::min(gotOut, drainTotal - drained);
            if (wantPlanes) {
                for (auto& pln : dsdPlanes) pln.resize(take);
            } else {
                z.raw.resize(take * (size_t)z.channels);
            }
            emitChunk(std::move(z), std::move(dsdPlanes));
            drained += take;
        }

        if (onProgress) onProgress({99.5, 0.0, "finalizing", (uint64_t)srcCount, (uint64_t)srcCount});
        sink->finish();
        const uint64_t bytes = sink->bytesWritten();
        sink.reset();

        if (!MoveFileExW(utf8_to_wide(tmpPath).c_str(), utf8_to_wide(finalPath).c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            throw std::runtime_error("无法写入目标文件：" + finalPath);
        }
        tmpPath.clear();

        const double totalElapsed = std::max(0.001, std::chrono::duration<double>(
            std::chrono::steady_clock::now() - tStart).count());
        const double audioSec = (double)srcCount / (double)inRate;
        res.ok = true;
        res.outPath = finalPath;
        res.outputBytes = bytes;
        res.elapsedSec = totalElapsed;
        res.speedRatio = audioSec / totalElapsed;
        if (onProgress) onProgress({100.0, res.speedRatio, "done", (uint64_t)srcCount, (uint64_t)srcCount});
        return res;
    } catch (const std::exception& e) {
        if (!tmpPath.empty()) {
            std::error_code ec;
            fs::remove(fs::u8path(tmpPath), ec);
        }
        res.ok = false;
        res.error = e.what();
        return res;
    }
}

struct ConvertJobState {
    std::string id;
    std::string status = "running"; // running | done | error | cancelled
    double pct = 0.0;
    double speed = 0.0;
    std::string stage = "preparing";
    std::string outPath;
    std::string error;
    uint64_t outputBytes = 0;
    double elapsedSec = 0.0;
    std::atomic<bool> cancel{false};
    std::thread worker;
};

class ConvertManager {
public:
    ~ConvertManager() { shutdown(); }

    void shutdown() {
        std::vector<std::shared_ptr<ConvertJobState>> snapshot;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            for (auto& kv : jobs_) {
                kv.second->cancel.store(true);
                snapshot.push_back(kv.second);
            }
        }
        for (auto& job : snapshot) {
            if (job->worker.joinable()) job->worker.join();
        }
    }

    std::string start(const ConvertRequest& req, const ConvertWorkbenchSnapshot& wb) {
        std::string why;
        if (!req.validate(why)) throw std::invalid_argument(why);

        std::lock_guard<std::mutex> lk(mtx_);
        for (auto& kv : jobs_) {
            if (kv.second->status == "running") {
                throw std::runtime_error("已有转换任务正在进行，请等待当前任务完成或先取消");
            }
        }
        if (jobs_.size() > 16) {
            for (auto it = jobs_.begin(); it != jobs_.end();) {
                if (it->second->status != "running" && !it->second->worker.joinable()) it = jobs_.erase(it);
                else ++it;
            }
        }
        const std::string id = "conv-" + std::to_string(++seq_);
        auto job = std::make_shared<ConvertJobState>();
        job->id = id;
        jobs_[id] = job;
        job->worker = std::thread([job, req, wb]() {
            const ConvertResult r = convert_file_sync(
                req, &job->cancel,
                [job](const ConvertProgress& p) {
                    job->pct = p.pct;
                    job->speed = p.speed;
                    job->stage = p.stage;
                },
                wb.enabled ? &wb : nullptr);
            if (r.ok) {
                job->pct = 100.0;
                job->speed = r.speedRatio;
                job->stage = "done";
                job->outPath = r.outPath;
                job->outputBytes = r.outputBytes;
                job->elapsedSec = r.elapsedSec;
                job->status = "done";
            } else if (r.cancelled) {
                job->stage = "cancelled";
                job->error = r.error;
                job->status = "cancelled";
            } else {
                job->stage = "error";
                job->error = r.error;
                job->status = "error";
            }
        });
        return id;
    }

    bool cancel(const std::string& id) {
        std::lock_guard<std::mutex> lk(mtx_);
        auto it = jobs_.find(id);
        if (it == jobs_.end()) return false;
        it->second->cancel.store(true);
        return true;
    }

    std::string statusJson(const std::string& id) {
        std::shared_ptr<ConvertJobState> job;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (id.empty() && !jobs_.empty()) {
                job = jobs_.rbegin()->second;
            } else {
                auto it = jobs_.find(id);
                if (it != jobs_.end()) job = it->second;
            }
            if (job && job->status != "running" && job->worker.joinable()) {
                job->worker.join();
            }
        }
        if (!job) return "{\"ok\":false,\"error\":\"未找到转换任务\"}";
        std::ostringstream o;
        o << "{\"ok\":true,\"id\":\"" << detail::json_esc(job->id) << "\""
          << ",\"status\":\"" << detail::json_esc(job->status) << "\""
          << ",\"stage\":\"" << detail::json_esc(job->stage) << "\""
          << ",\"pct\":" << job->pct
          << ",\"speed\":" << job->speed
          << ",\"outputBytes\":" << job->outputBytes
          << ",\"elapsedSec\":" << job->elapsedSec
          << ",\"outPath\":\"" << detail::json_esc(job->outPath) << "\""
          << ",\"error\":\"" << detail::json_esc(job->error) << "\"}";
        return o.str();
    }

private:
    std::mutex mtx_;
    uint64_t seq_ = 0;
    std::map<std::string, std::shared_ptr<ConvertJobState>> jobs_;
};

} // namespace rta::convert
