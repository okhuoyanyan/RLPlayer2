#include "../src/net/mobile_rtanet_pcm.h"
#include "../src/audio/wasapi_out.h"
#include <array>
#include <cstdio>

static std::string batches(unsigned packets, uint32_t rate, int channels, int bits) {
    std::string wire;
    const std::array<int32_t, 256> samples{};
    for (unsigned index = 0; index < packets; ++index) {
        const auto packet = rta::net::build_packet(index, index * 128u, rate, channels, bits,
                                                   samples.data(), 128, 1234);
        wire.append(reinterpret_cast<const char*>(packet.data()), packet.size());
    }
    return wire;
}

static bool pcm_limits() {
    mobile_rtanet::Batch decoded;
    const auto format = [](uint32_t rate, uint16_t channels, uint16_t bits) {
        rta::net::RtaHeader result{};
        result.rate = rate;
        result.channels = channels;
        result.bits = bits;
        result.streamId = 1234;
        return result;
    };
    const auto low = format(8000, 1, 16);
    const auto high = format(192000, 2, 24);
    const auto old = batches(54, 8000, 1, 16);
    const auto expanded = batches(80, 192000, 2, 24);
    if (old.size() > 16384 || !mobile_rtanet::decode_batch(old, low, 0, 0, decoded)
        || decoded.frames != 6912) return false;
    if (expanded.size() <= 16384 || !mobile_rtanet::decode_batch(expanded, high, 0, 0, decoded)
        || decoded.frames != 10240) return false;
    if (mobile_rtanet::decode_batch(batches(70, 8000, 1, 16), low, 0, 0, decoded)) return false;
    auto malformed = batches(2, 192000, 2, 24);
    malformed[12] = 1;
    return !mobile_rtanet::decode_batch(malformed, high, 0, 0, decoded);
}

static bool sdm_wire() {
    using namespace mobile_rtanet;
    using namespace rta::net;
    auto start = build_packet(0, 0, 1536000, 2, 32, nullptr, 0, 1234, RTA_FLAG_START);
    RtaHeader format{};
    auto view = [](const auto& bytes) {
        return std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    };
    if (start_header(view(start), format) || !start_header(view(start), format, true) || is_sdm(format))
        return false;
    start[36] = 1;
    if (start_header(view(start), format) || !start_header(view(start), format, true) || !is_sdm(format))
        return false;
    start[36] = 2;
    if (start_header(view(start), format, true)) return false;
    start[36] = 1;
    if (!start_header(view(start), format, true)) return false;

    const std::array<uint8_t, 16> raw{0x80, 0x02, 0xb1, 0x44, 0x11, 0x28, 0x55, 0xa9,
                                      0x08, 0xc7, 0x32, 0xda, 0xbc, 0x01, 0xf8, 0x22};
    const std::array<int32_t, 4> dummy{};
    auto data = build_packet(0, 0, 1536000, 2, 32, dummy.data(), 2, 1234);
    std::copy(raw.begin(), raw.end(), data.begin() + RTANET_HEADER);
    Batch batch;
    if (decode_batch(view(data), format, 0, 0, batch)) return false;
    data[36] = 1;
    if (!decode_batch(view(data), format, 0, 0, batch) || batch.next != 1 || batch.frames != 2 ||
        !std::equal(batch.payload.begin(), batch.payload.end(), raw.begin(), raw.end())) return false;

    // Split after an odd number of carrier frames and require legal DoP padding at EOF.
    std::vector<int32_t> first, last;
    sdm_to_dop(batch.payload.data(), 2, 0, 1, 0, 1, first);
    sdm_to_dop(batch.payload.data(), 2, 1, 3, 1, 4, last);
    first.insert(first.end(), last.begin(), last.end());
    const std::array<uint32_t, 10> want{0x058002, 0x051128, 0xfab144, 0xfa55a9,
                                       0x0508c7, 0x05bc01, 0xfa32da, 0xfaf822, 0x056969, 0x056969};
    for (size_t i = 0; i < want.size(); ++i)
        if ((static_cast<uint32_t>(first[i]) & 0xffffffu) != want[i]) return false;

    using namespace rta::audio;
    const auto policy = ExclusiveFormatPolicy::Dop;
    if (supports_exclusive_format(exclusive_formats[4], 24, policy) ||
        supports_exclusive_format(exclusive_formats[1], 32, ExclusiveFormatPolicy::ExactPcm) ||
        !supports_exclusive_format(exclusive_formats[4], 24, ExclusiveFormatPolicy::ExactPcm)) return false;
    for (const auto container : {ExContainer{3, 24, false}, ExContainer{4, 24, false}, ExContainer{4, 32, false}}) {
        std::vector<uint8_t> bytes(want.size() * container.bytes);
        ex_pack_int32(container, 2, 24, 1.0, bytes.data(), first.data(), want.size() / 2);
        for (size_t i = 0; i < want.size(); ++i) {
            const auto expected = want[i] << (container.bytes == 4 ? 8 : 0);
            for (int b = 0; b < container.bytes; ++b)
                if (bytes[i * container.bytes + b] != static_cast<uint8_t>(expected >> (8 * b))) return false;
        }
    }
    return true;
}

int main() {
    using namespace mobile_rtanet;
    for (const auto mask : {0x3fu, 0x60fu})
        if (!stereo_to_standard_surround(2, 6, mask)) return 1;
    for (const auto mask : {0u, 0x3u, 0x3eu, 0x61bu, 0x63fu})
        if (stereo_to_standard_surround(2, 6, mask)) return 2;
    if (stereo_to_standard_surround(1, 6, 0x3f) ||
        stereo_to_standard_surround(2, 8, 0x3f)) return 3;

    const std::array<int32_t, 6> pcm{8388607, -8388608, -147, 233, 0x171a7, -0x2e4c};
    const std::vector<int32_t> expected{8388607, -8388608, 0, 0, 0, 0,
                                       -147, 233, 0, 0, 0, 0,
                                       0x171a7, -0x2e4c, 0, 0, 0, 0};
    std::vector<int32_t> result(64, -1);
    stereo_to_surround_pcm(pcm.data(), 3, result);
    if (result != expected) return 4;
    stereo_to_surround_pcm(pcm.data() + 4, 1, result);
    if (result != std::vector<int32_t>{0x171a7, -0x2e4c, 0, 0, 0, 0}) return 5;
    if (!pcm_limits()) return 6;
    if (!sdm_wire()) return 7;
    std::puts("RTANET_CHANNEL_MAP_PASS FL/FR sample equality, four zero channels, unsupported masks rejected");
    std::puts("RTANET_BATCH_PASS legacy 16 KiB, extended 64 KiB, 8 kHz cap, invalid timeline rejected");
    std::puts("RLNET_SDM_PASS raw wire bytes, odd carrier period, EOF padding, three exact WASAPI containers");
}
