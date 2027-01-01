// The consoles' memory on Windows (switch/memory.h): at each of its addresses, as translated code expects it. The four gigabytes are taken without anything in
// them, and then each piece of memory is put where it's seen; an access elsewhere is a fault, and it's told apart in code_faulted.
#include "../src/hw/system.h"
#include "../switch/memory.h"
#include "desktop.h"

#include <windows.h>

#include <algorithm>

namespace memory {
namespace {
constexpr u64 MB = 1 << 20, GB = 1 << 30, MEM1 = 32 * MB, MEM2 = 64 * MB, LOCKED = 0x10000, NOTHING = 32 * MB, SIZE = MEM1 + MEM2 + NOTHING + LOCKED, ALL = 4 * GB + 2 * MB;
void *(WINAPI *g_take)(HANDLE, void *, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER *, ULONG);
void *(WINAPI *g_map)(HANDLE, HANDLE, void *, ULONG64, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER *, ULONG);
HANDLE g_file;
u8 *g_all;
constexpr ULONG PLACE = 0x40000 /* MEM_RESERVE_PLACEHOLDER */, REPLACE = 0x4000 /* MEM_REPLACE_PLACEHOLDER */, KEEP = 2 /* MEM_PRESERVE_PLACEHOLDER */;
bool put(u64 to, u64 from, u64 size) {
    if (!VirtualFree(at + to, size, MEM_RELEASE | KEEP) && GetLastError() != ERROR_INVALID_ADDRESS) return LOG("[memory] no place at %llx: %lu\n", to, GetLastError()), false;
    if (g_map(g_file, nullptr, at + to, from, size, REPLACE, PAGE_READWRITE, nullptr, 0)) return true;
    return LOG("[memory] at %llx: %lu\n", to, GetLastError()), false;
}
}  // namespace
bool open(bool) {
    const HMODULE k = GetModuleHandleW(L"kernelbase.dll");
    g_take = (decltype(g_take))(void *)GetProcAddress(k, "VirtualAlloc2"), g_map = (decltype(g_map))(void *)GetProcAddress(k, "MapViewOfFile3");
    if (!g_take || !g_map) return LOG("[memory] this Windows is older than 2018's\n"), false;
    g_file = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, SIZE, nullptr);
    g_all = (u8 *)g_take(nullptr, nullptr, ALL, MEM_RESERVE | PLACE, PAGE_NOACCESS, nullptr, 0);
    if (!g_file || !g_all) return LOG("[memory] %lu\n", GetLastError()), false;
    at = g_all + MB;
    for (const u64 a : {0ull, 0x80000000ull, 0xC0000000ull}) if (!put(a, 0, MEM1) || !put(a + 0x10000000, MEM1, MEM2)) return false;
    for (const u64 a : {0x20000000ull, 0xE0000000ull}) if (!put(a, MEM1 + MEM2 + NOTHING, LOCKED)) return false;
    // (what has no memory has some that means nothing at its physical addresses, for whoever follows a wrong pointer there)
    for (u64 a = MEM1; a < 0x20000000; a += NOTHING) if (a < 0x08000000 || a >= 0x14000000) if (!put(a, MEM1 + MEM2, NOTHING)) return false;
    LOG("[memory] everywhere, at %p\n", at);
    return faults = true;
}
void window() {
    static bool there;
    if (!faults || std::exchange(there, true)) return;
    put(WINDOW, MEM1, 32 * MB);
}
void clear() { memset(at, 0, MEM1), memset(at + 0x10000000, 0, MEM2), memset(at + 0x20000000, 0, LOCKED); }
void close() {}  // (it goes with the process)
bool open_code(u32 size) { return code_rw = code_rx = (u8 *)VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE); }
void close_code() {}
}  // namespace memory
bool desktop::code_faulted(u64 &pc, u64 address) {
    if (!memory::code || address - (u64)memory::at + memory::MB >= memory::ALL) return false;
    const u64 to = code_fault(*memory::code, pc);
    return to && (pc = to, true);
}
