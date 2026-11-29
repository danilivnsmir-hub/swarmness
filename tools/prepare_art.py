#!/usr/bin/env python3
"""Prepares the night skin's artwork from the assets folder into Source/Assets/Art.
usage: python3 tools/prepare_art.py [assets_dir]   (needs Pillow)"""
import os, sys
from PIL import Image, ImageEnhance

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
SRC = sys.argv[1] if len(sys.argv) > 1 else sys.exit('usage: prepare_art.py <folder with the source art>')
DST = os.path.join(ROOT, 'Source/Assets/Art')
os.makedirs(DST, exist_ok=True)

def trimmed(name):
    im = Image.open(os.path.join(SRC, name)).convert('RGBA')
    return im.crop(im.getbbox())

def fit_width(im, w):
    return im.resize((w, round(im.height * w / im.width)), Image.LANCZOS)

fit_width(trimmed('logo_new.png'), 660).save(os.path.join(DST, 'logo.png'), optimize=True)
trimmed('logo_bee_only.png').save(os.path.join(DST, 'bee_icon_source.png'), optimize=True)

# the comb corner: darker and calmer, it lies under the controls
corner = fit_width(Image.open(os.path.join(SRC, 'corner_comb.png')).convert('RGBA'), 720)
alpha = corner.getchannel('A')
rgb = ImageEnhance.Color(ImageEnhance.Brightness(corner.convert('RGB')).enhance(0.60)).enhance(0.75)
rgb.putalpha(alpha)
rgb.save(os.path.join(DST, 'corner.png'), optimize=True)

# the 2 x 2 sheet of channel covers (thin black gaps between them)
sheet = Image.open(os.path.join(SRC, 'channel_covers_sheet.png')).convert('RGB')
w, h = sheet.width // 2, sheet.height // 2
for i, name in enumerate(['clean', 'crunch', 'lead', 'nam']):
    x, y = (i % 2) * w, (i // 2) * h
    sheet.crop((x + 4, y + 4, x + w - 4, y + h - 4)).save(os.path.join(DST, 'cover_%s.png' % name), optimize=True)
# the mascot's animation boards (3 x 2 panels on near-black, framed in bone): each panel cut off its background,
# an ink outline kept round the bee, all frames of a board cropped to one box so they stay registered
def cut_board(board, prefix, height=168):
    import numpy as np
    from scipy import ndimage
    img = np.asarray(Image.open(os.path.join(SRC, board)).convert('RGB')).astype(np.float32) / 255.0
    lum = img @ np.array([0.299, 0.587, 0.114], np.float32)
    bright_c = np.where(lum.mean(axis=0) > 0.55)[0]
    bright_r = np.where(lum.mean(axis=1) > 0.55)[0]
    def gaps(idx, size):
        # the panels lie between runs of bright (frame) pixels
        runs, start = [], idx[0]
        for a, b in zip(idx, idx[1:]):
            if b != a + 1:
                runs.append((start, a)); start = b
        runs.append((start, idx[-1]))
        return [(runs[i][1] + 1, runs[i + 1][0]) for i in range(len(runs) - 1)]
    cols, rows = gaps(bright_c, img.shape[1]), gaps(bright_r, img.shape[0])
    cells = []
    for (y0, y1) in rows:
        for (x0, x1) in cols:
            c = img[y0 + 6:y1 - 6, x0 + 6:x1 - 6]
            l = lum[y0 + 6:y1 - 6, x0 + 6:x1 - 6]
            dark = (l > 0.016) & (l < 0.058)   # the panel's warm near-black; the ink itself is darker (kept)
            lab, _ = ndimage.label(dark)
            border = set(np.unique(np.concatenate([lab[0], lab[-1], lab[:, 0], lab[:, -1]]))) - {0}
            bg = np.isin(lab, list(border))
            bee = ~bg
            bee = ndimage.binary_opening (bee, iterations=1)
            lab2, n = ndimage.label(bee)
            if n > 0:   # drop specks: keep pieces bigger than 0.4 % of the largest
                sizes = ndimage.sum(bee, lab2, range(1, n + 1))
                keep = [i + 1 for i, v in enumerate(sizes) if v > 0.004 * sizes.max()]
                bee = np.isin(lab2, keep)
            ring = ndimage.binary_dilation(bee, iterations=1) & ~bee
            rgb = np.where(ring[..., None], 0.02, c)
            alpha = ndimage.gaussian_filter((bee | ring).astype(np.float32), 0.7)
            cells.append(np.dstack([rgb, np.clip(alpha * 1.4, 0, 1)]))
    h = min(cell.shape[0] for cell in cells); w = min(cell.shape[1] for cell in cells)
    cells = [cell[:h, :w] for cell in cells]
    ys, xs = np.nonzero(np.max([cell[..., 3] > 0.05 for cell in cells], axis=0))
    box = (xs.min(), ys.min(), xs.max() + 1, ys.max() + 1)
    for i, cell in enumerate(cells):
        im = Image.fromarray((cell * 255).astype(np.uint8), 'RGBA').crop(box)
        im = im.resize((round(im.width * height / im.height), height), Image.LANCZOS)
        im.save(os.path.join(DST, '%s_%d.png' % (prefix, i)), optimize=True)

cut_board('mascot_board_fly.png', 'mascot_fly')
cut_board('mascot_board_yawn.png', 'mascot_yawn')
cut_board('mascot_board_startle.png', 'mascot_startle')

print('art written to', DST)
