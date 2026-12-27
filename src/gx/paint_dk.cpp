// The half of the renderer that tells the Switch 1's graphics chip itself, by deko3d: the same packets as paint.cpp, the same pictures, with
// no driver between that looks at everything again. Its programs are made here by uam (third_party/uam) and kept on the card.
#if defined(__SWITCH__) && !defined(__SWITCH2__)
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

extern "C" int uam_compile_mem(int vertex, const char *glsl, void **data, unsigned *size);
extern "C" void uam_free(void *data);
extern "C" const char *uam_id(void);

namespace {
u64 fnv(const void *p, size_t n, u64 h = 14695981039346656037ull) {
    for (const u8 *b = (const u8 *)p; n; n--) h = (h ^ *b++) * 1099511628211ull;
    return h;
}
constexpr u32 up(u32 v, u32 to) { return (v + to - 1) / to * to; }

const char *k_head = "#version 450\n#define BLOCK layout(std140, binding = 0)\n#define WAY(n) layout(location = n)\n#define MAPS layout(binding = 0)\n#define EXACT\n";
const char *k_full_v = "layout(location = 0) out vec2 uv;\nvoid main() { uv = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0; gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0); }\n";

// Programs' parts made on two more threads. While the picture goes on, they take what time the painter's core and the reader's have left; when it
// waits for them, the painter makes them too, and they go before who waits for it meanwhile: on this system a thread has no turn while a more important
// one wants its core, and one of them may hold what the compiler shares
struct Makers {
    struct Part { bool vertex; u64 id; std::string text; std::vector<u8> code; };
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
        put(true), work();
        { std::unique_lock l(mutex); ended.wait(l, [&] { return going.empty(); }); }
        put(false);
    }
    std::vector<std::unique_ptr<Part>> take() { std::unique_lock l(mutex); return std::exchange(made, {}); }
    bool busy() { std::unique_lock l(mutex); return !going.empty(); }
    ~Makers() {
        { std::unique_lock l(mutex); over = true, wake.notify_all(); }
        for (u32 k = 0; k < started; k++) threadWaitForExit(&helpers[k]), threadClose(&helpers[k]);
    }

private:
    Thread helpers[2]{};
    u32 started = 0;
    std::mutex mutex;
    std::condition_variable wake, ended;
    std::vector<std::unique_ptr<Part>> going, made;
    std::deque<Part *> todo;
    bool over = false, tried = false;
    void put(bool first) {  // where they run, and before whom (0x3B: nobody)
        const u32 here = svcGetCurrentProcessorNumber();
        for (u32 k = 0; k < started; k++) { const u32 on = (here + first + k) % 3; svcSetThreadCoreMask(helpers[k].handle, on, 1 << on), svcSetThreadPriority(helpers[k].handle, first ? 0x2B : 0x3B); }
    }
    void start() {
        if (tried) return;
        tried = true;
        for (Thread &t : helpers) {
            if (R_FAILED(threadCreate(&t, [](void *me) { ((Makers *)me)->help(); }, this, nullptr, 0x100000, 0x3B, -2))) break;
            threadStart(&t), started++;
        }
        put(false);
    }
    void work() {
        for (std::unique_lock l(mutex); !todo.empty() && !over;) {
            Part *const p = todo.front();
            todo.pop_front();
            l.unlock(), compile(p->vertex, p->text, p->code), l.lock();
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
    explicit operator bool() const { return w; }
};

struct DkPainter final : Painter {
    static constexpr u32 SLOTS = 3, SCREENS = 3, PIECE = 2 << 20, IMAGES = 16384, SAMPLERS = 1024, SCREEN_W = 1920, SCREEN_H = 1080;
    void *const window;
    const std::function<void()> before, after;
    DkDevice dev = nullptr;
    DkQueue queue = nullptr;
    DkSwapchain chain = nullptr;
    bool ok = false;
    std::vector<DkMemBlock> owned;

    // ---- memory the processor writes and the chip reads: pieces, which come back when the chip has passed the picture they were used for
    struct Piece { DkMemBlock mem; u8 *cpu; DkGpuAddr gpu; u32 size; };
    std::vector<Piece> spare;
    struct Garbage { Place place; u32 desc; };
    struct Times { u64 from[2]; const u64 *to, *shown; };  // (shown: before what's written over the picture)
    struct Slot {
        DkCmdBuf cmd;
        DkFence fence;
        bool busy = false;
        std::vector<Piece> pieces;
        std::vector<Garbage> garbage;
        std::vector<Times *> times;
        u64 *counted = nullptr;  // tests: g_counted
    } slots[SLOTS];
    u32 slot = 0, piece_at = 0, drawn = 0;
    DkCmdBuf cmd = nullptr;
    u64 last_end = 0;
    struct Data { u8 *cpu; DkGpuAddr gpu; DkMemBlock mem; u32 at; };
    Data room(u32 n, u32 align) {
        auto &has = slots[slot].pieces;
        u32 at = has.empty() ? 0 : up(piece_at, align);
        if (has.empty() || at + n > has.back().size) {
            const auto it = std::find_if(spare.begin(), spare.end(), [&](const Piece &p) { return p.size >= n; });
            if (it != spare.end()) has.push_back(*it), spare.erase(it);
            else {
                const DkMemBlock m = block(std::max(n, PIECE), DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
                has.push_back({m, (u8 *)dkMemBlockGetCpuAddr(m), dkMemBlockGetGpuAddr(m), dkMemBlockGetSize(m)});
            }
            at = 0;
        }
        piece_at = at + n;
        const Piece &p = has.back();
        return {p.cpu + at, p.gpu + at, p.mem, at};
    }
    DkGpuAddr put(const void *p, u32 n, u32 align) {
        const Data d = room(n, align);
        memcpy(d.cpu, p, n);
        return d.gpu;
    }
    DkMemBlock block(u32 size, u32 flags) {
        DkMemBlockMaker m;
        dkMemBlockMakerDefaults(&m, dev, up(size, DK_MEMBLOCK_ALIGNMENT)), m.flags = flags;
        const DkMemBlock b = dkMemBlockCreate(&m);
        if (b) owned.push_back(b);
        else LOG("[dk] no memory: %u bytes\n", size), ok = false;
        return b;
    }

    // ---- what goes to the chip, in order
    Times *time = nullptr;
    void report(u64 *to) {
        const Piece &p = slots[slot].pieces.back();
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
    void submit(DkFence *fence = nullptr) {  // (what's been set stays set for the next ones)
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
            u64 sum = 0;
            if (s.counted) for (u32 k = 0; k < 4; k++) g_counted[k] = std::exchange(s.counted[2 * k], 0);
            s.counted = nullptr;
            for (const Times *t : s.times) {
                const u64 from = std::max(t->from[1], last_end), to = t->to[1];
                if (to > from && dkTimestampToNs(to - from) < 1000000000) {  // (one in many thousands wasn't written yet)
                    sum += to - from, last_end = to;
                    if (const u64 shown = t->shown ? t->shown[1] : to; t == s.times.back() && shown > from) showing_ns = dkTimestampToNs(shown - from);
                }
            }
            gpu_ns += dkTimestampToNs(sum), size.done(dkTimestampToNs(sum), dkTimestampToNs(last_end), SLOTS);
        }
        for (const Garbage &g : s.garbage) { heap.give(g.place); if (g.desc) free_desc.push_back(g.desc); }
        spare.insert(spare.end(), s.pieces.begin(), s.pieces.end());
        s.garbage.clear(), s.pieces.clear(), s.times.clear(), s.busy = false;
        cmd = s.cmd, dkCmdBufClear(cmd), piece_at = 0;
        more(nullptr, cmd, 0);
        dkCmdBufBarrier(cmd, DkBarrier_None, DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors | DkInvalidateFlags_L2Cache);
        begin_part();
    }
    void more(void *, DkCmdBuf c, size_t least) {
        const u32 n = up(std::max<u32>(least, 64 << 10), 256);
        const Data d = room(n, 256);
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
    Image note[3], tile[4];                // (notes: by their corners)
    Tiles tiles{};
    u32 crop_w = 0, crop_h = 0;
    std::vector<Image> textures;           // by number
    std::unordered_map<u32, Image> copies;  // by address
    std::vector<Image> ready;              // what this packet brings, before it's bound
    void make_image(Image &i, u32 w, u32 h, u32 levels, DkImageFormat format, u32 flags) {
        DkImageLayoutMaker m;
        dkImageLayoutMakerDefaults(&m, dev);
        m.flags = flags, m.format = format, m.dimensions[0] = w, m.dimensions[1] = h, m.mipLevels = levels;
        DkImageLayout l;
        dkImageLayoutInitialize(&l, &m);
        i.place = heap.take(dkImageLayoutGetSize(&l), dkImageLayoutGetAlignment(&l));
        if (i.place.block < 0) i.place = {0, 0, 0};  // (a wrong picture, not a crash)
        dkImageInitialize(&i.img, &l, heap.blocks[i.place.block].mem, i.place.at);
        i.w = w, i.h = h;
        if (!free_desc.empty()) i.desc = free_desc.back(), free_desc.pop_back();
        else if (next_desc < IMAGES) i.desc = next_desc++;
        if (!i.desc) return;
        const DkImageView v = view(i);
        DkImageDescriptor d;
        dkImageDescriptorInitialize(&d, &v, false, false), memcpy(&descs[i.desc], &d, sizeof d);
    }
    void hold(u32 s) {  // a frame buffer of that size
        constexpr u32 target = DkImageFlags_UsageRender | DkImageFlags_HwCompression;
        drop(efb), make_image(efb, EFB_W * s, EFB_H * s, 1, DkImageFormat_RGBA8_Unorm, target);
        drop(depth), make_image(depth, EFB_W * s, EFB_H * s, 1, DkImageFormat_Z24X8, target);
        dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors | DkInvalidateFlags_Zcull);
    }
    static DkImageView view(const Image &i) { DkImageView v; return dkImageViewDefaults(&v, &i.img), v; }
    void drop(Image &i) {
        if (i) slots[slot].garbage.push_back({i.place, i.desc});
        i = {};
    }
    // slant: the samples of what's seen at one, 0 for a picture of ours
    u32 sampler(u32 m0, u32 m1, bool mips, u32 slant = 0) {
        auto [it, fresh] = samplers.try_emplace((u64)slant << 48 | (u64)(m1 & 0xFFFF) << 32 | (m0 & 0x7FFFFFFF) | (u64)mips << 31, 0);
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
        if (b.copy && b.w) resize(copies[b.id], b.w, b.h);
        const u32 s = sampler(b.mode0, b.mode1, b.mips, slant_of(b, slanted));
        bind_texture(b.unit, b.copy ? copies[b.id] : b.id && b.id < textures.size() ? textures[b.id] : black, s);
    }
    std::vector<u8> plain;
    Image upload(const Packet &p, const Upload &u) {
        Image i;
        make_image(i, u.width, u.height, u.levels, DkImageFormat_RGBA8_Unorm, 0);
        plain.resize(std::max<size_t>(plain.size(), 4 * u.width * u.height));
        const u8 *from = p.raw.data() + u.raw;
        DkImageView v = view(i);
        for (u32 l = 0; l < u.levels; l++) {
            const u32 w = std::max(1u, u.width >> l), h = std::max(1u, u.height >> l);
            decode_texture(plain.data(), from, w, h, u.format, p.raw.data() + u.tlut, u.tlut_format);
            v.mipLevelOffset = l, v.mipLevelCount = 1;
            fill(v, plain.data(), 4 * w, w, h);
            from += texture_bytes(u.format, w, h);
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
    struct Program { const Shader *v, *f; };
    std::unordered_map<ShaderKey, Program, ShaderKeyHash> made;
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
    }
    static u64 id_of(bool vertex, const std::string &text) { return fnv(text.data(), text.size(), vertex ? 1 : 2); }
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
        take_made();
        u32 n = 0;
        for (const ShaderKey &k : list) if (!made.contains(k)) for (const bool vertex : {true, false}) {
            std::string text = k_head + (vertex ? vertex_shader(k) : fragment_shader(k));
            const u64 id = id_of(vertex, text);
            if (has(vertex, id) || failed.contains(id)) continue;
            n++;
            if (asked.try_emplace(id, 0).second) makers.post(vertex, id, std::move(text)), compiled++;
        }
        if (!n || !now) return;
        const u64 t0 = ticks_now();
        makers.hurry(), take_made(), compiling += ticks_now() - t0;
    }
    std::unordered_set<u64> failed;
    bool ready_made(const ShaderKey &k) const {
        for (const bool vertex : {true, false}) if (const u64 id = id_of(vertex, k_head + (vertex ? vertex_shader(k) : fragment_shader(k))); !has(vertex, id) && !failed.contains(id)) return false;
        return true;
    }
    static bool compile(bool vertex, const std::string &text, std::vector<u8> &out) {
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
        const u64 id = id_of(vertex, text);
        auto [it, fresh] = shaders[vertex].try_emplace(id);
        Shader &s = it->second;
        if (!fresh) return &s;
        std::vector<u8> d;
        if (const auto k = known.find(id); k != known.end()) d = std::move(k->second), known.erase(k);
        else {
            const u64 t0 = ticks_now();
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
        if (fresh) it->second = {shader(true, vertex_shader(k)), shader(false, fragment_shader(k))}, programs++;
        return &it->second;
    }
    const Program *program_for(const ShaderKey &k) {  // null: it isn't made yet
        if (const auto it = made.find(k); it != made.end()) return &it->second;
        if (!ready_made(k)) return nullptr;
        if (keys) add(new_keys, &k.n, 4), add(new_keys, k.v, 4 * k.n), new_since = new_since ? new_since : ticks_now();
        return make_program(k);
    }
    ShaderKey want[2];  // the last draw's
    // Whether what's drawn with a program that isn't made yet can be left out: it would be there again a moment later. Not if a copy of it stays, one to a
    // place where there was none lately (a name or a face that's drawn once), or if the next picture is drawn over this one. A packet ends at a copy
    // at the latest; when that one isn't in sight yet, what fills the picture is taken for the scene
    std::deque<u32> copied;  // the last ones' places
    bool cleared = false;    // the last picture was, once shown
    bool can_wait(const Packet &p) {
        const Copied *c = p.copies.empty() ? p.next : &p.copies[0];
        bool can = cleared;
        if (c) can = c->shown ? c->clear && c->clear_color : std::find(copied.begin(), copied.end(), c->to) != copied.end();
        else for (const Draw &d : p.draws) {
            const auto from = [&](u32 n) { return d.scissor[n] >> 12 & 0x7FF; };
            can = can && d.fills && from(1) - from(0) > 480;
        }
        for (const Copied &x : p.copies) {
            if (x.shown) { cleared = x.clear && x.clear_color; continue; }
            copied.push_back(x.to);
            if (copied.size() > 64) copied.pop_front();
        }
        return can;
    }
    void remember(const std::string &path) {
        const std::string file = path.substr(0, path.rfind('/')) + "/shaders.bin";
        const u64 ours = fnv(uam_id(), strlen(uam_id()));
        u64 head = 0;
        long good = 0;
        if (FILE *f = fopen(file.c_str(), "rb")) {
            u64 id, sum;
            u32 n;
            if (fread(&head, 8, 1, f) == 1 && head == ours) {
                good = 8;
                while (fread(&id, 8, 1, f) == 1 && fread(&sum, 8, 1, f) == 1 && fread(&n, 4, 1, f) == 1 && n >= 24 && n < 1 << 20) {
                    std::vector<u8> d(n);
                    if (fread(d.data(), 1, n, f) != n || fnv(d.data(), n) != sum) break;
                    known[id] = std::move(d), good = ftell(f);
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
        prepare(list, true);
        for (const ShaderKey &k : list) make_program(k);
        LOG("[dk] %zu programs from other times, %zu parts on the card, %u made now, in %llu ticks\n", list.size(), had, compiled, (unsigned long long)(ticks_now() - t0));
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
    Uniforms told_uniforms;
    void change(u32 at, u32 n, const void *p) { dkCmdBufPushConstants(cmd, constants, CONSTANTS, at, n, p), memcpy((u8 *)&told_uniforms + at, p, n); }
    void uniforms(const Uniforms &u) {
        if (constants) return Changes::differ(u, told_uniforms, 0, sizeof u, [&](u32 at, u32 n) { change(at, n, (const u8 *)&u + at); });
        constants = dkMemBlockGetGpuAddr(block(CONSTANTS, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached));
        change(0, sizeof u, &u);
    }
    void masks(u32 m) { const DkColorWriteState s = {m}; dkCmdBufBindColorWriteState(cmd, &s); }
    void cull(DkFace f) { DkRasterizerState s; dkRasterizerStateDefaults(&s), s.cullMode = f, dkCmdBufBindRasterizerState(cmd, &s); }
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
        tell_once(S_SCISSOR, (u64)x0 << 48 | (u64)y0 << 32 | x1 << 16 | y1, [&] { part_box(x0, y0, x1, y1); });
    }
    void blending(u32 blend, bool kept) {
        if (!(blend & 1 || blend >> 11 & 1)) return color_state(false, blend >> 1 & 1 ? (DkLogicOp)(blend >> 12 & 15) : DkLogicOp_Copy);  // (deko3d counts them as the console)
        using F = DkBlendFactor;
        static const F src[8] = {DkBlendFactor_Zero, DkBlendFactor_One, DkBlendFactor_DstColor, DkBlendFactor_InvDstColor, DkBlendFactor_SrcAlpha, DkBlendFactor_InvSrcAlpha, DkBlendFactor_DstAlpha, DkBlendFactor_InvDstAlpha};
        static const F dst[8] = {DkBlendFactor_Zero, DkBlendFactor_One, DkBlendFactor_SrcColor, DkBlendFactor_InvSrcColor, DkBlendFactor_SrcAlpha, DkBlendFactor_InvSrcAlpha, DkBlendFactor_DstAlpha, DkBlendFactor_InvDstAlpha};
        DkBlendState s;
        dkBlendStateDefaults(&s);
        if (blend >> 11 & 1) dkBlendStateSetOps(&s, DkBlendOp_RevSub, DkBlendOp_RevSub), dkBlendStateSetFactors(&s, DkBlendFactor_One, DkBlendFactor_One, DkBlendFactor_One, DkBlendFactor_One);
        else {
            // (a frame buffer without alpha reads as if it were 1)
            const auto rgb = [&](F f) { return kept ? f : f == DkBlendFactor_DstAlpha ? DkBlendFactor_One : f == DkBlendFactor_InvDstAlpha ? DkBlendFactor_Zero : f; };
            const auto alpha = [&](F f) { return f == DkBlendFactor_SrcColor ? DkBlendFactor_SrcAlpha : f == DkBlendFactor_InvSrcColor ? DkBlendFactor_InvSrcAlpha : f == DkBlendFactor_DstColor ? DkBlendFactor_DstAlpha : f == DkBlendFactor_InvDstColor ? DkBlendFactor_InvDstAlpha : f; };
            const F a = rgb(src[blend >> 8 & 7]), b = rgb(dst[blend >> 5 & 7]);
            dkBlendStateSetFactors(&s, a, b, alpha(a), alpha(b));
        }
        dkCmdBufBindBlendStates(cmd, 0, &s, 1), color_state(true);
    }
    void bind_layout(const Layout &l) {
        DkVtxAttribState a[17]{};
        for (auto &x : a) x.isFixed = 1, x.size = DkVtxAttribSize_1x32, x.type = DkVtxAttribType_Float;
        auto set = [&](u32 loc, u32 at, DkVtxAttribSize size, DkVtxAttribType type) { a[loc] = {}, a[loc].offset = at, a[loc].size = size, a[loc].type = type; };
        set(0, l.at[0], DkVtxAttribSize_3x32, DkVtxAttribType_Float);
        if (l.mask & V_MTX) for (u32 k = 0; k < 3; k++) set(1 + k, l.at[1] + 4 * k, DkVtxAttribSize_4x8, DkVtxAttribType_Uint);
        if (l.mask & V_NRM) set(4, l.at[2], DkVtxAttribSize_3x32, DkVtxAttribType_Float);
        if (l.mask & V_NBT) for (u32 k = 0; k < 2; k++) set(5 + k, l.at[3] + 12 * k, DkVtxAttribSize_3x32, DkVtxAttribType_Float);
        for (u32 c = 0; c < 2; c++) if (l.mask & V_COL0 << c) set(7 + c, l.at[4 + c], DkVtxAttribSize_4x8, DkVtxAttribType_Unorm);
        for (u32 t = 0; t < 8; t++) if (l.mask & V_TEX0 << t) set(9 + t, l.at[6 + t], DkVtxAttribSize_2x32, DkVtxAttribType_Float);
        dkCmdBufBindVtxAttribState(cmd, a, 17);
        const DkVtxBufferState b = {l.size, 0};
        dkCmdBufBindVtxBufferState(cmd, &b, 1);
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
        if (++drawn > 400) submit();
        if (!drawing) drawing = true, targets(efb, &depth);
        scissor(d.scissor[0], d.scissor[1], d.scissor[2]);
        const u32 z = d.z, blend = d.blend, culled = d.mode ? 0 : d.gen >> 14 & 3;
        tell_once(S_CULL, culled, [&] { cull(culled == 0 ? DkFace_None : culled == 1 ? DkFace_Back : DkFace_Front); });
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
        tell_once(S_BLEND, (blend & 0xFFE3) | kept << 16, [&] { blending(blend, kept); });
        for (u32 k = 0; k < 2; k++) if (d.key[k] >= 0) program[k] = program_for(want[k] = p.keys[d.key[k]]);
        if (d.uniforms >= 0) {
            if (!p.uniforms.empty()) uniforms(p.uniforms[d.uniforms]);
            else p.changes.each(d.uniforms, [&](u32 at, u32 n, const u8 *x) { n == sizeof(Uniforms) ? uniforms(*(const Uniforms *)x) : change(at, n, x); });
        }
        tell_once(S_UNIFORMS, 1, [&] { for (const DkStage s : {DkStage_Vertex, DkStage_Fragment}) dkCmdBufBindUniformBuffer(cmd, s, 0, constants, CONSTANTS); });
        tell_once(S_LAYOUT, d.mask, [&] { bind_layout(layout_of(d.mask)); });
        // (each draw's vertexes are bound where they start: a base for the indexes would stay for the draws after it, by a fault of deko3d's)
        const DkBufExtents v = {put(p.vb.data() + d.vb, d.vb_size, 4), d.vb_size};
        dkCmdBufBindVtxBuffers(cmd, 0, &v, 1);
        dkCmdBufBindIdxBuffer(cmd, DkIdxFormat_Uint16, put(p.ib.data() + d.ib, 2 * d.ib_count, 4));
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
    Program copy_program{}, show_program{}, mean_program{}, yuv_program{}, over_program{}, tile_program{};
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
        if (!patient && !has(false, id) && !failed.contains(id)) {
            if (asked.try_emplace(id, 0).second) makers.post(false, id, k_head + text), compiled++;
            return copy_program;
        }
        const Shader *f = shader(false, text);
        return copiers[mode] = {copy_program.v, f->ok ? f : copy_program.f};
    }
    static constexpr u32 PASS_UNIT = 8;  // (the console's have the first eight)
    void copy(const Copied &c) {
        Image &t = copies[c.to];
        const u32 w = std::max(1u, drawn_at().at(c.cols)), h = std::max(1u, drawn_at().at(c.rows)), tw = std::max(1u, drawn_at().at(c.wide)), th = std::max(1u, drawn_at().at(c.tall));
        if (t.w != tw || t.h != th) {
            drop(t), make_image(t, tw, th, 1, DkImageFormat_RGBA8_Unorm, DkImageFlags_UsageRender | DkImageFlags_HwCompression);
            static constexpr float nothing[4]{};
            if (tw > w || th > h) forget(), targets(t, nullptr), scissor_box(0, 0, tw, th), dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, nothing);
        }
        t.quarters = size.now;
        const float px = size.now / 4.0f / efb.w, py = size.now / 4.0f / efb.h;
        const PassUniforms u = {{c.x * px, c.y * py, c.w * px, c.h * py}, {(s32)c.mode}};
        copy_pass(t, c.depth ? depth : efb, sampler(c.half && !c.depth ? 0x80 : NEAREST, NO_LIMIT, false), u, w, h);
        if (!c.clear) return;
        if (const u32 s = size.top / 4; all_clear(c) && s * EFB_W > efb.w) hold(s);
        targets(efb, &depth);
        if (all_clear(c) && size.cleared()) part_box(0, 0, EFB_W, EFB_H);
        else part_box(c.x, c.y, c.x + c.w, c.y + c.h);
        dkCmdBufClearColor(cmd, 0, (c.clear_color ? DkColorMask_RGB : 0) | (c.clear_alpha ? DkColorMask_A : 0), c.color);
        if (c.clear_depth) depth_state(true, 7, true), dkCmdBufClearDepthStencil(cmd, true, c.z, 0, 0);
    }
    Data read_back(const Image &from, u32 w, u32 h, const PassUniforms &u) {  // (through a picture that isn't compressed: the copier doesn't undo that)
        if (plain_target.w != w || plain_target.h != h) drop(plain_target), make_image(plain_target, w, h, 1, DkImageFormat_RGBA8_Unorm, DkImageFlags_UsageRender);
        copy_pass(plain_target, from, sampler(NEAREST, NO_LIMIT, false), u, w, h);
        const Data d = room(4 * w * h, 64);
        const DkImageView v = view(plain_target);
        const DkImageRect r = {0, 0, 0, w, h, 1};
        const DkCopyBuf b = {d.gpu, 0, 0};
        dkCmdBufCopyImageToBuffer(cmd, &v, &r, &b, 0);
        submit(), dkQueueWaitIdle(queue);
        return d;
    }
    void peek(const Peek &p) {
        const PassUniforms u = {{(drawn_at().at(p.x) + 0.5f) / efb.w, (drawn_at().at(p.y) + 0.5f) / efb.h, 0, 0}, {p.depth ? 32 | 6 : 6}};
        const u8 *c = read_back(p.depth ? depth : efb, 1, 1, u).cpu;
        *p.to = p.depth ? (u32)c[0] << 16 | c[1] << 8 | c[2] : (u32)c[3] << 24 | c[0] << 16 | c[1] << 8 | c[2];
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
        pass(shared.to, s.copy ? show_program : yuv_program, 0, W, h, (H - h) / 2);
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
    bool filter_made = false;
    u32 shown_before = 0, last_shown = 0, number = 0;
    void filter(const std::string &text) {
        filter_made = false;
        if (text.empty()) return;
        filter_program = {show_program.v, shader(false, k_filter_head + filter_shader(text))};
        if (!(filter_made = filter_program.f->ok)) LOG("[filter] it can't be made: the picture stays as it is\n");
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
        const bool plain_picture = !s.copy && s.height;
        if (plain_picture) {
            drop(yuv), make_image(yuv, s.width / 2, s.height, 1, DkImageFormat_RGBA8_Unorm, 0);
            fill(view(yuv), p.raw.data() + s.raw, s.stride, s.width / 2, s.height);
            dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
        }
        submit();  // (the chip goes on with the picture while its place on the screen is waited for)
        before();
        const int n = dkQueueAcquireImage(queue, chain);
        after();
        const Image &to = screens[n];
        const u32 sw = std::min(s.screen_w, to.w), sh = std::min(s.screen_h, to.h);  // what's used of it: less with the console in its player's hands
        // (the crop is in the picture's own lines, the lowest first as all here: the screen turns it afterwards)
        if (sw != crop_w || sh != crop_h) crop_w = sw, crop_h = sh, dkSwapchainSetCrop(chain, 0, 0, sw, sh);
        const bool changed = s.copy && filter_made && filtered(s, copies[s.addr].w, copies[s.addr].h, copies[s.addr].quarters);
        const bool larger = s.copy && 5 * copies[s.addr].w * s.part[2] >= 6 * s.w;
        const ::Place all = s.all();
        pass(to, changed ? filter_program : larger ? mean_program : s.copy ? show_program : yuv_program, all.x, all.w, all.h, all.y);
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
        if (sharing && picture) share(s);
        slots[slot].busy = true, submit(&slots[slot].fence);
        dkQueuePresentImage(queue, chain, n);
        if (static bool said; !said && dkQueueIsInErrorState(queue)) said = true, LOG("[dk] the chip refused something\n");
        next_slot();
    }

    void paint(const Packet &p) override {
        if (!ok) return;
        const bool wait = !can_wait(p) || patient;
        prepare(p.keys, wait || first), first = false, write_new(false);
        for (u32 k = 0; k < 2; k++) if (!program[k] && want[k].n) program[k] = program_for(want[k]);
        if (!p.uploads.empty()) {
            ready.clear();
            for (const Upload &u : p.uploads) ready.push_back(upload(p, u));
            dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
        }
        for (const Op &o : p.ops) switch (o.kind) {
            case Op::UPLOAD: {
                const u32 id = p.uploads[o.at].id;
                if (textures.size() <= id) textures.resize(id + 64);
                drop(textures[id]), textures[id] = ready[o.at];
                break;
            }
            case Op::DROP: drop(textures[o.at]); break;
            case Op::BIND: bind(p.binds[o.at]); break;
            case Op::DRAW: draw(p, p.draws[o.at]); break;
            case Op::COPY: copy(p.copies[o.at]); break;
            case Op::DROP_COPY: drop(copies[o.at]), copies.erase(o.at); break;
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
            case Op::PEEK: peek(p.peeks[o.at]); break;
            case Op::REMEMBER: remember(p.path); break;
            case Op::LOOK: {
                const Look &l = p.looks[o.at];
                const Image &i = copies[l.addr];
                if (!*l.w) *l.w = i.w, *l.h = i.h;
                const u8 *d = read_back(i, *l.w, *l.h, {{0, 0, l.across, l.down}, {6}}).cpu;
                l.to->assign(d, d + 4 * *l.w * *l.h);
                break;
            }
            case Op::FILTER: filter(p.texts[o.at]); break;
            case Op::AROUND: surround(p, p.arounds[o.at]); break;
            case Op::KEEP: { const Image &i = copies[o.at]; keep_picture(p.path, read_back(i, i.w, i.h, {{0, 0, 1, 1}, {6}}).cpu, i.w, i.h); break; }
        }
    }

    // ---- start and end
    static void error(void *, const char *where, DkResult r, const char *what) { LOG("[dk] %s: %d, %s\n", where, (int)r, what); }
    DkPainter(u32 s, void *screen, std::function<void()> b, std::function<void()> a) : window(screen), before(b), after(a) {
        by_changes = true;
        size.start(4 * s), writer.background = true, writer.waited = &not_waited;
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
        next_slot(), forget();
        dkCmdBufBindImageDescriptorSet(cmd, dkMemBlockGetGpuAddr(d), IMAGES);
        dkCmdBufBindSamplerDescriptorSet(cmd, dkMemBlockGetGpuAddr(d) + IMAGES * sizeof(DkImageDescriptor), SAMPLERS);
        hold(s);
        make_image(black, 1, 1, 1, DkImageFormat_RGBA8_Unorm, 0);
        const DkImage *shown[SCREENS];
        for (u32 k = 0; k < SCREENS; k++) make_image(screens[k], SCREEN_W, SCREEN_H, 1, DkImageFormat_RGBA8_Unorm, DkImageFlags_UsageRender | DkImageFlags_UsagePresent), shown[k] = &screens[k].img;
        DkSwapchainMaker w;
        dkSwapchainMakerDefaults(&w, dev, window, shown, SCREENS);
        chain = dkSwapchainCreate(&w);
        if (!chain) { ok = false; return; }
        dkSwapchainSetSwapInterval(chain, 1);
        const u32 none = 0;
        fill(view(black), (const u8 *)&none, 4, 1, 1);
        dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
        for (u32 t = 0; t < 8; t++) bind_texture(t, black, sampler(NEAREST, NO_LIMIT, false));
        targets(efb, &depth), scissor_box(0, 0, efb.w, efb.h), masks(DkColorMask_RGBA), depth_state(true, 7, true);
        const float dark[4] = {0, 0, 0, 1};
        dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, dark), dkCmdBufClearDepthStencil(cmd, true, 1, 0, 0);
    }
    bool start_programs() {
        const Shader *v = shader(true, k_full_v);
        // The frame buffer's formats when it's copied: as paint.cpp has it
        copy_program = {v, shader(false, copy_text("modes.x"))};
        show_program = {v, shader(false, std::string("layout(binding = 8) uniform sampler2D map;\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\n") + k_show_text)};
        mean_program = {v, shader(false, std::string("layout(binding = 8) uniform sampler2D map;\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\n") + k_mean_text)};
        yuv_program = {v, shader(false, std::string("layout(binding = 8) uniform sampler2D map;\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\n") + k_yuv_text)};
        over_program = {v, shader(false, std::string("layout(binding = 8) uniform sampler2D map;\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\n") + k_over_text)};
        tile_program = {v, shader(false, std::string("layout(binding = 8) uniform sampler2D map;\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 frag;\n") + k_tile_text)};
        return v->ok && tile_program.f->ok && copy_program.f->ok && show_program.f->ok && mean_program.f->ok && yuv_program.f->ok && over_program.f->ok;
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

Painter *new_dk_painter(u32 scale, void *window, const std::function<void()> &before, const std::function<void()> &after) {
    auto p = std::make_unique<DkPainter>(scale, window, before, after);
    return p->ok && p->start_programs() ? p.release() : nullptr;
}
#endif
