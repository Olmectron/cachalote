// How large the scene is drawn, so that the graphics chip keeps up: in quarters of a pixel for each of the console's. It goes down at once when the chip
// has no time left, and up when there's been plenty for a while. The chip is asked how long it worked, and that's compared with the time that passed: a
// program that's late by itself gains nothing from a smaller picture. How much of the work goes with the size is learned from each change.
#pragma once
#include <algorithm>
#include <atomic>
#include <utility>

#include "../common.h"

struct Sizer {
    static constexpr double FULL = 0.94, FITS = 0.86, ROOM = 0.70;  // of the chip's time: too much, all right for one step up, for several
    static constexpr u64 MS = 1000000, WINDOW = 130 * MS;
    u32 most = 4, now = 4;
    std::atomic<u32> least = 0;    // as small as it can be, 0: it's always the largest. Set from any thread
    std::atomic<u32> fixed = 0;    // for tests: this one
    std::atomic<u32> top = 4;      // what `most` is to be: the player chose another, or the console was put in its dock
    std::atomic<u32> changes = 0, seen = 4;
    double follows = 0.7;          // the part of the chip's time that goes with the pixels

    void start(u32 largest) { most = now = largest, want = largest, seen = largest, top = largest; }
    // ---- while painting: a place where all of the frame buffer is cleared, the only one where the size can change. True: it did
    bool cleared() {
        clears++;
        if (const u32 t = top; t != most) most = t, want = t, calm = 0, before.size = 0;
        const u32 to = fixed ? std::min<u32>(fixed, most) : least ? std::clamp<u32>(want, std::min<u32>(least, most), most) : most;
        if (to == now) return false;
        now = to, seen = to, changes++, since = 0;
        return true;
    }
    // ---- a picture the chip is done with: how long it worked, and when that was (ns). ahead: how many were already on their way
    void done(u64 worked, u64 at, u32 ahead) {
        if (!least || fixed) { want = most, since = 0, calm = 0; return; }
        if (since++ < ahead + 1) { from = at, sum = 0, pictures = 0, clears = 0; return; }  // (drawn at the size before)
        sum += worked, pictures++;
        if (at < from + WINDOW || pictures < 4) return;
        const u64 span = at - from;
        const double load = (double)sum / span, each = (double)sum / pictures;
        const bool scenes = clears * 2 >= pictures;
        from = at, sum = 0, pictures = 0, clears = 0;
        if (!scenes || span > 1000 * MS) return;  // (a menu of ours, or the program is loading)
        if (std::exchange(measured, true) == false && before.size && before.size != now) learn(each);
        const auto at_size = [&](u32 s) { return load * (1 - follows + follows * s * s / (now * now)); };
        if (load >= FULL) {
            if (now <= least) return;
            u32 to = now - 1;
            while (to > least && now - to < 3 && at_size(to) > 0.88) to--;
            if (up_at && at < up_at + 5000 * MS) wait = std::min(wait * 2, 60000 * MS);  // (that step up was too much)
            return go(to, each), up_at = 0, calm = 0, void();
        }
        if (up_at && at > up_at + 20000 * MS) wait = 2000 * MS, up_at = 0;
        if (now >= most || at_size(now + 1) > FITS) { calm = 0; return; }
        if ((calm += span) < wait) return;
        u32 to = now + 1;
        while (to < most && at_size(to + 1) <= ROOM) to++;
        go(to, each), up_at = at, calm = 0;
    }

private:
    struct { u32 size; double each; } before{};
    std::atomic<u32> want = 4;
    u32 since = 0, pictures = 0, clears = 0;
    u64 from = 0, sum = 0, calm = 0, wait = 2000 * MS, up_at = 0;
    bool measured = false;
    void go(u32 to, double each) { before = {now, each}, measured = false, want = to; }
    void learn(double each) {  // the same scene at two sizes, more or less: it counts for half
        const double r = (double)now / before.size, part = (1 - each / before.each) / (1 - r * r);
        follows = std::clamp(follows + (std::clamp(part, 0.0, 1.0) - follows) / 2, 0.15, 1.0);
    }
};
