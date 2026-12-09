"""The Backrooms' fittings: what an empty office floor keeps on its walls and ceiling and leaves on its carpet.
Outlets, light switches, return-air grilles, ceiling diffusers, EXIT signs (some dead), fire alarm pull stations,
thermostats, locked office doors with room plaques, pipe and conduit runs with a junction box, wallpaper peeling
off the plaster, papers, a CAUTION wet floor sign, an office chair turned to face the wall. Each is modelled
here, its pictures painted here into the props atlas (props.Atlas), and placed on a room piece's flat walls,
ceiling tiles or carpet. Used by make_rooms.py (in Blender):

  paint(atlas)                        the fixtures' pictures, once
  fixtures(name, piece, floor, atlas) [(object name, faces, materials, 4x4 Blender world pose, what)] for a piece

Sizes are the rooms' own scale: the ceiling (60 up) is an office's 3.3 m, so a metre is about 18 units.
The game shows each fixture in a cell or not, picked from the level's seed (backrooms.cpp BackroomsCellProps).
"""
import math
import random
import zlib

import numpy as np
from mathutils import Matrix, Vector

import props

M = 18.0           # units in a metre
PREFIX = 'btwf'    # the fixtures' object names
WALLPAPER = 'd04b01'  # the wall's material (backrooms.cpp Role::kWall), for the peeling paper's front
WALL_PERIOD, CEIL = 20.0, 60.0  # make_rooms.py's wallpaper period and ceiling (the paper's UVs follow the wall's)

# ---------------------------------------------------------------------------------------------------------------
# pictures (numpy, sRGB 0..1, row 0 at the top while painting)

N = props.CELL - 2 * props.PAD

# 5 x 7 capitals and digits, rows top down
FONT = {
    'A': ('01110', '10001', '10001', '11111', '10001', '10001', '10001'),
    'B': ('11110', '10001', '10001', '11110', '10001', '10001', '11110'),
    'C': ('01110', '10001', '10000', '10000', '10000', '10001', '01110'),
    'D': ('11110', '10001', '10001', '10001', '10001', '10001', '11110'),
    'E': ('11111', '10000', '10000', '11110', '10000', '10000', '11111'),
    'F': ('11111', '10000', '10000', '11110', '10000', '10000', '10000'),
    'I': ('01110', '00100', '00100', '00100', '00100', '00100', '01110'),
    'L': ('10000', '10000', '10000', '10000', '10000', '10000', '11111'),
    'N': ('10001', '11001', '10101', '10011', '10001', '10001', '10001'),
    'O': ('01110', '10001', '10001', '10001', '10001', '10001', '01110'),
    'P': ('11110', '10001', '10001', '11110', '10000', '10000', '10000'),
    'R': ('11110', '10001', '10001', '11110', '10100', '10010', '10001'),
    'S': ('01111', '10000', '10000', '01110', '00001', '00001', '11110'),
    'T': ('11111', '00100', '00100', '00100', '00100', '00100', '00100'),
    'U': ('10001', '10001', '10001', '10001', '10001', '10001', '01110'),
    'W': ('10001', '10001', '10001', '10101', '10101', '10101', '01010'),
    'X': ('10001', '10001', '01010', '00100', '01010', '10001', '10001'),
    '0': ('01110', '10001', '10011', '10101', '11001', '10001', '01110'),
    '1': ('00100', '01100', '00100', '00100', '00100', '00100', '01110'),
    '2': ('01110', '10001', '00001', '00010', '00100', '01000', '11111'),
    '3': ('11110', '00001', '00001', '01110', '00001', '00001', '11110'),
    '4': ('00010', '00110', '01010', '10010', '11111', '00010', '00010'),
    '7': ('11111', '00001', '00010', '00100', '01000', '01000', '01000'),
    '-': ('00000', '00000', '00000', '11111', '00000', '00000', '00000'),
    '?': ('01110', '10001', '00001', '00010', '00100', '00000', '00100'),
    '<': ('00010', '00100', '01000', '10000', '01000', '00100', '00010'),
    ' ': ('00000',) * 7,
}


def canvas(rgb):
    return np.tile(np.array(rgb, np.float32), (N, N, 1))


def value_noise(scale, seed, stretch=(1.0, 1.0)):
    """Smooth noise 0..1 over the picture, features about 1/scale of it across (stretch: per axis, y then x)."""
    rng = np.random.default_rng(seed)
    gy, gx = max(2, int(scale * stretch[0]) + 2), max(2, int(scale * stretch[1]) + 2)
    grid = rng.random((gy, gx)).astype(np.float32)
    ys, xs = np.linspace(0, gy - 1.001, N), np.linspace(0, gx - 1.001, N)
    y0, x0 = ys.astype(int), xs.astype(int)
    fy, fx = (ys - y0)[:, None], (xs - x0)[None, :]
    fy, fx = fy * fy * (3 - 2 * fy), fx * fx * (3 - 2 * fx)
    a = grid[y0][:, x0]
    b = grid[y0][:, x0 + 1]
    c = grid[y0 + 1][:, x0]
    d = grid[y0 + 1][:, x0 + 1]
    return a * (1 - fx) * (1 - fy) + b * fx * (1 - fy) + c * (1 - fx) * fy + d * fx * fy


def fbm(seed, scale=4.0, octaves=4, stretch=(1.0, 1.0)):
    out, amp, total = np.zeros((N, N), np.float32), 1.0, 0.0
    for o in range(octaves):
        out += amp * value_noise(scale * 2 ** o, seed + o, stretch)
        total += amp
        amp *= 0.5
    return out / total


def blur(mask, r):
    """Box blur, twice (near Gaussian), radius r pixels, edges clamped."""
    if r < 1:
        return mask
    for _ in range(2):
        for axis in (0, 1):
            pad = np.pad(mask, [(r + 1, r)] * 1 + [(0, 0)] if axis == 0 else [(0, 0), (r + 1, r)], mode='edge')
            c = np.cumsum(pad, axis=axis, dtype=np.float64)
            if axis == 0:
                mask = ((c[2 * r + 1:] - c[:-2 * r - 1]) / (2 * r + 1)).astype(np.float32)
            else:
                mask = ((c[:, 2 * r + 1:] - c[:, :-2 * r - 1]) / (2 * r + 1)).astype(np.float32)
    return mask


YY, XX = np.mgrid[0:N, 0:N].astype(np.float32) / (N - 1)


def box_mask(x0, y0, x1, y1, round_=0.0, soft=0.004):
    """1 inside the box (picture fractions, y down), rounded corners `round_`, edge softened."""
    cx, cy, hx, hy = (x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2, (y1 - y0) / 2
    qx, qy = np.abs(XX - cx) - hx + round_, np.abs(YY - cy) - hy + round_
    d = np.hypot(np.maximum(qx, 0), np.maximum(qy, 0)) + np.minimum(np.maximum(qx, qy), 0) - round_
    return np.clip(0.5 - d / max(soft, 1e-4), 0.0, 1.0)


def disc_mask(cx, cy, r, aspect=1.0, soft=0.004):
    d = np.hypot((XX - cx) * aspect, YY - cy) - r
    return np.clip(0.5 - d / soft, 0.0, 1.0)


def mix(img, mask, rgb):
    m = mask[..., None]
    return img * (1 - m) + np.array(rgb, np.float32) * m


def text_mask(text, cx, cy, height, xscale=1.0, gap=1):
    """The text in the 5 x 7 font, centred at (cx, cy), `height` of the picture tall; xscale narrows it (for a
    picture stretched wide on its face)."""
    rows = []
    for r in range(7):
        rows.append(''.join(FONT[ch][r] + '0' * gap for ch in text)[:-gap or None])
    bits = np.array([[c == '1' for c in row] for row in rows], np.float32)
    px = height * (N - 1) / 7  # one font pixel, in picture pixels (y)
    h, w = bits.shape
    out = np.zeros((N, N), np.float32)
    x0 = cx - w * px * xscale / (2 * (N - 1))
    y0 = cy - height / 2
    iy = ((YY - y0) * (N - 1) / px).astype(int)
    ix = ((XX - x0) * (N - 1) / (px * xscale)).astype(int)
    ok = (YY >= y0) & (iy >= 0) & (iy < h) & (XX >= x0) & (ix >= 0) & (ix < w)
    out[ok] = bits[iy[ok], ix[ok]]
    return blur(out, 1)


def grime(img, seed, amount=0.08, edges=0.12):
    """Uneven dirt and darker edges."""
    n = fbm(seed, 3.0, 4)
    edge = np.minimum(np.minimum(XX, 1 - XX), np.minimum(YY, 1 - YY))
    k = (1 - amount * n) * (1 - edges * np.exp(-edge / 0.05))
    return img * k[..., None]


def specks(img, seed, count, rgb, size=1):
    rng = np.random.default_rng(seed)
    m = np.zeros((N, N), np.float32)
    ys, xs = rng.integers(0, N, count), rng.integers(0, N, count)
    m[ys, xs] = rng.uniform(0.3, 1.0, count)
    return mix(img, blur(m, size), rgb)


IVORY = (0.90, 0.87, 0.78)
METAL_WHITE = (0.85, 0.84, 0.80)


def _outlet():
    img = canvas(IVORY)
    for cy in (0.30, 0.70):
        img = mix(img, box_mask(0.20, cy - 0.12, 0.80, cy + 0.12, 0.05), (0.86, 0.83, 0.73))
        img = mix(img, box_mask(0.20, cy - 0.12, 0.80, cy + 0.12, 0.05) - box_mask(0.215, cy - 0.11, 0.785,
                                                                                    cy + 0.11, 0.045), (0.7, 0.67, 0.58))
        for sx, w in ((0.37, 0.05), (0.63, 0.065)):
            img = mix(img, box_mask(sx - w / 2, cy - 0.065, sx + w / 2, cy + 0.03, 0.01), (0.08, 0.07, 0.06))
        img = mix(img, box_mask(0.46, cy + 0.045, 0.54, cy + 0.095, 0.02), (0.08, 0.07, 0.06))
    img = mix(img, disc_mask(0.5, 0.5, 0.05, 0.62), (0.62, 0.6, 0.55))
    img = mix(img, box_mask(0.47, 0.497, 0.53, 0.503), (0.3, 0.29, 0.26))
    return grime(img, 11, 0.06, 0.2)


def _switch():
    img = canvas(IVORY)
    img = mix(img, box_mask(0.40, 0.34, 0.60, 0.66, 0.02), (0.3, 0.28, 0.24))
    for cy in (0.13, 0.87):
        img = mix(img, disc_mask(0.5, cy, 0.045, 0.62), (0.62, 0.6, 0.55))
        img = mix(img, box_mask(0.47, cy - 0.003, 0.53, cy + 0.003), (0.3, 0.29, 0.26))
    img = mix(img, blur(box_mask(0.3, 0.3, 0.7, 0.7, 0.1), 8) * 0.25, (0.45, 0.4, 0.3))  # finger grime
    return grime(img, 12, 0.06, 0.2)


def _metal(seed, rgb=METAL_WHITE, dust=0.12):
    img = canvas(rgb)
    img = img * (1 - 0.06 * fbm(seed, 6.0, 3, (1.0, 0.2)))[..., None]  # brushed along
    return grime(specks(img, seed, 400, (0.5, 0.48, 0.44)), seed, dust, 0.15)


def _exit(lit):
    img = canvas((0.93, 0.93, 0.9))
    letters = text_mask('EXIT', 0.56, 0.5, 0.5, xscale=0.5)
    arrow = text_mask('<', 0.17, 0.5, 0.42, xscale=0.5)
    green = (0.18, 0.95, 0.38) if lit else (0.16, 0.32, 0.2)
    if lit:
        img = mix(img, np.clip(blur(letters + arrow, 10) * 0.8, 0, 1), (0.62, 0.97, 0.7))
    img = mix(img, np.clip(letters + arrow, 0, 1), green)
    img = mix(img, 1 - box_mask(0.03, 0.06, 0.97, 0.94, 0.02), (0.75, 0.75, 0.72))
    return grime(img, 13 + lit, 0.05, 0.15)


def _fire():
    img = canvas((0.74, 0.08, 0.06))
    img = mix(img, text_mask('FIRE', 0.5, 0.17, 0.11, xscale=0.75), (0.97, 0.95, 0.9))
    img = mix(img, box_mask(0.18, 0.42, 0.82, 0.58, 0.03), (0.95, 0.94, 0.9))
    img = mix(img, text_mask('PULL', 0.5, 0.5, 0.07, xscale=0.75), (0.74, 0.08, 0.06))
    img = mix(img, text_mask('DOWN', 0.5, 0.8, 0.07, xscale=0.75), (0.97, 0.95, 0.9))
    return grime(img, 14, 0.08, 0.25)


def _thermostat():
    img = canvas((0.86, 0.82, 0.72))
    img = mix(img, box_mask(0.18, 0.2, 0.62, 0.8, 0.03), (0.42, 0.47, 0.38))
    img = mix(img, text_mask('72', 0.4, 0.5, 0.36, xscale=0.66), (0.12, 0.14, 0.11))
    for cy in (0.33, 0.67):
        img = mix(img, disc_mask(0.8, cy, 0.07, 0.66), (0.7, 0.66, 0.57))
    return grime(img, 15, 0.08, 0.25)


def _wood(seed):
    """Office door veneer: long grain up the door, scuffs low down."""
    grain = fbm(seed, 2.0, 5, (0.08, 6.0))
    fine = fbm(seed + 7, 8.0, 3, (0.05, 8.0))
    base = np.array((0.60, 0.43, 0.27), np.float32)
    img = base * (0.82 + 0.3 * grain[..., None] + 0.08 * fine[..., None])
    scuff = blur((fbm(seed + 3, 12.0, 2) > 0.62).astype(np.float32), 2) * np.clip((YY - 0.82) / 0.18, 0, 1)
    img = mix(img, scuff * 0.5, (0.3, 0.22, 0.15))
    return grime(img, seed, 0.06, 0.15)


def _plaque(text):
    img = canvas((0.1, 0.1, 0.1))
    img = mix(img, 1 - box_mask(0.04, 0.1, 0.96, 0.9, 0.03), (0.55, 0.55, 0.53))
    img = mix(img, text_mask(text, 0.5, 0.5, 0.42, xscale=0.42), (0.92, 0.92, 0.88))
    return img


def _paper(seed):
    rng = np.random.default_rng(seed)
    img = canvas((0.93, 0.92, 0.88))
    img = mix(img, box_mask(0.1, 0.07, 0.6, 0.1), (0.35, 0.35, 0.37))
    y = 0.16
    while y < 0.9:
        if rng.random() < 0.15:
            y += 0.04
            continue
        img = mix(img, box_mask(0.1, y, 0.1 + rng.uniform(0.4, 0.8), y + 0.012), (0.48, 0.48, 0.5))
        y += 0.035
    if rng.random() < 0.6:  # a coffee ring
        cx, cy = rng.uniform(0.3, 0.7), rng.uniform(0.3, 0.7)
        ring = disc_mask(cx, cy, 0.12) - disc_mask(cx, cy, 0.105)
        img = mix(img, blur(ring, 1) * 0.6, (0.55, 0.38, 0.2))
    img = img * (1 - 0.06 * fbm(seed, 3.0, 3))[..., None]
    return img


def _wet_floor():
    img = canvas((0.95, 0.78, 0.08))
    img = mix(img, box_mask(0.0, 0.08, 1.0, 0.24), (0.06, 0.06, 0.05))
    img = mix(img, text_mask('CAUTION', 0.5, 0.16, 0.09, xscale=1.6), (0.95, 0.78, 0.08))
    # the warning triangle and the falling figure
    tri = np.clip(0.5 - (np.maximum(np.abs(XX - 0.5) * 1.15 - (YY - 0.33) * 0.66, 0.62 - YY) * 150), 0, 1)
    inner = np.clip(0.5 - (np.maximum(np.abs(XX - 0.5) * 1.15 - (YY - 0.37) * 0.66, 0.59 - YY) * 150), 0, 1)
    img = mix(img, tri - inner, (0.06, 0.06, 0.05))
    fig = disc_mask(0.47, 0.44, 0.022, 0.5) + box_mask(0.46, 0.47, 0.5, 0.53) + \
        box_mask(0.41, 0.48, 0.47, 0.5) + box_mask(0.5, 0.53, 0.56, 0.555) + box_mask(0.44, 0.53, 0.47, 0.585)
    img = mix(img, np.clip(fig, 0, 1), (0.06, 0.06, 0.05))
    img = mix(img, text_mask('WET', 0.5, 0.72, 0.07, xscale=1.6), (0.06, 0.06, 0.05))
    img = mix(img, text_mask('FLOOR', 0.5, 0.82, 0.07, xscale=1.6), (0.06, 0.06, 0.05))
    return grime(img, 16, 0.1, 0.2)


def _fabric(seed, rgb):
    weave = 0.5 + 0.5 * np.sin(XX * 900) * np.sin(YY * 900)
    img = canvas(rgb) * (0.9 + 0.1 * weave[..., None]) * (0.92 + 0.16 * fbm(seed, 5.0, 3)[..., None])
    return img


def _paper_back(seed):
    img = canvas((0.80, 0.76, 0.62))
    glue = blur((fbm(seed, 6.0, 3, (1.0, 0.3)) > 0.55).astype(np.float32), 3)
    img = mix(img, glue * 0.5, (0.66, 0.6, 0.45))
    return grime(img, seed, 0.1, 0.0)


def _plaster(seed):
    img = canvas((0.80, 0.78, 0.71))
    glue = blur((fbm(seed, 4.0, 4, (1.0, 0.4)) > 0.52).astype(np.float32), 4)
    img = mix(img, glue * 0.45, (0.70, 0.62, 0.42))
    img = specks(img, seed, 1500, (0.55, 0.5, 0.42))
    return grime(img, seed, 0.1, 0.25)


def _rusty(seed, rgb):
    img = _metal(seed, rgb, 0.1)
    rust = blur((fbm(seed + 5, 5.0, 4, (0.3, 1.0)) > 0.6).astype(np.float32), 3)
    return mix(img, rust * 0.7, (0.42, 0.25, 0.12))


def _insulation(seed):
    fluff = fbm(seed, 10.0, 5)
    img = np.array((0.55, 0.47, 0.32), np.float32) * (0.45 + 0.6 * fluff[..., None])
    return img


def paint(atlas):
    """The fixtures' pictures, into the atlas (once)."""
    def put(key, img):
        if not atlas.has(key):
            atlas.put(key, img[::-1])  # Blender's row 0 is the bottom
    put('outlet', _outlet())
    put('switch', _switch())
    put('metal_white', _metal(21))
    put('metal_silver', _metal(22, (0.74, 0.74, 0.75), 0.05))
    put('metal_grey', _rusty(23, (0.56, 0.57, 0.56)))
    put('frame_paint', _metal(24, (0.74, 0.72, 0.66), 0.08))
    put('exit_lit', _exit(True))
    put('exit_dead', _exit(False))
    put('fire', _fire())
    put('thermostat', _thermostat())
    put('wood', _wood(25))
    for text in PLAQUES:
        put(('plaque', text), _plaque(text))
    put('paper0', _paper(26))
    put('paper1', _paper(27))
    put('paper2', _paper(28))
    put('wet_floor', _wet_floor())
    put('fabric', _fabric(29, (0.2, 0.21, 0.25)))
    put('paper_back', _paper_back(30))
    put('plaster', _plaster(31))
    put('insulation', _insulation(32))
    put('duct', _metal(33, (0.66, 0.66, 0.64), 0.2))
    for rgb in (IVORY, METAL_WHITE, (0.08, 0.075, 0.07), (0.07, 0.07, 0.075), (0.93, 0.92, 0.88),
                (0.95, 0.78, 0.08), (0.62, 0.6, 0.55), (0.74, 0.08, 0.06), (0.86, 0.82, 0.72), (0.12, 0.12, 0.12)):
        atlas.colour(rgb)


PLAQUES = ('017', 'B-4', 'STAFF', '???', '0', 'EXIT')

# ---------------------------------------------------------------------------------------------------------------
# geometry, in a fixture's own frame: x along the wall, y out of it (into the room), z up


class Shape:
    """A fixture's faces: (points, (u, v) per point in its picture, picture key, material)."""

    def __init__(self):
        self.faces = []

    def face(self, pts, uvs, key, material=0, out=None):
        """out: the way the face should look (its points are turned round if they wind the other way)."""
        pts, uvs = [Vector(p) for p in pts], list(uvs)
        if out is not None:
            n = Vector()
            for i in range(len(pts)):  # Newell's normal: right for any flat polygon
                a, b = pts[i], pts[(i + 1) % len(pts)]
                n += Vector(((a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y)))
            if n.dot(Vector(out)) < 0:
                pts, uvs = pts[::-1], uvs[::-1]
        self.faces.append((pts, uvs, key, material))

    def quad(self, a, b, c, d, key, uvs=((0, 0), (1, 0), (1, 1), (0, 1)), material=0, out=None):
        self.face((a, b, c, d), uvs, key, material, out)

    def box(self, lo, hi, side, front=None, bevel=0.0, axis='y', skip=()):
        """An axis-aligned box. front: the picture on its +axis face (the whole face, picture v up the face);
        bevel: that face inset by this much, the ring slanting back to the sides."""
        x0, y0, z0 = lo
        x1, y1, z1 = hi
        P = lambda x, y, z: Vector((x, y, z))
        faces = {
            '-x': ((x0, y1, z0), (x0, y0, z0), (x0, y0, z1), (x0, y1, z1)),
            '+x': ((x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)),
            '-y': ((x1, y0, z0), (x0, y0, z0), (x0, y0, z1), (x1, y0, z1)),
            '+y': ((x0, y1, z0), (x1, y1, z0), (x1, y1, z1), (x0, y1, z1)),
            '-z': ((x0, y1, z0), (x0, y0, z0), (x1, y0, z0), (x1, y1, z0)),
            '+z': ((x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)),
        }
        front_face = '+' + axis
        centre = (Vector(lo) + Vector(hi)) / 2
        for name, pts in faces.items():
            if name in skip:
                continue
            out = Vector([0, 0, 0])
            out['xyz'.index(name[1])] = 1.0 if name[0] == '+' else -1.0
            if name != front_face or front is None:
                self.face(pts, ((0.5, 0.5),) * 4, side, out=out)
                continue
            if bevel <= 0:
                self.face(pts, _front_uv(pts, lo, hi, axis), front, out=out)
                continue
            # the front inset by `bevel` (pulled back by it too), a slanted ring round it
            inner = [_inset(Vector(p), lo, hi, axis, bevel) for p in pts]
            self.face(inner, _front_uv(inner, lo, hi, axis), front, out=out)
            for i in range(4):
                a, b = Vector(pts[i]), Vector(pts[(i + 1) % 4])
                ia, ib = inner[i], inner[(i + 1) % 4]
                mid = (a + b) / 2
                side_out = (mid - centre)
                side_out['xyz'.index(axis)] = 0.0
                self.face((a, b, ib, ia), _front_uv((a, b, ib, ia), lo, hi, axis), front,
                          out=side_out.normalized() + out * 0.5)

    def tube(self, a, b, r, key, sides=10, caps=True):
        a, b = Vector(a), Vector(b)
        d = (b - a).normalized()
        u = d.orthogonal().normalized()
        v = d.cross(u)
        ring = [u * math.cos(2 * math.pi * i / sides) * r + v * math.sin(2 * math.pi * i / sides) * r
                for i in range(sides)]
        for i in range(sides):
            j = (i + 1) % sides
            self.face((a + ring[i], a + ring[j], b + ring[j], b + ring[i]),
                      ((i / sides, 0), ((i + 1) / sides, 0), ((i + 1) / sides, 1), (i / sides, 1)), key,
                      out=ring[i] + ring[j])
        if caps:
            self.face([b + ring[i] for i in range(sides)], [(0.5, 0.5)] * sides, key, out=d)
            self.face([a + ring[i] for i in range(sides)], [(0.5, 0.5)] * sides, key, out=-d)

    def transformed(self, m):
        out = Shape()
        for pts, uvs, key, mat in self.faces:
            out.faces.append(([m @ p for p in pts], uvs, key, mat))
        return out

    def extend(self, other):
        self.faces += other.faces
        return self


def _front_uv(pts, lo, hi, axis):
    """Picture coordinates on a face looking along +axis: u across (x, or y for an x face), v up (z, or y for a
    z face)."""
    out = []
    for p in pts:
        p = Vector(p)
        if axis == 'y':
            u, v = (p.x - lo[0]) / (hi[0] - lo[0]), (p.z - lo[2]) / (hi[2] - lo[2])
        elif axis == 'z':
            u, v = (p.x - lo[0]) / (hi[0] - lo[0]), (p.y - lo[1]) / (hi[1] - lo[1])
        else:
            u, v = (p.y - lo[1]) / (hi[1] - lo[1]), (p.z - lo[2]) / (hi[2] - lo[2])
        out.append((u, v))
    return out


def _inset(p, lo, hi, axis, bevel):
    i = 'xyz'.index(axis)
    q = p.copy()
    for k in range(3):
        if k == i:
            q[k] -= bevel
        else:
            mid = (lo[k] + hi[k]) / 2
            q[k] += bevel if q[k] < mid else -bevel
    return q


def plate(w, h, d, front, side=IVORY, bevel=0.08):
    """A wall plate: w wide, h tall, d out from the wall, its picture on the front."""
    s = Shape()
    s.box((-w / 2, 0.0, -h / 2), (w / 2, d, h / 2), side, front, bevel, skip=('-y',))
    return s


def outlet(rng):
    return plate(0.07 * M, 0.115 * M, 0.12, 'outlet'), 0.35 * M


def switch(rng):
    s = plate(0.07 * M, 0.115 * M, 0.12, 'switch')
    up = rng.random() < 0.5
    tilt = 0.25 if up else -0.25
    s.box((-0.12, 0.1, -0.22 + tilt * 0.3), (0.12, 0.45, 0.22 + tilt * 0.3), IVORY)  # the toggle
    return s, 1.2 * M


def fire_alarm(rng):
    s = Shape()
    w, h, d = 0.12 * M, 0.16 * M, 0.06 * M
    s.box((-w / 2, 0.0, -h / 2), (w / 2, d, h / 2), (0.74, 0.08, 0.06), 'fire', 0.08, skip=('-y',))
    s.box((-w * 0.3, d, -0.25), (w * 0.3, d + 0.35, 0.25), (0.93, 0.92, 0.88))  # the pull handle
    return s, 1.2 * M


def thermostat(rng):
    s = Shape()
    w, h, d = 0.13 * M, 0.09 * M, 0.03 * M
    s.box((-w / 2, 0.0, -h / 2), (w / 2, d, h / 2), (0.86, 0.82, 0.72), 'thermostat', 0.12, skip=('-y',))
    return s, 1.5 * M


def vent(rng):
    """A return-air grille near the ceiling: frame, dark inside, slats angled down."""
    s = Shape()
    w, h = 0.62 * M, 0.32 * M
    f = 0.5
    s.box((-w / 2, 0.0, -h / 2), (-w / 2 + f, 0.35, h / 2), 'metal_white')
    s.box((w / 2 - f, 0.0, -h / 2), (w / 2, 0.35, h / 2), 'metal_white')
    s.box((-w / 2, 0.0, h / 2 - f), (w / 2, 0.35, h / 2), 'metal_white')
    s.box((-w / 2, 0.0, -h / 2), (w / 2, 0.35, -h / 2 + f), 'metal_white')
    s.quad((-w / 2 + f, 0.02, -h / 2 + f), (w / 2 - f, 0.02, -h / 2 + f), (w / 2 - f, 0.02, h / 2 - f),
           (-w / 2 + f, 0.02, h / 2 - f), (0.08, 0.075, 0.07), out=(0, 1, 0))
    n = 7
    for i in range(n):
        z = -h / 2 + f + (h - 2 * f) * (i + 0.5) / n
        slat = Shape()
        slat.box((-w / 2 + f, -0.03, -0.32), (w / 2 - f, 0.03, 0.32), 'metal_white')
        s.extend(slat.transformed(Matrix.Translation((0, 0.18, z)) @ Matrix.Rotation(math.radians(-40), 4, 'X')))
    return s, CEIL - 0.25 * M


def exit_sign(rng):
    lit = rng.random() < 0.75
    s = Shape()
    w, h, d = 0.42 * M, 0.24 * M, 0.08 * M
    s.box((-w / 2, 0.0, -h / 2), (w / 2, d, h / 2), (0.86, 0.86, 0.83), 'exit_lit' if lit else 'exit_dead', 0.1,
          skip=('-y',))
    return s, 2.45 * M, lit


def door(rng):
    """A locked office door in its frame, standing on the floor (z 0), with a lever handle and a plaque."""
    s = Shape()
    w, h = 0.9 * M, 2.1 * M
    c, out = 0.07 * M, 0.06 * M  # casing width, how far it stands out of the wall
    s.box((-w / 2 - c, 0.0, 0.0), (-w / 2, out, h + c), 'frame_paint', None)
    s.box((w / 2, 0.0, 0.0), (w / 2 + c, out, h + c), 'frame_paint', None)
    s.box((-w / 2, 0.0, h), (w / 2, out, h + c), 'frame_paint', None)
    slab = out * 0.45
    s.box((-w / 2, 0.0, 0.0), (w / 2, slab, h), (0.6, 0.43, 0.27), 'wood', 0.0, skip=('-y',))
    hx, hz = w / 2 - 0.09 * M, 1.0 * M
    s.tube((hx, slab, hz), (hx, slab + 0.35, hz), 0.55, 'metal_silver', 12)
    s.box((hx - 2.3, slab + 0.3, hz - 0.2), (hx + 0.2, slab + 0.65, hz + 0.2), 'metal_silver')
    s.box((-w / 2 + 0.2, slab, 0.2), (w / 2 - 0.2, slab + 0.06, 0.2 * M), 'metal_silver')  # kick plate
    text = rng.choice(PLAQUES)
    s.box((-1.8, slab, 1.55 * M - 0.7), (1.8, slab + 0.12, 1.55 * M + 0.7), (0.12, 0.12, 0.12), ('plaque', text))
    return s, 0.0, text


def pipes(length, rng):
    """A pipe and a conduit along the wall under the ceiling, clamped, the conduit dropping into a junction box
    at one end. z 0 is the ceiling."""
    s = Shape()
    half = length / 2
    s.tube((-half, 1.9, -4.5), (half, 1.9, -4.5), 0.85, 'metal_grey', 12)
    s.tube((-half, 0.9, -7.2), (half, 0.9, -7.2), 0.45, 'metal_grey', 8)
    x = -half + 4.0
    while x < half - 2.0:
        s.box((x - 0.35, 0.0, -5.6), (x + 0.35, 2.9, -3.4), (0.62, 0.6, 0.55))
        s.box((x - 0.3, 0.0, -7.9), (x + 0.3, 1.6, -6.5), (0.62, 0.6, 0.55))
        x += 16.0
    end = half - 1.0 if rng.random() < 0.5 else -half + 1.0
    drop = rng.uniform(14.0, 24.0)
    s.tube((end, 0.9, -7.2), (end, 0.9, -7.2 - drop), 0.45, 'metal_grey', 8)
    s.box((end - 2.0, 0.0, -7.2 - drop - 3.6), (end + 2.0, 1.4, -7.2 - drop), 'metal_grey', None)
    s.box((end - 1.6, 1.4, -7.2 - drop - 3.2), (end + 1.6, 1.5, -7.2 - drop - 0.4), (0.62, 0.6, 0.55))
    return s


def papers(rng):
    """A few sheets dropped on the carpet. z 0 is the floor."""
    s = Shape()
    w, h = 0.216 * M, 0.279 * M
    for i in range(rng.randint(2, 6)):
        a = rng.uniform(0, 2 * math.pi)
        at = Vector((rng.uniform(-6, 6), rng.uniform(-6, 6), 0.05 + 0.02 * i))
        m = Matrix.Translation(at) @ Matrix.Rotation(a, 4, 'Z')
        curl = rng.uniform(0.0, 0.5)
        pts = [m @ Vector(p) for p in ((-w / 2, -h / 2, 0), (w / 2, -h / 2, 0), (w / 2, h / 2, curl),
                                       (-w / 2, h / 2, curl))]
        s.face(pts, ((0, 0), (1, 0), (1, 1), (0, 1)), f'paper{rng.randint(0, 2)}', out=(0, 0, 1))
    return s


def wet_floor(rng):
    """A yellow A-frame CAUTION sign. z 0 is the floor."""
    s = Shape()
    w, h, t = 0.3 * M, 0.62 * M, 0.35
    lean = math.atan2(0.11 * M, h)
    for side in (1, -1):
        panel = Shape()
        panel.box((-w / 2, 0.0, 0.0), (w / 2, t, h / math.cos(lean)), (0.95, 0.78, 0.08), 'wet_floor', 0.06)
        # the panel's picture side out, leaning in to meet the other at the top
        m = Matrix.Translation((0, side * 0.11 * M, 0)) @ Matrix.Rotation(side * lean, 4, "X")
        if side < 0:
            m = m @ Matrix.Rotation(math.pi, 4, 'Z')
        s.extend(panel.transformed(m))
    s.box((-w / 2 - 0.2, -0.45, h - 0.4), (w / 2 + 0.2, 0.45, h + 0.3), (0.95, 0.78, 0.08))
    return s


def chair(rng):
    """An office chair: five-spoke base on casters, gas lift, padded seat and back. Faces -y (its back to +y). z 0
    is the floor."""
    s = Shape()
    black, fab = (0.07, 0.07, 0.075), 'fabric'
    for i in range(5):
        a = 2 * math.pi * i / 5 + 0.3
        d = Vector((math.cos(a), math.sin(a), 0))
        s.tube(Vector((0, 0, 1.6)), d * 5.2 + Vector((0, 0, 1.2)), 0.42, black, 6)
        s.box(tuple(d * 5.2 + Vector((-0.45, -0.45, 0.0))), tuple(d * 5.2 + Vector((0.45, 0.45, 1.0))), black)
    s.tube((0, 0, 1.2), (0, 0, 7.2), 0.55, 'metal_silver', 10)
    s.box((-1.4, -1.4, 7.0), (1.4, 1.4, 7.6), black)
    s.box((-4.6, -4.4, 7.6), (4.6, 4.6, 9.4), black, fab, 0.4, axis='z')
    s.box((-0.6, 3.6, 7.6), (0.6, 4.4, 12.0), black)
    s.box((-4.3, 3.8, 11.0), (4.3, 5.2, 20.0), black, None)
    s.box((-4.0, 3.6, 11.3), (4.0, 3.8, 19.7), fab)  # the back's padded front (faces the seat)
    return s


def peeling(rng, piece, pose):
    """A strip of wallpaper come away from the wall, curling out at its foot, the plaster bare behind it. z 0 is
    the ceiling; its front draws as the wall's own paper (UVs in the wall's world units, as make_rooms gives)."""
    s = Shape()
    w = rng.uniform(7.0, 11.0)
    length = rng.uniform(16.0, 30.0)
    s.quad((-w / 2, 0.04, -length * 0.85), (w / 2, 0.04, -length * 0.85), (w / 2, 0.04, -0.8), (-w / 2, 0.04, -0.8),
           'plaster', out=(0, 1, 0))
    rows, cols = 10, 4
    curl = rng.uniform(4.0, 8.0)
    twist = rng.uniform(-0.4, 0.4)
    grid = []
    for r in range(rows + 1):
        t = r / rows
        row = []
        for c in range(cols + 1):
            x = -w / 2 + w * c / cols
            z = -0.6 - length * t
            y = 0.1 + curl * t ** 2.2 * (1.0 + twist * (x / w))
            z += curl * 0.35 * t ** 3  # it curls up and out at the foot
            row.append(Vector((x, y, z)))
        grid.append(row)
    to_world = pose
    for r in range(rows):
        for c in range(cols):
            a, b, cc, d = grid[r + 1][c], grid[r + 1][c + 1], grid[r][c + 1], grid[r][c]
            wpts = [to_world @ p for p in (a, b, cc, d)]
            s.face((a, b, cc, d), [_wall_uv(p, pose) for p in wpts], None, material=1, out=(0, 1, 0))
            s.face((a, b, cc, d), [((c + i) / cols, 1 - (r + j) / rows) for i, j in ((0, 1), (1, 1), (1, 0), (0, 0))],
                   'paper_back', out=(0, -1, 0))
    return s


def _wall_uv(p, pose):
    """make_rooms' wallpaper UVs at the world point p on a wall facing pose's y axis."""
    n = pose.to_3x3() @ Vector((0, 1, 0))
    gx, gy, gz = p.x, p.z, -p.y
    along = gz if abs(n.x) >= abs(n.y) else gx
    return along / WALL_PERIOD, (CEIL - gy) / WALL_PERIOD


# ---------------------------------------------------------------------------------------------------------------
# placing


def wall_frame(point, n, z):
    """The 4x4 from a fixture's own frame (x along, y out, z up) to the wall at point, facing n, z up."""
    t = Vector((n.y, -n.x, 0.0))
    m = Matrix.Identity(4)
    for i in range(3):
        m[i][0], m[i][1], m[i][2] = t[i], n[i], (0, 0, 1)[i]
    m.translation = Vector((point.x, point.y, z))
    return m


def flat_wall(piece, point, n, half, z0, z1, clear=4.0):
    """Whether the wall at point (facing n) is flat and unbroken from -half to +half along it and z0 to z1 up,
    with nothing standing out of it within `clear` in front."""
    walls = piece['walls']
    t = Vector((n.y, -n.x, 0.0))
    for a in (-half, -half * 0.5, 0.0, half * 0.5, half):
        for z in (z0, (z0 + z1) / 2, z1):
            p = Vector((point.x, point.y, z)) + t * a
            hit = walls.ray_cast(p + n * 1.5, -n, 3.0)
            if hit[0] is None or abs(hit[3] - 1.5) > 0.35 or abs(Vector((hit[1].x, hit[1].y, 0)).normalized().dot(n)) < 0.97:
                return False
            if walls.ray_cast(p + n * 0.3, n, clear)[0] is not None:
                return False
            if abs(p.x) > props.EDGE + 4 or abs(p.y) > props.EDGE + 4:
                return False
    return True


def wall_spots(piece, floor, rng, count, half, z0, z1, tries=60):
    """Up to `count` (point, n) on flat walls fitting a fixture `half` wide each way, z0..z1 above the floor."""
    out = []
    zf = piece['floor']
    used = piece.setdefault('wall_used', [])
    for _ in range(tries):
        if len(out) >= count or not floor:
            break
        at = rng.choice(floor)
        w = props.wall_at(piece, at, zf + (z0 + z1) / 2, 30.0)
        if w is None:
            continue
        point, n, _ = w
        # slide along the wall a little so fixtures don't sit on the floor grid's points
        point = point + Vector((n.y, -n.x, 0.0)) * rng.uniform(-6.0, 6.0)
        if any((point - p).length < 2 * half + 6.0 for p, _ in out + used):
            continue
        if not flat_wall(piece, point, n, half, zf + z0, zf + z1):
            continue
        out.append((point, n))
    used += out
    return out


def finish(shape, pose, piece, atlas, near_wall=True):
    """The shape's faces with atlas UVs and baked light, for props.add_mesh: (faces, materials)."""
    out = []
    turn = pose.to_3x3()
    for pts, uvs, key, mat in shape.faces:
        if len(pts) < 3:
            continue
        wp = [pose @ p for p in pts]
        n = (wp[1] - wp[0]).cross(wp[2] - wp[0])
        if n.length < 1e-9 and len(wp) > 3:
            n = (wp[2] - wp[0]).cross(wp[3] - wp[0])
        if n.length < 1e-9:
            continue
        n.normalize()
        if mat == 1:
            tuv = uvs  # the wall's own paper: world UVs as they are (Repeat)
        else:
            if isinstance(key, tuple) and len(key) == 3 and all(isinstance(c, (int, float)) for c in key):
                key = atlas.colour(key)  # a flat colour
            tuv = [atlas.uv(key, u, v) for u, v in uvs]
        cols = [props.lit(n, q.z, piece, math.exp(-max(p.y, 0.0) / 0.6) * 0.5 if near_wall else 0.0)
                for p, q in zip(pts, wp)]
        out.append((pts, tuv, cols, mat))
    return out, [props.TEXTURE, WALLPAPER]


def ceiling_tiles(piece, rng, count):
    """Up to `count` whole ceiling tiles' centres (Blender x, y) not yet broken, stained or used."""
    taken = piece.setdefault('tiles_used', set())
    cands = [t for t in piece.get('free_tiles', []) if t not in taken and max(abs(t[0]), abs(t[1])) <= 70]
    rng.shuffle(cands)
    out = cands[:count]
    taken.update(out)
    return out


def diffuser():
    """A square ceiling diffuser filling one tile: stepped rings, dark between. z 0 is the ceiling, it hangs
    below."""
    s = Shape()
    h = 10.0
    steps = ((h - 0.3, 0.05), (h - 2.6, 0.45), (h - 4.6, 0.85), (h - 6.4, 1.2))
    for i, (r, z) in enumerate(steps):
        ri = steps[i + 1][0] if i + 1 < len(steps) else 1.6
        down = -z - 0.25
        for k in range(4):
            m = Matrix.Rotation(math.pi / 2 * k, 4, 'Z')
            pts = [m @ Vector(p) for p in ((-r, -r, -z), (r, -r, -z), (ri + 0.6, -ri - 0.6, down),
                                          (-ri - 0.6, -ri - 0.6, down))]
            s.face(pts, ((0, 0), (1, 0), (1, 1), (0, 1)), 'metal_white', out=(0, 0, -1))
    s.quad((-1.6, -1.6, -1.4), (-1.6, 1.6, -1.4), (1.6, 1.6, -1.4), (1.6, -1.6, -1.4), 'metal_white', out=(0, 0, -1))
    s.quad((-h, -h, -0.02), (-h, h, -0.02), (h, h, -0.02), (h, -h, -0.02), (0.08, 0.075, 0.07), out=(0, 0, -1))
    return s


def fixtures(name, piece, floor, atlas):
    """[(object name, faces, materials, 4x4 world pose, what)] for the room piece `name`. floor: points on its
    floor."""
    rng = random.Random(zlib.crc32(name.encode()) ^ 0x5EED)
    zf, top = piece['floor'], piece['top']
    room = top - zf
    floor = [p for p in floor if abs(p.x) < 72 and abs(p.y) < 72]
    if not floor or piece['walls'] is None:
        return []
    made = []

    def add(shape, pose, what, near_wall=True):
        faces, mats = finish(shape, pose, piece, atlas, near_wall)
        made.append((f'{PREFIX}{len(made)}', faces, mats, pose, what))

    def on_wall(maker, count, half, height):
        for point, n in wall_spots(piece, floor, rng, count, half, height[0], height[1]):
            res = maker(rng)
            shape, z = res[0], res[1]
            pose = wall_frame(point, n, zf + z if maker is not vent else top - (CEIL - z))
            add(shape, pose, maker.__name__ + (f' {res[2]}' if len(res) > 2 else ''))

    on_wall(door, 1 if rng.random() < 0.55 else 0, 11.0, (0.5, 39.0))
    on_wall(outlet, rng.randint(1, 3), 1.2, (5.0, 7.5))
    on_wall(switch, rng.randint(0, 2), 1.2, (20.5, 23.0))
    on_wall(fire_alarm, 1 if rng.random() < 0.35 else 0, 1.6, (19.5, 24.0))
    on_wall(thermostat, 1 if rng.random() < 0.3 else 0, 1.6, (26.0, 28.5))
    on_wall(vent, rng.randint(0, 2), 6.0, (room - 7.5, room - 1.5))
    if room > 50:
        on_wall(exit_sign, 1 if rng.random() < 0.4 else 0, 4.2, (41.0, 47.0))
    # pipes along a long flat run of wall, just under the ceiling
    if rng.random() < 0.45:
        for length in (60.0, 44.0, 30.0):
            spots = wall_spots(piece, floor, rng, 1, length / 2, room - 36.0, room - 1.0, tries=30)
            if spots:
                point, n = spots[0]
                add(pipes(length, rng), wall_frame(point, n, top), 'pipes')
                break
    # wallpaper coming away from the plaster
    for point, n in wall_spots(piece, floor, rng, rng.randint(0, 2), 6.0, room - 32.0, room - 1.0):
        pose = wall_frame(point, n, top)
        add(peeling(rng, piece, pose), pose, 'peeling wallpaper')
    # the ceiling: diffusers in tiles that aren't panels
    for x, y in ceiling_tiles(piece, rng, rng.randint(0, 2)):
        pose = Matrix.Translation(Vector((x, y, top)))
        add(diffuser(), pose, 'diffuser', near_wall=False)
    # on the carpet
    for _ in range(rng.randint(0, 2)):
        at = rng.choice(floor)
        pose = Matrix.Translation(Vector((at.x, at.y, zf))) @ Matrix.Rotation(rng.uniform(0, 2 * math.pi), 4, 'Z')
        add(papers(rng), pose, 'papers', near_wall=False)
    if rng.random() < 0.3:
        at = rng.choice(floor)
        pose = Matrix.Translation(Vector((at.x, at.y, zf))) @ Matrix.Rotation(rng.uniform(0, 2 * math.pi), 4, 'Z')
        add(wet_floor(rng), pose, 'wet floor sign', near_wall=False)
    if rng.random() < 0.35:
        spots = wall_spots(piece, floor, rng, 1, 5.0, 2.0, 20.0)
        if spots:
            point, n = spots[0]
            # facing the wall, a little way out from it, slightly turned
            yaw = math.atan2(n.y, n.x) + math.pi / 2 + rng.uniform(-0.35, 0.35)
            at = point + n * rng.uniform(7.0, 12.0)
            pose = Matrix.Translation(Vector((at.x, at.y, zf))) @ Matrix.Rotation(yaw, 4, 'Z')
            tipped = rng.random() < 0.2
            if tipped:
                pose = pose @ Matrix.Translation((0, 0, 4.6)) @ Matrix.Rotation(math.radians(85), 4, 'X')
            add(chair(rng), pose, 'office chair' + (' tipped' if tipped else ''), near_wall=False)
    return made
