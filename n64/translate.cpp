#include "translate.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>
#include <utility>

#include "machine.h"

namespace n64 {

static constexpr u32 PAGES = 1 << 20;

Code::Code(Machine &m_) : m(m_) {
    code_memory(rw, rx, cap);
    none = (u32 *)calloc(1024, 4);
    for (auto &t : tables) { t = (u32 **)malloc(PAGES * sizeof(u32 *)); for (u32 k = 0; k < PAGES; k++) t[k] = none; }
    times.assign(RAM >> 12, 0), who.assign(RAM >> 12, 0);
    fixed(), m.cpu.code = rx, m.cpu.pages = tables[0], m.cpu.rare = n64::rare, m.cpu.read = slow_read, m.cpu.write = slow_write;
}
Code::~Code() {
    for (auto &t : tables) { for (u32 k = 0; k < PAGES; k++) if (t[k] != none) free(t[k]); free(t); }
    for (auto &t : aside) for (auto &[page, at] : t) free(at);
    free(none);
}
void Code::clear() {
    units.clear(), by_door.clear(), by_page.clear(), waiting.clear();
    for (auto &t : tables) for (u32 k = 0; k < PAGES; k++) if (t[k] != none) free(t[k]), t[k] = none;
    for (auto &t : aside) { for (auto &[page, at] : t) free(at); t.clear(); }
    for (auto &t : here) t.clear();
    size = 0, full = false, era++, fixed();
}
u32 Code::at(u32 pc) const { return tables[m.cpu.status >> 26 & 1][pc >> 12][pc >> 2 & 1023]; }

// ---- what's in the tables
void Code::put_on(Unit &u) {
    u.on = true;
    for (const Door &d : u.doors) {
        u32 *&page = tables[u.fr][d.pc >> 12];
        if (page == none) page = (u32 *)calloc(1024, 4);
        u32 &to = page[d.pc >> 2 & 1023];
        if (to) continue;  // (another one came there first)
        to = d.host;
        if (const auto w = waiting.find(d.pc); w != waiting.end()) for (const In &i : w->second) if (i.of->on && i.of->fr == u.fr) patch(i.of->links[i.link].site, d.host);
    }
    for (const Link &l : u.links) if (const u32 to = tables[u.fr][l.to >> 12][l.to >> 2 & 1023]) patch(l.site, to);
}
void Code::take_off(Unit &u) {
    u.on = false;
    for (const Door &d : u.doors) {
        u32 *const page = tables[u.fr][d.pc >> 12];
        if (page == none || page[d.pc >> 2 & 1023] != d.host) continue;
        page[d.pc >> 2 & 1023] = 0;
        if (const auto w = waiting.find(d.pc); w != waiting.end()) for (const In &i : w->second) patch(i.of->links[i.link].site, i.of->links[i.link].stub);
    }
}
bool Code::still(const Unit &u) {
    for (const Unit::Run &r : u.runs) {
        u32 p;
        if (!physical(m.cpu, u.pcs[r.k], false, p, true)) return false;
        const u8 *const now = p < RAM ? m.ram + p : p - 0x04000000 < 0x2000 ? m.sp_mem + (p & 0x1FFF) : nullptr;
        if (!now || memcmp(now, &u.words[r.k], 4 * r.n)) return false;
    }
    return true;
}
void Code::come_back(u32 kind, u32 page, bool look) {
    const auto a = aside[kind].find(page);
    if (a == aside[kind].end()) return;
    u32 *&now = tables[kind][page];
    if (now != none) free(now);
    now = a->second, aside[kind].erase(a), came_back++;
    if (look) for (Unit *u : by_page[page]) if (u->on && u->fr == kind && !still(*u)) take_off(*u);
}
bool Code::enter_page(u32 kind, u32 pc) {
    u32 p;
    if (!physical(m.cpu, pc, false, p, true)) return false;
    // (what was there is taken as it was if it's the same memory, and nobody said that it changed. A program with more pages than the processor's table has
    // places for brings them back hundreds of times in each picture)
    const u32 page = pc >> 12, now = p < RAM ? times[p >> 12] : 0;
    Here &h = here[kind][page];
    const bool same = p < RAM && h.at == p >> 12 && h.times == now && h.all == all_times;
    come_back(kind, page, !same), h = {p >> 12, now, all_times};
    if (p < RAM) who[p >> 12] = page;
    return true;
}
void Code::suspend(u32 page) {
    for (u32 k = 0; k < 2; k++) come_back(k, page, false);
    const auto p = by_page.find(page);
    if (p == by_page.end()) return;
    for (Unit *u : p->second) if (u->on) take_off(*u);
}
void Code::suspend_all() {
    all_times++;
    for (u32 k = 0; k < 2; k++) while (!aside[k].empty()) come_back(k, aside[k].begin()->first, false);
    for (auto &u : units) if (u->on) take_off(*u);
}
void Code::stale(u32 a, u32 n) {
    // (nobody goes straight into a page that comes and goes: it's enough to put it aside, and it's looked at when it's gone into)
    for (u32 p = a >> 12; p <= (a + n - 1) >> 12; p++) {
        u32 is;
        if (!physical(m.cpu, p << 12, false, is, true)) all_times++;
        else if (is < RAM) {
            times[is >> 12]++;
            if (const u32 v = std::exchange(who[is >> 12], 0)) put_aside(v);
        }
        if (is_fixed(p << 12)) suspend(p); else put_aside(p);
    }
}
void Code::memory_changed(u32 at_, u32 n) { stale(0x80000000 + at_, n), stale(0xA0000000 + at_, n); }

// ---- a new one: what can be reached from there without calling anybody
static constexpr u32 MOST = 5000;
Code::Unit *Code::create(u32 entry) {
    std::set<u32> heads{entry}, seen;
    std::vector<u32> todo{entry};
    std::unordered_map<u32, u32> words;
    const u32 page0 = entry >> 12;
    const auto word = [&](u32 pc, u32 &w) {
        if (const auto f = words.find(pc); f != words.end()) return w = f->second, true;
        u32 p;
        if (!is_fixed(entry) && pc >> 12 != page0) return false;  // (pages that are somewhere else each: one at a time)
        if (!physical(m.cpu, pc, false, p, true)) return false;
        if (p < RAM) w = be32(m.ram + p);
        else if (p - 0x04000000 < 0x2000) w = be32(m.sp_mem + (p & 0x1FFF));
        else return false;
        return words[pc] = w, true;
    };
    std::map<u32, u32> ends;  // of each head's: where it stops (the address after its last instruction), known after all are
    while (!todo.empty() && words.size() < MOST) {
        u32 pc = todo.back(), w, slot;
        todo.pop_back();
        while (words.size() < MOST && seen.insert(pc).second && word(pc, w)) {
            if (is_eret(w) || stops(w)) break;
            if (!is_branch(w)) { pc += 4; continue; }
            if (!word(pc + 4, slot)) break;
            const u32 op = w >> 26, near = pc + 4 + ((u32)(s16)w << 2);
            if (op == 0 || op == 2 || op == 3) {
                // (one that goes on right where it was after a call comes back to a place of ours; a jump stays, if it isn't far)
                if (op == 3 || (op == 0 && (w & 63) == 9)) heads.insert(pc + 8), todo.push_back(pc + 8);
                if (op == 2) { const u32 to = ((pc + 4) & 0xF0000000) | (w & 0x03FFFFFF) << 2; if (to - entry < 0x4000 || entry - to < 0x1000) heads.insert(to), todo.push_back(to); }
                break;
            }
            const u32 rs = w >> 21 & 31, rt = w >> 16 & 31;
            heads.insert(near), todo.push_back(near);
            if ((op == 4 && rs == rt) || (op == 1 && !rs && rt == 1)) break;  // (it always goes)
            heads.insert(pc + 8), pc += 8;
        }
    }
    // the blocks: from each head to a branch, or to the next head
    std::vector<Block> blocks;
    for (const u32 h : heads) {
        u32 pc = h, n = 0, w;
        for (;; pc += 4) {
            if ((pc != h && heads.count(pc)) || n >= 200) break;
            const auto f = words.find(pc);
            if (f == words.end()) break;
            w = f->second;
            if (is_branch(w)) { if (words.count(pc + 4)) n += 2; break; }
            n++;
            if (is_eret(w) || stops(w)) break;
        }
        if (n) blocks.push_back({h, n});
    }
    if (blocks.empty()) return nullptr;
    if (size + words.size() * 96 + 65536 > cap) { LOG("[n64] the code's memory is full: it's made again\n"); clear(); }
    auto u = std::make_unique<Unit>();
    u->fr = m.cpu.status & ST_FR;
    for (const auto &[pc, w] : std::map<u32, u32>(words.begin(), words.end())) {
        if (const u32 k = u->pcs.size(); !k || pc != u->pcs.back() + 4 || !(pc & 0xFFF)) u->runs.push_back({k, 0});
        u->pcs.push_back(pc), u->words.push_back(0), put32((u8 *)&u->words.back(), w), u->runs.back().n++;
    }
    if (!make(*u, blocks, words)) return nullptr;
    Unit *const r = u.get();
    units.push_back(std::move(u)), made++, words_made += r->words.size();
    u32 last = ~0u;
    for (const u32 pc : r->pcs) if (pc >> 12 != last) by_page[last = pc >> 12].push_back(r);
    for (const Door &d : r->doors) by_door[d.pc].push_back(r);
    for (u32 k = 0; k < r->links.size(); k++) waiting[r->links[k].to].push_back({r, k});
    return r;
}
bool Code::ready(u32 pc) {
    if (at(pc)) return true;
    const bool fr = m.cpu.status & ST_FR;
    if (!is_fixed(pc)) { if (!enter_page(fr, pc)) return false; if (at(pc)) return true; }
    if (const auto d = by_door.find(pc); d != by_door.end()) for (Unit *u : d->second) if (!u->on && u->fr == fr && still(*u)) return put_on(*u), true;
    Unit *const u = create(pc);
    if (!u) return false;
    return put_on(*u), at(pc) != 0;
}

void run(Machine &m) {
    Cpu &c = m.cpu;
    Code &k = *m.code;
    while (c.cycles > 0 && !c.idle) {
        if (k.full) k.clear();
        if (!(c.pc & 3) && k.ready(c.pc)) c.pages = k.tables[c.status >> 26 & 1], ((void (*)(Cpu *))(k.rx + k.enter))(&c);
        else step(c);  // (there's no code there: it's an exception)
        c.left = 0;
    }
}

// What the program says of its caches: only the one of instructions matters, as everybody sees the same memory
void sys_cache(Cpu &c, u32 op, u32 a) {
    Machine &m = machine_of(c);
    if (op == 0x10) m.code->stale(a & ~31u, 32);
    else if ((op == 0 || op == 8) && !(a & 0x3FE0)) m.code->suspend_all();  // (by its place in the cache: all of it, one after the other)
}
void Code::put_aside(u32 p) {
    for (u32 k = 0; k < 2; k++) {
        if (tables[k][p] == none) continue;
        if (u32 *&to = aside[k][p]; to) free(tables[k][p]);  // (it can't be)
        else to = tables[k][p];
        tables[k][p] = none;
    }
}
void Code::unmapped(u32 a, u32 n) {
    moved++;
    for (u32 p = a >> 12; p < (a >> 12) + (n >> 12); p++) if (!is_fixed(p << 12)) put_aside(p);
}
void sys_unmapped(Cpu &c, u32 a, u32 n) { machine_of(c).code->unmapped(a, n); }

}  // namespace n64
