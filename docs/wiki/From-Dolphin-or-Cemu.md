# Coming from Dolphin or Cemu

If you already have your games in one of them, nearly all of it serves here as it is: the images, the saves, the cheats, the textures. The folders have the same names, so it's copying them.

## What goes where

**From Dolphin.** Its folder is in *File, Open User Folder*:

| There | On the card | |
|---|---|---|
| Your images | `/cachalote/games` | `.rvz`, `.iso`, `.wbfs`, `.ciso`, `.wia`, `.wad`. Not `.gcz`: *Convert file*, to `.rvz` |
| `GC` | `/cachalote/GC` | The GameCube's saves, if the memory card is a *GCI Folder*. From a `.raw` card: [export them](Saves.md#from-dolphin-or-cemu-to-here) first |
| `Wii/title/00010000` | `/cachalote/Wii/title/00010000` | The Wii's saves |
| `GameSettings` | `/cachalote/GameSettings` | Cheats and patches, with which of them are on: [more](Cheats-and-textures.md#cheats-and-patches) |
| `Load/Textures` | `/cachalote/Load/Textures` | [Texture packs](Cheats-and-textures.md#other-textures) |

**From Cemu.** Its `mlc01` folder is where you chose it, or in its own:

| There | On the card | |
|---|---|---|
| Your games | `/cachalote/games` | `.wua`, `.wux`, `.wud`, or folders with `code`, `content` and `meta` |
| A game and its update, installed apart | `/cachalote/games` | As one `.wua`: *Convert to .wua* in Cemu puts both in |
| `mlc01/usr/save/00050000` | `/cachalote/wiiu/mlc01/usr/save/00050000` | The saves |
| `keys.txt` | `/cachalote/keys.txt` | Only for `.wux` and `.wud`: [Keys](Keys.md#2-the-wii-us-keys) |

Back to the PC, the same the other way round.

> [!TIP]
> There's no need to copy the games at all: with the PC on, they're played [from its folder, by the network](USB-and-network.md#from-a-pc).

## What doesn't come

| | Instead |
|---|---|
| **Saved states** | There are none here. In Dolphin or Cemu, load yours and save in the game's own way: that one comes |
| **Controller profiles** | What each button does is set here, for each game: [Controls](Controls.md). **+ and − together** show it, drawn |
| **Each game's graphics options** | Most have no place here: there's nothing to adjust for a game to be right. Those there are: [Settings](Settings.md) |
| **Shaders and their caches** | Made again, once, the first time each is seen |
| **Cemu's graphic packs** | Not used |
| **Filters** (Dolphin's post-processing) | There are [twelve of our own](Picture.md#filters), and a way to add more |

## What's called something else

| In Dolphin | Here |
|---|---|
| Internal resolution, 1x, 2x, 3x | *Graphics*, **Resolution**: the same numbers, with some in between |
| Aspect ratio, and its widescreen hack | *Screens*, **Picture shape**. *More at the sides* keeps the score and the menus in their form |
| Emulated Wii Remote, its extension, sideways or upright | *Controls*, **Player 1**: each way of holding it is one choice |
| GameCube controller ports, GBA | The same row: [Game Boy Advances](GBA-on-the-screen.md) |
| Show FPS, VPS and speed | *General*, **Show FPS**: with the speed beside it when it isn't whole |
| Netplay | [Together](Multiplayer.md#one-game-on-several-consoles): with consoles near you, or in the same house |
| Dual core, JIT, accuracy | Nothing to choose. What's closest to accuracy is *Advanced options*, **Exact colors** |
| V-Sync | *Advanced options*, **Vertical sync** |

## Why it's not one of them

Neither of the two is inside. A game's program is translated whole before it begins, for the Switch's processor, and all that surrounds it was written for this console:
[how](../design.md). What's shared is the files, on purpose, so that nothing you have is lost in either direction.
