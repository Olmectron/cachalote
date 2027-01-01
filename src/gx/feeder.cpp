#include "feeder.h"

#include <cstdlib>

#include "../hw/system.h"

bool Feeder::vertices(void *system) { return ((System *)system)->gx->share.one(); }
void Feeder::hand_over() {
    if (!filled) return;
    if (!reader.background) {
        const u64 t0 = ticks_now();
        sys.gx->feed(block, filled), g_spent.graphics += ticks_now() - t0, filled = 0;
        return;
    }
    reader.post([this, b = block, n = filled, job = reader.count() + 1] {
        const u64 t0 = ticks_now();
        sys.gx->piece = job;
        sys.gx->feed_own(b, n);
        g_spent.graphics += ticks_now() - t0;
    });
    block = nullptr, filled = room = 0;
}

void Feeder::send(const u8 *p, u32 n) {
    if (filled + n > room) block = (u8 *)realloc(block, room = std::max(filled + n, 6144u));
    memcpy(block + filled, p, n), filled += n;
    walk(stream, p, n, 0);
    if (new_picture) new_picture = false, finish();
    else if (filled >= 4096 || !reader.background || reader.looks()) hand_over();
}

u32 Feeder::vertex_size(u32 f) {
    static const u8 comp[8] = {1, 1, 2, 2, 4, 4, 4, 4}, color[8] = {2, 3, 4, 2, 3, 4, 4, 4};
    const u32 a = vat[0][f], b = vat[1][f], c = vat[2][f];
    u32 n = std::popcount(vcd_lo & 0x1FF);
    const auto add = [&](u32 kind, u32 direct) { n += kind == 1 ? direct : kind ? kind - 1 : 0; };
    add(vcd_lo >> 9 & 3, (a & 1 ? 3 : 2) * comp[a >> 1 & 7]);
    if (const u32 k = vcd_lo >> 11 & 3) {
        const u32 three = a >> 9 & 1 ? 3 : 1;
        if (k == 1) n += three * 3 * comp[a >> 10 & 7];
        else n += (three == 3 && a >> 31 ? 3 : 1) * (k - 1);
    }
    add(vcd_lo >> 13 & 3, color[a >> 14 & 7]), add(vcd_lo >> 15 & 3, color[a >> 18 & 7]);
    const u32 tex[8] = {a >> 21, b, b >> 9, b >> 18, b >> 27, c >> 5, c >> 14, c >> 23};  // each: the count's bit, the format's three
    for (u32 t = 0; t < 8; t++) add(vcd_hi >> 2 * t & 3, ((tex[t] & 1) + 1) * comp[tex[t] >> 1 & 7]);
    return sizes[f] = n;
}

static u32 place(u32 from) { return (from >> 5) * 0x9E3779B1u >> 21; }
void Feeder::foresee(u32 from, u32 size) {
    const auto it = [&](u32 k) { return calls[k & 4095].from == from && calls[k & 4095].size == size; };
    const u32 most = std::min(same + 8, called);
    u32 k = same;
    while (k < most && !it(k)) k++;
    bool found = k < most;
    if (!found && ++lost >= 64)  // (another scene, or other lists in between: anywhere, now and then)
        for (lost = 0, k = called - 1; !found && k > called - 4096; k--) if (it(k)) found = true, k++;
    if (found) {
        same = k + 1, lost = 0;
        if (const Call &c = calls[(k + 2) & 4095]; k + 2 < called && c.size) {
            const u8 *const p = sys.ram(c.from);
            __builtin_prefetch(p), __builtin_prefetch(p + c.size - 1), __builtin_prefetch(&lists[place(c.from)]), __builtin_prefetch(&sets[place(c.from)]);
            if (c.size > 128) return void(calls[called++ & 4095] = {from, size});
            __builtin_prefetch(p + 64);
        }
    }
    calls[called++ & 4095] = {from, size};
}

// A picture is copied to memory at `to`. One a program makes field after field has nothing special. One made now, a face put together from its eyes and
// its mouth, is a program preparing something: it may make six in a row in the same memory, waiting for nobody, for the chip would read those eyes before
// the next ones are written. So must the reader.
void Feeder::copied(u32 to) {
    Place(&set)[4] = places[(to & 0xFFFFFF) * 0x9E3779B1u >> 25], *p = &set[0];
    for (Place &q : set) {
        if (q.to == to) { p = &q; break; }
        if (q.last < p->last) p = &q;
    }
    if (p->to != to || sys.frames - p->last > 6) p->to = to, p->since = sys.frames;
    p->last = sys.frames, new_picture |= sys.frames - p->since < 4;
}

void Feeder::walk(Walk &w, const u8 *p, u32 n, u32 depth) {
    const u8 *end = p + n;
    const auto painting = [&](const u8 *h) {  // a register of the painting's part
        const u32 r = h[1], v = be32(h + 1) & mask;
        mask = r == 0xFE ? be32(h + 1) & 0xFFFFFF : 0xFFFFFF, cost += 6;
        acts += r - 0x45 < 14;  // (all of these are among them)
        if (r == 0x45 && v & 2) sys.pe_later(true, 0, cost), cost = 0, tellings++;
        else if (r == 0x4B) copy_to = v;
        else if (r == 0x52) cost += 2000, (over = v >> 14 & 1) ? sys.picture_copied(copy_to) : copied(copy_to);
        else if (r == 0x47 || r == 0x48) sys.pe_later(false, (v & 0xFFFF) | (r == 0x48) << 16, cost), cost = 0, tellings++;
    };
    // What a command does, from its first bytes; it gives how many more it has, to be skipped
    const auto take = [&](u32 c, const u8 *h) -> u64 {
        if (c >= 0x80) {
            const u32 f = c & 7, count = be16(h + 1);
            over = false;
            w.formats |= 1u << f, w.needs |= (3 | 0x01010100u >> 6 << f) & ~w.set, cost += 24 * count + 24;
            return (u64)count * (sizes[f] ? sizes[f] : vertex_size(f));
        }
        switch (c >> 3) {
            case 1: {
                const u32 r = h[1], v = be32(h + 2), k = r & 7;
                if (r >> 4 < 5 || r >> 4 > 9) break;
                const u32 n = r >> 4 == 5 ? 0 : r >> 4 == 6 ? 1 : 2 + 8 * ((r >> 4) - 7) + k;
                set_format(n, v);
                if (w.list) w.set |= 1u << n, h == w.head ? void(w.more = true) : void(w.at[n] = h - w.list);
                break;
            }
            case 2: { const u32 more = 4 * (be16(h + 1) + 1); cost += more; return more; }
            case 8: {
                const u32 from = sys.bus(be32(h + 1)), size = be32(h + 5);
                w.more = true, over = false;
                if (depth >= 2 || !sys.is_ram(from, size)) break;
                foresee(from, size);
                const u8 *l = sys.ram(from);
                List *seen = nullptr;
                Sets *its = nullptr;
                u64 ends = 0;
                if (size >= 128 && mask == 0xFFFFFF) {
                    for (const u8 *q : {l, l + 8, l + size - 16, l + size - 8}) {
                        u64 v;
                        memcpy(&v, q, 8), ends = (ends ^ v) * 0x9E3779B97F4A7C15ull, ends ^= ends >> 29;
                    }
                    List *const two = lists[place(from)];
                    seen = two + (two[0].from != from && (two[1].from == from || two[1].used < two[0].used)), its = &sets[place(from)][seen - two];
                    const auto so = [&] {
                        if (!seen->sets) return !seen->each || (sizes[seen->format] ? sizes[seen->format] : vertex_size(seen->format)) == seen->each;
                        if (sum_of(its->needs) != its->sum) return false;
                        for (u32 j = 0; j < its->n; j++) if (const u8 *q = l + its->at[j]; q[0] >> 3 != 1 || q[1] != its->which[j] || be32(q + 2) != its->is[j]) return false;
                        for (u32 j = 0; j < its->n; j++) if (const u32 r = its->which[j]; true) set_format(r >> 4 == 5 ? 0 : r >> 4 == 6 ? 1 : 2 + 8 * ((r >> 4) - 7) + (r & 7), its->is[j]);
                        return true;
                    };
                    if (seen->left && seen->from == from && seen->size == size && seen->ends == ends && so()) {
                        seen->left--, seen->used = sys.frames, cost += seen->cost;
                        break;
                    }
                }
                Walk list;
                const u64 before = cost;
                const u32 did = acts;
                u32 as_came[26];
                if (seen) for (u32 k = 0; k < 26; k++) as_came[k] = format(k);
                list.list = l, walk(list, l, size, depth + 1);
                if (!seen) break;
                *seen = {};
                if (list.more || acts != did || mask != 0xFFFFFF || std::popcount(list.set) > 6 || (!list.set && std::popcount(list.formats) > 1)) break;
                const u32 f = list.formats ? std::countr_zero(list.formats) : 0;
                *seen = {from, size, ends, (u32)(cost - before), (u16)(list.formats ? sizes[f] : 0), (u8)f, 64, sys.frames, list.set != 0};
                if (!list.set) break;
                *its = {};
                for (u32 s = list.set; s; s &= s - 1) {
                    const u32 k = std::countr_zero(s), j = its->n++;
                    its->which[j] = k == 0 ? 0x50 : k == 1 ? 0x60 : 0x70 + (k - 2) / 8 * 16 + (k - 2) % 8, its->at[j] = list.at[k], its->is[j] = format(k);
                }
                // (as they came: now they may be others)
                u32 now[26];
                for (u32 k = 0; k < 26; k++) now[k] = std::exchange(format(k), as_came[k]);
                its->needs = list.needs, its->sum = sum_of(list.needs);
                for (u32 k = 0; k < 26; k++) format(k) = now[k];
                break;
            }
            case 12: painting(h); break;
        }
        return 0;
    };
    static const u8 k_firsts[16] = {1, 6, 5, 1, 5, 5, 5, 5, 9, 1, 1, 1, 5, 1, 1, 1};  // a command's first bytes, all that's needed of it here
    const auto firsts = [](u32 c) -> u32 { return c >= 0x80 ? 3 : k_firsts[c >> 3]; };
    const auto skip = [&](u64 more) {  // (false: it goes on in what comes next)
        const u64 here = std::min<u64>(more, end - p);
        p += here, w.skip = more - here;
        return !w.skip;
    };
    // What was left in the middle by what came before
    if (w.skip && !skip(w.skip)) return;
    if (w.have) {
        const u32 need = firsts(w.head[0]);
        while (w.have < need && p < end) w.head[w.have++] = *p++;
        if (w.have < need) return;
        w.have = 0;
        if (!skip(take(w.head[0], w.head))) return;
    }
    while (p < end) {
        const u32 c = *p, left = end - p;
        if (c == 0x61 && left >= 5) {  // (they come in rows, and nearly all say nothing here)
            u32 rows = 0;
            for (; end - p >= 5 && *p == 0x61 && p[1] - 0x45u >= 14 && p[1] != 0xFE; p += 5) rows++;
            if (rows) mask = 0xFFFFFF, cost += 6 * rows;
            else painting(p), p += 5;
            continue;
        }
        if (!c) {  // (so do those that do nothing, to a list's end)
            for (u64 v; end - p >= 8 && (memcpy(&v, p, 8), !v);) p += 8;
            while (p < end && !*p) p++;
            continue;
        }
        const u32 need = firsts(c);
        if (left < need) { memcpy(w.head, p, w.have = left); return; }
        const u8 *const h = p;
        p += need;
        if (!skip(take(c, h))) return;
    }
}
