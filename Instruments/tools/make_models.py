r"""Makes the instruments Toan holds: painted, softly shaded meshes, written as data/instruments/<name>.dcim.

    "C:\Program Files\Blender Foundation\Blender 5.3\blender.exe" -b --python make_models.py -- <out dir> [preview.png]

Each model is built from smooth swept and turned shapes, painted per face (wood grain, lute staves, inlays, a poncho
zigzag on the drum) and darkened where it is enclosed (ambient occlusion cast here, so the game needs no texture).
Modelled in metres, Blender Z up, the side the audience sees toward -Y; written in game units (UNITS per metre) as
game x = x, y = z, z = -y. look.json places each in Toan's hands.

.dcim: "DCIM", u32 vertex count, u32 index count, per vertex 3 floats position, 3 floats normal, 4 bytes RGBA,
then u32 indices (triangles).
"""
import math
import os
import random
import struct
import sys

import bpy
from mathutils import Vector, noise
from mathutils.bvhtree import BVHTree

UNITS = 11.0  # game units per metre: Toan, about 1.45 m, is 16 units tall
COLOR_SCALE = 255.0
TAU = 2 * math.pi


def mix(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def mul(c, k):
    return tuple(x * k for x in c)


def grain(p, base, scale=60.0, amount=0.12, axis=2):
    """Wood: streaks along an axis, a little noise across."""
    q = Vector(p) * scale
    q[axis] *= 0.08
    n = noise.noise(q)
    return mul(base, 1.0 - amount * 0.5 + amount * n)


class Part:
    """One smooth piece: rings of vertices joined into quads, painted per face."""

    def __init__(self, paint):
        self.v, self.f, self.uv = [], [], []
        self.paint = paint  # paint(centre, t, a) -> rgb for a face (t along, a around, 0..1)

    def ring(self, pts):
        start = len(self.v)
        for p, t, a in pts:
            self.v.append(Vector(p))
            self.uv.append((t, a))
        return list(range(start, start + len(pts)))

    def join(self, r0, r1, closed=True):
        n0, n1 = len(r0), len(r1)
        if n0 == 1 or n1 == 1:  # a pole: a fan
            pole, rim = (r0[0], r1) if n0 == 1 else (r1[0], r0)
            flip = n0 != 1
            for i in range(len(rim) - (0 if closed else 1)):
                j = (i + 1) % len(rim)
                self.f.append((pole, rim[j], rim[i]) if not flip else (pole, rim[i], rim[j]))
            return
        for i in range(n0 - (0 if closed else 1)):
            j = (i + 1) % n0
            self.f.append((r0[i], r0[j], r1[j], r1[i]))

    def sheet(self, rings, closed=True):
        ids = [self.ring(r) for r in rings]
        for a, b in zip(ids, ids[1:]):
            self.join(a, b, closed)
        return ids


# ---- shapes ----

def lathe(profile, seg, paint, place=lambda p: p, closed=True, turn=1.0):
    """profile: (r, z) pairs, a pole where r is 0; turned about Z, then place(point)."""
    part = Part(paint)
    rings = []
    n = len(profile)
    for k, (r, z) in enumerate(profile):
        t = k / max(1, n - 1)
        if r <= 1e-7:
            rings.append([(place(Vector((0, 0, z))), t, 0.0)])
            continue
        count = seg if closed else seg + 1
        rings.append([(place(Vector((r * math.cos(TAU * turn * i / seg), r * math.sin(TAU * turn * i / seg), z))), t,
                       i / seg) for i in range(count)])
    part.sheet(rings, closed)
    return part


def sweep(path, rx, ry, seg, paint, side=Vector((0, 1, 0)), power=2.0, end_open=None):
    """A tube along path (list of points), section half sizes rx(t) along side and ry(t) across, a superellipse of
    power (2 round, more boxy). Ends closed by poles; end_open=(depth, rgb) hollows the last end (a bell)."""
    part = Part(paint)
    rings = []
    n = len(path)
    pts = [Vector(p) for p in path]
    for k, p in enumerate(pts):
        t = k / (n - 1)
        tangent = (pts[min(k + 1, n - 1)] - pts[max(k - 1, 0)]).normalized()
        s = (side - tangent * side.dot(tangent)).normalized()
        b = tangent.cross(s)
        ring = []
        for i in range(seg):
            a = TAU * i / seg
            c, si = math.cos(a), math.sin(a)
            e = 2.0 / power
            x = math.copysign(abs(c) ** e, c) * rx(t)
            y = math.copysign(abs(si) ** e, si) * ry(t)
            ring.append((p + s * x + b * y, t, i / seg))
        rings.append(ring)
    first = [(pts[0] - (pts[1] - pts[0]).normalized() * 0.0, 0.0, 0.0)]
    tip = (pts[-1] - pts[-2]).normalized()
    if end_open:
        depth, _ = end_open
        part.sheet([first] + rings + [[(pts[-1] - tip * depth, 1.0, 0.0)]])  # a shallow dark cup: the opening
        part.hollow = (len(part.f) - seg, end_open[1])
    else:
        part.sheet([first] + rings + [[(pts[-1], 1.0, 0.0)]])
    return part


def body(length, width, front, back, seg, rings, paint, power=2.0, place=lambda p: p):
    """A long rounded body along Z from 0 to length: half width(t) across X, front(t) toward -Y, back(t) toward +Y."""
    part = Part(paint)
    rr = []
    for k in range(rings + 1):
        t = k / rings
        z = t * length
        w, f, bk = width(t), front(t), back(t)
        if k in (0, rings) and w < 1e-6:
            rr.append([(place(Vector((0, 0, z))), t, 0.0)])
            continue
        ring = []
        for i in range(seg):
            a = TAU * i / seg
            c, s = math.cos(a), math.sin(a)
            e = 2.0 / power
            x = math.copysign(abs(c) ** e, c) * w
            y = math.copysign(abs(s) ** e, s) * (bk if s > 0 else f)
            ring.append((place(Vector((x, y, z))), t, i / seg))
        rr.append(ring)
    part.sheet(rr)
    return part


def rbox(centre, size, paint, power=6.0, seg=16, rings=6):
    """A soft-cornered box with flat ends: size = full x, y, z; the sides a superellipse of power, the edges of the
    ends rounded over a bevel of a fifth of the thinnest side."""
    cx, cy, cz = (float(c) for c in centre)
    sx, sy, sz = (s / 2 for s in size)
    b = min(sx, sy, sz) * 0.4
    levels = [(-sz, 0.0), (-sz, 1 - b / min(sx, sy) * 0.9), (-sz + b * 0.3, 1 - b / min(sx, sy) * 0.25)]
    inner = max(2, rings - 4)
    levels += [(-sz + b + (2 * sz - 2 * b) * k / (inner - 1), 1.0) for k in range(inner)]
    levels += [(z * -1, k) for z, k in reversed(levels[:3])]
    part = Part(paint)
    rr = []
    e = 2.0 / power
    for z, k in levels:
        t = (z + sz) / (2 * sz)
        if k == 0.0:
            rr.append([(Vector((cx, cy, cz + z)), t, 0.0)])
            continue
        ring = []
        for i in range(seg):
            a = TAU * i / seg
            c, si = math.cos(a), math.sin(a)
            x = math.copysign(abs(c) ** e, c) * (sx - b * (1 - k) * 1.1)
            y = math.copysign(abs(si) ** e, si) * (sy - b * (1 - k) * 1.1)
            ring.append((Vector((cx + x, cy + y, cz + z)), t, i / seg))
        rr.append(ring)
    part.sheet(rr)
    return part


def rod(a, b, r, paint, seg=6):
    a, b = Vector(a), Vector(b)
    return sweep([a, (a + b) / 2, b], lambda t: r, lambda t: r, seg, paint)


def disc(centre, normal, radii, paint, seg=20):
    """A flat round inlay facing normal: radii are its rings from the middle out."""
    normal = Vector(normal).normalized()
    u = normal.orthogonal().normalized()
    v = normal.cross(u)
    part = Part(paint)
    rings = [[(Vector(centre), 0.0, 0.0)]]
    for k, r in enumerate(radii):
        rings.append([(Vector(centre) + (u * math.cos(TAU * i / seg) + v * math.sin(TAU * i / seg)) * r,
                       (k + 1) / len(radii), i / seg) for i in range(seg)])
    part.sheet(rings)
    part.flat = normal
    return part


def catmull(points, t):
    """Smooth value through (t, value) control points."""
    for k in range(len(points) - 1):
        t0, v0 = points[k]
        t1, v1 = points[k + 1]
        if t <= t1 or k == len(points) - 2:
            u = min(1.0, max(0.0, (t - t0) / (t1 - t0)))
            vm = points[max(k - 1, 0)][1]
            vp = points[min(k + 2, len(points) - 1)][1]
            m0 = (v1 - vm) / 2
            m1 = (vp - v0) / 2
            h00 = 2 * u ** 3 - 3 * u ** 2 + 1
            h10 = u ** 3 - 2 * u ** 2 + u
            h01 = -2 * u ** 3 + 3 * u ** 2
            h11 = u ** 3 - u ** 2
            return h00 * v0 + h10 * m0 + h01 * v1 + h11 * m1
    return points[-1][1]


def bezier(p0, p1, p2, p3, n):
    out = []
    for k in range(n + 1):
        t = k / n
        out.append(Vector(p0) * (1 - t) ** 3 + Vector(p1) * 3 * (1 - t) ** 2 * t + Vector(p2) * 3 * (1 - t) * t ** 2 +
                   Vector(p3) * t ** 3)
    return out


def flat(rgb):
    return lambda c, t, a: rgb


# ---- palette ----
SPRUCE = (0.93, 0.79, 0.52)
MAPLE = (0.80, 0.52, 0.26)
ROSEWOOD = (0.42, 0.20, 0.10)
EBONY = (0.13, 0.09, 0.07)
CHERRY = (0.58, 0.23, 0.11)
VARNISH = (0.78, 0.36, 0.10)
GOLD = (0.92, 0.70, 0.30)
BRASS = (0.86, 0.64, 0.28)
BRONZE = (0.80, 0.55, 0.24)
GUT = (0.96, 0.91, 0.78)
IVORY = (0.94, 0.88, 0.72)
HOLE = (0.07, 0.04, 0.03)
TERRACOTTA = (0.74, 0.37, 0.20)
CREAM = (0.96, 0.89, 0.72)
LACQUER = (0.60, 0.09, 0.07)
PONCHO = (0.93, 0.47, 0.10)  # Toan's poncho orange
SKIN = (0.92, 0.84, 0.66)


# ---- the instruments ----

def lute():
    L = 0.36

    def width(t):
        return 0.15 * max(0.0, math.sin(math.pi * (t * 0.93) ** 0.75)) ** 0.8

    def paint_body(c, t, a):
        if math.sin(TAU * a) > 0:  # the bowl: eleven staves, light and dark
            stave = int(a * 2 * 11) % 2
            return grain(c, MAPLE if stave else ROSEWOOD, axis=2)
        if abs(math.cos(TAU * a)) > 0.975:
            return EBONY  # binding round the soundboard
        return grain(c, SPRUCE, amount=0.06)

    parts = [body(L, width, lambda t: 0.008, lambda t: width(t) * 0.92, 66, 30, paint_body)]
    # rosette: dark hole, a carved lattice star, an inlaid rim
    def rosette(c, t, a):
        if t > 0.85:
            return GUT
        if t > 0.7:
            return EBONY
        if t > 0.25 and math.cos(TAU * a * 8) > 0.55:
            return MAPLE
        return HOLE
    parts.append(disc((0, -0.0095, 0.235), (0, -1, 0), [0.008, 0.016, 0.024, 0.029, 0.034, 0.037], rosette, 48))
    parts.append(rbox((0, -0.013, 0.06), (0.075, 0.008, 0.009), flat(ROSEWOOD)))
    # neck, fretboard in front with gut frets
    def paint_neck(c, t, a):
        if math.sin(TAU * a) < 0:
            fret = int(t * 24) % 3 == 0 and t < 0.85
            return GUT if fret else EBONY
        return grain(c, MAPLE)
    parts.append(body(0.27, lambda t: 0.026 - 0.005 * t, lambda t: 0.005, lambda t: 0.017, 24, 24, paint_neck,
                      place=lambda p: Vector((p.x, p.y, p.z + 0.33))))
    # pegbox, bent back, with pegs both sides
    back = Vector((0, math.sin(math.radians(70)), math.cos(math.radians(70))))
    top = Vector((0, 0.002, 0.6))
    box_path = [top + back * (0.16 * k / 6) for k in range(7)]
    parts.append(sweep(box_path, lambda t: 0.021 - 0.006 * t, lambda t: 0.011, 12, lambda c, t, a: grain(c, ROSEWOOD),
                       side=Vector((1, 0, 0)), power=4))
    for k in range(6):
        p = top + back * (0.025 + 0.022 * k)
        sx = 1 if k % 2 else -1
        a, b = p + Vector((sx * 0.015, 0, 0)), p + Vector((sx * 0.05, 0, 0))
        parts.append(sweep([a, a.lerp(b, 0.5), b, b + Vector((sx * 0.004, 0, 0))],
                           lambda t: 0.004 + 0.006 * t ** 3, lambda t: 0.004 + 0.009 * t ** 3, 8, flat(EBONY),
                           side=Vector((0, 1, 0)), power=3))
    for k in range(6):  # gut strings, bridge to nut
        x = -0.013 + 0.0052 * k
        parts.append(rod((x, -0.0185, 0.06), (x, -0.0125, 0.6), 0.0011, flat(GUT), seg=4))
    return parts


def fiddle():
    L = 0.36
    bouts = [(0, 0.098), (0.18, 0.104), (0.4, 0.066), (0.5, 0.058), (0.6, 0.068), (0.8, 0.086), (1, 0.08)]

    def width(t):
        return catmull(bouts, t) * math.sqrt(max(0.0, math.sin(math.pi * t))) ** 0.8

    def arch(t):
        return 0.021 * (0.75 + 0.25 * math.sin(math.pi * t))

    def paint_body(c, t, a):
        ca = abs(math.cos(TAU * a))
        if 0.90 < ca ** 0.4 < 0.945:
            return EBONY  # purfling round both plates
        flame = 0.9 + 0.1 * math.sin(c.z * 300 + noise.noise(c * 40) * 2)
        return mul(VARNISH, (1.0 - 0.35 * ca ** 3) * flame)

    parts = [body(L, width, arch, arch, 48, 44, paint_body, power=5)]
    for sx in (-1, 1):  # f-holes: thin dark S-strokes
        pts = []
        for k in range(9):
            t = 0.38 + 0.24 * k / 8
            x = sx * (0.034 + 0.006 * math.sin(math.pi * (k / 8 - 0.5)))
            pts.append(Vector((x, -arch(t) * 0.985 - 0.0008, t * L)))
        parts.append(sweep(pts, lambda t: 0.0025 if 0.1 < t < 0.9 else 0.0035, lambda t: 0.0004, 6, flat(HOLE),
                           side=Vector((1, 0, 0))))
    parts.append(rbox((0, -0.028, 0.05), (0.034, 0.008, 0.085), flat(EBONY)))       # tailpiece
    parts.append(rbox((0, -0.032, 0.155), (0.042, 0.003, 0.022), flat(SPRUCE)))     # bridge, standing
    parts.append(rbox((0, -0.036, 0.43), (0.024, 0.01, 0.27), flat(EBONY)))        # fingerboard
    parts.append(body(0.16, lambda t: 0.014, lambda t: 0.006, lambda t: 0.014, 12, 8,
                      lambda c, t, a: grain(c, VARNISH), place=lambda p: Vector((p.x, p.y - 0.022, p.z + 0.35))))
    # pegbox and scroll
    parts.append(rbox((0, -0.024, 0.545), (0.022, 0.02, 0.05), lambda c, t, a: grain(c, VARNISH)))
    spiral = []
    for k in range(24):
        u = k / 23
        ang = math.pi * 0.5 + u * TAU * 1.4
        r = 0.022 * (1 - 0.75 * u)
        spiral.append(Vector((0, -0.024 + r * math.cos(ang) * 0.9, 0.585 + r * math.sin(ang))))
    parts.append(sweep(spiral, lambda t: 0.011 - 0.004 * t, lambda t: 0.007 - 0.004 * t, 10,
                       lambda c, t, a: grain(c, VARNISH), side=Vector((1, 0, 0)), power=3))
    for k in range(4):
        sx = 1 if k % 2 else -1
        z = 0.53 + 0.015 * k
        a, b = Vector((sx * 0.01, -0.024, z)), Vector((sx * 0.036, -0.024, z))
        parts.append(sweep([a, a.lerp(b, 0.5), b], lambda t: 0.003 + 0.006 * t ** 3, lambda t: 0.003 + 0.004 * t ** 3,
                           8, flat(EBONY), side=Vector((0, 1, 0))))
    for k in range(4):
        x = -0.0075 + 0.005 * k
        parts.append(sweep([(x * 1.4, -0.032, 0.09), (x, -0.0345, 0.155), (x * 0.8, -0.0415, 0.565)],
                           lambda t: 0.0008, lambda t: 0.0008, 4, flat(GUT)))
    return parts


def bow():
    parts = []
    stick = [Vector((0, 0, 0.0)) + Vector((0, 0.006 * math.sin(math.pi * k / 20), 0.62 * k / 20)) for k in range(21)]
    parts.append(sweep(stick, lambda t: 0.0045 - 0.002 * t, lambda t: 0.0045 - 0.002 * t, 8,
                       lambda c, t, a: grain(c, ROSEWOOD)))
    parts.append(rbox((0, 0.008, 0.62), (0.008, 0.02, 0.022), flat(ROSEWOOD)))     # head
    parts.append(rbox((0, 0.012, 0.035), (0.012, 0.022, 0.05), flat(EBONY)))      # frog
    parts.append(disc((0.0062, 0.012, 0.035), (1, 0, 0), [0.004, 0.005], lambda c, t, a: IVORY if t < 0.6 else GOLD))
    parts.append(sweep([(0, 0.021, 0.06), (0, 0.019, 0.33), (0, 0.016, 0.61)], lambda t: 0.004, lambda t: 0.0006,
                       6, flat(GUT), side=Vector((1, 0, 0))))                        # hair
    return parts


def harp():
    parts = []
    lo, hi = Vector((0.03, 0, 0.03)), Vector((0.33, 0, 0.45))

    def box_at(x):  # the soundbox's top surface under a string at x
        t = (x - lo.x) / (hi.x - lo.x)
        return lo.lerp(hi, t)

    def paint_box(c, t, a):
        up = math.cos(TAU * a)  # side toward the strings (up and to the left)
        if up < -0.55:
            return grain(c, SPRUCE, amount=0.05)
        return grain(c, CHERRY, axis=0)

    path = [lo.lerp(hi, k / 16) for k in range(17)]
    parts.append(sweep(path, lambda t: 0.032 - 0.014 * t, lambda t: 0.036 - 0.016 * t, 16, paint_box, power=4))
    # pillar: a turned post, gold bands, a ball on top
    pillar = [Vector((-0.018 * math.sin(math.pi * k / 20), 0, 0.005 + 0.5 * k / 20)) for k in range(21)]

    def pillar_r(t):
        return 0.012 + 0.006 * math.exp(-((t - 0.05) / 0.05) ** 2) + 0.004 * math.exp(-((t - 0.5) / 0.03) ** 2)

    def paint_pillar(c, t, a):
        return GOLD if abs(t - 0.5) < 0.03 or t < 0.08 else grain(c, CHERRY)
    parts.append(sweep(pillar, pillar_r, pillar_r, 14, paint_pillar))
    parts.append(lathe([(0, 0.0), (0.012, 0.004), (0.017, 0.016), (0.012, 0.028), (0, 0.034)], 14, flat(GOLD),
                       place=lambda p: p + Vector((0, 0, 0.505))))
    # neck: the swan curve from the pillar's top to the soundbox's
    neck = bezier((0.0, 0, 0.51), (0.10, 0, 0.42), (0.22, 0, 0.56), (0.345, 0, 0.465), 24)
    parts.append(sweep(neck, lambda t: 0.013, lambda t: 0.022 - 0.004 * math.sin(math.pi * t), 12,
                       lambda c, t, a: grain(c, CHERRY, axis=0), power=3))

    def neck_z(x):
        best = min(neck, key=lambda p: abs(p.x - x))
        return best.z
    for k in range(10):
        x = 0.05 + 0.027 * k
        bottom = box_at(x) + Vector((-0.02, 0, 0.022))
        top = Vector((x - 0.003, 0, neck_z(x) - 0.012))
        colour = (0.80, 0.18, 0.12) if k % 3 == 0 else GUT  # every third string red, as on a harp
        parts.append(rod(bottom, top, 0.0013, flat(colour), seg=4))
        parts.append(lathe([(0, 0), (0.003, 0.0), (0.003, 0.012), (0, 0.012)], 6, flat(GOLD),
                           place=lambda p, top=top: Vector((p.x + top.x, -p.z + 0.006, p.y + top.z + 0.004))))
    return parts


def flute():
    def r(z):
        return catmull([(0, 0.016), (0.025, 0.0135), (0.05, 0.0122), (0.20, 0.0136), (0.21, 0.0165), (0.22, 0.0152),
                        (0.30, 0.0145), (0.33, 0.009)], z)
    zs = [k * 0.33 / 40 for k in range(41)]
    profile = [(0, 0)] + [(r(z), z) for z in zs] + [(0, 0.33)]

    def paint(c, t, a):
        z = c.z
        if 0.196 < z < 0.218 or z < 0.012 or 0.288 < z < 0.298:
            return EBONY
        return grain(c, (0.87, 0.66, 0.37), amount=0.08)
    parts = [lathe(profile, 24, paint)]
    parts.append(rbox((0, -0.0135, 0.272), (0.008, 0.004, 0.009), flat(HOLE)))  # the window
    holes = [0.185, 0.163, 0.141, 0.118, 0.094, 0.072, 0.052]
    for z in holes:
        parts.append(disc((0, -r(z) - 0.0004, z), (0, -1, 0), [0.0028, 0.0036],
                          lambda c, t, a: HOLE if t < 0.6 else (0.55, 0.36, 0.18), 12))
    parts.append(disc((0, r(0.2) + 0.0004 - 0.0025, 0.192), (0, 1, 0), [0.0028, 0.0036],
                      lambda c, t, a: HOLE if t < 0.6 else (0.55, 0.36, 0.18), 12))
    return parts


def ocarina():
    L = 0.15

    def f(t):
        return max(0.0, math.sin(math.pi * t)) ** 0.55 * (1 - 0.35 * t)

    def paint(c, t, a):
        wave = 0.010 * math.sin(c.x * 70)
        if abs(c.z - 0.006 - wave) < 0.0035:
            return CREAM  # a painted wave round its belly
        if abs(c.z + 0.012 - wave * 0.6) < 0.002:
            return (0.35, 0.16, 0.08)
        return mul(TERRACOTTA, 0.95 + 0.1 * noise.noise(c * 80))
    place = lambda p: Vector((p.z - L / 2, p.y, p.x))  # along X, the half width becomes the height
    parts = [body(L, lambda t: 0.033 * f(t), lambda t: 0.036 * f(t), lambda t: 0.036 * f(t), 32, 28, paint,
                  place=place)]
    parts.append(rbox((0.075, 0, -0.008), (0.05, 0.02, 0.011), lambda c, t, a: mul(TERRACOTTA, 0.95)))  # mouthpiece
    parts.append(rbox((0.045, 0, 0.033 * f((0.045 + L / 2) / L)), (0.012, 0.007, 0.003), flat(HOLE)))  # window
    def hole(c, t, a):
        return HOLE if t < 0.6 else mul(TERRACOTTA, 0.7)
    for k, (x, y) in enumerate([(-0.045, -0.011), (-0.028, -0.014), (-0.008, -0.015), (0.012, -0.014),
                                (-0.04, 0.011), (-0.022, 0.015), (-0.002, 0.016), (0.017, 0.014)]):
        t = (x + L / 2) / L
        z = 0.033 * f(t) * math.sqrt(max(0.0, 1 - (y / (0.036 * f(t))) ** 2)) + 0.0004
        parts.append(disc((x, y, z), (0, y * 8, 1), [0.003, 0.0042], hole, 12))
    for x in (-0.03, 0.0):
        t = (x + L / 2) / L
        parts.append(disc((x, 0, -0.033 * f(t) - 0.0004), (0, 0, -1), [0.003, 0.0042], hole, 12))
    return parts


def bells():
    grip = 0.15
    outer = [(0.0001, 0.112), (0.02, 0.108), (0.04, 0.094), (0.05, 0.07), (0.058, 0.04), (0.07, 0.014),
             (0.079, 0.004), (0.078, -0.002)]
    inner = [(0.07, 0.0), (0.06, 0.02), (0.05, 0.05), (0.042, 0.075), (0.032, 0.092), (0, 0.098)]

    def paint(c, t, a):
        if t > 0.55:
            return mul(BRONZE, 0.45)  # inside
        if 0.028 < c.z < 0.036:
            return mul(BRONZE, 0.7)  # an engraved band
        return BRONZE
    shift = lambda p: p - Vector((0, 0, grip))
    parts = [lathe(outer + inner, 32, paint, place=shift)]
    parts.append(lathe([(0, 0.105), (0.018, 0.108), (0.016, 0.12), (0.009, 0.125), (0, 0.126)], 16, flat(GOLD),
                       place=shift))
    parts.append(lathe([(0, 0.124), (0.009, 0.126), (0.011, 0.14), (0.0095, 0.16), (0.012, 0.18), (0.016, 0.19),
                        (0.011, 0.2), (0, 0.202)], 14, lambda c, t, a: grain(c, ROSEWOOD), place=shift))
    parts.append(rod((0, 0, 0.098 - grip), (0, 0, 0.03 - grip), 0.002, flat(EBONY)))
    parts.append(lathe([(0, -0.011), (0.008, -0.008), (0.011, 0), (0.008, 0.008), (0, 0.011)], 10, flat(EBONY),
                       place=lambda p: p + Vector((0, 0, 0.022 - grip))))
    return parts


def drum():
    R, D = 0.16, 0.05
    grip = Vector((0, 0, -R + 0.005))

    def place(p):  # turned about Y: the skin faces -Y
        return Vector((p.x, p.z, p.y)) - grip

    def paint_frame(c, t, a):
        if t < 0.5:  # outside: a zigzag band like Toan's poncho
            y = (c.y + D / 2) / D
            zig = abs(((a * 24) % 1.0) - 0.5) * 2
            if 0.2 < y < 0.8:
                return PONCHO if (y - 0.2) / 0.6 > zig else (0.55, 0.12, 0.08)
            return grain(c, MAPLE, axis=1)
        return grain(c, MAPLE, amount=0.05)
    ring = [(R, -D / 2), (R + 0.004, -D / 2 + 0.004), (R + 0.004, D / 2 - 0.004), (R, D / 2), (R - 0.009, D / 2),
            (R - 0.009, -D / 2)]
    frame = lathe(ring + [ring[0]], 48, paint_frame, place=place)
    parts = [frame]

    def skin(c, t, a):
        if 0.72 < t < 0.8:
            return (0.62, 0.14, 0.08)
        if t < 0.28 and math.cos(TAU * a * 8) > 0.2 - t * 2:
            return PONCHO  # a sun in the middle
        return mul(SKIN, 0.95 + 0.08 * noise.noise(c * 50))
    parts.append(disc(-grip + Vector((0, -D / 2 + 0.002, 0)), (0, -1, 0),
                      [0.02, 0.035, 0.05, 0.07, 0.09, 0.105, 0.115, 0.125, 0.14, R - 0.004], skin, 48))
    for k in range(5):  # jingles in the frame
        ang = math.pi * (0.25 + 0.375 * k)
        centre = Vector((math.cos(ang) * (R + 0.006), 0, math.sin(ang) * (R + 0.006))) - grip
        out = Vector((math.cos(ang), 0, math.sin(ang)))
        for dy in (-0.007, 0.007):
            parts.append(lathe([(0, -0.001), (0.012, 0.0), (0.012, 0.0015), (0, 0.003)], 12, flat(BRASS),
                               place=lambda p, centre=centre, dy=dy: centre + Vector((0, dy, 0)) + Vector(
                                   (p.x, p.z, p.y))))
    return parts


def horn():
    turns = 0.3
    path = []
    for k in range(48):
        u = k / 47
        ang = -math.pi * 0.5 + u * TAU * turns
        rad = 0.13 - 0.035 * u
        path.append(Vector((rad * math.cos(ang) - 0.13 * math.cos(-math.pi * 0.5), 0.02 * u,
                            rad * math.sin(ang) - 0.13 * math.sin(-math.pi * 0.5))))

    def radius(t):
        ridge = 1 + 0.035 * math.sin(t * 90)
        r = 0.006 + 0.024 * t ** 1.6 + 0.014 * max(0.0, (t - 0.85) / 0.15) ** 2.5
        return r * ridge

    def paint(c, t, a):
        if t > 1.0 - 1e-6:
            return mul(BRASS, 0.35)
        if any(abs(t - b) < 0.012 for b in (0.18, 0.55, 0.93)):
            return BRASS
        return mix((0.32, 0.20, 0.11), IVORY, min(1.0, t * 1.4)) if t < 0.7 else IVORY
    hornp = sweep(path, radius, radius, 20, paint, side=Vector((0, 1, 0)), end_open=(0.01, mul(BRASS, 0.3)))
    parts = [hornp]
    for b in (0.18, 0.55, 0.93):
        i = int(b * 47)
        p, q = path[i], path[min(i + 1, 47)]
        tangent = (q - p).normalized()
        r = radius(b) * 1.08
        parts.append(sweep([p - tangent * 0.004, p, p + tangent * 0.004], lambda t, r=r: r, lambda t, r=r: r, 20,
                           flat(BRASS)))
    start = path[0]
    back = (path[0] - path[1]).normalized()
    parts.append(sweep([start, start + back * 0.012, start + back * 0.02, start + back * 0.026],
                       lambda t: 0.006 - 0.002 * t + 0.006 * max(0.0, t - 0.7) / 0.3,
                       lambda t: 0.006 - 0.002 * t + 0.006 * max(0.0, t - 0.7) / 0.3, 14, flat(BRASS)))
    return parts


def organ():
    """A portative organ: a little pipe organ on a strap, keys toward the player, a rank of tin pipes on top and a
    leather bellows at his left end."""
    parts = []
    W, D, H = 0.30, 0.11, 0.07

    def paint_case(c, t, a):
        ca, sa = math.cos(TAU * a), math.sin(TAU * a)
        if t < 0.08 or t > 0.92:
            return GOLD
        if sa < -0.9 and 0.3 < t < 0.7:  # a painted band on the side that faces out, like the poncho
            zig = abs(((c.x * 40) % 1.0) - 0.5) * 2
            return PONCHO if (t - 0.3) / 0.4 > zig else (0.55, 0.12, 0.08)
        return grain(c, CHERRY, axis=0)
    parts.append(rbox((0, 0, 0), (W, D, H), paint_case, power=10, seg=28, rings=10))
    # keys on a shelf toward the player
    parts.append(rbox((0, 0.075, -0.02), (W * 0.86, 0.045, 0.012), lambda c, t, a: grain(c, CHERRY, axis=0)))
    n = 13
    width = W * 0.82 / n
    for k in range(n):
        x = -W * 0.41 + width * (k + 0.5)
        parts.append(rbox((x, 0.078, -0.009), (width * 0.88, 0.04, 0.008), flat(IVORY), power=8, seg=8, rings=5))
    for k in range(n - 1):
        if k % 7 in (2, 6):
            continue  # no black key between E-F and B-C
        x = -W * 0.41 + width * (k + 1)
        parts.append(rbox((x, 0.07, -0.003), (width * 0.5, 0.024, 0.008), flat(EBONY), power=8, seg=8, rings=5))
    # the rank of pipes, tallest at his right, a mouth on each
    count = 9
    for k in range(count):
        x = -0.115 + 0.23 * k / (count - 1)
        h = 0.27 - 0.15 * k / (count - 1)
        r = 0.0095 - 0.002 * k / (count - 1)
        tin = mix((0.86, 0.84, 0.78), BRASS, 0.25 if k % 2 else 0.0)
        parts.append(lathe([(0, 0), (0.0035, 0.0), (r, 0.03), (r, h), (r * 0.75, h), (0, h - 0.01)], 14,
                           lambda c, t, a, tin=tin: mul(tin, 0.35) if t > 0.75 else tin,
                           place=lambda q, x=x: q + Vector((x, -0.01, H / 2))))
        parts.append(rbox((x, -0.01 - r, H / 2 + 0.038), (r * 1.1, 0.002, 0.008), flat(HOLE), seg=8, rings=4))
    # a carved rail holding the pipes and two posts with gold knobs
    parts.append(rbox((0, -0.01, H / 2 + 0.085), (0.26, 0.024, 0.012), lambda c, t, a: grain(c, CHERRY, axis=0)))
    for x, h in ((-0.137, 0.27), (0.137, 0.13)):
        parts.append(rbox((x, -0.01, H / 2 + h / 2), (0.014, 0.022, h), lambda c, t, a: grain(c, CHERRY)))
        parts.append(lathe([(0, 0), (0.008, 0.003), (0.011, 0.012), (0.007, 0.021), (0, 0.024)], 12, flat(GOLD),
                           place=lambda q, x=x, h=h: q + Vector((x, -0.01, H / 2 + h))))
    # bellows at his left end: leather folds between two boards
    for k in range(5):
        x = W / 2 + 0.006 + 0.007 * k
        parts.append(rbox((x, 0, 0), (0.007, D * (0.92 if k % 2 else 0.8), H * (0.92 if k % 2 else 0.8)),
                          flat((0.32, 0.18, 0.1) if k % 2 else (0.22, 0.12, 0.07)), power=8, seg=12, rings=4))
    parts.append(rbox((W / 2 + 0.045, 0, 0), (0.008, D, H), lambda c, t, a: grain(c, CHERRY)))
    parts.append(rbox((-W / 2 - 0.01, 0.0, 0.0), (0.02, 0.012, 0.03), flat((0.36, 0.2, 0.1))))  # strap loop
    return parts


def accordion():
    W, H, Dp = 0.05, 0.20, 0.09
    parts = []

    def paint_box(c, t, a):
        ca, sa = math.cos(TAU * a), math.sin(TAU * a)
        if t < 0.05 or t > 0.95 or abs(abs(ca) - abs(sa)) < 0.12:
            return GOLD  # trim along the edges (the superellipse's corners are where |cos| = |sin|)
        if sa < -0.9 and 0.2 < t < 0.8:
            return CREAM if int(t * 40) % 2 else mul(CREAM, 0.75)  # the grille
        return LACQUER
    for sx in (-1, 1):
        parts.append(rbox((sx * 0.075, 0, 0), (W, Dp, H), paint_box, power=8, seg=24, rings=16))
    rings = []
    folds = 12
    for k in range(folds * 2 + 1):
        x = -0.05 + 0.1 * k / (folds * 2)
        s = 1.0 if k % 2 == 0 else 0.86
        ring = []
        for i in range(20):
            a = TAU * i / 20
            c, si = math.cos(a), math.sin(a)
            e = 2.0 / 8
            ring.append((Vector((x, math.copysign(abs(c) ** e, c) * Dp / 2 * 0.92 * s,
                                 math.copysign(abs(si) ** e, si) * H / 2 * 0.92 * s)), k / (folds * 2), i / 20))
        rings.append(ring)
    bellows = Part(lambda c, t, a: (0.12, 0.08, 0.07) if int(round(t * folds * 2)) % 2 else (0.86, 0.80, 0.68))
    ids = bellows.sheet(rings)
    parts.append(bellows)
    for row in range(2):  # pearly buttons on the outer sides
        for k in range(8):
            z = -0.075 + 0.0215 * k
            y = -0.018 + 0.03 * row
            for sx, colour in ((1, (0.97, 0.95, 0.9)), (-1, (0.2, 0.1, 0.08))):
                parts.append(lathe([(0, 0), (0.0055, 0), (0.0055, 0.004), (0.004, 0.0055), (0, 0.006)], 10,
                                   flat(colour), place=lambda p, sx=sx, y=y, z=z: Vector(
                                       (sx * (0.1 + p.z), y + p.x, z + p.y))))
    parts.append(rbox((-0.075, 0.05, 0), (0.035, 0.006, 0.17), flat((0.36, 0.2, 0.1))))  # strap
    return parts


MODELS = {'keys': organ, 'lute': lute, 'fiddle': fiddle, 'bow': bow, 'harp': harp, 'flute': flute, 'ocarina': ocarina,
          'bells': bells, 'drum': drum, 'horn': horn, 'accordion': accordion}


# ---- shading and writing ----

def triangles(part):
    for f in part.f:
        if len(f) == 3:
            yield f
        else:
            yield (f[0], f[1], f[2])
            yield (f[0], f[2], f[3])


def finish(parts):
    """Normals, paint and ambient occlusion; returns (vertices [(pos, normal, rgba)], indices)."""
    all_v, all_t = [], []
    for part in parts:
        base = len(all_v)
        all_v += part.v
        all_t += [tuple(i + base for i in t) for t in triangles(part)]
    tree = BVHTree.FromPolygons(all_v, all_t, epsilon=0.0)
    rng = random.Random(7)
    dirs = []
    while len(dirs) < 32:
        d = Vector((rng.uniform(-1, 1), rng.uniform(-1, 1), rng.uniform(-1, 1)))
        if 0.05 < d.length <= 1:
            dirs.append(d.normalized())
    out_v, out_i, seen = [], [], {}
    for part in parts:
        normals = [Vector((0, 0, 0)) for _ in part.v]
        tris = list(triangles(part))
        for a, b, c in tris:
            n = (part.v[b] - part.v[a]).cross(part.v[c] - part.v[a])
            for i in (a, b, c):
                normals[i] += n
        # the vertices farthest from the middle are on its outside: their normals must point away
        centre = sum(part.v, Vector()) / len(part.v)
        far = sorted(range(len(part.v)), key=lambda i: -(part.v[i] - centre).length)[:max(3, len(part.v) // 20)]
        outward = sum(normals[i].normalized().dot(part.v[i] - centre) for i in far if normals[i].length > 0)
        sign = -1.0 if outward < 0 else 1.0
        if hasattr(part, 'flat'):
            normals = [part.flat.copy() for _ in part.v]
            sign = 1.0
        normals = [(n * sign).normalized() if n.length > 1e-12 else Vector((0, 0, 1)) for n in normals]
        ao = []
        for p, n in zip(part.v, normals):
            hits = 0
            count = 0
            for d in dirs:
                if d.dot(n) <= 0:
                    d = -d
                count += 1
                if tree.ray_cast(p + n * 2e-4, d, 0.06)[0] is not None:
                    hits += 1
            ao.append(1.0 - 0.7 * hits / max(1, count))
        hollow = getattr(part, 'hollow', None)
        for fi, face in enumerate(part.f):
            centre = sum((part.v[i] for i in face), Vector()) / len(face)
            t = sum(part.uv[i][0] for i in face) / len(face)
            a = part.uv[face[0]][1] if len(face) > 2 else 0.0
            a = sum(part.uv[i][1] for i in face) / len(face) if max(part.uv[i][1] for i in face) - min(
                part.uv[i][1] for i in face) < 0.5 else part.uv[face[0]][1]
            rgb = part.paint(centre, t, a)
            if hollow and fi >= hollow[0]:
                rgb = hollow[1]
            ids = []
            for i in face:
                p, n = part.v[i], normals[i]
                col = tuple(max(0, min(255, round(x * ao[i] * COLOR_SCALE))) for x in rgb) + (255,)
                key = (id(part), i, col)
                if key not in seen:
                    seen[key] = len(out_v)
                    out_v.append((p, n, col))
                ids.append(seen[key])
            out_i += [ids[0], ids[1], ids[2]] + ([ids[0], ids[2], ids[3]] if len(ids) == 4 else [])
    return out_v, out_i


def write(path, verts, idx):
    with open(path, 'wb') as f:
        f.write(b'DCIM' + struct.pack('<II', len(verts), len(idx)))
        for p, n, c in verts:
            f.write(struct.pack('<6f', p.x * UNITS, p.z * UNITS, -p.y * UNITS, n.x, n.z, -n.y))
            f.write(bytes(c))
        f.write(struct.pack(f'<{len(idx)}I', *idx))


def preview(models, path):
    scene = bpy.context.scene
    for ob in list(bpy.data.objects):
        bpy.data.objects.remove(ob)
    cols = 6
    for k, (name, (verts, idx)) in enumerate(models.items()):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata([tuple(p) for p, n, c in verts], [], [tuple(idx[i:i + 3]) for i in range(0, len(idx), 3)])
        attr = mesh.color_attributes.new('Col', 'BYTE_COLOR', 'POINT')
        for i, (p, n, c) in enumerate(verts):
            attr.data[i].color_srgb = tuple(x / 255 for x in c)
        mesh.normals_split_custom_set_from_vertices([tuple(n) for p, n, c in verts])
        mesh.update()
        for poly in mesh.polygons:
            poly.use_smooth = True
        ob = bpy.data.objects.new(name, mesh)
        lo = Vector((min(p.x for p, *_ in verts), min(p.y for p, *_ in verts), min(p.z for p, *_ in verts)))
        hi = Vector((max(p.x for p, *_ in verts), max(p.y for p, *_ in verts), max(p.z for p, *_ in verts)))
        size = max(hi - lo)
        ob.scale = (0.5 / size,) * 3
        ob.location = Vector(((k % cols) * 0.75, 0, -(k // cols) * 0.75)) - (lo + hi) / 2 * (0.5 / size)
        ob.rotation_euler = (0, 0, math.radians(-25))
        scene.collection.objects.link(ob)
    cam = bpy.data.cameras.new('cam')
    cam.type = 'ORTHO'
    cam.ortho_scale = 4.0
    camob = bpy.data.objects.new('cam', cam)
    camob.location = (1.9, -6, -0.37)
    camob.rotation_euler = (math.radians(90), 0, 0)
    scene.collection.objects.link(camob)
    scene.camera = camob
    scene.render.engine = 'BLENDER_WORKBENCH'
    scene.display.shading.light = 'FLAT'  # the paint as it is: the game lights it
    scene.display.shading.color_type = 'VERTEX'
    scene.display.shading.show_cavity = False
    scene.render.resolution_x, scene.render.resolution_y = 1600, 700
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)


def main():
    args = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    out = args[0] if args else os.path.join(os.path.dirname(__file__), '..', 'data', 'instruments')
    os.makedirs(out, exist_ok=True)
    built = {}
    for name, make in MODELS.items():
        verts, idx = finish(make())
        assert all(i < len(verts) for i in idx) and len(idx) % 3 == 0
        write(os.path.join(out, name + '.dcim'), verts, idx)
        built[name] = (verts, idx)
        print(f'{name}: {len(verts)} vertices, {len(idx) // 3} triangles')
    if len(args) > 1:
        preview(built, args[1])


main()
