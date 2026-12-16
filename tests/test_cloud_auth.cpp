// SPDX-License-Identifier: GPL-3.0-or-later
#define RLPLAYER_CLOUD_SYNC_TEST 1
#include "platform/cloud_auth.h"
#include "platform/cloud_connect.h"
#include "platform/openlist_stock.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace auth = rta::platform::cloud_auth;
using rta::net::Json;
using rta::platform::HttpRequest;
using rta::platform::HttpResult;

#define CHECK(p) do { if (!(p)) { std::fprintf(stderr, "cloud auth line %d: %s\n", __LINE__, #p); return 1; } } while (false)

static Json parsed(const std::string& text) {
    Json result;
    if (!rta::net::json_parse_strict(text, result)) std::abort();
    return result;
}

static HttpResult fixture(const std::string& message) {
    HttpResult result;
    result.ok = true;
    result.status = 200;
    result.body.assign(message.begin(), message.end());
    return result;
}

static void permitPoll(const std::string& id) {
    std::lock_guard<std::mutex> lock(auth::sessionMutex);
    auth::sessions.at(id).next = auth::Clock::now();
}

static std::string param(const std::string& url, const std::string& key) {
    const auto value = url.find(key + "=");
    if (value == std::string::npos) return {};
    const auto start = value + key.size() + 1;
    return url.substr(start, url.find('&', start) - start);
}

static int syncSmoke(bool resume) {
    using rta::platform::CloudCore;
    namespace sync = rta::platform::cloud_sync;
    auto& cloud = CloudCore::instance();
    const auto base = CloudCore::installDirectory();
    CHECK(std::filesystem::exists(base / L"rlcloud.dll"));
    CHECK(std::filesystem::exists(base / L"fixture-sync-only"));
    std::vector<sync::Root> samples{
        {"11111111111111111111111111111111", "onedrive", "Fixture A", base / L"sync-a"},
        {"22222222222222222222222222222222", "onedrive", "Fixture B", base / L"sync-b"}};
    sync::fixtureRoots = &samples;
    if (!resume) {
        CHECK(!std::filesystem::exists(base / L"cloudcore.dat"));
        for (const auto& root : samples) std::filesystem::create_directory(root.path);
        std::ofstream(samples[0].path / L"OnlyA.wav") << "test";
        std::ofstream(samples[1].path / L"OnlyB.wav") << "test";
        int status = 0;
        CHECK(parsed(cloud.saveSyncConfigJson(samples[0], status))["ok"].b && status == 200);
        CHECK(parsed(cloud.saveSyncConfigJson(samples[1], status))["ok"].b && status == 200);
        CHECK(parsed(cloud.saveSyncConfigJson(samples[1], status))["ok"].b && status == 200);
    }
    const auto config = parsed(cloud.configJson());
    const auto& rows = config["accounts"].arr;
    CHECK(rows.size() == 2 && rows[0]["id"].s() != rows[1]["id"].s());
    for (const auto& row : rows)
        CHECK(row["connectionMode"].s() == "sync" && row["provider"].s() == "onedrive" && row["root"].s().empty());
    const auto a = rows[0]["id"].s(), b = rows[1]["id"].s();
    CHECK(cloud.accountSourceId(a) != cloud.accountSourceId(b));
    const auto listA = parsed(cloud.listJson("/", a));
    const auto listB = parsed(cloud.listJson("/", b));
    CHECK(listA["items"].arr.size() == 1 && listA["items"].arr[0]["name"].s() == "OnlyA.wav");
    CHECK(listB["items"].arr.size() == 1 && listB["items"].arr[0]["name"].s() == "OnlyB.wav");
    CHECK(!parsed(cloud.listJson("../sync-b", a))["ok"].b);
    samples.erase(samples.begin());
    CHECK(!parsed(cloud.listJson("/", a))["ok"].b && parsed(cloud.listJson("/", b))["ok"].b);
    std::puts("Sync fixture checks passed for two independent OneDrive roots");
    return 0;
}

static int openListGrantFormChecks() {
    namespace spec = rta::platform::cloud_openlist_grant;
    namespace connect = rta::platform::cloud_connect;
    CHECK(!spec::find("quark") && !spec::find("189") &&
          !spec::find("139") && !spec::find("xunlei"));
    CHECK(spec::legacySupported("baidu") && spec::legacySupported("115") && !spec::legacySupported("google"));
    for (const auto& grant : spec::grants) {
        auth::Fields form{{"mode", "grant"}, {"provider", grant.provider}, {"openlistConsent", "1"},
                          {"issuer", grant.issuer}, {"refresh_token", "test-refresh"}};
        CHECK(!grant.accessToken || !spec::validForm(grant, form));
        if (grant.accessToken) form["access_token"] = "test-access";
        CHECK(spec::validForm(grant, form));
        const auto metadata = parsed(connect::encode(connect::openListGrantCapability(grant)));
        CHECK(metadata["issuer"].s() == grant.issuer && metadata["url"].s() == "https://api.oplist.org/");
        CHECK(metadata["aliases"].arr.size() == (grant.alias.empty() ? 1 : 2));
        const auto& inputs = metadata["inputs"].arr;
        const bool aliyun = std::string_view(grant.provider) == "aliyun";
        CHECK(inputs.size() == 1u + static_cast<unsigned>(grant.accessToken || grant.optionalAccessToken) + static_cast<unsigned>(grant.globalRegion) +
                                 static_cast<unsigned>(aliyun));
        CHECK(inputs[0]["id"].s() == "refresh_token" && inputs[0]["required"].b);
        if (grant.optionalAccessToken) {
            CHECK(inputs[1]["id"].s() == "access_token" && !inputs[1]["required"].b);
            form["access_token"] = "test access";
            CHECK(!spec::validForm(grant, form));
            form["access_token"] = "test-access";
            CHECK(spec::validForm(grant, form));
        }
        CHECK(metadata["regions"].arr.size() == static_cast<unsigned>(grant.globalRegion));
        if (aliyun) {
            form["drive_type"] = "backup";
            CHECK(spec::validForm(grant, form));
            form["drive_type"] = "unapproved";
            CHECK(!spec::validForm(grant, form));
            form.erase("drive_type");
        }
        if (grant.globalRegion) {
            form["issuer"] = "onedrive_go";
            form["region"] = "global";
            CHECK(spec::validForm(grant, form));
            form["region"] = "cn";
            CHECK(!spec::validForm(grant, form));
            form.erase("region");
        }
        form["issuer"] = "alternate_issuer";
        CHECK(!spec::validForm(grant, form));
        form.erase("issuer");
        CHECK(spec::validForm(grant, form)); // 3.6.6 omitted the explicit issuer.
        for (const auto* field : {"endpoint", "api_url_address", "url", "auth_source", "client_secret"}) {
            form[field] = "not-an-allowed-field";
            CHECK(!spec::validForm(grant, form));
            form.erase(field);
        }
        for (const auto* marked : {"121.fixture", "122.fixture"}) {
            form["refresh_token"] = marked;
            CHECK(spec::validForm(grant, form) == (std::string_view(grant.provider) == "baidu"));
        }
        form["refresh_token"] = " 121.fixture";
        CHECK(!spec::validForm(grant, form));
        form["refresh_token"] = "test-refresh";
        form["provider"] = "not-this-provider";
        CHECK(!spec::validForm(grant, form));
    }
    return 0;
}

int main(int argc, char** argv) {
    namespace stock = rta::platform::openlist_stock;
    if (argc == 5 && std::string_view(argv[1]) == "--openlist-stock-shutdown-worker")
        return stock::shutdownWorker(argv[2], argv[3], argv[4]);
    if (argc == 2) {
        const std::string_view mode(argv[1]);
        if (mode == "--stock-ephemeral-fixture") {
            const auto base = rta::platform::CloudCore::installDirectory();
            CHECK(std::filesystem::exists(base / "fixture-stock-only"));
            const auto run = stock::runtime();
            const auto pid = static_cast<DWORD>(run["pid"].n());
            stock::stop();
            CHECK(pid != 0);
            stock::Handle child(OpenProcess(SYNCHRONIZE, FALSE, pid));
            CHECK(!child || WaitForSingleObject(child.value, 0) == WAIT_OBJECT_0);
            CHECK(std::filesystem::is_empty(base / "data" / "openlist-stock-ephemeral"));
            std::puts("Stock OpenList initialized in memory and exited its owned process");
            return 0;
        }
        if (mode == "--sync-create" || mode == "--sync-restart") return syncSmoke(mode == "--sync-restart");
        if (mode == "--sync-count") {
            std::printf("Recognized current-user Cloud Files roots: %zu\n", rta::platform::cloud_sync::roots().size());
            return 0;
        }
        return 1;
    }
    CHECK(openListGrantFormChecks() == 0);
    namespace sync = rta::platform::cloud_sync;
    const std::wstring sid = L"S-1-5-21-111";
    const std::wstring app = L"Microsoft.OneDriveSync_8wekyb3d8bbwe!OneDrive";
    const auto rootA = L"OneDrive!" + sid + L"!Personal";
    const auto rootB = L"OneDrive!" + sid + L"!Business";
    CHECK(sync::provider(rootA, sid, app) == "onedrive" && sync::provider(rootB, sid, app) == "onedrive");
    CHECK(sync::provider(rootA, L"S-1-5-21-222", app).empty() && sync::provider(rootA, sid, L"untrusted").empty());
    CHECK(sync::opaqueId(rootA).size() == 32 && sync::opaqueId(rootA) != sync::opaqueId(rootB));
    auto& transport = rta::net::http_detail::transport_for_test();
    std::vector<HttpRequest> requests;
    std::string response;
    transport = [&](const HttpRequest& req) {
        requests.push_back(req);
        return fixture(response);
    };
    const auth::Fields credentials{{"client_id", "fake-app"}, {"client_secret", "secret+&"}};
    const std::string origin = "http://127.0.0.1:8123";
    const std::string refresh = R"({"access_token":"access-fixture","refresh_token":"refresh-fixture","expires_in":3600})";
    CHECK(!parsed(auth::start("xunlei", credentials, origin))["ok"].b);
    CHECK(!parsed(auth::start("google", credentials, "http://127.0.0.1:65536"))["ok"].b);
    CHECK(!parsed(auth::start("google", credentials, "http://127.0.0.1:8123/a"))["ok"].b);
    CHECK(!parsed(auth::start("onedrive", {{"client_id","fake-app"},{"tenant","../common"}}, origin))["ok"].b);
    CHECK(!parsed(auth::start("onedrive", {{"client_id","fake-app"},{"region","cn"}}, origin))["ok"].b);
    CHECK(requests.empty());
    {
        const auto start = parsed(auth::start("google", credentials, origin));
        CHECK(start["ok"].b && start["status"].s() == "pending");
        const auto id = start["authId"].s();
        const auto url = start["verificationUrl"].s();
        CHECK(url.find("https://accounts.google.com/o/oauth2/v2/auth?") == 0);
        CHECK(url.find("secret") == std::string::npos);
        CHECK(url.find("code_challenge_method=S256") != std::string::npos);
        const auto state = param(url, "state");
        CHECK(state.size() == 43 && state != id);
        CHECK(!parsed(auth::callback("bad-state", "code", ""))["ok"].b && requests.empty());
        response = refresh;
        CHECK(parsed(auth::callback(state, "real+test/code", ""))["status"].s() == "ready");
        CHECK(!parsed(auth::callback(state, "real+test/code", ""))["ok"].b && requests.size() == 1);
        const auto& req = requests.back();
        CHECK(req.url == "https://oauth2.googleapis.com/token" && req.method == "POST" && !req.allowRedirects);
        CHECK(req.body.find("code=real%2Btest%2Fcode") != std::string::npos);
        CHECK(req.body.find("client_secret=secret%2B%26") != std::string::npos);
        CHECK(req.body.find("code_verifier=") != std::string::npos);
        const auto ready = auth::poll(id);
        CHECK(ready.find("access-fixture") == std::string::npos && ready.find("refresh-fixture") == std::string::npos);
        CHECK(auth::consume(id, "baidu").empty());
        const auto tokens = auth::consume(id, "google");
        CHECK(tokens.at("refresh_token") == "refresh-fixture" && auth::consume(id, "google").empty());
    }
    {
        response = R"({"device_code":"dev-secret","user_code":"WXYZ","verification_url":"https://openapi.baidu.com/device","expires_in":600,"interval":2})";
        const auto start = parsed(auth::start("baidu", credentials, origin));
        CHECK(start["ok"].b && start["userCode"].s() == "WXYZ");
        CHECK(start["verificationUrl"].s() == "https://openapi.baidu.com/device");
        const auto id = start["authId"].s();
        CHECK(requests.back().method == "GET" && requests.back().url.find("secret") == std::string::npos);
        const auto n = requests.size();
        CHECK(parsed(auth::poll(id))["status"].s() == "pending" && requests.size() == n);
        permitPoll(id);
        response = R"({"error":"slow_down"})";
        CHECK(parsed(auth::poll(id))["interval"].n() == 7);
        CHECK(requests.back().method == "POST" && requests.back().url == "https://openapi.baidu.com/oauth/2.0/token");
        CHECK(requests.back().body.find("grant_type=device_token") != std::string::npos);
        CHECK(requests.back().body.find("code=dev-secret") != std::string::npos);
        permitPoll(id);
        response = refresh;
        CHECK(parsed(auth::poll(id))["status"].s() == "ready");
        CHECK(auth::consume(id, "baidu").at("access_token") == "access-fixture");
    }
    {
        response = R"({"device_code":"microsoft-device","user_code":"TESTCODE","verification_uri":"https://microsoft.com/devicelogin","interval":1})";
        const auto start = parsed(auth::start("onedrive", {{"client_id","fake-app"},{"tenant","example.test"}}, origin));
        const auto id = start["authId"].s();
        CHECK(start["ok"].b && requests.back().url == "https://login.microsoftonline.com/example.test/oauth2/v2.0/devicecode");
        CHECK(requests.back().body.find("Files.Read") != std::string::npos);
        permitPoll(id);
        response = R"({"error":"authorization_pending","error_description":"sensitive-provider-trace"})";
        CHECK(auth::poll(id).find("sensitive-provider-trace") == std::string::npos);
        CHECK(requests.back().url == "https://login.microsoftonline.com/example.test/oauth2/v2.0/token");
        CHECK(requests.back().body.find("device_code=microsoft-device") != std::string::npos);
        permitPoll(id);
        response = refresh;
        CHECK(parsed(auth::poll(id))["status"].s() == "ready");
        CHECK(auth::consume(id, "onedrive").at("tenant") == "example.test");
    }
    {
        response = R"({"state":1,"code":0,"data":{"uid":"device-fixture","time":42,"sign":"signature-fixture","qrcode":"https://115.com/scan?fixture=1"}})";
        const auto start = parsed(auth::start("115", {{"client_id","fake-app"}}, origin));
        CHECK(start["ok"].b && start["qrContent"].s() == "https://115.com/scan?fixture=1");
        const auto id = start["authId"].s();
        const auto startRequest = requests.back();
        CHECK(startRequest.url == "https://passportapi.115.com/open/authDeviceCode");
        CHECK(startRequest.body.find("code_challenge_method=sha256") != std::string::npos);
        const auto challenge = param(startRequest.body, "code_challenge");
        response = R"({"state":1,"code":0,"data":{"status":1}})";
        CHECK(parsed(auth::poll(id))["status"].s() == "pending");
        CHECK(requests.back().url.find("https://qrcodeapi.115.com/get/status/?") == 0);
        CHECK(requests.back().url.find("time=42") != std::string::npos);
        permitPoll(id);
        transport = [&](const HttpRequest& req) {
            requests.push_back(req);
            if (req.method == "GET") return fixture(R"({"state":true,"code":0,"data":{"status":2}})");
            return fixture(R"({"state":true,"code":0,"data":{"access_token":"access-fixture","refresh_token":"refresh-fixture","expires_in":7200}})");
        };
        CHECK(parsed(auth::poll(id))["status"].s() == "ready");
        CHECK(requests.back().url == "https://passportapi.115.com/open/deviceCodeToToken");
        CHECK(auth::pkceChallenge(param(requests.back().body, "code_verifier")) == challenge);
        CHECK(auth::consume(id, "115").at("refresh_token") == "refresh-fixture");
        transport = [&](const HttpRequest& req) { requests.push_back(req); return fixture(response); };
    }
    {
        const auto start = parsed(auth::start("aliyun",
            {{"client_id","fake-app"},{"client_secret","secret-fixture"},{"scope","approved read"}}, origin));
        CHECK(start["ok"].b && start["status"].s() == "pending");
        const auto url = start["verificationUrl"].s();
        CHECK(url.find("https://openapi.alipan.com/oauth/authorize?") == 0);
        CHECK(url.find("scope=approved%20read") != std::string::npos);
        CHECK(url.find("secret-fixture") == std::string::npos);
        response = refresh;
        CHECK(parsed(auth::callback(param(url, "state"), "test-code", ""))["status"].s() == "ready");
        CHECK(requests.back().url == "https://openapi.alipan.com/oauth/access_token");
        CHECK(requests.back().contentType == "application/json");
        CHECK(parsed(requests.back().body)["code"].s() == "test-code");
        CHECK(auth::consume(start["authId"].s(), "aliyun").at("refresh_token") == "refresh-fixture");
    }
    response = R"({"device_code":"hidden","user_code":"HIDE","verification_uri":"https://microsoft.com.evil.test/device"})";
    CHECK(!parsed(auth::start("onedrive", {{"client_id","fake-app"}}, origin))["ok"].b);
    {
        const auto start = parsed(auth::start("google", credentials, origin));
        transport = [&](const HttpRequest&) {
            auto failure = fixture(refresh);
            failure.ok = false;
            failure.status = 400;
            return failure;
        };
        const auto url = start["verificationUrl"].s();
        CHECK(!parsed(auth::callback(param(url, "state"), "unauthorized-code", ""))["ok"].b);
        CHECK(auth::consume(start["authId"].s(), "google").empty());
    }
    {
        auth::Fields mobile{{"app_id","fixture139"}, {"app_key","front-end-app-key"},
            {"app_secret","must-stay-out-of-launch-url"}, {"app_title","RLPlayer 测试"},
            {"channel_id","approved-channel"}, {"device_id","private-fixture-device"}};
        const auto before = requests.size();
        CHECK(!parsed(auth::start("139", mobile, origin))["ok"].b);
        mobile["approved_redirect"] = "https://unapproved.example/callback";
        CHECK(!parsed(auth::start("139", mobile, origin))["ok"].b);
        mobile["approved_redirect"] = origin + "/api/cloudcore/auth/callback";
        const auto started = parsed(auth::start("139", mobile, origin));
        const auto id = started["authId"].s();
        const auto url = started["verificationUrl"].s();
        CHECK(started["ok"].b && requests.size() == before);
        CHECK(url.find("https://miniapp.yun.139.com/middle/index.html#/middlePage?") == 0);
        CHECK(param(url, "pageType") == "0" && param(url,"appKey") == "front-end-app-key");
        CHECK(url.find("must-stay-out-of-launch-url") == std::string::npos);
        CHECK(param(url, "deviceId") == "private-fixture-device" && param(url, "version") == RLPLAYER_VERSION);
        const auto session = auth::sessions.at(id);
        CHECK(!session.providerNonce.empty() && session.providerNonce != session.state && session.state != id);
        CHECK(url.ends_with("&redirectUrl=" + param(url, "redirectUrl")));
        CHECK(url.ends_with("%3Fstate%3D" + session.state));
        CHECK(!parsed(auth::callback(session.providerNonce, "", ""))["ok"].b && requests.size() == before);
        const auto pending = parsed(auth::poll(id));
        CHECK(pending["status"].s() == "pending" && pending["verificationUrl"].s().empty() && requests.size() == before);
        transport = [&](const HttpRequest& req) {
            requests.push_back(req);
            return fixture("{\"code\":0,\"message\":\"成功\",\"data\":{\"accesstoken\":\"mobile-fixture-token\","
                           "\"expiresIn\":1000,\"uuid\":" + auth::quote(session.providerNonce) + "}}");
        };
        CHECK(parsed(auth::callback(session.state, "", ""))["status"].s() == "ready");
        CHECK(requests.back().method == "POST" && requests.back().contentType == "application/json");
        CHECK(requests.back().url == "https://miniapp.yun.139.com/open-mpplatform/oauth2/accessToken1");
        CHECK(requests.back().body == "{\"uuid\":" + auth::quote(session.providerNonce) + "}");
        CHECK(!parsed(auth::callback(session.state, "", ""))["ok"].b);
        const auto status = auth::poll(id);
        CHECK(status.find("mobile-fixture-token") == std::string::npos);
        const auto result = auth::consume(id, "139");
        CHECK(result.at("access_token") == "mobile-fixture-token");
        CHECK(result.at("device_id") == "private-fixture-device" && !result.count("refresh_token"));
        CHECK(std::stoll(result.at("expires_at")) > 1000000000000LL);
        CHECK(auth::consume(id, "139").empty());

        const auto noEcho = parsed(auth::start("139", mobile, origin));
        transport = [&](const HttpRequest&) {
            return fixture(R"({"code":0,"data":{"accesstoken":"required-fields-only","expiresIn":1000}})");
        };
        CHECK(parsed(auth::callback(auth::sessions.at(noEcho["authId"].s()).state, "", ""))["status"].s() == "ready");
        CHECK(auth::consume(noEcho["authId"].s(), "139").at("access_token") == "required-fields-only");

        const auto mismatch = parsed(auth::start("139", mobile, origin));
        transport = [&](const HttpRequest&) {
            return fixture(R"({"code":0,"data":{"accesstoken":"wrong","expiresIn":1000,"uuid":"other-attempt"}})");
        };
        CHECK(!parsed(auth::callback(auth::sessions.at(mismatch["authId"].s()).state, "", ""))["ok"].b);
        const auto emptyEcho = parsed(auth::start("139", mobile, origin));
        transport = [&](const HttpRequest&) {
            return fixture(R"({"code":0,"data":{"accesstoken":"wrong","expiresIn":1000,"uuid":""}})");
        };
        CHECK(!parsed(auth::callback(auth::sessions.at(emptyEcho["authId"].s()).state, "", ""))["ok"].b);
        const auto expired = parsed(auth::start("139", mobile, origin));
        auto& stale = auth::sessions.at(expired["authId"].s());
        stale.until = auth::Clock::now() - std::chrono::seconds(1);
        CHECK(!parsed(auth::callback(stale.state, "", ""))["ok"].b);
    }
    {
        namespace connect = rta::platform::cloud_connect;
        const auto& google = *rta::platform::cloud_providers::find("google");
        connect::Connections sessions;
        const auto fallback = sessions.begin(google, origin, true);
        CHECK(fallback["status"].s() == "actionRequired" &&
              fallback["importAccountId"].s() == "official:google" && !fallback.has("accountId"));
        CHECK(sessions.begin(*rta::platform::cloud_providers::find("xunlei"), origin, true)["embedded"].b);
        const auth::Fields app{{"client_id", "test-client"}, {"client_secret", "test-secret"}};
        const auto first = sessions.begin(google, origin, app);
        const auto second = sessions.begin(google, origin, app);
        const auto cancelled = sessions.begin(google, origin, app);
        const auto duringSave = sessions.begin(google, origin, app);
        const auto state = [&](const rta::net::Json& item) { return param(item["verificationUrl"].s(), "state"); };
        const auto id = [](const rta::net::Json& item) { return item["connectionId"].s(); };
        CHECK(first["status"].s() == "waiting" && id(first) != id(second) &&
              state(first) != state(second) && !first.has("authId"));
        CHECK(sessions.cancel(id(cancelled))["status"].s() == "cancelled");
        transport = [&](const HttpRequest&) {
            return fixture(R"({"access_token":"mock-access","refresh_token":"mock-refresh","expires_in":3600})");
        };
        CHECK(!parsed(auth::callback(state(cancelled), "late-code", ""))["ok"].b);
        CHECK(parsed(auth::callback(state(first), "first-code", ""))["status"].s() == "ready");
        CHECK(parsed(auth::callback(state(second), "second-code", ""))["status"].s() == "ready");
        CHECK(parsed(auth::callback(state(duringSave), "third-code", ""))["status"].s() == "ready");
        int saves = 0;
        const auto save = [&](const auto& provider, const auto&, const auto& tokens, auto& permit, bool rclone) {
            auto result = connect::object();
            if (provider != "google" || tokens.at("refresh_token") != "mock-refresh" || rclone) return result;
            std::lock_guard<std::mutex> lock(permit.mutex);
            if (permit.cancelled) return result;
            permit.committed = true;
            result.obj = {{"ok", connect::boolean(true)}, {"activeId", connect::str("slot-" + std::to_string(++saves))}};
            return result;
        };
        const auto one = sessions.poll(id(first), save);
        const auto two = sessions.poll(id(second), save);
        CHECK(one["status"].s() == "connected" && one["accountId"].s() == "slot-1");
        CHECK(two["status"].s() == "connected" && two["accountId"].s() == "slot-2");
        CHECK(sessions.poll(id(first), save)["accountId"].s() == "slot-1" && saves == 2);
        CHECK(!sessions.cancel(id(first))["ok"].b);
        CHECK(sessions.poll(id(cancelled), save)["status"].s() == "cancelled");
        const auto raced = sessions.poll(id(duringSave), [&](auto&&... args) {
            sessions.cancel(id(duringSave));
            return save(args...);
        });
        CHECK(raced["status"].s() == "cancelled" && saves == 2);
        CHECK(connect::encode(two).find("mock-refresh") == std::string::npos);
        connect::Account drive{"id", "label", "google",
            parsed(R"({"driver":"RcloneGoogleDrive","addition":{"token":"old-value"}})")};
        const auto update = R"({"ok":true,"addition":{"token":"rotated","drive_id":"untrusted"}})";
        CHECK(connect::mergeSnapshot(drive, update));
        CHECK(drive.config["addition"]["token"].s() == "rotated");
        CHECK(!drive.config["addition"].has("drive_id"));
        drive.config.obj["driver"] = connect::str("GoogleDrive");
        CHECK(!connect::mergeSnapshot(drive, R"({"ok":true,"addition":{"token":"reject"}})"));

        connect::Account quark{"q1", "夸克", "quark",
            parsed(R"({"driver":"Quark","addition":{"cookie":"__pus=a; __puus=old"}})")};
        CHECK(connect::mergeSnapshot(quark, R"({"ok":true,"addition":{"cookie":"__pus=a; __puus=fresh"}})"));
        CHECK(quark.config["addition"]["cookie"].s() == "__pus=a; __puus=fresh");

        auto httpReply = [](const std::string& msg, int status = 200) {
            HttpResult r;
            r.ok = status >= 200 && status < 300;
            r.status = status;
            r.body.assign(msg.begin(), msg.end());
            return r;
        };
        transport = [&](const HttpRequest& req) -> HttpResult {
            requests.push_back(req);
            if (req.url.find("open-api-drive.quark.cn/oauth/authorize") != std::string::npos) {
                const bool signedReq = std::any_of(req.headers.begin(), req.headers.end(), [](const std::string& h) {
                    return h.rfind("x-pan-token:", 0) == 0 && h.size() == 13 + 64;
                });
                return signedReq
                    ? httpReply(R"({"status":0,"errno":0,"qr_data":"iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk","query_token":"qtok-1"})")
                    : httpReply("{}", 400);
            }
            if (req.url.find("open-api-drive.quark.cn/oauth/code") != std::string::npos) {
                return requests.size() == 2
                    ? httpReply(R"({"status":-1,"errno":11003,"error_info":"用户未确认授权"})", 400)
                    : httpReply(R"({"status":0,"errno":0,"code":"qcode-42"})");
            }
            if (req.url == "https://api.extscreen.com/quarkdrive/token") {
                return httpReply(R"({"code":200,"message":"ok","data":{"access_token":"q-acc","refresh_token":"q-ref"}})");
            }
            return httpReply("{}", 404);
        };
        requests.clear();
        const auto qStart = parsed(auth::start("quark", {{"quark_tv", "1"}}, origin));
        CHECK(qStart["ok"].b && qStart["status"].s() == "pending");
        CHECK(qStart["qrImage"].s().rfind("iVBORw0K", 0) == 0);
        const auto qId = qStart["authId"].s();
        permitPoll(qId);
        CHECK(parsed(auth::poll(qId))["status"].s() == "pending");
        permitPoll(qId);
        CHECK(parsed(auth::poll(qId))["status"].s() == "ready");
        const auto qTokens = auth::consume(qId, "quark");
        CHECK(qTokens.at("quark_mode") == "tv" && qTokens.at("refresh_token") == "q-ref");
        CHECK(qTokens.at("device_id").size() == 32 && qTokens.at("query_token") == "qtok-1");
    }
    std::puts("Cloud OAuth mock checks passed (Baidu, OneDrive, Google, 115, Aliyun, China Mobile, QuarkTV)");
    return 0;
}

