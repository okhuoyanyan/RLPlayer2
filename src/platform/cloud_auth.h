// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include "net/http_client.h"
#include "net/json.h"
#include "net/update_check.h"
#include "version.h"

namespace rta::platform::cloud_auth {

using Fields = std::map<std::string, std::string>;
using Clock = std::chrono::steady_clock;

inline std::string b64url(const unsigned char* bytes, size_t size) {
    constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string text;
    unsigned bits = 0, value = 0;
    for (size_t i = 0; i < size; ++i) {
        value = (value << 8) | bytes[i];
        bits += 8;
        while (bits >= 6) {
            bits -= 6;
            text += alphabet[(value >> bits) & 63];
        }
    }
    if (bits) text += alphabet[(value << (6 - bits)) & 63];
    return text;
}

inline std::string randomId() {
    unsigned char bytes[32]{};
    if (BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return {};
    return b64url(bytes, sizeof(bytes));
}

inline std::string query(const Fields& fields) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (const auto& [key, value] : fields) {
        if (!out.empty()) out += '&';
        out += key;
        out += '=';
        for (unsigned char c : value) {
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                c == '_' || c == '-' || c == '.' || c == '~') {
                out += static_cast<char>(c);
            } else {
                out += '%';
                out += hex[c >> 4];
                out += hex[c & 15];
            }
        }
    }
    return out;
}

inline std::string pick(const Fields& fields, const std::string& key) {
    auto it = fields.find(key);
    if (it != fields.end()) return it->second;
    it = fields.find("field." + key);
    return it == fields.end() ? std::string{} : it->second;
}

inline bool safeField(const std::string& text, size_t limit) {
    return text.size() <= limit && std::all_of(text.begin(), text.end(), [](unsigned char c) {
        return c >= 33 && c <= 126;
    });
}

inline bool tenantName(const std::string& text) {
    return !text.empty() && text != "." && text != ".." && text.size() <= 253 &&
           text.front() != '.' && text.back() != '.' && std::all_of(text.begin(), text.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '-' || c == '.';
    });
}

inline bool loopbackOrigin(const std::string& value) {
    constexpr std::string_view prefix = "http://127.0.0.1:";
    if (value.compare(0, prefix.size(), prefix) != 0) return false;
    auto port = std::string_view(value).substr(prefix.size());
    if (port.empty() || port.size() > 5 || port.front() == '0') return false;
    unsigned result = 0;
    for (char c : port) {
        if (c < '0' || c > '9') return false;
        result = result * 10 + (c - '0');
    }
    return result <= 65535;
}

inline std::string quote(const std::string& text);

inline net::Json request(const std::string& url, const Fields& fields, bool post, bool jsonBody = false,
                         const std::vector<std::string>& extraHeaders = {}) {
    HttpRequest req;
    req.method = post ? "POST" : "GET";
    req.url = post ? url : url + '?' + query(fields);
    req.headers = extraHeaders;
    req.body = post ? query(fields) : "";
    req.contentType = "application/x-www-form-urlencoded";
    if (jsonBody) {
        req.contentType = "application/json";
        req.body = "{";
        for (const auto& [key, value] : fields) {
            if (req.body.size() > 1) req.body += ',';
            req.body += quote(key) + ':' + quote(value);
        }
        req.body += '}';
    }
    req.allowRedirects = false;
    req.proxy = net::http_proxy();
    req.timeoutMs = 7000;
    req.deadline = Clock::now() + std::chrono::seconds(7);
    std::string body;
    req.discardBody = true;
    req.onChunk = [&body](const char* data, size_t size) {
        if (body.size() <= 64 * 1024 && size <= 64 * 1024 + 1 - body.size())
            body.append(data, size);
        else
            body.resize(64 * 1024 + 1);
    };
    const auto& mock = net::http_detail::transport_for_test();
    auto reply = mock ? mock(req) : http_request(req);
    if (body.empty() && !reply.body.empty() && reply.body.size() <= 64 * 1024)
        body.assign(reply.body.begin(), reply.body.end()); // mocked transport
    net::Json json;
    if (body.size() > 64 * 1024 || !net::json_parse_strict(body, json) || json.type != net::Json::Obj) return {};
    if (reply.status < 200 || reply.status >= 300 || !reply.ok) {
        net::Json rejected;
        rejected.type = net::Json::Obj;
        if (reply.status == 400 || reply.status == 401 || reply.status == 403 || reply.status == 429) {
            rejected.obj.emplace("error", json["error"]);
            if (json.has("errno")) rejected.obj.emplace("errno", json["errno"]);
            if (json.has("error_info")) rejected.obj.emplace("error_info", json["error_info"]);
        }
        return rejected;
    }
    return json;
}

inline std::string quote(const std::string& text) {
    std::string out = "\"";
    constexpr char hex[] = "0123456789ABCDEF";
    for (unsigned char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c < 32) {
            out += "\\u00";
            out += hex[c >> 4];
            out += hex[c & 15];
        } else {
            out += static_cast<char>(c);
        }
    }
    return out + '"';
}

inline std::string failure(const std::string& reason) {
    return "{\"ok\":false,\"status\":\"error\",\"error\":" + quote(reason) + "}";
}

struct Session {
    std::string provider, id, state, redirect, verifier, userCode, deviceCode, qrContent, qrImage, url, tokenUrl, error;
    std::string providerNonce;
    Fields application, tokens, qrQuery;
    Clock::time_point until, next;
    unsigned interval = 5;
    bool exchanging = false;
};

inline std::mutex sessionMutex;
inline std::map<std::string, Session> sessions;

inline std::string view(const Session& s, bool opening = false) {
    if (!s.error.empty()) return failure(s.error);
    const bool ready = !s.tokens.empty();
    return "{\"ok\":true,\"authId\":" + quote(s.id) + ",\"status\":" + quote(ready ? "ready" : "pending") +
           (ready ? std::string{} : ",\"verificationUrl\":" +
            quote(s.provider == "139" && !opening ? std::string{} : s.url) + ",\"userCode\":" + quote(s.userCode) +
            ",\"qrContent\":" + quote(s.qrContent) + ",\"qrImage\":" + quote(s.qrImage) +
            ",\"interval\":" + std::to_string(s.interval)) + "}";
}

inline bool exactVerification(const std::string& url, const std::string& origin) {
    return url.size() > origin.size() && url.rfind(origin, 0) == 0 && url[origin.size()] == '/' &&
           url.find('\\') == std::string::npos && safeField(url, 2048);
}

inline unsigned boundedSeconds(const net::Json& json, const char* key, unsigned fallback, unsigned cap) {
    const auto value = json[key].n();
    return value >= 1.0 && value <= static_cast<double>(cap) ? static_cast<unsigned>(value) : fallback;
}

inline bool setupDevice(Session& s) {
    Fields parameters{{"client_id", s.application.at("client_id")}};
    net::Json result;
    if (s.provider == "baidu") {
        s.tokenUrl = "https://openapi.baidu.com/oauth/2.0/token";
        parameters.insert({{"response_type", "device_code"}, {"openapi", "xpansdk"}, {"scope", "basic,netdisk"}});
        result = request("https://openapi.baidu.com/oauth/2.0/device/code", parameters, false);
    } else {
        const auto base = "https://login.microsoftonline.com/" + s.application.at("tenant") + "/oauth2/v2.0/";
        s.tokenUrl = base + "token";
        parameters["scope"] = "https://graph.microsoft.com/Files.Read offline_access";
        result = request(base + "devicecode", parameters, true);
    }
    s.deviceCode = result["device_code"].s();
    s.userCode = result["user_code"].s();
    if (s.provider == "baidu") {
        if (!exactVerification(result["verification_url"].s(), "https://openapi.baidu.com")) return false;
        s.url = "https://openapi.baidu.com/device";
    } else {
        const auto verify = result["verification_uri"].s();
        if (!(exactVerification(verify, "https://www.microsoft.com") ||
              exactVerification(verify, "https://microsoft.com") ||
              exactVerification(verify, "https://login.microsoftonline.com"))) return false;
        s.url = verify;
    }
    if (s.deviceCode.empty() || !safeField(s.deviceCode, 4096) ||
        s.userCode.empty() || !safeField(s.userCode, 96)) return false;
    s.interval = boundedSeconds(result, "interval", 5, 120);
    const auto now = Clock::now();
    s.until = now + std::chrono::seconds(boundedSeconds(result, "expires_in", 600, 1800));
    s.next = now + std::chrono::seconds(s.interval);
    return true;
}

inline std::string pkceChallenge(const std::string& verifier) {
    unsigned char digest[32]{};
    const auto hash = rta::update::sha256_hex(verifier);
    const auto nibble = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    for (size_t i = 0; i < sizeof(digest); ++i)
        digest[i] = static_cast<unsigned char>((nibble(hash[i * 2]) << 4) | nibble(hash[i * 2 + 1]));
    return b64url(digest, sizeof(digest));
}

inline bool setup115(Session& s) {
    s.verifier = randomId();
    if (s.verifier.empty()) return false;
    const auto response = request("https://passportapi.115.com/open/authDeviceCode", {
        {"client_id", s.application.at("client_id")}, {"code_challenge", pkceChallenge(s.verifier)},
        {"code_challenge_method", "sha256"}
    }, true);
    const auto& data = response["data"];
    if (response["state"].n() != 1 && !response["state"].b) return false;
    s.deviceCode = data["uid"].s();
    s.qrContent = data["qrcode"].s();
    auto time = data["time"].s();
    auto sign = data["sign"].s();
    if (s.deviceCode.empty() || !safeField(s.deviceCode, 4096) ||
        s.qrContent.empty() || !safeField(s.qrContent, 2048) ||
        time.empty() || !safeField(time, 32) || sign.empty() || !safeField(sign, 4096)) return false;
    s.qrQuery = {{"uid", s.deviceCode}, {"time", std::move(time)}, {"sign", std::move(sign)}};
    s.interval = 2;
    s.next = Clock::now();
    s.tokenUrl = "https://passportapi.115.com/open/deviceCodeToToken";
    return true;
}

inline bool setupBrowser(Session& s, const std::string& localOrigin, const Fields& fields) {
    if (!loopbackOrigin(localOrigin)) return false;
    s.state = randomId();
    if (s.state.empty()) return false;
    s.redirect = localOrigin + "/api/cloudcore/auth/callback";
    if (s.provider == "aliyun") {
        s.tokenUrl = "https://openapi.alipan.com/oauth/access_token";
        Fields params{{"client_id", s.application.at("client_id")}, {"redirect_uri", s.redirect},
                      {"response_type", "code"}, {"state", s.state}};
        const auto scope = pick(fields, "scope");
        if (scope.size() > 512 || std::any_of(scope.begin(), scope.end(), [](unsigned char c) {
            return c < 32 || c > 126;
        })) return false;
        if (!scope.empty()) params["scope"] = scope;
        s.url = "https://openapi.alipan.com/oauth/authorize?" + query(params);
        return true;
    }
    s.verifier = randomId();
    if (s.verifier.empty()) return false;
    s.tokenUrl = "https://oauth2.googleapis.com/token";
    s.url = "https://accounts.google.com/o/oauth2/v2/auth?" + query({
        {"client_id", s.application.at("client_id")}, {"redirect_uri", s.redirect}, {"response_type", "code"},
        {"scope", "https://www.googleapis.com/auth/drive.readonly"}, {"access_type", "offline"},
        {"prompt", "consent"}, {"state", s.state}, {"code_challenge", pkceChallenge(s.verifier)},
        {"code_challenge_method", "S256"}
    });
    return true;
}

// China Mobile Open Platform document 51 defines the device authorization UUID.
// It correlates the vendor's response only. The local callback uses independent CNG state.
inline std::string mobileUuid(const std::string& appId) {
    USHORT suffix{};
    do {
        if (BCryptGenRandom(nullptr, reinterpret_cast<unsigned char*>(&suffix), sizeof(suffix),
                           BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return {};
    } while (suffix >= 65000);
    FILETIME utc{};
    GetSystemTimeAsFileTime(&utc);
    ULARGE_INTEGER chinaTime{};
    chinaTime.LowPart = utc.dwLowDateTime;
    chinaTime.HighPart = utc.dwHighDateTime;
    chinaTime.QuadPart += 8ULL * 60 * 60 * 10000000;
    FILETIME shifted{chinaTime.LowPart, chinaTime.HighPart};
    SYSTEMTIME now{};
    if (!FileTimeToSystemTime(&shifted, &now)) return {};
    char digits[32]{};
    std::snprintf(digits, sizeof(digits), "%04u%02u%02u%02u%02u%02u%03u%03u",
                  unsigned(now.wYear), unsigned(now.wMonth), unsigned(now.wDay), unsigned(now.wHour),
                  unsigned(now.wMinute), unsigned(now.wSecond), unsigned(now.wMilliseconds), unsigned(suffix % 1000));
    const auto input = appId + '_' + digits;
    auto encoded = b64url(reinterpret_cast<const unsigned char*>(input.data()), input.size());
    std::replace(encoded.begin(), encoded.end(), '-', '+');
    std::replace(encoded.begin(), encoded.end(), '_', '/');
    while (encoded.size() % 4) encoded += '=';
    return encoded;
}

inline std::string setupMobile(Session& s, const Fields& fields, const std::string& localOrigin) {
    if (!loopbackOrigin(localOrigin)) return "移动云盘授权需要播放器本机回调";
    s.redirect = localOrigin + "/api/cloudcore/auth/callback";
    if (pick(fields, "approved_redirect") != s.redirect)
        return "仅在开放平台已批准本机回调及兑换令牌时可使用内置授权。请填写与本机地址一致的获批回调";

    auto appId = pick(fields, "app_id");
    auto appKey = pick(fields, "app_key");
    auto appSecret = pick(fields, "app_secret");
    auto channel = pick(fields, "channel_id");
    auto title = pick(fields, "app_title");
    auto device = pick(fields, "device_id");
    if (device.empty()) device = randomId();
    if (appId.empty() || !safeField(appId, 128) || appKey.empty() || !safeField(appKey, 512) ||
        appSecret.empty() || !safeField(appSecret, 1024) || channel.empty() || !safeField(channel, 64) ||
        device.empty() || !safeField(device, 256) || title.empty() || title.size() > 160 ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, title.data(), static_cast<int>(title.size()), nullptr, 0) ||
        std::any_of(title.begin(), title.end(), [](unsigned char c) { return c < 32 || c == 127; }))
        return "请填写有效的移动云盘应用 ID、AppKey、应用密钥、渠道 ID 和获批应用名称";
    s.state = randomId();
    s.providerNonce = mobileUuid(appId);
    if (s.state.empty() || s.providerNonce.empty()) return "无法创建安全授权会话";
    s.application = {{"app_id", appId}, {"app_key", appKey}, {"app_secret", appSecret},
                     {"channel_id", channel}, {"device_id", device}};
    const Fields params{{"appId", appId}, {"appKey", appKey}, {"appTitle", title}, {"channelId", channel},
                        {"deviceId", device}, {"pageType", "0"}, {"uuid", s.providerNonce},
                        {"version", RLPLAYER_VERSION}};
    s.url = "https://miniapp.yun.139.com/middle/index.html#/middlePage?" + query(params) + '&' +
            query({{"redirectUrl", s.redirect + "?state=" + s.state}});
    s.tokenUrl = "https://miniapp.yun.139.com/open-mpplatform/oauth2/accessToken1";
    s.until = Clock::now() + std::chrono::minutes(5);
    return {};
}

inline bool safeB64Image(const std::string& raw) {
    return raw.size() >= 16 && raw.size() <= 32768 && std::all_of(raw.begin(), raw.end(), [](unsigned char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
               c == '+' || c == '/' || c == '=';
    });
}

inline Fields quarkTvCommonFields(const std::string& deviceId, const std::string& reqId) {
    return {
        {"req_id", reqId}, {"app_ver", "1.8.2.2"}, {"device_id", deviceId},
        {"device_brand", "Xiaomi"}, {"platform", "tv"}, {"device_name", "M2004J7AC"},
        {"device_model", "M2004J7AC"}, {"build_device", "M2004J7AC"},
        {"build_product", "M2004J7AC"}, {"device_gpu", "Adreno (TM) 550"},
        {"activity_rect", "{}"}, {"channel", "GENERAL"}
    };
}

inline void quarkTvSign(const std::string& method, const std::string& pathname, const std::string& deviceId,
                        std::string& outReqId, std::vector<std::string>& outHeaders) {
    constexpr const char* kClientId = "d3194e61504e493eb6222857bccfed94";
    constexpr const char* kSignKey = "kw2dvtd7p4t3pjl2d9ed9yc8yej8kw2d";
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const std::string tm = std::to_string(ms);
    outReqId = rta::update::sha256_hex(deviceId + tm).substr(0, 32);
    const std::string token = rta::update::sha256_hex(method + "&" + pathname + "&" + tm + "&" + kSignKey);
    outHeaders = {
        "Accept: application/json, text/plain, */*",
        "User-Agent: Mozilla/5.0 (Linux; U; Android 13; zh-cn; M2004J7AC Build/UKQ1.231108.001) AppleWebKit/533.1 (KHTML, like Gecko) Mobile Safari/533.1",
        "x-pan-tm: " + tm,
        "x-pan-token: " + token,
        std::string("x-pan-client-id: ") + kClientId
    };
}

inline bool setupQuarkTV(Session& s) {
    const std::string seed = randomId();
    if (seed.empty()) return false;
    s.providerNonce = rta::update::sha256_hex(seed).substr(0, 32);
    std::string reqId;
    std::vector<std::string> headers;
    quarkTvSign("GET", "/oauth/authorize", s.providerNonce, reqId, headers);
    auto params = quarkTvCommonFields(s.providerNonce, reqId);
    params.insert({
        {"access_token", ""}, {"auth_type", "code"},
        {"client_id", "d3194e61504e493eb6222857bccfed94"}, {"scope", "netdisk"},
        {"qrcode", "1"}, {"qr_width", "240"}, {"qr_height", "240"}
    });
    const auto response = request("https://open-api-drive.quark.cn/oauth/authorize", params, false, false, headers);
    const auto qrData = response["qr_data"].s();
    const auto queryToken = response["query_token"].s();
    if (response.type != net::Json::Obj || response["errno"].n() != 0 ||
        !safeB64Image(qrData) || queryToken.empty() || !safeField(queryToken, 512))
        return false;
    s.deviceCode = queryToken;
    s.qrImage = qrData;
    s.tokenUrl = "https://api.extscreen.com/quarkdrive/token";
    s.interval = 2;
    s.next = Clock::now() + std::chrono::seconds(s.interval);
    s.until = Clock::now() + std::chrono::minutes(5);
    return true;
}

inline std::string start(const std::string& provider, const Fields& fields, const std::string& localOrigin) {
    if (provider != "baidu" && provider != "onedrive" && provider != "google" &&
        provider != "115" && provider != "aliyun" && provider != "139" &&
        !(provider == "quark" && pick(fields, "quark_tv") == "1"))
        return failure("此服务未接入开放平台授权");
    Session s;
    s.provider = provider;
    s.id = randomId();
    s.until = Clock::now() + std::chrono::minutes(10);
    if (s.id.empty()) return failure("无法创建安全授权会话");
    if (provider == "quark") {
        if (!setupQuarkTV(s))
            return failure("无法获取夸克扫码登录二维码，请检查网络连接后重试");
    } else if (provider == "139") {
        auto reason = setupMobile(s, fields, localOrigin);
        if (!reason.empty()) return failure(reason);
    } else {
        s.application["client_id"] = pick(fields, "client_id");
        if (s.application["client_id"].empty() || !safeField(s.application["client_id"], 512))
            return failure("请填写有效的开放平台应用 ID");
        if (provider == "onedrive") {
            const auto region = pick(fields, "region");
            if (!region.empty() && region != "global")
                return failure("内置官方授权支持微软全球区，其他地区请使用该地区的官方应用凭据");
            auto tenant = pick(fields, "tenant");
            if (tenant.empty()) tenant = "common";
            if (!tenantName(tenant)) return failure("Microsoft Entra 租户无效");
            s.application["tenant"] = std::move(tenant);
            s.application["region"] = "global";
        } else if (provider != "115") {
            auto secret = pick(fields, "client_secret");
            if (secret.empty() || !safeField(secret, 1024)) return failure("请填写该开放平台应用的密钥");
            s.application["client_secret"] = std::move(secret);
        }
        const bool browser = provider == "google" || provider == "aliyun";
        if (!(browser ? setupBrowser(s, localOrigin, fields) : provider == "115" ? setup115(s) : setupDevice(s)))
            return failure("无法取得官方授权入口，请检查应用凭据、权限和网络");
    }
    std::lock_guard<std::mutex> lock(sessionMutex);
    for (auto it = sessions.begin(); it != sessions.end();) {
        if (it->second.until <= Clock::now()) it = sessions.erase(it);
        else ++it;
    }
    if (sessions.size() >= 16) return failure("授权会话已满，请等待现有会话结束");
    auto result = view(s, true);
    if (provider == "139") s.url.clear();
    auto id = s.id;
    sessions.emplace(std::move(id), std::move(s));
    return result;
}

inline std::string storeExchange(const Session& requestSession, const net::Json& result, bool device) {
    std::lock_guard<std::mutex> lock(sessionMutex);
    const auto it = sessions.find(requestSession.id);
    if (it == sessions.end() || it->second.until <= Clock::now()) return failure("授权已过期，请重新开始");
    auto& session = it->second;
    session.exchanging = false;
    const auto access = result["access_token"].s();
    const auto refresh = result["refresh_token"].s();
    const auto reason = result["error"].s();
    const bool mobile = session.provider == "139";
    const bool quarkTv = session.provider == "quark";
    const bool accessOk = result["access_token"].type == net::Json::Str && !access.empty() && safeField(access, 8192);
    const bool refreshOk = result["refresh_token"].type == net::Json::Str && !refresh.empty() && safeField(refresh, 8192);
    if (quarkTv ? refreshOk : (accessOk && (mobile || refreshOk))) {
        session.tokens = session.application;
        if (accessOk) session.tokens["access_token"] = access;
        if (refreshOk) session.tokens["refresh_token"] = refresh;
        if (quarkTv) {
            session.tokens["device_id"] = session.providerNonce;
            if (!session.deviceCode.empty()) session.tokens["query_token"] = session.deviceCode;
            session.tokens["quark_mode"] = "tv";
        }
        const auto now = std::chrono::system_clock::now().time_since_epoch();
        const auto expires = boundedSeconds(result, "expires_in", 0, 365U * 24 * 60 * 60);
        if (expires) {
            const auto expiry = now + std::chrono::seconds(expires);
            session.tokens["expires_at"] = std::to_string(mobile ?
                std::chrono::duration_cast<std::chrono::milliseconds>(expiry).count() :
                std::chrono::duration_cast<std::chrono::seconds>(expiry).count());
        }
        session.providerNonce.clear();
        session.deviceCode.clear();
        session.qrContent.clear();
        session.qrImage.clear();
        session.qrQuery.clear();
        session.url.clear();
        session.verifier.clear();
        session.until = Clock::now() + std::chrono::minutes(5);
    } else if (device && (reason == "authorization_pending" || reason == "slow_down" || result.type == net::Json::Null)) {
        if (reason == "slow_down" || result.type == net::Json::Null)
            session.interval = (std::min)(session.interval + 5, 120U);
        session.next = Clock::now() + std::chrono::seconds(session.interval);
    } else {
        session.error = (reason == "access_denied" || reason == "authorization_declined") ?
            "授权未获同意" : "官方授权服务未返回可用凭据，请检查应用权限后重试";
        session.application.clear();
        session.deviceCode.clear();
        session.providerNonce.clear();
        session.qrContent.clear();
        session.qrImage.clear();
        session.qrQuery.clear();
        session.verifier.clear();
    }
    return view(session);
}

inline std::string poll(const std::string& authId) {
    Session s;
    {
        std::lock_guard<std::mutex> lock(sessionMutex);
        const auto it = sessions.find(authId);
        if (it == sessions.end()) return failure("找不到授权会话，请重新开始");
        auto& session = it->second;
        if (session.until <= Clock::now()) {
            sessions.erase(it);
            return failure("授权已过期，请重新开始");
        }
        if (session.deviceCode.empty() || session.exchanging || session.next > Clock::now() || !session.error.empty())
            return view(session);
        session.exchanging = true;
        s = session;
    }
    if (s.provider == "quark") {
        std::string reqId;
        std::vector<std::string> headers;
        quarkTvSign("GET", "/oauth/code", s.providerNonce, reqId, headers);
        auto params = quarkTvCommonFields(s.providerNonce, reqId);
        params.insert({
            {"access_token", ""},
            {"client_id", "d3194e61504e493eb6222857bccfed94"},
            {"scope", "netdisk"},
            {"query_token", s.deviceCode}
        });
        const auto codeReply = request("https://open-api-drive.quark.cn/oauth/code", params, false, false, headers);
        if (codeReply.type == net::Json::Null || codeReply["errno"].n() == 11003) {
            net::Json pending;
            net::json_parse_strict("{\"error\":\"authorization_pending\"}", pending);
            return storeExchange(s, pending, true);
        }
        const auto code = codeReply["code"].s();
        if (codeReply["errno"].n() != 0 || code.empty() || !safeField(code, 4096))
            return storeExchange(s, {}, false);
        std::string tokReqId;
        std::vector<std::string> tokHeaders;
        quarkTvSign("POST", "/token", s.providerNonce, tokReqId, tokHeaders);
        auto body = quarkTvCommonFields(s.providerNonce, tokReqId);
        body["code"] = code;
        const auto tokenReply = request(s.tokenUrl, body, true, true);
        if (tokenReply["code"].n() != 200 || tokenReply["data"].type != net::Json::Obj)
            return storeExchange(s, {}, false);
        return storeExchange(s, tokenReply["data"], false);
    }
    if (s.provider == "115") {
        const auto status = request("https://qrcodeapi.115.com/get/status/", s.qrQuery, false);
        if (status.type == net::Json::Null) return storeExchange(s, status, true);
        if (status["state"].n() != 1 && !status["state"].b) return storeExchange(s, {}, false);
        if (status["data"]["status"].n() != 2) {
            net::Json pending;
            net::json_parse_strict("{\"error\":\"authorization_pending\"}", pending);
            return storeExchange(s, pending, true);
        }
        const auto result = request(s.tokenUrl, {{"uid", s.deviceCode}, {"code_verifier", s.verifier}}, true);
        return storeExchange(s, result["data"], false);
    }
    Fields fields = s.application;
    fields.erase("tenant");
    fields.erase("region");
    if (s.provider == "baidu") {
        fields.insert({{"grant_type", "device_token"}, {"openapi", "xpansdk"}, {"code", s.deviceCode}});
    } else {
        fields.insert({{"grant_type", "urn:ietf:params:oauth:grant-type:device_code"}, {"device_code", s.deviceCode}});
    }
    const auto result = request(s.tokenUrl, fields, true);
    return storeExchange(s, result, true);
}

inline std::string callback(const std::string& state, const std::string& code, const std::string& error) {
    if (state.empty() || !safeField(state, 128)) return failure("无效授权响应");
    Session s;
    {
        std::lock_guard<std::mutex> lock(sessionMutex);
        const auto it = std::find_if(sessions.begin(), sessions.end(), [&state](const auto& item) {
            return item.second.state == state;
        });
        if (it == sessions.end() || it->second.until <= Clock::now()) return failure("无效授权响应");
        auto& session = it->second;
        session.state.clear();
        if (!error.empty() || !safeField(code, 4096) || (session.provider != "139" && code.empty())) {
            session.error = "授权未完成，请重新开始";
            session.application.clear();
            session.verifier.clear();
            session.providerNonce.clear();
            return failure(session.error);
        }
        session.exchanging = true;
        s = session;
    }
    if (s.provider == "139") {
        const auto reply = request(s.tokenUrl, {{"uuid", s.providerNonce}}, true, true);
        const auto& payload = reply["data"];
        const double hours = payload["expiresIn"].n();
        net::Json normalized;
        // Document 51 shows a UUID echo in the sample but omits it from the required fields.
        const bool echoMatches = !payload.has("uuid") ||
            (payload["uuid"].type == net::Json::Str && payload["uuid"].str == s.providerNonce);
        if (reply["code"].type == net::Json::Num && reply["code"].n() == 0 &&
            echoMatches &&
            payload["accesstoken"].type == net::Json::Str && hours >= 1 && hours <= 24 * 365) {
            normalized.type = net::Json::Obj;
            normalized.obj["access_token"] = payload["accesstoken"];
            auto& expiry = normalized.obj["expires_in"];
            expiry.type = net::Json::Num;
            expiry.num = hours * 3600;
        }
        return storeExchange(s, normalized, false);
    }
    Fields fields = s.application;
    fields.insert({{"grant_type", "authorization_code"}, {"code", code}, {"redirect_uri", s.redirect}});
    if (!s.verifier.empty()) fields["code_verifier"] = s.verifier;
    const auto result = request(s.tokenUrl, fields, true, s.provider == "aliyun");
    return storeExchange(s, result, false);
}

inline void cancel(const std::string& authId) {
    std::lock_guard<std::mutex> lock(sessionMutex);
    sessions.erase(authId);
}

inline Fields consume(const std::string& authId, const std::string& provider) {
    std::lock_guard<std::mutex> lock(sessionMutex);
    const auto it = sessions.find(authId);
    if (it == sessions.end() || it->second.until <= Clock::now() ||
        it->second.provider != provider || it->second.tokens.empty()) return {};
    auto tokens = std::move(it->second.tokens);
    sessions.erase(it);
    return tokens;
}

} // namespace rta::platform::cloud_auth

