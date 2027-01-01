// The processor's estimates of one over a number (fres, ps_res) and one over its square root (frsqrte, ps_rsqrte), to the last bit: it goes along 32 straight
// lines, whose starts and slopes have a few bits each. Here they're worked out: each is the nearest line to its piece of the curve, the one through
// both of its ends and then down by half of the most the curve is below it.
#pragma once
#include <algorithm>
#include <cmath>

#include "../common.h"

// By a number's first five bits after the one (`ones`), or the last of its exponent and its first four (`roots`). Each: where the line starts, and in the bits
// below what it goes down at each of the next bits' steps
struct Estimates {
    u32 ones[32], roots[32];
    Estimates() {
        const auto nearest = [](double v, double unit) { return std::floor(v / unit + 0.5) * unit; };
        for (u32 k = 0; k < 32; k++) {  // 2 / m, its 23 bits after the one, and half one of them. (The last ten lines are five, each in two parts)
            const u32 parts = k < 22 ? 1 : 2;
            const double from = 1 + (k & ~(parts - 1)) / 32.0, to = from + parts / 32.0, slope = 2 / (from * to), m = std::sqrt(from * to);
            double start = nearest((2 / from - (2 / from - slope * (m - from) - 2 / m) / 2 - 1) * (1 << 23), 512);
            u32 down = (u32)nearest(slope * 512, 1);
            if (k & (parts - 1)) start -= down * 512;
            down = std::min(down, (u32)start / 512);  // (the last one: no further than the one)
            ones[k] = (u32)start * 2 | down;
        }
        for (u32 k = 0; k < 32; k++) {  // 2 / sqrt(m), m up to two, and up to four in the first ones; its 26 bits after the one
            const double top = k < 16 ? std::sqrt(2.0) : 2, from = 1 + k % 16 / 16.0, to = from + 1 / 16.0, a = top / std::sqrt(from), slope = (a - top / std::sqrt(to)) * 16;
            const double m = std::cbrt(top / slope / 2 * (top / slope / 2)), start = nearest((a - (a - slope * (m - from) - top / std::sqrt(m)) / 2 - 1) * (1 << 26), k < 16 ? 2048 : 4096);
            roots[k] = (u32)start | std::min((u32)nearest(slope * 2048, k < 16 ? 1 : 2), (u32)start / 2048);
        }
    }
};
inline const Estimates k_estimates;
