// The screen when no program runs: a layout by the graphics chip (or nothing), and a picture over all of it, which is where menus are.
#pragma once
#include "../gx/gx.h"
#include "../gx/render.h"
#include "../hw/system.h"
#include "layout.h"

struct Stage {
    System &s;                 // one of its own, that never runs: its memory has the textures
    const u32 w, h;            // the window's
    static constexpr u32 SHOWN = 0x01000000, FIRST = 0x00004000, SECOND = 0x00C00000, WIDE = 640, TALL = 528;
    Renderer &r() const { return *s.gx->render; }
    void put(WiiLayout &l, u32 at = FIRST) const { l.place(s, at); }
    // What it looks like now, without showing it: seen_width by seen_height of its middle, 16 by 9
    bool look(WiiLayout &l, float seen_width, float seen_height, std::vector<u8> &to, u32 &tw, u32 &th) const {
        l.draw(s, {0, 0, 640, 360}, true, seen_width, seen_height), copy(640, 360, SHOWN + 0x200000);
        return r().look(SHOWN + 0x200000, to, tw, th);
    }
    // over: 1280x720, R lowest, A how much hides what's under it; null: as it was
    void show(WiiLayout *l, const u32 *over, float seen_width = 608, float seen_height = 456) const {
        if (over) r().note((const u8 *)over, 1280, 720, true);
        if (l) {
            l->draw(s, {0, 0, WIDE, TALL}, true, seen_width, seen_height);
            copy(WIDE, TALL, SHOWN);
        }
        s.gx->flush(), r().present(s, SHOWN, 2 * WIDE, WIDE, l ? TALL : 0, w, h, 0);
    }

private:
    void copy(u32 cw, u32 ch, u32 to) const {  // the frame buffer's corner, which is left black
        const auto bp = [&](u32 reg, u32 v) { const u8 b[5] = {0x61, (u8)reg, (u8)(v >> 16), (u8)(v >> 8), (u8)v}; s.gx->feed(b, 5); };
        bp(0x49, 0), bp(0x4A, (cw - 1) | (ch - 1) << 10), bp(0x4B, to >> 5), bp(0x4D, 2 * cw >> 5), bp(0x4E, 256);
        bp(0x4F, 0xFF00), bp(0x50, 0), bp(0x51, 0xFFFFFF), bp(0x41, 3 << 3), bp(0x40, 1 << 4), bp(0x52, 1 << 14 | 1 << 11);
    }
};
