// OpenGL's functions as pointers, for Windows' own library has only those of thirty years ago: the ones this program calls (gl_list.h is made by build.py)
#pragma once
#undef GL_GLEXT_PROTOTYPES
#ifndef APIENTRY
#define APIENTRY __stdcall
#endif
#include_next <GL/glcorearb.h>
#define X(name, type) extern type p_##name;
#include "gl_list.h"
#undef X
#include "gl_names.h"
