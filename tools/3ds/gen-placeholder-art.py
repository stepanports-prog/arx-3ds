#!/usr/bin/env python3
"""Generates PLACEHOLDER art for the 3DS packages: icon.png (48x48),
banner.png (256x128) and banner.wav (short quiet chime).

These are stubs to be replaced by real art later. Needs Pillow >= 10.1
(ImageFont.load_default(size=...)), importable without user site-packages.

    python3 -I gen-placeholder-art.py [<out-dir>]   (default: next to this script)
"""
import math
import struct
import sys
import wave
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont, PngImagePlugin

STUB_NOTE = "Original neutral artwork for the Arx Libertatis 3DS port"

BG_TOP = (28, 24, 20)
BG_BOTTOM = (62, 48, 34)
GOLD = (214, 168, 84)
GREY = (150, 140, 128)


def font(size):
    return ImageFont.load_default(size=size)


def gradient(width, height):
    img = Image.new("RGB", (width, height))
    draw = ImageDraw.Draw(img)
    for y in range(height):
        t = y / max(1, height - 1)
        color = tuple(round(a + (b - a) * t) for a, b in zip(BG_TOP, BG_BOTTOM))
        draw.line([(0, y), (width - 1, y)], fill=color)
    return img


def centered_text(draw, box, text, fnt, fill):
    left, top, right, bottom = draw.textbbox((0, 0), text, font=fnt)
    x = box[0] + (box[2] - box[0] - (right - left)) / 2 - left
    y = box[1] + (box[3] - box[1] - (bottom - top)) / 2 - top
    draw.text((x, y), text, font=fnt, fill=fill)


def save_png(img, path):
    info = PngImagePlugin.PngInfo()
    info.add_text("Comment", STUB_NOTE)
    img.save(path, pnginfo=info)


def make_icon(path):
    img = gradient(48, 48)
    draw = ImageDraw.Draw(img)
    draw.rectangle([1, 1, 46, 46], outline=GOLD)
    centered_text(draw, (0, 4, 48, 34), "ARX", font(18), GOLD)
    centered_text(draw, (0, 33, 48, 45), "stub", font(9), GREY)
    save_png(img, path)


def make_banner(path):
    img = gradient(256, 128)
    draw = ImageDraw.Draw(img)
    draw.rectangle([3, 3, 252, 124], outline=GOLD)
    centered_text(draw, (0, 18, 256, 70), "ARX", font(44), GOLD)
    centered_text(draw, (0, 70, 256, 94), "LIBERTATIS", font(20), GOLD)
    centered_text(draw, (0, 100, 256, 118), "New Nintendo 3DS", font(11), GREY)
    save_png(img, path)


def make_chime(path, rate=32000, seconds=0.8):
    frames = bytearray()
    count = int(rate * seconds)
    for i in range(count):
        t = i / rate
        envelope = min(1.0, t / 0.01) * math.exp(-t * 5.0)
        sample = 0.18 * envelope * (math.sin(2 * math.pi * 220.0 * t)
                                    + 0.5 * math.sin(2 * math.pi * 330.0 * t))
        frames += struct.pack("<hh", *([int(max(-1.0, min(1.0, sample)) * 32767)] * 2))
    with wave.open(str(path), "wb") as out:
        out.setnchannels(2)
        out.setsampwidth(2)
        out.setframerate(rate)
        out.writeframes(bytes(frames))


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent
    out.mkdir(parents=True, exist_ok=True)
    make_icon(out / "icon.png")
    make_banner(out / "banner.png")
    make_chime(out / "banner.wav")
    print(f"placeholder art written to {out}")


if __name__ == "__main__":
    main()
