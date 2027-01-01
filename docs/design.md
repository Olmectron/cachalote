# How it's made

## The program: PowerPC to AArch64, before it runs

PowerPC instructions are four bytes each, always aligned, and the programs' files say which parts are code. So nothing has to be searched
for: `translate()` goes over every word of the text sections once and makes AArch64 code from it. A big Wii program, 1.35 million
instructions, takes a few seconds and 26 MB. What isn't there yet at that moment, code loaded later from the disc, is translated with
`translate_from()` when something first jumps to it. When a program writes over code (it tells the processor's cache), that code is
forgotten.

- **Two versions of each instruction.** `ppc_step` (`src/ppc/step.cpp`) does one instruction in C++. It's the reference the translator is
  checked against, and does the rare ones for it: about 0.2 % of a program's instructions are left to it.
- **Registers.** The most used guest registers live in host registers, always the same ones: r0, r1, r3 to r13, r26 to r31, CTR,
  f0 to f15 and f22 to f31. The others are in `Cpu`. Nothing is moved around at calls. The six floats without one are those least used: compilers take what a
  callee keeps from f31 down, and what's written by hand goes a little past f13. It was f26 to f31 before, and a program's matrices went to memory and back.
- **What a function hands back.** A float is kept in one of three forms, whichever its last instruction left, and is made a double, as the rest of the program takes it, where
  it's still needed at a call or a return. Only f1 to f4 and what a callee keeps are handed back, by the compilers' convention. A game's own assembler has its own: one that skins its characters
  leaves a bone's matrix in f0 to f7, for the functions that take the points through it. What was in f0 and f6 stayed as it was, and was read as something else: each cape's points went out of sight.
  So for functions that work with pairs, which the compilers don't, what the code after each of their calls reads is looked at, and that's handed back too.
- **Memory.** The console's physical memory is one block of the host's, so an address needs only a mask and an addition. Hardware's
  registers have bit 27 of their address set: one test tells them from memory, on every access whose base register may hold one. The
  stack's and the small data areas' registers (r1, r2, r13) never do, and aren't tested. That's an assumption about programs, not a rule of
  the processor.
- **Memory at each of its addresses** (`Code::faults`: the Switch 1, and the PC's tests on AArch64). There the block is 4 GB of addresses with the
  memory mapped wherever the console has it, so an access is one instruction, with no mask and no test. One that isn't to memory stops the
  processor, the fault is taken (`switch/memory.cpp`), and that access is written over with a branch to the way that asks C++ (`code_fault`): each
  stops once. Some 150 of a program's do. It takes the program's own handle, which the homebrew loader gives; without it, or on the Switch 2, it's
  the way above. `NOFAULTS=1` on the PC and `:masks` among the console's keys ask for that one.
- **Big pages.** That memory and the made code are aligned as the processor's pages of 2 MB are. A program's code is some 20 MB that run all over,
  and libnx puts it at any address, by pages of 4 KB: the processor's own list of pages is too short for that (`:small` among the keys: as it was).
- **The graphics FIFO** is written to in rows. Where the next byte goes is read once for a row and put back at its end, and the slow paths between
  see it up to date: on the Switch 1 a write went from 6.1 cycles to 1.75. A write 0x8000 below a register nothing is known of is taken for one
  after a look at the register (0xCC010000 made in another block). Pairs sent there as small numbers, by a register with the very address, were done whole by
  who does any instruction that reaches the hardware: some programs write all their vertices so, 5000 a field, a millisecond and a half of it. Now the slow path asks first whether
  it's that door (`psq_out`), and turns them into numbers itself
  When the program's list is full and its reader stands at a breakpoint, what was written waits in the row: over what's there it broke the list, and
  the game with it.
- **When a field's picture is taken**: when the program says its address, or a little after it was copied if all its pictures go to one place (over
  the one that was seen: taken before it, the picture of before was shown again and that one never); 13 lines into the field at the latest.
- **The time base** is told from the cycles so far, with no call: programs look at it at each interrupt.
- **Jumps.** Direct ones are direct. Others go through a table of pages, 1024 instructions each, that gives the code of any address.
- **Flags** are kept as "the comparison that made them" until something needs them; most are used by the next branch and never written.
- **Paired singles** go in the two halves of a host vector as doubles. Results are rounded to single where the console does. Going back and forth
  between the two precisions was much of the work of a small processor, so inside a unit each register also has a form: doubles, one single,
  or two. An operation whose sources are singles, and whose result is rounded anyway, is done in singles where that gives the same bits.
- **Numbers too small for a normal float** are 0 as an operation's result: every program's system turns that mode on, and some count on it (a game
  asked whether a length's square was 0 before dividing by the length; with 7e-41 there it went on with an infinite speed, and a ray of its physics
  never ended). The host has the same mode, but its conversions between the two precisions lose such numbers as well, and programs copy data of any
  kind with these registers: small integers look just like that. So what may have come from memory (`may`) and will be stored as it is (`moved`)
  is converted with its fraction put aside. Followed through a whole unit, that's a few instructions in about 32,000 places a field.
  A function's arguments and what it gives back may be such numbers too: a program that reads floats with their bytes the other way around passes them, as they are, to the function that
  turns them, and 0.5 the other way around is 0x0000003F. It got 0, took something of size 0 for its answer, and waited forever
- **Calls** leave their return address in a small ring beside the guest's own. A return looks there first and jumps straight to where the call
  was made, which the processor predicts; if the address isn't the same, by the table.
- **What's rare is out of the way**: accesses to hardware, slices that end and the like are written after the unit, so that what usually runs is
  together in the caches.

- **A result's class** (the five bits that say positive, zero, not a number...) is nearly never read, so no operation writes it. Where a program does read it
  (`mcrfs` of those fields), the way back is followed to the instruction that made the number and the class is told from its register (`classed_by`). An arc tangent of the
  maker's library asks for it, and with zero there a car's direction was wrong.
- **Rounding.** A program may choose another way for a while (down, to turn a number into a whole one): `fctiw` looks at it. The rest of the operations always round to the nearest.
- **Addresses given by tables.** Nearly every program uses the blocks that map all of memory at 0x80000000, and an address says by itself where it is. One had its cars' data at
  an address only its page tables knew (`ppc_mapped`): the access faults as those to hardware do, and the tables are walked in C++. The tables' own registers and the blocks' read
  back as they were written. On the Switch 2, where accesses don't fault, a program that
  gives the tables' register something is translated again, with its addresses looked at for those, too: they have a bit that memory's don't. The locked cache's have it as well, and take the
  slow way there.

- **What a loop keeps from one time round to the next.** Each block that's jumped to used to start with nothing known: which registers are floats, and that floating point may be used,
  was found again each time round. Now it's worked out for a whole range, from all the ways to each block (`State`), and a branch makes what's missing only on the way that's taken.
  Who comes by the table of places has a door of its own, that makes it all. With which registers are needed after each instruction known to the bit (`Change`), an animation's loops and a
  scene's matrices take a quarter less
- **And in what's loaded while the program runs** (`Tr::apart`): a module, or a piece found on the way. Code that isn't here may come to any block of it with anything in the registers, so for long
  nothing was expected there, and each branch of a "the smaller of the two" made doubles of two floats and floats of them again. Now what the ways that are here say is believed, and the door looks at who
  comes by the table: if a register isn't a float after all (`stubs.floats`, to the last bit) the program stops for a moment (`Cpu::trap` 2), and that block gets a second version where nothing's expected, which is
  where the table sends from then on (`translate_apart`). It was 12 to 14 % of the processor's time in a program that has all of its game in such pieces. The same runs with the floats expected and without end with the
  same memory, but for what saved contexts have of registers nobody needs
- **Loops that copy a byte at a time** are what most compilers' `memcpy` is for these consoles, and the sound's and the disc's go through them: 5 to 10 % of some programs. At the loop's beginning
  (`Tr::copies`), if there are more than two dozen to go, all but the last are done at once by C++ (`OP_COPY`), as many as the slice has cycles for, one by one if they overlap as a pattern does. The loop itself does the
  last, and leaves in the registers what it leaves. Those loops were also the ones whose writes had gone for good to the slow way, as they'd copied to the hardware's memory once: memory is the first thing it looks at now
- **The formats of quantized loads** are in registers a program may write at any time. Nearly none touches the first one, which says "floats": it's taken for that, and a program that does
  write it is translated again (`Code::floats0`)
  The others' formats, fixed point ones, are guessed: programs set them in one place, once, and the value each is given by a constant most times (`Code::usual`) is taken for what
  it has. Such a load or store looks at the register, and if it's that, converts in place: a load of its half, a comparison, and the two or three instructions that kind of number takes. If it isn't, it asks a piece
  that knows them all. A film a game decodes by itself was a tenth of its time in those pieces, and is a sixtieth
  What a program gives a register nearest by is believed before what's given most times: each library has its own. A decoder of films is 24 KB and gives its own only at its beginning, so for rows of
  eight bytes it's looked for within 32 KB (`Tr::near`): with 12, half of one went by the pieces, and a screen with a film behind made 54 pictures a second and not 60
- **What a temporary has.** Eleven of the console's registers have no host's one, and a program with many in use, a film's again, works on one of those several times in a row: each instruction read it back
  from `Cpu` just after the last had put it there, and a fourth of the time was that. Every instruction that's written is looked at as it goes (`track`): which of the three temporaries are the same as which register. What
  isn't known to leave them alone makes them forgotten, and so does any place something may come to
- **The registers needed after each place** are found from the end to the beginning, for as long as something changes, and calls join all of a program into one. In pieces of 32 instructions, with only those gone over
  again whose answer something new depends on, a program of 360 thousand instructions takes 0.65 s in all where it took 2
- **The locked cache's DMA** has a piece of code of its own (`stubs.locked`): some programs send everything through it, a few hundred bytes each time, and each asked C++
  It reads memory that isn't in the host's caches, so it asks for what comes next before each copy
- **The pipe to the graphics chip** is 32 bytes of addresses that all mean the same (0xCC008000 to 0xCC00801F): one program writes a vertex with offsets, as if they were a structure. Any of them goes the short way
- Smaller: a `cror` that only makes "less or equal" is one condition of the host's; what multiplies and adds whole numbers is one instruction
- The processor's estimates of one over a number and over its square root are its own to the last bit (`estimates.h`). They were the host's, better ones, and that was worse: from
  an estimate so many bits right, one step of Newton's ends a bit below what's right, always, while from a better one it may end a bit above. So a direction came out a bit longer than
  one, and a program that asks for its angle stopped: a race hung each time somebody began the second lap of one of its tracks. The chip goes along 32 straight
  lines, whose starts and slopes have few bits; they can be worked out, each being the nearest to its piece of the curve. It takes as long as the host's estimate and its step did
- **System calls.** Programs end each cleaning of the cache with one, thousands in a field, and what the consoles' systems have there only waits for the memory. Going through the exception
  each time could be seen in a field. `sys_syscall` looks at what's there; when it's that (`Cpu::plain_call`), only what it leaves in the registers is done, in place. The end of an interrupt (`rfi`) and
  XER are done in translated code too
- **Pairs with a varying scale.** A few programs give a quantized format's register a scale for each model, so it's nearly never the one it was guessed to be. The kind of number is
  the same each time: that's what's looked at then, and the scale goes by a table
- **Code linked while the program runs.** Many programs have parts of theirs in files, that they put in memory and link by themselves. Translated as something jumps to it, each function was one unit, with
  nothing known of who calls it. The program's own list of them (`System::a_module`) says where each one's code is: it's done whole, as the program's is, with every function open to calls from outside
- **A branch that counts and asks**, `bdnzt` and its like, has two ways out, and a comparison not made yet has to be made for both. It was for one, and the other read an older one.
  `tests/difftest.cpp` found it, one round in some thousands

Time goes by one cycle for each instruction. Code runs in slices that end when the next thing is due (a line of the picture, a sound buffer,
an answer from the disc), and loops that only wait are skipped to that moment.

**Waiting.** The translator knows the simplest loops by their instructions. The rest are found while the program runs (`still.h`): now and then, at a slice's start, its instructions are
done one by one, and if it comes back to a place with the same registers, with what it wrote as it was, and without having asked anything of the hardware, it'll go round until something
happens. Its places are remembered, so the next times it's seen at once. Such rounds go from 3 instructions to 850: a list of tasks looked at again and again, a loader that asks whether
there's anything to load. In a game of the list that was 9 ms of each field, in another's fights 12. The first round may differ from the rest in a flag that nobody reads, so the state it's
compared with is taken anew after 64 instructions, 128, 256...

- *Loops that look at the clock*, to give up after so long. What they make of the time differs in each round, so they never come back to the same. Such a round is done again as if
  some lines of the picture had gone by, and once more with the registers that may hold the time spoilt: if both come back to the same, nothing depends on them till then, and that
  much is saved; twice as much is tried the next time. The registers that may hold it are those no routine keeps for another, the floating point ones
  too: a game that waits in milliseconds, with fractions, for the next picture of its films spent 41% of the processor's time there, on the Switch 1, and its films didn't keep up
  (52 to 60 a second and the sound cut; 16 to 19 ms of work a picture, and 9 since)
- *Words that change by themselves*, and may be nobody's: registers an interrupt left where a thread keeps its own. One is tried with another number in it, with the one it had before,
  with 0 and with all its bits; if the round goes on in all four, it isn't looked at again. With just any other number it wasn't enough: a program waited for its count of pictures on their way
  to be 0, went on waiting with nearly every number but that one, and was left asleep for two fields when it came. It went at thirty pictures a second for the rest of the game, in two runs of five.
  And since a word may matter only when another says so, those are tried again whenever a round is looked for. The doubts are tried one by one, and only those that change something
  are blamed: tried all at once, a guilty one took the innocent with it
  Where the graphics chip's list is, how far it's written and how far it's read, are as good as memory here: nothing changes them but the program and what it's told. So they're among the words a
  round reads (`as_memory`). A game has a thread at the bottom that looks at them for ever and lets the others go first: half its speed went there, with a black screen even
- *The same wait with other values.* What it reads may take turns among a few: whose the floating point registers are, for one. The last sixteen rounds are remembered, several of them maybe of
  the same place, and the one that fits what's there now is taken. With one form of each, a program looked for its waits 15 times a field, 3.4 ms; with several, 2 times, and 1.1 ms
- *After an interrupt* the program comes back, as a rule, to the same wait. The place where the round starts is left without code meanwhile, so it's seen on arriving there, with
  nothing to go through. The floating point registers aren't compared if the round doesn't use them: they may be another thread's by then. With both, looking for the waits of a game that has
  thousands of interrupts a second went from 3 ms a field to 0.6
- *The same function in several threads.* A place is where the processor is *and* its stack: one that all of a program's threads wait in looked like one long round that never closed.
  With each its own, a race went from 50 to 57 fields a second to 60. A long round that turns out not to be one is tried less and less often, up to twice a second

## The hardware

Not emulated below what programs can see:

| Part | Where | How |
|---|---|---|
| graphics | `src/gx` | the command stream is read as the chip does; each set of texture stages becomes a program for the host's (`shaders.cpp`) |
| sound | `src/hw/dsp.cpp`, `ax_sound.cpp`, `own_sound.cpp` | the sound programs aren't run: what the three known families do is done in C++ |
| disc | `src/disc` | read straight from the image, Wii partitions decrypted, RVZ unpacked with an own Zstandard decoder (`zstd.cpp`) |
| cards, clock | `src/hw/system.cpp` | the serial chips' commands, a card's image kept in a file |
| the Wii's second processor | `src/hw/ios.cpp`, `nand.cpp` | requests to its system are answered; its files are in memory and in folders on the card (Saves, below) |
| remotes | `src/hw/bluetooth.cpp`, `remote.cpp` | the Bluetooth chip's commands, L2CAP's channels, and a remote behind them that sends its reports |

A few things programs insist on, learnt the slow way:

- the end of free memory is in two places at 0x3110 and 0x3128 on the Wii: the first must be below the disc's file table, the second must
  agree with where the second processor's memory starts, or a game lacks a few hundred kilobytes
- the pixel engine's control register reads back without its event bits: a program that reads and writes it would clear events it hasn't seen
- a program may give the graphics chip addresses with bits the console doesn't have (a GameCube's has 26): they're left out, all by one function (`System::bus`). One that
  did had its letters' texture looked for where there's nothing
- a remote says whether its speaker is on in the report of its state. A program that doesn't see it there never sends it a sound
- and it reports 200 times a second. The libraries count what comes in each hundredth of a second: with one instead of two the signal is a bad one, and
  the speaker gets nothing
- a remote must be in the console's settings file *and* its key in the Bluetooth chip, or the program hangs up on it
- a memory card's reads wait four bytes, not 128 as one may read
- a memory card says that something is written a while after it was sent it (`Card::writing`), never at once: a program that makes a file asks for it, and
  only then notes that it's waiting. Told before that, it waited for ever
- the console's library has virtual memory: 32 MB at 7E000000, whose pages it brings from the sound's memory as they're touched and missing. Those are
  plain memory here (`Cpu::window`): nothing is ever missing, and nothing has to be brought
- a program can have code of its own in that virtual memory, modules that it links there: what's executed is read where that memory is (`code_place`), and going on there is no fault. The same
  program makes lists of commands of one line, 32 bytes, whose beginning and end are the same address
- the beam's interrupts come at the middle of their line. They came when the half line they're in was over, so the one at the second half of the last line came in the next one: a program that
  looks where the beam is each time it's told, and begins once that's right, never did
- the copy to the sound's memory takes time, 246 cycles for each 32 bytes, and the program is told of its end by an interrupt. One asked for it and
  only then wrote down that it was under way: ended at once, it waited for ever for an end that had already been
- a voice that reaches its end is left at the place it would repeat from, also one that doesn't repeat. A library puts silence there and looks where
  the voice is to know that it ended: a game waited for ever for its hero's "let's go"
- a program that makes a list of drawing commands fills up the burst before it with zeros, points the processor's pipe at the list and then writes WPAR: what's
  left in the pipe is gone (`sys_gather_reset`). Kept, those zeros came first in the list, it was too long for its place by a few bytes, and it was thrown
  away: faces without eyes or a mouth
- a Wii has the messages between consoles even with nobody to send them to: `/dev/net/kd/request`, the time beside it, and the files the console's menu makes
  in `/shared2/wc24` (`make_messages`): settings, mailboxes, friends and their keys, what's to be fetched. A game that opened them after its first save took
  any one missing for a broken storage, and went no further
- a Wii's image may be kept in clear, with its hashes or without: the bytes at 0x60 and 0x61 of the disc's header say so
- the graphics stream can have a place where its reader stops: bit 1 of the control register says so, and bit 5 only that the program is told. Told, a program takes the second off and
  looks at the place at its leisure: with the stop gone too, the reader went past it, and two games waited for ever
- the settings chip says "sixty fields if you can" only in Europe. An American program that finds it set believes that its television isn't one it knows, and stops
- the Wii's first discs have a sound library of another age: its voices are 288 bytes, with changes for each of the three milliseconds as the GameCube's, a second filter of one pole
  where the later one has a biquad, and the voices' list and their mixing in two commands (`k_early`). It's told by the program that's sent to the sound's chip
- the console's own memory has two sets of letters, that old programs write with: `rom_font.cpp` makes the western one from this program's letters, packed as the original is.
  Nobody says where in its cell each letter is, and there are two readers of them. One takes a letter's width from the table and draws its cell from its left side; the other
  draws from eight points in, whatever the width says. That second one is known by three of its instructions when the letters are about to be read, and it's given letters that begin further in
- a disc's second header may carry arguments for the program. One with them takes the memory from the arguments up as its own: the disc's file
  table must lie above that header, never below, or it's wiped
- the end of a picture's drawing (the pixel engine's token, or its "finished") comes after the time the drawing takes, not with the command that asks for it. A copy of the frame buffer counts for some two
  thousand cycles more. A program that set its flag for "still drawing" after the command, and was told at once, waited for ever for the next one
- the pixel engine keeps the rectangle of the points it has written since the program said where to start, and a program reads it: one that turns its figures into
  pictures draws each pose, asks where it is, and copies that. With nothing but what it had written there itself, each was of 1022x1022 points, and it stopped when fifty of
  them didn't fit in their place. It's found out from the vertices (`Gx::into_box`), only while there's someone who asks
- the drive reads what's burnt at the center of a disc too (request 0xDA, 64 bytes): zeros and a one, the same on every disc from the factory. Programs from 2009
  on read it as they start; one that finds something else goes on as if nothing were wrong, and from three to ten minutes later, by chance, it says there was an
  error and stops
- the low memory of a Wii says which program runs, at 0x3180, and which one it was made for, at 0x3184. A game that compares the disc's name with those said that it was from another region
- a new memory card is made as the console's menu formats it (`card_format`), or every program begins by calling it corrupt
- a European console leaves its screen on in PAL when a program starts, telling of each field, and the program believes that rather than the
  value at 0xCC. The settings chip says "sixty fields if you can": programs that ask it go on at sixty by themselves
- a program may pass the time between pictures working: "do stir the random numbers while the field is the same". The translator knows that loop
  (`busy_wait`): something called again and again until a place in memory, read just before, changes. It goes round once between two events
- Nor are those in several blocks that leave everything as it was (`still_loop`): "now = count(); while (now - old < 1)", with what's called as simple
  as that, and the stack's words written before they're read. A Wii game did it 900,000 times a field: 23 s for its first 800 fields became 8.
  Reading with `lhzu` is reading too: a game that waits so for the sound memory at its start took 4 s more than it needed.
- flat pictures are often drawn exactly at the near end of the view: a rounding error must not cut them
- the sound memory's size is found by writing past its end and looking whether it's come back somewhere else. The first programs ask it another way, with its size register
  told another shape, and there the first 4 MB must be seen again after them, or they believe it's 8 MB and stop at a check of their own
- a copy of the depth in sixteen bits has its high byte where a color would be and the middle one in alpha. Games that keep a light's view of a room that way compare
  against it: with the bytes the other way around, everything it lights is covered in speckles
- a light nobody has set up is all zeros, its distance too. Nothing over nothing gives nothing on the chip; on another it isn't a number, and what it lights is black
- the reset of the drive alone (bit 2 of 0xCC003024 held at 0) isn't the console's: programs do it when they start. The console's own takes the program back to its beginning, with
  what's plugged and the settings as they are

### Game Boy Advances on the controller ports

`hw/joy.h`. Which port has what is a plan (`JoyPlan`: nothing, one run here, another console's), and it can be another in the middle of a game: what isn't in the new one
is unplugged, and the program sees that as it would on the console.

**Built in** (`joy_gba.cpp`): up to four of Toronja Loader's Advances run here, by the same thread that answers the ports. With more than one there's a second thread, that takes them from the
last on as the other goes from the first: with four, the program waited for them 2.7 ms a field and not 6.4, and went from 54 fields a second to 60. Their pictures go to the renderer as they are
(`Renderer::advance`) and it puts them beside the program's at the places `front/screens` gives (`Renderer::beside`): 21 ways in all for one to four of them, each a list of
rectangles of a 1920x1080 screen, tried by `tests/options.cpp` to be inside and apart. A controller has one of its player's screens at a time (`press_advances` in
the console's main.cpp). With equal cartridges in two of them, each has a file of its own for what it saves.

**Other consoles'.** An Advance answers to three questions (what it is, read a word, write a word) at once, and a game may ask hundreds of times a field: over a
network that can't be. So each player's Advance runs here too, unseen, by Toronja Loader's code (`GBA=<its source> bash switch/build.sh`), and only the
buttons travel. That is all behind a `JoyLink`; here is the rest:

- the link has a thread of its own (on the Switch 1, on the painter's core, before it). It's told to go on every 32 lines and at each field, and the
  program waits for it only when a question's time is over: 5 us a bit, the question's and the answer's. If the answer isn't there and the program
  is busy, it goes on for up to 1 ms more, as with the end of drawing; and the Advance may be a field behind, not more
- they come from console to console unless the game's settings say by the network, as Toronja Loader's Advance looks for them: only one way is looked at
- while nobody is there, looking for them can take what it takes: fields it couldn't attend to are left out. With somebody there they aren't
- the ports' own question, once a field or more, is the controllers', and an Advance doesn't answer it. It waits while another is on its way
- a program sent to an Advance with no cartridge is in cipher, and its key is made by a sound program of the library's, known by the 0xABBA of its
  first mail (`Dsp::joy_key`, whose comment says how both words are made). A game that does it was tried on a Switch 1:
  33440 bytes, sent three times to a player that came and went, and it started each time
- that player on the Switch 1: 0.9 ms a field waiting for the answers, 2.0 at most, in 16 minutes. When the player goes, the game itself says that
  the Advance was removed and shows its title again
- nobody touches the console's own controllers then, and its screen dimmed: it's told that something is being played, while a program runs
- a player's cartridge that isn't here (`/cachalote/roms`, or the card's own `/roms/gba`, `/roms/gbc`, `/roms/gb`) comes from their console by
  itself, and is kept in memory only: 16 MB took a few seconds by the network, at 60 fields a second meanwhile
- `tests/joy.sh` asks a make-believe Advance by the registers.
  `tests/joylink.sh` does it with the real one at the other end, another program on the same PC: a program sent and 15595 answers, none wrong,
  and none wrong with 5 datagrams in a hundred lost. `tests/cable` is a GameCube program that does the same by libogc: on the PC (`--gba`), and on a
  Switch 1 with a player on a PC of its network, 21 questions a field at 60 fields a second
- on the Switch 1, the same fight with a player's real cartridge running unseen here: 18.1 ms of work and 55 fields a second, against 16.6 to
  17.1 and 58 to 59 without it. The wait for it is half a millisecond a field; the rest is most likely the core it shares with the painter. This
  side never waits for the player: it goes on with the last buttons that came

## On the console: where the time goes

Measured on a Switch 2 in a race of 450 draws and 67000 vertices a field; the first version took 29 ms, 22 of them for graphics.

- **Vertices** are read by columns: one part of all of a primitive's vertices at a time, by a function made for its format, count and kind of
  index (`Plan`, `Column` in gx.h). A plan is kept until the program changes the format.
- **Uniforms go as changes** (`Changes`). A draw's are 4 KB, of which some hundreds of bytes are new. Written whole by one core and read by another, those of 1500 draws were a third of
  the painter's time; now a packet has the first ones whole and then only what's new, and deko3d has one buffer that's changed on the way between draws. 18 ms a picture went to 15.
  A wider scene (`wide.h`) works on the changes too: it writes over the two rows it alters where a draw has them, or gives it some of its own. (It had each draw's made whole first: 12 ms a
  picture for the painter where now it's 5, with 1250 draws.) `tests/wide.cpp` has both ways side by side
- **OpenGL** gets vertices, indexes and uniforms through rings that stay mapped (`Stream`), and is told only what changed. A texture unit is
  looked at again only when its registers, the textures' time or the frame buffer's copies changed. Now 8 ms for graphics.
- **Programs.** The driver makes what the chip runs at the first draw, some 30 ms each. `programs.bin` in the game's folder has the keys of
  all that were needed; at the start each draws a triangle of no size. The driver's own cache on the card was slower than making them again.
- **Storage.** The disc is read on one thread and saves are written on another (`Worker`), 128 KB at a time so that who reads needn't wait for all of it. What a Wii
  program leaves in `/tmp` isn't kept, as the console empties that folder: one left 36 MB there, all of it was written after each fight, and the log, then written by the
  program's thread, stopped the picture for 11 s. The log has a thread of its own too (`scribe`). The program is told that a reading is done after a
  drive's time, and waits only if it isn't. On the PC both are done at once, so tests are the same each time.
- **A Wii program's storage is kept as changes** (`store.h`, `nand.cpp`). It was one file, written whole after each save: 17 MB in a fight game that saves after each fight,
  8 to 10 s of a card on which the disc's readings waited. In memory it's now pieces of 16 KB, so a copy to be written costs nothing; on the card a list of what
  changed, each entry with its sum, put together at a start when it has grown. The file of before is read, and becomes one of these. A GameCube's memory card is still
  its plain file: what will change is written beside it first, then in it, by pieces of 8 KB
- **Files go through memory of their own** to the program's. The system takes away the pages it's writing a file to until it's done, and another core may be reading them: the one that shows a
  picture looks whether what it has of it is still so. Once in many starts that was a fault, on a program that read its files just over the pictures it had shown (`__wrap_fsFileRead`)
- Tried without any gain: OpenGL's threaded mode, and the program on another core than the driver's threads.
- **The memory a program begins with** is what the one before it had, as the loader opens one after another in the same process, and a part may not have come back: lent to one of the system's
  services that's still closing, or the stack of a thread nobody closed. Once a program fell at its start so, black and for good, on the first thing it made there. `switch/heap.cpp` looks at all of
  it before anything's taken: it waits for what's late, up to a second and a half, and leaves out what never comes. The log says so (`[heap]`), and at the end what we haven't given back
- Horizon lets a program read `cntpct_el0`, not `cntvct_el0`: the latter is a fault.
- **What the program's core does besides the program.** In a story's scene of 1200 to 1300 draws, with an Advance: 17.6 to 18.8 ms of work before,
  15 to 16.4 now, and 60 fields a second in place of 53 to 57. It was the FIFO in rows and the time base (translate.cpp), the threads' signals, the
  wait for the Advance, one copy less of the commands (`Feeder`), and the mix of the maker's own sound, four samples at a time with the same result
- The same again, for a fight of 110000 vertices a field in a big stage: 15.6 to 17.5 ms of work before, 50 to 57 fields a second; now 13.4 to 15.7,
  and 60. Memory at each of its addresses gave about 1 ms, the big pages 0.8, and the rest is less at each of three places:
  - AX's lists are mixed on the painter's core (`System::mixer`), and the program is told a quarter of a millisecond later or as soon as they are,
    and goes on meanwhile (`Dsp::mixed_yet`): the sound processor needs more than that too
  - the lists of drawing: a long one already walked is known by its two ends and its cost is remembered (`Feeder::List`); and as they come in the same
    order field after field, those two places ahead are fetched before they're needed (`Feeder::foresee`)
  - the CR as a whole and the special registers that are only kept are done in translated code, not by C++; and the ways out save registers by pairs
- A thread is woken only if it sleeps, and with the mutex free: each time is a call to the system, and who wakes wants the mutex (`Worker`).
  To sleep and be woken is 20 to 60 microseconds, though, and what the reader is given is most often less. So both sides look for as long as that before they sleep, the thread only while
  what came lately came soon and nobody else has anything to do on its core; and what's written goes to it as soon as it has nothing, not once there's much. What waits for the end of drawing hears of it sooner:
  1 to 2 ms of a field, in programs that draw a piece and wait
- Measured and left as it is: a store of 8 bytes and a load of 4 of them, or the other way round (numbers turned to integers and back go by the
  stack), don't stop a Cortex-A57. Loads after them that seem slow wait for the arithmetic before.

- **OpenGL has a thread of its own.** render.cpp, with the program, reads registers and memory and writes packets: vertices, uniforms, the
  textures' bytes, what to bind, draw, copy and show. paint.cpp does what they say. A packet has all it needs, so nothing is shared, and the
  only thing that comes back is a pixel a program asks for. One picture may wait while the next is made. On the PC packets are painted at
  once, or with `--apart` as on the console: the pictures are the same.

- **The commands are read on a third core** (`Feeder`). Where the program runs they're only walked over, to find the ends of drawing and the
  tokens the program waits for; it's told of them when they've been read, as the chip, too, is behind the processor. Programs don't touch
  vertices or textures before that, so nothing needs to be copied but the commands, once. What does need the reader to be done (a pixel read
  back, the end of a field) waits for it: `gx_now()`.
- **Vertices are read by two cores** (`Share`). The reader writes down each primitive's, with the place it goes to; a helper on the painter's core
  takes them eight at a time, and so does the reader when it needs them all: before a packet is sent, and before the program is told of the end
  of drawing. In a fight of 50000 vertices the reader went from 8 ms a field to 6.5.
  The program's thread takes some too while it waits for the reader, which is when it asks to be told that its drawing is done and has nothing else to do. (6.1 ms in place of 6.7, and the wait 3.5 in place of 4.3, in a race of 86000)
- **The program doesn't wait for the reader if it has something to do.** Told of the end of drawing a bit later than the chip would (up to 4 ms),
  it goes on meanwhile. Only one that does nothing but wait is kept waiting. With both, that fight's wait went from 2.7 ms to 0.03, its work from
  17 ms to 15, and 58 to 59 fields a second to 60.0

  To tell of a token only what was sent until then must have been read, not all. The same goes for who asks the command processor whether it's done, again and again: it's
  told so when it is, and time goes on to it meanwhile (`list_status`).
- **Some programs draw a piece, wait for the chip, and draw the next**, a thousand times a picture. They ask for the token's number again and again, by functions that no loop of the
  translator's takes in, and half of the processor's time went to that. The number only changes at an event: asked three times in a row by the same registers, time goes on to it (`asked_again`)
- **And those get more done than on a console.** An instruction takes one cycle here, and drawing next to nothing, so such a program finds time for sixty pictures where it made thirty at most; when
  this console can't do them, everything goes slow, and the sound breaks. After three seconds of that the processor is made slower, by as much as it takes (`keep_up`, `Cpu::slower`): fewer
  pictures, at the right speed. In one that went at 35 to 80% of its speed it's 100%, with 19 to 60 pictures. Only for those: most programs move by as much in each picture, and would be slower still
- **Textures** may change without a word, so those a picture uses are looked at in each. One that was the same 36 times in a row is looked at
  by quarters, in strips, a different one each time; after five seconds, by eighths. (An island seen from the sky: 1100 KB of them a picture, 555 so)
  A program may say they changed before each thing it draws, 450 times a picture, and all it uses were looked at again each time: 6 MB a picture. But the reader is behind the program: what this had
  changed by then was there when that piece of its commands was handed over, so a texture that was looked at later than that is as it says (`Gx::said_in`, `handed`). And a palette brought to where it
  already is brings nothing
- **Lists are remembered.** A long list of drawing that was walked before is told by its two ends, and one that sets the vertices' format too: with which registers as they came it was so, and which it leaves. Short ones
  that do nothing but fill, to the end of a line of the cache, are gone over sixteen bytes at a time
- **Registers go by groups** (`Gx::fresh`, `OF_*`). A command that sets one says which part of the uniforms comes of it, or that the program does. A draw makes and compares only those parts; and the program's
  key only when something in it was set. Before, each draw made all 4 KB of them again
- **A picture made to be a texture is waited for the first times.** The reader reads the program's memory after it's been told to, and some programs use the
  same piece again without waiting, trusting the chip to have drawn already: six faces made in a row had the eyes of none. So a copy to an address that
  wasn't being copied to field after field makes the program wait for the reader; one that is, as most effects are, doesn't

- **What's read goes straight where the chip reads it.** A packet's vertices and indexes were two vectors, and the painter copied them to the chip's memory: 7 ms a picture where there
  are 110000 vertices, 44% of its thread. Now a packet's pieces are of the chip's memory from the start (`Store`, `Pile`), in blocks that come back when the chip is done with the last
  one who used them. New lines are set to zero before they're written (`will_write`): the core would read them from memory first, for nothing
- **The end of a field isn't waited for either.** The picture was shown by the program's thread once all its commands were read: up to 2 ms of nothing. Now that's one more thing in the
  reader's row (`Feeder::after`), and the program goes on with the next field; one field at most. Not with several consoles, pictures in between or whoever wants to see the commands
- **One end of the drawing is told late, once** (`System::look_at_ends`). A program with two frame buffers can go in two ways, and goes on as it began. Its picture is made, drawn at once and done before
  the field is over, and then it waits for the next field; or the chip was late once, the other buffer is seen until the field's end, and from then on each picture is drawn while the next
  one is made. The first way the program and the reader take turns here. The same game, of two regions: 23 ms a field at 41 to 44 of its 50, and 17.5 at 57 of its 60, each the way it happened to begin. So when there's
  no time and a twelfth of it is waiting for the drawing's end with nothing else to do, one end is told after the next field has begun, as by a chip that was late: one picture is seen twice, and
  the first game goes at its 50. Should the waits be the same after it, it's tried twice more and then no more. Telling all of them late was tried first: half of the pictures were lost. Only
  one that asks late in the field is told so: in the good way the picture's work begins with the field, and a push there is what sends a program to the bad one (tried: two seconds of it each time)
- **Copies of an empty frame buffer.** A program that clears a corner and copies it seventy times a picture, for shadows nobody casts, gets one: a copy of what's only been cleared, to a
  place that already has just that, isn't made (`Even`, `Blank`, `Copied::kept`)

- **What isn't in any hurry waits** (`System::gives_way`). While a menu is shown, a thread behind the one that draws unpacks what comes next, with all the time that one leaves. In the console
  that's what the processor has over; here it was up to a field and a half of work, and the menu went at 52 of its 60. Once a picture is made and there's little left of the field's time, such
  threads wait for the next one, as if they had been slower; they have a tenth of each at least. Who draws is seen from who writes to the FIFO, and the rest from the maker's library's own
  notes of its threads. Not with several consoles, which must all do the same

With those three and what loops keep, a fight of 110000 vertices, 440 draws and 75 copies went from 41 to 44 fields a second to 60, at twice the console's size and a Switch 1's handheld
clocks (1020, 307 and 1331 MHz). Its program takes 15 to 16 ms of the 16.7 there are.

So on the console: the program on one core, reading its commands on another, painting on a third with the disc and the saves. The Switch 1 went
from 33-37 fields a second to 51-57 in the race, and from 30-32 to 57-60 in a light fight, with this and a lighter translation.

## deko3d

OpenGL's driver took 11 to 14 ms of the painter's core for each field. `paint_dk.cpp` does the same packets by deko3d, in about 3.

- Three sets of commands and memory go round, each used again when the chip's fence says it's done. Vertices and uniforms are written straight to
  memory the chip reads. Textures come from blocks of 32 MB, and what's dropped is only free after that same fence.
- **Shaders** are the same text as OpenGL's, with a few names each painter defines. The console compiles them with uam, itself Mesa's compiler; it's
  built into one object with all of its names hidden, as switch-mesa has the same ones. Vertex and fragment parts are kept by
  their text's hash in `shaders.bin`, beside `programs.bin`; the file starts over when the compiler changes. Each is compiled until two in a row
  are the same: a rare bad one, given to the chip, would stop the console. Which two texts each program of `programs.bin` has is in `names.bin`, so that
  they aren't written again at each start only to know it: with 5400 programs, 1.3 s. And files with many small pieces are opened by `open_file`: with the
  library's own kilobyte at a time, those of that game took 3.2 s to read, and 0.04 s with 64.
- The new ones of a packet are compiled together, before it's painted, by three threads (`Makers`): the painter's, and two on the cores of who waits for
  it meanwhile. 279 parts of three games took 6.8 s with one thread, and 39 s with three: they spent it giving `malloc`'s only lock to each other. With small
  memory of their own (`switch/small.cpp`) it's 4.4 s with one and 1.7 s with three, and what comes out is the PC's to the last bit (`tests/uamtest.cpp`).
- Mesa's locks did nothing in uam, which only ever had one thread: the first parts made by several at once, with an empty cache, could come out wrong (each
  of 40 cold starts had some on a PC, with 307 races told by ThreadSanitizer). Now they're real ones, what the compiler makes once is made before the others begin, and
  the two that help go before those who only wait: one that held a lock could be left without its core. None in 40, and the same sum of all the parts
- **The Switch 2's** is the same file, by drako3d, which has deko3d's calls for that chip (`third_party/drako3d`). By OpenGL each new shader stopped the game there
  for 0.1 to 1.5 s: 11 to 24 stops in a game's first minute, up to 5.9 s of them. Its compiler is uam2's library (`third_party/uam2rt`), one at a time and with
  8 MB of stack: one thread makes them all, on a core that nobody else here uses. They're kept in `shaders2.bin`. The chip's orders have memory of their own, which it
  keeps no copy of
- A draw never gives deko3d a base for its indexes: it would stay for the draws after it. The vertices are bound where they start instead.
- Eleven recorded scenes were drawn by both on the console. Ten are the same to the last bit. The eleventh has a draw whose matrices were not in
  memory yet when the recording began, all its vertices on one line: rounding decides what's seen, and the PC's is a third picture.
- **A constant alpha** in the frame buffer took a second pass of the draw, as its own alpha is for the blending. What isn't blended has no other use for its own, and gets
  the constant with the color: one pass. Nearly all of a race's solid things are like that. At three times the console's size its chip went from 19.5 ms to 14.4, and it from 50
  fields a second to 60. Seventeen scenes are the same to the last bit
  What is blended has it in the same pass as well, as long as its color isn't blended by its own alpha: the chip blends color and alpha each its way
- **The copy that's shown needn't be drawn** (`lend`). It's as a rule all of the frame buffer, which is cleared after: so the copy takes the memory the picture is in, and the frame buffer goes on in another. Half a
  millisecond of the chip's at twice the size. Not where lines below the copy were drawn and stay
- **Points read back** (`Peeks`). A program may ask for the frame buffer's depth or color at some points, to know whether a sun or a lamp is hidden, or how bright it all is. Each waited for all before it to be
  painted, and for the chip. Now a tile of 32x32 is read around each, and with it those that the last two pictures' points were in: one wait. A program that has looked at dozens once a picture for
  eight in a row is told what they were in the last one, which the chip has done by then, and nobody waits
- Tried without any gain: **depth first**. What hides what's behind it was drawn twice, first only its depth, as the chip then doesn't work out what would be covered. Three
  scenes at three times the size, 130 to 157 of each picture's draws twice: 2% less in one, 3% more in two
- `1-1:gl` among the keys draws with OpenGL.
- A last stage's texture can give a pixel's depth, but only when depth is tested after the textures. Tested before, the pixel's own is written. A fighting game leaves the texture on in
  its menus' background with the test before: with the texture's depth, all of 255 from the front, the background hid the menu

A window that has been used can't get libnx's text console again: the system cuts it off after some five pictures. So why a program can't go on is
told by the system's own dialog.

### From the controller to the screen

A program with time to spare used to run as far ahead as the queues let it: a picture for the painter, one on its way, three for the screen. The screen's sixty a second
held it back, and that kept the time; but what was pressed was seen when its picture came out at the other end, four or five later. The lighter the program, the more
of them there were: heavy ones answered better.

- Each field waits now (`switch/pace.h`). It begins, and the controllers are read, as late as its picture will still be there when the screen takes it: at one of the screen's
  times (`beat`, from the display's own event), less what the last 512 pictures needed from their beginning until the chip had them done, and two milliseconds. The two that took
  longest don't count, nor do loads
- That alone lost a picture now and then in a fight, where a blow or a flash takes a few milliseconds more than all the rest, and up to eight in a row after a pause, which had made
  it forget what the fight needs. With pictures waiting nobody saw those. So each one that's late says how much sooner it had to begin, and all do (`learn`); it's given back little
  by little, after a minute without any, and if that was too soon the next try takes twice as long. What the heavy parts needed is known for a minute. One that takes half a
  field more than most do is a load, and isn't learned from: menus have one each few seconds. In `tests/pace.cpp`, 200 seconds of such a fight: 35 lost before, 4 now, for
  4 ms more; with pauses, 47 and 4. On the console, in the same fight at a handheld's clocks: one lost each 5 to 15 seconds before, none in two minutes now, and 25 to 30 ms
  where there were 23. A light part after a heavy one keeps up to half a field of it for that minute
- A program that takes nearly all of a field is behind its time for a while, and catches up. Its turn was given away once it was a field behind, though the picture could still be there: now
  only if it can't. 35 lost before, 4 now, for 8 ms
- *A chip that takes more than a field.* Some pictures are late whatever is done. To wait for the screen's next time then would leave the chip with nothing to do: a picture begins to be there when the chip
  is free, and is shown when it's done
- *One picture shown, the next one drawn.* Some programs make all of a picture's commands beforehand, and give them to the chip just after saying which picture is seen now. Which came first here went by a
  few instructions: two pictures' drawing between two showings, and then none. The chip had 25 ms to do in one field and nothing in the other, and a third of them were late. What was sent
  before the address is read before it, and what's sent after waits for the showing (`cp_run`): 55 fields a second went to 60, and 50 ms from the controllers to the screen to 42
- *Programs that draw thirty a second* have all the work in every other field, and in the ones between only show it again. By the mean of both, the dear one was always late and the cheap one early. Each
  side has its own costs now (`Side`), and the cheap one isn't left to take the time the dear one needs. When it begins late for that it's still for the same of the screen's times, as
  it needs so little: counted with the dear one's needs it was given the next, and with a chip at 95 to 100% each picture took three of them in place of two
- The painter tells of each picture it sends (`Sent`): when it began, when the chip will have it done, and how many the screen has yet to take before it, which its own service says
  when it's given one (`g_before`). A picture that comes late, or behind others, moves the next ones: the queue is empty again a picture after
- When a picture misses a time it was there for, the screen takes them sooner than its event says: `guard` grows by half a millisecond, and goes back little by little
- What's heard waited too: the program's second isn't the screen's, by a thousandth, and that filled the ring of the sound with a third of a second in some minutes. It's played up to
  three quarters of a hundredth faster or slower to keep ten milliseconds there at least, and in parts of five. Where some fields take longer the ring runs dry: then ten more are kept each
  time, up to forty, and given back little by little while it doesn't happen. What stops and begins does so along five milliseconds, not at once
- **The controllers are read when the program says which picture it shows** (`System::show`). A program keeps the address of a finished picture until the interrupt at a field's beginning,
  writes it then, and reads the controllers next. The picture used to be taken a moment before, with that field's interrupt: the one of the field before was shown, and the controllers
  were read as they had been a field ago. Now both are done some instructions after the address is written, or three lines on if there's none
- The Switch 2's system never answers a program that asks for the display's service: that thread stops for good, and whoever asks for a service after it. The times come from the pictures there:
  each one that's sent is given with what will be reached when the screen lets it go (`g_screen_gives`)
- `[pace]` in the log says, each five seconds, how long goes from the controllers to the screen, how many pictures were late and what waits. `1-1:early` among the keys has it
  as it was before, and `FROM-TO:sent` has the log tell each picture sent (the late ones are always told). `FROM-TO:mash` attacks without rest, and `FROM-TO:taps` presses A now and then, for what's said and asked. `tests/pace.cpp` tries it with a screen, a painter and a chip made up there

From the controllers to the screen, at a handheld's clocks: a fight of four went from 92 ms to 12 to 17, one of two from 91 to 25 to 30. Within the program there's what the console had, less the field above: 15
fields to 16 in one, 3 to 4, 4 to 6.

- **The Switch 2's own screen can wait for the pictures** (a refresh that varies), and does unless a window says no. Its times are then the program's, and the program went by them: each field one and a half of
  what it took the screen's times to be, thirty five to forty a second with a millisecond of work in each. The window says no now. And a picture's place there isn't free until the service gets to it: how
  many are waiting is told by those the screen hasn't left yet, less the one that's on it. If all of this still holds back a program with time to spare, two seconds in a row (eight, if by little), fields go by a clock
  of their own (`Pace::trust`, and `[pace]` in the log says so); only on this console. `tests/pace_2.cpp` has such screens

A European program has fifty fields a second and the screen sixty pictures: `present` holds such a program to its own pace, on the clock. There's never a queue then.
"50 Hz games at 60" (`System::quick`), an option, has its fields last as long as the others': each line of the picture takes that much less of its time, so it still has as many, and everything that goes by
the field is a fifth quicker. What goes by the clock isn't: the sound, and how long a program thinks something took

Without vertical sync (Advanced options; `dkSwapchainSetSwapInterval` with 0) no picture waits for the screen's turn, and the last one that's done is what's shown, torn where it changes. The pace is left out
then: a field begins when the one before is done and its time has come, so the program goes as fast as ever and no faster.

Tests on the console take the same input as the PC's: `nxlink ... --args "FILE FROM-TO:BUTTON,..."`, in fields.

### What the chip's time went to

Measured at a Switch 1's handheld clocks (307 MHz), at twice the console's size, on recorded scenes and always by taking things away: only the vertices, only the
copies, no colors written, the smallest shader. A fight of a Wii disc took 15.6 ms a field and is now at 10.7; a scene of a disc for four players went from 105 to 65 for
its eight fields.

- **Copies of the frame buffer** were 38% of that fight. One shader did every kind (each format, half size, the vertical filter, the depth's) and chose as it went, and it's
  run for each point. Now there's one for each mode, some lines long, made in the background the first time (`copier`)
- **Rounding.** The console's chip rounds at the end of each of its stages, and so did the shaders: some eight operations a stage. Without it the picture is four to six
  levels of 255 away at most in the places tried, and hardly ever over eight. It stays in shaders that take colors for depths, or for places in ways that need each of their bits, and in those that
  compare what was mixed before (`can_be_quick`). What compares textures or constants as they are needs no rounding, only half a step between them. "Exact colors", in a game's settings, has it all as it was
  The six bits that a frame buffer with alpha keeps come from two sums, a small number taken away and a very large one added. The consoles' compiler made one of them, and the small one was lost:
  the nearest multiple of four was taken, not the one below, so everything was a little lighter, and a program that numbers its panels in the alpha and draws where the number is the same never
  found one of them. The small one is in the block now, and a constant alpha comes already as it's kept
- **What a point costs**, each measured alone at 307 MHz: a number handed on from the vertices, 0.035 to 0.046 ns; a division, 0.043; four additions or products, 0.06; a texture, 0.1 to 0.15. With four
  layers over all of a picture of 1280x960 each tenth is half a millisecond. So:
  - *divisions* are made only where they're needed: a texture's place whose matrix ends in 0 0 1 has nothing to divide by, places that divide by the same thing share it, and with matrices told by the
    vertices (each one ending so) it's done there
  - *fog* that goes straight with the depth is reckoned at the vertices (`fog_by_place`)
  - what isn't taken by any stage isn't handed on, and an alpha that's compared already isn't looked at again to leave out what can't be seen
  - *textures first*: all are asked for at the beginning, and colors and fog reckoned while they're on their way. 7% of a scene
  - *a texture moved by another one* (water, the air over a fire) in the plain way, its matrix with all bits of the three: two textures and two products. With each step rounded it was the dearest of a race's
    points, an eighth of them, and its four pictures went from 62 to 51 ms
- **Points of no alpha** that blending would leave as they were are left out by the shader (`UNSEEN`). Leaves, letters and shadows are mostly that
- **Drawings nobody sees** (`fades`). Programs go on drawing the windows they've faded out: 80 of the 195 drawings of a menu had no alpha at any corner. If what the combiners do can only give nothing
  then, the vertices are looked at once they're read, and the drawing isn't made
- **A filter is run for each of the screen's points**, and can take more than the game: one with four corners of nine reads each, at 1080 lines and 307 MHz, took 17 ms. The corners share what
  they read now, nine in all, and colors are within some 1 in 200 of before's. The smooth edges leave at once where none of a point's four sides is an edge
- **An alpha nobody sees** (`UNASKED`): where it isn't compared, nor written, nor blended by, what's read and reckoned only for it is left out. 3.4% of a dark scene with five or six layers of light
- **What's left is points.** In another disc's fight a red flash lies in five layers over all of the picture, each with its alpha: 3.5 million points of the console's a picture, four times as many at
  twice its size, and 21 ms at 307 MHz. The vertices are 1 ms of it, the copies 1.4, all that the shaders work out 4; the rest is points being tested, blended and written, for which there
  are 8 a cycle. Neither compression, nor blending, nor depth before the shader is to blame (they were taken away one by one). There's "Smaller" for that, among a game's settings
- Tried without any gain: the chip's **tiled caching** (parts of the picture one after another). Two scenes, four sizes of part: the same or slower. Tried once more it seemed to take 6% less, and it was
  the clock: the time a part ends is written before its tiles are drawn, and what they took went to the next part's. What's measured has to be all of it. Neither do numbers handed on without
  going from corner to corner (`flat`) cost any less
- Nor any from these, in a scene of 27 million points a picture: quads over all of the picture that only put back colors and depths made with the chip's own way to clear; the same operations of a shader in
  other orders (textures that need no division first, colors before places, all of both); two instructions at once (`canDualIssue`), which once gave wrong vertices besides. When a new text for a shader is
  tried, `names.bin` has to go: it remembers which text each key had, and what's measured is the one of before
- **Effects in the background.** A shader that isn't made yet no longer stops the picture: its draws are left out until it is, some fields later. "Wait for new effects" does it
  as before. Those of the times before are all made before the program starts, as ever
- **A picture shown from inside a copy**: a program may copy 640x480 and show 608x464 of it, from its sixth line and sixteenth point on. That's found by the address, and
  only that part is shown (`Shown::part`)

### Pictures in between, and pictures left out

Both are options, off unless chosen, and both work on packets.

- **In between** (`between.h`). When a picture is done, it's painted again from its own packets with each matrix part of the way from the one before, as many times as are needed, and those are what's
  shown first. Each draw must be paired with one of the picture before: the same program, textures, layout and sizes. Among equals, first those that haven't moved at all, as some programs change the order
  they draw in; then the one in the same turn, unless another is far nearer. A matrix part of the way is what a straight line has there, with its columns at their proper length.
  Vertices a program moves by itself are moved too, if none of them went far. What turned more than sixty degrees or moved more than half its distance stays;
  with less than six tenths of the picture paired there's none in between (the view changed). Needs a picture that's cleared at its end. In four recorded scenes 96 to 100 of each hundred indexes were paired
  What's told of it to the chip goes by changes, as in the program's own: of the four thousand bytes of a draw's uniforms only the parts are reckoned that changed since the draw before, in this
  picture or in the one it goes with (`Mix`). Whole, each picture in between took who paints three times what the program's own did
- *Where each goes.* The pace (`switch/pace.h`, `wish`) says by which of the screen's times each field's picture can be there: a line through the last ones, as fields come sooner and later. A picture
  has the times from its own place on that line to the next one's, and each time is as far along as it is there: 1/2 and 1 for a program of thirty; 0.88, then 0.75, then 0.62 for one that takes 1.14
  of the screen's times for each. While it's always as many, they're whole ones and the last is the program's own picture, which costs nothing. Only a program that's slower by its own work has
  parts: whoever only waits for its pictures to be shown would otherwise be given as many as it waits, and wait for them, for good. So it is for one of fifty by its own clock too: a stop once left
  who paints some fields late, the program's fields took 23 ms for it, and seven pictures were made for each five of them where the screen has time for six: 45 fields a second until the next stop
- *What's missing.* A picture that comes a field later than the others leaves one with nothing new. The second time in four seconds, all are shown one field later from then on, so there's still one to show, and the late
  one is then divided among the times it had. After twenty seconds without need they aren't late any more. The pace does the same with fields that take the program longer than one of the screen's times
- *Who's late.* If who paints is three fields late at the end of two pictures in a row, that one goes without any, and for one of the screen's times less. And so if the last ones waited much for a place there
- *What there's time for.* How long the chip and who paints took, for each picture painted, against how long the program's take at its full speed, by how long they've stayed in the last two seconds: that's how many
  there can be. (Not by the last few: a program that has one picture for one field and the next for two would have them and lose them by turns.) And never more for one picture than what it alone has time for. If the program is late all the same there
  are none for two seconds, then four, up to eight. A program about at the limit had them and lost them every three seconds, as what was in sight changed: 60, 30 and 60 again, which is seen as jerks.
  (Late, if it's because it waits for who paints: a program whose own work is more in some fields than in others is late now and then whatever is painted.)
  They come back only with a tenth to spare, and each time they're lost within half a minute the wait for them is twice as long, from one second to twenty: `tests/smooth.cpp`, 30 turns in 90 seconds, then none
- `tests/smooth.cpp` has a program, a painter, a chip and a screen made up there, and says where a thing that goes along is seen at each of the screen's times. A program that needs 19 ms for each field: the same picture
  again 773 times in 6300 without, none with, and its speed is the same
- **Left out**: the field's time is compared with when it should have been. Late by more than one, the next picture's draws aren't read at all, and what was on the screen
  stays there. Never two in a row, and only once eight pictures went the same way (the same copies of the frame buffer, all cleared). Being early counts as
  well: painting goes on beside the program, so what's early now is late after, and the program would run at 68. A race at four times the size, on the
  first console: 30 fields a second, 50 to 57 with half of the pictures left out

### The scene's size, and how it's shown

- **Smaller while it's heavy** (`sizer.h`), an option. The frame buffer is made for the size chosen, and a smaller scene is its first part: nothing is made again. The size
  goes in steps of a quarter of the console's pixel, and changes only where a program copies its picture to be shown and clears it: what's drawn next starts from
  nothing. Some clear only the depths, as they paint over all the rest: the picture that was just copied is put there again, at the new size (`goes_on`), for what they might leave as it was. A copy is made at the size of its moment and keeps it; programs read copies from 0 to 1, so the ones of before still serve. deko3d
  says when the chip began and ended each part, and that's compared with the time between pictures, 130 ms at a time, without the pictures that were already on their
  way when the size changed. At 94% of the time or more it goes down, up to three steps; up when the next one would take 86% or less for two seconds, and each
  step up that didn't last makes it wait twice as long. How much of the work goes with the size is learned from each change: some of it doesn't.
  A program that's late by itself has the chip waiting, and stays large. `tests/sizer.cpp` tries it all with a chip made up there. On a Switch 1 a race at four times
  the size goes down to 2.75 in some seconds and stays at 60, with six or seven changes in 65 seconds
- A picture larger than its place on the screen, by a fifth or more, is shown as the **mean** of what falls in each of the screen's pixels: three or four times the console's size
  smooth edges this way
- **Textures at a slant**: what the program asks for, one, two or four samples, or four or sixteen if the user wants more. Only textures that are smooth when they're
  far, never copies of the frame buffer. Sixteen cost that race 0.6 to 1.2 ms of the chip
- `sharper.glsl`, among the filters, is for the opposite: it makes the picture larger along its edges, from the twelve pixels around, by the ways their brightness changes.
  What limits it is reading them: 6.6 ms with sixteen in every place, 3.7 with twelve, and only four where those are alike (2 in a menu)

- **Copies of the frame buffer** exist only as the chip's: memory isn't written. A texture is one if it's at the address of a copy, of its size, and a few lines of the memory
  they cover are as they were then. Only those they cover: 32 bytes are 8 lines of a texture of four bits and 4 of the others, and with twice as many a line of
  text was lost when the memory after it changed. Small ones are kept as long as that's so: a program makes a text once, and may show it a minute later
- One kind of program does need them in memory: the emulators of the oldest console that the shop's games bring. They paint with the chip, by layers and with a palette at the
  end, copy that and give it its last touch with the processor. For those (`reads_copies`), what was copied is read back and written as the console's blocks when the
  program is about to be told that all is drawn: the last copy at each address, and not one that would be the same again. At each copy it took 10 ms more for each field.
  A disc that is a collection brings the same emulator as one of its programs: it's known when that one starts, by the name it has inside
- **Copies that programs read**, among all the others, are told by what's done with them, and each kind comes back its own way:
  - *Made once*: clothes with their dye, a map, a portrait. The program paints them with the chip and then takes them as its own: it squeezes them, or copies them somewhere else. A copy whose sides
    are powers of two, not shown and of colours, is written to memory at once, with the program waiting (`made_now`): only its first sixteen in a row, as one that's made for each picture isn't of these
  - *Asked at each picture* (`Glance`): what's behind the pointer, painted aside with a number for each thing in its alpha, 32 by 64 points of it; or how far is what's there. Nothing is ever drawn
    with those, and that's how they're known: the one before, at the same place and of the same size, wasn't bound to any texture unit. Their points are asked of the painter with the picture's end,
    and are written to memory at the next one, without waiting: a picture late, as the console has them. If someone wrote there since, they're dropped
  - *Kept, and painted again over itself*: a map of what's dirty on the ground. It's drawn from its own copy, nearest point by nearest point, a little of it changed each time, and at every step the program
    reads in it whether that place is dirty. It's brought as a glance every fourth picture
- That last kind stays **at the console's own size** whatever the scene's (`from_itself`): the nearest point of a larger one isn't the one the program means, and each time round moved its edges by a part of a point, until they were teeth
- **A copy into a part of a larger texture** (`Inlay`): the frames of a coin that turns, painted one by one side by side at the beginning, and used later as one texture. The first one makes a texture of the whole thing, from
  memory, and each copy goes to its place in it
- **Films drawn by fields** (`by_fields`): an interlaced television shows half the lines of each picture, so a program may draw only those of its film, with a texture of 8 by 4 whose rows are all there and
  none in turn and the test of alpha. Here every line is seen, and through the others was whatever is behind the film. Such a one, three planes and that texture, is drawn whole
- **Lines and points** are as thick as the program says, in sixths of its pixel, and grow with the scene's size. That emulator's background is 228 lines one pixel thick, each a row of
  a texture found through another one: at twice the size and always one point thick, all but four rows were lost. The console looks at 7/12 of a pixel and not at its
  middle, so that lines that end just there belong to one row and not to the next (`LINES_UP`)
- **Textures that move others**: the scale of their matrices is six bits, a shift to the left less 17 places. Places go round at 32, so 36 is 4: one program does that. And a
  stage that adds the place of the one before it does so though that one has no texture, or no offset, of its own
- **Handheld and docked** have a size each. The console's own screen is 720 lines, and deko3d on the Switch 1 shows just those there. "Auto" is 2x docked and 1.5x in the
  hands. Which of the two is in use is looked at each field, and the frame buffer is made again when it changes
- **Sizes are counted in quarters** of the console's pixel: 1, 1.5, 1.75, 2, 2.25, 2.5, 3 and 4 times it (`SIZES`). On a screen of 720 lines 1.5 is as many as it has, and 2.25 is one of 1080's.
  A texture made by copying has as many points as it's asked for, so what programs do with halves of the picture falls between two of them at the odd ones: a place read back is asked for an eighth
  of a point inside it
- `readings.h` draws what's measured, in the words Toronja Loader uses; the renderer puts it over the shown picture's corner.
  How busy a core is can be asked only on that core: a thread goes to each of the other two, twice a second (`cores`)

### The picture's shape

A Wii's settings say what its television is, and its programs draw for that one: at 16:9 most show more of the scene. The picture is then given all of the
screen. (It was told 16:9 from the start, and shown at 4:3: everything was thin.) They look at that setting once, as they start (one was tried with
it changed in its memory at field 100 and at 1500, and went on as before), so another shape waits for the next start.

A GameCube has no such setting. With "more at the sides", `wide.h` changes the packets before they're painted, so the program knows nothing:

- a perspective scene drawn over most of the picture is squeezed to three quarters across, and what was outside comes in at both sides. What's drawn flat (the
  score, the letters) and what has a small place of its own (a map, a portrait) goes to the middle, with its own form
- what's flat from edge to edge (a fade, a background), and what draws a copy of the picture back, fills it all. What waits flat outside of the
  picture isn't seen there either: it would be, now. What's drawn aside to become a texture is as it was: in a place smaller than the picture, or nearly as large if it's then put
  in the picture as large as it was and well to one side (someone's figure in a menu)
- a picture with no scene at all, as a menu, is shown at 4:3 with dark at its sides
- a program with a wide picture of its own draws as one: then nothing changes
- water, hot air and shadows take the picture from its copy by where each of their points falls on the screen. The program reckons that place with matrices of its own, for its 4:3 scene, so they took it from a third
  further out. Which coordinates are those is found by looking: eight of the draw's vertices go through the program's matrices, and if the coordinate comes out where the vertex does (to 1% of the picture, and 8% of
  the draw's own width for what waves), its row is altered as the scene is
- a texture that's painted aside in a place inside the picture, and again only at times, is as it was: what comes after the draw, in the same packet or the next, says it's one

What the program leaves out by itself, as it isn't in a 4:3 scene, would be missing at the sides. One function measures that in the library most of the maker's own games
share; it's found by what it does when the program is loaded (`System::widen_program`), and its shape is read by an instruction of our own (`sys_shape`), a third wider when
that's what's chosen. The player can then change the shape with the program going on, and no code is made again. Some measure once, as a scene begins: the two
planes at the sides are moved in the objects that have them (`set_widen`), if they're the ones that angle and shape give. In a race that's 4% more
vertices, and nothing appears late at the edges. Programs with other means keep their own.

### The language

Programs ask the console for it once, as they start: the GameCube's settings chip has it in a byte, a Wii's `SYSCONF` in `IPL.LNG`, a Wii U in `cafe.language`. `src/input/language.h` has the
names and each console's numbers. Those it could be put in depend on where it was sold (`offered`, by the fourth letter of the program's code, or a Wii U's `region`), and programs are ready for
those and no others: some look for a folder or a file of that name. So what a program finds is always one of them: what the player chose, or the Switch's own (`setGetSystemLanguage`); or the nearest,
which is the other Chinese, as the rest have one name for all their countries; or English; or the only one. What the program does with one it hasn't got is its own.

What's only looked at as a program starts (this, a Wii's shape, exact colours) is told to its menu as it was then (`Began`): when what's chosen is another, there's a button to start it again. The
program is loaded anew by the homebrew loader, with the same game, so nothing of the first run is left.

## The menus and what discs show of themselves

All in `src/front`, the same on the PC and the console: a `FrontHost` gives it the buttons, the touch and the sound.

- `banner.h` reads a disc's banner. A GameCube's (`opening.bnr`) is a picture of 96x32 and some lines, one set for each language in a European one. A
  Wii's (`opening.bnr` too, another thing) has three archives: the channel's layout, its icon's, and a sound
- `layout.h` plays those layouts: panes in a tree, pictures, text, materials with their combiners, and the animations that move all of it (once the one
  it starts with, then the other again and again). It draws none of it itself: it writes the graphics chip's commands and gives them to `Gx`, as a
  program would, so both painters draw it. Not done, as no disc at hand has them: indirect textures and the frames of windows
- `stage.h` is the screen without a program: a `System` that never runs has the memory for the textures; a layout is drawn and copied as a program's
  picture is, and over it goes a picture of 1280x720 with alpha, made by the processor, where the menus are. That one is sent only when it changed
- `canvas.h`, `theme.h`, `list.h` and `settings.h` draw the menus as Toronja Loader has them. The four colours of a theme are the user's; those of the
  letters are worked out from them, so that they can always be read
- `moved.h` brings what the program's folder had under its other name, by renaming: all at once, or one by one if both folders are there. The paths written
  in the settings are changed with it
- `games.h` looks for the games and asks each disc for its name and picture on another thread. What it gets is kept in `cache`, a file for each. A Wii's
  icon moves: it's drawn once by the chip at six moments of its first six seconds, and the one with the most in it stays

- `filters.h` has the picture filters: a function of GLSL for each, in files that serve Toronja Loader as well. `tools/filtercost.py` counts what each one asks of the Switch 1's
  chip, by its shader compiler: those with a warning in the menus come from there. While one is shown, its time is measured too. The painter puts what they can use before
  them (`filter_shader`) and draws the shown picture with that instead of its plain program. What it counts is the most it can be, as if every pixel went all the way: those that
  leave early in a flat place take a third or a half of it, so the figures in the menus are the console's, measured with each of the twelve. The picture before is the other of the two copies a program
  shows in turns, so nothing is kept for it

- `around.h` reads the picture that goes around the game's and finds its hole. The renderer then puts what's shown there (`Renderer::around`), whatever place
  it's asked for, and draws the rest only where it's seen (`beside`): with a solid picture that costs what the black bars did

- `guide.h` is what + and − show first over a program: the controller it believes a player has, drawn, and what that player presses for each of its buttons. Nothing of it is
  a picture that's kept: each part is a function that says how far a point is from its edge, and out of that come its smooth edge, its relief and its shadow. It's drawn eight by
  eight, and only what's near an edge is asked for each point, so the whole of it is some 20 ms on a PC, once; what moves after that is half of one. The names of the buttons
  depend on what they're pressed on (`Holder`, from `switch/pads.cpp`: two Joy-Cons, one lying or standing, the console, another by Toronja Link), and how each movement is made
  is worked out from the same options the controls use, not written twice. `tests/guide.cpp` writes any of them as a picture, and tries its keys; `GUIDE=KIND,HOLDER` with
  `cachalote --play FILE --front FONT` has it over a recorded one
- `scroll.h` moves the text under the options when it's longer than its place
- `home.cpp` is the chooser of a game's icon in the Switch's HOME menu, on what's in `src/icon`: `shot.h` (a picture, and the icon made of it: whole over itself out of
  focus, or cut), `game.h` (those the game has; a Wii U's come from `wiiu/about.h`), `seen.h` (the last one when it was left), `cover.h` (those of the net) and `package.h` (the title that's installed: a small program with two arguments in it, a name and a
  picture, encrypted and signed; the same bytes as Toronja Loader's maker gives for the same icon). A thread opens the disc and another asks the net; what a channel shows is drawn on
  the menus' thread, at twelve moments, and those with little in them or alike are left out. `switch/home.cpp` installs it, `switch/net.cpp` asks by the console's own https.
  The HOME menu keeps the name and picture a title had when it first saw it, whatever is installed after: so a game has eight titles, and each time its icon takes the next one.
  Started from there, the program leaves by itself instead of going back to the loader, which would start the same game again
  The pictures of a title's files are found by the few headers many games share, wherever in a file they are, and only from files called title or logo.
  On a PC, `cachalote --front` has a HOME menu that only pretends when its folder has a `keys.txt`, and `net/HOST/PATH` there plays the internet

One renderer draws the menus and another, at the size chosen, the program. The memory is the same, cleared in between. When a program chosen in the list
ends, the homebrew loader is asked to start this one again: its memory and the made code go with the process. The words after the file's name say how it was
started: `again FILE` goes back to the list when the game ends, `itself FILE` (a game that restarts itself, started from an icon) doesn't.

`cachalote --front FONT --keys ... --shots ... FOLDER` goes through the menus on a PC, with buttons and touches at given pictures; with `--play`, it's the menu
over a recorded picture. On the console, the arguments `front` and the same list of keys do it, and the log has the longest picture of each second.

## Controllers

- `src/input/controls` knows nothing of the Switch: it turns what's held (buttons, sticks, a touch, the sensors as the player sees them) into the
  program's controller, by the player's settings. `tests/controls.cpp` tries it. `switch/pads` finds what's held, `src/input/options` are a game's settings and their file
- the button for the next layout of the screens is the program's own: while all of it is held, it's taken out of what the game and the Advances get. The layout
  is written to the game's settings when its name goes, not at each press
- the remote's accelerometer is the Switch's, turned to how a remote is held; its camera sees two points where the sensor bar would be, turned as the remote is. A
  touch puts them so that the program works out that place on the screen. By motion, fifteen degrees go from the middle to the edge
- **Shaken by a button** it goes there and back seven times a second, and once at least. It went twenty times a second for as long as the button was held: programs look at
  it once a field, and saw a press of less than four fields never and a longer one now and then
- **A pair of Joy-Cons** is a remote and what's plugged into it: each has its own meters, so shaking one isn't shaking the other. Either can be the remote. One alone is held upright for a game
  that wants the remote so, and sideways for the rest, or as its player says: that decides how its sensors are turned, and which way its stick goes
- **A Joy-Con 2 as a mouse** points (`controls::Laid`): only when it lies on its side, by gravity, and its sensor has seen it move. Then its R and ZR (L and ZL) are the clicks, its meters rest,
  and the pointer goes by what it moved; a tenth of a second after it's picked up it's a remote again. A mouse by USB does the same on both consoles. Written with what we measured
  in a program of ours; as part of this one it hasn't been tried on a Switch 2
- a remote swung by a stick is an arm (`controls::Arm`): the stick says where the hand goes, it gets there in a few hundredths of a second, and what the remote's
  meters would feel is worked out from its turning: gravity, what pulls outwards, and what pushes when it starts and stops. It goes on through the same
  code as a real controller's sensors. They're read 200 times a second, as often as a remote tells: at 60 a stroke was three readings, and wasn't one
- **A remote that's turned as the game goes.** Some games are played with it sideways and want it pointing for a moment. The one held sideways is two: when the stick that points moves, or the screen is touched, it's
  held up, its buttons are those of the one that points, and its camera sees the bar; the cross puts it down again, or three seconds of nothing. Whether the game wants to know is told by the remote's reports: with
  its camera off, or none of what it sees asked for in a second (`WiiPad::blind`), nothing lifts it
- how far a remote is from the screen is told by how far apart the two points are that its camera sees. `WiiPad::near` moves them, for what's pushed and pulled
- the Motion Plus (`remote.cpp`) is at A6 while it sleeps, and in the extension's place once it's woken, with what's plugged into it every other report. It's
  asked to prove it's a real one by the console maker's library: it shows a number, is told 0 or 1, and shows a root that only fits if the number was made for
  what it was told. Just woken it isn't ready for a moment, and must say so (F7): one that's ready at once is taken for one another program left half way, and
  put to sleep. Its three speeds are 14 bits each, slow or fast
- what's plugged into a remote speaks in cipher if the program asks: it writes a key, and what's sent must be undone with two tables made from it. The
  maker's library keeps key and tables together in its memory, before sending the key; they're read there
- **Miis** are the Switch's (`miis.cpp`): those made on it, or the six it always has, are written in the file the Wii's own programs look for them in, each turned into the Wii's 74 bytes. The
  Switch has more hair, eyes, mouths and colors than the Wii, and the nearest takes their place. The console's own editor is opened from the list's settings
- the remote's speaker: reports of 20 bytes, samples of four bits each a step from the one before, some 6000 a second by its registers. The library's mixer makes that
  sound itself: each voice has a volume for each remote (`ax_sound.cpp`). What comes is mixed with the rest at 0.6 of its level (`Ipc::speakers`)
- **and it's felt**: a controller of the Switch swings at two notes at once, a low one and a high one, each of its own strength. Two hundred times a second the two strongest notes of
  the speaker's last fiftieth of a second are told to the hand that holds it (`src/input/feel.h`), those too high to be swung octaves below. Programs send silence all the time, and
  that costs nothing. `switch/feel.cpp` gives it to whatever that player holds, from a thread that sleeps when there's nothing. Motors go the same way, as two fixed notes
- `src/input/link` is Toronja Link's other end: the picture at 640 by 480, as JPEG, some 20 a second at the clocks of the hands; the sound; and what's held there, which joins a player's. The
  painter draws the picture once more at that size and hands it over when the chip is done with it, pictures later, so nothing waits. `tests/linktest.py` is a pretend one

## Discs

- **Another disc.** A game on several has the same code in the header of each, and there's a number beside it: that's what tells them, never the files' names. The list shows
  one entry for all of them. When the program stops the motor (0xE3), as all do to ask for another, the next one is looked for (`Games::next_disc`), the cover
  opens after a second and closes after another, and it's in. If there's none nothing happens, and the program goes on asking
- **The disc's own sound** (`stream.h`): the drive plays a file by itself, 32 bytes for 28 samples of each side, and the sound's chip adds it to the rest at its own volume. Read by
  parts of 32 KB, half a second before they're needed. A few games have their music there
- **What the shop sold** (`wad.cpp`): a list of contents, a ticket with the key, and the contents encrypted. It's shown to the rest as a made up disc: a header with its name, a file
  table with its banner, and each content at a place of its own. A content whose sum is the list's already is in clear, and is taken so; if not it's decrypted with the user's key.
  The program begins by a loader that puts another over the memory and clears itself, `dcbz` by `dcbz`, up to the last instruction: the processor goes on with what it had already read.
  The loader of some titles unpacks their program (`packed.h`): what it leaves is what's translated before it starts, not the loader alone. What each content is, is asked of all of them at the
  beginning, and only that much of each is read and decrypted then
- **The first sound programs.** Discs of the console's first months have the maker's library before it had lists in memory: its commands come by mails, a dozen each
  field, with the top bit or without it; and some of its voices are plain 16-bit samples from main memory (`own_sound.cpp`)

## Sound

The sound processor's programs come with each game, and there are few: each is known by the sum of its bytes, or by what it does, and its work is done in C++ over the same lists in memory.

- **The library most programs have** (`ax_sound.cpp`) sends a list of commands for each five milliseconds: get what's in the buses, play the voices, mix, give it to the speakers. A
  voice has its place in memory, its pace, its volumes for each bus, each with a change by sample, delays between the ears and a filter, and what's reached is written back for the next one. The
  GameCube's comes in three kinds that differ in where a voice keeps its things (`ax_voice`: 0xC0, 0xC4 and 0xD0 bytes), and the Wii's in two
- **The maker's own** (`own_sound.cpp`) isn't that one: 64 voices that the program fills, played in parts of 80 samples. It has several ages: in the first, commands come one by one; later,
  in lists; and the last ones say how many parts a field has. Not knowing one of them is having a game's effects without its music, for music is what goes by it.
  A voice that goes round a ring in main memory, music from the disc, tells in each part how much is left of the ring (`V_ROUND`): by it the program knows which blocks were heard and asks the disc for more.
  Without that it takes the whole file in some seconds, and what was in the ring at the end is heard for ever
  Other programs keep that ring in the sound chip's memory, under a common voice that loops: they go by the address where it reads next (`V_MEMORY`). While that stays still they bring nothing more,
  and as a ring that seems never to be heard is taken for a fault, the music doesn't start at all: a race with the engines only
- **Loudness**: buses are 32 bits, and the programs multiply by the console's volume before the last cut to 16. The buses and the volumes are the originals', so a quiet game is one that was
- `DSPREAL=N` on a PC (`pc/dsp_real.cpp`) runs the program that came with the game, word by word, beside ours, each N parts, and says the first place where the two leave something else in memory. The
  chip's own routines that such programs call are written there by what's asked of them. Nothing of it is in the consoles' program: it's a ruler, not a way to play
- after its last list a sound program asks what's next: go on, another one, or its own beginning. A program that starts another game by itself (a collection) uses the last one, and not
  answering it is a black screen

## Microphones

`src/input/mic.h` is what a program that listens is given: what the platform hears, or a breath made here while a button is held. On the GameCube it's a thing in the second card's place
(`src/hw/mic.h`), and on the Wii U the GamePad's (`wiiu/mic.cpp`). On the Switch (`switch/mic.cpp`) the system's service is spoken to by hand, for libnx's opens only the headset's: a USB one is
tried first, then the jack's, then the console's own. A thread on the core that has time to spare keeps the last half second, and nothing listens until a program asks for it.
- **The Wii's** are USB devices, and those are at two layers. `src/hw/usb.cpp` is the bus as the console's system shows it to programs, by its two ways: a file for each device
  (`/dev/usb/oh0`, the first consoles') and one for all (`/dev/usb/ven`, since its fifth). `usb_mics.cpp` has the devices, by the messages of the USB standard: the one to talk, which is
  sent its program and has registers of its own, and the one to sing, an ordinary microphone. What a program asks to be heard is answered when that time has gone by, sample by sample,
  and nobody listens before that. `tests/usbmics.cpp`

## Saves

`src/hw/saves.h`. Everything a game keeps is a file as Dolphin has it, in the same folders, so moving a save is copying it (`wiki/Saves.md`):

- a GameCube's card is `GC/REGION/Card A`, a `.gci` for each save. The program sees a whole card, made when it starts of its own saves and, while there's room, of those of others; what it writes is
  looked at a moment after it stops writing, and only the saves that changed go to their files. A card that's half written isn't taken: it's looked at again
- a Wii's titles are `Wii/title/...`, folder by folder. What isn't a title's (settings, messages) stays in one file for each game, as before
- each file is written beside the old one and takes its place at the end, so a console turned off in the middle has one of the two whole
- what was kept in the way of before is put in the folders the first time, and left with `.old` at the end of its name
- a Wii U's are `wiiu/mlc01/usr/save/...`, as the console's own memory and Cemu's have them

## Cheats, patches and textures

`src/mods` has no console in it, and is tried alone (`tests/codes.cpp`, `tests/textures.cpp`).

- **Codes** (`codes.h`) are read from Dolphin's files (`GameSettings/ID.ini`: patches, Action Replay and Gecko) and from the lists people share (`codes/ID.txt`, `.gct`). They're done natively
  once a field (`run.h`); those that put instructions into the program have them written in memory, in the room the system leaves for that, and they're translated as the rest is. What a code writes over the
  program before it starts is written before it's translated, so it costs nothing after
- **The search** (`search.h`) goes over the program's memory by numbers of one, two or four bytes or reals, as many times as it takes, and what's left can be held, or kept as a code in the game's file
- **Textures** (`textures.h`): a pack's files are named by the size, the sum and the format of the texture they're for, so nothing has to be told. A thread of its own reads the PNG or DDS and
  the painter puts it in place of the game's when it's ready (`Op::REPLACE`): the program never waits for it. A pack takes at most a part of the memory, and what hasn't been seen for longest goes first.
  With no pack there's no sum to make, and nothing costs more than before. `dump` writes the game's own with those names

## Games that aren't on the card

A drive on USB is `usb:/` and a place on the network `net:/NAME/`, as the C library's own devices (`switch/places.cpp`): the list, the discs and the Wii U's folders open them as they do the card's, and know nothing of it.
Both are only read. Saves, settings and what's translated stay on the card.

- **The drive**: libusbhsfs on the Switch; on the Switch 2, whose services are others, nx2-flow's own reader with FatFs. It's taken when somebody first looks at it, and given back before the program ends
- **The network** (`src/places`) is one class for each protocol, `Place`: start, list, open, read. Five of them: NXN1, which nx2-flow's companion serves; SMB 2, of Windows and nearly every NAS; NFS 3; web servers, by WebDAV or by
  their own page of links; and FTP. All but SMB's signing and its passwords (`digest.h`) is a few lines of bytes in and out (`wire.h`). The places are lines of a file, `NAME = protocol://user:password@computer/folder`
- **Reading ahead** (`Near`): a file has a thread of its own, that asks for what's after the last read, in pieces of 128 KB and several in one go, and keeps the last forty. It follows four trails, as a game's data and its music go each their own way. A disc's reader asks for little pieces that follow each other,
  and without this each was a trip to the computer and back
- **A connection that breaks** is made again, and what was asked for is asked for again. Meanwhile the game waits, as for a dirty disc, and the list's words say for whom
- What the console's system reads into can't be the game's own memory (its pages are mapped more than once, and the kernel refuses them): sockets write to a buffer beside it, and it's copied

## Newer versions, and logs that are shared

`src/net/update` has the releases at GitHub, by its own public list, and nothing else of anybody's. A version's zip comes in pieces of 1 MB, each one asked for again if it's lost, and is compared with
the sum GitHub gives; the program inside goes to a file beside the one there is, is read again, and takes its name, with the old one kept (`put`, `put_back`). The console's system makes the secure
connection (`switch/net.cpp`). The screens are in `src/front/updates`, where what needs the network is done on a thread that can be stopped: the list opens before it's asked for. Each step is written at
once in `updates/log.txt`, which isn't begun anew with the program. The name of a release's files is what it knows them by: `cachalote-VERSION-switch.zip` and `-switch2.zip`, with
`switch/cachalote/cachalote.nro` inside.

The log (`scribe`, in `switch/main.cpp`) is gathered in memory, and a thread that gives way to all others writes it: each ten seconds, when there are 16 KB, and at once when something fails. What wears
a card is how often it's written. Past 4 MB, only a failure writes, with the last of what there was.

`src/net/report` looks at the end of the last log as the program starts, and keeps it if it failed. What's given to somebody goes through `clean` first. A question's address holds the beginning and what tells
of the fault, as much as fits in a code a phone can read (`src/front/qr.h`), and `src/net/page` shows it all to a browser of the same network: one page, with a word in its address made for that time.

## Code that changes

Programs load modules over other modules, and say so with `icbi`, a line of 32 bytes at a time. Each unit of translated code keeps the words
it was made from. If one line of them is different, the whole unit goes: a block goes on from a line that's the same into one that isn't, and
blocks of a unit jump to each other without asking. (Forgetting the lines alone left old code behind: a program stopped once in some runs.)

One game makes code as it runs, thousands of calls in a row to a routine that puts the real place in each the first time it's made. Every one of those changes threw away the unit, and what
follows, 4096 instructions, was translated again: 80 MB of code and 23 ms a field while it loaded. In a page that was changed, a unit is half as long as the time before, down to 256
instructions (`Code::patched`): 14 MB, twice as fast, and 2 ms less of each field later, as the code is together in the caches.

**Code translated before it's needed.** What a field leaves free goes to the places the code there is could jump to (`translate_ahead`). Some of those may not be loaded yet: what's there is of the
part of the program before. When the new one is loaded no program says so, as nothing had run there for a console's cache to keep. So such a piece keeps its entries for itself (`Unit::doors`), and
the first time something goes to one of them its words are compared with memory's: the same, and it's in use from then on; something else, and it's thrown away.

**A disc with several programs.** One starts another by loading it over itself, on a GameCube, or by asking the system to start again, on a Wii. It throws away the whole instruction
cache first (HID0), and then every unit whose words aren't in memory any more is forgotten. If that's more than a megabyte of code, the disc's programs are compared with what's in memory, and the
one that's there is translated whole, as at the start: 2.5 s. What a Wii program is told by the system on the way (the title's papers, the partition's) is made from the disc's own (`ios.cpp`); and
its library reads a bit past the disc's end, to see that the drive says no.

## One game on several consoles

`src/net/together.h`. The machine is the same each time (see Checking), so consoles that begin alike and are given the same controllers see the same:
only those travel, a few bytes a field. For that nothing a program sees may be this console's own. What was: when the end of a picture's drawing is
told (by the reader's pace: now by a count), pixels read back from the frame buffer (each chip and size draws its own: all are given the room's, those
of the last field that had any), the clock, the picture's shape, the language, the memory cards and the Wii's storage (they're sent before the start), and the Game
Boy Advances (there are none then). How it's drawn (size, filter, painter) isn't seen, and each has its own.

- **The room's console decides.** Each field it takes its own controllers and the last that came of each guest's, uses them and sends them: its word is
  final. It never waits for a guest's hand, so a late datagram is a late button and not a stop. It does wait when a guest is more than three fields and
  the way there and back behind
- **A guest** sends what's held on it and a sum of what it sees, and waits for the field's word. If for two seconds all of them came more than 1.4
  fields early, it leaves a picture out, and with it a wait for the screen: so two screens that aren't at quite the same rate stay together
- **The sum** is of the processor's registers and 1/128 of the memory (1/512 of the Wii's second), another part each field, when nothing is on its way
  from the disc. A guest with another one is told, and goes on alone: the log says which field, and which of the two it was
- **What must be alike** besides the disc is this program: the build scripts sum the sources that count (`k_build`). A Switch 1 and a Switch 2 of the
  same sources can play together; the translation is the same on both
- **The link** is Toronja Loader's (`port/gba/net.h`): messages in order, and none lost. Its own thread looks after it, so a console that's loading or
  has a menu open is still there
- `tests/together.sh`: up to four copies of the PC's runner (`--together`, each with its `GBX_ADDR`), and the same `--hash` in all. `--spoil N` changes a bit in one of them.
  `tests/lan/peek.c` goes on by pixels it reads back: alone, two sizes of picture part at once; together they stay alike. The Switch program was also
  run in an emulator with a copy on the PC as its other console, a script handing over their datagrams.
  `N-W:with` among the console's keys goes without the menus: N others come (0: it goes to theirs), W 1 console to console, 2 by the network

**The network adapter** (`src/hw/lan.h`) is for LAN modes: there each console runs its own game, and Ethernet frames are the messages. It's the chip's
registers and its ring of pages, fifteen of 256 bytes, on the first expansion channel, looked at a thousand times a second. `LAN=1` tells what goes
through it. `tests/lan` is a GameCube program by libogc: one asks by broadcast who's there, the other answers, 400 datagrams come at once (what's missing
then is what the program had no place for: the chip got all), and 64 KB go and come back, none wrong, with 3 datagrams in a hundred lost too.

## On Windows

The same program, with the same front (`switch/main.cpp`), under `DESKTOP`. `desktop/build.py` makes it with MinGW-w64: one file with nothing beside it.

- **The code.** `translate.cpp` makes AArch64's words, as always, and `x64.h` turns each into what does the same in an x86-64 processor, to the last bit. So everything that's known of
  PowerPC stays in one place, and a PC can play with a console. Half of the guest's registers have one of the processor's; the others are read and written where `Cpu` has them, which
  costs it nearly nothing. The same tests go over both (`tests/difftest.cpp`).
- **Memory** is where the console has it, at each of its addresses, as on the Switch 1 (`desktop/memory.cpp`): four gigabytes taken with nothing in them, and pieces of one block put in
  them. An access to a device is a fault, once.
- **What the consoles' library gives** (`nx/switch.h`) is there by its names: threads, time, sound, controllers, the screen. A window's thread hears Windows and nothing else; the picture is one
  of a size of its own, and enlarged to the window.
- **OpenGL** draws, `paint.cpp`. A driver takes up to 50 ms to make a program, and a scene that begins needs thirty at once: over a second standing still. Some threads make them now, each with an
  OpenGL that shares with the painter's, and what's drawn with one that isn't there yet waits for it or is left out for a moment, by the same rule as deko3d's (`Passing`).

## Checking

- `tests/run.sh` compares the translator with the reference by functions made at random, calls, loops, pairs, exceptions and system calls included (`tests/difftest.cpp`).
- `tests/many.sh` makes random runs of fourteen instructions, does them with the reference and with the translation, and compares every
  register, the memory and what the hardware saw. Runs that break the assumption on r1, r2 and r13 are left out, and counted.
- The Switch 1's program runs in yuzu too, made code and deko3d included, with one core emulated at a time. No arguments get there: `test.txt` in the
  program's folder has them (`game.rvz 350-354:a,...`). Two things to keep for it: no `return` in the middle of a shader's `main`, and nothing static
  aligned to more than a page. What the graphics chip has used isn't given back to the program (`ChipMemory`): it can't be a thread's stack at once
- `tests/controls.cpp`, `tests/between.cpp` and `tests/smooth.cpp` try the controllers and the pictures in between with what's made up there.
- `tests/language.cpp` has the languages: those of each place, the nearest, and each console's numbers.
- `tests/icontest.sh` tries what an icon for the HOME menu is made of: the title against a sum that Toronja Loader's maker gives too, servers' answers in pieces, and
  files with broken pictures, with the compiler's checks on.
- `tests/update.sh` and `tests/report.sh` try the updates and the logs with a GitHub that isn't: lists, sums, pieces that are lost, a card that fills up, what a log must not say, and the page by a real
  browser's words (curl). With `switch` or `switch2` after it, `tests/update.sh` asks the real one. `tests/qr.py` has the codes read by a reader that isn't ours (OpenCV's).
- `tests/send.py`: `tools/send.py`, which sends games to Toronja Transfer, against a card made up on the PC
- `tests/wiidisc.py` makes encrypted Wii discs and a title of the shop's, with keys made up, in each kind of file and in parts, and what the reader (`tests/wiidisc.cpp`) says of them
  has to be what went in. `tests/aestest.cpp` tries the decryption by itself, by tables and by the processor's own instructions.
- `tests/zstdtest.cpp` compares the decoder with the system's library.
- `tools/examples.sh` runs a folder of example programs and leaves a picture of each.
- The runner (`pc/main.cpp`) takes buttons by field (`--keys`), so a run can be repeated: its clock is fixed and two runs leave the same
  memory (`--hash`). Under qemu there is no OpenGL: `--record` keeps what the program draws, and the PC's build draws it (`--play`).
- Runs are the same each time but for the clock, where programs take their chance from: `--clock N` on the PC, `N-0:clock` among the keys on the
  console. The console writes the clock it started at in its log, so a run that went wrong there can be repeated on the PC. `N-N:rec` writes a
  scene for `--play` (what the program changes in memory while it's drawn goes in it too, a page at a time), and `0-0:here` leaves the painter
  without its thread.
- `scenes` in place of a file, on the console, draws all that's in `sdmc:/cachalote/scenes` (`*.gx` and their `.show`; a Wii's start with w)
  and keeps each picture beside it, `.dk` or `.gl`: width, height, and the pixels. `tests/dktexts.sh` tries a scene's shaders with uam on the PC.
- A field that took much more than its time is told in the log with whose it was: graphics, the painter, code that had to be made, the disc. `0-0:slow` among the keys counts, each five seconds, what
  left the translated code for a slow way, and from where.
- `tests/pace.cpp` has the pace of the pictures by itself, against a screen and a chip made up: programs of sixty and thirty a second, light, dear and with tails.
- A program that stops drawing for five seconds, or jumps to where there's no code, leaves its state in the log.
- Looking inside: `--trace` writes a field's calls, `STATE=1` where the program's threads are, and `IOS`, `BT`, `AX`, `DSP`, `DI`, `CARD`, `PE`
  and `DRAWS` tell what goes through each part.
