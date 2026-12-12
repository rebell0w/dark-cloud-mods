"""A chicken sculpted from scratch on its frame (bird_rig.py), as the Companions' pets are (pet_shapes.py: smooth
shapes melted together, meshed by surface nets, each point painted): a red rooster with a tall comb and arched
sickle tail, and a hen (brown, or white with the 'white' variant).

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
                        surface_nets, tag_distances, unit)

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


def wings(fr, add, c, r, prim_c, prim_r):
    for s in (1, -1):
        side = 'hidari' if s > 0 else 'migi'
        bones = ['arm_' + side, 'farm_' + side, 'te_' + side]
        add(Part(Egg(np.array(c) * [s, 1, 1], r, pitch(-6) @ yaw(4 * s)), 'wing', bones, 0.12))
        add(Part(Egg(np.array(prim_c) * [s, 1, 1], prim_r, pitch(-10) @ yaw(6 * s)), 'primary', ['farm_' + side, 'te_' + side], 0.08))


def head(fr, add, hc, hr, beak, eye, eye_r, lobe, wattle, comb, comb_base, face, round_comb=False):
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
        foot = np.array([0, base_a[1] - 0.02, z])
        if round_comb:  # a fat rounded lobe on a short stalk, pressed flat: a storybook comb
            top = np.array([0, y - r * 0.9, z + 0.03])
            add(Part(blade(foot, top, 0.2, r * 0.8, 0.5), 'comb', ['kuti'], 0.06))
            add(Part(Squash(Egg(top, (r, r * 1.05, r)), top, X, 0.48), 'comb', ['kuti'], 0.06))
        else:
            add(Part(blade(foot, np.array([0, y, z + 0.02]), 0.16, r, 0.45), 'comb', ['kuti'], 0.05))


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
    legs(fr, add, (0.52, 2.42, 0.12), (0.64, 0.98, 0.78), (0.46, 0.3), (0.27, 0.21), 1.0, spur=True, thick=1.35)
    wings(fr, add, (0.98, 3.62, -0.3), (0.26, 0.8, 1.48), (0.8, 3.3, -1.36), (0.16, 0.36, 0.8))
    K, H = fr.J('kao'), fr.J('kuti')
    add(Part(Cone(K, H + [0, -0.35, -0.05], 0.7, 0.46), 'hackle', ['kao', 'kuti'], 0.3))
    add(Part(Egg((0, 4.25, 1.1), (1.05, 0.92, 0.92), pitch(-25)), 'hackle', ['kao', 'sebone2'], 0.36))
    head(fr, add, hc=(0, 5.68, 1.86), hr=(0.52, 0.56, 0.66),
         beak=((np.array([0, 5.7, 2.38]), np.array([0, 5.45, 2.98]), 0.21, 0.045),
               (np.array([0, 5.52, 2.36]), np.array([0, 5.42, 2.74]), 0.13, 0.04)),
         eye=(0.39, 5.78, 2.08), eye_r=0.17, lobe=((0.48, 5.4, 1.72), (0.08, 0.2, 0.15)),
         wattle=((0.14, 4.95, 2.24), (0.16, 0.44, 0.25)),
         comb=((2.36, 6.55, 0.24), (2.1, 6.86, 0.3), (1.8, 6.98, 0.32), (1.5, 6.86, 0.3), (1.24, 6.55, 0.25)),
         comb_base=(np.array([0, 6.12, 2.42]), np.array([0, 6.12, 1.2]), 0.26),
         face=((0.27, 5.66, 2.08), (0.27, 0.3, 0.32)), round_comb=True)
    sickles(fr, add, [(1.06, 0.0, 0.05, 0.46), (0.98, 0.28, -0.06, 0.44), (0.86, 0.62, 0.13, 0.42), (0.8, 0.8, -0.13, 0.42),
                      (0.66, 1.12, 0.0, 0.44)], 0.2)
    return parts


def hen(fr, variant=''):
    parts = []
    add = parts.append
    add(Part(Egg((0, 3.02, 0.68), (1.04, 1.04, 1.0), pitch(6)), 'breast', ['sebone2', 'sebone1'], 0.38))
    add(Part(Egg((0, 2.58, -0.22), (1.06, 0.92, 1.3)), 'breast', ['kosibone', 'sebone1'], 0.38))
    add(Part(Egg((0, 3.18, -0.5), (0.96, 0.7, 1.3), pitch(-4)), 'back', ['kosibone', 'sebone1'], 0.38))
    add(Part(Egg((0, 3.35, -1.12), (0.74, 0.56, 0.68), pitch(32)), 'back', ['kosibone', 'o1'], 0.32))
    legs(fr, add, (0.48, 2.12, 0.1), (0.56, 0.78, 0.64), (0.38, 0.25), (0.22, 0.17), 0.85, spur=False, thick=1.25)
    wings(fr, add, (0.9, 3.02, -0.3), (0.21, 0.64, 1.28), (0.7, 2.8, -1.2), (0.12, 0.27, 0.64))
    K, H = fr.J('kao'), fr.J('kuti')
    add(Part(Cone(K, H + [0, -0.3, -0.05], 0.55, 0.34), 'hackle', ['kao', 'kuti'], 0.25))
    add(Part(Egg((0, 3.62, 0.98), (0.84, 0.7, 0.72), pitch(-25)), 'hackle', ['kao', 'sebone2'], 0.32))
    head(fr, add, hc=(0, 4.7, 1.62), hr=(0.44, 0.47, 0.56),
         beak=((np.array([0, 4.7, 2.0]), np.array([0, 4.56, 2.42]), 0.14, 0.03),
               (np.array([0, 4.57, 1.98]), np.array([0, 4.52, 2.25]), 0.09, 0.025)),
         eye=(0.33, 4.8, 1.82), eye_r=0.145, lobe=((0.4, 4.52, 1.5), (0.05, 0.11, 0.09)),
         wattle=((0.09, 4.27, 1.9), (0.075, 0.17, 0.11)),
         comb=((1.98, 5.26, 0.13), (1.75, 5.36, 0.15), (1.52, 5.26, 0.13)),
         comb_base=(np.array([0, 5.08, 2.06]), np.array([0, 5.08, 1.42]), 0.15),
         face=((0.23, 4.7, 1.8), (0.21, 0.24, 0.26)), round_comb=True)
    # a short tail fan, up and back from the rump
    sickles(fr, add, [(1.0, 0.0, 0.0, 0.46), (0.94, 0.15, 0.22, 0.42), (0.94, 0.15, -0.22, 0.42)], 0.26)
    return parts


# ---- paint ----------------------------------------------------------------------------------------------------
# Painted the way the game paints its creatures (dun/monstor textures, Xiao): broad flat colours with a soft airbrushed
# light from above, a few big feathers drawn as long strokes with a pale sheen down the middle, dark painted lines
# where bare skin meets feathers, and big storybook eyes. No fine noise: it reads as grain, not as painting.
PALETTES = {
    ('rooster', ''): {
        'breast': (0.1, 0.1, 0.13), 'back': (0.66, 0.15, 0.07), 'saddle': (0.98, 0.6, 0.16), 'hackle': (1.0, 0.66, 0.18),
        'wing': (0.6, 0.15, 0.07), 'primary': (0.14, 0.2, 0.16), 'thigh': (0.1, 0.1, 0.13), 'tail': (0.06, 0.13, 0.12),
        'head': (0.96, 0.4, 0.12), 'face': (0.9, 0.14, 0.1), 'comb': (0.93, 0.12, 0.1), 'lobe': (0.9, 0.14, 0.1),
        'beak': (0.98, 0.8, 0.3), 'leg': (0.98, 0.78, 0.24), 'claw': (0.86, 0.74, 0.5), 'eye': (0.98, 0.66, 0.12)},
    ('hen', ''): {
        'breast': (0.66, 0.37, 0.16), 'back': (0.58, 0.3, 0.12), 'saddle': (0.7, 0.42, 0.18), 'hackle': (0.86, 0.58, 0.24),
        'wing': (0.55, 0.29, 0.12), 'primary': (0.3, 0.17, 0.08), 'thigh': (0.62, 0.35, 0.15), 'tail': (0.2, 0.12, 0.07),
        'head': (0.76, 0.48, 0.2), 'face': (0.9, 0.2, 0.13), 'comb': (0.93, 0.14, 0.1), 'lobe': (0.9, 0.2, 0.13),
        'beak': (0.96, 0.8, 0.36), 'leg': (0.97, 0.8, 0.3), 'claw': (0.86, 0.74, 0.5), 'eye': (0.98, 0.66, 0.12)},
    ('hen', 'white'): {
        'breast': (0.97, 0.95, 0.9), 'back': (0.97, 0.96, 0.91), 'saddle': (0.97, 0.96, 0.91), 'hackle': (0.99, 0.96, 0.86),
        'wing': (0.95, 0.94, 0.89), 'primary': (0.88, 0.88, 0.85), 'thigh': (0.95, 0.94, 0.89), 'tail': (0.9, 0.9, 0.87),
        'head': (0.98, 0.96, 0.9), 'face': (0.9, 0.2, 0.13), 'comb': (0.93, 0.14, 0.1), 'lobe': (0.95, 0.93, 0.86),
        'beak': (0.97, 0.84, 0.42), 'leg': (0.97, 0.84, 0.38), 'claw': (0.86, 0.76, 0.52), 'eye': (0.98, 0.66, 0.12)},
}
FEATHERED = ('breast', 'back', 'saddle', 'hackle', 'wing', 'primary', 'thigh', 'tail', 'head')
BARE = ('face', 'comb', 'lobe', 'beak', 'leg', 'claw', 'eye')
# Where the big painted feathers are, and how wide each one is (world units across its flow).
STROKES = {'tail': 0.34, 'primary': 0.3}


def flow(fr, P, tag):
    """The way feathers lie at each point (down the neck, back along the body, down the thighs, along the tail)."""
    out = np.tile([0.0, 0.2, -1.0], (len(P), 1))
    out[np.isin(tag, ('hackle', 'head'))] = [0.0, -1.0, -0.45]
    out[tag == 'thigh'] = [0.0, -1.0, -0.2]
    out[tag == 'saddle'] = [0.0, -0.8, -0.6]
    t = tag == 'tail'
    if t.any():
        out[t] = fr.J('o5') - fr.J('o1')
    return out / np.linalg.norm(out, axis=1, keepdims=True)


def across(P, F, width):
    """Position across the flow in feathers (a slow wave keeps the strokes from ruling straight lines), and along it."""
    up = np.where(np.abs(F[:, 1:2]) > 0.8, [[1.0, 0, 0]], [[0, 1.0, 0]])
    B = np.cross(F, up)
    B /= np.linalg.norm(B, axis=1, keepdims=True)
    along = (P * F).sum(1)
    return (P * B).sum(1) / width + 0.18 * np.sin(along * 2.3), along


def strokes(P, F, width):
    """Long painted feathers: -1 at a feather's edge (a darker line), +1 down its middle (the sheen)."""
    u, _ = across(P, F, width)
    f = np.abs(u - np.floor(u) - 0.5) * 2  # 0 in the middle, 1 at the edges
    return np.exp(-(f / 0.35) ** 2) - ss(0.72, 1.0, f)


def coverts(P, F, width, length):
    """The wing's big rounded coverts in staggered rows: 1 in a feather, falling to 0 along its rounded tip edge."""
    u, along = across(P, F, width)
    row = np.floor(along / length)
    u = u + 0.5 * (row % 2)
    fu = np.abs(u - np.floor(u) - 0.5) * 2
    fa = along / length - row  # 0 at the row's root, 1 at its tip
    edge = fa + 0.35 * fu ** 2  # the tip edge curves back toward the root at the sides: a scallop
    return 1 - ss(0.82, 0.97, edge), ss(0.2, 0.9, fa)


def painted(fr, P, N, tag, rgb, variant):
    F = flow(fr, P, tag)
    feathered = np.isin(tag, FEATHERED)
    up = N[:, 1] if N is not None else np.zeros(len(P))
    # the painted light: brighter on top, darker underneath and in toward the body (airbrushed, not the game's lamps)
    light = 0.8 + 0.28 * ss(-0.7, 0.9, up)
    out = rgb * light[:, None]
    for t, width in STROKES.items():
        m = tag == t
        if m.any():
            k = strokes(P[m], F[m], width)
            out[m] *= (1 + 0.16 * np.clip(k, 0, 1) - 0.22 * np.clip(-k, 0, 1))[:, None]
    m = np.isin(tag, ('hackle', 'saddle'))  # the cape: faint wide streaks, no more
    if m.any():
        k = strokes(P[m], F[m], 0.42)
        out[m] *= (1 + 0.07 * np.clip(k, 0, 1) - 0.1 * np.clip(-k, 0, 1))[:, None]
    m = tag == 'wing'
    if m.any():
        inside, toward_tip = coverts(P[m], F[m], 0.62, 0.72)
        out[m] *= (0.84 + 0.16 * inside + 0.08 * toward_tip * inside)[:, None]
    # soft broad scallops on the body's feathers, barely there
    m = np.isin(tag, ('breast', 'back', 'thigh', 'head'))
    if m.any():
        inside, _ = coverts(P[m], F[m], 0.5, 0.5)
        out[m] *= (0.93 + 0.07 * inside)[:, None]
    if fr.species == 'rooster':
        # a blue-green sheen airbrushed over the black where the light falls, the tail's stroke middles bright teal
        dark = np.isin(tag, ('breast', 'thigh', 'tail', 'primary'))
        out[dark] += (0.16 * ss(0.0, 1.0, up[dark]))[:, None] * np.array([0.15, 0.55, 0.6])
        m = tag == 'tail'
        if m.any():
            k = np.clip(strokes(P[m], F[m], STROKES['tail']), 0, 1)
            out[m] += (0.22 * k)[:, None] * np.array([0.15, 0.6, 0.55])
        # the gold cape: deep orange high on the neck, paling to gold where it falls over the body
        m = np.isin(tag, ('hackle', 'saddle'))
        if m.any():
            k = ss(5.3, 3.9, P[m, 1])[:, None] * (tag[m] == 'hackle')[:, None] + 0.6 * (tag[m] == 'saddle')[:, None]
            out[m] = out[m] * (1 - 0.4 * k) + np.array([1.0, 0.84, 0.42]) * 0.4 * k
    elif variant != 'white':
        m = tag == 'hackle'  # a brown hen's neck: a dark streak down each feather's middle
        if m.any():
            k = np.clip(strokes(P[m], F[m], 0.3), 0, 1)
            out[m] *= (1 - 0.3 * k)[:, None]
    # bare skin: soft painted shine on the comb and beak, scutes on the legs as a few soft bands
    comb = np.isin(tag, ('comb', 'face'))
    out[comb] *= (0.9 + 0.2 * ss(0.2, 1.0, up[comb]))[:, None]
    leg = tag == 'leg'
    out[leg] *= (0.9 + 0.1 * np.abs(np.sin(P[leg, 1] * 11.0)))[:, None]
    beak = tag == 'beak'
    if beak.any():
        t = (P[beak, 2] - P[beak, 2].min()) / max(np.ptp(P[beak, 2]), 1e-6)
        out[beak] *= (0.85 + 0.2 * t)[:, None]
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
    if 'hackle' in tags:  # the cape's feathers lie over the shoulders: its colour runs down into the body's in strokes
        dh = D[:, tags.index('hackle')]
        reach = np.isin(tag, ('breast', 'back', 'wing')) & (dh < 0.4)
        # its edge is a fringe of pointed feather tips lying over the body
        F = flow(fr, P[reach], np.full(reach.sum(), 'hackle'))
        u, _ = across(P[reach], F, 0.3)
        fu = np.abs(u - np.floor(u) - 0.5) * 2  # 0 down a tip's middle, 1 between two tips
        w = 1 - ss(0.0, 0.05, dh[reach] - 0.32 * (1 - fu ** 1.4))
        out[reach] += (np.array(pal['hackle']) - out[reach]) * np.clip(w, 0, 1)[:, None]
    fr.eyes = [(p.shape.c, p.shape.r) for p in parts_ if p.tag == 'eye']
    out = painted(fr, P, N, tag, out, variant)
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
