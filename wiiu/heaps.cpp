// The system's heaps: what's free and what's taken is kept here, not in the program's memory, so that a program that writes where it shouldn't
// only spoils its own. A heap's handle is where it begins, and 64 bytes there say what it is.
#include <algorithm>
#include <map>
#include <string>

#include "cafe.h"

namespace {
constexpr u32 HEAD = 0x40, BLOCK_HEAD = 0x14;  // (before each block, as theirs: programs count on what's left)
struct Heap {
    enum { EXP, FRAME, UNIT, BLOCKS } kind;
    u32 from, to;
    std::map<u32, u32> free, taken;  // where, bytes
    u32 low, high;                   // a frame's: what's left between them
    struct Mark { u32 tag, low, high; };
    std::vector<Mark> marks;
    u32 each = 0;
    u16 group = 0;
};
std::map<u32, Heap> heaps;
u32 base[3];  // of MEM1, MEM2 and the foreground's
u32 g_default;

Heap *heap(u32 h) { const auto f = heaps.find(h); return f == heaps.end() ? nullptr : &f->second; }
u32 up(u32 v, u32 a) { return (v + a - 1) & ~(a - 1); }

u32 create(u32 at0, u32 size, u32 flags, int kind, u32 each = 0) {
    const u32 from = up(at0, 4), to = (at0 + size) & ~3u;
    if (to < from + HEAD + 16) return 0;
    Heap &h = heaps[from] = {};
    if (getenv("HEAPS")) LOG("[heap] one at %08x of %x, kind %d, from %08x\n", from, size, kind, g_now ? g_now->cpu.lr : 0);
    h.kind = (decltype(h.kind))kind, h.from = from + HEAD, h.to = to, h.low = h.from, h.high = to, h.each = each;
    b32 *const p = at<b32>(from);
    memset(p, 0, HEAD);
    p[0] = kind == Heap::EXP ? 0x45585048 : kind == Heap::FRAME ? 0x46524D48 : 0x554E5448, p[6] = h.from, p[7] = to, p[12] = flags;
    if (kind == Heap::EXP) h.free[h.from] = to - h.from;
    return from;
}

u32 exp_alloc(Heap &h, u32 size, s32 align) {
    const bool last = align < 0;
    const u32 a = std::max(4u, (u32)std::abs(align));
    size = up(std::max(size, 1u), 4);
    auto best = h.free.end();
    u32 where = 0;
    const auto fits = [&](u32 from, u32 bytes, u32 &w) {
        if (bytes < size + BLOCK_HEAD) return false;
        w = last ? (from + bytes - size) & ~(a - 1) : up(from + BLOCK_HEAD, a);
        return w >= from + BLOCK_HEAD && (u64)w + size <= (u64)from + bytes;
    };
    if (last) { for (auto f = h.free.end(); f != h.free.begin();) if (--f; fits(f->first, f->second, where)) { best = f; break; } }
    else for (auto f = h.free.begin(); f != h.free.end(); ++f) if (fits(f->first, f->second, where)) { best = f; break; }
    if (best == h.free.end()) return 0;
    const u32 from = best->first, end = from + best->second;
    h.free.erase(best);
    u32 begin = where - BLOCK_HEAD, over = where + size;
    if (begin - from >= 32) h.free[from] = begin - from; else begin = from;
    if (end - over >= 32) h.free[over] = end - over; else over = end;
    h.taken[where] = size;
    // what's between the block's head and its beginning goes with it
    b32 *const p = at<b32>(where - BLOCK_HEAD);
    p[0] = begin, p[1] = over - begin, p[2] = h.group, p[3] = size, p[4] = 0x5544;
    return where;
}
void exp_free(Heap &h, u32 where) {
    const auto t = h.taken.find(where);
    if (t == h.taken.end()) return LOG("[heap] %08x isn't taken\n", where);
    u32 begin = at<b32>(where - BLOCK_HEAD)[0], size = at<b32>(where - BLOCK_HEAD)[1];
    if (begin > where || begin < h.from || begin + (u64)size > h.to || begin + size < where + t->second) begin = where - BLOCK_HEAD, size = t->second + BLOCK_HEAD;  // (written over)
    h.taken.erase(t);
    auto n = h.free.lower_bound(begin);
    if (n != h.free.end() && begin + size == n->first) size += n->second, n = h.free.erase(n);
    if (n != h.free.begin()) if (const auto p = std::prev(n); p->first + p->second == begin) { p->second += size; return; }
    h.free[begin] = size;
}

u32 MEMGetTotalFreeSizeForExpHeap(u32 h);
u32 MEMCreateExpHeapEx(u32 a, u32 size, u32 flags) { return create(a, size, flags, Heap::EXP); }
u32 MEMDestroyExpHeap(u32 h) { return heaps.erase(h), h; }
u32 MEMAllocFromExpHeapEx(u32 h, u32 size, s32 align) {
    Heap *x = heap(h);
    const u32 a = x ? exp_alloc(*x, size, align) : 0;
    if (static const bool tell = getenv("HEAPS"); tell && size >= 1 << 20) LOG("[heap] %08x gives %08x: %x bytes, by %x, from %08x; %x left\n", h, a, size, align, g_now->cpu.lr, MEMGetTotalFreeSizeForExpHeap(h));
    if (!a) LOG("[heap] %08x has no %x bytes, from %08x\n", h, size, g_now->cpu.lr);
    return a;
}
void MEMFreeToExpHeap(u32 h, u32 where) { if (Heap *x = heap(h); x && where) exp_free(*x, where); }
u32 MEMGetAllocatableSizeForExpHeapEx(u32 h, s32 align) {
    Heap *x = heap(h);
    u32 most = 0;
    const u32 a = std::max(4, std::abs(align));
    if (x) for (const auto &[from, size] : x->free) if (const u32 w = up(from + BLOCK_HEAD, a); w < from + size) most = std::max(most, from + size - w);
    return most;
}
u32 MEMGetTotalFreeSizeForExpHeap(u32 h) { Heap *x = heap(h); u32 n = 0; if (x) for (const auto &f : x->free) n += f.second - std::min(f.second, BLOCK_HEAD); return n; }  // (without their heads: a program takes a new heap whole by it)
u32 MEMGetSizeForMBlockExpHeap(u32 where) { return at<b32>(where - BLOCK_HEAD)[3]; }
u32 MEMSetGroupIDForExpHeap(u32 h, u32 g) { Heap *x = heap(h); return x ? std::exchange(x->group, g) : 0; }
u32 MEMGetGroupIDForExpHeap(u32 h) { Heap *x = heap(h); return x ? x->group : 0; }
u32 MEMResizeForMBlockExpHeap(u32 h, u32 where, u32 size) {
    Heap *x = heap(h);
    if (!x || !x->taken.contains(where)) return 0;
    const u32 room = at<b32>(where - BLOCK_HEAD)[0] + at<b32>(where - BLOCK_HEAD)[1] - where;
    if (size > room) return 0;
    return x->taken[where] = size, at<b32>(where - BLOCK_HEAD)[3] = size, size;
}
u32 MEMAdjustExpHeap(u32 h) { Heap *x = heap(h); return x ? x->to - h : 0; }
u32 MEMCheckExpHeap(u32, u32) { return 1; }
u32 MEMCheckHeap(u32, u32) { return 1; }

u32 MEMCreateFrmHeapEx(u32 a, u32 size, u32 flags) { return create(a, size, flags, Heap::FRAME); }
u32 MEMDestroyFrmHeap(u32 h) { return heaps.erase(h), h; }
u32 MEMAllocFromFrmHeapEx(u32 h, u32 size, s32 align) {
    Heap *x = heap(h);
    if (!x) return 0;
    const u32 a = std::max(4, std::abs(align));
    size = up(std::max(size, 1u), 4);
    if (align < 0) {
        const u32 w = (x->high - size) & ~(a - 1);
        return x->high < size || w < x->low ? 0 : x->high = w;
    }
    const u32 w = up(x->low, a);
    if ((u64)w + size > x->high) return 0;
    return x->low = w + size, w;
}
void MEMFreeToFrmHeap(u32 h, u32 how) { if (Heap *x = heap(h)) { if (how & 1) x->low = x->from; if (how & 2) x->high = x->to; } }
u32 MEMGetAllocatableSizeForFrmHeapEx(u32 h, s32 align) { Heap *x = heap(h); const u32 w = x ? up(x->low, std::max(4, std::abs(align))) : 0; return x && w < x->high ? x->high - w : 0; }
u32 MEMRecordStateForFrmHeap(u32 h, u32 tag) { Heap *x = heap(h); return x ? x->marks.push_back({tag, x->low, x->high}), 1 : 0; }
u32 MEMFreeByStateToFrmHeap(u32 h, u32 tag) {
    Heap *x = heap(h);
    while (x && !x->marks.empty()) {
        const auto m = x->marks.back();
        x->marks.pop_back();
        if (!tag || m.tag == tag) return x->low = m.low, x->high = m.high, 1;
    }
    return 0;
}
u32 MEMAdjustFrmHeap(u32 h) { Heap *x = heap(h); if (!x || x->high != x->to) return 0; return x->to = x->high = x->low, x->to - h; }
u32 MEMResizeForMBlockFrmHeap(u32 h, u32 where, u32 size) { Heap *x = heap(h); if (!x || where + size > x->high) return 0; return x->low = where + up(size, 4), size; }

u32 MEMCreateUnitHeapEx(u32 a, u32 size, u32 each, s32 align, u32 flags) {
    const u32 n = up(std::max(each, 4u), std::max(4, align)), h = create(a, size, flags, Heap::UNIT, n);
    if (Heap *x = heap(h)) for (u32 w = up(x->from, std::max(4, align)); w + n <= x->to; w += n) x->free[w] = n;
    return h;
}
u32 MEMAllocFromUnitHeap(u32 h) { Heap *x = heap(h); if (!x || x->free.empty()) return 0; const u32 w = x->free.begin()->first; return x->free.erase(w), w; }
void MEMFreeToUnitHeap(u32 h, u32 w) { if (Heap *x = heap(h); x && w) x->free[w] = x->each; }
u32 MEMCountFreeBlockForUnitHeap(u32 h) { Heap *x = heap(h); return x ? (u32)x->free.size() : 0; }

u32 MEMGetBaseHeapHandle(u32 which) { return which == 0 ? base[0] : which == 1 ? base[1] : which == 8 ? base[2] : 0; }
u32 MEMSetBaseHeapHandle(u32 which, u32 h) { u32 *p = which == 0 ? &base[0] : which == 1 ? &base[1] : which == 8 ? &base[2] : nullptr; return p ? std::exchange(*p, h) : 0; }
u32 MEMGetArena(u32 h) { for (u32 k = 0; k < 3; k++) if (base[k] == h) return k == 2 ? 8 : k; return -1; }
u32 MEMFindContainHeap(u32 a) { u32 best = 0; for (const auto &[h, x] : heaps) if (a >= x.from && a < x.to && h > best) best = h; return best; }
u32 MEMAllocFromDefaultHeap(u32 size) { return heap_alloc(size, 0x40); }
u32 MEMAllocFromDefaultHeapEx(u32 size, s32 align) { return heap_alloc(size, align); }
void MEMFreeToDefaultHeap(u32 where) { heap_free(where); }

// one that keeps nothing of its own among what it gives
u32 MEMInitBlockHeap(u32 h, u32 from, u32 to, u32, u32, u32 flags) {
    Heap &x = heaps[h] = {};
    x.kind = Heap::BLOCKS, x.from = x.low = from, x.to = x.high = to, x.free[from] = to - from;
    b32 *const p = at<b32>(h);
    memset(p, 0, HEAD), p[0] = 0x424C4B48, p[6] = from, p[7] = to, p[12] = flags;
    return h;
}
u32 blocks_take(Heap &x, std::map<u32, u32>::iterator f, u32 where, u32 size) {
    const auto [from, bytes] = *f;
    x.free.erase(f);
    if (where > from) x.free[from] = where - from;
    if (where + size < from + bytes) x.free[where + size] = from + bytes - where - size;
    return x.taken[where] = size, where;
}
u32 MEMAllocFromBlockHeapAt(u32 h, u32 where, u32 size) {
    Heap *x = heap(h);
    if (!x || !size) return 0;
    auto f = x->free.upper_bound(where);
    return f == x->free.begin() || (--f, (u64)where + size > (u64)f->first + f->second) ? 0 : blocks_take(*x, f, where, size);
}
u32 MEMAllocFromBlockHeapEx(u32 h, u32 size, s32 align) {
    Heap *x = heap(h);
    const u32 a = std::max(4, std::abs(align));
    size = up(std::max(size, 1u), 4);
    if (!x) return 0;
    if (align < 0) { for (auto f = x->free.end(); f != x->free.begin();) if (--f; f->second >= size) if (const u32 w = (f->first + f->second - size) & ~(a - 1); w >= f->first) return blocks_take(*x, f, w, size); }
    else for (auto f = x->free.begin(); f != x->free.end(); ++f) if (const u32 w = up(f->first, a); (u64)w + size <= (u64)f->first + f->second) return blocks_take(*x, f, w, size);
    return 0;
}
void MEMFreeToBlockHeap(u32 h, u32 where) {
    Heap *x = heap(h);
    if (!x || !x->taken.contains(where)) return;
    u32 size = x->taken[where];
    x->taken.erase(where);
    if (const auto n = x->free.find(where + size); n != x->free.end()) size += n->second, x->free.erase(n);
    auto p = x->free.lower_bound(where);
    if (p != x->free.begin() && (--p, p->first + p->second == where)) p->second += size; else x->free[where] = size;
}
u32 MEMGetAllocatableSizeForBlockHeapEx(u32 h, s32 align) {
    Heap *x = heap(h);
    u32 most = 0;
    if (x) for (const auto &[from, size] : x->free) if (const u32 w = up(from, std::max(4, std::abs(align))); w < from + size) most = std::max(most, from + size - w);
    return most;
}
u32 MEMGetTotalFreeSizeForBlockHeap(u32 h) { Heap *x = heap(h); u32 n = 0; if (x) for (const auto &f : x->free) n += f.second; return n; }
u32 MEMAddBlockHeapTracking(u32, u32, u32) { return 0; }
u32 MEMGetTrackingLeftInBlockHeap(u32) { return 0x1000; }

u32 MEMCalcHeapSizeForUnitHeap(u32 each, u32 count, s32 align) { const u32 a = std::max(4, align); return up(HEAD, a) + up(std::max(each, 4u), a) * count; }
u32 MEMGetGroupIDForMBlockExpHeap(u32 where) { return at<b32>(where - BLOCK_HEAD)[2]; }
u32 MEMCheckForMBlockExpHeap(u32 where, u32 h, u32) { Heap *x = heap(h); return x && x->taken.contains(where); }
u32 MEMiIsEmptyExpHeap(u32 h) { Heap *x = heap(h); return x && x->taken.empty(); }
u32 MEMiGetFreeStartForFrmHeap(u32 h) { Heap *x = heap(h); return x ? x->low : 0; }
u32 MEMiGetFreeEndForFrmHeap(u32 h) { Heap *x = heap(h); return x ? x->high : 0; }
u32 MEMFindParentHeap(u32 h) { u32 best = 0; for (const auto &[k, x] : heaps) if (k != h && h >= x.from && h < x.to && k > best) best = k; return best; }
u32 MEMCreateUserHeapHandle(u32 a, u32 size) { return create(a, size, 0, Heap::FRAME); }
u32 always_nothing() { return 0; }

// lists of things that hold their own links
struct List { b32 first, last; b16 count, link; };
b32 *link_of(List *l, u32 x) { return at<b32>(x + l->link); }  // before, after
void MEMInitList(List *l, u32 link) { l->first = l->last = 0, l->count = 0, l->link = link; }
void put_between(List *l, u32 before, u32 x, u32 after) {
    link_of(l, x)[0] = before, link_of(l, x)[1] = after;
    (before ? link_of(l, before)[1] : l->first) = x, (after ? link_of(l, after)[0] : l->last) = x, l->count += 1;
}
void MEMAppendListObject(List *l, u32 x) { put_between(l, l->last, x, 0); }
void MEMPrependListObject(List *l, u32 x) { put_between(l, 0, x, l->first); }
void MEMInsertListObject(List *l, u32 before, u32 x) { put_between(l, before ? (u32)link_of(l, before)[0] : (u32)l->last, x, before); }
void MEMRemoveListObject(List *l, u32 x) {
    const u32 before = link_of(l, x)[0], after = link_of(l, x)[1];
    (before ? link_of(l, before)[1] : l->first) = after, (after ? link_of(l, after)[0] : l->last) = before, l->count -= 1;
    link_of(l, x)[0] = link_of(l, x)[1] = 0;
}
u32 MEMGetNextListObject(List *l, u32 x) { return x ? link_of(l, x)[1] : l->first; }
u32 MEMGetPrevListObject(List *l, u32 x) { return x ? link_of(l, x)[0] : l->last; }
u32 MEMGetNthListObject(List *l, u32 n) { u32 x = l->first; while (x && n--) x = link_of(l, x)[1]; return x; }

struct Allocator { b32 functions, heap, a, b; };
u32 via(u32 h, u32 size, s32 align) { Heap *x = heap(h); return !x ? 0 : x->kind == Heap::EXP ? exp_alloc(*x, size, align) : x->kind == Heap::FRAME ? MEMAllocFromFrmHeapEx(h, size, align) : x->kind == Heap::BLOCKS ? MEMAllocFromBlockHeapEx(h, size, align) : MEMAllocFromUnitHeap(h); }
u32 allocator_alloc(Allocator *a, u32 size) { return a->heap ? via(a->heap, size, (s32)a->a) : heap_alloc(size, (s32)a->a); }
void allocator_free(Allocator *a, u32 where) {
    Heap *x = heap(a->heap);
    if (!a->heap) heap_free(where);
    else if (x && x->kind == Heap::EXP) exp_free(*x, where);
    else if (x && x->kind == Heap::UNIT) MEMFreeToUnitHeap(a->heap, where);
    else if (x && x->kind == Heap::BLOCKS) MEMFreeToBlockHeap(a->heap, where);
}
void allocator(Allocator *a, u32 h, s32 align) {
    static u32 table;
    if (!table) table = system_alloc(8), at<b32>(table)[0] = stub_of(ours<allocator_alloc>, "an allocator's alloc"), at<b32>(table)[1] = stub_of(ours<allocator_free>, "an allocator's free");
    a->functions = table, a->heap = h, a->a = align, a->b = 0;
}
void MEMInitAllocatorForDefaultHeap(Allocator *a) { allocator(a, 0, 0x40); }
void MEMInitAllocatorForExpHeap(Allocator *a, u32 h, s32 align) { allocator(a, h, align); }
void MEMInitAllocatorForFrmHeap(Allocator *a, u32 h, s32 align) { allocator(a, h, align); }
void MEMInitAllocatorForUnitHeap(Allocator *a, u32 h) { allocator(a, h, 4); }
u32 MEMAllocFromAllocator(Allocator *a, u32 size) { return allocator_alloc(a, size); }
void MEMFreeToAllocator(Allocator *a, u32 where) { allocator_free(a, where); }

template <auto fn, u32 n> void pointer_to(u32 a) { *at<b32>(a) = stub_of(ours<fn>, ("the default heap's " + std::to_string(n)).c_str()); }  // (by its name: each needs its own)
const Export k_list[] = {
    OURS(MEMCreateExpHeapEx), OURS(MEMDestroyExpHeap), OURS(MEMAllocFromExpHeapEx), OURS(MEMFreeToExpHeap), OURS(MEMGetAllocatableSizeForExpHeapEx), OURS(MEMGetTotalFreeSizeForExpHeap),
    OURS(MEMGetSizeForMBlockExpHeap), OURS(MEMSetGroupIDForExpHeap), OURS(MEMGetGroupIDForExpHeap), OURS(MEMResizeForMBlockExpHeap), OURS(MEMAdjustExpHeap), OURS(MEMCheckExpHeap),
    OURS(MEMCheckHeap), OURS(MEMCreateFrmHeapEx), OURS(MEMDestroyFrmHeap), OURS(MEMAllocFromFrmHeapEx), OURS(MEMFreeToFrmHeap), OURS(MEMGetAllocatableSizeForFrmHeapEx),
    OURS(MEMRecordStateForFrmHeap), OURS(MEMFreeByStateToFrmHeap), OURS(MEMAdjustFrmHeap), OURS(MEMResizeForMBlockFrmHeap), OURS(MEMCreateUnitHeapEx), OURS(MEMAllocFromUnitHeap),
    OURS(MEMFreeToUnitHeap), OURS(MEMCountFreeBlockForUnitHeap), NAMED("MEMDestroyUnitHeap", MEMDestroyExpHeap), OURS(MEMGetBaseHeapHandle), OURS(MEMSetBaseHeapHandle),
    OURS(MEMGetArena), OURS(MEMFindContainHeap), OURS(MEMInitAllocatorForDefaultHeap), OURS(MEMInitAllocatorForExpHeap), OURS(MEMInitAllocatorForFrmHeap),
    OURS(MEMInitBlockHeap), NAMED("MEMDestroyBlockHeap", MEMDestroyExpHeap), OURS(MEMAllocFromBlockHeapAt), OURS(MEMAllocFromBlockHeapEx), OURS(MEMFreeToBlockHeap),
    OURS(MEMGetAllocatableSizeForBlockHeapEx), OURS(MEMGetTotalFreeSizeForBlockHeap), OURS(MEMAddBlockHeapTracking), OURS(MEMGetTrackingLeftInBlockHeap),
    NAMED("MEMInitAllocatorForBlockHeap", MEMInitAllocatorForExpHeap), OURS(MEMCalcHeapSizeForUnitHeap), OURS(MEMGetGroupIDForMBlockExpHeap), OURS(MEMCheckForMBlockExpHeap), OURS(MEMiIsEmptyExpHeap),
    OURS(MEMiGetFreeStartForFrmHeap), OURS(MEMiGetFreeEndForFrmHeap), OURS(MEMFindParentHeap), OURS(MEMCreateUserHeapHandle), NAMED("MEMSetFillValForHeap", always_nothing),
    NAMED("MEMGetFillValForHeap", always_nothing), NAMED("MEMSetAllocModeForExpHeap", always_nothing), NAMED("MEMGetAllocModeForExpHeap", always_nothing), NAMED("MEMGetAllocDirForMBlockExpHeap", always_nothing),
    NAMED("MEMUseMarginOfAlignmentForExpHeap", always_nothing), NAMED("MEMDumpHeap", always_nothing), NAMED("CoreInitDefaultHeap", always_nothing), OURS(MEMInitList), OURS(MEMAppendListObject),
    OURS(MEMPrependListObject), OURS(MEMInsertListObject), OURS(MEMRemoveListObject), OURS(MEMGetNextListObject), OURS(MEMGetPrevListObject), OURS(MEMGetNthListObject),
    OURS(MEMInitAllocatorForUnitHeap), OURS(MEMAllocFromAllocator), OURS(MEMFreeToAllocator),
    {"MEMAllocFromDefaultHeap", ours<MEMAllocFromDefaultHeap>, 4, pointer_to<MEMAllocFromDefaultHeap, 0>},
    {"MEMAllocFromDefaultHeapEx", ours<MEMAllocFromDefaultHeapEx>, 4, pointer_to<MEMAllocFromDefaultHeapEx, 1>},
    {"MEMFreeToDefaultHeap", ours<MEMFreeToDefaultHeap>, 4, pointer_to<MEMFreeToDefaultHeap, 2>},
};
const Joins joins("coreinit", k_list);
}  // namespace

u32 heap_alloc(u32 size, s32 align) {
    Heap *h = heap(g_default);
    const u32 a = h ? exp_alloc(*h, size, align) : 0;
    if (static const bool tell = getenv("HEAPS"); tell && size >= 1 << 18) LOG("[heap] the default one gives %08x: %x bytes, by %x, from %08x\n", a, size, align, g_now ? g_now->cpu.lr : 0);
    if (!a) LOG("[heap] the default one has no %x bytes\n", size);
    return a;
}
void heap_free(u32 where) { if (Heap *h = heap(g_default); h && where) exp_free(*h, where); }
static u32 g_shown;
static void shared() {
    for (u32 k = 0; k < 3; k++) {
        u32 &b = base[k ? 3 - k : 0];  // (theirs come MEM1, the foreground's, MEM2)
        const u32 v = at<b32>(g_shown)[k];
        LOG("[heap] the program's own %s: %08x, was %08x\n", k ? k > 1 ? "MEM2" : "foreground" : "MEM1", v, b), b = v;
    }
}
u32 heaps_shown() {
    g_shown = system_alloc(12);
    at<b32>(g_shown)[0] = base[0], at<b32>(g_shown)[1] = base[2], at<b32>(g_shown)[2] = base[1];
    return g_shown;
}
u32 heaps_shared() { return stub_of(ours<shared>, "the memory is shared"); }
void heaps_start(u32 from, u32 to) {
    base[0] = create(MEM1_BASE, MEM1_SIZE, 0, Heap::FRAME), base[1] = g_default = create(from, to - from, 0, Heap::EXP), base[2] = create(FG_BASE, FG_SIZE, 0, Heap::FRAME);
}
