// The sound that comes out: whoever runs the program takes it.
#pragma once
#include "../src/common.h"

void sound_out(u32 device, const s16 *stereo, u32 frames);  // 0: the television's, 1: the GamePad's; 48 kHz
