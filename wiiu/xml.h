// The console's XML files, as far as they're needed: a value by its name, of a file with one of each.
#pragma once
#include <cstring>
#include <string>
#include <vector>

#include "../src/common.h"

namespace xml {
inline std::string value(const std::vector<u8> &x, const std::string &name) {
    const std::string s(x.begin(), x.end());
    size_t a = s.find("<" + name);
    if (a == s.npos || (a = s.find('>', a)) == s.npos) return "";
    std::string v = s.substr(a + 1, s.find('<', a) - a - 1);
    static const struct { const char *from, *to; } k_marks[] = {{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&#39;", "'"}, {"&amp;", "&"}};
    for (const auto &m : k_marks) for (size_t p = 0; (p = v.find(m.from, p)) != v.npos; p++) v.replace(p, strlen(m.from), m.to);
    return v;
}
}  // namespace xml
