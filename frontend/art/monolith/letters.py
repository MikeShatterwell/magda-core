# SPDX-License-Identifier: GPL-3.0-or-later
"""Draw the wordmark and the digits in New Rocker (SIL Open Font License) for the frontend.

  python letters.py NewRocker-Regular.ttf
"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

CELL, TITLE = 64, 64
font = ImageFont.truetype(sys.argv[1], 92)
title = ImageFont.truetype(sys.argv[1], 62)
page = Image.new("L", (CELL * 10, TITLE + 96))
draw = ImageDraw.Draw(page)
l, t, r, b = draw.textbbox((0, 0), "Monolith", title)
draw.text((-l, (TITLE - (b - t)) // 2 - t), "Monolith", 255, title)
_, t, _, b = draw.textbbox((0, 0), "0123456789", font)
for i in range(10):
    x0, _, x1, _ = draw.textbbox((0, 0), str(i), font)
    draw.text((i * CELL + (CELL - (x1 - x0)) / 2 - x0, TITLE + (96 - (b - t)) / 2 - t), str(i), 255, font)
page.save(Path(__file__).parent / "letters.png", optimize=True)
print(r - l)
