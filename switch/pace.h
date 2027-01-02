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
    void restart_timing() {
        std::lock_guard l(mutex);
        seen = astray = strays = twos = 0;
        working = false;
        cost_at = 0;
        aimed = shown = count;
        line = turn = 0;
        began = 0;
        own_clock = counted = waits = 0;
        fields = slower = 0;
        given_up = false;
    }
    // ---- the screen's times: each one it says it is, smoothed
    void screen(u64 now) {
        std::lock_guard l(mutex);
        // (it isn't at the pace it was: all begins again)
        const auto again = [&] { seen = astray = strays = twos = 0, working = false, cost_at = 0, aimed = shown = count; };
        if (const u32 r = rate; r != rate_was) rate_was = r, again();
        if (seen < FIRST) {  // (how far apart they are: the one in the middle of the first)
            if (seen++) gaps[seen - 2] = now - at;
            at = now;
            if (seen < FIRST) return;
            std::nth_element(gaps, gaps + (FIRST - 1) / 2, gaps + FIRST - 1), each = gaps[(FIRST - 1) / 2];
            each /= std::max(1l, std::lround(each / (rate ? 60 * field / rate : field)));  // (told only when there's another picture, it may be every other one)
            step = std::max(1l, std::lround(field / each));
            return;
        }
        const long n = std::max(1l, std::lround((now - at) / each));
        at += n * each, count += n;
        const Ticks off = now - at;
        stray = std::max(stray, std::abs(off));
        if (std::abs(off) > each / 4) {  // (another screen; or this was told late)
            if (++astray > 8) { at += off, astray = 0; if (++strays > 2) again(); }
            return;
        }
        if (twos = n == 2 && all ? twos + 1 : 0; twos > 90) return again();  // (it has half of the times it had)
        astray = strays = 0, at += off / 8, each += off / n / 256;
    }
    std::atomic<bool> all = false;  // each of the screen's times is told, not only those with another picture
    std::atomic<u32> rate = 0;  // how many times a second the screen is at, where that can be known; 0: it's measured
    // ---- for the pictures in between (src/gx/between.h). fills: they're asked for
    std::atomic<bool> fills = false;
    std::atomic<u32> limit = 1;           // how many there are to be in a field at most, or 0: as many as the screen's times
    std::atomic<bool> by_itself = false;  // fields don't begin by `next`, but by a clock of the program's own
    // Then: how long that clock's fields are, and what the program took of one, its waits for the painter aside. (Both in ticks)
    void by_clock(Ticks long_, Ticks took) {
        std::lock_guard l(mutex);
        its_own = long_;
        if (took < 4 * field) work += (std::max(took, 0.0) - work) / 32;
    }
    // A field's picture is shown now (0), or will be so many fields after the last one: by which of the screen's times it can be there, and how many of them
    // there are from one field to the next. That goes by a line through the last ones, as `screen` does: each comes a bit sooner or later
    Wish wish(u64 now, u32 fields) {
        std::lock_guard l(mutex);
        if (seen < FIRST) return {};
        if (!fields) {
            const Ticks off = now - line - turn, most = 4 * field;
            if (!line || std::abs(off) > most) line = now;
            else if (std::abs(off) > field) line = now, turn += std::min(off, field) / 16;
            else line += turn + 0.3 * off, turn += 0.03 * off;
            turn = std::clamp(turn, step * each / 2, most), asked = now;
            worst = std::clamp(now - line, worst * 0.99, field);  // (those of a field with much to paint come later than the others, each time)
            // (nearly as many each time: always as many, then, and one more now and then)
            // The program has to be slower by itself: one that only waits for its pictures to be shown would be held by those made for it, for good
            if (by_itself) {
                behind = work > (behind ? 0.98 : 1.01) * its_own;
                if (its_own > 0 && !behind) turn = std::min(turn, its_own);
            }
            const double times = turn / each;
            slow = by_itself || work > (slow ? 0.98 : 1.01) * field;
            whole = slow ? std::max(step, std::lround(times)) : step, free = slow && times > step && std::abs(times - whole) > (free ? 0.008 : 0.02) * whole;
        }
        const Ticks one = free ? turn : whole * each;
        const double less = limit ? std::max(1.0, (double)step / limit) : 1;  // (a screen at a hundred and twenty, for who wants sixty)
        return {(count + (line + fields * one + until + worst + guard - at) / each + 0.1) / less, (float)(one / each / less), !free};
    }
    // ---- the painter's
    s64 done(const Sent &p) {  // how many of the screen's times it's late
        std::lock_guard l(mutex);
        if (seen < FIRST) return 0;
        if (p.items) until += (std::clamp<Ticks>((double)p.ready - p.sent, 0, 4 * field) - until) / 16;  // (what it waited for a place isn't how late it was)
        if (!p.began) return 0;
        const long apart = p.items ? 1 : step;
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
            taken = std::max(taken, next + (s64)p.before * apart - about_to * apart);
        } else doubts = 0;
        guard = std::max(guard - each / 65536, least_guard);
        shown = std::max(shown + 1, taken), shown_number = p.number;
        const s64 awaited = aim[p.number % AIMS];
        const s64 by = shown - awaited;
        const bool missed = working && by > 0, itself = missed && awaited > excused;
        if (missed) excused = shown + step;  // (what follows a late one is late by it)
        late += missed, queued += p.before;
        // (with pictures in between, one that's a bit late now and then can have its time all the same: all of them are there one field sooner)
        const Ticks margin = at + (awaited - count) * each - p.ready - guard;
        if (!fills) extra = 0, needed = 0;
        else {
            if (itself) {
                if (p.number - needed > 8) times_late = p.number - needed < 900 ? times_late + 1 : 1;
                if (times_late > 2) extra = field;
                needed = p.number;
            }
            else if (extra > 0 && margin < extra) needed = p.number;
            if (extra > 0 && p.number - needed > 3600) extra = times_late = 0;
        }
        held += at + (shown - count) * each - p.began, pictures++;
        // (the program is awaited as if there had been one: were it held until these had their times, it would never be faster again)
        last = p.number, ready = p.ready, chip = p.chip, even = p.even;
        const Ticks cost = std::max(0.0, (double)(p.alone - p.began) - p.blocked);
        const Ticks own = p.own ? p.own : p.chip;
        if (cost - own > 2 * field) return odd = p.number, 0;  // (a load)
        Side &side = sides[p.number & 1];
        const Ticks before = side.cost();
        side.costs[side.at % 8] = cost, side.chips[side.at++ % 8] = own;
        costs[cost_at++ % COSTS] = cost;
        if (cost_at < 16) return 0;
        learn(cost, itself ? margin : margin - extra, began_before[p.number % AIMS], itself, p.number, before);
        // (the two in eight seconds that took longest don't count: that's for `floor` to say, if they're more than some)
        const u32 n = std::min<u32>(cost_at, COSTS), out = n > COSTS / 2 ? 2 : 1;
        float top[3] = {};
        for (u32 k = 0; k < n; k++) { float c = costs[k]; for (float &t : top) if (c > t) std::swap(c, t); }
        most = top[out];
        // What the heavy parts needed isn't forgotten in a pause or a menu: all but the dearest of each four seconds, for a minute. (Not the
        // first ones, which waited for each other)
        if (cost_at % PART == 0 && cost_at > PART) {
            float part[PART], *const which = part + PART - 1 - PART / 16;
            for (u32 k = 0; k < PART; k++) part[k] = costs[(cost_at - 1 - k) % COSTS];
            std::nth_element(part, which, part + PART), usual[cost_at / PART % PARTS] = *which;
        }
        // (and in a light part no more than half a field of either: nobody would thank it for that)
        const Ticks needs = most + guard + spare, known = std::max(*std::max_element(usual, usual + PARTS) + guard + spare, floor);
        const Ticks want = std::max(needs, std::min(known, busy < 0.75 * field ? needs + field / 2 : known));
        ahead = want - needs;
        // (while it comes back a field is that much longer: the sound can be played as much slower, `sound::put`)
        lead = want > lead ? want : lead - std::min(lead - want, field / 150);
        working = true;
        return by;
    }
    // ---- the program's: when the next field begins, in ticks; 0: now. number: that of its picture; waited: for the painter, in the one that ends
    u64 next(u32 number, u64 now, u64 waited = 0) {
        std::lock_guard l(mutex);
        // (what the program takes of a field, of the last ones)
        if (const Ticks took = now - began; began && took < 2 * field) busy += (took - busy) / 32;
        if (const Ticks took = (double)(now - began) - waited; began && took < 4 * field) work += (std::max(took, 0.0) - work) / 32;
        u64 begins = 0;
        if (given_up) own_clock = std::max(own_clock + field, now - field), begins = own_clock > now ? (u64)own_clock : 0;
        else if (working) begins = place(number, now);
        trust(now, begins > now ? begins - now : 0);
        return began = std::max(begins, now), begins;
    }
    // All of this is only to be there just in time. If a program that has time to spare goes slower for it, the screen isn't as it's taken to be (one that
    // shows each picture when it comes says nothing of when the next one can be): fields begin by a clock of their own, then, sixty a second.
    // Only where the screen may be such a one, the Switch 2: `may_follow`. On a Switch nothing of this is looked at
    bool may_follow = false;
    std::atomic<bool> given_up = false;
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
    void trust(Ticks now, Ticks wait) {
        if (!may_follow) return;
        waits += wait;
        if (++fields < 60) return;
        const Ticks took = now - counted, own = took - waits;
        const Ticks whole_of = fields * field;
        // (or faster than it should. By much, two seconds in a row; by little, eight)
        const bool spare_time = own < 0.9 * whole_of && chip < 0.9 * field, much = (took > 1.08 * whole_of && spare_time) || took < 0.94 * whole_of, little = took > 1.02 * whole_of && spare_time;
        slower = working && counted && (much || little) ? slower + (much ? 4 : 1) : 0;
        if (slower >= 8) given_up = true, own_clock = now;
        counted = now, waits = 0, fields = 0;
    }
    Ticks own_clock = 0, counted = 0, waits = 0;  // the last two: sixty fields: since when, and how much of that they were made to wait here
    u32 fields = 0, slower = 0;
    // The least a picture begins before its time, whatever the last ones needed: each one that's late is one less, and that's seen, so it's what the late ones
    // would have needed. It's given back little by little: when that's soon too much, twice the time goes by before the next try. One that takes half a field
    // more than most do is a load, and says nothing, nor do those behind it: unless there are eight a minute. A program that takes nearly all of a
    // field has some in a row that take more, and may have twice as much
    // left: before its time when it was done; had: how long before it was to begin
    // usually: what the last ones of its side took, for a program with two kinds
    void learn(Ticks cost, Ticks left, Ticks had, bool missed, u32 number, Ticks usually) {
        if (missed && !full()) {
            float last[PART], *const middle = last + PART / 2;
            const u32 n = std::min(cost_at, PART);
            for (u32 k = 0; k < PART; k++) last[k] = costs[(cost_at - 1 - k % n) % COSTS];
            std::nth_element(last, middle, last + PART);
            const bool load = cost > (two() ? usually : (Ticks)*middle) + field / 2;
            // (one after another without an end aren't loads, but what the program is like now: a film, some of whose pictures take much longer)
            if (load && number - told_of > RUN) loads = 1 + loads * std::exp(-(double)(number - told_of) / 3600), told_of = number;
            if (load) odd = number;
            if (load ? loads > 8 : number - odd > 8) {
                if (number - tried < patience && tried) patience = std::min(2 * patience, 8 * PATIENCE);
                more = number - since < PATIENCE / 6 && had >= floor && floor > 0 ? std::min(2 * more, field / 4) : field / 16;
                floor = std::max(floor, std::min(had - left + more, most + (busy < 0.75 * field ? 1 : 2) * field)), tried = 0;
            }
            since = number, unused = 4 * field;
            return;
        }
        unused = std::min(unused, left);
        if (number - since < patience) return;
        if (unused > 0 && floor > 0) floor -= std::min(floor, std::max(unused / 2, field / 32)), tried = number, patience = std::max(patience * 3 / 4, PATIENCE);
        since = number, unused = 4 * field;
    }
    u64 place(u32 number, u64 now) {
        s64 n = std::max(aimed + step, shown + (s64)(s32)(number - shown_number) * step);
        Ticks begins = at + (n - count) * each - lead - extra, soon = begins;
        const Ticks less = two() ? most - sides[number & 1].cost() : 0;
        // The chip can't make sixty a second: whatever begins as if it could waits for it, behind those of before. So it begins to be there when the chip is
        // free. And no later, even if one of the screen's times has to go by before it's taken: when each takes more than there is between two of them, some
        // are late whatever is done, and to wait for the next one with the chip idle would be to lose that too
        if (full()) {
            Ticks free = ready + (s32)(number - 1 - last) * chip - (most - chip + spare);
            if (two()) {
                const Side &mine = sides[number & 1], &next = sides[~number & 1];
                Ticks done = ready;  // (the chip with those of before)
                for (u32 k = last + 1; k < number && k < last + 8; k++) done += sides[k & 1].chip();
                // (and the next one begins after this: the dear one, that needs longer, isn't to wait for it)
                free = std::min(done - (mine.cost() - mine.chip() + spare), done + mine.chip() - (next.cost() - next.chip() + spare) - (mine.cost() - mine.chip()));
            }
            // (it won't be there for that time, then. One that only shows the last again needs less, and may be yet)
            if (free > begins) n += std::max(0l, std::lround((free - begins - less) / (step * each))) * step, begins = soon = free;
            else if ((even || two()) && chip > step * each) soon = free;
        }
        const Ticks behind = now - begins - less;
        if (behind > step * each + ahead) n += (s64)((behind - ahead) / (step * each)) * step;  // (it won't be for that one any more)
        aimed = n, aim[number % AIMS] = n, began_before[number % AIMS] = lead;
        return soon > now ? (u64)soon : 0;
    }
    bool full() const { return chip > 0.95 * field; }
    // A program that draws thirty a second: every other field has all the work, for the program or for the chip, and the ones between only show it again
    struct Side {
        float costs[8]{}, chips[8]{};  // of the last eight: from its beginning to its end, had the chip nothing else; and the chip's part
        u32 at = 0;
        Ticks cost() const { return *std::max_element(costs, costs + 8); }
        Ticks chip() const { return *std::max_element(chips, chips + 8); }
        Ticks least() const { return *std::min_element(costs, costs + 8); }
    } sides[2];
    bool two() const {
        if (sides[0].at < 8 || sides[1].at < 8) return false;
        const Side &dear = sides[sides[1].cost() > sides[0].cost()], &cheap = sides[sides[1].cost() <= sides[0].cost()];
        return cheap.cost() < 0.6 * dear.least();
    }
    static constexpr u32 FIRST = 16, AIMS = 64, COSTS = 512, PART = 256, PARTS = 14, PATIENCE = 3600, RUN = 30;  // (the last one in pictures: a minute)
    // a sixtieth of a second; how long before the screen takes it a picture must be done, at least; what's left over; and that first as it was found to be
    const Ticks field, least_guard, spare;
    Ticks guard;
    Ticks lead = 0, floor = 0, each = 0, ahead = 0, unused = 0;  // (ahead: how much of the first is more than the last ones needed)
    Ticks most = 0, ready = 0, chip = 0;  // what a picture needed lately at most, by itself; when the chip is done with the last one sent, and how long it takes for each
    u32 last = 0;
    bool even = false;  // (the last ones took the chip about the same: those of a program that draws thirty a second don't)
    u64 began = 0;
    Ticks busy = 0, more = 0;  // (more: how much is added to what the last late one lacked)
    long step = 1;  // the screen's times for each picture
    Ticks turn = field, line = 0, worst = 0, asked = 0, until = 0, extra = 0;  // from one showing to the next, the last one as they usually are, and how much later some come; as it was; from it until the chip is done; and how much sooner all begin (`fills`)
    Ticks work = 0;  // the program's own, in each field
    bool free = false, slow = false, behind = false;  // behind: a clock of its own, and it can't keep to it
    Ticks its_own = 0;
    long whole = 1;
    u32 needed = 0, times_late = 0, rate_was = 0, strays = 0, twos = 0;
    std::mutex mutex;
    Ticks at = 0, stray = 0, gaps[FIRST];
    s64 count = 0, shown = 0, aimed = 0, excused = 0, aim[AIMS]{};
    u32 seen = 0, astray = 0, shown_number = 0, cost_at = 0, doubts = 0, pictures = 0, late = 0, queued = 0;
    u32 since = 0, tried = 0, odd = 0, told_of = 0, patience = PATIENCE;  // `learn`: pictures' numbers
    double loads = 0;  // about how many in the last minute
    double held = 0;
    Ticks began_before[AIMS]{};
    float costs[COSTS], usual[PARTS]{};
    bool working = false;
};
