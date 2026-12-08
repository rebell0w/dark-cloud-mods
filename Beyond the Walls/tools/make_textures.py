"""Builds the Backrooms' three textures from the CC0 "Backrooms PBR texture pack" by methodical pixel
(https://opengameart.org/content/backrooms-pbr-texture-pack, backrooms.tar.gz):

    py make_textures.py <extracted backrooms folder> <mod data folder>

writes textures/backrooms/wallpaper.png, carpet.png, ceiling.png and baseboard.png. Each is one world period of its surface as
make_rooms.py lays the UVs out: wallpaper and carpet 40 units, the ceiling 80 units (4 x 4 tiles, two of them
fluorescent panels). Colours are pulled towards Level 0's mono-yellow and damp mustard carpet.
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFilter


def toward(im, target, keep=0.0):
    """Scales each channel so the picture's mean becomes `target` (0-255), keeping its pattern."""
    im = im.convert('RGB')
    means = [sum(h * i for i, h in enumerate(ch.histogram())) / (im.width * im.height) for ch in im.split()]
    chans = [ch.point(lambda v, k=(t / max(m, 1.0)) * (1 - keep) + keep: min(255, int(v * k + 0.5)))
             for ch, m, t in zip(im.split(), means, target)]
    return Image.merge('RGB', chans)


def ceiling(tiles2):
    """4 x 4 ceiling tiles (the pack's picture holds 2 x 2), with two lit panels."""
    tiles2 = tiles2.convert('RGB').resize((512, 512), Image.LANCZOS)
    out = Image.new('RGB', (1024, 1024))
    for y in range(2):
        for x in range(2):
            out.paste(tiles2, (x * 512, y * 512))
    out = toward(out, (214, 206, 176))  # old, yellowed tiles
    cell = 256
    draw = ImageDraw.Draw(out)
    for cx, cy in ((1, 0), (3, 2)):  # staggered, so lights don't line up in rows across the room
        x0, y0 = cx * cell + 10, cy * cell + 10
        x1, y1 = x0 + cell - 20, y0 + cell - 20
        draw.rectangle((x0, y0, x1, y1), fill=(150, 150, 140))  # the fitting's frame
        draw.rectangle((x0 + 12, y0 + 12, x1 - 12, y1 - 12), fill=(255, 255, 242))  # the diffuser
        for i in range(1, 8):  # prismatic diffuser ribs
            yy = y0 + 12 + i * (y1 - y0 - 24) // 8
            draw.line((x0 + 14, yy, x1 - 14, yy), fill=(236, 238, 228), width=2)
    return out


def baseboard():
    """One 40 unit run of a 4 unit painted skirting board: a rounded top edge, faint grain, scuffs along the
    bottom (make_rooms.py's 'base' faces, drawn in place of d04b05)."""
    import random
    rng = random.Random(7)
    w, h = 512, 64
    out = Image.new('RGB', (w, h))
    px = out.load()
    grain = [rng.uniform(-6, 6) for _ in range(h)]
    for y in range(h):
        if y < 5:
            k = 1.10 - 0.03 * y        # the rounded top catches the light
        elif y < 8:
            k = 0.72                   # the shadow line under it
        else:
            k = 0.97 - 0.10 * max(0, y - 54) / 10  # darker toward the carpet
        for x in range(w):
            v = k * 214 + grain[y] + rng.uniform(-3, 3)
            px[x, y] = (int(min(255, v)), int(min(255, v * 0.95)), int(min(255, v * 0.78)))
    draw = ImageDraw.Draw(out)
    for _ in range(7):  # scuffs from shoes and vacuum cleaners
        x = rng.randrange(w)
        y = rng.randrange(40, 60)
        draw.ellipse((x, y, x + rng.randrange(8, 40), y + rng.randrange(2, 5)), fill=(184, 172, 134))
    return out.filter(ImageFilter.GaussianBlur(0.7))


def main():
    src, data = sys.argv[1], sys.argv[2]
    out = os.path.join(data, 'textures', 'backrooms')
    os.makedirs(out, exist_ok=True)
    wall = toward(Image.open(os.path.join(src, 'wallpaper', 'wallpaper_color.png')), (200, 182, 104))
    wall.save(os.path.join(out, 'wallpaper.png'))
    carpet = toward(Image.open(os.path.join(src, 'carpet', 'carpet_color.png')), (148, 124, 72))
    carpet.filter(ImageFilter.GaussianBlur(0.6)).save(os.path.join(out, 'carpet.png'))
    ceiling(Image.open(os.path.join(src, 'ceiling_tiles_2', 'ceiling_tiles_2_color.png'))).save(
        os.path.join(out, 'ceiling.png'))
    baseboard().save(os.path.join(out, 'baseboard.png'))
    print('textures written to', out)


if __name__ == '__main__':
    main()
