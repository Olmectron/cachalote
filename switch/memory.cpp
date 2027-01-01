#include "memory.h"

#include <malloc.h>
#include <switch.h>
#if defined(CAFE) && defined(__SWITCH2__)
#include <kaihen.h>
#endif

#include <algorithm>
#include <iterator>

namespace memory {
constexpr u64 MB = 1 << 20, ALL = 4096 * MB, BIG = 2 * MB, EDGE = MB, FLAT = 0x20004000;
// The memory at each of its addresses: pages of the heap, taken for code's (which lets them be mapped again), first at their physical address and
// then at the others, in 4 GB of addresses kept free of anything else. Aligned as the processor's big pages are. The last one stands for what has
// no memory, only at physical addresses, for whoever follows a wrong pointer there.
struct Block { u64 phys, size; u8 *heap; bool taken; };
struct Again { u64 to, from, size; bool there; };
#ifdef CAFE  // (the Wii U's: wiiu/cafe.h)
static Block blocks[] = {{16 * MB, 8 * MB, nullptr, false}, {32 * MB, 64 * MB, nullptr, false}, {256 * MB, 1024 * MB, nullptr, false}, {0xE0000000, 40 * MB, nullptr, false}, {0xF4000000, 32 * MB, nullptr, false}, {0xF8000000, 16 * MB, nullptr, false}};
static Again again[0] = {};
static Handle theirs[6];  // (where the system calls for a process's memory aren't to be had, an emulator: memory for code, which can be mapped to be written too)
#else
static Block blocks[] = {{0, 32 * MB, nullptr, false}, {0x10000000, 64 * MB, nullptr, false}, {0x20000000, 0x4000, nullptr, false}, {32 * MB, 16 * MB, nullptr, false}};
static Again again[] = {
    {0x80000000, 0, 32 * MB, false}, {0xC0000000, 0, 32 * MB, false}, {0x90000000, 0x10000000, 64 * MB, false}, {0xD0000000, 0x10000000, 64 * MB, false},
    {0xE0000000, 0x20000000, 0x4000, false},
#define N(a) {(a) * MB, 32 * MB, 16 * MB, false}
    N(48), N(64), N(80), N(96), N(112), N(320), N(336), N(352), N(368), N(384), N(400), N(416), N(432), N(448), N(464), N(480), N(496),
#undef N
    {WINDOW, 0x10000000, 32 * MB, false},  // (the last: only for who asks, window())
};
#endif
static VirtmemReservation *kept;
static u8 *flat;  // the other way: all of it, one block
constexpr u64 WIDE = 0x40000000;  // with every address there is, if there's memory to spare: where nothing answers there's some that means nothing
static u64 flat_size;
#if defined(CAFE) && defined(__SWITCH2__)
// (the Switch 2 gives a program some 9 GB: the Wii U's 4 GB of addresses are all there, and nothing in the made code can fault)
constexpr u64 WHOLE = ALL + 2 * EDGE + BIG;
bool open(bool) {
    if (!(flat = (u8 *)memalign(0x1000, WHOLE))) return LOG("[memory] no %llu MB in one block: %llu MB free of %llu\n", (unsigned long long)WHOLE >> 20, (unsigned long long)heapGetFreeSize() >> 20, (unsigned long long)heapGetTotalSize() >> 20), false;
    at = (u8 *)(((u64)flat + EDGE + BIG - 1) & ~(BIG - 1));
    LOG("[memory] one block of 4 GB, at %p; %llu MB more free\n", at, (unsigned long long)heapGetFreeSize() >> 20);
    return clear(), true;
}
void clear() { for (const Block &b : blocks) memset(at + b.phys, 0, b.size); }
void close() { free(flat), flat = at = nullptr; }

static Jit jit;
bool open_code(u32 size) {
    if (const Result rc = jitCreate(&jit, size); R_FAILED(rc)) return LOG("[memory] code, %u MB: %08x\n", size >> 20, rc), false;
    if (const Result rc = jitTransitionToExecutable(&jit); R_FAILED(rc)) return LOG("[memory] code that runs: %08x\n", rc), jitClose(&jit), false;
    code_rw = (u8 *)jitGetRwAddr(&jit), code_rx = (u8 *)jitGetRxAddr(&jit);
    LOG("[memory] code: %u MB, written at %p, run at %p\n", size >> 20, code_rw, code_rx);
    return true;
}
void close_code() { if (code_rx) jitClose(&jit), code_rw = code_rx = nullptr; }
void publish(u32 from, u32 size) {  // (a program's code, made at once, is tens of megabytes, and each piece is copied to be sent)
    for (u32 n; size; from += n, size -= n) {
        const KaihenJitRange r = {from, n = std::min(size, 1u << 20)};
        if (const Result rc = kaihenJitPublishRanges(&jit, &r, 1); R_FAILED(rc)) return LOG("[memory] kaiHEN didn't take %u bytes of code: %08x\n", size, rc);
    }
}
#else

static void let_go() {
    const Handle us = envGetOwnProcessHandle();
    for (Again &a : again) if (a.there) svcUnmapProcessMemory(at + a.to, us, (u64)at + a.from, a.size), a.there = false;
#ifdef CAFE
    for (u32 k = 0; k < std::size(blocks); k++) if (theirs[k]) svcControlCodeMemory(theirs[k], CodeMapOperation_UnmapOwner, at + blocks[k].phys, blocks[k].size, 0), svcCloseHandle(theirs[k]), theirs[k] = 0;
#endif
    for (Block &b : blocks) {
        if (b.taken) svcUnmapProcessCodeMemory(us, (u64)at + b.phys, (u64)b.heap, b.size), b.taken = false;
        free(b.heap), b.heap = nullptr;
    }
    if (kept) virtmemLock(), virtmemRemoveReservation(kept), virtmemUnlock(), kept = nullptr;
    at = nullptr, faults = false;
}

#ifdef CAFE
static bool put_as_code() {
    for (Block &b : blocks) if (!(b.heap = (u8 *)memalign(BIG, b.size))) return LOG("[memory] not enough\n"), false;
    virtmemLock();
    if (u8 *const m = (u8 *)virtmemFindCodeMemory(ALL + 2 * BIG, BIG)) at = (u8 *)(((u64)m + 2 * BIG - 1) & ~(BIG - 1)), kept = virtmemAddReservation(m, ALL + 2 * BIG);
    virtmemUnlock();
    if (!kept) return LOG("[memory] no free addresses\n"), false;
    for (u32 k = 0; k < std::size(blocks); k++) {
        Result rc = svcCreateCodeMemory(&theirs[k], blocks[k].heap, blocks[k].size);
        if (R_SUCCEEDED(rc)) rc = svcControlCodeMemory(theirs[k], CodeMapOperation_MapOwner, at + blocks[k].phys, blocks[k].size, Perm_Rw);
        if (R_FAILED(rc)) return LOG("[memory] at %lx, as code: %08x\n", blocks[k].phys, rc), false;
    }
    return faults = true;
}
#endif
static bool put_everywhere() {
    const Handle us = envGetOwnProcessHandle();
#ifdef CAFE
    if (us == INVALID_HANDLE || !envIsSyscallHinted(0x77)) return put_as_code();
#endif
    for (u32 call : {0x73, 0x74, 0x75, 0x77, 0x78}) if (us == INVALID_HANDLE || !envIsSyscallHinted(call)) return LOG("[memory] no system call %x\n", call), false;
    for (Block &b : blocks) if (!(b.heap = (u8 *)memalign(std::min(b.size, BIG), b.size))) return LOG("[memory] not enough\n"), false;
    virtmemLock();
    if (u8 *const m = (u8 *)virtmemFindCodeMemory(ALL + 2 * BIG, BIG)) at = (u8 *)(((u64)m + 2 * BIG - 1) & ~(BIG - 1)), kept = virtmemAddReservation(m, ALL + 2 * BIG);
    virtmemUnlock();
    if (!kept) return LOG("[memory] no free addresses\n"), false;
    for (Block &b : blocks) {
        Result rc = svcMapProcessCodeMemory(us, (u64)at + b.phys, (u64)b.heap, b.size);
        if (R_SUCCEEDED(rc)) b.taken = true, rc = svcSetProcessMemoryPermission(us, (u64)at + b.phys, b.size, Perm_Rw);
        if (R_FAILED(rc)) return LOG("[memory] at %lx: %08x\n", b.phys, rc), false;
    }
    for (Again &a : again) {
#ifndef CAFE
        if (a.to == WINDOW) break;
#endif
        if (const Result rc = svcMapProcessMemory(at + a.to, us, (u64)at + a.from, a.size); R_FAILED(rc)) return LOG("[memory] at %lx again: %08x\n", a.to, rc), false;
        a.there = true;
    }
    return faults = true;
}

#ifndef CAFE
void window() {
    Again &a = std::end(again)[-1];
    if (!faults || a.there) return;
    if (const Result rc = svcMapProcessMemory(at + a.to, envGetOwnProcessHandle(), (u64)at + a.from, a.size); R_FAILED(rc)) LOG("[memory] at %lx again: %08x\n", a.to, rc);
    else a.there = true;
}
#endif

bool open(bool everywhere) {
#ifdef __SWITCH2__
    everywhere = false;  // (nobody there takes the faults)
#endif
    if (everywhere && !put_everywhere()) let_go();
#ifdef CAFE
    if (!faults) return false;  // (its addresses are too far apart)
#endif
    if (!faults) {
        flat_size = FLAT;
#ifdef __SWITCH2__
        if (heapGetFreeSize() > 3 * WIDE) flat_size = WIDE;
#endif
        if (!(flat = (u8 *)memalign(0x1000, flat_size + 2 * EDGE))) return false;
        at = flat + EDGE, memset(flat, 0, flat_size + 2 * EDGE);
    }
    LOG("[memory] %s, at %p\n", faults ? "everywhere" : flat_size == WIDE ? "one block, with every address" : "one block", at);
    return clear(), true;
}
void clear() {
    for (const Block &b : blocks) memset(at + b.phys, 0, b.size);
}

// Code: a game's is 20 MB that runs all over, and by pages of 4 KB (the library's way: any address does) the processor would spend its time looking
// for them. Aligned as its pages of 2 MB are, a few cover it all.
static Handle code_handle = INVALID_HANDLE;
static u8 *code_heap;
static u32 code_size;
static u8 *map_code(CodeMapOperation how, u32 perm) {
    virtmemLock();
    u8 *m = (u8 *)virtmemFindCodeMemory(code_size + BIG, BIG);
    m = (u8 *)(((u64)m + BIG - 1) & ~(BIG - 1));
    const Result rc = m ? svcControlCodeMemory(code_handle, how, m, code_size, perm) : MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
    virtmemUnlock();
    if (R_FAILED(rc)) return LOG("[memory] code, %d: %08x\n", (int)how, rc), nullptr;
    return m;
}
bool open_code(u32 size) {
    if (!envIsSyscallHinted(0x4B) || !envIsSyscallHinted(0x4C)) return false;
    code_size = size;
    if (!(code_heap = (u8 *)memalign(BIG, size))) return false;
    if (const Result rc = svcCreateCodeMemory(&code_handle, code_heap, size); R_FAILED(rc)) LOG("[memory] code: %08x\n", rc), code_handle = INVALID_HANDLE;
    else if ((code_rw = map_code(CodeMapOperation_MapOwner, Perm_Rw)) && (code_rx = map_code(CodeMapOperation_MapSlave, Perm_Rx))) return true;
    return close_code(), false;
}
void close_code() {
    if (code_rx) svcControlCodeMemory(code_handle, CodeMapOperation_UnmapSlave, code_rx, code_size, 0);
    if (code_rw) svcControlCodeMemory(code_handle, CodeMapOperation_UnmapOwner, code_rw, code_size, 0);
    if (code_handle != INVALID_HANDLE) svcCloseHandle(code_handle);
    free(code_heap), code_heap = code_rx = code_rw = nullptr, code_handle = INVALID_HANDLE;
}
void close() {
    if (faults) let_go();
    free(flat), flat = at = nullptr;
}
#endif
}  // namespace memory

// ---- A fault in translated code. The system comes back into the program at its start, which goes to the library's entry for them; it's ours first
// (switch/build.sh), and the library's if it isn't of that kind. What isn't in `Fault` is still in the processor's registers, the floating point
// ones all of them.
#ifndef __SWITCH2__
struct Fault { u64 x[9], lr, sp, pc; u32 pstate, afsr0, afsr1, esr; u64 far; };
extern "C" __attribute__((target("general-regs-only"), used)) bool fault_of_code(Fault *f) {
    if (!memory::code || !memory::faults || f->far - (u64)memory::at + memory::MB >= memory::ALL + 2 * memory::MB) return false;
    const u64 to = code_fault(*memory::code, f->pc);
    if (to) f->pc = to;
    return to;
}
__asm__(R"(
    .section .text.__wrap___libnx_exception_entry, "ax", %progbits
    .global __wrap___libnx_exception_entry
    .type __wrap___libnx_exception_entry, %function
__wrap___libnx_exception_entry:
    cbz x1, 1f
    stp x0, x1, [sp, #-112]!
    stp x9, x10, [sp, #16]
    stp x11, x12, [sp, #32]
    stp x13, x14, [sp, #48]
    stp x15, x16, [sp, #64]
    stp x17, x18, [sp, #80]
    str x29, [sp, #96]
    mov x0, x1
    bl fault_of_code
    mov w8, w0
    ldr x29, [sp, #96]
    ldp x17, x18, [sp, #80]
    ldp x15, x16, [sp, #64]
    ldp x13, x14, [sp, #48]
    ldp x11, x12, [sp, #32]
    ldp x9, x10, [sp, #16]
    ldp x0, x1, [sp], #112
    tbz w8, #0, 1f
    mov w0, #0
    svc 0x28
1:  b __real___libnx_exception_entry
)");
#endif

// ---- Files into the program's memory. The system takes away the pages it's writing until it's done (and lets nobody write those it reads), and meanwhile
// another thread may be looking at them: the one that shows a picture, that looks whether what it has is still so. They go through memory of their own
namespace {
struct Room {
    u64 size;
    u8 *p;
    explicit Room(u64 n) : size(std::min<u64>(n, memory::MB)), p((u8 *)memalign(0x1000, size)) { if (!p) p = (u8 *)memalign(0x1000, size = std::min<u64>(size, 0x4000)); }
    ~Room() { free(p); }
};
bool of_program(const void *p) {
#ifdef CAFE
    const u64 all = memory::ALL;
#else
    const u64 all = memory::faults ? memory::ALL : memory::flat_size;
#endif
    return memory::at && (u64)p - (u64)memory::at < all;
}
}  // namespace
extern "C" Result __real_fsFileRead(FsFile *, s64, void *, u64, u32, u64 *);
extern "C" Result __real_fsFileWrite(FsFile *, s64, const void *, u64, u32);
extern "C" Result __wrap_fsFileRead(FsFile *f, s64 at, void *to, u64 size, u32 option, u64 *got) {
    if (!size || !of_program(to)) return __real_fsFileRead(f, at, to, size, option, got);
    const Room room(size);
    if (!room.p) return __real_fsFileRead(f, at, to, size, option, got);
    for (*got = 0; *got < size;) {
        u64 n = 0;
        if (const Result rc = __real_fsFileRead(f, at + *got, room.p, std::min(size - *got, room.size), option, &n); R_FAILED(rc)) return rc;
        memcpy((u8 *)to + *got, room.p, n), *got += n;
        if (n < room.size) break;
    }
    return 0;
}
extern "C" Result __wrap_fsFileWrite(FsFile *f, s64 at, const void *from, u64 size, u32 option) {
    if (!size || !of_program(from)) return __real_fsFileWrite(f, at, from, size, option);
    const Room room(size);
    if (!room.p) return __real_fsFileWrite(f, at, from, size, option);
    for (u64 k = 0; k < size; k += room.size) {
        const u64 n = std::min(size - k, room.size);
        memcpy(room.p, (const u8 *)from + k, n);
        if (const Result rc = __real_fsFileWrite(f, at + k, room.p, n, option); R_FAILED(rc)) return rc;
    }
    return 0;
}
