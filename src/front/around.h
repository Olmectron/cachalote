// A picture of the player's own around the game's: a PNG, JPEG or BMP file, filling the screen. If it has a hole, one that's seen through or a
// large rectangle of a single color, the game goes in it; if not, in its usual place, and the picture is seen at its sides.
#pragma once
#include <string>
#include <vector>

#include "../gx/render.h"

namespace around {
void open(const std::string &folder);     // the files there are now
std::string next(const std::string &file, int by);  // "" is among them: nothing around
std::string name(const std::string &file);          // to be read, or "" if it isn't there
bool read(const std::string &file, Around &to, bool wide = false);  // wide: the game's picture is 16:9
                                                       // it takes a while: tenths of a second
}  // namespace around
