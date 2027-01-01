// The half of the renderer that reads the console's registers and memory, and says in packets what's to be drawn (paint.h). It keeps what's
// known of textures and copies; what OpenGL has of them is the painter's.
#include <algorithm>
#include <bitset>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <memory>
#include <mutex>
#include <unordered_map>

#ifdef __ARM_FEATURE_CRYPTO
#include <arm_neon.h>
#endif

#include "../hw/system.h"
#include "../input/link.h"
#include "between.h"
#include "blocks.h"
#include "paint.h"
#include "wide.h"

namespace {
u64 hash_bytes(const u8 *p, u32 n, u64 h = 0x9E3779B97F4A7C15ull) {
#ifdef __ARM_FEATURE_CRYPTO
    // Whole textures, megabytes of them in each field: a round of AES for each sixteen bytes is one step of the processor's, where a product takes three. Two
    // that differ in any one place go on being two whatever comes after, as with the products
    if (n >= 64) {
        static constexpr u64 k_start[8] = {0x243F6A8885A308D3, 0x13198A2E03707344, 0xA4093822299F31D0, 0x082EFA98EC4E6C89, 0x452821E638D01377, 0xBE5466CF34E90C6C, 0xC0AC29B7C97C50DD, 0x3F84D5B5B5470917};
        const uint8x16_t by = vreinterpretq_u8_u64(vdupq_n_u64(h));
        const auto turn = [](uint8x16_t v, uint8x16_t with) { return vaesmcq_u8(vaeseq_u8(v, with)); };
        uint8x16_t v[4];
        for (u32 k = 0; k < 4; k++) v[k] = turn(by, vreinterpretq_u8_u64(vld1q_u64(k_start + 2 * k)));
        for (; n >= 64; n -= 64, p += 64) {
            asm volatile("prfm pldl2keep, [%0, #1536]" :: "r"(p));
            __builtin_prefetch(p + 384);
            v[0] = turn(v[0], vld1q_u8(p)), v[1] = turn(v[1], vld1q_u8(p + 16)), v[2] = turn(v[2], vld1q_u8(p + 32)), v[3] = turn(v[3], vld1q_u8(p + 48));
        }
        const uint64x2_t all = vreinterpretq_u64_u8(turn(turn(turn(turn(v[0], v[1]), v[2]), v[3]), by));
        h = vgetq_lane_u64(all, 0) ^ vgetq_lane_u64(all, 1);
    }
#else
    if (n >= 64) {  // (whole textures: four at once, which the processor does side by side)
        u64 a = h, b = h + 1, c = h + 2, d = h + 3;
        for (; n >= 32; n -= 32, p += 32) {
            __builtin_prefetch(p + 512);
            u64 v[4];
            memcpy(v, p, 32);
            a = (a ^ v[0]) * 0xFF51AFD7ED558CCDull, b = (b ^ v[1]) * 0xFF51AFD7ED558CCDull, c = (c ^ v[2]) * 0xFF51AFD7ED558CCDull, d = (d ^ v[3]) * 0xFF51AFD7ED558CCDull;
            a ^= a >> 32, b ^= b >> 32, c ^= c >> 32, d ^= d >> 32;
        }
        h = ((a * 31 ^ b) * 0x100000001B3ull ^ c) * 0x100000001B3ull ^ d;
    }
#endif
    for (; n >= 8; n -= 8, p += 8) { u64 v; memcpy(&v, p, 8); h = (h ^ v) * 0xFF51AFD7ED558CCDull, h ^= h >> 32; }
    for (; n; n--) h = (h ^ *p++) * 0x100000001B3ull;
    return h;
}

// A quarter of it, or an eighth, in strips of 128 bytes
u64 hash_part(const u8 *p, u32 n, u32 which, u32 of) {
    u64 h = 1;
#ifdef __ARM_FEATURE_CRYPTO
    // Strips this far apart aren't what a processor fetches by itself, and memory takes longer to begin to answer than a dozen of them to be looked at: they're
    // asked for that much before, to the large cache, and from it a little before
    const auto turn = [](uint8x16_t v, const u8 *with) { return vaesmcq_u8(vaeseq_u8(v, vld1q_u8(with))); };
    const u32 step = 128 * of, far = 12 * step, near = 2 * step;
    uint8x16_t v[4] = {vdupq_n_u8(1), vdupq_n_u8(2), vdupq_n_u8(3), vdupq_n_u8(4)};
    u32 at = 128 * which;
    for (; at + 128 <= n; at += step) {
        const u8 *const q = p + at;
        if (at + far + 128 <= n) asm volatile("prfm pldl2keep, [%0]\n\tprfm pldl2keep, [%0, #64]" :: "r"(q + far));
        __builtin_prefetch(q + near), __builtin_prefetch(q + near + 64);
        v[0] = turn(v[0], q), v[1] = turn(v[1], q + 16), v[2] = turn(v[2], q + 32), v[3] = turn(v[3], q + 48);
        v[0] = turn(v[0], q + 64), v[1] = turn(v[1], q + 80), v[2] = turn(v[2], q + 96), v[3] = turn(v[3], q + 112);
    }
    u8 all[64];
    for (u32 k = 0; k < 4; k++) vst1q_u8(all + 16 * k, v[k]);
    h = hash_bytes(all, 64);
#else
    const u32 far = 3 * 128 * of;
    u32 at = 128 * which;
    for (; at + 128 <= n; at += 128 * of) {
        if (at + far < n) __builtin_prefetch(p + at + far), __builtin_prefetch(p + at + far + 64);
        h = hash_bytes(p + at, 128, h);
    }
#endif
    return at < n ? hash_bytes(p + at, n - at, h) : h;
}

struct FrontRenderer final : Renderer {
    const std::unique_ptr<Painter> painter;
    std::unique_ptr<Packet> packet = std::make_unique<Packet>();
    Uniforms uniforms, told;  // now, and what the packet's made of
    bool fills = false;
    ShaderKey keys[2];
    bool was_at_once = false;      // the first of them is with the constant alpha
    bool stale[2] = {true, true};  // the registers changed since each key was made
    u64 divided_by = 0;   // divisors, of the last drawing
    bool fog_by = false;  // and whether its fog goes by its vertices
    bool fading = false;           // see `fades`
    u32 frame = 0, copy_count = 0;

    struct Tex { u32 id = 0; u64 hash = 0, handed = 0; u32 checked = ~0u, copied = 0, used = 0, bytes = 0, same = 0; u64 quarters[4]{}, eighths[8]{}; bool over = false; std::vector<u64> parts; };  // same: how many times in a row it was found as it was; over: copies are painted over it
    struct KeyHash { size_t operator()(const TextureKey &k) const { return hash_bytes((const u8 *)&k, sizeof k); } };
    std::unordered_map<TextureKey, Tex, KeyHash> cache;
    std::vector<u32> free_ids;
    u32 next_id = 1;
    // A copy that's of one color all over, as those of a place that was cleared and nothing's been drawn in since: programs make the same dozens of them each
    // picture, to empty textures that they may draw something in. Once its texture has that, it isn't made again
    struct Even { u32 mode = ~0u; float color[4]{}; bool operator==(const Even &) const = default; };
    struct Blank { u32 x = 0, y = 0, w = 0, h = 0; bool rgb = false, alpha = false, z = false; float color[4]{}, depth = 0; } blank;  // the place of the frame buffer that's as its clearing left it
    bool blank_at(u32 x, u32 y, u32 w, u32 h) const { return x >= blank.x && y >= blank.y && x + w <= blank.x + blank.w && y + h <= blank.y + blank.h; }
    bool cleared(const Copied &c) {  // whether that changed anything
        const bool in = blank_at(c.x, c.y, c.w, c.h);
        const bool rgb = !c.clear_color || (in && blank.rgb && std::equal(c.color, c.color + 3, blank.color)), alpha = !c.clear_alpha || (in && blank.alpha && c.color[3] == blank.color[3]);
        const bool z = !c.clear_depth || (in && blank.z && c.z == blank.depth);
        if (rgb && alpha && z) return false;
        Blank b = in ? blank : Blank();
        b.x = c.x, b.y = c.y, b.w = c.w, b.h = c.h;
        if (c.clear_color) b.rgb = true, std::copy(c.color, c.color + 3, b.color);
        if (c.clear_alpha) b.alpha = true, b.color[3] = c.color[3];
        if (c.clear_depth) b.z = true, b.depth = c.z;
        return blank = b, true;
    }
    struct Copy { u32 width, height, stride, rows; u64 hash; bool shown; u32 used; u32 wide, tall; bool old = false; Even even = {}; u32 made = 0; bool taken = false; };  // what the frame buffer was copied to, by address (rows: of blocks, `stride` bytes each; wide, tall: its texture's size)
    std::unordered_map<u32, Copy> copies;
    // A copy whose lines are further apart than its own width asks can be a piece of something wider that's in memory: a tile that turns, among a scene's
    // others. It's painted over its place in that texture too, and again when that one is made again, as long as nobody has written there since
    struct Cell { u32 cols, rows, stride, format, seen; std::vector<Inlay> in; };  // seen: which textures there were (`had`) when its own were looked for
    std::unordered_map<u32, Cell> cells;  // by address
    u32 had = 0;                               // it's another one with each texture there is, or isn't any more
    struct Unit { u32 regs[5]; u32 time, copies, palettes; u64 handed; bool known; } units[8]{};  // what each texture unit has: the registers it came from, and when (handed: Tex's; 0 if it has none)

    explicit FrontRenderer(Painter *p) : painter(p) { static const bool t = getenv("BETWEEN"); middle.always = t; }

    // ---- packets: painted at once, or by another thread
    std::mutex mutex;
    // Each side sleeps on its own, and is woken only if it does, once the mutex is free: a call to the system each time is as long as painting some draws
    std::condition_variable moved, painted_some;
    bool painter_sleeps = false;
    u32 reader_sleeps = 0;
    template <class F> void sleep(std::unique_lock<std::mutex> &l, F until) {  // the reader's (or whoever waits for the painter)
        const At at(THE_READER, "waits for the painter");
        reader_sleeps++, painted_some.wait(l, until), reader_sleeps--;
    }
    std::deque<std::unique_ptr<Packet>> waiting, empty;
    u32 inside = 0, pictures = 0;  // packets and pictures that aren't painted yet
    u64 sent = 0, painted = 0;     // packets, so far
    bool apart = false, over = false;
    void add(Op::Kind k, u32 at) { packet->ops.push_back({k, at}); }
    Between middle;
    u64 busy_between = 0;  // ticks
    Wide wider;
    // One packet, and what comes back empty: it, or another if it's kept for the pictures in between
    std::unique_ptr<Packet> paint_one(std::unique_ptr<Packet> p) {
        wider.on = widen, wider.margin = margin;
        if (!painter->by_changes) p->whole();  // (who makes those in between asks for it, when there are any: it's four thousand bytes a draw)
        wider.before(*p);
        for (const Peeks &k : p->looked) *k.across = wider.across();
        if (!between) return painter->paint(*p), p->clear(), std::move(p);
        const u64 t0 = ticks_now();
        if (!middle.wants && wants) middle.wants = wants;
        middle.before(*p), painter->paint(*p);
        middle.field_ns = field_ns, middle.late = late, p = middle.after(std::move(p), [&](const Packet &q) { painter->paint(q); });
        // (what was waited for the screen isn't work)
        const u64 stood = painter->stood.exchange(0);
        middle.stood(ticks_ns(stood)), busy_between += ticks_now() - t0 - std::min(ticks_now() - t0, stood);
        if (!timeless) middle.spent(ticks_ns(ticks_now()), painter->gpu_ns, ticks_ns(busy_between));
        made_between = middle.made, refused_between = middle.refused, filled_between = middle.filled, seen_between = middle.shown, room_between = middle.room, thinking_between = middle.ticks;
        return p;
    }
    // A picture that may be left out is held back until it ends. One that isn't made of the copies the last one was (faces drawn once, for a menu) is
    // drawn after all, and what's in the others and not theirs, as new textures, is still done
    bool skipping = false;
    std::vector<std::unique_ptr<Packet>> held;
    void let_go(bool leave_out) {
        skipping = false;
        auto last = std::move(packet);
        for (auto &p : held) {
            if (leave_out) std::erase_if(p->ops, [](const Op &o) { return o.kind == Op::DRAW || o.kind == Op::COPY; }), p->draws.clear(), p->copies.clear();
            packet = std::move(p), send(), packet->clear();
            std::lock_guard l(mutex);
            empty.push_back(std::move(packet));
        }
        held.clear(), packet = std::move(last);
        if (!leave_out) return;
        keys[0].n = keys[1].n = 0, stale[0] = stale[1] = true;  // (what the painter was told with them, it wasn't)
        blank = {};
        for (auto &[to, c] : copies) c.even = {};
    }
    void send(bool picture = false) {
        if (packet->ops.empty()) return;
        if (skipping) {
            held.push_back(std::move(packet));
            std::lock_guard l(mutex);
            if (empty.empty()) packet = std::make_unique<Packet>();
            else packet = std::move(empty.front()), empty.pop_front();
            return;
        }
        if (!apart) {
            const u64 t0 = ticks_now();
            sent++, packet = paint_one(std::move(packet)), painted++;
            painting += ticks_now() - t0, programs = painter->programs.load(), missing = painter->missing.load(), chip = painter->gpu_ns.load(), chip_showing = painter->showing_ns.load();
            return;
        }
        std::unique_lock l(mutex);
        if (picture) pictures++;
        inside++, sent++, waiting.push_back(std::move(packet));
        const bool wake = std::exchange(painter_sleeps, false);
        // One picture may wait while the next is made, and no more. With others in between a field's showing comes while they're painted, all in a row, and
        // the program would stop there with time to spare
        const u32 most = between ? 4 : 2;
        if (const auto room = [&] { return pictures < most && inside < 64; }; !room()) {
            if (wake) moved.notify_one();
            const u64 t0 = ticks_now();
            sleep(l, room), waited += ticks_now() - t0;
        } else if (wake) l.unlock(), moved.notify_one(), l.lock();
        if (empty.empty()) packet = std::make_unique<Packet>();
        else packet = std::move(empty.front()), empty.pop_front();
    }
    // What's drawn is in the packet before its vertices are: who sends it from anywhere but a drawing has to see that they are, too
    Gx *without = nullptr;  // whose they are, if they aren't
    void send_all() {
        if (Gx *const g = without) if (g->flush(); without) send_drawn(*g);
        if (skipping) let_go(false);
        send();
    }
    void finish() override {
        send_all();
        const u64 t0 = ticks_now();
        std::unique_lock l(mutex);
        sleep(l, [&] { return !inside; }), waited += ticks_now() - t0;
    }
    void paint_apart() override {
        for (std::unique_lock l(mutex);;) {
            while (!over && waiting.empty()) painter_sleeps = true, moved.wait(l);
            painter_sleeps = false;
            if (waiting.empty()) return;
            auto p = std::move(waiting.front());
            waiting.pop_front(), p->next = nullptr;
            for (const auto &w : waiting) if (!w->copies.empty()) { p->next = &w->copies[0]; break; }  // (it stays there while this one is painted)
            middle.behind_by(pictures);
            l.unlock();
            const At at(THE_PAINTER, "paints");
            const u64 t0 = ticks_now();
            const u32 shown = p->shown.size();
            p = paint_one(std::move(p));
            painting += ticks_now() - t0, programs = painter->programs.load(), missing = painter->missing.load(), chip = painter->gpu_ns.load(), chip_showing = painter->showing_ns.load();
            l.lock();
            empty.push_back(std::move(p)), inside--, painted++, pictures -= shown;
            if (reader_sleeps) l.unlock(), painted_some.notify_all(), l.lock();
        }
    }
    void set_apart(bool on) override {
        finish();
        std::unique_lock l(mutex);
        apart = on, over = !on, moved.notify_all(), painted_some.notify_all();
    }
    u32 last_shown = 0;
    void keep(const std::string &path) override { if (copies.contains(last_shown)) packet->path = path, add(Op::KEEP, last_shown), send_all(); }
    bool look(u32 addr, std::vector<u8> &to, u32 &w, u32 &h) override {
        if (addr &= PHYS; !copies.contains(addr) && !copies.contains(addr = last_shown)) return false;  // (it was shown from inside one)
        w = h = 0, add(Op::LOOK, packet->looks.size()), packet->looks.push_back({addr, &to, &w, &h}), finish();
        return !to.empty();
    }
    void remember(const std::string &path) override { packet->path = path, add(Op::REMEMBER, 0), send_all(); }

    // ---- textures
    u64 sample_hash(System &s, u32 addr, u32 stride, u32 rows) {  // a few lines of what a copy covers, to see if somebody wrote there since
        u64 h = 1;
        for (u32 k = 0; k < 16; k++) { const u32 a = addr + rows * k / 16 * stride; if (s.is_ram(a, stride)) h = hash_bytes(s.ram(a), stride, h); }
        return h;
    }
    void texture(Gx &g, u32 t) {
        const u32 base = t & 4 ? 0xA8 : 0x88, n = t & 3, im = g.bp[base + n], tl = g.bp[base + 16 + n];
        const u32 regs[5] = {im, tl, g.bp[base + 12 + n], g.bp[(t & 4 ? 0xA0 : 0x80) + n], g.bp[(t & 4 ? 0xA4 : 0x84) + n]};
        Unit &unit = units[t];
        if (unit.known && unit.copies == copy_count && !memcmp(unit.regs, regs, sizeof regs) && (unit.time == g.texture_time || (unit.palettes == g.palettes && unit.handed >= g.said_in && unit.handed))) return;
        memcpy(unit.regs, regs, sizeof regs), unit.time = g.texture_time, unit.copies = copy_count, unit.palettes = g.palettes, unit.handed = 0, unit.known = true;
        const u64 t0 = ticks_now();
        find_texture(g, t, base, n, im, tl);
        g_spent.textures += ticks_now() - t0;
    }
    // Where the textures are that were read since the last copy with their points as they are, none between two. A copy to where one of them was is that one
    // with something more on it, as a map of what's dirty and what's been cleaned: at twice the size each of its points would be four alike, and what's then
    // drawn with it, smoothly, would have edges like stairs
    std::vector<u32> as_they_are;
    void bind(u32 t, u32 id, bool copy, const Gx &g, bool mips, u32 w = 0, u32 h = 0) {
        if (const u32 mode = g.bp[(t & 4 ? 0xA0 : 0x80) + (t & 3)]; !(mode >> 4 & 1)) as_they_are.push_back(g.sys.bus(g.bp[(t & 4 ? 0xB4 : 0x94) + (t & 3)] << 5));
        add(Op::BIND, packet->binds.size());
        packet->binds.push_back({t, id, g.bp[(t & 4 ? 0xA0 : 0x80) + (t & 3)], g.bp[(t & 4 ? 0xA4 : 0x84) + (t & 3)], copy, mips, w, h});
    }
    // ---- others in place of the program's (mods/textures.h). What each of ours has now, so that one that comes late isn't put where there's something else
    Textures *textures_of = nullptr;
    u64 room = 0, taken = 0;                      // of the chip's memory for them, in bytes
    struct Content { u64 hash = 0; u32 size = 0; };
    std::vector<Content> content;
    void pack(Textures *t, u64 most) override {
        textures_of = t, room = most, taken = 0, content.clear();
        for (auto &[k, x] : cache) x.hash = 0, x.same = 0, x.checked = ~0u;  // (all of them again, as they're wanted)
        for (Unit &u : units) u.known = false;
    }
    void has(u32 id, u64 hash, u32 size) {
        if (content.size() <= id) content.resize(id + 256);
        taken += size - (u64)content[id].size, content[id] = {hash, size};
    }
    void replace(u32 id, u64 hash, const Textures::Got &i) {
        if (taken + i->bytes.size() > room) return;
        has(id, hash, i->bytes.size());
        add(Op::REPLACE, packet->replaced.size()), packet->replaced.push_back({id, i});
    }
    void replace_some() {  // those that were read, a few in each field: the chip has to be given them
        Textures::Asked who;
        Textures::Got i;
        for (u32 bytes = 0; bytes < 3 << 20 && textures_of->next(who, i);)
            if (who.id < content.size() && content[who.id].hash == who.hash) replace(who.id, who.hash, i), bytes += i->bytes.size();
    }
    bool replaced(System &s, const TextureKey &k, const Tex &x, const u8 *tlut) {
        const u8 *const p = s.ram(k.addr);
        const u32 bytes = texture_bytes(k.format, k.width, k.height);
        const Textures::Name n = Textures::name_of(p, bytes, k.width, k.height, k.format, k.levels > 1, tlut);
        if (textures_of->keeps) textures_of->keep(n, p, bytes, tlut, k.tlut_format);
        const Textures::Got i = textures_of->get(n, {x.id, x.hash}, k.levels);
        return i && (replace(x.id, x.hash, i), content[x.id].size);
    }
    // A large texture is looked at in so many parts, of whole rows of blocks: programs that move some tile of it have it all read again at each move, when only
    // a part is another
    static constexpr u32 PARTS = 32, LARGE = 1 << 16;
    static u32 part_at(const TextureKey &k, u32 n) {  // its first row
        const u32 b = texture_block_rows(k.format);
        return n == PARTS ? k.height : (k.height + b - 1) / b * n / PARTS * b;
    }
    // What's another in it since the last time, if it's little; if not, all of it has to be given
    bool upload_parts(System &s, const TextureKey &k, const Tex &x, const std::vector<u64> &before, const u8 *tlut) {
        if (textures_of || before.size() != PARTS || x.parts.size() != PARTS) return false;
        u32 others = 0;
        for (u32 n = 0; n < PARTS; n++) others += before[n] != x.parts[n];
        if (others > PARTS / 2) return false;
        const u32 colors = tlut ? 2 * (k.format == 8 ? 16 : k.format == 9 ? 256 : 16384) : 0;
        for (u32 n = 0, m; n < PARTS; n = m) {
            m = n + 1;
            if (before[n] == x.parts[n]) continue;
            while (m < PARTS && before[m] != x.parts[m]) m++;
            const u32 y = part_at(k, n), rows = part_at(k, m) - y, at = texture_bytes(k.format, k.width, y), size = texture_bytes(k.format, k.width, rows);
            if (!rows) continue;
            add(Op::UPLOAD, packet->uploads.size());
            packet->uploads.push_back({x.id, k.width, k.height, k.format, 1, k.tlut_format, (u32)packet->raw.size(), (u32)packet->raw.size() + size, x.over, y, rows});
            u8 *raw = packet->raw.add(size + colors);
            memcpy(raw, s.ram(k.addr) + at, size);
            if (colors) memcpy(raw + size, tlut, colors);
        }
        return true;
    }
    void upload(System &s, const TextureKey &k, const Tex &x, const u8 *tlut) {
        if (textures_of) if (has(x.id, x.over ? 0 : x.hash, 0); !x.over && replaced(s, k, x, tlut)) return;
        const u32 colors = tlut ? 2 * (k.format == 8 ? 16 : k.format == 9 ? 256 : 16384) : 0;
        add(Op::UPLOAD, packet->uploads.size());
        packet->uploads.push_back({x.id, k.width, k.height, k.format, k.levels, k.tlut_format, (u32)packet->raw.size(), (u32)packet->raw.size() + x.bytes, x.over});
        u8 *raw = packet->raw.add(x.bytes + colors);
        memcpy(raw, s.ram(k.addr), x.bytes);
        if (colors) memcpy(raw + x.bytes, tlut, colors);
    }
    // Where a tile is in a texture, if it's one of its own
    static bool place(const TextureKey &k, u32 id, u32 to, const Cell &c, Inlay &p) {
        if (k.format != c.format || k.levels != 1 || to < k.addr || texture_bytes(k.format, k.width, 1) != c.stride) return false;
        const u32 off = to - k.addr, block = k.format == 6 ? 64 : 32, x = off % c.stride / block * (k.format < 3 ? 8 : 4), y = off / c.stride * (k.format ? 4 : 8);
        if (off % c.stride % block || x >= k.width || y >= k.height) return false;
        return p = {id, to, x, y, std::min(c.cols, k.width - x), std::min(c.rows, k.height - y)}, true;
    }
    void put(Inlay p, const Cell &c) {
        const Copy &from = copies[p.from];
        p.across = (float)p.w / from.wide, p.down = (float)p.h / from.tall;
        add(Op::INLAY, packet->inlays.size()), packet->inlays.push_back(p);
    }
    void put_cell(System &s, u32 to, u32 cols, u32 rows, u32 stride, u32 format) {
        Cell &c = cells[to];
        if (c.seen != had || c.cols != cols || c.rows != rows || c.stride != stride || c.format != format) {
            c = {cols, rows, stride, format, had, {}};
            Inlay p;
            for (auto &[k, x] : cache) if (x.id && place(k, x.id, to, c, p)) {
                if (!x.over && s.is_ram(k.addr, x.bytes)) x.over = true, upload(s, k, x, nullptr);
                c.in.push_back(p);
            }
        }
        for (const Inlay &p : c.in) put(p, c);
    }
    void find_texture(Gx &g, u32 t, u32 base, u32 n, u32 im, u32 tl) {
        TextureKey k{g.sys.bus(g.bp[base + 12 + n] << 5), (im & 0x3FF) + 1, (im >> 10 & 0x3FF) + 1, im >> 20 & 15, 1, 0, 0};
        System &s = g.sys;
        if (auto it = copies.find(k.addr); it != copies.end() && (!it->second.shown || g.chip[0])) {  // drawn before by the console itself
            Copy &c = it->second;
            const auto near = [](u32 a, u32 b) { return std::abs((int)a - (int)b) < 8; };
            // (or it was made in a corner of a larger one, as wide as its lines are far apart; or it's the first lines of one)
            const bool same = near(c.width, k.width) && near(c.height, k.height), part = k.width + 8 > c.width && c.stride == texture_bytes(k.format, k.width, 1);
            if ((same || part) && c.hash == sample_hash(s, k.addr, c.stride, c.rows)) {
                const u32 w = same ? c.width : k.width, h = same ? c.height : k.height;
                const bool other = w != c.wide || h != c.tall;
                c.used = frame, c.wide = w, c.tall = h, c.taken = true;
                return bind(t, k.addr, true, g, false, other ? w : 0, other ? h : 0);
            }
        }
        const u32 mode0 = g.bp[(t & 4 ? 0xA0 : 0x80) + n], mode1 = g.bp[(t & 4 ? 0xA4 : 0x84) + n];
        if (mode0 >> 5 & 3) k.levels = std::min<u32>((mode1 >> 8 & 255) / 16 + 1, 32 - __builtin_clz(std::max(k.width, k.height)));
        const u8 *tlut = nullptr;
        if (k.format >= 8 && k.format <= 10) {
            const u32 entries = k.format == 8 ? 16 : k.format == 9 ? 256 : 16384, at = 0x80000 + ((tl & 0x3FF) << 9);
            tlut = g.tmem + std::min(at, (u32)sizeof g.tmem - 2 * entries);
            k.tlut_format = tl >> 10 & 3, k.tlut = hash_bytes(tlut, 2 * entries);
        }
        Tex &x = cache[k];
        x.used = frame;
        if (!x.bytes) for (u32 l = 0; l < k.levels; l++) x.bytes += texture_bytes(k.format, std::max(1u, k.width >> l), std::max(1u, k.height >> l));
        if (x.checked != g.texture_time && x.hash && x.handed >= g.said_in && x.copied == copy_count) x.checked = g.texture_time;  // (Gx::said_in)
        if (x.checked != g.texture_time) {
            x.checked = g.texture_time, x.handed = g.handed(), x.copied = copy_count;
            if (!s.is_ram(k.addr, x.bytes)) return bind(t, 0, false, g, false);
            // One that hasn't changed for a while is looked at by quarters, a different one each time: what changes a texture seldom leaves a
            // quarter of it alone, and never four. After five seconds, by eighths
            const u32 which = x.same & 3, eighth = x.same & 7;
            const u8 *const from = s.ram(k.addr);
            if (x.same >= 300 && x.bytes >= 4096) {
                g_spent.hashed += x.bytes / 8;
                if (hash_part(from, x.bytes, eighth, 8) == x.eighths[eighth]) return x.same++, units[t].handed = x.handed, bind(t, x.id, false, g, k.levels > 1);
            } else if (x.same >= 36) {
                g_spent.hashed += x.bytes / 4;
                if (x.same >= 292) x.eighths[eighth] = hash_part(from, x.bytes, eighth, 8);
                if (hash_part(from, x.bytes, which, 4) == x.quarters[which]) return x.same++, units[t].handed = x.handed, bind(t, x.id, false, g, k.levels > 1);
            }
            std::vector<u64> before;
            u64 h;
            if (x.bytes < LARGE || k.levels > 1) h = hash_bytes(from, x.bytes) | 1;
            else {
                before.swap(x.parts), x.parts.resize(PARTS);
                for (u32 n = 0, at = 0, to; n < PARTS; n++, at = to) to = texture_bytes(k.format, k.width, part_at(k, n + 1)), x.parts[n] = to > at ? hash_bytes(from + at, to - at) : 0;
                h = hash_bytes((const u8 *)x.parts.data(), 8 * PARTS) | 1;
            }
            x.same = h == x.hash && x.same < 36 ? x.same + 1 : 0;
            if (x.same > 32) x.quarters[which] = hash_part(from, x.bytes, which, 4);
            g_spent.hashed += x.bytes;
            if (h != x.hash) {
                if (!x.hash) before.clear();
                x.hash = h;
                if (!x.id) {
                    textures++;
                    if (free_ids.empty()) x.id = next_id++;
                    else x.id = free_ids.back(), free_ids.pop_back();
                    had++;
                }
                Inlay p;
                for (const auto &[to, c] : cells) if (place(k, x.id, to, c, p)) if (!x.over) x.over = true, before.clear();
                if (!upload_parts(s, k, x, before, tlut)) upload(s, k, x, tlut);
                if (x.over) for (const auto &[to, c] : cells) if (place(k, x.id, to, c, p)) {
                    const Copy &made = copies[to];
                    if (made.hash == sample_hash(s, to, made.stride, made.rows)) put(p, c);
                }
            }
        }
        units[t].handed = x.handed;
        bind(t, x.id, false, g, k.levels > 1);
    }

    // ---- drawing
    static bool tell() { static const bool t = getenv("DRAWS"); return t; }
    // A film with only one field's lines in each picture: a texture of 8 by 4, its rows all there and none in turn, leaves the others out by the test of alpha,
    // for an interlaced screen doesn't show them before the next picture, with those, is there. Here every line is seen, and in them whatever is behind the film:
    // it's drawn whole. (A film is three planes, one of brightness and two of color)
    static bool by_fields(Gx &g, u32 used) {
        const u32 test = g.bp[0xF3];
        const auto one = [](u32 how, u32 with, u32 a) { return (how & 1 && a < with) || (how & 2 && a == with) || (how & 4 && a > with); };
        const auto goes = [&](u32 a) { const bool x = one(test >> 16 & 7, test & 255, a), y = one(test >> 19 & 7, test >> 8 & 255, a); return test >> 22 & 3 ? x || y : x && y; };
        if ((test >> 23 & 1) || goes(0) == goes(255)) return false;
        u32 planes = 0, rows = 0;
        for (u32 t = 0; t < 8; t++) if (used >> t & 1) {
            const u32 base = t & 4 ? 0xA8 : 0x88, im = g.bp[base + (t & 3)], at = g.sys.bus(g.bp[base + 12 + (t & 3)] << 5);
            if ((im >> 20 & 15) != 1) return false;
            if ((im & 0xFFFFF) != (7 | 3 << 10)) { planes++; continue; }
            if (!g.sys.is_ram(at, 32)) return false;
            u64 row[4];
            memcpy(row, g.sys.ram(at), 32);
            rows += row[0] == row[2] && row[1] == row[3] && row[0] == ~row[1] && (!row[0] || !row[1]);
        }
        return planes == 3 && rows == 1;
    }
    bool was_by_fields = false;

    void draw(Gx &g) override {
        g.draws++;
        const u32 gen = g.bp[0], z = g.bp[0x40];
        u32 blend = g.bp[0x41];
        if ((gen >> 14 & 3) == 3 && g.mode == 0) return;
        if ((blend & 0xFE1) == 0x101) blend &= ~3u;  // (blended with all of its own and nothing of what's there: not blended)
        // the textures its stages use
        u32 used = 0;
        for (u32 n = 0; n <= (gen >> 10 & 15); n++) { const u32 r = g.bp[0x28 + n / 2] >> (n & 1 ? 12 : 0); if (r >> 6 & 1) used |= 1 << (r & 7); }
        for (u32 n = 0; n < (gen >> 16 & 7) && n < 4; n++) used |= 1 << (g.bp[0x27] >> 6 * n & 7);
        for (u32 t = 0; t < 8; t++) if (used >> t & 1) texture(g, t);
        const u32 test = g.bp[0xF3];
        const bool whole = __builtin_popcount(used) == 4 && by_fields(g, used);
        if (whole) g.bp[0xF3] = 0x3F0000;
        if (whole != was_by_fields) was_by_fields = whole, g.fresh |= Gx::OF_KEY | Gx::OF_ALPHA;
        if (g.fresh & Gx::OF_KEY) stale[0] = stale[1] = true;
        // (the quick programs leave a coordinate undivided if its matrices say so: that's of the key too)
        if (g_quick_colors && !g.chip[0] && (g.fresh & (Gx::OF_KEY | Gx::OF_INDEX) || (g.dirty_xf && g.xf_new & 0xFF00000000FF)))
            if (const u64 by = divisors(g); by != divided_by) divided_by = by, stale[0] = stale[1] = true;
        if (g_quick_colors && !g.chip[0] && g.fresh & (Gx::OF_KEY | Gx::OF_FOG | Gx::OF_PROJ | Gx::OF_VIEW)) {
            if (const bool by = fog_by_place(g) > 0; by != fog_by) fog_by = by, stale[0] = stale[1] = true;
            g.fresh |= Gx::OF_FOG;
        }
        const bool may_fade = g.fresh & (Gx::OF_KEY | Gx::OF_TEV);
        s32 changed = -1;
        if (const u32 registers = g.fresh & Gx::OF_UNIFORMS; packet->changes.from.empty() || g.dirty_xf || registers) {
            const u64 matrices = g.dirty_xf ? std::exchange(g.xf_new, 0) : 0;
            fill_uniforms(g, uniforms, matrices, registers), g.dirty_xf = false;
            changed = packet->changes.from.size(), packet->changes.add(uniforms, told, matrices, registers);
            fills = std::fabs(uniforms.view[0]) > 0.75f && std::fabs(uniforms.view[1]) > 0.6f;
        }
        g.fresh = 0;
        if (tell()) {
            g.share.all();
            LOG("[gl] %zu indexes, layout %x, z %x, blend %x, tev %u, textures %x:", g.ib.size() - g.ib_from, g.layout.mask, z, blend, (gen >> 10 & 15) + 1, used);
            if (g.layout.mask & V_COL0) LOG(" color %08x,", __builtin_bswap32(*(const u32 *)&g.vb[g.vb_from + g.layout.at[4]]));
            if (g.layout.mask & V_TEX0) for (u32 k = 0; k < 3; k++) { float c[2]; memcpy(c, &g.vb[g.vb_from + g.layout.size * g.ib[g.ib_from + k] + g.layout.at[6]], 8); LOG(" (%g %g)", c[0], c[1]); }
            for (u32 t = 0; t < 8; t++) if (used >> t & 1) {
                const u32 b = (t & 4 ? 0xA8 : 0x88) + (t & 3), im = g.bp[b];
                LOG(" %u %ux%u format %u at %08x", t, (im & 0x3FF) + 1, (im >> 10 & 0x3FF) + 1, im >> 20 & 15, (g.bp[b + 12] & 0xFFFFFF) << 5);
            }
            const float *p = (const float *)(g.vb.data() + g.vb_from);
            const float *m = g.xf + 4 * (g.mtx_a & 63), *q = (const float *)&g.xf_reg[0x20];
            float e[3];
            for (int r = 0; r < 3; r++) e[r] = m[4 * r] * p[0] + m[4 * r + 1] * p[1] + m[4 * r + 2] * p[2] + m[4 * r + 3];
            LOG(", at %g %g %g, seen %g %g %g, projection %g %g %g %g %g %g %x, scissor %x %x\n", p[0], p[1], p[2], e[0], e[1], e[2], q[0], q[1], q[2], q[3], q[4], q[5],
                g.xf_reg[0x26], g.bp[0x20], g.bp[0x21]);
            LOG("     channels %x %x %x %x, ambient %x, material %x, stages", g.xf_reg[0xE], g.xf_reg[0xF], g.xf_reg[0x10], g.xf_reg[0x11], g.xf_reg[0xA], g.xf_reg[0xC]);
            for (u32 n = 0; n <= (gen >> 10 & 15); n++) LOG(" %06x %06x", g.bp[0xC0 + 2 * n], g.bp[0xC1 + 2 * n]);
            LOG(", colors");
            for (u32 n = 0; n < 4; n++) LOG(" (%d %d %d %d)", g.tev_color[n][0], g.tev_color[n][1], g.tev_color[n][2], g.tev_color[n][3]);
            for (u32 n = 0; n < 4; n++) LOG(" [%d %d %d %d]", g.tev_const[n][0], g.tev_const[n][1], g.tev_const[n][2], g.tev_const[n][3]);
            LOG(", alpha test %x, fog %x\n", g.bp[0xF3], g.bp[0xF1]);
            if (gen >> 16 & 7) {
                LOG("     bent by"); for (u32 n = 0; n <= (gen >> 10 & 15); n++) LOG(" %06x", g.bp[0x10 + n]);
                LOG(", maps %x, scales %x %x, matrices", g.bp[0x27], g.bp[0x25], g.bp[0x26]); for (u32 n = 6; n < 15; n++) LOG(" %06x", g.bp[n]);
                LOG(", coordinates"); for (u32 n = 0; n < (g.xf_reg[0x3F] & 15); n++) LOG(" %x", g.xf_reg[0x40 + n]);
                LOG("\n");
            }
        }
        blank = {};
        // A constant alpha is written with the color by whatever has no other use for its own: what isn't blended, or not by it, or writes no color
        const bool constant = (g.bp[0x43] & 7) == 1 && blend >> 4 & 1 && g.bp[0x42] >> 8 & 1;
        if (constant && !(blend & 8)) blend &= ~0x803u;
        const bool logic = (blend & 0x803) == 2, by_its_own = (blend & 0x801) == 1 && ((blend >> 8 & 6) == 4 || (blend >> 5 & 6) == 4), at_once = constant && !logic && !by_its_own;
        Draw d{gen, z, blend, g.bp[0x42], g.bp[0x43], {g.bp[0x20], g.bp[0x21], g.bp[0x59]}, {g.xf_reg[0x1F], g.xf_reg[0x1C]}, g.mode, g.layout.mask, g.layout.size,
               (u32)g.vb_from, (u32)(g.vb.size() - g.vb_from), (u32)g.ib_from, (u32)(g.ib.size() - g.ib_from), {-1, -1}, changed, constant && !at_once, at_once, used, fills, g.bp[0x22] >> (g.mode == 2 ? 8 : 0) & 255, 0};
        if (at_once != was_at_once) was_at_once = at_once, stale[0] = true;
        if (stale[0] || may_fade) fading = !g.chip[0] && fades(g);
        if (fading && !between) {
            if (!(g.xf_reg[0x10] & 1)) d.ib_count = g.xf_reg[0xC] & 0xFF ? d.ib_count : 0;
            else if (g.layout.mask & V_COL0) d.fades = g.layout.at[4];
        }
        for (u32 pass = 0; pass <= d.constant; pass++) if (stale[pass]) {
            stale[pass] = false;
            const ShaderKey k = shader_key(g, pass || at_once);
            if (k == keys[pass]) continue;
            keys[pass] = k, d.key[pass] = packet->keys.size(), packet->keys.push_back(k);
        }
        g.bp[0xF3] = test;
        add(Op::DRAW, packet->draws.size()), packet->draws.push_back(d), draws_made++, without = &g;
        if (packet->draws.size() >= 32 || g.vb.size() > 1 << 20) send_drawn(g);
    }
    // (the vertices are made where the packet that takes them will have them; it leaves its own empty ones)
    void send_drawn(Gx &g, bool picture = false) {
        g.share.all(), g.vb.full(), g.ib.full();
        for (Draw &d : packet->draws) if (d.fades) {
            u32 at = d.vb + d.fades + 3;
            const u32 end = d.vb + d.vb_size;
            while (at < end && !g.vb[at]) at += d.size;
            if (at >= end) d.ib_count = 0;
        }
        packet->vb.swap(g.vb), packet->ib.swap(g.ib), without = nullptr;
        send(picture);
        g.vb.store = painter->stores[0], g.ib.store = painter->stores[1];
        g.vb.clear(), g.ib.clear(), g.vb_from = g.ib_from = 0;
    }

    // ---- the frame buffer's copies
    u32 same_way = 0;
    struct Made { u32 to, cols, rows; bool operator==(const Made &) const = default; };
    std::vector<Made> copies_made, copies_before;  // this picture's, and the last one's. (Most programs show two places in turn: which one isn't told)
    void changed_copies() { copy_count++; for (Unit &u : units) u.known = false; }
    void copy(Gx &g) override {
        const u32 v = g.bp[0x52], src = g.bp[0x49], size = g.bp[0x4A], x = src & 0x3FF, y = src >> 10 & 0x3FF, w = (size & 0x3FF) + 1, h = (size >> 10 & 0x3FF) + 1;
        const u32 to = g.sys.bus(g.bp[0x4B] << 5), stride = (g.bp[0x4D] & 0x3FF) << 5;
        changed_copies();
        const bool shown = v >> 14 & 1, half = v >> 9 & 1 && !shown, depth = (g.bp[0x43] & 7) == 3 && !shown;
        const u32 rows = shown ? std::min(1024u, h * 256 / std::max(1u, v >> 10 & 1 ? g.bp[0x4E] & 0x1FF : 256u)) : half ? h / 2 : h, cols = half ? w / 2 : w;
        const u32 f = v >> 3 & 15, format = shown ? 6 : (f >> 1) | (f & 1) << 3, lines = shown ? rows : (rows + (format ? 3 : 7)) / (format ? 4 : 8), ar = g.bp[0x4F], gb = g.bp[0x50], blend = g.bp[0x41];
        if (tell()) LOG("[gl] copy of %u,%u %ux%u to %08x: %ux%u, stride %u, %s format %u%s %04x%04x, blend %x, pixels %x\n", x, y, w, h, to, cols, rows, stride, shown ? "shown," : "", format, v >> 11 & 1 ? ", cleared" : "", ar, gb, blend, g.bp[0x43]);
        // A picture can be left out if those before it all went the same way: the same copies, all made again each time, and all cleared at the end
        copies_made.push_back({shown ? 0 : to, cols, rows});
        if (const size_t n = copies_made.size(); skipping && !(n <= copies_before.size() && copies_before[n - 1] == copies_made[n - 1] && shown == (n == copies_before.size()))) let_go(false);
        const bool left_out = shown && skipping;
        bool next = false;
        if (shown) {
            if (left_out) send_drawn(g), let_go(true), skipped++;
            new_one = true;
            looked_at_picture();
            same_way = copies_made == copies_before && v >> 11 & 1 ? same_way + 1 : 0, copies_before.swap(copies_made), copies_made.clear();
            next = hurry && same_way >= 8 && !left_out;
            if (between) keys[0].n = keys[1].n = 0, stale[0] = stale[1] = true;  // (each picture must stand by itself)
        }
        if (left_out) {
            if (Copy &c = copies[to]; c.stride) c.old = true, c.used = frame, c.hash = sample_hash(g.sys, to, stride, lines);
            return;
        }
        const bool a_texture = !shown && !depth && !(cols & (cols - 1)) && !(rows & (rows - 1)) && cols * rows <= 1 << 18;
        u32 wide = cols, tall = shown ? h : rows;  // (what the one before was used as)
        if (const auto it = copies.find(to); it != copies.end() && !shown && !it->second.shown && it->second.width == cols && it->second.height == rows && it->second.stride == stride) wide = it->second.wide, tall = it->second.tall;
        Copied c = {to, x, y, w, h, cols, shown ? h : rows, format, format | (!shown && v >> 15 & 1 ? 16 : 0) | (depth ? 32 : 0) | ((g.bp[0x43] & 7) == 1 ? 0 : 64), half, depth,
                                  (v >> 11 & 1) != 0, (blend >> 3 & 1) != 0, (blend >> 4 & 1) != 0, (g.bp[0x40] >> 4 & 1) != 0, shown,
                                  {(ar & 255) / 255.0f, (gb >> 8 & 255) / 255.0f, (gb & 255) / 255.0f, (ar >> 8 & 255) / 255.0f}, (float)(g.bp[0x51] / 16777215.0), wide, tall};
        c.from_itself = a_texture && std::find(as_they_are.begin(), as_they_are.end(), to) != as_they_are.end();
        as_they_are.clear();
        Even even;
        if (!shown && !between && !widen && (depth ? blank.z : blank.rgb && blank.alpha) && blank_at(x, y, w, h)) {
            even.mode = c.mode;
            if (depth) even.color[0] = blank.depth;
            else std::copy(blank.color, blank.color + 4, even.color);
        }
        if (const auto it = copies.find(to); even.mode != ~0u && it != copies.end() && !it->second.shown && it->second.even == even && it->second.width == cols && it->second.height == rows) c.kept = true;
        // One that nothing was drawn with since it was made the last time is for the program to look at. And so is one that keeps what was done to it: where
        // it's dirty is asked of it at every step. It changes little by little, and a few times a second will do
        const auto it0 = copies.find(to);
        const bool for_it = !shown && !g.sys.reads_copies && cols <= GLANCE_W && rows <= GLANCE_H && ((c.from_itself && !(pictures_made & 3)) || (it0 != copies.end() && !it0->second.shown && !it0->second.taken && !it0->second.old && it0->second.width == cols && it0->second.height == rows &&
                            it0->second.stride == stride && frame - it0->second.used <= 4));
        const bool clears = c.clear && cleared(c);
        if (tell() && c.kept) LOG("[gl]     as it was%s\n", clears ? ", but for its clearing" : "");
        if (!c.kept || clears) add(Op::COPY, packet->copies.size()), packet->copies.push_back(c);
        copies[to] = {cols, rows, stride, lines, sample_hash(g.sys, to, stride, lines), shown, frame, wide, tall, false, even, shown ? ++pictures_made : 0};
        if (!shown && !depth && format < 7 && stride > texture_bytes(format, cols, 1)) put_cell(g.sys, to, cols, rows, stride, format);
        else if (!cells.empty()) cells.erase(to);
        // (made now, and of a texture's size: it may be one to be read and packed, as the clothes of who's on the stage are, with their dyes)
        if (for_it) look_at(to, cols, rows, stride, format), same_way = 0;
        const bool now = !shown && !depth && a_texture && made_now(to, cols, rows, format);  // (asked at each one, whatever's done with it: it counts them)
        if (!shown && !depth && !for_it && (g.sys.reads_copies || now)) {
            Written &r = written[to];
            const bool again = !r.waits && r.cols == cols && r.rows == rows && r.stride == stride && r.format == format && r.draws == draws_made && r.hash == copies[to].hash;
            if (!again) r = {cols, rows, stride, format, draws_made, 0, true};
            same_way = 0;  // (no picture can be left out)
        }
        if (clears) draws_made++;
        if (shown && textures_of) replace_some();
        if (!c.kept) send_drawn(g);
        if (shown) skipping = next;
    }
    // For the programs that read what they've drawn: the copies to the memory too, as the console has them, in blocks. It waits for the chip, so they're
    // made when the program is told that it can look, all at once, and not those that are over others, or the same again. Of most programs only what
    // they've just begun to make, and is as large as a texture that stays: what they make field after field they don't read, and waiting for that is dear
    struct Written { u32 cols, rows, stride, format; u64 draws; u64 hash; bool waits; };
    std::unordered_map<u32, Written> written;  // by address
    // (one that was made in sixteen pictures one after another is part of how they're painted, and from then on nobody's waited for it)
    struct Run { u32 since, last; bool always; };
    std::unordered_map<u64, Run> runs;  // by address, size and format
    bool made_now(u32 to, u32 cols, u32 rows, u32 format) {
        Run &r = runs[to | (u64)cols << 32 | (u64)rows << 43 | (u64)format << 54];
        if (!r.last || frame - r.last > 3) r.since = frame;
        return r.last = frame, !(r.always |= frame - r.since >= 16);
    }
    u64 draws_made = 0;
    // And copies that programs look at picture after picture, as what's under a pointer and how far: nobody waits for those. They're read when the chip has
    // got there, and the program finds the last ones that were
    struct Eyed { u32 to, cols, rows, stride, format, x, y; u64 hash; };  // hash: of what's there, for if somebody else writes in their place meanwhile
    struct Eyes { std::vector<Eyed> all; u32 rows = 0; u64 packet = 0; bool busy = false; } eyes[2];
    std::vector<Eyed> eyed;  // this picture's, so far
    u32 eye = 0;             // the next of `eyes`
    void look_at(u32 to, u32 cols, u32 rows, u32 stride, u32 format) {
        for (Eyed &e : eyed) if (e.to == to) return void(e = {to, cols, rows, stride, format, 0, 0, copies[to].hash});
        eyed.push_back({to, cols, rows, stride, format, 0, 0, copies[to].hash});
    }
    void bring(Gx &g) {
        for (u32 k = 0; k < 2; k++) if (const u32 which = eye ^ k; eyes[which].busy) {  // (the older one first)
            Eyes &e = eyes[which];
            {
                std::unique_lock l(mutex);
                if (painted < e.packet) return;
            }
            const u8 *const px = painter->glances_done(which, e.rows);
            if (!px) return;
            e.busy = false;
            for (const Eyed &i : e.all) if (const auto it = copies.find(i.to); it != copies.end() && g.sys.is_ram(i.to, it->second.rows * i.stride) && it->second.stride == i.stride) {
                Copy &c = it->second;
                if (sample_hash(g.sys, i.to, c.stride, c.rows) != i.hash) continue;
                blocks::make(g.sys.ram(i.to), i.stride, i.format, i.cols, i.rows, px + 4 * (i.y * GLANCE_W + i.x), i.cols, i.rows, GLANCE_W);
                const u64 now = sample_hash(g.sys, i.to, c.stride, c.rows);
                if (c.hash == i.hash) c.hash = now;
                for (Eyed &o : eyed) if (o.to == i.to) o.hash = now;
                for (Eyes &o : eyes) if (o.busy) for (Eyed &x : o.all) if (x.to == i.to) x.hash = now;
            }
        }
    }
    void look(Gx &g) {
        Eyes &e = eyes[eye];
        u32 x = 0, y = 0, high = 0;
        add(Op::GLANCE, packet->glanced.size()), packet->glanced.push_back({(u32)packet->glances.size(), 0, eye, 0});
        e.all.clear();
        for (Eyed &i : eyed) if (copies.contains(i.to)) {
            if (x + i.cols > GLANCE_W) x = 0, y += high, high = 0;
            if (y + i.rows > GLANCE_H) break;
            const Copy &c = copies[i.to];
            i.x = x, i.y = y, x += i.cols, high = std::max(high, i.rows);
            packet->glances.push_back({i.to, i.x, i.y, i.cols, i.rows, (float)c.width / c.wide, (float)c.height / c.tall}), e.all.push_back(i);
        }
        packet->glanced.back().n = e.all.size(), packet->glanced.back().rows = e.rows = y + high;
        e.packet = sent + 1, e.busy = true, eye ^= 1, eyed.clear();
        send_drawn(g);
    }
    void all_drawn(Gx &g) override {
        bring(g);
        if (!eyed.empty() && !eyes[eye].busy) look(g);  // (if the chip hasn't got to the ones before, these are looked at the next time: nobody waits)
        struct Read { u32 to; Written *what; std::vector<u8> px; u32 w, h; };
        std::vector<Read> all;
        for (auto &[to, w] : written) if (w.waits && copies.contains(to) && g.sys.is_ram(to, copies[to].rows * w.stride)) all.push_back({to, &w, {}, w.cols, w.rows}), w.waits = false;
        if (all.empty()) return;
        send_drawn(g);
        for (Read &r : all) {
            const Copy &c = copies[r.to];
            add(Op::LOOK, packet->looks.size()), packet->looks.push_back({r.to, &r.px, &r.w, &r.h, (float)c.width / c.wide, (float)c.height / c.tall});
        }
        finish();
        for (Read &r : all) if (!r.px.empty()) {
            blocks::make(g.sys.ram(r.to), r.what->stride, r.what->format, r.what->cols, r.what->rows, r.px.data(), r.w, r.h, r.w);
            Copy &c = copies[r.to];
            c.hash = r.what->hash = sample_hash(g.sys, r.to, c.stride, c.rows);
        }
    }
    void share(Sharing *s) override { painter->sharing = s; }
    void watch(const std::function<void(const Sent &)> &f) override { painter->done = f; }
    void sized(u32 least, u32 fixed) override { painter->size.least = least, painter->size.fixed = fixed; }
    void slanted(u32 n) override { painter->slanted = n; }
    void patient(bool on) override { painter->patient = on; }
    u32 size(u32 *changes) override { if (changes) *changes = painter->size.changes; return painter->size.seen; }
    void largest(u32 quarters) override { painter->size.top = quarters; }
    void put_note(const u8 *rgba, u32 w, u32 h, bool whole, u32 corner) {
        add(Op::NOTE, packet->notes.size()), packet->notes.push_back({(u32)packet->raw.size(), w, h, whole, corner});
        if (w) memcpy(packet->raw.add(4 * w * h), rgba, 4 * w * h);
    }
    void note(const u8 *rgba, u32 w, u32 h, bool whole) override { put_note(rgba, w, h, whole, 0); }
    void readings(const u8 *rgba, u32 w, u32 h) override { put_note(rgba, w, h, false, 1); }
    void name(const u8 *rgba, u32 w, u32 h) override { put_note(rgba, w, h, false, 2); }
    bool new_one = false;  // there's another picture to be shown
    u32 pictures_made = 0, picture_seen = 0;  // their number, and that of the last one shown
    u32 with[4]{};  // the picture's place with others beside it, as `placed`
    void beside(const Beside *b, u32 h) override {
        Tiles t{};
        with[2] = 0;
        if (b) {
            const auto from_below = [&](Place p) { return p.y = (int)h - p.y - p.h, p; };
            const Place g = from_below(b->game);
            with[0] = g.x, with[1] = g.y, with[2] = g.w, with[3] = g.h, t.n = b->n;
            for (u32 k = 0; k < t.n; k++) t.at[k] = from_below(b->advance[k]);
        }
        add(Op::TILES, packet->tiles.size()), packet->tiles.push_back(t);
    }
    void advance(u32 which, const u32 *px) override {
        add(Op::TILE, packet->tile.size()), packet->tile.push_back({which, (u32)packet->raw.size()});
        memcpy(packet->raw.add(4 * TILE_W * TILE_H), px, 4 * TILE_W * TILE_H);
    }
    void filter(const std::string &text) override { add(Op::FILTER, packet->texts.size()), packet->texts.push_back(text); }
    u32 placed[4]{};  // where the picture goes, when something's around it: x, y from below, w, h
    void around(const Around *a, u32 w, u32 h) override {
        Surround o{(u32)packet->raw.size(), a ? w : 0, a ? h : 0, {}, a && a->solid};
        placed[2] = 0;
        if (a) {
            const auto x = [&](int v) { return (u32)(v * w / Around::W); };
            const auto y = [&](int v) { return h - (u32)(v * h / Around::H); };
            placed[0] = x(a->x), placed[1] = y(a->y + a->h), placed[2] = x(a->x + a->w) - x(a->x), placed[3] = y(a->y) - y(a->y + a->h);
            const int *const i = a->inside;
            if (i[2] > i[0]) o.inside[0] = x(i[0]), o.inside[1] = y(i[3]), o.inside[2] = x(i[2]), o.inside[3] = y(i[1]);
            memcpy(packet->raw.add(4 * a->px.size()), a->px.data(), 4 * a->px.size());
        }
        add(Op::AROUND, packet->arounds.size()), packet->arounds.push_back(o);
    }
    // ---- points read back. Each time waits for all that's been drawn to be painted and for the chip to answer, and programs ask for dozens between two
    // draws: around a light that may dazzle, or all over the picture. So the whole tile around each is read, and with it the tiles that the last pictures'
    // points were in. They're good until something else is drawn or copied.
    // A program that looks at dozens of points once each picture measures how much is seen of something, or how bright it all is, to do with it little
    // by little. The chip would have to end each picture before the program goes on: neither works while the other does. So once it has done that for a
    // while it's told what those points were in the last picture, which the chip has done by now, and this one's are read without waiting, for the next.
    // And so is one that only looks at depths, be it a single one: whether something's before a light. A few
    // colors may be to know what was drawn, so that takes longer to believe: as when it asks each time how light it is where someone stands
    static constexpr u32 TILES_ACROSS = EFB_W / PEEK_TILE, TILES_DOWN = (EFB_H + PEEK_TILE - 1) / PEEK_TILE, TILES = TILES_ACROSS * TILES_DOWN * 2;  // (each one's depth and its color)
    using Tiled = std::bitset<TILES>;
    static constexpr u32 DOZENS = 16, A_WHILE = 8, SURELY = 60;
    struct Looked {
        u16 place[TILES]{};  // each tile's among those read, and one; 0: it isn't there
        u32 n = 0;           // how many are
        u64 packet = 0;      // the last one that asked for some
        bool done = true;    // it's known that they're in memory
        Across across;
    } looked[2];
    u32 looking = 0;              // which of them has what's drawn now
    Tiled asked[3];               // the tiles asked for in this picture, and in the two before
    u64 looked_draws = ~0ull;     // draws_made and copy_count when they were read
    u32 looked_copies = 0;
    u32 widened = 0;              // pictures to go for which a scene may yet be drawn wider
    u32 points = 0, times = 0;    // asked for in this picture, and how many times something was drawn before
    u32 colors = 0;               // and those of the first that weren't of depth
    u32 looks_kind = 0;           // 0: it doesn't look, or many times; 1: dozens, or only depths; 2: a few colors
    u32 looks_on = 0;             // so many pictures in a row were looked at in that way
    bool by_last = false;         // it's told the last picture's now
    void looked_at_picture() {
        const u32 kind = !points || times != 1 ? 0 : points >= DOZENS || !colors ? 1 : 2;
        looks_on = kind && (kind == looks_kind || looks_on >= SURELY) ? looks_on + 1 : kind != 0, looks_kind = kind, colors = 0, points = times = 0;
        asked[2] = asked[1], asked[1] = asked[0], asked[0].reset(), widened = widen ? 2 : widened ? widened - 1 : 0;
    }
    // Reads what's wanted that isn't there yet, `first` before anything else
    void read_tiles(Gx &g, u32 first, const Tiled &want, bool wait) {
        Looked &l = looked[looking];
        if (l.n >= PEEK_MOST) memset(l.place, 0, sizeof l.place), l.n = 0;  // (no room for more: all over again, from this one on)
        add(Op::PEEK, packet->looked.size());
        packet->looked.push_back({(u32)packet->peeks.size(), 0, looking, wait, &l.across});
        for (u32 k = 0; k < TILES && l.n < PEEK_MOST; k++) {
            const u32 t = (first + k) % TILES, x = t / 2 % TILES_ACROSS * PEEK_TILE, y = t / 2 / TILES_ACROSS * PEEK_TILE;
            if (l.place[t] || !want[t]) continue;
            packet->peeks.push_back({x, y, PEEK_TILE, std::min(PEEK_TILE, EFB_H - y), (t & 1) != 0, l.n}), packet->looked.back().n++, l.place[t] = ++l.n;
        }
        l.packet = sent + 1, l.done = wait;
        send_drawn(g);
        if (wait) finish();
    }
    void await(u32 which) {
        Looked &l = looked[which];
        if (l.done) return;
        {
            const u64 t0 = ticks_now();
            std::unique_lock k(mutex);
            sleep(k, [&] { return painted >= l.packet; });
            waited += ticks_now() - t0;
        }
        painter->peeks_done(which), l.done = true;
    }
    static Tiled around(const Tiled &t) {  // and those beside them
        Tiled r = t;
        for (u32 k = 0; k < TILES; k++) if (t[k]) {
            const int x = k / 2 % TILES_ACROSS, y = k / 2 / TILES_ACROSS;
            for (int j = std::max(0, y - 1); j <= std::min<int>(TILES_DOWN - 1, y + 1); j++) for (int i = std::max(0, x - 1); i <= std::min<int>(TILES_ACROSS - 1, x + 1); i++) r.set((j * TILES_ACROSS + i) * 2 + (k & 1));
        }
        return r;
    }
    u32 peek(Gx &g, u32 x, u32 y, bool depth) override {
        if (x >= EFB_W || y >= EFB_H) return 0;
        same_way = 0;  // (it looks at what it draws)
        const bool wide = widen || widened;
        points++, colors += !depth;
        if (looked_draws != draws_made || looked_copies != copy_count) {
            looked_draws = draws_made, looked_copies = copy_count, times++, looking ^= 1;
            Looked &l = looked[looking];
            memset(l.place, 0, sizeof l.place), l.n = 0, l.done = true, l.across = {};
            by_last = looks_on >= (looks_kind == 2 ? SURELY : A_WHILE) && times == 1 && !skipping;
            if (by_last) {
                const Tiled last = asked[1] | asked[2], more = around(last);
                read_tiles(g, 0, more.count() < PEEK_MOST ? more : last, false), await(looking ^ 1);
            } else if (wide) send_drawn(g), finish(), l.across = wider.across();  // (where a wider scene has the point is known once all before it has been through there)
        }
        const auto tile_at = [&](u32 x) { return (y / PEEK_TILE * TILES_ACROSS + x / PEEK_TILE) * 2 + depth; };
        u32 which = looking, at = x, tile;
        if (by_last) {
            const Looked &l = looked[which ^ 1];
            const u32 there = l.across.at(x), t = tile_at(there);
            if (l.place[t]) which ^= 1, at = there;
            else await(which);
        }
        if (which == looking) at = looked[which].across.at(x);
        asked[0].set(tile = tile_at(at));
        if (!looked[which].place[tile]) read_tiles(g, tile, asked[0] | asked[1] | asked[2], true);
        if (!painter->peeked[which]) return 0;
        const u32 s = looked[which].place[tile] - 1;
        u32 v;  // (one read: it's memory that the processor doesn't keep near)
        memcpy(&v, painter->peeked[which] + 4 * ((s / PEEK_ACROSS * PEEK_TILE + y % PEEK_TILE) * PEEK_W + s % PEEK_ACROSS * PEEK_TILE + at % PEEK_TILE), 4);
        return depth ? (v & 255) << 16 | (v & 0xFF00) | (v >> 16 & 255) : (v & 0xFF00FF00) | (v & 255) << 16 | (v >> 16 & 255);
    }
    void present(System &s, u32 addr, u32 stride, u32 width, u32 height, u32 w, u32 h, u32 x) override {
        changed_copies(), bring(*s.gx);
        if (unseen) return send_drawn(*s.gx);
        addr = s.bus(addr);
        const u32 seen = addr;
        auto it = copies.find(addr);
        float part[4] = {0, 0, 1, 1};
        // It may be shown from inside a copy: without its borders
        if (it == copies.end()) for (auto c = copies.begin(); c != copies.end(); ++c) {
            const Copy &a = c->second;
            const u32 in = addr - c->first, x = in % std::max(1u, a.stride) / 2, y = in / std::max(1u, a.stride);
            if (!a.shown || addr < c->first || a.stride != stride || y >= a.rows || x >= a.width || !width || !height) continue;
            it = c, addr = c->first;
            part[0] = (float)x / a.width, part[1] = (float)y / a.rows, part[2] = (float)std::min(width, a.width - x) / a.width, part[3] = (float)std::min(height, a.rows - y) / a.rows;
            break;
        }
        const bool again = addr == last_shown;
        // (counted by which it is: two may be made between two showings, and none between the next two, and still each is seen)
        if (it != copies.end() && it->second.shown) drawn += std::exchange(picture_seen, it->second.made) != it->second.made;
        else drawn += !again || new_one;
        new_one = false;
        last_shown = addr;
        if (it != copies.end() && it->second.shown && !as_is && (it->second.old || (hurry && again && !between))) return send_drawn(*s.gx);  // (the one before stays)
        if (tell()) LOG("[gl] shown: %08x, stride %u, %ux%u, %s\n", addr, stride, width, height, it == copies.end() ? "nobody's" : "a copy");
        // (one that's held back is after this one)
        if (skipping) send_drawn(*s.gx);
        const bool holding = std::exchange(skipping, false);
        // The picture is a copy of the frame buffer if nobody wrote in its place since; else it's what's in memory, drawn by the program
        Shown o{addr, 0, stride, width, 0, w, h, x, 0, false};
        o.screen_w = w + 2 * x, o.screen_h = h;
        if (const u32 *at = with[2] ? with : placed; at[2]) o.x = at[0], o.y = at[1], o.w = at[2], o.h = at[3];
        if (height && it != copies.end() && it->second.shown && it->second.hash == sample_hash(s, addr, it->second.stride, it->second.rows)) o.copy = true, it->second.used = frame, std::copy(part, part + 4, o.part);
        else if (stride && height && s.is_ram(seen, stride * height)) o.height = height, o.raw = packet->raw.size(), memcpy(packet->raw.add(stride * height), s.ram(seen), stride * height);
        o.number = ++shows, o.began = began, o.brighter = brighter;
        add(Op::SHOW, packet->shown.size()), packet->shown.push_back(o);
        // what wasn't used for long
        if (++frame % 64 == 0) {
            for (auto i = cache.begin(); i != cache.end();) {
                if (frame - i->second.used < 600) { ++i; continue; }
                if (i->second.id) add(Op::DROP, i->second.id), free_ids.push_back(i->second.id), had++, content.empty() ? void() : has(i->second.id, 0, 0);
                i = cache.erase(i);
            }
            // (nobody else has what a copy has: small ones, as a text the program made once, stay until something's written in their place)
            for (auto i = copies.begin(); i != copies.end();) {
                const Copy &c = i->second;
                if (frame - c.used < 600 || (c.width * c.height <= 1 << 16 && frame - c.used < 36000 && c.hash == sample_hash(s, i->first, c.stride, c.rows))) { ++i; continue; }
                add(Op::DROP_COPY, i->first), cells.erase(i->first), i = copies.erase(i);
            }
            if (runs.size() > 1024) std::erase_if(runs, [&](const auto &r) { return frame - r.second.last > 600; });
        }
        send_drawn(*s.gx, true), skipping = holding;
    }
};
}  // namespace

Renderer *new_gl_renderer(u32 quarters, const std::function<void()> &shown) { return new FrontRenderer(new_painter(quarters, shown)); }
Renderer *new_renderer(Painter *p) { return new FrontRenderer(p); }
