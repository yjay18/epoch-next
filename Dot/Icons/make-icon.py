#!/usr/bin/env python3
# Draws Dot's mark for the macOS 26 app icon into UI/Icons/macos/AppIcon.icon: the dotted sun setting over a dotted
# road, as Electron Dot's app/build/make-icon.js draws it, across the whole canvas, since Icon Composer draws the plate.
# The flat icon for older macOS is Electron Dot's own app/build/icon.iconset, copied over UI/Icons/macos/app_icon.iconset.

import math
import pathlib

ASSETS = pathlib.Path(__file__).resolve().parents[2] / "UI/Icons/macos/AppIcon.icon/Assets"
SIZE = 1024
N = 17  # odd, so the road has a centre column
PAD = SIZE * 0.09
CELL = (SIZE - 2 * PAD) / N
HORIZON = round(N * 0.55)


def dots(mono):
    for j in range(N):
        for i in range(N):
            u, v = (i + 0.5) / N, (j + 0.5) / N
            colour, opacity, radius = "#ecebe6", 0.13, 0.28
            if j == HORIZON:
                opacity, radius = 0.42, 0.34
            elif j < HORIZON and math.hypot(u - 0.5, v - (HORIZON + 0.5) / N) < 0.3:
                colour, opacity, radius = "#ff6a2b", 1, 0.4  # the sun, setting on the horizon
            elif (j > HORIZON and abs(u - 0.5) <= 0.03 + (j - HORIZON) / (N - 1 - HORIZON) * 0.45
                  and not (i == (N - 1) // 2 and (j - HORIZON) % 2 == 0)):
                opacity, radius = 1, 0.4  # the road widens towards us, with gaps in its centre line
            if mono:
                colour = "#ffffff"
            yield (f'<circle cx="{PAD + (i + 0.5) * CELL:.2f}" cy="{PAD + (j + 0.5) * CELL:.2f}" '
                   f'r="{CELL * radius:.2f}" fill="{colour}" fill-opacity="{opacity}"/>')


def svg(mono):
    body = "\n".join(dots(mono))
    return f'<svg xmlns="http://www.w3.org/2000/svg" width="{SIZE}" height="{SIZE}" viewBox="0 0 {SIZE} {SIZE}">\n{body}\n</svg>\n'


for name, mono in (("mark.svg", False), ("mark-dark.svg", False), ("mark-mono.svg", True)):
    (ASSETS / name).write_text(svg(mono))
