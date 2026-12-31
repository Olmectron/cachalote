#include "mic.h"

#include <chrono>
#include <cstring>

namespace mic {
const char *const k_sources[SOURCES] = {"Auto", "A USB one", "The headset's", "The console's own", "None"};
void (*g_listen)(bool), (*g_hear)(s16 *, u32, u32);
static std::atomic<s64> blows{-1}, presses{-1};  // until when, in ms
static s64 ms_now() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
void blow() { blows = ms_now() + 70; }
void press() { presses = ms_now() + 70; }
bool pressed() { return ms_now() < presses; }
void listen(bool yes) { if (g_listen) g_listen(yes); }
void read(s16 *to, u32 n, u32 rate) {
    if (ms_now() < blows) {  // loud, and of no tone: what they take for a breath
        static u32 r = 12345;
        for (u32 k = 0; k < n; k++) r = r * 1664525 + 1013904223, to[k] = (s16)((s32)(s16)(r >> 16) * 7 / 8);
    } else if (g_hear) g_hear(to, n, rate);
    else memset(to, 0, n * 2);
}
}  // namespace mic
