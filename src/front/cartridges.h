// The Game Boy Advance's games on the card, for the ones played on this console.
#pragma once
#include <string>
#include <vector>

namespace cartridges {
void open(const std::vector<std::string> &folders);    // those there are now
std::string next(const std::string &file, int by);     // a whole path; "" is among them: no cartridge
std::string name(const std::string &file);             // to be read, "" if there's none
}  // namespace cartridges
