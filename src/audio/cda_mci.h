// cda_mci.h —— CD 音轨（.cda）播放（2026-10-27，261026-08 #1）
//
// 为什么用 MCI 而不是 SPTI 抓轨：
//   CDA 抓轨的标准做法是 SCSI Pass-Through + READ CD(0xBE)，但本机实测**会把 USB 光驱搞掉线**
//   （err=121 超时 -> 补发 READ(10) -> err=1167 -> 设备变 CM_PROB_PHANTOM，只能物理拔插）。
//   已固化为 AGENTS.md 铁律 12。MCI 由 Windows 内部处理光驱，我们不发原生 SCSI 命令，实测稳定。
//
// ★ 为什么必须有专用线程（2026-10-27 实测踩到）：
//   MCI 的设备 alias 与**调用线程**绑定（内部依赖该线程的消息队列）。
//   rtaweb 的 HTTP 请求分散在多个工作线程：play 在 A 线程 open 成功，
//   随后另一个请求在 B 线程发 `status rlcd mode` 直接报「指定的设备未打开，或不是 MCI 设备」。
//   所以本类内部起一个**常驻工作线程**，所有 MCI 调用都投递到它执行，调用方同步等结果。
//
// ★ 诚实标注的限制（UI 必须显示）：
//   MCI 播放的音频由 Windows 直接送给**系统默认输出设备**，**不经过 RLPlayer 的 DSP 管线**
//   ⟹ 音量/EQ/升频/PEQ/房间校正对它全部无效。想要「CD 也走 DSP」必须抓轨，而抓轨有掉线风险。
//
// MCI 时间格式与命令绑定：MSF 用于读取光盘绝对位置，TMSF 用于按轨号播放。
// 轨内播放进度 = 当前绝对 MSF - 本轨起点 MSF。
#pragma once
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <future>
#include <chrono>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <windows.h>
#include <mmsystem.h>

namespace rta::audio {

inline std::string cda_track_name(int track) {
    char name[16]{};
    std::snprintf(name, sizeof(name), "Track%02d.cda", track);
    return name;
}

struct CdaState {
    bool        opened = false;
    bool        playing = false;
    bool        paused = false;
    std::string title;          // Display filename, independent of the imported path.
    long long   posMs = 0;      // 轨内位置
    long long   lenMs = 0;      // 本轨时长
    int         tracks = 0;
    int         track = 0;
    char        drive = 0;
    std::string rawMode, rawPos;
    long long firstSector = -1, lastSector = -1;
    long long renderedFrames = 0;
    unsigned renderRate = 0;
    int renderChannels = 0, renderBits = 0, renderContainerBits = 0;
    std::string renderBackend, renderFormat, renderEndpoint, renderEndpointName;
    double startDb = 0.0, volumeDb = 0.0, volumeDbObserved = 0.0;

    bool usesSharedPcm() const { return renderBackend == "wasapi-shared"; }
    bool resamples() const { return renderRate != 0 && renderRate != 44100; }
    const char* transport() const { return renderBackend.empty() ? "mci" : usesSharedPcm() ? "shared-cdda" : "cdda"; }
    const char* outputBackend() const { return renderBackend.empty() ? "mci" : renderBackend.c_str(); }
    const char* outputAccess() const {
        if (usesSharedPcm()) return "shared";
        if (renderBackend == "wasapi-exclusive") return "exclusive";
        return "";
    }
    bool canSeek() const { return renderRate > 0 && opened && (playing || paused); }
    long long lengthFrames() const { return (lastSector - firstSector) * 588; }
    double durationSeconds() const { return renderRate ? lengthFrames() / 44100.0 : lenMs / 1000.0; }
    double positionSeconds() const { return renderRate ? renderedFrames / 44100.0 : posMs / 1000.0; }
    const char* bitPerfect() const { return resamples() || volumeDbObserved != 0.0 ? "no" : "unknown"; }
    const char* bitPerfectWhy() const {
        if (volumeDbObserved != 0.0) return "CD 播放已应用软件音量调整。";
        if (resamples()) return "CD 音频为适配输出端点进行了采样率转换。";
        if (usesSharedPcm()) return "Windows 共享混音，未核验 DAC 的硬件时钟与逐位输出。";
        return renderRate ? "CD 音频保持源采样率，未核验 DAC 的硬件时钟与逐位输出。"
                          : "Windows MCI 光盘播放，未测量实际输出端点。";
    }
    std::string error;
};

class CdaMciPlayer {
public:
    using Command = std::function<bool(const char*, char*, unsigned long)>;
    explicit CdaMciPlayer(Command fixture = {}) : fixture_(std::move(fixture)) {}
    bool usesFixture() const { return (bool)fixture_; }
    ~CdaMciPlayer() { shutdown(); }
    CdaMciPlayer(const CdaMciPlayer&) = delete;
    CdaMciPlayer& operator=(const CdaMciPlayer&) = delete;

    std::string prepare(const std::string& cdaPath) {
        std::string letter;
        int track = 0;
        if (!parseCdaPath(cdaPath, letter, track))
            return "不是可识别的 .cda 路径（需要形如 H:\\Track01.cda）";
        using namespace std::chrono_literals;
        const bool explicitDisc = cdaPath.size() > 3 && cdaPath[1] == ':'
            && cdaPath.find_last_of("/\\") == 2;
        return call<std::string>([this, letter, track, explicitDisc](const std::atomic_bool& cancelled) {
            std::vector<char> drives;
            if (isCdRom(letter[0])) drives.push_back(letter[0]);
            for (char d = 'A'; !explicitDisc && d <= 'Z'; ++d)
                if (d != letter[0] && isCdRom(d)) drives.push_back(d);
            if (drives.empty())
                return std::string("找不到 CD-ROM 光驱；请确认光驱已接好并放入音频 CD");
            if (!explicitDisc && drives.size() > 1)
                return std::string("系统识别到多个光驱，请从目标光驱根目录选择 .cda 音轨。");
            std::string err;
            for (char d : drives) {
                if (cancelled.load()) break;
                err = prepareOnWorker(std::string(1, d), track, cancelled);
                if (err.empty()) return err;
            }
            return err;
        }, 6s, "光驱响应超时，请待光驱恢复就绪后重试");
    }

    std::string playPrepared() {
        using namespace std::chrono_literals;
        return call<std::string>([this](const std::atomic_bool& cancelled) {
            if (!opened_ || track_ <= 0 || cancelled.load()) return std::string("CD 轨道尚未就绪");
            return playOnWorker(cancelled);
        }, 6s, "光驱响应超时，请待光驱恢复就绪后重试");
    }

    bool pause() {
        using namespace std::chrono_literals;
        return call<bool>([this](const std::atomic_bool& cancelled) {
            if (!opened_) return false;
            if (paused_) return true;
            char pos[64]{};
            if (!mci("status rlcd position", pos, sizeof(pos))) return false;
            const auto before = msfToFrames(pos);
            if (before < startFrame_ || before >= endFrame_ || cancelled.load()) return false;
            if (!mci("pause rlcd", nullptr, 0)) return false;
            // MCICDA pause behaves like stop. Some drivers report a different
            // position after stopping, so accept only a nearby forward readback.
            auto frame = before;
            if (mci("status rlcd position", pos, sizeof(pos))) {
                const auto stopped = msfToFrames(pos);
                if (stopped >= before && stopped < endFrame_ && stopped - before <= 75) frame = stopped;
            }
            pausedFrame_ = frame;
            paused_ = true;
            return !cancelled.load();
        }, 2s, false);
    }

    bool resume() {
        using namespace std::chrono_literals;
        return call<bool>([this](const std::atomic_bool& cancelled) {
            if (!opened_) return false;
            char mode[64]{};
            if (!paused_) return mci("status rlcd mode", mode, sizeof(mode)) && std::string(mode) == "playing";
            if (pausedFrame_ < startFrame_ || pausedFrame_ >= endFrame_ || cancelled.load()) return false;
            // MCICDA does not support MCI_RESUME. Reissue PLAY in absolute MSF,
            // with an explicit end boundary so resuming never spills into the next track.
            const auto from = formatMsf(pausedFrame_);
            const auto to = formatMsf(endFrame_);
            const auto command = "play rlcd from " + from + (track_ < tracks_ ? " to " + to : "");
            mayHaveAudio_.store(true);
            if (cancelled.load()) return false;
            if (mci(command.c_str(), nullptr, 0) && confirmAdvance(pausedFrame_, cancelled, 1800ms)) {
                paused_ = false;
                return true;
            }
            // A driver may return success without starting, or finish late after
            // the HTTP deadline. Retire any possible late audio before returning.
            if (!mci("stop rlcd", nullptr, 0)) closeOnWorker();
            return false;
        }, 4s, false);
    }
    bool mayHaveAudio() const { return mayHaveAudio_.load(); }

    bool close() {
        using namespace std::chrono_literals;
        return closeWithWait(2s);
    }

    void requestClose() {
        closeWithWait(std::chrono::milliseconds::zero());
    }

    CdaState state() {
        using namespace std::chrono_literals;
        return call<CdaState>([this](const std::atomic_bool&) {
            CdaState s;
            s.opened = opened_;
            // Absolute MSF includes the standard two-second lead-in.
            s.firstSector = startFrame_ - 150;
            s.lastSector = endFrame_ - 150;
            s.track  = track_;
            s.drive  = drive_;
            s.tracks = tracks_;
            s.paused = paused_;
            if (track_ > 0) s.title = cda_track_name(track_);
            if (!opened_) return s;
            char buf[64] = {0};
            if (mci("status rlcd mode", buf, sizeof(buf))) {
                s.rawMode = buf;
                s.playing = (s.rawMode == "playing");
            }
            char pbuf[64] = {0};
            if (mci("status rlcd position", pbuf, sizeof(pbuf))) {
                s.rawPos = pbuf;
                const auto abs = msfToFrames(pbuf);
                s.posMs = framesToMs(abs > startFrame_ ? abs - startFrame_ : 0);
            }
            if (!fixture_ && !paused_ && s.playing) {
                const auto frame = msfToFrames(s.rawPos.c_str());
                if (frame > lastForwardFrame_ && frame < endFrame_) {
                    lastForwardFrame_ = frame;
                    lastForwardAt_ = std::chrono::steady_clock::now();
                } else if (std::chrono::steady_clock::now() - lastForwardAt_ >= 2500ms) {
                    mci("stop rlcd", nullptr, 0);
                    s.playing = false;
                    s.rawMode = "stalled";
                    playbackError_ = "Windows 光驱停止推进音轨。";
                }
            }
            s.error = playbackError_;
            if (paused_) s.posMs = framesToMs(pausedFrame_ - startFrame_);
            s.lenMs = endFrame_ > startFrame_ ? framesToMs(endFrame_ - startFrame_) : 0;
            return s;
        }, 600ms, CdaState{});
    }

    void shutdown() {
        {
            std::lock_guard<std::mutex> lk(mx_);
            if (!th_.joinable()) return;
            quit_ = true;
        }
        cv_.notify_all();
        th_.join();
    }

    static bool parseCdaPath(const std::string& p, std::string& letter, int& track) {
        if (p.size() < 4) return false;
        const size_t dot = p.find_last_of('.');
        if (dot == std::string::npos) return false;
        std::string ext = p.substr(dot);
        for (auto& c : ext) c = (char)std::tolower((unsigned char)c);
        if (ext != ".cda") return false;
        letter = std::string(1, (char)std::toupper((unsigned char)p[0]));
        const size_t slash = p.find_last_of("\\/");
        const std::string base = (slash == std::string::npos) ? p : p.substr(slash + 1);
        // 取**最后一段连续数字**：上传链路会把文件名存成
        // <hash>-<字节数>-Track01.cda，第一段数字是 hash/字节数，不是轨道号。
        int last = 0, cur = 0;
        bool have = false, inRun = false;
        for (char c : base) {
            if (c >= '0' && c <= '9') {
                if (!inRun) { cur = 0; inRun = true; }
                cur = cur > 99 ? 100 : cur * 10 + (c - '0');
                last = cur;
                have = true;
            } else {
                inRun = false;
            }
        }
        if (!have) return false;
        track = last;
        return track >= 1 && track <= 99;
    }

private:
    bool closeWithWait(std::chrono::milliseconds timeout) {
        if (closeQueued_.exchange(true)) return false;
        return call<bool>([this](const std::atomic_bool&) {
            const bool stopped = closeOnWorker();
            closeQueued_.store(false);
            return stopped;
        }, timeout, false, true);
    }

    bool closeOnWorker() {
        if (opened_) {
            const bool stopped = mci("stop rlcd", nullptr, 0);
            const bool closed = mci("close rlcd", nullptr, 0);
            if (closed) opened_ = false;
            if (!stopped && !closed && mayHaveAudio_.load()) return false;
        }
        paused_ = false;
        mayHaveAudio_.store(false);
        return true;
    }

    template<class T, class F>
    T call(F fn, std::chrono::milliseconds timeout, T fallback, bool mustRun = false) {
        ensureThread();
        auto cancelled = std::make_shared<std::atomic_bool>(false);
        auto task = std::make_shared<std::packaged_task<T()>>(
            [fn=std::move(fn), cancelled, fallback, mustRun] {
                return (mustRun || !cancelled->load()) ? fn(*cancelled) : fallback;
            });
        auto result = task->get_future();
        {
            std::lock_guard<std::mutex> lock(mx_);
            if (quit_ || (!mustRun && q_.size() >= 4)) return fallback;
            q_.push_back([task] { (*task)(); });
        }
        cv_.notify_all();
        if (mustRun && timeout == std::chrono::milliseconds::zero()) return fallback;
        if (result.wait_for(timeout) != std::future_status::ready) {
            cancelled->store(true);
            return fallback;
        }
        return result.get();
    }
    void ensureThread() {
        std::lock_guard<std::mutex> lk(mx_);
        if (th_.joinable()) return;
        th_ = std::thread([this] {
            MSG msg;
            PeekMessageA(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
            for (;;) {
                std::function<void()> job;
                {
                    std::unique_lock<std::mutex> lk2(mx_);
                    cv_.wait(lk2, [&] { return quit_ || !q_.empty(); });
                    if (quit_ && q_.empty()) return;
                    job = std::move(q_.front());
                    q_.pop_front();
                }
                job();
                while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&msg);
                    DispatchMessageA(&msg);
                }
            }
        });
    }

    std::string prepareOnWorker(const std::string& letter, int track, const std::atomic_bool& cancelled) {
        if (!closeOnWorker()) return "Windows 尚未结束上一条 CD 播放";
        if (cancelled.load()) return "光驱响应超时";
        char buf[512] = {0};
        char cmd[256];
        std::snprintf(cmd, sizeof(cmd), "open %s: type cdaudio alias rlcd", letter.c_str());
        if (!mci(cmd, buf, sizeof(buf))) return std::string("打开 CD 设备失败：") + buf;
        opened_ = true;
        if (cancelled.load()) { closeOnWorker(); return "光驱响应超时"; }
        // cdaudio 默认时间格式是 TMSF（轨:分:秒:帧），而下面用 msfToMs 解析
        // 的是 MSF（分:秒:帧）。必须先确认格式，不能把 TMSF 当作绝对位置解析。
        if (!mci("set rlcd time format msf", buf, sizeof(buf))) {
            closeOnWorker();
            return std::string("设置 CD 绝对位置格式失败：") + buf;
        }
        tracks_ = 0;
        if (mci("status rlcd number of tracks", buf, sizeof(buf))) tracks_ = std::atoi(buf);
        if (tracks_ <= 0) { mci("close rlcd", nullptr, 0); opened_ = false; return "光驱读不到音轨目录，请确认放入的是可读取的音乐 CD。"; }
        if (track > tracks_) {
            closeOnWorker();
            return "CD 上没有请求的第 " + std::to_string(track) + " 轨";
        }
        char start[64] = {0}, end[64] = {0};
        const bool lastTrack = track == tracks_;
        std::snprintf(cmd, sizeof(cmd), "status rlcd position track %d", track);
        if (!mci(cmd, start, sizeof(start))) { mci("close rlcd", nullptr, 0); opened_ = false; return "取轨道起点失败"; }
        if (track < tracks_) {
            std::snprintf(cmd, sizeof(cmd), "status rlcd position track %d", track + 1);
            if (!mci(cmd, end, sizeof(end))) { mci("close rlcd", nullptr, 0); opened_ = false; return "取轨道终点失败"; }
        } else {
            std::snprintf(cmd, sizeof(cmd), "status rlcd length track %d", track);
            if (!mci(cmd, end, sizeof(end))) { closeOnWorker(); return "取末轨时长失败"; }
        }
        if (cancelled.load()) { closeOnWorker(); return "光驱响应超时"; }
        track_ = track;
        drive_ = letter[0];
        paused_ = false;
        playbackError_.clear();
        startFrame_ = msfToFrames(start);
        const auto endOrLength = msfToFrames(end);
        endFrame_ = endOrLength + (lastTrack ? startFrame_ : 0);
        if (startFrame_ < 0 || endOrLength < 0 || endFrame_ <= startFrame_) {
            closeOnWorker();
            return "光驱返回了无效的音轨时间范围";
        }
        return {};
    }

    std::string playOnWorker(const std::atomic_bool& cancelled) {
        char cmd[256];
        char buf[512] = {0};
        const int track = track_;
        // In MSF, "from 2" means 02:00:00. Select TMSF before using track numbers.
        if (!mci("set rlcd time format tmsf", buf, sizeof(buf))) {
            closeOnWorker();
            return std::string("设置 CD 轨号播放格式失败：") + buf;
        }
        // 单轨 = from N to N+1，最后一轨从轨头播到碟尾。
        if (track < tracks_) std::snprintf(cmd, sizeof(cmd), "play rlcd from %d to %d", track, track + 1);
        else                 std::snprintf(cmd, sizeof(cmd), "play rlcd from %d", track);
        // Publish possible audio ownership before the cancellation check. A late
        // MCI open may close without blocking safe digital playback; a possible
        // late play command must still be acknowledged closed first.
        mayHaveAudio_.store(true);
        if (cancelled.load()) { closeOnWorker(); return "光驱响应超时"; }
        if (!mci(cmd, buf, sizeof(buf))) {
            closeOnWorker();
            return std::string("播放第 ") + std::to_string(track) + " 轨失败：" + buf;
        }
        if (cancelled.load()) { closeOnWorker(); return "光驱响应超时"; }
        // The submitted boundaries are already resolved. Restore absolute MSF for state().
        if (!mci("set rlcd time format msf", buf, sizeof(buf))) {
            closeOnWorker();
            return std::string("恢复 CD 进度格式失败：") + buf;
        }
        if (cancelled.load()) { closeOnWorker(); return "光驱响应超时"; }
        if (!fixture_ && !confirmAdvance(startFrame_, cancelled, std::chrono::milliseconds(3400))) {
            closeOnWorker();
            return "Windows 光驱已接受命令，但未能确认音轨持续播放。";
        }
        return {};
    }

    bool confirmAdvance(long long first, const std::atomic_bool& cancelled, std::chrono::milliseconds timeout) {
        using namespace std::chrono_literals;
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        auto previous = first;
        int advances = 0;
        while (!cancelled.load() && std::chrono::steady_clock::now() < deadline) {
            char mode[64]{}, position[64]{};
            if (mci("status rlcd mode", mode, sizeof(mode)) && std::string(mode) == "playing"
                && mci("status rlcd position", position, sizeof(position))) {
                const auto frame = msfToFrames(position);
                if (frame > previous && frame < endFrame_ && !cancelled.load()) {
                    previous = frame;
                    if (++advances == 2) {
                        lastForwardFrame_ = frame;
                        lastForwardAt_ = std::chrono::steady_clock::now();
                        playbackError_.clear();
                        return true;
                    }
                }
            }
            std::this_thread::sleep_for(100ms);
        }
        return false;
    }

    bool isCdRom(char letter) const {
        if (fixture_) return letter == 'X' || letter == 'Z';
        const char root[4] = { letter, ':', '\\', 0 };
        return GetDriveTypeA(root) == DRIVE_CDROM;
    }
    bool mci(const char* cmd, char* out, DWORD outLen) {
        if (fixture_) return fixture_(cmd,out,outLen);
        const MCIERROR e = mciSendStringA(cmd, out, outLen, nullptr);
        if (e != 0) {
            if (out && outLen) {
                char why[200] = {0};
                mciGetErrorStringA(e, why, sizeof(why));
                std::snprintf(out, outLen, "%s", why);
            }
            return false;
        }
        return true;
    }
    static long long msfToFrames(const char* s) {
        int m = 0, sec = 0, f = 0;
        char tail{};
        if (std::sscanf(s, "%d:%d:%d%c", &m, &sec, &f, &tail) != 3
            || m < 0 || sec < 0 || sec >= 60 || f < 0 || f >= 75) return -1;
        return (m * 60LL + sec) * 75 + f;
    }

    static long long framesToMs(long long frames) { return frames * 1000 / 75; }

    static std::string formatMsf(long long frame) {
        char value[32];
        std::snprintf(value, sizeof(value), "%02lld:%02lld:%02lld", frame / 4500, frame / 75 % 60, frame % 75);
        return value;
    }

    const Command fixture_;
    std::thread th_;
    char drive_ = 0;
    std::atomic_bool mayHaveAudio_{false}, closeQueued_{false};
    std::mutex mx_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> q_;
    bool quit_ = false;
    bool opened_ = false;
    bool paused_ = false;
    int  track_ = 0;
    int  tracks_ = 0;
    long long startFrame_ = 0;
    long long endFrame_ = 0;
    long long pausedFrame_ = 0;
    long long lastForwardFrame_ = 0;
    std::chrono::steady_clock::time_point lastForwardAt_;
    std::string playbackError_;
};

}  // namespace rta::audio
