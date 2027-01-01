// The painter with OpenGL (4.5 at least), for the PC and for consoles that have it.
#define GL_GLEXT_PROTOTYPES
#include <GL/glcorearb.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>

#include "paint.h"
#include "paint_gl.h"

#ifndef GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT 0x8C4D
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT 0x8C4E
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT 0x8C4F
#endif

namespace {
struct Format { GLenum in, format, type; bool blocks; };
Format format_of(u32 f, bool depth) {
    if (depth) switch (f & 63) {
        case 5: return {GL_DEPTH_COMPONENT16, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT};
        case 14: return {GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT};
        case 28: return {GL_DEPTH32F_STENCIL8, GL_DEPTH_STENCIL, GL_FLOAT_32_UNSIGNED_INT_24_8_REV};
        default: return {GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8};
    }
    const u32 kind = f >> 8 & 15;  // 0 0..1, 1 whole, 2 -1..1, 3 whole and signed, 4 sRGB, 8 real
    const auto pick = [&](GLenum a, GLenum b, GLenum c, GLenum d, GLenum e) { return kind == 1 ? b : kind == 2 ? c : kind == 3 ? d : kind == 8 ? e : a; };
    const bool whole = kind == 1 || kind == 3, sign = kind == 2 || kind == 3;
    const GLenum r = whole ? GL_RED_INTEGER : GL_RED, rg = whole ? GL_RG_INTEGER : GL_RG, rgba = whole ? GL_RGBA_INTEGER : GL_RGBA, b = sign ? GL_BYTE : GL_UNSIGNED_BYTE, s = sign ? GL_SHORT : GL_UNSIGNED_SHORT, i = sign ? GL_INT : GL_UNSIGNED_INT;
    switch (f & 63) {
        case 1: return {pick(GL_R8, GL_R8UI, GL_R8_SNORM, GL_R8I, GL_R8), r, b};
        case 5: return {pick(GL_R16, GL_R16UI, GL_R16_SNORM, GL_R16I, GL_R16F), r, s};
        case 6: return {GL_R16F, GL_RED, GL_HALF_FLOAT};
        case 7: return {pick(GL_RG8, GL_RG8UI, GL_RG8_SNORM, GL_RG8I, GL_RG8), rg, b};
        case 8: return {GL_RGB565, GL_RGB, GL_UNSIGNED_SHORT_5_6_5_REV};
        case 10: return {GL_RGB5_A1, GL_RGBA, GL_UNSIGNED_SHORT_1_5_5_5_REV};
        case 11: return {GL_RGBA4, GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4_REV};
        case 12: return {GL_RGB5_A1, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1};
        case 13: return {pick(GL_R32F, GL_R32UI, GL_R32F, GL_R32I, GL_R32F), r, i};
        case 14: return {GL_R32F, GL_RED, GL_FLOAT};
        case 15: return {pick(GL_RG16, GL_RG16UI, GL_RG16_SNORM, GL_RG16I, GL_RG16F), rg, s};
        case 16: return {GL_RG16F, GL_RG, GL_HALF_FLOAT};
        case 17: case 18: case 19: case 20: return {GL_R32F, GL_RED, GL_FLOAT};
        case 21: case 22: case 23: case 24: return {GL_R11F_G11F_B10F, GL_RGB, GL_UNSIGNED_INT_10F_11F_11F_REV};
        case 25: return {whole ? (GLenum)GL_RGB10_A2UI : (GLenum)GL_RGB10_A2, rgba, GL_UNSIGNED_INT_2_10_10_10_REV};
        case 27: return {whole ? (GLenum)GL_RGB10_A2UI : (GLenum)GL_RGB10_A2, rgba, GL_UNSIGNED_INT_10_10_10_2};
        case 26: return {kind == 4 ? (GLenum)GL_SRGB8_ALPHA8 : pick(GL_RGBA8, GL_RGBA8UI, GL_RGBA8_SNORM, GL_RGBA8I, GL_RGBA8), rgba, b};
        case 29: return {pick(GL_RG32F, GL_RG32UI, GL_RG32F, GL_RG32I, GL_RG32F), rg, i};
        case 30: return {GL_RG32F, GL_RG, GL_FLOAT};
        case 31: return {pick(GL_RGBA16, GL_RGBA16UI, GL_RGBA16_SNORM, GL_RGBA16I, GL_RGBA16F), rgba, s};
        case 32: return {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT};
        case 34: return {pick(GL_RGBA32F, GL_RGBA32UI, GL_RGBA32F, GL_RGBA32I, GL_RGBA32F), rgba, i};
        case 35: return {GL_RGBA32F, GL_RGBA, GL_FLOAT};
        case 49: return {kind == 4 ? (GLenum)GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT : (GLenum)GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 0, 8, true};
        case 50: return {kind == 4 ? (GLenum)GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT : (GLenum)GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, 0, 16, true};
        case 51: return {kind == 4 ? (GLenum)GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT : (GLenum)GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 0, 16, true};
        case 52: return {sign ? (GLenum)GL_COMPRESSED_SIGNED_RED_RGTC1 : (GLenum)GL_COMPRESSED_RED_RGTC1, 0, 8, true};
        case 53: return {sign ? (GLenum)GL_COMPRESSED_SIGNED_RG_RGTC2 : (GLenum)GL_COMPRESSED_RG_RGTC2, 0, 16, true};
    }
    static std::map<u32, bool> told;
    if (!told[f]) told[f] = true, LOG("[painter] a picture's format isn't known: %03x\n", f);
    return {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE};
}
const char k_first[] = R"(#version 450 core
#extension GL_ARB_shader_texture_image_samples : enable
float M(float a, float b) { return a == 0. || b == 0. ? 0. : a * b; }
float D(vec4 a, vec4 b) { return M(a.x, b.x) + M(a.y, b.y) + M(a.z, b.z) + M(a.w, b.w); }
int mulhi(int a, int b) { int h, l; imulExtended(a, b, h, l); return h; }
uint umulhi(uint a, uint b) { uint h, l; umulExtended(a, b, h, l); return h; }
float mul_lit(float a, float b, float c) { return b <= 0. || c <= 0. || a <= -3.4e38 ? -3.402823466e38 : a * c; }
// The side of a cube a way goes out by, and where: (t, s, twice the way's longest part, the side), as the chip gives them
vec4 cube(vec3 v) {
    vec3 a = abs(v);
    if (a.z >= a.x && a.z >= a.y) return vec4(-v.y, v.z < 0. ? -v.x : v.x, 2. * v.z, v.z < 0. ? 5. : 4.);
    if (a.y >= a.x) return vec4(v.y < 0. ? -v.z : v.z, v.x, 2. * v.y, v.y < 0. ? 3. : 2.);
    return vec4(-v.y, v.x < 0. ? v.z : -v.z, 2. * v.x, v.x < 0. ? 1. : 0.);
}
vec3 cube_way(vec3 p) {  // and back
    vec2 c = (p.xy - 1.5) * 2.;
    int side = int(p.z + .5);
    return side == 0 ? vec3(1., -c.y, -c.x) : side == 1 ? vec3(-1., -c.y, c.x) : side == 2 ? vec3(c.x, 1., c.y) : side == 3 ? vec3(c.x, -1., -c.y) : side == 4 ? vec3(c.x, -c.y, 1.) : vec3(-c.x, -c.y, -1.);
}
)";

struct Gl : Painter {
    struct Pic { GLuint id = 0; PictureKind k; Format f; GLenum target; };
    struct View { GLuint id; u32 of; };
    std::unordered_map<u32, Pic> pics;
    std::unordered_map<u32, View> views;
    std::unordered_map<u32, GLuint> programs;
    std::map<std::array<u32, 7>, GLuint> samplers;
    std::map<std::array<u32, 20>, GLuint> frames;  // framebuffers by what's on them
    u32 next = 1;
    GLuint pipeline = 0, array = 0, stream = 0, ours = 0;
    u8 *stream_data = nullptr;
    static constexpr u32 STREAM = 96 << 20, PARTS = 3;
    u32 part = 0, at0 = 0;
    GLsync fence[PARTS]{};
    std::unordered_map<u32, GLuint> kept;
    Pic screens[2];

    Gl() {
        glCreateProgramPipelines(1, &pipeline), glBindProgramPipeline(pipeline), glCreateVertexArrays(1, &array), glBindVertexArray(array);
        glCreateBuffers(1, &stream);
        const GLbitfield how = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
        glNamedBufferStorage(stream, STREAM, nullptr, how), stream_data = (u8 *)glMapNamedBufferRange(stream, 0, STREAM, how);
        glCreateBuffers(1, &ours), glNamedBufferStorage(ours, 16, nullptr, GL_DYNAMIC_STORAGE_BIT);
        glClipControl(GL_UPPER_LEFT, GL_NEGATIVE_ONE_TO_ONE);  // (rows from above, as the console's)
        glEnable(GL_FRAMEBUFFER_SRGB), glEnable(GL_PRIMITIVE_RESTART_FIXED_INDEX), glEnable(GL_PROGRAM_POINT_SIZE), glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS), glPixelStorei(GL_UNPACK_ALIGNMENT, 1), glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glEnable(GL_DEPTH_CLAMP);
    }

    Spot room(u32 n) override {
        constexpr u32 EACH = STREAM / PARTS;
        n = (n + 255) & ~255u;
        if (at0 + n > EACH) {
            fence[part] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0), part = (part + 1) % PARTS, at0 = 0;
            if (fence[part]) glClientWaitSync(fence[part], GL_SYNC_FLUSH_COMMANDS_BIT, ~0ull), glDeleteSync(fence[part]), fence[part] = nullptr;
            if (n > EACH) return LOG("[painter] %u bytes at once are too many\n", n), Spot{0, 0, nullptr};
        }
        const u32 a = part * EACH + at0;
        return at0 += n, Spot{stream, a, stream_data + a};
    }
    Spot keep(u32 n) override {
        GLuint b;
        const GLbitfield how = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
        return glCreateBuffers(1, &b), glNamedBufferStorage(b, n, nullptr, how), Spot{b, 0, (u8 *)glMapNamedBufferRange(b, 0, n, how)};
    }
    void let_go(const Spot &p, u32) override { const GLuint b = p.buffer; if (b && b != stream) glDeleteBuffers(1, &b); }

    // ---- pictures: all with slices, but those of three dimensions
    u32 picture(const PictureKind &k) override {
        Pic p{0, k, format_of(k.format, k.depth_target), k.dim == DIM_3D ? (GLenum)GL_TEXTURE_3D : (GLenum)GL_TEXTURE_2D_ARRAY};
        glCreateTextures(p.target, 1, &p.id);
        const u32 most = 1 + (u32)std::log2(std::max({k.width, k.height, k.dim == DIM_3D ? k.depth : 1u}));
        p.k.levels = std::min(k.levels, most);
        glTextureStorage3D(p.id, p.k.levels, p.f.in, k.width, k.height, k.depth);
        return pics[next] = p, next++;
    }
    void fill(u32 n, u32 level, u32 slice, u32 w, u32 h, const u8 *rows, u32) override {
        const Pic &p = pics[n];
        if (level >= p.k.levels || p.k.depth_target) return;
        const u32 real_w = std::max(1u, p.k.width >> level), real_h = std::max(1u, p.k.height >> level);
        if (p.f.blocks) glCompressedTextureSubImage3D(p.id, level, 0, 0, slice, real_w, real_h, 1, p.f.in, w * h * p.f.type, rows);
        else glTextureSubImage3D(p.id, level, 0, 0, slice, std::min(w, real_w), std::min(h, real_h), 1, p.f.format, p.f.type, rows);
    }
    void let_go_picture(u32 n) override {
        for (auto f = views.begin(); f != views.end();) if (f->second.of == n) glDeleteTextures(1, &f->second.id), f = views.erase(f); else ++f;
        for (auto f = frames.begin(); f != frames.end();) {
            bool has = false;
            for (u32 k = 0; k < 9; k++) has |= f->first[2 * k] == n;
            if (has) glDeleteFramebuffers(1, &f->second), f = frames.erase(f); else ++f;
        }
        glDeleteTextures(1, &pics[n].id), pics.erase(n);
    }
    u32 view(u32 n, const ViewKind &v) override {
        const Pic &p = pics[n];
        static const GLenum k_dim[8] = {GL_TEXTURE_2D, GL_TEXTURE_2D, GL_TEXTURE_3D, GL_TEXTURE_CUBE_MAP, GL_TEXTURE_2D_ARRAY, GL_TEXTURE_2D_ARRAY, GL_TEXTURE_2D, GL_TEXTURE_2D_ARRAY};
        GLenum dim = p.target == GL_TEXTURE_3D ? GL_TEXTURE_3D : k_dim[v.dim];
        if (dim == GL_TEXTURE_CUBE_MAP && v.slices < 6) dim = GL_TEXTURE_2D;
        GLenum in = p.k.depth_target ? p.f.in : format_of(v.format, false).in;
        GLuint id;
        glGenTextures(1, &id);
        glTextureView(id, dim, p.id, in, v.first_level, std::max(1u, std::min(v.levels, p.k.levels - v.first_level)), p.target == GL_TEXTURE_3D ? 0 : v.first_slice, dim == GL_TEXTURE_CUBE_MAP ? 6 : dim == GL_TEXTURE_2D_ARRAY ? v.slices : 1);
        if (glGetError()) {
            LOG("[painter] a view of %03x as %03x can't be\n", p.k.format, v.format);
            glDeleteTextures(1, &id), glGenTextures(1, &id), glTextureView(id, dim, p.id, p.f.in, v.first_level, 1, p.target == GL_TEXTURE_3D ? 0 : v.first_slice, dim == GL_TEXTURE_CUBE_MAP ? 6 : dim == GL_TEXTURE_2D_ARRAY ? v.slices : 1);
            glGetError();
        }
        static const GLint k_sel[8] = {GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA, GL_ZERO, GL_ONE, GL_ZERO, GL_ZERO};
        GLint sel[4];
        for (u32 k = 0; k < 4; k++) sel[k] = k_sel[v.sel >> (3 * k) & 7];
        glTextureParameteriv(id, GL_TEXTURE_SWIZZLE_RGBA, sel);
        return views[next] = {id, n}, next++;
    }

    // ---- programs
    u32 program(const Shader &s, u64) override {
        std::string first = k_first;
        const u32 blocks = s.stage == STAGE_VS ? 0 : s.stage == STAGE_PS ? 16 : 40, textures = s.stage == STAGE_VS ? 0 : s.stage == STAGE_PS ? 16 : 32;
        char t[300];
        snprintf(t, sizeof t, "#define BLOCK(n) layout(std140, binding = n + %u)\n#define TEXTURE(n) layout(binding = n + %u)\n#define OURS layout(std140, binding = 32)\n", blocks, textures), first += t;
        first += s.glsl;
        const char *text = first.c_str();
        const GLuint p = glCreateShaderProgramv(s.stage == STAGE_VS ? GL_VERTEX_SHADER : s.stage == STAGE_GS ? GL_GEOMETRY_SHADER : GL_FRAGMENT_SHADER, 1, &text);
        GLint ok = 0;
        glGetProgramiv(p, GL_LINK_STATUS, &ok);
        if (!ok) {
            char l[2000];
            glGetProgramInfoLog(p, sizeof l, nullptr, l), LOG("[painter] a program can't be: %s\n", l), glDeleteProgram(p);
            static u32 told;
            if (told++ < 2) LOG("%s\n", s.glsl.c_str());
            return 0;
        }
        return programs[next] = p, next++;
    }
    bool ready(u32) override { return true; }
    // Three corners of a rectangle, to its four: the one between the other two is where the longest side isn't
    std::map<std::vector<u32>, u32> rects_of;
    u32 rects(const u32 *r) {
        std::set<u32> given;
        for (u32 k = 0; k < (r[R_PS_IN_CONTROL_0] & 63); k++) if (const u32 s = r[R_PS_INPUT + k] & 255; s != 255) given.insert(s & 31);
        const std::vector<u32> key(given.begin(), given.end());
        if (const auto f = rects_of.find(key); f != rects_of.end()) return f->second;
        Shader s;
        std::string a, b;
        for (u32 k : key) {
            const std::string n = std::to_string(k), i = "i" + n;
            a += "layout(location=" + n + ") in vec4 " + i + "[];\nlayout(location=" + n + ") out vec4 o" + n + ";\n", b += "\t\to" + n + " = " + i + "[0] * w.x + " + i + "[1] * w.y + " + i + "[2] * w.z;\n";
        }
        s.stage = STAGE_GS;
        // (each corner is a sum of the three, by what's one or none of each: with an array read by a number that's worked out, the PC's drawing by software gives nothing)
        s.glsl = "in gl_PerVertex { vec4 gl_Position; float gl_PointSize; } gl_in[];\nout gl_PerVertex { vec4 gl_Position; float gl_PointSize; };\nlayout(triangles) in;\nlayout(triangle_strip, max_vertices = 4) out;\n" + a +
                 "void main() {\n\tvec4 p = gl_in[0].gl_Position / gl_in[0].gl_Position.w, q = gl_in[1].gl_Position / gl_in[1].gl_Position.w, r = gl_in[2].gl_Position / gl_in[2].gl_Position.w;\n"
                 "\tvec3 d = vec3(distance(q.xy, r.xy), distance(p.xy, r.xy), distance(p.xy, q.xy));\n"
                 "\tvec3 c = d.x >= d.y && d.x >= d.z ? vec3(1, 0, 0) : d.y >= d.z ? vec3(0, 1, 0) : vec3(0, 0, 1), e = c.x > 0. ? vec3(0, 1, 0) : vec3(1, 0, 0);\n"
                 "\tfor (int n = 0; n < 4; n++) {\n\t\tvec3 w = n == 0 ? c : n == 1 ? e : n == 2 ? vec3(1) - c - e : vec3(1) - 2. * c;\n\t\tgl_Position = p * w.x + q * w.y + r * w.z;\n" + b + "\t\tEmitVertex();\n\t}\n\tEndPrimitive();\n}\n";
        return rects_of[key] = program(s, 0);
    }

    // ---- what's drawn on
    GLuint frame(const Drawing::To *color, u32 n, const Drawing::To &depth) {
        std::array<u32, 20> key{};
        for (u32 k = 0; k < n; k++) if (color[k].picture) key[2 * k] = color[k].picture, key[2 * k + 1] = color[k].level | color[k].slice << 4 | color[k].format << 18;
        key[16] = depth.picture, key[17] = depth.level | depth.slice << 4;
        const auto [f, made] = frames.try_emplace(key, 0);
        if (!made) return f->second;
        glCreateFramebuffers(1, &f->second);
        GLenum on[8]{};
        const auto put = [&](GLenum where, const Drawing::To &t, u32 format) {
            const Pic &p = pics[t.picture];
            GLuint id = p.id;
            u32 level = t.level, slice = t.slice;
            if (!p.k.depth_target && format_of(format, false).in != p.f.in && p.target != GL_TEXTURE_3D) {  // (seen with another format)
                const u32 v = view(t.picture, {DIM_2D_ARRAY, format, 0 | 1 << 3 | 2 << 6 | 3 << 9, t.level, 1, t.slice, 1});
                id = views[v].id, level = slice = 0;
            }
            glNamedFramebufferTextureLayer(f->second, where, id, std::min(level, p.k.levels - 1), std::min(slice, p.k.depth - 1));
        };
        for (u32 k = 0; k < n; k++) if (color[k].picture) put(GL_COLOR_ATTACHMENT0 + k, color[k], color[k].format), on[k] = GL_COLOR_ATTACHMENT0 + k;
        if (depth.picture) { const u32 b = pics[depth.picture].k.format & 63; put(b == 5 || b == 14 ? GL_DEPTH_ATTACHMENT : GL_DEPTH_STENCIL_ATTACHMENT, depth, 0); }
        glNamedFramebufferDrawBuffers(f->second, 8, on);
        if (const GLenum e = glCheckNamedFramebufferStatus(f->second, GL_FRAMEBUFFER); e != GL_FRAMEBUFFER_COMPLETE) LOG("[painter] what's drawn on isn't complete: %x\n", e);
        return f->second;
    }
    void clear(const Drawing::To &color, const Drawing::To &depth, u32 what, const float *c, float z, u32 stencil) override {
        glDisable(GL_SCISSOR_TEST), glColorMask(1, 1, 1, 1), glDepthMask(1), glStencilMask(255);
        static const Drawing::To none{};
        // (each by itself: they needn't be of the same size)
        if (what & 4) {
            const GLuint f = frame(&color, 1, none);
            const u32 kind = color.format >> 8 & 15;
            if (kind == 1 || kind == 3) { const GLint v[4] = {(GLint)c[0], (GLint)c[1], (GLint)c[2], (GLint)c[3]}; if (kind == 3) glClearNamedFramebufferiv(f, GL_COLOR, 0, v); else glClearNamedFramebufferuiv(f, GL_COLOR, 0, (const GLuint *)v); }
            else glClearNamedFramebufferfv(f, GL_COLOR, 0, c);
        }
        if (what & 3) {
            const GLuint f = frame(nullptr, 0, depth);
            const GLint s = stencil;
            const u32 b = pics[depth.picture].k.format & 63;
            if ((what & 3) == 3 && b != 5 && b != 14) glClearNamedFramebufferfi(f, GL_DEPTH_STENCIL, 0, z, stencil);
            else if (what & 1) glClearNamedFramebufferfv(f, GL_DEPTH, 0, &z);
            else if (b != 5 && b != 14) glClearNamedFramebufferiv(f, GL_STENCIL, 0, &s);
        }
    }
    void copy(const Drawing::To &a, const Drawing::To &b, u32 aw, u32 ah, u32 bw, u32 bh) override {
        const Pic &p = pics[a.picture], &q = pics[b.picture];
        if (aw == bw && ah == bh && p.f.in == q.f.in) return glCopyImageSubData(p.id, p.target, a.level, 0, 0, a.slice, q.id, q.target, b.level, 0, 0, b.slice, aw, ah, 1);
        const Drawing::To none{};
        glDisable(GL_SCISSOR_TEST), glColorMask(1, 1, 1, 1);
        if (p.k.depth_target != q.k.depth_target) return;
        if (p.k.depth_target) glBlitNamedFramebuffer(frame(nullptr, 0, a), frame(nullptr, 0, b), 0, 0, aw, ah, 0, 0, bw, bh, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        else glBlitNamedFramebuffer(frame(&a, 1, none), frame(&b, 1, none), 0, 0, aw, ah, 0, 0, bw, bh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    }
    u32 screen_w[2]{}, screen_h[2]{};
    GLuint screen_frame[2]{};
    bool screen_light[2]{};
    void scan(u32 which, const Drawing::To &a, u32 w, u32 h, bool light) override {
        Pic &s = screens[which];
        if (screen_w[which] != w || screen_h[which] != h || screen_light[which] != light) {
            if (s.id) glDeleteTextures(1, &s.id), glDeleteFramebuffers(1, &screen_frame[which]);
            screen_w[which] = w, screen_h[which] = h, screen_light[which] = light, glCreateTextures(GL_TEXTURE_2D, 1, &s.id), glTextureStorage2D(s.id, 1, light ? GL_SRGB8_ALPHA8 : GL_RGBA8, w, h);
            glCreateFramebuffers(1, &screen_frame[which]), glNamedFramebufferTexture(screen_frame[which], GL_COLOR_ATTACHMENT0, s.id, 0);
        }
        Drawing::To t = a;
        if ((t.format >> 8 & 15) == 4 && !light) t.format &= 63;  // (as it's kept: the screen turns it into light)
        const Drawing::To none{};
        glDisable(GL_SCISSOR_TEST), glColorMask(1, 1, 1, 1);
        glBlitNamedFramebuffer(frame(&t, 1, none), screen_frame[which], 0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    void swap() override { glFlush(); }

    // ---- a drawing
    GLuint sampler(const u32 *w, const float *border, bool shadow) {
        std::array<u32, 7> key{w[0], w[1], shadow};
        const u32 kind = w[0] >> 22 & 3;
        if (kind == 3) memcpy(&key[3], border, 16);
        const auto [f, made] = samplers.try_emplace(key, 0);
        if (!made) return f->second;
        glCreateSamplers(1, &f->second);
        const GLuint s = f->second;
        static const GLint k_wrap[8] = {GL_REPEAT, GL_MIRRORED_REPEAT, GL_CLAMP_TO_EDGE, GL_MIRROR_CLAMP_TO_EDGE, GL_CLAMP_TO_BORDER, GL_MIRROR_CLAMP_TO_EDGE, GL_CLAMP_TO_BORDER, GL_MIRROR_CLAMP_TO_EDGE};
        glSamplerParameteri(s, GL_TEXTURE_WRAP_S, k_wrap[w[0] & 7]), glSamplerParameteri(s, GL_TEXTURE_WRAP_T, k_wrap[w[0] >> 3 & 7]), glSamplerParameteri(s, GL_TEXTURE_WRAP_R, k_wrap[w[0] >> 6 & 7]);
        const u32 mag = w[0] >> 9 & 1, min = w[0] >> 12 & 1, mip = w[0] >> 17 & 3;
        glSamplerParameteri(s, GL_TEXTURE_MAG_FILTER, mag ? GL_LINEAR : GL_NEAREST);
        glSamplerParameteri(s, GL_TEXTURE_MIN_FILTER, mip == 0 ? (min ? GL_LINEAR : GL_NEAREST) : mip == 1 ? (min ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST) : min ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR);
        glSamplerParameterf(s, GL_TEXTURE_MIN_LOD, (w[1] & 0x3FF) / 64.f), glSamplerParameterf(s, GL_TEXTURE_MAX_LOD, (w[1] >> 10 & 0x3FF) / 64.f), glSamplerParameterf(s, GL_TEXTURE_LOD_BIAS, ((s32)w[1] >> 20) / 64.f);
        if ((w[0] >> 9 & 4) || (w[0] >> 12 & 4)) glSamplerParameterf(s, GL_TEXTURE_MAX_ANISOTROPY, 1 << (w[0] >> 19 & 7));
        if (shadow) glSamplerParameteri(s, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE), glSamplerParameteri(s, GL_TEXTURE_COMPARE_FUNC, GL_NEVER + (w[0] >> 26 & 7));
        const float fixed[3][4] = {{0, 0, 0, 0}, {0, 0, 0, 1}, {1, 1, 1, 1}};
        return glSamplerParameterfv(s, GL_TEXTURE_BORDER_COLOR, kind == 3 ? border : fixed[kind]), s;
    }
    void input(u32 k, const Drawing::Input &i) {
        static const struct { u8 n; GLenum type[2]; GLenum real; bool packed; } f[20] = {
            {1, {GL_UNSIGNED_BYTE, GL_BYTE}, 0, false}, {1, {GL_UNSIGNED_BYTE, GL_BYTE}, 0, false}, {1, {GL_UNSIGNED_SHORT, GL_SHORT}, 0, false}, {1, {}, GL_HALF_FLOAT, false}, {2, {GL_UNSIGNED_BYTE, GL_BYTE}, 0, false},
            {1, {GL_UNSIGNED_INT, GL_INT}, 0, false}, {1, {}, GL_FLOAT, false}, {2, {GL_UNSIGNED_SHORT, GL_SHORT}, 0, false}, {2, {}, GL_HALF_FLOAT, false}, {3, {}, GL_UNSIGNED_INT_10F_11F_11F_REV, true},
            {4, {GL_UNSIGNED_BYTE, GL_BYTE}, 0, false}, {4, {GL_UNSIGNED_INT_2_10_10_10_REV, GL_INT_2_10_10_10_REV}, 0, true}, {2, {GL_UNSIGNED_INT, GL_INT}, 0, false}, {2, {}, GL_FLOAT, false}, {4, {GL_UNSIGNED_SHORT, GL_SHORT}, 0, false},
            {4, {}, GL_HALF_FLOAT, false}, {3, {GL_UNSIGNED_INT, GL_INT}, 0, false}, {3, {}, GL_FLOAT, false}, {4, {GL_UNSIGNED_INT, GL_INT}, 0, false}, {4, {}, GL_FLOAT, false}};
        const u32 kind = i.format >> 8 & 15, which = std::min(19u, i.format & 63);
        const bool sign = kind & 2;
        const GLenum type = f[which].real ? f[which].real : f[which].type[sign];
        const u32 a = i.location & 15;
        glEnableVertexArrayAttrib(array, a), glVertexArrayAttribBinding(array, a, i.buffer);
        if (attribute_is_int(i.format)) glVertexArrayAttribIFormat(array, a, f[which].n, type, i.offset);
        else glVertexArrayAttribFormat(array, a, f[which].n, type, !(kind & 8), i.offset);
        (void)k;
    }
    void draw(const Drawing &d) override {
        const u32 *const r = d.chip->context;
        const GLuint f = frame(d.color, 8, d.depth);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, f);
        const auto real = [&](u32 k) { return std::bit_cast<float>(r[k]); };
        // where
        const float sx = real(R_VIEW), ox = real(R_VIEW + 1), sy = real(R_VIEW + 2), oy = real(R_VIEW + 3), sz = real(R_VIEW + 4), oz = real(R_VIEW + 5);
        glViewportIndexedf(0, ox - sx, oy - std::abs(sy), 2 * sx, 2 * std::abs(sy)), glDepthRangef(std::clamp(oz - sz, 0.f, 1.f), std::clamp(oz + sz, 0.f, 1.f));
        const u32 a = r[R_SCISSOR_TL], b = r[R_SCISSOR_BR], x0 = a & 0x7FFF, y0 = a >> 16 & 0x7FFF, x1 = std::min(b & 0x7FFF, d.width), y1 = std::min(b >> 16 & 0x7FFF, d.height);
        glEnable(GL_SCISSOR_TEST), glScissor(x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0);
        // colours
        const u32 control = r[R_COLOR_CONTROL], mask = r[R_TARGET_MASK] & r[R_SHADER_MASK];
        static const GLenum k_factor[32] = {GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR,
                                            GL_SRC_ALPHA_SATURATE, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_COLOR, GL_SRC1_COLOR, GL_ONE_MINUS_SRC1_COLOR, GL_SRC1_ALPHA,
                                            GL_ONE_MINUS_SRC1_ALPHA, GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA};
        static const GLenum k_op[8] = {GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_MIN, GL_MAX, GL_FUNC_REVERSE_SUBTRACT};
        const auto one_of = [&](u32 v) { return k_factor[v & 31] ? k_factor[v & 31] : (GLenum)((v & 31) == 0 ? GL_ZERO : GL_ONE); };
        for (u32 k = 0; k < 8; k++) if (d.color[k].picture) {
            const u32 m = mask >> (4 * k), bl = r[R_BLEND + (control >> 7 & 1 ? k : 0)];
            glColorMaski(k, m & 1, m >> 1 & 1, m >> 2 & 1, m >> 3 & 1);
            if (control >> (8 + k) & 1) {
                const bool apart = bl >> 29 & 1;
                glEnablei(GL_BLEND, k), glBlendFuncSeparatei(k, one_of(bl), one_of(bl >> 8), one_of(apart ? bl >> 16 : bl), one_of(apart ? bl >> 24 : bl >> 8)), glBlendEquationSeparatei(k, k_op[bl >> 5 & 7], k_op[(apart ? bl >> 21 : bl >> 5) & 7]);
            } else glDisablei(GL_BLEND, k);
        }
        glBlendColor(real(R_BLEND_COLOR), real(R_BLEND_COLOR + 1), real(R_BLEND_COLOR + 2), real(R_BLEND_COLOR + 3));
        // depth
        const u32 z = r[R_DEPTH_CONTROL];
        if (z & 2 && d.depth.picture) glEnable(GL_DEPTH_TEST), glDepthFunc(GL_NEVER + (z >> 4 & 7)), glDepthMask(z >> 2 & 1); else glDisable(GL_DEPTH_TEST);
        if (z & 1 && d.depth.picture) {
            static const GLenum k_do[8] = {GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP};
            const u32 front = r[R_STENCIL], back = z >> 7 & 1 ? r[R_STENCIL_BACK] : front, zb = z >> 7 & 1 ? z >> 20 : z >> 8;
            glEnable(GL_STENCIL_TEST);
            glStencilFuncSeparate(GL_FRONT, GL_NEVER + (z >> 8 & 7), front & 255, front >> 8 & 255), glStencilOpSeparate(GL_FRONT, k_do[z >> 11 & 7], k_do[z >> 17 & 7], k_do[z >> 14 & 7]), glStencilMaskSeparate(GL_FRONT, front >> 16 & 255);
            glStencilFuncSeparate(GL_BACK, GL_NEVER + (zb & 7), back & 255, back >> 8 & 255), glStencilOpSeparate(GL_BACK, k_do[zb >> 3 & 7], k_do[zb >> 9 & 7], k_do[zb >> 6 & 7]), glStencilMaskSeparate(GL_BACK, back >> 16 & 255);
        } else glDisable(GL_STENCIL_TEST);
        // faces
        const u32 m = r[R_SC_MODE];
        glFrontFace(m >> 2 & 1 ? GL_CW : GL_CCW);
        if (m & 3 && !d.rects) glEnable(GL_CULL_FACE), glCullFace((m & 3) == 3 ? GL_FRONT_AND_BACK : m & 1 ? GL_FRONT : GL_BACK); else glDisable(GL_CULL_FACE);
        static const GLenum k_fill[4] = {GL_POINT, GL_LINE, GL_FILL, GL_FILL};
        glPolygonMode(GL_FRONT_AND_BACK, m >> 3 & 3 ? k_fill[m >> 5 & 3] : GL_FILL);
        if (m >> 11 & 3) glEnable(GL_POLYGON_OFFSET_FILL), glPolygonOffset(real(R_OFFSET_FRONT) / 16, real(R_OFFSET_FRONT + 1)); else glDisable(GL_POLYGON_OFFSET_FILL);
        // what they read
        glUseProgramStages(pipeline, GL_VERTEX_SHADER_BIT, programs[d.programs[0]]), glUseProgramStages(pipeline, GL_FRAGMENT_SHADER_BIT, programs[d.programs[1]]), glUseProgramStages(pipeline, GL_GEOMETRY_SHADER_BIT, d.programs[2] ? programs[d.programs[2]] : d.rects ? programs[rects(r)] : 0);
        for (u32 n = 0; n < 3; n++) {
            const u32 blocks = n == 2 ? 40 : n * 16;
            for (u32 k = 0; k < 16; k++) if (d.block_mask[n] >> k & 1) glBindBufferRange(GL_UNIFORM_BUFFER, blocks + k, d.blocks[n][k].at.buffer, d.blocks[n][k].at.at, d.blocks[n][k].size);
            for (u32 k = 0; k < d.texture_count[n]; k++) {
                const auto &t = d.textures[n][k];
                glBindTextureUnit(n * 16 + k, t.view ? views[t.view].id : 0), glBindSampler(n * 16 + k, sampler(t.sampler, t.border, t.shadow));
            }
        }
        const float alpha[4] = {d.alpha, 1};
        glNamedBufferSubData(ours, 0, 16, alpha), glBindBufferBase(GL_UNIFORM_BUFFER, 32, ours);
        for (u32 k = 0; k < 16; k++) glDisableVertexArrayAttrib(array, k);
        for (u32 k = 0; k < d.input_count; k++) input(k, d.inputs[k]);
        for (u32 k = 0; k < 16; k++) if (d.buffer_mask >> k & 1) {
            glVertexArrayVertexBuffer(array, k, d.buffers[k].at.buffer, d.buffers[k].at.at, d.buffers[k].stride);
            bool each = false;
            for (u32 j = 0; j < d.input_count; j++) each |= d.inputs[j].buffer == k && d.inputs[j].instance;
            glVertexArrayBindingDivisor(array, k, each);
        }
        static const GLenum k_mode[20] = {GL_POINTS, GL_POINTS, GL_LINES, GL_LINE_STRIP, GL_TRIANGLES, GL_TRIANGLE_FAN, GL_TRIANGLE_STRIP, 0, 0, 0, GL_LINES_ADJACENCY, GL_LINE_STRIP_ADJACENCY, GL_TRIANGLES_ADJACENCY, GL_TRIANGLE_STRIP_ADJACENCY, 0, 0, 0, 0, GL_LINE_LOOP};
        const GLenum mode = k_mode[std::min(19u, d.mode)];
        if (mode == GL_POINTS) glPointSize(std::max(1.f, (r[R_POINT_SIZE] & 0xFFFF) / 8.f));
        static GLuint query;
        if (g_tell) { if (!query) glGenQueries(1, &query); glBeginQuery(GL_SAMPLES_PASSED, query); }
        if (d.index_size) glVertexArrayElementBuffer(array, d.indices.buffer), glDrawElementsInstancedBaseVertex(mode, d.count, d.index_size == 2 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT, (void *)(size_t)d.indices.at, d.instances, d.first);
        else glDrawArraysInstanced(mode, d.first, d.count, d.instances);
        if (g_tell) { GLuint n = 0; glEndQuery(GL_SAMPLES_PASSED), glGetQueryObjectuiv(query, GL_QUERY_RESULT, &n), fprintf(g_tell, "    %u pixels\n", n); }
        static u32 told;
        if (const GLenum e = glGetError(); e && told++ < 20) LOG("[painter] OpenGL says %x of a drawing (mode %x, %u, programs %u %u)\n", e, d.mode, d.count, d.programs[0], d.programs[1]);
    }
};
Gl *g_gl;
}  // namespace

Painter *new_gl_painter() { return g_gl = new Gl; }
bool gl_screen(u32 which, std::vector<u8> &rgb, u32 &w, u32 &h) {
    if (!g_gl || !g_gl->screens[which].id) return false;
    w = g_gl->screen_w[which], h = g_gl->screen_h[which], rgb.resize((size_t)w * h * 3);
    glGetTextureImage(g_gl->screens[which].id, 0, GL_RGB, GL_UNSIGNED_BYTE, (GLsizei)rgb.size(), rgb.data());
    return true;
}
bool gl_picture(u32 n, u32 slice, std::vector<u8> &rgba, u32 &w, u32 &h) {
    if (!g_gl || !g_gl->pics.contains(n)) return false;
    const auto &p = g_gl->pics[n];
    w = p.k.width, h = p.k.height, rgba.resize((size_t)w * h * 4);
    if (p.k.depth_target) {
        std::vector<float> z((size_t)w * h);
        glGetTextureSubImage(p.id, 0, 0, 0, slice, w, h, 1, GL_DEPTH_COMPONENT, GL_FLOAT, (GLsizei)(z.size() * 4), z.data());
        const auto [a, b] = std::minmax_element(z.begin(), z.end());
        const float low = *a, high = std::max(*b, low + 1e-9f);
        LOG("[look] picture %u, slice %u: depth from %g to %g\n", n, slice, low, *b);
        for (size_t k = 0; k < z.size(); k++) rgba[4 * k] = rgba[4 * k + 1] = rgba[4 * k + 2] = (u8)((z[k] - low) / (high - low) * 255), rgba[4 * k + 3] = 255;
        return !glGetError();
    }
    glGetTextureSubImage(p.id, 0, 0, 0, slice, w, h, 1, GL_RGBA, GL_UNSIGNED_BYTE, (GLsizei)rgba.size(), rgba.data());
    return !glGetError();
}
