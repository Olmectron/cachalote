// The arithmetic of the console's graphics programs (R700's): what an instruction is, for who makes GLSL of it (shader.cpp) and for who does it here (stream.cpp)
#pragma once
#include "latte.h"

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
inline Alu decode(u32 a, u32 b) {
    Alu x{};
    x.s[0] = {a & 511, a >> 10 & 3, (a >> 9 & 1) != 0, (a >> 12 & 1) != 0, false}, x.s[1] = {a >> 13 & 511, a >> 23 & 3, (a >> 22 & 1) != 0, (a >> 25 & 1) != 0, false};
    x.index = a >> 26 & 7, x.pred = a >> 29 & 3, x.last = a >> 31;
    x.gpr = b >> 21 & 127, x.rel = b >> 28 & 1, x.chan = b >> 29 & 3, x.clamp = b >> 31;
    x.three = b >> 15 & 7;
    if (x.three) x.op = b >> 13 & 31, x.s[2] = {b & 511, b >> 10 & 3, (b >> 9 & 1) != 0, (b >> 12 & 1) != 0, false}, x.write = true;
    else x.op = b >> 7 & 0x7FF, x.s[0].abs = b & 1, x.s[1].abs = b >> 1 & 1, x.mask = b >> 2 & 1, x.update_pred = b >> 3 & 1, x.write = b >> 4 & 1, x.omod = b >> 5 & 3;
    return x;
}
inline bool only_t(const Alu &a) { return a.three ? a.op >= MUL_LIT && a.op < MULADD : a.op >= EXP_IEEE && a.op <= COS || a.op >= MULLO_INT && a.op <= FLT_TO_UINT; }
inline u32 operands(const Alu &a) {
    if (a.three) return 3;
    switch (a.op) {
        case NOP: case PRED_SET_CLR: return 0;
        case FRACT: case TRUNC: case CEIL: case RNDNE: case FLOOR: case MOVA: case MOVA_FLOOR: case MOVA_INT: case MOV: case NOT_INT: case MOVA_GPR_INT: case PRED_SET_INV: case PRED_SET_RESTORE: return 1;
    }
    return a.op >= EXP_IEEE && a.op <= COS || a.op >= RECIP_INT ? 1 : 2;
}
