// What controls.cpp makes of what's held: buttons, the four ways a remote can be, where moving it points, and the settings in a file.
// g++ -std=c++20 -O1 tests/controls.cpp src/input/controls.cpp src/input/mic.cpp && ./a.out
#include <cmath>
#include <cstdio>

#include "../src/input/controls.h"

using namespace controls;
extern const bool k_gba = true;
static int bad, all;
static void is(bool ok, const char *what) { all++, bad += !ok; if (!ok) printf("BAD: %s\n", what); }
static bool near(float a, float b, float by = 0.06f) { return std::fabs(a - b) < by; }
static bool at(const float *v, float x, float y, float z, float by = 0.06f) { return near(v[0], x, by) && near(v[1], y, by) && near(v[2], z, by); }

int main() {
    Settings s;
    Hand h;
    h.here = true;
    {  // a full controller as a GameCube's
        Player p;
        Pad to;
        h.buttons = A | PLUS | R | ZL, h.stick[0][0] = 1, h.stick[1][1] = -1;
        p.gamecube(s, h, to);
        is(to.connected && to.buttons == (Pad::A | Pad::START | Pad::Z | Pad::L) && to.l == 255 && !to.r, "a GameCube controller's buttons");
        is(to.x == 228 && to.y == 128 && to.cy == 28, "its sticks");
        h.single = true, h.buttons = A | L | R | L3, p.gamecube(s, h, to), h.single = false;
        is(to.buttons == (Pad::A | Pad::L | Pad::R | Pad::Z), "a single Joy-Con as one");
        h = {}, h.here = true, h.trigger[0] = 0.5f, h.trigger[1] = 1, p.gamecube(s, h, to);
        is(to.l == 127 && to.r == 255 && !to.buttons, "a GameCube controller's triggers, half way");
        h.buttons = ZL, p.gamecube(s, h, to), h.trigger[0] = h.trigger[1] = 0;
        Settings half;
        Pad part;
        h.buttons = L, p.gamecube(half, h, part), is(part.r == 135 && !part.l && !(part.buttons & (Pad::R | Pad::L)), "R part of the way, by a button and with no click");
        half.half = 100, p.gamecube(half, h, part), is(part.r == 180 && !(part.buttons & Pad::R), "and as far as it goes without one");
        h.buttons = L | ZR, p.gamecube(half, h, part), is(part.r == 255 && part.buttons & Pad::R, "all the way counts, of both");
        is(read(half, "gamecube.z", "L"), "Z, with L"), h.buttons = L, p.gamecube(half, h, part), is(!part.r && part.buttons & Pad::Z, "L is Z's then, and nothing else's");
        is(read(half, "gamecube.r-half", "L"), "asked for"), p.gamecube(half, h, part), is(part.r && part.buttons & Pad::Z, "unless that's what's asked for");
        h.buttons = ZL;
        is(to.l == 255 && to.buttons == Pad::L, "and all the way");
        s.stick[GAMECUBE][1] = NO_STICK, s.map[GAMECUBE][0][8] = RS_UP, h.stick[1][1] = 1, p.gamecube(s, h, to);
        is(to.cy == 128 && to.buttons & Pad::UP, "a stick as buttons");
        s = {}, h = {}, h.here = true;
    }
    const auto run = [&](Player &p, Kind k, WiiPad &to, int n = 1) { while (n--) p.wii(s, k, h, to); };
    WiiPad to;
    {  // held up in front of the eyes at 60 degrees: that's level
        Player p;
        h.motion.here = true, h.motion.down[1] = -std::sin(1.047f), h.motion.down[2] = -std::cos(1.047f);
        run(p, NUNCHUK, to, 100);
        is(to.plugged == WiiPad::NUNCHUK && at(to.force, 0, 0, 1), "a controller held up is level");
        h.motion.down[1] = -1, h.motion.down[2] = 0, run(p, NUNCHUK, to, 100);
        is(at(to.force, 0, -0.5f, 0.866f), "its front raised by 30 degrees more: less on the back");
        h.buttons = R3, run(p, NUNCHUK, to, 1), h.buttons = 0, run(p, NUNCHUK, to, 1);
        is(at(to.force, 0, 0, 1), "to the middle: this is level");
        Player q;
        h.points = true, h.motion.down[1] = 0, h.motion.down[0] = 1, run(q, REMOTE, to, 100);
        is(at(to.force, 1, 0, 0), "a remote on its right side: its left is up");
        is(near(to.lean_x, 1) && near(to.lean_z, 0) && to.plugged == WiiPad::NONE, "and what it sees is turned");
        h.points = false, h.motion.down[0] = 0, h.motion.down[2] = -1;
        Player w;
        run(w, SIDEWAYS, to, 100), is(at(to.force, 0, 0, 1) && !to.pointing, "sideways, level");
        h.motion.down[0] = 0.5f, h.motion.down[2] = -0.866f, run(w, SIDEWAYS, to, 100);
        is(at(to.force, 0, -0.5f, 0.866f), "sideways, turned to the right as a wheel is: its front (to the left) is up");
        s.motion = 0, run(w, SIDEWAYS, to, 1), is(at(to.force, 0, 0, 1), "no motion"), s.motion = 2;
        h = {}, h.here = true, h.buttons = UP | A, run(w, SIDEWAYS, to, 1);
        is(to.buttons == (WiiPad::RIGHT | WiiPad::TWO), "sideways, up is the remote's right");
        h.buttons = L, run(w, SIDEWAYS, to, 3), is(std::fabs(to.force[1]) > 1, "a button that shakes it");
        {
            // (hardly pressed, it's shaken there and back all the same; and then it's still)
            float least = 0, most = 0;
            h.buttons = 0, run(w, SIDEWAYS, to, 60), h.buttons = L, run(w, SIDEWAYS, to, 1), h.buttons = 0;
            for (int k = 0; k < 60; k++) run(w, SIDEWAYS, to, 1), least = std::min(least, to.force[1]), most = std::max(most, to.force[1]);
            is(least < -2 && most > 2 && std::fabs(to.force[1]) < 0.1f, "shaken by a short press");
        }
        h.buttons = 0;
    }
    {  // pointing by moving: half a second at 30 degrees a second to the right, flat and upright
        for (int up = 0; up < 2; up++) {
            Player p;
            h = {}, h.here = h.turns = h.motion.here = true, h.motion.down[1] = up ? -1 : 0, h.motion.down[2] = up ? 0 : -1;
            h.motion.turn[up ? 1 : 2] = -30 / 360.0f, run(p, REMOTE, to, 80);
            is(near(to.point_x, 0.8f) && near(to.point_y, 0), up ? "pointing to the right, a console upright" : "pointing to the right, flat");
            h.motion.turn[up ? 1 : 2] = 0, h.motion.turn[0] = 30 / 360.0f, run(p, REMOTE, to, 50);
            is(near(to.point_x, 0.8f) && near(to.point_y, 0.5f), "and up");
            h.turns = false, run(p, REMOTE, to, 50), is(near(to.point_y, 0.5f), "only if it's asked for");
            h.touching = true, h.touch[0] = -0.3f, h.touch[1] = 0.1f, run(p, REMOTE, to), h.touching = false, run(p, REMOTE, to);
            is(near(to.point_x, -0.3f) && near(to.point_y, 0.1f), "a touch, and it stays there");
        }
        Player p;
        h = {}, h.here = true, h.stick[1][0] = 1, run(p, NUNCHUK, to, 45), is(near(to.point_x, 0.5f), "the right stick points too");
        h = {}, h.here = h.motion.here = true, run(p, NUNCHUK, to, 60), h.motion.down[0] = 2.5f, p.held(h, 0.01f), is(h.buttons & SHAKE, "shaken");
        h = {}, h.here = h.motion.here = h.left.here = true, h.left.down[1] = 1, h.left.down[2] = 0;
        run(p, NUNCHUK, to, 1), is(at(to.nunchuk_force, 0, -1 * -1.0f * -1, 0) || at(to.nunchuk_force, 0, 1, 0), "the left Joy-Con is the Nunchuk's");
    }
    {  // swung with a stick: to the side, as far as it goes, and back
        Player p;
        float most = 0, felt = 0, turned = 0, back = 0;
        h = {}, h.here = true, h.buttons = L, run(p, REMOTE, to), h.stick[1][0] = -1;
        for (int k = 0; k < 100; k++) run(p, REMOTE, to), most = std::max(most, to.turn[2]), felt = std::max(felt, std::hypot(to.force[0], to.force[1])), turned += to.turn[2] / 200 * 360;
        is(most > 1.5f && most < 4 && felt > 2, "swung to the left: how fast, and what it feels");
        is(near(turned, 83, 3) && !to.pointing && at(to.force, 0, 0, 1), "how far, and there it's still, with its front away from the screen");
        h.stick[1][0] = 0;
        for (int k = 0; k < 400; k++) run(p, REMOTE, to), back = std::min(back, to.turn[2]), turned += to.turn[2] / 200 * 360;
        is(back > -most / 3 && near(turned, 0, 3) && to.pointing && near(to.point_x, 0), "it comes back slowly");
        h.stick[1][1] = -1, run(p, REMOTE, to, 200), is(to.force[1] > 0.95f && !to.pointing, "down is to the floor");
        h.buttons = 0, h.stick[1][1] = 1, run(p, REMOTE, to, 600), is(near(to.point_y, 1), "without its button, the stick points");
        s.stick[SIDEWAYS][0] = LEFT_STICK, h.stick[0][0] = 0.5f, h.stick[1][1] = 0;
        Player w;
        run(w, SIDEWAYS, to, 300), is(to.force[1] < -0.5f && near(to.force[0], 0), "a wheel, by the stick"), s = {};
        h.stick[0][0] = 0, h.buttons = A, w = {}, run(w, SIDEWAYS, to, 1), is(!to.pointing && to.buttons == WiiPad::TWO, "sideways it doesn't point");
        h.stick[1][1] = 1, run(w, SIDEWAYS, to, 50), is(to.pointing && to.point_y > 0.2f && to.buttons == WiiPad::A, "a stick lifts it: it points, and its buttons are the other's");
        h.stick[1][1] = 0, run(w, SIDEWAYS, to, 300), is(to.pointing, "for a while");
        run(w, SIDEWAYS, to, 400), is(!to.pointing && to.buttons == WiiPad::TWO, "and it's sideways again");
        h.buttons = R3, run(w, SIDEWAYS, to, 2), h.buttons = X | ZL, run(w, SIDEWAYS, to, 900);
        is(to.pointing && near(to.point_x, 0) && near(to.point_y, 0) && to.buttons == (WiiPad::A | WiiPad::B), "a button lifts it, to the middle; its own A and B; and B holds it there");
        h.buttons = LEFT, run(w, SIDEWAYS, to, 1), is(!to.pointing && to.buttons == WiiPad::UP, "walking, it's sideways at once");
        h.buttons = R3 | LEFT, run(w, SIDEWAYS, to, 200), is(to.pointing, "held, it's lifted for as long as it is");
        h.buttons = LEFT, run(w, SIDEWAYS, to, 1), is(!to.pointing, "and goes back as it's let go");
        h.buttons = 0, h.stick[1][0] = 1, to.blind = true, run(w, SIDEWAYS, to, 1), is(!to.pointing, "nor is it lifted if nobody asks what it sees");
        h.stick[1][0] = 0, h.buttons = ZR | A, run(w, SIDEWAYS, to, 100), is(!to.pointing && to.buttons == WiiPad::A && at(to.force, 0, -1, 0, 0.1f), "stood up, its front to the ceiling");
        h.buttons = 0, run(w, SIDEWAYS, to, 1), is(at(to.force, 0, 0, 1) && !to.pointing, "and back, at once"), h = {}, h.here = true;
        // the same swing by a Joy-Con: what its meters feel is what the remote's say, and where down is isn't lost on the way
        Arm hand;
        Player j;
        h = {}, h.here = h.points = true, turned = 0;
        const auto swing = [&](float x, float y, int n) { while (n--) hand.follow(x, y, false, 0.005f, h.motion), j.wii(s, REMOTE, h, to), turned += to.turn[2] / 200 * 360; };
        swing(0, 0, 100), swing(-1, 0, 100), is(near(turned, 83, 3) && at(j.low, 0, 0, -1), "a Joy-Con swung to the left");
        to.sensing = true, swing(-1, 0, 1), is(!to.pointing, "its front isn't to the screen, if that's asked of it");
        swing(1, 0, 60), swing(0, -1, 100), to.sensing = true, swing(0, -1, 1), is(near(j.low[1], -1 * -1, 0.1f) && !to.pointing, "then down");
        swing(0, 0, 500), to.sensing = true, swing(0, 0, 1), is(to.pointing && at(j.low, 0, 0, -1), "and back");
    }
    {  // pushed and pulled: with a stick while B is held, and as it's felt
        Player p;
        float back = 0, ahead = 0;
        h = {}, h.here = true, h.stick[0][1] = -1, run(p, REMOTE, to, 100), is(!to.near && !to.force[1], "the left stick alone is only the cross");
        h.buttons = ZL;
        for (int k = 0; k < 100; k++) run(p, REMOTE, to), back = std::max(back, to.force[1]);
        is(near(to.near, -0.3f, 0.02f) && back > 0.2f && back < 0.5f && near(to.force[1], 0) && to.buttons == (WiiPad::B | WiiPad::DOWN), "with B, back");
        h.stick[0][1] = 1, run(p, REMOTE, to), h.buttons = 0;
        for (int k = 0; k < 100; k++) run(p, REMOTE, to), ahead = std::min(ahead, to.force[1]);
        is(near(to.near, 0.3f, 0.02f) && ahead < -0.2f && ahead > -0.5f, "and forward, with B let go on the way");
        h.buttons = 0, h.stick[0][1] = 0, run(p, REMOTE, to, 600), is(!to.near && !p.driven, "and it comes back");
        h.motion.here = h.points = true, h.motion.down[1] = 0, h.motion.down[2] = -1, run(p, REMOTE, to, 50);
        h.motion.turn[0] = 1e-6f;  // (it has a gyroscope)
        h.motion.down[1] = 0.4f, run(p, REMOTE, to, 40), h.motion.down[1] = -0.4f, run(p, REMOTE, to, 40);  // (thrown back is felt forwards)
        is(to.near < -0.1f && to.near > -0.25f, "moved back, a hand's length or so");
        h.motion.down[1] = 0, run(p, REMOTE, to, 2000), is(near(to.near, 0, 0.02f), "and it's forgotten little by little");
        s = {}, h = {}, h.here = true;
    }
    {  // a Classic Controller, and two consoles for one player
        Player p;
        h = {}, h.here = true, h.buttons = B | ZR | MINUS, h.stick[0][1] = 1;
        Hand o;
        o.here = true, o.buttons = X, o.stick[1][0] = -1, h.add(o), run(p, CLASSIC, to);
        is(to.plugged == WiiPad::CLASSIC && to.classic == (WiiPad::C_B | WiiPad::C_ZR | WiiPad::C_MINUS | WiiPad::C_X) && !to.buttons && to.stick_y == 1 && to.right_x == -1, "a Classic Controller");
        run(p, GAMECUBE, to), is(!to.connected, "with a GameCube controller there's no remote");
    }
    {  // an Advance's keys, and the button that hands them on
        Player p;
        h = {}, h.here = true, h.buttons = A | PLUS | ZR, h.stick[0][0] = -1;
        const u32 k = p.advance(s, h);
        is((k & 1) && (k & 8) && (k & 32) && !(k & 16), "an Advance's keys");
        h.buttons = L3, is(p.wants_next(s, GAMECUBE, h) && p.wants_next(s, ADVANCE, h), "the next screen, by the stick");
        h.buttons = A, is(!p.wants_next(s, GAMECUBE, h), "not by another");
        Settings t;
        for (int n = 0; n < 12; n++) { t.step(1, true, 1); is(t.of(1, true) != ADVANCE && t.of(1, true) != AWAY, "no Advances in a Wii's game"); }
    }
    {  // a mouse
        Player p;
        Laid l;
        Motion m;
        s = {}, m.here = true;
        const auto steps = [&](int n, float moved) { bool on = false; while (n--) on = l.step(true, m, moved, false); return on; };
        is(!steps(200, 5), "in the hand, whatever its eye sees: no mouse");
        m.down[0] = -1, m.down[2] = 0, l = {};
        is(!steps(400, 0), "on its side and still: not yet");
        is(steps(10, 1) && steps(4000, 0), "slid: a mouse, for as long as it lies there");
        m.down[0] = -1, m.down[1] = 1.5f, is(steps(100, 9), "pushed hard");
        m.down[0] = -0.3f, m.down[1] = 0, m.down[2] = -0.95f, is(steps(10, 9) && !steps(20, 9) && !steps(400, 9), "picked up: a controller");
        m = {}, l = {}, is(steps(25, 1) && steps(1500, 0) && !steps(200, 0), "with nothing that feels how it lies: until it rests");
        is(!l.step(false, m, 9, false) && !l.on, "gone");
        h = {}, h.here = h.motion.here = true, h.motion.down[0] = -1, h.motion.down[2] = 0, h.buttons = R | ZR | X, h.lay();
        is(h.buttons == (CLICK | CLICK_2 | X), "its R and ZR are its clicks");
        h.buttons = CLICK, h.slid[0] = 0.01f, h.slid[1] = -0.005f, run(p, NUNCHUK, to, 50);
        is(near(to.point_x, 0.5f) && near(to.point_y, -0.25f) && to.pointing && to.buttons == WiiPad::A && at(to.force, 0, 0, 1), "slid to the right and down: it points there, at rest, and a click is A");
        h.slid[0] = h.slid[1] = 0, h.buttons = CLICK_2, run(p, REMOTE, to, 100), is(near(to.point_x, 0.5f) && to.buttons == WiiPad::B, "it stays where it was left");
        h.slid[0] = 0.02f, run(p, SIDEWAYS, to, 100), is(near(to.point_x, 1) && to.pointing, "sideways, it's lifted to point");
    }
    {  // two Joy-Cons, the left one as the remote; and a single one
        h = {}, h.here = true, h.buttons = LEFT | L | MINUS | R3, h.stick[1][0] = 1, h.left.here = true, h.left.down[0] = 1, h.mirror();
        is(h.buttons == (Y | R | PLUS | L3) && h.stick[0][0] == 1 && h.motion.here && h.motion.down[0] == 1 && !h.left.here, "the other way around");
        is(s.stands(REMOTE) && !s.stands(NUNCHUK) && !s.stands(SIDEWAYS) && !s.stands(GAMECUBE), "a single one, as what it's for asks");
        s.upright = 1, is(s.stands(SIDEWAYS), "upright"), s.upright = 2, is(!s.stands(REMOTE), "sideways"), s = {};
    }
    {  // the file
        is(write(s).empty(), "as it comes, nothing is written");
        s.kind[1] = CLASSIC, s.motion_points = true, s.speed = 150, s.map[NUNCHUK][0][11] = SHAKE | X, s.map[SIDEWAYS][1][3] = 0, s.stick[GAMECUBE][0] = RIGHT_STICK, s.linked = 2;
        const auto v = write(s);
        Settings t;
        for (auto &[k, w] : v) is(read(t, k, w), k.c_str());
        is(v.size() == 7 && write(t) == v && !memcmp(t.map, s.map, sizeof s.map), "the settings come back from a file");
        t = {}, is(t.next_layout == R3 && read(t, "screens.next", "ZL R3") && t.next_layout == (ZL | R3) && together(t.next_layout) == "ZL + R3", "several for the next layout");
        is(write(t).size() == 1 && write(t)[0].second == "ZL R3" && read(t, "screens.next", "none") && !t.next_layout, "written, and none");
        is(!read(t, "screens.next", "+ -") && !read(t, "screens.next", "+") && !read(t, "screens.next", "RS-up") && read(t, "screens.next", "A -"), "not what opens the settings");
        is(!read(t, "nunchuk.shake", "Q") && !read(t, "what", "1") && !read(t, "player9", "classic"), "what makes no sense isn't taken");
    }
    printf("%d of %d right\n", all - bad, all);
    return bad != 0;
}
