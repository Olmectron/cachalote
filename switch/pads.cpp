#include "pads.h"

#include <switch.h>

#include <algorithm>

using namespace controls;
namespace pads {
bool (*linked)(Hand &h);
int place[4] = {160, 0, 960, 720};
static constexpr u32 OWN = 4;  // the console's own, after the four players'
static PadState g_pads[5];
static HidSixAxisSensorHandle g_full[5], g_pair[4][2], g_left[4], g_right[4];
static bool g_sensors;

void start() {
    padConfigureInput(4, HidNpadStyleSet_NpadStandard);
    hidSetNpadJoyHoldType(HidNpadJoyHoldType_Horizontal);  // (a single Joy-Con: its stick is turned by the system, and SL and SR are at its top)
    for (u32 k = 0; k < 4; k++) padInitializeWithMask(&g_pads[k], BITL(HidNpadIdType_No1 + k));
    padInitializeWithMask(&g_pads[OWN], BITL(HidNpadIdType_Handheld));
    hidInitializeTouchScreen();
}
void sensors(bool on) {
    if (on == g_sensors) return;
    const auto each = [&](HidSixAxisSensorHandle *h, s32 n, HidNpadIdType id, HidNpadStyleTag style) {
        if (on && R_FAILED(hidGetSixAxisSensorHandles(h, n, id, style))) return;
        for (s32 k = 0; k < n; k++) on ? hidStartSixAxisSensor(h[k]) : hidStopSixAxisSensor(h[k]);
    };
    for (u32 k = 0; k < 4; k++) {
        const HidNpadIdType id = (HidNpadIdType)(HidNpadIdType_No1 + k);
        each(&g_full[k], 1, id, HidNpadStyleTag_NpadFullKey), each(g_pair[k], 2, id, HidNpadStyleTag_NpadJoyDual);
        each(&g_left[k], 1, id, HidNpadStyleTag_NpadJoyLeft), each(&g_right[k], 1, id, HidNpadStyleTag_NpadJoyRight);
    }
    each(&g_full[OWN], 1, HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld);
    g_sensors = on;
}
void update() { for (PadState &p : g_pads) padUpdate(&p); }

static Motion felt(HidSixAxisSensorHandle h) {
    Motion m;
    HidSixAxisSensorState s;
    if (!g_sensors || !hidGetSixAxisSensorStates(h, &s, 1) || !(s.acceleration.x || s.acceleration.y || s.acceleration.z)) return m;
    m.here = true;
    m.down[0] = s.acceleration.x, m.down[1] = s.acceleration.y, m.down[2] = s.acceleration.z;
    m.turn[0] = s.angular_velocity.x, m.turn[1] = s.angular_velocity.y, m.turn[2] = s.angular_velocity.z;
    return m;
}
struct Is { u64 from; u32 to; };
template <size_t N> static u32 as(const Is (&is)[N], u64 b) {
    u32 to = 0;
    for (const Is &i : is) if (b & i.from) to |= i.to;
    return to;
}
// A full controller, two Joy-Cons, the console's own; and one Joy-Con: by where its buttons are, sideways and upright
static const Is k_all[] = {{HidNpadButton_A, A}, {HidNpadButton_B, B}, {HidNpadButton_X, X}, {HidNpadButton_Y, Y}, {HidNpadButton_Up, UP}, {HidNpadButton_Down, DOWN}, {HidNpadButton_Left, LEFT}, {HidNpadButton_Right, RIGHT},
    {HidNpadButton_L, L}, {HidNpadButton_R, R}, {HidNpadButton_Plus, PLUS}, {HidNpadButton_Minus, MINUS}, {HidNpadButton_ZL, ZL}, {HidNpadButton_ZR, ZR}, {HidNpadButton_StickL, L3}, {HidNpadButton_StickR, R3}};
static const Is k_left[] = {{HidNpadButton_Down, A}, {HidNpadButton_Left, B}, {HidNpadButton_Right, X}, {HidNpadButton_Up, Y}, {HidNpadButton_LeftSL, L}, {HidNpadButton_LeftSR, R}, {HidNpadButton_Minus, PLUS}, {HidNpadButton_StickL, L3}};
static const Is k_right[] = {{HidNpadButton_X, A}, {HidNpadButton_A, B}, {HidNpadButton_Y, X}, {HidNpadButton_B, Y}, {HidNpadButton_RightSL, L}, {HidNpadButton_RightSR, R}, {HidNpadButton_Plus, PLUS}, {HidNpadButton_StickR, L3}};
static const Is k_left_up[] = {{HidNpadButton_Right, A}, {HidNpadButton_Down, B}, {HidNpadButton_Up, X}, {HidNpadButton_Left, Y}, {HidNpadButton_L, R}, {HidNpadButton_ZL, ZR}, {HidNpadButton_Minus, PLUS}, {HidNpadButton_StickL, R3}};
static const Is k_right_up[] = {{HidNpadButton_A, A}, {HidNpadButton_B, B}, {HidNpadButton_X, X}, {HidNpadButton_Y, Y}, {HidNpadButton_R, R}, {HidNpadButton_ZR, ZR}, {HidNpadButton_Plus, PLUS}, {HidNpadButton_StickR, R3}};
static void turned(Motion &m, bool left) {  // a Joy-Con sideways: its top is to the left (the left one) or to the right
    for (float *v : {m.down, m.turn}) {
        const float x = v[0], y = v[1];
        v[0] = left ? -y : y, v[1] = left ? x : -x;
    }
}
static Hand of(u32 k, bool upright) {
    const PadState &p = g_pads[k];
    Hand h;
    if (!(h.here = padIsConnected(&p))) return h;
    const u64 b = padGetButtons(&p);
    const u32 style = padGetStyleSet(&p);
    const HidAnalogStickState s[2] = {padGetStickPos(&p, 0), padGetStickPos(&p, 1)};
    for (u32 j = 0; j < 2; j++) h.stick[j][0] = s[j].x / 32767.0f, h.stick[j][1] = s[j].y / 32767.0f;
    if (k != OWN && !(style & (HidNpadStyleTag_NpadFullKey | HidNpadStyleTag_NpadJoyDual)) && style & (HidNpadStyleTag_NpadJoyLeft | HidNpadStyleTag_NpadJoyRight)) {
        const bool left = style & HidNpadStyleTag_NpadJoyLeft;
        const float x = h.stick[!left][0], y = h.stick[!left][1];  // (as it's seen sideways)
        h.stick[0][0] = upright ? left ? y : -y : x, h.stick[0][1] = upright ? left ? -x : x : y, h.stick[1][0] = h.stick[1][1] = 0;
        h.single = !upright, h.points = upright, h.motion = felt((left ? g_left : g_right)[k]);
        if (upright) h.buttons = left ? as(k_left_up, b) : as(k_right_up, b);
        else h.buttons = left ? as(k_left, b) : as(k_right, b), turned(h.motion, left);
        return h;
    }
    h.buttons = as(k_all, b);
    if (k != OWN && style & HidNpadStyleTag_NpadJoyDual) {  // the right one is what points, the left one is the other hand's
        const u32 a = padGetAttributes(&p);
        const bool l = a & HidNpadAttribute_IsLeftConnected, r = a & HidNpadAttribute_IsRightConnected;
        h.points = true, h.motion = felt(g_pair[k][r || !l]);
        if (l && r) h.left = felt(g_pair[k][0]);
    } else h.motion = felt(g_full[k]);
    return h;
}
Hand hand(u32 player, const Settings &s) {
    Hand h = of(player, s.upright);
    if (player == s.own) {
        Hand own = of(OWN, false);
        HidTouchScreenState t{};
        if (s.touch_points && hidGetTouchScreenStates(&t, 1) && t.count) {
            const float x = ((int)t.touches[0].x - place[0]) * 2.0f / place[2] - 1, y = 1 - ((int)t.touches[0].y - place[1]) * 2.0f / place[3];
            if (x >= -1.05f && x <= 1.05f && y >= -1.05f && y <= 1.05f) own.here = own.touching = true, own.touch[0] = x, own.touch[1] = y;
        }
        h.add(own);
    }
    h.turns = s.motion_points;
    if (Hand o; linked && player == s.linked && linked(o)) {
        if (place[2] * 9 == place[3] * 16) o.touch[1] *= 4 / 3.0f;  // (a wide picture is sent with bars above and below)
        if (!s.link_touch || std::abs(o.touch[1]) > 1.05f) o.touching = false;
        o.turns = s.link_motion, h.add(o);
    }
    if (!player) h.here = true;  // (a program with no controller at all would only ask for one)
    return h;
}
bool here(u32 k) { return padIsConnected(&g_pads[k]); }
u32 anybody() {
    u32 b = 0;
    Hand o;
    const auto add = [&](Hand h) { Player p; if (h.here) h.motion.here = false, b |= p.held(h, 0) & ~TOUCH; };
    for (u32 k = 0; k < 5; k++) add(of(k, false));
    if (linked && linked(o)) add(o);
    return b;
}
bool touched(int &x, int &y) {
    HidTouchScreenState t{};
    if (!hidGetTouchScreenStates(&t, 1) || !t.count) return false;
    return x = t.touches[0].x, y = t.touches[0].y, true;
}
bool leaving() {
    const u64 both = HidNpadButton_Plus | HidNpadButton_Minus;
    for (const PadState &p : g_pads) if ((padGetButtons(&p) & both) == both) return true;
    return false;
}
void arrange() {
    HidLaControllerSupportArg a;
    hidLaCreateControllerSupportArg(&a);
    a.hdr.player_count_min = 0, a.hdr.player_count_max = 4, a.hdr.enable_take_over_connection = 1, a.hdr.enable_left_justify = 0, a.hdr.enable_permit_joy_dual = 1;
    if (const Result rc = hidLaShowControllerSupport(nullptr, &a); R_FAILED(rc)) LOG("[pads] the system's controllers screen: %x\n", rc);
}
}  // namespace pads
