#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

namespace rta::render {

// One producer on the playback thread. The writer owns neither the queue mutex
// nor any playback objects while it calls the filesystem.
class RenderLog {
public:
    static constexpr size_t capacity = 64;
    using Batch = std::array<std::string, capacity>;
    using Writer = std::function<void(const Batch&, size_t)>;

    explicit RenderLog(Writer writer) {
        try {
            worker_ = std::thread([this, writer = std::move(writer)] { consume(writer); });
        } catch (...) {
            // Telemetry is optional. Terminal errors are written by the caller.
        }
    }
    ~RenderLog() { finish(); }

    bool submit(std::string line) {
        std::unique_lock lock(mutex_, std::try_to_lock);
        if (!lock.owns_lock() || !worker_.joinable() || closing_ || count_ == capacity) {
            ++dropped_;
            return false;
        }
        pending_[count_++] = std::move(line);
        lock.unlock();
        ready_.notify_one();
        return true;
    }

    // Invoke after releasing the sink. Accepted records precede terminal events.
    void finish() {
        if (!worker_.joinable()) return;
        {
            std::lock_guard lock(mutex_);
            closing_ = true;
        }
        ready_.notify_one();
        worker_.join();
    }

    size_t dropped() const { return dropped_.load(); }

private:
    void consume(const Writer& writer) {
        Batch batch;
        for (;;) {
            size_t count = 0;
            {
                std::unique_lock lock(mutex_);
                ready_.wait(lock, [this] { return closing_ || count_ != 0; });
                if (count_ == 0) return;
                count = std::exchange(count_, 0);
                for (size_t i = 0; i < count; ++i) batch[i].swap(pending_[i]);
            }
            try {
                writer(batch, count);
            } catch (...) {
                dropped_.fetch_add(count);
            }
            for (size_t i = 0; i < count; ++i) batch[i].clear();
        }
    }

    std::mutex mutex_;
    std::condition_variable ready_;
    Batch pending_;
    size_t count_ = 0;
    bool closing_ = false;
    std::atomic<size_t> dropped_{0};
    std::thread worker_;
};

}  // namespace rta::render
