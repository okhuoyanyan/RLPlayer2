// SPDX-License-Identifier: GPL-3.0-or-later
#define RLPLAYER_CLOUD_WEB_TEST 1
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "platform/cloud_official_window.h"
#include <iostream>

namespace official = rta::platform::cloud_official;
namespace policy = rta::platform::cloud_import;

struct LinkInput {
    bool busy = false, requested = false;
    HRESULT result = E_PENDING;
};

static void requestFixtureLink(ICoreWebView2* view, const std::shared_ptr<LinkInput>& request) {
    using Microsoft::WRL::Callback;
    using Microsoft::WRL::ComPtr;
    request->busy = true;
    ComPtr<ICoreWebView2> browser(view);
    auto probe = Callback<ICoreWebView2ExecuteScriptCompletedHandler>([browser, request](HRESULT hr, LPCWSTR value) {
        request->busy = false;
        if (FAILED(hr) || !value || std::wstring_view(value) != L"true") return S_OK;
        request->requested = true;
        auto activated = Callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(
            [request](HRESULT result, LPCWSTR) { request->result = result; return S_OK; });
        // Activate the rendered fixture anchor with browser user activation.
        // Native pointer delivery depends on which desktop is in the foreground.
        request->result = browser->CallDevToolsProtocolMethod(L"Runtime.evaluate",
            LR"json({"expression":"document.elementFromPoint(72,55).closest('a').click()","userGesture":true})json",
            activated.Get());
        return S_OK;
    });
    if (FAILED(view->ExecuteScript(
            L"document.elementFromPoint(72,55)?.closest('a[href=\"/download\"]')?.tagName === 'A'", probe.Get())))
        request->busy = false;
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring_view(argv[1]) == L"--pure") {
        if (!policy::allowedHost(policy::sites[0], L"i.xunlei.com") ||
            !policy::allowedHost(policy::sites[1], L"account.uc.cn") ||
            !policy::allowedHost(policy::sites[2], L"mail.10086.cn") ||
            policy::allowedHost(policy::sites[0], L"xunlei.com.evil.example") ||
            policy::allowedHost(policy::sites[1], L"notquark.cn") ||
            official::httpsHost(L"https://xunlei.com@evil.example/").size() ||
            !official::httpsHost(L"http://pan.xunlei.com/").empty() ||
            !policy::audioExtension(L"song.mp3.exe").empty() ||
            !policy::audioExtension(L"folder.zip").empty() ||
            policy::safeName(L"../CON:track.FLAC", L"unique") != L"unique-.._CON_track.flac" ||
            policy::completeSize(100, 99, 99) || policy::completeSize(100, 100, 99) ||
            !policy::completeSize(-1, 100, 100) || !policy::completeSize(100, 100, 100) ||
            official::webViewExpectedBytes(0) != -1 || official::webViewExpectedBytes(-1) != -1 ||
            official::webViewExpectedBytes(-2) != -2 || official::webViewExpectedBytes(100) != 100 ||
            !policy::completeSize(official::webViewExpectedBytes(0), 100, 100) ||
            policy::completeSize(official::webViewExpectedBytes(0), 100, 99) ||
            policy::completeSize(official::webViewExpectedBytes(0), 0, 0) ||
            policy::completeSize(0, 100, 100) ||
            policy::completeSize(-1, 100, 99) || policy::completeSize(-1, 0, 0) ||
            policy::completeSize(0, 0, 0) || policy::completeSize(100, 0, 0) ||
            policy::completeSize(-2, 100, 100) ||
            policy::audioHeader(L".flac", "<html>") || !policy::audioHeader(L".flac", "fLaC"))
            return 1;
        return 0;
    }
    if (argc != 5 && argc != 6) return 2;
    const std::wstring origin = L"http://127.0.0.1:" + std::to_wstring(_wtoi(argv[1]));
    const int backend = _wtoi(argv[2]);
    const std::wstring expected = argv[4];
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 3;
    if (!official::open(nullptr, argv[3], policy::sites[0], backend, origin)) {
        CoUninitialize();
        return 4;
    }
    auto window = official::windows.begin()->second;
    UINT32 browserPid = 0;
    HANDLE browser = nullptr;
    if (SUCCEEDED(window->view->get_BrowserProcessId(&browserPid)) && browserPid)
        browser = OpenProcess(SYNCHRONIZE, FALSE, browserPid);
    const auto end = GetTickCount64() + 20000;
    int result = 5;
    bool requested = false;
    HRESULT requestResult = E_PENDING;
    const bool testLink = argc == 6 && std::wstring_view(argv[5]) == L"--click-link";
    auto link = std::make_shared<LinkInput>();
    ULONGLONG nextProbe = 0;
    while (window->hwnd && GetTickCount64() < end) {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (testLink) {
            requested = link->requested;
            requestResult = link->result;
            if (!requested && !link->busy && window->fixtureReady && GetTickCount64() >= nextProbe) {
                nextProbe = GetTickCount64() + 150;
                requestFixtureLink(window->view.Get(), link);
            }
        } else if (!requested && window->fixtureReady) {
            // Fixture-only native navigation to a same-origin attachment. Chromium
            // decides whether it is a download and raises the normal SDK events.
            // Posting a pointer message to a background HWND did not prove a link was hit.
            requestResult = window->view->Navigate((origin + L"/download").c_str());
            requested = true;
            if (FAILED(requestResult)) break;
        }
        if (window->fixtureNavigationSeen && !window->fixtureReady && !requested) break;
        wchar_t title[260]{};
        GetWindowTextW(window->hwnd, title, static_cast<int>(std::size(title)));
        if (std::wstring_view(title).find(expected) != std::wstring_view::npos) { result = 0; break; }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 25, QS_ALLINPUT);
    }
    if (result != 0) {
        std::cerr << "WebView2 fixture: navigation=" << window->fixtureNavigationSeen
                  << " ready=" << window->fixtureReady << " requested=" << requested
                  << " requestResult=" << requestResult
                  << " starting=" << window->fixtureStarts << " terminal=" << window->fixtureTerminal
                  << " state=" << window->fixtureState << " stageValid=" << window->fixtureStageValid
                  << " lastValidationError=" << window->fixtureValidationError
                  << " expectedBytes=" << window->fixtureExpectedBytes
                  << " receivedBytes=" << window->fixtureReceivedBytes
                  << " outcome=" << rta::wv2::to_utf8(window->fixtureTerminalTitle) << '\n';
        wchar_t current[260]{};
        GetWindowTextW(window->hwnd, current, static_cast<int>(std::size(current)));
        std::cerr << "WebView2 fixture final title=" << rta::wv2::to_utf8(current) << '\n';
    }
    if (window->hwnd) DestroyWindow(window->hwnd);
    window.reset();
    link.reset();
    if (browser) {
        if (!rta::wv2::pump_until(browser, 8000))
            std::cerr << "WebView2 fixture: browser retirement still pending\n";
        CloseHandle(browser);
    }
    CoUninitialize();
    return result;
}
