// What codes do (codes.h), sixty times a second: each kind's lines as the cheat program they're for would do them, without it being in the console's memory.
// Those that put instructions in the program's code have them there, in the room its system leaves for such things, and they're translated with the rest.
#pragma once
#include <map>

#include "codes.h"

namespace codes {
struct Memory {                                   // the program's
    virtual ~Memory() = default;
    virtual u8 *at(u32 a, u32 n) = 0;             // null: there's none there
    virtual void changed(u32 a, u32 n) {}         // it was written to, and it may have been code
    virtual bool is_code(u32 a) { return false; } // of the program's
    virtual void call(u32 a) {}                   // a function of its own runs, and comes back
};
struct Runner {
    void take(const Book &b, bool on);  // the ones that are on; none, with `on` false
    void first(Memory &m);              // the program was just loaded: what's written in its code whatever happens is written before that's translated
    void field(Memory &m);
    void forget() { undo.clear(); }     // another program's there now
    bool any() const { return !patches.empty() || !replays.empty() || !lines.empty() || !undo.empty(); }
    u32 busy = 0;                       // lines done the last time

private:
    static constexpr u32 ROOM = 0x80001900, ROOM_END = 0x80002F00;  // (the systems' own things end before it and begin after it)
    std::vector<u32> patches;                 // four words each
    std::vector<std::vector<u32>> replays;    // each its own lines
    std::vector<u32> lines;                   // all the Gecko ones, one after another, as one program
    std::map<u32, u32> placed;                // of those with instructions, by their first line: where they are
    std::map<u32, u32> undo;                  // what was in the code before
    u32 room = ROOM;
    bool again = false;                       // what's on has changed: the code goes back to what it was before anything else
    u32 gr[16]{};
    struct { u32 times, next; } block[16]{};
    void put(Memory &m, u32 a, u32 v, u32 n);
    u32 get(Memory &m, u32 a, u32 n);
    void patch(Memory &m, bool only_code);
    void replay(Memory &m, const std::vector<u32> &w, bool only_code);
    void gecko(Memory &m);
    void gecko_first(Memory &m);
    u32 place(Memory &m, u32 line, u32 count);  // the instructions after that line, in the console's memory. 0: there's no more room
    void insert(Memory &m, u32 at, u32 line, u32 count);
};
}  // namespace codes
