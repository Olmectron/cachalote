// AArch64 instructions as the words they are: only those translate.cpp uses (Toronja Loader's port/translator/a64.h, with what PowerPC
// needs added below; tests/ checks them by running them).
#pragma once
#include <cstdint>

namespace a64 {

using u32 = uint32_t;

constexpr u32 ZR = 31, SP = 31;
constexpr u32 X = 1u << 31;  // or'ed into an instruction's word: the 64-bit form

enum Cond : u32 { EQ, NE, HS, LO, MI, PL, VS, VC, HI, LS, GE, LT, GT, LE };
enum Shift : u32 { LSL, LSR, ASR, ROR };
enum Ext : u32 { UXTB, UXTH, UXTW, UXTX, SXTB, SXTH, SXTW };

// a 32-bit logical immediate (immr << 16 | imms << 10), or ~0 when v isn't one
constexpr u32 bitmask(u32 v) {
    if (!v || !~v) return ~0u;
    for (u32 e = 2; e <= 32; e *= 2) {
        const u32 m = e == 32 ? ~0u : (1u << e) - 1, p = v & m;
        bool same = true;
        for (u32 k = 0; k < 32; k += e) same = same && (v >> k & m) == p;
        if (!same) continue;
        for (u32 r = 0; r < e; r++) {
            const u32 q = r ? ((p << r | p >> (e - r)) & m) : p;  // (p rotated left r: ones from bit 0 up, it was rotated right r)
            if (q && !(q & (q + 1))) {
                u32 ones = 0;
                for (u32 t = q; t; t >>= 1) ones++;
                return r << 16 | (((~(e * 2 - 1) & 0x3F) | (ones - 1)) & 0x3F) << 10;
            }
        }
        return ~0u;
    }
    return ~0u;
}

constexpr u32 rrr(u32 op, u32 d, u32 n, u32 m) { return op | m << 16 | n << 5 | d; }
constexpr u32 rr(u32 op, u32 d, u32 n) { return op | n << 5 | d; }

constexpr u32 movz(u32 d, u32 v, u32 hw = 0) { return 0x52800000 | hw << 21 | v << 5 | d; }
constexpr u32 movn(u32 d, u32 v, u32 hw = 0) { return 0x12800000 | hw << 21 | v << 5 | d; }
constexpr u32 movk(u32 d, u32 v, u32 hw = 0) { return 0x72800000 | hw << 21 | v << 5 | d; }

// data processing: with a shifted register...
enum Dp : u32 {
    AND = 0x0A000000, BIC = 0x0A200000, ORR = 0x2A000000, ORN = 0x2A200000, EOR = 0x4A000000, ANDS = 0x6A000000, BICS = 0x6A200000,
    ADD = 0x0B000000, ADDS = 0x2B000000, SUB = 0x4B000000, SUBS = 0x6B000000,
    ADC = 0x1A000000, ADCS = 0x3A000000, SBC = 0x5A000000, SBCS = 0x7A000000,
    LSLV = 0x1AC02000, LSRV = 0x1AC02400, ASRV = 0x1AC02800, RORV = 0x1AC02C00,
};
constexpr u32 dp(u32 op, u32 d, u32 n, u32 m, u32 shift = LSL, u32 by = 0) { return op | shift << 22 | m << 16 | by << 10 | n << 5 | d; }
constexpr u32 mov(u32 d, u32 m) { return dp(ORR, d, ZR, m); }
// ... with a constant (ADD, SUB and their S forms: 12 bits, also 12 bits up)
constexpr bool add_imm_ok(u32 v) { return v < 4096 || (!(v & 0xFFF) && v >> 12 < 4096); }
constexpr u32 add_imm(u32 op, u32 d, u32 n, u32 v) {
    return op + 0x06000000 | (v < 4096 ? v << 10 : 1u << 22 | (v >> 12) << 10) | n << 5 | d;
}
constexpr u32 logic_imm(u32 op, u32 d, u32 n, u32 v) { return (op & 0x60000000) | 0x12000000 | bitmask(v) | n << 5 | d; }  // AND ORR EOR ANDS
// ... with an extended register
constexpr u32 add_ext(u32 op, u32 d, u32 n, u32 m, u32 ext) { return op | 1 << 21 | m << 16 | ext << 13 | n << 5 | d; }

constexpr u32 bfm(u32 op, u32 d, u32 n, u32 immr, u32 imms) { return op | immr << 16 | imms << 10 | n << 5 | d; }
constexpr u32 ubfx(u32 d, u32 n, u32 lsb, u32 w) { return bfm(0x53000000, d, n, lsb, lsb + w - 1); }
constexpr u32 sbfx(u32 d, u32 n, u32 lsb, u32 w) { return bfm(0x13000000, d, n, lsb, lsb + w - 1); }
constexpr u32 bfxil(u32 d, u32 n, u32 lsb, u32 w) { return bfm(0x33000000, d, n, lsb, lsb + w - 1); }
constexpr u32 bfi(u32 d, u32 n, u32 lsb, u32 w) { return bfm(0x33000000, d, n, (32 - lsb) & 31, w - 1); }
constexpr u32 extr(u32 d, u32 n, u32 m, u32 lsb) { return 0x13800000 | m << 16 | lsb << 10 | n << 5 | d; }
constexpr u32 shift_imm(u32 t, u32 d, u32 n, u32 by) {
    return t == LSL ? bfm(0x53000000, d, n, (32 - by) & 31, 31 - by) : t == LSR ? bfm(0x53000000, d, n, by, 31) : t == ASR ? bfm(0x13000000, d, n, by, 31) : extr(d, n, n, by);
}
constexpr u32 lslx(u32 d, u32 n, u32 by) { return bfm(0xD3400000, d, n, (64 - by) & 63, 63 - by); }
constexpr u32 lsrx(u32 d, u32 n, u32 by) { return bfm(0xD3400000, d, n, by, 63); }
constexpr u32 asrx(u32 d, u32 n, u32 by) { return bfm(0x93400000, d, n, by, 63); }
constexpr u32 sxtw(u32 d, u32 n) { return bfm(0x93400000, d, n, 0, 31); }
constexpr u32 uxth(u32 d, u32 n) { return ubfx(d, n, 0, 16); }
constexpr u32 sxth(u32 d, u32 n) { return sbfx(d, n, 0, 16); }
constexpr u32 sxtb(u32 d, u32 n) { return sbfx(d, n, 0, 8); }

constexpr u32 csel(u32 d, u32 n, u32 m, u32 c) { return 0x1A800000 | m << 16 | c << 12 | n << 5 | d; }
constexpr u32 cset(u32 d, u32 c) { return 0x1A800400 | ZR << 16 | (c ^ 1) << 12 | ZR << 5 | d; }
constexpr u32 madd(u32 d, u32 n, u32 m, u32 a) { return 0x1B000000 | m << 16 | a << 10 | n << 5 | d; }
constexpr u32 mull(bool sgn, u32 d, u32 n, u32 m, u32 a = ZR) { return (sgn ? 0x9B200000 : 0x9BA00000) | m << 16 | a << 10 | n << 5 | d; }
constexpr u32 CLZ = 0x5AC01000, REV = 0x5AC00800, REV16 = 0x5AC00400;
constexpr u32 mrs_nzcv(u32 t) { return 0xD53B4200 | t; }
constexpr u32 msr_nzcv(u32 t) { return 0xD51B4200 | t; }

// memory
enum Mem : u32 {  // the register-offset form's size, direction and register file
    STRB = 0x38200800, LDRB = 0x38600800, LDRSB = 0x38E00800, STRH = 0x78200800, LDRH = 0x78600800, LDRSH = 0x78E00800,
    STR = 0xB8200800, LDR = 0xB8600800, STRS = 0xBC200800, LDRS = 0xBC600800,
};
constexpr u32 mem_w(u32 op, u32 t, u32 n, u32 m) { return op | m << 16 | 2 << 13 | n << 5 | t; }  // [xn, wm, uxtw]
constexpr u32 mem_x(u32 op, u32 t, u32 n, u32 m) { return op | m << 16 | 3 << 13 | n << 5 | t; }  // [xn, xm]
constexpr u32 mem_at(u32 op, u32 t, u32 n, u32 off) { return (op & 0xFFC00000) | 1 << 24 | off / 4 << 10 | n << 5 | t; }  // STR LDR STRS LDRS: [xn, #off]
constexpr u32 ldrx(u32 t, u32 n, u32 off) { return 0xF9400000 | off / 8 << 10 | n << 5 | t; }
constexpr u32 strx(u32 t, u32 n, u32 off) { return 0xF9000000 | off / 8 << 10 | n << 5 | t; }
constexpr u32 pair(u32 op, u32 t, u32 t2, u32 n, u32 off) {  // STR LDR STRS LDRS: ldp, stp
    return (op & 1u << 26 ? 0x2D000000 : 0x29000000) | (op & 1 << 22) | off / 4 << 15 | t2 << 10 | n << 5 | t;
}
constexpr u32 pair8(bool d, bool load, u32 t, u32 t2, u32 n, u32 off) {  // x or d registers
    return (d ? 0x6D000000 : 0xA9000000) | (u32)load << 22 | off / 8 << 15 | t2 << 10 | n << 5 | t;
}

// branches (their distances are put in later)
constexpr u32 BR = 0xD61F0000, RET = 0xD65F03C0, B_ = 0x14000000, BL = 0x94000000, BCOND = 0x54000000, CBZ = 0x34000000, CBNZ = 0x35000000,
              ADR = 0x10000000, ADRP = 0x90000000, NOP = 0xD503201F;

// floating point: s registers, or d ones with D
constexpr u32 D = 1 << 22;
enum Fp : u32 {
    FMUL = 0x1E200800, FDIV = 0x1E201800, FADD = 0x1E202800, FSUB = 0x1E203800, FNMUL = 0x1E208800,
    FRINTP = 0x1E24C000, FRINTM = 0x1E254000, FRINTZ = 0x1E25C000,
    FMOV = 0x1E204000, FABS = 0x1E20C000, FNEG = 0x1E214000, FSQRT = 0x1E21C000, FCMP = 0x1E202000, FCMPZ = 0x1E202008,
    FCVT_SD = 0x1E624000, FCVT_DS = 0x1E22C000, SCVTF = 0x1E220000, UCVTF = 0x1E230000,
    FCVTNS = 0x1E200000, FCVTPS = 0x1E280000, FCVTMS = 0x1E300000, FCVTZS = 0x1E380000,  // (+ 0x10000: to unsigned)
    FMOV_WS = 0x1E260000, FMOV_SW = 0x1E270000,  // a w register from an s one, an s one from a w one
};
constexpr u32 ins_s(u32 d, u32 i, u32 n, u32 j) { return 0x6E000400 | (i << 3 | 4) << 16 | j << 2 << 11 | n << 5 | d; }  // mov vd.s[i], vn.s[j]
constexpr u32 imm_2s(u32 d, u32 imm8) { return 0x0F00F400 | (imm8 >> 5) << 16 | (imm8 & 31) << 5 | d; }  // fmov vd.2s, #imm: 0x40 to 0x70 are an eighth to one, 0 to 0x30 are two to sixteen
constexpr u32 dup_s1(u32 d, u32 n) { return 0x5E0C0400 | n << 5 | d; }                                                // mov sd, vn.s[1]

// ---- added for PowerPC
constexpr u32 BLR = 0xD63F0000, TBZ = 0x36000000, TBNZ = 0x37000000, REVX = 0xDAC00C00;
constexpr u32 tb(u32 op, u32 t, u32 bit) { return op | (bit & 31) << 19 | t; }

// a plain load or store by the size of what moves (0 to 3) or a floating point register (F | 2, 3; Q for 16 bytes)
constexpr u32 F = 8, Q = 16;
constexpr u32 ls_base(bool load, u32 k) {
    return k == Q ? (load ? 0x3CC00000 : 0x3C800000) : (k & 3) << 30 | 0x38000000 | (k & F ? 1u << 26 : 0) | (load ? 1u << 22 : 0);
}
constexpr u32 ls_shift(u32 k) { return k == Q ? 4 : k & 3; }
constexpr bool ls_off_ok(u32 k, int32_t off) { return (off >= -256 && off < 256) || (off >= 0 && !(off & ((1 << ls_shift(k)) - 1)) && off >> ls_shift(k) < 4096); }
constexpr u32 ls(bool load, u32 k, u32 t, u32 n, int32_t off) {  // [xn, #off]
    if (off >= 0 && !(off & ((1 << ls_shift(k)) - 1))) return ls_base(load, k) | 1 << 24 | (u32)off >> ls_shift(k) << 10 | n << 5 | t;
    return ls_base(load, k) | ((u32)off & 0x1FF) << 12 | n << 5 | t;
}
constexpr u32 ls_idx(bool load, u32 k, u32 t, u32 n, u32 m) { return ls_base(load, k) | 1 << 21 | m << 16 | 2 << 13 | 2 << 10 | n << 5 | t; }  // [xn, wm, uxtw]
constexpr u32 ldrsh_u(u32 t, u32 n) { return 0x79C00000 | n << 5 | t; }

constexpr u32 fmadd(u32 op, u32 d, u32 n, u32 m, u32 a) { return op | m << 16 | a << 10 | n << 5 | d; }
constexpr u32 FMADD = 0x1F400000, FMSUB = 0x1F408000, FNMADD = 0x1F600000, FNMSUB = 0x1F608000;  // of d registers
constexpr u32 fcsel(u32 d, u32 n, u32 m, u32 c) { return 0x1E600C00 | m << 16 | c << 12 | n << 5 | d; }
constexpr u32 ins_d(u32 d, u32 i, u32 n, u32 j) { return 0x6E080400 | i << 20 | j << 14 | n << 5 | d; }  // mov vd.d[i], vn.d[j]
constexpr u32 INS_DX = 0x4E081C00, FMOV_XD = 0x9E660000, FMOV_DX = 0x9E670000, DUP_2D = 0x4E080400, DUP_2S = 0x0E040400;
constexpr u32 FCVTL = 0x0E617800, FCVTN = 0x0E616800, VMOV = 0x4EA01C00;  // 2s to 2d, 2d to 2s; (VMOV: orr, the source twice)
// (2s: << 9; 2s to 2d, unsigned: << 20; 2d to 2s: >> 29; 2d: == 0; and, orr of whole registers)
constexpr u32 SHL_9 = 0x0F295400, USHLL_20 = 0x2F34A400, SHRN_29 = 0x0F238400, VFCMEQ0 = 0x4EE0D800, VAND = 0x4E201C00, VORR = 0x4EA01C00;
constexpr u32 MSR_FPCR = 0xD51B4400;  // msr fpcr, x0
constexpr u32 vmov(u32 d, u32 n) { return VMOV | n << 16 | n << 5 | d; }
enum V2d : u32 {
    VFADD = 0x4E60D400, VFSUB = 0x4EE0D400, VFMUL = 0x6E60DC00, VFDIV = 0x6E60FC00, VFMLA = 0x4E60CC00, VFNEG = 0x6EE0F800, VFABS = 0x4EE0F800,
    VFMUL_E = 0x4FC09000, VFMLA_E = 0x4FC01000, VFCMGE0 = 0x6EE0C800, VBSL = 0x6E601C00, VONE = 0x6F03F600,
};
constexpr u32 ELEM1 = 1 << 11;  // with the _E ones: element 1 of the last operand
// of two floats
enum V2s : u32 {
    SFADD = 0x0E20D400, SFSUB = 0x0EA0D400, SFMUL = 0x2E20DC00, SFDIV = 0x2E20FC00, SFMLA = 0x0E20CC00, SFNEG = 0x2EA0F800, SFABS = 0x0EA0F800,
    SFMUL_E = 0x0F809000, SFMLA_E = 0x0F801000, SFCMGE0 = 0x2EA0C800, SBSL = 0x2E601C00, SONE = 0x0F03F600, ZIP1_2S = 0x0E803800, ZIP2_2S = 0x0E807800, EXT_4 = 0x2E002000,
};
constexpr u32 SELEM1 = 1 << 21;
constexpr u32 stp_post(u32 a, u32 b, u32 n) { return 0xA8810000 | b << 10 | n << 5 | a; }  // stp xa, xb, [xn], #16
constexpr u32 ldp_pre(u32 a, u32 b, u32 n) { return 0xA9FF0000 | b << 10 | n << 5 | a; }   // ldp xa, xb, [xn, #-16]!
constexpr u32 clear_bit12(u32 d) { return 0x92400000 | 51 << 16 | 62 << 10 | d << 5 | d; }
constexpr u32 REV32_8B = 0x2E200800, REV64_8B = 0x0E200800, REV16_8B = 0x0E201800;
constexpr u32 USHLL_8H = 0x2F08A400, SSHLL_8H = 0x0F08A400, USHLL_4S = 0x2F10A400, SSHLL_4S = 0x0F10A400, UCVTF_2S = 0x2E21D800, SCVTF_2S = 0x0E21D800;
constexpr u32 FCVTZS_2S = 0x0EA1B800, SQXTN_4H = 0x0E614800, SQXTUN_4H = 0x2E612800, SQXTN_8B = 0x0E214800, SQXTUN_8B = 0x2E212800, FMUL_2S_E = 0x0F809000;

}  // namespace a64
