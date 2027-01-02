#pragma once
#include "cover.h"
#include <algorithm>
namespace icon {
struct PreviewBatch {
    static constexpr int size = 48;
    const int first, end, total;
    PreviewBatch(int block, int n) : first(block*size), end(std::min(first+size,n)), total(n) {}
    std::string progress(int done) const {
        return std::to_string(first+done) + "/" + std::to_string(end) + " (" + std::to_string(total) + ")";
    }
};
struct Match { u64 id; std::string name; };
enum Category { Grids, Icons, Heroes, Logos };
struct Artwork { std::string url, thumb; bool wide; };
std::string steamgrid_key(const std::string &home);
bool steamgrid_save_key(const std::string &home, const std::string &key);
bool save_art(const std::string &path, const void *data, size_t bytes);
bool matches(Net &, const std::string &key, const std::string &title, std::vector<Match> &, std::string &why);
bool gallery(Net &, const std::string &key, u64 id, Category kind, std::vector<Artwork> &, std::string &why);
bool image_file(Net &, std::string url, std::string &file, std::string &why);
}
