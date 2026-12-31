// Codes and the numbers that are held, in a program that runs: mods/run.h, on this console's memory.
#pragma once
#include "../mods/run.h"
#include "../mods/search.h"
#include "system.h"

struct System::Mods final : codes::Memory {
    explicit Mods(System &s);
    System &s;
    codes::Runner run;
    Search search;
    void field();
    u8 *at(u32 a, u32 n) override;
    void changed(u32 a, u32 n) override;
    bool is_code(u32 a) override;
    void call(u32 a) override;
};
