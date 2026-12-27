// The GamePad (vpad).
#include "pads.h"

#include <cmath>

#include "cafe.h"

Held g_held;
Facing g_facing[5];

namespace {
struct Touch { b16 x, y, touched, wrong; };
struct Status {
    b32 held, pressed, let_go;
    bf left[2], right[2], accel[3], accel_size, accel_change, vertical[2], turn[3], angle[3];
    u8 error, a;
    Touch raw, once, twice;
    b16 b;
    bf facing[9];
    b32 headphones;
    bf north[3];
    u8 volume, battery, mic, volume2, c[8];
};
static_assert(offsetof(Status, raw) == 0x52 && offsetof(Status, facing) == 0x6C && sizeof(Status) == 0xAC);

u32 before;
u32 with_sticks(const Held &h) {  // the sticks as buttons too
    u32 b = h.buttons;
    if (h.left[0] < -.5f) b |= 0x40000000;
    if (h.left[0] > .5f) b |= 0x20000000;
    if (h.left[1] > .5f) b |= 0x10000000;
    if (h.left[1] < -.5f) b |= 0x08000000;
    if (h.right[0] < -.5f) b |= 0x04000000;
    if (h.right[0] > .5f) b |= 0x02000000;
    if (h.right[1] > .5f) b |= 0x01000000;
    if (h.right[1] < -.5f) b |= 0x00800000;
    return b;
}
s32 VPADRead(u32 which, Status *to, u32 n, b32 *error) {
    if (which || !to || !n) { if (error) *error = (u32)-2; return 0; }
    static u64 last;
    const u64 t = now();
    if (t - last < ms(4)) { if (error) *error = (u32)-1; return 0; }  // (no new sample: there's one each 5 ms)
    last = t;
    const Held &h = g_held;
    const u32 b = with_sticks(h);
    memset(to, 0, sizeof *to);
    to->held = b, to->pressed = b & ~before, to->let_go = before & ~b, before = b;
    for (u32 k = 0; k < 2; k++) to->left[k] = h.left[k], to->right[k] = h.right[k];
    for (u32 k = 0; k < 3; k++) to->accel[k] = h.accel[k], to->turn[k] = h.turn[k], to->angle[k] = g_facing[0].angle[k];
    static float size = 1;
    const float now_size = std::hypot(h.accel[0], h.accel[1], h.accel[2]);
    to->accel_size = now_size, to->accel_change = std::fabs(now_size - size), size = now_size;
    to->vertical[0] = std::hypot(h.accel[0], h.accel[1]), to->vertical[1] = -h.accel[2];
    for (u32 k = 0; k < 9; k++) to->facing[k] = g_facing[0].is[k];
    static Touch p;  // (once let go, it's still told where that was)
    if (h.touched) p.x = (u16)(h.touch[0] * 4095), p.y = (u16)((1 - h.touch[1]) * 4095);
    p.touched = h.touched, p.wrong = h.touched ? 0 : 3;
    to->raw = to->once = to->twice = p, to->volume = to->volume2 = 128, to->battery = 6;
    if (error) *error = 0;
    return 1;
}
void VPADGetTPCalibratedPoint(u32, Touch *to, const Touch *from) {
    const Touch f = *from;
    to->x = (u16)(f.x * 1280 / 4096), to->y = (u16)(720 - f.y * 720 / 4096 - 1), to->touched = (u16)f.touched, to->wrong = (u16)f.wrong;
}
void VPADGetTPCalibratedPointEx(u32 a, u32 size, Touch *to, const Touch *from) {
    VPADGetTPCalibratedPoint(a, to, from);
    if (size == 0) to->x = (u16)(to->x * 1920 / 1280), to->y = (u16)(to->y * 1080 / 720);
    if (size == 2) to->x = (u16)(to->x * 854 / 1280), to->y = (u16)(to->y * 480 / 720);
}
// (it shakes as those bits say, 120 a second, and stops at their end)
u8 g_shakes[15];
u64 g_since, g_until;
u32 VPADControlMotor(u32, const u8 *p, u32 n) {
    g_since = now(), g_until = p ? g_since + ms(std::min(n, 120u) * 25 / 3) : 0;
    if (p) memcpy(g_shakes, p, (std::min(n, 120u) + 7) / 8);
    return 0;
}
void VPADStopMotor(u32) { g_until = 0; }
void VPADSetGyroDirection(u32, const bf *is) { for (u32 k = 0; k < 9; k++) g_facing[0].is[k] = is[k]; }
void VPADSetGyroAngle(u32, float x, float y, float z) { g_facing[0].angle[0] = x, g_facing[0].angle[1] = y, g_facing[0].angle[2] = z; }
u32 zero() { return 0; }
void drift_mode(u32, b32 *mode) { if (mode) *mode = 0; }

const Export k_vpad[] = {
    OURS(VPADRead), OURS(VPADGetTPCalibratedPoint), OURS(VPADGetTPCalibratedPointEx), OURS(VPADControlMotor), OURS(VPADStopMotor), NAMED("VPADInit", zero), NAMED("VPADSetTPCalibrationParam", zero),
    // (how a turn is worked out from what's measured: ours comes worked out already)
    NAMED("VPADGetGyroZeroDriftMode", drift_mode), NAMED("VPADSetGyroZeroDriftMode", zero), OURS(VPADSetGyroDirection), OURS(VPADSetGyroAngle), NAMED("VPADDisableGyroDirRevise", zero),
    NAMED("VPADEnableGyroDirRevise", zero), NAMED("VPADSetGyroDirReviseBase", zero), NAMED("VPADSetGyroDirReviseParam", zero), NAMED("VPADSetStickOrigin", zero),
};
const Export k_base[] = {NAMED("VPADBASEGetHeadphoneStatus", zero)};
const Joins a("vpad", k_vpad), b("vpadbase", k_base);
}  // namespace
bool gamepad_rumbles() { return g_until > now() && g_shakes[(now() - g_since) * 120 / TICKS % 120 / 8] >> (now() - g_since) * 120 / TICKS % 8 & 1; }
