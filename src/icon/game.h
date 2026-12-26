// The pictures a game has of itself: those on its disc, its saves' and the last one it was left with.
#pragma once
#include <atomic>

#include "../front/banner.h"
#include "shot.h"

namespace icon {
Shot shot(const char *what, Shot::Place place, int w, int h, const u8 *data, u32 format, const u8 *colors, u32 color_format);  // from a texture
// The largest pictures among an archive's textures (banner.h), with something to see and none clear all over
std::vector<Shot> of_archive(const std::vector<u8> &archive, const char *what, size_t most);
std::vector<Shot> of_disc(Disc &d, size_t most, const std::atomic<bool> &stop);  // those of its title's files, of the kinds many games have
std::vector<Shot> of_saves(const std::string &folder, const Disc &d);  // a memory card's, or the Wii's storage
// The last picture of a game, kept when it's left
std::string seen_file(const std::string &home, const std::string &game);
void keep_seen(const std::string &file, const u8 *rgba, u32 w, u32 h, bool wide);
}  // namespace icon
