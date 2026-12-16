#pragma once
// Included within mobile_remote after its protocol and platform helpers.
using WallClock = std::chrono::system_clock;
struct Session {
    std::string token, name, id;
    Clock::time_point until;
    long long legacy_expires = 0;
};
enum class PairDecision { Waiting, Allowed, Denied };
struct PairRequest {
    std::string secret, id, name, peer, device;
    Clock::time_point until;
    PairDecision decision = PairDecision::Waiting;
};

static std::vector<Session> sessions;
static std::vector<PairRequest> pending_requests;
static std::string computer_id;
static bool trust_loaded = false, receiving = false, receive_on_start = false;
static constexpr int approval_seconds = 90;
static constexpr size_t max_devices = 16, max_pending = 4, max_pair_requests = 24;

inline bool valid_secret(const std::string& value) {
    return value.size() == 64 && value.find_first_not_of("0123456789abcdef") == std::string::npos;
}
inline std::string device_name(std::string name) {
    if (name.empty() || name.size() > 128 || !valid_utf8(name)) return "RLPlayer Android";
    name.erase(std::remove_if(name.begin(), name.end(), [](unsigned char c) { return c < 32 || c == 127; }), name.end());
    return name.empty() ? "RLPlayer Android" : name;
}
inline long long wall_seconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(WallClock::now().time_since_epoch()).count();
}
inline std::wstring trust_path() { return widen(path_in_exe_dir("rlplayer-rlnet.dat")); }

inline bool write_trust(const std::vector<Session>& saved, bool automatic) {
    if (!valid_secret(computer_id)) return false;
    std::string json = "{\"computerId\":" + quote(computer_id) + ",\"receive\":" + (automatic ? "true" : "false") + ",\"devices\":[";
    bool first = true;
    for (const auto& session : saved) {
        if (Clock::now() >= session.until) continue;
        if (!first) json += ',';
        first = false;
        json += "{\"id\":" + quote(session.id) + ",\"token\":" + quote(session.token) + ",\"name\":" + quote(session.name)
             + ",\"expires\":" + std::to_string(session.legacy_expires) + "}";
    }
    json += "]}";
    DATA_BLOB input{static_cast<DWORD>(json.size()), reinterpret_cast<BYTE*>(json.data())}, output{};
    if (!CryptProtectData(&input, L"RLPlayer RLNet", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
        return false;
    const auto path = trust_path();
    const auto temporary = path + L"." + widen(random_token()) + L".tmp";
    const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool ok = false;
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        ok = WriteFile(file, output.pbData, output.cbData, &written, nullptr) && written == output.cbData && FlushFileBuffers(file);
        CloseHandle(file);
        ok = ok && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        if (!ok) DeleteFileW(temporary.c_str());
    }
    LocalFree(output.pbData);
    return ok;
}

inline bool load_trust() {
    if (trust_loaded) return true;
    const auto path = trust_path();
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND) return false;
        computer_id = random_token();
        trust_loaded = write_trust(sessions, false);
        return trust_loaded;
    }
    LARGE_INTEGER size{};
    const bool bounded = GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= 32768;
    std::vector<BYTE> encrypted(bounded ? static_cast<size_t>(size.QuadPart) : 0);
    DWORD read = 0;
    const bool read_ok = bounded && ReadFile(file, encrypted.data(), static_cast<DWORD>(encrypted.size()), &read, nullptr)
        && read == encrypted.size();
    CloseHandle(file);
    DATA_BLOB input{read, encrypted.data()}, output{};
    if (!read_ok || !CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
        return false;
    const std::string json(reinterpret_cast<const char*>(output.pbData), output.cbData);
    LocalFree(output.pbData);
    const auto parsed = rta::net::json_parse(json);
    const auto id = parsed["computerId"].s();
    if (!valid_secret(id) || parsed["devices"].arr.size() > max_devices) return false;
    std::vector<Session> loaded;
    for (const auto& value : parsed["devices"].arr) {
        auto token = value["token"].s(), session_id = value["id"].s();
        if (!valid_secret(token) || !valid_secret(session_id)) return false;
        const auto expiration = value["expires"].n();
        if (expiration < 0 || expiration > wall_seconds() + session_seconds) return false;
        const auto legacy = static_cast<long long>(expiration);
        const auto remaining = legacy - wall_seconds();
        if (legacy && remaining <= 0) continue;
        const auto until = legacy ? Clock::now() + std::chrono::seconds(remaining) : Clock::time_point::max();
        loaded.push_back({std::move(token), device_name(value["name"].s()), std::move(session_id), until, legacy});
    }
    sessions = std::move(loaded);
    computer_id = id;
    receive_on_start = parsed["receive"].b;
    trust_loaded = true;
    return true;
}

inline std::string proof(const std::string& token, const std::string& message) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    unsigned char output[32]{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0)
        return {};
    auto bytes = [](const std::string& s) { return reinterpret_cast<PUCHAR>(const_cast<char*>(s.data())); };
    const bool ok = BCryptCreateHash(algorithm, &hash, nullptr, 0, bytes(token), static_cast<ULONG>(token.size()), 0) == 0
        && BCryptHashData(hash, bytes(message), static_cast<ULONG>(message.size()), 0) == 0
        && BCryptFinishHash(hash, output, sizeof(output), 0) == 0;
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!ok) return {};
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (unsigned char b : output) { result += hex[b >> 4]; result += hex[b & 15]; }
    return result;
}

inline bool revoke_device(const std::string& id) {
    auto keep = sessions;
    std::erase_if(keep, [&](const auto& s) { return id.empty() || s.id == id; });
    if (!write_trust(keep, receive_on_start)) return false;
    for (const auto& session : sessions) if (id.empty() || session.id == id) {
        mobile_rtanet::revoke(session.token);
        forget_library_audio("Bearer " + session.token);
    }
    sessions = std::move(keep);
    std::erase_if(pending_requests, [&](const auto& p) { return id.empty() || p.device == id; });
    return true;
}

inline std::string create_session(const std::string& name, long long legacy = 0) {
    if (sessions.size() >= max_devices) return fail(409, "已达已授权设备上限，请在电脑移除旧设备");
    const auto token = random_token(), id = random_token();
    if (token.empty() || id.empty()) return fail(500, "无法创建安全授权");
    const auto until = legacy ? Clock::now() + std::chrono::seconds(session_seconds) : Clock::time_point::max();
    auto updated = sessions;
    updated.push_back({token, name, id, until, legacy});
    if (!write_trust(updated, receive_on_start)) return fail(500, "电脑无法保存授权");
    sessions = std::move(updated);
    return {};
}

inline void expire_pair_requests(Clock::time_point now) {
    std::erase_if(pending_requests, [&](const auto& p) { return now >= p.until; });
}
inline std::string pair_state(const char* state) {
    return std::string("{\"ok\":true,\"state\":\"") + state + "\"}";
}
inline std::string approve_request(const std::string& id, bool allowed) {
    expire_pair_requests(Clock::now());
    auto pair = std::find_if(pending_requests.begin(), pending_requests.end(), [&](const auto& p) {
        return p.id == id && p.decision == PairDecision::Waiting;
    });
    if (pair == pending_requests.end()) return fail(410, "此授权请求已结束");
    if (allowed && sessions.size() >= max_devices) return fail(409, "已达已授权设备上限，请在电脑移除旧设备");
    pair->decision = allowed ? PairDecision::Allowed : PairDecision::Denied;
    return {};
}
inline std::string pair_request(const std::string& operation, Values& p, const std::string& peer, Clock::time_point now) {
    const auto secret = p["request"];
    if (!valid_secret(secret)) return fail(400, "授权请求无效");
    expire_pair_requests(now);
    auto pair = std::find_if(pending_requests.begin(), pending_requests.end(), [&](const auto& entry) {
        return peer == entry.peer && equal(secret, entry.secret);
    });
    if (operation == "pairrequest") {
        if (pair != pending_requests.end()) return pair_state("pending");
        const auto waiting = std::count_if(pending_requests.begin(), pending_requests.end(), [](const auto& entry) {
            return entry.decision == PairDecision::Waiting;
        });
        if (waiting >= max_pending || pending_requests.size() >= max_pair_requests ||
            std::any_of(pending_requests.begin(), pending_requests.end(), [&](const auto& entry) {
                return entry.peer == peer && entry.decision == PairDecision::Waiting;
            })) return fail(429, "电脑已有待处理请求，请稍后重试");
        auto id = random_token();
        if (id.empty()) return fail(500, "无法创建安全授权请求");
        pending_requests.push_back({secret, std::move(id), device_name(p["name"]), peer, {},
                                    now + std::chrono::seconds(approval_seconds)});
        return pair_state("pending");
    }
    if (pair == pending_requests.end()) return pair_state("expired");
    if (operation == "paircancel") {
        if (!pair->device.empty()) {
            const auto id = pair->device;
            if (!revoke_device(id)) return fail(500, "电脑无法取消授权");
        } else pending_requests.erase(pair);
        return pair_state("expired");
    }
    if (pair->decision == PairDecision::Waiting) return pair_state("pending");
    if (pair->decision == PairDecision::Denied) return pair_state("denied");
    if (pair->device.empty()) {
        if (auto error = create_session(pair->name); !error.empty()) return error;
        pair->device = sessions.back().id;
    }
    const auto session = std::find_if(sessions.begin(), sessions.end(), [&](const auto& s) { return s.id == pair->device; });
    if (session == sessions.end()) return pair_state("expired");
    return "{\"ok\":true,\"state\":\"approved\",\"id\":" + quote(session->id) + ",\"token\":" + quote(session->token) + "}";
}
