// test_wv2_bootstrap.cpp — WebView2 官方按需拉取（国内/国外分流、域名白名单、WinHTTP 下载、签名校验）单元测试
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "wv2_bootstrap.h"

#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace rta::wv2_bootstrap;

static int g_fail = 0;

static void ck(bool cond, const char* what, const std::string& detail = "") {
    if (cond) {
        std::printf("  [PASS] %s\n", what);
    } else {
        std::printf("  [FAIL] %s  %s\n", what, detail.c_str());
        ++g_fail;
    }
}

int main() {
    WSADATA wd{};
    WSAStartup(MAKEWORD(2, 2), &wd);

    std::printf("== test_wv2_bootstrap：WebView2 国内/国外分流下载与安全校验 ==\n");

    // 1. 区域判定（env 覆盖）
    {
        wchar_t orig[128] = {0};
        const DWORD n = GetEnvironmentVariableW(L"RLPLAYER_WEBVIEW2_REGION", orig, _countof(orig));
        const bool hadOrig = (n > 0 && n < _countof(orig));

        SetEnvironmentVariableW(L"RLPLAYER_WEBVIEW2_REGION", L"cn");
        ck(detect_region() == Region::Domestic, "RLPLAYER_WEBVIEW2_REGION=cn -> Domestic");

        SetEnvironmentVariableW(L"RLPLAYER_WEBVIEW2_REGION", L"global");
        ck(detect_region() == Region::International, "RLPLAYER_WEBVIEW2_REGION=global -> International");

        if (hadOrig) SetEnvironmentVariableW(L"RLPLAYER_WEBVIEW2_REGION", orig);
        else SetEnvironmentVariableW(L"RLPLAYER_WEBVIEW2_REGION", nullptr);
    }

    // 2. 国内与国外路由显式分离，且均保留离线兜底
    {
        const auto cn = plan_routes(Region::Domestic);
        const auto intl = plan_routes(Region::International);
        ck(cn.size() >= 4, "Domestic 至少 4 条候选路由（中继+官方引导+离线兜底）");
        ck(intl.size() >= 3, "International 至少 3 条候选路由（官方引导+离线+回落）");
        ck(!cn.empty() && cn[0].url.find(L"rlplayer.rainlain.com") != std::wstring::npos,
           "Domestic 首选国内服务器通道");
        ck(!intl.empty() && intl[0].url.find(L"go.microsoft.com") != std::wstring::npos,
           "International 首选微软全球官方链接");
        bool cnHasStandalone = false, intlHasStandalone = false;
        for (const auto& r : cn) if (r.kind == InstallerKind::StandaloneX64) cnHasStandalone = true;
        for (const auto& r : intl) if (r.kind == InstallerKind::StandaloneX64) intlHasStandalone = true;
        ck(cnHasStandalone && intlHasStandalone, "国内与国外通道均含 x64 完整离线兜底");
    }

    // 3. 域名与 HTTPS 安全白名单
    {
        ck(url_allowed_for_download(L"https://go.microsoft.com/fwlink/p/?LinkId=2124703", false),
           "允许微软官方 fwlink");
        ck(url_allowed_for_download(L"https://msedge.sf.dl.delivery.mp.microsoft.com/filestreamingservice/files/abc/MicrosoftEdgeWebview2Setup.exe", false),
           "允许微软官方 CDN 子域");
        ck(url_allowed_for_download(L"https://rlplayer.rainlain.com/api/v1/webview2/windows/x64/bootstrapper", false),
           "允许 RLPlayer 国内官方中继域名");
        ck(!url_allowed_for_download(L"http://go.microsoft.com/fwlink/p/?LinkId=2124703", false),
           "拒绝生产明文 HTTP");
        ck(!url_allowed_for_download(L"https://evil-microsoft.com/setup.exe", false),
           "拒绝伪造后缀域名 evil-microsoft.com");
        ck(!url_allowed_for_download(L"https://example.com/setup.exe", false),
           "拒绝无关第三方域名");
        ck(url_allowed_for_download(L"http://127.0.0.1:18999/setup.exe", true),
           "显式测试模式允许回环 URL");
    }

    // 4. WinHTTP 回环重定向下载 + WinVerifyTrust 拒绝未签名垃圾文件
    {
        SOCKET lst = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in sa{};
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(lst, reinterpret_cast<sockaddr*>(&sa), sizeof(sa));
        listen(lst, 4);
        int slen = sizeof(sa);
        getsockname(lst, reinterpret_cast<sockaddr*>(&sa), &slen);
        const int port = ntohs(sa.sin_port);

        std::string payload = "MZ";
        payload.append(2048, 'X');
        std::thread srv([&]() {
            for (int i = 0; i < 2; ++i) {
                SOCKET c = accept(lst, nullptr, nullptr);
                if (c == INVALID_SOCKET) break;
                char buf[2048];
                int n = recv(c, buf, sizeof(buf) - 1, 0);
                std::string req(buf, n > 0 ? (size_t)n : 0);
                std::string resp;
                if (req.find("GET /step1 ") == 0) {
                    resp = "HTTP/1.1 302 Found\r\nLocation: /step2\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                } else {
                    resp = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(payload.size()) +
                           "\r\nConnection: close\r\n\r\n" + payload;
                }
                send(c, resp.data(), static_cast<int>(resp.size()), 0);
                shutdown(c, SD_BOTH);
                closesocket(c);
            }
        });

        wchar_t tmpDir[MAX_PATH] = {0};
        GetTempPathW(MAX_PATH, tmpDir);
        std::wstring dst = std::wstring(tmpDir) + L"rlplayer-wv2-test-" + std::to_wstring(GetCurrentProcessId()) + L".exe";
        wchar_t u[128];
        swprintf_s(u, L"http://127.0.0.1:%d/step1", port);
        std::wstring err;
        volatile bool cancel = false;
        const bool ok = download_file_with_proxy_fallback(u, dst, 3000, L"", true, &cancel, nullptr, err);
        srv.join();
        closesocket(lst);

        ck(ok, "WinHTTP 完成回环 302 重定向下载", rta::wv2::to_utf8(err));
        std::wstring sigReason;
        const bool sigOk = verify_microsoft_signature(dst, sigReason);
        ck(!sigOk, "WinVerifyTrust 拒绝未签名的回环载荷");
        _wremove(dst.c_str());
    }

    WSACleanup();
    std::printf("== 测试完成: fail=%d ==\n", g_fail);
    return g_fail ? 1 : 0;
}
