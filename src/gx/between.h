// Pictures in between (an option of each game's): when a picture is done it's drawn again with everything part of the way from where it was in the one
// before, and those are shown first. So a program that draws thirty a second, or twenty, is seen at sixty, or at a hundred and twenty if the screen can;
// and one of sixty at a hundred and twenty. What's seen is as late as the time from one of its pictures to the next.
//
// The same fills what's missing. A picture that takes the program longer than the others leaves the screen with nothing new for one of its times, and
// so does a console that can't run it at its speed. The first is told by the fields without a picture, the other by the screen's own times
// (`wants`: switch/pace.h). Where that happens one is shown a field late from then on, so that when the next time comes there's still something to show,
// and what's then missing is made. When it hasn't happened for a while they aren't late any more.
//
// It works on what was painted: the packets of the last two pictures. A draw is taken for the same thing as one of the picture before when both have the
// same shape: textures, program, layout, sizes. What moves are the matrices, and the vertices of those that the program moves by itself. Whatever can't be paired,
// or went too far to have moved, stays where it is now; with little of it paired (the view changed) there's no picture in between.
//
// Each is as much work for the graphics chip as the picture itself: how many there can be is told by what there's time for (`spent`). When the program is late all the same
// there are none for two seconds, and for longer if it happens again: some yes and some no would look worse than none, and its own speed goes first.
#pragma once
#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <memory>

#include "../hw/system.h"
#include "paint.h"

struct Between {
    Between() { now.whole = true; }
    static constexpr u32 TWIN = 0xFFFFFFC0, NAMES = 32;  // the pictures in between, among the painter's copies, and those of the program's that would be painted over before they're shown
    static constexpr u32 MOST = 8;                       // pictures for each of the program's, itself one of them
    using Pack = std::unique_ptr<Packet>;
    std::function<Wish(u32 fields)> wants;  // the screen's times (switch/pace.h); null: there are always `usual` of them in a field
    float usual = 1;
    bool always = false;           // for tests: whatever the program's pace
    u32 made = 0, refused = 0, filled = 0;  // pictures; filled: fields that would have shown the last one again
    u32 shown = 0;                 // those that weren't the one before again
    u64 ticks = 0;                 // thinking, not painting
    bool late = false;             // the program is, now, and it may be our doing
    u32 room = MOST;               // how many times a picture can be painted
    double field_ns = 1e9 / 60;    // the program's (a European one may have fifty a second)

    // How long the chip and who paints have worked so far, and what time it is, all in ns. 0: it isn't known
    void spent(u64 at, u64 chip, u64 painter) {
        if (at < since.at + 300000000) return;
        const u32 painted = made + pictures - since.painted, own = pictures - since.pictures;
        const double span = at - since.at;
        const bool good = since.at && span < 2e9 && own;
        if (good) {
            // (what one costs, by all that were painted, against what there is from one of the program's to the next at its full speed: were it by how long
            // they do take, those in between could make it slower, and then there'd be time for more)
            // (and by what's usual for two seconds: a program of fifty fields has pictures for one of them and for two, now more of these and now of those)
            const double now = std::min(span / own, usual_stay() * field_ns), most = std::max((chip - since.chip) / 0.90, (painter - since.painter) / 0.85) / painted;
            stay = stay > 0 ? stay + (now - stay) * std::min(span / 2e9, 1.0) : now, cost = most;
            const auto times = [&](double part) -> u32 { return most > 0 ? std::clamp<double>(part * stay / most, 1, MOST) : MOST; };
            const u32 fit = times(1);
            // (a program that's about at the limit would have them and not have them, by turns, as what's in sight changes: that's seen as jerks. Each time
            // they're lost soon after they came back it takes twice as long to try again, and they come back only with something to spare)
            // (with a quarter to spare it isn't at the limit any more: that takes a fourth of the wait)
            const u32 spare = times(0.9), plenty = times(0.78);
            if (fit < room) {
                if (came && at < came + 30000000000) patience = std::min(2 * patience, 64u);
                room = fit, calm = 0, came = 0;
            } else if (spare <= room) calm = 0;
            else if (++calm >= (plenty > room ? std::max(patience / 4, 4u) : patience)) room = spare, calm = 0, came = at;
            if (came && at > came + 30000000000) patience = 4, came = 0;
            tight = chip == since.chip || most * painted > 0.88 * span;
        }
        since = {at, chip, painter, made + pictures, pictures};
    }
    // Since the last picture was shown, who paints waited so many ns for a place to show it in
    void stood(u64 ns) { waiting += ns; }
    // How many of the program's fields wait to be painted, the one that's being painted among them
    void behind_by(u32 n) { behind_it = n; }
    // Before a packet is painted: what's shown gives its place to those whose turn it is
    void before(Packet &p) {
        if (finished(p)) {
            const u32 to = p.copies[p.ops.back().at].to;
            const Op last_one = p.ops.back();
            p.ops.pop_back();
            const bool ours = seen == to && asked != to;
            if (ours || std::find(queue.begin(), queue.end(), to) != queue.end()) {
                const u32 name = another();
                p.ops.push_back({Op::MOVE, (u32)p.moves.size()}), p.moves.push_back({to, name});
                for (u32 &a : queue) if (a == to) a = name;
                if (ours) seen = name;
            }
            p.ops.push_back(last_one);
        }
        bool any = false;
        for (Op &o : p.ops) {
            if (o.kind == Op::KEEP && o.at == asked) o.at = seen;
            if (o.kind == Op::SHOW) { any = true; break; }
        }
        if (!any) return;
        const std::vector<Op> ops = std::move(p.ops);
        p.ops.clear();
        for (Op o : ops) {
            if (o.kind == Op::KEEP && o.at == asked) o.at = seen;
            if (o.kind != Op::SHOW) { p.ops.push_back(o); continue; }
            u32 to[MOST], n = 0;
            Shown s = p.shown[o.at];
            if (!s.copy) { queue.clear(), run = 0, p.ops.push_back(o); continue; }
            const Wish w = ask(0);
            field(s.addr, s.addr == std::exchange(asked, s.addr));
            // (all but those for the fields that this picture still has, and for the one that they're late by)
            const u32 every = pace(), stay = (std::max(every, run) == run ? 0 : every - run) + head, less = run > every ? run - every : 0;
            const size_t kept = stay > less ? (stay - less) * w.each + 0.01f : 0;
            while (n < MOST && !queue.empty() && (!n || queue.size() > kept)) to[n++] = queue.front(), queue.pop_front();
            if (!n) to[n++] = seen ? seen : s.addr;
            for (u32 k = 0; k < n; k++) shown += to[k] != std::exchange(seen, to[k]) || (!k && run == 1);
            for (u32 k = 0; k < n; k++) {
                s.addr = to[k], s.items = k ? 0 : n;
                if (k) s.began = 0, s.number = 0;
                if (!k) p.shown[o.at] = s, p.ops.push_back(o);
                else p.ops.push_back({Op::SHOW, (u32)p.shown.size()}), p.shown.push_back(s);
            }
        }
    }
    // After it: it's kept, and an empty one comes back. With the picture done those in between are painted
    Pack after(Pack p, const std::function<void(const Packet &)> &paint) {
        const bool done = finished(*p);
        const Copied *const c = done ? &p->copies[p->ops.back().at] : nullptr;
        now.packets.push_back(std::move(p));
        if (now.packets.size() > 600) now.whole = false, patience = 4, spare(now.packets);  // (nothing is shown: a load)
        if (c) {
            pictures++;
            std::erase_if(coming, [&](const Done &d) { return d.to == c->to; });
            if (coming.size() > 3) coming.pop_front();
            Done d{c->to};
            if (always) LOG("[between] picture to %08x, %zu packets: cleared %u %u, from line %u; whole %u, the last %u\n", c->to, now.packets.size(), c->clear, c->clear_depth, c->y, now.whole, last.whole);
            now.whole = now.whole && c->clear && c->clear_depth && !c->y;  // (what the next picture finds must be what this one would have left)
            const u32 every = pace();
            // Who paints is late by several fields, and it wouldn't ever not be: with no time between one and the next all of them go to the screen in a row,
            // which has no place for so many, and the wait for one is what keeps it late. So this picture goes alone, and for a time of the screen's less
            jam = behind_it > 2 ? jam + 1 : 0, hurry = jam > 1;
            float parts[MOST];             // how far along each is
            u32 n = plan(std::max(every, 1u), parts), which[MOST], paints = 1;
            if (!every) n = 1, parts[0] = 1, end = -1e9;
            if (always && n < 2) n = 2, parts[0] = 0.5f, parts[1] = 1;
            // (as many as there's time for, and no more than while this one is there)
            const u32 fits = hurry ? 1 : cost > 0 ? std::clamp<double>(1.05 * std::max(every, 1u) * field_ns / cost, 1, room) : room;
            {   // those that are the same to the eye, or that there's no time for, are one
                float twins[MOST];
                for (u32 k = 0; k < n; k++) {
                    if (parts[k] > 0.97f || fits < 2) { which[k] = 0; continue; }
                    if (paints == fits) { which[k] = n - k > 1 || parts[k] < 0.6f ? paints - 1 : 0; continue; }
                    twins[paints - 1] = parts[k], which[k] = paints++;
                }
                std::copy(twins, twins + paints - 1, parts);
            }
            const bool wanted = n > 1 || (every && paints > 1);
            if (wanted && now.whole && last.whole) {
                if (late && tight && !rest) rest = pause, pause = std::min(2 * pause, 480u), in_a_row = 0;
                if (rest) rest--, refused++, paints = 1;
                else if (paints < 2) refused++;
                else if (!pair()) refused++, paints = 1, d.cut = true;
                else {
                    for (u32 k = 1; k < paints; k++) d.items[k - 1] = another(d), d.n = k, draw(parts[k - 1], d.items[k - 1], paint), made++;
                    if (++in_a_row == 300) pause = 60;
                }
            } else paints = 1;
            // (each stays for so many of the screen's times; the program's own is the last)
            u32 twins[MOST];
            std::copy(d.items, d.items + MOST, twins);
            d.n = 0;
            for (u32 k = 0; k < n; k++) d.items[d.n++] = paints > 1 && which[k] ? twins[which[k] - 1] : c->to;
            coming.push_back(d);
            std::swap(last, now), spare(now.packets), now.whole = true, now.listed = false;
        }
        if (empty.empty()) return std::make_unique<Packet>();
        Pack r = std::move(empty.back());
        empty.pop_back();
        return r;
    }
    // How many times in a row something was shown again for want of a picture (tests)
    u32 behind() const { return head; }

private:
    // A draw: what tells it from others, where it is (the three rows of its place's matrix), and which of its picture's steps its uniforms are
    struct One { u64 shape; const Packet *p; const Draw *d; s32 pair; u32 step; bool flat; float at[3][4]; };  // flat: no perspective: the score, the menus
    struct Step { const Packet *p; u32 k; };     // what changes of them: most change a matrix of sixty, and they're four thousand bytes
    struct Picture {
        std::vector<Pack> packets;
        bool whole = false, listed = false;
        std::vector<One> ones;
        std::vector<u32> order;
        std::vector<Step> steps;
        std::vector<Uniforms> marks;             // as they are after one step of each FAR
    } last, now;
    static constexpr u32 FAR = 32;
    std::vector<Pack> empty;
    struct Done { u32 to = 0, items[MOST]{}, n = 0; bool cut = false; };  // a picture that isn't shown yet: what will be, one for each of the screen's times. cut: it has nothing to do with the one before
    std::deque<Done> coming;
    std::deque<u32> queue;         // what's shown next
    u32 pictures = 0, asked = 0, seen = 0;  // the program's, so far; the one it asked for last, and what was shown
    u32 rest = 0, pause = 60, in_a_row = 0;  // pictures: without one in between from now on, the next time, and those that had one since
    struct { u64 at = 0, chip = 0, painter = 0; u32 painted = 0, pictures = 0; } since;
    double stay = 0, cost = 0;     // ns: how long a picture of the program's is there for, usually; and what painting one takes, of the time there is for it
    u32 calm = 0, patience = 4;     // thirds of a second: how long there has been time for more, and how long there must be
    u64 came = 0;                  // when there was last one more
    bool tight = true;
    // ---- the program's pace: how many fields each of its last pictures was there for
    static constexpr u32 LAST = 5, A_WHILE = 1200, SOON = 240;  // (fields: twenty seconds, four)
    u32 stays[LAST]{}, stay_at = 0, run = 0, fields = 0;
    u32 head = 0, dry = 0, needed = 0;  // head: fields that what's shown is late by, more than it must; dry, needed: when there was nothing to show, and when that was good for something
    u32 pace() const {  // the one in the middle; 0: it isn't known, or they aren't to be told from a film's or a load's
        if (stay_at < LAST) return 0;
        u32 v[LAST];
        std::copy(stays, stays + LAST, v), std::nth_element(v, v + LAST / 2, v + LAST);
        return v[LAST / 2] <= 4 ? v[LAST / 2] : 0;
    }
    double usual_stay() const {  // (by the mean: thirty pictures in fifty fields are there for two, two and one)
        u32 n = 0;
        for (const u32 v : stays) n += v;
        return pace() ? std::clamp((double)n / LAST, 1.0, pace() + 1.0) : 1;
    }
    double end = 0;                // the screen's time by which the last picture has been there
    float each = 1;
    double lean = 0;
    double crowd = 0;              // ms that the last pictures waited for the screen, the older the less
    u64 waiting = 0;
    u32 behind_it = 0, jam = 0;    // fields that aren't painted yet, and pictures in a row that there were too many at
    bool hurry = false;
    Wish ask(u32 ahead) const {
        if (wants) if (const Wish w = wants(ahead); w.each > 0) return w;
        return {(double)(fields + 1 + ahead) * usual, usual, true};
    }
    // A picture that's going to stay for `every` fields: how many of the screen's times it has, and how far along from the one before to it each of those is.
    // They follow the screen's clock: where a field takes 1.14 of its times, one picture has 0.88 and the next 0.75, not seven pictures and the last again
    u32 plan(u32 every, float (&parts)[MOST]) {
        const u32 ahead = (every > run ? every - run : 0) + 1 + every * coming.size();
        const Wish first = ask(ahead), w = ask(ahead + every + head);
        each = w.each;
        const float usually = every * w.each;
        if (std::abs(w.at - end - usually) > usually + 4 + head * w.each) end = w.at - usually, lean = 0;  // (there was a stop)
        // (more of them are on their way to the screen than there should be: that would only make all of it wait)
        crowd = 0.7 * crowd + std::min(std::exchange(waiting, 0) / 1e6, 8.0 * every);
        if (crowd > 24 || hurry) end += 1, crowd = 0;
        double to = w.at;
        if (w.steady) {
            // (whole ones: how far the line is from them is always about the same, and only what isn't so counts)
            end = std::round(end);
            end += std::max(0l, std::lround(first.at - end - lean));  // (its first ones went by without it)
            const long k = std::max(1l, std::lround(to - end - lean));
            lean = std::clamp(lean + (to - end - k - lean) / 16, -0.6, 0.6), to = end + k;
        } else {
            if (first.at - end > 0.5) end = first.at;
            if (std::floor(to) <= std::floor(end)) to = std::floor(end) + 1;
        }
        u32 n = 0;
        for (double at = std::floor(end) + 1; at <= to && n < MOST; at++) parts[n++] = (at - end) / (to - end);
        end = to;
        return n;
    }
    // A field begins, and the program shows `addr`, the same as before or another
    void field(u32 addr, bool same) {
        fields++, run++;
        const u32 every = pace();
        const auto d = std::find_if(coming.begin(), coming.end(), [&](const Done &x) { return x.to == addr; });
        if (d == coming.end()) {
            if (!same) queue.clear(), seen = addr, run = 1;  // (one that was shown already, or that isn't of these)
            if (queue.empty() && every && run > every && run <= every + 2) {  // (nothing to show, and it should have been there)
                if (dry && fields - dry < SOON) head = 1, needed = fields;
                dry = fields;
            }
            return;
        }
        if (run > 1 && every && run - 1 > every) { if (head) needed = fields, filled += d->n > 1; }
        if (run > 1) stays[stay_at++ % LAST] = run - 1;
        if (stay_at >= 2 * LAST) stay_at -= LAST;
        run = 1;
        if (head && fields - needed > A_WHILE) head = 0, end -= each, queue.clear();
        if (d->cut) queue.clear();
        queue.insert(queue.end(), d->items, d->items + d->n);
        coming.erase(coming.begin(), d + 1);
    }
    static bool finished(const Packet &p) { return !p.ops.empty() && p.ops.back().kind == Op::COPY && p.copies[p.ops.back().at].shown; }
    // A name that nobody has
    u32 another() const { return another(Done{}); }
    u32 another(const Done &d) const {
        for (u32 k = 0; k < NAMES; k++) {
            const u32 a = TWIN + k;
            const auto has = [&](const Done &x) { return std::find(x.items, x.items + x.n, a) != x.items + x.n; };
            if (a != seen && !has(d) && std::find(queue.begin(), queue.end(), a) == queue.end() && std::none_of(coming.begin(), coming.end(), has)) return a;
        }
        return TWIN + NAMES - 1;
    }
    Packet twin;
    void spare(std::vector<Pack> &v) { for (Pack &p : v) p->clear(), empty.push_back(std::move(p)); v.clear(); }

    std::vector<u64> spots;
    template <class F> static void tell(const Step &s, F f) {  // f(at, bytes, data)
        if (!s.p->uniforms.empty()) f(0, (u32)sizeof(Uniforms), (const u8 *)&s.p->uniforms[s.k]);
        else s.p->changes.each(s.k, f);
    }
    static void list(Picture &v) {
        if (std::exchange(v.listed, true)) return;
        v.ones.clear(), v.order.clear(), v.steps.clear(), v.marks.clear();
        u32 bound[8]{};
        u64 key = 0;
        Uniforms u{};
        for (const Pack &p : v.packets) for (const Op &o : p->ops) {
            if (o.kind == Op::BIND) bound[p->binds[o.at].unit & 7] = p->binds[o.at].id;
            if (o.kind != Op::DRAW) continue;
            const Draw &d = p->draws[o.at];
            if (d.uniforms >= 0) {
                v.steps.push_back({p.get(), (u32)d.uniforms}), tell(v.steps.back(), [&](u32 at, u32 n, const u8 *x) { memcpy((u8 *)&u + at, x, n); });
                if (v.steps.size() % FAR == 1) v.marks.push_back(u);
            }
            if (d.key[0] >= 0) key = ShaderKeyHash()(p->keys[d.key[0]]);
            u64 h = key;
            for (const u32 x : {d.mask, d.vb_size, d.ib_count, d.mode, d.blend, bound[0], bound[1]}) h = (h ^ x) * 0xFF51AFD7ED558CCDull, h ^= h >> 32;
            v.order.push_back(v.ones.size()), v.ones.push_back({h, p.get(), &d, -1, (u32)v.steps.size() - 1, u.proj[3][3] != 0});
            memcpy(v.ones.back().at, u.mtx + (d.mask & V_MTX ? 0 : std::min(u.index[0][0], 61)), sizeof One::at);
        }
        std::sort(v.order.begin(), v.order.end(), [&](u32 a, u32 b) { return v.ones[a].shape != v.ones[b].shape ? v.ones[a].shape < v.ones[b].shape : a < b; });
    }
    static float apart(const float *a, const float *b, u32 step) { const float x = a[0] - b[0], y = a[step] - b[step], z = a[2 * step] - b[2 * step]; return x * x + y * y + z * z; }
        // Three rows of four, each column a lane: three directions, and the place
    typedef float Row __attribute__((vector_size(16)));
    typedef u64 Bits __attribute__((vector_size(16)));
    struct Rows {
        Row r[3];
        Rows() {}
        Rows(const float (*from)[4]) { memcpy(r, from, 48); }
        Row times(const Rows &o) const { return r[0] * o.r[0] + r[1] * o.r[1] + r[2] * o.r[2]; }
        bool same(const Rows &o) const { const Bits d = ((Bits)r[0] ^ (Bits)o.r[0]) | ((Bits)r[1] ^ (Bits)o.r[1]) | ((Bits)r[2] ^ (Bits)o.r[2]); return !(d[0] | d[1]); }
        float from(const Rows &o) const { Rows d; for (u32 k = 0; k < 3; k++) d.r[k] = r[k] - o.r[k]; return d.times(d)[3]; }  // how far the place is, squared
    };
    template <class M> static bool any(const M &m) { return m[0] | m[1] | m[2]; }  // (of the directions)
    // Could it have gone from one to the other in one picture? It turned less than sixty degrees, and moved less than half its distance. x, y: their lengths, squared
    static bool near(const Rows &a, const Rows &b, const Row &x, const Row &y, bool flat) {
        const Row dot = a.times(b), l = x * y;
        if (any((l > 0) & ((dot <= 0) | (dot * dot < 0.25f * l)))) return false;
        const float moved = a.from(b);
        return flat ? moved < 40 * 40 : moved < 0.25f * std::max(y[3], x[3]) + 1e-6f;
    }
    static bool near(const Rows &a, const Rows &b, bool flat) { return near(a, b, a.times(a), b.times(b), flat); }
    // `t` of the way: each column keeps the length it should have, which going straight from one to the other would shorten. By how much is a root, and of
    // what's never far from one (sixty degrees shorten it to 0.87): four terms give it to one in ten thousand there.
    // (What a surface faces may turn by ninety: to one in a hundred)
    static Rows part_way(const Rows &a, const Rows &b, const Row &x, const Row &y, float t) {
        Rows to;
        for (u32 k = 0; k < 3; k++) to.r[k] = a.r[k] + t * (b.r[k] - a.r[k]);
        static constexpr Row one = {1, 1, 1, 1}, directions = {1, 1, 1, 0};
        const Row l = to.times(to), want = x + t * (y - x), e = (l > 0 ? want / (l > 0 ? l : one) - one : one - one) * directions;
        const Row s = one + e * (0.5f - e * (0.125f - e * (0.0625f - 0.0390625f * e)));
        for (Row &r : to.r) r *= s;
        return to;
    }
    // ---- the uniforms of those in between. What's told of them is what changes from one draw to the next, as in the program's own, and only what changes in
    // either of the two pictures is reckoned again: by parts, that are the 21 matrices of three rows and the row that's left, the ten that turn what a
    // surface faces and the two rows that are left, and the projection
    static constexpr u32 TURNS = 22, PROJ = 33, PARTS = 34;
    static constexpr u64 ALL = (1ull << PARTS) - 1;
    static Reach part(u32 k) {
        if (k == PROJ) return {(u32)offsetof(Uniforms, proj), (u32)offsetof(Uniforms, proj) + 64};
        const u32 from = k < TURNS ? offsetof(Uniforms, mtx) + 48 * k : offsetof(Uniforms, nrm) + 48 * (k - TURNS);
        return {from, k < TURNS ? std::min<u32>(from + 48, offsetof(Uniforms, nrm)) : std::min<u32>(from + 48, offsetof(Uniforms, post))};
    }
    static_assert(offsetof(Uniforms, mtx) == 0 && offsetof(Uniforms, nrm) == 1024 && offsetof(Uniforms, post) == 1536);
    static u64 parts_of(u32 at, u32 n) {  // those with something of it
        u64 m = 0;
        const u32 end = at + n;
        const auto some = [&](u32 from, u32 to, u32 first) {
            const u32 a = std::max(at, from), b = std::min(end, to);
            if (a < b) m |= ((2ull << (b - 1 - from) / 48) - (1ull << (a - from) / 48)) << first;
        };
        some(0, 1024, 0), some(1024, 1536, TURNS);
        if (at < offsetof(Uniforms, proj) + 64 && end > offsetof(Uniforms, proj)) m |= 1ull << PROJ;
        return m;
    }
    struct Mix {
        Uniforms a, b, to;             // as they are in the picture before, in this one, and in the one in between
        s64 at_a = -1, at_b = -1;      // which step each is at
        bool alone = false, flat = false;  // the last draw: it had no other, and how it was
        u64 stale = ALL;               // the parts to reckon again
    } mix;
    static u64 go_to(const Picture &v, Uniforms &u, s64 &at, u32 step) {  // what changed
        u64 m = 0;
        if (at > step || step > at + FAR) at = step / FAR * FAR, u = v.marks[step / FAR], m = ALL;
        while (at < step) tell(v.steps[++at], [&](u32 k, u32 n, const u8 *x) { memcpy((u8 *)&u + k, x, n), m |= parts_of(k, n); });
        return m;
    }
    static void reckon(const Uniforms &a, const Uniforms &b, u32 k, float t, float (*to)[4]) {
        const Reach r = part(k);
        const float (*const x)[4] = (const float (*)[4])((const u8 *)&a + r.from), (*const y)[4] = (const float (*)[4])((const u8 *)&b + r.from);
        memcpy(to, y, r.to - r.from);
        if (k == PROJ && x[3][3] == y[3][3] && x[2][3] == y[2][3] && x[3][2] == y[3][2])
            for (u32 i = 0; i < 4; i++) for (u32 c = 0; c < 4; c++) to[i][c] = x[i][c] + t * (y[i][c] - x[i][c]);
    }
    static constexpr bool matrix(u32 k) { return k < TURNS - 1 || (k >= TURNS && k < PROJ - 1); }  // three rows
    static Rows reckon(const Rows &p, const Rows &q, u32 k, bool flat, float t) {
        if (p.same(q)) return q;
        const Row l = p.times(p), m = q.times(q);
        if (k >= TURNS) {
            if (any(p.times(q) < 0)) return q;
            Rows way = part_way(p, q, l, m, t);
            for (u32 i = 0; i < 3; i++) way.r[i][3] = q.r[i][3];
            return way;
        }
        if (k >= 10 && p.from(q) > 0.06f && m[3] < 16) return q;  // (a texture that goes round and round)
        return near(p, q, l, m, flat) ? part_way(p, q, l, m, t) : q;
    }
    // Those of `o`, `t` of the way from the one it's paired with. What's new to who has those of the draw before goes to `twin`; false: nothing is
    bool uniforms_of(const One &o, float t, bool whole) {
        Mix &m = mix;
        const bool alone = o.pair < 0, by_changes = o.p->uniforms.empty();
        const u32 from = twin.changes.bytes.size();
        const auto put = [&](u32 at, u32 n) { if (by_changes && !whole) twin.changes.put(m.to, at, n); };
        bool any = false;
        if (m.at_b != (s64)o.step) {
            constexpr u32 PLAIN = offsetof(Uniforms, post), P = offsetof(Uniforms, proj);
            const auto plain = [&](u32 at, u32 end) { if (at < end) memcpy((u8 *)&m.to + at, (const u8 *)&m.b + at, end - at), put(at, end - at), any = true; };
            for (; m.at_b < (s64)o.step;) tell(now.steps[++m.at_b], [&](u32 at, u32 n, const u8 *x) {
                memcpy((u8 *)&m.b + at, x, n), m.stale |= parts_of(at, n);
                plain(std::max(at, PLAIN), std::min(at + n, P)), plain(std::max(at, P + 64), at + n);
            });
        }
        if (alone != m.alone || o.flat != m.flat) m.stale = ALL, m.alone = alone, m.flat = o.flat;
        if (!alone) m.stale |= go_to(last, m.a, m.at_a, last.ones[o.pair].step);
        for (u64 left = std::exchange(m.stale, 0); left;) {  // (those that are together, at once)
            u32 k = std::countr_zero(left), begins = 0, ends = 0;
            for (; k < PARTS && left >> k & 1; k++) {
                left &= ~(1ull << k);
                const Reach r = part(k);
                const auto in = [&](Uniforms &u) { return (float (*)[4])((u8 *)&u + r.from); };
                if (matrix(k)) {
                    const Rows q = in(m.b), to = alone ? q : reckon(Rows(in(m.a)), q, k, o.flat, t);
                    if (to.same(Rows(in(m.to)))) continue;
                    memcpy(in(m.to), to.r, 48);
                } else {
                    float to[4][4];
                    if (alone) memcpy(to, in(m.b), r.to - r.from);
                    else reckon(m.a, m.b, k, t, to);
                    if (!memcmp(in(m.to), to, r.to - r.from)) continue;
                    memcpy(in(m.to), to, r.to - r.from);
                }
                any = true;
                if (r.from != ends && ends) put(begins, ends - begins), ends = 0;
                if (!ends) begins = r.from;
                ends = r.to;
            }
            if (ends) put(begins, ends - begins);
        }
        if (!any && !whole) return false;
        if (!by_changes) return twin.uniforms.push_back(m.to), true;
        if (whole) twin.changes.put(m.to, 0, sizeof m.to);
        return twin.changes.put(m.to, 0, 0), twin.changes.from.push_back(from), true;
    }
    // The vertices the program moves itself: only places and what they face; not if they're another thing's (they jump)
    static bool vertices(const u8 *a, const u8 *b, u8 *to, const Layout &l, u32 mask, u32 size, float t) {
        float low[3] = {1e30f, 1e30f, 1e30f}, high[3] = {-1e30f, -1e30f, -1e30f}, most = 0;
        memcpy(to, b, size);
        for (u32 at = 0; at < size; at += l.size) {
            float x[3], y[3], z[3];
            memcpy(x, a + at, 12), memcpy(y, b + at, 12);
            float d = 0;
            for (u32 k = 0; k < 3; k++) z[k] = x[k] + t * (y[k] - x[k]), low[k] = std::min(low[k], y[k]), high[k] = std::max(high[k], y[k]), d += (x[k] - y[k]) * (x[k] - y[k]);
            most = std::max(most, d), memcpy(to + at, z, 12);
        }
        const float x = high[0] - low[0], y = high[1] - low[1], z = high[2] - low[2];
        if (!(most < 0.09f * (x * x + y * y + z * z))) return false;
        if (mask & V_NRM) for (u32 at = l.at[2]; at < size; at += l.size) {
            float x[3], y[3];
            memcpy(x, a + at, 12), memcpy(y, b + at, 12);
            for (u32 k = 0; k < 3; k++) x[k] += t * (y[k] - x[k]);
            memcpy(to + at, x, 12);
        }
        return true;
    }

    // Did it move any of them? Most are as they were, and there are megabytes of them: of many, one of each four is looked at
    static bool as_it_was(const u8 *a, const u8 *b, u32 each, u32 size) {
        if (size <= 64 * each) return !memcmp(a, b, size);
        for (u32 at = 0; at < size; at += 4 * each) { u64 x, y; u32 z, w; memcpy(&x, a + at, 8), memcpy(&y, b + at, 8), memcpy(&z, a + at + 8, 4), memcpy(&w, b + at + 8, 4); if (x != y || z != w) return false; }
        return true;
    }

    // Which draw of the picture before is each of this one; false: too few have one
    bool pair() {
        const u64 t0 = ticks_now();
        list(last), list(now);
        const std::vector<One> &was = last.ones;
        std::vector<One> &is = now.ones;
        const std::vector<u32> &was_order = last.order, &is_order = now.order;
        // the pairs, among those of the same shape: first the ones that didn't move (some programs draw the same in another order each time); then
        // the one in the same turn if there are as many, unless another is much nearer
        for (size_t i = 0, w = 0; i < is_order.size();) {
            const u64 shape = is[is_order[i]].shape;
            size_t j = i, v;
            while (j < is_order.size() && is[is_order[j]].shape == shape) j++;
            while (w < was_order.size() && was[was_order[w]].shape < shape) w++;
            for (v = w; v < was_order.size() && was[was_order[v]].shape == shape;) v++;
            const size_t n = std::min<size_t>(v - w, 512);
            const bool even = v - w == j - i;
            u64 used[8]{};
            const auto take = [&](One &o, size_t k) { used[k / 64] |= 1ull << k % 64, o.pair = was_order[w + k]; };
            const auto free = [&](size_t k) { return !(used[k / 64] >> k % 64 & 1); };
            for (u32 pass = 0; n && pass < 2; pass++) for (size_t k = i; k < j; k++) {
                One &o = is[is_order[k]];
                if (o.pair >= 0) continue;
                const float (*const at)[4] = o.at;
                const size_t turn = k - i;
                if (!pass) {
                    const auto still = [&](size_t q) { return free(q) && !memcmp(was[was_order[w + q]].at, at, 48); };
                    if (turn < n && still(turn)) { take(o, turn); continue; }
                    for (size_t q = 0; q < n; q++) if (still(q)) { take(o, q); break; }
                    continue;
                }
                float best = 1e30f;
                size_t which = n;
                for (size_t q = 0; q < n; q++) if (free(q)) if (const float d = apart(&was[was_order[w + q]].at[0][3], &at[0][3], 4); d < best) best = d, which = q;
                if (even && turn < n && free(turn) && apart(&was[was_order[w + turn]].at[0][3], &at[0][3], 4) < 16 * best) which = turn;
                if (which < n) take(o, which);
            }
            i = j, w = v;
        }
        // (something flat that comes to where another was, at that very point, took its turn: a clock's digits, an icon in a list. It didn't go there)
        const auto spot = [](const One &o) { u64 h = 0, v[6]; memcpy(v, o.at, 48); for (const u64 x : v) h = (h ^ x) * 0xFF51AFD7ED558CCDull, h ^= h >> 32; return h; };
        spots.clear();
        for (const One &o : was) if (o.flat) if (const u64 h = spot(o); spots.empty() || spots.back() != h) spots.push_back(h);
        std::sort(spots.begin(), spots.end());
        u64 good = 0, all = 0;
        for (One &o : is) {
            bool ok = o.pair >= 0 && o.flat == was[o.pair].flat && near(Rows(was[o.pair].at), Rows(o.at), o.flat);
            if (ok && o.flat) if (const u64 h = spot(o); h != spot(was[o.pair]) && std::binary_search(spots.begin(), spots.end(), h)) ok = false;
            if (!ok) o.pair = -1;
            if (!o.flat) all += o.d->ib_count, good += ok ? o.d->ib_count : 0;
        }
        ticks += ticks_now() - t0;
        if (always) LOG("[between] %zu things, %zu before: %llu of %llu paired\n", is.size(), was.size(), (unsigned long long)good, (unsigned long long)all);
        return all && good * 10 >= all * 6;
    }
    // The picture that is `t` of the way from the one before to this one
    void draw(float t, u32 to, const std::function<void(const Packet &)> &paint) {
        // Its packets, one after the other
        mix.at_a = mix.at_b = -1, mix.stale = ALL;
        const std::vector<One> &was = last.ones;
        u32 at = 0, moved = 0;
        for (Pack &q : now.packets) {
            const u64 t1 = ticks_now();
            twin.clear();
            bool first = true;
            twin.keys = q->keys, twin.binds = q->binds, twin.copies = q->copies, twin.draws = q->draws;
            for (const Op &o : q->ops) {
                if (o.kind == Op::BIND) twin.ops.push_back(o);
                else if (o.kind == Op::COPY) {
                    if (twin.copies[o.at].shown) twin.copies[o.at].to = to;
                    twin.ops.push_back(o);
                } else if (o.kind == Op::DRAW) {
                    const One &n = now.ones[at++];
                    Draw &d = twin.draws[o.at];
                    d.uniforms = uniforms_of(n, t, std::exchange(first, false)) ? std::max(twin.uniforms.size(), twin.changes.from.size()) - 1 : -1;
                    if (n.pair >= 0 && !n.flat && moved < 4u << 20) {
                        const One &w = was[n.pair];
                        const u8 *const x = w.p->vb.data() + w.d->vb;
                        if (!as_it_was(x, q->vb.data() + d.vb, layout_of(d.mask).size, d.vb_size)) {
                            const u32 place = twin.others.size();
                            u8 *const to = twin.others.add(d.vb_size);
                            moved += d.vb_size;
                            if (vertices(x, q->vb.data() + d.vb, to, layout_of(d.mask), d.mask, d.vb_size, t)) d.vb = place | Packet::OTHERS;
                            else twin.others.n = place;
                        }
                    }
                    twin.ops.push_back(o);
                }
            }
            twin.vb.swap(q->vb), twin.ib.swap(q->ib);
            ticks += ticks_now() - t1;
            if (!twin.ops.empty()) paint(twin);
            twin.vb.swap(q->vb), twin.ib.swap(q->ib);
        }
    }
};
