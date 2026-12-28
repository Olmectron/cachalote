// When the program's next field begins. A field that begins as soon as it can puts its picture in a queue for the screen, and what's pressed is seen as
// many pictures later as there are in it: four or five where there's time to spare. So each one waits: it begins, and the controllers are read, as late as
// its picture will still be there when the screen takes it. How long that is before is what the last pictures needed, from their beginning until the chip
// had them done
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

#include "../src/gx/paint.h"

struct Pace {
    using Ticks = double;
    // second: in ticks
    explicit Pace(Ticks second) : field(second / 60), least_guard(second / 1000), spare(second / 1000), guard(least_guard) {}
    // ---- the screen's times: each one it says it is, smoothed
    void screen(u64 now) {
        std::lock_guard l(mutex);
        if (seen < FIRST) {  // (how far apart they are: the one in the middle of the first)
            if (seen++) gaps[seen - 2] = now - at;
            at = now;
            if (seen < FIRST) return;
            std::nth_element(gaps, gaps + (FIRST - 1) / 2, gaps + FIRST - 1), each = gaps[(FIRST - 1) / 2];
            each /= std::max(1l, std::lround(each / field));  // (told only when there's another picture, it may be every other one)
            step = std::max(1l, std::lround(field / each));
            return;
        }
        const long n = std::max(1l, std::lround((now - at) / each));
        at += n * each, count += n;
        const Ticks off = now - at;
        stray = std::max(stray, std::abs(off));
        if (std::abs(off) > each / 4) {  // (another screen; or this was told late)
            if (++astray > 8) at += off, astray = 0;
            return;
        }
        astray = 0, at += off / 8, each += off / n / 256;
    }
    // ---- the painter's
    s64 done(const Sent &p) {  // how many of the screen's times it's late
        std::lock_guard l(mutex);
        if (seen < FIRST || !p.began) return 0;
        // The first time the screen would take it, by when it's done; and by the others that are there yet
        s64 taken = count + (s64)std::ceil((p.ready + guard - at) / each);
        if (p.before) {
            const Ticks times = (p.sent - at) / each;
            const s64 next = count + (s64)std::ceil(times);
            // (just after one of the screen's times it may be about to take them: they aren't in the way unless that's how it always is)
            const bool about_to = times - std::floor(times) < 0.15 && doubts < 8;
            doubts += about_to;
            // (the last one had to be taken already, and wasn't: it must be there sooner than we think)
            if (!about_to && shown < next) guard = std::min(guard + each / 32, each / 4);
            taken = std::max(taken, next + (s64)p.before * step - about_to * step);
        } else doubts = 0;
        guard = std::max(guard - each / 65536, least_guard);
        shown = std::max(shown + 1, taken), shown_number = p.number;
        const s64 awaited = aim[p.number % AIMS];
        const bool missed = working && shown > awaited;
        late += missed, queued += p.before;
        held += at + (shown - count) * each - p.began, pictures++;
        last = p.number, ready = p.ready, chip = p.chip;
        const Ticks cost = std::max(0.0, (double)(p.alone - p.began) - p.blocked);
        if (cost - chip > 2 * field) return 0;  // (a load)
        costs[cost_at++ % COSTS] = cost;
        if (cost_at < 16) return 0;
        // A program that takes nearly all of a field has some in a row that take more, and each picture that's late is one less: it's let go ahead by what they
        // need. What it hasn't used in eight seconds it loses
        const Ticks left = at + (awaited - count) * each - p.ready - guard;
        if (busy < 0.75 * field) ahead -= std::min(ahead, field / 300);
        else if (missed && !full() && p.number - grown > 15) ahead = std::clamp(ahead - 2 * left + field / 8, ahead, 2 * field), grown = p.number;
        if (working) unused = std::min(unused, left);
        if (++looked >= COSTS) {
            if (unused > 0) ahead -= std::min(ahead, std::max(unused / 2, field / 16));
            looked = 0, unused = 4 * field;
        }
        // (the two in eight seconds that took longest don't count: they'd be late, and all the others sooner than they must)
        const u32 n = std::min<u32>(cost_at, COSTS), out = n > COSTS / 2 ? 2 : 1;
        float top[3] = {};
        for (u32 k = 0; k < n; k++) { float c = costs[k]; for (float &t : top) if (c > t) std::swap(c, t); }
        most = top[out];
        const Ticks want = most + guard + spare + ahead;
        // (while it comes back a field is that much longer: the sound can be played as much slower, `sound::put`)
        lead = want > lead ? want : lead - std::min(lead - want, field / 150);
        working = true;
        return shown - awaited;
    }
    // ---- the program's: when the next field begins, in ticks; 0: now. number: that of its picture
    u64 next(u32 number, u64 now) {
        std::lock_guard l(mutex);
        // (what the program takes of a field, of the last ones)
        if (const Ticks took = now - began; began && took < 2 * field) busy += (took - busy) / 32;
        const u64 begins = working ? place(number, now) : 0;
        return began = std::max(begins, now), begins;
    }
    // What was measured since the last time it was asked: from a picture's beginning to the screen, in ticks; how many were late; and how many others were
    // before each
    struct Told { double held, before; u32 late; Ticks lead, guard, each, stray, ahead; };  // (stray: how far one of the screen's times was from where it was awaited)
    Told told() {
        std::lock_guard l(mutex);
        const u32 n = std::max(1u, pictures);
        const Told t{held / n, (double)queued / n, late, lead, guard, each, stray, ahead};
        held = stray = 0, pictures = late = queued = 0;
        return t;
    }

private:
    u64 place(u32 number, u64 now) {
        s64 n = std::max(aimed + step, shown + (s64)(s32)(number - shown_number) * step);
        Ticks begins = at + (n - count) * each - lead;
        // The chip can't make sixty a second: whatever begins as if it could waits for it, behind those of before. So it begins to be there when the chip is free
        if (full()) {
            const Ticks free = ready + (s32)(number - 1 - last) * chip - (most - chip + spare);
            if (free > begins) n += std::lround((free - begins) / (step * each)) * step, begins = free;
        }
        const Ticks behind = now - begins;
        if (behind > step * each) n += (s64)(behind / (step * each)) * step;  // (it won't be for that one any more)
        aimed = n, aim[number % AIMS] = n;
        return begins > now ? (u64)begins : 0;
    }
    bool full() const { return chip > 0.95 * field; }
    static constexpr u32 FIRST = 16, AIMS = 64, COSTS = 512;
    // a sixtieth of a second; how long before the screen takes it a picture must be done, at least; what's left over; and that first as it was found to be
    const Ticks field, least_guard, spare;
    Ticks guard;
    Ticks lead = 0, each = 0, ahead = 0, unused = 0;
    Ticks most = 0, ready = 0, chip = 0;  // what a picture needed lately at most, by itself; when the chip is done with the last one sent, and how long it takes for each
    u32 last = 0;
    u64 began = 0;
    Ticks busy = 0;
    long step = 1;  // the screen's times for each picture
    std::mutex mutex;
    Ticks at = 0, stray = 0, gaps[FIRST];
    s64 count = 0, shown = 0, aimed = 0, aim[AIMS]{};
    u32 seen = 0, astray = 0, shown_number = 0, cost_at = 0, doubts = 0, pictures = 0, late = 0, queued = 0, grown = 0, looked = 0;
    double held = 0;
    float costs[COSTS];
    bool working = false;
};
