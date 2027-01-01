# Frames in between: smoother movement

Many games draw 30 pictures a second, or 20, and some of those that draw 60 don't always reach them. **Frames in between** makes others between the game's own, so that what moves is seen at more of the
screen's turns. It's off until you turn it on: in a game, **+ and −**, then **+**, *Graphics*, **Frames in between**.

> **Experimental.** Some games go in jerks with it, or show things out of their place, and a faster console doesn't always cure it. If that's how yours goes, put it at *Off*: nothing else changes.

- [Which one](#which-one)
- [What to expect](#what-to-expect)
- [When to leave it off](#when-to-leave-it-off)
- [European games of 50](#european-games-of-50)
- [For 120](#for-120)
- [Is it doing something?](#is-it-doing-something)
- [How it's done](#how-its-done)

## Which one

| | A game of 30, 25 or 20 | A game of 60 |
|---|---|---|
| **Off** | As it is | As it is |
| **To 60** | Moves as one of 60 | Stays as it is. What it loses now and then is filled in: a picture that comes late, or a heavy place where it goes at 50 |
| **Up to 120** | Up to 120, on a screen that has them | The same. With a screen of 60 it's as *To 60* |

It's for GameCube and Wii games. A Wii U game doesn't have it.

## What to expect

- **It's seen later.** A picture between two can't be made until there's the second one, so everything is shown one of the game's pictures later: 33 thousandths of a second in a game of 30, 17 in one of 60. Some more
  where there are gaps to fill
- **It isn't faster.** A game that goes slower than it should still does, and its sound with it. It's only seen smoother
- **What can't be known isn't.** What crosses the screen in two pictures, turns quickly or changes its shape may flicker, or be out of its place, for that moment. Water, smoke and what's drawn in a new way each time can stay
  at the game's own pace
- **When the view changes** all at once, there's none between one view and the next
- **It costs what a picture costs.** Each one made is as much work for the graphics chip as one of the game's. Where there isn't time for them there are fewer, or none, so a slow game isn't made slower
- **Jerks.** A game that's about at the limit has them in one place and not in the next, and going from 60 to 30 and back is seen. They don't come back at once, and each time later, so that it doesn't happen all the time. *Resolution* one down gives them room

## When to leave it off

- Fights, races against others, music games: anything where you answer to what you see
- If it bothers you more than it helps: some made pictures have faults, and some games show them more than others
- If the graphics chip is full already. Go down one in *Resolution* first: [how large it's drawn](Picture.md#how-large-its-drawn)

It's at its best in adventures and in games of 30 that are calm to play.

## European games of 50

Many European discs ask at the start whether to go at 60: say yes, and there's nothing else to do. Those that only go at 50 have two ways to the 60 of a screen, both in *Graphics*:

| | What it does | For |
|---|---|---|
| **Frames in between**, *To 60* | The game goes at its own speed, and the pictures it shows are made for the screen's sixty turns | Any of them. The speed is the one it was sold with |
| **50 Hz games at 60** | The game itself makes sixty pictures a second in place of fifty | Those made for 60 and only slowed down for Europe, which have their own speed back. Others go a fifth faster than they should |

With *50 Hz games at 60* nothing is made up, and it answers to the buttons sooner than at 50, but there's a fifth more work for the console. How to know which kind a game is: if its people and its clock go too fast, it had been made for
50 already, and *Frames in between* is the one for it. The music and the voices sound as they did; in some games they may no longer go along with the pictures of a scene.

The row is only there in games of Europe, and it does nothing while one goes at 60 by itself. With others, by wireless or the network, all go at the game's own speed.

## For 120

| | |
|---|---|
| **Switch 2, in the hands** | Its own screen has them. With *Up to 120*, it's asked for them |
| **Switch 2, in the dock** | A television with 120 Hz, and the console set to use them in its *System Settings* |
| **Switch** | Its screen and its dock give 60: *Up to 120* does what *To 60* does |

From 30 to 120 the graphics chip paints four times as many pictures: *Auto*, or 2x, before anything larger.

## Is it doing something?

*General*, **Show FPS**:

| In the corner | |
|---|---|
| `30 FPS` | Only the game's own |
| `60 FPS (game 30)` | One made for each of the game's |
| `48 FPS (game 30)`, or 60 and 30 by turns | There's no time for all of them: *Resolution* down, or a lighter filter |
| `60 FPS (game 27)  90%` | It's filled in, but the game itself goes slowly: [Speed](Speed-and-response.md) |

If there are none at all, look at *Advanced options*, **Vertical sync**: it has to be on, as it comes. Without it no picture has its turn, and there's nothing to be between.

## How it's done

It isn't made from the two pictures, as televisions do, but from what the game draws them with: each thing is drawn again, whole and sharp, part of the way from where it was to where it is. That's why letters and edges aren't
smeared, and why what isn't found in both pictures stays where it was. The long story is in [the design's notes](../design.md#pictures-in-between-and-pictures-left-out).
