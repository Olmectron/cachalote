# uam in Cachalote

[uam](https://github.com/devkitPro/uam) (commit 5a5afc2, devkitPro's deko3d shader compiler, by fincs; Mesa's GLSL front end and
nouveau's code generator), taken from Toronja Loader's copy. The console compiles with it the shaders it meets while a game runs
(`src/gx/paint_dk.cpp`).

What differs from uam's own tree (its license asks altered sources to be marked as such):

- `source/main.cpp` (the command line) is left out; `source/uam_lib.cpp` is new: the compiler as a function.
- The files uam's build makes with bison, flex and Python are taken from Mesa 19.0.8's release (the Mesa uam is based on):
  `mesa-imported/glsl/glsl_parser.{cpp,h}`, `glsl_lexer.cpp`, `ir_expression_operation*.h` and
  `mesa-imported/glsl/glcpp/glcpp-parse.{c,h}`, `glcpp-lex.c`. Two changes made to them, as uam's grammar has them: the preprocessor
  defines `DEKO3D` (100), and the lexer compares with `INT64_MAX` where Mesa's says `LLONG_MAX`. uam's grammar also takes the
  `viewport_relative` layout qualifier (NV_viewport_array2); Mesa's generated parser doesn't, and this project's shaders don't use it.
- `source/compiler_iface.cpp`: `DekoCompiler`'s destructor leaves Mesa's built-in functions and types in place when
  `g_uam_keep_frontend` is set (uam_lib.cpp sets it), instead of freeing them after every shader.
- `source/glsl_frontend.cpp`: Mesa's context is each thread's own instead of the only one, so several threads can compile at once
  (`tests/uamtest.cpp` checks that what comes out is the same).
- `mesa-imported/c11/threads.h`: Mesa's locks were made nothing, as uam's command line has one thread. They're real, and all one (`source/uam_lib.cpp`): several threads that
  started with nothing made wrote over each other's types, and what came out was wrong or nothing. `mesa-imported/compiler/glsl_types.cpp`: a type is taken from its table before the
  lock is let go, not after
- `source/compiler_iface.h`, `uam_lib.cpp`, `mesa-imported/codegen/nv50_ir_peephole.cpp`: a program can be asked for where a multiplication by zero is zero whatever the other number is
- `sources.txt` lists what `switch/libs.sh` compiles, all into one object whose only visible names are `uam_compile_mem` and `uam_id` (from uam's meson files).

`LICENSE` is uam's (zlib-style for uam's own files, Mesa's licenses for `mesa-imported/`).
