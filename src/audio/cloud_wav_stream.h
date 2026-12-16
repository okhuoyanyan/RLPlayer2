// PCM WAV over an RLPlayer cloud reader. Keep original integer / IEEE sample bits.
#pragma once
#include "audio/wav.h"
#include "platform/cloudcore.h"
#include <algorithm>

namespace rta::audio {

class CloudWavStream {
public:
    explicit CloudWavStream(const std::string& source) : reader_(source) {
        const auto size = reader_.size();
        const auto headerLimit = static_cast<size_t>(std::min<long long>(size, 1 << 20));
        size_t want = std::min<size_t>(headerLimit, 4096);
        for (;;) {
            size_t have = cache_.size();
            cache_.resize(want);
            if (want > have) reader_.read(have, cache_.data() + have, static_cast<int>(want - have));
            std::string error;
            int result = parse_wav_header(cache_.data(), want, header_, &error);
            if (result > 0) break;
            if (result < 0) throw std::runtime_error(error);
            if (want == headerLimit) throw std::runtime_error("网盘 WAV 头不完整或大于 1 MiB");
            want = std::min(headerLimit, want * 2);
        }
        bytesPerFrame_ = header_.channels * (header_.bits / 8);
        const auto remaining = static_cast<uint64_t>(size) - header_.headerBytes;
        auto bytes = static_cast<uint64_t>(header_.dataDeclaredBytes);
        if (bytes == UINT32_MAX) bytes = remaining;
        if (bytes > remaining || bytes % bytesPerFrame_ || header_.blockAlign != bytesPerFrame_)
            throw std::runtime_error("网盘 WAV 长度或帧对齐与文件头不符");
        frames_ = static_cast<size_t>(bytes / bytesPerFrame_);
    }

    const WavHeaderInfo& format() const { return header_; }
    size_t frames() const { return frames_; }

    size_t read(size_t pos, size_t count, AudioBuffer& out) {
        out.rate = header_.rate; out.channels = header_.channels;
        out.bits = header_.bits; out.isFloat = header_.isFloat;
        count = pos < frames_ ? std::min(count, frames_ - pos) : 0;
        out.raw.resize(count * header_.channels);
        size_t done = 0;
        while (done < count) {
            const auto offset = header_.headerBytes + (pos + done) * bytesPerFrame_;
            if (offset < cacheStart_ || offset + bytesPerFrame_ > cacheStart_ + cache_.size()) {
                auto bytes = std::min<size_t>(1024 * 1024 / bytesPerFrame_, frames_ - pos - done) * bytesPerFrame_;
                cache_.resize(bytes);
                if (!reader_.readIfRanged(offset, cache_.data(), static_cast<int>(bytes), true))
                    throw std::runtime_error("网盘 WAV 音频读取失败");
                cacheStart_ = offset;
            }
            const size_t at = offset - cacheStart_;
            const size_t batch = std::min(count - done, (cache_.size() - at) / bytesPerFrame_);
            const auto* src = cache_.data() + at;
            auto* dst = out.raw.data() + done * header_.channels;
            for (size_t i = 0; i < batch * header_.channels; ++i) {
                dst[i] = decode_sample(src, header_.bits, header_.isFloat);
                src += header_.bits / 8;
            }
            done += batch;
        }
        return count;
    }

private:
    rta::platform::CloudCore::Reader reader_;
    WavHeaderInfo header_;
    size_t frames_ = 0;
    size_t bytesPerFrame_ = 0;
    size_t cacheStart_ = 0;
    std::vector<uint8_t> cache_;
};

} // namespace rta::audio
