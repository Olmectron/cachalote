// Games whose sound is low, made louder (Options::volume). What would go over the most there is bends towards it and doesn't break
#pragma once
#include <algorithm>

#include "common.h"

constexpr u32 k_volumes[] = {100, 150, 200, 300};  // (of a hundred)

inline s16 louder(s32 x, float by) {
    constexpr float knee = 20000, room = 32767 - knee;  // from the knee on it's a curve that never gets to the end
    const float y = x * by, a = y < 0 ? -y : y;
    if (a <= knee) return (s16)y;
    const float over = (a - knee) / room, z = knee + room * (over / (1 + over));
    return y < 0 ? std::min(x, -(s32)z) : std::max(x, (s32)z);  // (what's loudest stays as it was)
}
inline void louder(s16 *p, u32 n, u32 volume) {
    if (volume) for (u32 k = 0; k < n; k++) p[k] = louder(p[k], k_volumes[volume] / 100.0f);
}
