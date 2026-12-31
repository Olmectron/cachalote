// What a Wii Remote's speaker becomes in a controller's hands: notes at their pace and as strong as they are, two at the same time, high ones octaves below,
// and nothing when there's nothing.
// g++ -std=gnu++20 -O1 tests/feel.cpp src/input/feel.cpp -o feel && ./feel
#include "../src/input/feel.h"

#include <cmath>
#include <cstdio>
#include <vector>

static int bad, done;
static void near(const char *what, float got, float want, float by) { done++; if (std::abs(got - want) > by) bad++, printf("%s: %.3f, not %.3f\n", what, got, want); }
struct Note { float hz, much; };
static Feel after(u32 rate, std::vector<Note> notes, float loud = 1) {
    Hum h;
    s16 p[256];
    for (u32 t = 0; t < rate / 10;) {
        const u32 n = rate / 200;
        for (u32 k = 0; k < n; k++, t++) { float v = 0; for (const Note &a : notes) v += a.much * std::sin(t * 2 * M_PI * a.hz / rate); p[k] = std::lrint(v * 32767); }
        h.hear(p, n, rate);
    }
    return h.feel(loud);
}

int main() {
    for (u32 rate : {3000u, 6000u, 12000u}) for (float hz : {250.0f, 330.0f, 440.0f, 880.0f, 1200.0f}) {
        const Feel f = after(rate, {{hz, 0.5f}});
        near("one note", f.high_hz, hz, hz * 0.03f), near("as strong", f.high, 1.6f * std::pow(0.5f, 0.7f), 0.06f), near("alone", f.low, 0, 0);
    }
    Feel f = after(6000, {{120, 0.5f}});
    near("a low one", f.low_hz, 120, 8), near("that's strong", f.low, 1.6f * std::pow(0.5f, 0.7f), 0.06f), near("alone", f.high, 0, 0);
    f = after(6000, {{200, 0.4f}, {700, 0.4f}});
    near("two: the low one", f.low_hz, 200, 8), near("the high one", f.high_hz, 700, 15), near("the same", f.low / f.high, 1, 0.1f);
    f = after(6000, {{700, 0.4f}, {1100, 0.2f}});
    near("two that are high: one octave below", f.low_hz, 350, 10), near("and the other", f.high_hz, 1100, 20), near("stronger", f.low / f.high, std::pow(2.0f, 0.7f), 0.15f);
    f = after(6000, {{2000, 0.5f}});
    near("too high", f.high_hz, 1000, 15);
    near("softer", after(6000, {{440, 0.5f}}, 0.5f).high, 1.6f * std::pow(0.25f, 0.7f), 0.04f);
    near("silence", after(6000, {}).any(), 0, 0), near("nearly", after(6000, {{440, 0.002f}}).any(), 0, 0), near("no pace", Hum().feel(1).any(), 0, 0);
    f = {}, f.motor(0.35f);
    near("a motor", f.low, 0.35f, 0), near("its pace", f.low_hz + f.high_hz, 480, 0);
    f = after(6000, {{700, 0.9f}}), f.motor(0.35f);
    near("a motor and a note", f.high_hz, 700, 15), near("both", f.low, 0.35f, 0);
    printf("%d of %d right\n", done - bad, done);
    return bad != 0;
}
