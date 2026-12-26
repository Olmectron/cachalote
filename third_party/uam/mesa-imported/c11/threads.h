#pragma once

// This header is fake.

typedef int mtx_t;

#define mtx_init(_m,...) ((void)(_m))
#define mtx_destroy(_m,...) ((void)(_m))
// (Cachalote) its two locks are real, for several threads compile at once: both are one, uam_lib.cpp's
#ifdef __cplusplus
extern "C" {
#endif
void uam_lock(void);
void uam_unlock(void);
#ifdef __cplusplus
}
#endif
#define mtx_lock(_m,...) ((void)(_m), uam_lock())
#define mtx_unlock(_m,...) ((void)(_m), uam_unlock())

#define _MTX_INITIALIZER_NP 0
