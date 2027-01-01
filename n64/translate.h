// The Nintendo 64's translator: its processor's code made the host's, a function at a time and whole, the first time something goes there. What was made is
// kept by what it was made from, so a part of the program that comes back to its place is there already. docs/n64.md has the how and why.
#pragma once
#include <memory>
#include <unordered_map>
#include <vector>

#include "cpu.h"

namespace n64 {

struct Machine;

struct Code {
    explicit Code(Machine &m);
    ~Code();
    Machine &m;
    u8 *rw = nullptr, *rx = nullptr;  // the code's memory, to write and to run
    u32 size = 0, cap = 0;
    u32 era = 0;                      // how many times all of it was made anew
    bool full = false;                // the coprocessor had no place for its own: as soon as nothing of it runs, it's made anew

    struct Door { u32 pc, host; };
    struct Link { u32 site, stub, to; };     // a branch out of it to a place of the program's: in the host's code, its own way out, and where it goes
    struct Unit {
        std::vector<u32> pcs;                // its words' addresses, in order, and the words
        std::vector<u32> words;              // (as the memory has them)
        struct Run { u32 k, n; };
        std::vector<Run> runs;               // those that follow one another, in one page
        std::vector<Door> doors;             // where it can be gone into
        std::vector<Link> links;
        u32 host = 0, bytes = 0;
        bool on = false;                     // it's in the tables
        bool fr = false;                     // made for a program with its 32 floating point registers apart (Status' FR)
    };
    std::vector<std::unique_ptr<Unit>> units;
    std::unordered_map<u32, std::vector<Unit *>> by_door, by_page;  // (by_page: the address' highest 20 bits)
    struct In { Unit *of; u32 link; };
    std::unordered_map<u32, std::vector<In>> waiting;                 // the links that go to each address
    u32 **tables[2]{};                       // Cpu::pages, one for each of the two kinds
    std::unordered_map<u32, u32 *> aside[2];  // those of pages that were put somewhere else: when they're back, it's looked at whether they have what they had
    struct Here { u32 at = ~0u, times = 0, all = 0; };
    std::unordered_map<u32, Here> here[2];    // what each of those pages was when its code was last looked at: whose memory, and what `times` said of it
    std::vector<u32> times;                   // how many times each page of the memory was given for changed
    std::vector<u32> who;                     // which of those pages was last gone into there
    u32 all_times = 0;                        // and all of them at once
    u32 *none = nullptr;
    u32 enter = 0, leave[2]{}, rare[2]{}, read[2]{}, write[2]{};  // the fixed parts, for each of the two kinds
    u32 made = 0, words_made = 0, rares = 0, came_back = 0, moved = 0;

    void clear();
    bool ready(u32 pc);                      // that there's code for that address. False: it can't be (there's nothing there)
    void suspend(u32 page);                  // what's there may have changed
    void suspend_all();
    void unmapped(u32 a, u32 n);             // those addresses are somewhere else now, or nowhere
    void memory_changed(u32 at, u32 n);      // of the physical memory
    void stale(u32 address, u32 n);          // the program says so
    u32 at(u32 pc) const;
    bool enter_page(u32 kind, u32 pc);       // one that comes and goes: false, there's nothing there now

    // the host's part (make_a64.cpp, make_x64.cpp)
    void fixed();
    struct Block { u32 pc, n; };             // n: instructions, with the one in the delay slot
    bool make(Unit &u, const std::vector<Block> &blocks, const std::unordered_map<u32, u32> &words);
    void patch(u32 site, u32 to);            // that branch goes there from now on

private:
    void put_on(Unit &u), take_off(Unit &u);
    void come_back(u32 kind, u32 page, bool look);
    void put_aside(u32 page);
    bool still(const Unit &u);
    Unit *create(u32 pc);
};
void run(Machine &m);                        // while there's time in the slice
void code_memory(u8 *&rw, u8 *&rx, u32 &cap);  // the platform's
void code_flush(u8 *rw, u8 *rx, u32 n);        // (the caches, after writing)

inline bool is_fixed(u32 a) { return a >> 30 == 2; }  // that address is always the same place of the memory

// ---- of an instruction
inline bool is_branch(u32 w) {
    const u32 op = w >> 26;
    return (op == 0 && ((w & 63) == 8 || (w & 63) == 9)) || (op == 1 && !(w >> 16 & 12)) || (op >= 2 && op <= 7) || (op >= 20 && op <= 23) || (op == 17 && (w >> 21 & 31) == 8);
}
inline bool is_eret(u32 w) { return (w & 0xFE00003F) == 0x42000018; }
inline bool stops(u32 w) { return w >> 26 == 0 && ((w & 63) == 12 || (w & 63) == 13); }  // (a call to the system, a break)
inline bool uses_floats(u32 w) { const u32 op = w >> 26; return op == 17 || op == 49 || op == 53 || op == 57 || op == 61; }

}  // namespace n64
