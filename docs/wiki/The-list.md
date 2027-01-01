# The list of games, and how it looks

What's on the card, with each game's own picture and name. What the program looks like is chosen here too, for the list and for every menu.

## Going through it

| | |
|---|---|
| **Cross, left stick** | From one game to another. Held, it goes faster |
| **L, R** | A page back, a page on |
| **A**, or a touch | The chosen game's window; there, A starts it |
| **X** | Its [settings](Settings.md) |
| **A stick, pressed** | The next view |
| **−** | The card's folders, a USB drive's, and [the network's](USB-and-network.md) |
| **Y** | The program's own settings |
| **+** | Leave |

It opens on the last game you played. A touch on a game chooses it, and another one opens it; what the buttons do is written along the bottom, and that can be touched too.

A game that can't be opened says why under its name, in another colour: a key it needs, a copy that was cut, a file of a kind that isn't read. [What each message means](Problems.md#it-says).

## The views

**A stick, pressed**, goes from one to the next, and *View*, in the program's settings, has them all:

| | |
|---|---|
| **List** | A line for each game, with its console and its maker |
| **Grid** | Large pictures, fifteen at a time |
| **Small pictures** | Many at once, and the chosen one's name above |
| **Carousel** | One in the middle, the others at its sides |
| **Details** | The names on the left; on the right, all about the chosen one: console, maker, region, code, size, file |

The pictures and the names are the games' own: a disc's banner, a Wii channel's, a Wii U's icon. A Nintendo 64 cartridge has none: its picture is the last one you saw of it. They're read the first time the list sees each game, one after another while you look, and kept in
`/cachalote/cache`: the next time they're there at once.

The same game twice, from two regions, has its region after its name. A game of several discs is [one game](Files-and-folders.md#games-of-several-discs).

## More folders

It looks in `/cachalote/games` and in the folders right inside it, and no deeper. To look somewhere else too, with nothing to copy again:

1. **−** in the list. The card is there, a USB drive, and the places on the network; and in each one its folders, and how many games there are.
2. **A** goes into one, **B** out of it.
3. **X**: look for games in this one, from now on, and in the folders right inside it.

They're written in `/cachalote/folders.txt`, one in each line: take a line away, and that folder isn't looked in any more.

After copying games while the program was open: **Y**, *Look for games again*.

## Colours

**Y**, *Theme*: White, Grapefruit, Red, Pink, Green, Blue, Purple, Dark, Night blue. It's for the list, for a game's window, and for the menu over a game.

**Your own.** *Own colours* starts from the theme that's on, and has four parts, each with its hue, its strength and its brightness: left and right change them, and it's seen at once.

| | |
|---|---|
| **Background** | What's behind everything |
| **Buttons and cursor** | The button that goes on, and the frame of what's chosen |
| **Other buttons** | The ones that aren't, and the row under the cursor |
| **Values** | What each option is set to |

There's no way to leave it unreadable: letters that couldn't be read on their background are made lighter or darker. *Back to the theme's own* takes them all away.

## Miis

**Y**, *Make or change Miis* opens the Switch's own editor. The Wii's games find in their list those made there, from the next time they start.
