// This console's own language, for the games that have it (src/input/language.h).
#pragma once
#include <switch.h>

#include "../src/input/language.h"

inline void ask_language() {
    u64 code = 0;
    SetLanguage l = SetLanguage_ENUS;
    Result rc = setInitialize();
    if (R_SUCCEEDED(rc)) {
        if (R_SUCCEEDED(rc = setGetSystemLanguage(&code)) && R_SUCCEEDED(rc = setMakeLanguage(code, &l))) language::console = language::of_switch(l);
        setExit();
    }
    LOG("[language] the console's: %.8s, %s (%08x)\n", (const char *)&code, language::k_names[language::console], rc);
}
