// From what each player has in their hands (src/input/controls.h) to what the program sees of it: the GamePad and the others (pads.h).
#pragma once
#include "../src/input/controls.h"
#include "pads.h"

// Buttons held together for our own program, not the game's
struct Combo {
    enum Is { NOTHING, PRESSED, HELD };  // let go again; held for a while
    u32 fields = 0, quiet = 0;
    Is next(u32 &buttons, u32 which);    // once a field: it takes what isn't the game's out of them
};
struct Players {
    controls::Hand hand[4];                    // filled in before each `next`: a touch in them is on the television's picture
    bool touched = false;
    float touch[2]{};                          // on the GamePad's screen: 0 to 1, from the left and from above
    Combo::Is next(const controls::Settings &s);  // once a field. What's told of the screens' layout
    bool pointing = false;                     // the right stick moves a finger on the GamePad's screen: there
    float finger[2] = {.5f, .5f};
    u32 rumbles = 0;                           // whose controllers do, a bit for each

private:
    controls::Player p[4];
    WiiPad pad[4];
    Combo screens[4];
    u32 alone = 0, tap = 0, tapped = 0;        // what's held for the finger, and is the game's if that's all that was done
    bool used = false;
    float late = 0;                            // of a remote's moments
    controls::Hand held(u32 k) const;          // less what isn't the game's
    void gamepad(const controls::Settings &s, u32 k);
    void remote(const controls::Settings &s, controls::Kind kind, u32 k, Other &o, u32 moments);
    void pro(const controls::Settings &s, u32 k, Other &o);
};
