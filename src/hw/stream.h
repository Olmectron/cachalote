// The disc's own sound: a drive plays a file of it by itself, beside what the program does, and the sound's chip adds it to what it plays.
// 32 bytes are 28 samples of each side: a filter and a shift for each, twice, and then four bits a sample
#pragma once
#include <vector>

#include "../common.h"

struct Disc;
struct Worker;

struct DiscSound {
    explicit DiscSound(Worker &w) : worker(w) {}
    void play(Disc *d, u64 from, u32 length);  // after what's playing, again and again; nothing: it stops at the end of this one
    void stop();
    void forget() { stop(); for (Part &p : parts) p.from = ~0ull; }  // there's another disc
    u32 status(u32 what) const;       // is it on, where it is, where it began, how long it is
    void add(Disc *d, s16 *out, u32 n, u32 rate, u32 its_rate, u32 volume);  // to n samples of both sides
    bool on = false;
    bool waits = true;                // for the disc; else what isn't read yet is silence, and it goes on from there

private:
    static constexpr u32 PART = 32 << 10, BLOCK = 28;
    struct Part { std::vector<u8> d = std::vector<u8>(PART); u64 from = ~0ull; u64 job = 0; } parts[2];
    void ask(Disc *d, u64 from);
    const u8 *block(Disc *d, u64 at);  // null: not yet
    bool next(Disc *d);                // decodes a block, if it can
    Worker &worker;
    u64 start = 0, after = 0, at = 0;
    u32 length = 0, after_length = 0, done = 0;
    bool last = false;   // nothing comes after this one
    s32 kept[2][2]{};    // the last two of each side, in 1/64
    s16 now[BLOCK + 1][2]{};  // the block that sounds, after the last sample of the one before
    double place = BLOCK;
};
