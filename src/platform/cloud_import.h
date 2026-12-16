// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

namespace rta::platform::cloud_import {
struct Site {
    const wchar_t* id;
    const wchar_t* label;
    const wchar_t* url;
    const wchar_t* suffix;
    const wchar_t* identitySuffix;
};
inline constexpr Site sites[]{
    {L"xunlei", L"迅雷云盘", L"https://pan.xunlei.com/", L"xunlei.com", L""},
    {L"quark", L"夸克网盘", L"https://pan.quark.cn/", L"quark.cn", L"uc.cn"},
    {L"139", L"中国移动云盘", L"https://yun.139.com/", L"139.com", L"10086.cn"},
};

inline bool underDomain(std::wstring_view host, std::wstring_view domain) {
    return !domain.empty() && (host == domain ||
        (host.size() > domain.size() && host[host.size() - domain.size() - 1] == L'.' &&
         host.substr(host.size() - domain.size()) == domain));
}
inline bool allowedHost(const Site& site, std::wstring_view host) {
    return underDomain(host, site.suffix) || underDomain(host, site.identitySuffix);
}

inline std::wstring audioExtension(std::wstring_view name) {
    const auto dot = name.find_last_of(L'.');
    if (dot == name.npos || dot == 0) return {};
    std::wstring ext(name.substr(dot));
    for (auto& c : ext) if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
    static constexpr std::wstring_view extensions[]{
        L".wav", L".flac", L".mp3", L".m4a", L".aac", L".ogg", L".opus", L".ape",
        L".wv", L".aiff", L".aif", L".dsf", L".dff", L".wma"
    };
    for (const auto candidate : extensions) if (candidate == ext) return ext;
    return {};
}

inline std::wstring safeName(std::wstring_view displayed, const std::wstring& id) {
    const auto ext = audioExtension(displayed);
    if (ext.empty()) return {};
    std::wstring title;
    for (wchar_t c : displayed.substr(0, displayed.size() - ext.size())) {
        if (title.size() >= 64) break;
        if (c < 32 || c == 127 || std::wstring_view(L"<>:\"/\\|?*").find(c) != std::wstring_view::npos ||
            (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069)) c = L'_';
        title += c;
    }
    if (!title.empty() && title.back() >= 0xd800 && title.back() <= 0xdbff) title.pop_back();
    while (!title.empty() && (title.back() == L'.' || title.back() == L' ')) title.pop_back();
    return id + (title.empty() ? L"" : L"-" + title) + ext;
}

inline bool completeSize(int64_t expected, int64_t received, uint64_t onDisk) {
    return received > 0 && (expected == -1 || expected == received) && static_cast<uint64_t>(received) == onDisk;
}

inline bool audioHeader(std::wstring_view ext, std::string_view bytes) {
    const auto signature = [&](std::string_view prefix, size_t offset = 0) {
        return bytes.substr(std::min(offset, bytes.size())).substr(0, prefix.size()) == prefix;
    };
    const auto at = [&](size_t i) { return i < bytes.size() ? static_cast<unsigned char>(bytes[i]) : 0; };
    if (ext == L".wav") return (signature("RIFF") || signature("RF64")) && signature("WAVE", 8);
    if (ext == L".flac") return signature("fLaC");
    if (ext == L".m4a") return signature("ftyp", 4);
    if (ext == L".aac") return signature("ADIF") || signature("ID3") || (at(0) == 0xff && (at(1) & 0xf6) == 0xf0);
    if (ext == L".mp3") return signature("ID3") || (at(0) == 0xff && (at(1) & 0xe6) > 0xe0);
    if (ext == L".ogg" || ext == L".opus") return signature("OggS");
    if (ext == L".ape") return signature("MAC ");
    if (ext == L".wv") return signature("wvpk");
    if (ext == L".aif" || ext == L".aiff")
        return signature("FORM") && (signature("AIFF", 8) || signature("AIFC", 8));
    if (ext == L".dsf") return signature("DSD ");
    if (ext == L".dff") return signature("FRM8") && signature("DSD ", 12);
    if (ext == L".wma") return signature(std::string_view("\x30\x26\xb2\x75\x8e\x66\xcf\x11"
         "\xa6\xd9\x00\xaa\x00\x62\xce\x6c", 16));
    return false;
}
} // namespace rta::platform::cloud_import
