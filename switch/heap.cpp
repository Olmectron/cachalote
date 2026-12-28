// The memory this program begins with is what the one before it had: homebrew's loader opens one after another in the same process. Some of it may not have come
// back yet, lent to one of the system's services that's still closing, or never does: the stack of a thread that its program left without closing. Whoever writes
// there falls. So it's looked at before anything is taken from it: what's late is waited for, and what never comes is left out.
#include <switch.h>

#include "heap.h"

extern "C" {
extern char *fake_heap_start, *fake_heap_end;
void __libnx_initheap();
}
namespace heap {
Seen seen;

static bool ours(const MemoryInfo &m) { return m.perm == Perm_Rw && !(m.attr & (MemAttr_IsBorrowed | MemAttr_IsIpcMapped)); }
// The longest stretch that's all ours; how much isn't
static u64 look(u64 from, u64 to, u64 &best, u64 &most) {
    u64 lost = 0, begins = from;
    MemoryInfo m;
    best = from, most = 0, seen.holes = 0;
    for (u64 at = from, end; at < to; at = end) {
        if (u32 page; R_FAILED(svcQueryMemory(&m, &page, at))) return best = from, most = to - from, 0;
        end = m.addr + m.size < to ? m.addr + m.size : to;
        if (!ours(m)) { if (!seen.holes++) seen.at = at, seen.size = end - at, seen.type = m.type, seen.attr = m.attr, seen.perm = m.perm; lost += end - at, begins = end; }
        else if (end - begins > most) best = begins, most = end - begins;
    }
    return lost;
}
u64 look() { u64 a, b; return envHasHeapOverride() ? look((u64)envGetHeapOverrideAddr(), (u64)envGetHeapOverrideAddr() + envGetHeapOverrideSize(), a, b) : 0; }
}  // namespace heap

void __libnx_initheap() {
    using namespace heap;
    if (envHasHeapOverride()) {
        const u64 from = (u64)envGetHeapOverrideAddr(), to = from + envGetHeapOverrideSize();
        u64 best, most;
        for (u32 k = 0; (seen.lost = look(from, to, best, most)) && k < 150; k++) svcSleepThread(10000000), seen.waited = 10 * (k + 1);
        fake_heap_start = (char *)best, fake_heap_end = (char *)best + most;
        return;
    }
    u64 all = 0, used = 0;
    svcGetInfo(&all, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0), svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    const u64 size = all > used + 0x200000 ? (all - used - 0x200000) & ~0x1FFFFFull : 0;
    void *p = nullptr;
    if (const Result rc = svcSetHeapSize(&p, size ? size : 0x20000000); R_FAILED(rc) || !p) diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_HeapAllocFailed));
    fake_heap_start = (char *)p, fake_heap_end = (char *)p + (size ? size : 0x20000000);
}
