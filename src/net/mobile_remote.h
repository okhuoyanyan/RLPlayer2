#pragma once
#include "mobile_image.h"
#include "mobile_rtanet.h"
#include "mobile_firewall.h"
#include <mswsock.h>
#include <wincrypt.h>
// Included after the existing desktop HTTP handler. Socket and authorization
// boundaries are separate from the legacy desktop control listener.
namespace mobile_remote {
using Request = rta::net::HttpRequest;
using Clock = std::chrono::steady_clock;
using Values = workbench::Values;
using Json = rta::net::Json;
constexpr const char* prefix = "/api/mobile/v1";
constexpr const char* service = "urn:rlplayer-org:service:MobileRemote:1";
constexpr int session_seconds = 7 * 24 * 60 * 60;
static std::mutex lifecycle, access;
struct LanInterface {
    IN_ADDR ip{};
    std::string text;
    std::string name;
    ULONG index = 0;
    unsigned prefixLength = 0;
    ULONG type = 0;
};
struct Binding {
    LanInterface adapter;
    std::unique_ptr<rta::net::WebUi> listener;
};
static std::vector<Binding> listeners;
static std::string code;
static Clock::time_point code_until;
static int attempts;
static std::atomic<bool> discovery_stop{true};
static bool discovering = false;
static std::vector<ULONG> discovery_adapters;
static mobile_firewall::Probe firewall_probe;
static std::thread discovery;

inline std::string quote(const std::string& s) { return "\"" + jesc(s) + "\""; }
inline std::string fail(int status, const std::string& why) {
    rta::net::webui_set_status(status);
    return "{\"ok\":false,\"error\":" + quote(why) + "}";
}
inline bool private_ip(const std::string& ip) {
    IN_ADDR parsed{};
    if (::inet_pton(AF_INET, ip.c_str(), &parsed) != 1) return false;
    unsigned n = ntohl(parsed.s_addr);
    return n == 0x7f000001u || (n >> 24) == 10 || (n >> 20) == 0xac1 || (n >> 16) == 0xc0a8;
}
inline bool local_ui(const Request& req) { return req.peer == "127.0.0.1"; }
inline bool random_bytes(unsigned char* ptr, ULONG count) {
    return BCryptGenRandom(nullptr, ptr, count, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}
inline std::string random_token() {
    unsigned char raw[32];
    if (!random_bytes(raw, sizeof(raw))) return {};
    constexpr char hex[] = "0123456789abcdef";
    std::string token;
    for (unsigned char byte : raw) { token += hex[byte >> 4]; token += hex[byte & 15]; }
    return token;
}
inline bool equal(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned different = 0;
    for (size_t i = 0; i < a.size(); ++i) different |= a[i] ^ b[i];
    return different == 0;
}
inline std::string base_path(const std::string& path) { return path.substr(0, path.find('?')); }
inline std::string query(const std::string& path) {
    const auto at = path.find('?'); return at == std::string::npos ? std::string() : path.substr(at + 1);
}
inline void forget_library_audio(std::string_view authorization = {});
inline bool params(const std::string& body, Values& out) {
    if (body.empty()) return true;
    std::string error;
    return body.size() <= 16384 && workbench::request_values(body, out, error);
}
#include "mobile_trust.h"

inline bool admit_rtanet_body(const Request& req) {
    if (!private_ip(req.peer) || req.originPresent || !req.authorizationPresent) return false;
    const auto now = Clock::now();
    std::lock_guard<std::mutex> lock(access);
    return receiving && std::any_of(sessions.begin(), sessions.end(), [&](const auto& s) {
        return now < s.until && equal(req.authorization, "Bearer " + s.token);
    });
}

inline std::string computer_name() {
    char name[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD length = sizeof(name);
    return GetComputerNameA(name, &length) && std::all_of(name, name + length, [](unsigned char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
    }) ? std::string(name, length) : "RLPlayer Windows";
}
inline std::string existing(std::string path, Values form = {}, bool post = false) {
    Request direct{};
    direct.path = std::move(path); direct.method = post ? "POST" : "GET";
    direct.body = workbench::form(form);
    std::string mime;
    return handle(direct, mime);
}
inline std::string shortname(const std::string& s) {
    std::string drive;
    int track = 0;
    if (rta::audio::CdaMciPlayer::parseCdaPath(s, drive, track))
        return rta::audio::cda_track_name(track);
    auto at = s.find_last_of("/\\"); return at == std::string::npos ? s : s.substr(at + 1);
}
inline std::string id_for(const QItem& item) {
    return rta::meta::MetaStore::hashOf(rta::net::lib_path_key(item.path) + '\n'
                                      + std::to_string(item.cs) + '\n' + std::to_string(item.ce));
}
inline QItem item_for(const rta::net::LibTrack& track) {
    double start = -1, end = -1;
    if (!lib_track_cue_sec(track, start, end)) start = end = -1;
    return QItem(track.path, start, end);
}
#include "mobile_source.h"
inline std::string track_json(const QItem& item, const rta::net::LibTrack* track = nullptr) {
    const auto file = shortname(item.path);
    const auto id = id_for(item);
    const bool cd = rta::audio::lowerExt(item.path) == ".cda";
    if (cd) track = nullptr;
    QItem visible;
    const bool available = !source_mime(item).empty() && (track || library_item(id, visible));
    return "{\"id\":" + quote(id) + ",\"sourceName\":" + quote(file)
        + ",\"title\":" + quote(track && !track->title.empty() ? track->title : file)
        + ",\"artist\":" + quote(track ? track->artist : "")
        + ",\"album\":" + quote(track ? track->album : "")
        + ",\"duration\":" + std::to_string(track ? track->duration : 0.0)
        + ",\"bytes\":" + std::to_string(track ? track->size : 0)
        + ",\"sampleRate\":" + std::to_string(track ? track->sampleRate : 0)
        + ",\"bits\":" + std::to_string(track ? track->bits : 0)
        + ",\"cueStart\":" + std::to_string(item.cs) + ",\"cueEnd\":" + std::to_string(item.ce)
        + ",\"libraryAudio\":" + (available ? "true" : "false")
        + ",\"libraryAudioSource\":" + quote(available ? (rta::platform::CloudCore::isSource(item.path) ? "cloud" : "local") : "")
        + ",\"cover\":" + quote(cd ? "" : std::string(prefix) + "/cover?id=" + id) + "}";
}
inline bool find(const std::string& id, QItem& found, size_t& selected) {
    if (id.empty() || id.size() > 128) return false;
    bool matched = false;
    auto accept = [&](const QItem& item) {
        if (id_for(item) != id) return true;
        if (matched && !found.same(item)) return false;
        found = item; matched = true; return true;
    };
    {
        std::lock_guard<std::mutex> lock(g_q.mtx);
        for (size_t i = 0; i < g_q.items.size(); ++i) {
            if (id_for(g_q.items[i]) != id) continue;
            if (!accept(g_q.items[i])) return false;
            if (selected == std::string::npos) selected = i;
        }
    }
    return matched || library_item(id, found);
}

inline bool metadata_for(const QItem& item, rta::net::LibTrack& matched) {
    QItem indexed;
    if (library_item(id_for(item), indexed, &matched)) return true;
    const auto path = rta::net::lib_path_key(item.path);
    return Library::instance().withTrackView([&](size_t, size_t, size_t count, const auto& at) {
        for (size_t i = 0; i < count; ++i) {
            const auto& track = at(i);
            if (rta::net::lib_path_key(track.path) != path) continue;
            const auto candidate = item_for(track);
            if (std::abs(candidate.cs-item.cs) >= 0.001 || std::abs(candidate.ce-item.ce) >= 0.001) continue;
            matched = track;
            return true;
        }
        return false;
    });
}
inline std::string current_metadata(const QItem& item) {
    static std::mutex mutex;
    static std::string previous, json;
    static Clock::time_point checked;
    std::lock_guard<std::mutex> lock(mutex);
    auto now = Clock::now();
    auto id = id_for(item);
    if (id == previous && now-checked < std::chrono::seconds(10)) return json;
    rta::net::LibTrack track;
    if (!item.path.empty()) metadata_for(item, track);
    previous = id; checked = now;
    json = ",\"title\":" + quote(track.title.empty() ? shortname(item.path) : track.title)
        + ",\"artist\":" + quote(track.artist) + ",\"album\":" + quote(track.album);
    return json;
}
inline void append_media_revisions(std::string& out,const QItem& item) {
    auto stamp=[](const std::string& path){
        WIN32_FILE_ATTRIBUTE_DATA attributes{};
        if(!GetFileAttributesExW(widen(path).c_str(),GetFileExInfoStandard,&attributes))return std::string();
        const auto time=(uint64_t(attributes.ftLastWriteTime.dwHighDateTime)<<32)|attributes.ftLastWriteTime.dwLowDateTime;
        return std::to_string(time)+"/"+std::to_string(attributes.nFileSizeLow);
    };
    std::string cover,lyrics;
    const auto& file=item.path;
    if(!file.empty() && valid_utf8(file) && !file.starts_with("http")){
        MediaChoiceTrack target;
        const auto track=item.isCue() && media_file_track(file,item.cs,target)?&target.track:nullptr;
        const auto trackKey=track_cover_key(file,track);
        const auto trackHash=rta::meta::MetaStore::hashOf(file);
        const auto meta=path_in_exe_dir("rlplayer-meta");
        cover=stamp(cover_paths(trackKey).jpg+".source.json")+"|"+stamp(meta+"/covers/"+trackHash+".jpg")+
            "|"+stamp(meta+"/covers/"+trackHash+".png");
        std::string key;
        if(Library::instance().trackAlbumKey(file,key))
            cover+="|"+stamp(album_assignment_path(key))+"|"+stamp(cover_paths(key).jpg+".source.json")+
                "|"+stamp(path_in_exe_dir("history-artwork")+"/"+key+".json");
        const auto selected=stamp(media_choice_lyric_path(file,track));
        auto lrc=fs::u8path(file);lrc.replace_extension(".lrc");
        lyrics=selected+"|"+stamp(pathToUtf8(lrc))+"|"+stamp(meta+"/tracks/"+trackHash+".json");
        LyrEntry cached;
        if(lyr_cache_peek(file,cached,nullptr) && !cached.lrc.empty())lyrics+="|"+media_payload_digest(cached.lrc);
        cover=rta::meta::MetaStore::hashOf(cover);
        lyrics=rta::meta::MetaStore::hashOf(lyrics);
    }
    out+=",\"coverRevision\":"+quote(cover)+",\"lyricsRevision\":"+quote(lyrics)+
        ",\"mediaRevision\":"+quote(cover+lyrics);
}
inline std::string status() {
    const auto epoch = g_ps.mobileHandoffEpoch.load();
    const auto json = rta::net::json_parse(existing("/api/status"));
    QItem current(json["current"].s(), json["cueStart"].n(), json["cueEnd"].n());
    const double index = json["queueIndex"].n();
    if (!current.path.empty() && index >= 0) {
        std::lock_guard<std::mutex> lock(g_q.mtx);
        if (index < g_q.items.size()) {
            const auto& candidate = g_q.items[(size_t)index];
            if (candidate.path == current.path && std::abs(candidate.cs-current.cs) <= 0.006
                    && std::abs(candidate.ce-current.ce) <= 0.006) current = candidate;
        }
    }
    const std::string id = current.path.empty() ? "" : id_for(current);
    const bool cd = json["cd"].b;
    const std::string title = cd ? ",\"title\":" + quote(json["cdTitle"].s()) + ",\"artist\":\"\",\"album\":\"\""
                                 : current_metadata(current);
    const auto output = mobile_rtanet::selected_output();
    std::string out = "{\"ok\":true,\"rlnetAudio\":2,\"rtanetPcm\":" + std::string(output.supported() ? "true" : "false")
        + ",\"rtanetPcmReason\":" + quote(output.reason) + ",\"id\":" + quote(id) + ",\"current\":" + quote(id)
        + ",\"sourceName\":" + quote(shortname(current.path)) + title;
    append_media_revisions(out,cd?QItem{}:current);
    auto number = [&](const char* name) { out += std::string(",\"") + name + "\":" + std::to_string(json[name].n()); };
    auto boolean = [&](const char* name) { out += std::string(",\"") + name + "\":" + (json[name].b ? "true" : "false"); };
    for (auto name : {"pos","dur","outRate","outBits","outChannels","outContainerBits","dsd","dsdRate","volDb","cueStart","cueEnd","queueIndex",
                      "inRate","cdTrack","cdTracks","cdSourceRate","cdSharedMixRate","cdRenderedFrames","cloudBytes","cloudTotal"}) number(name);
    for (auto name : {"playing","paused","seekWritable","outShared","gpuUsed","volumeWritable","rawVolumeLocked","cd","cdNoDsp","cdCanSeek","resample","cloudPreparing","cloudCacheReused"}) boolean(name);
    for (auto name : {"outMode","outFormat","outAccess","outBackend","outDeviceName","bitPerfect","bitPerfectWhy","cdTitle","cdTransport","cdOutputEndpoint","cdOutputName"}) out += std::string(",\"") + name + "\":" + quote(json[name].s());
    int mode;
    { std::lock_guard<std::mutex> lock(g_q.mtx); mode = g_q.repeat; }
    std::string ticket;
    bool ready = false;
    {
        std::lock_guard<std::mutex> lock(g_ps.mtx);
        if (epoch == g_ps.mobileHandoffEpoch.load() && epoch == g_ps.mobileHandoffStarted &&
                id == g_ps.mobileHandoffTrack && g_ps.playing.load()) {
            ticket = g_ps.mobileHandoffId;
            ready = g_ps.workbenchReady.load() && g_ps.error.empty();
        }
    }
    const bool stable = epoch == g_ps.mobileHandoffEpoch.load();
    out += ",\"handoffAvailable\":" + std::string(stable && !cd_owns_audio() && !g_upnpPlayer.load() ? "true" : "false")
        + ",\"handoffRevision\":" + quote(stable ? std::to_string(epoch) : "")
        + ",\"handoffId\":" + quote(stable ? ticket : "")
        + ",\"handoffReady\":" + (stable && ready ? "true" : "false");
    out += ",\"mode\":" + std::to_string(mode)
           + ",\"error\":" + quote(cd ? json["error"].s() : json["error"].s().empty() ? "" : "电脑版播放报告错误，请查看电脑");
    return out + "}";
}
inline std::string queue_revision_locked() {
    std::string material;
    for (const auto& item : g_q.items) { material += id_for(item); material.push_back('\n'); }
    return rta::meta::MetaStore::hashOf(material);
}
inline bool queue_guard_locked(const std::string& form, size_t from, size_t to) {
    Values p;
    if (!params(form,p)) return false;
    return from < g_q.items.size() && to < g_q.items.size()
        && queue_revision_locked() == p["revision"] && id_for(g_q.items[from]) == p["id"];
}
inline std::string queue() {
    std::lock_guard<std::mutex> lock(g_q.mtx);
    std::string out = "{\"ok\":true,\"index\":" + std::to_string(g_q.index) + ",\"revision\":"+quote(queue_revision_locked()) + ",\"items\":[";
    for (size_t i = 0; i < g_q.items.size(); ++i) { if (i) out += ','; out += track_json(g_q.items[i]); }
    return out + "]}";
}
inline bool bounded_int(const std::string& s, int low, int high, int& out) {
    if (s.empty() || s.size() > 8 || s.find_first_not_of("0123456789") != std::string::npos) return false;
    auto i = std::stoi(s);
    if (i < low || i > high) return false;
    out = i; return true;
}
inline std::string edit_queue(Values& p) {
    const auto action=p["action"];
    if (action == "append") {
        QItem track; size_t selected = std::string::npos;
        if (!find(p["id"],track,selected)) return fail(404,"曲目已不存在");
        std::lock_guard<std::mutex> session(g_ps.sessionMx);
        {
            std::lock_guard<std::mutex> lock(g_q.mtx);
            g_q.items.push_back(track);
            if (g_q.shuffle && !g_q.base.empty()) g_q.base.push_back(track);
            g_q.sortBase.clear();
        }
        queue_save();
        return queue();
    }
    if (action != "remove" && action != "move") return fail(400,"未知队列操作");
    int from=0,to=0;
    if (!bounded_int(p["index"],0,10000000,from)
            || (action=="move" && !bounded_int(p["to"],0,10000000,to)) || p["revision"].empty() || p["id"].empty())
        return fail(400,"修改队列须提供有效位置、曲目 ID 和版本");
    auto result=existing(action=="remove"?"/api/qdel?i="+std::to_string(from)
        :"/api/qmove?from="+std::to_string(from)+"&to="+std::to_string(to),
        {{"revision",p["revision"]},{"id",p["id"]}},true);
    return rta::net::json_parse(result)["ok"].b ? queue() : result;
}
inline std::string library(Values& p) {
    int offset = 0, limit = 50;
    if ((p.count("offset") && !bounded_int(p["offset"], 0, 10000000, offset))
            || (p.count("limit") && !bounded_int(p["limit"], 1, 100, limit))
            || p["q"].size() > 256) return fail(400,"曲库分页参数有误");
    auto needle = p["q"];
    auto lower = [](std::string& text) {
        for (auto& ch : text) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    };
    lower(needle);
    size_t total = 0;
    std::vector<rta::net::LibTrack> page;
    page.reserve(static_cast<size_t>(limit));
    const auto revision = Library::instance().withTrackView([&](size_t local, size_t cloud, size_t count, const auto& at) {
        const auto begin = static_cast<size_t>(offset);
        const auto end = begin + static_cast<size_t>(limit);
        if (needle.empty()) {
            total = count;
            for (size_t i = begin; i < std::min(count, end); ++i) page.push_back(at(i));
        } else {
            for (size_t i = 0; i < count; ++i) {
                const auto& track = at(i);
                auto hay = track.title + " " + track.artist + " " + track.album + " " + track.albumArtist;
                lower(hay);
                if (hay.find(needle) == std::string::npos) continue;
                if (total >= begin && total < end) page.push_back(track);
                ++total;
            }
        }
        return std::to_string(local) + ":" + std::to_string(cloud);
    });
    std::string out = "{\"ok\":true,\"offset\":" + std::to_string(offset) + ",\"total\":" + std::to_string(total)
        + ",\"revision\":" + quote(revision)
        + ",\"hasMore\":" + (size_t(offset + limit) < total ? "true" : "false") + ",\"items\":[";
    bool first = true;
    for (const auto& track : page) {
        if (!first) out += ',';
        first = false;
        out += track_json(item_for(track), &track);
    }
    return out + "]}";
}
inline std::string favorites(Values& p, bool post) {
    if (post) {
        const auto action = p["action"];
        if (action != "add" && action != "remove") return fail(400,"收藏操作应为 add 或 remove");
        QItem track; size_t selected = std::string::npos;
        if (!find(p["id"],track,selected)) return fail(404,"曲目已不存在");
        if (track.isCue()) return fail(409,"电脑版收藏按原文件记录，无法只收藏一条 CUE 分轨");
        return existing("/api/fav",{{"file",track.path},{"on",action == "add" ? "1" : "0"}},true);
    }
    int offset=0,limit=50;
    if ((p.count("offset")&&!bounded_int(p["offset"],0,10000000,offset))
            ||(p.count("limit")&&!bounded_int(p["limit"],1,100,limit))) return fail(400,"收藏分页参数有误");
    const auto raw=rta::net::json_parse(existing("/api/fav/list"));
    const auto& files=raw["files"].arr;
    const auto stop=std::min(files.size(),size_t(offset+limit));
    std::string out="{\"ok\":true,\"offset\":"+std::to_string(offset)+",\"total\":"+std::to_string(files.size())
        +",\"hasMore\":"+(stop<files.size()?"true":"false")+",\"items\":[";
    for (size_t i=offset;i<stop;++i) {
        if(i!=size_t(offset))out+=',';
        QItem item(files[i].s()); rta::net::LibTrack track;
        out+=track_json(item,metadata_for(item,track)?&track:nullptr);
    }
    return out+"]}";
}
inline std::string player_command(Values& p) {
    auto action = p["action"];
    if (action == "play") {
        QItem item; size_t selected = std::string::npos;
        if (!find(p["id"], item, selected)) return fail(404,"曲目已不存在");
        Values play;
        {
            std::lock_guard<std::mutex> lock(g_ps.sessionMx);
            play = workbench::parameters(workbench::snapshot_locked().params);
        }
        play["file"] = item.path;
        if (selected != std::string::npos) play["queueIndex"] = std::to_string(selected);
        if (item.isCue()) { play["cue_start"] = std::to_string(item.cs); play["cue_end"] = std::to_string(item.ce); }
        return existing("/api/play", play, true);
    }
    if (action == "pause" || action == "resume") return existing(action == "pause" ? "/api/pause?on=1" : "/api/pause?on=0", {}, true);
    if (action == "stop") return existing("/api/stop", {}, true);
    if (action == "next" || action == "previous") return existing(action == "next" ? "/api/skip?dir=1" : "/api/skip?dir=-1", {}, true);
    if (action == "volume") {
        double db;
        if (!parse_num_strict(p["db"], db) || db < -120 || db > 20) return fail(400,"音量必须在 −120 至 +20 dB");
        if (p.count("id") || p.count("ifRevision")) {
            const auto json = rta::net::json_parse(status());
            const auto revision = json["handoffRevision"].s();
            if (revision.empty() || (p.count("id") && p["id"] != json["id"].s())
                || (p.count("ifRevision") && p["ifRevision"] != revision))
                return fail(409, "当前曲目已变化，请刷新播放状态后重试。");
            if (!json["volumeWritable"].b) return fail(409, "当前播放状态无法调整软件音量。");
            return existing("/api/volume", {{"db", std::to_string(db)}, {"ifRevision", revision}}, true);
        }
        return existing("/api/volume?db=" + std::to_string(db), {}, true);
    }
    if (action == "repeat" || action == "shuffle") {
        int mode = 0;
        if (action == "repeat" && !bounded_int(p["mode"], 0, 3, mode)) return fail(400,"循环模式须为 0–3");
        if (action == "shuffle") {
            if (p["enabled"] != "0" && p["enabled"] != "1") return fail(400,"随机设置须为 0 或 1");
            if (p["enabled"] == "1") mode = 3;
        }
        return existing("/api/playmode", {{"mode",std::to_string(mode)}}, true);
    }
    if (action == "seek") {
        const auto json = rta::net::json_parse(status());
        double sec, duration = json["dur"].n();
        if (!parse_num_strict(p["seconds"], sec) || duration <= 0 || sec < 0 || sec > duration) return fail(400,"定位超出当前曲目");
        const auto revision = json["handoffRevision"].s();
        if (p.count("id") && p["id"] != json["id"].s())
            return fail(409, "当前曲目已变化，请刷新播放进度后重试。");
        if (revision.empty() || (p.count("ifRevision") && p["ifRevision"] != revision))
            return fail(409, "当前曲目已变化，请刷新播放进度后重试。");
        if (json["cd"].b && !json["seekWritable"].b)
            return fail(409, "当前 CD 播放路径不支持进度条定位。");
        return existing("/api/seek", {{"pos", std::to_string(sec / duration)}, {"ifRevision", revision}}, true);
    }
    return fail(400,"未知播放操作");
}
inline bool valid_handoff_ticket(const std::string& id) {
    if (id.size() != 36) return false;
    for (size_t i = 0; i < id.size(); ++i) {
        const bool separator = i == 8 || i == 13 || i == 18 || i == 23;
        const char c = id[i];
        if (separator ? c != '-' : !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

inline std::string handoff(Values& form) {
    static std::string lastFingerprint; // Protected by g_ps.sessionMx.
    const auto id = form["id"], ticket = form["requestId"], revision = form["ifRevision"];
    const auto paused = form["paused"];
    double seconds = 0;
    if (!valid_handoff_ticket(ticket) || revision.empty() || revision.size() > 20 ||
            revision.find_first_not_of("0123456789") != std::string::npos ||
            (paused != "0" && paused != "1") || !parse_num_strict(form["seconds"], seconds) ||
            seconds < 0 || seconds > 7 * 24 * 3600)
        return fail(400, "接续位置、票据或播放状态无效");
    const auto fingerprint = id + '|' + revision + '|' + paused + '|' + form["seconds"];
    const auto acknowledge = [&] { return "{\"ok\":true,\"id\":" + quote(id) + ",\"handoffId\":" + quote(ticket) + "}"; };
    QItem item;
    size_t index = std::string::npos;
    if (!find(id, item, index)) return fail(404, "电脑曲库中没有这首可播放的曲目");
    const auto extension = rta::audio::lowerExt(item.path);
    if (extension == ".cda" || extension.empty()) return fail(400, "此音源不支持手机接续");
    if (!fs::is_regular_file(fs::u8path(item.path))) return fail(404, "电脑音源已经不可读取");
    const auto source = rta::audio::probe_media(item.path);
    const double start = item.cs < 0 ? 0 : item.cs;
    const double end = item.ce < 0 ? source.duration : std::min(item.ce, source.duration);
    if (!(source.duration > 0 && end > start && seconds + .25 < end - start))
        return fail(400, "相对进度超出该曲目或无法确认实际时长");

    auto& ps = g_ps;
    std::unique_lock<std::mutex> session(ps.sessionMx);
    {
        std::lock_guard<std::mutex> lock(ps.mtx);
        if (ps.mobileHandoffId == ticket) {
            if (lastFingerprint == fingerprint && ps.mobileHandoffStarted == ps.mobileHandoffEpoch.load())
                return acknowledge();
            return fail(409, "本次接续票据已被使用");
        }
    }
    const auto current = workbench::snapshot_locked();
    if (std::to_string(ps.mobileHandoffEpoch.load()) != revision)
        return fail(409, "电脑播放状态已改变，请重新核对曲目后再接续");
    if (cd_owns_audio() || g_upnpPlayer.load() || current.params.backend == "upnp" ||
            rta::net::CastManager::instance().get_state().running)
        return fail(409, "请先退出电脑光盘播放或网络投放并选择本地输出");
    PlayParams p = current.params;
    p.file = item.path;
    p.cueStart = item.cs; p.cueEnd = item.ce;
    p.workbenchResume = seconds; p.workbenchPaused = paused == "1"; p.workbenchStrict = true;
    p.mobileHandoffId = ticket;
    if (const auto problem = pcm_shaper_request_error(p); !problem.empty())
        return fail(400,"电脑输出格式或抖动设置不适用于此曲目");
    if (p.dsdNative) {
        std::string failure;
        const bool native = extension == ".dsf" || extension == ".dff";
        if (!(native ? native_dsd_precheck(p, failure) : native_processed_dsd_precheck(p, failure)))
            return fail(400, "电脑原生 DSD 设置不适用于此曲目");
    }
    auto expected = ps.mobileHandoffEpoch.load();
    if (std::to_string(expected) != revision || !ps.mobileHandoffEpoch.compare_exchange_strong(expected, expected + 1))
        return fail(409, "电脑在准备期间换曲，请重新核对曲目");
    ps.session_stop_join_locked();
    {
        std::lock_guard<std::mutex> lock(g_q.mtx);
        if (index >= g_q.items.size() || !g_q.items[index].same(item)) {
            const auto at = std::find_if(g_q.items.begin(), g_q.items.end(), [&](const QItem& other) { return other.same(item); });
            index = static_cast<size_t>(at - g_q.items.begin());
            if (at == g_q.items.end()) {
                g_q.items.push_back(item);
                if (g_q.shuffle && !g_q.base.empty()) g_q.base.push_back(item);
                g_q.sortBase.clear();
            }
        }
        g_q.index = index;
    }
    p.queueIndex = index;
    queue_save();
    establish_session_params_locked(p);
    ps.played.store(0); ps.total.store(0); ps.seekReq.store(-1.0);
    ps.pauseReq.store(p.workbenchPaused); ps.paused.store(false); ps.workbenchReady.store(false);
    {
        std::lock_guard<std::mutex> lock(ps.mtx);
        ps.current = p.file; ps.activeCueStart = p.cueStart; ps.activeCueEnd = p.cueEnd; ps.activeQueueIndex = index;
        ps.error.clear(); ps.signal.clear();
        ps.mobileHandoffId = ticket; ps.mobileHandoffTrack = id; ps.mobileHandoffStarted = ps.mobileHandoffEpoch.load();
    }
    ps.playing.store(true);
    lastFingerprint = fingerprint;
    ps.th = std::thread(queue_thread, p, index);
    return acknowledge();
}

inline std::string studio(Values& p) {
    std::string action = p["action"];
    if (action != "rename" && action != "apply" && action != "save") return fail(400,"未知音乐台操作");
    Values saved{{"id",p["slot"]},{"action",action == "apply" ? "select" : action}};
    if (p.count("ifPeq") && action != "save") return fail(400,"ifPeq 仅用于保存均衡");
    if (action == "rename" || p.count("name")) saved["name"] = p["name"];
    if (action == "save") for (const auto& [k,v] : p)
        if (workbench::profile_key(k) || k == "peq" || k == "ifPeq") saved[k] = v;
    return workbench::profile_request(workbench::form(saved), true);
}
#include "mobile_library.h"

inline std::string media_request(const std::string& operation,Values& p,std::string& type) {
    QItem item;size_t index=std::string::npos;
    MediaChoiceTrack target;
    if(!find(p["id"],item,index) || !media_file_track(item.path,item.cs,target))return fail(404,"曲目已不存在");
    if(operation=="album"){
        rta::net::LibAlbum album;
        std::vector<rta::net::LibTrack> tracks;
        if(!Library::instance().albumTracksSnapshot(target.album.key,album,tracks))return fail(404,"专辑已不存在");
        std::string json="{\"ok\":true,\"title\":"+quote(album.name)+",\"count\":"+std::to_string(tracks.size())+",\"items\":[";
        bool first=true;
        for(const auto& track:tracks){
            if(!first)json+=',';
            first=false;
            json+=track_json(item_for(track),&track);
        }
        return json+"]}";
    }
    if(operation=="inherit")return inherit_album_cover(target.album.key);
    if(operation=="preview")return media_choice_preview(target,p["choice"],type);
    const std::string kind=p["kind"];
    if(kind!="cover" && kind!="lyrics")return fail(400,"候选类型无效");
    if(operation=="options")
        return media_choice_options(target,kind=="lyrics",std::string(prefix)+"/media/preview?id="+p["id"]+"&choice=");
    return media_choice_select(target,kind=="lyrics",p["choice"]);
}

inline std::string request(const Request& req, std::string& type) {
    type = "application/json; charset=utf-8";
    if (!private_ip(req.peer) || req.originPresent) return fail(403,"此服务仅供专用应用通过受信连接访问");
    auto path = base_path(req.path);
    bool get = req.method == "GET", post = req.method == "POST";
    const auto api = std::string(prefix);
    const auto rlnetPrefix = api + "/rlnet/";
    const auto rtanetPrefix = api + "/rtanet/";
    const bool modern = path.starts_with(rlnetPrefix);
    const bool rtanet = modern || path.starts_with(rtanetPrefix);
    const auto operation = path.substr(path.size() >= api.size() + 1 ? api.size() + 1 : path.size());
    const auto stream_operation = rtanet ? path.substr((modern ? rlnetPrefix : rtanetPrefix).size()) : std::string();
    const bool capabilities = modern && stream_operation == "capabilities" && get;
    Values p;
    if ((!rtanet || capabilities) && !params(post ? req.body : query(req.path), p)) return fail(400,"请求参数有误");
    std::string stream_token;
    Clock::time_point stream_until;
    {
        std::lock_guard<std::mutex> lock(access);
        if (!receiving) return fail(503, "电脑已关闭 RLNet 接收");
        if (get && path == api + "/hello")
            return "{\"ok\":true,\"protocol\":1,\"name\":" + quote(computer_name()) + ",\"computerId\":" + quote(computer_id)
                + ",\"pairApproval\":true,\"pairSeconds\":" + std::to_string(approval_seconds)
                + ",\"mediaChoices\":true,\"libraryAudio\":true,\"libraryAudioPrepare\":true,\"rtanetPcm\":true,\"rlnetAudio\":2,\"version\":" + quote(RLPLAYER_VERSION) + "}";
        const auto now = Clock::now();
        std::erase_if(sessions, [&](const auto& s) { return now >= s.until; });
        if (post && path.starts_with(api + "/")) {
            if (operation == "pairrequest" || operation == "pairresult" || operation == "paircancel")
                return pair_request(operation, p, req.peer, now);
            if (operation == "trust") {
                const auto challenge = p["challenge"], id = p["id"];
                if (!valid_secret(challenge) || !valid_secret(id)) return fail(400, "设备授权验证参数无效");
                const auto session = std::find_if(sessions.begin(), sessions.end(), [&](const auto& s) { return s.id == id; });
                if (session == sessions.end()) return fail(401, "设备授权已撤销或已过期");
                const auto verified = proof(session->token, "RLNet/v1/" + computer_id + "/" + challenge);
                return verified.empty() ? fail(500, "无法验证已有授权") : "{\"ok\":true,\"proof\":" + quote(verified) + "}";
            }
        }
        if (post && path == api + "/pair") {
            if (code.empty() || now >= code_until || attempts <= 0) return fail(403,"请在电脑重新生成配对码");
            --attempts;
            if (!equal(p["code"], code)) return fail(403,"配对码无效");
            if (auto error = create_session(device_name(p["name"]), wall_seconds() + session_seconds); !error.empty()) return error;
            code.clear();
            return "{\"ok\":true,\"token\":" + quote(sessions.back().token) + ",\"expiresIn\":" + std::to_string(session_seconds) + "}";
        }
        const auto found = std::find_if(sessions.begin(),sessions.end(),[&](const auto& s){
            return equal(req.authorization,"Bearer " + s.token); });
        if (found == sessions.end()) return fail(401,"需要配对或会话已失效");
        if (capabilities) {
            stream_token = found->token;
            stream_until = found->until;
        } else if (rtanet) {
            auto reply = mobile_rtanet::dispatch(stream_operation, req.method, found->token, req.body, found->until, modern);
            rta::net::webui_set_status(reply.status);
            return reply.body;
        }
        if (post && path == api + "/revoke") {
            const auto id = found->id;
            return revoke_device(id) ? "{\"ok\":true}" : fail(500, "电脑无法保存撤销结果");
        }
    }
    if (capabilities) {
        auto reply = mobile_rtanet::dispatch(stream_operation, req.method, stream_token, req.body, stream_until, true, p["rate"]);
        rta::net::webui_set_status(reply.status);
        return reply.body;
    }
    if (get && path == std::string(prefix) + "/status") return status();
    if (get && path == std::string(prefix) + "/queue") return queue();
    if (post && path == std::string(prefix) + "/queue") return edit_queue(p);
    if (get && path == std::string(prefix) + "/library") return library(p);
    if ((get || post) && path == std::string(prefix) + "/favorites") return favorites(p,post);
    if (get && path == std::string(prefix) + "/studio") return existing("/api/workbench/profiles");
    if (post && path == std::string(prefix) + "/command") return player_command(p);
    if (post && path == std::string(prefix) + "/studio") return studio(p);
    if (post && path == std::string(prefix) + "/handoff") return handoff(p);
    if ((get || post) && path == std::string(prefix) + "/playlists") return playlists(p,post);
    if (get && path == std::string(prefix) + "/lyrics") return mobile_lyrics(p);
    const std::string media=std::string(prefix)+"/media/";
    if(path.starts_with(media)){
        const auto operation=path.substr(media.size());
        if((get && (operation=="options" || operation=="preview" || operation=="album")) ||
           (post && (operation=="select" || operation=="inherit")))return media_request(operation,p,type);
        return fail(405,"手机媒体端点的请求方法无效");
    }
    if (get && path == std::string(prefix) + "/artist") return mobile_artist(p,type,false);
    if (get && path == std::string(prefix) + "/artist/image") return mobile_artist(p,type,true);
    if (path == api + "/source/prepare") {
        return post ? library_audio_prepare(req, p) : fail(405, "网盘音频准备仅支持 POST");
    }
    if (path == api + "/source") {
        if (!get && req.method != "HEAD") return fail(405, "曲库音频仅支持 GET 或 HEAD");
        return library_audio(req, p, type);
    }
    if (get && path == std::string(prefix) + "/cover") {
        QItem item; size_t selected = std::string::npos;
        if (!find(p["id"], item, selected)) return fail(404,"曲目已不存在");
        MediaChoiceTrack target;
        if(item.isCue() && !media_file_track(item.path,item.cs,target))return fail(404,"曲目已不存在");
        const auto cover = resolve_cover(item.path,{},item.isCue()?&target:nullptr);
        if (cover.bytes.size() > rta::net::mobile_image::max_source) return fail(404,"没有可用封面");
        auto prepared = prepare_remote_image(std::string(cover.bytes.begin(),cover.bytes.end()));
        if (prepared.bytes.empty()) return fail(404,"没有可用封面");
        type = std::move(prepared.mime);
        return std::move(prepared.bytes);
    }
    return fail(404,"手机遥控端点不存在");
}
inline std::string adapter_name(const wchar_t* value) {
    if (!value || !*value) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
    if (size < 2) return {};
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, value, -1, result.data(), size, nullptr, nullptr);
    result.pop_back();
    return result;
}
inline std::vector<LanInterface> lan_interfaces(bool physicalOnly) {
    ULONG size = 16384;
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    std::vector<unsigned char> storage(size);
    auto first = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
    auto result = GetAdaptersAddresses(AF_INET, flags, nullptr, first, &size);
    if (result == ERROR_BUFFER_OVERFLOW) {
        storage.resize(size);
        first = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
        result = GetAdaptersAddresses(AF_INET, flags, nullptr, first, &size);
    }
    std::vector<LanInterface> found;
    if (result != NO_ERROR) return found;
    for (auto adapter = first; adapter; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp || !adapter->IfIndex) continue;
        if (physicalOnly) {
            if (adapter->IfType != IF_TYPE_ETHERNET_CSMACD && adapter->IfType != IF_TYPE_IEEE80211) continue;
            MIB_IF_ROW2 row{};
            row.InterfaceLuid = adapter->Luid;
            if (GetIfEntry2(&row) != NO_ERROR || !row.InterfaceAndOperStatusFlags.HardwareInterface) continue;
        }
        for (auto addr = adapter->FirstUnicastAddress; addr; addr = addr->Next) {
            if (!addr->Address.lpSockaddr || addr->Address.lpSockaddr->sa_family != AF_INET ||
                addr->DadState != IpDadStatePreferred || !addr->OnLinkPrefixLength || addr->OnLinkPrefixLength > 32) continue;
            auto local = reinterpret_cast<const sockaddr_in*>(addr->Address.lpSockaddr)->sin_addr;
            char text[INET_ADDRSTRLEN]{};
            if (!inet_ntop(AF_INET, &local, text, sizeof(text)) || !private_ip(text) ||
                (physicalOnly && std::string_view(text) == "127.0.0.1")) continue;
            if (std::any_of(found.begin(), found.end(), [&](const auto& iface){ return iface.ip.s_addr == local.s_addr; })) continue;
            found.push_back({local, text, adapter_name(adapter->FriendlyName), adapter->IfIndex, addr->OnLinkPrefixLength, adapter->IfType});
        }
    }
    return found;
}
struct Advertised {
    LanInterface adapter;
    uint16_t port;
};

inline bool same_subnet(IN_ADDR source, const LanInterface& iface) {
    const unsigned mask = ~0u << (32 - iface.prefixLength);
    return (ntohl(source.s_addr) & mask) == (ntohl(iface.ip.s_addr) & mask);
}
inline void discover(SOCKET udp, LPFN_WSARECVMSG receive, const std::vector<Advertised>& joined) {
    while (!discovery_stop.load()) {
        sockaddr_in source{};
        char packetBytes[2048]{};
        alignas(WSACMSGHDR) char control[WSA_CMSG_SPACE(sizeof(IN_PKTINFO))]{};
        WSABUF data{sizeof(packetBytes), packetBytes};
        WSAMSG message{};
        message.name = reinterpret_cast<sockaddr*>(&source);
        message.namelen = sizeof(source);
        message.lpBuffers = &data;
        message.dwBufferCount = 1;
        message.Control = {sizeof(control), control};
        DWORD n = 0;
        if (receive(udp, &message, &n, nullptr, nullptr) != 0 || !n || n == sizeof(packetBytes)) continue;
        ULONG inbound = 0;
        IN_ADDR destination{};
        for (auto cmsg = WSA_CMSG_FIRSTHDR(&message); cmsg; cmsg = WSA_CMSG_NXTHDR(&message, cmsg)) {
            if (cmsg->cmsg_level == IPPROTO_IP && cmsg->cmsg_type == IP_PKTINFO &&
                cmsg->cmsg_len >= WSA_CMSG_LEN(sizeof(IN_PKTINFO))) {
                IN_PKTINFO info{};
                std::memcpy(&info, WSA_CMSG_DATA(cmsg), sizeof(info));
                inbound = info.ipi_ifindex;
                destination = info.ipi_addr;
                break;
            }
        }
        char peer[INET_ADDRSTRLEN]{};
        if (!inbound || !inet_ntop(AF_INET, &source.sin_addr, peer, sizeof(peer)) || !private_ip(peer)) continue;
        const Advertised* best = nullptr;
        for (const auto& entry : joined) {
            const auto& iface = entry.adapter;
            if (iface.index != inbound || !same_subnet(source.sin_addr, iface)) continue;
            if (destination.s_addr == iface.ip.s_addr) { best = &entry; break; }
            if (!best || iface.prefixLength > best->adapter.prefixLength) best = &entry;
        }
        if (!best) continue;
        std::string packet(packetBytes, n);
        std::transform(packet.begin(), packet.end(), packet.begin(), [](unsigned char ch){ return (char)std::tolower(ch); });
        if (packet.rfind("m-search * http/1.1\r\n", 0) != 0 ||
            packet.find("\r\nst: urn:rlplayer-org:service:mobileremote:1\r\n") == std::string::npos ||
            packet.find("\r\nman: \"ssdp:discover\"\r\n") == std::string::npos) continue;

        // The Android client requires the datagram source and the advertised
        // HTTP address to match. Pin both to the receiving physical interface.
        SOCKET reply = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (reply == INVALID_SOCKET) continue;
        sockaddr_in local{};
        local.sin_family = AF_INET;
        local.sin_addr = best->adapter.ip;
        const DWORD iface = htonl(best->adapter.index);
        const auto host = best->adapter.text + ":" + std::to_string(best->port);
        const auto response = std::string("HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=60\r\nMAN: \"ssdp:discover\"\r\nST: ")
            + service + "\r\nUSN: rlplayer-" + host + "::" + service + "\r\nLOCATION: http://" + host + prefix + "/hello\r\n"
            + "X-RLPlayer-Id: " + computer_id + "\r\nX-RLPlayer-Name: " + computer_name() + "\r\n\r\n";
        if (setsockopt(reply, IPPROTO_IP, IP_UNICAST_IF, reinterpret_cast<const char*>(&iface), sizeof(iface)) == 0 &&
            ::bind(reply, reinterpret_cast<sockaddr*>(&local), sizeof(local)) == 0) {
            sendto(reply, response.data(), (int)response.size(), 0, reinterpret_cast<sockaddr*>(&source), sizeof(source));
        }
        closesocket(reply);
    }
    closesocket(udp);
}

inline bool start_discovery() {
    SOCKET udp = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (udp == INVALID_SOCKET) return false;
    const int yes = 1;
    const DWORD timeout = 250;
    setsockopt(udp, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
    setsockopt(udp, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(mobile_firewall::discoveryPort);
    LPFN_WSARECVMSG receive = nullptr;
    GUID receiveId = WSAID_WSARECVMSG;
    DWORD transferred = 0;
    if (::bind(udp, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0 ||
        setsockopt(udp, IPPROTO_IP, IP_PKTINFO, reinterpret_cast<const char*>(&yes), sizeof(yes)) != 0 ||
        WSAIoctl(udp, SIO_GET_EXTENSION_FUNCTION_POINTER, &receiveId, sizeof(receiveId), &receive, sizeof(receive),
                 &transferred, nullptr, nullptr) != 0 || !receive) {
        closesocket(udp);
        return false;
    }
    std::vector<Advertised> joined;
    std::vector<ULONG> memberships;
    for (const auto& binding : listeners) {
        const auto& iface = binding.adapter;
        if (!iface.index) continue;
        if (std::find(memberships.begin(), memberships.end(), iface.index) == memberships.end()) {
            ip_mreq group{};
            group.imr_multiaddr.s_addr = htonl(mobile_firewall::discoveryAddress);
            group.imr_interface = iface.ip;
            if (setsockopt(udp, IPPROTO_IP, IP_ADD_MEMBERSHIP, reinterpret_cast<const char*>(&group), sizeof(group)) != 0) continue;
            memberships.push_back(iface.index);
        }
        joined.push_back({iface, binding.listener->port()});
    }
    if (joined.empty()) {
        closesocket(udp);
        return false;
    }
    discovery_stop.store(false);
    try {
        discovery = std::thread(discover, udp, receive, std::move(joined));
    } catch (...) {
        discovery_stop.store(true);
        closesocket(udp);
        return false;
    }
    discovery_adapters = std::move(memberships);
    return true;
}
inline std::string endpoint(const Binding& binding) {
    return "http://" + binding.adapter.text + ":" + std::to_string(binding.listener->port());
}
inline std::string admin_status(bool show_code = false, bool firewall_requested = false, bool firewall_refresh = false) {
    const auto output = mobile_rtanet::selected_output(false);
    const bool dop_available = mobile_rtanet::can_enable_dop(output);
    const auto dop_limit = mobile_rtanet::dop_limit(output.device);
    std::lock_guard<std::mutex> lock(access);
    std::string list = "[";
    std::string paired = "[";
    std::string pending = "[";
    std::string endpoints = "[";
    std::vector<mobile_firewall::Target> firewall_targets;
    for (const auto& binding : listeners) {
        if (endpoints.size() > 1) endpoints += ',';
        endpoints += "{\"address\":" + quote(endpoint(binding)) + ",\"interface\":" + quote(binding.adapter.name) + "}";
        const auto& iface = binding.adapter;
        if (iface.index && iface.ip.s_addr && iface.text != "127.0.0.1") {
            const bool multicast = discovering && std::ranges::find(discovery_adapters, iface.index) != discovery_adapters.end();
            firewall_targets.push_back({iface.index, ntohl(iface.ip.s_addr), iface.prefixLength,
                binding.listener->port(), multicast, 0, iface.type});
        }
    }
    const auto firewall = firewall_probe.status(firewall_targets, firewall_requested, firewall_refresh);
    const auto now = Clock::now();
    for (const auto& session : sessions) if (session.until > now) {
        if (list.size() > 1) list += ',';
        list += quote(session.name);
        if (paired.size() > 1) paired += ',';
        paired += "{\"id\":" + quote(session.id) + ",\"name\":" + quote(session.name) + "}";
    }
    expire_pair_requests(now);
    for (const auto& request : pending_requests) if (request.decision == PairDecision::Waiting) {
        if (pending.size() > 1) pending += ',';
        pending += "{\"id\":" + quote(request.id) + ",\"name\":" + quote(request.name) + ",\"peer\":" + quote(request.peer) + "}";
    }
    const bool active_code = show_code && now < code_until && attempts > 0;
    return "{\"ok\":true,\"enabled\":" + std::string(listeners.empty() ? "false" : "true") + ",\"address\":"
        + quote(listeners.empty() ? "" : endpoint(listeners.front())) + ",\"endpoints\":" + endpoints + "],\"discovering\":"
        + (discovering ? "true" : "false") + ",\"code\":" + quote(active_code ? code : "") + ",\"devices\":" + list
        + "],\"firewallBlockedTcp\":" + ((firewall.blocked & mobile_firewall::Tcp) ? "true" : "false")
        + ",\"firewallBlockedUdp\":" + ((firewall.blocked & mobile_firewall::Udp) ? "true" : "false")
        + ",\"firewallChecking\":" + (firewall.checking ? "true" : "false")
        + ",\"firewallTimedOut\":" + (firewall.timedOut ? "true" : "false")
        + ",\"paired\":" + paired + "],\"pending\":" + pending + "],\"rlnetDopAvailable\":"
        + (dop_available ? "true" : "false") + ",\"rlnetDopEnabled\":"
        + (dop_limit.maxLevel > 0 ? "true" : "false") + ",\"rlnetDopDevice\":"
        + quote(dop_available ? rta::meta::MetaStore::hashOf(output.device) : "") + ",\"rlnetDopMaxLevel\":"
        + std::to_string(dop_limit.maxLevel) + ",\"rlnetDopAllow48k\":" + (dop_limit.allow48k ? "true" : "false") + "}";
}

inline bool generate_code() {
    unsigned n;
    if (!random_bytes(reinterpret_cast<unsigned char*>(&n), sizeof(n))) return false;
    std::lock_guard<std::mutex> secret(access);
    code = std::to_string(100000u + n % 900000u);
    attempts = 5;
    code_until = Clock::now() + std::chrono::minutes(2);
    return true;
}
inline bool add_listener(LanInterface iface, uint16_t port) {
    auto next = std::make_unique<rta::net::WebUi>();
    if (!next->start(port, request, iface.text == "127.0.0.1", iface.text, admit_rtanet_body)) return false;
    listeners.push_back({std::move(iface), std::move(next)});
    return true;
}
inline void stop_locked() {
    {
        std::lock_guard<std::mutex> secret(access);
        receiving = false;
        pending_requests.clear();
        code.clear();
        attempts = 0;
    }
    discovery_stop.store(true);
    if (discovery.joinable()) discovery.join();
    discovering = false;
    discovery_adapters.clear();
    listeners.clear();
    forget_library_audio();
    mobile_rtanet::shutdown();
    g_phoneMode.store(false);
    g_mobileCastActive.store(false);
}
inline void disable() {
    std::lock_guard<std::mutex> lock(lifecycle);
    stop_locked();
}
inline bool activate_lan_locked() {
    const auto interfaces = lan_interfaces(true);
    for (const auto& iface : interfaces) add_listener(iface, 0);
    if (listeners.empty()) return false;
    discovering = start_discovery();
    std::lock_guard<std::mutex> secret(access);
    receiving = true;
    g_phoneMode.store(true);
    return true;
}
inline void restore() {
    std::lock_guard<std::mutex> lock(lifecycle);
    bool automatic = false;
    {
        std::lock_guard<std::mutex> secret(access);
        if (GetFileAttributesW(trust_path().c_str()) != INVALID_FILE_ATTRIBUTES)
            automatic = load_trust() && receive_on_start;
    }
    if (automatic) activate_lan_locked();
}
inline std::string admin(const Request& req, std::string& type) {
    type = "application/json; charset=utf-8";
    if (!local_ui(req)) return fail(403, "请在这台电脑打开配对管理");
    Values form;
    if (!params(req.body, form)) return fail(400, "请求参数有误");
    std::lock_guard<std::mutex> lock(lifecycle);
    if (req.method == "GET") {
        const auto check = query(req.path);
        return admin_status(false, check == "firewall=1" || check == "firewall=refresh", check == "firewall=refresh");
    }
    if (req.method != "POST") return fail(405, "仅接受本机读取和提交");
    const auto action = form["action"];
    if (action == "activate") {
        if (!listeners.empty()) return admin_status();
        {
            std::lock_guard<std::mutex> secret(access);
            if (!load_trust()) return fail(500, "电脑无法读取或初始化 RLNet 授权");
        }
        if (!activate_lan_locked()) return fail(503, "未找到可用的有线或无线局域网");
        bool saved = false;
        {
            std::lock_guard<std::mutex> secret(access);
            saved = write_trust(sessions, true);
            if (saved) receive_on_start = true;
        }
        if (!saved) {
            stop_locked();
            return fail(500, "电脑无法保存 RLNet 接收设置");
        }
    } else if (action == "enable") {
        int port = 0;
        const auto ip = form["address"];
        if (!private_ip(ip) || !bounded_int(form["port"], 1024, 65535, port)) return fail(400, "请选择私网或回环 IPv4 和有效端口");
        if (!listeners.empty()) return fail(409, "关闭旧入口后可更改地址");
        {
            std::lock_guard<std::mutex> secret(access);
            if (!load_trust()) return fail(500, "电脑无法读取或初始化 RLNet 授权");
        }
        LanInterface manual{};
        manual.text = ip;
        if (ip != "127.0.0.1") {
            const auto all = lan_interfaces(false);
            const auto iface = std::find_if(all.begin(), all.end(), [&](const auto& entry){ return entry.text == ip; });
            if (iface != all.end()) manual = *iface;
        }
        if (!add_listener(std::move(manual), (uint16_t)port)) return fail(409, "无法监听指定地址和端口");
        discovering = start_discovery();
        std::lock_guard<std::mutex> secret(access);
        receiving = true;
    } else if (action == "disable") {
        {
            std::lock_guard<std::mutex> secret(access);
            if (receive_on_start && !write_trust(sessions, false)) return fail(500, "电脑无法保存 RLNet 接收设置");
            receive_on_start = false;
        }
        stop_locked();
    } else if (action == "code") {
        if (listeners.empty()) return fail(409, "先开启 RLNet 接收");
        if (!generate_code()) return fail(500, "无法生成安全配对码");
    } else if (action == "approve" || action == "deny") {
        std::lock_guard<std::mutex> secret(access);
        if (auto error = approve_request(form["id"], action == "approve"); !error.empty()) return error;
    } else if (action == "revoke-device") {
        const auto id = form["id"];
        if (!valid_secret(id)) return fail(400, "设备授权标识无效");
        std::lock_guard<std::mutex> secret(access);
        if (!revoke_device(id)) return fail(500, "电脑无法保存撤销结果");
    } else if (action == "revoke") {
        std::lock_guard<std::mutex> secret(access);
        if (trust_loaded && !revoke_device({})) return fail(500, "电脑无法保存撤销结果");
        code.clear();
        attempts = 0;
    } else if (action == "rlnet-dop") {
        const auto value = form["enabled"];
        const auto output = mobile_rtanet::selected_output(false);
        if (value != "0" && value != "1") return fail(400, "DoP 确认参数无效");
        if (!mobile_rtanet::can_enable_dop(output)) return fail(409, "请先选择明确支持 DoP 的 WASAPI 独占设备");
        if (rta::meta::MetaStore::hashOf(output.device) != form["device"]) return fail(409, "电脑输出设备已变更，请重新确认 DoP");
        if (value == "1") {
            if (!mobile_rtanet::set_dop_auto(output.device))
                return fail(409, "所选设备未接受任何 DoP 载波（24-bit PCM），无法开启 DoP");
        } else if (!mobile_rtanet::set_dop_allowed(output.device, false, 64, false)) {
            return fail(500, "电脑无法保存 DoP 设置");
        }
    } else return fail(400, "未知配对管理操作");
    return admin_status(action == "code");
}
inline std::string panel(const Request& req, std::string& type) {
    if (!local_ui(req)) { type = "application/json"; return fail(403,"请在电脑本机打开"); }
    type = "text/html; charset=utf-8";
    return R"MOBILE(<!doctype html><meta charset=utf-8><title>RLPlayer 手机遥控</title>
<style>body{color:#e7eee7;background:#17211d;font:16px system-ui;margin:40px auto;max-width:640px;padding:0 20px}input,button{font:inherit;padding:9px;margin:4px;color:inherit;background:#28382f;border:1px solid #617e6d;border-radius:7px}button{cursor:pointer}p{line-height:1.5}output{white-space:pre-line;display:block;margin-top:22px}</style>
<p><a href="/" style="color:#b9d4c5">返回 RLPlayer</a></p><h1>手机遥控</h1>
<p>新版 RLNet 请返回主界面开启接收，并在提示中确认手机请求。此页面用于旧版手机配对和手动监听。关闭接收时保留已授权设备。</p>
<label>电脑监听 IPv4 <input id="address" value="127.0.0.1"></label>
<label>专用端口 <input id="port" value="8900" size="6"></label><br>
<button data-action="enable">开启</button><button data-action="code">生成两分钟配对码</button>
<button data-action="revoke">撤销所有设备</button><button data-action="disable">关闭</button>
<output id="status" role="status"></output>
<script>
async function action(v) {
  try {
    const fields = new URLSearchParams({action:v,address:document.querySelector('#address').value,port:document.querySelector('#port').value});
    const r = await fetch('/api/mobile-admin',v?{method:'POST',body:fields}:{});
    const j = await r.json();
    document.querySelector('#status').textContent = j.ok ? (j.enabled?'入口：'+j.address:'手机遥控已关闭')
        +(j.code?'\n一次性配对码：'+j.code:'')+'\n已配对设备：'+(j.devices.join('、')||'无') : j.error;
  } catch(e) {document.querySelector('#status').textContent='无法读取配对管理状态';}
}
document.querySelectorAll('[data-action]').forEach(b=>b.onclick=()=>action(b.dataset.action)); action('');
</script>)MOBILE";
}
} // namespace mobile_remote

