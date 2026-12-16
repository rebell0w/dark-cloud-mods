"""A chicken sculpted from scratch on its frame (bird_rig.py), as the Companions' pets are (pet_shapes.py: smooth
shapes melted together, meshed by surface nets, each point painted): a red rooster with a pointed comb and arched
sickle tail, and a hen (brown, or white with the 'white' variant). The cape, saddle, wings and tail are made of single
feathers laid over the body; the paint is soft strokes along them in the muted colours of the game's own cat.

usage: python bird_shapes.py <frame.json> <out.npz> [variant]
out.npz: points (game space, posed as the frame), triangles, colour (sRGB 0..1 a point).
bird_write.py imports parts() to weigh the final points to their bones.
"""
import math
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), 'Companions of Terra', 'tools'))
from pet_shapes import (Ball, Cone, Egg, Frame, Part, Squash, field, onto_surface, smooth, ss,  # noqa: E402
                        surface_nets, tag_distances, unit, vnoise)

X = np.array([1.0, 0, 0])


def pitch(deg):
    """Egg axes turned about x: + lifts the front (its z) up."""
    a = math.radians(deg)
    c, s = math.cos(a), math.sin(a)
    return np.array([[1, 0, 0], [0, c, s], [0, -s, c]], float)


def yaw(deg):
    a = math.radians(deg)
    c, s = math.cos(a), math.sin(a)
    return np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]], float)


def blade(a, b, ra, rb, thin=0.3, normal=X):
    """A feather or comb: a round cone pressed flat across `normal`."""
    return Squash(Cone(a, b, ra, rb), (np.asarray(a, float) + b) / 2, normal, thin)


def feather(add, a, b, wide, tag, bones, normal, thin=0.34, k=0.05, root=0.75, tip=0.16):
    """One feather from a to its tip b (tip: how broad it ends), lying flat across `normal`: fullest a third of the way down."""
    a, b = np.asarray(a, float), np.asarray(b, float)
    mid = a + (b - a) * 0.4
    for q in (Part(blade(a, mid, wide * root, wide, thin, normal), tag, bones, k), Part(blade(mid, b, wide, wide * tip, thin, normal), tag, bones, k)):
        q.feather = (a, b, wide)
        add(q)


def cape(fr, add, rows, centre, bones):
    """The neck's long feathers, falling round it over the shoulders: rows of (count, from height, from radius, to
    height, to radius x, to radius z, width, turn)."""
    K, H = fr.J('kao'), fr.J('kuti')
    for count, y0, r0, y1, rx, rz, wide, turn in rows:
        at = K + (H - K) * (y0 - K[1]) / (H[1] - K[1])
        for i in range(count):
            a = 2 * math.pi * (i + turn) / count
            out = np.array([math.sin(a), 0, math.cos(a)])
            front = 0.5 + 0.5 * math.cos(a)
            tip = np.array([rx * out[0], y1 - 0.12 * front + 0.07 * math.sin(i * 2.3), centre + rz * out[2]])
            feather(add, np.array([at[0], y0, at[2]]) + out * r0, tip, wide, 'hackle', bones, out + [0, 0.55, 0])


def feet(fr, add, s, length, spur, thick=1.0):
    """Three toes forward, one back, each with a claw; the shank's spur on a rooster."""
    side = 'hidari' if s > 0 else 'migi'
    B = fr.J('toe_' + side)
    base = np.array([B[0], 0.12, B[2]])
    for ang, ln in ((-28, 0.88), (0, 1.0), (28, 0.86)):
        d = yaw(ang * s) @ np.array([0, 0, 1.0])
        tip = base + d * length * ln + [0, -0.03, 0]
        add(Part(Cone(base + [0, 0.04, 0], tip, 0.12 * thick, 0.075 * thick), 'leg', ['toe_' + side], 0.05))
        add(Part(Cone(tip, tip + d * 0.17 + [0, -0.04, 0], 0.06 * thick, 0.02), 'claw', ['toe_' + side], 0.02))
    d = yaw(-15 * s) @ np.array([0, 0, -1.0])
    tip = base + d * length * 0.45 + [0, 0.02, 0]
    add(Part(Cone(base + [0, 0.06, 0], tip, 0.11 * thick, 0.065 * thick), 'leg', ['toe_' + side], 0.05))
    add(Part(Cone(tip, tip + d * 0.14 + [0, -0.03, 0], 0.055, 0.015), 'claw', ['toe_' + side], 0.02))
    if spur:
        H, T = fr.J('foot_' + side), fr.J('toe_' + side)
        at = H + (T - H) * 0.68
        tip = at + np.array([-0.1 * s, 0.06, -0.38])
        add(Part(Cone(at + [0, 0, -0.06], tip, 0.075, 0.02), 'claw', ['foot_' + side], 0.03))


def legs(fr, add, thigh_c, thigh_r, drum_r, shank_r, toe_len, spur, thick=1.0):
    for s in (1, -1):
        side = 'hidari' if s > 0 else 'migi'
        K, H, T = fr.J('leg_' + side), fr.J('foot_' + side), fr.J('toe_' + side)
        add(Part(Egg(np.array(thigh_c) * [s, 1, 1], thigh_r), 'thigh', ['upleg_' + side, 'leg_' + side], 0.25))
        add(Part(Cone(K, H + [0, 0.12, 0], drum_r[0], drum_r[1]), 'thigh', ['leg_' + side], 0.18))
        add(Part(Ball(H, shank_r[0] * 1.15), 'leg', ['foot_' + side, 'leg_' + side], 0.08))
        add(Part(Cone(H, T + [0, -0.06, 0], shank_r[0], shank_r[1]), 'leg', ['foot_' + side], 0.06))
        feet(fr, add, s, toe_len, spur, thick)


# The wings are sculpted this far out from the body, so each is a closed shape of its own; bird_write.py brings them home
# (as one skin with the body, an opening wing pulled the flank out like a tent).
APART = 2.0


def wings(fr, add, c, r, long_feathers, coverts_):
    """The folded wing: its shoulder, a row of broad coverts and the long flight feathers under them, each a step
    lower than the last (from, to, width on the left side; the right mirrors)."""
    c = np.array(c) + [APART, 0, 0]
    long_feathers, coverts_ = ([(np.array(a) + [APART, 0, 0], np.array(b) + [APART, 0, 0], w) for a, b, w in row] for row in (long_feathers, coverts_))
    for s in (1, -1):
        side = 'hidari' if s > 0 else 'migi'
        out = np.array([s, 0.12, 0])
        add(Part(Egg(np.array(c) * [s, 1, 1], r, pitch(-6) @ yaw(4 * s)), 'wing', ['arm_' + side, 'farm_' + side, 'te_' + side], 0.12))
        for a, b, w in long_feathers:
            feather(add, np.array(a) * [s, 1, 1], np.array(b) * [s, 1, 1], w, 'primary', ['farm_' + side, 'te_' + side], out, 0.36, 0.04, tip=0.34)
        for a, b, w in coverts_:
            feather(add, np.array(a) * [s, 1, 1], np.array(b) * [s, 1, 1], w, 'wing', ['arm_' + side, 'farm_' + side], out, 0.4, 0.05, tip=0.75)


def head(fr, add, hc, hr, beak, eye, eye_r, lobe, wattle, comb, comb_base, face):
    """Head (on kuti) with beak, eyes, red face, ear lobes, wattles and a single comb."""
    add(Part(Egg(hc, hr), 'head', ['kuti'], 0.15))
    for s in (1, -1):
        add(Part(Egg(np.array(face[0]) * [s, 1, 1], face[1]), 'face', ['kuti'], 0.06))
        add(Part(Ball(np.array(eye) * [s, 1, 1], eye_r), 'eye', ['kuti'], 0.02))
        add(Part(Squash(Egg(np.array(lobe[0]) * [s, 1, 1], lobe[1]), np.array(lobe[0]) * [s, 1, 1], X, 0.5), 'lobe', ['kuti'], 0.03))
        add(Part(Egg(np.array(wattle[0]) * [s, 1, 1], wattle[1]), 'comb', ['kuti'], 0.05))
    (a, b, ra, rb), (la, lb, lra, lrb) = beak
    add(Part(Cone(a, b, ra, rb), 'beak', ['kuti'], 0.04))
    add(Part(Cone(la, lb, lra, lrb), 'beak', ['kuti'], 0.03))
    base_a, base_b, base_r = comb_base
    add(Part(blade(base_a, base_b, base_r, base_r * 0.8, 0.42), 'comb', ['kuti'], 0.05))
    for (z, y, r) in comb:
        lean = (z - (base_a[2] + base_b[2]) / 2) * 0.35     # its points spread like a hand's fingers
        add(Part(blade(np.array([0, base_a[1], z - lean]), np.array([0, y, z + lean * 0.6]), r, r * 0.42, 0.5), 'comb', ['kuti'], 0.07))


def chain(fr, names):
    return [fr.J(n) for n in names]


def curve(points, n):
    """n+1 points along a Catmull-Rom curve through `points`, and the segment of the chain each lies on."""
    P = [points[0] * 2 - points[1]] + list(points) + [points[-1] * 2 - points[-2]]
    out, seg = [], []
    for k in range(n + 1):
        t = k / n * (len(points) - 1)
        i = min(int(t), len(points) - 2)
        f = t - i
        p0, p1, p2, p3 = P[i], P[i + 1], P[i + 2], P[i + 3]
        out.append(0.5 * (2 * p1 + (p2 - p0) * f + (2 * p0 - 5 * p1 + 4 * p2 - p3) * f * f + (3 * p1 - p0 - 3 * p2 + p3) * f ** 3))
        seg.append(i)
    return out, seg


def sickles(fr, add, specs, thin):
    """Tail feathers along the o-chain, each a flat blade in the bird's middle plane, tapering to a point:
    (scale of the chain, droop at the tip, sideways at the tip, root radius) per feather."""
    O = chain(fr, ['o%d' % i for i in range(1, 8)])
    n = 18
    for scale, droop, dx, r0 in specs:
        pts = [O[0] + (p - O[0]) * scale + np.array([dx * (k / 6.0), 0, 0]) + np.array([0, -1.0, -0.15]) * droop * (k / 6.0) ** 2
               for k, p in enumerate(O)]
        C, seg = curve(pts, n)
        for k in range(n):
            ra = max(r0 * (1 - k / (n * 1.08)) ** 0.8, 0.025)
            rb = max(r0 * (1 - (k + 1) / (n * 1.08)) ** 0.8, 0.025)
            i = seg[k]
            add(Part(blade(C[k], C[k + 1], ra, rb, thin, X), 'tail', ['o%d' % (i + 1), 'o%d' % (i + 2)], 0.06))


def rooster(fr, variant=''):
    """Proportioned like the game's own animals: a round chest, a big head with big eyes, a fat rounded comb and
    wattles, fluffy thighs over short-looking stout legs, and a few broad sickles arching over the tail."""
    parts = []
    add = parts.append
    add(Part(Egg((0, 3.6, 0.85), (1.2, 1.2, 1.12), pitch(10)), 'breast', ['sebone2', 'sebone1'], 0.42))
    add(Part(Egg((0, 3.08, -0.15), (1.14, 1.06, 1.45)), 'breast', ['kosibone', 'sebone1'], 0.42))
    add(Part(Egg((0, 3.78, -0.45), (1.04, 0.74, 1.5), pitch(-8)), 'back', ['kosibone', 'sebone1'], 0.4))
    add(Part(Egg((0, 4.02, -1.2), (0.8, 0.54, 0.84), pitch(28)), 'saddle', ['kosibone', 'o1'], 0.34))
    legs(fr, add, (0.52, 2.42, 0.12), (0.64, 0.98, 0.78), (0.44, 0.25), (0.205, 0.16), 1.0, spur=True, thick=1.12)
    wings(fr, add, (0.96, 3.62, -0.1), (0.25, 0.72, 1.2),
          [((1.06, 3.62, -0.5), (0.66, 3.6, -2.2), 0.2), ((1.1, 3.4, -0.45), (0.74, 3.34, -2.12), 0.21), ((1.1, 3.16, -0.4), (0.8, 3.08, -1.95), 0.21),
           ((1.06, 2.95, -0.3), (0.84, 2.84, -1.65), 0.19)],
          [((1.1, 3.95, 0.2), (1.1, 3.78, -1.05), 0.24), ((1.16, 3.64, 0.25), (1.2, 3.48, -1.0), 0.26), ((1.15, 3.3, 0.2), (1.2, 3.12, -0.9), 0.25)])
    K, H = fr.J('kao'), fr.J('kuti')
    add(Part(Cone(K, H + [0, -0.35, -0.05], 0.7, 0.46), 'hackle', ['kao', 'kuti'], 0.3))
    add(Part(Egg((0, 4.22, 1.08), (0.98, 0.86, 0.86), pitch(-25)), 'hackle', ['kao', 'sebone2'], 0.36))
    cape(fr, add, [(15, 4.55, 0.62, 3.42, 1.24, 1.16, 0.2, 0.5), (13, 4.85, 0.5, 3.86, 1.12, 1.06, 0.19, 0.0), (11, 5.2, 0.4, 4.4, 0.88, 0.86, 0.16, 0.5)],
         0.82, ['kao', 'sebone2'])
    for s in (1, -1):       # the saddle's, hanging over the wings' ends
        for i in range(6):
            z = -0.62 - 0.2 * i
            feather(add, (0.42 * s, 4.28 - 0.03 * i, z), ((1.02 - 0.05 * i) * s, 3.32 + 0.05 * i + 0.06 * math.sin(i * 2.1), z - 0.62), 0.17, 'saddle',
                    ['kosibone', 'o1'], (0.8 * s, 0.6, 0))
    head(fr, add, hc=(0, 5.68, 1.86), hr=(0.52, 0.56, 0.66),
         beak=((np.array([0, 5.7, 2.38]), np.array([0, 5.45, 2.98]), 0.21, 0.045),
               (np.array([0, 5.52, 2.36]), np.array([0, 5.42, 2.74]), 0.13, 0.04)),
         eye=(0.4, 5.78, 2.06), eye_r=0.155, lobe=((0.47, 5.42, 1.74), (0.08, 0.17, 0.13)),
         wattle=((0.12, 5.08, 2.24), (0.12, 0.32, 0.18)),
         comb=((2.36, 6.42, 0.19), (2.12, 6.66, 0.21), (1.85, 6.77, 0.22), (1.57, 6.68, 0.21), (1.31, 6.42, 0.19)),
         comb_base=(np.array([0, 6.12, 2.42]), np.array([0, 6.1, 1.3]), 0.23),
         face=((0.27, 5.66, 2.08), (0.26, 0.28, 0.31)))
    sickles(fr, add, [(1.08, 0.0, 0.1, 0.27), (1.02, 0.3, -0.16, 0.27), (0.9, 0.62, 0.3, 0.27), (0.86, 0.95, -0.3, 0.27), (0.74, 1.15, 0.16, 0.28),
                      (0.7, 1.5, -0.2, 0.28), (0.56, 1.5, 0.34, 0.27), (0.54, 1.75, -0.34, 0.27)], 0.24)
    for s in (1, -1):       # the tail's short coverts, black and green over its root
        for i in range(3):
            feather(add, (0.2 * s, 4.35 - 0.16 * i, -1.45), ((0.5 + 0.1 * i) * s, 4.7 - 0.55 * i, -2.45 + 0.1 * i), 0.2, 'tail', ['kosibone', 'o1'], (0.9 * s, 0.4, 0))
    return parts


def hen(fr, variant=''):
    parts = []
    add = parts.append
    add(Part(Egg((0, 3.02, 0.68), (1.04, 1.04, 1.0), pitch(6)), 'breast', ['sebone2', 'sebone1'], 0.38))
    add(Part(Egg((0, 2.58, -0.22), (1.06, 0.92, 1.3)), 'breast', ['kosibone', 'sebone1'], 0.38))
    add(Part(Egg((0, 3.18, -0.5), (0.96, 0.7, 1.3), pitch(-4)), 'back', ['kosibone', 'sebone1'], 0.38))
    add(Part(Egg((0, 3.35, -1.12), (0.74, 0.56, 0.68), pitch(32)), 'back', ['kosibone', 'o1'], 0.32))
    legs(fr, add, (0.48, 2.12, 0.1), (0.56, 0.78, 0.64), (0.36, 0.2), (0.165, 0.13), 0.85, spur=False, thick=1.02)
    wings(fr, add, (0.88, 3.0, -0.12), (0.2, 0.58, 1.04),
          [((0.96, 3.0, -0.45), (0.62, 3.0, -1.72), 0.17), ((0.99, 2.82, -0.4), (0.7, 2.76, -1.64), 0.18), ((0.98, 2.62, -0.35), (0.76, 2.53, -1.45), 0.18)],
          [((0.98, 3.28, 0.15), (0.98, 3.14, -0.88), 0.2), ((1.04, 3.0, 0.2), (1.07, 2.86, -0.84), 0.22), ((1.02, 2.72, 0.15), (1.06, 2.56, -0.74), 0.2)])
    K, H = fr.J('kao'), fr.J('kuti')
    add(Part(Cone(K, H + [0, -0.3, -0.05], 0.55, 0.34), 'hackle', ['kao', 'kuti'], 0.25))
    add(Part(Egg((0, 3.6, 0.97), (0.8, 0.66, 0.68), pitch(-25)), 'hackle', ['kao', 'sebone2'], 0.32))
    cape(fr, add, [(13, 3.84, 0.47, 2.98, 1.02, 0.98, 0.16, 0.5), (11, 4.1, 0.38, 3.4, 0.86, 0.84, 0.15, 0.0)], 0.7, ['kao', 'sebone2'])
    head(fr, add, hc=(0, 4.7, 1.62), hr=(0.44, 0.47, 0.56),
         beak=((np.array([0, 4.7, 2.0]), np.array([0, 4.56, 2.42]), 0.14, 0.03),
               (np.array([0, 4.57, 1.98]), np.array([0, 4.52, 2.25]), 0.09, 0.025)),
         eye=(0.34, 4.8, 1.8), eye_r=0.13, lobe=((0.4, 4.52, 1.5), (0.05, 0.11, 0.09)),
         wattle=((0.09, 4.27, 1.9), (0.075, 0.17, 0.11)),
         comb=((2.02, 5.24, 0.1), (1.84, 5.34, 0.11), (1.65, 5.35, 0.11), (1.48, 5.24, 0.1)),
         comb_base=(np.array([0, 5.08, 2.06]), np.array([0, 5.08, 1.42]), 0.15),
         face=((0.23, 4.7, 1.8), (0.21, 0.24, 0.26)))
    # a short tail fan, up and back from the rump
    sickles(fr, add, [(1.04, 0.0, 0.0, 0.3), (1.0, 0.22, 0.2, 0.29), (1.0, 0.22, -0.2, 0.29), (0.9, 0.5, 0.36, 0.28), (0.9, 0.5, -0.36, 0.28)], 0.28)
    return parts


# ---- paint ----------------------------------------------------------------------------------------------------
# Painted as the game's own cat is: muted colours, light from above and soft tapered strokes lying the way the plumage
# does, darker and cooler between them, paler and warmer on them; each feather dark at its root with a pale edge to its tip.
PALETTES = {
    ('rooster', ''): {
        'breast': (0.115, 0.125, 0.115), 'back': (0.40, 0.135, 0.07), 'saddle': (0.66, 0.40, 0.14), 'hackle': (0.68, 0.43, 0.16),
        'wing': (0.40, 0.125, 0.07), 'primary': (0.36, 0.24, 0.13), 'thigh': (0.12, 0.125, 0.115), 'tail': (0.07, 0.17, 0.145),
        'head': (0.62, 0.32, 0.11), 'face': (0.60, 0.13, 0.085), 'comb': (0.63, 0.105, 0.075), 'lobe': (0.68, 0.56, 0.44),
        'beak': (0.72, 0.56, 0.28), 'leg': (0.70, 0.53, 0.22), 'claw': (0.50, 0.41, 0.27), 'eye': (0.86, 0.62, 0.15)},
    ('hen', ''): {
        'breast': (0.55, 0.33, 0.16), 'back': (0.43, 0.235, 0.11), 'saddle': (0.50, 0.29, 0.13), 'hackle': (0.62, 0.40, 0.17),
        'wing': (0.42, 0.23, 0.11), 'primary': (0.29, 0.17, 0.09), 'thigh': (0.50, 0.30, 0.145), 'tail': (0.20, 0.125, 0.08),
        'head': (0.56, 0.34, 0.15), 'face': (0.60, 0.17, 0.11), 'comb': (0.63, 0.12, 0.085), 'lobe': (0.62, 0.22, 0.15),
        'beak': (0.70, 0.57, 0.32), 'leg': (0.70, 0.56, 0.27), 'claw': (0.50, 0.42, 0.29), 'eye': (0.86, 0.62, 0.15)},
    ('hen', 'white'): {
        'breast': (0.74, 0.69, 0.585), 'back': (0.72, 0.67, 0.565), 'saddle': (0.72, 0.67, 0.565), 'hackle': (0.77, 0.715, 0.59),
        'wing': (0.69, 0.645, 0.55), 'primary': (0.60, 0.555, 0.475), 'thigh': (0.69, 0.645, 0.55), 'tail': (0.60, 0.555, 0.475),
        'head': (0.77, 0.72, 0.60), 'face': (0.62, 0.19, 0.13), 'comb': (0.63, 0.12, 0.085), 'lobe': (0.70, 0.63, 0.52),
        'beak': (0.72, 0.60, 0.36), 'leg': (0.72, 0.58, 0.30), 'claw': (0.50, 0.43, 0.31), 'eye': (0.86, 0.62, 0.15)},
}
FEATHERED = ('breast', 'back', 'saddle', 'hackle', 'wing', 'primary', 'thigh', 'tail', 'head')
BARE = ('face', 'comb', 'lobe', 'beak', 'leg', 'claw', 'eye')


def flow(fr, P, tag):
    """The way the plumage lies at each point (down the neck, back along the body, down the thighs, along the tail)."""
    out = np.tile([0.0, -0.25, -1.0], (len(P), 1))
    out[np.isin(tag, ('hackle', 'head'))] = [0.0, -1.0, -0.45]
    out[tag == 'breast'] = [0.0, -0.75, -0.65]
    out[tag == 'thigh'] = [0.0, -1.0, -0.2]
    out[tag == 'saddle'] = [0.0, -0.8, -0.6]
    out[tag == 'tail'] = fr.J('o5') - fr.J('o1')
    return out / np.linalg.norm(out, axis=1, keepdims=True)


def brush(P, F, fine, long):
    """Painted strokes 1/fine wide and 1/long long along the flow: -1 between them .. 1 on them."""
    up = np.where(np.abs(F[:, 1:2]) > 0.8, [[1.0, 0, 0]], [[0, 1.0, 0]])
    B = np.cross(F, up)
    B /= np.linalg.norm(B, axis=1, keepdims=True)
    C = np.cross(F, B)
    Q = np.stack([(P * F).sum(1) * long, (P * B).sum(1) * fine, (P * C).sum(1) * fine], 1)
    Q[:, 1] += 0.5 * np.sin(Q[:, 0] * 1.7)      # the hand's sway
    n = 0.7 * vnoise(Q) + 0.3 * vnoise(Q * [1.4, 2.1, 2.1] + 11.0)
    return np.clip((n - 0.5) * 3.2, -1, 1)


def on_feather(P, tag, parts_):
    """For points on a single feather: how far along it (0 root .. 1 tip), how far off its shaft (0 .. 1 at the edge)
    and which way it lies; -1 along where there is none."""
    along, off, way = np.full(len(P), -1.0), np.zeros(len(P)), np.zeros_like(P)
    best = np.full(len(P), 0.05)
    for p in parts_:
        if not hasattr(p, 'feather'):
            continue
        m = (tag == p.tag) & np.all((P > p.shape.lo - 0.05) & (P < p.shape.hi + 0.05), 1)
        if not m.any():
            continue
        a, b, wide = p.feather
        d = p.shape.d(P[m])
        near = d < best[m]
        idx = np.nonzero(m)[0][near]
        ab = b - a
        t = np.clip((P[idx] - a) @ ab / (ab @ ab), 0, 1)
        q = P[idx] - a - t[:, None] * ab
        q -= (q @ unit(p.shape.n))[:, None] * unit(p.shape.n)
        along[idx], off[idx], way[idx] = t, np.clip(np.linalg.norm(q, axis=1) / wide, 0, 1), unit(ab)
        best[idx] = d[near]
    return along, off, way


def painted(fr, P, N, tag, rgb, variant, parts_):
    F = flow(fr, P, tag)
    up = N[:, 1] if N is not None else np.zeros(len(P))
    along, off, way = on_feather(P, tag, parts_)
    single = along >= 0
    F[single] = way[single]
    feathered = np.isin(tag, FEATHERED)
    pale = variant == 'white'
    # the painted light: brighter on top, darker and cooler underneath (the game's lamps add theirs)
    low = ss(0.5, -0.9, up)[:, None]
    out = rgb * (1.02 - low * (np.array([0.30, 0.28, 0.24]) if pale else np.array([0.38, 0.36, 0.30])))
    # strokes: broad soft ones, finer ones over them
    k = np.where(feathered, 0.62 * brush(P, F, 6.0, 1.1) + 0.38 * brush(P + 5.0, F, 13.0, 2.2), 0.0)
    amp = 0.55 if pale else 1.0
    lit, dim = np.clip(k, 0, 1)[:, None] * amp, np.clip(-k, 0, 1)[:, None] * amp
    out = out * (1 + lit * [0.34, 0.31, 0.24]) * (1 - dim * [0.34, 0.37, 0.36])
    # one feather at a time: dark where it comes from under the last row, a pale worn edge toward the tip, a fine shaft
    t, u = along[single][:, None], off[single][:, None]
    root = ss(0.55, 0.0, t)
    edge = ss(0.55, 0.95, u) * ss(0.35, 0.8, t)
    shaft = np.exp(-(u / 0.16) ** 2) * ss(0.1, 0.5, t)
    out[single] *= (1 - root * (0.22 if pale else 0.38)) * (1 + edge * (0.10 if pale else 0.26)) * (1 - shaft * (0.10 if pale else 0.22))
    if fr.species == 'rooster':
        dark = np.isin(tag, ('breast', 'thigh', 'tail'))      # bottle green where the light falls on the black
        out[dark] += (ss(0.1, 1.0, up[dark]) * (0.5 + 0.5 * np.clip(k[dark], 0, 1)))[:, None] * np.array([0.015, 0.085, 0.07])
        m = tag == 'hackle'      # the cape: russet under the head, straw at its ends
        h = ss(5.2, 3.7, P[m, 1])[:, None]
        out[m] *= (1 - h) * np.array([0.98, 0.78, 0.66]) + h * np.array([1.06, 1.08, 1.04])
    # bare skin: a soft mottled shine on the comb and face, scales on the legs, a horny ridge on the beak
    skin = np.isin(tag, ('comb', 'face', 'lobe'))
    if skin.any():
        q = vnoise(P[skin] * 9.0) - 0.5
        out[skin] *= (0.92 + 0.22 * ss(0.0, 1.0, up[skin]) + 0.26 * q)[:, None]
    leg = tag == 'leg'
    scale = np.abs(np.sin(P[leg, 1] * 13.0 + 0.8 * np.abs(P[leg, 0] * 9 % 2 - 1)))
    out[leg] *= (0.74 + 0.30 * ss(0.0, 0.55, scale) + 0.16 * (vnoise(P[leg] * 6) - 0.5))[:, None]
    beak = tag == 'beak'
    if beak.any():
        q = (P[beak, 2] - P[beak, 2].min()) / max(np.ptp(P[beak, 2]), 1e-6)
        out[beak] *= (0.78 + 0.30 * q)[:, None]
    return out


def outlines(tags, D, out):
    """A dark painted line where bare skin (comb, face, beak, legs) meets feathers or another bare part's colour."""
    order = np.argsort(D, 1)
    d1 = np.take_along_axis(D, order[:, :1], 1)[:, 0]
    d2 = np.take_along_axis(D, order[:, 1:2], 1)[:, 0]
    t1, t2 = np.array(tags)[order[:, 0]], np.array(tags)[order[:, 1]]
    bare = np.isin(t1, BARE) | np.isin(t2, BARE)
    same_red = np.isin(t1, ('comb', 'face')) & np.isin(t2, ('comb', 'face'))
    line = np.exp(-((d2 - d1) / 0.022) ** 2) * (bare & ~same_red & (d2 < 0.08))
    return out * (1 - 0.5 * line)[:, None]


def eye_paint(fr, P, rgb):
    """Big storybook eyes: an amber iris lighter at the bottom, a round black pupil, a white glint up front, and a
    dark rim round the whole eye."""
    out = rgb.copy()
    for c, r in fr.eyes:
        d = P - c
        side = np.sign(c[0])
        look = unit(np.array([side, 0.1, 0.42]))
        along = d @ look
        flat = d - along[:, None] * look
        rad = np.linalg.norm(flat, axis=1)
        m = (along > -0.2 * r) & (np.linalg.norm(d, axis=1) < r * 1.35)
        low = ss(-r, r, -flat[:, 1])  # lighter toward the bottom of the iris
        iris = m & (rad < r * 0.82)
        out[iris] = np.array([0.98, 0.62, 0.1]) * (0.8 + 0.3 * low[iris, None])
        out[m & (rad < r * 0.42)] = [0.03, 0.025, 0.02]
        glint_at = unit(np.array([0, 1.0, 0.6]) - look * (np.array([0, 1.0, 0.6]) @ look)) * r * 0.32
        out[m & (np.linalg.norm(flat - glint_at, axis=1) < r * 0.16)] = [1.0, 1.0, 0.97]
        out[m & (rad >= r * 0.82) & (rad < r * 1.02)] = [0.1, 0.05, 0.03]
    return out


SPECIES = {'rooster': rooster, 'hen': hen}


def parts(fr, variant=''):
    return SPECIES[fr.species](fr, variant)


def paint(fr, P, parts_, variant='', N=None):
    tags, D = tag_distances(P, parts_)
    best = D.min(1, keepdims=True)
    W = np.exp(-(D - best) / 0.012)
    W[D > best + 0.06] = 0
    pal = PALETTES[(fr.species, variant)]
    base = np.array([pal[t] for t in tags])
    out = (W @ base) / W.sum(1, keepdims=True)
    tag = np.array(tags)[D.argmin(1)]
    fr.eyes = [(p.shape.c, p.shape.r) for p in parts_ if p.tag == 'eye']
    out = painted(fr, P, N, tag, out, variant, parts_)
    out = outlines(tags, D, out)
    out = eye_paint(fr, P, out)
    return np.clip(out, 0, 1)


def vertex_normals(V, T):
    n = np.zeros_like(V)
    f = np.cross(V[T[:, 1]] - V[T[:, 0]], V[T[:, 2]] - V[T[:, 0]])
    for k in range(3):
        np.add.at(n, T[:, k], f)
    return n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)


def main():
    frame, out = sys.argv[1:3]
    variant = sys.argv[3] if len(sys.argv) > 3 else ''
    fr = Frame(frame)
    ps = parts(fr, variant)
    h = float(os.environ.get('FARM_GRID', '0.022'))
    F, lo = field(ps, h)
    V, T = surface_nets(F, lo, h)
    V = onto_surface(V, ps)
    V = smooth(V, T, 2)
    C = paint(fr, V, ps, variant, vertex_normals(V, T))
    assert V[:, 1].min() > -0.1, 'nothing under the ground'
    np.savez(out, points=V.astype(np.float32), triangles=T.astype(np.int32), colour=C.astype(np.float32))
    print('%s%s: grid %s, %d points, %d triangles, box %s %s' % (fr.species, ' ' + variant if variant else '', F.shape, len(V), len(T),
                                                              V.min(0).round(2), V.max(0).round(2)))


if __name__ == '__main__':
    main()
