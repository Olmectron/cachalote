// The sound of the console maker's own games: 64 voices in memory, 384 bytes each, that the program fills and the sound processor plays
// in parts of 80 samples at 32 kHz. What each field is, and what is done with it, was read from what the programs do; three of the
// family's are told apart by how they place what is meant for the speakers behind. The curves (of the pace and of the place) and the
// waves are the game's: they come with the voices' address.
#include <algorithm>
#include <cmath>

#include "dsp.h"

namespace {
enum : u32 {  // a voice's fields, 16 bits unless said
    V_ON = 0, V_DONE = 2, V_PITCH = 4, V_FRESH = 8, V_PAUSED = 12, V_BACK = 14,  // (as many samples before these are kept, for the delays)
    V_BUS = 16,             // six of: which bus, the volume to get to, the volume now, and its delay: to get to and now, 8 bits each
    V_PLACE = 80, V_SEND = 82, V_AUTO_NOW = 84, V_AUTO_TO = 86, V_AUTO = 88,  // or a place and a volume
    V_LAST = 102,           // the last sample, that goes on while it's paused
    V_AT = 104,             // 32: the sample to start from; kept up to date
    V_ROUND = 108,          // of one from a ring: samples until its end, as this part began
    V_MEMORY = 112,         // 32: where in the sound's memory it reads next; kept up to date
    V_LEFT = 116,           // 32: samples until the end; kept up to date
    V_KIND = 256, V_LOOPS = 258, V_LOOP_1 = 260, V_LOOP_2 = 262, V_FILTERS = 264, V_STOP = 266,
    V_LOOP = 272, V_END = 276, V_BASE = 280,  // 32 each
    V_FIR = 288, V_IIR = 328, V_GAIN = 336,
};
enum : u32 { LEFT, RIGHT, FX, AROUND = FX + 4, FX_AROUND = AROUND + 2, CENTRE = FX_AROUND + 2, CHORUS, LESS, BUSES };  // LESS: taken from the right
constexpr u32 VOICE = 384, PART = 80, BACK = 32;
u32 get16(const u8 *p, u32 f) { return be16(p + f); }
s32 gets(const u8 *p, u32 f) { return (s16)be16(p + f); }
void put16_(u8 *p, u32 f, u32 v) { p[f] = v >> 8, p[f + 1] = v; }
s32 fit(s32 v) { return std::clamp(v, -32768, 32767); }
typedef float V __attribute__((vector_size(16)));
typedef u32 I __attribute__((vector_size(16)));
V load(const float *p) { V v; memcpy(&v, p, 16); return v; }
void keep(float *p, V v) { memcpy(p, &v, 16); }
V pairs(V a, V b) { return __builtin_shuffle(a, b, I{0, 2, 4, 6}) + __builtin_shuffle(a, b, I{1, 3, 5, 7}); }
u32 bus_of(u32 at) {
    switch (at) {
        case 0xD00: return LEFT;
        case 0xD60: return RIGHT;
        case 0xDC0: return FX;
        case 0xE20: return FX + 1;
        case 0xE80: return FX + 2;
        case 0xEE0: return FX + 3;
        case 0xF40: return AROUND;
        case 0xCA0: return AROUND + 1;
        case 0xC00: return FX_AROUND;
        case 0xC50: return FX_AROUND + 1;
        case 0x9A0: return CENTRE;
        case 0xA00: case 0xB00: return CHORUS;
        case 0xFA0: return LESS;
    }
    return BUSES;
}
// x[k]: the four of `in` from where `phase` is, by the game's curve; a step further each. 4096ths
void curve(float *x, const float *in, const float (*by)[4], u32 phase, u32 step) {
    if (step >= 0x4000) {  // (so fast that one of them is enough)
        for (u32 k = 0; k < PART; k++, phase += step) x[k] = in[phase >> 12];
        return;
    }
    for (u32 k = 0; k < PART; k += 4) {
        V p[4];
        for (V &q : p) q = load(in + (phase >> 12)) * load(by[phase >> 6 & 63]), phase += step;
        keep(x + k, pairs(pairs(p[0], p[1]), pairs(p[2], p[3])));
    }
}
// y[k] = c[0] x[k - taps] + c[1] x[k - taps + 1] ...: the first is for the oldest
void taps_of(float *y, const float *x, const float *c, u32 taps) {
    for (u32 k = 0; k < PART; k += 4) {
        V sum{};
        for (u32 t = 0; t < taps; t++) sum += load(x + k + t - taps) * c[t];
        keep(y + k, sum);
    }
}
// y[n] = c0 x[n-1] + c1 x[n-2] + c2 y[n-1] + c3 y[n-2]
void turns(float *x, float *was, const float *c) {
    float x1 = was[0], x2 = was[1], y1 = was[2], y2 = was[3];
    for (u32 k = 0; k < PART; k++) {
        const float y = std::clamp(x1 * c[0] + x2 * c[1] + y1 * c[2] + y2 * c[3], -32768.0f, 32767.0f);
        x2 = x1, x1 = x[k], y2 = y1, x[k] = y1 = y;
    }
    was[0] = x1, was[1] = x2, was[2] = y1, was[3] = y2;
}
void add(float *to, const float *x, float by, u32 many = PART) { for (u32 k = 0; k < many; k += 4) keep(to + k, load(to + k) + load(x + k) * by); }
// from one volume to another in 64 samples, a step each two
void add(float *to, const float *x, float from, float until) {
    if (from == until) return from ? add(to, x, from) : void();
    const float d = (until - from) / 32;
    V by{from, from, from + d, from + d};
    for (u32 k = 0; k < 64; k += 4) keep(to + k, load(to + k) + load(x + k) * by), by += 2 * d;
    add(to + 64, x + 64, until, PART - 64);
}
bool any(const float *x) {
    V sum{};
    for (u32 k = 0; k < PART; k += 4) { const V v = load(x + k); sum += v * v; }
    return sum[0] + sum[1] + sum[2] + sum[3] > 0;
}
}  // namespace

// The curves and waves, and the numbers of its compression
void System::Dsp::own_tables(System &s, u32 a, u32 b) {
    const u32 words = runs == EARLY ? 0x200 : 0x280;
    if (!s.is_ram(a, 2 * words) || !s.is_ram(b, 64)) return;
    const u8 *t = s.ram(a);
    for (u32 k = 0; k < 256; k++) by_pace[k / 4][k & 3] = gets(t, 2 * k) / 32768.0f, waves[k] = gets(t, 0x200 + 2 * k);
    for (u32 k = 0; k < 128 && words > 0x200; k++) by_place[k] = gets(t, 0x400 + 2 * k) / 65536.0f;
    for (u32 k = 0; k < 32; k++) predict[k / 2][k & 1] = gets(s.ram(b), 2 * k);
}

// `many` samples more of a voice, from its memory; false at the end, and what's left is nothing
static bool next_samples(System &s, System::Dsp &d, u8 *v, System::Dsp::Voice &o, float *to, u32 many) {
    const u32 kind = get16(v, V_KIND), end = be32(v + V_END);
    if (kind >> 1 == 16) {  // from the main memory: a ring that the program fills
        u32 left = be32(v + V_LEFT), at = be16(v + V_AT), from = be32(v + V_BASE);
        const u32 ring = end >> 16;
        bool on = left > many;
        if (on) put16_(v, V_ROUND, ring - at);  // (a stream's program finds with this which part of the ring is being heard, and fills the ones behind it)
        for (u32 k = 0; k < many;) {
            const u32 n = std::min({many - k, left, at < ring ? ring - at : 0});
            if (!n || !s.is_ram(from + 2 * at, 2 * n)) { std::fill(to + k, to + many, o.last[3]), on = false; break; }
            const u8 *m = s.ram(from + 2 * at);
            for (u32 j = 0; j < n; j++) to[k + j] = gets(m, 2 * j);
            o.last[3] = to[k + n - 1], k += n, at += n, left -= n;
            if (at >= ring) at = 0, from = be32(v + V_LOOP);
        }
        put16_(v, V_AT, at), put32(v + V_LEFT, on ? left : 0);
        return on;
    }
    const u32 base = be32(v + V_BASE), room = s.wii ? 0x04000000 : 0x01000000;
    const u8 *m = s.wii ? s.mem + 0x10000000 : s.aram;
    auto byte = [&](u32 a) -> u32 { return m[(base + a) & (room - 1)]; };
    for (u32 k = 0; k < many;) {
        if (o.at >= end) {
            if (get16(v, V_LOOPS)) o.at = be32(v + V_LOOP), o.block = ~0u, o.h1 = gets(v, V_LOOP_1), o.h2 = gets(v, V_LOOP_2);
            if (o.at >= end) { std::fill(to + k, to + many, 0.0f); return false; }
        }
        u32 n = std::min(many - k, end - o.at);
        if (kind == 9 || kind == 5) {
            if (o.block != o.at / 16) {
                o.block = o.at / 16;
                const u32 a = o.block * kind, head = byte(a), scale = 11 + (head >> 4);
                const s32 c0 = d.predict[head & 15][0], c1 = d.predict[head & 15][1];
                s32 h1 = o.h1, h2 = o.h2;
                const auto next = [&](u32 k, s32 n) {
                    const s32 x = fit((n * (1 << scale) + h1 * c0 + h2 * c1) >> 11);
                    h2 = h1, h1 = x, o.samples[k] = x;
                };
                if (kind == 9) for (u32 k = 0; k < 16; k += 2) { const s32 b = (s32)(byte(a + 1 + k / 2) << 24); next(k, b >> 28), next(k + 1, (s32)((u32)b << 4) >> 28); }
                else for (u32 k = 0; k < 16; k++) next(k, (s32)(byte(a + 1 + k / 4) << (24 + 2 * (k & 3))) >> 30 << 2);
                o.h1 = h1, o.h2 = h2;
            }
            n = std::min(n, 16 - (o.at & 15));
            for (u32 j = 0; j < n; j++) to[k + j] = o.samples[(o.at & 15) + j];
        } else if (kind == 16) for (u32 j = 0; j < n; j++) to[k + j] = (s16)(byte(2 * (o.at + j)) << 8 | byte(2 * (o.at + j) + 1));
        else for (u32 j = 0; j < n; j++) to[k + j] = (s32)(byte(o.at + j) << 24) >> 16;
        k += n, o.at += n;
    }
    return true;
}

// The waves the sound processor makes itself: a round each 131072 / pace samples. Two of them go as fast as another voice says
static void wave(const System::Dsp &d, u32 kind, u32 pitch, u32 &phase, float *x, float *by) {
    for (u32 k = 0; k < PART; k++) {
        const u32 at = phase & 0xFFFF, table = kind == 11 ? 0x80 : kind == 12 ? 0xC0 : kind == 4 ? 0x40 : 0;
        switch (kind) {
            case 0: case 2: x[k] = at & 0x8000 ? 0x4000 : -0x4000; break;
            case 1: x[k] = (s16)at; break;
            case 3: x[k] = at >= 0xC000 ? 0x4000 : -0x4000; break;
            case 4: case 7: case 10: case 11: case 12: x[k] = d.waves[table + (at >> 10)]; break;
            case 6: x[k] = (s16)pitch; break;
            default: x[k] = 0;
        }
        phase += kind == 2 ? (pitch + (s32)by[k]) / 2 : kind == 10 ? pitch / 2 + (s32)(pitch * by[k] / 32768) : pitch / 2;
    }
    phase &= 0xFFFF;
    if (kind == 2) std::fill(by, by + PART, 0.0f);
}

void System::Dsp::own_part(System &s) {
    alignas(16) float mix[BUSES][PART]{};
    constexpr float WIDE = -18400 / 32768.0f;  // what's behind goes to the other side turned over, and less
    if (generation == 0) add(mix[LEFT], around[0], 1.0f), add(mix[RIGHT], around[0], -1.0f);
    else if (generation == 1) {  // (the right one half a part after)
        add(mix[LEFT], around[0], 1.0f), add(mix[RIGHT], around[0], WIDE);
        add(mix[LEFT], around[1] + 40, WIDE, 40u), add(mix[RIGHT], around[1] + 40, 1.0f, 40u);
    } else for (u32 side = 0; side < 2; side++) {
        static const float c[4] = {-32192 / 32768.0f, 32767 / 32768.0f, 32191 / 32768.0f, -31681 / 32768.0f};
        if (!any(around[side]) && !around_was[side][0] && std::abs(around_was[side][2]) < 1) continue;
        for (float &x : around[side]) x *= 26500 / 32768.0f;
        turns(around[side], around_was[side], c);
        add(mix[LEFT], around[side], side ? -WIDE : 1.0f), add(mix[RIGHT], around[side], side ? -1.0f : WIDE);
    }
    // four echoes: rings of parts in memory. What was there is heard, the voices add to it, and it goes back
    u8 *rings[4]{};
    for (u32 n = 0; s.is_ram(effects_at, 128) && n < 4; n++) {
        const u8 *e = s.ram(effects_at) + 32 * n;
        const u32 on = get16(e, 0), parts = get16(e, 2), ring = be32(e + 4);
        if (!on || !parts || !s.is_ram(ring, 160 * parts)) continue;
        u32 &at = effect_part[n];
        if (at >= parts) at = 0;
        rings[n] = s.ram(ring) + 160 * at++;
        float x[8 + PART], c[8];
        std::copy(effect_last[n], effect_last[n] + 8, x);
        for (u32 k = 0; k < PART; k++) x[8 + k] = gets(rings[n], 2 * k);
        std::copy(x + PART, x + PART + 8, effect_last[n]);
        for (u32 k = 0; k < 8; k++) c[k] = gets(e, 16 + 2 * k) / 32768.0f;
        float *y = mix[FX + n];
        const auto turn = [&] {
            float z[8 + PART];
            std::copy(x, x + 8 + PART, z), taps_of(x, z + 8, c, 8);
        };
        if (on & 1) turn();
        for (u32 d = 0; d < 2; d++) if (const u32 bus = bus_of(get16(e, 8 + 4 * d)); bus < BUSES) add(mix[bus], x, gets(e, 10 + 4 * d) / 32768.0f);
        if (on & 2) turn();
        add(y, x, 1.0f);
    }
    if (generation) {
        add(mix[FX + 2], fx_around[0], 1.0f), add(mix[FX + 3], fx_around[0], WIDE);
        add(mix[FX + 2], fx_around[1] + 40, WIDE, 40u), add(mix[FX + 3], fx_around[1] + 40, 1.0f, 40u);
    }
    // two of the waves are new each time: noise, and a slope nearly the same all over again
    for (u32 k = 0; k < 64; k++) noise = noise * 1664525 + 1013904223, waves[0x80 + k] = noise >> 16, waves[0xC0 + k] = waves[0xC0 + (k + 63) % 64] + 0x2000 + (waves[0x80] & 0x1FF);
    for (u32 n = 0; s.is_ram(voices_at, 64 * VOICE) && n < 64; n++) {
        if (runs == OWN && !(masks[n / 16] << (n & 15) & 0x8000)) continue;
        u8 *v = s.ram(voices_at) + VOICE * n;
        Voice &o = voices[n];
        if (!get16(v, V_ON) || get16(v, V_DONE)) continue;
        const u32 kind = get16(v, V_KIND);
        alignas(16) float room[BACK + PART], *x = room + BACK;
        if (get16(v, V_PAUSED)) std::fill(x, x + PART, (float)gets(v, V_LAST));
        else {
            if (get16(v, V_FRESH)) {
                put16_(v, V_FRESH, 0), o = {};
                if (kind >> 1 != 16 && generation == 2) o.at = be32(v + V_AT);  // (the others start at the beginning)
            }
            bool on = true;
            if (kind == 32) on = next_samples(s, *this, v, o, x, PART);
            else if (kind == 33 || kind == 8 || kind == 16 || kind == 5 || kind == 9) {
                // at the output's pace, by a curve through four of them: as many as it needs are read, after the last four
                constexpr u32 MOST = 17 * PART;  // (its pace is under 16)
                float in[4 + MOST];
                const u32 step = get16(v, V_PITCH), until = o.phase + step * PART, need = until >> 12;
                std::copy(o.last, o.last + 4, in);
                on = next_samples(s, *this, v, o, in + 4, need);
                curve(x, in, by_pace, o.phase, step);
                std::copy(in + need, in + need + 4, o.last), o.phase = until & 0xFFF;
            } else wave(*this, kind, get16(v, V_PITCH), o.phase, x, mix[AROUND + 1]);
            if (!on) put16_(v, V_DONE, 1);
            if (kind < 32) put32(v + V_AT, o.at), put32(v + V_LEFT, on ? be32(v + V_END) - std::min(o.at, be32(v + V_END)) : 0);
            // (music from the disc in a ring of the sound's memory: its program knows by this which block is heard, and has the next ones brought)
            if (kind == 16 || kind == 8) put32(v + V_MEMORY, be32(v + V_BASE) + o.at * (kind / 8));
            else if (kind == 9 || kind == 5) put32(v + V_MEMORY, be32(v + V_BASE) + (o.at + 15) / 16 * kind);
            put16_(v, V_LAST, (u16)fit(std::lrint(x[PART - 1])));
        }
        if (const s32 gain = gets(v, V_GAIN)) {  // (what changes, louder; so that it begins and ends with no click)
            float was = o.gain_x, y = o.gain_y;
            for (u32 k = 0; k < PART; k++) y = std::clamp(y + (x[k] - was) * gain / 128, -32768.0f, 32767.0f), was = x[k], x[k] = y;
            o.gain_x = was, o.gain_y = y;
        }
        const u32 filters = get16(v, V_FILTERS), taps = filters & 31;
        if (taps) {
            float h[32 + PART], c[32];
            std::copy(o.fir, o.fir + 32, h), std::copy(x, x + PART, h + 32);
            for (u32 k = 0; k < taps; k++) c[k] = k < 20 ? gets(v, V_FIR + 2 * k) / 32768.0f : 0;
            taps_of(x, h + 32, c, taps);
            std::copy(h + PART, h + PART + 32, o.fir);
        }
        if (filters & 32 && (be32(v + V_IIR) != 0x7FFF0000 || be32(v + V_IIR + 4))) {
            const float c[4] = {gets(v, V_IIR) / 32768.0f, gets(v, V_IIR + 2) / 32768.0f, gets(v, V_IIR + 4) / 32768.0f, gets(v, V_IIR + 6) / 32768.0f};
            turns(x, o.iir, c);
        }
        const u32 back = std::min(get16(v, V_BACK), BACK);
        if (back) std::copy(o.back, o.back + BACK, room), std::copy(room + PART, room + PART + BACK, o.back);
        // where to
        if (const bool stops = get16(v, V_STOP); runs == OWN && get16(v, V_AUTO)) {
            const u32 now = get16(v, V_AUTO_NOW), to = stops ? now / 2 : get16(v, V_AUTO_TO);
            if (stops && !to) put16_(v, V_DONE, 1);
            const u32 side = std::min(get16(v, V_PLACE) >> 8, 127u), behind = get16(v, V_PLACE) & 127;
            const float l = by_place[127 - side], r = by_place[side], f = by_place[127 - behind], b = by_place[behind];
            const float send = gets(v, V_SEND) / 65536.0f, first = 2 * send * now / 65536.0f, change = (s32)(to - now) / 65536.0f;
            const float place[4] = {l * f, r * f, l * b, r * b};
            static const u32 dry[4] = {LEFT, RIGHT, AROUND, AROUND + 1}, wet[4] = {FX + 2, FX + 3, FX_AROUND, FX_AROUND + 1};
            for (u32 k = 0; k < 4; k++) {
                const float w = place[k] * now / 65536.0f, e = w * first;
                add(mix[dry[k]], x, w, w + place[k] * change), add(mix[wet[k]], x, e, e + place[k] * change * send);
            }
            put16_(v, V_AUTO_NOW, to);
        } else {
            u32 loud = 0;
            for (u32 b = 0; b < 6; b++) {
                const u32 f = V_BUS + 8 * b, bus = bus_of(get16(v, f)), delays = get16(v, f + 6);
                const s32 now = gets(v, f + 4), to = stops ? (now & 0xFFFF) >> 1 : gets(v, f + 2);
                loud |= to;
                u32 late = delays & 255;
                if (late != delays >> 8) late += late < delays >> 8 ? 1 : -1, put16_(v, f + 6, (delays & 0xFF00) | late);
                if (bus < BUSES) add(mix[bus], x - std::min(late, back), now / 65536.0f, to / 65536.0f);
                else if (static const bool t = getenv("DSP"); t && get16(v, f)) LOG("[dsp] a voice for bus %x\n", get16(v, f));
                put16_(v, f + 4, to);
            }
            if (stops && !loud) put16_(v, V_DONE, 1);
        }
    }
    if (any(mix[CHORUS]) || chorus_left) {  // heard from a ring at a pace that goes a bit faster and a bit slower in turns
        chorus_left = any(mix[CHORUS]) ? 4 : chorus_left - 1;
        chorus_half ^= PART;
        std::copy(mix[CHORUS], mix[CHORUS] + PART, chorus + chorus_half);
        const u32 at = chorus_at >> 16, ahead = (PART - at % PART) % PART;
        if (chorus_slow && ahead >= 48) chorus_slow = false;
        else if (!chorus_slow && ahead <= 16) chorus_slow = true;
        for (float &x : mix[CHORUS]) x = chorus[chorus_at >> 16], chorus_at = (chorus_at + (chorus_slow ? 0xFE00 : 0x10200)) % (2 * PART << 16);
        add(mix[LEFT], mix[CHORUS], 0.5f), add(mix[RIGHT], mix[CHORUS], 0.5f);
    }
    add(mix[LEFT], mix[CENTRE], 0.70709f), add(mix[RIGHT], mix[CENTRE], 0.70709f), add(mix[RIGHT], mix[LESS], -1.0f);
    if (generation == 1) add(mix[LEFT] + 40, mix[AROUND + 1], WIDE, 40u), add(mix[RIGHT] + 40, mix[AROUND + 1], 1.0f, 40u);
    if (generation) add(mix[FX + 2] + 40, mix[FX_AROUND + 1], WIDE, 40u), add(mix[FX + 3] + 40, mix[FX_AROUND + 1], 1.0f, 40u);
    std::copy(mix[AROUND], mix[AROUND] + 2 * PART, around[0]), std::copy(mix[FX_AROUND], mix[FX_AROUND] + 2 * PART, fx_around[0]);
    for (u32 n = 0; n < 4; n++) if (rings[n]) for (u32 k = 0; k < PART; k++) put16_(rings[n], 2 * k, (u16)fit(std::lrint(mix[FX + n][k])));
    const float volume = out_volume / 4096.0f;
    for (u32 side = 0; side < 2; side++) {
        u32 &to = side ? out_right : out_left;
        if (s.is_ram(to, 2 * PART)) for (u32 k = 0; k < PART; k++) put16_(s.ram(to), 2 * k, (u16)fit(std::lrint(mix[side][k] * volume)));
        to += 2 * PART;
    }
    parts_left--;
    if (runs == EARLY) return s.schedule(E_DSP, s.hz() / 100000);
    send(s, 0xDCD10004, true), send(s, 0xF355FF00 | parts_left, false);
    if (!parts_left) send(s, 0xDCD10005, true);
}
