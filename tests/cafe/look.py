# What the test program drew (main.c, pictures), by a picture of a screen: python look.py tv400.png. The sheet has eight squares across and four down
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert('RGB')
W, H = im.size
def at(n, u, v):  # of the square n, u and v from its top left corner
    x0, y1 = -1 + n % 8 * .25 + .02, 1 - n // 8 * .5 - .04
    return im.getpixel((round((x0 + .21 * u + 1) / 2 * W), round((1 - (y1 - .42 * v)) / 2 * H)))
R, G, B, Y, M, C = (255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0), (255, 0, 255), (0, 255, 255)
wrong = 0
def look(name, n, u, v, want):
    global wrong
    got = at(n, u, v)
    if max(abs(a - b) for a, b in zip(got, want)) > 24: print('WRONG', name, (u, v), got, 'not', want); wrong += 1
CORNERS = [(.08, .08), (.92, .08), (.08, .92), (.92, .92), (.5, .5)]
for n in range(3):
    for u, v in CORNERS: look(f'a rectangle by three corners {n}', n, u, v, G)
for u, v in CORNERS[:4]: look('two rectangles at once', 3, u, v, R if u < .5 else B)
for n, name in ((4, 'four corners'), (5, 'a strip'), (6, 'a fan'), (7, 'triangles')):
    for u, v in CORNERS: look(name, n, u, v, Y)
for (u, v), c in zip(CORNERS, (R, G, B, Y)): look('a flat picture', 8, u, v, c)
# each side of a cube has a darker quarter, where its picture begins: above on the left, seen as its own picture is
half = lambda c: tuple(x // 2 for x in c)
for s, c in enumerate((R, G, B, Y, M, C)):
    for u, v in CORNERS[:4]: look(f"a cube's side {s}", 16 + s, u, v, half(c) if u < .5 and v < .5 else c)
print('the pictures are right' if not wrong else f'{wrong} wrong')
