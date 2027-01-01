// The PC's window: a thread of its own opens it and hears its messages; OpenGL draws in a child of it, from whichever thread has it. What's drawn is a picture
// of a size of its own (desktop::surface), and it's enlarged or reduced to the window, 16:9 always.
#include <utility>
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <process.h>

#include <algorithm>
#include <cmath>
#include <mutex>

#include "desktop.h"
#include "nx/EGL/egl.h"
#include "nx/glad/glad.h"
#include "words.h"

namespace {
HWND g_window, g_pane;
HDC g_dc;  // the pane's
DWORD g_thread;
std::atomic<bool> g_closed, g_full, g_seen;  // g_seen: there's been a picture
std::atomic<int> g_w{1280}, g_h{720};        // of the window that a 16:9 picture takes
constexpr UINT WM_CALL = WM_APP + 1;
constexpr const wchar_t *k_name = L"Cachalote";

std::mutex g_mutex;
bool g_held[256], g_in_game;
int g_mx = -1, g_my = -1;
bool g_left, g_right, g_over;
u64 g_moved;  // the pointer goes away when it's still

void measure() {
    RECT r;
    GetClientRect(g_window, &r);
    if (!r.right || !r.bottom) return;  // (put away)
    g_w = std::min<int>(r.right, r.bottom * 16 / 9), g_h = std::min<int>(r.bottom, r.right * 9 / 16);
    if (g_pane) MoveWindow(g_pane, 0, 0, r.right, r.bottom, FALSE);
}
WINDOWPLACEMENT g_before = {sizeof g_before, 0, 0, {}, {}, {}};
void whole_screen(bool on) {
    if (g_full.exchange(on) == on) return;
    if (on) {
        MONITORINFO m = {sizeof m, {}, {}, 0};
        GetWindowPlacement(g_window, &g_before), GetMonitorInfoW(MonitorFromWindow(g_window, MONITOR_DEFAULTTONEAREST), &m);
        const RECT &r = m.rcMonitor;
        SetWindowLongPtrW(g_window, GWL_STYLE, WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN), SetWindowPos(g_window, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
    } else {
        SetWindowLongPtrW(g_window, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_CLIPCHILDREN), SetWindowPlacement(g_window, &g_before);
        SetWindowPos(g_window, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
}
LRESULT CALLBACK on_message(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
        case WM_CALL: return ((void (*)(void *))a)((void *)b), 0;
        case WM_CLOSE: return g_closed = true, 0;
        case WM_SIZE: return g_window = w, measure(), 0;
        case WM_ERASEBKGND: { RECT r; if (!g_seen) GetClientRect(w, &r), FillRect((HDC)a, &r, (HBRUSH)GetStockObject(BLACK_BRUSH)); return 1; }
        case WM_KEYDOWN: case WM_SYSKEYDOWN: {
            const bool first = !(b >> 30 & 1);
            if (a == VK_F11 || (a == VK_RETURN && m == WM_SYSKEYDOWN)) { if (first) whole_screen(!g_full); return 0; }
            if (a == VK_F4 && m == WM_SYSKEYDOWN) break;
            std::lock_guard l(g_mutex);
            if (a < 256) g_held[a] = true;
            return 0;
        }
        case WM_KEYUP: case WM_SYSKEYUP: { std::lock_guard l(g_mutex); if (a < 256) g_held[a] = false; return 0; }
        case WM_SYSCHAR: return 0;  // (no beep for alt and a key)
        case WM_KILLFOCUS: { std::lock_guard l(g_mutex); memset(g_held, 0, sizeof g_held), g_left = g_right = false; return 0; }
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_MOUSEMOVE: {
            std::lock_guard l(g_mutex);
            if (TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, w, 0}; !std::exchange(g_over, true) && !getenv("CACHALOTE_HIDDEN")) TrackMouseEvent(&t);  // (a test's is nowhere)
            if (g_mx != GET_X_LPARAM(b) || g_my != GET_Y_LPARAM(b)) g_moved = GetTickCount64();
            g_mx = GET_X_LPARAM(b), g_my = GET_Y_LPARAM(b);
            if (m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN) SetCapture(w);
            if (m == WM_LBUTTONDOWN || m == WM_LBUTTONUP) g_left = m == WM_LBUTTONDOWN;
            if (m == WM_RBUTTONDOWN || m == WM_RBUTTONUP) g_right = m == WM_RBUTTONDOWN;
            if (!g_left && !g_right && GetCapture() == w) ReleaseCapture();
            return 0;
        }
        case WM_MOUSELEAVE: { std::lock_guard l(g_mutex); return g_over = false, 0; }
        case WM_SETCURSOR: if (LOWORD(b) == HTCLIENT && g_in_game && (g_full || GetTickCount64() - g_moved > 2000)) return SetCursor(nullptr), 1; break;
    }
    return DefWindowProcW(w, m, a, b);
}
LRESULT CALLBACK on_pane(HWND w, UINT m, WPARAM a, LPARAM b) {  // (black until there's a picture, and never again: the system would put it over the game's)
    if (m != WM_ERASEBKGND) return DefWindowProcW(w, m, a, b);
    RECT r;
    if (!g_seen && GetClientRect(w, &r)) FillRect((HDC)a, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
    return 1;
}
unsigned __stdcall window_thread(void *ready) {
    const HINSTANCE us = GetModuleHandleW(nullptr);
    WNDCLASSEXW c{};
    c.cbSize = sizeof c, c.lpfnWndProc = on_message, c.hInstance = us, c.lpszClassName = L"Cachalote", c.hCursor = LoadCursorW(nullptr, (LPCWSTR)IDC_ARROW), c.hIcon = LoadIconW(us, MAKEINTRESOURCEW(1));
    RegisterClassExW(&c);
    WNDCLASSEXW p{};
    p.cbSize = sizeof p, p.style = CS_OWNDC, p.lpfnWndProc = on_pane, p.hInstance = us, p.lpszClassName = L"CachalotePicture";
    RegisterClassExW(&p);
    const char *const hidden = getenv("CACHALOTE_HIDDEN"), *const as = getenv("CACHALOTE_WINDOW");  // (tests; and where the last program had it: desktop::next)
    RECT area = {0, 0, 1280, 720};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    const int h = std::min<int>((area.bottom - area.top) * 3 / 4, (area.right - area.left) * 3 / 4 * 9 / 16);
    RECT r = {0, 0, h * 16 / 9, h};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    int w = r.right - r.left, all = r.bottom - r.top, x = area.left + (area.right - area.left - w) / 2, y = area.top + (area.bottom - area.top - all) / 2, how = 0;
    if (as) sscanf(as, "%d,%d,%d,%d,%d", &x, &y, &w, &all, &how);
    if (hidden) x = -20000, y = 0;
    g_window = CreateWindowExW(hidden ? WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW : 0, c.lpszClassName, k_name, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, w, all, nullptr, nullptr, us, nullptr);
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(g_window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    g_thread = GetCurrentThreadId(), measure();
    ShowWindow(g_window, hidden || how == 3 ? SW_SHOWNOACTIVATE : how == 1 ? SW_SHOWMAXIMIZED : SW_SHOW);
    if (!hidden && how != 3) SetForegroundWindow(g_window);
    if (how == 2) whole_screen(true);
    SetEvent((HANDLE)ready);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) TranslateMessage(&m), DispatchMessageW(&m);
    return 0;
}
void open_window() {
    static std::once_flag once;
    std::call_once(once, [] {
        const HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        CloseHandle((HANDLE)_beginthreadex(nullptr, 0, window_thread, ready, 0, nullptr));
        WaitForSingleObject(ready, INFINITE), CloseHandle(ready);
    });
}
template <class F> void on_window(F f) {  // on its thread, and waits for it
    open_window();
    if (GetCurrentThreadId() == g_thread) return f();
    SendMessageW(g_window, WM_CALL, (WPARAM)(void (*)(void *))[](void *p) { (*(F *)p)(); }, (LPARAM)&f);
}
}  // namespace

void window_where() {  // for the program that comes after this one
    if (!g_window) return;
    WINDOWPLACEMENT p = {sizeof p, 0, 0, {}, {}, {}};
    if (g_full) p = g_before; else GetWindowPlacement(g_window, &p);
    RECT r = p.rcNormalPosition;
    // (that's from the corner of where windows can be, not the screen's)
    MONITORINFO m = {sizeof m, {}, {}, 0};
    GetMonitorInfoW(MonitorFromWindow(g_window, MONITOR_DEFAULTTONEAREST), &m);
    OffsetRect(&r, m.rcWork.left - m.rcMonitor.left, m.rcWork.top - m.rcMonitor.top);
    wchar_t t[96];
    swprintf(t, 96, L"%d,%d,%d,%d,%d", (int)r.left, (int)r.top, (int)(r.right - r.left), (int)(r.bottom - r.top), g_full ? 2 : p.showCmd == SW_SHOWMAXIMIZED ? 1 : 0);
    SetEnvironmentVariableW(L"CACHALOTE_WINDOW", t);
}

// ---- desktop.h
static std::atomic<u32> g_want_w{1920}, g_want_h{1080};
bool appletMainLoop() { return open_window(), !g_closed; }
u32 appletSetMediaPlaybackState(bool on) {  // (it's a thread's: the window's stays)
    return on_window([=] { SetThreadExecutionState(on ? ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED : ES_CONTINUOUS); }), 0;
}
namespace desktop {
bool closing() { return g_closed; }
void title(const std::string &game) { open_window(), SetWindowTextW(g_window, game.empty() ? k_name : (wide(game) + L" - " + k_name).c_str()); }
void in_game(bool on) { std::lock_guard l(g_mutex); g_in_game = on; }
void surface(u32 w, u32 h) { g_want_w = w, g_want_h = h; }
static DEVMODEW mode() {
    DEVMODEW d{};
    d.dmSize = sizeof d, open_window();
    MONITORINFOEXW m{};
    m.cbSize = sizeof m, GetMonitorInfoW(MonitorFromWindow(g_window, MONITOR_DEFAULTTONEAREST), &m), EnumDisplaySettingsW(m.szDevice, ENUM_CURRENT_SETTINGS, &d);
    return d;
}
u32 lines() {
    const DEVMODEW d = mode();
    const u32 h = std::min<u32>(d.dmPelsHeight, d.dmPelsWidth * 9 / 16);
    return h > 1800 ? 2160 : h > 1260 ? 1440 : 1080;
}
bool sixty() { const u32 f = mode().dmDisplayFrequency; return f >= 59 && f <= 60; }
bool key(int k) {
    std::lock_guard l(g_mutex);
    return g_held[k & 255];
}
Mouse mouse() {
    Mouse m{};
    std::lock_guard l(g_mutex);
    RECT r{};
    if (!g_window || !GetClientRect(g_window, &r)) return m;
    const float w = std::max<int>(g_w, 1), h = std::max<int>(g_h, 1), x = (g_mx - (r.right - w) / 2) / w, y = (g_my - (r.bottom - h) / 2) / h;
    m.here = g_over && x >= 0 && x < 1 && y >= 0 && y < 1, m.x = 2 * x - 1, m.y = 1 - 2 * y, m.px = x * 1280, m.py = y * 720, m.left = g_left, m.right = g_right;
    return m;
}
void message(const std::string &text) {
    if (getenv("CACHALOTE_HIDDEN")) return void(fprintf(stderr, "%s\n", text.c_str()));
    on_window([&] { MessageBoxW(g_window, wide(text).c_str(), k_name, MB_OK | MB_ICONWARNING); });
}

namespace {
struct Asked { std::wstring what, text; bool ok; };
INT_PTR CALLBACK on_dialog(HWND d, UINT m, WPARAM a, LPARAM b) {
    Asked *q = (Asked *)GetWindowLongPtrW(d, GWLP_USERDATA);
    if (m == WM_INITDIALOG) {
        q = (Asked *)b, SetWindowLongPtrW(d, GWLP_USERDATA, b);
        const int k = GetDpiForWindow(d);
        const auto px = [k](int v) { return MulDiv(v, k, 96); };
        const HFONT font = CreateFontW(-px(16), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        const auto add = [&](const wchar_t *kind, const wchar_t *text, DWORD style, int x, int y, int w, int h, int id) {
            const HWND c = CreateWindowExW(*kind == L'E' ? WS_EX_CLIENTEDGE : 0, kind, text, WS_CHILD | WS_VISIBLE | style, px(x), px(y), px(w), px(h), d, (HMENU)(INT_PTR)id, nullptr, nullptr);
            return SendMessageW(c, WM_SETFONT, (WPARAM)font, 0), c;
        };
        add(L"STATIC", q->what.c_str(), 0, 16, 14, 448, 44, 10);
        const HWND e = add(L"EDIT", q->text.c_str(), WS_TABSTOP | ES_AUTOHSCROLL, 16, 62, 448, 30, 11);
        SendMessageW(e, EM_LIMITTEXT, 100, 0), SendMessageW(e, EM_SETSEL, 0, -1);
        add(L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, 248, 108, 104, 32, IDOK), add(L"BUTTON", L"Cancel", WS_TABSTOP, 360, 108, 104, 32, IDCANCEL);
        RECT r = {0, 0, px(480), px(156)}, o;
        AdjustWindowRect(&r, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE), GetWindowRect(g_window, &o);
        const int w = r.right - r.left, h = r.bottom - r.top;
        SetWindowPos(d, HWND_TOP, (o.left + o.right - w) / 2, (o.top + o.bottom - h) / 2, w, h, 0), SetFocus(e);
        return FALSE;
    }
    if (m != WM_COMMAND || (LOWORD(a) != IDOK && LOWORD(a) != IDCANCEL)) return FALSE;
    if ((q->ok = LOWORD(a) == IDOK)) {
        wchar_t t[256] = {};
        GetDlgItemTextW(d, 11, t, 256), q->text = t;
    }
    return EndDialog(d, 0), TRUE;
}
}  // namespace
bool ask_text(const std::string &what, std::string &text) {
    Asked q{wide(what), wide(text), false};
    alignas(8) struct { DLGTEMPLATE t; WORD menu, kind, title[16]; } box = {{WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE, 0, 0, 0, 0, 200, 80}, 0, 0, {}};
    on_window([&] { DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &box.t, g_window, on_dialog, (LPARAM)&q); });
    if (q.ok) text = narrow(q.text.c_str());
    return q.ok;
}
}  // namespace desktop

// ---- OpenGL
#define X(name, type) type p_##name;
#include "gl_list.h"
#undef X
namespace {
HMODULE g_library;
HWND g_aside;  // never shown: OpenGL that draws nothing on the window is on it
int g_format;
HGLRC(WINAPI *g_create)(HDC, HGLRC, const int *);
BOOL(WINAPI *g_choose)(HDC, const int *, const FLOAT *, UINT, int *, UINT *);
BOOL(WINAPI *g_interval)(int);
template <class F> void get(F &f, const char *name) {
    if (!g_library) g_library = LoadLibraryW(L"opengl32.dll");
    PROC p = wglGetProcAddress(name);
    if ((INT_PTR)p >= -1 && (INT_PTR)p <= 3) p = GetProcAddress(g_library, name);
    f = (F)(void *)p;
}
bool start() {  // (its own newer functions are only to be had with one of the old kind)
    static const bool good = [] {
        bool good = false;
        on_window([&] {
            const auto one = [] { return CreateWindowExW(0, L"CachalotePicture", L"", WS_POPUP, 0, 0, 8, 8, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr); };
            const HWND first = one();
            g_aside = one();
            PIXELFORMATDESCRIPTOR d{};
            d.nSize = sizeof d, d.nVersion = 1, d.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, d.cColorBits = 32;
            const HDC dc = GetDC(first), to = GetDC(g_aside);
            if (!SetPixelFormat(dc, ChoosePixelFormat(dc, &d), &d)) return;
            const HGLRC old = wglCreateContext(dc);
            if (!old || !wglMakeCurrent(dc, old)) return;
            get(g_create, "wglCreateContextAttribsARB"), get(g_choose, "wglChoosePixelFormatARB"), get(g_interval, "wglSwapIntervalEXT");
            const int want[] = {0x2001, 1, 0x2010, 1, 0x2011, 1, 0x2003, 0x2027, 0x2015, 8, 0x2017, 8, 0x2019, 8, 0x2022, 0, 0};  // a window's, OpenGL's, two buffers, 8 bits a color, no depth
            UINT n = 0;
            if (g_create && g_choose && g_choose(to, want, nullptr, 1, &g_format, &n) && n) DescribePixelFormat(to, g_format, sizeof d, &d), good = SetPixelFormat(to, g_format, &d);
            wglMakeCurrent(nullptr, nullptr), wglDeleteContext(old), DestroyWindow(first);
        });
        return good;
    }();
    return good;
}
// The picture that stands for the window's: whoever draws on frame buffer 0 draws on it
GLuint g_fbo, g_tex, g_draw, g_read;
u32 g_tw, g_th;
void ready() {
    const u32 w = g_want_w, h = g_want_h;
    if (g_fbo && w == g_tw && h == g_th) return;
    GLint was = 0, texture = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture), glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &was);
    if (!g_fbo) glGenFramebuffers(1, &g_fbo);
    if (g_tex) glDeleteTextures(1, &g_tex);
    glGenTextures(1, &g_tex), glBindTexture(GL_TEXTURE_2D, g_tex), glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    p_glBindFramebuffer(GL_READ_FRAMEBUFFER, g_fbo), glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_tex, 0), p_glBindFramebuffer(GL_READ_FRAMEBUFFER, was);
    glBindTexture(GL_TEXTURE_2D, texture), g_tw = w, g_th = h;
}
PFNGLBINDFRAMEBUFFERPROC g_bind;
void APIENTRY bind(GLenum target, GLuint fb) {
    if (!fb) ready(), fb = g_fbo;
    if (target != GL_READ_FRAMEBUFFER) g_draw = fb;
    if (target != GL_DRAW_FRAMEBUFFER) g_read = fb;
    g_bind(target, fb);
}
}  // namespace
int gladLoadGL() {
    bool all = true;
#define X(name, type) if (get(p_##name, #name); !p_##name) all = false, LOG("[gl] there's no %s\n", #name);
#include "gl_list.h"
#undef X
    if (!all) return 0;
    g_bind = p_glBindFramebuffer, p_glBindFramebuffer = bind, g_fbo = g_tex = 0;
    return bind(GL_FRAMEBUFFER, 0), 1;
}
EGLDisplay eglGetDisplay(int) { return start() ? (EGLDisplay)1 : EGL_NO_DISPLAY; }
EGLBoolean eglInitialize(EGLDisplay, EGLint *, EGLint *) { return start(); }
EGLBoolean eglTerminate(EGLDisplay) { return 1; }
EGLBoolean eglChooseConfig(EGLDisplay, const EGLint *, EGLConfig *c, EGLint, EGLint *n) { return *c = (EGLConfig)1, *n = 1, 1; }
EGLContext eglCreateContext(EGLDisplay, EGLConfig, EGLContext, const EGLint *) {
    for (const int minor : {6, 5, 3}) {
        const int want[] = {0x2091, 4, 0x2092, minor, 0x9126, 1, 0};  // (a core one)
        if (const HGLRC c = g_create(GetDC(g_aside), nullptr, want)) return c;
    }
    return LOG("[gl] no OpenGL 4.3: %lu\n", GetLastError()), nullptr;
}
struct desktop::Beside { HWND window; HDC dc; HGLRC context; };
desktop::Beside *desktop::beside() {
    const HGLRC with = wglGetCurrentContext();
    if (!with) return nullptr;
    HWND w = nullptr;
    on_window([&] { w = CreateWindowExW(0, L"CachalotePicture", L"", WS_POPUP, 0, 0, 8, 8, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr); });
    const HDC dc = GetDC(w);
    PIXELFORMATDESCRIPTOR d{};
    DescribePixelFormat(dc, g_format, sizeof d, &d);
    GLint major = 0, minor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major), glGetIntegerv(GL_MINOR_VERSION, &minor);
    const int want[] = {0x2091, major, 0x2092, minor, 0x9126, 1, 0};
    if (const HGLRC c = SetPixelFormat(dc, g_format, &d) ? g_create(dc, with, want) : nullptr) return new Beside{w, dc, c};
    return LOG("[gl] none for another thread: %lu\n", GetLastError()), on_window([=] { DestroyWindow(w); }), nullptr;
}
void desktop::use(Beside *b) { wglMakeCurrent(b->dc, b->context); }
void desktop::leave(Beside *b) { wglMakeCurrent(nullptr, nullptr), wglDeleteContext(b->context), on_window([=] { DestroyWindow(b->window); }), delete b; }
EGLBoolean eglDestroyContext(EGLDisplay, EGLContext c) { return wglDeleteContext((HGLRC)c); }
EGLSurface eglCreateWindowSurface(EGLDisplay, EGLConfig, NWindow *, const EGLint *) {
    on_window([] {
        RECT r;
        GetClientRect(g_window, &r);
        g_pane = CreateWindowExW(WS_EX_NOPARENTNOTIFY, L"CachalotePicture", L"", WS_CHILD | WS_DISABLED | WS_VISIBLE, 0, 0, r.right, r.bottom, g_window, nullptr, GetModuleHandleW(nullptr), nullptr);  // (disabled: the mouse is the parent's)
        PIXELFORMATDESCRIPTOR d{};
        g_dc = GetDC(g_pane), DescribePixelFormat(g_dc, g_format, sizeof d, &d), SetPixelFormat(g_dc, g_format, &d);
    });
    return g_pane;
}
EGLBoolean eglDestroySurface(EGLDisplay, EGLSurface s) { return on_window([=] { DestroyWindow((HWND)s), g_pane = nullptr; }), 1; }
EGLBoolean eglMakeCurrent(EGLDisplay, EGLSurface s, EGLSurface, EGLContext c) { return c ? wglMakeCurrent(s ? g_dc : GetDC(g_aside), (HGLRC)c) : wglMakeCurrent(nullptr, nullptr); }
EGLBoolean eglSwapInterval(EGLDisplay, EGLint n) { return g_interval ? g_interval(n && desktop::mode().dmDisplayFrequency >= 59 && !getenv("CACHALOTE_HIDDEN")) : 0; }  // (a slower screen's would hold the program back)
// (tests: CACHALOTE_SHOTS=N,FILE keeps each Nth picture, as FILE-0001.bmp; and all while there's a FILE-on, over one another, as FILE-now.bmp)
static void keep() {
    static const char *const how = getenv("CACHALOTE_SHOTS"), *const file = how ? strchr(how, ',') : nullptr;
    static u32 n;
    static const std::string on = file ? file + 1 + std::string("-on") : "";
    const bool now = file && GetFileAttributesA(on.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (!file || (++n % std::max(atoi(how), 1) && !now)) return;
    const u32 w = g_tw, h = g_th, size = w * h * 3;
    std::vector<u8> px(size);
    glPixelStorei(GL_PACK_ALIGNMENT, 1), g_bind(GL_READ_FRAMEBUFFER, g_fbo), glReadPixels(0, 0, w, h, GL_BGR, GL_UNSIGNED_BYTE, px.data()), g_bind(GL_READ_FRAMEBUFFER, g_read);
    BITMAPFILEHEADER f{};
    BITMAPINFOHEADER i{};
    f.bfType = 0x4D42, f.bfOffBits = sizeof f + sizeof i, f.bfSize = f.bfOffBits + size, i.biSize = sizeof i, i.biWidth = w, i.biHeight = h, i.biPlanes = 1, i.biBitCount = 24;
    char name[512];
    if (snprintf(name, sizeof name, "%s-%04u.bmp", file + 1, n); now) snprintf(name, sizeof name, "%s-now.bmp", file + 1);
    if (FILE *t = fopen(name, "wb")) fwrite(&f, sizeof f, 1, t), fwrite(&i, sizeof i, 1, t), fwrite(px.data(), 1, size, t), fclose(t);
}
EGLBoolean eglSwapBuffers(EGLDisplay, EGLSurface s) {
    keep();
    RECT r;
    GetClientRect((HWND)s, &r);
    const int w = g_w, h = g_h, x = (r.right - w) / 2, y = (r.bottom - h) / 2;
    const GLuint draw = g_draw, read = g_read;
    const GLboolean cut = glIsEnabled(GL_SCISSOR_TEST);
    if (cut) glDisable(GL_SCISSOR_TEST);
    g_bind(GL_READ_FRAMEBUFFER, g_fbo), g_bind(GL_DRAW_FRAMEBUFFER, 0);
    if (x || y) {
        GLfloat was[4];
        GLboolean mask[4];
        glGetFloatv(GL_COLOR_CLEAR_VALUE, was), glGetBooleanv(GL_COLOR_WRITEMASK, mask);
        glClearColor(0, 0, 0, 1), glColorMask(1, 1, 1, 1), glClear(GL_COLOR_BUFFER_BIT);
        glClearColor(was[0], was[1], was[2], was[3]), glColorMask(mask[0], mask[1], mask[2], mask[3]);
    }
    glBlitFramebuffer(0, 0, g_tw, g_th, x, y, x + w, y + h, GL_COLOR_BUFFER_BIT, w == (int)g_tw && h == (int)g_th ? GL_NEAREST : GL_LINEAR);
    const BOOL good = SwapBuffers(g_dc);
    g_seen = true;
    g_bind(GL_READ_FRAMEBUFFER, read), g_bind(GL_DRAW_FRAMEBUFFER, draw);
    if (cut) glEnable(GL_SCISSOR_TEST);
    return good;
}
