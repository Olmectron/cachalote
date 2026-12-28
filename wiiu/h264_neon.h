#pragma once
// The parts of h264.h that go over many points at once, for the consoles' processor; what each does is written there, for the others
#include <arm_neon.h>

#include "h264_tables.h"

namespace h264::neon {
template <s32 W> inline void store(u8 *to, uint8x8_t v) {
    if constexpr (W == 8) vst1_u8(to, v);
    else if constexpr (W == 4) vst1_lane_u32((u32 *)to, vreinterpret_u32_u8(v), 0);
    else vst1_lane_u16((u16 *)to, vreinterpret_u16_u8(v), 0);
}
inline int16x8_t six(uint8x8_t a, uint8x8_t b, uint8x8_t c, uint8x8_t d, uint8x8_t e, uint8x8_t f) {
    const int16x8_t r = vreinterpretq_s16_u16(vaddl_u8(a, f)), m = vreinterpretq_s16_u16(vaddl_u8(c, d)), n = vreinterpretq_s16_u16(vaddl_u8(b, e));
    return vmlsq_n_s16(vmlaq_n_s16(r, m, 20), n, 5);
}
// eight points between those from q on
inline int16x8_t six_across(const u8 *q) {
    const uint8x16_t x = vld1q_u8(q - 2);
    return six(vget_low_u8(x), vget_low_u8(vextq_u8(x, x, 1)), vget_low_u8(vextq_u8(x, x, 2)), vget_low_u8(vextq_u8(x, x, 3)), vget_low_u8(vextq_u8(x, x, 4)), vget_low_u8(vextq_u8(x, x, 5)));
}
template <s32 W> void across(u8 *to, u32 ts, const u8 *q, s32 step, u32 h) {
    for (; h--; to += ts, q += step) {
        if constexpr (W == 16) vst1q_u8(to, vcombine_u8(vqrshrun_n_s16(six_across(q), 5), vqrshrun_n_s16(six_across(q + 8), 5)));
        else store<W>(to, vqrshrun_n_s16(six_across(q), 5));
    }
}
template <s32 W> void down(u8 *to0, u32 ts, const u8 *q0, s32 step, u32 h) {
    for (s32 i = 0; i < W; i += 8) {
        u8 *to = to0 + i;
        const u8 *q = q0 + i - 2 * step;
        uint8x8_t a = vld1_u8(q), b = vld1_u8(q + step), c = vld1_u8(q + 2 * step), d = vld1_u8(q + 3 * step), e = vld1_u8(q + 4 * step);
        q += 5 * step;
        for (u32 j = 0; j < h; j++, to += ts, q += step) {
            const uint8x8_t f = vld1_u8(q);
            store<(W < 8 ? W : 8)>(to, vqrshrun_n_s16(six(a, b, c, d, e, f), 5));
            a = b, b = c, c = d, d = e, e = f;
        }
    }
}
template <s32 W> void both(u8 *to0, u32 ts, const u8 *q0, s32 step, u32 h) {
    for (s32 i = 0; i < W; i += 8) {
        u8 *to = to0 + i;
        const u8 *q = q0 + i - 2 * step;
        int16x8_t a = six_across(q), b = six_across(q + step), c = six_across(q + 2 * step), d = six_across(q + 3 * step), e = six_across(q + 4 * step);
        q += 5 * step;
        for (u32 j = 0; j < h; j++, to += ts, q += step) {
            const int16x8_t f = six_across(q), x = vaddq_s16(a, f), y = vaddq_s16(b, e), z = vaddq_s16(c, d);
            // (x - 5 y + 20 z + 512 >> 10, in sixteen bits: each division goes down, so they're as one)
            const int16x8_t r = vqaddq_s16(vsubq_s16(vshrq_n_s16(vsubq_s16(x, y), 2), y), z);
            store<(W < 8 ? W : 8)>(to, vqrshrun_n_s16(vaddq_s16(vshrq_n_s16(r, 2), z), 6));
            a = b, b = c, c = d, d = e, e = f;
        }
    }
}
template <s32 W> void mix(u8 *d, u32 ds, const u8 *m, u32 ms, const u8 *n, u32 ns, u32 h) {
    for (; h--; d += ds, m += ms, n += ns) {
        if constexpr (W == 16) vst1q_u8(d, vrhaddq_u8(vld1q_u8(m), vld1q_u8(n)));
        else store<W>(d, vrhadd_u8(vld1_u8(m), vld1_u8(n)));
    }
}
template <s32 W> void colours(u8 *d, u32 ds, const u8 *p, s32 step, u32 fx, u32 fy, u32 h) {
    const uint8x8_t a = vdup_n_u8((8 - fx) * (8 - fy)), b = vdup_n_u8(fx * (8 - fy)), c = vdup_n_u8((8 - fx) * fy), e = vdup_n_u8(fx * fy);
    uint8x8_t p0 = vld1_u8(p), p1 = vld1_u8(p + 1);
    for (; h--; d += ds) {
        p += step;
        const uint8x8_t q0 = vld1_u8(p), q1 = vld1_u8(p + 1);
        store<W>(d, vrshrn_n_u16(vmlal_u8(vmlal_u8(vmlal_u8(vmull_u8(p0, a), p1, b), q0, c), q1, e), 6));
        p0 = q0, p1 = q1;
    }
}

inline void turn4(int16x4_t &a, int16x4_t &b, int16x4_t &c, int16x4_t &d) {
    const int16x4x2_t x = vtrn_s16(a, b), y = vtrn_s16(c, d);
    const int32x2x2_t p = vtrn_s32(vreinterpret_s32_s16(x.val[0]), vreinterpret_s32_s16(y.val[0])), q = vtrn_s32(vreinterpret_s32_s16(x.val[1]), vreinterpret_s32_s16(y.val[1]));
    a = vreinterpret_s16_s32(p.val[0]), b = vreinterpret_s16_s32(q.val[0]), c = vreinterpret_s16_s32(p.val[1]), d = vreinterpret_s16_s32(q.val[1]);
}
inline void add4(u8 *to, u32 pitch, const s32 *v) {
    int16x4_t a = vmovn_s32(vld1q_s32(v)), b = vmovn_s32(vld1q_s32(v + 4)), c = vmovn_s32(vld1q_s32(v + 8)), d = vmovn_s32(vld1q_s32(v + 12));
    for (u32 k = 0; k < 2; k++) {
        turn4(a, b, c, d);
        const int16x4_t x = vadd_s16(a, c), y = vsub_s16(a, c), z = vsub_s16(vshr_n_s16(b, 1), d), t = vadd_s16(b, vshr_n_s16(d, 1));
        a = vadd_s16(x, t), b = vadd_s16(y, z), c = vsub_s16(y, z), d = vsub_s16(x, t);
    }
    const auto put = [&](u8 *p, int16x4_t r, int16x4_t s) {
        uint8x8_t w = vreinterpret_u8_u32(vld1_lane_u32((const u32 *)(p + pitch), vld1_dup_u32((const u32 *)p), 1));
        w = vqmovun_s16(vreinterpretq_s16_u16(vaddw_u8(vreinterpretq_u16_s16(vrshrq_n_s16(vcombine_s16(r, s), 6)), w)));
        vst1_lane_u32((u32 *)p, vreinterpret_u32_u8(w), 0), vst1_lane_u32((u32 *)(p + pitch), vreinterpret_u32_u8(w), 1);
    };
    put(to, a, b), put(to + 2 * pitch, c, d);
}
inline void turn8(int16x8_t *v) {
    int16x8_t t[8];
    for (u32 k = 0; k < 8; k += 2) t[k] = vtrn1q_s16(v[k], v[k + 1]), t[k + 1] = vtrn2q_s16(v[k], v[k + 1]);
    int32x4_t s[8];
    for (u32 k : {0, 1, 4, 5}) {
        const int32x4_t a = vreinterpretq_s32_s16(t[k]), b = vreinterpretq_s32_s16(t[k + 2]);
        s[k] = vtrn1q_s32(a, b), s[k + 2] = vtrn2q_s32(a, b);
    }
    for (u32 k = 0; k < 4; k++) {
        const int64x2_t a = vreinterpretq_s64_s32(s[k]), b = vreinterpretq_s64_s32(s[k + 4]);
        v[k] = vreinterpretq_s16_s64(vtrn1q_s64(a, b)), v[k + 4] = vreinterpretq_s16_s64(vtrn2q_s64(a, b));
    }
}
inline void add8(u8 *to, u32 pitch, const s32 *c) {
    int16x8_t v[8];
    for (u32 k = 0; k < 8; k++) v[k] = vcombine_s16(vmovn_s32(vld1q_s32(c + 8 * k)), vmovn_s32(vld1q_s32(c + 8 * k + 4)));
    for (u32 way = 0; way < 2; way++) {
        turn8(v);
        const auto half = [](int16x8_t a) { return vshrq_n_s16(a, 1); };
        const int16x8_t a0 = vaddq_s16(v[0], v[4]), a4 = vsubq_s16(v[0], v[4]), a2 = vsubq_s16(half(v[2]), v[6]), a6 = vaddq_s16(v[2], half(v[6]));
        const int16x8_t b0 = vaddq_s16(a0, a6), b2 = vaddq_s16(a4, a2), b4 = vsubq_s16(a4, a2), b6 = vsubq_s16(a0, a6);
        const int16x8_t a1 = vsubq_s16(vsubq_s16(v[5], v[3]), vaddq_s16(v[7], half(v[7]))), a3 = vsubq_s16(vaddq_s16(v[1], v[7]), vaddq_s16(v[3], half(v[3])));
        const int16x8_t a5 = vaddq_s16(vsubq_s16(v[7], v[1]), vaddq_s16(v[5], half(v[5]))), a7 = vaddq_s16(vaddq_s16(v[3], v[5]), vaddq_s16(v[1], half(v[1])));
        const int16x8_t b1 = vaddq_s16(a1, vshrq_n_s16(a7, 2)), b7 = vsubq_s16(a7, vshrq_n_s16(a1, 2)), b3 = vaddq_s16(a3, vshrq_n_s16(a5, 2)), b5 = vsubq_s16(vshrq_n_s16(a3, 2), a5);
        v[0] = vaddq_s16(b0, b7), v[1] = vaddq_s16(b2, b5), v[2] = vaddq_s16(b4, b3), v[3] = vaddq_s16(b6, b1), v[4] = vsubq_s16(b6, b1), v[5] = vsubq_s16(b4, b3), v[6] = vsubq_s16(b2, b5), v[7] = vsubq_s16(b0, b7);
    }
    for (u32 k = 0; k < 8; k++, to += pitch) vst1_u8(to, vqmovun_s16(vreinterpretq_s16_u16(vaddw_u8(vreinterpretq_u16_s16(vrshrq_n_s16(v[k], 6)), vld1_u8(to)))));
}

// ---- the edges: sixteen points along one, of the lights; eight of both colours'
inline void turn(uint8x16_t *v) {  // eight of sixteen, each half's eight by eight
    uint8x16_t t[8];
    for (u32 k = 0; k < 8; k += 2) t[k] = vtrn1q_u8(v[k], v[k + 1]), t[k + 1] = vtrn2q_u8(v[k], v[k + 1]);
    uint16x8_t s[8];
    for (u32 k : {0, 1, 4, 5}) {
        const uint16x8_t a = vreinterpretq_u16_u8(t[k]), b = vreinterpretq_u16_u8(t[k + 2]);
        s[k] = vtrn1q_u16(a, b), s[k + 2] = vtrn2q_u16(a, b);
    }
    for (u32 k = 0; k < 4; k++) {
        const uint32x4_t a = vreinterpretq_u32_u16(s[k]), b = vreinterpretq_u32_u16(s[k + 4]);
        v[k] = vreinterpretq_u8_u32(vtrn1q_u32(a, b)), v[k + 4] = vreinterpretq_u8_u32(vtrn2q_u32(a, b));
    }
}
struct Limits { u8 alpha, beta; bool most; uint8x16_t t0, on; };  // most: the strongest kind; t0: what each may change, where it's on
inline uint8x16_t nearer(uint8x16_t a, uint8x16_t b, u8 than) { return vcltq_u8(vabdq_u8(a, b), vdupq_n_u8(than)); }
inline uint8x16_t change(uint8x16_t p1, uint8x16_t &p0, uint8x16_t &q0, uint8x16_t q1, uint8x16_t t, uint8x16_t on) {
    const auto d_of = [](uint8x8_t p1, uint8x8_t p0, uint8x8_t q0, uint8x8_t q1) {
        return vqrshrn_n_s16(vaddq_s16(vshlq_n_s16(vreinterpretq_s16_u16(vsubl_u8(q0, p0)), 2), vreinterpretq_s16_u16(vsubl_u8(p1, q1))), 3);
    };
    int8x16_t d = vcombine_s8(d_of(vget_low_u8(p1), vget_low_u8(p0), vget_low_u8(q0), vget_low_u8(q1)), d_of(vget_high_u8(p1), vget_high_u8(p0), vget_high_u8(q0), vget_high_u8(q1)));
    const int8x16_t limit = vreinterpretq_s8_u8(t);
    d = vandq_s8(vmaxq_s8(vminq_s8(d, limit), vnegq_s8(limit)), vreinterpretq_s8_u8(on));
    return p0 = vsqaddq_u8(p0, d), q0 = vsqaddq_u8(q0, vnegq_s8(d)), on;
}
inline void lights(uint8x16_t *v, const Limits &l) {  // p3 p2 p1 p0 q0 q1 q2 q3
    const uint8x16_t p3 = v[0], p2 = v[1], p1 = v[2], p0 = v[3], q0 = v[4], q1 = v[5], q2 = v[6], q3 = v[7];
    const uint8x16_t on = vandq_u8(vandq_u8(nearer(p0, q0, l.alpha), l.on), vandq_u8(nearer(p1, p0, l.beta), nearer(q1, q0, l.beta)));
    if (!vmaxvq_u8(on)) return;
    const uint8x16_t ap = vandq_u8(nearer(p2, p0, l.beta), on), aq = vandq_u8(nearer(q2, q0, l.beta), on);
    if (!l.most) {
        const uint8x16_t one = vdupq_n_u8(1), t = vaddq_u8(l.t0, vaddq_u8(vandq_u8(ap, one), vandq_u8(aq, one))), mean = vrhaddq_u8(p0, q0);
        const auto side = [&](uint8x16_t far, uint8x16_t x, uint8x16_t which) {
            return vbslq_u8(which, vminq_u8(vmaxq_u8(vhaddq_u8(far, mean), vqsubq_u8(x, l.t0)), vqaddq_u8(x, l.t0)), x);
        };
        v[2] = side(p2, p1, ap), v[5] = side(q2, q1, aq);
        change(p1, v[3], v[4], q1, t, on);
        return;
    }
    const uint8x16_t close = nearer(p0, q0, (l.alpha >> 2) + 2);
    const auto deep = [&](uint8x16_t p3, uint8x16_t p2, uint8x16_t p1, uint8x16_t p0, uint8x16_t q0, uint8x16_t q1, uint8x16_t a, uint8x16_t *to) {
        a = vandq_u8(a, close);
        uint8x8_t r[4][2];
        for (u32 k = 0; k < 2; k++) {
            const auto part = [&](uint8x16_t x) { return k ? vget_high_u8(x) : vget_low_u8(x); };
            const uint8x8_t a3 = part(p3), a2 = part(p2), a1 = part(p1), a0 = part(p0), b0 = part(q0), b1 = part(q1);
            const uint16x8_t mid = vaddw_u8(vaddl_u8(a1, a0), b0);  // p1 + p0 + q0
            r[0][k] = vrshrn_n_u16(vaddq_u16(vshlq_n_u16(mid, 1), vaddl_u8(a2, b1)), 3);
            r[1][k] = vrshrn_n_u16(vaddw_u8(mid, a2), 2);
            r[2][k] = vrshrn_n_u16(vaddq_u16(vmlal_u8(vshll_n_u8(a3, 1), a2, vdup_n_u8(3)), mid), 3);
            r[3][k] = vrshrn_n_u16(vaddw_u8(vaddw_u8(vshll_n_u8(a1, 1), a0), b1), 2);
        }
        to[0] = vbslq_u8(a, vcombine_u8(r[0][0], r[0][1]), vbslq_u8(on, vcombine_u8(r[3][0], r[3][1]), p0));
        to[1] = vbslq_u8(a, vcombine_u8(r[1][0], r[1][1]), p1), to[2] = vbslq_u8(a, vcombine_u8(r[2][0], r[2][1]), p2);
    };
    uint8x16_t a[3], b[3];
    deep(p3, p2, p1, p0, q0, q1, ap, a), deep(q3, q2, q1, q0, p0, p1, aq, b);
    v[1] = a[2], v[2] = a[1], v[3] = a[0], v[4] = b[0], v[5] = b[1], v[6] = b[2];
}
inline Limits limits(s32 alpha, s32 beta, const u8 *strong, const u8 *t, bool colour) {
    u32 t0[4], on[4];
    for (u32 k = 0; k < 4; k++) t0[k] = 0x01010101u * (strong[k] && strong[k] < 4 ? t[strong[k] - 1] : 0), on[k] = strong[k] ? ~0u : 0;
    uint8x16_t a = vreinterpretq_u8_u32(vld1q_u32(t0)), b = vreinterpretq_u8_u32(vld1q_u32(on));
    if (colour) {  // (two points for each, and once for each colour)
        const u8 k_two[16] = {0, 0, 4, 4, 8, 8, 12, 12, 0, 0, 4, 4, 8, 8, 12, 12};
        const uint8x16_t two = vld1q_u8(k_two);
        a = vaddq_u8(vqtbl1q_u8(a, two), vdupq_n_u8(1)), b = vqtbl1q_u8(b, two);
    }
    return {(u8)alpha, (u8)beta, strong[0] == 4, a, b};
}
inline void line(u8 *p, s32 pitch, bool lies, const Limits &l) {
    uint8x16_t v[8];
    if (lies) {
        for (s32 k = 0; k < 8; k++) v[k] = vld1q_u8(p + (k - 4) * pitch);
        lights(v, l);
        for (s32 k = 1; k < 7; k++) vst1q_u8(p + (k - 4) * pitch, v[k]);
        return;
    }
    for (s32 k = 0; k < 8; k++) v[k] = vcombine_u8(vld1_u8(p + k * pitch - 4), vld1_u8(p + (k + 8) * pitch - 4));
    turn(v), lights(v, l), turn(v);
    for (s32 k = 0; k < 8; k++) vst1_u8(p + k * pitch - 4, vget_low_u8(v[k])), vst1_u8(p + (k + 8) * pitch - 4, vget_high_u8(v[k]));
}
inline void colour_line(u8 *u, u8 *w, s32 pitch, bool lies, const Limits &l) {
    uint8x16_t p1, p0, q0, q1;
    if (lies) {
        const auto of = [&](s32 k) { return vcombine_u8(vld1_u8(u + k * pitch), vld1_u8(w + k * pitch)); };
        p1 = of(-2), p0 = of(-1), q0 = of(0), q1 = of(1);
    } else {
        uint8x16x4_t t{};
        #define ROW(k) t = vld4q_lane_u8(u + k * pitch - 2, t, k), t = vld4q_lane_u8(w + k * pitch - 2, t, k + 8)
        ROW(0), ROW(1), ROW(2), ROW(3), ROW(4), ROW(5), ROW(6), ROW(7);
        #undef ROW
        p1 = t.val[0], p0 = t.val[1], q0 = t.val[2], q1 = t.val[3];
    }
    const uint8x16_t on = vandq_u8(vandq_u8(nearer(p0, q0, l.alpha), l.on), vandq_u8(nearer(p1, p0, l.beta), nearer(q1, q0, l.beta)));
    if (!vmaxvq_u8(on)) return;
    if (!l.most) change(p1, p0, q0, q1, l.t0, on);
    else {
        const auto mean = [&](uint8x16_t a, uint8x16_t b, uint8x16_t c) {  // 2 a + b + c + 2 >> 2
            const auto half = [](uint8x8_t a, uint8x8_t b, uint8x8_t c) { return vrshrn_n_u16(vaddw_u8(vaddw_u8(vshll_n_u8(a, 1), b), c), 2); };
            return vcombine_u8(half(vget_low_u8(a), vget_low_u8(b), vget_low_u8(c)), half(vget_high_u8(a), vget_high_u8(b), vget_high_u8(c)));
        };
        const uint8x16_t p = mean(p1, p0, q1), q = mean(q1, q0, p1);
        p0 = vbslq_u8(on, p, p0), q0 = vbslq_u8(on, q, q0);
    }
    if (lies) { vst1_u8(u - pitch, vget_low_u8(p0)), vst1_u8(w - pitch, vget_high_u8(p0)), vst1_u8(u, vget_low_u8(q0)), vst1_u8(w, vget_high_u8(q0)); return; }
    const uint8x16x2_t t{{p0, q0}};
    #define ROW(k) vst2q_lane_u8(u + k * pitch - 1, t, k), vst2q_lane_u8(w + k * pitch - 1, t, k + 8)
    ROW(0), ROW(1), ROW(2), ROW(3), ROW(4), ROW(5), ROW(6), ROW(7);
    #undef ROW
}
}  // namespace h264::neon
