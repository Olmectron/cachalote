#include "gb.h"

#include "rom.h"

#include <algorithm>
#include <ctime>
#include <utility>

namespace n64 {

static bool whole(const std::string &path, std::vector<u8> &to, size_t most) {
    FILE *f = open_file(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    const size_t n = std::min<size_t>(ftell(f), most);
    fseek(f, 0, SEEK_SET), to.resize(n);
    const bool ok = fread(to.data(), 1, n, f) == n;
    return fclose(f), ok;
}

bool GbCart::load(const std::string &rom, const std::string &save, GbCart &c, std::string &why) {
    c = {};
    if (!open_gb(rom, c.rom, why)) return false;
    if (c.rom.size() < 0x8000) return why = "It isn't a Game Boy game.", false;
    u8 sum = 0;
    for (u32 k = 0x134; k < 0x14D; k++) sum = sum - c.rom[k] - 1;
    if (sum != c.rom[0x14D]) return why = "It isn't a Game Boy game.", false;
    const u8 kind = c.rom[0x147];
    c.chip = kind >= 1 && kind <= 3 ? MBC1 : kind == 5 || kind == 6 ? MBC2 : kind >= 0x0F && kind <= 0x13 ? MBC3 : kind >= 0x19 && kind <= 0x1E ? MBC5 : kind == 0xFC ? CAMERA : PLAIN;
    c.clock = kind == 0x0F || kind == 0x10;
    static const u32 sizes[6] = {0, 0x800, 0x2000, 0x8000, 0x20000, 0x10000};
    const u32 n = c.chip == MBC2 ? 512 : c.chip == CAMERA ? 0x20000 : c.rom[0x149] < 6 ? sizes[c.rom[0x149]] : 0;
    c.rom_path = rom, c.save_path = save;
    std::vector<u8> was;
    if (!save.empty()) whole(save, was, 0x21000);
    c.ram.assign(n, 0xFF);
    std::copy_n(was.begin(), std::min<size_t>(n, was.size()), c.ram.begin());
    if (was.size() > n) c.tail.assign(was.begin() + n, was.end());
    if (c.clock) {
        // (those after the save, as most programs leave them: five registers, five more latched, four bytes each, and the time of then)
        const auto at = [&](u32 k) { return c.tail.size() >= 4 * k + 4 ? c.tail[4 * k] : 0; };
        for (u32 k = 0; k < 5; k++) c.clock_now[k] = at(k);
        if (c.tail.size() >= 44) {
            u64 then = 0;
            memcpy(&then, &c.tail[40], std::min<size_t>(8, c.tail.size() - 40));
            const u64 now = time(nullptr);
            if (!(c.clock_now[4] & 0x40) && then && now > then) {
                u64 s = now - then + c.clock_now[0] + 60 * (c.clock_now[1] + 60 * (c.clock_now[2] + 24ull * (c.clock_now[3] | (c.clock_now[4] & 1) << 8)));
                c.clock_now[0] = s % 60, s /= 60, c.clock_now[1] = s % 60, s /= 60, c.clock_now[2] = s % 24, s /= 24;
                c.clock_now[3] = s & 255, c.clock_now[4] = (c.clock_now[4] & 0xC0) | (s >> 8 & 1) | (s > 511 ? 0x80 : 0);
            }
        }
        std::copy(c.clock_now, c.clock_now + 5, c.latched);
    }
    return true;
}

std::string GbCart::name() const {
    std::string s;
    for (u32 k = 0x134; k < 0x143 && rom[k] >= 32 && rom[k] < 127; k++) s += (char)rom[k];
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

u8 GbCart::read(u32 a) {
    a &= 0xFFFF;
    const auto from = [&](u32 b) { const size_t p = (size_t)b * 0x4000 + (a & 0x3FFF); return rom[p % rom.size()]; };
    if (a < 0x4000) return from(chip == MBC1 && upper ? ram_bank << 5 : 0);
    if (a < 0x8000) return from(chip == PLAIN ? 1 : chip == MBC1 ? bank | ram_bank << 5 : bank);
    if (a < 0xA000 || a >= 0xC000) return 0xFF;
    if (!open && chip != PLAIN) return 0xFF;
    if (chip == MBC3 && ram_bank >= 8) return ram_bank <= 12 ? latched[ram_bank - 8] : 0xFF;
    if (chip == CAMERA && ram_bank & 0x10) return 0;
    if (ram.empty()) return 0xFF;
    if (chip == MBC2) return ram[a & 511] | 0xF0;
    const u32 b = chip == MBC1 ? (upper ? ram_bank : 0) : ram_bank;
    return ram[(b * 0x2000 + (a & 0x1FFF)) % ram.size()];
}

void GbCart::write(u32 a, u8 v) {
    a &= 0xFFFF;
    if (a >= 0xA000 && a < 0xC000) {
        if (!open && chip != PLAIN) return;
        if (chip == MBC3 && ram_bank >= 8) { if (ram_bank <= 12) clock_now[ram_bank - 8] = latched[ram_bank - 8] = v, changed = true; return; }
        if (ram.empty() || (chip == CAMERA && ram_bank & 0x10)) return;
        const u32 b = chip == MBC1 ? (upper ? ram_bank : 0) : ram_bank;
        u8 &to = ram[chip == MBC2 ? a & 511 : (b * 0x2000 + (a & 0x1FFF)) % ram.size()];
        if (to != v) to = v, changed = true;
        return;
    }
    if (a >= 0x8000) return;
    switch (chip) {
        case MBC1:
            if (a < 0x2000) open = (v & 15) == 10;
            else if (a < 0x4000) bank = v & 31 ? v & 31 : 1;
            else if (a < 0x6000) ram_bank = v & 3;
            else upper = v & 1;
            break;
        case MBC2:
            if (a < 0x4000) { if (a & 0x100) bank = v & 15 ? v & 15 : 1; else open = (v & 15) == 10; }
            break;
        case MBC3:
            if (a < 0x2000) open = (v & 15) == 10;
            else if (a < 0x4000) bank = v & 127 ? v & 127 : 1;
            else if (a < 0x6000) ram_bank = v & 15;
            else std::copy(clock_now, clock_now + 5, latched);
            break;
        case MBC5:
            if (a < 0x2000) open = (v & 15) == 10;
            else if (a < 0x3000) bank = (bank & 0x100) | v;
            else if (a < 0x4000) bank = (bank & 0xFF) | (v & 1) << 8;
            else if (a < 0x6000) ram_bank = v & (rom[0x147] >= 0x1C ? 7 : 15);
            break;
        case CAMERA:
            if (a < 0x2000) open = (v & 15) == 10;
            else if (a < 0x4000) bank = v & 63;
            else if (a < 0x6000) ram_bank = v & 0x1F;
            break;
        default: break;
    }
}

std::function<void()> GbCart::keep() {
    changed = false;
    if (save_path.empty()) return [] {};
    std::vector<u8> v = ram;
    v.insert(v.end(), tail.begin(), tail.end());
    return [v = std::move(v), to = save_path, copy = std::exchange(before, {})] {
        if (std::vector<u8> was; !copy.empty() && whole(to, was, 0x21000)) if (FILE *f = open_file(copy.c_str(), "wb")) fwrite(was.data(), 1, was.size(), f), fclose(f);
        FILE *f = open_file((to + ".new").c_str(), "wb");
        if (!f) return;
        const bool ok = (fwrite(v.data(), 1, v.size(), f) == v.size()) & !fclose(f);
        if (ok) remove(to.c_str()), rename((to + ".new").c_str(), to.c_str()), written(to);
        else remove((to + ".new").c_str());
    };
}

}  // namespace n64
