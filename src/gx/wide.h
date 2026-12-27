// A 4:3 program on a 16:9 screen, with more to see at the sides. The picture is as many points across as ever and is shown a third wider, so what
// must keep its form is drawn at three quarters of its width: a scene's projection, which then takes in more, and what's flat (the score, the
// menus), toward the middle. What goes from one side to the other (a sky, a fade, the picture used again as a texture) stays, and so does what's
// drawn aside to become a texture. A picture with no scene in it, a menu's or a film's, is shown at 4:3 as it is.
//
// It works on the packets, before they're painted: there all vertices are read, and what's a copy of the picture is known.
#pragma once
#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "paint.h"

class Wide {
    struct Area { u32 x = 0, y = 0, w = 640, h = 480; };
    struct Kept { bool wide, whole, aside; };          // a copy: of a widened picture, all of it, or of something drawn aside
    struct Aside { Area at; u32 seen; };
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
    How last = AS_IS;
    Area view;                                        // the last draw's viewport

    static bool inside(const Area &a, const Area &b) { return a.x + 2 >= b.x && a.y + 2 >= b.y && a.x + a.w <= b.x + b.w + 2 && a.y + a.h <= b.y + b.h + 2; }
    bool whole(const Area &a) const { return a.w * 10 >= screen.w * 9 && a.h * 10 >= screen.h * 8; }
    static Area viewport(const Uniforms &u) {
        const float w = std::fabs(u.view[0]) * EFB_W, h = std::fabs(u.view[1]) * EFB_H, x = (u.view[2] + 1) * EFB_W / 2 - w / 2, y = (u.view[3] + 1) * EFB_H / 2 - h / 2;
        const auto in = [](float v) { return (u32)std::clamp(v, 0.0f, 1024.0f); };
        return {in(x), in(y), in(w), in(h)};
    }
    // Something flat: from one side to the other; or at neither, out of the picture (it waits there until it's needed); or as any other
    How place(const Packet &p, const Draw &d) const {
        if (d.ib_count > 96) return FLAT;
        const Layout l = layout_of(d.mask);
        float low = 1e9f, high = -1e9f;
        for (u32 k = 0; k < d.ib_count; k++) {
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
        const float left = 2.0f * screen.x / EFB_W - 1, right = 2.0f * (screen.x + screen.w) / EFB_W - 1, near = 8.0f / EFB_W;
        return low <= left + near && high >= right - near ? AS_IS : low >= right || high <= left ? UNSEEN : FLAT;
    }
    How how(const Packet &p, const Draw &d) {
        view = viewport(now);
        const bool flat = now.proj[3][3] != 0;
        for (const Aside &a : asides) if (pictures - a.seen < 60 && inside(view, a.at)) return AS_IS;
        u32 used = 0;
        for (u32 t = 0; t < 8; t++) if (bound[t] && d.used >> t & 1) used |= 1 << t;
        bool of_picture = false;
        for (u32 t = 0; t < 8; t++) if (used >> t & 1) if (const auto c = copies.find(bound[t]); c != copies.end() && !c->second.aside) of_picture = true, scene |= c->second.wide && c->second.whole;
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
    void change(Uniforms &u, How h) const {
        if (h == SCENE) for (float &v : u.proj[0]) v *= K;
        if (h == FLAT) u.view[0] *= K, u.view[2] = middle() + (u.view[2] - middle()) * K;
    }
    void narrow(Draw &d) const {  // the part of the frame buffer it may touch, if it isn't all from side to side
        const int off = (int)(d.scissor[2] & 0x3FF) * 2, a = (int)(d.scissor[0] >> 12 & 0x7FF) - off, b = (int)(d.scissor[1] >> 12 & 0x7FF) - off + 1, x = screen.x, w = screen.w;
        if (a <= x + 2 && b >= x + w - 2) return;
        const auto to = [&](int v) { return (u32)std::clamp((int)std::lround(x + w / 2.0f + (v - x - w / 2.0f) * K) + off, 0, 0x7FF); };
        if (a > x + 2) d.scissor[0] = (d.scissor[0] & ~(0x7FFu << 12)) | to(a) << 12;
        if (b < x + w - 2) d.scissor[1] = (d.scissor[1] & ~(0x7FFu << 12)) | (to(b) - 1) << 12;
    }

public:
    bool on = false;
    u32 widened = 0;  // draws, for the log
    bool works() const { return on || wide; }

    void before(Packet &p) {
        if (!on && !wide) { idle = true; return; }
        if (idle) idle = scene = false, copies.clear(), asides.clear();  // (what's known of them is from before it was turned off)
        for (const Op &o : p.ops) switch (o.kind) {
            case Op::BIND: { const Bind &b = p.binds[o.at]; bound[b.unit & 7] = b.copy ? b.id : 0; break; }
            case Op::DRAW: {
                Draw &d = p.draws[o.at];
                if (d.uniforms >= 0) now = p.uniforms[d.uniforms];
                const How h = how(p, d);
                if (h == FLAT) narrow(d);
                if (h == UNSEEN) d.scissor[1] = d.scissor[0] - (1 << 12 | 1);  // (nothing's inside)
                widened += h == SCENE;
                if (h != last && d.uniforms < 0) d.uniforms = p.uniforms.size(), p.uniforms.push_back(now);
                if (d.uniforms >= 0) change(p.uniforms[d.uniforms], h);
                last = h;
                break;
            }
            case Op::COPY: {
                const Copied &c = p.copies[o.at];
                const Area a = {c.x, c.y, c.w, c.h};
                if (c.shown) {
                    copies[c.to] = {wide, true, false}, screen = a, pictures++;
                    wide = on && scene, scene = false;
                } else {
                    const bool all = whole(a), aside = !all && inside(view, a);
                    copies[c.to] = {wide, all, aside};
                    if (aside) {
                        const auto it = std::find_if(asides.begin(), asides.end(), [&](const Aside &s) { return !memcmp(&s.at, &a, sizeof a); });
                        if (it != asides.end()) it->seen = pictures;
                        else { if (asides.size() >= 16) asides.erase(asides.begin()); asides.push_back({a, pictures}); }
                    }
                }
                break;
            }
            case Op::DROP_COPY: copies.erase(o.at); break;
            case Op::PEEK: if (wide) { Peek &k = p.peeks[o.at]; k.x = (u32)std::clamp((int)std::lround(screen.x + screen.w / 2.0f + (k.x - screen.x - screen.w / 2.0f) * K), 0, (int)EFB_W - 1); } break;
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
