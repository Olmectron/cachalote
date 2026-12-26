// What's pressed and touched, as menus want it: once, again and again while a direction is held, or as a tap.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "../input/controls.h"

struct Touch { bool on = false; int x = 0, y = 0; };  // on a picture of 1280x720
struct Input {
    u32 held = 0, down = 0;      // now; since the last time
    u32 moves = 0;               // of UP, DOWN, LEFT and RIGHT, by whatever means: just pressed, or again as they're held
    int tap_x = -1, tap_y = -1;  // a finger that came and went without moving
    int start_x = -1, start_y = -1, slid = 0;  // where the finger that's there came down, and how much it has gone up since the last time
    u32 swiped = 0;              // of the moves, a finger's
    void next(u32 now, const Touch &t) {  // sixty times a second
        using namespace controls;
        down = now & ~held, held = now;
        const auto way = [](u32 v) { return (v | v >> 12 & 0xF0) & 0xF0; };  // (the left stick's are twelve bits up)
        static_assert(LS_UP >> 12 == UP && LS_RIGHT >> 12 == RIGHT && (UP | DOWN | LEFT | RIGHT) == 0xF0);
        const u32 ways = way(held);
        moves = way(down);
        if (!ways || moves) still = 0;
        else if (++still >= 24 && (still - 24) % 5 == 0) moves = ways;
        again = still != 0;
        // a finger that goes up, down or to a side is the same as those buttons
        tap_x = tap_y = -1, swiped = 0, slid = t.on && on ? last_y - t.y : 0, last_y = t.y;
        if (t.on) {
            if (!on) start_x = from_x = t.x, start_y = from_y = t.y, moved = false;
            u32 m = 0;
            if (std::abs(t.y - from_y) > 44) m = t.y < from_y ? DOWN : UP;
            else if (std::abs(t.x - from_x) > 70) m = t.x < from_x ? RIGHT : LEFT;
            if (m) moves |= swiped = m, moved = true, from_x = t.x, from_y = t.y;
        } else if (on && !moved) tap_x = from_x, tap_y = from_y;
        if (!(on = t.on)) start_x = start_y = -1;
    }
    bool pressed() const { return !again; }  // the moves are a press's, not a held button's
    bool finger(int &x, int &y) const { return x = from_x, y = from_y, on && !moved; }

private:
    u32 still = 0;
    bool on = false, moved = false, again = false;
    int from_x = 0, from_y = 0, last_y = 0;
};

// For tests: buttons and touches at these pictures, 10-12:down,40-41:t640x400
struct Script {
    struct Press { u32 from, to, b; Touch t; };
    std::vector<Press> presses;
    u32 frame = 0;
    bool read(const char *list) {
        using namespace controls;
        static const struct { const char *name; u32 b; } k_names[] = {{"a", A}, {"b", B}, {"x", X}, {"y", Y}, {"up", UP}, {"down", DOWN}, {"left", LEFT}, {"right", RIGHT}, {"l", L}, {"r", R}, {"plus", PLUS}, {"minus", MINUS}, {"r3", R3}, {"rsup", RS_UP}, {"rsdown", RS_DOWN}};
        while (*list) {
            Press p{};
            char name[16];
            int n = 0;
            if (sscanf(list, "%u-%u:%15[a-z0-9]%n", &p.from, &p.to, name, &n) != 3) return false;
            p.t.on = sscanf(name, "t%dx%d", &p.t.x, &p.t.y) == 2;
            for (const auto &k : k_names) if (!strcmp(name, k.name)) p.b = k.b;
            if (!p.b && !p.t.on) return false;
            presses.push_back(p), list += n;
            if (*list == ',') list++;
        }
        return true;
    }
    void next(u32 &held, Touch &t) {
        for (const Press &p : presses) if (frame >= p.from && frame < p.to) held |= p.b, t = p.t.on ? p.t : t;
        frame++;
    }
};
