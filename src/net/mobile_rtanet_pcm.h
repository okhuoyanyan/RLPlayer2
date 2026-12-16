#pragma once
#include "rtanet.h"
#include "mobile_rtanet_limits.h"
#include "../dsp/dop.h"
#include <array>
#include <string_view>

namespace mobile_rtanet {
using rta::net::RtaHeader;
using rta::net::RTANET_HEADER;
constexpr size_t batch_limit = rta::net::mobile_rtanet_batch_limit;
constexpr uint16_t packet_frames = 128;
constexpr uint32_t sdm_format = 1;
constexpr uint32_t max_pcm_rate = 1536000;
inline constexpr std::array<uint32_t, 24> pcm_rates{
    8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000, 64000, 88200, 96000,
    128000, 176400, 192000, 256000, 352800, 384000, 512000, 705600, 768000, 1024000, 1411200, 1536000};
inline constexpr std::array<uint32_t, 10> sdm_rates{
    2822400, 3072000, 5644800, 6144000, 11289600, 12288000, 22579200, 24576000, 45158400, 49152000};

inline bool is_sdm(const RtaHeader& format) { return format.reserved == sdm_format; }
inline size_t frame_bytes(const RtaHeader& format) { return format.channels * (format.bits / 8u); }

inline bool header(std::string_view bytes, RtaHeader& out) {
    if (bytes.size() < RTANET_HEADER) return false;
    std::memcpy(&out, bytes.data(), RTANET_HEADER);
    return out.magic == rta::net::RTANET_MAGIC && out.version == rta::net::RTANET_VERSION && out.streamId != 0;
}

inline bool start_header(std::string_view bytes, RtaHeader& out, bool modern = false) {
    if (bytes.size() != RTANET_HEADER || !header(bytes, out) || out.flags != rta::net::RTA_FLAG_START
        || out.seq != 0 || out.timestamp != 0 || out.frames != 0 || out.payloadBytes != 0)
        return false;
    if (modern && is_sdm(out)) {
        return out.channels == 2 && out.bits == 32 &&
            std::any_of(sdm_rates.begin(), sdm_rates.end(), [&](uint32_t rate) { return out.rate == rate / 32; });
    }
    return out.reserved == 0 && out.channels >= 1 && out.channels <= 2
        && (out.bits == 16 || out.bits == 24 || out.bits == 32)
        && out.rate >= 8000 && out.rate <= (modern ? max_pcm_rate : 192000);
}

struct Batch {
    std::vector<uint8_t> payload;
    uint32_t next = 0;
    uint64_t frames = 0;
    bool eof = false;
};

// Android supplies one four-byte, MSB-first word per channel per network frame.
// Each DoP carrier frame holds two consecutive source bytes on each channel.
// `offset` allows an odd-sized device buffer to consume half of a network frame.
inline void sdm_to_dop(const uint8_t* source, int channels, size_t offset, size_t count,
                       size_t carrierPosition, size_t outputCount, std::vector<int32_t>& output) {
    output.resize(outputCount * channels);
    for (size_t i = 0; i < outputCount; ++i) {
        const auto marker = ((carrierPosition + i) & 1) ? -0x60000 : 0x50000;
        for (int c = 0; c < channels; ++c) {
            const size_t start = ((offset + i) / 2 * channels + c) * 4 + ((offset + i) % 2) * 2;
            const int payload = i < count ? (source[start] << 8) | source[start + 1] : 0x6969;
            output[i * channels + c] = marker + payload;
        }
    }
}

inline bool stereo_to_standard_surround(int sourceChannels, int outputChannels, uint32_t channelMask) {
    // Windows orders WAVEFORMATEXTENSIBLE channels by increasing speaker bit.
    // Both rear and side variants of standard 5.1 put FL/FR in slots 0/1.
    return sourceChannels == 2 && outputChannels == 6 && (channelMask == 0x003f || channelMask == 0x060f);
}

inline void stereo_to_surround_pcm(const int32_t* source, size_t frames, std::vector<int32_t>& output) {
    output.assign(frames * 6, 0);
    for (size_t i = 0; i < frames; ++i) {
        output[i * 6] = source[i * 2];
        output[i * 6 + 1] = source[i * 2 + 1];
    }
}

// Ordered HTTP is the transport here. A discontinuity is an error; the UDP
// receiver's gap-filling policy would make a corrupt batch sound successful.
inline bool decode_batch(std::string_view bytes, const RtaHeader& format,
                         uint32_t sequence, uint64_t timestamp, Batch& out) {
    if (bytes.empty() || bytes.size() > batch_limit) return false;
    const bool extended = bytes.size() > rta::net::mobile_body_limit;
    Batch pending;
    pending.payload.reserve(bytes.size());
    while (!bytes.empty()) {
        RtaHeader h{};
        if (pending.eof || !header(bytes, h) || h.streamId != format.streamId || h.rate != format.rate
            || h.reserved != format.reserved
            || h.channels != format.channels || h.bits != format.bits || h.seq != sequence
            || h.timestamp != timestamp || sequence == UINT32_MAX || h.frames > packet_frames)
            return false;
        if (h.flags == rta::net::RTA_FLAG_END) {
            if (h.frames != 0 || h.payloadBytes != 0 || bytes.size() != RTANET_HEADER) return false;
            pending.eof = true;
            bytes.remove_prefix(RTANET_HEADER);
            continue;
        }
        const size_t payload = rta::net::packed_bytes(h.bits, h.frames, h.channels);
        if (h.flags || !h.frames || h.payloadBytes != payload || bytes.size() < RTANET_HEADER + payload)
            return false;
        const auto length = RTANET_HEADER + payload;
        pending.payload.insert(pending.payload.end(), bytes.begin() + RTANET_HEADER, bytes.begin() + length);
        bytes.remove_prefix(length);
        ++sequence;
        timestamp += h.frames;
        pending.frames += h.frames;
        if (pending.frames > format.rate || (extended && pending.frames > format.rate / 2))
            return false;
    }
    pending.next = sequence;
    out = std::move(pending);
    return true;
}
}
