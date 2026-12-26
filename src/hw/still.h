// A program that waits by going round and round, whatever the round's shape: a list of tasks looked at again and again, say. (The translator knows
// the simplest ones by their instructions: idle_loop and still_loop.) Now and then its instructions are done one by one: back at the same place with
// the same registers, with what it wrote as it was and nothing asked of the hardware, it'll do just that until something happens, and the time till
// then is saved.
#pragma once
#include <vector>

#include "../ppc/cpu.h"

struct System;
struct Still {
    bool waits(System &s);  // at a slice's start, with no interrupt waiting; it may leave the program a bit further on
    void happened() { holds = 0; }
    u32 rounds = 0;  // found, for the log

private:
    bool round(System &s, u32 most);
    bool keep(const Cpu &c, u32 at, u32 bytes);  // what's there before it's written; false: not in memory, or too much
    std::vector<u32> places, now;  // the rounds' instructions, in order; and this one's
    struct Word { u32 at, was; };
    std::vector<Word> wrote;
    u32 longest = 0, steps = 0, holds = 0;   // `holds`: slices it's taken for granted, as memory may change with no interrupt
    u64 next_look = 0, next_try = 0;         // where no round is known, and where one is
};
