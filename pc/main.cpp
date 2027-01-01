// The PC's runner: programs run without a window, pictures kept as PNG files. It's how the project is worked on; the players' program is
// the console's (switch/). Usage: see usage().
#ifndef NO_GL
#include <EGL/egl.h>
#include <EGL/eglext.h>
#define GL_GLEXT_PROTOTYPES
#include <GL/glcorearb.h>
#endif
#include <vector>
#include <signal.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <sys/time.h>
#include <unistd.h>
#ifndef NO_GL
#include <zlib.h>
#endif

#include <algorithm>
#include <cstdarg>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <thread>
#include <tuple>

#include "../src/places/places.h"
#include "../src/front/banner.h"
#include "../src/front/around.h"
#include "../src/front/filters.h"
#include "../src/front/front.h"
#include "../src/front/readings.h"
#include "../src/front/screens.h"
#include "../src/front/settings.h"
#include "../src/front/stage.h"
#include "../src/icon/cover.h"
#include "../src/icon/package.h"
#include "../tests/curl_net.h"
#include "../src/input/feel.h"
#include "../src/input/jpeg_enc.h"
#include "../src/input/mic.h"
#include "../src/gx/feeder.h"
#include "../src/gx/gx.h"
#include "../src/gx/render.h"
#include "../src/hw/joy.h"
#include "../src/hw/platform.h"
#include "../src/hw/system.h"
#include "../src/mods/codes.h"
#include "../src/mods/textures.h"
#include "../src/input/link.h"
#include "../src/net/report.h"
#include "../src/net/shelf.h"
#include "../src/net/together.h"
#include "../n64/deck.h"
#include "../n64/gb.h"
#include "../n64/gfx.h"

static FILE *g_log = stderr;
void log_line(const char *f, ...) { va_list a; va_start(a, f), vfprintf(g_log, f, a), va_end(a); }
// The memory at each of its addresses, as translated code expects it with Code::faults: here too, for the console's way is to be tested.
// What has no memory has some that means nothing at its physical addresses, for whoever follows a wrong pointer there. (NOFAULTS: the other way)
static bool g_faults;
static Code *g_code;
#ifdef __x86_64__
static u64 &where(void *c) { return (u64 &)((ucontext_t *)c)->uc_mcontext.gregs[REG_RIP]; }
#else
static u64 &where(void *c) { return (u64 &)((ucontext_t *)c)->uc_mcontext.pc; }
#endif
static int g_memory = -1;
static u8 *memory_everywhere() {
    constexpr u64 MB = 1 << 20, GB = 1 << 30, MEM1 = 32 * MB, MEM2 = 64 * MB, LOCKED = 0x4000, NOTHING = 32 * MB, SIZE = MEM1 + MEM2 + NOTHING + LOCKED;
    const int fd = memfd_create("memory", 0);
    u8 *const m = (u8 *)mmap(nullptr, 4 * GB + 2 * MB, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0) + MB;
    if (fd < 0 || m == (u8 *)MAP_FAILED + MB || ftruncate(fd, SIZE)) return nullptr;
    const auto map = [&](u64 to, u64 from, u64 size) { if (mmap(m + to, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, from) == MAP_FAILED) perror("memory"), exit(1); };
    for (u64 a : {0ull, 0x80000000ull, 0xC0000000ull}) map(a, 0, MEM1), map(a + 0x10000000, MEM1, MEM2);
    for (u64 a : {0x20000000ull, 0xE0000000ull}) map(a, MEM1 + MEM2 + NOTHING, LOCKED);
    for (u64 a = MEM1; a < 0x20000000; a += NOTHING) if (a < 0x08000000 || a >= 0x14000000) map(a, MEM1 + MEM2, NOTHING);
    g_memory = fd;
    struct sigaction act {};
    act.sa_flags = SA_SIGINFO, act.sa_sigaction = [](int, siginfo_t *, void *c) {
        u64 &pc = where(c);
        if (const u64 to = g_code ? code_fault(*g_code, pc) : 0) pc = to;
        else signal(SIGSEGV, SIG_DFL);  // (and it comes again)
    };
    sigaction(SIGSEGV, &act, nullptr), g_faults = true;
    return m;
}
static u8 *g_at;
void plat_window() {
    if (g_memory >= 0 && mmap(g_at + WINDOW, 32 << 20, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, g_memory, 32 << 20) == MAP_FAILED) perror("memory"), exit(1);
}
u8 *plat_memory() {
    if (!getenv("NOFAULTS")) if (u8 *m = memory_everywhere()) return g_at = m;
    void *m = mmap(nullptr, 0x40000000 + (2 << 20), PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (m == MAP_FAILED || mprotect(m, 0x20004000 + (2 << 20), PROT_READ | PROT_WRITE)) perror("memory"), exit(1);  // (what nothing answers is seen)
#ifdef __aarch64__
    static u64 from;
    from = (u64)m + (1 << 20);
    struct sigaction act {};
    act.sa_flags = SA_SIGINFO, act.sa_sigaction = [](int, siginfo_t *i, void *c) {
        const auto &u = ((ucontext_t *)c)->uc_mcontext;
        LOG("[fault] at %llx of its memory, by code at %llx: %08x\n", (unsigned long long)((u64)i->si_addr - from), (unsigned long long)(u.pc - (g_code ? (u64)g_code->rx : 0)), *(u32 *)u.pc);
        for (u32 k = 0; k < 31; k++) LOG("x%-2u %016llx%s", k, (unsigned long long)u.regs[k], k % 4 == 3 ? "\n" : "  ");
        LOG("\n"), _exit(1);
    };
    sigaction(SIGSEGV, &act, nullptr);
#endif
    return (u8 *)m + (1 << 20);
}
void code_flush(Code &k, u32 from, u32 size) { __builtin___clear_cache((char *)k.rx + from, (char *)k.rx + from + size); }
void plat_worker_starts() {}
void plat_slow_starts() {}
void plat_reader_starts() {}
void plat_joy_starts() {}
void plat_share_starts() {}
void plat_link_starts(bool) {}
void plat_pause() { std::this_thread::yield(); }
#ifdef __aarch64__  // (the other PC's translator has its own)
namespace n64 {
void code_memory(u8 *&rw, u8 *&rx, u32 &cap) { cap = 64 << 20, rw = rx = (u8 *)mmap(nullptr, cap, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); }
void code_flush(u8 *, u8 *rx, u32 n) { __builtin___clear_cache((char *)rx, (char *)rx + n); }
}
#endif
void plat_code_memory(Code &k) {
    constexpr u32 CAP = 256u << 20;
    if (!k.rx) k.rx = k.rw = (u8 *)mmap(nullptr, CAP, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    static const char *less = getenv("CODE");  // (bytes: to see what happens when it's full)
    g_code = &k, k.faults = g_faults;
    code_init(k, k.rw, k.rx, less ? std::min(CAP, (u32)atoi(less)) : CAP);
}

static u32 W = 640, H = 480;
static bool narrow = false;  // the picture is 4:3 in the middle of it
#ifndef NO_GL
static bool start_gl() {
    setenv("LIBGL_ALWAYS_SOFTWARE", "1", 0);
    auto get = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay d = get ? get(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr) : EGL_NO_DISPLAY;
    if (!eglInitialize(d, nullptr, nullptr)) return false;
    eglBindAPI(EGL_OPENGL_API);
    const EGLint want[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    EGLConfig c;
    EGLint n = 0;
    if (!eglChooseConfig(d, want, &c, 1, &n) || !n) return false;
    const EGLint size[] = {EGL_WIDTH, (EGLint)W, EGL_HEIGHT, (EGLint)H, EGL_NONE};
    EGLSurface s = eglCreatePbufferSurface(d, c, size);
    const EGLint version[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    EGLContext x = eglCreateContext(d, c, EGL_NO_CONTEXT, version);
    return s && x && eglMakeCurrent(d, s, s, x);
}
static u8 *g_rgb;  // where the next picture goes
static std::function<void()> g_seen;  // told of each one that's shown (--film)
static Renderer *start_renderer(u32 size, bool apart) {
    Renderer *r = new_gl_renderer(size, [] {
        if (!g_rgb) return;
        glPixelStorei(GL_PACK_ALIGNMENT, 1), glReadPixels(0, 0, W, H, GL_RGB, GL_UNSIGNED_BYTE, g_rgb);
        if (g_seen) g_seen();
    });
    if (!apart) return r;
    const EGLDisplay d = eglGetCurrentDisplay();
    const EGLSurface s = eglGetCurrentSurface(EGL_DRAW);
    const EGLContext x = eglGetCurrentContext();
    eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT), r->set_apart(true);
    std::thread([=] { eglBindAPI(EGL_OPENGL_API), eglMakeCurrent(d, s, s, x), r->paint_apart(); }).detach();
    return r;
}
static void picture(System &s, const Picture &p, u8 *rgb) {
    g_rgb = rgb, s.gx_now().flush();
    s.gx->render->present(s, p.addr, p.stride, p.width, p.on ? p.height : 0, narrow ? H * 4 / 3 : W, H, narrow ? (W - H * 4 / 3) / 2 : 0), s.gx->render->finish();
}
#else  // the ARM64 build, for the emulated processor: it draws nothing, but it can record
static bool start_gl() { return false; }
static void picture(System &, const Picture &, u8 *) {}
static Renderer *start_renderer(u32, bool) { return nullptr; }
#endif
#ifndef NO_GL
static void png(const std::string &path, const u8 *rgb, u32 w, u32 h) {  // rows bottom first, as OpenGL gives them
    std::vector<u8> raw;
    for (u32 y = h; y--;) raw.push_back(0), raw.insert(raw.end(), rgb + y * w * 3, rgb + (y + 1) * w * 3);
    uLongf n = compressBound(raw.size());
    std::vector<u8> z(n);
    compress2(z.data(), &n, raw.data(), raw.size(), 6);
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) return perror(path.c_str());
    auto chunk = [&](const char *kind, const u8 *p, u32 len) {
        u8 b[4];
        put32(b, len), fwrite(b, 1, 4, f), fwrite(kind, 1, 4, f), len && fwrite(p, 1, len, f);
        put32(b, len ? crc32(crc32(0, (const u8 *)kind, 4), p, len) : crc32(0, (const u8 *)kind, 4)), fwrite(b, 1, 4, f);
    };
    u8 head[13];
    put32(head, w), put32(head + 4, h), memcpy(head + 8, "\x08\x02\0\0", 5);
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f), chunk("IHDR", head, 13), chunk("IDAT", z.data(), n), chunk("IEND", nullptr, 0);
    fclose(f);
}
#else
static void png(const std::string &, const u8 *, u32, u32) {}
#endif
// A disc's own banner, as the list and the screen before a game show it: the pictures asked for, and the sound
static void write_wav(const std::string &path, const s16 *p, u32 frames, u32 rate) {
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) return;
    u8 h[44]{};
    auto le = [&](u32 at, u32 v, u32 n) { for (u32 k = 0; k < n; k++) h[at + k] = v >> 8 * k; };
    memcpy(h, "RIFF", 4), le(4, 36 + 4 * frames, 4), memcpy(h + 8, "WAVEfmt ", 8), le(16, 16, 4), le(20, 1, 2), le(22, 2, 2), le(24, rate, 4), le(28, rate * 4, 4), le(32, 4, 2), le(34, 16, 2);
    memcpy(h + 36, "data", 4), le(40, 4 * frames, 4), fwrite(h, 1, 44, f), fwrite(p, 4, frames, f), fclose(f);
}
#ifndef NO_GL
static int show_banner(const std::string &file, const std::string &key, const std::set<u32> &shots, const std::string &out, const std::string &wav, u32 size, bool icon) {
    Banner b;
    if (file.ends_with(".bnr")) {
        std::ifstream in(file, std::ios::binary);
        const std::vector<u8> d((std::istreambuf_iterator<char>(in)), {});
        if (!read_banner(d, d.size() > 0x44 && !memcmp(&d[0x40], "IMET", 4), false, b)) return puts("not a banner"), 1;
    } else {
        std::string why;
        const auto d = open_disc(file, key, why);
        if (!d) return puts(why.c_str()), 1;
        if (!read_banner(*d, b)) return puts("the disc has no banner that can be read"), 1;
    }
    printf("name: %s\nmaker: %s\nabout: %s\n%zu bytes for the channel, %zu for its icon, %zu of sound\n", b.name.c_str(), b.maker.c_str(), b.about.c_str(), b.channel.size(), b.icon.size(), b.tune.size());
    if (Tune t; !wav.empty() && read_tune(b.tune, t)) printf("sound: %u frames at %u, again from %d\n", t.frames(), t.rate, (int)t.again), write_wav(wav, t.stereo.data(), t.frames(), t.rate);
    if (!b.picture.empty()) {
        std::vector<u8> rgb;
        for (u32 y = 32; y--;) for (u32 x = 0; x < 96; x++) for (u32 c = 0; c < 24; c += 8) rgb.push_back(b.picture[96 * y + x] >> c);
        return png(out + ".png", rgb.data(), 96, 32), 0;
    }
    W = 1280, H = 720;
    if (!start_gl()) return puts("no OpenGL here"), 1;
    System &s = *new System(false);
    s.gx->render = start_renderer(size, false);
    WiiLayout l;
    if (!l.load(icon ? b.icon : b.channel)) return puts("no layout in it"), 1;
    const Stage stage{s, W, H};
    stage.put(l);
    std::vector<u8> rgb(W * H * 3);
    g_rgb = rgb.data();
    for (u32 k = 0; !shots.empty() && k <= *shots.rbegin(); k++, l.step()) if (shots.count(k)) {
        icon ? stage.show(&l, nullptr, 170, 96) : stage.show(&l, nullptr);
        s.gx->render->finish(), png(out + "-" + std::to_string(k) + ".png", rgb.data(), W, H);
    }
    printf("%u programs, %u textures\n", s.gx->render->programs.load(), s.gx->render->textures);
    return 0;
}
#endif
#ifndef NO_GL
// What a menu needs, from a list of buttons and touches, and at which of its pictures: 10-12:down,40-41:t640x400
struct Scripted : FrontHost {
    Script script;
    std::vector<u16> letters = std::vector<u16>(256 * 16);
    std::vector<s16> heard;
    u32 played = 0;
    double worst = 0, all = 0;
    Renderer *r = nullptr;
    std::chrono::steady_clock::time_point due, shown;
    Scripted(const std::string &where, const std::string &file, const std::string &keys, const std::set<u32> &shots, const std::string &out, const u8 *rgb) {
        if (!script.read(keys.c_str())) puts("--keys FROM-TO:NAME,..."), exit(2);
        if (FILE *f = fopen(file.c_str(), "rb")) { if (fread(letters.data(), 2, letters.size(), f) != letters.size()) puts("that font is short"); fclose(f); }
        else puts("no font");
        link = k_together, home = root = where, font = letters.data(), due = shown = std::chrono::steady_clock::now();
        read = [=, this](u32 &held, Touch &t) {
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - shown).count();
            worst = std::max(worst, ms), all += ms;
            if (shots.count(script.frame)) r->finish(), png(out + "-" + std::to_string(script.frame) + ".png", rgb, W, H);
            std::this_thread::sleep_until(due += std::chrono::microseconds(16667)), shown = std::chrono::steady_clock::now();
            script.next(held, t), played = std::min<size_t>(played + 800, heard.size() / 2);
            return shots.empty() || script.frame <= *shots.rbegin() + 1;
        };
        sound = [this](const s16 *p, u32 n, u32 rate) { for (float at = 0; at < n; at += rate / 48000.0f) heard.push_back(p[2 * (u32)at]), heard.push_back(p[2 * (u32)at + 1]); };
        sounding = [this] { return (u32)(heard.size() / 2) - played; };
        arrange = [] { puts("(who is which player)"); };
    }
    void tell() const { printf("%u pictures, %.1f ms each, %.1f at worst; %.1f s of sound\n", script.frame, all / std::max(1u, script.frame), worst, heard.size() / 96000.0); }
};
// Icons in a HOME menu that isn't there: the folder's keys.txt has the two keys, made up, and what would be installed goes to PREFIX.nsp. Its net
// folder is the internet: net/HOST/PATH, a tenth of a second each
struct NetFolder final : icon::Net {
    std::string folder;
    int get(const std::string &host, const std::string &path, std::string &body, std::string &why) override {
        for (u32 k = 0; k < 10 && !stopped; k++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        if (stopped) return why = "stopped", 0;
        FILE *f = fopen((folder + "/" + host + path).c_str(), "rb");
        printf("[net] %s%s: %d\n", host.c_str(), path.c_str(), f ? 200 : 404);
        if (!f) return 404;
        body.resize(32 << 20), body.resize(fread(body.data(), 1, body.size(), f)), fclose(f);
        return 200;
    }
};
static void pretend_home(FrontHost &h, const std::string &out) {
    static std::set<u64> there;
    const std::string home = h.home;
    report::after(home);
    // (SELF: the file that's changed for another version's. NET=curl: the internet there is, and not that folder)
    if (const char *self = getenv("SELF")) h.self = self, h.console = "switch", h.now = [] { return (s64)time(nullptr); };
    if (const char *a = getenv("ADDRESS")) h.address = [a] { return std::string(a); };
    h.net = [=]() -> std::unique_ptr<icon::Net> {
        if (const char *n = getenv("NET"); n && !strcmp(n, "curl")) return std::make_unique<CurlNet>();
        if (access((home + "/net").c_str(), R_OK)) return nullptr;
        auto n = std::make_unique<NetFolder>();
        n->folder = home + "/net";
        return n;
    };
    if (access((home + "/keys.txt").c_str(), R_OK)) return;
    h.icon_there = [](u64 id) { return there.count(id) > 0; }, h.take_icon = [](u64 id, std::string &) { return there.erase(id) > 0; };
    h.put_icon = [=](const icon::Shortcut &s, const std::vector<u32> &picture, std::string &why) {
        icon::Icon i{s.id, s.name, s.author, {}, "sdmc:/switch/cachalote/cachalote.nro", "\"sdmc:/switch/cachalote/cachalote.nro\" \"" + s.game + "\""};
        icon::Keys keys;
        icon::Package p;
        jpeg_enc::encode((const u8 *)picture.data(), 256, 256, false, 92, i.picture);
        if (!keys.load(home + "/keys.txt")) return why = "no keys", false;
        if (!icon::make(i, keys, p, why)) return false;
        if (FILE *f = fopen((out + ".nsp").c_str(), "wb")) fwrite(p.nsp.data(), 1, p.nsp.size(), f), fclose(f);
        if (FILE *f = fopen((out + ".jpg").c_str(), "wb")) fwrite(i.picture.data(), 1, i.picture.size(), f), fclose(f);
        printf("[icon] %016llx %s, %s: %s\n", (unsigned long long)s.id, s.name.c_str(), s.author.c_str(), i.args.c_str());
        return there.insert(s.id).second;
    };
    h.type = [](std::string &name, const char *) {  // (TYPE=this|then this)
        static std::string all = getenv("TYPE") ? getenv("TYPE") : "";
        if (all.empty()) { name += ", mine"; return; }
        const size_t e = std::min(all.find('|'), all.size());
        name = all.substr(0, e), all.erase(0, e + 1);
    };
}
// All that comes before a game, as the console has it
static int show_front(const std::string &home, const std::string &font, const std::string &keys, const std::set<u32> &shots, const std::string &out, const std::string &wav, u32 size) {
    W = 1280, H = 720;
    if (!start_gl()) return puts("no OpenGL here"), 1;
    System &s = *new System(false);
    s.gx->render = start_renderer(size, false);
    std::vector<u8> rgb(W * H * 3);
    g_rgb = rgb.data();
    const Stage stage{s, W, H};
    Scripted h(home, font, keys, shots, out, g_rgb);
    h.r = s.gx->render, pretend_home(h, out);
    h.network = true, places::open_book(home + "/places.txt");
    h.drive = [](std::string &, std::string &why) { return why = "no drive answered: is it plugged in?", false; };
    filters::open({home + "/filters"}), around::open(home + "/pictures");
    Front front(stage, h);
    const std::string path = front.choose();
    printf("chosen: %s\n", path.c_str()), h.tell();
    if (!path.empty()) {
        const auto p = front.wait(path);
        stage.show(nullptr, p.data()), s.gx->render->finish(), png(out + "-wait.png", rgb.data(), W, H);
    }
    if (!wav.empty()) write_wav(wav, h.heard.data(), h.heard.size() / 2, 48000);
    return 0;
}
#endif
static System *g_system;
static double seconds() { timeval t; gettimeofday(&t, nullptr); return t.tv_sec + t.tv_usec * 1e-6; }

static int usage() {
    puts("cachalote [options] program.dol|program.elf|disc.iso\n"
         "  --frames N         stop after N fields (300)\n"
         "  --shots A,B,...    keep the picture at these fields: PREFIX-A.png\n"
         "  --out PREFIX       (shot)\n"
         "  --keys LIST        buttons held: FROM-TO:NAME,... NAME: a b x y z start up down left right l r, and the stick's su sd sl sr\n"
         "                     a Wii Remote's ra rb r1 r2 plus home, pl pr pd pu: where it points (and up down left right; needs --remote)\n"
         "  --between          pictures in between, so that there are sixty a second (BETWEEN=1: always one, whatever the program's pace)\n"
         "  --screen N         the screen has N times in each field (1): 2 is one of a hundred and twenty, 1.2 a console that's too slow\n"
         "  --film FROM-TO,... all that's shown in those fields, also in between: PREFIX-FIELD-N.png\n"
         "  --hurry            as if always late: every other picture is left out\n"
         "  --wide             a GameCube's scenes drawn wider, on a screen of 16:9; --stretch: that screen, and the picture as it is\n"
         "  --language N       the console's, as src/input/language.h numbers them: 5 is Spanish\n"
         "  --shape F:S,...    from field F on a GameCube's picture is 0: 4:3, 1: 16:9 as it is, 2: 16:9 with more at the sides\n"
         "  --hears HZ         the microphone hears this note; --unplug FROM-TO: a Wii's are away between these fields\n"
         "  --felt FILE        what the controllers do in the hands: seconds, player, how strong and at what pace, twice\n"
         "  --link             the picture and the controller to Toronja Link, on UDP port 28300\n"
         "  --remote           a Wii Remote with a Nunchuk instead of the controller\n"
         "  --kind K           nunchuk, remote, sideways or classic, held as the console's full controller holds it: a b x y, l r (its ZL ZR), z (its R), swing (its L),\n"
         "                     pl pr pd pu (its right stick); and joy: a Joy-Con instead, whose front goes where that stick says\n"         "  --wii              the program is a Wii's\n"
         "  --disc FILE        a disc in the drive of a program that isn't on it\n"
         "  --key FILE         the Wii's common key, 16 bytes, from your own console\n"
         "  --saves FOLDER     memory cards\n"
         "  --pak K P          what's plugged in the Nintendo 64's controller K, from 0: both (a Rumble Pak and a Controller Pak), rumble, memory, none\n"
         "  --lent K G S       or a Transfer Pak with what another program lends (tests/lender.cpp): the game number G there, and its save number S (-1: a new one)\n"
         "  --gameboy K G S    or a Transfer Pak, with the Game Boy's game G and its save S\n"
         "  --then FILE        the disc there is when a program asks for another\n"
         "  --wav FILE         the sound\n"
         "  --scale N          the frame buffer's size (1); 1.5, 2.25 and other quarters too\n"
         "  --seconds N        stop then, whatever it's doing\n"
         "  --clock N          the time it starts at, in seconds since 1970: programs take their chance from it\n"
         "  --reference        no translation: instructions one by one\n"
         "  --hash N           print a checksum of the memory every N fields\n"
         "  --work FILE        each field's milliseconds here, of them for new code, the vertices so far and where it is, to that file\n"
         "  --apart            the commands' reading and OpenGL each on a thread of its own, as on the console\n"
         "  --record N,N,...   four pictures' drawing from each of those fields on, to PREFIX-N.gx\n"
         "  --trace N          two fields' calls from field N on, by the reference, to PREFIX.calls\n"
         "  --play FILE        draws a recording: PREFIX.png\n"
         "  --quarters N       with it, the scene drawn at N quarters of a pixel for each of the console's, up to four times --scale\n"
         "  --slanted N        samples of the textures seen at a slant, at most (1: as the program asks)\n"
         "  --filter FILE      with --play, a filter of the picture: crt.glsl, or one of the folder filters\n"
         "  --around FILE      with --play, a picture around it: PNG, JPEG or BMP\n"
         "  --gba N            Game Boy Advances on these ports, a bit each, played by others (tests/joylink.sh makes a build with that)\n"
         "  --own N            and on these, played here and seen beside the picture; --layout N: how; --mirror; --cartridge FILE: in all of them\n"
         "                     With --shots their pictures are written too, PREFIX-FIELD-PORT.ppm\n"
         "                     Buttons 1a 1b 1s 1start 1up 1down 1left 1right 1l 1r, and with 2, 3 and 4, are the Advance's of that port\n"
         "  --plug F:O:N,...   from field F on, O is what --own says and N what --gba does: cables come and go\n"
         "  --readings FONT    what's measured, at the picture's corner\n"
         "  --pace             no faster than 60 fields a second\n"
         "  --together N       with others on this PC (each its GBX_ADDR, 1 to 4): N: a room that begins with N more; 0: to the first one found\n"
         "  --wireless         with it, as the consoles' local wireless does; --unfair: the room's console doesn't wait for its own hand\n"
         "  --cable            with --together: each its own program, joined by the GameCube's network adapter\n"
         "  --spoil N          a bit of the memory is another from field N on: the others have to notice\n"
         "  --banner           the disc's own banner instead (or a .bnr file's), --icon its icon: --shots, --out, --wav\n"
         "  --front FONT       what comes before a game: the folder given has games, FONT is 256 letters of 16x16 bits; with --play, the menu over\n"
         "                     that picture. --shots, --out, --wav, and\n"
         "                     --keys, with the console's buttons (a b x y l r plus minus r3 up down left right) and touches: 40-42:t640x400\n"
         "  --no-gl            don't draw");
    return 2;
}

int main(int argc, char **argv) {
    int lent_to = -1, lent_game = 0, lent_save = 0;
    std::string paks[4], gameboy[4], gameboy_save[4], file, out = "shot", disc_file, then, key = "common-key.bin", wav, home;
    bool dump = false;
    double times = 1;
    std::vector<std::pair<u32, u32>> film;
    const auto filmed = [&](u32 at, u32 more) { return std::any_of(film.begin(), film.end(), [&](auto &f) { return at + more >= f.first && at < f.second + more; }); };
    std::set<u32> shots;
    struct Press { u32 from, to; u32 b; };
    std::vector<Press> keys;
    FILE *work = nullptr, *feels = nullptr;
    std::string unplug;
    u32 frames = 300, size = 4, hash = 0, quarters = 0, slanted = 1;
    u32 record_at = 0, trace_at = 0, trace_for = 2, gba = 0, own = 0, layout = 0;
    bool mirror = false;
    std::string cartridge, letters;
    std::vector<std::pair<Press, u32>> advances;  // what's held, and on which port
    std::map<u32, std::pair<u32, u32>> plugs;
    std::map<u32, u32> shapes;
    int others = -1;
    u32 spoil = 0;
    bool pace = false, wireless = false, fair = true, cable = false;
    auto due = std::chrono::steady_clock::now();
    bool banner = false, icon = false;
    std::string front, front_keys, filter, beside;
    bool remote = false, apart = false, aside = false, linked = false, between = false, hurry = false, widen = false;
    controls::Kind kind = controls::KINDS;
    std::set<u32> records;
    std::string play;
    bool wii = false, gl = true, reference = false;
#ifdef NO_GL
    gl = false;
#endif
    Host host;
    host.clock = 1700000000;  // (always the same, so that two runs are)
    static const std::map<std::string, u32> names{{"ra", 0x100000}, {"rb", 0x200000}, {"r1", 0x400000}, {"r2", 0x800000}, {"plus", 0x1000000}, {"home", 0x2000000}, {"pl", 0x4000000}, {"pr", 0x8000000}, {"pd", 0x10000000}, {"pu", 0x20000000}, {"swing", 0x40000000}, {"joy", 0x80000000}, {"sl", 0x10000}, {"sr", 0x20000}, {"sd", 0x40000}, {"su", 0x80000}, {"a", Pad::A}, {"b", Pad::B}, {"x", Pad::X}, {"y", Pad::Y}, {"z", Pad::Z}, {"start", Pad::START}, {"up", Pad::UP},
                                                  {"down", Pad::DOWN}, {"left", Pad::LEFT}, {"right", Pad::RIGHT}, {"l", Pad::L}, {"r", Pad::R}};
    for (int k = 1; k < argc; k++) {
        const std::string a = argv[k];
        auto next = [&]() -> std::string { if (k + 1 >= argc) exit(usage()); return argv[++k]; };
        if (a == "--frames") frames = std::stoul(next());
        else if (a == "--shots") { const std::string v = next(); for (size_t p = 0; p < v.size(); p = std::min(v.find(',', p), v.size() - 1) + 1) shots.insert(std::stoul(v.substr(p))); }
        else if (a == "--out") out = next();
        else if (a == "--keys") {
            std::string v = next() + ",";
            if (!front.empty()) { front_keys = v; continue; }
            for (size_t p = 0, q; (q = v.find(',', p)) != std::string::npos; p = q + 1) {
                Press x{};
                char name[16] = "";
                if (sscanf(v.substr(p, q - p).c_str(), "%u-%u:%15s", &x.from, &x.to, name) != 3) return usage();
                static const std::map<std::string, u32> theirs{{"a", 1}, {"b", 2}, {"s", 4}, {"start", 8}, {"right", 16}, {"left", 32}, {"up", 64}, {"down", 128}, {"r", 256}, {"l", 512}};
                if (name[0] >= '1' && name[0] <= '4' && theirs.count(name + 1)) { x.b = theirs.at(name + 1), advances.push_back({x, name[0] - '1'}); continue; }
                if (!names.count(name)) return usage();
                x.b = names.at(name), keys.push_back(x);
            }
        } else if (a == "--wii") wii = true;
        else if (a == "--disc") disc_file = next();
        else if (a == "--then") then = next();  // the disc there is when a program asks for another
        else if (a == "--key") key = next();
        else if (a == "--saves") host.saves = next();
        else if (a == "--pak") { const int k = std::stoi(next()) & 3; paks[k] = next(); }
        else if (a == "--lent") { lent_to = std::stoi(next()) & 3, lent_game = std::stoi(next()), lent_save = std::stoi(next()); }
        else if (a == "--gameboy") { const int k = std::stoi(next()) & 3; gameboy[k] = next(), gameboy_save[k] = next(); }
        else if (a == "--dump") dump = true;
        else if (a == "--home") home = next();  // where its cheats and its textures are, in Dolphin's folders
        else if (a == "--wav") wav = next();
        else if (a == "--scale") size = std::clamp((u32)(std::stod(next()) * 4 + 0.5), 4u, 16u);
        else if (a == "--quarters") quarters = std::stoul(next());
        else if (a == "--slanted") slanted = std::stoul(next());
        else if (a == "--seconds") alarm(std::stoul(next()));
        else if (a == "--hears") {
            static double pace, at;
            pace = std::stod(next()), mic::g_hear = [](s16 *to, u32 n, u32 rate) { while (n--) *to++ = std::lrint(12000 * std::sin(at)), at = std::fmod(at + 2 * M_PI * pace / rate, 2 * M_PI); };
        } else if (a == "--unplug") unplug = next();
        else if (a == "--felt") { if ((feels = fopen(next().c_str(), "w"))) setvbuf(feels, nullptr, _IOLBF, BUFSIZ); }
        else if (a == "--clock") host.clock = std::stoul(next());
        else if (a == "--reference") reference = true;
        else if (a == "--hash") hash = std::stoul(next());
        else if (a == "--work") work = fopen(next().c_str(), "w");
        else if (a == "--record") { const std::string v = next(); for (size_t p = 0; p < v.size(); p = std::min(v.find(',', p), v.size() - 1) + 1) records.insert(std::stoul(v.substr(p))); }
        else if (a == "--trace") { const std::string v = next(); trace_at = std::stoul(v); if (const size_t p = v.find('+'); p + 1) trace_for = std::stoul(v.substr(p + 1)); }  // FIELD[+HOW MANY]
        else if (a == "--play") play = next();
        else if (a == "--no-gl") gl = false;
        else if (a == "--quick") g_quick_colors = true;  // (colors as the consoles' programs have them)
        else if (a == "--front") front = next();  // (before --keys)
        else if (a == "--filter") filter = next();
        else if (a == "--around") beside = next();
        else if (a == "--banner") banner = true;
        else if (a == "--icon") banner = icon = true;
        else if (a == "--remote") remote = true;
        else if (a == "--link") linked = true;
        else if (a == "--between") between = true;
        else if (a == "--screen") times = std::stod(next());
        else if (a == "--film") { const std::string v = next(); for (size_t i = 0; i < v.size(); i = v.find(',', i) + 1 ? v.find(',', i) + 1 : v.size()) film.push_back({(u32)std::stoul(v.substr(i)), (u32)std::stoul(v.substr(v.find('-', i) + 1))}); }
        else if (a == "--hurry") hurry = true;
        else if (a == "--quick") g_quick_colors = true;
        else if (a == "--wide") widen = true, W = 1280, H = 720;
        else if (a == "--language") language::console = std::stoul(next());
        else if (a == "--stretch") W = 1280, H = 720;
        else if (a == "--shape") {
            const std::string list = next();
            for (size_t at = 0; at < list.size(); at = std::min(list.find(',', at), list.size()) + 1) {
                u32 f = 0, k = 0;
                if (sscanf(list.c_str() + at, "%u:%u", &f, &k) == 2) shapes[f] = k;
            }
            W = 1280, H = 720;
        }
        else if (a == "--kind") {
            const std::string k = next();
            remote = true;
            for (u32 j = 0; j < controls::KINDS; j++) if (k == controls::k_kind_keys[j]) kind = (controls::Kind)j;
        }
        else if (a == "--apart") apart = true;
        else if (a == "--aside") aside = true;  // large parts of the program are translated on a thread of their own, as on a console
        else if (a == "--gba") gba = std::stoul(next());
        else if (a == "--own") own = std::stoul(next()), W = 1920, H = 1080;
        else if (a == "--plug") {
            const std::string list = next();
            for (size_t at = 0; at < list.size(); at = std::min(list.find(',', at), list.size()) + 1) {
                u32 f = 0, o = 0, n = 0;
                if (sscanf(list.c_str() + at, "%u:%u:%u", &f, &o, &n) == 3) plugs[f] = {o, n};
            }
            W = 1920, H = 1080;
        }
        else if (a == "--layout") layout = std::stoul(next());
        else if (a == "--mirror") mirror = true;
        else if (a == "--cartridge") cartridge = next();
        else if (a == "--readings") letters = next();
        else if (a == "--pace") pace = true;
        else if (a == "--together") others = std::stoi(next());
        else if (a == "--wireless") wireless = true;
        else if (a == "--unfair") fair = false;
        else if (a == "--cable") cable = true;
        else if (a == "--spoil") spoil = std::stoul(next());
        else if (a[0] == '-') return usage();
        else file = a;
    }
    if (!play.empty()) {
        if (!filter.empty()) W = 1440, H = 1080;  // (as on a television)
        if (!beside.empty()) W = 1920, H = 1080;
        if (!start_gl()) return puts("no OpenGL here"), 1;
        System &s = *new System(wii);
        s.gx->render = start_renderer(size, apart); s.gx->render->between = between, s.gx->render->widen = widen, s.gx->render->sized(0, quarters), s.gx->render->slanted(slanted);
#ifndef NO_GL
        filters::open({"filters"});
        if (const Filter *f = filters::find(filter)) s.gx->render->filter(f->text);
        else if (!filter.empty()) return puts("no filter is called that"), 1;
        if (!beside.empty()) {
            Around a;
            const size_t bar = beside.rfind('/');
            around::open(bar == beside.npos ? "." : beside.substr(0, bar));
            if (!around::read(beside.substr(bar + 1), a)) return 1;
            s.gx->render->around(&a, W, H);
        }
#endif
        Picture p;
        FILE *f = fopen((play + ".show").c_str(), "rb");
        if (quarters) s.gx->play(play.c_str());  // (the size changes where one picture ends)
        if (!f || fread(&p, sizeof p, 1, f) != 1 || !s.gx->play(play.c_str())) return printf("%s can't be played\n", play.c_str()), 1;
        std::vector<u8> rgb(W * H * 3);
#ifndef NO_GL
        if (!front.empty()) {  // and a game's menu over it
            Scripted h("/tmp", front, front_keys, shots, out, rgb.data());
            h.r = s.gx->render;
            theme::load("/tmp/theme.txt");
            Options o;
            if (const char *g = getenv("GUIDE")) {  // PLAYER'S KIND,WHAT THEY HOLD: as input/controls.h and front/host.h number them
                h.holder.player = 0, h.holder.has = (Holder::Has)atoi(strchr(g, ',') + 1), h.holder.moves = true, h.holder.touches = h.holder.has == Holder::OWN;
                o.controls.kind[0] = atoi(g);
            }
            const int asked = Front::settings(h, o, "play.iso", wii, true, "The game's name", [&](const u32 *over) { if (over) h.r->note((const u8 *)over, 1280, 720, true); picture(s, p, rgb.data()); }, {}, false,
                {language::offered(wii ? language::WII : language::GAMECUBE, 'P'), true, (int)language::nearest(language::console, ~0u), wii ? 1 : -1});
            return printf("asked: %d\n", asked), h.tell(), fflush(stdout), _exit(0), 0;
        }
#endif
        picture(s, p, rgb.data()), png(out + ".png", rgb.data(), W, H);
        printf("%u vertices, %u programs, %u textures\n", s.gx->vertices, s.gx->render->programs.load(), s.gx->render->textures);
        return fflush(stdout), _exit(0), 0;
    }
    if (file.empty()) return usage();
#ifndef NO_GL
    if (!front.empty()) { const int r = show_front(file, front, front_keys, shots, out, wav, size); return fflush(stdout), _exit(r), r; }
    if (banner) { const int r = show_banner(file, key, shots, out, wav, size, icon); return fflush(stdout), _exit(r), r; }
#endif
    std::ifstream in(file, std::ios::binary);
    char magic[4]{};
    in.read(magic, 4);
    const bool program = file.size() > 4 && (!strcasecmp(file.c_str() + file.size() - 4, ".dol") || !strcasecmp(file.c_str() + file.size() - 4, ".elf"));
    const bool cartridge_game = n64::named_as_rom(file);
    std::unique_ptr<Disc> disc;
    if (!program && !cartridge_game) disc_file = file;
    if (!disc_file.empty()) {
        std::string why;
        if (!(disc = open_disc(disc_file, key, why))) return printf("%s: %s\n", disc_file.c_str(), why.c_str()), 1;
        printf("disc: %s, \"%s\", %zu files\n", disc->id, disc->title.c_str(), disc->files().size());
        if (!program) wii = disc->wii;
    }
    std::unique_ptr<Together> together;
    if (others >= 0) {
        Together::Game game{file, 1, host.saves, wii};
        for (char c : disc ? std::string(disc->id) : file.substr(file.rfind('/') + 1)) game.key = game.key * 31 + c;
        if (disc) game.key = disc_sum(*disc);
        if (disc && !home.empty()) game.kept = System::kept(home, *disc);
        together.reset(new_together(game, "Console " + std::string(getenv("GBX_ADDR") ? getenv("GBX_ADDR") : "1")));
        if (!together) return puts("this build has no link"), 1;
        together->fair(fair);
        if (!together_by_itself(*together, others, wireless ? Together::WIRELESS : Together::NETWORK, {host.clock, true, widen, language::nearest(language::console, disc ? languages_of(*disc) : 0)}, [](const std::string &w) { if (!w.empty()) printf("%s\n", w.c_str()); return true; }, cable ? Together::CABLE : Together::ALIKE)) return 1;
        if (together->saves() != host.saves) home.clear();
        host.clock = together->setup().clock, host.saves = together->saves(), widen = together->setup().widen;
    }
    if (gl && !start_gl()) return puts("no OpenGL here"), 1;
    System &s = *new System(wii);
    if (getenv("SLOW")) s.count_slow();
    if (!then.empty()) s.other_disc = [&](const Disc &) { std::string why; auto d = open_disc(then, key, why); if (!d) printf("%s: %s\n", then.c_str(), why.c_str()); return d; };
    g_system = &s, s.same = cable ? nullptr : together.get();
    if (cable && together) s.lan_on(*together);
    signal(SIGALRM, [](int) { g_system->quit = true; });
    s.reference = reference, s.disc = disc.get(), s.widen = widen, s.speak(together && !cable ? together->setup().language : language::nearest(language::console, s.languages()));
    if (gl) s.gx->render = start_renderer(size, apart);
    s.aside.background = aside, s.feeder->reader.background = s.mixer.background = apart, s.gx->share.helper(apart), s.chip_waits = !apart;
    auto plan = [&] {
        JoyPlan p;
        p.wireless = false;
        for (u32 k = 0; k < 4; k++) p.port[k] = own >> k & 1 ? JoyPlan::HERE : gba >> k & 1 ? JoyPlan::AWAY : JoyPlan::NOBODY, p.cartridge[k] = cartridge;
        return p;
    };
    if ((gba | own) || !plugs.empty()) if (JoyLink *l = new_gba_link()) s.joy.reset(new Joy(l, plan(), true));
    std::vector<u8> rgb(W * H * 3);
    auto beside_it = [&] { const Beside b = screens::places(std::popcount(own), layout, mirror, false); s.gx->render->beside(own ? &b : nullptr, H); };
    if (gl && own) beside_it();
    std::vector<u16> font(256 * 16);
    if (!letters.empty()) { if (FILE *f = fopen(letters.c_str(), "rb")) ui::g_font = fread(font.data(), 2, font.size(), f) == font.size() ? font.data() : nullptr, fclose(f); }
    std::unique_ptr<Link> other(linked ? new_link(false) : nullptr);
    if (gl && times != 1) s.gx->render->wants = [times, shown = 0u](u32 n) mutable { return shown += !n, Wish{(shown + n) * times, (float)times, times == std::floor(times)}; };
#ifndef NO_GL
    if (gl && !film.empty()) g_seen = [&, at = 0u, n = 0u]() mutable {
        n = std::exchange(at, s.frames) == s.frames ? n + 1 : 0;
        if (filmed(at, 0)) png(out + "-" + std::to_string(at) + "-" + std::to_string(n) + ".png", g_rgb, W, H);
    };
#endif
    if (gl) s.gx->render->timeless = true, s.gx->render->between = between, s.gx->render->hurry = hurry, s.gx->render->widen = widen, s.gx->render->sized(0, quarters), s.gx->render->slanted(slanted);
    if (gl && other) s.gx->render->share(other.get());
    static controls::Player who;
    FILE *sound = wav.empty() ? nullptr : fopen(wav.c_str(), "wb");
    u32 sound_bytes = 0, sound_rate = 48000;
    if (sound) fseek(sound, 44, SEEK_SET);
    host.sound = [&](const s16 *p, u32 n, u32 rate) {
        if (own && s.joy) {  // (theirs are at 48 kHz: what's lost at another rate doesn't matter here)
            static std::vector<s16> with;
            with.assign(p, p + 2 * n), s.joy->hear((s16 (*)[2])with.data(), n, 0.8f), p = with.data();
        }
        if (other) other->sound(p, n, rate);
        if (sound) fwrite(p, 4, n, sound), sound_bytes += 4 * n, sound_rate = rate;
    };
    host.console = [](const char *t, u32 n) { printf("[program] %.*s", n, t); };
    host.pad = [&](int port, Pad &p) {
        if (port || remote || (gba | own) & 1) return;
        if (controls::Hand h; other && other->hand(h)) { static const controls::Settings usual; return who.gamecube(usual, h, p); }
        p.connected = true, p.buttons = 0;
        u32 held = 0;
        for (const Press &k : keys) if (s.frames >= k.from && s.frames < k.to) held |= k.b;
        p.buttons = held, p.x = held & 0x10000 ? 28 : held & 0x20000 ? 228 : 128, p.y = held & 0x40000 ? 28 : held & 0x80000 ? 228 : 128;
        p.l = held & Pad::L ? 255 : 0, p.r = held & Pad::R ? 255 : 0;
    };
    host.wii_pad = [&](int n, WiiPad &p) {
        if (n || !remote) return;
        u32 held = 0;
        for (const Press &k : keys) if (s.frames >= k.from && s.frames < k.to) held |= k.b;
        if (kind != controls::KINDS) {  // (as on the console: from a full controller's buttons)
            controls::Hand h;
            static const std::pair<u32, u32> has[] = {{Pad::A, controls::A}, {Pad::B, controls::B}, {Pad::X, controls::X}, {Pad::Y, controls::Y}, {Pad::UP, controls::UP}, {Pad::DOWN, controls::DOWN}, {Pad::LEFT, controls::LEFT}, {Pad::RIGHT, controls::RIGHT},
                {Pad::L, controls::ZL}, {Pad::R, controls::ZR}, {Pad::Z, controls::R}, {Pad::START, controls::PLUS}, {0x2000000, controls::L3}};
            h.here = true;
            for (auto [from, to] : has) if (held & from) h.buttons |= to;
            h.stick[0][0] = held & 0x10000 ? -1 : held & 0x20000 ? 1 : 0, h.stick[0][1] = held & 0x40000 ? -1 : held & 0x80000 ? 1 : 0;
            h.stick[1][0] = held & 0x4000000 ? -1 : held & 0x8000000 ? 1 : 0, h.stick[1][1] = held & 0x10000000 ? -1 : held & 0x20000000 ? 1 : 0;
            if (held & 0x40000000) h.buttons |= controls::L;
            // (a Joy-Con that's moved: "joy" for as long as it's in somebody's hand, which goes where the right stick says; with "swing", a wheel)
            static controls::Arm hand;
            if (held & 0x80000000) hand.follow(h.stick[1][0], h.stick[1][1], held & 0x40000000, 0.005f, h.motion), h.points = true, h.stick[1][0] = h.stick[1][1] = 0, h.buttons &= ~controls::L;
            static const controls::Settings usual;
            if (controls::Hand o; other && other->hand(o)) h.add(o);
            return who.wii(usual, kind, h, p);
        }
        p.connected = p.pointing = true, p.plugged = WiiPad::NUNCHUK;
        static const std::pair<u32, u16> map[] = {{0x100000, WiiPad::A}, {0x200000, WiiPad::B}, {0x400000, WiiPad::ONE}, {0x800000, WiiPad::TWO}, {0x1000000, WiiPad::PLUS}, {0x2000000, WiiPad::HOME},
                                                  {Pad::UP, WiiPad::UP}, {Pad::DOWN, WiiPad::DOWN}, {Pad::LEFT, WiiPad::LEFT}, {Pad::RIGHT, WiiPad::RIGHT}};
        for (auto [from, to] : map) if (held & from) p.buttons |= to;
        p.stick_x = held & 0x10000 ? -1 : held & 0x20000 ? 1 : 0, p.stick_y = held & 0x40000 ? -1 : held & 0x80000 ? 1 : 0;
        p.point_x = held & 0x4000000 ? -0.5f : held & 0x8000000 ? 0.5f : 0, p.point_y = held & 0x10000000 ? -0.5f : held & 0x20000000 ? 0.5f : 0;
        p.z = held & Pad::Z, p.c = held & Pad::Y;
    };
    const char *const ahead = getenv("AHEAD");  // (pieces of code translated in each field before they're needed, as a console does with the time it has left)
    const u32 tell_from = getenv("TELL64") ? atoi(getenv("TELL64")) : ~0u, tell_what = getenv("TELL64") && strchr(getenv("TELL64"), ':') ? atoi(strchr(getenv("TELL64"), ':') + 1) : 1, tell_for = getenv("TELL64") && strchr(getenv("TELL64"), '+') ? atoi(strchr(getenv("TELL64"), '+') + 1) : 3;
    host.present = [&](const Picture &p) {
        n64::g_tell = s.frames >= tell_from && s.frames < tell_from + tell_for ? tell_what : 0;  // (TELL64=FIELD:WHAT+HOW MANY)
        for (int n = ahead ? atoi(ahead) : 0; n > 0 && s.translate_more(); n--) ;
        if (spoil && s.frames == spoil) s.mem[0x1000] ^= 1;
        if (together) if (const std::string t = together->said(); !t.empty()) printf("field %u: %s\n", s.frames, t.c_str());
        if (trace_at && s.frames == trace_at) s.reference = true, s.trace = fopen((out + ".calls").c_str(), "w");
        if (trace_at && s.frames == trace_at + trace_for) fclose(s.trace), s.trace = nullptr, s.quit = true;
        auto record = [&] { return out + "-" + std::to_string(record_at) + ".gx"; };
        for (u32 from = 0, to = 0; !unplug.empty() && sscanf(unplug.c_str(), "%u-%u", &from, &to) == 2 && (s.frames == from || s.frames == to);) { s.plug_in(s.frames == to); break; }
        if (pace) std::this_thread::sleep_until(due = std::max(due + std::chrono::microseconds(16683), std::chrono::steady_clock::now() - std::chrono::milliseconds(50)));
        if (other) if (const std::string t = other->said(); !t.empty()) printf("%s\n", t.c_str());
        if (s.joy) if (const std::string t = s.joy->said(); !t.empty()) printf("%s\n", t.c_str());
        if (const auto it = shapes.find(s.frames); it != shapes.end()) {
            narrow = !it->second, s.set_widen(it->second == 2);
            if (gl) s.gx->render->finish(), s.gx->render->widen = s.widen;
        }
        if (const auto it = plugs.find(s.frames); s.joy && it != plugs.end()) {
            std::tie(own, gba) = it->second, s.joy->change(plan());
            if (gl) beside_it();
        }
        for (u32 k = 0, n = 0; k < 4; k++) if (own >> k & 1) {
            u32 held = 0;
            for (const auto &[x, port] : advances) if (port == k && s.frames >= x.from && s.frames < x.to) held |= x.b;
            s.joy->press(k, held);
            static std::vector<u32> seen[4];
            std::vector<u32> &px = seen[k];
            if (s.joy->picture(k, px) && gl) s.gx->render->advance(n, px.data());
            if (shots.count(s.frames) && px.size() == Joy::W * Joy::H) if (FILE *f = fopen((out + "-" + std::to_string(s.frames) + "-" + std::to_string(k + 1) + ".ppm").c_str(), "wb")) {
                fprintf(f, "P6 %u %u 255\n", Joy::W, Joy::H);
                for (u32 p : px) for (u32 c = 0; c < 3; c++) fputc(p >> 8 * c & 255, f);
                fclose(f);
            }
            n++;
        }
        if (gl && ui::g_font) {
            const readings::Measured m{29.97f, 29.97f, 0.88f, 6, 8, 1020, 307, 1331, {63, 91, 30}, 77, 612, 3189};
            const readings::Drawn d = readings::draw(readings::lines(m, true, true, true), H * 24 / 1080);
            s.gx->render->readings((const u8 *)d.px.data(), d.w, d.h);
        }
        s.gx_now();
        if (!s.gx->recording && records.count(s.frames)) record_at = s.frames, s.gx->record(record().c_str());
        if (s.gx->recording && s.frames == record_at + 8) {  // (four pictures; what's shown last, and where, goes at the end of its name's twin)
            fclose(s.gx->recording), s.gx->recording = nullptr, s.gx->recorded = {};
            FILE *f = fopen((record() + ".show").c_str(), "wb");
            fwrite(&p, sizeof p, 1, f), fclose(f);
        }
        if (gl && (other || between) && !shots.count(s.frames)) picture(s, p, filmed(s.frames, 3) ? rgb.data() : nullptr);
        if (!gl || !shots.count(s.frames)) return;
        picture(s, p, rgb.data());
        png(out + "-" + std::to_string(s.frames) + ".png", rgb.data(), W, H);
        printf("field %u: %s, %ux%u at %08x, stride %u\n", s.frames, p.on ? "on" : "off", p.width, p.height, p.addr, p.stride);
    };
    if (feels) host.feel = [&](int k, const Feel &f) { fprintf(feels, "%.4f %d %.3f %.1f %.3f %.1f\n", (double)s.time() / s.hz(), k, f.low, f.low_hz, f.high, f.high_hz); };
    if (together && !cable) {
        together->held = host.pad, together->held_remote = host.wii_pad;
        together->waiting = [&, told = 0](const std::string &w) mutable { if (told++ % 200 == 0) printf("field %u: %s\n", s.frames, w.c_str()); return true; };
        host.pad = [&, pad = host.pad](int k, Pad &p) { if (!together->pad(k, p)) pad(k, p); };
        host.wii_pad = [&, remote = host.wii_pad](int k, WiiPad &p) { if (!together->remote(k, p)) remote(k, p); };
    }
    host.home = home;
    s.host = host, s.host.letters = ui::g_font;
    if (cartridge_game) {
        n64::Rom r;
        std::string why;
        if (!n64::open_rom(file, r, why)) return puts(why.c_str()), 1;
        auto d = std::make_unique<n64::Deck>(s);
        d->m.reference = reference;
        if (!d->start(std::move(r), host.saves)) return 1;
        n64::GbCart::written = shelf::written;
        if (lent_to >= 0) {  // (the first console that lends)
            shelf::open(host.saves.empty() ? "." : host.saves, false);
            const double began = seconds();
            for (shelf::State was = shelf::OFF;; usleep(20000)) {
                const shelf::Seen n = shelf::seen();
                if (n.state != was) printf("lent: state %d; %s\n", was = n.state, n.said.c_str());
                if (n.state == shelf::LOOKING && !n.rooms.empty()) shelf::go(0), usleep(100000);
                if (n.taken) { gameboy[lent_to] = n.game, gameboy_save[lent_to] = n.save; break; }
                if (n.state == shelf::READY) shelf::take(lent_game, lent_save), usleep(100000);
                if (seconds() - began > 20) return puts("nobody lends"), 1;
            }
        }
        for (u32 k = 0; k < 4; k++) {
            const n64::Pak is = !gameboy[k].empty() ? n64::Pak::TRANSFER : paks[k] == "rumble" ? n64::Pak::RUMBLE : paks[k] == "memory" ? n64::Pak::MEMORY : paks[k] == "none" ? n64::Pak::NONE : n64::Pak::BOTH;
            d->plug(k, is, gameboy[k], gameboy_save[k], "");
        }
        s.other = std::move(d);
    } else if (program) {
        std::ifstream f(file, std::ios::binary);
        std::vector<u8> d((std::istreambuf_iterator<char>(f)), {});
        s.boot_state();
        if (!s.load_dol(d.data(), d.size())) return printf("%s isn't a program for these consoles\n", file.c_str()), 1;
    } else if (!s.boot_disc()) return puts("the disc's program can't be loaded"), 1;
    codes::Book book;
    std::unique_ptr<Textures> textures;
    if (gl && !home.empty() && s.disc) textures = std::make_unique<Textures>(home, s.disc->id, !dump, dump), s.gx->render->pack(textures.get(), 1 << 30);
    if (u8 h[8]; !home.empty() && s.disc && s.disc->read(0, h, 8)) book.open(home, s.disc->id, h[7]), s.use_codes(book, true);
    const double t0 = seconds();
    s.translate_all();
    const double t1 = seconds();
    const double ticks = [] { const double a = seconds(); const u64 b = ticks_now(); while (seconds() < a + 0.01) {} return (ticks_now() - b) / (seconds() - a); }();
    while (s.frames < frames && !s.quit) {
        const auto own = [] { timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec + t.tv_nsec / 1e9; };  // (other programs' time isn't in it)
        const double before = own();
        const Spent was = g_spent;
        s.run_frame();
        if (work) fprintf(work, "%u %.1f %.1f %u %08x\n", s.frames, 1000 * (own() - before), (g_spent.translating - was.translating) * 1e3 / ticks, s.gx->vertices, s.cpu.pc);
        if (hash && s.frames % hash == 0) {
            u64 h = 1;
            for (u32 a = 0x3400; a < 0x01800000; a += 8) { u64 v; memcpy(&v, s.mem + a, 8); h = (h ^ v) * 0xFF51AFD7ED558CCDull, h ^= h >> 32; }
            printf("field %u: memory %016llx, pc %08x\n", s.frames, (unsigned long long)h, s.cpu.pc);
        }
    }
    const double t2 = seconds();
    if (lent_to >= 0) { s.other.reset(), shelf::close(); }
    if (together) printf("%s\n", together->log().c_str()), s.same = nullptr, together.reset();
    if (s.gx_now().tellings != s.feeder->tellings) printf("BAD: the feeder walked past %u tellings, the reader %u\n", s.feeder->tellings, s.gx->tellings);
    if (getenv("STATE")) {
        s.tell_state();
        if (const char *d = getenv("DUMP")) { FILE *f = fopen(d, "wb"); fwrite(s.mem, 1, 0x01800000, f); if (s.wii || s.cpu.window) fwrite(s.mem + 0x10000000, 1, s.wii ? 0x04000000 : 0x02000000, f); fclose(f); }
        s.tell_slow();
    }
    if (work) fclose(work);
    if (feels) fclose(feels);
    if (sound) {
        u8 h[44]{};
        auto le = [&](u32 at, u32 v, u32 n) { for (u32 k = 0; k < n; k++) h[at + k] = v >> 8 * k; };
        memcpy(h, "RIFF", 4), le(4, 36 + sound_bytes, 4), memcpy(h + 8, "WAVEfmt ", 8), le(16, 16, 4), le(20, 1, 2), le(22, 2, 2), le(24, sound_rate, 4), le(28, sound_rate * 4, 4), le(32, 4, 2), le(34, 16, 2);
        memcpy(h + 36, "data", 4), le(40, sound_bytes, 4), rewind(sound), fwrite(h, 1, 44, sound), fclose(sound);
    }
    if (gl && (between || hurry)) printf("%u pictures in between, %u not, %u fields filled, %u seen; %u left out\n", s.gx->render->made_between.load(), s.gx->render->refused_between.load(), s.gx->render->filled_between.load(), s.gx->render->seen_between.load(), s.gx->render->skipped);
    printf("%u fields in %.2f s (%.2f s to translate); pc %08x, lr %08x; %u vertices, %u programs, %u textures\n", s.frames, t2 - t1, t1 - t0, s.cpu.pc, s.cpu.lr, s.gx->vertices,
           s.gx->render ? s.gx->render->programs.load() : 0, s.gx->render ? s.gx->render->textures : 0);
    if (!reference) printf("code: %zu units, %u bytes, %u of %u instructions left to C++\n", s.code.units.size(), s.code.size, s.code.rare_words, s.code.guest_words);
    fflush(stdout);
    _exit(0);
}
