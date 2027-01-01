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
    virtual bool wants(bool ahead = false) = 0;  // ahead: though the last one given is still to be taken
    virtual void give(const u8 *rgba, bool bottom_up) = 0;
    static constexpr u32 W = 640, H = 480;
};
struct Link : Sharing {
    virtual bool hand(controls::Hand &h) = 0;  // what's held there; false with nobody there
    virtual bool menu() = 0;                   // the settings were asked for there
    virtual void sound(const s16 *stereo, u32 frames, u32 rate) = 0;
    virtual std::string said() = 0;            // something to tell the player, once
    // An amiibo on that console's reader, while one's wanted: what nfp:dbg's GetAll says of it there, and what's on it for ever
    struct Amiibo { u8 all[0x298], uid[7], variant, type, series; u16 character, number; };
    std::atomic<bool> amiibo_wanted = false;
    virtual bool amiibo(Amiibo &a) = 0;        // the one it has read, once
    // A program's data written to the one with that number; create: made there. It waits for the answer: 0 it's done, 1 it isn't on the reader, 2 it couldn't, 3 it's
    // another program's, 4 there's none yet, 5 there's one already; or -1, none
    virtual int write_amiibo(bool create, u32 whose, const u8 *uid, const u8 *data, u32 n) = 0;
    bool wide = false;                         // the picture is 16:9
    std::atomic<u32> fps = 0;                  // shown there
};
Link *new_link(bool wireless);  // wireless: a network this console makes; or the one both are on
#ifdef __SWITCH__
// The system's sockets, opened once for whoever asks first. mine: a number, for who will only need them for a while, if they weren't open
bool switch_sockets();            // (what comes of Toronja Loader asks for them by this name too)
bool switch_sockets(u32 *mine);
void switch_sockets_close(u32 mine = 0);  // mine: only if nobody else has asked for them since
#endif
