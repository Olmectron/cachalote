// The Wii's Miis. A game that asks for one goes no further without it, and there's no channel here to make them in: they're the Switch's, made in its own
// editor. That one has more of everything than the Wii had: colours go through the tables its system uses for amiibo (Toronja Loader has the same),
// and what the Wii has no shape for (some hairs, eyes, noses, mouths, faces) is given another, always the same for the same Mii.
#include "miis.h"

#include <algorithm>
#include <cstring>

namespace {
// What a face is made of, in the Wii's numbers
struct Face {
    char16_t name[11];
    u8 girl, color, tall, wide, shape, skin, marks, hair, hair_color, flipped;
    struct Part { u8 kind, turned, color, size, x, y; } brow, eye;
    struct Simple { u8 kind, color, size, y; } nose, mouth, glasses;
    u8 mustache, beard, beard_color, mustache_size, mustache_y, mole, mole_size, mole_x, mole_y;
    u32 id;
};
Mii packed(const Face &f) {
    Mii m{};
    u8 *p = m.data();
    const auto most = [](u32 v, u32 top) { return std::min(v, top); };
    put16(p, (f.girl & 1) << 14 | most(f.color, 11) << 1);
    for (u32 j = 0; j < 10 && f.name[j]; j++) put16(p + 2 + 2 * j, f.name[j]), put16(p + 54 + 2 * j, f.name[j]);  // (its own maker)
    p[22] = most(f.tall, 127), p[23] = most(f.wide, 127);
    put32(p + 24, f.id), put32(p + 28, 0x0FCAC4A1);  // (which one it is, and on what console it was made: a made-up one)
    put16(p + 32, most(f.shape, 7) << 13 | most(f.skin, 5) << 10 | most(f.marks, 11) << 6);
    put16(p + 34, most(f.hair, 71) << 9 | (f.hair_color & 7) << 6 | (f.flipped & 1) << 5);
    put32(p + 36, most(f.brow.kind, 23) << 27 | most(f.brow.turned, 11) << 22 | (f.brow.color & 7) << 13 | most(f.brow.size, 8) << 9 | std::clamp<u32>(f.brow.y, 3, 18) << 4 | most(f.brow.x, 12));
    put32(p + 40, most(f.eye.kind, 47) << 26 | most(f.eye.turned, 7) << 21 | most(f.eye.y, 18) << 16 | most(f.eye.color, 5) << 13 | most(f.eye.size, 7) << 9 | most(f.eye.x, 12) << 5);
    put16(p + 44, most(f.nose.kind, 11) << 12 | most(f.nose.size, 8) << 8 | most(f.nose.y, 18) << 3);
    put16(p + 46, most(f.mouth.kind, 23) << 11 | most(f.mouth.color, 2) << 9 | most(f.mouth.size, 8) << 5 | most(f.mouth.y, 18));
    put16(p + 48, most(f.glasses.kind, 8) << 12 | most(f.glasses.color, 5) << 9 | most(f.glasses.size, 7) << 5 | most(f.glasses.y, 20));
    put16(p + 50, (f.mustache & 3) << 14 | (f.beard & 3) << 12 | (f.beard_color & 7) << 9 | most(f.mustache_size, 8) << 5 | most(f.mustache_y, 16));
    put16(p + 52, (f.mole & 1) << 15 | most(f.mole_size, 8) << 11 | most(f.mole_y, 30) << 6 | most(f.mole_x, 16) << 1);
    return m;
}

const u8 k_skin[10] = {0, 1, 2, 3, 4, 5, 0, 1, 5, 5};
const u8 k_hair_color[100] = {
    0, 1, 2, 3, 4, 5, 6, 7, 0, 4, 3, 5, 4, 4, 6, 2, 0, 6, 4, 3, 2, 2, 7, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 2, 2, 2, 4, 4, 4, 4, 4, 4, 4, 0, 0, 4, 4, 4, 4, 4, 4, 0, 0, 0, 4, 4, 4, 4, 4, 4, 5, 5, 5,
    4, 4, 4, 4, 4, 4, 4, 5, 7, 5, 7, 7, 7, 7, 7, 6, 7, 7, 7, 7, 7, 3, 7, 7, 7, 7, 7, 0, 4, 4, 4, 4};
const u8 k_eye_color[100] = {
    0, 2, 2, 2, 1, 3, 2, 3, 0, 1, 2, 3, 4, 5, 2, 2, 4, 2, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 0, 0, 4, 4, 4, 4, 4, 4, 4, 1, 0, 4, 4, 4, 4, 4, 4, 4, 0, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 3, 3, 3, 3, 3, 3, 3, 3, 2, 2, 3, 3, 3, 3, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1};
const u8 k_mouth_color[100] = {
    4, 4, 4, 4, 4, 4, 4, 3, 4, 4, 4, 4, 4, 4, 4, 1, 4, 4, 4, 0, 1, 2, 3, 4, 4, 2, 3, 3, 4, 4, 4, 4, 1, 4,
    4, 2, 3, 3, 4, 4, 4, 4, 4, 4, 4, 3, 3, 3, 4, 4, 4, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 3, 3, 3, 3, 4, 4, 4,
    4, 3, 3, 3, 3, 3, 3, 4, 4, 3, 3, 3, 3, 3, 3, 4, 3, 3, 3, 3, 3, 4, 0, 3, 3, 3, 3, 4, 3, 3, 3, 3};
const u8 k_glass_color[100] = {
    0, 1, 1, 1, 5, 1, 1, 4, 0, 5, 1, 1, 3, 5, 1, 2, 3, 4, 5, 4, 2, 2, 4, 4, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 0, 0, 0, 5, 5, 5, 5, 5, 5, 0, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 1, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5};
const u8 k_glass_kind[20] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 1, 2, 1, 3, 7, 7, 6, 7, 8, 7, 7};
}  // namespace

Mii mii_of_switch(const u8 *c, int stock) {
    const auto of = [](const auto &table, u8 k) { return table[k < std::size(table) ? k : 0]; };
    // (one the Wii doesn't have: any of these, by the Mii's own number)
    const auto or_else = [&](u8 kind, u32 have, std::initializer_list<u8> others) { return kind < have ? kind : others.begin()[kind % others.size()]; };
    Face f{};
    // The system's number for it is 16 bytes; those it always has are given a new one each time, so theirs is which one they are
    u32 h = 2166136261u;
    for (u32 k = 0; k < 16; k++) h = (h ^ c[k]) * 16777619u;
    if (stock >= 0) h = 0x0570C000 + stock;
    f.id = 0x80000000 | (h & 0x1FFFFFFF);
    memcpy(f.name, c + 0x10, 20);
    if (!f.name[0]) f.name[0] = u'?';
    f.color = c[0x27], f.girl = c[0x28], f.tall = c[0x29], f.wide = c[0x2A];
    f.shape = or_else(c[0x2D], 8, {0, 1, 2, 3}), f.skin = of(k_skin, c[0x2E]);
    // (wrinkles and make-up were one choice)
    static const u8 k_wrinkles[12] = {0, 0, 5, 6, 0, 4, 0, 7, 8, 10, 0, 11}, k_makeup[12] = {0, 1, 1, 0, 0, 0, 2, 0, 2, 3, 9, 0};
    f.marks = of(k_wrinkles, c[0x2F]);
    if (!f.marks) f.marks = of(k_makeup, c[0x30]);
    f.hair = f.girl ? or_else(c[0x31], 72, {12, 13, 14, 20, 25}) : or_else(c[0x31], 72, {33, 34, 38, 40, 45}), f.hair_color = of(k_hair_color, c[0x32]), f.flipped = c[0x33];
    f.eye = {or_else(c[0x34], 48, {2, 4, 8}), c[0x38], of(k_eye_color, c[0x35]), c[0x36], c[0x39], c[0x3A]};
    f.brow = {c[0x3B], c[0x3F], of(k_hair_color, c[0x3C]), c[0x3D], c[0x40], c[0x41]};
    f.nose = {or_else(c[0x42], 12, {1, 0, 5}), 0, c[0x43], c[0x44]};
    const u8 lips = of(k_mouth_color, c[0x46]);
    f.mouth = {or_else(c[0x45], 24, {23, 10, 9}), (u8)(lips > 2 ? 0 : lips), c[0x47], c[0x49]};
    f.beard_color = of(k_hair_color, c[0x4A]), f.beard = or_else(c[0x4B], 4, {1, 3}), f.mustache = or_else(c[0x4C], 4, {1, 2}), f.mustache_size = c[0x4D], f.mustache_y = c[0x4E];
    f.glasses = {of(k_glass_kind, c[0x4F]), of(k_glass_color, c[0x50]), c[0x51], c[0x52]};
    f.mole = c[0x53], f.mole_size = c[0x54], f.mole_x = c[0x55], f.mole_y = c[0x56];
    return packed(f);
}

// "RNOD", a hundred of them; at 1D00 those that come and go with the remotes and the messages ("RNHD"; none: ten thousand empty places in a list); at 1F1DE
// the CRC of it all; then room for the faces of those others
std::vector<u8> mii_file(const std::vector<Mii> &all, const std::vector<u8> *was) {
    constexpr u32 FILE_SIZE = 0xBE6C0, OTHERS = 0x1D00, CRC = 0x1F1DE;
    std::vector<u8> f;
    if (was && was->size() == FILE_SIZE && !memcmp(was->data(), "RNOD", 4) && !memcmp(&(*was)[OTHERS], "RNHD", 4)) f = *was;
    else {
        f.resize(FILE_SIZE), memcpy(&f[0], "RNOD", 4), f[0x1CEC] = 0x80, memcpy(&f[OTHERS], "RNHD", 4), put32(&f[OTHERS + 4], ~0u);
        for (u32 k = 0; k < 10000; k++) put32(&f[OTHERS + 16 + 12 * k], 0x7FFF7FFF);
    }
    std::vector<Mii> ours;
    if (all.empty()) for (u32 k = 0; k < 6; k++) {
        static const u8 k_all[6][13] = {{0, 6, 64, 64, 0, 0, 33, 1, 6, 2, 0, 1, 23}, {1, 0, 60, 50, 1, 0, 12, 0, 0, 4, 0, 1, 23}, {0, 5, 84, 58, 3, 2, 38, 0, 6, 8, 1, 3, 10},
                                        {1, 2, 70, 64, 2, 4, 20, 1, 1, 5, 0, 2, 9}, {0, 4, 48, 84, 5, 1, 45, 3, 9, 2, 3, 5, 23}, {1, 7, 76, 40, 0, 1, 25, 5, 0, 9, 4, 0, 12}};
        const u8 *w = k_all[k];
        Face a{u"Player 1", w[0], w[1], w[2], w[3], w[4], w[5], 0, w[6], w[7], 0, {w[8], (u8)(w[0] ? 5 : 6), w[7], 4, 2, 10}, {w[9], (u8)(w[0] ? 3 : 4), w[10], 4, 2, 12},
               {w[11], 0, 4, 9}, {w[12], 0, 4, 13}, {(u8)(k == 4), 0, 4, 10}, 0, 0, 0, 4, 10, 0, 4, 2, 20, 0x80000001 + k};
        a.name[7] += k, ours.push_back(packed(a));
    }
    const std::vector<Mii> &these = all.empty() ? ours : all;
    for (u32 k = 0; k < 100; k++) if (k < these.size()) memcpy(&f[4 + 74 * k], these[k].data(), 74); else memset(&f[4 + 74 * k], 0, 74);
    u32 crc = 0;
    for (u32 k = 0; k < CRC; k++) {
        crc ^= f[k] << 8;
        for (u32 j = 0; j < 8; j++) crc = crc & 0x8000 ? crc << 1 ^ 0x1021 : crc << 1;
        crc &= 0xFFFF;
    }
    put16(&f[CRC], crc);
    return f;
}
