// Work that can wait for its end elsewhere: the disc's reading and what's written to storage, one thing after the other on a thread of its
// own. Without `background` (the PC's tests, which must do the same each time) it's done at once.
#pragma once
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

#include "platform.h"

struct Worker {
    bool background = false;
    void (*starts)() = plat_worker_starts;  // what the thread does first
    u64 *waited = &g_spent.disc;            // where the time spent waiting for it goes
    u64 post(std::function<void()> f) {  // its number, to wait for it
        if (!background) return f(), ++posted, done = posted;
        bool asleep;
        u64 n;
        {
            std::unique_lock l(mutex);
            if (!thread.joinable()) thread = std::thread([this] { run(); });
            jobs.push_back(std::move(f));
            asleep = sleeps, n = ++posted;
        }
        if (asleep) wake.notify_all();  // (a call to the system each; and who's woken needs the mutex)
        return n;
    }
    void wait(u64 job) {
        std::unique_lock l(mutex);
        if (done >= job) return;
        const u64 t0 = ticks_now();
        waiting++;
        wake.wait(l, [&] { return done >= job; });
        waiting--;
        *waited += ticks_now() - t0;
    }
    bool ended(u64 job) { std::unique_lock l(mutex); return done >= job; }
    void finish() { wait(posted); }
    u64 count() const { return posted; }  // the last one's number (only its owner posts)
    ~Worker() {
        if (!thread.joinable()) return;
        finish();
        { std::unique_lock l(mutex); over = true, wake.notify_all(); }
        thread.join();
    }

private:
    std::thread thread;
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::function<void()>> jobs;
    u64 posted = 0, done = 0;
    u32 waiting = 0;      // for a job's end
    bool sleeps = false;  // the thread, with nothing to do
    bool over = false;
    void run() {
        starts();
        for (std::unique_lock l(mutex);;) {
            sleeps = true;
            wake.wait(l, [&] { return over || !jobs.empty(); });
            sleeps = false;
            if (jobs.empty()) return;
            const auto f = std::move(jobs.front());
            jobs.pop_front();
            l.unlock(), f(), l.lock();
            done++;
            if (waiting) l.unlock(), wake.notify_all(), l.lock();
        }
    }
};
