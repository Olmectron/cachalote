// What a screen of options says of a row, when it's more than there's room for: the right stick goes through it, or a finger on it. It begins again
// with another row.
#pragma once
#include "canvas.h"
#include "input.h"

struct Scroll {
    bool keys(Input &in, const ui::Screen &s) {  // sixty times a second; s: as it was drawn. True: it moved
        const ui::Words w = ui::words_of(s);
        const int was = at, most = std::max(0, (int)w.lines.size() - w.room);
        const u32 way = in.held & (controls::RS_UP | controls::RS_DOWN);
        if (!way) still = 0;
        else if (!still++ || (still > 18 && still % 5 == 0)) at += way & controls::RS_UP ? -1 : 1;
        if (most && in.start_x >= ui::k_px && in.start_y >= w.y - 10 && in.start_y < ui::k_end + 16) {  // (a finger that began there moves nothing else)
            in.moves &= ~in.swiped, rest += in.slid;
            at += rest / ui::Words::STEP, rest %= ui::Words::STEP;
        } else rest = 0;
        at = std::clamp(at, 0, most);
        return at != was;
    }
    void fit(ui::Screen &s) {  // before it's drawn
        if (const std::string now = s.about.empty() ? "" : s.about[0].text; now != of) of = now, at = 0;
        const ui::Words w = ui::words_of(s);
        s.about_at = at = std::clamp(at, 0, std::max(0, (int)w.lines.size() - w.room));
    }

private:
    int at = 0, still = 0, rest = 0;
    std::string of;
};
