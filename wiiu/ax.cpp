// Cafe's sound library, AX (snd_core): voices mixed every 3 ms into the buses of the television and of the GamePad, with the program's functions
// called in between, as the console does: first those of every frame, then those of its effects, then those of the final mix.
#include <algorithm>
#include <cmath>
#include <deque>

#include "ax.h"
#include "cafe.h"

Thread *system_thread(const char *name, void (*next)(Cpu &), u32 priority, u32 affinity);

namespace {
constexpr u32 VOICES = 96, RATE = 32000, FRAME = RATE * 3 / 1000, OUT = 144, BUSES = 4;
enum : u32 { TV, DRC, RMT };
constexpr u32 CHANNELS[2] = {6, 4};
struct Offsets { b16 kind, loops; b32 loop, end, now, data; };  // (kind: 0 ADPCM, 10: 16 bits, 25: 8 bits)
struct Voice { b32 index, state, volume, renderer, next, prev, next_callback, priority, callback, user, sync, a[2]; Offsets offsets; b32 callback_ex, reason; bf b[2]; };
static_assert(sizeof(Voice) == 0x58 && offsetof(Voice, offsets) == 0x34);
struct Mix { b16 volume; bs16 delta; };
struct Playing {
    bool taken = false;
    u32 ratio = 0x10000, fraction = 0, kind = 1, loops = 0;
    s16 coefs[16]{}, gain = 0;
    u16 scale = 0, loop_scale = 0;
    s32 h1 = 0, h2 = 0, loop_h1 = 0, loop_h2 = 0;
    s32 last[4]{};                    // the samples around where it is
    s32 volume = 0, change = 0;
    s32 mix[2][6][BUSES]{}, delta[2][6][BUSES]{};
    bool lpf = false, biquad = false;
    s32 lpf_a = 0x7FFF, lpf_b = 0, lpf_y = 0, b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
} g_playing[VOICES];
u32 g_voices;                         // where they are in the program's memory
Voice &voice(u32 k) { return at<Voice>(g_voices)[k]; }
Playing &of(const Voice *v) { return g_playing[v->index % VOICES]; }

struct Call { u32 fn, a, b, c; };
std::deque<Call> g_calls;
std::vector<u32> g_frame_calls;
struct Aux { u32 fn = 0, user = 0; } g_aux[2][3];
s32 g_aux_volume[2][3] = {{0x8000, 0x8000, 0x8000}, {0x8000, 0x8000, 0x8000}};
u32 g_final[3], g_stage;
u32 g_loud[2] = {0x8000, 0x8000};      // each device's volume, of all that's heard
bool g_after[2] = {};                 // the final mix comes before the change of rate
u64 g_next;
s32 g_bus[2][BUSES][6][FRAME];
u32 g_guest;                          // the buffers its functions get, and how they're told of them

// ---- voices
s32 sample(Voice &v, Playing &p) {    // the next one, and on
    Offsets &o = v.offsets;
    u32 at0 = o.now;
    const u32 data = o.data;
    const auto two = [&] { return *at<u8>(data + ((s32)at0 >> 1)); };  // (a stream's other half can be before the voice's data: a place less than 0)
    s32 s = 0;
    switch (o.kind) {
        case 0: {
            if (!(at0 & 15)) p.scale = two(), at0 += 2;
            const u8 b = two();
            const s32 n = (s32)((at0 & 1 ? b & 15 : b >> 4) << 28) >> 28, c = p.scale >> 4 & 7;
            s = std::clamp((n * (1 << (p.scale & 15)) * 2048 + 1024 + p.coefs[2 * c] * p.h1 + p.coefs[2 * c + 1] * p.h2) >> 11, -32768, 32767);
            p.h2 = p.h1, p.h1 = s;
            break;
        }
        case 10: s = *at<bs16>(data + 2 * at0); break;
        case 25: s = *at<s8>(data + at0) * 256; break;
    }
    if (at0 == o.end) {
        if (o.loops) { at0 = o.loop, p.loops++; if (!o.kind) p.scale = p.loop_scale, p.h1 = p.loop_h1, p.h2 = p.loop_h2; }
        else return v.state = 0, o.now = at0, s;
    } else at0++;
    return o.now = at0, s;
}
void render(Voice &v, Playing &p) {
    s32 out[FRAME]{};
    for (u32 k = 0; k < FRAME; k++) {
        if (!v.state) break;
        if (!p.kind) { out[k] = sample(v, p); continue; }  // (no change of rate)
        p.fraction += p.ratio;
        for (; p.fraction >= 0x10000 && v.state; p.fraction -= 0x10000) p.last[0] = p.last[1], p.last[1] = p.last[2], p.last[2] = p.last[3], p.last[3] = sample(v, p);
        p.fraction &= 0xFFFF;
        const s32 a = p.last[2], b = p.last[3];
        out[k] = a + (s32)((s64)(b - a) * p.fraction >> 16);
    }
    if (p.lpf) for (s32 &s : out) s = p.lpf_y = std::clamp((s * p.lpf_a + p.lpf_y * p.lpf_b) >> 15, -32768, 32767);
    if (p.biquad) for (s32 &s : out) {
        const s32 y = std::clamp((s32)(((s64)p.b0 * s + (s64)p.b1 * p.x1 + (s64)p.b2 * p.x2 + (s64)p.a1 * p.y1 + (s64)p.a2 * p.y2) >> 14), -32768, 32767);
        p.x2 = p.x1, p.x1 = s, p.y2 = p.y1, p.y1 = y, s = y;
    }
    for (s32 &s : out) s = (s32)((s64)s * p.volume >> 15), p.volume = std::clamp(p.volume + p.change, 0, 0xFFFF);
    for (u32 d = 0; d < 2; d++) for (u32 c = 0; c < CHANNELS[d]; c++) for (u32 b = 0; b < BUSES; b++) {
        s32 &m = p.mix[d][c][b], change = p.delta[d][c][b];
        if (!m && !change) continue;
        s32 *const to = g_bus[d][b][c];
        for (u32 k = 0; k < FRAME; k++) to[k] += (s32)((s64)out[k] * m >> 15), m = std::clamp(m + change, 0, 0xFFFF);
    }
}

// ---- a frame, by steps: each may leave functions of the program to be called before the next
u32 pointers(u32 at0, u32 samples, u32 channels, u32 each) { for (u32 c = 0; c < channels; c++) at<b32>(at0)[c] = samples + c * each; return at0; }
constexpr u32 LISTS = 0x400, SAMPLES = OUT * 4 * 6;  // of one bus
u32 buffer(u32 device, u32 bus) { return g_guest + LISTS + (device * BUSES + bus) * SAMPLES; }
void up_rate(const s32 *from, s32 *to, s32 &last) {  // 32 kHz to 48: two become three
    for (u32 k = 0; k < FRAME; k += 2) {
        const s32 a = last, b = from[k], c = from[k + 1];
        *to++ = a + (b - a) * 2 / 3, *to++ = b + (c - b) / 3, *to++ = c, last = c;
    }
}
s32 g_last[2][6];
void step() {
    switch (g_stage) {
        case 0:
            for (u32 f : g_frame_calls) g_calls.push_back({f});
            break;
        case 1:
            memset(g_bus, 0, sizeof g_bus);
            for (u32 k = 0; k < VOICES; k++) if (g_playing[k].taken && voice(k).state == 1) render(voice(k), g_playing[k]);
            for (u32 d = 0; d < 2; d++) for (u32 b = 0; b < 3; b++) if (const Aux &x = g_aux[d][b]; x.fn) {
                const u32 at0 = buffer(d, b + 1), info = g_guest + 0x200;
                for (u32 c = 0; c < CHANNELS[d]; c++) for (u32 k = 0; k < FRAME; k++) at<bs32>(at0 + c * FRAME * 4)[k] = g_bus[d][b + 1][c][k];
                at<b32>(info + 8 * d)[0] = CHANNELS[d], at<b32>(info + 8 * d)[1] = FRAME;
                g_calls.push_back({x.fn, pointers(g_guest + (d * BUSES + b) * 32, at0, CHANNELS[d], FRAME * 4), x.user, info + 8 * d});
            }
            break;
        case 2:
            for (u32 d = 0; d < 2; d++) {
                const u32 at0 = buffer(d, 0), n = g_after[d] ? FRAME : OUT;
                for (u32 c = 0; c < CHANNELS[d]; c++) {
                    s32 *const m = g_bus[d][0][c];
                    for (u32 b = 0; b < 3; b++) if (g_aux[d][b].fn) for (u32 k = 0; k < FRAME; k++) m[k] += (s32)((s64)at<bs32>(buffer(d, b + 1) + c * FRAME * 4)[k] * g_aux_volume[d][b] >> 15);
                    s32 wide[OUT];
                    if (!g_after[d]) up_rate(m, wide, g_last[d][c]);
                    for (u32 k = 0; k < n; k++) at<bs32>(at0 + c * n * 4)[k] = g_after[d] ? m[k] : wide[k];
                }
                if (g_final[d]) {
                    struct Final { b32 data; b16 channels, samples, devices, out; };
                    const u32 info = g_guest + 0x240 + 16 * d;
                    Final &f = *at<Final>(info);
                    f.data = pointers(g_guest + (d * BUSES + 3) * 32, at0, CHANNELS[d], n * 4), f.channels = f.out = CHANNELS[d], f.samples = n, f.devices = 1;
                    g_calls.push_back({g_final[d], info});
                }
            }
            break;
        case 3:
            for (u32 d = 0; d < 2; d++) {
                const u32 n = g_after[d] ? FRAME : OUT, at0 = buffer(d, 0);
                s32 both[2][OUT];
                for (u32 side = 0; side < 2; side++) {
                    s32 m[OUT];
                    for (u32 k = 0; k < n; k++) {  // left and right, those behind, and what's in the middle
                        s32 v = at<bs32>(at0 + side * n * 4)[k] + (s32)at<bs32>(at0 + (side + 2) * n * 4)[k] * 181 / 256;
                        if (d == TV) v += (s32)at<bs32>(at0 + 4 * n * 4)[k] * 181 / 256;
                        m[k] = (s64)v * g_loud[d] >> 15;
                    }
                    if (g_after[d]) up_rate(m, both[side], g_last[d][side]);
                    else memcpy(both[side], m, sizeof m);
                }
                s16 out[2 * OUT];
                for (u32 k = 0; k < OUT; k++) for (u32 side = 0; side < 2; side++) out[2 * k + side] = std::clamp(both[side][k], -32768, 32767);
                sound_out(d, out, OUT);
            }
            break;
    }
    g_stage = (g_stage + 1) % 4;
}
void ax_next(Cpu &c) {
    while (g_calls.empty()) {
        if (!g_stage) {
            const u64 t = now();
            if (g_next > t) return wait(0xA0000001, g_next);
            g_next = std::max(g_next + ms(3), t > ms(60) ? t - ms(60) : 0);
        }
        step();
    }
    g_now->late = false;
    const Call x = g_calls.front();
    g_calls.pop_front();
    c.gpr[0] = x.fn, c.gpr[3] = x.a, c.gpr[4] = x.b, c.gpr[5] = x.c;
}

// ---- its functions
void AXInit() {
    static bool done;
    if (done) return;
    done = true, g_guest = system_alloc(LISTS + 2 * BUSES * SAMPLES), g_next = now() + ms(3), system_thread("sound", ax_next, 1, 1 << g_now->core);
}
Voice *AXAcquireVoiceEx(u32 priority, u32 callback, u32 user) {
    Voice *v = nullptr;
    for (u32 k = 0; k < VOICES && !v; k++) if (!g_playing[k].taken) v = &voice(k);
    if (!v) {  // someone else's, who's told
        for (u32 k = 0; k < VOICES; k++) if (voice(k).priority < priority && (!v || voice(k).priority < v->priority)) v = &voice(k);
        if (!v) return nullptr;
        if (v->callback_ex) g_calls.push_back({v->callback_ex, ea(v), v->user, 2});
    }
    const u32 index = v->index;
    memset(v, 0, sizeof *v), v->index = index, v->priority = priority, v->callback_ex = callback, v->user = user, g_playing[index] = {}, g_playing[index].taken = true;
    return v;
}
void AXFreeVoice(Voice *v) { v->state = 0, v->priority = 0, of(v).taken = false; }
void AXSetVoiceState(Voice *v, u32 s) { v->state = s; }
void AXSetVoicePriority(Voice *v, u32 p) { v->priority = p; }
void AXSetVoiceVe(Voice *v, const Mix *m) { of(v).volume = m->volume, of(v).change = m->delta, v->volume = m->volume; }
void AXSetVoiceVeDelta(Voice *v, s32 d) { of(v).change = (s16)d; }
void AXSetVoiceSrc(Voice *v, const b16 *s) { Playing &p = of(v); p.ratio = s[0] << 16 | s[1], p.fraction = s[2]; for (u32 k = 0; k < 4; k++) p.last[k] = (s16)(u16)s[3 + k]; }
u32 AXSetVoiceSrcRatio(Voice *v, float r) { of(v).ratio = (u32)std::clamp(r * 65536.f, 0.f, 4e9f); return 0; }
void AXSetVoiceSrcType(Voice *v, u32 t) { of(v).kind = t; }
void AXSetVoiceOffsets(Voice *v, const Offsets *o) { v->offsets = *o; }
void AXGetVoiceOffsets(Voice *v, Offsets *o) { *o = v->offsets; }
u32 AXCheckVoiceOffsets(const Offsets *) { return 1; }
void AXSetVoiceLoop(Voice *v, u32 on) { v->offsets.loops = on; }
void relative(Voice *v, b32 &to, u32 offset, u32 data) {  // a place given from other data than the voice's
    const u32 kind = v->offsets.kind, away = data - v->offsets.data;
    to = offset + (kind == 0 ? away * 2 : kind == 10 ? (u32)((s32)away / 2) : away);
}
void AXSetVoiceLoopOffsetEx(Voice *v, u32 offset, u32 data) { relative(v, v->offsets.loop, offset, data); }
void AXSetVoiceEndOffsetEx(Voice *v, u32 offset, u32 data) { relative(v, v->offsets.end, offset, data); }
void AXGetVoiceCurrentOffsetEx(Voice *v, b32 *to, u32 data) {
    const u32 kind = v->offsets.kind, away = v->offsets.data - data;
    *to = v->offsets.now + (kind == 0 ? away * 2 : kind == 10 ? (u32)((s32)away / 2) : away);
}
u32 AXGetVoiceLoopCount(Voice *v) { return of(v).loops; }
void AXSetVoiceAdpcm(Voice *v, const b16 *a) { Playing &p = of(v); for (u32 k = 0; k < 16; k++) p.coefs[k] = (s16)(u16)a[k]; p.gain = (s16)(u16)a[16], p.scale = a[17], p.h1 = (s16)(u16)a[18], p.h2 = (s16)(u16)a[19]; }
void AXSetVoiceAdpcmLoop(Voice *v, const b16 *a) { Playing &p = of(v); p.loop_scale = a[0], p.loop_h1 = (s16)(u16)a[1], p.loop_h2 = (s16)(u16)a[2]; }
u32 AXSetVoiceDeviceMix(Voice *v, u32 device, u32 which, const Mix *m) {
    if (device > DRC || which) return 0;
    Playing &p = of(v);
    for (u32 c = 0; c < CHANNELS[device]; c++) for (u32 b = 0; b < BUSES; b++) p.mix[device][c][b] = m[c * BUSES + b].volume, p.delta[device][c][b] = m[c * BUSES + b].delta;
    return 0;
}
void AXSetVoiceLpf(Voice *v, const b16 *l) { Playing &p = of(v); p.lpf = l[0] == 1, p.lpf_y = (s16)(u16)l[1], p.lpf_a = (s16)(u16)l[2], p.lpf_b = (s16)(u16)l[3]; }
void AXSetVoiceLpfCoefs(Voice *v, u32 a, u32 b) { of(v).lpf_a = (s16)a, of(v).lpf_b = (s16)b; }
void AXComputeLpfCoefs(u32 f, b16 *a, b16 *b) {
    const double x = 2 - std::cos(2 * M_PI * (f & 0xFFFF) / RATE), y = x - std::sqrt(x * x - 1);
    *b = (u16)(s32)(y * 32768), *a = (u16)(32768 - (s32)(y * 32768));
}
void AXSetVoiceBiquad(Voice *v, const b16 *l) {
    Playing &p = of(v);
    const auto s = [&](u32 k) { return (s32)(s16)(u16)l[k]; };
    p.biquad = l[0] != 0, p.x1 = s(1), p.x2 = s(2), p.y1 = s(3), p.y2 = s(4), p.b0 = s(5), p.b1 = s(6), p.b2 = s(7), p.a1 = s(8), p.a2 = s(9);
}
void AXSetVoiceBiquadCoefs(Voice *v, u32 b0, u32 b1, u32 b2, u32 a1, u32 a2) { Playing &p = of(v); p.b0 = (s16)b0, p.b1 = (s16)b1, p.b2 = (s16)b2, p.a1 = (s16)a1, p.a2 = (s16)a2; }
u32 AXRegisterAppFrameCallback(u32 f) { if (std::find(g_frame_calls.begin(), g_frame_calls.end(), f) == g_frame_calls.end()) g_frame_calls.push_back(f); return 0; }
u32 AXDeregisterAppFrameCallback(u32 f) { return std::erase(g_frame_calls, f), 0; }
void AXRegisterFrameCallback(u32 f) { g_frame_calls.assign(f ? 1 : 0, f); }
u32 AXRegisterCallback(u32 f) { const u32 was = g_frame_calls.empty() ? 0 : g_frame_calls.front(); return AXRegisterFrameCallback(f), was; }  // (the older library's: whoever sets one calls the one before)
u32 AXRegisterAuxCallback(u32 device, u32 which, u32 bus, u32 f, u32 user) { if (device < 2 && !which && bus < 3) g_aux[device][bus] = {f, user}; return 0; }
u32 AXGetAuxCallback(u32 device, u32 which, u32 bus, b32 *f, b32 *user) {
    const Aux x = device < 2 && !which && bus < 3 ? g_aux[device][bus] : Aux{};
    if (f) *f = x.fn;
    if (user) *user = x.user;
    return 0;
}
u32 AXSetAuxReturnVolume(u32 device, u32 which, u32 bus, u32 v) { if (device < 2 && !which && bus < 3) g_aux_volume[device][bus] = v & 0xFFFF; return 0; }
u32 AXRegisterDeviceFinalMixCallback(u32 device, u32 f) { if (device < 3) g_final[device] = f; return 0; }
u32 AXGetDeviceFinalMixCallback(u32 device, b32 *f) { return *f = device < 3 ? g_final[device] : 0, 0; }
u32 AXSetDeviceVolume(u32 device, u32 which, u32 v) { if (device < 2 && !which) g_loud[device] = v & 0xFFFF; return 0; }
u32 AXSetDeviceUpsampleStage(u32 device, u32 stage) { if (device < 2) g_after[device] = stage == 1; return 0; }
u32 AXGetDeviceMode(u32, b32 *mode) { return *mode = 0, 0; }
u32 AXGetSwapProfile(u32, u32) { return 0; }
// A sound's file header, as the console's tools write it: what's to be made begins at its `now`, by numbers of 4 bits. (It's left as it was: programs move it themselves)
struct Adpcm { b32 samples, nibbles, rate; b16 loops, format; b32 from, to, now; b16 pairs[16], gain, scale, last[2], rest[14]; };
static_assert(sizeof(Adpcm) == 96);
void AXDecodeAdpcmData(const u8 *from, const Adpcm *a, u32 n, bs16 *to) {
    s32 h1 = (s16)(u16)a->last[0], h2 = (s16)(u16)a->last[1];
    u32 scale = a->scale;
    for (u32 k = 0, at0 = a->now; k < n; k++, at0++) {
        if (!(at0 & 15)) scale = from[at0 / 2], at0 += 2;
        const s32 v = (s32)((at0 & 1 ? from[at0 / 2] & 15 : from[at0 / 2] >> 4) << 28) >> 28, c = scale >> 4 & 7;
        const s32 s = std::clamp((v * (1 << (scale & 15)) * 2048 + 1024 + (s16)(u16)a->pairs[2 * c] * h1 + (s16)(u16)a->pairs[2 * c + 1] * h2) >> 11, -32768, 32767);
        h2 = h1, h1 = s, to[k] = s;
    }
}
u32 zero() { return 0; }
u32 one() { return 1; }

const Export k_list[] = {
    OURS(AXInit), NAMED("AXInitWithParams", AXInit), NAMED("AXIsInit", one), NAMED("AXQuit", zero), OURS(AXAcquireVoiceEx), OURS(AXFreeVoice), OURS(AXSetVoiceState), OURS(AXSetVoicePriority),
    OURS(AXSetVoiceVe), OURS(AXSetVoiceVeDelta), OURS(AXSetVoiceSrc), OURS(AXSetVoiceSrcRatio), OURS(AXSetVoiceSrcType), OURS(AXSetVoiceOffsets), OURS(AXCheckVoiceOffsets), OURS(AXGetVoiceOffsets), OURS(AXSetVoiceLoop),
    OURS(AXSetVoiceLoopOffsetEx), OURS(AXSetVoiceEndOffsetEx), OURS(AXGetVoiceCurrentOffsetEx), OURS(AXGetVoiceLoopCount), OURS(AXSetVoiceAdpcm), OURS(AXSetVoiceAdpcmLoop),
    OURS(AXSetVoiceDeviceMix), OURS(AXSetVoiceLpf), OURS(AXSetVoiceLpfCoefs), OURS(AXComputeLpfCoefs), OURS(AXSetVoiceBiquad), OURS(AXSetVoiceBiquadCoefs), OURS(AXRegisterAppFrameCallback),
    OURS(AXDeregisterAppFrameCallback), OURS(AXRegisterFrameCallback), OURS(AXRegisterAuxCallback), OURS(AXSetAuxReturnVolume), OURS(AXRegisterDeviceFinalMixCallback),
    OURS(AXGetDeviceFinalMixCallback), OURS(AXSetDeviceUpsampleStage), OURS(AXSetDeviceVolume), OURS(AXGetDeviceMode), OURS(AXGetSwapProfile), OURS(AXDecodeAdpcmData), NAMED("AXSetVoiceType", zero),
    NAMED("AXSetVoiceMixerSelect", zero), NAMED("AXSetDefaultMixerSelect", zero), NAMED("AXSetDeviceLinearUpsampler", zero), NAMED("AXSetDeviceCompressor", zero), NAMED("AXSetDRCVSMode", zero),
    NAMED("AXSetDRCVSLC", zero), NAMED("AXSetDRCVSSpeakerPosition", zero), NAMED("AXSetDRCVSSurroundDepth", zero), NAMED("AXSetDRCVSDownmixBalance", zero),
    NAMED("AXSetDRCVSSurroundLevelGain", zero), NAMED("AXSetDRCVSOutputGain", zero), NAMED("AXInitProfile", zero), NAMED("AXUserBegin", zero), NAMED("AXUserEnd", zero),
    NAMED("AXUserIsProtected", zero), NAMED("AXVoiceBegin", zero), NAMED("AXVoiceEnd", zero), NAMED("AXSetVoiceRmtOn", zero), NAMED("AXSetVoiceRmtIIR", zero), NAMED("AXSetVoiceRmtIIRCoefs", zero),
    NAMED("AXRmtGetSamplesLeft", zero), NAMED("AXRmtGetSamples", zero), NAMED("AXRmtAdvancePtr", zero), NAMED("DRCVS_SetOutputMode", zero), NAMED("DRCVS_Process", zero),
    OURS(AXRegisterCallback), NAMED("AXPrepareEfxData", zero), NAMED("AIGetDMALength", zero), NAMED("AIGetDMAStartAddr", zero), NAMED("AI2GetDMALength", zero),
    NAMED("AI2GetDMAStartAddr", zero), OURS(AXGetAuxCallback), NAMED("AXRegisterExceedCallback", zero),
};
const Joins joins("snd_core", k_list), too("sndcore2", k_list);

// ---- the effects library: reverbs, delays, chorus. None is made yet: what's sent to one comes back as silence, so that it isn't heard twice
void quiet(const b32 *channels, u32 n) { for (u32 c = 0; c < n; c++) if (channels[c]) memset(at<u8>(channels[c]), 0, 4 * FRAME); }
void effect(const b32 *channels) { quiet(channels, 4); }           // (left, right and those behind, as a bus's callback is given them)
void effect_of_three(const b32 *channels) { quiet(channels, 3); }  // the newer ones: left, right and around
u32 room_for() { return 64; }
u32 g_hooks[2];
void AXFXSetHooks(u32 alloc, u32 free) { g_hooks[0] = alloc, g_hooks[1] = free; }
void AXFXGetHooks(b32 *alloc, b32 *free) { *alloc = g_hooks[0], *free = g_hooks[1]; }
#define EFFECT(name) NAMED("AXFX" name "GetMemSize", room_for), NAMED("AXFX" name "Init", one), NAMED("AXFX" name "Settings", one), NAMED("AXFX" name "SettingsUpdate", one), \
                     NAMED("AXFX" name "Shutdown", zero), NAMED("AXFX" name "Callback", effect), NAMED("AXFX" name "ExpGetMemSize", room_for), NAMED("AXFX" name "ExpInit", one), NAMED("AXFX" name "ExpSettings", one), \
                     NAMED("AXFX" name "ExpSettingsUpdate", one), NAMED("AXFX" name "ExpShutdown", zero), NAMED("AXFX" name "ExpCallback", effect_of_three)
const Export k_effects[] = {
    OURS(AXFXSetHooks), OURS(AXFXGetHooks), EFFECT("ReverbHi"), EFFECT("ReverbStd"), EFFECT("Delay"),
    EFFECT("Chorus"),
};
const Joins effects("snd_user", k_effects), effects2("snduser2", k_effects);
}  // namespace

void ax_start() {
    g_voices = system_alloc(VOICES * sizeof(Voice));
    for (u32 k = 0; k < VOICES; k++) voice(k).index = k;
}
