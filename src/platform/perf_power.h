// perf_power.h — Windows 处理器电源策略（可逆的“基频/高性能”方案）
//
// 说明：这不是硬件锁频。用户态只能复制一个电源方案、设置最小/最大处理器状态、
// 关 Boost / 核心停放，再激活；真实频率仍受 BIOS/PBO/温度/功耗限制。
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <powrprof.h>
#include <powersetting.h>
#include <objbase.h>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

namespace rta::platform {

inline const GUID kSubProcessor =
    {0x54533251, 0x82be, 0x4824, {0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00}};
inline const GUID kProcthrottleMin =
    {0x893dee8e, 0x2bef, 0x41e0, {0x89, 0xc6, 0xb5, 0x5d, 0x09, 0x29, 0x96, 0x4c}};
inline const GUID kProcthrottleMax =
    {0xbc5038f7, 0x23e0, 0x4960, {0x96, 0xda, 0x33, 0xab, 0xaf, 0x59, 0x35, 0xec}};
inline const GUID kPerfBoostMode =
    {0xbe337238, 0x0d82, 0x4146, {0xa9, 0x60, 0x4f, 0x37, 0x49, 0xd4, 0x70, 0xc7}};
inline const GUID kCpMinCores =
    {0x0cc5b647, 0xc1df, 0x4637, {0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x83}};

inline bool is_elevated() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION e{};
    DWORD n = 0;
    const BOOL ok = GetTokenInformation(tok, TokenElevation, &e, sizeof(e), &n);
    CloseHandle(tok);
    return ok && e.TokenIsElevated != 0;
}

inline std::string guid_str(const GUID& g) {
    char b[80];
    std::snprintf(b, sizeof(b), "%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
                  (unsigned long)g.Data1, (unsigned)g.Data2, (unsigned)g.Data3,
                  (unsigned)g.Data4[0], (unsigned)g.Data4[1], (unsigned)g.Data4[2], (unsigned)g.Data4[3],
                  (unsigned)g.Data4[4], (unsigned)g.Data4[5], (unsigned)g.Data4[6], (unsigned)g.Data4[7]);
    return std::string(b);
}

inline bool guid_parse(const std::string& s, GUID& g) {
    if (s.size() < 32) return false;
    std::wstring w = L"{";
    w.append(s.begin(), s.end());
    w += L"}";
    return SUCCEEDED(CLSIDFromString(w.c_str(), &g));
}

inline bool active_scheme(GUID& g, std::string& err) {
    GUID* p = nullptr;
    const DWORD rc = PowerGetActiveScheme(nullptr, &p);
    if (rc != ERROR_SUCCESS || !p) {
        err = "PowerGetActiveScheme failed " + std::to_string(rc);
        return false;
    }
    g = *p;
    LocalFree(p);
    return true;
}

struct PowerBackup {
    bool ok = false;
    GUID previous{};
    GUID applied{};
    std::string mode;
};

inline bool read_backup(const std::string& path, PowerBackup& b) {
    std::ifstream f(path);
    if (!f) return false;
    std::string line;
    bool prev = false, app = false;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("previous=", 0) == 0) prev = guid_parse(line.substr(9), b.previous);
        else if (line.rfind("applied=", 0) == 0) app = guid_parse(line.substr(8), b.applied);
        else if (line.rfind("mode=", 0) == 0) b.mode = line.substr(5);
    }
    b.ok = prev && app;
    return b.ok;
}

inline bool backup_exists(const std::string& path) {
    std::ifstream f(path);
    return (bool)f;
}

inline bool write_backup(const std::string& path, const PowerBackup& b) {
    std::ofstream f(path, std::ios::trunc);
    if (!f) return false;
    f << "previous=" << guid_str(b.previous) << "\n";
    f << "applied=" << guid_str(b.applied) << "\n";
    f << "mode=" << b.mode << "\n";
    return f.good();
}

inline DWORD read_ac(const GUID& scheme, const GUID& setting) {
    DWORD v = 0;
    const DWORD rc = PowerReadACValueIndex(nullptr, &scheme, &kSubProcessor, &setting, &v);
    return rc == ERROR_SUCCESS ? v : (DWORD)-1;
}

inline bool set_ac_dc(const GUID& scheme, const GUID& setting, DWORD v) {
    const DWORD a = PowerWriteACValueIndex(nullptr, &scheme, &kSubProcessor, &setting, v);
    const DWORD d = PowerWriteDCValueIndex(nullptr, &scheme, &kSubProcessor, &setting, v);
    return a == ERROR_SUCCESS || d == ERROR_SUCCESS;
}

inline bool power_apply(const std::string& mode, const std::string& backupPath, std::string& err) {
    int pct = -1;
    int boost = 0;
    if (mode == "50") pct = 50;
    else if (mode == "80") pct = 80;
    else if (mode == "100") pct = 100;
    else if (mode == "boost") { pct = 100; boost = 1; }
    if (pct < 0) {
        err = "unknown power mode";
        return false;
    }
    if (!is_elevated()) {
        err = "需要管理员权限才能修改电源方案";
        return false;
    }
    // 调用方应先 power_restore 旧备份，避免嵌套方案。
    GUID active{};
    if (!active_scheme(active, err)) return false;
    GUID* dup = nullptr;
    const DWORD rc = PowerDuplicateScheme(nullptr, &active, &dup);
    if (rc != ERROR_SUCCESS || !dup) {
        err = "PowerDuplicateScheme failed " + std::to_string(rc);
        return false;
    }
    PowerBackup b;
    b.previous = active;
    b.applied = *dup;
    b.mode = mode;
    LocalFree(dup);

    bool criticalOk = true;
    criticalOk = criticalOk && set_ac_dc(b.applied, kProcthrottleMin, (DWORD)pct);
    criticalOk = criticalOk && set_ac_dc(b.applied, kProcthrottleMax, (DWORD)pct);
    // Boost: 50/80/100 关 Boost（锁基频百分比）；boost 档允许浮动到 Boost。
    set_ac_dc(b.applied, kPerfBoostMode, (DWORD)boost);
    set_ac_dc(b.applied, kCpMinCores, 100);
    if (!criticalOk) {
        PowerDeleteScheme(nullptr, &b.applied);
        err = "写入处理器电源设置失败";
        return false;
    }
    if (!write_backup(backupPath, b)) {
        PowerDeleteScheme(nullptr, &b.applied);
        err = "写入电源方案备份失败";
        return false;
    }
    const DWORD ar = PowerSetActiveScheme(nullptr, &b.applied);
    if (ar != ERROR_SUCCESS) {
        PowerDeleteScheme(nullptr, &b.applied);
        std::remove(backupPath.c_str());
        err = "PowerSetActiveScheme failed " + std::to_string(ar);
        return false;
    }
    return true;
}

inline bool power_restore(const std::string& backupPath, std::string& err) {
    PowerBackup b;
    if (!read_backup(backupPath, b)) {
        std::remove(backupPath.c_str());
        return true;
    }
    if (!is_elevated()) {
        err = "需要管理员权限才能恢复电源方案";
        return false;
    }
    const DWORD ar = PowerSetActiveScheme(nullptr, &b.previous);
    if (ar != ERROR_SUCCESS) {
        err = "PowerSetActiveScheme(restore) failed " + std::to_string(ar);
        return false;
    }
    PowerDeleteScheme(nullptr, &b.applied);
    std::remove(backupPath.c_str());
    return true;
}

struct PowerStatus {
    bool ok = false;
    bool elevated = false;
    bool backup = false;
    bool lockActive = false;
    std::string activeGuid;
    std::string mode;
    int baseMhz = 0;
    int minAc = -1;
    int maxAc = -1;
    int boost = -1;
};

struct PerfProcessorPowerInfo {
    ULONG Number;
    ULONG MaxMhz;
    ULONG CurrentMhz;
    ULONG MhzLimit;
    ULONG MaxIdleState;
    ULONG CurrentIdleState;
};

inline int cpu_base_mhz() {
    const int n = (int)GetActiveProcessorCount(0);
    if (n <= 0) return 0;
    std::vector<PerfProcessorPowerInfo> info((size_t)n);
    const DWORD rc = CallNtPowerInformation(ProcessorInformation, nullptr, 0,
                                            info.data(), (DWORD)(info.size() * sizeof(info[0])));
    if (rc != ERROR_SUCCESS) return 0;
    DWORD mhz = 0;
    for (const auto& p : info) if (p.MaxMhz > mhz) mhz = p.MaxMhz;
    return (int)mhz;
}

inline PowerStatus power_status(const std::string& backupPath) {
    PowerStatus s;
    s.elevated = is_elevated();
    GUID active{};
    std::string err;
    if (!active_scheme(active, err)) return s;
    s.ok = true;
    s.activeGuid = guid_str(active);
    s.baseMhz = cpu_base_mhz();
    PowerBackup b;
    s.backup = read_backup(backupPath, b);
    if (s.backup) {
        s.mode = b.mode;
        s.lockActive = (guid_str(b.applied) == s.activeGuid);
    }
    s.minAc = (int)read_ac(active, kProcthrottleMin);
    s.maxAc = (int)read_ac(active, kProcthrottleMax);
    s.boost = (int)read_ac(active, kPerfBoostMode);
    return s;
}

} // namespace rta::platform