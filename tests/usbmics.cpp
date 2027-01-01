// A Wii's microphones, by the requests that programs' libraries make: found, plugged in and out, told their program, asked for what they hear; by both ways
// (src/hw/usb.cpp, usb_mics.cpp).
// Linked with all of the PC's runner but its main.cpp, once that's built: g++ -std=c++20 -O1 -w tests/usbmics.cpp $(ls ~/cachalote/x86/*.o | grep -v pc_main) -lEGL -lGL -lz -o usbmics && ./usbmics
#include <cstdarg>
#include <cstring>

#include <sys/mman.h>

#include "../src/hw/ios.h"
#include "../src/hw/platform.h"
#include "../src/input/mic.h"

void log_line(const char *f, ...) { if (!getenv("TELL")) return; va_list a; va_start(a, f), vprintf(f, a), va_end(a); }
void plat_window() {}
u8 *plat_memory() { return (u8 *)mmap(nullptr, 0x20004000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); }
void plat_worker_starts() {}
void plat_slow_starts() {}
void plat_reader_starts() {}
void plat_joy_starts() {}
void plat_share_starts() {}
void plat_link_starts(bool) {}
void plat_pause() {}
void code_flush(Code &, u32, u32) {}
void plat_code_memory(Code &k) { static u8 room[1 << 20]; code_init(k, k.rw = k.rx = room, room, sizeof room); }
static int bad, done;
static void is(const char *what, s64 got, s64 want) { done++; if (got != want) bad++, printf("%s: %llx, not %llx\n", what, (long long)got, (long long)want); }
static bool g_on;
static s16 g_next;

struct Console {
    System s{true};
    u32 room = 0x1000, asked = 0;
    static constexpr s32 WAITS = 0x7FFFFFFF;
    u32 take(std::vector<u8> v) { const u32 a = room; memcpy(s.ram(a), v.data(), v.size()), room = room + v.size() + 31 & ~31; return a; }
    u32 room_for(u32 n) { return take(std::vector<u8>(n)); }
    s32 result(u32 request) { return be32(s.ram(request)) == 8 ? (s32)be32(s.ram(request) + 4) : WAITS; }  // (an answered one is told apart by this)
    u32 ask(u32 cmd, u32 fd, std::initializer_list<u32> v) {
        const u32 a = take(std::vector<u8>(64));
        put32(s.ram(a), cmd), put32(s.ram(a) + 8, fd);
        u32 k = 12;
        for (u32 x : v) put32(s.ram(a) + k, x), k += 4;
        s.ipc->request(s, a);
        return a;
    }
    s32 open(const char *name) { return result(ask(1, 0, {take({name, name + strlen(name) + 1}), 0})); }
    void close(s32 fd) { ask(2, fd, {}); }
    // Each vector a piece of memory: those in, those out
    u32 vectors(s32 fd, u32 what, std::vector<std::pair<u32, u32>> in, std::vector<std::pair<u32, u32>> out) {
        const u32 list = room_for(8 * (in.size() + out.size()));
        u32 k = 0;
        for (const auto &all : {in, out}) for (const auto &[a, n] : all) put32(s.ram(list) + 8 * k, a), put32(s.ram(list) + 8 * k++ + 4, n);
        return ask(7, fd, {what, (u32)in.size(), (u32)out.size(), list});
    }
    std::pair<u32, u32> bytes(std::vector<u8> v) { const u32 n = v.size(); return {take(v), n}; }
    s32 control(s32 fd, u8 type, u8 request, u16 value, u16 index, u16 n, u32 data) {
        const auto low = [&](u16 v) { return bytes({(u8)v, (u8)(v >> 8)}); };
        return result(vectors(fd, 0, {bytes({type}), bytes({request}), low(value), low(index), low(n), bytes({0})}, {{data, n}}));
    }
    u32 hear(s32 fd, u8 end, u32 pieces, u32 each, u32 &sizes, u32 &data) {
        std::vector<u8> v(2 * pieces);
        for (u32 k = 0; k < pieces; k++) put16(&v[2 * k], each);
        sizes = take(v), data = room_for(pieces * each);
        return vectors(fd, 9, {bytes({end}), bytes({(u8)(pieces * each >> 8), (u8)(pieces * each)}), bytes({(u8)pieces})}, {{sizes, 2 * pieces}, {data, pieces * each}});
    }
    void after(u32 ms) { s.cpu.now += (u64)ms * s.hz() / 1000; if (s.at[System::E_USB] <= s.time()) s.at[System::E_USB] = ~0ull, s.ipc->usb_event(s); }
    u16 half(u32 a) { return be16(s.ram(a)); }
    // A register of the one to talk
    s32 write(s32 fd, u8 r, u16 a) { const u32 m = room_for(10); put16(s.ram(m), 0x9A00 | r), put16(s.ram(m) + 2, a); return control(fd, 0x41, 1, 0, 0, 10, m); }
    u16 read(s32 fd, u8 r) { write(fd, r | 1, 0); const u32 m = room_for(10); is("read", control(fd, 0xC1, 2, 0, 0, 10, m), 10); return half(m + 2); }
};

int main() {
    mic::g_listen = [](bool yes) { g_on = yes; };
    mic::g_hear = [](s16 *to, u32 n, u32) { while (n--) *to++ = g_next++; };
    {
        Console c;
        c.s.plug_in(false);
        is("away", c.open("/dev/usb/oh0/57e/308"), -6);
        const s32 bus = c.open("/dev/usb/oh0");
        is("the bus is there", bus >= 0, 1);
        const u32 comes = c.vectors(bus, 27, {c.bytes({0x05, 0x7E}), c.bytes({0x03, 0x08})}, {}), other = c.vectors(bus, 27, {c.bytes({0x12, 0x34}), c.bytes({0x03, 0x08})}, {});
        c.close(bus);
        is("not yet", c.result(comes), Console::WAITS);
        c.s.plug_in(true);
        is("now it is", c.result(comes), 0), is("another isn't", c.result(other), Console::WAITS);
        const s32 fd = c.open("/dev/usb/oh0/57e/308"), again = c.open("/dev/usb/oh0");
        is("it opens", fd >= 0, 1), is("it was here already", c.result(c.vectors(again, 27, {c.bytes({0x05, 0x7E}), c.bytes({0x03, 0x08})}, {})), 0);
        const u32 count = c.room_for(1), list = c.room_for(64);
        is("a list", c.result(c.vectors(again, 12, {c.bytes({8}), c.bytes({0})}, {{count, 1}, {list, 64}})), 0), is("two", c.s.ram(count)[0], 2), is("the first", be32(c.s.ram(list) + 4), 0x057E0308), is("the second", be32(c.s.ram(list) + 12), 0x046D0A03);
        const u32 goes = c.ask(6, fd, {26, 0, 0, 0, 0}), b = c.room_for(1024);
        c.control(fd, 1, 11, 1, 0, 0, 0), is("its interface", c.control(fd, 0x81, 10, 0, 0, 1, b), 1), is("the second way", c.s.ram(b)[0], 1);
        c.control(fd, 0x41, 0, 0, 0, 0, 0), c.control(fd, 0xC1, 6, 0, 0, 1, b), is("without a program", c.s.ram(b)[0], 0);
        is("its program", c.result(c.vectors(fd, 1, {c.bytes({2}), c.bytes({4, 0})}, {{b, 1024}})), 1024);
        c.control(fd, 0xC1, 6, 0, 0, 1, b), is("it runs", c.s.ram(b)[0], 1);
        c.write(fd, 4, 0x312), is("a register", c.read(fd, 4), 0x312), is("nobody listens", g_on, 0);
        c.write(fd, 2, 0), c.write(fd, 0, 1), is("now it does", g_on, 1);
        u32 sizes, data, sizes2, data2;
        g_next = 100;
        const u32 one = c.hear(fd, 0x81, 8, 32, sizes, data), two = c.hear(fd, 0x81, 8, 32, sizes2, data2);
        c.after(7), is("not all yet", c.result(one), Console::WAITS), c.after(1), is("eight thousandths", c.result(one), 0), is("the next", c.result(two), Console::WAITS);
        is("sixteen bytes, fewer than its room", c.half(sizes), 0x9010), is("what's heard", c.half(data), 100), is("the next piece", c.half(data + 32), 108), is("its last", c.half(data + 7 * 32 + 14), 163);
        c.after(8), is("the next", c.result(two), 0), is("goes on", c.half(data2), 164);
        c.write(fd, 2, 3);
        const u32 full = c.hear(fd, 0x81, 8, 32, sizes, data);
        c.after(8), is("at 16000", c.result(full), 0), is("they're full", c.half(sizes + 14), 32);
        const u32 last = c.hear(fd, 0x81, 8, 32, sizes, data);
        c.s.plug_in(false);
        is("it's gone", c.result(goes), 0), is("what it was hearing", c.result(last), -7022), is("nobody listens", g_on, 0), is("nor answers", c.control(fd, 0xC1, 6, 0, 0, 1, b), -6);
        c.s.plug_in(true);
        const u32 held = c.ask(6, fd, {26, 0, 0, 0, 0});
        is("no more news", c.result(c.ask(6, fd, {29, 0, 0, 0, 0})), 0), is("of its going", c.result(held), -7022);
        c.close(fd);
    }
    {  // the one to sing, by the later way
        Console c;
        c.s.plug_in(true);
        const s32 fd = c.open("/dev/usb/ven");
        const u32 out = c.room_for(384), in = c.room_for(32), info = c.room_for(192), b = c.room_for(64);
        is("version", c.result(c.ask(6, fd, {0, 0, 0, out, 32})), 0), is("the fifth", be32(c.s.ram(out)), 0x50001);
        is("at once", c.result(c.ask(6, fd, {1, 0, 0, out, 384})), 3), is("its number", be32(c.s.ram(out) + 28), 0x046D0A03);
        const u32 id = be32(c.s.ram(out) + 24), change = c.ask(6, fd, {1, 0, 0, out, 384});
        is("nothing new", c.result(change), Console::WAITS);
        put32(c.s.ram(in), id), put32(c.s.ram(in) + 8, 1);
        is("what it is", c.result(c.ask(6, fd, {3, in, 32, info, 192})), 0), is("its device", be32(c.s.ram(info) + 28), 0x046D0A03), is("its configuration", c.half(info + 42), 121), is("its interface", be32(c.s.ram(info) + 52), 0x09040101), is("its end", be32(c.s.ram(info) + 64), 0x0905840D), is("its room", c.half(info + 68), 96);
        const auto control = [&](u8 type, u8 request, u16 value, u16 index, u16 n) {
            const u32 m = c.room_for(64);
            u8 *const p = c.s.ram(m);
            put32(p, id), p[8] = type, p[9] = request, put16(p + 10, value), put16(p + 12, index), put16(p + 14, n), put32(p + 16, b);
            return c.result(c.vectors(fd, 18, {{m, 64}}, {{b, n}}));
        };
        memcpy(c.s.ram(b), "\x44\xAC\0", 3), is("44100", control(0x22, 1, 0x100, 0x84, 3), 3), memset(c.s.ram(b), 0, 3), control(0xA2, 0x81, 0x100, 0x84, 3), is("so it is", c.s.ram(b)[0] | c.s.ram(b)[1] << 8, 44100);
        is("nobody listens", g_on, 0), control(1, 11, 1, 1, 0), is("now it does", g_on, 1);
        const u32 sizes = c.room_for(20), data = c.room_for(960), m = c.room_for(64);
        for (u32 k = 0; k < 10; k++) put16(c.s.ram(sizes) + 2 * k, 96);
        put32(c.s.ram(m), id), put32(c.s.ram(m) + 8, data), put32(c.s.ram(m) + 12, sizes), c.s.ram(m)[16] = 10, c.s.ram(m)[17] = 0x84;
        g_next = 0x1234;
        const u32 heard = c.vectors(fd, 20, {{m, 64}}, {{sizes, 20}, {data, 960}});
        c.after(10);
        u32 all = 0;
        for (u32 k = 0; k < 10; k++) all += c.half(sizes + 2 * k) & 0xFFF;
        is("heard", c.result(heard), 0), is("low byte first", c.half(data), 0x3412), is("ten thousandths of 44100", all, 882);
        c.s.plug_in(false), is("the list is another", c.result(change), 0), is("nobody listens", g_on, 0);
    }
    printf("%d of %d right\n", done - bad, done);
    return bad != 0;
}
