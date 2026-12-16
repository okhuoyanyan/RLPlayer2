// SPDX-License-Identifier: GPL-3.0-or-later
#include "net/library.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "meta/cloud_tag_probe.h"
#include "platform/cloud_tag_cache.h"
#include "platform/cloud_tag_worker.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static int g_pass = 0, g_fail = 0;

static void check(bool ok, const char* msg, const std::string& detail = {}) {
    if (ok) {
        ++g_pass;
        std::printf("  [PASS] %s\n", msg);
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s%s%s\n", msg, detail.empty() ? "" : " :: ", detail.c_str());
    }
}

static void push_be16(std::vector<unsigned char>& v, uint16_t x) {
    v.push_back(static_cast<unsigned char>((x >> 8) & 0xFF));
    v.push_back(static_cast<unsigned char>(x & 0xFF));
}
static void push_be32(std::vector<unsigned char>& v, uint32_t x) {
    v.push_back(static_cast<unsigned char>((x >> 24) & 0xFF));
    v.push_back(static_cast<unsigned char>((x >> 16) & 0xFF));
    v.push_back(static_cast<unsigned char>((x >> 8) & 0xFF));
    v.push_back(static_cast<unsigned char>(x & 0xFF));
}
static void push_le16(std::vector<unsigned char>& v, uint16_t x) {
    v.push_back(static_cast<unsigned char>(x & 0xFF));
    v.push_back(static_cast<unsigned char>((x >> 8) & 0xFF));
}
static void push_le32(std::vector<unsigned char>& v, uint32_t x) {
    v.push_back(static_cast<unsigned char>(x & 0xFF));
    v.push_back(static_cast<unsigned char>((x >> 8) & 0xFF));
    v.push_back(static_cast<unsigned char>((x >> 16) & 0xFF));
    v.push_back(static_cast<unsigned char>((x >> 24) & 0xFF));
}
static void push_le64(std::vector<unsigned char>& v, uint64_t x) {
    push_le32(v, static_cast<uint32_t>(x & 0xFFFFFFFFu));
    push_le32(v, static_cast<uint32_t>(x >> 32));
}
static void push_str(std::vector<unsigned char>& v, const std::string& s) {
    v.insert(v.end(), s.begin(), s.end());
}
static void push_syncsafe(std::vector<unsigned char>& v, uint32_t x) {
    v.push_back(static_cast<unsigned char>((x >> 21) & 0x7F));
    v.push_back(static_cast<unsigned char>((x >> 14) & 0x7F));
    v.push_back(static_cast<unsigned char>((x >> 7) & 0x7F));
    v.push_back(static_cast<unsigned char>(x & 0x7F));
}

static std::vector<unsigned char> build_id3v23(const std::vector<std::pair<std::string, std::string>>& frames,
                                              bool withApic = false) {
    std::vector<unsigned char> body;
    for (const auto& [id, text] : frames) {
        push_str(body, id);
        push_syncsafe(body, static_cast<uint32_t>(1 + text.size()));
        push_be16(body, 0);
        body.push_back(3); // UTF-8 (valid ID3v2.4 parsed cleanly by tags_native)
        push_str(body, text);
    }
    if (withApic) {
        std::vector<unsigned char> apic;
        apic.push_back(0); // ISO-8859-1 text encoding
        push_str(apic, "image/jpeg");
        apic.push_back(0);
        apic.push_back(3); // front cover
        apic.push_back(0); // empty description
        apic.push_back(0xFF);
        apic.push_back(0xD8);
        apic.push_back(0xFF);
        apic.push_back(0xD9);
        push_str(body, "APIC");
        push_syncsafe(body, static_cast<uint32_t>(apic.size()));
        push_be16(body, 0);
        body.insert(body.end(), apic.begin(), apic.end());
    }
    std::vector<unsigned char> out;
    push_str(out, "ID3");
    out.push_back(4); // ID3v2.4
    out.push_back(0);
    out.push_back(0);
    push_syncsafe(out, static_cast<uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

static std::vector<unsigned char> build_flac_fixture() {
    std::vector<unsigned char> out;
    push_str(out, "fLaC");
    // STREAMINFO (type=0, 34 bytes): 44100 Hz, 2ch, 16-bit, 88200 samples (2.0s)
    out.push_back(0x00);
    out.push_back(0x00);
    out.push_back(0x00);
    out.push_back(34);
    std::vector<unsigned char> si(34, 0);
    // bytes 10..17: 20bit sr (44100=0xAC44), 3bit ch-1 (1), 5bit bps-1 (15), 36bit total samples (88200)
    const uint64_t packed = (static_cast<uint64_t>(44100) << 44) |
                            (static_cast<uint64_t>(1) << 41) |
                            (static_cast<uint64_t>(15) << 36) |
                            88200ULL;
    for (int i = 0; i < 8; ++i) si[10 + i] = static_cast<unsigned char>((packed >> ((7 - i) * 8)) & 0xFF);
    out.insert(out.end(), si.begin(), si.end());

    // VORBIS_COMMENT (type=4)
    std::vector<unsigned char> vc;
    push_le32(vc, 3);
    push_str(vc, "RTA");
    std::vector<std::string> kvs = {
        "TITLE=鳥の詩",
        "ARTIST=Lia",
        "ALBUM=AIR Original SoundTrack",
        "ALBUMARTIST=Key Sounds Label",
        "DATE=2002-09-27",
        "TRACKNUMBER=01",
        "DISCNUMBER=1",
        "GENRE=Soundtrack"
    };
    push_le32(vc, static_cast<uint32_t>(kvs.size()));
    for (const auto& kv : kvs) {
        push_le32(vc, static_cast<uint32_t>(kv.size()));
        push_str(vc, kv);
    }
    out.push_back(0x04);
    out.push_back(static_cast<unsigned char>((vc.size() >> 16) & 0xFF));
    out.push_back(static_cast<unsigned char>((vc.size() >> 8) & 0xFF));
    out.push_back(static_cast<unsigned char>(vc.size() & 0xFF));
    out.insert(out.end(), vc.begin(), vc.end());

    // PICTURE (type=6, last block)
    std::vector<unsigned char> pic;
    push_be32(pic, 3);
    push_be32(pic, 10);
    push_str(pic, "image/jpeg");
    push_be32(pic, 0);
    push_be32(pic, 0); push_be32(pic, 0); push_be32(pic, 0); push_be32(pic, 0);
    push_be32(pic, 4);
    pic.push_back(0xFF); pic.push_back(0xD8); pic.push_back(0xFF); pic.push_back(0xD9);
    out.push_back(0x86);
    out.push_back(static_cast<unsigned char>((pic.size() >> 16) & 0xFF));
    out.push_back(static_cast<unsigned char>((pic.size() >> 8) & 0xFF));
    out.push_back(static_cast<unsigned char>(pic.size() & 0xFF));
    out.insert(out.end(), pic.begin(), pic.end());
    out.resize(out.size() + 4096, 0);
    return out;
}

static std::vector<unsigned char> build_huge_wav_tail_tags_fixture() {
    // 400 KB WAV: fmt(16) + 390 KB zero PCM data + LIST/INFO (corrupted ???) + id3 (intact UTF-8 + APIC).
    std::vector<unsigned char> fmt(16, 0);
    push_le16(fmt, 1); // Wait: overwrite first 16 -> clearer to construct clean:
    fmt.clear();
    push_le16(fmt, 1);          // PCM
    push_le16(fmt, 2);          // 2ch
    push_le32(fmt, 44100);      // sr
    push_le32(fmt, 176400);     // byte rate
    push_le16(fmt, 4);          // block align
    push_le16(fmt, 16);         // bits

    const uint32_t pcmBytes = 390u * 1024u;

    // Damaged LIST/INFO chunk with literal '???' placeholders (mirroring real Windows CP/Latin1 damage)
    std::vector<unsigned char> infoBody;
    push_str(infoBody, "INFO");
    auto addInfoItem = [&](const char* id, const std::string& val) {
        push_str(infoBody, id);
        push_le32(infoBody, static_cast<uint32_t>(val.size() + 1));
        push_str(infoBody, val);
        infoBody.push_back(0);
        if ((val.size() + 1) & 1u) infoBody.push_back(0);
    };
    addInfoItem("INAM", "??? -snow amber- (Remix)");
    addInfoItem("IART", "Aether");
    addInfoItem("IPRD", "Tail Wav Album (?""??)");

    std::vector<unsigned char> id3 = build_id3v23({
        {"TIT2", "雪琥珀 -snow amber- (Remix)"},
        {"TPE1", "Aether"},
        {"TALB", "Tail Wav Album (深冬)"},
        {"TYER", "2023"},
        {"TRCK", "3/10"}
    }, true);

    std::vector<unsigned char> waveBody;
    push_str(waveBody, "WAVE");
    push_str(waveBody, "fmt "); push_le32(waveBody, static_cast<uint32_t>(fmt.size()));
    waveBody.insert(waveBody.end(), fmt.begin(), fmt.end());
    push_str(waveBody, "data"); push_le32(waveBody, pcmBytes);
    waveBody.resize(waveBody.size() + pcmBytes, 0);
    push_str(waveBody, "LIST"); push_le32(waveBody, static_cast<uint32_t>(infoBody.size()));
    waveBody.insert(waveBody.end(), infoBody.begin(), infoBody.end());
    if (infoBody.size() & 1u) waveBody.push_back(0);
    push_str(waveBody, "id3 "); push_le32(waveBody, static_cast<uint32_t>(id3.size()));
    waveBody.insert(waveBody.end(), id3.begin(), id3.end());
    if (id3.size() & 1u) waveBody.push_back(0);

    std::vector<unsigned char> out;
    push_str(out, "RIFF");
    push_le32(out, static_cast<uint32_t>(waveBody.size()));
    out.insert(out.end(), waveBody.begin(), waveBody.end());
    return out;
}

static std::vector<unsigned char> build_dsf_fixture() {
    const uint64_t fmtOff = 28;
    const uint64_t fmtSize = 52;
    const uint64_t dataOff = fmtOff + fmtSize;
    const uint64_t dataLen = 200u * 1024u;
    const uint64_t metaOff = dataOff + dataLen;
    std::vector<unsigned char> id3 = build_id3v23({
        {"TIT2", "DSD Night"},
        {"TPE1", "Suara"},
        {"TALB", "DSF SACD Anthology"},
        {"TRCK", "2"}
    }, true);
    const uint64_t totalSize = metaOff + id3.size();

    std::vector<unsigned char> out;
    push_str(out, "DSD ");
    push_le64(out, 28);
    push_le64(out, totalSize);
    push_le64(out, metaOff);

    push_str(out, "fmt ");
    push_le64(out, fmtSize);
    push_le32(out, 1);       // version
    push_le32(out, 0);       // format id (DSD raw)
    push_le32(out, 2);       // channel type stereo
    push_le32(out, 2);       // channels
    push_le32(out, 2822400); // DSD64
    push_le32(out, 1);       // 1 bit
    push_le64(out, 2822400ULL * 3ULL); // 3.0s
    push_le32(out, 4096);
    push_le32(out, 0);

    push_str(out, "data");
    push_le64(out, dataLen);
    out.resize(static_cast<size_t>(metaOff), 0);
    out.insert(out.end(), id3.begin(), id3.end());
    return out;
}

static std::vector<unsigned char> build_m4a_tail_moov_fixture() {
    auto box = [](const char* fourcc, const std::vector<unsigned char>& payload) {
        std::vector<unsigned char> b;
        push_be32(b, static_cast<uint32_t>(8 + payload.size()));
        push_str(b, fourcc);
        b.insert(b.end(), payload.begin(), payload.end());
        return b;
    };
    auto dataItem = [&](const char* itemFourcc, uint32_t dataType, const std::vector<unsigned char>& valBytes) {
        std::vector<unsigned char> d;
        push_be32(d, dataType);
        push_be32(d, 0);
        d.insert(d.end(), valBytes.begin(), valBytes.end());
        return box(itemFourcc, box("data", d));
    };
    auto strBytes = [](const std::string& s) {
        return std::vector<unsigned char>(s.begin(), s.end());
    };
    std::vector<unsigned char> trknBytes = {0, 0, 0, 5, 0, 12, 0, 0};

    std::vector<unsigned char> ilstPayload;
    for (auto& p : {
        dataItem("\xA9" "nam", 1, strBytes("M4A Tail Track")),
        dataItem("\xA9" "ART", 1, strBytes("EGOIST")),
        dataItem("aART", 1, strBytes("EGOIST")),
        dataItem("\xA9" "alb", 1, strBytes("Extra Terrestrial Biological Entities")),
        dataItem("\xA9" "day", 1, strBytes("2012")),
        dataItem("trkn", 0, trknBytes),
        dataItem("covr", 13, std::vector<unsigned char>(2048, 0xAB))
    }) {
        ilstPayload.insert(ilstPayload.end(), p.begin(), p.end());
    }
    auto ilst = box("ilst", ilstPayload);
    std::vector<unsigned char> metaPayload = {0, 0, 0, 0};
    metaPayload.insert(metaPayload.end(), ilst.begin(), ilst.end());
    auto udta = box("udta", box("meta", metaPayload));

    std::vector<unsigned char> mvhdPayload(100, 0);
    // offset 12: timescale = 1000, offset 16: duration = 215000 (215s)
    mvhdPayload[12] = 0x00; mvhdPayload[13] = 0x00; mvhdPayload[14] = 0x03; mvhdPayload[15] = 0xE8;
    mvhdPayload[16] = 0x00; mvhdPayload[17] = 0x03; mvhdPayload[18] = 0x47; mvhdPayload[19] = 0xD8;
    std::vector<unsigned char> moovPayload = box("mvhd", mvhdPayload);
    moovPayload.insert(moovPayload.end(), udta.begin(), udta.end());

    std::vector<unsigned char> out = box("ftyp", {'M', '4', 'A', ' ', 0, 0, 0, 0});
    auto mdat = box("mdat", std::vector<unsigned char>(250u * 1024u, 0));
    out.insert(out.end(), mdat.begin(), mdat.end());
    auto moov = box("moov", moovPayload);
    out.insert(out.end(), moov.begin(), moov.end());
    return out;
}

static std::vector<unsigned char> build_wv_apev2_fixture() {
    std::vector<unsigned char> out;
    // 32-byte wvpk header + padding
    push_str(out, "wvpk");
    push_le32(out, 1024);
    push_le16(out, 0x0410);
    push_le16(out, 0);
    push_le32(out, 44100u * 10u); // 10s
    push_le32(out, 0);
    push_le32(out, 44100);
    // flags: srIdx=9 (44100) at bits 23..26, 2ch (bit 2 = 0), 24-bit ((flags&3)=2 -> 24)
    push_le32(out, (9u << 23) | 2u);
    push_le32(out, 0);
    out.resize(150u * 1024u, 0);

    std::vector<unsigned char> items;
    auto addApeItem = [&](const std::string& key, const std::string& val, uint32_t flags = 0) {
        push_le32(items, static_cast<uint32_t>(val.size()));
        push_le32(items, flags);
        push_str(items, key);
        items.push_back(0);
        push_str(items, val);
    };
    addApeItem("Title", "WavPack Track");
    addApeItem("Artist", "Kotoko");
    addApeItem("Album", "Glass Slipper");
    addApeItem("Track", "4");
    addApeItem("Year", "2006");
    addApeItem("Cover Art (Front)", std::string("front.jpg\0\xFF\xD8", 12), 0x2u);

    const uint32_t tagSize = static_cast<uint32_t>(items.size() + 32);
    out.insert(out.end(), items.begin(), items.end());
    push_str(out, "APETAGEX");
    push_le32(out, 2000);
    push_le32(out, tagSize);
    push_le32(out, 6);
    push_le32(out, 0);
    push_le64(out, 0);
    return out;
}

static std::string describe_probe(const rta::meta::cloud_tags::CloudTagProbeResult& r, size_t reqs, long long dl) {
    char buf[512];
    std::snprintf(buf, sizeof(buf),
                  "ok=%d reqs=%zu dl=%lld sr=%d bits=%d ch=%d dur=%.2f trk=%d yr=%d cov=%d alb=[%s] ttl=[%s] art=[%s] why=[%s]",
                  r.ok ? 1 : 0, reqs, dl, r.sampleRate, r.bits, r.channels, r.duration, r.trackNo, r.year,
                  r.hasCover ? 1 : 0, r.album.c_str(), r.title.c_str(), r.artist.c_str(), r.why.c_str());
    return buf;
}

static rta::meta::cloud_tags::CloudTagProbeResult run_mock_cloud_probe(
    const std::vector<unsigned char>& blob, const std::string& name, size_t& outRequests, long long& outBytes) {
    rta::meta::cloud_tags::CloudBufferedStreamReader reader(
        static_cast<long long>(blob.size()),
        [&](long long off, size_t want, std::vector<unsigned char>& out, std::string*) -> bool {
            if (off < 0 || off >= static_cast<long long>(blob.size())) return false;
            const size_t avail = static_cast<size_t>(std::min<long long>(
                static_cast<long long>(want), static_cast<long long>(blob.size()) - off));
            out.assign(blob.begin() + off, blob.begin() + off + static_cast<ptrdiff_t>(avail));
            return !out.empty();
        },
        16, 65536, 65536);
    rta::meta::cloud_tags::CloudTagProbeResult res;
    rta::meta::cloud_tags::probe_cloud_stream(reader, name, res);
    outRequests = reader.requests();
    outBytes = reader.bytesDownloaded();
    return res;
}

static void test_container_probes() {
    std::printf("\n== [1] Layer 1 CloudBufferedStreamReader Container Probes ==\n");
    {
        size_t reqs = 0; long long dl = 0;
        const auto res = run_mock_cloud_probe(build_flac_fixture(), "ROON/Mix/song.flac", reqs, dl);
        check(res.ok && res.album == "AIR Original SoundTrack" && res.title == "鳥の詩" &&
              res.artist == "Lia" && res.albumArtist == "Key Sounds Label" &&
              res.year == 2002 && res.trackNo == 1 && res.hasCover &&
              res.sampleRate == 44100 && res.bits == 16 && res.channels == 2 && reqs == 1,
              "FLAC header Vorbis + Picture parsed in 1 Range request", describe_probe(res, reqs, dl));
    }
    {
        size_t reqs = 0; long long dl = 0;
        const auto wav = build_huge_wav_tail_tags_fixture();
        const auto res = run_mock_cloud_probe(wav, "ROON/Mix/wav.wav", reqs, dl);
        check(res.ok && res.album == "Tail Wav Album (深冬)" && res.title == "雪琥珀 -snow amber- (Remix)" &&
              res.artist == "Aether" && res.hasCover && res.sampleRate == 44100 && res.bits == 16 &&
              reqs == 2 && dl < 140000 && dl < static_cast<long long>(wav.size() / 2),
              "400KB WAV tail LIST/INFO+id3 skipped PCM in 2 Range requests and repaired ??? from id3",
              describe_probe(res, reqs, dl));
    }
    {
        size_t reqs = 0; long long dl = 0;
        const auto res = run_mock_cloud_probe(build_dsf_fixture(), "ROON/DSD/night.dsf", reqs, dl);
        check(res.ok && res.album == "DSF SACD Anthology" && res.title == "DSD Night" &&
              res.artist == "Suara" && res.trackNo == 2 && res.hasCover &&
              res.sampleRate == 2822400 && res.bits == 1 && reqs == 2,
              "DSF tail ID3v2 + DSD64 params parsed in 2 Range requests", describe_probe(res, reqs, dl));
    }
    {
        size_t reqs = 0; long long dl = 0;
        const auto m4a = build_m4a_tail_moov_fixture();
        const auto res = run_mock_cloud_probe(m4a, "ROON/Mix/egoist.m4a", reqs, dl);
        check(res.ok && res.album == "Extra Terrestrial Biological Entities" &&
              res.title == "M4A Tail Track" && res.artist == "EGOIST" && res.trackNo == 5 &&
              res.year == 2012 && res.hasCover && res.duration > 214.0 &&
              reqs <= 3 && dl < 140000,
              "M4A tail moov/ilst skipped 250KB mdat in <=3 Range requests without downloading covr image",
              describe_probe(res, reqs, dl));
    }
    {
        size_t reqs = 0; long long dl = 0;
        const auto res = run_mock_cloud_probe(build_wv_apev2_fixture(), "ROON/Mix/glass.wv", reqs, dl);
        check(res.ok && res.album == "Glass Slipper" && res.title == "WavPack Track" &&
              res.artist == "Kotoko" && res.trackNo == 4 && res.year == 2006 &&
              res.hasCover && res.sampleRate == 44100 && res.bits == 24 && reqs == 2,
              "WavPack tail APEv2 parsed in 2 Range requests", describe_probe(res, reqs, dl));
    }
}

static void test_cache_heuristic_promotion_and_precedence() {
    std::printf("\n== [2] Cache Persistence, Mixed Heuristics, Spot-Check Promotion & Precedence ==\n");
    const fs::path work = fs::temp_directory_path() / "rta_test_cloud_tag_cache";
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work, ec);
    const fs::path cacheFile = work / "cloud-tag-cache.json";

    std::vector<rta::platform::CloudTrackInput> rows;
    for (int i = 1; i <= 15; ++i) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "Artist%d - Track%d.flac", i, i);
        rows.push_back({"acc1", std::string("rlcloud://acc1/ROON/# ROON MUSIC/") + buf,
                        std::string("ROON/# ROON MUSIC/") + buf, buf, 10000 + i, ""});
    }
    for (int i = 1; i <= 10; ++i) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%02d. Opening %d.wav", i, i);
        rows.push_back({"acc1", std::string("rlcloud://acc1/ROON/Clean OST/") + buf,
                        std::string("ROON/Clean OST/") + buf, buf, 20000 + i, ""});
    }
    for (int i = 1; i <= 8; ++i) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%02d. Track %d.flac", i, i);
        rows.push_back({"acc1", std::string("rlcloud://acc1/ROON/HiddenMix/") + buf,
                        std::string("ROON/HiddenMix/") + buf, buf, 30000 + i, ""});
    }

    {
        rta::platform::CloudTagCache cache(cacheFile);
        auto plan = cache.analyzeDirectories(rows);
        check(plan.mixedDirs.at(rta::platform::CloudTagCache::dirKey("acc1", "ROON/# ROON MUSIC")) == true,
              "Heuristic flagged # ROON MUSIC as mixed");
        check(plan.mixedDirs.at(rta::platform::CloudTagCache::dirKey("acc1", "ROON/Clean OST")) == false,
              "Heuristic preserved organized numbered Clean OST as single album");
        check(plan.mixedDirs.at(rta::platform::CloudTagCache::dirKey("acc1", "ROON/HiddenMix")) == false &&
              plan.tier1MixedProbes.size() == 15 && plan.tier2SpotProbes.size() == 6,
              "Scheduled 15 mixed tracks + 3 spot samples each for Clean OST and HiddenMix");

        // Simulate Tier 2 spot checks finding 2 distinct ALBUM tags inside HiddenMix!
        rta::meta::cloud_tags::CloudTagProbeResult rA, rB;
        rA.ok = true; rA.title = "T1"; rA.artist = "Art1"; rA.album = "Hidden Album Alpha";
        rB.ok = true; rB.title = "T2"; rB.artist = "Art2"; rB.album = "Hidden Album Beta";
        cache.recordLayer1Success(rows[25], rA); // HiddenMix #1
        cache.recordLayer1Success(rows[29], rB); // HiddenMix #5
        plan = cache.analyzeDirectories(rows);
        check(plan.mixedDirs.at(rta::platform::CloudTagCache::dirKey("acc1", "ROON/HiddenMix")) == true &&
              plan.promotedDirs.at(rta::platform::CloudTagCache::dirKey("acc1", "ROON/HiddenMix")) == true &&
              plan.tier1MixedProbes.size() == 15 + 6,
              "Spot-check >=2 distinct ALBUM tags auto-promoted HiddenMix and queued remaining 6 tracks");

        // Record Layer 1 empty header + Layer 2 online result on mixed vs clean track
        rta::meta::cloud_tags::CloudTagProbeResult rEmpty;
        rEmpty.ok = true; rEmpty.title = "Re-sublimity"; rEmpty.artist = "KOTOKO";
        cache.recordLayer1Success(rows[0], rEmpty);
        cache.recordLayer2Result(rows[0], true, "Re-sublimity", "KOTOKO", "Short Circuit", "KOTOKO",
                                 "J-Pop", "2003", 2003, 1, 1, "netease", 0.96);

        rta::meta::cloud_tags::CloudTagProbeResult rOstEmpty;
        rOstEmpty.ok = true;
        cache.recordLayer1Success(rows[15], rOstEmpty);
        // Even if an online entry somehow existed, Clean OST (dirMixed=false) MUST reject Layer 2 classification!
        cache.recordLayer2Result(rows[15], true, "Track", "Art", "Wrong Split", "", "", "", 0, 0, 0, "qq", 0.9);
        cache.setUserOverride(rows[1], "User Fixed Album");
        cache.flushIfDirty(true);
    }

    // Reopen fresh instance from disk & verify persistence + size invalidation + precedence
    {
        rta::platform::CloudTagCache reloaded(cacheFile);
        rta::platform::CloudResolvedMetadata mMixed, mClean, mUser, mStaleSize;
        check(reloaded.resolve("acc1", rows[0].relative, rows[0].bytes, "", true, mMixed) &&
              mMixed.hasTaggedAlbum && mMixed.album == "Short Circuit" && mMixed.albumSource == "online",
              "Layer 2 persisted online classification applied inside mixed directory");
        check(reloaded.resolve("acc1", rows[15].relative, rows[15].bytes, "", false, mClean) &&
              !mClean.hasTaggedAlbum && mClean.albumSource.empty(),
              "Clean organized non-mixed directory ignores Layer 2 online split");
        check(reloaded.resolve("acc1", rows[1].relative, rows[1].bytes, "", true, mUser) &&
              mUser.hasTaggedAlbum && mUser.album == "User Fixed Album" && mUser.albumSource == "user",
              "User override beats embedded/online classification");
        check(!reloaded.resolve("acc1", rows[0].relative, rows[0].bytes + 1, "", true, mStaleSize),
              "Exact file size change invalidates stale cached entry");
    }

    fs::remove_all(work, ec);
}

static void test_layer2_gates_and_library_reclass() {
    std::printf("\n== [3] Layer 2 Safety Gate & Library Live Re-classification ==\n");
    {
        rta::platform::CloudTagCache::Entry e;
        e.probed = true;
        e.duration = 210.0;
        const auto qOk = rta::platform::evaluate_layer2_query_eligibility(e, "KOTOKO - Re-sublimity.flac");
        check(qOk.eligible && qOk.artist == "KOTOKO" && qOk.title == "Re-sublimity" && qOk.durationSec == 210,
              "Layer 2 accepts loose track with trustworthy Artist - Title filename");

        const auto qNoArt = rta::platform::evaluate_layer2_query_eligibility(e, "01. Opening.wav");
        check(!qNoArt.eligible, "Layer 2 rejects track without artist");

        e.artist = "未知艺人";
        e.title = "Track 01";
        const auto qPlaceholder = rta::platform::evaluate_layer2_query_eligibility(e, "未知艺人 - Track 01.wav");
        check(!qPlaceholder.eligible, "Layer 2 rejects placeholder artist");

        rta::meta::Candidate good, wrongDur;
        good.title = "Re-sublimity"; good.artist = "KOTOKO"; good.album = "Short Circuit";
        good.durationMs = 211000; good.source = "netease";
        wrongDur = good; wrongDur.album = "Short Circuit (Live)"; wrongDur.durationMs = 260000;
        const auto decGood = rta::platform::evaluate_layer2_online_candidates({good}, qOk);
        const auto decBadDur = rta::platform::evaluate_layer2_online_candidates({wrongDur}, qOk);
        check(decGood.matched && decGood.best.album == "Short Circuit",
              "Layer 2 adopts high-confidence duration-consistent album match");
        check(!decBadDur.matched, "Layer 2 rejects candidate with >3s duration mismatch");
    }

    // Verify Library::replaceCloudTracks splits # ROON MUSIC from 1 album -> 3 distinct albums
    {
        rta::net::Library& lib = rta::net::Library::instance();
        const auto epoch = lib.cloudViewEpoch();
        auto makeTrack = [](const std::string& name, const std::string& album, bool tagged) {
            rta::net::LibTrack t;
            t.path = "rlcloud://acc1/ROON/# ROON MUSIC/" + name;
            t.origin = {"cloud", "acc1", "Baidu", "BaiduNetdisk"};
            t.title = name;
            t.artist = "Art";
            t.album = album;
            t.albumFromDir = !tagged;
            t.albumIdentitySource = tagged ? rta::net::LibAlbumIdentitySource::Tagged
                                           : rta::net::LibAlbumIdentitySource::DirectoryInferred;
            t.duration = 180.0;
            return t;
        };
        std::vector<rta::net::LibTrack> before = {
            makeTrack("a1.flac", "# ROON MUSIC", false),
            makeTrack("a2.flac", "# ROON MUSIC", false),
            makeTrack("b1.flac", "# ROON MUSIC", false),
            makeTrack("c1.flac", "# ROON MUSIC", false),
        };
        check(lib.replaceCloudTracks(std::move(before), epoch) && lib.albums().size() == 1,
              "Before header probing: 4 loose tracks collapse into 1 folder album");

        std::vector<rta::net::LibTrack> after = {
            makeTrack("a1.flac", "Album Alpha", true),
            makeTrack("a2.flac", "Album Alpha", true),
            makeTrack("b1.flac", "Album Beta", true),
            makeTrack("c1.flac", "Album Gamma", true),
        };
        check(lib.replaceCloudTracks(std::move(after), epoch) && lib.albums().size() == 3,
              "After header/online classification: live re-classification expands 1 -> 3 albums");
    }
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("== Cloud Tag Probe + Local Two-Layer Cache Tests ==\n");
    test_container_probes();
    test_cache_heuristic_promotion_and_precedence();
    test_layer2_gates_and_library_reclass();
    std::printf("\nResult: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
