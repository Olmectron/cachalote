// The GameCube's microphone, as its system's library talks to it: what it is, its state, a piece heard and taken, and one that nobody took.
// g++ -std=gnu++20 -O1 tests/mic.cpp src/hw/mic.cpp src/input/mic.cpp -o mic && ./mic
#include "../src/hw/mic.h"

#include <cstdio>
#include <string>

#include "../src/input/mic.h"

static int bad, done;
static void is(const char *what, u32 got, u32 want) { done++; if (got != want) bad++, printf("%s: %x, not %x\n", what, got, want); }
static s16 g_next;
static bool g_on;

int main() {
    mic::g_listen = [](bool yes) { g_on = yes; };
    mic::g_hear = [](s16 *to, u32 n, u32 rate) { is("rate", rate, 22050); while (n--) *to++ = g_next++; };
    Mic m;
    const auto ask = [&](u8 command, u32 skip, u32 n) { m.select(), m.byte(command); u32 v = 0; while (skip--) m.byte(0); while (n--) v = v << 8 | m.byte(0); return v; };
    const auto set = [&](u16 v) { m.select(), m.byte(0x80), m.byte(v >> 8), m.byte(v); };
    is("what it is", ask(0, 1, 4), 0x0A000000);
    m.select(), m.byte(0xFF), is("reset", ask(0x40, 0, 2), 0);
    set(0x8000 | 1 << 13 | 1 << 11), is("state", ask(0x40, 0, 2), 0xA800), is("on", m.on() && g_on, 1), is("piece", m.piece(), 32), is("rate", m.rate(), 22050);
    g_next = 0x1230, m.full(), is("calls", m.calls, 1);
    m.select(), m.byte(0x20);
    for (u32 k = 0; k < 32; k++) { u32 v = m.byte(0); v = v << 8 | m.byte(0), is("heard", v, 0x1230 + k); }
    is("no more", m.byte(0), 0);
    for (u32 k = 0; k < 9; k++) m.full();  // (room for eight)
    is("lost", ask(0x40, 0, 2) >> 9 & 1, 1), is("told once", ask(0x40, 0, 2) >> 9 & 1, 0), is("its oldest", ask(0x20, 0, 2), 0x1250 + 32);
    mic::press(), is("button", ask(0x40, 0, 2) >> 8 & 1, 1);
    mic::blow(), m.full(), is("a breath isn't what's heard", g_next, (s16)(0x1230 + 32 * 10));
    set(0), is("off", m.on() || g_on, 0);
    printf("%d of %d right\n", done - bad, done);
    return bad != 0;
}
