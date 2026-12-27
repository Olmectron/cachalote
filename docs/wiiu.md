# The Wii U

Wii U programs are run as the GameCube's and the Wii's are: their PowerPC code is made AArch64 code before it runs, and what the rest of the
console did is done by code of our own. But nothing of the console itself is imitated below its system: a Wii U program is an executable that
asks a system, Cafe, for everything, and those functions are written here (`wiiu/`). It has `src/ppc` and `src/disc` in common with the rest.

## A program of its own

`wiiu/switch/build.sh` makes `cachalote-u.nro`. The main program carries it in its own file (its romfs), and only that: when a Wii U game is
chosen in the list it's written to the card, if the one there isn't this version's, and it's what runs next (`switch/cafe.cpp`). When it ends,
the main one runs again and its list is there. So for the GameCube and the Wii nothing changes but the file's size on the card: no memory, no
thread and no core is taken from them. In the main program there's only what reads a game's name, picture and sound for the list
(`about.cpp`, `zar.cpp`, `disc.cpp`).

Its pictures are the game's own, from `meta`: in the list the icon of its console's menu, square and whole, with itself at the sides, large and blurred; and once it's chosen
the picture a television shows while it starts, which stays over the screen until the program turns the television on (`GX2SetTVEnable`), or has shown three hundred.

Its only setting is its icon in the HOME menu, with the same chooser as the others' (docs/design.md, `home.cpp`): those of `meta` (`cafe_images`), its covers, and the last
picture of the television when the game was left, read back once nothing else is asked of the chip (`ScreenPainter::look`). GameTDB has a Wii U's in a place apart, `/wiiu/`, by
the four letters of its `product_code` and the last two of its `company_code`; the papers are JPEGs. An icon starts the main program with the game, and that one goes on to
this: but then it isn't told to come back, and when the game ends so does everything, and the console is at its HOME menu.

## What's read

- `.wua`: an archive of decrypted titles, in blocks of 64 KB packed with zstd. The first one that isn't an update is used; updates in it aren't, yet
- a folder with `code`, `content` and `meta` in it
- `.wux` and `.wud`, a disc's image, are encrypted. The disc's key and the console's common one are looked for beside it, as wudump leaves them, and in a text
  with any number of them (`wiki/Keys.md`): which is which is known by what each opens, by its first 16 bytes. No key comes with this, and it can't get any. Tried with images made
  up here (`tests/wiiudisc.py`) and with two real ones

## The processor

Three, of the same family as the Wii's. Each has its thread, the one of the highest priority that may run on it. A thread stops being its processor's at
one of the system's calls, or at the end of a slice when there's a more urgent one.

They run at once: the second one, where programs have most of their work, on a core of the host, and the other two by turns on another. (`run_until` is told
which ones; on a PC all three take turns on one, so that a run is the same each time, unless it's told `live` and `threads=2`.) The programs' code runs
freely, and all that's the system's has one lock, taken by its functions and by whoever chooses a processor's next thread. What makes that right:

- programs change numbers together by the processor's own reservations and by the system's atomic functions: both are the host's atomic instructions here,
  and the barriers between are barriers
- a thread that was stopped by another processor is still running until its slice ends: nobody else takes it before (`Thread::on`)
- code made while another processor runs is all there, with its faults' places, before anybody can find it
- each processor has its own ring of calls made
- what touches nothing of the system's needs no lock: copies, the time, and nearly all of the graphics library, which only writes packets in the calling
  processor's list. Programs call it some 30 000 times a picture, and those calls don't even leave the translated code: it calls the host's function itself
  (`g_code_direct`), keeping the registers a function has to keep. A busy place went from 20 pictures a second to the program's 30 with it. For the
  translator such a call reads every register: a program's function may end by jumping to one, and what isn't said to be read may not be there yet
- who has nothing to do sleeps until something of its own can run; a loop that only waits for the memory to change is looked at again each 30 millionths

- These programs' compiler sees a function and whoever calls it at once, and leaves values in registers that a callee may change by the convention, when it knows
  that this one doesn't. The translator took such a register for forgotten at every call, and left it in the form it had: in a game where things are put with the
  finger, they went to the left edge. Now what's needed after a call is kept (a number too small for a float to be normal, too). `tests/difftest.cpp` has calls since
- The translator is the Wii's, with what this one has more: the second half of the quantization registers, loads and stores of 64 bits
  reserved, the time base in a register, its own number. Its memory is one block with each part where programs see it, so an access is one instruction
- The program, some 2.3 million instructions, is made whole before it starts, with its calls of the system's; the few places that only a pointer
  tells of are made as they're met
- Programs fill a processor's idle time with waiting that never waits: a thread that sends itself a message and reads it, for ever, to see whether
  the network answers. There are no idle processors here. A thread that reads its own messages one after another rests a millisecond each time. That one
  took 18 of the 20.7 million instructions a field of its processor

## Its system

`rpx.cpp` loads the executable and joins its imports: each file here says which functions it has (`Exports`), and what nobody has is told once in the log
and answers 0. `os.cpp` has threads, their waiting, and time; `heaps.cpp` memory; `system.cpp` and `others.cpp` settings, users, applets and the network,
which says there's none; `files.cpp` the game's folders and its saves, by a thread of its own as programs expect; `pads.cpp` the GamePad, `padscore.cpp` the other four controllers
and `nfp.cpp` amiibos, all three below; `ax.cpp` the sound;
`dialogs.cpp` the keyboard and the errors' window, which are the host's.

The user's Mii is one made up here (`mii.cpp`), and the pieces faces are drawn with are files of the console's own system, which don't come with this: without them a Mii isn't
seen, and the games tried go on. Who has them, from a console of theirs, may put them in `cachalote/wiiu/mlc01` with the console's own folders
(`sys/title/0005001b/10056000/content`): they're only read. What games keep for each other goes to `shared`, beside the saves.

## Pictures

- `gx2.cpp`, the graphics library, writes packets as the console's does, so that lists of them a program keeps or makes by itself are the same thing.
  They go in eight parts of a million words. A list is told to the painter's core when the program sends it, and what was drawn is counted, so
  waiting for the chip is waiting for that count
- `gpu.cpp` reads them, keeps the registers, and turns what the program has in memory into what a chip of today reads. What's been turned is kept until the
  program says it wrote there
- `surface.cpp`: the chip keeps its pictures in tiles, over two pipes and four banks. The addresses are its documents'
- `shader.cpp`: its shaders are made GLSL. Registers are the same for whole and real numbers, so each is given the type most of its uses want. Loops
  and conditions are the chip's stack of masks where they can't be put as the language's own
- in them a zero times anything is zero, not a number included. Said in GLSL that made the compiler take 20 s for a game's 330 parts; the host's chip has a
  mode for it, and the compiler now can be asked for it (`third_party/uam`, `MulZeroWins`): 6 s
- the pictures that are shown have a format of their own, which the program gives with the memory for them. When it's an sRGB one, a program that draws in light
  leaves it to the copying to turn it; without that everything is dark and its colours too strong
- `paint.h` is what a painter is told, and there are two: OpenGL's on a PC (`paint_gl.cpp`) and deko3d's on the Switch 1 (`switch/paint_dk.cpp`)
- parts of shaders are made by two threads, as soon as they're met, and kept on the card. The compiler's locks were empty before: several
  threads wrote over each other's types, and one part in some hundreds came out wrong. With them real, a race detector sees nothing in 330 parts by three
  threads (69 without)
- the same text comes from many of the console's shaders (2 900 of them were 360): each is made once
- a program between the vertices and the pixels, the chip's geometry one, is made a geometry shader. The console has three programs for it: the vertices' gives to a ring
  in memory, this one reads there and gives to another, and at each corner a third one gives the pixels what that has. The first ring is what goes from one stage to
  the next here, and the third is written out at each corner within the second. A game makes its level's ground and blocks with it, each from one point
- a copy to a picture kept in plain rows is done at once and not by the chip's list: a program that asks for one reads it right after. A game measures its scene's light so
- a program can say that its corners come in the picture's pixels, with no viewport (`GX2SetSpecialState`, and lists of its own that do the same): they go
  through one of 8192 by 8192 that the end of their program takes off
- a picture of three dimensions is drawn slice by slice (a game's table of colors for its last touch): the console's library didn't let a slice be chosen
  (`third_party/deko3d/PATCHES.md`, 4), all went on the first one, and everything came out violet with a black sky
- places are worked out as `precise` in the vertices' programs. Programs draw a thing twice with two shaders and count on the same depth to the last bit, and the
  compiler joined products and sums in one and not in the other: black patches where they fought

## The cores of a Switch

The program's main processor on the first, the painter on the second, its two others, the sound and the log on the third; the parts' makers on the first and the third, behind them.
On this system a thread never runs while a more important one wants its core. So the painter is above the program: who holds a lock that the painter waits
for gets the painter's importance, and with the program's own it would never have its turn on the program's core. The game stopped there, for ever.

## Two screens

`switch/screens.cpp`, after Toronja Loader's: the television's alone, the GamePad's alone, side by side, the television's large, one over the other,
and the GamePad's in a corner over it, larger or smaller; and any of them with the screens changed for each other. There are three choices, each with its layout: here,
here while another console has Toronja Link, and what that one gets. L3 and R3 together go to the next one of whoever pressed them, and held for two thirds of a
second change the screens. The settings are the other games' own (`src/front/settings.cpp`, `chosen.cpp`), with the pages a Wii U game has a use for; over a game its
clock and its processors stop.

## The players

`players.cpp` makes what each one holds, as `src/input/controls.h` says it for any game, into what the program asks for: one of them has the GamePad, the rest are on
channels in their order. No console is needed to try it (`tests/players.cpp`).

- both libraries use one frame: to the left, up from the buttons, and to the front; accelerations in g, turns in turns a second. Which way each one is comes from both, and
  the program is given it as three directions
- L3 held makes the right stick a finger on the GamePad's screen, and ZR its touch; pressed and let go with nothing else, it goes to the program afterwards, for four fields
- a remote is asked for two hundred times a second and the hands are looked at sixty: each field makes three or four moments, with what's between
- to a program that never says it knows the Pro Controller (`WPADEnableURCC`), it's a Classic one, as on the console
- whoever connects is told to the program by the thread that library would have, and not in the middle of what it's doing

## Amiibos

`nfp.cpp` is the library as programs see it, with its states and its answers; `amiibo.cpp` the readers: this console's own (`switch/amiibo.cpp`), and that of the
one with Toronja Link. A thread of its own asks them, only while a program looks for a figure: a reader may take a second to answer, and a game can't wait for it.

- it's the system that opens a figure, checks it and writes it (`nfp:dbg`, whose GetAll says whether it has an owner, and which program's area it has). So no keys are needed, and what's
  written is what the console itself would write
- the area has 0xD8 bytes, the same ones for a Wii U, a 3DS and a Switch, and the program's number opens it
- a program asks for a figure's writing and looks at an event. It isn't told it's done until the figure says so. With Toronja Link it's asked for again until there's an answer, six
  seconds at most
- a program that wants an owner for a figure opens an applet. That's the Switch's own

`tests/amiibo.py` tries all of it with a console that isn't there. Of the games at hand one looks for figures, on its own when its editor opens, and takes a made up one
from Toronja Link's for what it gives; none writes to them, so that has been tried with the test's (`reader=`) alone.

## Trying it

On a PC, with WSL: `wiiu/build.sh x86` and `a64`, and `wiiu/pc.cpp` says how it's told what to press and to keep pictures. In its environment, `LACKS=1` tells the system's functions
a program wants and aren't written, `CALLED=piece-of-a-name` or `CALLED_FROM=hex-hex` (with `NO_DIRECT=1`) each call of some of them, `WATCH=hex,hex` each time the program goes through
those places of its own, with a function's arguments and their text, and `FILES=1` the files it looks for. The console's program takes `game [name=value ...]`,
or, where nothing gives a program its arguments, the lines of `cachalote/wiiu/test.txt`: `keys=FROM-TO:a,...` by fields, `layout=N`, `fields=N`,
`link=1` for Toronja Link, `reader=FROM-TO` to look for an amiibo in those fields and write to it, `days=N` for a calendar that many ahead, `cores=1` to 3, `sheet=1` for all that's drawn on to be seen in rows, `prof=FIELD` for twenty five seconds of where the time goes, `calls=1` for the system's functions
most called, `laps=1` for the chip's time by picture drawn on, and `laps=2` by drawing too, with the costliest programs' texts. Its log is
`cachalote/wiiu/log.txt`, with what each ten seconds were like. `tests/wiiudisc.py` tries the discs' reader with images made up, keys included. On a PC `amiibo=FILE` puts a
figure of 540 or 664 bytes that `tests/amiibo.py` makes, `link=1` waits for Toronja Link, and `who`, `kind`, `leaves`, `point` and `down` are the players' (`pc.cpp`).

## What isn't there

The Switch 2; updates and more content of a game; the microphone and the camera; the network; what a remote's own speaker plays; the sound's echoes and other
effects; what a program between gives to several slices at once; cube pictures are written but not tried.
