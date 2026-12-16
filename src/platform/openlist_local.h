// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <algorithm>
#include <cstddef>
#include <cwchar>
#include <filesystem>
#include <string>
#include <vector>
#include "platform/cloudcore.h"

namespace rta::platform::openlist_local {

namespace fs = std::filesystem;
using namespace cloud_registry;

inline fs::path executable() {
    return CloudCore::installDirectory() / L"tools" / L"openlist" / L"openlist.exe";
}

inline fs::path directory() {
    return CloudCore::installDirectory() / L"data" / L"openlist-local";
}

inline bool plainPath(const fs::path& path, bool directory) {
    const auto attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_REPARSE_POINT) &&
           ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0) == directory;
}

inline bool available() { return plainPath(executable(), false); }

struct Handle {
    HANDLE value = nullptr;
    explicit Handle(HANDLE h = nullptr) : value(h) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { if (*this) CloseHandle(value); }
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
};

struct State {
    unsigned port = 0;
    DWORD pid = 0;
    std::string created;
};

inline std::string processStamp(HANDLE process) {
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) return {};
    ULARGE_INTEGER stamp{};
    stamp.LowPart = created.dwLowDateTime;
    stamp.HighPart = created.dwHighDateTime;
    return std::to_string(stamp.QuadPart);
}

inline bool readState(State& state) {
    std::string raw;
    const auto result = cloud_settings::read(directory() / L"service.dat", true, raw);
    if (result == cloud_settings::ReadResult::Missing) return true;
    Json json;
    if (result != cloud_settings::ReadResult::Loaded || !net::json_parse_strict(raw, json) ||
        json["port"].type != Json::Num || json["port"].num < 1 || json["port"].num > 65535 ||
        json["pid"].type != Json::Num || json["pid"].num < 0 || json["pid"].num > MAXDWORD) return false;
    state = {static_cast<unsigned>(json["port"].num), static_cast<DWORD>(json["pid"].num), json["created"].str};
    return !state.pid || !state.created.empty();
}

inline bool saveState(const State& state) {
    auto json = object();
    auto& port = json.obj["port"];
    port.type = Json::Num;
    port.num = state.port;
    auto& pid = json.obj["pid"];
    pid.type = Json::Num;
    pid.num = state.pid;
    json.obj["created"] = str(state.created);
    auto raw = encode(json);
    return cloud_settings::write(directory() / L"service.dat", raw);
}

inline HANDLE acquireLock() {
    return CreateFileW((directory() / L"service.lock").c_str(), GENERIC_READ | GENERIC_WRITE,
                       0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
}

inline DWORD listenerOwner(unsigned port) {
    DWORD bytes = 0;
    if (GetExtendedTcpTable(nullptr, &bytes, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0) != ERROR_INSUFFICIENT_BUFFER)
        return 0;
    std::vector<DWORD> buffer((static_cast<size_t>(bytes) + sizeof(DWORD) - 1) / sizeof(DWORD));
    if (GetExtendedTcpTable(buffer.data(), &bytes, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0) != NO_ERROR) return 0;
    const auto& table = *reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(buffer.data());
    for (DWORD i = 0; i < table.dwNumEntries; ++i) {
        const auto& row = table.table[i];
        if (row.dwLocalAddr == htonl(INADDR_LOOPBACK) && ntohs(static_cast<u_short>(row.dwLocalPort)) == port)
            return row.dwOwningPid;
    }
    return 0;
}

inline unsigned availablePort(unsigned requested) {
    WSADATA winsock{};
    if (WSAStartup(MAKEWORD(2, 2), &winsock) != 0) return 0;
    const SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    unsigned result = 0;
    if (sock != INVALID_SOCKET) {
        BOOL exclusive = TRUE;
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(static_cast<u_short>(requested));
        int length = sizeof(address);
        if (setsockopt(sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) == 0 &&
            bind(sock, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0 &&
            getsockname(sock, reinterpret_cast<sockaddr*>(&address), &length) == 0) result = ntohs(address.sin_port);
        closesocket(sock);
    }
    WSACleanup();
    return result;
}

inline bool owned(const State& state, const Handle& process) {
    if (!state.pid || !process || WaitForSingleObject(process.value, 0) != WAIT_TIMEOUT ||
        state.created != processStamp(process.value)) return false;
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process.value, 0, path.data(), &size)) return false;
    path.resize(size);
    return CompareStringOrdinal(path.c_str(), -1, executable().c_str(), -1, TRUE) == CSTR_EQUAL;
}

inline std::vector<wchar_t> childEnvironment(unsigned port, const fs::path& data = directory(),
                                             const std::vector<std::wstring>& additional = {}) {
    std::vector<std::wstring> variables;
    auto env = GetEnvironmentStringsW();
    if (!env) return {};
    for (auto entry = env; *entry; entry += wcslen(entry) + 1) {
        if (_wcsnicmp(entry, L"OPENLIST_", 9) == 0 || _wcsnicmp(entry, L"ALIST_", 6) == 0 ||
            _wcsnicmp(entry, L"TMP=", 4) == 0 ||
            _wcsnicmp(entry, L"TEMP=", 5) == 0 || _wcsnicmp(entry, L"TMPDIR=", 7) == 0) continue;
        variables.emplace_back(entry);
    }
    FreeEnvironmentStringsW(env);
    variables.insert(variables.end(), {
        L"OPENLIST_ADDR=127.0.0.1", L"OPENLIST_HTTP_PORT=" + std::to_wstring(port),
        L"OPENLIST_HTTPS_PORT=-1", L"OPENLIST_FORCE_HTTPS=false", L"OPENLIST_FTP_ENABLE=false",
        L"OPENLIST_SFTP_ENABLE=false", L"OPENLIST_S3_ENABLE=false", L"OPENLIST_MCP_ENABLE=false",
        L"OPENLIST_SITE_URL=http://127.0.0.1:" + std::to_wstring(port),
        L"TEMP=" + (data / L"temp").wstring(), L"TMP=" + (data / L"temp").wstring()
    });
    variables.insert(variables.end(), additional.begin(), additional.end());
    std::sort(variables.begin(), variables.end(), [](const auto& a, const auto& b) {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    });
    std::vector<wchar_t> block;
    for (const auto& value : variables) block.insert(block.end(), value.c_str(), value.c_str() + value.size() + 1);
    block.push_back(L'\0');
    return block;
}

inline bool launch(unsigned port, PROCESS_INFORMATION& process, const fs::path& data = directory(),
                   const std::vector<std::wstring>& additional = {}) {
    auto env = childEnvironment(port, data, additional);
    if (env.empty()) return false;
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    Handle nul(CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!nul) return false;
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    if (!bytes) return false;
    std::vector<std::max_align_t> storage((bytes + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    startup.StartupInfo.wShowWindow = SW_HIDE;
    startup.StartupInfo.hStdInput = startup.StartupInfo.hStdOutput = startup.StartupInfo.hStdError = nul.value;
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &bytes)) return false;
    const auto binary = executable();
    std::wstring args = L"\"" + binary.wstring() + L"\" server --data \"" + data.wstring() + L"\"";
    const bool ran = UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                               &nul.value, sizeof(nul.value), nullptr, nullptr) &&
        CreateProcessW(binary.c_str(), args.data(), nullptr, nullptr, TRUE,
                      CREATE_NEW_CONSOLE | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED,
                      env.data(), data.c_str(), &startup.StartupInfo, &process);
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    return ran;
}

inline Json response(bool ok, const std::string& error = {}, unsigned port = 0, const char* status = nullptr) {
    auto result = object();
    result.obj["ok"] = boolean(ok);
    if (!error.empty()) result.obj["error"] = str(error);
    if (port) result.obj["url"] = str("http://127.0.0.1:" + std::to_string(port));
    if (status) result.obj["status"] = str(status);
    return result;
}

inline Json readiness(const State& state) {
    if (listenerOwner(state.port) == state.pid) return response(true, {}, state.port, "ready");
    return response(true, {}, 0, "starting");
}

inline Json status() {
    State state;
    if (!readState(state)) return response(false, "无法读取本机 OpenList 服务记录");
    Handle process(state.pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, state.pid) : nullptr);
    return owned(state, process) ? readiness(state) : response(true, {}, 0, "stopped");
}

inline bool ownsEndpoint(const std::string& url) {
    if (!plainPath(directory(), true)) return false;
    State state;
    if (!readState(state) || !state.pid ||
        url != "http://127.0.0.1:" + std::to_string(state.port)) return false;
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, state.pid));
    return owned(state, process) && listenerOwner(state.port) == state.pid;
}

inline Json start() {
    if (!available()) return response(false, "本机版 OpenList 组件未安装");
    const auto data = directory();
    std::error_code error;
    fs::create_directories(data, error);
    if (error || !plainPath(data.parent_path(), true) || !plainPath(data, true))
        return response(false, "无法访问本机 OpenList 数据目录");
    fs::create_directories(data / L"temp", error);
    if (error || !plainPath(data / L"temp", true)) return response(false, "无法访问本机 OpenList 临时目录");
    Handle lock(acquireLock());
    if (!lock) return response(false, "本机 OpenList 正在启动或停止，请稍后重试");
    State state;
    if (!readState(state)) return response(false, "无法读取本机 OpenList 服务记录");
    Handle previous(state.pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, state.pid) : nullptr);
    if (owned(state, previous)) return readiness(state);
    if (previous && WaitForSingleObject(previous.value, 0) == WAIT_TIMEOUT && processStamp(previous.value) == state.created)
        return response(false, "本机 OpenList 的进程归属无法确认");
    state.port = availablePort(state.port);
    if (!state.port) return response(false, "本机 OpenList 的端口正被其他程序使用");
    state.pid = 0;
    state.created.clear();
    if (!saveState(state)) return response(false, "无法保存本机 OpenList 服务记录");
    PROCESS_INFORMATION info{};
    if (!launch(state.port, info)) return response(false, "无法启动本机 OpenList，可改为连接已有 OpenList");
    Handle process(info.hProcess), thread(info.hThread);
    state.pid = info.dwProcessId;
    state.created = processStamp(process.value);
    if (state.created.empty() || !saveState(state) || ResumeThread(thread.value) == DWORD(-1)) {
        // The exact child created above is still suspended and has never run or spawned children.
        TerminateProcess(process.value, 1);
        return response(false, "无法确认本机 OpenList 进程归属");
    }
    if (WaitForSingleObject(process.value, 0) != WAIT_TIMEOUT)
        return response(false, "本机 OpenList 启动后退出，可重试或连接已有 OpenList");
    return readiness(state);
}

// Runs in a process created without a console, so it can join only the service's isolated console.
inline int shutdownConsole(const State& state, const Handle& process) {
    if (!owned(state, process) || state.pid != GetProcessId(process.value)) return 1;
    // CREATE_NO_WINDOW may give a console-subsystem process a hidden console.
    // Detach this helper from it before joining the independently owned one.
    if (!FreeConsole()) return 1;
    if (!AttachConsole(state.pid)) return 1;
    const bool ignoreInterrupt = SetConsoleCtrlHandler(nullptr, TRUE) != FALSE;
    DWORD pids[3]{};
    const DWORD count = GetConsoleProcessList(pids, 3);
    const DWORD self = GetCurrentProcessId();
    const bool isolated = count == 2 && ((pids[0] == self && pids[1] == state.pid) ||
                                        (pids[0] == state.pid && pids[1] == self));
    const bool sent = isolated && ignoreInterrupt && GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0);
    FreeConsole();
    return sent && WaitForSingleObject(process.value, 5000) == WAIT_OBJECT_0 ? 0 : 1;
}

inline int shutdownWorker() {
    Handle lock(acquireLock());
    State state;
    if (!lock || !readState(state)) return 1;
    if (!state.pid) return 0;
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, state.pid));
    return owned(state, process) ? shutdownConsole(state, process) : 0;
}

inline Json stop() {
    State state;
    if (!readState(state)) return response(false, "无法读取本机 OpenList 服务记录");
    if (!state.pid) return response(true);
    Handle service(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, state.pid));
    if (!owned(state, service)) return response(true);
    std::wstring host(32768, L'\0');
    const DWORD size = GetModuleFileNameW(nullptr, host.data(), static_cast<DWORD>(host.size()));
    if (!size || size >= host.size()) return response(false, "无法定位本机 OpenList 停止助手");
    host.resize(size);
    auto args = L"\"" + host + L"\" --openlist-shutdown-worker";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(host.c_str(), args.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &startup, &info)) return response(false, "无法请求本机 OpenList 停止");
    Handle process(info.hProcess), thread(info.hThread);
    DWORD code = 1;
    if (WaitForSingleObject(process.value, 6000) == WAIT_OBJECT_0 && GetExitCodeProcess(process.value, &code) && code == 0)
        return response(true);
    return response(false, "本机 OpenList 未能正常停止");
}

} // namespace rta::platform::openlist_local
