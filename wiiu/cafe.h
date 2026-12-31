// The Wii U: its programs' memory and threads, and its system, Cafe, whose functions are ours. docs/wiiu.md has the how and why.
// This is a program of its own (wiiu/ and src/ppc, src/disc, src/front), so that nothing here takes memory from the GameCube's and the Wii's.
#pragma once
#include <array>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "../src/ppc/cpu.h"
#include "../src/ppc/translate.h"

// ---- the program's memory, as its processor sees it: 32 bits, big endian
extern u8 *g_mem;
template <class T> T *at(u32 a) { return (T *)(g_mem + a); }
inline u32 ea(const void *p) { return p ? (u32)((const u8 *)p - g_mem) : 0; }
template <class T> struct be {
    T raw;
    be() = default;
    be(T v) : raw(turn(v)) {}  // (without it, `{v}` put v as it is here)
    static T turn(T v) {
        if constexpr (sizeof(T) == 1) return v;
        else if constexpr (sizeof(T) == 2) return std::bit_cast<T>(__builtin_bswap16(std::bit_cast<u16>(v)));
        else if constexpr (sizeof(T) == 4) return std::bit_cast<T>(__builtin_bswap32(std::bit_cast<u32>(v)));
        else return std::bit_cast<T>(__builtin_bswap64(std::bit_cast<u64>(v)));
    }
    operator T() const { return turn(raw); }
    be &operator=(T v) { raw = turn(v); return *this; }
    be &operator+=(T v) { return *this = *this + v; }
    be &operator-=(T v) { return *this = *this - v; }
};
using b16 = be<u16>;
using b32 = be<u32>;
using b64 = be<u64>;
using bs16 = be<s16>;
using bs32 = be<s32>;
using bf = be<float>;

// Where things are. The program's own code and data are where its file says
constexpr u32 STUBS = 0x01000000, STUBS_END = 0x01800000;    // our functions' places in the program's memory: two words each
constexpr u32 CODE_BASE = 0x02000000, DATA_BASE = 0x10000000, MEM2_END = 0x50000000;
constexpr u32 FG_BASE = 0xE0000000, FG_SIZE = 0x02800000, MEM1_BASE = 0xF4000000, MEM1_SIZE = 0x02000000, SHARED_BASE = 0xF8000000;
constexpr u32 TICKS = 62156250;                              // of its time base, a second
constexpr u32 CORES = 3;

// ---- its system's functions
struct Export { const char *name; void (*fn)(Cpu &); u32 size = 0; void (*data)(u32 at) = nullptr; bool floats = true; };  // size: of data, not a function; data: what's in it at first; floats: it has to do with floating point registers
struct Library { const char *name; const Export *list; u32 count; Library *next; };
extern Library *g_libraries;
struct Joins { Library l; template <u32 N> Joins(const char *name, const Export (&list)[N]) : l{name, list, N, g_libraries} { g_libraries = &l; } };
u32 import_of(const std::string &lib, const std::string &name, bool data);  // its place in the program's memory; one that's missing says so when it's called
u32 stub_of(void (*fn)(Cpu &), const char *name);                          // one that no library has

struct Rest {};  // the arguments that follow, however many: printf's
template <class T> T arg_of(Cpu &c, u32 &g, u32 &f) {
    const auto word = [&](u32 n) { return n < 8 ? c.gpr[3 + n] : (u32)*at<b32>(c.gpr[1] + 8 + 4 * (n - 8)); };
    if constexpr (std::is_same_v<T, Cpu &>) return c;
    else if constexpr (std::is_floating_point_v<T>) return (T)c.fpr[1 + f++][0];
    else if constexpr (std::is_pointer_v<T>) { const u32 a = word(g++); return a ? (T)(g_mem + a) : nullptr; }
    else if constexpr (sizeof(T) == 8) { g += g & 1; const u64 hi = word(g++); return (T)(hi << 32 | word(g++)); }
    else return (T)word(g++);
}
template <class R> void give(Cpu &c, R v) {
    if constexpr (std::is_floating_point_v<R>) c.fpr[1][0] = c.fpr[1][1] = v;
    else if constexpr (std::is_pointer_v<R>) c.gpr[3] = ea(v);
    else if constexpr (sizeof(R) == 8) c.gpr[3] = (u64)v >> 32, c.gpr[4] = (u32)v;
    else c.gpr[3] = (u32)v;
}
bool putting_off(const Cpu &c);  // the thread waits, and does the same call again when it's woken
template <class R, class... A> void call_ours(Cpu &c, R (*fn)(A...)) {
    [[maybe_unused]] u32 g = 0, f = 0;
    std::tuple<A...> a{arg_of<A>(c, g, f)...};  // (in braces: from left to right)
    if constexpr (std::is_void_v<R>) std::apply(fn, a);
    else { const R r = std::apply(fn, a); if (!putting_off(c)) give(c, r); }
}
template <auto fn> void ours(Cpu &c) { call_ours(c, fn); }
template <class R, class... A> constexpr bool has_floats(R (*)(A...)) { return std::is_floating_point_v<R> || ((std::is_floating_point_v<A> || std::is_same_v<A, Cpu &>) || ...); }
#define OURS(f) {#f, ours<f>, 0, nullptr, has_floats(f)}
#define NAMED(name, f) {name, ours<f>, 0, nullptr, has_floats(f)}
void go_to(Cpu &c, u32 pc);  // our function's call doesn't go back to who made it
void call_then(Cpu &c, u32 fn, void (*then)(Cpu &c, u32 kept), u32 kept);  // calls one of the program's, and `then` when it comes back: its answer is ours
std::string text(const char *p);  // null: nothing
std::string printed(Cpu &c, const char *format, u32 next, u32 next_float, u32 list = 0);  // the program's printf: its next argument's number; list: a va_list instead

// A button that's kept held counts again and again, if the program asks for it: after a while, and at each while from then on (its own bit among those held)
u64 now();
struct Repeat {
    u64 first = 0, each = 0, next = 0;
    static constexpr u32 BIT = 0x80000000;
    void every(float delay, float pulse) { first = delay > 0 ? (u64)(delay * TICKS) : 0, each = (u64)(pulse * TICKS); }
    u32 bit(u32 held, u32 pressed) {
        const u64 t = now();
        if (!first || !held) return 0;
        if (pressed) return next = t + first, BIT;
        if (!next || t < next) return 0;
        return next = each ? next + each : 0, BIT;
    }
};

// ---- threads
struct OSThread {
    b32 context[0xC8];                       // (not kept: a thread's registers are in Thread::cpu)
    b32 tag; u8 state, attr; b16 id;
    bs32 suspended, priority, base_priority; b32 exit_value;
    b32 a[9], queue, link[2], join[4], mutex, mutexes[3], active[2];
    b32 stack_top, stack_end, entry;         // (the stack starts at its higher end)
    b32 b[0x78], specific[16], c;
    b32 name, d, user_stack, cleanup, deallocator, e[51];
};
static_assert(offsetof(OSThread, tag) == 0x320 && offsetof(OSThread, queue) == 0x35C && offsetof(OSThread, stack_top) == 0x390 && offsetof(OSThread, specific) == 0x57C && offsetof(OSThread, name) == 0x5C0);
static_assert(sizeof(OSThread) == 0x6A0);
struct Thread {
    Cpu cpu{};
    OSThread *os = nullptr;
    enum State : u8 { FREE, READY, RUNNING, WAITING, OVER } state = FREE;
    u32 key = 0;          // what it waits for: an address, or anything told by one
    u64 until = 0;        // when it stops waiting, 0: never
    bool late = false;    // woken by the time
    u64 since = 0;        // for the turns of those with the same priority
    u32 affinity = 7;
    u32 core = 0;
    u32 word = 0;         // for whoever woke it to say something
    bool on = false;      // its code is running this moment on one of the host's threads, whatever its state is by now
    bool again = false, moved = false;  // its call is made again when it's woken; or it said itself where to go on
    u32 gave_way = 0, gives_at = 0;  // how many times in a row it has let the others go first at that place with next to nothing done
    u32 told = 0, rounds = 0;  // the queue it last sent to; its own messages it has received one after another
    std::vector<u32> own;      // where its copy of each module's thread_local things is, or 0
    struct Later { u32 lr, to; std::vector<std::pair<u32, u32>> calls; };
    std::vector<Later> later;  // a module it asked for has functions to be called before it has it
    bool stays = false, goes = false;  // it said it isn't to be ended by others; and one asked for its end meanwhile
};
struct Core { Thread *now = nullptr; bool quiet = false; u64 cycles = 0; };  // quiet: its interrupts are off: the thread stays
extern Core g_cores[CORES];
extern Thread *g_now;     // the one that called (with the lock taken: nobody's, otherwise)
extern thread_local Thread *g_mine;  // the one whose code this host's thread runs
// The one lock for all that's the system's: functions are called with it taken. The host's (pc.cpp, switch/main.cpp)
void plat_lock(), plat_unlock();
bool plat_try_lock();
void plat_rest(u32 who, u64 ticks);          // nothing to do for that long, or until somebody calls `who`; without the lock meanwhile
void plat_call(u32 who);
struct Apart {                               // what takes long and touches nothing of the system's: the others go on
    Thread *const who = g_now;
    Apart() { g_now = nullptr, plat_unlock(); }
    ~Apart() { plat_lock(), g_now = who; }
};
void wait(u32 key, u64 until = 0);           // the caller, and its call is made again when it's woken
u32 wake(u32 key, u32 most = ~0u, u32 word = 0);
void sleep_until(u64 when);                  // the caller; its call is over
Thread *new_thread(u32 os, u32 entry, u32 a, u32 b, u32 stack_top, u32 priority, u32 affinity, bool runs);
u32 new_system_thread(const char *name, const std::vector<u32> &code, u32 priority, u32 affinity);  // a small program of ours, with a stack
void switch_soon();                          // someone else may have to run on this core
void new_event(u32 at), signal_event(u32 at);  // of the program's: one that whoever waits for it takes, not signalled yet
u32 assembled_loop(u32 next);                // code that calls `next` for ever, and what it answers: r3 to r6 its arguments, r0 the function's address

// ---- time: of its time base, since it was turned on
u64 now();
constexpr u64 ms(u64 n) { return n * TICKS / 1000; }

// ---- the system, for who starts it
struct Files;
struct Pads;
struct Cafe {
    Code code;
    std::string save_folder, title_id, name;
    std::string shared_folder;   // what the games keep together
    std::string console_folder;  // what its owner has brought from their Wii U's memory (storage_mlc01), as it was there
    u32 entry = 0, sda = 0, sda2 = 0, stack = 0x10000, data_end = 0, argv = 0;
    u32 before = 0;               // its own function that shares the memory out before it begins, if it has one
    std::vector<std::pair<u32, u32>> first;  // the modules it brings that begin before it: where, and what each is told that it is
    bool exited = false;
    std::string why;              // it can't go on
    bool seen = false;            // the program turned the television on: what it draws is seen from there on
    u64 fields = 0;               // pictures' times of the screen: 59.94 a second
};
extern Cafe g_cafe;
extern bool g_trace;  // the system's calls are told
extern bool g_count_calls;  // and how many there are of each
void tell_calls(double pictures);
bool start_game(const std::string &path, const std::string &home, const std::string &saves, std::string &why);  // wiiu/start.cpp: all of it. saves: a folder that's there, or nothing: in home
// wiiu/rpx.cpp: the program, and what it brings beside it (.rpl)
bool load_program(const std::string &name, const std::vector<u8> &rpx, const std::vector<std::pair<std::string, std::vector<u8>>> &beside, std::string &why);
u32 module_handle(const std::string &name);                               // of one of its own or of the system's
std::vector<std::pair<u32, u32>> module_begins(const std::string &name);  // what has to be called before it's used, the first time: where, and its handle
u32 module_gives(const std::string &name, const std::string &what, bool data);
bool module_there(const std::string &name);
std::string module_at(u32 a, u32 &from);
u32 thread_copy(u32 module, u32 to);
void module_places(std::vector<u32> &to);
void start_program();                                             // its first thread, and the system's
void run_until(u64 ticks, u32 cores = 7);                         // on this host's thread, those processors by turns
void chip_is_done();                                              // a list's been read: whoever waits for it goes on
extern s32 g_days;                                                // (tests: the calendar is so many ahead)
extern u32 g_language, g_region;                                         // (others.cpp) before the game starts, the language that is wanted; then the one it finds
u32 languages();                                                         // a bit for each of those its console could be put in (start.cpp)
extern bool g_quick;                                              // the time isn't the clock's, but what the processors did

u32 heap_alloc(u32 size, s32 align);   // of the default heap
void heap_free(u32 at);
void heaps_start(u32 from, u32 to);
u32 heaps_shown(), heaps_shared();           // where the program is given the three there are, for it to change; and a function that takes what it left there
u32 system_alloc(u32 size, u32 align = 32);  // for ours, never freed
// what each part does at every field (59.94 a second), and when the program starts
void gx2_field();
void gx2_passed();                                                       // the chip has read more than it had: a picture that's late may be there
void ax_start();
void alarms_start();
