// A microphone, for the programs that listen to one: what the platform hears, or a breath made here while a player holds a button.
#pragma once
#include <atomic>

#include "../common.h"

namespace mic {
enum Source : u32 { AUTO, USB, HEADSET, OWN, OFF, SOURCES };
extern const char *const k_sources[SOURCES];
// The platform's (switch/mic.cpp): to listen or not, and the newest n samples of what's heard, `rate` a second
extern void (*g_listen)(bool yes), (*g_hear)(s16 *to, u32 n, u32 rate);
void listen(bool yes);
void read(s16 *to, u32 n, u32 rate);
// Buttons, each time they're seen held: to blow into it, and the one a GameCube's has
void blow(), press();
bool pressed();
}  // namespace mic
