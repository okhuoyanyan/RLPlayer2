// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "meta/tags_native.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace rta::meta::cloud_tags {

// ---------------------------------------------------------------------------
// 稀疏 Range 流读取器：64 KB 文件头常驻缓存 + 64 KB 滚动寻道窗 + 请求配额限制。
// 目的：解析 WAV 尾部 LIST/INFO+id3、DSF 尾部 ID3、MP4 尾部 moov、APEv2 时，
// 把 10+ 次零散字节读合并成 1~3 次 Range HTTP 请求（绝不整首下载）。
// ---------------------------------------------------------------------------
class CloudBufferedStreamReader final : public rta::meta::native::detail::ByteStreamReader {
public:
    using RangeReadFn = std::function<bool(long long off, size_t want, std::vector<unsigned char>& out, std::string* err)>;

    CloudBufferedStreamReader(long long totalSize, RangeReadFn readFn,
                              size_t maxRequests = 16, size_t headBytes = 65536, size_t windowBytes = 65536)
        : size_(totalSize)
        , readFn_(std::move(readFn))
        , maxRequests_(maxRequests ? maxRequests : 16)
        , headBytes_(headBytes ? headBytes : 65536)
        , windowBytes_(windowBytes ? windowBytes : 65536)
        , ok_(totalSize > 0 && static_cast<bool>(readFn_)) {}

    bool ok() const override { return ok_; }
    long long size() const override { return size_; }
    long long mp3_scan_limit() const override { return static_cast<long long>(headBytes_); }

    size_t requests() const { return rangeRequests_; }
    long long bytesDownloaded() const { return bytesDownloaded_; }
    const std::string& lastError() const { return lastError_; }

    bool prefetchHead() const {
        if (!ok_ || headLoaded_) return ok_;
        const size_t want = static_cast<size_t>(std::min<long long>(size_, static_cast<long long>(headBytes_)));
        return fetchIntoHead(want);
    }

    bool read_at(long long off, void* dst, size_t n) const override {
        if (!ok_ || off < 0 || n == 0 || off + static_cast<long long>(n) > size_) return false;
        return readExactOrPartial(off, dst, n) == n;
    }

    size_t read_up_to(long long off, void* dst, size_t n) const override {
        if (!ok_ || off < 0 || off >= size_ || n == 0) return 0;
        const size_t want = static_cast<size_t>(std::min<long long>(static_cast<long long>(n), size_ - off));
        return readExactOrPartial(off, dst, want);
    }

private:
    static constexpr long long kMaxSingleChunk = 1LL << 20;

    bool fetchRange(long long off, size_t want, std::vector<unsigned char>& out) const {
        if (!ok_ || off < 0 || off >= size_ || want == 0) return false;
        if (rangeRequests_ >= maxRequests_) {
            lastError_ = "网盘标签探测超出分段请求配额";
            return false;
        }
        ++rangeRequests_;
        const size_t clamped = static_cast<size_t>(std::min<long long>({
            static_cast<long long>(want), size_ - off, kMaxSingleChunk
        }));
        out.clear();
        std::string err;
        if (!readFn_(off, clamped, out, &err) || out.empty()) {
            if (!err.empty()) lastError_ = err;
            else if (lastError_.empty()) lastError_ = "网盘分段读取返回空数据";
            return false;
        }
        bytesDownloaded_ += static_cast<long long>(out.size());
        return true;
    }

    bool fetchIntoHead(size_t want) const {
        if (headLoaded_ && head_.size() >= want) return true;
        std::vector<unsigned char> buf;
        if (!fetchRange(0, want, buf)) return false;
        head_ = std::move(buf);
        headLoaded_ = true;
        return !head_.empty();
    }

    size_t copyFromCache(long long off, unsigned char* dst, size_t want) const {
        if (headLoaded_ && off < static_cast<long long>(head_.size())) {
            const size_t take = static_cast<size_t>(std::min<long long>(
                static_cast<long long>(want), static_cast<long long>(head_.size()) - off));
            std::memcpy(dst, head_.data() + off, take);
            return take;
        }
        if (winOff_ >= 0 && off >= winOff_ && off < winOff_ + static_cast<long long>(win_.size())) {
            const long long rel = off - winOff_;
            const size_t take = static_cast<size_t>(std::min<long long>(
                static_cast<long long>(want), static_cast<long long>(win_.size()) - rel));
            std::memcpy(dst, win_.data() + rel, take);
            return take;
        }
        return 0;
    }

    size_t readExactOrPartial(long long off, void* dstRaw, size_t want) const {
        unsigned char* dst = static_cast<unsigned char*>(dstRaw);
        size_t total = 0;
        while (total < want) {
            const long long cur = off + static_cast<long long>(total);
            const size_t rem = want - total;
            const size_t cached = copyFromCache(cur, dst + total, rem);
            if (cached > 0) {
                total += cached;
                continue;
            }
            if (!headLoaded_ && cur < static_cast<long long>(headBytes_)) {
                const size_t headWant = static_cast<size_t>(std::min<long long>(
                    size_, std::max<long long>(static_cast<long long>(headBytes_), cur + static_cast<long long>(rem))));
                if (headWant <= static_cast<size_t>(kMaxSingleChunk) && fetchIntoHead(headWant)) continue;
            }
            const size_t winWant = static_cast<size_t>(std::min<long long>(
                size_ - cur, std::max<long long>(static_cast<long long>(windowBytes_), static_cast<long long>(rem))));
            std::vector<unsigned char> buf;
            if (!fetchRange(cur, winWant, buf)) break;
            winOff_ = cur;
            win_ = std::move(buf);
        }
        return total;
    }

    long long size_ = 0;
    RangeReadFn readFn_;
    size_t maxRequests_ = 16;
    size_t headBytes_ = 65536;
    size_t windowBytes_ = 65536;
    bool ok_ = false;
    mutable bool headLoaded_ = false;
    mutable std::vector<unsigned char> head_;
    mutable long long winOff_ = -1;
    mutable std::vector<unsigned char> win_;
    mutable size_t rangeRequests_ = 0;
    mutable long long bytesDownloaded_ = 0;
    mutable std::string lastError_;
};

template <typename CloudReaderT>
inline std::unique_ptr<CloudBufferedStreamReader> make_cloud_stream_reader(
    CloudReaderT& reader, size_t maxRequests = 16, size_t headBytes = 65536, size_t windowBytes = 65536) {
    return std::make_unique<CloudBufferedStreamReader>(
        reader.size(),
        [&reader](long long off, size_t want, std::vector<unsigned char>& out, std::string* err) -> bool {
            const size_t take = static_cast<size_t>(std::min<long long>({
                static_cast<long long>(want), reader.size() - off, 1LL << 20
            }));
            if (take == 0) {
                out.clear();
                return false;
            }
            out.resize(take);
            try {
                if (!reader.readIfRanged(off, out.data(), static_cast<int>(take))) {
                    out.clear();
                    if (err) *err = "网盘未提供分段下载";
                    return false;
                }
                return true;
            } catch (const std::exception& e) {
                out.clear();
                if (err) *err = e.what();
                return false;
            } catch (...) {
                out.clear();
                if (err) *err = "网盘分段读取失败";
                return false;
            }
        },
        maxRequests, headBytes, windowBytes);
}

struct CloudTagProbeResult {
    bool ok = false;             // container opened/parsed cleanly (even if album tag is empty)
    bool hasTags = false;        // any tag field or cover flag present
    std::string why;
    std::string title;
    std::string artist;
    std::string album;
    std::string albumArtist;
    std::string genre;
    std::string date;
    std::string codec;
    int year = 0;
    int trackNo = 0;
    int discNo = 0;
    int sampleRate = 0;
    int bits = 0;
    int channels = 0;
    double duration = 0.0;
    bool hasCover = false;
};

namespace detail {

inline uint16_t rd_be16(const unsigned char* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}
inline uint32_t rd_be32(const unsigned char* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}
inline uint64_t rd_be64(const unsigned char* p) {
    return (static_cast<uint64_t>(rd_be32(p)) << 32) | rd_be32(p + 4);
}
inline uint16_t rd_le16(const unsigned char* p) {
    return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}
inline uint32_t rd_le32(const unsigned char* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
inline uint64_t rd_le64(const unsigned char* p) {
    return static_cast<uint64_t>(rd_le32(p)) | (static_cast<uint64_t>(rd_le32(p + 4)) << 32);
}

inline std::string sanitize_tag_text(std::string s) {
    s = rta::meta::native::detail::trim_tag_tail(std::move(s));
    if (s.empty()) return {};
    if (!rta::meta::cue_utf8_valid(s)) {
        s = rta::platform::wide_to_utf8(rta::platform::utf8_to_wide(s));
        s = rta::meta::native::detail::trim_tag_tail(std::move(s));
    }
    return s;
}

inline void assign_from_tag_values(const rta::meta::native::detail::TagValues& tv, CloudTagProbeResult& out) {
    if (!tv.title.empty() && out.title.empty()) out.title = sanitize_tag_text(tv.title);
    if (!tv.artist.empty() && out.artist.empty()) out.artist = sanitize_tag_text(tv.artist);
    if (!tv.album.empty() && out.album.empty()) out.album = sanitize_tag_text(tv.album);
    if (!tv.albumArtist.empty() && out.albumArtist.empty()) out.albumArtist = sanitize_tag_text(tv.albumArtist);
    if (!tv.genre.empty() && out.genre.empty()) out.genre = sanitize_tag_text(tv.genre);
    if (!tv.date.empty() && out.date.empty()) out.date = sanitize_tag_text(tv.date);
    if (out.trackNo <= 0 && !tv.track.empty()) out.trackNo = std::atoi(tv.track.c_str());
    if (out.discNo <= 0 && !tv.disc.empty()) out.discNo = std::atoi(tv.disc.c_str());
}

inline double ieee_ext80(const unsigned char* b) {
    const int sign = (b[0] & 0x80) ? -1 : 1;
    const int exp = ((static_cast<int>(b[0] & 0x7F) << 8) | b[1]);
    const uint64_t mant = rd_be64(b + 2);
    if (exp == 0 && mant == 0) return 0.0;
    if (exp == 0x7FFF) return 0.0;
    return sign * std::ldexp(static_cast<double>(mant), exp - 16383 - 63);
}

inline bool parse_dsf_stream(const rta::meta::native::detail::ByteStreamReader& r,
                             CloudTagProbeResult& out, std::string& why) {
    unsigned char h[28]{};
    if (!r.read_at(0, h, sizeof(h))) { why = "DSF: 文件头过短"; return false; }
    if (std::memcmp(h, "DSD ", 4) != 0) { why = "DSF: 缺少 DSD 头"; return false; }
    const uint64_t hdrSize = rd_le64(h + 4);
    const uint64_t metaOff = rd_le64(h + 20);
    if (hdrSize < 28 || hdrSize + 52 > static_cast<uint64_t>(r.size())) {
        why = "DSF: 头尺寸异常";
        return false;
    }
    unsigned char fmt[52]{};
    if (!r.read_at(static_cast<long long>(hdrSize), fmt, sizeof(fmt)) || std::memcmp(fmt, "fmt ", 4) != 0) {
        why = "DSF: 缺少 fmt 块";
        return false;
    }
    const uint32_t chNum = rd_le32(fmt + 24);
    const uint32_t rate = rd_le32(fmt + 28);
    const uint32_t bitsPerSm = rd_le32(fmt + 32);
    const uint64_t sampleCnt = rd_le64(fmt + 36);
    if (rate > 0 && chNum > 0 && chNum <= 16) {
        out.sampleRate = static_cast<int>(rate);
        out.channels = static_cast<int>(chNum);
        out.bits = bitsPerSm > 0 ? static_cast<int>(bitsPerSm) : 1;
        out.codec = "dsf";
        if (sampleCnt > 0) out.duration = static_cast<double>(sampleCnt) / static_cast<double>(rate);
    }
    if (metaOff >= hdrSize + 52 && metaOff + 10 <= static_cast<uint64_t>(r.size())) {
        rta::meta::native::detail::FileByteSource src(r);
        rta::meta::native::detail::TagValues tv;
        rta::meta::native::detail::Id3Out io;
        std::string id3Why;
        if (rta::meta::native::detail::parse_id3v2_tag(
                src, static_cast<long long>(metaOff), r.size() - static_cast<long long>(metaOff), tv, io, id3Why)) {
            assign_from_tag_values(tv, out);
            if (!io.firstApicDesc.empty()) out.title = sanitize_tag_text(io.firstApicDesc);
            if (io.hasCover) out.hasCover = true;
        }
    }
    out.ok = true;
    return true;
}

inline bool parse_dff_stream(const rta::meta::native::detail::ByteStreamReader& r,
                             CloudTagProbeResult& out, std::string& why) {
    unsigned char h[16]{};
    if (!r.read_at(0, h, sizeof(h))) { why = "DFF: 文件头过短"; return false; }
    if (std::memcmp(h, "FRM8", 4) != 0 || std::memcmp(h + 12, "DSD ", 4) != 0) {
        why = "DFF: 不是 FRM8/DSD";
        return false;
    }
    out.codec = "dff";
    out.bits = 1;
    long long p = 16;
    const long long fsize = r.size();
    for (int chunks = 0; chunks < 256 && p + 12 <= fsize; ++chunks) {
        unsigned char ch[12]{};
        if (!r.read_at(p, ch, sizeof(ch))) break;
        const uint64_t len = rd_be64(ch + 4);
        const long long body = p + 12;
        if (len > static_cast<uint64_t>(fsize - body)) break;
        if (std::memcmp(ch, "PROP", 4) == 0 && len >= 4 && len <= (1u << 20)) {
            unsigned char sub[4]{};
            if (r.read_at(body, sub, 4) && std::memcmp(sub, "SND ", 4) == 0) {
                long long q = body + 4;
                const long long propEnd = body + static_cast<long long>(len);
                for (int s = 0; s < 64 && q + 12 <= propEnd; ++s) {
                    unsigned char sch[12]{};
                    if (!r.read_at(q, sch, sizeof(sch))) break;
                    const uint64_t slen = rd_be64(sch + 4);
                    const long long sbody = q + 12;
                    if (slen > static_cast<uint64_t>(propEnd - sbody)) break;
                    if (std::memcmp(sch, "FS  ", 4) == 0 && slen >= 4) {
                        unsigned char b[4]{};
                        if (r.read_at(sbody, b, 4)) out.sampleRate = static_cast<int>(rd_be32(b));
                    } else if (std::memcmp(sch, "CHNL", 4) == 0 && slen >= 2) {
                        unsigned char b[2]{};
                        if (r.read_at(sbody, b, 2)) out.channels = static_cast<int>(rd_be16(b));
                    }
                    q = sbody + static_cast<long long>(slen) + (static_cast<long long>(slen) & 1LL);
                }
            }
        } else if (std::memcmp(ch, "ID3 ", 4) == 0 || std::memcmp(ch, "id3 ", 4) == 0) {
            rta::meta::native::detail::FileByteSource src(r);
            rta::meta::native::detail::TagValues tv;
            rta::meta::native::detail::Id3Out io;
            std::string id3Why;
            if (rta::meta::native::detail::parse_id3v2_tag(src, body, static_cast<long long>(len), tv, io, id3Why)) {
                assign_from_tag_values(tv, out);
                if (!io.firstApicDesc.empty()) out.title = sanitize_tag_text(io.firstApicDesc);
                if (io.hasCover) out.hasCover = true;
            }
        }
        p = body + static_cast<long long>(len) + (static_cast<long long>(len) & 1LL);
    }
    out.ok = true;
    return true;
}

inline bool parse_aiff_stream(const rta::meta::native::detail::ByteStreamReader& r,
                              CloudTagProbeResult& out, std::string& why) {
    unsigned char h[12]{};
    if (!r.read_at(0, h, sizeof(h))) { why = "AIFF: 文件头过短"; return false; }
    if (std::memcmp(h, "FORM", 4) != 0 ||
        (std::memcmp(h + 8, "AIFF", 4) != 0 && std::memcmp(h + 8, "AIFC", 4) != 0)) {
        why = "AIFF: 不是 FORM/AIFF";
        return false;
    }
    out.codec = "aiff";
    const long long fsize = r.size();
    long long p = 12;
    rta::meta::native::detail::TagValues textTv;
    bool gotId3 = false;
    for (int chunks = 0; chunks < 256 && p + 8 <= fsize; ++chunks) {
        unsigned char ch[8]{};
        if (!r.read_at(p, ch, sizeof(ch))) break;
        const long long len = static_cast<long long>(rd_be32(ch + 4));
        const long long body = p + 8;
        if (len < 0 || body + len > fsize) break;
        if (std::memcmp(ch, "COMM", 4) == 0 && len >= 18) {
            unsigned char comm[18]{};
            if (r.read_at(body, comm, sizeof(comm))) {
                const int channels = static_cast<int>(rd_be16(comm));
                const uint32_t frames = rd_be32(comm + 2);
                const int bits = static_cast<int>(rd_be16(comm + 6));
                const double sr = ieee_ext80(comm + 8);
                if (channels > 0 && sr > 0.0) {
                    out.channels = channels;
                    out.bits = bits;
                    out.sampleRate = static_cast<int>(std::llround(sr));
                    out.duration = static_cast<double>(frames) / sr;
                }
            }
        } else if (std::memcmp(ch, "NAME", 4) == 0 && len > 0 && len <= 4096) {
            std::string v(static_cast<size_t>(len), '\0');
            if (r.read_at(body, v.data(), v.size())) textTv.title = sanitize_tag_text(std::move(v));
        } else if (std::memcmp(ch, "AUTH", 4) == 0 && len > 0 && len <= 4096) {
            std::string v(static_cast<size_t>(len), '\0');
            if (r.read_at(body, v.data(), v.size())) textTv.artist = sanitize_tag_text(std::move(v));
        } else if ((std::memcmp(ch, "ID3 ", 4) == 0 || std::memcmp(ch, "id3 ", 4) == 0) && len >= 10) {
            rta::meta::native::detail::FileByteSource src(r);
            rta::meta::native::detail::TagValues tv;
            rta::meta::native::detail::Id3Out io;
            std::string id3Why;
            if (rta::meta::native::detail::parse_id3v2_tag(src, body, len, tv, io, id3Why)) {
                gotId3 = true;
                assign_from_tag_values(tv, out);
                if (!io.firstApicDesc.empty()) out.title = sanitize_tag_text(io.firstApicDesc);
                if (io.hasCover) out.hasCover = true;
            }
        }
        p = body + len + (len & 1LL);
    }
    if (!gotId3) assign_from_tag_values(textTv, out);
    else {
        if (out.title.empty()) out.title = textTv.title;
        if (out.artist.empty()) out.artist = textTv.artist;
    }
    out.ok = true;
    return true;
}

inline bool read_mp4_box_header(const rta::meta::native::detail::ByteStreamReader& r,
                                long long off, long long end, long long& boxSize, long long& hdrLen, uint32_t& type) {
    unsigned char h[8]{};
    if (off + 8 > end || !r.read_at(off, h, 8)) return false;
    uint64_t sz = rd_be32(h);
    type = rd_be32(h + 4);
    hdrLen = 8;
    if (sz == 1) {
        unsigned char ext[8]{};
        if (off + 16 > end || !r.read_at(off + 8, ext, 8)) return false;
        sz = rd_be64(ext);
        hdrLen = 16;
    } else if (sz == 0) {
        sz = static_cast<uint64_t>(end - off);
    }
    if (sz < static_cast<uint64_t>(hdrLen) || static_cast<uint64_t>(off) + sz > static_cast<uint64_t>(end)) return false;
    boxSize = static_cast<long long>(sz);
    return true;
}

inline bool parse_mp4_stream(const rta::meta::native::detail::ByteStreamReader& r,
                             const std::string& ext, CloudTagProbeResult& out, std::string& why) {
    const long long fsize = r.size();
    long long off = 0, moovOff = -1, moovEnd = -1;
    for (int boxes = 0; boxes < 256 && off + 8 <= fsize; ++boxes) {
        long long asz = 0, hdr = 0;
        uint32_t type = 0;
        if (!read_mp4_box_header(r, off, fsize, asz, hdr, type)) break;
        if (type == 0x6D6F6F76u /*moov*/) {
            moovOff = off + hdr;
            moovEnd = off + asz;
            break;
        }
        off += asz;
    }
    if (moovOff < 0) { why = "MP4: 找不到 moov 盒"; return false; }
    out.codec = (ext == ".alac") ? "alac" : "aac";

    long long ilstOff = -1, ilstEnd = -1;
    std::function<void(long long, long long, int)> walk = [&](long long p, long long end, int depth) {
        if (depth > 5) return;
        for (int n = 0; n < 256 && p + 8 <= end; ++n) {
            long long asz = 0, hdr = 0;
            uint32_t type = 0;
            if (!read_mp4_box_header(r, p, end, asz, hdr, type)) return;
            const long long childStart = p + hdr;
            const long long childEnd = p + asz;
            if (type == 0x6D766864u /*mvhd*/ && asz - hdr >= 20) {
                unsigned char vbuf[28]{};
                const size_t want = static_cast<size_t>(std::min<long long>(asz - hdr, 28));
                if (r.read_at(childStart, vbuf, want)) {
                    const int ver = vbuf[0];
                    if (ver == 0 && want >= 20) {
                        const uint32_t ts = rd_be32(vbuf + 12);
                        const uint32_t dur = rd_be32(vbuf + 16);
                        if (ts > 0 && dur > 0) out.duration = static_cast<double>(dur) / static_cast<double>(ts);
                    } else if (ver == 1 && want >= 28) {
                        const uint32_t ts = rd_be32(vbuf + 20);
                        const uint64_t dur = rd_be64(vbuf + 24);
                        if (ts > 0 && dur > 0) out.duration = static_cast<double>(dur) / static_cast<double>(ts);
                    }
                }
            } else if (type == 0x7472616Bu /*trak*/ || type == 0x6D646961u /*mdia*/ ||
                       type == 0x6D696E66u /*minf*/ || type == 0x7374626Cu /*stbl*/ ||
                       type == 0x75647461u /*udta*/) {
                walk(childStart, childEnd, depth + 1);
            } else if (type == 0x6D657461u /*meta*/ && childStart + 4 <= childEnd) {
                walk(childStart + 4, childEnd, depth + 1);
            } else if (type == 0x696C7374u /*ilst*/) {
                ilstOff = childStart;
                ilstEnd = childEnd;
            } else if (type == 0x73747364u /*stsd*/ && childStart + 16 <= childEnd) {
                unsigned char stsd[16]{};
                if (r.read_at(childStart, stsd, sizeof(stsd)) && std::memcmp(stsd + 12, "alac", 4) == 0) {
                    out.codec = "alac";
                }
            }
            p += asz;
        }
    };
    walk(moovOff, moovEnd, 0);

    if (ilstOff >= 0 && ilstEnd > ilstOff) {
        long long p = ilstOff;
        for (int n = 0; n < 256 && p + 8 <= ilstEnd; ++n) {
            long long asz = 0, hdr = 0;
            uint32_t itemType = 0;
            if (!read_mp4_box_header(r, p, ilstEnd, asz, hdr, itemType)) break;
            const long long itemStart = p + hdr;
            const long long itemEnd = p + asz;
            long long q = itemStart;
            while (q + 8 <= itemEnd) {
                long long csz = 0, chdr = 0;
                uint32_t ctype = 0;
                if (!read_mp4_box_header(r, q, itemEnd, csz, chdr, ctype)) break;
                if (ctype == 0x64617461u /*data*/ && csz - chdr > 8) {
                    if (itemType == 0x636F7672u /*covr*/) {
                        out.hasCover = true;
                    } else {
                        const long long payOff = q + chdr + 8;
                        const long long payLen = csz - chdr - 8;
                        unsigned char dh[8]{};
                        if (r.read_at(q + chdr, dh, 8) && payLen > 0 && payLen <= 65536) {
                            const uint32_t dataType = rd_be32(dh) & 0x00FFFFFFu;
                            std::vector<unsigned char> buf(static_cast<size_t>(payLen));
                            if (r.read_at(payOff, buf.data(), buf.size())) {
                                if (itemType == 0x74726B6Eu /*trkn*/ && buf.size() >= 4) {
                                    out.trackNo = static_cast<int>(rd_be16(buf.data() + 2));
                                } else if (itemType == 0x6469736Bu /*disk*/ && buf.size() >= 4) {
                                    out.discNo = static_cast<int>(rd_be16(buf.data() + 2));
                                } else if (dataType == 1) { // UTF-8
                                    std::string v = sanitize_tag_text(std::string(reinterpret_cast<const char*>(buf.data()), buf.size()));
                                    if (itemType == 0xA96E616Du /*©nam*/) out.title = v;
                                    else if (itemType == 0xA9415254u /*©ART*/) out.artist = v;
                                    else if (itemType == 0x61415254u /*aART*/) out.albumArtist = v;
                                    else if (itemType == 0xA9616C62u /*©alb*/) out.album = v;
                                    else if (itemType == 0xA9646179u /*©day*/) out.date = v;
                                    else if (itemType == 0xA967656Eu /*©gen*/) out.genre = v;
                                }
                            }
                        }
                    }
                }
                q += csz;
            }
            p += asz;
        }
    }
    out.ok = true;
    return true;
}

inline bool parse_apev2_stream(const rta::meta::native::detail::ByteStreamReader& r,
                               const std::string& ext, CloudTagProbeResult& out, std::string& why) {
    const long long sz = r.size();
    if (sz < 32) { why = "APE/WV: 文件过小"; return false; }
    unsigned char hd[32]{};
    if (r.read_at(0, hd, sizeof(hd))) {
        if (ext == ".wv" && std::memcmp(hd, "wvpk", 4) == 0) {
            out.codec = "wavpack";
            const uint32_t totalSamples = rd_le32(hd + 12);
            const uint32_t flags = rd_le32(hd + 24);
            static constexpr int kWvRates[16] = {
                6000, 8000, 9600, 11025, 12000, 16000, 22050, 24000,
                32000, 44100, 48000, 64000, 88200, 96000, 192000, 0
            };
            const int sr = kWvRates[(flags >> 23) & 0x0F];
            if (sr > 0) {
                out.sampleRate = sr;
                out.channels = (flags & 4u) ? 1 : 2;
                out.bits = static_cast<int>(((flags & 3u) + 1u) * 8u);
                if (totalSamples != 0xFFFFFFFFu && totalSamples > 0) {
                    out.duration = static_cast<double>(totalSamples) / static_cast<double>(sr);
                }
            }
        } else if (ext == ".ape" && std::memcmp(hd, "MAC ", 4) == 0) {
            out.codec = "ape";
        }
    }
    // Single tail prefetch captures both [APEv2 + optional 128B ID3v1] in 1 Range read.
    const long long tailOff = std::max<long long>(0, sz - 8192);
    unsigned char dummy = 0;
    if (sz > 8192) (void)r.read_at(tailOff, &dummy, 1);

    auto tryFooter = [&](long long footerPos) -> bool {
        unsigned char fo[32]{};
        if (footerPos < 0 || !r.read_at(footerPos, fo, sizeof(fo))) return false;
        if (std::memcmp(fo, "APETAGEX", 8) != 0) return false;
        const uint32_t tagSize = rd_le32(fo + 12);
        const uint32_t count = rd_le32(fo + 16);
        if (tagSize < 32u || tagSize > (16u << 20) || count > 10000u) return false;
        const long long itemsStart = footerPos + 32 - static_cast<long long>(tagSize);
        const long long itemsLen = static_cast<long long>(tagSize) - 32;
        if (itemsStart < 0 || itemsLen <= 0 || itemsLen > (4LL << 20)) return false;
        std::vector<unsigned char> buf(static_cast<size_t>(itemsLen));
        if (!r.read_at(itemsStart, buf.data(), buf.size())) return false;
        size_t q = 0;
        rta::meta::native::detail::TagValues tv;
        for (uint32_t i = 0; i < count && q + 8 <= buf.size(); ++i) {
            const uint32_t vlen = rd_le32(buf.data() + q);
            const uint32_t iflags = rd_le32(buf.data() + q + 4);
            q += 8;
            const size_t ks = q;
            while (q < buf.size() && buf[q] != 0) ++q;
            if (q >= buf.size()) break;
            std::string key = rta::meta::native::detail::qm_lower_ascii(
                std::string(reinterpret_cast<const char*>(buf.data() + ks), q - ks));
            ++q;
            if (vlen > buf.size() - q) break;
            const bool isBinary = (iflags & 0x6u) == 0x2u;
            if (isBinary && key.rfind("cover art", 0) == 0) {
                out.hasCover = true;
            } else if ((iflags & 0x6u) == 0) {
                std::string val = sanitize_tag_text(std::string(reinterpret_cast<const char*>(buf.data() + q), vlen));
                if (key == "title") tv.title = val;
                else if (key == "artist") tv.artist = val;
                else if (key == "album") tv.album = val;
                else if (key == "album artist" || key == "albumartist") tv.albumArtist = val;
                else if (key == "genre") tv.genre = val;
                else if (key == "year" || key == "date") tv.date = val;
                else if (key == "track") tv.track = val;
                else if (key == "disc" || key == "discnumber") tv.disc = val;
            }
            q += vlen;
        }
        assign_from_tag_values(tv, out);
        return true;
    };

    if (!tryFooter(sz - 32) && sz >= 160) (void)tryFooter(sz - 32 - 128);
    if (out.codec.empty()) out.codec = ext.size() > 1 ? ext.substr(1) : "";
    out.ok = true;
    return true;
}

inline void try_id3v1_fallback(const rta::meta::native::detail::ByteStreamReader& r, CloudTagProbeResult& out) {
    if (r.size() < 128) return;
    unsigned char b[128]{};
    if (!r.read_at(r.size() - 128, b, sizeof(b)) || std::memcmp(b, "TAG", 3) != 0) return;
    auto takeAsciiOrUtf8 = [](const unsigned char* p, size_t maxLen) -> std::string {
        size_t n = maxLen;
        while (n > 0 && (p[n - 1] == '\0' || p[n - 1] == ' ')) --n;
        std::string s(reinterpret_cast<const char*>(p), n);
        if (!rta::meta::cue_utf8_valid(s)) return {};
        return sanitize_tag_text(std::move(s));
    };
    if (out.title.empty()) out.title = takeAsciiOrUtf8(b + 3, 30);
    if (out.artist.empty()) out.artist = takeAsciiOrUtf8(b + 33, 30);
    if (out.album.empty()) out.album = takeAsciiOrUtf8(b + 63, 30);
    if (out.date.empty()) out.date = takeAsciiOrUtf8(b + 93, 4);
    if (out.trackNo <= 0 && b[125] == 0 && b[126] > 0) out.trackNo = static_cast<int>(b[126]);
}

} // namespace detail

inline bool probe_cloud_stream(const rta::meta::native::detail::ByteStreamReader& r,
                               const std::string& pathHint, CloudTagProbeResult& out) {
    out = CloudTagProbeResult();
    if (!r.ok() || r.size() <= 0) {
        out.why = "网盘流不可读";
        return false;
    }
    const std::string ext = rta::meta::native::detail::lower_ext(pathHint);
    if (ext == ".flac" || ext == ".wav" || ext == ".wave" || ext == ".mp3" || ext == ".ogg") {
        rta::meta::native::TagInfo ti;
        if (!rta::meta::native::probe_reader(r, pathHint, &ti, &out.why, false)) return false;
        out.ok = true;
        out.title = detail::sanitize_tag_text(std::move(ti.title));
        out.artist = detail::sanitize_tag_text(std::move(ti.artist));
        out.album = detail::sanitize_tag_text(std::move(ti.album));
        out.albumArtist = detail::sanitize_tag_text(std::move(ti.albumArtist));
        out.genre = detail::sanitize_tag_text(std::move(ti.genre));
        out.date = detail::sanitize_tag_text(std::move(ti.date));
        out.codec = detail::sanitize_tag_text(std::move(ti.codec));
        out.year = ti.year;
        out.trackNo = ti.trackNo;
        out.discNo = ti.discNo;
        out.sampleRate = ti.sampleRate;
        out.bits = ti.bits;
        out.channels = ti.channels;
        out.duration = ti.duration;
        out.hasCover = ti.hasCover;
        if (ext == ".mp3" && (out.album.empty() || out.title.empty() || out.artist.empty())) {
            detail::try_id3v1_fallback(r, out);
        }
    } else if (ext == ".dsf") {
        if (!detail::parse_dsf_stream(r, out, out.why)) return false;
    } else if (ext == ".dff") {
        if (!detail::parse_dff_stream(r, out, out.why)) return false;
    } else if (ext == ".aif" || ext == ".aiff") {
        if (!detail::parse_aiff_stream(r, out, out.why)) return false;
    } else if (ext == ".m4a" || ext == ".mp4" || ext == ".alac") {
        if (!detail::parse_mp4_stream(r, ext, out, out.why)) return false;
    } else if (ext == ".ape" || ext == ".wv") {
        if (!detail::parse_apev2_stream(r, ext, out, out.why)) return false;
    } else {
        out.why = "暂不支持头部探测的网盘容器";
        return false;
    }

    if (out.year <= 0 && !out.date.empty()) out.year = std::atoi(out.date.c_str());
    out.hasTags = !out.title.empty() || !out.artist.empty() || !out.album.empty() ||
                  !out.albumArtist.empty() || !out.genre.empty() || out.hasCover;
    return out.ok;
}

} // namespace rta::meta::cloud_tags
