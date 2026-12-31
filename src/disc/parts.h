// What the disc readers share.
#pragma once
#include <array>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

#include "disc.h"

#ifdef _WIN32
#define fseeko _fseeki64
#define ftello _ftelli64
#endif

// An image's file, or its parts one after the other: NAME.part0, NAME.part1... for cards whose files end at 4 GB (tools/split.py makes them),
// and a WBFS's own way, NAME.wbfs, NAME.wbf1...
struct Image {
    struct Part { FILE *f; u64 from, size; };
    std::vector<Part> parts;
    u64 size = 0;
    ~Image() { for (Part &p : parts) fclose(p.f); }
    bool add(const std::string &path) {
        FILE *f = fopen(path.c_str(), "rb");
        if (!f) return false;
        setvbuf(f, nullptr, _IONBF, 0);  // (what's asked for is large: in one go, and straight to its place)
        fseeko(f, 0, SEEK_END);
        parts.push_back({f, size, (u64)ftello(f)}), size += parts.back().size;
        return true;
    }
    bool open(const std::string &path) {
        if (!add(path)) return false;
        const std::string stem = path.substr(0, path.size() - std::min<size_t>(path.size(), 1));
        if (path.size() > 6 && !path.compare(path.size() - 6, 6, ".part0")) for (int n = 1; add(stem + std::to_string(n)); n++) {}
        else if (path.size() > 5 && !path.compare(path.size() - 5, 5, ".wbfs")) for (int n = 1; n < 10 && add(stem + std::to_string(n)); n++) {}
        return true;
    }
    void swap(Image &o) { parts.swap(o.parts), std::swap(size, o.size); }
    bool read(u64 at, void *to, u32 n) {
        const u32 have = at >= size ? 0 : (u32)std::min<u64>(n, size - at);
        for (u32 done = 0; done < have;) {
            const Part *p = &parts[0];
            while (at + done >= p->from + p->size) p++;
            const u64 inside = at + done - p->from;
            const u32 now = (u32)std::min<u64>(have - done, p->size - inside);
            if (fseeko(p->f, inside, SEEK_SET) || fread((u8 *)to + done, 1, now, p->f) != now) return false;
            done += now;
        }
        memset((u8 *)to + have, 0, n - have);
        return true;
    }
};

// The keys there are that may be the Wii's common one, to be tried: in `common_key` (HOME/common.key) and in the files other programs make of it,
// in that folder, the card's own one, or beside the image
typedef std::array<u8, 16> Key;
std::vector<Key> wii_keys(const std::string &common_key, const std::string &image);

struct Packed : Disc {  // an image that has the partitions' data as it is
    virtual int part_at(u64 at) = 0;  // the one whose data starts there; -1: none
    virtual bool part_read(int part, u64 at, void *to, u32 n) = 0;
};
std::unique_ptr<Packed> open_rvz(const std::string &path, std::string &why);
std::unique_ptr<Disc> open_wad(const std::string &path, const std::string &common_key, std::string &why);
