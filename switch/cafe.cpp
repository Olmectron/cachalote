#include "cafe.h"

#include <switch.h>
#include <sys/stat.h>

#include <vector>

#include "../src/common.h"

#ifdef __SWITCH2__
std::string cafe_next(const std::string &, const std::string &, const std::string &) { return "Wii U games run on the Switch 1 for now."; }
#else
static std::string words(const char *path) {
    char t[64] = "";
    if (FILE *f = fopen(path, "r")) t[fread(t, 1, 63, f)] = 0, fclose(f);
    return t;
}
std::string cafe_next(const std::string &home, const std::string &game, const std::string &back) {
    if (!envHasNextLoad()) return "The homebrew menu is needed to go from one program to another.";
    if (R_FAILED(romfsInit())) return "This program's file can't be read again.";
    // (written only when it isn't this version's: what's told last is that it's whole)
    const std::string there = home + "/wiiu", program = there + "/cachalote-u.nro", which = there + "/cachalote-u.txt", ours = words("romfs:/cachalote-u.txt");
    std::string why;
    struct stat s;
    if (ours.empty() || words(which.c_str()) != ours || stat(program.c_str(), &s)) {
        mkdir(there.c_str(), 0777), remove(which.c_str());
        FILE *const from = fopen("romfs:/cachalote-u.nro", "rb"), *const to = from ? fopen(program.c_str(), "wb") : nullptr;
        bool good = to;
        std::vector<u8> d(1 << 20);
        for (size_t n; good && (n = fread(d.data(), 1, d.size(), from));) good = fwrite(d.data(), 1, n, to) == n;
        if (to) good &= !fclose(to);
        if (from) fclose(from);
        if (FILE *f = good ? fopen(which.c_str(), "w") : nullptr) fputs(ours.c_str(), f), fclose(f);
        else why = "The program for Wii U games can't be written to the card.";
    }
    romfsExit();
    if (why.empty()) envSetNextLoad(program.c_str(), ("\"" + program + "\" \"" + game + "\"" + (back.empty() ? "" : " \"back=" + back + "\"")).c_str());
    return why;
}
#endif
