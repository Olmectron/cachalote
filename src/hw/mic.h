// The GameCube's microphone, which goes in the second card's slot. It hears in pieces: it calls when one is full, and the program takes it. Its state has its
// button, how fast it hears and how long a piece is.
#pragma once
#include <algorithm>

#include "../common.h"

struct Mic {
    bool calls = false;         // the program is to be told: a piece is full
    void select() { pos = 0; }  // a command begins
    u8 byte(u8 v);              // one goes in, one comes out
    bool on() const { return state >> 15; }
    u32 rate() const { return 11025 << std::min(state >> 11 & 3, 2); }
    u32 piece() const { return 16 << std::min(state >> 13 & 3, 2); }  // samples
    void full();                // so long later, a piece more
    bool silent = false;        // there's something, but it hears nothing

private:
    static constexpr u32 ROOM = 256;
    u16 state = 0;
    u8 command = 0;
    u32 pos = 0;
    s16 heard[ROOM]{};
    u32 in = 0, out = 0;        // bytes, for ever
};
