#include "joy.h"

#include <algorithm>
#include <utility>

void Joy::change(const JoyPlan &p) {
    ports = p.mask();
    post([this, p] {
        link->plan(p);
        std::lock_guard l(mutex);
        for (u32 k = 0; k < 4; k++) if (p.port[k] != JoyPlan::HERE) seen[k] = {};
    });
}
void Joy::field(u64 t) {
    last = std::max(last, t);
    // Looking for the others may take long, and nobody waits for that. With somebody there the program doesn't leave them more than a field
    // behind
    if (waiting) { if (!here) return; worker.wait(field_job); }
    field_job = post([this, t = last] {
        for (u32 k = 0; k < 4; k++) link->keys(k, pressed[k]);
        link->field(t);
        u32 now = 0;
        for (u32 k = 0; k < 4; k++) if (ports >> k & 1 && link->there(k)) now |= 1 << k;
        here = now;
        s16 part[1024][2];
        for (u32 k = 0; k < 4; k++) for (int n; (n = link->sound(k, part[0], 1024)) > 0;) {
            Heard &h = heard[k];
            const u32 at = h.head.load(std::memory_order_relaxed), room = h.ROOM - (at - h.tail.load(std::memory_order_acquire));
            n = std::min<u32>(n, room);
            for (int j = 0; j < n; j++) memcpy(h.ring[(at + j) % h.ROOM], part[j], 4);
            h.head.store(at + n, std::memory_order_release);
            if (!n) break;
        }
        std::lock_guard l(mutex);
        for (u32 k = 0; k < 4; k++) if (const u32 *px = link->picture(k)) seen[k].px.assign(px, px + W * H), seen[k].fresh = true;
        if (std::string s = link->said(); !s.empty()) words = std::move(s);
    });
}
void Joy::run(u64 t) {
    if (!here || waiting) return;
    last = std::max(last, t);
    post([this, t = last] { for (u32 k = 0; k < 4; k++) if (here >> k & 1) link->run(k, t); });
}
void Joy::command(u32 port, u64 t, const u8 *out, u32 n) {
    last = std::max(last, t);
    std::vector<u8> bytes(out, out + n);
    asked = post([this, port, t = last, bytes = std::move(bytes)] {
        const int got = link->command(port, t, bytes.data(), bytes.size(), answered);
        answered_n = std::clamp(got, 0, 5);
    });
}
std::string Joy::said() {
    std::lock_guard l(mutex);
    return std::exchange(words, {});
}
bool Joy::picture(u32 port, std::vector<u32> &to) {
    std::lock_guard l(mutex);
    Seen &s = seen[port];
    return std::exchange(s.fresh, false) && (to = s.px, true);
}
void Joy::hear(s16 (*to)[2], u32 n, float loud) {
    for (Heard &h : heard) {
        u32 at = h.tail.load(std::memory_order_relaxed);
        const u32 have = h.head.load(std::memory_order_acquire) - at;
        // (it comes a field at a time: a little of it waits, so that it isn't cut)
        if (!h.going && have < h.READY) continue;
        if (have > h.MOST) at += have - h.READY;
        const u32 take = std::min(n, h.head.load(std::memory_order_acquire) - at);
        for (u32 k = 0; k < take; k++) for (u32 c = 0; c < 2; c++) to[k][c] = (s16)std::clamp(to[k][c] + (int)(h.ring[(at + k) % h.ROOM][c] * loud), -32768, 32767);
        h.going = take == n, h.tail.store(at + take, std::memory_order_release);
    }
}

#ifndef TORONJA_GBA
const bool k_gba = false;
JoyLink *new_gba_link() { return nullptr; }
#endif
