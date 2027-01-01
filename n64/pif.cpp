// The small chip that talks with the controllers and with the cartridge's memory for saves, and those at the other end: controllers, their paks, and saves.
#include <algorithm>
#include <sys/stat.h>
#include <utility>

#include "gb.h"
#include "machine.h"

namespace n64 {

static u8 pak_sum(const u8 *p) {  // of 32 bytes
    u8 c = 0;
    for (u32 k = 0; k <= 32; k++) for (u32 m = 0x80; m; m >>= 1) {
        const u8 x = c & 0x80 ? 0x85 : 0;
        c <<= 1;
        if (k < 32 && p[k] & m) c |= 1;
        c ^= x;
    }
    return c;
}

// The commands are left there, and done each time they're read: that's how it's known that what's read is now's
void Machine::pif_written() {
    u8 &last = pif_ram[63];
    if (last & 0x30) last = 0x80;       // (the cartridge's chip has answered)
    if (last & 8) last &= ~8;
    if (last & 2) {                     // a question for the cartridge's chip, and its answer
        u8 in[30], key = 11;
        const auto nibble = [&](u32 k) { return pif_ram[48 + k / 2] >> (k & 1 ? 0 : 4) & 15; };
        for (u32 k = 0; k < 30; k++) in[k] = nibble(k);
        static const u8 table[2][16] = {{4, 7, 10, 7, 14, 5, 14, 1, 12, 15, 8, 15, 6, 3, 6, 9}, {4, 1, 10, 7, 14, 5, 14, 1, 12, 9, 8, 5, 6, 3, 12, 9}};
        u32 t = 0;
        u8 out[30];
        for (u32 k = 0; k < 30; k++) {
            out[k] = (key + 5 * in[k]) & 15, key = table[t][out[k]];
            const u32 sign = out[k] >> 3;
            u32 mag = (sign ? ~out[k] : out[k]) & 7;
            if (mag % 3 == 1) t = !sign; else t = sign;
            if (t && (out[k] == 1 || out[k] == 9)) t = 1;
            if (t && (out[k] == 11 || out[k] == 14)) t = 0;
        }
        for (u32 k = 0; k < 15; k++) pif_ram[48 + k] = out[2 * k] << 4 | out[2 * k + 1];
        pif_ram[46] = pif_ram[47] = 0, last &= ~2;
    }
}
void Machine::pif_read() {
    if (pif_ram[63] & 2) return;
    u32 channel = 0;
    for (u32 k = 0; k < 63;) {
        const u8 n = pif_ram[k];
        if (n == 0xFE) break;
        if (n == 0xFF || n == 0xB4 || n == 0x56 || n == 0xB8) { k++; continue; }
        if (n == 0) { channel++, k++; continue; }
        if (n == 0xFD) { channel++, k++; continue; }
        const u32 tx = n & 0x3F, rx = pif_ram[k + 1] & 0x3F;
        if (k + 2 + tx + rx > 64 || !tx) break;
        u8 status = 0;
        joybus(channel, pif_ram + k + 2, tx, pif_ram + k + 2 + tx, rx, status);
        pif_ram[k + 1] = rx | status;
        k += 2 + tx + rx, channel++;
    }
}

void Machine::joybus(u32 ch, const u8 *tx, u32 n, u8 *rx, u32 m, u8 &status) {
    const auto give = [&](std::initializer_list<u8> v) { u32 k = 0; for (const u8 x : v) if (k < m) rx[k++] = x; };
    if (ch < 4) {
        Pad p;
        if (host.pad) host.pad(ch, p);
        if (!p.connected) { status = 0x80; return; }
        switch (tx[0]) {
            case 0: case 0xFF:
                give({5, 0, (u8)(paks[ch] == Pak::NONE ? 0 : transfer[ch].changed ? 3 : 1)}), transfer[ch].changed = false;
                return;
            case 1: give({(u8)(p.buttons >> 8), (u8)p.buttons, (u8)p.x, (u8)p.y}); return;
            case 2: {
                if (n < 3 || m < 33) break;
                const u32 a = (tx[1] << 8 | tx[2]) & 0xFFE0;
                for (u32 k = 0; k < 32; k++) rx[k] = pak_read(ch, a + k);
                rx[32] = pak_sum(rx) ^ (paks[ch] == Pak::NONE ? 0xFF : 0);
                return;
            }
            case 3: {
                if (n < 35 || m < 1) break;
                pak_write(ch, (tx[1] << 8 | tx[2]) & 0xFFE0, tx + 3);
                rx[0] = pak_sum(tx + 3) ^ (paks[ch] == Pak::NONE ? 0xFF : 0);
                return;
            }
        }
        status = 0x40;
        return;
    }
    if (ch == 4 && !is_flash && rom.save != Rom::SRAM && rom.save != Rom::NOTHING) {
        const bool large = rom.save == Rom::EEPROM_16;
        const auto there = [&] { if (eeprom.empty()) eeprom.assign(large ? 2048 : 512, 0xFF); };
        switch (tx[0]) {
            case 0: case 0xFF: give({0, (u8)(large ? 0xC0 : 0x80), 0}); return;
            case 4: there(); for (u32 k = 0; k < m; k++) rx[k] = eeprom[(tx[1] * 8 + k) % eeprom.size()]; return;
            case 5:
                there();
                for (u32 k = 0; k < 8 && k + 2 < n; k++) eeprom[(tx[1] * 8 + k) % eeprom.size()] = tx[2 + k];
                unsaved |= 1, wrote++, give({0});
                return;
        }
    }
    status = 0x80;
}

// ---- the paks. What a program asks tells which one it is: it writes something to the last half of their memory, and looks at what's there
u8 Machine::pak_read(u32 port, u32 a) {
    switch (paks[port]) {
        case Pak::BOTH: if (a >= 0x8000) return a < 0x9000 && transfer[port].on ? 0x80 : 0; [[fallthrough]];
        case Pak::MEMORY: return a < 0x8000 && a < mempak[port].size() ? mempak[port][a] : 0;
        case Pak::RUMBLE: return a >= 0x8000 && a < 0x9000 ? 0x80 : 0;
        case Pak::TRANSFER: {
            auto &t = transfer[port];
            GbCart *const g = gb[port].get();
            if (a >= 0x8000 && a < 0x9000) return t.on ? 0x84 : 0;
            if (!t.on) return 0;
            if (a >= 0xB000 && a < 0xC000) {  // 80: there's a game in it; 1 and 8: it can be read, and isn't held at its start; 4: that was so since it was last asked
                const u8 v = !g ? 0x40 : (t.access ? 0x89 : 0x80) | (t.turned && !(a & 31) ? 0x04 : 0);
                return t.turned = t.turned && a & 31, v;
            }
            if (a >= 0xC000) return g && t.access ? g->read(t.bank * 0x4000 + (a & 0x3FFF)) : 0;
            return 0;
        }
        default: return 0;
    }
}
void Machine::pak_write(u32 port, u32 a, const u8 *from) {
    switch (paks[port]) {
        case Pak::BOTH:  // (who looks for a motor leaves that there, and who keeps saves the number of a bank)
            if (a >= 0x8000 && a < 0x9000) transfer[port].on = from[31] == 0x80;
            else if (a >= 0xC000) rumbling[port] = from[31] & 1;
            [[fallthrough]];
        case Pak::MEMORY:
            if (a < 0x8000 && a + 32 <= mempak[port].size()) { if (memcmp(&mempak[port][a], from, 32)) memcpy(&mempak[port][a], from, 32), unsaved |= 4 << port, wrote++; }
            break;
        case Pak::RUMBLE: if (a >= 0xC000) rumbling[port] = from[31] & 1; break;
        case Pak::TRANSFER: {
            auto &t = transfer[port];
            GbCart *const g = gb[port].get();
            if (a >= 0x8000 && a < 0x9000) { if (from[31] == 0x84) t.turned = !t.on, t.on = true; else if (from[31] == 0xFE) t.on = false; }
            else if (!t.on) break;
            else if (a >= 0xA000 && a < 0xB000) t.bank = from[31] & 3;
            else if (a >= 0xB000 && a < 0xC000) { if (const bool on = from[31] & 1; on != t.access) t.access = on, t.turned = true; }
            else if (a >= 0xC000 && g && t.access) for (u32 k = 0; k < 32; k++) g->write(t.bank * 0x4000 + (a & 0x3FFF) + k, from[k]);
            break;
        }
        default: break;
    }
}

// ---- the flash memory: each command is a word written to one address
void Machine::flash_command(u32 v) {
    static constexpr u64 ID = 0x1111800100C2001Dull;
    switch (v >> 24) {
        case 0x4B: flash_erase = (v & 0xFFFF) * 128; break;
        case 0x78: flash_mode = 2, flash_status = 0x1111800800C2001Dull; break;
        case 0x3C: flash_mode = 4, flash_erase = ~0u; break;   // (all of it)
        case 0xA5: flash_page = (v & 0xFFFF) * 128, flash_status = 0x1111800400C2001Dull; break;
        case 0xB4: flash_mode = 3; break;
        case 0xD2:
            if (flash_mode == 2 || flash_mode == 4) {
                const u32 from = flash_mode == 4 || flash_erase == ~0u ? 0 : flash_erase & ~0x3FFFu, n = flash_mode == 4 || flash_erase == ~0u ? sram.size() : 0x4000;
                if (from + n <= sram.size()) memset(&sram[from], 0xFF, n), unsaved |= 2, wrote++;
            } else if (flash_mode == 3 && flash_page + 128 <= sram.size()) memcpy(&sram[flash_page], flash_buffer, 128), unsaved |= 2, wrote++;
            break;
        case 0xE1: flash_mode = 1, flash_status = ID; break;
        case 0xF0: flash_mode = 0, flash_status = 0x11118004F0000000ull; break;
    }
}

// ---- what's kept, a file for each: as it is in the chip, the highest byte first. (As other programs have them, but for those who turn each word)
static bool read_all(const std::string &p, std::vector<u8> &v, size_t most) {
    FILE *f = open_file(p.c_str(), "rb");
    if (!f) return false;
    v.resize(most), v.resize(fread(v.data(), 1, most, f));
    return fclose(f), !v.empty();
}
static bool write_all(const std::string &p, const std::vector<u8> &v) {
    FILE *f = open_file((p + ".new").c_str(), "wb");
    if (!f) return false;
    const bool ok = (fwrite(v.data(), 1, v.size(), f) == v.size()) & !fclose(f);
    if (!ok) return remove((p + ".new").c_str()), false;
    return remove(p.c_str()), !rename((p + ".new").c_str(), p.c_str());
}
// A Controller Pak as a new one is: its name, and a table that says all of it's free
static std::vector<u8> new_pak() {
    std::vector<u8> v(0x8000, 0);
    u8 id[32]{};
    for (u32 k = 0; k < 24; k++) id[k] = k * 37 + 11;
    id[25] = 1, id[26] = 1;
    u16 a = 0, b = 0xFFF2;
    for (u32 k = 0; k < 28; k += 2) a += id[k] << 8 | id[k + 1];
    b -= a;
    put16(id + 28, a), put16(id + 30, b);
    for (const u32 at : {0x20, 0x60, 0x80, 0xC0}) memcpy(&v[at], id, 32);
    for (u32 k = 5; k < 128; k++) v[0x100 + 2 * k + 1] = v[0x200 + 2 * k + 1] = 3;
    v[0x101] = v[0x201] = 0x71;
    return v;
}
void Machine::load_saves() {
    const auto there = [&](const char *e, std::vector<u8> &v, size_t most) { return !host.saves.empty() && read_all(host.saves + e, v, most); };
    there(".eep", eeprom, 2048);
    if (rom.save == Rom::EEPROM_16 && !eeprom.empty()) eeprom.resize(2048, 0xFF);
    if (there(".fla", sram, 0x20000)) is_flash = true, sram.resize(0x20000, 0xFF);
    else if (rom.save == Rom::FLASH) is_flash = true, sram.assign(0x20000, 0xFF);
    else there(".sra", sram, 0x18000);
    for (u32 k = 0; k < 4; k++) if (!there((".mp" + std::to_string(k + 1)).c_str(), mempak[k], 0x8000) || mempak[k].size() < 0x8000) mempak[k] = new_pak();
}
// Once nothing has been written for two seconds, or ten after the first. By another thread, if there's one
void Machine::write_saves(bool now) {
    const u32 bits = unsaved | (gb[0] && gb[0]->changed ? 64 : 0) | (gb[1] && gb[1]->changed ? 128 : 0) | (gb[2] && gb[2]->changed ? 256 : 0) | (gb[3] && gb[3]->changed ? 512 : 0);
    if (!bits) { quiet = waited = 0; return; }
    if (const u32 sum = wrote; std::exchange(seen_wrote, sum) != sum) quiet = 0; else quiet++;
    if (!now && quiet < 120 && ++waited < 600) return;
    const auto put = [&](const std::string &to, const std::vector<u8> &v) {
        if (host.saves.empty()) return;
        if (host.later) host.later([to = host.saves + to, v] { write_all(to, v); }); else write_all(host.saves + to, v);
    };
    if (unsaved & 1) put(".eep", eeprom);
    if (unsaved & 2) put(is_flash ? ".fla" : ".sra", sram);
    for (u32 k = 0; k < 4; k++) if (unsaved & 4 << k) put(".mp" + std::to_string(k + 1), mempak[k]);
    for (auto &g : gb) if (g && g->changed) { if (auto f = g->keep(); host.later) host.later(f); else f(); }
    unsaved = quiet = waited = 0;
}
void Machine::plug(u32 k, Pak p, std::unique_ptr<GbCart> g) {
    write_saves(true);
    paks[k] = p, gb[k] = std::move(g), transfer[k] = {}, rumbling[k] = false;
    transfer[k].changed = fields != 0;  // (the controller says so once, and programs look again at what's in it)
}

}  // namespace n64
