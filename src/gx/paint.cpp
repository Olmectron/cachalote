// The half of the renderer that tells OpenGL (3.3, and mapped buffers where there's 4.4). The console's frame buffer is a texture whose
// first row is the picture's first line, and so are all copies of it: a texture's coordinates mean the same for both.
#define GL_GLEXT_PROTOTYPES
#include "../input/link.h"
#include "paint.h"

#ifdef __SWITCH__
#include <EGL/egl.h>
#include <glad/glad.h>
// (this list of OpenGL's functions ends at 4.3)
#ifndef GL_MAP_PERSISTENT_BIT
#define GL_MAP_PERSISTENT_BIT 0x0040
#define GL_MAP_COHERENT_BIT 0x0080
static void glBufferStorage(GLenum kind, GLsizeiptr size, const void *p, GLbitfield how) {
    static const auto f = (void (*)(GLenum, GLsizeiptr, const void *, GLbitfield))eglGetProcAddress("glBufferStorage");
    f(kind, size, p, how);
}
#endif
#else
#include <GL/glcorearb.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <unordered_map>

#ifdef DESKTOP
#include <condition_variable>
#include <mutex>
#include <thread>
#include <unordered_set>

#include "../../desktop/desktop.h"
#endif

namespace {
GLuint make(GLenum kind, const std::string &text) {
    const GLuint s = glCreateShader(kind);
    if (static const char *const to = getenv("TEXTS"); to) {  // (each text in a file, for tests/dktexts.sh)
        static u32 n = 0;
        if (FILE *f = fopen((std::string(to) + "/" + std::to_string(n++) + (kind == GL_VERTEX_SHADER ? ".vert" : ".frag")).c_str(), "wb")) fwrite(text.data(), 1, text.size(), f), fclose(f);
    }
    const char *parts[2] = {"#version 330 core\n#define BLOCK layout(std140)\n#define WAY(n)\n#define EVEN\n#define MAPS\n#extension GL_ARB_gpu_shader5 : enable\n#ifdef GL_ARB_gpu_shader5\n#define EXACT precise\n#else\n#define EXACT\n#endif\n", text.c_str()};
    glShaderSource(s, 2, parts, nullptr), glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char why[600] = "";
        glGetShaderInfoLog(s, sizeof why, nullptr, why);
        LOG("[gl] a shader doesn't compile: %s\n%s\n", why, text.c_str());
    }
    return s;
}
GLuint link(const std::string &v, const std::string &f) {
    const GLuint p = glCreateProgram(), a = make(GL_VERTEX_SHADER, v), b = make(GL_FRAGMENT_SHADER, f);
    glAttachShader(p, a), glAttachShader(p, b), glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char why[600] = "";
        glGetProgramInfoLog(p, sizeof why, nullptr, why);
        LOG("[gl] a program doesn't link: %s\n", why);
    }
    glDeleteShader(a), glDeleteShader(b);
    return p;
}

GLuint link(const ShaderKey &k) {
    const GLuint p = link(vertex_shader(k), fragment_shader(k));
    glUseProgram(p);
    glUniformBlockBinding(p, glGetUniformBlockIndex(p, "U"), 0);
    for (u32 t = 0; t < 8; t++) {
        char name[8];
        snprintf(name, sizeof name, "map[%u]", t);
        glUniform1i(glGetUniformLocation(p, name), t);
    }
    return p;
}

// Programs made on other threads, where the system gives them an OpenGL that shares with the painter's: some take a driver a fiftieth of a second, and a
// scene begins with thirty that are new. Elsewhere the painter makes each when it's needed
struct Makers {
#ifdef DESKTOP
    struct Made { ShaderKey key; GLuint id; };
    void start() {
        const u32 most = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 6u);
        for (u32 k = 0; k < most; k++) if (desktop::Beside *const b = desktop::beside()) helpers.emplace_back([this, b] { run(b); });
        LOG("[gl] %zu threads make programs\n", helpers.size());
    }
    bool any() const { return !helpers.empty(); }
    void post(const ShaderKey &k, bool soon) {
        std::unique_lock l(mutex);
        if (!asked.insert(k).second) {  // (from other times, and now it's needed)
            const auto it = soon ? std::find(todo.begin(), todo.end(), k) : todo.end();
            if (it == todo.end()) return;
            todo.erase(it);
        }
        if (soon) todo.push_front(k);
        else todo.push_back(k);
        wake.notify_one();
    }
    // Those that are done, for the painter to have. all: once each of these is
    template <class F> void take(const std::vector<ShaderKey> *all, F give) {
        std::unique_lock l(mutex);
        if (all) ended.wait(l, [&] { return std::none_of(all->begin(), all->end(), [&](const ShaderKey &k) { return asked.contains(k); }); });
        for (const Made &m : made) give(m.key, m.id);
        made.clear();
    }
    ~Makers() {
        { std::unique_lock l(mutex); over = true, wake.notify_all(); }
        for (std::thread &t : helpers) t.join();
    }

private:
    std::vector<std::thread> helpers;
    std::mutex mutex;
    std::condition_variable wake, ended;
    std::deque<ShaderKey> todo;
    std::unordered_set<ShaderKey, ShaderKeyHash> asked;  // and not made yet
    std::vector<Made> made;
    bool over = false;
    void run(desktop::Beside *b) {
        desktop::use(b);
        // Each draws a triangle of no size: some drivers don't make what the graphics chip runs before
        GLuint vao = 0, uniforms = 0;
        const std::vector<u8> none(sizeof(Uniforms));
        glGenVertexArrays(1, &vao), glBindVertexArray(vao), glGenBuffers(1, &uniforms), glBindBuffer(GL_UNIFORM_BUFFER, uniforms);
        glBufferData(GL_UNIFORM_BUFFER, none.size(), none.data(), GL_STATIC_DRAW), glBindBufferBase(GL_UNIFORM_BUFFER, 0, uniforms);
        std::unique_lock l(mutex);
        while (wake.wait(l, [&] { return over || !todo.empty(); }), !over) {
            const ShaderKey k = todo.front();
            todo.pop_front(), l.unlock();
            const GLuint p = link(k);
            glDrawArrays(GL_TRIANGLES, 0, 3), glUseProgram(0), glFinish();  // (once it's finished here, it's there for the others)
            l.lock(), made.push_back({k, p}), asked.erase(k), ended.notify_all();
        }
        l.unlock(), desktop::leave(b);
    }
#else
    void start() {}
    bool any() const { return false; }
    void post(const ShaderKey &, bool) {}
    template <class F> void take(const std::vector<ShaderKey> *, F) {}
#endif
};

struct Target {
    GLuint tex = 0, fbo = 0;
    u32 w = 0, h = 0, quarters = 4;  // (quarters: the size it was drawn at)
};
Target new_target(u32 w, u32 h) {
    Target t{0, 0, w, h};
    glGenTextures(1, &t.tex), glBindTexture(GL_TEXTURE_2D, t.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glGenFramebuffers(1, &t.fbo), glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
    return t;
}
void drop(Target &t) { glDeleteFramebuffers(1, &t.fbo), glDeleteTextures(1, &t.tex), t = {}; }

const char *k_full_v = "out vec2 uv;\nvoid main() { uv = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0; gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0); }\n";

// Memory the graphics chip reads while more of it is written further on: a ring in three parts, each waited for before it's used again.
// Where OpenGL can't keep a buffer mapped the driver gets new memory each time around.
struct Stream {
    static constexpr u32 PARTS = 3;
    GLenum kind = 0;
    GLuint id = 0;
    u8 *map = nullptr;
    u32 part = 0, size = 0, at = 0;  // a part's size
    GLsync busy[PARTS]{};
    void start(GLenum k, u32 bytes) {
        kind = k, size = bytes;
        glGenBuffers(1, &id), glBindBuffer(kind, id);
        GLint major = 0, minor = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &major), glGetIntegerv(GL_MINOR_VERSION, &minor);
        bool kept = major * 10 + minor >= 44;  // (the Switch 1's OpenGL says 4.3 and has it apart)
        GLint n = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &n);
        for (GLint k = 0; k < n && !kept; k++) if (const char *e = (const char *)glGetStringi(GL_EXTENSIONS, k)) kept = !strcmp(e, "GL_ARB_buffer_storage");
        if (kept) {
            constexpr GLbitfield how = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
            glBufferStorage(kind, (GLsizeiptr)size * PARTS, nullptr, how);
            map = (u8 *)glMapBufferRange(kind, 0, (GLsizeiptr)size * PARTS, how);
        }
        LOG("[gl] buffer %x: %s\n", kind, map ? "mapped" : "not mapped, sent piece by piece");
        if (!map) glBufferData(kind, (GLsizeiptr)size * PARTS, nullptr, GL_STREAM_DRAW);
    }
    u32 put(const void *p, u32 n, u32 align) {  // where it is: a multiple of `align` (any number)
        u32 to = (at + align - 1) / align * align;
        if (to + n > (part + 1) * size) {
            if (map) {
                if (busy[part]) glDeleteSync(busy[part]);
                busy[part] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
            }
            part = (part + 1) % PARTS, to = (part * size + align - 1) / align * align;
            if (map && busy[part]) glClientWaitSync(busy[part], GL_SYNC_FLUSH_COMMANDS_BIT, 1000000000), glDeleteSync(busy[part]), busy[part] = nullptr;
            if (!map && !part) glBindBuffer(kind, id), glBufferData(kind, (GLsizeiptr)size * PARTS, nullptr, GL_STREAM_DRAW);
        }
        if (map) memcpy(map + to, p, n);
        else glBindBuffer(kind, id), glBufferSubData(kind, to, n, p);
        at = to + n;
        return to;
    }
};

struct GlPainter final : Painter {
    const std::function<void()> picture;
    Target efb;
    Stream ubo, vbo, ibo;
    GLint ubo_align = 256;
    GLuint efb_depth = 0, empty_vao = 0, black = 0, copy_program = 0, show_program = 0, show_copy = 0, mean_copy = 0, yuv_program = 0, over_program = 0, tile_program = 0, yuv_tex = 0;
    GLint copy_rect = 0, copy_mode = 0;
    struct Program { GLuint id; };
    std::unordered_map<ShaderKey, Program, ShaderKeyHash> made;
    GLuint program[2]{};  // the first pass's and the alpha's, for the registers as they are
    // What OpenGL has been told, not to say it again; ~0: not known
    enum { S_SCISSOR, S_CULL, S_DEPTH, S_RANGE, S_BLEND, S_MASK, S_PROGRAM, S_VAO, S_THICK, S_NEAR, STATES };
    u64 told[STATES];
    bool drawing = false;  // the frame buffer and what goes with it are set
    template <class F> void tell_once(u32 what, u64 v, F f) { if (told[what] != v) told[what] = v, f(); }
    std::unordered_map<u32, GLuint> vaos;
    std::vector<GLuint> textures;           // by number
    std::unordered_map<u32, Target> copies;  // by address
    GLuint samplers[8]{};
    GLfloat most_slant = 0;                  // samples of what's seen at one that this OpenGL can take, 0: it can't
    u32 sampler_regs[8][4];

    explicit GlPainter(u32 quarters, const std::function<void()> &f) : picture(f) {
        size.start(quarters), hold(quarters);
        glClearColor(0, 0, 0, 1), glClearDepth(1), glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glGenVertexArrays(1, &empty_vao), glBindVertexArray(empty_vao);
        ubo.start(GL_UNIFORM_BUFFER, 6 << 20), vbo.start(GL_ARRAY_BUFFER, 12 << 20), ibo.start(GL_ELEMENT_ARRAY_BUFFER, 2 << 20);
        glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &ubo_align);
        memset(sampler_regs, 0xFF, sizeof sampler_regs), forget();
        glGenSamplers(8, samplers);
        glGetFloatv(0x84FF, &most_slant);
        if (glGetError()) most_slant = 0;
        const u32 none = 0;
        glGenTextures(1, &black), glBindTexture(GL_TEXTURE_2D, black);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &none);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        copy_program = link(k_full_v, std::string("uniform sampler2D map; uniform vec4 rect; uniform int mode; in vec2 uv; out vec4 frag;\n") + k_copy_text);
        copy_rect = glGetUniformLocation(copy_program, "rect"), copy_mode = glGetUniformLocation(copy_program, "mode");
        show_program = link(k_full_v, std::string("uniform sampler2D map; in vec2 uv; out vec4 frag;\n") + k_show_text);
        make_shown();
        over_program = link(k_full_v, std::string("uniform sampler2D map; in vec2 uv; out vec4 frag;\n") + k_over_text);
        tile_program = link(k_full_v, std::string("uniform sampler2D map; in vec2 uv; out vec4 frag;\n") + k_tile_text);
        yuv_program = link(k_full_v, std::string("uniform sampler2D map; in vec2 uv; out vec4 frag;\n") + k_yuv_text);
        glGenTextures(1, &yuv_tex);
        makers.start();
    }

    void hold(u32 quarters) {  // a frame buffer of that size
        if (efb.tex) drop(efb), glDeleteTextures(1, &efb_depth);
        efb = new_target(EFB_W * quarters / 4, EFB_H * quarters / 4);
        glGenTextures(1, &efb_depth), glBindTexture(GL_TEXTURE_2D, efb_depth);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, efb.w, efb.h, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST), glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, efb_depth, 0);
    }
    void forget() {  // (something else was drawn)
        for (u64 &x : told) x = ~0ull;
        drawing = false;
    }

    // ---- textures
    void sampler(u32 t, u32 m0, u32 m1, bool mips, u32 slant) {
        static const GLenum wraps[4] = {GL_CLAMP_TO_EDGE, GL_REPEAT, GL_MIRRORED_REPEAT, GL_CLAMP_TO_EDGE};
        const GLuint s = samplers[t];
        const u32 mip = mips ? m0 >> 5 & 3 : 0, linear = m0 >> 7 & 1;
        u32 (&had)[4] = sampler_regs[t];
        glBindSampler(t, s);
        if (had[0] == m0 && had[1] == m1 && had[2] == mips && had[3] == slant) return;
        had[0] = m0, had[1] = m1, had[2] = mips, had[3] = slant;
        if (most_slant) glSamplerParameterf(s, 0x84FE, std::clamp<float>(slant, 1, most_slant));  // GL_TEXTURE_MAX_ANISOTROPY
        glSamplerParameteri(s, GL_TEXTURE_WRAP_S, wraps[m0 & 3]), glSamplerParameteri(s, GL_TEXTURE_WRAP_T, wraps[m0 >> 2 & 3]);
        glSamplerParameteri(s, GL_TEXTURE_MAG_FILTER, m0 >> 4 & 1 ? GL_LINEAR : GL_NEAREST);
        glSamplerParameteri(s, GL_TEXTURE_MIN_FILTER, mip == 0 ? (linear ? GL_LINEAR : GL_NEAREST) : mip == 1 ? (linear ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST)
                                                                                                : (linear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR));
        glSamplerParameterf(s, GL_TEXTURE_LOD_BIAS, (s8)(m0 >> 9 & 255) / 32.0f);
        glSamplerParameterf(s, GL_TEXTURE_MIN_LOD, (m1 & 255) / 16.0f), glSamplerParameterf(s, GL_TEXTURE_MAX_LOD, (m1 >> 8 & 255) / 16.0f);
    }
    void copy_part(const Target &to, u32 w, u32 h, const float (&rect)[4], s32 mode, u32 x = 0, u32 y = 0) {
        glDisable(GL_SCISSOR_TEST), glDisable(GL_BLEND), glDisable(GL_DEPTH_TEST), glDisable(GL_CULL_FACE), glDisable(GL_COLOR_LOGIC_OP), glColorMask(true, true, true, true);
        glBindFramebuffer(GL_FRAMEBUFFER, to.fbo), glViewport(x, y, w, h);
        glUseProgram(copy_program), glBindVertexArray(empty_vao);
        glUniform4fv(copy_rect, 1, rect), glUniform1i(copy_mode, mode);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    GLuint inlay_fbo = 0;
    void inlay(const Inlay &p) {
        const auto from = copies.find(p.from);
        if (p.id >= textures.size() || !textures[p.id] || from == copies.end() || !from->second.tex) return;
        if (!inlay_fbo) glGenFramebuffers(1, &inlay_fbo);
        forget(), glActiveTexture(GL_TEXTURE0), glBindSampler(0, 0), glBindTexture(GL_TEXTURE_2D, from->second.tex);
        for (GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, f, GL_LINEAR);
        glBindFramebuffer(GL_FRAMEBUFFER, inlay_fbo), glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[p.id], 0);
        copy_part({0, inlay_fbo}, p.w, p.h, {0, 0, p.across, p.down}, 6, p.x, p.y);
    }
    void resize(Target &t, u32 w, u32 h) {  // the texture a copy is in: what's new of it goes on as its last line and column
        const Part p{t.quarters};
        const u32 tw = std::max(1u, p.at(w)), th = std::max(1u, p.at(h));
        if (!t.tex || (t.w == tw && t.h == th)) return;
        GLint tex = 0, samp = 0;  // (what a draw may have already)
        forget(), glActiveTexture(GL_TEXTURE0), glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex), glGetIntegerv(GL_SAMPLER_BINDING, &samp);
        Target n = new_target(tw, th);
        n.quarters = t.quarters;
        glBindTexture(GL_TEXTURE_2D, t.tex), glBindSampler(0, 0);
        for (GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, f, GL_NEAREST);
        for (GLenum f : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, f, GL_CLAMP_TO_EDGE);
        copy_part(n, tw, th, {0, 0, (float)tw / t.w, (float)th / t.h}, 6);
        glBindTexture(GL_TEXTURE_2D, (GLuint)tex == t.tex ? n.tex : tex), glBindSampler(0, samp), drop(t), t = n;
    }
    void bind(const Bind &b) {
        if (b.copy && b.w) resize(copies[b.id], b.w, b.h);
        glActiveTexture(GL_TEXTURE0 + b.unit), glBindTexture(GL_TEXTURE_2D, b.copy ? copies[b.id].tex : b.id ? textures[b.id] : black);
        const u32 more = !b.copy && b.id < larger.size() ? larger[b.id] : 0;  // (a larger one has more levels, down to the same size)
        sampler(b.unit, b.mode0, more ? b.mode1 | 0xFF00 : b.mode1, more ? more > 1 : b.mips, slant_of(b, slanted));
    }
    std::vector<u8> larger;  // the levels of those that came from a pack, 0 for the others
    void replace(const Replaced &r) {
        using Image = Textures::Image;
        const Image &i = *r.image;
        if (textures.size() <= r.id) textures.resize(r.id + 64);
        if (larger.size() <= r.id) larger.resize(r.id + 64);
        GLuint &x = textures[r.id];
        if (!x) glGenTextures(1, &x);
        glActiveTexture(GL_TEXTURE15), glBindTexture(GL_TEXTURE_2D, x), larger[r.id] = i.at.size();
        static constexpr GLenum formats[] = {GL_RGBA8, 0x83F1, 0x83F2, 0x83F3, 0x8E8C};  // (S3TC's, and BPTC's)
        for (u32 l = 0; l < i.at.size(); l++) {
            const u32 w = std::max(1u, i.w >> l), h = std::max(1u, i.h >> l);
            if (i.kind == Image::RGBA) glTexImage2D(GL_TEXTURE_2D, l, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, &i.bytes[i.at[l]]);
            else glCompressedTexImage2D(GL_TEXTURE_2D, l, formats[i.kind], w, h, 0, Image::size_of(i.kind, w, h), &i.bytes[i.at[l]]);
        }
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, i.at.size() - 1);
    }
    void upload(const Packet &p, const Upload &u) {
        if (u.id < larger.size()) larger[u.id] = 0;
        if (textures.size() <= u.id) textures.resize(u.id + 64);
        GLuint &x = textures[u.id];
        if (!x) glGenTextures(1, &x);
        glActiveTexture(GL_TEXTURE15), glBindTexture(GL_TEXTURE_2D, x);  // (not one of the eight the draws use: they stay as they were left)
        std::vector<u8> out(4 * u.width * (u.rows ? u.rows : u.height));
        const u8 *from = p.raw.data() + u.raw;
        if (u.rows) return decode_texture(out.data(), from, u.width, u.rows, u.format, p.raw.data() + u.tlut, u.tlut_format), glTexSubImage2D(GL_TEXTURE_2D, 0, 0, u.y, u.width, u.rows, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
        for (u32 l = 0; l < u.levels; l++) {
            const u32 w = std::max(1u, u.width >> l), h = std::max(1u, u.height >> l);
            decode_texture(out.data(), from, w, h, u.format, p.raw.data() + u.tlut, u.tlut_format);
            glTexImage2D(GL_TEXTURE_2D, l, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
            from += texture_bytes(u.format, w, h);
        }
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, u.levels - 1);
    }

    // ---- drawing
    void bind_layout(const Layout &l) {
        GLuint &v = vaos[l.mask];
        const bool fresh = !v;
        if (fresh) glGenVertexArrays(1, &v);
        glBindVertexArray(v);
        if (!fresh) return;
        glBindBuffer(GL_ARRAY_BUFFER, vbo.id), glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo.id);
        auto at = [&](u32 bit) { return (const void *)(size_t)l.at[bit]; };
        auto floats = [&](u32 loc, u32 n, const void *p) { glEnableVertexAttribArray(loc), glVertexAttribPointer(loc, n, GL_FLOAT, GL_FALSE, l.size, p); };
        floats(0, 3, at(0));
        if (l.mask & V_MTX) for (u32 k = 0; k < 3; k++) glEnableVertexAttribArray(1 + k), glVertexAttribIPointer(1 + k, 4, GL_UNSIGNED_BYTE, l.size, (const void *)(size_t)(l.at[1] + 4 * k));
        if (l.mask & V_NRM) floats(4, 3, at(2));
        if (l.mask & V_NBT) floats(5, 3, at(3)), floats(6, 3, (const void *)(size_t)(l.at[3] + 12));
        for (u32 c = 0; c < 2; c++) if (l.mask & V_COL0 << c) glEnableVertexAttribArray(7 + c), glVertexAttribPointer(7 + c, 4, GL_UNSIGNED_BYTE, GL_TRUE, l.size, at(4 + c));
        for (u32 t = 0; t < 8; t++) if (l.mask & V_TEX0 << t) floats(9 + t, 2, at(6 + t));
    }
    void use(bool alpha_pass) {
        const GLuint now = program[alpha_pass];
        tell_once(S_PROGRAM, now, [&] { glUseProgram(now); });
    }
    GLuint program_for(const ShaderKey &k) {  // 0: it's being made
        if (makers.any()) {
            const auto it = made.find(k);
            return it == made.end() ? 0 : it->second.id;
        }
        note(k);
        return make_program(k);
    }
    FILE *keys = nullptr;
    std::unordered_set<ShaderKey, ShaderKeyHash> noted;
    void note(const ShaderKey &k) {  // for other times
        if (keys && !made.contains(k) && noted.insert(k).second) fwrite(&k.n, 4, 1, keys), fwrite(k.v, 4, k.n, keys), fflush(keys);
    }
    Makers makers;
    Passing passing;
    ShaderKey want[2];  // the last draw's
    bool first = true;
    void prepare(const Packet &p) {  // the programs that are new in it: made before it's painted, or some pictures later if it isn't to wait
        if (!makers.any()) return;
        const bool waits = !passing.can_wait(p) || patient || std::exchange(first, false);
        bool some = false;
        const auto have = [&](const ShaderKey &k, GLuint id) { made[k] = {id}, programs++; };
        makers.take(nullptr, have);
        for (const ShaderKey &k : p.keys) if (!made.contains(k)) note(k), makers.post(k, true), some = true;
        if (some && waits) makers.take(&p.keys, have);
        for (u32 k = 0; k < 2; k++) if (!program[k] && want[k].n) program[k] = program_for(want[k]);
    }
    void remember(const std::string &path) {
        const std::vector<ShaderKey> known = read_keys(path, keys);
        if (!keys) return;
        if (makers.any()) {
            for (const ShaderKey &k : known) if (noted.insert(k); !made.contains(k)) makers.post(k, false);
            return LOG("[gl] %zu programs from other times\n", known.size());
        }
        const u64 t0 = ticks_now();
        // Each is made to draw a triangle of no size: only then does the driver make what the graphics chip runs
        glBindFramebuffer(GL_FRAMEBUFFER, efb.fbo), glViewport(0, 0, efb.w, efb.h);
        Uniforms none{};
        glBindBufferRange(GL_UNIFORM_BUFFER, 0, ubo.id, ubo.put(&none, sizeof none, ubo_align), sizeof none);
        const u8 zeros[512]{};
        for (u32 t = 0; t < 8; t++) glActiveTexture(GL_TEXTURE0 + t), glBindTexture(GL_TEXTURE_2D, black);
        for (const ShaderKey &k : known) {
            const Layout l = layout_of(k.v[0]);
            glUseProgram(make_program(k)), bind_layout(l);
            const u32 base = vbo.put(zeros, l.size, l.size) / l.size;
            glDrawElementsBaseVertex(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, (const void *)(size_t)ibo.put(zeros, 6, 2), base);
        }
        glFinish(), forget();
        LOG("[gl] %zu programs from other times, in %llu ticks\n", known.size(), (unsigned long long)(ticks_now() - t0));
    }
    ~GlPainter() override { if (keys) fclose(keys); }
    GLuint make_program(const ShaderKey &k) {
        auto [it, fresh] = made.try_emplace(k);
        if (fresh) {
            programs++;
            told[S_PROGRAM] = it->second.id = link(k);
        }
        return it->second.id;
    }
    void scissor(u32 tl, u32 br, u32 off) {
        const int ox = (int)(off & 0x3FF) * 2, oy = (int)(off >> 10 & 0x3FF) * 2;
        int x0 = (int)(tl >> 12 & 0x7FF) - ox, y0 = (int)(tl & 0x7FF) - oy, x1 = (int)(br >> 12 & 0x7FF) - ox + 1, y1 = (int)(br & 0x7FF) - oy + 1;
        x0 = std::clamp(x0, 0, (int)EFB_W), y0 = std::clamp(y0, 0, (int)EFB_H), x1 = std::clamp(x1, x0, (int)EFB_W), y1 = std::clamp(y1, y0, (int)EFB_H);
        tell_once(S_SCISSOR, (u64)x0 << 48 | (u64)y0 << 32 | x1 << 16 | y1, [&] { part_box(x0, y0, x1, y1); });
    }
    Part drawn_at() const { return {size.now}; }
    void part_box(u32 x0, u32 y0, u32 x1, u32 y1) {  // of the frame buffer, in the console's pixels
        const Part p = drawn_at();
        glScissor(p.at(x0), p.at(y0), p.to(x1) - p.at(x0), p.to(y1) - p.at(y0));
    }
    // For whoever looks for what a picture is made of (POINTS=1): how many of the frame buffer's points each draw and each copy wrote
    template <class F> void count(const char *what, F go, const Draw *d, const Copied *c = nullptr) {
        static const bool on = getenv("POINTS");
        if (!on) return go();
        static GLuint q = 0;
        if (!q) glGenQueries(1, &q);
        glBeginQuery(GL_SAMPLES_PASSED, q), go(), glEndQuery(GL_SAMPLES_PASSED);
        GLuint n = 0;
        glGetQueryObjectuiv(q, GL_QUERY_RESULT, &n);
        const u32 all = drawn_at().at(EFB_W) * drawn_at().at(EFB_H);
        LOG("[points] %s %.3f", what, (double)n / all);
        if (d) LOG(" indexes %u, z %02x, blend %04x, alpha test %06x, pixel %x, stages %u, textures %x, constant %d, key %d, scissor %x %x\n", d->ib_count, d->z & 0x1F, d->blend & 0xFFFF, d->alpha, d->pixel & 7, (d->gen >> 10 & 15) + 1, d->used, d->constant, d->key[0], d->scissor[0], d->scissor[1]);
        else LOG(" %u,%u %ux%u to %08x %ux%u mode %x, cleared %d%s\n", c->x, c->y, c->w, c->h, c->to, c->cols, c->rows, c->mode, c->clear, c->shown ? ", shown" : "");
    }
    void draw(const Packet &p, const Draw &d) {
        const auto state = [&] {
            for (u32 k = 0; k < 2; k++) if (d.key[k] >= 0) program[k] = program_for(want[k] = p.keys[d.key[k]]);
            if (d.uniforms >= 0) glBindBufferRange(GL_UNIFORM_BUFFER, 0, ubo.id, ubo.put(&p.uniforms[d.uniforms], sizeof(Uniforms), ubo_align), sizeof(Uniforms));
        };
        if (!d.ib_count) return state();
        if (!drawing) drawing = true, glBindFramebuffer(GL_FRAMEBUFFER, efb.fbo), glViewport(0, 0, drawn_at().at(EFB_W), drawn_at().at(EFB_H)), glEnable(GL_SCISSOR_TEST);
        scissor(d.scissor[0], d.scissor[1], d.scissor[2]);
        const u32 z = d.z, blend = d.blend, cull = d.gen >> 14 & 3;
        tell_once(S_NEAR, d.gen >> 30 & 1, [&] { d.gen >> 30 & 1 ? glEnable(GL_DEPTH_CLAMP) : glDisable(GL_DEPTH_CLAMP); });
        tell_once(S_CULL, d.mode ? 0 : cull, [&] {
            if (cull && d.mode == 0) glEnable(GL_CULL_FACE), glCullFace(cull == 1 ? GL_BACK : GL_FRONT), glFrontFace(GL_CCW);
            else glDisable(GL_CULL_FACE);
        });
        tell_once(S_THICK, d.mode ? d.mode << 8 | d.thick : 0, [&] {
            const float scale = drawn_at().quarters / 4.0f, off = d.mode ? LINES_UP * scale : 0, thick = std::max(1.0f, d.thick * scale / 6);
            glViewportIndexedf(0, -off, off, drawn_at().at(EFB_W), drawn_at().at(EFB_H));
            if (d.mode == 1) glLineWidth(thick);
            if (d.mode == 2) glPointSize(thick);
        });
        // depth
        tell_once(S_RANGE, (u64)d.range[0] << 32 | d.range[1], [&] {
            const float far_z = std::bit_cast<float>(d.range[0]) / 16777216.0f, range = std::bit_cast<float>(d.range[1]) / 16777216.0f;
            glDepthRange(std::clamp(far_z - range, 0.0f, 1.0f), std::clamp(far_z, 0.0f, 1.0f));
        });
        tell_once(S_DEPTH, z & 1 ? z & 0x1F : 0, [&] {
            if (z & 1) glEnable(GL_DEPTH_TEST), glDepthFunc(GL_NEVER + (z >> 1 & 7)), glDepthMask(z >> 4 & 1);
            else glDisable(GL_DEPTH_TEST);
        });
        // blending
        const bool kept = (d.pixel & 7) == 1, alpha = kept && blend >> 4 & 1, color = blend >> 3 & 1;
        tell_once(S_BLEND, blend & 0xFFE3 | kept << 16 | d.at_once << 17, [&] {
            glDisable(GL_COLOR_LOGIC_OP);
            if (blend & 1 || blend >> 11 & 1) {
                static const GLenum src[8] = {GL_ZERO, GL_ONE, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA};
                static const GLenum dst[8] = {GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA};
                glEnable(GL_BLEND);
                if (blend >> 11 & 1) glBlendEquationSeparate(GL_FUNC_REVERSE_SUBTRACT, d.at_once ? GL_FUNC_ADD : GL_FUNC_REVERSE_SUBTRACT), glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ONE, d.at_once ? GL_ZERO : GL_ONE);
                else {
                    // (a frame buffer without alpha reads as if it were 1)
                    const auto factor = [&](GLenum f) { return kept ? f : f == GL_DST_ALPHA ? GL_ONE : f == GL_ONE_MINUS_DST_ALPHA ? GL_ZERO : f; };
                    const GLenum a = factor(src[blend >> 8 & 7]), b = factor(dst[blend >> 5 & 7]);
                    glBlendEquation(GL_FUNC_ADD);
                    if (d.at_once) glBlendFuncSeparate(a, b, GL_ONE, GL_ZERO);
                    else glBlendFunc(a, b);
                }
            } else {
                glDisable(GL_BLEND);
                if (blend >> 1 & 1) {
                    static const GLenum ops[16] = {GL_CLEAR, GL_AND, GL_AND_REVERSE, GL_COPY, GL_AND_INVERTED, GL_NOOP, GL_XOR, GL_OR,
                                                   GL_NOR, GL_EQUIV, GL_INVERT, GL_OR_REVERSE, GL_COPY_INVERTED, GL_OR_INVERTED, GL_NAND, GL_SET};
                    glEnable(GL_COLOR_LOGIC_OP), glLogicOp(ops[blend >> 12 & 15]);
                }
            }
        });
        state();
        if (!program[0] || (d.constant && !program[1])) return void(missing++);  // (soon)
        const u32 base = vbo.put(p.rows_of(d).data() + (d.vb & ~Packet::OTHERS), d.vb_size, d.size) / d.size;
        tell_once(S_VAO, d.mask, [&] { bind_layout(layout_of(d.mask)); });
        const void *indexes = (const void *)(size_t)ibo.put(p.ib.data() + d.ib, 2 * d.ib_count, 2);
        static const GLenum modes[3] = {GL_TRIANGLES, GL_LINES, GL_POINTS};
        const auto go = [&] { glDrawElementsBaseVertex(modes[d.mode], d.ib_count, GL_UNSIGNED_SHORT, indexes, base); };
        // A constant alpha is written instead of the program's own, which the blending still uses: that takes a second pass for the alpha
        const bool own = alpha && !d.constant;
        tell_once(S_MASK, color | own << 1, [&] { glColorMask(color, color, color, own); });
        use(false), go();
        if (d.constant) {
            glColorMask(false, false, false, true), glDisable(GL_BLEND);
            if (z & 1) glDepthFunc(z >> 4 & 1 ? GL_EQUAL : GL_NEVER + (z >> 1 & 7)), glDepthMask(false);
            use(true), go();
            told[S_MASK] = told[S_BLEND] = told[S_DEPTH] = ~0ull;
        }
    }

    // ---- the frame buffer's copies
    void copy(const Copied &c) {
        forget();
        if (!c.kept) copy_out(c);
        if (c.clear) clear(c);
    }
    void copy_out(const Copied &c) {
        Target &t = copies[c.to];
        const Part as{c.from_itself ? 4 : size.now};
        const u32 tw = std::max(1u, as.at(c.wide)), th = std::max(1u, as.at(c.tall));
        if (t.w != tw || t.h != th) { if (t.tex) drop(t); t = new_target(tw, th); }
        t.quarters = as.quarters;
        glActiveTexture(GL_TEXTURE0), glBindTexture(GL_TEXTURE_2D, c.depth ? efb_depth : efb.tex), glBindSampler(0, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, c.half && !c.depth ? GL_LINEAR : GL_NEAREST), glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        const float px = size.now / 4.0f / efb.w, py = size.now / 4.0f / efb.h;
        copy_part(t, std::max(1u, as.at(c.cols)), std::max(1u, as.at(c.rows)), {c.x * px, c.y * py, c.w * px, c.h * py}, c.mode);
    }
    void goes_on(const Copied &c) {  // the picture that was just copied, in the frame buffer again and at its size of now
        const Target &t = copies[c.to];
        const Part p = {size.now};
        const u32 x = p.at(c.x), y = p.at(c.y);
        glBindFramebuffer(GL_FRAMEBUFFER, efb.fbo), glDisable(GL_SCISSOR_TEST), glColorMask(true, true, true, true);
        glClearColor(0, 0, 0, 0), glClear(GL_COLOR_BUFFER_BIT);
        if (!t.tex) return;
        glBindFramebuffer(GL_READ_FRAMEBUFFER, t.fbo);
        glBlitFramebuffer(0, 0, t.w, t.h, x, y, x + p.at(c.w), y + p.at(c.h), GL_COLOR_BUFFER_BIT, GL_LINEAR);
    }
    void clear(const Copied &c) {
        bool another = all_clear(c);
        if (another) {
            const u32 q = size.top;
            const bool larger = EFB_W * q / 4 > efb.w;
            if (larger) hold(q);
            another = size.cleared() || larger;
            if (another && !c.clear_color) goes_on(c);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, efb.fbo);
        glEnable(GL_SCISSOR_TEST);
        if (another) part_box(0, 0, EFB_W, EFB_H);
        else part_box(c.x, c.y, c.x + c.w, c.y + c.h);
        glClearColor(c.color[0], c.color[1], c.color[2], c.color[3]), glClearDepth(c.z);
        glColorMask(c.clear_color, c.clear_color, c.clear_color, c.clear_alpha), glDepthMask(c.clear_depth);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDepthMask(true);
    }
    // Tiles of the frame buffer: all that each one is drawn in is read, and the first point of each of the console's goes to its place
    std::vector<u8> peeked_px, peeked_colors;
    std::vector<float> peeked_depths;
    std::vector<u8> glanced[2];
    const u8 *glances_done(u32 to, u32) override { return glanced[to].data(); }
    void peek(const Peek *all, const Peeks &these) {
        drawing = false;
        glBindFramebuffer(GL_FRAMEBUFFER, efb.fbo);
        constexpr u32 SIZE = 4 * PEEK_W * PEEK_H;
        if (peeked_px.empty()) peeked_px.resize(2 * SIZE), peeked[0] = peeked_px.data(), peeked[1] = peeked[0] + SIZE;
        const Part part = drawn_at();
        for (u32 k = 0; k < these.n; k++) if (const Peek &t = all[k]; t.slot < PEEK_MOST) {
            const u32 x0 = part.at(t.x), y0 = part.at(t.y), w = part.at(t.x + t.w - 1) - x0 + 1, h = part.at(t.y + t.h - 1) - y0 + 1;
            if (t.depth) peeked_depths.assign(w * h, 1.0f), glReadPixels(x0, y0, w, h, GL_DEPTH_COMPONENT, GL_FLOAT, peeked_depths.data());
            else peeked_colors.assign(4 * w * h, 0), glReadPixels(x0, y0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, peeked_colors.data());
            for (u32 j = 0; j < t.h; j++) for (u32 i = 0; i < t.w; i++) {
                const u32 from = (part.at(t.y + j) - y0) * w + part.at(t.x + i) - x0;
                u8 *const to = &peeked_px[these.to * SIZE + 4 * ((t.slot / PEEK_ACROSS * PEEK_TILE + j) * PEEK_W + t.slot % PEEK_ACROSS * PEEK_TILE + i)];
                if (t.depth) { const u32 z = (u32)(peeked_depths[from] * 16777215.0f); to[0] = z >> 16, to[1] = z >> 8, to[2] = z, to[3] = 255; }
                else memcpy(to, &peeked_colors[4 * from], 4);
            }
        }
    }
    GLuint note_tex[3]{};
    Note notes[3]{};  // by their corners
    void note(const Packet &p, const Note &n) {
        notes[n.corner] = n;
        if (!n.w) return;
        if (!note_tex[n.corner]) glGenTextures(1, &note_tex[n.corner]);
        forget(), glActiveTexture(GL_TEXTURE0), glBindSampler(0, 0), glBindTexture(GL_TEXTURE_2D, note_tex[n.corner]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, n.w, n.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, p.raw.data() + n.raw);
        for (GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, f, n.whole ? GL_LINEAR : GL_NEAREST);
        for (GLenum f : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, f, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    }
    Tiles tiles{};
    GLuint tile_tex[4]{};
    void tile(const Packet &p, const Tile &t) {
        forget(), glActiveTexture(GL_TEXTURE0), glBindSampler(0, 0);
        if (!tile_tex[t.which]) {
            glGenTextures(1, &tile_tex[t.which]), glBindTexture(GL_TEXTURE_2D, tile_tex[t.which]);
            for (GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, f, GL_LINEAR);
            for (GLenum f : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, f, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        } else glBindTexture(GL_TEXTURE_2D, tile_tex[t.which]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, TILE_W, TILE_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, p.raw.data() + t.raw);
    }
    // ---- the picture for whoever else wants it, drawn once more at its size and read some pictures later
    GLuint shared_tex = 0, shared_fbo = 0, shared_buf = 0;
    GLsync shared_done = nullptr;
    void share(GLuint program, u32 h) {  // (with the picture's texture bound)
        constexpr u32 W = Sharing::W, H = Sharing::H;
        if (shared_done) {
            const GLenum r = glClientWaitSync(shared_done, 0, 0);
            if (r != GL_ALREADY_SIGNALED && r != GL_CONDITION_SATISFIED) return;
            glDeleteSync(shared_done), shared_done = nullptr;
            glBindBuffer(GL_PIXEL_PACK_BUFFER, shared_buf);
            sharing->give((const u8 *)glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, 4 * W * H, GL_MAP_READ_BIT), true);
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER), glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        }
        if (!sharing->wants(true)) return;
        GLint bound;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
        if (!shared_tex) {
            glGenTextures(1, &shared_tex), glBindTexture(GL_TEXTURE_2D, shared_tex), glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glGenFramebuffers(1, &shared_fbo), glBindFramebuffer(GL_FRAMEBUFFER, shared_fbo), glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, shared_tex, 0);
            glGenBuffers(1, &shared_buf), glBindBuffer(GL_PIXEL_PACK_BUFFER, shared_buf), glBufferData(GL_PIXEL_PACK_BUFFER, 4 * W * H, nullptr, GL_STREAM_READ);
            glBindTexture(GL_TEXTURE_2D, bound);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, shared_fbo), glClear(h < H ? GL_COLOR_BUFFER_BIT : 0), glViewport(0, (H - h) / 2, W, h), glUseProgram(program), glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, shared_buf), glPixelStorei(GL_PACK_ALIGNMENT, 4), glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, nullptr), glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        shared_done = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0), glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    // ---- the filter: a program in place of the one that shows a copy
    GLuint filter_program = 0;
    std::string filter_text;
    u32 shown_before = 0, last_shown = 0, number = 0;
    void filter(const std::string &text) {
        if (filter_program) glDeleteProgram(filter_program), filter_program = 0;
        filter_text = text;
        if (text.empty()) return;
        const std::string all = filter_shader(text);
        filter_program = link(k_full_v, "uniform sampler2D map, old; uniform vec4 shape; uniform int number; in vec2 uv; out vec4 frag;\n" + (brighter ? brighter_shader(all) : all));
        GLint good = 0;
        glGetProgramiv(filter_program, GL_LINK_STATUS, &good);
        if (!good) return LOG("[filter] it can't be made: the picture stays as it is\n"), glDeleteProgram(filter_program), filter_program = 0, void();
        glUseProgram(filter_program), glUniform1i(glGetUniformLocation(filter_program, "map"), 0), glUniform1i(glGetUniformLocation(filter_program, "old"), 1), forget();
    }
    // Those that show a picture, as it is or brighter
    bool brighter = false;
    void make_shown() {
        for (GLuint *const o : {&show_copy, &mean_copy}) if (*o) glDeleteProgram(*o);
        const auto made = [&](const char *text) { return link(k_full_v, "uniform sampler2D map; in vec2 uv; out vec4 frag;\n" + (brighter ? brighter_shader(text) : text)); };
        show_copy = made(k_show_text), mean_copy = made(k_mean_text);
    }
    void use_filter(const Shown &s) {
        const Target &t = copies[s.addr];
        const auto b = copies.find(shown_before);
        glActiveTexture(GL_TEXTURE1), glBindSampler(1, 0), glBindTexture(GL_TEXTURE_2D, b == copies.end() ? t.tex : b->second.tex), glActiveTexture(GL_TEXTURE0);
        const float w = t.w * 4.0f / t.quarters, h = t.h * 4.0f / t.quarters;
        glUseProgram(filter_program), glUniform4f(glGetUniformLocation(filter_program, "shape"), w, h, s.all().w / w, s.all().h / h), glUniform1i(glGetUniformLocation(filter_program, "number"), number++);
    }
    // ---- what's around the picture
    Surround around{};
    GLuint around_tex = 0;
    void surround(const Packet &p, const Surround &a) {
        around = a;
        if (!a.w) return;
        if (!around_tex) glGenTextures(1, &around_tex);
        forget(), glActiveTexture(GL_TEXTURE0), glBindSampler(0, 0), glBindTexture(GL_TEXTURE_2D, around_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, Around::W, Around::H, 0, GL_RGBA, GL_UNSIGNED_BYTE, p.raw.data() + a.raw);
        for (GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, f, GL_LINEAR);
        for (GLenum f : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, f, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    }
    void show_around() {
        glBindTexture(GL_TEXTURE_2D, around_tex), glViewport(0, 0, around.w, around.h), glUseProgram(over_program), glEnable(GL_SCISSOR_TEST);
        if (!around.solid) glEnable(GL_BLEND), glBlendEquation(GL_FUNC_ADD), glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        beside(around, [](u32 x, u32 y, u32 w, u32 h) { glScissor(x, y, w, h), glDrawArrays(GL_TRIANGLES, 0, 3); });
        glDisable(GL_SCISSOR_TEST), glDisable(GL_BLEND);
    }
    void show(const Packet &p, const Shown &s) {
        forget();
        if (s.brighter != brighter) brighter = s.brighter, make_shown(), filter(std::string(filter_text));
        glBindFramebuffer(GL_FRAMEBUFFER, 0), glViewport(s.x, s.y, s.w, s.h);
        const Place all = s.all();
        glDisable(GL_SCISSOR_TEST), glDisable(GL_BLEND), glDisable(GL_DEPTH_TEST), glDisable(GL_CULL_FACE), glDisable(GL_COLOR_LOGIC_OP), glColorMask(true, true, true, true);
        glClearColor(0, 0, 0, 1), glClear(GL_COLOR_BUFFER_BIT);
        glActiveTexture(GL_TEXTURE0), glBindSampler(0, 0), glBindVertexArray(empty_vao);
        const auto filter = [](GLenum f) { glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f), glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f); };
        if (s.copy) {
            glBindTexture(GL_TEXTURE_2D, copies[s.addr].tex), filter(GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE), glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            if (last_shown != s.addr) shown_before = last_shown, last_shown = s.addr;
            if (s.cut()) glViewport(all.x, all.y, all.w, all.h), glScissor(s.x, s.y, s.w, s.h), glEnable(GL_SCISSOR_TEST);
            if (filter_program && filtered(s, copies[s.addr].w, copies[s.addr].h, copies[s.addr].quarters)) use_filter(s);
            else glUseProgram(5 * copies[s.addr].w * s.part[2] >= 6 * s.w ? mean_copy : show_copy);
            glDrawArrays(GL_TRIANGLES, 0, 3), glDisable(GL_SCISSOR_TEST);
        } else if (s.height) {
            glBindTexture(GL_TEXTURE_2D, yuv_tex);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, s.stride / 4);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, s.width / 2, s.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, p.raw.data() + s.raw);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            filter(GL_NEAREST), glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
            glUseProgram(yuv_program), glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        if (sharing && (s.copy || s.height)) share(s.copy ? show_copy : yuv_program, tall(s));
        if (around.w) show_around();
        for (u32 k = 0; k < tiles.n; k++) if (tile_tex[k]) {
            const Place &a = tiles.at[k];
            glBindTexture(GL_TEXTURE_2D, tile_tex[k]), glViewport(a.x, a.y, a.w, a.h), glUseProgram(tile_program), glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        for (u32 k = 3; k--;) if (const Note &n = notes[k]; n.w) {
            glBindTexture(GL_TEXTURE_2D, note_tex[k]);
            if (n.whole) glViewport(0, 0, s.screen_w, s.screen_h);
            else if (k) glViewport(k == 2 ? s.screen_w - 16 - n.w : 16, s.screen_h - 16 - n.h, n.w, n.h);
            else glViewport(24, 24, n.w, n.h), glUseProgram(show_program);
            if (n.whole || k) glUseProgram(over_program), glEnable(GL_BLEND), glBlendEquation(GL_FUNC_ADD), glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);  // (what's under it is seen through)
            glDrawArrays(GL_TRIANGLES, 0, 3), glDisable(GL_BLEND);
        }
        stop_timer(true);
        if (picture) picture();
    }
    // ---- how long the chip works, for the size of the scene
    struct Timer { GLuint id; bool shown; };
    std::deque<Timer> timers;
    std::vector<GLuint> spare_timers;
    bool timing = false;
    u64 worked = 0;
    void start_timer() {
        for (GLuint got = 0; !timers.empty(); timers.pop_front()) {
            const Timer &t = timers.front();
            glGetQueryObjectuiv(t.id, GL_QUERY_RESULT_AVAILABLE, &got);
            if (!got) break;
            GLuint64 ns = 0;
            glGetQueryObjectui64v(t.id, GL_QUERY_RESULT, &ns), worked += ns, spare_timers.push_back(t.id);
            if (t.shown) gpu_ns += worked, size.done(worked, std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(), 3), worked = 0;
        }
        if (!(timing = size.least && timers.size() < 64)) return;
        if (spare_timers.empty()) spare_timers.push_back(0), glGenQueries(1, &spare_timers.back());
        timers.push_back({spare_timers.back(), false}), spare_timers.pop_back(), glBeginQuery(GL_TIME_ELAPSED, timers.back().id);
    }
    void stop_timer(bool shown) { if (std::exchange(timing, false)) glEndQuery(GL_TIME_ELAPSED), timers.back().shown = shown; }

    void paint(const Packet &p) override {
        prepare(p), start_timer();
        for (const Op &o : p.ops) switch (o.kind) {
            case Op::UPLOAD: upload(p, p.uploads[o.at]); break;
            case Op::REPLACE: replace(p.replaced[o.at]); break;
            case Op::DROP: glDeleteTextures(1, &textures[o.at]), textures[o.at] = 0, o.at < larger.size() ? larger[o.at] = 0 : 0; break;
            case Op::BIND: bind(p.binds[o.at]); break;
            case Op::DRAW: count("draw", [&] { draw(p, p.draws[o.at]); }, &p.draws[o.at]); break;
            case Op::COPY: count("copy", [&] { copy(p.copies[o.at]); }, nullptr, &p.copies[o.at]); break;
            case Op::INLAY: inlay(p.inlays[o.at]); break;
            case Op::DROP_COPY: drop(copies[o.at]), copies.erase(o.at); break;
            case Op::MOVE: { auto &from = copies[p.moves[o.at].from], &to = copies[p.moves[o.at].to]; std::swap(from, to); break; }
            case Op::SHOW: show(p, p.shown[o.at]); break;
            case Op::NOTE: note(p, p.notes[o.at]); break;
            case Op::FILTER: filter(p.texts[o.at]); break;
            case Op::AROUND: surround(p, p.arounds[o.at]); break;
            case Op::TILES: tiles = p.tiles[o.at]; break;
            case Op::TILE: tile(p, p.tile[o.at]); break;
            case Op::PEEK: peek(p.peeks.data() + p.looked[o.at].from, p.looked[o.at]); break;
            case Op::REMEMBER: remember(p.path); break;
            case Op::GLANCE: {
                const Glances &these = p.glanced[o.at];
                std::vector<u8> &all = glanced[these.to];
                std::vector<u8> d;
                all.resize(4 * GLANCE_W * GLANCE_H), forget();
                for (u32 k = 0; k < these.n; k++) if (const Glance &g = p.glances[these.from + k]; copies.contains(g.addr)) {
                    const Target &t = copies[g.addr];
                    const u32 w = std::max(1l, std::lrint(t.w * g.across)), h = std::max(1l, std::lrint(t.h * g.down));
                    d.resize(4 * w * h), glBindFramebuffer(GL_FRAMEBUFFER, t.fbo), glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, d.data());
                    for (u32 j = 0; j < g.rows; j++) for (u32 i = 0; i < g.cols; i++) memcpy(&all[4 * ((g.y + j) * GLANCE_W + g.x + i)], &d[4 * ((2 * j + 1) * h / (2 * g.rows) * w + (2 * i + 1) * w / (2 * g.cols))], 4);
                }
                break;
            }
            case Op::KEEP: case Op::LOOK: {
                const Target &t = copies[o.kind == Op::KEEP ? o.at : p.looks[o.at].addr];
                const Look part = o.kind == Op::KEEP ? Look{} : p.looks[o.at];
                const u32 w = std::max(1l, std::lrint(t.w * part.across)), h = std::max(1l, std::lrint(t.h * part.down));
                std::vector<u8> d(4 * w * h);
                glBindFramebuffer(GL_FRAMEBUFFER, t.fbo), glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, d.data()), forget();
                if (o.kind == Op::KEEP) keep_picture(p.path, d.data(), w, h);
                else *part.w = w, *part.h = h, part.to->swap(d);
                break;
            }
        }
        stop_timer(false);
    }
};
}  // namespace

Painter *new_painter(u32 quarters, const std::function<void()> &shown) { return new GlPainter(quarters, shown); }
