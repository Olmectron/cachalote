// The Wii's second processor (Hollywood's) with the system that runs on it, at a high level: programs send it requests.
#pragma once
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "store.h"
#include "system.h"

struct System::Ipc {
    u32 regs[0x100]{};
    std::deque<u32> replies;  // requests answered, to hand back one at a time
    void boot_state(System &s);
    u32 read(System &s, u32 r);
    void write(System &s, u32 r, u32 v);
    void event(System &s);
    void request(System &s, u32 addr);
    void answer(System &s, u32 addr, s32 result, u32 us = 50);  // (so long after)
    void restart(System &s, u32 version);
    static std::vector<u8> about(System &s, u64 from);  // what a partition of the disc says of itself (its TMD); from 0: the game's
    u32 starting = 0;         // the version of the system that's starting instead of the one there was
    using Vectors = std::function<std::pair<u32, u32>(u32)>;  // each one's address and length
    struct Open { std::string name; u32 at = 0, mode = 0; bool file = false; };
    std::set<std::string> missing;  // what was asked for and isn't here
    std::map<u32, Open> devices;  // and files, by number
    struct Content { u32 index, at; };
    std::map<u32, Content> contents;  // the open ones of an installed title

    // ---- nand.cpp
    struct Node { bool dir = false; u8 rights[4]{3, 3, 3, 0}; u16 group = 0; u32 owner = 0; Blocks data; };
    std::map<std::string, Node> nodes;  // by their whole paths
    std::string file;                   // where it's kept
    bool dirty = false;
    static bool kept(const std::string &name) { return name.compare(0, 5, "/tmp/"); }  // (the console empties that folder when it starts)
    void touch(const std::string &name) { if (kept(name)) dirty = true, quiet = 0; }
    std::atomic<bool> not_written = false;  // the last time: once more
    struct Reading { u32 request; u64 job; u32 bytes; std::shared_ptr<std::atomic<bool>> right; };
    std::deque<Reading> reading;        // the disc's requests on their way
    void disc_event(System &s);
    void disc_next(System &s);
    u32 quiet = 0;                      // fields since the last change
    void make_dirs(const std::string &path);
    void open_nand(System &s);
    void save_nand(Worker &worker);
    std::map<std::string, Node> written;  // what the file has, and up to where it's good: the worker's, once the program goes
    u64 good = 0;
    static bool read_nand(const std::string &path, std::map<std::string, Node> &to, u64 &good);
    static std::vector<u8> changes(const std::map<std::string, Node> &from, const std::map<std::string, Node> &to);
    static bool write_whole(const std::string &path, const std::map<std::string, Node> &nodes, u64 &good);
    s32 fs_open(u32 &fd, const std::string &path, u32 mode);
    s32 fs(System &s, u32 what, u32 in, u32 in_size, u32 out, u32 room);
    s32 fs_vectors(System &s, u32 what, u32 ins, u32 outs, const Vectors &vec);
    s32 fs_file(System &s, Open &f, u32 cmd, u32 a0, u32 a1, u32 out, u32 room);

    // ---- bluetooth.cpp
    struct Remote {
        enum { AWAY, CALLING, OPENING, FIRST, SECOND, HERE } state = AWAY;  // (FIRST, SECOND: which of its channels is being opened)
        u32 wait = 0;                                     // two hundredths of a second
        u32 control = 0, interrupt = 0, other = 0;        // the console's ends of its channels
        u32 ready = 0, unused = 0;                        // which are agreed on: bits 0 and 1 by the console, 2 and 3 by the remote
        u8 id = 0, mode = 0x30, lights = 0;
        bool often = false, changed = false, tell_state = false, camera_on = false, rumble = false;
        WiiPad::Plugged plugged = WiiPad::NONE;
        bool secret = false;                              // what's plugged in speaks in cipher, by these two
        u8 add[8]{}, flip[8]{};
        WiiPad pad;
        u8 eeprom[0x2000]{}, extension[256]{}, camera[256]{}, speaker[256]{}, motion[256]{};
        u8 woken = 0;                                     // its Motion Plus: 0 asleep, 4 alone, 5 with a Nunchuk behind it, 7 with a Classic Controller
        bool behind = false;                              // whose turn it was
        u32 away = 0;                                     // two hundredths of a second until what's behind it is said to be there again
        u32 preparing = 0;                                // two hundredths of a second until it can be asked whether it's a real one
        // its speaker: what's still to be heard, and where in it
        bool speaks = false, silent = false, going = false;
        s32 level = 0, step = 127;
        std::deque<s16> sound;
        u32 part = 0;
        s16 now = 0;
    };
    struct Want { u32 request, to, room; };
    struct {
        std::deque<Want> want_events, want_data;
        std::deque<std::vector<u8>> events, data;
        u8 scan = 0;
        Remote remotes[4];
    } bt;
    Remote *by_address(const u8 *a);
    Remote *by_handle(const u8 *a);
    u8 handle_of(const Remote &r) const;
    std::vector<u8> address_of(const Remote &r, std::vector<u8> before, std::initializer_list<u8> after);
    void bt_send(System &s, Remote &r, u32 channel, const std::vector<u8> &v);
    void bt_signal(System &s, Remote &r, u8 code, u8 id, std::initializer_list<int> v);
    void bt_data(System &s, const u8 *p, u32 n);
    void bt_tick(System &s);
    // ---- remote.cpp
    void remote_send(System &s, Remote &r, std::vector<u8> v);
    void motion_hears(System &s, Remote &r, u32 at, u8 v);
    void remote_hears(System &s, Remote &r, const u8 *p, u32 n);
    void remote_says(System &s, Remote &r, const WiiPad &now);
    void remote_speaks(Remote &r, const u8 *p, u32 n);
    void speakers(s16 *out, u32 n, u32 rate, float gain);  // added to what the television has
    void bt_event(System &s, u8 code, const std::vector<u8> &v);
    void bt_feed(System &s);
    void bt_command(System &s, const u8 *p, u32 n);
    bool bt_request(System &s, u32 request, u32 what, u32 ins, u32 outs, const Vectors &vec, s32 &result);
    s32 es(System &s, u32 what, u32 in, u32 out, const std::function<std::pair<u32, u32>(u32)> &vec);
    s32 drive(System &s, u32 what, u32 in, u32 out, u32 room);
};
