"""The rowboat itself, modelled and baked in Blender (make_boat.py runs this and packs what it writes).

A small tender to the ships in Queens' harbour, after their own model (scene.scn, obj49): the same thick carved hull,
broad rim, raked stern and curled prow, their notched oar blocks and long oars, and the crate, hide and rope off their
decks. Every surface is baked from the harbour's own pictures (s0901: ship timber, pier planks, crate, oar wood, hide).

blender -b --factory-startup -P boat_blender.py -- TEXTURES OUT     TEXTURES: .../textures/gedit/s09
writes OUT/boat.npz (P, N, UV, T in the game's space: y up, the bow toward +z, the water line at y 0), OUT/boat.png and
OUT/boat.blend
"""
import glob
import math
import os
import random
import sys

import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Vector

TEXTURES, OUT = sys.argv[sys.argv.index('--') + 1:][:2]
SIZE = 1024
WATER = -0.25  # the hull is cut off here: under the water line however the boat bobs (BoatBob, 0.15)
FLOOR = 0.8  # the boards he stands on (make_boat.py FLOOR_Y, fishing_overhaul.cpp kBoatFloor)
rng = random.Random(11)

# pictures: number of s0901's, then the part of it used (u0, v0, u1, v1, v down), and whether its grain runs along v
SHIP, PIER, CRATE, OAR, HIDE, ROPE = range(6)
PICTURES = {SHIP: (7, (0.0, 0.03, 1.0, 0.46), False), PIER: (4, (0.01, 0.0, 0.48, 1.0), True),
            CRATE: (4, (0.505, 0.0, 0.995, 0.24), False), OAR: (8, (0.02, 0.27, 0.23, 0.98), True),
            HIDE: (6, (0.0, 0.0, 1.0, 1.0), False), ROPE: (4, (0.56, 0.28, 0.94, 0.46), False)}

# the ship's stations scaled to a boat: z, keel y, rim y, half width
STATIONS = [(-17.2, 3.2, 6.6, 1.9), (-15.2, 0.9, 5.3, 3.2), (-12.5, -0.7, 4.3, 4.5), (-8.5, -1.6, 3.7, 5.7),
            (-3.5, -1.8, 3.5, 6.2), (2.5, -1.8, 3.5, 6.1), (7.5, -1.5, 3.8, 5.1), (11.5, -0.8, 4.6, 3.5),
            (14.5, 0.3, 5.7, 2.0), (16.6, 1.9, 7.0, 1.15)]


def station(z):
    """Keel, rim and half width at z: a smooth curve through the stations (Catmull-Rom)."""
    s = STATIONS
    i = max(0, min(len(s) - 2, next((k for k in range(len(s) - 1) if z <= s[k + 1][0]), len(s) - 2)))
    t = (z - s[i][0]) / (s[i + 1][0] - s[i][0])
    p = [s[max(0, i - 1)], s[i], s[i + 1], s[min(len(s) - 1, i + 2)]]
    out = []
    for k in (1, 2, 3):
        a, b, c, d = (q[k] for q in p)
        out.append(0.5 * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t * t + (3 * b - a - 3 * c + d) * t ** 3))
    return out


def hull(z, t, out=0.0):
    """On the hull at z: t 0 the keel, 1 the rim (negative: the other side); `out` along its outward normal."""
    keel, rim, w = station(z)

    def at(s):
        a = min(abs(s), 0.9999) * math.pi / 2
        return w * math.sin(a) ** 0.72, keel + (rim - keel) * (1 - math.cos(a) ** 0.8)
    x, y = at(t)
    x0, y0 = at(max(abs(t) - 0.02, 0.0))
    x1, y1 = at(min(abs(t) + 0.02, 1.0))
    dx, dy = x1 - x0, y1 - y0
    n = math.hypot(dx, dy) or 1.0
    x, y = x + out * dy / n, y - out * dx / n
    return (math.copysign(max(x, 0.0), t) if t else 0.0, y, z)


class Build:
    """Grids of points, each its own island: picture coordinates from its real size, so the grain keeps one scale."""

    def __init__(self):
        self.P, self.F, self.M, self.G, self.A, self.wet = [], [], [], [], [], []

    def grid(self, rows, mat, flip=False, grain_rows=True, scale=26.0, region=None):
        """rows[i][j]; the grain runs along i (grain_rows) or j. region: stretch over the picture's own part instead."""
        R, C = len(rows), len(rows[0])
        base = len(self.P)
        du = [0.0]
        for i in range(1, R):
            du.append(du[-1] + max(math.dist(rows[i][j], rows[i - 1][j]) for j in (0, C // 2, C - 1)))
        dv = [0.0]
        for j in range(1, C):
            dv.append(dv[-1] + max(math.dist(rows[i][j], rows[i][j - 1]) for i in (0, R // 2, R - 1)))
        u0, v0, u1, v1 = PICTURES[mat][1]
        upright = PICTURES[mat][2]
        a0, a1, b0, b1 = (v0, v1, u0, u1) if upright else (u0, u1, v0, v1)  # along the grain, and across it
        long, wide = (du[-1], dv[-1]) if grain_rows else (dv[-1], du[-1])
        scale = max(scale, wide / (b1 - b0))
        lo = b0 + rng.random() * (b1 - b0 - wide / scale)
        tiles = a1 - a0 > 0.95  # else its part of the picture must hold the whole length
        run = scale if tiles else max(scale, long / (a1 - a0))
        start = rng.random() if tiles else a0 + rng.random() * (a1 - a0 - long / run)
        for i in range(R):
            for j in range(C):
                self.P.append(rows[i][j])
                self.A.append((du[i], dv[j]))
                if region:
                    g = (u0 + (u1 - u0) * j / (C - 1), v0 + (v1 - v0) * i / (R - 1))
                else:
                    a, b = (du[i], dv[j]) if grain_rows else (dv[j], du[i])
                    g = (start + a / run, lo + b / scale)
                    if upright:
                        g = g[::-1]
                self.G.append(g)
        for i in range(R - 1):
            for j in range(C - 1):
                q = (base + i * C + j, base + i * C + j + 1, base + (i + 1) * C + j + 1, base + (i + 1) * C + j)
                self.F.append(q[::-1] if flip else q)
                self.M.append(mat)

    def sweep(self, path, half, mat, up=None, chamfer=0.2, caps=True, scale=26.0):
        """A beam along path; half[i] = (half width, half depth) there; its corners chamfered, each side its own grid."""
        path = [Vector(p) for p in path]
        if not isinstance(half[0], (tuple, list)):
            half = [half] * len(path)
        rings = []
        for i, p in enumerate(path):
            d = (path[min(i + 1, len(path) - 1)] - path[max(i - 1, 0)]).normalized()
            u = Vector(up[i] if isinstance(up, list) else up or (0, 1, 0))
            s = d.cross(u)
            s = (s if s.length > 1e-4 else d.cross(Vector((1, 0, 0)))).normalized()
            u = s.cross(d).normalized()
            w, h = half[i]
            c = min(w, h) * chamfer
            rings.append([p + s * a + u * b for a, b in ((-w + c, -h), (w - c, -h), (w, -h + c), (w, h - c), (w - c, h),
                                                         (-w + c, h), (-w, h - c), (-w, -h + c))])
        for k in range(8):
            self.grid([[tuple(r[k]), tuple(r[(k + 1) % 8])] for r in rings], mat, flip=True, scale=scale)
        if caps:
            for r, f in ((rings[0], False), (rings[-1], True)):
                self.grid([[tuple(r[0]), tuple(r[1])], [tuple(r[7]), tuple(r[2])], [tuple(r[6]), tuple(r[3])], [tuple(r[5]), tuple(r[4])]],
                          mat, flip=f, scale=scale)

    def box(self, centre, size, mat, turn=0.0, **kw):
        """size (x, y, z), its grain along its longest level side."""
        m = Matrix.Rotation(turn, 3, 'Y')
        x, y, z = size
        along = Vector((x / 2, 0, 0)) if x > z else Vector((0, 0, z / 2))
        a, b = Vector(centre) - m @ along, Vector(centre) + m @ along
        self.sweep([a, b], [((z if x > z else x) / 2, y / 2)] * 2, mat, **kw)


def frange(a, b, n):
    return [a + (b - a) * i / (n - 1) for i in range(n)]


def build():
    b = Build()
    z0, z1 = STATIONS[0][0], STATIONS[-1][0]
    zs = frange(z0, z1, 30)
    # the hull: five broad planks a side, each lapped over the one below, as hewn as the ships' timbers
    edges = [0.0, 0.24, 0.44, 0.62, 0.8, 1.0]
    lap, thick = 0.3, 0.5
    for side in (1, -1):
        for k in range(5):
            lo, hi = edges[k], edges[k + 1]
            wave = [rng.uniform(-0.012, 0.012) for _ in zs]
            low = [0.0 if k == 0 else lo + w for w in wave]
            rows = [[hull(z, side * (a + (hi + 0.015 - a) * f), lap * (1 - f) if k else 0.05) for f in (0.0, 0.5, 1.0)] for z, a in zip(zs, low)]
            b.grid(rows, SHIP, flip=side < 0)
            if k:  # the lap's own edge
                b.grid([[hull(z, side * a, -0.06), hull(z, side * a, lap)] for z, a in zip(zs, low)], SHIP, flip=side < 0)
        b.grid([[hull(z, side * t, -thick) for t in frange(0.0, 1.0, 7)] for z in zs], SHIP, flip=side > 0)  # inside
        # the broad rim, as the ships have
        rim = [Vector(hull(z, side, -0.22)) + Vector((0, 0.1, 0)) for z in zs]
        b.sweep(rim, [(0.62 if abs(z) < 13 else 0.5, 0.24) for z in zs], SHIP, chamfer=0.35)
        for z in (-12.0, -9.3, -5.6, -2.6, 2.6, 5.4, 10.2):  # ribs
            b.sweep([hull(z, side * t, -thick - 0.12) for t in frange(0.1, 0.97, 8)], [(0.28, 0.2)] * 8, PIER,
                    up=[Vector(hull(z, side * t, 0)) - Vector(hull(z, side * t, 1)) for t in frange(0.1, 0.97, 8)])
        # the ships' notched oar blocks on the rim
        x, y, _ = hull(3.2, side, -0.2)
        b.box((x, y + 0.65, 3.2), (1.0, 0.9, 2.2), SHIP, chamfer=0.25)
        for dz in (-0.72, 0.72):
            b.box((x, y + 1.35, 3.2 + dz), (0.9, 0.75, 0.6), SHIP, chamfer=0.25)
    for z, f in ((z0, False), (z0 + thick, True)):  # the raked stern's board, outside and in
        rows = [[hull(z, -t, -0.1 if f else lap), hull(z, t, -0.1 if f else lap)] for t in frange(0.02, 1.0, 8)]
        b.grid(rows, SHIP, flip=not f, grain_rows=False)
    a, c = hull(z0 + 0.1, -1, 0.1), hull(z0 + 0.1, 1, 0.1)
    b.box((0, a[1] - 0.05, z0 + 0.25), (c[0] - a[0] + 0.9, 0.9, 1.1), SHIP, chamfer=0.3)
    # keel, and up into the curled prow
    keel = [(0, station(z)[0] - 0.25, z) for z in frange(-11.0, 13.0, 12)]
    b.sweep(keel, [(0.3, 0.45)] * len(keel), SHIP)
    curl = [(0, -0.4, 12.6), (0, 0.6, 14.6), (0, 2.2, 16.1), (0, 4.4, 17.1), (0, 6.8, 17.6), (0, 9.0, 17.5), (0, 10.7, 16.8),
            (0, 11.9, 15.6), (0, 12.2, 14.5)]
    path = []
    for i in range(len(curl) - 1):
        p = [Vector(curl[max(0, i - 1)]), Vector(curl[i]), Vector(curl[i + 1]), Vector(curl[min(len(curl) - 1, i + 2)])]
        for t in (0.0, 0.5):
            path.append(0.5 * (2 * p[1] + (p[2] - p[0]) * t + (2 * p[0] - 5 * p[1] + 4 * p[2] - p[3]) * t * t + (3 * p[1] - p[0] - 3 * p[2] + p[3]) * t ** 3))
    path.append(Vector(curl[-1]))
    n = len(path) - 1
    half = []
    for i in range(n + 1):
        t = i / n
        half.append((0.55 + 0.45 * math.sin(math.pi * min(t * 1.15, 1.0)) - 0.25 * t, 0.7 + 1.0 * math.sin(math.pi * min(1.0, 0.1 + t * 0.95)) ** 1.0))
    bend = []  # square to its run all the way round the curl
    for i in range(n + 1):
        d = path[min(i + 1, n)] - path[max(i - 1, 0)]
        bend.append(Vector((0, d.z, -d.y)))
    b.sweep(path, half, SHIP, up=bend, chamfer=0.45)
    for k in (9, 11):  # rope bound about its neck, where a ship's is tied up
        ring(b, path[k], (path[k + 1] - path[k]).normalized(), half[k][0] + 0.1, half[k][1] + 0.1)
    # decks at the ends, the floor, the seats
    for za, zb, n in ((11.6, 16.2, 5), (-16.6, -14.3, 4)):
        edge = frange(za, zb, 4)
        for i in range(n):
            f0, f1 = -1 + 2 * i / n, -1 + 2 * (i + 1) / n
            rows = []
            for z in edge:
                x, y, _ = hull(z, 0.97, -thick)
                rows.append([(x * (f0 + 0.012), y - 0.12, z), (x * (f1 - 0.012), y - 0.12, z)])
            b.grid(rows, PIER, flip=True)
    floor(b, thick)
    for z, wide in ((-9.3, 2.2), (6.9, 2.1)):
        y = station(z)[1] - 1.25
        x = inside(z, y, thick) + 0.25
        for dz in (-wide / 4, wide / 4):
            b.box((0, y, z + dz), (2 * x, 0.4, wide / 2 - 0.06), PIER, chamfer=0.22)
    oar(b, (3.7, 3.05, -10.8), (2.5, 3.2, 10.6))
    oar(b, (-3.8, 3.05, -10.4), (-2.4, 3.2, 10.9))
    # off the ships' decks: a crate for the catch, a rolled hide on the bow deck's edge, a coil of rope
    crate(b, (0.9, FLOOR + 1.35, -12.0), 2.7, 0.22)
    roll(b, (-1.5, 1.75, 9.6), (1.5, 1.75, 9.7), 0.9)
    coil(b, (-1.7, FLOOR + 0.22, 4.3))
    return b


def inside(z, y, thick):
    """Half the hull's inner width at height y."""
    best = 0.0
    for t in frange(0.0, 1.0, 60):
        x, hy, _ = hull(z, t, -thick)
        if hy <= y:
            best = x
    return best


def floor(b, thick):
    """Boards along the boat on a bottom board without gaps: the sea's own surface lies under it, and must not show."""
    zs = [z for z in frange(-13.5, 12.5, 40) if inside(z, FLOOR, thick) > 0.5]
    b.grid([[(-inside(z, FLOOR - 0.12, thick) - 0.3, FLOOR - 0.12, z), (inside(z, FLOOR - 0.12, thick) + 0.3, FLOOR - 0.12, z)] for z in zs], PIER, flip=True)
    for i in range(6):
        x0, x1 = -4.5 + 1.5 * i + 0.05, -4.5 + 1.5 * (i + 1) - 0.05
        run = [z for z in zs if inside(z, FLOOR, thick) > max(abs(x0), abs(x1)) - 0.1 and abs(z) < 9.6]
        if len(run) > 2:
            y = FLOOR - 0.06 + rng.uniform(-0.03, 0.03)
            b.sweep([(0.5 * (x0 + x1), y, run[0]), (0.5 * (x0 + x1), y, run[-1])], [((x1 - x0) / 2, 0.08)] * 2, PIER, chamfer=0.4)


def oar(b, a, c):
    """One of the ships' own: a long round loom and a leaf of a blade."""
    a, c = Vector(a), Vector(c)
    d = c - a
    b.sweep([a + d * t for t in (0.0, 0.1, 0.72)], [(0.16, 0.16), (0.2, 0.2), (0.17, 0.17)], OAR, chamfer=0.55, scale=14)
    ts = (0.70, 0.78, 0.86, 0.94, 1.0)
    b.sweep([a + d * t for t in ts], [(0.2, 0.14), (0.5, 0.11), (0.72, 0.09), (0.66, 0.08), (0.36, 0.07)], OAR, chamfer=0.4, scale=14)


def crate(b, centre, s, turn):
    m = Matrix.Rotation(turn, 3, 'Y')
    h = s / 2
    for axis in range(6):
        r = (Matrix.Rotation(axis * math.pi / 2, 3, 'Y') if axis < 4 else Matrix.Rotation(math.pi / 2 * (1 if axis == 4 else -1), 3, 'X'))
        rows = [[tuple(Vector(centre) + m @ (r @ Vector((x * h, y * h, h)))) for x in (-1, 1)] for y in (1, -1)]
        b.grid(rows, CRATE, flip=True, region=True)


def roll(b, a, c, r):
    """A rolled hide, the ships' sail cloth, tied twice."""
    a, c = Vector(a), Vector(c)
    d = (c - a).normalized()
    s = d.cross(Vector((0, 1, 0))).normalized()
    u = s.cross(d)
    ts = frange(0.0, 1.0, 9)
    rows = []
    for t in ts:
        k = r * (0.78 if min(abs(t - 0.25), abs(t - 0.75)) < 0.01 else 1.0) * (0.9 if t in (0.0, 1.0) else 1.0)
        rows.append([tuple(a + (c - a) * t + (s * math.cos(q) + u * math.sin(q) * 0.85) * k * (1 + 0.05 * math.sin(3 * q + 7 * t)))
                     for q in frange(0, 2 * math.pi, 13)])
    b.grid(rows, HIDE, flip=True, scale=9)
    for row, f in ((rows[0], False), (rows[-1], True)):
        mid = tuple(sum((Vector(p) for p in row[:-1]), Vector()) / 12)
        b.grid([row, [mid] * 13], HIDE, flip=f, scale=9)
    for t in (0.25, 0.75):
        ring(b, a + (c - a) * t, d, r * 0.84, r * 0.74, 0.12)


def tube(b, pts, r):
    """Rope: a tube of six sides, its strands from the picture coordinates (the shader twists them)."""
    pts = [Vector(p) for p in pts]
    rows = []
    for i, p in enumerate(pts):
        d = (pts[min(i + 1, len(pts) - 1)] - pts[max(i - 1, 0)]).normalized()
        s = d.cross(Vector((0, 1, 0)))
        s = (s if s.length > 0.05 else d.cross(Vector((1, 0, 0)))).normalized()
        u = s.cross(d)
        rows.append([tuple(p + (s * math.cos(q) + u * math.sin(q)) * r) for q in frange(0, 2 * math.pi, 7)])
    b.grid(rows, ROPE, flip=True, scale=10)


def ring(b, centre, axis, rx, ry, r=0.17):
    s = axis.cross(Vector((0, 0, 1)))
    s = (s if s.length > 0.05 else axis.cross(Vector((0, 1, 0)))).normalized()
    if abs(axis.x) < 0.5:
        s = Vector((1, 0, 0))
    u = axis.cross(s).normalized()
    for k in (-1, 1):
        tube(b, [centre + axis * k * r * 0.95 + s * math.cos(q) * rx * 1.04 + u * math.sin(q) * ry * 1.04 for q in frange(0, 2 * math.pi, 15)], r)


def coil(b, c):
    pts = []
    for i in range(58):
        q = i / 57 * 2 * math.pi * 4
        r = 1.35 - 0.12 * (i / 57 * 4) + 0.06 * math.sin(q * 1.7)
        pts.append((c[0] + r * math.cos(q), c[1] + 0.3 * (i / 57 * 4) * 0.62, c[2] + r * math.sin(q)))
    tube(b, pts, 0.2)


# ---------------------------------------------------------------- to Blender, baked, and out

def to_blender(p):
    return (p[0], -p[2], p[1])


def material(k):
    """The harbour's picture k, worn: darker in the corners (ambient occlusion), wet and weedy at the water line."""
    number = PICTURES[k][0]
    path = sorted(glob.glob(os.path.join(TEXTURES, f's0901_img-*_{number}.png')))[0]
    m = bpy.data.materials.new(f'm{k}')
    m.use_nodes = True
    n, l = m.node_tree.nodes, m.node_tree.links
    n.clear()
    uv = n.new('ShaderNodeUVMap')
    uv.uv_map = 'grain'
    image = n.new('ShaderNodeTexImage')
    image.image = bpy.data.images.load(path, check_existing=True)
    l.new(uv.outputs[0], image.inputs[0])
    colour = image.outputs[0]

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
    if k == ROPE:
        wave = n.new('ShaderNodeTexWave')
        wave.bands_direction = 'DIAGONAL'
        wave.inputs['Scale'].default_value = 14.0
        l.new(uv.outputs[0], wave.inputs[0])
        colour = mix('MULTIPLY', 1.0, colour, ramp(wave.outputs[0], (0.15, 0.4), (0.7, 1.0)))
    geo = n.new('ShaderNodeNewGeometry')
    split = n.new('ShaderNodeSeparateXYZ')
    l.new(geo.outputs['Position'], split.inputs[0])
    if k in (SHIP, PIER):  # blotches, so no two planks wear alike
        noise = n.new('ShaderNodeTexNoise')
        noise.inputs['Scale'].default_value = 0.28
        l.new(geo.outputs['Position'], noise.inputs[0])
        colour = mix('MULTIPLY', 1.0, colour, ramp(noise.outputs[0], (0.35, 0.78), (0.65, 1.08)))
    if k == SHIP:  # outside only (the inside's floor is above it): z is Blender's up, the water at 0
        edge = n.new('ShaderNodeTexNoise')
        edge.inputs['Scale'].default_value = 1.1
        l.new(geo.outputs['Position'], edge.inputs[0])
        add = n.new('ShaderNodeMath')
        add.operation = 'MULTIPLY_ADD'
        l.new(edge.outputs[0], add.inputs[0])
        add.inputs[1].default_value = -1.4
        l.new(split.outputs[2], add.inputs[2])
        scale = n.new('ShaderNodeMath')
        scale.operation = 'MULTIPLY_ADD'
        l.new(add.outputs[0], scale.inputs[0])
        scale.inputs[1].default_value, scale.inputs[2].default_value = 0.25, 0.5
        wet = ramp(scale.outputs[0], (0.40, 1.0), (0.56, 0.0))
        colour = mix('MIX', wet, colour, mix('MULTIPLY', 1.0, colour, (0.42, 0.5, 0.4, 1)))
    ao = n.new('ShaderNodeAmbientOcclusion')
    ao.samples = 32
    ao.inputs['Distance'].default_value = 2.6
    colour = mix('MULTIPLY', 1.0, colour, ramp(ao.outputs['AO'], (0.0, 0.3), (0.85, 1.0)))
    emit = n.new('ShaderNodeEmission')
    l.new(colour, emit.inputs[0])
    out = n.new('ShaderNodeOutputMaterial')
    l.new(emit.outputs[0], out.inputs[0])
    target = n.new('ShaderNodeTexImage')
    target.image = bpy.data.images['boat']
    tuv = n.new('ShaderNodeUVMap')
    tuv.uv_map = 'atlas'
    l.new(tuv.outputs[0], target.inputs[0])
    n.active = target
    return m


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    b = build()
    mesh = bpy.data.meshes.new('boat')
    mesh.from_pydata([to_blender(p) for p in b.P], [], b.F)
    grain, atlas = mesh.uv_layers.new(name='grain'), mesh.uv_layers.new(name='atlas')
    for loop in mesh.loops:
        u, v = b.G[loop.vertex_index]
        grain.data[loop.index].uv = (u, 1 - v)
        atlas.data[loop.index].uv = [c / 40 for c in b.A[loop.vertex_index]]
    # nothing below the water: the game draws the boat after the sea, so a hull under the water line would show through it
    cut = bmesh.new()
    cut.from_mesh(mesh)
    cut.faces.layers.int.new('kind')
    kind = cut.faces.layers.int['kind']
    for face, k in zip(cut.faces, b.M):
        face[kind] = k
    bmesh.ops.bisect_plane(cut, geom=cut.verts[:] + cut.edges[:] + cut.faces[:], plane_co=(0, 0, WATER), plane_no=(0, 0, 1), clear_inner=True)
    kinds = [face[kind] for face in cut.faces]
    cut.to_mesh(mesh)
    cut.free()
    image = bpy.data.images.new('boat', SIZE, SIZE, alpha=False)
    for k in range(6):
        mesh.materials.append(material(k))
    for poly, k in zip(mesh.polygons, kinds):
        poly.material_index = k
        poly.use_smooth = True
    thing = bpy.data.objects.new('boat', mesh)
    bpy.context.scene.collection.objects.link(thing)
    bpy.context.view_layer.objects.active = thing
    thing.select_set(True)
    mesh.uv_layers.active = mesh.uv_layers['atlas']  # (looked up again: the cut remade the mesh's layers)
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.select_all(action='SELECT')
    bpy.ops.uv.pack_islands(rotate=True, margin=0.003)
    bpy.ops.object.mode_set(mode='OBJECT')
    atlas = mesh.uv_layers['atlas']
    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'
    scene.cycles.samples = 24
    scene.view_settings.view_transform = 'Standard'
    bpy.ops.object.bake(type='EMIT', margin=4, use_clear=True)
    image.filepath_raw = os.path.join(OUT, 'boat.png')
    image.file_format = 'PNG'
    image.save()
    mesh.calc_loop_triangles()
    P, N, UV, T, seen = [], [], [], [], {}
    for tri in mesh.loop_triangles:
        ids = []
        for li in tri.loops:
            vi = mesh.loops[li].vertex_index
            uv = atlas.data[li].uv
            key = (vi, round(uv[0], 5), round(uv[1], 5))
            if key not in seen:
                seen[key] = len(P)
                n = mesh.vertices[vi].normal
                c = mesh.vertices[vi].co
                P.append((c.x, c.z, -c.y))
                N.append((n.x, n.z, -n.y))
                UV.append((uv[0], 1 - uv[1]))
            ids.append(seen[key])
        T.append(ids)
    np.savez(os.path.join(OUT, 'boat.npz'), P=np.array(P, np.float32), N=np.array(N, np.float32), UV=np.array(UV, np.float32),
             T=np.array(T, np.uint16))
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT, 'boat.blend'))
    print('boat', len(P), 'points', len(T), 'triangles')


main()
