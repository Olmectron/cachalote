#include "mods.h"

#include <cstring>
#include <utility>

System::Mods::Mods(System &s) : s(s) {
    search.parts = {{0x80000000, s.mem, 0x01800000}};
    if (s.wii) search.parts.push_back({0x90000000, s.mem + 0x10000000, 0x04000000});
}
u8 *System::Mods::at(u32 a, u32 n) { return a >> 30 == 2 && s.is_ram(a, n) ? s.ram(a) : nullptr; }
void System::Mods::changed(u32 a, u32 n) {
    if (!s.code.pages) return;  // (it isn't translated yet)
    s.cpu.plain_call = 0;
    for (u32 k = a & ~31u; k < a + n; k += 32) s.code_changed(k);
}
bool System::Mods::is_code(u32 a) {
    for (const Range &r : s.text) if (a >= r.lo && a < r.hi) return true;
    return s.code.in_page.contains((a & PHYS) >> 12);
}
void System::Mods::field() {
    run.field(*this);
    for (const Search::Held &h : search.held) if (search.read(h.type, h.at) != (h.type == Search::BYTE ? h.bits & 0xFF : h.type == Search::HALF ? h.bits & 0xFFFF : h.bits)) search.write(h.type, h.at, h.bits);
}
// As an interrupt would, between two instructions of whatever runs: with a stack a bit below its own, and all of the processor as it was once it comes back
void System::Mods::call(u32 a) {
    static constexpr u32 BACK = 0x80001880;  // (there's no code there: the translated one stops)
    const Cpu was = s.cpu;
    s.cpu.pc = a, s.cpu.lr = BACK, s.cpu.msr = (was.msr & ~MSR_EE) | MSR_FP, s.cpu.irq = 0, s.cpu.gpr[1] = (was.gpr[1] - 0x200) & ~15u;
    if (s.reference) for (u32 k = 0; k < 2000000 && s.cpu.pc != BACK && at(s.cpu.pc, 4); k++) ppc_step(s.cpu, be32(at(s.cpu.pc, 4)));
    u32 more = s.reference ? 0 : 2000;
    for (; more && s.cpu.pc != BACK && !s.quit; more--) {
        if (!at(s.cpu.pc, 4) || (!code_at(s.code, s.cpu.pc) && !translate_from(s.code, s.mem, s.cpu.pc))) break;
        s.cpu.slice = s.cpu.cycles = 1000, code_run(s.code, s.cpu);
        if (std::exchange(s.cpu.trap, 0) == 2 && !translate_apart(s.code, s.mem, s.cpu.pc)) break;
    }
    static bool told;
    if (s.cpu.pc != BACK && !std::exchange(told, true)) LOG("[codes] a function of theirs, at %08x, didn't come back: it was at %08x\n", a, s.cpu.pc);
    s.cpu = was;
}

void System::use_codes(const codes::Book &b, bool on) {
    if (!mods) mods.reset(new Mods(*this));
    mods->run.take(b, on && !same);  // (with others, all the consoles have to be alike)
    if (!code.pages) mods->run.first(*mods);
}
Search &System::search() {
    if (!mods) mods.reset(new Mods(*this));
    return mods->search;
}
