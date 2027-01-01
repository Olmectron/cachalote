// The sound processor at a high level: what its programs do is done here, not run. Its start and its mail are here, and the two families
// of programs games bring: AX, and the one of the maker's own games. Both are answered as they answer, so that
// nobody waits for them. The first one's sound is made in ax_sound.cpp, the second one's in own_sound.cpp.
#pragma once
#include <deque>

#include "system.h"

struct System::Dsp {
    u16 to_dsp_top = 0, to_dsp_low = 0;
    struct Mail { u32 v; bool interrupt; };
    std::deque<Mail> out;  // for the processor; one that interrupts does so when it becomes the first
    u32 last = 0;
    enum { ROM, OTHER, AX, OWN, EARLY, KEY } runs = ROM;  // EARLY: the first ones of OWN's family
    u32 rom_what = 0;      // the start program's command that waits for its value
    u32 iram = 0, iram_size = 0;
    u32 expects = 0;       // mails still to come
    u32 list_size = 0;     // AX's list of commands, in bytes
    std::vector<u32> list; // OWN's commands
    // OWN makes sound in parts of 80 samples: before each, the program goes over its 64 voices, sixteen at a time, and says so
    u32 voices_next = 0, voices_mails = 1;
    u32 parts_left = 0, out_left = 0, out_right = 0, out_volume = 0;

    u16 to_dsp_high(System &) const { return to_dsp_top & 0x7FFF; }  // (mail is always taken at once)
    u16 from_high(System &) { return out.empty() ? last >> 16 & 0x7FFF : out.front().v >> 16 | 0x8000; }
    u16 from_low(System &s);
    void send(System &s, u32 mail, bool interrupt);
    void control(System &s, u16 was, u32 v);
    void mail(System &s, u16 low);
    void start(System &s, bool back = false);  // back: it had begun before, and goes on
    u32 voices_at = 0, effects_at = 0;
    struct Voice {
        u32 at = 0, block = ~0u;  // the next sample; the block of sixteen in `samples`
        s32 h1 = 0, h2 = 0;
        s16 samples[16]{};
        u32 phase = 0;  // 4096ths
        float last[4]{}, fir[32]{}, iir[4]{}, gain_x = 0, gain_y = 0, back[32]{};
    } voices[64];
    u16 masks[4]{};         // which of them the program said, from the top bit down
    u32 effect_part[4]{};
    float effect_last[4][8]{};
    u32 generation = 0;     // of OWN's programs: 0 the early ones, 1, or 2, that has a filter for what is placed behind
    float around[2][80]{}, fx_around[2][80]{}, around_was[2][4]{};  // it's heard a part later
    float chorus[160]{};
    u32 chorus_at = 150 << 16, chorus_half = 0, chorus_left = 0;
    bool chorus_slow = true;
    float by_pace[64][4]{}, by_place[128]{};
    s16 waves[256]{};
    s16 predict[16][2]{};
    u32 noise = 1;
    void own_tables(System &s, u32 a, u32 b);
    void ax_list(System &s, u32 at);
    u32 ax_quiet = 0;  // how far down AX's compressor has it
    bool ax_early = false;  // the Wii's first AX: another numbering of the commands, and voices with other places
    // The GameCube's: how long its voices are, which tells its three kinds. C0: the first; C4: with a low pass filter, and a bit for each bus a
    // voice goes to and for each whose volume moves; D0: the last, whose filter is there and never used
    u32 ax_voice = 0;
    // AX's list is worked through beside the program, which is told a while later, as the sound processor would have taken
    bool mixing = false;
    u64 list_job = 0;
    void mixed(System &s, bool tell = true);
    u32 asked = 0;          // so many times whether it's done
    void mixed_yet(System &s);
    void own_list(System &s);
    void early(System &s, u32 mail);
    void own_part(System &s);
    void event(System &s);
    void joy_key(System &s, u32 at);
    // A test of the PC's runner (pc/dsp_real.cpp): AX's own program run beside this, to compare what each leaves in memory
    struct Beside {
        virtual void begins(System &s, u32 code, u32 size, u32 at) = 0;
        virtual void list(System &s, u32 at, u32 size) = 0;  // before what's here does it
        virtual void done(System &s, u32 at, u32 size, const std::vector<u32> &voices, u32 voice_size) = 0;
    };
    static inline Beside *beside = nullptr;
};
