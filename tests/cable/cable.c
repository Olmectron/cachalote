// A GameCube program for the controller port with a Game Boy Advance on it: waits for one with no cartridge on port 2, sends it a program the way
// the consoles' library does (its key made by the sound processor), and then asks it things without end and shows how it goes.
// By devkitPPC and libogc: tests/cable/build.sh
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "gba_bin.h"  // the Advance's program: gba_bin, gba_bin_size (Toronja Loader's port/gba/pc/joy_test.s)

static volatile u16 *const dsp = (u16 *)0xCC005000;
static u8 out[32] ATTRIBUTE_ALIGN(32), in[32] ATTRIBUTE_ALIGN(32);
static volatile s32 answered;
static volatile u32 how;
static void done(s32 chan, u32 type) { how = type, answered = 1; }
static int ask(int out_n, int in_n) {
    answered = 0;
    while (!SI_Transfer(1, out, out_n, in, in_n, done, 0)) {}
    while (!answered) {}
    return !(how & 0xF);
}
static int give(u32 w) { out[0] = 0x15, out[1] = w, out[2] = w >> 8, out[3] = w >> 16, out[4] = w >> 24; return ask(5, 1); }
static int take(u32 *w) { out[0] = 0x14; const int ok = ask(1, 5); *w = in[0] | in[1] << 8 | in[2] << 16 | (u32)in[3] << 24; return ok; }

static void mail(u32 m) { dsp[0] = m >> 16, dsp[1] = m; while (dsp[0] & 0x8000) {} }
static u32 heard(void) {
    const u64 t = gettime();
    while (!(dsp[2] & 0x8000)) if (diff_msec(t, gettime()) > 500) return 0;
    const u32 h = dsp[2];
    return h << 16 | dsp[3];
}
static u16 program[32] ATTRIBUTE_ALIGN(32) = {0, 0xABBA};  // (what's looked for in it. A real console would run it: not there)
static u32 param[16] ATTRIBUTE_ALIGN(32), keys[8] ATTRIBUTE_ALIGN(32);
static int make_keys(u32 word, u32 size) {
    param[0] = __builtin_bswap32(word), param[1] = 3, param[2] = 2, param[3] = size, param[4] = MEM_VIRTUAL_TO_PHYSICAL(keys);
    DCFlushRange(param, sizeof param), DCFlushRange(program, sizeof program), DCInvalidateRange(keys, sizeof keys);
    dsp[5] = 0x0804, dsp[5] = 0x0805, dsp[5] = 0x0800;
    u32 m = heard();
    if (m != 0x8071FEED) return printf("the sound processor says %08x\n", m), 0;
    mail(0x80F3A001), mail(MEM_VIRTUAL_TO_PHYSICAL(program)), mail(0x80F3A002), mail(sizeof program), mail(0x80F3C002), mail(0), mail(0x80F3B002), mail(0), mail(0x80F3D001), mail(0x10);
    if ((m = heard()) != 0xDCD10000) return printf("its program says %08x\n", m), 0;
    mail(0xABBA0000), mail(MEM_VIRTUAL_TO_PHYSICAL(param));
    if ((m = heard()) != 0xDCD10003) return printf("its program says %08x at the end\n", m), 0;
    DCInvalidateRange(keys, sizeof keys);
    return 1;
}

int main(void) {
    VIDEO_Init();
    GXRModeObj *mode = VIDEO_GetPreferredMode(NULL);
    void *fb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
    console_init(fb, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(mode), VIDEO_SetNextFramebuffer(fb), VIDEO_SetBlack(FALSE), VIDEO_Flush(), VIDEO_WaitVSync();
    printf("\n\n  The cable: a Game Boy Advance on port 2\n\n");
    const u32 size = (gba_bin_size + 7) & ~7;
    u32 step = 0, w, key = 0, at = 0, seen = 0, good = 0, wrong = 0, silent = 0, fields = 0, second = 0, before = 0;
    u64 began = 0;
    for (;;) {
        VIDEO_WaitVSync(), fields++;
        const u64 t = gettime();
        while (diff_usec(t, gettime()) < 12000) {
            if (step == 0) {
                out[0] = 0;
                if (!ask(1, 3) || in[1] != 4 || !(in[2] & 0x10)) break;
                printf("  one is there and ready\n"), step = 1, began = gettime();
            } else if (step == 1) {
                if (!take(&w)) break;
                if (!make_keys(w, size)) { step = 9; break; }
                key = keys[0], give(__builtin_bswap32(keys[1])), step = 2, at = 0;
            } else if (step == 2) {
                u8 b[4] = {0};
                memcpy(b, gba_bin + at, at + 4 <= gba_bin_size ? 4 : gba_bin_size - at);
                w = b[0] | b[1] << 8 | b[2] << 16 | (u32)b[3] << 24;
                if (at >= 0xC0) key = key * 0x6177614B + 1, w ^= key ^ (0u - (at + 0x02000000)) ^ 0x20796220;
                if (!give(w)) { printf("  it left while it was sent\n"), step = 0; break; }
                if ((at += 4) == size) step = 3;
            } else if (step == 3) {
                give(0x12345678), take(&w), step = 4;
                printf("  %u bytes sent in %u ms\n\n", size, (u32)diff_msec(began, gettime()));
            } else if (step == 4) {
                if (!give(++seen)) { if (++silent > 300) { printf("\n  it left\n"), step = 0, silent = 0; break; } continue; }
                usleep(100);
                if (!take(&w)) { silent++; continue; }
                silent = 0;
                if ((w & 0xFFFF) == (seen & 0xFFFF) + 1) good++;
                else wrong++;
            } else break;
        }
        if (step == 4 && fields - second >= 60) second = fields, printf("\r  %u right (%u a field), %u wrong; its buttons %03x   ", good, (good - before) / 60, wrong, (w >> 16) & 0x3FF), before = good;
    }
}
