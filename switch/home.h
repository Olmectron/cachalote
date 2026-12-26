#pragma once
#include "../src/icon/package.h"

namespace home {
bool from_icon();  // this program was opened by one of its icons
bool installed(u64 id);
bool install(const char *self, const icon::Shortcut &s, const std::vector<u32> &picture, std::string &why);  // self: this program's file
bool remove(u64 id, std::string &why);
}  // namespace home
