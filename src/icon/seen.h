// The last picture of a game, kept when it's left.
#pragma once
#include <string>

#include "../common.h"

namespace icon {
std::string seen_file(const std::string &home, const std::string &game);
void keep_seen(const std::string &file, const u8 *rgba, u32 w, u32 h, bool wide);
}  // namespace icon
