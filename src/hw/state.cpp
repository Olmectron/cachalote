// Where a program is, for the log: its registers, its threads, what the devices owe it. For one that has stopped.
#include "ios.h"
#include "system.h"

#include "../gx/gx.h"

void System::tell_state() {
    for (u32 k = 0; k < 32; k++) LOG("r%-2u %08x%s", k, cpu.gpr[k], k % 8 == 7 ? "\n" : "  ");
    LOG("pc %08x, lr %08x, ctr %08x, field %u, ", cpu.pc, cpu.lr, cpu.ctr, frames);
    LOG("msr %08x, srr0 %08x, srr1 %08x, interrupts %x of %x, line %u, time base %llx\nvi", cpu.msr, cpu.srr0, cpu.srr1, pi_cause, pi_mask, vi_line, (unsigned long long)time() / 12);
    for (u32 k = 0; k < 0x40; k++) LOG(" %04x", vi[k]);
    LOG("\nfifo %08x to %08x, at %08x, %zu bytes wait; pe %04x; cp", fifo_base, fifo_end, fifo_write, (size_t)(cpu.wgp - pipe.data()), pe[5]);
    for (u32 k = 0; k < 0x20; k++) LOG(" %04x", cp[k]);
    gx_now();
    LOG("\ngx: %zu bytes of a command wait:", gx->carry.size());
    for (size_t k = 0; k < gx->carry.size() && k < 24; k++) LOG(" %02x", gx->carry[k]);
    LOG("\ndsp %04x, di", dsp_control);
    for (u32 k = 0; k < 9; k++) LOG(" %08x", di[k]);
    LOG("\nstack:");
    for (u32 f = cpu.gpr[1], k = 0; is_ram(f, 8) && f && k < 16; f = be32(ram(f)), k++) LOG(" %08x", be32(ram(f) + 4));
    // the threads, if the program uses the maker's system: its list starts at 0x800000DC, each with its registers first
    for (u32 t = be32(ram(0xDC)), n = 0; is_ram(t, 0x318) && t && n < 24; t = be32(ram(t) + 0x2FC), n++) {
        LOG("\nthread %08x, state %u, priority %u, at %08x, lr %08x:", t, be16(ram(t) + 0x2C8), be32(ram(t) + 0x2D0), be32(ram(t) + 0x198), be32(ram(t) + 0x84));
        for (u32 f = be32(ram(t) + 4), k = 0; is_ram(f, 8) && f && k < 9; f = be32(ram(f)), k++) LOG(" %08x", be32(ram(f) + 4));
    }
    if (ipc) {
        LOG("\nios: control %x, flags %x, mask %x, %zu answers and %zu readings wait; events in", ipc->regs[1], ipc->regs[12], ipc->regs[13], ipc->replies.size(), ipc->reading.size());
        for (u32 e = 0; e < EVENTS; e++) if (at[e] != NEVER) LOG(" %u: %lld", e, (long long)(at[e] - time()));
    }
    LOG("\n");
}
