// Miis: as the Wii keeps them (74 bytes each), the file it keeps them in, and the Switch's own made into them.
#pragma once
#include <array>
#include <vector>

#include "../common.h"

using Mii = std::array<u8, 74>;
// One of the Switch's, as its system hands it over (nn::mii::CharInfo, 0x58 bytes). stock: which of the six it always has, or -1 for one somebody made
Mii mii_of_switch(const u8 *c, int stock);
// The Wii's file, RFL_DB.dat, with these in it (none: six of our own). was: the one there is, whose other half is kept; null: there's none
std::vector<u8> mii_file(const std::vector<Mii> &all, const std::vector<u8> *was);
