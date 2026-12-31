// The PC's runner's pictures: OpenGL without a window, and PNG files.
#pragma once
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <zlib.h>

#include "paint.h"
#include "paint_gl.h"

static bool start_gl() {
    setenv("LIBGL_ALWAYS_SOFTWARE", "1", 0);
    const auto get = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    const EGLDisplay d = get ? get(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr) : EGL_NO_DISPLAY;
    if (!eglInitialize(d, nullptr, nullptr)) return false;
    eglBindAPI(EGL_OPENGL_API);
    const EGLint version[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    const EGLContext x = eglCreateContext(d, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, version);
    return x && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, x);
}
static void png(const std::string &path, const u8 *p, u32 w, u32 h, u32 each) {  // each: 3 or 4 bytes
    std::vector<u8> raw;
    for (u32 y = 0; y < h; y++) raw.push_back(0), raw.insert(raw.end(), p + (size_t)y * w * each, p + (size_t)(y + 1) * w * each);
    uLongf n = compressBound(raw.size());
    std::vector<u8> z(n);
    compress2(z.data(), &n, raw.data(), raw.size(), 1);
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) return perror(path.c_str());
    const auto word = [](u8 *b, u32 v) { b[0] = v >> 24, b[1] = v >> 16, b[2] = v >> 8, b[3] = v; };
    const auto chunk = [&](const char *kind, const u8 *d, u32 len) {
        u8 b[4];
        word(b, len), fwrite(b, 1, 4, f), fwrite(kind, 1, 4, f), len && fwrite(d, 1, len, f);
        const u32 c = crc32(0, (const u8 *)kind, 4);
        word(b, len ? crc32(c, d, len) : c), fwrite(b, 1, 4, f);
    };
    u8 head[13] = {0, 0, 0, 0, 0, 0, 0, 0, 8, (u8)(each == 4 ? 6 : 2)};
    word(head, w), word(head + 4, h);
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f), chunk("IHDR", head, 13), chunk("IDAT", z.data(), n), chunk("IEND", nullptr, 0), fclose(f);
}
struct Shots {
    std::string folder;
    u32 every = 60;
    Shots(std::map<std::string, std::string> &o) { if (o.count("shots")) folder = o["shots"]; if (o.count("every")) every = std::max(1, atoi(o["every"].c_str())); if (const char *f = getenv("TELL")) g_tell = fopen(f, "w"); }  // (TELL=FILE: each drawing, from the first)
    void field(u32 k) {
        if (!folder.empty() && !((k + 1) % every)) take(std::to_string(k + 1));
    }
    void look(u32 n) {  // the first time, to begin
        const std::string d = folder + "/look" + std::to_string(n);
        if (!g_tell) { mkdir(d.c_str(), 0777), g_tell = fopen((d + "/drawings.txt").c_str(), "w"); return; }
        fclose(g_tell), g_tell = nullptr;
        for (const Drawn &x : drawn_now()) for (u32 k = 0; k < x.depth && k < 8; k++) {
            std::vector<u8> p;
            u32 w, h;
            char name[64];
            snprintf(name, sizeof name, "/%08x_%ux%u_%03x_%u.png", x.image, x.width, x.height, x.format, k);
            if (gl_picture(x.host, k, p, w, h)) {
                for (size_t j = 0; j < p.size() / 4; j++) memcpy(&p[3 * j], &p[4 * j], 3);
                png(d + name, p.data(), w, h, 3);
            }
        }
    }
    void take(const std::string &name) {
        extern u32 g_draws, g_programs_made;
        std::vector<u8> p;
        u32 w, h;
        for (u32 which = 0; which < 2; which++) if (gl_screen(which, p, w, h)) png(folder + (which ? "/pad" : "/tv") + name + ".png", p.data(), w, h, 3);
        LOG("[shots] %s: %u drawings so far, %u programs\n", name.c_str(), g_draws, g_programs_made);
    }
};
