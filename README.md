# Cachalote

One program for the Switch and the Switch 2 that plays **your own** GameCube, Wii, Wii U and Nintendo 64 games straight from their files: put a disc's image, or a cartridge's, on the card and choose it.
Version 0.2.0: [what's new](docs/wiki/Whats-new.md).

A game's code isn't followed instruction by instruction while it plays, as an emulator does: it's translated to the console's own, all of it, before the game starts (*static
recompilation*). The console does that by itself, in one or two seconds for most games, and four to six for those of the Wii U. No PC is needed.

> [!WARNING]
> Unofficial software, provided "as is", with no warranty of any kind. Back up your SD card and your saves first, and use only dumps of games you own. It includes no
> games, keys or Nintendo files, and it can't get any.

## Quick start

1. Copy `cachalote.nro` to `/switch/cachalote/` on the card.
2. Copy your games to `/cachalote/games/`: `.rvz`, `.iso`, `.wbfs`, `.z64` and [others](docs/wiki/Files-and-folders.md). Or leave them on [a USB drive, a PC or a NAS](docs/wiki/USB-and-network.md).
3. Open the Homebrew menu **with full memory** (hold R while opening a game), start Cachalote and choose a game.

In a game, **+ and − together** show your controls, drawn, and + again its settings; held for a second and a half, they leave it. The whole of it: **[Get started](docs/wiki/Get-started.md)**.
If you have your games in Dolphin or Cemu: **[what goes where](docs/wiki/From-Dolphin-or-Cemu.md)**.

## What it does

- **GameCube, Wii and the Wii's shop** (`.wad`), with games of several discs, and discs with several games, handled by themselves. **Wii U** games, with their updates.
- **Nintendo 64** cartridges, with a Rumble Pak, a Controller Pak, or a [Transfer Pak](docs/wiki/Nintendo-64.md) that takes your Game Boy games and their saves.
- **Any controller as any other**: a GameCube's, a Wii Remote upright, sideways, with a Nunchuk or with a Classic Controller, for four players, with its own buttons for each
  game, and **drawn over it** when you ask which one is which. Two Joy-Cons are a remote and a Nunchuk, with their motion; the touch screen, a stick or a mouse point.
- **Vibration**, a Wii Remote's speaker heard and felt in the hand, and **microphones**: on USB, a headset's or the console's own, for the games that listen.
- **From the card, a USB drive or the network**: shared folders, NFS, WebDAV, FTP, a web server.
- **Game Boy Advances** on the GameCube's controller ports: up to four **on the same screen**, or each on **another console** with Toronja Loader.
- **Playing together**: two to four consoles in one game, from console to console or by the network, whether the game was made for that or not.
- **Another console's screen**: with [Toronja Link](docs/wiki/Toronja-Link.md), in the zip, it shows the game and plays with its own controls, or is a Wii U's GamePad.
- **Amiibo** in Wii U games, read and written by the Switch itself, or by another one with Toronja Link. The Switch's own **Miis**, in the Wii's games.
- **The picture**: up to 4x the console's resolution, 16:9 with more at the sides for GameCube games, twelve filters, and [frames in between](docs/wiki/Frames-in-between.md), experimental, up to 60 or 120 a second.
- **Yours**: saves, cheats, patches and texture packs are Dolphin's and Cemu's own files, in folders of the same names.
- **Your language**: games find their console in this one's, or in another you choose for each, if they have it.
- **Updates by itself**, if you want them: with internet, the list says when there's [a newer version](docs/wiki/Updates.md) and installs it. And a game that stopped can be [told of with a phone](docs/wiki/Logs.md).
- **Menus** with each game's picture, five views, nine themes and your own colours, by buttons or by touch. On a Switch, an **icon for a game in the HOME menu**.

How fast it goes and what isn't there: **[What works](docs/wiki/What-works.md)**. It is young: expect faults.

| | Switch (Atmosphère) | Switch 2 (kaiHEN) |
|---|---|---|
| GameCube, Wii | Yes | Yes, experimental |
| Wii U | Yes, in the making | Yes, in the making, experimental |
| Nintendo 64 | Yes, experimental | Yes, experimental |
| Icon in the HOME menu | Yes | No |
| A Joy-Con as a mouse | | Yes, experimental |

## [The wiki](docs/wiki/Home.md)

| Page | |
|---|---|
| [Get started](docs/wiki/Get-started.md) · [Questions](docs/wiki/Questions.md) · [What's new](docs/wiki/Whats-new.md) | The first game, the list, the menu in a game; what's asked first; each version |
| [Files and folders](docs/wiki/Files-and-folders.md) · [USB and network](docs/wiki/USB-and-network.md) · [From Dolphin or Cemu](docs/wiki/From-Dolphin-or-Cemu.md) | What files it opens, sending them by the network, large ones on a FAT32 card; games played from a drive, a PC or a NAS; what you already have |
| [Saves](docs/wiki/Saves.md) · [Keys](docs/wiki/Keys.md) | Keeping your saves and moving them; the few games that need a key |
| [The list of games](docs/wiki/The-list.md) | Views, more folders, themes and your own colours |
| [Controls](docs/wiki/Controls.md) | Your buttons, drawn; which controller each game wants, and every button |
| [The Wii Remote](docs/wiki/Wii-Remote.md) · [The controllers in your hands](docs/wiki/Controllers.md) | Motion, pointing, held sideways, setups that work well; what each controller can do, four players |
| [Sound, vibration and the microphone](docs/wiki/Sound-and-vibration.md) | How loud, what's felt in the hands, games that listen |
| [Multiplayer](docs/wiki/Multiplayer.md) | Several players on one console, or on several |
| [Game Boy Advances on the screen](docs/wiki/GBA-on-the-screen.md) · [on other consoles](docs/wiki/GBA-with-Toronja-Loader.md) | For the GameCube games that use them |
| [Toronja Link](docs/wiki/Toronja-Link.md) | The game on another console's screen |
| [Settings](docs/wiki/Settings.md) · [The picture](docs/wiki/Picture.md) · [Frames in between](docs/wiki/Frames-in-between.md) | Each option, and what it costs; sizes, 16:9, the filters one by one; a game of 30 seen at 60 or 120 |
| [Cheats, patches and other textures](docs/wiki/Cheats-and-textures.md) | The files made for Dolphin, and cheats of your own |
| [Speed](docs/wiki/Speed-and-response.md) | When a game is slow, and how soon a button is seen |
| [Wii U games](docs/wiki/Wii-U.md) | Two screens, players, amiibo |
| [On a Switch 2](docs/wiki/Switch-2.md) · [On Windows](docs/wiki/Windows.md) · [An icon in the HOME menu](docs/wiki/HOME-menu-icon.md) | What it needs, and what's different there; the icon, on a Switch only |
| [What works](docs/wiki/What-works.md) · [Problems](docs/wiki/Problems.md) | Speeds, what's missing, what each message means |
| [Updates](docs/wiki/Updates.md) · [Telling of a problem](docs/wiki/Logs.md) | Newer versions, brought by the program itself; sharing a log with a phone |

## Building

In devkitPro's shell (devkitA64, libnx, switch-mesa, switch-glad). The first time it also makes the graphics libraries, for some minutes:

    bash switch/build.sh                    # the Switch: build/switch/cachalote.nro
    TARGET=switch2 bash switch/build.sh     # the Switch 2, with ounce-devkit: build/switch2/cachalote.nro

`GBA=folder`, Toronja Loader's source, adds what needs the Game Boy Advance and the play between consoles: the releases have it. For Windows, with MSYS2's
MinGW-w64 compiler: `python desktop/build.py`. For tests on Linux or WSL: `bash pc/build.sh x86`. How it's made and how it's checked: [`docs/design.md`](docs/design.md), and [`docs/wiiu.md`](docs/wiiu.md) for the Wii U.

## Licence

EUPL 1.2 ([LICENSE](LICENSE)); the rest in [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md). A sister of [Toronja Loader](https://github.com/Olmectron/toronja-loader), which
plays 3DS and DS games. Not connected with Nintendo.
