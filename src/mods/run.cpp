#include "run.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <utility>

namespace codes {
void Runner::take(const Book &b, bool on) {
    patches.clear(), replays.clear(), lines.clear(), placed.clear(), room = ROOM, again = true;
    if (!on) return;
    for (const Code &c : b.all) {
        if (!c.on || !c.wrong.empty()) continue;
        if (c.kind == PATCH) patches.insert(patches.end(), c.words.begin(), c.words.end());
        else if (c.kind == REPLAY) replays.push_back(c.words);
        else lines.insert(lines.end(), c.words.begin(), c.words.end()), lines.insert(lines.end(), {0xE0000000, 0x80008000});  // (one that leaves something open isn't the next one's trouble)
    }
}
u32 Runner::get(Memory &m, u32 a, u32 n) {
    const u8 *const p = m.at(a, n);
    return !p ? 0 : n == 1 ? *p : n == 2 ? be16(p) : be32(p);
}
void Runner::put(Memory &m, u32 a, u32 v, u32 n) {
    u8 *const p = m.at(a, n);
    if (!p || get(m, a, n) == (n == 4 ? v : v & ((1u << 8 * n) - 1))) return;
    if (m.is_code(a)) if (const u8 *const w = m.at(a & ~3u, 4)) undo.try_emplace(a & ~3u, be32(w));
    for (u32 k = 0; k < n; k++) p[k] = v >> 8 * (n - 1 - k);
    m.changed(a, n);
}
void Runner::first(Memory &m) {
    again = false;
    patch(m, true);
    for (const auto &w : replays) replay(m, w, true);
    gecko_first(m);
}
void Runner::field(Memory &m) {
    if (again) {
        again = false;
        for (const auto &[a, v] : std::exchange(undo, {})) if (u8 *const p = m.at(a, 4)) p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v, m.changed(a, 4);
    }
    busy = 0;
    patch(m, false);
    for (const auto &w : replays) replay(m, w, false);
    if (!lines.empty()) gecko(m);
}
void Runner::patch(Memory &m, bool only_code) {
    for (size_t k = 0; k + 4 <= patches.size(); k += 4) {
        const u32 a = patches[k], n = patches[k + 1] & 7;
        if (only_code && !m.is_code(a)) continue;
        if (!(patches[k + 1] & 8) || get(m, a, n) == patches[k + 3]) put(m, a, patches[k + 2], n);
    }
}

// ---- an Action Replay's. The first word: 2 bits of what's done, 3 of whether, 2 of how large, and 25 of where
void Runner::replay(Memory &m, const std::vector<u32> &w, bool only_code) {
    int skip = 0;  // lines; -1: until they're all wanted again, -2: the rest
    const auto write = [&](u32 a, u32 v, u32 n) { if (!only_code || m.is_code(a)) put(m, a, v, n); };
    for (size_t k = 0; k + 2 <= w.size(); k += 2) {
        const u32 c = w[k], v = w[k + 1], a = 0x80000000 | (c & 0x01FFFFFF), size = c >> 25 & 3, n = 1u << std::min(size, 2u);
        busy++;
        if (!c && v == 0x40000000) { if (skip == -1) skip = 0; continue; }
        if (skip) { if (skip > 0) skip--; continue; }
        if (!c) {
            if (v >> 29 != 4 || k + 4 > w.size()) continue;
            // two lines: a value that may grow, over and over at places so far apart; or memory copied
            const u32 to = 0x80000000 | (v & 0x01FFFFFF), s = v >> 25 & 3, x = w[k + 2], y = w[k + 3];
            k += 2, busy++;
            if (only_code) continue;
            if (s == 3) {
                const bool by = y >> 16 & 0xFFFF;
                const u32 from = by ? get(m, x, 4) : x, there = by ? get(m, to, 4) : to;
                for (u32 j = 0; j < (y & 0xFFFF) && m.at(from + j, 1); j++) put(m, there + j, get(m, from + j, 1), 1);
                continue;
            }
            const u32 each = 1u << s;
            for (u32 j = 0; j < (y >> 16 & 255); j++) put(m, to + j * (u32)((s32)(s16)y * (s32)each), x + j * (u32)(s32)(s8)(y >> 24), each);
            continue;
        }
        if (const u32 is = c >> 27 & 7) {
            const u32 now = get(m, a, n), than = n == 4 ? v : v & ((1u << 8 * n) - 1);
            const s32 snow = n == 1 ? (s32)(s8)now : n == 2 ? (s32)(s16)now : (s32)now, sthan = n == 1 ? (s32)(s8)than : n == 2 ? (s32)(s16)than : (s32)than;
            const bool so = is == 1 ? now == than : is == 2 ? now != than : is == 3 ? snow < sthan : is == 4 ? snow > sthan : is == 5 ? now < than : is == 6 ? now > than : (now & than) != 0;
            if (only_code || !so) skip = c >> 30 == 0 ? 1 : c >> 30 == 1 ? 2 : c >> 30 == 2 ? -1 : -2;  // (what's asked for before it runs isn't so)
            continue;
        }
        switch (c >> 30) {
            case 0:
                if (n == 1) for (u32 j = 0; j <= v >> 8; j++) { if (!m.at(a + j, 1)) break; write(a + j, v & 255, 1); }
                else if (n == 2) for (u32 j = 0; j <= v >> 16; j++) { if (!m.at(a + 2 * j, 2)) break; write(a + 2 * j, v & 0xFFFF, 2); }
                else write(a, v, 4);
                break;
            case 1: {
                const u32 p = get(m, a, 4);
                if (only_code || !m.at(p, 4)) break;
                if (n == 1) put(m, p + (v >> 8), v & 255, 1);
                else if (n == 2) put(m, p + (v >> 16) * 2, v & 0xFFFF, 2);
                else put(m, p, v, 4);
                break;
            }
            case 2: if (!only_code) put(m, a, size == 3 ? std::bit_cast<u32>(std::bit_cast<float>(get(m, a, 4)) + std::bit_cast<float>(v)) : get(m, a, n) + v, n); break;
        }  // (3: how the box gets in the program, which isn't needed)
    }
}

// ---- Gecko's
u32 Runner::place(Memory &m, u32 line, u32 count) {
    if (const auto it = placed.find(line); it != placed.end()) return it->second;
    const u32 size = 8 * count;
    if (!count || room + size > ROOM_END || !m.at(room, size)) {
        if (count) LOG("[codes] there's no room for %u more instructions\n", 2 * count);
        return placed[line] = 0;
    }
    return placed[line] = std::exchange(room, room + size);
}
// (its last word is where it goes back to the program)
void Runner::insert(Memory &m, u32 at, u32 line, u32 count) {
    const u32 to = place(m, line, count);
    if (!to || !m.at(at, 4)) return;
    for (u32 k = 0; k + 1 < 2 * count; k++) put(m, to + 4 * k, lines[2 * line + 2 + k], 4);
    const u32 last = to + 8 * count - 4;
    put(m, last, 0x48000000 | ((at + 4 - last) & 0x03FFFFFC), 4);
    put(m, at, 0x48000000 | ((to - at) & 0x03FFFFFC), 4);
}
static u32 length_of(u32 c, u32 v) {  // how many lines are the code's own, after its first
    const u32 is = c >> 24 & 0xFE;
    if (is >= 0xF0) return is == 0xF2 || is == 0xF4 ? v & 255 : is == 0xF6 ? c & 255 : 0;
    switch (is & 0xEE) {
        case 0x06: return v / 8 + (v & 7 ? 1 : 0);
        case 0x08: return 1;
        case 0xC0: case 0xC2: return v;
    }
    return 0;
}
void Runner::gecko_first(Memory &m) {
    u32 inside = 0;
    bool moved = false;  // where they're counted from isn't the memory's beginning
    for (u64 k = 0; 2 * k < lines.size(); k += 1 + (u64)length_of(lines[2 * k], lines[2 * k + 1])) {
        const u32 c = lines[2 * k], v = lines[2 * k + 1], what = c >> 24 & 0xEE, a = 0x80000000 | (c & 0x01FFFFFF);
        if (c >> 28 == 0xF) { if ((c >> 24 & 0xFE) == 0xF6) inside++; continue; }
        if (what == 0xE0) { inside = 0, moved = v >> 16 && v >> 16 != 0x8000; continue; }
        if (what == 0xE2) { inside -= std::min(inside, c & 255); continue; }
        if (what >> 5 == 1 || what >> 5 == 5 || what == 0xCE || what == 0xCC || what >> 5 == 3) { inside++; continue; }  // (what comes after going somewhere else isn't known either)
        if (what >> 5 == 2) { moved = true; continue; }
        if (inside || moved || c >> 28 & 1 || !m.is_code(a)) continue;
        if (length_of(c, v) >= lines.size() / 2 - k) break;
        if (what == 0x04) put(m, a & ~3u, v, 4);
        else if (what == 0x02) for (u32 j = 0; j <= v >> 16 && m.is_code(a + 2 * j); j++) put(m, (a & ~1u) + 2 * j, v & 0xFFFF, 2);
        else if (what == 0x06) { for (u32 j = 0; j < v && m.is_code(a + j); j++) put(m, a + j, lines[2 * k + 2 + j / 4] >> (24 - 8 * (j & 3)), 1); }
        else if (what == 0xC2) insert(m, a & ~3u, k, v);
        else if (what == 0xC6) put(m, a & ~3u, 0x48000000 | ((v - a) & 0x03FFFFFC), 4);
    }
}
void Runner::gecko(Memory &m) {
    u32 ba = 0x80000000, po = 0x80000000, off = 0;  // off: a bit for each condition that's open, the lowest the last one's: 1, it isn't so
    const u32 n = lines.size() / 2;
    const auto when = [&](bool so) { off = off << 1 | (off & 1 || !so); };
    const auto over = [&](u32 many) { off = many > 31 ? 0 : off >> many; };
    const auto compare = [&](u32 how, u32 x, u32 y) { return how == 0 ? x == y : how == 1 ? x != y : how == 2 ? x > y : x < y; };
    const auto ends = [&](u32 v) { if (v >> 16) ba = v & 0xFFFF0000; if (v & 0xFFFF) po = v << 16; };
    for (u32 k = 0, done = 0; k < n && done < 100000; done++, busy++) {  // (one that never ends doesn't stop the game)
        const u32 c = lines[2 * k], v = lines[2 * k + 1], what = c >> 24 & 0xEE, line = k;
        const bool by_po = c >> 28 & 1, runs = !(off & 1);
        const u32 from = by_po ? po : ba & 0xFE000000, a = from + (c & 0x01FFFFFF), size = c >> 20 & 15, bytes = 1u << std::min(size, 2u);
        if (length_of(c, v) >= n - k) break;  // (it says it's longer than it is)
        k += 1 + length_of(c, v);
        const u32 own = 2 * line + 2;  // its other lines
        if (c >> 28 == 0xF) {
            const u32 is = c >> 24 & 0xFE;
            if (is == 0xF0) continue;  // (a file's end: there are others after it)
            if (is == 0xF6) {  // looks for some words, and what follows is for where they are
                const u32 lo = v & 0xFFFF0000, hi = v << 16, many = c & 255;
                u32 &found = lines[2 * line];
                if (runs && !(found >> 8 & 255)) {
                    u32 at = 0;
                    for (u32 p = lo == 0x80000000 ? 0x80003000 : lo; many && p + 8 * many <= hi && !at; p += 4) {
                        u32 j = 0;
                        while (j < 2 * many && get(m, p + 4 * j, 4) == lines[own + j]) j++;
                        if (j == 2 * many) at = p;
                    }
                    found |= at ? 0x300 : 0x100;
                    if (at) lines[2 * line + 1] = at;
                }
                const bool there = runs && (found >> 8 & 255) == 3;
                if (there) po = lines[2 * line + 1];
                when(there);
            } else if (runs) {  // instructions for where some halfwords are what's expected
                const u32 at = ((c >> 24 & 0xFE) == 0xF4 ? po : ba & 0xFE000000) + (c & 0x01FFFFFF);
                const s32 many = (s8)(v >> 24);
                u32 sum = 0;
                for (s32 j = 0; j < std::abs(many); j++) sum ^= get(m, many > 0 ? at + 4 + 2 * j : at - 2 - 2 * j, 2);
                if (sum == (v >> 8 & 0xFFFF) || placed.contains(line)) insert(m, at, line, v & 255);
            }
            continue;
        }
        const u32 kind = what >> 5, sub = what >> 1 & 7;
        switch (kind) {
            case 0:
                if (!runs) break;
                if (sub == 0) for (u32 j = 0; j <= v >> 16; j++) put(m, a + j, v & 255, 1);
                else if (sub == 1) for (u32 j = 0; j <= v >> 16; j++) put(m, (a & ~1u) + 2 * j, v & 0xFFFF, 2);
                else if (sub == 2) put(m, a & ~3u, v, 4);
                else if (sub == 3) for (u32 j = 0; j < v && own + j / 4 < lines.size(); j++) put(m, a + j, lines[own + j / 4] >> (24 - 8 * (j & 3)) & 255, 1);
                else if (sub == 4) {
                    const u32 t = lines[own], grows = lines[own + 1], each = 1u << std::min(t >> 28, 2u);
                    for (u32 j = 0; j <= (t >> 16 & 0xFFF); j++) put(m, a + j * (t & 0xFFFF), v + j * grows, each);
                }
                break;
            case 1: {
                if (c & 1) over(1);
                const u32 at = a & ~1u;
                if (off & 1) when(false);
                else if (sub < 4) when(compare(sub, get(m, at & ~3u, 4), v));
                else when(compare(sub - 4, get(m, at, 2) & ~(v >> 16) & 0xFFFF, v & 0xFFFF));
                break;
            }
            case 2: {
                if (!runs) break;
                u32 &to = sub & 4 ? po : ba;
                const u32 x = v + (c >> 16 & 1 ? by_po ? po : ba : 0) + (c >> 12 & 1 ? gr[c & 15] : 0), plus = c >> 20 & 1 ? to : 0;
                if ((sub & 3) == 0) to = plus + get(m, x, 4);
                else if ((sub & 3) == 1) to = plus + x;
                else if ((sub & 3) == 2) put(m, x, to, 4);
                // (where the next line is. It's not in the console's memory: only those lines that look at themselves would tell)
                break;
            }
            case 3: {
                auto &b = block[v & 15];
                const bool goes = size == 2 || (size == 1) == !runs;
                const u32 to = k + (s32)(s16)c;
                if (sub == 0) { if (runs) b = {c & 0xFFFF, k}; }
                else if (sub == 1) { if (runs && b.times) b.times--, k = b.next; }
                else if (!goes) break;
                else if (sub == 2) k = b.next;
                else if (sub == 3) k = to;
                else if (sub == 4) b.next = k, k = to;
                break;
            }
            case 4: {
                if (!runs) break;
                u32 &r = gr[c & 15];
                const u32 base = by_po ? po : ba;
                if (sub == 0) r = (size & 1 ? r : 0) + v + (c >> 16 & 1 ? base : 0);
                else if (sub == 1) r = get(m, v + (c >> 16 & 1 ? base : 0), bytes);
                else if (sub == 2) for (u32 j = 0; j <= (c >> 4 & 0xFFF); j++) put(m, v + (c >> 16 & 1 ? base : 0) + j * bytes, r, bytes);
                else if (sub == 3 || sub == 4) {
                    const u32 mode = c >> 16 & 3, y0 = sub == 3 ? v : gr[v & 15], x = mode & 1 ? get(m, r, 4) : r, y = mode & 2 ? get(m, y0, 4) : y0;
                    const float fx = std::bit_cast<float>(x), fy = std::bit_cast<float>(y);
                    u32 z = x;
                    switch (size) {
                        case 0: z = x + y; break;
                        case 1: z = x * y; break;
                        case 2: z = x | y; break;
                        case 3: z = x & y; break;
                        case 4: z = x ^ y; break;
                        case 5: z = y & 32 ? 0 : x << (y & 31); break;
                        case 6: z = y & 32 ? 0 : x >> (y & 31); break;
                        case 7: z = std::rotl(x, y & 31); break;
                        case 8: z = (s32)x >> std::min(y & 63, 31u); break;
                        case 9: z = std::bit_cast<u32>(fx + fy); break;
                        case 10: z = std::bit_cast<u32>(fx * fy); break;
                    }
                    if (mode & 1) put(m, r, z, 4); else r = z;
                } else {  // memory copied: from what's in N, or to what's in K and some more. F is the base
                    const u32 many = c >> 8 & 0xFFFF, gn = c >> 4 & 15, gk = c & 15;
                    const u32 src = sub == 5 ? gr[gn] : (gn == 15 ? base : gr[gn]) + v, dst = sub == 5 ? (gk == 15 ? base : gr[gk]) + v : gr[gk];
                    for (u32 j = 0; j < many && m.at(src + j, 1); j++) put(m, dst + j, get(m, src + j, 1), 1);
                }
                break;
            }
            case 5: {
                if (sub < 4) {
                    if (c & 1) over(1);
                    if (off & 1) { when(false); break; }
                    const auto half = [&](u32 r) { return get(m, r == 15 ? a & ~1u : gr[r], 2) & ~v & 0xFFFF; };
                    when(compare(sub, half(v >> 28), half(v >> 24 & 15)));
                    break;
                }
                // one that counts how many times it has been looked at while what's before it is so
                u32 &self = lines[2 * line];
                if (c & 1) over(1);
                if (off & 1) { self &= ~0x000FFFF0u, when(false); break; }
                const u32 count = std::min((self >> 4 & 0xFFFF) + 1, 0xFFFFu);
                const bool so = compare(sub - 4, count, v & ~(v >> 16) & 0xFFFF);
                self = (self & ~0x000FFFF0u) | (so && c & 8 ? 0 : count) << 4, when(so);
                break;
            }
            case 6:
                if (sub == 6) {  // a switch: each time what's before it comes to be so, it changes
                    u32 &self = lines[2 * line + 1];
                    if (runs && !(self & 2)) self ^= 1, self |= 2;
                    else if (!runs) self &= ~2u;
                    off = (off & ~1u) | !(self & 1);
                } else if (sub == 7) {
                    if (c & 1) over(1);
                    const u32 x = by_po ? po : ba;
                    when(x >= (v & 0xFFFF0000) && x < v << 16);
                } else if (!runs) break;
                else if (sub == 0) {
                    if (const u32 to = place(m, line, v)) { for (u32 j = 0; j < 2 * v; j++) put(m, to + 4 * j, lines[own + j], 4); m.call(to); }
                } else if (sub == 1) insert(m, a & ~3u, line, v);
                else if (sub == 3) put(m, a & ~3u, 0x48000000 | ((v - (a & ~3u)) & 0x03FFFFFC), 4);
                break;
            case 7:
                if (sub == 0) off = 0, ends(v);
                else if (sub == 1) {
                    over(c & 255);
                    if (c >> 20 & 1 && !(off & 2)) off ^= 1;  // (otherwise. Inside one that isn't so, neither is)
                    ends(v);
                }
                break;
        }
    }
}
}  // namespace codes
