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
    bool voices_next = false;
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
        float last[4]{}, fir[20]{}, iir[3]{}, low = 0;
    } voices[64];
    u32 effect_part[4]{};
    float effect_last[4][8]{};
    void ax_list(System &s, u32 at);
    u32 ax_quiet = 0;  // how far down AX's compressor has it
    bool ax_early = false;  // the Wii's first AX: another numbering of the commands, and voices with other places
    // AX's list is worked through beside the program, which is told a while later, as the sound processor would have taken
    bool mixing = false;
    u64 list_job = 0;
    void mixed(System &s, bool tell = true);
    void own_list(System &s);
    void early(System &s, u32 mail);
    void own_part(System &s);
    void event(System &s);
    void joy_key(System &s, u32 at);
};
