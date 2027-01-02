// The console around the processor: its memory, its time and its registers. One System is one console running one program.
#pragma once
#include <functional>
#include <atomic>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "../disc/disc.h"
#include "../input/language.h"
#include "../input/wii_video.h"
#include "miis.h"
#include "saves.h"
#include "still.h"
#include "store.h"
#include "stream.h"
#include "worker.h"
#include "../ppc/translate.h"

struct Gx;
struct Feeder;
struct Joy;

// the processor interface's interrupts (PI_INTSR, PI_INTMR)
enum : u32 {
    INT_ERROR = 1 << 0, INT_RSW = 1 << 1, INT_DI = 1 << 2, INT_SI = 1 << 3, INT_EXI = 1 << 4, INT_AI = 1 << 5, INT_DSP = 1 << 6, INT_MEM = 1 << 7,
    INT_VI = 1 << 8, INT_PE_TOKEN = 1 << 9, INT_PE_FINISH = 1 << 10, INT_CP = 1 << 11, INT_IPC = 1 << 14,
};

struct Pad {  // a standard controller, as the serial interface sends it
    enum : u16 { LEFT = 1, RIGHT = 2, DOWN = 4, UP = 8, Z = 0x10, R = 0x20, L = 0x40, A = 0x100, B = 0x200, X = 0x400, Y = 0x800, START = 0x1000 };
    bool connected = false;
    u16 buttons = 0;
    u8 x = 128, y = 128, cx = 128, cy = 128, l = 0, r = 0;
    u8 c = 0;  // a Nintendo 64's four yellow buttons: 1 up, 2 down, 4 left, 8 right
};

struct WiiPad {  // a Wii Remote, and what's plugged into it
    enum : u16 { LEFT = 0x100, RIGHT = 0x200, DOWN = 0x400, UP = 0x800, PLUS = 0x1000, TWO = 1, ONE = 2, B = 4, A = 8, MINUS = 0x10, HOME = 0x80 };
    enum : u16 { C_RIGHT = 0x8000, C_DOWN = 0x4000, C_L = 0x2000, C_MINUS = 0x1000, C_HOME = 0x800, C_PLUS = 0x400, C_R = 0x200, C_ZL = 0x80, C_B = 0x40, C_Y = 0x20, C_A = 0x10, C_X = 8, C_ZR = 4, C_LEFT = 2, C_UP = 1 };
    enum Plugged : u8 { NONE, NUNCHUK, CLASSIC };
    bool connected = false, pointing = false, c = false, z = false;
    Plugged plugged = NONE;
    u16 buttons = 0, classic = 0;                   // classic: a Classic Controller's
    float point_x = 0, point_y = 0;                 // where it points: -1 to 1 over the screen, up is more
    float lean_x = 0, lean_z = 1;                   // which way is up for it: to its left, and its top
    float near = 0;                                 // how much closer to the screen than usual it is, in metres
    float stick_x = 0, stick_y = 0;                 // the Nunchuk's, or the Classic Controller's left one
    float right_x = 0, right_y = 0;                 // and its right one
    float force[3]{0, 0, 1}, nunchuk_force[3]{0, 0, 1};  // in g, to the left, back and up: at rest, face up
    float turn[3]{};                                // turns a second, for its Motion Plus: its front up, its top to the right, its front to the left
    bool sensing = false;                           // told, not said: that Motion Plus is being used
    bool blind = false;                             // told too: that nobody asks what its camera sees
};

struct Picture {  // what the video interface shows
    u32 addr = 0, stride = 0, width = 0, height = 0;  // in the external frame buffer: YUYV, stride in bytes
    bool on = false;
};

// what a platform gives: the PC's runner (pc/) or the console's program (switch/)
struct Feel;
struct Host {
    std::function<void(const Picture &)> present;            // once a field
    std::function<void(const s16 *stereo, u32 frames, u32 rate)> sound;
    std::function<void(int port, Pad &)> pad;
    std::function<void(int number, WiiPad &)> wii_pad;
    std::function<void(int player, const Feel &)> feel;      // what that one's controller does in their hands (input/feel.h): while it does something, and once when it stops
    std::function<void(const char *text, u32 n)> console;    // what programs write to the serial console
    std::function<bool()> late;                              // little is left of this field's time here (gives_way); none: never
    // The drive takes longer than any console's would: something to do until `over` says it isn't so, with the program's time standing still
    std::function<void(const std::function<bool()> &over)> stands;
    s64 clock = 0;                                           // the time it starts at, in seconds since 1970; 0: now's
    s64 ahead = 0;                                           // and what the clock on the wall is ahead of Greenwich's, for now's
    std::vector<Mii> miis;                                   // the console's, for the programs that ask for them; none: some of our own
    const u16 *letters = nullptr;                            // 16x16, a bit a point, from 0 on: what the console's own are made with (rom_font.cpp)
    std::string saves;                                       // a folder for memory cards, settings and the Wii's memory; none: nothing kept
    std::string home;                                        // where GC and Wii are, with each game's saves as Dolphin has them (saves.h); none: they're in `saves`, all in one file
};

std::vector<u8> rom_font(const u16 *letters, bool further);

namespace codes { struct Book; }
struct Search;
inline u32 languages_of(const Disc &d) { return language::offered(d.wii ? language::WII : language::GAMECUBE, d.id[3]); }  // the player's console could be put in (input/language.h)
struct System;
// The same program on several consoles, step by step alike (net/together.h). What isn't the same on all of them, whoever asks for it, goes by here
struct Same {
    virtual ~Same() = default;
    virtual void field(System &s) = 0;           // a field begins: its controllers, Host::pad's and Host::wii_pad's. It may wait for the others
    virtual u32 peek(System &s, u32 at) = 0;     // a pixel read back: each console's chip draws it its own way
};

// Another console in the place of this one's program (n64/deck.h): the renderer, the controllers and the sound are this one's
struct OtherConsole {
    virtual ~OtherConsole() = default;
    virtual void field() = 0;            // to its next picture
    virtual double seconds() const = 0;  // how long a field of its takes
};

struct System {
    explicit System(bool wii);
    ~System();
    Cpu cpu{};
    Code code;
    const bool wii;
    std::unique_ptr<OtherConsole> other;  // set: nothing of its own runs
    u8 *mem = nullptr;     // Cpu::mem
    u8 *aram = nullptr;    // the GameCube's 16 MB of audio memory
    Gx *gx = nullptr;
    Feeder *feeder = nullptr;
    Gx &gx_now();          // with all that was sent to it read: it may be another core's until then
    Disc *disc = nullptr;
    // A game on more than one disc: the next of them, after the one that's in; null: there's none. Asked on the reader's thread, when the program stops
    // the drive's motor, as it does to ask for another. The cover opens by itself then, and closes over that one
    std::function<std::unique_ptr<Disc>(const Disc &now)> other_disc;
    std::unique_ptr<Disc> changed, coming;  // the one that's in, if it isn't the first; and what `other_disc` said
    void change_disc();
    bool cover_open() const { return di[1] & 1; }
    Host host;
    bool reference = false;  // instructions one by one (ppc_step), not translated: the PC's way, and the check's
    bool quit = false, again = false, lost = false;  // the program is over; it asked to be started again; it ended up where there's no program
    Same *same = nullptr;    // (set before it starts)
    bool settled() const;    // nobody else is writing in memory now, and all consoles would say the same

    // ---- time, in processor cycles
    u32 hz() const { return wii ? 729000000 : 486000000; }
    u64 took(s32 instructions) const { return instructions + (instructions * (u64)cpu.slower >> 8); }  // (never below 0)
    u64 time() const { return cpu.now + took(cpu.slice - cpu.cycles); }
    enum Event { E_VIDEO, E_BEAM, E_SHOW, E_DEC, E_AUDIO, E_DISC, E_SERIAL, E_EXI, E_SAMPLES, E_IPC, E_DSP, E_REMOTE, E_PE, E_MIXED, E_LAN, E_COVER, E_ARAM, E_MIC, E_USB, EVENTS };
    static constexpr u64 NEVER = ~0ull;
    u64 at[EVENTS];
    void schedule(Event e, u64 in);  // cycles from now
    void run_until(u64 t);
    void tell_state();
    void count_slow();
    void tell_slow();
    void run_frame();                // to the next field

    // ---- programs
    bool load_dol(const u8 *file, size_t size);  // a DOL or an ELF file
    bool boot_disc();
    void boot_state();                           // what the system's start leaves behind in low memory
    void translate_all();
    bool translate_more();  // a piece of code that hasn't been needed yet, a thousandth of a second: for when there's time. False: there's none                        // the program's text, before it runs

    // ---- the processor's side
    void exception(u32 vector);
    void update_interrupts();
    void irq(u32 bit, bool on);
    u32 paged(u32 addr);  // where it is, for one past the memory
    u32 read(u32 addr, u32 size);
    u32 list_status(bool taken);  // the command processor's; taken: with whether all of it was read
    void write(u32 addr, u64 v, u32 size);
    void code_changed(u32 addr);
    void code_forgotten();  // none was told, any may have
    void end_slice();
    void end_slice_at(u64 t);  // no later than then

    u8 *ram(u32 addr) const { return mem + (addr & PHYS); }
    // As the chips beside the processor have it: the GameCube's have 26 lines for it, and programs leave anything above those
    u32 bus(u32 addr) const { return addr & (wii ? 0x1FFFFFFF : 0x03FFFFFF); }
    bool is_ram(u32 addr, u32 n = 1) const {
        const u32 p = addr & PHYS;
        return p + n <= 0x01800000 || (wii && p >= 0x10000000 && p + n <= 0x14000000);
    }

    struct Range { u32 lo, hi; };
    std::vector<Range> text;
    bool text_gone = false;  // it isn't what it was: another program may start
    bool new_tables = false; // it has page tables of its own now: everything's translated again, to look at more addresses (translate.h)
    u32 nowhere = 0;         // how many times it went on where there's no memory
    bool another_program();  // of the disc's, at its start
    bool a_module(u32 pc);   // of the program's, with that address in its code: all of it is translated
    struct Making { Whole whole; u64 job = 0, since = 0; u32 id = 0; };
    std::deque<std::unique_ptr<Making>> making;  // or is being, on `aside`
    bool drop_pieces(u32 lo, u32 hi);            // of that code. False: it's inside the program's own
    void modules_made();
    // Where they begin; which one was there; how many times what was in it was changed, for as long as it's there, and in which field the last time; and for
    // how many fields it's then made by pieces
    struct Lost { u32 id = 0, times = 0; u64 at = 0; u32 rest = 600; };
    std::unordered_map<u32, Lost> modules_lost;
    u32 module_at(u32 lo) const;  // which one has code that begins there; 0: none
    void module_lost(u32 lo, u32 id, u32 times = 1);
    struct Start { u64 at; u32 size, entry; bool packed; };
    std::vector<Start> starts;  // of each of the disc's programs: its place there, its size if it's packed, and where it starts
    const Disc *starts_of = nullptr;
    u32 entry = 0;
    u32 frames = 0;
    FILE *trace = nullptr;  // with the reference: every call, indented by the stack's depth
    // Of a program's threads, the one that draws; and how long those after it have had this field
    u32 drawer = 0, drawer_seen = 0, gave_way = 0;  // (gave_way: slices so far)
    u64 behind = 0, behind_since = 0;
    void look_for_drawer();
    bool gives_way();
    bool idle = false;  // the last slice was given up by a loop waiting for something
    Still still;
    bool chip_waits = true;  // false: if the program has something else to do, it's told of the end of drawing when that was read, a bit late

    // Cheats and patches (mods/codes.h): the book's that are on, from the next field. Before the program is translated, what they put in its code is translated with it
    void use_codes(const codes::Book &b, bool on);
    Search &search();  // of its memory
    struct Mods;       // mods.h
    std::unique_ptr<Mods> mods;

    // ---- the units
    u32 pi_cause = 0x10000, pi_mask = 0, pi_reset = 5, fifo_base = 0, fifo_end = 0, fifo_write = 0;
    std::vector<u8> pipe;             // what the processor wrote to the graphics FIFO in this slice
    void flush_pipe();
    void cp_run();
    void cp_interrupts();
    u16 cp[0x40]{};                   // the command processor's registers
    u32 cp32(u32 r) const { return cp[r / 2] | cp[r / 2 + 1] << 16; }
    void set_cp32(u32 r, u32 v) { cp[r / 2] = v, cp[r / 2 + 1] = v >> 16; }
    bool cp_at_break = false;
    u16 pe[0x20]{};
    void pe_event(bool finish, u32 token);
    // What the graphics chip will tell, in its order: when it gets there it has worked `cost` cycles more, after what it was doing
    struct PeEvent { u64 at; bool finish; u32 token; u64 job, cost, asked; };  // job: the reader's, which has it; asked: when
    std::deque<PeEvent> pe_waiting;
    u64 pe_busy = 0;  // until then
    u64 pe_late = 0;  // how long the first of them is late
    bool cut = false; // the slice was ended by us
    void pe_later(bool finish, u32 token, u64 cost);
    void pe_told();
    struct { u64 at = 0; u32 times = 0, token = 0, by[10]{}; bool over = false; u32 all = 0; } asked;  // the last to read the token (by: r3 to r12), whether that ended the slice, and how many did
    void asked_again();
    // For a program this console can't keep up with, the processor is made slower (Cpu::slower)
    struct { u64 real = 0; double work = 0, waits = 0; u32 asked = 0, fields = 0; bool on = false; } pace;  // (real: when this field began. The host adds to it what it sleeps)
    void keep_up();
    // A program with two frame buffers can go in two ways. It draws a picture as soon as it's made, which is over before the field is, and waits for the next one;
    // or the chip got there late once, the other buffer is still seen until the field's end, and from then on each is drawn while the next is made. It goes
    // on as it began. The first way leaves this console waiting for its own reader with nothing else to do; so if there's no time for that, one end of the
    // drawing is told after the next field has begun, as if the chip had been late. It's one picture that's seen twice, and six milliseconds less a field
    struct {
        bool due = false, looks = false, never = false;  // the next end is to be late; one was, and it's being seen what for
        u32 fields = 0, tries = 0;                        // since the last one, and those that weren't good for anything
        u64 waited = 0;                                   // ticks, in this field, for an end of a picture that wasn't begun with the field, with nothing else to do
        double waits = 0, before = 0;                     // of a field's time, and how much it was before it
    } late_end;
    void look_at_ends();
    u64 next_field() const;  // when it begins

    u16 vi[0x40]{};
    u32 vi_line = 1;
    u64 vi_line_at = 0;
    void video_event();
    void beam_event();
    u32 vi_lines() const;
    u64 vi_line_time() const;
    u32 now_1970() const;          // the clock's time, in seconds since 1970
    double field_seconds() const;  // how long a field takes: 1/50 or 1/60
    u64 frame_time() const { return vi_lines() * vi_line_time(); }

    u32 si[0x40]{};
    Pad pads[4];
    std::unique_ptr<Joy> joy;  // Game Boy Advances on some of the ports, if there are
    wii_video::Preferences video_prefs;
    bool wide = true;          // a Wii's television is 16:9: its settings say so, and programs look there once, as they start
    u32 language = language::ENGLISH;  // the one its settings say. The same: once, as they start
    void speak(u32 l);         // before it starts
    u32 languages() const { return disc ? languages_of(*disc) : 0; }
    bool quick = false;        // one that shows 50 pictures a second has as many as the others, each of its lines that much shorter
    bool widen = false;        // a GameCube's scenes are drawn wider: the program isn't to leave out what's at the sides
    void widen_program();
    void set_widen(bool on);   // at any time: the player chose another shape
    std::vector<u32> measured; // the objects that say what's seen, those there were lately
    int joy_port = -1;         // the one that is being asked something
    u64 joy_late = 0;          // how long its answer has been waited for with the program going on
    u64 joy_time(u64 t) const { return ((t / hz()) << 24) + ((t % hz()) << 24) / hz(); }  // in an Advance's cycles
    void serial_poll();
    void show();  // the field's picture, and then the controllers
    void goes_on();  // the chip, with what it was given meanwhile. (By whoever shows the picture, if there's something else to wait for)
    bool at_retrace();  // not yet: the program's still at what it does at a field's beginning
    bool shown = true;
    static constexpr u32 LAST_LINES = 13;
    u32 put_off = 0;    // lines it was waited for, in this field
    void picture_copied(u32 to);  // the program told the chip to copy a picture there, to be seen
    bool awaited() const { return one_place && copied_in != frames; }
    bool one_place = false;       // the last two were to the same
    u32 copied_to = 0, copied_in = 0;  // the last one's, and its field
    void serial_done();
    void serial_transfer();
    void si_interrupts();

    struct Exi { u32 csr = 0, mar = 0, len = 0, cr = 0, data = 0; } exi[3];
    std::unique_ptr<struct Lan> lan;  // the network adapter, if it has one: lan.h
    void lan_on(struct Wire &w);
    u32 exi_command = 0, exi_pos = 0;  // the clock, settings and console chip on channel 0
    u8 sram[64]{};
    std::string exi_text;
    std::vector<u8> letters;  // the chip's, once asked for; laid out for a program that adds half their width (rom_font.cpp)
    bool letters_further = false;
    bool reads_copies = false;  // the program reads the frame buffer's copies itself: they're written to the memory too (gx/render.cpp)
    void exi_transfer(u32 ch);
    void exi_select(u32 ch, u32 old);
    void exi_interrupts();
    u32 exi_rom(u32 v, u32 bytes, bool write);
    struct Card {
        std::vector<u8> data;  // empty: no card
        std::string path;
        InPlace file;           // the keeper's, once the program goes
        std::unique_ptr<saves::Card> folder;  // the same; it, or that file
        u8 command = 0, status = 0x41;
        u32 pos = 0, addr = 0;
        bool writing = false, interrupt = false, dirty = false;
        u32 quiet = 0;  // fields since the last write
    } cards[2];
    std::unique_ptr<struct Mic> mic;  // the microphone, in the second card's place: mic.h
    bool microphones = true;          // and whether a Wii has its own plugged in (usb.cpp): change them by plug_in()
    void plug_in(bool yes);
    u8 card_byte(Card &c, u8 v);
    void card_open(u32 n);
    static std::function<std::map<std::string, std::vector<u8>>()> kept(const std::string &home, const Disc &d);  // what gives a game's saves in one file, as they go to other consoles
    void card_save(u32 n);

    u32 di[10]{};
    void disc_command();
    void cover_event();
    u32 di_error = 0;     // what the drive says when it's asked
    u64 cover_job = 0;
    void di_interrupts();
    DiscSound disc_sound{worker};  // (it's asked for after what the program reads)

    u32 ai_control = 0, ai_volume = 0, ai_count = 0, ai_when = 0;
    u64 ai_since = 0;
    u32 ai_samples() const;
    void ai_schedule();

    u16 dsp_control = 0, dma_length = 0, ar_mode = 1, ar_size = 0, ar_refresh = 156;
    u32 dma_start = 0, dma_at = 0, dma_left = 0, ar_mem = 0, ar_addr = 0, ar_count = 0;
    void audio_event();
    void dsp_interrupts();
    void aram_dma();
    struct Dsp;
    Dsp *dsp;  // the sound processor, at a high level (hw/dsp.cpp)
    u32 mem_regs[0x40]{};
    u32 di_break = 0;

    u64 dec_at = NEVER;   // when the decrementer passes 0
    u32 dec_value = 0;
    u64 dec_since = 0;
    bool dec_pending = false;

    struct Ipc;
    Worker worker, keeper;  // one reads the disc, the other writes what's kept
    Worker aside;           // and this one translates what's large (a_module)
    Worker mixer;           // the sound processor's work (Dsp::mixed)
    u64 disc_job = 0;
    u64 slow_job = 0, slow_since = 0;
    void drive_waits(u64 job);  // the drive's answer was due, and what it reads isn't here yet
    std::atomic<bool> card_not_written[2]{};  // the last time: once more
    std::atomic<bool> disc_failed = false;
    bool disc_when_read = false;  // the drive answers when the reading's done, whenever that is, and the program goes on meanwhile; otherwise in its time, the same always
    bool remotes_felt = true, motors = true;  // what Host::feel is told: the remotes' speakers, and the controllers' motors
    bool motor[4]{}, felt[4]{};               // a GameCube's: which are on, and which were
    float remotes_loud = 0.6f;  // the remotes' speakers, beside the television's; 0: silent
    Ipc *ipc = nullptr;   // the Wii's second processor and its system, at a high level (hw/ios.cpp)
};

System &system_of(Cpu &c);  // (Cpu is System's first member)
