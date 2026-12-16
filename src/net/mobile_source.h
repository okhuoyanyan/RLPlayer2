#pragma once
// Included within mobile_remote after the shared queue and library IDs.

inline bool library_item(const std::string& id, QItem& item, rta::net::LibTrack* metadata = nullptr) {
    static std::optional<std::pair<size_t, size_t>> revision;
    static std::unordered_map<std::string, size_t> index;
    return Library::instance().withTrackView([&](size_t local, size_t cloud, size_t count, const auto& at) {
        const auto current = std::make_pair(local, cloud);
        if (revision != current) {
            std::unordered_map<std::string, size_t> updated;
            updated.reserve(count);
            for (size_t i = 0; i < count; ++i) {
                const auto& track = at(i);
                if (track.needsConvert()) continue;
                const auto candidate = item_for(track);
                const auto [entry, added] = updated.try_emplace(id_for(candidate), i);
                if (!added && entry->second < count && !item_for(at(entry->second)).same(candidate))
                    entry->second = count;
            }
            index.swap(updated);
            revision = current;
        }
        const auto match = index.find(id);
        if (match == index.end() || match->second >= count) return false;
        const auto& track = at(match->second);
        item = item_for(track);
        if (metadata) *metadata = track;
        return true;
    });
}

inline std::string_view source_mime(const QItem& item) {
    if (item.isCue()) return {};
    const auto ext = rta::audio::lowerExt(item.path);
    if (ext == ".wav" || ext == ".wave") return "audio/wav";
    if (ext == ".flac") return "audio/flac";
    if (ext == ".m4a" || ext == ".alac") return "audio/mp4";
    if (ext == ".mp3") return "audio/mpeg";
    if (ext == ".aac") return "audio/aac";
    if (ext == ".ogg" || ext == ".opus") return "audio/ogg";
    if (ext == ".aif" || ext == ".aiff" || ext == ".aifc") return "audio/aiff";
    if (ext == ".mka") return "audio/x-matroska";
    if (ext == ".wma" || ext == ".caf" || ext == ".ape" || ext == ".wv" ||
        ext == ".mpc" || ext == ".dsf" || ext == ".dff") return "application/octet-stream";
    return {};
}

struct SourceRange {
    uint64_t start = 0;
    uint64_t end = 0;
};

inline bool parse_source_range(std::string_view range, uint64_t size, SourceRange& out) {
    if (!range.starts_with("bytes=")) return false;
    range.remove_prefix(6);
    const size_t dash = range.find('-');
    if (dash == std::string_view::npos) return false;
    auto number = [](std::string_view text, uint64_t& value) {
        if (text.empty()) return false;
        const auto end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, value);
        return parsed.ec == std::errc() && parsed.ptr == end;
    };
    const auto first = range.substr(0, dash);
    const auto last = range.substr(dash + 1);
    if (first.empty()) {
        uint64_t suffix;
        if (!number(last, suffix) || suffix == 0) return false;
        out.start = size - std::min(suffix, size);
        return true;
    }
    if (!number(first, out.start) || out.start >= size) return false;
    if (last.empty()) return true;
    uint64_t end;
    if (!number(last, end) || end < out.start) return false;
    out.end = std::min(end, size - 1);
    return true;
}

struct LibraryAudioSource {
    std::ifstream local;
    std::shared_ptr<rta::platform::CloudCore::Reader> cloud;
    uint64_t size = 0;

    bool openLocal(const std::string& path) {
        std::error_code ec;
        const auto file = fs::u8path(path);
        if (!file.is_absolute() || !fs::is_regular_file(file, ec)) return false;
        local.open(file, std::ios::binary | std::ios::ate);
        const auto end = local.tellg();
        if (end <= 0) return false;
        size = static_cast<uint64_t>(end);
        return true;
    }

    bool readLocal(uint64_t offset, char* data, size_t count) {
        local.seekg(static_cast<std::streamoff>(offset));
        return bool(local.read(data, static_cast<std::streamsize>(count)));
    }
};

inline bool can_read_source_locked(const std::string& authorization) {
    const auto now = Clock::now();
    return receiving && std::any_of(sessions.begin(), sessions.end(), [&](const auto& session) {
        return now < session.until && equal(authorization, "Bearer " + session.token);
    });
}

inline bool can_read_source(const std::string& authorization) {
    std::lock_guard<std::mutex> lock(access);
    return can_read_source_locked(authorization);
}

struct LibraryAudioReader {
    std::string path, authorization;
    std::shared_ptr<rta::platform::CloudCore::Reader> stream;
    Clock::time_point lastUsed;
};

static std::mutex libraryAudioReadersMx;
static std::vector<LibraryAudioReader> libraryAudioReaders;

struct LibraryAudioPreparation {
    std::string id, job, authorization;
    std::shared_ptr<rta::platform::CloudCore::PlaybackPreparation> transfer;
};

static std::mutex libraryAudioPreparationsMx;
static std::vector<LibraryAudioPreparation> libraryAudioPreparations;

inline void forget_library_audio(std::string_view authorization) {
    const auto match = [&](const auto& entry) {
        return authorization.empty() || entry.authorization == authorization;
    };
    {
        std::lock_guard<std::mutex> lock(libraryAudioReadersMx);
        std::erase_if(libraryAudioReaders, match);
    }
    std::lock_guard<std::mutex> lock(libraryAudioPreparationsMx);
    std::erase_if(libraryAudioPreparations, match);
}

inline std::shared_ptr<rta::platform::CloudCore::Reader> open_library_audio(
        const std::string& path, const std::string& authorization) {
    const auto match = [&](const LibraryAudioReader& entry) {
        return entry.path == path && entry.authorization == authorization;
    };
    {
        std::lock_guard<std::mutex> lock(libraryAudioReadersMx);
        const auto now = Clock::now();
        std::erase_if(libraryAudioReaders, [&](const auto& entry) {
            return now - entry.lastUsed > std::chrono::seconds(45);
        });
        const auto found = std::find_if(libraryAudioReaders.begin(), libraryAudioReaders.end(), match);
        if (found != libraryAudioReaders.end()) {
            found->lastUsed = now;
            return found->stream;
        }
    }
    auto stream = std::make_shared<rta::platform::CloudCore::Reader>(path);
    std::lock_guard<std::mutex> authorizationLock(access);
    if (!can_read_source_locked(authorization)) return {};
    std::lock_guard<std::mutex> lock(libraryAudioReadersMx);
    const auto now = Clock::now();
    const auto found = std::find_if(libraryAudioReaders.begin(), libraryAudioReaders.end(), match);
    if (found != libraryAudioReaders.end()) {
        found->lastUsed = now;
        return found->stream;
    }
    if (libraryAudioReaders.size() >= 4) {
        const auto oldest = std::min_element(libraryAudioReaders.begin(), libraryAudioReaders.end(),
            [](const auto& a, const auto& b) { return a.lastUsed < b.lastUsed; });
        libraryAudioReaders.erase(oldest);
    }
    libraryAudioReaders.push_back({path, authorization, stream, now});
    return stream;
}

struct LibraryAudioSlot {
    static inline std::atomic<int> active{0};
    LibraryAudioSlot() : ready(active.fetch_add(1) < 2) {}
    ~LibraryAudioSlot() { active.fetch_sub(1); }
    const bool ready;
};

inline std::string preparation_status(const LibraryAudioPreparation& entry) {
    const auto status = rta::net::json_parse(entry.transfer->statusJson());
    const auto state = status["state"].s();
    const auto error = status["error"].s();
    const bool safeError = error == "网盘缓存盘剩余空间不足" || error == "无法确认网盘缓存盘剩余空间" ||
                           error == "网盘下载长时间没有收到数据" || error == "网盘未提供音频文件大小";
    return "{\"ok\":true,\"job\":" + quote(entry.job) + ",\"state\":" + quote(state)
        + ",\"bytes\":" + std::to_string(static_cast<uint64_t>(std::max(0.0, status["bytes"].n())))
        + ",\"total\":" + std::to_string(static_cast<uint64_t>(std::max(0.0, status["total"].n())))
        + ",\"reused\":" + (status["reused"].b ? "true" : "false")
        + ",\"error\":" + quote(state != "error" ? "" : safeError ? error : "电脑无法准备网盘音频，请检查网盘连接") + "}";
}

inline std::string library_audio_prepare(const Request& req, const Values& p) {
    if (!p.count("id") || !p.count("action")) return fail(400, "请求必须提供曲目和准备操作");
    const auto& id = p.at("id");
    const auto& action = p.at("action");
    if (action == "start" && p.size() == 2) {
        QItem item;
        if (id.size() != 16 || !library_item(id, item)) return fail(404, "曲目已不在电脑曲库");
        if (source_mime(item).empty() || !rta::platform::CloudCore::isSource(item.path))
            return fail(409, "此曲目无需网盘音频准备");
        const auto job = random_token();
        if (job.empty()) return fail(500, "电脑无法创建准备任务");
        std::shared_ptr<rta::platform::CloudCore::PlaybackPreparation> transfer;
        try {
            transfer = std::make_shared<rta::platform::CloudCore::PlaybackPreparation>(item.path, true);
        } catch (const std::exception&) {
            return fail(503, "电脑暂时无法准备网盘音频，请稍后重试");
        }
        std::lock_guard<std::mutex> authorizationLock(access);
        if (!can_read_source_locked(req.authorization)) return fail(401, "需要配对或会话已失效");
        std::lock_guard<std::mutex> lock(libraryAudioPreparationsMx);
        std::erase_if(libraryAudioPreparations, [&](const auto& entry) {
            return entry.authorization == req.authorization && entry.id == id;
        });
        if (libraryAudioPreparations.size() >= 8) libraryAudioPreparations.erase(libraryAudioPreparations.begin());
        auto& entry = libraryAudioPreparations.emplace_back(LibraryAudioPreparation{id, job, req.authorization, transfer});
        return preparation_status(entry);
    }
    if ((action != "status" && action != "cancel") || p.size() != 3 || !p.count("job"))
        return fail(400, "请求必须提供音频准备任务");
    std::lock_guard<std::mutex> lock(libraryAudioPreparationsMx);
    const auto found = std::find_if(libraryAudioPreparations.begin(), libraryAudioPreparations.end(), [&](const auto& entry) {
        return entry.authorization == req.authorization && entry.id == id && equal(entry.job, p.at("job"));
    });
    if (found == libraryAudioPreparations.end()) return fail(404, "音频准备任务已结束");
    if (action == "cancel") found->transfer->cancel();
    return preparation_status(*found);
}

inline std::string prepared_source_path(const std::string& id, const std::string& authorization) {
    std::lock_guard<std::mutex> lock(libraryAudioPreparationsMx);
    const auto found = std::find_if(libraryAudioPreparations.begin(), libraryAudioPreparations.end(), [&](const auto& entry) {
        return entry.authorization == authorization && entry.id == id;
    });
    if (found == libraryAudioPreparations.end()) return {};
    const auto snapshot = rta::net::json_parse(found->transfer->statusJson());
    if (snapshot["state"].s() != "ready" || snapshot["mode"].s() != "cache") return {};
    return snapshot["path"].s();
}

inline std::string library_audio(const Request& req, const Values& p, std::string& type) {
    if (p.size() != 1 || !p.count("id")) return fail(400, "请求必须提供电脑曲库曲目 ID");
    const auto& id = p.at("id");
    QItem item;
    if (id.size() != 16 || !library_item(id, item)) return fail(404, "曲目已不在电脑曲库");
    const auto mime = source_mime(item);
    if (mime.empty()) return fail(409, "此曲目仅能在电脑上播放");
    auto slot = std::make_shared<LibraryAudioSlot>();
    if (!slot->ready) return fail(503, "电脑正在读取其他曲库音频，请稍后重试");
    auto source = std::make_shared<LibraryAudioSource>();
    bool cloud = rta::platform::CloudCore::isSource(item.path);
    try {
        if (cloud) {
            const auto prepared = prepared_source_path(id, req.authorization);
            if (!prepared.empty() && source->openLocal(prepared)) {
                cloud = false;
            } else {
                source->cloud = open_library_audio(item.path, req.authorization);
                if (!source->cloud) return fail(401, "需要配对或会话已失效");
                const auto size = source->cloud->size();
                if (size <= 0) return fail(502, "电脑无法获取网盘音频大小");
                source->size = static_cast<uint64_t>(size);
            }
        } else if (!source->openLocal(item.path)) {
            return fail(404, "电脑找不到这份音频文件");
        }
    } catch (const std::exception&) {
        return fail(502, "电脑无法打开曲库音频，请检查文件或网盘连接");
    }

    const bool head = req.method == "HEAD";
    const bool partial = !head && req.range && !req.ifRangePresent;
    SourceRange span{0, source->size - 1};
    if (partial && !parse_source_range(*req.range, source->size, span)) {
        req.fileResponse.emplace();
        req.fileResponse->contentRange = "bytes */" + std::to_string(source->size);
        rta::net::webui_set_status(416);
        return {};
    }
    const auto length = span.end - span.start + 1;
    std::string initial;
    if (!head && cloud) {
        try {
            initial.resize(static_cast<size_t>(std::min<uint64_t>(256 * 1024, length)));
            if (!source->cloud->readIfRanged(span.start, initial.data(), static_cast<int>(initial.size()), true)) {
                source->cloud.reset();
                // Avoid racing two cold downloads into the same cache.
                static std::mutex mobileCache;
                std::unique_lock<std::mutex> cacheLock(mobileCache, std::try_to_lock);
                if (!cacheLock.owns_lock()) return fail(503, "电脑正在准备网盘音频，请稍后重试");
                const auto expectedSize = source->size;
                const auto cached = rta::net::json_parse(
                    rta::platform::CloudCore::instance().fetchMobileJson(item.path));
                if (!cached["ok"].b || !source->openLocal(cached["path"].s()) ||
                    source->size != expectedSize || !source->readLocal(span.start, initial.data(), initial.size()))
                    return fail(502, "网盘未提供可用的音频分段或缓存");
            }
        } catch (const std::exception&) {
            return fail(502, "电脑读取网盘音频失败，请检查网盘连接");
        }
    }
    if (!can_read_source(req.authorization)) return fail(401, "需要配对或会话已失效");

    type = mime;
    auto& response = req.fileResponse.emplace();
    response.length = length;
    if (partial) {
        rta::net::webui_set_status(206);
        response.contentRange = "bytes " + std::to_string(span.start) + "-" + std::to_string(span.end) +
                                "/" + std::to_string(source->size);
    }
    if (!head) {
        response.read = [source, slot, id, item, authorization = req.authorization, offset = span.start,
                         initial = std::move(initial)](char* data, size_t count) mutable {
            QItem stillVisible;
            if (!can_read_source(authorization) || !library_item(id, stillVisible) || !item.same(stillVisible)) return false;
            try {
                if (!initial.empty()) {
                    if (initial.size() != count) return false;
                    std::memcpy(data, initial.data(), count);
                    initial.clear();
                } else if (source->cloud) {
                    if (!source->cloud->readIfRanged(offset, data, static_cast<int>(count), true)) return false;
                } else if (!source->readLocal(offset, data, count)) {
                    return false;
                }
                offset += count;
                return true;
            } catch (const std::exception&) {
                return false;
            }
        };
    }
    return {};
}
