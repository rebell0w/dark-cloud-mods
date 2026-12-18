"""Green Cloud's garden and tools, modelled and baked in Blender (make_models.py runs this and packs what it writes).

Low-poly like Norune's own props, every surface baked from Norune's own pictures (gedit/e01) with ambient occlusion:
the raised planter of bolted crate planks (e01t09_0), its tilled soil (e01b15), the plant's leaflets cut from the
town's leaf picture (e01t20), frosted buds from its bushes, a copper watering can (e01t15 metal, e01t18 iron), the
soil sack of embroidered burlap (e01t09_0) tied with straw (e01t10), and a terracotta flask with a paper label (e01t18).

blender -b --factory-startup -P garden_blender.py -- PICTURES.json OUT
PICTURES.json: picture name -> png. Writes OUT/<model>.npz (P, N, UV, T in the game's space: y up), OUT/garden.png
(the shared atlas), OUT/garden.json (points the game code needs: bud spots, the tools' mouths and grips), OUT/garden.blend
"""
import json
import math
import os
import random
import sys

import bmesh
import bpy
import numpy as np

PICTURES_JSON, OUT = sys.argv[sys.argv.index('--') + 1:][:2]
SIZE = 1024
rng = random.Random(7)

# material: picture, its part (u0, v0, u1, v1 of the image, v down), tint, how much ambient occlusion darkens, noise
MATERIALS = {
    'board': ('e01t09_0', (0.25, 0.5, 0.5, 0.75), (1.0, 0.95, 0.9), 0.55, 0.25),
    'post': ('e01t09_0', (0.0, 0.75, 0.125, 1.0), (0.95, 0.9, 0.85), 0.55, 0.2),
    'floor': ('e01b15', (0.0, 0.5, 0.5, 1.0), (0.55, 0.5, 0.48), 0.4, 0.0),
    'earth': ('e01b15', (0.0, 0.5, 0.5, 1.0), (1.0, 0.95, 0.92), 0.5, 0.3),
    'leaf': ('e01t20', (0.005, 0.51, 0.12, 0.995), (1.05, 1.08, 0.95), 0.35, 0.0),
    'stem': ('e01t20', (0.035, 0.66, 0.075, 0.86), (0.85, 0.95, 0.72), 0.3, 0.0),
    'bud': ('e01t20', (0.66, 0.54, 0.84, 0.72), (1.6, 1.55, 1.05), 0.45, 0.1),
    'hair': ('e01t10', (0.0, 0.0, 1.0, 1.0), (1.6, 0.78, 0.36), 0.1, 0.0),
    'copper': ('e01t15', (0.52, 0.03, 0.73, 0.47), (1.6, 1.05, 0.75), 0.5, 0.2),
    'iron': ('e01t18', (0.02, 0.27, 0.48, 0.48), (0.85, 0.85, 0.8), 0.45, 0.0),
    'sack': ('e01t09_0', (0.5, 0.02, 1.0, 0.48), (1.0, 0.97, 0.92), 0.55, 0.15),
    'straw': ('e01t10', (0.0, 0.0, 1.0, 1.0), (0.95, 0.85, 0.7), 0.4, 0.0),
    'clay': ('e01t13', (0.01, 0.02, 0.24, 0.48), (1.3, 0.82, 0.6), 0.55, 0.2),
    'paper': ('e01t18', (0.02, 0.01, 0.48, 0.24), (1.0, 0.98, 0.92), 0.3, 0.0),
    'cork': ('e01t09_0', (0.0, 0.75, 0.125, 1.0), (1.25, 1.05, 0.8), 0.4, 0.0),
}
MAT = list(MATERIALS)


class Builder:
    """Faces in the game's space (y up): each with a material, smooth or flat, and its corners' picture uv (0..1 over
    the material's part; past 1 repeats)."""

    def __init__(self):
        self.P, self.F, self.M, self.UV, self.S = [], [], [], [], []

    def v(self, p):
        self.P.append(tuple(float(c) for c in p))
        return len(self.P) - 1

    def face(self, pts, mat, uvs, smooth=True, ids=None):
        ids = ids or [self.v(p) for p in pts]
        self.F.append(ids)
        self.M.append(MAT.index(mat))
        self.UV.append([tuple(map(float, uv)) for uv in uvs])
        self.S.append(smooth)

    def grid(self, fn, nu, nv, mat, us=1.0, vs=1.0, smooth=True, both=False):
        """fn(u, v) -> point for u, v in 0..1; a sheet of quads (both: its back too)."""
        ids = [[self.v(fn(i / nu, j / nv)) for i in range(nu + 1)] for j in range(nv + 1)]
        for j in range(nv):
            for i in range(nu):
                q = [ids[j][i], ids[j][i + 1], ids[j + 1][i + 1], ids[j + 1][i]]
                uv = [(i / nu * us, j / nv * vs), ((i + 1) / nu * us, j / nv * vs), ((i + 1) / nu * us, (j + 1) / nv * vs),
                      (i / nu * us, (j + 1) / nv * vs)]
                self.face(None, mat, uv, smooth, q)
                if both:
                    self.face(None, mat, uv[::-1], smooth, [self.v(self.P[k]) for k in q[::-1]])

    def lathe(self, profile, sides, mat, us=1.0, vs=1.0, at=(0, 0, 0), axis=None, cap=None, smooth=True, wobble=None):
        """Round about the y axis (or along axis, a unit direction): profile [(radius, height)], bottom to top.
        cap: the material of a lid on the last ring (and the first, if its radius isn't 0)."""
        frame = basis(axis)

        def point(u, v):
            k = min(int(round(v * (len(profile) - 1))), len(profile) - 1)
            r, h = profile[k]
            a = 2 * math.pi * u
            if wobble:
                r *= wobble(a, h)
            return np.add(at, frame @ np.array([r * math.cos(a), h, r * math.sin(a)]))
        self.grid(point, sides, len(profile) - 1, mat, us, vs, smooth)
        if cap:
            for k, flip in ((0, True), (len(profile) - 1, False)):
                r, h = profile[k]
                if r <= 1e-4:
                    continue
                ring = [np.add(at, frame @ np.array([r * math.cos(2 * math.pi * i / sides), h, r * math.sin(2 * math.pi * i / sides)]))
                        for i in range(sides)]
                uv = [(0.5 + 0.5 * math.cos(2 * math.pi * i / sides), 0.5 + 0.5 * math.sin(2 * math.pi * i / sides)) for i in range(sides)]
                self.face(ring[::-1] if flip else ring, cap, uv[::-1] if flip else uv, False)

    def tube(self, path, radius, sides, mat, vs=1.0, caps=True):
        """Round a path of points; radius a number or one per point."""
        path = [np.asarray(p, float) for p in path]
        radii = radius if isinstance(radius, (list, tuple)) else [radius] * len(path)
        rings = []
        for i, p in enumerate(path):
            d = path[min(i + 1, len(path) - 1)] - path[max(i - 1, 0)]
            f = basis(d / np.linalg.norm(d))
            rings.append([p + f @ np.array([radii[i] * math.cos(2 * math.pi * k / sides), 0, radii[i] * math.sin(2 * math.pi * k / sides)])
                          for k in range(sides + 1)])
        ids = [[self.v(q) for q in ring] for ring in rings]
        for i in range(len(rings) - 1):
            for k in range(sides):
                self.face(None, mat, [(k / sides, i * vs), ((k + 1) / sides, i * vs), ((k + 1) / sides, (i + 1) * vs), (k / sides, (i + 1) * vs)],
                          True, [ids[i][k], ids[i][k + 1], ids[i + 1][k + 1], ids[i + 1][k]])
        if caps:
            for ring, flip in ((rings[0], True), (rings[-1], False)):
                pts = ring[:-1]
                uv = [(0.5 + 0.5 * math.cos(2 * math.pi * k / sides), 0.5 + 0.5 * math.sin(2 * math.pi * k / sides)) for k in range(sides)]
                self.face(pts[::-1] if flip else pts, mat, uv[::-1] if flip else uv, False)

    def box(self, centre, size, mat, yaw=0.0, tilt=(0.0, 0.0), us=1.0, vs=1.0, grain_x=True):
        """A box (flat faces): size full widths; turned by yaw about y after tilting about x then z."""
        cx, cy, cz = centre
        hx, hy, hz = (s / 2 for s in size)
        rot = rot_y(yaw) @ rot_z(tilt[1]) @ rot_x(tilt[0])
        corner = lambda x, y, z: np.add(centre, rot @ np.array([x, y, z]))  # noqa: E731
        faces = [((-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1)), ((1, -1, -1), (-1, -1, -1), (-1, 1, -1), (1, 1, -1)),
                 ((1, -1, 1), (1, -1, -1), (1, 1, -1), (1, 1, 1)), ((-1, -1, -1), (-1, -1, 1), (-1, 1, 1), (-1, 1, -1)),
                 ((-1, 1, 1), (1, 1, 1), (1, 1, -1), (-1, 1, -1)), ((-1, -1, -1), (1, -1, -1), (1, -1, 1), (-1, -1, 1))]
        for f in faces:
            pts = [corner(x * hx, y * hy, z * hz) for x, y, z in f]
            # the picture runs along the box's long side
            uv = [((x * hx + hx) / (2 * hx) * us if grain_x else (z * hz + hz) / (2 * hz) * us, (y * hy + hy) / (2 * hy) * vs) for x, y, z in f]
            if abs(f[0][1]) == 1 and all(c[1] == f[0][1] for c in f):  # top and bottom
                uv = [((x + 1) / 2 * us, (z + 1) / 2 * vs) for x, y, z in f]
            self.face(pts, mat, uv, False)


def rot_x(a):
    c, s = math.cos(a), math.sin(a)
    return np.array([[1, 0, 0], [0, c, -s], [0, s, c]])


def rot_y(a):
    c, s = math.cos(a), math.sin(a)
    return np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]])


def rot_z(a):
    c, s = math.cos(a), math.sin(a)
    return np.array([[c, -s, 0], [s, c, 0], [0, 0, 1]])


def basis(axis):
    """Columns x, y, z of a frame whose y is axis (default the world's y)."""
    if axis is None:
        return np.eye(3)
    y = np.asarray(axis, float) / np.linalg.norm(axis)
    x = np.cross(y, [0, 0, 1] if abs(y[2]) < 0.9 else [1, 0, 0])
    x /= np.linalg.norm(x)
    return np.column_stack([x, y, np.cross(x, y)])


# ---------------------------------------------------------------- the garden

W = 6.2  # the planter's half width to its boards' outer face (green_cloud.cpp keeps him 9.5 from its middle)
SOIL_TOP = 2.6  # green_cloud.cpp: the plants' roots, the stream's end


def bed(b):
    """Two rows of thick crate planks a side, butted against square corner posts with pointed caps; a dark floor."""
    t = 0.55  # board thickness
    for side in range(4):
        yaw = side * math.pi / 2
        for row in range(2):
            y0 = 0.12 + row * 1.38
            jitter = rng.uniform(-0.05, 0.05)
            b.box(rot_y(yaw) @ np.array([0, y0 + 0.66, W - t / 2 + jitter]), (2 * W - 1.0, 1.32, t), 'board', yaw,
                  (rng.uniform(-0.02, 0.02), rng.uniform(-0.012, 0.012)), us=1.0, vs=0.25)
        # a post at this side's corner: square, a little proud, its cap pointed
        x, z = (W - 0.35) * (1 if side in (0, 1) else -1), (W - 0.35) * (1 if side in (0, 3) else -1)
        b.box((x, 1.55, z), (0.95, 3.1, 0.95), 'post', rng.uniform(-0.06, 0.06), vs=1.0, us=0.5, grain_x=True)
        h, r = 3.1, 0.5
        tip = (x, h + 0.45, z)
        corners = [(x - r, h, z - r), (x + r, h, z - r), (x + r, h, z + r), (x - r, h, z + r)]
        for k in range(4):
            b.face([corners[k], corners[(k + 1) % 4], tip][::-1], 'post', [(0, 0), (0.5, 0), (0.25, 0.3)][::-1], False)
    f = W - t
    b.face([(-f, 0.3, f), (f, 0.3, f), (f, 0.3, -f), (-f, 0.3, -f)], 'floor', [(0, 1), (1, 1), (1, 0), (0, 0)], False)


def soil(b):
    """Tilled earth filling the planter: three ridges, a little heaped, lumps of clod."""
    f = W - 0.5

    def height(x, z):
        ridge = 0.3 * math.cos(3 * math.pi * x / f)
        dome = 0.25 * math.cos(math.pi * x / (2 * f)) * math.cos(math.pi * z / (2 * f))
        edge = min(1.0, (f - max(abs(x), abs(z))) / 0.8)
        n = 0.06 * math.sin(x * 2.3 + z * 1.7) + 0.05 * math.sin(z * 3.1 - x * 0.7)
        return 2.15 + (ridge + dome + n + 0.2) * edge

    b.grid(lambda u, v: (-f + 2 * f * u, height(-f + 2 * f * u, f - 2 * f * v), f - 2 * f * v), 18, 10, 'earth', 2.0, 2.0)
    for _ in range(7):  # clods
        x, z = rng.uniform(-f + 0.8, f - 0.8), rng.uniform(-f + 0.8, f - 0.8)
        r = rng.uniform(0.18, 0.32)
        b.lathe([(0.0, -r * 0.3), (r, 0.0), (r * 0.7, r * 0.5), (0.0, r * 0.7)], 5, 'earth', 0.3, 0.3, at=(x, height(x, z), z))


def leaflet(b, root, d, side, up, length, width, droop):
    """One serrated leaflet: from root along d, folded on its midrib, its tip drooping; both faces."""
    n = 11
    mid, left, right = [], [], []
    for i in range(n + 1):
        t = i / n
        hw = width * math.sin(math.pi * t ** 0.75) ** 0.8 * (1.0 if i % 2 == 1 or i == n else 0.7)  # saw teeth
        sag = droop * t * t * length
        p = root + d * length * t - up * sag + up * 0.08 * width * math.sin(math.pi * t)
        fold = up * hw * 0.28
        mid.append((p, t))
        left.append((p + side * hw - fold, t, hw / width))
        right.append((p - side * hw - fold, t, hw / width))
    for i in range(n):
        (p0, t0), (p1, t1) = mid[i], mid[i + 1]
        for edge, s in ((left, 1), (right, -1)):
            e0, e1 = edge[i], edge[i + 1]
            uv = [(0.5, 1 - t0), (0.5, 1 - t1), (0.5 + s * 0.42 * e1[2], 1 - t1), (0.5 + s * 0.42 * e0[2], 1 - t0)]
            quad = [p0, p1, e1[0], e0[0]]
            if s < 0:
                quad, uv = quad[::-1], uv[::-1]
            b.face(quad, 'leaf', uv)
            b.face(quad[::-1], 'leaf', uv[::-1])


def hand(b, node, yaw, lift, size, count):
    """A palm of leaflets on a stalk from node: out along yaw, raised by lift."""
    out = np.array([math.cos(yaw), 0, math.sin(yaw)])
    up = np.array([0, 1.0, 0])
    stalk = size * 0.55
    tip = node + (out * math.cos(lift) + up * math.sin(lift)) * stalk
    b.tube([node, (node + tip) / 2 + up * 0.15 * stalk, tip], [0.07 * size, 0.06 * size, 0.05 * size], 4, 'stem', caps=False)
    spread = {3: (0, 0.6, -0.6), 5: (0, 0.5, -0.5, 1.0, -1.0), 7: (0, 0.42, -0.42, 0.85, -0.85, 1.3, -1.3)}[count]
    for k, a in enumerate(spread):
        d = out * math.cos(a) + np.cross(up, out) * math.sin(a)
        d = d * math.cos(0.15 + 0.15 * abs(a)) + up * math.sin(0.15 + 0.15 * abs(a)) * (1 - 0.7 * abs(a))
        d /= np.linalg.norm(d)
        side = np.cross(up, d)
        side /= np.linalg.norm(side)
        length = size * (1.0 - 0.22 * abs(a)) * rng.uniform(0.92, 1.05)
        leaflet(b, tip, d, side, np.cross(d, side), length, length * 0.17, 0.25 + 0.12 * abs(a))
    return tip


def plant(b, height, tiers, size, count, tips_out=None):
    """A stem of crossed pairs of leaf palms, widest low down; tips_out gets the ripe plant's branch tips (bud spots)."""
    base = SOIL_TOP
    top = np.array([0, base + height, 0])
    b.tube([(0, base - 0.2, 0), (0.05, base + height * 0.5, 0.03), top], [0.08 + height * 0.012, 0.06 + height * 0.008, 0.04], 5, 'stem',
           vs=1.0)
    for t in range(tiers):
        f = t / max(1, tiers - 1)
        y = base + height * (0.14 + 0.72 * f)
        s = size * (1.0 - 0.55 * f)
        for k in range(2):
            yaw = t * (math.pi / 2) + k * math.pi + rng.uniform(-0.15, 0.15)
            node = np.array([0.04, y, 0.02])
            lift = 0.15 + 0.5 * f
            if tips_out is not None and 1 <= t <= tiers - 2:  # a side branch, ending in a flower spot
                out = np.array([math.cos(yaw + 0.5), 0, math.sin(yaw + 0.5)])
                end = node + out * (1.1 - 0.4 * f) * height * 0.11 + np.array([0, 1.3 - 0.4 * f, 0])
                b.tube([node, (node + end) / 2 + np.array([0, 0.25, 0]), end], [0.1, 0.08, 0.06], 4, 'stem', caps=False)
                tips_out.append(end)
            hand(b, node, yaw, lift, s, count if t < tiers - 1 else 5)
    if tips_out is not None:
        tips_out.insert(0, top)
    return top


def bud(b, at=(0, 0, 0), r=0.8, h=2.4):
    """A flower head standing on at: calyx lobes spiralling up a cone, sugar leaves out of it, rusty hairs."""
    at = np.asarray(at, float)
    b.lathe([(0.0, 0.0), (0.55 * r, 0.1 * h), (0.62 * r, 0.45 * h), (0.38 * r, 0.8 * h), (0.0, 1.02 * h)], 7, 'bud', 1.0, 1.5, at=at)  # its core
    lobes = 18
    for k in range(lobes):
        t = k / (lobes - 1)
        a = k * 2.4
        rr = r * (1 - 0.6 * t) * 0.62
        out = 0.55 * r * (1 - 0.55 * t)
        c = at + np.array([out * math.cos(a), h * (0.1 + 0.85 * t), out * math.sin(a)])
        b.lathe([(0.0, -0.45 * rr), (0.7 * rr, -0.25 * rr), (0.8 * rr, 0.1 * rr), (0.5 * rr, 0.5 * rr), (0.0, 0.75 * rr)], 5, 'bud',
                0.4, 0.4, at=c, wobble=lambda a_, h_: 1 + 0.15 * math.sin(3 * a_ + h_ * 7))
    up = np.array([0, 1.0, 0])
    for k in range(6):  # sugar leaves
        a = k * 2.1 + 0.4
        out = np.array([math.cos(a), 0, math.sin(a)])
        root = at + np.array([0, h * (0.12 + 0.12 * k), 0]) + out * r * 0.4
        d = out * 0.7 + up * 0.7
        d /= np.linalg.norm(d)
        side = np.cross(up, d)
        side /= np.linalg.norm(side)
        leaflet(b, root, d, side, np.cross(d, side), r * (1.0 - 0.08 * k), r * 0.22, 0.3)
    for k in range(22):  # pistils
        a, t = rng.uniform(0, 2 * math.pi), rng.uniform(0.1, 0.95)
        rr = r * (1 - 0.6 * t) * 0.85
        o = at + np.array([rr * math.cos(a), h * t, rr * math.sin(a)])
        d = np.array([math.cos(a), 0.6 + rng.uniform(0, 0.5), math.sin(a)])
        tip = o + d / np.linalg.norm(d) * rng.uniform(0.35, 0.6) + np.array([0, -0.1, 0])
        side = np.array([-math.sin(a), 0, math.cos(a)]) * 0.05
        b.face([o - side, o + side, tip], 'hair', [(0, 0), (1, 0), (0.5, 1)])
        b.face([tip, o + side, o - side], 'hair', [(0.5, 1), (1, 0), (0, 0)])


# ---------------------------------------------------------------- the tools (each round its origin; green_cloud.cpp
# holds them by their grips and pours from their mouths)

CAN_SCALE = 0.85


def can(b, info):
    """A copper watering can: a round body on an iron foot ring, a top handle arching over its lid, a back handle,
    and a long spout rising forward (+z) to a flared iron rose."""
    s = CAN_SCALE
    body = [(0.0, -1.3), (1.3, -1.3), (1.45, -1.15), (1.52, -0.7), (1.52, 0.55), (1.42, 0.95), (1.1, 1.22), (0.78, 1.36)]
    b.lathe([(r * s, h * s) for r, h in body], 12, 'copper', 2.0, 1.0, cap='iron')
    b.lathe([(1.56 * s, -1.32 * s), (1.58 * s, -1.12 * s), (1.53 * s, -0.98 * s)], 12, 'iron', 2.0, 0.3)  # foot ring
    b.lathe([(1.54 * s, 0.1 * s), (1.57 * s, 0.22 * s), (1.54 * s, 0.34 * s)], 12, 'iron', 2.0, 0.3)  # a seam band
    b.lathe([(0.8 * s, 1.36 * s), (0.86 * s, 1.46 * s), (0.78 * s, 1.52 * s)], 12, 'iron', 2.0, 0.3)  # rolled rim
    root, end = np.array([0, -0.85, 1.35]) * s, np.array([0, 1.75, 3.75]) * s
    mid = (root + end) / 2
    b.tube([root, mid, end], [0.3 * s, 0.19 * s, 0.13 * s], 7, 'copper', vs=1.5, caps=False)
    d = (end - (mid + end) / 2)
    d /= np.linalg.norm(d)
    b.lathe([(0.14 * s, 0.0), (0.28 * s, 0.22 * s), (0.5 * s, 0.42 * s), (0.5 * s, 0.5 * s)], 9, 'iron', 1.0, 0.4, at=end, axis=d, cap='iron')
    info['can_mouth'] = (end + d * 0.5 * s).tolist()
    top = [np.array(p) * s for p in [(0, 1.25, -0.95), (0, 2.25, -0.8), (0, 2.6, -0.1), (0, 2.25, 0.55), (0, 1.3, 0.75)]]
    b.tube(top, 0.13 * s, 6, 'iron', caps=False)
    back = [np.array(p) * s for p in [(0, 0.95, -1.38), (0, 1.0, -1.95), (0, 0.2, -2.05), (0, -0.7, -1.48)]]
    b.tube(back, 0.13 * s, 6, 'iron', caps=False)
    info['can_grip_top'] = (np.array([0, 2.6, -0.15]) * s).tolist()
    info['can_grip_back'] = (np.array([0, 0.2, -2.05]) * s).tolist()


def sack(b, info):
    """A stuffed burlap sack, its neck gathered and tied with straw rope, the cloth above the tie ruffled open."""
    body = [(0.0, -1.55), (0.95, -1.55), (1.35, -1.35), (1.55, -0.8), (1.55, 0.1), (1.35, 0.75), (0.95, 1.15), (0.55, 1.35)]
    b.lathe(body, 11, 'sack', 1.0, 1.0, wobble=lambda a, h: 1 + 0.07 * math.sin(2 * a + 1.3) + 0.05 * math.sin(5 * a + h * 2))
    b.lathe([(0.58, 1.3), (0.62, 1.4), (0.58, 1.5)], 9, 'straw', 3.0, 0.4)  # the rope
    b.lathe([(0.5, 1.42), (0.62, 1.7), (0.85, 1.95), (0.92, 2.02)], 11, 'sack', 1.0, 0.25,
            wobble=lambda a, h: 1 + (0.18 * math.sin(7 * a) if h > 1.8 else 0.0))
    b.tube([(0.55, 1.4, 0.2), (0.9, 1.2, 0.45), (1.0, 0.85, 0.6)], [0.07, 0.06, 0.05], 4, 'straw')  # its ends hang down
    b.tube([(0.5, 1.4, 0.35), (0.7, 1.15, 0.85), (0.65, 0.8, 1.0)], [0.07, 0.06, 0.05], 4, 'straw')
    info['sack_mouth'] = [0.0, 2.0, 0.0]
    info['sack_grips'] = [[-1.6, 0.1, 0.0], [1.6, 0.1, 0.0]]


def flask(b, info):
    """A terracotta flask: a round belly, a narrow neck with a lip, a wooden cork, a paper label tied round."""
    body = [(0.0, -1.0), (0.6, -0.98), (0.88, -0.7), (0.96, -0.2), (0.85, 0.35), (0.5, 0.75), (0.32, 0.95), (0.3, 1.38), (0.38, 1.45),
            (0.36, 1.55), (0.0, 1.55)]
    b.lathe(body, 10, 'clay', 1.0, 1.0)
    b.lathe([(0.27, 1.4), (0.3, 1.62), (0.33, 1.85), (0.0, 1.88)], 8, 'cork', 0.5, 0.5)
    b.grid(lambda u, v: (0.985 * math.sin(-0.9 + 1.8 * u) * (1 - 0.05 * abs(v - 0.5)), -0.42 + 0.55 * v,
                         0.985 * math.cos(-0.9 + 1.8 * u) * (1 - 0.05 * abs(v - 0.5))), 5, 1, 'paper', 1.0, 1.0)  # a label on its front
    b.lathe([(0.34, 1.05), (0.37, 1.12), (0.34, 1.19)], 8, 'straw', 2.0, 0.3)  # its string
    info['flask_mouth'] = [0.0, 1.8, 0.0]
    info['flask_grip'] = [-0.95, 0.0, 0.0]


# ---------------------------------------------------------------- the business by the garden (v0.7, v0.8)

def rack(b, info):
    """A drying rack: two A-frame legs of square posts braced across, a beam over them, and eight cords with iron
    hooks hanging from it, the buds hung upside down on them (green_cloud.cpp draws those)."""
    for x in (-4.6, 4.6):
        for z in (-1.9, 1.9):  # each leg's two posts lean in to meet under the beam
            lean = math.atan2(-z, 8.4)
            b.box((x, 4.36, z / 2), (0.62, 8.75, 0.62), 'post', 0.0, (lean, 0.0), us=0.5, vs=1.0)
        b.box((x, 2.7, 0.0), (0.42, 0.42, 3.0), 'post', 0.0, us=0.5, vs=0.3, grain_x=False)  # a brace across
        b.box((x, 0.18, 0.0), (0.9, 0.36, 4.4), 'board', 0.0, vs=0.2, grain_x=False)  # its foot
    b.box((0.0, 8.55, 0.0), (10.6, 0.6, 0.7), 'board', 0.0, vs=0.15)  # the beam
    hooks = []
    for k in range(8):
        x = -3.85 + k * 1.1
        b.tube([(x, 8.25, 0.0), (x + 0.02, 7.5, 0.0)], 0.06, 4, 'straw', caps=False)
        b.tube([(x, 7.55, 0.0), (x + 0.18, 7.25, 0.0), (x, 7.05, 0.0)], 0.06, 4, 'iron', caps=False)
        hooks.append([round(x, 2), 7.1, 0.0])
    info['rack_hooks'] = hooks
    # a woven basket at one foot, for the buds before they are hung
    b.lathe([(0.0, 0.0), (0.9, 0.0), (1.15, 0.6), (1.2, 1.1), (1.05, 1.12), (1.0, 0.65), (0.0, 0.5)], 10, 'straw', 2.0, 0.5,
            at=(-6.3, 0.0, 1.2), wobble=lambda a, h: 1 + 0.04 * math.sin(6 * a))


def table(b, info):
    """Sage's mixing table: a plank top on four posts with a shelf below; a clay mortar and pestle, two corked jars
    and a paper of notes on it, a sack of mixer leaning on a leg."""
    for x in (-3.0, 3.0):
        for z in (-1.5, 1.5):
            b.box((x, 2.55, z), (0.6, 5.1, 0.6), 'post', rng.uniform(-0.05, 0.05), us=0.5, vs=1.0)
    for k, z in enumerate((-1.35, 0.0, 1.35)):  # the top: three planks
        b.box((0.0, 5.3, z + rng.uniform(-0.04, 0.04)), (7.4, 0.42, 1.32), 'board', rng.uniform(-0.01, 0.01), vs=0.3)
    b.box((0.0, 1.4, 0.0), (6.4, 0.3, 3.2), 'board', 0.0, vs=0.5)  # the shelf
    top = 5.51
    b.lathe([(0.0, 0.0), (0.7, 0.05), (0.95, 0.5), (1.0, 0.95), (0.8, 1.0), (0.72, 0.6), (0.0, 0.42)], 10, 'clay', 1.0, 0.6, at=(-1.4, top, 0.2))
    b.tube([(-1.5, top + 0.5, 0.3), (-1.0, top + 1.5, 0.7)], [0.16, 0.2], 6, 'post', caps=True)  # the pestle
    for at, h in (((1.4, top, -0.6), 1.5), ((2.4, top, 0.3), 1.1)):
        b.lathe([(0.0, 0.0), (0.55, 0.0), (0.62, 0.3), (0.6, h * 0.8), (0.4, h), (0.32, h + 0.15), (0.0, h + 0.15)], 9, 'clay', 1.0, 0.7, at=at)
        b.lathe([(0.3, h + 0.1), (0.33, h + 0.35), (0.0, h + 0.38)], 7, 'cork', 0.5, 0.3, at=at)
    b.face([(0.0, top + 0.02, 0.4), (1.3, top + 0.02, 0.55), (1.2, top + 0.02, 1.45), (-0.1, top + 0.02, 1.3)], 'paper', [(0, 0), (1, 0), (1, 1), (0, 1)], False)
    b.lathe([(0.0, 0.0), (0.75, 0.0), (0.95, 0.5), (0.95, 1.4), (0.6, 1.9), (0.4, 2.1)], 9, 'sack', 1.0, 1.0, at=(3.9, 0.0, 1.2),
            wobble=lambda a, h: 1 + 0.08 * math.sin(2 * a + 0.5))
    info['table_top'] = top


def shed(b, info):
    """A storage shed: walls of crate boards on corner posts, a plank door, a lean-to roof of overlapping planks,
    and two crates stacked against its side."""
    w, d, front, back = 4.6, 3.4, 9.8, 6.4  # half width, half depth, wall heights
    for x in (-w, w):
        for z, h in ((d, front), (-d, back)):
            b.box((x, h / 2, z), (0.8, h, 0.8), 'post', 0.0, us=0.5, vs=1.0)
    rows = 6
    for r in range(rows):  # the walls, a row of boards at a time
        y = 0.25 + r * 1.32
        for z, h in ((d, front), (-d, back)):
            if y + 0.6 < h:
                b.box((0.0, y + 0.66, z), (2 * w - 0.6, 1.32, 0.4), 'board', 0.0, (rng.uniform(-0.01, 0.01), rng.uniform(-0.01, 0.01)), vs=0.25)
        for x in (-w, w):
            if y + 0.6 < back + (front - back) * 0.5:
                b.box((x, y + 0.66, 0.0), (2 * d - 0.6, 1.32, 0.4), 'board', math.pi / 2, (rng.uniform(-0.01, 0.01), 0.0), vs=0.25)
    b.box((0.0, 3.0, d + 0.28), (3.0, 5.8, 0.18), 'board', 0.0, us=0.6, vs=1.0, grain_x=False)  # the door, darker boards
    b.box((0.0, 3.0, d + 0.4), (0.35, 5.6, 0.12), 'post', 0.0)
    b.box((1.1, 3.0, d + 0.42), (0.25, 0.25, 0.25), 'iron', 0.0)  # its latch
    slope = math.atan2(front - back, 2 * d)
    for k in range(5):  # the roof: planks from front to back, each over the last
        x = -w - 0.6 + k * (2 * w + 1.2) / 5 + (2 * w + 1.2) / 10
        b.box((x, (front + back) / 2 + 0.45 + 0.06 * (k % 2), 0.0), ((2 * w + 1.2) / 5 + 0.1, 0.3, 2 * d + 2.2), 'board', 0.0, (slope, 0.0),
              vs=0.2, grain_x=False)
    for y, s in ((1.0, 2.0), (2.95, 1.9)):  # crates at its side
        b.box((w + 1.6, y, 1.1), (s, s, s), 'board', rng.uniform(-0.2, 0.2), us=0.4, vs=0.4)
    info['shed_size'] = [2 * w, front, 2 * d]


def sprinkler(b, info):
    """A copper sprinkler on a planter's corner: a pipe rising from the ground and bending out to a rose."""
    path = [(0.0, 0.0, 0.0), (0.0, 5.4, 0.0), (0.18, 6.1, 0.0), (0.8, 6.45, 0.0), (1.5, 6.35, 0.0)]
    b.tube(path, 0.24, 7, 'copper', vs=1.0, caps=False)
    b.lathe([(0.12, 0.0), (0.32, 0.22), (0.62, 0.42), (0.62, 0.52), (0.0, 0.53)], 10, 'iron', 1.0, 0.4, at=(1.5, 6.35, 0.0), axis=(1, -0.35, 0), cap='copper')
    b.lathe([(0.34, 0.0), (0.4, 0.12), (0.34, 0.24)], 7, 'iron', 2.0, 0.3, at=(0.0, 3.0, 0.0))  # a joint band
    b.lathe([(0.3, 0.0), (0.3, 0.3), (0.0, 0.3)], 6, 'iron', 1.0, 0.3, at=(0.0, 1.6, 0.0))  # a tap
    b.tube([(0.0, 1.75, 0.0), (0.0, 1.75, 0.6)], 0.07, 4, 'iron', caps=True)
    b.lathe([(0.0, 0.0), (0.2, 0.0), (0.2, 0.08), (0.0, 0.08)], 6, 'iron', 1.0, 0.2, at=(-0.32, 1.75, 0.6), axis=(0, 0, 1))
    info['sprinkler_rose'] = [2.0, 6.2, 0.0]


# ---------------------------------------------------------------- built, baked, out

def models():
    info, tips = {}, []
    out = {}
    for name, fn in [('gcbed', bed), ('gcsoil', soil), ('gcplant1', lambda b: plant(b, 1.8, 2, 1.9, 3)),
                     ('gcplant2', lambda b: plant(b, 5.8, 4, 3.3, 5)), ('gcplant3', lambda b: plant(b, 10.5, 6, 4.3, 7, tips)),
                     ('gcbud', bud), ('gccan', lambda b: can(b, info)), ('gcsack', lambda b: sack(b, info)),
                     ('gcflask', lambda b: flask(b, info)), ('gcrack', lambda b: rack(b, info)), ('gctable', lambda b: table(b, info)),
                     ('gcshed', lambda b: shed(b, info)), ('gcsprinkler', lambda b: sprinkler(b, info))]:
        b = Builder()
        fn(b)
        out[name] = b
    info['bud_spots'] = [np.round(p, 2).tolist() for p in tips]
    return out, info


def material(k, pictures, image):
    name, (u0, v0, u1, v1), tint, ao_amount, noise_amount = MATERIALS[k]
    m = bpy.data.materials.new(k)
    m.use_nodes = True
    n, l = m.node_tree.nodes, m.node_tree.links
    n.clear()
    uv = n.new('ShaderNodeUVMap')
    uv.uv_map = 'grain'
    # the part of the picture: uv repeats inside it
    frac = n.new('ShaderNodeVectorMath')
    frac.operation = 'FRACTION'
    l.new(uv.outputs[0], frac.inputs[0])
    place = n.new('ShaderNodeVectorMath')
    place.operation = 'MULTIPLY_ADD'
    l.new(frac.outputs[0], place.inputs[0])
    place.inputs[1].default_value = (u1 - u0, v1 - v0, 0)  # (Blender's v runs up; the part's top is at 1 - v0)
    place.inputs[2].default_value = (u0, 1 - v1, 0)
    pic = n.new('ShaderNodeTexImage')
    pic.image = bpy.data.images.load(pictures[name], check_existing=True)
    pic.interpolation = 'Cubic'
    l.new(place.outputs[0], pic.inputs[0])
    colour = pic.outputs[0]

    def mix(kind, fac, a, c):
        x = n.new('ShaderNodeMixRGB')
        x.blend_type = kind
        for socket, value in zip(x.inputs, (fac, a, c)):
            if isinstance(value, (int, float, tuple)):
                socket.default_value = value
            else:
                l.new(value, socket)
        return x.outputs[0]

    def ramp(value, *stops):
        x = n.new('ShaderNodeValToRGB')
        while len(x.color_ramp.elements) < len(stops):
            x.color_ramp.elements.new(0.5)
        for e, (pos, c) in zip(x.color_ramp.elements, stops):
            e.position, e.color = pos, (c, c, c, 1)
        l.new(value, x.inputs[0])
        return x.outputs[0]
    colour = mix('MULTIPLY', 1.0, colour, tint + (1,))
    if noise_amount:  # blotches, so no two boards or lumps wear alike
        geo = n.new('ShaderNodeNewGeometry')
        noise = n.new('ShaderNodeTexNoise')
        noise.inputs['Scale'].default_value = 0.6
        l.new(geo.outputs['Position'], noise.inputs[0])
        colour = mix('MULTIPLY', 1.0, colour, ramp(noise.outputs[0], (0.35, 1 - noise_amount), (0.65, 1 + noise_amount * 0.4)))
    ao = n.new('ShaderNodeAmbientOcclusion')
    ao.samples = 32
    ao.inputs['Distance'].default_value = 1.6
    colour = mix('MULTIPLY', 1.0, colour, ramp(ao.outputs['AO'], (0.0, 1 - ao_amount), (0.9, 1.0)))
    emit = n.new('ShaderNodeEmission')
    l.new(colour, emit.inputs[0])
    out = n.new('ShaderNodeOutputMaterial')
    l.new(emit.outputs[0], out.inputs[0])
    target = n.new('ShaderNodeTexImage')
    target.image = image
    tuv = n.new('ShaderNodeUVMap')
    tuv.uv_map = 'atlas'
    l.new(tuv.outputs[0], target.inputs[0])
    n.active = target
    return m


# how much of the atlas each model's surface gets, against its size (small and close-up things get more)
DENSITY = {'gcbed': 0.8, 'gcsoil': 0.9, 'gcplant1': 2.0, 'gcplant2': 1.6, 'gcplant3': 1.3, 'gcbud': 2.4, 'gccan': 2.2, 'gcsack': 2.0,
           'gcflask': 2.4, 'gcrack': 1.0, 'gctable': 1.4, 'gcshed': 0.6, 'gcsprinkler': 2.2}


def main():
    pictures = json.load(open(PICTURES_JSON, encoding='utf-8'))
    built, info = models()
    bpy.ops.wm.read_factory_settings(use_empty=True)
    P, F, M, UV, S, OWNER = [], [], [], [], [], []
    names = list(built)
    for k, name in enumerate(names):  # apart, so one's shadow never falls on another
        b, off = built[name], np.array([k * 40.0, 0, 0])
        base = len(P)
        P += [tuple(np.add(p, off)) for p in b.P]
        F += [[base + i for i in f] for f in b.F]
        M += b.M
        UV += b.UV
        S += b.S
        OWNER += [k] * len(b.F)
    mesh = bpy.data.meshes.new('garden')
    mesh.from_pydata([(x, -z, y) for x, y, z in P], [], F)
    grain = mesh.uv_layers.new(name='grain')
    mesh.uv_layers.new(name='atlas')
    for poly, uvs in zip(mesh.polygons, UV):
        for li, uv in zip(poly.loop_indices, uvs):
            grain.data[li].uv = uv
    image = bpy.data.images.new('garden', SIZE, SIZE, alpha=False)
    for k in MAT:
        mesh.materials.append(material(k, pictures, image))
    for poly, m, s in zip(mesh.polygons, M, S):
        poly.material_index = m
        poly.use_smooth = s
    owner = mesh.attributes.new('owner', 'INT', 'FACE')
    for i, k in enumerate(OWNER):
        owner.data[i].value = k
    thing = bpy.data.objects.new('garden', mesh)
    bpy.context.scene.collection.objects.link(thing)
    bpy.context.view_layer.objects.active = thing
    thing.select_set(True)
    # welded where pieces were built in rings, so smooth faces share normals; boxes stay flat by their faces' flag
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-4)
    bm.to_mesh(mesh)
    bm.free()
    # the atlas: unwrapped, each model's islands sized by DENSITY, packed
    mesh.uv_layers.active = mesh.uv_layers['atlas']
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.smart_project(angle_limit=math.radians(55), island_margin=0.0, scale_to_bounds=False)
    bpy.ops.uv.average_islands_scale()
    bpy.ops.object.mode_set(mode='OBJECT')
    atlas = mesh.uv_layers['atlas']
    owner = mesh.attributes['owner']
    for poly in mesh.polygons:
        k = math.sqrt(DENSITY[names[owner.data[poly.index].value]])
        for li in poly.loop_indices:
            u, v = atlas.data[li].uv
            atlas.data[li].uv = (u * k, v * k)
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.select_all(action='SELECT')
    bpy.ops.uv.pack_islands(rotate=True, margin=0.004)
    bpy.ops.object.mode_set(mode='OBJECT')
    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'
    scene.cycles.samples = 32
    scene.view_settings.view_transform = 'Standard'
    bpy.ops.object.bake(type='EMIT', margin=6, use_clear=True)
    image.filepath_raw = os.path.join(OUT, 'garden.png')
    image.file_format = 'PNG'
    image.save()
    # out, a model at a time, in the game's space (normals per corner: flat faces keep theirs)
    atlas = mesh.uv_layers['atlas']
    owner = mesh.attributes['owner']
    mesh.calc_loop_triangles()
    normals = mesh.corner_normals
    parts = {k: ([], [], [], [], {}) for k in range(len(names))}
    for tri in mesh.loop_triangles:
        k = owner.data[tri.polygon_index].value
        Pk, Nk, UVk, Tk, seen = parts[k]
        ids = []
        for li in tri.loops:
            vi = mesh.loops[li].vertex_index
            uv = atlas.data[li].uv
            nv = normals[li].vector
            key = (vi, round(uv[0], 5), round(uv[1], 5), round(nv.x, 3), round(nv.y, 3), round(nv.z, 3))
            if key not in seen:
                seen[key] = len(Pk)
                c = mesh.vertices[vi].co
                Pk.append((c.x - k * 40.0, c.z, -c.y))
                Nk.append((nv.x, nv.z, -nv.y))
                UVk.append((uv[0], 1 - uv[1]))
            ids.append(seen[key])
        Tk.append(ids)
    for k, name in enumerate(names):
        Pk, Nk, UVk, Tk, _ = parts[k]
        np.savez(os.path.join(OUT, name + '.npz'), P=np.array(Pk, np.float32), N=np.array(Nk, np.float32), UV=np.array(UVk, np.float32),
                 T=np.array(Tk, np.uint32))
        print(name, len(Pk), 'points', len(Tk), 'triangles')
    json.dump(info, open(os.path.join(OUT, 'garden.json'), 'w'), indent=1)
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT, 'garden.blend'))


main()
