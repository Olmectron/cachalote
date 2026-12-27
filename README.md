# Cachalote

*Toronja for GameCube and Wii.* Version 0.1.0.

Runs GameCube and Wii programs on a Nintendo Switch by **static recompilation**: when a program starts, all of its PowerPC code is
translated to the Switch's own AArch64 at once, before it runs, instead of being emulated instruction by instruction. What the console's
other chips did (graphics, sound, disc, controllers, storage) is done by this project's own code, at a high level where that's possible.

It is a sister of Toronja Loader, which does the same for the 3DS. It shares its idea and the design of its menus, not what runs the games.

**It is young.** It has been run on two Switch 1, with thirty-five discs of thirty-three games and seven of those the Wii's shop sold, and an earlier version on a Switch 2 with two of the
discs, most for a few minutes at a time. None has been played to its end.

No games, keys or system files come with it, and it can't get any. Use images of the discs you own.

## What works

Tried with fourteen example programs, thirteen GameCube games, twenty Wii ones, and seven from the Wii's shop, one of them of an older console:

- all of them start, go through their menus and were played for some minutes on a Switch 1: fights, races, a village, an island, a mansion, a forest
- games of more than one disc: when one asks for another, it's put in by itself if it's in the list's folders. The discs themselves say which
  game and number they are, so the files' names don't matter, and the list shows one entry for all
- discs with several programs, that start one another: a collection of three games in one, with its own menu
- Miis: the ones made on the Switch are those the Wii's games see, and its editor can be opened from the list's settings
- sound tracks played straight from the disc
- what the Wii's shop sold (`.wad`): six games made for it (two sorts of races, a role game, a castle, a frog and a fair's stalls), three of them in two versions, and one of an older
  console, that comes with an emulator of its own, and it's that program what is translated. Each was played for some minutes, at 60
- a game's own way to start over (B, X and Start held, in most)
- pictures: the whole of the graphics chip's texture stages, lights, fog, indirect textures, copies to textures, mipmaps
- sound: AX, the library most games use, on both consoles, and the program of the console maker's own games. Checked by its levels and its
  spectrum; nobody has listened to it yet
- controllers for four players, and whatever they hold on the Switch becomes what each one's told to have: a GameCube controller, or a Wii Remote
  alone, sideways, with a Nunchuk or with a Classic Controller. Motion, shaking and the pointer included. Tried on a Switch 1 with a test
  controller: as a GameCube's, as a remote with a Nunchuk, the pointer by the right stick, and changed from one to another in the middle of a game. The
  touch screen and Joy-Cons by themselves, not yet
- swinging a remote: with a Joy-Con (or any controller that feels motion) in the hand, or with none, by a stick: hold L and move the right one, for a remote
  alone. The program gets what a remote moved like that would feel, its Motion Plus too, for those that want one. Tried on a Switch 1 with two collections of
  sports, one of each kind: serves, strokes, golf drives and a sword that follows the hand, by the stick and with a pretended Joy-Con. Not yet with a
  real one in somebody's hand
- [Toronja Link](https://github.com/Olmectron/toronja) on another console: the picture, the sound, and its controls, touch and motion here.
  Tried on a Switch 1 with a pretend one on a PC: 20 pictures a second, with the game at 60
- the Wii Remote's speaker, heard with the rest of the game. Tried on a PC only
- in the making: Game Boy Advances on the controller ports, up to four, in builds made with Toronja Loader's source. Built in: they're run here, and their
  screens go beside the game's; tried on a Switch 1 with one, two, three and four, and all the ways to place them. Or those of other players, on their own consoles: `GBA=folder`. A Switch 1 was tried by the network with Toronja Loader itself in an emulator, and a game that sends its own program to
  the Advance: a quarter of an hour of play with its buttons, and it comes back after it's cut. 60 fields a second; its story's scenes
  went at 53 to 58 then, and hold 60 since but for some four seconds (54). Two consoles, the local wireless and a game that wants a cartridge, not yet
- in the making, in the same builds: one game played on two to four consoles ("Together", in the window before a game), from console to console or by
  the network. Any game for more than one player is one for this: each console runs it all and only what the players hold travels. And the GameCube's
  network adapter, for the few games with a LAN mode. Both tried between programs on a PC, not yet between two consoles; the adapter, with no game
- memory cards and the Wii's internal storage, kept in files
- the menus: a list with each game's own picture and name, five views and nine themes, by buttons or by touch; and a window before each game, with
  the Wii's channel, moving and heard, or the GameCube's picture and lines. Tried on a PC with eight discs, and on a Switch 1 with four

## Speed

Docked, in play, at twice the console's resolution unless it says otherwise, with the system's own clocks.

The Switch 1, by deko3d (a field has 16.6 ms, and the program, the pictures and the chip each work on their own):

| | fields a second | the program | making the pictures | the graphics chip |
|---|---|---|---|---|
| a GameCube disc, a race | 60 | 14.5 to 16 ms | 2.5 to 4.7 ms | 7 to 7.7 ms |
| the same at three times, with more at the sides | 60 | 14.7 to 16.6 ms | | 14 to 15.5 ms |
| another, a fight, also at three times and with more at the sides | 60 | 12.5 to 15.5 ms | | 10 to 11 ms |
| a Wii disc, a fight in its heaviest stage | 60 | 13.4 to 15.7 ms | about 10 ms | about 8 ms |
| another Wii disc, a level, at thirty pictures a second | 60 | 11.5 to 13 ms | 1.5 to 4.5 ms | about 10 ms |

With the clocks a Switch 1 has in the hands (processor at 1020 MHz, graphics at 307, memory at 1331), set on a docked one, on 2026-12-26:

| | size | fields a second | the program | the graphics chip |
|---|---|---|---|---|
| the Wii's fight in its heaviest stage | 1x | 60 | 13.3 to 15.3 ms | 4 to 5 ms |
| a GameCube one | 1x | 60 | 9.7 to 10.8 ms | 3 ms |
| a forest, aiming and a map | 1x | 60 | 9 to 10.5 ms | 6 ms |
| an island, by the sea | 1x | 60 | 11 to 16 ms | 2 to 3 ms |
| a race of thirty | 1x | 60; 43 to 57 for some seconds at the start, with all of them in sight | 12 ms; 18 to 22 | 5 ms; 12 |
| a village; another island; battles | 1x | 60 | 5 to 11 ms | 1 to 3 ms |
| a mansion, a European disc | 1x | 50, its own | 9.4 ms of 20 | 4 ms |
| four players' fields | 2x | 60 | 11 to 12 ms | 15 ms |
| twelve more of the Wii, by their beginnings: story, menus, first minutes | 1x | 60; one, 57 to 60 | 3 to 11 ms; three, 15 to 16 | |
| the shop's | 1x | 60 | 3 to 16 ms | 1 to 3 ms |
| four Game Boy Advances of the console's own beside the game | 1x | 60; 56 to 59 in the busiest scenes | 14 to 16 ms; 17 | 4 to 6 ms |

- what's slowest there is the program's own code. That heaviest stage took 18 ms and went at 50 to 57 until 2026-12-25
- colors are rounded as the console's chip does only where it could be seen; "Exact colors", in the advanced options, does it at every step, and is much more work
- with OpenGL instead of deko3d the race went at 51 to 57
- the opening film of that second disc goes at 40 to 45: its program decodes it by itself, in 22 to 25 ms. Another's, some seconds long, at 48, in the hands: 21 ms
- an effect seen for the first time takes a moment to be made. It's done apart, while the game goes on without it; "Wait for new effects" stops the picture instead, as
  before 2026-12-26. They're kept on the card, so the second time there's nothing to make
- with a filter for the screen the chip needs more: half a millisecond for scanlines, 1 for a portable's screen, 2.7 for a tube, 2.9 for the sharper picture, 5 to 8 for the heaviest
  three. A picture around the game's is 0.7, and textures at a slant 1. More at the sides is half a millisecond of the program's
- at four times the resolution the race doesn't fit; with "smaller while it's heavy" it goes down to 2.75 and stays at 60
- pictures in between are as much work for the chip as the game's own: in that level it can't do both at this resolution, and most aren't made

The Switch 2, by OpenGL, both at 60. (Measured before the graphics commands were read on a core of their own, and not again since:)

| | translated in | work for each field in play (16.6 ms at most) |
|---|---|---|
| a GameCube disc, a race | 0.3 s | 11 to 12 ms |
| a Wii disc, a fight | 0.5 s | 11 to 12 ms |

- OpenGL has a processor core of its own there, and needs 1 to 3 ms more
- loading a fight, the picture still stops a few times for 0.05 to 0.15 s: the disc's reading and new code
- an effect seen for the first time stops the picture, for 0.05 s to about 1 s when many come at once. They are remembered in the game's
  folder and made before it starts the next times: 4 s of black screen with 200 of them, 10 s with 380

## What doesn't, yet

- rumble, guitars and the like, the Balance Board
- the Wii's network, SD cards, its channels and its menu
- sound programs other than those two families
- the Japanese letters of the console's own memory: a program that writes with them has none. The western ones are drawn from this program's
- code a program loads while it runs is translated when it's first reached: short stops are likely there
- the program's reads of single pixels of the frame buffer

## Images it opens

`.iso` / `.gcm`, `.ciso`, `.wbfs`, `.rvz` / `.wia` (stored or Zstandard), `.wad`, and programs: `.dol`, `.elf`.
A card in FAT32 takes no file of 4 GB or more: `python tools/split.py IMAGE FOLDER` cuts one into `NAME.part0`, `NAME.part1`..., which go together in
`games` and show as one. A `.wbfs` cut its own way (`.wbf1`...) works too.
A Wii image that is still encrypted (`.iso`, `.wbfs`, and nearly any `.wad`) needs the Wii's common key, 16 bytes in `common.key`, from your own console. An `.rvz`
needs none, nor does an image kept in clear, as a `.nkit.iso` is.

## On the Switch

    sdmc:/cachalote/games/       your images
    sdmc:/cachalote/saves/       memory cards and the Wii's storage, one folder for each game
    sdmc:/cachalote/gba/         cartridges for the Game Boy Advances built in, .gba (the card's own roms/gba is looked in too)
    sdmc:/cachalote/common.key   only for encrypted Wii images
    sdmc:/cachalote/icons/       pictures of yours for the games' icons in the HOME menu
    sdmc:/cachalote/theme.txt    the menus' colours (the first time, Toronja Loader's, if it's there)
    sdmc:/cachalote/cache/       each game's picture and name, read once. It can be deleted
    sdmc:/cachalote/log.txt      what happened the last time, the speed every five seconds, and where a fault was

The folder was `toronja-gcwii` before the program had its name: what's there is brought over by itself at the start, games and saves too. Nothing is copied or
written over; if both folders have the same file, each keeps its own.

Start `cachalote.nro` from the homebrew menu opened over a game (hold R while it starts): from the album there isn't enough memory.

The list shows what's in `games`, in the folders inside it, and in any other folder of the card chosen with −. A opens a game's window: the Wii's
channel, with its animation and its music, or the GameCube's picture and what its maker says of it; A again starts it. X opens the game's settings,
Y the program's own: how the list looks (a pressed stick changes it too), and its colours. Everything can be touched as well.

In a game, + and − together (SL, SR and its + or −, on a Joy-Con by itself) stop it and open its settings over the picture; held for a second and a half, they leave it. After a game, the list comes back.

### Settings

Each game has its own, in `sdmc:/cachalote/settings`. The sections and their words are Toronja Loader's where both have the same thing. All of it can
be changed while the game plays, but for a Wii game's shape: it looks at its television only when it starts. Under the options is what the chosen one does; when it's longer than
its place, the right stick or a finger moves it.

- **General**: *show FPS*, *show resolution*, *show clocks and load*, which go in a corner of the picture; *icon in the HOME menu* (below); "use these for every game" makes this game's settings those of every
  game that has none; "restore default options" puts them back
- **Graphics**:
  - *resolution (handheld)* and *resolution (docked)*, one for each, from 1x to 4x of the console's 640x480. With *Auto*, it says which one that is
  - *dynamic resolution*: when the graphics chip can't keep up, scenes are drawn smaller, by quarters of the console's size, down to 75% or 50% of what's chosen
  - *picture filter*: twelve come with the program (a television's tube, scanlines, a portable's screen, a sharper picture...); more can be put in
    `sdmc:/cachalote/filters`, and Toronja Loader's own folder is looked in too. Those that take long have a warning, and in a game it says how long
    the chosen one takes on this console
  - *frames in between*: a game that draws thirty pictures a second gets one more between each two, with everything halfway. It looks smoother, and each picture
    is seen a sixtieth of a second later. What can't be told apart from one picture to the next stays where it is
  - *anisotropic filter*: floors and roads stay sharp further away
- **Screens**:
  - with Game Boy Advances built in: where the game's picture and theirs go, four to six ways for each number of them, the same the other way around, and
    whether they're heard. The right stick's click goes to the next one while the game plays, and its name is seen a moment at a corner; that button can be
    another, or several held together, and the game doesn't get them then
  - *picture shape*: a Wii game is told that the television is 16:9, or 4:3 if you choose that. A GameCube game is 4:3; "16:9, more at the sides" draws its scenes
    wider, so more of them is seen, and leaves the score and the menus with their own form. A game may leave out things that only the sides would show: they appear late there.
    "Stretched" is for games with a wide picture of their own, chosen in them
  - *around the picture*: a picture of yours around the game's (PNG, JPEG or BMP, in `sdmc:/cachalote/pictures`): if it has a hole or a large rectangle of one
    color the game goes in it, if not it's seen at the sides
- **Controls**: what each player has (the kinds above, a Game Boy Advance built in, another console's, or nothing), the system's own screen that says who is which player, who has
  the console's own controls, and who has Toronja Link's. Whatever's changed is unplugged and plugged in at once, as on the console
- **Buttons**: for each kind, which button does what. A press on A waits for the new one, or several together; X leaves it with none, Y puts back the usual one.
  A single Joy-Con held sideways has its own. All of it is kept by game: which controller each player has there, and its buttons
- **Motion, pointer** (Wii): real motion, only shakes, or none; and what moves the pointer. By default that's touching the screen, and a mouse; moving the
  console or the controller, as with a real remote, is there to be chosen. The same two, apart, for the console that has Toronja Link
- **Multiplayer**: Toronja Link, and how the Game Boy Advances of other consoles come
- **Advanced options**: *leave pictures out when late*: when the console can't keep up, a picture is left out now and then, so that the game doesn't slow down. Effects that
  build on the picture before may flicker. *Wait for new effects* and *exact colors*: see Speed

### A game's icon in the HOME menu

On a Switch 1 a game can be started from the HOME menu, without the homebrew menu and with all of the console's memory. X on the game in the list, *General*, *icon in the
HOME menu*: it shows the pictures there are, one is chosen, X changes its name and Y fills the icon with it, and A installs it. The same place takes it out.

The pictures come from the game itself (a disc's own, a Wii channel at several moments and its parts, the save's, those of its title when its files are of a kind that's known),
the last one seen when the game was left, its name written on a card, and yours: PNG, JPEG or BMP files in `sdmc:/cachalote/icons`. One of yours named as the game's file goes first.
With the console on the internet, its covers come from [GameTDB](https://www.gametdb.com) while you look; nothing is asked for before that, and all that's sent is the game's six letters.

- It takes two keys of your own console, from `sdmc:/switch/prod.keys` (Lockpick_RCM makes that file). They're read when an icon is made, and go nowhere else
- The icon starts this program with that file. If `cachalote.nro` is moved, it doesn't work any more; if the game is, it's looked for by its name in the games' folders
- When the game is left, the console goes back to the HOME menu
- The console installs nothing else: the game, its saves and its settings are the ones on the card
- To play by local wireless, start the game in the same way on both consoles, from its icon or from the homebrew menu: they only find each other's rooms so
- Not on the Switch 2

### Game Boy Advances built in

A player's controller, in *Controls*, can be "Game Boy Advance, built in": it's run here and plugged into that player's port, with its screen beside the game's. The player's
own controller is its: A, B, L, R, +, − and the cross. If one person has several players' (one controller for all), pressing the left stick gives it to the next of
them, and so does touching a screen; the one that has it is framed.

Most games send the Advance what it has to run. For those that want a cartridge, *its cartridge* chooses one of those in `sdmc:/cachalote/gba`; what it saves goes in `sdmc:/cachalote/saves/gba`.

### Together

X in the window before a game. One console makes a room, the others go to it, and the first one starts. All need the same disc, region and all, and the
same version of this program; the kinds and buttons of each one's players are those of their own console, from its player 1 on.

- **Connection**: console to console, up close and with no router, or by the network. The same one on all
- **The game** (GameCube): one for all, or each its own, joined by the network adapter, for a game's LAN mode
- **Players on this console**: how many of the four controllers are held here
- **Delay**: the others' buttons take a few hundredths of a second to arrive. "The same for all" makes this console's wait as long; "Only the
  others'" doesn't
- the game goes on from what the room's console has saved. The others get a copy, in `saves/<game>/others`: their own isn't touched
- a menu opened on one console stops all of them. If one leaves, the rest go on; if the room's does, each goes on by itself

What they do unless you change it, with a full controller:

| Switch | GameCube | Wii Remote and Nunchuk | Remote alone | Remote sideways | Classic Controller |
|---|---|---|---|---|---|
| A, B | A, B | A, B | A, B | 2, 1 | a, b |
| X, Y | X, Y | 1, 2 | 1, 2 | A, 1 | x, y |
| L, R | Z (R) | C, shake | swing (held, with the right stick), shake | shake | L, R |
| ZL, ZR | L, R | Z, B | B | B | ZL, ZR |
| +, − | Start, | +, − | +, − | +, − | +, − |
| left stick | stick | the Nunchuk's | the cross | the cross | left stick |
| right stick | C stick | the pointer | the pointer | lifts it to point | right stick |

With a Nunchuk or sideways there's a button for swinging too ("Swing it with the stick"), with none given to it. Games held sideways that ask for something
to be pointed at: the right stick, or a touch on the screen, lifts the remote for two seconds, and its buttons are those of the one alone meanwhile.

Joy-Cons:

- **two, one in each hand**: the right one is the Wii Remote and the left one the Nunchuk, and each feels its own shaking and turning. *Of two Joy-Cons, the remote
  is* the left one, if you choose so: then all is the other way around, the buttons too
- **a single one**: sideways it's a small controller, with its own list of buttons; upright it's a remote, with those of a full controller that it has, SL as − and SR as HOME. By itself it's
  upright for whoever has the Wii Remote that points, and sideways for the rest. *A single Joy-Con is held* says otherwise
- **a Joy-Con 2 as a mouse** (Switch 2): laid on its side on a table and slid, it moves where the remote points. Only then: in the hand it's a controller, and it's one again
  as soon as it's picked up. While it lies there R is a click, which is the remote's A, and ZR another, its B; *Buttons* can give them something else, and the rest of its buttons and
  its stick go on as they were. The one that's a mouse is the one that points, right or left, and the other one the Nunchuk. *A mouse points* turns it off. Not tried on a Switch 2 yet
- a USB mouse does the same, for the player who has the console's own controls

A GameCube controller, by its adapter, has its triggers half way down too.

## Building

- Linux or WSL: `bash pc/build.sh x86` for the PC, `bash pc/build.sh a64` for the translated code under qemu-aarch64; `tools/run.sh` runs either
- the Switch: `bash switch/libs.sh build/libs` once, some minutes, for deko3d and its shader compiler (`third_party`); then `bash switch/build.sh`.
  Both in devkitPro's shell (devkitA64, libnx, switch-mesa, switch-glad)
- the Switch 2: `TARGET=switch2 bash switch/build.sh` (ounce-devkit: libounce, its OpenGL and libkaihen). It needs kaiHEN

`docs/design.md` tells how it's made, and how it's checked.

## Licence

EUPL 1.2, and all of the code outside `third_party` is this project's own. In there, with their own licences: stb_image (public domain or MIT), deko3d (zlib) and uam, its shader
compiler (zlib and Mesa's, MIT), both by devkitPro, with the changes their `README-toronja.md` tell. The small program inside a HOME menu's icon (`src/icon/main.nso`) is nx-hbloader (ISC,
`src/icon/hbloader.txt`). Not connected with Nintendo.
