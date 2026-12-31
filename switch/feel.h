// What the controllers do in their players' hands: src/input/feel.h, given to the console.
#pragma once
#include "../src/input/feel.h"

namespace feel {
enum : u32 { LEFT = 1, RIGHT = 2, BOTH = 3 };
// For a player, of four; `own`: the console's own controls are theirs too. sides: which of two Joy-Cons. It lasts while it's said, or a twentieth of a second more
void put(u32 player, const Feel &f, u32 sides = BOTH, bool own = false);
void stop();   // all of it, now
void leave();  // and its thread
}  // namespace feel
