"""The program's icon, switch/icon.jpg: a sperm whale, drawn from a few curves. python tools/icon.py (it needs Pillow)"""
import math, os
from PIL import Image, ImageDraw, ImageFilter

S, N = 256, 8  # its side, and the points drawn for each of its pixels' sides
W = S * N


def curve(points, steps=24):
    """A closed line through the points, round where they have a third value, straight to and from the others"""
    out = []
    n = len(points)
    for k in range(n):
        p0, p1, p2, p3 = (points[(k + j - 1) % n] for j in range(4))
        for s in range(steps):
            t = s / steps
            out.append(tuple(0.5 * (2 * p1[c] + (p2[c] - p0[c]) * t + (2 * p0[c] - 5 * p1[c] + 4 * p2[c] - p3[c]) * t * t + (3 * p1[c] - p0[c] - 3 * p2[c] + p3[c]) * t ** 3) * N for c in (0, 1)))
    return out


def mix(a, b, t):
    return tuple(round(x + (y - x) * t) for x, y in zip(a, b))


SKY, DEEP, BODY, UNDER, INK, FOAM = (255, 176, 92), (226, 92, 38), (38, 54, 82), (92, 114, 148), (18, 26, 42), (255, 246, 232)
im = Image.new("RGB", (W, W))
d = ImageDraw.Draw(im)
for y in range(W):  # a grapefruit's colours
    d.line([(0, y), (W, y)], fill=mix(SKY, DEEP, y / W))

# the body: the great square head to the left, thinner towards the tail, which goes up
body = [(26, 112), (29, 92), (46, 82), (80, 78), (120, 82), (152, 92), (180, 104), (200, 100), (213, 84), (222, 88), (222, 104), (210, 124), (186, 140), (158, 152), (126, 160), (92, 164), (62, 164), (38, 158), (27, 140)]
tail = [(216, 92), (204, 82), (190, 62), (182, 44), (200, 48), (214, 58), (222, 70), (232, 58), (240, 44), (246, 64), (242, 82), (230, 94)]
fin = [(112, 146), (132, 150), (142, 166), (140, 186), (124, 180), (112, 164)]
shade = Image.new("L", (W, W))
sd = ImageDraw.Draw(shade)
for p in (body, tail, fin):
    sd.polygon([(x, y + 7 * N) for x, y in curve(p)], fill=90)
im.paste((120, 40, 16), mask=shade.filter(ImageFilter.GaussianBlur(5 * N)))
mask = Image.new("L", (W, W))
md = ImageDraw.Draw(mask)
for p in (body, tail):
    md.polygon(curve(p), fill=255)
im.paste(BODY, mask=mask)
# its lighter underside, and the long thin jaw
low = Image.new("L", (W, W))
ImageDraw.Draw(low).polygon(curve([(10, 146), (60, 148), (110, 148), (160, 138), (220, 116), (230, 180), (120, 200), (10, 190)]), fill=255)
im.paste(UNDER, mask=Image.composite(low, Image.new("L", (W, W)), mask))
d.line(curve([(27, 143), (60, 146), (92, 143), (100, 137), (92, 143), (60, 146)])[:24 * 3], fill=INK, width=3 * N, joint="curve")
d.polygon(curve(fin), fill=mix(BODY, INK, 0.45))
# the eye, and what it blows
x, y, r = 104, 126, 4.6
d.ellipse([(x - r) * N, (y - r) * N, (x + r) * N, (y + r) * N], fill=FOAM)
r = 2.6
d.ellipse([(x - r - 0.6) * N, (y - r) * N, (x + r - 0.6) * N, (y + r) * N], fill=INK)
for tip, bend in (((22, 40), 0.55), ((44, 30), 0.2), ((66, 42), -0.35)):
    x0, y0 = 45, 74
    last = None
    for k in range(60):
        t = k / 59
        cx, cy = x0 + (tip[0] - x0) * t ** (1.7 if bend else 1), y0 + (tip[1] - y0) * math.sin(t * math.pi * 0.62) / math.sin(math.pi * 0.62)
        r = (2.4 + 2.6 * t)
        d.ellipse([(cx - r) * N, (cy - r) * N, (cx + r) * N, (cy + r) * N], fill=FOAM)
# the sea it's over
wave = [(0, S)] + [(x, 206 + 5 * math.sin(x / 256 * 6 * math.pi)) for x in range(0, S + 1)] + [(S, S)]
d.polygon([(a * N, b * N) for a, b in wave], fill=(34, 116, 150))
wave = [(0, S)] + [(x, 222 + 4 * math.sin(x / 256 * 6 * math.pi + 1.8)) for x in range(0, S + 1)] + [(S, S)]
d.polygon([(a * N, b * N) for a, b in wave], fill=(24, 86, 118))
im.resize((S, S), Image.LANCZOS).save(os.path.join(os.path.dirname(__file__), "..", "switch", "icon.jpg"), quality=95, subsampling=0)
