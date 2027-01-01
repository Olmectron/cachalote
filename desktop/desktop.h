// What the PC's program asks of the system it runs on (window.cpp, system.cpp: Windows), beside what the console's library has names for (nx/switch.h).
#pragma once
#include <string>
#include <vector>

#include "../src/common.h"

namespace desktop {
const std::string &home();                  // the folder of all that's kept: the program's own, or the one CACHALOTE_HOME says
std::vector<std::string> drives();          // "C:", "D:"
std::string whats_wrong();                  // why it can't run here at all, or nothing
void next();                                // the program that comes after this one, if there's one (envSetNextLoad)

void title(const std::string &game);        // of the window: "" for the list
void in_game(bool on);                      // Escape opens its settings; in the lists it's B
bool closing();                             // the window was closed
void surface(u32 w, u32 h);                 // the picture that's drawn, whatever the window's size: it's enlarged or reduced to it
u32 lines();                                // how many it's worth drawing: as the screen has, 1080 or more
bool sixty();                               // the screen has sixty pictures a second, more or less

// The keyboard, by Windows' own numbers, and the mouse
bool key(int k);
struct Mouse {
    bool here;          // over the picture
    float x, y;         // where, -1 to 1, up is more
    bool left, right;
    int px, py;         // and of 1280x720
};
Mouse mouse();
struct Gamepad { bool here; u32 buttons; float stick[2][2], trigger[2]; };  // buttons: controls.h's, by where they are
Gamepad gamepad(u32 k);
void shake(u32 k, float low, float high);

// OpenGL for another thread, which shares what this one's has: textures, buffers, programs. Made here, used there and given up there
struct Beside;
Beside *beside();                           // null: there's none
void use(Beside *b);
void leave(Beside *b);

void message(const std::string &text);      // shown until it's put aside
bool ask_text(const std::string &what, std::string &text);
s32 ahead_of_greenwich();                   // seconds
int language();                             // as the Switch's system numbers them
void on_fault(void (*tell)(const char *)); // the program broke: what's known of it, before it ends
bool code_faulted(u64 &pc, u64 address);    // memory.cpp: it was translated code's, and it goes on at pc
}  // namespace desktop
