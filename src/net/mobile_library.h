#pragma once

inline std::string playlist_id(const SavedQueue& playlist) {
    return rta::meta::MetaStore::hashOf("playlist:" + playlist.name);
}

inline std::string playlists_revision() {
    std::ostringstream snapshot;
    for (const auto& playlist : g_sqList) {
        snapshot << playlist.name.size() << ':' << playlist.name << ':' << playlist.items.size() << ';';
        for (const auto& item : playlist.items) snapshot << id_for(item) << ';';
    }
    return rta::meta::MetaStore::hashOf(snapshot.str());
}

inline std::string playlist_info(const SavedQueue& playlist) {
    return "{\"id\":" + quote(playlist_id(playlist)) + ",\"name\":" + quote(playlist.name)
        + ",\"count\":" + std::to_string(playlist.items.size()) + "}";
}

inline bool playlist_name(std::string& name) {
    if (!valid_utf8(name) || std::any_of(name.begin(),name.end(),[](unsigned char c){ return c < 32 || c == 127; }))
        return false;
    const auto first = name.find_first_not_of(' ');
    if (first == std::string::npos) return false;
    name = name.substr(first, name.find_last_not_of(' ') - first + 1);
    return name.size() <= 60;
}

inline std::string play_mobile_playlist(std::vector<QItem> tracks, size_t index) {
    auto& player = g_ps;
    std::lock_guard<std::mutex> session(player.sessionMx);
    const QItem chosen = tracks[index];
    const auto extension = rta::audio::lowerExt(chosen.path);
    if (extension == ".cda") return fail(409, "请从电脑端播放光盘轨道");
    std::error_code ec;
    if (!rta::platform::CloudCore::isSource(chosen.path) && !fs::is_regular_file(fs::u8path(chosen.path), ec))
        return fail(404, "选中的电脑音源已不可读取");
    auto params = workbench::snapshot_locked().params;
    if (params.backend == "upnp") return fail(409, "请先在电脑选择本地音频输出");
    params.file = chosen.path;
    params.cueStart = chosen.cs;
    params.cueEnd = chosen.ce;
    params.queueIndex = index;
    params.workbenchPaused = false;
    params.workbenchResume = -1.0;
    params.workbenchStrict = false;
    params.mobileHandoffId.clear();
    if (const auto error = pcm_shaper_request_error(params); !error.empty()) return fail(400,error);
    if (params.dsdNative) {
        std::string reason;
        const bool native = extension == ".dsf" || extension == ".dff";
        if (!(native ? native_dsd_precheck(params,reason) : native_processed_dsd_precheck(params,reason)))
            return fail(400, reason);
    }
    if (!close_cd_locked("mobile playlist")) return cd_busy_reply();
    player.session_stop_join_locked();
    if (g_upnpPlayer.exchange(false) || rta::net::CastManager::instance().get_state().running)
        rta::net::CastManager::instance().stop();
    {
        std::lock_guard<std::mutex> queue(g_q.mtx);
        g_q.items = std::move(tracks);
        g_q.index = index;
        g_q.base.clear();
        g_q.sortBase.clear();
    }
    queue_save();
    establish_session_params_locked(params);
    player.pauseReq.store(false);
    player.paused.store(false);
    player.played.store(0);
    player.total.store(0);
    player.seekReq.store(-1.0);
    {
        std::lock_guard<std::mutex> state(player.mtx);
        player.current = chosen.path;
        player.error.clear();
    }
    player.playing.store(true);
    player.th = std::thread(queue_thread,params,index);
    return "{\"ok\":true,\"index\":" + std::to_string(index) + "}";
}

inline std::string playlists(Values& p, bool post) {
    sq_load_if_needed();
    const auto action = p["action"];
    auto name = p["name"];
    if ((action == "create" || action == "rename") && !playlist_name(name))
        return fail(400, "歌单名称为空、太长或包含控制字符");
    QItem appended;
    if (post && action == "append") {
        size_t ignored = std::string::npos;
        if (!find(p["trackId"], appended, ignored)) return fail(404, "曲目已不存在");
    }
    std::unique_lock<std::mutex> lock(g_sqMu);
    const auto revision = playlists_revision();
    const auto id = p["id"];
    auto selected = g_sqList.end();
    if (!id.empty()) {
        for (auto it = g_sqList.begin(); it != g_sqList.end(); ++it) {
            if (playlist_id(*it) != id) continue;
            if (selected != g_sqList.end()) return fail(409, "歌单标识冲突");
            selected = it;
        }
    }
    const std::string head = "{\"ok\":true,\"revision\":";
    if (!post) {
        int offset = 0, limit = 50;
        if ((!p["offset"].empty() && !bounded_int(p["offset"],0,100000000,offset))
                || (!p["limit"].empty() && !bounded_int(p["limit"],1,100,limit)))
            return fail(400, "分页范围无效");
        const auto page = head + quote(revision) + ",\"offset\":" + std::to_string(offset);
        if (id.empty()) {
            auto out = page + ",\"total\":" + std::to_string(g_sqList.size()) + ",\"playlists\":[";
            for (size_t i = offset; i < g_sqList.size() && i < size_t(offset+limit); ++i) {
                if (i > size_t(offset)) out += ',';
                out += playlist_info(g_sqList[i]);
            }
            return out + "]}";
        }
        if (selected == g_sqList.end()) return fail(404, "歌单已不存在");
        const auto total = selected->items.size();
        auto out = page + ",\"total\":" + std::to_string(total)
            + ",\"playlist\":" + playlist_info(*selected) + ",\"tracks\":[";
        const auto begin = std::min<size_t>(offset,total);
        const auto end = std::min<size_t>(offset+limit,total);
        const std::vector<QItem> tracks(selected->items.begin()+begin,selected->items.begin()+end);
        lock.unlock();
        for (const auto& track : tracks) {
            if (&track != &tracks.front()) out += ',';
            rta::net::LibTrack metadata;
            out += track_json(track, metadata_for(track,metadata) ? &metadata : nullptr);
        }
        return out + "]}";
    }
    if (p["ifRevision"] != revision) return fail(409, "电脑歌单已改变，请刷新后重试");
    if (action == "create" && !id.empty()) return fail(400, "新建歌单无需填写已有标识");
    if (action != "create" && selected == g_sqList.end()) return fail(404, "歌单已不存在");
    if (action == "play") {
        int index = 0;
        if ((!p["from"].empty() && !bounded_int(p["from"],0,100000000,index))
                || size_t(index) >= selected->items.size()) return fail(400, "播放位置无效");
        auto tracks = selected->items;
        lock.unlock();
        return play_mobile_playlist(std::move(tracks),size_t(index));
    }
    if (action == "create" || action == "rename") {
        for (auto it = g_sqList.begin(); it != g_sqList.end(); ++it)
            if (it != selected && it->name == name) return fail(409, "同名歌单已存在");
    }
    int from = 0, to = 0;
    if (action == "remove" || action == "move") {
        if (!bounded_int(p["from"],0,100000000,from) || size_t(from) >= selected->items.size())
            return fail(400, "曲目位置无效");
    }
    if (action == "move" && (!bounded_int(p["to"],0,100000000,to) || size_t(to) >= selected->items.size()))
        return fail(400, "目标位置无效");
    const auto previous = g_sqList;
    if (action == "create") {
        g_sqList.push_back({name,{}});
        selected = g_sqList.end()-1;
    } else if (action == "rename") {
        selected->name = name;
    } else if (action == "delete") {
        g_sqList.erase(selected);
    } else if (action == "append") {
        selected->items.push_back(appended);
    } else if (action == "remove") {
        selected->items.erase(selected->items.begin()+from);
    } else if (action == "move") {
        const auto item = selected->items[from];
        selected->items.erase(selected->items.begin()+from);
        selected->items.insert(selected->items.begin()+to,item);
    } else {
        return fail(400, "未知歌单操作");
    }
    if (!sq_save_locked()) {
        g_sqList = previous;
        return fail(500, "无法保存电脑歌单");
    }
    auto out = head + quote(playlists_revision());
    if (action != "delete") out += ",\"playlist\":" + playlist_info(*selected);
    return out + "}";
}

inline std::string mobile_lyrics(Values& p) {
    QItem item;
    size_t index = std::string::npos;
    if (!find(p["id"],item,index)) return fail(404,"曲目已不存在");
    const auto lyric = rta::net::json_parse(existing("/api/lyrics?" + workbench::form({{"file",item.path}})+
        (item.isCue()?"&cue="+std::to_string(item.cs):std::string())));
    const auto text = lyric["lrc"].s();
    if (text.size() > 512 * 1024) return fail(413,"歌词超过可传输大小");
    return "{\"ok\":true,\"id\":" + quote(p["id"]) + ",\"text\":" + quote(text)
        + ",\"source\":" + quote(lyric["src"].s()) + ",\"timed\":" + (lyric["timed"].b ? "true" : "false")
        + ",\"pending\":" + (lyric["pending"].b ? "true" : "false")
        + ",\"timeOffset\":" + std::to_string(item.isCue() && lyric["src"].s()!="selected" ? item.cs : 0.0) + "}";
}

struct RemoteImage {
    std::string bytes;
    std::string mime;
};

inline RemoteImage prepare_remote_image(std::string input) {
    namespace image = rta::net::mobile_image;
    const auto type = image::mime(input);
    if (type.empty() || input.size() > image::max_source) return {};
    if (input.size() <= image::max_original) return {std::move(input),std::string(type)};
    const auto key = rta::update::sha256_hex(reinterpret_cast<const unsigned char*>(input.data()),input.size());
    using Entry = std::pair<std::string,RemoteImage>;
    static std::mutex cacheMutex;
    static std::deque<Entry> cache;
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        for (const auto& old : cache) if (old.first == key) return old.second;
    }
    auto bytes = image::thumbnail(input);
    const RemoteImage prepared{std::move(bytes),"image/jpeg"};
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        if (cache.size() >= 8) cache.pop_front();
        cache.emplace_back(key,prepared);
    }
    return prepared;
}

inline std::string mobile_artist(Values& p, std::string& type, bool image) {
    QItem item;
    size_t index = std::string::npos;
    rta::net::LibTrack track;
    if (!find(p["id"],item,index) || !metadata_for(item,track) || track.artist.empty())
        return fail(404,"没有可确认的艺人");
    const auto& name = track.artist;
    auto avatar = artist_avatar_cached(name,nullptr);
    const bool sourceCached = !avatar.empty();
    auto prepared = prepare_remote_image(std::move(avatar));
    const bool hasImage = !prepared.bytes.empty();
    if (image) {
        if (!hasImage) return fail(404,"没有可用艺人头像");
        type = std::move(prepared.mime);
        return std::move(prepared.bytes);
    }
    const auto settings = meta_settings_load();
    bool avatarPending = false;
    std::string text, source;
    const auto query = workbench::form({{"kind","person"},{"name",name}});
    Json knowledge;
    if (settings.on) {
        knowledge = rta::net::json_parse(existing("/api/entity/knowledge?" + query));
        if (!sourceCached) avatarPending = artistimg_bg_start({name});
    } else {
        const auto kind = rta::meta::EntityKind::Person;
        rta::meta::KnowledgeResult cached;
        cached.entityId = rta::meta::entity_id(kind,name);
        cached.from_cache = true;
        if (rta::meta::knowledge_load_cache(path_in_exe_dir("rlplayer-meta"),cached.entityId,cached.materials))
            knowledge = rta::net::json_parse(knowledge_result_json(kind,name,cached));
    }
    const auto& materials = knowledge["materials"];
    for (size_t i=0; i<materials.size(); ++i) {
        const auto& material = materials.at(i);
        if (material["kind"].s() != "biography" || material["text"].s().empty()) continue;
        text = material["text"].s();
        source = material["source"].s();
        break;
    }
    return "{\"ok\":true,\"id\":" + quote(p["id"]) + ",\"name\":" + quote(name)
        + ",\"description\":" + quote(text) + ",\"source\":" + quote(source)
        + ",\"hasImage\":" + (hasImage ? "true" : "false")
        + ",\"pending\":" + (knowledge["pending"].b || avatarPending ? "true" : "false")
        + ",\"image\":" + quote(hasImage ? std::string(prefix) + "/artist/image?id=" + p["id"] : "") + "}";
}
