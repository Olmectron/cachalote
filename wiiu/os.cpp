// Cafe's threads: three processors, each with the thread of the highest priority that may run on it. A thread stops being its processor's at one of
// the system's calls, or at the end of a slice when a more urgent one is ready. Each of the host's threads that calls run_until has some of the three,
// by turns, and all may run at once: everything of the system's is touched with its one lock taken (plat_lock), and the programs' code runs without it.
#include <algorithm>
#include <atomic>
#include <map>

#include "cafe.h"

Core g_cores[CORES];
Thread *g_now;
thread_local Thread *g_mine;
bool g_quick;
u32 code_room(u32 words);
void timers_due(u64 t);
u64 timers_next();

namespace {
constexpr u32 SLICE = 20000, PER_TICK = 20;  // cycles
std::vector<Thread *> threads;
u64 order, slice_start;  // slice_start: with g_quick, the time when this slice began
std::atomic<u32> resting;  // the processors with nothing to do, whose host's thread sleeps
u32 rests_as[CORES];       // the first of those the same thread has
u16 next_id = 1;
u32 memory_next, memory_end, chip_seen;
}  // namespace

void system_memory(u32 from, u32 size) { memory_next = from, memory_end = from + size; }
u32 system_alloc(u32 size, u32 align) {
    const u32 a = (memory_next + align - 1) & ~(align - 1);
    if (a + size > memory_end) { LOG("[system] its own memory is full\n"); return memory_next; }
    memory_next = a + size, memset(g_mem + a, 0, size);
    return a;
}

u64 plat_ticks();  // the clock's
extern std::atomic<u32> g_chip_done;  // latte.h
constexpr u32 CHIP_KEY = 0xF1E1D100;
static u64 now_of(const Cpu *c) { return g_quick ? slice_start + (c ? (u32)(c->slice - c->cycles) / PER_TICK : 0) : plat_ticks(); }
u64 now() { return now_of(g_mine ? &g_mine->cpu : nullptr); }
u32 sys_timebase_low(Cpu &c) { return (u32)now_of(&c); }
u32 sys_timebase_high(Cpu &c) { return now_of(&c) >> 32; }
void sys_set_timebase(Cpu &, u32, bool) {}
u32 sys_decrementer(Cpu &) { return 0x7FFFFFFF; }
void sys_set_decrementer(Cpu &, u32) {}
void sys_check_interrupts(Cpu &) {}
void sys_locked_dma(Cpu &) {}
void sys_page_tables(Cpu &) {}
double sys_shape(Cpu &, u32) { return 1; }
void sys_syscall(Cpu &c) { c.pc += 4; }
void sys_code_changed(Cpu &, u32) {}
void sys_code_forgotten(Cpu &) {}
void sys_gather_reset(Cpu &) {}
void sys_illegal(Cpu &c, u32 inst) {
    char s[200];
    snprintf(s, sizeof s, "The program did something it can't: %08x at %08x, called from %08x.", inst, c.pc, c.lr);
    if (g_cafe.why.empty()) g_cafe.why = s, LOG("[program] %s\n", s);
    for (u32 k = 0; k < 32; k += 8) LOG("  r%-2u %08x %08x %08x %08x %08x %08x %08x %08x\n", k, c.gpr[k], c.gpr[k + 1], c.gpr[k + 2], c.gpr[k + 3], c.gpr[k + 4], c.gpr[k + 5], c.gpr[k + 6], c.gpr[k + 7]);
    g_cafe.exited = true, c.cycles = 0;
}

// ---- who runs
static void call_for(const Thread *t) {  // it can run: if a processor of its own has nothing to do, that one looks
    const u32 who = t->affinity & resting.load(std::memory_order_relaxed);
    if (!who || t->on || t->os->suspended > 0) return;
    const u32 k = rests_as[std::countr_zero(who)];
    for (u32 j = 0; j < CORES; j++) if (rests_as[j] == k) resting.fetch_and(~(1u << j), std::memory_order_relaxed);
    plat_call(k);
}
static void stop_running(Thread *t, Thread::State s) {
    if (t->state == Thread::RUNNING) g_cores[t->core].now = nullptr;
    t->state = s, t->since = ++order;
    if (t->os) t->os->state = s == Thread::READY ? 1 : s == Thread::WAITING ? 4 : s == Thread::OVER ? 8 : 0;
    if (s == Thread::READY) call_for(t);
}
void switch_soon() { if (g_now) g_now->cpu.cycles = 0; }
void wait(u32 key, u64 until) {
    g_now->key = key, g_now->until = until, g_now->late = false, g_now->again = true;
    stop_running(g_now, Thread::WAITING), switch_soon();
}
void sleep_until(u64 when) {
    g_now->key = 0, g_now->until = when ? when : 1, g_now->late = false;
    stop_running(g_now, Thread::WAITING), switch_soon();
}
u32 wake(u32 key, u32 most, u32 word) {
    u32 n = 0;
    while (n < most) {
        Thread *best = nullptr;
        for (Thread *t : threads) if (t->state == Thread::WAITING && t->key == key && key && (!best || t->os->priority < best->os->priority || (t->os->priority == best->os->priority && t->since < best->since))) best = t;
        if (!best) break;
        best->key = 0, best->until = 0, best->word = word, stop_running(best, Thread::READY), n++;
    }
    if (n) switch_soon();
    return n;
}
static Thread *pick(u32 core) {
    Core &c = g_cores[core];
    if (c.now && c.quiet) return c.now;
    Thread *best = nullptr;
    for (Thread *t : threads)
        if (t->state == Thread::READY && !t->on && t->os->suspended <= 0 && t->affinity >> core & 1 && (!best || t->os->priority < best->os->priority || (t->os->priority == best->os->priority && t->since < best->since))) best = t;
    if (c.now) {
        if (!best || c.now->os->priority <= best->os->priority) return c.now;
        Thread *const old = c.now;
        stop_running(old, Thread::READY), old->since = 0;  // (it had to stop: it's first among its equals)
    }
    if (best) c.now = best, best->state = Thread::RUNNING, best->core = core, best->os->state = 2;
    return best;
}

bool g_count_places;
static std::map<u32, u32> g_places[CORES];  // where each processor's slices begin
// The calls made, for the translated code's returns: one for each processor (code_init has how it's laid out)
static u64 *ring_of(u32 core) {
    static u64 *rings[CORES];
    if (!core) return g_cafe.code.ring;
    if (!rings[core]) {
        u8 *const room = (u8 *)calloc(1, 3 * 8192);
        rings[core] = (u64 *)(((uintptr_t)room + 8191) & ~(uintptr_t)8191) + 1024, memset(rings[core], 0xFF, 4096), rings[core][-2] = ~0ull;
    }
    return rings[core];
}
// With the lock taken, but not while the program's code runs. False: it did nothing but wait for something in the memory to change
static bool run_slice(Thread *t) {
    Cpu &c = t->cpu;
    c.slice = c.cycles = SLICE;
    if (g_count_places) g_places[t->core][c.pc]++;
    if (u64 *const r = ring_of(t->core); c.ring != r) c.ring = c.ring_at = r;
    g_mine = t, t->on = true, plat_unlock();
#ifdef __aarch64__
    while (c.cycles > 0) {
        c.pages = g_cafe.code.pages, c.code = g_cafe.code.rx;
        if (!code_at(g_cafe.code, c.pc)) {
            plat_lock();
            const bool made = c.pc >= CODE_BASE && c.pc < MEM2_END && !(c.pc & 3) && (code_at(g_cafe.code, c.pc) || translate_from(g_cafe.code, g_mem, c.pc));
            plat_unlock();
            if (!made) { sys_illegal(c, 0); break; }
        }
        code_run(g_cafe.code, c);
    }
#else
    while (c.cycles > 0) {
        if (c.pc < CODE_BASE || c.pc >= MEM2_END) { sys_illegal(c, 0); break; }
        ppc_step(c, *at<b32>(c.pc)), c.cycles--;
    }
#endif
    plat_lock(), t->on = false, g_mine = nullptr;
    g_cores[t->core].cycles += c.slice - std::max(c.cycles, 0);
    if (t->state == Thread::READY) call_for(t);  // (it couldn't go anywhere else until now)
    return t->state == Thread::READY && t->gave_way ? t->gave_way < 32 : t->state != Thread::RUNNING || c.cycles != -1;
}
static void look_at_chip() { if (const u32 d = g_chip_done.load(std::memory_order_acquire); d != chip_seen) chip_seen = d, wake(CHIP_KEY), gx2_passed(); }
void chip_is_done() {  // (a host's thread of the chip's: it mustn't wait for the lock, for who has it may be waiting for the chip)
    if (!resting.load(std::memory_order_relaxed) || !plat_try_lock()) return;
    look_at_chip(), plat_unlock();
}

void run_until(u64 end, u32 cores) {
    plat_lock();
    for (u32 k = 0; k < CORES; k++) if (cores >> k & 1) rests_as[k] = std::countr_zero(cores);
    while (!g_cafe.exited) {
        const u64 t = now();
        if (t >= end) break;
        for (Thread *x : threads) if (x->state == Thread::WAITING && x->until && x->until <= t) x->late = x->key, x->key = 0, x->until = 0, stop_running(x, Thread::READY);
        timers_due(t);
        look_at_chip();
        bool any = false, useful = g_quick;
        for (u32 k = 0; k < CORES && !g_cafe.exited; k++) if (cores >> k & 1) if (Thread *x = pick(k)) any = true, useful |= run_slice(x);
        if (g_quick) {
            if (any) { slice_start += SLICE / PER_TICK; continue; }
            u64 next = std::min(end, timers_next());
            for (const Thread *x : threads) if (x->state == Thread::WAITING && x->until) next = std::min(next, x->until);
            slice_start = std::max(next, slice_start + 1);
        } else if (!any || !useful) {
            u64 next = std::min(end, any ? t + ms(1) / 32 : timers_next());
            if (!any) for (const Thread *x : threads) if (x->state == Thread::WAITING && x->until) next = std::min(next, x->until);
            if (next > t) resting.fetch_or(cores), plat_rest(std::countr_zero(cores), std::min(next - t, ms(1))), resting.fetch_and(~cores);
        }
    }
    plat_unlock();
}

// ---- one of the program's functions called from one of ours
static void (*g_thens[32])(Cpu &, u32);
static void called(Cpu &c) {
    const b32 *const f = at<b32>(c.gpr[1]);
    const u32 lr = f[2], then = f[3], kept = f[4];
    c.gpr[1] = f[0], c.lr = lr, g_thens[then](c, kept), go_to(c, lr);
}
void call_then(Cpu &c, u32 fn, void (*then)(Cpu &, u32), u32 kept) {
    u32 k = 0;
    while (g_thens[k] && g_thens[k] != then) k++;
    g_thens[k] = then;
    const u32 sp = c.gpr[1] - 32;
    b32 *const f = at<b32>(sp);
    f[0] = c.gpr[1], f[1] = 0, f[2] = c.lr, f[3] = k, f[4] = kept;
    c.gpr[1] = sp, c.lr = stub_of(called, "a function called by ours is over"), go_to(c, fn);
}

// ---- threads
Thread *system_thread(const char *name, void (*next)(Cpu &), u32 priority, u32 affinity);
struct Buried { u32 fn, os, stack; };
static std::vector<Buried> buried;  // threads that are over and whose memory the program has a function to take back
constexpr u32 BURIED_KEY = 0xF1E1D100;
static void bury_next(Cpu &c) {     // (on a thread of the system's: a stack can't be given back by who's on it)
    if (buried.empty()) return wait(BURIED_KEY);
    const Buried b = buried.front();
    buried.erase(buried.begin()), c.gpr[0] = b.fn, c.gpr[3] = b.os, c.gpr[4] = b.stack;
}
static void gone(OSThread *t) {
    static bool any;
    if (!t->deallocator) return;
    if (!std::exchange(any, true)) system_thread("the threads' memory", bury_next, 16, 2);
    buried.push_back({t->deallocator, ea(t), t->stack_end}), t->deallocator = 0, wake(BURIED_KEY);
}
static void end_thread(Thread *x) {
    OSThread *t = x->os;
    stop_running(x, Thread::OVER), switch_soon(), wake(ea(t->join));
    if (t->attr & 8) x->state = Thread::FREE, gone(t);
}
static void thread_cleaned(Cpu &) { end_thread(g_now); }
static void thread_over(Cpu &c) {
    OSThread *t = g_now->os;
    t->exit_value = c.gpr[3];
    if (const u32 f = std::exchange(t->cleanup, 0u); f) return c.gpr[3] = ea(t), c.gpr[4] = t->stack_end, c.lr = stub_of(thread_cleaned, "a thread's cleaning is over"), go_to(c, f);
    end_thread(g_now);
}
static std::vector<std::pair<u32, u32>> spare_copies;  // of a module's thread_local things, of threads that ended: whose, where
static Thread *thread_of(u32 os) {
    for (Thread *t : threads) if (t->os && ea(t->os) == os && t->state != Thread::FREE) return t;
    return nullptr;
}
Thread *new_thread(u32 os, u32 entry, u32 a, u32 b, u32 stack_top, u32 priority, u32 affinity, bool runs) {
    Thread *t = nullptr;
    for (Thread *x : threads) if (x->os && ea(x->os) == os && x->on) x->os = at<OSThread>(system_alloc(sizeof(OSThread))), x->state = Thread::FREE;  // (its last slice isn't over)
    for (Thread *x : threads) if (!x->on && (x->state == Thread::FREE || ea(x->os) == os)) { t = x; break; }
    if (!t) threads.push_back(t = new Thread);
    else {
        for (u32 k = 0; k < t->own.size(); k++) if (t->own[k]) spare_copies.push_back({k + 1, t->own[k]});
        *t = Thread{};
    }
    OSThread *o = at<OSThread>(os);
    memset(o, 0, sizeof *o);
    o->tag = 0x74487244, o->state = 1, o->attr = affinity & 15, o->id = next_id++, o->suspended = !runs, o->priority = o->base_priority = priority;
    o->stack_top = stack_top, o->entry = entry;
    t->os = o, t->affinity = affinity & 7 ? affinity & 7 : 7, t->state = Thread::READY, t->since = ++order;
    Cpu &c = t->cpu;
    c.mem = g_mem, c.rare = ppc_rare;
    c.read = [](Cpu *c, u32 a, u32) { LOG("[memory] nothing to read at %08x, from about %08x\n", a, c->lr); return 0u; };
    c.write = [](Cpu *c, u32 a, u64, u32) { LOG("[memory] nothing to write at %08x, from about %08x\n", a, c->lr); };
    const u32 sp = (stack_top & ~7u) - 16;
    *at<b32>(sp) = 0, *at<b32>(sp + 4) = 0;
    c.gpr[1] = sp, c.gpr[2] = g_cafe.sda2, c.gpr[13] = g_cafe.sda, c.gpr[3] = a, c.gpr[4] = b, c.pc = entry, c.lr = stub_of(thread_over, "a thread's end");
    c.msr = MSR_FP | MSR_EE | MSR_PR, c.fpscr = 4;
    for (u32 k = 2; k < 8; k++) c.gqr[k] = std::array<u32, 6>{0x00040004, 0x00050005, 0x00060006, 0x00070007, 0, 0}[k - 2];
    return t;
}
u32 assembled_loop(u32 next) {
    const u32 to = code_room(8), w[8] = {0x3D800000 | next >> 16, 0x618C0000 | (next & 0xFFFF), 0x7D8903A6, 0x4E800421, 0x7C0903A6, 0x4E800421, 0x4BFFFFE8, 0};
    for (u32 k = 0; k < 8; k++) *at<b32>(to + 4 * k) = w[k];
    return to;
}
Thread *system_thread(const char *name, void (*next)(Cpu &), u32 priority, u32 affinity) {
    const u32 os = system_alloc(sizeof(OSThread)), stack = system_alloc(0x8000), n = system_alloc(32);
    strncpy(at<char>(n), name, 31);
    Thread *t = new_thread(os, assembled_loop(stub_of(next, name)), 0, 0, stack + 0x8000, priority, affinity, true);
    return t->os->name = n, t;
}

namespace {
struct MessageQueue { b32 tag, name, a, send[4], receive[4], messages, size, first, used; };
struct Message { b32 v[4]; };
struct Event { b32 tag, name, a, value, queue[4], kind; };
struct Mutex { b32 tag, name, a, queue[4], owner, count, link[2]; };
struct Condition { b32 tag, name, a, queue[4]; };
struct Semaphore { b32 tag, name, a; bs32 count; b32 queue[4]; };
struct Rendezvous { b32 there[3], a; };
static_assert(sizeof(Rendezvous) == 16);  // (programs have them one after another)
struct SpinLock { b32 owner, a, count, b; };
struct FastMutex { b32 tag, name, a, queue[4], owner, count, link[2]; };
static_assert(sizeof(MessageQueue) == 0x3C && sizeof(Event) == 0x24 && sizeof(Mutex) == 0x2C);

u32 me() { return ea(g_now->os); }
u64 until_of(u64 t) { return (s64)t < 0 ? 0 : now() + t; }

s32 OSCreateThread(OSThread *t, u32 entry, u32 argc, u32 argv, u32 stack, u32 size, s32 priority, u32 attr) {
    const u32 where = attr & 7 ? attr : attr | 1u << g_now->core;
    Thread *x = new_thread(ea(t), entry, argc, argv, stack, priority, where, false);
    x->os->stack_end = stack - size, *at<b32>(stack - size) = 0xDEADBABE;
    LOG("[threads] %08x: from %08x, priority %d, on %x, by %08x\n", ea(t), entry, priority, attr, g_now->cpu.lr);
    return 1;
}
void runs_again(OSThread *t) { if (Thread *x = thread_of(ea(t)); x && x->state == Thread::READY) call_for(x); switch_soon(); }
s32 OSResumeThread(OSThread *t) {
    const s32 old = t->suspended;
    if (old > 0) t->suspended = old - 1;
    if (old == 1) runs_again(t);
    return old;
}
// Another's end is where it is by now, unless it said it isn't to be: then it's when it says it may, or asks
void OSCancelThread(Cpu &c, OSThread *t) {
    Thread *x = thread_of(ea(t));
    if (!x || x->state == Thread::OVER) return;
    if (x->stays) { x->goes = true; return; }
    if (x == g_now) return c.gpr[3] = -1, thread_over(c);
    t->exit_value = -1, t->suspended = 0, x->key = 0, x->until = 0, end_thread(x);
}
void OSTestThreadCancel(Cpu &c) { if (std::exchange(g_now->goes, false)) c.gpr[3] = -1, thread_over(c); }
u32 OSSetThreadCancelState(Cpu &c, u32 may) {
    const bool was = !std::exchange(g_now->stays, !may);
    if (may && g_now->goes) OSTestThreadCancel(c);
    return was;
}
u32 OSSetThreadCleanupCallback(OSThread *t, u32 f) { return std::exchange(t->cleanup, f); }
u32 OSSetThreadDeallocator(OSThread *t, u32 f) { return std::exchange(t->deallocator, f); }
s32 OSCreateThreadType(OSThread *t, u32 entry, u32 argc, u32 argv, u32 stack, u32 size, s32 priority, u32 attr, u32) { return OSCreateThread(t, entry, argc, argv, stack, size, priority, attr); }
void OSGetActiveThreadLink(OSThread *, b32 *to) { to[0] = to[1] = 0; }
u32 OSGetUserStackPointer(OSThread *t) { Thread *x = thread_of(ea(t)); return x ? x->cpu.gpr[1] : 0; }
// how much of its stack a thread has used: what it hasn't still has our mark
constexpr u32 UNUSED = 0xFEFEFEFE;
u32 OSSetThreadStackUsage(OSThread *t) {
    if (!t) t = g_now->os;
    Thread *x = thread_of(ea(t));
    for (u32 a = t->stack_end + 4, end = (x ? x->cpu.gpr[1] : (u32)t->stack_top) - 256; x && a < end; a += 4) *at<b32>(a) = UNUSED;
    return t->attr |= 0x20, 1;
}
void OSClearThreadStackUsage(OSThread *t) { if (!t) t = g_now->os; t->attr &= ~0x20; }
s32 OSCheckThreadStackUsage(OSThread *t) {
    u32 a = t->stack_end + 4;
    while (t->attr & 0x20 && a < t->stack_top && *at<b32>(a) == UNUSED) a += 4;
    return t->attr & 0x20 ? t->stack_top - a : -1;
}
s32 OSContinueThread(OSThread *t) { const s32 old = t->suspended; return t->suspended = 0, runs_again(t), old; }
s32 OSSuspendThread(OSThread *t) {
    const s32 old = t->suspended;
    t->suspended = old + 1;
    if (Thread *x = thread_of(ea(t)); x && x->state == Thread::RUNNING) stop_running(x, Thread::READY), switch_soon();
    return old;
}
void OSExitThread(Cpu &c, u32) { thread_over(c); }
s32 OSJoinThread(OSThread *t, b32 *value) {
    Thread *x = thread_of(ea(t));
    if (!x) return t->state == 8 || t->state == 0;
    if (x->state != Thread::OVER) return wait(ea(t->join)), 0;
    if (value) *value = t->exit_value;
    x->state = Thread::FREE, t->state = 0, gone(t);
    return 1;
}
void OSDetachThread(OSThread *t) { t->attr |= 8; if (Thread *x = thread_of(ea(t)); x && x->state == Thread::OVER) x->state = Thread::FREE, gone(t); }
s32 OSIsThreadTerminated(OSThread *t) { return t->state == 8 || t->state == 0; }
s32 OSIsThreadSuspended(OSThread *t) { return t->suspended > 0; }
s32 OSSetThreadPriority(OSThread *t, s32 p) { return t->priority = t->base_priority = p, switch_soon(), 1; }
s32 OSGetThreadPriority(OSThread *t) { return t->base_priority; }
s32 OSSetThreadAffinity(OSThread *t, u32 a) {
    t->attr = (t->attr & ~7) | (a & 7);
    if (Thread *x = thread_of(ea(t))) {
        x->affinity = a & 7;
        if (x->state == Thread::RUNNING && !(a >> x->core & 1)) stop_running(x, Thread::READY), switch_soon();
    }
    return 1;
}
u32 OSGetThreadAffinity(OSThread *t) { return t->attr & 7; }
void OSSetThreadName(OSThread *t, u32 name) { t->name = name; LOG("[threads] %08x is \"%s\"\n", ea(t), text(at<char>(name)).c_str()); }
u32 OSGetThreadName(OSThread *t) { return t->name; }
void OSSetThreadSpecific(u32 k, u32 v) { if (k < 16) g_now->os->specific[k] = v; }
u32 OSGetThreadSpecific(u32 k) { return k < 16 ? (u32)g_now->os->specific[k] : 0; }
OSThread *OSGetCurrentThread() { return g_mine->os; }
u32 OSGetDefaultThread(u32 core) {
    static u32 at0[3];
    if (core > 2) return 0;
    if (!at0[core]) {
        at0[core] = system_alloc(sizeof(OSThread));
        const u32 stack = system_alloc(0x10000);
        new_thread(at0[core], 0, 0, 0, stack + 0x10000, 16, 1 << core, false)->os->stack_end = stack;
    }
    return at0[core];
}
s32 OSRunThread(OSThread *t, u32 entry, u32 argc, u32 argv) { return new_thread(ea(t), entry, argc, argv, t->stack_top, t->base_priority, t->attr, true), switch_soon(), 1; }
u32 OSGetCoreId() { return g_mine->core; }
u32 OSGetCoreCount() { return CORES; }
u32 OSGetMainCoreId() { return 1; }
u32 OSIsMainCore() { return g_now->core == 1; }
// (Who waits so for something, the chip say, does it thousands of times in a picture's time: it's known by its place and by how little it does)
void OSYieldThread() {
    Thread &t = *g_now;
    t.gave_way = t.cpu.lr == t.gives_at && t.cpu.slice - t.cpu.cycles < 400 ? t.gave_way + 1 : 0, t.gives_at = t.cpu.lr;
    stop_running(&t, Thread::READY), switch_soon();
}
void OSSleepTicks(u64 t) { sleep_until(now() + t); }
s32 OSSetThreadRunQuantum(OSThread *, u32) { return 1; }
s32 OSCheckActiveThreads() { return (s32)threads.size(); }
u32 OSGetStackPointer(Cpu &c) { return c.gpr[1]; }

u32 OSDisableInterrupts() { return !std::exchange(g_cores[g_now->core].quiet, true); }
u32 OSRestoreInterrupts(u32 on) { return !std::exchange(g_cores[g_now->core].quiet, !on); }
u32 OSEnableInterrupts() { return !std::exchange(g_cores[g_now->core].quiet, false); }
u32 OSIsInterruptEnabled() { return !g_cores[g_now->core].quiet; }

void OSInitThreadQueue(b32 *q) { memset(q, 0, 16); }
void OSInitThreadQueueEx(b32 *q, u32 parent) { memset(q, 0, 16), q[2] = parent; }
void OSSleepThread(b32 *q) {
    g_now->key = ea(q), g_now->until = 0, g_now->late = false;  // (its call is over when it's woken)
    stop_running(g_now, Thread::WAITING), switch_soon();
}
void OSWakeupThread(b32 *q) { wake(ea(q)); }

void OSInitMutex(Mutex *m) { memset(m, 0, sizeof *m), m->tag = 0x6D557458; }
void OSInitMutexEx(Mutex *m, u32 name) { OSInitMutex(m), m->name = name; }
constexpr u32 SIGNALLED = 0xC0D;  // it was waiting for a condition, which came: what's left is to have its lock again
static void let_go(Mutex *m) { m->owner = 0, m->count = 0, wake(ea(m->queue), 1, SIGNALLED); }
void OSLockMutex(Mutex *m) {
    if (m->owner && m->owner != me()) return wait(ea(m->queue));
    m->owner = me(), m->count += 1, g_now->word = 0;
}
s32 OSTryLockMutex(Mutex *m) { return m->owner && m->owner != me() ? 0 : (m->owner = me(), m->count += 1, 1); }
void OSUnlockMutex(Mutex *m) {
    if (m->owner != me() || !m->count) return;
    m->count -= 1;
    if (!m->count) let_go(m);
}
void OSInitCond(Condition *x) { memset(x, 0, sizeof *x), x->tag = 0x634E6456; }
void OSWaitCond(Condition *x, Mutex *m) {
    static std::map<u32, u32> times;  // that who waits had taken the lock, if more than one
    if (g_now->word == SIGNALLED) {   // (the lock may be somebody else's still: whoever lets it go says the same word, or it would begin to wait again, for nobody)
        if (m->owner && m->owner != me()) return wait(ea(m->queue));
        g_now->word = 0, m->owner = me(), m->count = 1;
        if (const auto t = times.find(me()); t != times.end()) m->count = t->second, times.erase(t);
        return;
    }
    if (m->count > 1) times[me()] = m->count;
    g_now->word = 0, let_go(m), wait(ea(x->queue));
}
void OSSignalCond(Condition *x) { wake(ea(x->queue), ~0u, SIGNALLED); }
void OSInitSemaphore(Semaphore *s, s32 n) { memset(s, 0, sizeof *s), s->tag = 0x73506852, s->count = n; }
s32 OSWaitSemaphore(Semaphore *s) { if (s->count <= 0) return wait(ea(s->queue)), 0; const s32 n = s->count; return s->count = n - 1, n; }
s32 OSTryWaitSemaphore(Semaphore *s) { const s32 n = s->count; if (n > 0) s->count = n - 1; return n; }
s32 OSSignalSemaphore(Semaphore *s) { const s32 n = s->count; return s->count = n + 1, wake(ea(s->queue), 1), n; }

void OSInitEvent(Event *e, u32 value, u32 kind) { memset(e, 0, sizeof *e), e->tag = 0x65566E54, e->value = value, e->kind = kind; }
void OSInitEventEx(Event *e, u32 value, u32 kind, u32 name) { OSInitEvent(e, value, kind), e->name = name; }
// (whoever is woken goes on even if the event is taken back at once)
void OSSignalEvent(Event *e) { if (!e->value && !(wake(ea(e->queue), e->kind ? 1 : ~0u, 1) && e->kind)) e->value = 1; }
void OSSignalEventAll(Event *e) { if (!e->value && !(wake(ea(e->queue), ~0u, 1) && e->kind)) e->value = 1; }
void OSResetEvent(Event *e) { e->value = 0; }
void OSWaitEvent(Event *e) { if (std::exchange(g_now->word, 0)) return; if (!e->value) return wait(ea(e->queue)); if (e->kind) e->value = 0; }
s32 OSWaitEventWithTimeout(Event *e, u64 t) {
    if (std::exchange(g_now->word, 0)) return g_now->late = false, 1;
    if (e->value) { if (e->kind) e->value = 0; return g_now->late = false, 1; }
    if (std::exchange(g_now->late, false)) return 0;
    if (!t) return 0;
    return wait(ea(e->queue), now() + t), 0;
}

void OSInitMessageQueue(MessageQueue *q, b32 *messages, s32 size) { memset(q, 0, sizeof *q), q->tag = 0x6D536751, q->messages = ea(messages), q->size = size; }
void OSInitMessageQueueEx(MessageQueue *q, b32 *messages, s32 size, u32 name) { OSInitMessageQueue(q, messages, size), q->name = name; }
s32 OSSendMessage(MessageQueue *q, const Message *m, u32 how) {
    if (q->used >= q->size) return how & 1 ? wait(ea(q->send)), 0 : 0;
    u32 n;
    if (how & 2) n = (q->first + q->size - 1) % q->size, q->first = n;
    else n = (q->first + q->used) % q->size;
    at<Message>(q->messages)[n] = *m, q->used += 1, g_now->told = ea(q), wake(ea(q->receive), 1);
    return 1;
}
s32 OSReceiveMessage(MessageQueue *q, Message *m, u32 how) {
    if (!q->used) return g_now->rounds = 0, how & 1 ? wait(ea(q->receive)), 0 : 0;
    if (m) *m = at<Message>(q->messages)[q->first];
    q->first = (q->first + 1) % q->size, q->used -= 1, wake(ea(q->send), 1);
    // A thread that lives by what it tells itself is only looking whether something's come: there it has a processor's idle time for that, here all are one
    if (std::exchange(g_now->told, 0) == ea(q) && ++g_now->rounds > 3) sleep_until(now() + ms(1));
    return 1;
}
s32 OSPeekMessage(MessageQueue *q, Message *m) { if (!q->used) return 0; if (m) *m = at<Message>(q->messages)[q->first]; return 1; }
u32 OSGetSystemMessageQueue() { static u32 q; if (!q) q = system_alloc(sizeof(MessageQueue)), OSInitMessageQueue(at<MessageQueue>(q), at<b32>(system_alloc(16 * 16)), 16); return q; }

void OSInitRendezvous(Rendezvous *r) { memset(r, 0, sizeof *r); }
s32 OSWaitRendezvousWithTimeout(Rendezvous *r, u32 cores, u64 t) {
    if (!r->there[g_now->core]) r->there[g_now->core] = 1, wake(ea(r));  // (woken, it asks again: that's no news for the others)
    for (u32 k = 0; k < CORES; k++) if (cores >> k & 1 && !r->there[k]) {
        if (std::exchange(g_now->late, false)) return 0;
        return wait(ea(r), until_of(t)), 0;
    }
    return g_now->late = false, 1;
}
s32 OSWaitRendezvous(Rendezvous *r, u32 cores) { return OSWaitRendezvousWithTimeout(r, cores, ~0ull); }

void OSInitCondEx(Condition *x, u32 name) { OSInitCond(x), x->name = name; }
void OSInitSemaphoreEx(Semaphore *s, s32 n, u32 name) { OSInitSemaphore(s, n), s->name = name; }
s32 OSGetSemaphoreCount(Semaphore *s) { return s->count; }

void OSInitSpinLock(SpinLock *l) { memset(l, 0, sizeof *l); }
s32 OSAcquireSpinLock(SpinLock *l) { if (l->owner && l->owner != me()) return wait(ea(l)), 0; return l->owner = me(), l->count += 1, 1; }
s32 OSTryAcquireSpinLock(SpinLock *l) { return l->owner && l->owner != me() ? 0 : (l->owner = me(), l->count += 1, 1); }
s32 OSTryAcquireSpinLockWithTimeout(SpinLock *l, u64 t) {
    if (l->owner && l->owner != me()) return std::exchange(g_now->late, false) || !t ? 0 : (wait(ea(l), now() + t), 0);
    return g_now->late = false, l->owner = me(), l->count += 1, 1;
}
s32 OSReleaseSpinLock(SpinLock *l) { if (l->owner == me()) { l->count -= 1; if (!l->count) l->owner = 0, wake(ea(l), 1); } return 1; }

// what each thread has of its own, by module, and what's kept of an exception on its way
u32 __tls_get_addr(const b32 *what) {
    const u32 k = what[0] - 1;
    std::vector<u32> &own = g_now->own;
    if (k >= 64) return 0;
    if (own.size() <= k) own.resize(k + 1);
    if (!own[k]) {
        const auto f = std::find_if(spare_copies.begin(), spare_copies.end(), [&](const auto &x) { return x.first == k + 1; });
        u32 old = 0;
        if (f != spare_copies.end()) old = f->second, spare_copies.erase(f);
        own[k] = thread_copy(k + 1, old);
    }
    return own[k] + what[1];
}
b32 *__get_eh_globals() { return &g_now->os->b[0]; }
b32 *__get_eh_mem_manage() { return &g_now->os->b[2]; }
b32 *__get_eh_init_block() { return &g_now->os->b[16]; }
b32 *__get_eh_store_globals() { return &g_now->os->b[32]; }
b32 *__get_eh_store_globals_tdeh() { return &g_now->os->b[64]; }

// the C library's own locks, one for all it has
b32 *c_lock() { static u32 m; if (!m) m = system_alloc(sizeof(Mutex)), OSInitMutex(at<Mutex>(m)); return at<b32>(m); }
void __ghsLock() { OSLockMutex((Mutex *)c_lock()); }
void __ghsUnlock() { OSUnlockMutex((Mutex *)c_lock()); }
b32 *__ghs_flock_ptr(u32) { return c_lock(); }
void __ghs_flock_file(u32) { __ghsLock(); }
void __ghs_funlock_file(u32) { __ghsUnlock(); }
void __ghs_flock_destroy(u32) {}
// (the system's memory, not the program's heap: one that has taken it all still gets them)
std::vector<u32> spare_locks;
void __ghs_mtx_init(b32 *to) {
    u32 m = 0;
    if (spare_locks.empty()) m = system_alloc(sizeof(Mutex), 8); else m = spare_locks.back(), spare_locks.pop_back();
    OSInitMutex(at<Mutex>(m)), *to = m;
}
void __ghs_mtx_dst(b32 *to) { if (*to) spare_locks.push_back(*to), *to = 0; }
void __ghs_mtx_lock(b32 *to) { OSLockMutex(at<Mutex>(*to)); }
void __ghs_mtx_unlock(b32 *to) { OSUnlockMutex(at<Mutex>(*to)); }
b32 *__gh_errno_ptr() { return &g_now->os->context[0xC0]; }
void __gh_set_errno(u32 e) { g_now->os->context[0xC0] = e; }
u32 __gh_get_errno() { return g_now->os->context[0xC0]; }

// A thread's stack isn't always one: places to go on at that keep what a call keeps, and functions called on another stack
struct Coroutine { b32 at, cr, gqr, stack, sda2, sda, gpr[18]; be<double> fpr[18], pair[18]; };
void OSInitCoroutine(Coroutine *k, u32 entry, u32 stack) { k->at = entry, k->stack = stack, k->sda2 = g_cafe.sda2, k->sda = g_cafe.sda; }
void OSSaveCoroutine(Cpu &c, Coroutine *k) {
    k->at = c.lr, k->cr = cr_pack(c), k->gqr = c.gqr[1], k->stack = c.gpr[1], k->sda2 = c.gpr[2], k->sda = c.gpr[13];
    for (u32 n = 0; n < 18; n++) k->gpr[n] = c.gpr[14 + n], k->fpr[n] = c.fpr[14 + n][0], k->pair[n] = c.fpr[14 + n][1];
    c.gpr[3] = 0;
}
void OSLoadCoroutine(Cpu &c, Coroutine *k, u32 result) {
    c.lr = k->at, cr_unpack(c, k->cr), c.gqr[1] = k->gqr, c.gpr[1] = k->stack, c.gpr[2] = k->sda2, c.gpr[13] = k->sda;
    for (u32 n = 0; n < 18; n++) c.gpr[14 + n] = k->gpr[n], c.fpr[14 + n][0] = k->fpr[n], c.fpr[14 + n][1] = k->pair[n];
    c.gpr[3] = result, go_to(c, c.lr);
}
void OSSwitchCoroutine(Cpu &c, Coroutine *from, Coroutine *to) { OSSaveCoroutine(c, from), OSLoadCoroutine(c, to, 1); }
void fiber_over(Cpu &c) { const u32 sp = c.gpr[1], lr = *at<b32>(sp + 8); c.gpr[1] = *at<b32>(sp), c.lr = lr, go_to(c, lr); }
void on_stack(Cpu &c, u32 entry, u32 stack) {
    const u32 sp = (stack & ~7u) - 16;
    *at<b32>(sp) = c.gpr[1], *at<b32>(sp + 4) = 0, *at<b32>(sp + 8) = c.lr;
    c.gpr[1] = sp, c.lr = stub_of(fiber_over, "what was called on another stack is over"), go_to(c, entry);
}
void OSSwitchFiber(Cpu &c, u32 entry, u32 stack) { on_stack(c, entry, stack); }
void OSSwitchFiberEx(Cpu &c, u32, u32, u32, u32, u32 entry, u32 stack) { on_stack(c, entry, stack); }  // (its four arguments are where they were)

const Export k_list[] = {
    OURS(OSCancelThread), OURS(OSSetThreadCancelState), OURS(OSSetThreadCleanupCallback), OURS(OSSetThreadDeallocator), OURS(OSCreateThreadType), NAMED("__OSCreateThreadType", OSCreateThreadType),
    OURS(OSGetActiveThreadLink), OURS(OSGetUserStackPointer), OURS(OSSetThreadStackUsage), OURS(OSClearThreadStackUsage), OURS(OSCheckThreadStackUsage), OURS(OSInitCondEx), OURS(OSInitSemaphoreEx),
    OURS(OSGetSemaphoreCount), OURS(OSTryAcquireSpinLockWithTimeout), NAMED("OSUninterruptibleSpinLock_TryAcquireWithTimeout", OSTryAcquireSpinLockWithTimeout),
    NAMED("OSFastCond_Init", OSInitCondEx), NAMED("OSFastCond_Wait", OSWaitCond), NAMED("OSFastCond_Signal", OSSignalCond), OURS(OSInitCoroutine), OURS(OSSaveCoroutine), OURS(OSLoadCoroutine),
    OURS(OSSwitchCoroutine), OURS(OSSwitchFiber), OURS(OSSwitchFiberEx),
    OURS(OSCreateThread), OURS(OSResumeThread), OURS(OSContinueThread), OURS(OSTestThreadCancel), OURS(OSSuspendThread), OURS(OSExitThread), OURS(OSJoinThread), OURS(OSDetachThread),
    OURS(OSIsThreadTerminated), OURS(OSIsThreadSuspended), OURS(OSSetThreadPriority), OURS(OSGetThreadPriority), OURS(OSSetThreadAffinity), OURS(OSGetThreadAffinity),
    OURS(OSSetThreadName), OURS(OSGetThreadName), OURS(OSSetThreadSpecific), OURS(OSGetThreadSpecific), OURS(OSGetCurrentThread), OURS(OSGetDefaultThread), OURS(OSRunThread),
    OURS(OSGetCoreId), OURS(OSGetCoreCount), OURS(OSGetMainCoreId), OURS(OSIsMainCore), OURS(OSYieldThread), OURS(OSSleepTicks), OURS(OSSetThreadRunQuantum),
    OURS(OSCheckActiveThreads), OURS(OSGetStackPointer), OURS(OSDisableInterrupts), OURS(OSRestoreInterrupts), OURS(OSEnableInterrupts), OURS(OSIsInterruptEnabled),
    OURS(OSInitThreadQueue), OURS(OSInitThreadQueueEx), OURS(OSSleepThread), OURS(OSWakeupThread), OURS(OSInitMutex), OURS(OSInitMutexEx), OURS(OSLockMutex),
    OURS(OSTryLockMutex), OURS(OSUnlockMutex), NAMED("OSFastMutex_Init", OSInitMutexEx), NAMED("OSFastMutex_Lock", OSLockMutex), NAMED("OSFastMutex_TryLock", OSTryLockMutex),
    NAMED("OSFastMutex_Unlock", OSUnlockMutex), OURS(OSInitCond), OURS(OSWaitCond), OURS(OSSignalCond), OURS(OSInitSemaphore), OURS(OSWaitSemaphore),
    OURS(OSTryWaitSemaphore), OURS(OSSignalSemaphore), OURS(OSInitEvent), OURS(OSInitEventEx), OURS(OSSignalEvent), OURS(OSSignalEventAll), OURS(OSResetEvent), OURS(OSWaitEvent),
    OURS(OSWaitEventWithTimeout), OURS(OSInitMessageQueue), OURS(OSInitMessageQueueEx), OURS(OSSendMessage), OURS(OSReceiveMessage), OURS(OSPeekMessage),
    OURS(OSGetSystemMessageQueue), OURS(OSInitRendezvous), OURS(OSWaitRendezvous), OURS(OSWaitRendezvousWithTimeout), OURS(OSInitSpinLock), OURS(OSAcquireSpinLock),
    OURS(OSTryAcquireSpinLock), OURS(OSReleaseSpinLock), NAMED("OSUninterruptibleSpinLock_Acquire", OSAcquireSpinLock), NAMED("OSUninterruptibleSpinLock_TryAcquire", OSTryAcquireSpinLock),
    NAMED("OSUninterruptibleSpinLock_Release", OSReleaseSpinLock), OURS(__ghsLock), OURS(__ghsUnlock), OURS(__ghs_flock_ptr), OURS(__ghs_flock_file), OURS(__ghs_funlock_file),
    OURS(__ghs_flock_destroy), OURS(__ghs_mtx_init), OURS(__ghs_mtx_dst), OURS(__ghs_mtx_lock), OURS(__ghs_mtx_unlock), OURS(__gh_errno_ptr), OURS(__gh_set_errno), OURS(__gh_get_errno),
    OURS(__tls_get_addr), OURS(__get_eh_globals), OURS(__get_eh_mem_manage), OURS(__get_eh_init_block), OURS(__get_eh_store_globals), OURS(__get_eh_store_globals_tdeh),
};
const Joins joins("coreinit", k_list);
}  // namespace
bool send_message(u32 queue, u32 a, u32 b, u32 c, u32 d) { Message m; m.v[0] = a, m.v[1] = b, m.v[2] = c, m.v[3] = d; return OSSendMessage(at<MessageQueue>(queue), &m, 0); }

void new_event(u32 at0) { OSInitEvent(at<Event>(at0), 0, 1); }
void signal_event(u32 at0) { OSSignalEvent(at<Event>(at0)); }

void start_program() {
    heaps_start(g_cafe.data_end, MEM2_END);
    alarms_start(), ax_start();
    const u32 os = system_alloc(sizeof(OSThread)), stack = system_alloc(g_cafe.stack, 64);
    const u32 name = system_alloc(64), argv = system_alloc(8);
    strcpy(at<char>(name), "program.rpx"), *at<b32>(argv) = name;
    u32 entry = g_cafe.entry;
    if (g_cafe.before || !g_cafe.first.empty()) {  // its own goes first with where the heaps are, r3 to r5, and what it leaves there is what there is from then on
        std::vector<u32> w;
        const auto load = [&](u32 r, u32 v) { w.insert(w.end(), {0x3C000000 | r << 21 | v >> 16, 0x60000000 | r << 21 | r << 16 | (v & 0xFFFF)}); };
        const auto call = [&](u32 to) { load(12, to), w.insert(w.end(), {0x7D8903A6, 0x4E800421}); };
        if (g_cafe.before) call(g_cafe.before), call(heaps_shared());
        for (const auto &[to, handle] : g_cafe.first) load(3, handle), load(4, 1), call(to);  // (then the modules it needs, each told it's loaded)
        load(12, stub_of(thread_over, "a thread's end")), w.push_back(0x7D8803A6), load(12, entry), w.insert(w.end(), {0x7D8903A6, 0x38600001}), load(4, argv), w.insert(w.end(), {0x4E800420, 0});
        entry = code_room(w.size());
        for (u32 k = 0; k < w.size(); k++) *at<b32>(entry + 4 * k) = w[k];
    }
    Thread *t = new_thread(os, entry, 1, argv, stack + g_cafe.stack, 16, 2, true);
    if (g_cafe.before) { const u32 h = heaps_shown(); for (u32 k = 0; k < 3; k++) t->cpu.gpr[3 + k] = h + 4 * k; }
    t->os->stack_end = stack;
}
void tell_time() {  // what each processor has done for each field since it was last told
    static u64 was[CORES], fields;
    const u64 n = std::max<u64>(g_cafe.fields - fields, 1);
    LOG("[time] %llu fields: %llu, %llu and %llu thousands of instructions in each\n", (unsigned long long)n, (unsigned long long)((g_cores[0].cycles - was[0]) / n / 1000),
        (unsigned long long)((g_cores[1].cycles - was[1]) / n / 1000), (unsigned long long)((g_cores[2].cycles - was[2]) / n / 1000));
    for (u32 k = 0; k < CORES; k++) was[k] = g_cores[k].cycles;
    fields = g_cafe.fields;
    for (u32 k = 0; k < CORES; k++) {
        std::vector<std::pair<u32, u32>> v;
        u32 all = 0;
        for (const auto &[a, n] : g_places[k]) v.push_back({n, a}), all += n;
        std::sort(v.rbegin(), v.rend());
        LOG("[time] processor %u, %u slices:", k, all);
        for (u32 j = 0; j < std::min<size_t>(v.size(), 14); j++) LOG(" %08x:%u", v[j].second, v[j].first);
        LOG("\n"), g_places[k].clear();
    }
}
void tell_threads() {
    const char *k[] = {"free", "ready", "running", "waiting", "over"};
    const char *stub_name(u32 pc);
    for (const Thread *t : threads) if (t->state != Thread::FREE)
        LOG("  %08x %-24s %-7s%s on %x at %08x %s from %08x, priority %d, waits for %08x\n", ea(t->os), t->os->name ? text(at<char>(t->os->name)).c_str() : "", k[t->state],
            t->os->suspended > 0 ? " (suspended)" : "", t->affinity, t->cpu.pc, stub_name(t->cpu.pc) ? stub_name(t->cpu.pc) : "", t->cpu.lr, (s32)t->os->priority, t->key);
}
