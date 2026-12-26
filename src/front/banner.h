// What a disc shows of itself before it runs, its opening.bnr: a GameCube's has a small picture and some lines; a Wii's, what its menu
// plays in the disc's channel: a moving picture, another for the channel's small window, and a sound.
#pragma once
#include <string>
#include <vector>

#include "../disc/disc.h"

struct Tune {  // what's heard: once, or over and over from `again`
    std::vector<s16> stereo;
    u32 rate = 0, again = ~0u;  // (frames)
    u32 frames() const { return stereo.size() / 2; }
};
struct Banner {
    std::string name, maker, about;       // UTF-8
    std::vector<u32> picture;             // the GameCube's, 96x32, R lowest; empty: none
    std::vector<u8> channel, icon;        // the Wii's, unpacked: archives with a layout, its animations and its textures (layout.h)
    std::vector<u8> tune;                 // as it's in the file (read_tune): it's long to decode
};
bool read_banner(const std::vector<u8> &file, bool wii, bool japanese, Banner &to);
bool read_banner(Disc &d, Banner &to);
bool read_tune(const std::vector<u8> &file, Tune &to);

// The files in one of the Wii's archives, by name
struct Archived { std::string path; u32 at, size; };
std::vector<Archived> archive_files(const u8 *p, size_t n);
