#include "shader.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <map>
#include <set>

namespace {
std::string S(const char *f, ...) { char b[1024]; va_list a; va_start(a, f), vsnprintf(b, sizeof b, f, a), va_end(a); return b; }
constexpr char XYZW[] = "xyzw";
enum Type { F, I, U };

enum : u32 {  // operations of two operands
    ADD, MUL, MUL_IEEE, MAX, MIN, MAX_DX10, MIN_DX10, SETE = 8, SETGT, SETGE, SETNE, SETE_DX10, SETGT_DX10, SETGE_DX10, SETNE_DX10, FRACT, TRUNC, CEIL, RNDNE, FLOOR, MOVA, MOVA_FLOOR,
    MOVA_INT = 24, MOV, NOP, PRED_SETGT_UINT = 30, PRED_SETGE_UINT, PRED_SETE, PRED_SETGT, PRED_SETGE, PRED_SETNE, PRED_SET_INV, PRED_SET_POP, PRED_SET_CLR, PRED_SET_RESTORE,
    PRED_SETE_PUSH, PRED_SETGT_PUSH, PRED_SETGE_PUSH, PRED_SETNE_PUSH, KILLE, KILLGT, KILLGE, KILLNE, AND_INT, OR_INT, XOR_INT, NOT_INT, ADD_INT, SUB_INT, MAX_INT, MIN_INT, MAX_UINT, MIN_UINT,
    SETE_INT, SETGT_INT, SETGE_INT, SETNE_INT, SETGT_UINT, SETGE_UINT, KILLGT_UINT, KILLGE_UINT, PRED_SETE_INT, PRED_SETGT_INT, PRED_SETGE_INT, PRED_SETNE_INT, KILLE_INT, KILLGT_INT,
    KILLGE_INT, KILLNE_INT, PRED_SETE_PUSH_INT, PRED_SETGT_PUSH_INT, PRED_SETGE_PUSH_INT, PRED_SETNE_PUSH_INT, PRED_SETLT_PUSH_INT, PRED_SETLE_PUSH_INT, DOT4, DOT4_IEEE, CUBE, MAX4,
    MOVA_GPR_INT = 96, EXP_IEEE, LOG_CLAMPED, LOG_IEEE, RECIP_CLAMPED, RECIP_FF, RECIP_IEEE, RECIPSQRT_CLAMPED, RECIPSQRT_FF, RECIPSQRT_IEEE, SQRT_IEEE, FLT_TO_INT, INT_TO_FLT, UINT_TO_FLT,
    SIN, COS, ASHR_INT, LSHR_INT, LSHL_INT, MULLO_INT, MULHI_INT, MULLO_UINT, MULHI_UINT, RECIP_INT, RECIP_UINT, FLT_TO_UINT,
};
enum : u32 { MUL_LIT = 12, MULADD = 16, MULADD_IEEE = 20, CNDE = 24, CNDGT, CNDGE, CNDE_INT = 28, CNDGT_INT, CNDGE_INT };

struct Source { u32 sel, chan; bool rel, neg, abs; };
struct Alu {
    bool three; u32 op; Source s[3];
    u32 gpr, chan, omod, index, pred; bool rel, clamp, write, mask, update_pred, last;
    u32 slot;  // 0 to 3, 4: the one of the difficult operations
};
struct Kcache { u32 bank, mode, addr; };

struct Translator {
    const Chip &chip;
    const PartKey &key;
    Shader out;
    const b32 *code;
    u32 words;
    std::string body;
    u32 depth = 1, unique = 0;
    std::set<u32> gprs;
    bool relative = false, uses_pv = false, uses_ps = false, uses_ar = false, uses_p = false, uses_al = false;
    struct Scope { bool loop; u32 ifs, name; };
    std::vector<Scope> scopes;
    std::vector<Attribute> attributes;
    std::map<u32, std::string> params;     // what a vertex gives the pixels, by its semantic
    std::map<u32, std::string> color;
    const char *name = "R";                // its registers'
    std::set<u32> rings;                   // what's read or written in the first ring, by numbers of 4
    u32 written = 0, corners = 0;          // a geometry program's: how much of the second, and how many corners it gives
    bool turns = false;                    // it has loops
    Translator *copy = nullptr;            // the program told at each corner

    Translator(const Chip &c, const PartKey &k, bool copies = false) : chip(c), key(k), code(at<b32>(copies ? k.copy : k.code)), words((copies ? k.copy_size : k.size) / 4) { out.stage = k.stage, name = copies ? "Q" : "R"; }
    void wrong(const std::string &s) { if (out.wrong.empty()) out.wrong = s; }
    void line(const std::string &s) { body.append(depth, '\t'), body += s, body += '\n'; }
    void open(const std::string &s) { line(s), depth++; }
    void close(const char *s = "}") { depth--, line(s); }

    // ---- registers
    std::string gpr(u32 n, u32 chan, bool rel = false, u32 index = 0) {
        gprs.insert(n);
        if (rel) return relative = true, S("%s[%u+%s].%c", name, n, address(index).c_str(), XYZW[chan]);
        return S("%s(%u).%c", name, n, XYZW[chan]);
    }
    std::string address(u32 mode) { if (mode == 4) return uses_al = true, "aL"; return uses_ar = true, mode < 4 ? S("ar.%c", XYZW[mode]) : "0"; }
    static std::string number(u32 v, Type t) {
        if (t == I) return S("%d", (s32)v) == "-2147483648" ? "int(0x80000000u)" : S("%d", (s32)v);
        if (t == U) return S("%uu", v);
        const float f = std::bit_cast<float>(v);
        if (!std::isfinite(f) || (f != 0 && std::abs(f) < 1.2e-38f) || v == 0x80000000) return S("uintBitsToFloat(0x%xu)", v);
        std::string s = S("%.9g", f);
        return s.find_first_of(".e") == std::string::npos ? s + "." : s;
    }
    std::string source(const Source &s, Type t, const Alu &a, const Kcache *k, const u32 *literal) {
        std::string v;
        const u32 n = s.sel;
        bool plain = true;  // (a float so far, whose bits may be asked for)
        const auto block = [&](u32 bank, u32 line_, u32 at0) {
            u32 &most = out.blocks[bank & 15];
            const u32 i = line_ * 16 + at0;
            if (s.rel) return most = 4096, S("b%u[%u+%s].%c", bank, i, address(a.index).c_str(), XYZW[s.chan]);
            return most = std::max(most, i + 1), S("b%u[%u].%c", bank, i, XYZW[s.chan]);
        };
        if (n < 128) v = gpr(n, s.chan, s.rel, a.index);
        else if (n < 160) v = block(k[0].bank, k[0].addr, n - 128);
        else if (n < 192) v = block(k[1].bank, k[1].addr, n - 160);
        else if (n >= 256 && n < 512) {
            out.constants = s.rel ? 256 : std::max(out.constants, n - 255);
            v = s.rel ? S("cf[%u+%s].%c", n - 256, address(a.index).c_str(), XYZW[s.chan]) : S("cf[%u].%c", n - 256, XYZW[s.chan]);
        } else if (n == 254) uses_pv = true, v = S("pv.%c", XYZW[s.chan]);
        else if (n == 255) uses_ps = true, v = "ps";
        else {
            u32 bits = 0;
            switch (n) { case 248: break; case 249: bits = 0x3F800000; break; case 250: bits = 1; break; case 251: bits = ~0u; break; case 252: bits = 0x3F000000; break; case 253: bits = literal[s.chan]; break; default: wrong(S("operand %u", n)); }
            v = number(bits, t), plain = t == F;
        }
        if (plain && t == I) v = "floatBitsToInt(" + v + ")";
        if (plain && t == U) v = "floatBitsToUint(" + v + ")";
        if (s.abs) v = "abs(" + v + ")";
        if (s.neg) v = "(-" + v + ")";
        return v;
    }

    static Alu decode(u32 a, u32 b) {
        Alu x{};
        x.s[0] = {a & 511, a >> 10 & 3, (a >> 9 & 1) != 0, (a >> 12 & 1) != 0, false}, x.s[1] = {a >> 13 & 511, a >> 23 & 3, (a >> 22 & 1) != 0, (a >> 25 & 1) != 0, false};
        x.index = a >> 26 & 7, x.pred = a >> 29 & 3, x.last = a >> 31;
        x.gpr = b >> 21 & 127, x.rel = b >> 28 & 1, x.chan = b >> 29 & 3, x.clamp = b >> 31;
        x.three = b >> 15 & 7;
        if (x.three) x.op = b >> 13 & 31, x.s[2] = {b & 511, b >> 10 & 3, (b >> 9 & 1) != 0, (b >> 12 & 1) != 0, false}, x.write = true;
        else x.op = b >> 7 & 0x7FF, x.s[0].abs = b & 1, x.s[1].abs = b >> 1 & 1, x.mask = b >> 2 & 1, x.update_pred = b >> 3 & 1, x.write = b >> 4 & 1, x.omod = b >> 5 & 3;
        return x;
    }
    static bool only_t(const Alu &a) { return a.three ? a.op >= MUL_LIT && a.op < MULADD : a.op >= EXP_IEEE && a.op <= COS || a.op >= MULLO_INT && a.op <= FLT_TO_UINT; }
    static u32 operands(const Alu &a) {
        if (a.three) return 3;
        switch (a.op) {
            case NOP: case PRED_SET_CLR: return 0;
            case FRACT: case TRUNC: case CEIL: case RNDNE: case FLOOR: case MOVA: case MOVA_FLOOR: case MOVA_INT: case MOV: case NOT_INT: case MOVA_GPR_INT: case PRED_SET_INV: case PRED_SET_RESTORE: return 1;
        }
        return a.op >= EXP_IEEE && a.op <= COS || a.op >= RECIP_INT ? 1 : 2;
    }

    // What one gives, as a float (or the bits of a whole number as one's)
    std::string value(const Alu &a, const Kcache *k, const u32 *l, bool &is_pred, bool &is_kill) {
        const auto s = [&](u32 n, Type t = F) { return source(a.s[n], t, a, k, l); };
        const auto test = [&](const char *op, Type t = F) { return "(" + s(0, t) + op + s(1, t) + ")"; };
        const auto one = [&](const std::string &c) { return c + "?1.:0."; };
        const auto all = [&](const std::string &c) { return "uintBitsToFloat(" + c + "?0xFFFFFFFFu:0u)"; };
        const auto bits = [&](const std::string &v) { return "intBitsToFloat(" + v + ")"; };
        const auto ubits = [&](const std::string &v) { return "uintBitsToFloat(" + v + ")"; };
        const auto pred = [&](const std::string &c, bool whole = false) { is_pred = true, uses_p = true, line("p = " + c + ";"); return whole ? std::string("intBitsToFloat(p?1:0)") : std::string("p?1.:0."); };
        const auto kill = [&](const std::string &c) { is_kill = true, out.discards = true, line("if (" + c + ") discard;"); return std::string("0."); };
        const std::string INF = "3.402823466e38";
        if (a.three) switch (a.op) {
            case MUL_LIT: case MUL_LIT + 1: case MUL_LIT + 2: case MUL_LIT + 3: return S("mul_lit(%s,%s,%s)%s", s(0).c_str(), s(1).c_str(), s(2).c_str(), std::array{"", "*2.", "*4.", "*.5"}[a.op & 3]);
            case MULADD: case MULADD + 1: case MULADD + 2: case MULADD + 3: { const std::string v = "(M(" + s(0) + "," + s(1) + ")+" + s(2) + ")"; return v + std::array{"", "*2.", "*4.", "*.5"}[a.op & 3]; }
            case MULADD_IEEE: case MULADD_IEEE + 1: case MULADD_IEEE + 2: case MULADD_IEEE + 3: { const std::string v = "(" + s(0) + "*" + s(1) + "+" + s(2) + ")"; return v + std::array{"", "*2.", "*4.", "*.5"}[a.op & 3]; }
            case CNDE: return "(" + s(0) + "==0.)?" + s(1) + ":" + s(2);
            case CNDGT: return "(" + s(0) + ">0.)?" + s(1) + ":" + s(2);
            case CNDGE: return "(" + s(0) + ">=0.)?" + s(1) + ":" + s(2);
            case CNDE_INT: return "(" + s(0, I) + "==0)?" + s(1) + ":" + s(2);
            case CNDGT_INT: return "(" + s(0, I) + ">0)?" + s(1) + ":" + s(2);
            case CNDGE_INT: return "(" + s(0, I) + ">=0)?" + s(1) + ":" + s(2);
            default: return wrong(S("operation %u of three", a.op)), "0.";
        }
        switch (a.op) {
            case ADD: return s(0) + "+" + s(1);
            case MUL: return "M(" + s(0) + "," + s(1) + ")";
            case MUL_IEEE: return s(0) + "*" + s(1);
            case MAX: case MAX_DX10: return "max(" + s(0) + "," + s(1) + ")";
            case MIN: case MIN_DX10: return "min(" + s(0) + "," + s(1) + ")";
            case SETE: return one(test("==")); case SETGT: return one(test(">")); case SETGE: return one(test(">=")); case SETNE: return one(test("!="));
            case SETE_DX10: return all(test("==")); case SETGT_DX10: return all(test(">")); case SETGE_DX10: return all(test(">=")); case SETNE_DX10: return all(test("!="));
            case FRACT: return "fract(" + s(0) + ")"; case TRUNC: return "trunc(" + s(0) + ")"; case CEIL: return "ceil(" + s(0) + ")";
            case RNDNE: return "roundEven(" + s(0) + ")"; case FLOOR: return "floor(" + s(0) + ")";
            case MOVA: case MOVA_FLOOR: case MOVA_INT: case MOVA_GPR_INT:
                uses_ar = true, line(S("na.%c = %s;", XYZW[a.chan], a.op == MOVA_INT || a.op == MOVA_GPR_INT ? s(0, I).c_str() : S(a.op == MOVA ? "int(floor(%s+.5))" : "int(floor(%s))", s(0).c_str()).c_str()));
                return "0.";
            case MOV: return s(0);
            case NOP: return "0.";
            case PRED_SETE: case PRED_SETE_PUSH: return pred(test("==")); case PRED_SETGT: case PRED_SETGT_PUSH: return pred(test(">"));
            case PRED_SETGE: case PRED_SETGE_PUSH: return pred(test(">=")); case PRED_SETNE: case PRED_SETNE_PUSH: return pred(test("!="));
            case PRED_SETE_INT: case PRED_SETE_PUSH_INT: return pred(test("==", I), true); case PRED_SETGT_INT: case PRED_SETGT_PUSH_INT: return pred(test(">", I), true);
            case PRED_SETGE_INT: case PRED_SETGE_PUSH_INT: return pred(test(">=", I), true); case PRED_SETNE_INT: case PRED_SETNE_PUSH_INT: return pred(test("!=", I), true);
            case PRED_SETLT_PUSH_INT: return pred(test("<", I), true); case PRED_SETLE_PUSH_INT: return pred(test("<=", I), true);
            case PRED_SETGT_UINT: return pred(test(">", U), true); case PRED_SETGE_UINT: return pred(test(">=", U), true);
            case PRED_SET_CLR: return pred("false"); case PRED_SET_INV: return pred("(" + s(0) + "!=1.)"); case PRED_SET_RESTORE: return pred("(" + s(0) + "!=0.)");
            case KILLE: return kill(test("==")); case KILLGT: return kill(test(">")); case KILLGE: return kill(test(">=")); case KILLNE: return kill(test("!="));
            case KILLE_INT: return kill(test("==", I)); case KILLGT_INT: return kill(test(">", I)); case KILLGE_INT: return kill(test(">=", I)); case KILLNE_INT: return kill(test("!=", I));
            case KILLGT_UINT: return kill(test(">", U)); case KILLGE_UINT: return kill(test(">=", U));
            case AND_INT: return bits(s(0, I) + "&" + s(1, I)); case OR_INT: return bits(s(0, I) + "|" + s(1, I)); case XOR_INT: return bits(s(0, I) + "^" + s(1, I)); case NOT_INT: return bits("~" + s(0, I));
            case ADD_INT: return bits(s(0, I) + "+" + s(1, I)); case SUB_INT: return bits(s(0, I) + "-" + s(1, I));
            case MAX_INT: return bits("max(" + s(0, I) + "," + s(1, I) + ")"); case MIN_INT: return bits("min(" + s(0, I) + "," + s(1, I) + ")");
            case MAX_UINT: return ubits("max(" + s(0, U) + "," + s(1, U) + ")"); case MIN_UINT: return ubits("min(" + s(0, U) + "," + s(1, U) + ")");
            case SETE_INT: return all(test("==", I)); case SETGT_INT: return all(test(">", I)); case SETGE_INT: return all(test(">=", I)); case SETNE_INT: return all(test("!=", I));
            case SETGT_UINT: return all(test(">", U)); case SETGE_UINT: return all(test(">=", U));
            case EXP_IEEE: return "exp2(" + s(0) + ")";
            case LOG_CLAMPED: return "clamp(log2(" + s(0) + "),-" + INF + "," + INF + ")"; case LOG_IEEE: return "log2(" + s(0) + ")";
            case RECIP_CLAMPED: case RECIP_FF: return "clamp(1./" + s(0) + ",-" + INF + "," + INF + ")"; case RECIP_IEEE: return "1./" + s(0);
            case RECIPSQRT_CLAMPED: case RECIPSQRT_FF: return "min(inversesqrt(" + s(0) + ")," + INF + ")"; case RECIPSQRT_IEEE: return "inversesqrt(" + s(0) + ")";
            case SQRT_IEEE: return "sqrt(" + s(0) + ")";
            case FLT_TO_INT: return bits("int(" + s(0) + ")"); case FLT_TO_UINT: return ubits("uint(" + s(0) + ")");
            case INT_TO_FLT: return "float(" + s(0, I) + ")"; case UINT_TO_FLT: return "float(" + s(0, U) + ")";
            case SIN: return "sin(" + s(0) + "*6.28318531)"; case COS: return "cos(" + s(0) + "*6.28318531)";
            case ASHR_INT: return bits(s(0, I) + ">>(" + s(1, I) + "&31)"); case LSHR_INT: return ubits(s(0, U) + ">>(" + s(1, U) + "&31u)"); case LSHL_INT: return bits(s(0, I) + "<<(" + s(1, I) + "&31)");
            case MULLO_INT: return bits(s(0, I) + "*" + s(1, I)); case MULLO_UINT: return ubits(s(0, U) + "*" + s(1, U));
            case MULHI_INT: return bits("mulhi(" + s(0, I) + "," + s(1, I) + ")"); case MULHI_UINT: return ubits("umulhi(" + s(0, U) + "," + s(1, U) + ")");
            case RECIP_INT: return bits("int(4294967296./float(" + s(0, I) + "))"); case RECIP_UINT: return ubits("uint(4294967296./float(" + s(0, U) + "))");
        }
        return wrong(S("operation %u", a.op)), "0.";
    }
    std::string finished(std::string v, const Alu &a) {
        if (a.omod) v = "(" + v + ")" + std::array{"", "*2.", "*4.", "*.5"}[a.omod];
        return a.clamp ? "clamp(" + v + ",0.,1.)" : v;
    }

    // ---- a clause of arithmetic. True: who goes on has changed (p)
    void clause(u32 from, u32 n, const Kcache *k) {
        bool pv_next = false, ps_next = false;
        for (u32 at0 = from, end = from + n; at0 < end;) {
            if (at0 * 2 + 2 > words) return wrong("it goes on beyond its end");
            Alu g[5];
            u32 count = 0, literals = 0;
            bool used[5]{};
            for (bool last = false; !last && count < 5 && at0 < end; at0++, count++) {
                Alu &a = g[count] = decode(__builtin_bswap32(code[2 * at0]), __builtin_bswap32(code[2 * at0 + 1]));
                a.slot = only_t(a) || used[a.chan] ? 4 : a.chan, used[a.slot] = true, last = a.last;
                for (u32 j = 0; j < operands(a); j++) if (a.s[j].sel == 253) literals = std::max(literals, a.s[j].chan / 2 + 1);
            }
            u32 l[4]{};
            for (u32 j = 0; j < literals * 2 && at0 * 2 + j < words; j++) l[j] = __builtin_bswap32(code[2 * at0 + j]);
            at0 += literals;
            // does the next group read what these gave?
            pv_next = ps_next = false;
            for (u32 j = at0; j < end && j < at0 + 5; j++) {
                const Alu a = decode(__builtin_bswap32(code[2 * j]), __builtin_bswap32(code[2 * j + 1]));
                for (u32 i = 0; i < operands(a); i++) pv_next |= a.s[i].sel == 254, ps_next |= a.s[i].sel == 255;
                if (a.last) break;
            }
            group(g, count, k, l, pv_next, ps_next);
        }
    }
    static bool reads(const Alu &a, const Alu &of) {  // what `of` writes
        for (u32 j = 0; j < operands(a); j++) if (a.s[j].sel < 128 && (a.s[j].rel || of.rel || (a.s[j].sel == of.gpr && a.s[j].chan == of.chan))) return true;
        return false;
    }
    void group(Alu *g, u32 count, const Kcache *k, const u32 *l, bool pv_next, bool ps_next) {
        std::vector<std::string> after;
        bool changed = false, moves = false;
        for (u32 n = 0; n < count; n++) {
            Alu &a = g[n];
            if (!a.three && (a.op == DOT4 || a.op == DOT4_IEEE || a.op == CUBE || a.op == MAX4)) {  // four at once, by their places
                const Alu *v[4]{};
                for (u32 j = n; j < count; j++) if (!g[j].three && g[j].op == a.op && g[j].slot < 4) v[g[j].slot] = &g[j];
                if (!v[0] || !v[1] || !v[2] || !v[3]) { wrong("one of four together is missing"); return; }
                const auto s = [&](u32 slot, u32 j) { return source(v[slot]->s[j], F, *v[slot], k, l); };
                const u32 name = unique++;
                if (a.op == CUBE) line(S("vec4 v%u = cube(vec3(%s,%s,%s));", name, s(2, 0).c_str(), s(3, 0).c_str(), s(0, 0).c_str()));
                else if (a.op == MAX4) line(S("float v%u = max(max(%s,%s),max(%s,%s));", name, s(0, 0).c_str(), s(1, 0).c_str(), s(2, 0).c_str(), s(3, 0).c_str()));
                else line(S("float v%u = ", name) + finished(S("%s(vec4(%s,%s,%s,%s),vec4(%s,%s,%s,%s))", a.op == DOT4 ? "D" : "dot", s(0, 0).c_str(), s(1, 0).c_str(), s(2, 0).c_str(), s(3, 0).c_str(), s(0, 1).c_str(), s(1, 1).c_str(), s(2, 1).c_str(), s(3, 1).c_str()), a) + ";");
                for (u32 j = 0; j < 4; j++) {
                    const std::string r = a.op == CUBE ? S("v%u.%c", name, XYZW[j]) : S("v%u", name);
                    if (v[j]->write) after.push_back(gpr(v[j]->gpr, v[j]->chan, v[j]->rel, v[j]->index) + " = " + r + ";");
                    if (pv_next) after.push_back(S("pv.%c = ", XYZW[j]) + r + ";");
                }
                const u32 op = a.op;
                for (u32 j = n; j < count; j++) if (!g[j].three && g[j].op == op && g[j].slot < 4) g[j].op = NOP, g[j].write = false, g[j].slot = 5;
                continue;
            }
            if (a.slot == 5 || (!a.three && a.op == NOP)) continue;
            bool is_pred = false, is_kill = false;
            if (a.pred >= 2 && a.write) {  // only for those who (don't) have it
                uses_p = true;
                const std::string to = gpr(a.gpr, a.chan, a.rel, a.index), v = finished(value(a, k, l, is_pred, is_kill), a);
                const u32 name = unique++;
                line(S("float v%u = %sp?%s:%s;", name, a.pred == 2 ? "!" : "", ("(" + v + ")").c_str(), to.c_str())), after.push_back(to + S(" = v%u;", name));
                continue;
            }
            std::string v = value(a, k, l, is_pred, is_kill);
            if (!a.three && (a.op == MOVA || a.op == MOVA_FLOOR || a.op == MOVA_INT || a.op == MOVA_GPR_INT)) { moves = true; continue; }
            if (is_pred && a.mask) changed = true;
            if (is_kill && !a.write) continue;
            const bool keep = a.slot < 4 ? pv_next : ps_next;
            if (!a.write && !keep) continue;
            v = finished(v, a);
            const std::string to = a.write ? gpr(a.gpr, a.chan, a.rel, a.index) : "", kept = a.slot < 4 ? S("pv.%c", XYZW[a.slot]) : std::string("ps");
            bool now = !is_pred;  // may it be written at once? Not if one of those after it, or pv's and ps's readers, still want what was there
            for (u32 j = n + 1; j < count && now; j++) if (a.write && reads(g[j], a)) now = false;
            if (now && !keep) { line(to + " = " + v + ";"); continue; }
            const u32 name = unique++;
            line(S("float v%u = ", name) + v + ";");
            if (a.write) after.push_back(to + S(" = v%u;", name));
            if (keep) after.push_back(kept + S(" = v%u;", name));
        }
        for (const std::string &s : after) line(s);
        if (moves) line("ar = na;");
        if (changed) narrow();
    }

    // ---- who goes on
    void narrow() {
        if (scopes.empty()) scopes.push_back({false, 0, unique++}), line(S("bool e%u;", scopes.back().name));
        Scope &s = scopes.back();
        line(s.ifs ? S("if (!p) e%u = false;", s.name) : S("e%u = p;", s.name)), open("if (p) {"), s.ifs++;
    }
    void push() { scopes.push_back({false, 0, unique++}), line(S("bool e%u = true;", scopes.back().name)); }
    void pop(u32 n) {
        for (; n--;) {
            if (scopes.empty() || scopes.back().loop) return wrong("it ends more than it began");
            while (scopes.back().ifs) scopes.back().ifs--, close();
            scopes.pop_back();
        }
    }
    void otherwise() {
        if (scopes.empty()) return wrong("an else of nothing");
        Scope &s = scopes.back();
        while (s.ifs) s.ifs--, close();
        line(S("e%u = !e%u;", s.name, s.name)), open(S("if (e%u) {", s.name)), s.ifs = 1;
    }

    // ---- textures
    std::string selected(const char *v, u32 sel) { return sel < 4 ? S("%s.%c", v, XYZW[sel]) : sel == 5 ? "1." : "0."; }
    void texture(u32 a, u32 b, u32 c) {
        const u32 op = a & 31, unit = a >> 8 & 255, src = a >> 16 & 127, dst = b & 127, sampler = c >> 15 & 31;
        const bool src_rel = a >> 23 & 1, dst_rel = b >> 7 & 1;
        const u32 to[4] = {b >> 9 & 7, b >> 12 & 7, b >> 15 & 7, b >> 18 & 7}, from[4] = {c >> 20 & 7, c >> 23 & 7, c >> 26 & 7, c >> 29 & 7};
        const auto in = [&](u32 k) { return from[k] < 4 ? gpr(src, from[k], src_rel) : from[k] == 5 ? std::string("1.") : std::string("0."); };
        if (op == 0 || op == 1) return vertices(a, b, c);
        const auto coord = [&](u32 n) { return n == 1 ? in(0) : S("vec%u(", n) + in(0) + "," + in(1) + (n > 2 ? "," + in(2) : "") + (n > 3 ? "," + in(3) : "") + ")"; };
        if (op == 11 || op == 12) { line(S("%s = ", op == 11 ? "gh" : "gv") + coord(3) + ";"), gradients = true; return; }
        if (unit >= 16) return wrong(S("texture %u", unit));
        const u32 dim = key.dims[unit], kind = key.kinds[unit];
        const bool shadow = op >= 24 && op < 32;
        u32 index = 0;
        for (; index < out.textures.size(); index++) if (const auto &t = out.textures[index]; t.unit == unit && t.sampler == sampler && t.shadow == shadow) break;
        if (index == out.textures.size()) out.textures.push_back({(u8)unit, (u8)sampler, (u8)dim, (u8)kind, shadow});
        const std::string s = S("t%u", index);
        const u32 plain = dim == DIM_1D ? 1 : dim == DIM_3D || dim == DIM_CUBE ? 3 : 2;  // coordinates, without a slice
        const bool array = dim == DIM_1D_ARRAY || dim == DIM_2D_ARRAY;
        std::string at0;
        if (dim == DIM_CUBE) at0 = "cube_way(" + coord(3) + ")";
        else {
            const u32 n = dim == DIM_1D_ARRAY ? 1 : plain == 3 ? 3 : dim == DIM_1D ? 1 : 2;
            at0 = coord(n);
            const u32 normal = b >> 28 & 15;
            if (op >= 15 && !(normal & 1)) at0 = "(" + at0 + S("/%s(textureSize(%s,0)%s))", n == 1 ? "float" : S("vec%u", n).c_str(), s.c_str(), array ? (n == 1 ? ".x" : ".xy") : "");
            if (array) at0 = S("vec%u(", n + 1) + at0 + "," + (n == 1 ? in(1) : in(2)) + ")";
        }
        std::string v;
        const s32 bias = (s32)(b << 4) >> 25;
        s32 off[3] = {(s32)(c << 27) >> 27, (s32)(c << 22) >> 27, (s32)(c << 17) >> 27};
        const bool moved = (off[0] || off[1] || off[2]) && dim != DIM_CUBE;
        const u32 on = dim == DIM_3D ? 3 : dim == DIM_1D || dim == DIM_1D_ARRAY ? 1 : 2;
        const std::string offset = !moved ? "" : on == 1 ? S(",%d", off[0] / 2) : on == 2 ? S(",ivec2(%d,%d)", off[0] / 2, off[1] / 2) : S(",ivec3(%d,%d,%d)", off[0] / 2, off[1] / 2, off[2] / 2);
        const char *const o = moved ? "Offset" : "";
        const bool pixels = out.stage == STAGE_PS;
        if (shadow) {
            const std::string ref = in(3);
            if (array) at0 = S("vec4(") + at0 + "," + ref + ")";
            else if (dim == DIM_CUBE) at0 = "vec4(" + at0 + "," + ref + ")";
            else at0 = "vec3(" + coord(2) + "," + ref + ")";
            const bool lod = op == 25 || op == 27 || !pixels;
            v = lod && !array && dim != DIM_CUBE ? S("vec4(textureLod%s(%s,%s,0.%s))", o, s.c_str(), at0.c_str(), offset.c_str()) : S("vec4(texture%s(%s,%s%s))", o, s.c_str(), at0.c_str(), offset.c_str());
        } else switch (op) {
            case 3: {  // one texel, by whole numbers
                const std::string xy = on == 1 ? "floatBitsToInt(" + in(0) + ")" : S("floatBitsToInt(vec%u(", on) + in(0) + "," + in(1) + (on == 3 ? "," + in(2) : "") + "))";
                if (dim == DIM_2D_MS || dim == DIM_2D_MS_ARRAY) v = S("texelFetch(%s,%s,0)", s.c_str(), xy.c_str());
                else v = S("texelFetch%s(%s,%s,floatBitsToInt(%s)%s)", o, s.c_str(), array ? S("ivec%u(%s,floatBitsToInt(%s))", on + 1, xy.c_str(), in(on).c_str()).c_str() : xy.c_str(), in(3).c_str(), offset.c_str());
                break;
            }
            case 4: v = S("intBitsToFloat(ivec4(ivec3(textureSize(%s,%s)%s),0))", s.c_str(), S("floatBitsToInt(%s)", in(0).c_str()).c_str(), dim == DIM_3D || array ? "" : dim == DIM_1D ? ",1,1" : ",1"); break;
            case 6: v = S("vec4(textureQueryLod(%s,%s),0.,0.)", s.c_str(), (dim == DIM_CUBE ? at0 : coord(on)).c_str()); break;
            case 7: v = S("vec4(dFdx(%s),0.)", coord(3).c_str()); break;
            case 8: v = S("vec4(dFdy(%s),0.)", coord(3).c_str()); break;
            case 15: v = S("textureGather%s(%s,%s%s)", o, s.c_str(), at0.c_str(), offset.c_str()); break;
            case 16: v = pixels ? S("texture%s(%s,%s%s%s)", o, s.c_str(), at0.c_str(), offset.c_str(), bias ? S(",%g", bias / 16.).c_str() : "") : S("textureLod%s(%s,%s,0.%s)", o, s.c_str(), at0.c_str(), offset.c_str()); break;
            case 17: v = S("textureLod%s(%s,%s,%s%s)", o, s.c_str(), at0.c_str(), in(3).c_str(), offset.c_str()); break;
            case 18: v = pixels ? S("texture%s(%s,%s%s,%s)", o, s.c_str(), at0.c_str(), offset.c_str(), in(3).c_str()) : S("textureLod%s(%s,%s,0.%s)", o, s.c_str(), at0.c_str(), offset.c_str()); break;
            case 19: v = S("textureLod%s(%s,%s,0.%s)", o, s.c_str(), at0.c_str(), offset.c_str()); break;
            case 20: case 21: case 22: case 23: {
                const char *const m = on == 1 ? ".x" : on == 3 || dim == DIM_CUBE ? "" : ".xy";
                gradients = true, v = S("textureGrad%s(%s,%s,gh%s,gv%s%s)", o, s.c_str(), at0.c_str(), m, m, offset.c_str());
                break;
            }
            default: wrong(S("texture's operation %u", op)), v = "vec4(0.)";
        }
        if (kind && op != 4 && op != 6 && !shadow) v = (kind == 1 ? "intBitsToFloat(" : "uintBitsToFloat(") + v + ")";
        const u32 name = unique++;
        line(S("vec4 v%u = ", name) + v + ";");
        for (u32 k = 0; k < 4; k++) if (to[k] != 7) line(gpr(dst, k, dst_rel) + " = " + selected(S("v%u", name).c_str(), to[k]) + ";");
    }
    bool gradients = false;
    // A read of a block by an address, as of a vertices' buffer
    void vertices(u32 a, u32 b, u32 c) {
        const u32 buffer = a >> 8 & 255, src = a >> 16 & 127, sel = a >> 24 & 3, dst = b & 127, to[4] = {b >> 9 & 7, b >> 12 & 7, b >> 15 & 7, b >> 18 & 7}, offset = c & 0xFFFF;
        const u32 bank = buffer - 0x80, name = unique++;
        const std::string from = "floatBitsToInt(" + gpr(src, sel, a >> 23 & 1) + ")";
        if (buffer == 0x9F && out.stage == STAGE_GS) {  // a ring
            if (copy) rings.insert(offset / 16), line(S("vec4 v%u = r%u[%s];", name, offset / 16, from.c_str()));
            else line(S("vec4 v%u = g[%s+%u];", name, from.c_str(), offset / 16));
        } else {
            if (buffer < 0x80 || buffer >= 0x90) return wrong(S("a read of the buffer %u", buffer));
            out.blocks[bank] = 4096, line(S("vec4 v%u = b%u[%s+%u];", name, bank, from.c_str(), offset / 16));
        }
        for (u32 k = 0; k < 4; k++) if (to[k] != 7) line(gpr(dst, k, b >> 7 & 1) + " = " + selected(S("v%u", name).c_str(), to[k]) + ";");
    }

    // ---- what it gives
    void give(u32 a, u32 b) {
        const u32 base = a & 0x1FFF, type = a >> 13 & 3, reg = a >> 15 & 127, burst = (b >> 17 & 15) + 1, sel[4] = {b & 7, b >> 3 & 7, b >> 6 & 7, b >> 9 & 7};
        for (u32 n = 0; n < burst; n++) {
            const auto v = [&](u32 k) { return sel[k] < 4 ? gpr(reg + n, sel[k], a >> 22 & 1) : sel[k] == 5 ? std::string("1.") : std::string("0."); };
            const std::string all = "vec4(" + v(0) + "," + v(1) + "," + v(2) + "," + v(3) + ")";
            const u32 to = base + n;
            if (type == 0) {
                if (to == 61) { line("gl_FragDepth = " + v(0) + ";"), out.outputs |= 256; continue; }
                if (to >= 8) { wrong(S("a pixel's export %u", to)); continue; }
                out.outputs |= 1 << to;
                if (sel[0] == 7 && sel[1] == 7 && sel[2] == 7 && sel[3] == 7) continue;
                line(S("o%u = ", to) + all + ";");
            } else if (type == 1) {
                if (to == 60) line(key.window ? "gl_Position = vec4(" + v(0) + " / 4096. - 1., 1. - " + v(1) + " / 4096., " + v(2) + " * 2. - 1., 1.);" : "gl_Position = " + all + ";");
                else if (to == 61) { if (chip.context[R_VS_OUT_CNTL] >> 16 & 1) line("gl_PointSize = " + v(0) + ";"); }
                else if (to == 62 || to == 63) for (u32 k = 0; k < 4; k++) if (chip.context[R_VS_OUT_CNTL] >> ((to - 62) * 4 + k) & 1) clips = std::max(clips, (to - 62) * 4 + k + 1), line(S("gl_ClipDistance[%u] = ", (to - 62) * 4 + k) + v(k) + ";");
            } else if (type == 2 && to < 40) {
                const u32 semantic = chip.context[R_VS_OUT_ID + to / 4] >> to % 4 * 8 & 255;
                if (semantic != 255) params[semantic] = "", line(S("p%u = ", semantic) + all + ";");  // (255: nobody's)
            }
        }
    }
    u32 clips = 0;
    void to_ring(u32 a, u32 b) {
        const u32 base = a & 0x1FFF, type = a >> 13 & 3, reg = a >> 15 & 127, each = (a >> 30) + 1, burst = (b >> 17 & 15) + 1, mask = b >> 12 & 15;
        if (out.stage != STAGE_GS && (!key.ring || type)) return wrong("a ring of nobody");
        if (type > 1 || each != 4 || base & 3) return wrong("a write to a ring of another kind");
        for (u32 n = 0; n < burst; n++) {
            const u32 to = base / 4 + n;
            std::string place = S("r%u", to);
            if (out.stage == STAGE_GS) place = S("g[%u", to) + (type ? "+floatBitsToInt(" + gpr(a >> 23 & 127, 0) + ")" : "") + "]", written = std::max(written, to + 1);
            else if (to >= 32) { wrong("too much for a ring"); continue; } else rings.insert(to);
            for (u32 k = 0; k < 4; k++) if (mask >> k & 1) line(place + S(".%c = ", XYZW[k]) + gpr(reg + n, k, a >> 22 & 1) + ";");
        }
    }
    void corner() {
        if (!copy) return wrong("a corner of nobody");
        corners++, open("{");
        body += copy->body, close(), line("EmitVertex();"), line(S("at += %u;", (u32)chip.context[R_GS_VERT_ITEMSIZE] / 4));
    }

    // ---- the flow
    void run() {
        for (u32 pc = 0, end = words / 2;; pc++) {
            if (pc >= end) return wrong("it has no end");
            const u32 a = __builtin_bswap32(code[2 * pc]), b = __builtin_bswap32(code[2 * pc + 1]);
            if (b >> 29 & 1) {  // arithmetic
                const u32 op = b >> 26 & 15, count = (b >> 18 & 127) + 1;
                const Kcache k[2] = {{a >> 22 & 15, a >> 30, b >> 2 & 255}, {a >> 26 & 15, b & 3, b >> 10 & 255}};
                if (op == 9) push();
                const u32 before = scopes.empty() ? 0 : scopes.back().ifs;
                clause(a & 0x3FFFFF, count, k);
                switch (op) {
                    case 8: case 9: break;
                    case 10: pop(1); break;
                    case 11: pop(2); break;
                    case 13: case 14: {  // those left out go on with the loop's next turn, or leave it
                        Scope &s = scopes.back();
                        if (scopes.empty() || s.ifs == before) { wrong("a break of nobody"); break; }
                        while (s.ifs > before) s.ifs--, close();
                        line(S("if (!e%u) %s;", s.name, op == 13 ? "continue" : "break"));
                        break;
                    }
                    case 15: otherwise(); break;
                    default: wrong(S("a clause of the kind %u", op));
                }
                continue;  // (these can't be the last)
            }
            const u32 op = b >> 23 & 127, count = ((b >> 10 & 7) | (b >> 19 & 1) << 3) + 1, pops = b & 7;
            switch (op) {
                case 0: break;
                case 1: case 2: case 3:
                    for (u32 k = 0; k < count; k++) {
                        const b32 *w = code + 2 * a + 4 * k;
                        if (2 * a + 4 * k + 4 > words) { wrong("it reads beyond its end"); break; }
                        const u32 x = __builtin_bswap32(w[0]), y = __builtin_bswap32(w[1]), z = __builtin_bswap32(w[2]);
                        if (op == 1) texture(x, y, z); else vertices(x, y, z);
                    }
                    break;
                case 4: case 6: case 7: {
                    const u32 name = unique++;
                    scopes.push_back({true, 0, name}), turns = true;
                    line(S("bool e%u = true;", name));
                    if (op == 6) open("while (true) {");
                    else {
                        const u32 c = chip.loop[out.stage * 32 + (b >> 3 & 31)];
                        uses_al = true, line(S("aL = %u;", c >> 12 & 0xFFF)), open(S("for (int n%u = 0; n%u < %u; n%u++, aL += %u) {", name, name, c & 0xFFF, name, c >> 24));
                    }
                    line(S("e%u = true;", name));
                    break;
                }
                case 5:
                    while (!scopes.empty() && !scopes.back().loop) pop(1);
                    if (scopes.empty()) return wrong("a loop's end alone");
                    while (scopes.back().ifs) scopes.back().ifs--, close();
                    close(), scopes.pop_back();
                    break;
                case 8: line("continue;"); break;
                case 9: line("break;"); break;
                case 10: break;  // (a jump over what nobody does)
                case 11: push(); break;
                case 13: otherwise(); break;
                case 14: pop(std::max(1u, pops)); break;
                case 19: break;  // (what's read of the vertices is there from the beginning)
                case 21: corner(); break;
                case 22: corner(), line("EndPrimitive();"); break;
                case 23: line("EndPrimitive();"); break;
                case 24: line("discard;"), out.discards = true; break;
                case 38: to_ring(a, b); break;
                case 39: case 40: give(a, b); break;
                default: wrong(S("a flow instruction of the kind %u", op));
            }
            if (b >> 21 & 1) break;
        }
        while (!scopes.empty()) { while (scopes.back().ifs) scopes.back().ifs--, close(); if (scopes.back().loop) close(); scopes.pop_back(); }
    }

    // ---- all together
    std::string registers() {
        const char *const exact = out.stage != STAGE_PS ? "precise " : "";
        std::string s;
        if (relative) {
            u32 most = 0;
            for (u32 g : gprs) most = std::max(most, g + 1);
            s += S("\t%svec4 %s[%u];\n\tfor (int k = 0; k < %u; k++) %s[k] = vec4(0.);\n", exact, name, std::min(128u, most + 16), std::min(128u, most + 16), name);
        } else for (u32 g : gprs) s += S("\t%svec4 %s%u = vec4(0.);\n", exact, name, g);
        if (uses_pv) s += S("\t%svec4 pv = vec4(0.);\n", exact);
        if (uses_ps) s += S("\t%sfloat ps = 0.;\n", exact);
        if (uses_ar) s += "\tivec4 ar = ivec4(0), na = ivec4(0);\n";
        if (uses_p) s += "\tbool p = false;\n";
        if (uses_al) s += "\tint aL = 0;\n";
        if (gradients) s += "\tvec3 gh = vec3(0.), gv = vec3(0.);\n";
        return s;
    }
    void make_copy() {
        run(), gprs.insert(0);
        body = registers() + "\tQ(0).x = intBitsToFloat(at);\n" + body;
        if (out.constants || !out.textures.empty()) wrong("a copy's program that reads");
    }
    void make() {
        run();
        std::string h;
        for (u32 k = 0; k < 16; k++) if (out.blocks[k]) h += S("BLOCK(%u) uniform B%u { vec4 b%u[%u]; };\n", k, k, k, out.blocks[k]);
        if (out.constants) h += S("BLOCK(15) uniform C { vec4 cf[%u]; };\n", out.constants);
        static const char *const k_dim[8] = {"1D", "2D", "3D", "Cube", "1DArray", "2DArray", "2DMS", "2DMSArray"};
        for (u32 k = 0; k < out.textures.size(); k++) {
            const auto &t = out.textures[k];
            h += S("TEXTURE(%u) uniform %ssampler%s%s t%u;\n", k, t.shadow || !t.kind ? "" : t.kind == 1 ? "i" : "u", k_dim[t.dim & 7], t.shadow ? "Shadow" : "", k);
        }
        std::string first;
        if (out.stage == STAGE_VS) {
            const u32 n = std::min(32u, [&] { u32 k = 0; while (k < 32 && chip.context[R_SEMANTIC + k] != 0xFFFFFFFF) k++; return k; }());
            std::set<u32> seen;
            for (u32 k = 0; k < n; k++) {
                const u32 semantic = chip.context[R_SEMANTIC + k] & 255;
                if (!gprs.contains(k + 1) && !relative) continue;
                const auto f = std::find_if(attributes.begin(), attributes.end(), [&](const Attribute &a) { return a.location == semantic; });
                if (f == attributes.end() || seen.contains(semantic)) { gprs.insert(k + 1); continue; }
                seen.insert(semantic);
                const u32 kind = f->format >> 8 & 15;
                const bool whole = attribute_is_int(f->format);
                h += S("layout(location=%u) in %s a%u;\n", semantic, whole ? (kind == 3 ? "ivec4" : "uvec4") : "vec4", semantic), gprs.insert(k + 1);
                std::string v;
                for (u32 c = 0; c < 4; c++) {
                    const u32 sel = f->sel >> (24 - 8 * c) & 7;
                    const std::string one = whole && sel == 5 ? "intBitsToFloat(1)" : selected(S("a%u", semantic).c_str(), sel);
                    v += (c ? "," : "") + (whole && sel < 4 ? S(kind == 3 ? "intBitsToFloat(%s)" : "uintBitsToFloat(%s)", one.c_str()) : one);
                }
                first += S("\tR(%u) = vec4(%s);\n", k + 1, v.c_str());
            }
            if (gprs.contains(0) || relative) first += "\tR(0) = vec4(intBitsToFloat(gl_VertexID),0.,0.,intBitsToFloat(gl_InstanceID));\n", gprs.insert(0);
            for (u32 k : rings) h += S("layout(location=%u) out vec4 r%u;\n", k, k);
            for (const auto &[semantic, x] : params) h += S("layout(location=%u) out vec4 p%u;\n", semantic & 31, semantic);
            h += "out gl_PerVertex { vec4 gl_Position; float gl_PointSize;" + (clips ? S(" float gl_ClipDistance[%u];", clips) : std::string()) + " };\n";
        } else if (out.stage == STAGE_GS) {
            static const char *const k_in[6] = {"points", "points", "lines", "triangles", "lines_adjacency", "triangles_adjacency"}, *const k_out[4] = {"points", "line_strip", "triangle_strip", "triangle_strip"};
            const u32 item = chip.context[R_GS_VERT_ITEMSIZE] / 4, most = std::max(1u, turns ? std::min(64u, 1024 / (4 + 4 * (u32)copy->params.size())) : corners);
            if (!item || chip.context[R_GS_VERT_ITEMSIZE] & 3) wrong("corners of no size");
            for (u32 k : rings) h += S("layout(location=%u) in vec4 r%u[];\n", k, k);
            for (const auto &[semantic, x] : copy->params) h += S("layout(location=%u) out vec4 p%u;\n", semantic & 31, semantic);
            h += "out gl_PerVertex { vec4 gl_Position; float gl_PointSize;" + (copy->clips ? S(" float gl_ClipDistance[%u];", copy->clips) : std::string()) + " };\n";
            h += S("layout(%s) in;\nlayout(%s, max_vertices = %u) out;\n", k_in[key.shape], k_out[chip.context[R_GS_OUT] & 3], most);
            h += copy->relative ? "#define Q(n) Q[n]\n" : "#define Q(n) Q##n\n";
            first += S("\tint at = 0;\n\tvec4 g[%u];\n", std::max({written, most * item, 1u}));
            // (the registers begin with which of the shape's vertices there are, where the console's has where each one's part of the ring is)
            if (gprs.contains(0) || relative) first += "\tR(0) = vec4(intBitsToFloat(0),intBitsToFloat(1),intBitsToFloat(gl_PrimitiveIDIn),intBitsToFloat(2));\n", gprs.insert(0);
            if (key.shape > 3 && (gprs.contains(1) || relative)) first += "\tR(1) = vec4(intBitsToFloat(3),intBitsToFloat(4),intBitsToFloat(5),0.);\n", gprs.insert(1);
        } else if (out.stage == STAGE_PS) {
            const u32 c0 = chip.context[R_PS_IN_CONTROL_0], c1 = chip.context[R_PS_IN_CONTROL_1];
            std::set<u32> seen;
            for (u32 k = 0; k < (c0 & 63); k++) {
                const u32 r = chip.context[R_PS_INPUT + k], semantic = r & 255;
                if (!gprs.contains(k) && !relative) continue;
                if (semantic == 255) {  // (nobody gives it: a number that's always the same)
                    static const char *const k_usual[4] = {"0.,0.,0.,0.", "0.,0.,0.,1.", "1.,1.,1.,0.", "1.,1.,1.,1."};
                    first += S("\tR(%u) = vec4(%s);\n", k, k_usual[r >> 8 & 3]), gprs.insert(k);
                    continue;
                }
                if (!seen.contains(semantic)) h += S("layout(location=%u) %sin vec4 i%u;\n", semantic & 31, r >> 10 & 1 ? "flat " : r >> 12 & 1 ? "noperspective " : r >> 11 & 1 ? "centroid " : "", semantic), seen.insert(semantic);
                first += S("\tR(%u) = i%u;\n", k, semantic), gprs.insert(k);
            }
            if (c0 >> 8 & 1) if (const u32 n = c0 >> 10 & 31; gprs.contains(n)) first += S("\tR(%u) = vec4(gl_FragCoord.xyz, 1./gl_FragCoord.w);\n", n);
            if (c1 >> 8 & 1) if (const u32 n = c1 >> 12 & 31; gprs.contains(n)) first += S("\tR(%u).%c = %s;\n", n, XYZW[c1 >> 9 & 3], c1 >> 11 & 1 ? "intBitsToFloat(gl_FrontFacing?-1:0)" : "gl_FrontFacing?1.:-1.");
            for (u32 k = 0; k < 8; k++) if (out.outputs >> k & 1) h += S("layout(location=%u) out vec4 o%u;\n", k, k);
            if (key.alpha != 7 && out.outputs & 1) {
                static const char *const k_test[8] = {"false", "<", "==", "<=", ">", "!=", ">=", "true"};
                h += "OURS uniform Ours { vec4 u_alpha; };\n", out.discards = true;
                body += key.alpha ? S("\tif (!(o0.w %s u_alpha.x)) discard;\n", k_test[key.alpha]) : std::string("\tdiscard;\n");
            }
        }
        // A thing's drawn by several programs, one over another, and their places have to come out the same to the last bit: `precise`, or each one's products and sums
        // are joined its own way, and pieces of the second fall under the first
        h += relative ? "#define R(n) R[n]\n" : "#define R(n) R##n\n";
        std::string s = "void main() {\n" + registers();
        if (out.stage == STAGE_PS) for (u32 k = 0; k < 8; k++) if (out.outputs >> k & 1) s += S("\to%u = vec4(0.);\n", k);
        out.glsl = h + s + first + body + "}\n";
    }
};
}  // namespace

bool attribute_is_int(u32 format) { const u32 kind = format >> 8 & 15; return kind == 1 || kind == 3; }
bool read_fetch(u32 program, std::vector<Attribute> &to) {  // what it reads, from its code
    to.clear();
    if (!program) return false;
    const u32 *const w = at<u32>(program);
    static const u8 k_format[64] = {0, 0, 1, 0, 0, 2, 3, 4, 0, 0, 0, 0, 0, 5, 6, 7, 8, 0, 0, 0, 0, 0, 9, 0, 0, 11, 10, 0, 0, 12, 13, 14, 15, 0, 18, 19, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 16, 17};
    for (u32 k = 0; k < 8; k++) {
        const u32 at0 = w[2 * k] & 0xFFFFFF, h = w[2 * k + 1], what = h >> 23 & 127;
        if (what == 20 || (what != 2 && what != 3 && what != 0)) break;
        if (what) for (u32 j = 0, n = (h >> 10 & 7 | h >> 16 & 8) + 1; j < n; j++) {
            const u32 *p = w + 2 * at0 + 4 * j, num = p[1] >> 28 & 3, sign = p[1] >> 30 & 1;
            if ((p[0] & 31) != 1) return false;
            to.push_back({p[1] & 255, (p[0] >> 8 & 255) - 0xA0, p[2] & 0xFFFF, k_format[p[1] >> 22 & 63] | (num == 1 ? 1 : num == 2 ? 8 : 0) << 8 | sign << 9,
                          (p[1] >> 9 & 7) << 24 | (p[1] >> 12 & 7) << 16 | (p[1] >> 15 & 7) << 8 | (p[1] >> 18 & 7), p[2] >> 16 & 3, (p[0] >> 5 & 3) == 1});
        }
        if (h >> 21 & 1) break;
    }
    return !to.empty();
}
void shader_textures(const Chip &c, PartKey &k) {
    for (u32 n = 0; n < 16; n++) {
        const u32 *r = c.resource + (RES_BASE[k.stage] + n) * 7;
        k.dims[n] = r[6] >> 30 == 2 ? r[0] & 7 : DIM_2D;
        k.kinds[n] = r[6] >> 30 == 2 && (r[4] >> 8 & 3) == 1 ? (r[4] & 3) == 1 ? 1 : 2 : 0;
        if (const u32 f = r[1] >> 26; f == 17 || f == 18 || f == 19 || f == 20 || f == 28) k.kinds[n] = 0;  // (depth, which is read as it is)
    }
}
Shader translate_shader(const Chip &c, const PartKey &k) {
    Translator t(c, k);
    Translator copy(c, k, true);
    if (k.stage == STAGE_VS) read_fetch(c.context[R_PGM_FS] << 8, t.attributes);
    if (k.stage == STAGE_GS) copy.make_copy(), t.copy = &copy, t.wrong(copy.out.wrong);
    t.make();
    return std::move(t.out);
}
