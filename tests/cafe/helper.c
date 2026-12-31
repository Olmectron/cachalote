// A library of the program's own (.rpl), that keeps something and calls the system's
#include <coreinit/debug.h>
#include <wut_types.h>
static int g_more;
int rpl_entry(void *module, int reason) { if (reason == 1) g_more = 1000, OSReport("[test] ok a library begins\n"); return 0; }
int helper_add(int a, int b) { return a + b + g_more; }
