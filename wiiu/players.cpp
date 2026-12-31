#include "players.h"
#include "../src/input/mic.h"

#include <algorithm>
#include <cmath>
#include <iterator>

using namespace controls;
extern const bool k_gba = false;  // (hw/joy.h: no Game Boy Advance is played here)

// ---- which way something is
static void across(const float *a, const float *b, float *to) { to[0] = a[1] * b[2] - a[2] * b[1], to[1] = a[2] * b[0] - a[0] * b[2], to[2] = a[0] * b[1] - a[1] * b[0]; }
static float along(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void turned(float *v, const float *around, float c, float s) {  // around: of length 1
    float x[3];
    across(around, v, x);
    const float a = along(around, v) * (1 - c);
    for (u32 k = 0; k < 3; k++) v[k] = v[k] * c + x[k] * s + around[k] * a;
}
void Facing::next(const float *accel, const float *turn, float dt) {
    const auto by = [&](const float *w, float most) {  // w: around what, as long as the angle's
        const float n = std::sqrt(along(w, w));
        if (n < 1e-6f) return;
        const float a[3] = {w[0] / n, w[1] / n, w[2] / n}, m = std::min(n, most);
        for (u32 k = 0; k < 3; k++) turned(is + 3 * k, a, std::cos(m), std::sin(m));
    };
    const auto room = [&](const float *v, float *to) { for (u32 k = 0; k < 3; k++) to[k] = v[0] * is[k] + v[1] * is[3 + k] + v[2] * is[6 + k]; };
    float w[3], d[3];
    for (u32 k = 0; k < 3; k++) angle[k] += turn[k] * dt;
    room(turn, w);
    for (float &x : w) x *= 6.2832f * dt;
    by(w, 3);
    // what pulls it, when it isn't thrown about, is down: little by little; the first time, at once
    const float n = std::sqrt(along(accel, accel));
    if (n < .8f || n > 1.2f) return;
    room(accel, d);
    static const float down[3] = {0, -1, 0};
    float x[3];
    across(d, down, x);
    const float s = std::sqrt(along(x, x)) / n, a = std::atan2(s, along(d, down) / n);
    if (s > 1e-4f) { for (float &v : x) v *= a / (s * n) * (known ? std::min(1.f, dt) : 1); by(x, 4); }
    known = true;
}

Combo::Is Combo::next(u32 &b, u32 which) {
    Is is = NOTHING;
    if (which && (b & which) == which) { quiet = which; if (++fields == 40) is = HELD; }
    else { if (fields && fields < 40) is = PRESSED; fields = 0; }
    quiet &= b, b &= ~quiet;  // (nor is what's still held after that)
    return is;
}
static void stick_of(const Settings &s, Kind k, u32 which, const Hand &h, float *to) {
    const u8 use = s.stick[k][which];
    to[0] = use < 2 ? h.stick[use][0] : 0, to[1] = use < 2 ? h.stick[use][1] : 0;
}
static constexpr float FIELD = 1 / 59.94f;
Hand Players::held(u32 k) const { Hand h = hand[k]; return h.buttons &= ~screens[k].quiet, h; }

void Players::gamepad(const Settings &s, u32 k) {
    Held h;
    Hand n = held(k);
    u32 b = p[k].held(n, FIELD);
    const u32 *const m = s.map[GAMEPAD][n.single];
    stick_of(s, GAMEPAD, 0, n, h.left), stick_of(s, GAMEPAD, 1, n, h.right);
    // the finger: with its button held, the right stick moves it, and another touches with it. That button, pressed and let go alone, is the game's too
    const u32 by = b & m[P_POINT];
    if (b & m[P_BLOW]) mic::blow();
    if (screens[k].quiet) alone = 0, used = true;
    if (by) {
        alone |= by, used |= std::hypot(h.right[0], h.right[1]) > .3f || b & m[P_TOUCH];
        if (used) {
            for (u32 j = 0; j < 2; j++) finger[j] = std::clamp(finger[j] + (j ? -h.right[1] : h.right[0]) * .015f, 0.f, 1.f), h.touch[j] = finger[j], h.right[j] = 0;
            h.touched = b & m[P_TOUCH], b &= ~m[P_TOUCH];
        }
        b &= ~by;
    } else {
        if (alone && !used) tap = alone, tapped = 4;
        alone = 0, used = false;
    }
    pointing = by && used;
    if (tapped) tapped--, b |= tap;
    static const u32 k_to[] = {PAD_A, PAD_B, PAD_X, PAD_Y, PAD_L, PAD_R, PAD_ZL, PAD_ZR, PAD_PLUS, PAD_MINUS, PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_STICK_L, PAD_STICK_R, PAD_HOME};
    static_assert(P_R3 == 15);
    for (u32 j = 0; j <= P_R3; j++) if (b & m[j]) h.buttons |= k_to[j];
    if (n.motion.here && s.motion == 2) {
        const float *const d = n.motion.down, *const t = n.motion.turn;
        h.accel[0] = -d[0], h.accel[1] = d[2], h.accel[2] = d[1], h.turn[0] = -t[0], h.turn[1] = t[2], h.turn[2] = t[1];
    }
    g_held = h;
}
void Players::remote(const Settings &s, Kind kind, u32 k, Other &o, u32 moments) {
    WiiPad &w = pad[k];
    for (; moments; moments--) {
        w.sensing = o.sensing, p[k].wii(s, kind, held(k), w);
        o.is = !w.connected ? Other::NONE : w.plugged == WiiPad::CLASSIC ? Other::CLASSIC : w.plugged == WiiPad::NUNCHUK ? Other::NUNCHUK : Other::REMOTE;
        if (!w.connected) return;
        Other::Moment m;
        m.core = __builtin_bswap16(w.buttons) | (w.z ? Other::Z : 0) | (w.c ? Other::C : 0), m.more = w.classic;
        const auto felt = [](const float *f, float *to) { to[0] = -f[0], to[1] = -f[2], to[2] = f[1]; };
        felt(w.force, m.accel), felt(w.nunchuk_force, m.second);
        m.turn[0] = -w.turn[0], m.turn[1] = w.turn[2], m.turn[2] = w.turn[1];
        m.points = w.pointing, m.point[0] = w.point_x, m.point[1] = -w.point_y, m.lean[0] = w.lean_z, m.lean[1] = w.lean_x;
        m.left[0] = w.stick_x, m.left[1] = w.stick_y, m.right[0] = w.right_x, m.right[1] = w.right_y;
        g_facing[1 + (&o - g_others)].next(m.accel, m.turn, .005f), o.add(m);
    }
}
void Players::pro(const Settings &s, u32 k, Other &o) {
    Hand n = held(k);
    o.is = n.here ? Other::PRO : Other::NONE;
    if (!n.here) return;
    const u32 b = p[k].held(n, FIELD), *const m = s.map[PRO][n.single];
    static const u32 k_to[] = {Other::P_A, Other::P_B, Other::P_X, Other::P_Y, Other::P_L, Other::P_R, Other::P_ZL, Other::P_ZR, Other::P_PLUS, Other::P_MINUS, Other::P_UP, Other::P_DOWN, Other::P_LEFT, Other::P_RIGHT, Other::P_STICK_L, Other::P_STICK_R};
    static_assert(std::size(k_to) == P_R3 + 1);
    Other::Moment t;
    for (u32 j = 0; j <= P_R3; j++) if (b & m[j]) t.more |= k_to[j];
    stick_of(s, PRO, 0, n, t.left), stick_of(s, PRO, 1, n, t.right);
    o.add(t);
}
Combo::Is Players::next(const Settings &s) {
    Combo::Is asked = Combo::NOTHING;
    for (u32 k = 0; k < 4; k++) if (u32 b = hand[k].buttons; const Combo::Is is = screens[k].next(b, hand[k].here && !hand[k].single ? s.next_screens : 0)) asked = is;
    late += FIELD / .005f;
    const u32 moments = (u32)late;
    late -= moments, rumbles = 0;
    u32 to = 0;
    bool there = false;
    for (u32 k = 0; k < 4; k++) {
        const Kind kind = s.of_cafe(k);
        if (kind == GAMEPAD) { gamepad(s, k), there = true, rumbles |= rumbling(0) << k; continue; }
        Other &o = g_others[to++];
        if (kind == PRO) pro(s, k, o); else if (kind == NOTHING) o.is = Other::NONE; else remote(s, kind, k, o, moments);
        if (o.is) rumbles |= rumbling(to) << k;
    }
    for (; to < 4; to++) g_others[to].is = Other::NONE;
    if (!there) g_held = {}, pointing = false;  // (it's on the table)
    if (touched) g_held.touched = true, g_held.touch[0] = touch[0], g_held.touch[1] = touch[1];
    g_facing[0].next(g_held.accel, g_held.turn, FIELD);
    padscore_field();
    return asked;
}
