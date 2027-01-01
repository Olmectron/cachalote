// The Nintendo 64 around its processor: its memory, its time, its chips' registers and what's plugged into it. One Machine is one console with one cartridge.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "cpu.h"
#include "rom.h"

namespace n64 {

struct Gfx;       // gfx.h: what the graphics microcodes and the RDP do
struct Rsp;       // rsp.h: the coprocessor's own programs, translated
struct Code;      // translate.h
struct GbCart;    // gb.h: a Game Boy's cartridge in a Transfer Pak

enum : u32 { MI_SP = 1, MI_SI = 2, MI_AI = 4, MI_VI = 8, MI_PI = 16, MI_DP = 32 };

struct Pad {
    enum : u16 { A = 0x8000, B = 0x4000, Z = 0x2000, START = 0x1000, UP = 0x800, DOWN = 0x400, LEFT = 0x200, RIGHT = 0x100, L = 0x20, R = 0x10, C_UP = 8, C_DOWN = 4, C_LEFT = 2, C_RIGHT = 1 };
    bool connected = false;
    u16 buttons = 0;
    s8 x = 0, y = 0;  // right and up are more: 80 or so at most
};
enum class Pak : u8 { NONE, MEMORY, RUMBLE, TRANSFER, BOTH };  // BOTH: a Rumble Pak and a Controller Pak, each to who looks for it

struct Frame {  // what the video interface shows
    bool on = false;
    u32 origin = 0, width = 0;     // width: of the memory's rows, in points
    u32 bytes = 2;                 // of a point
    float x = 0, y = 0;            // where it begins there
    float w = 320, h = 240;        // how much of it is seen
    float left = 0, top = 0, right = 1, bottom = 1;  // where on the television's picture, 640 by 480 or 576 at its most
    bool interlaced = false;
    bool odd = false;              // the field
    u32 status = 0;
};

struct Host {
    std::function<void(const Frame &)> present;             // once a field
    std::function<void(const s16 *stereo, u32 frames, u32 rate)> sound;
    std::function<void(int port, Pad &)> pad;
    std::function<void(int port, bool on)> rumble;
    std::function<void(std::function<void()>)> later;       // what may take long and needs no answer: writing files
    std::string saves;                                      // the folder and the name its files begin with; none: nothing's kept
};

struct Machine {
    Machine();
    ~Machine();
    Cpu cpu;                       // (first: machine_of)
    Rom rom;
    Host host;
    u8 *ram = nullptr;             // 8 MB, and a page more that reads past its end come to
    alignas(16) u8 sp_mem[0x2000]{};
    std::unique_ptr<Gfx> gfx;
    std::unique_ptr<Rsp> rsp;
    std::unique_ptr<Code> code;
    bool reference = false;        // instructions one by one, for the tests
    bool start(Rom &&r);           // as when it's turned on
    bool quit = false, lost = false;
    u32 fields = 0;
    void run_field();              // to the next field's picture

    // ---- time, in steps of Count: 46 875 000 a second
    static constexpr u32 HZ = 46875000;
    u32 field_time() const { return rom.fifty ? HZ / 50 : HZ / 60; }
    u64 time() const { return cpu.now + (u32)(cpu.slice - cpu.cycles); }
    enum Event { E_VI, E_SHOW, E_AI, E_PI, E_SI, E_SP, E_DP, E_COMPARE, EVENTS };
    static constexpr u64 NEVER = ~0ull;
    u64 at[EVENTS];
    void schedule(Event e, u64 in);
    void happens(Event e);
    void end_slice();

    // ---- the chips
    u32 mi_mode = 0, mi_intr = 0, mi_mask = 0;
    void irq(u32 bit, bool on);
    u32 sp_mem_addr = 0, sp_dram_addr = 0, sp_status = 1, sp_semaphore = 0, sp_pc = 0, sp_rd_len = 0, sp_wr_len = 0;
    void sp_set_status(u32 v);
    void sp_dma(u32 len, bool to_ram);
    void sp_go();                  // it was let run
    u32 sp_after = 0;              // what its status will have once it's done
    bool sp_runs = false, sp_waits = false, took_up = false;  // waits: for the processor to write its status
    u32 dpc[8]{};
    void dp_list(u32 from, u32 to);  // commands the processor, or a program of the coprocessor's, gave the RDP itself
    bool dp_waits = false;         // the end of a picture is to be told
    u32 vi[16]{}, ai[6]{}, pi[13]{}, ri[8]{}, si[7]{};
    u32 vi_half_line() const;
    void show();
    Frame frame;                   // the last one that was shown
    struct { u32 at = 0, len = 0; } ai_queue[2];
    u32 ai_busy = 0;               // how many of them
    u64 ai_since = 0;
    void ai_start();
    u32 ai_rate() const;
    u64 ai_time(u32 len) const { return (u64)(len / 4) * HZ / std::max(ai_rate(), 1000u); }
    void pi_dma(bool to_ram);
    bool told = false;             // how much memory there is, where the start code leaves it
    u32 cart_read(u32 a, u32 size);
    void cart_write(u32 a, u32 v, u32 size);
    u32 cart_latch = 0;
    u64 cart_latch_until = 0;
    u32 read(u32 physical, u32 size);          // size: 0 to 2
    void write(u32 physical, u32 v, u32 size);

    // ---- what's plugged in (pif.cpp)
    u8 pif_ram[64]{};
    void pif_written();
    void pif_read();
    void joybus(u32 channel, const u8 *tx, u32 n, u8 *rx, u32 m, u8 &status);
    Pak paks[4]{};
    bool rumbling[4]{}, felt[4]{};
    std::unique_ptr<GbCart> gb[4];
    std::vector<u8> mempak[4];     // 32 KB each
    struct { bool on = false; u32 bank = 0; bool access = false, changed = false, turned = false; } transfer[4];
    u8 pak_read(u32 port, u32 a);  // (one of 32 bytes)
    void pak_write(u32 port, u32 a, const u8 *from);

    // ---- what's kept (pif.cpp too)
    std::vector<u8> eeprom, sram;  // sram: or the flash memory's 128 KB
    u8 flash_mode = 0;
    u64 flash_status = 0;
    u32 flash_erase = 0, flash_page = 0;
    u8 flash_buffer[128]{};
    void flash_command(u32 v);
    u32 unsaved = 0;               // what was changed: 1 the eeprom, 2 the sram, 4 and up the paks
    u32 wrote = 0, seen_wrote = 0, quiet = 0, waited = 0;
    void plug(u32 port, Pak, std::unique_ptr<GbCart> = nullptr);  // (before it starts, or later)
    void load_saves();
    void write_saves(bool now);
    bool is_flash = false;
};
inline Machine &machine_of(Cpu &c) { return *(Machine *)&c; }

}  // namespace n64
