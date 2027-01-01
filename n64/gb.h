// A Game Boy's cartridge in a Transfer Pak: what the console's programs read and write of it, as its own chip (the one that changes its banks) has it.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "../src/common.h"

namespace n64 {

struct GbCart {
    std::vector<u8> rom, ram;
    std::string rom_path, save_path;
    enum Chip : u8 { PLAIN, MBC1, MBC2, MBC3, MBC5, CAMERA } chip = PLAIN;
    bool clock = false;             // it has one: its five registers are kept after the save's own bytes
    bool open = false, upper = false;
    u32 bank = 1, ram_bank = 0;
    bool changed = false;
    u8 clock_now[5]{}, latched[5]{};
    std::vector<u8> tail;           // what the save's file has after its bytes: another program's clock, kept as it was
    static bool load(const std::string &rom, const std::string &save, GbCart &to, std::string &why);
    std::string name() const;
    u8 read(u32 a);
    void write(u32 a, u8 v);
    std::string before;             // where a copy of the save as it was goes, when it's first written
    std::function<void()> keep();   // what writes the save's file, as it is now
    static inline void (*written)(const std::string &save) = [](const std::string &) {};  // and is called then
};

}  // namespace n64
