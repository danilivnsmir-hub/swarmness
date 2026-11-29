"""Builds the app icon (Source/Assets/icon.png, 1024 px, and icon_small.png, 256 px) from the skull bee
(Source/Assets/Art/bee_icon_source.png): a dark macOS-style squircle,
an amber glow, a honey hexagon and the bee. python3 tools/make_icon.py [out.png]"""
import sys, os, math
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
N = 1024; K = 4; M = N * K        # drawn at 4x, then downsampled

def squircle_mask(size, inset, n=5.0):
    y, x = np.mgrid[0:size, 0:size].astype(np.float32)
    c = (size - 1) / 2; r = c - inset
    d = (np.abs(x - c) / r) ** n + (np.abs(y - c) / r) ** n
    return Image.fromarray(((d <= 1.0) * 255).astype(np.uint8))

def hexagon(cx, cy, r, rot=math.pi / 6):
    return [(cx + r * math.cos(rot + k * math.pi / 3), cy + r * math.sin(rot + k * math.pi / 3)) for k in range(6)]

inset = 100 * K
mask = squircle_mask(M, inset)

# background: dark, warm, a little lighter at the top
y = np.linspace(0, 1, M)[:, None]
top, bot = np.array([0x22, 0x16, 0x0c]), np.array([0x07, 0x05, 0x04])
bg = (top * (1 - y)[..., None] + bot * y[..., None]).repeat(M, axis=1).astype(np.float32)
# amber glow behind the emblem
yy, xx = np.mgrid[0:M, 0:M].astype(np.float32)
c = M / 2
g = np.exp(-(((xx - c) ** 2 + (yy - c * 1.02) ** 2) / (2 * (0.27 * M) ** 2)))[..., None]
bg = bg + g * np.array([255, 130, 10]) * 0.38
img = Image.fromarray(np.clip(bg, 0, 255).astype(np.uint8), 'RGB').convert('RGBA')

# faint honeycomb
comb = Image.new('RGBA', (M, M), (0, 0, 0, 0))
dc = ImageDraw.Draw(comb)
r = 46 * K; w = math.sqrt(3) * r
for row in range(-1, int(M / (1.5 * r)) + 2):
    for col in range(-1, int(M / w) + 2):
        cx = col * w + (w / 2 if row % 2 else 0); cy = row * 1.5 * r
        dc.line(hexagon(cx, cy, r, math.pi / 6 + math.pi / 2) + [hexagon(cx, cy, r, math.pi / 6 + math.pi / 2)[0]],
                fill=(255, 170, 60, 16), width=2 * K)
img = Image.alpha_composite(img, comb)

# the hexagon ring (the UI's motif), honey, with a glow
ring = Image.new('RGBA', (M, M), (0, 0, 0, 0))
dr = ImageDraw.Draw(ring)
pts = hexagon(c, c * 1.02, 0.355 * M, math.pi / 6 + math.pi / 2)
dr.line(pts + [pts[0]], fill=(255, 176, 40, 255), width=12 * K, joint='curve')
glow = ring.filter(ImageFilter.GaussianBlur(18 * K))
img = Image.alpha_composite(img, glow)
img = Image.alpha_composite(img, glow)
img = Image.alpha_composite(img, ring)

# the emblem, centred on its weight, a soft shadow under it
em = Image.open(os.path.join(ROOT, 'Source/Assets/Art/bee_icon_source.png')).convert('RGBA')
em = em.crop(em.getbbox())
h = int(0.66 * M); em = em.resize((int(em.width * h / em.height), h), Image.LANCZOS)
a = np.asarray(em)[..., 3].astype(np.float32)
cyx = np.array(np.nonzero(a > 40)).mean(axis=1)
ox, oy = int(c - cyx[1]), int(c * 1.05 - cyx[0])
layer = Image.new('RGBA', (M, M), (0, 0, 0, 0)); layer.paste(em, (ox, oy), em)
shadow = Image.new('RGBA', (M, M), (0, 0, 0, 0))
shadow.putalpha(layer.getchannel('A').point(lambda v: int(v * 0.8)))
shadow = shadow.filter(ImageFilter.GaussianBlur(10 * K))
img = Image.alpha_composite(img, shadow)
img = Image.alpha_composite(img, layer)

# inner rim light at the top edge of the squircle
rim = Image.new('RGBA', (M, M), (255, 200, 120, 0))
edge = mask.filter(ImageFilter.GaussianBlur(3 * K))
inner = squircle_mask(M, inset + 5 * K).filter(ImageFilter.GaussianBlur(3 * K))
band = np.clip(np.asarray(edge, np.float32) - np.asarray(inner, np.float32), 0, 255)
band *= np.clip(1.2 - np.linspace(0, 1.6, M)[:, None], 0, 1)
rim.putalpha(Image.fromarray((band * 0.35).astype(np.uint8)))
img = Image.alpha_composite(img, rim)

# cut to the squircle, drop shadow outside it
img.putalpha(mask)
out = Image.new('RGBA', (M, M), (0, 0, 0, 0))
sh = Image.new('RGBA', (M, M), (0, 0, 0, 0)); sh.putalpha(mask.point(lambda v: int(v * 0.45)))
sh = sh.filter(ImageFilter.GaussianBlur(14 * K)); sh = sh.transform(sh.size, Image.AFFINE, (1, 0, 0, 0, 1, -10 * K))
out = Image.alpha_composite(out, sh)
out = Image.alpha_composite(out, img)
out = out.resize((N, N), Image.LANCZOS)
dst = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'Source/Assets/icon.png')
out.save(dst)
print('wrote', dst)
if len(sys.argv) <= 1:   # the small sizes of the .icns / .ico
    small = os.path.join(ROOT, 'Source/Assets/icon_small.png')
    out.resize((256, 256), Image.LANCZOS).save(small)
    print('wrote', small)
