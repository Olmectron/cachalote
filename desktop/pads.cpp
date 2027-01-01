// What each player holds, on a PC (switch/pads.h): the first controller, the keyboard and the mouse are the first player's (Settings::own), the others' the
// controllers that come after it. The mouse points where a Wii Remote would, and its buttons are its A and its B.
#include "../switch/pads.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

#include "desktop.h"

using namespace controls;
namespace pads {
bool (*linked)(Hand &h);
int place[4] = {160, 0, 960, 720};
namespace {
// Windows' numbers of the keys that have names here; a letter's and a digit's are themselves
const std::map<std::string, int> k_keys = {{"enter", 13}, {"space", 32}, {"tab", 9}, {"shift", 16}, {"ctrl", 17}, {"backspace", 8}, {"up", 38}, {"down", 40}, {"left", 37}, {"right", 39}, {"insert", 45}, {"delete", 46},
    {"home", 36}, {"end", 35}, {"pageup", 33}, {"pagedown", 34}, {"comma", 188}, {"period", 190}, {"minus", 189}, {"plus", 187}};
constexpr const char *k_text =
    "# The keyboard as a controller: BUTTON = KEY. A key is a letter, a digit, or one of: enter space tab shift ctrl backspace up down left right insert delete home end\n"
    "# pageup pagedown comma period minus plus, f1 to f10, num0 to num9. The buttons are a full controller's: what each is for a game, its settings say.\n"
    "# (At first a GameCube's L and R are zl and zr, and its Z is r.) Escape opens the game's settings, and F11 is the whole screen.\n"
    "a = x\nb = z\nx = c\ny = s\nzl = q\nzr = w\nr = d\nl = e\nplus = enter\nminus = backspace\nup = t\ndown = g\nleft = f\nright = h\nl3 = v\nr3 = b\n"
    "stick_up = up\nstick_down = down\nstick_left = left\nstick_right = right\nright_up = i\nright_down = k\nright_left = j\nright_right = l\nshake = space\n";
struct Bound { int key; u32 button; };
constexpr std::pair<const char *, u32> k_names[] = {{"a", A}, {"b", B}, {"x", X}, {"y", Y}, {"up", UP}, {"down", DOWN}, {"left", LEFT}, {"right", RIGHT}, {"l", L}, {"r", R}, {"plus", PLUS}, {"minus", MINUS}, {"zl", ZL}, {"zr", ZR},
    {"l3", L3}, {"r3", R3}, {"stick_up", LS_UP}, {"stick_down", LS_DOWN}, {"stick_left", LS_LEFT}, {"stick_right", LS_RIGHT}, {"right_up", RS_UP}, {"right_down", RS_DOWN}, {"right_left", RS_LEFT}, {"right_right", RS_RIGHT}, {"shake", SHAKE}};
int key_of(const char *s) {
    if (const auto k = k_keys.find(s); k != k_keys.end()) return k->second;
    if (!s[1]) return *s >= 'a' && *s <= 'z' ? *s - 32 : *s;
    if (*s == 'f' && atoi(s + 1) >= 1 && atoi(s + 1) <= 10) return 111 + atoi(s + 1);
    return !strncmp(s, "num", 3) && s[3] ? 96 + s[3] - '0' : 0;
}
std::vector<Bound> g_bound;
void read_keys() {
    const std::string path = desktop::home() + "/keys.txt";
    std::string text = k_text;
    if (FILE *f = fopen(path.c_str(), "rb")) {
        char b[8192];
        text.assign(b, fread(b, 1, sizeof b, f)), fclose(f);
    } else if ((f = fopen(path.c_str(), "wb"))) fwrite(k_text, 1, strlen(k_text), f), fclose(f);
    for (size_t at = 0; at < text.size();) {
        const size_t e = std::min(text.find('\n', at), text.size());
        char name[16], key[16];
        if (sscanf(text.substr(at, e - at).c_str(), " %15[a-z0-9_] = %15[a-z0-9]", name, key) == 2) for (auto [n, b] : k_names) if (!strcmp(n, name) && key_of(key)) g_bound.push_back({key_of(key), b});
        at = e + 1;
    }
}
desktop::Gamepad g_pads[4];  // those there are, one after the other
int g_which[4];              // Windows' number of each
u32 g_there, g_leaves;
desktop::Mouse g_mouse;
float g_mouse_was[2];
u64 g_mouse_moved;           // when it did for the last time
bool g_play;                 // the keys are the game's controller; or in the menus, what they're called

Hand of_pad(u32 k) {
    Hand h;
    if (k >= g_there) return h;
    const desktop::Gamepad &p = g_pads[k];
    h.here = true, h.buttons = p.buttons;
    for (u32 j = 0; j < 2; j++) {
        const float far = std::hypot(p.stick[j][0], p.stick[j][1]), rest = 0.12f, by = far > rest ? (far - rest) / (1 - rest) / far : 0;  // (they never rest in the middle)
        for (u32 c = 0; c < 2; c++) h.stick[j][c] = std::clamp(p.stick[j][c] * by, -1.0f, 1.0f);
        h.trigger[j] = p.trigger[j];
    }
    return h;
}
Hand of_keys() {
    Hand h;
    u32 b = 0;
    if (g_play) {
        for (const Bound &k : g_bound) if (desktop::key(k.key)) b |= k.button;
        if (desktop::key(27)) b |= PLUS | MINUS;
    } else {
        static constexpr Bound k_menu[] = {{'A', A}, {13, A}, {'B', B}, {27, B}, {8, B}, {'X', X}, {'Y', Y}, {187, PLUS}, {107, PLUS}, {189, MINUS}, {109, MINUS}, {38, UP}, {40, DOWN}, {37, LEFT}, {39, RIGHT},
            {33, L}, {34, R}, {'S', L3}, {'V', R3}, {'1', ZL}, {'2', ZR}};
        for (const Bound &k : k_menu) if (desktop::key(k.key)) b |= k.button;
    }
    h.here = b;
    for (u32 j = 0; j < 2; j++) {
        const u32 v = b >> (16 + 4 * j);
        const float x = (float)!!(v & 8) - !!(v & 4), y = (float)(v & 1) - !!(v & 2), by = x && y ? 0.7072f : 1;  // (a corner is as far as a side)
        h.stick[j][0] = x * by, h.stick[j][1] = y * by;
    }
    return h.buttons = b & ~(0xFF << 16), h;
}
}  // namespace

void start() { read_keys(); }
void stop() {}
void sensors(bool on) { g_play = on, desktop::in_game(on); }  // (they're on while a game is)
void played(bool on) { g_play = on; }
void update() {
    g_there = 0;
    for (u32 k = 0; k < 4; k++) if (const desktop::Gamepad g = desktop::gamepad(k); g.here) g_pads[g_there] = g, g_which[g_there++] = k;
    g_mouse = desktop::mouse();
    const u64 now = ticks_now();
    if (g_mouse.here && (g_mouse.x != g_mouse_was[0] || g_mouse.y != g_mouse_was[1] || g_mouse.left || g_mouse.right)) g_mouse_moved = now;
    g_mouse_was[0] = g_mouse.x, g_mouse_was[1] = g_mouse.y;
}
Hand hand(u32 player, const Settings &s, Kind is) {
    Hand h = of_pad(player);
    if (player == s.own) {
        h.add(of_keys());
        const bool points = is == NUNCHUK || is == REMOTE || is == SIDEWAYS;
        if (points && s.mouse_points && g_mouse.here && g_mouse_moved && ticks_now() - g_mouse_moved < 3 * ticks_second()) {  // (still, it leaves where it points to a stick)
            const float x = ((g_mouse.px - place[0]) * 2.0f) / place[2] - 1, y = 1 - ((g_mouse.py - place[1]) * 2.0f) / place[3];
            if (x >= -1.05f && x <= 1.05f && y >= -1.05f && y <= 1.05f) h.here = h.touching = true, h.touch[0] = x, h.touch[1] = y;
            h.buttons |= (g_mouse.left ? CLICK : 0) | (g_mouse.right ? CLICK_2 : 0);
        }
    }
    if (Hand o; linked && player == s.linked && linked(o)) {
        if (place[2] * 9 == place[3] * 16) o.touch[1] *= 4 / 3.0f;  // (a wide picture is sent with bars above and below)
        if (!s.link_touch || std::abs(o.touch[1]) > 1.05f) o.touching = false;
        o.turns = s.link_motion, h.add(o);
    }
    if (!player) h.here = true;  // (a program with no controller at all would only ask for one)
    return h;
}
bool here(u32 k) { return !k || k < g_there; }
u32 sides(u32, const Settings &, Kind) { return 3; }
u32 anybody() {
    u32 b = 0;
    const auto add = [&](Hand h) { Player p; if (h.here) b |= p.held(h, 0) & ~TOUCH; };
    for (u32 k = 0; k < g_there; k++) add(of_pad(k));
    add(of_keys());
    if (Hand o; linked && linked(o)) add(o);
    return b;
}
bool touched(int &x, int &y) { return x = g_mouse.px, y = g_mouse.py, g_mouse.here && g_mouse.left && !g_play; }
bool leaving() {
    constexpr u32 both = PLUS | MINUS;
    for (u32 k = 0; k < g_there; k++) if ((g_pads[k].buttons & both) == both) return g_leaves = k, true;
    return g_play && desktop::key(27) && (g_leaves = ~0u, true);
}
// What's pressed for a button; for the four ways of a stick or of the cross, "arrows" or four letters: up, left, down and right
static std::string key_name(u32 buttons) {
    static const auto one = [](u32 b) {
        for (const Bound &k : g_bound) if (k.button == b) {
            for (const auto &[n, v] : k_keys) if (v == k.key) return n;
            return k.key > 111 ? "f" + std::to_string(k.key - 111) : k.key >= 96 && k.key < 106 ? std::string("num") + (char)(k.key - 48) : std::string(1, (char)k.key);
        }
        return std::string(b == CLICK ? "L click" : b == CLICK_2 ? "R click" : "none");
    };
    std::string all;
    bool arrows = true, letters = true;
    u32 n = 0;
    for (const u32 b : {UP, LEFT, DOWN, RIGHT, LS_UP, LS_LEFT, LS_DOWN, LS_RIGHT, RS_UP, RS_LEFT, RS_DOWN, RS_RIGHT}) if (buttons & b) {
        const std::string t = one(b);
        arrows &= t == (n == 0 ? "up" : n == 1 ? "left" : n == 2 ? "down" : "right"), letters &= t.size() == 1, all += (all.empty() ? "" : " ") + t, n++;
    }
    if (!n) return one(buttons & -buttons);
    if (letters) std::erase(all, ' ');
    return n == 4 && arrows ? "arrows" : all;
}
Holder who(const Settings &s, bool, bool, int nobody) {
    Holder h;
    h.player = leaving() ? (int)(g_leaves == ~0u ? s.own : g_leaves) : nobody;
    if (g_leaves == ~0u && h.player >= 0) h.has = Holder::KEYS, h.key = key_name, h.points = s.mouse_points;
    return h;
}
u32 holding(const Holder &h, const Settings &s, Kind is) {
    Hand o = hand(h.player, s, is);
    Player p;
    return o.here ? p.held(o, 0) : 0;
}
void arrange() {}
}  // namespace pads
int desktop_pad_of(u32 player) { return player < pads::g_there ? pads::g_which[player] : -1; }
