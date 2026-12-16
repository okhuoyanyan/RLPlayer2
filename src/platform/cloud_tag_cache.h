// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "meta/cloud_path_identity.h"
#include "meta/cloud_tag_probe.h"
#include "platform/cloud_library.h"
#include "platform/fs.h"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rta::platform {

struct CloudTrackInput {
    std::string accountId;
    std::string uri;
    std::string relative;
    std::string name;
    long long bytes = 0;
    std::string modified;
};

struct CloudResolvedMetadata {
    bool hasEntry = false;
    bool hasTaggedAlbum = false;
    std::string albumSource; // "user" | "header_tag" | "online" | ""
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

struct CloudDirectoryAnalysis {
    std::unordered_map<std::string, bool> mixedDirs;      // key: accountId + '\n' + dirPath
    std::unordered_map<std::string, bool> promotedDirs;   // promoted by >=2 embedded ALBUM tags
    std::vector<CloudTrackInput> tier1MixedProbes;        // priority 1: all unprobed in mixed dirs
    std::vector<CloudTrackInput> tier2SpotProbes;         // priority 2: up to 3 samples in other >=2-track dirs
    std::vector<CloudTrackInput> layer2OnlineCandidates;  // priority 2.5: untagged in confirmed mixed dirs
    std::vector<CloudTrackInput> tier3BackfillProbes;     // priority 3: remaining tracks (specs/title/cover)
    size_t mixedDirCount = 0;
    size_t promotedDirCount = 0;
};

struct CloudTagCacheStats {
    size_t totalEntries = 0;
    size_t layer1Probed = 0;
    size_t layer1WithAlbum = 0;
    size_t layer1Errors = 0;
    size_t layer2Attempted = 0;
    size_t layer2Matched = 0;
    size_t userOverrides = 0;
};

class CloudTagCache {
public:
    struct Entry {
        std::string accountId;
        std::string rel;
        long long bytes = 0;
        std::string modified;

        // Layer 1: embedded container headers
        bool probed = false;        // container opened cleanly (false if failed/error or not yet probed)
        std::string probeStatus;    // "header_tag" | "header_empty" | "error" | ""
        std::string lastError;
        int errorCount = 0;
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

        // Layer 2: local online match classification cache (only applied in mixed dirs)
        bool layer2Attempted = false;
        std::string onlineTitle;
        std::string onlineArtist;
        std::string onlineAlbum;
        std::string onlineAlbumArtist;
        std::string onlineDate;
        std::string onlineGenre;
        std::string onlineSource;
        double onlineScore = 0.0;
        int onlineYear = 0;
        int onlineTrackNo = 0;
        int onlineDiscNo = 0;

        // Layer 0 (highest precedence): user manual override
        std::string userTitle;
        std::string userArtist;
        std::string userAlbum;
        std::string userAlbumArtist;
        std::string userGenre;
        int userYear = 0;
        int userTrackNo = 0;
        int userDiscNo = 0;

        long long updatedAt = 0;
    };

    static CloudTagCache& instance() {
        static CloudTagCache cache(defaultStoragePath());
        return cache;
    }

    explicit CloudTagCache(std::filesystem::path storagePath = {})
        : path_(storagePath.empty() ? defaultStoragePath() : std::move(storagePath)) {
        loadLocked();
    }

    static std::filesystem::path defaultStoragePath() {
        wchar_t buf[32768]{};
        const DWORD n = GetEnvironmentVariableW(L"RLPLAYER_CLOUD_TAG_CACHE_FILE", buf, static_cast<DWORD>(std::size(buf)));
        if (n > 0 && n < std::size(buf)) return std::filesystem::path(std::wstring(buf, n));
        const auto data = cloud_library::dataDirectory();
        return data.empty() ? std::filesystem::path() : (data / L"cloud-tag-cache.json");
    }

    static std::string normalizeRelative(std::string rel) {
        if (rel.rfind("@local/", 0) == 0) {
            const auto pos = rel.find('/', 7);
            rel = (pos == std::string::npos) ? std::string() : rel.substr(pos + 1);
        }
        while (!rel.empty() && rel.front() == '/') rel.erase(0, 1);
        return rel;
    }

    static std::string parentDir(std::string rel) {
        rel = normalizeRelative(std::move(rel));
        const auto slash = rel.rfind('/');
        return slash == std::string::npos ? std::string() : rel.substr(0, slash);
    }

    static std::string dirKey(const std::string& accountId, const std::string& dirPath) {
        return accountId + '\n' + dirPath;
    }

    static std::string entryKey(const std::string& accountId, const std::string& rel) {
        return accountId + '\n' + normalizeRelative(rel);
    }

    static bool isUsableAlbumTag(const std::string& album) {
        const std::string trimmed = rta::meta::cloud_path::detail::trim(album);
        if (trimmed.empty()) return false;
        if (rta::meta::native::detail::tag_is_corrupt(trimmed)) return false;
        const std::string low = rta::meta::native::detail::qm_lower_ascii(trimmed);
        if (low == "未知专辑" || low == "unknown album" || low == "unknown" || low == "<unknown>") return false;
        int disc = 0;
        if (rta::meta::cloud_path::detail::parse_disc_folder(trimmed, disc)) return false;
        return true;
    }

    static std::string canonicalAlbumKey(const std::string& album) {
        std::string s = rta::meta::native::detail::qm_lower_ascii(rta::meta::cloud_path::detail::trim(album));
        std::string out;
        out.reserve(s.size());
        bool prevSpace = true;
        for (unsigned char c : s) {
            if (c <= ' ') {
                if (!prevSpace) { out.push_back(' '); prevSpace = true; }
            } else {
                out.push_back(static_cast<char>(c));
                prevSpace = false;
            }
        }
        if (!out.empty() && out.back() == ' ') out.pop_back();
        return out;
    }

    static bool supportsHeaderProbe(const std::string& filenameOrRel) {
        const std::string ext = rta::meta::native::detail::lower_ext(filenameOrRel);
        return ext == ".flac" || ext == ".wav" || ext == ".wave" || ext == ".mp3" || ext == ".ogg" ||
               ext == ".dsf" || ext == ".dff" || ext == ".aif" || ext == ".aiff" ||
               ext == ".m4a" || ext == ".mp4" || ext == ".alac" || ext == ".ape" || ext == ".wv";
    }

    static bool isGenericCatchallDirName(const std::string& leafDir) {
        const std::string t = rta::meta::native::detail::qm_lower_ascii(rta::meta::cloud_path::detail::trim(leafDir));
        if (t.empty()) return true;
        static const char* const kGeneric[] = {
            "music", "# roon music", "roon music", "tracks", "songs", "singles", "single",
            "single tracks", "lossless", "flac", "wav", "mp3", "dsd", "misc", "other",
            "unsorted", "downloads", "download", "new", "temp", "fav", "favorites",
            "collection", "collections", "mix", "random", "all"
        };
        for (const char* name : kGeneric) {
            if (t == name) return true;
        }
        bool hasWordChar = false;
        for (unsigned char c : t) {
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80) {
                hasWordChar = true;
                break;
            }
        }
        return !hasWordChar;
    }

    static bool isHeuristicMixedDir(const std::string& leafDir, const std::vector<std::string>& filenames) {
        const size_t n = filenames.size();
        if (n < 2) return false;
        const bool genericName = isGenericCatchallDirName(leafDir);
        if (genericName && n >= 6) return true;
        size_t numberedCount = 0;
        size_t dashCount = 0;
        std::unordered_set<std::string> leadArtists;
        for (const auto& name : filenames) {
            std::string stem = name;
            const auto dot = stem.rfind('.');
            if (dot != std::string::npos && dot > 0) stem.resize(dot);
            stem = rta::meta::cloud_path::detail::trim(stem);
            if (hasTrackPrefix(stem)) ++numberedCount;
            const auto dashPos = findDashSeparator(stem);
            if (dashPos != std::string::npos && dashPos > 0) {
                ++dashCount;
                std::string artistPrefix = rta::meta::native::detail::qm_lower_ascii(
                    rta::meta::cloud_path::detail::trim(stem.substr(0, dashPos)));
                if (!artistPrefix.empty() && !hasDigitsOnly(artistPrefix)) {
                    leadArtists.insert(std::move(artistPrefix));
                }
            }
        }
        if (n >= 12 && dashCount * 100 >= n * 50 && numberedCount * 100 < n * 65) return true;
        if (n >= 20 && numberedCount * 100 < n * 20 && leadArtists.size() >= 5) return true;
        if (n >= 60 && numberedCount * 100 < n * 10) return true;
        return false;
    }

    bool resolve(const std::string& accountId, const std::string& relative, long long bytes,
                 const std::string& modified, bool dirMixed, CloudResolvedMetadata& out) const {
        out = CloudResolvedMetadata();
        const std::string key = entryKey(accountId, relative);
        std::lock_guard<std::mutex> lock(mu_);
        const auto it = entries_.find(key);
        if (it == entries_.end() || !matchesFile(it->second, bytes, modified)) return false;
        const Entry& e = it->second;
        out.hasEntry = true;

        // Technical properties + embedded cover from Layer 1 container header.
        if (e.probed) {
            out.sampleRate = e.sampleRate;
            out.bits = e.bits;
            out.channels = e.channels;
            out.duration = e.duration;
            out.codec = e.codec;
            out.hasCover = e.hasCover;
            out.title = e.title;
            out.artist = e.artist;
            out.albumArtist = e.albumArtist;
            out.genre = e.genre;
            out.date = e.date;
            out.year = e.year;
            out.trackNo = e.trackNo;
            out.discNo = e.discNo;
            if (isUsableAlbumTag(e.album)) {
                out.album = e.album;
                out.hasTaggedAlbum = true;
                out.albumSource = "header_tag";
            }
        }

        // Layer 2: only fill/classify from online cache inside confirmed mixed dirs when Layer 1 lacked album.
        if (dirMixed && !out.hasTaggedAlbum && isUsableAlbumTag(e.onlineAlbum)) {
            out.album = e.onlineAlbum;
            out.hasTaggedAlbum = true;
            out.albumSource = "online";
            if (out.title.empty() && !e.onlineTitle.empty()) out.title = e.onlineTitle;
            if (out.artist.empty() && !e.onlineArtist.empty()) out.artist = e.onlineArtist;
            if (out.albumArtist.empty() && !e.onlineAlbumArtist.empty()) out.albumArtist = e.onlineAlbumArtist;
            if (out.genre.empty() && !e.onlineGenre.empty()) out.genre = e.onlineGenre;
            if (out.date.empty() && !e.onlineDate.empty()) out.date = e.onlineDate;
            if (out.year <= 0 && e.onlineYear > 0) out.year = e.onlineYear;
            if (out.trackNo <= 0 && e.onlineTrackNo > 0) out.trackNo = e.onlineTrackNo;
            if (out.discNo <= 0 && e.onlineDiscNo > 0) out.discNo = e.onlineDiscNo;
        }

        // Priority 1: explicit user overrides (highest precedence).
        if (!e.userTitle.empty()) out.title = e.userTitle;
        if (!e.userArtist.empty()) out.artist = e.userArtist;
        if (!e.userAlbumArtist.empty()) out.albumArtist = e.userAlbumArtist;
        if (!e.userGenre.empty()) out.genre = e.userGenre;
        if (e.userYear > 0) out.year = e.userYear;
        if (e.userTrackNo > 0) out.trackNo = e.userTrackNo;
        if (e.userDiscNo > 0) out.discNo = e.userDiscNo;
        if (!e.userAlbum.empty()) {
            out.album = e.userAlbum;
            out.hasTaggedAlbum = true;
            out.albumSource = "user";
        }
        return true;
    }

    CloudDirectoryAnalysis analyzeDirectories(const std::vector<CloudTrackInput>& tracks) const {
        CloudDirectoryAnalysis plan;
        struct DirBucket {
            std::string accountId;
            std::string dirPath;
            std::string leafDir;
            std::vector<const CloudTrackInput*> rows;
            std::vector<std::string> names;
        };
        std::map<std::string, DirBucket> dirs;
        for (const auto& t : tracks) {
            const std::string normRel = normalizeRelative(t.relative);
            const std::string dPath = parentDir(normRel);
            const std::string key = dirKey(t.accountId, dPath);
            auto& bucket = dirs[key];
            if (bucket.rows.empty()) {
                bucket.accountId = t.accountId;
                bucket.dirPath = dPath;
                const auto slash = dPath.rfind('/');
                bucket.leafDir = slash == std::string::npos ? dPath : dPath.substr(slash + 1);
            }
            bucket.rows.push_back(&t);
            bucket.names.push_back(t.name);
        }

        std::lock_guard<std::mutex> lock(mu_);
        for (auto& [key, bucket] : dirs) {
            std::sort(bucket.rows.begin(), bucket.rows.end(),
                      [](const CloudTrackInput* a, const CloudTrackInput* b) { return a->relative < b->relative; });
            const bool heuristicMixed = isHeuristicMixedDir(bucket.leafDir, bucket.names);
            std::unordered_set<std::string> distinctAlbums;
            size_t probedOkCount = 0;
            for (const auto* row : bucket.rows) {
                const auto it = entries_.find(entryKey(row->accountId, row->relative));
                if (it != entries_.end() && matchesFile(it->second, row->bytes, row->modified) && it->second.probed) {
                    ++probedOkCount;
                    if (isUsableAlbumTag(it->second.album)) {
                        distinctAlbums.insert(canonicalAlbumKey(it->second.album));
                    }
                }
            }
            const bool promoted = distinctAlbums.size() >= 2;
            const bool isMixed = heuristicMixed || promoted;
            plan.mixedDirs[key] = isMixed;
            if (promoted) {
                plan.promotedDirs[key] = true;
                ++plan.promotedDirCount;
            }
            if (isMixed) ++plan.mixedDirCount;

            auto needsLayer1Probe = [&](const CloudTrackInput* row) -> bool {
                if (!supportsHeaderProbe(row->name.empty() ? row->relative : row->name)) return false;
                const auto it = entries_.find(entryKey(row->accountId, row->relative));
                if (it == entries_.end() || !matchesFile(it->second, row->bytes, row->modified)) return true;
                if (it->second.probed) return false;
                return it->second.errorCount < 2;
            };

            auto needsLayer2 = [&](const CloudTrackInput* row) -> bool {
                if (!isMixed) return false;
                const auto it = entries_.find(entryKey(row->accountId, row->relative));
                if (it == entries_.end() || !matchesFile(it->second, row->bytes, row->modified)) return false;
                if (!it->second.probed) return false;
                if (!it->second.userAlbum.empty() || isUsableAlbumTag(it->second.album)) return false;
                return !it->second.layer2Attempted;
            };

            if (isMixed) {
                for (const auto* row : bucket.rows) {
                    if (needsLayer1Probe(row)) plan.tier1MixedProbes.push_back(*row);
                    else if (needsLayer2(row)) plan.layer2OnlineCandidates.push_back(*row);
                }
            } else {
                // Spot check up to 3 distributed samples in multi-track folders not yet probed cleanly.
                if (bucket.rows.size() >= 2 && probedOkCount < 3) {
                    const size_t n = bucket.rows.size();
                    std::vector<size_t> picks;
                    picks.push_back(0);
                    if (n >= 3) picks.push_back(n / 2);
                    if (n >= 2) picks.push_back(n - 1);
                    std::unordered_set<size_t> usedPicks;
                    size_t queuedSpot = 0;
                    const size_t maxSpotNeeded = 3 - probedOkCount;
                    for (size_t idx : picks) {
                        if (!usedPicks.insert(idx).second) continue;
                        const auto* row = bucket.rows[idx];
                        if (needsLayer1Probe(row)) {
                            plan.tier2SpotProbes.push_back(*row);
                            if (++queuedSpot >= maxSpotNeeded) break;
                        }
                    }
                    // If spot indices happened to be non-probeable or already cached, try remaining unprobed tracks.
                    if (queuedSpot < maxSpotNeeded) {
                        for (size_t idx = 0; idx < n && queuedSpot < maxSpotNeeded; ++idx) {
                            if (!usedPicks.insert(idx).second) continue;
                            const auto* row = bucket.rows[idx];
                            if (needsLayer1Probe(row)) {
                                plan.tier2SpotProbes.push_back(*row);
                                ++queuedSpot;
                            }
                        }
                    }
                }
                for (const auto* row : bucket.rows) {
                    if (needsLayer1Probe(row)) plan.tier3BackfillProbes.push_back(*row);
                }
            }
        }
        return plan;
    }

    void recordLayer1Success(const CloudTrackInput& input, const rta::meta::cloud_tags::CloudTagProbeResult& res) {
        std::lock_guard<std::mutex> lock(mu_);
        Entry& e = entries_[entryKey(input.accountId, input.relative)];
        const bool sameFile = matchesFile(e, input.bytes, input.modified);
        if (!sameFile) e = Entry{};
        e.accountId = input.accountId;
        e.rel = normalizeRelative(input.relative);
        e.bytes = input.bytes;
        e.modified = input.modified;
        e.probed = true;
        e.probeStatus = isUsableAlbumTag(res.album) || res.hasTags ? "header_tag" : "header_empty";
        e.lastError.clear();
        e.errorCount = 0;
        e.title = sanitizeField(res.title);
        e.artist = sanitizeField(res.artist);
        e.album = sanitizeField(res.album);
        e.albumArtist = sanitizeField(res.albumArtist);
        e.genre = sanitizeField(res.genre);
        e.date = sanitizeField(res.date);
        e.codec = sanitizeField(res.codec);
        e.year = res.year;
        e.trackNo = res.trackNo;
        e.discNo = res.discNo;
        e.sampleRate = res.sampleRate;
        e.bits = res.bits;
        e.channels = res.channels;
        e.duration = res.duration;
        e.hasCover = res.hasCover;
        e.updatedAt = nowEpochSeconds();
        ++pendingWrites_;
        dirty_ = true;
    }

    void recordLayer1Error(const CloudTrackInput& input, const std::string& why) {
        std::lock_guard<std::mutex> lock(mu_);
        Entry& e = entries_[entryKey(input.accountId, input.relative)];
        if (!matchesFile(e, input.bytes, input.modified)) e = Entry{};
        e.accountId = input.accountId;
        e.rel = normalizeRelative(input.relative);
        e.bytes = input.bytes;
        e.modified = input.modified;
        e.probed = false;
        e.probeStatus = "error";
        e.lastError = sanitizeField(why);
        ++e.errorCount;
        e.updatedAt = nowEpochSeconds();
        ++pendingWrites_;
        dirty_ = true;
    }

    void recordLayer2Result(const CloudTrackInput& input, bool matched,
                            const std::string& title = {}, const std::string& artist = {},
                            const std::string& album = {}, const std::string& albumArtist = {},
                            const std::string& genre = {}, const std::string& date = {},
                            int year = 0, int trackNo = 0, int discNo = 0,
                            const std::string& source = {}, double score = 0.0) {
        std::lock_guard<std::mutex> lock(mu_);
        Entry& e = entries_[entryKey(input.accountId, input.relative)];
        if (!matchesFile(e, input.bytes, input.modified)) {
            e.accountId = input.accountId;
            e.rel = normalizeRelative(input.relative);
            e.bytes = input.bytes;
            e.modified = input.modified;
        }
        e.layer2Attempted = true;
        if (matched && isUsableAlbumTag(album)) {
            e.onlineTitle = sanitizeField(title);
            e.onlineArtist = sanitizeField(artist);
            e.onlineAlbum = sanitizeField(album);
            e.onlineAlbumArtist = sanitizeField(albumArtist);
            e.onlineGenre = sanitizeField(genre);
            e.onlineDate = sanitizeField(date);
            e.onlineYear = year;
            e.onlineTrackNo = trackNo;
            e.onlineDiscNo = discNo;
            e.onlineSource = sanitizeField(source);
            e.onlineScore = score;
        } else {
            e.onlineAlbum.clear();
        }
        e.updatedAt = nowEpochSeconds();
        ++pendingWrites_;
        dirty_ = true;
    }

    void setUserOverride(const CloudTrackInput& input,
                         const std::string& album, const std::string& albumArtist = {},
                         const std::string& artist = {}, const std::string& title = {},
                         int year = 0, int trackNo = 0, int discNo = 0) {
        std::lock_guard<std::mutex> lock(mu_);
        Entry& e = entries_[entryKey(input.accountId, input.relative)];
        if (!matchesFile(e, input.bytes, input.modified)) {
            e.accountId = input.accountId;
            e.rel = normalizeRelative(input.relative);
            e.bytes = input.bytes;
            e.modified = input.modified;
        }
        e.userAlbum = sanitizeField(album);
        if (!albumArtist.empty()) e.userAlbumArtist = sanitizeField(albumArtist);
        if (!artist.empty()) e.userArtist = sanitizeField(artist);
        if (!title.empty()) e.userTitle = sanitizeField(title);
        if (year > 0) e.userYear = year;
        if (trackNo > 0) e.userTrackNo = trackNo;
        if (discNo > 0) e.userDiscNo = discNo;
        e.updatedAt = nowEpochSeconds();
        ++pendingWrites_;
        dirty_ = true;
    }

    void flushIfDirty(bool force = false) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!dirty_) return;
        const auto now = std::chrono::steady_clock::now();
        if (!force && pendingWrites_ < 32 && now - lastFlush_ < std::chrono::seconds(3)) return;
        if (persistLocked()) {
            dirty_ = false;
            pendingWrites_ = 0;
            lastFlush_ = now;
        }
    }

    void clearAll(bool removeDisk = true) {
        std::lock_guard<std::mutex> lock(mu_);
        entries_.clear();
        dirty_ = false;
        pendingWrites_ = 0;
        if (removeDisk && !path_.empty()) {
            std::error_code ec;
            std::filesystem::remove(path_, ec);
        }
    }

    CloudTagCacheStats stats() const {
        std::lock_guard<std::mutex> lock(mu_);
        CloudTagCacheStats s;
        s.totalEntries = entries_.size();
        for (const auto& [_, e] : entries_) {
            if (e.probed) {
                ++s.layer1Probed;
                if (isUsableAlbumTag(e.album)) ++s.layer1WithAlbum;
            } else if (e.probeStatus == "error") {
                ++s.layer1Errors;
            }
            if (e.layer2Attempted) {
                ++s.layer2Attempted;
                if (isUsableAlbumTag(e.onlineAlbum)) ++s.layer2Matched;
            }
            if (!e.userAlbum.empty()) ++s.userOverrides;
        }
        return s;
    }

private:
    static bool matchesFile(const Entry& e, long long bytes, const std::string& modified) {
        if (e.bytes != bytes) return false;
        if (!modified.empty() && !e.modified.empty() && e.modified != modified) return false;
        return true;
    }

    static long long nowEpochSeconds() {
        return static_cast<long long>(std::time(nullptr));
    }

    static std::string sanitizeField(std::string s) {
        s = rta::meta::cloud_tags::detail::sanitize_tag_text(std::move(s));
        std::string clean;
        clean.reserve(s.size());
        for (unsigned char c : s) {
            if (c < 0x20u && c != ' ') continue;
            clean.push_back(static_cast<char>(c));
        }
        return clean;
    }

    static bool hasDigitsOnly(const std::string& s) {
        if (s.empty()) return false;
        for (unsigned char c : s) if (c < '0' || c > '9') return false;
        return true;
    }

    static bool hasTrackPrefix(const std::string& stem) {
        if (stem.size() < 2) return false;
        size_t i = 0;
        while (i < stem.size() && i < 4 && stem[i] >= '0' && stem[i] <= '9') ++i;
        if (i >= 1 && i <= 3 && i < stem.size()) {
            const char c = stem[i];
            if (c == '.' || c == '-' || c == '_' || c == ' ' || c == ')') return true;
            if (stem.compare(i, 3, "\xE3\x80\x81") == 0) return true; // '、'
        }
        const std::string low = rta::meta::native::detail::qm_lower_ascii(stem.substr(0, std::min<size_t>(stem.size(), 10)));
        if (low.rfind("track", 0) == 0 || low.rfind("disc", 0) == 0 || low.rfind("tr", 0) == 0) {
            size_t j = low.rfind("track", 0) == 0 ? 5 : (low.rfind("disc", 0) == 0 ? 4 : 2);
            while (j < low.size() && (low[j] == ' ' || low[j] == '.' || low[j] == '-' || low[j] == '_')) ++j;
            if (j < low.size() && low[j] >= '0' && low[j] <= '9') return true;
        }
        return false;
    }

    static size_t findDashSeparator(const std::string& stem) {
        auto pos = stem.find(" - ");
        if (pos != std::string::npos) return pos;
        pos = stem.find(" \xE2\x80\x93 "); // " – "
        if (pos != std::string::npos) return pos;
        return stem.find(" \xE2\x80\x94 ");  // " — "
    }

    static void appendNonEmptyStr(std::string& out, const char* key, const std::string& val) {
        if (val.empty()) return;
        out += ',';
        out += rta::platform::cloud_registry::quote(key);
        out += ':';
        out += rta::platform::cloud_registry::quote(val);
    }

    static void appendPositiveInt(std::string& out, const char* key, int val) {
        if (val <= 0) return;
        out += ',';
        out += rta::platform::cloud_registry::quote(key);
        out += ':';
        out += std::to_string(val);
    }

    bool persistLocked() const {
        if (path_.empty()) return false;
        std::error_code ec;
        std::filesystem::create_directories(path_.parent_path(), ec);
        if (ec) return false;
        const auto parent = path_.parent_path();
        if (std::filesystem::exists(path_, ec) && cloud_library::crossesLink(parent, path_.filename())) return false;
        const std::string nonce = std::to_string(static_cast<unsigned long long>(GetCurrentProcessId())) + "-" +
                                  std::to_string(++saveSeq_) + "-" +
                                  std::to_string(static_cast<unsigned long long>(std::chrono::steady_clock::now().time_since_epoch().count()));
        const auto temp = parent / (L"cloud-tag-cache-" + cloud_settings::utf8ToWide(nonce) + L".tmp");

        std::ostringstream json;
        json.imbue(std::locale::classic());
        json << "{\"version\":1,\"entries\":[";
        bool first = true;
        for (const auto& [_, e] : entries_) {
            if (!first) json << ',';
            first = false;
            std::string row = "{\"account\":" + rta::platform::cloud_registry::quote(e.accountId) +
                              ",\"rel\":" + rta::platform::cloud_registry::quote(e.rel) +
                              ",\"bytes\":" + std::to_string(e.bytes);
            appendNonEmptyStr(row, "mod", e.modified);
            if (e.probed) row += ",\"probed\":true";
            appendNonEmptyStr(row, "status", e.probeStatus);
            appendNonEmptyStr(row, "err", e.lastError);
            appendPositiveInt(row, "errs", e.errorCount);
            appendNonEmptyStr(row, "title", e.title);
            appendNonEmptyStr(row, "artist", e.artist);
            appendNonEmptyStr(row, "album", e.album);
            appendNonEmptyStr(row, "albumArtist", e.albumArtist);
            appendNonEmptyStr(row, "genre", e.genre);
            appendNonEmptyStr(row, "date", e.date);
            appendNonEmptyStr(row, "codec", e.codec);
            appendPositiveInt(row, "year", e.year);
            appendPositiveInt(row, "trackNo", e.trackNo);
            appendPositiveInt(row, "discNo", e.discNo);
            appendPositiveInt(row, "sr", e.sampleRate);
            appendPositiveInt(row, "bits", e.bits);
            appendPositiveInt(row, "ch", e.channels);
            if (e.duration > 0.0) {
                std::ostringstream ds;
                ds.imbue(std::locale::classic());
                ds << e.duration;
                row += ",\"dur\":" + ds.str();
            }
            if (e.hasCover) row += ",\"cover\":true";
            if (e.layer2Attempted) row += ",\"l2\":true";
            appendNonEmptyStr(row, "oTitle", e.onlineTitle);
            appendNonEmptyStr(row, "oArtist", e.onlineArtist);
            appendNonEmptyStr(row, "oAlbum", e.onlineAlbum);
            appendNonEmptyStr(row, "oAlbumArtist", e.onlineAlbumArtist);
            appendNonEmptyStr(row, "oGenre", e.onlineGenre);
            appendNonEmptyStr(row, "oDate", e.onlineDate);
            appendNonEmptyStr(row, "oSrc", e.onlineSource);
            if (e.onlineScore > 0.0) {
                std::ostringstream ss;
                ss.imbue(std::locale::classic());
                ss << e.onlineScore;
                row += ",\"oScore\":" + ss.str();
            }
            appendPositiveInt(row, "oYear", e.onlineYear);
            appendPositiveInt(row, "oTrack", e.onlineTrackNo);
            appendPositiveInt(row, "oDisc", e.onlineDiscNo);
            appendNonEmptyStr(row, "uTitle", e.userTitle);
            appendNonEmptyStr(row, "uArtist", e.userArtist);
            appendNonEmptyStr(row, "uAlbum", e.userAlbum);
            appendNonEmptyStr(row, "uAlbumArtist", e.userAlbumArtist);
            appendNonEmptyStr(row, "uGenre", e.userGenre);
            appendPositiveInt(row, "uYear", e.userYear);
            appendPositiveInt(row, "uTrack", e.userTrackNo);
            appendPositiveInt(row, "uDisc", e.userDiscNo);
            if (e.updatedAt > 0) row += ",\"ts\":" + std::to_string(e.updatedAt);
            row += '}';
            json << row;
        }
        json << "]}";
        const std::string data = json.str();
        const HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        bool ok = WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) &&
                  written == data.size() && FlushFileBuffers(file);
        CloseHandle(file);
        ok = ok && rta::platform::atomic_replace(temp, path_);
        if (!ok) DeleteFileW(temp.c_str());
        return ok;
    }

    void loadLocked() {
        if (path_.empty()) return;
        std::ifstream in(path_, std::ios::binary);
        if (!in) return;
        std::ostringstream ss;
        ss << in.rdbuf();
        const std::string raw = ss.str();
        if (raw.empty()) return;
        rta::net::Json doc;
        if (!rta::net::json_parse_strict(raw, doc) || doc.type != rta::net::Json::Obj ||
            doc["entries"].type != rta::net::Json::Arr) return;
        for (const auto& item : doc["entries"].arr) {
            if (item.type != rta::net::Json::Obj) continue;
            Entry e;
            e.accountId = item["account"].str;
            e.rel = normalizeRelative(item["rel"].str);
            if (e.accountId.empty() || e.rel.empty()) continue;
            e.bytes = static_cast<long long>(item["bytes"].num);
            e.modified = item["mod"].str;
            e.probed = item["probed"].b;
            e.probeStatus = item["status"].str;
            e.lastError = item["err"].str;
            e.errorCount = static_cast<int>(item["errs"].num);
            e.title = item["title"].str;
            e.artist = item["artist"].str;
            e.album = item["album"].str;
            e.albumArtist = item["albumArtist"].str;
            e.genre = item["genre"].str;
            e.date = item["date"].str;
            e.codec = item["codec"].str;
            e.year = static_cast<int>(item["year"].num);
            e.trackNo = static_cast<int>(item["trackNo"].num);
            e.discNo = static_cast<int>(item["discNo"].num);
            e.sampleRate = static_cast<int>(item["sr"].num);
            e.bits = static_cast<int>(item["bits"].num);
            e.channels = static_cast<int>(item["ch"].num);
            e.duration = item["dur"].num;
            e.hasCover = item["cover"].b;
            e.layer2Attempted = item["l2"].b;
            e.onlineTitle = item["oTitle"].str;
            e.onlineArtist = item["oArtist"].str;
            e.onlineAlbum = item["oAlbum"].str;
            e.onlineAlbumArtist = item["oAlbumArtist"].str;
            e.onlineGenre = item["oGenre"].str;
            e.onlineDate = item["oDate"].str;
            e.onlineSource = item["oSrc"].str;
            e.onlineScore = item["oScore"].num;
            e.onlineYear = static_cast<int>(item["oYear"].num);
            e.onlineTrackNo = static_cast<int>(item["oTrack"].num);
            e.onlineDiscNo = static_cast<int>(item["oDisc"].num);
            e.userTitle = item["uTitle"].str;
            e.userArtist = item["uArtist"].str;
            e.userAlbum = item["uAlbum"].str;
            e.userAlbumArtist = item["uAlbumArtist"].str;
            e.userGenre = item["uGenre"].str;
            e.userYear = static_cast<int>(item["uYear"].num);
            e.userTrackNo = static_cast<int>(item["uTrack"].num);
            e.userDiscNo = static_cast<int>(item["uDisc"].num);
            e.updatedAt = static_cast<long long>(item["ts"].num);
            entries_[entryKey(e.accountId, e.rel)] = std::move(e);
        }
    }

    std::filesystem::path path_;
    mutable std::mutex mu_;
    std::unordered_map<std::string, Entry> entries_;
    bool dirty_ = false;
    size_t pendingWrites_ = 0;
    mutable size_t saveSeq_ = 0;
    std::chrono::steady_clock::time_point lastFlush_ = std::chrono::steady_clock::now();
};

} // namespace rta::platform
