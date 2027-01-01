#include "controls.h"

#include "../hw/joy.h"
#include "mic.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace controls {
const char *const k_kinds[KINDS] = {"GameCube controller", "Wii Remote + Nunchuk", "Wii Remote, pointing", "Wii Remote, sideways", "Classic Controller Pro", "Game Boy Advance, built in", "Game Boy Advance, another console", "Nothing", "Wii U GamePad", "Wii U Pro Controller", "Nintendo 64 controller"};
const char *const k_kind_keys[KINDS] = {"gamecube", "nunchuk", "remote", "sideways", "classic", "advance", "away", "nothing", "gamepad", "pro", "n64"};
const char *const k_sticks[3] = {"left stick", "right stick", "none"};

static constexpr const char *k_names[BUTTONS] = {"A", "B", "X", "Y", "Up", "Down", "Left", "Right", "L", "R", "+", "-", "ZL", "ZR", "L3", "R3", "LS-up", "LS-down", "LS-left", "LS-right", "RS-up", "RS-down", "RS-left", "RS-right", "Shake", "Touch", "Click", "Click-2"};

// The order of each list is what the functions below know them by
enum { G_A, G_B, G_X, G_Y, G_START, G_Z, G_L, G_R, G_UP, G_DOWN, G_LEFT, G_RIGHT, G_NEXT, G_MIC, G_L_HALF, G_R_HALF };
static const Action k_gamecube[] = {{"A", "a", A, A}, {"B", "b", B, B}, {"X", "x", X, X}, {"Y", "y", Y, Y}, {"Start", "start", PLUS, PLUS}, {"Z", "z", R, L3}, {"L", "l", ZL, L}, {"R", "r", ZR, R},
    {"Pad up", "up", UP, 0}, {"Pad down", "down", DOWN, 0}, {"Pad left", "left", LEFT, 0}, {"Pad right", "right", RIGHT, 0}, {"Play the next screen", "next", L3, 0}, {"Microphone's button", "mic", MINUS, 0}, {"L, only part of the way", "l-half", 0, 0}, {"R, only part of the way", "r-half", L, 0}};
enum { W_A, W_B, W_ONE, W_TWO, W_PLUS, W_MINUS, W_HOME, W_UP, W_DOWN, W_LEFT, W_RIGHT, W_SHAKE, W_CENTRE, W_SWING, W_C, W_Z, W_SHAKE_NUNCHUK, W_STAND = W_C, W_PUSH = W_Z };
static constexpr Action k_swing = {"Swing it with the stick", "hold-swing", 0, 0};  // (its own stick's, below: with no button, always)
static constexpr Action k_stand = {"Its front to the ceiling", "stand", 0, 0};
static const Action k_nunchuk[] = {{"A", "a", A | CLICK, A | CLICK}, {"B", "b", B | ZR | CLICK_2, B | CLICK_2}, {"1", "one", X, 0}, {"2", "two", Y, 0}, {"+", "plus", PLUS, PLUS}, {"-", "minus", MINUS, 0}, {"HOME", "home", L3, 0},
    {"Pad up", "up", UP, 0}, {"Pad down", "down", DOWN, 0}, {"Pad left", "left", LEFT, 0}, {"Pad right", "right", RIGHT, 0}, {"Shake the remote", "shake", R, X}, {"Point to the middle", "centre", R3, L3}, k_swing,
    {"C (Nunchuk)", "c", L, Y}, {"Z (Nunchuk)", "z", ZL, L}, {"Shake the Nunchuk", "shake-nunchuk", R, R}};
static const Action k_remote[] = {{"A", "a", A | CLICK, A | CLICK}, {"B", "b", B | ZL | ZR | CLICK_2, B | R | CLICK_2}, {"1", "one", X, Y}, {"2", "two", Y, X}, {"+", "plus", PLUS, PLUS}, {"-", "minus", MINUS, 0}, {"HOME", "home", L3, 0},
    {"Pad up", "up", UP | LS_UP, LS_UP}, {"Pad down", "down", DOWN | LS_DOWN, LS_DOWN}, {"Pad left", "left", LEFT | LS_LEFT, LS_LEFT}, {"Pad right", "right", RIGHT | LS_RIGHT, LS_RIGHT},
    {"Shake it", "shake", R, L}, {"Point to the middle", "centre", R3, L3}, {k_swing.name, k_swing.key, L, 0}, k_stand,
    {"Push and pull it with the stick", "hold-push", B | ZL | ZR | CLICK_2, B | R | CLICK_2}};  // (what's done with a cue, which is held by B)
// (held sideways its cross is turned: these are the directions as its player sees them)
static const Action k_sideways[] = {{"A", "a", X, X}, {"B (behind)", "b", ZL, 0}, {"1", "one", B | Y, B | Y}, {"2", "two", A, A}, {"+", "plus", PLUS, PLUS}, {"-", "minus", MINUS, L3}, {"HOME", "home", L3, 0},
    {"Pad up", "up", UP | LS_UP, LS_UP}, {"Pad down", "down", DOWN | LS_DOWN, LS_DOWN}, {"Pad left", "left", LEFT | LS_LEFT, LS_LEFT}, {"Pad right", "right", RIGHT | LS_RIGHT, LS_RIGHT},
    {"Shake it", "shake", L | R, L | R}, {"This is level; lifts it to point", "centre", R3, 0}, k_swing, {k_stand.name, k_stand.key, ZR, 0}};
enum { C_A, C_B, C_X, C_Y, C_L, C_R, C_ZL, C_ZR, C_PLUS, C_MINUS, C_HOME, C_UP, C_DOWN, C_LEFT, C_RIGHT };
static const Action k_classic[] = {{"A", "a", A, A}, {"B", "b", B, B}, {"X", "x", X, X}, {"Y", "y", Y, Y}, {"L", "l", L, L}, {"R", "r", R, R}, {"ZL", "zl", ZL, 0}, {"ZR", "zr", ZR, 0},
    {"+", "plus", PLUS, PLUS}, {"-", "minus", MINUS, L3}, {"HOME", "home", L3, 0}, {"Pad up", "up", UP, 0}, {"Pad down", "down", DOWN, 0}, {"Pad left", "left", LEFT, 0}, {"Pad right", "right", RIGHT, 0}};
enum { A_NEXT = 10 };  // (the ten before are in the order of its own register)
static const Action k_advance[] = {{"A", "a", A, A}, {"B", "b", B, B}, {"Select", "select", MINUS, L3}, {"Start", "start", PLUS, PLUS}, {"Pad right", "right", RIGHT | LS_RIGHT, LS_RIGHT}, {"Pad left", "left", LEFT | LS_LEFT, LS_LEFT},
    {"Pad up", "up", UP | LS_UP, LS_UP}, {"Pad down", "down", DOWN | LS_DOWN, LS_DOWN}, {"R", "r", R | ZR, R}, {"L", "l", L | ZL, L}, {"Play the next screen", "next", L3, 0}};
// (the finger: while its button's held, the right stick moves it, and it touches with the other)
#define BOTH {"A", "a", A, A}, {"B", "b", B, B}, {"X", "x", X, X}, {"Y", "y", Y, Y}, {"L", "l", L, L}, {"R", "r", R, R}, {"ZL", "zl", ZL, 0}, {"ZR", "zr", ZR, 0}, {"+", "plus", PLUS, PLUS}, {"-", "minus", MINUS, L3}, \
    {"Pad up", "up", UP, 0}, {"Pad down", "down", DOWN, 0}, {"Pad left", "left", LEFT, 0}, {"Pad right", "right", RIGHT, 0}, {"Left stick, pressed", "l3", L3, 0}, {"Right stick, pressed", "r3", R3, 0}
static const Action k_gamepad[] = {BOTH, {"A finger on its screen", "point", L3, 0}, {"The finger touches", "touch", ZR, 0}, {"Blow into the microphone", "blow", 0, 0}}, k_pro[] = {BOTH};
#undef BOTH
// (its stick goes as far as the thumb takes it; its four yellow buttons are a second stick's as well)
enum { N_C_UP = 6, N_PAD = 10 };
static const Action k_n64[] = {{"A", "a", A, A}, {"B", "b", B, B}, {"Start", "start", PLUS, PLUS}, {"Z", "z", ZL | ZR, L}, {"L", "l", L, L3}, {"R", "r", R, R},
    {"C up", "c-up", X, X}, {"C down", "c-down", 0, 0}, {"C left", "c-left", Y, Y}, {"C right", "c-right", 0, 0}, {"Pad up", "up", UP, 0}, {"Pad down", "down", DOWN, 0}, {"Pad left", "left", LEFT, 0}, {"Pad right", "right", RIGHT, 0}};
#define LIST(k) {k, (u32)std::size(k)}
Actions actions(Kind k) {
    static const Actions all[KINDS] = {LIST(k_gamecube), LIST(k_nunchuk), LIST(k_remote), LIST(k_sideways), LIST(k_classic), LIST(k_advance), {nullptr, 0}, {nullptr, 0}, LIST(k_gamepad), LIST(k_pro), LIST(k_n64)};
    return all[k];
}
Sticks sticks(Kind k) {
    static const StickOf n64[] = {{"Control Stick", "stick", LEFT_STICK}, {"C buttons", "c-stick", RIGHT_STICK}}, gamecube[] = {{"Control Stick", "stick", LEFT_STICK}, {"C Stick", "c-stick", RIGHT_STICK}}, nunchuk[] = {{"Nunchuk's stick", "stick", LEFT_STICK}, {"Moves where it points", "pointer", RIGHT_STICK}, {"Swings the remote", "swing", NO_STICK}},
        remote[] = {{"Moves where it points", "pointer", RIGHT_STICK}, {"Swings the remote", "swing", RIGHT_STICK}, {"Pushes and pulls it", "push", LEFT_STICK}}, sideways[] = {{"Tilts the remote", "swing", NO_STICK}, {"Lifts it to point", "pointer", RIGHT_STICK}}, classic[] = {{"Left stick", "left-stick", LEFT_STICK}, {"Right stick", "right-stick", RIGHT_STICK}};
    static const Sticks all[KINDS] = {LIST(gamecube), LIST(nunchuk), LIST(remote), LIST(sideways), LIST(classic), {nullptr, 0}, {nullptr, 0}, {nullptr, 0}, LIST(classic), LIST(classic), LIST(n64)};
    return all[k];
}

void Settings::usual(Kind k) {
    for (u32 j = 0; j < ACTIONS; j++) map[k][0][j] = map[k][1][j] = 0;
    const Actions a = actions(k);
    for (u32 j = 0; j < a.count; j++) map[k][0][j] = a.list[j].full, map[k][1][j] = a.list[j].single;
    const Sticks w = sticks(k);
    for (u32 j = 0; j < 3; j++) stick[k][j] = j < w.count ? w.list[j].full : (u8)NO_STICK;
}
// (L isn't any other's as they come: whoever gives it to something else doesn't want it to press R as well)
void Settings::set(Kind k, u32 one, u32 j, u32 b) {
    map[k][one][j] = b;
    if (k != GAMECUBE || j >= G_L_HALF) return;
    for (const u32 h : {G_L_HALF, G_R_HALF}) if (const Action &a = k_gamecube[h]; map[k][one][h] == (one ? a.single : a.full)) map[k][one][h] &= ~b;
}
Kind Settings::of(u32 k, bool wii) const {
    const Kind is = (Kind)kind[k];
    if (is == NOTHING) return NOTHING;
    if (wii) return is == ADVANCE || is == AWAY ? NUNCHUK : is;
    return is == ADVANCE || is == AWAY ? is : GAMECUBE;
}
void Settings::step(u32 k, bool wii, int by) {
    static const Kind gamecube[] = {GAMECUBE, ADVANCE, AWAY, NOTHING}, wiis[] = {NUNCHUK, REMOTE, SIDEWAYS, CLASSIC, GAMECUBE, NOTHING}, alone[] = {GAMECUBE, NOTHING};
    const Kind *const list = wii ? wiis : k_gba ? gamecube : alone;
    const int n = wii ? 6 : k_gba ? 4 : 2;
    const Kind now = !wii && !k_gba && of(k, wii) != NOTHING ? GAMECUBE : of(k, wii);
    int at = 0;
    while (at < n - 1 && list[at] != now) at++;
    at = (at + by + n) % n;
    kind[k] = list[at] == GAMECUBE && !wii ? NUNCHUK : list[at];  // (what it is for a Wii's program, too: the settings of every game are one)
}
Kind Settings::of_cafe(u32 k) const {
    if (cafe[k] == GAMEPAD) for (u32 j = 0; j < k; j++) if (cafe[j] == GAMEPAD) return PRO;
    return cafe[k] == ADVANCE || cafe[k] == AWAY || cafe[k] == GAMECUBE ? PRO : (Kind)cafe[k];
}
void Settings::step_cafe(u32 k, int by) {
    static const Kind list[] = {GAMEPAD, PRO, NUNCHUK, REMOTE, SIDEWAYS, CLASSIC, NOTHING};
    constexpr int n = std::size(list);
    const Kind now = of_cafe(k);
    int at = 0;
    while (at < n - 1 && list[at] != now) at++;
    for (u32 j = 0; j < 4; j++) cafe[j] = of_cafe(j);
    if ((cafe[k] = list[(at + by + n) % n]) == GAMEPAD) for (u32 j = 0; j < 4; j++) if (j != k && cafe[j] == GAMEPAD) cafe[j] = PRO;
}
Settings::Settings() { for (u32 k = 0; k < KINDS; k++) usual((Kind)k); }

std::string names(u32 b) {
    std::string s;
    for (u32 k = 0; k < BUTTONS; k++) if (b >> k & 1) s += (s.empty() ? "" : " or ") + std::string(k_names[k]);
    return s;
}
std::string together(u32 b) {
    std::string s;
    for (u32 k = 0; k < BUTTONS; k++) if (b >> k & 1) s += (s.empty() ? "" : " + ") + std::string(k_names[k]);
    return s;
}
// (either of the two is pressed a moment before the other)
bool can_be_held(u32 b) { return b & 0xFFFF & ~(PLUS | MINUS) && !(b >> 16) && (b & (PLUS | MINUS)) != (PLUS | MINUS); }
// ---- in a file: "nunchuk.shake = R", "nunchuk.single.a = A B", "player2 = classic"
static std::string packed(u32 b) {
    std::string s;
    for (u32 k = 0; k < BUTTONS; k++) if (b >> k & 1) s += (s.empty() ? "" : " ") + std::string(k_names[k]);
    return s.empty() ? "none" : s;
}
static bool unpacked(const std::string &s, u32 &b) {
    b = 0;
    if (s == "none") return true;
    for (size_t at = 0; at < s.size();) {
        const size_t to = std::min(s.find(' ', at), s.size());
        const std::string n = s.substr(at, to - at);
        u32 k = 0;
        while (k < BUTTONS && n != k_names[k]) k++;
        if (k == BUTTONS) return false;
        b |= 1 << k, at = to + 1;
    }
    return b;
}
struct Whole { const char *key; u32 most; u32 (*get)(const Settings &); void (*set)(Settings &, u32); };
#define WHOLE(key, most, field) {key, most, [](const Settings &s) -> u32 { return s.field; }, [](Settings &s, u32 v) { s.field = v; }}
static const Whole k_whole[] = {WHOLE("pointer.touch", 1, touch_points), WHOLE("pointer.motion", 1, motion_points), WHOLE("link.touch", 1, link_touch), WHOLE("link.motion", 1, link_motion), WHOLE("pointer.speed", 400, speed), WHOLE("motion", 2, motion),
    WHOLE("console.player", 3, own), WHOLE("link.player", 3, linked), WHOLE("joycon.upright", 2, upright), WHOLE("pointer.mouse", 1, mouse_points), WHOLE("remote.left", 1, left_remote), WHOLE("trigger.half", 100, half)};
std::vector<std::pair<std::string, std::string>> write(const Settings &s) {
    static const Settings usual;
    std::vector<std::pair<std::string, std::string>> v;
    for (u32 k = 0; k < 4; k++) if (s.kind[k] != usual.kind[k]) v.push_back({"player" + std::to_string(k + 1), k_kind_keys[s.kind[k]]});
    for (u32 k = 0; k < 4; k++) if (s.cafe[k] != usual.cafe[k]) v.push_back({"wiiu.player" + std::to_string(k + 1), k_kind_keys[s.cafe[k]]});
    if (s.next_layout != usual.next_layout) v.push_back({"screens.next", packed(s.next_layout)});
    if (s.next_screens != usual.next_screens) v.push_back({"wiiu.screens.next", packed(s.next_screens)});
    for (const Whole &w : k_whole) if (w.get(s) != w.get(usual)) v.push_back({w.key, std::to_string(w.get(s))});
    for (u32 k = 0; k < KINDS; k++) {
        const Actions a = actions((Kind)k);
        const std::string kind = k_kind_keys[k];
        for (u32 one = 0; one < 2; one++) for (u32 j = 0; j < a.count; j++) if (s.map[k][one][j] != usual.map[k][one][j]) v.push_back({kind + (one ? ".single." : ".") + a.list[j].key, packed(s.map[k][one][j])});
        const Sticks w = sticks((Kind)k);
        for (u32 j = 0; j < w.count; j++) if (s.stick[k][j] != usual.stick[k][j]) v.push_back({kind + "." + w.list[j].key, k_sticks[s.stick[k][j]]});
    }
    return v;
}
bool read(Settings &s, const std::string &key, const std::string &value) {
    if (key.size() == 7 && !key.compare(0, 6, "player") && key[6] >= '1' && key[6] <= '4') {
        for (u32 k = 0; k < GAMEPAD; k++) if (value == k_kind_keys[k]) return s.kind[key[6] - '1'] = k, true;
        return false;
    }
    if (key.size() == 12 && !key.compare(0, 11, "wiiu.player") && key[11] >= '1' && key[11] <= '4') {
        for (u32 k = 0; k < KINDS; k++) if (value == k_kind_keys[k]) return s.cafe[key[11] - '1'] = k, true;
        return false;
    }
    if (u32 b; key == "screens.next") return unpacked(value, b) && (!b || can_be_held(b)) && (s.next_layout = b, true);
    if (u32 b; key == "wiiu.screens.next") return unpacked(value, b) && (!b || can_be_held(b)) && (s.next_screens = b, true);
    for (const Whole &w : k_whole) if (key == w.key) return w.set(s, std::min<u32>(strtoul(value.c_str(), nullptr, 10), w.most)), true;
    const size_t dot = key.find('.');
    if (dot == key.npos) return false;
    for (u32 k = 0; k < KINDS; k++) if (key.substr(0, dot) == k_kind_keys[k]) {
        std::string what = key.substr(dot + 1);
        const Sticks w = sticks((Kind)k);
        for (u32 j = 0; j < w.count; j++) if (what == w.list[j].key) for (u32 v = 0; v < 3; v++) if (value == k_sticks[v]) return s.stick[k][j] = v, true;
        const bool one = !what.compare(0, 7, "single.");
        if (one) what = what.substr(7);
        const Actions a = actions((Kind)k);
        u32 b;
        for (u32 j = 0; j < a.count; j++) if (what == a.list[j].key && unpacked(value, b)) return s.set((Kind)k, one, j, b), true;
    }
    return false;
}

// ---- a player
void Hand::add(const Hand &o) {
    if (!o.here) return;
    if (!here) { *this = o; return; }
    single = single && o.single, buttons |= o.buttons;
    for (u32 k = 0; k < 2; k++) if (std::hypot(o.stick[k][0], o.stick[k][1]) > std::hypot(stick[k][0], stick[k][1])) stick[k][0] = o.stick[k][0], stick[k][1] = o.stick[k][1];
    if (o.motion.here && (o.turns || !motion.here)) motion = o.motion, points = o.points, turns = o.turns;
    if (o.left.here && !left.here) left = o.left;
    if (o.touching) touching = true, touch[0] = o.touch[0], touch[1] = o.touch[1];
    mouse |= o.mouse;
    for (u32 k = 0; k < 2; k++) slid[k] += o.slid[k], trigger[k] = std::max(trigger[k], o.trigger[k]);
}
void Hand::mirror() {
    static constexpr std::pair<u32, u32> is[] = {{A, RIGHT}, {B, DOWN}, {X, UP}, {Y, LEFT}, {L, R}, {ZL, ZR}, {PLUS, MINUS}, {L3, R3}};
    u32 to = 0;
    for (auto [a, b] : is) to |= (buttons & a ? b : 0) | (buttons & b ? a : 0);
    buttons = to, std::swap(stick[0], stick[1]), std::swap(motion, left);
}
// What it feels is the table's: for the game it's a remote that rests, pointing at the screen
void Hand::lay() {
    buttons = (buttons & ~(R | ZR)) | (buttons & R ? CLICK : 0) | (buttons & ZR ? CLICK_2 : 0);
    mouse = true, motion.here = false;
}
bool Laid::step(bool here, const Motion &m, float moved, bool pressed) {
    if (!here) return *this = {}, false;
    // (the way its eye looks is its own right or left; with nothing that says how it lies, what it sees has to do)
    const float side = m.here ? std::fabs(m.down[0]) : 1;
    aside = side > 0.7f ? aside + 1 : 0, up = side < 0.5f ? up + 1 : 0;
    gone = gone * 0.98f + moved, still = moved > 0 || pressed ? 0 : still + 1;
    if (!on) on = aside >= 20 && gone >= 6;
    else if (up >= 20 || (!m.here && still > 1600)) *this = {};
    return on;
}
static float size(const float *v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
u32 Player::held(Hand &h, float dt) {
    for (u32 k = 0; k < 2; k++) {
        const float x = h.stick[k][0], y = h.stick[k][1];
        h.buttons |= ((y > 0.5f ? LS_UP : 0) | (y < -0.5f ? LS_DOWN : 0) | (x < -0.5f ? LS_LEFT : 0) | (x > 0.5f ? LS_RIGHT : 0)) << 4 * k;
    }
    if (h.touching) h.buttons |= TOUCH;
    if (h.motion.here) {
        float quick[3];
        if (!felt) felt = true, std::copy_n(h.motion.down, 3, low), std::copy_n(h.left.down, 3, low_left);
        // Where down is stays where it is while it's turned; what it feels says so too, but not while it's thrown about
        const float *const d = h.motion.down, *const w = h.motion.turn;
        const bool turns = w[0] || w[1] || w[2];
        if (turns) {
            const float by = 6.2832f * dt, l[3] = {low[0], low[1], low[2]};
            for (u32 k = 0; k < 3; k++) low[k] += (l[(k + 1) % 3] * w[(k + 2) % 3] - l[(k + 2) % 3] * w[(k + 1) % 3]) * by;
        }
        const float take = std::min(1.0f, dt * (turns ? 3 / (1 + 20 * std::fabs(size(d) - 1)) : 12));
        for (u32 k = 0; k < 3; k++) low[k] += (d[k] - low[k]) * take, quick[k] = d[k] - low[k];
        if (size(quick) > 1.2f) shaken = 12;
    }
    if (h.left.here) for (u32 k = 0; k < 3; k++) low_left[k] += (h.left.down[k] - low_left[k]) * std::min(1.0f, dt * 12);
    if (shaken) shaken--, h.buttons |= SHAKE;
    return h.buttons;
}
// Where it points, by moving it: turning it to the right, whichever way it's held, is turning it around what's up; raising its front, around
// the line that goes to the right and is level
void Player::motion(const Settings &s, const Hand &h, bool points, float dt) {
    const float n = size(low);
    if (n < 0.3f) return;
    const float up[3] = {-low[0] / n, -low[1] / n, -low[2] / n}, *w = h.motion.turn;
    float right[3] = {1 - up[0] * up[0], -up[0] * up[1], -up[0] * up[2]};
    const float m = size(right);
    if (m < 0.2f) return;  // (on its side)
    constexpr float FULL = 24;  // a turn of 15 degrees goes from the middle to the edge
    const float by[2] = {-(w[0] * up[0] + w[1] * up[1] + w[2] * up[2]) * FULL * dt, (w[0] * right[0] + w[1] * right[1] + w[2] * right[2]) / m * FULL * dt};
    // (what's known by turning goes astray little by little: in ten seconds, whoever hasn't moved is pointing to the screen)
    for (u32 k = 0; k < 2; k++) {
        away[k] += by[k] - away[k] * dt / 10;
        if (points) point[k] = std::clamp(point[k] + by[k] * s.speed / 100, -1.0f, 1.0f);
    }
}
void Arm::move(const float *to, float slow, float dt, Motion &m) {
    for (u32 k = 0; k < 3; k++) speed[k] += ((to[k] - at[k]) / slow - 2 * speed[k]) / slow * dt, at[k] += speed[k] * dt;
    const float c = std::cos(at[2]), z = std::sin(at[2]), up = std::sin(at[1]), level = std::cos(at[1]);
    const auto seen = [&](float x, float y, float v, float *to) { to[0] = x * c - v * z, to[1] = y, to[2] = x * z + v * c; };  // (with its top turned)
    float w[3], u[3];
    seen(speed[1], speed[0] * up + speed[2], speed[0] * level, w), seen(0, up, level, u);
    // it's at the end of a forearm: turning it takes it from one place to another
    constexpr float ARM = 0.35f / 9.81f;
    const float a[3] = {(w[0] - was[0]) / dt, (w[1] - was[1]) / dt, (w[2] - was[2]) / dt};
    const float f[3] = {-a[2] + w[0] * w[1], -(w[0] * w[0] + w[2] * w[2]), a[0] + w[2] * w[1]};
    m.here = true;
    for (u32 k = 0; k < 3; k++) m.down[k] = -(u[k] + std::clamp(f[k] * ARM, -4.0f, 4.0f)), m.turn[k] = w[k] / 6.2832f, was[k] = w[k], down[k] = -u[k];
}
// (it comes back slowly, for that isn't a swing the other way)
void Arm::follow(float x, float y, bool wheel, float dt, Motion &m) {
    const float far = std::hypot(x, y), angle = std::min(1.0f, far) * 1.45f, side = far > 0.1f ? std::sin(angle) * x / far : 0, up = far > 0.1f ? std::sin(angle) * y / far : 0;
    const float to[3] = {wheel ? 0 : -std::atan2(side, std::cos(angle)), wheel ? 0 : std::asin(std::clamp(up, -1.0f, 1.0f)), wheel ? side : 0};
    move(to, far > 0.5f ? 0.045f : 0.2f, dt, m);
}
bool Arm::still() const {
    for (u32 k = 0; k < 3; k++) if (std::fabs(at[k]) > 0.01f || std::fabs(speed[k]) > 0.05f) return false;
    return true;
}
static void stick_of(const Settings &s, Kind k, u32 which, const Hand &h, float *to) {
    const u8 use = s.stick[k][which];
    to[0] = use < 2 ? h.stick[use][0] : 0, to[1] = use < 2 ? h.stick[use][1] : 0;
}
void Player::gamecube(const Settings &s, Hand h, Pad &to) {
    to = {}, to.connected = h.here;
    if (!h.here) return;
    const u32 b = held(h, 1 / 60.0f), *m = s.map[GAMECUBE][h.single];
    static const u16 k_to[] = {Pad::A, Pad::B, Pad::X, Pad::Y, Pad::START, Pad::Z, Pad::L, Pad::R, Pad::UP, Pad::DOWN, Pad::LEFT, Pad::RIGHT};
    for (u32 j = 0; j < std::size(k_to); j++) if (b & m[j]) to.buttons |= k_to[j];
    if (b & m[G_MIC]) mic::press();
    float l[2], r[2];
    stick_of(s, GAMECUBE, 0, h, l), stick_of(s, GAMECUBE, 1, h, r);
    const auto axis = [](float v) { return (u8)std::clamp(128 + (int)(v * 100), 0, 255); };  // (a real one's stick doesn't reach the ends)
    to.x = axis(l[0]), to.y = axis(l[1]), to.cx = axis(r[0]), to.cy = axis(r[1]);
    // (how far down each is: as a GameCube controller's own, or by a button for that. Programs take from 30 on, and a real one's click is at 180 or so)
    const auto down = [&](u32 j, u32 half, u32 own, float far) {
        const u8 part = b & m[half] ? 30 + 150 * std::min(s.half, 100u) / 100 : 0;
        return b & m[j] ? (u8)255 : std::max(part, m[j] & own ? (u8)(std::clamp(far, 0.0f, 1.0f) * 255) : (u8)0);
    };
    to.l = down(G_L, G_L_HALF, ZL, h.trigger[0]), to.r = down(G_R, G_R_HALF, ZR, h.trigger[1]);
}
void Player::n64(const Settings &s, Hand h, Pad &to) {
    to = {}, to.connected = h.here;
    if (!h.here) return;
    const u32 b = held(h, 1 / 60.0f), *m = s.map[N64][h.single];
    static const u16 k_to[] = {Pad::A, Pad::B, Pad::START, Pad::L, Pad::Z, Pad::R}, k_pad[] = {Pad::UP, Pad::DOWN, Pad::LEFT, Pad::RIGHT};
    for (u32 j = 0; j < 6; j++) if (b & m[j]) to.buttons |= k_to[j];
    float l[2], r[2];
    stick_of(s, N64, 0, h, l), stick_of(s, N64, 1, h, r);
    const bool way[4] = {r[1] > 0.5f, r[1] < -0.5f, r[0] < -0.5f, r[0] > 0.5f};
    for (u32 j = 0; j < 4; j++) {
        if (way[j] || b & m[N_C_UP + j]) to.c |= 1 << j;
        if (b & m[N_PAD + j]) to.buttons |= k_pad[j];
    }
    const auto axis = [](float v) { return (u8)std::clamp(128 + (int)(v * 100), 0, 255); };
    to.x = axis(l[0]), to.y = axis(l[1]);
}
u32 Player::advance(const Settings &s, Hand h) {
    if (!h.here) return 0;
    const u32 b = held(h, 1 / 60.0f), *m = s.map[ADVANCE][h.single];
    u32 keys = 0;
    for (u32 j = 0; j < A_NEXT; j++) if (b & m[j]) keys |= 1 << j;
    // (a thumb on a stick can be on both sides of a corner: its pad can't be pressed at both ends)
    if ((keys & 0x30) == 0x30) keys &= ~0x30;
    if ((keys & 0xC0) == 0xC0) keys &= ~0xC0;
    return keys;
}
bool Player::wants_next(const Settings &s, Kind k, Hand h) { return h.here && held(h, 0) & s.map[k][h.single][k == ADVANCE ? (u32)A_NEXT : (u32)G_NEXT]; }
// What a remote's three meters say (to its left, its back and up, against the weight) when what's held is pulled down as `h` says
static void lowered(float *v, float level) {  // as it is for who holds it with its front that much up, and takes it for level
    const float c = std::cos(level), z = std::sin(level), y = v[1] * c - v[2] * z;
    v[2] = v[1] * z + v[2] * c, v[1] = y;
}
// Shaken by a button: seven times a second there and back, as a hand would. Quicker than that, programs that look at it once or twice a field see now something
// and now nothing; and it's there and back once at least, or a short press wasn't seen at all
constexpr u32 THERE_AND_BACK = 30;
static float shaking(u32 k) { return -std::cos(6.2832f * (float)k / THERE_AND_BACK); }
static void force(u8 motion, const float *down, const float *low, float level, bool sideways, bool push, u32 pushes, float *to) {
    float f[3] = {0, 0, 1};  // right, forward, up
    if (motion) {
        for (u32 k = 0; k < 3; k++) f[k] = motion == 2 ? -down[k] : low[k] - down[k];
        lowered(f, level);
        if (motion == 1) f[2] += 1;
    }
    if (push) f[0] += 2.5f * shaking(pushes), f[2] += 2.5f * shaking(pushes);
    if (sideways) to[0] = -f[1], to[1] = f[0], to[2] = f[2];  // (its front is to the left, and its left towards who holds it)
    else to[0] = -f[0], to[1] = -f[1], to[2] = f[2];
}
void Player::wii(const Settings &s, Kind k, Hand h, WiiPad &to) {
    const bool sensing = to.sensing, blind = to.blind;
    to = {}, to.connected = h.here && k != GAMECUBE && k < ADVANCE;
    if (!to.connected) return;
    constexpr float dt = 0.005f;
    // Held sideways it sees no screen, and some programs ask for it now and then, if they ask what it sees at all: a stick or a finger that points lifts
    // it, or its button held, and it's one that points, its buttons too. It goes back as soon as its player walks, or three seconds after, or as its button is let go
    // if it was held; not with B held, which is how some of them turn what's looked at. Another button stands it up
    const Kind as = k;
    u32 b = held(h, dt), more = 0;
    bool stands = false, asked = false;
    if (k == SIDEWAYS) {
        const u32 *const own = s.map[k][h.single], up = lifted;
        float p[2];
        stick_of(s, k, 1, h, p);
        stands = b & own[W_STAND], asked = b & own[W_CENTRE];
        if ((h.touching || h.slid[0] || h.slid[1] || std::hypot(p[0], p[1]) > 0.3f || asked) && !blind) lifted = 600;
        else if (blind || b & (own[W_UP] | own[W_DOWN] | own[W_LEFT] | own[W_RIGHT])) lifted = 0;
        else if (lifted && !asked && asking > 60) lifted = 0;  // (its button is let go, and it wasn't only pressed)
        else if (lifted && !(b & own[W_B])) lifted--;
        asking = asked ? asking + 1 : 0;
        if (lifted && !up) point[0] = point[1] = away[0] = away[1] = 0;
        if (lifted || stands) {  // (its own A and B are still those)
            k = REMOTE, more = (b & own[W_A] ? WiiPad::A : 0) | (b & own[W_B] ? WiiPad::B : 0);
            b &= ~(own[W_A] | own[W_B] | own[W_CENTRE] | own[W_STAND]);
        } else asked = false;
    } else if (k == REMOTE) stands = b & s.map[k][h.single][W_STAND];
    const u32 *const m = s.map[k][h.single];
    const auto on = [&](u32 j) { return (b & m[j]) != 0; };
    if (k == CLASSIC) {
        to.plugged = WiiPad::CLASSIC;
        static const u16 k_to[] = {WiiPad::C_A, WiiPad::C_B, WiiPad::C_X, WiiPad::C_Y, WiiPad::C_L, WiiPad::C_R, WiiPad::C_ZL, WiiPad::C_ZR, WiiPad::C_PLUS, WiiPad::C_MINUS, WiiPad::C_HOME, WiiPad::C_UP, WiiPad::C_DOWN, WiiPad::C_LEFT, WiiPad::C_RIGHT};
        for (u32 j = 0; j < std::size(k_to); j++) if (on(j)) to.classic |= k_to[j];
        float l[2], r[2];
        stick_of(s, k, 0, h, l), stick_of(s, k, 1, h, r);
        to.stick_x = l[0], to.stick_y = l[1], to.right_x = r[0], to.right_y = r[1];
        return;
    }
    static const u16 k_to[] = {WiiPad::A, WiiPad::B, WiiPad::ONE, WiiPad::TWO, WiiPad::PLUS, WiiPad::MINUS, WiiPad::HOME, WiiPad::UP, WiiPad::DOWN, WiiPad::LEFT, WiiPad::RIGHT},
                     k_turned[] = {WiiPad::A, WiiPad::B, WiiPad::ONE, WiiPad::TWO, WiiPad::PLUS, WiiPad::MINUS, WiiPad::HOME, WiiPad::RIGHT, WiiPad::LEFT, WiiPad::UP, WiiPad::DOWN};
    for (u32 j = 0; j < std::size(k_to); j++) if (on(j)) to.buttons |= (k == SIDEWAYS ? k_turned : k_to)[j];
    to.buttons |= more;
    // a stick that swings it
    const u8 by = s.stick[k][k == NUNCHUK ? 2 : k == REMOTE], motion_is = s.motion;
    const bool swings = as == k && by < 2 && (!m[W_SWING] || on(W_SWING));
    u8 felt_is = motion_is;
    if (std::exchange(stood, stands) != stands && as == SIDEWAYS) arm = {};
    if (swings || stands || !arm.still()) {
        static constexpr float k_up[3] = {0, 1.5f, 0};
        if (stands) arm.move(k_up, 0.06f, dt, h.motion);
        else arm.follow(swings ? h.stick[by][0] : 0, swings ? h.stick[by][1] : 0, k == SIDEWAYS, dt, h.motion);
        h.points = true, felt_is = 2;
        std::copy_n(arm.down, 3, low), away[0] = -arm.at[0] / 0.2618f, away[1] = arm.at[1] / 0.2618f;
        if (arm.still()) arm = {}, away[0] = away[1] = 0;
    }
    // how it's held when nothing is meant by it: a console or a controller in front of the eyes has its front up; that's level from then on
    const bool centre = on(W_CENTRE) || asked, now = centre && !recentred;
    if (h.motion.here && !h.points && (settling || now)) level = std::clamp(std::atan2(-low[1], -low[2]), 0.0f, 1.75f);
    if (settling && h.motion.here) settling--;
    recentred = centre;
    const float at_rest[3] = {0, 0, -1};
    const bool shakes[2] = {on(W_SHAKE), k == NUNCHUK && on(W_SHAKE_NUNCHUK)};
    for (u32 j = 0; j < 2; j++) if (shakes[j]) shake_ends[j] = std::max(shake_ends[j], pushes ? 1u : THERE_AND_BACK);
    const bool push = shake_ends[0], push_left = shake_ends[1];
    for (u32 &e : shake_ends) if (e) e--;
    pushes = push || push_left ? pushes + 1 : 0;
    const float *down = h.motion.here ? h.motion.down : at_rest, *slow = h.motion.here ? low : at_rest;
    const float lean = h.motion.here && !h.points ? level : 0;
    force(felt_is, down, slow, lean, k == SIDEWAYS, push, pushes, to.force);
    if (h.motion.here && felt_is == 2) {
        float w[3] = {h.motion.turn[0], h.motion.turn[1], h.motion.turn[2]};
        lowered(w, lean);
        to.turn[0] = k == SIDEWAYS ? w[1] : w[0], to.turn[1] = k == SIDEWAYS ? -w[0] : w[1], to.turn[2] = w[2];
    }
    if (push) to.turn[0] += shaking(pushes);
    if (k == NUNCHUK) {
        to.plugged = WiiPad::NUNCHUK, to.c = on(W_C), to.z = on(W_Z);
        float l[2];
        stick_of(s, k, 0, h, l), to.stick_x = l[0], to.stick_y = l[1];
        // (one controller for both hands: what shakes it shakes both, but it's the remote that turns)
        const bool own = h.left.here;
        force(motion_is, own ? h.left.down : at_rest, own ? low_left : at_rest, 0, false, push_left, pushes, to.nunchuk_force);
        if (!own && h.motion.here && motion_is && arm.still()) for (u32 j = 0; j < 3; j++) to.nunchuk_force[j] += (j < 2 ? 1 : -1) * (down[j] - slow[j]);
    }
    if (k == SIDEWAYS) return;
    // Closer to the screen and further from it: with a stick, or as it's felt to go forwards or back. (What is felt is added up,
    // and that again; little by little it's forgotten, or it would go away)
    const u8 pushes_it = as == REMOTE ? s.stick[REMOTE][2] : 2;
    // (whoever pushes a cue lets its button go on the way: what began with it goes on)
    const bool pushed = pushing = pushes_it < 2 && (!m[W_PUSH] || on(W_PUSH) || pushing) && std::fabs(h.stick[pushes_it][1]) > 0.2f;
    if (pushed || driven) {
        constexpr float FAR = 0.3f;
        const float to_be = pushed ? h.stick[pushes_it][1] * FAR : 0, slow = pushed ? 0.07f : 0.25f, was = going;
        going += ((to_be - reach) / slow - 2 * going) / slow * dt, reach += going * dt;
        // (hardly felt: for others of its programs the same buttons are only that, and it'd be shaking it)
        to.force[1] -= std::clamp((going - was) / dt / 9.81f, -0.4f, 0.4f);
        driven = pushed || std::fabs(reach) > 0.005f || std::fabs(going) > 0.05f;
        if (!driven) reach = going = 0;
    } else if (h.motion.here && motion_is == 2 && arm.still()) {
        const float felt_ahead = low[1] - down[1];
        going += (std::fabs(felt_ahead) > 0.03f ? felt_ahead * 9.81f * 1.5f * dt : 0) - going * dt / 0.8f, reach = std::clamp(reach + going * dt - reach * dt / 1.5f, -0.5f, 0.5f);
    }
    to.near = reach;
    // where it points
    to.pointing = true;
    const bool own_turning = h.motion.here && arm.still();
    if (own_turning) motion(s, h, h.turns, dt);
    float p[2];
    stick_of(s, as, as != REMOTE, h, p);
    if (!swings || by != s.stick[as][as != REMOTE]) for (u32 j = 0; j < 2; j++) if (std::fabs(p[j]) > 0.12f) point[j] = std::clamp(point[j] + p[j] * (0.4f + 0.6f * std::fabs(p[j])) * 2.2f * dt * s.speed / 100, -1.0f, 1.0f);
    for (u32 j = 0; j < 2; j++) if (h.slid[j]) point[j] = std::clamp(point[j] + h.slid[j] * s.speed / 100, -1.0f, 1.0f);
    if (now) point[0] = point[1] = away[0] = away[1] = 0;
    if (h.touching) away[0] = away[1] = 0, point[0] = std::clamp(h.touch[0], -1.0f, 1.0f), point[1] = std::clamp(h.touch[1], -1.0f, 1.0f);
    to.point_x = point[0], to.point_y = point[1];
    // Programs that feel it turn set that right by what it sees: then it can't be seeing the screen with its front to a wall
    if (!arm.still() || (own_turning && sensing && motion_is == 2)) {
        if (!own_turning || !h.turns) to.point_x += away[0], to.point_y += away[1];
        if (std::fabs(away[0]) > 1.7f || std::fabs(away[1]) > 1.7f) to.pointing = false;
    }
    // the lights it sees are turned as its meters say it is
    if (felt_is == 2 && h.motion.here) {
        float f[3];
        force(2, slow, slow, lean, false, false, 0, f);
        if (const float n = std::hypot(f[0], f[2]); n > 0.3f) to.lean_x = f[0] / n, to.lean_z = f[2] / n;
    }
}
}  // namespace controls
