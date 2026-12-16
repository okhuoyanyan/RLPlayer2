// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "platform/cloud_import.h"
#include "wv2_host.h"
#include <winhttp.h>
#include <wrl.h>
#include <filesystem>
#include <deque>
#include <map>
#include <memory>
#include <iterator>

namespace rta::platform::cloud_official {
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;
using cloud_import::Site;

inline constexpr UINT openMessage = WM_APP + 22;
inline constexpr UINT promptMessage = WM_APP + 23;
inline constexpr wchar_t className[] = L"RLPlayerOfficialCloud";

inline const Site* find(std::wstring_view id) {
    for (const auto& site : cloud_import::sites) if (id == site.id) return &site;
    return nullptr;
}
inline std::wstring httpsHost(const std::wstring& url) {
    URL_COMPONENTSW parsed{};
    parsed.dwStructSize = sizeof(parsed);
    parsed.dwHostNameLength = DWORD(-1);
    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), ICU_REJECT_USERPWD, &parsed) ||
        parsed.nScheme != INTERNET_SCHEME_HTTPS || parsed.nPort != 443 || parsed.dwHostNameLength == 0)
        return {};
    std::wstring host(parsed.lpszHostName, parsed.dwHostNameLength);
    for (auto& c : host) if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
    return host;
}
inline bool samePath(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}
inline bool safeDirectory(const fs::path& directory, bool create) {
    std::error_code error;
    if (create) fs::create_directory(directory, error);
    if (error) return false;
    const DWORD attributes = GetFileAttributesW(directory.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) &&
        !(attributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
        samePath(fs::canonical(directory, error).wstring(), directory.wstring()) && !error;
}
inline INT64 webViewExpectedBytes(INT64 reported) {
    // A completed download without Content-Length may report 0 in WebView2.
    // The size check still rejects empty responses and mismatched file lengths.
    return reported == 0 ? -1 : reported;
}

inline bool confirmedAudio(const fs::path& path, INT64 expected, INT64 received) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION info{};
    wchar_t finalPath[32768]{};
    char bytes[16]{};
    DWORD count = 0;
    const auto finalLength = GetFinalPathNameByHandleW(file, finalPath, static_cast<DWORD>(std::size(finalPath)), FILE_NAME_NORMALIZED);
    const bool ok = finalLength > 4 && finalLength < std::size(finalPath) &&
        samePath(finalPath + 4, path.wstring()) && GetFileInformationByHandle(file, &info) &&
        !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) &&
        info.nNumberOfLinks == 1 && cloud_import::completeSize(expected, received,
            (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow) &&
        ReadFile(file, bytes, sizeof(bytes), &count, nullptr) &&
        cloud_import::audioHeader(cloud_import::audioExtension(path.filename().wstring()), std::string_view(bytes, count));
    CloseHandle(file);
    return ok;
}
inline void removeStagedFile(const fs::path& stage) {
    if (!safeDirectory(stage.parent_path(), false)) return;
    const auto attributes = GetFileAttributesW(stage.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && !(attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)))
        DeleteFileW(stage.c_str());
}

inline bool enqueue(int port, const fs::path& file) {
    if (port <= 0 || port > 65535) return false;
    const auto utf8 = rta::wv2::to_utf8(file.wstring());
    std::string form = "file=";
    const char* hex = "0123456789ABCDEF";
    for (unsigned char c : utf8) {
        form += '%';
        form += hex[c >> 4];
        form += hex[c & 15];
    }
    const HINTERNET session = WinHttpOpen(L"RLPlayer", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
    if (!session) return false;
    WinHttpSetTimeouts(session, 1000, 1000, 1000, 1500);
    const HINTERNET connection = WinHttpConnect(session, L"127.0.0.1", static_cast<INTERNET_PORT>(port), 0);
    const HINTERNET request = connection ? WinHttpOpenRequest(connection, L"POST", L"/api/add",
        nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0) : nullptr;
    bool ok = false;
    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if (request && WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect)) &&
        WinHttpSendRequest(request, L"Content-Type: application/x-www-form-urlencoded\r\n", DWORD(-1),
            form.data(), static_cast<DWORD>(form.size()), static_cast<DWORD>(form.size()), 0) &&
        WinHttpReceiveResponse(request, nullptr)) {
        DWORD status = 0, size = sizeof(status), read = 0;
        char reply[256]{};
        ok = WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
               nullptr, &status, &size, nullptr) && status == 200 &&
            WinHttpReadData(request, reply, sizeof(reply), &read) &&
            std::string_view(reply, read).rfind("{\"ok\":true,", 0) == 0;
    }
    if (request) WinHttpCloseHandle(request);
    if (connection) WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return ok;
}

struct Pending {
    ComPtr<ICoreWebView2DownloadStartingEventArgs> args;
    ComPtr<ICoreWebView2DownloadOperation> download;
    ComPtr<ICoreWebView2Deferral> deferral;
    std::wstring name;
    ~Pending() {
        if (deferral) {
            args->put_Cancel(TRUE);
            deferral->Complete();
        }
    }
};
struct Window {
    const Site* site = nullptr;
    HWND hwnd = nullptr;
    int port = 0;
    fs::path data;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    std::deque<std::unique_ptr<Pending>> prompts;
    std::map<fs::path, ComPtr<ICoreWebView2DownloadOperation>> downloads;
#ifdef RLPLAYER_CLOUD_WEB_TEST
    std::wstring fixtureOrigin;
    bool fixtureConfirm = false;
    bool fixtureNavigationSeen = false;
    bool fixtureReady = false;
    unsigned fixtureStarts = 0;
    unsigned fixtureTerminal = 0;
    int fixtureState = -1;
    bool fixtureStageValid = false;
    DWORD fixtureValidationError = 0;
    INT64 fixtureExpectedBytes = -1;
    INT64 fixtureReceivedBytes = -1;
    std::wstring fixtureTerminalTitle;
#endif
};
inline std::map<std::wstring, std::shared_ptr<Window>> windows;

inline void title(const Window& window, const wchar_t* suffix) {
    if (window.hwnd) SetWindowTextW(window.hwnd, (std::wstring(window.site->label) + L" · " + suffix).c_str());
}

#ifdef RLPLAYER_CLOUD_WEB_TEST
inline void fixtureTerminalTitle(Window& window, const wchar_t* suffix) {
    if (window.fixtureConfirm) window.fixtureTerminalTitle = suffix;
}
#endif
inline bool allowedPage(const Window& window, const std::wstring& url) {
#ifdef RLPLAYER_CLOUD_WEB_TEST
    if (!window.fixtureOrigin.empty())
        return url == window.fixtureOrigin || url.rfind(window.fixtureOrigin + L"/", 0) == 0;
#endif
    return cloud_import::allowedHost(*window.site, httpsHost(url));
}
inline bool downloadUrl(const Window& window, const std::wstring& url) {
#ifdef RLPLAYER_CLOUD_WEB_TEST
    if (!window.fixtureOrigin.empty()) return allowedPage(window, url);
#endif
    if (url.rfind(L"blob:", 0) == 0) return allowedPage(window, url.substr(5));
    const auto host = httpsHost(url);
    return !host.empty() && host.find(L'.') != host.npos && host.find_first_not_of(L"0123456789.") != host.npos &&
        !cloud_import::underDomain(host, L"localhost");
}

inline void promptDownload(const std::shared_ptr<Window>& window) {
    if (window->prompts.empty()) return;
    auto request = std::move(window->prompts.front());
    window->prompts.pop_front();
    const auto message = L"下载完成后将把此音频加入播放队列。\n\n" + request->name;
    bool accepted = false;
#ifdef RLPLAYER_CLOUD_WEB_TEST
    accepted = window->fixtureConfirm;
#endif
    accepted = accepted || MessageBoxW(window->hwnd, message.c_str(), L"保存并加入播放队列",
        MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) == IDOK;
    if (!accepted || !window->hwnd) return;
    const auto output = window->data / L"cloud-import" / window->site->id;
    const auto incoming = output / L"incoming";
    if (!safeDirectory(window->data, true) || !safeDirectory(output.parent_path(), true) ||
        !safeDirectory(output, true) || !safeDirectory(incoming, true)) {
        title(*window, L"导入目录不可用");
        return;
    }
    GUID guid{};
    wchar_t id[40]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, id, static_cast<int>(std::size(id)))) return;
    const auto name = cloud_import::safeName(request->name, std::wstring(id + 1, 36));
    if (name.empty()) return;
    const auto stage = incoming / name;
    const auto final = output / name;
    if (!stage.is_absolute() || stage.wstring().size() >= 32767) return;
    auto token = std::make_shared<EventRegistrationToken>();
    auto changed = Callback<ICoreWebView2StateChangedEventHandler>(
        [weak = std::weak_ptr<Window>(window), stage, final, token](ICoreWebView2DownloadOperation* download, IUnknown*) {
            COREWEBVIEW2_DOWNLOAD_STATE state{};
            if (FAILED(download->get_State(&state)) || state == COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS) return S_OK;
            download->remove_StateChanged(*token);
            auto owner = weak.lock();
            if (!owner || !owner->hwnd) return S_OK;
#ifdef RLPLAYER_CLOUD_WEB_TEST
            if (owner->fixtureConfirm) ++owner->fixtureTerminal;
#endif
            owner->downloads.erase(stage);
            LPWSTR raw = nullptr;
            INT64 total = -1, received = -1;
            const bool valid = state == COREWEBVIEW2_DOWNLOAD_STATE_COMPLETED &&
                SUCCEEDED(download->get_ResultFilePath(&raw)) && raw && samePath(raw, stage.wstring()) &&
                SUCCEEDED(download->get_TotalBytesToReceive(&total)) &&
                SUCCEEDED(download->get_BytesReceived(&received)) &&
                confirmedAudio(stage, webViewExpectedBytes(total), received);
#ifdef RLPLAYER_CLOUD_WEB_TEST
            if (owner->fixtureConfirm) {
                owner->fixtureValidationError = valid ? ERROR_SUCCESS : GetLastError();
                owner->fixtureState = static_cast<int>(state);
                owner->fixtureExpectedBytes = total;
                owner->fixtureReceivedBytes = received;
                owner->fixtureStageValid = valid;
            }
#endif
            CoTaskMemFree(raw);
            if (!valid || !safeDirectory(stage.parent_path(), false) || !safeDirectory(final.parent_path(), false) ||
                !MoveFileExW(stage.c_str(), final.c_str(), MOVEFILE_WRITE_THROUGH) ||
                !confirmedAudio(final, webViewExpectedBytes(total), received)) {
                if (state == COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED) download->Cancel();
                removeStagedFile(stage);
#ifdef RLPLAYER_CLOUD_WEB_TEST
                fixtureTerminalTitle(*owner, valid ? L"无法保存音频" : L"下载未完成或文件不是受支持的音频");
#endif
                if (valid) title(*owner, L"无法保存音频");
                else title(*owner, L"下载未完成或文件不是受支持的音频");
                return S_OK;
            }
#ifdef RLPLAYER_CLOUD_WEB_TEST
            const auto outcome = enqueue(owner->port, final) ? L"已加入播放队列" : L"已保存音频，暂时无法加入队列";
            fixtureTerminalTitle(*owner, outcome);
            title(*owner, outcome);
#else
            title(*owner, enqueue(owner->port, final) ? L"已加入播放队列" : L"已保存音频，暂时无法加入队列");
#endif
            return S_OK;
        });
    if (FAILED(request->args->put_ResultFilePath(stage.c_str())) ||
        !changed || FAILED(request->download->add_StateChanged(changed.Get(), token.get()))) {
        title(*window, L"下载无法导入");
        return;
    }
    window->downloads.emplace(stage, request->download);
    request->deferral->Complete();
    request->deferral.Reset();
    title(*window, L"正在下载音频");
}

inline bool configure(const std::shared_ptr<Window>& window, ICoreWebView2* view) {
    ComPtr<ICoreWebView2Settings> settings;
    ComPtr<ICoreWebView2_4> web;
    if (FAILED(view->get_Settings(&settings)) || FAILED(settings->put_IsWebMessageEnabled(FALSE)) ||
        FAILED(settings->put_AreHostObjectsAllowed(FALSE)) ||
        FAILED(view->QueryInterface(IID_PPV_ARGS(&web)))) return false;
    ComPtr<ICoreWebView2Settings4> profiles;
    if (SUCCEEDED(settings.As(&profiles))) {
        profiles->put_IsPasswordAutosaveEnabled(FALSE);
        profiles->put_IsGeneralAutofillEnabled(FALSE);
    }
    const auto weak = std::weak_ptr<Window>(window);
    auto navigation = Callback<ICoreWebView2NavigationStartingEventHandler>(
        [weak](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) {
            auto owner = weak.lock();
            LPWSTR uri = nullptr;
            const bool permitted = owner && SUCCEEDED(args->get_Uri(&uri)) && uri && allowedPage(*owner, uri);
            CoTaskMemFree(uri);
            if (!permitted) {
                args->put_Cancel(TRUE);
                if (owner) title(*owner, L"网页跳转不可用，可通过厂商浏览器或客户端完成下载");
            }
            return S_OK;
        });
    auto popup = Callback<ICoreWebView2NewWindowRequestedEventHandler>(
        [weak](ICoreWebView2* sender, ICoreWebView2NewWindowRequestedEventArgs* args) {
            args->put_Handled(TRUE);
            auto owner = weak.lock();
            LPWSTR uri = nullptr;
            if (owner && SUCCEEDED(args->get_Uri(&uri)) && uri && allowedPage(*owner, uri)) sender->Navigate(uri);
            CoTaskMemFree(uri);
            return S_OK;
        });
    auto start = Callback<ICoreWebView2DownloadStartingEventHandler>(
        [weak](ICoreWebView2* sender, ICoreWebView2DownloadStartingEventArgs* args) {
            auto owner = weak.lock();
            args->put_Handled(TRUE);
            if (!owner || owner->prompts.size() >= 4) { args->put_Cancel(TRUE); return S_OK; }
#ifdef RLPLAYER_CLOUD_WEB_TEST
            if (owner->fixtureConfirm) ++owner->fixtureStarts;
#endif
            auto request = std::make_unique<Pending>();
            request->args = args;
            LPWSTR path = nullptr, page = nullptr, url = nullptr;
            const bool source = SUCCEEDED(sender->get_Source(&page)) && page && allowedPage(*owner, page) &&
                SUCCEEDED(args->get_DownloadOperation(&request->download)) &&
                SUCCEEDED(request->download->get_Uri(&url)) && url && downloadUrl(*owner, url);
            if (SUCCEEDED(args->get_ResultFilePath(&path)) && path)
                request->name = fs::path(path).filename().wstring();
            CoTaskMemFree(path); CoTaskMemFree(page); CoTaskMemFree(url);
            if (!source || cloud_import::audioExtension(request->name).empty() ||
                FAILED(args->GetDeferral(&request->deferral))) {
                title(*owner, L"仅可导入官网提供的音频文件，可在厂商客户端处理其他文件");
                args->put_Cancel(TRUE);
                return S_OK;
            }
            owner->prompts.push_back(std::move(request));
            PostMessageW(owner->hwnd, promptMessage, 0, 0);
            return S_OK;
        });
    EventRegistrationToken navToken{}, popupToken{}, downloadToken{};
#ifdef RLPLAYER_CLOUD_WEB_TEST
    if (window->fixtureConfirm) {
        auto status = Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [weak](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) {
                if (auto owner = weak.lock()) {
                    BOOL success = FALSE;
                    owner->fixtureNavigationSeen = true;
                    owner->fixtureReady = SUCCEEDED(args->get_IsSuccess(&success)) && success;
                }
                return S_OK;
            });
        EventRegistrationToken readyToken{};
        if (!status || FAILED(view->add_NavigationCompleted(status.Get(), &readyToken))) return false;
    }
#endif
    return navigation && popup && start && SUCCEEDED(view->add_NavigationStarting(navigation.Get(), &navToken)) &&
        SUCCEEDED(view->add_NewWindowRequested(popup.Get(), &popupToken)) &&
        SUCCEEDED(web->add_DownloadStarting(start.Get(), &downloadToken));
}

inline LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        const auto cs = reinterpret_cast<const CREATESTRUCTW*>(lp);
        auto state = static_cast<Window*>(cs->lpCreateParams);
        state->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    }
    auto state = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (state) {
        if (msg == WM_SIZE && state->controller) rta::wv2::resize(state->controller.Get(), hwnd);
        if (msg == promptMessage) {
            const auto found = windows.find(state->site->id);
            if (found != windows.end()) {
                auto owner = found->second;
                promptDownload(owner);
            }
            return 0;
        }
        if (msg == WM_NCDESTROY) {
            state->hwnd = nullptr;
            state->prompts.clear();
            for (const auto& active : state->downloads) active.second->Cancel();
            if (state->controller) state->controller->Close();
            for (const auto& active : state->downloads) {
                removeStagedFile(active.first);
                removeStagedFile(active.first.wstring() + L".crdownload");
            }
            state->downloads.clear();
            state->view.Reset();
            state->controller.Reset();
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            windows.erase(state->site->id);
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

inline bool open(HWND owner, const fs::path& install, const Site& site, int port
#ifdef RLPLAYER_CLOUD_WEB_TEST
                 , const std::wstring& fixtureOrigin = {}
#endif
                 ) {
    if (!install.is_absolute() || !safeDirectory(install, false)) return false;
    // The loader can override scoped settings through environment variables. Never share
    // the player profile or expose a third-party login window to its debugging transport.
    for (const wchar_t* overrideName : {L"WEBVIEW2_USER_DATA_FOLDER", L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS",
                                        L"WEBVIEW2_PIPE_FOR_SCRIPT_DEBUGGER", L"WEBVIEW2_WAIT_FOR_SCRIPT_DEBUGGER"})
        if (GetEnvironmentVariableW(overrideName, nullptr, 0)) return false;
    const auto found = windows.find(site.id);
    if (found != windows.end()) {
        ShowWindow(found->second->hwnd, SW_RESTORE);
        SetForegroundWindow(found->second->hwnd);
        return true;
    }
    auto window = std::make_shared<Window>();
    window->site = &site;
    window->port = port;
    window->data = install / L"data";
    const auto profiles = window->data / L"cloud-web-profile";
    std::wstring profileName = site.id;
    DWORD windowStyle = WS_EX_APPWINDOW;
#ifdef RLPLAYER_CLOUD_WEB_TEST
    if (!fixtureOrigin.empty()) {
        profileName += L"-fixture-" + std::to_wstring(GetCurrentProcessId());
        windowStyle = WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    }
#endif
    const auto profile = profiles / profileName;
    if (!safeDirectory(window->data, true) || !safeDirectory(profiles, true) || !safeDirectory(profile, true)) return false;
    WNDCLASSW type{};
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = className;
    type.lpfnWndProc = windowProc;
    type.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW
    type.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    const HWND hwnd = CreateWindowExW(windowStyle, className, site.label, WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 1050, 760, owner, nullptr, type.hInstance, window.get());
    if (!hwnd) return false;
    windows.emplace(site.id, window);
    std::wstring url = site.url;
    bool isolatedFixture = false;
#ifdef RLPLAYER_CLOUD_WEB_TEST
    window->fixtureOrigin = fixtureOrigin;
    window->fixtureConfirm = !fixtureOrigin.empty();
    isolatedFixture = window->fixtureConfirm;
    if (!fixtureOrigin.empty()) url = fixtureOrigin + L"/";
#endif
    std::string error;
    ICoreWebView2Controller* controller = nullptr;
    ICoreWebView2* view = nullptr;
    const bool created = rta::wv2::create(hwnd, profile.wstring(), url, &controller, &view, error,
        nullptr, 0, nullptr, L"", {L"", [window](ICoreWebView2* web) { return configure(window, web); }, false, isolatedFixture});
    if (!created || !window->hwnd) {
        if (controller) { controller->Close(); controller->Release(); }
        if (view) view->Release();
        if (window->hwnd) DestroyWindow(hwnd);
        return false;
    }
    window->controller.Attach(controller);
    window->view.Attach(view);
    title(*window, L"官网下载");
    ShowWindow(hwnd, isolatedFixture ? SW_SHOWNOACTIVATE : SW_SHOWNORMAL);
    if (isolatedFixture)
        SetWindowPos(hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    return true;
}
} // namespace rta::platform::cloud_official
