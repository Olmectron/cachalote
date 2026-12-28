#pragma once
// Moving pictures: H.264 (ITU-T H.264) as the console's library takes it: Baseline, Main and High, eight bits, 4:2:0, whole frames (no fields).
// Pieces of the text come one at a time, each a picture; what's decoded comes out in the order it's shown.
// A picture's edges are smoothed row by row behind the one that's being decoded, by another thread if there's to be one. What's predicted from the points
// above needs them as they were before that: those are kept apart (`over`).
#include <algorithm>
#include <array>
#include <bit>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "h264_tables.h"
#ifdef __aarch64__
#include "h264_neon.h"
#endif

namespace h264 {
using s64 = int64_t;

inline u8 clip(int v) { return v & ~255 ? v < 0 ? 0 : 255 : v; }
inline int mid(int a, int b, int c) { return std::max(std::min(a, b), std::min(std::max(a, b), c)); }

struct Bits {
    const u8 *p = nullptr;  // (eight zeros after the end)
    u64 at = 0, end = 0;    // in bits
    u64 word() const { u64 w; if (at >= end) return 0; memcpy(&w, p + (at >> 3), 8); return __builtin_bswap64(w) << (at & 7); }
    u32 peek(u32 n) const { return (u32)(word() >> (64 - n)); }  // (1 to 32)
    u32 get(u32 n) { if (!n) return 0; const u32 v = peek(n); return at += n, v; }
    bool one() { return get(1); }
    u32 ue() {
        const u32 n = std::countl_zero(word());
        if (n > 31) return at = end + 1, 0;
        at += n + 1;
        return n ? (1u << n) - 1 + get(n) : 0;
    }
    s32 se() { const u32 v = ue(); return v & 1 ? (s32)((v + 1) >> 1) : -(s32)(v >> 1); }
    bool over() const { return at > end; }
    bool more() const {  // before the last one that's set
        if (at >= end) return false;
        u64 last = end;
        while (last && !p[(last - 1) >> 3]) last = (last - 1) & ~7ull;
        if (!last) return false;
        last = ((last - 1) & ~7ull) + 7 - std::countr_zero(p[(last - 1) >> 3]);
        return at < last;
    }
};

struct Arithmetic {
    const u8 *p, *end;
    u32 range;
    s32 bits;  // value has nine and these
    u64 value;
    void fill() { while (bits < 40) value = value << 8 | (p < end ? *p : 0), p++, bits += 8; }
    void start(const u8 *from, const u8 *to) { p = from, end = to, range = 510, value = 0, bits = -9, fill(); }
    // (without a branch by what comes, that no processor would foresee)
    u32 get(u8 &state) {
        const u32 s = state, less = k_range[s >> 1][range >> 6 & 3], most = range - less;
        const u64 v = (u64)most << bits;
        const bool rare = value >= v;
        value -= rare ? v : 0, range = rare ? less : most, state = k_next[rare][s];
        const u32 n = std::countl_zero(range) - 23;
        range <<= n, bits -= n;
        if (bits < 0) fill();
        return (s & 1) ^ rare;
    }
    u32 even() {
        if (--bits < 0) fill();
        const u64 v = (u64)range << bits;
        const bool one = value >= v;
        return value -= one ? v : 0, one;
    }
    bool over() {
        range -= 2;
        const u64 v = (u64)range << bits;
        if (value >= v) return true;
        if (range < 256) { range <<= 1; if (--bits < 0) fill(); }
        return false;
    }
    const u8 *rest() const { return p - (bits >> 3); }  // what's after it, from a whole byte on
    // what a state is after one more of the likely kind, or of the other
    static constexpr auto k_next = [] {
        std::array<std::array<u8, 128>, 2> t{};
        for (u32 s = 0; s < 128; s++) t[0][s] = s + (s < 124 ? 2 : 0), t[1][s] = s >> 1 ? k_down[s >> 1] << 1 | (s & 1) : s ^ 1;
        return t;
    }();
};
struct Coder : Arithmetic {
    u8 state[460];
    void contexts(int which, int qp) {
        for (u32 k = 0; k < 460; k++) {
            const s8 *const m = k_contexts[which][k];
            const int v = std::clamp((m[0] * std::clamp(qp, 0, 51) >> 4) + m[1], 1, 126);
            state[k] = v <= 63 ? (63 - v) << 1 : (v - 64) << 1 | 1;
        }
    }
    u32 get(u32 which) { return Arithmetic::get(state[which]); }
};

struct Sequence {
    bool there = false, whole = false, inferred = false, gaps = false, flat = true;
    u32 profile = 0, level = 0, frame_bits = 4, order_kind = 0, order_bits = 4, cycle = 0, refs = 0, w = 0, h = 0, crop[4]{};
    bool order_always_zero = false;
    s32 offset_other = 0, offset_bottom = 0, offsets[256]{};
    s32 reorder = -1;
    u8 four[6][16], eight[2][64];
};
struct Settings {
    bool there = false, arithmetic = false, order_there = false, weighted = false, filter_told = false, intra_only = false, spare_there = false, big = false;
    u32 sequence = 0, refs[2]{1, 1}, weighted_both = 0;
    s32 qp = 26, chroma[2]{};
    u8 four[6][16], eight[2][64];
    s32 scale4[6][6][16], scale8[2][6][64];  // (each list, by what's left of the quantizer over six; in the order of a block's rows)
};

struct Motion { s16 mv[2][16][2]; s8 ref[2][4]; u32 pic[2][4]; };
struct Frame {
    std::vector<u8> y, u, v;
    std::vector<Motion> motion;
    s32 order = 0, number = 0, wrap = 0, longer = 0;
    u32 serial = 0;
    bool near = false, far = false, waits = false, lacks = false;  // (referred to: short term, long term; still to be shown; one that was never sent)
    double time = 0;
    void *into = nullptr;
    u32 w = 0, h = 0, crop[4]{};  // (its text's own: another one may have begun when it's shown)
    bool free() const { return !near && !far && !waits; }
};

struct Macroblock {
    enum Kind : u8 { FOUR, EIGHT, SIXTEEN, PLAIN, INTER };
    u16 slice;      // 0: not decoded
    Kind kind;
    bool big, skipped, direct, one;  // big: 8x8 transforms; one: it all moves alike
    u8 qp, qpc[2], cbp, chroma_mode, dc;
    u8 count[24];   // coefficients of each 4x4 block: 16, 4 and 4
    s8 mode[16];    // how each was predicted
    u8 above_zero[2];  // by 8x8, whether the reference is other than the first
    u8 mvd[2][16][2];
    bool intra() const { return kind != INTER; }
};

struct Slice {
    u32 kind = 0;  // 0: P, 1: B, 2: I
    u32 first = 0, number = 0, arithmetic_kind = 0, refs[2]{};
    bool idr = false, referred = false, spatial = false;
    s32 qp = 0, filter = 0, a = 0, b = 0;
    Frame *list[2][33]{};
    u32 log2[2]{};
    struct Weight { s32 w = 1, o = 0; } weight[2][32][3];
    bool weighted[2][32]{};
};
struct Edges { s32 filter, a, b; };  // what the deblocking needs of a slice

class Decoder {
public:
    Decoder() = default;
    Decoder(const Decoder &) = delete;
    ~Decoder() { helped(false); }
    // Another thread is to smooth the edges, or not any more; begins: what it does first (where it's to run)
    void helped(bool on, void (*begins)() = nullptr) {
        if (on == helper.joinable()) return;
        if (on) { over_ = false, helper = std::thread([this, begins] { if (begins) begins(); help(); }); return; }
        { const std::lock_guard<std::mutex> g(mutex); over_ = true; }
        moved_on.notify_all(), helper.join();
    }
    struct Out { void *into; double time; u32 w, h, crop[4]; };  // crop: left, right, top, bottom, in points
    std::vector<Out> out;  // what's to be shown, in order; who asks takes them
    u32 w = 0, h = 0;      // in macroblocks: 0: it doesn't know yet

    // A picture's text, with 00 00 01 before each part. into: where it's to be, a plane of lights and one of colours together, `pitch` apart. False: it isn't one we know
    bool decode(const u8 *p, size_t n, double time, u8 *into, u32 pitch) {
        good = true, frame = nullptr, target = into, target_pitch = pitch;
        for (size_t at = next(p, n, 0); at < n;) {
            size_t to = next(p, n, at);
            const size_t begin = at;
            at = to;
            if (to < n || (to >= 3 && n >= 3 && begins(p, n, to))) to -= 3;
            while (to > begin && !p[to - 1]) to--;  // (zeros after it)
            if (to > begin) part(p + begin, to - begin, time, into);
        }
        if (!frame) return good;
        finish();
        return true;
    }
    void flush() { show(0); }
    void reset() { flush(), frames.clear(), frame = nullptr; }
    static bool size_of(const u8 *p, size_t n, u32 &w, u32 &h) {
        const auto one = std::make_unique<Decoder>();  // (over a megabyte, for all that a film may say: more than a thread's stack has)
        Decoder &d = *one;
        for (size_t at = next(p, n, 0); at < n; at = next(p, n, at)) if ((p[at] & 31) == 7) {
            d.unpack(p + at, n - at), d.sequence();
            for (const Sequence &s : d.sequences) if (s.there) return w = 16 * s.w, h = 16 * s.h, true;
        }
        return false;
    }
    static size_t next(const u8 *p, size_t n, size_t at) {  // after the next 00 00 01; n: there's none
        for (size_t k = at; k + 3 <= n; k++) {
            if (p[k + 2] > 1) { k += 2; continue; }
            if (!p[k] && !p[k + 1] && p[k + 2] == 1) return k + 3;
        }
        return n;
    }

private:
    static bool begins(const u8 *p, size_t n, size_t at) { return at <= n && at >= 3 && !p[at - 3] && !p[at - 2] && p[at - 1] == 1; }
    std::vector<u8> text;
    Bits in;
    Coder c;
    Sequence sequences[32];
    Settings settings[256];
    const Sequence *seq = nullptr;
    const Settings *set = nullptr;
    std::vector<std::unique_ptr<Frame>> frames;
    Frame *frame = nullptr;
    std::vector<Macroblock> mbs;
    std::vector<Edges> edges;
    Slice s;
    u32 serial = 0;
    bool good = true;
    u8 *target = nullptr;
    u32 target_pitch = 0;
    // the rows: how many macroblocks each has, how many rows are whole from the first on, and how many are smoothed
    std::vector<u16> row_has;
    std::vector<u8> over[2][3];  // the last line of each row before it's smoothed, for the next one's, with 16 more at each side
    u32 whole_rows = 0, ready = 0, smoothed = 0;
    std::thread helper;
    std::mutex mutex;
    std::condition_variable moved_on, caught_up;
    bool over_ = false, busy = false;
    s32 last_top = 0, last_high = 0, last_number = 0, last_offset = 0;
    bool last_reset = false;
    struct Mark { u32 what, a, b; } marks[66];
    u32 marked = 0;
    bool forget = false, forever = false, spare = false;
    // the macroblock's
    u32 x = 0, y = 0, at = 0, slice_number = 0;
    s32 left = -1, up = -1, up_right = -1, up_left = -1, qp = 0, last_delta = 0;
    Macroblock *mb = nullptr;
    Motion *mo = nullptr;
    alignas(16) s32 coef[24][16];  // (the 8x8 ones take four)
    alignas(16) s32 dc16[16], dc_chroma[2][4];
    struct Near { s8 ref[2][40]; s16 mv[2][40][2]; u8 mvd[2][40][2]; } near;  // a block's row and column, with one more around: 9 + x + 8 y

    // ---- the parts
    void unpack(const u8 *p, size_t n) {
        text.clear(), text.reserve(n + 8);
        for (size_t k = 0; k < n; k++) {
            if (k + 2 < n && !p[k] && !p[k + 1] && p[k + 2] == 3) { text.push_back(0), text.push_back(0), k += 2; continue; }
            text.push_back(p[k]);
        }
        in.at = 0, in.end = 8 * text.size();
        text.resize(text.size() + 8), in.p = text.data();
    }
    void part(const u8 *p, size_t n, double time, void *into) {
        unpack(p, n);
        const u32 head = in.get(8), kind = head & 31, wanted = head >> 5 & 3;
        if (kind == 7) in.at = 0, sequence();
        else if (kind == 8) setting();
        else if (kind == 1 || kind == 5) {
            if (!slice(kind == 5, wanted, time, into) || (frame && edges.size() > w * h)) { good = false; return; }
            if (!spare) macroblocks();
        }
    }
    static void list_of(Bits &in, u8 *to, u32 n, const u8 *otherwise, const u8 *usual) {
        if (!in.one()) { memcpy(to, otherwise, n); return; }
        s32 last = 8, next = 8;
        for (u32 k = 0; k < n; k++) {
            if (next) next = (last + in.se()) & 255;
            if (!k && !next) { memcpy(to, usual, n); return; }
            to[k] = last = next ? next : last;
        }
    }
    static void lists_of(Bits &in, u8 four[6][16], u8 eight[2][64], bool with_eight, const u8 *a, const u8 *b, const u8 *c8, const u8 *d8) {
        for (u32 k = 0; k < 6; k++) list_of(in, four[k], 16, k == 0 ? a : k == 3 ? b : four[k - 1], k_usual4[k / 3]);
        if (with_eight) list_of(in, eight[0], 64, c8, k_usual8[0]), list_of(in, eight[1], 64, d8, k_usual8[1]);
    }
    void sequence() {
        in.at = 8;
        Sequence q;
        q.profile = in.get(8), in.get(8), q.level = in.get(8);
        const u32 id = in.ue();
        if (id > 31) return;
        memset(q.four, 16, sizeof q.four), memset(q.eight, 16, sizeof q.eight);
        u32 colours = 1, deep = 0;
        if (q.profile == 100 || q.profile == 110 || q.profile == 122 || q.profile == 244 || q.profile == 44) {
            colours = in.ue();
            if (colours == 3) in.one();
            deep = in.ue(), deep |= in.ue(), in.one();
            if (in.one()) q.flat = false, lists_of(in, q.four, q.eight, true, k_usual4[0], k_usual4[1], k_usual8[0], k_usual8[1]);
        }
        q.frame_bits = in.ue() + 4, q.order_kind = in.ue();
        if (q.order_kind == 0) q.order_bits = in.ue() + 4;
        else if (q.order_kind == 1) {
            q.order_always_zero = in.one(), q.offset_other = in.se(), q.offset_bottom = in.se(), q.cycle = std::min(in.ue(), 255u);
            for (u32 k = 0; k < q.cycle; k++) q.offsets[k] = in.se();
        }
        q.refs = in.ue(), q.gaps = in.one(), q.w = in.ue() + 1, q.h = in.ue() + 1, q.whole = in.one();
        if (!q.whole) in.one();
        q.inferred = in.one();
        if (in.one()) for (u32 &v : q.crop) v = 2 * in.ue();
        if (in.one()) usability(q);
        // (what we don't have: other colours, more bits, fields)
        q.there = !in.over() && colours == 1 && !deep && q.whole && q.refs <= 16 && q.w <= 256 && q.h <= 256 && q.frame_bits <= 16 && q.order_bits <= 16;
        good &= q.there;
        if (q.reorder < 0) {  // as many as it may keep
            static const struct { u32 level, size; } k_room[] = {{10, 396}, {11, 900}, {12, 2376}, {13, 2376}, {20, 2376}, {21, 4752}, {22, 8100}, {30, 8100}, {31, 18000}, {32, 20480}, {40, 32768}, {41, 32768}, {42, 34816}, {50, 110400}, {51, 184320}};
            u32 room = 184320;
            for (const auto &r : k_room) if (q.level <= r.level) { room = r.size; break; }
            q.reorder = q.order_kind == 2 ? 0 : std::min(room / (q.w * q.h), 16u);
        }
        if (seq == &sequences[id] && (q.w != seq->w || q.h != seq->h)) seq = nullptr;
        sequences[id] = q;
    }
    void usability(Sequence &q) {
        if (in.one() && in.get(8) == 255) in.get(32);
        if (in.one()) in.one();
        if (in.one()) { in.get(4); if (in.one()) in.get(24); }
        if (in.one()) in.ue(), in.ue();
        if (in.one()) in.get(32), in.get(32), in.one();
        const auto buffer = [&] { const u32 n = in.ue() + 1; in.get(8); for (u32 k = 0; k < std::min(n, 32u); k++) in.ue(), in.ue(), in.one(); in.get(20); };
        const bool a = in.one();
        if (a) buffer();
        const bool b = in.one();
        if (b) buffer();
        if (a || b) in.one();
        in.one();
        if (in.one()) in.one(), in.ue(), in.ue(), in.ue(), in.ue(), q.reorder = std::min(in.ue(), 16u), in.ue();
        if (in.over()) q.reorder = -1, in.at = in.end;
    }
    void setting() {
        const u32 id = in.ue();
        if (id > 255) return;
        Settings q;
        q.sequence = in.ue();
        if (q.sequence > 31) return;
        const Sequence &of = sequences[q.sequence];
        q.arithmetic = in.one(), q.order_there = in.one();
        if (in.ue()) { good = false; return; }  // (slice groups)
        q.refs[0] = in.ue() + 1, q.refs[1] = in.ue() + 1, q.weighted = in.one(), q.weighted_both = in.get(2), q.qp = 26 + in.se(), in.se(), q.chroma[0] = q.chroma[1] = in.se();
        q.filter_told = in.one(), q.intra_only = in.one(), q.spare_there = in.one();
        memcpy(q.four, of.four, sizeof q.four), memcpy(q.eight, of.eight, sizeof q.eight);
        if (in.more()) {
            q.big = in.one();
            if (in.one()) lists_of(in, q.four, q.eight, q.big, of.flat ? k_usual4[0] : of.four[0], of.flat ? k_usual4[1] : of.four[3], of.flat ? k_usual8[0] : of.eight[0], of.flat ? k_usual8[1] : of.eight[1]);
            q.chroma[1] = in.se();
        }
        for (u32 l = 0; l < 6; l++) for (u32 r = 0; r < 6; r++) for (u32 k = 0; k < 16; k++) {
            const u32 p = k_zigzag[k], odd = (p & 1) + (p >> 2 & 1);
            q.scale4[l][r][p] = q.four[l][k] * k_norm4[r][odd == 0 ? 0 : odd == 2 ? 1 : 2];
        }
        for (u32 l = 0; l < 2; l++) for (u32 r = 0; r < 6; r++) for (u32 k = 0; k < 64; k++) {
            const u32 p = k_zigzag8[k], a = p & 7, b = p >> 3;
            const u32 which = !(a & 3) && !(b & 3) ? 0 : a & 1 && b & 1 ? 1 : (a & 3) == 2 && (b & 3) == 2 ? 2 : (!(a & 3) && b & 1) || (a & 1 && !(b & 3)) ? 3 : (!(a & 3) && (b & 3) == 2) || ((a & 3) == 2 && !(b & 3)) ? 4 : 5;
            q.scale8[l][r][p] = q.eight[l][k] * k_norm8[r][which];
        }
        q.there = !in.over();
        settings[id] = q;
    }

    // ---- the pictures there are
    Frame *room() {
        for (;;) {
            for (auto &f : frames) if (f->free() && f.get() != frame) return f.get();
            if (frames.size() < 34) return frames.push_back(std::make_unique<Frame>()), frames.back().get();
            // (more than there should be: the oldest go)
            if (!show_one()) { for (auto &f : frames) f->near = f->far = false; }
        }
    }
    Frame *fresh() {
        Frame *const f = room();
        f->y.resize(256 * w * h + 32), f->u.resize(64 * w * h + 32), f->v.resize(64 * w * h + 32), f->motion.resize(w * h);  // (more is read than what's used)
        f->serial = ++serial, f->near = f->far = f->waits = f->lacks = false, f->longer = 0, f->into = nullptr;
        return f;
    }
    bool show_one() {
        Frame *first = nullptr;
        for (auto &f : frames) if (f->waits && (!first || f->order < first->order)) first = f.get();
        if (!first) return false;
        first->waits = false;
        Out o{first->into, first->time, first->w, first->h, {}};
        std::copy(first->crop, first->crop + 4, o.crop);
        return out.push_back(o), true;
    }
    void show(u32 left) {
        for (;;) {
            u32 n = 0;
            for (auto &f : frames) n += f->waits;
            if (n <= left || !show_one()) return;
        }
    }
    void slide() {
        u32 n = 0;
        Frame *oldest = nullptr;
        for (auto &f : frames) {
            n += f->near || f->far;
            if (f->near && f.get() != frame && (!oldest || f->wrap < oldest->wrap)) oldest = f.get();
        }
        if (n >= std::max(seq->refs, 1u) && oldest) oldest->near = false;
    }

    // ---- a slice's beginning
    bool slice(bool idr, u32 wanted, double time, void *into) {
        Slice q;
        q.first = in.ue();
        const u32 kind = in.ue() % 5, id = in.ue();
        if (kind > 2 || id > 255 || !settings[id].there || !sequences[settings[id].sequence].there) return false;
        set = &settings[id];
        const Sequence *const of = &sequences[set->sequence];
        if (of != seq || of->w != w || of->h != h) {
            if (frame) return false;
            show(0), frames.clear(), seq = of, w = of->w, h = of->h, mbs.assign(w * h, {});
        }
        q.kind = kind, q.idr = idr, q.referred = wanted, q.number = in.get(seq->frame_bits);
        if (idr) in.ue();
        s32 low = 0, delta[2]{};
        if (seq->order_kind == 0) { low = in.get(seq->order_bits); if (set->order_there) delta[0] = in.se(); }
        else if (seq->order_kind == 1 && !seq->order_always_zero) { delta[0] = in.se(); if (set->order_there) delta[1] = in.se(); }
        if (spare = set->spare_there && in.ue(); spare) return true;  // (the first will do)
        if (kind == 1) q.spatial = in.one();
        q.refs[0] = set->refs[0], q.refs[1] = set->refs[1];
        if (kind != 2 && in.one()) { q.refs[0] = in.ue() + 1; if (kind == 1) q.refs[1] = in.ue() + 1; }
        if (kind == 2) q.refs[0] = q.refs[1] = 0; else if (kind == 0) q.refs[1] = 0;
        if (q.refs[0] > 32 || q.refs[1] > 32 || in.over()) return false;
        if (!frame) begin(q, low, delta, time, into);
        s = q;
        if (kind != 2) lists();
        for (u32 l = 0; l < 1 + (kind == 1); l++) if (kind != 2 && in.one()) reorder(l);
        if ((set->weighted && kind == 0) || (set->weighted_both == 1 && kind == 1)) {
            s.log2[0] = in.ue() & 7, s.log2[1] = in.ue() & 7;
            for (u32 l = 0; l < 1 + (kind == 1); l++) for (u32 k = 0; k < s.refs[l]; k++) {
                auto &t = s.weight[l][k];
                for (u32 n = 0; n < 3; n++) t[n] = {1 << s.log2[n > 0], 0};
                if (in.one()) s.weighted[l][k] = true, t[0].w = in.se(), t[0].o = in.se();
                if (in.one()) { s.weighted[l][k] = true; for (u32 n = 1; n < 3; n++) t[n].w = in.se(), t[n].o = in.se(); }
            }
        }
        marked = 0, forget = forever = false;
        if (wanted) {
            if (idr) in.one(), forever = in.one();
            else if (in.one()) for (forget = true; marked < 66;) {
                Mark &m = marks[marked];
                if (!(m.what = in.ue())) break;
                if (m.what == 1 || m.what == 3) m.a = in.ue();
                if (m.what == 2 || m.what == 3 || m.what == 4 || m.what == 6) m.b = in.ue();
                if (in.over()) return false;
                marked++;
            }
        }
        if (set->arithmetic && kind != 2) s.arithmetic_kind = 1 + std::min(in.ue(), 2u);
        s.qp = set->qp + in.se(), s.filter = 0, s.a = s.b = 0;
        if (set->filter_told && (s.filter = in.ue()) != 1) s.a = 2 * in.se(), s.b = 2 * in.se();
        if (s.qp < 0 || s.qp > 51) return false;
        return !in.over() && s.first < w * h;
    }
    void begin(const Slice &q, s32 low, const s32 *delta, double time, void *into) {
        const s32 most = 1 << seq->frame_bits;
        if (q.idr) {
            for (auto &f : frames) f->near = f->far = false;
            show(0);
        } else if (seq->gaps && !last_reset && (s32)q.number != last_number && (s32)q.number != (last_number + 1) % most) {
            // (pictures that were never sent, on purpose)
            for (s32 n = (last_number + 1) % most, k = 0; n != (s32)q.number && k < 16; n = (n + 1) % most, k++) {
                for (auto &f : frames) if (f->near) f->wrap = f->number > n ? f->number - most : f->number;
                slide();
                const Frame *from = nullptr;
                for (auto &f : frames) if (f->near && (!from || f->wrap > from->wrap)) from = f.get();
                Frame *const f = fresh();
                if (from) f->y = from->y, f->u = from->u, f->v = from->v;
                memset(f->motion.data(), 0, f->motion.size() * sizeof(Motion));
                for (Motion &m : f->motion) memset(m.ref, -1, sizeof m.ref);
                f->near = f->lacks = true, f->number = f->wrap = n, f->order = from ? from->order : 0;
                last_number = n;
            }
        }
        // when it's shown among the others
        s32 order = 0, top = 0, high = 0, offset = 0;
        if (seq->order_kind == 0) {
            const s32 all = 1 << seq->order_bits, was = q.idr || last_reset ? 0 : last_top, was_high = q.idr || last_reset ? 0 : last_high;
            high = low < was && was - low >= all / 2 ? was_high + all : low > was && low - was > all / 2 ? was_high - all : was_high;
            top = high + low, order = std::min(top, top + delta[0]);
            if (q.referred) last_top = low, last_high = high;
        } else {
            offset = q.idr ? 0 : (last_reset ? 0 : last_offset) + (!last_reset && last_number > (s32)q.number ? most : 0);
            if (seq->order_kind == 2) order = q.idr ? 0 : 2 * (offset + (s32)q.number) - !q.referred;
            else {
                s32 n = seq->cycle ? offset + (s32)q.number : 0, all = 0, awaited = 0;
                if (!q.referred && n > 0) n--;
                for (u32 k = 0; k < seq->cycle; k++) all += seq->offsets[k];
                if (n > 0) { awaited = (n - 1) / (s32)seq->cycle * all; for (s32 k = 0; k <= (n - 1) % (s32)seq->cycle; k++) awaited += seq->offsets[k]; }
                if (!q.referred) awaited += seq->offset_other;
                top = awaited + delta[0], order = std::min(top, top + seq->offset_bottom + delta[1]);
            }
            last_offset = offset;
        }
        last_reset = false;
        Frame *const f = fresh();
        f->number = q.number, f->order = order, f->time = time, f->into = into, f->w = 16 * w, f->h = 16 * h;
        std::copy(seq->crop, seq->crop + 4, f->crop);
        frame = f, slice_number = 0, edges.clear(), edges.reserve(w * h + 2), edges.push_back({1, 0, 0});  // (the other thread reads them: they stay where they are)
        for (Macroblock &m : mbs) m.slice = 0;
        row_has.assign(h, 0), whole_rows = ready = smoothed = 0;
        for (auto &o : over) for (u32 k = 0; k < 3; k++) o[k].resize((k ? 8 : 16) * w + 32);
    }
    void lists() {
        const s32 most = 1 << seq->frame_bits;
        std::vector<Frame *> near_, far_;
        for (auto &f : frames) if (f.get() != frame) {
            if (f->near) f->wrap = f->number > (s32)s.number ? f->number - most : f->number, near_.push_back(f.get());
            else if (f->far) far_.push_back(f.get());
        }
        std::sort(far_.begin(), far_.end(), [](Frame *a, Frame *b) { return a->longer < b->longer; });
        const auto put = [&](u32 l, const std::vector<Frame *> &a) {
            u32 n = 0;
            for (const std::vector<Frame *> *v : {&a, (const std::vector<Frame *> *)&far_}) for (Frame *f : *v) if (n < 32) s.list[l][n++] = f;
            return n;
        };
        if (s.kind == 0) {
            std::sort(near_.begin(), near_.end(), [](Frame *a, Frame *b) { return a->wrap > b->wrap; });
            put(0, near_);
        } else {
            for (u32 l = 0; l < 2; l++) {
                std::sort(near_.begin(), near_.end(), [&](Frame *a, Frame *b) {
                    const bool before = a->order < frame->order, other = b->order < frame->order;
                    return before != other ? before == !l : before ? a->order > b->order : a->order < b->order;
                });
                if (const u32 n = put(l, near_); l && n > 1 && std::equal(s.list[0], s.list[0] + n, s.list[1])) std::swap(s.list[1][0], s.list[1][1]);
            }
        }
    }
    void reorder(u32 l) {
        const s32 most = 1 << seq->frame_bits;
        s32 from = s.number;
        for (u32 n = 0;;) {
            const u32 what = in.ue();
            if (what > 2 || in.over() || n >= s.refs[l]) return;
            const u32 v = in.ue();
            Frame *found = nullptr;
            if (what < 2) {
                from += what ? (s32)v + 1 : -(s32)v - 1;
                from = (from + most) % most;
                const s32 wrap = from > (s32)s.number ? from - most : from;
                for (auto &f : frames) if (f->near && f.get() != frame && f->wrap == wrap) found = f.get();
            } else for (auto &f : frames) if (f->far && f->longer == (s32)v) found = f.get();
            if (!found) { good = false; continue; }
            Frame **const t = s.list[l];
            for (u32 k = s.refs[l]; k > n; k--) t[k] = t[k - 1];
            t[n++] = found;
            u32 to = n;
            for (u32 k = n; k <= s.refs[l]; k++) if (t[k] != found) t[to++] = t[k];
        }
    }

    // ---- when it's whole
    void finish() {
        // (what never came is as in the last one)
        const Frame *last = nullptr;
        for (auto &f : frames) if (f.get() != frame && (f->near || f->waits) && f->y.size() == frame->y.size() && (!last || f->serial > last->serial)) last = f.get();
        for (u32 n = 0; n < w * h; n++) if (!mbs[n].slice) {
            memset(&frame->motion[n], 0, sizeof(Motion)), memset(frame->motion[n].ref, -1, sizeof frame->motion[n].ref), mbs[n].kind = Macroblock::PLAIN;
            for (u32 k = 0; k < 16; k++) { u8 *const to = &frame->y[((n / w * 16 + k) * w + n % w) * 16]; last ? memcpy(to, &last->y[to - frame->y.data()], 16) : memset(to, 16, 16); }
            for (u32 k = 0; k < 8; k++) for (auto plane : {&Frame::u, &Frame::v}) { u8 *const to = &(frame->*plane)[((n / w * 8 + k) * w + n % w) * 8]; last ? memcpy(to, &(last->*plane)[to - (frame->*plane).data()], 8) : memset(to, 128, 8); }
        }
        whole_rows = h, rows_on();
        if (helper.joinable()) { std::unique_lock<std::mutex> g(mutex); caught_up.wait(g, [&] { return smoothed == h; }), busy = false; }
        // what's still referred to
        bool reset = false;
        if (s.referred) {
            if (s.idr) frame->near = !forever, frame->far = forever, frame->longer = 0;
            else {
                for (auto &f : frames) if (f->near) f->wrap = f->number > (s32)s.number ? f->number - (1 << seq->frame_bits) : f->number;
                frame->wrap = s.number;
                if (!forget) slide(), frame->near = true;
                else {
                    bool put = false;
                    for (u32 k = 0; k < marked; k++) {
                        const Mark &m = marks[k];
                        const s32 wrap = (s32)s.number - (s32)m.a - 1;
                        const auto drop = [&](s32 longer) { for (auto &f : frames) if (f->far && f->longer == longer && f.get() != frame) f->far = false; };
                        if (m.what == 1) { for (auto &f : frames) if (f->near && f.get() != frame && f->wrap == wrap) f->near = false; }
                        else if (m.what == 2) drop(m.b);
                        else if (m.what == 3) { drop(m.b); for (auto &f : frames) if (f->near && f.get() != frame && f->wrap == wrap) f->near = false, f->far = true, f->longer = m.b; }
                        else if (m.what == 4) { for (auto &f : frames) if (f->far && f->longer >= (s32)m.b) f->far = false; }
                        else if (m.what == 5) { for (auto &f : frames) if (f.get() != frame) f->near = f->far = false; reset = true; }
                        else if (m.what == 6) drop(m.b), frame->far = put = true, frame->longer = m.b;
                    }
                    if (!put) {
                        u32 n = 0;
                        for (auto &f : frames) n += f->near || f->far;
                        if (n >= std::max(seq->refs, 1u)) slide();
                        frame->near = true;
                    }
                }
            }
        }
        if (reset) show(0), frame->number = 0, frame->order = 0, last_top = last_high = last_offset = 0, last_number = 0, last_reset = true;
        else if (s.referred || seq->order_kind) last_number = s.number;
        frame->waits = true;
        frame = nullptr;
        show(seq->reorder);
    }
    // Those that are whole can be smoothed
    void rows_on() {
        while (whole_rows < h && row_has[whole_rows] >= w) whole_rows++;
        if (whole_rows == ready) return;
        if (!helper.joinable()) { for (; ready < whole_rows; ready++) smooth_row(ready); return; }
        { const std::lock_guard<std::mutex> g(mutex); ready = whole_rows, busy = true; }
        moved_on.notify_one();
    }
    void help() {
        std::unique_lock<std::mutex> g(mutex);
        for (;;) {
            moved_on.wait(g, [&] { return over_ || (busy && smoothed < ready); });
            if (over_) return;
            const u32 row = smoothed;
            g.unlock(), smooth_row(row), g.lock();
            if (++smoothed == h) caught_up.notify_one();
        }
    }
    void smooth_row(u32 row) {
        for (u32 n = row * w; n < (row + 1) * w; n++) if (mbs[n].slice) smooth(n);
        if (!target) return;
        // (and out: the last lines are still to change, with the next row)
        const u32 from = row ? 16 * row - 4 : 0, to = 16 * (row + 1) - (row + 1 < h ? 4 : 0);
        for (u32 k = from; k < to; k++) memcpy(target + k * target_pitch, &frame->y[k * 16 * w], 16 * w);
        for (u32 k = from / 2; k < to / 2; k++) {
            const u8 *const a = &frame->u[k * 8 * w], *const b = &frame->v[k * 8 * w];
            u8 *const o = target + (16 * h + k) * target_pitch;
#ifdef __aarch64__
            for (u32 n = 0; n < 8 * w; n += 8) vst2_u8(o + 2 * n, uint8x8x2_t{{vld1_u8(a + n), vld1_u8(b + n)}});
#else
            for (u32 n = 0; n < 8 * w; n++) o[2 * n] = a[n], o[2 * n + 1] = b[n];
#endif
        }
    }

    // ---- the macroblocks
    void macroblocks() {
        slice_number++, edges.push_back({s.filter, s.a, s.b});
        at = s.first, qp = s.qp, last_delta = 0;
        if (s.kind == 1) direct_scales();
        if (set->arithmetic) {
            while (in.at & 7) in.at++;
            c.start(text.data() + in.at / 8, text.data() + in.end / 8), c.contexts(s.arithmetic_kind, s.qp);
            for (; at < w * h; at++) {
                enter();
                bool skip = false;
                if (s.kind != 2) {
                    const u32 k = (left >= 0 && !mbs[left].skipped) + (up >= 0 && !mbs[up].skipped);
                    skip = c.get((s.kind ? 24 : 11) + k);
                }
                if (skip) skipped(); else if (!macroblock()) { good = false; return; }
                leave();
                if (c.over()) return;
                if (c.p > c.end + 16) { good = false; return; }
            }
        } else {
            for (; at < w * h; at++) {
                if (s.kind != 2) {
                    for (u32 n = in.ue(); n && at < w * h; n--, at++) enter(), skipped(), leave();
                    if (at >= w * h || !in.more()) return;
                }
                enter();
                if (!macroblock() || in.over()) { good = false; return; }
                leave();
                if (!in.more()) return;
            }
        }
    }
    void enter() {
        x = at % w, y = at / w, mb = &mbs[at], mo = &frame->motion[at];
        const auto there = [&](bool in_it, u32 n) { return in_it && mbs[n].slice == slice_number ? (s32)n : -1; };
        left = there(x > 0, at - 1), up = there(y > 0, at - w), up_right = there(y > 0 && x + 1 < w, at - w + 1), up_left = there(y > 0 && x > 0, at - w - 1);
        memset(mb, 0, sizeof *mb), mb->slice = slice_number, memset(mb->mode, 2, 16);
    }
    void leave() {  // its last lines, for those below it; and its row may be whole
        const u32 which = y & 1;
        memcpy(&over[which][0][16 + 16 * x], &frame->y[((16 * y + 15) * w + x) * 16], 16);
        memcpy(&over[which][1][16 + 8 * x], &frame->u[((8 * y + 7) * w + x) * 8], 8), memcpy(&over[which][2][16 + 8 * x], &frame->v[((8 * y + 7) * w + x) * 8], 8);
        if (++row_has[y] == w) rows_on();
    }
    void quantizer() {
        mb->qp = qp;
        for (u32 k = 0; k < 2; k++) mb->qpc[k] = k_chroma_qp[std::clamp(qp + set->chroma[k], 0, 51)];
    }
    void still() {  // not from other pictures
        memset(mo, 0, sizeof *mo), memset(mo->ref, -1, sizeof mo->ref);
    }
    void skipped() {
        mb->kind = Macroblock::INTER, mb->skipped = true, last_delta = 0, quantizer(), surroundings();
        if (s.kind == 0) {
            s16 mv[2]{};
            const s8 *const r = near.ref[0];
            const auto rests = [&](u32 k) { return !r[k] && !near.mv[0][k][0] && !near.mv[0][k][1]; };
            if (r[8] != -2 && r[1] != -2 && !rests(8) && !rests(1)) expect(0, 0, 0, 4, 0, mv);
            put(0, 0, 0, 4, 4, 0, mv), put(1, 0, 0, 4, 4, -1, nullptr);
        } else mb->direct = true, direct(15);
        keep(), predict();
    }
    u32 kind_of_intra(u32 base, bool alone) {
        if (alone) {
            const u32 k = (left >= 0 && mbs[left].kind != Macroblock::FOUR && mbs[left].kind != Macroblock::EIGHT) + (up >= 0 && mbs[up].kind != Macroblock::FOUR && mbs[up].kind != Macroblock::EIGHT);
            if (!c.get(base + k)) return 0;
            base += 2;
        } else if (!c.get(base)) return 0;
        if (c.over()) return 25;
        u32 v = 1 + 12 * c.get(base + 1);
        if (c.get(base + 2)) v += 4 + 4 * c.get(base + 2 + alone);
        v += 2 * c.get(base + 3 + alone);
        return v + c.get(base + 3 + 2 * alone);
    }
    bool macroblock() {
        // what it is
        u32 kind;
        if (!set->arithmetic) kind = in.ue();
        else if (s.kind == 2) kind = kind_of_intra(3, true);
        else if (s.kind == 0) {
            if (c.get(14)) kind = 5 + kind_of_intra(17, false);
            else if (!c.get(15)) kind = 3 * c.get(16);
            else kind = 2 - c.get(17);
        } else {
            const u32 k = (left >= 0 && !mbs[left].direct) + (up >= 0 && !mbs[up].direct);
            if (!c.get(27 + k)) kind = 0;
            else if (!c.get(30)) kind = 1 + c.get(32);
            else {
                u32 v = c.get(31) << 3;
                v |= c.get(32) << 2, v |= c.get(32) << 1, v |= c.get(32);
                if (v < 8) kind = v + 3;
                else if (v == 13) kind = 23 + kind_of_intra(32, false);
                else if (v == 14) kind = 11;
                else if (v == 15) kind = 22;
                else kind = (v << 1 | c.get(32)) - 4;
            }
        }
        const u32 inter = s.kind == 2 ? 0 : s.kind ? 23 : 5;
        const bool intra = kind >= inter;
        if (intra) kind -= inter;
        if (intra && kind > 25) return false;
        if (intra && kind == 25) return plain();
        bool may_big = set->big;
        u32 mode16 = 0;
        if (intra) {
            still();
            if (!kind) {
                if (set->big && (set->arithmetic ? c.get(399 + (left >= 0 && mbs[left].big) + (up >= 0 && mbs[up].big)) : in.one())) mb->big = true;
                mb->kind = mb->big ? Macroblock::EIGHT : Macroblock::FOUR;
                modes(), may_big = false;
            } else mb->kind = Macroblock::SIXTEEN, mode16 = (kind - 1) & 3, mb->cbp = (kind - 1) / 4 % 3 << 4 | (kind >= 13 ? 15 : 0);
            u32 v;
            if (set->arithmetic) {
                const u32 k = (left >= 0 && mbs[left].chroma_mode) + (up >= 0 && mbs[up].chroma_mode);
                v = !c.get(64 + k) ? 0 : !c.get(67) ? 1 : !c.get(67) ? 2 : 3;
            } else v = in.ue();
            if (v > 3) return false;
            mb->chroma_mode = v;
        } else {
            mb->kind = Macroblock::INTER;
            if (!motion(kind, may_big)) return false;
        }
        if (mb->kind != Macroblock::SIXTEEN) {
            if (set->arithmetic) mb->cbp = pattern();
            else { const u32 v = in.ue(); if (v > 47) return false; mb->cbp = k_pattern[!intra][v]; }
            if (mb->cbp & 15 && may_big) mb->big = set->arithmetic ? c.get(399 + (left >= 0 && mbs[left].big) + (up >= 0 && mbs[up].big)) : in.one();
        }
        if (mb->cbp || mb->kind == Macroblock::SIXTEEN) {
            s32 d;
            if (set->arithmetic) {
                u32 n = 0;
                for (u32 k = last_delta != 0; n < 104 && c.get(60 + k); n++) k = 2 + (k >> 1);
                d = n & 1 ? (s32)(n + 1) >> 1 : -(s32)(n + 1) / 2;
            } else d = in.se();
            last_delta = d, qp = (qp + d + 104) % 52;
        } else last_delta = 0;
        quantizer();
        if (mb->cbp || mb->kind == Macroblock::SIXTEEN) if (!residual()) return false;
        // and what it looks like
        if (!intra) predict();
        rebuild(mode16);
        return true;
    }
    bool plain() {
        still(), mb->kind = Macroblock::PLAIN, mb->cbp = 47, mb->dc = 7, memset(mb->count, 16, 24), last_delta = 0;
        const u8 *p;
        if (set->arithmetic) p = c.rest(); else { while (in.at & 7) in.at++; p = text.data() + in.at / 8; }
        if (p + 384 > text.data() + in.end / 8) return false;
        for (u32 k = 0; k < 16; k++, p += 16) memcpy(&frame->y[((16 * y + k) * w + x) * 16], p, 16);
        for (auto plane : {&Frame::u, &Frame::v}) for (u32 k = 0; k < 8; k++, p += 8) memcpy(&(frame->*plane)[((8 * y + k) * w + x) * 8], p, 8);
        if (set->arithmetic) c.start(p, text.data() + in.end / 8); else in.at = 8 * (p - text.data());
        const s32 was = qp;  // (its own is 0, for the deblocking)
        qp = 0, quantizer(), qp = was;
        return true;
    }
    void modes() {  // how each block is predicted: as one of those before it, or told
        const u32 step = mb->big ? 2 : 1;
        const auto other = [&](s32 n, u32 b) -> s32 { return n < 0 || (set->intra_only && !mbs[n].intra()) ? -1 : mbs[n].kind <= Macroblock::EIGHT ? mbs[n].mode[b] : 2; };
        for (u32 k = 0; k < 16; k += step * step) {
            const u32 b = k_block[k], bx = b & 3, by = b >> 2;
            const s32 a = bx ? mb->mode[b - 1] : other(left, b + 3), t = by ? mb->mode[b - 4] : other(up, b + 12);
            s32 v = a < 0 || t < 0 ? 2 : std::min(a, t);
            if (set->arithmetic) {
                if (!c.get(68)) { u32 r = c.get(69); r |= c.get(69) << 1, r |= c.get(69) << 2; v = (s32)r + ((s32)r >= v); }
            } else if (!in.one()) { const s32 r = in.get(3); v = r + (r >= v); }
            for (u32 j = 0; j < step; j++) for (u32 i = 0; i < step; i++) mb->mode[b + 4 * j + i] = v;
        }
    }
    u32 pattern() {
        u32 v = 0;
        for (u32 k = 0; k < 4; k++) {
            const u32 a = k & 1 ? !(v >> (k - 1) & 1) : left >= 0 && !(mbs[left].cbp >> (k + 1) & 1), b = k & 2 ? !(v >> (k - 2) & 1) : up >= 0 && !(mbs[up].cbp >> (k + 2) & 1);
            v |= c.get(73 + a + 2 * b) << k;
        }
        const u32 a = left >= 0 ? mbs[left].cbp >> 4 : 0, b = up >= 0 ? mbs[up].cbp >> 4 : 0;
        if (c.get(77 + (a > 0) + 2 * (b > 0))) v |= 16 << c.get(81 + (a == 2) + 2 * (b == 2));
        return v;
    }

    // ---- where it moves from
    void surroundings() {
        memset(&near, 0, sizeof near), memset(near.ref, -2, sizeof near.ref);
        const auto take = [&](s32 n, u32 b, u32 to) {
            if (n < 0) return;
            const Motion &m = frame->motion[n];
            for (u32 l = 0; l < 2; l++) near.ref[l][to] = m.ref[l][k_quarter[b]], memcpy(near.mv[l][to], m.mv[l][b], 4), memcpy(near.mvd[l][to], mbs[n].mvd[l][b], 2);
        };
        take(up_left, 15, 0), take(up_right, 12, 5);
        for (u32 k = 0; k < 4; k++) take(up, 12 + k, 1 + k), take(left, 4 * k + 3, 8 + 8 * k);
    }
    void put(u32 l, u32 bx, u32 by, u32 bw, u32 bh, s32 ref, const s16 *mv, const u8 *mvd = nullptr) {
        for (u32 j = by; j < by + bh; j++) for (u32 i = bx; i < bx + bw; i++) {
            const u32 k = 9 + i + 8 * j;
            near.ref[l][k] = ref;
            if (mv) memcpy(near.mv[l][k], mv, 4); else memset(near.mv[l][k], 0, 4);
            if (mvd) memcpy(near.mvd[l][k], mvd, 2); else memset(near.mvd[l][k], 0, 2);
        }
    }
    // from those around it. shape: 1: half of it, one above the other; 2: beside it
    void expect(u32 l, u32 bx, u32 by, u32 bw, s32 ref, s16 *to, u32 shape = 0) const {
        const u32 k = 9 + bx + 8 * by, a = k - 1, b = k - 8;
        u32 d = b + bw;
        const s8 *const r = near.ref[l];
        const auto *const m = near.mv[l];
        if (r[d] == -2) d = b - 1;
        const auto as = [&](u32 n) { to[0] = m[n][0], to[1] = m[n][1]; };
        if (shape == 1) { if (!by && r[b] == ref) return as(b); if (by && r[a] == ref) return as(a); }
        if (shape == 2) { if (!bx && r[a] == ref) return as(a); if (bx && r[d] == ref) return as(d); }
        const u32 same = (r[a] == ref) + (r[b] == ref) + (r[d] == ref);
        if (same == 1) return as(r[a] == ref ? a : r[b] == ref ? b : d);
        if (r[b] == -2 && r[d] == -2 && r[a] != -2) return as(a);
        for (u32 n = 0; n < 2; n++) to[n] = mid(m[a][n], m[b][n], m[d][n]);
    }
    s32 difference(u32 l, u32 k, u32 which) {
        if (!set->arithmetic) return in.se();
        const u32 base = which ? 47 : 40, sum = near.mvd[l][k - 1][which] + near.mvd[l][k - 8][which];
        if (!c.get(base + (sum > 2) + (sum > 32))) return 0;
        s32 v = 1;
        for (u32 n = 3; v < 9 && c.get(base + n); v++) n += v < 4;
        if (v >= 9) {
            u32 n = 3;
            for (; n < 24 && c.even(); n++) v += 1 << n;
            while (n--) v += c.even() << n;
        }
        return c.even() ? -v : v;
    }
    void told(u32 l, u32 bx, u32 by, u32 bw, u32 bh, s32 ref, u32 shape = 0) {
        s16 mv[2];
        expect(l, bx, by, bw, ref, mv, shape);
        const u32 k = 9 + bx + 8 * by;
        const s32 dx = difference(l, k, 0), dy = difference(l, k, 1);
        const u8 mvd[2] = {(u8)std::min(std::abs(dx), 100), (u8)std::min(std::abs(dy), 100)};
        mv[0] += dx, mv[1] += dy;
        put(l, bx, by, bw, bh, ref, mv, mvd);
    }
    u32 parts = 0;  // (the sizes of the four quarters' parts, two bits each: 8x8, 8x4, 4x8, 4x4; whole: one of 16x16)
    bool whole = false;
    bool motion(u32 kind, bool &may_big) {
        surroundings(), parts = 0, whole = false;
        u32 using_[4];  // the lists each quarter uses: 1, 2 or both; 0: it's direct
        u32 shape = 0, sub[4]{};
        if (s.kind && !kind) { mb->direct = true, may_big &= seq->inferred, direct(15), keep(); return true; }
        const bool quarters = kind == (s.kind ? 22 : 3) || (!s.kind && kind == 4);
        if (quarters) {
            u32 directs = 0;
            for (u32 k = 0; k < 4; k++) {
                u32 v;
                if (!set->arithmetic) v = in.ue();
                else if (!s.kind) v = c.get(21) ? 0 : !c.get(22) ? 1 : c.get(23) ? 2 : 3;
                else if (!c.get(36)) v = 0;
                else if (!c.get(37)) v = 1 + c.get(39);
                else {
                    v = 3;
                    if (c.get(38)) { if (c.get(39)) v = 11 + c.get(39); else v = 7; }
                    if (v < 11) v += 2 * c.get(39), v += c.get(39);
                }
                if (v > (s.kind ? 12u : 3u)) return false;
                using_[k] = s.kind ? k_sub_lists[v] : 1, sub[k] = s.kind ? k_sub_parts[v] : v;
                if (!using_[k]) directs |= 1 << k, may_big &= seq->inferred; else may_big &= !sub[k];
            }
            if (directs) direct(directs, true);
        } else if (!s.kind) shape = kind, using_[0] = using_[1] = using_[2] = using_[3] = 1;
        else if (kind < 4) using_[0] = using_[1] = using_[2] = using_[3] = kind;
        else {
            shape = kind & 1 ? 2 : 1;
            const u8 *const two = k_two[(kind - 4) / 2];
            for (u32 k = 0; k < 4; k++) using_[k] = two[shape == 1 ? k >> 1 : k & 1];
        }
        whole = !quarters && !shape;
        // the references
        s8 ref[2][4];
        memset(ref, -1, sizeof ref);
        for (u32 l = 0; l < 1 + s.kind; l++) for (u32 k = 0; k < 4; k++) {
            if (!(using_[k] >> l & 1)) continue;
            if (const s32 as = quarters ? -1 : !shape ? (k ? 0 : -1) : shape == 1 ? (k & 1 ? (s32)k - 1 : -1) : k & 2 ? (s32)k - 2 : -1; as >= 0) {
                ref[l][k] = ref[l][as], mb->above_zero[l] |= (ref[l][k] > 0) << k;
                continue;
            }
            u32 v = 0;
            if (s.refs[l] > 1 && !(quarters && !s.kind && kind == 4)) {
                if (!set->arithmetic) v = s.refs[l] == 2 ? !in.one() : in.ue();
                else {
                    const u32 a = k & 1 ? mb->above_zero[l] >> (k - 1) & 1 : left >= 0 && mbs[left].above_zero[l] >> (k + 1) & 1, b = k & 2 ? mb->above_zero[l] >> (k - 2) & 1 : up >= 0 && mbs[up].above_zero[l] >> (k + 2) & 1;
                    for (u32 n = a + 2 * b; v < 32 && c.get(54 + n); v++) n = (n >> 2) + 4;
                }
            }
            if (v >= s.refs[l]) return false;
            ref[l][k] = v, mb->above_zero[l] |= (v > 0) << k;
        }
        // and how far
        for (u32 l = 0; l < 2; l++) {
            if (l > s.kind) { put(l, 0, 0, 4, 4, -1, nullptr); continue; }
            if (!quarters) {
                const u32 n = shape ? 2 : 1, bw = shape == 2 ? 2 : 4, bh = shape == 1 ? 2 : 4;
                for (u32 k = 0; k < n; k++) {
                    const u32 bx = shape == 2 ? 2 * k : 0, by = shape == 1 ? 2 * k : 0, q = (by & 2) + bx / 2;
                    if (ref[l][q] >= 0) told(l, bx, by, bw, bh, ref[l][q], shape); else put(l, bx, by, bw, bh, -1, nullptr);
                }
                continue;
            }
            for (u32 k = 0; k < 4; k++) {
                const u32 bx = 2 * (k & 1), by = k & 2;
                if (!using_[k]) { for (u32 j = 0; j < 4; j++) { const u32 b = by * 4 + bx + (j >> 1) * 4 + (j & 1); put(l, bx + (j & 1), by + (j >> 1), 1, 1, dir_ref[l][k], dir_mv[l][b]); } }
                else if (ref[l][k] < 0) put(l, bx, by, 2, 2, -1, nullptr);
                else {
                    const u32 pw = sub[k] >= 2 ? 1 : 2, ph = sub[k] & 1 ? 1 : 2;
                    for (u32 j = 0; j < 2; j += ph) for (u32 i = 0; i < 2; i += pw) told(l, bx + i, by + j, pw, ph, ref[l][k]);
                }
            }
        }
        for (u32 k = 0; k < 4; k++) parts |= (using_[k] ? sub[k] : seq->inferred ? 0 : 3) << 2 * k;
        keep();
        return true;
    }
    void keep() {
        mb->one = whole || (s.kind == 0 && mb->skipped);
        for (u32 l = 0; l < 2; l++) {
            for (u32 j = 0; j < 4; j++) memcpy(mo->mv[l][4 * j], near.mv[l][9 + 8 * j], 16), memcpy(mb->mvd[l][4 * j], near.mvd[l][9 + 8 * j], 8);
            for (u32 k = 0; k < 4; k++) {
                const s8 r = near.ref[l][9 + 2 * (k & 1) + 8 * (k & 2)];
                mo->ref[l][k] = r, mo->pic[l][k] = r >= 0 && s.list[l][r] ? s.list[l][r]->serial : 0;
            }
        }
    }

    // ---- what isn't told: from the blocks around, or from the picture that comes after
    s8 dir_ref[2][4];
    s16 dir_mv[2][16][2];
    s32 scale_of[32], weight_of[32][32];
    static s32 scaled(s32 now_, const Frame &a, const Frame &b) {  // how far between those two it is, of 256; out of reach: 0x10000
        const s32 td = std::clamp(b.order - a.order, -128, 127), tb = std::clamp(now_ - a.order, -128, 127);
        if (!td || a.far) return 0x10000;
        const s32 tx = (16384 + std::abs(td / 2)) / td;
        return std::clamp((tb * tx + 32) >> 6, -1024, 1023);
    }
    void direct_scales() {
        for (u32 k = 0; k < s.refs[0]; k++) {
            scale_of[k] = s.list[0][k] && s.list[1][0] ? scaled(frame->order, *s.list[0][k], *s.list[1][0]) : 0x10000;
            for (u32 n = 0; n < s.refs[1]; n++) {
                weight_of[k][n] = 32;
                if (!s.list[0][k] || !s.list[1][n] || s.list[1][n]->far) continue;
                if (const s32 v = scaled(frame->order, *s.list[0][k], *s.list[1][n]); v != 0x10000 && v >> 2 >= -64 && v >> 2 <= 128) weight_of[k][n] = v >> 2;
            }
        }
    }
    void direct(u32 which, bool later = false) {
        const Frame *const next = s.list[1][0];
        static const Motion k_none = [] { Motion m{}; memset(m.ref, -1, sizeof m.ref); return m; }();
        const Motion &col = next && !next->motion.empty() ? next->motion[at] : k_none;
        s32 ref[2] = {-1, -1};
        s16 mv[2][2]{};
        const auto corner = [&](u32 k, u32 j) { return seq->inferred ? (u32)k_corner[k] : 4 * ((k & 2) + (j >> 1)) + 2 * (k & 1) + (j & 1); };
        if (s.spatial) {
            for (u32 l = 0; l < 2; l++) {
                const s8 *const r = near.ref[l];
                const s32 a = r[8], b = r[1], d = r[5] == -2 ? r[0] : r[5];
                const auto least = [](s32 p, s32 q) { return p >= 0 && q >= 0 ? std::min(p, q) : std::max(p, q); };
                ref[l] = std::max(least(a, least(b, d)), -1);
                if (ref[l] >= 0) expect(l, 0, 0, 4, ref[l], mv[l]);
            }
            const bool none = ref[0] < 0 && ref[1] < 0;
            if (none) ref[0] = ref[1] = 0;
            bool same = true;
            for (u32 k = 0; k < 4; k++) if (which >> k & 1) for (u32 j = 0; j < 4; j++) {
                const u32 b = 4 * ((k & 2) + (j >> 1)) + 2 * (k & 1) + (j & 1), from = corner(k, j);
                const u32 cl = col.ref[0][k] >= 0 ? 0 : 1;
                const s16 *const m = col.mv[cl][from];
                const bool still_ = next && !next->far && col.ref[cl][k] == 0 && m[0] >= -1 && m[0] <= 1 && m[1] >= -1 && m[1] <= 1;
                for (u32 l = 0; l < 2; l++) {
                    dir_ref[l][k] = ref[l];
                    const bool zero = none || ref[l] < 0 || (!ref[l] && still_);
                    dir_mv[l][b][0] = zero ? 0 : mv[l][0], dir_mv[l][b][1] = zero ? 0 : mv[l][1];
                }
                same &= !memcmp(dir_mv[0][b], dir_mv[0][0], 4) && !memcmp(dir_mv[1][b], dir_mv[1][0], 4);
            }
            whole = same && which == 15;
        } else {
            for (u32 k = 0; k < 4; k++) if (which >> k & 1) {
                const u32 cl = col.ref[0][k] >= 0 ? 0 : 1;
                s32 r = 0;
                if (col.ref[cl][k] >= 0) for (u32 n = 0; n < s.refs[0]; n++) if (s.list[0][n] && s.list[0][n]->serial == col.pic[cl][k]) { r = n; break; }
                dir_ref[0][k] = r, dir_ref[1][k] = 0;
                for (u32 j = 0; j < 4; j++) {
                    const u32 b = 4 * ((k & 2) + (j >> 1)) + 2 * (k & 1) + (j & 1), from = corner(k, j);
                    const s16 none[2]{}, *const m = col.ref[cl][k] >= 0 ? col.mv[cl][from] : none;
                    for (u32 n = 0; n < 2; n++) {
                        if (scale_of[r] == 0x10000) dir_mv[0][b][n] = m[n], dir_mv[1][b][n] = 0;
                        else dir_mv[0][b][n] = (scale_of[r] * m[n] + 128) >> 8, dir_mv[1][b][n] = dir_mv[0][b][n] - m[n];
                    }
                }
            }
            whole = false;
        }
        if (later) return;
        parts = seq->inferred ? 0 : 255;
        for (u32 l = 0; l < 2; l++) for (u32 k = 0; k < 4; k++) for (u32 j = 0; j < 4; j++) put(l, 2 * (k & 1) + (j & 1), (k & 2) + (j >> 1), 1, 1, dir_ref[l][k], dir_mv[l][4 * ((k & 2) + (j >> 1)) + 2 * (k & 1) + (j & 1)]);
    }

    // ---- the picture it moves from
    void predict() {
        if (whole || (s.kind == 0 && mb->skipped)) return piece(0, 0, 4, 4);
        for (u32 k = 0; k < 4; k++) {
            const u32 bx = 2 * (k & 1), by = k & 2, how = parts >> 2 * k & 3, pw = how >= 2 ? 1 : 2, ph = how & 1 ? 1 : 2;
            for (u32 j = 0; j < 2; j += ph) for (u32 i = 0; i < 2; i += pw) piece(bx + i, by + j, pw, ph);
        }
    }
    void piece(u32 bx, u32 by, u32 bw, u32 bh) {
        const u32 b = 4 * by + bx, q = k_quarter[b], pw = 4 * bw, ph = 4 * bh;
        const s32 r[2] = {mo->ref[0][q], mo->ref[1][q]};
        u8 *const to[3] = {&frame->y[((16 * y + 4 * by) * w + x) * 16 + 4 * bx], &frame->u[((8 * y + 2 * by) * w + x) * 8 + 2 * bx], &frame->v[((8 * y + 2 * by) * w + x) * 8 + 2 * bx]};
        alignas(16) u8 other[3][256];
        const u32 step[3] = {16 * w, 8 * w, 8 * w};
        u32 n = 0;
        for (u32 l = 0; l < 2; l++) {
            if (r[l] < 0) continue;
            const Frame *const f = s.list[l][r[l]];
            u8 *d[3];
            u32 ds[3];
            for (u32 k = 0; k < 3; k++) d[k] = n ? other[k] : to[k], ds[k] = n ? 16 : step[k];
            if (!f || f->y.size() != frame->y.size()) { for (u32 k = 0; k < 3; k++) for (u32 j = 0; j < ph >> (k > 0); j++) memset(d[k] + j * ds[k], 128, pw >> (k > 0)); }
            else {
                const s32 mx = mo->mv[l][b][0], my = mo->mv[l][b][1];
                lights(d[0], ds[0], f->y.data(), 4 * (16 * x + 4 * bx) + mx, 4 * (16 * y + 4 * by) + my, pw, ph);
                colours(d[1], ds[1], f->u.data(), 8 * (8 * x + 2 * bx) + mx, 8 * (8 * y + 2 * by) + my, pw / 2, ph / 2);
                colours(d[2], ds[2], f->v.data(), 8 * (8 * x + 2 * bx) + mx, 8 * (8 * y + 2 * by) + my, pw / 2, ph / 2);
            }
            n++;
        }
        const bool told_ = s.kind ? set->weighted_both == 1 : set->weighted;
        for (u32 k = 0; k < 3; k++) {
            const u32 kw = pw >> (k > 0), kh = ph >> (k > 0);
            u8 *d = to[k];
            const u8 *o = other[k];
            if (n == 1) {
                const u32 l = r[0] < 0;
                if (!told_ || !s.weighted[l][r[l]]) continue;
                const auto [v, off] = s.weight[l][r[l]][k];
                const s32 log = s.log2[k > 0], half = log ? 1 << (log - 1) : 0;
                for (u32 j = 0; j < kh; j++, d += step[k]) for (u32 i = 0; i < kw; i++) d[i] = clip(((d[i] * v + half) >> log) + off);
                continue;
            }
            s32 v0 = 32, v1 = 32, log = 5, off = 0;
            if (told_) {
                if (!s.weighted[0][r[0]] && !s.weighted[1][r[1]]) { average(d, step[k], o, kw, kh); continue; }
                const auto a = s.weight[0][r[0]][k], c_ = s.weight[1][r[1]][k];
                v0 = a.w, v1 = c_.w, log = s.log2[k > 0], off = (a.o + c_.o + 1) >> 1;
            } else if (set->weighted_both == 2) v1 = weight_of[r[0]][r[1]], v0 = 64 - v1;
            if (v0 == 32 && v1 == 32 && log == 5 && !off) { average(d, step[k], o, kw, kh); continue; }
            for (u32 j = 0; j < kh; j++, d += step[k], o += 16) for (u32 i = 0; i < kw; i++) d[i] = clip(((d[i] * v0 + o[i] * v1 + (1 << log)) >> (log + 1)) + off);
        }
    }
    static void average(u8 *d, u32 step, const u8 *o, u32 pw, u32 ph) {
#ifdef __aarch64__
        if (pw == 16) neon::mix<16>(d, step, d, step, o, 16, ph); else if (pw == 8) neon::mix<8>(d, step, d, step, o, 16, ph); else if (pw == 4) neon::mix<4>(d, step, d, step, o, 16, ph); else neon::mix<2>(d, step, d, step, o, 16, ph);
        return;
#endif
        const auto rows = [&](auto n) { for (u32 j = 0; j < ph; j++, d += step, o += 16) for (u32 i = 0; i < n; i++) d[i] = (d[i] + o[i] + 1) >> 1; };
        if (pw == 16) rows(std::integral_constant<u32, 16>()); else if (pw == 8) rows(std::integral_constant<u32, 8>()); else rows(pw);
    }
    // Between the points: the six around each
    void lights(u8 *d, u32 ds, const u8 *from, s32 px, s32 py, u32 pw, u32 ph) const {
        const s32 fx = px & 3, fy = py & 3, ix = px >> 2, iy = py >> 2, pitch = 16 * w, tall = 16 * h;
        const u8 *p = from + iy * pitch + ix;
        s32 step = pitch;
        u8 edge[21 * 32];
        if (ix < 2 || iy < 2 || ix + (s32)pw + 3 > pitch || iy + (s32)ph + 3 > tall) {  // (what's out of it is as its edge)
            for (s32 j = 0; j < (s32)ph + 5; j++) {
                const u8 *const row = from + std::clamp(iy - 2 + j, 0, tall - 1) * pitch;
                for (s32 i = 0; i < (s32)pw + 5; i++) edge[32 * j + i] = row[std::clamp(ix - 2 + i, 0, pitch - 1)];
            }
            p = edge + 2 * 32 + 2, step = 32;
        }
        if (pw == 16) lights_<16>(d, ds, p, step, fx, fy, ph); else if (pw == 8) lights_<8>(d, ds, p, step, fx, fy, ph); else lights_<4>(d, ds, p, step, fx, fy, ph);
    }
    static s32 six(s32 a, s32 b, s32 c_, s32 d, s32 e, s32 f) { return a - 5 * b + 20 * c_ + 20 * d - 5 * e + f; }
    template <s32 W> static void lights_(u8 *__restrict d, u32 ds, const u8 *__restrict p, s32 step, s32 fx, s32 fy, u32 ph) {
        alignas(16) u8 a[16 * 16], b[16 * 16];
#ifdef __aarch64__
        const auto across = [&](u8 *to, u32 ts, const u8 *q) { neon::across<W>(to, ts, q, step, ph); };
        const auto down = [&](u8 *to, u32 ts, const u8 *q) { neon::down<W>(to, ts, q, step, ph); };
        const auto both = [&](u8 *to, u32 ts) { neon::both<W>(to, ts, p, step, ph); };
        const auto mix = [&](const u8 *m, u32 ms, const u8 *n) { neon::mix<W>(d, ds, m, ms, n, 16, ph); };
#else
        const auto across = [&](u8 *__restrict to, u32 ts, const u8 *__restrict q) {
            for (u32 j = 0; j < ph; j++, to += ts, q += step) for (s32 i = 0; i < W; i++) to[i] = clip8((s16)(q[i - 2] - 5 * q[i - 1] + 20 * q[i] + 20 * q[i + 1] - 5 * q[i + 2] + q[i + 3] + 16) >> 5);
        };
        const auto down = [&](u8 *__restrict to, u32 ts, const u8 *__restrict q) {
            for (u32 j = 0; j < ph; j++, to += ts, q += step) for (s32 i = 0; i < W; i++) to[i] = clip8((s16)(q[i - 2 * step] - 5 * q[i - step] + 20 * q[i] + 20 * q[i + step] - 5 * q[i + 2 * step] + q[i + 3 * step] + 16) >> 5);
        };
        const auto both = [&](u8 *__restrict to, u32 ts) {
            alignas(16) s16 t[21 * 16];
            const u8 *q = p - 2 * step;
            for (u32 j = 0; j < ph + 5; j++, q += step) for (s32 i = 0; i < W; i++) t[16 * j + i] = q[i - 2] - 5 * q[i - 1] + 20 * q[i] + 20 * q[i + 1] - 5 * q[i + 2] + q[i + 3];
            const s16 *r = t + 32;
            for (u32 j = 0; j < ph; j++, to += ts, r += 16) for (s32 i = 0; i < W; i++) to[i] = clip8((six(r[i - 32], r[i - 16], r[i], r[i + 16], r[i + 32], r[i + 48]) + 512) >> 10);
        };
        const auto mix = [&](const u8 *__restrict m, u32 ms, const u8 *__restrict n) { for (u32 j = 0; j < ph; j++, d += ds, m += ms, n += 16) for (s32 i = 0; i < W; i++) d[i] = (m[i] + n[i] + 1) >> 1; };
#endif
        if (!fx && !fy) { for (u32 j = 0; j < ph; j++) memcpy(d + j * ds, p + (s32)j * step, W); return; }
        if (!fy) { if (fx == 2) return across(d, ds, p); across(a, 16, p); return mix(p + (fx == 3), step, a); }
        if (!fx) { if (fy == 2) return down(d, ds, p); down(a, 16, p); return mix(p + (fy == 3 ? step : 0), step, a); }
        if (fx == 2 && fy == 2) return both(d, ds);
        if (fx == 2) { both(a, 16), across(b, 16, p + (fy == 3 ? step : 0)); return mix(a, 16, b); }
        if (fy == 2) { both(a, 16), down(b, 16, p + (fx == 3)); return mix(a, 16, b); }
        across(a, 16, p + (fy == 3 ? step : 0)), down(b, 16, p + (fx == 3)), mix(a, 16, b);
    }
    static u8 clip8(s32 v) { return v < 0 ? 0 : v > 255 ? 255 : v; }  // (as the compiler makes many at once)
    void colours(u8 *__restrict d, u32 ds, const u8 *from, s32 px, s32 py, u32 pw, u32 ph) const {
        const s32 fx = px & 7, fy = py & 7, ix = px >> 3, iy = py >> 3, pitch = 8 * w, tall = 8 * h;
        const u8 *__restrict p = from + iy * pitch + ix;
        s32 step = pitch;
        u8 edge[9 * 16];
        if (ix < 0 || iy < 0 || ix + (s32)pw + 1 > pitch || iy + (s32)ph + 1 > tall) {
            for (s32 j = 0; j < (s32)ph + 1; j++) {
                const u8 *const row = from + std::clamp(iy + j, 0, tall - 1) * pitch;
                for (s32 i = 0; i < (s32)pw + 1; i++) edge[16 * j + i] = row[std::clamp(ix + i, 0, pitch - 1)];
            }
            p = edge, step = 16;
        }
#ifdef __aarch64__
        if (pw == 8) neon::colours<8>(d, ds, p, step, fx, fy, ph); else if (pw == 4) neon::colours<4>(d, ds, p, step, fx, fy, ph); else neon::colours<2>(d, ds, p, step, fx, fy, ph);
        return;
#endif
        const s32 a = (8 - fx) * (8 - fy), b = fx * (8 - fy), c_ = (8 - fx) * fy, e = fx * fy;
        const auto rows = [&](auto n) { for (u32 j = 0; j < ph; j++, d += ds, p += step) for (u32 i = 0; i < n; i++) d[i] = (a * p[i] + b * p[i + 1] + c_ * p[i + step] + e * p[i + step + 1] + 32) >> 6; };
        if (pw == 8) rows(std::integral_constant<u32, 8>()); else rows(pw);
    }

    // ---- what's left over
    bool residual() {
        const bool intra = mb->intra();
        const u32 lists_ = intra ? 0 : 3;
        const s32 (&f)[16] = set->scale4[lists_][qp % 6];
        if (mb->kind == Macroblock::SIXTEEN) {
            memset(dc16, 0, sizeof dc16);
            s32 t[16]{};
            u32 n;
            if (!block(0, 0, t, 16, n)) return false;
            if (n) for (u32 k = 0; k < 16; k++) dc16[k_zigzag[k]] = t[k];
            mb->dc |= n ? 1 : 0;
        }
        for (u32 q = 0; q < 4; q++) {
            if (!(mb->cbp >> q & 1)) continue;
            if (mb->big && set->arithmetic) {
                const u32 b = k_block[4 * q];
                s32 *const to = coef[4 * q];
                memset(to, 0, 256);
                const u32 n = eight(to, set->scale8[!intra][qp % 6]);
                for (u32 k = 0; k < 4; k++) mb->count[b + (k >> 1) * 4 + (k & 1)] = n;
                continue;
            }
            if (mb->big) memset(coef[4 * q], 0, 256);
            for (u32 k = 4 * q; k < 4 * q + 4; k++) {
                const u32 b = k_block[k];
                s32 t[16]{};
                u32 n;
                const bool rest = mb->kind == Macroblock::SIXTEEN;
                if (!block(rest ? 1 : 2, b, t, rest ? 15 : 16, n)) return false;
                mb->count[b] = n;
                if (!n) continue;
                if (mb->big) {
                    const s32 (&g)[64] = set->scale8[!intra][qp % 6];
                    for (u32 j = 0; j < 16; j++) if (t[j]) { const u32 p = k_zigzag8[4 * j + (k & 3)]; coef[4 * q][p] = scale8(t[j], g[p], qp); }
                } else {
                    memset(coef[k], 0, 64);
                    for (u32 j = 0; j < 15u + !rest; j++) if (t[j]) { const u32 p = k_zigzag[j + rest]; coef[k][p] = scale4(t[j], f[p], qp); }
                }
            }
        }
        if (mb->cbp & 48) for (u32 n = 0; n < 2; n++) {
            u32 got;
            memset(dc_chroma[n], 0, 16);
            if (!block(3, n, dc_chroma[n], 4, got)) return false;
            mb->dc |= got ? 2 << n : 0;
        }
        if (mb->cbp & 32) for (u32 n = 0; n < 2; n++) {
            const s32 (&g)[16] = set->scale4[lists_ + 1 + n][mb->qpc[n] % 6];
            for (u32 k = 0; k < 4; k++) {
                s32 t[16]{};
                u32 got;
                if (!block(4, 16 + 4 * n + k, t, 15, got)) return false;
                mb->count[16 + 4 * n + k] = got;
                if (!got) continue;
                memset(coef[16 + 4 * n + k], 0, 64);
                for (u32 j = 0; j < 15; j++) if (t[j]) { const u32 p = k_zigzag[j + 1]; coef[16 + 4 * n + k][p] = scale4(t[j], g[p], mb->qpc[n]); }
            }
        }
        return true;
    }
    static s32 scale4(s32 v, s32 f, s32 q) { q /= 6; return q >= 4 ? v * f << (q - 4) : (v * f + (1 << (3 - q))) >> (4 - q); }
    static s32 scale8(s32 v, s32 f, s32 q) { q /= 6; return q >= 6 ? v * f << (q - 6) : (v * f + (1 << (5 - q))) >> (6 - q); }
    // Those around it: how many they have; -1: it isn't there
    s32 beside(u32 b) const { return b < 16 ? b & 3 ? mb->count[b - 1] : left < 0 ? -1 : mbs[left].count[b + 3] : b & 1 ? mb->count[b - 1] : left < 0 ? -1 : mbs[left].count[b + 1]; }
    s32 above(u32 b) const { return b < 16 ? b >> 2 ? mb->count[b - 4] : up < 0 ? -1 : mbs[up].count[b + 12] : b & 2 ? mb->count[b - 2] : up < 0 ? -1 : mbs[up].count[b + 2]; }
    // kind: 0: the sixteen first ones, 1: a block without its first, 2: a whole one, 3: a colour's four first ones, 4: a colour's block without its first
    bool block(u32 kind, u32 b, s32 *to, u32 most, u32 &n) {
        if (set->arithmetic) {
            const auto was = [&](s32 v) { return v < 0 ? mb->intra() : v > 0; };
            u32 k;
            if (kind == 0 || kind == 3) {
                const u32 bit = kind ? 1 + b : 0;
                k = was(left < 0 ? -1 : mbs[left].dc >> bit & 1) + 2 * was(up < 0 ? -1 : mbs[up].dc >> bit & 1);
            } else k = was(beside(b)) + 2 * was(above(b));
            if (!c.get(85 + 4 * kind + k)) return n = 0, true;
            return n = spread(kind, to, most), true;
        }
        s32 near_ = -1;
        if (kind != 3) {
            const s32 a = beside(b), t = above(b);
            near_ = a < 0 ? std::max(t, 0) : t < 0 ? a : (a + t + 1) >> 1;
        }
        return codes(near_, to, most, n);
    }
    static constexpr u16 k_there[6] = {105, 120, 134, 149, 152, 402}, k_last[6] = {166, 181, 195, 210, 213, 417}, k_size[6] = {227, 237, 247, 257, 266, 426};
    static u32 level(Arithmetic &a, u8 *base, u32 &ones, u32 &more, u32 top) {
        if (!a.get(base[more ? 0 : std::min(4u, 1 + ones)])) return ones++, 1;
        u8 &k = base[5 + std::min(top, more)];
        u32 v = 2;
        while (v < 15 && a.get(k)) v++;
        if (v >= 15) {
            u32 n = 0;
            for (; n < 24 && a.even(); n++) v += 1 << n;
            while (n--) v += a.even() << n;
        }
        return more++, v;
    }
    // (the coder is copied, for the compiler to keep it in registers)
    u32 spread(u32 kind, s32 *to, u32 most) {
        Arithmetic a = c;
        u8 *const there = &c.state[k_there[kind]], *const last = &c.state[k_last[kind]], place[16];
        u32 n = 0, k = 0;
        for (; k < most - 1; k++) if (a.get(there[k])) {
            place[n++] = k;
            if (a.get(last[k])) break;
        }
        if (k == most - 1) place[n++] = k;
        u32 ones = 0, more = 0;
        for (u32 j = n; j-- > 0;) { const s32 v = level(a, &c.state[k_size[kind]], ones, more, kind == 3 ? 3 : 4); to[place[j]] = a.even() ? -v : v; }
        return (Arithmetic &)c = a, n;
    }
    u32 eight(s32 *to, const s32 (&f)[64]) {
        Arithmetic a = c;
        u8 place[64];
        u32 n = 0, k = 0;
        for (; k < 63; k++) if (a.get(c.state[402 + k_there8[k]])) {
            place[n++] = k;
            if (a.get(c.state[417 + k_last8[k]])) break;
        }
        if (k == 63) place[n++] = k;
        u32 ones = 0, more = 0;
        for (u32 j = n; j-- > 0;) { const s32 v = level(a, &c.state[426], ones, more, 4); const u32 p = k_zigzag8[place[j]]; to[p] = scale8(a.even() ? -v : v, f[p], qp); }
        return (Arithmetic &)c = a, n;
    }
    template <class T> static bool pick(Bits &in, const T *lengths, const T *codes_, u32 n, u32 &which) {  // the code that's there
        const u32 v = in.peek(16);
        for (u32 k = 0; k < n; k++) if (lengths[k] && v >> (16 - lengths[k]) == codes_[k]) return in.at += lengths[k], which = k, true;
        return false;
    }
    bool codes(s32 around, s32 *to, u32 most, u32 &n) {
        u32 v, ones;
        if (around < 0) { if (!pick(in, k_first_length, k_first_code, 20, v)) return false; }
        else if (around >= 8) { v = in.get(6); v = v == 3 ? 0 : v + 4; }  // (they're whole numbers: how many less one, and the ones)
        else if (!pick(in, k_token_length[around < 2 ? 0 : around < 4 ? 1 : 2], k_token_code[around < 2 ? 0 : around < 4 ? 1 : 2], 68, v)) return false;
        n = v >> 2, ones = v & 3;
        if (!n) return true;
        if (n > most || ones > n) return false;
        s32 level_[16];
        for (u32 k = 0; k < ones; k++) level_[k] = in.one() ? -1 : 1;
        u32 more = n > 10 && ones < 3;
        for (u32 k = ones; k < n; k++) {
            const u32 head = std::countl_zero(in.word() | 1ull << 30);
            if (head > 25) return false;
            in.at += head + 1;
            u32 size = head == 14 && !more ? 4 : head >= 15 ? head - 3 : more;
            s32 code = (std::min(head, 15u) << more) + (size ? in.get(size) : 0);
            if (head >= 15 && !more) code += 15;
            if (head >= 16) code += (1 << (head - 3)) - 4096;
            if (k == ones && ones < 3) code += 2;
            level_[k] = code & 1 ? (-code - 1) >> 1 : (code + 2) >> 1;
            if (!more) more = 1;
            if (std::abs(level_[k]) > 3 << (more - 1) && more < 6) more++;
        }
        u32 zeros = 0;
        if (n < most) {
            if (around < 0) { if (!pick(in, k_zeros_length_first[n - 1], k_zeros_code_first[n - 1], 4, zeros)) return false; }
            else if (!pick(in, k_zeros_length[n - 1], k_zeros_code[n - 1], 16, zeros)) return false;
        }
        if (zeros + n > most) return false;
        s32 place = zeros + n - 1;
        for (u32 k = 0; k < n; k++) {
            to[place] = level_[k];
            if (k + 1 == n) break;
            u32 run = 0;
            if (zeros && !pick(in, k_run_length[std::min(zeros, 7u) - 1], k_run_code[std::min(zeros, 7u) - 1], 15, run)) return false;
            if (run > zeros) return false;
            zeros -= run, place -= run + 1;
        }
        return true;
    }

    // ---- the picture itself
    bool intra_there(s32 n) const { return n >= 0 && (!set->intra_only || mbs[n].intra()); }
    void rebuild(u32 mode16) {
        const u32 pitch = 16 * w;
        u8 *const to = &frame->y[(16 * y * w + x) * 16];
        const bool a = intra_there(left), t = intra_there(up), d = intra_there(up_left), r = intra_there(up_right);
        const auto &above_ = over[~y & 1];
        const u8 *const line_ = &above_[0][16 + 16 * x];
        if (mb->kind == Macroblock::SIXTEEN) {
            sixteen(to, pitch, line_, mode16, a, t);
            first_ones();
            for (u32 k = 0; k < 16; k++) {
                const u32 b = k_block[k];
                if (!mb->count[b]) memset(coef[k], 0, 64);
                coef[k][0] = dc16[b];
                if (mb->count[b] || dc16[b]) add4(to + 4 * (b >> 2) * pitch + 4 * (b & 3), pitch, coef[k]);
            }
        } else if (mb->big) {
            for (u32 q = 0; q < 4; q++) {
                const u32 bx = q & 1, by = q >> 1;
                u8 *const p = to + 8 * by * pitch + 8 * bx;
                if (mb->intra()) small<8>(p, pitch, by ? p - pitch : line_ + 8 * bx, mb->mode[k_block[4 * q]], bx || a, by || t, bx ? by || t : by ? a : d, q == 0 ? t : q == 1 ? r : q == 2);
                if (mb->cbp >> q & 1) add8(p, pitch, coef[4 * q]);
            }
        } else for (u32 k = 0; k < 16; k++) {
            const u32 b = k_block[k], bx = b & 3, by = b >> 2;
            u8 *const p = to + 4 * by * pitch + 4 * bx;
            if (mb->intra()) small<4>(p, pitch, by ? p - pitch : line_ + 4 * bx, mb->mode[b], bx || a, by || t, bx ? by || t : by ? a : d, !by ? bx < 3 ? t : r : bx < 3 && (k & 1 ? (k & 7) == 1 : true));
            if (mb->count[b]) add4(p, pitch, coef[k]);
        }
        u8 *const planes[2] = {&frame->u[(8 * y * w + x) * 8], &frame->v[(8 * y * w + x) * 8]};
        for (u32 n = 0; n < 2; n++) {
            if (mb->intra()) colour_block(planes[n], pitch / 2, &above_[1 + n][16 + 8 * x], mb->chroma_mode, a, t);
            if (!(mb->cbp & 48)) continue;
            const s32 *const f = dc_chroma[n], q = mb->qpc[n], g = set->scale4[(mb->intra() ? 0 : 3) + 1 + n][q % 6][0];
            const s32 v[4] = {f[0] + f[1] + f[2] + f[3], f[0] - f[1] + f[2] - f[3], f[0] + f[1] - f[2] - f[3], f[0] - f[1] - f[2] + f[3]};
            for (u32 k = 0; k < 4; k++) {
                s32 *const m = coef[16 + 4 * n + k];
                const bool more = mb->count[16 + 4 * n + k];
                if (!more) memset(m, 0, 64);
                m[0] = (v[k] * g << (q / 6)) >> 5;
                if (more || m[0]) add4(planes[n] + 4 * (k >> 1) * (pitch / 2) + 4 * (k & 1), pitch / 2, m);
            }
        }
    }
    void first_ones() {  // the sixteen blocks' first ones, that come apart
        s32 t[16];
        for (u32 k = 0; k < 4; k++) {
            const s32 *const v = dc16 + 4 * k, a = v[0] + v[1], b = v[0] - v[1], c_ = v[2] + v[3], e = v[2] - v[3];
            t[4 * k] = a + c_, t[4 * k + 1] = a - c_, t[4 * k + 2] = b - e, t[4 * k + 3] = b + e;
        }
        const s32 f = set->scale4[0][qp % 6][0];
        for (u32 k = 0; k < 4; k++) {
            const s32 a = t[k] + t[4 + k], b = t[k] - t[4 + k], c_ = t[8 + k] + t[12 + k], e = t[8 + k] - t[12 + k];
            dc16[k] = scale8(a + c_, f, qp), dc16[4 + k] = scale8(a - c_, f, qp), dc16[8 + k] = scale8(b - e, f, qp), dc16[12 + k] = scale8(b + e, f, qp);
        }
    }
    static void add4(u8 *to, u32 pitch, const s32 *v) {
#ifdef __aarch64__
        return neon::add4(to, pitch, v);
#endif
        s32 t[16];
        for (u32 k = 0; k < 4; k++) {
            const s32 a = v[4 * k] + v[4 * k + 2], b = v[4 * k] - v[4 * k + 2], c_ = (v[4 * k + 1] >> 1) - v[4 * k + 3], e = v[4 * k + 1] + (v[4 * k + 3] >> 1);
            t[4 * k] = a + e, t[4 * k + 1] = b + c_, t[4 * k + 2] = b - c_, t[4 * k + 3] = a - e;
        }
        for (u32 k = 0; k < 4; k++) {
            const s32 a = t[k] + t[8 + k], b = t[k] - t[8 + k], c_ = (t[4 + k] >> 1) - t[12 + k], e = t[4 + k] + (t[12 + k] >> 1);
            to[k] = clip(to[k] + ((a + e + 32) >> 6)), to[pitch + k] = clip(to[pitch + k] + ((b + c_ + 32) >> 6));
            to[2 * pitch + k] = clip(to[2 * pitch + k] + ((b - c_ + 32) >> 6)), to[3 * pitch + k] = clip(to[3 * pitch + k] + ((a - e + 32) >> 6));
        }
    }
    static void eight_of(const s32 *v, u32 n, s32 *o) {
        const s32 a0 = v[0] + v[4 * n], a4 = v[0] - v[4 * n], a2 = (v[2 * n] >> 1) - v[6 * n], a6 = v[2 * n] + (v[6 * n] >> 1);
        const s32 b0 = a0 + a6, b2 = a4 + a2, b4 = a4 - a2, b6 = a0 - a6;
        const s32 a1 = -v[3 * n] + v[5 * n] - v[7 * n] - (v[7 * n] >> 1), a3 = v[n] + v[7 * n] - v[3 * n] - (v[3 * n] >> 1), a5 = -v[n] + v[7 * n] + v[5 * n] + (v[5 * n] >> 1), a7 = v[3 * n] + v[5 * n] + v[n] + (v[n] >> 1);
        const s32 b1 = a1 + (a7 >> 2), b7 = a7 - (a1 >> 2), b3 = a3 + (a5 >> 2), b5 = (a3 >> 2) - a5;
        o[0] = b0 + b7, o[1] = b2 + b5, o[2] = b4 + b3, o[3] = b6 + b1, o[4] = b6 - b1, o[5] = b4 - b3, o[6] = b2 - b5, o[7] = b0 - b7;
    }
    static void add8(u8 *to, u32 pitch, const s32 *v) {
#ifdef __aarch64__
        return neon::add8(to, pitch, v);
#endif
        s32 t[64], o[8];
        for (u32 k = 0; k < 8; k++) eight_of(v + 8 * k, 1, t + 8 * k);
        for (u32 k = 0; k < 8; k++) { eight_of(t + k, 8, o); for (u32 j = 0; j < 8; j++) to[j * pitch + k] = clip(to[j * pitch + k] + ((o[j] + 32) >> 6)); }
    }
    // A block of four or eight from the points around it: a, t, d, r: those beside, above, between both, and above to the right are there
    template <s32 N> static void small(u8 *to, u32 pitch, const u8 *up, u32 mode, bool a, bool t, bool d, bool r) {
        u8 e_[3 * N + 2], *const e = e_;  // beside from the last up, the one between, and above from left to right
        const auto beside_ = [&](s32 k) -> u8 & { return e[N - 1 - k]; };
        const auto over = [&](s32 k) -> u8 & { return e[N + 1 + k]; };
        if (a) for (s32 k = 0; k < N; k++) beside_(k) = to[k * (s32)pitch - 1]; else memset(e, 128, N);
        e[N] = d ? up[-1] : 128;
        if (t) memcpy(&over(0), up, N); else memset(&over(0), 128, N);
        if (t && r) memcpy(&over(N), up + N, N); else memset(&over(N), over(N - 1), N);
        if constexpr (N == 8) {  // smoothed first
            u8 f[26];
            memcpy(f, e, 26);
            if (t) {
                over(0) = d ? (f[8] + 2 * f[9] + f[10] + 2) >> 2 : (3 * f[9] + f[10] + 2) >> 2;
                for (u32 k = 10; k < 24; k++) e[k] = (f[k - 1] + 2 * f[k] + f[k + 1] + 2) >> 2;
                e[24] = (f[23] + 3 * f[24] + 2) >> 2;
            }
            if (d) e[8] = a && t ? (f[7] + 2 * f[8] + f[9] + 2) >> 2 : a ? (3 * f[8] + f[7] + 2) >> 2 : t ? (3 * f[8] + f[9] + 2) >> 2 : f[8];
            if (a) {
                e[7] = d ? (f[8] + 2 * f[7] + f[6] + 2) >> 2 : (3 * f[7] + f[6] + 2) >> 2;
                for (u32 k = 1; k < 7; k++) e[k] = (f[k - 1] + 2 * f[k] + f[k + 1] + 2) >> 2;
                e[0] = (f[1] + 3 * f[0] + 2) >> 2;
            }
        }
        const auto three = [&](s32 k) -> u8 { return (e[k - 1] + 2 * e[k] + e[k + 1] + 2) >> 2; };  // around that one
        const auto two = [&](s32 k) -> u8 { return (e[k] + e[k + 1] + 1) >> 1; };                    // it and the next
        const auto each = [&](auto f) { for (s32 j = 0; j < N; j++) for (s32 i = 0; i < N; i++) to[j * (s32)pitch + i] = f(i, j); };
        switch (mode) {
            case 0: return each([&](s32 i, s32) { return over(i); });
            case 1: return each([&](s32, s32 j) { return beside_(j); });
            case 2: {
                u32 sum = 0;
                if (t) for (s32 k = 0; k < N; k++) sum += over(k);
                if (a) for (s32 k = 0; k < N; k++) sum += beside_(k);
                const u8 v = a && t ? (sum + N) / (2 * N) : a || t ? (sum + N / 2) / N : 128;
                return each([&](s32, s32) { return v; });
            }
            case 3: return each([&](s32 i, s32 j) -> u8 { return i + j == 2 * N - 2 ? (over(2 * N - 2) + 3 * over(2 * N - 1) + 2) >> 2 : three(N + 2 + i + j); });
            case 4: return each([&](s32 i, s32 j) { return three(N + i - j); });
            case 5: return each([&](s32 i, s32 j) { const s32 z = 2 * i - j; return z < -1 ? three(N - 1 - (j - 2 * i - 2)) : z & 1 ? three(N + i - (j >> 1)) : two(N + i - (j >> 1)); });
            case 6: return each([&](s32 i, s32 j) { const s32 z = 2 * j - i, k = j - (i >> 1); return z < -1 ? three(N + 1 + i - 2 * j - 2) : z & 1 ? three(N - k) : two(N - 1 - k); });
            case 7: return each([&](s32 i, s32 j) { return j & 1 ? three(N + 2 + i + (j >> 1)) : two(N + 1 + i + (j >> 1)); });
            default: return each([&](s32 i, s32 j) -> u8 {
                const s32 z = i + 2 * j, k = j + (i >> 1);
                return z > 2 * N - 3 ? beside_(N - 1) : z == 2 * N - 3 ? (beside_(N - 2) + 3 * beside_(N - 1) + 2) >> 2 : z & 1 ? (beside_(k) + 2 * beside_(k + 1) + beside_(k + 2) + 2) >> 2 : (beside_(k) + beside_(k + 1) + 1) >> 1;
            });
        }
    }
    template <s32 N> static void slope(u8 *to, s32 pitch, const u8 *up) {
        const s32 half = N / 2;
        s32 a = 0, b = 0;
        for (s32 k = 1; k <= half; k++) a += k * (up[half - 1 + k] - up[half - 1 - k]), b += k * (to[(half - 1 + k) * pitch - 1] - (k < half ? to[(half - 1 - k) * pitch - 1] : up[-1]));
        a = N == 16 ? (5 * a + 32) >> 6 : (34 * a + 32) >> 6, b = N == 16 ? (5 * b + 32) >> 6 : (34 * b + 32) >> 6;
        const s32 from = 16 * (to[(N - 1) * pitch - 1] + up[N - 1]) + 16;
        for (s32 j = 0; j < N; j++) for (s32 i = 0; i < N; i++) to[j * pitch + i] = clip((from + a * (i - half + 1) + b * (j - half + 1)) >> 5);
    }
    static void sixteen(u8 *to, s32 pitch, const u8 *up, u32 mode, bool a, bool t) {
        if (mode == 0) { for (s32 j = 0; j < 16; j++) memcpy(to + j * pitch, up, 16); }
        else if (mode == 1) { for (s32 j = 0; j < 16; j++) memset(to + j * pitch, to[j * pitch - 1], 16); }
        else if (mode == 2) {
            u32 sum = 0;
            for (s32 k = 0; k < 16; k++) sum += (t ? up[k] : 0) + (a ? to[k * pitch - 1] : 0);
            const u8 v = a && t ? (sum + 16) >> 5 : a || t ? (sum + 8) >> 4 : 128;
            for (s32 j = 0; j < 16; j++) memset(to + j * pitch, v, 16);
        } else slope<16>(to, pitch, up);
    }
    static void colour_block(u8 *to, s32 pitch, const u8 *up, u32 mode, bool a, bool t) {
        if (mode == 2) { for (s32 j = 0; j < 8; j++) memcpy(to + j * pitch, up, 8); }
        else if (mode == 1) { for (s32 j = 0; j < 8; j++) memset(to + j * pitch, to[j * pitch - 1], 8); }
        else if (mode == 3) slope<8>(to, pitch, up);
        else {
            u32 top[2]{}, side[2]{};
            for (s32 k = 0; k < 8; k++) top[k >> 2] += t ? up[k] : 0, side[k >> 2] += a ? to[k * pitch - 1] : 0;
            for (s32 k = 0; k < 4; k++) {
                const u32 bx = k & 1, by = k >> 1;
                const bool one = bx != by, use_t = t && (!one || bx || !a), use_a = a && (!one || by || !t);
                const u8 v = use_t && use_a ? (top[bx] + side[by] + 4) >> 3 : use_t ? (top[bx] + 2) >> 2 : use_a ? (side[by] + 2) >> 2 : 128;
                for (s32 j = 0; j < 4; j++) memset(to + (4 * by + j) * pitch + 4 * bx, v, 4);
            }
        }
    }

    // ---- the blocks' edges, smoothed when the picture is whole
    static bool moved(const s16 *a, const s16 *b) { return std::abs(a[0] - b[0]) >= 4 || std::abs(a[1] - b[1]) >= 4; }
    static u32 apart(const Motion &p, u32 a, const Motion &q, u32 b) {
        const u32 ka = k_quarter[a], kb = k_quarter[b], p0 = p.pic[0][ka], p1 = p.pic[1][ka], q0 = q.pic[0][kb], q1 = q.pic[1][kb];
        if (!((p0 == q0 && p1 == q1) || (p0 == q1 && p1 == q0))) return 1;
        const bool straight = (p0 && moved(p.mv[0][a], q.mv[0][b])) || (p1 && moved(p.mv[1][a], q.mv[1][b]));
        const bool crossed = (p0 && moved(p.mv[0][a], q.mv[1][b])) || (p1 && moved(p.mv[1][a], q.mv[0][b]));
        return p0 == p1 ? straight && crossed : p0 == q0 ? straight : crossed;
    }
    static bool has(const Macroblock &m, u32 b) {
        if (!m.big) return m.count[b];
        const u32 f = (b & 8) + (b & 2);
        return m.count[f] | m.count[f + 1] | m.count[f + 4] | m.count[f + 5];
    }
    void smooth(u32 n) {
        const Macroblock &m = mbs[n];
        const Edges &e = edges[m.slice];
        if (e.filter == 1) return;
        const Motion &q = frame->motion[n];
        const u32 mx = n % w, my = n / w, pitch = 16 * w;
        u8 *const to = &frame->y[(16 * my * w + mx) * 16], *const colour[2] = {&frame->u[(8 * my * w + mx) * 8], &frame->v[(8 * my * w + mx) * 8]};
        for (u32 way = 0; way < 2; way++) {  // those that stand, then those that lie
            const s32 other = way ? my ? (s32)(n - w) : -1 : mx ? (s32)n - 1 : -1;
            const bool there = other >= 0 && mbs[other].slice && (e.filter != 2 || mbs[other].slice == m.slice);
            for (u32 edge = there ? 0 : 1; edge < (m.one && !(m.cbp & 15) ? 1 : 4); edge++) {
                if (m.big && edge & 1) continue;
                const Macroblock &pm = edge ? m : mbs[other];
                const Motion &p = edge ? q : frame->motion[other];
                u8 strong[4];
                if (m.intra() || pm.intra()) memset(strong, edge ? 3 : 4, 4);
                else {
                    for (u32 k = 0; k < 4; k++) {
                        const u32 b = way ? 4 * edge + k : 4 * k + edge, a = edge ? b - (way ? 4 : 1) : way ? 12 + k : 4 * k + 3;
                        strong[k] = has(m, b) || has(pm, a) ? 2 : apart(p, a, q, b);
                    }
                    if (!(strong[0] | strong[1] | strong[2] | strong[3])) continue;
                }
#ifdef __aarch64__
                const auto limits = [&](u32 a, u32 b, bool colour_, bool &any) {
                    const s32 v = (a + b + 1) >> 1, ia = std::clamp((s32)v + e.a, 0, 51), alpha = k_alpha[ia], beta = k_beta[std::clamp((s32)v + e.b, 0, 51)];
                    return any = alpha && beta, neon::limits(alpha, beta, strong, k_limit[ia], colour_);
                };
                bool any;
                if (const auto l = limits(m.qp, pm.qp, false, any); any) neon::line(to + 4 * edge * (way ? pitch : 1), pitch, way, l);
                if (!(edge & 1) && m.qpc[0] == m.qpc[1] && pm.qpc[0] == pm.qpc[1]) {
                    const u32 off = 2 * edge * (way ? pitch / 2 : 1);
                    if (const auto l = limits(m.qpc[0], pm.qpc[0], true, any); any) neon::colour_line(colour[0] + off, colour[1] + off, pitch / 2, way, l);
                    continue;
                }
#else
                const s32 across = way ? pitch : 1, along = way ? 1 : pitch;
                line(to + 4 * edge * across, across, along, strong, 4, (m.qp + pm.qp + 1) >> 1, e, false);
#endif
                if (!(edge & 1)) for (u32 k = 0; k < 2; k++) {
                    const s32 across2 = way ? pitch / 2 : 1, along2 = way ? 1 : pitch / 2;
                    line(colour[k] + 2 * edge * across2, across2, along2, strong, 2, (m.qpc[k] + pm.qpc[k] + 1) >> 1, e, true);
                }
            }
        }
    }
    static void line(u8 *p, s32 a, s32 along, const u8 *strong, u32 each, s32 q, const Edges &e, bool colour) {
        const s32 ia = std::clamp(q + e.a, 0, 51), alpha = k_alpha[ia], beta = k_beta[std::clamp(q + e.b, 0, 51)];
        if (!alpha || !beta) return;
        for (u32 k = 0; k < 4; k++) {
            if (!strong[k]) { p += each * along; continue; }
            const s32 t0 = strong[k] < 4 ? k_limit[ia][strong[k] - 1] : 0;
            for (u32 n = 0; n < each; n++, p += along) {
                const s32 p0 = p[-a], p1 = p[-2 * a], q0 = p[0], q1 = p[a];
                if (std::abs(p0 - q0) >= alpha || std::abs(p1 - p0) >= beta || std::abs(q1 - q0) >= beta) continue;
                if (colour) {
                    if (strong[k] == 4) { p[-a] = (2 * p1 + p0 + q1 + 2) >> 2, p[0] = (2 * q1 + q0 + p1 + 2) >> 2; continue; }
                    const s32 d = std::clamp((((q0 - p0) * 4) + (p1 - q1) + 4) >> 3, -(t0 + 1), t0 + 1);
                    p[-a] = clip(p0 + d), p[0] = clip(q0 - d);
                    continue;
                }
                const s32 p2 = p[-3 * a], q2 = p[2 * a];
                const bool ap = std::abs(p2 - p0) < beta, aq = std::abs(q2 - q0) < beta;
                if (strong[k] == 4) {
                    const bool close = std::abs(p0 - q0) < (alpha >> 2) + 2;
                    if (close && ap) { const s32 p3 = p[-4 * a]; p[-a] = (p2 + 2 * p1 + 2 * p0 + 2 * q0 + q1 + 4) >> 3, p[-2 * a] = (p2 + p1 + p0 + q0 + 2) >> 2, p[-3 * a] = (2 * p3 + 3 * p2 + p1 + p0 + q0 + 4) >> 3; }
                    else p[-a] = (2 * p1 + p0 + q1 + 2) >> 2;
                    if (close && aq) { const s32 q3 = p[3 * a]; p[0] = (p1 + 2 * p0 + 2 * q0 + 2 * q1 + q2 + 4) >> 3, p[a] = (p0 + q0 + q1 + q2 + 2) >> 2, p[2 * a] = (2 * q3 + 3 * q2 + q1 + q0 + p0 + 4) >> 3; }
                    else p[0] = (2 * q1 + q0 + p1 + 2) >> 2;
                    continue;
                }
                const s32 tc = t0 + ap + aq, d = std::clamp((((q0 - p0) * 4) + (p1 - q1) + 4) >> 3, -tc, tc);
                if (ap) p[-2 * a] = p1 + std::clamp((p2 + ((p0 + q0 + 1) >> 1) - 2 * p1) >> 1, -t0, t0);
                if (aq) p[a] = q1 + std::clamp((q2 + ((p0 + q0 + 1) >> 1) - 2 * q1) >> 1, -t0, t0);
                p[-a] = clip(p0 + d), p[0] = clip(q0 - d);
            }
        }
    }
};
}  // namespace h264
