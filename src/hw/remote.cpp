// A Wii Remote: what it says over HID and how it answers. Its memory, its camera and what's plugged into it are at their addresses.
#include <algorithm>
#include <cmath>

#include "ios.h"

using Ipc = System::Ipc;

// What's plugged in, as its own memory tells it: its name, and how far its parts go, twice, with their sums
static void plug(Ipc::Remote &r) {
    static const u8 nunchuk[14] = {0x80, 0x80, 0x80, 0, 0xB3, 0xB3, 0xB3, 0, 0xE0, 0x20, 0x80, 0xE0, 0x20, 0x80};  // the meters' zero and one, the stick's ends and middle
    static const u8 classic[14] = {0xE0, 0x20, 0x80, 0xE0, 0x20, 0x80, 0xE0, 0x20, 0x80, 0xE0, 0x20, 0x80, 0, 0};  // both sticks', then the two triggers' rest
    static const u8 id[3][6] = {{0, 0, 0xFF, 0xFF, 0xFF, 0xFF}, {0, 0, 0xA4, 0x20, 0, 0}, {0, 0, 0xA4, 0x20, 1, 1}};
    u8 *c = r.extension + 0x20, sum = 0x55;
    memset(r.extension, 0, sizeof r.extension), memcpy(c, r.plugged == WiiPad::CLASSIC ? classic : nunchuk, 14);
    for (u32 k = 0; k < 14; k++) sum += c[k];
    c[14] = sum, c[15] = sum + 0x55, memcpy(c + 16, c, 16), memcpy(r.extension + 0xFA, id[r.plugged], 6);
}
// The Motion Plus: every remote has one here. It's asleep, at A6, until FE is written: then it takes the place of what's plugged in, at A4, and says how
// fast the remote turns; what's plugged in is heard through it, every other time.
constexpr u32 STILL = 0x8000, FAST = 0x4800, SLOW = 0x3C00;  // of 16 bits: not turning, and what's added at 1200 degrees a second, or at 270 when it's told finely
static void motion_is(Ipc::Remote &r, u8 how) {
    u8 *m = r.motion;
    const u8 id[6] = {0, 0, (u8)(how ? 0xA4 : 0xA6), 0x20, how, 5};
    r.woken = how, r.behind = false, memcpy(m + 0xFA, id, 6);
    if (m[0x2C] != 1200 / 6) {  // as the maker measures each: around its top, its front and its side, twice, and a sum of it all
        for (u32 k = 0; k < 2; k++) {
            u8 *c = m + 0x20 + 16 * k;
            for (u32 j = 0; j < 3; j++) put16(c + 2 * j, STILL), put16(c + 6 + 2 * j, STILL + (k ? SLOW : FAST));
            c[12] = (k ? 270 : 1200) / 6, c[13] = 0x0B;
        }
        u32 sum = ~0u;
        for (u32 k = 0; k < 28; k++) {
            sum ^= m[0x20 + k + (k < 14 ? 0 : 2)];
            for (u32 j = 0; j < 8; j++) sum = sum >> 1 ^ (sum & 1 ? 0xEDB88320 : 0);
        }
        put16(m + 0x2E, ~sum >> 16), put16(m + 0x3E, ~sum);
    }
    memcpy(m + 0x40, r.extension + 0x20, 16);
}
// Programs make sure it's a real one: it shows a number, is told 0 or 1, and shows a root of that number, or of its product with another one that's
// the maker's (what's left of them, divided by a third). Only a real one has the root of the maker's; a number that fits is easily made by whoever
// knows which of the two will be asked. Here that's known late: the number, which fits a 1, is changed for a 0 where the program keeps it.
// When it takes the place of a Nunchuk, or gives it back, the remote says first that nothing is there, and then that something is: a program that's
// only told the second thing doesn't look at what it is.
// F7 tells how far it is: 2 when it has just woken up (one that isn't there yet is taken for one left half way, and put to sleep), 14 with its number
// ready, 26 with the root.
static const u8 k_root[64] = {0x5B, 0x39, 0x35, 0x17, 0x8D, 0xAC, 0xE9, 0x81, 0x3C, 0xEE, 0xF5, 0x5C, 0xFD, 0x97, 0x37, 0x9C, 0xA6, 0xF7, 0x21, 0xF2, 0xAE, 0xA3, 0x6D, 0x08, 0x46, 0x57, 0xD3, 0xDF, 0xD5, 0x1E, 0xFA};
static const u8 k_shown[64] = {0x18, 0x95, 0xD9, 0x24, 0x4B, 0xE3, 0x46, 0x44, 0x0F, 0x9E, 0x43, 0x70, 0x3E, 0x5A, 0x9B, 0xE0, 0x9E, 0x7A, 0x59, 0xC9, 0x7B, 0xDA, 0x37, 0x20, 0x48, 0xE8, 0x8D, 0x88, 0x77, 0xA2, 0x8C, 0x16,
                               0xCB, 0x91, 0x9F, 0xF4, 0xCE, 0xE9, 0x59, 0xB8, 0xF6, 0xF5, 0x98, 0x58, 0xFE, 0x23, 0xB0, 0xDB, 0x02, 0xC0, 0x3D, 0xDC, 0x33, 0xEF, 0xDE, 0x31, 0x40, 0x32, 0x01, 0x0E, 0x61, 0x01, 0x69, 0x75};
static void show_other(System &s) {
    u8 square[64], was[64], is[64];
    for (u32 k = 0, carry = 0; k < 64; k++) {
        for (u32 j = 0; j <= k; j++) carry += k_root[j] * k_root[k - j];
        square[k] = carry, carry >>= 8;
    }
    for (u32 k = 0; k < 64; k++) was[k] = k_shown[k ^ 3], is[k] = square[k ^ 3];  // (kept as words)
    u32 n = 0;
    for (auto [from, size] : {std::pair<u32, u32>{0, 0x01800000}, {0x10000000, 0x04000000}})
        for (u32 a = from; a < from + size; a += 4) if (s.mem[a] == was[0] && !memcmp(s.mem + a, was, 64)) memcpy(s.mem + a, is, 64), n++;
    if (!n) LOG("[remote] the number its Motion Plus showed isn't in memory\n");
}
void Ipc::motion_hears(System &s, Remote &r, u32 at, u8 v) {
    u8 *m = r.motion;
    if (at == 0xFE && (v == 4 || v == 5 || v == 7)) {
        const bool was = r.woken;
        motion_is(r, v);
        if (!was) memcpy(m + 0x50, k_shown, 64), m[0xF7] = 2, r.preparing = 200, r.away = r.plugged ? 8 : 0, r.tell_state = true, r.mode = 0;
    } else if (at == 0xF0 && v == 0x55 && r.woken) motion_is(r, 0), r.away = r.plugged ? 8 : 0, r.tell_state = true, r.mode = 0;
    else if (at == 0xF1 && r.woken) {
        if (!v) show_other(s);
        memcpy(m + 0x50, k_root, 64), m[0xF7] = 0x1A;
    }
}
static u8 *remote_memory(Ipc::Remote &r, u32 a) {
    // the calibration the maker leaves in each: where the camera saw four lights (here just around its middle, 512 and 384), and the
    // accelerometer's zero and one, each twice
    if (r.eeprom[0x16] != 0x82) {
        static const u8 camera[11] = {0x83, 0x9B, 0x8B, 0x7D, 0x9B, 0x7D, 0x65, 0x30, 0x83, 0x65, 0x10}, still[10] = {0x82, 0x82, 0x82, 0x15, 0x9C, 0x9C, 0x9E, 0x38, 0x40, 0x3E};
        motion_is(r, 0);
        memcpy(r.eeprom, camera, 11), memcpy(r.eeprom + 11, camera, 11), memcpy(r.eeprom + 0x16, still, 10), memcpy(r.eeprom + 0x20, still, 10);
    }
    if (!(a >> 24 & 4)) return a % 0x1000000 < 0x1700 ? r.eeprom + (a & 0x1FFF) : nullptr;
    switch (a >> 16 & 0xFE) {
        case 0xA4: return r.woken ? r.motion + (a & 255) : r.plugged ? r.extension + (a & 255) : nullptr;
        case 0xA6: return r.woken ? nullptr : r.motion + (a & 255);
        case 0xA2: return r.speaker + (a & 255);
        case 0xB0: return r.camera + (a & 255);
    }
    return nullptr;
}
// What's plugged in is asked by some programs to speak in cipher, with a key they make. The maker's library works out from it what each byte is
// flipped by and what's added to undo it, and keeps the three together, in its own memory, before it sends the key: they're read there.
static void cipher(System &s, Ipc::Remote &r) {
    const u8 *key = r.extension + 0x40;
    r.secret = false;
    for (auto [from, size] : {std::pair<u32, u32>{0, 0x01800000}, {0x10000000, 0x04000000}}) {
        const u8 *at = s.mem + from, *const end = at + size - 32;
        while ((at = (const u8 *)memchr(at, key[0], end - at))) {
            if (!memcmp(at, key, 16) && std::any_of(at + 16, at + 32, [](u8 v) { return v; })) return memcpy(r.add, at + 16, 8), memcpy(r.flip, at + 24, 8), r.secret = true, void();
            if (++at >= end) break;
        }
    }
    LOG("[remote] what's plugged in was given a key that isn't in memory\n");
}
static u8 told(const Ipc::Remote &r, u32 at, u8 v) { return r.secret ? (u8)(v - r.add[at & 7]) ^ r.flip[at & 7] : v; }
void Ipc::remote_send(System &s, Remote &r, std::vector<u8> v) {
    v.insert(v.begin(), 0xA1);
    bt_send(s, r, r.interrupt, v);
}
static void buttons(const WiiPad &p, u8 *to) {
    const u16 b = p.buttons;
    to[0] = b >> 8 & 0x1F, to[1] = b & 0x9F;
}
void Ipc::remote_hears(System &s, Remote &r, const u8 *p, u32 n) {
    u8 b[2];
    buttons(r.pad, b);
    auto heard = [&](u8 error = 0) { remote_send(s, r, {0x22, b[0], b[1], p[0], error}); };
    r.rumble = p[1] & 1;
    switch (p[0]) {
        case 0x10: return;
        case 0x11: r.lights = p[1] >> 4; if (p[1] & 2) heard(); return;
        case 0x12: r.often = p[1] & 4, r.mode = n > 2 ? p[2] : 0x30, r.changed = true; if (p[1] & 2) heard(); return;
        case 0x13: case 0x1A: r.camera_on = p[1] & 4; if (p[1] & 2) heard(); return;
        case 0x14: r.speaks = p[1] & 4; if (!r.speaks) r.sound.clear(), r.to_feel.clear(), r.level = 0, r.step = 127; if (p[1] & 2) heard(); return;
        case 0x19: r.silent = p[1] & 4; if (p[1] & 2) heard(); return;
        case 0x15: r.tell_state = true; return;
        case 0x16: {
            if (n < 7) return;
            const u32 a = p[1] << 24 | p[2] << 16 | p[3] << 8 | p[4], k = std::min<u32>({p[5], 16, n - 6});
            u8 *to = remote_memory(r, a);
            if (to) memcpy(to, p + 6, std::min(k, a >> 24 & 4 ? 256 - (a & 255) : 0x2000 - (a & 0x1FFF)));
            if (to >= r.extension && to < r.extension + 256) {  // (F0: 0x55 in clear, 0xAA with the key that goes to 40)
                if ((a & 255) == 0xF0) r.secret = false;
                if ((a & 255) + k == 0x50 && r.extension[0xF0] == 0xAA) cipher(s, r);
            }
            heard(to ? 0 : 7);
            if (to >= r.motion && to < r.motion + 256) for (u32 j = 0; j < k; j++) motion_hears(s, r, (a + j) & 255, p[6 + j]);
            return;
        }
        case 0x17: {
            if (n < 7) return;
            u32 a = p[1] << 24 | p[2] << 16 | p[3] << 8 | p[4], left = p[5] << 8 | p[6];
            do {
                const u32 k = std::clamp(left, 1u, 16u);
                const u8 *from = remote_memory(r, a);
                std::vector<u8> v(22);
                v[0] = 0x21, v[1] = b[0], v[2] = b[1], v[3] = (k - 1) << 4 | (from ? 0 : 7), v[4] = a >> 8, v[5] = a;
                if (from) memcpy(&v[6], from, std::min(k, a >> 24 & 4 ? 256 - (a & 255) : 0x2000 - (a & 0x1FFF)));
                if (from >= r.extension && from < r.extension + 256) for (u32 j = 0; j < k; j++) v[6 + j] = told(r, a + j, v[6 + j]);
                remote_send(s, r, v), a += k, left -= std::min(left, k);
                if (!from) return;
            } while (left);
            if (r.preparing && p[2] == 0xA4 && p[4] <= 0xF7 && p[4] + (p[5] << 8 | p[6]) > 0xF8) r.preparing = 1;  // (it has been seen: no need to keep it waiting)
            return;
        }
        case 0x18: if (n > 2) remote_speaks(r, p + 2, std::min<u32>({(u32)p[1] >> 3, 20, n - 2}), s.remotes_loud > 0, s.remotes_felt && s.host.feel); return;
    }
}
// Its speaker's sound comes twenty bytes at a time: four bits a sample, each a step up or down from the one before, long or short as the last ones were;
// or eight bits, as they are. How fast and how loud is in its registers, from the second on
void Ipc::remote_speaks(Remote &r, const u8 *p, u32 n, bool to_hear, bool to_feel) {
    if (!r.speaks || r.silent) return;
    to_hear &= r.sound.size() <= 4096, to_feel &= r.to_feel.size() <= 4096;
    const auto comes = [&](s16 v) { if (to_hear) r.sound.push_back(v); if (to_feel) r.to_feel.push_back(v); };
    if (r.speaker[2] == 0x40) { for (u32 k = 0; k < n; k++) comes((s8)p[k] * 256); return; }
    static constexpr u16 k_next[8] = {230, 230, 230, 230, 307, 409, 512, 614};
    for (u32 k = 0; k < 2 * n; k++) {
        const u32 v = p[k / 2] >> (k & 1 ? 0 : 4) & 15;
        const s32 by = r.step * (s32)(2 * (v & 7) + 1) / 8;
        r.level = std::clamp(r.level + (v & 8 ? -by : by), -32768, 32767), r.step = std::clamp(r.step * k_next[v & 7] >> 8, 127, 24576);
        comes(r.level);
    }
}
// Two hundred times a second, what the hand that holds one feels: its motor, and its speaker's sound (input/feel.h)
void Ipc::remote_feels(System &s, u32 k) {
    Remote &r = bt.remotes[k];
    Feel f;
    if (s.remotes_felt && (r.humming |= r.to_feel.size() >= 120)) {  // (as in speakers)
        s16 now[60];
        const u32 n = std::min<size_t>(r.to_feel.size(), r.pace() / 200);
        for (u32 j = 0; j < n; j++) now[j] = r.to_feel.front(), r.to_feel.pop_front();
        if ((r.humming = n)) r.hum.hear(now, n, r.pace()), f = r.hum.feel(r.loud()); else r.hum = {};
    }
    if (r.rumble && s.motors) f.motor(k_motor);
    if (f.any() || r.felt) r.felt = f.any(), s.host.feel(k, f);
}
void Ipc::speakers(s16 *out, u32 n, u32 rate, float gain) {
    for (Remote &r : bt.remotes) {
        if (r.sound.empty() && !r.going) continue;
        if (!r.going && r.sound.size() < 120) continue;  // (three reports: they don't come evenly)
        const u32 step = ((u64)r.pace() << 16) / rate;
        const float loud = gain * r.loud();
        r.going = true;
        for (u32 k = 0; k < n; k++) {
            for (r.part += step; r.part >= 0x10000; r.part -= 0x10000) {
                if (r.sound.empty()) { r.going = false; break; }
                r.now = r.sound.front(), r.sound.pop_front();
            }
            if (!r.going) { r.part = r.now = 0; break; }
            const s16 then = r.sound.empty() ? 0 : r.sound.front();
            const s32 v = std::lrint((r.now + (then - r.now) * (r.part / 65536.0f)) * loud);
            for (u32 c = 0; c < 2; c++) out[2 * k + c] = std::clamp(out[2 * k + c] + v, -32768, 32767);
        }
    }
}
void Ipc::remote_says(System &s, Remote &r, const WiiPad &now) {
    const bool other = now.buttons != r.pad.buttons || r.changed;
    const bool plugged = now.plugged != r.plugged;
    r.pad = now;
    remote_memory(r, 0);
    u8 b[2];
    buttons(now, b);
    if (plugged) {
        r.plugged = now.plugged, plug(r), memcpy(r.motion + 0x40, r.extension + 0x20, 16);
        if (!r.woken) r.tell_state = true, r.mode = 0;  // (what it says changes: it stops until it's asked again)
    }
    if (r.preparing && !--r.preparing) r.motion[0xF7] = 0x0E;
    if (r.away && !--r.away) r.tell_state = true, r.mode = 0;
    if (r.tell_state) {
        r.tell_state = false;
        return remote_send(s, r, {0x20, b[0], b[1], (u8)(r.lights << 4 | (r.camera_on ? 8 : 0) | (r.speaks ? 4 : 0) | ((r.plugged || r.woken) && !r.away ? 2 : 0)), 0, 0, 0xC0});
    }
    if (r.mode < 0x30 || (!r.often && !other && r.mode == 0x30)) return;
    r.changed = false;
    // which parts each kind of report has: how much of the camera's, how much of what's plugged in
    static const u8 parts[16][3] = {{0, 0, 0}, {1, 0, 0}, {0, 0, 8}, {1, 12, 0}, {0, 0, 19}, {1, 0, 16}, {0, 10, 9}, {1, 10, 6}, {}, {}, {}, {}, {}, {0, 0, 21}, {}, {}};
    if (r.mode > 0x3F || (r.mode > 0x37 && r.mode < 0x3D)) return;
    const u8 *part = parts[r.mode - 0x30];
    std::vector<u8> v{r.mode};
    if (r.mode != 0x3D) v.push_back(b[0]), v.push_back(b[1]);
    auto g = [](float x, u32 zero, u32 one) { return (u32)std::clamp((int)std::lrint((zero + x * (float)((int)one - (int)zero)) * 4), 0, 1023); };
    if (part[0]) {  // ten bits each: the last two among the buttons'
        const u32 x = g(now.force[0], 0x82, 0x9C), y = g(now.force[1], 0x82, 0x9C), z = g(now.force[2], 0x82, 0x9E);
        v[1] |= (x & 3) << 5, v[2] |= (y >> 1 & 1) << 5 | (z >> 1 & 1) << 6;
        v.push_back(x >> 2), v.push_back(y >> 2), v.push_back(z >> 2);
    }
    if (part[1]) {  // the two ends of the sensor bar, as its camera sees them: 1024 by 768. (The bar is over the screen: 105 is that; and 210 points
        // from end to end are its twenty centimetres seen from 1.65 metres)
        u32 px[4], py[4];
        for (u32 k = 0; k < 4; k++) {
            // (turned around the middle as the remote is)
            const float right = (k ? 1 : -1) * 105.0f * 1.65f / std::max(0.5f, 1.65f - now.near) - now.point_x * 252, up = 105 - now.point_y * 250;
            const float x = 512 + right * now.lean_z - up * now.lean_x, y = 384 + right * now.lean_x + up * now.lean_z;
            const bool seen = k < 2 && now.pointing && x >= 0 && x < 1024 && y >= 0 && y < 768;
            px[k] = seen ? (u32)x : 1023, py[k] = seen ? (u32)y : 1023;
        }
        if (part[1] == 12) for (u32 k = 0; k < 4; k++) v.push_back(px[k]), v.push_back(py[k]), v.push_back((py[k] >> 8) << 6 | (px[k] >> 8) << 4 | (px[k] == 1023 ? 15 : 3));
        else for (u32 k = 0; k < 4; k += 2) {
            v.push_back(px[k]), v.push_back(py[k]);
            v.push_back((py[k] >> 8) << 6 | (px[k] >> 8) << 4 | (py[k + 1] >> 8) << 2 | px[k + 1] >> 8), v.push_back(px[k + 1]), v.push_back(py[k + 1]);
        }
    }
    if (part[2]) {
        u8 e[6];
        const auto stick = [](float v) { return (u8)std::clamp(128 + (int)(v * 96), 0, 255); };
        if (r.plugged == WiiPad::CLASSIC) {  // six bits for the left stick, five for the right one and for each trigger; a button pressed is a 0
            const u32 lx = stick(now.stick_x) >> 2, ly = stick(now.stick_y) >> 2, rx = stick(now.right_x) >> 3, ry = stick(now.right_y) >> 3;
            const u32 lt = now.classic & WiiPad::C_L ? 31 : 0, rt = now.classic & WiiPad::C_R ? 31 : 0, b = ~(u32)now.classic;
            e[0] = (rx >> 3) << 6 | lx, e[1] = (rx >> 1 & 3) << 6 | ly, e[2] = (rx & 1) << 7 | (lt >> 3) << 5 | ry, e[3] = (lt & 7) << 5 | rt, e[4] = b >> 8, e[5] = b;
        } else {
            const u32 x = g(now.nunchuk_force[0], 0x80, 0xB3), y = g(now.nunchuk_force[1], 0x80, 0xB3), z = g(now.nunchuk_force[2], 0x80, 0xB3);
            e[0] = stick(now.stick_x), e[1] = stick(now.stick_y), e[2] = x >> 2, e[3] = y >> 2, e[4] = z >> 2, e[5] = (z & 3) << 6 | (y & 3) << 4 | (x & 3) << 2 | (now.c ? 0 : 2) | (now.z ? 0 : 1);
        }
        if (r.woken) {
            const bool behind = r.woken != 4 && r.plugged;
            if (behind && (r.behind = !r.behind)) {  // a few of its last bits give their places to what tells who's speaking
                if (r.plugged == WiiPad::CLASSIC) e[0] = (e[0] & 0xFE) | (e[5] & 1), e[1] = (e[1] & 0xFE) | (e[5] >> 1 & 1), e[4] |= 1, e[5] &= 0xFC;
                else e[5] = (e[4] << 7 & 0x80) | (e[5] >> 1 & 0x40) | (e[5] & 0x20) | (e[5] << 1 & 0x10) | (e[5] & 3) << 2, e[4] |= 1;
            } else {
                const float around[3] = {-now.turn[2], -now.turn[1], now.turn[0]};
                u32 t[3];
                bool fine[3];
                for (u32 k = 0; k < 3; k++) {
                    const float d = around[k] * 360;
                    fine[k] = std::fabs(d) < 500;
                    t[k] = (u32)std::clamp((int)std::lrint((STILL + d * (fine[k] ? SLOW / 270.0f : FAST / 1200.0f)) / 4), 0, 0x3FFF);
                }
                e[0] = t[0], e[1] = t[1], e[2] = t[2];
                e[3] = t[0] >> 8 << 2 | fine[0] << 1 | fine[2], e[4] = t[1] >> 8 << 2 | fine[1] << 1 | behind, e[5] = t[2] >> 8 << 2 | 2;
            }
            for (u32 k = 0; k < part[2]; k++) v.push_back(k < 6 ? e[k] : 0);
            memcpy(r.motion, e, 6);
        } else {
            for (u32 k = 0; k < part[2]; k++) v.push_back(r.plugged ? told(r, k, k < 6 ? e[k] : 0) : 0xFF);
            memcpy(r.extension, e, 6);
        }
    }
    remote_send(s, r, v);
}
