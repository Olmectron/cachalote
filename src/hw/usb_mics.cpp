// The Wii's two microphones: Wii Speak, and the one that came with the games to sing.
#include <algorithm>
#include <cstdlib>
#include <map>
#include <utility>

#include "../input/mic.h"
#include "usb.h"

enum : u8 { TO = 0x00, FROM = 0x80, CLASS = 0x20, MAKER = 0x40, INTERFACE = 1, ENDPOINT = 2 };
enum : u8 { GET_DESCRIPTOR = 6, GET_CONFIGURATION = 8, SET_CONFIGURATION, GET_INTERFACE, SET_INTERFACE };
constexpr u16 SHORT = 9 << 12;  // how a piece went: fewer than there was room for

s32 UsbDevice::describe(u16 value, u8 *data, u32 n) const {
    u32 all = 0;
    const u8 *d = about(all);
    if (value >> 8 == 2) d += d[0], all = d[2] | d[3] << 8;
    else if (value >> 8 == 1) all = d[0];
    else if (value >> 8 == 3) {  // its words: which languages they're in, and all the same
        static const u8 languages[4] = {4, 3, 9, 4}, name[] = {22, 3, 'M', 0, 'i', 0, 'c', 0, 'r', 0, 'o', 0, 'p', 0, 'h', 0, 'o', 0, 'n', 0, 'e', 0};
        d = value & 255 ? name : languages, all = d[0];
    } else return -4;
    memcpy(data, d, n = std::min(n, all));
    return n;
}

namespace {
// What both do: they hear so many samples a second, and give those of each thousandth in a piece of its own
struct Listener : UsbDevice {
    using UsbDevice::UsbDevice;
    ~Listener() override { listen(false); }
    u32 rate = 48000, left = 0, loud = 0;  // (left: thousandths of a sample. loud: how much what was heard last is, of 32767)
    bool hears = false;
    void listen(bool yes) { if (hears != yes) hears = yes, mic::listen(yes); }
    void fill(u8 *sizes, u32 pieces, u8 *data, bool high_first) {
        s16 heard[64 * 48];
        for (u32 most; pieces; pieces -= most, sizes += 2 * most) {
            u32 each[64], all = 0;
            most = std::min(pieces, 64u);
            for (u32 k = 0; k < most; k++) left += rate, all += each[k] = left / 1000, left %= 1000;
            if (hears && !silent) mic::read(heard, all, rate); else std::fill_n(heard, all, 0);
            loud = 0;
            for (u32 k = 0; k < all; k++) loud = std::max(loud, (u32)std::min(std::abs((int)heard[k]), 32767));
            const s16 *from = heard;
            for (u32 k = 0; k < most; k++) {
                const u32 room = be16(sizes + 2 * k), n = std::min(room / 2, each[k]);
                for (u32 j = 0; j < n; j++) data[2 * j + !high_first] = from[j] >> 8, data[2 * j + high_first] = from[j];
                put16(sizes + 2 * k, 2 * n | (2 * n < room ? SHORT : 0)), data += room, from += each[k];
            }
        }
    }
};

// Wii Speak. It comes without a program: its library sends it one, by an end of its own, and asks until it says that it runs. Then it has registers, each
// written with its even number and read with the odd one, by a message of five numbers; and it hears, 16, 11 or 8 thousand samples a second, high byte first.
// What the program gives to another end is what the television plays, for it to be taken from what's heard: here nothing comes from there
struct WiiSpeak final : Listener {
    enum : u8 { STATE = 0x00, RATE = 0x02, MUTE = 0x0C, SIGNAL = 0x38 };  // (with its number go two more: what's written; for SIGNAL, where and what)
    static constexpr u8 k_about[] = {18, 1, 0, 2, 0xFF, 0, 0, 64, 0x7E, 5, 8, 3, 0x14, 2, 1, 2, 0, 1,
        9, 2, 48, 0, 1, 1, 0, 0x80, 250, 9, 4, 0, 0, 0, 0xFF, 0, 0, 0, 9, 4, 0, 1, 3, 0xFF, 0, 0, 0,
        7, 5, 0x81, 1, 32, 0, 1, 7, 5, 0x02, 2, 32, 0, 0, 7, 5, 0x03, 1, 64, 0, 1};
    struct Told { u16 v[3]; };
    std::map<u32, Told> registers;
    u8 asked[10]{};              // the last message
    u32 got = 0;                 // of its program
    u8 alternate = 0;
    bool runs = false;
    WiiSpeak() : Listener(0x057E, 0x0308, 0xFF) { rate = 16000; }
    static u32 place(u8 r, u16 where) { return r >= 0x34 && r < 0x3C ? r << 16 | where : r << 16; }
    u16 is(u8 r) const { const auto i = registers.find(place(r, 0)); return i == registers.end() ? 0 : i->second.v[0]; }
    void reset() override { listen(false), registers.clear(), runs = false, got = loud = 0, alternate = 0, rate = 16000; }
    const u8 *about(u32 &n) const override { return n = sizeof k_about, k_about; }
    s32 control(u8 type, u8 request, u16 value, u16 index, u8 *data, u32 n) override {
        (void)index;
        switch (type << 8 | request) {
            case FROM << 8 | GET_DESCRIPTOR: case (FROM | INTERFACE) << 8 | GET_DESCRIPTOR: return describe(value, data, n);
            case FROM << 8 | GET_CONFIGURATION: return n ? *data = 1, 1 : 0;
            case (FROM | INTERFACE) << 8 | GET_INTERFACE: return n ? *data = alternate, 1 : 0;
            case (TO | INTERFACE) << 8 | SET_INTERFACE: alternate = value; [[fallthrough]];
            case TO << 8 | SET_CONFIGURATION: return 0;
            case (MAKER | INTERFACE) << 8 | 0: { const u8 a = alternate; return reset(), alternate = a, 0; }  // its program is thrown away
            case (FROM | MAKER | INTERFACE) << 8 | 6: return n ? *data = runs = got > 0, 1 : 0;
            case (MAKER | INTERFACE) << 8 | 1: return n >= 10 ? memcpy(asked, data, 10), hear(), n : -4;
            case (FROM | MAKER | INTERFACE) << 8 | 2: return n = std::min(n, 10u), memcpy(data, asked, n), n;
        }
        LOG("[usb] Wii Speak: %02x %02x %04x\n", type, request, value);
        return n;
    }
    void hear() {
        const u8 r = asked[1] & 0xFE;
        const Told t{{be16(asked + 2), be16(asked + 4), be16(asked + 6)}};
        if (asked[1] & 1) {
            const auto i = registers.find(place(r, t.v[0]));
            Told now = i == registers.end() ? Told{} : i->second;
            if (r == SIGNAL && i == registers.end()) now = {{t.v[0], (u16)loud, 0}};  // (how loud something is: what's heard, here)
            for (u32 k = 0; k < 3; k++) put16(asked + 2 + 2 * k, now.v[k]);
            return;
        }
        registers[place(r, t.v[0])] = t;
        if (r == RATE) { static const u16 rates[4] = {8000, 11025, 16000, 16000}; rate = rates[t.v[0] & 3]; }
        listen(is(STATE) && !is(MUTE));
    }
    s32 bulk(u8 end, u8 *, u32 n) override { return end == 2 ? got += n, (s32)n : -4; }
    void stream(u8 end, u8 *sizes, u32 pieces, u8 *data) override { if (end == 0x81) fill(sizes, pieces, data, true); }  // (all of what's given is taken)
};

// The one that came with the games to sing: nothing but what the standard says of a microphone. One channel of 16 bits, low byte first, at five paces
struct Singer final : Listener {
    static constexpr u8 END = 0x84, UNIT = 5;
    static constexpr u8 k_about[] = {18, 1, 0, 2, 0, 0, 0, 64, 0x6D, 4, 3, 10, 2, 1, 1, 2, 0, 1,
        9, 2, 121, 0, 2, 1, 3, 0x80, 30,
        9, 4, 0, 0, 0, 1, 1, 0, 0, 9, 0x24, 1, 0, 1, 39, 0, 1, 1,              // how it's controlled: its parts are a microphone,
        12, 0x24, 2, 1, 1, 2, 0, 1, 0, 0, 0, 0, 9, 0x24, 3, 3, 1, 1, 0, UNIT, 0,  // the way out,
        9, 0x24, 6, UNIT, 1, 1, 3, 0, 0,                                          // and a volume between them
        9, 4, 1, 0, 0, 1, 2, 0, 0, 9, 4, 1, 1, 1, 1, 2, 0, 0, 7, 0x24, 1, 3, 1, 1, 0,
        23, 0x24, 2, 1, 1, 2, 16, 5, 0x40, 0x1F, 0, 0x11, 0x2B, 0, 0x22, 0x56, 0, 0x44, 0xAC, 0, 0x80, 0xBB, 0,
        9, 5, END, 13, 96, 0, 1, 0, 0, 7, 0x25, 1, 1, 0, 0, 0};
    u8 configuration = 0, alternate = 0, quiet = 0;
    s16 volume = 0;
    Singer() : Listener(0x046D, 0x0A03, 1) {}
    void reset() override { listen(false), configuration = alternate = quiet = 0, volume = 0, rate = 48000; }
    const u8 *about(u32 &n) const override { return n = sizeof k_about, k_about; }
    s32 control(u8 type, u8 request, u16 value, u16 index, u8 *data, u32 n) override {
        if (type & CLASS) return own(type, request, value, index, data, n);
        switch (type << 8 | request) {
            case FROM << 8 | GET_DESCRIPTOR: case (FROM | INTERFACE) << 8 | GET_DESCRIPTOR: return describe(value, data, n);
            case FROM << 8 | GET_CONFIGURATION: return n ? *data = configuration, 1 : 0;
            case TO << 8 | SET_CONFIGURATION: return configuration = value, 0;
            case (FROM | INTERFACE) << 8 | GET_INTERFACE: return n ? *data = index == 1 ? alternate : 0, 1 : 0;
            case (TO | INTERFACE) << 8 | SET_INTERFACE: if (index == 1) alternate = value, listen(alternate); return 0;
        }
        LOG("[usb] the microphone: %02x %02x %04x\n", type, request, value);
        return n;
    }
    // Its volume, in 256ths of a decibel, whether it's silent, and its pace: how it is (1), and where it begins (2), ends (3) and by how much it goes (4)
    s32 own(u8 type, u8 request, u16 value, u16 index, u8 *data, u32 n) {
        const bool from = type & FROM;
        if ((type & 3) == ENDPOINT && value >> 8 == 1 && n >= 3) {
            static constexpr u32 least = 8000, most = 48000;
            const u32 v = (request & 15) == 1 ? rate : (request & 15) == 2 ? least : (request & 15) == 3 ? most : 1;
            if (from) data[0] = v, data[1] = v >> 8, data[2] = v >> 16;
            else if (request == 1) rate = std::clamp((u32)(data[0] | data[1] << 8 | data[2] << 16), least, most);
            return 3;
        }
        if ((type & 3) == INTERFACE && index >> 8 == UNIT && value >> 8 == 1 && n) return from ? *data = quiet : quiet = *data, 1;
        if ((type & 3) == INTERFACE && index >> 8 == UNIT && value >> 8 == 2 && n >= 2) {
            const s16 v = (request & 15) == 1 ? volume : (request & 15) == 2 ? -0x1000 : (request & 15) == 3 ? 0x1000 : 0x100;
            if (from) data[0] = v, data[1] = v >> 8;
            else if (request == 1) volume = data[0] | data[1] << 8;
            return 2;
        }
        LOG("[usb] the microphone: %02x %02x %04x, of %04x\n", type, request, value, index);
        return -4;
    }
    void stream(u8 end, u8 *sizes, u32 pieces, u8 *data) override {
        if (end != END) return;
        const bool was = std::exchange(silent, silent || quiet || !alternate);
        fill(sizes, pieces, data, false), silent = was;
    }
};
}  // namespace
UsbDevice *new_wii_speak() { return new WiiSpeak; }
UsbDevice *new_usb_microphone() { return new Singer; }
