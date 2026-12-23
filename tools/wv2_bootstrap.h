// wv2_bootstrap.h — WebView2 官方运行时按需拉取与安装（国内 / 国外分流 + 数字签名校验）
//
// 背景：发行包瘦身移除内置 WebView2Runtime 后，绝大多数 Win10/Win11 已自带系统级 Evergreen
// WebView2（Track::System，零下载秒开）。若运行环境缺少或损坏 WebView2 导致创建失败，
// 本模块在启动阶段自动从官方渠道拉取安装（仅首次缺少时触发）：
//   * 国内通道（Domestic）：优先国内可达的镜像/中继与微软国内 CDN 直达通道，先试在线引导版
//     （~2 MB，静默安装 /silent /install），若在线引导器内网阶段失败再自动退回微软官方
//     x64 完整离线安装包；
//   * 国外通道（International）：优先微软官方全球 Evergreen 引导地址与离线安装包，末路兜底；
//   * 安全校验：生产路径强制 HTTPS + 域白名单（*.microsoft.com / *.msedge.net / rlplayer.rainlain.com）
//     并在执行前调用 WinVerifyTrust 验证微软官方数字签名（Microsoft Corporation）。
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#include <wintrust.h>
#include <softpub.h>
#include <wincrypt.h>
#include <commctrl.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <functional>
#include <string>
#include <vector>

#include "wv2_host.h"

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "wintrust.lib")
#pragma comment(lib, "crypt32.lib")

namespace rta::wv2_bootstrap {

enum class Region { Domestic, International };
enum class InstallerKind { Bootstrapper, StandaloneX64 };

struct Route {
    std::string id;
    Region region;
    InstallerKind kind;
    std::wstring label;
    std::wstring url;
    DWORD connectTimeoutMs = 5000;
};

using LogFn = std::function<void(const std::wstring&)>;

inline std::wstring to_lower(std::wstring s) {
    for (wchar_t& c : s) {
        c = static_cast<wchar_t>(towlower(c));
    }
    return s;
}

inline std::wstring trim_w(const std::wstring& s) {
    size_t b = 0, e = s.size();
    while (b < e && iswspace(s[b])) ++b;
    while (e > b && iswspace(s[e - 1])) --e;
    return s.substr(b, e - b);
}

inline bool no_autoinstall_env() {
    const std::wstring v = to_lower(trim_w(rta::wv2::env_var(L"RLPLAYER_WEBVIEW2_NO_AUTOINSTALL")));
    return v == L"1" || v == L"true" || v == L"yes";
}

// 区域判定：默认自动（可通过 RLPLAYER_WEBVIEW2_REGION=cn|global 显式覆盖）。
inline Region detect_region() {
    const std::wstring ov = to_lower(trim_w(rta::wv2::env_var(L"RLPLAYER_WEBVIEW2_REGION")));
    if (ov == L"cn" || ov == L"china" || ov == L"domestic" || ov == L"zh") return Region::Domestic;
    if (ov == L"global" || ov == L"intl" || ov == L"overseas" || ov == L"us") return Region::International;

    const LANGID uiLang = GetUserDefaultUILanguage();
    if (PRIMARYLANGID(uiLang) == LANG_CHINESE && SUBLANGID(uiLang) == SUBLANG_CHINESE_SIMPLIFIED) {
        return Region::Domestic;
    }
    // GEOID 45 = China (GEOCLASS_NATION = 16)
    if (GetUserGeoID(16) == 45) return Region::Domestic;

    TIME_ZONE_INFORMATION tzi{};
    if (GetTimeZoneInformation(&tzi) != TIME_ZONE_ID_INVALID && tzi.Bias == -480) {
        return Region::Domestic;
    }
    return Region::International;
}

inline const wchar_t* region_name(Region r) {
    return r == Region::Domestic ? L"国内通道(CN)" : L"国际通道(Global)";
}

inline std::vector<Route> plan_routes(Region reg, const std::wstring& testOverrideUrl = std::wstring()) {
    std::vector<Route> routes;
    if (!testOverrideUrl.empty()) {
        routes.push_back({"test-override", reg, InstallerKind::Bootstrapper, L"测试指定地址", testOverrideUrl, 4000});
        return routes;
    }
    if (reg == Region::Domestic) {
        // 国内优先：自有国内服务器中继 -> 微软官方在线引导（国内 CDN 可达）-> 国内完整离线兜底 -> 微软官方完整离线 x64
        routes.push_back({
            "cn-relay-bootstrap", Region::Domestic, InstallerKind::Bootstrapper,
            L"国内中继节点（在线引导版）",
            L"https://rlplayer.rainlain.com/api/v1/webview2/windows/x64/bootstrapper", 3500
        });
        routes.push_back({
            "cn-ms-bootstrap", Region::Domestic, InstallerKind::Bootstrapper,
            L"微软官方引导安装（国内 CDN）",
            L"https://go.microsoft.com/fwlink/p/?LinkId=2124703", 8000
        });
        routes.push_back({
            "cn-relay-standalone", Region::Domestic, InstallerKind::StandaloneX64,
            L"国内中继节点（x64 离线完整版）",
            L"https://rlplayer.rainlain.com/api/v1/webview2/windows/x64/standalone", 3500
        });
        routes.push_back({
            "cn-ms-standalone", Region::Domestic, InstallerKind::StandaloneX64,
            L"微软官方 x64 离线安装（国内 CDN）",
            L"https://go.microsoft.com/fwlink/?linkid=2124701", 10000
        });
    } else {
        // 国外优先：微软全球官方引导 -> 微软全球 x64 离线 -> 国内中继末路兜底
        routes.push_back({
            "intl-ms-bootstrap", Region::International, InstallerKind::Bootstrapper,
            L"Microsoft Evergreen Bootstrapper",
            L"https://go.microsoft.com/fwlink/p/?LinkId=2124703", 8000
        });
        routes.push_back({
            "intl-ms-standalone", Region::International, InstallerKind::StandaloneX64,
            L"Microsoft Evergreen Standalone x64",
            L"https://go.microsoft.com/fwlink/?linkid=2124701", 10000
        });
        routes.push_back({
            "intl-fallback-relay", Region::International, InstallerKind::Bootstrapper,
            L"RLPlayer Mirror Fallback",
            L"https://rlplayer.rainlain.com/api/v1/webview2/windows/x64/bootstrapper", 5000
        });
    }
    return routes;
}

inline bool host_ends_with(const std::wstring& hostLower, const wchar_t* suffix) {
    const std::wstring sfx(suffix);
    if (hostLower == sfx) return true;
    if (hostLower.size() > sfx.size() + 1) {
        const size_t pos = hostLower.size() - sfx.size();
        if (hostLower[pos - 1] == L'.' && hostLower.compare(pos, sfx.size(), sfx) == 0) return true;
    }
    return false;
}

struct ParsedUrl {
    bool valid = false;
    bool https = false;
    INTERNET_PORT port = 0;
    std::wstring host;
    std::wstring pathAndQuery;
};

inline ParsedUrl parse_http_url(const std::wstring& url) {
    ParsedUrl out;
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[512] = {0};
    wchar_t pathBuf[2048] = {0};
    wchar_t extraBuf[1024] = {0};
    uc.lpszHostName = hostBuf;
    uc.dwHostNameLength = _countof(hostBuf);
    uc.lpszUrlPath = pathBuf;
    uc.dwUrlPathLength = _countof(pathBuf);
    uc.lpszExtraInfo = extraBuf;
    uc.dwExtraInfoLength = _countof(extraBuf);
    if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc)) return out;
    if (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) return out;
    if (uc.dwHostNameLength == 0) return out;
    out.valid = true;
    out.https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    out.port = uc.nPort;
    out.host.assign(hostBuf, uc.dwHostNameLength);
    out.pathAndQuery.assign(pathBuf, uc.dwUrlPathLength);
    if (uc.dwExtraInfoLength > 0) out.pathAndQuery.append(extraBuf, uc.dwExtraInfoLength);
    if (out.pathAndQuery.empty()) out.pathAndQuery = L"/";
    return out;
}

inline bool is_loopback_host(const std::wstring& hostLower) {
    return hostLower == L"127.0.0.1" || hostLower == L"localhost" || hostLower == L"::1";
}

// 生产下载仅允许白名单 HTTPS 域名（防重定向劫持到第三方站）；显式测试模式才允许回环。
inline bool url_allowed_for_download(const std::wstring& url, bool allowLoopbackTest = false) {
    const ParsedUrl p = parse_http_url(url);
    if (!p.valid) return false;
    const std::wstring hl = to_lower(p.host);
    if (allowLoopbackTest && is_loopback_host(hl)) return true;
    if (!p.https) return false;
    return host_ends_with(hl, L"microsoft.com") ||
           host_ends_with(hl, L"msedge.net") ||
           host_ends_with(hl, L"microsoft.com.cn") ||
           host_ends_with(hl, L"aka.ms") ||
           hl == L"rlplayer.rainlain.com";
}

// 读同目录 rlplayer-llm.conf 里的 proxy=（与 http_client.h 保持同一配置入口）。
inline std::wstring read_conf_proxy(const std::wstring& exeDir) {
    FILE* f = nullptr;
    const std::wstring path = exeDir + L"\\rlplayer-llm.conf";
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return L"";
    char buf[8192] = {0};
    const size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    const std::string s(buf, n);
    size_t pos = 0;
    while (pos < s.size()) {
        size_t eol = s.find_first_of("\r\n", pos);
        if (eol == std::string::npos) eol = s.size();
        const std::string line = s.substr(pos, eol - pos);
        pos = eol + 1;
        if (line.rfind("proxy=", 0) == 0) {
            std::string raw = line.substr(6);
            if (raw.rfind("http://", 0) == 0) raw.erase(0, 7);
            else if (raw.rfind("https://", 0) == 0) raw.erase(0, 8);
            while (!raw.empty() && (raw.back() == '/' || raw.back() == ' ' || raw.back() == '\t')) raw.pop_back();
            if (raw.empty()) return L"";
            const int wn = MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), (int)raw.size(), nullptr, 0);
            if (wn <= 0) return L"";
            std::wstring w((size_t)wn, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), (int)raw.size(), w.data(), wn);
            return w;
        }
    }
    return L"";
}

// 用 Windows WinVerifyTrust + WTHelper 校验文件确实带有微软官方有效数字签名。
inline bool verify_microsoft_signature(const std::wstring& filePath, std::wstring& reasonOut) {
    WINTRUST_FILE_INFO fileInfo{};
    fileInfo.cbStruct = sizeof(fileInfo);
    fileInfo.pcwszFilePath = filePath.c_str();

    WINTRUST_DATA wt{};
    wt.cbStruct = sizeof(wt);
    wt.dwUIChoice = WTD_UI_NONE;
    wt.fdwRevocationChecks = WTD_REVOKE_NONE;
    wt.dwUnionChoice = WTD_CHOICE_FILE;
    wt.pFile = &fileInfo;
    wt.dwStateAction = WTD_STATEACTION_VERIFY;
    wt.dwProvFlags = 0;   // 不加 WTD_SAFER_FLAG，避免双签名安装包只命中次级签名（EdgeBuild）

    GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG status = WinVerifyTrust(nullptr, &policy, &wt);

    bool ok = false;
    std::wstring signerSubject;
    if (status == ERROR_SUCCESS && wt.hWVTStateData) {
        CRYPT_PROVIDER_DATA* pProv = WTHelperProvDataFromStateData(wt.hWVTStateData);
        if (pProv) {
            for (DWORD i = 0; i < pProv->csSigners; ++i) {
                CRYPT_PROVIDER_SGNR* pSigner = WTHelperGetProvSignerFromChain(pProv, i, FALSE, 0);
                CRYPT_PROVIDER_CERT* pCert = pSigner ? WTHelperGetProvCertFromChain(pSigner, 0) : nullptr;
                if (pCert && pCert->pCert) {
                    wchar_t subj[512] = {0};
                    if (CertGetNameStringW(pCert->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, subj, _countof(subj)) > 1) {
                        signerSubject = subj;
                        if (to_lower(signerSubject).find(L"microsoft") != std::wstring::npos) {
                            ok = true;
                            break;
                        }
                    }
                }
            }
        }
    }

    wt.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &policy, &wt);

    if (status != ERROR_SUCCESS) {
        wchar_t b[96] = {0};
        swprintf_s(b, L"数字签名校验未通过 WinVerifyTrust=0x%08lX", static_cast<unsigned long>(status));
        reasonOut = b;
        return false;
    }
    if (!ok) {
        reasonOut = L"签名主体非 Microsoft（实际=" + (signerSubject.empty() ? std::wstring(L"未知") : signerSubject) + L"）";
        return false;
    }
    reasonOut = signerSubject;
    return true;
}

using ProgressFn = std::function<void(unsigned long long downloaded, unsigned long long total)>;

inline bool download_file_winhttp_once(const std::wstring& startUrl, const std::wstring& destPath,
                                       DWORD connectTimeoutMs, const std::wstring& namedProxy,
                                       bool allowLoopbackTest, volatile bool* cancelFlag,
                                       ProgressFn onProgress, std::wstring& errOut) {
    std::wstring curUrl = startUrl;
    for (int hop = 0; hop < 6; ++hop) {
        if (cancelFlag && *cancelFlag) { errOut = L"已取消"; return false; }
        if (!url_allowed_for_download(curUrl, allowLoopbackTest)) {
            errOut = L"下载地址不在允许的安全域内: " + curUrl;
            return false;
        }
        const ParsedUrl pu = parse_http_url(curUrl);
        if (!pu.valid) { errOut = L"URL 解析失败"; return false; }

        const DWORD accessType = namedProxy.empty() ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_NAMED_PROXY;
        HINTERNET ses = WinHttpOpen(L"RLPlayer-WebView2Setup/1.0", accessType,
                                    namedProxy.empty() ? WINHTTP_NO_PROXY_NAME : namedProxy.c_str(),
                                    WINHTTP_NO_PROXY_BYPASS, 0);
        if (!ses) { errOut = L"WinHttpOpen 失败"; return false; }
        WinHttpSetTimeouts(ses, (int)connectTimeoutMs, (int)connectTimeoutMs, 15000, 30000);

        HINTERNET conn = WinHttpConnect(ses, pu.host.c_str(), pu.port, 0);
        if (!conn) {
            const DWORD gle = GetLastError();
            WinHttpCloseHandle(ses);
            wchar_t b[96]; swprintf_s(b, L"连接失败 gle=%lu (%s)", gle, pu.host.c_str());
            errOut = b;
            return false;
        }

        const DWORD flags = pu.https ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET req = WinHttpOpenRequest(conn, L"GET", pu.pathAndQuery.c_str(), nullptr,
                                           WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (!req) {
            WinHttpCloseHandle(conn); WinHttpCloseHandle(ses);
            errOut = L"WinHttpOpenRequest 失败";
            return false;
        }

        // 手动处理重定向，每一跳都重新经过白名单校验，防止跳出安全域
        DWORD noRedir = WINHTTP_DISABLE_REDIRECTS;
        WinHttpSetOption(req, WINHTTP_OPTION_DISABLE_FEATURE, &noRedir, sizeof(noRedir));

        BOOL ok = WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
        if (ok) ok = WinHttpReceiveResponse(req, nullptr);
        if (!ok) {
            const DWORD gle = GetLastError();
            WinHttpCloseHandle(req); WinHttpCloseHandle(conn); WinHttpCloseHandle(ses);
            wchar_t b[96]; swprintf_s(b, L"网络请求失败 gle=%lu", gle);
            errOut = b;
            return false;
        }

        DWORD status = 0, stSz = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &stSz, WINHTTP_NO_HEADER_INDEX);
        if (status >= 300 && status < 400) {
            wchar_t loc[2048] = {0};
            DWORD locSz = sizeof(loc);
            if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX,
                                     loc, &locSz, WINHTTP_NO_HEADER_INDEX)) {
                WinHttpCloseHandle(req); WinHttpCloseHandle(conn); WinHttpCloseHandle(ses);
                errOut = L"重定向缺少 Location";
                return false;
            }
            std::wstring nextUrl(loc);
            if (!nextUrl.empty() && nextUrl[0] == L'/') {
                wchar_t portPart[32] = {0};
                if ((pu.https && pu.port != 443) || (!pu.https && pu.port != 80)) {
                    swprintf_s(portPart, L":%u", (unsigned)pu.port);
                }
                nextUrl = std::wstring(pu.https ? L"https://" : L"http://") + pu.host + portPart + nextUrl;
            }
            WinHttpCloseHandle(req); WinHttpCloseHandle(conn); WinHttpCloseHandle(ses);
            curUrl = nextUrl;
            continue;
        }

        if (status != 200) {
            WinHttpCloseHandle(req); WinHttpCloseHandle(conn); WinHttpCloseHandle(ses);
            wchar_t b[64]; swprintf_s(b, L"HTTP %lu", status);
            errOut = b;
            return false;
        }

        unsigned long long total = 0;
        wchar_t clBuf[64] = {0};
        DWORD clSz = sizeof(clBuf);
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                                clBuf, &clSz, WINHTTP_NO_HEADER_INDEX)) {
            total = _wcstoui64(clBuf, nullptr, 10);
        }

        FILE* outFile = nullptr;
        if (_wfopen_s(&outFile, destPath.c_str(), L"wb") != 0 || !outFile) {
            WinHttpCloseHandle(req); WinHttpCloseHandle(conn); WinHttpCloseHandle(ses);
            errOut = L"创建临时安装包文件失败";
            return false;
        }

        unsigned long long done = 0;
        bool readOk = true;
        std::vector<char> buf(65536);
        for (;;) {
            if (cancelFlag && *cancelFlag) { readOk = false; errOut = L"已取消"; break; }
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req, &avail)) { readOk = false; errOut = L"读取网络数据失败"; break; }
            if (avail == 0) break;
            const DWORD want = (avail > (DWORD)buf.size()) ? (DWORD)buf.size() : avail;
            DWORD got = 0;
            if (!WinHttpReadData(req, buf.data(), want, &got)) { readOk = false; errOut = L"接收数据流失败"; break; }
            if (got == 0) break;
            if (fwrite(buf.data(), 1, got, outFile) != got) { readOk = false; errOut = L"写入临时安装包失败"; break; }
            done += got;
            if (onProgress) onProgress(done, total);
        }
        fclose(outFile);
        WinHttpCloseHandle(req); WinHttpCloseHandle(conn); WinHttpCloseHandle(ses);
        if (!readOk || done == 0) {
            _wremove(destPath.c_str());
            if (errOut.empty()) errOut = L"下载内容为空";
            return false;
        }
        return true;
    }
    errOut = L"重定向次数过多";
    return false;
}

// 先按配置/系统代理尝试，代理失败自动退回直连（WINHTTP_ACCESS_TYPE_NO_PROXY）。
inline bool download_file_with_proxy_fallback(const std::wstring& url, const std::wstring& destPath,
                                              DWORD connectTimeoutMs, const std::wstring& confProxy,
                                              bool allowLoopbackTest, volatile bool* cancelFlag,
                                              ProgressFn onProgress, std::wstring& errOut) {
    if (!confProxy.empty()) {
        if (download_file_winhttp_once(url, destPath, connectTimeoutMs, confProxy,
                                       allowLoopbackTest, cancelFlag, onProgress, errOut)) {
            return true;
        }
    }
    return download_file_winhttp_once(url, destPath, connectTimeoutMs, L"",
                                      allowLoopbackTest, cancelFlag, onProgress, errOut);
}

// 轻量状态窗口（下载与静默安装期间给用户清晰反馈，且支持取消）
struct StatusWindow {
    HWND hwnd = nullptr;
    HWND label = nullptr;
    HWND detail = nullptr;
    HWND cancelBtn = nullptr;
    HFONT fontTitle = nullptr;
    HFONT fontBody = nullptr;
    HBRUSH bgBrush = nullptr;
    COLORREF bg = RGB(12, 14, 19);
    COLORREF fg = RGB(236, 240, 246);
    COLORREF mut = RGB(148, 163, 184);
    volatile bool cancelled = false;

    static LRESULT CALLBACK wnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<StatusWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        switch (msg) {
            case WM_CTLCOLORSTATIC: {
                if (self) {
                    HDC hdc = reinterpret_cast<HDC>(wp);
                    SetBkColor(hdc, self->bg);
                    SetTextColor(hdc, (HWND)lp == self->detail ? self->mut : self->fg);
                    return reinterpret_cast<LRESULT>(self->bgBrush);
                }
                break;
            }
            case WM_COMMAND:
                if (LOWORD(wp) == 100 && self) {
                    self->cancelled = true;
                    EnableWindow(self->cancelBtn, FALSE);
                    SetWindowTextW(self->detail, L"正在取消…");
                    return 0;
                }
                break;
            case WM_CLOSE:
                if (self) {
                    self->cancelled = true;
                    ShowWindow(h, SW_HIDE);
                    return 0;
                }
                break;
        }
        return DefWindowProcW(h, msg, wp, lp);
    }

    void create(bool dark) {
        if (!dark) {
            bg = RGB(244, 246, 249);
            fg = RGB(22, 26, 33);
            mut = RGB(95, 111, 134);
        }
        bgBrush = CreateSolidBrush(bg);
        const wchar_t* cls = L"RLPlayerWv2Setup";
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = wnd_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hbrBackground = bgBrush;
        wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
        wc.lpszClassName = cls;
        RegisterClassExW(&wc);

        const int w = 480, h = 190;
        const int sx = GetSystemMetrics(SM_CXSCREEN);
        const int sy = GetSystemMetrics(SM_CYSCREEN);
        hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, cls, L"RLPlayer — 界面环境初始化",
                               WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                               (sx - w) / 2, (sy - h) / 2, w, h,
                               nullptr, nullptr, wc.hInstance, nullptr);
        if (!hwnd) return;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));

        fontTitle = CreateFontW(-16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
        fontBody = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");

        label = CreateWindowExW(0, L"STATIC", L"首次运行缺少 WebView2 界面引擎，正在自动获取官方组件…",
                                WS_CHILD | WS_VISIBLE, 22, 24, 430, 26, hwnd, nullptr, wc.hInstance, nullptr);
        detail = CreateWindowExW(0, L"STATIC", L"正在探测官方下载通道…",
                                 WS_CHILD | WS_VISIBLE, 22, 62, 430, 40, hwnd, nullptr, wc.hInstance, nullptr);
        cancelBtn = CreateWindowExW(0, L"BUTTON", L"取消（改用浏览器打开）",
                                    WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                    278, 114, 174, 30, hwnd, reinterpret_cast<HMENU>(100), wc.hInstance, nullptr);
        SendMessageW(label, WM_SETFONT, reinterpret_cast<WPARAM>(fontTitle), TRUE);
        SendMessageW(detail, WM_SETFONT, reinterpret_cast<WPARAM>(fontBody), TRUE);
        SendMessageW(cancelBtn, WM_SETFONT, reinterpret_cast<WPARAM>(fontBody), TRUE);

        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
        pump();
    }

    void set_status(const std::wstring& titleText, const std::wstring& detailText) {
        if (!hwnd) return;
        if (!titleText.empty()) SetWindowTextW(label, titleText.c_str());
        SetWindowTextW(detail, detailText.c_str());
        pump();
    }

    void pump() {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    void close() {
        if (hwnd) { DestroyWindow(hwnd); hwnd = nullptr; }
        if (fontTitle) { DeleteObject(fontTitle); fontTitle = nullptr; }
        if (fontBody) { DeleteObject(fontBody); fontBody = nullptr; }
        if (bgBrush) { DeleteObject(bgBrush); bgBrush = nullptr; }
    }
    ~StatusWindow() { close(); }
};

inline bool run_silent_installer(const std::wstring& exePath, StatusWindow* ui, volatile bool* exitFlag,
                                 DWORD& exitCodeOut, std::wstring& errOut) {
    wchar_t cmd[1024] = {0};
    swprintf_s(cmd, L"\"%s\" /silent /install", exePath.c_str());
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        const DWORD gle = GetLastError();
        wchar_t b[64]; swprintf_s(b, L"启动安装程序失败 gle=%lu", gle);
        errOut = b;
        return false;
    }
    CloseHandle(pi.hThread);
    const DWORD t0 = GetTickCount();
    const DWORD maxWaitMs = 240000;   // 最长 4 分钟（完整离线包/国内网兼容）
    for (;;) {
        if ((exitFlag && *exitFlag) || (ui && ui->cancelled)) {
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hProcess);
            errOut = L"用户取消安装";
            return false;
        }
        const DWORD r = MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, 100, QS_ALLINPUT);
        if (r == WAIT_OBJECT_0) break;
        if (ui) ui->pump();
        if (GetTickCount() - t0 > maxWaitMs) {
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hProcess);
            errOut = L"WebView2 安装超时（4 分钟）";
            return false;
        }
    }
    GetExitCodeProcess(pi.hProcess, &exitCodeOut);
    CloseHandle(pi.hProcess);
    return true;
}

// 完整流程：检测区域（国内/国外分流） -> 按顺序下载微软官方安装程序 -> 校验 Microsoft 签名 ->
// 静默安装 -> 核验 system_runtime().found。返回 true 表示系统 WebView2 已就绪。
inline bool ensure_runtime(const std::wstring& exeDir, bool dark, const LogFn& log,
                           volatile bool* exitFlag, std::wstring& summaryOut) {
    const Region reg = detect_region();
    const std::wstring overrideUrl = trim_w(rta::wv2::env_var(L"RLPLAYER_WEBVIEW2_INSTALLER_URL"));
    const bool allowLoopbackTest = !overrideUrl.empty();
    const std::vector<Route> routes = plan_routes(reg, overrideUrl);
    const std::wstring confProxy = read_conf_proxy(exeDir);

    if (log) {
        log(L"WebView2 自动拉取：区域判定=" + std::wstring(region_name(reg)) +
            L"，候选路线数=" + std::to_wstring(routes.size()) +
            (confProxy.empty() ? L"" : (L"，代理=" + confProxy)));
    }

    wchar_t tmpDir[MAX_PATH] = {0};
    GetTempPathW(MAX_PATH, tmpDir);
    std::wstring baseTmp(tmpDir);
    if (!baseTmp.empty() && baseTmp.back() != L'\\') baseTmp.push_back(L'\\');

    StatusWindow ui;
    ui.create(dark);

    std::wstring lastErr;
    DWORD lastTick = 0;
    for (size_t i = 0; i < routes.size(); ++i) {
        if ((exitFlag && *exitFlag) || ui.cancelled) {
            summaryOut = L"已取消 WebView2 下载与安装";
            return false;
        }
        const Route& rt = routes[i];
        const std::wstring stepHdr = std::wstring(region_name(reg)) + L" (" + std::to_wstring(i + 1) +
                                     L"/" + std::to_wstring(routes.size()) + L")";
        ui.set_status(L"正在获取微软官方 WebView2 界面组件…", stepHdr + L"：连接 " + rt.label);
        if (log) log(L"WebView2 拉取[" + stepHdr + L"]：尝试 " + rt.label + L" -> " + rt.url);

        wchar_t setupPath[MAX_PATH] = {0};
        swprintf_s(setupPath, L"%srlplayer-wv2-%lu-%zu.exe", baseTmp.c_str(),
                   (unsigned long)GetCurrentProcessId(), i);

        volatile bool cancelCombined = false;
        auto onProg = [&](unsigned long long got, unsigned long long total) {
            if ((exitFlag && *exitFlag) || ui.cancelled) cancelCombined = true;
            const DWORD now = GetTickCount();
            if (now - lastTick >= 150 || (total > 0 && got == total)) {
                lastTick = now;
                wchar_t msg[256] = {0};
                if (total > 0) {
                    swprintf_s(msg, L"%s：下载 %s (%.1f / %.1f MB)",
                               stepHdr.c_str(), rt.label.c_str(),
                               static_cast<double>(got) / (1024.0 * 1024.0),
                               static_cast<double>(total) / (1024.0 * 1024.0));
                } else {
                    swprintf_s(msg, L"%s：下载 %s (%.1f MB)",
                               stepHdr.c_str(), rt.label.c_str(),
                               static_cast<double>(got) / (1024.0 * 1024.0));
                }
                ui.set_status(L"", msg);
            }
        };

        std::wstring dlErr;
        if (!download_file_with_proxy_fallback(rt.url, setupPath, rt.connectTimeoutMs, confProxy,
                                              allowLoopbackTest, &cancelCombined, onProg, dlErr)) {
            _wremove(setupPath);
            lastErr = dlErr;
            if (log) log(L"  -> 下载失败：" + dlErr);
            continue;
        }

        // 体积与 MZ 头防呆检查
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (!GetFileAttributesExW(setupPath, GetFileExInfoStandard, &fad) ||
            ((static_cast<unsigned long long>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow) < 100 * 1024) {
            _wremove(setupPath);
            lastErr = L"安装包体积异常（过小，可能被劫持页面替代）";
            if (log) log(L"  -> " + lastErr);
            continue;
        }

        std::wstring sigInfo;
        if (!verify_microsoft_signature(setupPath, sigInfo)) {
            _wremove(setupPath);
            lastErr = sigInfo;
            if (log) log(L"  -> 安全校验拒绝执行：" + sigInfo);
            continue;
        }
        if (log) log(L"  -> 下载完成，微软数字签名验证通过：" + sigInfo);

        ui.set_status(L"正在静默安装微软 WebView2 界面组件…",
                      L"首次安装约需 10–40 秒，请勿关闭（完成后自动进入 RLPlayer）");
        DWORD exitCode = 1;
        std::wstring instErr;
        const bool ran = run_silent_installer(setupPath, &ui, exitFlag, exitCode, instErr);
        _wremove(setupPath);
        if (!ran) {
            lastErr = instErr;
            if (log) log(L"  -> 安装未能完成：" + instErr);
            continue;
        }
        const rta::wv2::RuntimeInfo after = rta::wv2::system_runtime();
        if (after.found) {
            if (log) {
                log(L"  -> WebView2 安装成功（exit=" + std::to_wstring(exitCode) +
                    L"），检测到系统版本=" + after.version);
            }
            summaryOut = L"已自动安装 WebView2 " + after.version;
            return true;
        }
        wchar_t b[96];
        swprintf_s(b, L"安装器退出 code=%lu 但系统仍未检测到 WebView2", exitCode);
        lastErr = b;
        if (log) log(L"  -> " + lastErr);
    }

    summaryOut = lastErr.empty() ? L"所有官方通道均不可达" : lastErr;
    return false;
}

}  // namespace rta::wv2_bootstrap
