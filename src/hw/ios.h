// The Wii's second processor (Hollywood's) with the system that runs on it, at a high level: programs send it requests.
#pragma once
#include <algorithm>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "../input/feel.h"
#include "store.h"
#include "system.h"
#include "usb.h"

struct System::Ipc {
    static bool party_fix(const System &s) {
        return s.wii && !s.same && s.disc && !s.disc->installed && !memcmp(s.disc->id, "SUPP01", 6);
    }
    std::map<u32, u64> party_due;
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
    // What the titles keep is in a folder of theirs, as Dolphin has it (saves.h): HOME/Wii/title/..., the same for all the games; and the rest in the file
    std::string folder;                 // HOME/Wii; none: all of it is in the file
    std::string own;                    // this game's: "/title/00010000/xxxxxxxx"
    std::set<std::string> looked;       // those that have been brought from there
    std::map<std::string, Node> on_card;  // what's there, as it was read or written: under `folders`
    std::mutex folders;
    std::map<std::string, Node> written_rights;  // the file's, as it was at the start
    bool same_for_all = false;          // other consoles run the same
    static constexpr const char *k_rights = "/=";  // in the file: whose each of those is, and who may, which a folder on a card can't say. By their names, after this
    static bool of_title(const std::string &name) { return name.size() > 24 && !name.compare(0, 11, "/title/0001") && name[24] == '/'; }
    static std::string place(const std::string &name);  // from HOME/Wii on
    void bring(const std::string &name);  // the title's that `name` is of, if it's one's and nobody has asked before
    static void read_title(const std::string &folder, const std::string &title, const std::map<std::string, Node> &file, std::map<std::string, Node> &to);
    bool to_folders();
    bool write_folders(const std::map<std::string, Node> &now);
    // Its file as those before had it, with this title's in it: what goes to other consoles, that play with the same
    static std::vector<u8> whole(const std::string &home, const std::string &saves, const std::string &title);
    static std::string title_of(const Disc *d);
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
        u32 unseen = 0;                                   // and for how many nobody has asked what its camera sees
        u32 preparing = 0;                                // two hundredths of a second until it can be asked whether it's a real one
        // its speaker: what's still to be heard, and where in it
        bool speaks = false, silent = false, going = false;
        s32 level = 0, step = 127;
        std::deque<s16> sound;
        u32 part = 0;
        s16 now = 0;
        std::deque<s16> to_feel;                          // the same, for the hand that holds it
        bool humming = false, felt = false;
        Hum hum;
        u32 pace() const { const u32 every = speaker[3] | speaker[4] << 8; return std::clamp(every ? 12000000 / every : 6000, 2000u, 12000u); }  // samples a second
        float loud() const { return std::min(1.0f, speaker[5] / (speaker[2] == 0x40 ? 255.0f : 64.0f)); }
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
    void remote_speaks(Remote &r, const u8 *p, u32 n, bool to_hear, bool to_feel);
    void remote_feels(System &s, u32 k);
    void speakers(s16 *out, u32 n, u32 rate, float gain);  // added to what the television has
    void bt_event(System &s, u8 code, const std::vector<u8> &v);
    void bt_feed(System &s);
    void bt_command(System &s, const u8 *p, u32 n);
    bool bt_request(System &s, u32 request, u32 what, u32 ins, u32 outs, const Vectors &vec, s32 &result);
    // ---- usb.cpp
    struct Usb {
        enum Why { COMES, ANY, GOES, CHANGE };                 // this one, any of a class, or this one goes; or the list is another
        struct Thing { std::unique_ptr<UsbDevice> is; bool here = false; };
        struct Wait { u32 request; Why why; u16 vendor, product; u32 thing, to, room; };
        struct Flow { u32 request, thing; u8 end; u32 pieces, sizes, data; u64 over; };  // a thousandth of a second each piece; when it's done
        std::vector<Thing> things;
        std::vector<Wait> waits;
        std::vector<Flow> flows;
        bool told = false;                                     // the list as it is
    } usb;
    bool usb_opens(const std::string &name);
    void usb_closed(System &s, const std::string &name);
    void usb_ends(System &s, u32 thing, int end);
    void usb_answers(System &s, s32 with, const std::function<bool(const Usb::Wait &)> &which);
    void usb_look(System &s);
    void usb_list(System &s);
    void usb_flows(System &s, Usb::Flow f);
    void usb_next(System &s);
    void usb_event(System &s);
    bool usb_request(System &s, const std::string &name, u32 request, const u8 *m, s32 &result);
    s32 es(System &s, u32 what, u32 in, u32 out, const std::function<std::pair<u32, u32>(u32)> &vec);
    s32 drive(System &s, u32 what, u32 in, u32 out, u32 room);
};
