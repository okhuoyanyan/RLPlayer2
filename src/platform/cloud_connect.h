// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "net/http_authority.h"
#include "platform/cloud_auth.h"
#include "platform/cloudcore.h"

namespace rta::platform::cloud_connect {

using namespace cloud_registry;

inline bool applicationField(std::string_view provider, std::string_view key) {
    if (provider == "139")
        return key == "app_id" || key == "app_key" || key == "app_secret" ||
               key == "app_title" || key == "channel_id" || key == "approved_redirect";
    if (provider == "onedrive") return key == "client_id" || key == "tenant" || key == "region";
    if (provider == "115") return key == "client_id";
    return key == "client_id" || key == "client_secret" || (provider == "aliyun" && key == "scope");
}

inline std::filesystem::path applicationPath(const cloud_providers::Provider& provider) {
    return CloudCore::installDirectory() /
           (L"cloud-app-" + cloud_settings::utf8ToWide(provider.id) + L".dat");
}

inline cloud_auth::Fields application(const cloud_providers::Provider& provider) {
    std::string raw;
    if (!provider.oauth || cloud_settings::read(applicationPath(provider), true, raw) !=
        cloud_settings::ReadResult::Loaded) return {};
    Json config;
    const bool valid = net::json_parse_strict(raw, config);
    SecureZeroMemory(raw.data(), raw.size());
    cloud_auth::Fields fields;
    if (!valid || config.type != Json::Obj) return fields;
    for (const auto& [key, value] : config.obj) {
        if (!applicationField(provider.id, key) || value.type != Json::Str ||
            !cloud_settings::cleanField(value.str) || value.str.size() > 2048) return {};
        fields.emplace(key, value.str);
    }
    return fields;
}

inline bool rememberApplication(const cloud_providers::Provider& provider, const cloud_auth::Fields& fields) {
    auto config = object();
    for (const auto& [key, value] : fields) {
        if (applicationField(provider.id, key) && !value.empty() && value.size() <= 2048)
            config.obj[key] = str(value);
    }
    if (config.obj.empty()) return false;
    auto serialized = encode(config);
    return cloud_settings::write(applicationPath(provider), serialized);
}

inline const char* fallbackMode(std::string_view provider) {
    return *cloud_providers::officialUrl(provider) ? "officialImport" : "localImport";
}

inline Json openListGrantCapability(const cloud_openlist_grant::Grant& grant) {
    auto capability = object();
    capability.obj["url"] = str(cloud_openlist_grant::url);
    capability.obj["issuer"] = str(grant.issuer);
    auto& aliases = capability.obj["aliases"];
    aliases.type = Json::Arr;
    aliases.arr.push_back(str(grant.issuer));
    if (!grant.alias.empty()) aliases.arr.push_back(str(std::string(grant.alias)));
    auto& inputs = capability.obj["inputs"];
    inputs.type = Json::Arr;
    const auto addInput = [&](const char* id, const char* label, const char* type, bool required) {
        auto input = object();
        input.obj = {{"id", str(id)}, {"label", str(label)}, {"type", str(type)}, {"required", boolean(required)}};
        inputs.arr.push_back(std::move(input));
    };
    addInput("refresh_token", "刷新令牌", "password", true);
    if (grant.accessToken || grant.optionalAccessToken)
        addInput("access_token", "访问令牌", "password", grant.accessToken);
    if (std::string_view(grant.provider) == "aliyun") addInput("drive_type", "云盘空间", "text", false);
    auto& regions = capability.obj["regions"];
    regions.type = Json::Arr;
    if (grant.globalRegion) {
        addInput("region", "云服务区域", "text", false);
        auto region = object();
        region.obj = {{"id", str("global")}, {"label", str("全球版")}};
        regions.arr.push_back(std::move(region));
    }
    return capability;
}

inline bool openListInstanceProvider(std::string_view provider) {
    return provider != "local" && provider != "webdav" && cloud_providers::find(provider);
}

inline bool openListLoopbackUrl(const std::string& url) {
    const bool https = url.rfind("https://", 0) == 0;
    if (!https && url.rfind("http://", 0) != 0) return false;
    const size_t start = https ? 8 : 7;
    const size_t end = url.find_first_of("/?#", start);
    const auto authority = net::parse_http_authority(url.substr(start, end - start), https ? 443 : 80);
    return authority.valid && authority.host == "127.0.0.1";
}

inline Json fallback(std::string_view provider) {
    auto result = object();
    const auto id = std::string(provider);
    result.obj = {{"ok", boolean(true)}, {"status", str("actionRequired")}, {"provider", str(id)},
                  {"mode", str(fallbackMode(provider))}, {"officialUrl", str(cloud_providers::officialUrl(provider))},
                  {"embedded", boolean(cloud_providers::hasOfficialWeb(provider))},
                  {"importAccountId", str("official:" + id)}};
    return result;
}

class Connections {
    using Clock = std::chrono::steady_clock;
    struct Connection {
        std::mutex mutex;
        CloudCore::SavePermit permit;
        Clock::time_point expires = Clock::now() + std::chrono::minutes(20);
        std::string provider, mode, authId, accountId, error;
        CloudCore* rclone = nullptr;
        bool polling = false;
    };
    std::mutex mutex_;
    std::map<std::string, std::shared_ptr<Connection>> connections_;

    static Json reply(const std::string& status, const std::string& error = {}) {
        auto result = object();
        result.obj = {{"ok", boolean(status != "error")}, {"status", str(status)}};
        if (!error.empty()) result.obj["error"] = str(error);
        return result;
    }

    static Json waiting(const std::string& id, const Connection& connection, const Json& auth = {}) {
        auto result = reply("waiting");
        result.obj["connectionId"] = str(id);
        result.obj["provider"] = str(connection.provider);
        result.obj["mode"] = str(connection.mode);
        if (connection.rclone) result.obj["readOnlyViaRclone"] = boolean(true);
        for (const char* field : {"verificationUrl", "userCode", "qrContent", "qrImage", "interval"})
            if (auth.has(field)) result.obj[field] = auth[field];
        return result;
    }

    std::shared_ptr<Connection> get(const std::string& id) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = connections_.find(id);
        return it == connections_.end() || it->second->expires <= Clock::now() ? nullptr : it->second;
    }

public:
    static std::string catalog(CloudCore& cloud, bool offline, bool localOpenList = false) {
        auto catalog = net::json_parse(cloud.providersJson());
        const bool openList = cloud.openListConnectionAvailable();
        for (auto& row : catalog.obj["providers"].arr) {
            const auto id = row["id"].str;
            const auto provider = cloud_providers::find(id);
            if (!provider) continue;
            const bool quarkDirect = !offline && openList && id == "quark";
            const bool managed = !offline && !application(*provider).empty();
            const bool rclone = !offline && !managed && *cloud_providers::rcloneDriver(id) &&
                                cloud.rcloneAuthorizationAvailable();
            row.obj["managedAuthorization"] = boolean(managed || rclone || quarkDirect);
            row.obj["managedReadOnlyViaRclone"] = boolean(rclone);
            const bool instance = openList && openListInstanceProvider(id);
            const auto grant = cloud_openlist_grant::find(id);
            const bool sharedGrant = !offline && instance && grant && cloud.openListGrantAvailable(id);
            if (quarkDirect) {
                row.obj["quarkQr"] = boolean(true);
                row.obj["quarkCookie"] = boolean(true);
            }
            row.obj["defaultMode"] = str(sharedGrant ? "openlistGrant" : quarkDirect ? "qrCode" :
                !offline && instance ? "openlistInstance" :
                managed ? cloud_providers::authorizationMode(id) : rclone ? "oauth" : fallbackMode(id));
            row.obj["officialUrl"] = str(cloud_providers::officialUrl(id));
            row.obj["openListInstance"] = boolean(instance);
            if (instance && localOpenList && !offline)
                row.obj["openListLocal"] = boolean(true);
            if (sharedGrant) {
                row.obj["openListGrantUrl"] = str(cloud_openlist_grant::url);
                row.obj["openListGrant"] = openListGrantCapability(*grant);
            }
        }
        return encode(catalog);
    }

    Json begin(const cloud_providers::Provider& provider, const std::string& origin, bool offline,
               CloudCore* cloud = nullptr, bool rcloneConsent = false) {
        auto fields = offline ? cloud_auth::Fields{} : application(provider);
        if (!offline && std::string_view(provider.id) == "quark" && fields.empty())
            fields["quark_tv"] = "1";
        auto rclone = !offline && fields.empty() && cloud && *cloud_providers::rcloneDriver(provider.id) &&
                      cloud->rcloneAuthorizationAvailable() ? cloud : nullptr;
        if (rclone && !rcloneConsent) {
            auto result = reply("error", "请确认通过 rclone 以只读方式访问后再授权");
            result.obj["readOnlyViaRclone"] = boolean(true);
            return result;
        }
        return begin(provider, origin, fields, rclone);
    }

    Json begin(const cloud_providers::Provider& provider, const std::string& origin, const cloud_auth::Fields& fields,
               CloudCore* rclone = nullptr) {
        if (fields.empty() && !rclone) return fallback(provider.id);
        const auto id = cloud_auth::randomId();
        if (id.empty()) return reply("error", "无法创建安全授权会话");
        auto connection = std::make_shared<Connection>();
        connection->provider = provider.id;
        connection->rclone = rclone;
        connection->mode = rclone ? "oauth" :
            (std::string_view(provider.id) == "quark" ? "qrCode" : cloud_providers::authorizationMode(provider.id));
        auto started = rclone ? rclone->startRcloneAuthorization(provider.id) :
                               net::json_parse(cloud_auth::start(provider.id, fields, origin));
        if (!started["ok"].b)
            return reply("error", rclone ? "无法启动官方授权，请稍后重试" : started["error"].str);
        connection->authId = started["authId"].str;
        if (rclone) {
            const auto& url = started["authorizeUrl"].str;
            const char* issuer = connection->provider == "google" ? "https://accounts.google.com" : "https://login.microsoftonline.com";
            if (connection->authId.empty() || !cloud_auth::exactVerification(url, issuer)) {
                if (!connection->authId.empty()) rclone->cancelRcloneAuthorization(connection->authId);
                return reply("error", "官方授权地址无效");
            }
            started.obj["verificationUrl"] = str(url);
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto it = connections_.begin(); it != connections_.end();) {
                if (it->second->expires <= Clock::now()) it = connections_.erase(it);
                else ++it;
            }
            if (connections_.size() >= 32 || !connections_.emplace(id, connection).second) {
                discard(*connection);
                return reply("error", "授权会话已满，请稍后再试");
            }
        }
        return waiting(id, *connection, started);
    }

    Json cancel(const std::string& id) {
        const auto connection = get(id);
        if (!connection) return reply("error", "找不到授权会话，请重新开始");
        std::lock_guard<std::mutex> guard(connection->permit.mutex);
        if (connection->permit.committed) return reply("error", "授权已保存，可以在网盘列表中查看");
        connection->permit.cancelled = true;
        discard(*connection);
        return reply("cancelled");
    }

    Json poll(const std::string& id, CloudCore& cloud) {
        return poll(id, [&](const std::string& provider, const std::string& authId,
                            const cloud_auth::Fields& tokens, CloudCore::SavePermit& permit, bool rclone) {
            int status = 0;
            return net::json_parse(cloud.saveConfigJson(
                {{"provider", provider}, {"authId", authId}}, tokens, status, &permit, rclone));
        });
    }

    template<class Save>
    Json poll(const std::string& id, Save save) {
        const auto connection = get(id);
        if (!connection) return reply("error", "找不到授权会话，请重新开始");
        {
            std::lock_guard<std::mutex> lock(connection->mutex);
            std::lock_guard<std::mutex> guard(connection->permit.mutex);
            if (connection->permit.cancelled) return reply("cancelled");
            if (!connection->accountId.empty()) {
                auto result = reply("connected");
                result.obj["accountId"] = str(connection->accountId);
                return result;
            }
            if (!connection->error.empty()) return reply("error", connection->error);
            if (connection->polling) return waiting(id, *connection);
            connection->polling = true;
        }

        const auto auth = connection->rclone ? connection->rclone->pollRcloneAuthorization(connection->authId) :
                                              net::json_parse(cloud_auth::poll(connection->authId));
        Json saved;
        if (auth["ok"].b && auth["status"].str == "ready") {
            auto tokens = connection->rclone ? rcloneTokens(auth) : cloud_auth::consume(connection->authId, connection->provider);
            if (!tokens.empty()) {
                saved = save(connection->provider, connection->authId, tokens, connection->permit, connection->rclone != nullptr);
                discard(*connection);
            }
        }
        std::lock_guard<std::mutex> lock(connection->mutex);
        std::lock_guard<std::mutex> guard(connection->permit.mutex);
        connection->polling = false;
        if (connection->permit.cancelled) return reply("cancelled");
        const bool authorizationError = !auth["ok"].b || auth["status"].str == "error";
        if (authorizationError || (auth["status"].str == "ready" && !saved["ok"].b)) {
            connection->error = authorizationError && !connection->rclone ? auth["error"].str : saved["error"].str;
            if (connection->error.empty()) connection->error = "官方授权未完成，请重新开始";
            return reply("error", connection->error);
        }
        if (saved["ok"].b) {
            connection->accountId = saved["activeId"].str;
            auto result = reply("connected");
            result.obj["accountId"] = str(connection->accountId);
            return result;
        }
        return waiting(id, *connection);
    }

private:
    static void discard(const Connection& connection) {
        if (connection.rclone) connection.rclone->cancelRcloneAuthorization(connection.authId);
        else cloud_auth::cancel(connection.authId);
    }

    static cloud_auth::Fields rcloneTokens(const Json& reply) {
        cloud_auth::Fields result;
        const auto& addition = reply["addition"];
        if (addition["token"].type != Json::Str || addition["token"].str.empty()) return result;
        for (const char* key : {"token", "drive_id", "drive_type"})
            if (addition[key].type == Json::Str) result.emplace(key, addition[key].str);
        return result;
    }
};

} // namespace rta::platform::cloud_connect
