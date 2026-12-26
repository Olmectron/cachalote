// The screens of Game Boy Advances played on this console, beside the game's: where each goes, by how many there are.
#pragma once
#include "../gx/render.h"

namespace screens {
constexpr int W = 1920, H = 1080;
u32 count(u32 advances);                        // of ways to lay them, 1 to 4 of them
const char *name(u32 advances, u32 which);
Beside places(u32 advances, u32 which, bool mirrored, bool wide);  // wide: the game's picture is 16:9
}  // namespace screens
