// What games save, as files that other programs have too: Dolphin's folders, as they are. A GameCube's memory card is GC/REGION/Card A, with a .gci file for each
// save; what a Wii keeps for its titles is Wii/title/..., with their own folders and files. Whoever copies one of them from there to here, or back, has moved it.
#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "../common.h"

namespace saves {
// ---- files that a console turned off in the middle leaves as they were, or as they should be: what's new is written beside them first
using Parts = std::vector<std::pair<const u8 *, u32>>;           // one after the other; no address: zeros
struct Part { u32 at; const u8 *p; u32 n; };
bool write_all(const std::string &path, const Parts &all);       // another in its place
bool write_some(const std::string &path, const std::vector<Part> &some);  // the same one, with these changed
void finish(const std::string &folder);                          // for all in it: what had been begun
bool read_all(const std::string &path, std::vector<u8> &to, size_t most = 64 << 20);
void make_folders(const std::string &path);                      // it, and those it's in
std::vector<std::pair<std::string, bool>> names_in(const std::string &folder);  // in order; true: a folder

// A name as those consoles have it, and as a file's in a PC. What can't be in one is two underscores, its code and two more
std::string to_file(const std::string &name);
std::string from_file(const std::string &file);

// ---- a GameCube's memory card, made of the saves in a folder
struct Card {
    using Save = std::vector<u8>;                                 // a .gci file: 64 bytes that say what it is, and its blocks
    // The card, with this game's saves and, while there's room to spare, those of others. id: the disc's; before: a whole card's file, of when they were kept
    // as one: what's in it goes to the folder, and it's left with another name
    std::vector<u8> open(const std::string &folder, const char *id, const std::string &before = {}, bool others = true);
    static std::vector<u8> look(const std::string &folder, const char *id, const std::string &before = {});  // the same without others', and nothing is written
    // What's in it now goes to the folder. False: some of it couldn't be written, or the program is in the middle of it: once more in a while
    bool write(const std::vector<u8> &card);
    static std::vector<Save> of(const std::string &home, const char *id, const std::string &before);  // this game's, from the one or the other
    static std::string folder_of(const std::string &home, const char *id) { return home + "/GC/" + region_of(id[3]) + "/Card A"; }
    static const char *region_of(char c);
    static std::vector<u8> empty(u32 blocks, bool japanese);      // as the console's own menu leaves one. Of 8 KB each, and five of them aren't for saves
    static bool saves_in(const std::vector<u8> &card, std::vector<Save> &to);  // false: it isn't whole
    static bool right(const Save &s);
    static std::string file_of(const Save &s);
    static bool sign(Save &s, const std::vector<u8> &card);       // for the few that are tied to the card they were made in. True: it's one, and it's this card's now
private:
    std::string folder, ours;                                     // ours: the game's, six letters
    std::map<std::string, std::pair<std::string, Save>> there;    // by what it is: its file, and what that has
    static std::string key(const Save &s) { return std::string((const char *)s.data(), 6) + std::string((const char *)s.data() + 8, 32); }
    static std::vector<u8> build(const char *id, bool others, std::vector<std::pair<std::string, Save>> all, std::map<std::string, std::pair<std::string, Save>> *in);
};
}  // namespace saves
