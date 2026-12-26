// What a console keeps between games, in pieces: a copy of it all costs nothing, and only the pieces that changed go to the card. Cards for these
// consoles can take seconds for some megabytes, and meanwhile nobody reads the game's image from them.
#pragma once
#include <array>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "../common.h"

struct Blocks {
    static constexpr u32 SIZE = 0x4000;
    using Piece = std::array<u8, SIZE>;
    std::vector<std::shared_ptr<const Piece>> at;  // null: zeros; so is what's in the last one past the end
    u32 bytes = 0;
    u32 size() const { return bytes; }
    void resize(u32 n);
    void read(u32 from, void *to, u32 n) const;
    void write(u32 to, const void *from, u32 n);  // it grows if that's past its end
    void operator=(const std::vector<u8> &v) { *this = Blocks(), write(0, v.data(), v.size()); }
    static bool same(const std::shared_ptr<const Piece> &a, const std::shared_ptr<const Piece> &b);
    static bool zeros(const u8 *p, u32 n);
};

// A sum of what's written, to know if it's whole
u64 sum_of(const u8 *p, size_t n);

// A file of a fixed size that changes in place, by pieces of 8 KB: a memory card's. What will change is written beside it first, so that a console
// turned off in the middle leaves it as it was or as it should be
struct InPlace {
    std::string path;
    std::vector<u8> there;  // what the file has
    bool open(std::vector<u8> &out);             // its bytes; false: there's none
    bool write(const std::vector<u8> &now);      // false: it couldn't, and it should be tried again
};
