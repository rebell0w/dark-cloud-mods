"""The Desert Fox's three Atla icons, painted into Muska Lacka's free cells of the Atla portrait sheet (obperson,
cells 13-15; the original game uses 0-11): the fox's face (cut from a front render of the model), its sandstone
den and a water gourd.

usage: python fox_icons.py <game data> <mod folder> <front render png (from look.py)>"""
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

DATA, MOD, FRONT = sys.argv[1:4]
SHEETS = ['textures/commenu/a4_img-401ef48f23ffc5b2_2.png', 'textures/commenu/a_eng/a4_img-6f38a57aa159781d_2.png']
SKY = (96, 140, 196, 255)  # a clear desert sky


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


def fox_art():
    """The head from the front render: the box around the amber eyes (ears included), on a desert sky."""
    im = Image.open(FRONT).convert('RGBA')
    a = np.array(im).astype(int)
    eyes = (a[..., 0] > 120) & (a[..., 2] < 60) & (a[..., 0] - a[..., 1] > 55)
    ys, xs = np.nonzero(eyes)
    cx, cy = xs.mean(), ys.mean()
    span = max(xs.max() - xs.min(), 10) * 3.9
    box = (int(cx - span / 2), int(cy - span * 0.6), int(cx + span / 2), int(cy + span * 0.4))
    head = im.crop(box)
    bg = np.array(head).astype(int)
    sky = (np.abs(bg[..., 0] - bg[..., 1]) < 14) & (bg[..., 1] > 140) & (bg[..., 1] < 175) & (bg[..., 2] < 170) & (bg[..., 2] > 140)
    bg[sky] = SKY  # the render's backdrop becomes a desert sky
    return Image.fromarray(bg.astype(np.uint8), 'RGBA').resize((36, 36), Image.LANCZOS)


def den_art():
    """A sandstone mound with a shaded opening, on the sky."""
    im = Image.new('RGBA', (144, 144), SKY)
    d = ImageDraw.Draw(im)
    d.rectangle([0, 104, 144, 144], fill=(226, 190, 128, 255))  # the sand
    d.ellipse([10, 40, 134, 150], fill=(196, 132, 78, 255))
    d.ellipse([22, 50, 122, 140], fill=(214, 152, 92, 255))
    for x, y, r in ((40, 64, 9), (96, 60, 7), (110, 92, 6), (30, 96, 6)):  # stones
        d.ellipse([x - r, y - r, x + r, y + r], fill=(176, 116, 70, 255))
    d.ellipse([50, 84, 94, 138], fill=(54, 34, 26, 255))  # the opening
    d.rectangle([50, 112, 94, 138], fill=(54, 34, 26, 255))
    d.rectangle([0, 128, 144, 144], fill=(226, 190, 128, 255))
    return im.filter(ImageFilter.GaussianBlur(0.8)).resize((36, 36), Image.LANCZOS)


def gourd_art():
    """A water gourd with a cork and a cord, on the sky."""
    im = Image.new('RGBA', (144, 144), SKY)
    d = ImageDraw.Draw(im)
    d.ellipse([30, 58, 114, 136], fill=(176, 118, 52, 255), outline=(98, 60, 28, 255), width=4)
    d.ellipse([48, 24, 96, 72], fill=(186, 128, 60, 255), outline=(98, 60, 28, 255), width=4)
    d.ellipse([44, 72, 74, 100], fill=(214, 164, 92, 255))  # its shine
    d.rectangle([62, 8, 82, 30], fill=(140, 96, 60, 255), outline=(80, 50, 30, 255), width=3)  # the cork
    d.arc([20, 30, 124, 120], 200, 340, fill=(220, 200, 160, 255), width=5)  # the cord
    return im.filter(ImageFilter.GaussianBlur(0.8)).resize((36, 36), Image.LANCZOS)


arts = {13: fox_art(), 14: den_art(), 15: gourd_art()}
for rel in SHEETS:
    sheet = Image.open(os.path.join(DATA, rel)).convert('RGBA')
    for n, art in arts.items():
        medallion(sheet, n, art)
    dest = os.path.join(MOD, 'data', rel)
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    sheet.save(dest)
    print('icons', dest)
