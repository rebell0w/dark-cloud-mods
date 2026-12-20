"""Muska Lacka's name card: the painted "MUSKA RACKA" with its R repainted as an L.

The scenery the R hid comes from the Japanese card (same painting, other letters). Reads the HD Textures pictures (4x),
writes data/textures/img_1..6/mt04_tm2_0.png here. Run: py make_muska_card.py"""
import os
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
HD = os.path.join(HERE, '..', '..', 'HD Textures', 'data', 'textures')
OUT = os.path.join(HERE, '..', 'data', 'textures')
BOX = (700, 110, 1060, 420)          # the R and its neighbours; shapes below are in this box at 2x
SIZE = (720, 620)


def crop(folder):
    return Image.open(os.path.join(HD, folder, 'mt04_tm2_0.png')).convert('RGB').crop(BOX).resize(SIZE, Image.LANCZOS)


def mask(points, blur=1.0):
    m = Image.new('L', SIZE)
    ImageDraw.Draw(m).polygon(points, fill=255)
    return m.filter(ImageFilter.GaussianBlur(blur))


def curve(*p, n=24):                 # quadratic through a control point
    (ax, ay), (bx, by), (cx, cy) = p
    return [((1-t)**2*ax + 2*t*(1-t)*bx + t*t*cx, (1-t)**2*ay + 2*t*(1-t)*by + t*t*cy) for t in np.linspace(0, 1, n)]


us, jp = crop('img_1'), crop('img')
rng = np.random.default_rng(4)


def paint(rgb, spread):              # flat colour with the painting's slight grain
    grain = Image.fromarray(rng.normal(128, 40, (SIZE[1], SIZE[0])).clip(0, 255).astype('uint8')).filter(ImageFilter.GaussianBlur(2))
    g = (np.asarray(grain, float) - 128)[..., None] / 10 * spread
    return Image.fromarray((np.array(rgb, float) + g).clip(0, 255).astype('uint8'))


# What stands behind the letter.
back = Image.new('RGB', SIZE)
back.paste(jp, mask=mask([(236, 30), (440, 30), (440, 217), (236, 217)], 0.5))
hill = curve((190, 304), (262, 268), (330, 318)) + curve((330, 318), (400, 366), (470, 424)) + [(470, 470), (190, 470)]
back.paste(paint((98, 77, 63), 1.5), mask=mask(hill))
shade = [(345, 330), (400, 366), (470, 424), (470, 470), (318, 470), (352, 400)]
back.paste(paint((63, 52, 45), 1.5), mask=mask(shade))
back.paste(jp, mask=mask([(190, 458), (400, 458), (400, 590), (190, 590)], 2))
back.paste(paint((63, 52, 45), 1.5), mask=mask([(385, 440), (470, 440), (470, 572), (385, 572)], 2))

# The L: a tapering stem like the K's, a foot like the A's bar.
ell = (curve((217, 556), (232, 300), (288, 108)) + curve((288, 108), (302, 130), (300, 170)) +
       curve((300, 170), (282, 330), (274, 508)) + curve((274, 508), (345, 508), (414, 496)) +
       [(408, 556)] + curve((408, 556), (320, 562), (217, 556)))
letter = mask(ell, 1.2)
outline = mask(ell, 0)
for _ in range(7):                   # 21 px wider all round
    outline = outline.filter(ImageFilter.MaxFilter(7))
back.paste((2, 1, 1), mask=outline.filter(ImageFilter.GaussianBlur(1.5)))
back.paste(paint((231, 231, 232), 1.2), mask=letter)

# Only the R's place changes; its neighbours keep their own pixels.
place = mask([(236, 30), (470, 30), (484, 250), (462, 360), (446, 470), (443, 572), (196, 572), (212, 300), (236, 215)], 1.5)
done = us.copy()
done.paste(back, mask=place)
card = Image.open(os.path.join(HD, 'img_1', 'mt04_tm2_0.png')).convert('RGB')
small = done.resize((BOX[2]-BOX[0], BOX[3]-BOX[1]), Image.LANCZOS)
card.paste(small, BOX[:2], place.resize(small.size).point(lambda v: 255 if v else 0))
card = card.convert('RGBA')
assert card.size == (1536, 512)
for n in range(1, 7):                # every western language's card has the same misspelled painting
    os.makedirs(os.path.join(OUT, f'img_{n}'), exist_ok=True)
    card.save(os.path.join(OUT, f'img_{n}', 'mt04_tm2_0.png'))
