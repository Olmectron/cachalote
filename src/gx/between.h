// Pictures in between, for programs that draw thirty a second (an option of each game's): when a picture is done it's drawn once more with
// everything halfway from where it was in the one before, and that one is shown first. So each is shown a field later than it would.
//
// It works on what was painted: the packets of the last two pictures. A draw is taken for the same thing as one of the picture before when both have the
// same shape: textures, program, layout, sizes. What moves are the matrices, and the vertices of those that the program moves by itself. Whatever can't be paired,
// or went too far to have moved, stays where it is now; with little of it paired (the view changed) there's no picture in between.
//
// It's as much work for the graphics chip as the picture itself. When that makes the program late there are none for two seconds, and for longer if it
// happens again: some yes and some no would look worse than none, and the program's own speed goes first.
#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

#include "../hw/system.h"
#include "paint.h"

struct Between {
    Between() { now.whole = true; }
    static constexpr u32 TWIN = 0xFFFFFFE0, KEPT = 4;  // the pictures in between, among the painter's copies: a few, as programs draw ahead
    using Pack = std::unique_ptr<Packet>;
    bool always = false;           // for tests: whatever the program's pace
    u32 made = 0, refused = 0;     // pictures
    u64 ticks = 0;                 // thinking, not painting
    bool late = false;             // the program is, now

    // Before a packet is painted: what's shown for the first time gives its place to the picture in between
    void before(Packet &p) {
        for (Op &o : p.ops) {
            if (o.kind == Op::KEEP && o.at == shown_at && shown_twin) o.at = shown_twin;
            if (o.kind != Op::SHOW || !p.shown[o.at].copy) continue;
            Shown &s = p.shown[o.at];
            run++, shown_at = s.addr, shown_twin = 0;
            for (Done &d : done_ones) if (d.to == s.addr && !d.shown) {
                steady = run == 3 ? steady + 1 : 0, run = 1, d.shown = true;  // (the one before was there for two fields)
                if (d.twin) shown_twin = s.addr = d.twin;
            }
        }
    }
    // After it: it's kept, and an empty one comes back. With the picture done the one in between is painted
    Pack after(Pack p, const std::function<void(const Packet &)> &paint) {
        const bool done = !p->ops.empty() && p->ops.back().kind == Op::COPY && p->copies[p->ops.back().at].shown;
        const Copied *const c = done ? &p->copies[p->ops.back().at] : nullptr;
        now.packets.push_back(std::move(p));
        if (now.packets.size() > 600) now.whole = false, spare(now.packets);  // (nothing is shown: a load)
        if (c) {
            const u32 slot = pictures++ % KEPT;
            for (Done &d : done_ones) if (d.to == c->to) d = {};
            Done &d = done_ones[slot] = {c->to, 0, false};
            if (always) LOG("[between] picture to %08x, %zu packets: cleared %u %u, from line %u; whole %u, the last %u\n", c->to, now.packets.size(), c->clear, c->clear_depth, c->y, now.whole, last.whole);
            now.whole = now.whole && c->clear && c->clear_depth && !c->y;  // (what the next picture finds must be what this one would have left)
            if ((steady >= 6 || always) && now.whole && last.whole) {
                if (late && !rest) rest = pause, pause = std::min(2 * pause, 480u), in_a_row = 0;
                if (rest) rest--, refused++;
                else if (make(paint, TWIN + slot)) { d.twin = TWIN + slot, made++; if (++in_a_row == 300) pause = 60; }
                else refused++;
            }
            last.packets.swap(now.packets), std::swap(last.whole, now.whole), spare(now.packets), now.whole = true;
        }
        if (empty.empty()) return std::make_unique<Packet>();
        Pack r = std::move(empty.back());
        empty.pop_back();
        return r;
    }

private:
    struct Picture {
        std::vector<Pack> packets;
        bool whole = false;
    } last, now;
    std::vector<Pack> empty;
    struct Done { u32 to = 0, twin = 0; bool shown = true; } done_ones[KEPT];  // the last pictures: where they went, the one in between, whether it was shown
    u32 pictures = 0, shown_at = 0, shown_twin = 0, run = 0, steady = 0;
    u32 rest = 0, pause = 60, in_a_row = 0;  // pictures: without one in between from now on, the next time, and those that had one since
    Packet twin;
    void spare(std::vector<Pack> &v) { for (Pack &p : v) p->clear(), empty.push_back(std::move(p)); v.clear(); }

    struct One { u64 shape; const Packet *p; const Draw *d; const Uniforms *u; s32 pair; };
    std::vector<One> was, is;
    std::vector<u32> was_order, is_order;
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
    // Halfway: each column keeps the length it should have, which going straight from one to the other would shorten
    template <u32 N> static void halfway(const float (*a)[4], const float (*b)[4], float (*to)[4]) {
        for (u32 r = 0; r < 3; r++) for (u32 c = 0; c < N; c++) to[r][c] = 0.5f * (a[r][c] + b[r][c]);
        for (u32 c = 0; c < 3; c++) {
            const float l = length(&to[0][c], 4), want = 0.5f * (length(&a[0][c], 4) + length(&b[0][c], 4));
            if (l <= 0 || std::fabs(l - want) < 1e-6f * want) continue;
            const float s = std::sqrt(want / l);
            for (u32 r = 0; r < 3; r++) to[r][c] *= s;
        }
    }
    static void between(const Uniforms &a, const Uniforms &b, Uniforms &to, bool flat) {
        to = b;
        for (u32 r = 0; r + 3 <= 64; r += 3) {
            if (!memcmp(a.mtx[r], b.mtx[r], 48)) continue;
            if (r >= 30 && apart(&a.mtx[r][3], &b.mtx[r][3], 4) > 0.06f) { if (length(&b.mtx[r][3], 4) < 16) continue; }  // (a texture that goes round and round)
            if (near(a.mtx + r, b.mtx + r, flat)) halfway<4>(a.mtx + r, b.mtx + r, to.mtx + r);
        }
        for (u32 r = 0; r + 3 <= 32; r += 3) if (memcmp(a.nrm[r], b.nrm[r], 48) && near_turn(a.nrm + r, b.nrm + r)) halfway<3>(a.nrm + r, b.nrm + r, to.nrm + r);
        if (memcmp(a.proj, b.proj, sizeof a.proj) && a.proj[3][3] == b.proj[3][3] && a.proj[2][3] == b.proj[2][3] && a.proj[3][2] == b.proj[3][2])
            for (u32 r = 0; r < 4; r++) for (u32 c = 0; c < 4; c++) to.proj[r][c] = 0.5f * (a.proj[r][c] + b.proj[r][c]);
    }
    static bool near_turn(const float (*a)[4], const float (*b)[4]) {
        for (u32 c = 0; c < 3; c++) if (a[0][c] * b[0][c] + a[1][c] * b[1][c] + a[2][c] * b[2][c] < 0) return false;
        return true;
    }
    // The vertices the program moves itself: only places and what they face; not if they're another thing's (they jump)
    static bool vertices(const u8 *a, const u8 *b, u8 *to, const Layout &l, u32 mask, u32 size) {
        float low[3] = {1e30f, 1e30f, 1e30f}, high[3] = {-1e30f, -1e30f, -1e30f}, most = 0;
        memcpy(to, b, size);
        for (u32 at = 0; at < size; at += l.size) {
            float x[3], y[3], z[3];
            memcpy(x, a + at, 12), memcpy(y, b + at, 12);
            float d = 0;
            for (u32 k = 0; k < 3; k++) z[k] = 0.5f * (x[k] + y[k]), low[k] = std::min(low[k], y[k]), high[k] = std::max(high[k], y[k]), d += (x[k] - y[k]) * (x[k] - y[k]);
            most = std::max(most, d), memcpy(to + at, z, 12);
        }
        const float x = high[0] - low[0], y = high[1] - low[1], z = high[2] - low[2];
        if (!(most < 0.09f * (x * x + y * y + z * z))) return false;
        if (mask & V_NRM) for (u32 at = l.at[2]; at < size; at += l.size) {
            float x[3], y[3];
            memcpy(x, a + at, 12), memcpy(y, b + at, 12);
            for (u32 k = 0; k < 3; k++) x[k] = 0.5f * (x[k] + y[k]);
            memcpy(to + at, x, 12);
        }
        return true;
    }

    bool make(const std::function<void(const Packet &)> &paint, u32 to) {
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
        u64 good = 0, all = 0;
        for (One &o : is) {
            const bool ok = o.pair >= 0 && flat(o) == flat(was[o.pair]) && near(was[o.pair].u->mtx + row_of(was[o.pair]), o.u->mtx + row_of(o), flat(o));
            if (!ok) o.pair = -1;
            if (!flat(o)) all += o.d->ib_count, good += ok ? o.d->ib_count : 0;
        }
        ticks += ticks_now() - t0;
        if (always) LOG("[between] %zu things, %zu before: %llu of %llu paired\n", is.size(), was.size(), (unsigned long long)good, (unsigned long long)all);
        if (!all || good * 10 < all * 6) return false;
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
                        else between(*a, *n.u, twin.uniforms.back(), flat(n));
                    }
                    if (n.pair >= 0 && !flat(n) && moved < 4u << 20) {
                        const One &w = was[n.pair];
                        const u8 *const x = w.p->vb.data() + w.d->vb;
                        if (memcmp(x, q->vb.data() + d.vb, d.vb_size)) {
                            const u32 place = q->vb.size();
                            u8 *const to = q->vb.add(d.vb_size);
                            moved += d.vb_size;
                            if (vertices(x, q->vb.data() + d.vb, to, layout_of(d.mask), d.mask, d.vb_size)) d.vb = place;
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
        return true;
    }
};
