"""Georama Plus props: placeable town parts the game never had (Norune first).

Each prop is a part of its own (plots 24 and up, patches/georama_plus_cap.patch) whose model the town's scene.scn
doesn't hold, so it comes with its own part record, data/gedit/e01/<name>.pts, which the part loader reads in its
place (GeoramaPlusPartArchive):

- the record's header and part definition are the placeable tree's (e01t01.pts: one cell, turns),
- its model is a copy of a road piece (e01r01's one flat object) whose mesh the mod draws in place of the road's:
  <name>.pts.offset_352.mod.gltf, a mesh made here from the town's own pictures,
- its collision is the small windmill's box (e01h08's cube1), moved and sized to the prop. The record holds zeros
  there, so the game rebuilds it from the copied box's glTF, whose points this script sets.

data/georama_plus.models.json indexes the copies' sources (the engine reads every <name>.models.json in the data
root). Also written: data/gedit/e01/mapinfo_plus.cfg (BLD_PARTS for plots 24+), data/gedit/e01/georama_plus.json
(how many of each, name numbers, menu picture), data/textures/georama_plus/<name>.png (the menu picture, drawn
here from the mesh) and lang/en_us.json + en_gb.json (names and descriptions, meswin.system).

usage: python make_props.py [game data folder] [mod folder]     (self-check: python make_props.py --check)
"""
import json
import math
import os
import struct
import sys
import zlib

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
MOD = os.path.dirname(HERE)
DATA_DEFAULT = r'D:\Games\PCSX2\DarkCloudPC\Chronicle\port\run\data'
SOURCE = 'e01'  # the town whose tree, road and windmill records every prop's record is made from
TOWN = 'e01'    # the town being written (main sets it per town in TOWNS)
TOWN_NO = 0     # message numbers: 1000 + town * 200 + name
FIRST_NAME, DESCRIPTION_GAP = 120, 20  # georama_plus.hpp kGeoramaPlusFirstName, kGeoramaPlusDescriptionGap

# where the copied pieces sit in gedit/e01/scene.scn (pts directory order: e01t01, e01r01, e01h08)
TREE, ROAD, WINDMILL = 'e01t01', 'e01r01', 'e01h08'
HEADER = 0xE0  # EPARTS_ARCHIVE
COLLISION_BOX = (-24.9, 0.0, -24.9, 24.9, 154.5, 24.9)  # cube1's points span this (published space)

# picture regions (u0, v0, u1, v1) of the town's textures, glTF uv (v down)
PLANK_H = ('e01t09', (0.0, 0.01, 1.0, 0.24))     # one horizontal plank
DARK = ('e01t24', (0.02, 0.0, 0.22, 1.0))        # dark weathered post wood
PLANKS = ('e01t14', (0.0, 0.0, 1.0, 1.0))        # light vertical planks
BARREL = ('e01t40', (0.10, 0.0, 0.48, 1.0))      # staves with two iron bands
CRATE = ('e01t12', (0.627, 0.781, 0.818, 0.975)) # a slatted crate's side
STONE = ('e01t11', (0.02, 0.04, 0.38, 0.97))     # rubble stone wall
IRON = ('e01t15', (0.52, 0.52, 0.73, 0.98))      # dark iron
GLASS = ('e01t11', (0.405, 0.13, 0.63, 0.45))    # a lit window's panes
STRAW = ('e01t10', (0.0, 0.0, 1.0, 1.0))         # thatch
SOIL = ('e01b14', (0.32, 0.32, 0.68, 0.68))      # dug earth
WATER = ('e01b20', (0.2, 0.2, 0.8, 0.8))         # dark water
GREEN = ('e01t12', (0.27, 0.03, 0.41, 0.47))     # grass
WHITE = ('e01t11', (0.45, 0.885, 0.62, 0.975))   # plaster white (flower heads take their colour from vertices)
RUNES = ('e01t04', (0.33, 0.22, 0.99, 0.75))     # painted letters on boards
SACK = ('e01t09_0', (0.60, 0.08, 0.90, 0.36))    # burlap sacking (inside its stitched border)
ROPE = ('e01t09_0', (0.25, 0.26, 0.37, 0.49))    # coarse burlap (rope, ties)
TUNIC = ('e01t09_0', (0.632, 0.51, 0.74, 0.65))  # teal homespun cloth (above its patterned band)
PATCH = ('e01t09_0', (0.38, 0.14, 0.49, 0.25))   # red patterned cloth
WOVEN = ('e01t09_0', (0.75, 0.5, 1.0, 0.75))     # woven straw (hats, baskets)
LINEN = ('e01t09_0', (0.25, 0.75, 0.5, 1.0))     # cream linen


class Mesh:
    """Triangles by picture: points, normals, uv, colours (1 = the game's neutral)."""

    def __init__(self):
        self.parts = {}

    def part(self, picture):
        return self.parts.setdefault(picture, {'P': [], 'N': [], 'UV': [], 'C': [], 'T': []})

    def poly(self, picture, points, uvs, colour=(1, 1, 1, 1), normal=None, normals=None):
        """A flat convex polygon, counter-clockwise seen from its front; uvs in 0..1 of the picture's region."""
        name, (u0, v0, u1, v1) = picture
        p = self.part(name)
        pts = [np.asarray(q, float) for q in points]
        if normals is None:
            n = normal if normal is not None else np.cross(pts[1] - pts[0], pts[2] - pts[0])
            n = np.asarray(n, float) / max(np.linalg.norm(n), 1e-9)
            normals = [n] * len(pts)
        base = len(p['P'])
        for q, (s, t), n in zip(pts, uvs, normals):
            p['P'].append(q)
            p['N'].append(np.asarray(n, float))
            p['UV'].append((u0 + (u1 - u0) * s, v0 + (v1 - v0) * t))
            p['C'].append(colour)
        for k in range(1, len(pts) - 1):
            p['T'].append((base, base + k, base + k + 1))

    def box(self, picture, lo, hi, colour=(1, 1, 1, 1), tile=None, top=None):
        """An axis box; each side shows the region once (tile: (units per region across, up) repeats it, by cells:
        the game clamps uvs, so none may leave the region)."""
        x0, y0, z0 = lo
        x1, y1, z1 = hi
        lo_, hi_ = np.array(lo, float), np.array(hi, float)

        def side(pic, origin, du, dv):
            """A face from origin spanning du (across) and dv (up), cut into tile-sized cells."""
            origin, du, dv = np.array(origin, float), np.array(du, float), np.array(dv, float)
            w, h = np.linalg.norm(du), np.linalg.norm(dv)
            nu = max(1, math.ceil(w / tile[0] - 1e-6)) if tile else 1
            nv = max(1, math.ceil(h / tile[1] - 1e-6)) if tile else 1
            for i in range(nu):
                for j in range(nv):
                    s0, s1 = i / nu, (i + 1) / nu
                    t0, t1 = j / nv, (j + 1) / nv
                    fu = (w / nu / tile[0]) if tile else 1
                    fv = (h / nv / tile[1]) if tile else 1
                    pts = [origin + du * s0 + dv * t0, origin + du * s1 + dv * t0, origin + du * s1 + dv * t1, origin + du * s0 + dv * t1]
                    self.poly(pic, pts, [(0, fv), (fu, fv), (fu, 0), (0, 0)], colour)

        dx, dy, dz = x1 - x0, y1 - y0, z1 - z0
        side(picture, (x0, y0, z1), (dx, 0, 0), (0, dy, 0))  # +z
        side(picture, (x1, y0, z0), (-dx, 0, 0), (0, dy, 0))  # -z
        side(picture, (x1, y0, z1), (0, 0, -dz), (0, dy, 0))  # +x
        side(picture, (x0, y0, z0), (0, 0, dz), (0, dy, 0))  # -x
        side(top or picture, (x0, y1, z1), (dx, 0, 0), (0, 0, -dz))  # top
        side(picture, (x0, y0, z0), (dx, 0, 0), (0, 0, dz))  # bottom

    def turned(self, picture, centre, size, angle, colour=(1, 1, 1, 1), top=None):
        """A box of size (w, h, d) standing at centre (x, y of its bottom, z), turned by angle about y."""
        before = {k: len(v['P']) for k, v in self.parts.items()}
        w, h, d = size
        self.box(picture, (-w / 2, 0, -d / 2), (w / 2, h, d / 2), colour, top=top)
        c, s = math.cos(angle), math.sin(angle)
        for name, p in self.parts.items():
            for i in range(before.get(name, 0), len(p['P'])):
                x, y, z = p['P'][i]
                p['P'][i] = np.array([centre[0] + c * x + s * z, centre[1] + y, centre[2] - s * x + c * z])
                nx, ny, nz = p['N'][i]
                p['N'][i] = np.array([c * nx + s * nz, ny, -s * nx + c * nz])

    def cylinder(self, picture, centre, y0, y1, radius, sides=12, cap=None, bulge=0.0, rings=1, colour=(1, 1, 1, 1),
                 inside=False, bottom=None):
        """Round sides wrapping the region once, the cap (a picture) on top (bottom: also below); bulge widens the
        middle (barrels)."""
        cx, cz = centre
        ys = [y0 + (y1 - y0) * k / rings for k in range(rings + 1)]
        rs = [radius * (1 + bulge * math.sin(math.pi * k / rings)) for k in range(rings + 1)]
        for k in range(rings):
            for i in range(sides):
                a0, a1 = 2 * math.pi * i / sides, 2 * math.pi * (i + 1) / sides
                pts, nrm = [], []
                for a, r, y in ((a0, rs[k], ys[k]), (a1, rs[k], ys[k]), (a1, rs[k + 1], ys[k + 1]), (a0, rs[k + 1], ys[k + 1])):
                    pts.append((cx + r * math.cos(a), y, cz - r * math.sin(a)))
                    n = np.array([math.cos(a), 0, -math.sin(a)])
                    nrm.append(-n if inside else n)
                uvs = [(i / sides, 1 - k / rings), ((i + 1) / sides, 1 - k / rings), ((i + 1) / sides, 1 - (k + 1) / rings),
                       (i / sides, 1 - (k + 1) / rings)]
                if inside:
                    pts, uvs, nrm = pts[::-1], uvs[::-1], nrm[::-1]
                self.poly(picture, pts, uvs, colour, normals=nrm)
        if cap is not None:
            r = rs[-1]
            ring = [(cx + r * math.cos(2 * math.pi * i / sides), y1, cz - r * math.sin(2 * math.pi * i / sides)) for i in range(sides)]
            uvs = [(0.5 + 0.5 * math.cos(2 * math.pi * i / sides), 0.5 - 0.5 * math.sin(2 * math.pi * i / sides)) for i in range(sides)]
            self.poly(cap, ring, uvs, colour)
        if bottom is not None:
            r = rs[0]
            ring = [(cx + r * math.cos(2 * math.pi * i / sides), y0, cz - r * math.sin(2 * math.pi * i / sides)) for i in range(sides)]
            uvs = [(0.5 + 0.5 * math.cos(2 * math.pi * i / sides), 0.5 - 0.5 * math.sin(2 * math.pi * i / sides)) for i in range(sides)]
            self.poly(bottom, ring[::-1], uvs[::-1], colour)

    def cone(self, picture, centre, y0, y1, radius, sides=12, colour=(1, 1, 1, 1)):
        """A pointed roof: triangles from a ring at y0 up to the point at y1."""
        cx, cz = centre
        apex = (cx, y1, cz)
        for i in range(sides):
            a0, a1 = 2 * math.pi * i / sides, 2 * math.pi * (i + 1) / sides
            p0 = (cx + radius * math.cos(a0), y0, cz - radius * math.sin(a0))
            p1 = (cx + radius * math.cos(a1), y0, cz - radius * math.sin(a1))
            self.poly(picture, [p0, p1, apex], [(i / sides, 1), ((i + 1) / sides, 1), ((i + 0.5) / sides, 0)], colour)

    def loft(self, picture, rings, sides=10, centre=(0, 0), colour=(1, 1, 1, 1), u_repeat=1.0, cap_top=None,
             cap_bottom=None, double=False):
        """A round body through rings (y, rx, rz[, ox, oz]) from the bottom up: smooth normals, the region wrapped
        u_repeat times around and once from bottom to top (above 1 only for a picture the texture's full width: a
        region of a shared sheet would run into its neighbours). double: also seen from inside."""
        cx, cz = centre
        R = [tuple(r) + (0.0, 0.0)[len(r) - 3:] if len(r) < 5 else tuple(r) for r in rings]
        ys = [r[0] for r in R]
        rad = [(r[1] + r[2]) / 2 for r in R]
        length = [0.0]
        for k in range(1, len(R)):
            length.append(length[-1] + math.hypot(ys[k] - ys[k - 1], rad[k] - rad[k - 1]) + 1e-6)
        P, Nn = {}, {}
        for k, (y, rx, rz, ox, oz) in enumerate(R):
            a, b = max(k - 1, 0), min(k + 1, len(R) - 1)
            dy = ys[b] - ys[a]
            dr = rad[b] - rad[a]
            if abs(dy) < 1e-4:
                dy = 1e-4 if dy >= 0 else -1e-4
            for i in range(sides + 1):
                t = 2 * math.pi * i / sides
                P[k, i] = np.array([cx + ox + rx * math.cos(t), y, cz + oz - rz * math.sin(t)])
                n = np.array([math.cos(t) / max(rx, 1e-3), -dr / dy / max(rad[k], 1e-3), -math.sin(t) / max(rz, 1e-3)])
                Nn[k, i] = n / np.linalg.norm(n)
        for k in range(len(R) - 1):
            v0, v1 = 1 - length[k] / length[-1], 1 - length[k + 1] / length[-1]
            for i in range(sides):
                u0, u1 = i / sides * u_repeat, (i + 1) / sides * u_repeat
                keys = [(k, i), (k, i + 1), (k + 1, i + 1), (k + 1, i)]
                uvs = [(u0, v0), (u1, v0), (u1, v1), (u0, v1)]
                self.poly(picture, [P[q] for q in keys], uvs, colour, normals=[Nn[q] for q in keys])
                if double:  # just inside the outer face: on the same spot the two would flicker
                    self.poly(picture, [P[q] - Nn[q] * 0.06 for q in keys[::-1]], uvs[::-1],
                              tuple(c * 0.8 for c in colour[:3]) + (1,), normals=[-Nn[q] for q in keys[::-1]])
        for cap, k, flip in ((cap_top, len(R) - 1, False), (cap_bottom, 0, True)):
            if cap is not None:
                ring = [P[k, i] for i in range(sides)]
                uvs = [(0.5 + 0.5 * math.cos(2 * math.pi * i / sides), 0.5 - 0.5 * math.sin(2 * math.pi * i / sides)) for i in range(sides)]
                self.poly(cap, ring[::-1] if flip else ring, uvs[::-1] if flip else uvs, colour)

    def ball(self, picture, centre, radii, sides=8, rings=5, colour=(1, 1, 1, 1)):
        x, y, z = centre
        rx, ry, rz = radii
        R = []
        for k in range(rings + 1):
            t = math.pi * k / rings
            f = max(math.sin(t), 0.02)
            R.append((y - ry * math.cos(t), rx * f, rz * f))
        self.loft(picture, R, sides, (x, z), colour)

    def blade(self, picture, root, tip, width, colour=(1, 1, 1, 1)):
        """A thin strip from root to tip, seen from both sides (straw, grass)."""
        root, tip = np.asarray(root, float), np.asarray(tip, float)
        d = tip - root
        side = np.cross(d, (0, 1, 0)) if abs(d[1]) < 0.9 * np.linalg.norm(d) else np.cross(d, (1, 0, 0))
        side = side / np.linalg.norm(side) * width / 2
        pts = [root - side, root + side, tip + side * 0.3, tip - side * 0.3]
        n = np.cross(pts[1] - pts[0], pts[2] - pts[0])
        n = n / np.linalg.norm(n) * 0.02
        self.poly(picture, pts, [(0, 1), (1, 1), (0.7, 0), (0.3, 0)], colour)
        self.poly(picture, [q - n for q in pts[::-1]], [(0.3, 0), (0.7, 0), (1, 1), (0, 1)], colour)

    def tuft(self, origin, direction, count, length, spread, rng, width=0.3):
        """Straw sticking out: blades fanned around direction."""
        d = np.asarray(direction, float)
        d = d / np.linalg.norm(d)
        for _ in range(count):
            v = d + rng.normal(0, spread, 3)
            v = v / np.linalg.norm(v) * length * rng.uniform(0.7, 1.15)
            o = np.asarray(origin, float) + rng.normal(0, 0.25, 3)
            o[1] = max(o[1], 0.06)
            t = o + v
            t[1] = max(t[1], 0.06)  # nothing below the ground
            g = rng.uniform(0.85, 1.1)
            self.blade(STRAW, o, t, width, (g * 1.1, g, g * 0.8, 1))

    def beam(self, picture, a, b, w, h, colour=(1, 1, 1, 1), chamfer=0.2, up=(0, 1, 0), along_u=False, end=None):
        """A hewn beam from a to b, w across (sideways) and h up, its long edges chamfered (no hard box). The region
        runs once along it (along_u: along its u, for pictures whose grain runs across) and once round it."""
        a, b = np.asarray(a, float), np.asarray(b, float)
        d = b - a
        t = d / np.linalg.norm(d)
        up = np.asarray(up, float)
        if abs(np.dot(t, up)) > 0.95:
            up = np.array([0.0, 0, 1]) if abs(t[2]) < 0.95 else np.array([1.0, 0, 0])
        side = np.cross(t, up)
        side /= np.linalg.norm(side)
        upv = np.cross(side, t)
        hw, hh = w / 2, h / 2
        c = min(chamfer, hw * 0.45, hh * 0.45)
        sec = [(hw, -hh + c), (hw, hh - c), (hw - c, hh), (-hw + c, hh), (-hw, hh - c), (-hw, -hh + c), (-hw + c, -hh),
               (hw - c, -hh)]
        pts = [side * x + upv * y for x, y in sec]
        per = [0.0]
        for k in range(8):
            per.append(per[-1] + np.linalg.norm(pts[(k + 1) % 8] - pts[k]))
        for k in range(8):
            p0, p1 = pts[k], pts[(k + 1) % 8]
            n = np.cross(p1 - p0, t)
            n /= np.linalg.norm(n)
            if np.dot(n, p0 + p1) < 0:
                n = -n
            f0, f1 = per[k] / per[-1], per[k + 1] / per[-1]
            q = [a + p0, a + p1, b + p1, b + p0]
            uv = [(0, f0), (0, f1), (1, f1), (1, f0)] if along_u else [(f0, 1), (f1, 1), (f1, 0), (f0, 0)]
            if np.dot(np.cross(q[1] - q[0], q[2] - q[0]), n) < 0:
                q, uv = q[::-1], uv[::-1]
            self.poly(picture, q, uv, colour, normal=n)
        for at, n in ((a, -t), (b, t)):
            ring = [at + q for q in pts]
            uv = [(x / w + 0.5, 0.5 - y / h) for x, y in sec]
            if np.dot(np.cross(ring[1] - ring[0], ring[2] - ring[0]), n) < 0:
                ring, uv = ring[::-1], uv[::-1]
            self.poly(end or picture, ring, uv, colour, normal=n)

    def mark(self):
        return {k: len(v['P']) for k, v in self.parts.items()}

    def transform(self, since, rotation, offset):
        """Turns (3x3 matrix) and moves everything added after mark() gave since."""
        R = np.asarray(rotation, float)
        for name, p in self.parts.items():
            for i in range(since.get(name, 0), len(p['P'])):
                p['P'][i] = R @ np.asarray(p['P'][i], float) + np.asarray(offset, float)
                p['N'][i] = R @ np.asarray(p['N'][i], float)

    def flower(self, x, z, height, petal, size=1.0):
        """A stem (two crossed blades) and a head of six petals around a white heart."""
        for a in (0.3, 0.3 + math.pi / 2):
            dx, dz = 0.16 * math.cos(a), 0.16 * math.sin(a)
            for flip in (1, -1):  # both faces
                ox, oz = (0.0, 0.0) if flip > 0 else (0.03 * dz / 0.16, -0.03 * dx / 0.16)  # apart, or they flicker
                pts = [(x - dx + ox, 0, z - dz + oz), (x + dx + ox, 0, z + dz + oz), (x + dx + ox, height, z + dz + oz),
                       (x - dx + ox, height, z - dz + oz)]
                self.poly(GREEN, pts if flip > 0 else pts[::-1], [(0, 1), (1, 1), (1, 0), (0, 0)], (1.2, 1.3, 1.0, 1))
        y = height
        heart = (x, y + 0.1, z)
        for i in range(6):  # petals cupped upward
            a0, a1 = 2 * math.pi * i / 6, 2 * math.pi * (i + 1) / 6
            p0 = (x + size * math.cos(a0), y + 0.5 * size, z - size * math.sin(a0))
            p1 = (x + size * math.cos(a1), y + 0.5 * size, z - size * math.sin(a1))
            self.poly(WHITE, [heart, p0, p1], [(0.5, 0.5), (0, 1), (1, 1)], petal, normal=(0, 1, 0))
            below = [(q[0], q[1] - 0.03, q[2]) for q in (heart, p1, p0)]
            self.poly(WHITE, below, [(0.5, 0.5), (1, 1), (0, 1)], petal, normal=(0, -1, 0))
        self.poly(WHITE, [(x - 0.35, y + 0.3, z + 0.35), (x + 0.35, y + 0.3, z + 0.35), (x + 0.35, y + 0.3, z - 0.35),
                          (x - 0.35, y + 0.3, z - 0.35)], [(0, 1), (1, 1), (1, 0), (0, 0)], (1.9, 1.7, 0.6, 1))

    def bounds(self):
        P = np.array([q for p in self.parts.values() for q in p['P']])
        return P.min(0), P.max(0)


# --- the props: (file name, plot, how many, name, description lines, build, collision box (lo, hi))


def shade(rng, lo=0.85, hi=1.08):
    """A little difference from board to board."""
    g = rng.uniform(lo, hi)
    return (g, g, g, 1)


def barrel(m, x, z, y0, h, r, colour=(1, 1, 1, 1)):
    """Staves bulging out, two iron hoops standing proud, a lid sunk inside the rim."""
    bulge = 0.12
    m.cylinder(BARREL, (x, z), y0, y0 + h, r, sides=14, rings=4, bulge=bulge, colour=colour)
    radius = lambda f: r * (1 + bulge * math.sin(math.pi * round(f * 4) / 4)) if abs(f * 4 - round(f * 4)) < 1e-9 else \
        float(np.interp(f, [k / 4 for k in range(5)], [r * (1 + bulge * math.sin(math.pi * k / 4)) for k in range(5)]))
    for f in (0.12, 0.88):
        rr = radius(f) + 0.06
        m.loft(IRON, [(y0 + h * f - 0.3, rr, rr), (y0 + h * f + 0.3, rr, rr)], sides=14, centre=(x, z))
    top = y0 + h
    m.cylinder(BARREL, (x, z), top - 0.4, top, r - 0.28, sides=14, inside=True, colour=colour)
    m.cylinder(PLANKS, (x, z), top - 0.42, top - 0.4, r - 0.28, sides=14, cap=PLANKS, colour=colour)  # the lid
    for i in range(14):  # the rim's top edge
        a0, a1 = 2 * math.pi * i / 14, 2 * math.pi * (i + 1) / 14
        m.poly(BARREL, [(x + (r - 0.28) * math.cos(a0), top, z - (r - 0.28) * math.sin(a0)),
                        (x + r * math.cos(a0), top, z - r * math.sin(a0)), (x + r * math.cos(a1), top, z - r * math.sin(a1)),
                        (x + (r - 0.28) * math.cos(a1), top, z - (r - 0.28) * math.sin(a1))],
               [(0, 0), (0, 0.06), (0.07, 0.06), (0.07, 0)], colour, normal=(0, 1, 0))


def stone(m, rng, centre, size):
    """A lumpy field stone."""
    sx, sy, sz = size
    since = m.mark()
    m.ball(STONE, (0, sy, 0), (sx, sy, sz), sides=6, rings=3, colour=shade(rng, 0.8, 1.05))
    m.transform(since, rot_y(rng.uniform(0, math.pi)), (centre[0], centre[1] - sy * 0.25, centre[2]))

def bench(m):
    rng = np.random.default_rng(21)
    for z in (-2.2, 0.0, 2.2):  # seat boards, each a little different
        j = rng.uniform(-0.25, 0.25)
        m.beam(PLANK_H, (-12 + j, 5.6 + rng.uniform(-0.04, 0.04), z), (12 + j, 5.6, z + rng.uniform(-0.08, 0.08)), 2.0, 0.8,
               shade(rng), along_u=True)
    for x in (-10.0, 10.0):
        sx = 1 if x > 0 else -1
        for z in (-2.4, 1.9):  # legs, splayed a little
            m.beam(DARK, (x + sx * 0.3, 0, z * 1.08), (x, 5.2, z), 1.1, 1.1, shade(rng))
        m.beam(DARK, (x, 2.0, -2.4), (x, 2.0, 1.9), 0.7, 0.7)  # stretcher
        m.beam(DARK, (x, 5.2, 3.0), (x, 11.6, 3.9), 1.0, 1.0)  # back post
        m.beam(DARK, (x + sx * 1.3, 8.2, -2.6), (x + sx * 1.3, 8.2, 3.3), 0.9, 0.6)  # arm rest
        m.beam(DARK, (x + sx * 1.3, 5.6, -2.3), (x + sx * 1.3, 8.2, -2.3), 0.7, 0.7)
    for y in (7.6, 10.0):  # back boards
        zb = 3.0 + (y - 5.2) / 6.4 * 0.9 + 0.6
        m.beam(PLANK_H, (-11.6, y, zb), (11.6, y + rng.uniform(-0.05, 0.05), zb), 0.6, 1.7, shade(rng), along_u=True)
    return (-12.3, 0, -2.7), (12.3, 11.6, 4.4)


def lamp_post(m):
    m.beam(STONE, (0, 0, 0), (0, 1.6, 0), 4.6, 4.6, chamfer=0.5)  # plinth
    m.beam(STONE, (0, 1.6, 0), (0, 2.4, 0), 3.2, 3.2, chamfer=0.3)
    m.loft(IRON, [(2.4, 0.95, 0.95), (3.1, 0.75, 0.75), (3.5, 1.0, 1.0), (3.9, 0.6, 0.6), (22.0, 0.5, 0.5),
                  (24.6, 0.55, 0.55), (25.0, 0.9, 0.9), (25.6, 0.95, 0.95)], sides=8)  # cast post
    m.beam(IRON, (0, 25.6, 0), (0, 26.2, 0), 5.4, 5.4, chamfer=0.3)  # lantern floor
    for sx, sz in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
        m.beam(IRON, (sx * 2.3, 26.2, sz * 2.3), (sx * 2.3, 31.0, sz * 2.3), 0.45, 0.45, chamfer=0.1)
    m.beam(IRON, (0, 31.0, 0), (0, 31.5, 0), 5.6, 5.6, chamfer=0.25)
    glow = (1.7, 1.6, 1.3, 1)
    for q in (((-2.0, 2.0), (2.0, 2.0)), ((2.0, -2.0), (-2.0, -2.0)), ((2.0, 2.0), (2.0, -2.0)), ((-2.0, -2.0), (-2.0, 2.0))):
        (xa, za), (xb, zb) = q
        m.poly(GLASS, [(xa, 26.2, za), (xb, 26.2, zb), (xb, 31, zb), (xa, 31, za)], [(0, 1), (1, 1), (1, 0), (0, 0)], glow)
    since = m.mark()
    m.loft(IRON, [(31.5, 4.4, 4.4), (32.1, 3.7, 3.7), (33.9, 0.9, 0.9), (34.2, 0.05, 0.05)], sides=4)  # roof
    m.transform(since, rot_y(math.pi / 4), (0, 0, 0))
    m.ball(IRON, (0, 34.6, 0), (0.45, 0.45, 0.45), sides=6, rings=4)
    return (-2.3, 0, -2.3), (2.3, 35, 2.3)


def fence(m):
    rng = np.random.default_rng(4)
    z = 44.0  # along the plot's edge; turn it to fence another side
    xs = (-48.9, -24.5, 0.0, 24.5, 48.9)
    tops = []
    for x in xs:
        h = 12 + rng.uniform(-0.6, 0.5)
        lean = (rng.uniform(-0.15, 0.15), rng.uniform(-0.15, 0.15))
        top = (x + lean[0], h, z + lean[1])
        m.beam(DARK, (x, 0, z), top, 1.6, 1.6, shade(rng), chamfer=0.35)
        since = m.mark()
        m.loft(DARK, [(0, 1.1, 1.1), (1.0, 0.05, 0.05)], sides=4)  # pointed top
        m.transform(since, rot_y(math.pi / 4), top)
        tops.append(top)
    for y0 in (4.6, 8.8):  # rails on the posts' face, sagging a little
        for i in range(len(xs) - 1):
            a = (max(xs[i] - 0.6, -49.8), y0 + rng.uniform(-0.2, 0.2), z + 1.0)
            b = (min(xs[i + 1] + 0.6, 49.8), y0 + rng.uniform(-0.2, 0.2), z + 1.0)
            m.beam(PLANK_H, a, b, 0.5, 1.5, shade(rng), along_u=True)
    return (-50, 0, z - 1.2), (50, 13.6, z + 1.4)


def barrels(m):
    rng = np.random.default_rng(8)
    for x, z, h in ((-4.6, -3.0, 9.0), (3.4, -3.8, 8.4), (-0.6, 3.8, 9.4)):
        barrel(m, x, z, 0, h, 3.0, shade(rng, 0.88, 1.05))
    return (-7.6, 0, -6.8), (6.4, 9.4, 6.8)


def crates(m):
    rng = np.random.default_rng(12)
    m.turned(CRATE, (-3.5, 0, -1.5), (9, 9, 9), 0.0)
    m.turned(CRATE, (6.0, 0, 3.0), (7, 7, 7), 0.35)
    m.turned(CRATE, (-3.2, 9, -1.4), (6, 6, 6), 0.55)
    m.tuft((-3.2, 15.0, -1.4), (0, 1, 0), 9, 1.6, 0.7, rng)  # packing straw out of the top one
    m.tuft((6.0, 7.0, 3.0), (0, 1, 0), 6, 1.3, 0.7, rng)
    m.loft(SACK, [(0, 1.7, 1.5), (1.5, 2.1, 1.8), (3.0, 2.0, 1.75), (3.9, 1.2, 1.05), (4.3, 0.55, 0.5), (4.8, 0.8, 0.75),
                  (5.0, 0.02, 0.02)], sides=12, centre=(4.6, -4.2), cap_bottom=SACK)  # a sack beside them
    m.loft(ROPE, [(4.05, 0.72, 0.66), (4.45, 0.62, 0.58)], sides=8, centre=(4.6, -4.2), colour=(0.85, 0.7, 0.5, 1))
    return (-8, 0, -6.3), (10.5, 15, 7.5)


def flower_bed(m):
    rng = np.random.default_rng(7)
    w, d = 17.0, 6.2
    per = 2 * (2 * w + 2 * d)
    n = 40
    for k in range(n):  # a border of field stones
        t = k / n * per
        if t < 2 * w:
            x, z = -w + t, -d
        elif t < 2 * w + 2 * d:
            x, z = w, -d + (t - 2 * w)
        elif t < 4 * w + 2 * d:
            x, z = w - (t - 2 * w - 2 * d), d
        else:
            x, z = -w, d - (t - 4 * w - 2 * d)
        stone(m, rng, (x + rng.uniform(-0.3, 0.3), 0.0, z + rng.uniform(-0.3, 0.3)),
              (rng.uniform(1.1, 1.5), rng.uniform(0.9, 1.3), rng.uniform(1.0, 1.3)))
    gx, gz = 8, 4  # the soil, heaped a little in the middle
    hgt = lambda x, z: 1.2 + 0.5 * math.cos(math.pi * x / (2 * w)) * math.cos(math.pi * z / (2 * d))
    for i in range(gx):
        for j in range(gz):
            x0, x1 = -w + 2 * w * i / gx, -w + 2 * w * (i + 1) / gx
            z0, z1 = -d + 2 * d * j / gz, -d + 2 * d * (j + 1) / gz
            m.poly(SOIL, [(x0, hgt(x0, z1), z1), (x1, hgt(x1, z1), z1), (x1, hgt(x1, z0), z0), (x0, hgt(x0, z0), z0)],
                   [(i / gx, (j + 1) / gz), ((i + 1) / gx, (j + 1) / gz), ((i + 1) / gx, j / gz), (i / gx, j / gz)])
    colours = [(1.9, 0.35, 0.35, 1), (1.9, 1.7, 0.4, 1), (1.2, 0.6, 1.8, 1), (1.9, 1.9, 1.9, 1), (1.9, 0.9, 0.3, 1)]
    k = 0
    for row, z in enumerate((-3.0, 0.0, 3.0)):
        for i in range(7):  # leafy clumps, each with a few small flowers of one colour
            x = -w + 3.2 + i * 4.6 + (2.0 if row == 1 else 0) + rng.uniform(-0.6, 0.6)
            zz = z + rng.uniform(-0.5, 0.5)
            base = hgt(x, zz) - 0.1
            since = m.mark()
            for _ in range(7):
                a = rng.uniform(0, 2 * math.pi)
                l = rng.uniform(1.4, 2.1)
                g = rng.uniform(0.95, 1.15)
                m.blade(GREEN, (x, 0.05, zz), (x + l * math.cos(a), rng.uniform(0.9, 1.7), zz - l * math.sin(a)), 0.6,
                        (1.15 * g, 1.3 * g, 0.95 * g, 1))
            for _ in range(int(rng.integers(2, 4))):
                m.flower(x + rng.uniform(-0.7, 0.7), zz + rng.uniform(-0.7, 0.7), rng.uniform(1.8, 2.8),
                         colours[k % len(colours)], size=rng.uniform(0.55, 0.75))
            m.transform(since, np.eye(3), (0, base, 0))
            k += 1
    return (-w - 1.5, 0, -d - 1.5), (w + 1.5, 2.6, d + 1.5)


def well(m):
    rng = np.random.default_rng(13)
    m.cylinder(STONE, (0, 0), 0, 6.5, 8.5, sides=16, cap=None)
    m.cylinder(STONE, (0, 0), 0, 6.5, 6.8, sides=16, inside=True)
    for i in range(16):  # cap stones round the rim, set close
        a = 2 * math.pi * (i + 0.5) / 16
        since = m.mark()
        stone(m, rng, (7.65 * math.cos(a), 6.6, -7.65 * math.sin(a)), (1.6, 0.8, 1.15))
        for p in m.parts.values():  # weathered darker than the wall
            for j in range(since.get(STONE[0], 0) if p is m.parts.get(STONE[0]) else len(p['C']), len(p['C'])):
                c = p['C'][j]
                p['C'][j] = (c[0] * 0.72, c[1] * 0.7, c[2] * 0.66, c[3])
    m.poly(WATER, [(6.8 * math.cos(2 * math.pi * i / 16), 3.5, -6.8 * math.sin(2 * math.pi * i / 16)) for i in range(16)],
           [(0.5 + 0.5 * math.cos(2 * math.pi * i / 16), 0.5 - 0.5 * math.sin(2 * math.pi * i / 16)) for i in range(16)],
           (0.7, 0.8, 0.9, 1), normal=(0, 1, 0))
    for x in (-7.9, 7.9):  # posts on the rim
        m.beam(DARK, (x, 0, 0), (x, 20, 0), 1.4, 1.4, shade(rng), chamfer=0.3)
    since = m.mark()  # the winch: a log turned by a crank
    m.loft(DARK, [(-7.2, 0.7, 0.7), (7.2, 0.7, 0.7)], sides=8, cap_top=PLANKS, cap_bottom=PLANKS)
    m.transform(since, rot_z(-math.pi / 2), (0, 16.6, 0))
    since = m.mark()
    m.loft(ROPE, [(-1.6, 0.78, 0.78), (1.6, 0.78, 0.78)], sides=8, colour=(0.85, 0.7, 0.5, 1))  # rope wound on it
    m.transform(since, rot_z(-math.pi / 2), (0, 16.6, 0))
    m.beam(IRON, (8.6, 16.6, 0), (9.6, 16.6, 0), 0.35, 0.35)
    m.beam(IRON, (9.6, 16.6, 0), (9.6, 14.6, 0), 0.35, 0.35)  # crank
    m.beam(DARK, (9.6, 14.6, 0), (10.6, 14.6, 0), 0.4, 0.4)
    m.beam(ROPE, (0, 9.2, 0), (0, 16.0, 0), 0.18, 0.18, (0.85, 0.7, 0.5, 1))
    barrel(m, 0, 0, 7.0, 2.4, 1.3)  # the bucket
    m.beam(IRON, (-1.3, 9.4, 0), (0, 10.4, 0), 0.12, 0.12)
    m.beam(IRON, (0, 10.4, 0), (1.3, 9.4, 0), 0.12, 0.12)
    for side in (1, -1):  # thatched gable roof along x
        pts = [(-11, 18.8, side * 8.0), (11, 18.8, side * 8.0), (11, 24.5, 0), (-11, 24.5, 0)]
        if side < 0:
            pts = [pts[1], pts[0], pts[3], pts[2]]
        m.poly(STRAW, pts, [(0, 1), (1, 1), (1, 0), (0, 0)])
        m.poly(STRAW, [(x, y - 0.08, z) for x, y, z in pts[::-1]], [(0, 0), (1, 0), (1, 1), (0, 1)])  # underside
    m.beam(DARK, (-11.4, 24.6, 0), (11.4, 24.6, 0), 0.8, 0.8)  # ridge
    m.beam(DARK, (-9.0, 20.0, 0), (9.0, 20.0, 0), 0.9, 0.9)  # tie beam
    for x in (-11, 11):
        tri = [(x, 18.8, -8.0), (x, 18.8, 8.0), (x, 24.5, 0)]
        m.poly(PLANKS, tri if x > 0 else tri[::-1], [(0, 1), (1, 1), (0.5, 0)])
    return (-9.4, 0, -9.4), (9.4, 24.5, 9.4)


def signpost(m):
    rng = np.random.default_rng(17)
    m.beam(DARK, (0, 0, 0), (0, 21, 0), 1.6, 1.6, chamfer=0.35)
    since = m.mark()
    m.loft(DARK, [(0, 1.1, 1.1), (1.2, 0.05, 0.05)], sides=4)
    m.transform(since, rot_y(math.pi / 4), (0, 21, 0))
    for k in range(4):  # stones packed round its foot
        a = 2 * math.pi * k / 4 + 0.4
        stone(m, rng, (2.0 * math.cos(a), 0, -2.0 * math.sin(a)), (rng.uniform(0.9, 1.3), rng.uniform(0.6, 0.9), 1.0))

    def arrow(y0, y1, length, angle):
        c, s = math.cos(angle), math.sin(angle)
        mid = (y0 + y1) / 2
        outline = [(0.8, y0), (length - 2.5, y0), (length, mid), (length - 2.5, y1), (0.8, y1)]
        for zf, flip in ((0.45, 1), (-0.45, -1)):
            pts = [(c * x + s * zf, y, -s * x + c * zf) for x, y in outline]
            uvs = [((x - 0.8) / (length - 0.8), (y1 - y) / (y1 - y0)) for x, y in outline]
            if flip < 0:
                pts, uvs = pts[::-1], uvs[::-1]
            m.poly(RUNES, pts, uvs)
        for i in range(len(outline)):  # edges
            (xa, ya), (xb, yb) = outline[i], outline[(i + 1) % len(outline)]
            quad = [(xa, ya, 0.45), (xb, yb, 0.45), (xb, yb, -0.45), (xa, ya, -0.45)]
            quad = [(c * x + s * z, y, -s * x + c * z) for x, y, z in quad]
            m.poly(DARK, quad[::-1] if i == len(outline) - 1 else quad, [(0, 0), (1, 0), (1, 0.05), (0, 0.05)])

    arrow(16.0, 19.6, 13.0, 0.0)
    arrow(11.2, 14.8, 12.0, math.pi * 0.85)
    return (-1.1, 0, -1.1), (1.1, 22.2, 1.1)


def rot_x(a):
    return [[1, 0, 0], [0, math.cos(a), -math.sin(a)], [0, math.sin(a), math.cos(a)]]


def rot_z(a):
    return [[math.cos(a), -math.sin(a), 0], [math.sin(a), math.cos(a), 0], [0, 0, 1]]


def log(m, centre, length, radius, along_z=False):
    """A log lying down: bark (dark wood) round, end grain (planks) on both ends."""
    since = m.mark()
    m.cylinder(DARK, (0, 0), -length / 2, length / 2, radius, sides=10, cap=PLANKS, bottom=PLANKS)
    m.transform(since, rot_x(math.pi / 2) if along_z else rot_z(-math.pi / 2), centre)


def wheel(m, centre, radius, thickness):
    since = m.mark()
    m.cylinder(DARK, (0, 0), -thickness / 2, thickness / 2, radius, sides=14, cap=PLANKS, bottom=PLANKS)
    m.cylinder(IRON, (0, 0), -thickness / 2 - 0.15, thickness / 2 + 0.15, 0.9, sides=8, cap=IRON, bottom=IRON)  # hub
    m.transform(since, rot_x(math.pi / 2), centre)


def haystack(m):
    m.cylinder(STRAW, (0, 0), 0, 7, 7, sides=14, rings=3, bulge=0.08)
    m.loft(STRAW, [(7, 7, 7), (9.5, 6.1, 6.1), (11.5, 4.2, 4.2), (12.7, 2.1, 2.1), (13.1, 0.05, 0.05)], sides=14)  # domed top
    m.cylinder(STRAW, (9, 5), 0, 4, 4, sides=12, rings=2, bulge=0.08)
    m.loft(STRAW, [(4, 4, 4), (5.4, 3.5, 3.5), (6.6, 2.4, 2.4), (7.3, 1.2, 1.2), (7.5, 0.05, 0.05)], sides=12, centre=(9, 5))
    rng = np.random.default_rng(9)
    for cx, cz, r, h in ((0, 0, 7, 7), (9, 5, 4, 4)):  # loose straw sticking out
        for k in range(int(r * 3)):
            t, y = rng.uniform(0, 2 * math.pi), rng.uniform(0.3, h)
            m.tuft((cx + (r + 0.2) * math.cos(t), y, cz - (r + 0.2) * math.sin(t)),
                   (math.cos(t), rng.uniform(-0.6, 0.2), -math.sin(t)), 3, 1.6, 0.4, rng, width=0.28)
        for k in range(int(r * 2)):  # and fallen round its foot
            t, d = rng.uniform(0, 2 * math.pi), r + rng.uniform(0.3, 1.8)
            m.tuft((cx + d * math.cos(t), 0.08, cz - d * math.sin(t)), (rng.uniform(-1, 1), 0.02, rng.uniform(-1, 1)), 2, 1.6,
                   0.2, rng, width=0.28)
    return (-7, 0, -7), (13, 13, 9)


def spoked_wheel(m, centre, radius, rng):
    cx, cy, cz = centre
    seg = 14
    ring = [(cx + radius * math.cos(2 * math.pi * k / seg), cy + radius * math.sin(2 * math.pi * k / seg), cz) for k in range(seg)]
    for k in range(seg):  # felloes
        a, b = np.array(ring[k]), np.array(ring[(k + 1) % seg])
        m.beam(DARK, a + (a - b) * 0.04, b + (b - a) * 0.04, 0.8, 0.75, shade(rng), up=(0, 0, 1), chamfer=0.15)
    for k in range(7):  # spokes
        a = 2 * math.pi * (k + 0.5) / 7
        m.beam(DARK, (cx + 0.7 * math.cos(a), cy + 0.7 * math.sin(a), cz),
               (cx + (radius - 0.3) * math.cos(a), cy + (radius - 0.3) * math.sin(a), cz), 0.4, 0.4, up=(0, 0, 1))
    since = m.mark()
    m.loft(IRON, [(-0.6, 0.85, 0.85), (0.6, 0.85, 0.85)], sides=8, cap_top=IRON, cap_bottom=IRON)  # hub
    m.transform(since, rot_x(math.pi / 2), centre)


def hand_cart(m):
    rng = np.random.default_rng(31)
    for k in range(5):  # floor boards
        z = -3.6 + 1.8 * k
        m.beam(PLANK_H, (-8, 5.0, z), (8, 5.0, z), 1.75, 0.6, shade(rng), along_u=True)
    for z in (-4.3, 4.3):  # side boards
        for y in (6.0, 7.7):
            m.beam(PLANK_H, (-8.2, y, z), (8.2, y + rng.uniform(-0.05, 0.05), z), 0.5, 1.6, shade(rng), along_u=True)
    for x in (-8.0, 8.0):  # end boards
        m.beam(PLANK_H, (x, 6.0, -4.0), (x, 6.0, 4.0), 0.5, 1.6, shade(rng), along_u=True)
        m.beam(PLANK_H, (x, 7.7, -4.0), (x, 7.7, 4.0), 0.5, 1.6, shade(rng), along_u=True)
    for x in (-8.0, 8.0):  # corner stakes
        for z in (-4.3, 4.3):
            m.beam(DARK, (x, 4.6, z), (x, 8.8, z), 0.7, 0.7)
    for z in (-5.3, 5.3):
        spoked_wheel(m, (1, 4.2, z), 4.2, rng)
    m.beam(IRON, (1, 4.2, -5.0), (1, 4.2, 5.0), 0.6, 0.6)  # axle
    for z in (-3.0, 3.0):
        m.beam(DARK, (-8.0, 4.5, z), (15, 4.8, z), 0.8, 0.8)  # shafts, the bed resting on them
        m.beam(DARK, (13.8, 0, z), (13.8, 4.5, z), 0.7, 0.7)  # the stand the shafts rest on
    m.turned(CRATE, (-3.5, 5.3, 0), (5.5, 5.5, 5.5), 0.2)
    barrel(m, 3.6, 0, 5.3, 4.8, 2.1)
    m.tuft((-3.5, 10.8, 0), (0, 1, 0), 6, 1.2, 0.7, rng)
    return (-8.4, 0, -6.3), (15.2, 10.8, 6.3)


def scarecrow(m):
    rng = np.random.default_rng(11)
    m.loft(DARK, [(0, 0.75, 0.7), (10, 0.68, 0.66), (19.2, 0.6, 0.58), (19.4, 0.3, 0.3)], sides=8)  # post
    since = m.mark()
    m.loft(DARK, [(-8.4, 0.45, 0.42), (8.4, 0.42, 0.4)], sides=6, cap_top=PLANKS, cap_bottom=PLANKS)  # cross bar
    m.transform(since, rot_z(-math.pi / 2), (0, 14.3, 0))
    torso = [(8.2, 3.5, 2.1), (9.0, 3.3, 2.0), (11.5, 3.0, 1.8), (13.6, 3.2, 1.9), (14.9, 3.1, 1.8), (15.6, 1.5, 1.2),
             (15.8, 1.0, 0.9)]
    m.loft(TUNIC, torso, sides=12, double=True)
    for i in range(12):  # a ragged hem
        t0, t1 = 2 * math.pi * i / 12, 2 * math.pi * (i + 1) / 12
        tm = (t0 + t1) / 2
        p0 = (3.5 * math.cos(t0), 8.2, -2.1 * math.sin(t0))
        p1 = (3.5 * math.cos(t1), 8.2, -2.1 * math.sin(t1))
        drop = rng.uniform(0.6, 1.7)
        tip = (3.55 * math.cos(tm), 8.2 - drop, -2.15 * math.sin(tm))
        m.poly(TUNIC, [p1, p0, tip], [(1, 0), (0, 0), (0.5, 0.3)])
        inner = [(q[0] * 0.985, q[1], q[2] * 0.97) for q in (p0, p1, tip)]
        m.poly(TUNIC, inner, [(0, 0), (1, 0), (0.5, 0.3)], (0.8, 0.8, 0.8, 1))
    rope = (0.85, 0.7, 0.5, 1)
    m.loft(ROPE, [(9.3, 3.36, 2.05), (9.9, 3.28, 2.0)], sides=12, colour=rope)  # rope belt
    for (x0, x1), (y0, y1) in (((-0.5, 1.1), (10.6, 12.2)),):  # a patch, following the chest's curve
        xs = np.linspace(x0, x1, 4)
        zs = [1.8 * math.sqrt(1 - (x / 3.0) ** 2) + 0.05 for x in xs]
        for j in range(3):
            m.poly(PATCH, [(xs[j], y0, zs[j]), (xs[j + 1], y0, zs[j + 1]), (xs[j + 1], y1, zs[j + 1]), (xs[j], y1, zs[j])],
                   [(j / 3, 1), ((j + 1) / 3, 1), ((j + 1) / 3, 0), (j / 3, 0)])
    for sx in (1, -1):  # sleeves, sagging a little toward the cuffs
        rings = [(0, 1.45, 1.35, 0, 0), (1.5, 1.35, 1.25, 0.15, 0), (3.4, 1.25, 1.15, 0.35, 0), (4.4, 1.55, 1.4, 0.45, 0),
                 (4.6, 1.6, 1.45, 0.45, 0)]
        since = m.mark()
        m.loft(TUNIC, [(y, rx, rz, ox * sx, oz) for y, rx, rz, ox, oz in rings], sides=10, double=True)
        m.transform(since, rot_z(-sx * math.pi / 2), (sx * 2.7, 14.3, 0))
        m.tuft((sx * 7.1, 13.9, 0), (sx, -0.2, 0), 10, 2.4, 0.35, rng)  # straw hands
    for k in range(7):  # straw poking out under the shirt
        t = 2 * math.pi * k / 7 + 0.2
        m.tuft((2.6 * math.cos(t), 8.6, -1.6 * math.sin(t)), (0.35 * math.cos(t), -1, -0.35 * math.sin(t)), 3, 1.8, 0.3, rng)
    head = [(15.6, 0.9, 0.85), (15.9, 1.6, 1.5), (16.6, 2.3, 2.1), (17.6, 2.55, 2.35), (18.8, 2.5, 2.3), (19.8, 2.1, 1.95),
            (20.5, 1.3, 1.2), (20.8, 0.4, 0.4), (20.85, 0.02, 0.02)]
    m.loft(SACK, head, sides=12)  # a stuffed sack
    m.loft(ROPE, [(15.7, 1.08, 1.02), (16.15, 1.14, 1.08)], sides=10, colour=rope)  # tied at the neck
    m.tuft((0, 15.6, 1.0), (0, -0.4, 1), 4, 0.9, 0.5, rng, width=0.25)

    def face_z(x, y):  # the sack's front at (x, y)
        rx = float(np.interp(y, [h[0] for h in head], [h[1] for h in head]))
        rz = float(np.interp(y, [h[0] for h in head], [h[2] for h in head]))
        return rz * math.sqrt(max(1 - (x / rx) ** 2, 0)) + 0.06

    thread = (0.3, 0.26, 0.22, 1)

    def stitch(a, b, w=0.17):
        (xa, ya), (xb, yb) = a, b
        d = np.array([xb - xa, yb - ya])
        n = np.array([-d[1], d[0]]) / np.linalg.norm(d) * w / 2
        pts = [(xa - n[0], ya - n[1]), (xb - n[0], yb - n[1]), (xb + n[0], yb + n[1]), (xa + n[0], ya + n[1])]
        m.poly(DARK, [(x, y, face_z(x, y)) for x, y in pts], [(0, 1), (1, 1), (1, 0), (0, 0)], thread, normal=(0, 0, 1))

    for ex in (-0.95, 0.95):  # cross-stitched eyes
        stitch((ex - 0.38, 18.2), (ex + 0.38, 18.95))
        stitch((ex - 0.38, 18.95), (ex + 0.38, 18.2))
    xs = np.linspace(-1.2, 1.2, 6)  # a stitched grin
    for j in range(5):
        xa, xb = xs[j] + 0.06, xs[j + 1] - 0.06
        stitch((xa, 17.1 + 0.28 * (xa / 1.2) ** 2), (xb, 17.1 + 0.28 * (xb / 1.2) ** 2), 0.15)
    m.loft(WOVEN, [(20.2, 2.55, 2.4), (21.7, 2.35, 2.2), (22.7, 1.9, 1.8), (23.2, 1.1, 1.05), (23.35, 0.02, 0.02)],
           sides=12)  # straw hat: crown
    m.loft(WOVEN, [(20.35, 2.5, 2.35), (20.45, 3.6, 3.4), (20.2, 4.8, 4.6), (19.7, 5.5, 5.3)], sides=14,
           double=True)  # its drooping brim
    m.loft(PATCH, [(20.3, 2.62, 2.47), (20.9, 2.55, 2.4)], sides=12)  # hat band
    return (-1.2, 0, -1.2), (1.2, 23.4, 1.2)


def log_pile(m):
    rng = np.random.default_rng(23)
    rows = (((-5.4, -1.8, 1.8, 5.4), 0.0), ((-3.6, 0.0, 3.6), 0.4), ((-1.8, 1.8), -0.3))
    r0 = 1.8
    for k, (zs, dx) in enumerate(rows):
        for j, z in enumerate(zs):
            r = r0 * rng.uniform(0.9, 1.02)
            log(m, (dx + rng.uniform(-0.5, 0.5), r0 + k * r0 * math.sqrt(3), z), rng.uniform(14.5, 16.0), r)
    for x in (-5.5, 5.5):  # stakes keeping the pile from rolling
        for z in (-7.7, 7.7):
            m.beam(DARK, (x, 0, z), (x + rng.uniform(-0.2, 0.2), 8.0 + rng.uniform(-0.5, 0.5), z * 1.02), 0.8, 0.8,
                   shade(rng), chamfer=0.2)
    return (-8.5, 0, -8.3), (8.5, r0 + 2 * r0 * math.sqrt(3) + r0, 8.3)


def market_stall(m):
    rng = np.random.default_rng(5)
    m.box(PLANKS, (-14, 0, -4), (14, 8, 4), tile=(14, 8))  # counter
    m.box(PLANK_H, (-14.5, 8, -4.5), (14.5, 8.8, 4.5))
    for x in (-14, 13.2):
        m.box(DARK, (x, 0, 7.0), (x + 0.8, 20, 7.8))  # front posts
        m.box(DARK, (x, 0, -4.8), (x + 0.8, 24, -4.0))  # back posts
    stripes, steps = 7, 4
    for i in range(stripes):  # the awning: red and cream linen, sagging between the poles
        x0, x1 = -14.8 + 29.6 * i / stripes, -14.8 + 29.6 * (i + 1) / stripes
        colour = (1.55, 0.5, 0.42, 1) if i % 2 == 0 else (1.2, 1.15, 1.05, 1)
        under = tuple(c * 0.7 for c in colour[:3]) + (1,)

        def at(x, t):
            sag = 0.7 * math.sin(math.pi * t) * (0.6 + 0.4 * math.sin(math.pi * (x + 14.8) / 29.6))
            return (x, 20 + 4 * t - sag, 8.6 - 13.4 * t)

        for k in range(steps):
            t0, t1 = k / steps, (k + 1) / steps
            pts = [at(x0, t0), at(x1, t0), at(x1, t1), at(x0, t1)]
            uvs = [(0, 1 - t0), (1, 1 - t0), (1, 1 - t1), (0, 1 - t1)]
            m.poly(LINEN, pts, uvs, colour, normal=(0, 13.4, 4))  # one normal: no banding between the panels
            m.poly(LINEN, [(x, y - 0.06, z) for x, y, z in pts[::-1]], uvs[::-1], under, normal=(0, -13.4, -4))
        xm, w = (x0 + x1) / 2, (x1 - x0) / 2
        flap = [(x0, 20, 8.62), (x1, 20, 8.62)] + [(xm + w * math.cos(a), 19.1 - 0.9 * math.sin(a), 8.62)
                                                  for a in np.linspace(0, math.pi, 7)]
        uvs = [((x - x0) / (x1 - x0), (20 - y) / 2) for x, y, z in flap]
        m.poly(LINEN, flap, uvs, colour, normal=(0, 0, 1))  # scalloped valance
        m.poly(LINEN, [(x, y, z - 0.05) for x, y, z in flap[::-1]], uvs[::-1], under, normal=(0, 0, -1))
    for x, fruit, r, n, skin in ((-9, (1.4, 0.32, 0.26, 1), 0.8, 14, WHITE), (0, (1.55, 0.85, 0.28, 1), 0.8, 14, WHITE),
                                 (9, (0.95, 1.1, 0.75, 1), 1.15, 5, GREEN)):  # apples, oranges, leafy cabbages
        m.loft(WOVEN, [(8.8, 2.0, 1.8), (9.4, 2.5, 2.2), (10.6, 2.8, 2.5), (10.8, 2.9, 2.6)], sides=12, centre=(x, 0.3), double=True, cap_bottom=WOVEN)  # a basket
        placed = []
        for k in range(n):  # heaped with apples, oranges or cabbages
            for _ in range(30):
                a, d = rng.uniform(0, 2 * math.pi), rng.uniform(0, 2.6 - r)
                p = np.array([x + d * math.cos(a), 0, 0.3 - d * math.sin(a) * 0.85])
                y = 9.9 + r * 0.6 - 0.25 * d
                for q in placed:  # rest on the fruit already there
                    gap = np.hypot(*(p - q)[[0, 2]])
                    if gap < 2 * r:
                        y = max(y, q[1] + math.sqrt(4 * r * r - gap * gap) * 0.9)
                if y < 9.9 + r * 0.6 + 2.6 * r:
                    p[1] = y
                    placed.append(p)
                    break
            else:
                continue
            g = rng.uniform(0.85, 1.1)
            m.ball(skin, tuple(placed[-1]), (r, r * 0.92, r), sides=7, rings=4, colour=tuple(c * g for c in fruit[:3]) + (1,))
    m.loft(SACK, [(0, 1.7, 1.5), (1.5, 2.1, 1.8), (3.4, 2.0, 1.75), (4.4, 1.2, 1.05), (4.8, 0.55, 0.5), (5.3, 0.85, 0.8),
                  (5.5, 0.02, 0.02)], sides=12, centre=(-10.6, 6.0), cap_bottom=SACK)  # a sack of grain by the counter
    m.loft(ROPE, [(4.55, 0.72, 0.66), (4.95, 0.62, 0.58)], sides=8, centre=(-10.6, 6.0), colour=(0.85, 0.7, 0.5, 1))
    return (-14.5, 0, -4.8), (14.5, 24, 8.7)


def water_trough(m):
    rng = np.random.default_rng(29)
    for z in (-1.8, 0.0, 1.8):  # bottom boards
        m.beam(PLANK_H, (-9, 2.4, z), (9, 2.4, z), 1.8, 0.7, shade(rng), along_u=True)
    for z in (-2.75, 2.75):  # sides, two boards each
        for y in (3.55, 5.15):
            m.beam(PLANK_H, (-9, y, z), (9, y, z), 0.5, 1.6, shade(rng), along_u=True)
    for x in (-8.75, 8.75):  # ends
        for y in (3.55, 5.15):
            m.beam(PLANK_H, (x, y, -2.5), (x, y, 2.5), 0.5, 1.6, shade(rng), along_u=True)
    for x in (-5.0, 5.0):  # iron straps round it
        m.beam(IRON, (x, 2.0, -3.05), (x, 6.0, -3.05), 0.5, 0.12, chamfer=0.03)
        m.beam(IRON, (x, 2.0, 3.05), (x, 6.0, 3.05), 0.5, 0.12, chamfer=0.03)
    m.poly(WATER, [(-8.5, 5.3, 2.5), (8.5, 5.3, 2.5), (8.5, 5.3, -2.5), (-8.5, 5.3, -2.5)], [(0, 1), (1, 1), (1, 0), (0, 0)],
           (0.7, 0.8, 0.9, 1))
    for x in (-6.5, 6.5):  # trestle legs
        for z in (-1, 1):
            m.beam(DARK, (x, 0, z * 3.0), (x, 2.1, z * 2.2), 0.8, 0.8)
    m.loft(IRON, [(0, 0.95, 0.95), (0.5, 0.8, 0.8), (6.4, 0.68, 0.68), (6.9, 0.9, 0.9), (8.6, 0.9, 0.9), (9.0, 0.4, 0.4),
                  (9.1, 0.02, 0.02)], sides=8, centre=(10.6, 0))  # the pump
    m.beam(IRON, (10.3, 7.6, 0), (8.0, 7.0, 0), 0.55, 0.55)  # its spout over the water
    m.beam(IRON, (10.6, 8.8, 0), (13.2, 11.0, 0), 0.35, 0.35)  # handle, raised
    m.ball(DARK, (13.3, 11.1, 0), (0.45, 0.45, 0.45), sides=6, rings=3)
    return (-9.3, 0, -3.3), (13.8, 11.6, 3.3)


def picnic_table(m):
    rng = np.random.default_rng(37)
    for k in range(4):  # top boards, small gaps between
        z = -2.7 + 1.8 * k
        m.beam(PLANK_H, (-10 + rng.uniform(-0.2, 0.2), 7.6, z), (10 + rng.uniform(-0.2, 0.2), 7.6, z), 1.65, 0.7, shade(rng),
               along_u=True)
    for z in (-6.9, 6.9):  # bench boards
        for dz in (-0.8, 0.8):
            m.beam(PLANK_H, (-10, 4.6, z + dz), (10, 4.6, z + dz), 1.5, 0.6, shade(rng), along_u=True)
    for x in (-7.0, 7.0):
        m.beam(DARK, (x, 4.0, -8.2), (x, 4.0, 8.2), 0.8, 0.8)  # bench bearer
        m.beam(DARK, (x, 7.0, -3.6), (x, 7.0, 3.6), 0.8, 0.8)  # top bearer
        for sz in (-1, 1):  # A-frame legs crossing the bearers
            m.beam(DARK, (x, 0, sz * 7.4), (x, 7.0, sz * 2.4), 0.9, 0.9, shade(rng))
    m.beam(DARK, (-7, 4.0, 0), (7, 7.0, 0), 0.6, 0.6)  # brace
    barrel(m, 3, 1, 7.95, 1.8, 0.9)  # a mug
    m.beam(DARK, (3.95, 8.4, 1), (4.5, 8.9, 1), 0.25, 0.25)
    m.ball(WHITE, (-2.5, 8.6, -0.6), (1.6, 0.75, 0.9), sides=8, rings=4, colour=(1.25, 0.85, 0.5, 1))  # a loaf
    m.loft(LINEN, [(7.95, 2.0, 2.0), (8.0, 0.02, 0.02)], sides=12, centre=(-2.5, -0.6))  # its cloth
    return (-10.2, 0, -8.2), (10.2, 9.8, 8.2)


def rot_y(a):
    return [[math.cos(a), 0, math.sin(a)], [0, 1, 0], [-math.sin(a), 0, math.cos(a)]]


def chopping_stump(m):
    rng = np.random.default_rng(3)
    cut = (1.35, 1.15, 0.85, 1)  # fresh-cut wood
    m.loft(DARK, [(0, 5.0, 4.8), (0.8, 4.6, 4.4), (2.0, 4.3, 4.2), (4.2, 4.2, 4.1), (4.5, 4.15, 4.05)], sides=14,
           cap_top=PLANKS)
    top = 4.62
    for r in (1.3, 2.6, 3.6):  # growth rings on the cut
        for i in range(16):
            t0, t1 = 2 * math.pi * i / 16, 2 * math.pi * (i + 1) / 16
            q = [(r * math.cos(t0), top, -r * math.sin(t0)), ((r + 0.16) * math.cos(t0), top, -(r + 0.16) * math.sin(t0)),
                 ((r + 0.16) * math.cos(t1), top, -(r + 0.16) * math.sin(t1)), (r * math.cos(t1), top, -r * math.sin(t1))]
            m.poly(DARK, q[::-1], [(0, 0), (1, 0), (1, 0.1), (0, 0.1)], (0.45, 0.38, 0.3, 1), normal=(0, 1, 0))
    m.loft(PLANKS, [(top - 0.06, 3.9, 3.8), (top - 0.05, 0.02, 0.02)], sides=14, colour=cut)  # the pale cut face
    for k in range(5):  # roots running into the ground
        ang = 2 * math.pi * k / 5 + rng.uniform(-0.3, 0.3)
        since = m.mark()
        m.loft(DARK, [(0, 1.3, 1.0), (1.6, 0.9, 0.7), (3.2, 0.45, 0.35), (3.6, 0.05, 0.05)], sides=7)
        m.transform(since, np.asarray(rot_y(ang)) @ np.asarray(rot_z(-math.pi / 2 - 0.3)), (3.4 * math.cos(ang), 1.45, -3.4 * math.sin(ang)))
    for k in range(7):  # chips around it
        ang, d = rng.uniform(0, 2 * math.pi), rng.uniform(6.0, 7.6)
        m.turned(PLANKS, (d * math.cos(ang), 0, -d * math.sin(ang)), (rng.uniform(0.8, 1.5), 0.25, rng.uniform(0.4, 0.8)),
                 rng.uniform(0, math.pi), cut)
    since = m.mark()
    m.loft(DARK, [(0, 0.38, 0.32), (10, 0.34, 0.3), (11, 0.42, 0.36), (11.1, 0.02, 0.02)], sides=6)  # handle
    m.box(IRON, (-0.8, -0.2, -0.3), (3.0, 1.8, 0.3))  # head, its blade toward +x
    m.transform(since, rot_z(-math.pi / 2 + 0.5), (-1.5, 5.0, 0))
    return (-4.6, 0, -4.6), (4.6, 5, 4.6)

PROPS = [
    ('bench', 24, 6, 'Bench', ['A wooden bench for', 'resting tired feet.'], bench),
    ('lamp', 25, 8, 'Lamp Post', ['An iron street lamp.', 'Lights the way home.'], lamp_post),
    ('fence', 26, 16, 'Fence', ['A rail fence along', 'one side of a plot.'], fence),
    ('barrel', 27, 4, 'Barrels', ['Barrels of water', 'and village cider.'], barrels),
    ('crate', 28, 4, 'Crates', ['Crates waiting to', 'go to market.'], crates),
    ('flower', 29, 6, 'Flower Bed', ['A raised bed of', 'bright flowers.'], flower_bed),
    ('well', 30, 2, 'Well', ['A stone well with a', 'thatched roof.'], well),
    ('sign', 31, 4, 'Signpost', ['Points travelers', 'the right way.'], signpost),
    ('hay', 32, 6, 'Haystack', ['Hay for the winter,', 'piled up high.'], haystack),
    ('cart', 33, 3, 'Hand Cart', ['A cart loaded for', 'the trip to market.'], hand_cart),
    ('scarecrow', 34, 4, 'Scarecrow', ['Keeps the crows off', 'the village fields.'], scarecrow),
    ('logs', 35, 6, 'Log Pile', ['Firewood split and', 'stacked to dry.'], log_pile),
    ('stall', 36, 3, 'Market Stall', ['A stall of fresh', 'fruit and greens.'], market_stall),
    ('trough', 37, 4, 'Water Trough', ['A trough with a', 'hand pump.'], water_trough),
    ('table', 38, 4, 'Picnic Table', ['A table for lunch', 'in the open air.'], picnic_table),
    ('stump', 39, 4, 'Chopping Stump', ['An old stump with', 'an axe left in it.'], chopping_stump),
]


# --- Matataki (e02): the fishing buildings (Fishing Overhaul reads which stand, by these names). Its own pictures:
MOSS_PLANKS = ('e02t16', (0.0, 0.0, 1.0, 1.0))  # mossy horizontal boards
BOARDS = ('e01b24', (0.0, 0.0, 1.0, 0.5))       # clean horizontal planks
FISH_SIGN = ('e01b24', (0.01, 0.51, 0.49, 0.835))  # the painted sign of a rod and a blue fish
BARK = ('e02t17', (0.0, 0.0, 1.0, 1.0))         # rough bark
POST = ('e02t01', (0.02, 0.0, 0.48, 1.0))       # a dark slatted post
MOSS_STONE = ('e02t15', (0.0, 0.0, 1.0, 1.0))   # mossy flagstones
RIVER = ('e02b14', (0.0, 0.0, 1.0, 1.0))        # the river's green water
DEEP = ('e01b20', (0.0, 0.0, 1.0, 1.0))         # dark blue-green water
TURF = ('e02b22', (0.0, 0.0, 1.0, 1.0))         # dark grass
EARTH = ('e02b06', (0.15, 0.15, 0.85, 0.85))    # brown earth
LIT = ('e02t18', (0.0, 0.0, 1.0, 1.0))          # a lit window
PAINT = ('e02b24', (0.1, 0.1, 0.9, 0.9))        # plain white: takes its colour from the vertices


def fish_shape(m, centre, length, colour, turn=0.0, bend=0.0):
    """A small fish: a body of rings and a tail fin, nose along +x before turn (about y)."""
    since = m.mark()
    L = length
    m.loft(PAINT, [(-0.5 * L, 0.02, 0.02), (-0.36 * L, 0.11 * L, 0.06 * L), (-0.05 * L, 0.17 * L, 0.09 * L),
                   (0.25 * L, 0.13 * L, 0.07 * L), (0.42 * L, 0.06 * L, 0.035 * L), (0.5 * L, 0.01, 0.01)], sides=8, colour=colour)
    m.transform(since, rot_z(-math.pi / 2), (0, 0, 0))  # its length along x
    tail = [(-0.48 * L, 0, 0), (-0.72 * L, 0.16 * L, 0), (-0.66 * L, 0, 0), (-0.72 * L, -0.16 * L, 0)]
    m.poly(PAINT, tail, [(0.5, 0.5), (0, 0), (0, 0.5), (0, 1)], colour, normal=(0, 0, 1))
    m.poly(PAINT, tail[::-1], [(0, 1), (0, 0.5), (0, 0), (0.5, 0.5)], colour, normal=(0, 0, -1))
    m.transform(since, np.asarray(rot_y(turn), float) @ np.asarray(rot_z(bend), float), centre)


def rod(m, foot, top, colour=(0.75, 0.6, 0.4, 1)):
    m.beam(PAINT, foot, top, 0.32, 0.32, colour, chamfer=0.08)


def fish_dock(m):
    rng = np.random.default_rng(31)
    length, half = 34.0, 6.0
    for x in np.arange(-length / 2 + 1, length / 2, 7.6):  # piles
        for z in (-half + 0.6, half - 0.6):
            m.cylinder(BARK, (x, z), 0, 4.6, 0.85, sides=8, cap=POST, colour=shade(rng))
    for z in (-half + 0.6, half - 0.6):  # stringers under the deck
        m.beam(POST, (-length / 2, 3.9, z), (length / 2, 3.9, z), 0.9, 0.9, shade(rng))
    n = 17
    for i in range(n):  # deck boards across, a hand's gap apart
        x0 = -length / 2 + i * length / n
        m.box(MOSS_PLANKS if i % 3 else BOARDS, (x0 + 0.1, 4.35, -half), (x0 + length / n - 0.1, 4.85, half), shade(rng, 0.8, 1.05))
    for x, z in ((length / 2 - 1.4, half - 1.4), (length / 2 - 1.4, -half + 1.4)):  # mooring bollards
        m.cylinder(BARK, (x, z), 4.85, 7.2, 0.75, sides=8, cap=POST, colour=(0.8, 0.7, 0.6, 1))
    m.loft(PAINT, [(5.6, 0.9, 0.9), (6.4, 1.05, 1.05), (7.0, 0.9, 0.9)], sides=10, centre=(length / 2 - 1.4, half - 1.4),
           colour=(0.85, 0.72, 0.5, 1))  # rope wound round one
    barrel(m, -length / 2 + 3.4, -half + 2.6, 4.85, 3.4, 1.6, (0.9, 0.85, 0.8, 1))  # a bait pail
    rod(m, (-length / 2 + 4.6, 4.85, half - 1.2), (-length / 2 + 0.6, 15.0, half + 3.0))  # a rod propped on the rail
    return (-length / 2, 0, -half), (length / 2, 4.85, half)


def bait_shop(m):
    rng = np.random.default_rng(32)
    w, d = 16.0, 9.0
    m.box(BOARDS, (-w / 2, 0, -d / 2), (w / 2, 5.4, -d / 2 + 2.2), shade(rng))  # the counter
    m.box(MOSS_PLANKS, (-w / 2 - 0.2, 5.4, -d / 2 - 0.2), (w / 2 + 0.2, 5.9, -d / 2 + 2.4), (0.8, 0.75, 0.7, 1))
    for x in (-w / 2 + 0.6, w / 2 - 0.6):
        for z in (-d / 2 + 0.6, d / 2 - 0.6):
            m.beam(POST, (x, 0, z), (x, 14.0 if z > 0 else 12.0, z), 1.0, 1.0, shade(rng), chamfer=0.25)
    for side in range(2):  # a sloping board roof, front low
        y0, y1 = 12.0 + side * 0.3, 14.0 + side * 0.3
        pts = [(-w / 2 - 1.5, y0, -d / 2 - 1.8), (w / 2 + 1.5, y0, -d / 2 - 1.8), (w / 2 + 1.5, y1, d / 2 + 1.0), (-w / 2 - 1.5, y1, d / 2 + 1.0)]
        m.poly(MOSS_PLANKS, pts if side else pts[::-1], [(0, 1), (1, 1), (1, 0), (0, 0)] if side else [(0, 0), (1, 0), (1, 1), (0, 1)],
               (0.8, 0.85, 0.75, 1))
    m.box(BOARDS, (-w / 2, 0, d / 2 - 1.0), (w / 2, 12.5, d / 2 - 0.4), shade(rng, 0.7, 0.85))  # the back wall
    z = -d / 2 - 1.9  # the sign faces the street (-z): seen from there, +x is on the left
    m.poly(FISH_SIGN, [(4.2, 14.6, z), (-4.2, 14.6, z), (-4.2, 20.0, z), (4.2, 20.0, z)], [(0, 1), (1, 1), (1, 0), (0, 0)])
    m.box(POST, (-4.4, 14.4, -d / 2 - 1.75), (4.4, 20.2, -d / 2 - 1.55), (0.7, 0.6, 0.5, 1))
    m.poly(FISH_SIGN, [(-4.2, 14.6, z + 0.55), (4.2, 14.6, z + 0.55), (4.2, 20.0, z + 0.55), (-4.2, 20.0, z + 0.55)],
           [(0, 1), (1, 1), (1, 0), (0, 0)])  # and from behind
    for x in (-3.0, 3.0):
        m.beam(POST, (x, 11.9, -d / 2 - 1.6), (x, 14.6, -d / 2 - 1.6), 0.3, 0.3)
    for x, h in ((-5.0, 3.2), (-1.4, 3.6), (2.6, 3.0)):  # bait tubs on the counter, worms and minnows
        barrel(m, x, -d / 2 + 1.1, 5.9, h, 1.3, shade(rng, 0.85, 1.0))
        m.poly(EARTH if x < 0 else DEEP, [(x + 1.2 * math.cos(a), 5.9 + h - 0.3, -d / 2 + 1.1 - 1.2 * math.sin(a))
                                          for a in np.linspace(0, 2 * math.pi, 10, endpoint=False)],
               [(0.5 + 0.5 * math.cos(a), 0.5 - 0.5 * math.sin(a)) for a in np.linspace(0, 2 * math.pi, 10, endpoint=False)], normal=(0, 1, 0))
    for i, x in enumerate((-5.5, -3.5, -1.5, 0.5, 2.5)):  # rods for sale against the back wall
        rod(m, (x, 0.2, d / 2 - 1.6), (x + 0.8, 11.6, d / 2 - 1.3), (0.7 + 0.06 * i, 0.55, 0.38, 1))
    for k, x in enumerate((-6.5, 5.6)):  # a fish hung up for show at each side
        fish_shape(m, (x, 10.0, -d / 2 - 1.0), 3.0, (0.9, 0.75 - 0.2 * k, 0.45 + 0.3 * k, 1), bend=math.pi / 2)
        m.beam(PAINT, (x, 11.7, -d / 2 - 1.0), (x, 12.0, -d / 2 - 1.0), 0.1, 0.1, (0.85, 0.7, 0.5, 1))
    return (-w / 2, 0, -d / 2), (w / 2, 14.0, d / 2)


def worm_garden(m):
    rng = np.random.default_rng(33)
    w, d = 15.0, 9.0
    m.box(EARTH, (-w / 2 + 0.6, 0, -d / 2 + 0.6), (w / 2 - 0.6, 1.4, d / 2 - 0.6), (0.75, 0.62, 0.5, 1))
    for (x0, z0), (x1, z1) in (((-w / 2, -d / 2), (w / 2, -d / 2 + 0.8)), ((-w / 2, d / 2 - 0.8), (w / 2, d / 2)),
                               ((-w / 2, -d / 2), (-w / 2 + 0.8, d / 2)), ((w / 2 - 0.8, -d / 2), (w / 2, d / 2))):
        m.box(MOSS_PLANKS, (x0, 0, z0), (x1, 2.0, z1), shade(rng, 0.8, 1.0))  # the board frame
    for _ in range(9):  # worms on the turned earth
        x, z = rng.uniform(-w / 2 + 2, w / 2 - 2), rng.uniform(-d / 2 + 2, d / 2 - 2)
        a = rng.uniform(0, 2 * math.pi)
        pts = [np.array([x + k * 0.5 * math.cos(a + 0.5 * math.sin(k)), 1.55, z - k * 0.5 * math.sin(a + 0.5 * math.sin(k))]) for k in range(5)]
        for q0, q1 in zip(pts, pts[1:]):
            m.beam(PAINT, q0, q1, 0.32, 0.26, (0.9, 0.5, 0.5, 1), chamfer=0.1)
    for x in (-4.0, 1.5):  # leaf mould heaped on it
        m.ball(TURF, (x, 1.2, 1.5), (2.0, 0.9, 1.6), colour=(0.75, 0.7, 0.45, 1))
    m.cylinder(BARK, (w / 2 + 2.4, -1.0), 0, 3.2, 1.3, sides=10, cap=EARTH, colour=(0.85, 0.8, 0.7, 1))  # a pail of them
    m.beam(POST, (-w / 2 - 1.0, 0, d / 2 - 1.0), (-w / 2 + 2.0, 7.4, d / 2 - 2.6), 0.4, 0.4, (0.75, 0.65, 0.5, 1))  # a spade
    m.box(PAINT, (-w / 2 + 1.5, 0.0, d / 2 - 3.3), (-w / 2 + 2.8, 2.0, d / 2 - 1.9), (0.55, 0.55, 0.58, 1))
    return (-w / 2, 0, -d / 2), (w / 2 + 3.7, 3.2, d / 2)


def tackle_shed(m):
    rng = np.random.default_rng(34)
    w, d, h = 14.0, 11.0, 11.0
    m.box(MOSS_PLANKS, (-w / 2, 0, -d / 2), (w / 2, h, d / 2), (0.85, 0.82, 0.75, 1), tile=(7.0, 5.5))
    for side in (1, -1):  # a steep board roof along x
        pts = [(-w / 2 - 1.2, h - 0.4, side * (d / 2 + 1.4)), (w / 2 + 1.2, h - 0.4, side * (d / 2 + 1.4)), (w / 2 + 1.2, h + 6.0, 0),
               (-w / 2 - 1.2, h + 6.0, 0)]
        if side < 0:
            pts = [pts[1], pts[0], pts[3], pts[2]]
        m.poly(BARK, pts, [(0, 1), (1, 1), (1, 0), (0, 0)], (0.7, 0.75, 0.7, 1))
        m.poly(BARK, [(x, y - 0.1, z) for x, y, z in pts[::-1]], [(0, 0), (1, 0), (1, 1), (0, 1)], (0.5, 0.5, 0.5, 1))
    for x in (-w / 2, w / 2):
        tri = [(x, h, -d / 2), (x, h, d / 2), (x, h + 6.0, 0)]
        m.poly(BOARDS, tri if x > 0 else tri[::-1], [(0, 1), (1, 1), (0.5, 0)], (0.8, 0.75, 0.7, 1))
    m.box(POST, (-2.6, 0, -d / 2 - 0.3), (2.6, 8.6, -d / 2 + 0.1), (0.6, 0.55, 0.5, 1))  # the door
    m.poly(LIT, [(w / 2 + 0.05, 5.0, 2.8), (w / 2 + 0.05, 5.0, -0.8), (w / 2 + 0.05, 8.2, -0.8), (w / 2 + 0.05, 8.2, 2.8)][::-1],
           [(1, 1), (0, 1), (0, 0), (1, 0)][::-1])  # a lit window at the side
    for i, z in enumerate((-3.6, -2.2, -0.8, 0.6, 2.0)):  # rods leaning on the other side
        rod(m, (-w / 2 - 2.4, 0, z), (-w / 2 - 0.2, 13.5 - i * 0.6, z + 0.6), (0.65 + 0.07 * i, 0.55, 0.38, 1))
    m.box(BOARDS, (w / 2 - 4.0, 0, -d / 2 - 4.0), (w / 2, 3.6, -d / 2 - 0.6), shade(rng))  # a tackle chest by the door
    m.box(POST, (w / 2 - 4.2, 3.6, -d / 2 - 4.2), (w / 2 + 0.2, 4.3, -d / 2 - 0.4), (0.7, 0.6, 0.5, 1))
    return (-w / 2 - 2.6, 0, -d / 2 - 4.2), (w / 2, h + 6.0, d / 2)


def fish_pond(m):
    rng = np.random.default_rng(35)
    r = 13.0
    for i in range(22):  # a ring of mossy stones
        a = 2 * math.pi * (i + rng.uniform(-0.15, 0.15)) / 22
        stone_ = (r * math.cos(a), 0.0, -r * math.sin(a))
        m.ball(MOSS_STONE, (stone_[0], 0.5, stone_[2]), (rng.uniform(1.6, 2.2), rng.uniform(1.0, 1.5), rng.uniform(1.4, 1.9)),
               sides=7, rings=4, colour=shade(rng, 0.75, 1.0))
    ring = [(r * math.cos(2 * math.pi * i / 24), 0.55, -r * math.sin(2 * math.pi * i / 24)) for i in range(24)]
    m.poly(DEEP, ring, [(0.5 + 0.5 * math.cos(2 * math.pi * i / 24), 0.5 - 0.5 * math.sin(2 * math.pi * i / 24)) for i in range(24)],
           (0.75, 0.9, 0.95, 1), normal=(0, 1, 0))
    for x, z, c, t in ((-4.0, 2.0, (1.0, 0.55, 0.15, 1), 0.4), (3.0, -3.5, (1.0, 0.95, 0.9, 1), 2.6), (5.5, 4.0, (1.0, 0.4, 0.2, 1), 4.2),
                       (-6.0, -5.0, (0.95, 0.85, 0.4, 1), 5.3)):  # koi just under the surface
        fish_shape(m, (x, 0.8, z), 3.6, c, turn=t)
    for x, z, s in ((6.0, -7.0, 2.0), (-8.0, 4.5, 1.6), (0.5, 8.0, 1.8)):  # lily pads
        pad = [(x + s * math.cos(a), 0.62, z - s * math.sin(a)) for a in np.linspace(0.35, 2 * math.pi, 12)] + [(x, 0.62, z)]
        m.poly(PAINT, pad, [(0.5, 0.5)] * len(pad), (0.35, 0.7, 0.3, 1), normal=(0, 1, 0))
    m.ball(PAINT, (6.6, 0.9, -7.2), (0.6, 0.45, 0.6), sides=6, rings=3, colour=(1.0, 0.75, 0.85, 1))  # a flower on one
    return (-r - 2, 0, -r - 2), (r + 2, 2.0, r + 2)


def aquarium(m):
    rng = np.random.default_rng(36)
    POST = ('e03t06', (0.02, 0.0, 0.23, 0.48))   # Queens: brown grained wood
    BOARDS = ('e03b08', (0.0, 0.0, 0.48, 0.48))  # dark planks
    EARTH = ('e03b03', (0.1, 0.1, 0.9, 0.9))     # sand
    DEEP = RIVER = ('e01b20', (0.0, 0.0, 1.0, 1.0))  # dark water (Queens has e01b20)
    PAINT = ('e03t22', (0.05, 0.05, 0.45, 0.95))  # plain white
    w, d = 16.0, 7.0
    for x in (-w / 2 + 0.6, w / 2 - 0.6):  # the stand
        for z in (-d / 2 + 0.6, d / 2 - 0.6):
            m.beam(POST, (x, 0, z), (x, 6.0, z), 1.0, 1.0, shade(rng), chamfer=0.25)
    m.box(BOARDS, (-w / 2 - 0.4, 6.0, -d / 2 - 0.4), (w / 2 + 0.4, 7.0, d / 2 + 0.4), shade(rng))
    y0, y1 = 7.0, 15.5  # the tank: a wooden frame, its bed, and water down its middle (Fishing Overhaul's
    # FishingWorldDraw swims the player's own kept fish before and behind it, z +-1.6)
    m.box(EARTH, (-w / 2 + 0.2, y0, -d / 2 + 0.2), (w / 2 - 0.2, y0 + 0.4, d / 2 - 0.2), (0.8, 0.75, 0.65, 1))
    m.box(DEEP, (-w / 2 + 0.3, y0 + 0.4, -0.15), (w / 2 - 0.3, y1 - 0.3, 0.15), (0.75, 0.95, 1.05, 1), top=RIVER)
    for x in (-w / 2, w / 2 - 0.6):
        for z in (-d / 2, d / 2 - 0.6):
            m.box(POST, (x, y0, z), (x + 0.6, y1 + 0.4, z + 0.6), (0.7, 0.6, 0.5, 1))
    for y in (y0, y1):
        for z in (-d / 2, d / 2 - 0.6):
            m.box(POST, (-w / 2, y, z), (w / 2, y + 0.4, z + 0.6), (0.7, 0.6, 0.5, 1))
    for x in (-6.0, -5.2, 5.6):  # weed on the water's two faces
        for z in (-0.2, 0.2):
            m.blade(PAINT, (x, y0 + 0.4, z), (x + 0.4, y0 + 4.9, z), 0.7, (0.3, 0.65, 0.3, 1))
    return (-w / 2 - 0.4, 0, -d / 2 - 0.4), (w / 2 + 0.4, y1 + 0.4, d / 2 + 0.4)


def rowboat(m):
    rng = np.random.default_rng(37)
    since = m.mark()  # a hull: rings along its length, pointed at both ends, open at the top
    m.loft(MOSS_PLANKS, [(-11.0, 0.05, 0.05), (-9.0, 2.6, 2.2), (-5.0, 4.2, 3.2), (0.0, 4.8, 3.5), (5.0, 4.4, 3.3), (9.0, 2.8, 2.4),
                         (11.5, 0.05, 0.05)], sides=14, colour=(0.85, 0.8, 0.72, 1), double=True)
    m.transform(since, rot_z(-math.pi / 2), (0, 3.6, 0))
    part = m.parts[MOSS_PLANKS[0]]  # its top half cut away: an open boat
    cut = set()
    for i in range(since.get(MOSS_PLANKS[0], 0), len(part['P'])):
        if part['P'][i][1] > 3.6 + 1e-6:
            part['P'][i] = np.array([part['P'][i][0], 3.6, part['P'][i][2]])
            cut.add(i)
    part['T'] = [t for t in part['T'] if not all(i in cut for i in t)]
    for x in (-3.0, 3.5):  # thwarts to sit on
        m.box(BOARDS, (x - 0.9, 2.6, -3.2), (x + 0.9, 3.2, 3.2), shade(rng))
    for z, a in ((-1.0, 0.25), (1.2, -0.2)):  # two oars laid in it
        m.beam(POST, (-7.0, 3.4, z), (8.0, 3.7, z + a * 4), 0.35, 0.35, (0.8, 0.7, 0.55, 1))
        m.box(BOARDS, (5.8, 3.4, z + a * 3.2 - 0.7), (8.6, 3.6, z + a * 3.2 + 0.7), (0.8, 0.7, 0.55, 1))
    m.loft(PAINT, [(0.0, 0.7, 0.7), (0.5, 0.85, 0.85), (1.0, 0.7, 0.7)], sides=8, centre=(-9.4, 1.0),
           colour=(0.85, 0.72, 0.5, 1))  # a coil of rope at the bow
    return (-11.5, 0, -3.8), (11.5, 3.8, 3.8)


def drying_rack(m):
    rng = np.random.default_rng(38)
    w = 16.0
    for x in (-w / 2, w / 2):  # two A-frames and a pole across
        for z in (-2.6, 2.6):
            m.beam(BARK, (x, 0, z), (x, 11.0, 0), 0.8, 0.8, shade(rng), chamfer=0.2)
    m.beam(BARK, (-w / 2 - 0.8, 10.6, 0), (w / 2 + 0.8, 10.6, 0), 0.7, 0.7, shade(rng))
    m.beam(BARK, (-w / 2, 5.0, 0), (w / 2, 5.0, 0), 0.5, 0.5, shade(rng))
    colours = [(0.75, 0.7, 0.6, 1), (0.85, 0.65, 0.45, 1), (0.7, 0.72, 0.75, 1), (0.9, 0.7, 0.5, 1)]
    for i, x in enumerate(np.linspace(-w / 2 + 1.8, w / 2 - 1.8, 7)):  # fish hung by their tails to dry
        y = 10.2 - 0.25 * (i % 2)
        m.beam(PAINT, (x, 10.3, 0), (x, y - 1.0, 0), 0.08, 0.08, (0.85, 0.7, 0.5, 1))
        fish_shape(m, (x, y - 2.8, 0), 3.4 - 0.4 * (i % 3), colours[i % 4], turn=math.pi / 2 * (i % 2), bend=-math.pi / 2)
    for i, x in enumerate(np.linspace(-w / 2 + 2.6, w / 2 - 2.6, 5)):  # smaller ones on the lower bar
        fish_shape(m, (x, 3.0, 0), 2.4, colours[(i + 1) % 4], turn=math.pi / 2, bend=-math.pi / 2)
    barrel(m, w / 2 + 2.6, 2.0, 0, 4.4, 1.9, (0.9, 0.85, 0.8, 1))  # a salt barrel
    m.poly(PAINT, [(w / 2 + 2.6 + 1.8 * math.cos(a), 4.15, 2.0 - 1.8 * math.sin(a)) for a in np.linspace(0, 2 * math.pi, 10, endpoint=False)],
           [(0.5, 0.5)] * 10, (1.05, 1.05, 1.0, 1), normal=(0, 1, 0))
    return (-w / 2 - 1, 0, -2.9), (w / 2 + 4.5, 11.0, 2.9)


PROPS_MATATAKI = [
    ('fishdock', 24, 2, 'Fishing Dock', ['A plank pier for', 'anglers. One more', 'fish bites nearby.'], fish_dock),
    ('baitbarrel', 25, 1, 'Bait Shop', ['Worms and minnows.', 'Spare bait after', 'a catch, now and then.'], bait_shop),
    ('wormbed', 26, 2, 'Worm Garden', ['Rich earth full of', 'worms for bait.'], worm_garden),
    ('fishshed', 27, 1, 'Tackle Shed', ['Rods and tackle.', 'Tackle costs a fifth', 'less to buy.'], tackle_shed),
    ('fishpond', 28, 2, 'Fish Pond', ['Koi in a stone ring.', 'Aquarium fish rest', 'better there.'], fish_pond),
    ('rowboat', 30, 3, 'Rowboat', ['A little boat drawn', 'up on the bank.'], rowboat),
    ('fishrack', 31, 2, 'Drying Rack', ['Fish hung to dry.', 'Fish sell for a', 'quarter more Gilda.'], drying_rack),
]

# --- Queens (e03): the Aquarium (Fishing Overhaul swims the player's own kept fish in it). Queens loads neither
# Matataki's pictures nor most of Norune's, so its tank is made of Queens' own (and the e01 water Queens keeps).
QUEENS_PICTURES = {
    'MOSS_PLANKS': ('e03t06', (0.26, 0.01, 0.49, 0.48)),  # blue painted boards
    'BOARDS': ('e03b08', (0.0, 0.0, 0.48, 0.48)),         # dark planks
    'FISH_SIGN': ('e03b08', (0.0, 0.0, 0.48, 0.48)),      # a bare board: its fish is a model (queens_bait_shop)
    'BARK': ('e03t06', (0.26, 0.01, 0.49, 0.48)),
    'POST': ('e03t06', (0.02, 0.0, 0.23, 0.48)),          # brown grained wood
    'EARTH': ('e03t06', (0.56, 0.31, 0.84, 0.61)),        # a tub of crabs
    'DEEP': ('e03t06', (0.56, 0.67, 0.84, 0.97)),         # a tub of small fish
    'LIT': ('e03t02', (0.69, 0.64, 0.98, 0.80)),          # a lit window
    'PAINT': ('e03t22', (0.05, 0.05, 0.45, 0.95)),        # plain white
}


def in_queens(build):
    """One of Matataki's buildings in Queens' own pictures."""
    def built(m):
        own = {k: globals()[k] for k in QUEENS_PICTURES}
        globals().update(QUEENS_PICTURES)
        try:
            return build(m)
        finally:
            globals().update(own)
    return built


def queens_bait_shop(m):
    size = bait_shop(m)
    for z in (-6.8, -5.5):  # the sign's blue fish, seen from the street and from behind
        fish_shape(m, (0.6, 17.3, z), 5.6, (0.35, 0.6, 0.95, 1))
    return size


PROPS_QUEENS = [
    ('aquarium', 24, 2, 'Aquarium', ['A glass tank to show', 'off your catches:', 'your best swim here.'], aquarium),
    ('baitbarrel', 25, 1, 'Bait Shop', ['Fresh from the sea.', 'Spare bait after', 'a catch, now and then.'], in_queens(queens_bait_shop)),
    ('fishshed', 26, 1, 'Tackle Shed', ['The anglers\' shop.', 'Tackle costs a fifth', 'less to buy.'], in_queens(tackle_shed)),
]

TOWNS = {'e01': (0, PROPS), 'e02': (1, PROPS_MATATAKI), 'e03': (2, PROPS_QUEENS)}


# --- files

def put(path, data):
    """A new file in place of the old (the deployed folders hard-link the mod's files: never write one in place)."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + '.new'
    with open(tmp, 'wb') as f:
        f.write(data)
    os.replace(tmp, path)


def pts_records(scene):
    """name -> (offset, end) of every record in a scene.scn's pts directory."""
    count = struct.unpack_from('<i', scene, 4)[0]
    entries = []
    for i in range(count):
        name = scene[16 + i * 48:32 + i * 48].split(b'\0')[0].decode()
        entries.append((name, struct.unpack_from('<i', scene, 32 + i * 48)[0]))
    out = {}
    for i, (name, off) in enumerate(entries):
        out[name] = (off, entries[i + 1][1] if i + 1 < len(entries) else len(scene))
    return out


def field(record, at):
    return struct.unpack_from('<i', record, at)[0]


def make_record(scene, records):
    """The tree's header and definition, the road's model, room for the windmill's collision box (zeros)."""
    tree = scene[records[TREE][0]:records[TREE][1]]
    road = scene[records[ROAD][0]:records[ROAD][1]]
    mill = scene[records[WINDMILL][0]:records[WINDMILL][1]]
    info, lod0 = field(tree, 0x04), field(tree, 0x48)
    road_model = road[field(road, 0x48):field(road, 0x48) + field(road, 0x58)]
    box_size = field(mill, 0x7C)
    head = bytearray(tree[:lod0])
    model_at = lod0
    box_at = model_at + len(road_model)
    end = box_at + box_size
    for k in range(4):  # lods: only the first
        struct.pack_into('<i', head, 0x48 + 4 * k, model_at if k == 0 else box_at)
        struct.pack_into('<i', head, 0x58 + 4 * k, len(road_model) if k == 0 else 0)
    struct.pack_into('<ii', head, 0x78, box_at, box_size)  # collision
    for at in (0x90, 0xA8, 0xC0, 0xD8):  # shadow, shade, camera, extra: none
        struct.pack_into('<ii', head, at, end, 0)
    assert info == HEADER and box_at % 16 == 0
    return bytes(head) + road_model + bytes(box_size), model_at, box_at, road_model, box_size


def bundle(data, source_off, new_stem, edit=None):
    """Copies the published bundle of scene.scn's source at source_off as new_stem.{gltf,gltf.bin,game.json}."""
    old = os.path.join(data, 'gedit', SOURCE, f'scene.scn.offset_{source_off}')
    doc = json.load(open(old + '.gltf'))
    blob = bytearray(open(old + '.gltf.bin', 'rb').read())
    if edit:
        edit(doc, blob)
    doc['buffers'][0]['uri'] = os.path.basename(new_stem) + '.gltf.bin'
    put(new_stem + '.gltf', json.dumps(doc, separators=(',', ':')).encode())
    put(new_stem + '.gltf.bin', bytes(blob))
    put(new_stem + '.game.json', open(old + '.game.json', 'rb').read())


def fit_box(lo, hi):
    """Moves cube1's points from the windmill's box to lo..hi."""
    def edit(doc, blob):
        acc = doc['accessors'][doc['meshes'][0]['primitives'][0]['attributes']['POSITION']]
        view = doc['bufferViews'][acc['bufferView']]
        at = view.get('byteOffset', 0) + acc.get('byteOffset', 0)
        P = np.frombuffer(bytes(blob[at:at + acc['count'] * 12]), np.float32).reshape(-1, 3).astype(float)
        src_lo, src_hi = np.array(COLLISION_BOX[:3]), np.array(COLLISION_BOX[3:])
        t = (P - src_lo) / (src_hi - src_lo)
        Q = (np.array(lo) + t * (np.array(hi) - np.array(lo))).astype(np.float32)
        blob[at:at + Q.nbytes] = Q.tobytes()
        acc['min'], acc['max'] = Q.min(0).tolist(), Q.max(0).tolist()
    return edit


def write_mesh(m, node, path):
    blob = bytearray()
    accessors, views, prims, materials = [], [], [], []

    def add(arr, comp, typ, target, minmax=False):
        while len(blob) % 4:
            blob.append(0)
        views.append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': arr.nbytes, 'target': target})
        blob.extend(arr.tobytes())
        acc = {'bufferView': len(views) - 1, 'componentType': comp, 'count': len(arr), 'type': typ}
        if minmax:
            acc['min'], acc['max'] = arr.min(0).tolist(), arr.max(0).tolist()
        accessors.append(acc)
        return len(accessors) - 1

    for name, p in m.parts.items():
        materials.append({'name': name, 'pbrMetallicRoughness': {'baseColorFactor': [1, 1, 1, 1], 'metallicFactor': 0}})
        prims.append({'attributes': {'POSITION': add(np.asarray(p['P'], np.float32), 5126, 'VEC3', 34962, True),
                                     'NORMAL': add(np.asarray(p['N'], np.float32), 5126, 'VEC3', 34962),
                                     'TEXCOORD_0': add(np.asarray(p['UV'], np.float32), 5126, 'VEC2', 34962),
                                     'COLOR_0': add(np.asarray(p['C'], np.float32), 5126, 'VEC4', 34962)},
                      'indices': add(np.asarray(p['T'], np.uint32).reshape(-1), 5125, 'SCALAR', 34963),
                      'material': len(materials) - 1})
    doc = {'asset': {'version': '2.0', 'generator': 'Georama Plus make_props.py'},
           'scene': 0, 'scenes': [{'nodes': [0]}], 'nodes': [{'name': node, 'mesh': 0}],
           'meshes': [{'name': node, 'primitives': prims}], 'materials': materials,
           'accessors': accessors, 'bufferViews': views,
           'buffers': [{'uri': os.path.basename(path) + '.bin', 'byteLength': len(blob)}]}
    put(path + '.bin', bytes(blob))
    put(path, json.dumps(doc, indent=1).encode())


# --- the menu picture: the mesh drawn from the front and above, textured, on a clear background

def textures(data):
    """Texture name -> RGB float array (the published PNGs)."""
    from PIL import Image
    out = {}
    for town in TOWNS:
        folder = os.path.join(data, 'textures', 'gedit', town)
        for f in os.listdir(folder):
            if f.endswith('.json'):
                for e in json.load(open(os.path.join(folder, f)))['entries']:
                    png = os.path.join(folder, e['pictures'][0]['levels'][0])
                    if os.path.exists(png):
                        out.setdefault(e['name'], png)
    cache = {}

    def get(name):
        if name not in cache:
            cache[name] = np.asarray(Image.open(out[name]).convert('RGB').resize((256, 256)), float) / 255
        return cache[name]
    return get


def picture(m, texture, size=84, ss=4):
    from PIL import Image
    N = size * ss
    yaw, pitch = math.radians(-35), math.radians(28)
    R_yaw = np.array([[math.cos(yaw), 0, math.sin(yaw)], [0, 1, 0], [-math.sin(yaw), 0, math.cos(yaw)]])
    R_pitch = np.array([[1, 0, 0], [0, math.cos(pitch), -math.sin(pitch)], [0, math.sin(pitch), math.cos(pitch)]])
    R = R_pitch @ R_yaw
    tris = []
    for name, p in m.parts.items():
        P = np.asarray(p['P']) @ R.T
        for a, b, c in p['T']:
            tris.append((name, P[[a, b, c]], np.asarray(p['UV'])[[a, b, c]], np.asarray(p['C'])[[a, b, c]],
                         np.asarray(p['N'])[[a, b, c]]))
    allP = np.concatenate([t[1] for t in tris])
    lo, hi = allP.min(0), allP.max(0)
    scale = 0.86 * N / max(hi[0] - lo[0], hi[1] - lo[1])
    centre = (lo + hi) / 2
    img = np.zeros((N, N, 3))
    alpha = np.zeros((N, N))
    depth = np.full((N, N), np.inf)
    light = R @ (np.array([0.4, 0.8, 0.45]) / np.linalg.norm([0.4, 0.8, 0.45]))
    for name, P, UV, C, NN in tris:
        X = (P[:, 0] - centre[0]) * scale + N / 2
        Y = N / 2 - (P[:, 1] - centre[1]) * scale
        Z = -P[:, 2]
        x0, x1 = int(max(0, np.floor(X.min()))), int(min(N - 1, np.ceil(X.max())))
        y0, y1 = int(max(0, np.floor(Y.min()))), int(min(N - 1, np.ceil(Y.max())))
        if x1 < x0 or y1 < y0:
            continue
        den = (Y[1] - Y[2]) * (X[0] - X[2]) + (X[2] - X[1]) * (Y[0] - Y[2])
        if abs(den) < 1e-9:
            continue
        gx, gy = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
        w0 = ((Y[1] - Y[2]) * (gx - X[2]) + (X[2] - X[1]) * (gy - Y[2])) / den
        w1 = ((Y[2] - Y[0]) * (gx - X[2]) + (X[0] - X[2]) * (gy - Y[2])) / den
        w2 = 1 - w0 - w1
        inside = (w0 >= 0) & (w1 >= 0) & (w2 >= 0)
        if not inside.any():
            continue
        z = w0 * Z[0] + w1 * Z[1] + w2 * Z[2]
        region = depth[y0:y1 + 1, x0:x1 + 1]
        nearer = inside & (z < region)
        if not nearer.any():
            continue
        u = (w0 * UV[0, 0] + w1 * UV[1, 0] + w2 * UV[2, 0]) % 1.0
        v = (w0 * UV[0, 1] + w1 * UV[1, 1] + w2 * UV[2, 1]) % 1.0
        tex = texture(name)
        col = tex[(v * 255).astype(int).clip(0, 255), (u * 255).astype(int).clip(0, 255)]
        tint = (w0[..., None] * C[0, :3] + w1[..., None] * C[1, :3] + w2[..., None] * C[2, :3])
        n = w0[..., None] * NN[0] + w1[..., None] * NN[1] + w2[..., None] * NN[2]
        n = n @ R.T
        n /= np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-9)
        shade = 0.55 + 0.6 * np.abs(n @ light)
        rgb = np.clip(col * tint * shade[..., None], 0, 1)
        sub = img[y0:y1 + 1, x0:x1 + 1]
        sub[nearer] = rgb[nearer]
        region[nearer] = z[nearer]
        alpha[y0:y1 + 1, x0:x1 + 1][nearer] = 1
    rgba = np.dstack([img, alpha]) * 255
    big = Image.fromarray(rgba.astype(np.uint8), 'RGBA')
    small = big.resize((size, size), Image.LANCZOS)
    # a dark rim, as the game's pictures have
    a = np.asarray(small)[..., 3].astype(float)
    grown = a.copy()
    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        grown = np.maximum(grown, np.roll(np.roll(a, dx, 1), dy, 0))
    rim = Image.fromarray(np.dstack([np.full_like(a, 30), np.full_like(a, 22), np.full_like(a, 14), grown]).astype(np.uint8), 'RGBA')
    rim.alpha_composite(small)
    return rim


def png_bytes(image):
    import io
    out = io.BytesIO()
    image.save(out, 'PNG', optimize=True)
    return out.getvalue()


def main(data, mod=MOD):
    models, lang = {}, {}
    for town, (number, props) in TOWNS.items():
        write_town(data, mod, town, number, props, models, lang)
    put(os.path.join(mod, 'data', 'georama_plus.models.json'), json.dumps(models, indent=1, sort_keys=True).encode())
    for f in ('en_us.json', 'en_gb.json'):
        put(os.path.join(mod, 'lang', f), json.dumps(lang, indent=4, ensure_ascii=False).encode('utf-8'))


def write_town(data, mod, town, number, props, models, lang):
    """One town's props: its records, models, pictures and lists (models and lang: shared, filled in here)."""
    global TOWN, TOWN_NO
    TOWN, TOWN_NO = town, number
    scene = open(os.path.join(data, 'gedit', SOURCE, 'scene.scn'), 'rb').read()
    records = pts_records(scene)
    index = json.load(open(os.path.join(data, 'models.json')))
    road_src = records[ROAD][0] + field(scene[records[ROAD][0]:], 0x48)
    box_src = records[WINDMILL][0] + field(scene[records[WINDMILL][0]:], 0x78)
    road_node = json.load(open(os.path.join(data, 'gedit', SOURCE, f'scene.scn.offset_{road_src}.gltf')))['nodes'][0]['name']
    texture = textures(data)
    out_data = os.path.join(mod, 'data')
    folder = os.path.join(out_data, 'gedit', TOWN)
    cfg, parts = [], []
    for i, (key, plot, count, title, lines, build) in enumerate(props):
        name = f'{TOWN}p_{key}'
        assert len(name) <= 15
        m = Mesh()
        lo, hi = build(m)
        settle(m)
        ground_shade(m)
        record, model_at, box_at, road_model, box_size = make_record(scene, records)
        rel = f'gedit/{TOWN}/{name}.pts'
        put(os.path.join(out_data, *rel.split('/')), record)
        entry_model = dict(index[f'gedit/{SOURCE}/scene.scn#offset:{road_src}'])
        entry_box = dict(index[f'gedit/{SOURCE}/scene.scn#offset:{box_src}'])
        entry_model['bundle'] = f'{rel}.offset_{model_at}.gltf'
        entry_box['bundle'] = f'{rel}.offset_{box_at}.gltf'
        assert entry_model['crc32'] == zlib.crc32(road_model) and entry_box['size'] == box_size
        models[f'{rel}#offset:{model_at}'] = entry_model
        models[f'{rel}#offset:{box_at}'] = entry_box
        bundle(data, road_src, os.path.join(folder, f'{name}.pts.offset_{model_at}'))
        bundle(data, box_src, os.path.join(folder, f'{name}.pts.offset_{box_at}'), fit_box(lo, hi))
        write_mesh(m, road_node, os.path.join(folder, f'{name}.pts.offset_{model_at}.mod.gltf'))
        image = f'textures/georama_plus/{name}.png'
        put(os.path.join(out_data, *image.split('/')), png_bytes(picture(m, texture)))
        cfg.append(f'\tBLD_PARTS\t{plot}, "{name}.pts",\r\n\t\t\t0,\t1.0\t//{title}')
        parts.append({'plot': plot, 'max': count, 'picture': 0, 'name': FIRST_NAME + i, 'image': image})
        first = 1000 + TOWN_NO * 200 + FIRST_NAME + i
        lang[f'meswin.system.{first}'] = title
        lang[f'meswin.system.{first + DESCRIPTION_GAP}'] = '"' + title + '"\n' + '\n'.join(lines)
        tris = sum(len(p['T']) for p in m.parts.values())
        print(f'{name}: plot {plot}, {count} to place, {tris} triangles, collision {lo} .. {hi}')
    put(os.path.join(folder, 'mapinfo_plus.cfg'),
        ('// Georama Plus props (tools/make_props.py): parts 24 and up, read after mapinfo.cfg\r\n'
         + '\r\n'.join(cfg) + '\r\n').encode('ascii'))
    put(os.path.join(folder, 'georama_plus.json'), json.dumps({'parts': parts}, indent=1).encode())


def settle(m):
    """Nothing below the ground: the tilted ends of splayed legs are cut off at it."""
    for p in m.parts.values():
        for i, q in enumerate(p['P']):
            if q[1] < 0:
                p['P'][i] = np.array([q[0], 0.0, q[2]])


def ground_shade(m):
    """Darkens what is near the ground, as the town's own models are (they're shaded in their vertex colours)."""
    for p in m.parts.values():
        for i, (q, c) in enumerate(zip(p['P'], p['C'])):
            f = 0.62 + 0.38 * min(1.0, max(0.0, q[1]) / 5.0)
            p['C'][i] = (c[0] * f, c[1] * f, c[2] * f, c[3])


def check():
    for town, (number, props) in TOWNS.items():
        check_town(props)
    print('ok')


def check_town(PROPS):
    for key, plot, count, title, lines, build in PROPS:
        m = Mesh()
        lo, hi = build(m)
        settle(m)
        a, b = m.bounds()
        assert all(-50.01 <= x <= 50.01 for x in (*a[[0, 2]], *b[[0, 2]])), (key, a, b)  # inside its plot
        assert a[1] >= -0.01 and np.all(np.array(lo) < np.array(hi)), key
        for p in m.parts.values():
            n = len(p['P'])
            assert all(0 <= i < n for t in p['T'] for i in t) and len(p['N']) == len(p['UV']) == len(p['C']) == n
            assert np.allclose(np.linalg.norm(np.asarray(p['N']), axis=1), 1, atol=1e-6), key
            uv = np.asarray(p['UV'])
            assert uv.min() >= -1e-6 and uv.max() <= 1 + 1e-6, (key, uv.min(), uv.max())  # the game clamps uvs
        assert len(title) <= 16 and all(len(line) <= 22 for line in lines), key
        assert FIRST_NAME + PROPS.index((key, plot, count, title, lines, build)) <= 135
    assert len({p[1] for p in PROPS}) == len(PROPS) and all(24 <= p[1] < 40 for p in PROPS)


if __name__ == '__main__':
    if sys.argv[1:] == ['--check']:
        check()
    else:
        main(sys.argv[1] if len(sys.argv) > 1 else DATA_DEFAULT, *sys.argv[2:3])
