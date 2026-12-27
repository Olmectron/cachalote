// An icon in the Switch's HOME menu: an installed title with a small program (nx-hbloader, main.nso) that starts this one with a game. Taken from
// Toronja Loader. Its files are encrypted with two of the keys of the console's own, read from their owner's prod.keys when one is made.
#pragma once
#include <string>
#include <vector>

#include "../common.h"

namespace icon {
struct Keys {
    u8 header[2][16], area[16];  // header_key, key_area_key_application_00
    bool load(const std::string &prod_keys);
};
struct Icon {
    u64 id = 0;                  // id_of()
    std::string name, author;    // UTF-8
    std::vector<u8> picture;     // a JPEG, 256x256
    std::string nro, args;       // what it starts: "sdmc:/...", and its arguments (the program's path first)
};
struct Content {
    u8 id[16], type;             // 0 meta, 1 program, 3 control
    std::vector<u8> file;
};
struct Package {
    std::vector<Content> contents;  // the meta's last
    std::vector<u8> nsp;            // all of them, for another installer
};
struct Shortcut {                   // what whoever wants one says of it
    u64 id;
    std::string name, author, game;  // the game's file
};
u64 id_of(const std::string &path);  // 01ff3f and a sum of the game's path: another file of the same game has another icon
inline bool ours(u64 id) { return id >> 40 == 0x01FF3F; }
bool make(const Icon &icon, const Keys &keys, Package &out, std::string &why);
}  // namespace icon
