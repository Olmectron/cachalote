// The Game Boy's games for a Nintendo 64's Transfer Pak: those of Toronja Loader's list if it's on this card, with the saves each has there, and any other
// that's found by going through the folders.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "host.h"

namespace gameboy {
struct Save { std::string path, from; };                      // from: whose it is
struct Game { std::string path; };
std::vector<Game> of_toronja(const std::string &root);        // as its list has them, by name
std::string save_name(const std::string &path);               // what Toronja Loader calls its save: small letters and digits, with a hyphen for the rest
std::vector<Save> saves_of(const std::string &root, const std::string &home, const std::string &game);  // those there are, the likeliest first
std::string name(const std::string &path);                    // to be read
}  // namespace gameboy

// Asks for one and its save, on screens like the settings'. False: the program must end
bool choose_gameboy(const FrontHost &host, const std::function<void(const u32 *)> &show, bool playing, int player, std::string &game, std::string &save);
