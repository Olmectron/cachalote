// A game's options in their file, those of files from before, and where the screens go.
// g++ -std=c++20 -O1 tests/options.cpp src/input/{options,controls,mic}.cpp src/front/screens.cpp && ./a.out
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "../src/front/screens.h"
#include "../src/input/options.h"

const bool k_gba = true;
void log_line(const char *f, ...) { va_list a; va_start(a, f), vfprintf(stderr, f, a), va_end(a); }
static int bad, all;
static void is(bool ok, const char *what) { all++, bad += !ok; if (!ok) printf("BAD: %s\n", what); }
static void write_file(const char *text) { FILE *f = fopen("options-test.txt", "w"); fputs(text, f), fclose(f); }
static std::string file() { FILE *f = fopen("options-test.txt", "r"); char b[4096]; const size_t n = fread(b, 1, sizeof b, f); return fclose(f), std::string(b, n); }

int main() {
    using namespace controls;
    {
        Options o;
        o.save("options-test.txt"), is(file().empty(), "as they come, nothing is written");
        is(o.quarters(false) == 6 && o.quarters(true) == 8 && !o.plan(false).mask(), "chosen by itself, and no Advances");
        o.handheld = 6, o.docked = 9, o.show_fps = o.show_stats = 1, o.controls.kind[1] = ADVANCE, o.controls.kind[2] = AWAY, o.cartridge[1] = "sdmc:/a folder/one = two.gba", o.layout[0] = 3, o.mirrored = 1, o.wireless = 0;
        o.save("options-test.txt");
        Options p;
        is(p.load("options-test.txt"), "it opens");
        is(p.handheld == 6 && p.docked == 9 && p.show_fps && !p.show_size && p.show_stats && p.cartridge[1] == o.cartridge[1] && p.layout[0] == 3 && p.mirrored && !p.wireless, "they come back");
        const JoyPlan a = p.plan(false);
        is(a.mask(JoyPlan::HERE) == 2 && a.mask(JoyPlan::AWAY) == 4 && a.cartridge[1] == o.cartridge[1] && !a.wireless, "whose Advances are where");
        is(!p.plan(true).mask(), "none in a Wii's game");
    }
    {
        Options o;
        write_file("size = 3\ngba = 3\nlink = 1\n"), o.load("options-test.txt");
        is(o.handheld == 12 && o.docked == 12 && o.link == 1 && o.plan(false).mask(JoyPlan::AWAY) == 3, "a file from before");
    }
    remove("options-test.txt");
    // each picture in the screen, with its own shape, and none over another unless it's one of the small ones over the game's corners
    const auto in = [](const Place &p) { return p.x >= 0 && p.y >= 0 && p.w > 0 && p.h > 0 && p.x + p.w <= screens::W && p.y + p.h <= screens::H; };
    const auto over = [](const Place &a, const Place &b) { return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; };
    for (u32 n = 1; n <= 4; n++) for (u32 k = 0; k < screens::count(n); k++) for (int way = 0; way < 4; way++) {
        const bool wide = way & 1;
        const Beside b = screens::places(n, k, way & 2, wide);
        bool good = b.n == n && in(b.game) && std::abs(b.game.w * (wide ? 9 : 3) - b.game.h * (wide ? 16 : 4)) <= 32, apart = true;
        for (u32 a = 0; a < n; a++) {
            good &= in(b.advance[a]) && std::abs(b.advance[a].w * 2 - b.advance[a].h * 3) <= 6 && b.advance[a].w >= 240;
            for (u32 c = 0; c < a; c++) apart &= !over(b.advance[a], b.advance[c]);
        }
        char what[128];
        snprintf(what, sizeof what, "%u Advances, \"%s\"%s%s", n, screens::name(n, k), wide ? ", wide" : "", way & 2 ? ", the other way around" : "");
        is(good, what), is(apart, what);
        bool covered = false;
        for (u32 a = 0; a < n; a++) covered |= over(b.game, b.advance[a]);
        if (covered && !way) printf("over the game: %s\n", what);
    }
    printf("%d of %d right\n", all - bad, all);
    return bad != 0;
}
