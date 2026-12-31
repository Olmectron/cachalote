// mic: the GamePad's microphone. What it hears goes round a buffer of the program's, 32000 samples a second, some each three thousandths; the program asks how many
// are waiting and from where, and says how many it has taken.
#include "../src/input/mic.h"

#include "cafe.h"

namespace cafe {
namespace {
constexpr u32 RATE = 32000, SOME = 96;
struct Status { b32 state, waiting, at; };
struct Room { b32 samples, buffer; };
struct { bool begun, open; u32 samples, buffer, waiting, at; u64 since; u32 set[16]; } g;
enum : s32 { NOT_OPEN = -1, NOT_ONE = -2, NOT_BEGUN = -5, NO_SUCH = -8 };

s32 MICInit(u32 which, u32, const Room *room, b32 *error) {
    const auto wrong = [&](s32 e) { if (error) *error = (u32)e; return -1; };
    if (which) return wrong(NO_SUCH);  // (a second GamePad's)
    if (!room || !room->buffer || room->samples < 0x500) return wrong(NOT_BEGUN);
    g = {true, false, room->samples, room->buffer}, g.set[0] = RATE, g.set[4] = 1;
    LOG("[mic] the program takes the GamePad's: room for %u samples\n", g.samples);
    if (error) *error = 0;
    return 0;
}
s32 right(s32 h) { return h ? NOT_ONE : !g.begun ? NOT_BEGUN : 0; }
s32 MICOpen(s32 h) {
    if (const s32 e = right(h)) return e;
    if (!g.open) g.open = true, g.waiting = g.at = 0, g.since = now(), mic::listen(true);
    return 0;
}
s32 MICClose(s32 h) {
    if (const s32 e = right(h)) return e;
    if (!g.open) return NOT_OPEN;
    return g.open = false, mic::listen(false), 0;
}
s32 MICUninit(s32 h) {
    if (const s32 e = right(h)) return e;
    if (g.open) MICClose(h);
    return g.begun = false, 0;
}
s32 MICGetStatus(s32 h, Status *to) {
    if (const s32 e = right(h)) return e;
    if (g.open) {
        const u64 each = (u64)TICKS * SOME / RATE;
        u64 n = (now() - g.since) / each;
        if (n * SOME > g.samples) g.since += (n - g.samples / SOME) * each, n = g.samples / SOME;
        g.since += n * each;
        for (; n; n--) {
            s16 p[SOME];
            mic::read(p, SOME, RATE);
            for (u32 k = 0; k < SOME; k++) *at<b16>(g.buffer + (g.at + g.waiting + k) % g.samples * 2) = (u16)p[k];
            g.waiting += SOME;
            if (g.waiting > g.samples) g.at = (g.at + g.waiting - g.samples) % g.samples, g.waiting = g.samples;  // (the oldest are gone)
        }
    }
    if (to) to->state = g.open ? 3 : 1, to->waiting = g.waiting, to->at = g.at;
    return 0;
}
s32 MICSetDataConsumed(s32 h, u32 n) {
    if (const s32 e = right(h)) return e;
    if (!g.open) return NOT_OPEN;
    n = std::min(n, g.waiting);
    return g.waiting -= n, g.at = (g.at + n) % g.samples, 0;
}
s32 MICGetState(s32 h, u32 which, b32 *to) { if (const s32 e = right(h)) return e; if (to) *to = which < 16 ? g.set[which] : 0; return 0; }
s32 MICSetState(s32 h, u32 which, u32 v) { if (const s32 e = right(h)) return e; if (which && which < 16) g.set[which] = v; return 0; }
const Export k_mic[] = {OURS(MICInit), OURS(MICUninit), OURS(MICOpen), OURS(MICClose), OURS(MICGetStatus), OURS(MICGetState), OURS(MICSetState), OURS(MICSetDataConsumed)};
const Joins joins("mic", k_mic);
}  // namespace
}  // namespace cafe
