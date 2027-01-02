// The console's program: the list of games and what comes before one (front/front.h), and the one chosen, translated and run. One processor
// core does the program and the drawing, another plays the sound.
#include <EGL/egl.h>
#include <glad/glad.h>
#include <switch.h>
#ifdef __SWITCH2__
#include <kaihen.h>
#endif
#ifdef DESKTOP  // (a PC: desktop/nx has the console's library there)
#include "../desktop/desktop.h"
#endif
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstring>
#include <cxxabi.h>
#include <dirent.h>
#include <exception>
#include <malloc.h>
#include <mutex>
#include <unistd.h>
#include <string>
#include <vector>

#include "../src/disc/disc.h"
#include "../src/input/tempo.h"
#include "../src/front/games.h"
#include "../src/front/around.h"
#include "../src/front/filters.h"
#include "../src/front/front.h"
#include "../src/front/moved.h"
#include "../src/front/readings.h"
#include "../src/front/screens.h"
#include "../src/front/settings.h"
#include "../src/gx/feeder.h"
#include "../src/gx/gx.h"
#include "../src/gx/paint.h"
#include "heap.h"
#include "pace.h"
#include "../src/gx/render.h"
#include "../src/hw/joy.h"
#include "../src/hw/platform.h"
#include "../src/hw/system.h"
#include "../src/icon/cover.h"
#include "../src/icon/game.h"
#include "../src/input/link.h"
#include "../src/input/options.h"
#include "../src/net/report.h"
#include "../src/net/shelf.h"
#include "../src/louder.h"
#include "../src/net/together.h"
#include "../src/places/places.h"
#include "../n64/deck.h"
#include "../n64/gb.h"
#include "../n64/translate.h"
#include "../src/version.h"
#include "../wiiu/about.h"
#include "cafe.h"
#include "home.h"
#include "language.h"
#include "memory.h"
#include "feel.h"
#include "mic.h"
#include "pads.h"
#include "places.h"

#ifdef DESKTOP
static const std::string k_home = desktop::home(), k_root = k_home.substr(0, 2);
#else
static const std::string k_home = "sdmc:/" FOLDER, k_root = "sdmc:";
#endif
#ifdef DESKTOP
static const char k_console[] = "PC";
#elif defined(__SWITCH2__)
static const char k_console[] = "switch2";  // (as the files published for it are called: net/update.h)
#else
static const char k_console[] = "switch";
#endif
// The log. While a game runs another thread writes it: a line waits for the card, and the card may be busy for seconds with a game's save
namespace scribe {
// (to the card all at once, each ten seconds: what wears one is how often it's written, not how much. And no more than some megabytes in one go)
constexpr size_t SOON = 16 << 10, MOST = 4 << 20, HEAD = 8 << 10, HELD = 256 << 10;
FILE *file;
std::mutex mutex;
std::string lines;   // not written yet
std::string held;    // what was, or would have been: its beginning, and as much of its end as there's room for
size_t written;
std::atomic<bool> on;
std::atomic<int> keep{report::Ways::ALWAYS};
Thread thread;
void hold(const std::string &now) {
    held += now;
    if (held.size() > HELD) if (const size_t at = held.find('\n', held.size() - HELD / 2), from = held.find('\n', HEAD); at != held.npos && from < at) held.replace(from + 1, at - from, "...\n");
}
bool start_file() { return file || (file = fopen((k_home + "/log.txt").c_str(), "w")); }
bool write(bool failed = false) {
    std::string now;
    { std::unique_lock l(mutex); now.swap(lines), hold(now); }
    if (keep != report::Ways::ALWAYS && !(failed && keep == report::Ways::FAILED)) return false;
    if (failed && keep == report::Ways::FAILED) { std::unique_lock l(mutex); now = held; if (file) fclose(file), file = nullptr; }
    if (now.empty() || (written > MOST && !failed) || !start_file()) return false;
    if (written > MOST) { std::unique_lock l(mutex); now = "...\n" + held.substr(held.size() - std::min(held.size(), HELD / 2)); }
    return written += fwrite(now.data(), 1, now.size(), file), fflush(file), true;
}
void look();  // whether the game goes on
void run(void *) {
    for (u32 k = 1; on; k++, svcSleepThread(200000000)) {
        look();
        // (the system keeps for itself what it was given till it's told: whoever has to turn the console off by its button had lost the last of it)
        bool many;
        { std::unique_lock l(mutex); many = lines.size() > SOON; }
        if ((many || k % 50 == 0) && write()) fsync(fileno(file));
    }
}
void start() {
    on = true;
    if (R_FAILED(threadCreate(&thread, run, nullptr, nullptr, 0x4000, 0x3B, 1)) || R_FAILED(threadStart(&thread))) on = false;
}
void stop() { if (on.exchange(false)) threadWaitForExit(&thread), threadClose(&thread), write(); }
void fault() {  // (nobody else goes on)
    on = false;
    if (mutex.try_lock()) mutex.unlock(), write(true);
}
std::string all() {  // what there's been until now
    std::unique_lock l(mutex);
    return held + lines;
}
void failed() {  // (the game did, and the program goes on)
    if (keep == report::Ways::NEVER) return;
    write(true), report::keep_failed(k_home, all());
    if (file) fsync(fileno(file));
}
}  // namespace scribe
void log_line(const char *f, ...) {
    if (scribe::keep == report::Ways::NEVER) return;
    char t[1536];
    va_list a;
    va_start(a, f), vsnprintf(t, sizeof t, f, a), va_end(a);
    { std::unique_lock l(scribe::mutex); scribe::lines += t; }
    if (!scribe::on) scribe::write();
}

// ---- memory
static constexpr u32 k_code = 96 << 20;
static Jit g_jit;
static bool g_jit_on;
static u8 *g_code_rw, *g_code_rx;
u8 *plat_memory() { return memory::at; }
void plat_window() { memory::window(); }
#ifdef __SWITCH2__
// (the Switch 2: what's written is a copy, which kaiHEN puts where it runs and takes out of this core's caches: the only one running it)
void code_flush(Code &k, u32 from, u32 size) {
    const KaihenJitRange r = {from, size};
    if (!r.size) return;
    if (const Result rc = kaihenJitPublishRanges(&g_jit, &r, 1); R_FAILED(rc)) LOG("[code] kaiHEN didn't take %zu bytes of code: %08x\n", (size_t)r.size, rc);
}
#else
void code_flush(Code &k, u32 from, u32 size) { armDCacheFlush(k.rw + from, size), armICacheInvalidate(k.rx + from, size); }
#endif
// The Nintendo 64's translators write theirs to the same place: one program runs, of one console
namespace n64 {
void code_memory(u8 *&rw, u8 *&rx, u32 &cap) { rw = g_code_rw, rx = g_code_rx, cap = k_code; }
#ifdef __SWITCH2__
void code_flush(u8 *rw, u8 *rx, u32 n) {
    const KaihenJitRange r = {(u32)(rx - g_code_rx), n};
    if (const Result rc = n ? kaihenJitPublishRanges(&g_jit, &r, 1) : 0; R_FAILED(rc)) LOG("[code] kaiHEN didn't take %u bytes of code: %08x\n", n, rc);
}
#else
void code_flush(u8 *rw, u8 *rx, u32 n) { armDCacheFlush(rw, n), armICacheInvalidate(rx, n); }
#endif
}  // namespace n64
// (beside the painter, which works less than the reader does, and before it: the program may be waiting for an answer)
static void before_all_there() { svcSetThreadCoreMask(CUR_THREAD_HANDLE, 1, 1 << 1), svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2A); }  // (the sound: short, and waited for)
static void beside_painter() { svcSetThreadCoreMask(CUR_THREAD_HANDLE, 1, 1 << 1), svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2B); }
// The Advances run here may be much more work than an answer: they go wherever there's nothing else to do. (Code made on the Switch 2 is
// taken out of one core's caches only: there they stay on it)
void plat_joy_starts() {
    beside_painter();
#ifndef __SWITCH2__
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 1, 1 << 1 | 1 << 2);
#endif
}
void plat_worker_starts() { svcSetThreadCoreMask(CUR_THREAD_HANDLE, 2, 1 << 2); }  // (threads start on the program's own core)
void plat_slow_starts() { plat_worker_starts(), svcSetThreadPriority(CUR_THREAD_HANDLE, 0x34); }
static Handle g_reader;
void plat_share_starts() { beside_painter(); }  // (the painter's core, and before it)
// (both on the painter's core: the picture is packed when it has nothing to do, and what's heard, which is little, goes before)
void plat_link_starts(bool ears) { svcSetThreadCoreMask(CUR_THREAD_HANDLE, 1, 1 << 1), svcSetThreadPriority(CUR_THREAD_HANDLE, ears ? 0x2B : 0x2D); }
#ifdef __aarch64__
void plat_pause() { __asm__ volatile("yield"); }
#else
void plat_pause() { __builtin_ia32_pause(); }
#endif
void plat_reader_starts() { g_reader = threadGetCurHandle(), plat_worker_starts(), svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2B); }  // (before what may take long there)
void plat_code_memory(Code &k) { memory::code = &k, k.faults = memory::faults, code_init(k, g_code_rw, g_code_rx, k_code); }
static const char *start_memory(bool everywhere, bool big) {
    if (!memory::open(everywhere)) return "There isn't enough memory here. Open the homebrew menu over a game (hold R while it starts), not from the album.";
#ifndef __SWITCH2__
    if (big && memory::open_code(k_code)) {
        g_code_rw = memory::code_rw, g_code_rx = memory::code_rx;
        LOG("[code] memory: %u MB on big pages, written at %p, run at %p\n", k_code >> 20, g_code_rw, g_code_rx);
        return nullptr;
    }
#endif
    if (const Result rc = jitCreate(&g_jit, k_code); R_FAILED(rc)) return LOG("[code] jitCreate: %08x\n", rc), "This system gives no memory for code.";
    g_jit_on = true;
    // (code found while the program runs is written beside what's running: only memory mapped twice allows it)
#ifndef __SWITCH2__
    if (g_jit.type != JitType_CodeMemory) return "This system's memory for code can't be written while it's used.";
#endif
    if (const Result rc = jitTransitionToExecutable(&g_jit); R_FAILED(rc)) return LOG("[code] executable: %08x\n", rc), "This system doesn't run made code.";
    g_code_rw = (u8 *)jitGetRwAddr(&g_jit), g_code_rx = (u8 *)jitGetRxAddr(&g_jit);
    LOG("[code] memory: %u MB, type %d, written at %p, run at %p\n", k_code >> 20, (int)g_jit.type, g_code_rw, g_code_rx);
    return nullptr;
}

// ---- a fault: where it was goes to the log, and the program ends as with any other error. (The library's handler runs as the thread that failed:
// going back from it would be to the same place, for ever, with the last picture on the screen)
static System *g_system;
static std::atomic<bool> g_stopped;  // by its player: its menu is on the screen
// Three seconds in the same field: what each thread was at goes to the log
void scribe::look() {
    static u32 field, times;
    const System *const s = g_system;
    if (!s || g_stopped || s->frames != field) { field = s ? s->frames : 0, times = 0; return; }
    if (++times != 15 && times != 100) return;
    const auto at = [](Who w) { const char *const t = g_doing[w].load(); return t ? t : "goes on"; };
    LOG("[stopped] field %u, for %u s: the program %s, at %08x (called from %08x); the reader %s; the painter %s\n", field, times / 5, at(THE_PROGRAM), s->cpu.pc, s->cpu.lr, at(THE_READER), at(THE_PAINTER));
    write();
    if (file) fsync(fileno(file));
}
#ifdef DESKTOP
static void look_out() {
    desktop::on_fault([](const char *t) {
        static bool again;
        if (!std::exchange(again, true)) scribe::fault(), LOG("[fault] main memory %p, made code %p, the program at %08x, field %u\n", memory::at, g_code_rw, g_system ? g_system->cpu.pc : 0, g_system ? g_system->frames : 0);
        LOG("%s", t);
        if (!*t) desktop::message("It stopped working. log.txt, beside the program, says where, for who can fix it.");
    });
}
#else
extern "C" {
alignas(16) u8 __nx_exception_stack[0x4000];
u64 __nx_exception_stack_size = sizeof __nx_exception_stack;
extern char _start[];
void __libnx_exception_handler(ThreadExceptionDump *x) {
    static bool again;
    if (!again) {
        again = true, scribe::fault();
        const u64 rx = (u64)g_code_rx, ours = (u64)_start;
        LOG("[fault] kind %x, esr %08x, at %016lx (program +%lx, made code +%lx), address %016lx, lr +%lx, sp %lx\n", x->error_desc, x->esr, x->pc.x, x->pc.x - ours, x->pc.x - rx, x->far.x, x->lr.x - ours, x->sp.x);
        for (u32 k = 0; k < 29; k += 4) LOG("[fault] x%u: %016lx %016lx %016lx %016lx\n", k, x->cpu_gprs[k].x, k < 28 ? x->cpu_gprs[k + 1].x : x->fp.x, k < 28 ? x->cpu_gprs[k + 2].x : 0, k < 28 ? x->cpu_gprs[k + 3].x : 0);
        LOG("[fault] main memory %p, code's copy %p, the program at %08x, field %u\n", memory::at, g_code_rw, g_system ? g_system->cpu.pc : 0, g_system ? g_system->frames : 0);
        const u64 *sp = (const u64 *)x->sp.x;
        for (u32 k = 0, n = 0; k < 512 && n < 24 && !((u64)(sp + k) >> 48); k++) if (sp[k] - ours < 0x2000000) LOG("[fault] called from +%lx\n", sp[k] - ours), n++;
        if (scribe::file) fsync(fileno(scribe::file));
    }
    diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_ShouldNotHappen));
}
}
#endif

// (the library's own exceptions, which nobody takes here, no memory left above all: which it was)
static void unexpected() {
    const std::type_info *const what = abi::__cxa_current_exception_type();
    u64 used = 0, all = 0;
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0), svcGetInfo(&all, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    const struct mallinfo m = mallinfo();
    scribe::fault();
    LOG("[end] %s, at field %u; %zu MB in use, %zu free; of the system's %llu, %llu are taken\n", what ? what->name() : "?", g_system ? g_system->frames : 0, (size_t)m.uordblks >> 20, (size_t)m.fordblks >> 20, (unsigned long long)all >> 20, (unsigned long long)used >> 20);
    abort();
}

// ---- the screen
static EGLDisplay g_display;
static EGLContext g_context;
static EGLSurface g_surface;
static bool start_gl() {
    nwindowSetDimensions(nwindowGetDefault(), 1920, 1080);
    g_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!g_display || !eglInitialize(g_display, nullptr, nullptr) || !eglBindAPI(EGL_OPENGL_API)) return false;
    const EGLint want[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    EGLConfig c;
    EGLint n = 0;
    if (!eglChooseConfig(g_display, want, &c, 1, &n) || !n) return false;
    const EGLint version[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 3, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    g_surface = eglCreateWindowSurface(g_display, c, nwindowGetDefault(), nullptr);
    g_context = eglCreateContext(g_display, c, EGL_NO_CONTEXT, version);
    if (!g_surface || !g_context || !eglMakeCurrent(g_display, g_surface, g_surface, g_context)) return false;
    eglSwapInterval(g_display, 1);
    if (!gladLoadGL()) return false;
    LOG("[gl] %s, %s\n", (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
    return true;
}
#ifdef __SWITCH2__
extern "C" void drako3d_lib_exit(void);  // (it keeps the chip till the process ends, and the next program is in this same one)
#endif
static void stop_gl() {
#ifdef __SWITCH2__
    drako3d_lib_exit();
#endif
    if (!g_display) return;
    eglMakeCurrent(g_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (g_context) eglDestroyContext(g_display, g_context);
    if (g_surface) eglDestroySurface(g_display, g_surface);
    eglTerminate(g_display);
}

static void use_gl(bool on) {  // on the thread that calls
    if (!g_display) return;  // (deko3d is anybody's, one at a time)
    if (on) eglBindAPI(EGL_OPENGL_API), eglMakeCurrent(g_display, g_surface, g_surface, g_context);
    else eglMakeCurrent(g_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
}

// ---- the painter: the thread that draws, on a core of its own, while a program runs
static Thread g_painter;
static void painter(void *r) {
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 1, 1 << 1);
    use_gl(true);
    ((Renderer *)r)->paint_apart();
    use_gl(false);
}
static void start_painter(Renderer *r) {
    if (R_FAILED(threadCreate(&g_painter, painter, r, nullptr, 0x100000, 0x2C, -2))) return;  // (then all is painted here)
    use_gl(false);
    r->set_apart(true), threadStart(&g_painter);
}
static void stop_painter(Renderer *r) {
    if (!g_painter.handle) return;
    r->set_apart(false), threadWaitForExit(&g_painter), threadClose(&g_painter), g_painter = {};
    use_gl(true);
}

// ---- the screen's times, for the pace (pace.h)
#ifdef __SWITCH2__
extern u32 (*g_screen_gives)(const GsvNativeSync &);  // src/gx/paint_dk.cpp
#endif
namespace beat {
std::unique_ptr<Pace> pace;
std::atomic<bool> on;
Thread thread;
Event event;
bool begin() {
    pace = std::make_unique<Pace>(armGetSystemTickFreq()), on = true;
    return on;
}
bool run(void (*f)(void *)) {
    if (R_SUCCEEDED(threadCreate(&thread, f, nullptr, nullptr, 0x4000, 0x2A, 2))) { if (R_SUCCEEDED(threadStart(&thread))) return true; threadClose(&thread); }
    return on = false;
}
#ifdef __SWITCH2__
// (vi, which says it on the other console, never answers a program of this one's: it stops for good, and whoever asks for a service after it.) Each
// picture sent comes with what's reached when the screen leaves it: that's one of its times
GsvSync sync;
u32 slot;
GsvNativeSync given[8];
std::atomic<u32> put, taken;
LEvent more;
void watch(void *) {
    while (on) {
        if (taken == put) { leventWait(&more, 100000000); continue; }
        const GsvNativeSync s = given[taken % 8];
        u32 id;
        u64 target;
        memcpy(&id, &s.data[0], 4), memcpy(&target, &s.data[8], 8);
        bool there = false;
        if (put - taken < 8 && id && R_SUCCEEDED(gsvSyncCheckNative(&sync, &s, &there)) && !there && R_SUCCEEDED(gsvSyncArmEvent(&sync, slot, ~id, target, s.data[4]))) {
            // (one that was there already says nothing of when)
            if (R_SUCCEEDED(eventWait(&event, 100000000))) pace->screen(armGetSystemTick());
            else gsvSyncDisarmEvent(&sync, slot), eventClear(&event);
        }
        taken++;
    }
}
void start() {
    Result rc = gsvOpenSync(&sync);
    if (R_FAILED(rc)) return LOG("[pace] no times of the chip's: %08x\n", rc);
    if (R_FAILED(rc = gsvSyncAllocateSlot(&sync, &slot))) return gsvSyncClose(&sync), LOG("[pace] no room for the screen's times: %08x\n", rc);
    if (R_FAILED(rc = gsvSyncCreateEvent(&sync, slot, &event, true))) return gsvSyncFreeSlot(&sync, slot), gsvSyncClose(&sync), LOG("[pace] no event for the screen's times: %08x\n", rc);
    leventInit(&more, false, true), put = taken = 0;
    begin(), pace->may_follow = true, run(watch);
    g_screen_gives = [](const GsvNativeSync &s) {
        const u32 there = put - taken;  // (one of them is the one on the screen)
        given[put % 8] = s, put++, leventSignal(&more);
        return there ? there - 1 : 0;
    };
}
void stop() {
    if (!pace) return;
    g_screen_gives = nullptr;
    if (on.exchange(false)) leventSignal(&more), threadWaitForExit(&thread), threadClose(&thread);
    eventClose(&event), gsvSyncFreeSlot(&sync, slot), gsvSyncClose(&sync), pace.reset();
}
#else
#ifdef DESKTOP
ViDisplay the_screen, *const display = &the_screen;
#else
// (the screen can be opened once, and the library's window does it before `main`: that one's looked at as it goes by)
ViDisplay *display;
extern "C" Result __real_viOpenDisplay(const char *name, ViDisplay *d);
extern "C" Result __wrap_viOpenDisplay(const char *name, ViDisplay *d) {
    const Result rc = __real_viOpenDisplay(name, d);
    return R_SUCCEEDED(rc) ? display = d, rc : rc;
}
#endif
void watch(void *) { while (on) if (R_SUCCEEDED(eventWait(&event, 100000000))) pace->screen(armGetSystemTick()); }
void start() {
#ifdef DESKTOP
    if (!desktop::sixty()) return;  // (then the program keeps its own time)
#endif
    Result rc = viInitialize(ViServiceType_Default);
    if (R_FAILED(rc)) return LOG("[pace] no screen service: %08x\n", rc);
    if (!display) return viExit(), LOG("[pace] nobody has opened the screen\n");
    if (R_FAILED(rc = viGetDisplayVsyncEvent(display, &event))) return viExit(), LOG("[pace] the screen doesn't say its times: %08x\n", rc);
    begin(), pace->all = true, run(watch);
}
void stop() {
    if (!pace) return;
    if (on.exchange(false)) threadWaitForExit(&thread), threadClose(&thread);
    eventClose(&event), viExit(), pace.reset();
}
#endif
}  // namespace beat

// ---- the sound: a ring the program fills and a thread empties, at 48 kHz
namespace sound {
constexpr u32 RING = 1 << 14, PART = 240, LEFT = 2 * PART, MOST = 8 * PART;  // (frames)
s16 ring[RING][2];
std::atomic<u32> head, tail;
std::atomic<bool> on;
std::atomic<Joy *> advances;  // theirs goes with it
std::atomic<float> loud = 0.8f;
std::atomic<u32> volume;  // Options::volume
std::atomic<u32> dry, full;  // how often there was nothing to play, and the frames there was no room for
// What's heard is as late as what waits here. The least there was in the last half second is kept near LEFT: the program's second isn't the screen's nor
// that of who plays it, and the difference would fill the ring. It's played that little faster, or slower. A program some of whose fields take longer leaves
// it dry at times: then more is kept, until it hasn't happened for a while
std::atomic<u32> least = LEFT, kept = LEFT;
alignas(0x1000) u8 parts[4][0x1000];
Thread thread;
float place;       // between the last frame got and the next
s16 last[2];
std::atomic<float> multiplier{1.f};
Tempo tempo;
bool preserve = false;
void put(const s16 *p, u32 n, u32 rate) {
    const float step = (preserve ? 1.f : multiplier.load(std::memory_order_relaxed)) * rate / 48000.0f * (1 + std::clamp(((float)least - (float)kept) / 192000, -0.0075f, 0.0075f));
    for (u32 k = 0; k < n; k++, p += 2) {
        for (; place < 1; place += step) {
            const u32 h = head.load(std::memory_order_relaxed);
            if (h - tail.load(std::memory_order_acquire) >= RING) { full++; continue; }  // (dropped)
            for (u32 c = 0; c < 2; c++) ring[h % RING][c] = last[c] + (p[c] - last[c]) * place;
            head.store(h + 1, std::memory_order_release);
        }
        place -= 1, last[0] = p[0], last[1] = p[1];
    }
}
void play(void *) {
    AudioOutBuffer b[4]{};
    for (u32 k = 0; k < 4; k++) b[k].buffer = parts[k], b[k].buffer_size = 0x1000, b[k].data_size = PART * 4, audoutAppendAudioOutBuffer(&b[k]);
    bool ready = false;
    u32 parts_now = 0, least_now = RING, wet = 0;
    s16 end[2]{};  // (it doesn't stop at once, nor begin so: that's heard)
    while (on) {
        AudioOutBuffer *free_one = nullptr;
        u32 n = 0;
        if (R_FAILED(audoutWaitPlayFinish(&free_one, &n, 100000000)) || !free_one) continue;
        s16 *to = (s16 *)free_one->buffer;
        u32 t = tail.load(std::memory_order_relaxed);
        const u32 have = head.load(std::memory_order_acquire) - t;
        const bool was = ready;
        ready = ready ? have >= PART : have >= kept + 3 * PART;  // (after running dry it waits for a little of it)
        if (was && !ready) dry++, wet = 0, kept = std::min(kept + 2 * PART, MOST);
        else if (++wet == 2400) wet = 0, kept = std::max(kept - PART / 2, LEFT);
        least_now = std::min(least_now, ready ? have - PART : (u32)kept);
        if (++parts_now == 100) least = least_now, parts_now = 0, least_now = RING;
        for (u32 k = 0; k < PART; k++) {
            for (u32 c = 0; c < 2; c++) to[2 * k + c] = !ready ? end[c] * (s32)(PART - k) / (s32)PART : was ? ring[t % RING][c] : ring[t % RING][c] * (s32)k / (s32)PART;
            t += ready;
        }
        for (u32 c = 0; c < 2; c++) end[c] = ready ? to[2 * (PART - 1) + c] : 0;
        tail.store(t, std::memory_order_release);
        louder(to, 2 * PART, volume);
        if (Joy *const j = advances) j->hear((s16 (*)[2])to, PART, loud);
        armDCacheFlush(to, PART * 4);
        audoutAppendAudioOutBuffer(free_one);
    }
}
void start() {
    if (R_FAILED(audoutInitialize())) return;
    audoutStartAudioOut(), on = true;
    if (R_SUCCEEDED(threadCreate(&thread, play, nullptr, nullptr, 0x8000, 0x2B, -2))) threadStart(&thread);
    else on = false;
}
void stop() {
    if (on.exchange(false)) threadWaitForExit(&thread), threadClose(&thread);
    audoutStopAudioOut(), audoutExit();
}
}  // namespace sound

// ---- where the time goes (tests: N-N:prof looks at three threads from field N on, for ten seconds): each looked at is stopped for a moment.
// profile.bin: the program's place, the translated code's and its size, how many of its places are known, then those (place, address), then
// each look: thread, address, who called
namespace prof {
static u32 from;
#ifdef DESKTOP
static void start() {}
static void stop(const Code &, const n64::Code *) {}
#else
static Thread thread;
static std::vector<u64> looks;
static void look(void *) {
    const Handle who[3] = {envGetMainThreadHandle(), g_reader, g_painter.handle};
    for (u32 n = 0; n < 14000; n++) {
        svcSleepThread(600000 + n * 7919 % 100000);
        for (u32 t = 0; t < 3; t++) {
            if (!who[t] || R_FAILED(svcSetThreadActivity(who[t], ThreadActivity_Paused))) continue;
            ThreadContext c;
            if (R_SUCCEEDED(svcGetThreadContext3(&c, who[t]))) looks.push_back((u64)t), looks.push_back(c.pc.x), looks.push_back(c.lr);
            svcSetThreadActivity(who[t], ThreadActivity_Runnable);
        }
    }
}
static void start() {
    looks.reserve(3 * 3 * 14000);
    const Result r = threadCreate(&thread, look, nullptr, nullptr, 0x4000, 0x2A, 2);
    LOG("[prof] begins: %08x\n", r);
    if (R_SUCCEEDED(r)) threadStart(&thread);
}
static void stop(const Code &k, const n64::Code *other) {  // other: a cartridge's, in the place of the first
    if (!thread.handle) return;
    threadWaitForExit(&thread), threadClose(&thread);
    LOG("[prof] %zu looks\n", looks.size() / 3);
    FILE *f = fopen((k_home + "/profile.bin").c_str(), "wb");
    if (!f) return LOG("[prof] it can't be kept: %s\n", strerror(errno));
    std::vector<u32> places;
    if (other) for (const auto &u : other->units) for (const auto &d : u->doors) places.push_back(d.host), places.push_back(d.pc);
    else for (u32 p = 0; p < 1u << 18; p++) if (k.pages[p] != k.none) for (u32 w = 0; w < 1024; w++) if (k.pages[p][w]) places.push_back(k.pages[p][w]), places.push_back(p << 12 | w << 2);
    const u64 head[4] = {(u64)&log_line, (u64)(other ? other->rx : k.rx), other ? other->size : k.size, places.size() / 2};
    fwrite(head, 8, 4, f), fwrite(places.data(), 4, places.size(), f), fwrite(looks.data(), 8, looks.size(), f), fclose(f), LOG("[prof] %zu places\n", places.size() / 2);
    if (FILE *c = other ? nullptr : fopen((k_home + "/code.bin").c_str(), "wb")) fwrite(k.rw, 1, k.size, c), fwrite(plat_memory(), 1, 24 << 20, c), fclose(c);  // (and that code itself, then the memory)
}
#endif
}  // namespace prof

// ---- the controllers
static FastForward g_ff;
static bool g_allow_ff;
static std::atomic<u32> g_ff_target{0};
static std::atomic<bool> g_ff_mute{false};
static Options g_options;  // this game's
static controls::Player g_players[4];
static std::unique_ptr<Link> g_link;  // Toronja Link
static bool g_wii, g_cartridge;  // what the program's console is
static controls::Kind kind_of(u32 k) { return g_cartridge ? g_options.controls.of_64(k) : g_options.controls.of(k, g_wii); }
// (tests: a second argument has the first controller's buttons by fields, FROM-TO:NAME,..., as the PC's --keys has them)
struct Press { u32 from, to; u16 buttons; s8 x, y, right, up; };
static std::vector<Press> g_presses;
static u32 g_clock;   // the time a program starts at, for runs that must be the same; 0: now
static bool g_gl;     // OpenGL even where there's deko3d
static bool g_early;  // fields begin as soon as they can (pace.h), to compare
static u32 g_told[2];  // the log has each picture sent between these two
static u32 g_size;    // the frame buffer's size, in quarters, whatever the options say; 0: as they do
static u32 g_drawn = 4;  // and as it is
static bool g_here;   // OpenGL isn't given a thread
static bool g_alone;  // the reader has no help with the vertices, and the program always waits for it
static bool g_grab;    // and with this from when the left stick is pressed
static u32 g_fault;  // the field at which the program fails, to see what's kept of it
static u32 g_record;  // the field from which four pictures' drawing goes to scene.gx, for the PC's --play
static s32 g_kind = -1;      // what the first player has; what's pressed is then a full controller's, not a GameCube's
static u32 g_stop = 60;      // the log has each field that takes more than so many milliseconds
static bool g_slow;          // what leaves the translated code is counted, and told each five seconds
static s32 g_others = -1;    // a program started by its name is played with others: how many come to this console's room, or 0: it goes to theirs
static Together::Way g_way;
static bool g_lan;           // and each has its own, joined by the network adapter
constexpr u16 k_next = 0x2000, k_hold = 0x4000, k_joy = 0x8000;  // (no buttons of a GameCube's: "Play the next screen", "Swing it with the stick", and a Joy-Con that goes where the right stick says; with L, as a wheel)
static void read_presses(const char *list) {
    static const struct { const char *name; Press press; } k_names[] = {{"a", {0, 0, Pad::A}}, {"b", {0, 0, Pad::B}}, {"x", {0, 0, Pad::X}}, {"y", {0, 0, Pad::Y}}, {"z", {0, 0, Pad::Z}},
        {"start", {0, 0, Pad::START}}, {"up", {0, 0, Pad::UP}}, {"down", {0, 0, Pad::DOWN}}, {"left", {0, 0, Pad::LEFT}}, {"right", {0, 0, Pad::RIGHT}}, {"l", {0, 0, Pad::L}}, {"r", {0, 0, Pad::R}},
        {"sl", {0, 0, 0, -100, 0}}, {"sr", {0, 0, 0, 100, 0}}, {"sd", {0, 0, 0, 0, -100}}, {"su", {0, 0, 0, 0, 100}}, {"next", {0, 0, k_next}},
        {"pl", {0, 0, 0, 0, 0, -100, 0}}, {"pr", {0, 0, 0, 0, 0, 100, 0}}, {"pd", {0, 0, 0, 0, 0, 0, -100}}, {"pu", {0, 0, 0, 0, 0, 0, 100}}, {"swing", {0, 0, k_hold}}, {"joy", {0, 0, k_joy}}};
    u32 from, to;
    char name[12];
    g_record = g_fault = 0;
    u32 each = 0;  // FROM-TO/EACH:name, pressed a moment each so many
    const auto next = [&](int &n) { return each = 0, sscanf(list, "%u-%u/%u:%11[a-z]%n", &from, &to, &each, name, &n) == 4 || (each = 0, sscanf(list, "%u-%u:%11[a-z]%n", &from, &to, name, &n) == 3); };
    for (int n = 0; next(n); list += n + (list[n] == ',')) for (const auto &k : k_names) if (!strcmp(name, "rec")) g_record = from;
    else if (!strcmp(name, "clock")) g_clock = from;
    else if (!strcmp(name, "fault")) g_fault = from;
    else if (!strcmp(name, "here")) g_here = true;
    else if (!strcmp(name, "grab")) g_grab = true;
    else if (!strcmp(name, "alone")) g_alone = true;
    else if (!strcmp(name, "prof")) prof::from = from;
    else if (!strcmp(name, "scale")) g_size = 4 * std::min(from, 4u);
    else if (!strcmp(name, "quarters")) g_size = std::clamp(from, 4u, 16u);
    else if (!strcmp(name, "gl")) g_gl = true;
    else if (!strcmp(name, "try")) g_try = from;  // (render.h)
    else if (!strcmp(name, "stops")) g_stop = from;
    else if (!strcmp(name, "early")) g_early = true;
    else if (!strcmp(name, "slow")) g_slow = true;
    else if (!strcmp(name, "sent")) g_told[0] = from, g_told[1] = to;
    else if (!strcmp(name, "kind")) g_kind = std::min<u32>(from, controls::NOTHING);
    else if (!strcmp(name, "gba")) { g_options.wireless = to; for (u32 k = 0; k < 4; k++) if (from >> k & 1) g_options.controls.kind[k] = controls::AWAY; }
    else if (!strcmp(name, "own")) { for (u32 k = 0; k < 4; k++) { g_options.layout[k] = to; if (from >> k & 1) g_options.controls.kind[k] = controls::ADVANCE; } }
    else if (!strcmp(name, "show")) g_options.show_fps = from & 1, g_options.show_size = from >> 1 & 1, g_options.show_stats = from >> 2 & 1;
    else if (!strcmp(name, "shape")) g_options.shape = std::min(from, 3u);
    else if (!strcmp(name, "between")) g_options.between = std::min(from, 2u);
    else if (!strcmp(name, "sixty")) g_options.quick = from & 1;
    else if (!strcmp(name, "smaller")) g_options.smaller = from;
    else if (!strcmp(name, "with")) g_others = from, g_way = to == 2 ? Together::NETWORK : Together::WIRELESS;
    else if (!strcmp(name, "lan")) g_lan = true;
    else if (!strcmp(name, "mash")) {  // (attacks, one after another: hbmenu takes some 1000 letters)
        static const u16 k_all[] = {Pad::A, Pad::B, Pad::Y, Pad::A, Pad::B, Pad::X};
        if (&k == k_names) for (u32 f = from, n = 0; f < to; f += 48) g_presses.push_back({f, f + 6, k_all[n++ % 6]});
    }
    else if (!strcmp(name, "taps")) { if (&k == k_names) for (u32 f = from; f < to; f += 150) g_presses.push_back({f, f + 6, Pad::A}); }  // (what's said and asked, to its end)
    else if (!strcmp(k.name, name)) {
        Press p = k.press;
        if (each) for (p.from = from; p.from < to; p.from += each) p.to = p.from + 6, g_presses.push_back(p);
        else p.from = from, p.to = to, g_presses.push_back(p);
    }
}
static bool pressed(const Press &k) { return g_system && g_system->frames >= k.from && g_system->frames < k.to; }
// ---- Game Boy Advances, on this screen or on others'
static JoyPlan g_plan;
static Beside g_beside;
// The port each player's controls are at: their own, or, handed on, an Advance's that has nobody. (One person alone with a game that wants an
// Advance beside a controller)
static u32 g_at[4] = {0, 1, 2, 3};
static bool g_handing[4], g_was_touched;
static std::string g_said_at;
static bool nobody_at(u32 port, u32 but) {
    if (pads::here(port)) return false;
    for (u32 k = 0; k < 4; k++) if (k != but && k != port && g_at[k] == port) return false;
    return true;
}
static void go_at(u32 player, u32 port) {
    if (g_at[player] == port) return;
    g_at[player] = port;
    g_said_at = "Player " + std::to_string(player + 1) + (port == player ? " is back" : " plays player " + std::to_string(port + 1) + "'s Game Boy Advance");
}
static u32 g_quiet[4];  // what closed the settings isn't the program's until it's let go
static controls::Hand fingers_of(u32 k, controls::Kind is) {
    controls::Hand h = pads::hand(k, g_options.controls, is);
    g_quiet[k] &= h.buttons, h.buttons &= ~g_quiet[k];
    if (!k && g_allow_ff && g_options.ff_key) {
        g_ff.sample(k, h.buttons, g_options.ff_key, g_options.ff_toggle);
        if (g_ff.suppressed & controls::ZL) h.trigger[0] = 0;
        if (g_ff.suppressed & controls::ZR) h.trigger[1] = 0;
    }
    return h;
}
// What a player holds, less what's held for the next layout: that isn't the program's
static controls::Hand hand_of(u32 k, bool *next_layout = nullptr) {
    controls::Hand h = fingers_of(k, controls::GAMECUBE);
    const u32 all = g_plan.mask(JoyPlan::HERE) ? g_options.controls.next_layout : 0;
    const bool is = all && (h.buttons & all) == all;
    if (is) h.buttons &= ~all;
    if (next_layout) *next_layout |= is;
    return h;
}
static bool g_layout_changed;
static void hand_on() {  // once a field
    using namespace controls;
    const bool any = g_plan.mask(JoyPlan::HERE);
    bool next = false;
    for (u32 k = 0; k < 4; k++) {
        if (g_at[k] != k && (!any || g_plan.port[g_at[k]] != JoyPlan::HERE || pads::here(g_at[k]))) go_at(k, k);
        Hand h = hand_of(k, &next);
        bool wants = any && g_players[k].wants_next(g_options.controls, g_plan.port[g_at[k]] == JoyPlan::HERE ? ADVANCE : GAMECUBE, h);
        if (!k) for (const Press &p : g_presses) wants |= p.buttons & k_next && pressed(p);
        if (wants && !g_handing[k]) for (u32 j = 1; j <= 4; j++) if (const u32 to = (g_at[k] + j) % 4; to == k || (g_plan.port[to] == JoyPlan::HERE && nobody_at(to, k))) { go_at(k, to); break; }
        g_handing[k] = wants;
    }
    static bool held;
    if (next && !std::exchange(held, next)) {
        const u32 n = std::popcount(g_plan.mask(JoyPlan::HERE));
        u32 &l = g_options.layout[n - 1];
        l = (l + 1) % screens::count(n), g_layout_changed = true;
    }
    held = next;
    int x = 0, y = 0;
    const bool touched = any && pads::touched(x, y);
    if (touched && !g_was_touched) {
        const u32 own = g_options.controls.own;
        const auto in = [&](const Place &p) { return x * 3 >= p.x * 2 && x * 3 < (p.x + p.w) * 2 && y * 3 >= p.y * 2 && y * 3 < (p.y + p.h) * 2; };
        u32 n = 0, to = in(g_beside.game) ? own : 4;
        for (u32 k = 0; k < 4; k++) if (g_plan.port[k] == JoyPlan::HERE && in(g_beside.advance[n++]) && (k == own || nobody_at(k, own))) to = k;
        if (to < 4) go_at(own, to);
    }
    g_was_touched = touched;
}
static void press_advances(System &s) {  // for the next field of theirs
    for (u32 port = 0; port < 4; port++) if (g_plan.port[port] == JoyPlan::HERE) {
        u32 keys = 0;
        for (u32 k = 0; k < 4; k++) if (g_at[k] == port) keys |= g_players[k].advance(g_options.controls, hand_of(k));
        if (g_at[0] == port) for (const Press &p : g_presses) if (pressed(p)) {
            static const std::pair<u16, u32> is[] = {{Pad::A, 1}, {Pad::B, 2}, {Pad::X, 4}, {Pad::START, 8}, {Pad::RIGHT, 16}, {Pad::LEFT, 32}, {Pad::UP, 64}, {Pad::DOWN, 128}, {Pad::R, 256}, {Pad::L, 512}};
            for (auto [from, to] : is) if (p.buttons & from) keys |= to;
        }
        s.joy->press(port, keys);
    }
}
static void use_ports(System &s) {
    const JoyPlan p = g_options.plan(s.wii);
    if (p == g_plan) return;
    g_plan = p;
    if (s.joy) s.joy->change(p);
    else if (p.mask()) if (JoyLink *l = new_gba_link()) s.joy.reset(new Joy(l, p, true));
    sound::advances = p.mask(JoyPlan::HERE) ? s.joy.get() : nullptr;
}
static void read_pad(int port, Pad &p) {
    if (port && !g_presses.empty()) return void(p = {});  // (a test's keys: whoever else is there isn't in it)
    if (!port) pads::update();
    const controls::Kind kind = kind_of(port);
    controls::Hand h = hand_of(port);
    if (g_at[port] != (u32)port) h.buttons = 0, h.stick[0][0] = h.stick[0][1] = h.stick[1][0] = h.stick[1][1] = 0;  // (they're elsewhere)
    if (g_cartridge) g_players[port].n64(g_options.controls, h, p);
    else g_players[port].gamecube(g_options.controls, h, p);
    if (kind != controls::GAMECUBE && kind != controls::N64) p = {};
    else if (!port && !g_at[0]) for (const Press &k : g_presses) if (pressed(k)) {
        p.buttons |= k.buttons & ~(k_next | k_hold | k_joy);
        if (k.x) p.x = 128 + k.x;
        if (k.y) p.y = 128 + k.y;
        if (k.buttons & Pad::L) p.l = 255;
        if (k.buttons & Pad::R) p.r = 255;
    }
}
static void read_wii_pad(int n, WiiPad &p) {
    if (n && !g_presses.empty()) return void(p = {});
    if (!n) pads::update();
    controls::Hand h = fingers_of(n, g_options.controls.of(n, true));
    bool joy = false;
    if (!n && g_kind >= 0 && g_system) for (const Press &k : g_presses) if (pressed(k)) {
        using namespace controls;
        static const std::pair<u16, u32> is[] = {{Pad::A, A}, {Pad::B, B}, {Pad::X, X}, {Pad::Y, Y}, {Pad::UP, UP}, {Pad::DOWN, DOWN}, {Pad::LEFT, LEFT}, {Pad::RIGHT, RIGHT}, {Pad::L, ZL}, {Pad::R, ZR}, {Pad::Z, R}, {Pad::START, PLUS}, {k_hold, L}};
        for (auto [from, to] : is) if (k.buttons & from) h.buttons |= to;
        joy |= k.buttons & k_joy;
        if (k.right) h.stick[1][0] = k.right / 100.0f;
        if (k.up) h.stick[1][1] = k.up / 100.0f;
        if (k.x) h.stick[0][0] = k.x / 100.0f;
        if (k.y) h.stick[0][1] = k.y / 100.0f;
    }
    static controls::Arm hand;
    if (joy) hand.follow(h.stick[1][0], h.stick[1][1], h.buttons & controls::L, 0.005f, h.motion), h.points = true, h.stick[1][0] = h.stick[1][1] = 0, h.buttons &= ~controls::L;
    g_players[n].wii(g_options.controls, g_options.controls.of(n, true), h, p);
}

// ---- the list
static bool ends(const std::string &s, const char *with) { const size_t n = strlen(with); return s.size() > n && !strcasecmp(s.c_str() + s.size() - n, with); }
// Why a program can't go on. (By the system's own dialog: the list's text, drawn in a window something else has used, is cut off by the system within
// a tenth of a second.)
static void tell(const std::string &why) {
    ErrorApplicationConfig c;
    if (R_SUCCEEDED(errorApplicationCreate(&c, why.c_str(), nullptr))) errorApplicationShow(&c);
}
// ---- the screen, 1920x1080. The first Switch's own has 720 lines: in its player's hands only those are drawn, for the graphics chip has less time there
static bool g_docked = true, g_held = false;  // g_held: tests, in the dock as in its player's hands
static u32 g_lines = 1080;
static int on_screen(int v) { return v * (int)g_lines / 1080; }
static bool look_where() {  // true: it was put in its dock, or taken from it
    const bool docked = appletGetOperationMode() == AppletOperationMode_Console && !g_held;
#ifdef DESKTOP
    if (g_system) g_lines = desktop::lines(), desktop::surface(g_lines * 16 / 9, g_lines);  // (the list's are always 1080)
#elif !defined(__SWITCH2__)
    g_lines = docked || g_display ? 1080 : 720;
#endif
    return std::exchange(g_docked, docked) != docked;
}
// What's said over the game's picture
static void write_name(Renderer &r, const std::string &text) {
    const readings::Drawn d = readings::draw({{ui::plain_name(text, 60)}}, on_screen(24), 0xC0000000);
    r.name((const u8 *)d.px.data(), d.w, d.h);
}
static void write_note(Renderer &r, const std::string &text) {
    std::vector<readings::Line> l;
    if (!text.empty()) for (std::string &t : ui::wrap(ui::plain_name(text, 200).c_str(), 56 * 16)) l.push_back({std::move(t)});
    const readings::Drawn d = readings::draw(l, on_screen(32), 0xFF202020);
    r.note(d.w ? (const u8 *)d.px.data() : nullptr, d.w, d.h);
}
// The clock on the wall, as the programs have it: seconds since 1970, but here and not in Greenwich
static s64 ahead() {
    TimeCalendarTime day;
    TimeCalendarAdditionalInfo more;
    return R_SUCCEEDED(timeToCalendarTimeWithMyRule((u64)time(nullptr), &day, &more)) ? more.offset : 0;
}
// ---- the menus
static std::string g_self;                                           // this program's file
static void type(std::string &text, const char *what) {  // the console's keyboard
    SwkbdConfig k;
    if (R_FAILED(swkbdCreate(&k, 0))) return;
    char to[256] = {};
    swkbdConfigMakePresetDefault(&k), swkbdConfigSetInitialText(&k, text.c_str()), swkbdConfigSetGuideText(&k, what), swkbdConfigSetHeaderText(&k, what), swkbdConfigSetStringLenMax(&k, 100);
    if (R_SUCCEEDED(swkbdShow(&k, to, sizeof to))) text = to;  // (nothing may be what they wanted)
    swkbdClose(&k);
}
// The console's Miis, for the Wii's programs (hw/miis.h): those made in its editor, or if there are none, the six it always has
static std::vector<Mii> console_miis() {
    std::vector<Mii> all;
    Result rc = miiInitialize(MiiServiceType_User);
    s32 n = 0;
    bool stock = false;
    if (R_SUCCEEDED(rc)) {
        if (MiiDatabase db; R_SUCCEEDED(rc = miiOpenDatabase(&db, MiiSpecialKeyCode_Normal))) {
            std::vector<MiiCharInfo> have(100);
            static_assert(sizeof(MiiCharInfo) == 0x58);
            rc = miiDatabaseGet1(&db, MiiSourceFlag_Database, have.data(), 100, &n);
            if (R_SUCCEEDED(rc) && n <= 0) stock = true, rc = miiDatabaseGet1(&db, MiiSourceFlag_Default, have.data(), 100, &n);
            if (R_SUCCEEDED(rc)) for (s32 k = 0; k < std::min(n, 100); k++) all.push_back(mii_of_switch((const u8 *)&have[k], stock ? k : -1));
            miiDatabaseClose(&db);
        }
        miiExit();
    }
    LOG("[miis] %zu of the console's, %s (%08x)\n", all.size(), stock ? "the ones it always has" : "made in its editor", rc);
    return all;
}
static FrontHost front_host() {
    FrontHost h;
    h.keep_log = [] { report::Ways w; w.load(k_home + "/logs"), scribe::keep = w.keep; };
    h.save_log = [] { return !report::keep_this(k_home, scribe::all()).empty(); };
    h.home = k_home, h.root = k_root, h.other_theme = k_root + "/3ds-nx/theme.txt";
    if (const ConsoleFont &f = consoleGetDefault()->font; f.tileWidth == 16 && f.tileHeight == 16 && !f.asciiOffset && f.numChars >= 256) h.font = (const u16 *)f.gfx;
    h.read = [](u32 &held, Touch &t) { return pads::update(), held = pads::anybody(), t.on = pads::touched(t.x, t.y), appletMainLoop(); };
    h.sound = [](const s16 *p, u32 n, u32 rate) { sound::put(p, n, rate); };
    h.sounding = [] { return sound::head - sound::tail; };
    h.docked = [] { return look_where(), g_docked; };
    h.effects = true;
#if !defined(__SWITCH2__) && !defined(DESKTOP)
    h.icon_there = home::installed, h.take_icon = home::remove;
    h.put_icon = [](const icon::Shortcut &s, const std::vector<u32> &picture, std::string &why) { return home::install(g_self.c_str(), s, picture, why); };
#endif
    h.type = type;
#ifdef DESKTOP
    h.drives = desktop::drives;
    h.read = [](u32 &held, Touch &t) {  // (a screen may be quicker than sixty a second: what's held repeats by these)
        static u64 due;
        const u64 now = armGetSystemTick(), each = armGetSystemTickFreq() / 62;
        if (due > now && due - now <= each) svcSleepThread(armTicksToNs(due - now));
        return due = std::max(due, now) + each, pads::update(), held = pads::anybody(), t.on = pads::touched(t.x, t.y), appletMainLoop();
    };
#else
    h.net = icon::new_net, h.self = g_self.ends_with(".nro") ? g_self : "", h.console = k_console;
    h.address = [] {
        u32 is = 0;
        if (R_FAILED(nifmInitialize(NifmServiceType_User))) return std::string();
        if (R_FAILED(nifmGetCurrentIpAddress(&is))) is = 0;
        nifmExit();
        char t[24];
        return snprintf(t, sizeof t, "%u.%u.%u.%u", is & 255, is >> 8 & 255, is >> 16 & 255, is >> 24), std::string(is ? t : "");
    };
    h.miis = [] { if (const Result rc = miiLaShowMiiEdit(MiiSpecialKeyCode_Normal); R_FAILED(rc)) LOG("[miis] the editor: %08x\n", rc); };
    h.drive = places::drive, h.network = true;
#endif
    h.arrange = pads::arrange, h.link = k_together, h.now = [] { return (s64)time(nullptr) + ahead(); };
    return h;
}

// The clocks, in MHz: the processor's, the graphics chip's and the memory's. They're only read: 0 where the system doesn't say
static void read_clocks(u32 (&mhz)[3]) {
    mhz[0] = mhz[1] = mhz[2] = 0;
#ifndef __SWITCH2__
    if (R_FAILED(clkrstInitialize())) return;
    const PcvModuleId of[3] = {PcvModuleId_CpuBus, PcvModuleId_GPU, PcvModuleId_EMC};
    for (int k = 0; k < 3; k++) if (ClkrstSession c; R_SUCCEEDED(clkrstOpenSession(&c, of[k], 3))) clkrstGetClockRate(&c, &mhz[k]), clkrstCloseSession(&c), mhz[k] = (mhz[k] + 500000) / 1000000;
    clkrstExit();
#endif
}
static void tell_clocks() {  // (for the log: what a measurement was made with)
    u32 mhz[3];
    read_clocks(mhz);
    if (mhz[0]) LOG("[clocks] processor %u MHz, graphics %u, memory %u; %s\n", mhz[0], mhz[1], mhz[2], g_docked ? "docked" : "handheld");
#ifndef DESKTOP
    LOG("[memory] %u MB in use\n", (u32)(mallinfo().uordblks >> 20));
#endif
}

// ---- what's measured, at the picture's corner (front/readings.h): twice a second
#ifndef DESKTOP
extern "C" char *fake_heap_start, *fake_heap_end;
#endif
// How long each core has had nothing to do. The system says it only of the core that asks: a thread goes to the other two when it's told
namespace cores {
#ifdef DESKTOP
static void here() {}
static void look(u32 (&busy)[3]) { busy[0] = busy[1] = busy[2] = ~0u; }  // (the system knows)
static void stop() {}
#else
struct Seen { u64 idle = 0, at = 0; bool known = false; };
static Seen seen[3];
static std::mutex mutex;
static UEvent ask;
static std::atomic<bool> on;
static Thread thread;
static void here() {
    Seen s;
    s.known = R_SUCCEEDED(svcGetInfo(&s.idle, InfoType_IdleTickCount, INVALID_HANDLE, ~0ull)), s.at = armGetSystemTick();
    const u32 k = svcGetCurrentProcessorNumber();
    std::unique_lock l(mutex);
    if (k < 3) seen[k] = s;
}
static void go_round(void *) {
    while (R_SUCCEEDED(waitSingle(waiterForUEvent(&ask), ~0ull)) && on)
        for (u32 k = 1; k < 3; k++) if (R_SUCCEEDED(svcSetThreadCoreMask(CUR_THREAD_HANDLE, k, 1 << k))) here();
}
static void look(u32 (&busy)[3]) {  // in a hundred, between the last two times: those of the others are as old as the last call
    static Seen last[3];
    if (!on) {
        ueventCreate(&ask, true), on = true;
        if (R_FAILED(threadCreate(&thread, go_round, nullptr, nullptr, 0x2000, 0x2A, 1))) on = false;
        else if (R_FAILED(threadStart(&thread))) threadClose(&thread), on = false;
    }
    here();
    std::unique_lock l(mutex);
    for (u32 k = 0; k < 3; k++) {
        const Seen &a = last[k], &b = seen[k];
        const u64 took = b.at - a.at;
        busy[k] = a.known && b.known && took && armTicksToNs(took) < 2000000000 ? 100 - std::min<u64>(100, (b.idle - a.idle) * 100 / took) : ~0u;
        last[k] = b;
    }
    if (on) ueventSignal(&ask);
}
static void stop() { if (on.exchange(false)) ueventSignal(&ask), threadWaitForExit(&thread), threadClose(&thread); }
#endif
}  // namespace cores

static void measure(System &s) {
    static u64 last;
    static u32 fields, drawn, seen, looks;
    static bool there;
    static readings::Measured m;
    Renderer &r = *s.gx->render;
    const Options &o = g_options;
    const u32 target = g_ff_target.load();
    if (!o.show_fps && !o.show_size && !o.show_stats) { if (std::exchange(there, false)) r.readings(nullptr, 0, 0); last = 0; return; }
    if (last && s.frames - fields < 30) return;
    const u64 now = armGetSystemTick(), took = now - last;
    const double seconds = armTicksToNs(took) / 1e9;
    const bool good = last && seconds < 2;  // (not after a stop)
    if (good) {
        m.shown = (r.drawn - drawn) / seconds, m.made = r.between ? std::max(0.0f, (r.seen_between - seen) / (float)seconds - m.shown) : 0, m.speed = (s.frames - fields) * s.field_seconds() / seconds;
        m.quarters = r.size(), m.largest = g_drawn;
    }
    if (o.show_stats) {
        cores::look(m.core);
        if (looks++ % 2 == 0) {
            u32 mhz[3];
            read_clocks(mhz), m.cpu = mhz[0], m.gpu = mhz[1], m.memory = mhz[2];
            // (the system's count has the whole heap in it, taken at the start: that less the heap, and what malloc has handed out)
            u64 used = 0, all = 0;
            svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0), svcGetInfo(&all, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
            const u64 heap = fake_heap_end - fake_heap_start, given = mallinfo().uordblks;
            m.used = (used >= heap && given <= heap ? used - heap + given : used) >> 20, m.all = all >> 20;
        }
#ifndef __SWITCH2__
        static u32 fd, state;  // (state 0: not tried, 1: it's open, 2: refused)
        if (!state) state = R_SUCCEEDED(nvOpen(&fd, "/dev/nvhost-ctrl-gpu")) ? 1 : 2;
        u32 load = 0;
        m.chip = state == 1 && R_SUCCEEDED(nvIoctl(fd, 0x80044715, &load)) ? std::min(100u, load / 10) : ~0u;  // (tenths of a percent)
#endif
    }
    last = now, fields = s.frames, drawn = r.drawn, seen = r.seen_between;
    if (!good) return;
    auto lines = readings::lines(m, o.show_fps, o.show_size, o.show_stats);
    if (target && o.show_fps) {
        lines[0].text = std::to_string((u32)(m.shown + .5f)) + " FPS";
        lines.insert(lines.begin()+1, {"Speed " + std::to_string((u32)(m.speed*100+.5f)) + "% / " + std::to_string(target) + "%", readings::WHITE});
    }
    const readings::Drawn d = readings::draw(lines, on_screen(24));
    r.readings(d.w ? (const u8 *)d.px.data() : nullptr, d.w, d.h), there = true;
}

// ---- the renderer: deko3d, or OpenGL where there isn't
std::atomic<u32> g_vsync{1};  // (the painters look at it at each picture)
std::atomic<u32> g_smooth{0}, g_screen_rate{0};
static std::atomic<u64> g_longest, g_showing;  // the longest wait for the screen in the painter, and all of them
static Renderer *start_renderer(u32 quarters) {
    g_longest = g_showing = 0;
    static u64 asked;
    const auto waited = [] { const u64 t = armGetSystemTick() - asked; g_longest = std::max(g_longest.load(), t), g_showing += t; };
    if (!g_gl) if (Painter *p = new_dk_painter(quarters, nwindowGetDefault(), [] { asked = armGetSystemTick(); }, waited)) return LOG("[dk] deko3d, %.4gx\n", quarters / 4.0), new_renderer(p);
    if (!g_display && !start_gl()) return nullptr;
    return new_gl_renderer(quarters, [=] {
        static u32 turns = 1;
        if (turns != g_vsync) eglSwapInterval(g_display, turns = g_vsync);
        asked = armGetSystemTick();
        eglSwapBuffers(g_display, g_surface);
        glBindFramebuffer(GL_FRAMEBUFFER, 0), glClear(GL_COLOR_BUFFER_BIT), glFlush();  // (the next buffer is waited for here, not in what's painted next)
        waited();
    });
}

// ---- the list, and the window before a game
struct Chosen { std::string path, title, inside; std::vector<u32> wait; std::unique_ptr<Together> together; };  // wait: what's on the screen until it starts; inside: the disc in the drive, if it's another of the same game
static std::string g_again;                                          // the disc that's to be started again
static bool g_renewed;                                               // the program's file is another version: it's to be started again
static Script g_script;                                              // (tests: what's pressed in the list, as the PC's --front has it)
static Chosen choose() {
    Chosen c;
    System &s = *new System(false);
    Renderer *const r = s.gx->render = start_renderer(8);
    if (!r) return delete &s, tell("The screen can't be drawn on here."), Chosen{};
    r->remember(k_home + "/cache/programs.bin");
    FrontHost h = front_host();
    u32 pictures = 0;
    u64 last = armGetSystemTick(), worst = 0;
    if (!g_script.presses.empty()) h.read = [&, read = h.read](u32 &held, Touch &t) {  // (and how long each picture takes)
        const u64 now = armGetSystemTick();
        worst = std::max(worst, now - last), last = now;
        if (++pictures % 60 == 0) LOG("[front] %u: %.1f ms at worst\n", pictures, armTicksToNs(worst) / 1e6), worst = 0;
        const bool on = read(held, t);
        return g_script.next(held, t), on;
    };
    sound::start();
    {
        const Stage stage{s, 1920, 1080};
        Front front(stage, h);
        c.path = front.choose(), g_renewed = front.again;
        if (!c.path.empty()) c.title = front.name(c.path), c.wait = front.wait(c.path), stage.show(nullptr, c.wait.data()), c.together = std::move(front.together);
    }
    sound::stop(), r->finish();
    delete &s, delete r;
    memory::clear();  // (the program finds it as it was)
    return c;
}

// ---- for tests: the scenes in the folder of that name, recorded by the PC, drawn and kept, to compare one painter's with another's
static std::string play_scenes() {
    const std::string from = k_home + "/scenes/";
    std::vector<std::string> names;
    if (DIR *d = opendir(from.c_str())) {
        while (dirent *e = readdir(d)) if (ends(e->d_name, ".gx")) names.push_back(e->d_name);
        closedir(d);
    }
    std::vector<u32> tries = {0};
    if (FILE *f = fopen((from + "tries.txt").c_str(), "r")) { tries.clear(); for (u32 t; fscanf(f, "%x", &t) == 1;) tries.push_back(t); fclose(f); }
    std::vector<u8> all;
    for (const std::string &n : names) for (const u32 t : tries) {
        if (t == tries[0]) {
            all.clear();
            if (FILE *f = fopen((from + n).c_str(), "rb")) {
                fseek(f, 0, SEEK_END), all.resize(ftell(f)), rewind(f);
                if (fread(all.data(), 1, all.size(), f) != all.size()) all.clear();
                fclose(f);
            }
        }
        g_try = t, g_quick_colors = !(t & 32);
        memory::clear();
        System &s = *new System(n[0] == 'w');
        Renderer *r = s.gx->render = start_renderer(g_size ? g_size : 8);
        if (!r) return "Nothing draws here.";
        r->remember(from + "programs.bin"), r->patient(true);
        Picture p;
        FILE *f = fopen((from + n + ".show").c_str(), "rb");
        bool good = f && fread(&p, sizeof p, 1, f) == 1;
        if (f) fclose(f);
        // (the first plays make its programs; the last four are measured)
        u64 chip = 0, t0 = 0, counted[4]{};
        const u32 times = tries.size() > 1 ? 7 : 10, first = times - 4;
        for (u32 k = 0; good && k < times; k++) {
            if (k == first) chip = r->chip, t0 = r->painting, std::copy(g_counted, g_counted + 4, counted);
            if ((good = s.gx->play(all))) s.gx->flush(), r->present(s, p.addr, p.stride, p.width, p.on ? p.height : 0, 1440, 1080, 240), r->finish();
        }
        if (good && tries.size() == 1) r->keep(from + n + (g_display ? ".gl" : ".dk")), r->finish();
        if (good && !g_display) LOG("[scene] %s, %x: the chip %.2f ms, painting %.2f; %.2f million fragments, %.2f passed, %.0f thousand vertices, %.0f triangles\n", n.c_str(), t, (r->chip - chip) / 4e6, armTicksToNs(r->painting - t0) / 4e6,
            (g_counted[0] - counted[0]) / 4e6, (g_counted[1] - counted[1]) / 4e6, (g_counted[2] - counted[2]) / 4e3, (g_counted[3] - counted[3]) / 4e3);
        if (!good || tries.size() == 1) LOG("[scene] %s: %s, %u programs, %u textures\n", n.c_str(), good ? "drawn" : "not read", r->programs.load(), r->textures);
        delete &s, delete r;
    }
    return names.empty() ? "There are no scenes." : "";  // (nothing to press at the end)
}

static void use_filter(Renderer &r) { const Filter *f = filters::find(g_options.filter); r.filter(f ? f->text : ""); }
static void use_sizes(Renderer &r) {
    g_drawn = g_size ? g_size : g_options.quarters(g_docked);
    r.largest(g_drawn), r.sized(g_options.least(g_drawn)), r.slanted(g_options.samples()), r.patient(g_options.patient);
}
static u32 g_x = 240, g_w = 1440;  // the picture's place on a screen of 1920x1080, all of its height
static void show(System &s, const Picture &p) { s.gx->render->present(s, p.addr, p.stride, p.width, p.on ? p.height : 0, on_screen(g_w), g_lines, on_screen(g_x)); }
// What there is beside the picture: this console's Advances, or a picture of the player's own
static void use_screens(Renderer &r) {
    int at[4] = {(int)g_x * 2 / 3, 0, (int)g_w * 2 / 3, 720};
    g_beside = {};
    if (const u32 n = std::popcount(g_plan.mask(JoyPlan::HERE))) {
        g_beside = screens::places(n, g_options.layout[n - 1], g_options.mirrored, g_w == 1920);
        Beside b = g_beside;
        const auto here = [](Place &p) { p.x = on_screen(p.x), p.y = on_screen(p.y), p.w = on_screen(p.w), p.h = on_screen(p.h); };
        here(b.game);
        for (u32 k = 0; k < n; k++) here(b.advance[k]);
        r.around(nullptr, on_screen(1920), g_lines), r.beside(&b, g_lines);
        const Place &g = g_beside.game;
        at[0] = g.x * 2 / 3, at[1] = g.y * 2 / 3, at[2] = g.w * 2 / 3, at[3] = g.h * 2 / 3;
    } else {
        Around a;
        a.x = at[0], a.w = at[2];
        const bool is = !g_options.around.empty() && around::read(g_options.around, a, g_w == 1920);
        r.beside(nullptr, g_lines), r.around(is ? &a : nullptr, on_screen(1920), g_lines);
        at[0] = a.x, at[1] = a.y, at[2] = a.w, at[3] = a.h;
    }
    std::copy(at, at + 4, pads::place);
}
// The picture's shape: at the start, and when the menu closes over the game. (Not at once behind it: the picture there was drawn with the other one.)
// What the program can see of it is the room's when others play; and a Wii's looks at it once, as it starts
static void use_shape(System &s, Together *others) {
    const Together::Setup room = others ? others->setup() : Together::Setup{};
    if (!s.wii) s.set_widen(others ? room.widen : g_options.shape == Options::MORE), s.gx->render->widen = s.widen, s.wide = s.widen || g_options.shape == Options::STRETCHED;
    else if (!s.frames) s.wide = others ? room.wide : g_options.wide(true);
    g_w = s.wide ? 1920 : 1440, g_x = (1920 - g_w) / 2;
}
static bool g_lan_taken;  // the console's own network is the one with those it plays together with
static u32 g_linked;      // Toronja Link, as it was asked for last
static void use_link(System &s) {
    const bool others = g_lan_taken || (g_plan.mask(JoyPlan::AWAY) && g_plan.wireless);
    const u32 want = g_options.link == 2 && others ? 0 : g_options.link;
    if (g_options.link && !want) LOG("[link] the console's own network is taken by the others\n");
    if (want == g_linked) return;
    s.gx->render->share(nullptr), pads::linked = nullptr, g_link.reset();
    if ((g_linked = want)) g_link.reset(new_link(want == 2)), s.gx->render->share(g_link.get()), pads::linked = [](controls::Hand &h) { return g_link && g_link->hand(h); };
}
static constexpr u32 k_leaves = 90;  // + and - held this many pictures leave the program: less, and it's its settings that open
static void use_loudness(System &s) { g_vsync = g_options.vsync, g_smooth = g_options.between, sound::volume = g_options.volume, sound::loud = g_options.unheard ? 0 : 0.8f, s.remotes_loud = g_options.remotes_heard() ? 0.6f : 0, s.remotes_felt = g_options.remotes_felt(), s.motors = !g_options.still, s.quick = g_options.quick && !s.same, mic::choose(g_options.microphone), s.plug_in(g_options.microphone != mic::OFF); }

static Cheats g_cheats;
static void use_cheats(System &s) {  // what's chosen, if it isn't as it was
    static u32 changes = 0, on = 0;
    if (g_cheats.book.changes != changes || g_options.cheats != on) s.use_codes(g_cheats.book, on = g_options.cheats), changes = g_cheats.book.changes;
}
static std::unique_ptr<Textures> g_textures;
static void use_textures(System &s) {
    static u32 was = 0;
    const u32 now = (g_cheats.pack && g_options.pack) | g_options.dump << 1;
    if (now == was || !s.disc || !s.gx->render) return;
    s.gx_now(), was = now;
    auto next = now ? std::make_unique<Textures>(k_home, s.disc->id, now & 1, now >> 1) : nullptr;
    s.gx->render->pack(next.get(), 512 << 20), g_textures = std::move(next);
}
static bool g_anew;  // the player wants it from the beginning, for what they've changed
// The program stops, and its settings are shown over its last picture until they're closed. True: it's left
static void use_paks(System &s) {  // (n64/machine.h)
    if (!s.other) return;
    n64::GbCart::written = shelf::written;
    static constexpr n64::Pak k_paks[] = {n64::Pak::BOTH, n64::Pak::RUMBLE, n64::Pak::MEMORY, n64::Pak::TRANSFER, n64::Pak::NONE};
    for (u32 k = 0; k < 4; k++) static_cast<n64::Deck &>(*s.other).plug(k, k_paks[std::min<u32>(g_options.pak[k], Options::PAKS - 1)], g_options.cartridge[k], g_options.kept[k], k_home + "/transfer/before");
}
static bool stop(System &s, const Picture &p, const Chosen &c, Together *others) {
    Renderer &r = *s.gx->render;
    std::string filter = g_options.filter;
    r.finish(), s.mixer.finish(), r.as_is = true, r.hurry = false;
    FrontHost h = front_host();
    u32 held = 0, n = 0, measuring = 0;
    float cost = 0;
    h.read = [&, read = h.read](u32 &b, Touch &t) { const bool on = read(b, t); return held = pads::leaving() ? held + 1 : 0, on && held <= k_leaves; };
    h.filter_cost = [&] { return cost; }, h.alike = others;
    h.holder = pads::who(g_options.controls, s.wii, false, g_options.controls.linked);
    h.holding = [&] { return pads::holding(h.holder, g_options.controls, kind_of(h.holder.player)); };
#ifdef DESKTOP
    h.in_menus = [] { pads::played(false); };
#endif
    const int asked = Front::settings(h, g_options, c.path, s.wii, true, c.title, [&](const u32 *over) {
        if (g_options.filter != filter) filter = g_options.filter, use_filter(r), measuring = 8, cost = 0;  // (what it takes is seen some pictures later)
        if (over) r.note((const u8 *)over, 1280, 720, true);
        if (over || measuring) show(s, p), r.finish();
        else svcSleepThread(16000000);
        if (measuring && !--measuring) cost = (r.chip_showing / 100000) / 10.0f;
        if (s.joy && n++ % 2) s.joy->still();
    }, {}, false, {s.languages(), s.disc && of_fifty(s.disc->id), (int)s.language, s.wii ? s.wide : -1, !g_quick_colors, g_cartridge}, s.disc ? &g_cheats : nullptr);
#ifdef DESKTOP
    pads::played(true);
#endif
    use_cheats(s), use_textures(s), use_paks(s);
    r.as_is = false, r.between = g_options.between, r.note(nullptr, 0, 0);
    look_where(), use_sizes(r);
    if (!others) {
        // (one of them may be about to use the network another had)
        const JoyPlan p = g_options.plan(s.wii);
        if (p.mask(JoyPlan::AWAY) && p.wireless && g_linked == 2) s.gx->render->share(nullptr), pads::linked = nullptr, g_link.reset(), g_linked = 0;
        use_ports(s);
        if (s.joy && g_options.link != g_linked) s.joy->settle();
    }
    use_link(s), use_shape(s, others), use_screens(r), use_loudness(s);
    for (controls::Player &w : g_players) w.settling = 30;
    std::fill_n(g_quiet, 4, ~0u);
    if (asked == Menu::AGAIN) g_anew = true;
    return asked == Menu::LEAVE || g_anew;
}

// ---- one program, until it's left. What went wrong, or nothing
static std::string play(Chosen &chosen) {
    const std::string &path = chosen.path, name = short_name(path);
    const bool program = ends(name, ".dol") || ends(name, ".elf"), cartridge = n64::named_as_rom(name);
    std::unique_ptr<Disc> disc;
    std::string why;
    if (!program && !cartridge && !(disc = open_disc(chosen.inside.empty() ? path : chosen.inside, k_home + "/common.key", why))) return why;
#ifdef DESKTOP
    desktop::title(chosen.title);
#endif
    System &s = *new System(disc && disc->wii);
    g_system = &s;
    if (g_slow) s.count_slow();
    s.disc = disc.get(), s.worker.background = s.keeper.background = s.mixer.background = s.aside.background = true, s.aside.starts = plat_slow_starts, s.aside.waited = &g_spent.translating, s.mixer.starts = before_all_there, s.mixer.waited = &g_spent.mixing;
    look_where();
    g_smooth = g_options.between;
    s.gx->render = start_renderer(g_drawn = g_size ? g_size : g_options.quarters(g_docked));
    if (!s.gx->render) return "OpenGL doesn't start here.";
    g_ff = {};
    g_allow_ff = !chosen.together && !g_options.link && controls::can_be_held(g_options.ff_key);
    // With others, what the program can see of this console is what all have
    Together *const others = chosen.together && chosen.together->what() == Together::ALIKE ? chosen.together.get() : nullptr;
    s.same = others, use_shape(s, others), s.speak(others ? others->setup().language : g_options.speaks(s.languages()));
    LOG("[game] %s%s%s; %s; on a %s, %s, %.4gx, shape %d, between %u, %s\n", chosen.title.c_str(), disc ? ", " : "", disc ? disc->id : "", name.c_str(), k_console, g_docked ? "docked" : "handheld", g_drawn / 4.0, (int)g_options.shape, g_options.between,
        chosen.together ? "with others" : "alone");
    LOG("[language] the program finds %s\n", language::k_names[s.language]);
    if (chosen.together && !others) s.lan_on(*chosen.together);
    g_lan_taken = chosen.together && chosen.together->way() == Together::WIRELESS;
    look_where();  // (whether there's OpenGL is known now)
    if (!chosen.wait.empty()) s.gx->render->note((const u8 *)chosen.wait.data(), 1280, 720, true), s.gx->render->present(s, 0, 1280, 640, 0, on_screen(1440), g_lines, on_screen(240)), s.gx->render->finish();
    s.gx->render->between = g_options.between, use_sizes(*s.gx->render);
    if (disc && !s.wii) s.other_disc = [games = std::make_shared<Games>()](const Disc &now) { return games->home = k_home, games->next_disc(now); };
    Host h;
    h.saves = k_home + "/saves/" + (disc ? std::string(disc->id) : path.substr(path.rfind('/') + 1));
    mkdir(h.saves.c_str(), 0777);
    const std::string programs = h.saves + "/programs.bin";
    if (!others || others->saves() == h.saves) h.home = k_home;
    else h.saves = others->saves();  // (what a room has saved, that came to this console: in a folder of its own)
    if (s.wii) h.miis = console_miis();
    if (chosen.together) g_options.wireless = 0;  // (the consoles' own network is taken)
    h.letters = ui::g_font = front_host().font;
    h.sound = [](const s16 *p, u32 n, u32 rate) { if (g_ff_mute.load(std::memory_order_relaxed)) return;
        if (sound::preserve) sound::tempo.feed(p, n, rate, sound::multiplier.load(std::memory_order_relaxed), sound::put);
        else sound::put(p, n, rate);
        if (g_link) g_link->sound(p, n, rate); };
    h.pad = read_pad, h.wii_pad = read_wii_pad, g_wii = s.wii, g_cartridge = cartridge, pads::sensors(true);
    if (others) {
        others->held = read_pad, others->held_remote = read_wii_pad;
        h.pad = [=](int k, Pad &p) { if (!others->pad(k, p)) read_pad(k, p); };
        h.wii_pad = [=](int k, WiiPad &p) { if (!others->remote(k, p)) read_wii_pad(k, p); };
    }
    h.feel = [=](int port, const Feel &f) {
        if (const int k = others ? others->here(port) : port; k >= 0) feel::put(k, f, pads::sides(k, g_options.controls, kind_of(k)), (u32)k == g_options.controls.own);
    };
    h.console = [](const char *t, u32 n) { LOG("[program] %.*s", (int)n, t); };
    u64 held = 0, ticks = armGetSystemTick(), busy = 0, worst = 0, since = ticks, late = 0;
    u64 painted = 0, waited = 0, chip = 0, painted_before = 0, waited_before = 0;
    u32 drawn = 0;  // pictures seen until the last time it was told
    u64 last_wait = 0;  // for the reader, at the field's end
    // What's read and shown after the program has gone on to its next field, when nothing else asks for it now: the reader's a millisecond behind it at the end of
    // a busy one. No more than a field is
    u64 began = 0, last_shown = 0;
    u32 asked_for = s.gx->render->shows;  // pictures, so far
    const auto drawer = [&]() -> Renderer & { return s.gx_now(), *s.gx->render; };  // for those that change something of what's shown
    Spent before;
    u32 drew = 0;
    u32 note_until = 0, layout_until = 0, disc_until = 0;
    int in_drive = disc ? disc->number : 0;
    Picture last{};
    // The others are waited for: this console isn't stuck, and its player can go
    if (others) others->waiting = [&, told = std::string(), gone = 0u, from = 0u](const std::string &w) mutable {
        Renderer &r = *s.gx->render;
        if (from != s.frames) from = s.frames, told.clear(), gone = 0;
        s.gx_now();
        if (w != told) told = w, write_note(r, w + " (Hold + and - to leave)"), note_until = s.frames + 1;
        r.finish(), r.as_is = true, r.began = 0, show(s, last), r.finish(), r.as_is = false;
        pads::update(), gone = pads::leaving() ? gone + 1 : 0;
        return gone < k_leaves && appletMainLoop();
    };
    h.stands = [&](const std::function<bool()> &over) {
        Renderer &r = *s.gx->render;
        const bool ours = !note_until;
        if (ours) s.gx_now(), write_note(r, "Waiting for the game's file (Hold + and - to leave)"), note_until = ~0u;
        for (u32 gone = 0; !over();) {
            s.gx_now();
            if (std::string w; places::news(w)) write_note(r, w.empty() ? "" : w + " (Hold + and - to leave)"), note_until = w.empty() ? s.frames : ~0u;
            r.finish(), r.as_is = true, r.began = 0, show(s, last), r.finish(), r.as_is = false;
            pads::update(), gone = pads::leaving() ? gone + 1 : 0;
            if (gone > k_leaves || !appletMainLoop()) return s.quit = true, void(places::g_patience.seconds = 0);
        }
        if (ours) note_until = s.frames;
        asked_for = s.gx->render->shows;
    };
    bool fast = false;
    u32 ff_indicator_side = 0;
    u64 ff_since = 0;
    double ff_elapsed = 0;
    const auto speed = [&](bool enable) {
        if (enable == fast) return;
        s.gx_now();
        fast = enable;
        g_ff_mute = fast && g_options.ff_audio == 1;
        sound::tempo.reset();
        sound::preserve = fast && g_options.ff_audio == 0;
        g_ff_target = fast ? g_options.ff_percent() : 0u;
        sound::multiplier = fast && g_options.ff_audio != 1 ? g_options.ff_percent()/100.f : 1.f;
        ff_since = armGetSystemTick();
        ff_elapsed = 0;
        g_vsync = fast ? 0u : g_options.vsync;
        g_smooth = fast ? 0u : g_options.between;
        s.gx->render->between = fast ? 0u : g_options.between;
        // Rebase the screen scheduler after leaving uncapped presentation.
        if (beat::pace) beat::pace->restart_timing();
        if (!fast && ff_indicator_side) s.gx->render->name(nullptr, 0, 0), ff_indicator_side = 0;
    };
    h.present = [&](const Picture &p) {
        last = p;
        if (g_options.show_stats) cores::here();  // (this core's: what's measured is asked for from the reader's)
        if (chosen.together) if (const std::string w = chosen.together->said(); !w.empty()) write_note(drawer(), w), note_until = s.frames + 240;
        if (g_link) if (const std::string w = g_link->said(); !w.empty()) write_note(drawer(), w), note_until = s.frames + 240;
        if (s.joy) if (const std::string w = s.joy->said(); !w.empty()) LOG("[gba] %s\n", w.c_str()), write_note(drawer(), w), note_until = s.frames + 240;
        if (!g_said_at.empty()) write_note(drawer(), std::exchange(g_said_at, {})), note_until = s.frames + 120;
        if (std::string w; places::news(w)) write_note(drawer(), w.empty() ? "" : w + " (Hold + and - to leave)"), note_until = w.empty() ? 0 : ~0u;
        if (note_until && s.frames >= note_until) note_until = 0, drawer().note(nullptr, 0, 0);
        if (const u32 n = std::popcount(g_plan.mask(JoyPlan::HERE)); std::exchange(g_layout_changed, false) && n)
            use_screens(drawer()), write_name(*s.gx->render, screens::name(n, g_options.layout[n - 1])), layout_until = s.frames + 150, ff_indicator_side = 0;
        if (s.disc && s.disc->number != in_drive) {
            in_drive = s.disc->number, disc_until = s.frames + 180;
            write_name(drawer(), "Disc " + std::to_string(in_drive + 1));
            ff_indicator_side = 0;
        }
        if (disc_until && s.frames >= disc_until) disc_until = 0, ff_indicator_side = 0, drawer().name(nullptr, 0, 0);
        if (layout_until && s.frames >= layout_until) {  // (kept once they've stopped at one)
            layout_until = 0, ff_indicator_side = 0, drawer().name(nullptr, 0, 0);
            s.keeper.post([o = g_options, to = settings_file(front_host(), path)] { o.save(to); });
        }
        const u32 ff_size = (on_screen(24) * 95u + 50u) / 100u;
        if (fast && !disc_until && !layout_until && ff_indicator_side != ff_size) {
            // Premultiplied RGBA: two left-pointing triangles, independent of Show FPS.
            const u32 side = ff_indicator_side = ff_size, w = side * 2 + 2, h = side + 2;
            std::vector<u32> px(w * h, 0);
            for (u32 y = 0; y < side; ++y) for (u32 x = 0; x < side * 2; ++x) {
                const u32 local = x % side;
                const int dy = std::abs(int(2*y+1) - int(side));
                if (local < side/5 || local >= side*4/5 || dy > int((local-side/5)*2)) continue;
                // A one-pixel border, leaving previously painted white pixels intact.
                for (u32 j = y; j <= y + 2; ++j) for (u32 i = x; i <= x + 2; ++i)
                    px[j*w+i] |= 0xff000000;
                px[(y+1)*w+x+1] = 0xffffffff;
            }
            drawer().name(reinterpret_cast<const u8 *>(px.data()), w, h);
        }
        if (prof::from && s.frames == prof::from) prof::start();
        const u64 t0 = armGetSystemTick(), read_by_now = g_spent.reader;
        const u32 here = g_plan.mask(JoyPlan::HERE);
        const bool turned = look_where(), later = s.feeder->reader.background && !s.other && ((beat::pace && g_vsync) || s.field_seconds() >= 0.0175) && !others && !here && !turned && !g_options.skip && !g_options.between && !g_record;
        if (later) s.feeder->finish(last_shown);
        else s.gx_now();
        if (g_grab && pads::hand(0, g_options.controls, controls::GAMECUBE).buttons & controls::L3 && s.frames > g_record + 60) g_record = s.frames;
        if (g_fault && s.frames >= g_fault) *(volatile u32 *)0x10 = 0;
        if (g_record && s.frames == g_record) s.gx->record((k_home + "/scene.gx").c_str());
        if (s.gx->recording && s.frames == g_record + 8) {
            fclose(s.gx->recording), s.gx->recording = nullptr, s.gx->recorded = {};
            if (FILE *f = fopen((k_home + "/scene.gx.show").c_str(), "wb")) fwrite(&p, sizeof p, 1, f), fclose(f);
        }
        Renderer &r = *s.gx->render;
        last_wait += g_spent.reader - read_by_now;
        if (turned) use_sizes(r), use_screens(r);
        if (here) {
            static std::vector<u32> px;
            for (u32 k = 0, n = 0; k < 4; k++) if (here >> k & 1) { if (s.joy->picture(k, px)) r.advance(n, px.data()); n++; }
        }
        const auto end = [&s, p, b = began] { s.gx->flush(), measure(s), s.gx->render->began = b, show(s, p), s.gx->render->began = 0; };
        if (later) last_shown = s.feeder->after(end), asked_for++;
        else end(), asked_for = r.shows;
        const u64 now = armGetSystemTick();
        const u64 painting = r.painting;
        if (const auto ms = [](u64 t) { return armTicksToNs(t) / 1e6; }; ms(now - ticks) > g_stop)  // (a stop that's felt: whose it was)
            LOG("[slow] field %u: %.0f ms, %.0f of them for the painter, who painted for %.0f: graphics %.0f, of it textures %.0f; translating %.0f; waiting for the disc %.0f; %u programs so far\n", s.frames, ms(now - ticks), ms(r.waited - waited_before), ms(painting - painted_before),
                ms(g_spent.graphics - before.graphics), ms(g_spent.textures - before.textures), ms(g_spent.translating - before.translating), ms(g_spent.disc - before.disc), r.programs.load());
        waited_before = r.waited, painted_before = painting;
        busy += t0 - ticks, worst = std::max(worst, t0 - ticks), late += armTicksToNs(t0 - ticks) > 16600000;
        ticks = now;
        const bool leaving = pads::leaving();
        if ((leaving && !held) || (g_link && g_link->menu())) {
            s.gx_now();
            g_ff = {};
            speed(false);
            if (others) others->stopped(true);
            g_stopped = true, held = stop(s, p, chosen, others) ? k_leaves + 1 : 1, g_stopped = false, ticks = armGetSystemTick();
            g_allow_ff = !chosen.together && !g_options.link && controls::can_be_held(g_options.ff_key);
            if (others) others->stopped(false);
            if (!pads::leaving() && held <= k_leaves) held = 0;
            asked_for = r.shows;
        } else held = leaving ? held + 1 : 0;
        if (held > k_leaves || !appletMainLoop()) s.quit = true;
        if (s.frames % 1800 == 300) tell_clocks();
        if (s.frames % 300 == 0) s.tell_slow();
        if (s.frames % 300 == 0) {  // (what isn't graphics is the program's code; drawing is the part of graphics in OpenGL)
            const Spent &p = g_spent;
            const auto each = [](u64 t) { return armTicksToNs(t) / 300e6; };
            LOG("[speed] field %u: %.1f a second, %.2f ms of work each (worst %.1f, %llu over 16.6): sending graphics %.2f, waiting for their reader %.2f (%.2f here; %.1f times told late), who took %.2f, of it drawing %.2f, of it textures %.2f (%u KB read); waiting for the painter %.2f, who paints %.2f; the graphics chip %.2f (to the screen, the last one, %.2f); %u vertices; translating %.2f (%u); %u draws, %u copies, %.1f pictures a second, %.1f of them seen, %u reads back; %u programs, %u textures, %u MB of code, %u accesses in it not to memory, done %.0f times; showing at worst %.1f; sound dry %u times, %u dropped, waited for %.2f ms; looking for its waits %.2f (%.1f times, %u instructions, %.1f times known), %.0f%% of its time saved\n",
                s.frames, 300e9 / armTicksToNs(ticks - since), each(busy), armTicksToNs(worst) / 1e6, (unsigned long long)late, each(p.walking), each(p.reader), each(last_wait), p.told_late / 300.0, each(p.graphics), each(p.drawing), each(p.textures), (u32)(p.hashed / 300 >> 10), each(r.waited - waited), each(painting - painted - std::min(painting - painted, g_showing.exchange(0))), (r.chip - chip) / 300e6, r.chip_showing / 1e6, p.vertices / 300, each(p.translating), p.translated,
                p.draws / 300, p.copies / 300, p.pictures * 1e9 / armTicksToNs(ticks - since), (r.drawn - drawn) * 1e9 / armTicksToNs(ticks - since), p.peeks / 300, r.programs.load(), r.textures, s.code.size >> 20, s.code.sites_away, p.away / 300.0, armTicksToNs(g_longest.exchange(0)) / 1e6, sound::dry.exchange(0), sound::full.exchange(0), each(p.mixing), each(p.waits), p.tried / 300.0, p.stepped / 300, p.held / 300.0, p.saved / (3.0 * s.hz() / 60));
            if (s.cpu.slower) LOG("[slower] %.2f times\n", 1 + s.cpu.slower / 256.0);
            if (static bool told; beat::pace && beat::pace->given_up && !std::exchange(told, true)) LOG("[pace] by the screen's times the program goes slower than it can: it goes by a clock of its own\n");
            if (beat::pace && g_vsync) {
                const Pace::Told t = beat::pace->told();
                LOG("[pace] from the controllers to the screen: %.1f ms, %.2f pictures before; %u late; begins %.1f ms before (%.1f of guard, %.1f ahead), the screen's each %.3f, at most %.2f off\n", armTicksToNs(t.held) / 1e6, t.before, t.late,
                    armTicksToNs(t.lead) / 1e6, armTicksToNs(t.guard) / 1e6, armTicksToNs(t.ahead) / 1e6, armTicksToNs(t.each * 100) / 1e8, armTicksToNs(t.stray) / 1e6);
            }
            if (s.gave_way) LOG("[later] %u slices of threads left for the next field so far\n", s.gave_way);
            LOG("[sound] %u ms wait to be heard, at least; dry %u times, %u left out, so far\n", (u32)sound::least / 48, (u32)sound::dry, (u32)sound::full);
            if (g_link) g_link->fps = (u32)(0.5 + 300e9 / armTicksToNs(ticks - since));
            if (u32 n = 0; g_options.smaller) { const u32 q = r.size(&n); LOG("[size] %u.%02u times the console's, changed %u times so far\n", q / 4, q % 4 * 25, n); }
            if (r.between || g_options.skip) LOG("[pictures] %u left out so far; %u in between, %u not, %u fields filled; time for %u of each; %u seen; %.2f ms of thinking each\n", r.skipped, r.made_between.load(), r.refused_between.load(), r.filled_between.load(), r.room_between.load(), r.seen_between.load(), armTicksToNs(r.thinking_between) / 1e6 / std::max(1u, r.made_between + r.refused_between));
            if (r.missing) LOG("[effects] %u draws without theirs so far\n", r.missing.load());
            if (s.joy) LOG("[gba] waited for %.2f ms each\n", each(p.joy));
            if (others) LOG("[together] %s\n", others->log().c_str());
            if (!p.draws && drew) LOG("[stuck]\n"), s.tell_state();  // (nothing was drawn in five seconds)
            drew = p.draws;
            last_wait = busy = worst = late = 0, waited = r.waited, painted = painting, chip = r.chip, drawn = r.drawn, since = ticks, g_spent = {};
        }
        before = g_spent;
    };
    // The screen shows sixty pictures a second and is waited for: that keeps the time. Not for a European program's fifty, nor with nobody waiting for the screen
    // (Options::vsync): they're held to their own
#ifdef DESKTOP
    const bool g_other_pace = !beat::pace;  // (a screen of a hundred and forty-four, say)
#else
    constexpr bool g_other_pace = false;
#endif
    u64 due = 0, should = 0;
    u32 left_out = 0;
    double waited_for_them = 0, behind = 0, kept_waiting = 0;
    u64 present_at = armGetSystemTick(), waited_here = 0, reader_here = 0, own_since = 0;
    const auto r_waited = [&](System &s) {
        const u64 w = s.gx->render->waited - std::exchange(waited_here, s.gx->render->waited), all = g_spent.reader >= reader_here ? g_spent.reader - reader_here : g_spent.reader;
        reader_here = g_spent.reader;
        return s.feeder->reader.background ? std::min(w, all) : w;
    };
    h.present = [&, next = h.present](const Picture &p) {
        // (what was waited for the others isn't this console being slow)
        if (others) if (const u64 more = (others->waited - std::exchange(waited_for_them, others->waited)) * armGetSystemTickFreq()) should += more, due += more, ticks += more;
        if (others && others->hurry()) return s.gx->render->unseen = true, next(p), void(s.gx->render->unseen = false);  // (too far behind them)
        if (fast != g_ff.active) {
            speed(g_ff.active);
            due = should = present_at = armGetSystemTick();
            behind = kept_waiting = 0;
            asked_for = s.gx->render->shows;
            own_since = 0;
        }
        if (fast) {
            ff_elapsed += s.field_seconds();
            const u64 dt = armGetSystemTick() - ff_since;
            if (dt >= armGetSystemTickFreq()/10) {
                const double ratio = ff_elapsed * armGetSystemTickFreq() / dt;
                if (g_options.ff_audio != 1) {
                    const u32 buffered = sound::head.load() - sound::tail.load();
                    const float correction = buffered > 3600 ? 1.08f : buffered < 960 ? .95f : 1.f;
                    sound::multiplier = std::clamp((float)ratio*correction, .5f, 5.5f);
                }
                ff_since += dt;
                ff_elapsed = 0;
            }
        }
        const u64 field = s.field_seconds() * armGetSystemTickFreq() * (fast ? 100.0 / g_options.ff_percent() : 1.0);
        const bool own = s.field_seconds() >= 0.0175 || !g_vsync || g_other_pace;
        u64 now = armGetSystemTick();
        // Late by more than a field, not counting the time of a load: what's drawn next may be left out
        if (now > should + 4 * field) should = now;
        should = std::min(should, now + 2 * field);
        // (nothing waited for the screen if the last one was left out: the program would go faster than it should)
        if (std::exchange(left_out, s.gx->render->skipped) != s.gx->render->skipped && now + field < should)
            svcSleepThread(armTicksToNs(should - field - now)), ticks += armGetSystemTick() - now, now = armGetSystemTick();
        should += field;
        // (for the pictures in between: late as it goes now. A field lost long ago doesn't count, though it's never made up for)
        const double took = now - std::exchange(present_at, now);
        behind = std::clamp(behind * 0.97 + took - field, 0.0, 4.0 * field);
        s.gx->render->field_ns = armTicksToNs(field), s.gx->render->late = behind > field / 2 && kept_waiting > behind / 2, s.gx->render->hurry = (fast ? g_options.ff_skip : g_options.skip) && now > should;
        if (!own || now > due + 4 * field) due = now;
        next(p), s.goes_on();
        // The picture's gone: the next field begins when it's time, and only then the controllers are read
        now = armGetSystemTick();
        const u64 own_ended = now;
        if (beat::pace) beat::pace->fills = fast ? 0u : g_options.between, beat::pace->limit = fast || g_options.between < 2, beat::pace->by_itself = own, beat::pace->rate = g_screen_rate.load();
        // (waited for the painter, by the program: what the reader waited, if the program waited for the reader)
        const u64 painter = r_waited(s);
        kept_waiting = std::min(kept_waiting * 0.97 + painter, 4.0 * field);  // (and if it's who paints that it waits for: otherwise being late isn't those pictures' doing)
        const u64 scheduled = own ? due : beat::pace && !g_early ? beat::pace->next(asked_for + 1, now, painter) : 0;
        // Never sleep through a stale presentation deadline after a speed change.
        const u64 begins = std::min(scheduled, now + 2 * field);
        if (begins > now) {
            // (what's left until then is good for code not needed yet: a piece takes a millisecond, two at most)
            const u64 piece = armGetSystemTickFreq() / 500;
            for (u64 t = now; t + piece < begins && s.translate_more(); ) t = armGetSystemTick();
            if (const u64 t = armGetSystemTick(); t < begins) svcSleepThread(armTicksToNs(begins - t));
            const u64 slept = armGetSystemTick() - now;
            ticks += slept, s.pace.real += slept;  // (that's no work)
        }
        due += field;
        // (held by who paints, its fields take longer, and it's no slower for that: pictures made for such fields would hold it for good)
        if (beat::pace && own && own_since) beat::pace->by_clock(field, (double)(own_ended - own_since) - painter);
        own_since = armGetSystemTick();
        began = own ? 0 : armGetSystemTick();
        if (g_plan.mask(JoyPlan::HERE)) pads::update(), hand_on(), press_advances(s);
    };
    if (!(g_try & 0x200)) h.late = [&] { return armGetSystemTick() - ticks > (u64)(s.field_seconds() * 0.76 * armGetSystemTickFreq()); };
    h.clock = others ? others->setup().clock : g_clock, h.ahead = ahead();
    LOG("[time] %u\n", g_clock ? g_clock : (u32)time(nullptr));
    s.host = h;
    if (cartridge) {
        n64::Rom rom;
        if (!n64::open_rom(path, rom, why)) return why;
        auto d = std::make_unique<n64::Deck>(s);
        mkdir((k_home + "/N64").c_str(), 0777);
        if (!d->start(std::move(rom), k_home + "/N64/" + name.substr(0, name.rfind('.')))) return "This game can't be started.";
        s.other = std::move(d), use_paks(s);
    } else if (program) {
        std::vector<u8> d;
        if (FILE *f = fopen(path.c_str(), "rb")) {
            fseek(f, 0, SEEK_END), d.resize(ftell(f)), rewind(f);
            d.resize(fread(d.data(), 1, d.size(), f)), fclose(f);
        }
        s.boot_state();
        if (!s.load_dol(d.data(), d.size())) return "This isn't a program for these consoles.";
    } else if (!s.boot_disc()) return "The disc's program can't be loaded.";
    if (!others) use_ports(s);  // (an Advance answers when it does: the others wouldn't see the same)
    if (u8 h[8]; s.disc && s.disc->read(0, h, 8)) g_cheats.book.open(k_home, s.disc->id, h[7]), g_cheats.search = &s.search(), g_cheats.pack = !Textures::folders(k_home, s.disc->id).empty(), use_cheats(s), use_textures(s);
    use_link(s), use_loudness(s);
    beat::start();
    if (beat::pace) s.gx->render->watch([r = s.gx->render](const Sent &p) {
        const s64 by = beat::pace->done(p);
        const auto ms = [&](u64 t) { return armTicksToNs(t - p.began) / 1e6; };
        // (and the first late ones of each five seconds)
        static u32 since, late;
        if (p.number - since >= 300) since = p.number, late = 0;
        if (const bool some = by > 0 && late < 6; some || p.number - g_told[0] < g_told[1] - g_told[0])
            late += some, LOG("[sent] %u: %.1f after its beginning, the chip %.1f, by itself %.1f; %.1f of it waiting for a place; %u before; %lld late; size %u\n", p.number, ms(p.sent), ms(p.ready), ms(p.alone), armTicksToNs(p.blocked) / 1e6, p.before, (long long)by, r->size());
    });
    s.gx->render->wants = [](u32 fields) { return beat::pace && g_vsync ? beat::pace->wish(armGetSystemTick(), fields) : Wish{}; };
    if (!g_here) start_painter(s.gx->render), s.feeder->reader.background = true, s.gx->share.helper(!g_alone), s.chip_waits = g_alone;
    s.disc_when_read = !others && !g_alone;
    g_quick_colors = !g_options.exact;
    s.gx->render->remember(programs);  // (that goes on while the code is translated)
    const u64 t0 = armGetSystemTick();
    use_filter(*s.gx->render);
    if (!s.other) s.translate_all();
    use_screens(*s.gx->render);
    LOG("[code] translated in %.2f s: %u bytes, %u of %u instructions left to C++\n", armTicksToNs(armGetSystemTick() - t0) / 1e9, s.code.size, s.code.rare_words, s.code.guest_words);
    s.gx->render->note(nullptr, 0, 0);
    sound::start(), appletSetMediaPlaybackState(true);  // (the screen isn't to dim for one who plays with an Advance or a telephone)
    ticks = armGetSystemTick();
    scribe::start();
    places::g_patience.seconds = 600;  // (a server that went away, a drive taken out: the game waits, and says for whom)
    while (!s.quit) s.run_frame();
    speed(false);
    g_ff = {};
    g_allow_ff = false;
    places::g_patience.seconds = 0;
    s.gx_now();
    if (!program && s.frames > 600) {  // (for its icon in the HOME menu: icon/game.h)
        std::vector<u8> seen;
        u32 w = 0, h = 0;
        if (last.on && s.gx->render->look(last.addr, seen, w, h)) icon::keep_seen(icon::seen_file(k_home, path), seen.data(), w, h, s.wide);
    }
    prof::stop(s.code, s.other ? static_cast<n64::Deck &>(*s.other).m.code.get() : nullptr), scribe::stop();
    cores::stop(), appletSetMediaPlaybackState(false), sound::stop(), sound::advances = nullptr;
    s.gx_now(), stop_painter(s.gx->render), s.gx->render->watch({}), beat::stop(), s.gx->render->share(nullptr), pads::linked = nullptr, g_link.reset();
    s.gx->render->pack(nullptr, 0), g_textures.reset();  // (a thread that's left keeps its stack from whatever is opened next, and all the memory before it)
    g_system = nullptr, g_again = chosen.together ? "" : g_anew ? chosen.inside.empty() ? path : chosen.inside : s.again && s.disc ? s.disc->path : "";
    Renderer *r = s.gx->render;
    const bool lost = s.lost;
    delete &s, memory::code = nullptr;  // (the memory cards are written)
    chosen.together.reset();
    if (g_again.empty()) shelf::close();  // (a Transfer Pak's game goes back to who lent it)
    if (!g_display) delete r;  // (deko3d gives the screen back)
    return lost ? "The game stopped by itself: its program went on where there's none. /cachalote/log.txt says where, for who can fix it." : "";
}

// (tests: N-W:with, among the keys. N others come to this console's room, or, with 0, it goes to theirs; W: 1 console to console, 2 by the network)
static bool go_together(Chosen &c) {
    std::string why;
    const auto d = open_disc(c.path, k_home + "/common.key", why);
    if (!d) return false;
    Together::Game g{c.title, disc_sum(*d), k_home + "/saves/" + d->id, d->wii};
    g.kept = System::kept(k_home, *d);
    mkdir(g.saves.c_str(), 0777), c.together.reset(new_together(g));
    const s64 now = g_clock ? g_clock : (s64)time(nullptr) + ahead();
    const u64 until = armGetSystemTick() + 60 * armGetSystemTickFreq();
    return c.together && together_by_itself(*c.together, g_others, g_way, {now, g_options.wide(d->wii), !d->wii && g_options.shape == Options::MORE, g_options.speaks(languages_of(*d))}, [&](const std::string &w) {
        if (!w.empty()) LOG("[together] %s\n", w.c_str());
        return appletMainLoop() && armGetSystemTick() < until;
    }, g_lan ? Together::CABLE : Together::ALIKE);
}

// ---- for tests: how quick a file is from where it is, all in a row and in jumps
static std::string how_quick(const std::string &path) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return "There's no such file.";
    setvbuf(f, nullptr, _IONBF, 0), fseeko(f, 0, SEEK_END);
    const u64 size = ftello(f), some = 256 << 10, row = std::min<u64>(size / 2, 96 << 20), few = 32 << 10;
    const std::unique_ptr<u8[]> b(new u8[some]);
    const auto ms = [](u64 since) { return (double)armTicksToNs(armGetSystemTick() - since) * 1e-6; };
    u64 t = armGetSystemTick();
    bool good = !fseeko(f, size / 3, SEEK_SET);
    for (u64 k = 0; k < row && good; k += some) good = fread(b.get(), 1, some, f) == some;
    const double all = ms(t);
    double worst = 0, sum = 0;
    u32 r = 12345, n = 0;
    for (; n < 200 && good && size > few; n++) {
        r = r * 1103515245 + 12345, t = armGetSystemTick();
        good = !fseeko(f, (off_t)((r >> 8) / 16777216.0 * (double)(size - few)), SEEK_SET) && fread(b.get(), 1, few, f) == few;
        const double took = ms(t);
        sum += took, worst = std::max(worst, took);
    }
    fclose(f);
    LOG("[quick] %s: %.1f MB/s in a row; a jump, %.2f ms, at worst %.1f%s\n", path.c_str(), (double)row / all / 1048.576, n ? sum / n : 0, worst, good ? "" : "; it broke");
    return "";
}

// And what's heard by each microphone there may be: two seconds of each, how loud, and with somebody who blows by a button in the last one's end
static std::string how_loud() {
    for (u32 k = 0; k < mic::OFF; k++) {
        mic::choose(k), mic::listen(true);
        s64 sum = 0;
        s32 most = 0, blown = 0;
        s16 b[512];
        for (u32 n = 0; n < 140; n++) {
            svcSleepThread(16000000);
            if (n > 120) mic::blow();
            mic::read(b, 512, 32000);
            for (const s16 v : b) if (n > 120) blown = std::max(blown, std::abs((s32)v)); else if (n > 20) most = std::max(most, std::abs((s32)v)), sum += std::abs((s32)v);
        }
        LOG("[mic] %s: %lld in the mean, %d at most, %d when blown\n", mic::k_sources[k], (long long)sum / (100 * 512), most, blown);
        mic::listen(false);
    }
    return "";
}

// (a program named after ours, as nxlink --args or a forwarder gives it, starts at once: a file, or one of the games' folder)
// Where nothing passes them (an emulator), tests write them in test.txt: a word, and the rest
static char g_test[4096], *g_test_args[3];
extern "C" { u32 __nx_applet_exit_mode = 0; }  // libnx's: 1, it ends as the console's own programs do
int main(int argc, char **argv) {
#ifdef DESKTOP
    if (const std::string why = desktop::whats_wrong(); !why.empty()) return desktop::message(why), 1;
    look_out();
    const std::string came;
#else
    const std::string came = moved::bring("sdmc:/" BEFORE, k_home);
#endif
    for (const char *d : {"", "/games", "/saves", "/settings", "/cache", "/pictures", "/gba", "/icons", "/logs"}) mkdir((k_home + d).c_str(), 0777);
    // (the last three stay, for who tells of something that went wrong)
    remove((k_home + "/log-2.txt").c_str()), rename((k_home + "/log-1.txt").c_str(), (k_home + "/log-2.txt").c_str()), rename((k_home + "/log.txt").c_str(), (k_home + "/log-1.txt").c_str());
    { report::Ways w; w.load(k_home + "/logs"), scribe::keep = w.keep; }
    report::after(k_home);
    std::set_terminate(unexpected);
    LOG("Cachalote %s\n", VERSION);
    if (const heap::Seen &h = heap::seen; h.waited || h.holes) LOG("[heap] waited %u ms for it; %llu KB left out, at first %u places, one at %llx of %llx: kind %x, attributes %x, access %x\n", h.waited,
        (unsigned long long)h.lost >> 10, h.holes, (unsigned long long)h.at, (unsigned long long)h.size, h.type, h.attr, h.perm);
    if (argc > 0 && argv[0]) g_self = argv[0];
    if (!came.empty()) LOG("[moved] %s\n", came.c_str());
    if (FILE *f = argc < 2 ? fopen((k_home + "/test.txt").c_str(), "r") : nullptr) {
        if (fgets(g_test, sizeof g_test, f)) {
            g_test[strcspn(g_test, "\r\n")] = 0;
            g_test_args[0] = argc ? argv[0] : g_test + strlen(g_test), g_test_args[1] = g_test, argc = 2, argv = g_test_args;
            if (char *const s = strchr(g_test, ' ')) *s = 0, g_test_args[argc++] = s + 1;
        }
        fclose(f);
    }
    // (nx2-flow's menu starts a game that's on a computer as pc:/x --pc address:port, and one on a drive as ums0:/x)
    std::string pc = "auto";
    for (int k = 1; k + 1 < argc; k++) if (!strcmp(argv[k], "--pc")) { pc = argv[k + 1], argc -= 2; for (int j = k; j < argc; j++) argv[j] = argv[j + 2]; break; }
    ask_language(), places::devices(k_home);
#ifdef DESKTOP
    Options::by_screen = std::min(desktop::lines() / 120, 16u);  // (640x480 is four quarters)
#endif
    nvInitialize();  // (one is kept from here to the end, however many times the screen is opened)
    pads::start();
    std::string why;
    const char *const no = start_memory(argc < 3 || !strstr(argv[2], ":masks"), argc < 3 || !strstr(argv[2], ":small"));  // (tests: the other ways)
    Chosen c;
    // (it asked to be started again: it had been chosen in the list, or its icon in the HOME menu was)
    const bool again = argc > 2 && (!strcmp(argv[2], "again") || !strcmp(argv[2], "itself"));
    bool left = again && argv[2][0] == 'a', cafe = false;
    if (no) why = no;
    else {
        appletSetCpuBoostMode(ApmCpuBoostMode_Normal), g_held = argc > 2 && strstr(argv[2], ":held");
        std::string name = argc > 1 ? argv[1] : "";
#ifdef DESKTOP
        std::replace(name.begin(), name.end(), '\\', '/');
#endif
        if (name.starts_with("pc:")) name = "net:/@" + pc + name.substr(3);
        if (name.starts_with("ums0:")) name = "usb:" + name.substr(5);
        if (name == "front") g_script.read(argc > 2 ? argv[2] : ""), argc = 1, name = "";
        theme::load(k_home + "/theme.txt", k_root + "/3ds-nx/theme.txt"), filters::open({k_home + "/filters", k_root + "/3ds-nx/filters"}), around::open(k_home + "/pictures");
        if (name.empty()) c = choose(), left = !c.path.empty();
        else {
            c.path = name[0] == '/' || name.find(':') != name.npos ? name : k_home + "/games/" + name;
            // (an icon's game may have been put in another of the games' folders)
            struct stat there;
            if (name != "scenes" && stat(c.path.c_str(), &there)) {
                Games g;
                g.home = k_home, g.look();
                for (const Game &o : g.all) if (!strcasecmp(o.file.c_str(), short_name(c.path).c_str())) { LOG("[moved] %s is %s\n", c.path.c_str(), o.path.c_str()), c.path = o.path; break; }
            }
            c.title = short_name(c.path);
        }
        cafe = !c.path.empty() && (is_cafe_file(c.path) || is_cafe_folder(c.path));
        if (!c.path.empty() && !cafe) {
            g_options = options_of(front_host(), c.path);
            if (again && argc > 3) c.inside = argv[3];
            if (argc > 2 && !again) read_presses(argv[2]);
            if (g_kind >= 0) g_options.controls.kind[0] = g_kind;
            else if (!g_presses.empty() && g_options.controls.kind[0] != controls::ADVANCE) g_options.controls.kind[0] = controls::GAMECUBE;  // (what they press is its)
            why = name == "scenes" ? play_scenes() : name == "mic" ? how_loud() : argc > 2 && strstr(argv[2], ":quick") ? how_quick(c.path) : g_others >= 0 && !go_together(c) ? "The others weren't found." : play(c);
            c.together.reset();  // (before the network it's on)
        }
        mic::leave(), feel::leave(), pads::sensors(false), pads::stop(), stop_gl();
    }
    if (g_jit_on) jitClose(&g_jit);
    memory::close_code(), memory::close();
    bool next = false;  // a program of its own goes on
    places::let_go();
    if (cafe && appletMainLoop()) why = cafe_next(k_home, c.path, left ? g_self : ""), next = why.empty(), left &= !next;
    if (!why.empty()) LOG("%s: %s\n", c.path.c_str(), why.c_str()), why.find("stopped by itself") != why.npos ? scribe::failed() : void(), tell(why);
    // One program for each start, its memory and its code go with the process: after one that was chosen in the list, the list
    // again, or itself if it asked to be started again, as a console's button does, with the disc that was in
    if (g_renewed && envHasNextLoad()) envSetNextLoad(g_self.c_str(), ("\"" + g_self + "\"").c_str());
    else if ((left || !g_again.empty()) && appletMainLoop() && envHasNextLoad() && !g_self.empty())
        envSetNextLoad(g_self.c_str(), ("\"" + g_self + (g_again.empty() ? "\"" : "\" \"" + c.path + (left ? "\" again \"" : "\" itself \"") + g_again + "\"")).c_str());
#if !defined(__SWITCH2__) && !defined(DESKTOP)
    else if (!next && home::from_icon()) __nx_applet_exit_mode = 1;  // to HOME: its loader would start the same game again
#endif
    switch_sockets_close(), nvExit();
    if (const u64 lost = heap::look()) LOG("[heap] %llu KB still lent at the end, one at %llx of %llx: kind %x, attributes %x, access %x\n", (unsigned long long)lost >> 10, (unsigned long long)heap::seen.at,
        (unsigned long long)heap::seen.size, heap::seen.type, heap::seen.attr, heap::seen.perm);
    if (scribe::file) fclose(scribe::file);
#ifdef DESKTOP
    desktop::next();
#endif
    return 0;
}
