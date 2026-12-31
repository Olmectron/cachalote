// The static translator: a program's PowerPC code made AArch64 code before it runs, whole. PowerPC instructions are all 4 bytes long, so
// a text section needs no search for its functions: every word of it is translated. docs/design.md has the how and why.
#pragma once
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

#include "cpu.h"

constexpr u32 k_translator = 8;  // raise it when the code made changes: what was kept on the card is made again

struct Code {
    u8 *rw = nullptr;       // the code's memory, to write
    u8 *rx = nullptr;       // the same, to run
    u32 size = 0, cap = 0;  // bytes
    u32 **pages = nullptr;  // Cpu::pages: 2^18 of them
    u32 *none = nullptr;    // the page of nothing translated
    u64 *ring = nullptr;    // Cpu::ring
    u32 enter = 0;          // where run() goes in
    struct Unit {
        u32 lo, hi; u32 host, host_size;
        std::vector<u32> words;  // the PowerPC code it was made from; none: it's of no use any more
        std::vector<std::pair<u32, u32>> doors;  // of one made before it was needed: where it can be gone into, and where that is in the host's. Nobody knows them until then
        bool module = false;     // all the code of a part that was linked while the program runs (System::a_module)
    };
    std::vector<Unit> units;
    std::unordered_map<u32, std::vector<u32>> in_page;  // which of them have words in each page of the memory: programs say what changed a line at a time
    std::deque<u32> ahead;  // where translate_ahead goes on
    std::unordered_map<u32, u32> waiting;  // the doors of those nobody has needed yet: which unit's
    std::unordered_map<u32, u32> patched;  // in which pages code that had been translated was changed, and how many times
    u32 guest_words = 0, rare_words = 0;  // instructions translated, those of them left to ppc_rare
    // Whether the host's memory from Cpu::mem on is as programs see theirs, 4 GB with the memory at each of its addresses and nothing where
    // the hardware is. (The platform says so before code_init, and gives faults in the code to code_fault.) Then an access is one instruction.
    // Otherwise each looks at its address first, and masks it.
    bool faults = false;
    // Without them, for a program that has page tables of its own (it has written their register): addresses past the memory are looked at as well
    bool paged = false;
    // Whether GQR0 is as the consoles' systems leave it, for floats as they are: pairs that go by it are loaded and stored without looking at it. Writing it
    // leaves the translated code, and a program that ever gives it another kind is translated again without this (sys_quantized0)
    bool floats0 = false;
    // What each GQR is given most often by the program, when that's a constant, and how often: pairs that go by it are turned into numbers in place,
    // having looked that it's so
    struct { u32 is = 0, times = 0; } usual[8];
    u32 varies = 0;         // which of them the program also gives something it worked out: a scale for each model, most often
    struct Site { u32 at, away; };  // an access that may turn out not to be to memory, and what to do then: places in words
    std::vector<Site> sites;
    u32 sites_away = 0;     // those that did
    u32 sites_busy = 0;     // somebody's looking or adding
};

void code_init(Code &k, u8 *rw, u8 *rx, u32 cap);  // writes the fixed parts
// Translates the words of [lo, hi), read from `mem` (the physical memory). `entries`: addresses inside that something may jump to by a
// pointer. Addresses are effective ones. False: no room left.
bool translate(Code &k, const u8 *mem, u32 lo, u32 hi, const std::vector<u32> &entries, bool part = false);  // (part: others that aren't here call its functions)
void code_forget(Code &k, u32 lo, u32 hi);  // these addresses' code isn't used again (it stays where it is)
void code_drop(Code &k, Code::Unit &u);     // nor this unit's, made from what isn't there any more
// The code from an address found only at run time: what direct branches reach from it, a few thousand instructions at most
bool translate_from(Code &k, const u8 *mem, u32 pc);
// One more piece of what comes after those, and of what they call, before it's needed: half a thousand instructions at most. False: there's no more of it
bool translate_ahead(Code &k, const u8 *mem, bool (*there)(const void *, u32 at, u32 n), const void *of);
inline u32 page_of(u32 pc) { return pc >> 12 & 0x3FFFF; }
inline u32 code_at(const Code &k, u32 pc) { return k.pages[page_of(pc)][pc >> 2 & 1023]; }
void code_flush(Code &k, u32 from, u32 size);  // the caches, after writing (the platform's)
// The code touched something that isn't memory, at this host address: where to go on. That access goes to C++ from now on. 0: it isn't in the code
u64 code_fault(Code &k, u64 pc);
// (the Wii U) What an instruction that calls the system may call straight away, the code not left for it: a function of the host's, (Cpu *), that never waits
// and wants no lock. As any function of the program's, it keeps no more than those have to. `floats`: it's given numbers with a fraction, or gives one. Null: it isn't one
extern void *(*g_code_direct)(u32 w, bool &floats);
inline void code_run(Code &k, Cpu &c) { ((void (*)(Cpu *))(k.rx + k.enter))(&c); }
