// The system's service of sound that comes in, by hand: libnx's opens the headset's as it starts, and keeps no more than one. As in Toronja Loader.
#include "mic.h"

#include <switch.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "../src/hw/platform.h"

namespace mic {
namespace {
constexpr u32 RATE = 48000, RING = 1 << 15, BEHIND = RATE / 50, TOO_FAR = RATE / 8;  // samples: whoever reads stays 20 ms behind what's heard, and a program wants what's heard now, not a backlog
s16 g_ring[RING];
std::atomic<u64> g_heard{0};  // samples, for ever
std::atomic<u32> g_source{AUTO}, g_changed{0};
std::atomic<bool> g_wanted{false}, g_over{false};
std::mutex g_life;
bool g_runs;
Thread g_thread;
Service g_in;
u64 ms_now() { return armTicksToNs(armGetSystemTick()) / 1000000; }
bool wanted() { return !g_over && g_wanted && g_source != OFF; }

void keep(const s16 *in, u32 n, u32 channels, u32 rate) {  // all of the console's are at 48 kHz; one on USB may not be
    u64 w = g_heard.load(std::memory_order_relaxed);
    for (u32 k = 0, many = (u64)n * RATE / rate; k < many; k++, w++) {
        const s16 *const p = in + (u64)k * rate / RATE * channels;
        int v = 0;
        for (u32 c = 0; c < channels; c++) v += p[c];
        g_ring[w % RING] = v / (int)channels;
    }
    g_heard.store(w, std::memory_order_release);
}

struct Piece { u64 next, buffer, buffer_size, data_size, data_offset; };
constexpr u32 NAME = 0x100, PIECES = 4;
constexpr size_t PIECE = 0x1000;
std::vector<std::string> named(u32 command) {
    char names[8][NAME] = {};
    u32 n = 0;
    std::vector<std::string> v;
    if (R_FAILED(serviceDispatchOut(&g_in, command, n, .buffer_attrs = {(u32)((command ? SfBufferAttr_HipcAutoSelect : SfBufferAttr_HipcMapAlias) | SfBufferAttr_Out)}, .buffers = {{names, sizeof names}}))) return v;
    for (u32 k = 0; k < std::min<u32>(n, 8); k++) names[k][NAME - 1] = 0, v.push_back(names[k]);
    return v;
}
u32 kind(std::string s) {
    for (char &c : s) c |= c >= 'A' && c <= 'Z' ? 32 : 0;
    const auto has = [&](const char *w) { return s.find(w) != std::string::npos; };
    return has("uac") || has("usb") ? USB : has("headset") || has("headphone") ? HEADSET : OWN;
}
// The one to open. By itself: one on USB, a headset's, the console's own. `deaf`, a kind that gave not one sound, is the last: a jack is always there, with something in it or not
std::string pick(u32 want, u32 deaf) {
    std::vector<std::string> all = named(0);
    for (u32 c : {2u, 4u}) for (const std::string &s : named(c)) if (std::find(all.begin(), all.end(), s) == all.end()) all.push_back(s);  // (since 3.0.0; the last, only what's plugged in)
    static std::vector<std::string> told;
    if (all != told) { told = all; for (const std::string &s : all) LOG("[mic] there's \"%s\"\n", s.c_str()); }
    std::string best;
    int most = -1;
    for (const std::string &s : all) {
        const u32 k = kind(s);
        if (want != AUTO && k != want) continue;
        const int worth = k == deaf ? 0 : k == USB ? 3 : k == HEADSET ? 2 : 1;
        if (worth > most) most = worth, best = s;
    }
    return best.empty() && (want == AUTO || want == HEADSET) ? "BuiltInHeadset" : best;
}

struct In {
    Service s = {};
    Event done = {};
    u32 rate = 0, channels = 0;
    bool usb_way = false;
    u8 *mem = nullptr;
    Piece piece[PIECES] = {};
    ~In() {
        if (serviceIsActive(&s)) serviceDispatch(&s, 2), serviceClose(&s);
        if (done.revent && done.revent != INVALID_HANDLE) eventClose(&done);
        free(mem);
    }
    Result give(u32 k) {  // to be filled: a hundredth of a second
        Piece &p = piece[k];
        const u64 tag = k + 1;
        p = {0, (u64)(mem + k * PIECE), PIECE, std::min<u64>(rate / 100 * channels * 2, PIECE), 0};
        armDCacheFlush((void *)p.buffer, PIECE);
        if (usb_way) return serviceDispatchIn(&s, 10, tag, .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_In}, .buffers = {{&p, sizeof p}}, .in_num_handles = 1, .in_handles = {done.revent});
        return serviceDispatchIn(&s, 3, tag, .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_In}, .buffers = {{&p, sizeof p}});
    }
    Result open(const std::string &name) {
        char asked[NAME] = {}, got[NAME] = {};
        snprintf(asked, sizeof asked, "%s", name.c_str());
        const struct { u32 rate, channels; u64 pid; } in = {0, 0, 0};
        struct { u32 rate, channels, format, state; } out = {};
        const bool later = hosversionAtLeast(3, 0, 0);
        const u32 attr = later ? SfBufferAttr_HipcAutoSelect : SfBufferAttr_HipcMapAlias;
        Result rc = serviceDispatchInOut(&g_in, later ? 3 : 1, in, out, .buffer_attrs = {(u32)(attr | SfBufferAttr_In), (u32)(attr | SfBufferAttr_Out)}, .buffers = {{asked, sizeof asked}, {got, sizeof got}},
            .in_send_pid = true, .in_num_handles = 1, .in_handles = {CUR_PROCESS_HANDLE}, .out_num_objects = 1, .out_objects = &s);
        if (R_FAILED(rc)) return s = {}, rc;
        rate = out.rate ? out.rate : RATE, channels = std::clamp<u32>(out.channels, 1, 6);
        Handle h = INVALID_HANDLE;
        if (R_FAILED(rc = serviceDispatch(&s, 4, .out_handle_attrs = {SfOutHandleAttr_HipcCopy}, .out_handles = &h))) return rc;
        eventLoadRemote(&done, h, true);
        if (!(mem = (u8 *)memalign(0x1000, PIECES * PIECE))) return MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
        memset(mem, 0, PIECES * PIECE);
        if (R_FAILED(rc = give(0))) {  // (one on USB may have its pieces taken another way)
            usb_way = true;
            if (R_FAILED(give(0))) return rc;
        }
        for (u32 k = 1; k < PIECES; k++) if (R_FAILED(rc = give(k))) return rc;
        rc = serviceDispatch(&s, 1);  // begin
        return LOG("[mic] \"%s\": %u Hz, %u channels, format %u%s; begun %08x\n", got, rate, channels, out.format, usb_way ? ", USB's way" : "", rc), rc;
    }
};

u32 g_deaf = OFF;
void hear_one() {
    if (!serviceIsActive(&g_in)) if (const Result rc = smGetService(&g_in, "audin:u"); R_FAILED(rc)) return g_in = {}, LOG("[mic] the system doesn't give its service: %08x\n", rc), g_over = true, void();
    const u32 as = g_changed, want = g_source;
    const std::string name = pick(want, g_deaf);
    In in;
    const Result rc = name.empty() ? 1 : in.open(name);
    if (R_FAILED(rc)) {
        static u32 told;
        if (std::exchange(told, rc) != rc) LOG("[mic] none can be opened: %s %08x\n", name.c_str(), rc);
        if (want == AUTO) g_deaf = kind(name);
        return svcSleepThread(500000000);
    }
    bool any = false;
    for (u64 last = ms_now(), looked = last; wanted() && g_changed == as;) {
        eventWait(&in.done, 100000000), eventClear(&in.done);
        u64 tags[PIECES] = {};
        u32 n = 0;
        if (R_FAILED(serviceDispatchOut(&in.s, in.usb_way ? 11 : 5, n, .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out}, .buffers = {{tags, sizeof tags}}))) return;
        const u64 t = ms_now();
        for (u32 k = 0; k < std::min(n, PIECES); k++) {
            if (!tags[k] || tags[k] > PIECES) continue;
            const Piece &p = in.piece[tags[k] - 1];
            armDCacheFlush((void *)p.buffer, PIECE);
            const s16 *const px = (const s16 *)p.buffer;
            const u32 size = std::min<u64>(p.data_size, PIECE) / 2;
            for (u32 j = 0; j < size && !any; j++) any = px[j] != 0;
            keep(px, size / in.channels, in.channels, in.rate), in.give((u32)tags[k] - 1), last = t;
        }
        if (t - last > 1000) return;  // (it was taken out)
        if (t - looked < 2000 || want != AUTO) continue;
        looked = t;
        // two seconds of nothing at all is an empty jack: another kind, if there is one. And a better one that has come since is taken
        if (!any && g_deaf != kind(name) && pick(AUTO, kind(name)) != name) return void(g_deaf = kind(name));
        if (kind(name) != USB && g_deaf != USB && kind(pick(AUTO, g_deaf)) == USB) return;
    }
}
void run(void *) {
    while (!g_over) if (wanted()) hear_one(); else svcSleepThread(20000000), g_deaf = OFF;
    if (serviceIsActive(&g_in)) serviceClose(&g_in), g_in = {};
}
void hear(s16 *to, u32 n, u32 rate) {
    static double at = -1;
    const double step = (double)RATE / rate, need = n * step, w = (double)g_heard.load(std::memory_order_acquire);
    if (g_source == OFF || w < BEHIND + need + 1) return at = -1, void(memset(to, 0, n * 2));
    if (at < 0 || at + need + 1 > w || at + TOO_FAR < w) at = w - need - BEHIND;
    for (u32 k = 0; k < n; k++) {
        const double x = at + k * step;
        const u64 i = (u64)x;
        const float f = (float)(x - (double)i);
        to[k] = (s16)(g_ring[i % RING] * (1 - f) + g_ring[(i + 1) % RING] * f);
    }
    at += need;
}
}  // namespace

void choose(u32 source) {
    if (g_source.exchange(source) != source) g_changed++;
    g_hear = hear, g_listen = [](bool yes) {
        g_wanted = yes;
        std::lock_guard l(g_life);
        if (!yes || g_runs || g_over || g_source == OFF) return;
        // (asleep nearly always, and above the painter: what's heard late is lost)
        g_runs = R_SUCCEEDED(threadCreate(&g_thread, run, nullptr, nullptr, 0x8000, 0x2B, 1)) && R_SUCCEEDED(threadStart(&g_thread));
    };
    if (g_wanted) g_listen(true);
}
void leave() {
    g_over = true;
    std::lock_guard l(g_life);
    if (std::exchange(g_runs, false)) threadWaitForExit(&g_thread), threadClose(&g_thread);
}
}  // namespace mic
