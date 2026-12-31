// A Wii U program (.rpx): an ELF whose sections are packed with zlib, each with its place in memory, and lists of what it takes from the system's
// libraries by name. Those are ours: each function used gets a place in the program's memory with an instruction that no processor has.
#include <algorithm>
#include <atomic>
#include <deque>
#include <map>
#include <memory>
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
    // (a constructor gives the place of what it made, and makes the room for it if it's told none)
    if (s.name.find("/__ct__") != std::string::npos) { if (!c.gpr[3]) c.gpr[3] = heap_alloc(0x1000, 8); return; }
    // (one that would answer later never will: it says it couldn't. And there's nobody at the other end of a socket)
    const bool later = s.name.find("Async") != std::string::npos, nn = s.name.find("__Q") != std::string::npos;
    c.gpr[3] = later && nn ? 0xA0B3D200 : later || s.name.starts_with("nsysnet/") ? -1 : 0;
}
const Export *find(const std::string &lib, const std::string &name) {
    for (const Library *l = g_libraries; l; l = l->next) if (lib == l->name) for (u32 k = 0; k < l->count; k++) if (name == l->list[k].name) return &l->list[k];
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

// ---- the program, and the modules some bring beside it (.rpl): each made for the same places, so all but the program itself go somewhere else
namespace {
struct Section { u32 name, type, flags, addr, off, size, link, info, align, each; std::vector<u8> bytes; u32 at = 0; };  // addr: where its file says; at: where it is
struct Module {
    std::string name;  // without what comes after its dot
    std::vector<Section> s;
    u32 names = 0, entry = 0, sda = 0, sda2 = 0, stack = 0;
    std::map<std::string, u32> gives[2];  // what others may take: functions, and data
    std::vector<Module *> needs;
    u32 thread_from = 0, thread_size = 0, thread_there = 0;  // what each thread has a copy of (thread_local): where it is, all of it, and how much of it isn't zeros
    bool begun = false;
    std::string name_of(const Section &x) const { return x.name < s[names].size ? std::string((const char *)&s[names].bytes[x.name]) : std::string(); }
    u32 moved(u32 v) const {  // an address its file says
        for (const Section &x : s) if (x.at && v - x.addr < std::max(x.size, 1u)) return x.at + (v - x.addr);
        for (const Section &x : s) if (x.at && v == x.addr + x.size) return x.at + x.size;  // (an end)
        return v;
    }
};
std::vector<std::unique_ptr<Module>> modules;  // the program is the first
std::string bare(std::string n) {
    n = n.substr(n.find_last_of("/\\") + 1);
    if (n.size() > 4 && (n.ends_with(".rpl") || n.ends_with(".rpx"))) n.resize(n.size() - 4);
    return n;
}
Module *module_of(const std::string &name) {
    for (auto &m : modules) if (m->name == name) return m.get();
    return nullptr;
}

bool read_module(const std::vector<u8> &f, Module &m) {
    if (f.size() < 52 || be32(&f[0]) != 0x7F454C46 || be16(&f[7]) != 0xCAFE) return false;
    const u32 at0 = be32(&f[32]), count = be16(&f[48]);
    m.names = be16(&f[50]), m.entry = be32(&f[24]);
    if ((u64)at0 + 40 * count > f.size() || m.names >= count) return false;
    m.s.resize(count);
    for (u32 k = 0; k < count; k++) {
        const u8 *p = &f[at0 + 40 * k];
        Section &x = m.s[k];
        u32 *const to[10] = {&x.name, &x.type, &x.flags, &x.addr, &x.off, &x.size, &x.link, &x.info, &x.align, &x.each};
        for (u32 j = 0; j < 10; j++) *to[j] = be32(p + 4 * j);
        if (x.type == 8 || !x.off) continue;
        if ((u64)x.off + x.size > f.size()) return false;
        if (x.flags & 0x08000000) {
            x.bytes.resize(be32(&f[x.off]));
            if (!inflate_zlib(&f[x.off + 4], x.size - 4, x.bytes.data(), x.bytes.size())) return false;
            x.size = (u32)x.bytes.size();
        } else x.bytes.assign(f.begin() + x.off, f.begin() + x.off + x.size);
    }
    for (const Section &x : m.s) if (x.type == 0x80000004 && x.size >= 0x60) m.sda = be32(&x.bytes[0x24]), m.sda2 = be32(&x.bytes[0x28]), m.stack = be32(&x.bytes[0x2C]);
    return true;
}
// Its parts go to the memory: code and data after what there is already, or where the file says
constexpr u32 LOADER_BASE = 0xC0000000;
bool place_module(Module &m, bool program, u32 &code_end, u32 &data_end, std::string &why) {
    u32 from[2] = {~0u, ~0u}, to[2] = {};
    const auto its = [](const Section &x) { return x.flags & 2 && (x.type == 1 || x.type == 8) && x.addr < LOADER_BASE; };  // (from there on is what only the loader reads)
    const auto loaded = [&](const Section &x) { return its(x) && (x.type == 1 || !(x.flags & 0x400)) && x.size; };
    const auto is_data = [](const Section &x) { return x.addr >= DATA_BASE; };
    for (const Section &x : m.s) if (loaded(x)) from[is_data(x)] = std::min(from[is_data(x)], x.addr), to[is_data(x)] = std::max(to[is_data(x)], x.addr + x.size);
    const u32 room = 0x1000 - 1, base[2] = {(code_end + room) & ~room, (data_end + room) & ~room};
    for (Section &x : m.s) if (its(x)) {
        const bool d = is_data(x);
        x.at = program ? x.addr : from[d] == ~0u ? 0 : base[d] + (x.addr - (from[d] & ~room));
        if (!x.size) continue;
        if (x.at < CODE_BASE || (u64)x.at + x.size >= (d ? MEM2_END : DATA_BASE)) return why = "The program has a part where there can be none.", false;
        const bool thread = x.flags & 0x400;  // (what's all zeros of a thread's own may have another part's place)
        if (!thread || x.type == 1) (d ? data_end : code_end) = std::max(d ? data_end : code_end, x.at + x.size);
        if (!x.bytes.empty()) memcpy(g_mem + x.at, x.bytes.data(), x.size);
        else if (!thread) memset(g_mem + x.at, 0, x.size);
        if (thread) {  // (one after another: first those with something in them)
            if (!m.thread_size) m.thread_from = x.at;
            m.thread_size = x.at + x.size - m.thread_from;
            if (x.type == 1) m.thread_there = m.thread_size;
        }
    }
    for (const Section &x : m.s) if (x.type == 0x80000001 && x.size >= 8) for (u32 k = 0, n = std::min(be32(&x.bytes[0]), (x.size - 8) / 8); k < n; k++) {
        const u32 v = be32(&x.bytes[8 + 8 * k]), called = be32(&x.bytes[12 + 8 * k]);
        const u32 text = called & 0x7FFFFFFF;  // (the highest bit: a thread's own, a place in what each has)
        if (text >= x.size) continue;
        m.gives[!(x.flags & 4)][std::string((const char *)&x.bytes[text], strnlen((const char *)&x.bytes[text], x.size - text))] = called >> 31 ? v : m.moved(v);
    }
    return true;
}
struct Counted { u32 imports = 0, places = 0; };
bool join_module(Module &m, u32 number, Counted &n, std::string &why) {
    std::vector<Section> &s = m.s;
    const u32 count = (u32)s.size();
    for (const Section &x : s) {
        if (x.type != 4 || x.link >= count || x.info >= count || !s[x.info].at) continue;
        const Section &symbols = s[x.link], &to = s[x.info];
        if (symbols.link >= count) continue;
        const Section &strings = s[symbols.link];
        struct Is { u32 v; bool known; };
        std::vector<Is> value(symbols.size / 16, Is{});
        for (u32 r = 0; r + 12 <= x.size; r += 12, n.places++) {
            const u32 said = be32(&x.bytes[r]), info = be32(&x.bytes[r + 4]), k = info >> 8, type = info & 255, place = said - to.addr + to.at;
            const s32 add = be32(&x.bytes[r + 8]);
            if (!type || k >= value.size() || said - to.addr >= to.size) continue;
            const u8 *const p = &symbols.bytes[16 * k];
            const u32 where = be16(p + 14), v0 = be32(p + 4);
            if (!value[k].known) {
                value[k] = {v0, true};
                if (where < count && s[where].type == 0x80000002) {
                    std::string lib = m.name_of(s[where]);
                    const bool data = !lib.compare(0, 9, ".dimport_");
                    const std::string name = (const char *)&strings.bytes[be32(p)];
                    Module *const own = module_of(bare(lib.substr(9)));
                    if (own && own->gives[data].contains(name)) value[k].v = own->gives[data][name];
                    else value[k].v = import_of(bare(lib.substr(9)), name, data);
                    if (own && own != &m && std::find(m.needs.begin(), m.needs.end(), own) == m.needs.end()) m.needs.push_back(own);
                    n.imports++;
                } else if ((p[12] & 15) != 6 && where < count && s[where].at) value[k].v = v0 - s[where].addr + s[where].at;  // (but a thread's own: a place in what each has)
            }
            const u32 v = value[k].v + add;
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
                case 26: *at<b32>(place) = v - place; break;
                case 68: *at<b32>(place) = number + 1; break;    // (a thread's own data: whose, and where in it)
                case 78: *at<b32>(place) = v; break;
                case 109:
                    if (v - m.sda + 0x8000 < 0x10000) small(m.sda, 13);
                    else if (v - m.sda2 + 0x8000 < 0x10000) small(m.sda2, 2);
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
    return true;
}
// Those that have to begin before this one does, and it, in order
void in_order(Module &m, std::vector<Module *> &to) {
    if (std::exchange(m.begun, true)) return;
    for (Module *x : m.needs) in_order(*x, to);
    to.push_back(&m);
}
}  // namespace

bool load_program(const std::string &name, const std::vector<u8> &file, const std::vector<std::pair<std::string, std::vector<u8>>> &beside, std::string &why) {
    g_code_direct = direct;
    modules.clear(), modules.push_back(std::make_unique<Module>());
    Module &program = *modules[0];
    program.name = bare(name);
    if (file.size() < 52 || be32(&file[0]) != 0x7F454C46 || be16(&file[7]) != 0xCAFE) return why = "It isn't a Wii U program.", false;
    if (!read_module(file, program)) return why = "The program is damaged.", false;
    for (const auto &[n, f] : beside) {  // (one of the system's own that comes with it isn't wanted: ours is there)
        auto m = std::make_unique<Module>();
        m->name = bare(n);
        bool ours = false;
        for (const Library *l = g_libraries; l; l = l->next) ours |= m->name == l->name && m->name != "zlib125";
        if (ours) LOG("[program] %s comes with it: ours is used\n", n.c_str());
        else if (read_module(f, *m)) modules.push_back(std::move(m));
        else LOG("[program] %s can't be read\n", n.c_str());
    }
    u32 code_end = CODE_BASE, data_end = DATA_BASE;
    for (auto &m : modules) {
        const u32 code = code_end, data = data_end;
        if (!place_module(*m, m.get() == &program, code_end, data_end, why)) return false;
        if (m.get() != &program) LOG("[program] %s: code at %08x, data at %08x, gives %zu functions\n", m->name.c_str(), (code + 0xFFF) & ~0xFFFu, (data + 0xFFF) & ~0xFFFu, m->gives[0].size());
    }
    stubs_at = stubs_next = (code_end + 0xFFF) & ~0xFFFu, stubs_end = stubs_at + 0x10000;
    g_cafe.data_end = (data_end + 0xFFF) & ~0xFFFu;
    g_cafe.sda = program.sda, g_cafe.sda2 = program.sda2, g_cafe.stack = std::max<u32>(program.stack, 0x10000), g_cafe.entry = program.entry;
    // (what it gives to others: only the system asks, for one name)
    g_cafe.before = 0;
    for (const auto &[n, to] : program.gives[0]) {
        LOG("[program] gives %s at %08x\n", n.c_str(), to);
        if (n == "__preinit_user" && to >= CODE_BASE && to < code_end) g_cafe.before = to;
    }
    // our own memory comes after its data
    extern void system_memory(u32 from, u32 size);
    system_memory(SHARED_BASE + 0x800000, 0x800000);  // (not of the program's: it counts on having it all)

    Counted n;
    for (u32 k = 0; k < modules.size(); k++) if (!join_module(*modules[k], k, n, why)) return false;
    for (auto &m : modules) for (Section &x : m->s) if (m.get() == &program || x.type != 3) std::vector<u8>().swap(x.bytes);
    // those it can't be without begin before it
    std::vector<Module *> first;
    program.begun = true;
    for (Module *m : program.needs) in_order(*m, first);
    g_cafe.first.clear();
    for (Module *m : first) if (m->entry) g_cafe.first.push_back({m->moved(m->entry), module_handle(m->name)});
    watch_all();
    LOG("[program] code to %08x, data to %08x, begins at %08x; %u imports, %u places changed\n", code_end, data_end, g_cafe.entry, n.imports, n.places);
    return true;
}

// ---- modules by name, while the program runs (OSDynLoad_...)
constexpr u32 HANDLES = 0xDD000001;
u32 module_handle(const std::string &name) {
    const std::string is = bare(name);
    static std::vector<std::string> taken;
    auto f = std::find(taken.begin(), taken.end(), is);
    if (f == taken.end()) taken.push_back(is), f = taken.end() - 1;
    return HANDLES + (u32)(f - taken.begin());
}
std::vector<std::pair<u32, u32>> module_begins(const std::string &name) {
    std::vector<Module *> l;
    std::vector<std::pair<u32, u32>> v;
    if (Module *m = module_of(bare(name))) in_order(*m, l);
    for (Module *m : l) if (m->entry) v.push_back({m->moved(m->entry), module_handle(m->name)});
    return v;
}
u32 module_gives(const std::string &name, const std::string &what, bool data) {
    if (Module *m = module_of(bare(name))) {
        const auto f = m->gives[data].find(what);
        return f == m->gives[data].end() ? 0 : f->second;
    }
    return import_of(bare(name), what, data);
}
bool module_there(const std::string &name) {  // here, or at least in the console (that there's nobody to do it is said when it's called)
    static const std::set<std::string> k_theirs{"avm", "camera", "dc", "dmae", "drmapp", "lzma920", "nfc", "nio_prof", "nlibcurl", "nlibnss", "nlibnss2", "nn_acp", "nn_aoc", "nn_ccr", "nn_cmpt",
        "nn_dlp", "nn_ec", "nn_hai", "nn_hpad", "nn_idbe", "nn_nets2", "nn_nim", "nn_pdm", "nn_sl", "nn_spm", "nn_temp", "nn_uds", "nn_vctl", "nsysccr", "nsyshid", "nsyskbd", "nsysuhs",
        "nsysuvd", "ntag", "tcl", "tve", "uac", "uac_rpl", "usb_mic", "uvc", "uvd"};
    const std::string is = bare(name);
    if (module_of(is) || k_theirs.contains(is)) return true;
    for (const Library *l = g_libraries; l; l = l->next) if (is == l->name) return true;
    return false;
}
std::string module_at(u32 a, u32 &from) {  // whose that address is
    for (auto &m : modules) for (const Section &x : m->s) if (x.at && a - x.at < x.size) return from = x.at, m->name;
    return from = 0, "";
}
u32 thread_copy(u32 module, u32 to) {  // what each thread has of its own, as it is at first; to: one that nobody has any more, or 0
    if (!module || module > modules.size()) return 0;
    const Module &m = *modules[module - 1];
    if (!to) to = system_alloc(std::max(m.thread_size, 4u), 32);
    memset(g_mem + to, 0, m.thread_size);
    return memcpy(g_mem + to, g_mem + m.thread_from, m.thread_there), to;
}
void module_places(std::vector<u32> &to) {  // where they may be called
    for (auto &m : modules) {
        if (m->entry) to.push_back(m->moved(m->entry));
        for (const auto &[n, at0] : m->gives[0]) if (at0 >= CODE_BASE && at0 < DATA_BASE && !(at0 & 3)) to.push_back(at0);
    }
}

u32 program_calls_end() { return stubs_next; }  // of those there are so far
