# Files and folders

## What it opens

| File | Console | |
|---|---|---|
| `.rvz`, `.wia` | GameCube, Wii | Stored or with Zstandard, which is what Dolphin makes unless told otherwise. No key |
| `.iso`, `.gcm`, `.ciso` | GameCube | No key |
| `.iso`, `.ciso`, `.wbfs` | Wii | Encrypted ones need the [Wii's common key](Keys.md#1-the-wiis-common-key). One in clear (`.nkit.iso`) doesn't |
| `.wad` | What the Wii's shop sold | The same key, unless it's in clear |
| `.dol`, `.elf` | GameCube, Wii | Programs |
| `.wua`, or a folder with `code`, `content` and `meta` | Wii U | No key |
| `.wux`, `.wud` | Wii U | [Their keys](Keys.md#2-the-wii-us-keys) |
| `.z64`, `.v64`, `.n64`, or one of them in a `.zip` | Nintendo 64 | No key |

`.gcz` isn't read: make it an `.rvz` with Dolphin. The files' names don't matter: what a game is comes from what's inside.

Changed games (with other levels, or translated) are images like any other.

## Sending them by the network

With no need to take the card out: **Toronja Transfer** ([source](https://github.com/Olmectron/toronja/tree/main/tools/transfer-nx)) is a small program for the console, in Cachalote's zip (`switch/toronja-transfer.nro`), and `tools/send.py` is its other half, on the PC.

1. On the console, open Toronja Transfer. It shows its address.
2. On the PC, in the same network and with Python, from the zip's folder:

        python tools/send.py 192.168.1.20 "my game.rvz" "another game.rvz"

They go to `/cachalote/games`; `--to FOLDER` is for another folder of the card. A folder is sent whole, and what's of 4 GB or more goes in parts by itself. What's cut in the middle is sent again with the
same command: what's there already isn't. **+** closes Toronja Transfer. It has no password: use it in a network you trust, and close it at the end.

## Without copying them

A drive on USB, a PC, a NAS: [Games on a USB drive or on the network](USB-and-network.md). What you have in Dolphin or Cemu: [what goes where](From-Dolphin-or-Cemu.md).

## Files of more than 4 GB

A card in **FAT32** takes none, and many Wii images are larger. Cut it on the PC:

    python tools/split.py "my game.rvz" F:/cachalote/games

It leaves `my game.rvz.part0`, `my game.rvz.part1`... They go together in the same folder, and the list shows one game. A `.wbfs` cut its own way (`.wbf1`...) works too. A card in exFAT
takes them whole.

## A Wii U game with its update

A `.wua` may carry both, and then the game starts updated. Cemu makes them so (*Convert to .wua*), or on the PC, from the decrypted folders:

    python tools/wua.py "my game.wua" "the game's folder" "the update's folder"

Each one is a folder with `code`, `content` and `meta`. It needs Python's `zstandard`. A `.wua` is also the smallest a Wii U game gets, and one file instead of thousands: it's copied to a card much
sooner.

## Games of several discs

Put all the discs in the same folder: the list shows one game. When it asks for the other disc, it's put in by itself, and a corner says so. A disc with several games starts
in its own menu, and goes from one to another.

## Where the games are looked for

In `/cachalote/games` and the folders right inside it, and in those you add: **−** in the list goes through the card's folders, a USB drive's and [the network's](USB-and-network.md), and [**X** adds one](The-list.md#more-folders). They're kept in `/cachalote/folders.txt`.

## What's in `/cachalote`

| | |
|---|---|
| `games/` | Your images |
| `GC/`, `Wii/` | What GameCube and Wii games save, as Dolphin has it. **This is what to back up**: [Saves](Saves.md) |
| `saves/` | A folder for each game with what isn't a save: its console's settings, its effects |
| `saves/gba/` | What the Game Boy Advances' cartridges save |
| `settings/` | Each game's options, and the ones for all |
| `gba/` | Cartridges for the [Game Boy Advances](GBA-on-the-screen.md), `.gba` |
| `pictures/` | Yours, to go around a game's picture |
| `filters/` | More picture filters |
| `icons/` | Your pictures for the games' icons in the HOME menu |
| `folders.txt`, `places.txt` | Where games are looked for, and the [network's places](USB-and-network.md), with their passwords |
| `common.key`, `wiiu-keys.txt` | [Keys](Keys.md), for the few games that need one |
| `wiiu/mlc01/usr/save/` | The Wii U games' own saves, as Cemu has them. **To back up too** |
| `GameSettings/`, `codes/` | [Cheats and patches](Cheats-and-textures.md), a file for each game |
| `Load/Textures/` | [Other textures](Cheats-and-textures.md#other-textures), a folder for each game |
| `Dump/Textures/` | A game's own ones, if they're asked for |
| `wiiu/` | Beside them, `log.txt`, of the last Wii U game, and the effects made for them, which are made again if they're deleted |
| `cache/` | Each game's name and picture, read once. It can be deleted |
| `log.txt`, `log-1.txt`, `log-2.txt` | What happened the last three times: the game's file, its speed, where a fault was. There are no keys in them |
| `logs/` | The logs of games that stopped by themselves, and those you kept: [to share them](Logs.md) |
| `updates/` | The version of the program you had before the last [update](Updates.md), and what was done |

To update the program, replace `cachalote.nro`, or [let it do it](Updates.md): nothing else changes. [What's new](Whats-new.md) in each version.
