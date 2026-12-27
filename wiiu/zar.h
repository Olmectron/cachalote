// A Wii U game's files: the archive some keep them in (.wua), or a folder with code, content and meta in it.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "../src/common.h"

struct Tree {
    struct Entry { std::string name; bool folder; u64 size; };
    struct File { virtual ~File() = default; u64 size = 0; virtual u32 read(u64 at, void *to, u32 n) = 0; };  // how much there was
    virtual ~Tree() = default;
    virtual std::unique_ptr<File> open(const std::string &path) = 0;  // from its top: content/..., without a slash first. Null: there's none
    virtual bool look(const std::string &path, Entry &e) = 0;
    virtual bool list(const std::string &path, std::vector<Entry> &to) = 0;
    bool read_all(const std::string &path, std::vector<u8> &to) {
        auto f = open(path);
        if (!f) return false;
        to.resize(f->size);
        return f->read(0, to.data(), (u32)f->size) == f->size;
    }
};
// A .wua (its first title that isn't an update), a disc's image (.wud, .wux), or a folder. `home`: where the user has the keys discs need
std::unique_ptr<Tree> open_tree(const std::string &path, const std::string &home, std::string &why);
std::unique_ptr<Tree> open_wiiu_disc(const std::string &path, const std::string &home, std::string &why);  // disc.cpp
