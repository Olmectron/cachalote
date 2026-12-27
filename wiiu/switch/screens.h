// Where the television's picture and the GamePad's go on the console's one screen, as Toronja Loader has it for the 3DS's two. All in 1280x720.
#pragma once
#include <string>
#include <vector>

#include "../../src/input/options.h"
#include "paint_dk.h"

namespace screens {
using Choice = Options::Screens;
std::string name(const Choice &c);
ScreenLayout place(const Choice &c, u32 w, u32 h, const float *finger);   // on a screen of that size; finger: where on the GamePad's, or null
int touched(const Choice &c, float x, float y, float &to_x, float &to_y); // which picture a finger there is on, 0 the television's or 1 the GamePad's, and where, 0 to 1; or -1
std::vector<u32> label(const std::string &text, u32 &w, u32 &h);          // a note; without text, none
}
