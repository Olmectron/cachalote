// What the Nintendo 64's graphics microcodes and its drawing chip (RDP) do, as draws for the renderer.
#pragma once
#include "machine.h"

struct System;

namespace n64 {

inline u32 g_tell = 0;  // for tests: 1 what each list did, 2 each thing drawn and why it's as it is, 4 each command

struct Gfx {
    explicit Gfx(Machine &m);
    ~Gfx();
    Machine &m;
    u32 lists = 0, raws = 0;
    u32 ended = 0;                         // the field in which the last picture was done
    void attach(System &s);                // whose renderer draws; before it nothing is drawn
    bool is_list(const u8 *task);          // that one of the coprocessor's tasks is a list of things to draw, of a kind that's known
    u32 run_task(const u8 *task);          // how long it takes the console, in steps of Count
    void raw_list(const u8 *from, u32 n);  // commands that went to the drawing chip by themselves
    struct Shown { u32 addr = 0, stride = 0, width = 0, height = 0; bool on = false; };  // as the other console's video interface would be told it
    Shown shown(const Frame &f);
    void memory_changed(u32 at, u32 n);

private:
    struct Lists;
    std::unique_ptr<Lists> does;
    void done(u32 took);
};

}  // namespace n64
