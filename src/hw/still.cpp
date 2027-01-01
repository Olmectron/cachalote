#include "still.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <utility>

#include "system.h"

static constexpr size_t PART = offsetof(Cpu, irq);  // the registers
static bool g_asked;
static u32 (*g_read)(Cpu *, u32, u32);
static void (*g_write)(Cpu *, u32, u64, u32);
// How the list of commands goes is as good as memory: until an event nobody but the program changes it. But for one thing, whether the chip has taken them
// all, which another core says at any time (System::list_status)
static constexpr u32 LIST = 0x0C000000, TAKEN = 8, AS_IS = ~0u;
static bool g_lists;                         // it was asked for
static u32 g_list, g_list_says = AS_IS;      // and what it was; and what it's to be, for who tries
// Where the list is, how far it's written and how far it's read, are so with nothing else to it: they're among the words a round reads
static bool as_memory(u32 p) { return (p >= LIST + 4 && p < LIST + 0x80) || (p >= 0x0C00300C && p < 0x0C003018); }
static u32 says(const Cpu &c, u32 p) { return is_memory(p) ? be32(c.mem + p) : c.read(const_cast<Cpu *>(&c), p, 4); }
static u32 read_seen(Cpu *c, u32 a, u32 n) {
    if (as_memory(a & PHYS) && n != 1) return g_read(c, a, n);
    if ((a & PHYS) != LIST || n != 2) return g_asked = true, g_read(c, a, n);
    if (g_list_says != AS_IS) return g_list_says;
    const u32 v = g_read(c, a, n);
    if (g_lists && v != g_list) g_asked = true;
    return g_lists = true, g_list = v;
}
static void write_seen(Cpu *c, u32 a, u64 v, u32 n) { g_asked = true, g_write(c, a, v, n); }
// (and when it's only tried)
static u32 read_none(Cpu *c, u32 a, u32 n) { return as_memory(a & PHYS) && n != 1 ? g_read(c, a, n) : (a & PHYS) == LIST && n == 2 && g_list_says != AS_IS ? g_list_says : (g_asked = true, 0); }
static void write_none(Cpu *, u32, u64, u32) { g_asked = true; }

bool Still::touch(const Cpu &c, u32 ea, u32 bytes, u32 how) {
    const u32 from = ea & PHYS, to = from + bytes;
    for (u32 p = from & ~3u; p < to; p += 4) {
        if (!is_memory(p) && !(how == READ && as_memory(p))) { if (how == READ) continue; return false; }  // (hardware that's read: read_seen says)
        u32 h = p * 0x9E3779B1u >> 22;
        while (slots[h] && words[slots[h] - 1].at != p) h = (h + 1) & 1023;
        if (!slots[h]) {
            if (words.size() >= 600) return false;
            words.push_back({p, says(c, p), 0}), slots[h] = words.size();
        }
        Word &w = words[slots[h] - 1];
        if (how != READ) w.how |= from <= p && p + 4 <= to ? WRITTEN | WHOLE : WRITTEN;
        else if (!(w.how & WHOLE)) w.how |= READ;
    }
    return true;
}
bool Still::as_it_was(const Cpu &c) const { return std::all_of(words.begin(), words.end(), [&](const Word &w) { return !(w.how & READ) || says(c, w.at) == w.was; }); }

bool Still::step(System &s) {
    Cpu &c = s.cpu;
    const u32 w = be32(c.mem + code_place(c.pc)), op = w >> 26, d = w >> 21 & 31, a = w >> 16 & 31, b = w >> 11 & 31, x = w >> 1 & 0x3FF, base = a ? c.gpr[a] : 0;
    if (needs_fp(w)) { if (!(c.msr & MSR_FP)) return false; floats = true; }
    if (op == 17) return false;
    bool ok = true;
    if (op >= 32 && op < 36 || op >= 40 && op < 44 || op >= 48 && op < 52) ok = touch(c, base + (s16)w, op >= 50 ? 8 : 4, READ);
    else if (op == 46) ok = touch(c, base + (s16)w, 4 * (32 - d), READ);
    else if (op == 56 || op == 57) ok = touch(c, base + ((s32)(w << 20) >> 20), 8, READ);
    else if (op == 36 || op == 37 || op == 38 || op == 39 || op == 44 || op == 45 || (op >= 52 && op < 56)) ok = touch(c, base + (s16)w, op >= 54 ? 8 : op == 38 || op == 39 ? 1 : op == 44 || op == 45 ? 2 : 4, WRITTEN);
    else if (op == 47) ok = touch(c, base + (s16)w, 4 * (32 - d), WRITTEN);
    else if (op == 60 || op == 61) ok = touch(c, base + ((s32)(w << 20) >> 20), 4, WRITTEN) && touch(c, base + ((s32)(w << 20) >> 20) + 4, 1, WRITTEN);
    else if (op == 4 && ((x & 31) == 7 || x == 1014)) return false;
    else if (op == 4 && (x & 31) == 6) ok = touch(c, base + c.gpr[b], 8, READ);
    else if (op == 31) {
        const u32 spr = a | b << 5;
        if (x == 151 || x == 183 || x == 215 || x == 247 || x == 407 || x == 439 || x == 662 || x == 663 || x == 695 || x == 727 || x == 759 || x == 918 || x == 983) {
            ok = touch(c, base + c.gpr[b], x == 727 || x == 759 ? 8 : x == 215 || x == 247 ? 1 : x == 407 || x == 439 || x == 918 ? 2 : 4, WRITTEN);
        } else if (x == 23 || x == 55 || x == 87 || x == 119 || x == 279 || x == 311 || x == 343 || x == 375 || x == 534 || x == 535 || x == 567 || x == 599 || x == 631 || x == 790) ok = touch(c, base + c.gpr[b], 8, READ);
        else if (x == 371) clock = true;
        // (reservations, strings of bytes, zeros by lines, code, tables of pages)
        else if (x == 20 || x == 150 || x == 533 || x == 597 || x == 661 || x == 725 || x == 1014 || x == 470 || x == 982 || x == 306 || x == 210 || x == 242) return false;
        // (those a thread takes with it are among the registers compared; the rest of the system's may tell the time, or do something)
        else if ((x == 339 || x == 467) && spr != 1 && spr != 8 && spr != 9 && spr != SPR_SRR0 && spr != SPR_SRR1 && !(spr >= SPR_GQR0 && spr < SPR_GQR0 + 8)) return false;
    }
    if (!ok) return false;
    c.cycles--, g_spent.stepped++;
    ppc_step(c, w);
    return !g_asked && !c.irq;
}

// What may be the time's: the registers no routine keeps for another
constexpr u32 FLOATS = 14;  // (those of them for numbers that aren't whole: some wait in milliseconds)
static void spoil(Cpu &c, const u8 *was, const u8 *now) {
    const auto differ = [&](const void *p, size_t n) { const size_t o = (u8 *)p - (u8 *)&c; return memcmp(was + o, now + o, n) != 0; };
    for (u32 k = 0; k < 13; k++) if (k != 1 && k != 2 && differ(&c.gpr[k], 4)) c.gpr[k] ^= 0x5A5A5A5A;
    for (u32 k = 0; k < FLOATS; k++) for (double &v : c.fpr[k]) if (differ(&v, 8)) { u64 b; memcpy(&b, &v, 8), b ^= 0x9A5A5A5A5A5A5A5A, memcpy((void *)&v, &b, 8); }
    for (u32 k = 0; k < 8; k++) if (differ(&c.cr[k], 1)) c.cr[k] ^= 14;
    if (differ(&c.ctr, 4)) c.ctr ^= 0x5A5A5A5A;
    if (differ(&c.ca, 4)) c.ca ^= 1;
}
static bool same(const Cpu &c, const u8 *was, bool clock, bool floats) {
    static u8 mine[PART];
    memcpy(mine, (const void *)&c, PART);
    const auto let = [&](const void *p, size_t n) { const size_t o = (const u8 *)p - (const u8 *)&c; memcpy(mine + o, was + o, n); };
    let(&c.cycles, 4);
    if (c.msr & MSR_EE) let(&c.srr0, 4), let(&c.srr1, 4);  // (any interrupt changes them)
    if (!floats) {
        const u32 msr = (c.msr & ~MSR_FP) | (((const Cpu *)was)->msr & MSR_FP);
        let(c.fpr, sizeof c.fpr), let(&c.fpscr, 4), memcpy(mine + offsetof(Cpu, msr), &msr, 4);
    }
    if (clock) {
        for (u32 k = 0; k < 13; k++) if (k != 1 && k != 2) let(&c.gpr[k], 4);
        let(c.cr, 8), let(&c.ctr, 4), let(&c.ca, 4), let(c.fpr, FLOATS * sizeof c.fpr[0]);
    }
    return !memcmp(mine, was, PART);
}

static u64 spot(const Cpu &c) { return (u64)c.pc << 32 | c.gpr[1]; }
static u32 place(const Cpu &c) { return (c.pc ^ c.lr << 8 ^ c.gpr[1] << 3) | 3; }  // (which round it is; no address has those bits)

// c is back where the round began, with was's registers but for those of the time
bool Still::later(System &s, const u8 *was) {
    Cpu &c = s.cpu;
    static u8 here[PART], after[2][PART];
    memcpy(here, (void *)&c, PART);
    const u64 more = ahead * s.vi_line_time();
    c.read = read_none, c.write = write_none;
    seen.clear();
    const u32 of = place(c);
    const auto reads = [&](u32 p) { return std::any_of(words.begin(), words.end(), [&](const Word &w) { return w.at == p && w.how & READ; }); };
    std::erase_if(doubtful, [&](const Doubt &d) { return !reads(d.at); });
    for (const Word &w : words) if (w.how & READ) {  // (it's as it was)
        seen.push_back(w);
        // What was nobody's may matter now that something else is different: it's tried again each time
        if (std::find(nobodys.begin(), nobodys.end(), w.at ^ of) != nobodys.end() && std::none_of(doubtful.begin(), doubtful.end(), [&](const Doubt &d) { return d.at == w.at; })) doubtful.push_back({w.at, w.was, w.was, false});
    }
    const bool uses = floats;
    const auto passes = [&](u32 spoilt) {
        std::vector<u32> had;
        memcpy((void *)&c, here, PART);
        if (spoilt) {
            spoil(c, was, here);
            for (const Doubt &d : doubtful) {
                const u32 v = be32(c.mem + d.at);
                had.push_back(v);
                if (spoilt == 1) put32(c.mem + d.at, v ^ 0x5A5A5A5A);
                else if (d.fresh) put32(c.mem + d.at, spoilt == 2 ? v == d.a ? d.b : d.a : spoilt == 3 ? 0 : ~0u);
            }
        }
        clear(), c.now += more;
        // Twice, at the same time: back to the same, and then to just the same. (Each may go its way, as a division does by its digits)
        bool good = true;
        for (u32 k = 0; k < 2 && good; k++) {
            bool back = false;
            c.cycles = ((const Cpu *)here)->cycles;
            for (u32 n = 0; n < 2 * now.size() && good && !back; n++) good = step(s), back = c.pc == u32(now[0] >> 32) && same(c, was, true, uses);
            good = back && as_it_was(c), c.cycles = 0, memcpy(after[k], (void *)&c, PART);
        }
        c.now -= more, good &= floats == uses, floats = uses;  // (another way, with floating point in it, is another round)
        for (const Word &w : words) {
            if (w.how & WRITTEN) put32(c.mem + w.at, w.was);
            if (w.how & READ && !spoilt) seen.push_back(w);
        }
        if (spoilt) for (u32 k = 0; k < had.size(); k++) put32(c.mem + doubtful[k].at, had[k]);
        return good && !memcmp(after[0], after[1], PART);
    };
    // With them spoilt; and those not tried before also as they were at the other time, as nothing and as all: a count to be waited for goes on
    // being one with nearly any other number in it
    const auto all = [&] { return passes(1) && (std::none_of(doubtful.begin(), doubtful.end(), [](const Doubt &d) { return d.fresh; }) || (passes(2) && passes(3) && passes(4))); };
    bool good = passes(0);
    if (good && !(good = all()) && !doubtful.empty()) {  // some of them do matter: one by one, and then the rest together
        const std::vector<Doubt> each = std::exchange(doubtful, {});
        const auto matters = [&](const Doubt &d) { matter.push_back(d.at ^ of), std::erase(nobodys, d.at ^ of); };
        if ((good = passes(1))) {
            std::vector<Doubt> rest;
            for (const Doubt &d : each) if (doubtful = {d}; each.size() > 1 && all()) rest.push_back(d); else matters(d);
            if (doubtful = rest; !rest.empty() && !all()) for (const Doubt &d : std::exchange(doubtful, {})) matters(d);
        }
    }
    if (good) for (const Doubt &d : doubtful) if (d.fresh) nobodys.push_back(d.at ^ of);
    doubtful.clear();
    c.read = read_seen, c.write = write_seen, g_asked = false;
    memcpy((void *)&c, here, PART);
    if (good) until = s.time() + more;
    ahead = good ? std::min(2 * ahead, 512u) : std::max(ahead / 4, 4u);
    return good;
}

// c is back where the round began, which asks how the list goes. Whether it's the same to it if the chip has taken it all: a program that looks now and then
// whether the chip has stopped for good, with all the time that the others leave, would wait for each drawing if it weren't
bool Still::either_way(System &s, const u8 *was) {
    Cpu &c = s.cpu;
    static u8 here[PART];
    memcpy(here, (void *)&c, PART);
    const u32 from = c.pc;
    const bool uses = floats, asks = clock;
    std::vector<Word> had = words, more;  // more: what it's asked of the memory then, which is of the round too: it may go on when that changes
    bool good = true;
    c.read = read_none, c.write = write_none;
    // What it leaves written then must be the round's own things, or nobody's: below the stack
    const auto its = [&](u32 at) { return (c.gpr[1] & PHYS) > at && (c.gpr[1] & PHYS) - at < 0x1000 || std::any_of(had.begin(), had.end(), [&](const Word &w) { return w.at == at && w.how & WRITTEN; }); };
    for (u32 k = 0; k < 2 && good; k++) {  // told the other thing; and then, with what it made of that, the one it was told
        clear(), g_list_says = g_list ^ (k ? 0 : TAKEN);
        bool back = false;
        for (u32 n = 0; n < 2 * now.size() && good && !back; n++) good = step(s), back = c.pc == from && same(c, was, !k, uses);
        good = good && back && as_it_was(c) && floats == uses && clock == asks;
        for (const Word &w : words) {
            if (w.how & WRITTEN) good = good && (be32(c.mem + w.at) == w.was || its(w.at)), put32(c.mem + w.at, w.was);
            if (w.how & READ) more.push_back({w.at, w.was, READ});
        }
    }
    g_list_says = AS_IS, g_asked = false, floats = uses, clock = asks, c.read = read_seen, c.write = write_seen;
    memcpy((void *)&c, here, PART);
    if (good) had.insert(had.end(), more.begin(), more.end()), seen.insert(seen.end(), more.begin(), more.end());
    words = std::move(had);
    return good;
}

bool Still::round(System &s, u32 most) {
    Cpu &c = s.cpu;
    static u8 was[PART];
    u32 from = 0, next = 64;
    const auto begin = [&] { memcpy(was, (void *)&c, PART), from = c.pc, clear(), now.clear(), clock = floats = g_lists = false; };
    bool busy = false;  // it waits for the chip to take the list, which takes the time it takes
    const auto back = [&] {
        if (!(c.pc == from && same(c, was, clock, floats) && as_it_was(c) && (!clock || later(s, was)))) return false;
        list = !g_lists ? NO_LIST : either_way(s, was) ? EITHER : ALL;
        busy = list == ALL && !(g_list & TAKEN), status = g_list & (list == EITHER ? ~TAKEN : ~0u);
        return !busy;
    };
    begin();
    g_asked = false, g_read = c.read, g_write = c.write, c.read = read_seen, c.write = write_seen;
    bool found = false, look = true, looked = false;
    for (steps = 0; steps < most && c.cycles > 0 && !found && !busy; steps++) {
        // (what it comes from may have left something that no round leaves, though nothing reads it: from further on, then)
        // One that looks at the clock begins there: all it made of what the clock said before is done with
        const u32 w = be32(c.mem + code_place(c.pc));
        if (w >> 26 == 31 && (w >> 1 & 0x3FF) == 371 && look) begin(), look = false, looked = true;
        else if (steps == next) next *= 2, looked ? void(look = true) : begin();
        now.push_back(spot(c));
        if (!step(s)) break;
        found = back();
    }
    c.read = g_read, c.write = g_write;
    return found;
}

static bool still_so(System &s, const Still::Round &r) {
    return s.time() < r.until && (!r.list || s.list_status(r.list == Still::ALL) == r.status) && std::all_of(r.seen.begin(), r.seen.end(), [&](const Still::Word &w) { return says(s.cpu, w.at) == w.was; });
}

void Still::happened(System &s) {
    if (!holds) return;
    let_go(s.code);
    if (!s.reference) {
        comes = holds->pc;
        if (u32 *const page = s.code.pages[(comes & PHYS) >> 12]; page != s.code.none) had = std::exchange(page[comes >> 2 & 1023], 0);
    }
    holds = nullptr;
}
void Still::let_go(Code &k) {
    if (u32 *const page = comes && had ? k.pages[(comes & PHYS) >> 12] : k.none; page != k.none && !page[comes >> 2 & 1023]) page[comes >> 2 & 1023] = had;
    comes = had = 0;
}
bool Still::comes_back(System &s) {
    Cpu &c = s.cpu;
    if (!comes || c.pc != comes) return false;
    let_go(s.code);
    if (!c.irq) for (Round &r : last) if (r.pc == c.pc && s.time() < r.until && same(c, r.start.data(), r.clock, r.floats) && still_so(s, r)) return holds = &r, r.used = s.time(), g_spent.held++, g_spent.saved += c.cycles, true;
    return false;
}

bool Still::waits(System &s) {
    if (holds && still_so(s, *holds)) return g_spent.held++, g_spent.saved += s.cpu.cycles, true;
    holds = nullptr;
    Cpu &c = s.cpu;
    const u64 at = spot(c);
    const auto it = std::lower_bound(places.begin(), places.end(), at, [](const Place &p, u64 v) { return p.spot < v; });
    const u32 known = it != places.end() && it->spot == at ? it->length : 0;
    if (s.time() < (known > 200 ? std::max(next_long, next_try) : known ? next_try : next_look)) return false;
    if (!known) next_look = s.time() + s.hz() / 15;
    const u64 t0 = ticks_now();
    const bool found = look(s, known);
    g_spent.waits += ticks_now() - t0, g_spent.tried++;
    if (found) g_spent.saved += s.cpu.cycles;
    return found;
}

bool Still::look(System &s, u32 known) {
    Cpu &c = s.cpu;
    // One of the last ones, maybe, after an interrupt: is it at some place of it? To its start, then
    u32 most = 0;
    if (known) for (const Round &r : last) if (s.time() < r.until && std::binary_search(r.places.begin(), r.places.end(), spot(c))) most = std::max(most, r.length + r.length / 4 + 2);
    if (most) {
        Round *at = nullptr;
        g_asked = false, g_read = c.read, g_write = c.write, c.read = read_seen, c.write = write_seen, clear();
        for (steps = 0; steps < most && c.cycles > 0; steps++) {
            for (Round &r : last) if (c.pc == r.pc && s.time() < r.until && same(c, r.start.data(), r.clock, r.floats)) {
                if (still_so(s, r)) { at = &r; break; }
                if (!at || r.used > at->used) at = &r;
            }
            if (at || !step(s)) break;
        }
        c.read = g_read, c.write = g_write;
        if (at && still_so(s, *at)) return holds = at, at->used = s.time(), true;
        if (at && at->clock) for (const Word &w : at->seen) {  // something it reads changed: maybe nobody looks at it
            const u32 p = w.at ^ place(c), v = says(c, w.at);
            if (v != w.was && is_memory(w.at) && doubtful.size() < 8 && std::find(matter.begin(), matter.end(), p) == matter.end()) std::erase_if(doubtful, [&](const Doubt &d) { return d.at == w.at; }), doubtful.push_back({w.at, w.was, v, true});
        }
    }
    most = known ? 4 * known + 64 : 4000;
    if (round(s, most)) {
        longer = 0;
        if (!known) {
            rounds++;
            for (u64 p : now) places.push_back({p, (u32)now.size()});
            std::sort(places.begin(), places.end(), [](const Place &a, const Place &b) { return a.spot != b.spot ? a.spot < b.spot : a.length < b.length; });
            places.erase(std::unique(places.begin(), places.end(), [](const Place &a, const Place &b) { return a.spot == b.spot; }), places.end());
            LOG("[still] it waits at %08x, going round %zu instructions\n", c.pc, now.size());
        }
        if (list == NO_LIST) status = 0;
        if (!clock) until = ~0ull, seen = words, std::erase_if(seen, [](const Word &w) { return !(w.how & READ); });
        std::sort(seen.begin(), seen.end(), [](const Word &a, const Word &b) { return a.at < b.at; });
        seen.erase(std::unique(seen.begin(), seen.end(), [](const Word &a, const Word &b) { return a.at == b.at; }), seen.end());
        if (const u32 of = place(c); clock) std::erase_if(seen, [&](const Word &w) { return std::find(nobodys.begin(), nobodys.end(), w.at ^ of) != nobodys.end(); });
        if (matter.size() + nobodys.size() > 200) matter.clear(), nobodys.clear();
        // (in the place of the same one, or of one that's over, or of the one used last the longest ago)
        Round *to = &last[0];
        const auto age = [&](const Round &r) { return s.time() < r.until ? r.used : 0; };
        for (Round &r : last) if (age(r) < age(*to)) to = &r;
        const auto equal = [](const std::vector<Word> &a, const std::vector<Word> &b) { return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Word &x, const Word &y) { return x.at == y.at && x.was == y.was; }); };
        for (Round &r : last) if (r.pc == c.pc && !r.start.empty() && same(c, r.start.data(), clock, floats) && r.list == list && r.status == status && equal(r.seen, seen)) to = &r;
        *to = {c.pc, (u32)now.size(), until, s.time(), clock, floats, list, status, {(const u8 *)&c, (const u8 *)&c + PART}, seen, now};
        std::sort(to->places.begin(), to->places.end());
        return holds = to, true;
    }
    if (steps >= most) next_try = s.time() + s.hz() / 500;  // (its routines, called by something else)
    // (much the same goes for what a long one does: a game's own round, whole, with nothing to do while it loaded. Then it has)
    if (known > 200 && steps >= most) longer = std::clamp<u64>(2 * longer, s.hz() / 500, s.hz() / 2), next_long = s.time() + longer;
    if (!s.reference) for (u32 n = 0; n < 4000 && !code_at(s.code, c.pc); n++) {  // (as far as its translation can take it from)
        const u32 w = be32(c.mem + code_place(c.pc));
        if (!(c.msr & MSR_FP) && needs_fp(w)) { s.exception(0x800); break; }
        c.cycles--, ppc_step(c, w);
    }
    return false;
}
