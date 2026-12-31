// What a player's hands feel: the motor a program turns on in a controller, and a Wii Remote's speaker, played by the controllers of these consoles. Those have
// no motor: each side has something that swings as it's told, at two paces at the same time, so that it can hum what a small speaker would sound.
#pragma once
#include "../common.h"

// How strong each of the two is, 0 to 1, and its pace
struct Feel {
    float low = 0, low_hz = 160, high = 0, high_hz = 320;
    bool any() const { return low > 0 || high > 0; }
    void motor(float much);  // a motor turns too
};
constexpr float k_motor = 0.35f;  // as strong as one of the console's feels
// The same sound as two notes: what's heard the most in the last fiftieth of a second, two hundred times a second
struct Hum {
    static constexpr float LOW[2] = {41, 626}, HIGH[2] = {82, 1252};  // the paces there may be
    void hear(const s16 *p, u32 n, u32 rate);  // what comes in these five thousandths
    Feel feel(float loud) const;
private:
    static constexpr u32 ROOM = 256;
    s16 last[ROOM]{};
    u32 at = 0, rate = 0;
};
