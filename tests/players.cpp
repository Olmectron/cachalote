// What a Wii U's players become: the GamePad with its finger and its motion, and the others on their channels.
// g++ -std=c++20 -O1 tests/players.cpp wiiu/players.cpp src/input/{controls,options,mic}.cpp src/net/shelf.cpp && ./a.out
#include <cmath>
#include <cstdarg>
#include <cstdio>

#include "../src/input/options.h"
#include "../wiiu/players.h"

using namespace controls;
void log_line(const char *f, ...) { va_list a; va_start(a, f), vfprintf(stderr, f, a), va_end(a); }
Held g_held;
Other g_others[4];
Facing g_facing[5];
static u32 shaking;
bool rumbling(u32 which) { return shaking >> which & 1; }
void padscore_field() {}
static int bad, all;
static void is(bool ok, const char *what) { all++, bad += !ok; if (!ok) printf("BAD: %s\n", what); }
static bool at(const float *v, float x, float y, float z) { const auto near = [](float a, float b) { return std::fabs(a - b) < 0.05f; }; return near(v[0], x) && near(v[1], y) && near(v[2], z); }

int main() {
    Settings s;
    {
        Players p;
        Hand &h = p.hand[0];
        h.here = true, h.buttons = A | ZR | PLUS, h.stick[0][0] = 1, h.stick[1][1] = -1;
        is(!p.next(s) && g_held.buttons == (PAD_A | PAD_ZR | PAD_PLUS) && g_held.left[0] == 1 && g_held.right[1] == -1, "the GamePad's buttons and sticks");
        h.stick[0][0] = h.stick[1][1] = 0, h.buttons = L3, p.next(s);
        is(!g_held.buttons && !p.pointing, "the finger's button, alone");
        h.buttons = 0, p.next(s), is(g_held.buttons == PAD_STICK_L, "let go: it was the stick, pressed");
        for (u32 k = 0; k < 6; k++) p.next(s);
        is(!g_held.buttons, "and no more");
        h.buttons = L3, h.stick[1][0] = 1;
        for (u32 k = 0; k < 10; k++) p.next(s);
        is(p.pointing && p.finger[0] > .6f && !g_held.right[0] && !g_held.touched, "the right stick moves the finger");
        h.buttons = L3 | ZR, h.stick[1][0] = 0, p.next(s), is(g_held.touched && g_held.touch[0] == p.finger[0] && !g_held.buttons, "and ZR touches");
        h.buttons = 0, p.next(s), is(!g_held.buttons && !g_held.touched && !p.pointing, "nothing's left of it");
        h.buttons = L3, p.next(s), h.buttons = L3 | R3, is(!p.next(s) && !g_held.buttons, "both sticks");
        h.buttons = R3, is(p.next(s) == Combo::PRESSED && !g_held.buttons, "one let go: the next layout");
        h.buttons = 0, p.next(s), is(!g_held.buttons, "the game has seen none of it");
        h.buttons = L3 | R3;
        u32 held = 0, pressed = 0;
        for (u32 k = 0; k < 60; k++) { const auto a = p.next(s); held += a == Combo::HELD, pressed += a == Combo::PRESSED; }
        h.buttons = 0, pressed += p.next(s) == Combo::PRESSED;
        is(held == 1 && !pressed, "held: the other thing, once");
        h.buttons = 0, p.touched = true, p.touch[0] = .25f, p.next(s), is(g_held.touched && g_held.touch[0] == .25f, "a finger on the screen");
    }
    {
        Players p;
        g_facing[0] = {};
        Hand &h = p.hand[0];
        h.here = true, h.motion.here = true;
        for (u32 k = 0; k < 5; k++) p.next(s);
        is(at(g_held.accel, 0, -1, 0) && at(g_facing[0].is, 1, 0, 0) && at(g_facing[0].is + 3, 0, 1, 0) && at(g_facing[0].is + 6, 0, 0, 1), "flat on a table");
        h.motion.turn[2] = .25f;  // to the left, a quarter of a turn in a second
        for (u32 k = 0; k < 60; k++) p.next(s);
        is(at(g_facing[0].is + 6, 1, 0, 0) && at(g_facing[0].is + 3, 0, 1, 0) && std::fabs(g_facing[0].angle[1] - .25f) < .01f, "turned to the left, its front goes there");
        h.motion.turn[2] = 0, h.motion.down[1] = -1, h.motion.down[2] = 0, g_facing[0] = {}, p.next(s);
        is(at(g_held.accel, 0, 0, -1) && at(g_facing[0].is + 6, 0, 1, 0), "upright, its front is up, from the first moment");
        h.motion.down[0] = 1, h.motion.down[1] = 0, g_facing[0] = {}, p.next(s);
        is(at(g_held.accel, -1, 0, 0) && at(g_facing[0].is, 0, 1, 0), "on its right side, its left is up");
        // turning it says the same as what pulls it
        g_facing[0] = {}, h.motion = {}, h.motion.here = true, p.next(s);
        h.motion.turn[0] = .5f;  // its front up
        for (u32 k = 0; k < 15; k++) h.motion.down[1] = -std::sin(6.2832f * .5f * (k + 1) / 60), h.motion.down[2] = -std::cos(6.2832f * .5f * (k + 1) / 60), p.next(s);
        is(at(g_facing[0].is + 6, 0, .707f, .707f), "its front raised, by both");
        h.motion.down[2] = -1, s.motion = 0, p.next(s), is(at(g_held.accel, 0, -1, 0) && !g_held.turn[0], "no motion, if it's not wanted"), s.motion = 2;
    }
    {
        Players p;
        is(s.of_cafe(0) == GAMEPAD && s.of_cafe(1) == PRO, "as they come");
        for (Hand &h : p.hand) h.here = true;
        p.hand[1].buttons = B, p.hand[2].buttons = A, s.cafe[2] = SIDEWAYS, s.cafe[3] = NOTHING, p.next(s);
        is(g_others[0].is == Other::PRO && g_others[0].last[0].more == Other::P_B && g_others[0].made == 1, "the second player's Pro Controller, on the first channel");
        is(g_others[1].is == Other::REMOTE && g_others[1].last[0].core == Other::TWO && g_others[1].made == 3, "a remote, two hundred times a second");
        is(!g_others[2].is && !g_others[3].is, "nobody else");
        shaking = 1 | 4, p.next(s), is(p.rumbles == (1 | 4), "whose controllers shake");
        s.step_cafe(1, -1), is(s.of_cafe(1) == GAMEPAD && s.of_cafe(0) == PRO, "there's one GamePad: whoever takes it, the other has it no more");
        s.cafe[1] = PRO, p.next(s), is(g_others[3].is == Other::NONE && g_others[0].is == Other::PRO && g_others[2].is == Other::REMOTE && !g_held.buttons, "with nobody holding the GamePad, four channels");
        p.hand[0].here = false, p.next(s), is(!g_others[0].is, "and who goes away");
    }
    {
        Players p;
        s = {}, s.cafe[1] = NUNCHUK, p.hand[1].here = p.hand[1].touching = true, p.hand[1].touch[0] = .5f, p.hand[1].touch[1] = .25f, p.hand[1].stick[0][1] = 1, p.next(s);
        const Other::Moment &m = g_others[0].last[(g_others[0].made - 1) % 8];
        is(g_others[0].is == Other::NUNCHUK && m.points && m.point[0] == .5f && m.point[1] == -.25f && m.left[1] == 1 && at(m.accel, 0, -1, 0) && at(m.second, 0, -1, 0), "a remote that points, and its Nunchuk");
    }
    {
        Options o, p;
        o.cafe = {3, 1}, o.cafe_there = {4, 0}, o.controls.cafe[0] = CLASSIC, o.controls.next_screens = L | R, o.controls.map[GAMEPAD][0][P_POINT] = L, o.save("players-test.txt");
        is(p.load("players-test.txt") && p.cafe.layout == 3 && p.cafe.swapped && !p.cafe_with.layout && p.cafe_there.layout == 4 && !p.cafe_there.swapped, "the screens come back");
        is(p.controls.cafe[0] == CLASSIC && p.controls.cafe[1] == PRO && p.controls.next_screens == (L | R) && p.controls.map[GAMEPAD][0][P_POINT] == L, "and the controllers");
        is(!read(p.controls, "player1", "gamepad") && read(p.controls, "wiiu.player4", "remote") && p.controls.cafe[3] == REMOTE, "a GamePad is a Wii U's alone");
        remove("players-test.txt");
    }
    return printf("%d of %d right\n", all - bad, all), bad != 0;
}
