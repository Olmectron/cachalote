// The last thing here, on the Switch 2 (-Wl,--wrap=__nx_exit). Whoever's next runs in this same process, and its library takes for zeros the memory that
// its heap gives for the first time: a game leaves gigabytes of its own there
#ifdef __SWITCH2__
#include <switch.h>

#include <cstring>

extern "C" {
void NX_NORETURN __real___nx_exit(Result rc, LoaderReturnFn back);
void NX_NORETURN __wrap___nx_exit(Result rc, LoaderReturnFn back) {
    if (envHasHeapOverride()) {
        const u64 from = (u64)envGetHeapOverrideAddr(), to = from + envGetHeapOverrideSize();
        MemoryInfo m;
        for (u64 at = from, end; at < to; at = end) {
            if (u32 page; R_FAILED(svcQueryMemory(&m, &page, at))) break;
            end = m.addr + m.size < to ? m.addr + m.size : to;
            if (m.perm == Perm_Rw && !m.attr) memset((void *)at, 0, end - at);  // (not what's still lent to somebody)
        }
    }
    __real___nx_exit(rc, back);
}
}
#endif
