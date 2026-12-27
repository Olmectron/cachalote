// A table by numbers of 64 bits that are well mixed already (hashes): everything in one row, so that a look costs one trip to the memory at most
#pragma once
#include <vector>
#include "../src/ppc/cpu.h"

template <class T> struct Flat {
    struct Slot { u64 key = 0; T v{}; };
    std::vector<Slot> slots = std::vector<Slot>(1024);
    size_t used = 0;
    T &operator[](u64 key) {  // (made if it isn't there: what another call gave isn't good any more)
        key += !key;
        for (size_t k = key & (slots.size() - 1);; k = (k + 1) & (slots.size() - 1)) {
            if (slots[k].key == key) return slots[k].v;
            if (slots[k].key) continue;
            if (2 * used >= slots.size()) return again(2 * slots.size(), [](const T &) { return true; }), (*this)[key];
            return used++, slots[k].key = key, slots[k].v = {}, slots[k].v;
        }
    }
    template <class F> void again(size_t size, F stays) {
        std::vector<Slot> old(size);
        old.swap(slots), used = 0;
        for (Slot &s : old) if (s.key && stays(s.v)) {
            size_t k = s.key & (size - 1);
            while (slots[k].key) k = (k + 1) & (size - 1);
            slots[k] = s, used++;
        }
    }
};
