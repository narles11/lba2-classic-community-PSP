#!/usr/bin/env python3
"""Draws ICON0.PNG, the port's picture in the PSP's Game menu: the project's name on a plain
ground. Nothing in it comes from the game. Needs Pillow."""
import os

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = os.path.join(HERE, "../../assets/fonts/ZillaSlab-Bold-CP850.ttf")
W, H, SCALE = 144, 80, 4

image = Image.new("RGB", (W * SCALE, H * SCALE))
draw = ImageDraw.Draw(image)
for y in range(H * SCALE):
    t = y / (H * SCALE)
    draw.line([(0, y), (W * SCALE, y)], fill=(int(18 + 14 * t), int(38 + 50 * t), int(66 + 62 * t)))


def centred(text, size, top, colour):
    font = ImageFont.truetype(FONT, size * SCALE)
    left, up, right, _ = draw.textbbox((0, 0), text, font=font)
    draw.text(((W * SCALE - (right - left)) / 2 - left, top * SCALE - up), text, font=font, fill=colour)


centred("LBA2", 40, 9, (245, 240, 225))
draw.rectangle([22 * SCALE, 44 * SCALE, 122 * SCALE, 45 * SCALE], fill=(120, 200, 205))
centred("Classic Community", 14, 50, (200, 225, 230))
centred("PSP", 11, 66, (120, 200, 205))
image.resize((W, H), Image.LANCZOS).save(os.path.join(HERE, "ICON0.PNG"), optimize=True)
