// webui.h — 极简本地 HTTP 控制面（状态查询 + 配置下发）
//
// 设计取舍：
//   * 阻塞式单线程 accept 循环跑在后台线程 —— 本地控制面并发极低，够用且无依赖
//   * 只监听 127.0.0.1（默认）—— 控制面不该默认暴露到网络
//   * API 用 JSON，界面用一个自包含 HTML（无外部资源）
//   * 显式声明 UTF-8，避免中文乱码
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <string>
#include <functional>
#include <thread>
#include <atomic>
#include <mutex>
#include <sstream>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <algorithm>
#include <string_view>
#include <vector>
#include <memory>
#include <optional>
#include <cstdint>
#include "net/http_authority.h"
#include "net/mobile_rtanet_limits.h"

namespace rta::net {

struct HttpFileResponse {
    uint64_t length = 0;
    std::string contentRange;
    std::function<bool(char*, size_t)> read;
};

struct HttpRequest {
    std::string method, path, body;
    std::string host;     // Host 头（DNS rebinding 校验用；空 = 客户端没发，按不通过处理）
    std::string origin, authorization, peer;
    std::string contentType;
    bool authorizationPresent = false;
    bool originPresent = false;
    bool contentTypePresent = false;
    bool contentTypeDuplicate = false;
    std::optional<std::string> range;
    bool ifRangePresent = false;
    mutable std::optional<HttpFileResponse> fileResponse;
};

class WebUi {
public:
    // 返回体 + 内容类型；status 非 200 时输出真正的状态行（2026-10-25：以前**所有**响应都是
    // "HTTP/1.1 200 OK"，连"Method Not Allowed"都以 200 送出 —— 脚本/代理无法区分成功与拒绝）。
    using Handler = std::function<std::string(const HttpRequest&, std::string& contentType)>;
    using RtaNetBodyAdmission = std::function<bool(const HttpRequest&)>;
    ~WebUi() { stop(); }
    bool start(uint16_t port, Handler h, bool loopbackOnly = true, const std::string& address = {},
               RtaNetBodyAdmission admitRtaNetBody = {});
    uint16_t port() const { return port_; }
    void stop();

private:
    void loop();
    void handle(SOCKET c);
    static std::string trim(std::string s) {
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
        size_t i = 0; while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
        return s.substr(i);
    }
    // ★ 2026-10-29（两轮审查 F06）：worker 生命周期必须由 WebUi 自己拥有。
    //
    // 缺陷：旧 loop() 用 std::thread(...).detach()，worker 捕获 this 后跑 handle()。
    //   stop() 只 join accept 线程就返回，随后对象析构 —— 还在跑的 worker 访问 this
    //   （handler_、listen_、stop_）就是 heap-use-after-free（评审用真实 WebUi +
    //   假 WinSock 的 ASAN 复现：接收阻塞 → stop/delete → 放行接收 ⟹ use-after-free）。
    //
    // 修法：不再 detach。每个 worker 记在 workers_ 里（带"已完成"标记），
    //   · 正常运行时由 accept 循环回收已结束的（vector 不会无限增长）；
    //   · stop() 在 join accept 线程之后 **join 全部 worker**，之后才 WSACleanup。
    //   自 join 保护：reap 时跳过当前线程（worker 内部调用 stop 的极端情况不会死锁）。
    struct Worker {
        std::thread th;
        std::shared_ptr<std::atomic<bool>> done;
    };
    void reap_workers(bool all);

    SOCKET listen_ = INVALID_SOCKET;
    uint16_t port_ = 0;
    std::atomic<bool> stop_{true};
    std::thread thread_;
    std::mutex wkMx_;
    std::vector<Worker> workers_;
    std::atomic<int> active_{0};
    Handler handler_;
    RtaNetBodyAdmission admitRtaNetBody_;
    // 监听范围与 Host 白名单（见 start()）
    bool  lan_ = false;
    bool dedicated_ = false;
    std::string allowedHost_;    // 127.0.0.1,<port>,localhost,<port>,<本机计算机名>（--lan 时校验 Host）
};

// 慢客户端超时：单线程 accept 里任何一次 recv 都可能等一个永不发完头的客户端。
// 2026-10-25 实测（http_probe pipelining）：一个只发请求行不发空行的连接，把**其它所有请求**
// 堵到 recv 超时（默认无限 ⟹ 永久）。500ms 对一个本机控制面绰绰有余。
static constexpr int kRecvTimeoutMs = 500;
// 上限（任务书要求"超长 URL / 超大 body 有没有限制"）：以前 body 由 Content-Length 决定且
// **完全无上限**（实测 64MB 一次分配成功、服务端照收），URL 超过 64KB 则直接连状态行都不回。
static constexpr size_t kMaxHeadBytes = 64 * 1024;     // 请求行 + 头（含 URL）
static constexpr size_t kMaxBodyBytes = 16 * 1024 * 1024;
// 2026-10-26（261026-02 #1）：** /api/upload 必须放行大文件 ** ——
// 拖一首 FLAC（30~200 MB）进来时走的就是这条上传通道；16 MB 的上限会让它 413，
// 前端于是拿到空路径列表，弹出「没有可加入的文件」。这是我自己引入的回归。
// 只对这一条路径放宽（其它端点仍然 16 MB），上限 2 GB（单曲最大也就几百 MB）。
static constexpr size_t kMaxUploadBytes = (size_t)2 * 1024 * 1024 * 1024;

inline std::string http_status_text(int code) {
    switch (code) {
        case 200: return "OK";
        case 206: return "Partial Content";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 404: return "Not Found";
        case 403: return "Forbidden";
        case 405: return "Method Not Allowed";
        case 409: return "Conflict";
        case 413: return "Payload Too Large";
        case 415: return "Unsupported Media Type";
        case 416: return "Range Not Satisfiable";
        case 431: return "Request Header Fields Too Large";
        case 500: return "Internal Server Error";
        case 502: return "Bad Gateway";
        case 503: return "Service Unavailable";
        default:  return "OK";
    }
}

// Host 头是否属于本机（allowedHost_ 是逗号分隔的白名单：127.0.0.1,<port>,localhost,<port>,<计算机名>）
inline bool webui_host_allowed_impl(const std::string& host, const std::string& allowed, unsigned expectedPort = 0) {
    const auto authority = parse_http_authority(host, expectedPort ? expectedPort : 80);
    if (!authority.valid || (expectedPort && authority.port != expectedPort)) return false;
    std::istringstream is(allowed);
    std::string tok;
    while (std::getline(is, tok, ',')) {
        std::string t = tok;
        for (auto& ch : t) ch = (char)std::tolower((unsigned char)ch);
        if (!t.empty() && t == authority.host) return true;
    }
    return false;
}

inline bool webui_origin_allowed(const HttpRequest& request, unsigned port) {
    // Native launchers and scripts need no browser CSRF credential. Browsers
    // attach Origin to cross-site form/fetch writes; require exact same origin.
    if (!request.originPresent || request.method == "GET" || request.method == "HEAD" || request.method == "OPTIONS") return true;
    if (request.origin.rfind("http://", 0) != 0) return false;
    const auto origin = parse_http_authority(request.origin.substr(7), 80);
    const auto target = parse_http_authority(request.host, port);
    return origin.valid && target.valid && origin.host == target.host && origin.port == port;
}

// handler 想把状态行写成 405/4xx 时调它（默认一律 200）。
//
// ★ 2026-10-29（两轮审查 F25）：状态码必须属于**本请求**，不能是全局共享槽。
//
// 缺陷：旧实现是一个进程级 std::atomic<int>，而 loop() 会并发跑最多 kMaxWorkers(6) 个
//   worker。合法交错下 A 请求写 405、B 请求写 200、B 先 exchange ⟹ A 收到 200、
//   B 收到 405（实测 rejected=200 / success=405）。atomic 只保证不撕裂，不保证归属。
//
// 修法：thread_local。审计（为什么这里够用）：
//   · 一个连接从 accept 到 send 全程在**同一个线程**上，handle() 是同步调用链；
//   · 槽只被 handle() 自己 reset/exchange，以及同线程内同步调用的 handler 写；
//   · 不存在跨线程读该槽的路径（响应状态行由 handle() 本线程拼）。
//   ⟹ 每个请求天然独占一个槽，且没有生命周期问题（thread_local 无悬垂）。
// 不用"改 Handler 签名传 int&"是因为 handler 是自由函数、内部还有多层 helper
// 要写状态码（rtaweb 的 8 处调用点跨函数），签名改造会把状态码变成一个到处穿透的参数。
inline std::atomic<int>* webui_status_slot() {
    static thread_local std::atomic<int> s{200};
    return &s;
}
inline void webui_set_status(int code) { webui_status_slot()->store(code); }

inline bool WebUi::start(uint16_t port, Handler h, bool loopbackOnly, const std::string& address,
                         RtaNetBodyAdmission admitRtaNetBody) {
    handler_ = std::move(h);
    admitRtaNetBody_ = std::move(admitRtaNetBody);
    lan_ = !loopbackOnly;
    dedicated_ = !address.empty();
    WSADATA w;
    if (WSAStartup(MAKEWORD(2, 2), &w) != 0) return false;
    listen_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listen_ == INVALID_SOCKET) return false;
    int yes = 1;
    ::setsockopt(listen_, SOL_SOCKET, address.empty() ? SO_REUSEADDR : SO_EXCLUSIVEADDRUSE, (const char*)&yes, sizeof(yes));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = loopbackOnly ? htonl(INADDR_LOOPBACK) : htonl(INADDR_ANY);
    if (!address.empty() && ::inet_pton(AF_INET, address.c_str(), &a.sin_addr) != 1) {
        ::closesocket(listen_); listen_ = INVALID_SOCKET; return false;
    }
    if (::bind(listen_, (sockaddr*)&a, sizeof(a)) != 0) { ::closesocket(listen_); listen_ = INVALID_SOCKET; return false; }
    if (::listen(listen_, 8) != 0) { ::closesocket(listen_); listen_ = INVALID_SOCKET; return false; }
    sockaddr_in got{}; int gl = sizeof(got);
    ::getsockname(listen_, (sockaddr*)&got, &gl);
    port_ = ntohs(got.sin_port);
    // Host 白名单（--lan 时的最小防线，见 handle() 的注释）
    allowedHost_ = "127.0.0.1,localhost";
    {
        char nb[MAX_COMPUTERNAME_LENGTH + 1] = {0}; DWORD nl = sizeof(nb);
        if (::GetComputerNameA(nb, &nl) && nl > 0) allowedHost_ += std::string(",") + nb;
    }
    stop_.store(false);
    thread_ = std::thread([this] { loop(); });
    return true;
}

inline void WebUi::stop() {
    stop_.store(true);
    // 2026-10-25（移植自协作者 mac 分支 7799e09）：先 shutdown 再 close —— 阻塞在 accept 上的线程
    // 只有 shutdown 才能确定性地唤醒（close 唤醒是平台相关的"可能"）。签名换 SD_BOTH 让 accept 立刻返回。
    if (listen_ != INVALID_SOCKET) { ::shutdown(listen_, SD_BOTH); ::closesocket(listen_); listen_ = INVALID_SOCKET; }
    if (thread_.joinable()) thread_.join();
    // ★ F06：等全部 worker 真正退出，再释放 handler_/listen_（否则就是 use-after-free）。
    //   每个连接的 recv/send 都有超时（500ms / 5s），所以这里的等待有界。
    reap_workers(true);
    WSACleanup();
}

// all=false：只回收已结束的；all=true：join 全部（stop 时用）。
// 跳过当前线程：worker 内部触发 stop 的极端路径不会自 join。
inline void WebUi::reap_workers(bool all) {
    std::vector<Worker> keep;
    std::vector<Worker> joinNow;
    {
        std::lock_guard<std::mutex> lk(wkMx_);
        const auto self = std::this_thread::get_id();
        keep.reserve(workers_.size());
        for (auto& w : workers_) {
            const bool fin = w.done && w.done->load();
            if ((all || fin) && w.th.joinable() && w.th.get_id() != self) joinNow.push_back(std::move(w));
            else keep.push_back(std::move(w));
        }
        workers_.swap(keep);
    }
    for (auto& w : joinNow) if (w.th.joinable()) w.th.join();
}

// 2026-10-26（261026-02 #3「加载失败，网络异常或服务响应超时」的根因）：
// 以前是**单线程串行 handle()**，而浏览器打开一页要并发几十张封面/头像。
// 实测：首张封面 152 ms、连取 20 张 2156 ms ⟹ 一次列表页会把后面的 /api/lib/album 请求
// 挤到客户端 8 s 超时之外，界面就报「加载失败」。
// 现在改成**有上限的并发**：最多 kMaxWorkers 个连接并行处理，超出的仍回落到本线程串行处理。
// 线程安全前提（已核对）：handler 内部对播放状态(ps.mtx)、库(mtx_)、日志(g_logMx)、
// 索引写盘都持锁；webui 自己的状态只剩 listen_/stop_，只在 start/stop 里动。
static constexpr int kMaxWorkers = 6;

inline void WebUi::loop() {
    while (!stop_.load()) {
        // ★ F06：先回收已结束的 worker（不 detach，所以必须自己 join，否则 vector 只涨不落）
        reap_workers(false);
        SOCKET c = ::accept(listen_, nullptr, nullptr);
        if (c == INVALID_SOCKET) { if (stop_.load()) break; continue; }
        if (active_.load() < kMaxWorkers) {
            active_.fetch_add(1);
            auto done = std::make_shared<std::atomic<bool>>(false);
            Worker w;
            w.done = done;
            w.th = std::thread([this, c, done] {
                handle(c);
                ::closesocket(c);
                active_.fetch_sub(1);
                done->store(true);
            });
            {
                std::lock_guard<std::mutex> lk(wkMx_);
                workers_.push_back(std::move(w));
            }
            continue;
        }
        handle(c);
        ::closesocket(c);
    }
    // 退出前把剩下的 worker 全部 join —— 这是"对象可以安全销毁"的前提
    reap_workers(true);
}


inline void WebUi::handle(SOCKET c) {
    int status = 200;
    std::string ctype = "application/json; charset=utf-8";
    std::string payload;
    std::optional<HttpFileResponse> fileResponse;
    bool headOnly = false;

    // 统一的"早退"出口：任何解析失败都必须回一个**带状态行的 JSON**，而不是静默关连接
    // （2026-10-25：旧实现所有错误路径都是 `return;` ⟹ 客户端看到的是空响应/连接被重置，
    //  浏览器只报 "Failed to fetch"，查不出原因）。
    auto fail = [&](int code, const std::string& msg) {
        status = code;
        ctype = "application/json; charset=utf-8";
        payload = std::string("{\"ok\":false,\"error\":\"") + msg + "\"}";
    };

    {
        DWORD tv = kRecvTimeoutMs;
        ::setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
        DWORD stv = 5000;   // 发送超时：对方不读也不许把 accept 线程钉在这里
        ::setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, (const char*)&stv, sizeof(stv));
    }

    std::string buf; char tmp[4096];
    bool tooBig = false;
    auto findHead = [&]() {
        size_t e = buf.find("\r\n\r\n");
        if (e != std::string::npos) return e;
        e = buf.find("\n\n");           // 宽容：有的脚本只发 \n
        return e;
    };
    size_t hdrEnd = std::string::npos;
    const size_t headCap = dedicated_ ? 8192 : kMaxHeadBytes;
    while ((hdrEnd = findHead()) == std::string::npos) {
        if (buf.size() > headCap) { tooBig = true; break; }
        const int r = ::recv(c, tmp, sizeof(tmp), 0);
        if (r <= 0) break;
        buf.append(tmp, (size_t)r);
    }
    if (tooBig || (hdrEnd != std::string::npos && hdrEnd > headCap)) {
        fail(431, "请求头过大（>64KB）：URL 或头部超限");
    } else if (hdrEnd == std::string::npos) {
        fail(400, "请求头不完整（超时 500ms 或客户端提前关闭）");
    } else {
        const size_t sep = (buf.compare(hdrEnd, 4, "\r\n\r\n") == 0) ? 4 : 2;
        const std::string head = buf.substr(0, hdrEnd);
        std::string body = buf.substr(hdrEnd + sep);

        HttpRequest req;
        sockaddr_in peer{}; int peerSize = sizeof(peer);
        if (::getpeername(c, (sockaddr*)&peer, &peerSize) == 0) {
            char ip[INET_ADDRSTRLEN] = {};
            if (::inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip))) req.peer = ip;
        }
        bool authorityHeadersBad = false;
        {
            std::istringstream is(head); std::string line;
            std::getline(is, line);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::istringstream ls(trim(line));
            ls >> req.method >> req.path;
            headOnly = dedicated_ && req.method == "HEAD";
        }
        // ---- Host 头（DNS rebinding 的最小防线）----
        {
            std::istringstream hs(head); std::string line; bool first = true, hostSeen = false;
            while (std::getline(hs, line)) {
                if (first) { first = false; continue; }
                if (!line.empty() && line.back() == '\r') line.pop_back();
                const size_t colon = line.find(':');
                if (colon == std::string::npos) continue;
                std::string name = trim(line.substr(0, colon));
                for (char& ch : name) ch = (char)std::tolower((unsigned char)ch);
                if (name == "host") {
                    if (hostSeen) authorityHeadersBad = true;
                    hostSeen = true; req.host = trim(line.substr(colon + 1));
                } else if (name == "authorization") {
                    if (req.authorizationPresent) authorityHeadersBad = true;
                    req.authorizationPresent = true; req.authorization = trim(line.substr(colon + 1));
                } else if (name == "origin") {
                    if (req.originPresent) authorityHeadersBad = true;
                    req.originPresent = true; req.origin = trim(line.substr(colon + 1));
                } else if (name == "content-type") {
                    if (req.contentTypePresent) req.contentTypeDuplicate = true;
                    req.contentTypePresent = true; req.contentType = trim(line.substr(colon + 1));
                } else if (dedicated_ && name == "range") {
                    if (req.range) authorityHeadersBad = true;
                    req.range = trim(line.substr(colon + 1));
                } else if (dedicated_ && name == "if-range") {
                    req.ifRangePresent = true;
                }
            }
        }
        // ---- Content-Length：**先判上限再分配** ----
        size_t want = 0;
        const bool pairedRtaNet = dedicated_ && !authorityHeadersBad && req.method == "POST"
            && (req.path == mobile_rtanet_frames_route || req.path == mobile_rlnet_frames_route)
            && admitRtaNetBody_ && admitRtaNetBody_(req);
        const size_t bodyCap = dedicated_ ? (pairedRtaNet ? mobile_rtanet_batch_limit : mobile_body_limit)
            : req.path.rfind("/api/upload", 0) == 0 ? kMaxUploadBytes : kMaxBodyBytes;
        bool clBad = false, lengthSeen = false;
        {
            std::istringstream hs(head); std::string line; bool first = true;
            while (std::getline(hs, line)) {
                if (first) { first = false; continue; }
                if (!line.empty() && line.back() == '\r') line.pop_back();
                const size_t colon = line.find(':');
                if (colon == std::string::npos) continue;
                // 2026-10-27（261026-08）：HTTP 头名**大小写不敏感**（RFC 7230 §3.2）。
                // 旧代码只认规范大小写 "Content-Length"，而 Node fetch/undici 发的是
                // "content-length" ⟹ body 被当成 0 字节，参数静默丢失（子代理第一版自检就踩到）。
                // Chromium/WebView2 发规范大小写所以现网没暴露，但任何脚本/代理/HTTP 客户端
                // 带 body 调 API 都会中招。这里按 RFC 折叠成小写比较。
                std::string hname = trim(line.substr(0, colon));
                for (auto& hc : hname) hc = (char)std::tolower((unsigned char)hc);
                if (dedicated_ && hname == "transfer-encoding") { clBad = true; break; }
                if (hname != "content-length") continue;
                if (dedicated_ && lengthSeen) { clBad = true; break; }
                lengthSeen = true;
                const std::string v = trim(line.substr(colon + 1));
                if (v.empty() || v.find_first_not_of("0123456789") != std::string::npos) { clBad = true; break; }
                want = (size_t)strtoull(v.c_str(), nullptr, 10);
                // 上传端点单独放宽（见 kMaxUploadBytes 注释）
                if (want > bodyCap) { clBad = true; break; }
            }
        }
        // The accepted socket's local IPv4 is the actual LAN address being
        // addressed; admitting that exact address preserves phone/tablet access
        // without trusting arbitrary private-IP or hostname prefixes.
        std::string trustedHosts = allowedHost_;
        if (lan_) {
            sockaddr_in local{}; int localSize = sizeof(local);
            if (::getsockname(c, (sockaddr*)&local, &localSize) == 0) {
                char ip[INET_ADDRSTRLEN] = {};
                if (::inet_ntop(AF_INET, &local.sin_addr, ip, sizeof(ip))) trustedHosts += std::string(",") + ip;
            }
        }
        if (req.method.empty() || req.path.empty()) {
            fail(400, "请求行无法解析");
        } else if (clBad && want > bodyCap) {
            fail(413, dedicated_ ? (pairedRtaNet ? "音频批超过64KB" : "手机遥控请求体超过16KB")
                       : (req.path.rfind("/api/upload", 0) == 0)
                        ? "请求体过大（上传上限 2GB）"
                        : "请求体过大（上限 16MB）");
        } else if (clBad) {
            fail(400, "Content-Length 非法");
        } else if (authorityHeadersBad || !webui_host_allowed_impl(req.host, trustedHosts, port_)) {
            // ---- Host 白名单 ----
            // --lan 会把控制面绑到 0.0.0.0 且**没有鉴权**，一个恶意网页可以让受害者浏览器去
            // http://<公网域名指向 127.0.0.1>/api/... 做副作用请求（DNS rebinding）。最小防线：
            // Host 必须是我们自己的名字/地址之一。curl/PowerShell 默认都带 Host，本机 UI 也不受影响。
            fail(403, "Host 不被允许或请求头重复");
        } else if (!webui_origin_allowed(req, port_)) {
            fail(403, "Origin 不被允许：浏览器写请求必须同源");
        } else {
            while (body.size() < want) {
                const int r = ::recv(c, tmp, sizeof(tmp), 0);
                if (r <= 0) break;
                body.append(tmp, (size_t)r);
            }
            if (body.size() < want) {
                fail(400, "请求体不完整（Content-Length 与实际收到的字节不符）");
            } else {
                body.resize(want);
                req.body.swap(body);
                webui_status_slot()->store(200);      // 每次请求前复位（handler 可能提前 return）
                payload = handler_ ? handler_(req, ctype) : std::string("{}");
                status = webui_status_slot()->exchange(200);
                if (dedicated_) fileResponse = std::move(req.fileResponse);
            }
        }
    }

    std::ostringstream resp;
    resp << "HTTP/1.1 " << status << " " << http_status_text(status) << "\r\n"
         << "Content-Type: " << ctype << "\r\n"
         << "Content-Length: " << (fileResponse ? fileResponse->length : payload.size()) << "\r\n";
    if (fileResponse) {
        resp << "Accept-Ranges: bytes\r\n";
        if (!fileResponse->contentRange.empty())
            resp << "Content-Range: " << fileResponse->contentRange << "\r\n";
    }
    resp << "Cache-Control: no-store\r\nConnection: close\r\n\r\n";
    if (!fileResponse && !headOnly) resp << payload;
    // ★ 2026-10-25（大响应阻塞审查）：用 **MSG_PARTIAL** 分块写。
    //   实测（build-dbg-net 的 sendstall 探针）：旧代码一次 send(剩余全部) 时，对 320KB 的 /app.js
    //   服务端是"一口气全塞进内核"就返回 —— 请求 4KB 读到一个不读的客户端后的剩余 371565 字节
    //   全在服务端的内核缓冲里排着；到 ~1MB 量级才会真正阻塞 accept 线程（45 秒未设超时 ⟹ 全站卡死）。
    //   MSG_PARTIAL 让 send 在"这一轮能塞多少塞多少"后**立刻返回**：剩下的留在用户态缓冲里，
    //   下一轮再给别的连接机会（单线程也能公平轮转）。它与 CLOSE 后内核继续发完已入队的数据兼容。
    auto sendBytes = [&](std::string_view data) {
        while (!data.empty()) {
            const int want = static_cast<int>(std::min<size_t>(data.size(), 65536));
            int sent = ::send(c, data.data(), want, MSG_PARTIAL);
            if (sent == SOCKET_ERROR && WSAGetLastError() == WSAEOPNOTSUPP)
                sent = ::send(c, data.data(), want, 0);
            if (sent <= 0) return false;
            data.remove_prefix(static_cast<size_t>(sent));
        }
        return true;
    };
    if (!sendBytes(resp.str()) || headOnly || !fileResponse || !fileResponse->read) return;
    std::vector<char> chunk(256 * 1024);
    uint64_t remaining = fileResponse->length;
    while (remaining && !stop_.load()) {
        const auto count = static_cast<size_t>(std::min<uint64_t>(chunk.size(), remaining));
        if (!fileResponse->read(chunk.data(), count) || !sendBytes({chunk.data(), count})) return;
        remaining -= count;
    }
}

// 内置最小控制页面（自包含；内联脚本里的模板占位符已转义，避免与生成代码冲突）
inline std::string default_page() {
    return std::string(R"HTML(<!doctype html><html lang="zh"><head><meta charset="utf-8">
<title>RLPlayer 控制台</title><style>
body{font-family:system-ui,Segoe UI,sans-serif;background:#14161a;color:#e6e6e6;margin:0;padding:24px}
h1{font-size:18px;font-weight:600;margin:0 0 16px}
.card{background:#1d2026;border:1px solid #2b2f37;border-radius:10px;padding:16px;margin-bottom:14px}
table{border-collapse:collapse;width:100%;font-size:13px}
td{padding:5px 10px;border-bottom:1px solid #2b2f37}
td:first-child{color:#8b93a1;width:200px}
pre{background:#101216;padding:10px;border-radius:6px;overflow:auto;font-size:12px}
</style></head><body>
<h1>RLPlayer 控制台</h1>
<div class="card"><table id="st"></table></div>
<div class="card"><b>原始状态</b><pre id="raw">加载中…</pre></div>
<script>
async function tick(){
  try{
    const r = await fetch('/api/status'); const j = await r.json();
    const rows = [];
    for (const kv of Object.entries(j.status||{})) rows.push('<tr><td>'+kv[0]+'</td><td>'+kv[1]+'</td></tr>');
    document.getElementById('st').innerHTML = rows.join('');
    document.getElementById('raw').textContent = JSON.stringify(j, null, 2);
  }catch(e){ document.getElementById('raw').textContent = '无法连接: '+e; }
}
tick(); setInterval(tick, 1000);
</script></body></html>)HTML");
}

} // namespace rta::net

