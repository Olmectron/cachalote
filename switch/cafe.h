// Wii U games are another program's, so that this one's memory stays the Wii's and the GameCube's: it goes in this one's own file, and is put on the card to be run.
#pragma once
#include <string>

// The program that comes after this one is that one, with this game; back: what's run after it. "": it's so. Otherwise, why it isn't
std::string cafe_next(const std::string &home, const std::string &game, const std::string &back);
