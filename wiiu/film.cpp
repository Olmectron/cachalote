// Films: the h264 library, by the names programs look for it with. The decoding itself is in h264.h; a program gives it a picture's text and somewhere to put
// it, and is called when there are some to be shown. What a program asks for is written in its own memory for it ("work memory"), where only what we tell it is.
// The console has a chip for this: the thread that asks for a picture waits, and the others go on. Here it's two of the host's threads.
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

#include "cafe.h"
#include "h264.h"

u32 assembled(const u32 *code, size_t n, std::initializer_list<u32> calls);
void go_to(Cpu &c, u32 pc);
void gpu_changed(u32 at, u32 size);
void plat_film_starts();  // one of those threads: where it runs
extern bool g_quick;

namespace {
enum : u32 { FINE = 0, DONE = 0x80 | 100, WRONG = 0x1010000, NOT_ONE = 0x1080000 };
struct Result {
    bs32 status, a; be<double> time; bs32 w, h, pitch; u8 cut, b[3]; bs32 top, bottom, left, right; u8 pan, c[3]; b32 d[4], picture; u8 more, e[3]; b32 f[11];
};
static_assert(offsetof(Result, w) == 0x10 && offsetof(Result, top) == 0x20 && offsetof(Result, picture) == 0x44 && sizeof(Result) == 0x78);
constexpr u32 MOST = 40, ROOM = 0x100 + 4 * MOST + sizeof(Result) * MOST;
struct Told { b32 count, list, user, a[61]; b32 at[MOST]; Result r[MOST]; };  // (in the work memory)
static_assert(sizeof(Told) <= ROOM + 0x100);
struct Film {
    h264::Decoder d;
    u32 told = 0, user = 0, one_by_one = 0;
    const u8 *text = nullptr;
    u32 size = 0;
    double time = 0;
    std::deque<h264::Decoder::Out> out;
    u64 spent = 0;
    u32 pictures = 0;
    enum : u32 { NOTHING, ASKED, READY } state = NOTHING;
    u32 into = 0, memory = 0;
    bool good = false, over = false;
    std::thread thread;
    std::mutex mutex;
    std::condition_variable asked;
    ~Film() {
        if (!thread.joinable()) return;
        { const std::lock_guard<std::mutex> g(mutex); over = true; }
        asked.notify_one(), thread.join();
    }
    void one() {
        const u64 t0 = now();
        u32 w = d.w, h = 0;
        good = (w || h264::Decoder::size_of(text, size, w, h)) && d.decode(text, size, time, at<u8>(into), (16 * (d.w ? d.w : w / 16) + 255) & ~255);
        spent += now() - t0;
        if (++pictures == 240) LOG("[film] %u x %u: %.2f ms a picture\n", 16 * d.w, 16 * d.h, 1000. * spent / TICKS / 240), pictures = 0, spent = 0;
    }
    void work() {
        plat_film_starts();
        std::unique_lock<std::mutex> g(mutex);
        for (;;) {
            asked.wait(g, [&] { return over || state == ASKED; });
            if (over) return;
            g.unlock(), one(), g.lock();
            state = READY;
            g.unlock(), plat_lock(), wake(memory), plat_unlock(), g.lock();
        }
    }
};
std::map<u32, Film> g_films;
Film *film(u32 memory) { const auto f = g_films.find(memory); return f == g_films.end() ? nullptr : &f->second; }

bool drop(u32 memory) {  // (it may be at a picture, and want the system's lock)
    auto one = g_films.extract(memory);
    if (!one) return false;
    const Apart others;
    return one = {}, true;
}

// (the program's over: its threads must be too before its memory goes)
void close_all() { std::map<u32, Film> all; all.swap(g_films); }

// What's called and with what, until there's no more to be shown
void next(Cpu &c) {
    const u32 memory = c.gpr[3];
    Film *const f = film(memory);
    c.gpr[3] = 0;
    if (!f || f->out.empty() || !f->told) return;
    Told &t = *at<Told>(memory);
    const u32 n = f->one_by_one ? 1 : std::min<u32>(f->out.size(), MOST);
    for (u32 k = 0; k < n; k++) {
        const auto o = f->out.front();
        f->out.pop_front();
        Result &r = t.r[k];
        memset(&r, 0, sizeof r);
        r.status = 100, r.time = o.time, r.w = o.w, r.h = o.h, r.pitch = (o.w + 255) & ~255, r.picture = ea(o.into), t.at[k] = ea(&r);
        r.cut = (o.crop[0] | o.crop[1] | o.crop[2] | o.crop[3]) != 0, r.left = o.crop[0], r.right = o.crop[1], r.top = o.crop[2], r.bottom = o.crop[3];
    }
    t.count = n, t.list = ea(t.at), t.user = f->user;
    c.gpr[3] = ea(&t), c.gpr[0] = f->told;
}
void tell(Cpu &c, u32 memory, Film &f, u32 status) {  // and the program goes on with that status
    for (const auto &o : f.d.out) f.out.push_back(o);
    f.d.out.clear();
    c.gpr[3] = status;
    if (!f.told) f.out.clear();
    if (f.out.empty()) return;
    static constexpr u32 k_tell[] = {0x7C0802A6, 0x90010004, 0x9421FFE8, 0x93E10010, 0x93C10014, 0x7C7F1B78, 0x7C9E2378,                                        // r31: the memory, r30: the status
                                     0x7FE3FB78, 0x60000000, 0x60000000, 0x7D8903A6, 0x4E800421, 0x7C0903A6, 0x2C030000, 0x4182000C, 0x4E800421, 0x4BFFFFDC,    // next(memory); none: out; the program's own
                                     0x7FC3F378, 0x83E10010, 0x83C10014, 0x38210018, 0x80010004, 0x7C0803A6, 0x4E800020};
    static const u32 to = assembled(k_tell, std::size(k_tell), {stub_of(next, "a film's next pictures")});
    c.gpr[3] = memory, c.gpr[4] = status, go_to(c, to);
}

u32 H264DECMemoryRequirement(u32, u32, s32 w, s32 h, b32 *size) { return !size || w <= 0 || h <= 0 ? (u32)WRONG : (*size = 0x40000, (u32)FINE); }
u32 H264DECCheckMemSegmentation(u32 memory, u32 size) { return !memory || size < sizeof(Told) ? WRONG : FINE; }
u32 H264DECInitParam(u32 size, u32 memory) { return !memory || size < sizeof(Told) ? (u32)WRONG : (drop(memory), g_films[memory], (u32)FINE); }
u32 set_told(u32 memory, u32 v) { Film *const f = film(memory); return f ? f->told = v, (u32)FINE : (u32)WRONG; }
u32 set_one_by_one(u32 memory, u32 v) { Film *const f = film(memory); return f ? f->one_by_one = v, (u32)FINE : (u32)WRONG; }
u32 set_user(u32 memory, u32 v) { Film *const f = film(memory); return f ? f->user = v, (u32)FINE : (u32)WRONG; }
u32 H264DECSetParam(u32 memory, u32 what, u32 v) {
    if (what == 1) return set_told(memory, v);
    if (what == 0x20000002) return set_one_by_one(memory, v ? *at<u8>(v) : 0);
    if (what == 0x70000001) return set_user(memory, v);  // (the place itself is given back)
    LOG("[film] something to set that isn't known: %x, %x\n", what, v);
    return WRONG;
}
u32 H264DECOpen(u32 memory) { return film(memory) ? FINE : WRONG; }
u32 H264DECBegin(u32 memory) {
    Film *const f = film(memory);
    if (!f) return WRONG;
    return f->d.reset(), f->d.out.clear(), f->out.clear(), f->text = nullptr, FINE;
}
u32 H264DECSetBitstream(u32 memory, const u8 *text, u32 size, double time) {
    Film *const f = film(memory);
    if (!f || !text) return WRONG;
    return f->text = text, f->size = size, f->time = time, FINE;
}
void H264DECExecute(Cpu &c) {
    const u32 memory = c.gpr[3], into = c.gpr[4];
    Film *const f = film(memory);
    if (!f || !f->text || !into) { c.gpr[3] = WRONG; return; }
    if (g_quick) f->into = into, f->one();  // (time doesn't go on for who waits)
    else {
        const std::lock_guard<std::mutex> g(f->mutex);
        if (f->state != Film::READY) {
            if (f->state == Film::NOTHING) f->memory = memory, f->into = into, f->state = Film::ASKED, f->asked.notify_one();
            if (!f->thread.joinable()) f->d.helped(true, plat_film_starts), f->thread = std::thread([f] { f->work(); });
            return wait(memory);
        }
        f->state = Film::NOTHING;
    }
    if (f->good) gpu_changed(f->into, ((16 * f->d.w + 255) & ~255) * 16 * f->d.h * 3 / 2);  // (that chip writes by itself, past the caches: the program has nothing to say)
    f->text = nullptr, tell(c, memory, *f, f->good ? DONE : NOT_ONE);
}
void rest(Cpu &c) {
    const u32 memory = c.gpr[3];
    Film *const f = film(memory);
    if (!f) { c.gpr[3] = WRONG; return; }
    f->d.flush(), tell(c, memory, *f, FINE);
}
u32 H264DECClose(u32 memory) { return drop(memory) ? FINE : WRONG; }

// ---- what's in a text
template <class F> u32 look(const u8 *p, u32 n, bs32 *to, F is) {  // where the first part of that kind starts, its 00 00 01 with it
    if (!p || !to) return WRONG;
    for (size_t k = h264::Decoder::next(p, n, 0); k < n; k = h264::Decoder::next(p, n, k)) if (is(p[k] & 31)) return *to = k - 3, FINE;
    return *to = 0, NOT_ONE;
}
u32 H264DECFindDecstartpoint(const u8 *p, u32 n, bs32 *to) { return look(p, n, to, [](u32 k) { return k == 7; }); }
u32 H264DECFindIdrpoint(const u8 *p, u32 n, bs32 *to) { return look(p, n, to, [](u32 k) { return k == 5 || k == 7 || k == 8; }); }
u32 H264DECGetImageSize(const u8 *p, u32 n, u32 from, bs32 *w, bs32 *h) {
    u32 a, b;
    if (!p || !w || !h || from >= n) return WRONG;
    return h264::Decoder::size_of(p + from, n - from, a, b) ? *w = a, *h = b, FINE : NOT_ONE;
}
u32 H264DECCheckDecunitLength(u32, const u8 *p, u32 n, u32 from, bs32 *to) {  // a picture's
    if (!p || !to || from >= n) return WRONG;
    bool seen = false;
    for (size_t k = h264::Decoder::next(p, n, from); k < n; k = h264::Decoder::next(p, n, k)) {
        const u32 kind = p[k] & 31;
        const bool some = kind == 1 || kind == 5;
        if (seen && ((some && k + 1 < n && p[k + 1] & 0x80) || (kind >= 6 && kind <= 9))) return *to = k - 3 - (k > 3 && !p[k - 4]) - from, FINE;
        seen |= some;
    }
    return seen ? *to = n - from, FINE : NOT_ONE;
}

const Export k_list[] = {
    OURS(H264DECMemoryRequirement), OURS(H264DECCheckMemSegmentation), OURS(H264DECInitParam), OURS(H264DECSetParam), OURS(H264DECOpen), OURS(H264DECBegin), OURS(H264DECSetBitstream),
    OURS(H264DECExecute), NAMED("H264DECFlush", rest), NAMED("H264DECEnd", rest), OURS(H264DECClose), OURS(H264DECFindDecstartpoint), OURS(H264DECFindIdrpoint), OURS(H264DECGetImageSize),
    OURS(H264DECCheckDecunitLength), NAMED("H264DECSetParam_FPTR_OUTPUT", set_told), NAMED("H264DECSetParam_OUTPUT_PER_FRAME", set_one_by_one), NAMED("H264DECSetParam_USER_MEMORY", set_user),
};
const Joins joins("h264", k_list);
}  // namespace
void films_over() { close_all(); }
