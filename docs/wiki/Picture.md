# The picture: size, shape, filters, and what's around it

All of it is in a game's settings (**+ and − together**, then **+**), in *Graphics* and *Screens*. It's seen at once behind the menu, and kept for that game.

> [!NOTE]
> This is for GameCube and Wii games. A Wii U's is drawn at its own size, with none of these but *Show FPS*: what it has to choose is [where its two screens go](Wii-U.md#the-two-screens).

- [How large it's drawn](#how-large-its-drawn)
- [16:9 and 4:3](#169-and-43)
- [Filters](#filters)
- [Smoother movement](#smoother-movement)
- [A picture of yours around it](#a-picture-of-yours-around-it)
- [What's in the corner](#whats-in-the-corner)

## How large it's drawn

A GameCube and a Wii drew 640x480 points. Here a scene can be drawn at up to four times that, each way, and its edges are as much finer. Texts and pictures that the game has as drawings don't get finer.

| *Resolution* | Points | |
|---|---|---|
| 1x | 640x480 | As the console did. The lightest |
| 1.5x | 960x720 | One point for each of the 720 lines of the console's own screen: the sharp one that costs least in the hands. What *Auto* is there |
| 1.75x | 1120x840 | Between both, with softer edges |
| 2x | 1280x960 | The best there is to see in the hands. What *Auto* is in the dock |
| 2.25x | 1440x1080 | One point for each of the 1080 lines of a television |
| 2.5x | 1600x1200 | The same with softer edges |
| 3x | 1920x1440 | For a television |
| 4x | 2560x1920 | For a television, with a game that leaves room |

There's one for the hands and another one for the dock, so it changes by itself when you put it in. [Which one a Switch can do](Speed-and-response.md#when-its-the-graphics-chip).

What a scene takes grows with its points: 1.5x has little more than half of those of 2x, and 2.25x little more than half of those of 3x.

**Dynamic resolution** is what to turn on before going down one: only the scenes that don't fit are drawn smaller, and only as much as they need.

**Anisotropic filter**, at 4x or 16x, keeps roads and floors sharp far away. It costs little.

## 16:9 and 4:3

*Screens*, *Picture shape*:

| | GameCube | Wii |
|---|---|---|
| **4:3** | As they were made | The game is told that its television is 4:3 |
| **16:9** | | The game is told that its television is 16:9, and most show more at the sides. As it comes |
| **16:9, more at the sides** | Scenes are drawn wider than the game knows. The score and the menus keep their form | |
| **16:9, stretched** | For the games that have a wide picture among their own options: turn it on there too | |

*More at the sides* isn't something the games were made for: a few don't draw what they believed nobody would see, and it shows as things that appear late at the edges. If it bothers you, go back to 4:3.

A Wii game looks at its television when it starts, so there it counts from the next time.

## Filters

*Graphics*, *Picture filter*. One at a time, over the whole picture:

| | What it does | On a Switch it takes |
|---|---|---|
| **None** | The picture as it is | |
| **Sharper** | For a picture drawn smaller than the screen: it's enlarged along its edges, which stay thin and clean | Some: 4 ms |
| **Smooth edges** | The steps of slanted lines, as straight edges | Some: 5 ms |
| **CRT television** | A curved tube: its lines, its coloured stripes, a little glow | Some: 4 ms |
| **Scanlines** | A flat screen with a dark line between each two of the picture's | Little |
| **Old TV cable** | By the antenna's cable: colours run into each other, and fine detail turns into colours that aren't there | Some: 5 ms |
| **Portable's LCD** | A portable console's screen from near: red, green and blue in each point | Little |
| **Dot matrix** | The first Game Boy's: square dots, with their shadow behind | Little |
| **In the shade** | A screen with no light of its own, in a room | Little |
| **In the sun** | The same, in the sun, which goes through its points and leaves their shadow | Much: 8 ms |
| **Glow** | Bright things shine over what's around them | Much: 8 ms |
| **Painting** | Flat strokes, as with a brush | Little |
| **Toy bricks** | Built with small bricks. Best with a large picture | Little |

There are 16.7 ms for each picture, and the game needs its own. The menu warns about those that take long, and while you play it says what the chosen one takes. On a Switch 2 any of them fits.

**Which one?** *Sharper*, in the hands at 1x: it gives back a good part of what 2x would, and costs less in a heavy game. *Smooth edges*, in the dock at 2x. None, when a game doesn't get to its speed.

**More of them** go in `/cachalote/filters`, as `.glsl` files; `/3ds-nx/filters`, Toronja Loader's, is looked in too. One is a function in GLSL that says the colour of a point of the screen, with its name and what it does
in the two first lines:

```glsl
// name: Green screen
// about: Four shades of one colour, as an old portable's.
vec3 filter_at(vec2 p) {
    float light = floor(bright(sharp(p)) * 3.99) / 3.0;
    return mix(vec3(0.06, 0.22, 0.06), vec3(0.61, 0.74, 0.06), light);
}
```

`p` is the place in the game's picture, in points of it. There's `sharp(p)`, the picture's colour there, and `pixel(p)`, that of the whole point; `before(p)`, the same in the picture before; `bright(c)`, how much light a colour has;
`PICTURE`, its size; `SCALE`, how many of the screen's points each of its points takes; and `FRAME`, a number that goes up. If it can't be made, the picture stays as it is and `log.txt` says why.

## Smoother movement

**Frames in between**, in *Graphics*, is experimental: it makes pictures between the game's own, so that a game of 30 moves as one of 60, and one of 60 is filled in where it doesn't reach them. It's off until you turn it on.

| | |
|---|---|
| **To 60** | For any screen |
| **Up to 120** | For a screen that has them, as a Switch 2's own. On a Switch it does what *To 60* does |

It's seen a little later, some made pictures have faults, and each one is as much work as one of the game's. When to use it and when not, and how to know if there's time for them: [Frames in between](Frames-in-between.md).

## A picture of yours around it

A game in 4:3 leaves two black stripes. Copy a picture to `/cachalote/pictures` (PNG, JPEG or BMP; 1280x720 or larger, in 16:9), and choose it in *Screens*, *Around the picture*. The game goes:

| Your picture has | The game goes |
|---|---|
| A hole: a part that's seen through, in a PNG | In the hole, and under its edges, if they're round |
| A large rectangle of a single colour | In the rectangle |
| Neither | In its usual place, and your picture is seen at the sides |

One made for Toronja Loader serves here. With [Game Boy Advances on the screen](GBA-on-the-screen.md), their screens are what's beside the game, and there's no picture around.

## What's in the corner

*General* has three things to show while you play:

| | |
|---|---|
| **Show FPS** | How many pictures a second are shown. In green, the game goes at its speed. If pictures are made in between, the game's own number is beside; if it goes slower than it should, a percentage |
| **Show resolution** | What it's being drawn at just now, *Dynamic resolution* included |
| **Show clocks and load** | The processor's, the graphics chip's and the memory's clocks, and how busy each one is. [What to do with it](Speed-and-response.md#see-whats-going-on-first) |
