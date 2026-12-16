// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <winhttp.h>
#include <filesystem>
#include <string>
#include <vector>
#include "net/json.h"

namespace rta::platform::cloud_settings {

inline constexpr DWORD maxConfigBytes = 512 * 1024;

inline std::wstring utf8ToWide(const std::string& text) {
    if (text.empty()) return {};
    const int length = static_cast<int>(text.size());
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, nullptr, 0);
    if (!count) return {};
    std::wstring wide(count, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, wide.data(), count);
    return wide;
}

inline bool cleanField(const std::string& value) {
    for (unsigned char c : value)
        if (c < 32 || c == 127) return false;
    return value.empty() || !utf8ToWide(value).empty();
}

inline std::wstring webdavHost(const std::string& address) {
    auto scheme = address.substr(0, 8);
    for (auto& c : scheme) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    size_t authority = 0;
    if (scheme.rfind("http://", 0) == 0) authority = 7;
    if (scheme == "https://") authority = 8;
    if (!authority || address.find_first_of(" \\?#") != std::string::npos || !cleanField(address)) return {};
    const auto end = address.find('/', authority);
    const auto hostPort = address.substr(authority, end - authority);
    if (hostPort.empty() || hostPort.find_first_of("@%") != std::string::npos) return {};
    const auto wide = utf8ToWide(address);
    URL_COMPONENTSW parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = DWORD(-1);
    if (!WinHttpCrackUrl(wide.c_str(), static_cast<DWORD>(wide.size()), ICU_REJECT_USERPWD, &parts) ||
        !parts.dwHostNameLength || !parts.nPort) return {};
    std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    for (auto& c : host) if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
    return host;
}

inline bool networkTestsDisabled() {
    wchar_t value[2]{};
    return GetEnvironmentVariableW(L"RTA_NET_TESTS", value, 2) == 1 && value[0] == L'0';
}

inline bool isLoopback(const std::wstring& host) {
    return host == L"127.0.0.1" || host == L"localhost" || host == L"[::1]" || host == L"::1";
}

struct Mount {
    std::string driver, root, address, username, password;

    static Mount from(const rta::net::Json& config) {
        const auto& a = config["addition"];
        Mount mount{config["driver"].str, config["root"].str, a["address"].str,
                    a["username"].str, a["password"].str};
        if (mount.root.empty()) mount.root = a["root_folder_path"].str;
        if (mount.driver == "WebDav" && mount.root.empty()) mount.root = "/";
        return mount;
    }
};

enum class ReadResult { Missing, Loaded, Invalid };

inline ReadResult read(const std::filesystem::path& path, bool encrypted, std::string& json) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
            ? ReadResult::Missing : ReadResult::Invalid;
    }
    LARGE_INTEGER size{};
    const bool bounded = GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= maxConfigBytes;
    std::vector<BYTE> bytes(bounded ? static_cast<size_t>(size.QuadPart) : 0);
    DWORD count = 0;
    const bool loaded = bounded && ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr)
        && count == bytes.size();
    CloseHandle(file);
    if (!loaded) return ReadResult::Invalid;
    if (!encrypted) {
        json.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return ReadResult::Loaded;
    }
    DATA_BLOB input{count, bytes.data()}, output{};
    if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
        return ReadResult::Invalid;
    json.assign(reinterpret_cast<const char*>(output.pbData), output.cbData);
    SecureZeroMemory(output.pbData, output.cbData);
    LocalFree(output.pbData);
    return ReadResult::Loaded;
}

inline bool write(const std::filesystem::path& path, std::string& json) {
    unsigned char nonce[16]{};
    if (BCryptGenRandom(nullptr, nonce, sizeof(nonce), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return false;
    std::wstring temporary = path.wstring() + L".";
    const wchar_t* hex = L"0123456789abcdef";
    for (unsigned char byte : nonce) {
        temporary += hex[byte >> 4];
        temporary += hex[byte & 15];
    }
    temporary += L".tmp";
    DATA_BLOB input{static_cast<DWORD>(json.size()), reinterpret_cast<BYTE*>(json.data())}, output{};
    if (!CryptProtectData(&input, L"RLPlayer Cloud", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &output))
        return false;
    const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool saved = false;
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        saved = output.cbData <= maxConfigBytes &&
            WriteFile(file, output.pbData, output.cbData, &written, nullptr) &&
            written == output.cbData && FlushFileBuffers(file);
        CloseHandle(file);
        saved = saved && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        if (!saved) DeleteFileW(temporary.c_str());
    }
    LocalFree(output.pbData);
    return saved;
}

} // namespace rta::platform::cloud_settings
