// The console's microphones (src/input/mic.h): one on USB, a headset's in its jack, its own.
#pragma once
#include "../src/input/mic.h"

namespace mic {
void choose(u32 source);  // at any time
void leave();             // at the end
}  // namespace mic
