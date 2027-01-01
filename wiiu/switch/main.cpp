// The console's program for Wii U games. It's not Cachalote's own, which starts it with a game (docs/wiiu.md): what this needs, the other never has to have.
//   game [name=value ...]   cores: how many run the program; sheet=1: all that's drawn on is seen in rows; back: the program to go back to; keys: FROM-TO:NAME,... by fields, for tests; layout: a number; fields: how many, and it ends; prof: from which field to look where the time goes
// The program's main processor is on core 0; core 1 has the painter; core 2 the program's two others, by turns, the sound, and the makers of the chip's
// programs. (cores=1: all three on core 0; cores=3: one on each, the painter behind its own)
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <exception>
#include <map>
#include <mutex>

#include "../../src/front/canvas.h"
#include "../../src/front/host.h"
#include "../../src/front/settings.h"
#include "../../src/hw/platform.h"
#include "../../src/icon/package.h"
#include "../../src/icon/seen.h"
#include "../../src/input/link.h"
#include "../../src/louder.h"
#include "../../src/places/places.h"
#include "../../src/version.h"
#include "../../switch/heap.h"
#include "../../switch/memory.h"
#include "../../switch/feel.h"
#include "../../switch/mic.h"
#include "../../switch/pads.h"
#include "../../switch/places.h"
#include "../about.h"
#include "../ax.h"
#include "../cafe.h"
#include "../dialogs.h"
#include "../latte.h"
#include "../paint.h"
#include "../players.h"
#include "amiibo.h"
#include "nx.h"
#include "paint_dk.h"
#include "screens.h"
#include "../../switch/language.h"

u8 *g_mem;
void tell_threads(), tell_time();
static const std::string k_home = "sdmc:/" FOLDER, k_ours = k_home + "/wiiu";
static std::map<std::string, std::string> g_said;  // name=value
static u32 g_threads = 2;                          // that run the program: cores=N

// ---- the log: another thread writes it, for the card may be busy a long time
namespace scribe {
FILE *file;
std::mutex mutex;
std::string lines;
std::atomic<bool> on;
NxThread thread;
// (as the other program's, in switch/main.cpp: each ten seconds, and no more than some megabytes in one go. 0 never, 1 only if it fails, 2 always)
constexpr size_t SOON = 16 << 10, MOST = 4 << 20, HEAD = 8 << 10, HELD = 256 << 10;
int keep = 2;
std::string held;
size_t written;
bool write(bool failed = false) {
    std::string now;
    {
        std::unique_lock l(mutex);
        now.swap(lines), held += now;
        if (held.size() > HELD) if (const size_t at = held.find('\n', held.size() - HELD / 2), from = held.find('\n', HEAD); at != held.npos && from < at) held.replace(from + 1, at - from, "...\n");
        if (failed && (keep == 1 || written > MOST)) now = keep == 1 ? held : "...\n" + held.substr(held.size() - std::min(held.size(), HELD / 2));
    }
    if (!(keep == 2 && (written <= MOST || failed)) && !(keep == 1 && failed)) return false;
    if (!file || now.empty()) return false;
    return written += fwrite(now.data(), 1, now.size(), file), fflush(file), true;
}
void (*watch)();
void run(void *) {
    for (u32 k = 1; on; k++, svcSleepThread(200000000)) {
        if (watch) watch();
        bool many;
        { std::unique_lock l(mutex); many = lines.size() > SOON; }
        if ((many || k % 50 == 0) && write()) fsync(fileno(file));
    }
}
void start() {
    on = true;
    if (R_FAILED(threadCreate(&thread, run, nullptr, nullptr, 0x4000, 0x3B, 2)) || R_FAILED(threadStart(&thread))) on = false;
}
void stop(bool failed) { if (on.exchange(false)) threadWaitForExit(&thread), threadClose(&thread); write(failed); }
void fault() { on = false; if (mutex.try_lock()) mutex.unlock(), write(true); }
}  // namespace scribe
void log_line(const char *f, ...) {
    if (!scribe::file || !scribe::keep) return;
    char t[3584];
    va_list a;
    va_start(a, f), vsnprintf(t, sizeof t, f, a), va_end(a);
    { std::unique_lock l(scribe::mutex); scribe::lines += t; }
    if (!scribe::on) scribe::write();
}
void log_now() { scribe::fault(); }  // (nothing's written after what's coming)

// ---- time, and the memory for code
static u64 g_since, g_rate;  // of the system's counter; its time base's ticks for each of those, by 2^32
static std::atomic<u64> g_stopped;  // since when the game's stopped: no time goes by for it
u64 plat_ticks() { const u64 at = g_stopped; return (u64)((unsigned __int128)((at ? at : armGetSystemTick()) - g_since) * g_rate >> 32) + TICKS; }
#ifdef __SWITCH2__
void code_flush(Code &k, u32 from, u32 size) { memory::publish(from, size); }  // (new code alone, never some that's running: nothing faults there)
#else
void code_flush(Code &k, u32 from, u32 size) { armDCacheFlush(k.rw + from, size), armICacheInvalidate(k.rx + from, size); }
#endif
static constexpr u32 k_code = 128 << 20;

extern "C" {
alignas(16) u8 __nx_exception_stack[0x4000];
u64 __nx_exception_stack_size = sizeof __nx_exception_stack;
static u64 program_at() {  // (__start__ is told as nothing on the console: it's an absolute one)
    static u64 at;
    if (MemoryInfo m; !at) { u32 page; if (R_SUCCEEDED(svcQueryMemory(&m, &page, (u64)program_at))) at = m.addr; }
    return at;
}
void __libnx_exception_handler(ThreadExceptionDump *x) {
    static bool again;
    if (!again) {
        again = true, scribe::fault();
        const u64 rx = (u64)memory::code_rx, ours = program_at();
        LOG("[fault] kind %x, esr %08x, at %016lx (program +%lx, made code +%lx), address %016lx (the game's %lx), lr +%lx, sp %lx\n", x->error_desc, x->esr, x->pc.x, x->pc.x - ours, x->pc.x - rx, x->far.x, x->far.x - (u64)g_mem, x->lr.x - ours, x->sp.x);
        for (u32 k = 0; k < 29; k += 4) LOG("[fault] x%u: %016lx %016lx %016lx %016lx\n", k, x->cpu_gprs[k].x, k < 28 ? x->cpu_gprs[k + 1].x : x->fp.x, k < 28 ? x->cpu_gprs[k + 2].x : 0, k < 28 ? x->cpu_gprs[k + 3].x : 0);
        if (g_mine) LOG("[fault] the game at %08x, called from %08x, field %llu\n", g_mine->cpu.pc, g_mine->cpu.lr, (unsigned long long)g_cafe.fields);
        const u64 *sp = (const u64 *)x->sp.x;
        for (u32 k = 0, n = 0; k < 512 && n < 24 && !((u64)(sp + k) >> 48); k++) if (sp[k] - ours < 0x2000000) LOG("[fault] called from +%lx\n", sp[k] - ours), n++;
        fsync(fileno(scribe::file));
    }
    svcReturnFromException(MAKERESULT(Module_Kernel, 1));
}
}

static std::unique_ptr<Link> g_link;  // Toronja Link. It's changed with the system's lock taken, and so is it sent what's heard

// ---- the painter, on a thread of its own: told by a ring what the chip has to do, in order
extern u32 g_draws_late;  // (gpu.cpp)
namespace chip {
struct Say { u32 what, a, b; };  // 0 a list, 1 memory that changed, 2 look at `wanted`
constexpr u32 SAYS = 1 << 15;
Say says[SAYS];
std::atomic<u32> head, tail;
std::atomic<bool> asleep, over;
UEvent more, done;
NxThread thread;
ScreenPainter *painter;
std::mutex mutex;
struct { ScreenLayout layout, there; std::vector<u32> note[3]; u32 w[3]{}, h[3]{}; bool whole[3]{}, noted[3]{}; } wanted;
std::atomic<u64> resting;  // ticks with nothing to do
std::atomic_flag saying;  // (any of the program's processors may, without the system's lock)
void say(u32 what, u32 a, u32 b) {
    for (u32 k = 0; saying.test_and_set(std::memory_order_acquire);) if (++k > 2000) svcSleepThread(20000);
    const u32 h = head.load(std::memory_order_relaxed);
    while (h - tail.load(std::memory_order_acquire) >= SAYS) svcSleepThread(50000);
    says[h % SAYS] = {what, a, b}, head.store(h + 1), saying.clear(std::memory_order_release);
    if (what != 1 && asleep.load()) ueventSignal(&more);
}
void look() {
    std::unique_lock l(mutex);
    painter->layout = wanted.layout, painter->there = wanted.there;
    for (u32 k = 0; k < 3; k++) if (std::exchange(wanted.noted[k], false)) painter->put_note(k, (const u8 *)wanted.note[k].data(), wanted.w[k], wanted.h[k], wanted.whole[k]);
}
// what was seen when + and - began to be held, or when the console closed it: by the time it's left, a program may have answered the + with a black screen
struct { std::vector<u8> rgba; u32 w = 0, h = 0; } kept;
void keep_picture() { if (!painter->look(!painter->layout.on[0], kept.rgba, kept.w, kept.h)) kept.w = 0; }
void work(void *) {
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 1, 1 << 1);
    while (!over) {
        const u32 t = tail.load(std::memory_order_relaxed);
        if (t == head.load(std::memory_order_acquire)) {
            const u64 t0 = armGetSystemTick();
            asleep = true;
            if (t == head.load()) waitSingle(waiterForUEvent(&more), 100000000);
            asleep = false, resting += armGetSystemTick() - t0;
            continue;
        }
        const Say s = says[t % SAYS];
        tail.store(t + 1, std::memory_order_release);
        if (s.what == 2) look();
        else if (s.what == 4) keep_picture();
        else if (s.what == 5) painter->sharing = s.a ? g_link.get() : nullptr;
        else if (s.what == 3) painter->swap();
        else gpu_here(s.what, s.a, s.b);
        if (!s.what) ueventSignal(&done), chip_is_done();
    }
}
bool start() {
    ueventCreate(&more, true), ueventCreate(&done, true);
    if (!(painter = new_dk_painter(nwindowGetDefault(), k_ours))) return false;
    g_painter = painter, painter->rests = &resting, g_gpu_elsewhere = say, g_gpu_time = plat_ticks, painter->sheet = g_said.count("sheet"), painter->tell = g_said.count("tell"), painter->laps = g_said.count("laps") ? atoi(g_said["laps"].c_str()) : 0,
    painter->slow = g_said.count("slow") ? atof(g_said["slow"].c_str()) : 0;
    // (before the program's own thread: who has a lock the painter waits for gets the painter's priority, and on the program's core, with the same as the
    // program, it would never have its turn)
    if (R_FAILED(threadCreate(&thread, work, nullptr, nullptr, 0x100000, g_threads == 3 ? 0x2D : 0x2B, 1))) return false;
    return R_SUCCEEDED(threadStart(&thread));
}
void stop(const std::string &game = "") {  // game: its last picture is kept, for its icon in the HOME menu
    if (thread.handle) over = true, ueventSignal(&more), threadWaitForExit(&thread), threadClose(&thread);
    if (!game.empty() && !kept.w) keep_picture();
    if (!game.empty() && kept.w) icon::keep_seen(icon::seen_file(k_home, game), kept.rgba.data(), kept.w, kept.h, true);
    kept = {};
    g_painter = nullptr, delete painter;
}
}  // namespace chip

// ---- the program's processors: the system's lock, and the threads besides the main one
static std::atomic<u64> g_idle[CORES];  // ticks each had nothing to do (of those by turns, the first)
static Mutex g_system;
static CondVar g_rests[CORES];
bool plat_try_lock() { return mutexTryLock(&g_system); }
void plat_lock() {  // (it's taken for less than a millionth of a second, most times: going to sleep for it costs more)
    for (u32 k = 0; k < 200; k++) { if (mutexTryLock(&g_system)) return; for (u32 j = 0; j < 8; j++) __asm__ volatile("yield"); }
    mutexLock(&g_system);
}
void plat_unlock() { mutexUnlock(&g_system); }
void plat_call(u32 who) { condvarWakeOne(&g_rests[who]); }
void plat_rest(u32 who, u64 ticks) {
    const u64 t0 = armGetSystemTick();
    condvarWaitTimeout(&g_rests[who], &g_system, ticks * 1000000000 / TICKS), g_idle[who] += armGetSystemTick() - t0;
}
namespace others {
struct One { NxThread thread; u32 cores; } all[2];
u32 count;
std::atomic<bool> over;
void work(void *p) {
    const One &o = *(const One *)p;
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, count == 2 && o.cores == 4 ? 1 : 2, 1 << (count == 2 && o.cores == 4 ? 1 : 2));
    while (!over && !g_cafe.exited) run_until(now() + ms(20), o.cores);
}
u32 start(u32 threads) {  // the processors left for the main one
    if (threads == 2) all[count++].cores = 5;
    if (threads == 3) all[0].cores = 1, all[1].cores = 4, count = 2;
    for (u32 k = 0; k < count; k++) if (R_FAILED(threadCreate(&all[k].thread, work, &all[k], nullptr, 0x100000, 0x2C, 2)) || R_FAILED(threadStart(&all[k].thread))) return LOG("[threads] the system gives none\n"), 7;
    return threads == 1 ? 7 : 2;
}
void stop() { over = true; for (u32 k = 0; k < count; k++) if (all[k].thread.handle) threadWaitForExit(&all[k].thread), threadClose(&all[k].thread); }
}  // namespace others
void plat_chip_wait(u32 done) { while ((s32)(g_chip_done.load(std::memory_order_acquire) - done) < 0) waitSingle(waiterForUEvent(&chip::done), 1000000); }

// ---- the sound: a ring for each of the console's two, and a thread that plays one of them, at 48 kHz
namespace sound {
constexpr u32 RING = 1 << 13, PART = 480;
s16 ring[2][RING][2];
std::atomic<u32> volume, head[2], tail[2], dry, full, which, there;  // which: the one that's heard here; there: on the other console
std::atomic<bool> on;
alignas(0x1000) u8 parts[4][0x1000];
NxThread thread;
void play(void *) {
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 2, 1 << 2);
    AudioOutBuffer b[4]{};
    for (u32 k = 0; k < 4; k++) b[k].buffer = parts[k], b[k].buffer_size = 0x1000, b[k].data_size = PART * 4, audoutAppendAudioOutBuffer(&b[k]);
    bool ready = false;
    while (on) {
        AudioOutBuffer *free_one = nullptr;
        u32 n = 0;
        if (R_FAILED(audoutWaitPlayFinish(&free_one, &n, 100000000)) || !free_one) continue;
        s16 *to = (s16 *)free_one->buffer;
        const u32 w = which, have = head[w].load(std::memory_order_acquire) - tail[w];
        dry += ready && have < PART;
        ready = ready ? have >= PART : have >= 4 * PART;
        if (ready) for (u32 k = 0; k < PART; k++) to[2 * k] = ring[w][(tail[w] + k) % RING][0], to[2 * k + 1] = ring[w][(tail[w] + k) % RING][1];
        else memset(to, 0, PART * 4);
        if (ready) tail[w] += PART;
        tail[!w] = head[!w].load();  // (the other's isn't heard)
        louder(to, 2 * PART, volume);
        armDCacheFlush(to, PART * 4), audoutAppendAudioOutBuffer(free_one);
    }
}
void start() {
    if (R_FAILED(audoutInitialize())) return;
    audoutStartAudioOut(), on = true;
    if (R_SUCCEEDED(threadCreate(&thread, play, nullptr, nullptr, 0x8000, 0x2B, 2))) threadStart(&thread); else on = false;
}
void stop() {
    if (on.exchange(false)) threadWaitForExit(&thread), threadClose(&thread);
    audoutStopAudioOut(), audoutExit();
}
}  // namespace sound
void sound_out(u32 device, const s16 *stereo, u32 frames) {
    if (device > 1) return;
    if (g_link && device == sound::there) g_link->sound(stereo, frames, 48000);
    u32 h = sound::head[device].load(std::memory_order_relaxed);
    for (u32 k = 0; k < frames; k++, h++) {
        if (h - sound::tail[device] >= sound::RING) { sound::full += frames - k; break; }
        sound::ring[device][h % sound::RING][0] = stereo[2 * k], sound::ring[device][h % sound::RING][1] = stereo[2 * k + 1];
    }
    sound::head[device].store(h, std::memory_order_release);
}

// ---- the players (../players.h), the game's settings, and Toronja Link
void films_over();
void plat_film_starts() { svcSetThreadCoreMask(CUR_THREAD_HANDLE, 2, 7), svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2E); }  // (after all the program has to do, wherever there's room)
void plat_link_starts(bool ears) { svcSetThreadCoreMask(CUR_THREAD_HANDLE, 1, 1 << 1), svcSetThreadPriority(CUR_THREAD_HANDLE, ears ? 0x2B : 0x2D); }  // (with the painter, as in switch/main.cpp)
static Players g_players;
static Options g_options;
std::atomic<u32> g_vsync{1};                                   // (Options::vsync: the painter looks at it at each picture)
static std::string g_path;                                    // the game's
static std::unique_ptr<amiibo::Reader> g_reader;
static u32 g_linked;                                          // Options::link, as it was asked for last
static bool g_with, g_changed;                                // somebody's at the other console; the options aren't as they were kept
static Combo g_there;                                      // what asks for the next layout, held there
struct Press { u32 from, to; u32 buttons; float x, y; };
static std::vector<Press> g_presses;
static void read_presses(const char *list) {
    using namespace controls;
    static const struct { const char *name; Press p; } k_names[] = {{"a", {0, 0, A}}, {"b", {0, 0, B}}, {"x", {0, 0, X}}, {"y", {0, 0, Y}}, {"l", {0, 0, L}}, {"r", {0, 0, R}}, {"zl", {0, 0, ZL}},
        {"zr", {0, 0, ZR}}, {"plus", {0, 0, PLUS}}, {"minus", {0, 0, MINUS}}, {"up", {0, 0, UP}}, {"down", {0, 0, DOWN}}, {"left", {0, 0, LEFT}}, {"right", {0, 0, RIGHT}},
        {"sl", {0, 0, 0, -1, 0}}, {"sr", {0, 0, 0, 1, 0}}, {"su", {0, 0, 0, 0, 1}}, {"sd", {0, 0, 0, 0, -1}}};
    u32 from, to;
    char name[8];
    for (int n = 0; sscanf(list, "%u-%u:%7[a-z]%n", &from, &to, name, &n) == 3; list += n + (list[n] == ',')) for (const auto &k : k_names) if (!strcmp(name, k.name)) { Press p = k.p; p.from = from, p.to = to, g_presses.push_back(p); }
}
// (tests: touch=FROM-TO:X,Y-X,Y;... by fields: a finger that goes from one place of the GamePad's screen to another, in hundredths of it)
struct Finger { u32 from, to, x, y, x1, y1; };
static std::vector<Finger> g_touches;
static void read_touches(const char *list) {
    Finger t;
    for (int n = 0; sscanf(list, "%u-%u:%u,%u-%u,%u%n", &t.from, &t.to, &t.x, &t.y, &t.x1, &t.y1, &n) == 6; list += n + (list[n] == ';')) g_touches.push_back(t);
}
static u32 g_note_left;
static void note(u32 k, const std::string &text) {
    std::unique_lock l(chip::mutex);
    chip::wanted.note[k] = screens::label(text, chip::wanted.w[k], chip::wanted.h[k]), chip::wanted.whole[k] = false, chip::wanted.noted[k] = true;
    l.unlock(), chip::say(2, 0, 0);
}
// What the console's television shows while a program starts, over everything until the program turns the television on
static bool g_starting;
static void starting_picture(const std::string &path) {
    AboutCafe a;
    std::unique_lock l(chip::mutex);
    if (!path.empty() && (!about_cafe(path, k_home, a, &chip::wanted.note[2], 1280, 720, CAFE_START) || chip::wanted.note[2].empty())) return;
    g_starting = !path.empty(), chip::wanted.w[2] = g_starting ? 1280 : 0, chip::wanted.h[2] = 720, chip::wanted.whole[2] = chip::wanted.noted[2] = true;
    if (!g_starting) chip::wanted.note[2] = {};
    l.unlock(), chip::say(2, 0, 0);
}
static Options::Screens &here() { return g_with ? g_options.cafe_with : g_options.cafe; }
static void show_layout() {
    chip::painter->size.least = g_options.least(8);
#ifdef __SWITCH2__
    constexpr bool docked = true;  // (its own screen has as many lines)
#else
    const bool docked = appletGetOperationMode() == AppletOperationMode_Console;
#endif
    const float *const finger = g_players.pointing ? g_players.finger : nullptr;
    const ScreenLayout l = screens::place(here(), docked ? 1920 : 1280, docked ? 1080 : 720, finger);
    ScreenLayout o = screens::place(g_options.cafe_there, 1280, 720, finger);
    sound::which = !l.on[0], sound::there = !o.on[0];
    if (!g_with) o.on[0] = o.on[1] = false;
    { std::unique_lock k(chip::mutex); chip::wanted.layout = l, chip::wanted.there = o; }
    chip::say(2, 0, 0);
}
static void next_layout(Options::Screens &c, Combo::Is asked, const char *where) {
    if (asked == Combo::HELD) c.swapped ^= 1; else c = {(c.layout + 1) % Options::CAFE_LAYOUTS, c.layout + 1 > 1 && c.layout + 1 < Options::CAFE_LAYOUTS ? c.swapped : 0};
    show_layout(), note(0, where + screens::name(c)), g_note_left = 90, g_changed = true;
}
// Its controllers shake for the players whose the program's does. Said once a field, as long as it lasts
static void rumble(u32 who) {
    static u32 was;
    const controls::Settings &c = g_options.controls;
    for (u32 k = 0; k < 4; k++) if ((who | was) >> k & 1) {
        Feel f;
        if (who >> k & 1 && !g_options.still) f.motor(k_motor);
        feel::put(k, f, pads::sides(k, c, c.of_cafe(k)), k == c.own);
    }
    was = who;
}
// (with the system's lock: whoever mixes the sound sends it there)
static void use_link() {
    if (g_options.link == g_linked) return;
    g_with = false, g_reader->link(nullptr), chip::say(5, 0, 0);
    while (chip::painter->sharing) svcSleepThread(1000000);
    g_link.reset();
    if ((g_linked = g_options.link)) g_link.reset(new_link(g_linked == 2)), g_link->wide = true, g_reader->link(g_link.get()), chip::say(5, 1, 0);
}
static constexpr u32 k_leaves = 90;  // + and - held for this many fields leave the game: less, and it's its settings that open
static FrontHost front_host() {
    FrontHost h;
    h.home = k_home, h.root = "sdmc:";
    if (static bool coloured; !std::exchange(coloured, true)) theme::load(k_home + "/theme.txt", "sdmc:/3ds-nx/theme.txt");
    if (const ConsoleFont &f = consoleGetDefault()->font; f.tileWidth == 16 && f.tileHeight == 16 && !f.asciiOffset && f.numChars >= 256) h.font = (const u16 *)f.gfx;
    h.docked = [] { return appletGetOperationMode() == AppletOperationMode_Console; }, h.arrange = pads::arrange;
    return h;
}
static bool g_anew;  // the player wants it from the beginning, for what they've changed
// The game stops, and its settings are shown over its last picture until they're closed. The system's lock is taken all along. True: it's left
static bool stop() {
    const u64 since = armGetSystemTick();
    u32 held = 0;
    g_stopped = since, rumble(0), chip::say(4, 0, 0), pads::linked = [](controls::Hand &h) { return g_link && g_link->hand(h); };
    FrontHost h = front_host();
    h.read = [&](u32 &b, Touch &t) {
        pads::update(), b = pads::anybody(), t.on = pads::touched(t.x, t.y), held = pads::leaving() ? held + 1 : 0;
        return appletMainLoop() && held <= k_leaves;
    };
    h.holder = pads::who(g_options.controls, true, true, g_options.controls.linked);
    h.holding = [&] { return pads::holding(h.holder, g_options.controls, g_options.controls.of_cafe(h.holder.player)); };
    const auto over = [](const u32 *px) {
        std::unique_lock l(chip::mutex);
        chip::wanted.w[2] = px ? 1280 : 0, chip::wanted.h[2] = 720, chip::wanted.whole[2] = chip::wanted.noted[2] = true;
        if (px) chip::wanted.note[2].assign(px, px + 1280 * 720); else chip::wanted.note[2] = {};
        l.unlock(), chip::say(2, 0, 0), chip::say(3, 0, 0);
    };
    const int asked = show_settings(h, g_options, g_path, true, true, g_cafe.name, [&](const u32 *px) { if (px) over(px); svcSleepThread(16000000); }, {}, true, {languages(), (int)g_language});
    over(nullptr), pads::linked = nullptr, g_changed = false;
    use_link(), show_layout(), mic::choose(g_options.microphone), g_vsync = g_options.vsync, sound::volume = g_options.volume;
    g_since += armGetSystemTick() - since, g_stopped = 0;
    if (asked == Menu::AGAIN) g_anew = true;
    return asked == Menu::LEAVE || g_anew;
}
static bool read_pads() {  // once a field, with the system's lock. False: the player leaves
    using namespace controls;
    pads::update();
    static u32 held;
    const bool leaving = pads::leaving();
    static u32 quiet[5];  // (what closed the settings isn't the game's until it's let go. 4: Toronja Link's)
    if ((leaving && !held) || (g_link && g_link->menu())) held = stop() ? k_leaves + 1 : pads::leaving(), std::fill_n(quiet, 5, ~0u);
    else held = leaving ? held + 1 : 0;
    if (held > k_leaves) return false;
    Settings &s = g_options.controls;
    // whoever's fingers: on the GamePad's picture they're on its screen; on the television's, a remote points there
    g_players.touched = false;
    const auto finger = [](const Options::Screens &c, float x, float y, u32 whose, bool points) {
        float tx, ty;
        const int on = screens::touched(c, x, y, tx, ty);
        if (on == 1) g_players.touched = true, g_players.touch[0] = tx, g_players.touch[1] = ty;
        if (Hand &h = g_players.hand[whose]; !on && points) h.here = h.touching = true, h.touch[0] = 2 * tx - 1, h.touch[1] = 1 - 2 * ty;
    };
    const bool points = std::exchange(s.touch_points, false);
    const auto still = [](Hand &h, u32 &q) { q &= h.buttons, h.buttons &= ~q; };
    for (u32 k = 0; k < 4; k++) still(g_players.hand[k] = pads::hand(k, s, s.of_cafe(k)), quiet[k]);
    s.touch_points = points;
    if (int x, y; pads::touched(x, y)) finger(here(), x, y, s.own, points);
    Hand o;
    const bool with = g_link && g_link->hand(o);
    if (with) {
        still(o, quiet[4]);
        if (const auto is = g_there.next(o.buttons, s.next_screens)) next_layout(g_options.cafe_there, is, "Toronja Link: ");
        const bool touching = std::exchange(o.touching, false);
        o.turns = s.link_motion, g_players.hand[s.linked].add(o);
        if (touching) finger(g_options.cafe_there, 640 * (o.touch[0] + 1), 360 * (1 - o.touch[1]), s.linked, s.link_touch);
    }
    const u32 field = (u32)g_cafe.fields;
    for (const Press &p : g_presses) if (field >= p.from && field < p.to) g_players.hand[0].buttons |= p.buttons, g_players.hand[0].stick[0][0] += p.x, g_players.hand[0].stick[0][1] += p.y;
    for (const Finger &t : g_touches) if (field >= t.from && field < t.to) {
        const float at = (float)(field - t.from) / (t.to - t.from);
        g_players.touched = true, g_players.touch[0] = (t.x + ((float)t.x1 - t.x) * at) / 100, g_players.touch[1] = (t.y + ((float)t.y1 - t.y) * at) / 100;
    }
    static bool pointed;
    const auto asked = g_players.next(s);
    if (with != g_with) g_with = with, show_layout();
    if (asked) next_layout(here(), asked, "");
    if (g_players.pointing || pointed) pointed = g_players.pointing, show_layout();
    rumble(g_players.rumbles);
    return true;
}
// What's told at the corners: who has come, that a figure's wanted, and how fast it goes
static void tell_player() {
    static bool looking;
    static u64 told, since;
    static u32 pictures;
    const u64 t = armGetSystemTick(), second = armGetSystemTickFreq();
    if (g_note_left && !--g_note_left) note(0, "");
    if (g_link) if (const std::string w = g_link->said(); !w.empty()) note(0, w), g_note_left = 240;
    if (std::string w; places::news(w)) note(0, w.empty() ? "" : w + " (Hold + and - to leave)"), g_note_left = w.empty() ? 0 : ~0u;
    if (nfp_looking() != looking && (looking = !looking) && (!told || t - told > 60 * second)) told = t, note(0, "It looks for an amiibo: hold it to the right stick, or to a Pro Controller's middle"), g_note_left = 300;
    if (g_cafe.fields % 30) return;
    const u32 now = chip::painter->times.pictures;
    char text[16];
    snprintf(text, sizeof text, "%.0f fps", (double)(now - pictures) * second / std::max<u64>(1, t - since));
    if (g_link) g_link->fps = atoi(text);
    static bool shown;
    if (g_options.show_fps || shown) note(1, g_options.show_fps ? text : ""), shown = g_options.show_fps;
    pictures = now, since = t;
}

// (tests: reader=FROM-TO looks for a figure in those fields, whatever the program does, and writes to it if it has no game's data)
static void try_reader() {
    static u32 from, to, there, last;
    if (static bool asked; !std::exchange(asked, true)) sscanf(g_said["reader"].c_str(), "%u-%u", &from, &to);
    const u32 field = (u32)g_cafe.fields;
    if (!to || field < from || field > to) return;
    if (field == from) g_reader->look(true);
    if (field == to) g_reader->look(false);
    amiibo::Reader::Job j;
    amiibo::Answer a;
    if (there && g_reader->finished(j, a)) LOG("[test] written: %d\n", a);
    if (last = g_reader->there(); last == there) return;
    if (amiibo::Figure f; (there = last) && g_reader->read(there, f)) {
        LOG("[test] figure %u: number %u, %s, its game's %d (%08x), %u writes\n", there, f.number, f.owned ? "owned" : "nobody's", f.has_area, f.whose, f.writes);
        for (u32 k = 0; k < amiibo::AREA; k++) j.area[k] = (u8)(k * 7);
        j.what = f.has_area ? j.WRITE : j.CREATE, j.number = there, j.whose = 0x12345678;
        if (!f.has_area || f.whose == j.whose) g_reader->start(j);  // (never over a game's)
    } else LOG("[test] no figure\n");
}

// ---- what the console asks
static std::u16string wide_of(const char *s) {
    std::u16string t;
    for (const u8 *p = (const u8 *)s; *p;) {
        u32 c = *p++;
        for (u32 n = c >= 0xF0 ? (c &= 7, 3) : c >= 0xE0 ? (c &= 15, 2) : c >= 0xC0 ? (c &= 31, 1) : 0; n && *p; n--) c = c << 6 | (*p++ & 63);
        t += (char16_t)c;
    }
    return t;
}
static std::string narrow_of(const std::u16string &s) {
    std::string t;
    for (const char16_t c : s) {
        if (c < 0x80) t += (char)c;
        else if (c < 0x800) t += (char)(0xC0 | c >> 6), t += (char)(0x80 | (c & 63));
        else t += (char)(0xE0 | c >> 12), t += (char)(0x80 | (c >> 6 & 63)), t += (char)(0x80 | (c & 63));
    }
    return t;
}
static bool ask_text(const TextWanted &w, std::u16string &text) {
    if (g_said.count("keys")) return text = u"Link", true;  // (nobody's there)
    SwkbdConfig k;
    if (R_FAILED(swkbdCreate(&k, 0))) return false;
    swkbdConfigMakePresetDefault(&k), swkbdConfigSetStringLenMax(&k, w.most ? w.most : 16), swkbdConfigSetInitialText(&k, narrow_of(w.was).c_str()), swkbdConfigSetGuideText(&k, narrow_of(w.hint).c_str());
    char to[512] = "";
    const Result r = swkbdShow(&k, to, sizeof to);
    swkbdClose(&k);
    return R_SUCCEEDED(r) && (text = wide_of(to), true);
}
static unsigned say(const Said &s) {
    LOG("[error] %d: %s\n", s.code, narrow_of(s.text).c_str());
    ErrorApplicationConfig c;
    if (R_SUCCEEDED(errorApplicationCreate(&c, narrow_of(s.text).substr(0, 1000).c_str(), nullptr))) errorApplicationSetNumber(&c, s.code), errorApplicationShow(&c);
    return 0;
}
static void tell(const std::string &why) {
    ErrorApplicationConfig c;
    if (!g_said.count("keys") && R_SUCCEEDED(errorApplicationCreate(&c, why.c_str(), nullptr))) errorApplicationShow(&c);
}

// ---- how it goes: to the log, each ten seconds
static void tell_speed() {
    static u64 last, fields, idle[CORES], resting;
    static PaintTimes was;
    const u64 t = armGetSystemTick(), took = t - last;
    if (!last) { last = t, fields = g_cafe.fields, resting = chip::resting, was = chip::painter->times; for (u32 k = 0; k < CORES; k++) idle[k] = g_idle[k]; return; }
    if (took < armGetSystemTickFreq() * 10) return;
    const PaintTimes n = chip::painter->times;  // (a number may be a moment newer than another)
    const double s = (double)took / armGetSystemTickFreq(), ms = 1000. / armGetSystemTickFreq(), p = std::max(1u, n.pictures - was.pictures);
    const auto busy = [&](u32 k) { return g_idle[k] ? 100 - (g_idle[k] - idle[k]) * 100. / took : 0.; };
    LOG("[speed] field %llu: %.1f fields and %.1f pictures a second; the program busy %.0f, %.0f and %.0f%%, the painter %.0f%%; for each picture %.0f drawings, %.1f ms waiting, the chip %.1f ms; %u programs made (%.0f ms), %u drawings not waiting for theirs; pictures %u MB, vertices %u MB; code %u MB; sound: %u gaps, %u lost; at %u%% of its size, changed %u times; one asked for each %u fields\n",
        (unsigned long long)g_cafe.fields, (g_cafe.fields - fields) / s, (n.pictures - was.pictures) / s, busy(1), busy(0), busy(2), 100 - (chip::resting - resting + n.waited - was.waited) * 100. / took,
        (n.drawings - was.drawings) / p, (n.waited - was.waited) * ms / p, (n.chip - was.chip) / 1e6 / p, n.compiled - was.compiled, (n.compiling - was.compiling) * ms, std::exchange(g_draws_late, 0), n.images_mb, n.vertices_mb, g_cafe.code.size >> 20, sound::dry.exchange(0), sound::full.exchange(0), chip::painter->size.seen * 25 / 2, chip::painter->size.changes.load(), fields_a_picture());
    tell_time();
    if (g_count_calls) tell_calls(p);
    last = t, fields = g_cafe.fields, resting = chip::resting, was = n;
    for (u32 k = 0; k < CORES; k++) idle[k] = g_idle[k];
}

// Nothing's gone on for three seconds: where everybody is
static void watch() {
    static u64 field, since;
    static u32 seen;
    static bool told;
    const u64 t = armGetSystemTick();
    const u32 now = chip::tail.load();
    if (!since || (field != g_cafe.fields && (now != seen || now == chip::head.load()))) { field = g_cafe.fields, seen = now, since = t, told = false; return; }
    if (told || t - since < 3 * armGetSystemTickFreq()) return;
    told = true;
    const Thread *n = g_cores[1].now;
    LOG("[stopped] at field %llu: the program at %08x, called from %08x; the painter was told %u things and has seen %u, of them %u lists done, %s\n", (unsigned long long)field, n ? n->cpu.pc : 0, n ? n->cpu.lr : 0,
        chip::head.load(), chip::tail.load(), g_chip_done.load(), chip::asleep ? "asleep" : "awake");
    const Handle who[3] = {envGetMainThreadHandle(), chip::thread.handle, others::all[0].thread.handle};
    for (u32 k = 0; k < 3; k++) {
        if (!who[k]) continue;
        ThreadContext c{};
        u64 from[12]{};
        scribe::write();
        if (R_FAILED(svcSetThreadActivity(who[k], ThreadActivity_Paused))) continue;  // (it may have the log's lock: nothing's said until it goes on)
        const bool known = R_SUCCEEDED(svcGetThreadContext3(&c, who[k]));
        if (known) {
            const u64 *f = (const u64 *)c.fp;
            for (u32 j = 0; j < 12 && !((u64)f & 7) && (u64)f - c.sp < 0x80000; j++) from[j] = f[1], f = (const u64 *)f[0];  // (the made code uses that register for itself)
        }
        svcSetThreadActivity(who[k], ThreadActivity_Runnable);
        if (known) {
            LOG("[stopped] %s: at program +%lx, made code +%lx, lr +%lx\n", k == 2 ? "its other processors" : k ? "the painter" : "the program", c.pc.x - program_at(), c.pc.x - (u64)memory::code_rx, c.lr - program_at());
            for (u64 a : from) if (a) LOG("[stopped]   from +%lx\n", a - program_at());
        }
    }
    tell_threads();
}

// ---- where the time goes (tests: prof=FIELD looks at the program's threads and the painter's from that field on, for ten seconds): each looked at is
// stopped for a moment. profile.bin: the program's place, the made code's and its size, how many of its places are known, then those (place, address),
// then each look: thread, address, who called
namespace prof {
static NxThread thread;
static std::vector<u64> looks;
static void look(void *) {
    const Handle who[3] = {envGetMainThreadHandle(), chip::thread.handle, others::all[0].thread.handle};
    for (u32 n = 0; n < 14000; n++) {
        svcSleepThread(600000 + n * 7919 % 100000);
        for (u32 t = 0; t < 3; t++) {
            if (!who[t] || R_FAILED(svcSetThreadActivity(who[t], ThreadActivity_Paused))) continue;
            ThreadContext c;
            if (R_SUCCEEDED(svcGetThreadContext3(&c, who[t]))) looks.push_back((u64)t), looks.push_back(c.pc.x), looks.push_back(c.lr);
            svcSetThreadActivity(who[t], ThreadActivity_Runnable);
        }
    }
    looks.push_back(~0ull);
}
static void start() {
    looks.reserve(3 * 3 * 14000 + 1);
    if (R_SUCCEEDED(threadCreate(&thread, look, nullptr, nullptr, 0x4000, 0x2A, 2))) threadStart(&thread);
}
static void stop(const Code &k) {
    if (!thread.handle) return;
    threadWaitForExit(&thread), threadClose(&thread), thread.handle = 0, looks.pop_back();
    FILE *f = fopen((k_ours + "/profile.bin").c_str(), "wb");
    if (!f) return;
    std::vector<u32> places;
    for (u32 p = 0; p < 1u << 18; p++) if (k.pages[p] != k.none) for (u32 w = 0; w < 1024; w++) if (k.pages[p][w]) places.push_back(k.pages[p][w]), places.push_back(p << 12 | w << 2);
    const u64 head[4] = {(u64)&log_line, (u64)k.rx, k.size, places.size() / 2};
    fwrite(head, 8, 4, f), fwrite(places.data(), 4, places.size(), f), fwrite(looks.data(), 8, looks.size(), f), fclose(f);
    LOG("[prof] kept at field %llu\n", (unsigned long long)g_cafe.fields);
}
}  // namespace prof

static std::string play(const std::string &path) {
    std::string why;
    g_mem = memory::at, memory::code = &g_cafe.code;
    g_cafe.code.faults = true, code_init(g_cafe.code, memory::code_rw, memory::code_rx, k_code);
    if (!chip::start()) return "The graphics chip can't be used.";
    show_layout(), starting_picture(path), note(0, "Turning it into this console's own code..."), g_note_left = 1, chip::say(3, 0, 0);
    if (!start_game(path, k_home, k_ours + "/saves/", why)) return chip::stop(), why;
    for (size_t k = 1; (k = g_cafe.save_folder.find('/', k)) != std::string::npos; k++) mkdir(g_cafe.save_folder.substr(0, k).c_str(), 0777);
    mkdir(g_cafe.save_folder.c_str(), 0777);
    g_ask_text = ask_text, g_say = say;
    if (g_said.count("layout")) g_options.cafe = {atoi(g_said["layout"].c_str()) % Options::CAFE_LAYOUTS, 0};
    if (g_said.count("smaller")) g_options.smaller = atoi(g_said["smaller"].c_str()) % 3;
    if (g_said.count("eighths")) chip::painter->size.fixed = atoi(g_said["eighths"].c_str()) % 9;  // (a test: always so)
    if (g_said.count("link")) g_options.link = atoi(g_said["link"].c_str()) % 3;
    if (g_said.count("keys")) read_presses(g_said["keys"].c_str());
    if (g_said.count("touch")) read_touches(g_said["touch"].c_str());
    const u64 most = g_said.count("fields") ? strtoull(g_said["fields"].c_str(), nullptr, 10) : ~0ull;
    g_reader = std::make_unique<amiibo::Reader>(new_console_reader()), g_amiibos = g_reader.get();
    use_link(), show_layout(), sound::start(), scribe::watch = watch;
    scribe::start();
    AppletOperationMode mode = appletGetOperationMode();
    constexpr double FIELD = TICKS / 59.94;
    const u32 main_one = others::start(g_threads);
    double next = (double)now();
    places::g_patience.seconds = 600;  // (a server that went away, a drive taken out: the game waits, and says for whom)
    while (!g_cafe.exited && g_cafe.fields < most && appletMainLoop()) {
        next += FIELD;
        if (const double t = (double)now(); t > next + 4 * FIELD) next = t;  // (too late to make up for)
        run_until((u64)next, main_one), plat_lock(), g_cafe.fields++, gx2_field(), nfp_field(), try_reader();
        const bool stays = read_pads();
        if (stays) tell_player();
        plat_unlock();
        if (!stays) break;
        if (g_starting && g_cafe.seen) starting_picture("");
        if (const AppletOperationMode m = appletGetOperationMode(); m != mode) mode = m, show_layout();
        tell_speed();
        if (g_said.count("prof")) {
            const u64 from = strtoull(g_said["prof"].c_str(), nullptr, 10);
            if (g_cafe.fields == from) prof::start(); else if (g_cafe.fields == from + 1500) prof::stop(g_cafe.code);
        }
    }
    places::g_patience.seconds = 0, others::stop(), prof::stop(g_cafe.code), rumble(0), films_over();
    g_amiibos = nullptr, g_reader.reset();
    if (g_linked) chip::say(5, 0, 0);
    if (g_changed) g_options.save(settings_file(front_host(), path));
    LOG("[end] field %llu, %s %s\n", (unsigned long long)g_cafe.fields, g_cafe.exited ? "the program ended" : "left", g_cafe.why.c_str());
    if (!g_cafe.why.empty()) tell_threads();
    scribe::stop(!g_cafe.why.empty()), sound::stop(), chip::stop(g_cafe.seen && g_cafe.fields > 600 ? path : ""), g_link.reset();
    return g_cafe.why;
}

// Opened by an icon in the HOME menu? Its loader starts the same game again when we end, unless we end as the console's own programs do (libnx's: 1)
extern "C" u32 __nx_applet_exit_mode = 0;
static bool from_icon() { u64 id = 0; return R_SUCCEEDED(svcGetInfo(&id, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0)) && icon::ours(id); }

int main(int argc, char **argv) {
    g_since = armGetSystemTick(), g_rate = (u64)(((unsigned __int128)TICKS << 32) / armGetSystemTickFreq());
    for (const std::string &d : {k_home, k_ours, k_ours + "/saves"}) mkdir(d.c_str(), 0777);
    if (FILE *f = fopen((k_home + "/logs/settings.txt").c_str(), "r")) {
        for (char line[64]; fgets(line, sizeof line, f);) if (!strncmp(line, "keep=", 5)) scribe::keep = std::clamp(atoi(line + 5), 0, 2);
        fclose(f);
    }
    scribe::file = fopen((k_ours + "/log.txt").c_str(), "w");
    std::set_terminate([] { scribe::fault(), LOG("[end] the library gave up: no memory left?\n"), abort(); });
    LOG("Cachalote %s, for the Wii U\n", VERSION);
    if (const heap::Seen &h = heap::seen; h.waited || h.holes) LOG("[heap] waited %u ms for it; %llu KB left out, at first %u places, one at %llx of %llx: kind %x, attributes %x, access %x\n", h.waited,
        (unsigned long long)h.lost >> 10, h.holes, (unsigned long long)h.at, (unsigned long long)h.size, h.type, h.attr, h.perm);
    std::vector<std::string> args(argv + std::min(argc, 1), argv + argc);
    if (FILE *f = args.empty() ? fopen((k_ours + "/test.txt").c_str(), "r") : nullptr) {  // (tests: its lines are the arguments)
        for (static char line[16384]; fgets(line, sizeof line, f);) if (line[strcspn(line, "\r\n")] = 0, *line) args.push_back(line);
        fclose(f);
    }
    std::string path, why;
    for (const std::string &a : args) { const size_t e = a.find_first_of("=:/"); if (e != a.npos && e < 8 && a[e] == '=') g_said[a.substr(0, e)] = a.substr(e + 1); else path = a; }
    for (const auto &[name, value] : g_said) if (isupper((u8)name[0])) setenv(name.c_str(), value.c_str(), 1);  // (what the tests on a PC ask for by their environment)
    if (const auto f = g_said.find("cores"); f != g_said.end()) g_threads = std::clamp(atoi(f->second.c_str()), 1, 3);
    g_count_calls = g_said.count("calls"), g_days = atoi(g_said["days"].c_str());
    nvInitialize(), pads::start(), pads::sensors(true), places::devices(k_home);
    if (path.empty()) why = "This is the part of Cachalote that runs Wii U games: open one in Cachalote's list.";
    else if (!memory::open(true)) why = "There isn't enough memory here. Open the homebrew menu over a game (hold R while it starts), not from the album.";
    else if (!memory::open_code(k_code)) why = "This system gives no memory for code.";
    else mkdir((k_home + "/settings").c_str(), 0777), ui::g_font = front_host().font, ask_language(), g_options = options_of(front_host(), g_path = path, true), g_language = g_options.language ? g_options.language - 1 : language::console, mic::choose(g_options.microphone), g_vsync = g_options.vsync, why = play(path);
    mic::leave(), feel::leave(), places::let_go(), switch_sockets_close(), memory::close_code(), memory::close();
    if (!why.empty()) LOG("%s: %s\n", path.c_str(), why.c_str()), tell(why);
    const std::string back = g_said["back"];
    if (g_anew && argc > 0 && appletMainLoop() && envHasNextLoad())
        envSetNextLoad(argv[0], ("\"" + std::string(argv[0]) + "\" \"" + path + "\"" + (back.empty() ? "" : " \"back=" + back + "\"")).c_str());
    else if (!back.empty() && appletMainLoop() && envHasNextLoad()) envSetNextLoad(back.c_str(), ("\"" + back + "\"").c_str());
    else if (from_icon()) __nx_applet_exit_mode = 1;
    pads::stop(), nvExit();
    if (const u64 lost = heap::look()) LOG("[heap] %llu KB still lent at the end, one at %llx of %llx: kind %x, attributes %x, access %x\n", (unsigned long long)lost >> 10, (unsigned long long)heap::seen.at,
        (unsigned long long)heap::seen.size, heap::seen.type, heap::seen.attr, heap::seen.perm);
    if (scribe::file) fclose(scribe::file);
    return 0;
}
