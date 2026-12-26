// Zstandard (RFC 8878), decompression only.
#pragma once
#include <vector>

#include "../common.h"

bool zstd_decode(const u8 *in, size_t size, std::vector<u8> &out);  // whole frames; false: damaged
