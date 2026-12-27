// What the players hold, as the program sees it: the GamePad (pads.cpp), and the four other controllers there can be (padscore.cpp). Whoever runs
// the program fills them in once a field, with the system's lock: players.h does, from what each has in their hands.
// A direction is the same for all of them: to the left, up from the buttons, and to the front.
#pragma once
#include "../src/common.h"

enum : u32 {
    PAD_A = 0x8000, PAD_B = 0x4000, PAD_X = 0x2000, PAD_Y = 0x1000, PAD_LEFT = 0x800, PAD_RIGHT = 0x400, PAD_UP = 0x200, PAD_DOWN = 0x100,
    PAD_ZL = 0x80, PAD_ZR = 0x40, PAD_L = 0x20, PAD_R = 0x10, PAD_PLUS = 8, PAD_MINUS = 4, PAD_HOME = 2, PAD_STICK_R = 0x20000, PAD_STICK_L = 0x40000,
};
struct Held {
    u32 buttons = 0;
    float left[2]{}, right[2]{};     // right and up are 1
    bool touched = false;
    float touch[2]{};                // of its screen: 0 to 1, from the left and from above
    float accel[3] = {0, -1, 0};     // what pulls it, in g: at rest, down
    float turn[3]{};                 // turns a second around the three
};
extern Held g_held;
// Which way each is, worked out from how it turns and what pulls it; the program may say what it is now
struct Facing {
    float is[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};  // its left, its up and its front, in the room
    float angle[3]{};                           // the turns there have been
    bool known = false;
    void next(const float *accel, const float *turn, float dt);
};
extern Facing g_facing[5];           // the GamePad's, and the others'

struct Other {
    enum Is : u8 { NONE, REMOTE, NUNCHUK, CLASSIC, PRO } is = NONE;
    enum : u32 { LEFT = 1, RIGHT = 2, DOWN = 4, UP = 8, PLUS = 0x10, TWO = 0x100, ONE = 0x200, B = 0x400, A = 0x800, MINUS = 0x1000, Z = 0x2000, C = 0x4000, HOME = 0x8000 };  // a remote's
    enum : u32 { P_UP = 1, P_LEFT = 2, P_ZR = 4, P_X = 8, P_A = 0x10, P_Y = 0x20, P_B = 0x40, P_ZL = 0x80, P_R = 0x200, P_PLUS = 0x400, P_HOME = 0x800, P_MINUS = 0x1000, P_L = 0x2000, P_DOWN = 0x4000, P_RIGHT = 0x8000,
                 P_STICK_R = 0x10000, P_STICK_L = 0x20000 };                                                                                                              // the other two's
    struct Moment {                                        // two hundred a second of a remote's; of a Pro Controller's, one a field
        u32 core = 0, more = 0;
        float accel[3] = {0, -1, 0}, second[3] = {0, -1, 0}, turn[3]{};  // second: the Nunchuk's
        float point[2]{}, lean[2] = {1, 0};                // where it points, 1 is right and down; which way is up for what it sees
        bool points = false;
        float left[2]{}, right[2]{};
    } last[8];
    u32 made = 0;                                          // moments there have been
    bool sensing = false;                                  // the program uses its Motion Plus
    void add(const Moment &m) { last[made++ % 8] = m; }
};
extern Other g_others[4];

bool rumbling(u32 which);  // the program shakes it now: 0 the GamePad, 1 to 4 the others
void padscore_field();     // once a field: who has come and gone
