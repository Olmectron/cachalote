// Every file of a Wii U disc's image and its FNV-1a, read in pieces of odd sizes: wiiudisc IMAGE KEYS_FOLDER. For tests/wiiudisc.py
#include <cstdarg>

#include "../wiiu/zar.h"

static void walk(Tree &t, const std::string &at) {
    std::vector<Tree::Entry> v;
    if (!t.list(at, v)) { printf("%s can't be listed\n", at.c_str()); return; }
    for (const auto &e : v) {
        const std::string p = at.empty() ? e.name : at + "/" + e.name;
        if (e.folder) { walk(t, p); continue; }
        const auto f = t.open(p);
        u64 h = 0xCBF29CE484222325ull;
        u32 step = 1;
        std::vector<u8> b(200000);
        for (u64 k = 0; f && k < f->size; k += step, step = step * 7 % 199999 + 1) for (u32 j = 0, n = f->read(k, b.data(), step); j < n; j++) h = (h ^ b[j]) * 0x100000001B3ull;
        printf("%s %llu %016llx\n", p.c_str(), (unsigned long long)e.size, (unsigned long long)h);
    }
}
int main(int, char **v) {
    std::string why;
    const auto t = open_wiiu_disc(v[1], v[2], why);
    if (!t) return puts(why.c_str()), 1;
    walk(*t, "");
}
