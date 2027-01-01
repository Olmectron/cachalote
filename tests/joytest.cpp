// The controller ports with a Game Boy Advance on them, by the registers a program uses and a make-believe Advance: bash tests/joy.sh
#include <cstdarg>
#include <cstdlib>
#include <sys/mman.h>
#include <unistd.h>

#include "../src/hw/dsp.h"
#include "../src/hw/joy.h"
#include "../src/hw/platform.h"

void log_line(const char *f, ...) { va_list a; va_start(a, f), vfprintf(stderr, f, a), va_end(a); }
void plat_window() {}
u8 *plat_memory() { return (u8 *)mmap(nullptr, 0x20004000 + (2 << 20), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0) + (1 << 20); }
void code_flush(Code &, u32, u32) {}
void plat_worker_starts() {}
void plat_reader_starts() {}
void plat_joy_starts() {}
void plat_share_starts() {}
void plat_link_starts(bool) {}
void plat_pause() {}
void plat_code_memory(Code &k) { static u8 *m = (u8 *)mmap(nullptr, 1 << 24, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); code_init(k, m, m, 1 << 24); }

static int bad;
#define CHECK(x) ((x) ? (void)0 : (void)(bad++, printf("BAD, line %d: %s\n", __LINE__, #x)))

struct Pretend final : JoyLink {  // its status: 0x08 it left a word to be read, 0x02 it has one to read
    bool on = false;
    u32 word = 0, asked = 0, others = 0;
    u8 status = 0;
    u64 last = 0, fields = 0, first = 0;
    bool back = false;
    void see(u64 t) { back |= t < last, last = t; }
    void field(u64 t) override { see(t), fields++; if (!first) first = t; }
    void run(int, u64 t) override { see(t); }
    bool there(int port) override { return on && port == 1; }
    int command(int port, u64 t, const u8 *out, int n, u8 *in) override {
        see(t), asked++;
        if (port != 1 || !on) return 0;
        switch (out[0]) {
            case 0x00: case 0xFF: in[0] = 0, in[1] = 4, in[2] = status; return 3;
            case 0x14: memcpy(in, &word, 4), in[4] = status, status &= ~8; return 5;
            case 0x15: if (n < 5) return 0; memcpy(&word, out + 1, 4), status |= 0x0A, in[0] = status; return 1;
        }
        return others++, 0;
    }
    std::string said() override { return fields == 3 ? "hello" : ""; }
};

static u64 ask(System &s, u32 ch, std::initializer_list<u8> out, u32 in_n) {  // as the library does it: the cycles it took
    u8 b[128]{};
    std::copy(out.begin(), out.end(), b);
    for (u32 k = 0; k < 32; k++) s.write(0xCC006480 + 4 * k, be32(b + 4 * k), 4);
    s.write(0xCC006438, 0x0F000000u >> 8 * ch, 4);
    const u64 t0 = s.time();
    s.write(0xCC006434, 0xC0000001 | (u32)out.size() << 16 | in_n << 8 | ch << 1, 4);
    while (s.read(0xCC006434, 4) & 1) s.run_until(s.time() + 5000);
    CHECK(s.read(0xCC006434, 4) >> 31);
    return s.time() - t0;
}

// With the real thing: Toronja Loader's Advance at the other end, another program (tests/joylink.sh). A program goes to it as the consoles'
// library sends it, key and all, and then words go and come back with one more and the player's buttons above them.
static int with_another(const char *file, u32 fields) {
    System &s = *new System(false);
    s.boot_state();
    s.host.pad = [](int k, Pad &p) { p.connected = !k; };
    put32(s.ram(0x3000), 0x48000000), s.cpu.pc = 0x80003000, s.reference = true;
    const char *const way = getenv("GBX_WAY");
    JoyLink *l = new_gba_link();
    if (!l) return puts("this build has no link"), 1;
    JoyPlan p;  // (way 0: one of this program's own)
    p.port[1] = way && *way == '0' ? JoyPlan::HERE : JoyPlan::AWAY, p.wireless = way && *way == '1';
    s.joy.reset(new Joy(l, p, true));
    std::vector<u8> prog;
    if (FILE *f = fopen(file, "rb")) {
        for (int c; (c = fgetc(f)) != EOF;) prog.push_back(c);
        fclose(f);
    }
    if (prog.empty()) return puts("no program to send"), 1;
    prog.resize((prog.size() + 7) & ~7);
    const auto in = [&](u32 k) { return (u8)(s.si[32 + k / 4] >> (24 - 8 * (k & 3))); };
    const auto silent = [&] { return s.si[14] >> 16 & 15; };
    const auto give = [&](u32 w) { ask(s, 1, {0x15, (u8)w, (u8)(w >> 8), (u8)(w >> 16), (u8)(w >> 24)}, 1); return !silent(); };  // lowest byte first
    const auto take = [&](u32 &w) { ask(s, 1, {0x14}, 5), w = in(0) | in(1) << 8 | in(2) << 16 | (u32)in(3) << 24; return !silent(); };
    u32 step = 0, key = 0, seen = 0, good = 0, wrong = 0, w, buttons = 0, began = 0;
    size_t at = 0;
    for (u32 k = 0; k < 4000 && (!began || s.frames < began + fields); k++) {
        s.run_frame(), usleep(4000);
        if (const std::string t = s.joy->said(); !t.empty()) printf("%s\n", t.c_str());
        if (!s.joy->there(1)) { if (step) break; continue; }
        if (!began) began = s.frames;
        for (u32 n = 0; n < 40; n++) {
            if (step == 0) { ask(s, 1, {0}, 3); if (silent() || !(in(2) & 0x10)) break; step = 1; }
            else if (step == 1) {
                if (!take(w)) break;
                put32(s.ram(0x4000), __builtin_bswap32(w)), put32(s.ram(0x4004), 3), put32(s.ram(0x4008), 2), put32(s.ram(0x400C), prog.size()), put32(s.ram(0x4010), 0x4100);
                s.dsp->runs = System::Dsp::KEY, s.dsp->to_dsp_top = 0xABBA, s.dsp->mail(s, 0), s.dsp->to_dsp_top = 0, s.dsp->mail(s, 0x4000);
                key = be32(s.ram(0x4100)), give(be32(s.ram(0x4104))), step = 2;
            } else if (step == 2) {
                memcpy(&w, &prog[at], 4);
                if (at >= 0xC0) key = key * 0x6177614B + 1, w ^= key ^ (0u - ((u32)at + 0x02000000)) ^ 0x20796220;
                give(w), at += 4;
                if (at == prog.size()) step = 3;
            } else if (step == 3) give(0x12345678), take(w), step = 4, printf("sent in %u fields\n", s.frames - began);
            else if (give(++seen) && (s.run_until(s.time() + 200000), take(w))) {
                ((w & 0xFFFF) == (seen & 0xFFFF) + 1 ? good : wrong)++;
                if (w >> 16 != buttons) buttons = w >> 16, printf("buttons %03x at field %u\n", buttons, s.frames - began);
            } else wrong++;
        }
    }
    printf("%u fields, %u answers right, %u not\n", s.frames - began, good, wrong);
    s.joy.reset(), fflush(stdout), _exit(!good || wrong > good / 100);
}

int main(int argc, char **argv) {
    if (argc > 2) return with_another(argv[1], atoi(argv[2]));
    System &s = *new System(false);
    s.boot_state();
    s.host.pad = [](int k, Pad &p) { p.connected = !k; };
    put32(s.ram(0x3000), 0x48000000), s.cpu.pc = 0x80003000, s.reference = true;  // the program: it waits
    Pretend &g = *new Pretend;
    const bool apart = argc > 1;
    u8 none[5];
    JoyPlan p;
    p.port[1] = JoyPlan::AWAY;
    s.joy.reset(new Joy(&g, p, apart));
    s.write(0xCC006430, 0x000000F0, 4);  // all four are asked by themselves
    for (int k = 0; k < 3; k++) s.run_frame();
    s.joy->field(g.last);
    if (!apart) CHECK(s.joy->said() == "hello"), CHECK(s.joy->said().empty());
    ask(s, 1, {0}, 3);
    CHECK(s.read(0xCC006438, 4) & 0x00080000), CHECK(!g.asked), CHECK(s.read(0xCC006434, 4) >> 29 & 1);  // nobody yet
    ask(s, 0, {0}, 3), CHECK(s.read(0xCC006480, 4) >> 8 == 0x090000);                                     // a controller, as always
    g.on = true;
    for (int k = 0; k < 100000 && !s.joy->there(1); k++) s.run_frame();  // (a thread sees it when it can)
    s.write(0xCC006430, 0x000000B0, 4);  // (the library stops asking by itself where there's no controller)
    const u64 took = ask(s, 1, {0}, 3);
    CHECK(s.read(0xCC006480, 4) >> 8 == 0x000400), CHECK(!(s.read(0xCC006438, 4) & 0x000F0000)), CHECK(!(s.read(0xCC006434, 4) >> 29 & 1));
    CHECK(took > s.hz() / 6500 && took < s.hz() / 5500);  // four bytes: 160 us
    ask(s, 1, {0x15, 0xDE, 0xAD, 0xBE, 0xEF}, 1), CHECK(s.read(0xCC006480, 4) >> 24 == 0x0A);
    ask(s, 1, {0x14}, 5), CHECK(s.read(0xCC006480, 4) == 0xDEADBEEF), CHECK(s.read(0xCC006484, 4) >> 24 == 0x0A);
    ask(s, 1, {0x40, 3, 0}, 8), CHECK(s.read(0xCC006438, 4) & 0x00080000);
    ask(s, 1, {0xFF}, 5), CHECK(s.read(0xCC006438, 4) & 0x00010000);                                        // shorter than was asked for
    s.write(0xCC006430, 0x000000F0, 4);
    const u32 others = g.others;
    for (int k = 0; k < 60; k++) s.run_frame();
    if (apart) s.joy->answer(none);
    CHECK(g.others == others);                           // the ports' own question never reaches it
    CHECK(s.read(0xCC006410, 4) >> 31), CHECK(s.read(0xCC006404, 4) == 0x00808080);  // no controller there; the first one's still is
    const u64 f0 = g.last;
    for (int k = 0; k < 600; k++) s.run_frame();
    s.joy->command(1, g.last, (const u8 *)"\0", 1), s.joy->answer(none);
    printf("600 fields: %.3f s of the Advance's\n", (g.last - f0) / 16777216.0);
    CHECK(g.last - f0 > 16777216 * 10.0 && g.last - f0 < 16777216 * 10.03), CHECK(!g.back);
    g.on = false;
    for (int k = 0; k < 100000 && s.joy->there(1); k++) s.run_frame();
    ask(s, 1, {0}, 3), CHECK(s.read(0xCC006438, 4) & 0x00080000);  // it left
    // far on in time the sum must hold
    CHECK(s.joy_time((u64)s.hz() * 86400 * 30) == (u64)86400 * 30 << 24);
    // the key for a program sent to one
    s.dsp->runs = System::Dsp::KEY, s.dsp->out.clear();
    const u8 seed[4] = {1, 2, 3, 4};
    memcpy(s.ram(0x4000), seed, 4), put32(s.ram(0x4004), 5), put32(s.ram(0x4008), 0xFFFFFFFE), put32(s.ram(0x400C), 0x1234), put32(s.ram(0x4010), 0x80004100);
    s.dsp->to_dsp_top = 0xABBA, s.dsp->mail(s, 0), s.dsp->to_dsp_top = 0, s.dsp->mail(s, 0x4000);
    const u32 key = be32(s.ram(0x4100)), about = be32(s.ram(0x4104));
    CHECK(key == (0x04030201 ^ 0x6F646573));
    const u32 n = (0x1234 - 0x200 + 7) / 8, v = about ^ (n >> 7 & 2 ? 0x6F646573 : 0x6177614B);
    CHECK((v & 0x7F) == (n & 0x7F)), CHECK((v >> 8 & 0x7F) == n >> 7), CHECK(s.dsp->out.back().v == 0xDCD10003);
    printf("%s, the Advance %s: %d bad\n", "ports", apart ? "on a thread" : "at once", bad);
    fflush(stdout), _exit(bad != 0);
}
