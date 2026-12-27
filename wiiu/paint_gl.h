// What the PC's runner asks the OpenGL painter for: its pictures' colours, rows from above.
#pragma once
#include <vector>

#include "../src/common.h"

bool gl_screen(u32 which, std::vector<u8> &rgb, u32 &w, u32 &h);
bool gl_picture(u32 picture, u32 slice, std::vector<u8> &rgba, u32 &w, u32 &h);
