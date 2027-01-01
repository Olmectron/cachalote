// A 4:3 program on a 16:9 screen, with more to see at the sides. The picture is as many points across as ever and is shown a third wider, so what
// must keep its form is drawn at three quarters of its width: a scene's projection, which then takes in more, and what's flat (the score, the
// menus), toward the middle. What goes from one side to the other (a sky, a fade, the picture used again as a texture) stays, and so does what's
// drawn aside to become a texture. A picture with no scene in it, a menu's or a film's, is shown at 4:3 as it is.
//
// Water, heat and shadows take what's behind them from a copy of the picture, by where each of their points is on the screen: the program finds that place
// with its own projection, and what was there has moved toward the middle. So a coordinate that is where the point is on the screen moves as much.
//
// It works on the packets, before they're painted: there all vertices are read, and what's a copy of the picture is known.
#pragma once
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <utility>

#include "paint.h"

// Where a point of the picture as the program thinks of it was drawn
struct Across {
    bool wide = false;
    int x = 0;
    float half = 0, by = 1;
    u32 at(u32 v) const { return wide ? (u32)std::clamp((int)std::lround(x + half + ((int)v - x - half) * by), 0, (int)EFB_W - 1) : v; }
};
class Wide {
    struct Area { u32 x = 0, y = 0, w = 640, h = 480; };
    struct Kept { bool wide, whole, aside, clears; Area at; };  // a copy: of a widened picture, all of it, or of something drawn aside; and what was there went away
    struct Aside { Area at; u32 seen; bool large; };   // large: nearly all of the picture is. Then it's only what has just that place
    enum How : u32 { AS_IS, SCENE, FLAT, UNSEEN };
    static constexpr float K = 0.75f;
    Area screen;                                      // what the last picture shown was copied from
    std::unordered_map<u32, Kept> copies;
    std::vector<Aside> asides;
    u32 bound[8]{};                                   // the copy each unit has, 0 for none
    u32 pictures = 0;
    bool wide = false, scene = false;                 // this picture is; there's a scene in it
    bool idle = false;                                // it has been off: the player may turn it on at any time
    bool moved = false;                               // the last draw's viewport was inside of a small area: aside
    Uniforms now;                                     // as the program has them
    Area view;                                        // the last draw's viewport
    Coordinate made[8]{};                             // how the last draw's program makes its coordinates
    u32 coordinates = 0;
    const Copied *next = nullptr;                     // the copy that comes after the draw, if it's known

    static bool inside(const Area &a, const Area &b) { return a.x + 2 >= b.x && a.y + 2 >= b.y && a.x + a.w <= b.x + b.w + 2 && a.y + a.h <= b.y + b.h + 2; }
    bool most(const Area &a) const { return a.w * 10 >= screen.w * 9 && a.h * 10 >= screen.h * 8; }
    static Area viewport(const Uniforms &u) {
        const float w = std::fabs(u.view[0]) * EFB_W, h = std::fabs(u.view[1]) * EFB_H, x = (u.view[2] + 1) * EFB_W / 2 - w / 2, y = (u.view[3] + 1) * EFB_H / 2 - h / 2;
        const auto in = [](float v) { return (u32)std::clamp(v, 0.0f, 1024.0f); };
        return {in(x), in(y), in(w), in(h)};
    }
    // Something flat: from one side to the other; or out of the picture (it waits there until it's needed); or as any other. A draw may be many
    // small things, each where it is: those that are out of it, or for the most part, aren't seen. (They wait, or rise, just past the picture's side, and
    // a screen of that time showed nothing of them)
    How place(Packet &p, Draw &d) const {
        const float left = 2.0f * screen.x / EFB_W - 1, right = 2.0f * (screen.x + screen.w) / EFB_W - 1, near = 2 * margin / EFB_W, small = (right - left) / 8;
        if (d.ib_count > 96) {  // (a picture in strips, each from one side to the other; else it's letters)
            if (d.mode || d.ib_count % 6) return FLAT;
            for (u32 k = 0; k < 8; k++) if (const auto [low, high] = across(p, d, d.ib_count / 6 * k / 8 * 6, 6); low > left + near || high < right - near) return FLAT;
            return AS_IS;
        }
        constexpr u32 MOST = 32;
        struct Thing { u32 from, n; float low, high; } things[MOST];
        u32 n = 0;
        if (d.mode || d.ib_count < 9 || d.ib_count > 3 * MOST) { const auto [low, high] = across(p, d, 0, d.ib_count); things[n++] = {0, d.ib_count, low, high}; }
        else for (u32 k = 0; k + 3 <= d.ib_count; k += 3) {
            const u16 *const t = &p.ib[d.ib + k];
            const auto with = [&](const Thing &o) { const u16 *const a = &p.ib[d.ib]; for (u32 q = o.from; q < o.from + o.n; q++) if (a[q] == t[0] || a[q] == t[1] || a[q] == t[2]) return true; return false; };
            const auto [low, high] = across(p, d, k, 3);
            if (n && with(things[n - 1])) { Thing &o = things[n - 1]; o.n += 3, o.low = std::min(o.low, low), o.high = std::max(o.high, high); }
            else things[n++] = {k, 3, low, high};
        }
        const auto seen = [&](const Thing &o) { const float middle = (o.low + o.high) / 2; return o.low < right && o.high > left && (o.high - o.low >= small || (middle > left && middle < right)); };
        float low = 1e9f, high = -1e9f;
        for (u32 k = 0; k < n; k++) if (seen(things[k])) low = std::min(low, things[k].low), high = std::max(high, things[k].high);
        if (low > high) return UNSEEN;
        if (low <= left + near && high >= right - near) return AS_IS;
        for (u32 k = 0; k < n; k++) if (!seen(things[k])) { u16 *const t = p.ib.data() + d.ib + things[k].from; std::fill(t + 1, t + things[k].n, t[0]); }
        return FLAT;
    }
    std::pair<float, float> across(const Packet &p, const Draw &d, u32 from, u32 n) const {  // from where to where a flat one goes, or some of its indexes
        const Layout l = layout_of(d.mask);
        float low = 1e9f, high = -1e9f;
        for (u32 k = from; k < from + n; k++) {
            const u8 *const v = p.vb.data() + d.vb + l.size * p.ib[d.ib + k];
            float q[3];
            memcpy(q, v, 12);
            u32 m = now.index[0][0];
            if (l.mask & V_MTX) m = v[l.at[1]] & 63;
            float e[3];
            for (u32 r = 0; r < 3; r++) { const float *const a = now.mtx[(m + r) & 63]; e[r] = a[0] * q[0] + a[1] * q[1] + a[2] * q[2] + a[3]; }
            const float x = (now.proj[0][0] * e[0] + now.proj[0][3]) * now.view[0] + now.view[2];
            low = std::min(low, x), high = std::max(high, x);
        }
        return {low, high};
    }
    // Someone's figure may be drawn aside in a place nearly as large as the picture, as copies of all of it are. It's told by how it's put: as large as it was
    // and well to one side. (What's of the picture goes from side to side, or is made smaller)
    void look_at(const Packet &p, const Draw &d, const Kept &c) {
        if (!c.whole || !c.clears || c.at.h + 2 >= screen.h || d.ib_count > 6) return;
        const auto [low, high] = across(p, d, 0, d.ib_count);
        const float from = (low + 1) * EFB_W / 2, wide = (high - low) * EFB_W / 2;
        if (std::fabs(wide - c.at.w) < 2 && std::fabs(from - screen.x) > screen.w / 10.0f) keep(c.at, true);
    }
    void keep(const Area &a, bool large) {
        const auto it = std::find_if(asides.begin(), asides.end(), [&](const Aside &s) { return !memcmp(&s.at, &a, sizeof a); });
        if (it != asides.end()) it->seen = pictures;
        else { if (asides.size() >= 16) asides.erase(asides.begin()); asides.push_back({a, pictures, large}); }
    }
    How how(Packet &p, Draw &d) {
        view = viewport(now);
        const bool flat = now.proj[3][3] != 0;
        // (a texture that's painted again only at times must not lose its form: that would stay in it)
        if (next && !next->shown) if (const Area a = {next->x, next->y, next->w, next->h}; !most(a) && inside(view, a)) return AS_IS;
        for (const Aside &a : asides) if (pictures - a.seen < 60 && inside(view, a.at) && (!a.large || inside(a.at, view))) return AS_IS;
        u32 used = 0;
        for (u32 t = 0; t < 8; t++) if (bound[t] && d.used >> t & 1) used |= 1 << t;
        bool of_picture = false;
        for (u32 t = 0; t < 8; t++) if (used >> t & 1) if (const auto c = copies.find(bound[t]); c != copies.end() && !c->second.aside) of_picture = true, scene |= c->second.wide && c->second.whole;
        if (flat && wide && of_picture) for (u32 t = 0; t < 8; t++) if (used >> t & 1) if (const auto c = copies.find(bound[t]); c != copies.end()) look_at(p, d, c->second);
        if (flat) return !wide || of_picture ? AS_IS : place(p, d);
        // A small part of the screen is a map's or a face's, which go with the flat ones; half of it, another player's
        if (view.w * 100 < screen.w * 45 || view.h * 100 < screen.h * 30) return wide ? FLAT : AS_IS;
        if (now.proj[0][0] == 0 || view.h == 0) return AS_IS;
        const float shape = now.proj[1][1] / now.proj[0][0], own = (4.0f * view.w / screen.w) / (3.0f * view.h / screen.h);
        if (std::fabs(shape) > own * 1.2f) return scene = true, AS_IS;  // (the program widened it itself)
        scene = true;
        return wide ? SCENE : AS_IS;
    }
    float middle() const { return 2.0f * (screen.x + screen.w / 2.0f) / EFB_W - 1; }
    void change(float *proj, float *view, How h) const {
        if (h == SCENE) for (u32 k = 0; k < 4; k++) proj[k] *= K;
        if (h == FLAT) view[0] *= K, view[2] = middle() + (view[2] - middle()) * K;
    }
    // What it alters is rows of the uniforms: a scene's projection across, where it's put, and what gives a coordinate its place across. With uniforms by
    // their changes, a draw's own that have them are written over, and one that doesn't have what's altered now gets it after its own
    static constexpr u32 ROW = 16;
    struct Row { u32 at; float is[4]; };
    struct Rows {
        u32 n = 0;
        Row row[2 * (1 + 8)];
        void add(u32 at, const float *is) { row[n].at = at, memcpy(row[n++].is, is, ROW); }
        const Row *of(u32 at) const { for (u32 k = 0; k < n; k++) if (row[k].at == at) return &row[k]; return nullptr; }
        bool operator==(const Rows &o) const { return n == o.n && !memcmp(row, o.row, n * sizeof(Row)); }
    };
    Rows altered;                                     // those that the painter doesn't have as the program does
    const float *own(u32 at) const { return (const float *)((const u8 *)&now + at); }
    Rows alters(const Packet &p, const Draw &d, How h) const {
        Rows r;
        if (h == AS_IS || h == UNSEEN) return r;
        float across[4], put[4];
        memcpy(across, now.proj[0], ROW), memcpy(put, now.view, ROW), change(across, put, h);
        if (h == SCENE) r.add(offsetof(Uniforms, proj), across), by_place(p, d, r);
        else r.add(offsetof(Uniforms, view), put);
        return r;
    }
    void by_place(const Packet &p, const Draw &d, Rows &r) const {
        const Kept *of = nullptr;
        for (u32 t = 0; t < 8 && !of; t++) if (bound[t] && d.used >> t & 1) if (const auto c = copies.find(bound[t]); c != copies.end() && c->second.wide && c->second.whole && !c->second.aside && c->second.at.w) of = &c->second;
        if (!of || !d.ib_count) return;
        constexpr u32 LOOKED_AT = 8;
        const Layout l = layout_of(d.mask);
        const float middle = (screen.x + screen.w / 2.0f - of->at.x) / of->at.w;
        const auto dot = [](const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]; };
        for (u32 t = 0; t < coordinates; t++) {
            const Coordinate &c = made[t];
            if (!c.by_matrix || (c.from && (c.from < 5 || c.from > 12 || !(d.mask & V_TEX0 << (c.from - 5))))) continue;
            u32 row = 64, n = 0;
            float low = 1e9f, high = -1e9f, off = 0;
            bool one = true;
            for (u32 k = 0; k < LOOKED_AT && one; k++) {
                const u8 *const v = p.vb.data() + d.vb + l.size * p.ib[d.ib + (d.ib_count <= LOOKED_AT ? std::min(k, d.ib_count - 1) : k * (d.ib_count - 1) / (LOOKED_AT - 1))];
                float place[4] = {0, 0, 0, 1}, e[4] = {0, 0, 0, 1}, i[4] = {0, 0, 1, 1}, s[4] = {0, 0, 1, 1};
                memcpy(place, v, 12);
                const u32 m = l.mask & V_MTX ? v[l.at[1]] & 63 : now.index[0][0] & 63, j = l.mask & V_MTX ? v[l.at[1] + 1 + t] & 63 : now.index[(t + 1) / 4][(t + 1) % 4] & 63;
                if ((row != 64 && row != j) || (!c.after && std::max(m, j) < std::min(m, j) + 3)) { one = false; break; }  // (its row's needed as it is, too)
                row = j;
                for (u32 q = 0; q < 3; q++) e[q] = dot(now.mtx[(m + q) & 63], place);
                if (c.from) memcpy(i, v + l.at[std::countr_zero((u32)V_TEX0) + c.from - 5], 8);
                else memcpy(i, place, 12);
                if (c.flat) i[2] = 1;
                for (u32 q = 0; q < (c.divided ? 3 : 2); q++) s[q] = dot(now.mtx[(j + q) & 63], i);
                if (c.after) {
                    if (const float size = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]); c.unit && size > 0) for (u32 q = 0; q < 3; q++) s[q] /= size;
                    const float a = dot(now.post[c.after_row], s), b = c.after_divides ? dot(now.post[(c.after_row + 2) & 63], s) : 1;
                    s[0] = a, s[2] = b;
                }
                const float w = dot(now.proj[3], e);
                if (std::fabs(w) < 1e-3f || std::fabs(s[2]) < 1e-6f) continue;
                const float at = ((dot(now.proj[0], e) / w * now.view[0] + now.view[2] + 1) * EFB_W / 2 - of->at.x) / of->at.w;
                low = std::min(low, at), high = std::max(high, at), off = std::max(off, std::fabs(s[0] / s[2] - at)), n++;
            }
            // (some move it a little to one side or the other, as what's behind glass)
            if (!one || n < 3 || off > 0.01f + 0.08f * std::min(high - low, 1.0f)) continue;
            const float *const from = c.after ? now.post[c.after_row] : now.mtx[row], *const by = c.after ? now.post[(c.after_row + 2) & 63] : now.mtx[(row + 2) & 63];
            const u32 at = (const u8 *)from - (const u8 *)&now;
            float to[4];
            for (u32 q = 0; q < 4; q++) to[q] = K * from[q] + (1 - K) * middle * ((c.after ? c.after_divides : c.divided) ? by[q] : q == 3);
            if (!r.of(at)) r.add(at, to);
        }
    }
    void tell(Packet &p, Draw &d, const Rows &want) {
        Changes &c = p.changes;
        Rows all = want, has;  // what each of those is to be, and is
        for (u32 k = 0; k < altered.n; k++) if (!want.of(altered.row[k].at)) all.add(altered.row[k].at, own(altered.row[k].at));
        if (!all.n) return;
        for (u32 k = 0; k < all.n; k++) { const Row *const was = altered.of(all.row[k].at); has.add(all.row[k].at, was ? was->is : own(all.row[k].at)); }
        if (d.uniforms >= 0) c.each(d.uniforms, [&](u32 at, u32 n, u8 *x) {
            for (u32 k = 0; k < all.n; k++) {
                const u32 row = all.row[k].at, from = std::max(at, row), to = std::min(at + n, row + ROW);
                if (from < to) memcpy(x + from - at, (const u8 *)all.row[k].is + from - row, to - from), memcpy((u8 *)has.row[k].is + from - row, (const u8 *)all.row[k].is + from - row, to - from);
            }
        });
        altered = want;
        if (has == all) return;
        const u32 own = d.uniforms >= 0 ? c.from[d.uniforms] : 0, n = d.uniforms >= 0 ? c.size(d.uniforms) : 0;
        d.uniforms = c.from.size(), c.from.push_back(c.bytes.size());
        u8 *const to = c.bytes.add(n);
        memcpy(to, c.bytes.data() + own, n);
        for (u32 k = 0; k < all.n; k++) if (memcmp(has.row[k].is, all.row[k].is, ROW)) c.piece(all.row[k].at, ROW, all.row[k].is);
        c.piece(0, 0, nullptr);
    }
    void narrow(Draw &d) const {  // the part of the frame buffer it may touch, if it isn't all from side to side
        const int off = (int)(d.scissor[2] & 0x3FF) * 2, a = (int)(d.scissor[0] >> 12 & 0x7FF) - off, b = (int)(d.scissor[1] >> 12 & 0x7FF) - off + 1, x = screen.x, w = screen.w;
        if (a <= x + 2 && b >= x + w - 2) return;
        const auto to = [&](int v) { return (u32)std::clamp((int)std::lround(x + w / 2.0f + (v - x - w / 2.0f) * K) + off, 0, 0x7FF); };
        if (a > x + 2) d.scissor[0] = (d.scissor[0] & ~(0x7FFu << 12)) | to(a) << 12;
        if (b < x + w - 2) d.scissor[1] = (d.scissor[1] & ~(0x7FFu << 12)) | (to(b) - 1) << 12;
    }

public:
    float margin = 4;                                  // what's as near as this to both sides goes from one to the other
    bool on = false;
    u32 widened = 0;  // draws, for the log
    bool works() const { return on || wide; }
    Across across() const { return {wide, (int)screen.x, screen.w / 2.0f, K}; }  // as it is after the packets that have been through here

    void before(Packet &p) {
        if (!on && !wide) { idle = true; return; }
        if (idle) idle = scene = false, coordinates = altered.n = 0, copies.clear(), asides.clear();  // (what's known of them is from before it was turned off)
        const bool whole = !p.uniforms.empty();
        u32 copy = 0;
        for (const Op &o : p.ops) switch (o.kind) {
            case Op::BIND: { const Bind &b = p.binds[o.at]; bound[b.unit & 7] = b.copy ? b.id : 0; break; }
            case Op::DRAW: {
                Draw &d = p.draws[o.at];
                if (d.uniforms >= 0) {
                    if (whole) now = p.uniforms[d.uniforms];
                    else p.changes.each(d.uniforms, [&](u32 at, u32 n, const u8 *x) { memcpy((u8 *)&now + at, x, n); });
                }
                if (d.key[0] >= 0) coordinates = coordinates_of(p.keys[d.key[0]], made);
                next = copy < p.copies.size() ? &p.copies[copy] : p.next;
                const How h = how(p, d);
                const Rows r = alters(p, d, h);
                if (h == FLAT) narrow(d);
                if (h == UNSEEN) d.scissor[1] = d.scissor[0] - (1 << 12 | 1);  // (nothing's inside)
                widened += h == SCENE;
                if (!whole) { tell(p, d, r); break; }
                if (d.uniforms < 0 && !(r == altered)) d.uniforms = p.uniforms.size(), p.uniforms.push_back(now);
                if (d.uniforms >= 0) for (u32 k = 0; k < r.n; k++) memcpy((u8 *)&p.uniforms[d.uniforms] + r.row[k].at, r.row[k].is, ROW);
                altered = r;
                break;
            }
            case Op::COPY: {
                const Copied &c = p.copies[o.at];
                copy = o.at + 1;
                const Area a = {c.x, c.y, c.w, c.h};
                if (c.shown) {
                    copies[c.to] = {wide, true, false, false, a}, screen = a, pictures++;
                    wide = on && scene, scene = false;
                } else {
                    const bool all = most(a), large = all && inside(view, a) && inside(a, view) && std::any_of(asides.begin(), asides.end(), [&](const Aside &s) { return s.large && pictures - s.seen < 60 && !memcmp(&s.at, &a, sizeof a); });
                    const bool aside = large || (!all && inside(view, a));
                    copies[c.to] = {wide, all, aside, c.clear, a};
                    if (aside) keep(a, large);
                }
                break;
            }
            case Op::DROP_COPY: copies.erase(o.at); break;
            case Op::SHOW: {
                Shown &s = p.shown[o.at];
                const auto c = copies.find(s.addr);
                if (!on) break;
                if (s.copy && c != copies.end() && c->second.wide) break;
                const int w = s.w * 3 / 4;
                s.x += (s.w - w) / 2, s.w = w, s.bare = true;
                break;
            }
            default: break;
        }
    }
};
