// The sound of the console maker's own games: 64 voices in memory, 384 bytes each, that the program fills and the sound processor plays
// in parts of 80 samples at 32 kHz. What each field is was read from how a program fills them; the curves of its panning are a guess
// (constant power), and the second filter's eight numbers are taken as a second order section and a one pole low pass.
#include <algorithm>
#include <cmath>

#include "dsp.h"

namespace {
enum : u32 {  // a voice's fields, 16 bits unless said
    V_ON = 0, V_DONE = 2, V_PITCH = 4, V_FRESH = 8, V_PAUSED = 12,
    V_BUS = 16,             // six of: which bus, the volume to get to, the volume now, -
    V_PAN = 80, V_FX = 82, V_AUTO_NOW = 84, V_AUTO_TO = 86, V_AUTO = 88,  // or a place and a volume
    V_AT = 104,             // 32: the sample to start from; kept up to date
    V_LEFT = 116,           // 32: samples until the end; kept up to date
    V_KIND = 256, V_LOOPS = 258, V_LOOP_1 = 260, V_LOOP_2 = 262, V_FILTERS = 264, V_STOP = 266,
    V_LOOP = 272, V_END = 276, V_BASE = 280,  // 32 each
    V_FIR = 288, V_IIR = 328,
};
constexpr u32 VOICE = 384, PART = 80;
const s16 k_predict[16][2] = {{0, 0}, {2048, 0}, {0, 2048}, {1024, 1024}, {4096, -2048}, {3584, -1536}, {3072, -1024}, {4608, -2560},
                              {4200, -2248}, {4800, -2300}, {5120, -3072}, {2048, -2048}, {1024, -1024}, {-1024, 1024}, {-1024, 0}, {-2048, 0}};
u32 get16(const u8 *p, u32 f) { return be16(p + f); }
s32 gets(const u8 *p, u32 f) { return (s16)be16(p + f); }
void put16_(u8 *p, u32 f, u32 v) { p[f] = v >> 8, p[f + 1] = v; }
s32 fit(s32 v) { return std::clamp(v, -32768, 32767); }
typedef float V __attribute__((vector_size(16)));
// x[k]: the curve through the four of `in` from from[k] on, at part[k] 4096ths between the second and the third. Four at a time
void curve(float *x, const float *in, const u32 *from, const u32 *part) {
    typedef u32 I __attribute__((vector_size(16)));
    for (u32 k = 0; k < PART; k += 4) {
        V p[4];
        for (u32 j = 0; j < 4; j++) memcpy(&p[j], in + from[k + j], 16);
        const V e = __builtin_shuffle(p[0], p[1], I{0, 4, 1, 5}), f = __builtin_shuffle(p[2], p[3], I{0, 4, 1, 5});
        const V g = __builtin_shuffle(p[0], p[1], I{2, 6, 3, 7}), h = __builtin_shuffle(p[2], p[3], I{2, 6, 3, 7});
        const V a = __builtin_shuffle(e, f, I{0, 1, 4, 5}), b = __builtin_shuffle(e, f, I{2, 3, 6, 7});
        const V c = __builtin_shuffle(g, h, I{0, 1, 4, 5}), d = __builtin_shuffle(g, h, I{2, 3, 6, 7});
        const V t = V{(float)part[k], (float)part[k + 1], (float)part[k + 2], (float)part[k + 3]} * (1 / 4096.0f);
        const V y = b + 0.5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
        memcpy(x + k, &y, 16);
    }
}
// y[k] = c[0] h[k] + c[1] h[k - 1] ..., four at a time, added in that order
void taps_of(float *y, const float *h, const float *c, u32 taps) {
    for (u32 k = 0; k < PART; k += 4) {
        V sum{};
        for (u32 t = 0; t < taps; t++) { V x; memcpy(&x, h + k - t, 16), sum += x * c[t]; }
        memcpy(y + k, &sum, 16);
    }
}
}  // namespace

// One sample more of a voice, from its memory; false at the end
static bool next_sample(System &s, u8 *v, System::Dsp::Voice &o, s32 &out) {
    if (get16(v, V_KIND) >> 1 == 16) {  // from the main memory: two buffers in turn, the next one's place where others have their loop's
        const u32 left = be32(v + V_LEFT), at = get16(v, V_AT);
        const u32 from = (be32(v + V_BASE) + 2 * at) & PHYS;
        if (!left || !(from + 2 <= 0x01800000 || (s.wii && from >= 0x10000000 && from + 2 <= 0x14000000))) return false;
        out = (s16)be16(s.mem + from), put32(v + V_LEFT, left - 1);
        const bool next = at + 1 >= get16(v, V_END + 2);
        put16_(v, V_AT, next ? 0 : at + 1);
        if (next) put32(v + V_BASE, be32(v + V_LOOP));
        return true;
    }
    if (o.at >= be32(v + V_END)) {
        if (!get16(v, V_LOOPS)) return false;
        o.at = be32(v + V_LOOP), o.block = ~0u;
        o.h1 = gets(v, V_LOOP_1), o.h2 = gets(v, V_LOOP_2);
        if (o.at >= be32(v + V_END)) return false;
    }
    const u32 kind = get16(v, V_KIND), base = be32(v + V_BASE), room = s.wii ? 0x04000000 : 0x01000000;
    const u8 *m = s.wii ? s.mem + 0x10000000 : s.aram;
    auto byte = [&](u32 a) -> u32 { return m[(base + a) & (room - 1)]; };
    if (kind == 9 || kind == 5) {
        if (o.block != o.at / 16) {
            o.block = o.at / 16;
            const u32 a = o.block * kind, head = byte(a), scale = 11 + (head >> 4);
            const s32 c0 = k_predict[head & 15][0], c1 = k_predict[head & 15][1];
            s32 h1 = o.h1, h2 = o.h2;
            const auto next = [&](u32 k, s32 n) {
                const s32 x = fit((n * (1 << scale) + h1 * c0 + h2 * c1) >> 11);
                h2 = h1, h1 = x, o.samples[k] = x;
            };
            if (kind == 9) for (u32 k = 0; k < 16; k += 2) { const s32 b = (s32)(byte(a + 1 + k / 2) << 24); next(k, b >> 28), next(k + 1, (s32)((u32)b << 4) >> 28); }
            else for (u32 k = 0; k < 16; k++) next(k, (s32)(byte(a + 1 + k / 4) << (24 + 2 * (k & 3))) >> 30 << 2);
            o.h1 = h1, o.h2 = h2;
        }
        out = o.samples[o.at & 15];
    } else if (kind == 16) out = (s16)(byte(2 * o.at) << 8 | byte(2 * o.at + 1));
    else if (kind == 8) out = (s8)byte(o.at) << 8;
    else {  // the waves it makes itself, 64 samples around
        const u32 p = o.at & 63;
        out = kind == 0 ? p < 32 ? 0x4000 : -0x4000 : kind == 1 ? (s32)(p * 512) - 0x4000 : (s32)(std::sin(p * (6.2831853 / 64)) * 0x4000);
    }
    o.at++;
    return true;
}

void System::Dsp::own_part(System &s) {
    float mix[2][PART]{}, fx[4][PART]{};
    for (u32 n = 0; s.is_ram(voices_at, 64 * VOICE) && n < 64; n++) {
        u8 *v = s.ram(voices_at) + VOICE * n;
        Voice &o = voices[n];
        if (!get16(v, V_ON) || get16(v, V_DONE)) continue;
        if (get16(v, V_STOP)) { put16_(v, V_DONE, 1); continue; }
        if (get16(v, V_FRESH)) put16_(v, V_FRESH, 0), o = {}, o.at = be32(v + V_AT);
        if (get16(v, V_PAUSED)) continue;
        // its samples at the output's pace, a curve through four of them: first which four each needs, then as many as that are read
        constexpr u32 MOST = 17 * PART;  // (its pace is under 16)
        float x[PART], in[4 + MOST];
        u32 first[PART], part[PART], phase = o.phase;
        const u32 step = get16(v, V_KIND) == 32 ? 4096 : get16(v, V_PITCH), need = (phase + step * PART) >> 12;
        for (u32 k = 0; k < PART; k++) phase += step, first[k] = phase >> 12, part[k] = phase & 0xFFF;
        o.phase = phase & 0xFFF;
        std::copy(o.last, o.last + 4, in);
        bool on = true;
        const u32 kind = get16(v, V_KIND), end = be32(v + V_END);
        const bool streamed = kind >> 1 == 16;
        for (u32 k = 0; k < need;) {
            if (!on) { std::fill(in + 4 + k, in + 4 + need, 0.0f); break; }
            if ((kind == 9 || kind == 5) && o.at < end && o.block == o.at / 16) {  // (a block's sixteen are made at once)
                const u32 n = std::min({16 - (o.at & 15), need - k, end - o.at});
                for (u32 j = 0; j < n; j++) in[4 + k + j] = o.samples[(o.at & 15) + j];
                k += n, o.at += n;
                continue;
            }
            s32 y = 0;
            on = next_sample(s, v, o, y);
            in[4 + k++] = on ? y : 0;
        }
        curve(x, in, first, part);
        std::copy(in + need, in + need + 4, o.last);
        if (!on) put16_(v, V_DONE, 1);
        if (!streamed) put32(v + V_AT, o.at), put32(v + V_LEFT, on ? be32(v + V_END) - std::min(o.at, be32(v + V_END)) : 0);
        const u32 filters = get16(v, V_FILTERS), taps = std::min(filters & 31, 20u);
        if (taps) {
            float h[20 + PART], c[20];  // (the last twenty before, then these)
            for (u32 k = 0; k < 20; k++) h[19 - k] = o.fir[k], c[k] = gets(v, V_FIR + 2 * k);
            std::copy(x, x + PART, h + 20);
            taps_of(x, h + 20, c, taps);
            for (float &to : x) to /= 32768;
            for (u32 k = 0; k < 20; k++) o.fir[k] = h[19 + PART - k];
        }
        if (filters & 32) {
            const float c0 = gets(v, V_IIR), c1 = gets(v, V_IIR + 2), c2 = gets(v, V_IIR + 4), c3 = gets(v, V_IIR + 6);
            for (float &to : x) {
                const float y = (to * c0 + o.iir[0] * c1 + o.iir[1] * c2 + o.iir[2] * c3) / 32768;
                o.iir[0] = to, o.iir[2] = o.iir[1], o.iir[1] = std::clamp(y, -32768.0f, 32767.0f), to = o.iir[1];
            }
        }
        if (const s32 low = gets(v, V_IIR + 8)) for (float &to : x) to = o.low = to + (o.low - to) * low / 32768;
        // where to
        auto add = [&](float *to, float from, float until) {
            if (from == 0 && until == 0) return;
            if (from == until) { for (u32 k = 0; k < PART; k++) to[k] += x[k] * from; return; }  // (most of the time)
            for (u32 k = 0; k < PART; k++) to[k] += x[k] * (from + (until - from) * k / PART);
        };
        if (get16(v, V_AUTO)) {
            const float from = gets(v, V_AUTO_NOW) / 32768.0f, until = gets(v, V_AUTO_TO) / 32768.0f, turn = 1.5707963f / 127;
            const float pan = std::min(get16(v, V_PAN) >> 8, 127u) * turn, back = std::min(get16(v, V_PAN) & 255, 127u) * turn, send = (get16(v, V_FX) >> 8) / 127.0f;
            const float near = std::cos(back) + 0.7071f * std::sin(back), l = std::cos(pan) * near, r = std::sin(pan) * near;
            add(mix[0], from * l, until * l), add(mix[1], from * r, until * r);
            add(fx[0], from * l * send, until * l * send), add(fx[1], from * r * send, until * r * send);
            put16_(v, V_AUTO_NOW, get16(v, V_AUTO_TO));
        } else for (u32 b = 0; b < 6; b++) {
            const u32 f = V_BUS + 8 * b, bus = get16(v, f);
            if (!bus) continue;
            const float from = gets(v, f + 4) / 32768.0f, until = gets(v, f + 2) / 32768.0f;
            if (bus == 0xD00) add(mix[0], from, until);
            else if (bus == 0xD60) add(mix[1], from, until);
            else if (bus == 0xE80 || bus == 0xEE0) add(fx[bus == 0xEE0], from, until);
            else if (bus == 0xCA0 || bus == 0xF40) add(fx[bus == 0xCA0 ? 2 : 3], from, until);
            else if (static const bool t = getenv("DSP"); t) LOG("[dsp] a voice for bus %x\n", bus);
            put16_(v, f + 4, get16(v, f + 2));
        }
    }
    // four echoes: rings of parts in memory, each heard through eight taps
    for (u32 n = 0; s.is_ram(effects_at, 128) && n < 4; n++) {
        const u8 *e = s.ram(effects_at) + 32 * n;
        const u32 parts = get16(e, 2), ring = be32(e + 4);
        if (!get16(e, 0) || !parts || !s.is_ram(ring, 160 * parts)) continue;
        u32 &at = effect_part[n];
        if (at >= parts) at = 0;
        u8 *m = s.ram(ring) + 160 * at++;
        float y[PART], h[8 + PART], c[8];
        for (u32 k = 0; k < 8; k++) h[7 - k] = effect_last[n][k], c[k] = gets(e, 16 + 2 * k) / 32768.0f;
        for (u32 k = 0; k < PART; k++) h[8 + k] = gets(m, 2 * k);
        taps_of(y, h + 8, c, 8);
        for (u32 k = 0; k < 8; k++) effect_last[n][k] = h[7 + PART - k];
        for (u32 d = 0; d < 2; d++) {
            const u32 bus = get16(e, 8 + 4 * d);
            const float gain = gets(e, 10 + 4 * d) / 32768.0f;
            float *to = bus == 0xD00 ? mix[0] : bus == 0xD60 ? mix[1] : nullptr;
            for (u32 k = 0; to && k < PART; k++) to[k] += y[k] * gain;
        }
        for (u32 k = 0; k < PART; k++) put16_(m, 2 * k, (u16)fit(std::lrint(fx[n][k])));
    }
    const float volume = out_volume / 32768.0f;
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
