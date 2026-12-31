# Third-party licences

Cachalote is under the [European Union Public Licence v1.2](LICENSE) (EUPL-1.2). This is all there is in it that comes from somewhere else, in the repository and in the programs
that are given out. No code of a GameCube, Wii or Wii U emulator is in it.

| Component | Authors | Licence | Where |
|---|---|---|---|
| [deko3d](https://github.com/devkitPro/deko3d) 0.5.0, with changes (`third_party/deko3d/PATCHES.md`, `README-toronja.md`) | fincs | Zlib | Repository; the Switch's program |
| [uam](https://github.com/devkitPro/uam) `5a5afc2`, with changes (`third_party/uam/README-toronja.md`) | fincs; built on Mesa | Zlib for uam's files, Mesa's (mostly MIT) for Mesa's | Repository; the Switch's program |
| [drako3d](https://github.com/ouncebrew/drako3d) 0.5.1, with changes (`third_party/drako3d/PATCHES.md`, `README-toronja.md`) | fincs, PalindromicBreadLoaf | Zlib | Repository; the Switch 2's program |
| [uam2](https://github.com/ouncebrew/uam2)'s runtime library `57adc81`, with changes, made (`third_party/uam2rt/README-toronja.md`), with Mesa 26.3.0 and Rust's standard library | fincs, PalindromicBreadLoaf; Mesa's contributors; the Rust Project's contributors | Zlib; mostly MIT; MIT or Apache-2.0 | Repository; the Switch 2's program |
| [stb_image](https://github.com/nothings/stb) 2.19 | Sean Barrett and contributors | MIT, or public domain | Repository; both programs |
| [nx-hbloader](https://github.com/switchbrew/nx-hbloader), with changes (`src/icon/main.nso`) | nx-hbloader Authors | ISC | Repository; the Switch's program, for the icon in the HOME menu |
| [libusbhsfs](https://github.com/DarkMatterCore/libusbhsfs) `3b897ed`, its ISC part (`third_party/libusbhsfs/ORIGIN.md`), with [FatFs](http://elm-chan.org/fsw/ff/) | DarkMatterCore, XorTroll, Rhys Koedijk; ChaN | ISC; FatFs' own, BSD-style | Repository; the Switch's program, for drives on USB |
| [nx2-flow](https://github.com/Olmectron/nx2-flow)'s reader of drives on USB (`third_party/usbms/README-toronja.md`), with [FatFs](http://elm-chan.org/fsw/ff/) R0.16 | Olmectron; ChaN | GPL-2.0-or-later; FatFs' own, BSD-style | Repository; the Switch 2's program, for drives on USB |
| [Toronja Loader](https://github.com/Olmectron/toronja-loader)'s Game Boy Advance and local wireless | Olmectron | EUPL-1.2 | The programs given out (`GBA=folder`, in the README) |
| [libnx](https://github.com/switchbrew/libnx) | libnx Authors | ISC | The Switch's program |
| [Mesa](https://www.mesa3d.org/) and libdrm_nouveau, as devkitPro's switch-mesa and switch-libdrm_nouveau have them | Brian Paul and Mesa's contributors | Mostly MIT | The Switch's program |
| [glad](https://github.com/Dav1dde/glad)'s OpenGL loader, as switch-glad has it | David Herberth; fincs | What it makes is in the public domain | Both programs |
| [libounce](https://github.com/ouncebrew) (with [mimalloc](https://github.com/microsoft/mimalloc)) | libounce contributors, libnx Authors; Microsoft Corporation, Daan Leijen | ISC; MIT | The Switch 2's program |
| libkaihen | kaiHEN contributors | ISC | The Switch 2's program |
| OunceVK: NVK and Zink, of Mesa (with zlib) | Mesa's contributors; Jean-loup Gailly and Mark Adler | Mostly MIT; Zlib | The Switch 2's program |
| GCC's run-time libraries, and newlib, of devkitA64 | Free Software Foundation, Inc.; Red Hat, Inc. and contributors | GPL-3.0-or-later with the GCC Runtime Library Exception 3.1; BSD-style and others | Both programs |

The consoles' zips also carry two programs of their own, beside Cachalote and not part of it. Their licence is in the zip, `LICENSE-toronja-link-and-transfer.txt`:

| Program | Authors | Licence | Source |
|---|---|---|---|
| Toronja Link (`switch/toronja-link.nro`) | Olmectron; with FreeType and libjpeg-turbo | GPL-2.0-or-later | [`7061c12f1`](https://github.com/Olmectron/toronja/tree/7061c12f1/tools/gameshare/receiver-nx) |
| Toronja Transfer 1.3.0 (`switch/toronja-transfer.nro`) | Olmectron; [FatFs](http://elm-chan.org/fsw/ff/): ChaN | GPL-2.0-or-later; FatFs' own, BSD-style | [`8be5fe9e2`](https://github.com/Olmectron/toronja/tree/8be5fe9e2/tools/transfer-nx) |

## Their texts

### deko3d, uam, drako3d, uam2

Copyright (C) 2018-2020 fincs
Copyright (C) 2026 PalindromicBreadLoaf (drako3d, uam2)

This software is provided 'as-is', without any express or implied
warranty.  In no event will the authors be held liable for any
damages arising from the use of this software.

Permission is granted to anyone to use this software for any
purpose, including commercial applications, and to alter it and
redistribute it freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you
   must not claim that you wrote the original software. If you use
   this software in a product, an acknowledgment in the product
   documentation would be appreciated but is not required.
2. Altered source versions must be plainly marked as such, and
   must not be misrepresented as being the original software.
3. This notice may not be removed or altered from any source
   distribution.

### Mesa (in uam, uam2, switch-mesa and OunceVK), libdrm_nouveau

Copyright (C) 1999-2007  Brian Paul   All Rights Reserved.

Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included
in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

Mesa's files have each their own header; more in <https://docs.mesa3d.org/license.html>.

### stb_image

Copyright (c) 2017 Sean Barrett
Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:
The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

### libnx, nx-hbloader, libounce, libkaihen

Copyright 2017-2018 libnx Authors<br>
Copyright 2017-2018 nx-hbloader Authors<br>
Copyright (c) 2026 libounce contributors<br>
Copyright (c) 2026 kaiHEN contributors

Permission to use, copy, modify, and/or distribute this software for any purpose with or without fee is hereby granted, provided that the above copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

### libusbhsfs

Copyright (c) 2020-2023, DarkMatterCore <pabloacurielz@gmail.com>.
Copyright (c) 2020-2021, XorTroll.
Copyright (c) 2020-2021, Rhys Koedijk.

Permission to use, copy, modify, and/or distribute this software for any purpose with or without fee is hereby granted, provided that the above copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

### FatFs (in both readers of USB drives)

FatFs License

FatFs has being developped as a personal project of the author, ChaN. It is free from the code anyone else wrote at current release. Following code block shows a copy of the FatFs license document that heading the source files.

/*----------------------------------------------------------------------------/
/  FatFs - Generic FAT Filesystem Module  Rx.xx                               /
/-----------------------------------------------------------------------------/
/
/ Copyright (C) 20xx, ChaN, all right reserved.
/
/ FatFs module is an open source software. Redistribution and use of FatFs in
/ source and binary forms, with or without modification, are permitted provided
/ that the following condition is met:
/
/ 1. Redistributions of source code must retain the above copyright notice,
/    this condition and the following disclaimer.
/
/ This software is provided by the copyright holder and contributors "AS IS"
/ and any warranties related to this software are DISCLAIMED.
/ The copyright owner or contributors be NOT LIABLE for any damages caused
/ by use of this software.
/----------------------------------------------------------------------------*/

Therefore FatFs license is one of the BSD-style licenses, but there is a significant feature. FatFs is mainly intended for embedded systems. In order to extend the usability for commercial products, the redistributions of FatFs in binary form, such as embedded code, binary library and any forms without source code, do not need to include about FatFs in the documentations. This is equivalent to the 1-clause BSD license. Of course FatFs is compatible with the most of open source software licenses include GNU GPL. When you redistribute the FatFs source code with changes or create a fork, the license can also be changed to GNU GPL, BSD-style license or any open source software license that not conflict with FatFs license.

### mimalloc

MIT License

Copyright (c) 2018-2025 Microsoft Corporation, Daan Leijen

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

### zlib

This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.

  Jean-loup Gailly        Mark Adler
  jloup@gzip.org          madler@alumni.caltech.edu

If you use the zlib library in a product, we would appreciate *not* receiving
lengthy legal documents to sign.  The sources are provided for free but without
warranty of any kind.  The library has been entirely written by Jean-loup
Gailly and Mark Adler; it does not include third-party code.  We make all
contributions to and distributions of this project solely in our personal
capacity, and are not conveying any rights to any intellectual property of
any third parties.

If you redistribute modified sources, we would appreciate that you include in
the file ChangeLog history information documenting your changes.  Please read
the FAQ for more information on the distribution of modified source versions.
