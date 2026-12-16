// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <charconv>
#include <thread>
#include "net/update_check.h"
#include "platform/openlist_local.h"
#include "platform/http.h"

namespace rta::platform::openlist_stock {

using namespace openlist_local;
inline constexpr auto officialSha = "23578aabc8e04770fc75b705e7ad50f7391b03f6ec7f68957fa89b7b03b3761d";

inline bool available() {
    const auto binary = executable();
    return plainPath(binary, false) && plainPath(binary.parent_path(), true) &&
           plainPath(binary.parent_path().parent_path(), true) && plainPath(CloudCore::installDirectory(), true);
}

// Confirm that the server side of the established socket still belongs to our
// exact child before writing the setup password to it.
inline bool connectedOwner(SOCKET socketHandle, const State& state) {
    sockaddr_in local{};
    int size = sizeof(local);
    if (getsockname(socketHandle, reinterpret_cast<sockaddr*>(&local), &size) != 0 ||
        local.sin_addr.s_addr != htonl(INADDR_LOOPBACK)) return false;
    DWORD bytes = 0;
    if (GetExtendedTcpTable(nullptr, &bytes, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0) != ERROR_INSUFFICIENT_BUFFER)
        return false;
    std::vector<DWORD> buffer((static_cast<size_t>(bytes) + sizeof(DWORD) - 1) / sizeof(DWORD));
    if (GetExtendedTcpTable(buffer.data(), &bytes, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0) != NO_ERROR)
        return false;
    const auto& table = *reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(buffer.data());
    for (DWORD i = 0; i < table.dwNumEntries; ++i) {
        const auto& row = table.table[i];
        if (row.dwState == MIB_TCP_STATE_ESTAB && row.dwOwningPid == state.pid &&
            row.dwLocalAddr == htonl(INADDR_LOOPBACK) && row.dwRemoteAddr == htonl(INADDR_LOOPBACK) &&
            ntohs(static_cast<u_short>(row.dwLocalPort)) == state.port &&
            static_cast<u_short>(row.dwRemotePort) == local.sin_port) return true;
    }
    return false;
}

inline bool setup(const State& state, const Handle& process, const std::string& password) {
    struct Client {
        WSADATA data{};
        int startup = WSAStartup(MAKEWORD(2, 2), &data);
        SOCKET value = startup ? INVALID_SOCKET : socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        ~Client() { if (value != INVALID_SOCKET) closesocket(value); if (!startup) WSACleanup(); }
    } client;
    if (client.value == INVALID_SOCKET) return false;
    sockaddr_in server{};
    server.sin_family = AF_INET;
    server.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    server.sin_port = htons(static_cast<u_short>(state.port));
    DWORD timeout = 2000;
    if (setsockopt(client.value, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout)) ||
        setsockopt(client.value, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout)) ||
        connect(client.value, reinterpret_cast<sockaddr*>(&server), sizeof(server)) != 0 ||
        !owned(state, process) || !connectedOwner(client.value, state)) return false;

    auto body = "{\"username\":\"admin\",\"password\":" + quote(password) + "}";
    auto message = "POST /api/public/init/setup HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(state.port) +
        "\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " + std::to_string(body.size()) +
        "\r\n\r\n" + body;
    SecureZeroMemory(body.data(), body.size());
    size_t sent = 0;
    while (sent < message.size()) {
        const int count = send(client.value, message.data() + sent, static_cast<int>(message.size() - sent), 0);
        if (count <= 0) break;
        sent += count;
    }
    SecureZeroMemory(message.data(), message.size());
    if (sent != message.size()) return false;
    char reply[1024]{};
    std::string line;
    while (line.size() < sizeof(reply) && line.find("\r\n") == std::string::npos) {
        const int count = recv(client.value, reply, sizeof(reply), 0);
        if (count <= 0) break;
        line.append(reply, count);
    }
    return line.starts_with("HTTP/1.1 200 ") && owned(state, process);
}

inline std::string endpoint(const State& state) {
    return "http://127.0.0.1:" + std::to_string(state.port);
}

inline bool initializingStatus(const State& state, const Handle& process, bool initialized) {
    if (!owned(state, process) || listenerOwner(state.port) != state.pid) return false;
    HttpRequest request;
    request.url = endpoint(state) + "/api/public/init_status";
    request.timeoutMs = 750;
    request.allowRedirects = false;
    const auto reply = http_request(request);
    Json result;
    return reply.ok && reply.body.size() < 4096 && listenerOwner(state.port) == state.pid &&
        net::json_parse_strict(std::string(reply.body.begin(), reply.body.end()), result) &&
        result["code"].n() == 200 && result["data"]["initialized"].type == Json::Bool &&
        result["data"]["initialized"].b == initialized;
}

inline bool shutdownChild(const State& state, const Handle& child) {
    if (!owned(state, child)) return false;
    // Inherit only the retained child handle. A PID from a file, UI or another
    // installation does not grant this worker control of a running process.
    HANDLE inherited = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), child.value, GetCurrentProcess(), &inherited,
                         PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, TRUE, 0)) return false;
    Handle recipient(inherited);
    std::wstring host(32768, L'\0');
    const DWORD size = GetModuleFileNameW(nullptr, host.data(), static_cast<DWORD>(host.size()));
    if (!size || size >= host.size()) return false;
    host.resize(size);
    auto args = L"\"" + host + L"\" --openlist-stock-shutdown-worker " + std::to_wstring(state.pid) + L" " +
                cloud_settings::utf8ToWide(state.created) + L" " +
                std::to_wstring(reinterpret_cast<uintptr_t>(inherited));
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    if (!bytes) return false;
    std::vector<std::max_align_t> buffer((bytes + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &bytes)) return false;
    PROCESS_INFORMATION info{};
    const bool launched = UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        &inherited, sizeof(inherited), nullptr, nullptr) &&
        CreateProcessW(host.c_str(), args.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                       nullptr, nullptr, &startup.StartupInfo, &info);
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    if (!launched) return false;
    Handle worker(info.hProcess), thread(info.hThread);
    DWORD code = 1;
    // The first helper to finish must confirm that the scoped child is gone.
    return WaitForSingleObject(worker.value, 6000) == WAIT_OBJECT_0 &&
        GetExitCodeProcess(worker.value, &code) && code == 0 && WaitForSingleObject(child.value, 0) == WAIT_OBJECT_0;
}

inline int shutdownWorker(std::string_view pid, std::string_view created, std::string_view inherited) {
    const auto read = [](std::string_view text, auto& value) {
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
        return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && value;
    };
    State state;
    uintptr_t handleValue = 0;
    if (!read(pid, state.pid) || !read(inherited, handleValue) || created.empty()) return 1;
    state.created = created;
    Handle process(reinterpret_cast<HANDLE>(handleValue));
    return shutdownConsole(state, process);
}

inline bool safeRunFiles(const fs::path& run, bool checkDatabase = true) {
    std::error_code error;
    fs::recursive_directory_iterator it(run, error), end;
    for (; !error && it != end; it.increment(error)) {
        const auto& path = it->path();
        const auto attr = GetFileAttributesW(path.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
        if (!checkDatabase || (attr & FILE_ATTRIBUTE_DIRECTORY)) continue;
        const auto name = path.filename().wstring();
        if (name.ends_with(L".db") || name.ends_with(L".db-wal") || name.ends_with(L".db-shm") ||
            name.ends_with(L".db-journal") || name.ends_with(L".log")) return false;
    }
    return !error;
}

class Companion {
    std::mutex mutex_;
    State state_;
    Handle child_;
    fs::path run_;
    std::string password_;
    bool stopping_ = false;

    bool stopLocked() {
        SecureZeroMemory(password_.data(), password_.size());
        password_.clear();
        if (child_ && WaitForSingleObject(child_.value, 0) == WAIT_TIMEOUT && !shutdownChild(state_, child_))
            return false;
        if (child_) {
            CloseHandle(child_.value);
            child_.value = nullptr;
        }
        state_ = {};
        if (!run_.empty() && plainPath(run_.parent_path(), true) && plainPath(run_, true) && safeRunFiles(run_, false)) {
            std::error_code error;
            fs::remove_all(run_, error);
        }
        run_.clear();
        return true;
    }

    bool startLocked() {
        if (!stopLocked() || !available()) return false;
        const auto binary = executable();
        Handle seal(CreateFileW(binary.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        std::string hash, errorText;
        const auto native = binary.u8string();
        if (!seal || !rta::update::sha256_file(std::string(native.begin(), native.end()), hash, errorText) ||
            hash != officialSha) return false;
        const auto id = newId();
        if (id.empty()) return false;
        const auto root = CloudCore::installDirectory() / L"data";
        const auto parent = root / L"openlist-stock-ephemeral";
        std::error_code error;
        fs::create_directory(root, error);
        if (error || !plainPath(root, true)) return false;
        fs::create_directory(parent, error);
        if (error || !plainPath(parent, true)) return false;
        auto run = parent / cloud_settings::utf8ToWide(id);
        if (!fs::create_directory(run, error) || error || !plainPath(run, true)) return false;
        run_ = std::move(run);
        if (!fs::create_directory(run_ / L"temp", error) || error || !plainPath(run_ / L"temp", true)) return false;
        const auto path = run_.generic_wstring();
        if (path.size() < 4 || path[1] != L':' || path[2] != L'/' || path.find(L'?') != std::wstring::npos)
            return false;
        state_.port = availablePort(0);
        if (!state_.port) return false;
        const std::vector<std::wstring> env{
            L"OPENLIST_DB_FILE=//./" + path + L"/storage.db?vfs=memdb&label=.db",
            L"OPENLIST_LOG_ENABLE=false", L"OPENLIST_TEMP_DIR=" + (run_ / L"temp").wstring(),
            L"OPENLIST_BLEVE_DIR=" + (run_ / L"bleve").wstring(),
        };
        PROCESS_INFORMATION info{};
        if (!launch(state_.port, info, run_, env)) return false;
        child_.value = info.hProcess;
        Handle thread(info.hThread);
        state_.pid = info.dwProcessId;
        state_.created = processStamp(child_.value);
        if (state_.created.empty() || !owned(state_, child_) || ResumeThread(thread.value) == DWORD(-1)) {
            // This is the exact newly created child and it has never run.
            TerminateProcess(child_.value, 1);
            WaitForSingleObject(child_.value, 2000);
            return false;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (owned(state_, child_) && std::chrono::steady_clock::now() < deadline) {
            if (initializingStatus(state_, child_, false)) {
                // If the pinned build ever ignores memdb, ordinary startup
                // creates a SQLite file while migrating the empty database.
                if (!safeRunFiles(run_)) return false;
                const auto first = newId(), second = newId();
                if (first.empty() || second.empty()) return false;
                password_ = first + second;
                return setup(state_, child_, password_) && initializingStatus(state_, child_, true) &&
                    safeRunFiles(run_);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
        return false;
    }

public:
    bool owns(DWORD pid) {
        std::lock_guard<std::mutex> lock(mutex_);
        return pid != 0 && pid == state_.pid && !password_.empty() && !stopping_ &&
            owned(state_, child_) && listenerOwner(state_.port) == pid;
    }

    Json runtime() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) return {};
        if (password_.empty() || !owned(state_, child_) || listenerOwner(state_.port) != state_.pid) {
            if (!startLocked()) { stopLocked(); return {}; }
        }
        if (!safeRunFiles(run_)) return {};
        auto result = object();
        Json pid;
        pid.type = Json::Num;
        pid.num = state_.pid;
        result.obj = {{"url", str(endpoint(state_))}, {"admin_password", str(password_)}, {"pid", pid}};
        return result;
    }

    void stop() {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        stopLocked();
    }
};

inline Companion& companion() { static Companion service; return service; }
inline Json runtime() { return companion().runtime(); }
inline bool owns(DWORD pid) { return companion().owns(pid); }
inline void stop() { companion().stop(); }

}  // namespace rta::platform::openlist_stock
