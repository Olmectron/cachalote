// The consoles' memory, and the faults of translated code in it
#pragma once
#include "../src/ppc/translate.h"

namespace memory {
bool open(bool everywhere);   // false: there isn't enough. everywhere: at each of its addresses, if the system lets us (Code::faults)
void close();                 // before the program ends: the heap's pages are the homebrew menu's again
void clear();
void window();                // plat_window
bool open_code(u32 size);      // memory for code, on the processor's big pages: written at code_rw, run at code_rx. false: the library's way, then
void close_code();
#if defined(CAFE) && defined(__SWITCH2__)
void publish(u32 from, u32 size);  // (what's written at code_rw is a copy there: kaiHEN puts it where it runs)
#endif
inline u8 *code_rw = nullptr, *code_rx = nullptr;
inline u8 *at = nullptr;      // System::mem
inline bool faults = false;   // it's everywhere: Code::faults
inline Code *code = nullptr;  // whose faults they are
}
