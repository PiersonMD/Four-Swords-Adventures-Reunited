#!/usr/bin/env python3
"""Makes app/source/graphics/letters.bin, the letters of the options menu and the messages, from a font:

    setup/make_letters.py <font.ttf> [--3ds]

With --3ds it makes handheld/letters.bin, smaller ones for the 3DS app (paper.h reads those, lowest byte first).

Needs Pillow. The file is in the repository, so this is only for another font or size. For each size it has the height, then
for each character: where its dots start, how far to the right they are, their width, and how far to go for the next one.
tv.cpp reads it."""
import struct
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

SMALL_ONES = '--3ds' in sys.argv
SIZES = (14, 11) if SMALL_ONES else (34, 25)
ORDER = '<' if SMALL_ONES else '>'
CHARACTERS = [chr(c) for c in range(32, 127)] + ['\u2039', '\u203a']  # Both readers have the two arrows as 127 and 128
if not SMALL_ONES: CHARACTERS += ['\u2660', '\u2665', '\u2666', '\u2663']  # 129 to 132: what's entered to pair a GamePad

tables, dots = b'', b''
table_size = len(SIZES) * (4 + 8 * len(CHARACTERS))
for size in SIZES:
    font = ImageFont.truetype(sys.argv[1], size, layout_engine=ImageFont.Layout.BASIC)
    height = sum(font.getmetrics())
    tables += struct.pack(ORDER + 'I', height)
    for character in CHARACTERS:
        left, _, right, _ = font.getbbox(character)
        width = max(0, right - left)
        picture = Image.new('L', (max(1, width), height))
        ImageDraw.Draw(picture).text((-left, 0), character, 255, font)
        tables += struct.pack(ORDER + 'IbBBx', table_size + len(dots), left, width, round(font.getlength(character)))
        dots += picture.tobytes() if width else b''
assert len(tables) == table_size
out = Path(__file__).parent.parent / ('handheld/letters.bin' if SMALL_ONES else 'app/source/graphics/letters.bin')
out.write_bytes(tables + dots)
print(out, out.stat().st_size, 'bytes')
