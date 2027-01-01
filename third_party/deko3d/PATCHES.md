# deko3d in SwitchWaker

Copied from SwitchWakerHD (`runtime/third_party/deko3d` at `bed2af7`, centollOS/SwitchWakerHD), patches
included; the markers keep their name `SwitchWakerHD patch N`. Before, this port linked devkitPro's
`libdeko3d.a` 0.5.0-1 (the same version). Patch 1 replaced the renderer's `split_alpha` workaround (alpha
drawn in a second pass, removed 2026-10-17).

deko3d 0.5.0, https://github.com/devkitPro/deko3d at `5cc144d` (tag v0.5.0, the version of devkitPro's
`libdeko3d.a` SwitchWakerHD linked before; LICENSE: zlib). Built by `CMakeLists.txt` (no Makefile) as the
static libraries `deko3d_release` and `deko3d_debug` (upstream's `libdeko3d` / `libdeko3dd`, same
`-DNDEBUG` / `-DDEBUG` and `-O2 -fno-rtti -fno-exceptions -std=gnu++17`). Only `include/`, `source/`,
`LICENSE` and `README.md` are kept.

`generated/` holds what upstream's Makefile writes with devkitPro's dekotools
(https://github.com/devkitPro/dekotools, `c15523c`), which the devkitA64 image does not ship:

    for d in source/maxwell/*.def; do n=$(basename $d .def)
        if [[ $n == *_3d ]]; then dekodef -h generated/$n.h -m generated/$n.mme $d
        else dekodef -h generated/$n.h $d; fi; done
    dekomme -o generated/mme_macros.h generated/engine_3d.mme $(ls source/maxwell/*.mme | sort)

Rerun it after editing a `.def` or `.mme` file (dekotools builds with meson, bison and flex, e.g. in a
`debian:bookworm` container).

Every change to upstream files is marked `SwitchWakerHD patch N`.

1. **Separate alpha destination factor** (`source/maxwell/gpu_3d_state.cpp`, `dkCmdBufBindBlendStates`):
   upstream writes `dstColorBlendFactor` into `FuncAlphaDst`, so a blend state with its own alpha
   factors blended alpha with the color's destination factor. The Picto Box writes each subject's
   number into the picture's alpha with color (SRC_ALPHA, ONE_MINUS_SRC_ALPHA) and alpha (ONE, ZERO)
   (CB_BLEND0_CONTROL 20010504): the alpha stayed 255 and Lenzo never found the subject (issue #7).
   Issue #12 (place names) was the same bug, worked around in the renderer before. Still unfixed
   upstream at `350f2b0` (2026-02).

2. **Control memory chunks lost on clear** (`source/dk_cmdbuf.cpp`, `CmdBuf::clear`): the command buffer's
   control memory comes in 1 KiB chunks kept in a used list (newest first). `clear()` linked only the newest
   chunk to the free list, overwriting its link to the older ones, so every frame that needed more than one
   chunk leaked the rest: ~22,000 chunks (21.6 MiB) in a 14-minute warp tour, found with the malloc census
   (WWHD_HEAP_CENSUS, docs/memory-round2-plan.md); several hundred MiB over a long session. Still unfixed
   upstream at `350f2b0` (2026-02).

3. **Why the chip stopped** (Cachalote's; `source/gpu_error.cpp`, `Queue::checkError`): a program that defines
   `dk_gpu_error` is told what the system says of a channel's error. Upstream says it only in the library with
   checks. Nothing changes for one that doesn't define it.

4. **Drawing on a slice of a 3D image** (Cachalote's; `source/dk_image.*`, `source/maxwell/gpu_3d_base.cpp`): a view of a 3D image given as
   a color target takes `layerOffset`, the slice, told to the chip as the target's first layer. Upstream refuses it, and always draws on the first one:
   a game's table of colors, made slice by slice, had its last slice in the first and nothing in the others.

5. **Room for all that's written** (Cachalote's; `source/maxwell/gpu_3d_vbo.cpp`, `dkCmdBufBindVtxBuffers`): each vertex buffer writes six words
   where five were asked for. With sixteen at once, sixteen went past the end of what was asked: over what comes next, if it was the end of the memory for orders.

6. **Some words more than were asked for** (Cachalote's; `source/cmdbuf_writer.h`, `reserve`): every order has 32 words of room beyond those it says it will write, at the end of
   the memory for orders. The two places that wrote more than they had asked for were found by reading (patch 5, and those of the Switch 2's library); one that's left would go over what
   comes next, now and then, and what the chip says then doesn't tell where it was.
