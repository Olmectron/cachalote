// The rest of Cafe's core: the time and alarms, what's printed, memory's caches, the user's settings, libraries asked for by name, and leaving.
#include <algorithm>
#include <bit>
#include <ctime>
#include <map>

#include "cafe.h"

Thread *system_thread(const char *name, void (*next)(Cpu &), u32 priority, u32 affinity);
void gpu_changed(u32 at, u32 size);
u32 shared_font(u32 kind, u32 &size);
u32 user_setting(const std::string &name, u32 otherwise);
extern u32 g_region;

std::string text(const char *p) { return p ? std::string(p) : std::string(); }

// printf as the program calls it. Each argument is taken where the caller put it: in registers, then on the stack; or in a va_list
std::string printed(Cpu &c, const char *f, u32 g, u32 fl, u32 list) {
    std::string s;
    struct List { u8 gpr, fpr; b16 a; b32 over, saved; } *const l = list ? at<List>(list) : nullptr;  // (the calling convention's)
    u32 stack = l ? (u32)l->over : c.gpr[1] + 8;
    if (l) g = l->gpr, fl = l->fpr;
    const auto word = [&]() -> u32 {
        if (g < 8) { const u32 k = g++; return l ? (u32)at<b32>(l->saved)[k] : c.gpr[3 + k]; }
        return stack += 4, *at<b32>(stack - 4);
    };
    const auto twice = [&]() -> u64 {
        g += g & 1;
        if (g < 8) { const u64 hi = word(); return hi << 32 | word(); }
        return stack = (stack + 7) & ~7u, stack += 8, *at<b64>(stack - 8);
    };
    const auto real = [&]() -> double {
        if (fl < 8) { const u32 k = fl++; return l ? (double)*at<be<double>>(l->saved + 32 + 8 * k) : c.fpr[1 + k][0]; }
        return stack = (stack + 7) & ~7u, stack += 8, (double)*at<be<double>>(stack - 8);
    };
    for (; f && *f; f++) {
        if (*f != '%') { s += *f; continue; }
        std::string how = "%";
        u32 longs = 0;
        for (f++; *f && strchr("-+ #0123456789.*hlLqjzt", *f); f++) {
            if (*f == '*') how += std::to_string((s32)word());
            else if (*f == 'l') longs++;
            else if (*f == 'q' || *f == 'j') longs = 2;
            else if (!strchr("hLzt", *f)) how += *f;
        }
        char b[512];
        if (!*f) break;
        switch (*f) {
            case '%': s += '%'; continue;
            case 's': { const u32 p = word(); how += 's', snprintf(b, sizeof b, how.c_str(), p ? at<char>(p) : "(null)"); break; }
            case 'c': how += 'c', snprintf(b, sizeof b, how.c_str(), (int)word()); break;
            case 'd': case 'i': how += longs > 1 ? "lld" : "d"; longs > 1 ? snprintf(b, sizeof b, how.c_str(), (long long)twice()) : snprintf(b, sizeof b, how.c_str(), (int)word()); break;
            case 'u': case 'x': case 'X': case 'o': (how += longs > 1 ? "ll" : "") += *f; longs > 1 ? snprintf(b, sizeof b, how.c_str(), (unsigned long long)twice()) : snprintf(b, sizeof b, how.c_str(), word()); break;
            case 'p': snprintf(b, sizeof b, "%08x", word()); break;
            case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A': how += *f, snprintf(b, sizeof b, how.c_str(), real()); break;
            default: b[0] = 0;
        }
        s += b;
    }
    return s;
}

s32 g_days;
namespace {
s64 seconds_of(const tm *t) {  // since 1970, of a date as it's read on the wall
    const s64 y = t->tm_year + 1900 - (t->tm_mon < 2), era = (y >= 0 ? y : y - 399) / 400, year = y - era * 400, day = (153 * (t->tm_mon + (t->tm_mon < 2 ? 10 : -2)) + 2) / 5 + t->tm_mday - 1;
    return ((era * 146097 + year * 365 + year / 4 - year / 100 + day - 719468) * 24 + t->tm_hour) * 3600 + t->tm_min * 60 + t->tm_sec;
}
u64 at_2000() {  // the time base when it was turned on, since 2000, in the user's own hours
    static u64 v;
    if (!v) {
        time_t t = (g_quick ? 1798200000 : time(nullptr)) + g_days * 86400ll;
        tm l = *localtime(&t);
        const s64 away = g_quick ? 0 : seconds_of(&l) - t;
        v = (u64)(t + away - 946684800) * TICKS - now();
    }
    return v;
}
u64 OSGetTime() { return at_2000() + now(); }
u64 OSGetSystemTime() { return now(); }
u32 OSGetTick() { return (u32)OSGetTime(); }
u32 OSGetSystemTick() { return (u32)now(); }
struct Calendar { bs32 sec, min, hour, day, month, year, weekday, yearday, milli, micro; };
void OSTicksToCalendarTime(u64 t, Calendar *c) {
    const time_t s = (time_t)(t / TICKS) + 946684800;
    const tm x = *gmtime(&s);
    const u64 rest = t % TICKS;
    c->sec = x.tm_sec, c->min = x.tm_min, c->hour = x.tm_hour, c->day = x.tm_mday, c->month = x.tm_mon, c->year = x.tm_year + 1900, c->weekday = x.tm_wday, c->yearday = x.tm_yday;
    c->milli = rest * 1000 / TICKS, c->micro = rest * 1000000 / TICKS % 1000;
}
u64 OSCalendarTimeToTicks(const Calendar *c) {
    tm x{};
    x.tm_sec = c->sec, x.tm_min = c->min, x.tm_hour = c->hour, x.tm_mday = c->day, x.tm_mon = c->month, x.tm_year = c->year - 1900;
    return (u64)(seconds_of(&x) - 946684800) * TICKS + (u64)c->milli * TICKS / 1000 + (u64)c->micro * TICKS / 1000000;
}

// ---- alarms: when one is due, the system's thread of the processor that set it calls what it says
struct Alarm { b32 tag, name, a, callback, group, b; b64 next; b32 link[2]; b64 period, start; b32 user, state, waiting[4], line[2]; };
static_assert(sizeof(Alarm) == 0x58);
struct Set { u32 at; u32 core; };
std::vector<Set> alarms;
constexpr u32 ALARMS = 0xA1A20000;  // what those threads wait for, and their processor's number

void drop(u32 a) { std::erase_if(alarms, [&](const Set &s) { return s.at == a; }); }
void OSCreateAlarm(Alarm *a) { memset(a, 0, sizeof *a), a->tag = 0x614C724D; }
void OSCreateAlarmEx(Alarm *a, u32 name) { OSCreateAlarm(a), a->name = name; }
u32 set(Alarm *a, u64 when, u64 period, u32 callback) {
    drop(ea(a)), a->callback = callback, a->next = when, a->period = period, a->start = when, a->state = 1;
    return alarms.push_back({ea(a), g_now->core}), wake(ALARMS + g_now->core), 1;
}
u32 OSSetAlarm(Alarm *a, u64 in, u32 callback) { return set(a, OSGetTime() + in, 0, callback); }
u32 OSSetPeriodicAlarm(Alarm *a, u64 start, u64 period, u32 callback) { return set(a, std::max(start, OSGetTime()), period, callback); }
u32 OSCancelAlarm(Alarm *a) { const u32 was = a->state; return drop(ea(a)), a->state = 0, wake(ea(a->waiting)), was == 1; }
void OSCancelAlarms(u32 group) { for (const Set s : std::vector<Set>(alarms)) if (Alarm *a = at<Alarm>(s.at); a->group == group) OSCancelAlarm(a); }
void OSSetAlarmTag(Alarm *a, u32 group) { a->group = group; }
void OSSetAlarmUserData(Alarm *a, u32 v) { a->user = v; }
u32 OSGetAlarmUserData(Alarm *a) { return a->user; }
u32 OSWaitAlarm(Alarm *a) { if (g_now->word) return g_now->word = 0, 1; if (a->state != 1) return 0; return wait(ea(a->waiting)), 0; }
void alarm_next(Cpu &c) {
    const u64 t = OSGetTime();
    u64 first = ~0ull;
    u32 due = 0;
    for (const Set &s : alarms) if (s.core == g_now->core) if (const u64 n = at<Alarm>(s.at)->next; n < first) first = n, due = s.at;
    if (!due) return wait(ALARMS + g_now->core);
    if (first > t) return wait(ALARMS + g_now->core, now() + (first - t));
    Alarm *a = at<Alarm>(due);
    if (a->period) a->next = std::max<u64>(a->next + a->period, t - std::min<u64>(t, a->period));
    else a->state = 0, drop(due);
    g_now->late = false, wake(ea(a->waiting), ~0u, 1);
    if (!a->callback) return wait(ALARMS + g_now->core, 1);
    c.gpr[0] = a->callback, c.gpr[3] = due, c.gpr[4] = ea(g_now->os);
}

// ---- memory
void nothing() {}
void DCZeroRange(u32 a, u32 n) { const u32 from = a & ~31u; memset(g_mem + from, 0, ((a + n + 31) & ~31u) - from); }
u32 OSBlockMove(u8 *to, const u8 *from, u32 n, u32 flush) { memmove(to, from, n); if (flush) gpu_changed(ea(to), n); return ea(to); }
u32 OSBlockSet(u8 *to, u32 v, u32 n) { return memset(to, v, n), ea(to); }
u32 memcpy_(u8 *to, const u8 *from, u32 n) { if (n) memmove(to, from, n); return ea(to); }
u32 memset_(u8 *to, u32 v, u32 n) { if (n) memset(to, v, n); return ea(to); }
u32 OSIsAddressValid(u32 a) { return a >= DATA_BASE && a < MEM2_END; }
u32 OSIsAddressRangeDCValid(u32 a, u32) { return OSIsAddressValid(a); }
u32 OSEffectiveToPhysical(u32 a) { return a; }
void OSGetMemBound(u32 which, b32 *from, b32 *size) {
    if (from) *from = which == 1 ? MEM1_BASE : g_cafe.data_end;
    if (size) *size = which == 1 ? MEM1_SIZE : MEM2_END - g_cafe.data_end;
}
u32 OSGetForegroundBucket(b32 *from, b32 *size) { if (from) *from = FG_BASE; if (size) *size = FG_SIZE; return 1; }
u32 OSGetForegroundBucketFreeArea(b32 *from, b32 *size) { return OSGetForegroundBucket(from, size); }

// numbers changed at once by several processors
template <class T, class F> T changed(be<T> *p, F what) {
    T was = __atomic_load_n(&p->raw, __ATOMIC_RELAXED);
    while (!__atomic_compare_exchange_n(&p->raw, &was, be<T>::turn(what(be<T>::turn(was))), false, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {}
    return be<T>::turn(was);
}
template <class T> bool put_if(be<T> *p, T &old, T v) {
    T was = be<T>::turn(old);
    const bool same = __atomic_compare_exchange_n(&p->raw, &was, be<T>::turn(v), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return old = be<T>::turn(was), same;
}
u32 OSCompareAndSwapAtomic(b32 *p, u32 old, u32 v) { return put_if(p, old, v); }
u32 OSCompareAndSwapAtomicEx(b32 *p, u32 old, u32 v, b32 *was) { const bool same = put_if(p, old, v); if (was) *was = old; return same; }
u32 OSSwapAtomic(b32 *p, u32 v) { return changed(p, [&](u32) { return v; }); }
u32 OSAddAtomic(b32 *p, u32 v) { return changed(p, [&](u32 o) { return o + v; }); }
u32 OSAndAtomic(b32 *p, u32 v) { return changed(p, [&](u32 o) { return o & v; }); }
u32 OSOrAtomic(b32 *p, u32 v) { return changed(p, [&](u32 o) { return o | v; }); }
u32 OSXorAtomic(b32 *p, u32 v) { return changed(p, [&](u32 o) { return o ^ v; }); }
u64 OSGetAtomic64(b64 *p) { return be<u64>::turn(__atomic_load_n(&p->raw, __ATOMIC_SEQ_CST)); }
u64 OSSetAtomic64(b64 *p, u64 v) { return changed(p, [&](u64) { return v; }); }
u64 OSAddAtomic64(b64 *p, u64 v) { return changed(p, [&](u64 o) { return o + v; }); }
u32 OSCompareAndSwapAtomic64(b64 *p, u64 old, u64 v) { return put_if(p, old, v); }
u32 OSCompareAndSwapAtomicEx64(b64 *p, u64 old, u64 v, b64 *was) { const bool same = put_if(p, old, v); if (was) *was = old; return same; }
u64 OSAndAtomic64(b64 *p, u64 v) { return changed(p, [&](u64 o) { return o & v; }); }
u64 OSOrAtomic64(b64 *p, u64 v) { return changed(p, [&](u64 o) { return o | v; }); }
u64 OSXorAtomic64(b64 *p, u64 v) { return changed(p, [&](u64 o) { return o ^ v; }); }
u32 OSTestAndClearAtomic(b32 *p, u32 bit) { return OSAndAtomic(p, ~(1u << (bit & 31))) >> (bit & 31) & 1; }
u32 OSTestAndSetAtomic(b32 *p, u32 bit) { return OSOrAtomic(p, 1u << (bit & 31)) >> (bit & 31) & 1; }
u32 OSTestAndClearAtomic64(b64 *p, u32 bit) { return OSAndAtomic64(p, ~(1ull << (bit & 63))) >> (bit & 63) & 1; }
u32 OSTestAndSetAtomic64(b64 *p, u32 bit) { return OSOrAtomic64(p, 1ull << (bit & 63)) >> (bit & 63) & 1; }

// watches: how long something takes, each time and in all
struct Watch { b32 lock[4], name, times; b64 all, least, most, from; b32 on, a; };
static_assert(sizeof(Watch) == 0x40);
void OSResetStopwatch(Watch *w) { w->times = 0, w->all = 0, w->least = ~0ull, w->most = 0, w->on = 0; }
void OSInitStopwatch(Watch *w, u32 name) { memset(w, 0, sizeof *w), w->name = name, OSResetStopwatch(w); }
void OSStartStopwatch(Watch *w) { w->on = 1, w->from = now(); }
void OSStopStopwatch(Watch *w) {
    if (!w->on) return;
    const u64 t = now() - w->from;
    w->all = w->all + t, w->times += 1, w->on = 0, w->least = std::min<u64>(w->least, t), w->most = std::max<u64>(w->most, t);
}
u64 OSCheckStopwatch(Watch *w) { return w->all + (w->on ? now() - w->from : 0); }

// ---- what's printed
void OSReport(Cpu &c) {
    const std::string s = printed(c, at<char>(c.gpr[3]), 1, 0);
    if (static const char *from = getenv("CALLS"); from && s.find(from) != std::string::npos) g_trace = true;
    LOG("[program] %s", s.c_str());
}
void OSReportWarn(Cpu &c) { OSReport(c); }
void COSVReport(Cpu &c) { if (c.gpr[4] < 2) LOG("[program] %s", printed(c, at<char>(c.gpr[5]), 3, 0).c_str()); }  // (errors and warnings)
void OSSendFatalError(b32 *e, const char *where, u32 line) {
    LOG("[program] an error it can't go on from: %u, in %s, line %u\n", (u32)e[1], text(where).c_str(), line);
    g_cafe.why = "The program stopped: error " + std::to_string((u32)e[1]), g_cafe.exited = true, wait(1);
}
void COSWarn(Cpu &c) { LOG("[program] %s", printed(c, at<char>(c.gpr[4]), 2, 0).c_str()); }
void OSVReport(Cpu &c, const char *f, u32 list) { LOG("[program] %s", printed(c, f, 0, 0, list).c_str()); }
void OSConsoleWrite(const char *p, u32 n) { LOG("[program] %.*s", (int)n, p); }
void put_text(char *to, u32 room, const std::string &s) { if (to && room) snprintf(to, room, "%s", s.c_str()); }
u32 snprintf_(Cpu &c) { const std::string s = printed(c, at<char>(c.gpr[5]), 3, 0); return put_text(at<char>(c.gpr[3]), c.gpr[4], s), (u32)s.size(); }
void OSPanic(Cpu &c) {
    g_cafe.why = "The program stopped: " + printed(c, at<char>(c.gpr[5]), 3, 0), g_cafe.exited = true;
    LOG("[program] %s, line %u: %s, from %08x\n", text(at<char>(c.gpr[3])).c_str(), c.gpr[4], g_cafe.why.c_str(), c.lr);
    for (u32 sp = c.gpr[1], n = 0; n < 12 && sp > DATA_BASE && sp < MEM2_END; n++) if (sp = *at<b32>(sp); sp > DATA_BASE && sp < MEM2_END) LOG("  from %08x\n", (u32)*at<b32>(sp + 4));
    wait(1);
}
void OSFatal(const char *s) { g_cafe.why = "The program stopped: " + text(s), g_cafe.exited = true, LOG("[program] %s\n", g_cafe.why.c_str()), wait(1); }
void leave(s32 code) { LOG("[program] it's over: %d\n", code), g_cafe.exited = true, wait(1); }

// ---- the console
struct SystemInfo { b32 bus, core; b64 ticks; b32 l2[3], ratio; };
SystemInfo *OSGetSystemInfo() {
    static u32 a;
    if (!a) { a = system_alloc(sizeof(SystemInfo)); SystemInfo *s = at<SystemInfo>(a); s->bus = 248625000, s->core = 1243125000, s->l2[0] = 512 << 10, s->l2[1] = 2 << 20, s->l2[2] = 512 << 10, s->ratio = 5; }
    return at<SystemInfo>(a);
}
u32 OSGetSharedData(u32 kind, u32, b32 *where, b32 *size) {  // the system's letters
    u32 n = 0;
    const u32 a = shared_font(kind, n);
    return *where = a, *size = n, a != 0;
}
u32 one() { return 1; }
template <u32 v> u32 number() { return v; }
u64 OSGetOSID() { return 0x000500101000400Aull; }
void OSGetArgcArgv(b32 *n, b32 *v) { *n = 1, *v = g_cafe.argv; }
void OSGetMapVirtAddrRange(b32 *from, b32 *size) { *from = 0xA0000000, *size = 0x40000000; }
void OSGetAvailPhysAddrRange(b32 *from, b32 *size) { *from = 0, *size = 0; }  // (no game here has said it wants any)
void OSGetDataPhysAddrRange(b32 *from, b32 *size) { *from = DATA_BASE, *size = MEM2_END - DATA_BASE; }
u32 OSQueryVirtAddr(u32 a) { return a >= DATA_BASE && a < MEM2_END ? 2 : 0; }
void OSWaitMicroseconds(u32 n) { sleep_until(now() + (u64)n * TICKS / 1000000); }
void OSGetCodegenVirtAddrRange(b32 *from, b32 *size) { if (from) *from = 0; if (size) *size = 0; }
u32 PMCycles() { return (u32)(now() * 20); }
u32 zero() { return 0; }
void title_id(Cpu &c) { const u64 v = strtoull(g_cafe.title_id.c_str(), nullptr, 16); c.gpr[3] = v >> 32, c.gpr[4] = (u32)v; }
u32 ENVGetEnvironmentVariable(const char *, char *to, u32 room) { if (to && room) *to = 0; return 0; }

// settings by name
struct Setting { char name[64]; b32 access, type, error, size, data; };
static_assert(sizeof(Setting) == 0x54);
u32 UCReadSysConfig(u32, u32 n, Setting *s) {
    for (; n--; s++) {
        const u32 v = user_setting(s->name, 0);
        s->error = 0;
        if (!s->data) continue;
        switch (s->size) {
            case 1: *at<u8>(s->data) = v; break;
            case 2: *at<b16>(s->data) = v; break;
            case 4: *at<b32>(s->data) = v; break;
            default: memset(g_mem + s->data, 0, s->size);
        }
        LOG("[settings] %s: %u (%u bytes)\n", s->name, v, (u32)s->size);
    }
    return 0;
}

// the console's own marks: where it was sold, and its number (made up)
u32 MCP_GetSysProdSettings(u32, u8 *to) {
    memset(to, 0, 0x46);
    *(b32 *)to = g_region, *(b32 *)(to + 8) = g_region, memcpy(to + 0x10, g_region == 4 ? "PAL" : "NTSC", 5), memcpy(to + 0x22, "100000000", 9), memcpy(to + 0x32, "WUP-101", 7);
    return 0;
}
u32 bspGetHardwareVersion(b32 *to) { return *to = 0x26100028, 0; }
void nothing_there(b32 *to) { if (to) *to = 0; }
void heap_figures(u8 *to) { if (to) memset(to, 0, 0x18); }

// a processor's cache used as memory: 16 KB of its own, given in pieces of 512 bytes, and what copies to it and from it
constexpr u32 LOCKED = 0x4000, PIECE = 512;
u32 g_locked, g_pieces[CORES];
u32 LCAlloc(u32 size) {
    const u32 n = (size + PIECE - 1) / PIECE, c = g_now->core, full = n >= 32 ? ~0u : (1u << n) - 1;
    if (!g_locked) g_locked = system_alloc(LOCKED * CORES, 0x1000);
    for (u32 k = 0; n && k + n <= 32; k++) if (!(g_pieces[c] & full << k)) return g_pieces[c] |= full << k, g_locked + LOCKED * c + PIECE * k;
    return 0;
}
void LCDealloc(u32 a) { if (g_locked && a >= g_locked && a < g_locked + LOCKED * CORES) g_pieces[(a - g_locked) / LOCKED] = 0; }
u32 LCGetUnallocated(u32 core) { return LOCKED - PIECE * std::popcount(g_pieces[core % CORES]); }
void LCLoadDMABlocks(u8 *to, const u8 *from, u32 blocks) { memcpy(to, from, 32 * (blocks ? blocks : 128)); }
void LCStoreDMABlocks(u8 *to, const u8 *from, u32 blocks) { LCLoadDMABlocks(to, from, blocks), gpu_changed(ea(to), 32 * (blocks ? blocks : 128)); }  // (past the caches: there's nothing more to say)

// libraries by name: the system's, and the program's own, which begin when they're first asked for
std::map<u32, std::string> g_acquired;
void next_module(Cpu &c) {  // on the thread that asked: the functions they begin with are called one after another, and then it has its answer
    std::vector<Thread::Later> &l = ((Thread &)c).later;
    if (l.back().calls.empty()) { const u32 lr = l.back().lr; return l.pop_back(), c.lr = lr, c.gpr[3] = 0, go_to(c, lr); }
    const auto [where, handle] = l.back().calls.front();
    l.back().calls.erase(l.back().calls.begin());
    c.gpr[3] = handle, c.gpr[4] = 1, c.lr = stub_of(next_module, "a module has begun"), go_to(c, where);
}
void acquire(Cpu &c, const char *name, b32 *to) {
    LOG("[program] takes %s%s\n", name, module_there(name) ? "" : ": it isn't there");
    if (!module_there(name)) return *to = 0, c.gpr[3] = 0xFFFCFFE9, void();
    const u32 h = module_handle(name);
    g_acquired[h] = name, *to = h, c.gpr[3] = 0;
    if (auto calls = module_begins(name); !calls.empty()) ((Thread &)c).later.push_back({c.lr, 0, std::move(calls)}), next_module(c);
}
u32 OSDynLoad_IsModuleLoaded(const char *name, b32 *to) {  // (its handle or nothing: it isn't taken)
    const u32 h = module_there(name) ? module_handle(name) : 0;
    return *to = g_acquired.contains(h) ? h : 0, 0;
}
u32 OSDynLoad_FindExport(u32 h, u32 data, const char *name, b32 *to) {
    const auto f = g_acquired.find(h);
    if (f == g_acquired.end()) return 0xBAD10001;
    return *to = module_gives(f->second, name, data), *to ? 0 : 0xBAD10002;
}
u32 OSDynLoad_AcquireContainingModule(u32 a, u32, b32 *to) {
    u32 from;
    const std::string name = module_at(a, from);
    if (name.empty()) return 0xBAD10001;
    return *to = module_handle(name), g_acquired[*to] = name, 0;
}
u32 OSDynLoad_GetModuleName(u32 h, char *to, b32 *room) {
    const auto f = g_acquired.find(h);
    if (f == g_acquired.end()) return 0xBAD10001;
    const u32 n = (u32)f->second.size() + 1, had = *room;
    if (*room = n; !to || had < n) return 0xBAD10003;
    return memcpy(to, f->second.c_str(), n), 0;
}
// (kept to be told again: what we make for a module isn't of the program's memory)
u32 g_allocators[2][2] = {};
template <u32 k> u32 set_allocator(u32 take, u32 give) { return g_allocators[k][0] = take, g_allocators[k][1] = give, 0; }
template <u32 k> u32 get_allocator(b32 *take, b32 *give) { if (take) *take = g_allocators[k][0]; if (give) *give = g_allocators[k][1]; return 0; }
u32 OSGetSymbolName(u32 a, char *to, u32 room) {
    u32 from;
    const std::string name = module_at(a, from);
    if (to && room) snprintf(to, room, "%s|", name.empty() ? "unknown" : name.c_str());
    return from;
}

template <u32 v> void word_of(u32 a) { *at<b32>(a) = v; }
void FSTimeToCalendarTime(u64 t, Calendar *c) {  // (a file's: in millionths of a second, since 1980)
    OSTicksToCalendarTime(t / 1000000 * TICKS + t % 1000000 * TICKS / 1000000 - std::min<u64>(t / 1000000, 631152000) * TICKS, c);
}
const Export k_list[] = {
    OURS(OSCompareAndSwapAtomicEx64), NAMED("OSSwapAtomic64", OSSetAtomic64), OURS(OSAndAtomic64), OURS(OSOrAtomic64), OURS(OSXorAtomic64), OURS(OSTestAndClearAtomic), OURS(OSTestAndSetAtomic),
    OURS(OSTestAndClearAtomic64), OURS(OSTestAndSetAtomic64), OURS(OSResetStopwatch), OURS(OSInitStopwatch), OURS(OSStartStopwatch), OURS(OSStopStopwatch), OURS(OSCheckStopwatch),
    NAMED("OSDumpStopwatch", nothing), OURS(OSReportWarn), NAMED("OSReportInfo", OSReport), NAMED("OSReportVerbose", nothing), OURS(COSVReport), NAMED("COSError", COSWarn), NAMED("COSInfo", nothing),
    NAMED("COSVerbose", nothing), OURS(OSSendFatalError), NAMED("OSSetPanicCallback", nothing), NAMED("OSLogPrintf", nothing), NAMED("__OSConsoleWrite", OSConsoleWrite), OURS(OSGetOSID),
    NAMED("OSGetUPID", number<15>), NAMED("OSGetPFID", number<15>), NAMED("__OSGetProcessSDKVersion", number<21204>), NAMED("__OSGetTitleVersion", zero), NAMED("OSGetConsoleType", number<3>),
    NAMED("OSIsNormalBoot", one), NAMED("OSIsColdBoot", one), NAMED("OSIsProdMode", one), NAMED("OSIsECOBoot", zero), NAMED("OSIsECOMode", zero), NAMED("OSIsStandbyBoot", zero),
    NAMED("OSIsOffBoot", zero), NAMED("OSIsCompatBoot", zero), NAMED("OSIsSchedulerLocked", zero), NAMED("OSReschedule", nothing), OURS(OSGetArgcArgv), OURS(OSGetMapVirtAddrRange),
    OURS(OSGetAvailPhysAddrRange), OURS(OSGetDataPhysAddrRange), OURS(OSQueryVirtAddr), OURS(OSWaitMicroseconds), OURS(OSGetCodegenVirtAddrRange), NAMED("OSGetCodegenCore", one),
    NAMED("OSGetCodegenMode", zero), NAMED("__OSPhysicalToEffectiveCached", OSEffectiveToPhysical), NAMED("__OSPhysicalToEffectiveUncached", OSEffectiveToPhysical), OURS(PMCycles),
    NAMED("PMBegin", nothing), NAMED("PMEnd", nothing), NAMED("OSSetPerformanceMonitor", nothing), NAMED("PPCSync", nothing), NAMED("PPCIsync", nothing), NAMED("PPCEieio", nothing),
    NAMED("PPCMfmsr", number<MSR_FP | MSR_EE | MSR_PR>), NAMED("PPCMfpvr", number<0x70010201>), NAMED("PPCSetFpIEEEMode", nothing), NAMED("PPCSetFpNonIEEEMode", nothing),
    NAMED("DCBlockFlush", nothing), NAMED("DCCoreFlushAll", nothing), NAMED("ICBlockInvalidate", nothing), NAMED("OSSetAlarmEx", OSSetAlarm), NAMED("OSSetPeriodicAlarmEx", OSSetPeriodicAlarm),
    NAMED("LCHardwareIsAvailable", one), NAMED("LCGetMaxSize", number<LOCKED>), NAMED("OSGetSystemMode", zero), NAMED("OSSetScreenCapturePermissionEx", one), NAMED("OSGetScreenCapturePermission", one),
    NAMED("UCDeleteSysConfig", zero), NAMED("MCP_GetTitleId", zero), NAMED("OSSetSwitchThreadCallback", zero), NAMED("OSReleaseForeground", nothing), OURS(FSTimeToCalendarTime),
    NAMED("OSGetLastError", zero), NAMED("OSGetHardwareVersion", number<0x26100028>),
    OURS(OSGetTime), OURS(OSGetSystemTime), OURS(OSGetTick), OURS(OSGetSystemTick), OURS(OSTicksToCalendarTime), OURS(OSCalendarTimeToTicks), OURS(OSCreateAlarm),
    OURS(OSCreateAlarmEx), OURS(OSSetAlarm), OURS(OSSetPeriodicAlarm), OURS(OSCancelAlarm), OURS(OSCancelAlarms), OURS(OSSetAlarmTag), OURS(OSSetAlarmUserData),
    OURS(OSGetAlarmUserData), OURS(OSWaitAlarm), NAMED("DCFlushRange", gpu_changed), NAMED("DCFlushRangeNoSync", gpu_changed), NAMED("DCInvalidateRange", nothing),
    NAMED("DCStoreRange", gpu_changed), NAMED("DCStoreRangeNoSync", gpu_changed), NAMED("DCTouchRange", nothing), NAMED("ICInvalidateRange", nothing), NAMED("OSMemoryBarrier", nothing),
    NAMED("OSCoherencyBarrier", nothing), OURS(DCZeroRange), OURS(OSBlockMove), OURS(OSBlockSet), NAMED("memcpy", memcpy_), NAMED("memmove", memcpy_), NAMED("memset", memset_),
    OURS(OSIsAddressValid), OURS(OSIsAddressRangeDCValid), OURS(OSEffectiveToPhysical), OURS(OSGetMemBound), OURS(OSGetForegroundBucket), OURS(OSGetForegroundBucketFreeArea),
    OURS(OSCompareAndSwapAtomic), OURS(OSCompareAndSwapAtomicEx), OURS(OSSwapAtomic), OURS(OSAddAtomic), OURS(OSAndAtomic), OURS(OSOrAtomic), OURS(OSXorAtomic), OURS(OSGetAtomic64),
    OURS(OSSetAtomic64), OURS(OSAddAtomic64), OURS(OSCompareAndSwapAtomic64), OURS(OSReport), OURS(COSWarn), NAMED("OSVReport", OSVReport), OURS(OSConsoleWrite),
    NAMED("__os_snprintf", snprintf_), OURS(OSPanic), OURS(OSFatal), NAMED("exit", leave), NAMED("_Exit", leave), OURS(OSGetSystemInfo), OURS(OSGetSharedData),
    NAMED("OSIsDebuggerPresent", zero), NAMED("OSIsDebuggerInitialized", zero), NAMED("OSSetExceptionCallback", zero), NAMED("OSSetExceptionCallbackEx", zero),
    NAMED("OSEnableHomeButtonMenu", one), NAMED("OSBlockThreadsOnExit", nothing), NAMED("OSSavesDone_ReadyToRelease", nothing), NAMED("OSGetTitleID", title_id),
    NAMED("OSGetSecurityLevel", zero), NAMED("OSGetBootPMFlags", zero), OURS(ENVGetEnvironmentVariable), NAMED("UCOpen", one), NAMED("UCClose", zero), OURS(UCReadSysConfig),
    NAMED("UCWriteSysConfig", zero), NAMED("OSDynLoad_Acquire", acquire), OURS(OSDynLoad_FindExport), NAMED("OSDynLoad_Release", zero), OURS(OSDynLoad_IsModuleLoaded),
    OURS(OSDynLoad_AcquireContainingModule), OURS(OSDynLoad_GetModuleName), OURS(OSGetSymbolName), NAMED("OSDynLoad_AddNotifyCallback", zero), NAMED("OSDynLoad_AddNofifyCallback", zero),
    NAMED("OSDynLoad_DelNotifyCallback", nothing), NAMED("OSDynLoad_GetNumberOfRPLs", zero), NAMED("OSDynLoad_GetRPLInfo", zero),
    NAMED("OSDynLoad_SetAllocator", set_allocator<0>), NAMED("OSDynLoad_GetAllocator", get_allocator<0>), NAMED("OSDynLoad_SetTLSAllocator", set_allocator<1>), NAMED("OSDynLoad_GetTLSAllocator", get_allocator<1>), NAMED("IMDisableDim", zero), NAMED("IMEnableDim", zero), NAMED("IMIsDimEnabled", zero), NAMED("IMDisableAPD", zero), NAMED("IMEnableAPD", zero),
    NAMED("IMIsAPDEnabled", zero), NAMED("OSIsHomeButtonMenuEnabled", one),
    NAMED("IMGetTimeBeforeAPD", nothing_there), NAMED("IMIsAPDEnabledBySysSettings", nothing_there), NAMED("MCP_Open", one), OURS(MCP_GetSysProdSettings), NAMED("MCP_Close", zero),
    OURS(bspGetHardwareVersion), NAMED("OSReadRegister16", zero), NAMED("OSWriteRegister16", nothing), NAMED("__OSReadRegister32Ex", zero), NAMED("__OSWriteRegister32Ex", nothing),
    NAMED("OSEnforceInorderIO", nothing), NAMED("OSDriver_Register", zero), NAMED("OSDynLoad_GetLoaderHeapStatistics", heap_figures), NAMED("OSSetScreenCapturePermission", one),
    NAMED("__PPCExit", leave), OURS(LCAlloc), OURS(LCDealloc), OURS(LCGetUnallocated), NAMED("LCEnableDMA", one), NAMED("LCDisableDMA", nothing), NAMED("LCIsDMAEnabled", one),
    OURS(LCLoadDMABlocks), OURS(LCStoreDMABlocks), NAMED("LCWaitDMAQueue", nothing), NAMED("LCGetDMAQueueLength", zero),
    {"environ", nullptr, 16}, {"_iob", nullptr, 0x1000}, {"__gh_FOPEN_MAX", nullptr, 4, word_of<100>}, {"__stdio_cleanup", nullptr, 4}, {"__atexit_cleanup", nullptr, 4},
    {"__cpp_exception_init_ptr", nullptr, 4}, {"__cpp_exception_cleanup_ptr", nullptr, 4},
};
const Joins joins("coreinit", k_list);
}  // namespace

void timers_due(u64) {}
u64 timers_next() { return ~0ull; }
void alarms_start() { for (u32 k = 0; k < CORES; k++) system_thread("alarms", alarm_next, 0, 1 << k); }
