// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "platform/cloudcore.h"
#include "platform/cloud_import.h"
#include "platform/cloud_native_picker.h"
#include "platform/fs.h"
#include <atomic>
#include <deque>
#include <fstream>
#include <limits>
#include <set>
#include <thread>
#include <ctime>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace rta::platform {
namespace cloud_library {
namespace fs = std::filesystem;
using namespace cloud_registry;

inline std::string relativePath(std::string path) {
    if (path == "/" || path.empty()) return "/";
    if (!cloud_settings::cleanField(path) || path.size() > 8192 || path.find_first_of("\\:") != path.npos)
        return {};
    if (path.front() == '/') path.erase(0, 1);
    if (path.empty() || path.back() == '/' || path.front() == '/') return {};
    std::istringstream segments(path);
    std::string segment;
    while (std::getline(segments, segment, '/'))
        if (segment.empty() || segment == "." || segment == "..") return {};
    return path;
}
inline bool unambiguousWindowsPath(const std::string& path) {
    if (path.find(':') != path.npos) return false;
    std::istringstream segments(path);
    std::string segment;
    while (std::getline(segments, segment, '/'))
        if (segment.empty() || segment.back() == '.' || segment.back() == ' ') return false;
    return !path.empty();
}

inline fs::path dataDirectory() {
    wchar_t name[32768]{};
    const auto n = GetModuleFileNameW(nullptr, name, static_cast<DWORD>(std::size(name)));
    return n && n < std::size(name) ? fs::path(name).parent_path() / L"data" : fs::path();
}

inline bool crossesLink(const fs::path& base, const fs::path& tail) {
    auto current = base;
    for (const auto& part : tail) {
        current /= part;
        const auto attributes = GetFileAttributesW(current.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return true;
    }
    return false;
}

inline std::string utf8Path(const fs::path& path) {
    const auto utf8 = path.u8string();
    return {utf8.begin(), utf8.end()};
}

inline const cloud_import::Site* officialSite(std::string_view id) {
    for (const auto& site : cloud_import::sites)
        if (id == "official:" + utf8Path(fs::path(site.id))) return &site;
    return nullptr;
}

inline const cloud_providers::Provider* officialProvider(std::string_view id) {
    if (id.rfind("official:", 0) != 0) return nullptr;
    auto provider = cloud_providers::find(id.substr(9));
    return provider && id != "official:local" && id != "official:webdav" ? provider : nullptr;
}

inline bool isImportedAudio(const fs::path& path) {
    const auto name = path.filename().wstring();
    const auto ext = cloud_import::audioExtension(name);
    if (ext.empty() || name.size() < 36 + ext.size()) return false;
    for (size_t n = 0; n < 36; ++n) {
        const bool hyphen = n == 8 || n == 13 || n == 18 || n == 23;
        if (hyphen ? name[n] != L'-' : std::wstring_view(L"0123456789abcdefABCDEF").find(name[n]) == std::wstring_view::npos)
            return false;
    }
    if (name.size() != 36 + ext.size() && name[36] != L'-') return false;
    char header[16]{};
    std::ifstream file(path, std::ios::binary);
    file.read(header, sizeof(header));
    return cloud_import::audioHeader(ext, std::string_view(header, static_cast<size_t>(file.gcount())));
}

inline std::string failure(const char* e) { return "{\"ok\":false,\"error\":" + quote(e) + '}'; }
inline Json array() { Json out; out.type = Json::Arr; return out; }
inline Json number(double value) { Json out; out.type = Json::Num; out.num = value; return out; }

inline std::string officialList(const std::string& id, const std::string& rawPath) {
    const auto site = officialSite(id);
    if (!officialProvider(id) || relativePath(rawPath) != "/") return failure("官网导入仅包含已保存的单首音频");
    const auto data = dataDirectory();
    if (data.empty()) return failure("无法定位播放器目录");
    auto response = object();
    response.obj["ok"] = boolean(true);
    response.obj["path"] = str("/");
    auto& items = response.obj["items"];
    items = array();
    if (!site) return encode(response);
    const auto root = data / L"cloud-import" / site->id;
    std::error_code ec;
    if (!fs::exists(root, ec)) return ec ? failure("无法访问官网导入目录") : encode(response);
    if (crossesLink(data.parent_path(), fs::path(L"data") / L"cloud-import" / site->id))
        return failure("官网导入目录包含外部链接");
    for (fs::directory_iterator it(root, ec), end; it != end && !ec; it.increment(ec)) {
        if (!it->is_regular_file(ec) || crossesLink(root, it->path().filename()) || !isImportedAudio(it->path())) continue;
        const auto size = it->file_size(ec);
        if (ec) break;
        auto item = object();
        auto name = utf8Path(it->path().filename());
        item.obj["name"] = str(name.substr(name.size() > 37 && name[36] == '-' ? 37 : 0));
        item.obj["rel"] = str(std::move(name));
        item.obj["size"] = number(static_cast<double>(size));
        item.obj["is_dir"] = boolean(false);
        items.arr.push_back(std::move(item));
    }
    if (ec) return failure("无法访问官网导入目录");
    std::sort(items.arr.begin(), items.arr.end(), [](const Json& a, const Json& b) { return a["rel"].str < b["rel"].str; });
    return encode(response);
}

inline std::string officialFile(const std::string& id, const std::string& rawPath) {
    const auto site = officialSite(id);
    const auto relative = relativePath(rawPath);
    const auto data = dataDirectory();
    if (!site || data.empty() || !unambiguousWindowsPath(relative) || relative.find('/') != relative.npos) return {};
    const auto tail = fs::path(L"data") / L"cloud-import" / site->id / cloud_settings::utf8ToWide(relative);
    if (crossesLink(data.parent_path(), tail)) return {};
    const auto resolved = data.parent_path() / tail;
    std::error_code ec;
    return fs::is_regular_file(resolved, ec) && isImportedAudio(resolved) ? utf8Path(resolved) : std::string();
}
} // namespace cloud_library

class CloudLibrary {
    using Json = rta::net::Json;
public:
    struct Track {
        std::string path, relative, name, title, artist, album, albumArtist, origin, metadataSource;
        double bytes = 0, duration = 0;
    };
    using Tracks = std::vector<Track>;
    struct SnapshotAccount {
        std::string id, label, provider;
        std::shared_ptr<const Tracks> tracks;
        std::vector<std::shared_ptr<const Tracks>> preview;
        std::string sourceId;
        std::map<std::string, std::vector<std::string>> dirImages;
        std::vector<std::string> scannedScopes;
    };
private:
    static constexpr size_t maxTracksPerAccount = 100000;
    static constexpr size_t maxDirectories = 50000;
    static constexpr size_t maxStorageBytes = 128u << 20;
    struct Progress {
        std::string phase, scanMode = "directory";
        size_t directoriesScanned = 0, directoriesPending = 0, directoriesFailed = 0, pagesRead = 0;
        size_t tracksFound = 0, tracksAdded = 0, tracksRemoved = 0, tracksUnchanged = 0, tracksUpdated = 0;
        size_t recursivePages = 0, recursiveFallbacks = 0;
        bool checkpointSaved = true;
    };
    struct LibraryAccount {
        std::string id, label, provider, connectionMode, sourceId, status = "idle", error, errorCode;
        std::map<std::string, std::string, std::less<>> selections;
        std::map<std::string, std::string> nativeRoots;
        std::set<std::string> observedImports;
        std::shared_ptr<Tracks> tracks = std::make_shared<Tracks>();
        std::vector<std::shared_ptr<const Tracks>> preview;
        std::vector<std::shared_ptr<const Tracks>> treePreview;
        std::map<std::string, std::vector<std::string>> dirImages;
        std::vector<std::string> scannedScopes;
        Progress progress;
        double lastReadAt = 0;
        bool configured = false, canRelogin = false;
        bool recoveredOrdinaryCheckpoint = false;
        unsigned revision = 0;
        unsigned checkpointEpoch = 0;
        unsigned pendingGeneration = 0;
    };
    struct ScanJob {
        std::vector<std::string> ids;
        std::set<std::string> cancelled;
        std::map<std::string, std::shared_ptr<CloudCore::ScanReader>> readers;
    };
public:
    static CloudLibrary& instance() {
        CloudCore::instance();
        static CloudLibrary index;
        return index;
    }
    ~CloudLibrary() {
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (job_) for (const auto& id : job_->ids) cancelLocked(id, false);
        }
        if (worker_.joinable()) worker_.join();
    }

    // Published track storage is immutable while a library consumer holds a copy of these pointers.
    std::vector<SnapshotAccount> snapshotSince(unsigned& generation) {
        std::lock_guard<std::mutex> lock(mu_);
        loadLocked();
        if (generation == generation_) return {};
        generation = generation_;
        std::vector<SnapshotAccount> snapshot;
        for (const auto& [id, account] : accounts_) {
            if (account.tracks->empty() && account.preview.empty() && account.treePreview.empty()) continue;
            auto preview = account.preview;
            preview.insert(preview.end(), account.treePreview.begin(), account.treePreview.end());
            snapshot.push_back({id, account.label, account.provider, account.tracks, std::move(preview),
                                account.sourceId, account.dirImages, account.scannedScopes});
        }
        return snapshot;
    }

    void setIndexRefresh(void (*refresh)(bool)) { indexRefresh_.store(refresh); }

    unsigned generation() {
        std::lock_guard<std::mutex> lock(mu_);
        return generation_;
    }

    void notifyMetadataUpdated() {
        std::lock_guard<std::mutex> lock(mu_);
        changedLocked(false);
    }

    bool isScanActive() {
        std::lock_guard<std::mutex> lock(mu_);
        return job_ != nullptr;
    }

    std::string stateJson(unsigned appliedGeneration = std::numeric_limits<unsigned>::max(), unsigned failedGeneration = 0) {
        const auto accounts = configuredAccounts();
        std::lock_guard<std::mutex> lock(mu_);
        loadLocked();
        syncLocked(accounts);
        return cloud_registry::encode(stateLocked(appliedGeneration, failedGeneration));
    }

    void connectionChanged(const std::string& id) {
        if (id.empty()) return;
        const auto identity = CloudCore::instance().accountSourceId(id);
        const auto configured = configuredAccounts();
        std::lock_guard<std::mutex> lock(mu_);
        loadLocked();
        syncLocked(configured);
        const auto found = accounts_.find(id);
        if (found == accounts_.end() || identity.empty()) return;
        auto& account = found->second;
        if (!account.sourceId.empty() && account.sourceId != identity) {
            if (job_ && account.status == "running") cancelLocked(id);
            clearCheckpoint(account);
            clearCheckpoint(account, true);
            account.selections.clear();
            account.tracks = std::make_shared<Tracks>();
            account.preview.clear();
            account.treePreview.clear();
            account.progress = {};
            account.pendingGeneration = 0;
            account.status = "idle";
            account.error.clear();
            account.errorCode.clear();
            account.lastReadAt = 0;
            ++account.revision;
            changedLocked(true);
            account.pendingGeneration = generation_;
        }
        if (account.sourceId != identity) {
            account.sourceId = identity;
            if (!persistLocked()) account.error = "已重新绑定网盘，但选曲重置未能持久化";
        }
        if (account.errorCode == "openlist_reauth_required") {
            account.error.clear();
            account.errorCode.clear();
            account.status = account.lastReadAt > 0 ? "ready" : "idle";
        }
    }

    unsigned rememberImported(const std::string& filename) {
        using namespace cloud_library;
        const fs::path path(cloud_settings::utf8ToWide(filename));
        const auto data = dataDirectory();
        if (data.empty() || !path.is_absolute() || path.parent_path().parent_path() != data / L"cloud-import") return 0;
        const std::string id = "official:" + utf8Path(path.parent_path().filename());
        const auto site = officialSite(id);
        if (!site) return 0;
        const auto rel = utf8Path(path.filename());
        const auto exact = officialFile(id, rel);
        if (exact != filename) return 0;
        std::error_code ec;
        const auto size = fs::file_size(path, ec);
        if (ec) return 0;
        std::lock_guard<std::mutex> lock(mu_);
        loadLocked();
        if (addManagedImportLocked(*site, rel, importedTitle(rel), exact, static_cast<double>(size))) {
            persistLocked();
            changedLocked();
            accounts_.at(id).pendingGeneration = generation_;
        }
        return accounts_.at(id).pendingGeneration;
    }

    std::string listJson(const std::string& id, const std::string& path) {
        if (cloud_library::officialProvider(id)) {
            std::map<std::string, std::string> bindings;
            {
                std::lock_guard<std::mutex> lock(mu_);
                loadLocked();
                const auto it = accounts_.find(id);
                if (it != accounts_.end()) bindings = it->second.nativeRoots;
            }
            return localList(id, path, bindings);
        }
        return CloudCore::instance().listJson(path, id);
    }

    std::string listPageJson(const std::string& id, const std::string& raw, int offset) {
        using namespace cloud_library;
        const auto path = relativePath(raw);
        if (path.empty() || offset < 0 || offset > 1000000) return failure("无效的网盘目录或分页");
        if (officialProvider(id))
            return offset == 0 ? listJson(id, path) : failure("该目录没有下一页");
        auto& core = CloudCore::instance();
        const auto accountId = id.empty() ? rta::net::json_parse(core.configJson())["activeId"].str : id;
        const auto identity = core.accountSourceId(accountId);
        if (identity.empty()) return failure("无法确认该账户的挂载来源");
        CloudCore::ScanReader reader(core, accountId, identity);
        const auto parsed = reader.page(path, offset, false);
        if (!parsed["ok"].b || parsed["items"].type != Json::Arr) {
            auto safe = object();
            auto code = parsed["code"].str;
            if (code.empty()) code = "scan_read_error";
            safe.obj = {{"ok", boolean(false)}, {"code", str(code)}, {"error", str(scanError(code, 1))}};
            return encode(safe);
        }
        auto safe = object();
        safe.obj = {{"ok", boolean(true)}, {"path", str(path)}};
        for (const char* key : {"nextOffset", "total"})
            if (parsed[key].type == Json::Num) safe.obj[key] = parsed[key];
        auto& items = safe.obj["items"];
        items = array();
        for (const auto& item : parsed["items"].arr) {
            auto publicItem = object();
            for (const char* key : {"name", "rel", "size", "is_dir", "modified"})
                if (item.has(key)) publicItem.obj[key] = item[key];
            items.arr.push_back(std::move(publicItem));
        }
        return encode(safe);
    }
    std::string prepareJson(const std::string& id, const std::string& path) {
        using namespace cloud_library;
        if (!officialProvider(id)) return CloudCore::instance().prepareJson(path, id);
        std::string file;
        {
            std::lock_guard<std::mutex> lock(mu_);
            loadLocked();
            const auto it = accounts_.find(id);
            if (it != accounts_.end()) file = resolveLocal(path, it->second.nativeRoots, false);
        }
        if (file.empty()) file = officialFile(id, path);
        return file.empty() ? failure("官网下载的音频已不可用")
                            : "{\"ok\":true,\"mode\":\"local\",\"path\":" + quote(file) + '}';
    }

    std::string pickJson(const std::string& accountId, const std::string& kind) {
        using namespace cloud_library;
        const auto provider = officialProvider(accountId);
        if (!provider || (kind != "directory" && kind != "file")) return failure("请选择官网来源及文件类型");
        const auto grant = cloud_native_picker::pick(kind == "directory");
        if (grant.cancelled) return "{\"ok\":false,\"cancelled\":true}";
        std::error_code ec;
        const auto resolved = fs::canonical(grant.path, ec);
        if (!grant.path.is_absolute() || ec || resolved != grant.path || resolved == resolved.root_path() ||
            !isNativeVolume(resolved) ||
            crossesLink(resolved.root_path(), resolved.relative_path()))
            return failure("无法关联该路径，请选择实际下载位置");
        if (kind == "file" && (!fs::is_regular_file(resolved, ec) ||
            cloud_import::audioExtension(resolved.filename().wstring()).empty()))
            return failure("请选择受支持的音频");
        if (kind == "directory" && !fs::is_directory(resolved, ec))
            return failure("请选择实际的下载或同步文件夹");
        const auto configured = configuredAccounts();
        std::lock_guard<std::mutex> lock(mu_);
        loadLocked();
        syncLocked(configured);
        auto& account = accounts_.at(accountId);
        const auto previous = account;
        const auto value = utf8Path(resolved);
        std::string key;
        for (const auto& binding : account.nativeRoots) if (binding.second == value) key = binding.first;
        if (key.empty()) {
            if (account.nativeRoots.size() >= 128) return failure("该来源的本机位置已达上限");
            const auto id = newId();
            if (id.empty()) return failure("无法保存所选位置");
            key = "@local/" + id;
        }
        account.nativeRoots[key] = value;
        account.selections[key] = kind;
        ++account.revision;
        if (!persistLocked()) { account = previous; return failure("无法保存所选位置"); }
        if (job_ && account.status == "running") cancelLocked(accountId);
        changedLocked();
        return "{\"ok\":true}";
    }

    std::string selectJson(const std::string& id, const std::string& raw, const std::string& kind, bool selected) {
        using namespace cloud_library;
        auto list = array();
        auto change = object();
        change.obj = {{"path", str(raw)}, {"kind", str(kind)}, {"selected", boolean(selected)}};
        list.arr.push_back(std::move(change));
        return selectChanges(id, list);
    }

    std::string selectBatchJson(const std::string& id, const std::string& raw) {
        Json changes;
        if (!rta::net::json_parse_strict(raw, changes)) return cloud_library::failure("无效的选曲列表");
        return selectChanges(id, changes);
    }

    std::string selectChanges(const std::string& id, const Json& changes) {
        using namespace cloud_library;
        struct Change { std::string path, kind; bool selected; };
        if (id.empty() || changes.type != Json::Arr || changes.arr.empty() || changes.arr.size() > 8192)
            return failure("无效的选曲列表");
        std::vector<Change> validated;
        for (const auto& entry : changes.arr) {
            const auto& raw = entry["path"];
            const auto& selected = entry["selected"];
            const auto path = raw.type == Json::Str && !raw.str.empty() ? relativePath(raw.str) : std::string();
            const auto kind = entry["kind"].str;
            if (path.empty() || (kind != "file" && kind != "directory") ||
                (path == "/" && kind != "directory") || selected.type != Json::Bool)
                return failure("无效的选曲路径");
            validated.push_back({path, kind, selected.b});
        }
        const auto configured = configuredAccounts();
        const auto found = configured.find(id);
        if (found == configured.end()) return failure("找不到该网盘来源");
        const auto identity = officialProvider(id) ? std::string() : CloudCore::instance().accountSourceId(id);
        if (!officialProvider(id) && identity.empty() && std::any_of(validated.begin(), validated.end(),
            [](const Change& change) { return change.selected; })) return failure("无法确认该账户的挂载来源");
        std::lock_guard<std::mutex> lock(mu_);
        loadLocked();
        syncLocked(configured);
        auto& current = accounts_.at(id);
        auto account = current;
        if (!identity.empty() && !account.sourceId.empty() && account.sourceId != identity) {
            account.selections.clear();
            account.tracks = std::make_shared<Tracks>();
            account.lastReadAt = 0;
            account.status = "idle";
        }
        if (!identity.empty()) account.sourceId = identity;
        bool deselected = false;
        for (const auto& [path, kind, selected] : validated) {
            if (selected) {
                account.selections[path] = kind;
            } else {
                deselected = account.selections.erase(path) != 0 || deselected;
                if (account.nativeRoots.erase(path)) {
                    const auto prefix = path + '/';
                    for (auto it = account.selections.lower_bound(prefix);
                         it != account.selections.end() && it->first.starts_with(prefix);)
                        it = account.selections.erase(it);
                    deselected = true;
                }
            }
        }
        if (account.selections.size() > 4096) return failure("单个网盘的选曲上限为 4096 项");
        if (deselected && !account.tracks->empty()) {
            auto tracks = std::make_shared<Tracks>();
            tracks->reserve(account.tracks->size());
            std::copy_if(account.tracks->begin(), account.tracks->end(), std::back_inserter(*tracks), [&](const Track& track) {
                const auto& rel = track.relative;
                return covered(account, rel) &&
                    (rel.rfind("@local/", 0) != 0 || !resolveLocal(rel, account.nativeRoots, false).empty());
            });
            if (tracks->size() != account.tracks->size()) account.tracks = std::move(tracks);
        }
        if (account.selections == current.selections && account.nativeRoots == current.nativeRoots &&
            account.sourceId == current.sourceId) return "{\"ok\":true}";
        if (account.selections.empty()) account.status = "idle";
        account.preview.clear();
        account.treePreview.clear();
        account.pendingGeneration = 0;
        ++account.revision;
        ++account.checkpointEpoch;
        if (!persistLocked(&account)) return failure("无法保存网盘选择");
        account.recoveredOrdinaryCheckpoint = false;
        const bool indexChanged = current.tracks != account.tracks || !current.preview.empty() || !current.treePreview.empty();
        const bool cancelScan = job_ && current.status == "running";
        clearCheckpoint(current);
        clearCheckpoint(current, true);
        current = std::move(account);
        if (cancelScan) cancelLocked(id, false);
        if (indexChanged) {
            changedLocked(true);
            current.pendingGeneration = generation_;
        }
        return "{\"ok\":true}";
    }

    std::string scanJson(const std::string& id) {
        std::lock_guard<std::mutex> begin(startMu_);
        const auto configured = configuredAccounts();
        auto job = std::make_shared<ScanJob>();
        {
            std::lock_guard<std::mutex> lock(mu_);
            loadLocked();
            syncLocked(configured);
            if (job_) return cloud_library::failure("网盘正在扫描");
            if (!id.empty() && !accounts_.count(id)) return cloud_library::failure("找不到该网盘来源");
            for (auto& item : accounts_)
                if ((id.empty() || item.first == id) && !item.second.selections.empty()) job->ids.push_back(item.first);
            if (job->ids.empty()) return cloud_library::failure("请先选择要扫描的音频或目录");
            for (const auto& source : job->ids) {
                auto& account = accounts_.at(source);
                account.status = "running";
                account.error.clear();
                account.errorCode.clear();
                account.progress = {};
                account.progress.phase = "scanning";
                account.pendingGeneration = 0;
                if (!account.treePreview.empty()) {
                    account.treePreview.clear();
                    clearCheckpoint(account, true);
                    changedLocked(true);
                }
            }
            job_ = job;
        }
        if (worker_.joinable()) worker_.join();
        try { worker_ = std::thread([this, job] { runJob(job); }); }
        catch (...) {
            std::lock_guard<std::mutex> lock(mu_);
            for (const auto& source : job->ids) accounts_.at(source).status = "idle";
            job_.reset();
            return cloud_library::failure("无法启动扫描");
        }
        return "{\"ok\":true}";
    }

    std::string cancelJson(const std::string& id) {
        std::lock_guard<std::mutex> lock(mu_);
        if (job_) for (const auto& source : job_->ids) {
            if ((id.empty() || source == id) && accounts_.at(source).status == "running") {
                cancelLocked(source);
            }
        }
        return "{\"ok\":true}";
    }

private:
    std::mutex mu_, startMu_;
    bool loaded_ = false;
    unsigned generation_ = 1;
    std::map<std::string, LibraryAccount> accounts_;
    std::shared_ptr<ScanJob> job_;
    std::thread worker_;
    std::atomic<void (*)(bool)> indexRefresh_{nullptr};

    void cancelLocked(const std::string& id, bool discardCheckpoint = true) {
        job_->cancelled.insert(id);
        auto& account = accounts_.at(id);
        account.status = "cancelled";
        account.progress.phase = "cancelled";
        if (!account.preview.empty() || !account.treePreview.empty()) {
            account.preview.clear();
            account.treePreview.clear();
            changedLocked(true);
            account.pendingGeneration = generation_;
        }
        if (discardCheckpoint) {
            if (!account.recoveredOrdinaryCheckpoint) clearCheckpoint(account);
            clearCheckpoint(account, true);
        }
        if (const auto it = job_->readers.find(id); it != job_->readers.end()) it->second->cancel();
    }

    static bool isNativeVolume(const cloud_library::fs::path& path) {
        if (!path.is_absolute() || path.root_name().native().size() != 2) return false;
        const auto drive = GetDriveTypeW(path.root_path().c_str());
        return drive == DRIVE_FIXED || drive == DRIVE_REMOVABLE;
    }

    static std::string resolveLocal(const std::string& raw,
                                    const std::map<std::string, std::string>& grants, bool directory) {
        using namespace cloud_library;
        const auto relative = relativePath(raw);
        if (relative.rfind("@local/", 0) != 0 || !unambiguousWindowsPath(relative)) return {};
        const auto slash = relative.find('/', 7);
        const auto key = relative.substr(0, slash);
        const auto it = grants.find(key);
        if (it == grants.end()) return {};
        const fs::path granted(cloud_settings::utf8ToWide(it->second));
        if (!isNativeVolume(granted)) return {};
        const auto path = slash == relative.npos ? granted : granted / cloud_settings::utf8ToWide(relative.substr(slash + 1));
        if (crossesLink(path.root_path(), path.relative_path())) return {};
        std::error_code ec;
        if (directory) return fs::is_directory(path, ec) ? utf8Path(path) : std::string();
        return fs::is_regular_file(path, ec) && !cloud_import::audioExtension(path.filename().wstring()).empty()
            ? utf8Path(path) : std::string();
    }

    static std::string importedTitle(const std::string& filename) {
        return filename.substr(filename.size() > 37 && filename[36] == '-' ? 37 : 0);
    }

    static Track makeTrack(std::string path, std::string relative, const std::string& name,
                           double bytes, const char* origin) {
        return {std::move(path), std::move(relative), name, {}, {}, {}, {}, origin, {}, bytes, 0};
    }

    bool addManagedImportLocked(const cloud_import::Site& site, const std::string& relative,
                                const std::string& name, const std::string& file, double size) {
        using namespace cloud_library;
        const auto provider = utf8Path(fs::path(site.id));
        const auto id = "official:" + provider;
        auto& account = accounts_[id];
        if (account.id.empty()) {
            account.id = id;
            account.provider = provider;
            account.label = utf8Path(fs::path(site.label)) + " · 官网或本机导入";
        }
        if (account.observedImports.size() >= 50000 || !account.observedImports.insert(relative).second) return false;
        if (account.selections.size() >= 4096) return false;
        account.selections[relative] = "file";
        ++account.revision;
        if (std::none_of(account.tracks->begin(), account.tracks->end(), [&](const Track& track) {
            return track.relative == relative;
        })) {
            if (account.tracks.use_count() != 1) account.tracks = std::make_shared<Tracks>(*account.tracks);
            account.tracks->push_back(makeTrack(file, relative, name, size, "official"));
        }
        account.lastReadAt = static_cast<double>(std::time(nullptr));
        if (account.status != "running") account.status = "ready";
        return true;
    }

    void seedManagedImportsLocked() {
        using namespace cloud_library;
        bool changed = false;
        for (const auto& site : cloud_import::sites) {
            const auto id = "official:" + utf8Path(fs::path(site.id));
            const auto listing = rta::net::json_parse(officialList(id, "/"));
            for (const auto& item : listing["items"].arr) {
                const auto rel = item["rel"].str;
                const auto file = officialFile(id, rel);
                if (!file.empty())
                    changed = addManagedImportLocked(site, rel, item["name"].str, file, item["size"].n()) || changed;
            }
        }
        if (changed) {
            persistLocked();
            changedLocked();
        }
    }

    static std::string localList(const std::string& id, const std::string& raw,
                                 const std::map<std::string, std::string>& grants) {
        using namespace cloud_library;
        const auto path = relativePath(raw);
        if (path.empty()) return failure("无效的本机来源路径");
        auto result = path == "/" ? rta::net::json_parse(officialList(id, raw)) : object();
        if (path == "/" && !result["ok"].b) return encode(result);
        result.obj["ok"] = boolean(true);
        result.obj["path"] = str(path);
        auto& items = result.obj["items"];
        if (items.type != Json::Arr) items = array();
        const auto append = [&](const std::string& relative, const std::string& name,
                                bool isDirectory, uintmax_t bytes, const char* origin = "local") {
            auto item = object();
            item.obj["name"] = str(name);
            item.obj["rel"] = str(relative);
            item.obj["size"] = number(static_cast<double>(bytes));
            item.obj["is_dir"] = boolean(isDirectory);
            item.obj["origin"] = str(origin);
            items.arr.push_back(std::move(item));
        };
        if (path == "/") {
            if (!grants.empty()) append("@local", "已选择的本机文件和目录", true, 0);
        } else if (path == "@local") {
            for (const auto& [rel, selected] : grants) {
                const auto dir = resolveLocal(rel, grants, true);
                const auto file = dir.empty() ? resolveLocal(rel, grants, false) : std::string();
                const fs::path name(cloud_settings::utf8ToWide(selected));
                std::error_code ec;
                if (dir.empty() && file.empty()) {
                    append(rel, utf8Path(name.filename()), true, 0);
                    continue;
                }
                const auto size = file.empty() ? 0 : fs::file_size(name, ec);
                if (!ec) append(rel, utf8Path(name.filename()), !dir.empty(), size);
            }
        } else {
            const auto folder = resolveLocal(path, grants, true);
            if (folder.empty()) return failure("已选择的本机位置已不可读取");
            const fs::path base(cloud_settings::utf8ToWide(folder));
            std::error_code error;
            for (fs::directory_iterator it(base, error), end; it != end && !error; it.increment(error)) {
                const auto name = utf8Path(it->path().filename());
                const auto rel = path + '/' + name;
                if (relativePath(rel) != rel || crossesLink(base, it->path().filename())) continue;
                if (it->is_directory(error)) append(rel, name, true, 0);
                else if (it->is_regular_file(error) && !cloud_import::audioExtension(it->path().filename().wstring()).empty()) {
                    const auto size = it->file_size(error);
                    if (!error) append(rel, name, false, size);
                }
            }
            if (error) return failure("已选择的本机位置已不可读取");
        }
        return encode(result);
    }

    static std::map<std::string, LibraryAccount> configuredAccounts() {
        using namespace cloud_library;
        std::map<std::string, LibraryAccount> found;
        const auto service = rta::net::json_parse(CloudCore::instance().configJson());
        for (const auto& item : service["accounts"].arr) {
            LibraryAccount account;
            account.id = item["id"].str;
            account.label = item["label"].str;
            account.provider = item["provider"].str;
            account.connectionMode = item["connectionMode"].str;
            account.canRelogin = item["canRelogin"].b;
            account.configured = true;
            if (!account.id.empty()) found.emplace(account.id, account);
        }
        for (const auto& provider : cloud_providers::all()) {
            const std::string id = "official:" + std::string(provider.id);
            if (!officialProvider(id)) continue;
            LibraryAccount account;
            account.provider = provider.id;
            account.id = id;
            account.label = std::string(provider.label) + " · 官网或本机导入";
            found.emplace(account.id, account);
        }
        return found;
    }

    void syncLocked(const std::map<std::string, LibraryAccount>& configured) {
        for (const auto& [id, account] : configured) {
            auto [it, inserted] = accounts_.try_emplace(id, account);
            if (inserted || it->second.label != account.label || it->second.provider != account.provider ||
                it->second.configured != account.configured || it->second.connectionMode != account.connectionMode ||
                it->second.canRelogin != account.canRelogin) {
                if (!it->second.tracks->empty() && (it->second.label != account.label ||
                                                    it->second.provider != account.provider))
                    changedLocked();
                it->second.label = account.label;
                it->second.provider = account.provider;
                it->second.configured = account.configured;
                it->second.connectionMode = account.connectionMode;
                it->second.canRelogin = account.canRelogin;
            }
        }
    }

    static bool covered(const LibraryAccount& account, const std::string& path) {
        if (account.selections.contains(path)) return true;
        const std::string_view name(path);
        for (size_t end = name.find('/'); end != name.npos; end = name.find('/', end + 1)) {
            const auto it = account.selections.find(name.substr(0, end));
            if (it != account.selections.end() && it->second == "directory") return true;
        }
        const auto root = account.selections.find("/");
        if (root != account.selections.end() && root->second == "directory") return true;
        return false;
    }

    static Json accountJson(const LibraryAccount& account, bool persistent) {
        using namespace cloud_library;
        auto item = object();
        auto& fields = item.obj;
        fields["id"] = str(account.id);
        fields["label"] = str(account.label);
        fields["provider"] = str(account.provider);
        fields["status"] = str(account.status);
        fields["error"] = str(account.error);
        if (!account.errorCode.empty()) fields["errorCode"] = str(account.errorCode);
        fields["trackCount"] = number(static_cast<double>(account.tracks->size()));
        if (!persistent) {
            size_t published = account.tracks->size();
            for (const auto& chunk : account.preview) published += chunk->size();
            for (const auto& chunk : account.treePreview) published += chunk->size();
            fields["publishedTrackCount"] = number(published);
        }
        fields["official"] = boolean(officialProvider(account.id) != nullptr);
        if (!account.connectionMode.empty()) fields["connectionMode"] = str(account.connectionMode);
        else if (account.configured && !officialProvider(account.id)) fields["authorizationStatus"] = str("configured");
        if (account.canRelogin) fields["canRelogin"] = boolean(true);
        if (account.lastReadAt > 0) fields["lastReadAt"] = number(account.lastReadAt);
        if (persistent) {
            fields["sourceId"] = str(account.sourceId);
            fields["checkpointEpoch"] = number(account.checkpointEpoch);
            auto& roots = fields["nativeRoots"];
            roots = object();
            for (const auto& [path, absolute] : account.nativeRoots) roots.obj[path] = str(absolute);
            auto& seen = fields["observedImports"];
            seen = array();
            for (const auto& path : account.observedImports) seen.arr.push_back(str(path));
            if (!account.scannedScopes.empty()) {
                auto& scopes = fields["scannedScopes"];
                scopes = array();
                for (const auto& scope : account.scannedScopes) scopes.arr.push_back(str(scope));
            }
            if (!account.dirImages.empty()) {
                auto& imgs = fields["dirImages"];
                imgs = object();
                for (const auto& [dir, names] : account.dirImages) {
                    if (names.empty()) continue;
                    auto arr = array();
                    for (const auto& name : names) arr.arr.push_back(str(name));
                    imgs.obj[dir] = std::move(arr);
                }
            }
        }
        if (!persistent && !account.progress.phase.empty()) {
            const auto& progress = account.progress;
            auto value = object();
            value.obj = {{"phase", str(progress.phase)}, {"directoriesScanned", number(progress.directoriesScanned)},
                         {"directoriesPending", number(progress.directoriesPending)}, {"directoriesFailed", number(progress.directoriesFailed)},
                         {"pagesRead", number(progress.pagesRead)}, {"tracksFound", number(progress.tracksFound)},
                         {"tracksAdded", number(progress.tracksAdded)}, {"tracksRemoved", number(progress.tracksRemoved)},
                         {"tracksUnchanged", number(progress.tracksUnchanged)}, {"tracksUpdated", number(progress.tracksUpdated)},
                         {"checkpointSaved", boolean(progress.checkpointSaved)}, {"scanMode", str(progress.scanMode)},
                         {"recursivePages", number(progress.recursivePages)}, {"recursiveFallbacks", number(progress.recursiveFallbacks)}};
            fields["progress"] = std::move(value);
        }
        size_t files = 0;
        for (const auto& selection : account.selections) if (selection.second == "file") ++files;
        fields["selectedFileCount"] = number(static_cast<double>(files));
        fields["selectedDirectoryCount"] = number(static_cast<double>(account.selections.size() - files));
        auto& selections = fields["selections"];
        selections = array();
        for (const auto& [path, kind] : account.selections) {
            auto selection = object();
            selection.obj["path"] = str(path);
            selection.obj["kind"] = str(kind);
            const auto grant = account.nativeRoots.find(path);
            if (grant != account.nativeRoots.end())
                selection.obj["label"] = str(utf8Path(fs::path(cloud_settings::utf8ToWide(grant->second)).filename()));
            selections.arr.push_back(std::move(selection));
        }
        return item;
    }

    Json stateLocked(unsigned appliedGeneration, unsigned failedGeneration) {
        using namespace cloud_library;
        auto result = object();
        result.obj["ok"] = boolean(true);
        result.obj["generation"] = number(generation_);
        bool busy = job_ != nullptr;
        auto& accounts = result.obj["accounts"];
        accounts = array();
        for (const auto& item : accounts_) {
            auto state = accountJson(item.second, false);
            const auto& account = item.second;
            if (account.pendingGeneration > appliedGeneration) {
                if (state["progress"].type != Json::Obj) state.obj["progress"] = object();
                if (account.pendingGeneration <= failedGeneration) {
                    state.obj["status"] = str("error");
                    state.obj["errorCode"] = str("cloud_index_failed");
                    state.obj["error"] = str("曲库未能刷新，已保留上一次可用视图");
                    state.obj["progress"].obj["phase"] = str("error");
                } else {
                    state.obj["status"] = str("running");
                    state.obj["progress"].obj["phase"] = str("saving");
                    busy = true;
                }
            }
            accounts.arr.push_back(std::move(state));
        }
        result.obj["busy"] = boolean(busy);
        return result;
    }
    void changedLocked(bool invalidated = false) {
        ++generation_;
        if (const auto refresh = indexRefresh_.load()) refresh(invalidated);
    }
    static cloud_library::fs::path storagePath() {
        const auto data = cloud_library::dataDirectory();
        return data.empty() ? cloud_library::fs::path() : data / L"cloud-library.json";
    }
    static cloud_library::fs::path checkpointPath(const LibraryAccount& account, bool tree) {
        using namespace cloud_library;
        if (officialProvider(account.id) || account.sourceId.size() != 32 ||
            account.sourceId.find_first_not_of("0123456789abcdef") != std::string::npos) return {};
        const auto data = dataDirectory();
        return data.empty() ? fs::path() :
            data / (L"cloud-library-" + cloud_settings::utf8ToWide(account.sourceId) + L"-" +
                    std::to_wstring(account.checkpointEpoch) + (tree ? L".tree.jsonl" : L".jsonl"));
    }

    static bool writeCheckpoint(const LibraryAccount& account, const Tracks& tracks, bool tree = false) {
        using namespace cloud_library;
        const auto file = checkpointPath(account, tree);
        if (file.empty()) return true;
        const auto& data = file.parent_path();
        if (crossesLink(data.parent_path(), L"data")) return false;
        if (GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES && crossesLink(data, file.filename()))
            return false;
        std::string lines = "\n"; // Keep the next batch readable if an earlier write was interrupted mid-line.
        for (const auto& track : tracks) {
            appendStoredTrack(lines, track, account.id);
            lines += '\n';
            if (lines.size() > maxStorageBytes) return false;
        }
        const HANDLE out = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
        if (out == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER size;
        DWORD written = 0;
        const bool ok = GetFileSizeEx(out, &size) && size.QuadPart >= 0 &&
            static_cast<uint64_t>(size.QuadPart) + lines.size() <= maxStorageBytes &&
            SetFilePointerEx(out, {}, nullptr, FILE_END) &&
            WriteFile(out, lines.data(), static_cast<DWORD>(lines.size()), &written, nullptr) &&
            written == lines.size() && FlushFileBuffers(out);
        CloseHandle(out);
        return ok;
    }

    static void clearCheckpoint(const LibraryAccount& account, bool tree = false) {
        const auto file = checkpointPath(account, tree);
        if (!file.empty() && !cloud_library::crossesLink(file.parent_path().parent_path(), file.lexically_relative(file.parent_path().parent_path())))
            DeleteFileW(file.c_str());
    }

    static void appendStoredTrack(std::string& json, const Track& track, const std::string& id) {
        using namespace cloud_library;
        json += "{\"path\":" + quote(track.path) + ",\"relative\":" + quote(track.relative) + ",\"name\":" + quote(track.name) +
                ",\"accountId\":" + quote(id) + ",\"origin\":" + quote(track.origin) + ",\"size\":" + encode(number(track.bytes));
        const auto append = [&](const char* key, const std::string& value) {
            if (!value.empty()) json += ',' + quote(key) + ':' + quote(value);
        };
        append("title", track.title);
        append("artist", track.artist);
        append("album", track.album);
        append("albumArtist", track.albumArtist);
        append("metadataSource", track.metadataSource);
        if (track.duration > 0) json += ",\"duration\":" + encode(number(track.duration));
        json += '}';
    }

    bool persistLocked(const LibraryAccount* overrideAccount = nullptr) {
        using namespace cloud_library;
        const auto target = storagePath();
        if (target.empty()) return false;
        std::error_code ec;
        fs::create_directory(target.parent_path(), ec);
        if (ec || crossesLink(target.parent_path().parent_path(), L"data")) return false;
        if (fs::exists(target, ec) && crossesLink(target.parent_path(), target.filename())) return false;
        const auto nonce = newId();
        if (nonce.empty()) return false;
        const auto temp = target.parent_path() / (L"cloud-library-" + cloud_settings::utf8ToWide(nonce) + L".tmp");
        std::string json = "{\"ok\":true,\"accounts\":[";
        bool firstAccount = true;
        for (const auto& [id, current] : accounts_) {
            const auto& account = overrideAccount && overrideAccount->id == id ? *overrideAccount : current;
            if (!firstAccount) json += ',';
            firstAccount = false;
            auto header = encode(accountJson(account, true));
            header.pop_back();
            json += header + ",\"tracks\":[";
            bool firstTrack = true;
            for (const auto& track : *account.tracks) {
                if (!firstTrack) json += ',';
                firstTrack = false;
                appendStoredTrack(json, track, id);
                if (json.size() > maxStorageBytes) return false;
            }
            json += "]}";
        }
        json += "]}";
        if (json.size() > maxStorageBytes) return false;
        const HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        bool ok = WriteFile(file, json.data(), static_cast<DWORD>(json.size()), &written, nullptr) &&
            written == json.size() && FlushFileBuffers(file);
        CloseHandle(file);
        ok = ok && atomic_replace(temp, target);
        if (!ok) DeleteFileW(temp.c_str());
        return ok;
    }
    void loadLocked() {
        if (loaded_) return;
        loaded_ = true;
        restoreLocked();
        std::vector<LibraryAccount> recovered;
        for (auto& [id, account] : accounts_) {
            restoreCheckpoint(account, true);
            if (!account.recoveredOrdinaryCheckpoint || !account.treePreview.empty()) continue;
            recovered.push_back(account);
            ++account.checkpointEpoch;
        }
        if (!recovered.empty()) {
            if (persistLocked()) for (const auto& account : recovered) {
                accounts_.at(account.id).recoveredOrdinaryCheckpoint = false;
                clearCheckpoint(account);
            } else for (const auto& account : recovered) {
                accounts_.at(account.id).checkpointEpoch = account.checkpointEpoch;
            }
        }
        seedManagedImportsLocked();
    }
    static Track restoreTrack(const LibraryAccount& account, const Json& track) {
        using namespace cloud_library;
        auto path = relativePath(track["relative"].str);
        if (path.empty() || path == "/" || !covered(account, path) || track["accountId"].str != account.id) return {};
        if (!officialProvider(account.id)) {
            if (account.sourceId.empty() || track["path"].str != "rlcloud://" + account.sourceId + '/' + path) return {};
        } else {
            auto resolved = resolveLocal(path, account.nativeRoots, false);
            if (resolved.empty()) resolved = officialFile(account.id, path);
            if (resolved.empty() || resolved != track["path"].str) return {};
        }
        return {track["path"].str, std::move(path), track["name"].str, track["title"].str, track["artist"].str,
                track["album"].str, track["albumArtist"].str, track["origin"].str, track["metadataSource"].str,
                track["size"].n(), track["duration"].n()};
    }

    static void restoreCheckpoint(LibraryAccount& account, bool tree = false) {
        using namespace cloud_library;
        const auto path = checkpointPath(account, tree);
        if (path.empty() || crossesLink(path.parent_path().parent_path(), path.lexically_relative(path.parent_path().parent_path())))
            return;
        std::error_code error;
        if (fs::file_size(path, error) > maxStorageBytes || error) return;
        std::ifstream stream(path, std::ios::binary);
        auto provisional = tree ? std::make_shared<Tracks>() : nullptr;
        auto& records = tree ? *provisional : *account.tracks;
        const size_t baseCount = tree ? account.tracks->size() : 0;
        const size_t before = records.size();
        std::unordered_set<std::string> seen;
        for (const auto& track : *account.tracks) seen.insert(track.path);
        for (std::string line; baseCount + records.size() < maxTracksPerAccount && std::getline(stream, line);) {
            Json row;
            if (!rta::net::json_parse_strict(line, row)) continue;
            auto track = restoreTrack(account, row);
            if (track.path.empty() || !seen.insert(track.path).second) continue;
            records.push_back(std::move(track));
        }
        if (records.size() == before) return;
        account.progress.tracksAdded += records.size() - before;
        account.progress.phase = "recovered";
        if (tree) account.treePreview.push_back(std::move(provisional));
        else account.recoveredOrdinaryCheckpoint = true;
    }

    void restoreLocked() {
        using namespace cloud_library;
        const auto path = storagePath();
        if (path.empty() || crossesLink(path.parent_path().parent_path(), fs::path(L"data") / path.filename())) return;
        std::error_code error;
        if (fs::file_size(path, error) > maxStorageBytes || error) return;
        std::ifstream stream(path, std::ios::binary);
        std::ostringstream content;
        content << stream.rdbuf();
        Json stored;
        if (!rta::net::json_parse_strict(content.str(), stored)) return;
        for (const auto& value : stored["accounts"].arr) {
            LibraryAccount account;
            account.id = value["id"].str;
            account.label = value["label"].str;
            account.provider = value["provider"].str;
            account.sourceId = value["sourceId"].str;
            const auto epoch = value["checkpointEpoch"].n();
            if (epoch >= 0 && epoch <= std::numeric_limits<unsigned>::max())
                account.checkpointEpoch = static_cast<unsigned>(epoch);
            if (!officialProvider(account.id) && !account.sourceId.empty()) {
                const auto current = CloudCore::instance().accountSourceId(account.id);
                if (!current.empty() && current != account.sourceId) continue;
            }
            account.lastReadAt = value["lastReadAt"].n();
            if (officialSite(account.id)) for (const auto& item : value["observedImports"].arr) {
                const auto path = relativePath(item.str);
                if (path != "/" && !path.empty() && path.find('/') == path.npos) account.observedImports.insert(path);
            }
            if (officialProvider(account.id)) for (const auto& [key, path] : value["nativeRoots"].obj) {
                if (key.rfind("@local/", 0) == 0 && relativePath(key) == key && path.type == Json::Str &&
                    fs::path(cloud_settings::utf8ToWide(path.str)).is_absolute())
                    account.nativeRoots[key] = path.str;
            }
            for (const auto& item : value["selections"].arr) {
                const auto path = relativePath(item["path"].str);
                const auto kind = item["kind"].str;
                if (!path.empty() && (kind == "directory" || kind == "file")) account.selections[path] = kind;
            }
            account.tracks->reserve(value["tracks"].arr.size());
            for (const auto& track : value["tracks"].arr) {
                auto restored = restoreTrack(account, track);
                if (!restored.path.empty()) account.tracks->push_back(std::move(restored));
            }
            for (const auto& scope : value["scannedScopes"].arr) {
                const auto clean = relativePath(scope.str);
                if (!clean.empty()) account.scannedScopes.push_back(clean == "/" ? "/" : "/" + clean);
            }
            for (const auto& [rawDir, list] : value["dirImages"].obj) {
                if (list.type != Json::Arr) continue;
                const auto clean = relativePath(rawDir);
                if (clean.empty()) continue;
                const std::string key = clean == "/" ? "/" : "/" + clean;
                auto& names = account.dirImages[key];
                for (const auto& entry : list.arr) {
                    if (!entry.str.empty() && imageName(entry.str)) names.push_back(entry.str);
                }
                if (names.empty()) account.dirImages.erase(key);
            }
            account.status = account.lastReadAt > 0 ? "ready" : "idle";
            if (value["status"].str == "error") {
                account.status = "error";
                account.error = value["error"].str;
                account.errorCode = value["errorCode"].str;
            }
            if (!account.id.empty()) {
                restoreCheckpoint(account);
                accounts_.emplace(account.id, std::move(account));
            }
        }
    }

    bool cancelled(const ScanJob& job, const std::string& id) {
        std::lock_guard<std::mutex> lock(mu_);
        return job.cancelled.count(id) != 0;
    }

    static std::string parentOf(const std::string& path) {
        const auto slash = path.find_last_of('/');
        return slash == path.npos ? "/" : path.substr(0, slash);
    }

    static bool underSelectedDirectory(const LibraryAccount& account, const std::string& path) {
        if (path == "/") return false;
        for (auto parent = parentOf(path); ; parent = parentOf(parent)) {
            const auto it = account.selections.find(parent);
            if (it != account.selections.end() && it->second == "directory") return true;
            if (parent == "/") return false;
        }
    }

    struct ScanResult {
        Tracks tracks, unpublished;
        Progress progress;
        std::string code;
        std::map<std::string, std::vector<std::string>> dirImages;
        std::vector<std::string> scannedScopes;
    };

    struct TreeTrack {
        std::string relative, name;
        double bytes;
    };

    struct TreeListing {
        std::vector<TreeTrack> tracks;
        std::map<std::string, std::vector<std::string>> dirImages;
        size_t directories = 1;
        std::string error;
    };

    static bool descendantOf(std::string_view entry, std::string_view directory) {
        return directory == "/" ? entry != "/" : entry.size() > directory.size() &&
            entry.starts_with(directory) && entry[directory.size()] == '/';
    }

    static bool audioName(const std::string& name) {
        return !cloud_import::audioExtension(cloud_settings::utf8ToWide(name)).empty();
    }

    static bool imageName(const std::string& name) {
        if (name.empty() || name.find_first_of("/\\\r\n\0") != std::string::npos) return false;
        const auto dot = name.rfind('.');
        if (dot == std::string::npos) return false;
        std::string ext = name.substr(dot + 1);
        for (char& ch : ext) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        return ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "webp" || ext == "gif" || ext == "bmp";
    }

    static std::string scopeDirKey(const std::string& dir) {
        if (dir.empty() || dir == "/") return "/";
        return dir.front() == '/' ? dir : ('/' + dir);
    }

    static std::string scanError(const std::string& code, size_t failed) {
        if (code == "scan_track_limit") return "已达到每个网盘 100,000 首曲目的读取上限，保留了原有与已读到的曲目";
        if (code == "scan_directory_limit") return "已达到每个网盘 50,000 个目录的读取上限，保留了原有与已读到的曲目";
        if (code == "scan_page_limit") return "目录超过 1,000,000 项，保留了原有与已读到的曲目";
        if (code == "openlist_reauth_required") return "OpenList 登录已失效，请重新登录，已保留原有与已读到的曲目";
        if (code == "openlist_rate_limited") return "网盘请求过于频繁，请稍后重试，已保留原有与已读到的曲目";
        if (code == "openlist_permission_denied" || code == "openlist_access_rejected")
            return "网盘拒绝了读取，请检查授权范围，已保留原有与已读到的曲目";
        if (code == "openlist_renew_unavailable") return "网盘续期服务暂不可用，请稍后重试，已保留原有与已读到的曲目";
        if (code == "openlist_network_error" || code == "scan_timeout")
            return "部分网盘目录连接超时或中断，已保留原有与已读到的曲目";
        if (code == "scan_listing_changed") return "读取期间网盘目录发生变化，请重试，已保留原有与已读到的曲目";
        if (code == "scan_unavailable") return "无法连接网盘挂载，请检查网盘连接，已保留原有曲目";
        return std::to_string(failed) + " 个目录或选曲位置暂无法读取，已保留原有与已读到的曲目";
    }

    bool publishProgress(const LibraryAccount& account, const ScanJob& job, ScanResult& result, bool preview,
                         Tracks* treePreview = nullptr, bool clearTree = false) {
        bool changed = false;
        bool invalidated = false;
        {
            std::lock_guard<std::mutex> lock(mu_);
            auto& current = accounts_.at(account.id);
            if (job.cancelled.contains(account.id) || current.revision != account.revision) return false;
            if (clearTree && !current.treePreview.empty()) {
                current.treePreview.clear();
                changed = true;
                invalidated = !preview;
            }
            if (treePreview && !treePreview->empty()) {
                if (!writeCheckpoint(account, *treePreview, true)) result.progress.checkpointSaved = false;
                current.treePreview.push_back(std::make_shared<Tracks>(std::move(*treePreview)));
                treePreview->clear();
                changed = true;
            }
            bool durable = true;
            if (preview) {
                durable = writeCheckpoint(account, result.unpublished);
                if (!durable) result.progress.checkpointSaved = false;
                current.preview.push_back(std::make_shared<Tracks>(std::move(result.unpublished)));
                result.unpublished.clear();
                changed = true;
            }
            if (clearTree && durable) clearCheckpoint(account, true);
            if (changed) changedLocked(invalidated);
            current.progress = result.progress;
        }
        return true;
    }

    TreeListing collectTree(const LibraryAccount& account, const ScanJob& job, CloudCore::ScanReader& reader,
                            const std::string& scope, const Json& anchor, ScanResult& result) {
        using cloud_library::relativePath;
        using Clock = std::chrono::steady_clock;
        TreeListing tree;
        std::unordered_set<std::string> cursors{"0"}, listed, directories, populated;
        std::unordered_set<std::string_view> committed;
        committed.reserve(account.tracks->size());
        for (const auto& track : *account.tracks) committed.insert(track.relative);
        Tracks preview;
        size_t batchesPublished = 0;
        auto lastPreview = Clock::now();
        const auto foundBefore = result.progress.tracksFound;
        std::string cursor = "0";
        auto fail = [&](std::string code) {
            result.progress.tracksFound = foundBefore;
            return TreeListing{{}, {}, 1, std::move(code)};
        };
        auto waitInterruptibly = [&](int totalMs) -> bool {
            for (int waited = 0; waited < totalMs; waited += 200) {
                if (cancelled(job, account.id)) return false;
                const int step = std::min(200, totalMs - waited);
                std::this_thread::sleep_for(std::chrono::milliseconds(step));
            }
            return !cancelled(job, account.id);
        };
        int pacingMs = 0;
        int throttleHits = 0;
        int retryAtCursor = 0;
        static constexpr int kRateBackoffMs[] = {4000, 8000, 12000, 15000, 20000, 25000, 25000};
        for (;;) {
            if (cancelled(job, account.id)) return fail("scan_cancelled");
            if (pacingMs > 0 && !waitInterruptibly(pacingMs)) return fail("scan_cancelled");
            const auto page = reader.treePage(scope, cursor);
            if (!page["ok"].b || page["items"].type != Json::Arr) {
                const std::string code = page["code"].str.empty() ? "scan_recursive_unavailable" : page["code"].str;
                if ((code == "openlist_rate_limited" && retryAtCursor < static_cast<int>(std::size(kRateBackoffMs))) ||
                    (code == "scan_timeout" && retryAtCursor < 2)) {
                    const int waitMs = code == "openlist_rate_limited" ? kRateBackoffMs[retryAtCursor] : 3000;
                    ++retryAtCursor;
                    if (code == "openlist_rate_limited") {
                        ++throttleHits;
                        pacingMs = throttleHits >= 2 ? 4200 : 2500;
                    }
                    result.progress.phase = "waiting";
                    if (!publishProgress(account, job, result, false)) return fail("scan_cancelled");
                    if (!waitInterruptibly(waitMs)) return fail("scan_cancelled");
                    result.progress.phase = "scanning";
                    publishProgress(account, job, result, false);
                    continue;
                }
                return fail(code);
            }
            retryAtCursor = 0;
            ++result.progress.pagesRead;
            for (const auto& item : page["items"].arr) {
                auto child = relativePath(item["rel"].str);
                if (child.empty() || !descendantOf(child, scope) || item["is_dir"].type != Json::Bool ||
                    child.substr(child.find_last_of('/') + 1) != item["name"].str || !listed.insert(child).second)
                    return fail("scan_recursive_incomplete");
                if (listed.size() > 1000000) return fail("scan_page_limit");
                if (item["is_dir"].b) directories.insert(child);
                for (auto parent = parentOf(child); parent != scope; parent = parentOf(parent)) {
                    directories.insert(parent);
                    if (!populated.insert(parent).second) break;
                }
                if (directories.size() + result.progress.directoriesScanned + 1 > maxDirectories)
                    return fail("scan_directory_limit");
                if (!item["is_dir"].b && audioName(item["name"].str)) {
                    if (tree.tracks.size() + result.tracks.size() >= maxTracksPerAccount)
                        return fail("scan_track_limit");
                    tree.tracks.push_back({std::move(child), item["name"].str, item["size"].n()});
                    const auto& track = tree.tracks.back();
                    if (!committed.contains(track.relative))
                        preview.push_back(makeTrack("rlcloud://" + account.sourceId + '/' + track.relative,
                                                   track.relative, track.name, track.bytes, "remote"));
                } else if (!item["is_dir"].b && imageName(item["name"].str) &&
                           item["size"].n() > 0 && item["size"].n() <= 24.0 * 1024.0 * 1024.0) {
                    tree.dirImages[scopeDirKey(parentOf(child))].push_back(item["name"].str);
                }
            }
            const auto& next = page["nextCursor"];
            if (next.type != Json::Null && (next.type != Json::Str || next.str.empty() || next.str.size() > 20 ||
                next.str.find_first_not_of("0123456789") != next.str.npos || !cursors.insert(next.str).second))
                return fail("scan_recursive_incomplete");
            if (cursors.size() > 4096) return fail("scan_page_limit");
            ++result.progress.recursivePages;
            result.progress.tracksFound = foundBefore + tree.tracks.size();
            const auto now = Clock::now();
            const bool publish = !preview.empty() && (!batchesPublished ||
                preview.size() >= 1000 ||
                now - lastPreview >= std::chrono::seconds(2));
            if (!publishProgress(account, job, result, false, publish ? &preview : nullptr))
                return fail("scan_cancelled");
            if (publish) {
                ++batchesPublished;
                lastPreview = now;
            }
            if (next.type == Json::Null) break;
            cursor = next.str;
        }
        // A prior catalog is an additional completeness witness. Confirm all
        // removals through the ordinary directory walk instead of ListAll.
        for (const auto& old : *account.tracks)
            if (descendantOf(old.relative, scope) && !listed.contains(old.relative))
                return fail("scan_recursive_incomplete");
        for (const auto& item : anchor["items"].arr) {
            const auto child = relativePath(item["rel"].str);
            if (parentOf(child) != scope || child.empty()) continue;
            if (!item["is_dir"].b) {
                if (!listed.contains(child)) return fail("scan_recursive_incomplete");
            } else if (!populated.contains(child)) {
                // ListAll can omit empty folders. Probe only the branches with
                // no descendant in the listing, never sibling or ancestor paths.
                if (cancelled(job, account.id)) return fail("scan_cancelled");
                const auto check = reader.page(child, 0);
                if (!check["ok"].b || check["items"].type != Json::Arr)
                    return fail(check["code"].str.empty() ? "scan_recursive_incomplete" : check["code"].str);
                ++result.progress.pagesRead;
                if (!check["items"].arr.empty() || check["nextOffset"].ok()) return fail("scan_recursive_incomplete");
                directories.insert(child);
            }
        }
        result.progress.tracksFound = foundBefore;
        tree.directories += directories.size();
        return tree;
    }

    void collect(const LibraryAccount& account, ScanJob& job, ScanResult& result) {
        using namespace cloud_library;
        using Clock = std::chrono::steady_clock;
        const bool official = officialProvider(account.id) != nullptr;
        std::shared_ptr<CloudCore::ScanReader> reader;
        if (!official) {
            if (account.sourceId.empty()) { result.code = "scan_unavailable"; return; }
            reader = std::make_shared<CloudCore::ScanReader>(CloudCore::instance(), account.id, account.sourceId);
            std::lock_guard<std::mutex> lock(mu_);
            if (job.cancelled.contains(account.id)) return;
            job.readers[account.id] = reader;
        }

        struct Directory { std::string path; std::unordered_set<std::string> files; bool recursive, selected; };
        std::deque<Directory> directories;
        std::map<std::string, std::unordered_set<std::string>> singleFiles;
        std::unordered_set<std::string> scheduled, uniqueTracks;
        for (const auto& [path, kind] : account.selections) {
            if (underSelectedDirectory(account, path)) continue;
            if (kind == "directory") {
                scheduled.insert(path);
                directories.push_back({path, {}, true, true});
            } else singleFiles[parentOf(path)].insert(path);
        }
        for (auto& [path, files] : singleFiles) {
            scheduled.insert(path);
            directories.push_back({path, std::move(files), false, false});
        }
        std::unordered_map<std::string_view, const Track*> previous;
        previous.reserve(account.tracks->size());
        for (const auto& track : *account.tracks) previous.emplace(track.path, &track);

        auto& progress = result.progress;
        const auto appendTrack = [&](std::string child, const std::string& name, double bytes) {
            auto path = official ? resolveLocal(child, account.nativeRoots, false) : "rlcloud://" + account.sourceId + '/' + child;
            if (official && path.empty()) path = officialFile(account.id, child);
            if (path.empty() || !uniqueTracks.insert(path).second) return true;
            if (result.tracks.size() >= maxTracksPerAccount) return false;
            const auto origin = !official ? "remote" : child.starts_with("@local/") ? "local" : "official";
            auto track = makeTrack(std::move(path), std::move(child), name, bytes, origin);
            ++progress.tracksFound;
            if (const auto old = previous.find(track.path); old != previous.end()) {
                const auto& prior = *old->second;
                track.title = prior.title == prior.name ? "" : prior.title;
                track.artist = prior.artist;
                track.album = prior.album;
                track.albumArtist = prior.albumArtist;
                track.metadataSource = prior.metadataSource;
                track.duration = prior.duration;
                if (track.bytes == prior.bytes && track.name == prior.name) ++progress.tracksUnchanged;
                else ++progress.tracksUpdated;
            } else {
                ++progress.tracksAdded;
                result.unpublished.push_back(track);
            }
            result.tracks.push_back(std::move(track));
            return true;
        };
        progress.phase = "scanning";
        progress.directoriesPending = directories.size();
        if (!publishProgress(account, job, result, false)) return;
        auto lastPreview = Clock::now();
        size_t checkpoints = 0;
        unsigned consecutiveUnavailable = 0;
        bool useTree = reader && reader->supportsTree();
        size_t treeDescendants = 0;
        std::map<std::string, std::vector<std::string>> scannedDirImages;
        std::set<std::string> completedScopes;
        while (!directories.empty() && !cancelled(job, account.id)) {
            auto directory = std::move(directories.front());
            directories.pop_front();
            int offset = 0, total = -1;
            std::string error;
            std::unordered_set<std::string> listed;
            std::vector<std::string> dirImages;
            Json initial;
            bool anchorCounted = false;
            if (useTree && directory.selected) {
                initial = reader->page(directory.path, 0);
                const auto& items = initial["items"];
                if (initial["ok"].b && initial["recursiveAvailable"].b && items.type == Json::Arr &&
                    std::any_of(items.arr.begin(), items.arr.end(),
                    [](const Json& item) { return item["is_dir"].b; })) {
                    ++progress.pagesRead;
                    anchorCounted = true;
                    progress.scanMode = "recursive";
                    if (!publishProgress(account, job, result, false)) return;
                    auto tree = collectTree(account, job, *reader, directory.path, initial, result);
                    if (tree.error.empty() && scheduled.size() + treeDescendants + tree.directories - 1 > maxDirectories)
                        tree.error = "scan_directory_limit";
                    if (tree.error.empty()) {
                        for (auto& item : tree.tracks) appendTrack(std::move(item.relative), item.name, item.bytes);
                        for (auto& [dirKey, imgs] : tree.dirImages) {
                            auto& dst = scannedDirImages[dirKey];
                            dst.insert(dst.end(), std::make_move_iterator(imgs.begin()), std::make_move_iterator(imgs.end()));
                        }
                        completedScopes.insert(scopeDirKey(directory.path));
                        progress.directoriesScanned += tree.directories;
                        treeDescendants += tree.directories - 1;
                        progress.directoriesPending = directories.size();
                        consecutiveUnavailable = 0;
                        if (!publishProgress(account, job, result, !result.unpublished.empty(), nullptr, true)) return;
                        continue;
                    }
                    if (tree.error == "scan_cancelled") return;
                    ++progress.recursiveFallbacks;
                    useTree = false;
                    progress.scanMode = "directory";
                    if (!publishProgress(account, job, result, false, nullptr, true)) return;
                    if (tree.error == "openlist_rate_limited") error = std::move(tree.error);
                }
            }
            int dirRateRetries = 0;
            while (error.empty()) {
                const auto listing = initial.ok() ? std::exchange(initial, Json{}) :
                    official ? rta::net::json_parse(localList(account.id, directory.path, account.nativeRoots))
                             : reader->page(directory.path, offset);
                if (cancelled(job, account.id)) return;
                if (!listing["ok"].b || listing["items"].type != Json::Arr) {
                    const std::string code = listing["code"].str.empty() ? "scan_read_error" : listing["code"].str;
                    if (code == "openlist_rate_limited" && dirRateRetries < 4) {
                        static constexpr int kDirBackoffMs[] = {4000, 8000, 15000, 20000};
                        const int waitMs = kDirBackoffMs[dirRateRetries++];
                        progress.phase = "waiting";
                        if (!publishProgress(account, job, result, false)) return;
                        for (int waited = 0; waited < waitMs; waited += 200) {
                            if (cancelled(job, account.id)) return;
                            std::this_thread::sleep_for(std::chrono::milliseconds(std::min(200, waitMs - waited)));
                        }
                        if (cancelled(job, account.id)) return;
                        progress.phase = "scanning";
                        publishProgress(account, job, result, false);
                        continue;
                    }
                    error = code;
                    break;
                }
                dirRateRetries = 0;
                const auto& declared = listing["total"];
                if (declared.type == Json::Num) {
                    if (total >= 0 && declared.num != total) { error = "scan_listing_changed"; break; }
                    if (declared.num < 0 || declared.num > std::numeric_limits<int>::max()) {
                        error = "scan_invalid_listing"; break;
                    }
                    total = static_cast<int>(declared.num);
                }
                const auto& next = listing["nextOffset"];
                if (next.type != Json::Null && (next.type != Json::Num || next.num <= offset ||
                                               std::floor(next.num) != next.num)) {
                    error = "scan_invalid_listing"; break;
                }
                if (next.type == Json::Num && next.num > 1000000) {
                    error = "scan_page_limit"; break;
                }
                if (!anchorCounted) ++progress.pagesRead;
                anchorCounted = false;
                for (const auto& item : listing["items"].arr) {
                    auto child = relativePath(item["rel"].str);
                    if (child.empty() || child == "/" || parentOf(child) != directory.path) continue;
                    if (!listed.insert(child).second) { error = "scan_listing_changed"; break; }
                    if (item["is_dir"].b) {
                        if (directory.recursive && scheduled.insert(child).second) {
                            Directory queued{std::move(child), {}, true, false};
                            if (account.tracks->empty() && progress.tracksFound == 0)
                                directories.push_front(std::move(queued));
                            else directories.push_back(std::move(queued));
                        }
                        if (scheduled.size() + treeDescendants > maxDirectories) { error = "scan_directory_limit"; break; }
                        continue;
                    }
                    if (!directory.recursive && directory.files.erase(child) == 0) continue;
                    const auto& name = item["name"].str;
                    if (audioName(name) && !appendTrack(std::move(child), name, item["size"].n())) {
                        error = "scan_track_limit";
                        break;
                    }
                    if ((directory.selected || directory.recursive) && imageName(name) &&
                        item["size"].n() > 0 && item["size"].n() <= 24.0 * 1024.0 * 1024.0) {
                        dirImages.push_back(name);
                    }
                }
                progress.directoriesPending = directories.size() + 1;
                const auto now = Clock::now();
                const auto checkpointSize = std::max<size_t>(512, progress.tracksFound / 3);
                const bool preview = !result.unpublished.empty() && (!checkpoints ||
                    result.unpublished.size() >= checkpointSize || now - lastPreview >= std::chrono::seconds(2));
                if (!publishProgress(account, job, result, preview)) return;
                if (preview) {
                    lastPreview = now;
                    ++checkpoints;
                }
                if (!error.empty() || (!directory.recursive && directory.files.empty()) || next.type == Json::Null) break;
                offset = static_cast<int>(next.num);
            }
            if (error.empty() && !directory.files.empty()) error = "scan_selection_missing";
            if (error.empty()) {
                ++progress.directoriesScanned;
                consecutiveUnavailable = 0;
                if ((directory.selected || directory.recursive) && !dirImages.empty()) {
                    scannedDirImages[scopeDirKey(directory.path)] = std::move(dirImages);
                }
            } else {
                ++progress.directoriesFailed;
                if (result.code.empty() || error == "openlist_reauth_required" || error.ends_with("_limit")) result.code = error;
                if (error == "openlist_network_error" || error == "scan_timeout" || error == "scan_unavailable")
                    ++consecutiveUnavailable;
                else consecutiveUnavailable = 0;
            }
            progress.directoriesPending = directories.size();
            if (!publishProgress(account, job, result, false)) return;
            if (error.ends_with("_limit") || error == "openlist_reauth_required" || error == "openlist_rate_limited" ||
                error == "openlist_renew_unavailable" || consecutiveUnavailable >= 3) break;
        }
        if (result.code.empty()) {
            progress.tracksRemoved = account.tracks->size() - progress.tracksUnchanged - progress.tracksUpdated;
            for (const auto& [selPath, kind] : account.selections) {
                if (kind == "directory") completedScopes.insert(scopeDirKey(selPath));
            }
            for (auto& [k, imgs] : scannedDirImages) {
                std::sort(imgs.begin(), imgs.end());
                imgs.erase(std::unique(imgs.begin(), imgs.end()), imgs.end());
            }
            result.dirImages = std::move(scannedDirImages);
            result.scannedScopes.assign(completedScopes.begin(), completedScopes.end());
        }
    }

    void scanAccount(const std::shared_ptr<ScanJob>& job, const std::string& id) {
        LibraryAccount account;
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (job->cancelled.contains(id)) return;
            account = accounts_.at(id);
        }
        if (!cloud_library::officialProvider(id) && account.sourceId.empty())
            account.sourceId = CloudCore::instance().accountSourceId(id);
        ScanResult result;
        try {
            collect(account, *job, result);
        } catch (...) {
            result.code = "scan_read_error";
            ++result.progress.directoriesFailed;
        }
        result.progress.phase = "saving";
        if (!publishProgress(account, *job, result, false)) return;

        const bool complete = result.code.empty();
        if (!complete) result.progress.tracksUpdated = 0;
        bool changed = result.progress.tracksAdded || result.progress.tracksRemoved || result.progress.tracksUpdated;
        if (complete) {
            if (account.dirImages != result.dirImages || account.scannedScopes != result.scannedScopes) {
                account.dirImages = std::move(result.dirImages);
                account.scannedScopes = std::move(result.scannedScopes);
                changed = true;
            }
        }
        if (complete && (result.progress.tracksAdded || result.progress.tracksRemoved || result.progress.tracksUpdated)) {
            account.tracks = std::make_shared<Tracks>(std::move(result.tracks));
        } else if (!complete && result.progress.tracksAdded) {
            std::unordered_set<std::string_view> paths;
            paths.reserve(account.tracks->size());
            for (const auto& track : *account.tracks) paths.insert(track.path);
            auto combined = std::make_shared<Tracks>(*account.tracks);
            for (auto& track : result.tracks) {
                if (combined->size() >= maxTracksPerAccount) break;
                if (!paths.contains(track.path)) combined->push_back(std::move(track));
            }
            result.progress.tracksAdded = combined->size() - account.tracks->size();
            changed = result.progress.tracksAdded != 0;
            if (changed) account.tracks = std::move(combined);
        }
        std::shared_ptr<CloudCore::ScanReader> finishedReader;
        {
            std::lock_guard<std::mutex> lock(mu_);
            auto& current = accounts_.at(id);
            if (const auto it = job->readers.find(id); it != job->readers.end()) {
                finishedReader = std::move(it->second);
                job->readers.erase(it);
            }
            if (job->cancelled.contains(id) || current.revision != account.revision) return;
            auto next = current;
            next.preview.clear();
            next.treePreview.clear();
            next.progress = result.progress;
            next.progress.phase = complete ? "complete" : "error";
            next.status = complete ? "ready" : "error";
            next.errorCode = result.code;
            next.error = complete ? "" : scanError(result.code, result.progress.directoriesFailed);
            next.sourceId = std::move(account.sourceId);
            next.tracks = std::move(account.tracks);
            if (complete) {
                next.dirImages = std::move(account.dirImages);
                next.scannedScopes = std::move(account.scannedScopes);
            }
            ++next.checkpointEpoch;
            if (complete) next.lastReadAt = static_cast<double>(std::time(nullptr));
            if (!persistLocked(&next)) {
                next.tracks = current.tracks;
                next.checkpointEpoch = current.checkpointEpoch;
                next.lastReadAt = current.lastReadAt;
                next.status = "error";
                next.progress.phase = "error";
                next.errorCode = "scan_save_error";
                next.error = "无法保存扫描结果，旧曲目已保留";
                changed = false;
            } else {
                next.recoveredOrdinaryCheckpoint = false;
                clearCheckpoint(current);
                clearCheckpoint(current, true);
            }
            if (changed || !current.preview.empty() || !current.treePreview.empty()) {
                changedLocked(next.progress.tracksRemoved != 0 ||
                              !current.treePreview.empty() || next.errorCode == "scan_save_error");
                next.pendingGeneration = generation_;
            }
            current = std::move(next);
        }
        finishedReader.reset();
    }

    void runJob(const std::shared_ptr<ScanJob>& job) noexcept {
        std::atomic<size_t> next{0};
        const auto run = [&] {
            for (;;) {
                const auto slot = next.fetch_add(1);
                if (slot >= job->ids.size()) return;
                const auto& id = job->ids[slot];
                try {
                    scanAccount(job, id);
                } catch (...) {
                    std::lock_guard<std::mutex> lock(mu_);
                    auto& account = accounts_.at(id);
                    if (job->cancelled.contains(id)) continue;
                    account.status = "error";
                    account.error = "扫描未完成，旧曲目已保留";
                    account.progress.phase = "error";
                    if (!account.preview.empty() || !account.treePreview.empty()) {
                        account.preview.clear();
                        account.treePreview.clear();
                        changedLocked(true);
                    }
                    clearCheckpoint(account, true);
                }
            }
        };
        std::vector<std::thread> parallel;
        try {
            for (size_t count = 1; count < std::min(job->ids.size(), size_t{4}); ++count)
                parallel.emplace_back(run);
        } catch (...) {
            // Existing workers and the current thread still finish this queue.
        }
        run();
        for (auto& peer : parallel) peer.join();
        std::lock_guard<std::mutex> lock(mu_);
        job_.reset();
    }

};
} // namespace rta::platform
