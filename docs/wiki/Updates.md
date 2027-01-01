# Updates

**On the consoles.** With internet, Cachalote can bring its own newer versions from [the releases at GitHub](https://github.com/Olmectron/cachalote/releases) and put them in its place. Nothing changes until you say so.

## When there's a new one

The list opens as always, and GitHub is asked meanwhile, once an hour at most. If there's a newer version, a window says what's new in it:

| | |
|---|---|
| **A** | It's downloaded, checked and installed. The program closes and opens again with it |
| **B** | Later: it's told again the next day |
| **X** | Not this one: nothing is said until there's another |

Without internet nothing is said, and the list doesn't wait for anything.

## When you want to look

**Y** in the list, *Updates*:

| | |
|---|---|
| **Look when the list opens** | Off: nothing is asked by itself. *Look now* is still there |
| **Early versions** | Whether those that are still being tested count. *No*: only the others are told of |
| **Look now** | Asks at that moment, and shows below all the versions there are |
| **Go back to...** | The one you had before the last change. The one you leave is kept in exchange |
| Each version | What's in it, and **A** to install it: a newer one, an older one, or the same again |

## What it does with your files

- Only the program's own file is changed, wherever you have it and whatever you called it. Games, saves and options stay as they are
- What comes is compared with the sum GitHub gives for it. If something is missing, or the network goes, nothing is changed
- The one you had is kept in `/cachalote/updates/before.nro`
- All that's sent is the question for those files: nothing of yours, nor of the console

Toronja Link and Toronja Transfer, which come in the same zip, aren't changed: [take the zip](https://github.com/Olmectron/cachalote/releases) for newer ones.

## To go back to one that has no updates

0.1.4 and those before it don't have this page's menu. To come back from one of them, copy `/cachalote/updates/before.nro` from the card to where the program is, `/switch/cachalote/cachalote.nro`, or take the zip again.

## If it can't

| It says | What to do |
|---|---|
| *the console isn't on the internet* | Connect it in the console's own settings. In airplane mode there's none |
| *GitHub couldn't be asked*, *It couldn't be downloaded* | Try again in a while: the reason is beside it. A network that blocks Nintendo's servers can block this too, if it blocks everything |
| *It couldn't be installed* | The card is full, or can't be written. The version you had is still there |

Each step is written in `/cachalote/updates/log.txt`: it's what to send if [you tell of it](Logs.md).
