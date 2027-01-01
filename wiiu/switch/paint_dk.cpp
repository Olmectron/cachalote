// The painter of Wii U pictures for the Switch 1's chip, by deko3d, as src/gx/paint_dk.cpp is for the older consoles'. Its programs are made here by uam
// (third_party/uam) and kept on the card. Everything here runs on the painter's own thread.
// For the Switch 2's, by drako3d (third_party/drako3d), which is deko3d for that chip, and uam2 (third_party/uam2rt).
#include <deko3d.h>
#include <malloc.h>
#include <unistd.h>

#include <algorithm>
#include <bit>
#include <condition_variable>
#include <cstdarg>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>

#include "../../src/input/link.h"
#include "nx.h"
#include "paint_dk.h"

#ifdef __SWITCH2__
extern "C" {
bool uam2rt_init(void);
void *uam2rt_compile_glsl(const char *source, int stage, size_t *out_size, char **out_log);  // 0 vertices', 3 geometry's, 4 pixels'; 256 with it: by zero is zero
void drako3d_lib_exit(void);
unsigned short getuid() { return 0; }  // (its log's: whether it's somebody else who runs it)
unsigned short geteuid() { return 0; }
unsigned short getgid() { return 0; }
unsigned short getegid() { return 0; }
}
static int uam_compile_mem(int kind, const char *glsl, void **data, unsigned *size) {
    static const bool up = uam2rt_init();
    size_t n = 0;
    char *said = nullptr;
    *data = up ? uam2rt_compile_glsl(glsl, (kind & 1 ? 0 : kind & 4 ? 3 : 4) | (kind & 2 ? 256 : 0), &n, &said) : nullptr;
    if (!*data) LOG("[dk] the compiler said: %.600s\n", said ? said : "nothing");
    return free(said), *size = n, *data != nullptr;
}
static void uam_free(void *data) { free(data); }
static const char *uam_id() { return "uam2 57adc81, by zero is zero"; }
#else
extern "C" int uam_compile_mem(int kind, const char *glsl, void **data, unsigned *size);  // 0 pixels', 1 vertices', 4 geometry's; 2 with it: by zero is zero
extern "C" void uam_free(void *data);
extern "C" const char *uam_id(void);
#endif

extern std::atomic<u32> g_vsync;  // Options::vsync (main.cpp)
void log_now();  // main.cpp
namespace {
u64 fnv(const void *p, size_t n, u64 h = 14695981039346656037ull) {
    for (const u8 *b = (const u8 *)p; n; n--) h = (h ^ *b++) * 1099511628211ull;
    return h;
}
constexpr u32 up(u32 v, u32 to) { return (v + to - 1) / to * to; }

// (the chip multiplies as the Wii U's when it's told: zero by anything is zero)
// Where a part's blocks of numbers go: each to its own number, and two that aren't the program's wherever those leave room. They're the registers, the 15th here,
// and our own, for the test of the alpha: the 14th's is that one's until a program has a block there too.
// (The Switch 2's chip has 18 places and the library takes three: 15 are left, and the registers go to the 13th's)
#ifdef __SWITCH2__
#define PLACE "n == 15 ? 13 : n"
constexpr u32 REGISTERS = 13, PLACES = 15;
#else
#define PLACE "n"
constexpr u32 REGISTERS = 15, PLACES = 16;
#endif
struct Places {
    u32 registers = REGISTERS, ours = 14;
    explicit Places(u32 mask) {  // the blocks it has
        const u32 its = mask & 0x7FFF;
        const auto room = [&](u32 not_here) { u32 n = PLACES - 1; while (n && (its >> n & 1 || n == not_here)) n--; return n; };
        if (mask >> 15 && its >> registers & 1) registers = room(ours);
        if (its >> ours & 1) ours = room(mask >> 15 ? registers : ~0u);
    }
    u32 of(u32 block) const { return block == 15 ? registers : block; }
};
const char *k_head = "#version 450\n#define BLOCK(n) layout(std140, binding = " PLACE ")\n" R"(#define TEXTURE(n) layout(binding = n)
#define OURS layout(std140, binding = 14)
#define M(a, b) ((a) * (b))
#define D(a, b) dot(a, b)
)";
const struct { const char *name, *text; } k_helpers[] = {
    {"umulhi(", "uint umulhi(uint a, uint b) { uint h, l; umulExtended(a, b, h, l); return h; }\n"},
    {"mulhi(", "int mulhi(int a, int b) { int h, l; imulExtended(a, b, h, l); return h; }\n"},
    {"mul_lit(", "float mul_lit(float a, float b, float c) { return b <= 0. || c <= 0. || a <= -3.4e38 ? -3.402823466e38 : a * c; }\n"},
    {"cube(", R"(vec4 cube(vec3 v) {
    vec3 a = abs(v);
    vec4 z = vec4(-v.y, v.z < 0. ? -v.x : v.x, 2. * v.z, v.z < 0. ? 5. : 4.), y = vec4(v.y < 0. ? -v.z : v.z, v.x, 2. * v.y, v.y < 0. ? 3. : 2.), x = vec4(-v.y, v.x < 0. ? v.z : -v.z, 2. * v.x, v.x < 0. ? 1. : 0.);
    return a.z >= a.x && a.z >= a.y ? z : a.y >= a.x ? y : x;
}
)"},
    {"cube_way(", R"(vec3 cube_way(vec3 p) {
    vec2 c = (p.xy - 1.5) * 2.;
    int side = int(p.z + .5);
    return side == 0 ? vec3(1., -c.y, -c.x) : side == 1 ? vec3(-1., -c.y, c.x) : side == 2 ? vec3(c.x, 1., c.y) : side == 3 ? vec3(c.x, -1., -c.y) : side == 4 ? vec3(c.x, -c.y, 1.) : vec3(-c.x, -c.y, -1.);
}
)"}};
const char *k_full_v = "layout(location = 0) out vec2 uv;\nvoid main() { uv = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0; gl_Position = vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0); }\n";
const char *k_show_f = "layout(binding = 0) uniform sampler2D map;\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\nvoid main() { frag = vec4(texture(map, uv).rgb, 1.); }\n";
const char *k_over_f = "layout(binding = 0) uniform sampler2D map;\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\nvoid main() { frag = texture(map, uv); }\n";
const char *k_copy_f = "layout(binding = 0) uniform sampler2D map;\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\nvoid main() { frag = texture(map, uv); }\n";
const char *k_depth_f = "layout(binding = 0) uniform sampler2D map;\nlayout(location = 0) in vec2 uv;\nvoid main() { gl_FragDepth = texture(map, uv).x; }\n";

// Programs' parts made by two threads behind everyone and by whoever waits for one. (Each once: a bad one, given to the chip, would stop the console, but what
// made them bad was that the compiler's locks weren't real: with them a race detector sees nothing in 330 parts made by three threads, and without them 69)
struct Makers {
    struct Part { int kind = 0; bool begun = false, done = false; u64 id = 0; std::string text; std::vector<u8> code; };
    static bool compile(int kind, const std::string &text, std::vector<u8> &out) {
        void *d = nullptr;
        unsigned n = 0;
        out.clear();
        if (!uam_compile_mem(kind | 2, text.c_str(), &d, &n)) return false;
        return out.assign((u8 *)d, (u8 *)d + n), uam_free(d), true;
    }
    void ask(Part *p) {
        start();
        std::unique_lock l(mutex);
        parts.push_back(p), wake.notify_all();
    }
    bool done(const Part *p) { std::unique_lock l(mutex); return p->done || !started; }  // (nobody to make it: who needs it does)
    void finish(Part *p) {  // here, or waiting for who has it
        std::unique_lock l(mutex);
        if (!p->begun) { if (HERE) work(l, p); else std::erase(parts, p), parts.insert(parts.begin(), p); }  // (the next one, then)
        if (p->done || (!HERE && !started)) return;
        hurry(0x2A), ended.wait(l, [&] { return p->done; }), hurry(0x2E);  // (one of them has the program's own core, where it might never get its turn)
    }
    ~Makers() {
        { std::unique_lock l(mutex); over = true, wake.notify_all(); }
        for (u32 k = 0; k < started; k++) threadWaitForExit(&helpers[k]), threadClose(&helpers[k]);
    }

private:
#ifdef __SWITCH2__
    // (that chip's compiler makes one at a time, whoever asks, and goes so deep that its thread needs 8 MB of stack: one helper does them all, on a core
    // that nobody else here uses if the system gives one)
    static constexpr u32 HELPERS = 1, STACK = 8 << 20;
    static constexpr bool HERE = false;
    static int core_of(u32) {
        u64 cores = 0;
        svcGetInfo(&cores, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
        for (int k = 3; k < 8; k++) if (cores >> k & 1) return k;
        return 2;
    }
#else
    static constexpr u32 HELPERS = 2, STACK = 1 << 20;
    static constexpr bool HERE = true;
    static int core_of(u32 k) { return k ? 0 : 2; }
#endif
    NxThread helpers[HELPERS]{};
    u32 started = 0;
    std::mutex mutex;
    std::condition_variable wake, ended;
    std::vector<Part *> parts;  // those nobody has begun
    bool over = false, tried = false;
    void hurry(u32 priority) { for (u32 k = 0; k < started; k++) svcSetThreadPriority(helpers[k].handle, priority); }
    void start() {
        if (tried) return;
        tried = true;
        std::vector<u8> d;  // (the first of each kind alone: the compiler makes then what it keeps for all)
        if (HERE) compile(true, "#version 450\nvoid main() { gl_Position = vec4(0.); }\n", d), compile(false, "#version 450\nlayout(location = 0) out vec4 o;\nvoid main() { o = vec4(1.); }\n", d);
        for (u32 k = 0; k < HELPERS; k++) {
            if (const Result rc = threadCreate(&helpers[k], [](void *me) { ((Makers *)me)->help(); }, this, nullptr, STACK, 0x2E, core_of(k)); R_FAILED(rc)) return LOG("[dk] no thread to make programs: %08x\n", rc);
            threadStart(&helpers[k]), started++;
        }
    }
    void work(std::unique_lock<std::mutex> &l, Part *p) {
        p->begun = true, std::erase(parts, p);
        l.unlock();
        std::vector<u8> code;
        compile(p->kind, p->text, code);
        l.lock(), p->code = std::move(code), p->done = true, ended.notify_all();
    }
    void help() {
        for (std::unique_lock l(mutex);;) {
            wake.wait(l, [&] { return over || !parts.empty(); });
            if (over) return;
            work(l, parts.front());
        }
    }
};

// Memory of the chip, taken from the system in big pieces and given out by need
struct Part { s32 block = -1; u32 at = 0, size = 0; };
struct Heap {
    struct Block { DkMemBlock mem; u8 *cpu; DkGpuAddr gpu; std::map<u32, u32> free; };  // free: place, size
    std::vector<Block> blocks;
    DkDevice dev = nullptr;
    u32 flags = 0, piece = 0;
    u64 all = 0, used = 0;
    Part take(u32 size, u32 align) {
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
                return used += size, Part{(s32)b, to, size};
            }
            DkMemBlockMaker m;
            dkMemBlockMakerDefaults(&m, dev, up(std::max(size + align, piece), DK_MEMBLOCK_ALIGNMENT)), m.flags = flags;
            const DkMemBlock mem = dkMemBlockCreate(&m);
            if (!mem) break;
            all += m.size, blocks.push_back({mem, flags & DkMemBlockFlags_Image ? nullptr : (u8 *)dkMemBlockGetCpuAddr(mem), dkMemBlockGetGpuAddr(mem), {{0, m.size}}});
        }
        LOG("[dk] no memory for %u bytes: %llu MB taken\n", size, (unsigned long long)all >> 20);
        return {};
    }
    void give(const Part &p) {
        if (p.block < 0 || !p.size) return;
        used -= p.size;
        auto &f = blocks[p.block].free;
        auto it = f.emplace(p.at, p.size).first;
        if (auto next = std::next(it); next != f.end() && it->first + it->second == next->first) it->second += next->second, f.erase(next);
        if (it != f.begin()) if (auto prev = std::prev(it); prev->first + prev->second == it->first) prev->second += it->second, f.erase(it);
    }
};

constexpr DkImageSwizzle R = DkImageSwizzle_Red, G = DkImageSwizzle_Green, B = DkImageSwizzle_Blue, A = DkImageSwizzle_Alpha, O = DkImageSwizzle_One;
#ifdef __SWITCH2__
constexpr DkImageFormat A1BGR5 = DkImageFormat_A1BGR5_Unorm;
#else
constexpr DkImageFormat A1BGR5 = DkImageFormat_A5BGR5_Unorm;  // (the same: the library's name for it)
#endif
struct Format { DkImageFormat f; bool target = true; DkImageSwizzle sel[4] = {R, G, B, A}; };
Format format_of(u32 f, bool depth) {
    const u32 kind = f >> 8;  // 0 0..1, 1 whole, 2 -1..1, 3 whole and signed, 4 sRGB, 8 real
    if (depth) switch (f & 63) {
        case 5: return {DkImageFormat_Z16};
        case 14: return {DkImageFormat_ZF32};
        case 28: return {DkImageFormat_ZF32_X24S8};
        default: return {DkImageFormat_Z24S8};
    }
    const auto pick = [&](DkImageFormat n, DkImageFormat u, DkImageFormat s, DkImageFormat i, DkImageFormat r) { return kind == 1 ? u : kind == 2 ? s : kind == 3 ? i : kind == 8 ? r : n; };
#define ALL(x, r) pick(DkImageFormat_##x##_Unorm, DkImageFormat_##x##_Uint, DkImageFormat_##x##_Snorm, DkImageFormat_##x##_Sint, r)
    const bool light = kind == 4, sign = kind == 2 || kind == 3;
    switch (f & 63) {
        case 1: return {ALL(R8, DkImageFormat_R8_Unorm)};
        case 5: return {ALL(R16, DkImageFormat_R16_Float)};
        case 6: return {DkImageFormat_R16_Float};
        case 7: return {ALL(RG8, DkImageFormat_RG8_Unorm)};
        case 8: return {DkImageFormat_BGR565_Unorm, true, {B, G, R, O}};  // (red in the lowest bits; what's drawn there goes the other way round)
        case 10: return {DkImageFormat_RGB5A1_Unorm, false};
        case 11: return {DkImageFormat_RGBA4_Unorm, false};
        case 12: return {A1BGR5, false};
        case 13: return {pick(DkImageFormat_R32_Float, DkImageFormat_R32_Uint, DkImageFormat_R32_Float, DkImageFormat_R32_Sint, DkImageFormat_R32_Float)};
        case 14: case 17: case 18: case 19: case 20: return {DkImageFormat_R32_Float};
        case 15: return {ALL(RG16, DkImageFormat_RG16_Float)};
        case 16: return {DkImageFormat_RG16_Float};
        case 21: case 22: case 23: case 24: return {DkImageFormat_RG11B10_Float};
        case 25: case 27: return {kind == 1 || kind == 3 ? DkImageFormat_RGB10A2_Uint : DkImageFormat_RGB10A2_Unorm};
        case 26: return {light ? DkImageFormat_RGBA8_Unorm_sRGB : ALL(RGBA8, DkImageFormat_RGBA8_Unorm)};
        case 29: return {pick(DkImageFormat_RG32_Float, DkImageFormat_RG32_Uint, DkImageFormat_RG32_Float, DkImageFormat_RG32_Sint, DkImageFormat_RG32_Float)};
        case 30: return {DkImageFormat_RG32_Float};
        case 31: return {ALL(RGBA16, DkImageFormat_RGBA16_Float)};
        case 32: return {DkImageFormat_RGBA16_Float};
        case 34: return {pick(DkImageFormat_RGBA32_Float, DkImageFormat_RGBA32_Uint, DkImageFormat_RGBA32_Float, DkImageFormat_RGBA32_Sint, DkImageFormat_RGBA32_Float)};
        case 35: return {DkImageFormat_RGBA32_Float};
        case 49: return {light ? DkImageFormat_RGBA_BC1_sRGB : DkImageFormat_RGBA_BC1, false};
        case 50: return {light ? DkImageFormat_RGBA_BC2_sRGB : DkImageFormat_RGBA_BC2, false};
        case 51: return {light ? DkImageFormat_RGBA_BC3_sRGB : DkImageFormat_RGBA_BC3, false};
        case 52: return {sign ? DkImageFormat_R_BC4_Snorm : DkImageFormat_R_BC4_Unorm, false};
        case 53: return {sign ? DkImageFormat_RG_BC5_Snorm : DkImageFormat_RG_BC5_Unorm, false};
    }
#undef ALL
    static std::map<u32, bool> told;
    if (!told[f]) told[f] = true, LOG("[dk] a picture's format isn't known: %03x\n", f);
    return {DkImageFormat_RGBA8_Unorm};
}

// The last things told (tell): written if the chip stops
struct Last {
    std::string now, before;
    void add(const char *f, ...) __attribute__((format(printf, 2, 3))) {
        char t[400];
        va_list a;
        va_start(a, f), vsnprintf(t, sizeof t, f, a), va_end(a);
        if (now.size() > 60000) before.swap(now), now.clear();
        now += t;
    }
} g_last;
#define TELL(...) do { if (tell) g_last.add("[tell] " __VA_ARGS__); } while (0)
struct DkPainter final : ScreenPainter {
    static constexpr u32 SLOTS = 3, SCREENS = 3, PIECE = 4 << 20, IMAGES = 32768, SAMPLERS = 1024, SCREEN_W = 1920, SCREEN_H = 1080;
    static constexpr u32 STREAM = ~0u;  // Spot::buffer of this frame's memory; others: 1 + the block of `lasting`
    void *const window;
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
    struct Garbage { Part place; u32 desc; Heap *heap; };
    struct Slot {
        DkCmdBuf cmd;
        DkFence fence;
        bool busy = false;
        u32 less = 0;             // without a screen
        float work = 0;
        std::vector<Piece> pieces[SORTS];
        std::vector<Garbage> garbage;
        u64 *times = nullptr, *laps = nullptr;
        std::vector<u64> lap_of;  // what each lap was drawn on
        std::vector<u32> lap_draws, lap_points;
    } slots[SLOTS];
    u32 slot = 0, piece_at[SORTS]{}, drawn = 0;
    DkCmdBuf cmd = nullptr;
    Heap heap, lasting;
    struct Data { u8 *cpu; DkGpuAddr gpu; DkMemBlock mem; u32 at; };
    Data data(u32 n, u32 align, u32 sort = 0) {
        auto &has = slots[slot].pieces[sort], &spare = spares[sort];
        u32 at = has.empty() ? 0 : up(piece_at[sort], align);
        if (has.empty() || at + n > has.back().size) {
            const auto it = std::find_if(spare.begin(), spare.end(), [&](const Piece &p) { return p.size >= n; });
            if (it != spare.end()) has.push_back(*it), spare.erase(it);
            else {
                const DkMemBlock m = block(std::max(n, PIECE), DkMemBlockFlags_CpuUncached | (sort ? DkMemBlockFlags_GpuUncached : DkMemBlockFlags_GpuCached));
                if (!m) return {nowhere(n), 0, nullptr, 0};
                has.push_back({m, (u8 *)dkMemBlockGetCpuAddr(m), dkMemBlockGetGpuAddr(m), (u32)dkMemBlockGetSize(m)});
            }
            at = 0;
        }
        piece_at[sort] = at + n;
        const Piece &p = has.back();
        return {p.cpu + at, p.gpu + at, p.mem, at};
    }
    std::vector<u8> lost;
    u8 *nowhere(u32 n) { if (lost.size() < n) lost.resize(n); return lost.data(); }
    DkGpuAddr put(const void *p, u32 n, u32 align) { const Data d = data(n, align); return memcpy(d.cpu, p, n), d.gpu; }
    DkMemBlock block(u32 size, u32 flags) {
        DkMemBlockMaker m;
        dkMemBlockMakerDefaults(&m, dev, up(size, DK_MEMBLOCK_ALIGNMENT)), m.flags = flags;
        const DkMemBlock b = dkMemBlockCreate(&m);
        if (b) owned.push_back(b); else LOG("[dk] no memory: %u bytes\n", size);
        return b;
    }
    // (a place of this frame's is told by its address in the chip, cut in two)
    static DkGpuAddr address(const ::Spot &p, const Heap &l) { return p.buffer == 0 || p.buffer > 0x8000 ? (u64)(p.buffer & 0x7FFF) << 32 | p.at : l.blocks[p.buffer - 1].gpu + p.at; }
    ::Spot room(u32 n) override { const Data d = data(up(n, 256), 256); return {0x8000 | (u32)(d.gpu >> 32), (u32)d.gpu, d.cpu}; }
    ::Spot keep(u32 n) override {
        const Part p = lasting.take(up(n, 256), 256);
        if (p.block < 0) return room(n);
        return {(u32)p.block + 1, p.at, lasting.blocks[p.block].cpu + p.at};
    }
    void let_go(const ::Spot &p, u32 n) override { if (p.buffer && p.buffer < 0x8000) slots[slot].garbage.push_back({{(s32)p.buffer - 1, p.at, up(up(n, 256), 512)}, 0, &lasting}); }

    // ---- what goes to the chip, in order
    void submit(DkFence *fence = nullptr) {
        if (parts < PARTS) stamp(2 * parts++ + 1);
        if (fence) dkCmdBufSignalFence(cmd, fence, false);
        TELL("submit\n");
        dkQueueSubmitCommands(queue, dkCmdBufFinishList(cmd)), dkQueueFlush(queue), drawn = 0;
        TELL("submitted\n");
        if (!fence && parts < PARTS) stamp(2 * parts);
    }
    // When the chip begins and ends each part of a picture's work: between them it may be waiting for the next one
    static constexpr u32 PARTS = 60;
    u32 parts = 0;
    void stamp(u32 k) { const Piece &p = slots[slot].pieces[0].front(); dkCmdBufReportCounter(cmd, DkCounter_Timestamp, p.gpu + ((u8 *)(slots[slot].times + 2 * k) - p.cpu)); }
    void next_slot() {
        slot = (slot + 1) % SLOTS;
        Slot &s = slots[slot];
        if (s.busy) {
            const u64 t0 = armGetSystemTick();
            dkFenceWait(&s.fence, -1);
            times.waited += armGetSystemTick() - t0;
            u64 sum = 0;
            for (u32 k = 0; k < PARTS && s.times[4 * k + 3]; k++) if (const u64 a = std::max(s.times[4 * k + 1], last_end), b = s.times[4 * k + 3]; b > a) sum += b - a, last_end = b;
            const u64 ns = dkTimestampToNs(sum);
            times.chip += ns, last_chip = ns / 1e6f;
            size.done(ns + ns / 16, asked_at += asks_for() * 16666667ull, SLOTS - 1);
            float &t = took[s.less];
            const float ms = std::max(ns / 1e6f, s.work);
            t += (std::min(ms, 50.f) - t) * (t ? .05f : 1.f);
        }
        for (const Garbage &g : s.garbage) { g.heap->give(g.place); if (g.desc) free_desc.push_back(g.desc); }
        for (u32 k = 0; k < SORTS; k++) spares[k].insert(spares[k].end(), s.pieces[k].begin(), s.pieces[k].end()), s.pieces[k].clear(), piece_at[k] = 0;
        if (s.lap_of.size()) tell_laps(s);
        s.garbage.clear(), s.busy = false;
        cmd = s.cmd, dkCmdBufClear(cmd);
        const Data t = data(32 * (PARTS + 1), 256);
        s.times = (u64 *)t.cpu, memset(t.cpu, 0, 32 * (PARTS + 1)), more(cmd, 0);
        dkCmdBufBarrier(cmd, DkBarrier_None, DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors | DkInvalidateFlags_L2Cache);
        parts = 0, stamp(0), forget();
        if (laps) s.laps = (u64 *)data(16 * (LAPS + 1), 256).cpu, memset(s.laps, 0, 16 * (LAPS + 1));
    }
    // What takes the chip's time (laps): a time when each picture begins to be drawn on; they're added up by picture
    static constexpr u32 LAPS = 4000;
    struct Lap { u64 ticks = 0, points = 0; u32 draws = 0, times = 0; };
    u32 all_points = 0;
    std::string home;
    std::map<u64, Lap> all_laps;
    u32 lap_pictures = 0, lap_drawings = 0;
    void lap(u64 what) {
        Slot &s = slots[slot];
        if (!s.laps || s.lap_of.size() >= LAPS) return;
        const Piece &p = s.pieces[0].front();
        s.lap_draws.push_back(times.drawings), s.lap_points.push_back(all_points), dkCmdBufReportCounter(cmd, DkCounter_Timestamp, p.gpu + ((u8 *)(s.laps + 2 * s.lap_of.size()) - p.cpu)), s.lap_of.push_back(what);
    }
    void tell_laps(Slot &s) {
        for (size_t k = 0; k + 1 < s.lap_of.size(); k++) if (const u64 a = s.laps[2 * k + 1], b = s.laps[2 * k + 3]; a && b > a) { Lap &l = all_laps[s.lap_of[k]]; l.ticks += b - a, l.draws += s.lap_draws[k + 1] - s.lap_draws[k], l.points += s.lap_points[k + 1] - s.lap_points[k], l.times++; }
        s.lap_of.clear(), s.lap_draws.clear(), s.lap_points.clear(), s.laps = nullptr;
        if (++lap_pictures < 200) return;
        std::vector<std::pair<u64, Lap>> v(all_laps.begin(), all_laps.end());
        std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a.second.ticks > b.second.ticks; });
        if (laps > 1) {  // each drawing on its own: by its two programs, whose texts are kept
            u32 told = 0;
            for (const auto &[what, l] : v) if (what >> 63 && told < 30) {
                const auto f = programs.find((u32)what);
                LOG("[laps] %5.2f ms: programs %u and %u, %.1f drawings of %llu points\n", dkTimestampToNs(l.ticks) / 1e6 / lap_pictures, (u32)(what >> 32 & 0x7FFFFFFF), (u32)what, (double)l.times / lap_pictures, (unsigned long long)l.points / std::max(1u, l.times));
                if (told++ < 8 && f != programs.end() && !f->second->text.empty()) {
                    if (FILE *x = fopen((home + "/program-" + std::to_string((u32)what) + ".txt").c_str(), "w")) fputs(f->second->text.c_str(), x), fclose(x);
                    f->second->text.clear();
                }
            }
            std::erase_if(v, [](const auto &x) { return x.first >> 63; });
        }
        for (size_t k = 0; k < v.size() && k < 24; k++) LOG("[laps] %5.2f ms: %llux%llu format %03llx%s, %u drawings, %.1f times\n", dkTimestampToNs(v[k].second.ticks) / 1e6 / lap_pictures,
            (unsigned long long)(v[k].first >> 48), (unsigned long long)(v[k].first >> 32 & 0xFFFF), (unsigned long long)(v[k].first >> 16 & 0xFFFF), v[k].first & 1 ? " with depth" : v[k].first & 2 ? ", depth alone" : v[k].first & 4 ? ", copies and the screen" : "", v[k].second.draws / lap_pictures, (double)v[k].second.times / lap_pictures);
        all_laps.clear(), lap_pictures = 0;
    }
    u64 last_end = 0;
    void more(DkCmdBuf c, size_t least) {
        const u32 n = up(std::max<u32>(least, 64 << 10), 256);
        const Data d = data(n, 256, ORDERS);
        if (d.mem) dkCmdBufAddMemory(c, d.mem, d.at, n);
    }

    // ---- pictures: all with slices, but those of three dimensions
    // (eighths: what's as large as the television's picture is drawn smaller when the chip can't keep up. whole: not this one, for a program asks for its points one by one)
    struct Image { DkImage img; Part place; PictureKind k; DkImageFormat format; u32 wrote = 0; std::vector<u32> views; u32 eighths = 8; bool whole = false; };
    struct View { u32 desc, of; ViewKind k; };
    std::unordered_map<u32, Image> images;
    std::unordered_map<u32, View> views;
    struct Quick { DkResHandle desc = 0; Image *of = nullptr; };
    std::vector<Image *> image_at;  // by their numbers, those there are
    std::vector<Quick> view_at;
    template <class T> static T &place(std::vector<T> &v, u32 n) { if (n >= v.size()) v.resize(n + 256); return v[n]; }
    Image *image(u32 n) const { return n < image_at.size() ? image_at[n] : nullptr; }
    u32 next = 1;
    DkImageDescriptor *descs = nullptr;
    DkSamplerDescriptor *sampler_descs = nullptr;
    std::vector<u32> free_desc;
    u32 next_desc = 1, next_sampler = 0;
    // (what was drawn before `settled` can be read; what was filled since `filled` needs a barrier before it's read)
    u32 now = 1, settled = 0;
    bool filled = false, fresh = false;
    static bool make_image(DkDevice dev, Heap &heap, DkImage &img, Part &place, DkImageType type, u32 w, u32 h, u32 d, u32 levels, DkImageFormat format, u32 flags) {
        DkImageLayoutMaker m;
        dkImageLayoutMakerDefaults(&m, dev);
        m.type = type, m.flags = flags, m.format = format, m.dimensions[0] = w, m.dimensions[1] = h, m.dimensions[2] = d, m.mipLevels = levels;
        DkImageLayout l;
        dkImageLayoutInitialize(&l, &m);
        place = heap.take(dkImageLayoutGetSize(&l), dkImageLayoutGetAlignment(&l));
        if (place.block < 0) return false;
        return dkImageInitialize(&img, &l, heap.blocks[place.block].mem, place.at), true;
    }
    static bool may_shrink(const PictureKind &k) { return (k.target || k.depth_target) && k.dim == DIM_2D && k.depth == 1 && k.levels == 1 && k.width >= 1280 && k.height >= 720 && !((k.width | k.height) & 7); }
    u32 small = 8, shrunk = 0;  // how large those are now; and how many there are that aren't whole
    u32 picture(const PictureKind &k) override { return picture(k, may_shrink(k) ? small : 8); }
    u32 picture(const PictureKind &k, u32 eighths) {
        Image i;
        i.k = k, i.eighths = eighths;
        const Format f = format_of(k.format, k.depth_target);
        i.format = f.f;
        const u32 most = 32 - std::countl_zero(std::max({k.width, k.height, k.dim == DIM_3D ? k.depth : 1u}));
        i.k.levels = std::min(k.levels, most);
        const u32 flags = k.target && f.target ? DkImageFlags_UsageRender | DkImageFlags_HwCompression : f.target && !k.depth_target ? DkImageFlags_UsageRender : 0;
        TELL("a picture %u: %ux%ux%u, dim %u, format %x, %u levels, flags %x\n", next, k.width, k.height, k.depth, k.dim, k.format, i.k.levels, flags);
        if (!make_image(dev, heap, i.img, i.place, k.dim == DIM_3D ? DkImageType_3D : DkImageType_2DArray, k.width * eighths / 8, k.height * eighths / 8, k.depth, i.k.levels, f.f, flags)) return 0;
        shrunk += eighths != 8;
        return place(image_at, next) = &(images[next] = std::move(i)), next++;
    }
    // A picture at another size, with what it had: its number and those of its views stay
    void sized(u32 n, u32 eighths) {
        const auto f = images.find(n);
        if (f == images.end() || f->second.eighths == eighths) return;
        Image &i = f->second;
        const u32 t = picture(i.k, eighths);
        if (!t) return;  // (no room: it stays as it was)
        Image &o = images[t];
        copy({n, 0, 0, i.k.format}, {t, 0, 0, i.k.format}, i.k.width, i.k.height, i.k.width, i.k.height);
        std::swap(i.img, o.img), std::swap(i.place, o.place), std::swap(i.format, o.format), std::swap(i.wrote, o.wrote), std::swap(i.eighths, o.eighths);
        for (const u32 v : i.views) {
            View &w = views[v];
            slots[slot].garbage.push_back({{}, w.desc, &heap}), w.desc = describe(seen(i, w.k)), view_at[v] = {w.desc, &i};
        }
        let_go_picture(t), told_targets = {};
    }
    void whole(u32 n, const char *why) {
        const auto f = images.find(n);
        if (f == images.end() || std::exchange(f->second.whole, true)) return;
        LOG("[dk] picture %u, %ux%u format %03x, isn't to be smaller: %s\n", n, f->second.k.width, f->second.k.height, f->second.k.format, why), sized(n, 8);
    }
    DkImageView plain_view(const Image &i, u32 level, u32 slice, u32 format = 0, bool target = false) {  // (a target: the slice of one of three dimensions too)
        DkImageView v;
        dkImageViewDefaults(&v, &i.img);
        v.mipLevelOffset = std::min(level, i.k.levels - 1), v.mipLevelCount = 1;
        if (i.k.dim != DIM_3D) v.type = DkImageType_2D, v.layerOffset = std::min(slice, i.k.depth - 1), v.layerCount = 1;
        else if (target) v.layerOffset = std::min(slice, std::max(1u, i.k.depth >> level) - 1);
        if (format && !i.k.depth_target) v.format = format_of(format, false).f;
        return v;
    }
    void before_filling() { if (!filled) dkCmdBufBarrier(cmd, DkBarrier_Full, 0), filled = true; }  // (who's still reading what was there)
    void fill(u32 n, u32 level, u32 slice, u32 w, u32 h, const u8 *rows, u32 stride) override {
        const auto f = images.find(n);
        if (f == images.end() || level >= f->second.k.levels || f->second.k.depth_target) return;
        const Image &i = f->second;
        if (i.eighths != 8) {  // (by one of its own size)
            PictureKind k = i.k;
            k.target = false;
            if (const u32 t = picture(k, 8)) fill(t, 0, 0, w, h, rows, stride), copy({t, 0, 0, k.format}, {n, 0, 0, k.format}, k.width, k.height, k.width, k.height), let_go_picture(t);
            return;
        }
        const u32 real_w = std::max(1u, i.k.width >> level), real_h = std::max(1u, i.k.height >> level);
        const bool blocks = format_blocks(i.k.format);
        const u32 ew = std::min(w, blocks ? (real_w + 3) / 4 : real_w), eh = std::min(h, blocks ? (real_h + 3) / 4 : real_h), bytes = format_bits(i.k.format) / 8;
        const Data d = data(ew * eh * bytes, 256);
        if (!d.mem) return;
        filled_bytes += ew * eh * bytes;
        for (u32 y = 0; y < eh; y++) memcpy(d.cpu + y * ew * bytes, rows + y * stride, ew * bytes);
        const DkImageView v = plain_view(i, level, slice);
        const DkCopyBuf b = {d.gpu, ew * bytes, ew * bytes * eh};
        const DkImageRect r = {0, 0, i.k.dim == DIM_3D ? slice : 0, blocks ? std::min(real_w, ew * 4) : ew, blocks ? std::min(real_h, eh * 4) : eh, 1};
        TELL("fill %u.%u.%u, %ux%u\n", n, level, slice, ew, eh);
        before_filling(), dkCmdBufCopyBufferToImage(cmd, &b, &v, &r, 0);
    }
    void let_go_picture(u32 n) override {
        const auto f = images.find(n);
        if (f == images.end()) return;
        for (const u32 v : f->second.views) slots[slot].garbage.push_back({{}, views[v].desc, &heap}), views.erase(v), view_at[v] = {};
        shrunk -= f->second.eighths != 8, slots[slot].garbage.push_back({f->second.place, 0, &heap}), images.erase(f), image_at[n] = nullptr;
        if (targets_have(n)) told_targets = {};
    }
    u32 describe(const DkImageView &v) {
        u32 d = 0;
        if (!free_desc.empty()) d = free_desc.back(), free_desc.pop_back(); else if (next_desc < IMAGES) d = next_desc++;
        if (!d) return LOG("[dk] too many views\n"), 0;
        DkImageDescriptor x;
        return dkImageDescriptorInitialize(&x, &v, false, false), memcpy(&descs[d], &x, sizeof x), fresh = true, d;
    }
    static DkImageView seen(const Image &i, const ViewKind &k) {
        DkImageView v;
        dkImageViewDefaults(&v, &i.img);
        if (i.k.dim != DIM_3D) {
            v.type = k.dim == DIM_CUBE && k.slices >= 6 ? DkImageType_Cubemap : k.dim == DIM_1D_ARRAY || k.dim == DIM_2D_ARRAY || k.dim == DIM_2D_MS_ARRAY ? DkImageType_2DArray : DkImageType_2D;
            v.layerOffset = k.first_slice, v.layerCount = v.type == DkImageType_2DArray ? k.slices : v.type == DkImageType_Cubemap ? 6 : 1;
        }
        v.mipLevelOffset = k.first_level, v.mipLevelCount = std::max(1u, k.levels);
        const Format x = format_of(i.k.depth_target ? i.k.format : k.format, i.k.depth_target);
        v.format = x.f;
        for (u32 c = 0; c < 4; c++) { const u32 s = k.sel >> (3 * c) & 7; v.swizzle[c] = s < 4 ? x.sel[s] : s == 5 ? DkImageSwizzle_One : DkImageSwizzle_Zero; }
        return v;
    }
    u32 view(u32 n, const ViewKind &k) override {
        const auto f = images.find(n);
        if (f == images.end()) return 0;
        const u32 d = describe(seen(f->second, k));
        place(view_at, next) = {d, &f->second};
        return views[next] = {d, n, k}, f->second.views.push_back(next), next++;
    }
    std::map<std::array<u32, 7>, u32> samplers;
    u32 sampler(const u32 *w, const float *border, bool shadow) {
        std::array<u32, 7> key{w[0], w[1], shadow};
        const u32 kind = w[0] >> 22 & 3;
        if (kind == 3) memcpy(&key[3], border, 16);
        auto &l = lately[((key[0] ^ key[1] * 31 ^ key[2]) * 0x9E3779B9u) >> 26];
        if (l.is && l.key == key) return l.n;
        const u32 n = sampler_of(key, w, border, shadow);
        return l = {key, n, true}, n;
    }
    struct { std::array<u32, 7> key; u32 n; bool is; } lately[64]{};
    u32 sampler_of(const std::array<u32, 7> &key, const u32 *w, const float *border, bool shadow) {
        const u32 kind = w[0] >> 22 & 3;
        const auto [f, made] = samplers.try_emplace(key, 0);
        if (!made) return f->second;
        static const DkWrapMode k_wrap[8] = {DkWrapMode_Repeat, DkWrapMode_MirroredRepeat, DkWrapMode_ClampToEdge, DkWrapMode_MirrorClampToEdge, DkWrapMode_Clamp, DkWrapMode_MirrorClamp, DkWrapMode_ClampToBorder, DkWrapMode_MirrorClampToBorder};
        const float fixed[3][4] = {{0, 0, 0, 0}, {0, 0, 0, 1}, {1, 1, 1, 1}};
        DkSampler s;
        dkSamplerDefaults(&s);
        for (u32 k = 0; k < 3; k++) s.wrapMode[k] = k_wrap[w[0] >> 3 * k & 7];
        const u32 mip = w[0] >> 17 & 3;
        s.magFilter = w[0] >> 9 & 1 ? DkFilter_Linear : DkFilter_Nearest, s.minFilter = w[0] >> 12 & 1 ? DkFilter_Linear : DkFilter_Nearest;
        s.mipFilter = mip == 0 ? DkMipFilter_None : mip == 1 ? DkMipFilter_Nearest : DkMipFilter_Linear;
        s.lodClampMin = (w[1] & 0x3FF) / 64.f, s.lodClampMax = (w[1] >> 10 & 0x3FF) / 64.f, s.lodBias = ((s32)w[1] >> 20) / 64.f;
        if ((w[0] >> 9 & 4) || (w[0] >> 12 & 4)) s.maxAnisotropy = 1 << (w[0] >> 19 & 7);
        if (shadow) s.compareEnable = true, s.compareOp = (DkCompareOp)(DkCompareOp_Never + (w[0] >> 26 & 7));
        for (u32 k = 0; k < 4; k++) s.borderColor[k].value_f = kind == 3 ? border[k] : fixed[kind][k];
        return f->second = describe_sampler(s);
    }
    u32 describe_sampler(const DkSampler &s) {
        DkSamplerDescriptor d;
        dkSamplerDescriptorInitialize(&d, &s);
        const u32 n = next_sampler < SAMPLERS ? next_sampler++ : 0;
        return memcpy(&sampler_descs[n], &d, sizeof d), fresh = true, n;
    }

    // ---- programs: by their text's hash, on the card and in the chip's memory
    struct Program { DkShader s{}; bool made = false, good = false; Makers::Part part; std::string text; };
    std::unordered_map<u32, std::unique_ptr<Program>> programs;
    std::vector<Program *> program_at;  // those that can be used, by their numbers
    std::unordered_map<u64, std::vector<u8>> known;  // from the card
    DkMemBlock code = nullptr;
    u32 code_at = 0;
    FILE *pack = nullptr;
    Makers makers;
    void to_card(u64 id, const std::vector<u8> &d) {
        if (!pack) return;
        const u32 n = d.size();
        const u64 sum = fnv(d.data(), n);
        fwrite(&id, 8, 1, pack), fwrite(&sum, 8, 1, pack), fwrite(&n, 4, 1, pack), fwrite(d.data(), 1, n, pack), fflush(pack);
    }
    void open_pack(const std::string &file) {
        if (getenv("FRESH")) return;  // (a test: as if nothing had ever been seen)
        const u64 ours = fnv(uam_id(), strlen(uam_id())) + 2;
        u64 head = 0, id, sum;
        long good = 0;
        u32 n;
        if (FILE *f = open_file(file.c_str(), "rb")) {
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
        LOG("[dk] %zu programs' parts on the card\n", known.size());
    }
    void to_chip(Program &p, const std::vector<u8> &d) {
        p.made = true;
        if (d.size() < 24) return;
        u32 control, size;
        memcpy(&control, d.data() + 8, 4), memcpy(&size, d.data() + 12, 4);
        constexpr u32 CODE = 16 << 20;
        if (!code || code_at + size + DK_SHADER_CODE_UNUSABLE_SIZE > CODE) code = block(CODE, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code), code_at = 0;
        if (!code || control + size > d.size()) return;
        memcpy((u8 *)dkMemBlockGetCpuAddr(code) + code_at, d.data() + control, size);
        DkShaderMaker m;
        dkShaderMakerDefaults(&m, code, code_at), m.control = d.data();
        dkShaderInitialize(&p.s, &m), p.good = dkShaderIsValid(&p.s);
        code_at += up(size, DK_SHADER_CODE_ALIGNMENT);
        dkCmdBufBarrier(cmd, DkBarrier_None, DkInvalidateFlags_Shader);
    }
    std::unordered_map<u64, u32> same;  // by what they say: games have many copies of each of theirs, about eight
    u32 add(int kind, std::string text) {
        const u64 id = fnv(text.data(), text.size(), kind ? kind : 2);
        if (const auto s = same.find(id); s != same.end()) return s->second;
        same[id] = next;
        auto p = std::make_unique<Program>();
        p->part.kind = kind, p->part.text = std::move(text), p->part.id = id;
        if (laps > 1) p->text = p->part.text;
        if (const auto k = known.find(p->part.id); k != known.end()) to_chip(*p, k->second), p->part.text = {};
        else makers.ask(&p->part);
        return programs[next] = std::move(p), next++;
    }
    // What each of the game's own became, by all that its text depends on: another time it needn't be written, some ms of each, only to find what's known
    struct Became {
        u64 key, id; u32 stage, blocks[16], constants, outputs; u8 discards, count; Shader::Tex textures[24]; u32 sum;
        u32 right() const { return fnv(this, offsetof(Became, sum)); }
    };
    std::unordered_map<u64, Became> became;
    std::vector<Became> owed;  // to the card
    std::string became_file;
    struct Writing { NxThread t; std::vector<Became> what; std::string file; } *writing = nullptr;
    void open_became(const std::string &file) {
        if (getenv("FRESH")) return;
        const std::string how = std::string(uam_id()) + shader_texts() + __DATE__ __TIME__;  // (with another build they may be written otherwise)
        const u64 ours = fnv(how.data(), how.size());
        became_file = file;
        u64 head = 0;
        Became b;
        size_t good = 0;
        FILE *f = open_file(file.c_str(), "rb");
        if (f && fread(&head, 8, 1, f) == 1 && head == ours) for (good = 8; fread(&b, sizeof b, 1, f) == 1 && b.sum == b.right(); good += sizeof b) became[b.key] = b;
        if (f) fclose(f);
        if (!good) { if ((f = fopen(file.c_str(), "wb"))) fwrite(&ours, 8, 1, f), fclose(f); }
        else truncate(file.c_str(), good);  // (an end cut short goes)
    }
    void close_writing() { if (writing) threadWaitForExit(&writing->t), threadClose(&writing->t), delete writing, writing = nullptr; }
    void write_owed(bool now) {  // by a thread of its own: the card takes its time
        if (owed.empty() || became_file.empty()) return;
        close_writing(), writing = new Writing{{}, std::move(owed), became_file}, owed = {};
        const auto go = [](void *p) { Writing &w = *(Writing *)p; if (FILE *f = fopen(w.file.c_str(), "ab")) fwrite(w.what.data(), sizeof(Became), w.what.size(), f), fclose(f); };
        if (!now && R_SUCCEEDED(threadCreate(&writing->t, go, writing, nullptr, 0x4000, 0x3B, 2))) return void(threadStart(&writing->t));
        go(writing), delete writing, writing = nullptr;
    }
    u32 program_known(u64 key, Shader &s) override {
        const auto f = became.find(key);
        if (f == became.end() || laps > 1) return 0;
        const Became &b = f->second;
        u32 n = 0;
        if (const auto x = same.find(b.id); x != same.end()) n = x->second;
        else if (const auto k = known.find(b.id); k != known.end()) {
            auto p = std::make_unique<Program>();
            p->part.kind = b.stage == STAGE_VS ? 1 : b.stage == STAGE_GS ? 4 : 0, p->part.id = b.id, to_chip(*p, k->second);
            same[b.id] = next, programs[next] = std::move(p), n = next++;
        }
        if (n) s.stage = b.stage, memcpy(s.blocks, b.blocks, sizeof b.blocks), s.constants = b.constants, s.outputs = b.outputs, s.discards = b.discards, s.textures.assign(b.textures, b.textures + b.count);
        return n;
    }
    void keep_became(u64 key, u32 n, const Shader &s) {
        if (!n || !s.wrong.empty() || s.textures.size() > std::size(Became{}.textures) || became.contains(key)) return;
        Became b;
        memset((void *)&b, 0, sizeof b);
        b.key = key, b.id = programs[n]->part.id, b.stage = s.stage, memcpy(b.blocks, s.blocks, sizeof b.blocks), b.constants = s.constants, b.outputs = s.outputs, b.discards = s.discards, b.count = s.textures.size();
        std::copy(s.textures.begin(), s.textures.end(), b.textures), b.sum = b.right(), became[key] = b, owed.push_back(b);
    }
    u32 program(const Shader &s, u64 key) override {
        std::string t = k_head;
        u32 mask = s.constants ? 1 << 15 : 0;
        for (u32 k = 0; k < 15; k++) mask |= (s.blocks[k] != 0) << k;
        const Places p(mask);
        const auto put = [&](const char *was, const std::string &is) { t.replace(t.find(was), strlen(was), is); };
        if (p.registers != REGISTERS) put(PLACE, "n == 15 ? " + std::to_string(p.registers) + " : n");
        if (p.ours != 14) put("binding = 14", "binding = " + std::to_string(p.ours));
        for (const auto &h : k_helpers) if (s.glsl.find(h.name) != std::string::npos) t += h.text;
        const u32 n = add(s.stage == STAGE_VS ? 1 : s.stage == STAGE_GS ? 4 : 0, t + s.glsl);
        return keep_became(key, n, s), n;
    }
    bool ready(u32 n) override {
        if (n < program_at.size() && program_at[n]) return true;
        const auto f = programs.find(n); return f != programs.end() && (f->second->made || makers.done(&f->second->part));
    }
    const Program *use(u32 n) {
        if (n < program_at.size() && program_at[n]) return program_at[n];
        const auto f = programs.find(n);
        if (f == programs.end()) return nullptr;
        Program &p = *f->second;
        if (!p.made) {
            const u64 t0 = armGetSystemTick();
            TELL("program %u, kind %d, %zu letters\n", n, p.part.kind, p.part.text.size());
            makers.finish(&p.part);
            TELL("made: %zu bytes\n", p.part.code.size());
            if (p.part.code.empty()) LOG("[dk] a program can't be made:\n%.3000s\n", p.part.text.c_str());
            else to_card(p.part.id, p.part.code);
            to_chip(p, p.part.code), p.part.text = {}, p.part.code = {};
            times.compiled++, times.compiling += armGetSystemTick() - t0;
        }
        if (p.good) place(program_at, n) = &p;
        return p.good ? &p : nullptr;
    }

    // ---- what's told only when it changes
    struct Targets { u32 key[20]{}; bool operator==(const Targets &) const = default; } told_targets;
    bool targets_have(u32 n) const { for (u32 k = 0; k < 9; k++) if (told_targets.key[2 * k] == n) return true; return false; }
    template <class T> struct Told { T v; bool is = false; bool change(const T &x) { if (is && !memcmp(&v, &x, sizeof x)) return false; return memcpy(&v, &x, sizeof x), is = true; } };
    Told<DkRasterizerState> t_raster;
    Told<DkDepthStencilState> t_depth;
    Told<std::array<u32, 3>> t_stencil, t_bias;
    Told<DkColorState> t_color;
    Told<std::array<DkBlendState, 8>> t_blend;
    Told<u32> t_masks, t_restart, t_point;
    Told<DkViewport> t_view;
    Told<DkScissor> t_scissor;
    Told<std::array<float, 4>> t_const;
    Told<std::array<u32, 3>> t_programs;
    Told<std::array<DkVtxAttribState, 16>> t_attributes;
    Told<std::array<DkVtxBufferState, 16>> t_strides;
    Told<std::array<DkBufExtents, 16>> t_vertices;
    Told<std::array<u32, 16>> t_textures[3];
    Told<DkBufExtents> t_blocks[3][16];
    Told<bool> t_turned;
    Told<std::array<u32, 11>> r_colours;  // and the registers those come from: the same ones are the same states
    Told<std::array<u32, 4>> r_depth;
    Told<std::array<u32, 3>> r_faces;
    u64 t_layout = 0;
    void ours() { r_colours.is = r_depth.is = r_faces.is = false, t_layout = 0; }
    void forget() {
        told_targets = {}, ours();
        t_raster.is = t_depth.is = t_stencil.is = t_bias.is = t_color.is = t_blend.is = t_masks.is = t_restart.is = t_point.is = t_view.is = t_scissor.is = t_const.is = t_programs.is = false;
        t_attributes.is = t_strides.is = t_vertices.is = t_turned.is = false;
        for (u32 n = 0; n < 3; n++) { t_textures[n].is = false; for (auto &b : t_blocks[n]) b.is = false; }
    }
    void targets(const Drawing::To *color, u32 n, const Drawing::To &depth) {
        Targets t;
        for (u32 k = 0; k < n; k++) if (color[k].picture) t.key[2 * k] = color[k].picture, t.key[2 * k + 1] = 1u << 31 | color[k].level | color[k].slice << 4 | color[k].format << 18;
        t.key[16] = depth.picture, t.key[17] = depth.level | depth.slice << 4;
        for (u32 k = 0; k < 9; k++) if (t.key[2 * k]) if (Image *const i = image(t.key[2 * k])) i->wrote = now;
        if (t == told_targets) return;
        told_targets = t;
        DkImageView v[9];
        const DkImageView *p[8]{};
        u32 count = 0;
        for (u32 k = 0; k < n; k++) if (color[k].picture) if (const auto f = images.find(color[k].picture); f != images.end()) v[k] = plain_view(f->second, color[k].level, color[k].slice, color[k].format, true), p[k] = &v[k], count = k + 1;
        for (u32 k = 0; k < count; k++) if (!p[k]) { for (u32 j = 0; j < count; j++) if (p[j]) { p[k] = p[j]; break; } }  // (one that isn't there isn't written: its mask is 0)
        const auto z = depth.picture ? images.find(depth.picture) : images.end();
        if (z != images.end()) v[8] = plain_view(z->second, depth.level, depth.slice);
        if (laps) {
            const auto f = count && color[0].picture ? images.find(color[0].picture) : z;
            if (f != images.end()) lap((u64)std::max(1u, f->second.k.width >> (count ? color[0].level : depth.level)) << 48 | (u64)std::max(1u, f->second.k.height >> (count ? color[0].level : depth.level)) << 32 | (u64)(count ? color[0].format : 0x80E) << 16 | (count << 4) | (count ? z != images.end() : 2));
        }
        dkCmdBufBindRenderTargets(cmd, p, count, z != images.end() ? &v[8] : nullptr);
    }
    void settle() {  // before something is read
        if (filled) dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors), filled = fresh = false, settled = now++;
        else if (fresh) dkCmdBufBarrier(cmd, DkBarrier_None, DkInvalidateFlags_Descriptors), fresh = false;
    }
    void read(const Image &i) { if (i.wrote > settled) dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image), settled = now++; }
    void viewport(const DkViewport &v) { if (t_view.change(v)) dkCmdBufSetViewports(cmd, 0, &v, 1); }
    void scissor(const DkScissor &s) { if (t_scissor.change(s)) dkCmdBufSetScissors(cmd, 0, &s, 1); }
    void turned(bool on) {  // (a picture upside down)
        if (!t_turned.change(on)) return;
        const DkViewportSwizzle s = {DkSwizzle_PositiveX, on ? DkSwizzle_NegativeY : DkSwizzle_PositiveY, DkSwizzle_PositiveZ, DkSwizzle_PositiveW};
        dkCmdBufSetViewportSwizzles(cmd, 0, &s, 1);
    }
    void masks(u32 m) { if (t_masks.change(m)) { const DkColorWriteState s = {m}; dkCmdBufBindColorWriteState(cmd, &s); } }
    void clear(const Drawing::To &color, const Drawing::To &depth, u32 what, const float *c, float z, u32 stencil) override {
        static const Drawing::To none{};
        const auto whole = [&](const Drawing::To &t) { if (const auto f = images.find(t.picture); f != images.end()) scissor({0, 0, std::max(1u, f->second.k.width >> t.level), std::max(1u, f->second.k.height >> t.level)}); };
        TELL("clear %u: picture %u.%u.%u, depth %u\n", what, color.picture, color.level, color.slice, depth.picture);
        if (what & 4) {
            targets(&color, 1, none), whole(color);
            const u32 kind = color.format >> 8 & 15;
            float v[4] = {c[0], c[1], c[2], c[3]};
            if (kind == 1 || kind == 3) for (float &x : v) x = std::bit_cast<float>((s32)x);
            dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, v);
        }
        if (what & 3) targets(nullptr, 0, depth), whole(depth), dkCmdBufClearDepthStencil(cmd, what & 1, z, what & 2 ? 255 : 0, stencil);
    }

    // ---- passes of our own
    u32 v_full = 0, f_show = 0, f_over = 0, f_copy = 0, f_depth = 0, s_linear = 0, s_nearest = 0;
    void pass(u32 fragment, u32 desc, u32 samp, bool blended = false) {  // on what's bound, where the viewport is
        const Program *v = use(v_full), *f = use(fragment);
        if (!v || !f) return;
        ours();
        const DkShader *s[2] = {&v->s, &f->s};
        if (t_programs.change({v_full, fragment, 0})) dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, s, 2);
        DkRasterizerState r;
        dkRasterizerStateDefaults(&r), r.cullMode = DkFace_None;
        if (t_raster.change(r)) dkCmdBufBindRasterizerState(cmd, &r);
        DkDepthStencilState z;
        dkDepthStencilStateDefaults(&z), z.depthTestEnable = z.depthWriteEnable = fragment == f_depth, z.depthCompareOp = DkCompareOp_Always;
        if (t_depth.change(z)) dkCmdBufBindDepthStencilState(cmd, &z);
        DkColorState c;
        dkColorStateDefaults(&c), c.blendEnableMask = blended;
        if (t_color.change(c)) dkCmdBufBindColorState(cmd, &c);
        if (blended) {
            std::array<DkBlendState, 8> b;
            for (DkBlendState &x : b) dkBlendStateDefaults(&x), dkBlendStateSetFactors(&x, DkBlendFactor_One, DkBlendFactor_InvSrcAlpha, DkBlendFactor_One, DkBlendFactor_InvSrcAlpha);
            if (t_blend.change(b)) dkCmdBufBindBlendStates(cmd, 0, b.data(), 8);
        }
        masks(0xF), turned(false);
        const std::array<DkVtxAttribState, 16> a{};
        if (t_attributes.change(a)) dkCmdBufBindVtxAttribState(cmd, nullptr, 0);
        t_attributes.is = t_strides.is = t_vertices.is = false, dkCmdBufBindVtxBufferState(cmd, nullptr, 0);
        settle();
        dkCmdBufBindTexture(cmd, DkStage_Fragment, 0, dkMakeTextureHandle(desc, samp)), t_textures[1].is = false;
        dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
    }
    std::map<std::array<u32, 5>, u32> plain;  // views of our own of a picture's level and slice
    u32 plain_desc(const Drawing::To &a, u32 format) {
        ViewKind k{DIM_2D, format, 0 | 1 << 3 | 2 << 6 | 3 << 9, a.level, 1, a.slice, 1};
        const std::array<u32, 5> key{a.picture, format, a.level, a.slice, 0};
        if (const auto f = plain.find(key); f != plain.end()) { if (views.contains(f->second)) return views[f->second].desc; plain.erase(f); }
        const u32 v = view(a.picture, k);
        return v ? views[plain[key] = v].desc : 0;
    }
    void copy(const Drawing::To &a, const Drawing::To &b, u32 aw, u32 ah, u32 bw, u32 bh) override {
        const auto p = images.find(a.picture), q = images.find(b.picture);
        if (p == images.end() || q == images.end() || p->second.k.depth_target != q->second.k.depth_target) return;
        const Drawing::To none{};
        TELL("copy %u.%u.%u to %u.%u.%u, %ux%u to %ux%u\n", a.picture, a.level, a.slice, b.picture, b.level, b.slice, aw, ah, bw, bh);
        read(p->second);
        if (p->second.k.depth_target) targets(nullptr, 0, b); else targets(&b, 1, none);
        const u32 from = p->second.eighths, to = q->second.eighths;
        bw = bw * to / 8, bh = bh * to / 8;
        viewport({0, 0, (float)bw, (float)bh, 0, 1}), scissor({0, 0, bw, bh});
        pass(p->second.k.depth_target ? f_depth : f_copy, plain_desc(a, a.format), aw * from / 8 == bw && ah * from / 8 == bh ? s_nearest : s_linear);
    }

    // ---- the screens' pictures, and the console's own
    struct Own { DkImage img; Part place; u32 w = 0, h = 0, desc = 0; } screen[2], note[3], shown[SCREENS];
    void make_own(Own &o, u32 w, u32 h, u32 flags) {
        drop(o);
        if (!make_image(dev, heap, o.img, o.place, DkImageType_2D, w, h, 1, 1, DkImageFormat_RGBA8_Unorm, flags)) return;
        DkImageView v;
        dkImageViewDefaults(&v, &o.img), o.w = w, o.h = h, o.desc = describe(v);
    }
    void drop(Own &o) { if (o.w) slots[slot].garbage.push_back({o.place, o.desc, &heap}); o.w = 0; }
    void on_own(const Own &o, bool light = false) {
        DkImageView v;
        dkImageViewDefaults(&v, &o.img);
        if (light) v.format = DkImageFormat_RGBA8_Unorm_sRGB;
        dkCmdBufBindRenderTarget(cmd, &v, nullptr), told_targets = {}, told_targets.key[18] = ++own_count;
    }
    u32 own_count = 0;
    u64 work_from = 0, rest_from = 0, waited_from = 0, filled_bytes = 0;
    float last_chip = 0;
    u32 drawings_from = 0, compiled_from = 0;
    u32 seen() override {
        const auto on = [&](u32 k) { return layout.on[k] || (sharing && there.on[k]); };
        return on(0) | on(1) << 1 | (layout.on[0] && layout.on[1] && layout.box[1].w > layout.box[0].w ? 4 : 0);
    }
    void scan(u32 which, const Drawing::To &a, u32 w, u32 h, bool light) override {
        const auto p = images.find(a.picture);
        if (p == images.end() || p->second.k.depth_target || !(layout.on[which] || (sharing && there.on[which]))) return;
        Own &o = screen[which];
        TELL("scan %u: picture %u, %ux%u\n", which, a.picture, w, h);
        if (o.w != w || o.h != h) make_own(o, w, h, DkImageFlags_UsageRender | DkImageFlags_HwCompression);
        if (!o.w) return;
        read(p->second), on_own(o, light), viewport({0, 0, (float)w, (float)h, 0, 1}), scissor({0, 0, w, h});
        // (one kept as sRGB into another that isn't: as it's kept, for the screen turns it into light)
        pass(f_copy, plain_desc(a, (a.format >> 8 & 15) == 4 && !light ? a.format & 63 : a.format), p->second.eighths == 8 ? s_nearest : s_linear), now++;
    }
    void put_note(u32 k, const u8 *rgba, u32 w, u32 h, bool whole) override {
        Own &o = note[k];
        note_whole[k] = whole;
        w ? fill_own(o, (const u32 *)rgba, w, h) : drop(o);
    }
    bool note_whole[3]{};
    void fill_own(Own &o, const u32 *rgba, u32 w, u32 h) {
        if (o.w != w || o.h != h) make_own(o, w, h, 0);
        if (!o.w) return;
        const DkCopyBuf b = {put(rgba, 4 * w * h, 256), 0, 0};
        const DkImageRect r = {0, 0, 0, w, h, 1};
        DkImageView v;
        dkImageViewDefaults(&v, &o.img), before_filling(), dkCmdBufCopyBufferToImage(cmd, &b, &v, &r, 0);
    }
    void screens(const ScreenLayout &l, float kx, float ky) {
        for (u32 j = 0; j < 2; j++) {
            const u32 k = j ^ (l.top == 0);  // (the one on top goes last)
            const ScreenBox &b = l.box[k];
            if (!l.on[k] || !screen[k].w || b.w <= 0) continue;
            viewport({b.x * kx, b.y * ky, b.w * kx, b.h * ky, 0, 1}), pass(f_show, screen[k].desc, s_linear);
        }
    }
    void finger(const ScreenLayout &l, float r, float kx, float ky) {
        if (l.pointing) viewport({(l.finger[0] - r) * kx, (l.finger[1] - r) * ky, 2 * r * kx, 2 * r * ky, 0, 1}), pass(f_over, dot.desc, s_linear, true);
    }
    // The same for another console: drawn once more at the size it takes, narrower than it's seen, and read when the chip is done with it, some pictures later
    struct { Own to; DkMemBlock mem = nullptr; DkFence fence; bool busy = false; } shared;
    void share() {
        constexpr u32 W = Sharing::W, H = Sharing::H;
        if (shared.busy) {
            if (dkFenceWait(&shared.fence, 0) != DkResult_Success) return;
            shared.busy = false, dkMemBlockFlushCpuCache(shared.mem, 0, 4 * W * H);
            sharing->give((const u8 *)dkMemBlockGetCpuAddr(shared.mem), false);  // (it copies it: this one can be drawn on again)
        }
        if (!(there.on[0] || there.on[1]) || !sharing->wants(true)) return;
        if (!shared.mem) shared.mem = block(4 * W * H, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached), make_own(shared.to, W, H, DkImageFlags_UsageRender);
        if (!shared.mem || !shared.to.w) return sharing->give(nullptr, false);
        const float dark[4] = {0, 0, 0, 1};
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image), on_own(shared.to), scissor({0, 0, W, H}), dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, dark);
        screens(there, W / 1280.f, H / 720.f), finger(there, 21, W / 1280.f, H / 720.f);
        DkImageView v;
        dkImageViewDefaults(&v, &shared.to.img);
        const DkImageRect r = {0, 0, 0, W, H, 1};
        const DkCopyBuf b = {dkMemBlockGetGpuAddr(shared.mem), 0, 0};
        dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image), dkCmdBufCopyImageToBuffer(cmd, &v, &r, &b, 0), dkCmdBufSignalFence(cmd, &shared.fence, true), shared.busy = true;
    }
    u32 crop_w = 0, crop_h = 0, turns = 1;
    void swap() override {
        TELL("swap\n");
        if (sharing) share();
        submit();  // (the chip goes on while a place on the screen is waited for)
        if (turns != g_vsync) dkSwapchainSetSwapInterval(chain, turns = g_vsync), LOG("[dk] %s\n", turns ? "each picture waits for its turn" : "the last picture is what's shown");
        const u64 t0 = armGetSystemTick();
        const int n = dkQueueAcquireImage(queue, chain);
        times.waited += armGetSystemTick() - t0;
        const u32 sw = std::min(layout.w, SCREEN_W), sh = std::min(layout.h, SCREEN_H);
        if (sw != crop_w || sh != crop_h) crop_w = sw, crop_h = sh, dkSwapchainSetCrop(chain, 0, 0, sw, sh);
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image), settled = now++;
        if (laps) lap((u64)sw << 48 | (u64)sh << 32 | 4);
        on_own(shown[n]), scissor({0, 0, sw, sh});
        const float dark[4] = {0, 0, 0, 1};
        dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, dark);
        screens(layout, 1, 1);
        if (sheet) {
            u32 at = 0;
            static bool told;
            for (const Drawn &x : drawn_now()) for (u32 k = 0; k < x.depth && k < 4 && at < 36; k++, at++) {
                if (!told) LOG("[sheet] %u: %08x %ux%u format %03x slice %u\n", at, x.image, x.width, x.height, x.format, k);
                viewport({at % 6 * sw / 6.f, at / 6 * sh / 6.f, sw / 6.f - 4, sh / 6.f - 4, 0, 1}), pass(f_show, plain_desc({x.host, 0, k, x.format}, x.format), s_nearest);
            }
            told = at;
        }
        finger(layout, sw / 60.f, 1, 1);
        for (u32 k = 3; k--;) if (const Own &o = note[k]; o.w) {
            viewport(note_whole[k] ? DkViewport{0, 0, (float)sw, (float)sh, 0, 1} : DkViewport{k == 2 ? sw - 16.f - o.w : 16.f, k ? sh - 16.f - o.h : 24.f, (float)o.w, (float)o.h, 0, 1});
            pass(f_over, o.desc, note_whole[k] ? s_linear : s_nearest, true);
        }
        if (laps) lap(8);
        // (its own work, too: what's passed but for its rest, and for waiting for the chip and the screen)
        const u64 now0 = armGetSystemTick(), rest = (rests ? rests->load(std::memory_order_relaxed) : 0) + times.waited;
        if (const auto ms = [](u64 t) { return armTicksToNs(t) / 1e6; }; slow && ms(now0 - work_from) > slow)
            LOG("[slow] picture %u: %.1f ms, %.1f of them with nothing to paint, %.1f waiting for the chip or the screen; %u drawings, %.2f MB of pictures, %u programs; the chip's last %.1f\n", times.pictures, ms(now0 - work_from),
                ms(rest - rest_from - (times.waited - waited_from)), ms(times.waited - waited_from), times.drawings - drawings_from, filled_bytes / 1048576.0, times.compiled - compiled_from, last_chip);
        waited_from = times.waited, drawings_from = times.drawings, compiled_from = times.compiled, filled_bytes = 0;
        slots[slot].less = less, slots[slot].work = armTicksToNs(now0 - work_from - (rest - rest_from)) / 1e6f, work_from = now0, rest_from = rest;
        slots[slot].busy = true, submit(&slots[slot].fence), dkQueuePresentImage(queue, chain, n);
        if (static bool said; !said && dkQueueIsInErrorState(queue)) said = true, LOG("[dk] the chip refused something\n");
        if (times.pictures % 256 == 0) write_owed(false);
        times.pictures++, times.images_mb = heap.used >> 20, times.vertices_mb = lasting.used >> 20;
        next_slot();
        if (size.cleared()) {
            small = size.now;
            std::vector<u32> those;
            for (const auto &[n, i] : images) if (may_shrink(i.k) && !i.whole) those.push_back(n);
            for (const u32 n : those) sized(n, small);
        }
    }
    // In how many fields the program wants each picture. One says two and doesn't wait for them: by how many it gives, then, if they're more
    u32 asks_for() {
        if (++in_half == 1) half_from = armGetSystemTick();
        else if (const u64 took = armGetSystemTick() - half_from; took > armGetSystemTickFreq() / 2) apart_by = 60.f * took / armGetSystemTickFreq() / (in_half - 1), in_half = 0;
        return std::max(1u, std::min(fields_a_picture(), (u32)(apart_by + .25f)));
    }
    u32 in_half = 0;
    float apart_by = 1;
    u64 half_from = 0;
    u64 asked_at = 0;  // when each picture would be done if all were in time: the size goes by what they take, and not by how many there are

    bool look(u32 which, std::vector<u8> &rgba, u32 &w, u32 &h) override {
        const Own &o = screen[which];
        if (!o.w) return false;
        // (through one that isn't compressed: the copier doesn't undo that)
        Own plain;
        make_own(plain, w = o.w, h = o.h, DkImageFlags_UsageRender);
        const DkMemBlock to = plain.w ? block(4 * w * h, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached) : nullptr;
        if (!to) return false;
        const float dark[4] = {0, 0, 0, 1};
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image), on_own(plain), scissor({0, 0, w, h}), dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, dark);
        viewport({0, 0, (float)w, (float)h, 0, 1}), pass(f_show, o.desc, s_nearest);
        DkImageView v;
        dkImageViewDefaults(&v, &plain.img);
        const DkImageRect r = {0, 0, 0, w, h, 1};
        const DkCopyBuf b = {dkMemBlockGetGpuAddr(to), 0, 0};
        dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image), dkCmdBufCopyImageToBuffer(cmd, &v, &r, &b, 0);
        submit(), dkQueueWaitIdle(queue);
        rgba.resize(4 * w * h), memcpy(rgba.data(), dkMemBlockGetCpuAddr(to), rgba.size());
        return !dkQueueIsInErrorState(queue);
    }

    // ---- a drawing
    static bool input(DkVtxAttribState &a, const Drawing::Input &i) {
        static const struct { DkVtxAttribSize size; bool real; } f[20] = {
            {DkVtxAttribSize_1x8, false}, {DkVtxAttribSize_1x8, false}, {DkVtxAttribSize_1x16, false}, {DkVtxAttribSize_1x16, true}, {DkVtxAttribSize_2x8, false}, {DkVtxAttribSize_1x32, false}, {DkVtxAttribSize_1x32, true},
            {DkVtxAttribSize_2x16, false}, {DkVtxAttribSize_2x16, true}, {DkVtxAttribSize_11_11_10, true}, {DkVtxAttribSize_4x8, false}, {DkVtxAttribSize_10_10_10_2, false}, {DkVtxAttribSize_2x32, false},
            {DkVtxAttribSize_2x32, true}, {DkVtxAttribSize_4x16, false}, {DkVtxAttribSize_4x16, true}, {DkVtxAttribSize_3x32, false}, {DkVtxAttribSize_3x32, true}, {DkVtxAttribSize_4x32, false}, {DkVtxAttribSize_4x32, true}};
        const u32 kind = i.format >> 8 & 15, which = std::min(19u, i.format & 63);
        const bool sign = kind & 2;
        a.isFixed = 0, a.bufferId = i.buffer, a.offset = i.offset, a.size = f[which].size;
        a.type = f[which].real ? DkVtxAttribType_Float : attribute_is_int(i.format) ? (sign ? DkVtxAttribType_Sint : DkVtxAttribType_Uint) : kind & 8 ? (sign ? DkVtxAttribType_Sscaled : DkVtxAttribType_Uscaled) : sign ? DkVtxAttribType_Snorm : DkVtxAttribType_Unorm;
        return true;
    }
    void draw(const Drawing &d) override {
        const u32 *const r = d.chip->context;
        const auto real = [&](u32 k) { return std::bit_cast<float>(r[k]); };
        const Program *const v = use(d.programs[0]), *const p = use(d.programs[1]), *const between = d.programs[2] ? use(d.programs[2]) : nullptr;
        if (!v || !p || (d.programs[2] && !between)) return;
        if (laps > 1) lap(1ull << 63 | (u64)d.programs[0] << 32 | d.programs[1]);
        TELL("draw: programs %u %u %u, mode %u, %u of %u, on %u and %u, textures %u %u, buffers %x\n", d.programs[0], d.programs[1], d.programs[2], d.mode, d.count, d.instances, d.color[0].picture, d.depth.picture, d.texture_count[0], d.texture_count[1], d.buffer_mask);
        if (++drawn > 300) submit();
        // what they read, first of all: what was drawn has to be there
        u32 eighths = 8;
        if (shrunk) {
            const auto view_of = [&](u32 v) { return v < view_at.size() ? view_at[v].of : nullptr; };
            for (u32 n = 0; n < 3; n++) for (u32 k = 0; k < d.texture_count[n]; k++) if (const auto &t = d.textures[n][k]; t.points) if (const Image *const i = view_of(t.view); i && i->eighths != 8) whole(views[t.view].of, "a program asks for its points");
            // (a larger one among them is left as it is: what's drawn is as large as the smallest, and in a corner of that one. A program forgets to take it away)
            u32 seen_sizes = 0;
            const auto all = [&](auto f) {
                const auto one = [&](const Drawing::To &t) { if (const Image *const i = image(t.picture); i && std::max(1u, i->k.width >> t.level) == d.width && std::max(1u, i->k.height >> t.level) == d.height) f(t.picture, *i); };
                for (const auto &t : d.color) if (t.picture) one(t);
                if (d.depth.picture) one(d.depth);
            };
            all([&](u32, const Image &i) { seen_sizes |= 1 << i.eighths, eighths = i.eighths; });
            if (seen_sizes & (seen_sizes - 1)) all([&](u32 n, const Image &) { whole(n, "it's drawn on with another that isn't"); }), eighths = 8;
        }
        const float part = eighths / 8.f;
        settle();
        static const DkStage k_stage[3] = {DkStage_Vertex, DkStage_Fragment, DkStage_Geometry};
        std::array<u32, 16> handles[3]{};
        for (u32 n = 0; n < 3; n++) for (u32 k = 0; k < d.texture_count[n]; k++) {
            const auto &t = d.textures[n][k];
            const Quick f = t.view < view_at.size() ? view_at[t.view] : Quick{};
            const u32 s = sampler(t.sampler, t.border, t.shadow);
            if (f.of) read(*f.of);
            handles[n][k] = dkMakeTextureHandle(f.of ? f.desc : black.desc, s);
        }
        settle();
        for (u32 n = 0; n < 3; n++) if (d.texture_count[n] && t_textures[n].change(handles[n])) dkCmdBufBindTextures(cmd, k_stage[n], 0, handles[n].data(), d.texture_count[n]);
        for (u32 n = 0; n < 3; n++) for (u32 k = 0; k < 16; k++) if (d.block_mask[n] >> k & 1) {
            const DkBufExtents b = {address(d.blocks[n][k].at, lasting), std::min(up(d.blocks[n][k].size, 256), 0x10000u)};
            const u32 at = Places(d.block_mask[n]).of(k);
            if (t_blocks[n][at].change(b)) dkCmdBufBindUniformBuffers(cmd, k_stage[n], at, &b, 1);
        }
        if (d.uses_alpha) { const float a[4] = {d.alpha, 1 / part}; const DkBufExtents b = {put(a, 16, 256), 256}; const u32 at = Places(d.block_mask[1]).ours; dkCmdBufBindUniformBuffers(cmd, DkStage_Fragment, at, &b, 1), t_blocks[1][at].is = false; }
        if (t_programs.change({d.programs[0], d.programs[1], d.programs[2]})) { const DkShader *s[3] = {&v->s, &p->s, between ? &between->s : nullptr}; dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, s, between ? 3 : 2); }
        targets(d.color, 8, d.depth);
        // where
        const float sx = real(R_VIEW), ox = real(R_VIEW + 1), sy = real(R_VIEW + 2), oy = real(R_VIEW + 3), sz = real(R_VIEW + 4), oz = real(R_VIEW + 5);
        viewport({(ox - sx) * part, (oy - std::abs(sy)) * part, 2 * sx * part, 2 * std::abs(sy) * part, std::clamp(oz - sz, 0.f, 1.f), std::clamp(oz + sz, 0.f, 1.f)}), turned(sy > 0);
        const u32 a = r[R_SCISSOR_TL], b = r[R_SCISSOR_BR], x0 = a & 0x7FFF, y0 = a >> 16 & 0x7FFF, x1 = std::min(b & 0x7FFF, d.width), y1 = std::min(b >> 16 & 0x7FFF, d.height);
        if (x1 <= x0 || y1 <= y0) return;
        if (eighths == 8) scissor({x0, y0, x1 - x0, y1 - y0});
        else { const u32 x = x0 * eighths / 8, y = y0 * eighths / 8; scissor({x, y, (x1 * eighths + 7) / 8 - x, (y1 * eighths + 7) / 8 - y}); }
        // colours
        const u32 control = r[R_COLOR_CONTROL], mask = r[R_TARGET_MASK] & r[R_SHADER_MASK];
        static const DkBlendFactor k_factor[32] = {DkBlendFactor_Zero, DkBlendFactor_One, DkBlendFactor_SrcColor, DkBlendFactor_InvSrcColor, DkBlendFactor_SrcAlpha, DkBlendFactor_InvSrcAlpha, DkBlendFactor_DstAlpha,
            DkBlendFactor_InvDstAlpha, DkBlendFactor_DstColor, DkBlendFactor_InvDstColor, DkBlendFactor_SrcAlphaSaturate, DkBlendFactor_SrcAlpha, DkBlendFactor_InvSrcAlpha, DkBlendFactor_ConstColor, DkBlendFactor_InvConstColor,
            DkBlendFactor_Src1Color, DkBlendFactor_InvSrc1Color, DkBlendFactor_Src1Alpha, DkBlendFactor_InvSrc1Alpha, DkBlendFactor_ConstAlpha, DkBlendFactor_InvConstAlpha, DkBlendFactor_One, DkBlendFactor_One, DkBlendFactor_One,
            DkBlendFactor_One, DkBlendFactor_One, DkBlendFactor_One, DkBlendFactor_One, DkBlendFactor_One, DkBlendFactor_One, DkBlendFactor_One, DkBlendFactor_One};
        static const DkBlendOp k_op[8] = {DkBlendOp_Add, DkBlendOp_Sub, DkBlendOp_Min, DkBlendOp_Max, DkBlendOp_RevSub, DkBlendOp_Add, DkBlendOp_Add, DkBlendOp_Add};
        std::array<u32, 11> colours{control & 0xFF80, mask, 0};
        for (u32 k = 0; k < 8; k++) colours[2] |= (d.color[k].picture != 0) << k, colours[3 + k] = r[R_BLEND + k];
        if (r_colours.change(colours)) {
            u32 written = 0, blending = 0;
            std::array<DkBlendState, 8> bs;
            for (u32 k = 0; k < 8; k++) {
                dkBlendStateDefaults(&bs[k]);
                if (!d.color[k].picture) continue;
                written |= (mask >> 4 * k & 15) << 4 * k;
                if (!(control >> (8 + k) & 1)) continue;
                const u32 bl = r[R_BLEND + (control >> 7 & 1 ? k : 0)];
                const bool apart = bl >> 29 & 1;
                blending |= 1 << k;
                dkBlendStateSetOps(&bs[k], k_op[bl >> 5 & 7], k_op[(apart ? bl >> 21 : bl >> 5) & 7]);
                dkBlendStateSetFactors(&bs[k], k_factor[bl & 31], k_factor[bl >> 8 & 31], k_factor[(apart ? bl >> 16 : bl) & 31], k_factor[(apart ? bl >> 24 : bl >> 8) & 31]);
            }
            masks(written);
            DkColorState cs;
            dkColorStateDefaults(&cs), cs.blendEnableMask = blending;
            if (t_color.change(cs)) dkCmdBufBindColorState(cmd, &cs);
            if (blending) {
                if (t_blend.change(bs)) dkCmdBufBindBlendStates(cmd, 0, bs.data(), 8);
            }
        }
        if (const std::array<float, 4> c = {real(R_BLEND_COLOR), real(R_BLEND_COLOR + 1), real(R_BLEND_COLOR + 2), real(R_BLEND_COLOR + 3)}; t_const.change(c)) dkCmdBufSetBlendConst(cmd, c[0], c[1], c[2], c[3]);
        // depth
        const u32 z = r[R_DEPTH_CONTROL];
        if (r_depth.change({z, r[R_STENCIL], r[R_STENCIL_BACK], d.depth.picture != 0})) {
            DkDepthStencilState ds;
            dkDepthStencilStateDefaults(&ds), ds.depthTestEnable = ds.depthWriteEnable = ds.stencilTestEnable = 0;
            if (z & 2 && d.depth.picture) ds.depthTestEnable = 1, ds.depthWriteEnable = z >> 2 & 1, ds.depthCompareOp = (DkCompareOp)(DkCompareOp_Never + (z >> 4 & 7));
            if (z & 1 && d.depth.picture) {
                static const DkStencilOp k_do[8] = {DkStencilOp_Keep, DkStencilOp_Zero, DkStencilOp_Replace, DkStencilOp_Incr, DkStencilOp_Decr, DkStencilOp_Invert, DkStencilOp_IncrWrap, DkStencilOp_DecrWrap};
                const u32 front = r[R_STENCIL], back = z >> 7 & 1 ? r[R_STENCIL_BACK] : front, zb = z >> 7 & 1 ? z >> 20 : z >> 8;
                ds.stencilTestEnable = 1;
                ds.stencilFrontCompareOp = (DkCompareOp)(DkCompareOp_Never + (z >> 8 & 7)), ds.stencilFrontFailOp = k_do[z >> 11 & 7], ds.stencilFrontPassOp = k_do[z >> 14 & 7], ds.stencilFrontDepthFailOp = k_do[z >> 17 & 7];
                ds.stencilBackCompareOp = (DkCompareOp)(DkCompareOp_Never + (zb & 7)), ds.stencilBackFailOp = k_do[zb >> 3 & 7], ds.stencilBackPassOp = k_do[zb >> 6 & 7], ds.stencilBackDepthFailOp = k_do[zb >> 9 & 7];
                if (t_stencil.change({front, back, 0})) {
                    dkCmdBufSetStencil(cmd, DkFace_Front, front >> 16 & 255, front & 255, front >> 8 & 255);
                    dkCmdBufSetStencil(cmd, DkFace_Back, back >> 16 & 255, back & 255, back >> 8 & 255);
                }
            }
            if (t_depth.change(ds)) dkCmdBufBindDepthStencilState(cmd, &ds);
        }
        // faces
        const u32 m = r[R_SC_MODE];
        if (r_faces.change({m | (u32)d.rects << 31, r[R_OFFSET_FRONT], r[R_OFFSET_FRONT + 1]})) {
            static const DkPolygonMode k_fill[4] = {DkPolygonMode_Point, DkPolygonMode_Line, DkPolygonMode_Fill, DkPolygonMode_Fill};
            DkRasterizerState rs;
            dkRasterizerStateDefaults(&rs), rs.depthClampEnable = 1;
            rs.frontFace = m >> 2 & 1 ? DkFrontFace_CW : DkFrontFace_CCW, rs.cullMode = (DkFace)(m & 3);
            rs.polygonModeFront = rs.polygonModeBack = m >> 3 & 3 ? k_fill[m >> 5 & 3] : DkPolygonMode_Fill;
            if (m >> 11 & 3) {
                rs.depthBiasEnableMask = 7;
                if (t_bias.change({r[R_OFFSET_FRONT], r[R_OFFSET_FRONT + 1], 0})) dkCmdBufSetDepthBias(cmd, real(R_OFFSET_FRONT + 1), 0, real(R_OFFSET_FRONT) / 16);
            }
            if (d.rects) rs.fillRectangleEnable = 1, rs.cullMode = DkFace_None, rs.polygonModeFront = rs.polygonModeBack = DkPolygonMode_Fill;  // (this chip knows them too)
            if (t_raster.change(rs)) dkCmdBufBindRasterizerState(cmd, &rs);
        }
        // which vertices
        if (t_layout != d.layout || !d.layout) {
            std::array<DkVtxAttribState, 16> at{};
            for (auto &x : at) x.isFixed = 1, x.size = DkVtxAttribSize_1x32, x.type = DkVtxAttribType_Float;
            for (u32 k = 0; k < d.input_count; k++) input(at[d.inputs[k].location & 15], d.inputs[k]);
            if (t_attributes.change(at)) dkCmdBufBindVtxAttribState(cmd, at.data(), 16);
            t_layout = d.layout;
        }
        std::array<DkVtxBufferState, 16> st{};
        std::array<DkBufExtents, 16> vb{};
        u32 most = 0;
        for (u32 k = 0; k < 16; k++) if (d.buffer_mask >> k & 1) {
            const bool each = d.instance_mask >> k & 1;
            // (the first one is said by where they begin: a base for the indices would stay for the drawings after it, by a fault of deko3d's)
            const u32 skip = d.index_size && !each ? d.first * d.buffers[k].stride : 0;
            st[k] = {d.buffers[k].stride, each}, vb[k] = {address(d.buffers[k].at, lasting) + skip, d.buffers[k].size > skip ? d.buffers[k].size - skip : 4}, most = k + 1;
        }
        if (most) {
            if (t_strides.change(st)) dkCmdBufBindVtxBufferState(cmd, st.data(), most);
            if (t_vertices.change(vb)) dkCmdBufBindVtxBuffers(cmd, 0, vb.data(), most);
        }
        static const DkPrimitive k_mode[20] = {DkPrimitive_Points, DkPrimitive_Points, DkPrimitive_Lines, DkPrimitive_LineStrip, DkPrimitive_Triangles, DkPrimitive_TriangleFan, DkPrimitive_TriangleStrip, DkPrimitive_Points,
            DkPrimitive_Points, DkPrimitive_Points, DkPrimitive_LinesAdjacency, DkPrimitive_LineStripAdjacency, DkPrimitive_TrianglesAdjacency, DkPrimitive_TriangleStripAdjacency, DkPrimitive_Points, DkPrimitive_Points,
            DkPrimitive_Points, DkPrimitive_Points, DkPrimitive_LineLoop, DkPrimitive_Points};
        const DkPrimitive mode = k_mode[std::min(19u, d.mode)];
        if (mode == DkPrimitive_Points && t_point.change(r[R_POINT_SIZE] & 0xFFFF | eighths << 16)) dkCmdBufSetPointSize(cmd, std::max(1.f, (r[R_POINT_SIZE] & 0xFFFF) / 8.f * part));
        if (d.index_size) {
            if (t_restart.change(d.index_size)) dkCmdBufSetPrimitiveRestart(cmd, true, d.index_size == 2 ? 0xFFFF : ~0u);
            dkCmdBufBindIdxBuffer(cmd, d.index_size == 2 ? DkIdxFormat_Uint16 : DkIdxFormat_Uint32, address(d.indices, lasting));
            dkCmdBufDrawIndexed(cmd, mode, d.count, d.instances, 0, 0, 0);
        } else dkCmdBufDraw(cmd, mode, d.count, d.instances, d.first, 0);
        times.drawings++, all_points += d.count * d.instances;
        TELL("drawn\n");
    }

    // ---- start and end
    Own black, dot;
    static void error(void *, const char *where, DkResult r, const char *what) {
        LOG("[dk] %s: %d, %s\n", where, (int)r, what);
        if (r != DkResult_Success) log_now();  // (the library may end the program next)
    }
    explicit DkPainter(void *screen_window, const std::string &folder) : window(screen_window) {
        DkDeviceMaker m;
        dkDeviceMakerDefaults(&m);
        m.cbDebug = error, m.flags = DkDeviceFlags_DepthMinusOneToOne | DkDeviceFlags_OriginUpperLeft;
        if (!(dev = dkDeviceCreate(&m))) return;
        ok = true, size.start(8);
        heap.dev = lasting.dev = dev, heap.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, heap.piece = 32 << 20;
        lasting.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, lasting.piece = 16 << 20;
        DkQueueMaker q;
        dkQueueMakerDefaults(&q, dev), q.flags = DkQueueFlags_Graphics;
        queue = dkQueueCreate(&q);
        DkCmdBufMaker c;
        dkCmdBufMakerDefaults(&c, dev), c.userData = this;
        c.cbAddMem = [](void *me, DkCmdBuf b, size_t n) { ((DkPainter *)me)->more(b, n); };
        for (Slot &x : slots) x.cmd = dkCmdBufCreate(&c);
        const DkMemBlock d = block(IMAGES * sizeof(DkImageDescriptor) + SAMPLERS * sizeof(DkSamplerDescriptor), DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
        if (!queue || !d) { ok = false; return; }
        descs = (DkImageDescriptor *)dkMemBlockGetCpuAddr(d), sampler_descs = (DkSamplerDescriptor *)(descs + IMAGES);
        next_slot();
        dkCmdBufBindImageDescriptorSet(cmd, dkMemBlockGetGpuAddr(d), IMAGES);
        dkCmdBufBindSamplerDescriptorSet(cmd, dkMemBlockGetGpuAddr(d) + IMAGES * sizeof(DkImageDescriptor), SAMPLERS);
        const DkImage *list[SCREENS];
        for (u32 k = 0; k < SCREENS; k++) {
            make_own(shown[k], SCREEN_W, SCREEN_H, DkImageFlags_UsageRender | DkImageFlags_UsagePresent), list[k] = &shown[k].img;
            if (!shown[k].w) { ok = false; return; }
        }
        DkSwapchainMaker w;
        dkSwapchainMakerDefaults(&w, dev, window, list, SCREENS);
        if (!(chain = dkSwapchainCreate(&w))) { ok = false; return; }
        dkSwapchainSetSwapInterval(chain, turns = g_vsync);
        DkSampler s;
        dkSamplerDefaults(&s), s.wrapMode[0] = s.wrapMode[1] = DkWrapMode_ClampToEdge, s_nearest = describe_sampler(s);
        s.minFilter = s.magFilter = DkFilter_Linear, s_linear = describe_sampler(s);
        u32 px[32 * 32]{};
        fill_own(black, px, 1, 1);
        for (s32 y = 0; y < 32; y++) for (s32 x = 0; x < 32; x++) { const s32 far = (2 * x - 31) * (2 * x - 31) + (2 * y - 31) * (2 * y - 31); px[32 * y + x] = far < 500 ? 0xFFFFFFFF : far < 900 ? 0xFF202020 : 0; }
        fill_own(dot, px, 32, 32);
        home = folder, open_pack(folder + (ORDERS ? "/shaders2.bin" : "/shaders.bin")), open_became(folder + (ORDERS ? "/became2.bin" : "/became.bin"));
        const std::string head = "#version 450\n";
        v_full = add(true, head + k_full_v), f_show = add(false, head + k_show_f), f_over = add(false, head + k_over_f), f_copy = add(false, head + k_copy_f + "//\n"), f_depth = add(false, head + k_depth_f);
        for (const u32 x : {v_full, f_show, f_over, f_copy, f_depth}) if (!use(x)) ok = false;
    }
    ~DkPainter() override {
        if (pack) fclose(pack);
        write_owed(true), close_writing();
        if (queue) dkQueueWaitIdle(queue), dkQueueDestroy(queue);
        if (chain) dkSwapchainDestroy(chain), nwindowSetTransform((NWindow *)window, 0);
        for (Slot &x : slots) if (x.cmd) dkCmdBufDestroy(x.cmd);
        for (const DkMemBlock b : owned) dkMemBlockDestroy(b);
        for (Heap *h : {&heap, &lasting}) for (const auto &b : h->blocks) dkMemBlockDestroy(b.mem);
        if (dev) dkDeviceDestroy(dev);
#ifdef __SWITCH2__
        drako3d_lib_exit();  // (it keeps the chip till the process ends, and the next program is in this same one)
#endif
    }
};
}  // namespace

// The chip has stopped: what it says of why (the library tells it, third_party/deko3d/source/gpu_error.cpp)
extern "C" void dk_gpu_error(const NvNotification *n, const NvError *e) {
    LOG("[dk] the chip has stopped: status %u, info %x %x; %s (%u): %08x %08x %08x %08x %08x\n", n->status, n->info32, n->info16,
        e->type == 1 ? "a page that isn't there (what, address, write if 2)" : e->type == 2 ? "a value it refuses (irq, method, data, value)" : e->type == 4 ? "it took too long" : "?", e->type,
        e->info[0], e->info[1], e->info[2], e->info[3], e->info[4]);
    for (const std::string &t : {g_last.before, g_last.now}) for (size_t at = 0; at < t.size(); at += 3000) LOG("%.3000s", t.c_str() + at);
    log_now();
}

ScreenPainter *new_dk_painter(void *window, const std::string &folder) {
    auto p = std::make_unique<DkPainter>(window, folder);
    return p->ok ? p.release() : nullptr;
}
