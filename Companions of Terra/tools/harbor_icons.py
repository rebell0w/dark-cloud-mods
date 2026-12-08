"""The Harbor Cat's three Atla icons, painted into Queens' free cells of the Atla portrait sheet (obperson,
cells 13-15; the original game uses 0-12): the cat's face (cut from a front render of the model), its basket
and a sardine tin.

usage: python harbor_icons.py <game data> <mod folder> <front render png (from look.py)>"""
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

DATA, MOD, FRONT = sys.argv[1:4]
SHEETS = ['textures/commenu/a3_img-5b095f325d08cb68_1.png', 'textures/commenu/a_eng/a3_img-c37e7affdc02e91b_1.png']


def cell(n):
    return (n % 7) * 36, (n // 7) * 36


def medallion(sheet, n, art):
    """Puts art (36x36 RGBA) inside the round frame the sheet's portraits use (taken from cell 0)."""
    x0, y0 = cell(0)
    fa = np.array(sheet.crop((x0, y0, x0 + 36, y0 + 36)))
    alpha = fa[..., 3] > 0
    yy, xx = np.mgrid[0:36, 0:36]
    cy, cx = np.argwhere(alpha).mean(axis=0)
    r = np.sqrt((yy - cy) ** 2 + (xx - cx) ** 2)
    inner = alpha & (r < r[alpha].max() - 2.6)
    out = fa.copy()
    a = np.array(art.convert('RGBA'))
    out[inner] = a[inner]
    out[inner, 3] = 255
    x, y = cell(n)
    sheet.paste(Image.fromarray(out, 'RGBA'), (x, y))


def cat_art():
    """The head from the front render: the box around the green eyes, on a harbor blue."""
    im = Image.open(FRONT).convert('RGBA')
    a = np.array(im).astype(int)
    eyes = (a[..., 1] > 150) & (a[..., 0] < 190) & (a[..., 2] < 120) & (a[..., 1] - a[..., 0] > 20)
    ys, xs = np.nonzero(eyes)
    cx, cy = xs.mean(), ys.mean()
    span = max(xs.max() - xs.min(), 10) * 2.6
    box = (int(cx - span / 2), int(cy - span * 0.42), int(cx + span / 2), int(cy + span * 0.58))
    head = im.crop(box)
    bg = np.array(head).astype(int)
    sky = (np.abs(bg[..., 0] - bg[..., 1]) < 14) & (bg[..., 1] > 140) & (bg[..., 1] < 175) & (bg[..., 2] < 170) & (bg[..., 2] > 140)
    bg[sky] = (126, 168, 196, 255)  # the render's backdrop becomes a harbor sky
    return Image.fromarray(bg.astype(np.uint8), 'RGBA').resize((36, 36), Image.LANCZOS)


def basket_art():
    im = Image.new('RGBA', (144, 144), (126, 168, 196, 255))
    d = ImageDraw.Draw(im)
    d.ellipse([16, 70, 128, 128], fill=(118, 78, 38, 255))
    d.rectangle([16, 60, 128, 100], fill=(150, 104, 52, 255))
    d.ellipse([16, 40, 128, 80], fill=(96, 62, 30, 255))
    d.ellipse([26, 46, 118, 74], fill=(196, 64, 56, 255))  # its red cushion
    for k in range(6):  # wicker bands
        y = 64 + k * 8
        d.line([18, y, 126, y], fill=(186, 140, 80, 255), width=3)
    for k in range(9):
        x = 22 + k * 12
        d.line([x, 62, x, 112], fill=(104, 68, 32, 255), width=2)
    return im.filter(ImageFilter.GaussianBlur(0.8)).resize((36, 36), Image.LANCZOS)


def tin_art():
    im = Image.new('RGBA', (144, 144), (126, 168, 196, 255))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([18, 38, 126, 110], radius=22, fill=(150, 156, 168, 255), outline=(70, 74, 86, 255), width=5)
    d.rounded_rectangle([28, 48, 116, 100], radius=16, fill=(206, 58, 48, 255))  # the label
    for k, y in enumerate((60, 74, 88)):  # three sardines
        d.ellipse([36 + 4 * k, y - 6, 100 + 4 * k, y + 6], fill=(196, 206, 220, 255), outline=(90, 100, 120, 255), width=2)
        d.polygon([(100 + 4 * k, y), (112 + 4 * k, y - 7), (112 + 4 * k, y + 7)], fill=(150, 160, 176, 255))
        d.ellipse([42 + 4 * k, y - 2, 46 + 4 * k, y + 2], fill=(20, 20, 30, 255))
    d.ellipse([100, 22, 128, 46], outline=(110, 114, 126, 255), width=5)  # the key ring
    return im.filter(ImageFilter.GaussianBlur(0.8)).resize((36, 36), Image.LANCZOS)


arts = {13: cat_art(), 14: basket_art(), 15: tin_art()}
for rel in SHEETS:
    sheet = Image.open(os.path.join(DATA, rel)).convert('RGBA')
    for n, art in arts.items():
        medallion(sheet, n, art)
    dest = os.path.join(MOD, 'data', rel)
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    sheet.save(dest)
    print('icons', dest)
