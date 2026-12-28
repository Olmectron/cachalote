// Which language a game finds its console in, by the player's and by where it was sold.
// g++ -std=c++20 -O1 tests/language.cpp && ./a.out
#include <cstdio>
#include <cstring>

#include "../src/input/language.h"

using namespace language;
static int g_bad;
static void is(const char *what, u32 got, u32 good) { if (got != good) g_bad++, printf("%s: %s, and it's %s\n", what, k_names[got], k_names[good]); }
int main() {
    // the Switch's numbers: twelve as ours, then the others' kin
    static const u32 k_switch[18] = {JAPANESE, ENGLISH, FRENCH, GERMAN, ITALIAN, SPANISH, CHINESE, KOREAN, DUTCH, PORTUGUESE, RUSSIAN, TAIWANESE, ENGLISH, FRENCH, SPANISH, CHINESE, TAIWANESE, PORTUGUESE};
    for (u32 k = 0; k < 18; k++) is("a Switch's", of_switch(k), k_switch[k]);
    is("one that's new", of_switch(18), ENGLISH);
    const auto at = [](u32 switchs, Console c, char where) { return nearest(of_switch(switchs), offered(c, where)); };
    constexpr u32 LATIN = 14, SPAIN = 5, CANADA = 13, BRAZIL = 17;
    for (u32 s : {LATIN, SPAIN}) for (char w : {'E', 'P', 'S'}) for (Console c : {WII, WII_U}) is("Spanish, either", at(s, c, w), SPANISH);
    is("Spanish, a European GameCube's", at(LATIN, GAMECUBE, 'P'), SPANISH), is("an American one's", at(LATIN, GAMECUBE, 'E'), ENGLISH);
    is("Canada's", at(CANADA, WII, 'E'), FRENCH);
    is("Brazil's, on a Wii", at(BRAZIL, WII, 'E'), ENGLISH), is("on a Wii U", at(BRAZIL, WII_U, 'E'), PORTUGUESE), is("in Europe", at(BRAZIL, WII_U, 'P'), PORTUGUESE);
    is("German in America", at(GERMAN, WII, 'E'), ENGLISH), is("Russian, a Wii", at(RUSSIAN, WII, 'P'), ENGLISH), is("Russian, a Wii U", at(RUSSIAN, WII_U, 'P'), RUSSIAN);
    is("anything in Japan", at(SPAIN, WII, 'J'), JAPANESE), is("in Korea", at(SPAIN, WII, 'K'), KOREAN), is("Japanese in Europe", at(JAPANESE, WII, 'P'), ENGLISH);
    is("a program with no disc", nearest(SPANISH, 0), ENGLISH), is("one Chinese for the other", nearest(CHINESE, set_of(ENGLISH, TAIWANESE)), TAIWANESE);
    // the consoles' own numbers, as their libraries have them
    static const u8 k_wii[COUNT] = {0, 1, 3, 2, 5, 4, 7, 9, 6, 1, 1, 8}, k_cube[COUNT] = {0, 0, 2, 1, 4, 3, 0, 0, 5, 0, 0, 0};
    for (u32 l = 0; l < COUNT; l++) if (on_wii(l) != k_wii[l] || on_gamecube(l) != k_cube[l]) g_bad++, printf("%s has another number\n", k_names[l]);
    // whatever is asked for, it's one the console could be put in
    for (u32 l = 0; l < COUNT; l++) for (Console c : {GAMECUBE, WII, WII_U}) for (const char *w = "EJKPDFSIXYLMNQTWHRUV"; *w; w++) if (const u32 o = offered(c, *w); !has(o, nearest(l, o))) g_bad++, printf("%s in %c\n", k_names[l], *w);
    printf("language: %d wrong\n", g_bad);
    return g_bad > 0;
}
