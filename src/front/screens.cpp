#include "screens.h"

#include <algorithm>

namespace screens {
namespace {
// The box the game's picture is fitted in, and the Advances', 3:2 each. `over`: they're on the game's picture, which has the whole screen
struct Way { const char *name; Place game, advance[4]; bool over = false; };
constexpr Place ALL = {0, 0, W, H};
const Way k_one[] = {
    {"Game, with it beside", {0, 0, 1440, 1080}, {{1440, 380, 480, 320}}},
    {"Half and half", {0, 180, 960, 720}, {{960, 220, 960, 640}}},
    {"Large, game beside", {1440, 360, 480, 360}, {{0, 60, 1440, 960}}},
    {"Game above, it below", {400, 0, 1120, 700}, {{690, 705, 540, 360}}},
    {"On the game, in a corner", ALL, {{1416, 736, 480, 320}}, true},
    {"On the game, small", ALL, {{1536, 816, 360, 240}}, true},
};
const Way k_two[] = {
    {"Game, with them beside", {0, 0, 1440, 1080}, {{1440, 200, 480, 320}, {1440, 560, 480, 320}}},
    {"One at each side", {480, 180, 960, 720}, {{0, 380, 480, 320}, {1440, 380, 480, 320}}},
    {"Game above, them below", {400, 0, 1120, 700}, {{402, 710, 540, 360}, {978, 710, 540, 360}}},
    {"Large, game below", {480, 645, 960, 435}, {{0, 0, 960, 640}, {960, 0, 960, 640}}},
    {"On the game, in corners", ALL, {{24, 816, 360, 240}, {1536, 816, 360, 240}}, true},
};
const Way k_three[] = {
    {"Game, with them beside", {0, 0, 1440, 1080}, {{1440, 40, 480, 320}, {1440, 380, 480, 320}, {1440, 720, 480, 320}}},
    {"Game above, them below", {400, 0, 1120, 700}, {{138, 710, 540, 360}, {690, 710, 540, 360}, {1242, 710, 540, 360}}},
    {"In four parts", {150, 0, 810, 540}, {{960, 0, 810, 540}, {150, 540, 810, 540}, {960, 540, 810, 540}}},
    {"On the game, in corners", ALL, {{1536, 24, 360, 240}, {24, 816, 360, 240}, {1536, 816, 360, 240}}, true},
};
const Way k_four[] = {
    {"Two at each side", {480, 180, 960, 720}, {{0, 210, 480, 320}, {1440, 210, 480, 320}, {0, 550, 480, 320}, {1440, 550, 480, 320}}},
    {"Game, with them beside", {0, 0, 1515, 1080}, {{1515, 0, 405, 270}, {1515, 270, 405, 270}, {1515, 540, 405, 270}, {1515, 810, 405, 270}}},
    {"Game above, them below", {400, 0, 1120, 755}, {{0, 760, 480, 320}, {480, 760, 480, 320}, {960, 760, 480, 320}, {1440, 760, 480, 320}}},
    {"Large, game beside", {1440, 360, 480, 360}, {{0, 60, 720, 480}, {720, 60, 720, 480}, {0, 540, 720, 480}, {720, 540, 720, 480}}},
    {"On the game, in corners", ALL, {{24, 24, 360, 240}, {1536, 24, 360, 240}, {24, 816, 360, 240}, {1536, 816, 360, 240}}, true},
};
struct Ways { const Way *list; u32 count; };
#define WAYS(k) {k, (u32)(sizeof k / sizeof *k)}
const Ways k_ways[4] = {WAYS(k_one), WAYS(k_two), WAYS(k_three), WAYS(k_four)};
const Ways &of(u32 n) { return k_ways[std::clamp(n, 1u, 4u) - 1]; }
}  // namespace

u32 count(u32 n) { return of(n).count; }
const char *name(u32 n, u32 which) { return of(n).list[which % count(n)].name; }
Beside places(u32 n, u32 which, bool mirrored, bool wide) {
    const Way &w = of(n).list[which % count(n)];
    Beside b;
    b.n = std::clamp(n, 1u, 4u);
    const Place &g = w.game;
    const int a = wide ? 16 : 4, h = wide ? 9 : 3, width = std::min(g.w, g.h * a / h) & ~1, height = std::min(g.h, g.w * h / a) & ~1;
    b.game = {g.x + (g.w - width) / 2, g.y + (g.h - height) / 2, width, height};
    for (u32 k = 0; k < b.n; k++) b.advance[k] = w.advance[k];
    if (mirrored) {
        b.game.x = W - b.game.x - b.game.w;
        for (u32 k = 0; k < b.n; k++) b.advance[k].x = W - b.advance[k].x - b.advance[k].w;
    }
    return b;
}
}  // namespace screens
