// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "platform/cloud_registry.h"
#include <sddl.h>

namespace rta::platform::cloud_sync {

struct Root {
    std::string id, provider, label;
    std::filesystem::path path;
};

struct RegistryKey {
    HKEY key = nullptr;
    RegistryKey(HKEY parent, const std::wstring& name) {
        RegOpenKeyExW(parent, name.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &key);
    }
    ~RegistryKey() { if (key) RegCloseKey(key); }
    RegistryKey(const RegistryKey&) = delete;
    RegistryKey& operator=(const RegistryKey&) = delete;
};

inline std::wstring currentSid() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
    alignas(TOKEN_USER) BYTE data[512]{};
    DWORD size = 0;
    const bool read = GetTokenInformation(token, TokenUser, data, sizeof(data), &size);
    CloseHandle(token);
    if (!read) return {};
    LPWSTR text = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(data)->User.Sid, &text)) return {};
    std::wstring sid(text);
    LocalFree(text);
    return sid;
}

inline std::wstring stringValue(HKEY key, const wchar_t* name) {
    DWORD bytes = 0;
    if (RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS ||
        bytes == 0 || bytes > 32768 || (bytes % sizeof(wchar_t)) != 0) return {};
    std::wstring value(bytes / sizeof(wchar_t), L'\0');
    if (RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, value.data(), &bytes) != ERROR_SUCCESS) return {};
    value.resize(wcsnlen(value.c_str(), value.size()));
    return value;
}

inline std::string opaqueId(const std::wstring& registration) {
    BCRYPT_ALG_HANDLE sha = nullptr;
    if (BCryptOpenAlgorithmProvider(&sha, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return {};
    BYTE digest[32]{};
    const auto ok = BCryptHash(sha, nullptr, 0,
        reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(registration.data())),
        static_cast<ULONG>(registration.size() * sizeof(wchar_t)), digest, sizeof(digest)) == 0;
    BCryptCloseAlgorithmProvider(sha, 0);
    if (!ok) return {};
    static constexpr char hex[] = "0123456789abcdef";
    std::string id;
    for (size_t n = 0; n < 16; ++n) {
        id += hex[digest[n] >> 4];
        id += hex[digest[n] & 15];
    }
    return id;
}

inline std::string provider(const std::wstring& registration, const std::wstring& sid, const std::wstring& app) {
    const auto prefix = L"OneDrive!" + sid + L"!";
    if (registration.size() > prefix.size() && registration.starts_with(prefix) &&
        app == L"Microsoft.OneDriveSync_8wekyb3d8bbwe!OneDrive") return "onedrive";
    return {};
}

inline bool validPath(const std::filesystem::path& path) {
    if (!path.is_absolute() || path.root_name().native().size() != 2 || !path.has_relative_path() ||
        path.lexically_normal() != path || GetDriveTypeW(path.root_path().c_str()) != DRIVE_FIXED) return false;
    WIN32_FIND_DATAW data{};
    const HANDLE found = FindFirstFileW(path.c_str(), &data);
    if (found == INVALID_HANDLE_VALUE) return false;
    FindClose(found);
    // Preserve Windows Cloud Files placeholders and exclude directory junctions or other redirects.
    return (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
        (!(data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
         (data.dwReserved0 & 0xffff0fff) == IO_REPARSE_TAG_CLOUD);
}

#ifdef RLPLAYER_CLOUD_SYNC_TEST
inline const std::vector<Root>* fixtureRoots = nullptr;
#endif

inline std::vector<Root> roots() {
#ifdef RLPLAYER_CLOUD_SYNC_TEST
    if (fixtureRoots) return *fixtureRoots;
#endif
    std::vector<Root> result;
    const auto sid = currentSid();
    if (sid.empty()) return result;
    const RegistryKey manager(HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\SyncRootManager");
    if (!manager.key) return result;
    for (DWORD index = 0; ; ++index) {
        wchar_t name[256]{};
        DWORD length = static_cast<DWORD>(std::size(name));
        const auto status = RegEnumKeyExW(manager.key, index, name, &length, nullptr, nullptr, nullptr, nullptr);
        if (status == ERROR_MORE_DATA) continue;
        if (status != ERROR_SUCCESS) break;
        const std::wstring registration(name, length);
        const RegistryKey entry(manager.key, registration);
        if (!entry.key) continue;
        const auto vendor = provider(registration, sid, stringValue(entry.key, L"AUMID"));
        if (vendor.empty()) continue;
        const RegistryKey values(entry.key, L"UserSyncRoots");
        if (!values.key) continue;
        const std::filesystem::path path(stringValue(values.key, sid.c_str()));
        if (!validPath(path)) continue;
        auto id = opaqueId(registration);
        if (id.empty()) continue;
        const auto accountKind = registration.substr(registration.rfind(L'!') + 1);
        const auto title = accountKind.starts_with(L"Personal") ? "OneDrive 个人" : "OneDrive 工作或学校";
        const auto utf8 = path.filename().u8string();
        const std::string leaf(utf8.begin(), utf8.end());
        const bool usefulName = !leaf.empty() && leaf.size() < 96 && cloud_settings::cleanField(leaf);
        auto label = std::string(title) + " · " + (usefulName ? leaf + " · " : "") + id.substr(0, 4);
        result.push_back({std::move(id), vendor, std::move(label), path});
    }
    return result;
}

inline bool matches(const cloud_registry::Account& account) {
    const auto& config = account.config;
    const auto& id = config["sync_id"].str;
    if (id.empty()) return true;
    const auto rootPath = cloud_settings::utf8ToWide(config["root"].str);
    for (const auto& root : roots())
        if (id == root.id && account.provider == root.provider && _wcsicmp(root.path.c_str(), rootPath.c_str()) == 0)
            return true;
    return false;
}

} // namespace rta::platform::cloud_sync
