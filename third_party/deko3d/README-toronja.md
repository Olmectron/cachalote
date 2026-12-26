# deko3d in Cachalote

Taken from Toronja Loader's copy.

deko3d 0.5.0 (devkitPro, zlib: `LICENSE`), copied as it is from SwitchWaker
(https://github.com/centollOS/SwitchWaker, `switch/deko3d` at commit `1080514`, 2026-11-03), which took it from
SwitchWakerHD with two fixes and the files upstream's Makefile generates with devkitPro's dekotools (`generated/`).
`PATCHES.md` is theirs and says what each fix is and how `generated/` was made.

The two fixes (marked `SwitchWakerHD patch N` in the source):

1. `dkCmdBufBindBlendStates` sent the colour's destination factor as the alpha's.
2. `CmdBuf::clear` lost every control memory chunk but the newest: memory that grows with each frame that needs
   more than one chunk.

A third one, ours (marked `3ds-nx patch 3`):

3. `dkImageLayoutInitialize` gave an image 6 to 8 rows tall blocks of two gobs. The texture unit shrinks them to one, the copy engine
   doesn't, so all but the first 64 bytes of each row were written past where they are read from: a 32x8 texture kept what its memory
   held before in its right half.

Built by `switch/libs.sh`; with `DK_DEBUG=1`, with deko3d's checks.

Not fixed here: after an indexed draw with a vertex offset, the draw macro leaves the base vertex register wrong
for later draws. `src/gx/paint_dk.cpp` never passes a vertex offset (it binds each draw's vertices where they start).
