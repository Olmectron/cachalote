// The half of the renderer that reads the console's registers and memory, and says in packets what's to be drawn (paint.h). It keeps what's
// known of textures and copies; what OpenGL has of them is the painter's.
#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <memory>
#include <mutex>
#include <unordered_map>

#include "../hw/system.h"
#include "../input/link.h"
#include "between.h"
#include "paint.h"
#include "wide.h"

namespace {
u64 hash_bytes(const u8 *p, u32 n, u64 h = 0x9E3779B97F4A7C15ull) {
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
    for (; n >= 8; n -= 8, p += 8) { u64 v; memcpy(&v, p, 8); h = (h ^ v) * 0xFF51AFD7ED558CCDull, h ^= h >> 32; }
    for (; n; n--) h = (h ^ *p++) * 0x100000001B3ull;
    return h;
}

// A quarter of it, in strips of 128 bytes
u64 hash_part(const u8 *p, u32 n, u32 which, u32 of) {
    u64 h = 1;
    // (strips this far apart aren't what a processor fetches by itself: the ones after the next two are asked for now)
    const u32 far = 3 * 128 * of;
    for (u32 at = 128 * which; at < n; at += 128 * of) {
        if (at + far < n) __builtin_prefetch(p + at + far), __builtin_prefetch(p + at + far + 64);
        h = hash_bytes(p + at, std::min(128u, n - at), h);
    }
    return h;
}

struct FrontRenderer final : Renderer {
    const std::unique_ptr<Painter> painter;
    std::unique_ptr<Packet> packet = std::make_unique<Packet>();
    Uniforms uniforms, told;  // now, and what the packet's made of
    bool fills = false;
    ShaderKey keys[2];
    bool was_at_once = false;      // the first of them is with the constant alpha
    bool stale[2] = {true, true};  // the registers changed since each key was made
    bool fading = false;           // see `fades`
    u32 frame = 0, copy_count = 0;

    struct Tex { u32 id = 0; u64 hash = 0; u32 checked = ~0u, used = 0, bytes = 0, same = 0; u64 quarters[4]{}, eighths[8]{}; };  // same: how many times in a row it was found as it was
    struct KeyHash { size_t operator()(const TextureKey &k) const { return hash_bytes((const u8 *)&k, sizeof k); } };
    std::unordered_map<TextureKey, Tex, KeyHash> cache;
    // (the single-level textures that can be patched by a copy: by format and by the bytes of one line)
    std::unordered_map<u64, std::vector<TextureKey>> by_stride;
    static u64 stride_key(u32 format, u32 width) { return (u64)format << 32 | texture_bytes(format, width, 1); }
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
    struct Copy { u32 width, height, stride, rows; u64 hash; bool shown; u32 used; u32 wide, tall; bool old = false; Even even = {}; u32 made = 0; };  // what the frame buffer was copied to, by address (rows: of blocks, `stride` bytes each; wide, tall: its texture's size)
    std::unordered_map<u32, Copy> copies;
    // A copy put into part of a texture, by texture and place: kept so a texture that's made again has them too
    std::unordered_map<u32, std::vector<Patched>> patched;
    struct Unit { u32 regs[5]; u32 time, copies; bool known; } units[8]{};  // what each texture unit has: the registers it came from, and when

    explicit FrontRenderer(Painter *p) : painter(p) { static const bool t = getenv("BETWEEN"); middle.always = t; }

    // ---- packets: painted at once, or by another thread
    std::mutex mutex;
    std::condition_variable moved;
    std::deque<std::unique_ptr<Packet>> waiting, empty;
    u32 inside = 0, pictures = 0;  // packets and pictures that aren't painted yet
    bool apart = false, over = false;
    void add(Op::Kind k, u32 at) { packet->ops.push_back({k, at}); }
    Between middle;
    Wide wider;
    // One packet, and what comes back empty: it, or another if it's kept for the pictures in between
    std::unique_ptr<Packet> paint_one(std::unique_ptr<Packet> p) {
        wider.on = widen;
        if (wider.works() || between || !painter->by_changes) p->whole();
        wider.before(*p);
        if (!between) return painter->paint(*p), p->clear(), std::move(p);
        middle.before(*p), painter->paint(*p);
        middle.late = late, p = middle.after(std::move(p), [&](const Packet &q) { painter->paint(q); });
        made_between = middle.made, refused_between = middle.refused, thinking_between = middle.ticks;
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
            packet = paint_one(std::move(packet));
            painting += ticks_now() - t0, programs = painter->programs.load(), missing = painter->missing.load(), chip = painter->gpu_ns.load(), chip_showing = painter->showing_ns.load();
            return;
        }
        std::unique_lock l(mutex);
        if (picture) pictures++;
        inside++, waiting.push_back(std::move(packet)), moved.notify_all();
        // one picture may wait while the next is made, and no more
        const u64 t0 = ticks_now();
        moved.wait(l, [&] { return pictures < 2 && inside < 64; });
        waited += ticks_now() - t0;
        if (empty.empty()) packet = std::make_unique<Packet>();
        else packet = std::move(empty.front()), empty.pop_front();
    }
    void finish() override {
        if (skipping) let_go(false);
        send();
        const u64 t0 = ticks_now();
        std::unique_lock l(mutex);
        moved.wait(l, [&] { return !inside; });
        waited += ticks_now() - t0;
    }
    void paint_apart() override {
        for (std::unique_lock l(mutex);;) {
            moved.wait(l, [&] { return over || !waiting.empty(); });
            if (waiting.empty()) return;
            auto p = std::move(waiting.front());
            waiting.pop_front(), p->next = nullptr;
            for (const auto &w : waiting) if (!w->copies.empty()) { p->next = &w->copies[0]; break; }  // (it stays there while this one is painted)
            l.unlock();
            const u64 t0 = ticks_now();
            const u32 shown = p->shown.size();
            p = paint_one(std::move(p));
            painting += ticks_now() - t0, programs = painter->programs.load(), missing = painter->missing.load(), chip = painter->gpu_ns.load(), chip_showing = painter->showing_ns.load();
            l.lock();
            empty.push_back(std::move(p)), inside--, pictures -= shown, moved.notify_all();
        }
    }
    void set_apart(bool on) override {
        finish();
        std::unique_lock l(mutex);
        apart = on, over = !on, moved.notify_all();
    }
    u32 last_shown = 0;
    void keep(const std::string &path) override { if (copies.contains(last_shown)) packet->path = path, add(Op::KEEP, last_shown), send(); }
    bool look(u32 addr, std::vector<u8> &to, u32 &w, u32 &h) override {
        if (!copies.contains(addr & PHYS)) return false;
        w = h = 0, add(Op::LOOK, packet->looks.size()), packet->looks.push_back({addr & PHYS, &to, &w, &h}), finish();
        return !to.empty();
    }
    void remember(const std::string &path) override { packet->path = path, add(Op::REMEMBER, 0), send(); }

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
        if (unit.known && unit.time == g.texture_time && unit.copies == copy_count && !memcmp(unit.regs, regs, sizeof regs)) return;
        memcpy(unit.regs, regs, sizeof regs), unit.time = g.texture_time, unit.copies = copy_count, unit.known = true;
        const u64 t0 = ticks_now();
        find_texture(g, t, base, n, im, tl);
        g_spent.textures += ticks_now() - t0;
    }
    void bind(u32 t, u32 id, bool copy, const Gx &g, bool mips, u32 w = 0, u32 h = 0) {
        add(Op::BIND, packet->binds.size());
        packet->binds.push_back({t, id, g.bp[(t & 4 ? 0xA0 : 0x80) + (t & 3)], g.bp[(t & 4 ? 0xA4 : 0x84) + (t & 3)], copy, mips, w, h});
    }
    // What's patched into a texture goes in again once it's made (a new texture, or one whose memory changed)
    void emit_patches(u32 id) {
        const auto it = patched.find(id);
        if (it == patched.end()) return;
        for (const Patched &pt : it->second) {
            const auto c = copies.find(pt.from);
            if (c == copies.end() || c->second.shown || c->second.width != pt.cols || c->second.height != pt.rows || c->second.wide != pt.wide || c->second.tall != pt.tall) continue;
            add(Op::PATCH, packet->patches.size()), packet->patches.push_back(pt);
        }
    }
    void find_texture(Gx &g, u32 t, u32 base, u32 n, u32 im, u32 tl) {
        TextureKey k{g.sys.bus(g.bp[base + 12 + n] << 5), (im & 0x3FF) + 1, (im >> 10 & 0x3FF) + 1, im >> 20 & 15, 1, 0, 0};
        System &s = g.sys;
        if (auto it = copies.find(k.addr); it != copies.end() && !it->second.shown) {  // drawn before by the console itself
            Copy &c = it->second;
            const auto near = [](u32 a, u32 b) { return std::abs((int)a - (int)b) < 8; };
            // (or it was made in a corner of a larger one, as wide as its lines are far apart; or it's the first lines of one)
            const bool same = near(c.width, k.width) && near(c.height, k.height), part = k.width + 8 > c.width && c.stride == texture_bytes(k.format, k.width, 1);
            if ((same || part) && c.hash == sample_hash(s, k.addr, c.stride, c.rows)) {
                const u32 w = same ? c.width : k.width, h = same ? c.height : k.height;
                const bool other = w != c.wide || h != c.tall;
                c.used = frame, c.wide = w, c.tall = h;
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
        const auto [it_cache, fresh] = cache.try_emplace(k);
        if (fresh && k.levels == 1) by_stride[stride_key(k.format, k.width)].push_back(k);
        Tex &x = it_cache->second;
        x.used = frame;
        if (!x.bytes) for (u32 l = 0; l < k.levels; l++) x.bytes += texture_bytes(k.format, std::max(1u, k.width >> l), std::max(1u, k.height >> l));
        if (x.checked != g.texture_time) {
            x.checked = g.texture_time;
            if (!s.is_ram(k.addr, x.bytes)) return bind(t, 0, false, g, false);
            // One that hasn't changed for a while is looked at by quarters, a different one each time: what changes a texture seldom leaves a
            // quarter of it alone, and never four. After five seconds, by eighths
            const u32 which = x.same & 3, eighth = x.same & 7;
            const u8 *const from = s.ram(k.addr);
            if (x.same >= 300 && x.bytes >= 4096) {
                g_spent.hashed += x.bytes / 8;
                if (hash_part(from, x.bytes, eighth, 8) == x.eighths[eighth]) return x.same++, bind(t, x.id, false, g, k.levels > 1);
            } else if (x.same >= 36) {
                g_spent.hashed += x.bytes / 4;
                if (x.same >= 292) x.eighths[eighth] = hash_part(from, x.bytes, eighth, 8);
                if (hash_part(from, x.bytes, which, 4) == x.quarters[which]) return x.same++, bind(t, x.id, false, g, k.levels > 1);
            }
            const u64 h = hash_bytes(from, x.bytes) | 1;
            x.same = h == x.hash && x.same < 36 ? x.same + 1 : 0;
            if (x.same > 32) x.quarters[which] = hash_part(from, x.bytes, which, 4);
            g_spent.hashed += x.bytes;
            if (h != x.hash) {
                x.hash = h;
                if (!x.id) {
                    textures++;
                    if (free_ids.empty()) x.id = next_id++;
                    else x.id = free_ids.back(), free_ids.pop_back();
                    patched.erase(x.id);
                }
                const u32 colors = tlut ? 2 * (k.format == 8 ? 16 : k.format == 9 ? 256 : 16384) : 0;
                add(Op::UPLOAD, packet->uploads.size());
                packet->uploads.push_back({x.id, k.width, k.height, k.format, k.levels, k.tlut_format, (u32)packet->raw.size(), (u32)packet->raw.size() + x.bytes});
                u8 *raw = packet->raw.add(x.bytes + colors);
                memcpy(raw, from, x.bytes);
                if (colors) memcpy(raw + x.bytes, tlut, colors);
                emit_patches(x.id);
            }
        }
        bind(t, x.id, false, g, k.levels > 1);
    }

    // ---- drawing
    static bool tell() { static const bool t = getenv("DRAWS"); return t; }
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
        if (g.dirty_bp || g.dirty_reg) stale[0] = stale[1] = true;
        s32 changed = -1;
        if (packet->changes.from.empty() || g.dirty_xf || g.dirty_bp || g.dirty_reg) {
            const u64 matrices = g.dirty_xf ? std::exchange(g.xf_new, 0) : 0;
            const bool registers = g.dirty_bp || g.dirty_reg;
            fill_uniforms(g, uniforms, matrices, registers), g.dirty_xf = g.dirty_bp = g.dirty_reg = false;
            changed = packet->changes.from.size(), packet->changes.add(uniforms, told, matrices, registers);
            fills = std::fabs(uniforms.view[0]) > 0.75f && std::fabs(uniforms.view[1]) > 0.6f;
        }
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
        }
        blank = {};
        Draw d{gen, z, blend, g.bp[0x42], g.bp[0x43], {g.bp[0x20], g.bp[0x21], g.bp[0x59]}, {g.xf_reg[0x1F], g.xf_reg[0x1C]}, g.mode, g.layout.mask, g.layout.size,
               (u32)g.vb_from, (u32)(g.vb.size() - g.vb_from), (u32)g.ib_from, (u32)(g.ib.size() - g.ib_from), {-1, -1}, changed, false, used, fills, g.bp[0x22] >> (g.mode == 2 ? 8 : 0) & 255, 0};
        // (what isn't blended has no other use for its own alpha: the constant is written with the color)
        const bool constant = (d.pixel & 7) == 1 && blend >> 4 & 1 && d.alpha >> 8 & 1, at_once = constant && !(blend & 0x803);
        d.constant = constant && !at_once;
        if (at_once != was_at_once) was_at_once = at_once, stale[0] = true;
        if (stale[0]) fading = fades(g);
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
        add(Op::DRAW, packet->draws.size()), packet->draws.push_back(d), draws_made++;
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
        packet->vb.swap(g.vb), packet->ib.swap(g.ib);
        send(picture);
        g.vb.store = between ? nullptr : painter->stores[0], g.ib.store = between ? nullptr : painter->stores[1];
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
            same_way = copies_made == copies_before && v >> 11 & 1 ? same_way + 1 : 0, copies_before.swap(copies_made), copies_made.clear();
            next = hurry && same_way >= 8 && !left_out;
            if (between) keys[0].n = keys[1].n = 0, stale[0] = stale[1] = true;  // (each picture must stand by itself)
        }
        if (left_out) {
            if (Copy &c = copies[to]; c.stride) c.old = true, c.used = frame, c.hash = sample_hash(g.sys, to, stride, lines);
            return;
        }
        u32 wide = cols, tall = shown ? h : rows;  // (what the one before was used as)
        if (const auto it = copies.find(to); it != copies.end() && !shown && !it->second.shown && it->second.width == cols && it->second.height == rows && it->second.stride == stride) wide = it->second.wide, tall = it->second.tall;
        Copied c = {to, x, y, w, h, cols, shown ? h : rows, format, format | (!shown && v >> 15 & 1 ? 16 : 0) | (depth ? 32 : 0) | ((g.bp[0x43] & 7) == 1 ? 0 : 64), half, depth,
                                  (v >> 11 & 1) != 0, (blend >> 3 & 1) != 0, (blend >> 4 & 1) != 0, (g.bp[0x40] >> 4 & 1) != 0, shown,
                                  {(ar & 255) / 255.0f, (gb >> 8 & 255) / 255.0f, (gb & 255) / 255.0f, (ar >> 8 & 255) / 255.0f}, (float)(g.bp[0x51] / 16777215.0), wide, tall};
        Even even;
        if (!shown && !between && !widen && (depth ? blank.z : blank.rgb && blank.alpha) && blank_at(x, y, w, h)) {
            even.mode = c.mode;
            if (depth) even.color[0] = blank.depth;
            else std::copy(blank.color, blank.color + 4, even.color);
        }
        if (const auto it = copies.find(to); even.mode != ~0u && it != copies.end() && !it->second.shown && it->second.even == even && it->second.width == cols && it->second.height == rows) c.kept = true;
        const bool clears = c.clear && cleared(c);
        if (tell() && c.kept) LOG("[gl]     as it was%s\n", clears ? ", but for its clearing" : "");
        if (!c.kept || clears) add(Op::COPY, packet->copies.size()), packet->copies.push_back(c);
        copies[to] = {cols, rows, stride, lines, sample_hash(g.sys, to, stride, lines), shown, frame, wide, tall, false, even, shown ? ++pictures_made : 0};
        // A copy into part of a larger texture (its lines further apart than its own width: tiles of a scene, as those of its coins): what was
        // copied is that part of the texture the program draws from, where the memory it's made of doesn't change
        if (!shown && !depth && stride && cols && rows && stride != texture_bytes(format, cols, 1)) {
            const auto idx = by_stride.find((u64)format << 32 | stride);
            if (idx != by_stride.end()) for (const TextureKey &k : idx->second) {
                const auto cit = cache.find(k);
                if (cit == cache.end()) continue;
                const Tex &x = cit->second;
                if (!x.id || !k.width || !k.height || to < k.addr || to - k.addr >= x.bytes) continue;
                u32 bw, bh, bytes;
                texture_shape(format, bw, bh, bytes);
                if (!bw || !bh || !bytes) continue;
                const u32 off = to - k.addr, row = off / stride, col = off % stride;
                const u32 px = col / bytes * bw, py = row * bh;
                if (col % bytes || px >= k.width || py >= k.height) continue;
                const u32 w = std::min(cols, k.width - px), h = std::min(rows, k.height - py);
                if (!w || !h || !copies[to].wide || !copies[to].tall) continue;
                const Patched pt{x.id, to, px, py, w, h, cols, rows, copies[to].wide, copies[to].tall};
                auto &list = patched[x.id];
                const auto old = std::find_if(list.begin(), list.end(), [&](const Patched &q) { return q.x == px && q.y == py; });
                if (old != list.end()) *old = pt;
                else list.push_back(pt);
                add(Op::PATCH, packet->patches.size()), packet->patches.push_back(pt);
            }
        }
        if (g.sys.reads_copies && !shown && !depth) {
            Written &r = written[to];
            const bool again = !r.waits && r.cols == cols && r.rows == rows && r.stride == stride && r.format == format && r.draws == draws_made && r.hash == copies[to].hash;
            if (!again) r = {cols, rows, stride, format, draws_made, 0, true};
            same_way = 0;  // (no picture can be left out)
        }
        if (clears) draws_made++;
        if (!c.kept) send_drawn(g);
        if (shown) skipping = next;
    }
    // For the programs that read what they've drawn: the copies to the memory too, as the console has them, in blocks. It waits for the chip, so they're
    // made when the program is told that it can look, all at once, and not those that are over others, or the same again
    struct Written { u32 cols, rows, stride, format; u64 draws; u64 hash; bool waits; };
    std::unordered_map<u32, Written> written;  // by address
    u64 draws_made = 0;
    void all_drawn(Gx &g) override {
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
            to_blocks(g.sys.ram(r.to), r.what->stride, r.what->format, r.what->cols, r.what->rows, r.px.data(), r.w, r.h);
            Copy &c = copies[r.to];
            c.hash = r.what->hash = sample_hash(g.sys, r.to, c.stride, c.rows);
        }
    }
    static void to_blocks(u8 *to, u32 stride, u32 format, u32 cols, u32 rows, const u8 *px, u32 pw, u32 ph) {
        const bool small = format == 0, bytes = format == 1 || format == 2 || (format >= 7 && format <= 10), same = pw == cols && ph == rows;
        const u32 across = small || bytes ? 8 : 4, down = small ? 8 : 4, size = format == 6 ? 64 : 32;
        for (u32 y = 0; y < rows; y += down) for (u32 x = 0; x < cols; x += across) {
            u8 *const b = to + y / down * stride + x / across * size;
            for (u32 j = 0; j < down; j++) for (u32 i = 0; i < across; i++) {
                const u32 row = same ? std::min(ph - 1, y + j) : std::min(ph - 1, (2 * (y + j) + 1) * ph / (2 * rows)), col = same ? std::min(pw - 1, x + i) : std::min(pw - 1, (2 * (x + i) + 1) * pw / (2 * cols));
                const u8 *const p = &px[4 * (row * pw + col)];
                const u32 n = j * across + i;
                switch (format) {
                    case 0: b[n / 2] = n & 1 ? (b[n / 2] & 0xF0) | p[0] >> 4 : p[0] & 0xF0; break;
                    case 2: b[n] = (p[3] & 0xF0) | p[0] >> 4; break;
                    case 1: case 7: case 8: case 9: case 10: b[n] = p[0]; break;
                    case 4: put16(b + 2 * n, (p[0] >> 3) << 11 | (p[1] >> 2) << 5 | p[2] >> 3); break;
                    case 5: put16(b + 2 * n, p[3] >= 0xE0 ? 0x8000 | (p[0] >> 3) << 10 | (p[1] >> 3) << 5 | p[2] >> 3 : (p[3] >> 5) << 12 | (p[0] >> 4) << 8 | (p[1] >> 4) << 4 | p[2] >> 4); break;
                    case 6: b[2 * n] = p[3], b[2 * n + 1] = p[0], b[32 + 2 * n] = p[1], b[33 + 2 * n] = p[2]; break;
                    default: b[2 * n] = p[3], b[2 * n + 1] = p[0]; break;
                }
            }
        }
    }
    void share(Sharing *s) override { painter->sharing = s; }
    void watch(const std::function<void(const Sent &)> &f) override { painter->done = f; }
    void sized(u32 least, u32 fixed) override { painter->size.least = least, painter->size.fixed = fixed; }
    void slanted(u32 n) override { painter->slanted = n; }
    void patient(bool on) override { painter->patient = on; }
    u32 size(u32 *changes) override { if (changes) *changes = painter->size.changes; return painter->size.seen; }
    void largest(u32 scale) override { painter->size.top = 4 * scale; }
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
    u32 peek(Gx &g, u32 x, u32 y, bool depth) override {
        if (x >= EFB_W || y >= EFB_H) return 0;
        u32 r = 0;
        same_way = 0;  // (it looks at what it draws)
        add(Op::PEEK, packet->peeks.size()), packet->peeks.push_back({x, y, depth, &r});
        send_drawn(g), finish();
        return r;
    }
    void present(System &s, u32 addr, u32 stride, u32 width, u32 height, u32 w, u32 h, u32 x) override {
        changed_copies();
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
        if (it != copies.end() && it->second.shown && !as_is && (it->second.old || (hurry && again))) return send_drawn(*s.gx);  // (the one before stays)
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
        o.number = ++shows, o.began = began;
        add(Op::SHOW, packet->shown.size()), packet->shown.push_back(o);
        // what wasn't used for long
        if (++frame % 64 == 0) {
            for (auto i = cache.begin(); i != cache.end();) {
                if (frame - i->second.used < 600) { ++i; continue; }
                if (i->second.id) add(Op::DROP, i->second.id), patched.erase(i->second.id), free_ids.push_back(i->second.id);
                if (i->first.levels == 1) {
                    const u64 sk = stride_key(i->first.format, i->first.width);
                    if (const auto b = by_stride.find(sk); b != by_stride.end()) {
                        std::erase(b->second, i->first);
                        if (b->second.empty()) by_stride.erase(b);
                    }
                }
                i = cache.erase(i);
            }
            // (nobody else has what a copy has: small ones, as a text the program made once, stay until something's written in their place)
            for (auto i = copies.begin(); i != copies.end();) {
                const Copy &c = i->second;
                if (frame - c.used < 600 || (c.width * c.height <= 1 << 16 && frame - c.used < 36000 && c.hash == sample_hash(s, i->first, c.stride, c.rows))) { ++i; continue; }
                add(Op::DROP_COPY, i->first);
                for (auto &e : patched) std::erase_if(e.second, [&](const Patched &pt) { return pt.from == i->first; });
                i = copies.erase(i);
            }
        }
        send_drawn(*s.gx, true), skipping = holding;
    }
};
}  // namespace

Renderer *new_gl_renderer(u32 scale, const std::function<void()> &shown) { return new FrontRenderer(new_painter(scale, shown)); }
Renderer *new_renderer(Painter *p) { return new FrontRenderer(p); }
