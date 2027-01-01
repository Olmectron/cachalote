# drako3d in Cachalote

[drako3d](https://github.com/ouncebrew/drako3d) 0.5.1 (`7ee3311`, zlib: `LICENSE`), deko3d's calls for the Switch 2's chip, as Toronja Loader has it with its two changes
(`3ds-nx patch 3` and `4`, `README-toronja.md`). The Wii U's program for the Switch 2 draws by it (`wiiu/switch/paint_dk.cpp`, through `compat/deko3d.h`); `switch/libs.sh`
builds it. Ours, of this project, are the same two that deko3d got here (`third_party/deko3d/PATCHES.md`, 4 and 3):

- `Cachalote patch 5`: **drawing on a slice of a 3D image** (`source/dk_image.*`, `source/ampere/gpu_3d_base.cpp`): a view of a 3D image given as a color target takes
  `layerOffset`, the slice, told to the chip as the target's first layer
- `Cachalote patch 6`: **why the chip stopped** (`source/ampere/gpu_error.cpp`): a program that defines `dk_gpu_error` is told what the system says of a channel's error,
  without the library's checks too
- `Cachalote patch 7`: **room for all that's written** (`source/ampere/gpu_3d_vbo.cpp`, `gpu_3d_base.cpp`, `source/cmd_bind_common.cpp`): vertices' buffers write six words each where
  five were asked for (a size takes two on this chip, as an address), handles one more than asked, and patch 5's targets ten, not nine. With several buffers or targets at once the
  last ones went past the end of the memory for orders now and then, over what comes next, and the chip refused the list ("GPU rejected command list")
- `Cachalote patch 8`: **some words more than were asked for** (`source/cmdbuf_writer.h`): every order has 32 words of room beyond those it says it will write, as in deko3d (its patch 6)
