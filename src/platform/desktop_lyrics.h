// SPDX-License-Identifier: GPL-3.0-or-later
// desktop_lyrics.h — 悬浮透明桌面歌词窗（Win32 Layered Window + GDI+）
//
// 设计原则：
//   - 与主窗口解耦：即使主窗口最小化/隐藏到托盘，后台 180ms 环回轮询 /api/status
//     仍可独立刷新歌词行、响应播放/暂停/切歌/红心/显隐翻译/锁定穿透。
//   - 锁定态采用 WS_EX_TRANSPARENT 鼠标穿透，同时在解锁图标小区域内按光标命中
//     临时放行点击，既不遮挡底层窗口，也不会让用户锁死后找不到解锁点。
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <gdiplus.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "net/json.h"

namespace rta::platform {

namespace dlyr_detail {

inline std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

inline std::string url_encode_utf8(const std::string& s) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back((char)c);
        } else {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0x0F]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

inline std::string loopback_http(int port, const wchar_t* method, const std::wstring& path) {
    if (port <= 0) return {};
    HINTERNET hSess = WinHttpOpen(L"RLPlayer-DesktopLyrics/1.0",
                                  WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
    if (!hSess) return {};
    WinHttpSetTimeouts(hSess, 600, 600, 600, 1200);
    HINTERNET hConn = WinHttpConnect(hSess, L"127.0.0.1", (INTERNET_PORT)port, 0);
    if (!hConn) { WinHttpCloseHandle(hSess); return {}; }
    HINTERNET hReq = WinHttpOpenRequest(hConn, method, path.c_str(), nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    std::string body;
    if (hReq) {
        const wchar_t* hdr = (wcscmp(method, L"POST") == 0)
            ? L"Content-Type: application/x-www-form-urlencoded\r\n"
            : WINHTTP_NO_ADDITIONAL_HEADERS;
        const DWORD hdrLen = (hdr == WINHTTP_NO_ADDITIONAL_HEADERS) ? 0 : (DWORD)-1L;
        if (WinHttpSendRequest(hReq, hdr, hdrLen, nullptr, 0, 0, 0) &&
            WinHttpReceiveResponse(hReq, nullptr)) {
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                const size_t old = body.size();
                body.resize(old + avail);
                DWORD read = 0;
                if (!WinHttpReadData(hReq, &body[old], avail, &read)) { body.resize(old); break; }
                body.resize(old + read);
                if (body.size() > 1024 * 1024) break;
            }
        }
        WinHttpCloseHandle(hReq);
    }
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);
    return body;
}

struct LrcRow {
    double t = -1.0;
    std::string main;
    std::string tr;
};

inline std::string trim_copy(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') ++a;
    while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
    return s.substr(a, b - a);
}

inline bool is_credit_line(const std::string& s) {
    static const char* const kPrefixes[] = {
        "作词:", "作词：", "作曲:", "作曲：", "词曲:", "词曲：",
        "词:", "词：", "曲:", "曲：", "编曲:", "编曲：",
        "演唱:", "演唱：", "歌手:", "歌手：", "制作:", "制作：",
        "混音:", "混音：", "录音:", "录音：",
        "ti:", "ar:", "al:", "by:"
    };
    for (const char* p : kPrefixes) {
        const size_t n = strlen(p);
        if (s.size() >= n && _strnicmp(s.c_str(), p, n) == 0) return true;
    }
    return false;
}

inline std::vector<LrcRow> parse_lrc(const std::string& raw) {
    std::vector<LrcRow> rows;
    if (raw.empty()) return rows;

    std::vector<std::string> lines;
    {
        std::istringstream iss(raw);
        std::string line;
        while (std::getline(iss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(line);
        }
    }

    int offsetMs = 0;
    for (const auto& l : lines) {
        const std::string tr = trim_copy(l);
        if (tr.size() > 9 && _strnicmp(tr.c_str(), "[offset:", 8) == 0) {
            const size_t rb = tr.find(']');
            if (rb != std::string::npos) offsetMs = atoi(tr.substr(8, rb - 8).c_str());
        }
    }

    bool anyTimed = false;
    for (const auto& l : lines) {
        std::vector<double> stamps;
        size_t pos = 0;
        std::string text;
        while (pos < l.size()) {
            const size_t lb = l.find('[', pos);
            if (lb == std::string::npos) {
                text += l.substr(pos);
                break;
            }
            text += l.substr(pos, lb - pos);
            const size_t rb = l.find(']', lb + 1);
            if (rb == std::string::npos) {
                text += l.substr(lb);
                break;
            }
            const std::string tag = l.substr(lb + 1, rb - lb - 1);
            const size_t colon = tag.find(':');
            if (colon != std::string::npos && colon >= 1 && colon <= 3) {
                bool ok = true;
                for (size_t i = 0; i < colon; ++i)
                    if (tag[i] < '0' || tag[i] > '9') { ok = false; break; }
                const size_t dot = tag.find_first_of(".:", colon + 1);
                const std::string secStr = (dot == std::string::npos)
                    ? tag.substr(colon + 1)
                    : tag.substr(colon + 1, dot - colon - 1);
                if (secStr.empty() || secStr.size() > 2) ok = false;
                for (char c : secStr) if (c < '0' || c > '9') ok = false;
                int ms = 0;
                if (ok && dot != std::string::npos) {
                    const std::string frac = tag.substr(dot + 1);
                    if (frac.empty() || frac.size() > 3) ok = false;
                    for (char c : frac) if (c < '0' || c > '9') ok = false;
                    if (ok) {
                        ms = atoi(frac.c_str());
                        if (frac.size() == 1) ms *= 100;
                        else if (frac.size() == 2) ms *= 10;
                    }
                }
                if (ok) {
                    const int mm = atoi(tag.substr(0, colon).c_str());
                    const int ss = atoi(secStr.c_str());
                    stamps.push_back(std::max(0.0, mm * 60.0 + ss + ms / 1000.0 - offsetMs / 1000.0));
                }
            }
            pos = rb + 1;
        }
        const std::string cleaned = trim_copy(text);
        if (stamps.empty() || cleaned.empty()) continue;
        anyTimed = true;
        std::string mainPart = cleaned, trPart;
        const size_t sep = cleaned.find(" // ");
        if (sep != std::string::npos) {
            mainPart = trim_copy(cleaned.substr(0, sep));
            trPart = trim_copy(cleaned.substr(sep + 4));
        }
        for (double ts : stamps) {
            rows.push_back(LrcRow{ts, mainPart, trPart});
        }
    }

    if (anyTimed) {
        std::stable_sort(rows.begin(), rows.end(),
                         [](const LrcRow& a, const LrcRow& b) { return a.t < b.t; });
        std::vector<LrcRow> merged;
        for (const auto& cur : rows) {
            if (!merged.empty() && std::fabs(cur.t - merged.back().t) < 0.02 &&
                merged.back().tr.empty() && cur.tr.empty() &&
                !cur.main.empty() && cur.main != merged.back().main &&
                !is_credit_line(merged.back().main) && !is_credit_line(cur.main)) {
                merged.back().tr = cur.main;
            } else {
                merged.push_back(cur);
            }
        }
        return merged;
    }

    for (const auto& l : lines) {
        const std::string tr = trim_copy(l);
        if (tr.empty()) continue;
        if (tr.front() == '[' && tr.find(']') != std::string::npos) continue;
        rows.push_back(LrcRow{-1.0, tr, {}});
    }
    return rows;
}

inline std::string base_name_no_ext(const std::string& path) {
    if (path.empty()) return {};
    const size_t slash = path.find_last_of("\\/");
    const std::string base = (slash == std::string::npos) ? path : path.substr(slash + 1);
    const size_t dot = base.rfind('.');
    return (dot == std::string::npos || dot == 0) ? base : base.substr(0, dot);
}

inline void add_round_rect(Gdiplus::GraphicsPath& path, Gdiplus::RectF r, float radius) {
    const float d = std::min(radius * 2.0f, std::min(r.Width, r.Height));
    if (d <= 0.5f) {
        path.AddRectangle(r);
        return;
    }
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

} // namespace dlyr_detail

class DesktopLyricsWindow {
public:
    static constexpr UINT kMsgRefresh = WM_APP + 41;

    ~DesktopLyricsWindow() { destroy(); }

    bool create(HINSTANCE inst, int port, std::function<void(bool)> onVis) {
        if (hwnd_) return true;
        port_ = port;
        onVis_ = std::move(onVis);

        Gdiplus::GdiplusStartupInput gsi;
        if (!gdipToken_) Gdiplus::GdiplusStartup(&gdipToken_, &gsi, nullptr);

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = wnd_proc_thunk;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kClassName;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }

        // 默认摆放在主显示器工作区中下部，贴近任务栏上方
        RECT wa{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        const int monDpi = 96;
        const int w = MulDiv(780, monDpi, 96);
        const int h = MulDiv(126, monDpi, 96);
        const int x = wa.left + ((wa.right - wa.left) - w) / 2;
        const int y = wa.bottom - h - 22;

        hwnd_ = CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
            kClassName, L"RLPlayer Desktop Lyrics",
            WS_POPUP,
            x, y, w, h,
            nullptr, nullptr, inst, this);
        if (!hwnd_) return false;

        // 按真实监视器 DPI 再校准一次（PerMonitorV2 下创建后才拿得到窗口监视器 DPI）
        const UINT d = dpi_of(hwnd_);
        const int dw = MulDiv(780, (int)d, 96);
        const int dh = MulDiv(126, (int)d, 96);
        HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{}; mi.cbSize = sizeof(mi);
        if (mon && GetMonitorInfoW(mon, &mi)) {
            const int dx = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - dw) / 2;
            const int dy = mi.rcWork.bottom - dh - MulDiv(24, (int)d, 96);
            SetWindowPos(hwnd_, HWND_TOPMOST, dx, dy, dw, dh, SWP_NOACTIVATE);
        } else {
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, dw, dh, SWP_NOMOVE | SWP_NOACTIVATE);
        }

        stopWorker_ = false;
        worker_ = std::thread([this]() { worker_loop(); });
        SetTimer(hwnd_, kTimerCursor, 70, nullptr);
        paint();
        return true;
    }

    void destroy() {
        stopWorker_ = true;
        cv_.notify_all();
        if (worker_.joinable()) worker_.join();
        if (hwnd_) {
            KillTimer(hwnd_, kTimerCursor);
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
        if (gdipToken_) {
            Gdiplus::GdiplusShutdown(gdipToken_);
            gdipToken_ = 0;
        }
    }

    void show() {
        if (!hwnd_) return;
        visible_ = true;
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        apply_click_through(locked_);
        paint();
        cv_.notify_all();
        if (onVis_) onVis_(true);
    }

    void hide() {
        if (!hwnd_) return;
        visible_ = false;
        hovered_ = false;
        hoverBtn_ = Btn::None;
        ShowWindow(hwnd_, SW_HIDE);
        cv_.notify_all();
        if (onVis_) onVis_(false);
    }

    void toggle() {
        if (visible_) hide();
        else show();
    }

    void set_locked(bool locked) {
        locked_ = locked;
        hoverBtn_ = Btn::None;
        apply_click_through(locked_);
        paint();
    }

    bool is_visible() const { return visible_.load(); }
    bool is_locked() const { return locked_; }

private:
    static constexpr const wchar_t* kClassName = L"RLPlayerDesktopLyricsWnd";
    static constexpr UINT_PTR kTimerCursor = 77;

    enum class Btn { None = -1, Prev = 0, Play, Next, Fav, Trans, Lock, Close };

    struct PendingCmd {
        std::wstring path;
        bool refreshFav = false;
    };

    HWND hwnd_ = nullptr;
    ULONG_PTR gdipToken_ = 0;
    int port_ = 0;
    std::function<void(bool)> onVis_;

    std::atomic<bool> visible_{false};
    std::atomic<bool> stopWorker_{false};
    bool locked_ = false;
    bool showTrans_ = true;
    bool hovered_ = false;
    bool dragActive_ = false;
    bool clickPassThroughActive_ = false;
    Btn hoverBtn_ = Btn::None;
    POINT dragStartCursor_{};
    POINT dragStartWin_{};
    RECT btnRects_[7]{};

    std::thread worker_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::vector<PendingCmd> cmdQueue_;

    // 共享渲染快照
    bool playing_ = false;
    bool paused_ = false;
    bool favorited_ = false;
    std::string curFile_;
    std::wstring lineMain_ = L"RLPlayer 桌面歌词";
    std::wstring lineSub_  = L"播放一首带歌词的曲目即可实时同步";
    bool hasTimedLyrics_ = false;

    static UINT dpi_of(HWND hwnd) {
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        using Fn = UINT(WINAPI*)(HWND);
        auto fn = u32 ? (Fn)GetProcAddress(u32, "GetDpiForWindow") : nullptr;
        return fn ? fn(hwnd) : 96;
    }

    void apply_click_through(bool transparent) {
        if (!hwnd_ || clickPassThroughActive_ == transparent) return;
        LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
        if (transparent) ex |= WS_EX_TRANSPARENT;
        else ex &= ~WS_EX_TRANSPARENT;
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
        clickPassThroughActive_ = transparent;
    }

    void enqueue_cmd(std::wstring path, bool refreshFav = false) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            cmdQueue_.push_back(PendingCmd{std::move(path), refreshFav});
        }
        cv_.notify_all();
    }

    void worker_loop() {
        std::string cachedFile;
        std::string cachedLrcRaw;
        std::vector<dlyr_detail::LrcRow> cachedRows;
        std::string metaTitle, metaArtist;
        std::set<std::string> favSet;
        ULONGLONG lastFavFetch = 0;

        std::string lastMain, lastSub;
        bool lastPlaying = false, lastPaused = false, lastFav = false, lastHasLyrics = false;

        while (!stopWorker_) {
            std::vector<PendingCmd> cmds;
            {
                std::unique_lock<std::mutex> lk(mu_);
                const int waitMs = visible_ ? 180 : 1200;
                cv_.wait_for(lk, std::chrono::milliseconds(waitMs), [this]() {
                    return stopWorker_.load() || !cmdQueue_.empty();
                });
                cmds.swap(cmdQueue_);
            }
            if (stopWorker_) break;

            bool forceFav = false;
            for (const auto& c : cmds) {
                dlyr_detail::loopback_http(port_, L"POST", c.path);
                if (c.refreshFav) forceFav = true;
            }
            if (!visible_ && cmds.empty()) continue;

            const std::string stBody = dlyr_detail::loopback_http(port_, L"GET", L"/api/status");
            if (stBody.empty()) continue;
            const auto st = rta::net::JsonParser(stBody).parse();
            if (!st["ok"].b && st["ok"].type == rta::net::Json::Bool) continue;

            const bool playing = st["playing"].b;
            const bool paused = st["paused"].b;
            const double pos = st["pos"].n();
            const bool isCd = st["cd"].b;
            const std::string cdTitle = st["cdTitle"].s();
            const std::string cur = st["current"].s();

            const ULONGLONG now = GetTickCount64();
            if (forceFav || lastFavFetch == 0 || (now - lastFavFetch) > 4000) {
                const std::string fb = dlyr_detail::loopback_http(port_, L"GET", L"/api/fav/list");
                if (!fb.empty()) {
                    const auto fj = rta::net::JsonParser(fb).parse();
                    if (fj["ok"].b && fj["files"].type == rta::net::Json::Arr) {
                        favSet.clear();
                        for (size_t i = 0; i < fj["files"].size(); ++i) {
                            favSet.insert(fj["files"].at(i).s());
                        }
                        lastFavFetch = now;
                    }
                }
            }

            if (cur != cachedFile) {
                cachedFile = cur;
                cachedLrcRaw.clear();
                cachedRows.clear();
                metaTitle.clear();
                metaArtist.clear();
                if (!cur.empty() && !isCd) {
                    const std::wstring q = dlyr_detail::utf8_to_wide(dlyr_detail::url_encode_utf8(cur));
                    const std::string lb = dlyr_detail::loopback_http(port_, L"GET", L"/api/lyrics?file=" + q);
                    if (!lb.empty()) {
                        const auto lj = rta::net::JsonParser(lb).parse();
                        if (lj["ok"].b) {
                            cachedLrcRaw = lj["lrc"].s();
                            cachedRows = dlyr_detail::parse_lrc(cachedLrcRaw);
                        }
                    }
                    const std::string mb = dlyr_detail::loopback_http(port_, L"GET", L"/api/meta?file=" + q);
                    if (!mb.empty()) {
                        const auto mj = rta::net::JsonParser(mb).parse();
                        if (mj["ok"].b) {
                            metaTitle = mj["title"].s();
                            metaArtist = mj["artist"].s();
                        }
                    }
                }
            } else if (!cur.empty() && !isCd && cachedRows.empty()) {
                // 在线歌词可能异步完成：每 ~1.5 秒轻检一次 /api/lyrics
                static ULONGLONG lastLrcRetry = 0;
                if ((now - lastLrcRetry) > 1500) {
                    lastLrcRetry = now;
                    const std::wstring q = dlyr_detail::utf8_to_wide(dlyr_detail::url_encode_utf8(cur));
                    const std::string lb = dlyr_detail::loopback_http(port_, L"GET", L"/api/lyrics?file=" + q);
                    if (!lb.empty()) {
                        const auto lj = rta::net::JsonParser(lb).parse();
                        if (lj["ok"].b && !lj["lrc"].s().empty()) {
                            cachedLrcRaw = lj["lrc"].s();
                            cachedRows = dlyr_detail::parse_lrc(cachedLrcRaw);
                        }
                    }
                }
            }

            std::string mainLine, subLine;
            bool timed = false;
            if (!cachedRows.empty() && cachedRows[0].t >= 0.0) {
                timed = true;
                int hit = -1;
                for (int i = 0; i < (int)cachedRows.size(); ++i) {
                    if (cachedRows[i].t <= pos + 0.06) hit = i;
                    else break;
                }
                if (hit >= 0) {
                    mainLine = cachedRows[hit].main;
                    subLine = cachedRows[hit].tr;
                } else {
                    mainLine = !metaTitle.empty() ? metaTitle : dlyr_detail::base_name_no_ext(cur);
                    subLine = metaArtist;
                }
            } else if (!cachedRows.empty()) {
                mainLine = cachedRows[0].main;
                subLine = !metaTitle.empty() ? (metaTitle + (metaArtist.empty() ? "" : " - " + metaArtist)) : "";
            } else if (!cur.empty()) {
                mainLine = isCd && !cdTitle.empty() ? cdTitle
                    : (!metaTitle.empty() ? metaTitle : dlyr_detail::base_name_no_ext(cur));
                subLine = isCd ? "CD 音轨" : (!metaArtist.empty() ? metaArtist : "暂无同步歌词");
            } else {
                mainLine = "RLPlayer 桌面歌词";
                subLine = "等待播放中…";
            }

            const bool fav = !cur.empty() && favSet.count(cur) > 0;
            if (mainLine != lastMain || subLine != lastSub || playing != lastPlaying ||
                paused != lastPaused || fav != lastFav || timed != lastHasLyrics) {
                lastMain = mainLine;
                lastSub = subLine;
                lastPlaying = playing;
                lastPaused = paused;
                lastFav = fav;
                lastHasLyrics = timed;
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    playing_ = playing;
                    paused_ = paused;
                    favorited_ = fav;
                    curFile_ = cur;
                    hasTimedLyrics_ = timed;
                    lineMain_ = dlyr_detail::utf8_to_wide(mainLine);
                    lineSub_ = dlyr_detail::utf8_to_wide(subLine);
                }
                if (hwnd_ && IsWindow(hwnd_)) PostMessageW(hwnd_, kMsgRefresh, 0, 0);
            }
        }
    }

    Btn hit_button(POINT pt) const {
        for (int i = 0; i < 7; ++i) {
            if (PtInRect(&btnRects_[i], pt)) return (Btn)i;
        }
        return Btn::None;
    }

    void handle_button(Btn b) {
        std::string cur;
        bool playing = false, paused = false, fav = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            cur = curFile_;
            playing = playing_;
            paused = paused_;
            fav = favorited_;
        }
        switch (b) {
        case Btn::Prev:
            enqueue_cmd(L"/api/skip?dir=-1");
            break;
        case Btn::Play:
            if (playing) enqueue_cmd(paused ? L"/api/pause?on=0" : L"/api/pause?on=1");
            else enqueue_cmd(L"/api/play");
            break;
        case Btn::Next:
            enqueue_cmd(L"/api/skip?dir=1");
            break;
        case Btn::Fav:
            if (!cur.empty()) {
                const std::wstring q = dlyr_detail::utf8_to_wide(dlyr_detail::url_encode_utf8(cur));
                enqueue_cmd(L"/api/fav?file=" + q + (fav ? L"&on=0" : L"&on=1"), true);
            }
            break;
        case Btn::Trans:
            showTrans_ = !showTrans_;
            paint();
            break;
        case Btn::Lock:
            set_locked(!locked_);
            break;
        case Btn::Close:
            hide();
            break;
        default: break;
        }
    }

    void paint() {
        if (!hwnd_ || !IsWindow(hwnd_) || !visible_) return;
        RECT wr{}; GetWindowRect(hwnd_, &wr);
        const int W = wr.right - wr.left;
        const int H = wr.bottom - wr.top;
        if (W <= 0 || H <= 0) return;

        const float scale = (float)dpi_of(hwnd_) / 96.0f;

        bool playing = false, paused = false, fav = false;
        std::wstring mainTxt, subTxt;
        {
            std::lock_guard<std::mutex> lk(mu_);
            playing = playing_;
            paused = paused_;
            fav = favorited_;
            mainTxt = lineMain_;
            subTxt = lineSub_;
        }
        const bool showSub = showTrans_ && !subTxt.empty();

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = W;
        bmi.bmiHeader.biHeight = -H; // top-down DIB
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        HDC screenDc = GetDC(nullptr);
        HDC memDc = CreateCompatibleDC(screenDc);
        void* bits = nullptr;
        HBITMAP dib = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ oldBmp = SelectObject(memDc, dib);

        {
            Gdiplus::Graphics g(memDc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
            g.Clear(Gdiplus::Color(0, 0, 0, 0));

            const bool activeControls = !locked_ && (hovered_ || !playing || paused || dragActive_);

            // 悬停/未锁定：淡淡的背景磨砂衬底（锁定态全透明仅保留描边歌词）
            if (activeControls) {
                Gdiplus::GraphicsPath bgPath;
                dlyr_detail::add_round_rect(bgPath,
                    Gdiplus::RectF(2.0f, 2.0f, (float)W - 4.0f, (float)H - 4.0f), 14.0f * scale);
                Gdiplus::SolidBrush bgBr(Gdiplus::Color(118, 13, 17, 24));
                Gdiplus::Pen bgEdge(Gdiplus::Color(48, 255, 255, 255), 1.0f);
                g.FillPath(&bgBr, &bgPath);
                g.DrawPath(&bgEdge, &bgPath);
            }

            // 顶部悬浮控制胶囊
            const float barW = 286.0f * scale;
            const float barH = 32.0f * scale;
            const float barX = ((float)W - barW) * 0.5f;
            const float barY = 7.0f * scale;

            // 7 个图标槽位几何始终计算（锁定态解锁按钮仍沿用 Lock 槽位）
            const float cellW = 34.0f * scale;
            const float startX = barX + 16.0f * scale;
            const float midY = barY + barH * 0.5f;
            for (int i = 0; i < 7; ++i) {
                const float cx = startX + i * cellW + (i >= 3 ? 10.0f * scale : 0.0f) + cellW * 0.5f;
                btnRects_[i] = RECT{
                    (LONG)std::floor(cx - 14.0f * scale),
                    (LONG)std::floor(midY - 14.0f * scale),
                    (LONG)std::ceil(cx + 14.0f * scale),
                    (LONG)std::ceil(midY + 14.0f * scale)
                };
            }

            if (activeControls) {
                Gdiplus::GraphicsPath pill;
                dlyr_detail::add_round_rect(pill, Gdiplus::RectF(barX, barY, barW, barH), barH * 0.5f);
                Gdiplus::SolidBrush pillBr(Gdiplus::Color(186, 18, 22, 30));
                Gdiplus::Pen pillPen(Gdiplus::Color(55, 255, 255, 255), 1.0f);
                g.FillPath(&pillBr, &pill);
                g.DrawPath(&pillPen, &pill);

                // 中间细分隔线
                const float divX = startX + 3.0f * cellW + 5.0f * scale;
                Gdiplus::Pen divPen(Gdiplus::Color(60, 255, 255, 255), 1.0f);
                g.DrawLine(&divPen, divX, barY + 8.0f * scale, divX, barY + barH - 8.0f * scale);

                for (int i = 0; i < 7; ++i) {
                    const bool isHov = (hoverBtn_ == (Btn)i);
                    const RECT& rc = btnRects_[i];
                    const float cx = (rc.left + rc.right) * 0.5f;
                    const float cy = (rc.top + rc.bottom) * 0.5f;

                    if (isHov && i != (int)Btn::Play) {
                        Gdiplus::SolidBrush hovBr(Gdiplus::Color(46, 255, 255, 255));
                        g.FillEllipse(&hovBr, cx - 12.5f * scale, cy - 12.5f * scale, 25.0f * scale, 25.0f * scale);
                    }
                    const Gdiplus::Color fg = isHov ? Gdiplus::Color(255, 255, 255, 255)
                                                    : Gdiplus::Color(225, 226, 232, 240);
                    Gdiplus::Pen pen(fg, 1.6f * scale);
                    pen.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapRound);
                    pen.SetLineJoin(Gdiplus::LineJoinRound);
                    Gdiplus::SolidBrush br(fg);

                    if (i == (int)Btn::Prev) {
                        g.FillRectangle(&br, cx - 6.0f * scale, cy - 5.5f * scale, 1.8f * scale, 11.0f * scale);
                        Gdiplus::PointF tri[3] = {
                            {cx - 3.5f * scale, cy},
                            {cx + 5.5f * scale, cy - 5.5f * scale},
                            {cx + 5.5f * scale, cy + 5.5f * scale}
                        };
                        g.FillPolygon(&br, tri, 3);
                    } else if (i == (int)Btn::Play) {
                        Gdiplus::SolidBrush accBr(isHov ? Gdiplus::Color(240, 146, 224, 192)
                                                        : Gdiplus::Color(220, 125, 211, 176));
                        g.FillEllipse(&accBr, cx - 12.5f * scale, cy - 12.5f * scale, 25.0f * scale, 25.0f * scale);
                        Gdiplus::SolidBrush inkBr(Gdiplus::Color(255, 16, 24, 22));
                        if (playing && !paused) {
                            g.FillRectangle(&inkBr, cx - 4.0f * scale, cy - 4.5f * scale, 2.7f * scale, 9.0f * scale);
                            g.FillRectangle(&inkBr, cx + 1.3f * scale, cy - 4.5f * scale, 2.7f * scale, 9.0f * scale);
                        } else {
                            Gdiplus::PointF tri[3] = {
                                {cx - 3.2f * scale, cy - 5.2f * scale},
                                {cx - 3.2f * scale, cy + 5.2f * scale},
                                {cx + 5.6f * scale, cy}
                            };
                            g.FillPolygon(&inkBr, tri, 3);
                        }
                    } else if (i == (int)Btn::Next) {
                        g.FillRectangle(&br, cx + 4.2f * scale, cy - 5.5f * scale, 1.8f * scale, 11.0f * scale);
                        Gdiplus::PointF tri[3] = {
                            {cx + 3.5f * scale, cy},
                            {cx - 5.5f * scale, cy - 5.5f * scale},
                            {cx - 5.5f * scale, cy + 5.5f * scale}
                        };
                        g.FillPolygon(&br, tri, 3);
                    } else if (i == (int)Btn::Fav) {
                        Gdiplus::GraphicsPath hp;
                        const float s = scale * 0.72f;
                        hp.StartFigure();
                        hp.AddBezier(cx, cy + 6.5f * s, cx - 9.5f * s, cy + 1.0f * s,
                                     cx - 8.5f * s, cy - 7.5f * s, cx, cy - 3.0f * s);
                        hp.AddBezier(cx, cy - 3.0f * s, cx + 8.5f * s, cy - 7.5f * s,
                                     cx + 9.5f * s, cy + 1.0f * s, cx, cy + 6.5f * s);
                        hp.CloseFigure();
                        if (fav) {
                            Gdiplus::SolidBrush rose(Gdiplus::Color(255, 244, 93, 122));
                            g.FillPath(&rose, &hp);
                        } else {
                            g.DrawPath(&pen, &hp);
                        }
                    } else if (i == (int)Btn::Trans) {
                        Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
                        Gdiplus::Font tf(&fam, 10.5f * scale, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                        Gdiplus::StringFormat fmt;
                        fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
                        fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                        Gdiplus::SolidBrush tbr(showTrans_
                            ? Gdiplus::Color(255, 134, 224, 189)
                            : Gdiplus::Color(180, 200, 208, 218));
                        if (showTrans_) {
                            Gdiplus::Pen tp(Gdiplus::Color(150, 134, 224, 189), 1.2f * scale);
                            Gdiplus::GraphicsPath box;
                            dlyr_detail::add_round_rect(box,
                                Gdiplus::RectF(cx - 9.0f * scale, cy - 8.5f * scale, 18.0f * scale, 17.0f * scale),
                                4.5f * scale);
                            g.DrawPath(&tp, &box);
                        }
                        g.DrawString(L"译", 1, &tf, Gdiplus::PointF(cx, cy + 0.5f * scale), &fmt, &tbr);
                    } else if (i == (int)Btn::Lock) {
                        Gdiplus::GraphicsPath lp;
                        dlyr_detail::add_round_rect(lp,
                            Gdiplus::RectF(cx - 5.5f * scale, cy - 1.5f * scale, 11.0f * scale, 8.0f * scale),
                            2.0f * scale);
                        g.DrawPath(&pen, &lp);
                        g.DrawArc(&pen, cx - 3.5f * scale, cy - 7.0f * scale, 7.0f * scale, 8.5f * scale, 180.0f, 180.0f);
                    } else if (i == (int)Btn::Close) {
                        g.DrawLine(&pen, cx - 4.5f * scale, cy - 4.5f * scale, cx + 4.5f * scale, cy + 4.5f * scale);
                        g.DrawLine(&pen, cx + 4.5f * scale, cy - 4.5f * scale, cx - 4.5f * scale, cy + 4.5f * scale);
                    }
                }
            } else if (locked_ && hoverBtn_ == Btn::Lock) {
                // 锁定态：鼠标移到解锁图标小热区上，浮出轻巧解锁胶囊
                const RECT& rc = btnRects_[(int)Btn::Lock];
                const float cx = (rc.left + rc.right) * 0.5f;
                const float cy = (rc.top + rc.bottom) * 0.5f;
                Gdiplus::SolidBrush pillBr(Gdiplus::Color(205, 18, 22, 30));
                Gdiplus::Pen pillPen(Gdiplus::Color(150, 134, 224, 189), 1.3f);
                g.FillEllipse(&pillBr, cx - 13.0f * scale, cy - 13.0f * scale, 26.0f * scale, 26.0f * scale);
                g.DrawEllipse(&pillPen, cx - 13.0f * scale, cy - 13.0f * scale, 26.0f * scale, 26.0f * scale);
                Gdiplus::Pen lockPen(Gdiplus::Color(255, 255, 255, 255), 1.7f * scale);
                g.DrawRectangle(&lockPen, cx - 5.0f * scale, cy - 1.5f * scale, 10.0f * scale, 7.5f * scale);
                g.DrawArc(&lockPen, cx - 3.2f * scale, cy - 6.8f * scale, 6.4f * scale, 8.0f * scale, 180.0f, 180.0f);
            }

            // 描边歌词绘制辅助函数
            auto draw_outlined_line = [&](const std::wstring& txt, float yCenter, float pxSize,
                                          Gdiplus::FontStyle style, Gdiplus::Color fillCol) {
                if (txt.empty()) return;
                Gdiplus::FontFamily fam(L"Microsoft YaHei UI");
                Gdiplus::StringFormat fmt;
                fmt.SetAlignment(Gdiplus::StringAlignmentCenter);
                fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
                fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

                Gdiplus::GraphicsPath textPath;
                Gdiplus::RectF layout(18.0f * scale, yCenter - pxSize * 0.85f,
                                      (float)W - 36.0f * scale, pxSize * 1.7f);
                textPath.AddString(txt.c_str(), (INT)txt.size(), &fam, style, pxSize, layout, &fmt);

                Gdiplus::Pen shadowPen(Gdiplus::Color(165, 8, 12, 18), 4.6f * scale);
                shadowPen.SetLineJoin(Gdiplus::LineJoinRound);
                g.DrawPath(&shadowPen, &textPath);

                Gdiplus::Pen outlinePen(Gdiplus::Color(235, 14, 18, 24), 2.2f * scale);
                outlinePen.SetLineJoin(Gdiplus::LineJoinRound);
                g.DrawPath(&outlinePen, &textPath);

                Gdiplus::SolidBrush fillBr(fillCol);
                g.FillPath(&fillBr, &textPath);
            };

            const float lyricCenterY = showSub ? (62.0f * scale) : (72.0f * scale);
            draw_outlined_line(mainTxt, lyricCenterY, 27.0f * scale, Gdiplus::FontStyleBold,
                               Gdiplus::Color(255, 242, 250, 246));
            if (showSub) {
                draw_outlined_line(subTxt, 98.0f * scale, 16.5f * scale, Gdiplus::FontStyleRegular,
                                   Gdiplus::Color(245, 198, 228, 236));
            }
        }

        POINT ptDst{wr.left, wr.top};
        SIZE sz{W, H};
        POINT ptSrc{0, 0};
        BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UpdateLayeredWindow(hwnd_, screenDc, &ptDst, &sz, memDc, &ptSrc, 0, &bf, ULW_ALPHA);

        SelectObject(memDc, oldBmp);
        DeleteObject(dib);
        DeleteDC(memDc);
        ReleaseDC(nullptr, screenDc);
    }

    static LRESULT CALLBACK wnd_proc_thunk(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        }
        auto* self = reinterpret_cast<DesktopLyricsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        return self ? self->wnd_proc(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
    }

    LRESULT wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case kMsgRefresh:
            paint();
            return 0;
        case WM_TIMER:
            if (wp == kTimerCursor && visible_) {
                POINT pt{}; GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                RECT rc{}; GetClientRect(hwnd, &rc);
                const bool inside = PtInRect(&rc, pt) != FALSE;
                if (locked_) {
                    // 仅当指针落在小解锁槽位时临时取消穿透，移走立刻恢复穿透
                    const bool overUnlock = PtInRect(&btnRects_[(int)Btn::Lock], pt) != FALSE;
                    const Btn wantHover = overUnlock ? Btn::Lock : Btn::None;
                    if (overUnlock != !clickPassThroughActive_) {
                        apply_click_through(!overUnlock);
                    }
                    if (wantHover != hoverBtn_) {
                        hoverBtn_ = wantHover;
                        paint();
                    }
                } else {
                    const Btn hit = inside ? hit_button(pt) : Btn::None;
                    if (inside != hovered_ || hit != hoverBtn_) {
                        hovered_ = inside;
                        hoverBtn_ = hit;
                        paint();
                    }
                }
            }
            return 0;
        case WM_MOUSEMOVE: {
            if (dragActive_) {
                POINT pt{}; GetCursorPos(&pt);
                SetWindowPos(hwnd, HWND_TOPMOST,
                             dragStartWin_.x + (pt.x - dragStartCursor_.x),
                             dragStartWin_.y + (pt.y - dragStartCursor_.y),
                             0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
                return 0;
            }
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            const Btn hit = hit_button(pt);
            if (!hovered_ || hit != hoverBtn_) {
                hovered_ = true;
                hoverBtn_ = hit;
                SetCursor(LoadCursorW(nullptr, hit != Btn::None ? IDC_HAND : IDC_SIZEALL));
                paint();
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (!dragActive_ && (hovered_ || hoverBtn_ != Btn::None)) {
                hovered_ = false;
                hoverBtn_ = Btn::None;
                paint();
            }
            return 0;
        case WM_LBUTTONDOWN: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            const Btn hit = hit_button(pt);
            if (hit != Btn::None) {
                handle_button(hit);
                return 0;
            }
            if (!locked_) {
                dragActive_ = true;
                GetCursorPos(&dragStartCursor_);
                RECT wr{}; GetWindowRect(hwnd, &wr);
                dragStartWin_ = {wr.left, wr.top};
                SetCapture(hwnd);
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (dragActive_) {
                dragActive_ = false;
                ReleaseCapture();
                paint();
            }
            return 0;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
};

} // namespace rta::platform
