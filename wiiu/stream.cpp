// What a program of the vertices writes to memory (the chip's stream out): a game has shapes mixed or turned there, a figure's head say, and draws them after. The
// chips of today do that as well, but the consoles' library doesn't offer it, and it's some thousand points: the program is done here, 32 of them at a time, and what
// it gives goes to the program's memory as the chip would leave it.
#include "stream.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <unordered_map>

#include "alu.h"

Stream g_streams[4];
namespace {
constexpr u32 N = 32;
typedef float V __attribute__((vector_size(16)));
typedef s32 W __attribute__((vector_size(16)));
constexpr u32 VS = N / 4;
union Lane { alignas(16) float f[N]; s32 i[N]; u32 u[N]; V v[VS]; W w[VS]; };
inline V product(V a, V b) { const V p = a * b; return (V)((W)p & (p == p)); }  // (nothing times anything is nothing)
struct From { enum : u8 { REG, FIXED, CONSTANT, BLOCK, PV, PS } kind = FIXED; u8 bank = 0, chan = 0, by = 0; bool rel = false, neg = false, abs = false; u32 n = 0, lane = 0; };  // lane: where its number is, for those that are the same for all
struct Do { Alu a; From s[3]; bool direct = false, keep = false, wanted = false; };
struct Group { u32 first, count; bool moves; };
struct Read { u32 bank, reg, chan, to, offset; u32 sel[4]; };   // of a block, by a register
struct Give { u32 stream, at, reg, count, mask; };
struct Step { enum : u8 { ARITHMETIC, READ, GIVE } kind; u32 first, count; };
struct Program {
    std::vector<Do> ops;
    std::vector<Group> groups;
    std::vector<Read> reads;
    std::vector<Give> gives;
    std::vector<Step> steps;
    std::vector<From> same;     // constants, each with a lane of its own
    bool from_start[128][4]{};  // the registers that are read before they're written
    const char *wrong = nullptr;

    bool make(const b32 *code, u32 words) {
        struct Kcache { u32 bank, addr; };
        const auto w = [&](u32 k) { return k < words ? __builtin_bswap32(code[k]) : 0u; };
        for (u32 pc = 0;; pc++) {
            if (2 * pc >= words) return wrong = "it has no end", false;
            const u32 a = w(2 * pc), b = w(2 * pc + 1);
            if (b >> 29 & 1) {
                if ((b >> 26 & 15) != 8) return wrong = "it has conditions", false;
                const Kcache k[2] = {{a >> 22 & 15, b >> 2 & 255}, {a >> 26 & 15, b >> 10 & 255}};
                steps.push_back({Step::ARITHMETIC, (u32)groups.size(), 0});
                for (u32 at0 = a & 0x3FFFFF, end = at0 + (b >> 18 & 127) + 1; at0 < end;) {
                    Group g{(u32)ops.size(), 0, false};
                    u32 literals = 0;
                    bool used[5]{};
                    for (bool last = false; !last && g.count < 5 && at0 < end; at0++, g.count++) {
                        Do d{decode(w(2 * at0), w(2 * at0 + 1)), {}};
                        d.a.slot = only_t(d.a) || used[d.a.chan] ? 4 : d.a.chan, used[d.a.slot] = true, last = d.a.last;
                        for (u32 j = 0; j < operands(d.a); j++) if (d.a.s[j].sel == 253) literals = std::max(literals, d.a.s[j].chan / 2 + 1);
                        ops.push_back(d);
                    }
                    for (u32 n = 0; n < g.count; n++) {
                        Do &d = ops[g.first + n];
                        if (d.a.pred || d.a.update_pred || d.a.rel || (!d.a.three && ((d.a.op >= PRED_SETGT_UINT && d.a.op <= KILLNE) || (d.a.op >= KILLGT_UINT && d.a.op <= PRED_SETLE_PUSH_INT))))
                            return wrong = "it has conditions", false;
                        for (u32 j = 0; j < operands(d.a); j++) {
                            const Source &s = d.a.s[j];
                            From &f = d.s[j];
                            f.chan = s.chan, f.neg = s.neg, f.abs = s.abs, f.rel = s.rel, f.by = d.a.index;
                            if (s.rel && d.a.index > 3) return wrong = "it has a loop's register", false;
                            if (s.sel < 128) f.kind = From::REG, f.n = s.sel;
                            else if (s.sel < 192) f.kind = From::BLOCK, f.bank = k[s.sel >> 5 & 1].bank, f.n = k[s.sel >> 5 & 1].addr * 16 + (s.sel & 31);
                            else if (s.sel >= 256) f.kind = From::CONSTANT, f.n = s.sel - 256;
                            else if (s.sel == 254) f.kind = From::PV;
                            else if (s.sel == 255) f.kind = From::PS;
                            else if (s.sel == 253) f.n = w(2 * at0 + s.chan);
                            else if (s.sel >= 248) f.n = std::array{0u, 0x3F800000u, 1u, ~0u, 0x3F000000u}[s.sel - 248];
                            else return wrong = "an operand of another kind", false;
                            if (f.kind == From::REG && f.rel) return wrong = "it has registers by a register", false;
                            if ((f.kind == From::FIXED || f.kind == From::CONSTANT || f.kind == From::BLOCK) && !f.rel) f.lane = (u32)same.size(), same.push_back(f);
                        }
                        g.moves |= !d.a.three && (d.a.op == MOVA || d.a.op == MOVA_FLOOR || d.a.op == MOVA_INT || d.a.op == MOVA_GPR_INT);
                    }
                    at0 += literals, groups.push_back(g), steps.back().count++;
                }
                continue;
            }
            const u32 op = b >> 23 & 127, count = ((b >> 10 & 7) | (b >> 19 & 1) << 3) + 1;
            if (op == 2 || op == 3 || op == 1) {
                steps.push_back({Step::READ, (u32)reads.size(), count});
                for (u32 n = 0; n < count; n++) {
                    const u32 x = w(2 * a + 4 * n), y = w(2 * a + 4 * n + 1), z = w(2 * a + 4 * n + 2), buffer = x >> 8 & 255;
                    if ((x & 31) > 1 || buffer < 0x80 || buffer >= 0x90 || x >> 23 & 1 || y >> 7 & 1) return wrong = "it reads a picture", false;
                    reads.push_back({buffer - 0x80, x >> 16 & 127, x >> 24 & 3, y & 127, (z & 0xFFFF) / 16, {y >> 9 & 7, y >> 12 & 7, y >> 15 & 7, y >> 18 & 7}});
                }
            } else if (op >= 32 && op <= 35) {
                if (a >> 13 & 3 || a >> 22 & 1) return wrong = "it writes by a register", false;
                steps.push_back({Step::GIVE, (u32)gives.size(), 1}), gives.push_back({op - 32, a & 0x1FFF, a >> 15 & 127, (b >> 17 & 15) + 1, b >> 12 & 15});
            } else if (op != 0 && op != 10 && op != 19 && op != 39 && op != 40) return wrong = "it has a flow", false;
            if (b >> 21 & 1) break;
        }
        // What nobody asks for isn't done: from the end, who's read after
        auto &live = from_start;
        bool moved = false, kept[4]{}, kept_t = false;
        for (u32 n = (u32)steps.size(); n--;) {
            const Step &t = steps[n];
            if (t.kind == Step::GIVE) { for (u32 m = 0; m < gives[t.first].count; m++) for (u32 k = 0; k < 4; k++) live[(gives[t.first].reg + m) & 127][k] |= gives[t.first].mask >> k & 1; continue; }
            if (t.kind == Step::READ) {
                for (u32 k = t.count; k--;) { const Read &x = reads[t.first + k]; for (u32 c = 0; c < 4; c++) if (x.sel[c] != 7) live[x.to][c] = false; live[x.reg][x.chan] = true; }
                continue;
            }
            for (u32 q = t.count; q--;) {
                const Group &g = groups[t.first + q];
                bool four = false;
                const auto is_four = [](const Alu &a) { return !a.three && (a.op == DOT4 || a.op == DOT4_IEEE); };
                for (u32 k = 0; k < g.count; k++) {
                    Do &d = ops[g.first + k];
                    d.keep = d.a.slot == 4 ? kept_t : kept[d.a.chan];
                    d.wanted = d.keep || (d.a.write && live[d.a.gpr][d.a.chan]) || (moved && !d.a.three && (d.a.op == MOVA || d.a.op == MOVA_FLOOR || d.a.op == MOVA_INT || d.a.op == MOVA_GPR_INT));
                    four |= d.wanted && is_four(d.a);
                }
                for (u32 k = 0; k < g.count; k++) if (Do &d = ops[g.first + k]; four && is_four(d.a)) d.wanted = true;
                if (g.moves) moved = false;
                std::fill_n(kept, 4, false), kept_t = false;
                for (u32 k = 0; k < g.count; k++) if (const Do &d = ops[g.first + k]; d.wanted && d.a.write) live[d.a.gpr][d.a.chan] = false;
                for (u32 k = 0; k < g.count; k++) if (const Do &d = ops[g.first + k]; d.wanted) for (u32 y = 0; y < operands(d.a); y++) {
                    const From &f = d.s[y];
                    if (f.kind == From::REG) live[f.n][f.chan] = true;
                    if (f.kind == From::PV) kept[f.chan] = true;
                    if (f.kind == From::PS) kept_t = true;
                    moved |= f.rel;
                }
            }
        }
        // Who may write at once
        for (const Group &g : groups) for (u32 j = 0; j < g.count; j++) {
            Do &d = ops[g.first + j];
            d.direct = d.a.write;
            for (u32 k = j + 1; k < g.count; k++) for (const From &f : ops[g.first + k].s) if (f.kind == From::REG && f.n == d.a.gpr && f.chan == d.a.chan) d.direct = false;
        }
        return true;
    }
};

struct Runner {
    Lane r[128][4], pv[4], ps, ar[4], one[3], result[5];
    std::vector<Lane> same;
    const Chip *chip;
    static u32 constant(const Chip &c, const From &f, s64 n) {
        if (f.kind == From::FIXED) return f.n;
        if (f.kind == From::CONSTANT) return n >= 0 && n < 256 ? c.constant[STAGE_VS * 0x400 + n * 4 + f.chan] : 0;
        const u32 where = c.context[R_ALU_VS + f.bank] << 8, size = c.context[R_ALU_SIZE_VS + f.bank] << 8;
        if (!where || n < 0 || n * 16 + 16 > size) return 0;
        u32 v;
        return memcpy(&v, g_mem + where + n * 16 + f.chan * 4, 4), v;
    }
    static void sign(Lane &to, const Lane &from, const From &f) {
        for (u32 k = 0; k < N; k++) to.u[k] = f.abs ? from.u[k] & 0x7FFFFFFF : from.u[k];
        if (f.neg) for (u32 k = 0; k < N; k++) to.u[k] ^= 0x80000000;
    }
    void begin(const Program &p, const Chip &c) {
        chip = &c, same.resize(p.same.size());
        for (u32 n = 0; n < same.size(); n++) { Lane l; std::fill_n(l.u, N, constant(c, p.same[n], p.same[n].n)), sign(same[n], l, p.same[n]); }
    }
    const Lane &source(const From &f, u32 j) {
        const Lane *l;
        if (f.kind == From::REG) l = &r[f.n][f.chan];
        else if (f.kind == From::PV) l = &pv[f.chan];
        else if (f.kind == From::PS) l = &ps;
        else if (!f.rel) return same[f.lane];
        else { for (u32 k = 0; k < N; k++) one[j].u[k] = constant(*chip, f, (s64)f.n + ar[f.by].i[k]); l = &one[j]; }
        if (f.neg || f.abs) return sign(one[j], *l, f), one[j];
        return *l;
    }
    __attribute__((optimize("O3"))) bool arithmetic(const Do &d, Lane &o) {
        const Lane &x = source(d.s[0], 0), &y = source(d.s[1], 1), &z = source(d.s[2], 2);
        const auto each = [&](auto f) __attribute__((always_inline)) { for (u32 k = 0; k < N; k++) o.f[k] = f(k); };
        const auto whole = [&](auto f) __attribute__((always_inline)) { for (u32 k = 0; k < N; k++) o.i[k] = f(k); };
#define EACH(e) each([&](u32 k) __attribute__((always_inline)) { return (float)(e); }); break
#define WHOLE(e) whole([&](u32 k) __attribute__((always_inline)) { return (s32)(e); }); break
        if (d.a.three) {
            static const float k_by[4] = {1, 2, 4, .5f};
            const float by = k_by[d.a.op & 3];
            switch (d.a.op) {
                case MULADD: case MULADD + 1: case MULADD + 2: case MULADD + 3: { const V b = {by, by, by, by}; for (u32 k = 0; k < VS; k++) o.v[k] = (product(x.v[k], y.v[k]) + z.v[k]) * b; break; }
                case MULADD_IEEE: case MULADD_IEEE + 1: case MULADD_IEEE + 2: case MULADD_IEEE + 3: EACH((x.f[k] * y.f[k] + z.f[k]) * by);
                case CNDE: WHOLE(x.f[k] == 0 ? y.i[k] : z.i[k]); case CNDGT: WHOLE(x.f[k] > 0 ? y.i[k] : z.i[k]); case CNDGE: WHOLE(x.f[k] >= 0 ? y.i[k] : z.i[k]);
                case CNDE_INT: WHOLE(x.i[k] == 0 ? y.i[k] : z.i[k]); case CNDGT_INT: WHOLE(x.i[k] > 0 ? y.i[k] : z.i[k]); case CNDGE_INT: WHOLE(x.i[k] >= 0 ? y.i[k] : z.i[k]);
                default: return false;
            }
        } else switch (d.a.op) {
            case ADD: for (u32 k = 0; k < VS; k++) o.v[k] = x.v[k] + y.v[k]; break;
            case MUL: for (u32 k = 0; k < VS; k++) o.v[k] = product(x.v[k], y.v[k]); break;
            case MUL_IEEE: for (u32 k = 0; k < VS; k++) o.v[k] = x.v[k] * y.v[k]; break;
            case MAX: case MAX_DX10: EACH(x.f[k] >= y.f[k] ? x.f[k] : y.f[k]); case MIN: case MIN_DX10: EACH(x.f[k] < y.f[k] ? x.f[k] : y.f[k]);
            case SETE: EACH(x.f[k] == y.f[k]); case SETGT: EACH(x.f[k] > y.f[k]); case SETGE: EACH(x.f[k] >= y.f[k]); case SETNE: EACH(x.f[k] != y.f[k]);
            case SETE_DX10: WHOLE(-(x.f[k] == y.f[k])); case SETGT_DX10: WHOLE(-(x.f[k] > y.f[k])); case SETGE_DX10: WHOLE(-(x.f[k] >= y.f[k])); case SETNE_DX10: WHOLE(-(x.f[k] != y.f[k]));
            case FRACT: EACH(x.f[k] - std::floor(x.f[k])); case TRUNC: EACH(std::trunc(x.f[k])); case CEIL: EACH(std::ceil(x.f[k])); case RNDNE: EACH(std::nearbyint(x.f[k])); case FLOOR: EACH(std::floor(x.f[k]));
            case MOVA: WHOLE(std::floor(x.f[k] + .5f)); case MOVA_FLOOR: WHOLE(std::floor(x.f[k])); case MOVA_INT: case MOVA_GPR_INT: case MOV: for (u32 k = 0; k < VS; k++) o.w[k] = x.w[k]; break;
            case AND_INT: WHOLE(x.i[k] & y.i[k]); case OR_INT: WHOLE(x.i[k] | y.i[k]); case XOR_INT: WHOLE(x.i[k] ^ y.i[k]); case NOT_INT: WHOLE(~x.i[k]);
            case ADD_INT: WHOLE(x.u[k] + y.u[k]); case SUB_INT: WHOLE(x.u[k] - y.u[k]); case MAX_INT: WHOLE(std::max(x.i[k], y.i[k])); case MIN_INT: WHOLE(std::min(x.i[k], y.i[k]));
            case MAX_UINT: WHOLE(std::max(x.u[k], y.u[k])); case MIN_UINT: WHOLE(std::min(x.u[k], y.u[k]));
            case SETE_INT: WHOLE(-(x.i[k] == y.i[k])); case SETGT_INT: WHOLE(-(x.i[k] > y.i[k])); case SETGE_INT: WHOLE(-(x.i[k] >= y.i[k])); case SETNE_INT: WHOLE(-(x.i[k] != y.i[k]));
            case SETGT_UINT: WHOLE(-(x.u[k] > y.u[k])); case SETGE_UINT: WHOLE(-(x.u[k] >= y.u[k]));
            case ASHR_INT: WHOLE(x.i[k] >> (y.i[k] & 31)); case LSHR_INT: WHOLE(x.u[k] >> (y.i[k] & 31)); case LSHL_INT: WHOLE(x.u[k] << (y.i[k] & 31));
            case MULLO_INT: case MULLO_UINT: WHOLE(x.u[k] * y.u[k]); case MULHI_INT: WHOLE((s64)x.i[k] * y.i[k] >> 32); case MULHI_UINT: WHOLE((u64)x.u[k] * y.u[k] >> 32);
            case EXP_IEEE: EACH(std::exp2(x.f[k])); case LOG_CLAMPED: EACH(std::clamp(std::log2(x.f[k]), -3.402823466e38f, 3.402823466e38f)); case LOG_IEEE: EACH(std::log2(x.f[k]));
            case RECIP_IEEE: EACH(1 / x.f[k]); case RECIP_CLAMPED: case RECIP_FF: EACH(std::clamp(1 / x.f[k], -3.402823466e38f, 3.402823466e38f));
            case RECIPSQRT_IEEE: EACH(1 / std::sqrt(x.f[k])); case RECIPSQRT_CLAMPED: case RECIPSQRT_FF: EACH(std::min(1 / std::sqrt(x.f[k]), 3.402823466e38f)); case SQRT_IEEE: EACH(std::sqrt(x.f[k]));
            case SIN: EACH(std::sin(x.f[k] * 6.28318531f)); case COS: EACH(std::cos(x.f[k] * 6.28318531f));
            case FLT_TO_INT: WHOLE(std::clamp(x.f[k], -2147483648.f, 2147483520.f)); case FLT_TO_UINT: WHOLE((u32)std::clamp(x.f[k], 0.f, 4294967040.f)); case INT_TO_FLT: EACH(x.i[k]); case UINT_TO_FLT: EACH(x.u[k]);
            default: return false;
        }
#undef EACH
#undef WHOLE
        return finish(d.a, o), true;
    }
    __attribute__((optimize("O3"))) static void finish(const Alu &a, Lane &o) {
        static const float k_by[4] = {1, 2, 4, .5f};
        if (!a.three && a.omod) for (u32 k = 0; k < N; k++) o.f[k] *= k_by[a.omod];
        if (a.clamp) for (u32 k = 0; k < N; k++) o.f[k] = std::min(std::max(o.f[k], 0.f), 1.f);
    }
    bool group(const Program &p, const Group &g) {
        const Do *const d = &p.ops[g.first];
        const Lane *from[5]{};
        for (u32 n = 0; n < g.count; n++) {
            if (!d[n].wanted || (!d[n].a.three && d[n].a.op == NOP)) continue;
            Lane &o = d[n].direct ? r[d[n].a.gpr][d[n].a.chan] : result[n];
            if (!d[n].a.three && (d[n].a.op == DOT4 || d[n].a.op == DOT4_IEEE)) {  // the four have the same
                if (n) { from[n] = from[0]; continue; }
                Lane more[8];
                const Lane *x[4], *y[4];
                u32 four = 0;
                for (u32 k = 0; k < g.count && four < 4; k++) if (!d[k].a.three && d[k].a.op == d[n].a.op) {
                    const Lane *const a = &source(d[k].s[0], 0), *const b = &source(d[k].s[1], 1);
                    x[four] = a == &one[0] ? &(more[2 * four] = *a) : a, y[four] = b == &one[1] ? &(more[2 * four + 1] = *b) : b, four++;
                }
                if (four != 4) return false;
                for (u32 k = 0; k < VS; k++) result[0].v[k] = product(x[0]->v[k], y[0]->v[k]) + product(x[1]->v[k], y[1]->v[k]) + product(x[2]->v[k], y[2]->v[k]) + product(x[3]->v[k], y[3]->v[k]);
                finish(d[n].a, result[0]), from[n] = &result[0];
                continue;
            }
            if (!arithmetic(d[n], o)) return false;
            from[n] = &o;
        }
        if (g.moves) for (u32 n = 0; n < g.count; n++) if (from[n] && !d[n].a.three && (d[n].a.op == MOVA || d[n].a.op == MOVA_FLOOR || d[n].a.op == MOVA_INT || d[n].a.op == MOVA_GPR_INT)) ar[d[n].a.chan] = *from[n], from[n] = nullptr;
        for (u32 n = 0; n < g.count; n++) if (from[n]) {
            if (d[n].keep) (d[n].a.slot == 4 ? ps : pv[d[n].a.chan]) = *from[n];
            if (Lane &to = r[d[n].a.gpr][d[n].a.chan]; d[n].a.write && &to != from[n]) to = *from[n];
        }
        return true;
    }
};

float half(u32 v) {
    const u32 e = v >> 10 & 31, m = v & 1023;
    const float f = e == 31 ? (m ? NAN : INFINITY) : e ? std::ldexp((float)(m | 1024), (int)e - 25) : std::ldexp((float)m, -24);
    return v >> 15 & 1 ? -f : f;
}
// An attribute of one vertex, as the chip reads it
bool attribute(const u8 *p, const Attribute &a, u32 *to) {
    static const u8 k_count[20] = {1, 0, 1, 1, 2, 1, 1, 2, 2, 0, 4, 4, 2, 2, 4, 4, 3, 3, 4, 4}, k_bytes[20] = {1, 0, 2, 2, 1, 4, 4, 2, 2, 0, 1, 0, 4, 4, 2, 2, 4, 4, 4, 4};
    const u32 f = a.format & 63, kind = a.format >> 8 & 15;
    if (f >= 20 || !k_count[f]) return false;
    const bool real = f == 3 || f == 6 || f == 8 || f == 13 || f == 15 || f == 17 || f == 19;
    u32 v[4] = {0, 0, 0, 0x3F800000};
    const auto number = [&](u32 bits, u32 size) {
        const s32 s = (s32)(bits << (32 - size)) >> (32 - size);
        const float all = size == 32 ? 4294967295.f : (float)((1u << size) - 1), some = size == 32 ? 2147483647.f : (float)((1u << (size - 1)) - 1);
        switch (kind) {
            case 0: return std::bit_cast<u32>(bits / all);
            case 2: return std::bit_cast<u32>(std::max(-1.f, s / some));
            case 1: return bits;
            case 3: return (u32)s;
            case 8: return std::bit_cast<u32>((float)bits);
            default: return std::bit_cast<u32>((float)s);
        }
    };
    const auto word = [&](u32 at0) { u32 x; return memcpy(&x, p + at0, 4), a.swap == 2 ? __builtin_bswap32(x) : a.swap == 1 ? (x & 0xFF00FF) << 8 | (x >> 8 & 0xFF00FF) : x; };
    if (f == 11) { const u32 x = word(0); for (u32 k = 0; k < 4; k++) v[k] = number(x >> (10 * k) & (k == 3 ? 3 : 1023), k == 3 ? 2 : 10); }
    else for (u32 k = 0; k < k_count[f]; k++) {
        if (k_bytes[f] == 4) { const u32 x = word(4 * k); v[k] = real ? x : number(x, 32); }
        else if (k_bytes[f] == 2) { u16 x; memcpy(&x, p + 2 * k, 2); if (a.swap) x = __builtin_bswap16(x); v[k] = real ? std::bit_cast<u32>(half(x)) : number(x, 16); }
        else v[k] = number(p[k], 8);
    }
    const u32 one = !real && (kind == 1 || kind == 3) ? 1 : 0x3F800000;
    for (u32 k = 0; k < 4; k++) { const u32 sel = a.sel >> (24 - 8 * k) & 7; to[k] = sel < 4 ? v[sel] : sel == 5 ? one : 0; }
    return true;
}
// What the program has of its vertices, as this reads it: by numbers, not by vertices. Most never change
struct Column { u32 change = 0, used = 0; std::vector<Lane> v[4]; };
std::unordered_map<u64, Column> g_columns;
u32 g_drawing;
const Column *column(const u8 *from, const Attribute &a, u32 stride, u32 size, u32 count, u32 (*changed)(u32, u32)) {
    const u64 key = ((u64)(ea(from) + a.offset) << 32 | (count & 0xFFFFF) << 12 | (stride & 0xFFF)) * 0x9E3779B97F4A7C15 ^ (a.format | (u64)a.sel << 16 | (u64)a.swap << 48);
    Column &c = g_columns[key];
    const u32 v = changed(ea(from), std::min(size, count * stride + a.offset + 16)) + 1;
    c.used = g_drawing;
    if (c.change == v) return &c;
    for (u32 j = 0; j < 4; j++) c.v[j].resize((count + N - 1) / N);
    static const u8 k_real[20] = {0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 3, 0, 4};
    const u32 f = a.format & 63, n = f < 20 ? k_real[f] : 0;
    if (n && a.swap != 1 && a.offset + n * 4 <= size) {  // floats
        const u32 have = std::min(count, stride ? (size - a.offset - n * 4) / stride + 1 : count);
        for (u32 j = 0; j < 4; j++) {
            const u32 sel = a.sel >> (24 - 8 * j) & 7, same = sel == 5 || sel == 3 ? 0x3F800000 : 0;
            u32 *const to = reinterpret_cast<u32 *>(c.v[j].data());
            if (sel >= n) { std::fill_n(to, count, same); continue; }
            const u8 *p = from + a.offset + 4 * sel;
            if (a.swap) for (u32 k = 0; k < have; k++, p += stride) { u32 x; memcpy(&x, p, 4), to[k] = __builtin_bswap32(x); }
            else for (u32 k = 0; k < have; k++, p += stride) memcpy(to + k, p, 4);
            std::fill(to + have, to + count, 0);
        }
    } else for (u32 k = 0; k < count; k++) {
        const u32 at0 = k * stride + a.offset;
        u32 to[4] = {};
        if (at0 + 4 <= size && !attribute(from + at0, a, to)) return nullptr;
        for (u32 j = 0; j < 4; j++) c.v[j][k / N].u[k % N] = to[j];
    }
    return c.change = v, &c;
}
}  // namespace

const char *stream_out(const Chip &c, u64 code_hash, const std::vector<Attribute> &reads, u32 mode, u32 count, u32 instances, const u32 *indices, u32 (*changed)(u32, u32), std::vector<std::pair<u32, u32>> &wrote) {
    static std::unordered_map<u64, std::unique_ptr<Program>> kept;
    static Runner *const w = new Runner;
    const u32 *const r = c.context;
    auto &p = kept[code_hash];
    if (!p) p = std::make_unique<Program>(), p->make(at<b32>(r[R_PGM_VS] << 8), r[R_PGM_SIZE_VS] << 1);
    if (p->wrong) return p->wrong;
    if (p->gives.empty()) return nullptr;
    if (r[R_MODE] == 2) return "it goes through a geometry program";
    if (mode != 1 && mode != 2 && mode != 4) return "a shape whose corners are of several";
    w->begin(*p, c);
    // which register has what
    if (!(++g_drawing & 4095)) std::erase_if(g_columns, [](const auto &x) { return g_drawing - x.second.used > 8192; });
    struct In { const Attribute *a; const u8 *from; u32 stride, size, reg; const Column *c; };
    static std::vector<In> in;
    in.clear();
    for (u32 k = 0; k < 32 && r[R_SEMANTIC + k] != 0xFFFFFFFF; k++) for (const Attribute &a : reads) if (a.location == (r[R_SEMANTIC + k] & 255)) {
        const u32 *v = c.resource + (RES_FETCH + a.buffer) * 7;
        const bool *l = p->from_start[k + 1];
        if (!v[0] || !(l[0] | l[1] | l[2] | l[3])) break;
        In x{&a, g_mem + v[0], v[2] >> 8 & 0x7FF, v[1] + 1, k + 1, nullptr};
        if (!indices && !a.instance && !(x.c = column(x.from, a, x.stride, x.size, count, changed))) return "a number of a vertex of another kind";
        in.push_back(x);
        break;
    }
    const u32 all = count * std::max(1u, instances);
    u32 room = all, streams = 0;
    for (const Give &g : p->gives) {
        const Stream &s = g_streams[g.stream];
        if (!s.at || !s.stride) return "nowhere to write";
        streams |= 1 << g.stream, room = std::min(room, s.size > s.filled ? (s.size - s.filled) / s.stride : 0);
    }
    for (u32 done = 0; done < room; done += N) {
        const u32 n = std::min(N, room - done);
        memset(w->r, 0, sizeof w->r[0] * 16);
        if (p->from_start[0][0] || p->from_start[0][3]) for (u32 k = 0; k < n; k++) w->r[0][0].u[k] = indices ? indices[(done + k) % count] : (done + k) % count, w->r[0][3].u[k] = (done + k) / count;
        for (const In &x : in) {
            const bool *const l = p->from_start[x.reg];
            if (x.c && done % count % N == 0 && done % count + n <= count) { for (u32 j = 0; j < 4; j++) if (l[j]) w->r[x.reg][j] = x.c->v[j][done % count / N]; }
            else for (u32 k = 0; k < n; k++) {
                const u32 v = (done + k) % count, i = x.a->instance ? (done + k) / count : indices ? indices[v] : v, at0 = i * x.stride + x.a->offset;
                u32 to[4] = {};
                if (at0 + 4 <= x.size && !attribute(x.from + at0, *x.a, to)) return "a number of a vertex of another kind";
                for (u32 j = 0; j < 4; j++) w->r[x.reg][j].u[k] = to[j];
            }
        }
        for (const Step &s : p->steps) {
            if (s.kind == Step::ARITHMETIC) { for (u32 k = 0; k < s.count; k++) if (!w->group(*p, p->groups[s.first + k])) return p->wrong = "an operation that isn't done here"; }
            else if (s.kind == Step::READ) for (u32 k = 0; k < s.count; k++) {
                const Read &x = p->reads[s.first + k];
                const Lane by = w->r[x.reg][x.chan];
                for (u32 j = 0; j < 4; j++) if (x.sel[j] != 7) for (u32 y = 0; y < N; y++) {
                    From f;
                    f.kind = From::BLOCK, f.bank = x.bank, f.chan = x.sel[j] & 3;
                    w->r[x.to][j].u[y] = x.sel[j] < 4 ? Runner::constant(c, f, (s64)by.i[y] + x.offset) : x.sel[j] == 5 ? 0x3F800000 : 0;
                }
            } else {
                const Give &g = p->gives[s.first];
                const Stream &o = g_streams[g.stream];
                for (u32 m = 0; m < g.count; m++) for (u32 j = 0; j < 4; j++) if (g.mask >> j & 1) {
                    const u32 at0 = (g.at + 4 * m + j) * 4;
                    if (at0 + 4 > o.stride) continue;
                    u8 *to = g_mem + o.at + o.filled + done * o.stride + at0;
                    const u32 *const v = w->r[(g.reg + m) & 127][j].u, stride = o.stride;
                    for (u32 k = 0; k < n; k++, to += stride) memcpy(to, v + k, 4);
                }
            }
        }
    }
    for (u32 k = 0; k < 4; k++) if (streams >> k & 1) { Stream &s = g_streams[k]; wrote.push_back({s.at + s.filled, room * s.stride}), s.filled += room * s.stride; }
    return nullptr;
}
