// What a program of the vertices writes to memory (GX2SetStreamOut...), done by the processor
#pragma once
#include "shader.h"

struct Stream { u32 at = 0, size = 0, stride = 0, filled = 0; };
extern Stream g_streams[4];
// The vertices of a drawing through the program that's set now, and what it gives to the streams, in the program's memory. nullptr: it's done; else why not
const char *stream_out(const Chip &c, u64 code_hash, const std::vector<Attribute> &reads, u32 mode, u32 count, u32 instances, const u32 *indices, u32 (*changed)(u32, u32), std::vector<std::pair<u32, u32>> &wrote);  // changed: when a piece of memory last did
