// A Nintendo 64 cartridge's contents, from a file: as it is (.z64), with each two bytes turned (.v64), each four (.n64), or any of them in a .zip.
#pragma once
#include <string>
#include <vector>

#include "../src/common.h"

namespace n64 {

struct Rom {
    std::vector<u8> data;     // the highest byte first, as the console reads it
    std::string title;        // as its header has it
    char id[5]{};             // what kind it is, two letters, and its region's
    u8 version = 0;
    u32 chip = 6102;          // the one that lets it start: each kind has its own start code, and what it leaves for it
    bool fifty = false;       // it's for televisions of fifty fields a second
    u64 sum = 0;              // of all of it
    enum Save : u8 { ASKS, NOTHING, EEPROM_4, EEPROM_16, SRAM, SRAM_3, FLASH } save = ASKS;  // ASKS: as it's used
    u8 pace = 1;                   // how many fields a picture takes at least: for programs that count their films' pictures, and never made more on the console
    u32 at(u32 a) const { return a + 4 <= data.size() ? be32(&data[a]) : 0; }
};

// `head`: only its first 4 KB, for a list
bool open_rom(const std::string &path, Rom &r, std::string &why, bool head = false);
bool named_as_rom(const std::string &path);  // by its name: .z64 .v64 .n64, or .zip
// A Game Boy's, for a Transfer Pak: .gb or .gbc, or either in a .zip
bool named_as_gb(const std::string &path);
bool open_gb(const std::string &path, std::vector<u8> &to, std::string &why);

}  // namespace n64
