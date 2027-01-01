# Telling of a problem, and the logs

A log is a text with what the program did: which game, its options, how fast it went and, if something failed, where. It's the best help to mend a fault.

## When a game stops by itself

The next time the list opens, it says so and asks whether you want to share the log. Nothing is sent by itself. **A** shows how; **B**, not now, and the log stays on the card; **X**, don't ask again.

## When nothing stopped, and something's wrong

It's slow, it sounds bad, something isn't drawn: in the game, **+ and −**, **+** for the settings, *Advanced options*, **Keep its log**. Do it just after seeing it. Then, in the list, it's with the others.

## How to share one

**Y** in the list, *Logs*: the last game's is there, and those that were kept. **A** on one shows two ways, and **X** goes from one to the other:

| | |
|---|---|
| **By the network** | With a phone or a computer on the same Wi-Fi, point the camera at the code, or write the address. A page opens with the whole log: keep it, copy it, or tell of it at GitHub from there. It's only there while that screen is open |
| **By GitHub** | The code opens [the project's questions](https://github.com/Olmectron/cachalote/issues) on your phone, with the most important part of the log already written. It asks for an account there, and **nothing is sent until you press its button** |

Say which game it is and its region, what you were doing, and whether it happens again. One question for each problem. Never send the game, a key or a file of the console's.

**On the card**, or [on a PC](Windows.md), they're files: `/cachalote/logs/kept-1.txt` and so on, `/cachalote/log.txt`, the last time's, and `/cachalote/wiiu/log.txt`, of the last Wii U game.

## What's in it, and what isn't

The game's name and that of its file, its options, the kind of console, the speed, the faults. What's shared this way has no names of folders, no addresses of your network, no names of your PC or your NAS, and nothing of the account or the console's number. The files on the card do have folders.

What's told at GitHub can be read by anybody.

## Whether they're written

**Y** in the list, *Logs*:

| **Write a log** | |
|---|---|
| **Always** | As it comes. It's gathered in memory and goes to the card each ten seconds, some 15 KB a minute, never more than a few megabytes in one go. It's done beside the game, which doesn't wait for it, and the last three are kept |
| **If it fails** | It stays in memory, and it's only written if the game stops by itself or you ask for it |
| **Never** | Nothing. If something goes wrong, nobody will know where |

*When a game stops by itself*: **Ask me**, or **Nothing**. In both, its log is kept, the last five of them.
