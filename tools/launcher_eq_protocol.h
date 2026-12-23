// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <ktmw32.h>
#include <string>
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ktmw32.lib")

namespace rta::eq_protocol {
using std::wstring;
constexpr wchar_t path[] = L"Software\\Classes\\rlplayer";
constexpr wchar_t choice[] =
    L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\rlplayer\\UserChoice";
constexpr wchar_t owner[] = L"RLPlayer.EQ.v1";
constexpr wchar_t title[] = L"URL:RLPlayer EQ";
constexpr wchar_t commandKey[] = L"shell\\open\\command";

struct Key {
    HKEY h = nullptr;
    ~Key() { if (h) RegCloseKey(h); }
};
struct Transaction {
    HANDLE h = CreateTransaction(nullptr, nullptr, 0, 0, 0, 0, nullptr);
    ~Transaction() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};

inline bool isolated() {
    for (auto name : {L"RLPLAYER_PORT", L"RLPLAYER_LIBRARY_DIR", L"RLPLAYER_TEST_SOURCE_ROOT",
                      L"RLPLAYER_TEST_EVIDENCE_DIR", L"RTA_NET_TESTS", L"PYTEST_CURRENT_TEST"})
        if (GetEnvironmentVariableW(name, nullptr, 0)) return true;
    for (auto name : {L"RTA_NO_DEVICE", L"RLPLAYER_ISOLATE"}) {
        wchar_t value[2]{};
        DWORD n = GetEnvironmentVariableW(name, value, 2);
        if (n && (n != 1 || value[0] != L'0')) return true;
    }
    return false;
}

// Only accept an exact REG_SZ, including one trailing NUL and no embedded NUL.
inline bool read(HKEY key, LPCWSTR name, wstring& out) {
    DWORD type = 0, bytes = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &bytes) ||
        type != REG_SZ || !bytes || bytes % sizeof(wchar_t) || bytes > 65536) return false;
    out.resize(bytes / sizeof(wchar_t));
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(out.data()), &bytes) ||
        type != REG_SZ || bytes != out.size() * sizeof(wchar_t) ||
        out.find(L'\0') != out.size() - 1) return false;
    out.pop_back();
    return true;
}
inline LSTATUS put(HKEY key, LPCWSTR name, const wstring& value) {
    return RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                          static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
}
inline wstring command(const wstring& dir) { return L"\"" + dir + L"RLPlayerEQ.exe\" \"%1\""; }
inline wstring icon(const wstring& dir) { return L"\"" + dir + L"RLPlayer.exe\",0"; }

inline bool shape(HKEY key, DWORD children, DWORD values) {
    DWORD c = 0, v = 0;
    return !RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &c, nullptr, nullptr,
                             &v, nullptr, nullptr, nullptr, nullptr) && c == children && v == values;
}
// Even with our marker, leave changed commands, extra verbs and foreign data alone.
inline bool ours(HKEY root, wstring& dir) {
    Key img, shell, open, cmd;
    wstring s;
    return shape(root, 2, 3) && read(root, owner, dir) && !dir.empty() &&
        read(root, nullptr, s) && s == title && read(root, L"URL Protocol", s) && s.empty() &&
        !RegOpenKeyExW(root, L"DefaultIcon", 0, KEY_READ, &img.h) && shape(img.h, 0, 1) &&
        read(img.h, nullptr, s) && s == icon(dir) &&
        !RegOpenKeyExW(root, L"shell", 0, KEY_READ, &shell.h) && shape(shell.h, 1, 0) &&
        !RegOpenKeyExW(shell.h, L"open", 0, KEY_READ, &open.h) && shape(open.h, 1, 0) &&
        !RegOpenKeyExW(open.h, L"command", 0, KEY_READ, &cmd.h) && shape(cmd.h, 0, 1) &&
        read(cmd.h, nullptr, s) && s == command(dir);
}

inline LSTATUS update(bool remove) {
    if (isolated()) return ERROR_ACCESS_DENIED;
    wstring exe(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
    if (!n || n >= exe.size()) return ERROR_BAD_PATHNAME;
    exe.resize(n);
    const auto slash = exe.rfind(L'\\');
    // '%' can be interpreted as a ShellExecute placeholder even in a quoted path.
    if (slash == wstring::npos || exe.find_first_of(L"%\"") != wstring::npos ||
        _wcsicmp(exe.c_str() + slash + 1, L"RLPlayer.exe")) return ERROR_BAD_PATHNAME;
    const auto dir = exe.substr(0, slash + 1);
    if (!remove) {
        const DWORD attr = GetFileAttributesW((dir + L"RLPlayerEQ.exe").c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
            return ERROR_FILE_NOT_FOUND;
        Key machine, user;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &machine.h) != ERROR_FILE_NOT_FOUND)
            return ERROR_ALREADY_EXISTS;
        auto status = RegOpenKeyExW(HKEY_CURRENT_USER, choice, 0, KEY_READ, &user.h);
        wstring prog;
        if (status != ERROR_FILE_NOT_FOUND && (status || !read(user.h, L"ProgId", prog) ||
                                               _wcsicmp(prog.c_str(), L"rlplayer")))
            return ERROR_ALREADY_EXISTS;
    }

    // Make ownership checks and all changes in one transaction. Closing without
    // a commit rolls back partial writes. Never recursively delete registry data.
    Transaction tx;
    if (tx.h == INVALID_HANDLE_VALUE) return GetLastError();
    Key root;
    DWORD disposition = REG_OPENED_EXISTING_KEY;
    constexpr REGSAM access = KEY_READ | KEY_WRITE | DELETE;
    LSTATUS rc = remove
        ? RegOpenKeyTransactedW(HKEY_CURRENT_USER, path, 0, access, &root.h, tx.h, nullptr)
        : RegCreateKeyTransactedW(HKEY_CURRENT_USER, path, 0, nullptr, 0, access, nullptr,
                                  &root.h, &disposition, tx.h, nullptr);
    if (rc) return rc;
    if (disposition == REG_OPENED_EXISTING_KEY) {
        wstring previous;
        if (!ours(root.h, previous)) return ERROR_ALREADY_EXISTS;
        bool same = !_wcsicmp(previous.c_str(), dir.c_str());
        if (remove && !same) return ERROR_ACCESS_DENIED;
        if (!remove && same) return ERROR_SUCCESS;
    }
    if (remove) {
        for (LPCWSTR sub : {commandKey, L"shell\\open", L"shell", L"DefaultIcon"}) {
            rc = RegDeleteKeyTransactedW(root.h, sub, 0, 0, tx.h, nullptr);
            if (rc) return rc;
        }
        rc = RegDeleteKeyTransactedW(HKEY_CURRENT_USER, path, 0, 0, tx.h, nullptr);
    } else {
        auto leaf = [&](LPCWSTR sub, const wstring& value) {
            Key k;
            auto err = RegCreateKeyTransactedW(root.h, sub, 0, nullptr, 0, KEY_SET_VALUE,
                                               nullptr, &k.h, nullptr, tx.h, nullptr);
            return err ? err : put(k.h, nullptr, value);
        };
        if ((rc = put(root.h, nullptr, title)) || (rc = put(root.h, owner, dir)) ||
            (rc = put(root.h, L"URL Protocol", L"")) ||
            (rc = leaf(L"DefaultIcon", icon(dir))) || (rc = leaf(commandKey, command(dir)))) return rc;
    }
    if (rc) return rc;
    if (!CommitTransaction(tx.h)) return GetLastError();
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return ERROR_SUCCESS;
}

// Return true only for a standalone management operation. Unknown arguments
// (including debug flags) never opt a test launch into automatic registration.
inline bool dispatch(int& status) {
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!args) { status = ERROR_INVALID_PARAMETER; return true; }
    bool add = count >= 2 && !wcscmp(args[1], L"--register-eq-protocol");
    bool remove = count >= 2 && !wcscmp(args[1], L"--unregister-eq-protocol");
    bool normal = count == 1 || (count == 2 && (!_wcsicmp(args[1], L"--tray") ||
                                               !_wcsicmp(args[1], L"--minimized")));
    LocalFree(args);
    if (add || remove) {
        status = count == 2 ? update(remove) : ERROR_INVALID_PARAMETER;
        return true;
    }
    if (normal && !isolated()) status = update(false);
    return false;
}
} // namespace rta::eq_protocol