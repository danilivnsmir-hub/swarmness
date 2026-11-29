"""Build the Swarmness heading font from two drawn specimen sheets (black glyphs on white, a grid).
usage: build_font.py sheet1 sheet2 out.otf preview.png [heavy]   heavy: strokes thickened before tracing
Rows are found from the ink's horizontal profile, glyphs inside a row by clustering its blobs into the expected
number of columns. Each glyph is traced with potrace (cubic curves) and put into a CFF font."""
import os, re, subprocess, sys, tempfile
import numpy as np
from PIL import Image
from scipy import ndimage
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.t2CharStringPen import T2CharStringPen
from fontTools.pens.transformPen import TransformPen
from fontTools.svgLib.path import parse_path

SHEETS = [
    ["ABCDEF", "GHIJKL", "MNOPQR"],
    ["STUVWX", "YZ0123", "456789", "+-/>.!"],
]
NAMES = {"0": "zero", "1": "one", "2": "two", "3": "three", "4": "four", "5": "five", "6": "six", "7": "seven",
         "8": "eight", "9": "nine", "+": "plus", "-": "hyphen", "/": "slash", ">": "greater", ".": "period", "!": "exclam"}
UPM, CAP, SB, UP = 1000, 700, 34, 3          # units per em, cap height, side bearing, upscale before tracing
HEAVY = 6                                    # Heavy: grow every stroke by this many upscaled pixels each side


def ink(path):
    a = np.asarray(Image.open(path).convert("L")).astype(np.float32) / 255.0
    return a < 0.5


def bands(profile, min_gap=8):
    on = profile > 0
    out, start, gap = [], None, 0
    for i, v in enumerate(on):
        if v:
            if start is None:
                start = i
            gap = 0
        elif start is not None:
            gap += 1
            if gap >= min_gap:
                out.append((start, i - gap + 1)); start, gap = None, 0
    if start is not None:
        out.append((start, len(on)))
    return out


def split_row(m, n):
    """Cut a row into n glyph masks: blobs grouped by x into n clusters (1-d k-means from even seeds)."""
    lab, k = ndimage.label(m)
    if k == 0:
        return []
    objs = ndimage.find_objects(lab)
    cx = np.array([(o[1].start + o[1].stop) / 2 for o in objs])
    area = np.array(ndimage.sum(m, lab, range(1, k + 1)))
    big = area > 40
    xs = np.sort(cx[big])
    cent = np.linspace(xs[0], xs[-1], n)
    for _ in range(30):
        asg = np.argmin(np.abs(cx[:, None] - cent[None, :]), axis=1)
        for j in range(n):
            w = area[(asg == j) & big]
            if len(w):
                cent[j] = np.average(cx[(asg == j) & big], weights=w)
    asg = np.argmin(np.abs(cx[:, None] - cent[None, :]), axis=1)
    return [np.isin(lab, np.nonzero(asg == j)[0] + 1) for j in range(n)]


def mass_box(m):
    """The glyph's body: where 2%..98% of its ink lies, so thin spikes and drips don't set the metrics."""
    ys, xs = np.nonzero(m)
    return (np.percentile(xs, 2), np.percentile(xs, 98), np.percentile(ys, 3), np.percentile(ys, 97))


def trace(mask, grow=0):
    """potrace one glyph mask -> list of (svg path d, transform) in mask pixel space (y down)."""
    big = np.asarray(Image.fromarray((mask * 255).astype(np.uint8)).resize(
        (mask.shape[1] * UP, mask.shape[0] * UP), Image.BICUBIC)) > 127
    if grow:
        yy, xx = np.mgrid[-grow:grow + 1, -grow:grow + 1]
        big = ndimage.binary_dilation(np.pad(big, grow + 2), structure=(xx * xx + yy * yy) <= grow * grow)[grow + 2:-grow - 2, grow + 2:-grow - 2]
    with tempfile.TemporaryDirectory() as td:
        pbm = os.path.join(td, "g.pbm")
        Image.fromarray(np.where(big, 0, 255).astype(np.uint8)).convert("1").save(pbm)
        svg = subprocess.run(["potrace", pbm, "-b", "svg", "-o", "-", "-t", "6", "-a", "1.0", "-O", "0.6"],
                             capture_output=True, text=True, check=True).stdout
    tr = re.search(r'transform="translate\(([-\d.]+),([-\d.]+)\) scale\(([-\d.]+),([-\d.]+)\)"', svg)
    tx, ty, sx, sy = map(float, tr.groups())
    return re.findall(r'<path d="([^"]+)"', svg), (sx / UP, 0, 0, sy / UP, tx / UP, ty / UP)


def main():
    sheet_paths, out, preview = sys.argv[1:3], sys.argv[3], sys.argv[4]
    heavy = len(sys.argv) > 5 and sys.argv[5] == "heavy"
    grow = HEAVY if heavy else 0
    family = "Swarmness Sting Heavy" if heavy else "Swarmness Sting"
    ps = family.replace(" ", "") + "-Regular"
    glyphs = {}
    for path, rows in zip(sheet_paths, SHEETS):
        m = ink(path)
        rb = [b for b in bands(m.sum(axis=1), 14) if b[1] - b[0] > 30]
        assert len(rb) == len(rows), (path, rb)
        for (y0, y1), chars in zip(rb, rows):
            row = np.zeros_like(m); row[y0:y1] = m[y0:y1]
            masks = split_row(row, len(chars))
            boxes = [mass_box(g) for g in masks]
            letters = [b for b, c in zip(boxes, chars) if c.isalnum()]
            base = np.median([b[3] for b in letters]) if letters else np.median([b[3] for b in boxes])
            cap = np.median([b[3] - b[2] for b in letters]) if letters else None
            for c, g, b in zip(chars, masks, boxes):
                glyphs[c] = dict(mask=g, box=b, base=base, cap=cap)
    caps = [g["cap"] for g in glyphs.values() if g["cap"]]
    scale = CAP / float(np.median(caps))
    for c in "+->":   # operators sit on the middle of the capitals, not on the baseline
        g = glyphs[c]
        g["base"] = (g["box"][2] + g["box"][3]) / 2 + 0.42 * CAP / scale

    fb = FontBuilder(UPM, isTTF=False)
    order = [".notdef", "space"] + [NAMES.get(c, c) for c in glyphs]
    fb.setupGlyphOrder(order)
    cmap = {32: "space"}
    for c in glyphs:
        cmap[ord(c)] = NAMES.get(c, c)
        if c.isalpha():
            cmap[ord(c.lower())] = c          # lowercase types as the capitals
    fb.setupCharacterMap(cmap)
    charstrings, metrics = {}, {}
    pen = T2CharStringPen(500, None); charstrings[".notdef"] = pen.getCharString(); metrics[".notdef"] = (500, 0)
    pen = T2CharStringPen(260, None); charstrings["space"] = pen.getCharString(); metrics["space"] = (260, 0)
    for c, g in glyphs.items():
        x0, x1 = g["box"][0], g["box"][1]
        adv = int(round((x1 - x0 + 2 * grow / UP) * scale + 2 * SB))
        # pixel (x, y-down) -> font units: x from the body's left edge, y up from the row's baseline
        a, d = scale, -scale
        e, f = -(x0 - grow / UP) * scale + SB, g["base"] * scale
        pen = T2CharStringPen(adv, None)
        paths, (psx, _, _, psy, ptx, pty) = trace(g["mask"], grow)
        tp = TransformPen(pen, (a * psx, 0, 0, d * psy, a * ptx + e, d * pty + f))
        for dpath in paths:
            parse_path(dpath, tp)
        name = NAMES.get(c, c)
        charstrings[name] = pen.getCharString()
        metrics[name] = (adv, 0)
    fb.setupCFF(ps, {"FullName": family}, charstrings, {})
    fb.setupHorizontalMetrics({k: (v[0], 0) for k, v in metrics.items()})
    fb.setupHorizontalHeader(ascent=900, descent=-260)
    fb.setupNameTable({"familyName": family, "styleName": "Regular", "uniqueFontIdentifier": ps + " 1.0",
                      "fullName": family, "psName": ps, "version": "Version 1.000"})
    fb.setupOS2(sTypoAscender=900, sTypoDescender=-260, usWinAscent=1000, usWinDescent=320, sCapHeight=CAP)
    fb.setupPost()
    fb.save(out)
    # preview of the raw cut, for checking the grid split
    prev = np.ones((60 * 6, 60 * 8), np.uint8) * 255
    for i, (c, g) in enumerate(glyphs.items()):
        ys, xs = np.nonzero(g["mask"])
        crop = g["mask"][ys.min():ys.max() + 1, xs.min():xs.max() + 1]
        im = Image.fromarray(np.where(crop, 0, 255).astype(np.uint8)); im.thumbnail((56, 56))
        r, q = divmod(i, 8)
        prev[r * 60:r * 60 + im.size[1], q * 60:q * 60 + im.size[0]] = np.asarray(im)
    Image.fromarray(prev).save(preview)
    print("glyphs", len(glyphs), "scale %.3f" % scale)


main()
