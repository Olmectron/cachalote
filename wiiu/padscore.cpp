// The other controllers (padscore): Wii Remotes, with a Nunchuk or a Classic Controller or alone, and Pro Controllers. KPAD's functions are what the programs
// use: a list of moments since the last time, worked out. WPAD's are what's under them.
#include <algorithm>
#include <cmath>
#include <deque>

#include "cafe.h"
#include "pads.h"

Other g_others[4];
Thread *system_thread(const char *name, void (*next)(Cpu &), u32 priority, u32 affinity);
bool gamepad_rumbles();

namespace {
enum Type : u8 { T_REMOTE = 0, T_NUNCHUK = 1, T_CLASSIC = 2, T_PLUS = 5, T_PLUS_NUNCHUK = 6, T_PLUS_CLASSIC = 7, T_PRO = 0x1F, T_NONE = 0xFD };
struct KStatus {
    b32 held, pressed, let_go;
    bf accel[3], size, change;
    bf at[2], moved[2], moved_size, angle[2], angle_moved[2], angle_size, far, far_moved, far_size, down[2];
    u8 type; s8 error; u8 sees, format;
    union {
        struct { bf stick[2], accel[3], size, change; b32 held, pressed, let_go; } nunchuk;
        struct { b32 held, pressed, let_go; bf left[2], right[2], triggers[2]; } classic;
        struct { b32 held, pressed, let_go; bf left[2], right[2]; b32 charging, wired; } pro;
        b32 room[20];
    };
    bf turn[3], angles[3], facing[9];
    b32 a;
};
static_assert(offsetof(KStatus, at) == 0x20 && offsetof(KStatus, far) == 0x48 && offsetof(KStatus, down) == 0x54 && offsetof(KStatus, type) == 0x5C && offsetof(KStatus, room) == 0x60 && offsetof(KStatus, turn) == 0xB0 && sizeof(KStatus) == 0xF0);

struct Channel {
    u32 taken = 0, held = 0, more = 0;          // moments given; what was held in the last
    float size = 1, second = 1, at[2]{};
    bool there = false, pointer = true, motor = false;
    u8 type = T_NONE;
    u32 format = 0;
    u32 connect[2]{}, plug[2]{}, sample[2]{};   // the program's functions: WPAD's, KPAD's
    Repeat repeat, repeat_more;
} g_channel[4];
bool g_pros, g_remotes = true;                  // the program knows Pro Controllers: it says so. That it doesn't want remotes, too
u8 type_of(u32 k) {
    const Other &o = g_others[k];
    switch (o.is) {
        case Other::NONE: return T_NONE;
        case Other::PRO: return g_pros ? T_PRO : g_remotes ? T_CLASSIC : T_NONE;  // (to one that doesn't know them, it's what's most alike)
        case Other::CLASSIC: return !g_remotes ? T_NONE : o.sensing ? T_PLUS_CLASSIC : T_CLASSIC;
        case Other::NUNCHUK: return !g_remotes ? T_NONE : o.sensing ? T_PLUS_NUNCHUK : T_NUNCHUK;
        case Other::REMOTE: return !g_remotes ? T_NONE : o.sensing ? T_PLUS : T_REMOTE;
    }
    return T_NONE;
}

// ---- the program's functions that are told something, called from a thread of the system's
struct Call { u32 to, a[3]; };
std::deque<Call> g_calls;
constexpr u32 CALLS = 0xF11E0100;
void calls_next(Cpu &c) {
    if (g_calls.empty()) return wait(CALLS);
    const Call l = g_calls.front();
    g_calls.pop_front(), c.gpr[0] = l.to;
    for (u32 k = 0; k < 3; k++) c.gpr[3 + k] = l.a[k];
}
void call(u32 to, u32 a, u32 b = 0, u32 c = 0) {
    static bool started;
    if (!to) return;
    if (!started) started = true, system_thread("controllers", calls_next, 0, 2);
    g_calls.push_back({to, {a, b, c}}), wake(CALLS);
}
u32 set(u32 &one, u32 to) { return std::exchange(one, to); }
template <u32 (Channel::*list)[2], u32 which> u32 tell(u32 k, u32 to) { return k < 4 ? set((g_channel[k].*list)[which], to) : 0; }

// ---- what a moment is as a program's
void change_of(b32 *to, u32 held, u32 &before) { to[0] = held, to[1] = held & ~before, to[2] = before & ~held, before = held; }  // held, pressed, let go
u32 with_sticks(const Other::Moment &m, bool pro) {  // they're buttons too: to the left, the right, down, up
    const auto of = [](const float *s) { return (s[0] < -.5f ? 1u : 0) | (s[0] > .5f ? 2u : 0) | (s[1] < -.5f ? 4u : 0) | (s[1] > .5f ? 8u : 0); };
    return pro ? m.more | of(m.left) << 18 | of(m.right) << 22 : (m.more & 0xFFFF) | of(m.left) << 16 | of(m.right) << 20;
}
void fill(u32 k, const Other::Moment &m, KStatus &s) {
    Channel &c = g_channel[k];
    const u8 type = type_of(k);
    memset(&s, 0, sizeof s);
    s.type = type, s.format = c.format;
    const auto size_of = [](const float *v, float &was, bf &size, bf &change) { const float n = std::hypot(v[0], v[1], v[2]); size = n, change = std::fabs(n - was), was = n; };
    if (type == T_PRO) {
        change_of(&s.pro.held, with_sticks(m, true), c.more), s.pro.held = s.pro.held | c.repeat_more.bit(s.pro.held, s.pro.pressed);
        for (u32 j = 0; j < 2; j++) s.pro.left[j] = m.left[j], s.pro.right[j] = m.right[j];
        return;
    }
    change_of(&s.held, m.core, c.held), s.held = s.held | c.repeat.bit(s.held, s.pressed);
    for (u32 j = 0; j < 3; j++) s.accel[j] = m.accel[j];
    size_of(m.accel, c.size, s.size, s.change), s.down[0] = std::hypot(m.accel[0], m.accel[1]), s.down[1] = -m.accel[2];
    s.angle[0] = s.angle[1] = 0, s.angle[0] = 1.f, s.far = 1.5f;
    if (m.points && c.pointer) {
        s.sees = 2, s.angle[0] = m.lean[0], s.angle[1] = m.lean[1];
        for (u32 j = 0; j < 2; j++) s.moved[j] = m.point[j] - c.at[j], c.at[j] = m.point[j];
        s.moved_size = std::hypot((float)s.moved[0], (float)s.moved[1]);
    }
    for (u32 j = 0; j < 2; j++) s.at[j] = c.at[j];
    if (type == T_NUNCHUK || type == T_PLUS_NUNCHUK) {
        s.nunchuk.held = s.held, s.nunchuk.pressed = s.pressed, s.nunchuk.let_go = s.let_go;
        for (u32 j = 0; j < 2; j++) s.nunchuk.stick[j] = m.left[j];
        for (u32 j = 0; j < 3; j++) s.nunchuk.accel[j] = m.second[j];
        size_of(m.second, c.second, s.nunchuk.size, s.nunchuk.change);
    }
    if (type == T_CLASSIC || type == T_PLUS_CLASSIC) {
        change_of(&s.classic.held, with_sticks(m, false), c.more), s.classic.held = s.classic.held | c.repeat_more.bit(s.classic.held, s.classic.pressed);
        for (u32 j = 0; j < 2; j++) s.classic.left[j] = m.left[j], s.classic.right[j] = m.right[j];
        s.classic.triggers[0] = m.more & Other::P_L ? 1.f : 0.f, s.classic.triggers[1] = m.more & Other::P_R ? 1.f : 0.f;
    }
    const Facing &f = g_facing[1 + k];
    if (g_others[k].sensing) for (u32 j = 0; j < 9; j++) { if (j < 3) s.turn[j] = m.turn[j], s.angles[j] = f.angle[j]; s.facing[j] = f.is[j]; }
}
enum : s32 { OK = 0, NOTHING_NEW = -1, NOBODY = -2 };
u32 KPADReadEx(u32 k, KStatus *to, u32 n, bs32 *error) {
    const auto say = [&](s32 e, u32 v) { if (error) *error = e; return v; };
    if (k > 3 || type_of(k) == T_NONE) return say(NOBODY, 0);
    Channel &c = g_channel[k];
    const Other &o = g_others[k];
    n = std::min({n, o.made - c.taken, 8u}), c.taken = o.made;
    if (!n || !to) return say(NOTHING_NEW, 0);
    for (u32 j = n; j--;) fill(k, o.last[(o.made - 1 - j) % 8], to[j]);  // (the newest is the first)
    return say(OK, n);
}
u32 KPADRead(u32 k, KStatus *to, u32 n) { return KPADReadEx(k, to, n, nullptr); }
s32 WPADProbe(u32 k, b32 *type) { const u8 t = k < 4 ? type_of(k) : (u8)T_NONE; if (type) *type = t; return t == T_NONE ? -1 : 0; }
// (its own: in the units of what it has inside)
struct WStatus { b16 buttons; bs16 accel[3]; struct { bs16 x, y; b16 size; u8 id, a; } dot[4]; u8 type; s8 error; };
void WPADRead(u32 k, u8 *to) {
    if (k > 3 || !to) return;
    const u8 type = type_of(k);
    const Other &o = g_others[k];
    WStatus &s = *(WStatus *)to;
    memset(to, 0, type == T_PRO ? 0x40 : type == T_CLASSIC || type == T_PLUS_CLASSIC ? 0x36 : type == T_NUNCHUK || type == T_PLUS_NUNCHUK ? 0x32 : sizeof s);
    s.type = type, s.error = type == T_NONE ? -1 : 0;
    if (type == T_NONE || !o.made) return;
    const Other::Moment &m = o.last[(o.made - 1) % 8];
    const auto felt = [](const float *f, bs16 *v) { v[0] = (s16)(-f[0] * 100), v[1] = (s16)(f[2] * 100), v[2] = (s16)(-f[1] * 100); };
    const auto sticks = [&](u32 at, float full) { for (u32 j = 0; j < 2; j++) *(bs16 *)(to + at + 2 * j) = (s16)(m.left[j] * full), *(bs16 *)(to + at + 4 + 2 * j) = (s16)(m.right[j] * full); };
    if (type == T_PRO) { *(b32 *)(to + 0x2C) = m.more, sticks(0x30, 2047); return; }
    s.buttons = (u16)m.core, felt(m.accel, s.accel);
    if (type == T_NUNCHUK || type == T_PLUS_NUNCHUK) felt(m.second, (bs16 *)(to + 0x2A)), to[0x30] = (s8)(m.left[0] * 100), to[0x31] = (s8)(m.left[1] * 100);
    if (type == T_CLASSIC || type == T_PLUS_CLASSIC) *(b16 *)(to + 0x2A) = (u16)m.more, sticks(0x2C, 511), to[0x34] = m.more & Other::P_L ? 255 : 0, to[0x35] = m.more & Other::P_R ? 255 : 0;
}
struct Info { b32 pointer, speaker, plugged, low, empty; u8 battery, light, protocol, firmware; };
s32 WPADGetInfo(u32 k, Info *to) {
    const u8 type = k < 4 ? type_of(k) : (u8)T_NONE;
    if (type == T_NONE) return -1;
    memset(to, 0, sizeof *to), to->pointer = g_channel[k].pointer, to->plugged = type != T_REMOTE && type != T_PRO, to->battery = 4, to->light = 1 << k;
    return 0;
}
s32 WPADGetInfoAsync(u32 k, Info *to, u32 then) { const s32 r = WPADGetInfo(k, to); return call(then, k, (u32)r), r; }
s32 WPADControlDpd(u32 k, u32 how, u32 then) { if (k > 3 || type_of(k) == T_NONE) return -1; g_channel[k].pointer = how; return call(then, k, 0), 0; }
s32 WPADControlSpeaker(u32 k, u32, u32 then) { if (k > 3 || type_of(k) == T_NONE) return -1; return call(then, k, 0), 0; }
s32 WPADSetDataFormat(u32 k, u32 f) { if (k > 3 || type_of(k) == T_NONE) return -1; return g_channel[k].format = f, 0; }
u32 WPADGetDataFormat(u32 k) { return k < 4 ? g_channel[k].format : 0; }
void WPADControlMotor(u32 k, u32 on) { if (k < 4) g_channel[k].motor = on; }
void KPADEnableDPD(u32 k) { if (k < 4) g_channel[k].pointer = true; }
void KPADDisableDPD(u32 k) { if (k < 4) g_channel[k].pointer = false; }
void WPADEnableURCC(u32 on) { g_pros = on; }
void WPADEnableWiiRemote(u32 on) { g_remotes = on; }
void KPADEnableMpls(u32 k, u32) { if (k < 4) g_others[k].sensing = true; }
void KPADDisableMpls(u32 k) { if (k < 4) g_others[k].sensing = false; }
u32 WPADIsMplsAttached(u32 k) { return k < 4 && g_remotes && g_others[k].is && g_others[k].is != Other::PRO; }
u8 KPADGetMplsStatus(u32 k) { return k < 4 && g_others[k].sensing ? 5 : 0; }
void KPADSetMplsDirection(u32 k, const bf *is) { if (k < 4) for (u32 j = 0; j < 9; j++) g_facing[1 + k].is[j] = is[j]; }
void KPADSetMplsAngle(u32 k, float x, float y, float z) { if (k < 4) g_facing[1 + k].angle[0] = x, g_facing[1 + k].angle[1] = y, g_facing[1 + k].angle[2] = z; }
void KPADSetBtnRepeat(u32 k, float delay, float pulse) { if (k < 4) g_channel[k].repeat.every(delay, pulse), g_channel[k].repeat_more.every(delay, pulse); }
u32 g_most = 4;
u32 KPADSetMaxControllers(u32 n) { return g_most = n, 0; }
u32 KPADGetMaxControllers() { return g_most; }
void WPADGetAccGravityUnit(u32, u32, bs16 *to) { to[0] = to[1] = to[2] = 100; }  // (what WPADRead says for 1 g)
u32 WPADIsDpdEnabled(u32 k) { return k < 4 && g_channel[k].pointer; }
s32 WPADControlLed(u32 k, u32, u32 then) { if (k > 3 || type_of(k) == T_NONE) return -1; return call(then, k, 0), 0; }
s32 WPADSaveConfig(u32 then) { return call(then, 1), 0; }
// Something of its own memory, or of what's plugged into it: it isn't there to be read or written, and who asks is told so
s32 its_memory(u32 k, u32, u32, u32, u32 then) { return call(then, k, (u32)-1), -1; }
u32 WPADGetBatteryLevel(u32 k) { return k < 4 && type_of(k) != T_NONE ? 4 : 0; }
u32 zero() { return 0; }
u32 one() { return 1; }
u32 three() { return 3; }
s32 none() { return -1; }
void drift_mode(u32, b32 *mode) { if (mode) *mode = 0; }

const Export k_list[] = {
    OURS(KPADReadEx), OURS(KPADRead), OURS(WPADProbe), OURS(WPADRead), OURS(WPADGetInfo), OURS(WPADGetInfoAsync), OURS(WPADControlDpd), OURS(WPADControlSpeaker), OURS(WPADSetDataFormat), OURS(WPADGetDataFormat),
    OURS(WPADControlMotor), OURS(KPADEnableDPD), OURS(KPADDisableDPD), OURS(WPADEnableURCC), OURS(WPADEnableWiiRemote), OURS(KPADEnableMpls), OURS(KPADDisableMpls), OURS(WPADIsMplsAttached), OURS(KPADGetMplsStatus),
    OURS(KPADSetMplsDirection), OURS(KPADSetMplsAngle), OURS(WPADGetBatteryLevel), OURS(KPADSetBtnRepeat), OURS(KPADSetMaxControllers), OURS(KPADGetMaxControllers), NAMED("KPADGetGameMaxControllers", KPADGetMaxControllers),
    OURS(WPADGetAccGravityUnit), OURS(WPADIsDpdEnabled), OURS(WPADControlLed), OURS(WPADSaveConfig), NAMED("WPADReadMemoryAsync", its_memory), NAMED("WPADWriteMemoryAsync", its_memory), NAMED("WPADReadExtReg", its_memory),
    NAMED("WPADWriteExtReg", its_memory), NAMED("WPADIsMotorEnabled", one), NAMED("WPADGetSensorBarPosition", one), NAMED("KPADGetButtonProcMode", one), NAMED("WPADGetDpdSensitivity", three),
    {"WPADSetConnectCallback", ours<tell<&Channel::connect, 0>>, 0, nullptr, false}, {"KPADSetConnectCallback", ours<tell<&Channel::connect, 1>>, 0, nullptr, false},
    {"WPADSetExtensionCallback", ours<tell<&Channel::plug, 0>>, 0, nullptr, false}, {"KPADSetExtensionCallback", ours<tell<&Channel::plug, 1>>, 0, nullptr, false},
    {"WPADSetSamplingCallback", ours<tell<&Channel::sample, 0>>, 0, nullptr, false}, {"KPADSetSamplingCallback", ours<tell<&Channel::sample, 1>>, 0, nullptr, false},
    NAMED("KPADInitEx", zero), NAMED("KPADInit", zero), NAMED("WPADInit", zero), NAMED("WPADRegisterAllocator", zero), NAMED("KPADShutdown", zero), NAMED("KPADReset", zero), NAMED("WPADGetStatus", three), NAMED("KPADGetMplsWorkSize", zero), NAMED("KPADSetMplsWorkarea", zero),
    // (its speaker isn't heard: it never has room for more)
    NAMED("WPADCanSendStreamData", zero), NAMED("WPADSendStreamData", none), NAMED("WENCGetEncodeData", zero), NAMED("WPADGetSpeakerVolume", zero), NAMED("WPADIsSpeakerEnabled", zero),
    NAMED("WPADDisconnect", zero), NAMED("KPADGetMplsZeroDriftMode", drift_mode), NAMED("KPADSetMplsZeroDriftMode", zero), NAMED("KPADDisableMplsDirRevise", zero),
    NAMED("KPADEnableMplsDirRevise", zero), NAMED("KPADSetMplsDirReviseBase", zero), NAMED("KPADSetMplsDirReviseParam", zero), NAMED("KPADEnableMplsDpdRevise", zero),
    NAMED("KPADDisableMplsDpdRevise", zero), NAMED("KPADSetMplsDpdReviseParam", zero), NAMED("KPADSetPosParam", zero), NAMED("KPADEnableStickCrossClamp", zero),
    NAMED("WPADResetAutoSleepTimeCount", zero), NAMED("WPADSetAutoSleepTime", zero), NAMED("WPADIsMplsIntegrated", one),
};
const Joins a("padscore", k_list);
}  // namespace

bool rumbling(u32 which) { return which ? which < 5 && g_channel[which - 1].motor && type_of(which - 1) != T_NONE : gamepad_rumbles(); }
void padscore_field() {
    for (u32 k = 0; k < 4; k++) {
        Channel &c = g_channel[k];
        const u8 type = type_of(k);
        const bool there = type != T_NONE;
        if (there != c.there) {
            c.there = there, c.taken = g_others[k].made, c.held = c.more = 0, c.motor = false;
            LOG("[pads] channel %u: %s\n", k, there ? "somebody's there" : "nobody");
            for (const u32 f : c.connect) call(f, k, there ? 0 : (u32)-1);
        }
        if (type != c.type) { c.type = type; if (there) for (const u32 f : c.plug) call(f, k, type); }
        if (there && g_calls.size() < 8) for (const u32 f : c.sample) call(f, k);
    }
}
