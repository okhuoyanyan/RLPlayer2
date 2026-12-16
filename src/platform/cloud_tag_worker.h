// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "meta/cloud_tag_probe.h"
#include "meta/match.h"
#include "meta/parse.h"
#include "meta/provider.h"
#include "platform/cloud_library.h"
#include "platform/cloud_tag_cache.h"
#include "platform/cloudcore.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace rta::platform {

struct CloudOnlineQuerySpec {
    bool eligible = false;
    std::string title;
    std::string artist;
    std::string feat;
    std::string version;
    int durationSec = 0;
    std::string why;
};

struct CloudOnlineMatchDecision {
    bool matched = false;
    rta::meta::Candidate best;
    double score = 0.0;
    std::string why;
};

namespace cloud_tag_detail {

inline bool is_placeholder_artist(const std::string& s) {
    const std::string trimmed = rta::meta::cloud_path::detail::trim(s);
    if (trimmed.empty() || rta::meta::native::detail::tag_is_placeholder(trimmed)) return true;
    const std::string low = rta::meta::native::detail::qm_lower_ascii(trimmed);
    return low == "various artists" || low == "various" || low == "va" || low == "v.a." ||
           low == "未知艺人" || low == "未知艺术家" || low == "群星";
}

inline bool is_placeholder_title(const std::string& s) {
    const std::string trimmed = rta::meta::cloud_path::detail::trim(s);
    if (trimmed.empty() || rta::meta::native::detail::tag_is_corrupt(trimmed)) return true;
    const std::string low = rta::meta::native::detail::qm_lower_ascii(trimmed);
    return low == "未知曲目" || low == "unknown title" || low == "untitled";
}

inline std::string file_stem(const std::string& nameOrRel) {
    const auto slash = nameOrRel.find_last_of("/\\");
    std::string name = (slash == std::string::npos) ? nameOrRel : nameOrRel.substr(slash + 1);
    const auto dot = name.rfind('.');
    if (dot != std::string::npos && dot > 0) name.resize(dot);
    return name;
}

} // namespace cloud_tag_detail

// Pure Layer 2 gate: only untagged tracks inside confirmed mixed directories with trustworthy (artist, title).
inline CloudOnlineQuerySpec evaluate_layer2_query_eligibility(const CloudTagCache::Entry& entry,
                                                              const std::string& filename) {
    CloudOnlineQuerySpec spec;
    if (!entry.probed) {
        spec.why = "尚未完成第1层头探测";
        return spec;
    }
    if (!entry.userAlbum.empty() || CloudTagCache::isUsableAlbumTag(entry.album)) {
        spec.why = "已有可用内嵌/用户专辑";
        return spec;
    }
    const bool tagArtistOk = !cloud_tag_detail::is_placeholder_artist(entry.artist);
    const bool tagTitleOk = !cloud_tag_detail::is_placeholder_title(entry.title);
    rta::meta::ParsedName parsed;
    if (tagArtistOk && tagTitleOk) {
        parsed = rta::meta::parse_from_tags(entry.artist, entry.title);
    } else {
        const std::string stem = cloud_tag_detail::file_stem(filename);
        parsed = rta::meta::parse_filename(stem);
        if (tagTitleOk) parsed.title = entry.title;
        if (tagArtistOk) parsed.artist = entry.artist;
        if (!tagArtistOk && !tagTitleOk && parsed.trailing_only) {
            spec.why = "文件名未拆出明确歌名";
            return spec;
        }
    }
    if (cloud_tag_detail::is_placeholder_title(parsed.title)) {
        spec.why = "缺乏可信歌名";
        return spec;
    }
    if (cloud_tag_detail::is_placeholder_artist(parsed.artist)) {
        spec.why = "缺乏可信艺人（拒绝按单歌名盲目归属）";
        return spec;
    }
    spec.eligible = true;
    spec.title = std::move(parsed.title);
    spec.artist = std::move(parsed.artist);
    spec.feat = std::move(parsed.feat);
    spec.version = std::move(parsed.version);
    if (entry.duration > 0.0 && entry.duration < 86400.0) {
        spec.durationSec = static_cast<int>(std::llround(entry.duration));
    }
    return spec;
}

inline CloudOnlineMatchDecision evaluate_layer2_online_candidates(const std::vector<rta::meta::Candidate>& cands,
                                                                  const CloudOnlineQuerySpec& q) {
    CloudOnlineMatchDecision out;
    if (!q.eligible || cands.empty()) {
        out.why = cands.empty() ? "无在线候选" : q.why;
        return out;
    }
    const std::vector<rta::meta::Scored> sorted =
        rta::meta::match_score_all(cands, q.title, q.artist, q.feat, q.durationSec, q.version);
    if (sorted.empty()) {
        out.why = "评分结果为空";
        return out;
    }
    const rta::meta::Scored& top = sorted.front();
    const rta::meta::Candidate& cand = cands[top.idx];
    if (!CloudTagCache::isUsableAlbumTag(cand.album)) {
        out.why = "最佳候选缺少合法专辑名";
        return out;
    }
    const bool highConf = rta::meta::match_confident(sorted) || top.score >= 0.85;
    if (!highConf) {
        out.why = "候选置信度不足";
        return out;
    }
    if (top.titleScore < 0.85 || top.artistScore < 0.75) {
        out.why = "歌名或艺人分值未过安全门";
        return out;
    }
    if (q.durationSec > 0 && cand.durationMs > 0) {
        const double diff = std::abs(static_cast<double>(q.durationSec) - static_cast<double>(cand.durationMs) / 1000.0);
        if (diff > 3.0) {
            out.why = "时长偏差超过3秒";
            return out;
        }
    }
    out.matched = true;
    out.best = cand;
    out.score = top.score;
    out.why = top.why;
    return out;
}

class CloudTagProbeService {
public:
    struct Callbacks {
        std::function<bool()> isPlaybackActive;
        std::function<bool()> allowOnlineNetwork;
        std::function<void()> onMetadataUpdated;
    };

    struct Status {
        bool enabled = true;
        bool active = false;
        bool paused = false;
        std::string phase = "idle";
        size_t mixedDirs = 0;
        size_t promotedDirs = 0;
        size_t pendingMixed = 0;
        size_t pendingSpot = 0;
        size_t pendingOnline = 0;
        size_t pendingBackfill = 0;
        size_t probedSession = 0;
        size_t onlineMatchedSession = 0;
        size_t errorSession = 0;
        size_t rangeRequestsSession = 0;
        CloudTagCacheStats cache;
    };

    static CloudTagProbeService& instance() {
        static CloudTagProbeService svc;
        return svc;
    }

    static bool envEnabled() {
        const char* v = std::getenv("RLPLAYER_CLOUD_TAG_PROBE");
        if (v && *v) {
            std::string s = rta::meta::native::detail::qm_lower_ascii(v);
            return !(s == "0" || s == "off" || s == "false" || s == "no");
        }
        const char* netTests = std::getenv("RTA_NET_TESTS");
        if (netTests && std::string_view(netTests) == "0") return false;
        return true;
    }

    void start(Callbacks cb) {
        std::lock_guard<std::mutex> lock(mu_);
        if (started_) return;
        cb_ = std::move(cb);
        enabled_ = envEnabled();
        stopping_ = false;
        started_ = true;
        workDirty_ = true;
        if (!enabled_) return;
        worker_ = std::thread(&CloudTagProbeService::runLoop, this);
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (!started_) return;
            stopping_ = true;
        }
        cv_.notify_all();
        if (worker_.joinable()) worker_.join();
        CloudTagCache::instance().flushIfDirty(true);
        std::lock_guard<std::mutex> lock(mu_);
        started_ = false;
        urgentUris_.clear();
    }

    void notifyCatalogUpdated() {
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (!started_ || !enabled_ || stopping_) return;
            workDirty_ = true;
        }
        cv_.notify_all();
    }

    void triggerRescan() {
        notifyCatalogUpdated();
    }

    void prioritizeTrack(const std::string& uri) {
        if (uri.empty() || !CloudCore::isSource(uri)) return;
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (!started_ || !enabled_ || stopping_) return;
            for (const auto& u : urgentUris_) if (u == uri) return;
            if (urgentUris_.size() >= 64) urgentUris_.pop_back();
            urgentUris_.push_front(uri);
            workDirty_ = true;
        }
        cv_.notify_all();
    }

    Status status() const {
        Status s;
        {
            std::lock_guard<std::mutex> lock(mu_);
            s = status_;
            s.enabled = enabled_;
        }
        s.cache = CloudTagCache::instance().stats();
        return s;
    }

    std::string statusJson() const {
        const Status s = status();
        auto json = cloud_registry::object();
        json.obj = {
            {"ok", cloud_registry::boolean(true)},
            {"enabled", cloud_registry::boolean(s.enabled)},
            {"active", cloud_registry::boolean(s.active)},
            {"paused", cloud_registry::boolean(s.paused)},
            {"phase", cloud_registry::str(s.phase)},
            {"mixedDirs", cloud_library::number(static_cast<double>(s.mixedDirs))},
            {"promotedDirs", cloud_library::number(static_cast<double>(s.promotedDirs))},
            {"pendingMixed", cloud_library::number(static_cast<double>(s.pendingMixed))},
            {"pendingSpot", cloud_library::number(static_cast<double>(s.pendingSpot))},
            {"pendingOnline", cloud_library::number(static_cast<double>(s.pendingOnline))},
            {"pendingBackfill", cloud_library::number(static_cast<double>(s.pendingBackfill))},
            {"probedSession", cloud_library::number(static_cast<double>(s.probedSession))},
            {"onlineMatchedSession", cloud_library::number(static_cast<double>(s.onlineMatchedSession))},
            {"errorSession", cloud_library::number(static_cast<double>(s.errorSession))},
            {"rangeRequestsSession", cloud_library::number(static_cast<double>(s.rangeRequestsSession))},
            {"totalCacheEntries", cloud_library::number(static_cast<double>(s.cache.totalEntries))},
            {"layer1Probed", cloud_library::number(static_cast<double>(s.cache.layer1Probed))},
            {"layer1WithAlbum", cloud_library::number(static_cast<double>(s.cache.layer1WithAlbum))},
            {"layer1Errors", cloud_library::number(static_cast<double>(s.cache.layer1Errors))},
            {"layer2Attempted", cloud_library::number(static_cast<double>(s.cache.layer2Attempted))},
            {"layer2Matched", cloud_library::number(static_cast<double>(s.cache.layer2Matched))},
            {"userOverrides", cloud_library::number(static_cast<double>(s.cache.userOverrides))}
        };
        return cloud_registry::encode(json);
    }

private:
    static constexpr size_t kPrewarmBatch = 96;
    static constexpr size_t kProbeBatch = 48;
    static constexpr size_t kProbeConcurrency = 6;

    bool isPausedForPlaybackOrScan() const {
        if (stopping_.load()) return false;
        if (CloudLibrary::instance().isScanActive()) return true;
        if (cb_.isPlaybackActive && cb_.isPlaybackActive()) return true;
        return false;
    }

    static std::vector<CloudTrackInput> collectCloudTracksSnapshot() {
        unsigned gen = 0;
        const auto snapshot = CloudLibrary::instance().snapshotSince(gen);
        std::vector<CloudTrackInput> out;
        std::unordered_set<std::string> seen;
        auto append = [&](const std::string& accountId, const CloudLibrary::Tracks& rows) {
            for (const auto& row : rows) {
                if (row.path.empty() || !CloudCore::isSource(row.path) || row.bytes <= 32.0) continue;
                const std::string norm = CloudTagCache::normalizeRelative(row.relative);
                if (norm.empty()) continue;
                if (!seen.insert(CloudTagCache::entryKey(accountId, norm)).second) continue;
                CloudTrackInput item;
                item.accountId = accountId;
                item.uri = row.path;
                item.relative = norm;
                item.name = row.name;
                item.bytes = static_cast<long long>(row.bytes);
                out.push_back(std::move(item));
            }
        };
        for (const auto& acc : snapshot) {
            if (acc.tracks) append(acc.id, *acc.tracks);
            for (const auto& chunk : acc.preview) {
                if (chunk) append(acc.id, *chunk);
            }
        }
        return out;
    }

    void prewarmBatch(const std::vector<CloudTrackInput>& batch) {
        if (batch.empty() || stopping_.load()) return;
        std::map<std::string, std::vector<std::string>> byAccount;
        for (const auto& t : batch) {
            if (t.uri.empty() || t.relative.empty()) continue;
            byAccount[t.accountId].push_back(t.relative);
        }
        for (const auto& [accountId, rels] : byAccount) {
            if (stopping_.load()) break;
            for (size_t i = 0; i < rels.size() && !stopping_.load(); i += kPrewarmBatch) {
                const size_t end = std::min(rels.size(), i + kPrewarmBatch);
                std::vector<std::string> slice(rels.begin() + static_cast<ptrdiff_t>(i),
                                               rels.begin() + static_cast<ptrdiff_t>(end));
                try {
                    CloudCore::instance().prewarmLinks(slice, accountId);
                } catch (...) {}
            }
        }
    }

    size_t probeSingleTrack(const CloudTrackInput& item, size_t& rangeCallsOut) {
        rangeCallsOut = 0;
        rta::meta::cloud_tags::CloudTagProbeResult res;
        try {
            CloudCore::Reader reader(item.uri);
            if (reader.size() <= 0) {
                CloudTagCache::instance().recordLayer1Error(item, "网盘文件为空");
                return 0;
            }
            auto stream = rta::meta::cloud_tags::make_cloud_stream_reader(reader, 16, 65536, 65536);
            if (!stream->prefetchHead()) {
                CloudTagCache::instance().recordLayer1Error(
                    item, stream->lastError().empty() ? "无法预读网盘文件头" : stream->lastError());
                rangeCallsOut = stream->requests();
                return 0;
            }
            const bool parsed = rta::meta::cloud_tags::probe_cloud_stream(*stream, item.uri, res);
            rangeCallsOut = stream->requests();
            if (!parsed) {
                CloudTagCache::instance().recordLayer1Error(
                    item, !res.why.empty() ? res.why : stream->lastError());
                return 0;
            }
            CloudTagCache::instance().recordLayer1Success(item, res);
            return 1;
        } catch (const std::exception& e) {
            CloudTagCache::instance().recordLayer1Error(item, e.what());
            return 0;
        } catch (...) {
            CloudTagCache::instance().recordLayer1Error(item, "网盘探测异常");
            return 0;
        }
    }

    size_t runLayer1Batch(const std::vector<CloudTrackInput>& queue, size_t maxBatch, size_t concurrency) {
        if (queue.empty() || stopping_.load()) return 0;
        const size_t n = std::min(queue.size(), maxBatch);
        std::vector<CloudTrackInput> batch(queue.begin(), queue.begin() + static_cast<ptrdiff_t>(n));
        prewarmBatch(batch);

        std::atomic<size_t> next{0};
        std::atomic<size_t> okCount{0};
        std::atomic<size_t> errCount{0};
        std::atomic<size_t> reqCount{0};
        const size_t workers = std::min(std::max<size_t>(1, concurrency), n);
        std::vector<std::thread> pool;
        pool.reserve(workers);
        for (size_t w = 0; w < workers; ++w) {
            pool.emplace_back([&] {
                for (;;) {
                    if (stopping_.load() || isPausedForPlaybackOrScan()) break;
                    const size_t idx = next.fetch_add(1);
                    if (idx >= n) break;
                    size_t reqs = 0;
                    const size_t ok = probeSingleTrack(batch[idx], reqs);
                    reqCount.fetch_add(reqs, std::memory_order_relaxed);
                    if (ok) okCount.fetch_add(1, std::memory_order_relaxed);
                    else errCount.fetch_add(1, std::memory_order_relaxed);
                }
            });
        }
        for (auto& t : pool) t.join();
        {
            std::lock_guard<std::mutex> lock(mu_);
            status_.probedSession += okCount.load();
            status_.errorSession += errCount.load();
            status_.rangeRequestsSession += reqCount.load();
        }
        return okCount.load();
    }

    bool matchOnlineTrack(const CloudTrackInput& item) {
        CloudResolvedMetadata meta;
        if (!CloudTagCache::instance().resolve(item.accountId, item.relative, item.bytes, item.modified, false, meta) ||
            !meta.hasEntry) {
            return false;
        }
        CloudTagCache::Entry entry;
        entry.probed = true;
        entry.title = meta.title;
        entry.artist = meta.artist;
        entry.album = meta.album;
        entry.duration = meta.duration;

        const CloudOnlineQuerySpec q = evaluate_layer2_query_eligibility(entry, item.name);
        if (!q.eligible) {
            CloudTagCache::instance().recordLayer2Result(item, false);
            return false;
        }

        const std::string query = q.artist.empty() ? q.title : (q.artist + " " + q.title);
        rta::meta::ProviderQuery pq;
        pq.query = query;
        pq.title = q.title;
        pq.artist = q.artist;
        std::vector<rta::meta::Candidate> cands;
        rta::net::HttpBudgetScope budget(6000);
        bool firstCall = true;
        for (const rta::meta::ProviderDesc& pd : rta::meta::provider_registry()) {
            if (stopping_.load() || rta::net::http_budget_expired()) break;
            if (!pd.canSearch) continue;
            if (!firstCall && !rta::net::http_budget_sleep(std::chrono::milliseconds(300))) break;
            firstCall = false;
            std::string err;
            std::vector<rta::meta::Candidate> got;
            if (pd.searchQuery) got = pd.searchQuery(pq, err);
            else if (pd.search) got = pd.search(pq.query, err);
            for (auto& c : got) cands.push_back(std::move(c));
        }

        const CloudOnlineMatchDecision dec = evaluate_layer2_online_candidates(cands, q);
        if (!dec.matched) {
            CloudTagCache::instance().recordLayer2Result(item, false);
            return false;
        }
        const int year = dec.best.year.empty() ? 0 : std::atoi(dec.best.year.c_str());
        CloudTagCache::instance().recordLayer2Result(
            item, true, dec.best.title, dec.best.artist, dec.best.album, {},
            dec.best.genre, dec.best.year, year, 0, 0, dec.best.source, dec.score);
        {
            std::lock_guard<std::mutex> lock(mu_);
            ++status_.onlineMatchedSession;
        }
        return true;
    }

    void runLoop() {
        auto lastPublish = std::chrono::steady_clock::now();
        size_t unpublishedChanges = 0;

        auto publishIfNeeded = [&](bool force) {
            CloudTagCache::instance().flushIfDirty(force);
            if (unpublishedChanges == 0) return;
            const auto now = std::chrono::steady_clock::now();
            if (!force && unpublishedChanges < 36 && now - lastPublish < std::chrono::seconds(3)) return;
            unpublishedChanges = 0;
            lastPublish = now;
            if (cb_.onMetadataUpdated && !stopping_.load()) cb_.onMetadataUpdated();
        };

        while (!stopping_.load()) {
            std::string urgentUri;
            {
                std::lock_guard<std::mutex> lock(mu_);
                if (!urgentUris_.empty()) {
                    urgentUri = std::move(urgentUris_.front());
                    urgentUris_.pop_front();
                }
            }

            if (!urgentUri.empty()) {
                const auto snapshot = collectCloudTracksSnapshot();
                const auto it = std::find_if(snapshot.begin(), snapshot.end(),
                                             [&](const CloudTrackInput& t) { return t.uri == urgentUri; });
                if (it != snapshot.end()) {
                    {
                        std::lock_guard<std::mutex> lock(mu_);
                        status_.active = true;
                        status_.paused = false;
                        status_.phase = "urgent";
                    }
                    prewarmBatch({*it});
                    size_t reqs = 0;
                    if (probeSingleTrack(*it, reqs)) {
                        ++unpublishedChanges;
                        {
                            std::lock_guard<std::mutex> lock(mu_);
                            ++status_.probedSession;
                            status_.rangeRequestsSession += reqs;
                        }
                        if (cb_.allowOnlineNetwork && cb_.allowOnlineNetwork()) {
                            const auto plan = CloudTagCache::instance().analyzeDirectories(snapshot);
                            const auto dit = plan.mixedDirs.find(CloudTagCache::dirKey(
                                it->accountId, CloudTagCache::parentDir(it->relative)));
                            if (dit != plan.mixedDirs.end() && dit->second && matchOnlineTrack(*it)) {
                                ++unpublishedChanges;
                            }
                        }
                        publishIfNeeded(true);
                    }
                }
                continue;
            }

            if (isPausedForPlaybackOrScan()) {
                {
                    std::lock_guard<std::mutex> lock(mu_);
                    status_.paused = true;
                }
                publishIfNeeded(true);
                std::unique_lock<std::mutex> lock(mu_);
                cv_.wait_for(lock, std::chrono::milliseconds(500), [&] {
                    return stopping_.load() || !urgentUris_.empty();
                });
                continue;
            }

            const auto snapshot = collectCloudTracksSnapshot();
            if (snapshot.empty()) {
                publishIfNeeded(true);
                std::unique_lock<std::mutex> lock(mu_);
                status_.active = false;
                status_.paused = false;
                status_.phase = "idle";
                status_.mixedDirs = 0;
                status_.promotedDirs = 0;
                status_.pendingMixed = status_.pendingSpot = status_.pendingOnline = status_.pendingBackfill = 0;
                workDirty_ = false;
                cv_.wait_for(lock, std::chrono::seconds(2), [&] {
                    return stopping_.load() || workDirty_ || !urgentUris_.empty();
                });
                continue;
            }

            const auto plan = CloudTagCache::instance().analyzeDirectories(snapshot);
            const bool allowOnline = cb_.allowOnlineNetwork && cb_.allowOnlineNetwork();
            const size_t pendingOnline = allowOnline ? plan.layer2OnlineCandidates.size() : 0;
            const bool anyWork = !plan.tier1MixedProbes.empty() || !plan.tier2SpotProbes.empty() ||
                                 pendingOnline > 0 || !plan.tier3BackfillProbes.empty();

            {
                std::lock_guard<std::mutex> lock(mu_);
                status_.mixedDirs = plan.mixedDirCount;
                status_.promotedDirs = plan.promotedDirCount;
                status_.pendingMixed = plan.tier1MixedProbes.size();
                status_.pendingSpot = plan.tier2SpotProbes.size();
                status_.pendingOnline = pendingOnline;
                status_.pendingBackfill = plan.tier3BackfillProbes.size();
                status_.paused = false;
                status_.active = anyWork;
                if (!anyWork) status_.phase = "done";
                workDirty_ = false;
            }

            if (!anyWork) {
                publishIfNeeded(true);
                std::unique_lock<std::mutex> lock(mu_);
                cv_.wait_for(lock, std::chrono::seconds(5), [&] {
                    return stopping_.load() || workDirty_ || !urgentUris_.empty();
                });
                continue;
            }

            if (!plan.tier1MixedProbes.empty()) {
                { std::lock_guard<std::mutex> lock(mu_); status_.phase = "mixed"; }
                unpublishedChanges += runLayer1Batch(plan.tier1MixedProbes, kProbeBatch, kProbeConcurrency);
                publishIfNeeded(plan.tier1MixedProbes.size() <= kProbeBatch);
            } else if (!plan.tier2SpotProbes.empty()) {
                { std::lock_guard<std::mutex> lock(mu_); status_.phase = "spot_check"; }
                unpublishedChanges += runLayer1Batch(plan.tier2SpotProbes, kProbeBatch, kProbeConcurrency);
                publishIfNeeded(plan.tier2SpotProbes.size() <= kProbeBatch);
            } else if (pendingOnline > 0) {
                { std::lock_guard<std::mutex> lock(mu_); status_.phase = "online_mixed"; }
                const size_t n = std::min<size_t>(8, plan.layer2OnlineCandidates.size());
                for (size_t i = 0; i < n && !stopping_.load() && !isPausedForPlaybackOrScan(); ++i) {
                    if (matchOnlineTrack(plan.layer2OnlineCandidates[i])) ++unpublishedChanges;
                    std::this_thread::sleep_for(std::chrono::milliseconds(120));
                }
                publishIfNeeded(plan.layer2OnlineCandidates.size() <= 8);
            } else if (!plan.tier3BackfillProbes.empty()) {
                { std::lock_guard<std::mutex> lock(mu_); status_.phase = "backfill"; }
                unpublishedChanges += runLayer1Batch(plan.tier3BackfillProbes, 12, 2);
                publishIfNeeded(plan.tier3BackfillProbes.size() <= 12);
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
            }
        }
        publishIfNeeded(true);
    }

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::thread worker_;
    Callbacks cb_;
    bool enabled_ = true;
    bool started_ = false;
    bool workDirty_ = false;
    std::atomic<bool> stopping_{false};
    std::deque<std::string> urgentUris_;
    Status status_;
};

} // namespace rta::platform
