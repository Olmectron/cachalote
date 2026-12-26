// A picture's file, PNG, JPEG or BMP, read.
#pragma once
#include <string>
#include <vector>

#include "../common.h"

namespace picture {
bool is_one(const char *file);                 // by its name's end
std::vector<std::string> in(const std::string &folder);  // the names of those there, in order
// R lowest, not multiplied by its alpha. least: no side smaller
bool read(const u8 *p, size_t n, int &w, int &h, std::vector<u32> &px, std::string &why, int least = 8);
bool read(const std::string &path, int &w, int &h, std::vector<u32> &px, std::string &why, int least = 8);
}  // namespace picture
