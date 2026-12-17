#!/usr/bin/env python3
# Copyright (c) 2026-present, the Epoch Next developers.
#
# SPDX-License-Identifier: BSD-2-Clause

"""Regenerate the Aperture E artwork with Python and Pillow, without Electron."""

import argparse
import json
import math
from pathlib import Path

from PIL import Image, ImageDraw

HERE = Path(__file__).resolve().parent
ICONS = HERE.parents[1] / "UI/Icons"
COMPOSER = ICONS / "macos/AppIcon.icon"
PLATE = "#ecebe6"
INK = "#09090a"
EMBER = "#ff6a2b"


def svg(mono=False):
    # Icon Composer supplies the plate (2,2 to 126,126 in the original artwork).
    ink, dot = ("#ffffff", "#ffffff") if mono else (INK, EMBER)
    # actool clips centered strokes to the path bounds. Expand the 11-unit
    # stroke into two concentric arcs and two semicircular end caps.
    dx = math.sqrt(32**2 - 21.82**2) * 5.5 / 32
    dy = 21.82 * 5.5 / 32
    outer, inner = 87.4 + dx, 87.4 - dx
    return f'''<svg xmlns="http://www.w3.org/2000/svg" width="1024" height="1024" viewBox="2 2 124 124" fill="none">
  <path fill="{ink}" d="M{outer:.5f} {42.18-dy:.5f}
    A37.5 37.5 0 1 0 {outer:.5f} {85.82+dy:.5f}
    A5.5 5.5 0 0 0 {inner:.5f} {85.82-dy:.5f}
    A26.5 26.5 0 1 1 {inner:.5f} {42.18+dy:.5f}
    A5.5 5.5 0 0 0 {outer:.5f} {42.18-dy:.5f}Z"/>
  <rect x="27.5" y="58.5" width="50.5" height="11" rx="5.5" fill="{ink}"/>
  <circle cx="96" cy="64" r="6.5" fill="{dot}"/>
</svg>
'''


def raster(size, inset=0, plate=PLATE, ink=INK):
    # Render the same 128-unit geometry at 4x, including round stroke caps.
    canvas = size * 4
    image = Image.new("RGBA", (canvas, canvas))
    draw = ImageDraw.Draw(image)
    margin = round(canvas * inset)
    scale = (canvas - margin * 2) / 124

    def box(x, y, radius):
        cx, cy = canvas / 2 + (x - 64) * scale, canvas / 2 + (y - 64) * scale
        r = radius * scale
        return (round(cx - r), round(cy - r), round(cx + r) - 1, round(cy + r) - 1)

    draw.rounded_rectangle(box(64, 64, 62), round(28 * scale), fill=plate)
    angle = math.degrees(math.asin(21.82 / 32))
    center = 87.4 - math.sqrt(32**2 - 21.82**2)
    draw.arc(box(center, 64, 37.5), angle, 360 - angle, fill=ink, width=round(11 * scale))
    draw.line((round(canvas / 2 - 31 * scale), canvas // 2, round(canvas / 2 + 8.5 * scale), canvas // 2),
              fill=ink, width=round(11 * scale))
    for x, y in ((87.4, 42.18), (87.4, 85.82), (33, 64), (72.5, 64)):
        draw.ellipse(box(x, y, 5.5), fill=ink)
    draw.ellipse(box(96, 64, 6.5), fill=EMBER)
    return image.resize((size, size), Image.Resampling.LANCZOS)


def linux_svg():
    body = svg(mono=False)
    plate = f'  <rect x="2" y="2" width="124" height="124" rx="28" fill="{PLATE}"/>\n'
    return body.replace('fill="none">\n', f'fill="none">\n{plate}', 1)


def generate_linux_icons():
    hicolor = HERE / "linux" / "hicolor"
    scalable = hicolor / "scalable" / "apps"
    scalable.mkdir(parents=True, exist_ok=True)
    (scalable / "com.yuuv.epochnext.svg").write_text(linux_svg())
    master = raster(1024)
    for size in (16, 24, 32, 48, 64, 128, 256, 512):
        apps = hicolor / f"{size}x{size}" / "apps"
        apps.mkdir(parents=True, exist_ok=True)
        master.resize((size, size), Image.Resampling.LANCZOS).save(apps / "com.yuuv.epochnext.png")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--linux", action="store_true", help="Only regenerate Linux hicolor icons.")
    args = parser.parse_args()
    if args.linux:
        generate_linux_icons()
        return

    for name in ("mark", "mark-dark", "mark-mono"):
        (COMPOSER / "Assets" / f"{name}.svg").write_text(svg(name == "mark-mono"))
    config = COMPOSER / "icon.json"
    icon = json.loads(config.read_text())
    channels = [int(PLATE[i:i+2], 16) / 255 for i in (1, 3, 5)]
    color = "srgb:" + ",".join(f"{ch:.5f}" for ch in [*channels, 1])
    icon["fill"] = {"linear-gradient": [color, color]}
    config.write_text(json.dumps(icon, indent=2, separators=(",", " : ")) + "\n")

    # Apple's flat macOS grid has an 824-pixel plate on a 1024-pixel canvas.
    flat = raster(1024, inset=100 / 1024)
    for points in (16, 32, 128, 256, 512):
        for factor, suffix in ((1, ""), (2, "@2x")):
            name = f"icon_{points}x{points}{suffix}.png"
            png = flat.resize((points * factor,) * 2, Image.Resampling.LANCZOS)
            png.save(ICONS / "macos/app_icon.iconset" / name)
    flat.resize((256, 256), Image.Resampling.LANCZOS).save(ICONS / "ladybird.png")
    raster(256, plate="#191129", ink="#d8c8ff").save(ICONS / "ladybird-private.png")
    raster(48).save(HERE / "app-browser.png")
    generate_linux_icons()


if __name__ == "__main__":
    main()
