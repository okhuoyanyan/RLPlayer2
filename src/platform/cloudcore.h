// cloudcore.h — RLPlayer 内置云盘内核（由裁剪后的 OpenList 源码编译成 rlcloud.dll）
// 只通过 C ABI 通信，不把 Go 类型带进 C++。DLL 缺失或未配置时所有端点返回结构化错误。
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <vector>
#include <sstream>
#include <filesystem>
#include <stdexcept>
#include <memory>
#include "platform/cloud_registry.h"
#include "platform/cloud_openlist_grant.h"
#include "platform/cloud_sync.h"

namespace rta::platform {

class CloudCore {
    struct Lease {
        int handle;
        int (__cdecl* close)(int);
        std::string accountId, sourceId, managedOpenListUrl;
        bool sensitive;
        DWORD stockPid = 0;
        std::mutex tokens;
        Lease(int handle, int (__cdecl* close)(int), std::string account, std::string source, bool sensitive,
              std::string managedUrl, DWORD stockProcess = 0)
            : handle(handle), close(close), accountId(std::move(account)), sourceId(std::move(source)),
              managedOpenListUrl(std::move(managedUrl)), sensitive(sensitive), stockPid(stockProcess) {}
        ~Lease() { if (handle > 0) close(handle); }
    };
public:
    struct SavePermit {
        std::mutex mutex;
        bool cancelled = false;
        bool committed = false;
    };
    static CloudCore& instance() { static CloudCore c; return c; }
    static bool isSource(const std::string& path) { return path.rfind("rlcloud://", 0) == 0; }
    static std::filesystem::path installDirectory() { return exeDir(); }
    bool rcloneAuthorizationAvailable() {
        std::lock_guard<std::mutex> lk(mu_);
        std::string ignored;
        return loadLibraryLocked(ignored) && oauthStart_ && oauthPoll_ && oauthCancel_;
    }
    bool openListConnectionAvailable() {
        std::lock_guard<std::mutex> lk(mu_);
        std::string ignored;
        return loadLibraryLocked(ignored) && snapshot_ && openListAvailable_ && openListAvailable_() == 1;
    }
    bool openListGrantAvailable(const std::string& provider) {
        if (!cloud_openlist_grant::find(provider)) return false;
        if (provider == "aliyun") {
            const auto available = openListStockAvailable_.load();
            if (!available || !available()) return false;
        }
        std::lock_guard<std::mutex> lk(mu_);
        std::string ignored;
        if (!loadLibraryLocked(ignored) || !snapshot_ || !openListAvailable_ || openListAvailable_() != 1) return false;
        return openListGrantSupported_ ? openListGrantSupported_(provider.c_str()) == 1
                                       : cloud_openlist_grant::legacySupported(provider);
    }
    rta::net::Json startRcloneAuthorization(const std::string& provider) {
        if (!rcloneAuthorizationAvailable()) return {};
        return consumeOAuthReply(oauthStart_(provider.c_str(), "{\"consent\":true}"));
    }
    rta::net::Json pollRcloneAuthorization(const std::string& session) {
        return consumeOAuthReply(oauthPoll_(session.c_str()));
    }
    void cancelRcloneAuthorization(const std::string& session) {
        consumeOAuthReply(oauthCancel_(session.c_str()));
    }

    std::string providersJson() {
        std::string result = "{\"ok\":true,\"providers\":[";
        bool first = true;
        for (const auto& provider : cloud_providers::all()) {
            if (!first) result += ',';
            first = false;
            result += "{\"id\":" + quote(provider.id) + ",\"label\":" + quote(provider.label) +
                ",\"driver\":" + quote(provider.driver) + ",\"reason\":" + quote(provider.reason) +
                ",\"availability\":" + quote(provider.ready ? "ready" : "unavailable") +
                ",\"oauth\":" + (provider.oauth ? "true" : "false") +
                ",\"officialWeb\":" + (cloud_providers::hasOfficialWeb(provider.id) ? "true" : "false") +
                ",\"rootType\":" + quote(provider.rootIsId ? "id" : "path") + ",\"fields\":[";
            bool firstField = true;
            for (const auto& field : provider.fields) {
                if (!firstField) result += ',';
                firstField = false;
                result += "{\"id\":" + quote(field.id) + ",\"label\":" + quote(field.label) +
                    ",\"type\":" + quote(field.type) + ",\"required\":" + (field.required ? "true" : "false") +
                    ",\"placeholder\":" + quote(field.placeholder) + '}';
            }
            result += "]}";
        }
        return result + "]}";
    }

    std::string configJson() {
        std::lock_guard<std::mutex> lk(mu_);
        std::string error;
        auto registry = readRegistry(error);
        if (!error.empty()) return errorJson(error);
        return publicConfig(registry);
    }

    using Fields = std::map<std::string, std::string>;
    using OpenListEndpointCheck = bool(*)(const std::string&);
    void setOpenListEndpointCheck(OpenListEndpointCheck check) noexcept { openListEndpointCheck_.store(check); }
    using OpenListStockRuntime = rta::net::Json(*)();
    using OpenListStockAvailable = bool(*)();
    using OpenListStockOwner = bool(*)(DWORD);
    void setOpenListStockRuntime(OpenListStockRuntime runtime, OpenListStockAvailable available,
                                 OpenListStockOwner owner) noexcept {
        openListStockRuntime_.store(runtime);
        openListStockAvailable_.store(available);
        openListStockOwner_.store(owner);
    }
    void finishOpenListStock() noexcept {
        stockClosing_ = true;
        try {
            std::vector<std::shared_ptr<Lease>> stockLeases;
            {
                std::lock_guard<std::mutex> lock(mu_);
                for (const auto& [id, lease] : leases_) if (lease->stockPid) stockLeases.push_back(lease);
            }
            for (const auto& lease : stockLeases) saveLeaseSnapshot(lease);
        } catch (...) {
            // The owned companion is still stopped by the host on exit.
        }
    }
    bool fillMobileAuthorization(const std::string& id, Fields& inputs) {
        if (id.empty()) return true;
        std::lock_guard<std::mutex> lk(mu_);
        std::string error;
        auto registry = readRegistry(error);
        const auto account = registry.get(id);
        if (!error.empty() || !account || account->provider != "139") return false;
        const auto& addition = account->config["addition"];
        for (const char* key : {"app_id", "app_key", "app_secret", "channel_id", "device_id"})
            if (inputs[key].empty() && !addition[key].str.empty()) inputs[key] = addition[key].str;
        return true;
    }

    std::string saveSyncConfigJson(const cloud_sync::Root& root, int& status) {
        using namespace cloud_registry;
        status = 400;
        std::lock_guard<std::mutex> saving(saveMu_);
        Registry registry;
        {
            std::lock_guard<std::mutex> lk(mu_);
            std::string error;
            registry = readRegistry(error);
            if (!error.empty()) return errorJson(error);
        }
        const auto path = wideToUtf8(root.path.wstring());
        for (const auto& current : registry.accounts) {
            if (current.provider == root.provider && current.config["sync_id"].str == root.id &&
                current.config["root"].str == path) {
                auto response = object();
                response.obj = {{"ok", boolean(true)}, {"activeId", str(current.id)}};
                status = 200;
                return encode(response);
            }
        }
        if (registry.accounts.size() >= 32) return errorJson("最多可保存 32 个网盘连接");
        Account account{newId(), root.label, root.provider, object()};
        if (account.id.empty()) return errorJson("暂时无法为网盘连接生成标识");
        auto addition = object();
        addition.obj["root_folder_path"] = str(path);
        account.config.obj = {{"driver", str("Local")}, {"root", str(path)}, {"addition", std::move(addition)},
                              {"sync_id", str(root.id)}, {"mount_id", str(account.id)},
                              {"data_dir", str(wideToUtf8((installDirectory() / L"data").wstring()))}};
        registry.accounts.push_back(account);
        registry.active = account.id;
        return activate(std::move(registry), account, status);
    }

    std::string saveOpenListConfigJson(const Fields& fields, int& status, bool managedInstance = false,
                                       OpenListEndpointCheck ownsEndpoint = nullptr) {
        using namespace cloud_registry;
        using namespace cloud_settings;
        status = 400;
        const auto value = [&](const char* key) {
            const auto it = fields.find(key);
            return it == fields.end() ? std::string() : it->second;
        };
        const auto mode = value("mode");
        const bool instance = mode == "instance";
        if (!instance && mode != "grant") return errorJson("请选择有效的 OpenList 连接方式");
        const auto providerId = value("provider");
        const auto provider = cloud_providers::find(providerId);
        if (!provider || providerId == "local" || providerId == "webdav")
            return errorJson("请选择有效的网盘");
        const auto grant = instance ? nullptr : cloud_openlist_grant::find(providerId);
        const bool stock = grant && providerId == "aliyun";
        const auto invalid = [&](const std::string& message) {
            return grant ? grantErrorJson(providerId, "validate", "openlist_invalid_config", message) : errorJson(message);
        };
        if (!instance && (!grant || !cloud_openlist_grant::validForm(*grant, fields)))
            return invalid("OpenList 授权来源或令牌字段与当前网盘不匹配");
        for (const auto& [key, content] : fields) {
            if (!cleanField(content) || content.size() > 12000)
                return invalid("连接设置包含无效字符");
            const bool common = key == "mode" || key == "provider" || key == "label" || key == "root";
            const bool serverField = key == "url" || key == "username" || key == "password" ||
                key == "token" || key == "meta_password" || key == "otp_code" || key == "accountId" ||
                key == "preview" || key == "previewId" || key == "cancelPreview";
            if (instance && !common && !serverField)
                return errorJson("OpenList 连接表单字段无效");
        }
        if (!(instance ? openListConnectionAvailable() : openListGrantAvailable(providerId))) {
            status = 503;
            return grant ? grantErrorJson(providerId, "init", "openlist_component_unavailable", "本机网盘组件未提供 OpenList 连接功能")
                         : errorJson("本机网盘组件未提供 OpenList 连接功能");
        }
        std::lock_guard<std::mutex> saving(saveMu_);
        const auto now = std::chrono::steady_clock::now();
        std::erase_if(openListPreviews_, [&](const auto& item) { return item.second.expires <= now; });
        const auto previewId = value("previewId");
        const bool preview = value("preview") == "1";
        if ((fields.count("preview") && !preview) || (fields.count("previewId") && previewId.empty()) ||
            (fields.count("cancelPreview") && (previewId.empty() || value("cancelPreview") != "1")) ||
            (preview && (!value("accountId").empty() || !previewId.empty())))
            return errorJson("OpenList 目录选择表单无效");
        Registry registry;
        {
            std::lock_guard<std::mutex> lk(mu_);
            std::string error;
            registry = readRegistry(error);
            if (!error.empty()) {
                if (grant) {
                    status = 500;
                    return grantErrorJson(providerId, "save", "openlist_save_failed", "无法读取已保存的网盘连接");
                }
                return errorJson(error);
            }
        }
        if (!previewId.empty()) {
            for (const auto& [key, _] : fields)
                if (key != "mode" && key != "provider" && key != "previewId" && key != "root" &&
                    key != "label" && key != "cancelPreview")
                    return errorJson("OpenList 目录选择表单无效");
            const auto pending = openListPreviews_.find(previewId);
            if (value("cancelPreview") == "1") {
                if (pending != openListPreviews_.end() && pending->second.account.provider == providerId)
                    openListPreviews_.erase(pending);
                status = 200;
                return "{\"ok\":true,\"status\":\"cancelled\"}";
            }
            if (pending == openListPreviews_.end() || pending->second.account.provider != providerId)
                return errorJson("OpenList 目录选择已过期，请重新连接");
            if (registry.accounts.size() >= 32) return invalid("最多可保存 32 个网盘连接");
            const auto root = value("root"), label = value("label");
            if (label.size() > 128) return invalid("网盘名称过长");
            const auto& knownRoots = pending->second.roots;
            if (std::find(knownRoots.begin(), knownRoots.end(), root) == knownRoots.end())
                return errorJson("请选择本次 OpenList 连接所列出的目录");
            auto account = pending->second.account;
            const auto& address = account.config["addition"]["url"].str;
            if (pending->second.managed && (!ownsEndpoint || !ownsEndpoint(address))) {
                status = 409;
                return errorJson("请先启动本机 OpenList，然后重新选择目录");
            }
            account.config.obj["root"] = str(root);
            if (!label.empty()) account.label = label;
            registry.accounts.push_back(account);
            registry.active = account.id;
            auto result = activate(std::move(registry), account, status);
            if (status == 200) openListPreviews_.erase(pending);
            return result;
        }
        const auto accountId = value("accountId");
        const auto existing = accountId.empty() ? nullptr : registry.get(accountId);
        if (!accountId.empty() && (!existing || existing->provider != providerId ||
            existing->config["driver"].str != "OpenListReadOnly" || !existing->config["openlist_login_by_username"].b ||
            existing->config["mount_id"].str.empty()))
            return errorJson("此 OpenList 连接无法按原账户重新登录，请新建连接");
        const Json oldConfig = existing ? existing->config : object();
        managedInstance = managedInstance || oldConfig["openlist_managed"].b;
        const auto& oldAddition = oldConfig["addition"];
        const auto existingRoot = oldConfig["root"].str;
        const auto sameIfProvided = [&](const char* key, const std::string& saved) {
            const auto supplied = value(key);
            return supplied.empty() || supplied == saved;
        };
        if (existing && (!sameIfProvided("url", oldAddition["url"].str) ||
            !sameIfProvided("root", existingRoot) || !sameIfProvided("username", oldAddition["username"].str) ||
            oldAddition["username"].str.empty() || !value("token").empty() || value("password").empty()))
            return errorJson("请使用原 OpenList 用户的密码重新登录");
        auto root = existing ? existingRoot : value("root");
        if (root.size() > 4096) return invalid("网盘目录过长");
        auto label = value("label");
        if (label.size() > 128) return invalid("网盘名称过长");
        auto addition = object();
        bool loginByUsername = false;
        if (instance) {
            const auto url = existing ? oldAddition["url"].str : value("url");
            const auto username = existing ? oldAddition["username"].str : value("username");
            const auto password = value("password");
            const auto otpCode = value("otp_code");
            const auto token = value("token");
            const auto metaPassword = existing && !fields.count("meta_password") ?
                oldAddition["meta_password"].str : value("meta_password");
            const auto host = webdavHost(url);
            if (host.empty() || (url.rfind("https://", 0) != 0 &&
                !(url.rfind("http://", 0) == 0 && isLoopback(host))))
                return errorJson("请输入 OpenList 的 HTTPS 地址，本机服务可使用 HTTP");
            if (managedInstance && (!ownsEndpoint || !ownsEndpoint(url))) {
                status = 409;
                return errorJson("请先启动本机 OpenList，然后重新选择目录");
            }
            if (!token.empty() && (!password.empty() || !otpCode.empty()))
                return errorJson("请使用 OpenList 令牌或用户名密码中的一种方式");
            if (username.empty() != password.empty() && token.empty())
                return errorJson("请同时填写 OpenList 用户名和密码");
            if (!otpCode.empty() && password.empty())
                return errorJson("请填写 OpenList 用户名、密码和验证码");
            loginByUsername = !username.empty() && !password.empty();
            addition.obj = {{"vendor", str(providerId)}, {"url", str(url)}};
            if (!username.empty()) addition.obj["username"] = str(username);
            if (!password.empty()) addition.obj["password"] = str(password);
            if (!token.empty()) addition.obj["token"] = str(token);
            if (!metaPassword.empty()) addition.obj["meta_password"] = str(metaPassword);
            if (!otpCode.empty()) addition.obj["otp_code"] = str(otpCode);
        } else {
            addition.obj["auth_source"] = str("openlist");
            addition.obj["refresh_token"] = str(value("refresh_token"));
            if (grant->accessToken || (grant->optionalAccessToken && !value("access_token").empty()))
                addition.obj["access_token"] = str(value("access_token"));
            if (stock && !value("drive_type").empty()) addition.obj["drive_type"] = str(value("drive_type"));
        }
        if (!instance && provider->rootIsId) {
            if (providerId == "google" || stock) {
                if (root.empty()) root = "root";
                if (root.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-") != std::string::npos)
                    return invalid("请输入有效的网盘文件夹 ID");
            } else {
                if (root.empty()) root = "0";
                if (root.find_first_not_of("0123456789") != std::string::npos)
                    return invalid("请输入有效的网盘文件夹 ID");
            }
        } else {
            if (root.empty()) root = "/";
            if (root.front() != '/' || root.find("//") != std::string::npos || root.find('\\') != std::string::npos)
                return invalid("网盘目录请以 / 开头，例如 /Music");
            std::istringstream folders(root);
            std::string folder;
            while (std::getline(folders, folder, '/'))
                if (folder == "." || folder == "..") return invalid("网盘目录不能包含 . 或 .. 路径段");
        }
        if (!existing && registry.accounts.size() >= 32) return invalid("最多可保存 32 个网盘连接");
        Account account{existing ? existing->id : newId(),
                        label.empty() ? (existing ? existing->label : provider->label) : label, providerId, object()};
        if (account.id.empty()) {
            if (grant) {
                status = 500;
                return grantErrorJson(providerId, "save", "openlist_save_failed", "暂时无法为网盘连接生成标识");
            }
            return errorJson("暂时无法为网盘连接生成标识");
        }
        account.config.obj = {{"driver", str(instance ? "OpenListReadOnly" : stock ? "OpenListAliStock" : provider->driver)},
                              {"root", str(root)}, {"addition", std::move(addition)},
                              {"mount_id", str(existing ? oldConfig["mount_id"].str : account.id)}};
        if (instance) {
            account.config.obj["openlist_login_by_username"] = boolean(loginByUsername);
            if (managedInstance) account.config.obj["openlist_managed"] = boolean(true);
        }
        if (existing) *existing = account;
        else registry.accounts.push_back(account);
        registry.active = account.id;
        return activate(std::move(registry), account, status, nullptr, preview, managedInstance);
    }

    std::string saveConfigJson(Fields fields, const Fields& authorized, int& status, SavePermit* permit = nullptr,
                               bool rcloneAuthorization = false) {
        using namespace cloud_registry;
        using namespace cloud_settings;
        const auto value = [&](const char* key) { const auto it = fields.find(key); return it == fields.end() ? std::string() : it->second; };
        const bool legacy = value("provider").empty();
        const auto provider = legacy ? cloud_providers::byDriver(value("driver")) : cloud_providers::find(value("provider"));
        status = 400;
        if (!provider || !provider->ready) return errorJson(provider ? provider->reason : "请选择有效的网盘连接类型");
        for (const auto& item : fields) {
            const auto& key = item.first;
            if (!cleanField(item.second) || item.second.size() > 12000) return errorJson("连接设置包含无效字符");
            if (key != "driver" && key != "provider" && key != "id" && key != "label" && key != "root" &&
                key != "address" && key != "username" && key != "password" && key != "authId" &&
                !(provider->id == "quark" && key == "field.cookie") &&
                !(key.rfind("field.", 0) == 0 && cloud_providers::findField(*provider, key.substr(6))))
                return errorJson("网盘连接表单字段无效");
        }

        std::lock_guard<std::mutex> saving(saveMu_);
        Registry registry;
        {
            std::lock_guard<std::mutex> lk(mu_);
            std::string error;
            registry = readRegistry(error);
            if (!error.empty()) return errorJson(error);
        }
        const auto id = value("id");
        auto previous = registry.get(id);
        if (previous && !previous->config["sync_id"].str.empty()) return errorJson("请在网盘管理中选择官方同步盘");
        if (previous && (previous->config["driver"].str == "OpenListReadOnly" ||
            previous->config["addition"]["auth_source"].str == "openlist"))
            return errorJson("请在网盘管理中重新添加 OpenList 连接");
        const auto rcloneDriver = cloud_providers::rcloneDriver(provider->id);
        const bool keepRclone = previous && *rcloneDriver && previous->config["driver"].str == rcloneDriver &&
            authorized.empty() && std::none_of(fields.begin(), fields.end(), [](const auto& field) {
                return field.first.rfind("field.", 0) == 0 && !field.second.empty();
            });
        const bool useRclone = rcloneAuthorization || keepRclone;
        if (rcloneAuthorization && (!*rcloneDriver || !id.empty() || !authorized.count("token")))
            return errorJson("网盘官方授权未返回有效凭据");
        if (legacy && id.empty()) {
            auto active = registry.get(registry.active);
            if (active && (active->provider == "local" || active->provider == "webdav")) previous = active;
        }
        if ((!id.empty() && !previous) || (previous && !legacy && previous->provider != provider->id))
            return errorJson("找不到对应的网盘账户");
        if (!previous && registry.accounts.size() >= 32) return errorJson("最多可保存 32 个网盘连接");
        Account account = previous ? *previous : Account{newId(), "", provider->id, object()};
        if (account.id.empty()) return errorJson("暂时无法为网盘连接生成标识");
        account.provider = provider->id;
        account.label = value("label").empty() ? (previous && !legacy ? previous->label : provider->label) : value("label");
        if (account.label.size() > 128) return errorJson("网盘名称过长");
        if (!previous || previous->provider != provider->id ||
            (*rcloneDriver && previous->config["driver"].str == rcloneDriver && !useRclone)) account.config = object();
        auto& config = account.config.obj;
        const bool quarkTv = account.provider == "quark" && [&] {
            const auto it = authorized.find("quark_mode");
            return it != authorized.end() && it->second == "tv";
        }();
        auto rawCookie = value("field.cookie");
        if (rawCookie.rfind("Cookie:", 0) == 0 || rawCookie.rfind("cookie:", 0) == 0)
            rawCookie = rawCookie.substr(7);
        while (!rawCookie.empty() && (rawCookie.front() == ' ' || rawCookie.front() == '\t'))
            rawCookie.erase(rawCookie.begin());
        while (!rawCookie.empty() && (rawCookie.back() == ' ' || rawCookie.back() == '\t'))
            rawCookie.pop_back();
        const bool hasOpenKeys = !value("field.app_id").empty() || !value("field.sign_key").empty();
        const bool quarkCookie = account.provider == "quark" && !quarkTv &&
            (!rawCookie.empty() || (previous && previous->config["driver"].str == "Quark" && !hasOpenKeys));
        config["driver"] = str(useRclone ? rcloneDriver :
            quarkTv ? "QuarkTV" : quarkCookie ? "Quark" : provider->driver);
        std::string root = value("root");
        if (root.size() > 4096) return errorJson("网盘目录过长");
        if (account.provider == "quark" && root.empty()) root = "0";
        auto& addition = config["addition"];
        if (addition.type != Json::Obj) addition = object();
        auto& options = addition.obj;
        const auto oldAddress = addition["address"].str;
        const auto oldUsername = addition["username"].str;
        bool replacesIdentity = !authorized.empty();
        for (const char* key : {"client_id", "app_id", "ClientID", "tenant", "region", "channel_id"}) {
            const auto requested = value((std::string("field.") + key).c_str());
            if (requested.empty() || addition[key].str == requested) continue;
            for (const char* credential : {"client_secret", "sign_key", "ClientSecret", "access_token", "refresh_token", "expires_at"})
                options.erase(credential);
            if (account.provider == "139") {
                options.erase("app_key");
                options.erase("app_secret");
            }
        }
        if (account.provider == "139") {
            const auto replaces = [&](const char* key) {
                const auto requested = value((std::string("field.") + key).c_str());
                return !requested.empty() && requested != addition[key].str;
            };
            if (replaces("device_id") || replaces("app_key") || replaces("app_secret") ||
                replaces("access_token") || replaces("refresh_token") || !authorized.empty()) {
                for (const char* token : {"access_token", "refresh_token", "expires_at"}) options.erase(token);
                replacesIdentity = true;
            }
        }
        if (account.provider == "webdav") {
            for (const char* key : {"address", "username"}) {
                options[key] = str(value(legacy ? key : (std::string("field.") + key).c_str()));
            }
            if (oldAddress != addition["address"].str || oldUsername != addition["username"].str) options.erase("password");
        }
        for (const auto& field : provider->fields) {
            if (cloud_providers::authorizationOnly(account.provider, field.id)) continue;
            if (account.provider == "webdav" && std::string_view(field.id) != "password") continue;
            const auto formField = value(legacy ? field.id : (std::string("field.") + field.id).c_str());
            if (!formField.empty()) {
                const std::string_view key(field.id);
                if (addition[field.id].str != formField &&
                    (key == "client_id" || key == "ClientID" || key == "app_id" || key == "refresh_token" ||
                     key == "access_token" || key == "region" || key == "tenant" || key == "drive_type" ||
                     key == "channel_id" || key == "app_key" || key == "app_secret" || key == "device_id" ||
                     key == "owner_msisdn"))
                    replacesIdentity = true;
                options[field.id] = str(formField);
            }
        }
        for (const auto& item : authorized) {
            const auto& key = item.first;
            if (cloud_providers::authorizationOnly(account.provider, key)) continue;
            if (quarkTv && key == "quark_mode") continue;
            if (cleanField(item.second) && !item.second.empty() && item.second.size() <= 12000 &&
                (cloud_providers::findField(*provider, key) || key == "access_token" || key == "refresh_token" ||
                 key == "expires_at" || key == "tenant" || key == "redirect_uri" ||
                 (quarkTv && (key == "device_id" || key == "query_token")) ||
                 (useRclone && (key == "token" || key == "drive_id" || key == "drive_type"))))
                options[key] = str(item.second);
        }
        if (quarkTv) {
            options.erase("cookie");
            options.erase("app_id");
            options.erase("sign_key");
        } else if (quarkCookie) {
            if (!rawCookie.empty()) {
                if (addition["cookie"].str != rawCookie) replacesIdentity = true;
                options["cookie"] = str(rawCookie);
            }
            for (const char* stale : {"app_id", "sign_key", "access_token", "refresh_token", "device_id", "query_token"})
                options.erase(stale);
        } else if (account.provider == "quark") {
            for (const char* stale : {"cookie", "device_id", "query_token"})
                options.erase(stale);
        }
        if (!value("authId").empty() && authorized.empty()) return errorJson("官方授权尚未完成或已失效");
        if (useRclone) {
            if (addition["token"].str.empty()) return errorJson("网盘官方授权未返回有效凭据");
        } else if (quarkTv) {
            if (addition["refresh_token"].str.empty() || addition["device_id"].str.empty())
                return errorJson("夸克扫码登录未返回有效凭据");
        } else if (quarkCookie) {
            if (addition["cookie"].str.empty())
                return errorJson("请填写有效的夸克网盘网页 Cookie");
        } else {
            for (const auto& field : provider->fields)
                if (field.required && addition[field.id].str.empty())
                    return errorJson(std::string("请填写") + field.label);
        }

        if (account.provider == "local") {
            const std::filesystem::path path(utf8ToWide(root));
            const auto native = path.native();
            if (!path.is_absolute() || native.rfind(L"\\\\?\\", 0) == 0 || native.rfind(L"\\\\.\\", 0) == 0 ||
                native.rfind(L"//?/", 0) == 0 || native.rfind(L"//./", 0) == 0)
                return errorJson("请输入普通的本地目录绝对路径，例如 D:\\Music");
        } else if (!provider->rootIsId) {
            if (root.empty()) root = "/";
            if (root.front() != '/' || root.rfind("//", 0) == 0 || root.find('\\') != std::string::npos)
                return errorJson("网盘目录请以 / 开头，例如 /Music");
            std::istringstream folders(root);
            std::string folder;
            while (std::getline(folders, folder, '/'))
                if (folder == ".." || folder == ".") return errorJson("网盘目录不能包含 . 或 .. 路径段");
        }
        if (account.provider == "webdav") {
            if (webdavHost(addition["address"].str).empty())
                return errorJson("请输入有效的 HTTP 或 HTTPS 地址，用户名和密码请单独填写");
            options["vendor"] = str("other");
            options["tls_insecure_skip_verify"] = boolean(false);
        } else if (account.provider != "local") {
            if (account.provider == "139" && addition["access_token"].str.empty() && addition["refresh_token"].str.empty())
                return errorJson("请先完成中国移动云盘官方授权，或输入合作应用签发的令牌");
            if (!useRclone && account.provider != "123" && account.provider != "quark" && account.provider != "189" && account.provider != "139" &&
                addition["refresh_token"].str.empty())
                return errorJson("请先完成官方授权或输入官方刷新令牌");
            options["use_online_api"] = boolean(false);
            options.erase("api_url_address");
            if (account.provider == "baidu") options["download_api"] = str("official");
            if (account.provider == "aliyun" && addition["drive_type"].str.empty()) options["drive_type"] = str("resource");
            if (account.provider == "onedrive" && addition["region"].str.empty()) options["region"] = str("global");
            if (account.config["mount_id"].str.empty() || replacesIdentity) {
                const auto identity = newId();
                if (identity.empty()) return errorJson("暂时无法为网盘连接生成标识");
                config["mount_id"] = str(identity);
            }
        }
        if (provider->rootIsId) {
            if (root.empty()) options.erase("root_folder_id");
            else options["root_folder_id"] = str(root);
        } else options["root_folder_path"] = str(root);
        config["root"] = str(root);
        config["data_dir"] = str(wideToUtf8((std::filesystem::path(exeDir()) / L"data").wstring()));

        if (previous) *previous = account;
        else registry.accounts.push_back(account);
        registry.active = account.id;
        return activate(std::move(registry), account, status, permit);
    }

    std::string switchConfigJson(const std::string& id, int& status) {
        using namespace cloud_registry;
        std::lock_guard<std::mutex> saving(saveMu_);
        Registry registry;
        {
            std::lock_guard<std::mutex> lk(mu_);
            std::string error;
            registry = readRegistry(error);
            if (!error.empty()) { status = 400; return errorJson(error); }
        }
        const auto account = registry.get(id);
        if (!account || account->provider.empty()) {
            status = 404;
            return errorJson("找不到可切换的网盘账户");
        }
        if (usesOpenListStock(*account)) {
            std::string error;
            const auto lease = acquire(id, {}, error);
            if (!lease) { status = 400; return errorJson(error); }
            std::lock_guard<std::mutex> lk(mu_);
            auto latest = readRegistry(error);
            const auto current = latest.get(id);
            if (!error.empty() || !current || sourceId(*current, latest.managed) != lease->sourceId) {
                status = 409;
                return errorJson("网盘配置已更改，请重试");
            }
            latest.active = id;
            if (!writeRegistry(latest)) { status = 500; return errorJson("暂时无法保存网盘连接"); }
            handle_ = lease->handle;
            activeLease_ = lease;
            configExists_ = true;
            status = 200;
            return publicConfig(latest);
        }
        registry.active = id;
        const auto candidate = *account;
        return activate(std::move(registry), candidate, status);
    }

    std::string statusJson() {
        std::string err;
        acquire({}, {}, err);
        std::lock_guard<std::mutex> lk(mu_);
        std::ostringstream j;
        j << "{\"ok\":" << (err.empty() ? "true" : "false");
        if (!err.empty()) j << ",\"error\":\"" << esc(err) << "\"";
        j << ",\"dll\":\"" << esc(dllPathUtf8_) << "\""
          << ",\"config\":\"" << esc(configPathUtf8_) << "\""
          << ",\"configured\":" << (configExists_ ? "true" : "false")
          << ",\"handle\":" << handle_
          << ",\"version\":\"" << esc(version_) << "\""
          << ",\"drivers\":" << driversJson_ << "}";
        return j.str();
    }

    std::string listJson(const std::string& path, const std::string& accountId = {}) {
        return cloudCall(&CloudCore::list_, path, accountId, "list");
    }

    class ScanReader {
    public:
        ScanReader(CloudCore& core, const std::string& accountId, const std::string& identity)
            : core_(core), lease_(core_.acquire(accountId, "rlcloud://" + identity + '/', error_)) {}
        ~ScanReader() { core_.saveLeaseSnapshot(lease_); }
        ScanReader(const ScanReader&) = delete;
        ScanReader& operator=(const ScanReader&) = delete;

        rta::net::Json page(const std::string& path, int offset, bool scan = true) {
            if (auto error = unavailable(); error.ok()) return error;
            if (!core_.scanPage_) {
                // Older developer DLLs can still supply one complete directory.
                return offset == 0 ? rta::net::json_parse(core_.callStringFor(lease_->handle, core_.list_, path, "list"))
                                   : failure("scan_component_outdated", "网盘组件版本过旧，请更新播放器");
            }
            return consumePage(core_.scanPage_(lease_->handle, path.c_str(), offset, scan ? 1 : 0));
        }

        bool supportsTree() const noexcept { return lease_ && core_.scanTreePage_; }
        rta::net::Json treePage(const std::string& path, const std::string& cursor) {
            if (auto error = unavailable(); error.ok()) return error;
            if (!supportsTree()) return failure("scan_recursive_unavailable", "网盘组件未提供递归分页");
            return consumePage(core_.scanTreePage_(lease_->handle, path.c_str(), cursor.c_str()));
        }

        void cancel() noexcept {
            cancelled_.store(true);
            if (lease_ && core_.cancelScanPage_) core_.cancelScanPage_(lease_->handle);
        }

    private:
        static rta::net::Json failure(const std::string& code, const std::string& message) {
            using namespace cloud_registry;
            auto reply = object();
            reply.obj = {{"ok", boolean(false)}, {"code", str(code)}, {"error", str(message)}};
            return reply;
        }
        rta::net::Json unavailable() const {
            if (cancelled_.load()) return failure("scan_cancelled", "已取消网盘读取");
            if (!lease_) return failure(error_ == openListReauthMessage ? "openlist_reauth_required" : "scan_unavailable", error_);
            if (!core_.managedOpenListOwned(lease_->managedOpenListUrl))
                return failure("scan_unavailable", "本机 OpenList 服务尚未启动");
            return {};
        }
        rta::net::Json consumePage(char* raw) {
            if (!raw) return failure("scan_invalid_listing", "网盘组件未返回目录");
            std::unique_ptr<char, FreeFn> response(raw, core_.free_);
            rta::net::Json reply;
            if (!rta::net::json_parse_strict(response.get(), reply))
                return failure("scan_invalid_listing", "网盘组件返回无效目录");
            if (reply["credentialsChanged"].b) core_.saveLeaseSnapshot(lease_);
            return reply;
        }
        CloudCore& core_;
        std::string error_;
        std::shared_ptr<Lease> lease_;
        std::atomic<bool> cancelled_{false};
    };

    std::string linkJson(const std::string& path, const std::string& accountId = {}) {
        return cloudCall(&CloudCore::link_, path, accountId, "link");
    }

    bool prewarmLinks(const std::vector<std::string>& paths, const std::string& accountId = {}) {
        if (paths.empty()) return true;
        std::string err;
        const auto lease = acquire(accountId, paths.front(), err);
        if (!lease || !prewarmLinks_) return false;
        rta::net::Json arr;
        arr.type = rta::net::Json::Arr;
        arr.arr.reserve(paths.size());
        for (const auto& p : paths) {
            if (!p.empty()) arr.arr.push_back(cloud_registry::str(p));
        }
        if (arr.arr.empty()) return true;
        const std::string payload = cloud_registry::encode(arr);
        char* raw = prewarmLinks_(lease->handle, payload.c_str());
        bool ok = false;
        if (raw) {
            const auto parsed = rta::net::json_parse(raw);
            ok = parsed["ok"].b;
            if (free_) free_(raw);
        }
        saveLeaseSnapshot(lease);
        return ok;
    }

    std::string fetchJson(const std::string& path, const std::string& accountId = {}) {
        return cloudCall(&CloudCore::fetch_, path, accountId, "fetch");
    }

    std::string prepareJson(const std::string& path, const std::string& accountId = {}) {
        return cloudCall(&CloudCore::prepare_, path, accountId, "prepare");
    }

    std::string fetchMobileJson(const std::string& path) {
        return cloudCall(&CloudCore::fetchMobile_, path, {}, "mobile fetch");
    }

    // Index only a file already enumerated under the chosen mount. This does not fetch audio.
    std::string accountSourceId(const std::string& accountId) {
        std::lock_guard<std::mutex> lk(mu_);
        std::string error;
        if (!loadLibraryLocked(error)) return {};
        auto registry = readRegistry(error);
        const auto account = registry.get(accountId);
        return account ? sourceId(*account, registry.managed) : std::string();
    }

    class Reader {
    public:
        explicit Reader(const std::string& path) : core_(CloudCore::instance()) {
            std::string err;
            lease_ = core_.acquire({}, path, err);
            if (!lease_) throw std::runtime_error(err);
            char* result = core_.openRead_(lease_->handle, path.c_str(), &id_, &size_);
            core_.saveLeaseSnapshot(lease_);
            core_.checkRead(result, lease_->sensitive);
        }
        Reader(const Reader&) = delete;
        Reader& operator=(const Reader&) = delete;
        ~Reader() {
            core_.closeRead_(id_);
            core_.saveLeaseSnapshot(lease_);
        }
        long long size() const { return size_; }
        void read(long long offset, void* data, int bytes) {
            if (!readIfRanged(offset, data, bytes))
                throw std::runtime_error("网盘未提供分段下载");
        }
        bool readIfRanged(long long offset, void* data, int bytes, bool adjacent = false) {
            if (!core_.managedOpenListOwned(lease_->managedOpenListUrl))
                throw std::runtime_error("本机 OpenList 服务尚未启动");
            const auto read = adjacent && core_.readMobileAt_ ? core_.readMobileAt_ : core_.readAt_;
            char* error = read(id_, offset, data, bytes);
            if (error && std::string_view(error) == "网盘未提供分段下载") {
                core_.free_(error);
                return false;
            }
            core_.checkRead(error, lease_->sensitive);
            return true;
        }
    private:
        CloudCore& core_;
        std::shared_ptr<Lease> lease_;
        int id_ = 0;
        long long size_ = 0;
    };

    class PlaybackPreparation {
    public:
        explicit PlaybackPreparation(const std::string& path, bool requireCache = false)
            : core_(CloudCore::instance()) {
            std::string error;
            lease_ = core_.acquire({}, path, error);
            if (!lease_ || !core_.playbackBegin_ || !core_.playbackStatus_ ||
                           !core_.playbackCancel_ || !core_.playbackClose_)
                throw std::runtime_error("网盘音频准备服务不可用");
            id_ = core_.playbackBegin_(lease_->handle, path.c_str(), requireCache ? 1 : 0);
            if (!id_) throw std::runtime_error("电脑正在准备其他网盘音频，请稍后重试");
        }
        PlaybackPreparation(const PlaybackPreparation&) = delete;
        PlaybackPreparation& operator=(const PlaybackPreparation&) = delete;
        ~PlaybackPreparation() {
            core_.playbackClose_(id_);
            core_.saveLeaseSnapshot(lease_);
        }
        std::string statusJson() const {
            char* value = core_.playbackStatus_(id_);
            if (!value) return "{\"state\":\"error\"}";
            std::string json(value);
            core_.free_(value);
            return json;
        }
        void cancel() { core_.playbackCancel_(id_); }
    private:
        CloudCore& core_;
        std::shared_ptr<Lease> lease_;
        int id_ = 0;
    };

    std::string resetJson() {
        saveActiveSnapshot();
        std::lock_guard<std::mutex> lk(mu_);
        activeLease_.reset();
        leases_.clear();
        handle_ = -1;
        configExists_ = false;
        return statusJsonLockedNoInit();
    }


private:
    CloudCore() = default;

    using InitFn = int(__cdecl*)(const char*);
    using ListFn = char*(__cdecl*)(int, const char*);
    using LinkFn = char*(__cdecl*)(int, const char*);
    using FetchFn = char*(__cdecl*)(int, const char*);
    using FreeFn = void(__cdecl*)(char*);
    using CloseFn = int(__cdecl*)(int);
    using VersionFn = char*(__cdecl*)();
    using NamesFn = char*(__cdecl*)();

    std::mutex mu_;
    std::mutex saveMu_;
    std::atomic<OpenListEndpointCheck> openListEndpointCheck_{nullptr};
    std::atomic<OpenListStockRuntime> openListStockRuntime_{nullptr};
    std::atomic<OpenListStockAvailable> openListStockAvailable_{nullptr};
    std::atomic<OpenListStockOwner> openListStockOwner_{nullptr};
    std::atomic<bool> stockClosing_{false};
    struct OpenListPreview {
        cloud_registry::Account account;
        std::vector<std::string> roots;
        std::chrono::steady_clock::time_point expires;
        bool managed;
    };
    std::map<std::string, OpenListPreview> openListPreviews_; // protected by saveMu_
    HMODULE lib_ = nullptr;
    int handle_ = -1;
    bool configExists_ = false;
    std::shared_ptr<Lease> activeLease_;
    std::map<std::string, std::shared_ptr<Lease>> leases_;
    std::map<std::string, std::shared_ptr<std::mutex>> openLocks_;
    std::string dllPathUtf8_;
    std::string configPathUtf8_;
    std::string version_;
    std::string driversJson_ = "[]";
    InitFn init_ = nullptr;
    ListFn list_ = nullptr;
    char* (__cdecl* scanPage_)(int, const char*, int, int) = nullptr;
    char* (__cdecl* scanTreePage_)(int, const char*, const char*) = nullptr;
    void (__cdecl* cancelScanPage_)(int) = nullptr;
    char* (__cdecl* prewarmLinks_)(int, const char*) = nullptr;
    LinkFn link_ = nullptr;
    FetchFn fetch_ = nullptr;
    FetchFn fetchMobile_ = nullptr;
    ListFn prepare_ = nullptr;
    char* (__cdecl* openRead_)(int, const char*, int*, long long*) = nullptr;
    char* (__cdecl* readAt_)(int, long long, void*, int) = nullptr;
    char* (__cdecl* readMobileAt_)(int, long long, void*, int) = nullptr;
    void (__cdecl* closeRead_)(int) = nullptr;
    int (__cdecl* playbackBegin_)(int, const char*, int) = nullptr;
    char* (__cdecl* playbackStatus_)(int) = nullptr;
    void (__cdecl* playbackCancel_)(int) = nullptr;
    void (__cdecl* playbackClose_)(int) = nullptr;
    FreeFn free_ = nullptr;
    CloseFn close_ = nullptr;
    VersionFn versionFn_ = nullptr;
    NamesFn namesFn_ = nullptr;
    char* (__cdecl* snapshot_)(int) = nullptr;
    int (__cdecl* openListAvailable_)() = nullptr;
    int (__cdecl* openListGrantSupported_)(const char*) = nullptr;
    char* (__cdecl* oauthStart_)(const char*, const char*) = nullptr;
    char* (__cdecl* oauthPoll_)(const char*) = nullptr;
    char* (__cdecl* oauthCancel_)(const char*) = nullptr;

    rta::net::Json consumeOAuthReply(char* raw) {
        if (!raw) return {};
        auto result = rta::net::json_parse(raw);
        SecureZeroMemory(raw, std::strlen(raw));
        free_(raw);
        return result;
    }
    char* (__cdecl* sourceId_)(const char*) = nullptr;

    static std::string esc(const std::string& s) {
        std::string o;
        for (unsigned char c : s) {
            switch (c) {
                case '\\': o += "\\\\"; break;
                case '"': o += "\\\""; break;
                case '\n': o += "\\n"; break;
                case '\r': o += "\\r"; break;
                case '\t': o += "\\t"; break;
                default:
                    if (c < 0x20) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
                    else o += (char)c;
            }
        }
        return o;
    }

    static std::string errorJson(const std::string& e) {
        return "{\"ok\":false,\"error\":\"" + esc(e) + "\"}";
    }

    // Matches the rlcloud DLL status for a saved OpenList session rejected by the server.
    static constexpr int openListReauthInitStatus = -9;
    static constexpr const char* openListReauthMessage = "OpenList 登录已失效，请重新登录";
    static std::string openListReauthJson() {
        return "{\"ok\":false,\"code\":\"openlist_reauth_required\",\"error\":" + quote(openListReauthMessage) + "}";
    }

    static std::string grantErrorJson(std::string_view provider, const std::string& stage,
                                      const std::string& code, const std::string& message) {
        const auto* grant = cloud_openlist_grant::find(provider);
        return "{\"ok\":false,\"mode\":\"grant\",\"provider\":" + quote(grant ? grant->provider : "") +
               ",\"stage\":" + quote(stage) + ",\"code\":" + quote(code) + ",\"error\":" + quote(message) + "}";
    }

    static const char* grantInitCode(int result) {
        switch (result) {
        case openListReauthInitStatus: return "openlist_reauth_required";
        case -10: return "openlist_permission_denied";
        case -11: return "openlist_rate_limited";
        case -12: return "openlist_network_error";
        case -13: return "openlist_access_rejected";
        case -14: return "openlist_renew_unavailable";
        case -1: case -2: case -3: case -5: return "openlist_invalid_config";
        case -4: return "openlist_component_unavailable";
        default: return "openlist_upstream_error";
        }
    }

    static const char* grantListCode(std::string_view code) {
        if (code == "openlist_reauth_required") return "openlist_reauth_required";
        if (code == "openlist_access_rejected") return "openlist_access_rejected";
        if (code == "openlist_renew_unavailable") return "openlist_renew_unavailable";
        if (code == "openlist_permission_denied") return "openlist_permission_denied";
        if (code == "openlist_rate_limited") return "openlist_rate_limited";
        if (code == "openlist_network_error") return "openlist_network_error";
        return "openlist_upstream_error";
    }

    static const char* grantFailureMessage(std::string_view code, const char* fallback) {
        if (code == "openlist_reauth_required") return openListReauthMessage;
        if (code == "openlist_access_rejected") return "百度网盘未接受刷新后的访问令牌，请检查网盘授权范围";
        if (code == "openlist_renew_unavailable") return "OpenList 公共续期服务拒绝请求或暂不可用";
        return fallback;
    }

    static int grantHttpStatus(std::string_view code) {
        if (code == "openlist_reauth_required") return 401;
        if (code == "openlist_permission_denied") return 403;
        if (code == "openlist_rate_limited") return 429;
        if (code == "openlist_component_unavailable" || code == "openlist_renew_unavailable") return 503;
        if (code == "openlist_invalid_config") return 400;
        return 502;
    }

    static std::string quote(const std::string& value) { return "\"" + esc(value) + "\""; }

    static std::string accountJson(const cloud_registry::Account* account) {
        using namespace cloud_registry;
        Json result = object();
        const Json config = account ? account->config : object();
        const auto mount = cloud_settings::Mount::from(config);
        const auto& addition = config["addition"];
        const auto provider = account ? cloud_providers::find(account->provider) : nullptr;
        result.obj["id"] = str(account ? account->id : "");
        result.obj["label"] = str(account ? account->label : "");
        result.obj["provider"] = str(account ? account->provider : "");
        result.obj["driver"] = str(mount.driver);
        const auto rclone = account ? cloud_providers::rcloneDriver(account->provider) : "";
        result.obj["readOnlyViaRclone"] = boolean(*rclone && mount.driver == rclone);
        const bool synced = config.has("sync_id");
        if (synced) result.obj["connectionMode"] = str("sync");
        else if (mount.driver == "OpenListReadOnly") {
            result.obj["connectionMode"] = str("openlist-instance");
            result.obj["canRelogin"] = boolean(config["openlist_login_by_username"].b && !addition["username"].str.empty());
        }
        else if (mount.driver == "QuarkTV") result.obj["connectionMode"] = str("quark-tv");
        else if (mount.driver == "Quark") result.obj["connectionMode"] = str("quark-cookie");
        else if (addition["auth_source"].str == "openlist") result.obj["connectionMode"] = str("openlist-grant");
        result.obj["root"] = str(synced ? "" : mount.root.empty() ? addition["root_folder_id"].str : mount.root);
        const auto address = mount.driver == "WebDav" && !cloud_settings::webdavHost(mount.address).empty()
            ? mount.address : std::string();
        result.obj["address"] = str(address);
        result.obj["username"] = str(mount.driver == "WebDav" ? mount.username : "");
        result.obj["hasPassword"] = boolean(!mount.password.empty());
        auto& configured = result.obj["configuredFields"];
        configured.type = Json::Arr;
        if (provider) for (const auto& field : provider->fields)
            if (!addition[field.id].str.empty()) configured.arr.push_back(str(field.id));
        if (account && account->provider == "quark" && !addition["cookie"].str.empty())
            configured.arr.push_back(str("cookie"));
        return encode(result);
    }

    static std::string publicConfig(cloud_registry::Registry& registry) {
        const auto account = registry.get(registry.active);
        auto result = accountJson(account);
        result.pop_back();
        result += std::string(",\"ok\":true,\"configured\":") + (account ? "true" : "false") +
            ",\"managed\":" + (registry.managed ? "true" : "false") +
            ",\"activeId\":" + quote(registry.active) + ",\"accounts\":[";
        bool first = true;
        for (const auto& item : registry.accounts) {
            if (!first) result += ',';
            first = false;
            result += accountJson(&item);
        }
        return result + "]}";
    }

    static std::string runtimeConfig(const cloud_registry::Account& account, bool managed) {
        auto config = account.config;
        // The trusted runtime object is never loaded from a saved or external configuration.
        config.obj.erase("stock_runtime");
        if (managed) config.obj["data_dir"] = cloud_registry::str(wideToUtf8((std::filesystem::path(exeDir()) / L"data").wstring()));
        return cloud_registry::encode(config);
    }

    static bool usesOpenListStock(const cloud_registry::Account& account) {
        return account.provider == "aliyun" && account.config["driver"].str == "OpenListAliStock" &&
            account.config["addition"]["auth_source"].str == "openlist";
    }

    bool stockLeaseReady(const Lease& lease) const {
        const auto owns = openListStockOwner_.load();
        return !lease.stockPid || (owns && owns(lease.stockPid));
    }

    int openRuntime(std::string& config, bool stock, std::string& error, DWORD& stockPid) {
        using namespace cloud_registry;
        if (!stock) return init_(config.c_str());
        if (stockClosing_.load()) {
            error = "本机 OpenList 安全服务正在停止";
            return 0;
        }
        const auto factory = openListStockRuntime_.load();
        auto runtime = factory ? factory() : Json{};
        if (runtime["admin_password"].str.empty() || runtime["pid"].num < 1 || runtime["pid"].num > MAXDWORD) {
            error = "无法启动阿里云盘所需的本机 OpenList 安全服务";
            return 0;
        }
        stockPid = static_cast<DWORD>(runtime["pid"].num);
        auto object = net::json_parse(config);
        object.obj["stock_runtime"] = std::move(runtime);
        auto ephemeral = encode(object);
        auto& password = object.obj.at("stock_runtime").obj.at("admin_password").str;
        SecureZeroMemory(password.data(), password.size());
        const int result = init_(ephemeral.c_str());
        SecureZeroMemory(ephemeral.data(), ephemeral.size());
        return result;
    }

    static bool allowedMount(const cloud_registry::Account& account) {
        using namespace cloud_settings;
        if (!networkTestsDisabled()) return true;
        const auto mount = Mount::from(account.config);
        const std::filesystem::path localRoot(utf8ToWide(mount.root));
        return (mount.driver == "Local" && localRoot.root_name().native().size() <= 2) ||
            (mount.driver == "WebDav" && isLoopback(webdavHost(mount.address))) ||
            (mount.driver == "OpenListReadOnly" &&
                isLoopback(webdavHost(account.config["addition"]["url"].str)));
    }

    static std::string managedOpenListUrl(const cloud_registry::Account& account) {
        if (account.config["driver"].str != "OpenListReadOnly" || !account.config["openlist_managed"].b) return {};
        return account.config["addition"]["url"].str;
    }

    bool managedOpenListOwned(const std::string& url) const {
        const auto check = openListEndpointCheck_.load();
        return url.empty() || (check && check(url));
    }

    static bool isProviderAccount(const cloud_registry::Account& account) {
        return !account.config.has("sync_id") && !account.provider.empty() &&
            account.provider != "local" && account.provider != "webdav";
    }

    std::string activate(cloud_registry::Registry registry, const cloud_registry::Account& account, int& status,
                         SavePermit* permit = nullptr, bool preview = false, bool managedPreview = false) {
        using namespace cloud_registry;
        using namespace cloud_settings;
        status = 400;
        const bool grant = account.config["addition"]["auth_source"].str == "openlist" &&
                           cloud_openlist_grant::find(account.provider);
        const auto failure = [&](const char* stage, const char* code, const char* message) {
            return grant ? grantErrorJson(account.provider, stage, code, message) : errorJson(message);
        };
        if (!cloud_sync::matches(account)) return errorJson("官方同步盘已断开或换了账号");
        if (!allowedMount(account)) return errorJson("测试模式只允许本机网盘连接");
        const auto managedUrl = managedOpenListUrl(account);
        if (!managedOpenListOwned(managedUrl)) {
            status = 409;
            return errorJson("本机 OpenList 服务尚未启动");
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            std::string error;
            if (!loadLibraryLocked(error)) {
                status = 503;
                return failure("init", "openlist_component_unavailable", "网盘组件暂不可用");
            }
            if (isProviderAccount(account) && !snapshot_) {
                status = 503;
                return failure("init", "openlist_component_unavailable", "本机网盘组件版本过旧，请更新播放器");
            }
        }
        const auto stock = usesOpenListStock(account);
        auto config = runtimeConfig(account, true);
        std::string runtimeError;
        DWORD stockPid = 0;
        const int candidate = openRuntime(config, stock, runtimeError, stockPid);
        if (!runtimeError.empty()) {
            status = 503;
            return grant ? failure("init", "openlist_component_unavailable", "网盘组件暂不可用") : errorJson(runtimeError);
        }
        if (grant && candidate <= 0) {
            const auto code = grantInitCode(candidate);
            status = grantHttpStatus(code);
            return failure("init", code, grantFailureMessage(code,
                           "无法连接网盘，请检查官方授权、账号凭据、服务器地址和网络"));
        }
        if (candidate == openListReauthInitStatus) {
            status = 401;
            return openListReauthJson();
        }
        if (candidate <= 0) return errorJson("无法连接网盘，请检查官方授权、账号凭据、服务器地址和网络");
        struct PendingHandle {
            int id;
            CloseFn close;
            ~PendingHandle() { if (id > 0) close(id); }
        } pending{candidate, close_};
        const auto listing = rta::net::json_parse(callStringFor(candidate, list_, "/", "list"));
        if (grant && (!listing["ok"].b || listing["items"].type != Json::Arr)) {
            if (stock) saveStockInitializationSnapshot(candidate, account);
            const auto code = grantListCode(listing["code"].str);
            status = grantHttpStatus(code);
            return failure("list_root", code, grantFailureMessage(code,
                           "无法读取网盘目录，请检查授权、目录及访问权限"));
        }
        if (listing["code"].str == "openlist_reauth_required") {
            status = 401;
            return openListReauthJson();
        }
        if (!listing["ok"].b || listing["items"].type != rta::net::Json::Arr) {
            if (stock) saveStockInitializationSnapshot(candidate, account);
            return errorJson("无法读取网盘目录，请检查授权、目录及访问权限");
        }
        auto saved = registry.get(account.id);
        mergeSnapshot(candidate, *saved);
        if (account.config["driver"].str == "OpenListReadOnly") {
            auto& fields = saved->config.obj.at("addition").obj;
            if (fields.count("password") && saved->config["addition"]["token"].str.empty())
                return errorJson("OpenList 未返回可保存的登录凭据");
            fields.erase("password");
            fields.erase("otp_code");
        }
        if (preview) {
            const auto previewId = newId();
            if (previewId.empty()) return errorJson("暂时无法生成 OpenList 目录选择标识");
            auto root = saved->config["root"].str;
            while (root.size() > 1 && root.back() == '/') root.pop_back();
            std::vector<std::string> roots{root};
            Json directories;
            directories.type = Json::Arr;
            bool truncated = false;
            for (const auto& item : listing["items"].arr) {
                if (!item["is_dir"].b) continue;
                const auto& name = item["name"].str;
                if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\") != std::string::npos ||
                    !cleanField(name)) continue;
                if (directories.arr.size() >= 1024) { truncated = true; break; }
                auto path = root == "/" ? root + name : root + "/" + name;
                if (path.size() > 4096) continue;
                if (std::find(roots.begin(), roots.end(), path) != roots.end()) continue;
                auto row = object();
                row.obj = {{"name", str(name)}, {"path", str(path)}};
                directories.arr.push_back(std::move(row));
                roots.push_back(std::move(path));
            }
            if (openListPreviews_.size() >= 8) {
                const auto oldest = std::min_element(openListPreviews_.begin(), openListPreviews_.end(),
                    [](const auto& a, const auto& b) { return a.second.expires < b.second.expires; });
                openListPreviews_.erase(oldest);
            }
            openListPreviews_.emplace(previewId, OpenListPreview{std::move(*saved), std::move(roots),
                std::chrono::steady_clock::now() + std::chrono::minutes(5), managedPreview});
            auto response = object();
            response.obj = {{"ok", boolean(true)}, {"previewId", str(previewId)}, {"root", str(root)},
                            {"directories", std::move(directories)}, {"truncated", boolean(truncated)}};
            status = 200;
            return encode(response);
        }
        registry.managed = true;
        saveActiveSnapshot();
        {
            std::unique_lock<std::mutex> approval;
            if (permit) {
                approval = std::unique_lock<std::mutex>(permit->mutex);
                if (permit->cancelled) return errorJson("授权已取消");
            }
            std::lock_guard<std::mutex> lk(mu_);
            // Preserve snapshots written while a different target was being validated.
            std::string ignored;
            auto latest = readRegistry(ignored);
            for (auto& entry : registry.accounts) {
                auto newer = latest.get(entry.id);
                if (entry.id != account.id && newer) entry = *newer;
            }
            if (!writeRegistry(registry)) {
                status = 500;
                return failure("save", "openlist_save_failed", "暂时无法保存网盘连接，请检查播放器目录的写入权限");
            }
            if (permit) permit->committed = true;
            auto lease = std::make_shared<Lease>(candidate, close_, account.id, sourceId(account, true),
                                                 isProviderAccount(account), managedUrl, stockPid);
            pending.id = 0;
            leases_[account.id] = lease;
            activeLease_ = std::move(lease);
            handle_ = candidate;
            configExists_ = true;
            configPathUtf8_ = wideToUtf8(registryPath().wstring());
        }
        status = 200;
        return publicConfig(registry);
    }

    bool mergeSnapshot(int handle, cloud_registry::Account& account) {
        if (!snapshot_ || !isProviderAccount(account)) return false;
        char* raw = snapshot_(handle);
        if (!raw) return false;
        std::string json(raw);
        SecureZeroMemory(raw, json.size());
        free_(raw);
        const bool changed = cloud_registry::mergeSnapshot(account, json);
        SecureZeroMemory(json.data(), json.size());
        return changed;
    }

    void saveStockInitializationSnapshot(int handle, const cloud_registry::Account& before) {
        auto updated = before;
        if (!mergeSnapshot(handle, updated)) return;
        const auto& previous = before.config["addition"]["refresh_token"].str;
        const auto& next = updated.config["addition"]["refresh_token"].str;
        if (next.empty() || next == previous) return;
        std::lock_guard<std::mutex> lock(mu_);
        std::string ignored;
        auto registry = readRegistry(ignored);
        auto existing = registry.get(before.id);
        if (!registry.managed || !existing || !usesOpenListStock(*existing) ||
            existing->config["mount_id"].str != before.config["mount_id"].str ||
            existing->config["addition"]["refresh_token"].str != previous) return;
        existing->config.obj.at("addition").obj["refresh_token"] = cloud_registry::str(next);
        writeRegistry(registry);
    }

    void saveLeaseSnapshot(const std::shared_ptr<Lease>& lease) noexcept {
        try {
            if (!lease || !lease->sensitive || !snapshot_) return;
            std::lock_guard<std::mutex> serialize(lease->tokens);
            cloud_registry::Account updated;
            {
                std::lock_guard<std::mutex> lk(mu_);
                const auto current = leases_.find(lease->accountId);
                if (current == leases_.end() || current->second != lease) return;
                std::string ignored;
                auto registry = readRegistry(ignored);
                const auto account = registry.get(lease->accountId);
                if (!registry.managed || !account) return;
                updated = *account;
            }
            const auto before = updated.config["addition"];
            if (!mergeSnapshot(lease->handle, updated)) return;
            std::lock_guard<std::mutex> lk(mu_);
            const auto current = leases_.find(lease->accountId);
            if (current == leases_.end() || current->second != lease) return;
            std::string ignored;
            auto registry = readRegistry(ignored);
            auto account = registry.get(lease->accountId);
            if (!registry.managed || !account) return;
            if (lease->stockPid && (!usesOpenListStock(*account) ||
                account->config["mount_id"].str != updated.config["mount_id"].str ||
                account->config["addition"]["refresh_token"].str != before["refresh_token"].str)) return;
            for (const char* key : {"access_token", "refresh_token", "expires_at", "token", "cookie"}) {
                const auto& now = updated.config["addition"][key];
                if (now.str != before[key].str) account->config.obj.at("addition").obj[key] = now;
            }
            writeRegistry(registry);
        } catch (...) {
            // A failed background credential write must not interrupt established playback.
        }
    }

    void saveActiveSnapshot() noexcept {
        std::shared_ptr<Lease> lease;
        {
            std::lock_guard<std::mutex> lk(mu_);
            lease = activeLease_;
        }
        saveLeaseSnapshot(lease);
    }

    static std::string uriSourceId(const std::string& path) {
        if (!isSource(path)) return {};
        constexpr size_t prefix = 10;
        const auto slash = path.find('/', prefix);
        return slash == std::string::npos ? std::string() : path.substr(prefix, slash - prefix);
    }

    std::string sourceId(const cloud_registry::Account& account, bool managed) {
        if (!sourceId_) return {};
        const auto config = runtimeConfig(account, managed);
        char* reply = sourceId_(config.c_str());
        if (!reply) return {};
        const std::string json(reply);
        free_(reply);
        const auto id = rta::net::json_parse(json)["sourceId"].str;
        return id.size() == 32 && id.find_first_not_of("0123456789abcdef") == id.npos ? id : std::string();
    }

    std::shared_ptr<Lease> acquire(const std::string& accountId, const std::string& path, std::string& err) {
        const auto requestedSource = uriSourceId(path);
        std::string id;
        std::shared_ptr<std::mutex> mountLock;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (!loadLibraryLocked(err)) return {};
            auto registry = readRegistry(err, &configPathUtf8_);
            if (!err.empty()) return {};
            configExists_ = registry.get(registry.active) != nullptr;
            if (accountId.empty() && !requestedSource.empty() && sourceId_) {
                for (const auto& account : registry.accounts)
                    if (sourceId(account, registry.managed) == requestedSource) {
                        id = account.id;
                        break;
                    }
                // Go still checks the URI against the live handle for an older
                // developer mount whose identity is stable only until exit.
                if (id.empty() && activeLease_ && activeLease_->accountId == registry.active &&
                    activeLease_->sourceId.empty()) return activeLease_;
            } else id = accountId.empty() ? registry.active : accountId;
            if (id.empty()) {
                err = configExists_ ? "原网盘账户或挂载位置已不可用" : "请先设置网盘连接";
                return {};
            }
            if (!registry.get(id)) { err = "找不到该网盘账户"; return {}; }
            auto& guard = openLocks_[id];
            if (!guard) guard = std::make_shared<std::mutex>();
            mountLock = guard;
        }
        std::lock_guard<std::mutex> serialize(*mountLock);
        std::string identity, config, managedUrl;
        bool sensitive = false, stock = false;
        cloud_registry::Account stockAccount;
        {
            std::lock_guard<std::mutex> lk(mu_);
            auto registry = readRegistry(err);
            if (!err.empty()) return {};
            const auto account = registry.get(id);
            if (!account) { err = "找不到该网盘账户"; return {}; }
            if (stockClosing_.load() && usesOpenListStock(*account)) {
                err = "本机 OpenList 安全服务正在停止";
                return {};
            }
            if (!cloud_sync::matches(*account)) { err = "官方同步盘已断开或换了账号"; return {}; }
            if (!allowedMount(*account)) { err = "测试模式只允许本机网盘连接"; return {}; }
            managedUrl = managedOpenListUrl(*account);
            if (!managedOpenListOwned(managedUrl)) { err = "本机 OpenList 服务尚未启动"; return {}; }
            identity = sourceId(*account, registry.managed);
            const auto existing = leases_.find(id);
            if (!requestedSource.empty() && sourceId_ && identity != requestedSource) {
                if (identity.empty() && existing != leases_.end() && existing->second->sourceId.empty())
                    return existing->second;
                err = "曲目所属网盘与所选账户不同";
                return {};
            }
            if (existing != leases_.end() && existing->second->sourceId == identity) {
                if (stockLeaseReady(*existing->second)) return existing->second;
                if (activeLease_ == existing->second) {
                    activeLease_.reset();
                    handle_ = -1;
                }
                leases_.erase(existing);
            }
            sensitive = isProviderAccount(*account);
            stock = usesOpenListStock(*account);
            if (stock) stockAccount = *account;
            if (sensitive && !snapshot_) {
                err = "本机网盘组件版本过旧，请更新播放器";
                return {};
            }
            config = runtimeConfig(*account, registry.managed);
        }
        DWORD stockPid = 0;
        const int opened = openRuntime(config, stock, err, stockPid);
        if (!err.empty()) return {};
        if (opened == openListReauthInitStatus) { err = openListReauthMessage; return {}; }
        if (opened <= 0) { err = "无法初始化网盘连接，请检查官方授权、配置和网络"; return {}; }
        auto lease = std::make_shared<Lease>(opened, close_, id, identity, sensitive, managedUrl, stockPid);
        if (stock) {
            const auto listing = rta::net::json_parse(callStringFor(opened, list_, "/", "list"));
            if (!listing["ok"].b || listing["items"].type != rta::net::Json::Arr) {
                saveStockInitializationSnapshot(opened, stockAccount);
                err = "无法读取阿里云盘目录，请检查授权和读取权限";
                return {};
            }
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            auto registry = readRegistry(err);
            const auto account = registry.get(id);
            if (!err.empty() || !account || sourceId(*account, registry.managed) != identity) {
                err = "网盘配置已更改，请重试";
                return {};
            }
            const auto existing = leases_.find(id);
            if (existing != leases_.end() && existing->second->sourceId == identity) return existing->second;
            leases_[id] = lease;
            if (registry.active == id) {
                handle_ = opened;
                activeLease_ = lease;
            }
        }
        saveLeaseSnapshot(lease);
        return lease;
    }

    static std::string wideToUtf8(const std::wstring& w) {
        if (w.empty()) return {};
        int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
        std::string s(n, 0);
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
        return s;
    }

    static std::wstring exeDir() {
        wchar_t buf[MAX_PATH * 4];
        DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
        std::filesystem::path p(std::wstring(buf, n));
        return p.parent_path().wstring();
    }

    static std::wstring envW(const wchar_t* name) {
        wchar_t buf[32768];
        DWORD n = GetEnvironmentVariableW(name, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
        return n && n < sizeof(buf) / sizeof(buf[0]) ? std::wstring(buf, n) : std::wstring();
    }

    void checkRead(char* p, bool sensitive) {
        if (!p) return;
        std::string message = sensitive ? "无法读取网盘内容，请检查官方授权、目录和网络" : p;
        free_(p);
        throw std::runtime_error(message);
    }

    std::string cloudCall(ListFn CloudCore::*fn, const std::string& path, const std::string& accountId, const char* what) {
        std::string err;
        const auto lease = acquire(accountId, path, err);
        if (!lease) return err == openListReauthMessage ? openListReauthJson() : errorJson(err);
        if (lease->sensitive && std::string_view(what) == "link")
            return errorJson("网盘授权的下载链接仅供播放器内部使用");
        auto result = callStringFor(lease->handle, this->*fn, path, what);
        if (!lease->sensitive) return result;
        saveLeaseSnapshot(lease);
        const auto parsed = rta::net::json_parse(result);
        if (parsed["code"].str == "openlist_reauth_required") return openListReauthJson();
        if (!parsed["ok"].b) return errorJson("无法读取网盘内容，请检查官方授权、目录和网络");
        if (std::string_view(what) != "list") return result;
        auto safe = cloud_registry::object();
        safe.obj["ok"] = cloud_registry::boolean(true);
        safe.obj["path"] = parsed["path"];
        auto& items = safe.obj["items"];
        items.type = rta::net::Json::Arr;
        for (const auto& item : parsed["items"].arr) {
            auto publicItem = cloud_registry::object();
            for (const char* key : {"name", "rel", "size", "is_dir", "modified"}) publicItem.obj[key] = item[key];
            items.arr.push_back(std::move(publicItem));
        }
        return cloud_registry::encode(safe);
    }

    std::string callStringFor(int handle, ListFn fn, const std::string& path, const char* what) {
        if (!fn || handle <= 0) return errorJson(std::string("cloudcore 未初始化: ") + what);
        char* p = fn(handle, path.c_str());
        if (!p) return errorJson(std::string("cloudcore 返回空: ") + what);
        std::string s = p;
        if (free_) free_(p);
        return s;
    }

    std::string statusJsonLockedNoInit() {
        std::ostringstream j;
        j << "{\"ok\":true,\"dll\":\"" << esc(dllPathUtf8_) << "\""
          << ",\"config\":\"" << esc(configPathUtf8_) << "\""
          << ",\"configured\":" << (configExists_ ? "true" : "false")
          << ",\"handle\":" << handle_
          << ",\"version\":\"" << esc(version_) << "\""
          << ",\"drivers\":" << driversJson_ << "}";
        return j.str();
    }

    static std::filesystem::path registryPath() {
        return std::filesystem::path(exeDir()) / L"cloudcore.dat";
    }

    static bool writeRegistry(const cloud_registry::Registry& registry) {
        auto json = cloud_registry::serialize(registry);
        return cloud_settings::write(registryPath(), json);
    }

    static cloud_registry::Registry readRegistry(std::string& error, std::string* pathUtf8 = nullptr) {
        using namespace cloud_settings;
        cloud_registry::Registry registry;
        auto path = registryPath();
        std::string json;
        auto result = read(path, true, json);
        registry.managed = result != ReadResult::Missing;
        if (!registry.managed) {
            const auto configured = envW(L"RLPLAYER_CLOUDCORE_CONF");
            path = configured.empty() ? std::filesystem::path(exeDir()) / L"cloudcore.json" : std::filesystem::path(configured);
            result = read(path, false, json);
        }
        if (pathUtf8) *pathUtf8 = wideToUtf8(path.wstring());
        if (result == ReadResult::Missing) return registry;
        rta::net::Json parsed;
        if (result != ReadResult::Loaded || !rta::net::json_parse_strict(json, parsed) ||
            parsed.type != rta::net::Json::Obj || (!registry.managed && parsed.has("accounts")) ||
            !cloud_registry::decode(parsed, registry)) {
            error = "无法读取已保存的网盘连接，请检查播放器目录中的配置";
            return {};
        }
        return registry;
    }

    bool loadLibraryLocked(std::string& err) {
        if (!lib_) {
            std::wstring dir = exeDir();
            std::wstring dll = envW(L"RLPLAYER_CLOUDCORE_DLL");
            if (dll.empty()) dll = (std::filesystem::path(dir) / L"rlcloud.dll").wstring();
            dllPathUtf8_ = wideToUtf8(dll);
            lib_ = LoadLibraryW(dll.c_str());
            if (!lib_) { err = "无法加载 rlcloud.dll: " + dllPathUtf8_; return false; }
            init_ = (InitFn)GetProcAddress(lib_, "rlcloud_init");
            list_ = (ListFn)GetProcAddress(lib_, "rlcloud_list");
            scanPage_ = (decltype(scanPage_))GetProcAddress(lib_, "rlcloud_scan_page");
            scanTreePage_ = (decltype(scanTreePage_))GetProcAddress(lib_, "rlcloud_scan_tree_page");
            cancelScanPage_ = (decltype(cancelScanPage_))GetProcAddress(lib_, "rlcloud_cancel_scan_page");
            prewarmLinks_ = (decltype(prewarmLinks_))GetProcAddress(lib_, "rlcloud_prewarm_links");
            link_ = (LinkFn)GetProcAddress(lib_, "rlcloud_link");
            fetch_ = (FetchFn)GetProcAddress(lib_, "rlcloud_fetch");
            fetchMobile_ = (FetchFn)GetProcAddress(lib_, "rlcloud_fetch_mobile");
            prepare_ = (ListFn)GetProcAddress(lib_, "rlcloud_prepare");
            openRead_ = (decltype(openRead_))GetProcAddress(lib_, "rlcloud_open_read");
            readAt_ = (decltype(readAt_))GetProcAddress(lib_, "rlcloud_read_at");
            readMobileAt_ = (decltype(readMobileAt_))GetProcAddress(lib_, "rlcloud_read_mobile_at");
            closeRead_ = (decltype(closeRead_))GetProcAddress(lib_, "rlcloud_close_read");
            playbackBegin_ = (decltype(playbackBegin_))GetProcAddress(lib_, "rlcloud_playback_begin");
            playbackStatus_ = (decltype(playbackStatus_))GetProcAddress(lib_, "rlcloud_playback_status");
            playbackCancel_ = (decltype(playbackCancel_))GetProcAddress(lib_, "rlcloud_playback_cancel");
            playbackClose_ = (decltype(playbackClose_))GetProcAddress(lib_, "rlcloud_playback_close");
            free_ = (FreeFn)GetProcAddress(lib_, "rlcloud_free_string");
            close_ = (CloseFn)GetProcAddress(lib_, "rlcloud_close");
            versionFn_ = (VersionFn)GetProcAddress(lib_, "rlcloud_version");
            namesFn_ = (NamesFn)GetProcAddress(lib_, "rlcloud_driver_names");
            snapshot_ = (decltype(snapshot_))GetProcAddress(lib_, "rlcloud_config_snapshot");
            openListAvailable_ = (decltype(openListAvailable_))GetProcAddress(lib_, "rlcloud_openlist_available");
            openListGrantSupported_ = (decltype(openListGrantSupported_))GetProcAddress(lib_, "rlcloud_openlist_grant_supported");
            oauthStart_ = (decltype(oauthStart_))GetProcAddress(lib_, "rlcloud_oauth_start");
            oauthPoll_ = (decltype(oauthPoll_))GetProcAddress(lib_, "rlcloud_oauth_poll");
            oauthCancel_ = (decltype(oauthCancel_))GetProcAddress(lib_, "rlcloud_oauth_cancel");
            sourceId_ = (decltype(sourceId_))GetProcAddress(lib_, "rlcloud_source_id");
            if (!free_) { err = "rlcloud.dll 导出不完整"; return false; }
            if (versionFn_) { char* p = versionFn_(); if (p) { version_ = p; free_(p); } }
            if (namesFn_) { char* p = namesFn_(); if (p) { std::string s = p; free_(p);
                const auto at = s.find("\"drivers\":");
                if (at != std::string::npos) {
                    const auto b = s.find('[', at); const auto e = s.find(']', b);
                    if (b != std::string::npos && e != std::string::npos) driversJson_ = s.substr(b, e - b + 1);
                } } }
        }
        if (!init_ || !list_ || !link_ || !fetch_ || !free_ || !close_ ||
            !prepare_ || !openRead_ || !readAt_ || !closeRead_) {
            err = "请使用与当前开发版配套的 rlcloud.dll"; return false;
        }
        return true;
    }


};

} // namespace rta::platform
