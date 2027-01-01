// What each platform gives besides Host: memory, and memory to run code from.
#pragma once
#include "../ppc/translate.h"

// The physical memory of the console, zeroed: 0x20004000 bytes, its unused parts too (they cost nothing until touched)
u8 *plat_memory();
// A GameCube's program is to have 32 MB more, at WINDOW. They're the Wii's own memory, at 0x10000000, which it hasn't: seen at that address too, where the
// memory is at each of its addresses (Code::faults), so that its code reaches it as any other
void plat_window();
void plat_worker_starts();  // on the thread of hw/worker.h, first thing: where it should run
void plat_slow_starts();     // on one whose work is long and in no hurry: after all the others
void plat_joy_starts();      // on the one that runs the Game Boy Advances (hw/joy.h)
void plat_share_starts();    // and on the one that helps it with the vertices (gx/share.h)
void plat_pause();           // a moment, for what is about to be done by another core
void plat_reader_starts();  // and on the one that reads the graphics commands (gx/feeder.h)
void plat_link_starts(bool ears);  // and on those that send the picture to another console and hear it (input/link.h)
void plat_code_memory(Code &k);  // code_init with memory that can hold a program's translation
