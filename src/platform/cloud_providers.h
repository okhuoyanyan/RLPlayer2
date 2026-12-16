// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string_view>
#include <vector>

namespace rta::platform::cloud_providers {

struct Field {
    const char* id;
    const char* label;
    const char* type;
    bool required;
    const char* placeholder = "";
};
struct Provider {
    const char* id;
    const char* label;
    const char* driver;
    const char* reason;
    bool ready;
    bool oauth;
    bool rootIsId;
    std::vector<Field> fields;
};

inline const std::vector<Provider>& all() {
    static const std::vector<Provider> providers{
        {"local", "本地目录", "Local", "", true, false, false, {}},
        {"webdav", "WebDAV", "WebDav", "", true, false, false,
            {{"address", "服务器地址", "url", true, "https://nas.example.com/dav"},
             {"username", "用户名", "text", false}, {"password", "密码", "password", false}}},
        {"baidu", "百度网盘", "BaiduNetdisk", "需要已开通百度网盘开放平台权限的应用及对应的授权凭据。", true, true, false,
            {{"client_id", "应用 ID", "text", true}, {"client_secret", "应用密钥", "password", true},
             {"refresh_token", "官方刷新令牌", "password", false}}},
        {"xunlei", "迅雷云盘", "", "当前未接入迅雷面向第三方的官方网盘授权和文件读取接口。", false, false, false, {}},
        {"quark", "夸克网盘", "QuarkOpen", "需要开通夸克开放接口的应用 ID、签名密钥和官方访问令牌。访问令牌到期后需通过应用的官方渠道重新签发。", true, false, true,
            {{"app_id", "应用 ID", "text", true}, {"sign_key", "签名密钥", "password", true},
             {"access_token", "官方访问令牌", "password", true}}},
        {"aliyun", "阿里云盘", "AliyundriveOpen", "需要阿里云盘开放平台应用和该应用所获的刷新令牌。", true, true, true,
            {{"client_id", "应用 ID", "text", true}, {"client_secret", "应用密钥", "password", true},
             {"refresh_token", "官方刷新令牌", "password", true},
             {"drive_type", "云盘空间", "text", false, "resource"},
             {"scope", "已获批的权限范围", "text", false}}},
        {"115", "115 网盘", "115 Open", "可以使用已登记的 115 开放平台应用进行官方授权，也可填写已持有的官方令牌。", true, true, true,
            {{"client_id", "应用 ID", "text", false}, {"access_token", "官方访问令牌", "password", false},
             {"refresh_token", "官方刷新令牌", "password", false}}},
        {"123", "123 云盘", "123 Open", "需要在 123 云盘开放平台开通接口并创建应用凭据。", true, false, true,
            {{"ClientID", "应用 ID", "text", true}, {"ClientSecret", "应用密钥", "password", true}}},
        {"189", "天翼云盘", "189CloudOpen", "需要已获天翼开放平台合作权限的应用密钥和云盘访问令牌。访问令牌到期后需通过合作应用的官方渠道重新签发。", true, false, true,
            {{"app_secret", "合作应用密钥", "password", true}, {"access_token", "官方访问令牌", "password", true}}},
        {"139", "中国移动云盘", "139CloudOpen", "需要开通中国移动云盘开放平台合作应用。可从官网选曲，或使用合作应用和用户授权令牌连接。", true, true, true,
            {{"app_id", "合作应用 ID", "text", true}, {"app_key", "合作应用 Key", "password", false},
             {"app_secret", "合作应用密钥", "password", true}, {"channel_id", "合作渠道 ID", "text", true},
             {"device_id", "授权设备 ID", "password", true}, {"app_title", "合作应用名称", "text", false},
             {"approved_redirect", "合作平台批准的回调地址", "url", false},
             {"owner_msisdn", "下载接口要求的归属手机号", "password", false},
             {"access_token", "官方访问令牌", "password", false}, {"refresh_token", "官方刷新令牌", "password", false}}},
        {"onedrive", "OneDrive", "Onedrive", "需要 Microsoft 应用注册及 OneDrive 读取授权。", true, true, false,
            {{"client_id", "应用 ID", "text", true}, {"client_secret", "应用密钥", "password", false},
             {"refresh_token", "官方刷新令牌", "password", false}, {"region", "云区域", "text", false, "global"},
             {"tenant", "组织租户", "text", false, "common"},
             {"redirect_uri", "已注册的重定向地址", "url", false}}},
        {"google", "Google Drive", "GoogleDrive", "需要 Google OAuth 客户端及已启用的 Google Drive API。", true, true, true,
            {{"client_id", "应用 ID", "text", true}, {"client_secret", "应用密钥", "password", true},
             {"refresh_token", "官方刷新令牌", "password", false}}},
    };
    return providers;
}

inline const Provider* find(std::string_view id) {
    for (const auto& value : all()) if (id == value.id) return &value;
    return nullptr;
}
inline bool hasOfficialWeb(std::string_view id) {
    return id == "xunlei" || id == "quark" || id == "139";
}
inline const char* officialUrl(std::string_view id) {
    if (id == "baidu") return "https://pan.baidu.com/";
    if (id == "xunlei") return "https://pan.xunlei.com/";
    if (id == "quark") return "https://pan.quark.cn/";
    if (id == "aliyun") return "https://www.alipan.com/drive";
    if (id == "115") return "https://115.com/";
    if (id == "123") return "https://yun.123pan.cn/";
    if (id == "189") return "https://cloud.189.cn/web/";
    if (id == "139") return "https://yun.139.com/";
    if (id == "onedrive") return "https://onedrive.live.com/";
    if (id == "google") return "https://drive.google.com/drive/my-drive";
    return "";
}
inline const char* authorizationMode(std::string_view id) {
    if (id == "115") return "qrCode";
    if (id == "baidu" || id == "onedrive") return "deviceCode";
    return "oauth";
}
inline const char* rcloneDriver(std::string_view id) {
    if (id == "google") return "RcloneGoogleDrive";
    if (id == "onedrive") return "RcloneOneDrive";
    return "";
}
inline bool authorizationOnly(std::string_view provider, std::string_view field) {
    return provider == "139" && (field == "app_title" || field == "approved_redirect");
}
inline const Provider* byDriver(std::string_view driver) {
    if (driver.empty()) return nullptr;
    for (const auto& value : all()) if (driver == value.driver) return &value;
    return nullptr;
}
inline const Field* findField(const Provider& provider, std::string_view id) {
    for (const auto& field : provider.fields) if (id == field.id) return &field;
    return nullptr;
}

} // namespace rta::platform::cloud_providers
