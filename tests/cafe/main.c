// A Wii U program that asks its system for things games at hand never do, and says of each whether it was as it should: build.py makes it with devkitPro's wut, and runs it.
// Each line of its report is "ok NAME" or "WRONG NAME: what came". The pictures are looked at by build.py, by their colors.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <coreinit/alarm.h>
#include <coreinit/cache.h>
#include <coreinit/condition.h>
#include <coreinit/coroutine.h>
#include <coreinit/debug.h>
#include <coreinit/dynload.h>
#include <coreinit/event.h>
#include <coreinit/exit.h>
#include <coreinit/fastcondition.h>
#include <coreinit/fastmutex.h>
#include <coreinit/filesystem.h>
#include <coreinit/memblockheap.h>
#include <coreinit/memdefaultheap.h>
#include <coreinit/memexpheap.h>
#include <coreinit/memfrmheap.h>
#include <coreinit/memheap.h>
#include <coreinit/memlist.h>
#include <coreinit/memunitheap.h>
#include <coreinit/messagequeue.h>
#include <coreinit/mutex.h>
#include <coreinit/semaphore.h>
#include <coreinit/systeminfo.h>
#include <coreinit/taskqueue.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <coreinit/title.h>
#include <gx2/clear.h>
#include <gx2/display.h>
#include <gx2/draw.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/sampler.h>
#include <gx2/shaders.h>
#include <gx2/state.h>
#include <gx2/surface.h>
#include <gx2/texture.h>
#include <gx2/utils.h>
#include <nn/save.h>
#include <nn/temp.h>
#include <nsysnet/_socket.h>
#include <padscore/kpad.h>
#include <sndcore2/core.h>
#include <sndcore2/device.h>
#include <sndcore2/voice.h>
#include <vpad/input.h>
#include <whb/gfx.h>
#include <whb/proc.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef int16_t s16;
typedef int32_t s32;
unsigned char slot_number(void);
void acts(int yes);
FSStatus save_stat(FSClient *, FSCmdBlock *, u8 slot, const char *path, FSStat *, FSErrorFlag) __asm__("SAVEGetStat");  // (wut's header lacks the path)
static int g_right, g_wrong;
static void is(const char *name, int right, const char *f, ...) {
    char t[300] = "";
    va_list a;
    va_start(a, f), vsnprintf(t, sizeof t, f, a), va_end(a);
    right ? g_right++ : g_wrong++;
    if (right) OSReport("[test] ok %s\n", name); else OSReport("[test] WRONG %s: %s\n", name, t);
}
static void eq(const char *name, long long x, long long want) { is(name, x == want, "%lld (%llx), not %lld", x, x, want); }
#define EQ(name, x, want) eq(name, (long long)(x), (long long)(want))

// ---- threads
static u32 g_stacks[8][0x4000 / 4] __attribute__((aligned(16)));
static OSThread g_threads[8] __attribute__((aligned(16)));
static void begin(int k, int (*f)(int, const char **), int argument, int priority, u32 where) {
    OSCreateThread(&g_threads[k], (OSThreadEntryPointFn)f, argument, NULL, (u8 *)g_stacks[k] + sizeof g_stacks[k], sizeof g_stacks[k], priority, where);
    OSResumeThread(&g_threads[k]);
}
static OSMessageQueue g_queue;
static OSMessage g_room[4];
static int sends(int n, const char **x) { for (int k = 0; k < n; k++) { OSMessage m = {(void *)(k + 1), {k, 2 * k, 3 * k}}; OSSendMessage(&g_queue, &m, OS_MESSAGE_FLAGS_BLOCKING); } return n * 10; }
static OSMutex g_mutex;
static OSCondition g_condition;
static OSFastMutex g_fast;
static OSFastCondition g_fast_condition;
static volatile int g_turn, g_many;
static int waits(int n, const char **x) {
    OSLockMutex(&g_mutex);
    while (g_turn < n) OSWaitCond(&g_condition, &g_mutex);
    g_many++;
    OSUnlockMutex(&g_mutex);
    return 0;
}
static int adds(int n, const char **x) { for (int k = 0; k < n; k++) OSFastMutex_Lock(&g_fast), g_many++, OSFastMutex_Unlock(&g_fast); return 0; }
static volatile int g_rings;
static void rings(OSAlarm *a, OSContext *c) { g_rings += (int)OSGetAlarmUserData(a); }
static volatile int g_seen[3];
static int its_own(int n, const char **x) { OSSetThreadSpecific(OS_THREAD_SPECIFIC_0, (void *)(n * 10)); OSSleepTicks(OSMillisecondsToTicks(2)); g_seen[n] = (int)OSGetThreadSpecific(OS_THREAD_SPECIFIC_0); return 0; }
static OSCoroutine g_a, g_b;
static u32 g_co_stack[0x2000 / 4] __attribute__((aligned(16)));
static volatile int g_steps;
static void co(void) { for (;;) g_steps = g_steps * 2 + 1, OSSwitchCoroutine(&g_b, &g_a); }
static void threads(void) {
    int r = -1;
    OSInitMessageQueue(&g_queue, g_room, 4);
    begin(0, sends, 10, 16, OS_THREAD_ATTRIB_AFFINITY_CPU0);
    int sum = 0;
    for (int k = 0; k < 10; k++) { OSMessage m; OSReceiveMessage(&g_queue, &m, OS_MESSAGE_FLAGS_BLOCKING), sum += (int)m.message + m.args[2]; }
    OSJoinThread(&g_threads[0], &r);
    EQ("messages", sum, 55 + 135), EQ("a thread's answer", r, 100);
    OSMessage high = {(void *)99}, low = {(void *)1}, got;
    OSSendMessage(&g_queue, &low, 0), OSSendMessage(&g_queue, &high, OS_MESSAGE_FLAGS_HIGH_PRIORITY), OSPeekMessage(&g_queue, &got), EQ("a message before others", (int)got.message, 99);
    OSReceiveMessage(&g_queue, &got, 0), OSReceiveMessage(&g_queue, &got, 0), EQ("no message", OSReceiveMessage(&g_queue, &got, 0), 0);

    OSInitMutex(&g_mutex), OSInitCond(&g_condition), OSFastMutex_Init(&g_fast, "fast"), OSFastCond_Init(&g_fast_condition, "fast");
    for (int k = 0; k < 3; k++) begin(k, waits, 5, 15 + k, 1 << k);
    OSSleepTicks(OSMillisecondsToTicks(5)), EQ("a condition waits", g_many, 0);
    OSLockMutex(&g_mutex), g_turn = 5, OSSignalCond(&g_condition), OSUnlockMutex(&g_mutex);
    for (int k = 0; k < 3; k++) OSJoinThread(&g_threads[k], &r);
    EQ("a condition wakes all", g_many, 3);
    g_many = 0;
    for (int k = 0; k < 3; k++) begin(k, adds, 20000, 16, 1 << k);
    for (int k = 0; k < 3; k++) OSJoinThread(&g_threads[k], &r);
    EQ("a lock for three", g_many, 60000);

    OSEvent e;
    OSInitEvent(&e, FALSE, OS_EVENT_MODE_AUTO), EQ("an event that doesn't come", OSWaitEventWithTimeout(&e, OSMillisecondsToTicks(3)), 0);
    OSSignalEvent(&e), EQ("one that does", OSWaitEventWithTimeout(&e, OSMillisecondsToTicks(3)), 1), EQ("only once", OSWaitEventWithTimeout(&e, OSMillisecondsToTicks(1)), 0);
    OSSemaphore s;
    OSInitSemaphore(&s, 2), EQ("a semaphore", OSWaitSemaphore(&s), 2), OSWaitSemaphore(&s), EQ("an empty one", OSTryWaitSemaphore(&s), 0), OSSignalSemaphore(&s), EQ("and full", OSTryWaitSemaphore(&s), 1);

    OSAlarm a, b;
    OSCreateAlarm(&a), OSCreateAlarm(&b), OSSetAlarmUserData(&a, (void *)1), OSSetAlarmUserData(&b, (void *)100);
    OSSetPeriodicAlarm(&a, OSGetTime() + OSMillisecondsToTicks(4), OSMillisecondsToTicks(4), rings), OSSetAlarm(&b, OSMillisecondsToTicks(6), rings);
    OSSleepTicks(OSMillisecondsToTicks(30)), OSCancelAlarm(&a), is("alarms", g_rings >= 105 && g_rings <= 108, "%d", g_rings);
    r = g_rings, OSSleepTicks(OSMillisecondsToTicks(10)), EQ("a stopped one", g_rings, r);

    begin(1, its_own, 1, 16, 2), begin(2, its_own, 2, 16, 4), OSJoinThread(&g_threads[1], &r), OSJoinThread(&g_threads[2], &r);
    EQ("what's each thread's own", g_seen[1] * 1000 + g_seen[2], 10020);

    OSInitCoroutine(&g_b, (void *)co, (u8 *)g_co_stack + sizeof g_co_stack - 16);
    for (int k = 0; k < 3; k++) OSSwitchCoroutine(&g_a, &g_b);
    EQ("coroutines", g_steps, 7);

    const OSTime t = OSGetTime();
    OSSleepTicks(OSMillisecondsToTicks(20));
    const int ms = (int)OSTicksToMilliseconds(OSGetTime() - t);
    is("time", ms >= 20 && ms < 60, "%d ms", ms);
    OSCalendarTime c;
    OSTicksToCalendarTime(OSGetTime(), &c), EQ("the calendar and back", OSCalendarTimeToTicks(&c) / OSTimerClockSpeed, OSGetTime() / OSTimerClockSpeed);
}

// ---- memory
static void memory(void) {
    static u8 room[0x10000] __attribute__((aligned(64)));
    MEMHeapHandle h = MEMCreateExpHeapEx(room, sizeof room, 0);
    void *a = MEMAllocFromExpHeapEx(h, 0x100, 64), *b = MEMAllocFromExpHeapEx(h, 0x200, -128), *c = MEMAllocFromExpHeapEx(h, 0x100, 4);
    is("a heap", a && b && c && !((u32)a & 63) && !((u32)b & 127) && b > c && c > a, "%p %p %p", a, b, c);
    EQ("a block's size", MEMGetSizeForMBlockExpHeap(b), 0x200), MEMFreeToExpHeap(h, a), MEMFreeToExpHeap(h, c), MEMFreeToExpHeap(h, b);
    EQ("all of it's free", MEMGetTotalFreeSizeForExpHeap(h), MEMGetAllocatableSizeForExpHeapEx(h, 4)), MEMDestroyExpHeap(h);
    h = MEMCreateFrmHeapEx(room, sizeof room, 0);
    a = MEMAllocFromFrmHeapEx(h, 100, 4), MEMRecordStateForFrmHeap(h, 'mark'), b = MEMAllocFromFrmHeapEx(h, 100, 32), MEMFreeByStateToFrmHeap(h, 'mark'), c = MEMAllocFromFrmHeapEx(h, 100, 32);
    is("a heap in order", a && b == c, "%p %p %p", a, b, c), MEMDestroyFrmHeap(h);
    h = MEMCreateUnitHeapEx(room, sizeof room, 0x300, 32, 0);
    const u32 n = MEMCountFreeBlockForUnitHeap(h);
    a = MEMAllocFromUnitHeap(h), EQ("a heap of equals", MEMCountFreeBlockForUnitHeap(h), n - 1), MEMFreeToUnitHeap(h, a), EQ("and back", MEMCountFreeBlockForUnitHeap(h), n), MEMDestroyUnitHeap(h);
    MEMMemoryList l;
    struct Node { int x; MEMMemoryLink link; } o[4];
    MEMInitList(&l, offsetof(struct Node, link));
    for (int k = 0; k < 3; k++) o[k].x = k, MEMAppendListObject(&l, &o[k]);
    o[3].x = 3, MEMInsertListObject(&l, &o[1], &o[3]), MEMRemoveListObject(&l, &o[0]);
    int x = 0;
    for (struct Node *p = NULL; (p = MEMGetNextListObject(&l, p));) x = x * 10 + p->x;
    EQ("a list", x, 312);
    a = MEMAllocFromDefaultHeapEx(0x1000, 256), is("the program's own heap", a && !((u32)a & 255), "%p", a), MEMFreeToDefaultHeap(a);
}

// ---- files
static FSClient g_client;
static FSCmdBlock g_block, g_blocks[4];
static OSEvent g_done;
static volatile int g_answer;
static void answered(FSClient *c, FSCmdBlock *b, FSStatus r, u32 what) { g_answer = r * 1000 + (int)what, OSSignalEvent(&g_done); }
static void files(void) {
    static u8 to[0x100] __attribute__((aligned(64)));
    FSFileHandle f;
    FSStat st;
    FSInit(), FSAddClient(&g_client, FS_ERROR_FLAG_ALL), FSInitCmdBlock(&g_block);
    for (int k = 0; k < 4; k++) FSInitCmdBlock(&g_blocks[k]);
    EQ("a file", FSOpenFile(&g_client, &g_block, "/vol/content/some.txt", "r", &f, FS_ERROR_FLAG_ALL), 0);
    EQ("its size", (FSGetStatFile(&g_client, &g_block, f, &st, FS_ERROR_FLAG_ALL), st.size), 26);
    EQ("a piece of it", FSReadFileWithPos(&g_client, &g_block, to, 1, 5, 20, f, 0, FS_ERROR_FLAG_ALL), 5), is("which", !memcmp(to, "uvwxy", 5), "%.5s", to);
    EQ("things of three", FSReadFileWithPos(&g_client, &g_block, to, 3, 9, 20, f, 0, FS_ERROR_FLAG_ALL), 2);
    EQ("no such file", FSOpenFile(&g_client, &g_block, "/vol/content/none", "r", &f, FS_ERROR_FLAG_ALL), FS_STATUS_NOT_FOUND);
    // answers by a function, and by messages in a queue, several at once
    FSAsyncData how = {answered, 77, NULL};
    OSInitEvent(&g_done, FALSE, OS_EVENT_MODE_AUTO);
    EQ("asked", FSReadFileWithPosAsync(&g_client, &g_block, to, 1, 26, 0, f, 0, FS_ERROR_FLAG_ALL, &how), 0), OSWaitEventWithTimeout(&g_done, OSSecondsToTicks(2)), EQ("answered by a function", g_answer, 26077);
    how = (FSAsyncData){NULL, 0, &g_queue};
    for (int k = 0; k < 4; k++) how.param = k, FSReadFileWithPosAsync(&g_client, &g_blocks[k], to + 64 * k, 1, 3 + k, k, f, 0, FS_ERROR_FLAG_ALL, &how);
    int sum = 0, kinds = 0;
    for (int k = 0; k < 4; k++) {
        OSMessage m;
        OSReceiveMessage(&g_queue, &m, OS_MESSAGE_FLAGS_BLOCKING);
        const FSAsyncResult *const r = FSGetAsyncResult((FSMessage *)&m);
        sum = sum * 10 + r->status, kinds += (int)((FSMessage *)&m)->type == 8 && r->block == &g_blocks[k] && r->asyncData.param == k;
    }
    EQ("answered by messages", sum, 3456), EQ("and whose", kinds, 4), is("and what", to[0] == 'a' && to[64] == 'b' && to[128] == 'c' && to[197] == 'i', "%c%c%c%c", to[0], to[64], to[128], to[197]);
    FSCloseFile(&g_client, &g_block, f, FS_ERROR_FLAG_ALL);
    FSDirectoryHandle d;
    FSDirectoryEntry e;
    int names = 0, folders = 0;
    EQ("a folder", FSOpenDir(&g_client, &g_block, "/vol/content", &d, FS_ERROR_FLAG_ALL), 0);
    while (!FSReadDir(&g_client, &g_block, d, &e, FS_ERROR_FLAG_ALL)) names++, folders += (e.info.flags & FS_STAT_DIRECTORY) != 0;
    EQ("what's in it", names * 10 + folders, 21), FSCloseDir(&g_client, &g_block, d, FS_ERROR_FLAG_ALL);
    // saves
    acts(1);
    const u8 slot = slot_number();
    SAVEInit(), EQ("a save's folder", SAVEInitSaveDir(slot), 0);
    EQ("a save", SAVEOpenFile(&g_client, &g_block, slot, "one.bin", "w", &f, FS_ERROR_FLAG_ALL), 0);
    for (int k = 0; k < 64; k++) to[k] = k * 3;
    EQ("written", FSWriteFile(&g_client, &g_block, to, 1, 64, f, 0, FS_ERROR_FLAG_ALL), 64), FSCloseFile(&g_client, &g_block, f, FS_ERROR_FLAG_ALL), EQ("kept", SAVEFlushQuota(&g_client, &g_block, slot, FS_ERROR_FLAG_ALL), 0);
    memset(to, 0, 64), SAVEOpenFile(&g_client, &g_block, slot, "one.bin", "r", &f, FS_ERROR_FLAG_ALL), FSReadFile(&g_client, &g_block, to, 1, 64, f, 0, FS_ERROR_FLAG_ALL), EQ("read again", to[63], 189), FSCloseFile(&g_client, &g_block, f, FS_ERROR_FLAG_ALL);
    EQ("another name", SAVERename(&g_client, &g_block, slot, "one.bin", "two.bin", FS_ERROR_FLAG_ALL), 0), EQ("its papers", save_stat(&g_client, &g_block, slot, "two.bin", &st, FS_ERROR_FLAG_ALL), 0), EQ("as big", st.size, 64);
    EQ("gone", SAVERemove(&g_client, &g_block, slot, "two.bin", FS_ERROR_FLAG_ALL), 0), EQ("it is", save_stat(&g_client, &g_block, slot, "two.bin", &st, FS_ERROR_FLAG_NOT_FOUND), FS_STATUS_NOT_FOUND);
    // a folder for a while
    TEMPDirId id = 0;
    char path[0x40] = "", all[0x60];
    EQ("a passing folder's library", TEMPInit(), 0);
    EQ("room for one", TEMPCreateAndInitTempDir(1 << 20, TEMP_PREF_DEFAULT, &id), 0), TEMPGetDirPath(id, path, sizeof path), is("where it is", !strncmp(path, "/vol/", 5), "%s", path);
    snprintf(all, sizeof all, "%s/x", path), EQ("a file there", FSOpenFile(&g_client, &g_block, all, "w+", &f, FS_ERROR_FLAG_ALL), 0), FSCloseFile(&g_client, &g_block, f, FS_ERROR_FLAG_ALL);
    EQ("and no more", TEMPShutdownTempDir(id), 0), TEMPShutdown();
}

// ---- libraries by name, one of the program's own among them
static void libraries(void) {
    OSDynLoad_Module m = NULL;
    int (*add)(int, int) = NULL;
    void *none = NULL;
    EQ("a library of its own", OSDynLoad_Acquire("helper.rpl", &m), 0);
    EQ("a function of it", OSDynLoad_FindExport(m, OS_DYNLOAD_EXPORT_FUNC, "helper_add", (void **)&add), 0), EQ("which adds", add ? add(40, 2) : 0, 1042);
    is("one it doesn't have", OSDynLoad_FindExport(m, OS_DYNLOAD_EXPORT_FUNC, "helper_none", &none) != 0, "%p", none);
    EQ("the system's", OSDynLoad_Acquire("coreinit.rpl", &m), 0);
    void (*report)(const char *, ...) = NULL;
    OSDynLoad_FindExport(m, OS_DYNLOAD_EXPORT_FUNC, "OSReport", (void **)&report);
    if (report) report("[test] ok said by one found by name\n"), g_right++;
    is("a library that isn't", OSDynLoad_Acquire("nobody.rpl", &m) != 0, "0");
}

// ---- sound: voices at 48 000 a second, and what's heard of them
static volatile u32 g_frames, g_mixed;
static volatile float g_loud[2];
static s16 g_wave[4800] __attribute__((aligned(64)));
typedef struct { s32 **data; uint16_t channels, samples, devices, channels_out; } Mix;
static void frame(void) { g_frames++; }
static void mixed(void *p) {
    const Mix *const m = p;
    g_mixed = m->channels * 1000 + m->samples;
    for (int c = 0; c < 2; c++) for (u32 k = 0; k < m->samples; k++) { const float v = fabsf((float)m->data[c][k]); if (v > g_loud[c]) g_loud[c] = v; }
}
static void sound(void) {
    AXInitParams how = {AX_INIT_RENDERER_48KHZ, 0, AX_INIT_PIPELINE_SINGLE};
    AXInitWithParams(&how), EQ("sound", AXIsInit(), 1), EQ("samples a second", AXGetInputSamplesPerSec(), 48000), EQ("and a frame", AXGetInputSamplesPerFrame(), 144);
    for (int k = 0; k < 4800; k++) g_wave[k] = (s16)(12000 * sinf(k * 6.2831853f / 48));
    DCFlushRange(g_wave, sizeof g_wave);
    AXRegisterAppFrameCallback(frame), AXRegisterDeviceFinalMixCallback(AX_DEVICE_TYPE_TV, mixed);
    AXVoice *const v = AXAcquireVoice(31, NULL, NULL);
    is("a voice", v != NULL, "none");
    AXVoiceBegin(v), AXSetVoiceType(v, 0);
    AXVoiceVeData ve = {0x8000, 0};
    AXSetVoiceVe(v, &ve);
    AXVoiceDeviceMixData left[6];
    memset(left, 0, sizeof left), left[0].bus[0].volume = 0x8000, AXSetVoiceDeviceMix(v, AX_DEVICE_TYPE_TV, 0, left);
    AXVoiceOffsets o = {AX_VOICE_FORMAT_LPCM16, AX_VOICE_LOOP_ENABLED, 0, 4799, 0, g_wave};
    AXSetVoiceOffsets(v, &o), AXSetVoiceSrcType(v, AX_VOICE_SRC_TYPE_NONE), AXSetVoiceSrcRatio(v, 1), AXSetVoiceState(v, AX_VOICE_STATE_PLAYING), AXVoiceEnd(v);
    const u32 from = g_frames;
    OSSleepTicks(OSMillisecondsToTicks(300));
    is("333 frames a second", g_frames - from > 90 && g_frames - from < 112, "%u in 300 ms", g_frames - from), EQ("the last mix's room", g_mixed % 1000, 144);
    is("on the left", g_loud[0] > 11000 && g_loud[0] < 13000, "%d", (int)g_loud[0]), is("and not on the right", g_loud[1] < 10, "%d", (int)g_loud[1]);
    AXGetVoiceOffsets(v, &o), is("it goes on", AXIsVoiceRunning(v) && o.currentOffset < 4800, "%u", o.currentOffset);
    AXVoiceBegin(v), AXSetVoiceLoop(v, AX_VOICE_LOOP_DISABLED), AXVoiceEnd(v), OSSleepTicks(OSMillisecondsToTicks(150)), EQ("until its end", AXIsVoiceRunning(v), 0);
    AXFreeVoice(v), AXRegisterDeviceFinalMixCallback(AX_DEVICE_TYPE_TV, NULL), AXQuit(), EQ("no more sound", AXIsInit(), 0);
}

// ---- the players', a button held again and again among it (build.py holds one all the time)
static void players(void) {
    VPADInit(), KPADInit(), VPADSetBtnRepeat(VPAD_CHAN_0, .3f, .1f);
    int again = 0, held = 0;
    for (int k = 0; k < 60; k++) {
        VPADStatus s;
        VPADReadError e;
        OSSleepTicks(OSMillisecondsToTicks(16.6667f));
        if (VPADRead(VPAD_CHAN_0, &s, 1, &e) > 0) held += (s.hold & VPAD_BUTTON_ZR) != 0, again += s.hold >> 31;
    }
    is("a button held", held > 50, "%d", held), is("and again and again", again >= 6 && again <= 9, "%d", again);
}

static void others(void) {
    is("no network", socket(AF_INET, SOCK_STREAM, 0) < 0, "it was given");
    is("the title", (OSGetTitleID() >> 32) == 0x00050000, "%llx", OSGetTitleID()), is("a clock", OSGetSystemInfo()->busClockSpeed == 248625000, "%u", OSGetSystemInfo()->busClockSpeed);
}

// ---- pictures. The chip's programs, put together by hand
#define W(x) __builtin_bswap32(x)
#define EXPORT(type, base, reg, end) W((base) | (type) << 13 | (reg) << 15), W(0x94000688 | (end) << 21)
#define SWIZZLE(a, b) ((a) | (b))
static u32 k_vertices[] __attribute__((aligned(256))) = {0, W(0x89800000), EXPORT(1, 60, 1, 0), EXPORT(2, 0, 2, 1)};
static u32 k_plain[] __attribute__((aligned(256))) = {EXPORT(0, 0, 0, 1)};
static u32 k_picture[] __attribute__((aligned(256))) = {W(2), W(0x80800000), EXPORT(0, 0, 0, 1), W(16), W(0xF0000000 | 0 << 9 | 1 << 12 | 2 << 15 | 3 << 18), W(0 << 20 | 1 << 23 | 4u << 26 | 4u << 29), 0};
// A cube's: which side its way goes out by (CUBE, four at once), its place over twice the longest part and half more, and the texture at (t, s, side)
#define OP2(op, dst, chan, s0, c0, s1, c1, more, last) W((s0) | (c0) << 10 | (s1) << 13 | (c1) << 23 | (u32)(last) << 31), W((op) << 7 | 1 << 4 | (dst) << 21 | (chan) << 29 | (more))
#define OP3(op, dst, chan, s0, c0, s1, c1, s2, c2, last) W((s0) | (c0) << 10 | (s1) << 13 | (c1) << 23 | (u32)(last) << 31), W((s2) | (c2) << 10 | (op) << 13 | (dst) << 21 | (chan) << 29)
static u32 k_cube[] __attribute__((aligned(256))) = {
    W(4), W(0xA0000000 | 7 << 18), W(12), W(0x80800000), EXPORT(0, 0, 0, 1), 0, 0,
    OP2(82, 1, 0, 0, 2, 0, 1, 0, 0), OP2(82, 1, 1, 0, 2, 0, 0, 0, 0), OP2(82, 1, 2, 0, 0, 0, 2, 0, 0), OP2(82, 1, 3, 0, 1, 0, 2, 0, 1),
    OP2(102, 2, 0, 1, 2, 0, 0, 1, 1),                                                       // 1 over |it|, by the difficult operations' one
    OP3(16, 1, 0, 1, 0, 255, 0, 253, 0, 0), OP3(16, 1, 1, 1, 1, 255, 0, 253, 0, 1),          // (255: what that one gave; 253: the number that follows)
    W(0x3FC00000), 0,
    W(16 | 1 << 16), W(0xF0000000 | 0 << 9 | 1 << 12 | 2 << 15 | 3 << 18), W(1u << 20 | 0u << 23 | 3u << 26 | 4u << 29), 0};
static GX2VertexShader g_vs;
static GX2PixelShader g_ps[3];
static GX2FetchShader g_fs;
static void programs(void) {
    g_vs.regs.sq_pgm_resources_vs = 3 | 1 << 8, g_vs.regs.num_spi_vs_out_id = 1, g_vs.regs.spi_vs_out_id[0] = 0xFFFFFF00;
    for (int k = 1; k < 10; k++) g_vs.regs.spi_vs_out_id[k] = 0xFFFFFFFF;
    g_vs.regs.sq_vtx_semantic_clear = 0xFFFFFFFC, g_vs.regs.num_sq_vtx_semantic = 2, g_vs.regs.sq_vtx_semantic[0] = 0, g_vs.regs.sq_vtx_semantic[1] = 1;
    for (int k = 2; k < 32; k++) g_vs.regs.sq_vtx_semantic[k] = 0xFF;
    g_vs.regs.vgt_vertex_reuse_block_cntl = 14, g_vs.regs.vgt_hos_reuse_depth = 16;
    g_vs.size = sizeof k_vertices, g_vs.program = k_vertices, g_vs.mode = GX2_SHADER_MODE_UNIFORM_REGISTER;
    u32 *const what[3] = {k_plain, k_picture, k_cube};
    const u32 size[3] = {sizeof k_plain, sizeof k_picture, sizeof k_cube};
    for (int k = 0; k < 3; k++) {
        GX2PixelShader *const p = &g_ps[k];
        p->regs.sq_pgm_resources_ps = 3 | 1 << 8, p->regs.sq_pgm_exports_ps = 2, p->regs.spi_ps_in_control_0 = 1 | 1 << 28, p->regs.num_spi_ps_input_cntl = 1, p->regs.spi_ps_input_cntls[0] = 0x100;
        p->regs.cb_shader_mask = 15, p->regs.cb_shader_control = 1, p->regs.db_shader_control = 0x10;
        p->size = size[k], p->program = what[k], p->mode = GX2_SHADER_MODE_UNIFORM_REGISTER;
        DCFlushRange(what[k], size[k]);
    }
    DCFlushRange(k_vertices, sizeof k_vertices);
    static const GX2AttribStream a[2] = {{0, 0, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32, GX2_ATTRIB_INDEX_PER_VERTEX, 0, GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_0, GX2_SQ_SEL_1), GX2_ENDIAN_SWAP_DEFAULT},
                                         {1, 0, 8, GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32, GX2_ATTRIB_INDEX_PER_VERTEX, 0, GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_W), GX2_ENDIAN_SWAP_DEFAULT}};
    const u32 n = GX2CalcFetchShaderSizeEx(2, GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
    u8 *const room = MEMAllocFromDefaultHeapEx(n, GX2_SHADER_PROGRAM_ALIGNMENT);
    GX2InitFetchShaderEx(&g_fs, room, 2, a, GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE), GX2Invalidate(GX2_INVALIDATE_MODE_CPU_SHADER, room, n);
}
typedef struct { float x, y, c[4]; } Corner;
static Corner g_corners[600] __attribute__((aligned(64)));
static u32 g_used;
// Squares of a sheet of 8 by 4, each drawn its own way
static void square(int n, float *x0, float *y0, float *x1, float *y1) { *x0 = -1 + n % 8 * .25f + .02f, *x1 = *x0 + .21f, *y1 = 1 - n / 8 * .5f - .04f, *y0 = *y1 - .42f; }
static void draw(int program, GX2PrimitiveMode mode, const Corner *c, u32 n) {
    Corner *const to = g_corners + g_used;
    memcpy(to, c, n * sizeof *c), DCFlushRange(to, n * sizeof *c);
    GX2SetFetchShader(&g_fs), GX2SetVertexShader(&g_vs), GX2SetPixelShader(&g_ps[program]), GX2SetAttribBuffer(0, sizeof g_corners, sizeof(Corner), g_corners), GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, to, n * sizeof *c);
    GX2DrawEx(mode, n, g_used, 1), g_used += n;
}
static GX2Texture g_flat, g_box;
static void textures(void) {
    memset(&g_flat, 0, sizeof g_flat);
    g_flat.surface = (GX2Surface){.dim = GX2_SURFACE_DIM_TEXTURE_2D, .width = 4, .height = 4, .depth = 1, .mipLevels = 1, .format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, .use = GX2_SURFACE_USE_TEXTURE, .tileMode = GX2_TILE_MODE_LINEAR_ALIGNED};
    g_flat.viewNumMips = 1, g_flat.viewNumSlices = 1, g_flat.compMap = 0x00010203;
    g_box = g_flat, g_box.surface.dim = GX2_SURFACE_DIM_TEXTURE_CUBE, g_box.surface.depth = 6, g_box.viewNumSlices = 6;
    static const u32 k_color[6] = {0xFF0000FF, 0x00FF00FF, 0x0000FFFF, 0xFFFF00FF, 0xFF00FFFF, 0x00FFFFFF};
    for (int which = 0; which < 2; which++) {
        GX2Texture *const t = which ? &g_box : &g_flat;
        GX2CalcSurfaceSizeAndAlignment(&t->surface), GX2InitTextureRegs(t);
        t->surface.image = MEMAllocFromDefaultHeapEx(t->surface.imageSize, t->surface.alignment);
        const u32 slice = t->surface.imageSize / 4 / (which ? 6 : 1);
        for (int s = 0; s < (which ? 6 : 1); s++) for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++)
            ((u32 *)t->surface.image)[s * slice + y * t->surface.pitch + x] = which ? k_color[s] & (x < 2 && y < 2 ? 0x7F7F7FFF : 0xFFFFFFFF) : k_color[(y > 1) * 2 + (x > 1)];
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, t->surface.image, t->surface.imageSize);
    }
}
static void pictures(void) {
    static GX2Sampler near;
    GX2InitSampler(&near, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_POINT);
    programs(), textures();
    for (int turn = 0; turn < 200 && WHBProcIsRunning(); turn++) {
        g_used = 0;
        WHBGfxBeginRender();
        for (int which = 0; which < 2; which++) {
            if (which) WHBGfxBeginRenderDRC(); else WHBGfxBeginRenderTV();
            WHBGfxClearColor(.1f, .1f, .1f, 1);
            GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS), GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
            float a, b, c, d;
            const float R[4] = {1, 0, 0, 1}, G[4] = {0, 1, 0, 1}, B[4] = {0, 0, 1, 1}, Y[4] = {1, 1, 0, 1};
#define AT(px, py, q) {px, py, {q[0], q[1], q[2], q[3]}}
            // 0: a rectangle by three corners, the one between them the first; 1: the second; 2: the last. 3: two of them at once
            square(0, &a, &b, &c, &d), draw(0, GX2_PRIMITIVE_MODE_RECTS, (Corner[]){AT(a, b, G), AT(c, b, G), AT(a, d, G)}, 3);
            square(1, &a, &b, &c, &d), draw(0, GX2_PRIMITIVE_MODE_RECTS, (Corner[]){AT(c, b, G), AT(a, b, G), AT(a, d, G)}, 3);
            square(2, &a, &b, &c, &d), draw(0, GX2_PRIMITIVE_MODE_RECTS, (Corner[]){AT(c, b, G), AT(a, d, G), AT(a, b, G)}, 3);
            square(3, &a, &b, &c, &d);
            const float m = (a + c) / 2;
            draw(0, GX2_PRIMITIVE_MODE_RECTS, (Corner[]){AT(a, b, R), AT(m, b, R), AT(a, d, R), AT(m, b, B), AT(c, b, B), AT(m, d, B)}, 6);
            // 4: four corners in their order; 5: a strip; 6: a fan; 7: triangles
            square(4, &a, &b, &c, &d), draw(0, GX2_PRIMITIVE_MODE_QUADS, (Corner[]){AT(a, b, Y), AT(c, b, Y), AT(c, d, Y), AT(a, d, Y)}, 4);
            square(5, &a, &b, &c, &d), draw(0, GX2_PRIMITIVE_MODE_TRIANGLE_STRIP, (Corner[]){AT(a, b, Y), AT(c, b, Y), AT(a, d, Y), AT(c, d, Y)}, 4);
            square(6, &a, &b, &c, &d), draw(0, GX2_PRIMITIVE_MODE_TRIANGLE_FAN, (Corner[]){AT(a, b, Y), AT(c, b, Y), AT(c, d, Y), AT(a, d, Y)}, 4);
            square(7, &a, &b, &c, &d), draw(0, GX2_PRIMITIVE_MODE_TRIANGLES, (Corner[]){AT(a, b, Y), AT(c, b, Y), AT(a, d, Y), AT(a, d, Y), AT(c, b, Y), AT(c, d, Y)}, 6);
            // 8: a flat picture of four colors, by a rectangle of three corners
            GX2SetPixelTexture(&g_flat, 0), GX2SetPixelSampler(&near, 0);
            square(8, &a, &b, &c, &d), draw(1, GX2_PRIMITIVE_MODE_RECTS, (Corner[]){{a, b, {0, 1}}, {c, b, {1, 1}}, {a, d, {0, 0}}}, 3);
            // 16 to 21: a cube's six sides, each seen from inside: right, left, top, bottom, front, back
            GX2SetPixelTexture(&g_box, 0);
            static const float k_way[6][3][3] = {{{1, 0, 0}, {0, 0, -1}, {0, -1, 0}}, {{-1, 0, 0}, {0, 0, 1}, {0, -1, 0}}, {{0, 1, 0}, {1, 0, 0}, {0, 0, 1}}, {{0, -1, 0}, {1, 0, 0}, {0, 0, -1}}, {{0, 0, 1}, {1, 0, 0}, {0, -1, 0}}, {{0, 0, -1}, {-1, 0, 0}, {0, -1, 0}}};
            for (int s = 0; s < 6; s++) {
                Corner q[4];
                square(16 + s, &a, &b, &c, &d);
                for (int k = 0; k < 4; k++) {
                    const float u = k == 0 || k == 3 ? -.95f : .95f, v = k < 2 ? .95f : -.95f;
                    q[k].x = u < 0 ? a : c, q[k].y = k < 2 ? b : d, q[k].c[3] = 1;
                    for (int j = 0; j < 3; j++) q[k].c[j] = k_way[s][0][j] + u * k_way[s][1][j] + v * k_way[s][2][j];
                }
                draw(2, GX2_PRIMITIVE_MODE_QUADS, q, 4);
            }
            if (which) WHBGfxFinishRenderDRC(); else WHBGfxFinishRenderTV();
        }
        WHBGfxFinishRender();
    }
}

int main(int argc, char **argv) {
    OSReport("[test] it begins\n");
    WHBProcInit(), threads(), memory(), files(), libraries(), sound(), players(), others();
    WHBGfxInit(), pictures();
    OSReport("[test] the end: %d right, %d wrong\n", g_right, g_wrong);
    WHBGfxShutdown(), WHBProcShutdown();
    return 0;
}
