// The Mii of whoever plays, for the programs that ask for the user's: made up, unless there's one in g_player_mii (nobody puts it there yet: it's for the
// first of those made in this console's own editor). The form is Toronja Loader's: 3DS store data (3dbrew's "Mii format"), least byte first, which
// is how a Wii U hands one out too: the face library in each program turns its numbers itself.
#include "cafe.h"

std::array<u8, 0x60> g_player_mii;  // as a 3DS has it, but for its sum; no version: none

namespace {
u16 sum_of(const u8 *p, u32 n) {  // CRC-16, 0x1021, from 0
    u32 c = 0;
    for (u32 k = 0; k < n; k++) { c ^= p[k] << 8; for (u32 b = 0; b < 8; b++) c = c & 0x8000 ? c << 1 ^ 0x1021 : c << 1; }
    return (u16)c;
}
std::array<u8, 0x60> made_up() {  // a plain one: its numbers are only its own
    std::array<u8, 0x60> m{};
    const auto put = [&](u32 at0, std::initializer_list<u8> v) { for (u8 b : v) m[at0++] = b; };
    put(0x00, {3, 1, 0x10, 0x30}), put(0x04, {0x3D, 0x50, 0, 0, 0, 0, 0xC0, 0xDE}), put(0x0C, {0x98, 0, 0, 1}), put(0x10, {2, 0, 0, 0, 0, 1}), put(0x18, {0xA6, 0x00});
    put(0x2E, {0x40, 0x40, 0, 0, 0x21, 1}), put(0x34, {0x02, 0x68, 0x44, 0x18, 0x26, 0x34, 0x46, 0x14, 0x81, 0x12, 0x17, 0x68, 0x0D, 0x00, 0x00, 0x29, 0x00, 0x52, 0x48, 0x50});
    const char *name = "Player";
    for (u32 k = 0; name[k]; k++) m[0x1A + 2 * k] = m[0x48 + 2 * k] = name[k];
    return m;
}
}  // namespace

void player_mii(u8 *to) {
    std::array<u8, 0x60> m = g_player_mii[0] == 3 ? g_player_mii : made_up();
    m[0x5C] = m[0x5D] = 0;
    const u16 sum = sum_of(m.data(), 0x5E);
    m[0x5E] = sum >> 8, m[0x5F] = (u8)sum;
    memcpy(to, m.data(), m.size());
}
