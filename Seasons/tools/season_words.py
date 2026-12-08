"""Draws data/textures/seasons/season_words.png: the season names and "Day" in the style of the game's
"Adventure Day" banner (whatsday), measured from the HD sheet. Rows of 128 px (32 logical texels), 4x scale.
Run: py mods/Seasons/tools/season_words.py   (needs Pillow + numpy; Windows' Bahnschrift font)"""
import pathlib
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

WORDS = ["Spring", "Summer", "Autumn", "Winter", "Day"]
ROW = 128
OUT = pathlib.Path(__file__).resolve().parent.parent / "data" / "textures" / "seasons" / "season_words.png"
# fill colour by row in the banner cell (rows 16..102), sampled from the HD "AdventureDay" word
GRAD = [(0, (206, 214, 203)), (8, (231, 242, 234)), (24, (205, 223, 209)), (36, (166, 202, 174)),
        (48, (130, 180, 142)), (60, (103, 164, 118)), (72, (69, 151, 94)), (86, (64, 132, 81))]
TOP, CAP = 16, 78  # cap top row in the cell, cap height (baseline at TOP + CAP)
OUTLINE, SHADOW = 5, (4, 9)


def grad(y):
    y -= TOP
    for (y0, c0), (y1, c1) in zip(GRAD, GRAD[1:]):
        if y <= y1:
            t = max(0.0, (y - y0) / (y1 - y0))
            return [a + (b - a) * t for a, b in zip(c0, c1)]
    return list(GRAD[-1][1])


def word(text):
    size = 10
    while True:  # cap height to CAP
        font = ImageFont.truetype("C:/Windows/Fonts/bahnschrift.ttf", size)
        font.set_variation_by_axes([700, 75])
        box = font.getbbox("H")
        if box[3] - box[1] >= CAP:
            break
        size += 1
    w = int(font.getlength(text)) + 40
    mask = Image.new("L", (w, ROW), 0)
    ImageDraw.Draw(mask).text((12, TOP - box[1]), text, font=font, fill=255)
    # rounder corners like the original's
    mask = mask.filter(ImageFilter.GaussianBlur(2.2)).point(lambda v: 255 if v > 110 else int(v * 255 / 110) if v > 60 else 0)
    m = np.array(mask).astype(float) / 255
    edge = np.array(mask.filter(ImageFilter.MaxFilter(2 * OUTLINE + 1)).filter(ImageFilter.GaussianBlur(1))).astype(float) / 255
    shadow = np.zeros_like(edge)
    shadow[SHADOW[1]:, SHADOW[0]:] = edge[: -SHADOW[1], : -SHADOW[0]]
    dark = np.maximum(edge, shadow * 0.85)
    rgb = np.zeros((ROW, w, 3))
    for y in range(ROW):
        rgb[y] = grad(y)
    rgb = rgb * m[..., None] + 5 * (1 - m[..., None])
    alpha = np.maximum(m, dark)
    img = np.dstack([rgb, alpha * 255]).clip(0, 255).astype(np.uint8)
    cols = np.where(alpha.max(0) > 0.02)[0]
    return img[:, : cols.max() + 2]


rows = [word(t) for t in WORDS]
sheet = np.zeros((ROW * 8, 1024, 4), np.uint8)  # 1024x1024: 256x256 logical texels, rows 0..4 used
for i, r in enumerate(rows):
    sheet[i * ROW:(i + 1) * ROW, : r.shape[1]] = r
OUT.parent.mkdir(parents=True, exist_ok=True)
Image.fromarray(sheet).save(OUT)
print(OUT, [r.shape[1] // 4 for r in rows])
