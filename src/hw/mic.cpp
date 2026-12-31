#include "mic.h"

#include "../input/mic.h"

u8 Mic::byte(u8 v) {
    const u32 n = pos++;
    if (!n) {
        command = v;
        if (v == 0xFF) state = 0, calls = false, in = out = 0, mic::listen(false);
        return 0xFF;
    }
    switch (command) {
        case 0x00: return n < 2 ? 0 : 0x0A000000 >> (24 - 8 * ((n - 2) & 3)) & 255;  // what it is
        case 0x40: {
            const u16 s = (state & ~0x100) | (!silent && mic::pressed()) << 8;
            if (n & 1) return s >> 8;
            return state &= ~0x200, s;
        }
        case 0x80: {
            const bool was = on();
            state = n & 1 ? (state & 0xFF) | v << 8 : (state & 0xFF00) | v;
            if (was != on()) in = out = 0, mic::listen(on());
            return 0xFF;
        }
        case 0x20: {
            if (out == in) return 0;
            const u16 s = heard[out / 2 % ROOM];
            return out++ & 1 ? s : s >> 8;
        }
    }
    return 0xFF;
}
void Mic::full() {
    const u32 n = piece();
    if (in - out > ROOM * 2 - 2 * n) state |= 0x200, out = in - ROOM * 2 + 2 * n;  // (what wasn't taken in time is lost)
    s16 p[64];
    if (silent) std::fill_n(p, n, 0);
    else mic::read(p, n, rate());
    for (u32 k = 0; k < n; k++, in += 2) heard[in / 2 % ROOM] = p[k];
    calls = true;
}
