// The painter that shows its pictures on the console's screen: the television's and the GamePad's, each where it's told, and notes over them
#pragma once
#include <string>
#include <atomic>
#include <vector>

#include "../paint.h"
#include "../../src/gx/sizer.h"

struct ScreenBox { float x = 0, y = 0, w = 0, h = 0; };
struct ScreenLayout {
    u32 w = 1920, h = 1080;             // of the screen, or 1280x720 in the hands
    bool on[2] = {true, false};         // the television's, the GamePad's
    ScreenBox box[2] = {{0, 0, 1920, 1080}, {}};
    u32 top = 1;                        // which one goes over the other
    bool pointing = false;              // a finger's there
    float finger[2]{};
};
struct PaintTimes { u32 pictures = 0, drawings = 0, compiled = 0, images_mb = 0, vertices_mb = 0; u64 waited = 0, compiling = 0, chip = 0; };  // ticks; chip: ns it has worked
struct Sharing;  // (../../src/input/link.h)
struct ScreenPainter : Painter {
    ScreenLayout layout, there;  // there: on another console, of 1280x720
    Sharing *volatile sharing = nullptr;
    PaintTimes times;
    const std::atomic<u64> *rests = nullptr;  // ticks its thread has had nothing to do
    bool sheet = false;  // to look for faults: all that's drawn on lately, in rows, in the screens' place
    bool tell = false;   // and the last things the painter's told are kept, for when the chip stops: they're written then
    u32 laps = 0;        // and what takes the chip's time: 1 how long each of those takes, 2 each drawing too, to the log every 200 pictures
    Sizer size;          // of what's as large as the television's picture, in eighths
    float slow = 0;      // those pictures that take more ms than this are told to the log, and whose the time was
    virtual void put_note(u32 corner, const u8 *rgba, u32 w, u32 h, bool whole) = 0;  // corner: 0 above or the whole screen, 1 below, 2 below at the right; no width: none
    virtual bool look(u32 which, std::vector<u8> &rgba, u32 &w, u32 &h) = 0;  // the last picture of the television's, or the GamePad's, once nothing else is asked of it
};
ScreenPainter *new_dk_painter(void *window, const std::string &folder);
