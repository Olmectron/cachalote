// Vertices, read by two cores. The one that reads the commands writes down each primitive's; a helper on the painter's core, which has little to
// do, takes them a few at a time, and so does the first when it needs them all. What they come from (the program's memory, the commands) must stay
// as it is until `all`. Without a helper each is done at once.
#pragma once
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "../hw/platform.h"

struct Plan;
struct Vertices {
    const Plan *plan;
    const u32 *arrays;
    const u8 *from;
    u8 *out;
    u16 *indexes;
    u32 count, first, kind, mtx_a, mtx_b;
};

struct Share {
    static constexpr u32 MOST = 4096, BITE = 8;  // (counts only go up: a place is their rest by MOST)
    using Run = void (*)(void *with, const Vertices &v);
    Share(Run r, void *w) : run(r), with(w) {}
    ~Share() { helper(false); }
    void helper(bool on) {
        if (on == thread.joinable()) return;
        if (on) { over = false, thread = std::thread([this] { help(); }); return; }
        all();
        { std::unique_lock l(mutex); over = true, wake.notify_all(); }
        thread.join();
    }
    bool shared() const { return thread.joinable(); }
    bool busy() const { return added != done.load(std::memory_order_acquire); }
    void add(const Vertices &v) {
        if (!shared()) return run(with, v);
        if (added - done.load(std::memory_order_acquire) >= MOST) all();
        work[added++ % MOST] = v, weight += v.count + 8;
        if (weight > 600) publish();
    }
    bool one() { return ready.load(std::memory_order_acquire) != taken.load(std::memory_order_acquire) && some(); }  // a few of them, by whoever has nothing to do
    void all() {  // until all are read
        if (!busy()) return;
        publish();
        while (some()) {}
        while (busy()) plat_pause();  // (the helper is at its last few)
    }

private:
    const Run run;
    void *const with;
    Vertices work[MOST];
    // (what one core writes at each primitive or bite, away from what the other does)
    alignas(64) u32 added = 0;
    u32 weight = 0;
    std::atomic<u32> ready{0};
    std::atomic<bool> asleep{false};
    alignas(64) std::atomic<u32> taken{0};
    std::atomic<u32> done{0};
    alignas(64) std::thread thread;
    std::mutex mutex;
    std::condition_variable wake;
    bool over = false;
    void publish() {
        weight = 0, ready.store(added);
        if (!asleep.load()) return;
        { std::lock_guard l(mutex); }  // (now it's waiting, or awake again: and it doesn't wake to a mutex that's taken)
        wake.notify_one();
    }
    bool some() {
        u32 a = taken.load();
        for (;;) {
            const u32 to = ready.load(), n = std::min(to - a, BITE);
            if ((s32)(to - a) <= 0) return false;
            if (!taken.compare_exchange_weak(a, a + n)) continue;
            for (u32 k = 0; k < n; k++) run(with, work[(a + k) % MOST]);
            done.fetch_add(n, std::memory_order_release);
            return true;
        }
    }
    void help() {
        plat_share_starts();
        for (;;) {
            while (some()) {}
            std::unique_lock l(mutex);
            asleep = true;
            wake.wait(l, [&] { return over || taken.load() != ready.load(); });
            asleep = false;
            if (over) return;
        }
    }
};
