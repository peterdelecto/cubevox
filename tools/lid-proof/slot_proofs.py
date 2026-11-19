#!/usr/bin/env python3
"""Proof sheet of six slot-grouping graphics for the cubevox lid (top view)."""
import json, math, os
from PIL import Image, ImageDraw, ImageFont, ImageChops

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT = os.path.join(ROOT, "build", "lid-proofs")
os.makedirs(OUT, exist_ok=True)

PX = 6            # final px per mm
SS = 4            # supersampling
K = PX * SS       # drawn px per mm
MARGIN = 2.0      # mm of page around the lid
LID_X0, LID_X1, LID_Y0, LID_Y1 = -3.5, 188.5, 3.5, -148.5
W_MM = LID_X1 - LID_X0 + 2 * MARGIN
H_MM = LID_Y0 - LID_Y1 + 2 * MARGIN

PAGE = (0xe9, 0xe9, 0xe9)
LID = (0x2a, 0x2a, 0x2d)
INLAY = (0xd9, 0xd1, 0xc3)
SILVER = (0xb9, 0xb9, 0xb9)
KNOB = (0x7d, 0x7d, 0x80)
KNOB_RIM = (0x69, 0x69, 0x6c)
KNOB_PTR = (0xa8, 0xa8, 0xab)

COLS = [8.5 + 24 * i for i in range(8)]
Y_TOG, Y_UP, Y_LO = -84.8, -108.4, -134.3
Y_NUM = -73.5
FIELD = (-0.5, 185.5, 0.5, -145.5)  # x0, x1, ytop, ybottom
CLEAR = 1.2


def P(x, y):
    """lid mm -> supersampled px"""
    return ((x - LID_X0 + MARGIN) * K, (LID_Y0 - y + MARGIN) * K)


def bbox(x0, y0, x1, y1):
    a, b = P(x0, y0)
    c, d = P(x1, y1)
    return [min(a, c), min(b, d), max(a, c), max(b, d)]


def circ(d, cx, cy, r, **kw):
    d.ellipse(bbox(cx - r, cy - r, cx + r, cy + r), **kw)


# ---------------- data ----------------
fonts = json.load(open(os.path.join(ROOT, "tools/font-editor/fonts/cubevox-fonts.json")))["fonts"]
FONT_NAME = [f["name"] for f in fonts if "16X24" in f["name"] and "Myrtle" in f["name"]][0]
font = [f for f in fonts if f["name"] == FONT_NAME][0]


def numeral_rects(n, bottom=False, h_mm=4.0):
    """ink-trimmed filled pixel rects (mm, lid coords) and ink box for digit n."""
    rows = font["glyphs"][str(ord(str(n)))]
    pts = [(c, r) for r, row in enumerate(rows) for c, ch in enumerate(row) if ch == "#"]
    c0 = min(p[0] for p in pts); c1 = max(p[0] for p in pts) + 1
    r0 = min(p[1] for p in pts); r1 = max(p[1] for p in pts) + 1
    u = h_mm / (r1 - r0) if bottom else 0.4
    w, h = (c1 - c0) * u, (r1 - r0) * u
    x0 = COLS[n - 1] - w / 2
    ytop = (-143.0 if bottom is True else bottom) if bottom else Y_NUM + h / 2
    rects = [(x0 + (c - c0) * u, ytop - (r - r0) * u, x0 + (c - c0 + 1) * u, ytop - (r - r0 + 1) * u)
             for c, r in pts]
    box = (x0, ytop, x0 + w, ytop - h)  # x0, ytop, x1, ybot
    return rects, box


# ---------------- drawing ----------------
def new_panel():
    img = Image.new("RGB", (int(W_MM * K), int(H_MM * K)), PAGE)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle(bbox(LID_X0, LID_Y0, LID_X1, LID_Y1), radius=5.5 * K, fill=LID)
    return img


def mask_blank(img):
    return Image.new("L", img.size, 0)


def merge(mask, other):
    return ImageChops.lighter(mask, other)


def stadium_mask(img, col, ytop, ybot, r, square_bottom=False):
    m = mask_blank(img)
    d = ImageDraw.Draw(m)
    circ(d, col, ytop - r, r, fill=255)
    if square_bottom:
        d.rectangle(bbox(col - r, ytop - r, col + r, ybot), fill=255)
    else:
        circ(d, col, ybot + r, r, fill=255)
        d.rectangle(bbox(col - r, ytop - r, col + r, ybot + r), fill=255)
    return m


def annulus(img, cx, cy, rin, rout):
    m = mask_blank(img)
    d = ImageDraw.Draw(m)
    circ(d, cx, cy, rout, fill=255)
    circ(d, cx, cy, rin, fill=0)
    return m


def rect_mask(img, x0, y0, x1, y1):
    m = mask_blank(img)
    ImageDraw.Draw(m).rectangle(bbox(x0, y0, x1, y1), fill=255)
    return m


def draw_numerals(mask, val=255, nums=range(1, 9), bottom=False):
    d = ImageDraw.Draw(mask)
    for n in nums:
        for r in numeral_rects(n, bottom)[0]:
            d.rectangle(bbox(*r), fill=val)


def draw_toggle(d, cx, cy):
    circ(d, cx, cy, 3.15, fill=(0x12, 0x12, 0x14), outline=SILVER, width=int(0.5 * K))
    circ(d, cx, cy + 2.0, 1.25, fill=SILVER)


def draw_knob(d, cx, cy):
    circ(d, cx, cy, 7.5, fill=KNOB, outline=KNOB_RIM, width=SS)
    d.line([P(cx, cy + 1.5), P(cx, cy + 6.2)], fill=KNOB_PTR, width=int(1.0 * K))


def draw_hardware(img):
    d = ImageDraw.Draw(img)
    # holes and OLED first
    for col in COLS:
        circ(d, col, Y_TOG, 3.15, fill=(0x12, 0x12, 0x14))
    d.rectangle(bbox(61.4, -29.8, 97.9, -54.6), fill=(0, 0, 0), outline=(0x70, 0x70, 0x70), width=SS)
    # toggles, knobs on top
    for col in COLS:
        draw_toggle(d, col, Y_TOG)
        draw_knob(d, col, Y_UP)
        draw_knob(d, col, Y_LO)
    draw_toggle(d, 8.5, -31.7)
    draw_knob(d, 176.4, -31.4)
    draw_knob(d, 117.8, -40.5)


def finish(img, mask, name):
    img.paste(Image.new("RGB", img.size, INLAY), (0, 0), mask)
    draw_hardware(img)
    out = img.resize((int(W_MM * PX), int(H_MM * PX)), Image.LANCZOS)
    out.save(os.path.join(OUT, name + ".png"))
    return out


# ---------------- panels ----------------
def disc(img, cx, cy, r):
    m = mask_blank(img)
    circ(ImageDraw.Draw(m), cx, cy, r, fill=255)
    return m


def solid_bands(img):
    m = mask_blank(img)
    for col in COLS:
        m = merge(m, stadium_mask(img, col, -66, FIELD[3], 9, square_bottom=True))
    for col in COLS:  # 1.0 mm bare lid round each hole edge
        for cy, r in ((Y_TOG, 3.15), (Y_UP, 4.4), (Y_LO, 4.4)):
            m = ImageChops.subtract(m, disc(img, col, cy, r + 1.0))
    return m


def panel_P0():
    img = new_panel()
    return finish(img, mask_blank(img), "P0")


def panel_A1():
    img = new_panel(); m = solid_bands(img)
    draw_numerals(m, 0)
    return finish(img, m, "A1")


def panel_A1g():
    img = new_panel(); m = mask_blank(img)
    for k in range(7):
        x = 20.5 + 24 * k
        m = merge(m, rect_mask(img, x - 0.6, -66, x + 0.6, FIELD[3]))
    draw_numerals(m)
    return finish(img, m, "A1g")


def panel_A2():
    img = new_panel(); m = mask_blank(img)
    draw_numerals(m)
    for col in COLS:
        outer = stadium_mask(img, col, -66, -144.5, 9.5)
        inner = stadium_mask(img, col, -66 - 1.2, -144.5 + 1.2, 8.3)
        m = merge(m, ImageChops.subtract(outer, inner))
    return finish(img, m, "A2")


def stem_segments(col):
    # between ring outer edges, overlapping each ring by 0.3 mm
    return [(col, Y_TOG - 5.4 + 0.3, col, Y_UP + 9.9 - 0.3),
            (col, Y_UP - 9.9 + 0.3, col, Y_LO + 9.9 - 0.3)]


def panel_A3():
    img = new_panel(); m = mask_blank(img)
    draw_numerals(m)
    for col in COLS:
        for s in stem_segments(col):
            m = merge(m, rect_mask(img, col - 0.7, s[1], col + 0.7, s[3]))
        for cy in (Y_UP, Y_LO):
            m = merge(m, annulus(img, col, cy, 8.7, 9.9))
        m = merge(m, annulus(img, col, Y_TOG, 4.4, 5.4))
    return finish(img, m, "A3")


def panel_R1():
    img = new_panel(); m = solid_bands(img)
    draw_numerals(m, 0)
    for col in COLS:
        m = ImageChops.subtract(m, annulus(img, col, Y_LO, 8.5, 10.5))
    return finish(img, m, "R1")


# ---------------- sheet ----------------
def load_font(size, bold=False):
    for path, idx in (("/System/Library/Fonts/Helvetica.ttc", 1 if bold else 0),
                      ("/System/Library/Fonts/Supplemental/Arial.ttf", 0)):
        try:
            return ImageFont.truetype(path, size, index=idx)
        except Exception:
            pass
    return ImageFont.load_default()


def numeral_stroke_mm():
    """widest-run-free estimate: modal horizontal ink run length (px) of all digits x scale."""
    from collections import Counter
    cnt = Counter(); scale = None
    for n in range(1, 9):
        rows = font["glyphs"][str(ord(str(n)))]
        ink = [r for r, row in enumerate(rows) if "#" in row]
        scale = 4.0 / (max(ink) - min(ink) + 1)
        for row in rows:
            for run in row.replace(".", " ").split():
                cnt[len(run)] += 1
    # vertical strokes show as short horizontal runs; take the most common run length
    return cnt.most_common(1)[0][0], scale


def mini(name):
    img = new_panel(); m = mask_blank(img)
    return img, m


def bottom_panel(name, marks=None):
    img = new_panel(); m = mask_blank(img)
    draw_numerals(m, bottom=True)
    if marks:
        m = marks(img, m)
    return finish(img, m, name)


def panel_M1():
    return bottom_panel("M1")


def panel_M2():
    def f(img, m):
        for k in range(7):
            x = 20.5 + 24 * k
            m = merge(m, rect_mask(img, x - 0.5, -76, x + 0.5, FIELD[3]))
        return m
    return bottom_panel("M2", f)


def panel_M3():
    def f(img, m):
        for k in range(7):
            x = 20.5 + 24 * k
            m = merge(m, rect_mask(img, x - 0.5, -78, x + 0.5, -92))
        return m
    return bottom_panel("M3", f)


def panel_M4():
    def f(img, m):
        for col in COLS:
            for y0, y1 in ((-88.95, -100.4), (-116.4, -126.3)):
                m = merge(m, rect_mask(img, col - 0.5, y0, col + 0.5, y1))
        return m
    return bottom_panel("M4", f)


def panel_M5():
    def f(img, m):
        for col in COLS:
            m = merge(m, rect_mask(img, col - 8, -76 + 0.5, col + 8, -76 - 0.5))
        return m
    return bottom_panel("M5", f)


def stem_panel(name, ytop, w=1.0, extra=(), third=False):
    img = new_panel(); m = mask_blank(img)
    draw_numerals(m, bottom=ytop)
    pieces = [(-88.95, -100.4), (-116.4, -126.3)] + list(extra)
    if third:
        pieces.append((-75.2, -80.65))
    for col in COLS:
        for y0, y1 in pieces:
            m = merge(m, rect_mask(img, col - w / 2, y0, col + w / 2, y1))
    return finish(img, m, name)


def inlay_rects(num_h, num_bottom, stem_w=1.6, stem_pieces=((-88.95, -100.4), (-116.4, -126.3))):
    """stems + numerals as [x0, y0, x1, y1] lid-mm rects (y0 < y1); numeral rows merged horizontally."""
    rects = []
    for col in COLS:
        for y0, y1 in stem_pieces:
            rects.append([col - stem_w / 2, min(y0, y1), col + stem_w / 2, max(y0, y1)])
    for n in range(1, 9):
        rows = font["glyphs"][str(ord(str(n)))]
        ink = [r for r, row in enumerate(rows) if "#" in row]
        cols_ = [c for row in rows for c, ch in enumerate(row) if ch == "#"]
        r0, r1, c0, c1 = min(ink), max(ink) + 1, min(cols_), max(cols_) + 1
        u = num_h / (r1 - r0)
        x0 = COLS[n - 1] - (c1 - c0) * u / 2
        for r in ink:
            c = 0
            row = rows[r]
            while c < len(row):
                if row[c] != "#":
                    c += 1
                    continue
                e = c
                while e < len(row) and row[e] == "#":
                    e += 1
                yt = num_bottom + num_h - (r - r0) * u
                rects.append([x0 + (c - c0) * u, yt - u, x0 + (e - c0) * u, yt])
                c = e
    return [[round(v, 4) for v in r] for r in rects]


def write_inlay(name, rects):
    body = "\n".join('<rect x="%.4f" y="%.4f" width="%.4f" height="%.4f" fill="#000000" stroke="none"/>'
                     % (r[0] + 3.5, 3.5 - r[3], r[2] - r[0], r[3] - r[1]) for r in rects)
    svg = '<svg xmlns="http://www.w3.org/2000/svg" width="192mm" height="152mm" viewBox="0 0 192 152">\n%s\n</svg>\n' % body
    open(os.path.join(OUT, name + "-inlay.svg"), "w").write(svg)
    json.dump({"units": "mm", "coords": "lid", "rects": rects}, open(os.path.join(OUT, name + "-inlay.json"), "w"))
    # round trip: parse the SVG back to lid coords and compare
    import re
    back = [[float(x) - 3.5, 3.5 - float(y) - float(h), float(x) - 3.5 + float(w), 3.5 - float(y)]
            for x, y, w, h in re.findall(r'x="([-\d.]+)" y="([-\d.]+)" width="([-\d.]+)" height="([-\d.]+)"', svg)]
    assert len(back) == len(rects) and all(abs(a - b) < 2e-4 for r, q in zip(rects, back) for a, b in zip(r, q)), name
    thin = min(min(r[2] - r[0], r[3] - r[1]) for r in rects)
    print(name, "rects", len(rects), "thinnest mm", round(thin, 4))


def rect_panel(name, rects):
    img = new_panel(); m = mask_blank(img)
    for r in rects:
        m = merge(m, rect_mask(img, r[0], r[3], r[2], r[1]))
    return finish(img, m, name)


def glyph_polygons(n, num_h, num_bottom):
    """boundary loops of digit n's ink: returns (pieces, corner_contacts, pixel_set, mapper).
    Loops keep ink on the left; diagonal contacts split into separate loops."""
    rows = font["glyphs"][str(ord(str(n)))]
    px = {(c, r) for r, row in enumerate(rows) for c, ch in enumerate(row) if ch == "#"}
    r0 = min(r for c, r in px); r1 = max(r for c, r in px) + 1
    c0 = min(c for c, r in px); c1 = max(c for c, r in px) + 1
    u = num_h / (r1 - r0)
    gx0 = COLS[n - 1] - (c1 - c0) * u / 2
    ytop = num_bottom + num_h

    def mp(v):  # grid vertex (c, y') -> lid mm; y' = -row
        return (round(gx0 + (v[0] - c0) * u, 4), round(ytop + (v[1] + r0) * u, 4))

    edges = set()
    for c, r in px:
        for e in (((c, -r - 1), (c + 1, -r - 1)), ((c + 1, -r - 1), (c + 1, -r)),
                  ((c + 1, -r), (c, -r)), ((c, -r), (c, -r - 1))):
            rev = (e[1], e[0])
            if rev in edges:
                edges.remove(rev)
            else:
                edges.add(e)
    out = {}
    for a, b in edges:
        out.setdefault(a, []).append(b)
    contacts = 0
    for v, lst in out.items():
        if len(lst) == 2:
            contacts += 1
    loops = []
    used = set()
    for a0 in sorted(edges):
        if a0 in used:
            continue
        loop = [a0[0]]
        a, b = a0
        while True:
            used.add((a, b))
            if b == a0[0] and len(loop) > 1 and (b, None) is not None:
                pass
            d = (b[0] - a[0], b[1] - a[1])
            cand = [q for q in out[b] if (b, q) not in used or (b, q) == a0]
            if not cand:
                break
            left = (-d[1], d[0])
            pick = None
            for q in cand:
                if (q[0] - b[0], q[1] - b[1]) == left:
                    pick = q
            if pick is None:
                pick = cand[0]
            if (b, pick) == a0:
                break
            loop.append(b)
            a, b = b, pick
        loop.append(b) if False else None
        loops.append(loop)
    # merge collinear vertices
    clean = []
    for lp in loops:
        k = len(lp)
        keep = []
        for i in range(k):
            p0, p1, p2 = lp[i - 1], lp[i], lp[(i + 1) % k]
            if (p1[0] - p0[0], p1[1] - p0[1]) != (p2[0] - p1[0], p2[1] - p1[1]) and \
               not ((p1[0] - p0[0]) * (p2[1] - p1[1]) - (p1[1] - p0[1]) * (p2[0] - p1[0]) == 0):
                keep.append(p1)
            elif (p1[0] - p0[0]) * (p2[1] - p1[1]) - (p1[1] - p0[1]) * (p2[0] - p1[0]) != 0:
                keep.append(p1)
        clean.append(keep)
    return clean, contacts, px, mp, (u, gx0, ytop, r0, c0)


def signed_area(lp):
    return sum(lp[i][0] * lp[(i + 1) % len(lp)][1] - lp[(i + 1) % len(lp)][0] * lp[i][1] for i in range(len(lp))) / 2


def pip(x, y, poly):
    inside = False
    k = len(poly)
    for i in range(k):
        (x1, y1), (x2, y2) = poly[i], poly[(i + 1) % k]
        if (y1 > y) != (y2 > y) and x < x1 + (y - y1) * (x2 - x1) / (y2 - y1):
            inside = not inside
    return inside


def write_inlay_polys(name, num_h, num_bottom, stem_w=1.6, stem_pieces=((-88.95, -100.4), (-116.4, -126.3))):
    stems = [r for r in inlay_rects(num_h, num_bottom, stem_w, stem_pieces)[:16]]
    glyphs = []; verts = {}; corner = 0; npieces = 0; nholes = 0; minedge = 1e9
    for n in range(1, 9):
        loops, contacts, px, mp, (u, gx0, ytop, r0, c0) = glyph_polygons(n, num_h, num_bottom)
        corner += contacts
        ml = [[mp(v) for v in lp] for lp in loops]
        outers = [lp for lp in ml if signed_area(lp) > 0]
        holes = [lp for lp in ml if signed_area(lp) < 0]
        for lp in ml:
            for i in range(len(lp)):
                a, b = lp[i], lp[(i + 1) % len(lp)]
                assert a[0] == b[0] or a[1] == b[1], "non axis-aligned edge"
                minedge = min(minedge, abs(a[0] - b[0]) + abs(a[1] - b[1]))
        for o in outers:
            hs = [h for h in holes if pip(h[0][0] + 1e-6, h[0][1] + 1e-6, o) or pip((h[0][0] + h[1][0]) / 2 + 1e-6, (h[0][1] + h[1][1]) / 2 + 1e-6, o)]
            glyphs.append({"slot": n, "outer": [list(v) for v in o], "holes": [[list(v) for v in h] for h in hs]})
        npieces += len(outers); nholes += len(holes)
        verts[n] = sum(len(lp) for lp in ml)
        # raster check: evenodd over all loops vs pixel rects at 0.02 mm
        xs = [v[0] for lp in ml for v in lp]; ys = [v[1] for lp in ml for v in lp]
        step = 0.02
        x = min(xs) - 0.1
        while x < max(xs) + 0.1:
            y = min(ys) - 0.1
            while y < max(ys) + 0.1:
                cx, cy = x + step / 2, y + step / 2
                inside = sum(pip(cx, cy, lp) for lp in ml) % 2 == 1
                c = math.floor((cx - gx0) / u) + c0
                r = math.floor((ytop - cy) / u) + r0
                assert inside == ((c, r) in px), ("raster mismatch", n, cx, cy)
                y += step
            x += step
    json.dump({"units": "mm", "coords": "lid", "stems": stems, "glyphs": glyphs},
              open(os.path.join(OUT, name + "-inlay.json"), "w"))
    parts = ['<rect x="%.4f" y="%.4f" width="%.4f" height="%.4f" fill="#000000" stroke="none"/>'
             % (r[0] + 3.5, 3.5 - r[3], r[2] - r[0], r[3] - r[1]) for r in stems]
    for g in glyphs:
        d = ""
        for lp in [g["outer"]] + g["holes"]:
            d += "M" + " L".join("%.4f %.4f" % (v[0] + 3.5, 3.5 - v[1]) for v in lp) + " Z "
        parts.append('<path d="%s" fill="#000000" fill-rule="evenodd" stroke="none"/>' % d.strip())
    open(os.path.join(OUT, name + "-inlay.svg"), "w").write(
        '<svg xmlns="http://www.w3.org/2000/svg" width="192mm" height="152mm" viewBox="0 0 192 152">\n%s\n</svg>\n' % "\n".join(parts))
    print(name, "stems", len(stems), "glyph entries", len(glyphs), "holes", nholes, "vertices/digit", verts,
          "total", sum(verts.values()), "corner contacts", corner, "min edge mm", round(minedge, 4))


def write_sheet(panels, fname, cols=3):
    pw, ph = panels[0][2].size
    gap, head = 50, 100
    rows = (len(panels) + cols - 1) // cols
    sw = cols * pw + (cols + 1) * gap
    sh = rows * (ph + head) + (rows + 1) * gap
    sheet = Image.new("RGB", (sw, sh), PAGE)
    d = ImageDraw.Draw(sheet)
    fb, fn = load_font(40, True), load_font(28)
    for i, (name, cap, im) in enumerate(panels):
        cx, cy = i % cols, i // cols
        x = gap + cx * (pw + gap)
        y = gap + cy * (ph + head + gap)
        d.text((x, y), name, font=fb, fill=(0x20, 0x20, 0x20))
        d.text((x, y + 52), cap, font=fn, fill=(0x40, 0x40, 0x40))
        sheet.paste(im, (x, y + head))
    sheet.save(os.path.join(OUT, fname))


S7_STEMS = ((-89.125, -103.1), (-113.9, -129.1))  # run under the knobs, 1.0 mm short of each hole edge


def sheet7():
    global PX, K
    PX, K = 12, 12 * SS
    r7 = inlay_rects(5.2, -74.0, stem_pieces=S7_STEMS)
    p7 = rect_panel("S7", r7)
    write_sheet([("S7", "S5 with 5.2 mm numerals (0.65 mm strokes)", p7)], "slot-proofs-7.png", cols=1)
    write_inlay_polys("S7", 5.2, -74.0, stem_pieces=S7_STEMS)
    PX, K = 6, 6 * SS


def main():
    import sys
    if sys.argv[1:] == ["7"]:
        sheet7()
        return
    a1g = panel_A1g()
    write_sheet([
        ("P0", "blank lid, no slot marks", panel_P0()),
        ("A1", "solid column bands + numerals", panel_A1()),
        ("A1g", "gutter lines + numerals", a1g),
        ("A2", "capsule outlines + numerals", panel_A2()),
        ("A3", "stems + numerals", panel_A3()),
        ("R1", "bands + numerals + amount ring", panel_R1()),
    ], "slot-proofs-2.png")
    write_sheet([
        ("A1g", "sheet 2's gutter lines, for comparison", a1g),
        ("M1", "bottom numerals only", panel_M1()),
        ("M2", "hairline gutters + bottom numerals", panel_M2()),
        ("M3", "ticks between toggles + bottom numerals", panel_M3()),
        ("M4", "stems + bottom numerals", panel_M4()),
        ("M5", "cap dashes + bottom numerals", panel_M5()),
    ], "slot-proofs-3.png")
    write_sheet([
        ("S1", "stems + small numerals above the toggles", stem_panel("S1", -75.5)),
        ("S2", "numeral heads the stem", stem_panel("S2", -70.0, third=True)),
        ("S3", "S1 with the stem run out to the front", stem_panel("S3", -75.5, extra=[(-142.3, -145.5)])),
        ("S4", "S1 with heavier stems", stem_panel("S4", -75.5, w=1.6)),
    ], "slot-proofs-4.png", cols=2)
    global PX, K
    PX, K = 12, 12 * SS  # S5, S6 are drawn at twice the panel scale
    r5 = inlay_rects(4.0, -74.0)
    r6 = inlay_rects(6.4, -74.0)
    write_inlay("S5", r5); write_inlay("S6", r6)
    p5, p6 = rect_panel("S5", r5), rect_panel("S6", r6)
    write_sheet([("S5", "S4 with the numerals raised", p5)], "slot-proofs-5.png", cols=1)
    write_sheet([("S5", "S4 with the numerals raised", p5),
                 ("S6", "S5 with 6.4 mm numerals (0.8 mm strokes)", p6)], "slot-proofs-6.png", cols=2)
    sheet7()
    PX, K = 6, 6 * SS
    run, sc = numeral_stroke_mm()
    print("font:", FONT_NAME, "stroke px", run, "scale mm/px", sc, "stroke mm", run * sc)


if __name__ == "__main__":
    main()
