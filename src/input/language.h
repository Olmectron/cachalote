// The language a game finds its console in. It looks there once, as it starts, and speaks that one, or another if it hasn't got it. A console could be put only in those of where it was sold,
// and its games are ready for those and no others (some look for a folder of that name, and there would be none): what's asked for is given if it's one of them, or what's nearest to it, or English.
#pragma once
#include <algorithm>
#include <bit>
#include <iterator>

#include "../common.h"

namespace language {
// Numbered as the Wii U does, and as the Switch's system does its first twelve
enum Language : u32 { JAPANESE, ENGLISH, FRENCH, GERMAN, ITALIAN, SPANISH, CHINESE, KOREAN, DUTCH, PORTUGUESE, RUSSIAN, TAIWANESE, COUNT };
inline constexpr const char *k_names[COUNT] = {"Japanese", "English", "French", "German", "Italian", "Spanish", "Chinese, simplified", "Korean", "Dutch", "Portuguese", "Russian", "Chinese, traditional"};
inline u32 console = ENGLISH;  // this console's own
// Then the Switch's has Britain's English, Canada's French, Latin America's Spanish, the two Chinese by other names, and Brazil's Portuguese. The older consoles had one of each
inline u32 of_switch(u32 v) {
    static constexpr u8 k_kin[] = {ENGLISH, FRENCH, SPANISH, CHINESE, TAIWANESE, PORTUGUESE};
    return v < COUNT ? v : v - COUNT < std::size(k_kin) ? k_kin[v - COUNT] : (u32)ENGLISH;
}

enum Console { GAMECUBE, WII, WII_U };
template <class... T> constexpr u32 set_of(T... l) { return ((1u << l) | ...); }
// Those that console could be put in, a bit each, where a game with this letter in its code was sold. (An American GameCube had none to choose)
inline u32 offered(Console c, char where) {
    constexpr u32 europe = set_of(ENGLISH, FRENCH, GERMAN, ITALIAN, SPANISH, DUTCH), america = set_of(ENGLISH, FRENCH, SPANISH);
    switch (where) {
        case 'J': return set_of(JAPANESE);
        case 'K': case 'Q': case 'T': return c == GAMECUBE ? set_of(ENGLISH) : set_of(KOREAN);
        case 'W': return set_of(ENGLISH);
        case 'E': case 'N': case 0: return c == GAMECUBE ? set_of(ENGLISH) : c == WII ? america : america | set_of(PORTUGUESE);
        default: return c == WII_U ? europe | set_of(PORTUGUESE, RUSSIAN) : europe;
    }
}
inline bool has(u32 offered, u32 l) { return l < COUNT && offered >> l & 1; }
inline u32 nearest(u32 wanted, u32 offered) {
    const u32 kin = wanted == CHINESE ? (u32)TAIWANESE : wanted == TAIWANESE ? (u32)CHINESE : wanted;
    return has(offered, wanted) ? wanted : has(offered, kin) ? kin : !offered || has(offered, ENGLISH) ? (u32)ENGLISH : std::countr_zero(offered);
}
// As the two older ones number them. (A GameCube of elsewhere than Europe had always 0 there)
inline u8 on_gamecube(u32 l) { return l == GERMAN ? 1 : l == FRENCH ? 2 : l == SPANISH ? 3 : l == ITALIAN ? 4 : l == DUTCH ? 5 : 0; }
inline u8 on_wii(u32 l) { static constexpr u8 k[COUNT] = {0, 1, 3, 2, 5, 4, 7, 9, 6, 1, 1, 8}; return k[l]; }
}  // namespace language
