// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <map>
#include <string>
#include <string_view>

namespace rta::platform::cloud_openlist_grant {

struct Grant {
    const char* provider;
    const char* issuer;
    std::string_view alias;
    bool accessToken;
    bool optionalAccessToken;
    bool globalRegion;
};

// OpenList APIPages driver identifiers. Each entry additionally requires
// support from the loaded Go DLL before it can be offered or activated.
inline constexpr Grant grants[]{
    {"baidu", "baiduyun_go", {}, false, true, false},
    {"115", "115cloud_go", {}, true, false, false},
    {"123", "123cloud_oa", {}, false, false, false},
    {"aliyun", "alicloud_go", {}, false, false, false},
    {"onedrive", "onedrive_pr", "onedrive_go", false, false, true},
    {"google", "googleui_go", {}, false, false, false},
};

inline constexpr const char* url = "https://api.oplist.org/";

inline constexpr const Grant* find(std::string_view provider) {
    for (const auto& grant : grants) if (provider == grant.provider) return &grant;
    return nullptr;
}

inline bool legacySupported(std::string_view provider) {
    return provider == "baidu" || provider == "115";
}

inline bool isBaiduToken(std::string_view value) {
    return value.starts_with("121.") || value.starts_with("122.");
}

inline bool tokenField(std::string_view value) {
    if (value.empty()) return false;
    for (const unsigned char c : value) if (c < 0x21 || c > 0x7e) return false;
    return true;
}

inline bool validForm(const Grant& grant, const std::map<std::string, std::string>& fields) {
    using namespace std::string_view_literals;
    const auto value = [&](const char* key) -> std::string_view {
        const auto it = fields.find(key);
        return it == fields.end() ? std::string_view{} : it->second;
    };
    for (const auto& [key, content] : fields) {
        if (key == "mode" || key == "provider" || key == "label" || key == "root" ||
            key == "openlistConsent" || key == "refresh_token" || key == "issuer") continue;
        if (key == "access_token" && (grant.accessToken || grant.optionalAccessToken)) continue;
        if (key == "region" && grant.globalRegion) continue;
        if (key == "drive_type" && std::string_view(grant.provider) == "aliyun") continue;
        return false;
    }
    const auto issuer = value("issuer");
    if (fields.contains("issuer") && (issuer.empty() || (issuer != grant.issuer && issuer != grant.alias)))
        return false;
    if (fields.contains("region") && value("region") != "global"sv) return false;
    if (fields.contains("drive_type") && value("drive_type") != "default"sv &&
        value("drive_type") != "resource"sv && value("drive_type") != "backup"sv) return false;
    const auto refresh = value("refresh_token");
    const auto access = value("access_token");
    return value("mode") == "grant"sv && value("provider") == grant.provider &&
           value("openlistConsent") == "1"sv && tokenField(refresh) && ((!grant.accessToken && access.empty()) || tokenField(access)) &&
           (grant.provider == "baidu"sv || !(isBaiduToken(refresh) || isBaiduToken(access)));
}

}  // namespace rta::platform::cloud_openlist_grant
