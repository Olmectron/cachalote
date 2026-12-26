// What's measured, at the picture's upper left corner while a game plays: as Toronja Loader has it, and in the same words.
#pragma once
#include <string>
#include <vector>

#include "../common.h"

namespace readings {
enum Colour : u32 { WHITE = 0xffffffff, GREEN = 0xff6ee67a, YELLOW = 0xff4fd6ff, RED = 0xff6b6bff };
struct Line { std::string text; u32 colour = WHITE; };
struct Measured {
    float shown = 0, made = 0;        // pictures a second: the game's own, and those made in between
    float speed = 1;                  // of the game, 1: as it's meant to be
    u32 quarters = 0, largest = 0;    // the frame buffer's pixels for each of the console's, now and at most, times four
    // the clocks in MHz and how busy each is, in a hundred. 0 MHz, or ~0: not known
    u32 cpu = 0, gpu = 0, memory = 0, core[3] = {~0u, ~0u, ~0u}, chip = ~0u, used = 0, all = 0;  // (memory in MB)
};
std::vector<Line> lines(const Measured &m, bool fps, bool size, bool stats);
struct Drawn { std::vector<u32> px; u32 w = 0, h = 0; };
// By ui::g_font, R lowest, multiplied by its alpha. side: a letter's, in pixels
Drawn draw(const std::vector<Line> &l, u32 side, u32 ground = 0xA0000000);
}  // namespace readings
