// The microphone Windows has chosen, open only while a program listens to one.
#include "../switch/mic.h"

#include <windows.h>

#include <mmsystem.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>

#include "../src/hw/platform.h"
#include "../src/input/mic.h"

namespace mic {
namespace {
constexpr u32 RATE = 48000, RING = 1 << 15, BEHIND = RATE / 50, TOO_FAR = RATE / 8;  // samples: whoever reads stays 20 ms behind what's heard, and a program wants what's heard now, not a backlog
s16 g_ring[RING];
std::atomic<u64> g_heard{0};  // samples, for ever
std::atomic<u32> g_source{AUTO};
std::atomic<bool> g_wanted{false}, g_over{false};
std::mutex g_life;
std::thread g_thread;
bool wanted() { return !g_over && g_wanted && g_source != OFF; }

void hear_one() {
    const WAVEFORMATEX as = {WAVE_FORMAT_PCM, 1, RATE, RATE * 2, 2, 16, 0};
    const HANDLE full = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HWAVEIN in = nullptr;
    if (const MMRESULT bad = waveInOpen(&in, WAVE_MAPPER, &as, (DWORD_PTR)full, 0, CALLBACK_EVENT)) {
        static MMRESULT told;
        if (std::exchange(told, bad) != bad) LOG("[mic] none can be opened: %u\n", bad);
        CloseHandle(full);
        return Sleep(1000);
    }
    static s16 pieces[4][RATE / 100];
    WAVEHDR h[4] = {};
    for (u32 k = 0; k < 4; k++) h[k].lpData = (char *)pieces[k], h[k].dwBufferLength = sizeof pieces[k], waveInPrepareHeader(in, &h[k], sizeof h[k]), waveInAddBuffer(in, &h[k], sizeof h[k]);
    LOG("[mic] Windows' one: %s\n", waveInStart(in) ? "it doesn't begin" : "begun");
    u32 idle = 0;
    for (u32 next = 0; wanted() && idle < 20; next %= 4) {  // (two seconds of nothing: it was taken out, and another may be there)
        WaitForSingleObject(full, 100);
        for (idle++; h[next].dwFlags & WHDR_DONE; next = (next + 1) % 4, idle = 0) {
            const u32 n = h[next].dwBytesRecorded / 2;
            u64 w = g_heard.load(std::memory_order_relaxed);
            for (u32 k = 0; k < n; k++) g_ring[w++ % RING] = pieces[next][k];
            g_heard.store(w, std::memory_order_release);
            h[next].dwFlags &= ~WHDR_DONE, waveInAddBuffer(in, &h[next], sizeof h[next]);
        }
    }
    waveInReset(in);
    for (WAVEHDR &one : h) waveInUnprepareHeader(in, &one, sizeof one);
    waveInClose(in), CloseHandle(full);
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
    g_source = source;
    g_hear = hear, g_listen = [](bool yes) {
        g_wanted = yes;
        std::lock_guard l(g_life);
        if (yes && !g_over && g_source != OFF && !g_thread.joinable()) g_thread = std::thread([] { while (!g_over) if (wanted()) hear_one(); else Sleep(20); });
    };
    if (g_wanted) g_listen(true);
}
void leave() {
    g_over = true;
    std::lock_guard l(g_life);
    if (g_thread.joinable()) g_thread.join();
}
}  // namespace mic
