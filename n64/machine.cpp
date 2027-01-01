#include "machine.h"

#include <algorithm>
#include <cstdlib>

#include "gb.h"
#include "gfx.h"
#include "rsp.h"
#include "translate.h"

namespace n64 {

Machine::Machine() {
    ram = (u8 *)::operator new(RAM + 0x20000, std::align_val_t(0x10000)) + 0x10000;  // (translated code goes a little past both ends)
    memset(ram - 0x10000, 0, RAM + 0x20000);
    for (u64 &a : at) a = NEVER;
    memset((void *)&cpu, 0, sizeof cpu);
    cpu.ram = ram;
    for (auto &p : mempak) p.clear();
}
Machine::~Machine() { ::operator delete(ram - 0x10000, std::align_val_t(0x10000)); }

// ---- time
void Machine::schedule(Event e, u64 in) {
    at[e] = time() + in;
    if (at[e] < cpu.now + (u32)cpu.slice) {  // (this slice ends then)
        const s32 left = (s32)(at[e] - time());
        cpu.slice -= cpu.cycles - left, cpu.cycles = left;
    }
}
void Machine::end_slice() { cpu.slice -= cpu.cycles, cpu.cycles = 0; }

static constexpr u32 IP_RCP = 1 << 10, IP_TIMER = 1 << 15;
void Machine::irq(u32 bit, bool on) {
    mi_intr = on ? mi_intr | bit : mi_intr & ~bit;
    cpu.cause = mi_intr & mi_mask ? cpu.cause | IP_RCP : cpu.cause & ~IP_RCP;
    sys_check_interrupts(cpu);
}
static bool interrupted(const Cpu &c) { return (c.status & 7) == ST_IE && c.status & c.cause & ST_IM; }

void Machine::happens(Event e) {
    at[e] = NEVER;
    switch (e) {
        case E_VI: {
            irq(MI_VI, true);
            at[E_VI] = time() + field_time();
            break;
        }
        case E_SHOW: show(); break;
        case E_AI:
            ai_queue[0] = ai_queue[1], ai_busy--, irq(MI_AI, true);
            if (ai_busy) ai_start();
            break;
        case E_PI: pi[4] &= ~3u, pi[4] |= 8, irq(MI_PI, true); break;
        case E_SI: si[6] &= ~1u, si[6] |= 0x1000, irq(MI_SI, true); break;
        case E_SP:
            if (sp_waits) { at[E_SP] = time() + 2000, sp_waits = false, took_up = true; break; }
            if (took_up) { took_up = false, sp_go(); break; }
            sp_runs = false, sp_status |= sp_after;  // (halted, by a break most often)
            if (sp_after & 2 && sp_status & 0x40) irq(MI_SP, true);
            break;
        case E_DP: irq(MI_DP, true); break;
        case E_COMPARE: cpu.cause |= IP_TIMER, sys_check_interrupts(cpu), at[E_COMPARE] = time() + (1ull << 32); break;
        default: break;
    }
}

void Machine::run_field() {
    const u32 f = fields;
    while (fields == f && !quit && !lost) {
        u64 next = NEVER;
        for (const u64 a : at) next = std::min(next, a);
        if (next > cpu.now) {
            if (interrupted(cpu)) raise(cpu, X_INT, cpu.pc, false), cpu.left = 0;
            cpu.slice = cpu.cycles = (s32)std::min<u64>(next - cpu.now, 1 << 20);
            if (cpu.idle) cpu.cycles = 0;  // (nothing but one of those takes it from where it is)
            cpu.idle = 0;
            if (reference) while (cpu.cycles > 0 && !interrupted(cpu) && !cpu.idle) step(cpu);
            else run(*this);
            if (cpu.idle && !interrupted(cpu)) cpu.cycles = std::min(cpu.cycles, 0);
            cpu.now += (u32)(cpu.slice - cpu.cycles), cpu.slice = cpu.cycles = 0, cpu.idle = 0;
        }
        for (u32 e = 0; e < EVENTS; e++) if (at[e] <= cpu.now) happens((Event)e);
    }
}

u32 sys_count(Cpu &c) { Machine &m = machine_of(c); return (u32)(m.time() + c.count_offset); }
static void plan_compare(Machine &m) { m.schedule(Machine::E_COMPARE, (u64)(u32)(m.cpu.compare - sys_count(m.cpu) - 1) + 1); }
void sys_set_count(Cpu &c, u32 v) { Machine &m = machine_of(c); c.count_offset = v - m.time(), plan_compare(m); }
void sys_set_compare(Cpu &c, u32 v) { c.compare = v, c.cause &= ~IP_TIMER, plan_compare(machine_of(c)); }
void sys_check_interrupts(Cpu &c) { if (interrupted(c)) machine_of(c).end_slice(); }

// ---- its start
bool Machine::start(Rom &&r) {
    rom = std::move(r);
    gfx = std::make_unique<Gfx>(*this), rsp = std::make_unique<Rsp>(*this), code = std::make_unique<Code>(*this);
    memcpy(sp_mem, rom.data.data(), 0x1000);  // (the start code is in the cartridge: each kind of chip lets one of them go on)
    cpu.pc = 0xA4000040, cpu.status = 0x34000000, cpu.config = 0x7006E463, cpu.cause = 0x5C;
    const auto set = [&](u32 k, u64 v) { cpu.gpr[k] = (u64)(s64)(s32)v; };
    const u32 seed = rom.chip == 6101 || rom.chip == 7102 || rom.chip == 6102 ? 0x3F : rom.chip == 6103 ? 0x78 : rom.chip == 6105 ? 0x91 : 0x85;
    set(11, 0xA4000040), set(20, rom.fifty ? 0 : 1), set(22, seed), set(29, 0xA4001FF0), set(31, 0xA4001550);
    // (what the system's own code leaves in the coprocessor, which one of those starts looks for)
    static const u32 left[8] = {0x3C0DBFC0, 0x8DA807FC, 0x25AD07C0, 0x31080080, 0x5500FFFC, 0x3C0DBFC0, 0x8DA80024, 0x3C0BB000};
    for (u32 k = 0; k < 8; k++) put32(sp_mem + 0x1000 + 4 * k, left[k]);
    // (and two words of itself in the memory, which programs with that chip look for later)
    if (rom.chip == 6105) put32(ram + 0x2FE1C0, 0xAD170014), put32(ram + 0x2FB1F4, 0xAD090010);
    ri[0] = 0xE, ri[1] = 0x40, ri[3] = 0x14, ri[4] = 0x63634;  // (as one that's been on: it doesn't look for its memory again)
    vi[3] = 0x3FF, vi[6] = rom.fifty ? 625 : 525, vi[7] = rom.fifty ? 0xC69 : 0xC15;
    at[E_VI] = field_time(), at[E_SHOW] = field_time() + field_time() / 12;
    load_saves();
    return true;
}

// ---- the coprocessor
void Machine::sp_set_status(u32 v) {
    const auto pair = [&](u32 clear, u32 set, u32 bit) { if (v >> clear & 1 && !(v >> set & 1)) sp_status &= ~bit; else if (v >> set & 1 && !(v >> clear & 1)) sp_status |= bit; };
    const bool halted = sp_status & 1;
    if (v & 1 && !(v & 2)) sp_status &= ~1u; else if (v & 2 && !(v & 1)) sp_status |= 1;
    if (v & 4) sp_status &= ~2u;
    if (v & 8 && !(v & 16)) irq(MI_SP, false); else if (v & 16 && !(v & 8)) irq(MI_SP, true);
    pair(5, 6, 0x20), pair(7, 8, 0x40);
    for (u32 k = 0; k < 8; k++) pair(9 + 2 * k, 10 + 2 * k, 0x80 << k);
    if (halted && !(sp_status & 1) && !sp_runs) sp_go();
}
void Machine::sp_dma(u32 len, bool to_ram) {
    const u32 bytes = ((len & 0xFFF) | 7) + 1, rows = (len >> 12 & 0xFF) + 1, skip = len >> 20 & 0xFF8, bank = sp_mem_addr & 0x1000;
    u32 s = sp_mem_addr & 0xFF8, d = sp_dram_addr & 0xFFFFF8;
    for (u32 y = 0; y < rows; y++) {
        for (u32 k = 0; k < bytes; k += 8, s = (s + 8) & 0xFF8, d += 8) {
            if (d + 8 > RAM) { if (!to_ram) memset(sp_mem + bank + s, 0, 8); continue; }
            if (to_ram) memcpy(ram + d, sp_mem + bank + s, 8);
            else memcpy(sp_mem + bank + s, ram + d, 8);
        }
        d += skip;
    }
    if (!to_ram && bank) rsp->changed = true;
    sp_mem_addr = bank | s, sp_dram_addr = d;
    sp_rd_len = sp_wr_len = 0xFF8 | skip << 20;
}
void Machine::sp_go() {
    sp_runs = true, sp_after = 0;
    const u32 kind = be32(sp_mem + 0xFC0);
    u32 took = 0;
    if (kind == 1 && gfx->is_list(sp_mem + 0xFC0)) {
        took = gfx->run_task(sp_mem + 0xFC0);
        sp_after = 0x203, sp_pc = 0;  // (its break, and the signal that says the task is over)
    } else took = rsp->run();
    schedule(E_SP, std::max(took, 100u));
}
void Machine::dp_list(u32 from, u32 to) {
    const u32 n = to - from;
    if (to <= from) return;
    if (!(dpc[3] & 1)) { if (to <= RAM) gfx->raw_list(ram + from, n); return; }
    u8 line[0x1000];  // (from the coprocessor's own memory, which goes round)
    for (u32 k = 0; k < std::min<u32>(n, sizeof line); k++) line[k] = sp_mem[(from + k) & 0xFFF];
    gfx->raw_list(line, std::min<u32>(n, sizeof line));
}

// ---- video
u32 Machine::vi_half_line() const {
    const u32 all = std::max(vi[6] & 0x3FF, 1u) + 1;
    const u64 t = (time() - (at[E_VI] == NEVER ? 0 : at[E_VI] - field_time()) + (u64)(vi[3] & 0x3FF) * field_time() / all) % field_time();
    return (u32)(t * all / field_time());
}
void Machine::show() {
    at[E_SHOW] = time() + field_time();
    Frame f;
    f.status = vi[0], f.interlaced = vi[0] & 0x40, f.odd = fields & 1;
    f.on = (vi[0] & 2) && vi[1] & 0xFFFFFF;
    f.bytes = vi[0] & 1 ? 4 : 2, f.origin = vi[1] & 0xFFFFFF, f.width = vi[2] & 0xFFF;
    const u32 x0 = vi[9] >> 16 & 0x3FF, x1 = vi[9] & 0x3FF, y0 = vi[10] >> 16 & 0x3FF, y1 = vi[10] & 0x3FF;
    const float sx = (vi[12] & 0xFFF) / 1024.0f, sy = (vi[13] & 0xFFF) / 1024.0f;
    const float across = 640, down = rom.fifty ? 576 : 474, l0 = rom.fifty ? 128 : 108, t0 = rom.fifty ? 47 : 37;
    if (x1 <= x0 || y1 <= y0 || sx <= 0 || sy <= 0) f.on = false;
    f.x = (vi[12] >> 16 & 0xFFF) / 1024.0f, f.y = (vi[13] >> 16 & 0xFFF) / 1024.0f;
    f.w = (x1 - x0) * sx, f.h = (y1 - y0) / 2.0f * sy;
    f.left = ((float)x0 - l0) / across, f.right = ((float)x1 - l0) / across, f.top = ((float)y0 - t0) / down, f.bottom = ((float)y1 - t0) / down;
    fields++;
    frame = f;
    if (host.present) host.present(f);
    for (u32 k = 0; k < 4; k++) if (rumbling[k] != felt[k]) { felt[k] = rumbling[k]; if (host.rumble) host.rumble(k, felt[k]); }
    write_saves(false);
}

// ---- audio
u32 Machine::ai_rate() const { return (rom.fifty ? 49656530 : 48681812) / ((ai[4] & 0x3FFF) + 1); }
void Machine::ai_start() {
    ai_since = time(), schedule(E_AI, std::max<u64>(ai_time(ai_queue[0].len), 100));
    const u32 a = ai_queue[0].at, n = ai_queue[0].len;
    if (host.sound && a + n <= RAM && n) {
        static s16 out[0x40000 / 2];
        for (u32 k = 0; k < n / 2; k++) out[k] = (s16)be16(ram + a + 2 * k);
        host.sound(out, n / 4, ai_rate());
    }
}

// ---- the registers
u32 Machine::read(u32 a, u32 size) {
    const auto part = [&](u32 v) { return size == 2 ? v : size == 1 ? v >> (a & 2 ? 0 : 16) & 0xFFFF : v >> (3 - (a & 3)) * 8 & 0xFF; };
    if (a < 0x03F00000) return 0;  // (no more memory there)
    if (a < 0x04000000) return part(0);
    if (a >= 0x05000000 && a < 0x1FC00000) return cart_read(a, size);
    if (a >= 0x1FC00000) {
        if (a >= 0x1FC007C0 && a < 0x1FC00800) return part(be32(pif_ram + (a & 0x3C)));
        return 0;
    }
    const u32 r = a >> 2 & 0x3F;
    switch (a >> 20 & 15) {
        case 0:
            if (a < 0x04040000) return part(be32(sp_mem + (a & 0x1FFC)));
            if (a >= 0x04080000) return part(r ? 0 : sp_pc);
            switch (r & 7) {
                case 0: return part(sp_mem_addr);
                case 1: return part(sp_dram_addr);
                case 2: return part(sp_rd_len);
                case 3: return part(sp_wr_len);
                case 4: return part(sp_status);
                case 5: case 6: return 0;
                case 7: { const u32 v = sp_semaphore; return sp_semaphore = 1, part(v); }
            }
            return 0;
        case 1:
            if (r == 3) return part(dpc[3] | 0x80);  // (ready for more)
            return part(r < 8 ? dpc[r] : 0);
        case 2: return 0;
        case 3: return part(r == 0 ? mi_mode : r == 1 ? 0x02020102 : r == 2 ? mi_intr : r == 3 ? mi_mask : 0);
        case 4: return part(r == 4 ? (vi_half_line() & ~1u) | (vi[0] >> 6 & 1 & fields) : r < 14 ? vi[r] : 0);
        case 5:
            if (r == 1) {  // what's left of the one that plays
                if (!ai_busy) return 0;
                const u64 all = std::max<u64>(ai_time(ai_queue[0].len), 1), gone = std::min(time() - ai_since, all);
                return part((u32)(ai_queue[0].len * (all - gone) / all) & ~7u);
            }
            if (r == 3) return part((ai_busy > 1 ? 0x80000001 : 0) | (ai_busy ? 0x40000000 : 0) | 0x01100000 | (ai[2] & 1) << 25);
            return part(0);
        case 6: return part(r < 13 ? pi[r] : 0);
        case 7: return part(r < 8 ? ri[r] : 0);
        case 8: return part(r == 6 ? si[6] : r == 0 ? si[0] : 0);
    }
    return 0;
}

void Machine::write(u32 a, u32 v, u32 size) {
    if (a < 0x04000000) return;
    if (a >= 0x05000000 && a < 0x1FC00000) return cart_write(a, v, size);
    // (the chips take a whole word, whatever's asked: what's written is where the processor puts it)
    if (size < 2) v <<= (size ? (a & 2 ? 0 : 16) : (3 - (a & 3)) * 8);
    if (a >= 0x1FC00000) {
        if (a >= 0x1FC007C0 && a < 0x1FC00800) put32(pif_ram + (a & 0x3C), v), pif_written();
        return;
    }
    const u32 r = a >> 2 & 0x3F;
    switch (a >> 20 & 15) {
        case 0:
            if (a < 0x04040000) { put32(sp_mem + (a & 0x1FFC), v); if (a & 0x1000) rsp->changed = true; return; }
            if (a >= 0x04080000) { if (!r) sp_pc = v & 0xFFC; return; }
            switch (r & 7) {
                case 0: sp_mem_addr = v & 0x1FF8; return;
                case 1: sp_dram_addr = v & 0xFFFFF8; return;
                case 2: return sp_dma(v, false);
                case 3: return sp_dma(v, true);
                case 4: return sp_set_status(v);
                case 7: sp_semaphore = 0; return;
            }
            return;
        case 1:
            if (r == 0) dpc[0] = v & 0xFFFFF8, dpc[3] |= 0x400;
            else if (r == 1) {
                if (dpc[3] & 0x400) dpc[2] = dpc[0], dpc[3] &= ~0x400u;
                dpc[1] = v & 0xFFFFF8, dp_list(dpc[2], dpc[1]), dpc[2] = dpc[1];
            } else if (r == 3) {
                if (v & 1) dpc[3] &= ~1u;
                if (v & 2) dpc[3] |= 1;
                if (v & 4) dpc[3] &= ~2u;
                if (v & 8) dpc[3] |= 2;
                if (v & 16) dpc[3] &= ~4u;
                if (v & 32) dpc[3] |= 4;
            }
            return;
        case 3:
            if (r == 0) {
                mi_mode = (mi_mode & ~0x7Fu) | (v & 0x7F);
                if (v & 0x80) mi_mode &= ~0x80u;
                if (v & 0x100) mi_mode |= 0x80;
                if (v & 0x200) mi_mode &= ~0x100u;
                if (v & 0x400) mi_mode |= 0x100;
                if (v & 0x800) irq(MI_DP, false);
                if (v & 0x1000) mi_mode &= ~0x200u;
                if (v & 0x2000) mi_mode |= 0x200;
            } else if (r == 3) {
                for (u32 k = 0; k < 6; k++) { if (v >> 2 * k & 1) mi_mask &= ~(1u << k); if (v >> (2 * k + 1) & 1) mi_mask |= 1 << k; }
                irq(0, false);
            }
            return;
        case 4:
            if (r == 4) return irq(MI_VI, false);
            if (r < 14) vi[r] = v;
            return;
        case 5:
            if (r == 0) ai[0] = v & 0xFFFFF8;
            else if (r == 1) {
                v &= 0x3FFF8;
                if (!v || ai_busy > 1) return;
                ai_queue[ai_busy++] = {ai[0], v};
                if (ai_busy == 1) ai_start();
            } else if (r == 2) ai[2] = v;
            else if (r == 3) irq(MI_AI, false);
            else if (r < 6) ai[r] = v;
            return;
        case 6:
            if (r == 0) pi[0] = v & 0xFFFFFE;
            else if (r == 1) pi[1] = v & ~1u;
            else if (r == 2) pi[2] = v & 0xFFFFFF, pi_dma(false);
            else if (r == 3) pi[3] = v & 0xFFFFFF, pi_dma(true);
            else if (r == 4) {
                if (v & 2) pi[4] &= ~8u, irq(MI_PI, false);
                if (v & 1) at[E_PI] = NEVER, pi[4] = 0;
            } else if (r < 13) pi[r] = v & 0xFF;
            return;
        case 7: if (r < 8) ri[r] = v; return;
        case 8:
            if (r == 0) si[0] = v & 0xFFFFF8;
            else if (r == 1 || r == 4) {
                if (si[0] + 64 > RAM) return;
                if (r == 1) pif_read(), memcpy(ram + si[0], pif_ram, 64);
                else memcpy(pif_ram, ram + si[0], 64), pif_written();
                si[6] |= 1, schedule(E_SI, 0x900);
            } else if (r == 6) si[6] &= ~0x1000u, irq(MI_SI, false);
            return;
    }
}

// What the translated code and the steps ask, of a physical address that isn't memory
u64 sys_read(Cpu &c, u32 a, u32 size) {
    Machine &m = machine_of(c);
    if (size == 3) return (u64)m.read(a, 2) << 32 | m.read(a + 4, 2);
    return m.read(a, size);
}
void sys_write(Cpu &c, u32 a, u64 v, u32 size) {
    Machine &m = machine_of(c);
    if (size == 3) m.write(a, (u32)(v >> 32), 2), m.write(a + 4, (u32)v, 2);
    else m.write(a, size == 2 ? (u32)v : size == 1 ? (u16)v : (u8)v, size);
}

// ---- the cartridge
u32 Machine::cart_read(u32 a, u32 size) {
    if (time() < cart_latch_until && !(a >= 0x08000000 && a < 0x10000000)) return size == 2 ? cart_latch : size == 1 ? cart_latch >> (a & 2 ? 0 : 16) & 0xFFFF : cart_latch >> (3 - (a & 3)) * 8 & 0xFF;
    u32 v;
    const u32 at_ = a & ~3u;
    if (a >= 0x10000000) {
        const u32 o = at_ - 0x10000000;
        v = o + 4 <= rom.data.size() ? be32(&rom.data[o]) : (o & 0xFFFF) << 16 | (o & 0xFFFF);
    } else if (a >= 0x08000000) {
        if (is_flash) v = (u32)(flash_status >> (at_ & 4 ? 0 : 32));
        else v = (at_ & 0x3FFFF) + 4 <= sram.size() ? be32(&sram[at_ & 0x3FFFF]) : 0;
    } else v = (at_ & 0xFFFF) << 16 | (at_ & 0xFFFF);  // (nobody answers: the address' own lines are read)
    return size == 2 ? v : size == 1 ? v >> (a & 2 ? 0 : 16) & 0xFFFF : v >> (3 - (a & 3)) * 8 & 0xFF;
}
void Machine::cart_write(u32 a, u32 v, u32 size) {
    if (size < 2) v <<= (size ? (a & 2 ? 0 : 16) : (3 - (a & 3)) * 8);
    if (a >= 0x08000000 && a < 0x10000000) {
        if ((a & 0x1FFFF) == 0x10000 && rom.save != Rom::SRAM && (v >> 24 == 0xE1 || v >> 24 == 0xD2 || v >> 24 == 0xF0 || v >> 24 == 0x4B || v >> 24 == 0x78 || v >> 24 == 0xB4 || v >> 24 == 0xA5 || v >> 24 == 0x3C)) {
            if (!is_flash) is_flash = true, sram.resize(0x20000, 0xFF);
            return flash_command(v);
        }
        if ((a & 0x3FFFC) + 4 <= sram.size() && !is_flash) put32(&sram[a & 0x3FFFC], v), unsaved |= 2;
        return;
    }
    cart_latch = v, cart_latch_until = time() + 100;
}
void Machine::pi_dma(bool to_ram) {
    u32 n = (to_ram ? pi[3] : pi[2]) + 1, d = pi[0];
    const u32 c = pi[1];
    if (to_ram && n & 1 && n > 8) n++;
    const u32 fits = d < RAM ? std::min(n, RAM - d) : 0;
    if (c >= 0x10000000 && c < 0x1FC00000) {
        if (to_ram) {
            const u32 o = c - 0x10000000, have = o < rom.data.size() ? std::min<u32>(fits, rom.data.size() - o) : 0;
            memcpy(ram + d, rom.data.data() + o, have), memset(ram + d + have, 0, fits - have);
            // (the start code has read the game's first megabyte: it says how much memory there is, where each looks for it)
            if (!told) told = true, put32(ram + 0x318, RAM), put32(ram + 0x3F0, RAM);
        }
    } else if (c >= 0x08000000 && c < 0x10000000) {
        const u32 o = c & 0x3FFFF;
        if (is_flash) {
            if (to_ram) {
                if (flash_mode == 1) for (u32 k = 0; k < std::min(fits, 8u); k++) ram[d + k] = (u8)(flash_status >> (56 - 8 * k));
                else for (u32 k = 0; k < fits; k++) ram[d + k] = ((o & 0xFFFF) * 2 + k) < sram.size() ? sram[(o & 0xFFFF) * 2 + k] : 0xFF;
            } else for (u32 k = 0; k < std::min(fits, 128u); k++) flash_buffer[k] = ram[d + k];
        } else {
            // (up to three of them, each in its own quarter)
            if (sram.empty()) sram.resize(0x8000, 0);
            const u32 bank = o >> 18 & 3, place = (bank * 0x8000) + (o & 0x7FFF);
            if (to_ram) for (u32 k = 0; k < fits; k++) ram[d + k] = place + k < sram.size() ? sram[place + k] : 0;
            else {
                if (place + fits > sram.size()) sram.resize((place + fits + 0x7FFF) & ~0x7FFFu, 0);
                memcpy(&sram[place], ram + d, fits), unsaved |= 2;
            }
        }
    } else if (to_ram) memset(ram + d, 0, fits);
    if (to_ram && fits) code->memory_changed(d, fits), gfx->memory_changed(d, fits);
    pi[0] += (n + 7) & ~7u, pi[1] += n;
    pi[4] |= 1, schedule(E_PI, 200 + n / 4);
}

}  // namespace n64
