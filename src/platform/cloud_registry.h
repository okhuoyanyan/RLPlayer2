// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "platform/cloud_providers.h"
#include "platform/cloud_settings.h"
#include <algorithm>
#include <iomanip>
#include <sstream>

namespace rta::platform::cloud_registry {

using rta::net::Json;

inline std::string quote(const std::string& value) {
    std::string out = "\"";
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') out += '\\';
        if (c < 32) {
            char escaped[7];
            std::snprintf(escaped, sizeof(escaped), "\\u%04x", c);
            out += escaped;
        } else out += static_cast<char>(c);
    }
    return out + '"';
}

inline std::string encode(const Json& j) {
    switch (j.type) {
        case Json::Bool: return j.b ? "true" : "false";
        case Json::Str: return quote(j.str);
        case Json::Num: {
            std::ostringstream number;
            number.imbue(std::locale::classic());
            number << std::setprecision(17) << j.num;
            return number.str();
        }
        case Json::Arr: {
            std::string array = "[";
            for (const auto& item : j.arr) {
                if (array.size() > 1) array += ',';
                array += encode(item);
            }
            return array + ']';
        }
        case Json::Obj: {
            std::string object = "{";
            for (const auto& item : j.obj) {
                if (object.size() > 1) object += ',';
                object += quote(item.first) + ':' + encode(item.second);
            }
            return object + '}';
        }
        default: return "null";
    }
}

inline Json str(std::string value) { Json j; j.type = Json::Str; j.str = std::move(value); return j; }
inline Json boolean(bool value) { Json j; j.type = Json::Bool; j.b = value; return j; }
inline Json object() { Json j; j.type = Json::Obj; return j; }

inline std::string newId() {
    unsigned char random[16]{};
    if (BCryptGenRandom(nullptr, random, sizeof(random), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return {};
    random[6] = (random[6] & 15) | 64;
    random[8] = (random[8] & 63) | 128;
    std::string id;
    const char* hex = "0123456789abcdef";
    for (size_t i = 0; i < sizeof(random); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) id += '-';
        id += hex[random[i] >> 4];
        id += hex[random[i] & 15];
    }
    return id;
}

struct Account {
    std::string id, label, provider;
    Json config;
};
struct Registry {
    std::string active;
    std::vector<Account> accounts;
    bool managed = false;

    Account* get(const std::string& id) {
        for (auto& account : accounts) if (account.id == id) return &account;
        return nullptr;
    }
};

inline bool validConfig(const Json& config) {
    return !config["driver"].str.empty() && config["addition"].type == Json::Obj;
}

inline bool mergeSnapshot(Account& account, const std::string& json) {
    Json parsed;
    if (!rta::net::json_parse_strict(json, parsed) || !parsed["ok"].b ||
        parsed["addition"].type != Json::Obj || !validConfig(account.config))
        return false;
    bool changed = false;
    auto& options = account.config.obj.at("addition");
    for (const auto& field : parsed["addition"].obj) {
        const auto& name = field.first;
        const auto& value = field.second;
        const auto rclone = cloud_providers::rcloneDriver(account.provider);
        const auto& driver = account.config["driver"].str;
        const bool sessionToken = name == "token" && (driver == "OpenListReadOnly" || (*rclone && driver == rclone));
        const bool quarkCookie = name == "cookie" && driver == "Quark";
        if (!sessionToken && !quarkCookie && name != "access_token" && name != "refresh_token" && name != "expires_at") continue;
        if (value.type == Json::Str && !value.str.empty() && value.str.size() <= 12000 &&
            cloud_settings::cleanField(value.str) && options[name].str != value.str) {
            options.obj[name] = value;
            changed = true;
        }
    }
    return changed;
}

inline bool decode(const Json& root, Registry& registry) {
    if (!root.has("accounts")) {
        if (!validConfig(root)) return false;
        const auto provider = cloud_providers::byDriver(root["driver"].str);
        registry.active = "legacy";
        registry.accounts.push_back({"legacy", provider ? provider->label : root["driver"].str,
                                     provider ? provider->id : "", root});
        return true;
    }
    if (root["version"].n() != 2 || root["accounts"].type != Json::Arr || root["accounts"].size() > 32)
        return false;
    for (const auto& item : root["accounts"].arr) {
        Account account{item["id"].str, item["label"].str, item["provider"].str, item["config"]};
        if (account.id.empty() || registry.get(account.id) || !validConfig(account.config)) return false;
        registry.accounts.push_back(std::move(account));
    }
    registry.active = root["activeId"].str;
    return registry.accounts.empty() ? registry.active.empty() : registry.get(registry.active) != nullptr;
}

inline std::string serialize(const Registry& registry) {
    std::string json = "{\"version\":2,\"activeId\":" + quote(registry.active) + ",\"accounts\":[";
    bool first = true;
    for (const auto& account : registry.accounts) {
        if (!first) json += ',';
        first = false;
        json += "{\"id\":" + quote(account.id) + ",\"label\":" + quote(account.label) +
                ",\"provider\":" + quote(account.provider) + ",\"config\":" + encode(account.config) + '}';
    }
    return json + "]}";
}

} // namespace rta::platform::cloud_registry
