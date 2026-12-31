// The sound of most games: AX, the console's own library. The program leaves a list of 16 bit commands and a chain of voices, each a
// block of parameters in memory; once a frame (5 ms on the GameCube, 3 ms on the Wii, at 32 kHz) the sound processor mixes them and
// leaves the result in memory. The Wii's voices have more parts: a third effects bus, another filter, the remotes' speakers.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

#include "dsp.h"

namespace {
constexpr u32 MOST = 160;  // samples a frame
s32 fit(s32 v) { return std::clamp(v, -32768, 32767); }
u32 get16(const u8 *p, u32 word) { return be16(p + 2 * word); }
s32 gets(const u8 *p, u32 word) { return (s16)be16(p + 2 * word); }
u32 get32(const u8 *p, u32 word) { return be32(p + 2 * word); }
void set16(u8 *p, u32 word, u32 v) { p[2 * word] = v >> 8, p[2 * word + 1] = v; }

// Where a voice's parts are, in 16 bit words
// (`later`: how much further on what is after the volume is, and `far` the remotes' part. The Wii's early program has changes for each
// millisecond, as the GameCube's, and a second one pole filter where the later one has a biquad)
// `ears`: how much later each side hears it. `last`: what it left in each bus, for the program to take the sound down to nothing by itself
// when it stops it
struct Places { u32 state, mix, mixes, ears, updates, last, volume, parts, size; s32 later, far; };
constexpr Places k_gc{7, 9, 9, 27, 34, 41, 50, 5, 244, 0, 0}, k_wii{8, 10, 12, 34, 0, 41, 53, 1, 320, 0, 0}, k_early{8, 10, 12, 34, 41, 46, 58, 3, 288, 5, -1};
enum : u32 { P_LOOPS = 55, P_FORMAT = 56, P_LOOP = 57, P_END = 59, P_NOW = 61, P_COEFFICIENTS = 63, P_GAIN = 79, P_SCALE = 80, P_Y1 = 81, P_Y2 = 82, P_RATIO = 83,
             P_PART = 85, P_LAST = 86, P_LOOP_SCALE = 90, P_LOOP_Y1 = 91, P_LOOP_Y2 = 92, P_LOW = 93, P_BIQUAD = 97, P_REMOTE = 107, P_REMOTE_MIX = 109, P_REMOTE_LAST = 125 };
constexpr u32 REMOTE = 18;  // samples a frame for the remotes' speakers, at 6 kHz
// The buses, in the order of the GameCube's mix: left, right, then each effects bus' two, then the surrounds. Three by three here
enum : u32 { L, R, S, AL, AR, AS, BL, BR, BS, CL, CR, CS, BUSES };
constexpr u8 k_gc_mix[9] = {L, R, AL, AR, BL, BR, BS, S, AS}, k_wii_mix[12] = {L, R, AL, AR, BL, BR, CL, CR, S, AS, BS, CS};

struct Mix {
    System &s;
    u32 n;  // samples in this frame
    const Places &p;
    u32 kind;  // the GameCube's (Dsp::ax_voice)
    float bus[BUSES][MOST]{}, remote[4][REMOTE]{};
    bool ok(u32 a, u32 size) const { return a && s.is_ram(a, size); }
    // The effects' buffers and the kept ones: 32 bit samples
    void leave(u32 b, u32 to) {
        if (!ok(to, 4 * n)) return;
        for (u32 k = 0; k < n; k++) put32(s.ram(to) + 4 * k, (u32)(s32)std::lrint(bus[b][k]));
    }
    void add(u32 b, u32 from, float gain) {
        if (!gain || !ok(from, 4 * n)) return;
        // (24 bits of them count: the sound processor loses those over when it makes them 16, and what's never been written may have anything there)
        for (u32 k = 0; k < n; k++) bus[b][k] += ((s32)(be32(s.ram(from) + 4 * k) << 8) >> 8) * gain;
    }
    void output(u32 surround, u32 both, float volume) {
        if (ok(surround, 4 * n)) leave(S, surround);
        if (!ok(both, 4 * n)) return;
        u8 *to = s.ram(both);
        for (u32 k = 0; k < n; k++) set16(to, 2 * k, (u16)fit(std::lrint(bus[R][k] * volume))), set16(to, 2 * k + 1, (u16)fit(std::lrint(bus[L][k] * volume)));
    }
};

// Reads a voice's samples from its memory, as the sound processor's accelerator does
struct Reader {
    System &s;
    u8 *v;
    u32 format, now, end;
    s32 y1, y2;
    bool stream;
    bool on = true;
    u32 byte(u32 a) const {
        if (!s.wii) return s.aram ? s.aram[a & 0xFFFFFF] : 0;
        a &= 0x1FFFFFFF;
        return s.is_ram(a | 0x80000000, 1) ? *s.ram(a | 0x80000000) : 0;
    }
    s32 next() {
        if (!on) return 0;
        s32 out;
        if (format == 0) {  // four bits each; every sixteen, the first two say how the rest are
            if (!(now & 15)) set16(v, P_SCALE, byte(now >> 1)), now += 2;
            const u32 scale = get16(v, P_SCALE), set = scale >> 4 & 7, b = byte(now >> 1);
            const s32 n = (s32)((now & 1 ? b & 15 : b >> 4) << 28) >> 28;
            out = fit(((n * (1 << (scale & 15)) << 11) + 1024 + y1 * gets(v, P_COEFFICIENTS + 2 * set) + y2 * gets(v, P_COEFFICIENTS + 2 * set + 1)) >> 11);
            y2 = y1, y1 = out;
        } else {
            out = (format & 3) == 1 ? (s8)byte(now) : (s16)(byte(2 * now) << 8 | byte(2 * now + 1));
            static constexpr u8 shift[4] = {11, 0, 16, 11};
            out = fit((s32)((s64)out * gets(v, P_GAIN) >> shift[format >> 4 & 3]));
            y2 = y1, y1 = out;
        }
        if (now++ >= end) {
            now = get32(v, P_LOOP);  // (also those that don't: a program's library leaves silence there, and knows by where a voice is that it ended)
            if (get16(v, P_LOOPS)) {
                if (format == 0) set16(v, P_SCALE, get16(v, P_LOOP_SCALE));
                if (format == 0 && !stream) y1 = gets(v, P_LOOP_Y1), y2 = gets(v, P_LOOP_Y2);  // (a stream goes on as it was)
            } else on = false;
        }
        return out;
    }
};

void voice(Mix &m, u8 *v, u32 first, u32 count) {
    System &s = m.s;
    const Places &p = m.p;
    if (get16(v, p.state) != 1) return;
    u8 *const w = v + 2 * p.later, *const far = v + 2 * p.far;
    Reader r{s, w, get16(w, P_FORMAT), get32(w, P_NOW), get32(w, P_END), gets(w, P_Y1), gets(w, P_Y2), get16(v, p.state + 1) != 0};
    if (s.wii && !first) for (u32 b = 0; b < p.mixes; b++) set16(v, p.last + b, 0);  // (the GameCube's stay as they were)
    // at the output's pace: a curve through four samples (between the two of the middle), a line between the last two, or as they are
    float x[MOST];
    const u32 kind = get16(v, 4);
    const u32 ratio = kind == 2 ? 0x10000 : get32(w, P_RATIO);
    u32 part = get16(w, P_PART);
    s32 h[4];
    for (u32 k = 0; k < 4; k++) h[k] = gets(w, P_LAST + k);
    for (u32 k = 0; k < count; k++) {
        part += ratio;
        for (; part >= 0x10000; part -= 0x10000) h[0] = h[1], h[1] = h[2], h[2] = h[3], h[3] = r.next();
        const float a = h[0], b = h[1], c = h[2], d = h[3], t = part / 65536.0f;
        x[k] = kind == 2 ? d : kind == 1 ? c + (d - c) * t : b + 0.5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
    }
    for (u32 k = 0; k < 4; k++) set16(w, P_LAST + k, h[k]);
    set16(w, P_PART, part), put32(w + 2 * P_NOW, r.now), set16(w, P_Y1, r.y1), set16(w, P_Y2, r.y2);
    if (!r.on) set16(v, p.state, 0);
    // its volume, a step each sample
    s32 level = get16(v, p.volume);
    const s32 step = gets(v, p.volume + 1);
    for (u32 k = 0; k < count; k++) x[k] = std::clamp(x[k] * level / 32768, -32768.0f, 32767.0f), level = std::clamp(level + step, 0, 65535);
    set16(v, p.volume, level);
    const bool bits = m.kind >= 0xC4;
    if (get16(w, P_LOW) && m.kind != 0xC0 && m.kind != 0xD0) {  // a one pole low pass
        float y = gets(w, P_LOW + 1);
        const float a = get16(w, P_LOW + 2) / 32768.0f, b = get16(w, P_LOW + 3) / 32768.0f;
        for (u32 k = 0; k < count; k++) x[k] = y = std::clamp(a * x[k] + b * y, -32768.0f, 32767.0f);
        set16(w, P_LOW + 1, (u16)(s32)y);
    }
    if (&p == &k_early && get16(w, P_BIQUAD)) {  // (it keeps the last one's opposite)
        float y = gets(w, P_BIQUAD + 1);
        const float a = get16(w, P_BIQUAD + 2) / 32768.0f, b = get16(w, P_BIQUAD + 3) / 32768.0f;
        for (u32 k = 0; k < count; k++) x[k] = std::clamp(a * x[k] + b * y, -32768.0f, 32767.0f), y = -x[k];
        set16(w, P_BIQUAD + 1, (u16)(s32)y);
    }
    if (&p == &k_wii && get16(w, P_BIQUAD) == 1) {
        float x1 = gets(w, P_BIQUAD + 1), x2 = gets(w, P_BIQUAD + 2), y1 = gets(w, P_BIQUAD + 3), y2 = gets(w, P_BIQUAD + 4), c[5];
        for (u32 k = 0; k < 5; k++) c[k] = gets(w, P_BIQUAD + 5 + k) / 16384.0f;
        for (u32 k = 0; k < count; k++) {
            const float y = std::clamp(c[0] * x[k] + c[1] * x1 + c[2] * x2 + c[3] * y1 + c[4] * y2, -32768.0f, 32767.0f);
            x2 = x1, x1 = x[k], y2 = y1, y1 = y, x[k] = y;
        }
        set16(w, P_BIQUAD + 1, (u16)(s32)x1), set16(w, P_BIQUAD + 2, (u16)(s32)x2), set16(w, P_BIQUAD + 3, (u16)(s32)y1), set16(w, P_BIQUAD + 4, (u16)(s32)y2);
    }
    // and into the remotes' speakers, each with its own volume too
    if (s.wii && get16(far, P_REMOTE)) {
        const u32 all = REMOTE * count / m.n, at = REMOTE * first / m.n;
        float y[REMOTE];
        for (u32 k = 0; k < all; k++) {
            const u32 from = k * count / all, to = (k + 1) * count / all;
            y[k] = 0;
            for (u32 j = from; j < to; j++) y[k] += x[j] / (to - from);
        }
        for (u32 n = 0; n < 4; n++) {
            if (!first) set16(far, P_REMOTE_LAST + n, 0);
            s32 to = get16(far, P_REMOTE_MIX + 4 * n);
            const s32 by = gets(far, P_REMOTE_MIX + 4 * n + 1);
            if (!to && !by) continue;
            for (u32 k = 0; k < all; k++) m.remote[n][at + k] += y[k] * to / 32768, to = std::clamp(to + by, 0, 65535);
            set16(far, P_REMOTE_MIX + 4 * n, to), set16(far, P_REMOTE_LAST + n, (u16)fit((s32)(y[all - 1] * to / 32768)));
        }
    }
    // one side may hear it up to 32 samples later than the other: the last ones are kept
    float early[2][MOST];
    const float *side[3] = {x, x, x};
    if (const u32 kept = get32(v, p.ears + 1); get16(v, p.ears) && m.ok(kept, 64)) {
        float y[32 + MOST];
        u8 *const old = s.ram(kept);
        for (u32 k = 0; k < 32; k++) y[k] = gets(old, k);
        std::copy_n(x, count, y + 32);
        for (u32 e = 0; e < 2; e++) {
            u32 at = get16(v, p.ears + 3 + e);
            const u32 to = get16(v, p.ears + 5 + e);
            for (u32 k = 0; k < count; k += 32) {
                std::copy_n(y + k + std::min(at, 32u), std::min(32u, count - k), early[e] + k);
                at += at < to ? 1 : at > to ? -1 : 0;
            }
            set16(v, p.ears + 3 + e, at), side[e] = early[e];
        }
        for (u32 k = 0; k < 32; k++) set16(old, k, (u16)(s32)y[count + k]);
    }
    // into each bus with its own volume (the voice says which ones, and which volumes move)
    const u32 which = get16(v, 6), groups = p.mixes / 3;
    static constexpr u16 on[9] = {1, 2, 0x10, 0x20, 0x200, 0x400, 0x1000, 4, 0x80}, moves[9] = {8, 8, 0x40, 0x40, 0x800, 0x800, 0x2000, 8, 0x100};
    for (u32 b = 0; b < p.mixes; b++) {
        if (bits && !(which & on[b])) continue;
        s32 to = get16(v, p.mix + 2 * b);
        const s32 by = bits && !(which & moves[b]) ? 0 : gets(v, p.mix + 2 * b + 1);
        if (!to && !by) continue;
        const u32 bus = (s.wii ? k_wii_mix : k_gc_mix)[b];
        const float *from = side[bus / 3 == 2 && bits && which & 0x4000 ? 2 : bus % 3];
        float *o = m.bus[bus] + first, was = 0;
        for (u32 k = 0; k < count; k++) o[k] += was = from[k] * to / 32768, to = std::clamp(to + by, 0, 65535);
        if (by) set16(v, p.mix + 2 * b, to);
        set16(v, p.last + bus % 3 * groups + bus / 3, (u16)fit((s32)was));
    }
}

// What is louder than it may be is made quieter, with a table of ramps, a frame's samples each: first those that take it down, from each of
// the levels it can be at (0: as it is; `slow`: all the way), then those that bring it back, a level each. `now` is the level it's at
void quieter(Mix &m, u32 &now, s32 loud, u32 slow, u32 table) {
    bool over = false;
    for (u32 k = 0; k < m.n && !over; k++) over = std::fabs(m.bus[L][k]) > loud || std::fabs(m.bus[R][k]) > loud;
    if (!over && !now) return;
    now = std::min(now, slow);
    const u32 ramp = table + 2 * m.n * (over ? now : slow + now);  // (from level `now` back: slow + 1 of the first kind, then now - 1)
    now = over ? slow : now - 1;
    if (!m.ok(ramp, 2 * m.n)) return;
    for (u32 k = 0; k < m.n; k++) { const float by = be16(m.s.ram(ramp) + 2 * k) / 32768.0f; m.bus[L][k] *= by, m.bus[R][k] *= by; }
}

// What is behind, for a decoder to find it in two channels: what a voice has there, without its highest part, a different way in each.
// Here is a filter of our own; the program's place for its state holds the last 128 samples
void at_back(Mix &m, u32 kept, u32 from) {
    static const auto curve = [] {
        std::array<float, 128> c{};
        float all = 0;
        for (u32 k = 0; k < 128; k++) {
            const float t = k - 63.5f, x = 3.14159265f * t * 14000 / 32000;
            all += c[k] = std::sin(x) / x * (0.54f + 0.46f * std::cos(3.14159265f * t / 64));
        }
        for (float &x : c) x /= all;
        return c;
    }();
    if (!m.ok(kept, 256) || !m.ok(from, 4 * m.n)) return;
    float x[128 + MOST];
    u8 *const old = m.s.ram(kept);
    for (u32 k = 0; k < 128; k++) x[k] = gets(old, k);
    for (u32 k = 0; k < m.n; k++) x[128 + k] = fit((s32)be32(m.s.ram(from) + 4 * k));
    for (u32 k = 0; k < m.n; k++) {
        float y = 0;
        for (u32 j = 0; j < 128; j++) y += x[k + 1 + j] * curve[j];
        m.bus[L][k] = y, m.bus[R][k] = -y, m.bus[S][k] = 0;
    }
    for (u32 k = 0; k < 128; k++) set16(old, k, (u16)(s32)x[m.n + k]);
}

std::vector<u32> *g_voices;  // (a test: which ones there were)
void mix_voices(Mix &m, u32 at) {
    System &s = m.s;
    const Places &p = m.p;
    const u32 size = p.size;
    for (u32 n = 0; n < 256 && m.ok(at, size); n++) {
        if (g_voices) g_voices->push_back(at);
        u8 *v = s.ram(at);
        static const bool tell = getenv("AXV");
        if (tell && s.frames % 40 == 0 && get16(v, s.wii ? k_wii.state : k_gc.state))
            LOG("[voice] %u: %08x state %x, loops %x, format %x, loop %x end %x now %x, ratio %x, volume %x, kind %x, type %x\n", s.frames, at, get16(v, s.wii ? 8 : 7), get16(v, P_LOOPS), get16(v, P_FORMAT), get32(v, P_LOOP), get32(v, P_END), get32(v, P_NOW), get32(v, P_RATIO), get32(v, s.wii ? 53 : 50), get16(v, 4), get16(v, 9));
        if (!p.updates) voice(m, v, 0, m.n);
        else {  // in parts, with changes the program asked for before each
            const u32 list = get32(v, p.updates + p.parts);
            u32 done = 0;
            for (u32 part = 0; part < p.parts; part++) {
                for (u32 k = 0; k < std::min(get16(v, p.updates + part), 64u); k++, done++) {
                    if (!m.ok(list + 4 * done, 4)) break;
                    const u8 *u = s.ram(list) + 4 * done;
                    if (const u32 word = be16(u); word < size / 2) set16(v, word, be16(u + 2));
                }
                voice(m, v, part * 32, 32);
            }
        }
        at = get32(v, 0);
    }
}
}  // namespace

void System::Dsp::ax_list(System &s, u32 at) {
    if (beside) {  // (a test)
        static std::vector<u32> voices;
        static bool again;
        if (!std::exchange(again, !again)) {
            voices.clear(), beside->list(s, at, list_size), g_voices = &voices;
            ax_list(s, at), g_voices = nullptr;
            return beside->done(s, at, list_size, voices, 2 * (s.wii ? ax_early ? k_early : k_wii : k_gc).size);
        }
    }
    Mix m{s, s.wii ? 96u : 160u, !s.wii ? k_gc : ax_early ? k_early : k_wii, ax_voice};
    u32 left = list_size / 2, chain = 0;
    static const bool tell = getenv("AX");
    auto effects = [&](u32 to, u32 from, u32 first, float gain) {  // out to the program's effects, and what they made of the last ones in
        for (u32 k = 0; k < 3; k++) m.leave(first + k, to ? to + 4 * m.n * k : 0);
        for (u32 k = 0; k < 3; k++) m.add(L + k, from ? from + 4 * m.n * k : 0, gain);
    };
    auto begin = [&](u32 from) {  // from nothing, or from where what was stopped was, a step less each sample
        if (!m.ok(from, 6 * m.p.mixes)) return;
        const u8 *p = s.ram(from);
        for (u32 b = 0; b < m.p.mixes; b++, p += 6) {
            const s32 at = be32(p), by = (s16)be16(p + 4);
            for (u32 k = 0; k < m.n; k++) m.bus[b][k] = at ? at + (s32)k * by : 0;
        }
        if (s.wii && m.ok(from, 120)) for (u32 n = 0; n < 4; n++) for (u32 k = 0; k < REMOTE; k++) m.remote[n][k] = be32(p + 12 * n) ? (s32)be32(p + 12 * n) + (s32)k * (s16)be16(p + 12 * n + 4) : 0;
    };
    while (left && s.is_ram(at, 2 * left)) {
        const u8 *p = s.ram(at) + 2;
        u32 what = be16(p - 2);
        if (ax_early) {  // its voices' list and their mixing are two commands, and an output has no volume
            if (what == 4) { if (left < 3) return; chain = get32(p, 0), left -= 3, at += 6; continue; }
            if (what == 5) { mix_voices(m, chain), left--, at += 2; continue; }
            if (what == 0xC || what == 0xD) {
                if (left < 5) return;
                if (what == 0xD) m.leave(CL, get32(p, 0) + 4 * m.n);
                m.output(get32(p, 0), get32(p, 2), 1), left -= 5, at += 10;
                continue;
            }
            if (what > 5) what--;
        }
        // how many words follow each command
        static constexpr u8 gc[20] = {2, 5, 2, 0, 4, 4, 2, 2, 4, 2, 2, 0, 0, 3, 4, 0, 4, 2, 4, 12}, wii[15] = {2, 2, 2, 2, 2, 5, 5, 5, 13, 13, 4, 5, 5, 8, 0};
        if (what >= (s.wii ? 15u : 20u)) { if (tell) LOG("[ax] what's command %x?\n", what); return; }
        const u32 words = s.wii ? wii[what] : gc[what];
        if (words + 1 > left) return;
        left -= words + 1, at += 2 * (words + 1);
        auto a = [&](u32 word) { return get32(p, word); };
        if (what == 0) begin(a(0));
        else if (s.wii) switch (what) {
            case 1: case 2: m.add(L, a(0), what == 2 ? -1 : 1), m.add(R, a(0), 1); break;  // the last frame's surround, into both
            case 3: m.add(L, a(0), 1), m.add(R, a(0) + 4 * m.n, -1); break;
            case 4: mix_voices(m, a(0)); break;
            case 5: case 6: case 7: effects(a(1), a(3), AL + 3 * (what - 5), get16(p, 0) / 32768.0f); break;
            case 8: case 9: {  // the same with four speakers: those behind are S and CL, and each one's comes from a place of its own
                const float gain = get16(p, 0) / 32768.0f;
                for (u32 k = 0; k < 3; k++) m.leave((what == 8 ? AL : BL) + k, a(1) ? a(1) + 4 * m.n * k : 0);
                m.leave(what == 8 ? CR : CS, a(3)), m.add(L, a(5), gain), m.add(R, a(7), gain), m.add(S, a(9), gain), m.add(CL, a(11), gain);
                break;
            }
            case 0xA: quieter(m, ax_quiet, get16(p, 0), get16(p, 1), a(2)); break;
            case 0xB: m.output(a(1), a(3), get16(p, 0) / 32768.0f); break;
            case 0xC: m.leave(CL, a(1) ? a(1) + 4 * m.n : 0), m.output(a(1), a(3), get16(p, 0) / 32768.0f); break;
            case 0xD:  // the remotes' speakers: the program sends it to them
                for (u32 k = 0; k < 4; k++) if (m.ok(a(2 * k), 2 * REMOTE)) for (u32 j = 0; j < REMOTE; j++) set16(s.ram(a(2 * k)), j, (u16)fit(std::lrint(m.remote[k][j])));
                break;
            case 0xE: return;
        } else switch (what) {
            case 1:  // three channels kept before, into each group of buses
                for (u32 g = 0; g < 3; g++) for (u32 k = 0; k < 3; k++) m.add(3 * g + k, a(0) + 640 * k, get16(p, 2 + g) / 32768.0f);
                break;
            case 2: chain = a(0); break;
            case 3: mix_voices(m, chain); break;
            case 4: case 5: effects(a(0), a(2), what == 4 ? AL : BL, 1); break;
            case 6: for (u32 k = 0; k < 3; k++) m.leave(L + k, a(0) + 640 * k); break;
            case 7: case 0x11:
                std::fill_n(m.bus[L], 3 * MOST, 0.0f);
                m.add(L, a(0), what == 7 ? 1 : -1), m.add(R, a(0), 1);
                break;
            case 8: at_back(m, a(0), a(2)); break;
            case 9: for (u32 k = 0; k < 3; k++) m.add(L + k, a(0) + 640 * k, 1); break;
            case 0xD: at = a(0), left = get16(p, 2); break;  // the list goes on there
            case 0xE: m.output(a(0), a(2), 1); break;
            case 0xF: return;
            case 0x10: for (u32 k = 0; k < 2; k++) m.leave(BL + k, a(0) + 640 * k), m.add(L + k, a(2) + 640 * k, k ? -1 : 1); break;  // (the right one the other way)
            case 0x12: quieter(m, ax_quiet, get16(p, 0), get16(p, 1), a(2)); break;
            case 0x13:
                for (u32 k = 0; k < 3; k++) m.leave(AL + k, a(0) + 640 * k);
                m.leave(BS, a(2)), m.add(L, a(4), 1), m.add(R, a(6), 1), m.add(BL, a(8), 1), m.add(BR, a(10), 1);
                break;
        }
    }
}
