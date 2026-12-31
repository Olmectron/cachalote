// A program that waits by going round and round, whatever the round's shape: a list of tasks looked at again and again, say. (The translator knows
// the simplest ones by their instructions: idle_loop and still_loop.) Now and then its instructions are done one by one: back at the same place with
// the same registers, with what it read as it was and nothing asked of the hardware, it'll do just that until something it reads changes, and the time
// till then is saved. (What it writes before reading it is nobody's: a thread that lets others go first has its registers written to memory and back.)
// Some look at the clock meanwhile, to give up after so long: then what they make of the time differs in each round. Such a round is done twice more
// as if some time had gone by, by one with those registers spoilt too: if both come back to the same, nothing depends on them till then. (The same is
// done with what changes by itself and may be nobody's: registers an interrupt left where a thread keeps its own.)
#pragma once
#include <cstring>
#include <vector>

#include "../ppc/cpu.h"

struct System;
struct Code;
struct Still {
    bool waits(System &s);  // at a slice's start, with no interrupt waiting; it may leave the program a bit further on
    void happened(System &s);   // an interrupt. It comes back, as a rule, to where it was: the round's start, that's left without code till then
    bool comes_back(System &s); // at a place without code: whether it's that one, and it goes on waiting
    void let_go(Code &k);       // (its code's back)
    u32 rounds = 0;  // found, for the log
    enum : u32 { NO_LIST, EITHER, ALL };  // it doesn't ask for it; it's the same to it if the chip has taken it all; or not
    struct Word { u32 at, was, how; };
    struct Round {
        u32 pc = 0, length = 0;
        u64 until = 0;                   // the time it's known to go on till
        u64 used = 0;
        bool clock = false;              // it looks at it
        bool floats = false;             // it does something with the floating point registers: if not, they may be another thread's by now
        u32 list = NO_LIST, status = 0;  // whether it asks how the list goes, and what it's told
        std::vector<u8> start;           // the registers there
        std::vector<Word> seen;          // all it depends on
        std::vector<u64> places;         // its instructions, in order: `spot`
    };

private:
    enum : u32 { READ = 1, WRITTEN = 2, WHOLE = 4 };  // (READ: before it was written)
    bool look(System &s, u32 known);     // known: how long the round is that has this place, 0 if none does
    bool round(System &s, u32 most);
    bool step(System &s);                // false: something that may not be repeated, or a register of the system's
    bool later(System &s, const u8 *was);
    bool either_way(System &s, const u8 *was);
    bool touch(const Cpu &c, u32 at, u32 bytes, u32 how);  // before it's read or written; false: written and not in memory, or too much
    void clear() { words.clear(), memset(slots, 0, sizeof slots); }
    bool as_it_was(const Cpu &c) const;
    // The rounds' instructions: where, and with which stack, for the same routine is called by who waits and by who works; and its round's length
    struct Place { u64 spot; u32 length; };
    std::vector<Place> places;           // in order
    std::vector<u64> now;                // this one's, as they come
    std::vector<Word> words, seen;       // what a round reads and writes, as it was; and all it depends on
    u16 slots[1024];                     // where in `words`, + 1, by address
    struct Doubt { u32 at, a, b; bool fresh; };  // a word it reads that changes by itself, maybe for nothing; and two things it has said
    std::vector<Doubt> doubtful;
    std::vector<u32> nobodys, matter;    // those that were for nothing, and those that do matter: each with its round's place
    Round last[16];                      // (the same one may be there with other things in what it reads: whose the floating point registers are, say)
    Round *holds = nullptr;        // it's at that one's start now
    u32 comes = 0, had = 0;              // where it's to come back to, and the place of its code
    bool clock = false, floats = false;
    u32 list = NO_LIST, status = 0;
    u64 until = 0;
    u32 ahead = 32, steps = 0;           // ahead: lines of the screen to save, when it looks at the clock
    u64 next_look = 0, next_try = 0;     // where no round is known, and where one is
    u64 next_long = 0, longer = 0;       // where a long one is, and how much later each time it isn't one
};
