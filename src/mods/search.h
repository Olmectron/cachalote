// A search of a game's memory for a number, to make a cheat of it: where it is, and then which of those places still have what they should as the game goes on.
#pragma once
#include <string>
#include <vector>

#include "../common.h"

struct Search {
    enum Type : u8 { BYTE, HALF, WORD, FLOAT, TYPES };                          // of the numbers looked for, as they are in the console
    enum Keep : u8 { EQUAL, CHANGED, SAME, MORE, LESS };                        // to a number; and against the last time
    struct Part { u32 at; u8 *p; u32 n; };                                      // of its memory
    static const char *const k_types[TYPES];
    static bool parse(Type t, const std::string &s, u32 &bits);                 // as somebody writes it: 100, -5, 0x64, 2.5
    static std::string show(Type t, u32 bits);
    static u32 size_of(Type t) { return t == BYTE ? 1 : t == HALF ? 2 : 4; }

    std::vector<Part> parts;                                                    // where to look (whoever has the memory says)
    Type type = WORD;
    bool on = false;
    u64 found = 0;                                                              // places
    void begin(const u32 *value);                                               // every place, or those that have it
    void keep(Keep k, u32 value = 0);
    void end();
    std::vector<u32> places(size_t most) const;                                 // the first ones
    u32 read(Type t, u32 at) const;
    void write(Type t, u32 at, u32 bits) const;

    // Those kept at a number, whatever the game does
    struct Held { u32 at, bits; Type type; };
    std::vector<Held> held;
    const Held *is_held(u32 at) const;
    void hold(Type t, u32 at, u32 bits, bool yes);

private:
    std::vector<std::vector<u8>> was;                                           // the parts, the last time
    std::vector<std::vector<u64>> here;                                         // a bit for each place
    u8 *at(u32 a, u32 n) const;
};
