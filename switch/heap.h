// What was found of the memory when the program began (heap.cpp)
#pragma once
#include "../src/common.h"

namespace heap {
struct Seen { u64 lost, at, size; u32 holes, waited, type, attr, perm; };  // lost: what never came back; the first of the holes, the last time there were some; waited: ms
extern Seen seen;
u64 look();  // now: how much isn't ours
}
