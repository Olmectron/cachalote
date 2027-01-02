#include "system.h"
#include "joy.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <map>
#include <ctime>

#include "../disc/packed.h"
#include "../gx/feeder.h"
#include "../gx/gx.h"
#include "dsp.h"
#include "lan.h"
#include "ios.h"
#include "platform.h"
#include "mic.h"
#include "mods.h"

System &system_of(Cpu &c) { return *reinterpret_cast<System *>(&c); }

static std::map<u32, u64> slow_places;  // instructions by address; registers read, their address + 1, and written, + 2
// Has what leaves the translated code counted, by place: each time takes as long as some hundreds of instructions, so whatever does it often is to be found
void System::count_slow() {
    cpu.rare = [](Cpu *c, u32 w, u32 pc) { slow_places[pc]++, ppc_rare(c, w, pc); };
    cpu.read = [](Cpu *c, u32 a, u32 n) { slow_places[(a & ~3u) | 1]++; return system_of(*c).read(a, n); };
    cpu.write = [](Cpu *c, u32 a, u64 v, u32 n) { slow_places[(a & ~3u) | 2]++, system_of(*c).write(a, v, n); };
}
void System::tell_slow() {  // and what there was since the last time, most first
    if (slow_places.empty()) return;
    std::vector<std::pair<u64, u32>> most;
    u64 all[3]{};
    for (const auto &[at, n] : slow_places) most.push_back({n, at}), all[at & 3] += n;
    std::sort(most.rbegin(), most.rend());
    std::string line;
    for (size_t k = 0; k < most.size() && k < 40; k++) {
        const u32 at = most[k].second & ~3u, how = most[k].second & 3;
        char b[48];
        if (how) snprintf(b, sizeof b, " %08x %s %llu", at, how == 1 ? "read" : "written", (unsigned long long)most[k].first);
        else snprintf(b, sizeof b, " %08x (%08x) %llu", at, is_ram(at, 4) ? be32(ram(at)) : 0, (unsigned long long)most[k].first);
        line += b;
    }
    LOG("[slow] field %u: %llu instructions left to C++, %llu registers read, %llu written:%s\n", frames, (unsigned long long)all[0], (unsigned long long)all[1], (unsigned long long)all[2], line.c_str());
    slow_places.clear();
}
System::System(bool is_wii) : wii(is_wii) {
    mem = plat_memory();
    if (!wii) aram = (u8 *)calloc(1, 16 << 20);
    for (u64 &t : at) t = NEVER;
    pipe.resize(1 << 20);
    cpu.mem = mem, cpu.wgp = pipe.data(), cpu.slice = cpu.cycles = 0, cpu.msr = MSR_FP | MSR_IR | MSR_DR | 0x1000;
    cpu.read = [](Cpu *c, u32 a, u32 n) { g_spent.away++; return system_of(*c).read(a, n); };
    cpu.write = [](Cpu *c, u32 a, u64 v, u32 n) { g_spent.away++, system_of(*c).write(a, v, n); };
    cpu.rare = ppc_rare;
    cpu.spr[SPR_PVR] = wii ? 0x00087102 : 0x00083214;
    cpu.spr[SPR_HID1] = 0x80000000;
    dsp = new Dsp;
    if (wii) ipc = new Ipc;
    gx = new Gx(*this), feeder = new Feeder(*this);
    // the settings chip: stereo
    sram[0x11] = 0x40;  // (European programs that can: sixty fields)
    sram[0x13] = 0x2C, sram[0x3A] = sram[0x3B] = 0xFF;
    speak(language);
    // (the video interface starts switched off: programs set it up whole then)
    schedule(E_VIDEO, vi_line_time());
}
void System::speak(u32 l) {  // (and the settings' checks right)
    language = l, sram[0x12] = language::on_gamecube(l);
    u16 sum = 0, inv = 0;
    for (u32 k = 0x0C; k < 0x14; k += 2) sum += be16(sram + k), inv += ~be16(sram + k);
    put16(sram, sum), put16(sram + 2, inv);
}
System::~System() {
    joy.reset(), other.reset();
    for (u32 n = 0; n < 2; n++) card_save(n);
    if (ipc) ipc->save_nand(keeper);
    worker.finish(), keeper.finish();
    feeder->finish(), delete feeder;
    delete gx;
    mixer.finish(), delete dsp;
    delete ipc;
    free(aram);
}

// ---- time
void System::schedule(Event e, u64 in) {
    at[e] = time() + in;
    if (at[e] < cpu.now + took(cpu.slice)) end_slice();  // (the slice was meant to go on past it)
}

// Ends the slice where it is: translated code sees no cycles left at its next check, and time() stays what it is.
void System::end_slice() {
    if (cpu.cycles < 0) return;
    cpu.slice -= cpu.cycles + 1, cpu.cycles = -1, cut = true;
}

// A register that changes with time alone was read: a loop that waits for it skips to the slice's end, so that must be where it changes.
void System::end_slice_at(u64 t) {
    const s64 left = ((s64)(t - time()) << 8) / (256 + cpu.slower);
    if (left > 0 && left < cpu.cycles) cpu.slice -= cpu.cycles - (s32)left, cpu.cycles = (s32)left;
}

// The number the drawing left was read. A program that waits for one asks and asks, by functions no loop of the translator's takes in, and each time costs
// us much more than it does a console. It only changes at an event: asked the same by the same registers a few times in a row, time goes on to that
void System::asked_again() {
    const u64 t = time();
    if (t - asked.at > took(200) || memcmp(asked.by, &cpu.gpr[3], sizeof asked.by) || asked.token != pe[7]) asked.times = 0, asked.token = pe[7], memcpy(asked.by, &cpu.gpr[3], sizeof asked.by);
    else if (++asked.times >= 3 && cpu.cycles > 0) asked.times = 0, asked.over = true, asked.all++, cpu.cycles = 0;
    asked.at = t;
}

// An instruction takes one cycle here, and drawing next to nothing. A program that draws a piece, waits for the chip and draws the next one, hundreds of times,
// gets that much more time than a console gave it, and makes all sixty pictures where it made thirty. When this console can't do that much it all goes slow,
// and its sound breaks. So when that goes on for some seconds the processor is a slower one, no more than it takes: fewer pictures, at the right speed.
// (Only for those: most programs move by as much in each picture, and they'd be slower still)
void System::keep_up() {  // (a field is over)
    auto &s = pace;
    const u64 t = ticks_now();
    const double work = std::min(3.0, (t - s.real) / (field_seconds() * ticks_second()));
    s.real = t;
    if (!host.late || same) return;
    look_at_ends();
    s.work += (work - s.work) / 32, s.waits += (asked.all - s.asked - s.waits) / 32, s.asked = asked.all, s.fields++;
    if (!s.on) {
        if (s.work < 1.2 || s.waits < 50) s.fields = 0;
        if (s.fields >= 180) s.on = true, cpu.slower = 128, s.fields = 0, LOG("[slower] field %u: %.2f of a field's time for each, with %.0f waits for the chip: the processor is a slower one\n", frames, s.work, s.waits);
    } else if (s.fields >= 20) {
        s.fields = 0;
        if (s.work > 1.15) cpu.slower = std::min(cpu.slower + 64, 768u);
        else if (s.work > 1) cpu.slower = std::min(cpu.slower + 24, 768u);
        else if (s.work < 0.9) cpu.slower -= std::min(cpu.slower, s.work < 0.75 ? 64u : 16u);  // (as many pictures as there's time for)
    }
}

void System::look_at_ends() {  // (a field is over)
    auto &e = late_end;
    const double waited = std::exchange(e.waited, 0) / (field_seconds() * ticks_second());
    e.waits += (waited - e.waits) / 32, e.fields++;
    if (e.looks && (e.fields == 128 || (e.fields == 48 && e.waits > 1.2 * e.before))) {
        e.looks = false;
        if (e.waits < 0.6 * e.before) e.tries = 0;
        else e.never = ++e.tries > 2;
        LOG("[ends] field %u: %.2f of a field's time waiting for them, and it was %.2f\n", frames, e.waits, e.before);
    }
    if (!e.looks && !e.never && e.fields > (e.tries ? 48 : 128) && pace.work > 1.01 && e.waits > 0.08) e.due = true;
}
u64 System::next_field() const {
    const u32 lines = vi_lines(), last = !(vi[1] & 4) && !(vi[0x36] & 1) && vi_line <= lines / 2 ? lines / 2 : lines;
    return vi_line_at + (last + 1 - std::min(vi_line, last)) * vi_line_time();
}

void System::run_until(u64 t) {
    while (time() < t && !quit) {
        const u64 now = time();
        cpu.now = now, cpu.slice = cpu.cycles = 0;
        u64 next = std::min<u64>(t, now + 50000);
        for (u32 e = 0; e < EVENTS; e++) {
            if (at[e] <= now) {
                at[e] = NEVER;
                switch (e) {
                    case E_VIDEO: video_event(); break;
                    case E_BEAM: beam_event(); break;
                    case E_SHOW: if (!at_retrace()) show(); break;
                    case E_DEC: dec_pending = true, update_interrupts(); break;
                    case E_AUDIO: audio_event(); break;
                    case E_ARAM: dsp_control = (dsp_control & ~0x200) | 0x20, dsp_interrupts(); break;
                    case E_COVER: cover_event(); break;
                    case E_DISC:
                        if (ipc && !ipc->reading.empty()) { ipc->disc_event(*this); break; }
                        if (disc_when_read && !worker.ended(disc_job)) { drive_waits(disc_job); break; }
                        worker.wait(disc_job);
                        if (disc_failed.exchange(false)) { di_error = di[8] = 0x03023A00, di[0] |= 4, di[7] &= ~1u, di_interrupts(); break; }
                        if (di[7] & 2) di[5] += di[6], di[6] = 0;  // (programs count what's left of the length)
                        di[7] &= ~1u, di[0] |= 0x10, di_interrupts();
                        break;
                    case E_SERIAL:
                        // The Advance's answer isn't here yet: as in pe_told, a program that's busy goes on meanwhile
                        if (const u64 more = hz() / 50000; joy_port >= 0 && !idle && joy_late < hz() / 1000 && !joy->answers()) { joy_late += more, schedule(E_SERIAL, more); break; }
                        joy_late = 0, serial_done();
                        break;
                    case E_EXI:
                        for (Card &c : cards) if (std::exchange(c.writing, false)) c.interrupt = true;
                        exi_interrupts();
                        break;
                    case E_MIC: if (mic->silent = same, mic->on()) mic->full(), exi_interrupts(), schedule(E_MIC, hz() * mic->piece() / mic->rate()); break;
                    case E_SAMPLES: ai_control |= 8, irq(INT_AI, ai_control & 4), ai_schedule(); break;
                    case E_IPC: ipc->event(*this); break;
                    case E_DSP: dsp->event(*this); break;
                    case E_MIXED: dsp->mixed_yet(*this); break;
                    case E_REMOTE: ipc->bt_tick(*this); break;
                    case E_USB: ipc->usb_event(*this); break;
                    case E_PE: pe_told(); break;
                    case E_LAN: lan->tick(), exi_interrupts(), schedule(E_LAN, hz() / 1000); break;
                }
            }
            next = std::min(next, at[e]);
        }
        cpu.slice = cpu.cycles = (s32)std::max<s64>(1, ((s64)(next - now) << 8) / (256 + cpu.slower));
        if (!cpu.irq && (still.waits(*this) || gives_way())) cpu.cycles = -1;
        while (cpu.cycles >= 0 && !quit) {
            if (cpu.irq & cpu.msr) {
                if (pi_cause & pi_mask & 0x7FFF) exception(0x500);
                else dec_pending = false, exception(0x900), update_interrupts();
            }
            if (reference) {
                const u32 inst = be32(mem + code_place(cpu.pc));
                if (!(cpu.msr & MSR_FP) && needs_fp(inst)) { exception(0x800); continue; }
                if (inst == 0x48000000 && !(cpu.irq & cpu.msr)) { cpu.cycles = -1; break; }  // (waits for an interrupt)
                cpu.cycles--;
                const u32 from = cpu.pc;
                // (a loader that ends by clearing the memory it's in, itself too, goes on: the processor has read those lines before)
                if (inst >> 26 == 31 && (inst >> 1 & 1023) == 1014 && std::abs((s32)((inst >> 16 & 31 ? cpu.gpr[inst >> 16 & 31] : 0) + cpu.gpr[inst >> 11 & 31] - from)) < 64) { cpu.pc += 4; continue; }
                ppc_step(cpu, inst);
                if (trace && inst & 1 && cpu.pc != from + 4 && (inst >> 26 == 18 || inst >> 26 == 16 || inst >> 26 == 19))
                    fprintf(trace, "%08x: %08x to %08x (%x, %x, %x, %x)\n", cpu.gpr[1], from, cpu.pc, cpu.gpr[3], cpu.gpr[4], cpu.gpr[5], cpu.gpr[6]);
                if (trace && inst == 0x4E800020) fprintf(trace, "%08x:   %08x back with %x\n", cpu.gpr[1], from, cpu.gpr[3]);
                continue;
            }
            const u64 t0 = code_at(code, cpu.pc) ? 0 : ticks_now();
            if (t0 && !is_ram(cpu.pc, 4) && !(paged(cpu.pc), cpu.window && (cpu.pc ^ WINDOW) >> 25 == 0)) { if (++nowhere > 100) lost = quit = true; exception(0x400); continue; }  // (there's no memory there)
            if (t0 && still.comes_back(*this)) { cpu.cycles = -1; break; }
            if (t0 && (cpu.pc & 0x1FFFFFFF) < 0x100) { LOG("[lost]\n"), tell_state(), lost = quit = true; break; }  // (no code is ever there: a console would stop for good)
            if (t0 && text_gone && another_program()) { if (mods) mods->run.forget(), mods->run.first(*mods); text_gone = new_tables = code.paged = false, cpu.window = nullptr, still.let_go(code), still = Still(), translate_all(); }
            if (new_tables) new_tables = false, translate_all();
            if (!code_at(code, cpu.pc) && !a_module(cpu.pc) && !translate_from(code, mem, cpu.pc)) {
                LOG("[code] its memory is full: the program is translated again\n");
                translate_all();
                if (quit || (!code_at(code, cpu.pc) && !translate_from(code, mem, cpu.pc))) { quit = true; break; }
            }
            if (t0) g_spent.translating += ticks_now() - t0, g_spent.translated++;
            code_run(code, cpu);
            if (const u32 why = std::exchange(cpu.trap, 0); why == 2) { if (!translate_apart(code, mem, cpu.pc)) translate_all(); }
            else if (why) exception(0x800);
        }
        idle = (cpu.cycles == -1 && !cut) || asked.over, cut = asked.over = false;
        if (behind_since) behind += ticks_now() - behind_since, behind_since = 0;
        flush_pipe();
    }
}

// A program loads what's next while it shows a menu, or as one walks: a thread behind the one that draws, with all the time that one leaves. In the console
// that's what the processor has over. Here it's work, up to all a console can do in a field, and the picture is late for something that isn't in any hurry. So
// once a picture is made and there's little left of the field's time, such threads wait for the next field, as if they had been slower: time goes on without
// them. Each field they have a tenth of it at least. The threads are as the maker's library keeps them: the one that runs at 800000E4, and in each its
// state and its priority, the lowest number the first
static constexpr u32 THREAD = 0x2E0, STATE = 0x2C8, PRIORITY = 0x2D0, WAITING = 4;
void System::look_for_drawer() {  // (at a slice's end, in which it was drawing: it's the one that's there most of the times)
    const u32 t = be32(ram(0xE4));
    if (!t) return;
    if (t == drawer) drawer_seen = std::min(drawer_seen + 1, 1000u);
    else if (drawer_seen) drawer_seen--;
    else drawer = t;
}
bool System::gives_way() {
    if (!host.late || same || !feeder->over || !(cpu.msr & MSR_EE) || drawer_seen < 100) return false;
    const u32 t = be32(ram(0xE4));
    if (!t || t == drawer || !is_ram(bus(t), THREAD) || !is_ram(bus(drawer), THREAD)) return false;
    const u8 *const now = ram(bus(t)), *const first = ram(bus(drawer));
    if (be16(first + STATE) != WAITING || be32(now + PRIORITY) > 31 || be32(now + PRIORITY) <= be32(first + PRIORITY)) return false;
    if (behind > (u64)(ticks_second() * field_seconds() / 10) && host.late()) return gave_way++, true;
    behind_since = ticks_now();
    return false;
}

void System::run_frame() {
    if (other) return other->field();
    const u32 f = frames;
    code_settled(code), modules_made();
    behind = 0;
    while ((frames == f || !shown) && !quit) run_until(time() + vi_line_time());
    for (u32 n = 0; n < 2; n++) if (card_not_written[n].exchange(false)) cards[n].dirty = true;
    for (u32 n = 0; n < 2; n++) if (cards[n].dirty && ++cards[n].quiet > 60) card_save(n), cards[n].quiet = 0;  // (a second after its last write)
    if (ipc && ipc->not_written.exchange(false)) ipc->dirty = true;
    if (ipc && ipc->dirty && ++ipc->quiet > 60) ipc->save_nand(keeper), ipc->quiet = 0;
}

// ---- exceptions and interrupts
void System::exception(u32 v) {
    still.happened(*this);
    cpu.srr0 = v == 0xC00 ? cpu.pc + 4 : cpu.pc;
    cpu.srr1 = cpu.msr & MSR_KEPT;
    cpu.msr &= ~(MSR_EE | MSR_PR | MSR_FP | MSR_IR | MSR_DR | MSR_RI | 0x0D00);
    cpu.pc = v;
}
void System::update_interrupts() { cpu.irq = (pi_cause & pi_mask & 0x7FFF) || dec_pending ? MSR_EE : 0; }
void System::irq(u32 bit, bool on) {
    pi_cause = on ? pi_cause | bit : pi_cause & ~bit;
    update_interrupts();
    if (cpu.irq & cpu.msr) end_slice();
}

static constexpr u32 TB = TB_CYCLES;
u32 sys_timebase_low(Cpu &c) { System &s = system_of(c); return (u32)(s.time() / TB + c.tb_offset); }
u32 sys_timebase_high(Cpu &c) { System &s = system_of(c); return (u32)((s.time() / TB + c.tb_offset) >> 32); }
void sys_set_timebase(Cpu &c, u32 v, bool high) {
    System &s = system_of(c);
    const u64 now = s.time() / TB, t = now + c.tb_offset;
    c.tb_offset = (s64)((high ? (u64)v << 32 | (u32)t : (t & ~0xFFFFFFFFull) | v) - now);
}
u32 sys_decrementer(Cpu &c) { System &s = system_of(c); return s.dec_value - (u32)((s.time() - s.dec_since) / TB); }
void sys_set_decrementer(Cpu &c, u32 v) {
    System &s = system_of(c);
    s.dec_value = v, s.dec_since = s.time();
    if (v >> 31) { s.at[System::E_DEC] = System::NEVER; if (!s.dec_pending) s.dec_pending = true, s.update_interrupts(); }
    else s.dec_pending = false, s.update_interrupts(), s.schedule(System::E_DEC, (u64)(v + 1) * TB);
}
// What the consoles' systems have at 0xC00: it raises HID0's eighth bit, waits for the memory (isync, sync) and lowers it, with r9 and r10
static constexpr u32 k_plain_call[] = {0x7D30FAA6, 0x612A0008, 0x7D50FBA6, 0x4C00012C, 0x7C0004AC, 0x7D30FBA6, 0x4C000064};
void sys_syscall(Cpu &c) {
    c.plain_call = 1;
    for (u32 k = 0; k < std::size(k_plain_call); k++) c.plain_call &= be32(c.mem + 0xC00 + 4 * k) == k_plain_call[k];
    system_of(c).exception(0xC00);
}
void sys_check_interrupts(Cpu &) {}  // (run_until looks after each return, and the reference after each instruction)
void sys_code_changed(Cpu &c, u32 a) { c.plain_call = 0, system_of(c).code_changed(a); }  // (sys_syscall looks again)
void sys_code_forgotten(Cpu &c) { c.plain_call = 0, system_of(c).code_forgotten(); }
void sys_illegal(Cpu &c, u32 inst) {
    System &s = system_of(c);
    static u32 told = 0;
    if (told++ < 8) LOG("[cpu] no such instruction: %08x at %08x (lr %08x)\n", inst, c.pc, c.lr);
    if (told > 1000) s.lost = s.quit = true;
    s.exception(0x700);
}
// (a program that makes a list of its own fills up the burst before it with zeros, points the pipe elsewhere, and does this: those left over aren't the list's)
void sys_gather_reset(Cpu &c) { System &s = system_of(c); s.flush_pipe(), c.wgp -= (c.wgp - s.pipe.data()) & 31; }
// (called from the code itself: it goes on until it jumps by an address, and finds nothing there)
void sys_page_tables(Cpu &c) {
    System &s = system_of(c);
    if (s.reference || s.code.faults || s.code.paged) return;
    LOG("[code] page tables of its own, told at %08x\n", c.pc);
    s.code.paged = s.new_tables = true;
    for (Code::Unit &u : s.code.units) if (!u.words.empty()) code_drop(s.code, u);
}
constexpr u32 QUANTIZED = 0x00040004;  // (a GQR's two kinds: from this on they aren't floats)
void sys_quantized0(Cpu &c) {
    System &s = system_of(c);
    if (s.code.floats0 && c.gqr[0] & QUANTIZED) s.new_tables = true;
}
void sys_locked_dma(Cpu &c) {
    const u32 u = c.spr[SPR_DMAU], l = c.spr[SPR_DMAL];
    u32 n = (u & 31) << 2 | (l >> 2 & 3);
    if (!n) n = 128;
    u8 *m = c.mem + (u & PHYS & ~31u), *k = c.mem + (l & PHYS & ~31u);
    l & 16 ? memcpy(k, m, 32 * n) : memcpy(m, k, 32 * n);
}

void System::code_changed(u32 a) {
    still.let_go(code);
    if (reference || code.pages[(a & PHYS) >> 12] == code.none) return;
    a &= PHYS & ~31u;
    std::vector<u32> &here = code.in_page[a >> 12];
    std::erase_if(here, [&](u32 k) { return code.units[k].words.empty(); });
    for (const u32 k : here) {
        Code::Unit &u = code.units[k];
        const u32 lo = u.lo & PHYS, n = u.hi - u.lo;
        if (a + 32 <= lo || a >= lo + n) continue;
        const u32 from = std::max(a, lo), to = std::min(a + 32, lo + n);
        if (!memcmp((u8 *)u.words.data() + (from - lo), mem + code_place(u.lo) + (from - lo), to - from)) continue;
        // All that was translated with it goes: blocks go on from one line into the next, and jump to each other without asking
        if (u.module) module_lost(u.lo, u.module), LOG("[code] the module at %08x: %08x changed\n", u.lo, a);
        else if (n > 1 << 20) text_gone = true, LOG("[code] %08x to %08x is translated again by parts: %08x changed\n", u.lo, u.hi, a);
        if (u.doors.empty()) code.patched[a >> 12]++;  // (nobody had run it, else)
        code_drop(code, u);
    }
}
void System::code_forgotten() {
    if (reference) return;
    still.let_go(code);
    for (Code::Unit &u : code.units) {
        const u32 n = u.hi - u.lo;
        if (u.words.empty() || !memcmp(u.words.data(), mem + code_place(u.lo), n)) continue;
        if (u.module) module_lost(u.lo, u.module), LOG("[code] the module at %08x is something else now\n", u.lo);
        else if (n > 1 << 20) text_gone = true, LOG("[code] %08x to %08x is something else now\n", u.lo, u.hi);
        code_drop(code, u);
    }
}
// The words of some memory that are addresses of code from lo to hi. It's all of a console's that's looked at, while one waits: four lines at a time, by the
// bits that all those addresses have in common
static void pointers_into(u32 lo, u32 hi, const u8 *p, u32 n, std::vector<u32> &to) {
    using V = u32 __attribute__((vector_size(16)));
    using W = u64 __attribute__((vector_size(16)));
    const u32 mask = __builtin_bswap32(~0u << (32 - std::countl_zero(lo ^ (hi - 1)))), same = __builtin_bswap32(lo) & mask;
    for (const u8 *const end = p + n; p < end; p += 64) {
        __builtin_prefetch(p + 768);
        const V *const v = (const V *)p;
        const W any = (W)(((v[0] & mask) == same) | ((v[1] & mask) == same) | ((v[2] & mask) == same) | ((v[3] & mask) == same));
        if (any[0] | any[1]) for (u32 k = 0; k < 64; k += 4) if (const u32 a = be32(p + k); a - lo < hi - lo && !(a & 3)) to.push_back(a);
    }
}
// A program can have parts that are linked while it runs, each somewhere in the memory, and there may be more code in them than in itself. The maker's library
// has a list of them, with where the code of each begins and ends: it's translated whole, for its calls to go straight to each other, the first time any of
// it runs. (By pieces from then on if it's changed twice: a module that's linked later changes the calls of the ones before)
u32 System::module_at(u32 lo) const {
    u32 m = be32(mem + 0x30C8);
    for (u32 n = 0; n < 128 && m >> 31 && !(m & 3) && is_ram(m, 0x40); n++, m = be32(mem + (m + 4 & PHYS))) {
        const u32 count = be32(mem + (m + 0xC & PHYS)), table = be32(mem + (m + 0x10 & PHYS));
        if (count > 64 || !(table >> 31) || !is_ram(table, 8 * count)) return 0;
        for (u32 k = 0; k < count; k++) if ((be32(mem + (table + 8 * k & PHYS)) | 2) == (lo | 3)) return be32(mem + (m & PHYS)) + 1;
    }
    return 0;
}
// (one that's gone, with another in its place, says nothing: the menus and the parts of a game are at the same addresses in turns)
void System::module_lost(u32 lo, u32 id, u32 times) {
    if (module_at(lo) != id) { modules_lost.erase(lo); return; }
    Lost &l = modules_lost[lo];
    if (l.id != id) l = {id};
    else if (l.times > 1 && frames - l.at > l.rest) l.times = 0, l.rest = std::min(2 * l.rest, 36000u);
    l.times += times, l.at = frames;
}
bool System::a_module(u32 pc) {
    if (code.paged) return false;
    u32 m = be32(mem + 0x30C8);
    if (!(m >> 31)) return false;  // (before going through its units: a program that writes its own code has them by thousands, and asks this at each new one)
    for (const Code::Unit &u : code.units) if (u.module && !u.words.empty() && pc >= u.lo && pc < u.hi) return false;  // (it's there, but for a way in at this place)
    for (u32 n = 0; n < 128 && m >> 31 && !(m & 3) && is_ram(m, 0x40); n++, m = be32(mem + (m + 4 & PHYS))) {
        const u32 count = be32(mem + (m + 0xC & PHYS)), table = be32(mem + (m + 0x10 & PHYS));
        if (count > 64 || !(table >> 31) || !is_ram(table, 8 * count)) return false;  // (it isn't that list)
        for (u32 k = 0; k < count; k++) {
            const u32 at = be32(mem + (table + 8 * k & PHYS)), lo = at & ~3u, hi = lo + (be32(mem + (table + 8 * k + 4 & PHYS)) & ~3u);
            if (!(at & 1) || pc < lo || pc >= hi) continue;
            const u32 words = (hi - lo) / 4;
            if (words < 2048 || words > 1 << 20 || !is_ram(lo, hi - lo)) return false;
            const u32 id = be32(mem + (m + 0 & PHYS)) + 1;
            if (const auto l = modules_lost.find(lo); l != modules_lost.end() && l->second.id == id && l->second.times > 1 && frames - l->second.at <= l->second.rest) return false;
            for (const auto &m : making) if (m->whole.lo < hi && m->whole.hi > lo) return false;  // (it's on its way)
            const auto ways_in = [this, lo, hi](std::vector<u32> &to) {
                pointers_into(lo, hi, mem, 0x01800000, to);
                if (wii) pointers_into(lo, hi, mem + 0x10000000, 0x04000000, to);
            };
            // A large one takes half a second, with the program stopped. Another processor does it while the program goes on with pieces, made as it gets to them
            if (aside.background && !same) {
                auto m = std::make_unique<Making>();
                if (!whole_begin(code, m->whole, mem, lo, hi)) return false;
                m->whole.entries = {pc}, m->since = ticks_now(), m->id = id;
                m->job = aside.post([w = &m->whole, ways_in] { ways_in(w->entries), whole_make(*w); });
                making.push_back(std::move(m));
                return false;
            }
            if (code.size + 20ull * words > code.cap / 4 * 3 || !drop_pieces(lo, hi)) return false;
            std::vector<u32> entries{pc};
            ways_in(entries);
            const u32 before = code.size;
            const u64 t0 = ticks_now();
            if (!translate(code, mem, lo, hi, entries, true)) return false;
            code.units.back().module = id;
            LOG("[code] a module, %08x to %08x: %u instructions, %u bytes of AArch64 code, in %.0f ms\n", lo, hi, words, code.size - before, 1000.0 * (ticks_now() - t0) / ticks_second());
            return code_at(code, pc) != 0;
        }
    }
    return false;
}
bool System::drop_pieces(u32 lo, u32 hi) {
    for (const Code::Unit &u : code.units) if (!u.words.empty() && u.lo < hi && u.hi > lo && u.hi - u.lo > 1 << 20 && !u.module) return false;  // (inside the program itself?)
    still.let_go(code);
    for (Code::Unit &u : code.units) if (!u.words.empty() && u.lo < hi && u.hi > lo) code_drop(code, u);
    return true;
}
// Those that are ready take the place of their pieces. (One whose calls were changed meanwhile, by another linked after it, is made again: twice, at most)
void System::modules_made() {
    while (!making.empty() && aside.ended(making.front()->job)) {
        const std::unique_ptr<Making> m = std::move(making.front());
        making.pop_front();
        Whole &w = m->whole;
        const u64 t0 = ticks_now();
        const bool good = whole_put(code, w, module_at(w.lo) == m->id && drop_pieces(w.lo, w.hi));
        if (good) code.units.back().module = m->id;
        else module_lost(w.lo, m->id, w.made ? 1 : 2);
        LOG("[code] a module, %08x to %08x: %u instructions, %s in %.0f ms on the side, and %.1f here\n", w.lo, w.hi, (w.hi - w.lo) / 4, good ? "made" : w.made ? "for nothing: it's changed" : "without room for it", 1000.0 * (t0 - m->since) / ticks_second(), 1000.0 * (ticks_now() - t0) / ticks_second());
    }
}
// A disc may have several programs, and one put another in its place. It's known by where it starts, and by what's in the memory then. What the shop sold
// has a loader, and its program packed
bool System::another_program() {
    if (!disc) return false;
    u8 h[0x100];
    // (a program that changes its own code is asked about at every place the code goes to, for as long as it runs: their starts are read once)
    if (starts_of != disc) {
        worker.finish(), starts_of = disc, starts.clear();
        const auto add = [&](u64 a, u32 size) {
            u8 first[0x180];  // (that much packed holds the whole header)
            std::vector<u8> out;
            if (!disc->read(a, first, sizeof first)) return;
            const bool packed = disc->installed && size > sizeof first && unpack(first, sizeof first, out, sizeof h);
            starts.push_back({a, size, be32((packed ? out.data() : first) + 0xE0), packed});
        };
        if (disc->read(0x420, h, 4)) add((u64)be32(h) << (disc->wii ? 2 : 0), 0);
        for (const Disc::File &f : disc->files()) if (f.path.size() > 4 && (!strcasecmp(f.path.c_str() + f.path.size() - 4, ".dol") || !strcmp(f.path.c_str() + f.path.size() - 4, ".app"))) add(f.at, f.size);
    }
    for (const auto &[at_, size, start, packed] : starts) {
        if (start != cpu.pc) continue;
        worker.finish();
        std::vector<u8> whole;
        if (packed) {
            std::vector<u8> bytes(size);
            if (!disc->read(at_, bytes.data(), size) || !unpack(bytes.data(), size, whole)) continue;
        }
        const auto read = [&](u64 from, u8 *to, u32 n) { return packed ? from + n <= whole.size() && (memcpy(to, &whole[from], n), true) : disc->read(at_ + from, to, n); };
        if (!read(0, h, sizeof h)) continue;
        std::vector<Range> its;
        bool same = true;
        for (u32 k = 0; k < 7 && same; k++) {
            const u32 from = be32(h + 4 * k), to = be32(h + 0x48 + 4 * k), n = be32(h + 0x90 + 4 * k) & ~3u;
            if (!n) continue;
            u8 part[0x400];
            for (const u32 p : {0u, n / 2 & ~31u, n - std::min(n, 0x400u)}) {
                const u32 m = std::min<u32>(sizeof part, n - p);
                same = same && is_ram(to, n) && read((u64)from + p, part, m) && !memcmp(part, ram(to + p), m);
            }
            its.push_back({to, to + n});
        }
        if (!same || its.empty()) continue;
        text = its, entry = cpu.pc;
        LOG("[code] another of the disc's programs starts, at %08x\n", entry);
        // (a disc of old games brings the shop's emulators: the oldest console's reads what it paints, see load_disc, and is known by its own name)
        if (!disc->installed) {
            reads_copies = false;
            for (u32 k = 7; k < 18; k++) {
                static const char name[] = "vchvc";
                const u32 to = be32(h + 0x48 + 4 * k), n = be32(h + 0x90 + 4 * k);
                if (n && is_ram(to, n)) reads_copies |= std::search(ram(to), ram(to) + n, name, name + 5) != ram(to) + n;
            }
            if (reads_copies) LOG("[code] it reads what it paints\n");
        } else worker.post([d = disc] { d->begin(); });
        if (!wii) widen_program();
        return true;
    }
    return false;
}

// ---- the registers
static u32 part(u32 v, u32 a, u32 n) { return n == 4 ? v : n == 2 ? (a & 2 ? v & 0xFFFF : v >> 16) : v >> (24 - 8 * (a & 3)) & 255; }  // of a 32-bit register

u32 System::list_status(bool taken) {
    if (cpu.wgp != pipe.data()) flush_pipe();
    const u32 d = cp32(0x30);
    if (same) feeder->finish();
    return (d > cp32(0x28)) | (d < cp32(0x2C)) << 1 | (d == 0) << 2 | (taken && feeder->read(feeder->last()) ? 8 : 0) | (cp_at_break ? 16 : 0);
}
// An address past the memory, in a program with page tables of its own. The GameCube's library for virtual memory keeps 32 MB in the sound's, says of each
// page that it isn't there, and brings it when an access fails. Here nothing fails: from the first page that isn't, all of it is there, for good
u32 System::paged(u32 a) {
    if (cpu.window && (a ^ WINDOW) >> 25 == 0) return 0x10000000 | (a & 0x01FFFFFF);
    const u32 p = ppc_mapped(cpu, a);
    if (p != a || wii || (a ^ WINDOW) >> 25 || !cpu.spr[SPR_SDR1]) return p & PHYS;
    LOG("[cpu] virtual memory, the console's library's\n");
    plat_window(), cpu.window = mem + 0x10000000;
    return paged(a);
}
u32 System::read(u32 a, u32 n) {
    u32 p = a & PHYS;
    if (p >= PAGED) p = paged(a);
    if (!(p >> HW_BIT & 1) || p >= 0x10000000) {
        if (!is_memory(p) || !is_memory(p + n - 1)) return 0;
        const u8 *m = mem + p;
        return n == 4 ? be32(m) : n == 2 ? be16(m) : *m;
    }
    if (p < 0x0C000000) return same ? same->peek(*this, p & 0x7FFFFF) : gx_now().peek(p & 0x7FFFFF);
    if (wii && (p >= 0x0D800000 || (p >= 0x0D000000 && p < 0x0D000400))) return part(ipc->read(*this, p & 0x3FC), a, n);
    const u32 r = p & 0xFFFF;
    if (n == 4 && ((r >> 8 >= 0x20 && r >> 8 < 0x30) || r < 0x2000 || (r >= 0x4000 && r < 0x6000))) return read(a, 2) << 16 | read(a + 2, 2);
    if (n == 1 && (r < 0x3000 || (r >= 0x4000 && r < 0x6000))) return read(a & ~1u, 2) >> (a & 1 ? 0 : 8) & 255;
    const u32 w = r & 0xFC;
    switch (r >> 8) {
        case 0x00: {  // the command processor
            if (r == 0) return list_status(true);
            if (cpu.wgp != pipe.data()) flush_pipe();
            return r < 0x80 ? cp[r / 2] : 0;
        }
        case 0x10:
            if ((r & 0x3F) / 2 == 7) asked_again();
            if ((r & 0x3F) / 2 >= 8 && (r & 0x3F) / 2 < 12) return gx_now().flush(), gx->box_side((r & 0x3F) / 2 - 8);
            return (r & 0x3F) / 2 == 5 ? pe[5] & 3 : pe[(r & 0x3F) / 2];  // (what happened doesn't show: programs write back what they read)
        case 0x20: {
            if ((r & 0xFF) == 0x2C) return vi_line;
            if ((r & 0xFF) == 0x2E) return 1 + (u32)((time() - vi_line_at) * 858 / vi_line_time());
            return vi[(r & 0x7F) / 2];
        }
        case 0x30:
            switch (w) {
                case 0x00: return part(pi_cause, a, n);
                case 0x04: return part(pi_mask, a, n);
                case 0x0C: return fifo_base;
                case 0x10: return fifo_end;
                case 0x14: flush_pipe(); return fifo_write;
                case 0x24: return pi_reset;
                case 0x2C: return 0x246500B1;
            }
            return 0;
        case 0x40: return mem_regs[r / 2 & 0x3F];
        case 0x50:
            switch (r & 0xFF) {
                case 0x00: return dsp->to_dsp_high(*this);
                case 0x02: return dsp->to_dsp_low;
                case 0x04: return dsp->from_high(*this);
                case 0x06: return dsp->from_low(*this);
                case 0x0A: return dsp_control;
                case 0x12: return ar_size;
                case 0x16: return ar_mode;
                case 0x1A: return ar_refresh;
                case 0x20: return ar_mem >> 16;
                case 0x22: return ar_mem & 0xFFFF;
                case 0x24: return ar_addr >> 16;
                case 0x26: return ar_addr & 0xFFFF;
                case 0x28: return ar_count >> 16;
                case 0x2A: return ar_count & 0xFFFF;
                case 0x30: return dma_start >> 16;
                case 0x32: return dma_start & 0xFFFF;
                case 0x36: return dma_length;
                case 0x3A: {
                    if (!(dma_length & 0x8000) || at[E_AUDIO] == NEVER) return 0;
                    const u64 block = (u64)hz() * 8 / (ai_control & 0x40 ? 32000 : 48000);
                    const u64 left = at[E_AUDIO] - std::min(at[E_AUDIO], time());
                    end_slice_at(time() + left % block + 1);
                    return (u32)(left / block);
                }
            }
            return 0;
        case 0x60: return part(w < 0x28 ? w == 0x24 ? 1 : di[w / 4] : 0, a, n);
        case 0x64: {
            const u32 v = si[w / 4];
            if (w < 0x30 && w % 12) {  // reading the buttons takes them
                const u32 ch = w / 12;
                si[14] &= ~(0x20000000u >> 8 * ch);
                si_interrupts();
            }
            return part(v, a, n);
        }
        case 0x68: {
            const u32 ch = w / 0x14;
            if (ch > 2) return 0;
            const Exi &e = exi[ch];
            switch (w % 0x14) {
                case 0: return part(e.csr | (ch < 2 && !cards[ch].data.empty() || ch == 1 && mic ? 0x1000 : 0), a, n);
                case 4: return part(e.mar, a, n);
                case 8: return part(e.len, a, n);
                case 12: return part(e.cr, a, n);
                default: return part(e.data, a, n);
            }
        }
        case 0x6C:
            switch (w) {
                case 0: return part(ai_control, a, n);
                case 4: return ai_volume;
                case 8: {
                    const u32 count = ai_samples(), rate = ai_control & 2 ? 48000 : 32000;
                    if (ai_control & 1) end_slice_at(ai_since + ((u64)(count - ai_count + 1) * hz() + rate - 1) / rate);
                    return count;
                }
                case 12: return ai_when;
            }
            return 0;
    }
    static u32 told = 0;
    if (told++ < 20) LOG("[hw] read of %08x, %u bytes, at %08x\n", a, n, cpu.pc);
    return 0;
}

void System::write(u32 a, u64 v64, u32 n) {
    u32 p = a & PHYS;
    if (p >= PAGED) p = paged(a);
    if (p < 0x08000000 || p >= 0x10000000) {
        if (!is_memory(p) || !is_memory(p + n - 1)) return;
        u8 *m = mem + p;
        if (n == 8) put64(m, v64);
        else if (n == 4) put32(m, (u32)v64);
        else if (n == 2) put16(m, (u16)v64);
        else *m = (u8)v64;
        return;
    }
    if (p >> 5 == 0x0C008000 >> 5 || (wii && p >> 5 == 0x0D008000 >> 5)) {
        for (u32 k = n; k--;) *cpu.wgp++ = (u8)(v64 >> 8 * k);
        if (cpu.wgp > pipe.data() + pipe.size() - 64) flush_pipe();
        return;
    }
    if (n == 8) return write(a, v64 >> 32, 4), write(a + 4, (u32)v64, 4);
    const u32 v = (u32)v64;
    if (p < 0x0C000000) return gx_now().poke(p & 0x7FFFFF, v);
    if (wii && (p >= 0x0D800000 || (p >= 0x0D000000 && p < 0x0D000400))) return ipc->write(*this, p & 0x3FC, v);
    const u32 r = p & 0xFFFF;
    if (n == 4 && ((r >> 8 >= 0x20 && r >> 8 < 0x30) || r < 0x2000 || (r >= 0x4000 && r < 0x6000))) return write(a, v >> 16, 2), write(a + 2, v & 0xFFFF, 2);
    const u32 w = r & 0xFC;
    auto low = [&](u32 old) {  // part of a 32-bit register written
        if (n == 4) return v;
        const u32 sh = n == 2 ? (a & 2 ? 0 : 16) : 24 - 8 * (a & 3), m = (n == 2 ? 0xFFFFu : 0xFFu) << sh;
        return (old & ~m) | (v << sh & m);
    };
    switch (r >> 8) {
        case 0x00:
            if (r >= 0x80) return;
            if (cpu.wgp != pipe.data()) flush_pipe();
            if (r == 4) return;
            cp[r / 2] = v;
            if (r == 2 && !(v & 1)) cp_at_break = false;
            if (r >= 0x20 && r < 0x40) cp[r / 2] &= r & 2 ? 0x3FFF : 0xFFE0;
            if (r == 2 || r == 0x3C || r == 0x3E) cp_at_break = false;
            cp_run(), cp_interrupts();
            return;
        case 0x10: {
            const u32 k = (r & 0x3F) / 2;
            if (k == 5) {
                pe[5] = (pe[5] & 12 & ~v) | (v & 3);
                irq(INT_PE_TOKEN, pe[5] & 1 && pe[5] & 4), irq(INT_PE_FINISH, pe[5] & 2 && pe[5] & 8);
            } else pe[k] = v;
            return;
        }
        case 0x20: {
            const u32 k = (r & 0x7F) / 2;
            if (k >= 0x18 && k < 0x20 && !(k & 1)) {  // the display interrupts' high halves
                vi[k] = v;
                bool any = false;
                for (u32 j = 0x18; j < 0x20; j += 2) any |= vi[j] >> 15 && vi[j] >> 12 & 1;
                return irq(INT_VI, any);
            }
            vi[k] = v;
            // (the new picture's address: it's to be seen when the rest of it is there, some instructions later)
            if (k >= 0xE && k < 0x14 && !shown && !awaited()) {
                if (cpu.wgp != pipe.data()) flush_pipe();  // (what was sent before goes before: cp_run)
                put_off = LAST_LINES, schedule(E_SHOW, hz() / 500000);
            }
            return;
        }
        case 0x30:
            switch (w) {
                case 0x00: pi_cause &= ~(v & 3); return update_interrupts();
                case 0x04: pi_mask = low(pi_mask); update_interrupts(); if (cpu.irq & cpu.msr) end_slice(); return;
                case 0x0C: flush_pipe(); fifo_base = v & PHYS & ~31u; return;
                case 0x10: flush_pipe(); fifo_end = v & PHYS & ~31u; return;
                case 0x14: flush_pipe(); fifo_write = v & PHYS & ~31u; return;
                case 0x24:  // bit 0 off: the console starts again; bit 2: the drive
                    if (v & 1) { if (!(v & 4)) di_error = 0; pi_reset = v; return; }
                    LOG("[hw] the program asked for a reset (%x)\n", v), quit = again = true, end_slice();
                    return;
            }
            return;
        case 0x40: mem_regs[r / 2 & 0x3F] = v; return;
        case 0x50:
            switch (r & 0xFF) {
                case 0x00: dsp->to_dsp_top = v; return;
                case 0x02: return dsp->mail(*this, v);
                case 0x0A: {
                    const u32 was = dsp_control;
                    dsp_control = (dsp_control & 0xA8 & ~v) | (dsp_control & 0x200) | (v & 0x0D54);
                    dsp->control(*this, was, v);
                    return dsp_interrupts();
                }
                case 0x12: ar_size = v; return;
                case 0x16: ar_mode = (v & ~1u) | 1; return;
                case 0x1A: ar_refresh = v; return;
                case 0x20: ar_mem = (ar_mem & 0xFFFF) | (v & 0x3FF) << 16; return;
                case 0x22: ar_mem = (ar_mem & ~0xFFFFu) | (v & 0xFFE0); return;
                case 0x24: ar_addr = (ar_addr & 0xFFFF) | v << 16; return;
                case 0x26: ar_addr = (ar_addr & ~0xFFFFu) | (v & 0xFFE0); return;
                case 0x28: ar_count = (ar_count & 0xFFFF) | v << 16; return;
                case 0x2A: ar_count = (ar_count & ~0xFFFFu) | (v & 0xFFE0); return aram_dma();
                case 0x30: dma_start = (dma_start & 0xFFFF) | (v & (wii ? 0x1FFF : 0x3FF)) << 16; return;
                case 0x32: dma_start = (dma_start & ~0xFFFFu) | (v & 0xFFE0); return;
                case 0x36: {
                    const bool was = dma_length & 0x8000;
                    dma_length = v;
                    if (!(v & 0x8000)) at[E_AUDIO] = NEVER;
                    else if (!was) dma_left = 0, audio_event();
                    return;
                }
            }
            return;
        case 0x60: {
            const u32 k = w / 4;
            static const bool tell = getenv("DI");
            if (tell) LOG("[disc] %.4f s: %u = %08x at %08x, pending %d\n", time() / (double)hz(), k, v, cpu.pc, at[E_DISC] != NEVER);
            if (k == 0) {
                di[0] = (di[0] & 0x54 & ~v) | (v & 0x2A);
                return di_interrupts();
            }
            if (k == 1) { di[1] = (di[1] & 4 & ~v) | (v & 2) | (di[1] & 1); return di_interrupts(); }
            if (k > 9) return;
            di[k] = v;
            if (k == 7 && v & 1) disc_command();
            return;
        }
        case 0x64:
            if (w == 0x34) {
                const u32 x = low(si[13] & ~0x80000000u), done = si[13] & 0x80000000;
                si[13] = (x & 0x4F7F7F7F & ~1u) | (v >> 31 && n == 4 ? 0 : done);
                if (x & 1 && n == 4) si[13] |= 1, serial_transfer();
                return si_interrupts();
            }
            if (w == 0x38) {
                const u32 x = low(0);
                si[14] &= ~(x & 0x0F0F0F0F);
                if (x >> 31) si[14] &= ~0x10101010u;  // (the output buffers were sent)
                return;
            }
            si[w / 4] = low(si[w / 4]);
            return;
        case 0x68: {
            const u32 ch = w / 0x14;
            if (ch > 2) return;
            Exi &e = exi[ch];
            switch (w % 0x14) {
                case 0: {
                    const u32 old = e.csr, x = low(old & ~0x80Au);
                    e.csr = (old & 0x80A & ~x) | (x & 0x27F5);
                    exi_select(ch, old);
                    return exi_interrupts();
                }
                case 4: e.mar = v & 0x03FFFFE0 & (wii ? ~0u : 0x03FFFFE0); if (wii) e.mar = v & 0x1FFFFFE0; return;
                case 8: e.len = v; return;
                case 12: e.cr = v; if (v & 1) exi_transfer(ch); return;
                default: e.data = low(e.data); return;
            }
        }
        case 0x6C:
            switch (w) {
                case 0: {
                    const u32 was = ai_control, x = low(was & ~8u);
                    const u32 count = ai_samples();
                    ai_control = (x & 0x77) | (was & 8 & ~x);
                    if (n < 4 && !(a & 3)) ai_control = was;
                    ai_count = x & 0x20 ? 0 : count, ai_since = time(), ai_control &= ~0x20u;
                    irq(INT_AI, ai_control & 8 && ai_control & 4);
                    return ai_schedule();
                }
                case 4: ai_volume = v; return;
                case 12: ai_when = v; return ai_schedule();
            }
            return;
    }
    static u32 told = 0;
    if (told++ < 20) LOG("[hw] write of %08x to %08x at %08x\n", v, a, cpu.pc);
}

// ---- the graphics FIFO
// The processor's 32-byte bursts go to memory where the processor interface says; when the command processor reads the same buffer
// (linked), it's done here at once.
void System::flush_pipe() {
    const u8 *from = pipe.data();
    u32 n = (u32)(cpu.wgp - from) & ~31u;
    const u32 rest = (u32)(cpu.wgp - from) & 31;
    if (!n) return;
    if (host.late) look_for_drawer();
    cpu.wgp = pipe.data();  // (what runs below may look)
    const u32 size = fifo_end + 32 > fifo_base ? fifo_end - fifo_base + 32 : 0;
    const bool linked = cp[1] & 16;
    const auto full = [&] { return linked && cp32(0x30) + 64 > size; };
    while (n && size >= (linked || !fifo_base ? 64 : 32)) {  // (a list of its own can be of just one line)
        if (full() && (cp_run(), full())) {  // and nobody reads: the processor would wait. It can't here: the rest is kept, and nothing goes over what's there
            memmove(pipe.data(), from, n + rest), cpu.wgp = pipe.data() + n + rest;
            static u32 told = 0;
            if (told++ < 5) LOG("[gx] field %u: the program's list is full, %u bytes wait\n", frames, n + rest);
            return cp_interrupts();
        }
        // (it begins again right after its end and nowhere else: programs point it outside, as a Wii's larger memory, to fill a list of their own)
        const bool outside = fifo_write > fifo_end;
        u32 k = outside ? n : std::min(n, fifo_end + 32 - fifo_write);
        if (linked) k = std::min(k, size - 32 - cp32(0x30) & ~31u);
        if (is_ram(fifo_write, k)) memcpy(mem + fifo_write, from, k);
        from += k, n -= k, fifo_write += k;
        if (!outside && fifo_write > fifo_end) fifo_write = fifo_base;
        if (linked) set_cp32(0x34, fifo_write), set_cp32(0x30, cp32(0x30) + k), cp_run();
    }
    memmove(pipe.data(), from, rest);
    cpu.wgp = pipe.data() + rest;
    cp_interrupts();
}

void System::cp_run() {
    if (!(cp[1] & 1)) return;
    const u32 base = cp32(0x20), end = cp32(0x24), stop = cp32(0x3C);
    if (end < base || end >= 0x20000000) return;
    u32 at_ = cp32(0x38), left = cp32(0x30);
    const bool breaks = cp[1] & 2;  // (32 only asks to be told: programs take it off when told, and the reader stays there)
    while (!cp_at_break) {
        if (breaks && at_ == stop) { cp_at_break = true; break; }
        if (left < 32) break;
        u32 k = std::min(left, end + 32 - at_) & ~31u;
        if (breaks && stop > at_ && stop - at_ < k) k = stop - at_;
        if (!k || at_ < base || at_ > end) break;
        // Some programs say which picture is seen and at once give the chip all of the next one, made beforehand. That's drawn after the first is shown, not
        // before: it was one or the other by a few instructions, and the chip had two pictures between two showings, then none
        if (put_off == LAST_LINES && !shown) { if (at[E_SHOW] > time()) schedule(E_SHOW, 0); break; }
        const u64 t0 = ticks_now();
        feeder->send(mem + at_, k);
        g_spent.walking += ticks_now() - t0;
        at_ += k, left -= k;
        if (at_ > end) at_ = base;
    }
    set_cp32(0x38, at_), set_cp32(0x30, left);
}
void System::goes_on() { if (cp32(0x30) >= 32) cp_run(), cp_interrupts(); }
void System::cp_interrupts() {
    const u32 d = cp32(0x30);
    irq(INT_CP, (cp_at_break && cp[1] & 32) || (cp[1] & 4 && d > cp32(0x28)) || (cp[1] & 8 && d < cp32(0x2C)));
}
Gx &System::gx_now() { return feeder->finish(), *gx; }
void System::pe_later(bool finish, u32 token, u64 cost) {
    // (a token comes twice, one of them to interrupt: both are told at once)
    if (cost > 16 || pe_waiting.empty() || pe_waiting.back().at != pe_busy) pe_busy = std::max(pe_busy, time()) + cost;
    pe_waiting.push_back({pe_busy, finish, token, feeder->next(), cost, time()});
    if (pe_waiting.size() == 1) schedule(E_PE, pe_busy - time());
}
void System::pe_told() {
    for (; !pe_waiting.empty() && pe_waiting.front().at <= time(); pe_waiting.pop_front()) {
        PeEvent &e = pe_waiting.front();
        // Its reading isn't over. A program with nothing else to do waits; one that's busy goes on, for a chip that takes longer some times
        // than others is nothing new to it. When others run the same program (`same`), it can't be by how this console's reader goes: always as
        // late as that much drawing often is. The end of what's next to nothing is told in its time: a horror game asks for that of a few registers' setting,
        // and only then gives the function that's called at each end, which waits for ever if it's called for that one
        // (Not so its tokens: there are engines that put one after each thing they draw, hundreds in a field)
        const u64 more = std::max<u64>(hz() / 40000, pe_late / 3);
        if (!idle && (same ? pe_late < std::min<u64>(e.cost / 4, hz() / 400) : !chip_waits && pe_late + more <= std::min<u64>(e.finish ? e.cost * 8 : ~0ull, hz() / 250) && !feeder->read(e.job))) {
            e.at = time() + more, pe_late += more, g_spent.told_late++;
            break;
        }
        const bool stands = idle && e.finish && !feeder->read(e.job) && e.asked + (u64)(0.85 * field_seconds() * hz()) > next_field();
        if (stands && late_end.due && pe_waiting.size() == 1) {
            late_end.due = false, late_end.looks = true, late_end.fields = 0, late_end.before = late_end.waits;
            e.at = next_field() + 6 * vi_line_time();
            break;
        }
        const u64 t0 = stands ? ticks_now() : 0;
        pe_late = 0, feeder->finish(e.job);
        if (stands) late_end.waited += ticks_now() - t0;
        pe_event(e.finish, e.token);
    }
    if (!pe_waiting.empty()) schedule(E_PE, pe_waiting.front().at - time());
}
bool System::settled() const { return at[E_DISC] == NEVER && !dsp->mixing && (!ipc || ipc->reading.empty()); }
void System::pe_event(bool finish, u32 token) {
    static const bool tell = getenv("PE");
    if (tell) LOG("[pe] field %u: %s %x, control %x\n", frames, finish ? "finish" : "token", token, pe[5]);
    if (finish) pe[5] |= 8, irq(INT_PE_FINISH, pe[5] & 2);
    else {
        pe[7] = token;
        if (token >> 16) pe[5] |= 4, irq(INT_PE_TOKEN, pe[5] & 1);
    }
}

// ---- video
u32 System::vi_lines() const {
    const u32 format = vi[1] >> 8 & 3;
    if (vi[1] & 4) return format == 1 ? 312 : 263;  // not interlaced: each field alone
    return format == 1 ? 625 : 525;
}
u64 System::vi_line_time() const {
    const bool pal = (vi[1] >> 8 & 3) == 1, fast = vi[0x36] & 1;  // (progressive: a 54 MHz clock)
    return (!pal ? hz() * 1001ull / 15750000 : quick ? hz() * 1001ull / 18750000 : hz() / 15625) / (fast ? 2 : 1);
}
u32 System::now_1970() const { return host.clock ? host.clock + frames / 60 : ::time(nullptr) + host.ahead; }
double System::field_seconds() const { return other ? other->seconds() : (double)vi_line_time() * vi_lines() / (vi[1] & 4 || vi[0x36] & 1 ? 1 : 2) / hz(); }
// The beam's four interrupts, each at a place in a line. They come at the middle of theirs: programs ask where the beam is right after the one that's at the
// second half of a field's last line, and want to hear that line and the next field
void System::beam_event() {
    bool any = false;
    for (u32 j = 0x18; j < 0x20; j += 2) {
        if (vi[j] >> 12 & 1 && (vi[j] & 0x3FF) == vi_line) vi[j] |= 0x8000;
        any |= vi[j] >> 15 && vi[j] >> 12 & 1;
    }
    irq(INT_VI, any);
}
void System::video_event() {
    vi_line_at = time();
    const u32 lines = vi_lines();
    if (++vi_line > lines) vi_line = 1;
    schedule(E_VIDEO, vi_line_time());
    for (u32 j = 0x18; j < 0x20; j += 2) if (vi[j] >> 12 & 1 && (vi[j] & 0x3FF) == vi_line) schedule(E_BEAM, vi_line_time() / 2 + 8);
    const bool interlaced = !(vi[1] & 4) && !(vi[0x36] & 1);
    if (joy && vi_line % 32 == 0) joy->run(joy_time(time()));
    const u32 into = interlaced && vi_line > lines / 2 ? vi_line - lines / 2 : vi_line;  // (lines of this field)
    if (into > 8 && vi_line % 128 == 8) serial_poll();  // (the one at a field's beginning is `show`'s)
    if (into != 1) return;
    if (!shown) show();
    frames++, shown = false, put_off = 0;
    if (joy) joy->field(joy_time(time()));
    if (mods) mods->field();
    schedule(E_SHOW, 3 * vi_line_time());
}
// A field's picture is given when the program has said which it is: it keeps the address of one that's finished until the interrupt at a field's
// beginning, and writes it then, before the beam gets to where the picture is. Taken any sooner, the one of before would be seen for a field more.
// And that's when the controllers are read: right after it the program goes on, and what it reads first is them. So they're polled at once, and the
// remotes send what they'd have sent some milliseconds later
// One that has its interrupts off at that moment, or that is still in what it does at them, hasn't said it yet: it's waited for, line by line, until
// the beam is about to get there. (Else the picture of before is seen again and the next one never is, some times each five seconds.)
// And some have a single place for all their pictures: they're copied there right then, over the one that was seen. So is that waited for (`awaited`)
bool System::at_retrace() {
    if (put_off == LAST_LINES || (cpu.msr & MSR_EE && !awaited())) return false;
    return put_off++, schedule(E_SHOW, vi_line_time()), true;
}
void System::picture_copied(u32 to) {
    one_place = to == copied_to, copied_to = to, copied_in = frames;
    if (one_place && !shown) put_off = LAST_LINES, schedule(E_SHOW, hz() / 500000);
}
void System::show() {
    shown = true, at[E_SHOW] = NEVER;
    const bool interlaced = !(vi[1] & 4) && !(vi[0x36] & 1);
    Picture p;
    auto address = [&](u32 r) { const u32 v = vi[r / 2] << 16 | vi[r / 2 + 1]; return (v & 0xFFFFFF) << (vi[0xE] >> 12 & 1 ? 5 : 0); };  // (the top one's bit is for both)
    const u32 top = address(0x1C), bottom = address(0x24), std = (vi[0x24] & 255) * 32, wide = (vi[0x24] >> 8 & 127) * 16, high = vi[0] >> 4 & 0x3FF;
    p.on = vi[1] & 1 && top, p.addr = top, p.width = wide, p.stride = std, p.height = high;
    if (interlaced && std >= 2 * 2 * wide) p.addr = bottom ? std::min(top, bottom) : top, p.stride = std / 2, p.height = 2 * high;
    if (host.present) host.present(p);
    goes_on(), keep_up();
    // (after the picture: that may wait for the screen, and what's pressed is seen the sooner the later it's read)
    if (same) same->field(*this);
    if (host.pad) for (int k = 0; k < 4; k++) host.pad(k, pads[k]);
    serial_poll();
    if (ipc && at[E_REMOTE] - time() <= hz() / 200) {
        const u64 next = at[E_REMOTE], each = hz() / 200;
        ipc->bt_tick(*this), schedule(E_REMOTE, next + each - time());  // (as many a second as ever)
    }
}

// ---- the serial interface: controllers
void System::si_interrupts() {
    si[13] = si[14] & 0x20202020 ? si[13] | 0x10000000 : si[13] & ~0x10000000u;
    irq(INT_SI, (si[13] >> 31 && si[13] >> 30 & 1) || (si[13] >> 28 & 1 && si[13] >> 27 & 1));
}
void System::serial_poll() {
    for (u32 ch = 0; ch < 4; ch++) {
        if (!(si[12] >> (7 - ch) & 1) || joy_port == (int)ch) continue;  // (a question on its way has the cable)
        const Pad &p = pads[ch];
        // (an Advance doesn't know the controllers' question)
        if (!p.connected || (joy && joy->there(ch))) { si[3 * ch + 1] = 0x80000000, si[14] |= 0x08000000u >> 8 * ch; continue; }
        if ((si[3 * ch] >> 16 & 255) == 0x40) motor[ch] = (si[3 * ch] & 3) == 1;
        si[3 * ch + 1] = (u32)(p.buttons | 0x80) << 16 | p.x << 8 | p.y;
        si[3 * ch + 2] = (u32)p.cx << 24 | p.cy << 16 | p.l << 8 | p.r;
        si[14] |= 0x20000000u >> 8 * ch;
    }
    si_interrupts();
    if (host.feel) for (u32 k = 0; k < 4; k++) if (const bool on = motor[k] && motors && pads[k].connected; on || felt[k]) {
        Feel f;
        if (on) f.motor(k_motor);
        felt[k] = on, host.feel(k, f);
    }
}
void System::serial_transfer() {
    const u32 ch = si[13] >> 1 & 3;
    u8 out[128];
    for (u32 k = 0; k < 32; k++) put32(out + 4 * k, si[32 + k]);
    const u8 cmd = out[0];
    if (joy && joy->there(ch)) {  // five us a bit, there and back. It hears the question when all of it got there
        const u32 there = si[13] >> 16 & 0x7F, back = si[13] >> 8 & 0x7F, out_n = there ? there : 128, in_n = back ? back : 128;
        const u64 byte = hz() / 25000;
        si[14] &= ~(0x0F000000u >> 8 * ch), si[13] &= ~0x20000000u;
        joy_port = ch, joy->command(ch, joy_time(time() + byte * out_n), out, out_n);
        return schedule(E_SERIAL, byte * (out_n + in_n));
    }
    si[14] &= ~(0x0F000000u >> 8 * ch), si[13] &= ~0x20000000u;
    const Pad &p = pads[ch];
    if (!p.connected) si[14] |= 0x08000000u >> 8 * ch, si[13] |= 0x20000000;
    else if (cmd == 0 || cmd == 0xFF) out[0] = 9, out[1] = 0, out[2] = 0;
    else if (cmd == 0x41 || cmd == 0x42) {
        put16(out, p.buttons | 0x80);
        out[2] = 128, out[3] = 128, out[4] = 128, out[5] = 128, out[6] = out[7] = out[8] = out[9] = 0;
    } else if (cmd == 0x40) motor[ch] = (out[2] & 3) == 1, put16(out, p.buttons | 0x80), out[2] = p.x, out[3] = p.y, out[4] = p.cx, out[5] = p.cy, out[6] = p.l, out[7] = p.r;
    for (u32 k = 0; k < 32; k++) si[32 + k] = be32(out + 4 * k);
    schedule(E_SERIAL, hz() / 20000);
}

void System::serial_done() {
    if (joy_port >= 0) {
        u8 in[5];
        const u32 n = joy->answer(in), back = si[13] >> 8 & 0x7F, in_n = back ? back : 128, ch = joy_port;
        if (n < in_n) si[14] |= (n ? 0x01000000u : 0x08000000u) >> 8 * ch, si[13] |= 0x20000000;  // too short, or nobody there
        for (u32 k = 0; k < std::min(n, in_n); k++) { const u32 to = 24 - 8 * (k & 3); si[32 + k / 4] = (si[32 + k / 4] & ~(255u << to)) | (u32)in[k] << to; }
        joy_port = -1;
    }
    si[13] |= 0x80000000, si[13] &= ~1u, si_interrupts();
}

// ---- the expansion interface: the clock, the settings, the serial console, memory cards
void System::exi_interrupts() {
    bool any = false;
    if (lan && lan->raised()) exi[2].csr |= 2;  // (its call comes by the third channel)
    for (u32 ch = 0; ch < 3; ch++) {
        Exi &e = exi[ch];
        if (ch < 2 && cards[ch].interrupt) e.csr |= 2, cards[ch].interrupt = false;
        if (ch == 1 && mic && std::exchange(mic->calls, false)) e.csr |= 2;
        any |= (e.csr & 2 && e.csr & 1) || (e.csr & 8 && e.csr & 4) || (e.csr & 0x800 && e.csr & 0x400);
    }
    irq(INT_EXI, any);
}
void System::plug_in(bool yes) { microphones = yes; if (ipc) ipc->usb_look(*this); }
void System::lan_on(Wire &w) { lan.reset(new Lan(w)), schedule(E_LAN, hz() / 1000); }
void System::exi_select(u32 ch, u32 old) {
    const u32 now = exi[ch].csr >> 7 & 7, was = old >> 7 & 7;
    if (now == was) return;
    if (ch == 0 && now & 2) exi_pos = 0, exi_command = 0;
    if (ch == 0 && now & 4 && lan) lan->select();
    if (ch == 0 && was & 2 && (exi_command & 0x7FFFFF00) == 0x20010000 && !exi_text.empty()) {
        if (host.console) host.console(exi_text.data(), exi_text.size());
        exi_text.clear();
    }
    if (ch == 1 && now & 1 && mic) mic->select();
    if (ch == 1 && mic && was & 1 && mic->on() != (at[E_MIC] != NEVER)) mic->on() ? schedule(E_MIC, hz() * mic->piece() / mic->rate()) : void(at[E_MIC] = NEVER);
    if (ch > 1) return;
    Card &c = cards[ch];
    if (now & 1) c.pos = 0;
    else if (was & 1 && !c.data.empty() && c.pos) {
        static const bool tell = getenv("CARD");
        if (tell) LOG(" (%u bytes)", c.pos);
        if (c.command == 0xF1 && c.pos >= 3) memset(&c.data[c.addr & (c.data.size() - 1) & ~8191u], 0xFF, 8192), c.writing = c.dirty = true;
        if (c.command == 0xF2) c.writing = c.dirty = true;
        if (c.command == 0xF4) std::fill(c.data.begin(), c.data.end(), 0xFF), c.writing = c.dirty = true;
        if (c.writing) schedule(E_EXI, hz() / 5000), c.quiet = 0;  // (never at once: programs note what comes next after they've asked)
        c.pos = 0;
    }
}
u8 System::card_byte(Card &c, u8 v) {
    const u32 n = c.pos++;
    static const bool tell = getenv("CARD");
    if (tell && !n) LOG("\n[card] %02x", v);
    else if (tell && n < 5) LOG(" %02x", v);
    if (!n) return c.command = v, 0xFF;
    const u32 mask = c.data.size() - 1;
    switch (c.command) {
        case 0x00: { const u32 id = c.data.size() >> 17; return n < 2 ? 0 : id >> (24 - 8 * (n - 2 & 3)) & 255; }
        case 0x83: return c.writing ? c.status ^ 0x81 : c.status;  // (busy, not ready)
        case 0x85: return n < 2 ? 0 : n & 1 ? 0x21 : 0xC2;
        case 0x89: c.status &= ~0x18; return 0xFF;
        case 0x52: case 0xF2: case 0xF1:
            if (n == 1) c.addr = v << 17;
            else if (n == 2) c.addr |= v << 9;
            else if (n == 3 && c.command != 0xF1) c.addr |= (v & 3) << 7;
            else if (n == 4 && c.command != 0xF1) c.addr |= v & 0x7F;
            else if (c.command == 0x52 && n >= 5 + 4) return c.data[c.addr++ & mask];
            else if (c.command == 0xF2) { c.data[c.addr & mask] &= v; c.addr = (c.addr & ~127u) | ((c.addr + 1) & 127); }
            return 0xFF;
    }
    return 0xFF;
}
void System::card_open(u32 n) {
    Card &c = cards[n];
    if (host.saves.empty()) return;
    c.path = host.saves + (n ? "/card-b.raw" : "/card-a.raw");
    if (!host.home.empty() && disc && !n) return c.folder = std::make_unique<saves::Card>(), c.data = c.folder->open(saves::Card::folder_of(host.home, disc->id), disc->id, c.path, !same), void();
    c.data = saves::Card::empty(251, disc && disc->id[3] == 'J'), c.file.path = c.path, c.file.open(c.data);
}
std::function<std::map<std::string, std::vector<u8>>()> System::kept(const std::string &home, const Disc &d) {
    using All = std::map<std::string, std::vector<u8>>;
    const std::string id = d.id, saves = home + "/saves/" + id;
    if (d.wii) return [=, title = Ipc::title_of(&d)] { return All{{"wii.nand", Ipc::whole(home, saves, title)}}; };
    return [=] { return All{{"card-a.raw", saves::Card::look(saves::Card::folder_of(home, id.c_str()), id.c_str(), saves + "/card-a.raw")}}; };
}
void System::card_save(u32 n) {
    Card &c = cards[n];
    if (!c.dirty || c.path.empty()) return;
    c.dirty = false;
    keeper.post([this, n, &c, data = c.data] { if (!(c.folder ? c.folder->write(data) : c.file.write(data))) card_not_written[n] = true; });
}
u32 System::exi_rom(u32 v, u32 bytes, bool out) {  // channel 0's chip: a command word, then its data
    u32 r = 0;
    for (u32 k = 0; k < bytes; k++) {
        const u8 b = v >> (24 - 8 * k);
        if (exi_pos < 4) { exi_command = exi_command << 8 | b, exi_pos++; continue; }
        const u32 n = exi_pos++ - 4, at_ = (exi_command & 0x7FFFFFFF) >> 6;
        u8 x = 0;
        switch (exi_command & 0x7FFFFF00) {
            case 0x20000000: x = (now_1970() - 946684800) >> (24 - 8 * (n & 3)); break;  // seconds since 2000
            case 0x20000100: { u8 &s = sram[n & 63]; if (exi_command >> 31) { if (out) s = b; } else x = s; break; }
            case 0x20010000: if (out && exi_command >> 31 && b) exi_text += b == '\r' ? '\n' : (char)b; break;
            default:  // the chip's own contents: only the western letters are here (not the system's program, nor the Japanese ones)
                if (at_ < 0x1FCF00 || at_ >= 0x1FFF00 || !host.letters) break;
                if (letters.empty() || (!n && at_ == 0x1FCF00)) {  // (how the program that asks for them takes them, by its own words)
                    bool further = false;
                    for (u32 a = 0x3000; a < 0x800000 && !further; a += 4) further = be32(ram(a)) == 0x80010018 && be32(ram(a + 4)) == 0x80810020 && be32(ram(a + 8)) == 0x7C000E70;
                    if (letters.empty() || further != letters_further) letters = rom_font(host.letters, letters_further = further), letters.resize(0x3000);
                }
                if (at_ + n < 0x1FFF00) x = letters[at_ + n - 0x1FCF00];
        }
        r |= x << (24 - 8 * k);
    }
    return r;
}
void System::exi_transfer(u32 ch) {
    Exi &e = exi[ch];
    const u32 cs = e.csr >> 7 & 7, mode = e.cr >> 2 & 3;  // 0 read, 1 write, 2 both
    auto byte = [&](u8 v) -> u8 {
        if (cs == 1 && ch < 2 && !cards[ch].data.empty()) return card_byte(cards[ch], v);
        if (cs == 1 && ch == 1 && mic) return mic->byte(mode ? v : 0);
        if (ch == 0 && cs == 2) return exi_rom((u32)v << 24, 1, mode) >> 24;
        if (ch == 0 && cs == 4 && lan) return lan->byte(v, mode);
        return cs == 1 && ch < 2 ? 0xFF : 0;
    };
    if (e.cr & 2) {
        for (u32 k = 0; k < e.len; k++) {
            u8 *m = mem + e.mar + k;
            const u8 r = byte(mode ? *m : 0);
            if (mode != 1) *m = r;
        }
    } else {
        const u32 n = (e.cr >> 4 & 3) + 1;
        u32 r = 0;
        for (u32 k = 0; k < n; k++) r |= (u32)byte(mode ? e.data >> (24 - 8 * k) : 0) << (24 - 8 * k);
        if (mode != 1) e.data = r;
    }
    e.cr &= ~1u, e.csr |= 8;
    exi_interrupts();
}

// ---- the disc drive
void System::di_interrupts() { irq(INT_DI, (di[0] & 0x10 && di[0] & 8) || (di[0] & 4 && di[0] & 2) || (di[0] & 0x40 && di[0] & 0x20) || (di[1] & 4 && di[1] & 2)); }
void System::disc_command() {
    const u32 cmd = di[2] >> 24;
    u64 took = hz() / 5000;
    di[8] = 0;
    switch (cmd) {
        case 0x12: if (di[6] >= 32 && is_ram(di[5], 32)) memset(ram(di[5]), 0, 32), put32(ram(di[5]) + 4, 0x20010608), put32(ram(di[5]) + 8, 0x61000000); break;
        case 0xA8: {
            const u64 from = (u64)di[3] << 2;
            const u32 n = std::min(di[6], di[4] ? di[4] : di[6]);
            if (!disc || !is_ram(di[5], n) || cover_open()) {
                di_error = di[8] = cover_open() ? 0x01023A00 : 0x03023A00, di[0] |= 4, di[7] &= ~1u;
                return di_interrupts();
            }
            disc_job = worker.post([this, from, to = ram(di[5]), n] { if (!disc->read(from, to, n)) disc_failed = true; });
            di[5] += n, di[6] -= n;
            took = hz() / 2000 + (u64)n * hz() / (12 << 20);
            break;
        }
        case 0xE3: change_disc(); break;
        case 0xAB: case 0xE4: break;
        case 0xE0: di[8] = !disc || cover_open() ? 0x01023A00 : std::exchange(di_error, 0); break;
        case 0xE1:
            disc_sound.waits = !disc_when_read;
            if (di[2] >> 16 & 1) disc_sound.stop();
            else disc_sound.play(disc, (u64)di[3] << 2, di[4]);
            break;
        case 0xE2: di[8] = disc_sound.status(di[2] >> 16 & 255); break;
        default: LOG("[disc] command %08x\n", di[2]);
    }
    schedule(E_DISC, took);
}

// Programs give up on a drive that hasn't answered in some seconds of theirs, for good: one on a network that went away has to be waited for out of their time
void System::drive_waits(u64 job) {
    if (slow_job != job) slow_job = job, slow_since = time();
    else if (host.stands && time() - slow_since > 3 * hz()) host.stands([this, job] { return worker.ended(job); }), slow_since = time();
    schedule(E_DISC, hz() / 5000);
}

// Its cover, when the program waits for another disc: open after a second, shut after one more, as if somebody had changed it
void System::change_disc() {
    if (!other_disc || !disc || wii || at[E_COVER] != NEVER) return;
    cover_job = worker.post([this] { coming = other_disc(*disc); });
    schedule(E_COVER, hz());
}
void System::cover_event() {
    if (disc_when_read && !worker.ended(cover_job)) return schedule(E_COVER, hz() / 100);
    worker.wait(cover_job);
    if (!coming) return;
    if (!cover_open()) di[1] |= 5, schedule(E_COVER, hz());
    else {
        worker.finish();
        disc_sound.forget();
        LOG("[disc] %s, disc %d is in the drive now\n", coming->id, coming->number + 1);
        changed = std::move(coming), disc = changed.get(), starts_of = nullptr, di_error = 0, di[1] = (di[1] & ~1u) | 4;
    }
    di_interrupts();
}

// ---- sound: the streaming interface's sample counter, the DMA that plays, the audio memory
u32 System::ai_samples() const {
    if (!(ai_control & 1)) return ai_count;
    return ai_count + (u32)((time() - ai_since) * (ai_control & 2 ? 48000 : 32000) / hz());
}
void System::ai_schedule() {
    at[E_SAMPLES] = NEVER;
    if (!(ai_control & 1) || !(ai_control & 4)) return;
    const u32 left = ai_when - ai_samples();
    schedule(E_SAMPLES, std::max<u64>(1, (u64)(left ? left : 1u << 31) * hz() / (ai_control & 2 ? 48000 : 32000)));
}
void System::audio_event() {  // one buffer done, or the first: the next one starts, and its program is told to make another
    if (!(dma_length & 0x8000)) return;
    const u32 blocks = dma_length & 0x7FFF, rate = ai_control & 0x40 ? 32000 : 48000;
    dma_at = dma_start;
    if (blocks && host.sound && is_ram(dma_at, blocks * 32)) {
        static std::vector<s16> out;
        out.resize(blocks * 16);
        const u8 *m = ram(dma_at);
        for (u32 k = 0; k < blocks * 16; k += 2) out[k] = be16(m + 2 * k + 2), out[k + 1] = be16(m + 2 * k);  // (the right side is first)
        if (ipc && remotes_loud > 0) ipc->speakers(out.data(), blocks * 8, rate, remotes_loud);
        if (disc_sound.on && ai_control & 1) disc_sound.add(disc, out.data(), blocks * 8, rate, ai_control & 2 ? 48000 : 32000, ai_volume);
        host.sound(out.data(), blocks * 8, rate);
    }
    schedule(E_AUDIO, (u64)std::max(blocks, 1u) * 8 * hz() / rate);
    dsp_control |= 8;
    dsp_interrupts();
}
void System::dsp_interrupts() { irq(INT_DSP, (dsp_control & 8 && dsp_control & 16) || (dsp_control & 0x20 && dsp_control & 0x40) || (dsp_control & 0x80 && dsp_control & 0x100)); }
void System::aram_dma() {
    const u32 n = ar_count & 0x7FFFFFFF;
    const bool out = ar_count >> 31;
    if (aram && is_ram(ar_mem, n) && n <= 16 << 20) {
        u8 *m = ram(ar_mem);
        const u32 a = ar_addr & 0x3FFFFFF, k = a < 16u << 20 ? std::min(n, (16u << 20) - a) : 0;  // (past its end there's nothing)
        out ? memcpy(m, aram + a, k) : memcpy(aram + a, m, k);
        // Early programs find out its size with this setting, by which its first 4 MB come again after them
        if (!out && (ar_size & 15) == 4 && a < 4u << 20) memcpy(aram + a + (4 << 20), m, std::min(k, (12u << 20) - a));
        if (out) memset(m + k, 0, n - k);
    }
    ar_mem += n, ar_addr += n, ar_count &= 0x80000000;
    // It takes the console 246 cycles for each 32 bytes. Programs ask for it and only then write down that it's under way: done at once, one never knew that it had ended
    dsp_control |= 0x200;
    schedule(E_ARAM, std::max<u64>((u64)(n / 32) * 246 * hz() / 486000000, 100));
}

// ---- programs
void System::boot_state() {
    auto w = [&](u32 a, u32 v) { put32(ram(a), v); };
    w(0x20, 0x0D15EA5E), w(0x24, 1), w(0x28, 0x01800000), w(0x2C, wii ? 0x10000006 : 3), w(0x30, 0), w(0x34, 0x817FE8C0), w(0xCC, 0);
    w(0xD0, 0x01000000), w(0xF0, 0x01800000), w(0xF8, hz() / 3), w(0xFC, hz());
    const u64 tb = (u64)((host.clock ? host.clock : ::time(nullptr) + host.ahead) - 946684800) * (hz() / 12);
    cpu.tb_offset = (s64)tb, w(0x30D8, tb >> 32), w(0x30DC, (u32)tb);
    if (wii) ipc->boot_state(*this), ipc->open_nand(*this), ipc->usb_look(*this), schedule(E_REMOTE, hz());
    cpu.gpr[1] = 0x816FFFF0;
    cpu.spr[SPR_HID2] = 0xE0000000, cpu.spr[SPR_HID0] = 0x0011C464, cpu.spr[SPR_WPAR] = 0x0C008000;
    card_open(0);
}

bool System::load_dol(const u8 *f, size_t size) {
    text.clear();
    auto put = [&](u32 addr, u64 at_, u32 n, u32 room, bool runs) {
        if (!room) return true;
        if (!is_ram(addr, room) || at_ + n > size) return LOG("[load] a section at %08x of %x bytes doesn't fit\n", addr, room), false;
        memcpy(ram(addr), f + at_, n), memset(ram(addr) + n, 0, room - n);
        if (runs) text.push_back({addr, addr + (n & ~3u)});
        return true;
    };
    if (size > 0x34 && be32(f) == 0x7F454C46) {
        if (f[4] != 1 || f[5] != 2 || be16(f + 18) != 20) return LOG("[load] an ELF file, but not a PowerPC one\n"), false;
        const u32 ph = be32(f + 28), es = be16(f + 42), n = be16(f + 44);
        entry = be32(f + 24);
        for (u32 k = 0; k < n && ph + (k + 1) * es <= size; k++) {
            const u8 *p = f + ph + k * es;
            if (be32(p) == 1 && !put(be32(p + 8), be32(p + 4), be32(p + 16), be32(p + 20), be32(p + 24) & 1)) return false;
        }
    } else {
        if (size < 0x100) return false;
        const u32 bss = be32(f + 0xD8), bss_size = be32(f + 0xDC);
        if (bss_size && is_ram(bss, bss_size)) memset(ram(bss), 0, bss_size);
        for (u32 k = 0; k < 18; k++)
            if (!put(be32(f + 0x48 + 4 * k), be32(f + 4 * k), be32(f + 0x90 + 4 * k), be32(f + 0x90 + 4 * k), k < 7)) return false;
        entry = be32(f + 0xE0);
    }
    cpu.pc = entry;
    if (!wii) widen_program();
    return true;
}

// A scene drawn wider (gx/wide.h) shows what the program leaves out because it isn't in a 4:3 one. The library most of the maker's own games
// share has one function that makes the four planes it's measured with: from an angle, a shape and a distance, at 4C, 50 and 54 of its object. It's
// known by reading those three and turning degrees to radians. There the shape is read by an instruction the processor doesn't have (sys_shape)
void System::widen_program() {
    u32 small[2] = {};  // the bases of the small data: r2, r13
    for (const Range &r : text) for (u32 p = r.lo; p + 8 <= r.hi && p < r.lo + 0x4000; p += 4) {
        const u32 w = be32(ram(p)), n = be32(ram(p + 4)), g = w >> 21 & 31;
        if (w >> 26 == 15 && !(w >> 16 & 31) && (g == 2 || g == 13) && (n >> 16 & 31) == g) {
            if (n >> 26 == 24) small[g == 13] = w << 16 | (n & 0xFFFF);
            if (n >> 26 == 14) small[g == 13] = (w << 16) + (s16)n;
        }
    }
    u32 found = 0;
    for (const Range &r : text) for (u32 p = r.lo; p < r.hi; p += 4) {
        const u32 w = be32(ram(p)), g = w >> 16 & 31;
        if (w >> 26 != 48 || (g != 2 && g != 13)) continue;
        const u32 from = small[g == 13] + (s16)w;
        if (!is_ram(from, 4) || be32(ram(from)) != 0x3C8EFA35) continue;
        u32 lo = p, shape = 0, has[32]{};
        while (lo > r.lo && p - lo < 0x80 && be32(ram(lo)) >> 16 != 0x9421) lo -= 4;
        // (many objects have a place or three angles there: a camera's first is turned to radians, and of the others each makes a product, the shape never such a one)
        u32 uses = 0;
        for (u32 q = lo, turns = 0, is[3] = {}; q < std::min(lo + 0xC0, r.hi) && be32(ram(q)) != 0x4E800020; q += 4) {
            const u32 v = be32(ram(q)), op = v >> 26, d = 1u << (v >> 21 & 31), at = ((v & 0xFFFF) - 0x4C) / 4;
            bool half = false;  // (of the angle)
            if (op == 59 && (v >> 1 & 31) == 25) for (const auto &[x, y] : {std::pair{v >> 16 & 31, v >> 6 & 31}, std::pair{v >> 6 & 31, v >> 16 & 31}})
                for (u32 k = 0; k < 3; k++) if (is[k] >> x & 1) { if (turns >> y & 1) uses |= 8 << k; else if (k) uses |= 1 << k; else half = true; }
            if (op == 48 || op == 50 || op == 59 || op == 63) turns &= ~d, is[0] &= ~d, is[1] &= ~d, is[2] &= ~d;
            if (op == 48 && (v & 0x1FFFFF) == (w & 0x1FFFFF)) turns |= d;
            else if (op == 48 && at < 3 && !(v & 3)) is[at] |= d;
            if (half) is[0] |= d;
        }
        if (uses != (8 << 0 | 1 << 1 | 1 << 2)) continue;
        for (u32 q = lo; q < std::min(lo + 0xC0, r.hi) && be32(ram(q)) != 0x4E800020; q += 4) {
            const u32 v = be32(ram(q)), at = v & 0xFFFF;
            if (v >> 26 != 48 || (at != 0x4C && at != 0x50 && at != 0x54)) continue;
            if ((has[v >> 16 & 31] |= 1 << (at - 0x4C) / 4) == 7) for (u32 k = lo; k <= q; k += 4) if (const u32 x = be32(ram(k)); x >> 26 == 48 && (x & 0x1FFFFF) == ((v & 0x1F0000) | 0x50)) shape = k;
        }
        if (shape) put32(ram(shape), (be32(ram(shape)) & 0x03FFFFFF) | 5 << 26), found++, LOG("[wide] what's out of sight is measured at %08x\n", shape);
    }
    if (!found) LOG("[wide] what's out of sight is measured by the program's own means\n");
}
double sys_shape(Cpu &c, u32 a) {
    System &s = system_of(c);
    if (std::find(s.measured.begin(), s.measured.end(), a - 0x50) == s.measured.end()) {
        if (s.measured.size() >= 32) s.measured.erase(s.measured.begin());
        s.measured.push_back(a - 0x50);
    }
    return s.widen ? 4 / 3.0 : 1;
}
// Some programs measure once, as a scene begins: the planes at the sides are put where they would be. Each is a direction, from the angle and the shape:
// what isn't one of them, in an object that's no longer there, doesn't have that very slope
void System::set_widen(bool on) {
    if (std::exchange(widen, on) == on) return;
    u32 planes = 0;
    const auto number = [&](u32 a) { return std::bit_cast<float>(be32(ram(a))); };
    for (const u32 at : measured) if (is_ram(at, 0x58)) {
        const float slope = number(at + 0x50) * std::tan(number(at + 0x4C) * (float)M_PI / 360), was = on ? slope : slope * 4 / 3, now = on ? slope * 4 / 3 : slope;
        if (!(slope > 0.01f && slope < 100)) continue;
        for (u32 p = at; p < at + 0x40; p += 4) {
            const float x = number(p), z = number(p + 8);
            if (!(std::fabs(number(p + 4)) < 0.0001f && std::fabs(x) > 0.001f) || std::fabs(x * x + z * z - 1) > 0.001f || std::fabs(std::fabs(z / x) / was - 1) > 0.001f) continue;
            const float n = 1 / std::sqrt(1 + now * now);
            put32(ram(p), std::bit_cast<u32>(std::copysign(n, x))), put32(ram(p + 8), std::bit_cast<u32>(std::copysign(n * now, z))), planes++;
        }
    }
    LOG("[wide] scenes are drawn %s: %u planes of %zu objects were moved\n", on ? "wider" : "as they are", planes, measured.size());
}

// The disc's program without its loader: the disc's header at 0, its file table at the top of memory, and the main program.
bool System::boot_disc() {
    u8 h[0x440];
    if (!disc || !disc->read(0, h, sizeof h)) return false;
    const u32 shift = disc->wii ? 2 : 0;
    const u64 dol = (u64)be32(h + 0x420) << shift, fst = (u64)be32(h + 0x424) << shift;
    const u32 fst_size = be32(h + 0x428) << shift, fst_room = std::max(fst_size, be32(h + 0x42C) << shift);
    u8 d[0x100];
    if (!disc->read(dol, d, sizeof d)) return false;
    u32 size = 0x100;
    for (u32 k = 0; k < 18; k++) size = std::max(size, be32(d + 4 * k) + be32(d + 0x90 + 4 * k));
    if (size > 24 << 20 || fst_room > 8 << 20) return LOG("[load] the disc's header makes no sense\n"), false;
    std::vector<u8> file(size);
    if (!disc->read(dol, file.data(), size)) return false;
    boot_state();
    memcpy(mem, h, 0x20);
    // the file table goes above the second header: that one may end in the program's arguments, and then the program takes all below them as free
    const u32 table = (0x81800000 - fst_room) & ~31u, bi2 = table - 0x2000;
    if (!disc->read(0x440, ram(bi2), 0x2000) || !disc->read(fst, ram(table), fst_size)) return false;
    if (wii) put32(ram(0x3110), bi2);  // (the free memory's end)
    put32(ram(0x34), bi2), put32(ram(0x38), table), put32(ram(0x3C), fst_room), put32(ram(0xF4), bi2), put32(ram(0xEC), 0x81800000);
    const u32 region = be32(ram(bi2) + 0x18);
    put32(ram(0xCC), region == 2 ? 1 : 0);
    if (wii && !same && !disc->installed && video_prefs.preset(disc->id)) {
        // The console's menu leaves VI running even when there is no framebuffer to display.
        // PAL60: PAL boot region, but 525 lines and a 59.94 Hz field rate. Keep the two
        // concepts separate. Do not select a framebuffer or force progressive scan.
        const bool european = wii_video::european(disc->id[3]);
        const bool fifty = european && !video_prefs.e60(disc->id[3]);
        put32(ram(0xCC), european ? 1 : 0);
        // VTR, DCR, HTR0/1, VTO/E and blanking. Timing values documented in YAGCD 5.3.
        static constexpr u16 hz60[] = {0x0F06,0x0001,0x4769,0x01AD,0x02EA,0x5140,0x0003,0x0018,0x0002,0x0019,0x410C,0x410C,0x40ED,0x40ED};
        static constexpr u16 hz50[] = {0x11F5,0x0101,0x4B6A,0x01B0,0x02F8,0x5640,0x0001,0x0023,0x0000,0x0024,0x4D2B,0x4D6D,0x4D8A,0x4D4C};
        static_assert(sizeof hz60 == sizeof hz50);
        memcpy(vi, fifty ? hz50 : hz60, sizeof hz60);
        vi[0x18] = fifty ? 0x1139 : 0x1107;
        vi[0x19] = fifty ? 0x01B1 : 0x01AE;
        vi[0x1A] = 0x1001, vi[0x1B] = 1;
        vi[0x1C] = vi[0x1D] = vi[0x1E] = vi[0x1F] = 1;
        vi[0x24] = 0x2850, vi[0x25] = 0x0100;
        schedule(E_VIDEO, vi_line_time());
    }
    if (region == 2 && !wii) {  // the console leaves its screen on, and programs tell the TV by it: PAL's 625 lines, fifty fields
        static const u16 pal[] = {0x11F5, 0x0101, 0x4B6A, 0x01B0, 0x02F8, 0x5640, 0x0001, 0x0023, 0x0000, 0x0024};
        memcpy(vi, pal, sizeof pal);
        vi[0x18] = 0x1139, vi[0x19] = 0x01B1, vi[0x1A] = 0x1001, vi[0x1B] = 0x0001;  // (it tells of each field)
    }
    text_gone = disc->installed != nullptr;  // (it starts with a loader, that puts another there)
    reads_copies = text_gone && disc->id[0] == 'F';  // (the oldest console's: its emulator paints with the chip and gives the picture its last touch itself)
    // (programs carry the names of the system's parts they're made with)
    static const char k_mic[] = "Dolphin SDK - MIC";
    if (!wii && (std::search(file.begin(), file.end(), k_mic, k_mic + sizeof k_mic - 1) != file.end())) mic.reset(new Mic), LOG("[mic] there's one in the second slot\n");
    return load_dol(file.data(), size);
}

void System::translate_all() {
    if (reference) return;
    if (code.pages) still.let_go(code);
    aside.finish(), making.clear();
    plat_code_memory(code);
    cpu.pages = code.pages, cpu.code = code.rx, cpu.ring = cpu.ring_at = code.ring;
    code.floats0 = !(cpu.gqr[0] & QUANTIZED);
    for (const Range &r : text) {
        std::vector<u32> entries;
        if (entry >= r.lo && entry < r.hi) entries.push_back(entry);
        // words of the data that look like addresses of code: tables of functions and of switches
        for (u32 p = 0; p < 0x01800000; p += 4) {
            const u32 v = be32(mem + p);
            if (v - r.lo < r.hi - r.lo && !(v & 3)) entries.push_back(v);
        }
        const u32 before = code.size;
        if (!translate(code, mem, r.lo, r.hi, entries)) { quit = true; return; }
        LOG("[code] %08x to %08x: %u instructions, %u bytes of AArch64 code, %u places to jump to\n", r.lo, r.hi, (r.hi - r.lo) / 4, code.size - before, (u32)entries.size());
    }
}
// (not when others run the same program: where a piece begins may change by a few cycles when an interrupt is seen)
bool System::translate_more() {
    if (reference || same || text_gone || new_tables || code.paged) return false;
    return translate_ahead(code, mem, [](const void *s, u32 a, u32 n) { return ((const System *)s)->is_ram(a, n); }, this);
}
