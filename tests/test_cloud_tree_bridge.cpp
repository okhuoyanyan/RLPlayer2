// SPDX-License-Identifier: GPL-3.0-or-later
// Local-only ABI double. The real Baidu transport is exercised separately in Go.
#include <windows.h>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string_view>

namespace {
constexpr const char* error = R"({"ok":false,"error":"fixture route unavailable"})";
constexpr const char* root = R"({"ok":true,"items":[{"rel":"library","name":"library","is_dir":true}]})";
constexpr const char* selected = R"({"ok":true,"recursiveAvailable":true,"items":[{"rel":"library/album","name":"album","is_dir":true}]})";
std::atomic<bool> cancelled = false;

char* copy(const char* text) {
    const auto bytes = std::strlen(text) + 1;
    auto* value = static_cast<char*>(std::malloc(bytes));
    if (value) std::memcpy(value, text, bytes);
    return value;
}

std::filesystem::path signalPath(const wchar_t* name) {
    wchar_t executable[32768]{};
    GetModuleFileNameW(nullptr, executable, static_cast<DWORD>(std::size(executable)));
    return std::filesystem::path(executable).parent_path() / name;
}

bool enabled(const wchar_t* name) {
    return GetFileAttributesW(signalPath(name).c_str()) != INVALID_FILE_ATTRIBUTES;
}

void signal(const wchar_t* name) {
    const auto file = CreateFileW(signalPath(name).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                  OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
}

bool waitFor(const wchar_t* release) {
    for (int n = 0; n < 900; ++n) {
        if (cancelled.load()) return false;
        if (enabled(release)) return true;
        Sleep(10);
    }
    return false;
}
}

#define EXPORT extern "C" __declspec(dllexport)

EXPORT int rlcloud_init(const char*) { cancelled.store(false); return 1; }
EXPORT int rlcloud_close(int) { return 0; }
EXPORT void rlcloud_free_string(char* text) { std::free(text); }
EXPORT char* rlcloud_version() { return copy("isolated tree fixture"); }
EXPORT char* rlcloud_driver_names() { return copy(R"({"drivers":["WebDav"]})"); }
EXPORT char* rlcloud_source_id(const char*) { return copy(R"({"sourceId":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"})"); }
EXPORT char* rlcloud_config_snapshot(int) { return copy(R"({"ok":true,"addition":{}})"); }
EXPORT char* rlcloud_list(int, const char* path) { return copy(std::string_view(path) == "/" ? root : error); }
EXPORT char* rlcloud_link(int, const char*) { return copy(error); }
EXPORT char* rlcloud_fetch(int, const char*) { return copy(error); }
EXPORT char* rlcloud_prepare(int, const char*) { return copy(error); }
EXPORT char* rlcloud_open_read(int, const char*, int*, long long*) { return copy(error); }
EXPORT char* rlcloud_read_at(int, long long, void*, int) { return copy(error); }
EXPORT void rlcloud_close_read(int) {}
EXPORT void rlcloud_cancel_scan_page(int) { cancelled.store(true); }

EXPORT char* rlcloud_scan_page(int, const char* path, int offset, int) {
    const std::string_view directory(path);
    if (offset != 0) return copy(error);
    if (directory == "library") return copy(selected);
    if (directory != "library/album") return copy(error);
    signal(L"ordinary-entered");
    if (!waitFor(L"release-ordinary")) return copy(error);
    return copy(R"({"ok":true,"items":[{"rel":"library/album/witness.dsf","name":"witness.dsf","is_dir":false},{"rel":"library/album/after.dff","name":"after.dff","is_dir":false},{"rel":"library/album/ordinary.opus","name":"ordinary.opus","is_dir":false}]})");
}

EXPORT char* rlcloud_scan_tree_page(int, const char* directory, const char* cursor) {
    if (std::string_view(directory) != "library") return copy(error);
    if (std::string_view(cursor) == "0") {
        if (enabled(L"invalid-second"))
            return copy(R"({"ok":true,"nextCursor":"9007199254751201","items":[{"rel":"library/album/fast-only.flac","name":"fast-only.flac","is_dir":false}]})");
        return copy(R"({"ok":true,"nextCursor":"9007199254751201","items":[{"rel":"library/album/witness.dsf","name":"witness.dsf","is_dir":false}]})");
    }
    if (std::string_view(cursor) != "9007199254751201") return copy(error);
    signal(L"second-entered");
    if (!waitFor(L"release-second")) return copy(error);
    if (enabled(L"invalid-second"))
        return copy(R"({"ok":true,"items":[{"rel":"library-neighbor/leak.flac","name":"leak.flac","is_dir":false}]})");
    return copy(R"({"ok":true,"items":[{"rel":"library/album/after.dff","name":"after.dff","is_dir":false}]})");
}
