// Added for 3ds-nx (not part of uam): the compiler as a library, for a program that compiles its shaders on the console while it runs
// (port/switch/dkgl.cpp's compile thread), in place of uam's command line (main.cpp, left out).
#include "compiler_iface.h"
#include <mutex>

static std::recursive_mutex &shared() { static std::recursive_mutex m; return m; }  // (Mesa's types and built-in functions are all threads')
extern "C" void uam_lock(void) { shared().lock(); }
extern "C" void uam_unlock(void) { shared().unlock(); }

extern bool g_uam_keep_frontend;  // compiler_iface.cpp
static void keep_frontend() { static const bool once = g_uam_keep_frontend = true; (void)once; }  // (several threads may compile at once)

extern "C" int uam_compile_file(int vertex, const char *glsl, const char *dksh_path) {
    keep_frontend();  // (Mesa's built-in functions and types made once, kept for every shader after)
    DekoCompiler compiler{vertex ? pipeline_stage_vertex : pipeline_stage_fragment};
    if (!compiler.CompileGlsl(glsl)) return 0;
    compiler.OutputDksh(dksh_path);
    return 1;
}

// the same, the .dksh's bytes into memory (uam_free lets them go). vertex | 2: a multiplication by zero is zero whatever the other number is; 4: a geometry shader
extern "C" int uam_compile_mem(int vertex, const char *glsl, void **data, unsigned *size) {
    keep_frontend();
    DekoCompiler compiler{vertex & 4 ? pipeline_stage_geometry : vertex & 1 ? pipeline_stage_vertex : pipeline_stage_fragment};
    if (vertex & 2) compiler.MulZeroWins();
    if (!compiler.CompileGlsl(glsl)) return 0;
    std::string out;
    compiler.OutputDkshMem(out);
    *data = malloc(out.size());
    if (!*data) return 0;
    memcpy(*data, out.data(), out.size());
    *size = (unsigned)out.size();
    return 1;
}

extern "C" void uam_free(void *data) { free(data); }

// (3ds-nx) what this compiler is: a folder of shaders it compiled says so (dk_shaders.py's uam_id.txt, dkgl.cpp's card folder), and one
// made by another is set aside. Changed whenever a change here changes what comes out.
extern "C" const char *uam_id(void) { return "uam 1.1.0, 3ds-nx 3 (no dual issue, Mesa 24 stalls)"; }

// (3ds-nx) switches for a test of the Maxwell scheduling (nv50_ir_target_gm107.cpp's g_uam_gm107_test): 0 in every normal compile
namespace nv50_ir { extern int g_uam_gm107_test; }
extern "C" void uam_set_test(int flags) { nv50_ir::g_uam_gm107_test = flags; }
