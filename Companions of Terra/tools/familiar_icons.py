"""The Lost Familiar's three memory icons, painted into the Gallery of Time's free cells of its Atla picture sheet
(obperson, cells 21-23; the original game fills 0-20): the Moonlit Vow (a teal crescent moon among stars), the
Golden Bell (its bell on a violet ribbon) and The Long Wait (its face, cut from a front render of the model). The
sheet's pictures are cut-out objects with a dark rim, so these are too.

usage: python familiar_icons.py <game data> <mod folder> <front render png (from look.py)>"""
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

DATA, MOD, FRONT = sys.argv[1:4]
SHEETS = ['textures/commenu/a6_img-3120fd84d5f4d662_2.png', 'textures/commenu/a_eng/a6_img-3ac3cff6ca0a4bb1_2.png']
K = 4  # painted at 4x, brought down to the sheet's 36 px cells


def cell(n):
    return (n % 7) * 36, (n // 7) * 36


def rimmed(im):
    """A dark rim round the picture's shape, as the sheet's own pictures have, then down to 36 px."""
    alpha = im.split()[3]
    grown = alpha.filter(ImageFilter.MaxFilter(K * 2 + 1))
    rim = Image.new('RGBA', im.size, (20, 12, 30, 255))
    rim.putalpha(grown)
    rim.alpha_composite(im)
    return rim.resize((36, 36), Image.LANCZOS)


def moon_art():
    S = 36 * K
    im = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    disc = Image.new('L', (S, S), 0)
    d = ImageDraw.Draw(disc)
    d.ellipse([18 * K - 13 * K, 18 * K - 13 * K, 18 * K + 13 * K, 18 * K + 13 * K], fill=255)
    d.ellipse([18 * K - 7 * K, 18 * K - 17 * K, 18 * K + 17 * K, 18 * K + 7 * K], fill=0)
    yy, xx = np.mgrid[0:S, 0:S] / S
    shade = np.clip(0.55 + 0.6 * (1 - np.hypot(xx - 0.3, yy - 0.6)), 0, 1)[..., None]
    col = np.array([96, 232, 236]) * (1 - shade) + np.array([226, 255, 252]) * shade
    moon = Image.fromarray(np.clip(col, 0, 255).astype(np.uint8)).convert('RGBA')
    moon.putalpha(disc)
    im.alpha_composite(moon)
    d = ImageDraw.Draw(im)
    for x, y, r in ((27, 9, 2.4), (30, 17, 1.4), (23, 4, 1.2)):
        x, y, r = x * K, y * K, r * K
        d.polygon([(x, y - r * 2), (x + r * 0.5, y - r * 0.5), (x + r * 2, y), (x + r * 0.5, y + r * 0.5), (x, y + r * 2),
                   (x - r * 0.5, y + r * 0.5), (x - r * 2, y), (x - r * 0.5, y - r * 0.5)], fill=(255, 246, 200, 255))
    return rimmed(im)


def bell_art():
    S = 36 * K
    im = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    # the violet ribbon, a bow above the bell
    d.polygon([(18 * K, 9 * K), (8 * K, 5 * K), (9 * K, 12 * K)], fill=(132, 70, 200, 255))
    d.polygon([(18 * K, 9 * K), (28 * K, 5 * K), (27 * K, 12 * K)], fill=(132, 70, 200, 255))
    d.line([(17 * K, 10 * K), (12 * K, 17 * K)], fill=(132, 70, 200, 255), width=2 * K)
    d.line([(19 * K, 10 * K), (24 * K, 17 * K)], fill=(132, 70, 200, 255), width=2 * K)
    d.ellipse([15 * K, 6 * K, 21 * K, 12 * K], fill=(170, 110, 236, 255))
    # the bell: a gold sphere, lit from the upper left, with its slot and a glint
    yy, xx = np.mgrid[0:S, 0:S] / K
    r = np.hypot(xx - 18, yy - 21)
    ball = r < 11
    light = np.clip(1 - np.hypot(xx - 14, yy - 16) / 15, 0, 1)
    col = np.stack([np.interp(light, [0, 0.5, 1], [c0, c1, c2]) for c0, c1, c2 in ((120, 224, 255), (70, 168, 246), (10, 40, 170))], -1)
    arr = np.array(im)
    arr[ball, :3] = col[ball]
    arr[ball, 3] = 255
    im = Image.fromarray(arr)
    d = ImageDraw.Draw(im)
    d.line([(10 * K, 23 * K), (26 * K, 23 * K)], fill=(96, 60, 10, 255), width=K)
    d.ellipse([16 * K, 24 * K, 20 * K, 29 * K], fill=(60, 36, 8, 255))
    d.ellipse([12 * K, 14 * K, 15 * K, 17 * K], fill=(255, 252, 230, 255))
    return rimmed(im)


def face_art():
    """The face from the front render: the box round the two gold eyes, the render's backdrop cut away."""
    im = Image.open(FRONT).convert('RGBA')
    a = np.array(im).astype(int)
    eyes = (a[..., 0] > 200) & (a[..., 1] > 120) & (a[..., 1] < 220) & (a[..., 2] < 110)
    ys, xs = np.nonzero(eyes)
    cx, cy = xs.mean(), ys.mean()
    span = max(xs.max() - xs.min(), 10) * 2.75
    box = (int(cx - span / 2), int(cy - span * 0.66), int(cx + span / 2), int(cy + span * 0.34))
    head = np.array(im.crop(box).resize((36 * K, 36 * K), Image.LANCZOS)).astype(int)
    corner = np.array(im)[2, 2, :3].astype(int)  # the render's own backdrop colour
    sky = np.abs(head[..., :3] - corner).max(axis=2) < 14
    head[sky, 3] = 0
    return rimmed(Image.fromarray(head.astype(np.uint8), 'RGBA'))


arts = {21: moon_art(), 22: bell_art(), 23: face_art()}
for rel in SHEETS:
    sheet = Image.open(os.path.join(DATA, rel)).convert('RGBA')
    for n, art in arts.items():
        x, y = cell(n)
        assert sheet.crop((x, y, x + 36, y + 36)).getextrema()[3][1] == 0, f'cell {n} is not free'
        sheet.paste(art, (x, y))
    dest = os.path.join(MOD, 'data', rel)
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    sheet.save(dest)
    print('icons', dest)
