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

- `.wua`: an archive of decrypted titles, in blocks of 64 KB packed with zstd. The first one that isn't an update is used, with each file its update has in place of its own. `tools/wua.py` makes
  one from folders, on a PC
- a folder with `code`, `content` and `meta` in it, and another in `update` if there's one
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
- Their linker, besides, makes one piece of what the ends of many functions have alike, and calls it. Such a piece knows no convention: it may compare something and return for its caller to look,
  or load any register. What's needed after a call that no function would hand back is asked of all the returns the callee may end at (`Tr::analyse`, at its end). A game's
  texts said "(null)" without it. Only for these programs: after any call by address nearly every register is wanted, so nearly every function keeps its temporaries, and a
  heavy game of the Wii lost a tenth of its time to that
- The translator is the Wii's, with what this one has more: the second half of the quantization registers, loads and stores of 64 bits
  reserved, the time base in a register, its own number. Its memory is one block with each part where programs see it, so an access is one instruction
- The program, some 2.3 million instructions, is made whole before it starts, with its calls of the system's; the few places that only a pointer
  tells of are made as they're met
- Programs fill a processor's idle time with waiting that never waits: a thread that sends itself a message and reads it, for ever, to see whether
  the network answers. There are no idle processors here. A thread that reads its own messages one after another rests a millisecond each time. That one
  took 18 of the 20.7 million instructions a field of its processor
- Others let the rest go first again and again (`OSYieldThread`) until the chip is done with something. When one does it from the same place 32 times in a row with next to
  nothing in between, its processor rests, a thirtieth of a millisecond at most each time: a game's main processor went from 99% busy to 51%.

## Its system

`rpx.cpp` loads the executable and joins its imports: each file here says which functions it has (`Exports`), and what nobody has is told once in the log
and answers 0. `os.cpp` has threads, their waiting, and time; `heaps.cpp` memory; `system.cpp` and `others.cpp` settings, users, applets and the network,
which says there's none; `files.cpp` the game's folders and its saves, by a thread of its own as programs expect; `pads.cpp` the GamePad, `padscore.cpp` the other four controllers
and `nfp.cpp` amiibos, all three below; `ax.cpp` the sound;
`dialogs.cpp` the keyboard and the errors' window, which are the host's.

Some programs bring libraries of their own beside them (`code/*.rpl`). Each is loaded with its imports joined to the program's, to the system's or to each other's, whichever has the function; all are
made for the same places, so all but the program itself go somewhere else and their addresses are moved. They begin in the order they need each other, before the program does, and
`OSDynLoad_Acquire` finds them by name. What each thread has for itself (`__tls_get_addr`) is made the first time a thread asks for it.

A function that nobody has answers 0, which most programs take for "done". One that promises an answer later (`...Async`) can't: nobody would ever send it, and the program would wait for
ever. It's told that it failed, and so are the network's.

A program may give the system one function, `__preinit_user`, which goes before anything else of its own: it's shown where the three heaps are, makes its own and leaves those
there. One takes all of the memory so and never had another heap: what this system needs for itself (locks, a console's object) comes from memory apart (`system_alloc`).

`tasks.cpp` has the queues of tasks (`MP...`): three processors come to one at once and share out what's in it, thousands of times a second in a game that moves cloth and wool so.
They wait for each other at a `Rendezvous`, which is sixteen bytes: with twenty here, each wrote over the next one's, and all three waited for ever.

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
- `paint.h` is what a painter is told, and there are two: OpenGL's on a PC (`paint_gl.cpp`) and deko3d's on the consoles (`switch/paint_dk.cpp`)
- parts of shaders are made by two threads, as soon as they're met, and kept on the card. The compiler's locks were empty before: several
  threads wrote over each other's types, and one part in some hundreds came out wrong. With them real, a race detector sees nothing in 330 parts by three
  threads (69 without)
- the same text comes from many of the console's shaders (2 900 of them were 360): each is made once. But to know it was the same it had to be written, a millisecond or more of each, and a new place
  of a level brings some dozens at once. What each became is kept on the card too (`became.bin`), by all that its text depends on: the next time none of those that are known is written.
  Another build writes them all again, for it may do it otherwise
- what the program has said that it wrote (it empties its caches of it) is what's looked at again: pictures by a sum of what they have, vertices turned once more. A game empties them of nothing at all, zero
  bytes, a few times a second, and that was taken for the whole memory: all the pictures of a place were summed again, 65 ms each time. Copies that empty the caches themselves
  (`OSBlockMove`) and those that go past them (`LCStoreDMABlocks`) do say what they wrote
- a program may keep its drawings in lists of its own and call them (`GX2CallDisplayList`): they go to the painter as they're called, not when the picture ends, so it's drawing while the program goes on
- a picture that isn't there at its field is taken as shown as soon as it is, and not at the next field: a millisecond too much was a whole field more for a program that waits for it
- a program between the vertices and the pixels, the chip's geometry one, is made a geometry shader. The console has three programs for it: the vertices' gives to a ring
  in memory, this one reads there and gives to another, and at each corner a third one gives the pixels what that has. The first ring is what goes from one stage to
  the next here, and the third is written out at each corner within the second. A game makes its level's ground and blocks with it, each from one point
- what a program of the vertices **writes to memory** (stream out) is done by the processor (`stream.cpp`): a game has its characters' shapes mixed there, some thousand points a
  picture, and draws them after. The program is turned once into steps, with what never changes worked out before, and goes through thirty two points at a time (`alu.h` has what's
  common with `shader.cpp`). deko3d doesn't offer the chip's own way
- a copy to a picture kept in plain rows is done at once and not by the chip's list: a program that asks for one reads it right after. A game measures its scene's light so
- a program can say that its corners come in the picture's pixels, with no viewport (`GX2SetSpecialState`, and lists of its own that do the same): they go
  through one of 8192 by 8192 that the end of their program takes off
- a picture of three dimensions is drawn slice by slice (a game's table of colors for its last touch): the console's library didn't let a slice be chosen
  (`third_party/deko3d/PATCHES.md`, 4), all went on the first one, and everything came out violet with a black sky
- **what isn't drawn.** A program draws two screens, and often each from the beginning. Which picture is read to make which is followed (`gpu.cpp`, `choose_screens`), so it's known what ends in one
  screen alone. Of a screen nobody has in front, nothing is drawn: that's every layout with one of them. When both are seen and the chip's time doesn't reach, what ends in the smaller one alone is
  drawn in one picture of two, up to four, and what's on it stays meanwhile. The painter says what a picture takes with it and without (`took`), and the log how it was settled. A picture that's
  begun to be drawn a moment ago, or that the other screen read in the last two seconds, is never left out. In a level of a game drawn by hand, from 43 to 48 pictures a second to 59 or 60. The
  television's come out the same to the last point (`WITHOUT=2` and `WHOLE=3`, on a PC)
- **dynamic resolution.** The pictures as large as a screen or more are drawn at seven or six eighths of their size, down to half if it's been chosen so, when the chip doesn't reach (`size`, the same
  `Sizer` as a GameCube's). What's told to the chip in points is made smaller (`View::k`), what's read from 0 to 1 doesn't notice, and the console's screen makes it large again. A picture goes back to its whole
  size for good, and the log says why, if a program asks how many points it has or reads them one by one, or if it's drawn on along with one that isn't smaller. Where a program asks at what
  point it is, it's told the one it would be at. One program asks for a picture each two fields whenever one was late, and goes on as fast as it can: what it gives is looked at too (`asks_for`), or its
  size would be thought right at half the speed. A level of it with 620 drawings went from 47 pictures a second to 58
- a program may use all of the chip's sixteen places for blocks of numbers, and ours need two: the registers, and what an alpha test compares with. They go wherever that program leaves room
  (`Places`), not always in the same ones: a thing with both came out black on the console
- a part that's still being compiled holds the picture, for a second in the worst. Not so for what's seen through, over pictures drawn again each time: smoke, sparks, a flash. It's missing until it's
  ready. The first blow in a game stopped it for seven seconds; now it hardly goes below its speed
- a rectangle may be told by three of its corners, and more than one at once: what's over the whole screen is drawn so by many programs. The Switch's chip knows such a thing by itself
  (`fillRectangleEnable`); with OpenGL a geometry shader makes the fourth corner. With `RECTS=1`, on a PC, those of four corners go by three, to try it
- places are worked out as `precise` in the vertices' programs. Programs draw a thing twice with two shaders and count on the same depth to the last bit, and the
  compiler joined products and sums in one and not in the other: black patches where they fought

## The cores of a Switch

The program's main processor on the first, the painter on the second, its two others, the sound and the log on the third; the parts' makers on the first and the third, behind them.
On this system a thread never runs while a more important one wants its core. So the painter is above the program: who holds a lock that the painter waits
for gets the painter's importance, and with the program's own it would never have its turn on the program's core. The game stopped there, for ever.

## The Switch 2

The same program, made for it (`TARGET=switch2`, `build/wiiu2`). What's not the same:

- **the chip**: drako3d has deko3d's calls for it (`third_party/drako3d`), so the painter is one. The command lists have memory of their own that the chip keeps no copy of.
  Its compiler is another, uam2 (`third_party/uam2rt`), with the rule that zero times anything is zero put in it here. That one makes a part at a time and needs 8 MB of
  stack: one maker, on a core of its own if the system gives a fourth, and nobody makes a part in his own thread. What it makes is kept apart (`shaders2.bin`):
  a card may be in one console today and in the other tomorrow. `tests/programs.py` gives it games' parts on a PC
- **the memory**: a program is given some 9 GB, so the Wii U's 4 GB of addresses are one block, and no access can fault
- **the made code** is written in a copy that kaiHEN puts where it runs, each time some is made. It's only added to, never changed where it runs, so three processors may be in it
- its own screen has 1080 lines, and in its player's hands all of them are drawn
- whoever's next runs in the same process, and takes for zeros the memory its library is given: at the end it's wiped (`switch/leave.cpp`, in the main program too)

## Films

A program gives the library `h264` one picture's bytes after another, and memory for what comes out, in `film.cpp`. The decoder is one of our own (`h264.h`): the profiles the console's has, one
frame a picture and no fields; its loops for each kind of point are in `h264_neon.h`. The Switch has a decoder, but homebrew can't count on it with either console's libraries, and these films are small.

- the pictures are decoded by a thread at the side while the program's waits, as it would for the console's. The lines' edges are smoothed by a second one, some rows behind the first: the rows that the
  next ones are made from are kept as they were (`over`)
- that chip writes past the caches and so do we, so a program says nothing of it: the painter is told of each picture's memory (`gpu_changed`), as for what the disc writes. Without it the first
  pictures were shown over and over, those of each place for the first time
- what all of a film may have takes over a megabyte (`Decoder`): never in a thread's stack, which is smaller than that. Both builds warn of whatever takes more than 64 KB of it
- which way each bit goes is found without a jump (`Arithmetic`): nobody can foresee those, and they were a third of the time
- `tests/h264test.cpp` writes a film's pictures, and `tests/h264test.py` compares them with those of a decoder that's on the PC. 900 of one film are the same but for the rounding of its colors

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
- a button held may be told again and again to a program that asks for it (`VPADSetBtnRepeat`, `KPADSetBtnRepeat`): menus are moved so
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
or, where nothing gives a program its arguments, the lines of `cachalote/wiiu/test.txt`: `keys=FROM-TO:a,...` by fields, `layout=N`, `fields=N`, names in capitals as those
a PC reads from its environment (`FRESH=1`: as if no part had ever been compiled; `FLIPS=1` and `LISTS=1`: late pictures at the next field and lists called at the picture's end, as it was once; `PAINT=HASH:EXPRESSION`: that part paints what it has worked out),
`link=1` for Toronja Link, `reader=FROM-TO` to look for an amiibo in those fields and write to it, `days=N` for a calendar that many ahead, `cores=1` to 3, `sheet=1` for all that's drawn on to be seen in rows, `prof=FIELD` for twenty five seconds of where the time goes, `calls=1` for the system's functions
most called, `smaller=1` or `2` for the dynamic resolution and `eighths=4` to `8` for a size that stays, `laps=1` for the chip's time by picture drawn on, and `laps=2` by drawing too, with the costliest programs' texts, `tell=1` for the last things the painter was told to be written if the chip stops, `slow=MS` for each
picture that takes more than that, and whose the time was. Its log is
`cachalote/wiiu/log.txt`, with what each ten seconds were like. `tests/wiiudisc.py` tries the discs' reader with images made up, keys included. `tests/cafe` is a Wii U program of our
own, made with devkitPro's kit (`build.py`), that asks the system for what few games do, and says of each whether it was as it should: threads and what they wait for, heaps, files and saves
in their three ways of answering, libraries of its own, sound; and it draws a sheet that `look.py` checks by its colors. On a PC `amiibo=FILE` puts a
figure of 540 or 664 bytes that `tests/amiibo.py` makes, `link=1` waits for Toronja Link, and `who`, `kind`, `leaves`, `point` and `down` are the players' (`pc.cpp`).

## What isn't there

The camera; the network; what a remote's own speaker plays; the sound's echoes and other effects, whose buses go by as they are; what a program between gives to several slices at once, or
writes to memory; drawings cut into pieces by the chip (tessellation); how many points of a thing are seen, which is told as all of them.
