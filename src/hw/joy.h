// Game Boy Advances on the controller ports, by the cable the GameCube had for them. Whoever runs them (a JoyLink: hw/joy_gba.cpp has the
// one for other consoles and for this one's own; tests bring theirs) does it on a thread of its own, so that the program only waits when it
// asks one something. Everything asked of the link is asked from that thread, one thing after another.
#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "worker.h"

// What each port has. It can change while the program runs, as cables came and went
struct JoyPlan {
    enum What : u8 { NOBODY, AWAY, HERE };  // AWAY: another console's, HERE: this one runs it, and shows it
    What port[4]{};
    bool wireless = true;                   // how the others come: from console to console, or by the network they are on
    std::string cartridge[4];               // the files of those HERE, "" for none: a game may send them a program of its own
    bool operator==(const JoyPlan &) const = default;
    u32 mask(What w) const { u32 m = 0; for (u32 k = 0; k < 4; k++) if (port[k] == w) m |= 1 << k; return m; }
    u32 mask() const { return mask(AWAY) | mask(HERE); }
};
// Times are in cycles of an Advance's processor, 16777216 a second, from the start of the program; never less than the one before
struct JoyLink {
    virtual ~JoyLink() = default;
    virtual void field(u64 t) = 0;         // once a field, also while there's nobody
    virtual void run(int port, u64 t) = 0;  // up to there
    virtual bool there(int port) = 0;
    virtual int command(int port, u64 t, const u8 *out, int out_n, u8 *in) = 0;  // the answer's length, 5 bytes at most. 0: none
    virtual std::string said() = 0;        // something to tell the player, once
    // Those HERE: what's held (as gbx has it), the picture of 240x160, R lowest (null: there's none), and the sound since the last time, 48 kHz
    virtual void plan(const JoyPlan &) {}
    virtual void keys(int port, u32 held) { (void)port, (void)held; }
    virtual const u32 *picture(int port) { (void)port; return nullptr; }
    virtual int sound(int port, s16 *stereo, int most) { (void)port, (void)stereo, (void)most; return 0; }
};
// The link with Toronja Loader's Advance. Null if it isn't in this build
JoyLink *new_gba_link();
extern const bool k_gba;

struct Joy {
    static constexpr u32 W = 240, H = 160;
    Joy(JoyLink *l, const JoyPlan &p, bool background) : link(l) { worker.background = background, worker.starts = plat_joy_starts, worker.waited = &g_spent.joy, change(p); }
    ~Joy() { worker.finish(); }
    bool there(u32 port) const { return here >> port & 1; }
    void field(u64 t);
    void run(u64 t);                                              // if it has nothing else to do
    void still() { if (!waiting) post([this, t = last] { link->field(t); }); }  // the program is stopped, and nobody is to think it's gone
    void command(u32 port, u64 t, const u8 *out, u32 n);          // gets there at t
    bool answers() { return worker.ended(asked); }
    u32 answer(u8 *in) { return worker.wait(asked), memcpy(in, answered, 5), answered_n; }
    std::string said();
    void settle() { worker.finish(); }                            // what was asked is done
    // ---- those on this console
    void change(const JoyPlan &p);
    void press(u32 port, u32 held) { pressed[port] = held; }      // from the next field on
    bool picture(u32 port, std::vector<u32> &to);                 // the last one, if it's another than the last time
    void hear(s16 (*to)[2], u32 n, float loud);                   // n more of their sound at 48 kHz, over what's there

private:
    std::unique_ptr<JoyLink> link;
    std::atomic<u32> ports = 0;    // where there can be one
    std::atomic<u32> here = 0;     // who's there, a bit each
    std::atomic<u32> waiting = 0;  // jobs
    std::atomic<u32> pressed[4]{};
    u64 last = 0, asked = 0, field_job = 0;
    u8 answered[5]{};
    u32 answered_n = 0;
    std::mutex mutex;              // of the words and the pictures
    std::string words;
    struct Seen { std::vector<u32> px; bool fresh = false; } seen[4];
    struct Heard {                 // filled by the worker, emptied by whoever plays the program's sound
        static constexpr u32 ROOM = 1 << 13, READY = 1600, MOST = 4800;
        s16 ring[ROOM][2];
        std::atomic<u32> head = 0, tail = 0;
        bool going = false;
    } heard[4];
    Worker worker;                 // (the last: it ends before the rest goes)
    u64 post(std::function<void()> f) { return waiting++, worker.post([this, f = std::move(f)] { f(), waiting--; }); }
};
