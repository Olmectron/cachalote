// A reader without a reader, for tests: the figure is a file, what nfp:dbg's GetAll would say of it (0x298 bytes) and then the 14 of Toronja Link's message
// (its UID, character, variant, type, model, series). tests/amiibo.py makes one
#pragma once
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>

#include "amiibo.h"

struct FileFigure : amiibo::Own {
    std::mutex one;
    std::string file;  // the one on it; none: nobody
    bool seen = false;
    std::atomic<u32> writes = 0;
    void put(const std::string &f) { std::lock_guard l(one); file = f, seen = false; }
    bool all(u8 *a) { FILE *f = fopen(file.c_str(), "rb"); const bool ok = f && fread(a, 1, amiibo::ALL + 14, f) == amiibo::ALL + 14; if (f) fclose(f); return ok; }
    Saw look(amiibo::Figure &f) override {
        std::lock_guard l(one);
        u8 a[amiibo::ALL + 14], *t = a + amiibo::ALL;
        if (file.empty() || !all(a)) return EMPTY;
        if (std::exchange(seen, true)) return SAME;
        f.uid_size = 7, memcpy(f.uid, t, 7), memcpy(f.character, t + 7, 3), f.type = t[10], f.number = t[11] | t[12] << 8, f.series = t[13], amiibo::take(a, f);
        return NEW;
    }
    void off() override { std::lock_guard l(one); seen = false; }
    amiibo::Answer area(u32, u8 *) override { return amiibo::FAILED; }
    amiibo::Answer write(bool create, u32 whose, const u8 *data, u32 n) override {
        std::lock_guard l(one);
        u8 a[amiibo::ALL + 14];
        if (file.empty() || !all(a)) return amiibo::GONE;
        if (create == !!(a[0x18E] & 2)) return create ? amiibo::ALREADY : amiibo::NO_AREA;
        u32 is; memcpy(&is, a + 0x188, 4);
        if (!create && is != whose) return amiibo::ANOTHERS;
        a[0x18E] |= 2, memcpy(a + 0x188, &whose, 4), memset(a + 0x1C0, 0, amiibo::AREA), memcpy(a + 0x1C0, data, n);
        FILE *f = fopen(file.c_str(), "wb");
        if (!f) return amiibo::FAILED;
        return fwrite(a, 1, sizeof a, f), fclose(f), writes++, amiibo::OK;
    }
    bool owner() override { return false; }
};
