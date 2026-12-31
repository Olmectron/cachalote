// The PC's runner of Wii U programs, without a window: it's how this is worked on. cachalote-u GAME [fields=N] [save=folder] [shots=folder] [every=N] [keys=FROM-TO:A+ZR,...]
#include <signal.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <ucontext.h>
#include <unistd.h>

#include <pthread.h>

#include <atomic>
#include <cstdarg>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#include "../src/hw/platform.h"
#include "../src/input/link.h"
#include "ax.h"
#include "cafe.h"
#include "dialogs.h"
#include "figure_pc.h"
#include "latte.h"
#include "players.h"

u8 *g_mem;
void tell_threads(), tell_time();
const char *stub_name(u32 pc);
extern bool g_count_places;

void log_line(const char *f, ...) { va_list a; va_start(a, f), vfprintf(stderr, f, a), va_end(a); }
u64 plat_ticks() { timespec t; return clock_gettime(CLOCK_MONOTONIC, &t), (u64)t.tv_sec * TICKS + (u64)t.tv_nsec * TICKS / 1000000000; }
void plat_chip_wait(u32) {}
static pthread_mutex_t g_system = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_rests[CORES] = {PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER};
void plat_lock() { pthread_mutex_lock(&g_system); }
void plat_unlock() { pthread_mutex_unlock(&g_system); }
bool plat_try_lock() { return !pthread_mutex_trylock(&g_system); }
void plat_call(u32 who) { pthread_cond_signal(&g_rests[who]); }
void plat_rest(u32 who, u64 ticks) {
    timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    const u64 n = t.tv_nsec + ticks * 1000000000 / TICKS;
    t.tv_sec += n / 1000000000, t.tv_nsec = n % 1000000000, pthread_cond_timedwait(&g_rests[who], &g_system, &t);
}
void code_flush(Code &k, u32 from, u32 size) { __builtin___clear_cache((char *)k.rx + from, (char *)k.rx + from + size); }

void plat_link_starts(bool) {}
void plat_film_starts() {}

// The players: the first has the GamePad, and the others come when they're told of
static Players g_players;
static controls::Settings g_controls;
static FileFigure *g_figure;

static FILE *g_sound[2];
void sound_out(u32 device, const s16 *stereo, u32 frames) { if (g_sound[device]) fwrite(stereo, 4, frames, g_sound[device]); }

#ifndef NO_GL
#include "picture_pc.h"
#endif
// The program's memory; `file`: for another program to have it too
static void memory(const char *file = nullptr) {
    constexpr u64 MB = 1 << 20;
    g_mem = (u8 *)mmap(nullptr, (4096 + 2) * MB, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0) + MB;
    const int f = file ? open(file, O_RDWR | O_CREAT, 0600) : -1;
    if (file && (f < 0 || ftruncate(f, 4096 * MB))) perror(file), exit(1);
    const auto have = [&](u64 from, u64 size) {
        if (mmap(g_mem + from, size, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_NORESERVE | (file ? MAP_SHARED : MAP_PRIVATE | MAP_ANONYMOUS), f, file ? from : 0) == MAP_FAILED) perror("memory"), exit(1);
    };
    have(STUBS, MEM2_END - STUBS), have(FG_BASE, FG_SIZE), have(MEM1_BASE, MEM1_SIZE), have(SHARED_BASE, 16 * MB);
    struct sigaction act {};
    act.sa_flags = SA_SIGINFO, act.sa_sigaction = [](int, siginfo_t *i, void *c) {
#ifdef __aarch64__
        auto &pc = ((ucontext_t *)c)->uc_mcontext.pc;
        if (const u64 to = code_fault(g_cafe.code, pc)) {
            if (to != pc) LOG("[memory] %llx: left undone, from about %08x\n", (unsigned long long)((u8 *)i->si_addr - g_mem), g_mine ? g_mine->cpu.lr : 0);
            pc = to;
            return;
        }
#endif
        const u64 a = (u8 *)i->si_addr - g_mem;
        LOG("[memory] a fault at %llx\n", (unsigned long long)a);
        if (g_mine) {
            const Cpu &k = g_mine->cpu;
            LOG("  at %08x %s, called from %08x\n", k.pc, stub_name(k.pc) ? stub_name(k.pc) : "", k.lr);
            for (u32 n = 0; n < 32; n += 8) LOG("  r%-2u %08x %08x %08x %08x %08x %08x %08x %08x\n", n, k.gpr[n], k.gpr[n + 1], k.gpr[n + 2], k.gpr[n + 3], k.gpr[n + 4], k.gpr[n + 5], k.gpr[n + 6], k.gpr[n + 7]);
            if (const u32 a = k.gpr[3] & ~3u; stub_name(k.pc) && a >= DATA_BASE && a < MEM2_END - 0x140) for (u32 n = 0; n < 0x140; n += 32) {  // (what it was given)
                LOG("  +%03x", n);
                for (u32 j = 0; j < 32; j += 4) LOG(" %08x", (u32)*at<b32>(a + n + j));
                LOG("\n");
            }
            for (u32 sp = k.gpr[1], n = 0; n < 12 && sp > DATA_BASE && sp < MEM2_END; n++) { sp = *at<b32>(sp); if (sp > DATA_BASE && sp < MEM2_END) LOG("  from %08x\n", (u32)*at<b32>(sp + 4)); }
        }
        if (const char *p = getenv("PEEK")) for (std::istringstream s(p); s;) {  // what's in some places, when it faults: 1018b3d0,1018b3d0* (where that points), 1018b3d0*+1c*
            std::string one;
            if (!std::getline(s, one, ',')) break;
            u32 at0 = 0;
            for (std::istringstream w(one); w;) { u32 v = 0; if (!(w >> std::hex >> v)) break; at0 += v; for (; w.peek() == '*'; w.get()) at0 = at0 >= DATA_BASE && at0 < MEM2_END ? (u32)*at<b32>(at0) : 0; if (w.peek() == '+') w.get(); }
            if (at0 < CODE_BASE || at0 >= MEM2_END - 64) { LOG("  %s: %08x\n", one.c_str(), at0); continue; }
            LOG("  %s: %08x:", one.c_str(), at0);
            for (u32 k = 0; k < 64; k += 4) LOG(" %08x", (u32)*at<b32>(at0 + k));
            LOG("\n");
        }
        signal(SIGSEGV, SIG_DFL);
    };
    sigaction(SIGSEGV, &act, nullptr);
    signal(SIGUSR1, [](int) { tell_threads(); });  // where they are, in one that never ends a field
}

// The chip in another program, for the ARM64 build, which has no OpenGL: it has the same memory, and is told by a socket
struct Say { u32 what, a, b, c; u64 time; };
static int g_socket;
static std::string g_chip;
static u64 g_said_time;
static void say(u32 what, u32 a, u32 b) {
    static std::mutex one;
    std::unique_lock l(one);
    const Say s{what, a, b, 0, now()};
    u8 done;
    if (write(g_socket, &s, sizeof s) != sizeof s || (!what && read(g_socket, &done, 1) != 1)) LOG("the pictures' program is gone\n"), exit(1);
    if (!what) g_chip_done++;
}
static int join(const char *path, bool serve) {
    sockaddr_un a{};
    a.sun_family = AF_UNIX, strncpy(a.sun_path, path, sizeof a.sun_path - 1);
    const int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (serve) return unlink(path), bind(s, (sockaddr *)&a, sizeof a) || listen(s, 1) ? -1 : accept(s, nullptr, nullptr);
    for (u32 k = 0; k < 600; k++, usleep(100000)) if (!connect(s, (sockaddr *)&a, sizeof a)) return s;
    return -1;
}

// Told what to do as it goes, by a file: each line of FOLDER/ask is done, and then FOLDER/done is there.
//   go FIELDS [seen]   press KEY[+KEY] [FIELDS]   left X Y   right X Y   touch X Y [FIELDS]   drag X Y X Y [FIELDS], and lift   shot NUMBER   look NUMBER   threads   time   chip   quit
//   who PLAYER: whose what follows is, 1 to 4; he's there from then on. kind KIND: what he has (gamepad, pro, nunchuk, remote, sideways, classic, nothing). leaves: he isn't there
//   point X Y [FIELDS]: a finger on the television, for whoever has a remote. down X Y Z: how it's held (input/controls.h). amiibo FILE|off: a figure on the reader (figure_pc.h)
// chip: the program that draws ends, and another takes its place, made anew; the game goes on. look: all that's drawn on, each a picture, and a text with each drawing
// Nothing's drawn but for what's `seen` and a moment before a shot: the PC draws by its processor.
static u32 keys_of(const std::string &names) {  // A+ZR
    static const struct { const char *name; u32 bit; } k_keys[] = {{"A", controls::A}, {"B", controls::B}, {"X", controls::X}, {"Y", controls::Y}, {"L", controls::L}, {"R", controls::R}, {"ZL", controls::ZL}, {"ZR", controls::ZR}, {"UP", controls::UP}, {"DOWN", controls::DOWN},
                                                                   {"LEFT", controls::LEFT}, {"RIGHT", controls::RIGHT}, {"PLUS", controls::PLUS}, {"MINUS", controls::MINUS}, {"L3", controls::L3}, {"R3", controls::R3}};
    std::istringstream all(names);
    u32 b = 0;
    for (std::string one; std::getline(all, one, '+');) for (const auto &q : k_keys) if (one == q.name) b |= q.bit;
    return b;
}
template <class F> static void asked(const std::string &folder, F field) {
    u32 who = 0;
    const auto go = [&](u32 k) { for (; k && !g_cafe.exited; k--) field(); };
    const auto seen = [&](bool on) { if (g_gpu_elsewhere) say(4, on, 0); };
    seen(false);
    for (bool more = true; more;) {
        std::ifstream in(folder + "/ask");
        if (!in) { usleep(50000); continue; }
        usleep(20000);
        for (std::string line; std::getline(in, line);) {
            std::istringstream s(line);
            std::string what, x;
            controls::Hand &h = g_players.hand[who];
            s >> what;
            if (what == "who") s >> who, who = (who - 1) & 3, g_players.hand[who].here = true;
            if (what == "leaves") h = {};
            if (what == "kind") { s >> x; if (!controls::read(g_controls, "wiiu.player" + std::to_string(who + 1), x)) LOG("%s?\n", x.c_str()); }
            if (what == "point") { u32 k = 8; s >> h.touch[0] >> h.touch[1] >> k; h.touching = true, go(k), h.touching = false; }
            if (what == "down") h.motion.here = true, s >> h.motion.down[0] >> h.motion.down[1] >> h.motion.down[2];
            if (what == "amiibo") s >> x, g_figure->put(x == "off" ? "" : x);
            if (what == "go") { u32 k = 1; s >> k >> x; if (x == "seen") seen(true); go(k), seen(false); }
            if (what == "press") {
                u32 k = 8;
                s >> x >> k;
                h.buttons = keys_of(x), go(k), h.buttons = 0, go(8);
            }
            if (what == "left") s >> h.stick[0][0] >> h.stick[0][1];
            if (what == "right") s >> h.stick[1][0] >> h.stick[1][1];
            if (what == "touch") { u32 k = 8; s >> g_players.touch[0] >> g_players.touch[1] >> k; g_players.touched = true, go(k), g_players.touched = false, go(8); }
            if (what == "drag") {
                float x0, y0, x1, y1;
                u32 k = 20;
                s >> x0 >> y0 >> x1 >> y1 >> k, g_players.touched = true;
                for (u32 j = 0; j <= k; j++) g_players.touch[0] = x0 + (x1 - x0) * j / k, g_players.touch[1] = y0 + (y1 - y0) * j / k, go(1);
            }
            if (what == "lift") g_players.touched = false, go(8);
            if (what == "shot") { u32 k = 0; s >> k; seen(true), go(4), say(3, k, 0), seen(false); }
            if (what == "look") { u32 k = 0; s >> k; seen(true), go(3), say(5, k, 0), go(4), say(5, k, 1), seen(false); }
            if (what == "chip") say(6, 0, 0), close(g_socket), unlink(g_chip.c_str()), g_socket = join(g_chip.c_str(), false), seen(false);
            if (what == "threads") tell_threads();
            if (what == "time") tell_time();
            if (what == "quit") more = false;
        }
        unlink((folder + "/ask").c_str());
        std::ofstream(folder + "/done") << g_cafe.fields << (g_cafe.exited ? " exited" : "") << "\n";
        if (g_cafe.exited) break;
    }
}

extern u32 g_draws, g_draws_left;
int main(int n, char **v) {
#ifndef NO_GL
    if (n > 3 && !strcmp(v[1], "--chip")) {  // --chip MEMORY SOCKET [shots=folder] [every=N]
        std::map<std::string, std::string> o;
        for (int k = 4; k < n; k++) if (const char *e = strchr(v[k], '=')) o[std::string(v[k], e - v[k])] = e + 1;
        const int s = join(v[3], true);
        memory(v[2]);
        if (s < 0 || !start_gl()) return LOG("no pictures\n"), 1;
        g_painter = new_gl_painter(), g_gpu_time = [] { return g_said_time; };
        Shots shots(o);
        if (FILE *f = fopen((std::string(v[3]) + ".state").c_str(), "rb")) gpu_state(f, false), fclose(f), unlink((std::string(v[3]) + ".state").c_str());
        for (Say x; recv(s, &x, sizeof x, MSG_WAITALL) == sizeof x;) {
            g_said_time = x.time;
            if (x.what == 0) { gpu_run(x.a, x.b); const u8 done = 1; if (write(s, &done, 1) != 1) break; }
            if (x.what == 1) gpu_changed(x.a, x.b);
            if (x.what == 2) shots.field(x.a);
            if (x.what == 3) shots.take(std::to_string(x.a));
            if (x.what == 5) shots.look(x.a);
            if (x.what == 6) { if (FILE *f = fopen((std::string(v[3]) + ".state").c_str(), "wb")) gpu_state(f, true), fclose(f); return 0; }
            if (x.what == 4) { static Painter *const p = g_painter; g_painter = x.a ? p : nullptr; }
        }
        LOG("%u drawings, %u of them left out\n", g_draws, g_draws_left);
        return 0;
    }
#endif
    if (n < 2) return puts("cachalote-u GAME [fields=N] [save=folder] [shots=folder] [every=N]"), 1;
    std::map<std::string, std::string> o;
    for (int k = 2; k < n; k++) if (const char *e = strchr(v[k], '=')) o[std::string(v[k], e - v[k])] = e + 1;
    std::string why;
    g_quick = !o.count("live"), g_days = atoi(o["days"].c_str());
    const std::string saves = o.count("save") ? o["save"] : "/tmp/cachalote-u-save";
    mkdir(saves.c_str(), 0777);
    memory(o.count("memory") ? o["memory"].c_str() : nullptr);
    if (o.count("chip")) g_chip = o["chip"], g_socket = join(g_chip.c_str(), false), g_gpu_elsewhere = say;
#ifndef NO_GL
    else if (o.count("shots")) { if (!start_gl()) return LOG("no OpenGL\n"), 1; g_painter = new_gl_painter(); }
    Shots shots(o);
#endif
#ifdef __aarch64__
    constexpr u32 CAP = 256u << 20;
    Code &code = g_cafe.code;
    code.rx = code.rw = (u8 *)mmap(nullptr, CAP, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    code.faults = true, code_init(code, code.rw, code.rx, CAP);
#endif
    if (o.count("language")) g_language = atoi(o["language"].c_str());
    if (!start_game(v[1], o.count("home") ? o["home"] : ".", saves, why)) return LOG("%s\n", why.c_str()), 1;
    if (o.count("code")) if (FILE *f = fopen(o["code"].c_str(), "wb")) fwrite(g_mem + CODE_BASE, 1, 0x1000000, f), fclose(f);  // (the program's, to be read: from 0x02000000)
    if (o.count("code")) if (FILE *f = fopen((o["code"] + ".data").c_str(), "wb")) fwrite(g_mem + DATA_BASE, 1, 0x400000, f), fclose(f);  // (from 0x10000000)
    if (o.count("code")) if (FILE *f = fopen((o["code"] + ".names").c_str(), "w")) {                 // and what of the system's each of its last places is
        for (u32 p = CODE_BASE; p < CODE_BASE + 0x1000000; p += 4) if (const char *s = stub_name(p)) fprintf(f, "%x %s\n", p, s);
        fclose(f);
    }
    if (o.count("sound")) g_sound[0] = fopen((o["sound"] + "/tv.raw").c_str(), "wb"), g_sound[1] = fopen((o["sound"] + "/pad.raw").c_str(), "wb");
    const u32 fields = o.count("fields") ? atoi(o["fields"].c_str()) : 60;
    // threads=2 or 3 (with live): the program's processors on as many of the host's threads, 1 on this one
    const u32 threads = g_quick || !o.count("threads") ? 1 : atoi(o["threads"].c_str());
    std::atomic<bool> over = false;
    std::vector<std::thread> others;
    const auto more = [&](u32 cores) { others.emplace_back([&over, cores] { while (!over && !g_cafe.exited) run_until(now() + ms(20), cores); }); };
    if (threads == 2) more(5);
    if (threads == 3) more(1), more(4);
    timeval a, b;
    gettimeofday(&a, nullptr);
    const u64 from = now();
    // figures: a file's (amiibo=FILE, or by what's asked), and with link=1 those of whoever plays Toronja Link by the network (tests/amiibo.py)
    std::unique_ptr<Link> link(o.count("link") ? new_link(false) : nullptr);
    std::unique_ptr<amiibo::Own> own(g_figure = new FileFigure);
    g_figure->put(o["amiibo"]);
    std::unique_ptr<amiibo::Reader> reader(g_amiibos = new amiibo::Reader(std::move(own)));
    reader->link(link.get()), g_players.hand[0].here = true;
    // keys=FROM-TO:A+ZR,...: what the first player holds, by fields
    struct Held { u32 from, to, buttons; };
    std::vector<Held> held;
    if (o.count("keys")) {
        std::istringstream all(o["keys"]);
        for (std::string one; std::getline(all, one, ',');) if (Held h{}; sscanf(one.c_str(), "%u-%u", &h.from, &h.to) == 2 && one.find(':') != std::string::npos) h.buttons = keys_of(one.substr(one.find(':') + 1)), held.push_back(h);
    }
    const auto field = [&] {
        const u32 k = (u32)g_cafe.fields;
        if (!held.empty()) { u32 b = 0; for (const Held &h : held) if (k >= h.from && k < h.to) b |= h.buttons; g_players.hand[0].buttons = b; }
        static bool looking;
        if (nfp_looking() != looking) looking = !looking, LOG("[amiibo] the program %s\n", looking ? "looks for a figure" : "doesn't look any more");
        run_until((g_quick ? 0 : from) + (u64)((k + 1) * (TICKS / 59.94)), threads == 1 ? 7 : 2), plat_lock(), g_cafe.fields++, g_players.next(g_controls), gx2_field(), nfp_field(), plat_unlock();
        if (g_gpu_elsewhere) say(2, k, 0);
#ifndef NO_GL
        else if (g_painter) shots.field(k);
#endif
    };
    g_ask_text = [&](const TextWanted &w, std::u16string &t) { const std::string s = o.count("name") ? o["name"] : "Link"; return t.assign(s.begin(), s.end()), !s.empty(); };
    g_count_places = o.count("ask");
    if (o.count("ask")) asked(o["ask"], field);
    else for (u32 k = 0; k < fields && !g_cafe.exited; k++) field();
    over = true;
    for (std::thread &t : others) t.join();
    g_amiibos = nullptr, reader.reset(), link.reset();
    gettimeofday(&b, nullptr);
    const double s = b.tv_sec - a.tv_sec + (b.tv_usec - a.tv_usec) / 1e6;
    LOG("%llu fields in %.1f s; %s\n", (unsigned long long)g_cafe.fields, s, g_cafe.why.c_str());
    tell_threads();
    for (u32 k = 0; k < CORES; k++) LOG("  processor %u: %.1f million cycles a second\n", k, g_cores[k].cycles / (g_cafe.fields / 59.94) / 1e6);
    return 0;
}
