// A Wii U program (.rpx): an ELF whose sections are packed with zlib, each with its place in memory, and lists of what it takes from the system's
// libraries by name. Those are ours: each function used gets a place in the program's memory with an instruction that no processor has.
#include <algorithm>
#include <atomic>
#include <deque>
#include <map>
#include <set>
#include <unordered_map>

#include "cafe.h"
#include "inflate.h"

Library *g_libraries;
Cafe g_cafe;
bool g_trace, g_count_calls;

namespace {
struct Stub { Stub(void (*f)(Cpu &), const char *n) : fn(f), name(n) {} void (*fn)(Cpu &); std::string name; bool told = false, alone = false, floats = true; std::atomic<u32> times{0}; };
std::deque<Stub> stubs;
std::unordered_map<std::string, u32> places;
u32 stubs_at, stubs_end, stubs_next;

// One that isn't written: it says so once, and answers 0
u32 g_called;
void missing(Cpu &c) {
    Stub &s = stubs[g_called];
    if (!s.told) LOG("[missing] %s(%x, %x, %x, %x) from %08x\n", s.name.c_str(), c.gpr[3], c.gpr[4], c.gpr[5], c.gpr[6], c.lr), s.told = true;
    c.gpr[3] = 0;
}
bool same_library(std::string a, std::string b) {
    const auto bare = [](std::string &s) { if (s.size() > 4 && !s.compare(s.size() - 4, 4, ".rpl")) s.resize(s.size() - 4); };
    return bare(a), bare(b), a == b;
}
const Export *find(const std::string &lib, const std::string &name) {
    for (const Library *l = g_libraries; l; l = l->next) if (same_library(l->name, lib)) for (u32 k = 0; k < l->count; k++) if (name == l->list[k].name) return &l->list[k];
    return nullptr;
}
}  // namespace

u32 code_room(u32 words) {  // where the program's functions are, after its own
    if (stubs_next + 4 * words > stubs_end) { LOG("[program] no room for more of the system's functions\n"); return stubs_at; }
    return std::exchange(stubs_next, stubs_next + 4 * words);
}
u32 stub_of(void (*fn)(Cpu &), const char *name) {
    const std::string key = std::string("\1") + name;
    if (const auto f = places.find(key); f != places.end()) return f->second;
    const u32 to = code_room(2);
    *at<b32>(to) = 1u << 26 | (u32)stubs.size(), *at<b32>(to + 4) = 0x4E800020;
    stubs.emplace_back(fn, name);
    // (those that touch nothing of the system's go without its lock)
    static const std::set<std::string> alone{"memcpy", "memset", "memmove", "OSBlockMove", "OSBlockSet", "OSGetTime", "OSGetSystemTime", "OSGetTick", "OSGetSystemTick", "OSCompareAndSwapAtomic",
        "OSCompareAndSwapAtomicEx", "OSSwapAtomic", "OSAddAtomic", "OSAndAtomic", "OSOrAtomic", "OSXorAtomic", "OSGetAtomic64", "OSSetAtomic64", "OSAddAtomic64", "OSCompareAndSwapAtomic64",
        "OSGetCoreId", "OSGetCurrentThread", "DCFlushRange", "DCFlushRangeNoSync", "DCStoreRange", "DCStoreRangeNoSync", "DCInvalidateRange", "DCTouchRange", "DCZeroRange", "OSMemoryBarrier",
        "OSCoherencyBarrier", "OSIsAddressRangeDCValid"};
    // (and the graphics library's, that only write packets, but for these, which look at what's been shown, wait, or begin things)
    static const std::set<std::string> with_it{"GX2Init", "GX2Shutdown", "GX2Flush", "GX2DrawDone", "GX2WaitTimeStamp", "GX2SwapScanBuffers", "GX2WaitForVsync", "GX2WaitForFlip", "GX2GetSwapStatus",
        "GX2SetEventCallback", "GX2GetEventCallback"};
    Stub &s = stubs.back();
    const std::string bare = s.name.substr(s.name.find('/') + 1);
    s.alone = fn != missing && (alone.contains(bare) || (s.name.starts_with("gx2/") && !with_it.contains(bare)));
    return places[key] = to;
}
u32 import_of(const std::string &lib, const std::string &name, bool data) {
    const std::string key = lib + "/" + name;
    if (const auto f = places.find(key); f != places.end()) return f->second;
    const Export *x = find(lib, name);
    if (data) {
        const u32 to = system_alloc(x && x->size ? x->size : 0x100);
        if (x && x->data) x->data(to);
        else if (!x) LOG("[missing] data: %s\n", key.c_str());
        return places[key] = to;
    }
    static const bool list = getenv("LACKS");
    if (list && !x) LOG("[lacks] %s\n", key.c_str());
    const u32 to = stub_of(x ? x->fn : missing, key.c_str());
    stubs[*at<b32>(to) & 0x3FFFFFF].floats = !x || x->floats;
    return places[key] = to;
}
const char *stub_name(u32 pc) {
    if (pc < stubs_at || pc >= stubs_next) return nullptr;
    const u32 w = *at<b32>(pc);
    return w >> 26 == 1 ? stubs[w & 0x3FFFFFF].name.c_str() : nullptr;
}

// (a processor's state is the first thing in its thread)
static_assert(offsetof(Thread, cpu) == 0);
void go_to(Cpu &c, u32 pc) { c.pc = pc, ((Thread &)c).moved = true; }
bool putting_off(const Cpu &c) { return ((const Thread &)c).again; }
u32 g_last_call;
static std::string callers(const Cpu &c) {  // who called who did, by the stack
    std::string s;
    char a[16];
    u32 p = c.gpr[1];
    for (u32 k = 0; k < 6 && p > 0x10000000 && !(p & 3); k++) if (p = *at<b32>(p); p > 0x10000000 && !(p & 3)) snprintf(a, sizeof a, " %x", (u32)*at<b32>(p + 4)), s += a;
    return s;
}
void sys_hle(Cpu &c, u32 which) {
    Thread &t = (Thread &)c;
    if (g_count_calls) stubs[which].times.fetch_add(1, std::memory_order_relaxed);
    static const std::pair<u32, u32> asked = [] { u32 a = 0, b = 0; if (const char *v = getenv("CALLED_FROM")) sscanf(v, "%x-%x", &a, &b); return std::pair{a, b}; }();
    static const u32 when = getenv("CALLED_AT") ? atoi(getenv("CALLED_AT")) : 0;  // (a field, or always)
    static const char *const named = getenv("CALLED");  // (or by a piece of their names)
    if (named ? strstr(stubs[which].name.c_str(), named) != nullptr : c.lr - asked.first < asked.second - asked.first && (!when || g_cafe.fields == when)) LOG("[call] %s(%x, %x, %x, %x, %x, %x, %x) from %08x%s, field %llu\n", stubs[which].name.c_str(), c.gpr[3], c.gpr[4], c.gpr[5], c.gpr[6], c.gpr[7], c.gpr[8], c.gpr[9], c.lr, callers(c).c_str(), (unsigned long long)g_cafe.fields);
    if (stubs[which].alone) return stubs[which].fn(c), c.pc = c.lr, void();
    plat_lock();
    g_now = &t, g_called = which, g_last_call = which;
    static const bool trace0 = getenv("CALLS");  // (its value: said by the program before they're told, or nothing)
    const bool trace = trace0 && g_trace;
    if (trace && !stubs[which].told) LOG("[call] %s(%x, %x, %x, %x, %x) from %08x\n", stubs[which].name.c_str(), c.gpr[3], c.gpr[4], c.gpr[5], c.gpr[6], c.gpr[7], c.lr);
    stubs[which].fn(c);
    if (!std::exchange(t.again, false) && !std::exchange(t.moved, false)) c.pc = c.lr;
    g_now = nullptr, plat_unlock();
}

void tell_calls(double pictures) {  // the most called since the last time
    std::vector<std::pair<u32, const char *>> v;
    for (Stub &s : stubs) if (const u32 n = s.times.exchange(0)) v.push_back({n, s.name.c_str()});
    std::sort(v.rbegin(), v.rend());
    for (size_t k = 0; k < std::min<size_t>(v.size(), 40); k++) LOG("[calls] %8.1f a picture: %s\n", v[k].first / pictures, v[k].second);
}

static void *direct(u32 w, bool &floats) {
    static const bool never = getenv("NO_DIRECT");
    if (never || g_count_calls || (w & 0x3FFFFFF) >= stubs.size()) return nullptr;
    const Stub &s = stubs[w & 0x3FFFFFF];
    return floats = s.floats, s.alone ? (void *)s.fn : nullptr;
}

// WATCH=02345678,...: each time the program goes through one of those places it's said, with a function's arguments and the text they may hold
std::unordered_map<u32, std::pair<u32, u32>> g_watched;
void watch(Cpu &c) {
    const auto [where, was] = g_watched[g_called];
    std::string s;
    for (u32 k = 3; k < 9; k++) {
        char a[24];
        snprintf(a, sizeof a, "%s%x", k > 3 ? ", " : "", c.gpr[k]), s += a;
        const u32 v = c.gpr[k];
        if (v < 0x10000000 || v >= 0x50000000) continue;
        const u8 *const p = at<u8>(v);
        u32 n = 0;
        while (n < 48 && p[n] >= 32 && p[n] < 127) n++;
        if (n > 3 && !p[n]) s += " \"" + std::string((const char *)p, n) + "\"";
    }
    LOG("[watch] %08x(%s) from %08x, field %llu\n", where, s.c_str(), c.lr, (unsigned long long)g_cafe.fields);
    c.pc = where, ppc_step(c, was), go_to(c, where + 4);
}
void watch_all() {
    if (const char *v = getenv("WATCH")) while (*v) {
        char *end;
        const u32 where = strtoul(v, &end, 16);
        g_watched[stubs.size()] = {where, *at<b32>(where)}, *at<b32>(where) = 1u << 26 | (u32)stubs.size(), stubs.emplace_back(watch, "watch");
        v = *end ? end + 1 : end;
    }
}

bool load_program(const std::vector<u8> &f, std::string &why) {
    g_code_direct = direct;
    struct Section { u32 name, type, flags, addr, off, size, link, info, align, each; std::vector<u8> bytes; };
    if (f.size() < 52 || be32(&f[0]) != 0x7F454C46 || be16(&f[7]) != 0xCAFE) return why = "It isn't a Wii U program.", false;
    const u32 at0 = be32(&f[32]), count = be16(&f[48]), names = be16(&f[50]);
    if ((u64)at0 + 40 * count > f.size() || names >= count) return why = "The program is damaged.", false;
    std::vector<Section> s(count);
    for (u32 k = 0; k < count; k++) {
        const u8 *p = &f[at0 + 40 * k];
        Section &x = s[k];
        u32 *const to[10] = {&x.name, &x.type, &x.flags, &x.addr, &x.off, &x.size, &x.link, &x.info, &x.align, &x.each};
        for (u32 j = 0; j < 10; j++) *to[j] = be32(p + 4 * j);
        if (x.type == 8 || !x.off) continue;
        if ((u64)x.off + x.size > f.size()) return why = "The program is damaged.", false;
        if (x.flags & 0x08000000) {
            x.bytes.resize(be32(&f[x.off]));
            if (!inflate_zlib(&f[x.off + 4], x.size - 4, x.bytes.data(), x.bytes.size())) return why = "The program is damaged.", false;
            x.size = (u32)x.bytes.size();
        } else x.bytes.assign(f.begin() + x.off, f.begin() + x.off + x.size);
    }
    const auto name = [&](const Section &x) { return x.name < s[names].size ? std::string((const char *)&s[names].bytes[x.name]) : std::string(); };
    u32 code_end = CODE_BASE, data_end = DATA_BASE;
    for (const Section &x : s) if (x.flags & 2 && (x.type == 1 || x.type == 8)) {
        if (x.addr >= CODE_BASE && x.addr < DATA_BASE) code_end = std::max(code_end, x.addr + x.size);
        else if (x.addr >= DATA_BASE && x.addr + (u64)x.size < MEM2_END) data_end = std::max(data_end, x.addr + x.size);
        else return why = "The program has a part where there can be none.", false;
        if (!x.bytes.empty()) memcpy(g_mem + x.addr, x.bytes.data(), x.size);
        else memset(g_mem + x.addr, 0, x.size);
    }
    stubs_at = stubs_next = (code_end + 0xFFF) & ~0xFFFu, stubs_end = stubs_at + 0x10000;
    g_cafe.data_end = (data_end + 0xFFF) & ~0xFFFu;
    for (const Section &x : s) if (x.type == 0x80000004 && x.size >= 0x60) {
        g_cafe.sda = be32(&x.bytes[0x24]), g_cafe.sda2 = be32(&x.bytes[0x28]), g_cafe.stack = std::max<u32>(be32(&x.bytes[0x2C]), 0x10000);
    }
    g_cafe.entry = be32(&f[24]);
    // (what it gives to others: only the system asks, for one name)
    g_cafe.before = 0;
    for (const Section &x : s) if (x.type == 0x80000001 && x.size >= 8) for (u32 k = 0, n = std::min(be32(&x.bytes[0]), (x.size - 8) / 8); k < n; k++) {
        const u32 to = be32(&x.bytes[8 + 8 * k]), called = be32(&x.bytes[12 + 8 * k]) & 0x7FFFFFFF;
        const std::string is = called < x.size ? std::string((const char *)&x.bytes[called], strnlen((const char *)&x.bytes[called], x.size - called)) : "";
        LOG("[program] gives %s at %08x\n", is.c_str(), to);
        if (is == "__preinit_user" && to >= CODE_BASE && to < code_end) g_cafe.before = to;
    }
    // our own memory comes after its data
    extern void system_memory(u32 from, u32 size);
    system_memory(SHARED_BASE + 0x800000, 0x800000);  // (not of the program's: it counts on having it all)

    u32 imports = 0, done = 0;
    for (const Section &x : s) {
        if (x.type != 4 || x.link >= count || x.info >= count || !(s[x.info].flags & 2) || s[x.info].type == 0x80000001) continue;
        const Section &symbols = s[x.link], &strings = s[symbols.link], &to = s[x.info];
        std::vector<u32> value(symbols.size / 16, 0);
        std::vector<bool> known(value.size());
        for (u32 r = 0; r + 12 <= x.size; r += 12, done++) {
            const u32 place = be32(&x.bytes[r]), info = be32(&x.bytes[r + 4]), n = info >> 8, type = info & 255;
            const s32 add = be32(&x.bytes[r + 8]);
            if (!type || n >= value.size() || place - to.addr >= to.size) continue;
            if (!known[n]) {
                const u8 *p = &symbols.bytes[16 * n];
                const u32 where = be16(p + 14);
                value[n] = be32(p + 4);
                if (where < count && s[where].type == 0x80000002) {
                    std::string lib = name(s[where]);
                    const bool data = !lib.compare(0, 9, ".dimport_");
                    value[n] = import_of(lib.substr(9), (const char *)&strings.bytes[be32(p)], data), imports++;
                }
                known[n] = true;
            }
            const u32 v = value[n] + add;
            const auto half = [&](u32 h) { *at<b16>(place) = (u16)h; };
            const auto small = [&](u32 base, u32 reg) {  // an address by a register that has what's in the middle of the small data
                *at<b32>(place) = (*at<b32>(place) & ~0x1FFFFFu) | reg << 16 | ((v - base) & 0xFFFF);
            };
            switch (type) {
                case 1: *at<b32>(place) = v; break;
                case 4: half(v); break;
                case 5: half(v >> 16); break;
                case 6: half((v + 0x8000) >> 16); break;
                case 10: {
                    const s32 d = (s32)(v - place);
                    if (!v) break;  // (one that's nowhere: the program looks before it calls it)
                    if (d < -0x2000000 || d >= 0x2000000) return why = "The program is too large.", false;
                    *at<b32>(place) = (*at<b32>(place) & ~0x03FFFFFCu) | (d & 0x03FFFFFC);
                    break;
                }
                case 11: *at<b32>(place) = (*at<b32>(place) & ~0xFFFCu) | ((v - place) & 0xFFFC); break;
                case 68: *at<b32>(place) = 1; break;             // (a thread's own data: ours is the only module)
                case 78: *at<b32>(place) = v; break;
                case 109:
                    if (v - g_cafe.sda + 0x8000 < 0x10000) small(g_cafe.sda, 13);
                    else if (v - g_cafe.sda2 + 0x8000 < 0x10000) small(g_cafe.sda2, 2);
                    else if (v + 0x8000 < 0x10000) small(0, 0);
                    else return why = "The program has an address too far.", false;
                    break;
                case 251: half((v - place + 0x8000) >> 16); break;
                case 252: half((v - place) >> 16); break;
                case 253: half(v - place); break;
                default: LOG("[program] a relocation of kind %u isn't known\n", type);
            }
        }
    }
    watch_all();
    LOG("[program] code to %08x, data to %08x, begins at %08x; %u imports, %u places changed\n", code_end, data_end, g_cafe.entry, imports, done);
    return true;
}

u32 program_calls_end() { return stubs_next; }  // of those there are so far
