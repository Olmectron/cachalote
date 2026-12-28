// Between the processor and the graphics chip. The command stream is only walked where the program runs, to know when what it asked to be told
// comes in it (the end of the drawing, tokens); reading it, with its vertices and textures, is work for another core. As in the console the
// chip is behind the processor, and programs don't touch what it reads until they're told: the telling waits until it was read.
#pragma once
#include "../hw/worker.h"
#include "gx.h"

struct Feeder {
    explicit Feeder(System &s) : sys(s) { reader.starts = plat_reader_starts, reader.waited = &g_spent.reader; }
    System &sys;
    Worker reader;                       // (without its `background` all is read at once)
    ~Feeder() { free(block); }
    void send(const u8 *p, u32 n);
    void finish() { hand_over(), reader.finish(); }  // until all that was sent is read: Gx is the caller's again
    u64 next() const { return reader.count() + 1; }   // the number of what's being filled
    u64 last() const { return reader.count() + (filled != 0); }  // and of the last there's something in
    bool read(u64 job) { if (!reader.background) return true; if (reader.count() < job) hand_over(); return reader.ended(job); }  // is it?
    void finish(u64 job) { if (!reader.background) return; if (reader.count() < job) hand_over(); reader.wait(job); }  // until that much of it is
    u64 after(std::function<void()> f) { return hand_over(), reader.post(std::move(f)); }  // done when all that was sent is read; its number
    u32 tellings = 0;                    // so far: Gx must count the same
    bool over = false;                   // the last picture was given to the screen, and nothing has been drawn for the next

private:
    u8 *block = nullptr;  // being filled; the reader keeps it as it is
    u32 filled = 0, room = 0;
    void hand_over();
    // The walk. A list of commands in memory is walked by a Walk of its own, whole.
    struct Walk { u8 head[9]; u32 have = 0; u64 skip = 0; u32 formats = 0; bool more = false; } stream;  // (formats: of the vertices so far)
    // Long ones already walked that hold vertices of one size and nothing else to follow (`more`): then all there's to know is what they cost.
    // A walk goes from one row of vertices to the next, each somewhere the caches don't have. Seen to be the same by their two ends, and walked
    // again from time to time.
    struct List { u32 from = 0, size = 0; u64 ends = 0; u32 cost = 0; u16 each = 0; u8 format = 0, left = 0; u32 used = 0, pad = 0; };
    // The lists asked for so far, in a circle: they come in the same order field after field, so the next ones are fetched before they're needed
    struct Call { u32 from, size; } calls[4096]{};
    u32 called = 4096, same = 0, lost = 0;  // how many; which one of before is the next; how many weren't it
    void foresee(u32 from, u32 size);
    struct Place { u32 to = ~0u, since = 0, last = 0; } places[128][4];  // where the frame buffer was copied to: since which field, one after another (a fight
                                                                         // with a ring of people round it makes 75 copies a picture)
    u32 copy_to = 0;
    bool new_picture = false;            // one was copied to where there was none
    void copied(u32 to);
    alignas(64) List lists[2048][2];     // (two for each place, side by side: hundreds in use)
    u32 vcd_lo = 0, vcd_hi = 0, vat[3][8]{}, sizes[8]{}, mask = 0xFFFFFF;  // sizes: a vertex's bytes; 0: not known
    u64 cost = 0;                        // processor cycles the chip will take for what was walked since the last event
    void walk(Walk &w, const u8 *p, u32 n, u32 depth);
    u32 vertex_size(u32 f);
};
