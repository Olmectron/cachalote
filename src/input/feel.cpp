#include "feel.h"

#include <algorithm>
#include <cmath>
#include <cstring>

void Feel::motor(float much) { low = std::max(low, much), low_hz = low == much ? 160 : low_hz, high = std::max(high, much), high_hz = high == much ? 320 : high_hz; }
void Hum::hear(const s16 *p, u32 n, u32 r) {
    if (r != rate) memset(last, 0, sizeof last), rate = r;
    while (n--) last[at++ % ROOM] = *p++;
}
Feel Hum::feel(float loud) const {
    // Its spectrum, of the last fiftieth of a second or a little more: by halves, the usual way
    const u32 n = std::min(ROOM, rate * 21 / 1000);
    static const struct Turns { float c[ROOM / 2], s[ROOM / 2]; Turns() { for (u32 k = 0; k < ROOM / 2; k++) c[k] = std::cos(k * 2 * M_PI / ROOM), s[k] = -std::sin(k * 2 * M_PI / ROOM); } } t;
    float re[ROOM]{}, im[ROOM]{}, all = 0;
    if (!n) return {};
    for (u32 k = 0; k < n; k++) { const float v = last[(at - n + k) % ROOM] / 32768.0f; all += v * v; }
    const float much = std::sqrt(2 * all / n) * loud;  // as one note would be
    if (much < 0.004f) return {};  // (most of the time: programs send silence)
    for (u32 k = 0; k < n; k++) {
        u32 to = 0;
        for (u32 b = 1; b < ROOM; b <<= 1) to = to << 1 | (k & b ? 1 : 0);
        re[to] = last[(at - n + k) % ROOM] / 32768.0f * (0.5f - 0.5f * std::cos((k + 0.5f) * 2 * (float)M_PI / n));
    }
    for (u32 half = 1; half < ROOM; half <<= 1) for (u32 from = 0; from < ROOM; from += 2 * half) for (u32 k = 0; k < half; k++) {
        const u32 a = from + k, b = a + half, w = k * (ROOM / 2 / half);
        const float x = re[b] * t.c[w] - im[b] * t.s[w], y = re[b] * t.s[w] + im[b] * t.c[w];
        re[b] = re[a] - x, im[b] = im[a] - y, re[a] += x, im[a] += y;
    }
    float m[ROOM / 2 + 1];
    for (u32 k = 0; k <= ROOM / 2; k++) m[k] = re[k] * re[k] + im[k] * im[k];
    // Its two highest tops, that are at least a third of an octave apart, and between which places of the list they are
    float hz[2]{}, is[2]{};
    const u32 first = std::max(2u, (u32)std::ceil(60.0f * ROOM / rate));
    for (u32 j = 0; j < 2; j++) for (u32 k = first; k < ROOM / 2; k++) {
        if (m[k] <= is[j] || m[k] < m[k - 1] || m[k] < m[k + 1]) continue;
        const float a = std::sqrt(m[k - 1]), b = std::sqrt(m[k]), c = std::sqrt(m[k + 1]), f = (k + (a - c) / std::min(-1e-9f, 2 * (a - 2 * b + c))) * rate / ROOM;
        if (j && std::abs(std::log2(f / hz[0])) < 1 / 3.0f) continue;
        is[j] = m[k], hz[j] = f;
    }
    if (!is[0]) return {};
    // (what's lower than this beside the other isn't a note of its own but the edges of that one's)
    if (is[1] < is[0] * 0.01f) is[1] = 0;
    const float total = std::sqrt(is[0] + is[1]);
    float strong[2];
    for (u32 j = 0; j < 2; j++) {
        while (hz[j] > HIGH[1]) hz[j] /= 2;  // too high to be swung: the same note, octaves below
        // (little is felt of what's soft, and what's loud is all there is: nearer to each other than they're heard, and all of it stronger)
        strong[j] = is[j] ? std::min(1.0f, 1.6f * std::pow(much * std::sqrt(is[j]) / total, 0.7f)) : 0;
    }
    Feel f;
    const u32 down = is[1] && hz[1] < hz[0];
    if (is[1]) {
        f.low = strong[down], f.low_hz = hz[down], f.high = strong[!down], f.high_hz = hz[!down];
        if (f.low_hz > LOW[1]) f.low_hz /= 2;
    } else if (hz[0] < 230) f.low = strong[0], f.low_hz = hz[0];
    else f.high = strong[0], f.high_hz = hz[0];
    f.low_hz = std::clamp(f.low_hz, LOW[0], LOW[1]), f.high_hz = std::clamp(f.high_hz, HIGH[0], HIGH[1]);
    return f;
}
