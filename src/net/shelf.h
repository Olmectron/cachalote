// A Game Boy's game that another console lends, for a Transfer Pak (lender.h has the other side): the rooms there are, the games of one of them and their
// saves. What's taken is kept in cachalote/transfer/lent, and goes back whenever the game writes it; what couldn't goes back the next time that console is found.
#pragma once
#include <set>
#include <string>
#include <vector>

#include "../common.h"

namespace shelf {
enum State { OFF, OPENING, LOOKING, GOING, READY, TAKING, AWAY };  // AWAY: whoever lent something isn't there any more, and is looked for
struct Save { std::string name, when; };
struct Game { u32 id = 0; std::string name; std::vector<Save> saves; };
struct Seen {
    State state = OFF;
    std::vector<std::string> rooms;   // LOOKING: who lends
    std::string whose;                // from GOING on
    std::vector<Game> games;          // from READY on
    u32 got = 0;                      // TAKING: in a hundred
    u32 taken = 0;                    // how many were, and the last one's files
    std::string game, save;
    std::set<std::string> lent;       // all the saves
    std::string said;                 // the last that happened, in words
    u32 changes = 0;                  // another number each time something else is to be shown (but `got`)
};
extern const bool k_there;            // this build has a link
void open(const std::string &home, bool wireless);  // looks for rooms
void go(u32 room);
void take(u32 game, int save);        // one of `games`, and of its saves; -1: a new one
void close();                         // (what's going back has a moment to get there)
Seen seen();
void written(const std::string &save);  // a cartridge's save was written: it goes back, if it was lent
bool here(const std::string &save);     // it was lent, and by this link: it isn't what was left of another day's
inline bool is_lent(const std::string &path) { return path.find("/transfer/lent/") != path.npos; }
}  // namespace shelf
