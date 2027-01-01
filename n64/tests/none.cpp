// The host's part of the translator, for a program with none: all is done by steps
#include <cstdlib>

#include "../machine.h"
#include "../translate.h"

namespace n64 {
void code_memory(u8 *&rw, u8 *&rx, u32 &cap) { cap = 1 << 20, rw = rx = (u8 *)malloc(cap); }
void Code::fixed() { size = 64; }
bool Code::make(Unit &, const std::vector<Block> &, const std::unordered_map<u32, u32> &) { return false; }
void Code::patch(u32, u32) {}
}
