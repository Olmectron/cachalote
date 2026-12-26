// The program's folder from when it had another name: g++ -std=c++20 -O1 tests/moved.cpp src/front/moved.cpp && ./a.out
#include <sys/stat.h>
#include <unistd.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "../src/front/moved.h"

void log_line(const char *f, ...) { va_list a; va_start(a, f), vfprintf(stderr, f, a), va_end(a); }
static int bad, all;
static void is(bool ok, const char *what) { all++, bad += !ok; if (!ok) printf("BAD: %s\n", what); }
static void put(const std::string &p, const std::string &text) { FILE *f = fopen(p.c_str(), "wb"); fputs(text.c_str(), f), fclose(f); }
static std::string get(const std::string &p) {
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) return "(none)";
    char b[4096];
    const size_t n = fread(b, 1, sizeof b, f);
    return fclose(f), std::string(b, n);
}
static bool there(const std::string &p) { struct stat s; return !stat(p.c_str(), &s); }
static void folder(const std::string &p) { mkdir(p.c_str(), 0777); }
static void old_one() {
    if (system("rm -rf moved-test")) exit(1);
    folder("moved-test");
    for (const char *d : {"", "/games", "/saves", "/saves/ABCD01", "/settings", "/cache", "/gba", "/pictures", "/more"}) folder(std::string("moved-test/old") + d);
    put("moved-test/old/games/one.iso", "a game"), put("moved-test/old/saves/ABCD01/card-a.raw", "a card"), put("moved-test/old/log.txt", "old log"), put("moved-test/old/gba/a.gba", "a cartridge");
    put("moved-test/old/last.txt", "moved-test/old/games/one.iso\n"), put("moved-test/old/folders.txt", "moved-test/older/games\r\nmoved-test/old\r\nmoved-test/old/more\r\n");
    put("moved-test/old/settings/one.iso.txt", "size = 2\ncartridge2 = moved-test/old/gba/a.gba\naround = moved-test/old/pictures/none.png\n");
}
int main() {
    const std::string a = "moved-test/old", b = "moved-test/new";
    old_one();
    is(!moved::bring(a, b).empty() && !there(a), "the whole folder, and the old one is gone");
    is(get(b + "/games/one.iso") == "a game" && get(b + "/saves/ABCD01/card-a.raw") == "a card", "what's in it");
    is(get(b + "/last.txt") == "moved-test/new/games/one.iso\n", "the last game");
    is(get(b + "/folders.txt") == "moved-test/older/games\r\nmoved-test/new\r\nmoved-test/new/more\r\n", "the other folders, and not one that begins like it");
    is(get(b + "/settings/one.iso.txt") == "size = 2\ncartridge2 = moved-test/new/gba/a.gba\naround = moved-test/old/pictures/none.png\n", "a game's settings, but for what isn't there");
    is(moved::bring(a, b).empty(), "nothing the next time");

    old_one(), folder(b), folder(b + "/games"), folder(b + "/saves"), put(b + "/games/two.iso", "another"), put(b + "/log.txt", "new log");
    is(!moved::bring(a, b).empty(), "both were there");
    is(get(b + "/games/one.iso") == "a game" && get(b + "/games/two.iso") == "another" && get(b + "/saves/ABCD01/card-a.raw") == "a card", "one with the other");
    is(get(b + "/log.txt") == "new log" && get(a + "/log.txt") == "old log", "nothing's written over, or lost");
    is(!there(a + "/games") && !there(a + "/saves"), "the emptied ones go");

    old_one(), folder(b), folder(b + "/saves"), folder(b + "/saves/ABCD01"), put(b + "/saves/ABCD01/card-a.raw", "played since");
    moved::bring(a, b);
    is(get(b + "/saves/ABCD01/card-a.raw") == "played since" && get(a + "/saves/ABCD01/card-a.raw") == "a card", "a game saved in both: each stays");
    if (system("rm -rf moved-test")) return 1;
    printf("%d of %d right\n", all - bad, all);
    return bad != 0;
}
