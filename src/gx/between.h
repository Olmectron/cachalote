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

    // How long the chip and who paints have worked so far, and what time it is, all in ns. 0: it isn't known
    void spent(u64 at, u64 chip, u64 painter) {
        if (at < since.at + 300000000) return;
        const u32 painted = made + pictures - since.painted, own = pictures - since.pictures;
        const double span = at - since.at;
        const bool good = since.at && span < 2e9 && own;
        if (good) {
            // (what one costs, by all that were painted, against what there is from one of the program's to the next at its full speed: were it by how long
            // they do take, those in between could make it slower, and then there'd be time for more)
            const double each = std::min(span / own, std::max(1u, pace()) * 1e9 / 60), most = std::max((chip - since.chip) / 0.90, (painter - since.painter) / 0.85) / painted;
            const u32 fit = most > 0 ? std::clamp<double>(each / most, 1, MOST) : MOST;
            // (a program that's about at the limit would have them and not have them, by turns, as what's in sight changes: that's seen as jerks. Each time
            // they're lost soon after they came back it takes twice as long to try again, and they come back only with something to spare)
            const u32 spare = most > 0 ? std::clamp<double>(0.9 * each / most, 1, MOST) : MOST;
            if (fit < room) {
                if (came && at < came + 30000000000) patience = std::min(2 * patience, 64u);
                room = fit, calm = 0, came = 0;
            } else if (spare <= room) calm = 0;
            else if (++calm >= patience) room = spare, calm = 0, came = at;
            if (came && at > came + 30000000000) patience = 4, came = 0;
            tight = chip == since.chip || most * painted > 0.88 * span;
        }
        since = {at, chip, painter, made + pictures, pictures};
    }
    // Since the last picture was shown, who paints waited so many ns for a place to show it in
    void stood(u64 ns) { waiting += ns; }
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
        if (now.packets.size() > 600) now.whole = false, spare(now.packets);  // (nothing is shown: a load)
        if (c) {
            pictures++;
            std::erase_if(coming, [&](const Done &d) { return d.to == c->to; });
            if (coming.size() > 3) coming.pop_front();
            Done d{c->to};
            if (always) LOG("[between] picture to %08x, %zu packets: cleared %u %u, from line %u; whole %u, the last %u\n", c->to, now.packets.size(), c->clear, c->clear_depth, c->y, now.whole, last.whole);
            now.whole = now.whole && c->clear && c->clear_depth && !c->y;  // (what the next picture finds must be what this one would have left)
            const u32 every = pace();
            float parts[MOST];             // how far along each is
            u32 n = plan(std::max(every, 1u), parts), which[MOST], paints = 1;
            if (!every) n = 1, parts[0] = 1, end = -1e9;
            if (always && n < 2) n = 2, parts[0] = 0.5f, parts[1] = 1;
            {   // those that are the same to the eye, or that there's no time for, are one
                float twins[MOST];
                for (u32 k = 0; k < n; k++) {
                    if (parts[k] > 0.97f || room < 2) { which[k] = 0; continue; }
                    if (paints == room) { which[k] = n - k > 1 || parts[k] < 0.6f ? paints - 1 : 0; continue; }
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
            last.packets.swap(now.packets), std::swap(last.whole, now.whole), spare(now.packets), now.whole = true;
        }
        if (empty.empty()) return std::make_unique<Packet>();
        Pack r = std::move(empty.back());
        empty.pop_back();
        return r;
    }
    // How many times in a row something was shown again for want of a picture (tests)
    u32 behind() const { return head; }

private:
    struct Picture {
        std::vector<Pack> packets;
        bool whole = false;
    } last, now;
    std::vector<Pack> empty;
    struct Done { u32 to = 0, items[MOST]{}, n = 0; bool cut = false; };  // a picture that isn't shown yet: what will be, one for each of the screen's times. cut: it has nothing to do with the one before
    std::deque<Done> coming;
    std::deque<u32> queue;         // what's shown next
    u32 pictures = 0, asked = 0, seen = 0;  // the program's, so far; the one it asked for last, and what was shown
    u32 rest = 0, pause = 60, in_a_row = 0;  // pictures: without one in between from now on, the next time, and those that had one since
    struct { u64 at = 0, chip = 0, painter = 0; u32 painted = 0, pictures = 0; } since;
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
    double end = 0;                // the screen's time by which the last picture has been there
    float each = 1;
    double lean = 0;
    u32 crowd = 0;                 // fields in a row that waited for the screen
    u64 waiting = 0;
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
        if (crowd > 6) end += 1, crowd = 0;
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
        crowd = std::exchange(waiting, 0) > 1000000 ? crowd + 1 : 0;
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

    struct One { u64 shape; const Packet *p; const Draw *d; const Uniforms *u; s32 pair; };
    std::vector<One> was, is;
    std::vector<u32> was_order, is_order;
    std::vector<u64> spots;
    static void list(const Picture &v, std::vector<One> &to, std::vector<u32> &order) {
        to.clear(), order.clear();
        u32 bound[8]{};
        u64 key = 0;
        const Uniforms *u = nullptr;
        for (const Pack &p : v.packets) for (const Op &o : p->ops) {
            if (o.kind == Op::BIND) bound[p->binds[o.at].unit & 7] = p->binds[o.at].id;
            if (o.kind != Op::DRAW) continue;
            const Draw &d = p->draws[o.at];
            if (d.uniforms >= 0) u = &p->uniforms[d.uniforms];
            if (d.key[0] >= 0) key = ShaderKeyHash()(p->keys[d.key[0]]);
            u64 h = key;
            for (const u32 x : {d.mask, d.vb_size, d.ib_count, d.mode, d.blend, bound[0], bound[1]}) h = (h ^ x) * 0xFF51AFD7ED558CCDull, h ^= h >> 32;
            order.push_back(to.size()), to.push_back({h, p.get(), &d, u, -1});
        }
        std::sort(order.begin(), order.end(), [&](u32 a, u32 b) { return to[a].shape != to[b].shape ? to[a].shape < to[b].shape : a < b; });
    }
    static u32 row_of(const One &o) { return o.d->mask & V_MTX ? 0 : std::min(o.u->index[0][0], 61); }
    static bool flat(const One &o) { return o.u->proj[3][3] != 0; }  // (no perspective: the score, the menus)
    static float apart(const float *a, const float *b, u32 step) { const float x = a[0] - b[0], y = a[step] - b[step], z = a[2 * step] - b[2 * step]; return x * x + y * y + z * z; }
    static float length(const float *a, u32 step) { return a[0] * a[0] + a[step] * a[step] + a[2 * step] * a[2 * step]; }
    // Could it have gone from one to the other in one picture? Three rows of four: it turned less than sixty degrees, and moved less than half its distance
    static bool near(const float (*a)[4], const float (*b)[4], bool flat) {
        for (u32 c = 0; c < 3; c++) {
            const float dot = a[0][c] * b[0][c] + a[1][c] * b[1][c] + a[2][c] * b[2][c], l = length(&a[0][c], 4) * length(&b[0][c], 4);
            if (l > 0 && (dot <= 0 || dot * dot < 0.25f * l)) return false;
        }
        const float moved = apart(&a[0][3], &b[0][3], 4);
        return flat ? moved < 40 * 40 : moved < 0.25f * std::max(length(&b[0][3], 4), length(&a[0][3], 4)) + 1e-6f;
    }
    // `t` of the way: each column keeps the length it should have, which going straight from one to the other would shorten
    template <u32 N> static void part_way(const float (*a)[4], const float (*b)[4], float (*to)[4], float t) {
        for (u32 r = 0; r < 3; r++) for (u32 c = 0; c < N; c++) to[r][c] = a[r][c] + t * (b[r][c] - a[r][c]);
        for (u32 c = 0; c < 3; c++) {
            const float x = length(&a[0][c], 4), l = length(&to[0][c], 4), want = x + t * (length(&b[0][c], 4) - x);
            if (l <= 0 || std::fabs(l - want) < 1e-6f * want) continue;
            const float s = std::sqrt(want / l);
            for (u32 r = 0; r < 3; r++) to[r][c] *= s;
        }
    }
    static void between(const Uniforms &a, const Uniforms &b, Uniforms &to, bool flat, float t) {
        to = b;
        for (u32 r = 0; r + 3 <= 64; r += 3) {
            if (!memcmp(a.mtx[r], b.mtx[r], 48)) continue;
            if (r >= 30 && apart(&a.mtx[r][3], &b.mtx[r][3], 4) > 0.06f) { if (length(&b.mtx[r][3], 4) < 16) continue; }  // (a texture that goes round and round)
            if (near(a.mtx + r, b.mtx + r, flat)) part_way<4>(a.mtx + r, b.mtx + r, to.mtx + r, t);
        }
        for (u32 r = 0; r + 3 <= 32; r += 3) if (memcmp(a.nrm[r], b.nrm[r], 48) && near_turn(a.nrm + r, b.nrm + r)) part_way<3>(a.nrm + r, b.nrm + r, to.nrm + r, t);
        if (memcmp(a.proj, b.proj, sizeof a.proj) && a.proj[3][3] == b.proj[3][3] && a.proj[2][3] == b.proj[2][3] && a.proj[3][2] == b.proj[3][2])
            for (u32 r = 0; r < 4; r++) for (u32 c = 0; c < 4; c++) to.proj[r][c] = a.proj[r][c] + t * (b.proj[r][c] - a.proj[r][c]);
    }
    static bool near_turn(const float (*a)[4], const float (*b)[4]) {
        for (u32 c = 0; c < 3; c++) if (a[0][c] * b[0][c] + a[1][c] * b[1][c] + a[2][c] * b[2][c] < 0) return false;
        return true;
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

    // Which draw of the picture before is each of this one; false: too few have one
    bool pair() {
        const u64 t0 = ticks_now();
        list(last, was, was_order), list(now, is, is_order);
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
            const auto place = [](const One &o) { return o.u->mtx + row_of(o); };
            u64 used[8]{};
            const auto take = [&](One &o, size_t k) { used[k / 64] |= 1ull << k % 64, o.pair = was_order[w + k]; };
            const auto free = [&](size_t k) { return !(used[k / 64] >> k % 64 & 1); };
            for (u32 pass = 0; n && pass < 2; pass++) for (size_t k = i; k < j; k++) {
                One &o = is[is_order[k]];
                if (o.pair >= 0) continue;
                const float (*const at)[4] = place(o);
                const size_t turn = k - i;
                if (!pass) {
                    const auto still = [&](size_t q) { return free(q) && !memcmp(place(was[was_order[w + q]]), at, 48); };
                    if (turn < n && still(turn)) { take(o, turn); continue; }
                    for (size_t q = 0; q < n; q++) if (still(q)) { take(o, q); break; }
                    continue;
                }
                float best = 1e30f;
                size_t which = n;
                for (size_t q = 0; q < n; q++) if (free(q)) if (const float d = apart(&place(was[was_order[w + q]])[0][3], &at[0][3], 4); d < best) best = d, which = q;
                if (even && turn < n && free(turn) && apart(&place(was[was_order[w + turn]])[0][3], &at[0][3], 4) < 16 * best) which = turn;
                if (which < n) take(o, which);
            }
            i = j, w = v;
        }
        // (something flat that comes to where another was, at that very point, took its turn: a clock's digits, an icon in a list. It didn't go there)
        const auto spot = [](const One &o) { u64 h = 0, v[6]; memcpy(v, o.u->mtx + row_of(o), 48); for (const u64 x : v) h = (h ^ x) * 0xFF51AFD7ED558CCDull, h ^= h >> 32; return h; };
        spots.clear();
        for (const One &o : was) if (flat(o)) if (const u64 h = spot(o); spots.empty() || spots.back() != h) spots.push_back(h);
        std::sort(spots.begin(), spots.end());
        u64 good = 0, all = 0;
        for (One &o : is) {
            bool ok = o.pair >= 0 && flat(o) == flat(was[o.pair]) && near(was[o.pair].u->mtx + row_of(was[o.pair]), o.u->mtx + row_of(o), flat(o));
            if (ok && flat(o)) if (const u64 h = spot(o); h != spot(was[o.pair]) && std::binary_search(spots.begin(), spots.end(), h)) ok = false;
            if (!ok) o.pair = -1;
            if (!flat(o)) all += o.d->ib_count, good += ok ? o.d->ib_count : 0;
        }
        ticks += ticks_now() - t0;
        if (always) LOG("[between] %zu things, %zu before: %llu of %llu paired\n", is.size(), was.size(), (unsigned long long)good, (unsigned long long)all);
        return all && good * 10 >= all * 6;
    }
    // The picture that is `t` of the way from the one before to this one
    void draw(float t, u32 to, const std::function<void(const Packet &)> &paint) {
        // Its packets, one after the other
        const Uniforms *of_a = nullptr, *of_b = nullptr;
        u32 at = 0, moved = 0;
        for (Pack &q : now.packets) {
            const u64 t1 = ticks_now();
            twin.clear();
            twin.keys = q->keys, twin.binds = q->binds, twin.copies = q->copies, twin.draws = q->draws;
            const size_t vertices_before = q->vb.size();
            for (const Op &o : q->ops) {
                if (o.kind == Op::BIND) twin.ops.push_back(o);
                else if (o.kind == Op::COPY) {
                    if (twin.copies[o.at].shown) twin.copies[o.at].to = to;
                    twin.ops.push_back(o);
                } else if (o.kind == Op::DRAW) {
                    const One &n = is[at++];
                    Draw &d = twin.draws[o.at];
                    const Uniforms *const a = n.pair >= 0 ? was[n.pair].u : n.u;
                    d.uniforms = -1;
                    if (a != of_a || n.u != of_b) {
                        of_a = a, of_b = n.u, d.uniforms = twin.uniforms.size(), twin.uniforms.emplace_back();
                        if (a == n.u) twin.uniforms.back() = *n.u;
                        else between(*a, *n.u, twin.uniforms.back(), flat(n), t);
                    }
                    if (n.pair >= 0 && !flat(n) && moved < 4u << 20) {
                        const One &w = was[n.pair];
                        const u8 *const x = w.p->vb.data() + w.d->vb;
                        if (memcmp(x, q->vb.data() + d.vb, d.vb_size)) {
                            const u32 place = q->vb.size();
                            u8 *const to = q->vb.add(d.vb_size);
                            moved += d.vb_size;
                            if (vertices(x, q->vb.data() + d.vb, to, layout_of(d.mask), d.mask, d.vb_size, t)) d.vb = place;
                            else q->vb.n = place;
                        }
                    }
                    twin.ops.push_back(o);
                }
            }
            twin.vb.swap(q->vb), twin.ib.swap(q->ib);
            ticks += ticks_now() - t1;
            if (!twin.ops.empty()) paint(twin);
            twin.vb.swap(q->vb), twin.ib.swap(q->ib), q->vb.n = vertices_before;
        }
    }
};
