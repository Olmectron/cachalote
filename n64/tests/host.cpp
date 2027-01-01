// What the translator asks of the platform, for the tests: memory to run code in
#include <sys/mman.h>

#include "../translate.h"

namespace n64 {
void code_memory(u8 *&rw, u8 *&rx, u32 &cap) {
    cap = 64 << 20, rw = rx = (u8 *)mmap(nullptr, cap, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
}
void code_flush(u8 *, u8 *rx, u32 n) { __builtin___clear_cache((char *)rx, (char *)rx + n); }
}
