// The controllers' vibration. The system takes what it's to be from now on, and it takes its time to: so it's another thread that tells it, every five
// thousandths of a second while there's something, a little behind the program, which does a picture's worth of its time at once and then waits.
#include "feel.h"

#include <switch.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace feel {
namespace {
constexpr u32 MOST = 16, BEHIND = 4, OVER = 12;  // in the list, at the beginning, and how many times without another until it stops
constexpr u64 EACH = 5000000;
struct Queue {
    struct One { Feel f; u32 sides; bool own; } list[MOST];
    u32 in = 0, out = 0, none = OVER, from = 0;
    bool going = false;
    One now{};
} g_queues[4];
Mutex g_lock;
CondVar g_any;
Thread g_thread;
bool g_runs, g_over;

struct Style { HidNpadStyleTag tag; s32 n; };
constexpr Style k_styles[] = {{HidNpadStyleTag_NpadFullKey, 2}, {HidNpadStyleTag_NpadJoyDual, 2}, {HidNpadStyleTag_NpadJoyLeft, 1}, {HidNpadStyleTag_NpadJoyRight, 1}, {HidNpadStyleTag_NpadGc, 1}, {HidNpadStyleTag_NpadHandheld, 2}};
constexpr u32 STYLES = std::size(k_styles), JOYS = 1, GC = 4, OWN = 5;
struct Device { HidVibrationDeviceHandle h[2]; bool made = false; } g_devices[4][STYLES];

void shake(u32 player, u32 style, const Feel &f, u32 sides) {
    Device &d = g_devices[style == OWN ? 0 : player][style];
    const HidNpadIdType id = style == OWN ? HidNpadIdType_Handheld : (HidNpadIdType)(HidNpadIdType_No1 + player);
    const Style &s = k_styles[style];
    if (!d.made) { if (R_FAILED(hidInitializeVibrationDevices(d.h, s.n, id, s.tag))) return; d.made = true; }
    if (style == GC) return void(hidSendVibrationGcErmCommand(d.h[0], f.any() ? HidVibrationGcErmCommand_Start : HidVibrationGcErmCommand_Stop));  // (it has a motor)
    HidVibrationValue v[2];
    for (u32 k = 0; k < 2; k++) {
        const bool on = s.n == 1 || sides >> k & 1;
        v[k] = {on ? f.low : 0, f.low_hz, on ? f.high : 0, f.high_hz};
    }
    hidSendVibrationValues(d.h, v, s.n);
}
void tell(u32 player, const Queue::One &o) {
    const u32 has = hidGetNpadStyleSet((HidNpadIdType)(HidNpadIdType_No1 + player));
    for (u32 k = 0; k < STYLES; k++) if (k == OWN ? o.own && hidGetNpadStyleSet(HidNpadIdType_Handheld) & k_styles[OWN].tag : has & k_styles[k].tag) shake(player, k, o.f, k == JOYS ? o.sides : BOTH);
}
bool same(const Queue::One &a, const Queue::One &b) { return a.f.low == b.f.low && a.f.high == b.f.high && a.f.low_hz == b.f.low_hz && a.f.high_hz == b.f.high_hz && a.sides == b.sides && a.own == b.own; }
void run(void *) {
    for (u64 due = 0;;) {
        bool any = false, news[4]{};
        Queue::One to[4];
        mutexLock(&g_lock);
        for (;;) {
            for (const Queue &q : g_queues) any |= q.going || q.in != q.out;
            if (any || g_over) break;
            condvarWait(&g_any, &g_lock), due = 0;
        }
        for (u32 k = 0; k < 4; k++) {
            Queue &q = g_queues[k];
            if (!q.going && q.in == q.out) continue;
            if (!q.going && q.in - q.out < BEHIND && ++q.from < BEHIND) continue;  // (it hasn't said much yet)
            q.going = true, q.from = 0;
            if (q.in - q.out > 2 * BEHIND) q.out = q.in - BEHIND;
            Queue::One o = q.now;
            if (q.in != q.out) o = q.list[q.out++ % MOST], q.none = 0;
            else if (++q.none >= OVER || !o.f.any()) o.f = {}, q.going = false;
            if (g_over) o.f = {};
            news[k] = !same(o, q.now), q.now = o, to[k] = o;
        }
        const bool over = g_over;
        mutexUnlock(&g_lock);
        for (u32 k = 0; k < 4; k++) if (news[k]) tell(k, to[k]);
        if (over) return;
        const u64 now = armTicksToNs(armGetSystemTick());
        due = due && due + EACH > now - EACH ? due + EACH : now + EACH;
        if (due > now) svcSleepThread(due - now);
    }
}
}  // namespace

void put(u32 player, const Feel &f, u32 sides, bool own) {
    if (player >= 4 || g_over) return;
    mutexLock(&g_lock);
    Queue &q = g_queues[player];
    if (f.any() || q.going || q.in != q.out) {
        if (q.in - q.out == MOST) q.out++;
        q.list[q.in++ % MOST] = {f, sides, own}, condvarWakeOne(&g_any);
        // (asleep nearly always, and above the painter: at a late hour it's another note)
        if (!g_runs) g_runs = R_SUCCEEDED(threadCreate(&g_thread, run, nullptr, nullptr, 0x4000, 0x2B, 1)) && R_SUCCEEDED(threadStart(&g_thread));
    }
    mutexUnlock(&g_lock);
}
void stop() {
    mutexLock(&g_lock);
    for (Queue &q : g_queues) if (q.going || q.in != q.out) q.going = true, q.out = q.in, q.none = OVER;
    condvarWakeOne(&g_any), mutexUnlock(&g_lock);
}
void leave() {
    mutexLock(&g_lock), g_over = true, condvarWakeOne(&g_any), mutexUnlock(&g_lock);
    if (std::exchange(g_runs, false)) threadWaitForExit(&g_thread), threadClose(&g_thread);
    for (u32 k = 0; k < 4; k++) if (g_queues[k].now.f.any()) g_queues[k].now.f = {}, tell(k, g_queues[k].now);
}
}  // namespace feel
