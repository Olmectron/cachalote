// boot.cpp ROM FIELDS [KEYS]: a cartridge with nothing drawn: what it gets to, and how long it takes here. STEPS=1: instruction by instruction
#include <chrono>
#include <cmath>
#include <cstdlib>

#include "../machine.h"
#include "../gfx.h"
#include "../rsp.h"
#include "../translate.h"

#include <csignal>
#include <cstdarg>
#include <unistd.h>
void log_line(const char *f, ...) { va_list a; va_start(a, f), vprintf(f, a), va_end(a), fflush(stdout); }

#ifndef TRANSLATES
#define TRANSLATES 0
#endif
using namespace n64;
#ifdef NO_GFX
namespace n64 {
Gfx::Gfx(Machine &m_) : m(m_) {}
Gfx::~Gfx() {}
bool Gfx::is_list(const u8 *) { return true; }
u32 Gfx::run_task(const u8 *t) {
    lists++;
    static u32 seen = 0;
    const u32 code = be32(t + 16) & 0xFFFFFF, data = be32(t + 24) & 0xFFFFFF;
    if (code != seen) {  // (another microcode: what it says of itself)
        seen = code;
        u64 h = 1469598103934665603ull;
        for (u32 k = 0; k < 0xC00; k++) h = (h ^ m.ram[code + k]) * 1099511628211ull;
        std::string says;
        for (u32 k = 0; k < 0x800; k++) if (!memcmp(m.ram + data + k, "RSP", 3)) { while (m.ram[data + k] >= 32 && says.size() < 90) says += (char)m.ram[data + k++]; break; }
        LOG("  list %u: code %06x, %016llx, data %06x+%x \"%s\", list at %06x+%x\n", lists, code, (unsigned long long)h, data, be32(t + 28), says.c_str(), be32(t + 48), be32(t + 52));
    }
    return m.schedule(Machine::E_DP, 200000), 100000;
}
void Gfx::raw_list(const u8 *, u32) { raws++; m.schedule(Machine::E_DP, 1000); }
Gfx::Shown Gfx::shown(const Frame &) { return {}; }
struct Gfx::Lists {};
void Gfx::memory_changed(u32, u32) {}
}
#endif
static Machine *g_m;
static void tell(int) {
    const Machine &m = *g_m;
    printf("  now %llu, field %u: pc %08x, status %08x cause %08x epc %08x, %d of %d left, idle %u; coprocessor at %03x, %x; interrupts %x of %x; next", (unsigned long long)m.cpu.now, m.fields, m.cpu.pc, m.cpu.status, m.cpu.cause, m.cpu.epc,
           m.cpu.cycles, m.cpu.slice, m.cpu.idle, m.sp_pc, m.sp_status, m.mi_intr, m.mi_mask);
    for (const u64 t : m.at) printf(" %lld", (long long)t);
    printf("\n  ");
    for (u32 k = 0; k < 32; k++) printf("%08x%s", (u32)m.cpu.gpr[k], k % 8 == 7 ? "\n  " : " ");
    printf("\n");
}
int main(int n, char **a) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    Rom r;
    std::string why;
    if (!open_rom(a[1], r, why)) return printf("%s\n", why.c_str()), 1;
    printf("%s %s version %u, %zu bytes, chip %u, %s\n", r.title.c_str(), r.id, r.version, r.data.size(), r.chip, r.fifty ? "50" : "60");
    Machine m;
    g_m = &m;
    if (getenv("TELL")) signal(SIGALRM, [](int s) { tell(s), alarm(1); }), alarm(1);
    m.reference = getenv("STEPS") || !TRANSLATES;
    double loud = 0;
    u64 samples = 0, sum = 14695981039346656037ull;
    u32 rate = 0;
    m.host.sound = [&](const s16 *s, u32 k, u32 hz) { for (u32 q = 0; q < 2 * k; q++) loud += (double)s[q] * s[q], sum = (sum ^ (u16)s[q]) * 1099511628211ull; samples += k, rate = hz; };
    Frame last;
    m.host.present = [&](const Frame &f) { last = f; };
    struct K { u32 from, to, each; u16 b; };
    std::vector<K> keys;
    if (n > 3) for (char *p = a[3]; p && *p; p = strchr(p, ',') ? strchr(p, ',') + 1 : nullptr) {
        u32 f, t, each = 0; char k[16]{};  // (FROM-TO:name, or FROM-TO/EACH:name, pressed for six of each so many)
        if (sscanf(p, "%u-%u:%15[a-z]", &f, &t, k) == 3 || sscanf(p, "%u-%u/%u:%15[a-z]", &f, &t, &each, k) == 4) keys.push_back({f, t, each, (u16)(!strcmp(k, "start") ? Pad::START : !strcmp(k, "a") ? Pad::A : !strcmp(k, "b") ? Pad::B : !strcmp(k, "z") ? Pad::Z : !strcmp(k, "up") ? Pad::UP : 0)});
    }
    m.host.pad = [&](int port, Pad &p) { p.connected = !port; if (!port) for (const K &k : keys) if (m.fields >= k.from && m.fields < k.to && (!k.each || (m.fields - k.from) % k.each < 6)) p.buttons |= k.b; };
    if (!m.start(std::move(r))) return 1;
    if (getenv("RSP_STEPS")) m.rsp->translates = false;
    const u32 fields = atoi(a[2]);
    for (u32 f = 0; f < fields && !m.lost;) {
        const auto t = std::chrono::steady_clock::now();
        const u32 to = std::min(f + 60, fields);
        for (; f < to && !m.lost; f++) m.run_field();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count() / 60;
        printf("field %4u: pc %08x, %u lists, %u of the RDP's own, shows %d %06x %ux%.0f, sound %llu at %u, %.0f loud, %08x; %.2f ms a field\n", m.fields, m.cpu.pc, m.gfx->lists, m.gfx->raws, last.on, last.origin, last.width, last.h,
               (unsigned long long)samples, rate, samples ? std::sqrt(loud / 2 / samples) : 0, (u32)(sum >> 32), ms), fflush(stdout);
        loud = 0, samples = 0;
    }
    printf("units %u, %u words, came back %u, pages gone %u; ", m.code->made, m.code->words_made, m.code->came_back, m.code->moved), printf("the coprocessor: %zu programs, %u words made, %u of them done by C++\n", m.rsp->made.size(), m.rsp->words_made, m.rsp->rares);
    if (getenv("TELL")) {
        tell(0);
        bool ok = true;
        for (s32 k = -12; k < 12; k++) { const u32 pc = m.cpu.pc + 4 * k; u32 p; if (physical(m.cpu, pc, false, p, true) && p < RAM) printf("  %08x %08x\n", pc, be32(m.ram + p)); }
        (void)ok;
        if (const char *d = getenv("DUMP")) { FILE *f = fopen(d, "wb"); fwrite(m.ram, 1, RAM, f), fclose(f); }
    }
    return 0;
}
