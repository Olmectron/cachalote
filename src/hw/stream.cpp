#include "stream.h"

#include <algorithm>
#include <cstring>

#include "../disc/disc.h"
#include "worker.h"

void DiscSound::play(Disc *d, u64 from, u32 n) {
    if (!from && !n) { last = true; return; }
    if (last) return;  // (it was told to end)
    after = from, after_length = n & ~31u;
    if (d && !on) ask(d, after / PART * PART);
    if (!on && after_length) on = true, start = after, length = after_length, done = 0, place = BLOCK, memset(kept, 0, sizeof kept), memset(now, 0, sizeof now);
}
void DiscSound::stop() { on = last = false; }
u32 DiscSound::status(u32 what) const {
    switch (what) {
        case 0: return on;
        case 1: return (start + done) >> 2;
        case 2: return start >> 2;
        default: return length;
    }
}

// What comes next is asked for half a second before it's needed
void DiscSound::ask(Disc *d, u64 from) {
    Part &p = parts[from / PART & 1];
    if (p.from == from) return;
    worker.wait(p.job), p.from = from;
    p.job = worker.post([&p, d, from] { if (!d->read(from, p.d.data(), PART)) memset(p.d.data(), 0, PART); });
}
const u8 *DiscSound::block(Disc *d, u64 at) {
    const u64 from = at / PART * PART;
    ask(d, from), ask(d, from + PART);
    Part &p = parts[from / PART & 1];
    if (waits) worker.wait(p.job);
    else if (!worker.ended(p.job)) return nullptr;
    return p.d.data() + (at - from);
}
bool DiscSound::next(Disc *d) {
    if (done >= length) {  // the next one, which is this one again if nobody said another
        if (last) return stop(), false;
        start = after, length = after_length, done = 0;
        if (!length) return stop(), false;
    }
    static constexpr s32 k_filters[4][2] = {{0, 0}, {60, 0}, {115, -52}, {98, -55}};
    const u8 *b = block(d, start + done);
    if (!b) return false;
    memcpy(now[0], now[BLOCK], sizeof now[0]);
    for (u32 side = 0; side < 2; side++) {
        const s32 *f = k_filters[b[side] >> 4 & 3];
        const u32 shift = b[side] & 15;
        s32 *old = kept[side];
        for (u32 k = 0; k < BLOCK; k++) {
            const s32 four = (s16)((b[4 + k] >> (side ? 4 : 0) & 15) << 12);
            const s32 guess = std::clamp((old[0] * f[0] + old[1] * f[1] + 32) >> 6, -0x200000, 0x1FFFFF), x = ((four >> shift) << 6) + guess;
            old[1] = old[0], old[0] = x;
            now[k + 1][side] = std::clamp((x + 32) >> 6, -32768, 32767);
        }
    }
    done += 32;
    return true;
}
void DiscSound::add(Disc *d, s16 *out, u32 n, u32 rate, u32 its_rate, u32 volume) {
    if (!d) return;
    const s32 loud[2] = {(s32)(volume & 255), (s32)(volume >> 8 & 255)};
    const double step = (double)its_rate / rate;
    for (u32 k = 0; k < n && on; k++) {
        for (; place >= BLOCK; place -= BLOCK) if (!next(d)) return;
        const u32 i = (u32)place;
        const s32 part = (place - i) * 256;
        for (u32 side = 0; side < 2; side++) {
            const s32 x = now[i][side] + ((now[i + 1][side] - now[i][side]) * part >> 8);
            out[2 * k + side] = std::clamp(out[2 * k + side] + x * loud[side] / 255, -32768, 32767);
        }
        place += step;
    }
}
