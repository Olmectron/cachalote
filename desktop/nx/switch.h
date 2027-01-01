// The part of the console's library that its program (switch/main.cpp) uses, for a PC: with these names that program is the PC's too, the same file. What
// they do is in system.cpp and window.cpp; what a PC has nothing like fails, as it can on a console.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "../../src/common.h"
#include "../desktop.h"

typedef u32 Result, Handle;
#define R_SUCCEEDED(r) ((r) == 0)
#define R_FAILED(r) ((r) != 0)
#define BITL(n) (1ull << (n))
constexpr Result NOT_HERE = 1;
constexpr Handle CUR_THREAD_HANDLE = 0xFFFF8000, CUR_PROCESS_HANDLE = 0xFFFF8001, INVALID_HANDLE = 0;

// ---- time and threads
inline u64 armGetSystemTick() { return ticks_now(); }
inline u64 armGetSystemTickFreq() { return ticks_second(); }
inline u64 armTicksToNs(u64 t) { return ticks_ns(t); }
void svcSleepThread(s64 ns);
void svcSetThreadPriority(Handle, u32 priority);  // this thread's. The console's: less is before
inline Result svcSetThreadCoreMask(Handle, int, u64) { return 0; }  // (the system places them)
enum { InfoType_TotalMemorySize = 6, InfoType_UsedMemorySize = 7 };
Result svcGetInfo(u64 *out, u32 what, Handle, u64);
struct Thread { Handle handle; void *own; };
Result threadCreate(Thread *, void (*)(void *), void *, void *, size_t, int priority, int);
Result threadStart(Thread *);
Result threadWaitForExit(Thread *);
Result threadClose(Thread *);
inline Handle threadGetCurHandle() { return CUR_THREAD_HANDLE; }
struct Mutex { void *own; };  // (Windows' slim lock and condition variable: zeros are an open one)
struct CondVar { void *own; };
void mutexLock(Mutex *);
void mutexUnlock(Mutex *);
void condvarWait(CondVar *, Mutex *);
void condvarWakeOne(CondVar *);
struct Event { void *own; };
Result eventWait(Event *, u64 ns);
void eventClose(Event *);

// ---- the program
bool appletMainLoop();  // false: its window was closed
enum AppletOperationMode { AppletOperationMode_Handheld = 0, AppletOperationMode_Console = 1 };
inline AppletOperationMode appletGetOperationMode() { return AppletOperationMode_Console; }
Result appletSetMediaPlaybackState(bool on);  // (the PC doesn't go to sleep meanwhile)
enum ApmCpuBoostMode { ApmCpuBoostMode_Normal, ApmCpuBoostMode_FastLoad };
inline Result appletSetCpuBoostMode(ApmCpuBoostMode) { return 0; }
inline bool envHasNextLoad() { return true; }
void envSetNextLoad(const char *path, const char *arguments);  // when this one ends
inline Result nvInitialize() { return 0; }
inline void nvExit() {}
inline Result nvOpen(u32 *, const char *) { return NOT_HERE; }
inline Result nvIoctl(u32, u32, void *) { return NOT_HERE; }
inline void switch_sockets_close() {}
struct mallinfo { size_t uordblks, fordblks; };
inline struct mallinfo mallinfo() { return {}; }
inline char *fake_heap_start, *fake_heap_end;

// ---- memory: src/hw/platform.h's is memory.cpp's
struct Jit { int type; };
inline Result jitCreate(Jit *, size_t) { return NOT_HERE; }
inline Result jitTransitionToExecutable(Jit *) { return NOT_HERE; }
inline void *jitGetRwAddr(Jit *) { return nullptr; }
inline void *jitGetRxAddr(Jit *) { return nullptr; }
inline Result jitClose(Jit *) { return 0; }
enum { JitType_SetProcessMemoryPermission, JitType_CodeMemory };
inline void armDCacheFlush(void *, size_t) {}
inline void armICacheInvalidate(void *, size_t) {}

// ---- the window's picture (EGL/egl.h draws in it)
struct NWindow {};
inline NWindow *nwindowGetDefault() { static NWindow w; return &w; }
inline Result nwindowSetDimensions(NWindow *, u32 w, u32 h) { return desktop::surface(w, h), 0; }

// ---- its letters, 16x16
struct ConsoleFont { const void *gfx; u16 asciiOffset, numChars; u8 tileWidth, tileHeight; };
struct PrintConsole { ConsoleFont font; };
extern "C" const unsigned char k_letters[];  // font.cpp
inline PrintConsole *consoleGetDefault() { static PrintConsole c{{k_letters, 0, 256, 16, 16}}; return &c; }

// ---- what the system asks and says
struct ErrorApplicationConfig { std::string what; };
inline Result errorApplicationCreate(ErrorApplicationConfig *c, const char *what, const char *) { return c->what = what, 0; }
inline Result errorApplicationShow(ErrorApplicationConfig *c) { return desktop::message(c->what), 0; }
struct SwkbdConfig { std::string text, what; };
inline Result swkbdCreate(SwkbdConfig *, int) { return 0; }
inline void swkbdClose(SwkbdConfig *) {}
inline void swkbdConfigMakePresetDefault(SwkbdConfig *) {}
inline void swkbdConfigSetInitialText(SwkbdConfig *k, const char *t) { k->text = t; }
inline void swkbdConfigSetGuideText(SwkbdConfig *k, const char *t) { k->what = t; }
inline void swkbdConfigSetHeaderText(SwkbdConfig *, const char *) {}
inline void swkbdConfigSetStringLenMax(SwkbdConfig *, u32) {}
inline Result swkbdShow(SwkbdConfig *k, char *to, size_t n) {
    if (!desktop::ask_text(k->what, k->text)) return NOT_HERE;
    return snprintf(to, n, "%s", k->text.c_str()), 0;
}
// (no Miis of a system's own)
enum { MiiServiceType_User, MiiSpecialKeyCode_Normal = 0, MiiSourceFlag_Database = 1, MiiSourceFlag_Default = 2 };
struct MiiDatabase {};
struct MiiCharInfo { u8 b[0x58]; };
inline Result miiInitialize(int) { return NOT_HERE; }
inline void miiExit() {}
inline Result miiOpenDatabase(MiiDatabase *, int) { return NOT_HERE; }
inline Result miiDatabaseGet1(MiiDatabase *, int, MiiCharInfo *, s32, s32 *) { return NOT_HERE; }
inline void miiDatabaseClose(MiiDatabase *) {}
inline Result miiLaShowMiiEdit(int) { return NOT_HERE; }
struct TimeCalendarTime {};
struct TimeCalendarAdditionalInfo { s32 offset; };
inline Result timeToCalendarTimeWithMyRule(u64, TimeCalendarTime *, TimeCalendarAdditionalInfo *m) { return m->offset = desktop::ahead_of_greenwich(), 0; }
typedef int SetLanguage;
constexpr SetLanguage SetLanguage_ENUS = 1;
inline Result setInitialize() { return 0; }
inline void setExit() {}
inline Result setGetSystemLanguage(u64 *code) { return memcpy(code, "Windows", 8), 0; }
inline Result setMakeLanguage(u64, SetLanguage *l) { return *l = desktop::language(), 0; }
enum PcvModuleId { PcvModuleId_CpuBus, PcvModuleId_GPU, PcvModuleId_EMC };
struct ClkrstSession {};
inline Result clkrstInitialize() { return NOT_HERE; }
inline void clkrstExit() {}
inline Result clkrstOpenSession(ClkrstSession *, PcvModuleId, u32) { return NOT_HERE; }
inline void clkrstCloseSession(ClkrstSession *) {}
inline Result clkrstGetClockRate(ClkrstSession *, u32 *) { return NOT_HERE; }

// ---- sound: pieces of 48000 frames a second, that come back once they've gone to the system
struct AudioOutBuffer { AudioOutBuffer *next; void *buffer; u64 buffer_size, data_size, data_offset; };
Result audoutInitialize();
void audoutExit();
Result audoutStartAudioOut();
void audoutStopAudioOut();
Result audoutAppendAudioOutBuffer(AudioOutBuffer *);
Result audoutWaitPlayFinish(AudioOutBuffer **, u32 *count, u64 ns);

// ---- the screen's own times
struct ViDisplay {};
enum { ViServiceType_Default };
inline Result viInitialize(int) { return 0; }
inline void viExit() {}
Result viGetDisplayVsyncEvent(ViDisplay *, Event *);

// ---- vibration (switch/feel.cpp): a pad's two motors
enum HidNpadIdType { HidNpadIdType_No1 = 0, HidNpadIdType_Handheld = 0x20 };
enum HidNpadStyleTag : u32 { HidNpadStyleTag_NpadFullKey = 1, HidNpadStyleTag_NpadHandheld = 2, HidNpadStyleTag_NpadJoyDual = 4, HidNpadStyleTag_NpadJoyLeft = 8, HidNpadStyleTag_NpadJoyRight = 16, HidNpadStyleTag_NpadGc = 32 };
struct HidVibrationDeviceHandle { int player; };
struct HidVibrationValue { float amp_low, freq_low, amp_high, freq_high; };
enum HidVibrationGcErmCommand { HidVibrationGcErmCommand_Stop, HidVibrationGcErmCommand_Start };
inline u32 hidGetNpadStyleSet(HidNpadIdType id) { return id == HidNpadIdType_Handheld ? 0 : HidNpadStyleTag_NpadFullKey; }
inline Result hidInitializeVibrationDevices(HidVibrationDeviceHandle *h, s32 n, HidNpadIdType id, HidNpadStyleTag) { for (s32 k = 0; k < n; k++) h[k].player = id; return 0; }
inline void hidSendVibrationGcErmCommand(HidVibrationDeviceHandle, HidVibrationGcErmCommand) {}
void hidSendVibrationValues(const HidVibrationDeviceHandle *, const HidVibrationValue *, s32);
