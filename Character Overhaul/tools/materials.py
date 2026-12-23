"""Material converter: a character's flat pictures become full materials.
py materials.py OUT [texture...]   (pictures read from the game's data, HD ones when the HD Textures mod is on)
For every texture: <name>_m.bct material (roughness, metal, sheen, skin). A face also gets _c.bct, its painted picture (faces.py),
_f.bct (eyelid travel, brows, mouth, where the eye turns) and _s.bct (the same face with closed eyes).
ZONES says what each tile of a picture is made of; nothing is taken from outside the game's own pictures."""
import os, struct, sys
import numpy as np
try:
    from PIL import Image
except ImportError:  # inside Blender: only the tables are wanted
    Image = None
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import faces

SIZE = 2048
PC = os.environ.get('DC_ROOT') or os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))  # the folder that holds mods and ModManager
ROOTS = [os.path.join(PC, 'Chronicle', 'port', 'run', d) for d in ('data_modded', 'data')]
M = 'textures/dun/mainchara/'

# class: roughness, metal, sheen, skin, pattern of the stuff, how much it shows
CLASS = {
    'skin': (.5, 0, 0, 1, 'pores', .015), 'hair': (.36, 0, .5, 0, 'strand', .1), 'fur': (.8, 0, .85, 0, 'fur', .12),
    'cloth': (.86, 0, .45, 0, 'weave', .05), 'wool': (.92, 0, .65, 0, 'knit', .06), 'linen': (.88, 0, .35, 0, 'weave', .05),
    'silk': (.4, 0, .6, 0, 'fine', .02), 'felt': (.93, 0, .7, 0, 'felt', .05), 'leather': (.52, 0, .06, 0, 'grain', .05),
    'suede': (.78, 0, .3, 0, 'grain', .05), 'patent': (.22, 0, .05, 0, 'grain', 0), 'gold': (.3, 1, 0, 0, 'scratch', .03),
    'steel': (.34, 1, 0, 0, 'scratch', .03), 'painted': (.46, .3, 0, 0, 'scratch', .03), 'gem': (.07, 0, 0, 0, None, 0), 'stone': (1, 0, 1, 0, None, 0),  # Toan's Atla stone and its rim: matt; sheen 1 tells figure.glsl to keep their painted colours
    'glass': (.05, .12, 0, 0, None, 0), 'wood': (.75, 0, .1, 0, 'strand', .05), 'bone': (.42, 0, .05, .25, 'pores', .02),
}


def lum(c):
    return c @ np.array([.299, .587, .114])


# colour tests (r, g, b, luminance, saturation) that tell two things in one tile apart
T = {
    'dark': lambda r, g, b, l, s: l < .42, 'black': lambda r, g, b, l, s: l < .25, 'blue': lambda r, g, b, l, s: b > r * 1.02,
    'gold': lambda r, g, b, l, s: (g - b > .16) & (r - g < .30) & (r > .42), 'grey': lambda r, g, b, l, s: (s < .16) & (l > .42),
    'white': lambda r, g, b, l, s: (l > .72) & (s < .3), 'nongreen': lambda r, g, b, l, s: g < r * 1.05, 'red': lambda r, g, b, l, s: (r > .45) & (g < .25) & (b < .3),
}

# tiles in sixteenths of the picture: x0 y0 x1 y1 class [, test, class where it holds]; later ones lie over earlier ones
ZONES = {
    'c01d01': (M + 'c01d_0.png', [(0, 0, 16, 16, 'skin'), (0, 9.7, 16, 16, 'skin', 'dark', 'hair')]),
    'c01d02': (M + 'c01d_1.png', [(0, 0, 16, 16, 'cloth'), (0, 0, 8, 8, 'hair'), (0, 0, 4, 4, 'skin', 'dark', 'hair'), (4, 0, 8, 2, 'skin'), (4, 2, 6, 4, 'wool'),
                                  (6, 2, 8, 4, 'leather', 'gold', 'gold'), (8, 0, 16, 8, 'cloth'), (0, 8, 8, 12, 'linen'), (8, 8, 12, 12, 'wool'),
                                  (12, 8, 16, 10, 'skin'), (12, 10, 14, 12, 'cloth'), (14, 10, 16, 12, 'wool'), (0, 12, 4, 16, 'felt'), (8, 12, 16, 16, 'wool')]),
    'c01d03': (M + 'c01d_2.png', [(0, 0, 16, 16, 'leather'), (8, 0, 14, 2, 'leather', 'grey', 'steel'), (12, 2, 14, 4, 'stone'), (14, 2, 16, 4, 'stone'),
                                  (4, 4, 8, 8, 'wool'), (8, 8, 16, 16, 'suede'), (0, 8, 8, 16, 'leather', 'white', 'steel')]),
    'c01d04': (M + 'c01d_3.png', [(0, 0, 16, 16, 'wool')]), 'c01d05': (M + 'c01d_4.png', [(0, 0, 16, 16, 'wool')]),
    'c04b01': (M + 'c04b_2.png', [(0, 0, 16, 16, 'skin')]),
    'c04b02': (M + 'c04b_1.png', [(0, 0, 16, 16, 'fur'), (8, 0, 10, 6, 'skin'), (10, 0, 16, 6, 'hair'), (0, 4, 4, 8, 'gold'), (4, 4, 8, 8, 'skin'), (8, 6, 12, 8, 'hair'),
                                  (12, 6, 16, 10, 'cloth'), (0, 8, 4, 10, 'cloth'), (4, 8, 8, 10, 'gold'), (8, 8, 12, 10, 'skin')]),
    'c04b03': (M + 'c04b_0.png', [(0, 0, 8, 16, 'suede'), (4, 0, 8, 4, 'wool'), (8, 0, 16, 8, 'hair'), (0, 8, 8, 12, 'hair'), (8, 8, 16, 16, 'fur'), (0, 12, 8, 16, 'patent')]),
    'c04b04': (M + 'c04b_3.png', [(0, 0, 16, 16, 'linen')]),
    'c06a01': (M + 'c06b_0.png', [(0, 0, 16, 16, 'skin'), (0, 6, 16, 10.5, 'skin', 'black', 'hair'), (0, 13.4, 16, 16, 'skin', 'black', 'hair'),
                                  (0, 6, 4.6, 16, 'skin', 'black', 'hair'), (11.4, 6, 16, 16, 'skin', 'black', 'hair')]),
    'c06a02': (M + 'c06b_1.png', [(0, 0, 16, 16, 'skin'), (0, 0, 6, 16, 'fur'), (6, 0, 16, 5, 'fur'), (6, 9, 10, 14, 'wood'), (10, 9, 16, 12, 'cloth'), (6, 14, 8, 16, 'bone')]),
    'c06a03': (M + 'c06b_2.png', [(0, 0, 16, 8, 'leather', 'grey', 'steel'), (0, 8, 8, 16, 'fur'), (8, 8, 16, 16, 'cloth', 'nongreen', 'bone')]),
    'c05a01': (M + 'c05a_3.png', [(0, 0, 16, 16, 'skin')]),
    'c05a02': (M + 'c05a_2.png', [(0, 0, 16, 16, 'skin', 'blue', 'hair')]),
    'c05a03': (M + 'c05a_1.png', [(0, 0, 16, 16, 'silk', 'gold', 'gold'), (0, 0, 8, 4, 'gold'), (12, 0, 16, 2, 'gem'), (12, 2, 16, 4.6, 'gold'), (11.2, 4.6, 16, 6.5, 'gold'),
                                  (8, 4, 11, 8, 'gem'), (12.7, 8, 16, 11, 'gold')]),
    'c05a04': (M + 'c05a_0.png', [(0, 0, 16, 16, 'silk'), (2.7, 0, 5.4, 8, 'silk', 'grey', 'steel')]),
    'c10a01': (M + 'c10b_0.png', [(0, 0, 16, 16, 'skin')]),
    'c10a02': (M + 'c10b_1.png', [(0, 0, 16, 16, 'skin'), (0, 0, 6, 12, 'linen'), (8, 2, 10, 11, 'cloth'), (10, 0, 16, 6, 'cloth'), (6, 7, 7, 10, 'gold'), (7, 7, 8, 10, 'bone'),
                                  (6, 11, 10, 16, 'cloth'), (10, 12, 13, 16, 'leather'), (10, 14, 13, 16, 'gem', 'white', 'bone')]),
    'c10a03': (M + 'c10b_2.png', [(0, 0, 16, 16, 'cloth'), (8, 12, 12, 16, 'leather')]),
    'c18a01': (M + 'c18a_1.png', [(0, 0, 16, 16, 'painted'), (2, 0, 4, 3.6, 'gem'), (0, 6.8, 5.5, 10, 'glass'), (5.5, 6.8, 8, 10, 'wood'), (0, 12.5, 8, 16, 'steel'),
                                  (8, 0, 16, 16, 'painted', 'red', 'glass')]),
    'c18a02': (M + 'c18a_2.png', [(0, 0, 16, 16, 'leather'), (3, 0, 9.7, 2.7, 'leather'), (9.7, 0, 13, 2.7, 'glass'), (13, 0, 16, 1.6, 'gold'), (14.7, 2.7, 16, 6, 'cloth'),
                                  (12, 6, 16, 9.7, 'leather', 'gold', 'gold'), (12.5, 9.6, 16, 11, 'leather', 'grey', 'steel'), (12.5, 11, 16, 16, 'cloth')]),
    'c18a03': (M + 'c18a_3.png', [(0, 0, 16, 16, 'linen'), (0, 0, 8, 1.6, 'painted'), (8, 0, 10.5, 1.6, 'cloth'), (6.5, 1.6, 9.5, 4, 'gold'), (9.8, 4, 13.2, 8.8, 'steel'),
                                  (13.2, 4, 16, 8.8, 'steel'), (13, 8.8, 16, 16, 'painted'), (13, 13, 16, 16, 'steel')]),
    'c18a04': (M + 'c18a_4.png', [(0, 0, 16, 16, 'felt'), (0, 10.6, 8, 16, 'fur')]),
}

# faces lie with the chin at the top: the eyes (faces.py has them); each brow's box; the mouth's
FACES = {
    'c01d01': (None, [(.17, .445, .612, .70), (.55, .83, .612, .70)], (.39, .60, .235, .255)),
    'c04b01': (None, [(.22, .42, .68, .765), (.58, .78, .68, .765)], (.385, .61, .245, .295)),
    'c06a01': (None, [(.30, .41, .768, .822), (.59, .70, .768, .822)], (.36, .64, .49, .54)),
    'c05a01': (None, [(.20, .45, .69, .80), (.55, .80, .69, .80)], (.405, .595, .225, .30)),
    'c10a01': (None, [(.25, .42, .84, .87), (.58, .75, .84, .87)], (.385, .61, .355, .48)),
}


def blur(a, s):
    """Gaussian blur, edges held."""
    if s <= 0:
        return a
    r = int(np.ceil(s * 3))
    k = np.exp(-.5 * (np.arange(-r, r + 1) / s) ** 2)
    k /= k.sum()
    if s > 6:  # a wide blur on a smaller picture, the same to the eye
        f = int(s // 3)
        n = a.shape[0] // f
        small = a[:n * f, :n * f].reshape(n, f, n, f, *a.shape[2:]).mean((1, 3))
        small = blur(small, s / f)
        return resize(small, a.shape[0])
    for ax in (0, 1):
        p = np.pad(a, [(r, r) if i == ax else (0, 0) for i in range(a.ndim)], 'edge')
        a = sum(w * np.take(p, np.arange(i, i + a.shape[ax]), ax) for i, w in enumerate(k))
    return a


def resize(a, n, how=Image.BICUBIC):
    if a.ndim == 2:
        return np.asarray(Image.fromarray(a.astype(np.float32), 'F').resize((n, n), how), np.float64)
    return np.stack([resize(a[..., i], n, how) for i in range(a.shape[2])], -1)


def shock(c, rounds, s):
    """Soft upscaled edges drawn sharp again: each side of an edge grows towards it (a shock filter)."""
    for _ in range(rounds):
        l = blur(lum(c), s)
        gy, gx = np.gradient(l)
        gyy, gyx = np.gradient(gy)
        gxy, gxx = np.gradient(gx)
        w = gx * gx * gxx + 2 * gx * gy * gxy + gy * gy * gyy
        side = -np.sign(w) * np.minimum(1, np.abs(w) * 4e7)
        up, dn = np.roll(c, 1, 0), np.roll(c, -1, 0)
        lf, rt = np.roll(c, 1, 1), np.roll(c, -1, 1)
        hi, lo = np.maximum.reduce([c, up, dn, lf, rt]), np.minimum.reduce([c, up, dn, lf, rt])
        c = c + .25 * np.where(side[..., None] > 0, (hi - c) * side[..., None], (c - lo) * side[..., None])
    return np.clip(blur(c, .7), 0, 1)


def noise(n, cells, seed):
    """Tiling smooth noise, 0..1."""
    g = np.random.default_rng(seed).random((cells, cells))
    t = np.arange(n) * cells / n
    i, f = t.astype(int), t % 1
    f = f * f * (3 - 2 * f)
    a = g[i % cells] * (1 - f)[:, None] + g[(i + 1) % cells] * f[:, None]
    return a[:, i % cells] * (1 - f) + a[:, (i + 1) % cells] * f


def strands(l, n, length, seed):
    """Fine strands along the painted strokes: noise smeared along each place's own direction."""
    s = blur(l, 3)
    gy, gx = np.gradient(s)
    a, b, c = blur(gx * gx, 10), blur(gx * gy, 10), blur(gy * gy, 10)
    th = .5 * np.arctan2(2 * b, a - c) + np.pi / 2  # along the strokes
    # no strokes there: up and down
    sure = np.clip(np.hypot(a - c, 2 * b) / (a + c + 1e-7) * np.clip((a + c) * 4e5, 0, 1) * 2, 0, 1)
    vx, vy = np.cos(th), np.sin(th)
    flip = vy < 0
    vx, vy = np.where(flip, -vx, vx) * sure, np.where(flip, -vy, vy) * sure + (1 - sure)
    d = np.hypot(vx, vy) + 1e-9
    vx, vy = vx / d, vy / d
    r = np.random.default_rng(seed).random((n, n))
    r = r * .6 + .4 * noise(n, n // 5, seed + 1)
    yy, xx = np.mgrid[0:n, 0:n].astype(float)
    out, w = r.copy(), 1.
    for sign in (1, -1):
        x, y = xx.copy(), yy.copy()
        for k in range(1, length):
            i, j = y.astype(int) % n, x.astype(int) % n
            x, y = x + sign * vx[i, j], y + sign * vy[i, j]
            g = 1 - k / length
            out += g * r[y.astype(int) % n, x.astype(int) % n]
            w += g
    out /= w
    return np.clip((out - out.mean()) / (out.std() * 5) + .5, 0, 1)


def grain(n, cell, seed):
    """Leather: rounded cells with creases between them."""
    m = n // cell
    r = np.random.default_rng(seed)
    px, py = (np.arange(m) + .15 + .7 * r.random((m, m))), (np.arange(m)[:, None] + .15 + .7 * r.random((m, m)))
    t = (np.arange(n) + .5) / cell
    X, Y = np.meshgrid(t, t)
    i, j = Y.astype(int), X.astype(int)
    d1, d2 = np.full((n, n), 9.), np.full((n, n), 9.)
    for di in (-1, 0, 1):
        for dj in (-1, 0, 1):
            a, b = (i + di) % m, (j + dj) % m
            d = np.hypot(px[a, b] + (j + dj - b) - X, py[a, b] + (i + di - a) - Y)
            d2 = np.where(d < d1, d1, np.minimum(d2, d))
            d1 = np.minimum(d1, d)
    return np.clip((d2 - d1) * 2.2, 0, 1) ** .6


def weave(n, period):
    """Over and under threads."""
    t = np.arange(n) / period
    X, Y = np.meshgrid(t, t)
    over = (X.astype(int) + Y.astype(int)) % 2 == 0
    u, v = X % 1, Y % 1
    a, b = np.sin(np.pi * v) * (.55 + .45 * np.sin(np.pi * u)), np.sin(np.pi * u) * (.55 + .45 * np.sin(np.pi * v))
    return np.where(over, a, b)


def micro(kind, l, n):
    if kind in ('strand', 'fur'):
        return strands(l, n, 34 if kind == 'strand' else 22, 5 if kind == 'strand' else 9)
    if kind == 'weave':
        return weave(n, 8) * (.8 + .4 * noise(n, 128, 3))
    if kind == 'fine':
        return weave(n, 4)
    if kind == 'knit':
        return weave(n, 12) * (.75 + .5 * noise(n, 256, 4))
    if kind == 'felt':
        return .5 * noise(n, n // 3, 6) + .5 * noise(n, n // 8, 7)
    if kind == 'grain':
        return grain(n, 14, 8) * (.8 + .4 * noise(n, 64, 2))
    if kind == 'pores':
        return 1 - .8 * np.clip(noise(n, n // 5, 12) * 1.6 - .9, 0, 1) - .2 * noise(n, n // 12, 13)
    if kind == 'scratch':
        r = np.random.default_rng(15).random((n, n))
        return .5 * blur(np.repeat(r[:, :n // 64], 64, 1)[:n, :n], .7) + .5 * noise(n, 96, 14)
    return np.full((n, n), .5)


def rim(inside, s):
    """1 well inside the eye's area, 0 at its edge: where the lid map drops to nothing no lash may be drawn."""
    return np.clip(blur(inside * 1.0, s) * 2 - 1, 0, 1)


def find(rel):
    for r in ROOTS:
        p = os.path.join(r, *rel.split('/'))
        if os.path.exists(p):
            return p
    raise SystemExit('no picture ' + rel)


def convert(name):
    """{'c': rgba, 'm': rgba, 'f', 's'} as 0..1 arrays (all but 'm' for faces only)."""
    rel, zones = ZONES[name]
    im = Image.open(find(rel)).convert('RGBA')
    src = np.asarray(im, float) / 255
    size = SIZE if name in FACES or src.shape[0] >= 512 else src.shape[0] * 4
    scale = size / src.shape[0]
    c = np.clip(resize(src[..., :3], size, Image.LANCZOS if scale <= 2 else Image.BICUBIC), 0, 1)
    c = shock(c, 10 if scale > 2 else 4, 2.4 if scale > 2 else 1.4)
    if name in FACES:  # no pale ring round the drawn lines: no skin near a line is lighter than the skin about it
        far = 1 - np.clip(blur((lum(c) < .30).astype(float), 14) * 40, 0, 1)
        about = blur(c * far[..., None], 40) / np.maximum(blur(far, 40), 1e-3)[..., None]
        ring = (c[..., 2] - about[..., 2] < .22) & (c >= about - .08).all(-1) & (c.max(-1) - c.min(-1) > .17) & (blur(far, 40) > .02)
        if name != 'c10a01':  # (his face paint is paler than his skin, and belongs there)
            c = np.where(ring[..., None], np.minimum(c, about + .012), c)
        c, shut, lid, turn = faces.paint(c, name, blur)
    alpha = resize(src[..., 3], size)
    r, g, b = np.moveaxis(c, -1, 0)
    l = lum(c)
    soft = blur(c, 2.5)  # the colour tests look at places, not at single points
    ts = {k: f(*np.moveaxis(soft, -1, 0), lum(soft), (soft.max(-1) - soft.min(-1)) / np.maximum(soft.max(-1), .02)) for k, f in T.items()}
    names = list(CLASS)
    what = np.zeros((size, size), int)
    for z in zones:
        x0, y0, x1, y1 = [int(round(v * size / 16)) for v in z[:4]]
        area = np.full((y1 - y0, x1 - x0), names.index(z[4]))
        if len(z) > 5:
            area[ts[z[5]][y0:y1, x0:x1]] = names.index(z[6])
        what[y0:y1, x0:x1] = area
    used = np.unique(what)
    share = {k: blur((what == k).astype(float), 1.2) for k in used}
    total = sum(share.values())
    mix = lambda i: sum(share[k] * CLASS[names[k]][i] for k in used) / total
    eyes = np.zeros((size, size))
    face = FACES.get(name)
    v, u = np.mgrid[0:size, 0:size] / size
    if face:
        eyes = blur((turn > 0) * 1.0, 3)  # the ball itself, not the skin the lid comes down on
    kinds = {}
    for k in used:
        kinds.setdefault(CLASS[names[k]][4], []).append(k)
    tint = np.zeros((size, size))
    for kind, ks in kinds.items():
        if kind:
            p = micro(kind, l, size)
            p = p - p.mean()
            for k in ks:
                tint = tint + p * (share[k] / total) * CLASS[names[k]][5] * (1 - eyes)
    rough = np.clip(mix(0) + (.5 - np.clip(l, 0, 1)) * .10 + tint * .6, .04, 1)
    out = {'m': np.dstack([rough * (1 - eyes) + .18 * eyes, mix(1) * (1 - eyes), mix(2) * (1 - eyes), np.clip(mix(3), 0, 1) * (1 - eyes)])}
    if face:  # (the rest wears the game's own picture)
        out['c'] = np.dstack([np.clip(c * (1 + 1.5 * tint[..., None]), 0, 1), alpha])
        brow = np.zeros((size, size))
        for u0, u1, v0, v1 in face[1]:
            du, dv = np.maximum(np.abs(u - (u0 + u1) / 2) - (u1 - u0) / 2, 0), np.maximum(np.abs(v - (v0 + v1) / 2) - (v1 - v0) / 2, 0)
            inner = np.clip(1 - np.abs(u - .5) / .45, 0, 1)  # the inner ends move most
            brow = np.maximum(brow, np.clip(1 - np.hypot(du, dv * .9) / .05, 0, 1) * (.45 + .55 * inner))
        brow = blur(brow, 8) * (lid <= 0)
        u0, u1, v0, v1 = face[2]
        side = np.clip(np.abs(u - .5) / ((u1 - u0) / 2), 0, 1.6) ** 2
        mouth = blur(np.clip(1 - np.abs(v - (v0 + v1) / 2) / ((v1 - v0) / 2 + .05), 0, 1) * side * np.clip(1.9 - np.abs(u - .5) / ((u1 - u0) / 2), 0, 1), 8)
        half = lambda a: a.reshape(size // 2, 2, size // 2, 2, *a.shape[2:]).mean((1, 3))
        out['f'] = half(np.dstack([lid, np.clip(brow, 0, 1), np.clip(mouth, 0, 1), turn]))
        out['s'] = half(np.dstack([shut, rim(lid > 0, 12) * blur(np.broadcast_to((turn > 0).any(0), lid.shape) * 1.0, 5)]))  # no lashes past the corners
    return out


# ---- block compression (BC7 mode 6) -----------------------------------------------------------------------------
W6 = np.array([0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64]) / 64


def blocks(a):
    h, w = a.shape[:2]
    a = np.pad(a, [(0, -h % 4), (0, -w % 4), (0, 0)], 'edge')
    h, w = a.shape[:2]
    return a.reshape(h // 4, 4, w // 4, 4, -1).transpose(0, 2, 1, 3, 4).reshape(-1, 16, a.shape[2])


def bc7(a):
    X = blocks(np.clip(a, 0, 1)).astype(np.float32) * 255
    m = X.mean(1, keepdims=True)
    D = X - m
    cov = np.einsum('nij,nik->njk', D, D)
    ax = np.ones((len(X), 4), np.float32)
    for _ in range(6):
        ax = np.einsum('nij,nj->ni', cov, ax)
        ax /= np.maximum(np.linalg.norm(ax, axis=1, keepdims=True), 1e-6)
    t = np.einsum('nij,nj->ni', D, ax)
    e = [m[:, 0] + t.min(1)[:, None] * ax, m[:, 0] + t.max(1)[:, None] * ax]
    best = None
    for step in range(3):
        q = []
        for v in e:  # seven bits and one shared low bit an end
            v = np.clip(v, 0, 255)
            opts = [(np.clip(np.round((v - p) / 2), 0, 127), p) for p in (0, 1)]
            err = [((o * 2 + p - v) ** 2).sum(1) for o, p in opts]
            p = (err[1] < err[0]).astype(int)
            q.append((np.where(p[:, None] == 1, opts[1][0], opts[0][0]).astype(int), p))
        E = [(v * 2 + p[:, None]).astype(np.float32) for v, p in q]
        d = E[1] - E[0]
        s = np.einsum('nij,nj->ni', X - E[0][:, None], d) / np.maximum((d * d).sum(1), 1e-3)[:, None]
        idx = np.abs(s[..., None] - W6).argmin(-1)
        w = W6[idx].astype(np.float32)
        err = ((E[0][:, None] + w[..., None] * d[:, None] - X) ** 2).sum((1, 2))
        if best is None:
            best = [q[0][0], q[0][1], q[1][0], q[1][1], idx, err]
        else:
            up = err < best[5]
            for k, v in enumerate((q[0][0], q[0][1], q[1][0], q[1][1], idx, err)):
                best[k][up] = v[up]
        # least squares ends for these weights
        aa, ab, bb = ((1 - w) ** 2).sum(1), ((1 - w) * w).sum(1), (w ** 2).sum(1)
        xa, xb = np.einsum('ni,nij->nj', 1 - w, X), np.einsum('ni,nij->nj', w, X)
        det = aa * bb - ab * ab
        ok = det > 1e-3
        det = np.where(ok, det, 1)[:, None]
        e = [np.where(ok[:, None], (xa * bb[:, None] - xb * ab[:, None]) / det, E[0]), np.where(ok[:, None], (xb * aa[:, None] - xa * ab[:, None]) / det, E[1])]
    v0, p0, v1, p1, idx, _ = best
    flip = idx[:, 0] >= 8  # the first index has its top bit left out
    v0, v1 = np.where(flip[:, None], v1, v0), np.where(flip[:, None], v0, v1)
    p0, p1 = np.where(flip, p1, p0), np.where(flip, p0, p1)
    idx = np.where(flip[:, None], 15 - idx, idx)
    lo, hi, at = np.full(len(X), 64, np.uint64), np.zeros(len(X), np.uint64), 7

    def put(v, n):
        nonlocal lo, hi, at
        v = v.astype(np.uint64)
        if at < 64:
            lo |= v << np.uint64(at)
            if at + n > 64:
                hi |= v >> np.uint64(64 - at)
        else:
            hi |= v << np.uint64(at - 64)
        at += n
    for ch in range(4):
        put(v0[:, ch], 7)
        put(v1[:, ch], 7)
    put(p0, 1), put(p1, 1)
    for k in range(16):
        put(idx[:, k], 3 if k == 0 else 4)
    assert at == 128
    return np.stack([lo, hi], 1).astype('<u8').tobytes()


def save(path, a):
    """Every mip down to one block."""
    h, w = a.shape[:2]
    out, n = [], 0
    while True:
        out.append(bc7(a))
        n += 1
        if min(a.shape[:2]) <= 4:
            break
        a = a.reshape(a.shape[0] // 2, 2, a.shape[1] // 2, 2, -1).mean((1, 3))
    tmp = path + '.new'
    open(tmp, 'wb').write(b'BCT1' + struct.pack('<4I', w, h, n, 7) + b''.join(out))
    os.replace(tmp, path)


def one(job):
    name, out = job
    maps = convert(name)
    s = maps['m'].shape[0] // 2  # broad areas: half the size is plenty
    maps['m'] = maps['m'].reshape(s, 2, s, 2, 4).mean((1, 3))
    for k, a in maps.items():
        save(os.path.join(out, '%s_%s.bct' % (name, k)), a)
        if '--png' in sys.argv:
            Image.fromarray((np.clip(a[..., :3], 0, 1) * 255).astype(np.uint8)).save(os.path.join(out, '%s_%s.png' % (name, k)))
    return name


if __name__ == '__main__':
    from concurrent.futures import ProcessPoolExecutor
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    os.makedirs(args[0], exist_ok=True)
    with ProcessPoolExecutor(int(os.environ.get('JOBS', 6))) as ex:
        for n in ex.map(one, [(n, args[0]) for n in args[1:] or ZONES]):
            print(n, flush=True)
