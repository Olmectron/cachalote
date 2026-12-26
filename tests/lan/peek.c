// A program that reads pixels back and goes on by them: a triangle turns by what's seen under some points, so two consoles that drew it their own way
// (another size) would part at once. tests/together.sh with another --scale on each: bash tests/lan/build.sh OUT.dol peek
#include <gccore.h>
#include <malloc.h>
#include <math.h>
#include <string.h>

u32 seen[4096];  // (it's in the memory that's compared)
int main(void) {
    VIDEO_Init();
    GXRModeObj *m = VIDEO_GetPreferredMode(NULL);
    void *fb[2] = {MEM_K0_TO_K1(SYS_AllocateFramebuffer(m)), MEM_K0_TO_K1(SYS_AllocateFramebuffer(m))};
    VIDEO_Configure(m), VIDEO_SetNextFramebuffer(fb[0]), VIDEO_SetBlack(FALSE), VIDEO_Flush(), VIDEO_WaitVSync();
    void *fifo = MEM_K0_TO_K1(memalign(32, 256 << 10));
    memset(fifo, 0, 256 << 10), GX_Init(fifo, 256 << 10);
    GX_SetCopyClear((GXColor){0, 0, 64, 255}, 0x00FFFFFF), GX_SetViewport(0, 0, m->fbWidth, m->efbHeight, 0, 1), GX_SetScissor(0, 0, m->fbWidth, m->efbHeight);
    GX_SetDispCopySrc(0, 0, m->fbWidth, m->efbHeight), GX_SetDispCopyDst(m->fbWidth, m->xfbHeight), GX_SetDispCopyYScale((f32)m->xfbHeight / m->efbHeight);
    GX_ClearVtxDesc(), GX_SetVtxDesc(GX_VA_POS, GX_DIRECT), GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0), GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetNumChans(1), GX_SetNumTexGens(0), GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0), GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
    GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE), GX_SetCullMode(GX_CULL_NONE);
    Mtx44 p;
    Mtx v;
    guOrtho(p, 1, -1, -1, 1, 0, 10), GX_LoadProjectionMtx(p, GX_ORTHOGRAPHIC), guMtxIdentity(v), guMtxTrans(v, 0, 0, -5), GX_LoadPosMtxImm(v, GX_PNMTX0);
    float turn = 0;
    for (u32 n = 0;; n++) {
        GX_Begin(GX_TRIANGLES, GX_VTXFMT0, 3);
        for (int k = 0; k < 3; k++) GX_Position3f32(0.8f * cosf(turn + k * 2.0944f), 0.8f * sinf(turn + k * 2.0944f), k), GX_Color4u8(k == 0 ? 255 : 0, k == 1 ? 255 : 0, k == 2 ? 255 : 0, 255);
        GX_End();
        GX_DrawDone();
        u32 sum = 0;
        for (int k = 0; k < 12; k++) {
            GXColor c;
            u32 z;
            GX_PeekARGB(80 + 40 * k, 200 + 7 * k, &c), GX_PeekZ(80 + 40 * k, 200 + 7 * k, &z);
            sum = sum * 31 + (c.r << 16 | c.g << 8 | c.b), sum = sum * 31 + z;
        }
        seen[n % 4096] = sum, turn += 0.01f + (sum & 255) / 4096.0f;
        GX_CopyDisp(fb[n & 1], GX_TRUE), GX_DrawDone(), VIDEO_SetNextFramebuffer(fb[n & 1]), VIDEO_Flush(), VIDEO_WaitVSync();
    }
}
