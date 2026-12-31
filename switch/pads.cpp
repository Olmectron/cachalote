#include "pads.h"

#include <switch.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

using namespace controls;
namespace pads {
bool (*linked)(Hand &h);
int place[4] = {160, 0, 960, 720};
static constexpr u32 OWN = 4;  // the console's own, after the four players'
static PadState g_pads[5];
static HidSixAxisSensorHandle g_full[5], g_pair[4][2], g_left[4], g_right[4];
static bool g_sensors;
static u32 g_leaves;  // of g_pads, who held + and - last
// A mouse: a Joy-Con 2 of a player's, laid on its side on a table (the Switch 2's), or a USB one, which is of whoever has the console's own controls
struct Mouse {
    Laid laid;
    bool left = false;
    float moved[2]{};  // since the last time, of a screen of 1280x720
};
static Mouse g_mouse[4];
static struct { bool here; u32 buttons; u64 seen; float moved[2]; } g_usb;
#ifdef __SWITCH2__
static PadPointer g_eyes[4];
static bool g_sees;
#endif

void start() {
    padConfigureInput(4, HidNpadStyleSet_NpadStandard | HidNpadStyleTag_NpadGc);
    // (a single Joy-Con's stick and buttons are asked for as they are on it, and `of` turns them. Told that it's held sideways, the console may turn one itself: twice is the other way round)
    hidSetNpadJoyHoldType(HidNpadJoyHoldType_Vertical);
    for (u32 k = 0; k < 4; k++) padInitializeWithMask(&g_pads[k], BITL(HidNpadIdType_No1 + k));
    padInitializeWithMask(&g_pads[OWN], BITL(HidNpadIdType_Handheld));
    hidInitializeTouchScreen(), hidInitializeMouse();
#ifdef __SWITCH2__
    g_sees = true;
    for (PadPointer &p : g_eyes) if (const Result rc = padPointerInitialize(&p, 1280, 720); g_sees && R_FAILED(rc)) g_sees = false, LOG("[pads] no Joy-Con as a mouse: %x\n", rc);
#endif
}
void stop() {
#ifdef __SWITCH2__
    if (std::exchange(g_sees, false)) for (PadPointer &p : g_eyes) padPointerExit(&p);
#endif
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
static void mice();
void update() {
    for (PadState &p : g_pads) padUpdate(&p);
    mice();
}

static Motion felt(HidSixAxisSensorHandle h) {
    Motion m;
    HidSixAxisSensorState s;
    if (!g_sensors || !hidGetSixAxisSensorStates(h, &s, 1) || !(s.acceleration.x || s.acceleration.y || s.acceleration.z)) return m;
    m.here = true;
    m.down[0] = s.acceleration.x, m.down[1] = s.acceleration.y, m.down[2] = s.acceleration.z;
    m.turn[0] = s.angular_velocity.x, m.turn[1] = s.angular_velocity.y, m.turn[2] = s.angular_velocity.z;
    return m;
}
// (libounce's pointer says which Joy-Con it follows and how far that one went, not whether it's on a table)
static void mice() {
#ifdef __SWITCH2__
    if (g_sees) for (u32 k = 0; k < 4; k++) {
        PadPointer &p = g_eyes[k];
        Mouse &m = g_mouse[k];
        padPointerUpdate(&p, &g_pads[k]);
        const bool left = p.side == PadPointerSide_Left;
        if (left != m.left) m = {}, m.left = left;
        const u32 style = padGetStyleSet(&g_pads[k]);
        const Motion f = !p.active ? Motion{} : style & HidNpadStyleTag_NpadJoyDual ? felt(g_pair[k][!left]) : felt((left ? g_left : g_right)[k]);
        m.laid.step(p.active, f, std::abs(p.delta_x) + std::abs(p.delta_y), padPointerGetButtons(&p));
        m.moved[0] = m.laid.on ? p.delta_x : 0, m.moved[1] = m.laid.on ? p.delta_y : 0;
    }
#endif
    HidMouseState s[16];
    const size_t n = hidGetMouseStates(s, 16);
    g_usb.moved[0] = g_usb.moved[1] = 0;
    if (!(g_usb.here = n && s[0].attributes & HidMouseAttribute_IsConnected)) return void(g_usb.seen = 0);
    if (g_usb.seen) for (size_t k = 0; k < n && s[k].sampling_number > g_usb.seen; k++) g_usb.moved[0] += s[k].delta_x, g_usb.moved[1] += s[k].delta_y;
    g_usb.seen = s[0].sampling_number, g_usb.buttons = s[0].buttons;
}
static void slides(Hand &h, const float *moved) { h.slid[0] += moved[0] * 2 / place[2], h.slid[1] -= moved[1] * 2 / place[3]; }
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
static const Is k_left_up[] = {{HidNpadButton_Right, A}, {HidNpadButton_Down, B}, {HidNpadButton_Up, X}, {HidNpadButton_Left, Y}, {HidNpadButton_L, R}, {HidNpadButton_ZL, ZR}, {HidNpadButton_LeftSL, MINUS}, {HidNpadButton_LeftSR, L3}, {HidNpadButton_Minus, PLUS}, {HidNpadButton_StickL, R3}};
static const Is k_right_up[] = {{HidNpadButton_A, A}, {HidNpadButton_B, B}, {HidNpadButton_X, X}, {HidNpadButton_Y, Y}, {HidNpadButton_R, R}, {HidNpadButton_ZR, ZR}, {HidNpadButton_RightSL, MINUS}, {HidNpadButton_RightSR, L3}, {HidNpadButton_Plus, PLUS}, {HidNpadButton_StickR, R3}};
static void turned(Motion &m, bool left) {  // a Joy-Con sideways: its top is to the left (the left one) or to the right
    for (float *v : {m.down, m.turn}) {
        const float x = v[0], y = v[1];
        v[0] = left ? -y : y, v[1] = left ? x : -x;
    }
}
static Hand of(u32 k, bool upright, bool left_remote = false, bool mouse = false) {
    const PadState &p = g_pads[k];
    Hand h;
    if (!(h.here = padIsConnected(&p))) return h;
    const u64 b = padGetButtons(&p);
    const u32 style = padGetStyleSet(&p);
    const Mouse *const m = mouse && k != OWN && g_mouse[k].laid.on ? &g_mouse[k] : nullptr;
    const HidAnalogStickState s[2] = {padGetStickPos(&p, 0), padGetStickPos(&p, 1)};
    for (u32 j = 0; j < 2; j++) h.stick[j][0] = s[j].x / 32767.0f, h.stick[j][1] = s[j].y / 32767.0f;
    if (style & HidNpadStyleTag_NpadGc) for (u32 j = 0; j < 2; j++) h.trigger[j] = std::max(0.0f, ((int)padGetGcTriggerPos(&p, j) - 0x800) / (float)(0x7FFF - 0x800));  // (at rest it isn't quite 0)
    if (k != OWN && !(style & (HidNpadStyleTag_NpadFullKey | HidNpadStyleTag_NpadJoyDual)) && style & (HidNpadStyleTag_NpadJoyLeft | HidNpadStyleTag_NpadJoyRight)) {
        const bool left = style & HidNpadStyleTag_NpadJoyLeft;
        upright |= m != nullptr;
        const float x = h.stick[!left][0], y = h.stick[!left][1];  // (as it's seen upright, whatever the hold type)
        h.stick[0][0] = upright ? x : left ? -y : y, h.stick[0][1] = upright ? y : left ? x : -x, h.stick[1][0] = h.stick[1][1] = 0;
        h.single = !upright, h.points = upright, h.motion = felt((left ? g_left : g_right)[k]);
        static u32 told;
        if (const u32 bit = 1u << (2 * k + left); std::max(std::abs(x), std::abs(y)) > .8f && !(told & bit))
            told |= bit, LOG("[pads] a %s Joy-Con alone, held %s: its stick at %.1f %.1f, what's down for it %.1f %.1f %.1f\n", left ? "left" : "right", upright ? "upright" : "sideways", x, y, h.motion.down[0], h.motion.down[1], h.motion.down[2]);
        if (upright) h.buttons = left ? as(k_left_up, b) : as(k_right_up, b);
        else h.buttons = left ? as(k_left, b) : as(k_right, b), turned(h.motion, left);
        if (m) h.lay(), slides(h, m->moved);
        return h;
    }
    h.buttons = as(k_all, b);
    if (k != OWN && style & HidNpadStyleTag_NpadJoyDual) {  // the right one is what points, the left one is the other hand's
        const u32 a = padGetAttributes(&p);
        const bool l = a & HidNpadAttribute_IsLeftConnected, r = a & HidNpadAttribute_IsRightConnected;
        h.points = true, h.motion = felt(g_pair[k][r || !l]);
        if (l && r) h.left = felt(g_pair[k][0]);
        if (l && r && (m ? m->left : left_remote)) h.mirror();  // (the one that's a mouse is the one that points)
        if (m) h.lay(), slides(h, m->moved);
    } else h.motion = felt(g_full[k]);
    return h;
}
Hand hand(u32 player, const Settings &s, Kind is) {
    const bool points = is == NUNCHUK || is == REMOTE || is == SIDEWAYS, mouse = points && s.mouse_points;
    Hand h = of(player, s.stands(is), points && s.left_remote, mouse);
    if (player == s.own) {
        Hand own = of(OWN, false);
        if (mouse && g_usb.here) {
            own.here |= g_usb.moved[0] || g_usb.moved[1] || g_usb.buttons, slides(own, g_usb.moved);
            own.buttons |= (g_usb.buttons & HidMouseButton_Left ? CLICK : 0) | (g_usb.buttons & HidMouseButton_Right ? CLICK_2 : 0);
        }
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
u32 sides(u32 k, const Settings &s, Kind is) {
    constexpr u32 both = HidNpadAttribute_IsLeftConnected | HidNpadAttribute_IsRightConnected;
    if ((is != NUNCHUK && is != REMOTE) || !(padGetStyleSet(&g_pads[k]) & HidNpadStyleTag_NpadJoyDual) || (padGetAttributes(&g_pads[k]) & both) != both) return 3;
    return (s.mouse_points && g_mouse[k].laid.on ? g_mouse[k].left : s.left_remote) ? 1 : 2;
}
u32 anybody() {
    u32 b = 0;
    Hand o;
    const auto add = [&](Hand h) { Player p; if (h.here) h.motion.here = false, b |= p.held(h, 0) & ~TOUCH; };
    for (u32 k = 0; k < 5; k++) add(of(k, false, false, true));
    if (g_usb.here) b |= (g_usb.buttons & HidMouseButton_Left ? CLICK : 0) | (g_usb.buttons & HidMouseButton_Right ? CLICK_2 : 0);
    if (linked && linked(o)) add(o);
    return b;
}
bool touched(int &x, int &y) {
    HidTouchScreenState t{};
    if (!hidGetTouchScreenStates(&t, 1) || !t.count) return false;
    return x = t.touches[0].x, y = t.touches[0].y, true;
}
bool leaving() {
    // (a Joy-Con by itself has one of the two: with it, SL and SR)
    constexpr u64 ways[] = {HidNpadButton_Plus | HidNpadButton_Minus, HidNpadButton_LeftSL | HidNpadButton_LeftSR | HidNpadButton_Minus, HidNpadButton_RightSL | HidNpadButton_RightSR | HidNpadButton_Plus};
    for (const PadState &p : g_pads) for (const u64 w : ways) if ((padGetButtons(&p) & w) == w) return g_leaves = &p - g_pads, true;
    return false;
}
Holder who(const Settings &s, bool wii, bool cafe, int nobody) {
    Holder h;
    const bool some = leaving();
    h.player = some ? g_leaves == OWN ? s.own : g_leaves : nobody;
    if (h.player < 0) return h;
    if (!some) return h.has = Holder::LINKED, h.moves = h.points = s.link_motion, h.touches = s.link_touch, h;
    const PadState &p = g_pads[g_leaves];
    const u32 style = padGetStyleSet(&p);
    const Kind is = cafe ? s.of_cafe(h.player) : s.of(h.player, wii);
    h.moves = !(style & HidNpadStyleTag_NpadGc), h.points = s.motion_points;
    if (g_leaves == OWN) h.has = Holder::OWN, h.touches = s.touch_points && appletGetOperationMode() == AppletOperationMode_Handheld;
    else if (style & HidNpadStyleTag_NpadFullKey || !(style & (HidNpadStyleTag_NpadJoyDual | HidNpadStyleTag_NpadJoyLeft | HidNpadStyleTag_NpadJoyRight))) h.has = Holder::FULL;
    else if (style & HidNpadStyleTag_NpadJoyDual) h.has = Holder::PAIR;
    else h.has = style & HidNpadStyleTag_NpadJoyLeft ? s.stands(is) ? Holder::LEFT_UP : Holder::LEFT_SIDE : s.stands(is) ? Holder::RIGHT_UP : Holder::RIGHT_SIDE;
    return h;
}
u32 holding(const Holder &h, const Settings &s, Kind is) {
    Hand o = hand(h.player, s, is);
    Player p;
    o.motion.here = false;
    return o.here ? p.held(o, 0) : 0;
}
void arrange() {
    HidLaControllerSupportArg a;
    hidLaCreateControllerSupportArg(&a);
    a.hdr.player_count_min = 0, a.hdr.player_count_max = 4, a.hdr.enable_take_over_connection = 1, a.hdr.enable_left_justify = 0, a.hdr.enable_permit_joy_dual = 1;
    hidSetNpadJoyHoldType(HidNpadJoyHoldType_Horizontal);  // (how that screen shows a single one)
    if (const Result rc = hidLaShowControllerSupport(nullptr, &a); R_FAILED(rc)) LOG("[pads] the system's controllers screen: %x\n", rc);
    hidSetNpadJoyHoldType(HidNpadJoyHoldType_Vertical);
}
}  // namespace pads
