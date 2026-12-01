#!/usr/bin/env python3
"""Composes the range-mark proof sheet from range_mark_proof's PGMs.

  python3 -I tools/oled-proof/range_mark_sheet.py build tools/oled-proof/range-mark-proof.png

Rows are A0, A1, A2 at 4x, each screen under its caption. A strip at the bottom shows screen 3 of
each candidate at 1x and 2x.
"""

import os
import sys

from PIL import Image, ImageDraw, ImageFont

BG = (22, 22, 26)
PANEL = (8, 8, 10)
LIT = (236, 236, 240)
TEXT = (200, 200, 208)
DIM = (130, 130, 142)
RULE = (64, 64, 76)

MARGIN = 24
SCALE = 4
GAP = 24
CAPTION_H = 22
SECTION_H = 34
HEAD_H = 56
STRIP_GAP = 16

FONT = ImageFont.load_default(size=14)
FONT_SMALL = ImageFont.load_default(size=12)
FONT_HEAD = ImageFont.load_default(size=16)


def read_pgm(path):
    with open(path, "rb") as f:
        data = f.read()
    # P5, then width, height and maxval, each separated by whitespace.
    fields = []
    pos = 2
    while len(fields) < 3:
        while data[pos : pos + 1].isspace():
            pos += 1
        start = pos
        while not data[pos : pos + 1].isspace():
            pos += 1
        fields.append(int(data[start:pos]))
        pos += 1
    w, h, _ = fields
    return Image.frombytes("L", (w, h), data[pos : pos + w * h])


def tinted(gray, scale):
    """A 1-bit gray image as lit and panel colours, scaled by whole pixels."""
    img = Image.new("RGB", gray.size, PANEL)
    img.paste(Image.new("RGB", gray.size, LIT), mask=gray.point(lambda v: 255 if v > 127 else 0))
    return img.resize((gray.width * scale, gray.height * scale), Image.NEAREST)


def read_manifest(out_dir):
    with open(os.path.join(out_dir, "range-mark-screens.txt"), "r", encoding="utf-8") as f:
        rows = [line.rstrip("\n").split("|") for line in f if line.strip()]
    shots = []
    for stem, caption in rows:
        img = read_pgm(os.path.join(out_dir, f"range-mark-{stem}.pgm"))
        shots.append((stem, caption, img))
    return shots


def group_by_candidate(shots):
    groups = {}
    for stem, caption, img in shots:
        groups.setdefault(stem.split("-")[0], []).append((stem, caption, img))
    return groups


def main():
    out_dir, out_path = sys.argv[1], sys.argv[2]
    groups = group_by_candidate(read_manifest(out_dir))
    names = list(groups)
    cols = max(len(g) for g in groups.values())

    first = next(iter(groups.values()))[0][2]
    scr_w = first.width * SCALE
    scr_h = first.height * SCALE
    sheet_w = 2 * MARGIN + cols * scr_w + (cols - 1) * GAP

    row_h = CAPTION_H + scr_h + GAP
    strip_top = MARGIN + HEAD_H + len(names) * row_h + SECTION_H
    strip_h = CAPTION_H + first.height * 2 + STRIP_GAP
    sheet_h = strip_top + strip_h + MARGIN

    sheet = Image.new("RGB", (sheet_w, sheet_h), BG)
    draw = ImageDraw.Draw(sheet)

    y = MARGIN
    draw.text((MARGIN, y), "Range mark proof, meter segments 8 to 12", font=FONT_HEAD, fill=LIT)
    draw.text(
        (MARGIN, y + 24),
        "A0 is the meter as it is. A1 is a 1 px bracket left of the box. A2 is 2 px side walls over the "
        "range. Screens are 128 x 64 px at 4x.",
        font=FONT_SMALL,
        fill=DIM,
    )
    y += HEAD_H

    for name in names:
        for col, (stem, caption, img) in enumerate(groups[name]):
            x0 = MARGIN + col * (scr_w + GAP)
            draw.text((x0, y), caption, font=FONT, fill=TEXT)
            sheet.paste(tinted(img, SCALE), (x0, y + CAPTION_H))
            draw.rectangle([x0 - 1, y + CAPTION_H - 1, x0 + scr_w, y + CAPTION_H + scr_h], outline=RULE)
        y += row_h

    draw.text((MARGIN, y), "Screen 3 of each candidate at 1x and 2x", font=FONT, fill=TEXT)
    y += SECTION_H
    x = MARGIN
    for name in names:
        shot = next(s for s in groups[name] if s[0].endswith("-3"))
        img = shot[2]
        sheet.paste(tinted(img, 1), (x, y + CAPTION_H))
        sheet.paste(tinted(img, 2), (x + img.width + STRIP_GAP, y + CAPTION_H))
        draw.text((x, y), f"{name} 1x", font=FONT_SMALL, fill=LIT)
        draw.text((x + img.width + STRIP_GAP, y), f"{name} 2x", font=FONT_SMALL, fill=LIT)
        x += img.width * 3 + STRIP_GAP + GAP * 2

    sheet.save(out_path)
    print(f"wrote {out_path} {sheet.width} x {sheet.height}")


if __name__ == "__main__":
    main()
