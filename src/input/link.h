// The picture on another console, and that console's controls here: Toronja Link is what the other one runs (Toronja's GameShare protocol,
// src/citra_switch/game_share.h there). What it's sent is what it knows as a companion screen: one picture, 640 by 480, whatever its shape.
#pragma once
#include <atomic>
#include <functional>
#include <string>

#include "controls.h"

// Where a painter hands over the pictures it shows (gx/paint.h): asked once each; rows from the top, or from the bottom
struct Sharing {
    virtual ~Sharing() = default;
    virtual bool wants() = 0;
    virtual void give(const u8 *rgba, bool bottom_up) = 0;
    static constexpr u32 W = 640, H = 480;
};
struct Link : Sharing {
    virtual bool hand(controls::Hand &h) = 0;  // what's held there; false with nobody there
    virtual bool menu() = 0;                   // the settings were asked for there
    virtual void sound(const s16 *stereo, u32 frames, u32 rate) = 0;
    virtual std::string said() = 0;            // something to tell the player, once
    bool wide = false;                         // the picture is 16:9
    std::atomic<u32> fps = 0;                  // shown there
};
Link *new_link(bool wireless);  // wireless: a network this console makes; or the one both are on
#ifdef __SWITCH__
bool switch_sockets();          // the system's sockets, opened once for whoever asks first
void switch_sockets_close();
#endif
