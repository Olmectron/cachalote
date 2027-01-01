// From what a player holds to the controller the program sees: which one it is, each of its buttons' own buttons, its motion and where it
// points. Nothing here is a platform's: that gives a Hand for each player.
#pragma once
#include <string>
#include <vector>

#include "../hw/system.h"

namespace controls {
// ---- what's held: a full controller's buttons. A single Joy-Con held sideways gives those at the same places (its right one is A), its L and
// R (SL, SR), + (its own of the two), L3 and the left stick
enum : u32 {
    A = 1, B = 2, X = 4, Y = 8, UP = 0x10, DOWN = 0x20, LEFT = 0x40, RIGHT = 0x80, L = 0x100, R = 0x200, PLUS = 0x400, MINUS = 0x800, ZL = 0x1000, ZR = 0x2000, L3 = 0x4000, R3 = 0x8000,
    LS_UP = 1 << 16, LS_DOWN = 1 << 17, LS_LEFT = 1 << 18, LS_RIGHT = 1 << 19, RS_UP = 1 << 20, RS_DOWN = 1 << 21, RS_LEFT = 1 << 22, RS_RIGHT = 1 << 23,
    SHAKE = 1 << 24, TOUCH = 1 << 25,  // it's shaken, the screen is touched
    CLICK = 1 << 26, CLICK_2 = 1 << 27  // a mouse's: a USB one's, or R and ZR of a Joy-Con 2 used as one
};
constexpr u32 BUTTONS = 28;
struct Motion {
    bool here = false;
    float down[3]{0, 0, -1};  // in g, right, forward and up as its player holds it: at rest, where down is
    float turn[3]{};          // turns a second around the same three
};
struct Hand {
    bool here = false, single = false;  // single: one Joy-Con, sideways
    bool points = false;                // it's held as a remote is (a Joy-Con upright), not up in front of the eyes
    u32 buttons = 0;                    // the first sixteen: the rest are found here
    float stick[2][2]{};                // left, right: -1 to 1, up is more
    float trigger[2]{};                 // how far down a GameCube controller's are, 0 to 1
    Motion motion, left;                // left: the other hand's, of a pair of Joy-Cons
    bool turns = false;                 // moving it moves where it points
    bool touching = false;
    float touch[2]{};                   // on the picture: -1 to 1, up is more
    bool mouse = false;                 // it's a mouse: what its hand holds lies on a table
    float slid[2]{};                    // and how far it has gone since the last time, 1 being half the picture
    void add(const Hand &o);            // another one that's the same player's
    void mirror();                      // two Joy-Cons, the other way around: the left one does what the right one did
    void lay();                         // the right one, or a single one upright, is a mouse
};
// Whether a Joy-Con 2 is a mouse: it is from when its eye sees the table go by, lying on its side, until it's picked up
struct Laid {
    bool on = false;
    u32 aside = 0, up = 0, still = 0;   // for how many two hundredths of a second
    float gone = 0;                     // what it has seen go by lately, of a screen 1280 wide
    bool step(bool here, const Motion &m, float moved, bool pressed);
};

// ---- what the program sees
// (ADVANCE: a Game Boy Advance this console runs and shows, on that controller port; AWAY: another console's)
// (GAMEPAD, PRO: only a Wii U's have them. N64: a cartridge's, and only them)
enum Kind : u8 { GAMECUBE, NUNCHUK, REMOTE, SIDEWAYS, CLASSIC, ADVANCE, AWAY, NOTHING, GAMEPAD, PRO, N64, KINDS };
extern const char *const k_kinds[KINDS], *const k_kind_keys[KINDS];  // to read, and in a file
struct Action {
    const char *name, *key;
    u32 full, single;  // the buttons it has unless the player says otherwise, any of them
};
constexpr u32 ACTIONS = 20;
struct Actions { const Action *list; u32 count; };
Actions actions(Kind k);
enum StickUse : u8 { LEFT_STICK, RIGHT_STICK, NO_STICK };
extern const char *const k_sticks[3];
struct StickOf { const char *name, *key; u8 full; };  // what a stick of the console's does
struct Sticks { const StickOf *list; u32 count; };    // (three at most)
// The places in their lists of a GamePad's buttons, and a Pro Controller's: the last two are only the GamePad's
enum { P_A, P_B, P_X, P_Y, P_L, P_R, P_ZL, P_ZR, P_PLUS, P_MINUS, P_UP, P_DOWN, P_LEFT, P_RIGHT, P_L3, P_R3, P_POINT, P_TOUCH, P_BLOW };
Sticks sticks(Kind k);

struct Settings {
    u8 kind[4] = {NUNCHUK, NUNCHUK, NUNCHUK, NUNCHUK};  // as they were chosen, for whichever console: `of` says what they are for one
    Kind of(u32 k, bool wii) const;
    void step(u32 k, bool wii, int by);                 // the next one there is
    u8 cafe[4] = {GAMEPAD, PRO, PRO, PRO};              // for a Wii U's programs: there's one GamePad, the first's who has it
    Kind of_cafe(u32 k) const;
    Kind of_64(u32 k) const { return kind[k] == NOTHING ? NOTHING : N64; }  // for a Nintendo 64's
    void step_cafe(u32 k, int by);
    bool touch_points = true, motion_points = false;
    bool link_touch = true, link_motion = false;  // the same, on Toronja Link's console
    u32 speed = 100;               // of pointing by moving and by the stick, %
    u8 motion = 2;                 // 0: none, 1: only shaking, 2: all
    u8 own = 0, linked = 0;        // whose the console's own controls are, and Toronja Link's
    bool mouse_points = true;      // a Joy-Con 2 as a mouse, or a USB one
    u8 upright = 0;                // a single Joy-Con. 0: as the controller it is for the game asks, 1: held as a remote is, 2: sideways
    bool stands(Kind k) const { return upright ? upright == 1 : k == REMOTE; }
    bool left_remote = false;      // of two Joy-Cons apart, the remote is the left one
    u32 next_layout = R3;          // held together, by any player: the next way to lay the screens. 0: none
    u32 next_screens = L3 | R3;    // the same, for a Wii U's two
    u32 map[KINDS][2][ACTIONS];    // by kind, for a full controller and a single Joy-Con
    u8 stick[KINDS][3];
    u32 half = 70;                 // how far down a GameCube controller's triggers are with the buttons that press them only some of the way, %: 100 is just before their click
    Settings();
    void usual(Kind k);            // that kind's buttons, as they come
    void set(Kind k, u32 one, u32 action, u32 buttons);
};
std::string names(u32 buttons);    // "ZR or B"
std::string together(u32 buttons); // "ZR + B"
bool can_be_held(u32 buttons);     // a button or several for the program itself: not + and -, which open its settings
std::vector<std::pair<std::string, std::string>> write(const Settings &s);  // only what isn't as it comes
bool read(Settings &s, const std::string &key, const std::string &value);

// ---- a hand that isn't there: what a remote would feel in one that takes its front where it's asked to
struct Arm {
    float at[3]{}, speed[3]{}, was[3]{};  // its front to the left and up, its top to the right; and how it was turning
    float down[3]{0, 0, -1};
    void move(const float *to, float slow, float dt, Motion &m);  // slow: seconds, more or less, to get there
    void follow(float x, float y, bool wheel, float dt, Motion &m);  // a stick: down is to the floor, and so on; as a wheel, it only leans
    bool still() const;
};

// ---- one player, as time goes
struct Player {
    float point[2]{};
    float away[2]{};                                // how far its front is from there, by its own turning: 1 is half the screen
    Arm arm;                                        // the one a stick moves
    float low[3]{0, 0, -1}, low_left[3]{0, 0, -1};  // where down is, without the shaking
    float level = 0;                                // how far up its front is, at rest
    u32 settling = 30, shaken = 0, shake_ends[2]{}, pushes = 0, lifted = 0, asking = 0;  // two hundredths of a second (asking: its button is held)
    float reach = 0, going = 0;                     // how much closer to the screen it is than usual, in metres, and how fast it goes there
    bool recentred = false, felt = false, stood = false, driven = false, pushing = false;  // driven: by a stick, that; pushing: it's being moved
    u32 held(Hand &h, float dt);                    // the buttons, with those that are found here
    void motion(const Settings &s, const Hand &h, bool points, float dt);
    void gamecube(const Settings &s, Hand h, Pad &to);
    void n64(const Settings &s, Hand h, Pad &to);
    u32 advance(const Settings &s, Hand h);                   // the keys an Advance has pressed, in its own order
    bool wants_next(const Settings &s, Kind k, Hand h);       // the button that hands these controls on to the next screen
    void wii(const Settings &s, Kind k, Hand h, WiiPad &to);  // two hundred times a second
};
}  // namespace controls
