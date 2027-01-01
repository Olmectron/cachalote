// Between the processor and the graphics chip. The command stream is only walked where the program runs, to know when what it asked to be told
// comes in it (the end of the drawing, tokens); reading it, with its vertices and textures, is work for another core. As in the console the
// chip is behind the processor, and programs don't touch what it reads until they're told: the telling waits until it was read.
#pragma once
#include "../hw/worker.h"
#include "gx.h"

struct Feeder {
    explicit Feeder(System &s) : sys(s) { reader.quick = true, reader.starts = plat_reader_starts, reader.waited = &g_spent.reader, reader.part = vertices, reader.of = &s, reader.name = "waits for the reader"; }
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
    static bool vertices(void *system);  // some of those the reader has left to be read: by the program's thread, while it waits for it
    u8 *block = nullptr;  // being filled; the reader keeps it as it is
    u32 filled = 0, room = 0;
    void hand_over();
    // The walk. A list of commands in memory is walked by a Walk of its own, whole.
    // (formats: of the vertices so far; set: the registers it sets, by set_format's numbers, and where in the list each was the last time; needs: those it takes
    // as they came)
    struct Walk { u8 head[9]; u32 have = 0; u64 skip = 0; u32 formats = 0; bool more = false; u32 set = 0, needs = 0; const u8 *list = nullptr; u32 at[26]; } stream;
    // Long ones already walked that have nothing to follow (`more`): then all there's to know is what they cost, and which vertices' format they leave.
    // A walk goes from one row of vertices to the next, each somewhere the caches don't have. Seen to be the same by their two ends, and walked
    // again from time to time.
    struct List { u32 from = 0, size = 0; u64 ends = 0; u32 cost = 0; u16 each = 0; u8 format = 0, left = 0; u32 used = 0; bool sets = false; };
    // Of one that sets the format: with which registers as they came it was so, and those it leaves, each by the command that does it
    struct Sets { u32 needs = 0, sum = 0; u8 n = 0, which[7]{}; u32 at[6]{}, is[6]{}; };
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
    Sets sets[2048][2];
    u32 vcd_lo = 0, vcd_hi = 0, vat[3][8]{}, sizes[8]{}, mask = 0xFFFFFF;  // sizes: a vertex's bytes; 0: not known
    // The registers of the vertices' format, by number: vcd_lo, vcd_hi, and the vat's
    u32 &format(u32 k) { return k == 0 ? vcd_lo : k == 1 ? vcd_hi : vat[(k - 2) / 8][(k - 2) % 8]; }
    void set_format(u32 k, u32 v) {
        u32 &is = format(k);
        if (is == v) return;
        is = v;
        if (k < 2) memset(sizes, 0, sizeof sizes);
        else sizes[(k - 2) % 8] = 0;
    }
    u32 sum_of(u32 which) { u32 s = 0; for (; which; which &= which - 1) s = (s ^ format(std::countr_zero(which))) * 0x9E3779B1u, s ^= s >> 15; return s; }
    u32 acts = 0;                        // commands so far that do something here
    u64 cost = 0;                        // processor cycles the chip will take for what was walked since the last event
    void walk(Walk &w, const u8 *p, u32 n, u32 depth);
    u32 vertex_size(u32 f);
};
