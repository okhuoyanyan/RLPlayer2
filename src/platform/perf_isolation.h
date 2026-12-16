// perf_isolation.h — 实验性“把其他用户进程移出所选核心”（一次性，尽力而为）
//
// 这不是清空核心：系统线程、内核 DPC/ISR、受保护进程、之后新启动的进程
// 仍可能落在这些核心上。只移动当前会话里能打开且非关键的普通用户进程。
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "platform/cpu_topology.h"

namespace rta::platform {

struct IsoEntry {
    DWORD pid = 0;
    ULONGLONG start = 0;
    DWORD_PTR mask = 0;
};

inline std::string lower_ascii(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

inline std::string narrow_name(const wchar_t* w) {
    char b[512];
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, b, (int)sizeof(b), nullptr, nullptr);
    return n > 1 ? std::string(b, (size_t)n - 1) : std::string();
}

inline ULONGLONG process_start(HANDLE h) {
    FILETIME c{}, e{}, k{}, u{};
    if (!GetProcessTimes(h, &c, &e, &k, &u)) return 0;
    ULARGE_INTEGER v;
    v.LowPart = c.dwLowDateTime;
    v.HighPart = c.dwHighDateTime;
    return v.QuadPart;
}

inline bool is_critical_process(HANDLE h) {
    using Fn = BOOL(WINAPI*)(HANDLE, PBOOL);
    static Fn fn = (Fn)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsProcessCritical");
    if (!fn) return false;
    BOOL critical = FALSE;
    return fn(h, &critical) && critical;
}

inline bool allowed_process(const std::string& name) {
    static const std::set<std::string> skip = {
        "system", "registry", "memcompression", "smss.exe", "csrss.exe", "wininit.exe",
        "winlogon.exe", "services.exe", "lsass.exe", "svchost.exe", "dwm.exe", "audiodg.exe",
        "explorer.exe", "sihost.exe", "taskhostw.exe", "ctfmon.exe", "searchindexer.exe",
        "rlplayer.exe", "rtaweb.exe", "msmpeng.exe", "securityhealthservice.exe", "nissrv.exe"
    };
    return skip.count(lower_ascii(name)) != 0;
}

inline bool apply_isolation(uint64_t keepMask, const std::string& backupPath,
                            int& moved, int& skipped, std::string& err) {
    moved = 0; skipped = 0;
    const uint64_t all = all_cpu_mask();
    const uint64_t moveMask = all & ~keepMask;
    if (moveMask == 0) {
        err = "所选核心已覆盖全部逻辑 CPU，没有可移出的核心";
        return false;
    }
    DWORD mySession = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &mySession);
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        err = "CreateToolhelp32Snapshot failed";
        return false;
    }
    std::ofstream out(backupPath, std::ios::trunc);
    if (!out) {
        CloseHandle(snap);
        err = "无法写入隔离备份";
        return false;
    }
    out << "# RLPlayer isolation v1\n";
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            const DWORD pid = pe.th32ProcessID;
            if (pid == 0 || pid == 4 || pid == GetCurrentProcessId()) continue;
            const std::string name = lower_ascii(narrow_name(pe.szExeFile));
            if (allowed_process(name)) { ++skipped; continue; }
            DWORD sid = 0;
            if (!ProcessIdToSessionId(pid, &sid) || sid != mySession) { ++skipped; continue; }
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_INFORMATION, FALSE, pid);
            if (!h) { ++skipped; continue; }
            if (is_critical_process(h)) { CloseHandle(h); ++skipped; continue; }
            DWORD_PTR oldMask = 0, sysMask = 0;
            if (!GetProcessAffinityMask(h, &oldMask, &sysMask) || oldMask == 0 ||
                (oldMask & ~(DWORD_PTR)moveMask) == 0) {
                CloseHandle(h); ++skipped; continue;
            }
            if (SetProcessAffinityMask(h, (DWORD_PTR)moveMask)) {
                out << pid << " " << process_start(h) << " " << (unsigned long long)oldMask << "\n";
                ++moved;
            } else {
                ++skipped;
            }
            CloseHandle(h);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    out.close();
    if (moved == 0) std::remove(backupPath.c_str());
    return true;
}

inline bool restore_isolation(const std::string& backupPath, int& restored, int& skipped, std::string& err) {
    restored = 0; skipped = 0;
    std::ifstream in(backupPath);
    if (!in) return true;
    std::string line;
    std::vector<IsoEntry> entries;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream is(line);
        IsoEntry e;
        unsigned long long mask = 0;
        if (!(is >> e.pid >> e.start >> mask)) continue;
        e.mask = (DWORD_PTR)mask;
        entries.push_back(e);
    }
    in.close();
    for (const IsoEntry& e : entries) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_INFORMATION, FALSE, e.pid);
        if (!h) { ++skipped; continue; }
        if (process_start(h) != e.start) { CloseHandle(h); ++skipped; continue; }
        if (SetProcessAffinityMask(h, e.mask)) ++restored; else ++skipped;
        CloseHandle(h);
    }
    std::remove(backupPath.c_str());
    return true;
}

inline int isolation_count(const std::string& backupPath) {
    std::ifstream in(backupPath);
    if (!in) return 0;
    int n = 0;
    std::string line;
    while (std::getline(in, line))
        if (!line.empty() && line[0] != '#') ++n;
    return n;
}

} // namespace rta::platform