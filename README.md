# Cachalote

One program for the Switch and the Switch 2 that plays **your own** GameCube, Wii and Wii U games straight from their files: put a disc's image on the card and choose it.
Version 0.1.2.

A game's code isn't followed instruction by instruction while it plays, as an emulator does: it's translated to the console's own, all of it, before the game starts (*static
recompilation*). The console does that by itself, in one or two seconds for most games, and four to six for those of the Wii U. No PC is needed.

> [!WARNING]
> Unofficial software, provided "as is", with no warranty of any kind. Back up your SD card and your saves first, and use only dumps of games you own. It includes no
> games, keys or Nintendo files, and it can't get any.

## Quick start

1. Copy `cachalote.nro` to `/switch/cachalote/` on the card.
2. Copy your games to `/cachalote/games/`: `.rvz`, `.iso`, `.wbfs` and [others](docs/wiki/Files-and-folders.md).
3. Open the Homebrew menu **with full memory** (hold R while opening a game), start Cachalote and choose a game.

In a game, **+ and − together** open its settings; held for a second and a half, they leave it. The whole of it: **[Get started](docs/wiki/Get-started.md)**.

## What it does

- **GameCube, Wii and the Wii's shop** (`.wad`), with games of several discs, and discs with several games, handled by themselves. **Wii U** games, with their updates.
- **Any controller as any other**: a GameCube's, a Wii Remote upright, sideways, with a Nunchuk or with a Classic Controller, for four players, with its own buttons for each
  game. Two Joy-Cons are a remote and a Nunchuk, with their motion; the touch screen, a stick or a mouse point.
- **Game Boy Advances** on the GameCube's controller ports: up to four **on the same screen**, or each on **another console** with Toronja Loader.
- **Playing together**: two to four consoles in one game, from console to console or by the network, whether the game was made for that or not.
- **Another console's screen**: with Toronja Link it shows the game and plays with its own controls, or is a Wii U's GamePad.
- **Amiibo** in Wii U games, read and written by the Switch itself, or by another one with Toronja Link. The Switch's own **Miis**, in the Wii's games.
- **The picture**: up to 4x the console's resolution, 16:9 with more at the sides for GameCube games, twelve filters, pictures in between for games at 30.
- **Your language**: games find their console in this one's, or in another you choose for each, if they have it.
- **Menus** with each game's picture, five views, nine themes and your own colours, by buttons or by touch. On a Switch, an **icon for a game in the HOME menu**.

What has been tried, how fast it goes and what isn't there: **[What works](docs/wiki/What-works.md)**. It is young: most games have been played for minutes, none to its end.

| | Switch (Atmosphère) | Switch 2 (kaiHEN) |
|---|---|---|
| GameCube, Wii | Yes | Yes, much less tried |
| Wii U | Yes, in the making | Yes, in the making, much less tried |
| Icon in the HOME menu | Yes | No |
| A Joy-Con as a mouse | | Yes, not tried yet |

## The wiki

| Page | |
|---|---|
| [Get started](docs/wiki/Get-started.md) · [Questions](docs/wiki/Questions.md) | The first game, the list, the menu in a game; what's asked first |
| [The list of games](docs/wiki/The-list.md) | Views, more folders, themes and your own colours |
| [Files and folders](docs/wiki/Files-and-folders.md) · [Saves](docs/wiki/Saves.md) · [Keys](docs/wiki/Keys.md) | What files it opens, large ones on a FAT32 card, where all goes; keeping your saves; the few games that need a key |
| [Controls](docs/wiki/Controls.md) | Which controller each game wants, and every button |
| [The Wii Remote](docs/wiki/Wii-Remote.md) · [The controllers in your hands](docs/wiki/Controllers.md) | Motion, pointing, held sideways, setups that work well; what each controller can do, four players |
| [Multiplayer](docs/wiki/Multiplayer.md) | Several players on one console, or on several |
| [Game Boy Advances on the screen](docs/wiki/GBA-on-the-screen.md) · [on other consoles](docs/wiki/GBA-with-Toronja-Loader.md) | For the GameCube games that use them |
| [Toronja Link](docs/wiki/Toronja-Link.md) | The game on another console's screen |
| [Settings](docs/wiki/Settings.md) · [The picture](docs/wiki/Picture.md) | Each option, and what it costs; sizes, 16:9, the filters one by one |
| [Speed](docs/wiki/Speed-and-response.md) | When a game is slow, and how soon a button is seen |
| [Wii U games](docs/wiki/Wii-U.md) | Two screens, players, amiibo |
| [On a Switch 2](docs/wiki/Switch-2.md) · [An icon in the HOME menu](docs/wiki/HOME-menu-icon.md) | What it needs, and what's different there; the icon, on a Switch only |
| [What works](docs/wiki/What-works.md) · [Problems](docs/wiki/Problems.md) | Speeds, what's missing, what each message means |

## Building

In devkitPro's shell (devkitA64, libnx, switch-mesa, switch-glad). The first time it also makes the graphics libraries, for some minutes:

    bash switch/build.sh                    # the Switch: build/switch/cachalote.nro
    TARGET=switch2 bash switch/build.sh     # the Switch 2, with ounce-devkit: build/switch2/cachalote.nro

`GBA=folder`, Toronja Loader's source, adds what needs the Game Boy Advance and the play between consoles: the releases have it. For a PC (Linux or WSL):
`bash pc/build.sh x86`. How it's made and how it's checked: [`docs/design.md`](docs/design.md), and [`docs/wiiu.md`](docs/wiiu.md) for the Wii U.

## Licence

EUPL 1.2 ([LICENSE](LICENSE)); the rest in [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md). A sister of [Toronja Loader](https://github.com/Olmectron/toronja-loader), which
plays 3DS and DS games. Not connected with Nintendo.
