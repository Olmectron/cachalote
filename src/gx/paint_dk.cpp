// The half of the renderer that tells the Switch's graphics chip itself, by deko3d: the same packets as paint.cpp, the same pictures, with
// no driver between that looks at everything again. Its programs are made here by uam (third_party/uam) and kept on the card.
// The Switch 2's, by drako3d (third_party/drako3d), which is deko3d for that chip, and uam2 (third_party/uam2rt).
#ifdef __SWITCH__
#include <deko3d.h>
#include <malloc.h>
#include <switch.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

#include "../hw/worker.h"
#include "../input/link.h"
#include "paint.h"

#ifdef __SWITCH2__
extern "C" {
bool uam2rt_init(void);
void *uam2rt_compile_glsl(const char *source, int stage, size_t *out_size, char **out_log);  // 0 vertices', 4 pixels'
unsigned short getuid() { return 0; }  // (its log's: whether it's somebody else who runs it)
unsigned short geteuid() { return 0; }
unsigned short getgid() { return 0; }
unsigned short getegid() { return 0; }
}
static int uam_compile_mem(int vertex, const char *glsl, void **data, unsigned *size) {
    static const bool up = uam2rt_init();
    std::string text = glsl;  // (it doesn't know this one by name, and has it anyway)
    if (const size_t at = text.find("#extension GL_ARB_shader_image_load_store"); at != text.npos) text.erase(at, text.find('\n', at) - at);
    size_t n = 0;
    char *said = nullptr;
    *data = up ? uam2rt_compile_glsl(text.c_str(), vertex ? 0 : 4, &n, &said) : nullptr;
    if (!*data) LOG("[dk] the compiler said: %.600s\n", said ? said : "nothing");
    return free(said), *size = n, *data != nullptr;
}
static void uam_free(void *data) { free(data); }
static const char *uam_id() { return "uam2 57adc81"; }
#else
extern "C" int uam_compile_mem(int vertex, const char *glsl, void **data, unsigned *size);
extern "C" void uam_free(void *data);
extern "C" const char *uam_id(void);
#endif

extern std::atomic<u32> g_vsync;  // Options::vsync (switch/main.cpp)
extern std::atomic<u32> g_smooth;  // Options::between
extern std::atomic<u32> g_screen_rate;  // how many times a second the screen is at, or 0: nobody asked
extern const char k_build[];  // a sum of the sources, by the build scripts
namespace {
u64 fnv(const void *p, size_t n, u64 h = 14695981039346656037ull) {
    for (const u8 *b = (const u8 *)p; n; n--) h = (h ^ *b++) * 1099511628211ull;
    return h;
}
constexpr u32 up(u32 v, u32 to) { return (v + to - 1) / to * to; }

const char *k_head = "#version 450\n#define BLOCK layout(std140, binding = 0)\n#define WAY(n) layout(location = n)\n#define EVEN noperspective\n#define MAPS layout(binding = 0)\n#define EXACT\n";
const char *k_full_v = "layout(location = 0) out vec2 uv;\nvoid main() { uv = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0; gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0); }\n";

// Programs' parts made on two more threads. While the picture goes on, they take what time the painter's core and the reader's have left; when it
// waits for them, the painter makes them too, and they go before who waits for it meanwhile: on this system a thread has no turn while a more important
// one wants its core, and one of them may hold what the compiler shares.
// The Switch 2's compiler makes one at a time, whoever asks, and goes so deep that its thread needs 8 MB of stack: there, one thread makes them all, on a
// core that nobody else here uses, if the system gives one
struct Makers {
    struct Part { bool vertex; u64 id; std::string text; std::vector<u8> code; bool alone = false, done = false, good = false; };  // alone: somebody waits for it (`one`)
#ifdef __SWITCH2__
    static constexpr u32 HELPERS = 1, STACK = 8 << 20;
    static constexpr bool HERE = false;  // the painter may make them too
#else
    static constexpr u32 HELPERS = 2, STACK = 1 << 20;
    static constexpr bool HERE = true;
#endif
    static bool compile(bool vertex, const std::string &text, std::vector<u8> &out) {
        void *d = nullptr;
        unsigned n = 0;
        out.clear();
        if (!uam_compile_mem(vertex, text.c_str(), &d, &n)) return false;
        return out.assign((u8 *)d, (u8 *)d + n), uam_free(d), true;
    }
    void post(bool vertex, u64 id, std::string text) {
        start();
        std::unique_lock l(mutex);
        going.push_back(std::make_unique<Part>(Part{vertex, id, std::move(text), {}}));
        todo.push_back(going.back().get());
        wake.notify_all();
    }
    void hurry() {  // until all those asked for are made
        { std::unique_lock l(mutex); if (going.empty()) return; }
        put(true);
        const At at(THE_PAINTER, "waits for programs that are being made");
        if (HERE || !started) work();
        { std::unique_lock l(mutex); ended.wait(l, [&] { return going.empty(); }); }
        put(false);
    }
    bool one(bool vertex, const std::string &text, std::vector<u8> &out) {  // this one now
        if (!HERE) start();
        if (HERE || !started) return compile(vertex, text, out);
        Part p{vertex, 0, text, {}, true};
        const At at(THE_PAINTER, "waits for a program");
        put(true);
        {
            std::unique_lock l(mutex);
            todo.push_front(&p), wake.notify_all(), ended.wait(l, [&] { return p.done; });
        }
        return put(false), out.swap(p.code), p.good;
    }
    std::vector<std::unique_ptr<Part>> take() { std::unique_lock l(mutex); return std::exchange(made, {}); }
    bool busy() { std::unique_lock l(mutex); return !going.empty(); }
    ~Makers() {
        { std::unique_lock l(mutex); over = true, wake.notify_all(); }
        for (u32 k = 0; k < started; k++) threadWaitForExit(&helpers[k]), threadClose(&helpers[k]);
    }

private:
    Thread helpers[HELPERS]{};
    u32 started = 0;
    std::mutex mutex;
    std::condition_variable wake, ended;
    std::vector<std::unique_ptr<Part>> going, made;
    std::deque<Part *> todo;
    bool over = false, tried = false;
    void put(bool first) {  // where they run, and before whom (0x3B: nobody)
#ifdef __SWITCH2__
        static const s32 free = [] {
            u64 cores = 0;
            svcGetInfo(&cores, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
            for (s32 k = 3; k < 8; k++) if (cores >> k & 1) return k;
            return -1;
        }();
        if (free >= 0) { for (u32 k = 0; k < started; k++) svcSetThreadCoreMask(helpers[k].handle, free, 1 << free); return; }
#endif
        const u32 here = svcGetCurrentProcessorNumber();
        for (u32 k = 0; k < started; k++) { const u32 on = (here + first + k) % 3; svcSetThreadCoreMask(helpers[k].handle, on, 1 << on), svcSetThreadPriority(helpers[k].handle, first ? 0x2B : 0x3B); }
    }
    void start() {
        if (tried) return;
        tried = true;
        for (Thread &t : helpers) {
            if (R_FAILED(threadCreate(&t, [](void *me) { ((Makers *)me)->help(); }, this, nullptr, STACK, 0x3B, -2))) break;
            threadStart(&t), started++;
        }
        put(false);
    }
    void work() {
        for (std::unique_lock l(mutex); !todo.empty() && !over;) {
            Part *const p = todo.front();
            todo.pop_front();
            l.unlock(), p->good = compile(p->vertex, p->text, p->code), l.lock();
            if (p->alone) { p->done = true, ended.notify_all(); continue; }
            const auto at = std::find_if(going.begin(), going.end(), [p](const auto &x) { return x.get() == p; });
            made.push_back(std::move(*at)), going.erase(at);
            if (going.empty()) ended.notify_all();
        }
    }
    void help() {
        for (;;) {
            { std::unique_lock l(mutex); wake.wait(l, [&] { return over || !todo.empty(); }); if (over) return; }
            work();
        }
    }
};

// The memory the chip has used stays the chip's: another renderer's, after this one, and never the program's again. The system may still have a
// mark on it, and then it can't be a thread's stack
struct ChipMemory {
    struct Piece { void *at; size_t size; bool taken; };
    std::mutex lock;
    std::vector<Piece> pieces;
    static ChipMemory &get() { static ChipMemory m; return m; }
    static DkResult take(void *, size_t align, size_t size, void **out) {
        if (align < DK_MEMBLOCK_ALIGNMENT) return (*out = memalign(align, size)) ? DkResult_Success : DkResult_OutOfMemory;
        ChipMemory &m = get();
        const std::lock_guard<std::mutex> g(m.lock);
        Piece *best = nullptr;
        for (Piece &p : m.pieces) if (!p.taken && p.size >= size && p.size <= 2 * size && !((uintptr_t)p.at & (align - 1)) && (!best || p.size < best->size)) best = &p;
        if (!best) {
            void *const at = memalign(align, size);
            if (!at) return DkResult_OutOfMemory;
            m.pieces.push_back({at, size, false}), best = &m.pieces.back();
        }
        best->taken = true;
        return *out = best->at, DkResult_Success;
    }
    static void give(void *, void *at) {
        {
            ChipMemory &m = get();
            const std::lock_guard<std::mutex> g(m.lock);
            for (Piece &p : m.pieces) if (p.at == at) return p.taken = false, void();
        }
        free(at);
    }
};

// Memory for pictures, taken from the system in big pieces and given out by need. What's given back waits until the chip is done with it.
struct Place { s32 block = -1; u32 at = 0, size = 0; };
struct Heap {
    struct Block { DkMemBlock mem; std::map<u32, u32> free; };  // free: place, size
    std::vector<Block> blocks;
    DkDevice dev = nullptr;
    Place take(u32 size, u32 align) {
        size = up(size, 512);
        for (u32 tries = 0; tries < 2; tries++) {
            for (u32 b = 0; b < blocks.size(); b++) for (auto &[at, n] : blocks[b].free) {
                const u32 to = up(at, align);
                if (to + size > at + n) continue;
                auto &f = blocks[b].free;
                const u32 from = at, end = at + n;
                f.erase(from);
                if (to > from) f[from] = to - from;
                if (end > to + size) f[to + size] = end - to - size;
                return {(s32)b, to, size};
            }
            DkMemBlockMaker m;
            dkMemBlockMakerDefaults(&m, dev, up(std::max(size + align, 32u << 20), DK_MEMBLOCK_ALIGNMENT));
            m.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
            const DkMemBlock mem = dkMemBlockCreate(&m);
            if (!mem) break;
            blocks.push_back({mem, {{0, m.size}}});
        }
        LOG("[dk] no memory for a picture of %u bytes\n", size);
        return {};
    }
    void give(const Place &p) {
        if (p.block < 0 || !p.size) return;
        auto &f = blocks[p.block].free;
        auto it = f.emplace(p.at, p.size).first;
        if (auto next = std::next(it); next != f.end() && it->first + it->second == next->first) it->second += next->second, f.erase(next);
        if (it != f.begin()) if (auto prev = std::prev(it); prev->first + prev->second == it->first) prev->second += it->second, f.erase(it);
    }
};

struct Image {
    DkImage img;
    Place place;
    u32 desc = 0, w = 0, h = 0, quarters = 4;  // (quarters: the size it was drawn at)
    s32 frame = -1;                            // which of the frame buffer's its memory is, if it is one's
    explicit operator bool() const { return w; }
};

// How many pictures the screen has yet to take when it's sent one: its service says, and the libraries don't. (The program's linked with these in between)
u32 g_before;
#ifdef __SWITCH2__
}  // namespace
u32 (*g_screen_gives)(const GsvNativeSync &);  // told of each picture sent: what's reached when the screen leaves it for the next one. It says how many are before
namespace {
extern "C" Result __real_vi2PresentLayer(Vi2Layer *, u8, u32, const Vi2PresentOptions *, const Vi2Dependency *, u64 *, Vi2Dependency *);
extern "C" Result __wrap_vi2PresentLayer(Vi2Layer *l, u8 slot, u32 image, const Vi2PresentOptions *o, const Vi2Dependency *made, u64 *slots, Vi2Dependency *given) {
    // (the slots that are free say less: the one on the screen has its own, and they're given back when the service gets to it)
    const Result r = __real_vi2PresentLayer(l, slot, image, o, made, slots, given);
    g_before = g_screen_gives && R_SUCCEEDED(r) ? g_screen_gives(*given) : 0;
    return r;
}
#else
extern "C" Result __real_bqQueueBuffer(Binder *, s32, const BqBufferInput *, BqBufferOutput *);
extern "C" Result __wrap_bqQueueBuffer(Binder *b, s32 slot, const BqBufferInput *in, BqBufferOutput *out) {
    const Result r = __real_bqQueueBuffer(b, slot, in, out);
    g_before = R_SUCCEEDED(r) && out->numPendingBuffers ? out->numPendingBuffers - 1 : 0;
    return r;
}
#endif

struct DkPainter final : Painter {
    static constexpr u32 SLOTS = 3, SCREENS = 4, PIECE = 2 << 20, IMAGES = 16384, SAMPLERS = 4096, SCREEN_W = 1920, SCREEN_H = 1080;
    void *const window;
    const std::function<void()> before, after;
    DkDevice dev = nullptr;
    DkQueue queue = nullptr;
    DkSwapchain chain = nullptr;
    bool ok = false;
    std::vector<DkMemBlock> owned;

    // ---- memory the processor writes and the chip reads: pieces, which come back when the chip has passed the picture they were used for
    struct Piece { DkMemBlock mem; u8 *cpu; DkGpuAddr gpu; u32 size; };
#ifdef __SWITCH2__
    // (its orders apart from the rest, in memory the chip keeps no copy of, as the library's own: with one, others have seen that chip stop)
    static constexpr u32 ORDERS = 1, SORTS = 2;
#else
    static constexpr u32 ORDERS = 0, SORTS = 1;
#endif
    std::vector<Piece> spares[SORTS];
    struct Garbage { Place place; u32 desc; };
    struct Times { u64 from[2]; const u64 *to, *shown; };  // (shown: before what's written over the picture)
    struct Slot {
        DkCmdBuf cmd;
        DkFence fence;
        bool busy = false, drew = false;  // (drew: there was more in it than what shows a picture)
        std::vector<Piece> pieces[SORTS];
        std::vector<Garbage> garbage;
        std::vector<Store::Block *> blocks;
        std::vector<Times *> times;
        u64 first = 0;           // when the chip could begin with it
        u64 *counted = nullptr;  // tests: g_counted
    } slots[SLOTS];
    u32 slot = 0, piece_at[SORTS]{}, drawn = 0;
    DkCmdBuf cmd = nullptr;
    u64 last_end = 0;
    struct Data { u8 *cpu; DkGpuAddr gpu; DkMemBlock mem; u32 at; };
    Data room(u32 n, u32 align, u32 sort = 0) {
        auto &has = slots[slot].pieces[sort], &spare = spares[sort];
        u32 at = has.empty() ? 0 : up(piece_at[sort], align);
        if (has.empty() || at + n > has.back().size) {
            const auto it = std::find_if(spare.begin(), spare.end(), [&](const Piece &p) { return p.size >= n; });
            if (it != spare.end()) has.push_back(*it), spare.erase(it);
            else {
                const DkMemBlock m = block(std::max(n, PIECE), DkMemBlockFlags_CpuUncached | (sort ? DkMemBlockFlags_GpuUncached : DkMemBlockFlags_GpuCached));
                has.push_back({m, (u8 *)dkMemBlockGetCpuAddr(m), dkMemBlockGetGpuAddr(m), dkMemBlockGetSize(m)});
            }
            at = 0;
        }
        piece_at[sort] = at + n;
        const Piece &p = has.back();
        return {p.cpu + at, p.gpu + at, p.mem, at};
    }
    DkGpuAddr put(const void *p, u32 n, u32 align) {
        const Data d = room(n, align);
        memcpy(d.cpu, p, n);
        return d.gpu;
    }
    std::mutex owning;
    DkMemBlock try_block(u32 size, u32 flags) {  // (from any thread)
        DkMemBlockMaker m;
        dkMemBlockMakerDefaults(&m, dev, up(size, DK_MEMBLOCK_ALIGNMENT)), m.flags = flags;
        const std::lock_guard l(owning);
        const DkMemBlock b = dkMemBlockCreate(&m);
        if (b) owned.push_back(b);
        else LOG("[dk] no memory: %u bytes\n", size);
        return b;
    }
    DkMemBlock block(u32 size, u32 flags) {
        const DkMemBlock b = try_block(size, flags);
        return ok &= b != nullptr, b;
    }

    // ---- vertices and indexes, written by those who read them from the commands where the chip then has them. In memory that goes through the caches, which
    // are cleaned here: written past them, one copy more, five megabytes a picture took this thread seven milliseconds. (Cleaned by them as they write, that
    // was half a millisecond more: what costs is what goes to memory, not who sends it)
    struct Rows final : Store {
        Rows(DkPainter &p, u32 n) : painter(p), each(n) {}
        DkPainter &painter;
        const u32 each;
        std::mutex lock;
        std::vector<std::unique_ptr<Block>> all;
        std::vector<Block *> spare;
        Block *now = nullptr;  // the one that's being filled, up to `end`: this is one of its users
        u32 end = 0;
        void left(Block *b) { if (!--b->users) spare.push_back(b); }
        Block *take(size_t least, u32 &at) override {
            const std::lock_guard l(lock);
            if (!now || end + least + each / 8 > now->size) {  // (one that grows is copied to another)
                Block *b = nullptr;
                if (const auto it = std::find_if(spare.begin(), spare.end(), [&](Block *x) { return x->size >= least; }); it != spare.end()) b = *it, spare.erase(it);
                else {
                    const u32 size = up(std::max<size_t>(least, each), DK_MEMBLOCK_ALIGNMENT);
                    const DkMemBlock m = painter.try_block(size, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached);
                    if (!m) return nullptr;
                    all.push_back(std::make_unique<Block>(this, (u8 *)dkMemBlockGetCpuAddr(m), dkMemBlockGetGpuAddr(m), size, 0u)), b = all.back().get();
                }
                if (now) left(now);
                now = b, b->users = 1, end = 0;
            }
            return now->users++, at = end, now;
        }
        void filled(Block *b, size_t to) override {
            const std::lock_guard l(lock);
            if (b == now) end = up(to, 256);
        }
        void leave(Block *b) override {
            const std::lock_guard l(lock);
            left(b);
        }
    } rows{*this, 4 << 20}, orders_of{*this, 1 << 20};
    template <class T> void use_store(const Pile<T> &p) {
        if (!p.block) return;
        p.block->users++, slots[slot].blocks.push_back(p.block);
        armDCacheFlush((void *)p.data(), p.size() * sizeof(T));
    }
    template <class T> DkGpuAddr place_of(const Pile<T> &p, u32 from, u32 n) {
        return p.block ? p.block->gpu + p.at + from * sizeof(T) : put(p.data() + from, n * sizeof(T), 4);
    }

    // ---- what goes to the chip, in order
    Times *time = nullptr;
    void report(u64 *to) {
        const Piece &p = slots[slot].pieces[0].back();
        dkCmdBufReportCounter(cmd, DkCounter_Timestamp, p.gpu + ((u8 *)to - p.cpu));
    }
    void begin_part() {
        const Data d = room(sizeof(Times), 32);
        time = (Times *)d.cpu, slots[slot].times.push_back(time), time->shown = nullptr;
        report(time->from), drawn = 0;
    }
    const u64 *now() {
        const Data d = room(32, 32);
        dkCmdBufReportCounter(cmd, DkCounter_Timestamp, d.gpu);
        return (const u64 *)d.cpu;
    }
    // When the chip will be done with a picture: after the ones it has yet, as long as the last ones took. When it was done with one it says by a clock of
    // its own: apart is how far that is from the system's
    u64 lasted[4]{}, ended = 0;
    u32 lasted_at = 0;
    struct Kind { u64 lasted[4]{}, last_part[4]{}; u32 at = 0; } kinds[2];  // those with nothing drawn, and the others
    s64 apart = INT64_MAX;
    void find_apart() {
        for (u32 k = 0; k < 4; k++) {
            const u64 *const t = now();
            dkQueueSubmitCommands(queue, dkCmdBufFinishList(cmd)), dkQueueWaitIdle(queue);
            apart = std::min(apart, (s64)(armGetSystemTick() - armNsToTicks(dkTimestampToNs(t[1]))));
        }
    }
    struct { u64 from, to; } stops[8]{};
    u32 stops_at = 0;
    template <class F> void stopped(const char *what, F f) {
        const At at(THE_PAINTER, what);
        const u64 t0 = armGetSystemTick();
        f(), stops[stops_at++ % 8] = {t0, armGetSystemTick()}, stood += armGetSystemTick() - t0;
    }
    Sent sent_now(const Shown &s) {
        const u64 t = armGetSystemTick();
        u64 blocked = 0;
        for (const auto &x : stops) if (x.to > s.began) blocked += x.to - std::max(x.from, s.began);
        const auto mean = [](const u64 (&of)[4]) { return armNsToTicks((of[0] + of[1] + of[2] + of[3]) / 4); };
        const Kind &mine = kinds[slots[slot].drew];
        const u64 own = mean(mine.lasted), soonest = t + mean(mine.last_part);
        u64 at = ended;
        for (u32 k = 1; k <= SLOTS; k++) if (const Slot &o = slots[(slot + k) % SLOTS]; o.busy) at = std::max(at, o.first) + mean(kinds[o.drew].lasted);
        return {s.number, s.began, t, std::max(soonest, at), std::max(soonest, slots[slot].first + own), mean(lasted), blocked, 0,
                *std::max_element(lasted, lasted + 4) < 2 * *std::min_element(lasted, lasted + 4), own, s.items};
    }
    void submit(DkFence *fence = nullptr) {  // (what's been set stays set for the next ones)
        if (!slots[slot].first) slots[slot].first = armGetSystemTick();
        slots[slot].times.back()->to = now();
        if (g_try & 0x100) {
            static const DkCounter k_which[4] = {DkCounter_FragmentShaderInvocations, DkCounter_SamplesPassed, DkCounter_VertexShaderInvocations, DkCounter_InputVertices};
            const Data c = room(64, 32);
            for (u32 k = 0; k < 4; k++) dkCmdBufReportCounter(cmd, k_which[k], c.gpu + 16 * k);
            slots[slot].counted = (u64 *)c.cpu;
        }
        if (fence) dkCmdBufSignalFence(cmd, fence, false);
        dkQueueSubmitCommands(queue, dkCmdBufFinishList(cmd)), dkQueueFlush(queue);
        if (!fence) begin_part();
    }
    void next_slot() {
        slot = (slot + 1) % SLOTS;
        Slot &s = slots[slot];
        if (s.busy) {
            dkFenceWait(&s.fence, -1);
            u64 sum = 0, part = 0;
            if (s.counted) for (u32 k = 0; k < 4; k++) g_counted[k] = std::exchange(s.counted[2 * k], 0);
            s.counted = nullptr;
            for (const Times *t : s.times) {
                const u64 from = std::max(t->from[1], last_end), to = t->to[1];
                if (to > from && dkTimestampToNs(to - from) < 1000000000) {  // (one in many thousands wasn't written yet)
                    sum += part = to - from, last_end = to;
                    if (const u64 shown = t->shown ? t->shown[1] : to; t == s.times.back() && shown > from) showing_ns = dkTimestampToNs(shown - from);
                }
            }
            Kind &its = kinds[s.drew];
            lasted[lasted_at++ % 4] = its.lasted[its.at % 4] = dkTimestampToNs(sum), its.last_part[its.at++ % 4] = dkTimestampToNs(part);
            ended = armNsToTicks(dkTimestampToNs(last_end)) + apart;
            gpu_ns += dkTimestampToNs(sum), size.done(dkTimestampToNs(sum), dkTimestampToNs(last_end), SLOTS);
        }
        for (const Garbage &g : s.garbage) { heap.give(g.place); if (g.desc) free_desc.push_back(g.desc); }
        for (u32 k = 0; k < SORTS; k++) spares[k].insert(spares[k].end(), s.pieces[k].begin(), s.pieces[k].end()), s.pieces[k].clear(), piece_at[k] = 0;
        for (Store::Block *b : s.blocks) b->store->leave(b);
        s.blocks.clear(), s.garbage.clear(), s.times.clear(), s.busy = s.drew = false;
        cmd = s.cmd, dkCmdBufClear(cmd), s.first = 0;
        more(nullptr, cmd, 0);
        dkCmdBufBarrier(cmd, DkBarrier_None, DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors | DkInvalidateFlags_L2Cache);
        begin_part();
    }
    void more(void *, DkCmdBuf c, size_t least) {
        const u32 n = up(std::max<u32>(least, 64 << 10), 256);
        const Data d = room(n, 256, ORDERS);
        dkCmdBufAddMemory(c, d.mem, d.at, n);
    }

    // ---- pictures
    Heap heap;
    DkImageDescriptor *descs = nullptr;
    DkSamplerDescriptor *sampler_descs = nullptr;
    std::vector<u32> free_desc;
    u32 next_desc = 1, next_sampler = 0;
    std::unordered_map<u64, u32> samplers;
    Image efb, depth, black, screens[SCREENS], yuv, plain_target;
#ifdef __SWITCH2__
    Image canvas;  // what the screen gets, its lowest line first: drako3d hands the screen its images as they are, and they're turned on the way there
#endif
    Image note[3], tile[4];                // (notes: by their corners)
    Tiles tiles{};
    u32 crop_w = 0, crop_h = 0, turns = 1, n_screens = 0;
    bool fast = false;  // the screen was asked for all the times it can have
    std::vector<Image> textures;           // by number
    std::vector<u32> texture_descs;        // theirs, 0 for one that isn't there
    std::unordered_map<u32, Image> copies;  // by address
    std::vector<Image> ready, theirs;      // what this packet brings, before it's bound
    void make_image(Image &i, u32 w, u32 h, u32 levels, DkImageFormat format, u32 flags) {
        DkImageLayoutMaker m;
        dkImageLayoutMakerDefaults(&m, dev);
        m.flags = flags, m.format = format, m.dimensions[0] = w, m.dimensions[1] = h, m.mipLevels = levels;
        DkImageLayout l;
        dkImageLayoutInitialize(&l, &m);
        i.place = heap.take(dkImageLayoutGetSize(&l), dkImageLayoutGetAlignment(&l));
        if (i.place.block < 0) i.place = {0, 0, 0};  // (a wrong picture, not a crash)
        dkImageInitialize(&i.img, &l, heap.blocks[i.place.block].mem, i.place.at);
        i.w = w, i.h = h, describe(i);
    }
    void describe(Image &i, bool opaque = false) {  // opaque: its alpha reads as 1
        if (!free_desc.empty()) i.desc = free_desc.back(), free_desc.pop_back();
        else if (next_desc < IMAGES) i.desc = next_desc++;
        if (!i.desc) return;
        DkImageView v = view(i);
        if (opaque) v.swizzle[3] = DkImageSwizzle_One;
        DkImageDescriptor d;
        dkImageDescriptorInitialize(&d, &v, false, false), memcpy(&descs[i.desc], &d, sizeof d);
    }
    // The frame buffer's memory. What a program shows is as a rule a copy of all of it, cleared after: that needn't be drawn, for the copy can be the memory
    // it's in, and the frame buffer goes on in another. (Half a millisecond of the chip's a picture, at twice the size)
    struct Frame { Image whole, rows[2]; bool lent = false, old = false; };  // rows: the first ones of it as a picture by itself, with its alpha and without
    static constexpr u32 FRAMES = 5;
    std::vector<Frame> frames;
    u32 frame = 0, deepest = 0;  // the one drawn on; and the lowest line of the console's that anything was ever drawn or cleared to
    void end(Frame &f) {
        for (const Image &i : f.rows) if (i) slots[slot].garbage.push_back({{-1, 0, 0}, i.desc});
        if (f.whole) slots[slot].garbage.push_back({f.whole.place, f.whole.desc});
        f = {};
    }
    u32 another_frame(u32 w, u32 h, bool must = false) {  // FRAMES: there's no more
        u32 k = 0;
        while (k < frames.size() && frames[k].whole) k++;
        if (k >= FRAMES && !must) return FRAMES;
        if (k == frames.size()) frames.emplace_back();
        make_image(frames[k].whole, w, h, 1, DkImageFormat_RGBA8_Unorm, DkImageFlags_UsageRender | DkImageFlags_HwCompression);
        return k;
    }
    bool lend(const Copied &c) {
#ifdef __SWITCH2__  // (never tried there)
        return false;
#endif
        if ((c.mode & 63) != 6 || c.depth || c.half || c.x || c.y || c.w != EFB_W || c.h < 400 || c.cols != c.w || c.rows != c.h || c.wide != c.w || c.tall != c.h) return false;
        if (!c.clear || !c.clear_color || !(c.clear_alpha || c.mode & 64) || drawn_at().at(EFB_W) != efb.w || g_try & 0x400) return false;  // (0x400: a test)
        Image &t = copies[c.to];
        drop(t);  // (most often it has one)
        u32 next = 0;
        while (next < frames.size() && (next == frame || !frames[next].whole || frames[next].lent || frames[next].old)) next++;
        if (next == frames.size()) {
            if ((next = another_frame(efb.w, efb.h)) == FRAMES) return false;
            if (!frames[next].whole.place.size) return end(frames[next]), false;
            static constexpr float nothing[4]{};
            forget(), targets(frames[next].whole, nullptr), scissor_box(0, 0, efb.w, efb.h), dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, nothing);
        }
        Frame &f = frames[frame];
        const u32 h = drawn_at().at(c.h);
        for (u32 k = 0; k < 2; k++) if (Image &i = f.rows[k]; i.h != h) {
            if (i) slots[slot].garbage.push_back({{-1, 0, 0}, i.desc});
            i = {};
            DkImageLayoutMaker m;
            dkImageLayoutMakerDefaults(&m, dev);
            m.flags = DkImageFlags_UsageRender | DkImageFlags_HwCompression, m.format = DkImageFormat_RGBA8_Unorm, m.dimensions[0] = efb.w, m.dimensions[1] = h;
            DkImageLayout l;  // (as the whole's: only how many rows there are is another thing)
            dkImageLayoutInitialize(&l, &m), dkImageInitialize(&i.img, &l, heap.blocks[f.whole.place.block].mem, f.whole.place.at);
            i.w = efb.w, i.h = h, describe(i, k);
        }
        t = f.rows[c.mode >> 6 & 1], t.frame = frame, t.quarters = size.now, f.lent = true;
        const Image was = std::exchange(efb, frames[next].whole);
        frame = next;
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
        if (deepest > c.h) {  // (what's below isn't cleared)
            const PassUniforms u = {{0, (float)h / was.h, 1, (float)(was.h - h) / was.h}, {6}};
            pass(efb, copier(6), 0, efb.w, efb.h - h, h), scissor_box(0, h, efb.w, efb.h - h), bind_texture(PASS_UNIT, was, sampler(NEAREST, NO_LIMIT, false));
            dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 1, put(&u, sizeof u, DK_UNIFORM_BUF_ALIGNMENT), DK_UNIFORM_BUF_ALIGNMENT);
            dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
        }
        return forget(), true;
    }
    void hold(u32 quarters) {  // a frame buffer of that size
        constexpr u32 target = DkImageFlags_UsageRender | DkImageFlags_HwCompression;
        for (Frame &f : frames) if (f.lent) f.old = true; else end(f);
        frame = another_frame(EFB_W * quarters / 4, EFB_H * quarters / 4, true), efb = frames[frame].whole;
        drop(depth), make_image(depth, EFB_W * quarters / 4, EFB_H * quarters / 4, 1, DkImageFormat_Z24X8, target);
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors | DkInvalidateFlags_Zcull);
    }
    static DkImageView view(const Image &i) { DkImageView v; return dkImageViewDefaults(&v, &i.img), v; }
    void drop(Image &i) {
        if (i.frame >= 0) {  // (it was only lent)
            Frame &f = frames[i.frame];
            f.lent = false;
            if (f.old) end(f);
        } else if (i) slots[slot].garbage.push_back({i.place, i.desc});
        i = {};
    }
    // slant: the samples of what's seen at one, 0 for a picture of ours
    struct { u64 key = ~0ull; u32 is = 0; } same_sampler[64];  // (each texture bound asks: these before the map)
    u32 sampler(u32 m0, u32 m1, bool mips, u32 slant = 0) {
        const u64 key = (u64)slant << 48 | (u64)(m1 & 0xFFFF) << 32 | (m0 & 0x7FFFFFFF) | (u64)mips << 31;
        auto &same = same_sampler[(key ^ key >> 5 ^ key >> 32) * 0x9E3779B97F4A7C15ull >> 58];
        if (same.key != key) same = {key, make_sampler(key, m0, m1, mips, slant)};
        return same.is;
    }
    u32 make_sampler(u64 key, u32 m0, u32 m1, bool mips, u32 slant) {
        auto [it, fresh] = samplers.try_emplace(key, 0);
        if (!fresh) return it->second;
        static const DkWrapMode wraps[4] = {DkWrapMode_ClampToEdge, DkWrapMode_Repeat, DkWrapMode_MirroredRepeat, DkWrapMode_ClampToEdge};
        const u32 mip = mips ? m0 >> 5 & 3 : 0;
        DkSampler s;
        dkSamplerDefaults(&s);
        s.wrapMode[0] = wraps[m0 & 3], s.wrapMode[1] = wraps[m0 >> 2 & 3];
        s.magFilter = m0 >> 4 & 1 ? DkFilter_Linear : DkFilter_Nearest, s.minFilter = m0 >> 7 & 1 ? DkFilter_Linear : DkFilter_Nearest;
        s.mipFilter = mip == 0 ? DkMipFilter_None : mip == 1 ? DkMipFilter_Nearest : DkMipFilter_Linear;
        s.lodBias = (s8)(m0 >> 9 & 255) / 32.0f, s.lodClampMin = (m1 & 255) / 16.0f, s.lodClampMax = (m1 >> 8 & 255) / 16.0f;
        s.maxAnisotropy = std::max(1u, slant);
        DkSamplerDescriptor d;
        dkSamplerDescriptorInitialize(&d, &s);
        it->second = next_sampler < SAMPLERS ? next_sampler++ : 0;
        memcpy(&sampler_descs[it->second], &d, sizeof d);
        dkCmdBufBarrier(cmd, DkBarrier_None, DkInvalidateFlags_Descriptors);
        return it->second;
    }
    static constexpr u32 NEAREST = 0, LINEAR = 0x90, NO_LIMIT = 0xFF00;  // (for `sampler`)
    void bind_texture(u32 unit, const Image &i, u32 samp) {
        dkCmdBufBindTexture(cmd, DkStage_Fragment, unit, dkMakeTextureHandle(i ? i.desc : black.desc, samp));
    }
    void resize(Image &t, u32 w, u32 h) {  // the texture a copy is in: what's new of it goes on as its last line and column
        const Part p{t.quarters};
        const u32 tw = std::max(1u, p.at(w)), th = std::max(1u, p.at(h));
        if (!t || (t.w == tw && t.h == th)) return;
        Image n;
        make_image(n, tw, th, 1, DkImageFormat_RGBA8_Unorm, DkImageFlags_UsageRender | DkImageFlags_HwCompression), n.quarters = t.quarters;
        copy_pass(n, t, sampler(NEAREST, NO_LIMIT, false), {{0, 0, (float)tw / t.w, (float)th / t.h}, {6}}, tw, th);
        drop(t), t = n;
    }
    void bind(const Bind &b) {
        const u32 more = !b.copy && b.id < larger.size() ? larger[b.id] : 0;  // (a larger one has more levels, down to the same size)
        const u32 s = sampler(b.mode0, more ? b.mode1 | 0xFF00 : b.mode1, more ? more > 1 : b.mips, slant_of(b, slanted));
        if (!b.copy) return dkCmdBufBindTexture(cmd, DkStage_Fragment, b.unit, dkMakeTextureHandle(b.id < texture_descs.size() && texture_descs[b.id] ? texture_descs[b.id] : black.desc, s));
        Image &c = copies[b.id];
        if (b.w) resize(c, b.w, b.h);
        bind_texture(b.unit, c, s);
    }
    // One level's points, or some rows of them. They're made a few rows at a time, in memory that's quick, and from there they go where the chip reads them:
    // that isn't, but for writing it all in order
    void give(const DkImageView &v, const Packet &p, const Upload &u, const u8 *from, u32 y, u32 w, u32 h) {
        static constexpr u32 FEW = 8;  // (rows of a block of any format, or of two)
        alignas(64) static thread_local u8 some[4 * 1024 * FEW];
        const Data d = room(4 * w * h, 64);
        for (u32 k = 0; k < h; k += FEW) {
            const u32 n = std::min(FEW, h - k);
            decode_texture(some, from + texture_bytes(u.format, w, k), w, n, u.format, p.raw.data() + u.tlut, u.tlut_format);
            memcpy(d.cpu + 4 * w * k, some, 4 * w * n);
        }
        const DkCopyBuf b = {d.gpu, 0, 0};
        const DkImageRect r = {0, y, 0, w, h, 1};
        dkCmdBufCopyBufferToImage(cmd, &b, &v, &r, 0);
    }
    Image upload(const Packet &p, const Upload &u) {
        Image i;
        if (u.rows) return i;  // (in its turn)
        make_image(i, u.width, u.height, u.levels, DkImageFormat_RGBA8_Unorm, u.over ? DkImageFlags_UsageRender : 0);
        const u8 *from = p.raw.data() + u.raw;
        DkImageView v = view(i);
        for (u32 l = 0; l < u.levels; l++) {
            const u32 w = std::max(1u, u.width >> l), h = std::max(1u, u.height >> l);
            v.mipLevelOffset = l, v.mipLevelCount = 1;
            give(v, p, u, from, 0, w, h);
            from += texture_bytes(u.format, w, h);
        }
        return i;
    }
    bool more_rows = false;  // (after others: what was drawn with the texture needn't be waited for again)
    void upload_rows(const Packet &p, const Upload &u, bool more) {
        if (u.id >= textures.size() || !textures[u.id]) return;
        if (!more_rows) dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
        give(view(textures[u.id]), p, u, p.raw.data() + u.raw, u.y, u.width, u.rows);
        if (more_rows = more; !more) dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image);
    }
    std::vector<u8> larger;  // the levels of those that came from a pack, 0 for the others
    Image replace(const Replaced &r) {
        using Pack = Textures::Image;
        static constexpr DkImageFormat formats[] = {DkImageFormat_RGBA8_Unorm, DkImageFormat_RGBA_BC1, DkImageFormat_RGBA_BC2, DkImageFormat_RGBA_BC3, DkImageFormat_RGBA_BC7_Unorm};
        const Pack &o = *r.image;
        Image i;
        make_image(i, o.w, o.h, o.at.size(), formats[o.kind], 0);
        DkImageView v = view(i);
        for (u32 l = 0; l < o.at.size(); l++) {
            const u32 w = std::max(1u, o.w >> l), h = std::max(1u, o.h >> l), n = Pack::size_of(o.kind, w, h);
            const Data d = room(n, 64);
            memcpy(d.cpu, &o.bytes[o.at[l]], n);
            v.mipLevelOffset = l, v.mipLevelCount = 1;
            const DkCopyBuf b = {d.gpu, 0, 0};
            const DkImageRect rect = {0, 0, 0, w, h, 1};
            dkCmdBufCopyBufferToImage(cmd, &b, &v, &rect, 0);
        }
        return i;
    }
    void fill(const DkImageView &v, const u8 *from, u32 stride, u32 w, u32 h) {
        const Data d = room(4 * w * h, 64);
        for (u32 y = 0; y < h; y++) memcpy(d.cpu + 4 * w * y, from + stride * y, 4 * w);
        const DkCopyBuf b = {d.gpu, 0, 0};
        const DkImageRect r = {0, 0, 0, w, h, 1};
        dkCmdBufCopyBufferToImage(cmd, &b, &v, &r, 0);
    }

    // ---- programs: by their text's hash, on the card and in the chip's memory
    struct Shader { DkShader s; bool ok; };
    std::unordered_map<u64, Shader> shaders[2];                  // fragment, vertex
    std::unordered_map<u64, std::vector<u8>> known;              // from the card
    struct Program { const Shader *v = nullptr, *f = nullptr; };
    struct KeyHash {  // (four words at a time: a packet has dozens of them, of up to 384 bytes)
        size_t operator()(const ShaderKey &k) const {
            u64 a = 14695981039346656037ull ^ k.n, b = 0x9E3779B97F4A7C15ull;
            u32 j = 0;
            for (u64 x[2]; j + 4 <= k.n; j += 4) memcpy(x, k.v + j, 16), a = (a ^ x[0]) * 1099511628211ull, a ^= a >> 29, b = (b ^ x[1]) * 0xC2B2AE3D27D4EB4Full, b ^= b >> 31;
            for (; j < k.n; j++) a = (a ^ k.v[j]) * 1099511628211ull;
            a = (a ^ b) * 0x9E3779B97F4A7C15ull;
            return a ^ a >> 32;
        }
    };
    std::unordered_map<ShaderKey, Program, KeyHash> made;
    std::vector<const Program *> found;  // the packet's keys': null, not made yet
    const Program *program[2]{};
    DkMemBlock code = nullptr;
    u32 code_at = 0, compiled = 0;
    u64 compiling = 0;
    FILE *keys = nullptr, *pack = nullptr;
    Makers makers;
    u64 not_waited = 0;
    bool first = true;
    // What's new for the card goes there some seconds later, all at once and on another thread: while it writes, nobody reads the disc's image
    std::vector<u8> new_keys, new_parts;
    u64 new_since = 0, writing = 0;
    Worker writer;
    static void add(std::vector<u8> &to, const void *p, size_t n) { to.insert(to.end(), (const u8 *)p, (const u8 *)p + n); }
    void keep(u64 id, const std::vector<u8> &d) {
        if (!pack) return;
        const u32 n = d.size();
        const u64 sum = fnv(d.data(), n);
        if (!new_since) new_since = ticks_now();
        add(new_parts, &id, 8), add(new_parts, &sum, 8), add(new_parts, &n, 4), add(new_parts, d.data(), n);
    }
    void write_new(bool all) {
        if (!new_since || (!all && ticks_now() - new_since < 5 * armGetSystemTickFreq())) return;
        new_since = 0;
        writer.post([this, k = std::exchange(new_keys, {}), d = std::exchange(new_parts, {})] {
            if (pack && !d.empty()) fwrite(d.data(), 1, d.size(), pack), fflush(pack);  // (first: a key whose parts aren't there is only made again)
            if (keys && !k.empty()) fwrite(k.data(), 1, k.size(), keys), fflush(keys);
        });
        if (std::exchange(new_names, false)) writer.post([to = names_file, l = std::vector<Named>(named.begin(), named.end())] {
            if (FILE *f = open_file(to.c_str(), "wb")) {
                const u64 head[2] = {names_by(), fnv(l.data(), sizeof(Named) * l.size())};
                fwrite(head, 8, 2, f), fwrite(l.data(), sizeof(Named), l.size(), f), fclose(f);
            }
        });
    }
    static u64 id_of(bool vertex, const std::string &text) { return fnv(text.data(), text.size(), vertex ? 1 : 2); }
    static std::string text_of(bool vertex, const ShaderKey &k) { return k_head + (vertex ? vertex_shader(k) : fragment_shader(k)); }
    // What a key's two texts are called. To write them only to know it takes half a thousandth of a second, and there are games with thousands: they're kept from
    // one time to the next, for as long as this program writes them alike
    struct Named { u64 key; u64 of[2]; };
    struct NamedHash { size_t operator()(const Named &n) const { return n.key; } };
    struct NamedSame { bool operator()(const Named &a, const Named &b) const { return a.key == b.key; } };
    std::unordered_set<Named, NamedHash, NamedSame> named;
    std::string names_file;
    bool new_names = false;
    static u64 names_by() { return fnv(k_build, strlen(k_build), fnv(k_head, strlen(k_head))); }
    const Named &name_of(const ShaderKey &k) {
        const auto [it, fresh] = named.insert({ShaderKeyHash()(k), {0, 0}});
        if (fresh) for (const bool vertex : {true, false}) const_cast<Named &>(*it).of[vertex] = id_of(vertex, text_of(vertex, k));  // (not what it's found by)
        return *it;
    }
    void read_names() {
        FILE *f = open_file(names_file.c_str(), "rb");
        if (!f) return;
        u64 head[2] = {};
        std::vector<Named> l;
        fseek(f, 0, SEEK_END), l.resize(std::max(ftell(f) - 16, 0l) / sizeof(Named)), fseek(f, 0, SEEK_SET);
        if (fread(head, 8, 2, f) == 2 && head[0] == names_by() && fread(l.data(), sizeof(Named), l.size(), f) == l.size() && fnv(l.data(), sizeof(Named) * l.size()) == head[1])
            named.insert(l.begin(), l.end());
        fclose(f);
    }
    // The parts of those that are new. Made before they're asked for one by one, or, if the picture isn't to wait, some pictures later
    std::unordered_map<u64, u32> asked;  // parts in the works
    bool has(bool vertex, u64 id) const { return shaders[vertex].contains(id) || known.contains(id); }
    void take_made() {
        for (const auto &p : makers.take()) {
            asked.erase(p->id);
            if (!p->code.empty()) keep(p->id, p->code), known[p->id] = std::move(p->code);
            else failed.insert(p->id);  // (the slow way: `compile`)
        }
    }
    void prepare(const std::vector<ShaderKey> &list, bool now) {
        take_made(), found.clear();
        u32 n = 0;
        for (const ShaderKey &k : list) if (const auto it = made.find(k); found.push_back(it == made.end() ? nullptr : &it->second), it == made.end()) for (const bool vertex : {true, false}) {
            const u64 id = name_of(k).of[vertex];
            if (has(vertex, id) || failed.contains(id)) continue;
            n++;
            if (asked.try_emplace(id, 0).second) makers.post(vertex, id, text_of(vertex, k)), compiled++;
        }
        if (!n || !now) return;
        const u64 t0 = ticks_now();
        makers.hurry(), take_made(), compiling += ticks_now() - t0;
    }
    std::unordered_set<u64> failed;
    bool ready_made(const ShaderKey &k) {
        for (const bool vertex : {true, false}) if (const u64 id = name_of(k).of[vertex]; !has(vertex, id) && !failed.contains(id)) return false;
        return true;
    }
    bool compile(bool vertex, const std::string &text, std::vector<u8> &out) {
        if (!Makers::HERE) return makers.one(vertex, text, out);
        std::vector<u8> d;  // (until two in a row are the same)
        for (u32 tries = 0; tries < 6 && Makers::compile(vertex, text, d); tries++) {
            const bool same = tries && d == out;
            out.swap(d);
            if (same) return true;
            if (tries > 1) LOG("[dk] a program came out in two ways\n");
        }
        return false;
    }
    const Shader *shader(bool vertex, const std::string &body) {
        const std::string text = k_head + body;
        return shader(vertex, id_of(vertex, text), [&] { return text; });
    }
    template <class T> const Shader *shader(bool vertex, u64 id, T written) {
        auto [it, fresh] = shaders[vertex].try_emplace(id);
        Shader &s = it->second;
        if (!fresh) return &s;
        std::vector<u8> d;
        if (const auto k = known.find(id); k != known.end()) d = std::move(k->second), known.erase(k);
        else {
            const u64 t0 = ticks_now();
            const std::string text = written();
            const bool good = compile(vertex, text, d);
            compiling += ticks_now() - t0, compiled++;
            if (!good) return LOG("[dk] a program can't be made:\n%s\n", text.c_str()), &s;
            keep(id, d);
        }
        u32 control, size;
        memcpy(&control, d.data() + 8, 4), memcpy(&size, d.data() + 12, 4);
        constexpr u32 CODE = 16 << 20;
        if (!code || code_at + size + DK_SHADER_CODE_UNUSABLE_SIZE > CODE) code = block(CODE, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code), code_at = 0;
        if (!code || control + size > d.size()) return &s;
        memcpy((u8 *)dkMemBlockGetCpuAddr(code) + code_at, d.data() + control, size);
        DkShaderMaker m;
        dkShaderMakerDefaults(&m, code, code_at), m.control = d.data();
        dkShaderInitialize(&s.s, &m), s.ok = dkShaderIsValid(&s.s);
        code_at += up(size, DK_SHADER_CODE_ALIGNMENT);
        dkCmdBufBarrier(cmd, DkBarrier_None, DkInvalidateFlags_Shader);
        return &s;
    }
    const Program *make_program(const ShaderKey &k) {
        auto [it, fresh] = made.try_emplace(k);
        if (!fresh) return &it->second;
        const Named &n = name_of(k);
        it->second = {shader(true, n.of[1], [&] { return text_of(true, k); }), shader(false, n.of[0], [&] { return text_of(false, k); })}, programs++;
        return &it->second;
    }
    const Program *program_for(const ShaderKey &k) {  // null: it isn't made yet
        if (const auto it = made.find(k); it != made.end()) return &it->second;
        if (!ready_made(k)) return nullptr;
        if (keys) add(new_keys, &k.n, 4), add(new_keys, k.v, 4 * k.n), new_since = new_since ? new_since : ticks_now();
        return make_program(k);
    }
    ShaderKey want[2];  // the last draw's
    Passing passing;
    bool waits = true;       // what's being painted needs its programs now
    void remember(const std::string &path) {
        const std::string file = path.substr(0, path.rfind('/')) + (SORTS > 1 ? "/shaders2.bin" : "/shaders.bin");
        const u64 ours = fnv(uam_id(), strlen(uam_id()));
        u64 head = 0;
        long good = 0;
        if (FILE *f = open_file(file.c_str(), "rb")) {
            u64 id, sum;
            u32 n;
            if (fread(&head, 8, 1, f) == 1 && head == ours) {
                good = 8;
                while (fread(&id, 8, 1, f) == 1 && fread(&sum, 8, 1, f) == 1 && fread(&n, 4, 1, f) == 1 && n >= 24 && n < 1 << 20) {
                    std::vector<u8> d(n);
                    if (fread(d.data(), 1, n, f) != n || fnv(d.data(), n) != sum) break;
                    known[id] = std::move(d), good += 20 + n;
                }
            }
            fclose(f);
        }
        if (good) pack = fopen(file.c_str(), "r+b");
        if (pack) ftruncate(fileno(pack), good), fseek(pack, good, SEEK_SET);  // (an end cut short goes)
        else if ((pack = fopen(file.c_str(), "wb"))) fwrite(&ours, 8, 1, pack), fflush(pack);
        const u64 t0 = ticks_now();
        const size_t had = known.size();
        std::vector<ShaderKey> list = read_keys(path, keys);
        const u64 t1 = ticks_now();
        names_file = path.substr(0, path.rfind('/')) + (SORTS > 1 ? "/names2.bin" : "/names.bin"), read_names();
        const size_t names = named.size();
        auto packets = std::exchange(found, {});
        prepare(list, true), found.swap(packets);
        const u64 t2 = ticks_now();
        for (const ShaderKey &k : list) make_program(k);
        if (named.size() != names) new_names = true, new_since = new_since ? new_since : ticks_now();
        const auto ms = [](u64 t) { return (u32)(armTicksToNs(t) / 1000000); };
        LOG("[dk] %zu programs from other times, %zu parts on the card, %zu names; %u made now, in %u ms; %u ms to read them, %u to know them, %u for the chip\n", list.size(), had, names, compiled, ms(compiling), ms(t1 - t0), ms(t2 - t1),
            ms(ticks_now() - t2));
    }

    // ---- drawing
    enum { S_SCISSOR, S_CULL, S_DEPTH, S_RANGE, S_BLEND, S_MASK, S_PROGRAM, S_LAYOUT, S_UNIFORMS, S_THICK, STATES };
    bool off_a_bit = false;
    u64 told[STATES];
    bool drawing = false;
    template <class F> void tell_once(u32 what, u64 v, F f) { if (told[what] != v) told[what] = v, f(); }
    void forget() { for (u64 &x : told) x = ~0ull; drawing = false; }
    void scissor_box(u32 x, u32 y, u32 w, u32 h) { const DkScissor s = {x, y, w, h}; dkCmdBufSetScissors(cmd, 0, &s, 1); }
    Part drawn_at() const { return {size.now}; }
    void part_box(u32 x0, u32 y0, u32 x1, u32 y1) {  // of the frame buffer, in the console's pixels
        const Part p = drawn_at();
        scissor_box(p.at(x0), p.at(y0), p.to(x1) - p.at(x0), p.to(y1) - p.at(y0));
    }
    void viewport(float x, float w, float h, float near, float far, float y = 0) { const DkViewport v = {x, y, w, h, near, far}; dkCmdBufSetViewports(cmd, 0, &v, 1); }
    // The draws' uniforms: one buffer, changed on the way from draw to draw
    static constexpr u32 CONSTANTS = (sizeof(Uniforms) + DK_UNIFORM_BUF_ALIGNMENT - 1) & ~(DK_UNIFORM_BUF_ALIGNMENT - 1);
    DkGpuAddr constants = 0;
    Uniforms told_uniforms;                     // the last that were told whole, and which of their rows were told again since
    u64 told_again[sizeof(Uniforms) / 16 / 64 + 1]{};
    void change(u32 at, u32 n, const void *p) {
        dkCmdBufPushConstants(cmd, constants, CONSTANTS, at, n, p);
        for (u32 r = at / 16, end = (at + n + 15) / 16; r < end;) {
            const u32 k = r % 64, rows = std::min(64 - k, end - r);
            told_again[r / 64] |= ~0ull >> (64 - rows) << k, r += rows;
        }
    }
    void uniforms(const Uniforms &u) {
        if (constants) {
            for (u32 w = 0; w < std::size(told_again); w++) for (u64 left = std::exchange(told_again[w], 0); left; left &= left - 1) {  // (what those are now isn't known)
                u64 row[2];
                const u32 at = 16 * (64 * w + std::countr_zero(left));
                memcpy(row, (const u8 *)&u + at, 16), row[0] = ~row[0], memcpy((u8 *)&told_uniforms + at, row, 16);
            }
            Changes::differ(u, told_uniforms, 0, sizeof u, [&](u32 at, u32 n) { dkCmdBufPushConstants(cmd, constants, CONSTANTS, at, n, (const u8 *)&u + at); });
            told_uniforms = u;
            return;
        }
        constants = dkMemBlockGetGpuAddr(block(CONSTANTS, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached));
        change(0, sizeof u, &u), told_uniforms = u, memset(told_again, 0, sizeof told_again);
    }
    void masks(u32 m) { const DkColorWriteState s = {m}; dkCmdBufBindColorWriteState(cmd, &s); }
    void cull(DkFace f, bool nearer = false) { DkRasterizerState s; dkRasterizerStateDefaults(&s), s.cullMode = f, s.depthClampEnable = nearer, dkCmdBufBindRasterizerState(cmd, &s); }
    void depth_state(bool test, u32 func, bool write) {
        DkDepthStencilState s;
        dkDepthStencilStateDefaults(&s);
        s.depthTestEnable = test, s.depthWriteEnable = test && write, s.depthCompareOp = (DkCompareOp)(DkCompareOp_Never + func);
        dkCmdBufBindDepthStencilState(cmd, &s);
    }
    void color_state(bool blend, DkLogicOp op = DkLogicOp_Copy) {
        DkColorState s;
        dkColorStateDefaults(&s);
        s.blendEnableMask = blend, s.logicOp = op;
        dkCmdBufBindColorState(cmd, &s);
    }
    void scissor(u32 tl, u32 br, u32 off) {
        const int ox = (int)(off & 0x3FF) * 2, oy = (int)(off >> 10 & 0x3FF) * 2;
        int x0 = (int)(tl >> 12 & 0x7FF) - ox, y0 = (int)(tl & 0x7FF) - oy, x1 = (int)(br >> 12 & 0x7FF) - ox + 1, y1 = (int)(br & 0x7FF) - oy + 1;
        x0 = std::clamp(x0, 0, (int)EFB_W), y0 = std::clamp(y0, 0, (int)EFB_H), x1 = std::clamp(x1, x0, (int)EFB_W), y1 = std::clamp(y1, y0, (int)EFB_H);
        deepest = std::max(deepest, (u32)y1);
        tell_once(S_SCISSOR, (u64)x0 << 48 | (u64)y0 << 32 | x1 << 16 | y1, [&] { part_box(x0, y0, x1, y1); });
    }
    void blending(u32 blend, bool kept, bool alpha_as_is) {
        if (!(blend & 1 || blend >> 11 & 1)) return color_state(false, blend >> 1 & 1 ? (DkLogicOp)(blend >> 12 & 15) : DkLogicOp_Copy);  // (deko3d counts them as the console)
        using F = DkBlendFactor;
        static const F src[8] = {DkBlendFactor_Zero, DkBlendFactor_One, DkBlendFactor_DstColor, DkBlendFactor_InvDstColor, DkBlendFactor_SrcAlpha, DkBlendFactor_InvSrcAlpha, DkBlendFactor_DstAlpha, DkBlendFactor_InvDstAlpha};
        static const F dst[8] = {DkBlendFactor_Zero, DkBlendFactor_One, DkBlendFactor_SrcColor, DkBlendFactor_InvSrcColor, DkBlendFactor_SrcAlpha, DkBlendFactor_InvSrcAlpha, DkBlendFactor_DstAlpha, DkBlendFactor_InvDstAlpha};
        DkBlendState s;
        dkBlendStateDefaults(&s);
        if (blend >> 11 & 1) dkBlendStateSetOps(&s, DkBlendOp_RevSub, alpha_as_is ? DkBlendOp_Add : DkBlendOp_RevSub), dkBlendStateSetFactors(&s, DkBlendFactor_One, DkBlendFactor_One, DkBlendFactor_One, alpha_as_is ? DkBlendFactor_Zero : DkBlendFactor_One);
        else {
            // (a frame buffer without alpha reads as if it were 1)
            const auto rgb = [&](F f) { return kept ? f : f == DkBlendFactor_DstAlpha ? DkBlendFactor_One : f == DkBlendFactor_InvDstAlpha ? DkBlendFactor_Zero : f; };
            const auto alpha = [&](F f) { return f == DkBlendFactor_SrcColor ? DkBlendFactor_SrcAlpha : f == DkBlendFactor_InvSrcColor ? DkBlendFactor_InvSrcAlpha : f == DkBlendFactor_DstColor ? DkBlendFactor_DstAlpha : f == DkBlendFactor_InvDstColor ? DkBlendFactor_InvDstAlpha : f; };
            const F a = rgb(src[blend >> 8 & 7]), b = rgb(dst[blend >> 5 & 7]);
            dkBlendStateSetFactors(&s, a, b, alpha_as_is ? DkBlendFactor_One : alpha(a), alpha_as_is ? DkBlendFactor_Zero : alpha(b));
        }
        dkCmdBufBindBlendStates(cmd, 0, &s, 1), color_state(true);
    }
    struct Attributes { u32 mask = ~0u; DkVtxAttribState a[17]; u32 size; } formats[64];  // (each made once)
    void bind_layout(u32 mask) {
        Attributes &f = formats[mask * 0x9E3779B9u >> 26];
        if (f.mask != mask) make_layout(f, mask);
        dkCmdBufBindVtxAttribState(cmd, f.a, 17);
        const DkVtxBufferState b = {f.size, 0};
        dkCmdBufBindVtxBufferState(cmd, &b, 1);
    }
    static void make_layout(Attributes &f, u32 mask) {
        const Layout l = layout_of(mask);
        DkVtxAttribState (&a)[17] = f.a;
        f.mask = mask, f.size = l.size;
        for (auto &x : a) x = {}, x.isFixed = 1, x.size = DkVtxAttribSize_1x32, x.type = DkVtxAttribType_Float;
        auto set = [&](u32 loc, u32 at, DkVtxAttribSize size, DkVtxAttribType type) { a[loc] = {}, a[loc].offset = at, a[loc].size = size, a[loc].type = type; };
        set(0, l.at[0], DkVtxAttribSize_3x32, DkVtxAttribType_Float);
        if (l.mask & V_MTX) for (u32 k = 0; k < 3; k++) set(1 + k, l.at[1] + 4 * k, DkVtxAttribSize_4x8, DkVtxAttribType_Uint);
        if (l.mask & V_NRM) set(4, l.at[2], DkVtxAttribSize_3x32, DkVtxAttribType_Float);
        if (l.mask & V_NBT) for (u32 k = 0; k < 2; k++) set(5 + k, l.at[3] + 12 * k, DkVtxAttribSize_3x32, DkVtxAttribType_Float);
        for (u32 c = 0; c < 2; c++) if (l.mask & V_COL0 << c) set(7 + c, l.at[4 + c], DkVtxAttribSize_4x8, DkVtxAttribType_Unorm);
        for (u32 t = 0; t < 8; t++) if (l.mask & V_TEX0 << t) set(9 + t, l.at[6 + t], DkVtxAttribSize_2x32, DkVtxAttribType_Float);
    }
    bool use(const Program *p) {
        if (!p || !p->v->ok || !p->f->ok) return false;
        tell_once(S_PROGRAM, (u64)p, [&] {
            const DkShader *s[2] = {&p->v->s, &p->f->s};
            dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, s, 2);
        });
        return true;
    }
    void targets(const Image &color, const Image *z) {
        const DkImageView c = view(color), d = z ? view(*z) : DkImageView{};
        dkCmdBufBindRenderTarget(cmd, &c, z ? &d : nullptr);
    }
    void draw(const Packet &p, const Draw &d) {
        const auto state = [&] {
            for (u32 k = 0; k < 2; k++) if (d.key[k] >= 0) {
                const Program *&it = found[d.key[k]];
                if (!it) it = program_for(want[k] = p.keys[d.key[k]]);
                program[k] = it;
            }
            if (d.uniforms < 0) return;
            if (!p.uniforms.empty()) uniforms(p.uniforms[d.uniforms]);
            else p.changes.each(d.uniforms, [&](u32 at, u32 n, const u8 *x) { n == sizeof(Uniforms) ? uniforms(*(const Uniforms *)x) : change(at, n, x); });
        };
        if (!d.ib_count) return state();
        slots[slot].drew = true;
        if (++drawn > 400) submit();
        if (!drawing) drawing = true, targets(efb, &depth);
        scissor(d.scissor[0], d.scissor[1], d.scissor[2]);
        const u32 z = d.z, blend = d.blend, culled = d.mode ? 0 : d.gen >> 14 & 3;
        const bool nearer = d.gen >> 30 & 1;  // (what's before the nearest plane is seen: paint.h)
        tell_once(S_CULL, culled | nearer << 2, [&] { cull(culled == 0 ? DkFace_None : culled == 1 ? DkFace_Back : DkFace_Front, nearer); });
        const float scale = drawn_at().quarters / 4.0f, off = d.mode ? LINES_UP * scale : 0;
        if (d.mode) tell_once(S_THICK, d.mode << 8 | d.thick, [&] {
            const float thick = std::max(1.0f, d.thick * scale / 6);
            d.mode == 1 ? dkCmdBufSetLineWidth(cmd, thick) : dkCmdBufSetPointSize(cmd, thick);
        });
        if ((d.mode != 0) != off_a_bit) off_a_bit = d.mode != 0, told[S_RANGE] = ~0ull;
        tell_once(S_RANGE, (u64)d.range[0] << 32 | d.range[1], [&] {
            const float far_z = std::bit_cast<float>(d.range[0]) / 16777216.0f, range = std::bit_cast<float>(d.range[1]) / 16777216.0f;
            viewport(-off, drawn_at().at(EFB_W), drawn_at().at(EFB_H), std::clamp(far_z - range, 0.0f, 1.0f), std::clamp(far_z, 0.0f, 1.0f), off);
        });
        tell_once(S_DEPTH, z & 1 ? z & 0x1F : 0, [&] { depth_state(z & 1, z >> 1 & 7, z >> 4 & 1); });
        const bool kept = (d.pixel & 7) == 1, alpha = kept && blend >> 4 & 1, color = blend >> 3 & 1;
        tell_once(S_BLEND, (blend & 0xFFE3) | kept << 16 | d.at_once << 17, [&] { blending(blend, kept, d.at_once); });
        state();
        tell_once(S_UNIFORMS, 1, [&] { for (const DkStage s : {DkStage_Vertex, DkStage_Fragment}) dkCmdBufBindUniformBuffer(cmd, s, 0, constants, CONSTANTS); });
        tell_once(S_LAYOUT, d.mask, [&] { bind_layout(d.mask); });
        // (each draw's vertexes are bound where they start: a base for the indexes would stay for the draws after it, by a fault of deko3d's)
        const DkBufExtents v = {place_of(p.rows_of(d), d.vb & ~Packet::OTHERS, d.vb_size), d.vb_size};
        dkCmdBufBindVtxBuffers(cmd, 0, &v, 1);
        dkCmdBufBindIdxBuffer(cmd, DkIdxFormat_Uint16, place_of(p.ib, d.ib, d.ib_count));
        static const DkPrimitive modes[3] = {DkPrimitive_Triangles, DkPrimitive_Lines, DkPrimitive_Points};
        const auto go = [&] { dkCmdBufDrawIndexed(cmd, modes[d.mode], d.ib_count, 1, 0, 0, 0); };
        // A constant alpha is written instead of the program's own, which the blending still uses: that takes a second pass for the alpha
        const bool own = alpha && !d.constant;
        tell_once(S_MASK, color | own << 1, [&] { masks((color ? DkColorMask_RGB : 0) | (own ? DkColorMask_A : 0)); });
        if (g_try & 4) return;
        if (g_try & 2) scissor_box(0, 0, 1, 1), told[S_SCISSOR] = ~0ull;
        if (g_try & 8) masks(0), told[S_MASK] = ~0ull;
        if (use(program[0])) go();
        else missing++;
        if (d.constant) {
            masks(DkColorMask_A), color_state(false);
            if (z & 1) depth_state(true, z >> 4 & 1 ? 2 : z >> 1 & 7, false);
            if (use(program[1])) go();
            told[S_MASK] = told[S_BLEND] = told[S_DEPTH] = ~0ull;
        }
    }

    // ---- the frame buffer's copies, and what's shown
    Program copy_program{}, show_program{}, show_copy{}, mean_copy{}, yuv_program{}, over_program{}, tile_program{};
    bool note_whole = false;
    struct PassUniforms { float rect[4]; s32 mode[4]; };
    void pass(const Image &to, const Program &p, float x, float w, float h, float y = 0) {  // the whole of `to`, its state set here
        forget();
        targets(to, nullptr), viewport(x, w, h, 0, 1, y), scissor_box(0, 0, to.w, to.h);
        cull(DkFace_None), depth_state(false, 7, false), color_state(false), masks(DkColorMask_RGBA);
        dkCmdBufBindVtxAttribState(cmd, nullptr, 0), dkCmdBufBindVtxBufferState(cmd, nullptr, 0);
        use(&p);
    }
    void copy_pass(const Image &to, const Image &from, u32 samp, const PassUniforms &u, u32 w, u32 h) {  // (to its first w by h)
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
        pass(to, copier(u.mode[0]), 0, w, h), scissor_box(0, 0, std::min(w, to.w), std::min(h, to.h));
        bind_texture(PASS_UNIT, from, samp);
        dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 1, put(&u, sizeof u, DK_UNIFORM_BUF_ALIGNMENT), DK_UNIFORM_BUF_ALIGNMENT);
        dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
    }
    // One that does any copy asks thirteen things of every point, and four copies a field took as long as all that was drawn: each mode has its own, and
    // the first is only for while that is made
    static std::string copy_text(const std::string &mode) {
        return "layout(binding = 8) uniform sampler2D map;\nlayout(std140, binding = 1) uniform P { vec4 rect; ivec4 modes; };\n#define mode " + mode +
               "\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\n" + k_copy_text;
    }
    std::unordered_map<s32, Program> copiers;
    const Program &copier(s32 mode) {
        if (const auto it = copiers.find(mode); it != copiers.end()) return it->second;
        const std::string text = copy_text(std::to_string(mode));
        const u64 id = id_of(false, k_head + text);
        if (!waits && !has(false, id) && !failed.contains(id)) {
            if (asked.try_emplace(id, 0).second) makers.post(false, id, k_head + text), compiled++;
            return copy_program;
        }
        const Shader *f = shader(false, text);
        return copiers[mode] = {copy_program.v, f->ok ? f : copy_program.f};
    }
    static constexpr u32 PASS_UNIT = 8;  // (the console's have the first eight)
    void copy(const Copied &c) {
        const bool lent = !c.kept && lend(c);
        if (!c.kept && !lent) copy_out(c);
        if (c.clear) clear(c, lent), deepest = std::max(deepest, c.y + c.h);
    }
    void copy_out(const Copied &c) {
        Image &t = copies[c.to];
        const Part as{c.from_itself ? 4 : size.now};
        const u32 w = std::max(1u, as.at(c.cols)), h = std::max(1u, as.at(c.rows)), tw = std::max(1u, as.at(c.wide)), th = std::max(1u, as.at(c.tall));
        if (t.frame >= 0 || t.w != tw || t.h != th) {  // (a lent one may be without its alpha)
            drop(t), make_image(t, tw, th, 1, DkImageFormat_RGBA8_Unorm, DkImageFlags_UsageRender | DkImageFlags_HwCompression);
            static constexpr float nothing[4]{};
            if (tw > w || th > h) forget(), targets(t, nullptr), scissor_box(0, 0, tw, th), dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, nothing);
        }
        t.quarters = as.quarters;
        const float px = size.now / 4.0f / efb.w, py = size.now / 4.0f / efb.h;
        const PassUniforms u = {{c.x * px, c.y * py, c.w * px, c.h * py}, {(s32)c.mode}};
        copy_pass(t, c.depth ? depth : efb, sampler(c.half && !c.depth ? 0x80 : NEAREST, NO_LIMIT, false), u, w, h);
    }
    void inlay(const Inlay &p) {
        const auto from = copies.find(p.from);
        if (p.id >= textures.size() || !textures[p.id] || from == copies.end() || !from->second) return;
        const PassUniforms u = {{0, 0, p.across, p.down}, {6}};
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
        pass(textures[p.id], copier(6), p.x, p.w, p.h, p.y), scissor_box(p.x, p.y, p.w, p.h), bind_texture(PASS_UNIT, from->second, sampler(LINEAR, NO_LIMIT, false));
        dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 1, put(&u, sizeof u, DK_UNIFORM_BUF_ALIGNMENT), DK_UNIFORM_BUF_ALIGNMENT);
        dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
    }
    void goes_on(const Copied &c) {  // the picture that was just copied, in the frame buffer again and at its size of now
        static constexpr float nothing[4]{};
        forget(), targets(efb, nullptr), part_box(0, 0, EFB_W, EFB_H), dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, nothing);
        const Image &t = copies[c.to];
        if (!t) return;
        const Part p = drawn_at();
        const u32 x = p.at(c.x), y = p.at(c.y), w = p.at(c.w), h = p.at(c.h);
        const PassUniforms u = {{0, 0, 1, 1}, {6}};
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
        pass(efb, copier(6), x, w, h, y), scissor_box(x, y, w, h), bind_texture(PASS_UNIT, t, sampler(0x80, NO_LIMIT, false));
        dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 1, put(&u, sizeof u, DK_UNIFORM_BUF_ALIGNMENT), DK_UNIFORM_BUF_ALIGNMENT);
        dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
        forget();
    }
    void clear(const Copied &c, bool lent) {
        bool another = all_clear(c);
        if (another) {
            const u32 q = size.top;
            const bool larger = EFB_W * q / 4 > efb.w;
            if (larger) hold(q);
            another = size.cleared() || larger;
            if (another && !c.clear_color) goes_on(c);
        }
        targets(efb, &depth);
        if (another) part_box(0, 0, EFB_W, EFB_H);
        else part_box(c.x, c.y, c.x + c.w, c.y + c.h);
        dkCmdBufClearColor(cmd, 0, (c.clear_color ? DkColorMask_RGB : 0) | (c.clear_alpha || lent ? DkColorMask_A : 0), c.color);
        if (c.clear_depth) depth_state(true, 7, true), dkCmdBufClearDepthStencil(cmd, true, c.z, 0, 0);
    }
    Data read_out(const Image &from, u32 w, u32 h, const PassUniforms &u) {  // (through a picture that isn't compressed: the copier doesn't undo that)
        if (plain_target.w != w || plain_target.h != h) drop(plain_target), make_image(plain_target, w, h, 1, DkImageFormat_RGBA8_Unorm, DkImageFlags_UsageRender);
        copy_pass(plain_target, from, sampler(NEAREST, NO_LIMIT, false), u, w, h);
        const Data d = room(4 * w * h, 64);
        const DkImageView v = view(plain_target);
        const DkImageRect r = {0, 0, 0, w, h, 1};
        const DkCopyBuf b = {d.gpu, 0, 0};
        dkCmdBufCopyImageToBuffer(cmd, &v, &r, &b, 0);
        return d;
    }
    Data read_back(const Image &from, u32 w, u32 h, const PassUniforms &u) {
        const Data d = read_out(from, w, h, u);
        return submit(), dkQueueWaitIdle(queue), d;
    }
    std::vector<std::pair<const Look *, Data>> looks;  // those that come one after another are waited for once
    // Tiles of the frame buffer, each to its place in one picture, a point of that for each of the console's; and the rows they're in to memory, where they
    // stay. A point of the console's is drawn as `quarters` fourths of one here, and the first of them is what it's read from: at a whole number of
    // them its middle is asked for, and otherwise a place an eighth of a point inside it, which every such fraction leaves in the same point
    Image peeked_image{};
    DkMemBlock peeked_mem = nullptr;
    bool tried = false;
    DkFence peeked_fence[2]{};
    void peeks_done(u32 to) override { dkFenceWait(&peeked_fence[to], 200000000); }
    void peek(const Peek *all, const Peeks &these) {
        constexpr u32 SIZE = 4 * PEEK_W * PEEK_H;
        if (!peeked_mem && !std::exchange(tried, true) && (peeked_mem = try_block(2 * SIZE, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached))) {
            make_image(peeked_image, PEEK_W, PEEK_H, 1, DkImageFormat_RGBA8_Unorm, DkImageFlags_UsageRender);
            for (u32 k = 0; k < 2; k++) peeked[k] = (const u8 *)dkMemBlockGetCpuAddr(peeked_mem) + k * SIZE;
        }
        if (!peeked_mem) return;
        const u32 n = these.n;
        const float q = drawn_at().quarters / 4.0f, in = drawn_at().quarters % 4 ? 0.125f : 0.5f;
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
        u32 low = PEEK_MOST, high = 0;
        for (u32 z = 0; z < 2; z++) {  // (each has its program)
            bool first = true;
            for (u32 k = 0; k < n; k++) if (const Peek &t = all[k]; t.depth == (z != 0) && t.slot < PEEK_MOST) {
                if (first) pass(peeked_image, copier(z ? 32 | 6 : 6), 0, PEEK_TILE, PEEK_TILE), bind_texture(PASS_UNIT, z ? depth : efb, sampler(NEAREST, NO_LIMIT, false)), first = false;
                const u32 x = t.slot % PEEK_ACROSS * PEEK_TILE, y = t.slot / PEEK_ACROSS * PEEK_TILE;
                const PassUniforms u = {{(t.x * q + in - q / 2) / efb.w, (t.y * q + in - q / 2) / efb.h, t.w * q / efb.w, t.h * q / efb.h}, {z ? 32 | 6 : 6}};
                viewport(x, t.w, t.h, 0, 1, y), scissor_box(x, y, t.w, t.h);
                dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 1, put(&u, sizeof u, DK_UNIFORM_BUF_ALIGNMENT), DK_UNIFORM_BUF_ALIGNMENT);
                dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
                low = std::min(low, t.slot / PEEK_ACROSS), high = std::max(high, t.slot / PEEK_ACROSS + 1);
            }
        }
        if (low < high) {
            dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
            const DkImageView v = view(peeked_image);
            const DkImageRect r = {0, low * PEEK_TILE, 0, PEEK_W, (high - low) * PEEK_TILE, 1};
            const DkCopyBuf b = {dkMemBlockGetGpuAddr(peeked_mem) + these.to * SIZE + 4 * PEEK_W * PEEK_TILE * low, 0, 0};
            dkCmdBufCopyImageToBuffer(cmd, &v, &r, &b, 0);
        }
        if (these.wait) return submit(), dkQueueWaitIdle(queue);
        dkCmdBufSignalFence(cmd, &peeked_fence[these.to], true), submit();
    }
    // ---- copies that the program looks at, for when the chip gets there
    Image glance_image{};
    DkMemBlock glance_mem = nullptr;
    bool glance_tried = false;
    DkFence glance_fence[2]{};
    static constexpr u32 GLANCES = 4 * GLANCE_W * GLANCE_H;
    const u8 *glances_done(u32 to, u32 rows) override {
        if (!glance_mem || dkFenceWait(&glance_fence[to], 0) != DkResult_Success) return nullptr;
        dkMemBlockFlushCpuCache(glance_mem, to * GLANCES, 4 * GLANCE_W * rows);
        return (const u8 *)dkMemBlockGetCpuAddr(glance_mem) + to * GLANCES;
    }
    void glance(const Glance *all, const Glances &these) {
        if (!glance_mem && !std::exchange(glance_tried, true) && (glance_mem = try_block(2 * GLANCES, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached)))
            make_image(glance_image, GLANCE_W, GLANCE_H, 1, DkImageFormat_RGBA8_Unorm, DkImageFlags_UsageRender);
        if (!glance_mem) return;
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
        for (u32 k = 0; k < these.n; k++) if (const Glance &g = all[k]; const Image &from = copies[g.addr]) {
            const PassUniforms u = {{0, 0, g.across, g.down}, {6}};
            pass(glance_image, copier(6), g.x, g.cols, g.rows, g.y), scissor_box(g.x, g.y, g.cols, g.rows), bind_texture(PASS_UNIT, from, sampler(NEAREST, NO_LIMIT, false));
            dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 1, put(&u, sizeof u, DK_UNIFORM_BUF_ALIGNMENT), DK_UNIFORM_BUF_ALIGNMENT);
            dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
        }
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
        const DkImageView v = view(glance_image);
        const DkImageRect r = {0, 0, 0, GLANCE_W, these.rows, 1};
        const DkCopyBuf b = {dkMemBlockGetGpuAddr(glance_mem) + these.to * GLANCES, 0, 0};
        dkCmdBufCopyImageToBuffer(cmd, &v, &r, &b, 0);
        dkCmdBufSignalFence(cmd, &glance_fence[these.to], true), submit();
    }
    // ---- the picture for whoever else wants it, drawn once more at its size and read when the chip is done with it, some pictures later
    struct { Image to; DkMemBlock mem = nullptr; DkFence fence; bool busy = false; } shared;
    void share(const Shown &s) {
        constexpr u32 W = Sharing::W, H = Sharing::H;
        if (shared.busy) {
            if (dkFenceWait(&shared.fence, 0) != DkResult_Success) return;
            shared.busy = false, dkMemBlockFlushCpuCache(shared.mem, 0, 4 * W * H);
            sharing->give((const u8 *)dkMemBlockGetCpuAddr(shared.mem), true);  // (it copies it: this one can be drawn on again)
        }
        if (!sharing->wants(true)) return;
        if (!shared.mem) shared.mem = block(4 * W * H, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached), make_image(shared.to, W, H, 1, DkImageFormat_RGBA8_Unorm, DkImageFlags_UsageRender);
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
        const u32 h = tall(s);
        pass(shared.to, s.copy ? show_copy : yuv_program, 0, W, h, (H - h) / 2);
        if (h < H) { const float dark[4] = {0, 0, 0, 1}; dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, dark); }
        bind_texture(PASS_UNIT, s.copy ? copies[s.addr] : yuv, sampler(s.copy ? LINEAR : NEAREST, NO_LIMIT, false)), dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
        const DkImageView v = view(shared.to);
        const DkImageRect r = {0, 0, 0, W, H, 1};
        const DkCopyBuf b = {dkMemBlockGetGpuAddr(shared.mem), 0, 0};
        dkCmdBufCopyImageToBuffer(cmd, &v, &r, &b, 0), dkCmdBufSignalFence(cmd, &shared.fence, true), shared.busy = true;
    }
    // ---- the filter: a program in place of the one that shows a copy
    Program filter_program{};
    bool filter_made = false, brighter = false;
    std::string filter_text;
    u32 shown_before = 0, last_shown = 0, number = 0;
    void filter(const std::string &text) {
        filter_made = false, filter_text = text;
        if (text.empty()) return;
        const std::string all = filter_shader(text);
        filter_program = {show_program.v, shader(false, k_filter_head + (brighter ? brighter_shader(all) : all))};
        if (!(filter_made = filter_program.f->ok)) LOG("[filter] it can't be made: the picture stays as it is\n");
    }
    // Those that show a picture, as it is or brighter
    void make_shown() {
        const auto made = [&](const char *text) { return Program{show_program.v, shader(false, "layout(binding = 8) uniform sampler2D map;\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\n" + (brighter ? brighter_shader(text) : std::string(text)))}; };
        show_copy = made(k_show_text), mean_copy = made(k_mean_text);
    }
    // ---- what's around the picture
    Surround around{};
    Image around_image;
    void surround(const Packet &p, const Surround &a) {
        drop(around_image), around = a;
        if (!a.w) return;
        make_image(around_image, Around::W, Around::H, 1, DkImageFormat_RGBA8_Unorm, 0);
        fill(view(around_image), p.raw.data() + a.raw, 4 * Around::W, Around::W, Around::H);
        dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
    }
    void blended() {  // over what's there, by its alpha
        DkBlendState b;
        dkBlendStateDefaults(&b), dkBlendStateSetFactors(&b, DkBlendFactor_One, DkBlendFactor_InvSrcAlpha, DkBlendFactor_One, DkBlendFactor_InvSrcAlpha);
        dkCmdBufBindBlendStates(cmd, 0, &b, 1), color_state(true);
    }
    void show(const Packet &p, const Shown &s) {
        if (s.brighter != brighter) brighter = s.brighter, make_shown(), filter(std::string(filter_text));
        const bool plain_picture = !s.copy && s.height;
        if (plain_picture) {
            drop(yuv), make_image(yuv, s.width / 2, s.height, 1, DkImageFormat_RGBA8_Unorm, 0);
            fill(view(yuv), p.raw.data() + s.raw, s.stride, s.width / 2, s.height);
            dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
        }
        submit();  // (the chip goes on with the picture while its place on the screen is waited for)
        if (const u32 want = g_smooth ? SCREENS : SCREENS - 1; want != n_screens) {
            dkQueueWaitIdle(queue), dkSwapchainDestroy(chain);
            if (!start_chain(want) && !start_chain(SCREENS - 1)) { chain = nullptr, ok = false; return; }
            n_screens = want, LOG("[dk] %u pictures for the screen\n", want);
        }
        if (turns != g_vsync) dkSwapchainSetSwapInterval(chain, turns = g_vsync), fast = false, LOG("[dk] %s\n", turns ? "each picture waits for its turn" : "the last picture is what's shown");
#ifdef __SWITCH2__
        // (its own screen has a hundred and twenty times a second for who asks)
        if (const bool f = g_smooth > 1 && turns; f != fast) {
            const Result rc = (fast = f) ? nwindowSetFrameRates((NWindow *)window, 0, 0, false) : nwindowSetSwapInterval((NWindow *)window, turns);
            LOG("[dk] the screen at 120 %s: %08x\n", f ? "is asked for" : "isn't any more", rc);
        }
        if (u16 of = 0, in = 0; !fast) g_screen_rate = 0;
        else if (R_SUCCEEDED(nwindowGetPresentInterval((NWindow *)window, &of, &in)) && of) g_screen_rate = in >= 100 * of ? 120 : 60;
#endif
        before();
        int n = 0;
        stopped("waits for a place on the screen", [&] { n = dkQueueAcquireImage(queue, chain); });
        after();
#ifdef __SWITCH2__
        const Image &to = canvas;
#else
        const Image &to = screens[n];
#endif
        const u32 sw = std::min(s.screen_w, to.w), sh = std::min(s.screen_h, to.h);  // what's used of it: less with the console in its player's hands
        // (the crop is in the picture's own lines, the lowest first as all here: the screen turns it afterwards)
        if (sw != crop_w || sh != crop_h) crop_w = sw, crop_h = sh, dkSwapchainSetCrop(chain, 0, 0, sw, sh);
        const bool changed = s.copy && filter_made && filtered(s, copies[s.addr].w, copies[s.addr].h, copies[s.addr].quarters);
        const bool larger = s.copy && 5 * copies[s.addr].w * s.part[2] >= 6 * s.w;
        const ::Place all = s.all();
        pass(to, changed ? filter_program : larger ? mean_copy : s.copy ? show_copy : yuv_program, all.x, all.w, all.h, all.y);
        const float dark[4] = {0, 0, 0, 1};
        // Dark only where the picture won't be: writing the whole screen twice is time of the chip's memory
        const auto bare = [&](u32 x, u32 y, u32 w, u32 h) { if (w && h) scissor_box(x, y, w, h), dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, dark); };
        const bool picture = s.copy || plain_picture;
        const u32 left = picture ? s.x : sw, right = picture ? std::min<u32>(sw, s.x + s.w) : sw;
        if (!around.w || !around.solid || s.bare || !picture) bare(0, 0, left, sh), bare(right, 0, sw - right, sh);
        if (picture && (u32)s.h < sh) bare(left, 0, right - left, sh);
        if (picture) {
            if (s.copy && s.cut()) scissor_box(s.x, s.y, std::min(s.w, sw - std::min(sw, s.x)), std::min(s.h, sh - std::min(sh, s.y)));
            else scissor_box(0, 0, sw, sh);
            bind_texture(PASS_UNIT, s.copy ? copies[s.addr] : yuv, sampler(s.copy ? LINEAR : NEAREST, NO_LIMIT, false));
            if (s.copy && last_shown != s.addr) shown_before = last_shown, last_shown = s.addr;
            if (changed) {
                const Image &now = copies[s.addr];
                const auto b = copies.find(shown_before);
                const float w = now.w * 4.0f / now.quarters, h = now.h * 4.0f / now.quarters;
                const PassUniforms u = {{w, h, all.w / w, all.h / h}, {(s32)number++}};
                bind_texture(PASS_UNIT + 1, b == copies.end() ? now : b->second, sampler(LINEAR, NO_LIMIT, false));
                dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 1, put(&u, sizeof u, DK_UNIFORM_BUF_ALIGNMENT), DK_UNIFORM_BUF_ALIGNMENT);
            }
            dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
        }
        if (around.w) {
            viewport(0, sw, sh, 0, 1), use(&over_program);
            if (!around.solid) blended();
            bind_texture(PASS_UNIT, around_image, sampler(LINEAR, NO_LIMIT, false));
            beside(around, [&](u32 x, u32 y, u32 w, u32 h) { scissor_box(x, y, w, h), dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0); });
            if (!around.solid) forget(), color_state(false);
        }
        for (u32 k = 0; k < tiles.n; k++) if (tile[k]) {
            const ::Place &a = tiles.at[k];
            viewport(a.x, a.w, a.h, 0, 1, a.y), scissor_box(a.x, a.y, a.w, a.h), use(&tile_program);
            bind_texture(PASS_UNIT, tile[k], sampler(LINEAR, NO_LIMIT, false)), dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
        }
        time->shown = now();
        for (u32 k = 3; k--;) if (const Image &n = note[k]) {
            const bool whole = !k && note_whole, clear = whole || k;  // (what's under it is seen through)
            const DkViewport v = whole ? DkViewport{0, 0, (float)sw, (float)sh, 0, 1} : DkViewport{k == 2 ? sw - 16.0f - n.w : 16.0f, k ? sh - 16.0f - n.h : 24.0f, (float)n.w, (float)n.h, 0, 1};
            dkCmdBufSetViewports(cmd, 0, &v, 1), scissor_box(v.x, v.y, v.width, v.height), use(clear ? &over_program : &show_program);
            if (clear) blended();
            bind_texture(PASS_UNIT, n, sampler(whole ? LINEAR : NEAREST, NO_LIMIT, false)), dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
            if (clear) forget(), color_state(false);
        }
#ifdef __SWITCH2__
        const DkImageView from = view(canvas), there = view(screens[n]);
        const DkImageRect used{0, 0, 0, sw, sh, 1};
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, 0), dkCmdBufBlitImage(cmd, &from, &used, &there, &used, DkBlitFlag_FlipY, 0);
#endif
        if (sharing && picture) share(s);
        slots[slot].busy = true, submit(&slots[slot].fence);
        Sent sent = sent_now(s);
#ifdef __SWITCH2__
        before(), stopped("gives the screen a picture", [&] { dkQueuePresentImage(queue, chain, n); }), after();  // (there, this waits for the screen)
#else
        dkQueuePresentImage(queue, chain, n);
#endif
        if (done && (s.began || s.items)) sent.before = g_before, done(sent);
        if (static bool said; !said && dkQueueIsInErrorState(queue)) said = true, LOG("[dk] the chip refused something\n");
#ifdef __SWITCH2__
        before(), stopped("waits for the chip", [&] { next_slot(); }), after();  // (or this: the chip waits for the screen's images itself, and this for the chip)
#else
        stopped("waits for the chip", [&] { next_slot(); });
#endif
    }

    void paint(const Packet &p) override {
        if (!ok) return;
        waits = !passing.can_wait(p) || patient || first;
        use_store(p.vb), use_store(p.ib);
        prepare(p.keys, waits), first = false, write_new(false);
        for (u32 k = 0; k < 2; k++) if (!program[k] && want[k].n) program[k] = program_for(want[k]);  // (null only after it was wanted)
        if (!p.uploads.empty() || !p.replaced.empty()) {
            ready.clear(), theirs.clear();
            for (const Replaced &r : p.replaced) theirs.push_back(replace(r));
            for (const Upload &u : p.uploads) ready.push_back(upload(p, u));  // (a texture's rows, at their place among the drawings)
            dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
        }
        for (const Op &o : p.ops) switch (o.kind) {
            case Op::UPLOAD: {
                const u32 id = p.uploads[o.at].id;
                if (p.uploads[o.at].rows) { upload_rows(p, p.uploads[o.at], &o != &p.ops.back() && (&o)[1].kind == Op::UPLOAD && p.uploads[(&o)[1].at].rows); break; }
                if (textures.size() <= id) textures.resize(id + 64), texture_descs.resize(id + 64);
                drop(textures[id]), textures[id] = ready[o.at], texture_descs[id] = ready[o.at].desc;
                if (id < larger.size()) larger[id] = 0;
                break;
            }
            case Op::REPLACE: {
                const u32 id = p.replaced[o.at].id;
                if (textures.size() <= id) textures.resize(id + 64), texture_descs.resize(id + 64);
                if (larger.size() <= id) larger.resize(id + 64);
                drop(textures[id]), textures[id] = theirs[o.at], texture_descs[id] = theirs[o.at].desc, larger[id] = p.replaced[o.at].image->at.size();
                break;
            }
            case Op::DROP: drop(textures[o.at]), texture_descs[o.at] = 0; if (o.at < larger.size()) larger[o.at] = 0; break;
            case Op::BIND: bind(p.binds[o.at]); break;
            case Op::DRAW: draw(p, p.draws[o.at]); break;
            case Op::COPY: copy(p.copies[o.at]); break;
            case Op::INLAY: inlay(p.inlays[o.at]); break;
            case Op::DROP_COPY: drop(copies[o.at]), copies.erase(o.at); break;
            case Op::MOVE: { auto &from = copies[p.moves[o.at].from], &to = copies[p.moves[o.at].to]; std::swap(from, to); break; }
            case Op::SHOW: show(p, p.shown[o.at]); break;
            case Op::NOTE: {
                const Note &n = p.notes[o.at];
                Image &i = note[n.corner];
                drop(i);
                if (!n.corner) note_whole = n.whole;
                if (!n.w) break;
                make_image(i, n.w, n.h, 1, DkImageFormat_RGBA8_Unorm, 0), fill(view(i), p.raw.data() + n.raw, 4 * n.w, n.w, n.h);
                dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
                break;
            }
            case Op::TILES: tiles = p.tiles[o.at]; break;
            case Op::TILE: {
                const Tile &t = p.tile[o.at];
                Image &i = tile[t.which];
                if (!i) make_image(i, TILE_W, TILE_H, 1, DkImageFormat_RGBA8_Unorm, 0);
                dkCmdBufBarrier(cmd, DkBarrier_Full, 0), fill(view(i), p.raw.data() + t.raw, 4 * TILE_W, TILE_W, TILE_H);  // (the last picture is done with it)
                dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
                break;
            }
            case Op::PEEK: peek(p.peeks.data() + p.looked[o.at].from, p.looked[o.at]); break;
            case Op::REMEMBER: remember(p.path); break;
            case Op::GLANCE: glance(p.glances.data() + p.glanced[o.at].from, p.glanced[o.at]); break;
            case Op::LOOK: {
                const Look &l = p.looks[o.at];
                const Image &i = copies[l.addr];
                if (!*l.w) *l.w = i.w, *l.h = i.h;
                if (!looks.empty()) dkCmdBufBarrier(cmd, DkBarrier_Full, 0);  // (the picture they all go through is done with)
                looks.push_back({&l, read_out(i, *l.w, *l.h, {{0, 0, l.across, l.down}, {6}})});
                if (&o != &p.ops.back() && (&o)[1].kind == Op::LOOK) break;
                submit(), dkQueueWaitIdle(queue);
                for (const auto &[of, d] : looks) of->to->assign(d.cpu, d.cpu + 4 * *of->w * *of->h);
                looks.clear();
                break;
            }
            case Op::FILTER: filter(p.texts[o.at]); break;
            case Op::AROUND: surround(p, p.arounds[o.at]); break;
            case Op::KEEP: { const Image &i = copies[o.at]; keep_picture(p.path, read_back(i, i.w, i.h, {{0, 0, 1, 1}, {6}}).cpu, i.w, i.h); break; }
        }
    }

    // ---- start and end
    static void error(void *, const char *where, DkResult r, const char *what) { LOG("[dk] %s: %d, %s\n", where, (int)r, what); }
    DkPainter(u32 quarters, void *screen, std::function<void()> b, std::function<void()> a) : window(screen), before(b), after(a) {
        by_changes = true;
        size.start(quarters), writer.background = true, writer.waited = &not_waited, writer.who = THE_PAINTER;
        DkDeviceMaker m;
        dkDeviceMakerDefaults(&m);
        m.cbDebug = error, m.cbAlloc = ChipMemory::take, m.cbFree = ChipMemory::give, m.flags = DkDeviceFlags_DepthMinusOneToOne | DkDeviceFlags_OriginLowerLeft;  // (as OpenGL has them)
        dev = dkDeviceCreate(&m);
        if (!dev) return;
        ok = true, heap.dev = dev;
        DkQueueMaker q;
        dkQueueMakerDefaults(&q, dev), q.flags = DkQueueFlags_Graphics;
        queue = dkQueueCreate(&q);
        DkCmdBufMaker c;
        dkCmdBufMakerDefaults(&c, dev), c.userData = this;
        c.cbAddMem = [](void *me, DkCmdBuf b, size_t n) { ((DkPainter *)me)->more(nullptr, b, n); };
        for (Slot &x : slots) x.cmd = dkCmdBufCreate(&c);
        const DkMemBlock d = block(IMAGES * sizeof(DkImageDescriptor) + SAMPLERS * sizeof(DkSamplerDescriptor), DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
        if (!queue || !ok) { ok = false; return; }
        descs = (DkImageDescriptor *)dkMemBlockGetCpuAddr(d), sampler_descs = (DkSamplerDescriptor *)(descs + IMAGES);
#ifndef __SWITCH2__  // (never tried there)
        stores[0] = &rows, stores[1] = &orders_of;
#endif
        next_slot(), forget(), find_apart(), slots[slot].times.clear(), begin_part();  // (nor is the time from here to the first picture the chip's work)
        dkCmdBufBindImageDescriptorSet(cmd, dkMemBlockGetGpuAddr(d), IMAGES);
        dkCmdBufBindSamplerDescriptorSet(cmd, dkMemBlockGetGpuAddr(d) + IMAGES * sizeof(DkImageDescriptor), SAMPLERS);
        hold(quarters);
        make_image(black, 1, 1, 1, DkImageFormat_RGBA8_Unorm, 0);
#ifdef __SWITCH2__
        make_image(canvas, SCREEN_W, SCREEN_H, 1, DkImageFormat_RGBA8_Unorm, DkImageFlags_UsageRender);
#endif
        if (!start_chain(g_smooth ? SCREENS : SCREENS - 1)) { ok = false; return; }
        const u32 none = 0;
        fill(view(black), (const u8 *)&none, 4, 1, 1);
        dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
        for (u32 t = 0; t < 8; t++) bind_texture(t, black, sampler(NEAREST, NO_LIMIT, false));
        targets(efb, &depth), scissor_box(0, 0, efb.w, efb.h), masks(DkColorMask_RGBA), depth_state(true, 7, true);
        const float dark[4] = {0, 0, 0, 1};
        dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, dark), dkCmdBufClearDepthStencil(cmd, true, 1, 0, 0);
    }
    // As many pictures for the screen: one more with pictures in between, as two may be given to it at once, with one on it and another being made. Not
    // for who doesn't have them: they'd be as many more that wait
    bool start_chain(u32 n) {
        const DkImage *shown[SCREENS];
        for (u32 k = 0; k < n; k++) {
            if (!screens[k].w) make_image(screens[k], SCREEN_W, SCREEN_H, 1, DkImageFormat_RGBA8_Unorm, DkImageFlags_UsageRender | DkImageFlags_UsagePresent);
            shown[k] = &screens[k].img;
        }
#ifdef __SWITCH2__
        // (its own screen can wait for each picture, and does unless it's told not to: then its times are the program's, and the program goes by them)
        LOG("[dk] the screen is asked to keep its own times: %08x\n", nwindowSetVrr((NWindow *)window, false));
#endif
        DkSwapchainMaker w;
        dkSwapchainMakerDefaults(&w, dev, window, shown, n);
        if (!(chain = dkSwapchainCreate(&w))) return false;
        dkSwapchainSetSwapInterval(chain, turns = g_vsync), n_screens = n, crop_w = crop_h = 0, fast = false;
        return true;
    }
    bool start_programs() {
        const Shader *v = shader(true, k_full_v);
        // The frame buffer's formats when it's copied: as paint.cpp has it
        copy_program = {v, shader(false, copy_text("modes.x"))};
        show_program = {v, shader(false, std::string("layout(binding = 8) uniform sampler2D map;\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\n") + k_show_text)};
        make_shown();
        yuv_program = {v, shader(false, std::string("layout(binding = 8) uniform sampler2D map;\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\n") + k_yuv_text)};
        over_program = {v, shader(false, std::string("layout(binding = 8) uniform sampler2D map;\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\n") + k_over_text)};
        tile_program = {v, shader(false, std::string("layout(binding = 8) uniform sampler2D map;\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\n") + k_tile_text)};
        return v->ok && tile_program.f->ok && copy_program.f->ok && show_program.f->ok && mean_copy.f->ok && yuv_program.f->ok && over_program.f->ok;
    }
    ~DkPainter() override {
        take_made(), write_new(true), writer.finish();
        if (keys) fclose(keys);
        if (pack) fclose(pack);
        if (queue) dkQueueWaitIdle(queue), dkQueueDestroy(queue);
        if (chain) dkSwapchainDestroy(chain), nwindowSetTransform((NWindow *)window, 0);  // (deko3d has the screen turn what it shows)
        for (Slot &x : slots) if (x.cmd) dkCmdBufDestroy(x.cmd);
        for (const DkMemBlock b : owned) dkMemBlockDestroy(b);
        for (const auto &b : heap.blocks) dkMemBlockDestroy(b.mem);
        if (dev) dkDeviceDestroy(dev);
    }
};
}  // namespace

// The chip has stopped: what the system says of why (the library tells it: third_party/deko3d and drako3d, source/gpu_error.cpp). Nothing more is drawn after
extern "C" void dk_gpu_error(const NvNotification *n, const NvError *e) {
    LOG("[dk] the chip has stopped: status %u, info %x %x; %s (%u): %08x %08x %08x %08x %08x\n", n->status, n->info32, n->info16,
        e->type == 1 ? "a page that isn't there (what, address, write if 2)" : e->type == 2 ? "a value it refuses (irq, method, data, value)" : e->type == 4 ? "it took too long" : "?", e->type,
        e->info[0], e->info[1], e->info[2], e->info[3], e->info[4]);
}

Painter *new_dk_painter(u32 quarters, void *window, const std::function<void()> &before, const std::function<void()> &after) {
    auto p = std::make_unique<DkPainter>(quarters, window, before, after);
    return p->ok && p->start_programs() ? p.release() : nullptr;
}
#endif
