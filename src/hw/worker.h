// Work that can wait for its end elsewhere: the disc's reading and what's written to storage, one thing after the other on a thread of its
// own. Without `background` (the PC's tests, which must do the same each time) it's done at once.
#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include "platform.h"

struct Worker {
    bool background = false;
    // One that's given small things all the time, whose ends are waited for. To sleep and be woken takes longer than most of them, so both sides look a while
    // before they sleep; the thread, while what's come lately came soon and no other Worker has anything to do, for that would wait for its core.
    bool quick = false;
    void (*starts)() = plat_worker_starts;  // what the thread does first
    u64 *waited = &g_spent.disc;            // where the time spent waiting for it goes
    const char *name = "waits for a worker";  // (what who waits for it does: common.h)
    Who who = THE_PROGRAM;
    // Whoever waits can do some of its work meanwhile, if that's made in parts: this does one, and says whether there was any. More of them may come at any time
    bool (*part)(void *of) = nullptr;
    void *of = nullptr;
    // Its number, to wait for it. (Only one thread posts)
    u64 post(std::function<void()> f) {
        const u64 n = posted.load(std::memory_order_relaxed);
        if (!background && !thread.joinable()) return f(), done = n + 1, posted = n + 1, n + 1;
        if (!thread.joinable()) jobs = std::make_unique<std::function<void()>[]>(MANY), thread = std::thread([this] { run(); });
        if (n - done.load(std::memory_order_acquire) >= MANY) wait(n + 1 - MANY);
        jobs[n % MANY] = std::move(f);
        if (!quick) busy++;
        posted = n + 1;
        if (sleeps) wake(comes);  // (a call to the system each)
        return n + 1;
    }
    void wait(u64 job) {
        if (ended(job)) return;
        const At at(who, name);
        const u64 t0 = ticks_now();
        for (u64 from = t0; quick && !ended(job) && ticks_now() - from < soon;) if (part && part(of)) from = ticks_now(); else rest();
        while (part && !ended(job)) {
            { std::unique_lock l(mutex); waiting++, ends.wait_for(l, std::chrono::microseconds(50), [&] { return done >= job; }), waiting--; }
            while (!ended(job) && part(of)) {}
        }
        if (!ended(job)) {
            std::unique_lock l(mutex);
            waiting++;
            ends.wait(l, [&] { return done >= job; });
            waiting--;
        }
        *waited += ticks_now() - t0;
    }
    bool ended(u64 job) const { return done.load(std::memory_order_acquire) >= job; }  // (programs ask again and again)
    bool looks() const { return quick && !sleeps && ended(count()); }  // it has nothing to do, and would have it at once
    void finish() { wait(posted); }
    u64 so_far() const { return posted.load(std::memory_order_acquire); }  // (for the thread: with all that was written before)
    u64 count() const { return posted.load(std::memory_order_relaxed); }  // the last one's number
    ~Worker() {
        if (!thread.joinable()) return;
        finish();
        over = true, wake(comes);
        thread.join();
    }

private:
    static constexpr u64 MANY = 1024;
    static inline std::atomic<u32> busy{0};  // what those that aren't quick have to do
    const u64 soon = ticks_second() / 25000;
    std::thread thread;
    std::mutex mutex;
    std::condition_variable comes, ends;
    std::unique_ptr<std::function<void()>[]> jobs;  // in a circle
    std::atomic<u64> posted{0}, done{0};
    std::atomic<u32> waiting{0};      // for a job's end
    std::atomic<bool> sleeps{false};  // the thread, with nothing to do
    std::atomic<bool> over{false};
    static void rest() {
#ifdef __aarch64__
        asm volatile("yield");
#endif
    }
    // (who's about to sleep has the mutex from its last look until it does)
    void wake(std::condition_variable &c) { { std::unique_lock l(mutex); } c.notify_all(); }
    void run() {
        starts();
        bool often = false;
        for (u64 n = done;; n++) {  // (some may have been done at once before)
            if (posted.load(std::memory_order_acquire) == n) {
                const u64 t0 = ticks_now();
                if (quick && often) while (posted.load(std::memory_order_acquire) == n && !busy.load(std::memory_order_relaxed) && ticks_now() - t0 < soon) rest();
                if (posted == n) {
                    std::unique_lock l(mutex);
                    sleeps = true;
                    comes.wait(l, [&] { return over || posted != n; });
                    sleeps = false;
                }
                if (posted == n) return;
                often = ticks_now() - t0 < 3 * soon;
            }
            { const auto f = std::exchange(jobs[n % MANY], nullptr); f(); }
            if (!quick) busy--;
            done = n + 1;
            if (waiting) wake(ends);
        }
    }
};
