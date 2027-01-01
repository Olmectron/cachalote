// Discs: an image file read as the drive would, whatever its format; and what's on a disc.
#pragma once
#include <array>
#include <memory>
#include <string>
#include <vector>

#include "../common.h"

struct Disc {
    virtual ~Disc() = default;
    virtual bool read(u64 at, void *to, u32 n) = 0;  // past the end or never written: zeros. False: the file can't be read
    virtual bool whole(u64 at, void *to, u32 n) { return read(at, to, n); }  // the disc itself, on the Wii too (what isn't in a partition)
    // what the program sees: the disc itself on the GameCube, the game partition's decrypted data on the Wii
    bool wii = false;
    char id[7]{};
    int number = 0;  // of a game on more than one: its place among them, from 0
    std::string title, path;  // its name, and the image's

    struct File { std::string path; u64 at; u32 size; };
    std::vector<File> files();  // its file table
    // What was installed on the console instead of being on a disc (.wad): the first half of its number, the list of its contents and its ticket as they
    // come, and each content by the number it has in that list
    struct Title { u32 high; std::vector<u8> list, ticket; };
    std::unique_ptr<Title> installed;
    virtual const std::vector<u8> *content(u32) { return nullptr; }  // (null: it isn't there, or can't be read)
    virtual void begin() {}  // its program does: whatever is better read before it's asked for
};

// Opens an image: ISO/GCM, CISO, WBFS, RVZ (its Wii discs' data isn't encrypted), or a title to install (WAD). A Wii disc's data is encrypted with keys the user has to supply from their own console:
// `common_key` is a 16-byte file. `why`: what went wrong, for people.
std::unique_ptr<Disc> open_disc(const std::string &path, const std::string &common_key, std::string &why);

// What tells a disc from another: a sum of its header and its main program
u64 disc_sum(Disc &d);

std::array<u8, 20> sha1(const u8 *p, size_t size);
// AES-128 in CBC mode, decrypting, for Wii partitions
void aes_decrypt(const u8 key[16], u8 iv[16], const u8 *from, u8 *to, u32 n);
