// nx/switch.h and desktop.h on Windows, all but the window: threads, time, sound, and what the system knows.
#include <switch.h>

#include "../src/input/controls.h"
#include "words.h"

#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <process.h>
#include <timeapi.h>
#include <xinput.h>

#include <algorithm>
#include <cerrno>
#include <deque>
#include <mutex>
#include <utility>

std::wstring wide(const std::string &s) {
    std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
    return w;
}
std::string narrow(const wchar_t *w) {
    std::string s(WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), (int)s.size(), nullptr, nullptr);
    return s.pop_back(), s;
}

// ---- time: the processor's own count, whose pace is measured once by the system's clock
u64 desktop_ticks_second() {
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f), QueryPerformanceCounter(&a);
    const u64 from = ticks_now();
    do QueryPerformanceCounter(&b); while (b.QuadPart - a.QuadPart < f.QuadPart / 25);
    return (u64)((double)(ticks_now() - from) * f.QuadPart / (b.QuadPart - a.QuadPart));
}
void svcSleepThread(s64 ns) {
    if (ns <= 0) return void(SwitchToThread());
    static thread_local const struct Timer {
        HANDLE h = CreateWaitableTimerExW(nullptr, nullptr, 2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
        ~Timer() { if (h) CloseHandle(h); }
    } timer;
    // (it comes back up to half a millisecond late: the last bit is waited for here)
    const u64 until = ticks_now() + (u64)((double)ns * ticks_second() / 1e9);
    LARGE_INTEGER due;
    due.QuadPart = -std::max<s64>((ns - 500000) / 100, 0);
    if (due.QuadPart) if (!timer.h || !SetWaitableTimer(timer.h, &due, 0, nullptr, nullptr, FALSE) || WaitForSingleObject(timer.h, INFINITE)) Sleep(ns / 1000000);
    while ((s64)(until - ticks_now()) > 0) if (ns > 100000) SwitchToThread(); else YieldProcessor();
}

// ---- threads
static void priority(HANDLE t, u32 p) { SetThreadPriority(t, p < 0x2A ? THREAD_PRIORITY_HIGHEST : p <= 0x2C ? THREAD_PRIORITY_ABOVE_NORMAL : p > 0x30 ? THREAD_PRIORITY_BELOW_NORMAL : THREAD_PRIORITY_NORMAL); }
void svcSetThreadPriority(Handle, u32 p) { priority(GetCurrentThread(), p); }
struct Job { void (*f)(void *); void *of; };
Result threadCreate(Thread *t, void (*f)(void *), void *of, void *, size_t size, int p, int) {
    const auto go = [](void *j) -> unsigned { const Job job = *(Job *)j; delete (Job *)j; return job.f(job.of), 0; };
    t->own = (void *)_beginthreadex(nullptr, (unsigned)std::max<size_t>(size, 1 << 20), go, new Job{f, of}, CREATE_SUSPENDED | STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!t->own) return NOT_HERE;
    return priority(t->own, p), t->handle = 1, 0;
}
Result threadStart(Thread *t) { return ResumeThread(t->own) == (DWORD)-1; }
Result threadWaitForExit(Thread *t) { return WaitForSingleObject(t->own, INFINITE) != WAIT_OBJECT_0; }
Result threadClose(Thread *t) { return CloseHandle(t->own), *t = {}, 0; }
void mutexLock(Mutex *m) { AcquireSRWLockExclusive((SRWLOCK *)m); }
void mutexUnlock(Mutex *m) { ReleaseSRWLockExclusive((SRWLOCK *)m); }
void condvarWait(CondVar *c, Mutex *m) { SleepConditionVariableSRW((CONDITION_VARIABLE *)c, (SRWLOCK *)m, INFINITE, 0); }
void condvarWakeOne(CondVar *c) { WakeConditionVariable((CONDITION_VARIABLE *)c); }
Result svcGetInfo(u64 *out, u32 what, Handle, u64) {
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m, GlobalMemoryStatusEx(&m);
    return *out = what == InfoType_TotalMemorySize ? m.ullTotalPhys : m.ullTotalPhys - m.ullAvailPhys, 0;
}

// ---- the screen's times: whoever waits is woken at each, by a thread that asks for them
namespace {
struct FromHdc { HDC dc; UINT adapter; LUID id; UINT source; };  // (d3dkmthk.h's, which isn't in MinGW-w64)
struct Blank { UINT adapter, device, source; };
HANDLE g_beats;
}  // namespace
Result eventWait(Event *e, u64 ns) { return WaitForSingleObject(e->own, (DWORD)(ns / 1000000)) != WAIT_OBJECT_0; }
void eventClose(Event *e) { e->own = nullptr; }  // (that thread goes on)
Result viGetDisplayVsyncEvent(ViDisplay *, Event *e) {
    if (!g_beats) {
        g_beats = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        Thread t;
        if (threadCreate(&t, [](void *) {
            const HMODULE gdi = LoadLibraryW(L"gdi32.dll");
            const auto adapter = (LONG(WINAPI *)(FromHdc *))(void *)GetProcAddress(gdi, "D3DKMTOpenAdapterFromHdc");
            const auto wait = (LONG(WINAPI *)(const Blank *))(void *)GetProcAddress(gdi, "D3DKMTWaitForVerticalBlankEvent");
            Blank w{};
            for (bool open = false; adapter && wait;) {
                if (!open) {
                    FromHdc a{};
                    a.dc = GetDC(nullptr);
                    if ((open = !adapter(&a))) w.adapter = a.adapter, w.source = a.source;
                    ReleaseDC(nullptr, a.dc);
                }
                if (open && !wait(&w)) SetEvent(g_beats);
                else open = false, Sleep(500);
            }
        }, nullptr, nullptr, 0, 0x29, 0)) return NOT_HERE;
        threadStart(&t);
    }
    return e->own = g_beats, 0;
}

// ---- sound: what's given is kept until the system has room for it. A device that goes away is another one's turn
namespace {
IAudioClient *g_client;
IAudioRenderClient *g_render;
HANDLE g_room;
UINT32 g_holds;
std::deque<AudioOutBuffer *> g_waiting, g_gone;
u64 g_silent;  // with none to play on: when the next piece would have ended
void close_sound() {
    if (g_client) g_client->Stop();
    if (g_render) g_render->Release(), g_render = nullptr;
    if (g_client) g_client->Release(), g_client = nullptr;
}
bool open_sound() {
    static u64 again;
    if (ticks_now() < again) return false;
    again = ticks_now() + ticks_second();
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator *all = nullptr;
    IMMDevice *one = nullptr;
    const auto good = [&] {
        static const GUID enumerator = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}}, its = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}},
                          client = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}}, render = {0xF294ACFC, 0x3146, 0x4483, {0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2}};
        WAVEFORMATEX f = {WAVE_FORMAT_PCM, 2, 48000, 48000 * 4, 4, 16, 0};
        return !FAILED(CoCreateInstance(enumerator, nullptr, CLSCTX_ALL, its, (void **)&all)) && !FAILED(all->GetDefaultAudioEndpoint(eRender, eConsole, &one)) &&
               !FAILED(one->Activate(client, CLSCTX_ALL, nullptr, (void **)&g_client)) &&
               !FAILED(g_client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | 0x80000000 /* AUTOCONVERTPCM */ | 0x08000000 /* SRC_DEFAULT_QUALITY */, 200000, 0, &f, nullptr)) &&
               !FAILED(g_client->SetEventHandle(g_room)) && !FAILED(g_client->GetBufferSize(&g_holds)) && !FAILED(g_client->GetService(render, (void **)&g_render)) && !FAILED(g_client->Start());
    }();
    if (one) one->Release();
    if (all) all->Release();
    static bool told;
    if (!good) { if (!std::exchange(told, true)) LOG("[sound] there's nothing to play on\n"); return close_sound(), false; }
    return LOG("[sound] Windows keeps %u frames\n", g_holds), told = false, true;
}
}  // namespace
Result audoutInitialize() { if (!g_room) g_room = CreateEventW(nullptr, FALSE, FALSE, nullptr); return 0; }
void audoutExit() {}
Result audoutStartAudioOut() { return g_silent = 0, 0; }
void audoutStopAudioOut() { close_sound(), g_waiting.clear(), g_gone.clear(); }
Result audoutAppendAudioOutBuffer(AudioOutBuffer *b) { return g_waiting.push_back(b), 0; }
Result audoutWaitPlayFinish(AudioOutBuffer **b, u32 *n, u64 ns) {
    const u64 until = ticks_now() + ns * (ticks_second() / 1000000) / 1000;
    for (*n = 0;;) {
        if (!g_client && !open_sound() && !g_waiting.empty()) {  // (the time goes by all the same)
            const u64 now = ticks_now(), piece = g_waiting.front()->data_size / 4 * ticks_second() / 48000;
            g_silent = std::max(g_silent, now - 4 * piece) + piece;
            if (g_silent > now) svcSleepThread(ticks_ns(g_silent - now));
            g_gone.push_back(g_waiting.front()), g_waiting.pop_front();
        }
        while (g_client && !g_waiting.empty()) {
            const u32 frames = g_waiting.front()->data_size / 4;
            UINT32 there = 0;
            BYTE *to = nullptr;
            const HRESULT r = g_client->GetCurrentPadding(&there);
            if (!FAILED(r) && g_holds - there < frames) break;
            if (FAILED(r) || FAILED(g_render->GetBuffer(frames, &to))) { close_sound(); break; }
            memcpy(to, g_waiting.front()->buffer, frames * 4), g_render->ReleaseBuffer(frames, 0);
            g_gone.push_back(g_waiting.front()), g_waiting.pop_front();
        }
        if (!g_gone.empty()) return *b = g_gone.front(), g_gone.pop_front(), *n = 1, 0;
        if (ticks_now() >= until) return NOT_HERE;
        if (g_client) WaitForSingleObject(g_room, 20);
    }
}

// ---- controllers: XInput's. (One that isn't there is slow to ask for: every two seconds)
namespace desktop {
Gamepad gamepad(u32 k) {
    static u64 again[4];
    Gamepad g{};
    XINPUT_STATE s{};
    if (k >= 4 || ticks_now() < again[k]) return g;
    if (XInputGetState(k, &s)) return again[k] = ticks_now() + 2 * ticks_second(), g;
    const auto &p = s.Gamepad;
    // (by where they are, not by their letters: a Nintendo's A is on the right)
    static const std::pair<WORD, u32> is[] = {{XINPUT_GAMEPAD_B, controls::A}, {XINPUT_GAMEPAD_A, controls::B}, {XINPUT_GAMEPAD_Y, controls::X}, {XINPUT_GAMEPAD_X, controls::Y}, {XINPUT_GAMEPAD_LEFT_SHOULDER, controls::L}, {XINPUT_GAMEPAD_RIGHT_SHOULDER, controls::R},
        {XINPUT_GAMEPAD_START, controls::PLUS}, {XINPUT_GAMEPAD_BACK, controls::MINUS}, {XINPUT_GAMEPAD_DPAD_UP, controls::UP}, {XINPUT_GAMEPAD_DPAD_DOWN, controls::DOWN}, {XINPUT_GAMEPAD_DPAD_LEFT, controls::LEFT}, {XINPUT_GAMEPAD_DPAD_RIGHT, controls::RIGHT},
        {XINPUT_GAMEPAD_LEFT_THUMB, controls::L3}, {XINPUT_GAMEPAD_RIGHT_THUMB, controls::R3}};
    for (auto [from, to] : is) if (p.wButtons & from) g.buttons |= to;
    g.here = true, g.trigger[0] = p.bLeftTrigger / 255.0f, g.trigger[1] = p.bRightTrigger / 255.0f;
    if (p.bLeftTrigger > 60) g.buttons |= controls::ZL;
    if (p.bRightTrigger > 60) g.buttons |= controls::ZR;
    const SHORT v[4] = {p.sThumbLX, p.sThumbLY, p.sThumbRX, p.sThumbRY};
    for (u32 j = 0; j < 4; j++) g.stick[j / 2][j % 2] = std::max(-1.0f, v[j] / 32767.0f);
    return g;
}
void shake(u32 k, float low, float high) {
    XINPUT_VIBRATION v = {(WORD)(std::clamp(low, 0.0f, 1.0f) * 65535), (WORD)(std::clamp(high, 0.0f, 1.0f) * 65535)};
    XInputSetState(k, &v);
}

// ---- the system
const std::string &home() {
    static const std::string h = [] {
        wchar_t p[MAX_PATH] = {};
        const wchar_t *const other = _wgetenv(L"CACHALOTE_HOME");
        if (other) wcsncpy(p, other, MAX_PATH - 1);
        else { GetModuleFileNameW(nullptr, p, MAX_PATH); if (wchar_t *e = wcsrchr(p, L'\\')) *e = 0; }
        std::string s = narrow(p);
        for (char &c : s) if (c == '\\') c = '/';
        while (!s.empty() && s.back() == '/') s.pop_back();
        return s;
    }();
    return h;
}
std::vector<std::string> drives() {
    std::vector<std::string> v;
    const DWORD there = GetLogicalDrives();
    for (int k = 0; k < 26; k++) if (there >> k & 1) v.push_back(std::string(1, (char)('A' + k)) + ":");
    return v;
}
std::string whats_wrong() {
    __builtin_cpu_init();
    if (!__builtin_cpu_supports("avx2") || !__builtin_cpu_supports("bmi2") || !__builtin_cpu_supports("fma")) return "This computer's processor is too old: it needs one with AVX2 (Intel's since 2013, AMD's since 2015).";
    const std::string f = home() + "/write.tmp";
    if (FILE *t = fopen(f.c_str(), "wb")) return fclose(t), remove(f.c_str()), "";
    return "Saves and settings are kept beside this program, and nothing can be written in its folder.\n\nMove it to a folder of yours, and open it again.";
}
s32 ahead_of_greenwich() {
    TIME_ZONE_INFORMATION z;
    const DWORD k = GetTimeZoneInformation(&z);
    return -60 * (z.Bias + (k == TIME_ZONE_ID_DAYLIGHT ? z.DaylightBias : z.StandardBias));
}
int language() {
    const LANGID l = GetUserDefaultUILanguage();
    const int sub = SUBLANGID(l);
    switch (PRIMARYLANGID(l)) {
        case LANG_JAPANESE: return 0;
        case LANG_FRENCH: return 2;
        case LANG_GERMAN: return 3;
        case LANG_ITALIAN: return 4;
        case LANG_SPANISH: return 5;
        case LANG_CHINESE: return sub == SUBLANG_CHINESE_SIMPLIFIED ? 6 : 11;
        case LANG_KOREAN: return 7;
        case LANG_DUTCH: return 8;
        case LANG_PORTUGUESE: return 9;
        case LANG_RUSSIAN: return 10;
        default: return 1;
    }
}

// ---- faults: those of translated code first (memory.cpp), wherever they come; the others end the program, and what's known of them is told
static void (*g_tell)(const char *);
void on_fault(void (*tell)(const char *)) {
    g_tell = tell;
    AddVectoredExceptionHandler(1, [](EXCEPTION_POINTERS *e) -> LONG {
        const EXCEPTION_RECORD &r = *e->ExceptionRecord;
        if (r.ExceptionCode != EXCEPTION_ACCESS_VIOLATION || r.NumberParameters < 2) return EXCEPTION_CONTINUE_SEARCH;
        u64 pc = e->ContextRecord->Rip;
        if (!code_faulted(pc, r.ExceptionInformation[1])) return EXCEPTION_CONTINUE_SEARCH;
        return e->ContextRecord->Rip = pc, EXCEPTION_CONTINUE_EXECUTION;
    });
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS *e) -> LONG {
        static bool again;
        if (again) return EXCEPTION_CONTINUE_SEARCH;
        again = true;
        const EXCEPTION_RECORD &r = *e->ExceptionRecord;
        const CONTEXT &c = *e->ContextRecord;
        const u64 ours = (u64)GetModuleHandleW(nullptr);
        char t[256];
        const auto say = [&](auto... a) { snprintf(t, sizeof t, a...), g_tell(t); };
        say("[fault] kind %08lx, at %016llx (program +%llx), address %016llx\n", r.ExceptionCode, c.Rip, c.Rip - ours, r.NumberParameters > 1 ? r.ExceptionInformation[1] : 0);
        const u64 x[16] = {c.Rax, c.Rcx, c.Rdx, c.Rbx, c.Rsp, c.Rbp, c.Rsi, c.Rdi, c.R8, c.R9, c.R10, c.R11, c.R12, c.R13, c.R14, c.R15};
        for (u32 k = 0; k < 16; k += 4) say("[fault] %016llx %016llx %016llx %016llx\n", x[k], x[k + 1], x[k + 2], x[k + 3]);
        MEMORY_BASIC_INFORMATION m{};
        VirtualQuery((void *)c.Rsp, &m, sizeof m);
        const u64 *const sp = (const u64 *)c.Rsp, *const end = (const u64 *)((u64)m.BaseAddress + m.RegionSize);
        for (u32 k = 0, n = 0; k < 1024 && sp + k < end && n < 24; k++) if (sp[k] - ours < 0x4000000) say("[fault] called from +%llx\n", sp[k] - ours), n++;
        g_tell("");
        return EXCEPTION_EXECUTE_HANDLER;
    });
}
}  // namespace desktop
int desktop_pad_of(u32 player);  // Windows' number of a player's, or -1
void hidSendVibrationValues(const HidVibrationDeviceHandle *h, const HidVibrationValue *v, s32 n) {
    // (a hum at a pace of its own is lost on a motor: only how strong)
    float low = 0, high = 0;
    for (s32 k = 0; k < n; k++) low = std::max(low, v[k].amp_low), high = std::max(high, v[k].amp_high);
    if (const int k = desktop_pad_of(h->player); k >= 0) desktop::shake(k, low, high);
}

// ---- the program's beginning and its end
static std::string g_next;
void envSetNextLoad(const char *, const char *arguments) { g_next = arguments; }
static const struct Life {
    Life() {
        timeBeginPeriod(1), _fmode = _O_BINARY;
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        // (Windows 11 goes back to 15 ms by itself, and to its slower cores, for a program whose window isn't seen: a game goes on there)
        PROCESS_POWER_THROTTLING_STATE t = {PROCESS_POWER_THROTTLING_CURRENT_VERSION, PROCESS_POWER_THROTTLING_EXECUTION_SPEED | 4 /* the timers' */, 0};
        SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &t, sizeof t);
    }
} g_life;
void window_where();  // window.cpp
void desktop::next() {
    fflush(nullptr);
    if (g_next.empty()) return;
    window_where();
    std::wstring line = wide(g_next);
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    STARTUPINFOW s{};
    s.cb = sizeof s;
    PROCESS_INFORMATION p;
    if (CreateProcessW(self, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &s, &p)) AllowSetForegroundWindow(p.dwProcessId), CloseHandle(p.hThread), CloseHandle(p.hProcess);
}

// As Unix has them: a file takes another's name whether there is one with it or not
extern "C" int __wrap_rename(const char *from, const char *to) { return MoveFileExW(wide(from).c_str(), wide(to).c_str(), MOVEFILE_REPLACE_EXISTING) ? 0 : (errno = EACCES, -1); }
extern "C" int __wrap_remove(const char *path) {
    const std::wstring p = wide(path);
    if (DeleteFileW(p.c_str()) || RemoveDirectoryW(p.c_str())) return 0;
    return errno = GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES ? ENOENT : EACCES, -1;
}
