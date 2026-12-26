// The GameCube's network adapter, which some games play with others by: an Ethernet chip with 4 KB of its own (registers, then the pages where
// what comes is kept in a ring), behind another one that says what's plugged in. Its frames go to the other consoles as they are (net/together.h).
#pragma once
#include <deque>
#include <utility>
#include <vector>

#include "../common.h"

struct Wire {  // what it's plugged to
    virtual ~Wire() = default;
    virtual void send(const u8 *frame, u32 n) = 0;
    virtual bool take(std::vector<u8> &frame) = 0;
    virtual u32 number() = 0;  // this console's: no two alike
};
struct Lan {
    explicit Lan(Wire &w);
    void select() { at = 0; }            // what comes now is a command
    u8 byte(u8 v, bool out) { const u8 b = one(v, out); return tell ? told(v, b) : b; }  // one goes and one comes
    bool raised() { return std::exchange(raise, false); }  // it calls the program: once for each time
    void tick();                         // a thousand times a second
    u32 sent = 0, got = 0, lost = 0, now = 0;

private:
    Wire &wire;
    u8 r[0x1000]{};
    u8 mac[6];
    u8 causes = 0, asks = 0;             // of the chip in front: why it called, and for what it may
    u32 at = 0, command = 0, place = 0;
    bool raise = false;
    u32 quiet = 0;
    std::vector<u8> out;                 // what the program is putting together to send
    std::deque<std::vector<u8>> in;      // what came and doesn't fit yet
    const bool tell;
    u8 one(u8 v, bool out);
    u8 told(u8 went, u8 came);
    void reset();
    void write(u32 reg, u8 v);
    void cause(u8 bit);
    bool keep(const std::vector<u8> &f);
    void fill();
};
