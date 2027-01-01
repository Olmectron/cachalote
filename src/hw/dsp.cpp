#include "dsp.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

static bool tell() { static const bool t = getenv("DSP"); return t; }

void System::Dsp::send(System &s, u32 m, bool interrupt) {
    if (tell()) LOG("[dsp] says %08x%s\n", m, interrupt ? ", and interrupts" : "");
    out.push_back({m, interrupt});
    if (out.size() == 1 && interrupt) s.schedule(E_DSP, s.hz() / 100000);
}
u16 System::Dsp::from_low(System &s) {
    if (out.empty()) return last;
    last = out.front().v, out.pop_front();
    if (tell()) LOG("[dsp] %08x was taken, at %08x\n", last, s.cpu.pc);
    if (!out.empty() && out.front().interrupt) s.schedule(E_DSP, s.hz() / 100000);
    return last;
}
void System::Dsp::mixed(System &s, bool tell) {
    if (!std::exchange(mixing, false)) return;
    s.mixer.wait(list_job);
    if (tell) send(s, 0xDCD10002, true);  // done
}
// The chip needs a millisecond or more of the three that a list is for, and the program has things to do meanwhile: nobody waits for whoever mixes here
// before that. (A program with a hundred voices stood still four of a field's sixteen)
void System::Dsp::mixed_yet(System &s) {
    if (mixing && !s.mixer.ended(list_job) && asked++ < 14) return s.schedule(E_MIXED, s.hz() / 10000);
    mixed(s);
}
void System::Dsp::event(System &s) { s.dsp_control |= 0x80, s.dsp_interrupts(); }

void System::Dsp::control(System &s, u16 was, u32 v) {
    const bool reset = v & 1, starts = was & 4 && !(v & 4);
    if (reset) mixed(s, false);
    if (reset) runs = ROM, rom_what = 0, expects = 0, voices_next = 0, parts_left = 0, out.clear();
    if ((reset && !(v & 4)) || (starts && runs == ROM)) out.clear(), send(s, v & 0x800 ? 0x8071FEED : 0x80544348, false);  // ready for a program; or, begun from its own memory, what the system's small one there says (some look at it)
}

void System::Dsp::start(System &s, bool back) {
    // which one it is: by the words of its own mails, that are in it
    runs = OTHER, ax_quiet = 0, ax_early = false, ax_voice = 0, voices_mails = 1, generation = 1;
    if (s.is_ram(iram, iram_size)) for (u32 k = 0; k + 2 <= iram_size; k += 2) {
        const u16 w = be16(s.ram(iram) + k);
        if (w == 0xBABE) runs = AX;
        if (s.wii && w == 0x0A0F && k < 0x200 && k + 4 <= iram_size && be16(s.ram(iram) + k + 2) == 0xC100) ax_early = true;  // (the last command it knows)
        if (w == 0xF355) runs = OWN;
        // (which voices sound comes in one mail for each sixteen; or in two for all of them, kept one after the other)
        const auto at = [&](u32 j) { return k + 2 * j + 2 <= iram_size ? be16(s.ram(iram) + k + 2 * j) : 0; };
        if (!s.wii && w == 0x16CD && at(1) == 0x0B80 && at(4) == 0x16CB) ax_voice = at(5);  // (what it brings of each)
        if (w == 0x00DC && at(1) == 0xFFFF && at(2) == 0x00FE && at(4) == 0x00FC && at(5) == at(3) + 1 && at(6) == 0x00DE && at(7) == 0xFFFE) voices_mails = 2;
        if (w == 0x0098 && at(1) == 0x8240) generation = 2;
        if (w == 0x8888 && k + 6 <= iram_size && be16(s.ram(iram) + k + 4) == 0x1111) { runs = EARLY, generation = 0; break; }  // (one of them has the key too)
        if (w == 0xABBA) runs = KEY;
    }
    LOG("[dsp] a program of %x bytes: %s\n", iram_size, runs == AX ? "AX" : runs == OWN ? "the maker's own" : runs == EARLY ? "the maker's own, an early one" : runs == KEY ? "a Game Boy Advance's key" : "another");
    if (tell() && s.is_ram(iram, iram_size)) {  // (to be looked at)
        char name[32];
        snprintf(name, sizeof name, "dsp-%x.bin", iram_size);
        if (FILE *f = fopen(name, "wb")) fwrite(s.ram(iram), 1, iram_size, f), fclose(f);
    }
    if (beside && runs == AX) beside->begins(s, iram, iram_size, 0x10);
    if (runs == EARLY) return send(s, 0x88881111, false);
    send(s, back ? 0xDCD10001 : 0xDCD10000, true);
    if (runs == OWN && !back) send(s, 0xF3551111, false);
}

void System::Dsp::mail(System &s, u16 low) {
    to_dsp_low = low, mixed(s);
    const u32 m = (u32)to_dsp_top << 16 | low;
    if (tell()) LOG("[dsp] hears %08x\n", m);
    if (runs == ROM) {
        if (expects) {
            list.push_back(m);
            if (--expects) return;
            const bool back = list[8];
            iram = list[3] & PHYS, iram_size = list[4] & 0xFFFF, list.clear();
            return start(s, back);
        }
        if (m >> 16 == 0x80F3) { rom_what = low; return; }
        const u32 what = rom_what;
        rom_what = 0;
        if (what == 0xA001) iram = m;
        else if (what == 0xA002) iram_size = low;
        else if (what == 0xD001) start(s);
        return;
    }
    if (runs == EARLY) return early(s, m);
    // The program that runs gives its place to another, without the start program: ten words come, where to keep its data (three), the
    // other's code (address, length, where to), where it begins, and its data (three) if it had begun before
    if (!expects && m == 0xCDD10001) {
        runs = ROM, out.clear(), list.clear(), expects = 10;
        return;
    }
    if (!expects && m == 0xCDD10002) {  // another program comes, by the start program
        runs = ROM, out.clear(), send(s, 0x8071FEED, false);
        return;
    }
    if (runs == AX) {
        if (expects) {
            static const bool show = getenv("AX");
            static u32 n = 0;
            if (show && n++ % 200 == 150 && s.is_ram(m, list_size)) {
                LOG("[ax] field %u, list of %u bytes:", s.frames, list_size);
                const u8 *p = s.ram(m);
                for (u32 k = 0; k < list_size / 2; k++) LOG(" %04x", be16(p + 2 * k));
                LOG("\n");
                for (u32 k = 0; k < list_size / 2; k++) if (const u32 a = be32(p + 2 * k); k < 40 && s.is_ram(a, 512) && !(a & 31)) {
                    LOG("[ax]   %08x:", a);
                    for (u32 j = 0; j < 160; j++) LOG(" %04x", be16(s.ram(a) + 2 * j));
                    LOG("\n");
                }
            }
            expects = asked = 0, mixing = true, list_job = s.mixer.post([this, &s, m] { ax_list(s, m); });  // the command list's address
            s.schedule(E_MIXED, s.hz() / 4000);
        } else if (m >> 16 == 0xBABE) expects = 1, list_size = low;
    } else if (runs == OWN) {
        if (expects) {
            list.push_back(m);
            if (!--expects) own_list(s);
        } else if (voices_next) {
            if (voices_mails == 2) masks[4 - 2 * voices_next] = m >> 16 | 0x8000, masks[5 - 2 * voices_next] = m;
            else masks[m >> 16 & 3] = m;
            if (!--voices_next && parts_left && (voices_mails == 2 || m >> 16 == 3)) own_part(s);
        } else if (m >> 16 == 0) expects = low, voices_next = low ? 0 : voices_mails, list.clear();
    } else if (runs == KEY) {
        if (expects) expects = 0, joy_key(s, m & PHYS), send(s, 0xDCD10003, true);
        else if (m >> 16 == 0xABBA) expects = 1;
    } else if (m >> 16 != 0xCDD1) send(s, 0xDCD10004, true);
}

// The early ones take each command as it comes, a mail and then its own, and say 8000 and where the command is in their
// code. While they play, each part waits for a mail, whatever it says, and ends with an interrupt and no mail.
void System::Dsp::early(System &s, u32 m) {
    if (parts_left) return own_part(s);
    const auto code = [&](u32 at) { return s.is_ram(iram + 2 * at, 2) ? be16(s.ram(iram + 2 * at)) : 0; };
    if (!expects) {
        list.assign(1, m);
        const u32 c = m >> 24 & 0x7F, at = code(0x63 + 2 * c);
        if (c == 2) expects = 2;
        else for (u32 k = 0; k < 12; k++) {
            if (code(at + k) == 0x02BF && code(at + k + 1) == 0x0051) expects++;  // (it calls what waits for one more)
            if (code(at + k) == 0x029F) break;
        }
    } else expects--, list.push_back(m);
    if (expects) return;
    const u32 c = list[0] >> 24 & 0x7F;
    if (c == 3) return;
    if (c == 1 && list.size() == 5) voices_at = list[1], effects_at = list[4], own_tables(s, list[2], list[3]);
    if (c == 2) parts_left = list[0] >> 16 & 255, out_volume = list[0] & 0xFFFF, out_left = list[1], out_right = list[2];
    if (c == 12 && list.size() == 2) joy_key(s, list[1] & PHYS);
    send(s, 0x80000000 | (c == 2 ? parts_left : 0x62 + 2 * c), false);
}

// A program sent to an Advance with no cartridge goes in cipher, and the sound processor makes the two words that begin it from the one the
// Advance gave. The first is the cipher's key, a number for the processor here. The second tells the Advance the rest, seven bits a byte: the program's length in eights of bytes
// without its first 0x200 (0-6, 8-14 and 16) and how its logo looks (17-22: its colour, which way it goes, how fast); the top byte adds the
// others up. It goes under one of two words, by its bit 9.
void System::Dsp::joy_key(System &s, u32 at) {
    if (!s.is_ram(at, 20)) return;
    const u8 *p = s.ram(at);
    const u32 to = be32(p + 16), length = be32(p + 12), colour = be32(p + 4) & 7;
    if (!s.is_ram(to, 8)) return;
    const s32 speed = (s8)be32(p + 8);
    const u32 fast = (std::clamp(std::abs(speed), 1, 4) - 1) << 1, looks = speed ? colour << 4 | (speed < 0 ? 8 : 0) | fast : 0x70 | colour << 1;
    const u32 eights = length > 0x200 ? (length - 0x200 + 7) / 8 : 0;
    u32 v = (eights & 0x7F) | (eights & 0x3F80) << 1 | (eights & 0x4000) << 2 | (looks & 0x7E) << 16 | 0x808080;
    v |= ((v + (v >> 8) + (v >> 16)) & 255) << 24 | 0x80000000;
    put32(s.ram(to), __builtin_bswap32(be32(p)) ^ 0x6F646573);  // (an Advance puts a word's lowest byte first)
    put32(s.ram(to) + 4, v ^ (v & 0x200 ? 0x6F646573 : 0x6177614B));
    LOG("[dsp] the key for a program of %u bytes for a Game Boy Advance\n", length);
}

void System::Dsp::own_list(System &s) {
    for (size_t k = 0; k < list.size();) {
        const u32 c = list[k++];
        if (!(c >> 31)) continue;
        const u32 what = c >> 24 & 0x7F;
        if (what == 2 && k + 2 <= list.size()) {  // sound: so many parts, where to
            parts_left = c >> 16 & 255, out_volume = c & 0xFFFF, out_left = list[k], out_right = list[k + 1], k += 2;
        } else {
            if (what == 1 && k + 4 <= list.size()) voices_at = list[k], effects_at = list[k + 3], own_tables(s, list[k + 1], list[k + 2]), k += 4;
            send(s, 0xDCD10004, true), send(s, 0xF3550000 | c >> 16, false);
        }
    }
}
