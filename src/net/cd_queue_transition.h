#pragma once

// A digital renderer cannot start MCI itself: the MCI transition needs
// sessionMx, and stopping a digital session may be joining that same thread.
namespace cd_queue_transition {

struct Entry {
    QItem item;
    size_t index;
    uint64_t epoch;
    PlayParams digital;
    bool alreadyPlaying;
};

static std::mutex inboxMutex;
static std::condition_variable_any inboxReady;
static std::optional<Entry> inbox;

// Caller holds the queue lock. Prefer the current/explicit slot for identical entries.
static std::optional<size_t> find_locked(const QItem& item, size_t preferred) {
    if (preferred < g_q.items.size() && g_q.items[preferred].same(item)) return preferred;
    const auto found = std::find_if(g_q.items.begin(), g_q.items.end(),
        [&](const QItem& entry) { return entry.same(item); });
    if (found == g_q.items.end()) return std::nullopt;
    return static_cast<size_t>(found - g_q.items.begin());
}

// This runs on the CD reader. Queue choice is fixed once the next sectors
// enter the output pipeline. Do not take sessionMx or perform disk writes here.
static rta::audio::CdaPcmPlayer::Continuation contiguous_audio(char drive) {
    struct Successor {
        QItem item;
        size_t index = 0;
    };
    const auto pending = std::make_shared<Successor>();
    return {
        [drive, pending](int nextTrack) {
            if (!g_cdActive.load()) return false;
            std::string current;
            { std::lock_guard<std::mutex> state(g_ps.mtx); current = g_cdPath; }
            std::lock_guard<std::mutex> queue(g_q.mtx);
            const auto at = find_locked(QItem(current), g_q.index);
            if (!at || g_q.repeat == 2 || *at + 1 >= g_q.items.size()) return false;
            const auto& candidate = g_q.items[*at + 1];
            std::string nextDrive;
            int candidateTrack = 0;
            if (!rta::audio::CdaMciPlayer::parseCdaPath(candidate.path, nextDrive, candidateTrack)
                || nextDrive.size() != 1 || nextDrive[0] != drive || candidateTrack != nextTrack) return false;
            pending->item = candidate;
            pending->index = *at + 1;
            return true;
        },
        [pending] {
            {
                std::lock_guard<std::mutex> queue(g_q.mtx);
                if (const auto at = find_locked(pending->item, pending->index)) g_q.index = *at;
            }
            std::lock_guard<std::mutex> state(g_ps.mtx);
            g_cdPath = pending->item.path;
            g_ps.mobileHandoffEpoch.fetch_add(1);
        },
    };
}

static void use_open_output(PlayParams& p, const rta::audio::CdaState& disc) {
    if (!disc.renderRate) return;
    p.backend = disc.renderBackend == "wasapi-exclusive" ? "wasapi" : disc.renderBackend;
    p.device = disc.renderEndpoint;
    p.deviceSpecified = true;
    p.volume = disc.volumeDb;
}

static void attach(const QItem& item, size_t index, const PlayParams& p) {
    queue_save();
    schedule_cd_queue(item, index, g_ps.sessionStopEpoch.load(), p, true);
}

// Caller holds sessionMx. A successful standalone play remains standalone unless
// this exact track is in the current user queue.
static std::string start_selected(const QItem& item, int track, const PlayParams& p,
                                  size_t preferred = std::string::npos) {
    const auto response = start_cd_locked(item.path, track, p);
    if (!g_cdActive.load() || !rta::net::json_parse(response)["ok"].b) return response;
    std::optional<size_t> index;
    {
        std::lock_guard<std::mutex> queue(g_q.mtx);
        index = find_locked(item, preferred == std::string::npos ? g_q.index : preferred);
        if (index) g_q.index = *index;
    }
    if (index) attach(item, *index, p);
    return response;
}

static bool same_epoch(uint64_t epoch) {
    return !g_exitReq.load() && g_ps.sessionStopEpoch.load() == epoch;
}

static void follow(Entry entry, std::stop_token stop) {
    PlayParams cdOutput = entry.digital;
    while (!stop.stop_requested()) {
        std::string drive;
        int track = 0;
        if (!rta::audio::CdaMciPlayer::parseCdaPath(entry.item.path, drive, track)) return;
        if (!entry.alreadyPlaying) {
            std::lock_guard<std::mutex> session(g_ps.sessionMx);
            if (!same_epoch(entry.epoch)) return;
            {
                std::lock_guard<std::mutex> queue(g_q.mtx);
                if (g_q.index != entry.index || entry.index >= g_q.items.size()
                        || !g_q.items[entry.index].same(entry.item)) return;
            }
            const auto response = rta::net::json_parse(start_cd_locked(entry.item.path, track, cdOutput));
            if (!response["ok"].b) {
                std::lock_guard<std::mutex> state(g_ps.mtx);
                g_ps.error = response["error"].s();
                return;
            }
            entry.epoch = g_ps.sessionStopEpoch.load();
            queue_save();
        }

        const auto ended = [&](const rta::audio::CdaState& disc) {
            return disc.opened && disc.track == track && !disc.paused && disc.error.empty()
                && disc.rawMode == "stopped" && (disc.renderRate
                    ? disc.lengthFrames() > 0 && disc.renderedFrames == disc.lengthFrames()
                    : disc.lenMs > 0 && disc.posMs + 375 >= disc.lenMs);
        };
        while (!stop.stop_requested() && same_epoch(entry.epoch) && g_cdActive.load()) {
            const auto disc = cd_state();
            if (!disc.error.empty()) return;
            if (ended(disc) || (disc.opened && disc.track != track)) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(disc.renderRate ? 24 : 160));
        }
        std::lock_guard<std::mutex> session(g_ps.sessionMx);
        if (stop.stop_requested() || !same_epoch(entry.epoch) || !g_cdActive.load()) return;
        const auto active = cd_snapshot();
        const auto& finished = active.disc;
        if (finished.opened && finished.track != track) {
            // The reader promoted a contiguous track while retaining its output.
            if (active.path.empty() || !finished.error.empty()) return;
            entry.item = QItem(active.path);
            entry.alreadyPlaying = true;
            queue_save();
            play_log("CDQUEUE_CONTIGUOUS file=" + active.path + " endpoint=" + finished.renderEndpoint);
            continue;
        }
        if (active.path != entry.item.path || !ended(finished)) return;

        size_t next;
        QItem target;
        {
            std::lock_guard<std::mutex> queue(g_q.mtx);
            const auto playing = find_locked(entry.item, g_q.index);
            if (!playing) return;
            if (g_q.repeat == 2) next = *playing;
            else if (*playing + 1 < g_q.items.size()) next = *playing + 1;
            else if (g_q.repeat == 1 || g_q.repeat == 3) next = 0;
            else return;
            target = g_q.items[next];
        }
        if (!close_cd_locked("queue-eof")) return;
        auto& ps = g_ps;
        ps.session_stop_join_locked();
        {
            std::lock_guard<std::mutex> queue(g_q.mtx);
            if (next >= g_q.items.size() || !g_q.items[next].same(target)) return;
            g_q.index = next;
        }
        use_open_output(cdOutput, finished);
        if (rta::audio::lowerExt(target.path) == ".cda") {
            entry.item = std::move(target);
            entry.index = next;
            entry.epoch = ps.sessionStopEpoch.load();
            entry.alreadyPlaying = false;
            continue;
        }
        use_open_output(entry.digital, finished);
        entry.digital.file = target.path;
        entry.digital.queueIndex = next;
        entry.digital.workbenchResume = -1.0;
        entry.digital.workbenchPaused = false;
        entry.digital.workbenchStrict = false;
        entry.digital.mobileHandoffId.clear();
        entry.digital.volume = cdOutput.volume;
        establish_session_params_locked(entry.digital);
        queue_save();
        ps.seekReq.store(-1.0); ps.pauseReq.store(false); ps.paused.store(false);
        ps.played.store(0); ps.total.store(0); ps.playing.store(true);
        ps.th = std::thread(queue_thread, entry.digital, next);
        return;
    }
}

static std::jthread& worker() {
    static std::jthread thread([](std::stop_token stopped) {
        for (;;) {
            std::unique_lock<std::mutex> lock(inboxMutex);
            if (!inboxReady.wait(lock, stopped, [] { return inbox.has_value(); })) return;
            Entry next = std::move(*inbox);
            inbox.reset();
            lock.unlock();
            try { follow(std::move(next), stopped); }
            catch (const std::exception& failure) { play_log(std::string("CD_QUEUE_FAIL ") + failure.what()); }
        }
    });
    return thread;
}

static void shutdown() {
    auto& thread = worker();
    thread.request_stop();
    inboxReady.notify_all();
    if (thread.joinable()) thread.join();
}

} // namespace cd_queue_transition

static void schedule_cd_queue(QItem item, size_t index, uint64_t epoch, const PlayParams& digital, bool alreadyPlaying) {
    auto& thread = cd_queue_transition::worker();
    if (thread.get_stop_token().stop_requested() || g_exitReq.load()) return;
    {
        std::lock_guard<std::mutex> lock(cd_queue_transition::inboxMutex);
        cd_queue_transition::inbox = cd_queue_transition::Entry{std::move(item), index, epoch, digital, alreadyPlaying};
    }
    cd_queue_transition::inboxReady.notify_one();
}
