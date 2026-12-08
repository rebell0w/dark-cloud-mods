"""The Lunar Bot's three Atla icons, painted into Yellow Drops' free cells of the Atla portrait sheet (obperson,
cells 13-15; the original game uses 0-4): the bot's head (cut from a front render of the model), its core and
its wheels.

usage: python bot_icons.py <game data> <mod folder> <front render png (from look.py)>"""
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

DATA, MOD, FRONT = sys.argv[1:4]
SHEETS = ['textures/commenu/a5_img-3e7a79fc62237e3c_2.png', 'textures/commenu/a_eng/a5_img-f7afd9a0bbdd93bb_2.png']
SKY = (30, 34, 70, 255)  # the night sky over the moon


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


def bot_art():
    """The head from the front render: the box around the teal eye, on the night sky."""
    im = Image.open(FRONT).convert('RGBA')
    a = np.array(im).astype(int)
    eyes = (a[..., 0] < 90) & (a[..., 1] > 140) & (a[..., 2] > 140)
    ys, xs = np.nonzero(eyes)
    cx, cy = xs.mean(), ys.mean()
    span = max(xs.max() - xs.min(), 10) * 2.6
    box = (int(cx - span / 2), int(cy - span * 0.62), int(cx + span / 2), int(cy + span * 0.38))
    head = im.crop(box)
    bg = np.array(head).astype(int)
    corner = bg[2, 2, :3]  # the render's own backdrop colour, taken from the corner
    sky = np.abs(bg[..., :3] - corner).max(axis=2) < 10
    bg[sky] = SKY  # the render's backdrop becomes the night sky
    return Image.fromarray(bg.astype(np.uint8), 'RGBA').resize((36, 36), Image.LANCZOS)


def core_art():
    """A glowing teal core in a brass ring, on the night sky."""
    im = Image.new('RGBA', (144, 144), SKY)
    d = ImageDraw.Draw(im)
    d.ellipse([22, 22, 122, 122], fill=(196, 160, 70, 255), outline=(110, 84, 30, 255), width=5)
    d.ellipse([38, 38, 106, 106], fill=(30, 120, 124, 255))
    d.ellipse([50, 50, 94, 94], fill=(90, 220, 214, 255))
    d.ellipse([60, 56, 76, 72], fill=(236, 255, 252, 255))  # the glint
    for k in range(8):  # bolts on the ring
        a = k * np.pi / 4
        x, y = 72 + 42 * np.cos(a), 72 + 42 * np.sin(a)
        d.ellipse([x - 4, y - 4, x + 4, y + 4], fill=(240, 226, 170, 255))
    return im.filter(ImageFilter.GaussianBlur(0.8)).resize((36, 36), Image.LANCZOS)


def wheels_art():
    """Two moon-white wheels on an axle, on the night sky."""
    im = Image.new('RGBA', (144, 144), SKY)
    d = ImageDraw.Draw(im)
    d.rectangle([30, 66, 114, 78], fill=(196, 160, 70, 255))  # the axle
    for cx in (36, 108):
        d.ellipse([cx - 30, 42, cx + 30, 102], fill=(232, 226, 210, 255), outline=(90, 90, 104, 255), width=4)
        d.ellipse([cx - 9, 63, cx + 9, 81], fill=(40, 40, 50, 255))
        for dx, dy in ((-17, 0), (17, 0), (0, -17), (0, 17)):
            d.ellipse([cx + dx - 5, 72 + dy - 5, cx + dx + 5, 72 + dy + 5], fill=(60, 60, 72, 255))
    return im.filter(ImageFilter.GaussianBlur(0.8)).resize((36, 36), Image.LANCZOS)


arts = {13: bot_art(), 14: core_art(), 15: wheels_art()}
for rel in SHEETS:
    sheet = Image.open(os.path.join(DATA, rel)).convert('RGBA')
    for n, art in arts.items():
        medallion(sheet, n, art)
    dest = os.path.join(MOD, 'data', rel)
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    sheet.save(dest)
    print('icons', dest)
