#include "lan.h"

#include <algorithm>
#include <cstdlib>

namespace {
// The Ethernet chip's registers. Two of them side by side are a page's number, the low part first
enum : u32 {
    CONTROL = 0x00, FILTER = 0x01, SENT_HOW = 0x04, GOT_HOW = 0x05, MAY_CALL = 0x08, CALLS = 0x09,
    FIRST_PAGE = 0x0A, WRITTEN = 0x16, READ = 0x18, LAST_PAGE = 0x1A, ADDRESS = 0x20, GROUPS = 0x26,
    LINK = 0x30, LINK_IS = 0x31, TO_SEND = 0x48, PAGES = 0x100,
};
enum : u8 { RESET = 0x01, SEND_KEPT = 0x02, SEND = 0x04, LISTEN = 0x08 };       // CONTROL
enum : u8 { ALL = 0x01, NO_GROUPS = 0x04, BROADCASTS = 0x10 };                  // FILTER
enum : u8 { CAME = 0x02, WENT = 0x04, FULL = 0x80 };                            // CALLS and MAY_CALL
constexpr u8 FROM_IT = 0x80;                                                    // the chip in front: the other one calls
constexpr u8 PLUGGED = 0x1E;                                                    // LINK_IS: 100 Mbit, both ways, and the other end agreed
constexpr u32 MOST = 1518, LEAST = 64;
}  // namespace

Lan::Lan(Wire &w) : wire(w), tell(getenv("LAN")) {
    const u32 n = w.number();
    const u8 a[6] = {0x00, 0x09, 0xBF, (u8)(0x40 | (n >> 16 & 63)), (u8)(n >> 8), (u8)n};
    std::copy(a, a + 6, mac), reset();
}
void Lan::reset() {
    std::fill(r, r + 0x100, 0), std::copy(mac, mac + 6, r + ADDRESS), r[LINK_IS] = PLUGGED;
    out.clear(), in.clear();
}
void Lan::cause(u8 bit) {
    if (r[MAY_CALL] & bit && !(r[CALLS] & bit)) causes |= FROM_IT, raise |= !!(asks & FROM_IT), quiet = 0;
    r[CALLS] |= bit;
}
u8 Lan::told(u8 went, u8 came) {
    if (at == 1) LOG("\n[lan] %u: %02x", now, went);
    else if (const bool to = command & 0x40 || at <= (command >> 7 ? 4 : 2); at < 24) LOG(to ? " %02x" : " (%02x)", to ? went : came);
    return came;
}
u8 Lan::one(u8 v, bool write_it) {
    const u32 n = at++;
    if (!n) return command = v, 0;
    if (!(command >> 7)) {  // the chip in front: its register, and what's written to it or read
        if (n == 1) return 0;
        const u32 reg = command & 0x3F;
        if (command & 0x40) {
            if (reg == 2 && n == 2) asks = v, raise |= !!(causes & asks & FROM_IT);
            if (reg == 3 && n == 2) causes &= ~v;
            return 0;
        }
        static const u8 k_kind[4] = {0x04, 0x02, 0x02, 0x00};
        switch (reg) {
            case 0: return n < 6 ? k_kind[n - 2] : 0;
            case 1: return 0xF0;             // its revision
            case 2: return asks;
            case 3: return causes;
            case 0x0B: return 0x80;          // (it's satisfied with who it talks to, and so never asks)
            default: return 0;
        }
    }
    if (n < 4) return n == 1 ? place = v << 8 : n == 2 ? place |= v : 0, 0;
    const u32 reg = place == TO_SEND ? place : (place + n - 4) & 0xFFF;
    if (command & 0x40) return write(reg, v), 0;
    return r[reg];
}
void Lan::write(u32 reg, u8 v) {
    switch (reg) {
        case CONTROL:
            if (v & RESET) reset();
            r[CONTROL] = v & ~(RESET | SEND | SEND_KEPT);
            if (v & (SEND | SEND_KEPT)) {
                if (out.size() >= 14 && out.size() <= MOST) out.resize(std::max<size_t>(out.size(), 60)), wire.send(out.data(), out.size()), sent++;
                out.clear(), r[SENT_HOW] = 0, cause(WENT);
            }
            return;
        case CALLS: r[CALLS] &= ~v; return;
        case LINK:  // (it finds out what it's plugged to at once: 100 Mbit, both ways at the same time)
            r[LINK] = v & ~0x0C;
            return;
        case TO_SEND: if (out.size() < 2048) out.push_back(v); return;
        case LINK_IS: case SENT_HOW: case GOT_HOW: return;
    }
    r[reg] = v;
    if (reg == READ + 1 && !in.empty()) fill();  // (there's room again)
}
// A frame goes to the ring, from the first page to the last, that one too: where the next one will be, its size and how it came, and then it. False: there's no room until the program reads
bool Lan::keep(const std::vector<u8> &f) {
    const auto page = [&](u32 reg) { return (u32)(r[reg] | (r[reg + 1] & 15) << 8) & 15; };
    const u32 first = std::max(1u, page(FIRST_PAGE)), last = page(LAST_PAGE) > first ? page(LAST_PAGE) : 15, read = page(READ), all = last - first + 1;
    u32 to = page(WRITTEN);
    if (to < first || to > last) to = first;
    const u32 n = std::max<u32>(f.size(), LEAST), pages = (n + 4 + 255) / 256;
    const u32 used = read >= first && read <= last ? (to + all - read) % all : 0;
    if (used + pages >= all) return false;
    const u32 next = first + (to - first + pages) % all, word = next | (n + 4) << 12;
    for (u32 k = 0; k < n + 4; k++) {
        r[to * 256 + (k & 255)] = k < 4 ? word >> 8 * k : k - 4 < f.size() ? f[k - 4] : 0;
        if ((k & 255) == 255) to = to == last ? first : to + 1;
    }
    r[GOT_HOW] = 0, r[WRITTEN] = next, r[WRITTEN + 1] = 0, got++;
    return true;
}
void Lan::fill() {
    bool came = false;
    while (!in.empty() && keep(in.front())) in.pop_front(), came = true;
    if (came) r[CALLS] &= ~CAME, cause(CAME);
}
void Lan::tick() {
    now++;
    std::vector<u8> f;
    while (in.size() < 64 && wire.take(f)) {
        if (f.size() < 14 || f.size() > MOST || !(r[CONTROL] & LISTEN)) { lost++; continue; }
        const bool all = std::all_of(f.begin(), f.begin() + 6, [](u8 b) { return b == 0xFF; }), group = f[0] & 1;
        if (r[FILTER] & ALL || (group ? all ? true : !(r[FILTER] & NO_GROUPS) : std::equal(f.begin(), f.begin() + 6, r + ADDRESS))) in.push_back(std::move(f));
    }
    if (!(r[CONTROL] & LISTEN)) return in.clear();
    fill();
    if (!in.empty()) cause(FULL);
    // (one that came while the program was saying that it had seen the last: it's called again)
    const bool waits = r[READ] != r[WRITTEN];
    quiet = waits ? quiet + 1 : 0;
    if (quiet > 5) quiet = 0, r[CALLS] &= ~CAME, cause(CAME);
}
