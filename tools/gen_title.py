#!/usr/bin/env python3.11
"""Draw the main menu's picture and AmiFS's logo, and write them as C, in the program's own colours.

The hills are real: Ailsa Craig and Arran from the shore at Prestwick, looking from 222 to 302
degrees, 8 times as tall as they are."""
import math
import re
import sys

WIDE, HIGH = 320, 256
HORIZON = 214
TALL = 0.30                     # lines for each hundredth of a degree
# The height of the skyline in hundredths of a degree, (first column, heights); from Copernicus GLO-30
SKYLINE = (
    (23, (11, 21, 25, 25, 15)),
    (149, (2, 3, 3, 3, 6, 7, 6, 8, 11, 16, 20, 26, 29, 31, 32, 33, 33, 33, 33, 33, 34, 35, 38, 38, 38, 36, 32,
           31, 31, 31, 31, 30, 31, 31, 30, 31, 33, 34, 35, 37, 45, 52, 53, 53, 53, 54, 58, 58, 59, 59, 58, 56,
           55, 55, 55, 54, 53, 54, 51, 51, 47, 42, 44, 46, 45, 45, 45, 45, 44, 49, 54, 56, 56, 54, 52, 53, 54,
           55, 56, 56, 55, 55, 57, 59, 59, 59, 57, 56, 54, 51, 50, 47, 47, 46, 45, 44, 42, 38, 32, 35, 34, 33,
           32, 34, 35, 35, 36, 36, 36, 38, 44, 51, 60, 67, 71, 76, 83, 91, 91, 83, 81, 87, 90, 91, 90, 95, 95,
           86, 77, 73, 77, 88, 95, 104, 111, 108, 100, 96, 100, 94, 100, 103, 102, 103, 102, 100, 90, 81, 78,
           74, 71, 72, 74, 66, 60, 56, 46, 33, 23, 22, 21, 20, 20, 14, 13, 16, 21, 26, 29, 34, 38, 39, 32, 16,
           5)),
)
SKY = ((0, (10, 20, 44)), (70, (30, 48, 84)), (130, (92, 72, 92)), (170, (170, 96, 76)),
       (196, (222, 150, 84)), (HORIZON, (244, 206, 120)))
SEA = ((HORIZON, (190, 128, 84)), (224, (84, 72, 84)), (HIGH, (8, 20, 40)))
SUN = (176, 190, 13)            # behind the south of Arran, as in spring and autumn
# Letters in a box 10 wide and 12 high: outlines, and then holes
LETTERS = {
    "A": [[(0, 12), (3.6, 0), (6.4, 0), (10, 12), (7.2, 12), (6.5, 9.4), (3.5, 9.4), (2.8, 12)],
          [(4.1, 7.2), (5.9, 7.2), (5, 3.6)]],
    "M": [[(0, 12), (0, 0), (2.8, 0), (5, 4.6), (7.2, 0), (10, 0), (10, 12), (7.4, 12), (7.4, 4.8), (5, 9.2),
           (2.6, 4.8), (2.6, 12)]],
    "I": [[(0, 12), (0, 0), (2.7, 0), (2.7, 12)]],
    "F": [[(0, 12), (0, 0), (8.6, 0), (8.6, 2.4), (2.7, 2.4), (2.7, 5), (7.4, 5), (7.4, 7.3), (2.7, 7.3), (2.7, 12)]],
    "S": [[(1.6, 0), (9, 0), (9, 2.4), (2.7, 2.4), (2.7, 4.8), (7.8, 4.8), (9.2, 6.2), (9.2, 10.6), (7.8, 12),
           (0.2, 12), (0.2, 9.6), (6.5, 9.6), (6.5, 7.2), (1.6, 7.2), (0.1, 5.8), (0.1, 1.4)]],
}
STEP = {"I": 4.4, "F": 9.8}     # to the next letter; 11.2 for the others
BAYER = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))


def ramp(stops, at):
    for (y0, a), (y1, b) in zip(stops, stops[1:]):
        if at <= y1:
            return [p + (q - p) * (at - y0) / (y1 - y0) for p, q in zip(a, b)]
    return list(stops[-1][1])


def inside(outlines, x, y):
    odd = False
    for line in outlines:
        for (x0, y0), (x1, y1) in zip(line, line[1:] + line[:1]):
            if (y0 > y) != (y1 > y) and x < x0 + (y - y0) * (x1 - x0) / (y1 - y0):
                odd = not odd
    return odd


def paint(picture, outlines, color):
    """Fill with a colour, or one for each line; the edges are mixed from 4 by 4 points."""
    xs, ys = zip(*(p for line in outlines for p in line))
    for y in range(max(0, int(min(ys))), min(HIGH, int(max(ys)) + 1)):
        ink = color(y) if callable(color) else color
        for x in range(max(0, int(min(xs))), min(WIDE, int(max(xs)) + 1)):
            part = sum(inside(outlines, x + (i + .5) / 4, y + (j + .5) / 4) for i in range(4) for j in range(4)) / 16
            if part:
                picture[y][x] = [a + (b - a) * part for a, b in zip(picture[y][x], ink)]


def round_shape(x, y, wide, high, corners=24):
    turns = [2 * math.pi * i / corners for i in range(corners)]
    return [(x + wide * math.cos(t), y + high * math.sin(t)) for t in turns]


def scenery():
    sun_x, sun_y, sun_r = SUN
    picture = []
    for y in range(HIGH):
        row = []
        for x in range(WIDE):
            color = ramp(SKY if y < HORIZON else SEA, y)
            if y < HORIZON:                             # the glow
                glow = max(0, 1 - math.hypot((x - sun_x) / 1.7, y - sun_y) / 70) ** 2
                color = [c + (g - c) * glow * .8 for c, g in zip(color, (255, 214, 110))]
            else:                                       # its light on the water, in broken lines
                far = y - HORIZON + 1
                reach = 7 + far * .35 + 5 * math.sin(y * 2.1) + 3 * math.sin(y * 5.3)
                if abs(x - sun_x + 2 * math.sin(y * 1.7)) < reach and (y * 7 // 5) % 2:
                    color = [c + (g - c) * max(.25, 1 - far / 50) for c, g in zip(color, (255, 206, 104))]
            row.append(color)
        picture.append(row)
    paint(picture, [round_shape(sun_x, sun_y, sun_r, sun_r, 48)], (255, 236, 160))
    for first, heights in SKYLINE:
        shore = [(first + i + .5, HORIZON - h * TALL) for i, h in enumerate(heights)]
        paint(picture, [[(first, HORIZON)] + shore + [(first + len(heights), HORIZON)]],
              lambda y: ramp(((170, (52, 38, 52)), (HORIZON, (92, 60, 62))), y))
    return picture


def logo(picture, left, top, size):
    def letters(dx, dy, color):
        x = 0
        for letter in "AMIFS":
            paint(picture, [[(left + dx + (x + px + (12 - py) * .22) * size, top + dy + py * size) for px, py in line]
                            for line in LETTERS[letter]], color)
            x += STEP.get(letter, 11.2)

    letters(2, 2, (4, 8, 20))
    bottom = top + 12 * size
    middle = top + 6.1 * size                           # the letters have a horizon of their own
    letters(0, 0, lambda y: ramp(((top, (120, 170, 220)), (middle - 1, (236, 244, 250))), y) if y < middle else
            ramp(((middle, (255, 190, 60)), (bottom, (196, 92, 60))), y))


def aircraft(picture, x, y, size, bank):
    """A light aircraft with a high wing, from behind."""
    c, s = math.cos(math.radians(bank)), math.sin(math.radians(bank))
    dark, light = (14, 16, 28), (246, 196, 120)

    def part(points, color=dark):
        paint(picture, [[(x + (px * c - py * s) * size, y + (px * s + py * c) * size) for px, py in points]], color)

    part([(-5.5, -1.5), (-5.1, -1.5), (-1, 1.6), (-1.3, 1.9)])           # struts
    part([(5.5, -1.5), (5.1, -1.5), (1, 1.6), (1.3, 1.9)])
    part([(-.8, 1.8), (-.4, 1.8), (-2.4, 4), (-2.8, 4)])                 # wheels
    part([(.8, 1.8), (.4, 1.8), (2.4, 4), (2.8, 4)])
    part(round_shape(-2.6, 4.2, .45, .8, 12))
    part(round_shape(2.6, 4.2, .45, .8, 12))
    part(round_shape(0, .4, 1.5, 2.1))
    part([(-12, -2.5), (-1.5, -2.2), (1.5, -2.2), (12, -2.5), (12, -1.9), (1.5, -1.3), (-1.5, -1.3), (-12, -1.9)])
    part([(-12, -2.6), (0, -2.3), (12, -2.6), (12, -2.3), (0, -1.9), (-12, -2.3)], light)
    part([(-4, .2), (4, .2), (4, .7), (-4, .7)])                         # tail
    part([(-.3, .4), (-.2, -4), (.2, -4), (.3, .4)])


def palette():
    """The program's colours, from the file they are kept in."""
    text = open("src/core/palette.c").read()
    order = re.findall(r"RAMP_\w+", re.sub(r"/\*.*?\*/", "", open("src/core/palette.h").read()).split("}")[0])
    ends = {name: list(map(int, re.findall(r"\d+", values)))
            for name, values in re.findall(r"\[(RAMP_\w+)\]\s*=\s*(\{\{.*?\}\})", text)}
    return [[ends[name][c] + (ends[name][3 + c] - ends[name][c]) * shade // 15 for c in range(3)]
            for name in order for shade in range(16)]


def mixture(want, colors):
    """16 of the program's colours, dark to light, that look like this one together."""
    owed = [0, 0, 0]
    mix = []
    for _ in range(16):
        goal = [w + .75 * o for w, o in zip(want, owed)]
        best = min(range(256), key=lambda i: sum(w * (a - b) ** 2 for w, a, b in zip((3, 5, 2), colors[i], goal)))
        mix.append(best)
        owed = [o + w - c for o, w, c in zip(owed, want, colors[best])]
    return sorted(mix, key=lambda i: sum(w * c for w, c in zip((3, 6, 1), colors[i])))


def in_colors(picture, colors):
    known = {}
    out = []
    for y, row in enumerate(picture):
        for x, color in enumerate(row):
            want = tuple(round(c / 6) * 6 for c in color)
            if want not in known:
                known[want] = mixture(want, colors)
            out.append(known[want][BAYER[y & 3][x & 3]])
    return out


def main():
    picture = scenery()
    aircraft(picture, 254, 112, 3.2, -14)
    logo(picture, 12, 16, 3.9)
    pixels = in_colors(picture, palette())
    with open(sys.argv[1], "w") as out:
        out.write('#include "render/menuview.h"\n\nconst uint8_t title_picture[SCREEN_W * SCREEN_H] = {\n')
        for i in range(0, len(pixels), 32):
            out.write(",".join(map(str, pixels[i:i + 32])) + ",\n")
        out.write("};\n")


main()
