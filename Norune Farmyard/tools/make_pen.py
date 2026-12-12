"""The chicken pen on the Mayor's hill in Norune, left of his airship (as you walk up from the gate): a picket
fence with a gate, a small hen house on legs with a ramp, a tall corner post the rooster crows from, and a trough.
Everything is drawn with the hill's own pictures (the gate deck's dark planks e01t24, the airship's yellow planks
e01t18), so it sits there like the rest of the town.

Writes the mod's data/gedit/e01/scene.scn.offset_3437888.mod.gltf (+ .bin), whose new nodes the game draws as
objects added to the gate deck's scene (fixed part 6, at 0 0 600) by data/gedit/e01/scene.scn.add.json (copies
of the rail fence nuki__A7F with these meshes). The birds are drawn by farmyard.cpp at the spots in pen.json,
which this writes too (the ground under the pen, the post top, the coop door).

usage: python make_pen.py [mod folder]      (self-check: python make_pen.py --check)
"""
import json
import math
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
MOD = os.path.dirname(HERE)
DATA = os.path.join(os.path.dirname(os.path.dirname(MOD)), 'Chronicle', 'port', 'run', 'data')
sys.path.insert(0, HERE)
import ground  # noqa: E402

PART = np.array([0.0, 0.0, 600.0])  # where the gate deck's scene stands in the town (no turn)
SCENE = 3437888
GROUND_MODEL = 'scene.scn.offset_3279296.gltf'  # the town ground by day

# The pen, world units: right side toward the airship (x0), left side (x1), front toward the gate (z0), back (z1).
X0, X1, Z0, Z1 = 132.0, 202.0, 702.0, 758.0
GATE_X, GATE_W = 160.0, 9.0                     # the gate in the front fence: centre and width
POST_GAP = 8.0
FENCE_H = 6.2                                   # picket tops above the ground
CROW_POST = (X0, Z0)                            # the rooster's post: the front corner nearest the path
CROW_H = 9.5
COOP = (186.0, 744.0)                           # the hen house's middle; it faces the front (-z)
COOP_W, COOP_D, COOP_LEGS, COOP_WALL = 15.0, 10.5, 3.6, 7.2
TROUGH = (146.0, 748.0)

# texture regions (u0, v0, u1, v1), glTF uv (v down); the grain runs down v
WOOD = ('e01t24', (0.0, 0.0, 1.0, 1.0))         # the deck's dark vertical planks
YELLOW = ('e01t18', (0.51, 0.05, 0.99, 0.40))   # the airship's yellow planks with the red band
LOG = ('e01t18', (0.38, 0.52, 0.49, 0.98))      # a round log's bark
SHADOW = ('e01t18', (0.05, 0.30, 0.20, 0.45))   # dark riveted metal (the coop door)
# Straw over the whole run (a thatch texture: not in the gate deck's scene, so the game finds it among the loaded ones).
# It grows nothing in the Modern Grass mod, so as a flat solid thing lying on the meadow it clears the grass under it.
STRAW = ('e01t10', (0.0, 0.0, 1.0, 1.0))
FLOOR_LIFT = 0.35  # over the meadow's ground, so its little bumps stay under the straw

_ground = None


def ground_y(x, z):
    global _ground
    if _ground is None:
        _ground = ground.load_mesh(os.path.join(DATA, 'gedit/e01', GROUND_MODEL))
    h = ground.heights(_ground, x, z)
    h = h[h < 120]
    return float(h.max()) if len(h) else 49.5


class Part:
    def __init__(self, material):
        self.material, self.P, self.UV, self.T, self.C = material, [], [], [], []  # C: vertex colours (optional)

    def quad(self, a, b, c, d, uv):
        """a b c d counter-clockwise seen from outside; uv: their four (u, v)."""
        n = len(self.P)
        self.P += [a, b, c, d]
        self.UV += list(uv)
        self.T += [n, n + 1, n + 2, n, n + 2, n + 3]


def region(reg, s0, t0, s1, t1):
    """Four uv corners of the part (s across, t along the grain, both 0..1) of a texture region."""
    u0, v0, u1, v1 = reg

    def at(s, t):
        return (u0 + (u1 - u0) * s, v0 + (v1 - v0) * t)
    return at(s0, t1), at(s1, t1), at(s1, t0), at(s0, t0)


def _strip(seed, span):
    """A strip `span` wide across a region, its start picked by seed (so neighbours don't repeat)."""
    span = min(span, 1.0)
    s0 = (math.sin(seed * 12.9898) * 43758.5453) % 1.0 * (1.0 - span)
    return s0, s0 + span


def beam(parts, mat, a, b, w, t, up=(0, 1, 0), seed=0, scale=0.11):
    """A squared timber from a to b, w wide (across, sideways) and t thick (across, along `up`), all six faces;
    its grain along its length. scale: texture across per unit."""
    a, b, up = np.asarray(a, float), np.asarray(b, float), np.asarray(up, float)
    L = np.linalg.norm(b - a)
    X = (b - a) / L
    Y = up - (up @ X) * X
    if np.linalg.norm(Y) < 1e-6:
        Y = np.array([1.0, 0, 0]) - X[0] * X
    Y /= np.linalg.norm(Y)
    Z = np.cross(X, Y)
    p = parts.setdefault(mat[0], Part(mat[0]))
    hw, ht = w / 2, t / 2
    c = [a + sy * ht * Y + sz * hw * Z for sy, sz in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
    d = [q + (b - a) for q in c]
    along = min(L * 0.06, 1.0)
    for k in range(4):  # the long faces, each with its own strip of planks
        i, j = k, (k + 1) % 4
        width = (w if k % 2 == 0 else t)
        s0, s1 = _strip(seed * 7 + k, width * scale)
        t0, t1 = _strip(seed * 3 + k + 1, along)
        p.quad(c[i], d[i], d[j], c[j], region(mat[1], s0, t0, s1, t1)[::1])
    s0, s1 = _strip(seed + 5, w * scale)
    t0, t1 = _strip(seed + 9, t * scale)
    p.quad(c[3], c[2], c[1], c[0], region(mat[1], s0, t0, s1, t1))
    p.quad(d[0], d[1], d[2], d[3], region(mat[1], s0, t0, s1, t1))


def post(parts, x, z, h, w=1.15, seed=0, mat=WOOD):
    g = ground_y(x, z)
    beam(parts, mat, (x, g - 1.0, z), (x, g + h, z), w, w, up=(0, 0, 1), seed=seed)
    return g


def panel(parts, a, b, mat, seed):
    """Pickets and two rails between two fence posts (a, b: x, z), following the ground."""
    a, b = np.asarray(a, float), np.asarray(b, float)
    L = np.linalg.norm(b - a)
    D = (b - a) / L
    N = np.array([-D[1], D[0]])
    ga, gb = ground_y(*a), ground_y(*b)
    for h in (1.6, FENCE_H - 1.3):  # rails on the inside of the pickets
        beam(parts, mat, (a[0] + N[0] * 0.6, ga + h, a[1] + N[1] * 0.6), (b[0] + N[0] * 0.6, gb + h, b[1] + N[1] * 0.6),
             0.5, 0.75, up=(0, 1, 0), seed=seed)
    n = max(1, int(L / 1.55))
    for i in range(n):
        f = (i + 0.5) / n
        x, z = a + (b - a) * f
        g = ground_y(x, z)
        top = FENCE_H + 0.35 * math.sin(seed * 3.1 + i * 2.3)  # hand-cut, not quite level
        beam(parts, mat, (x, g - 0.4, z), (x, g + top, z), 0.95, 0.28, up=(N[0], 0, N[1]), seed=seed * 31 + i)
        p = parts[mat[0]]  # a pointed top: two slopes over the picket
        c = np.array([x, g + top, z])
        side = np.array([D[0], 0, D[1]]) * 0.475
        thick = np.array([N[0], 0, N[1]]) * 0.14
        tip = c + np.array([0, 0.55, 0])
        uv = region(mat[1], 0.2, 0.1, 0.3, 0.14)
        p.quad(c - side - thick, c + side - thick, tip - thick, tip - thick, uv)
        p.quad(c + side + thick, c - side + thick, tip + thick, tip + thick, uv)


def fence(parts):
    corners = [(X0, Z0), (X1, Z0), (X1, Z1), (X0, Z1)]
    seed = 1
    for k in range(4):
        a, b = np.array(corners[k]), np.array(corners[(k + 1) % 4])
        L = np.linalg.norm(b - a)
        D = (b - a) / L
        stops = [0.0]
        if k == 0:  # the front: a gap for the gate between two gate posts
            g0, g1 = GATE_X - GATE_W / 2 - X0, GATE_X + GATE_W / 2 - X0
            stops += [s for s in np.arange(POST_GAP, g0 - 2, POST_GAP)] + [g0, g1]
            stops += [s for s in np.arange(g1 + POST_GAP, L - 2, POST_GAP)]
        else:
            n = max(1, round(L / POST_GAP))
            stops += [L * i / n for i in range(1, n)]
        stops.append(L)
        for i in range(len(stops) - 1):
            p0, p1 = a + D * stops[i], a + D * stops[i + 1]
            if k == 0 and abs(stops[i] - (GATE_X - GATE_W / 2 - X0)) < 1e-6:
                gate(parts, p0, p1)
            else:
                panel(parts, p0, p1, WOOD, seed)
            seed += 1
        for i, s in enumerate(stops[:-1]):
            x, z = a + D * s
            if (x, z) == CROW_POST:
                continue
            post(parts, x, z, FENCE_H + 1.1, seed=seed * 5 + i)
    g = post(parts, *CROW_POST, CROW_H, w=1.9, seed=77, mat=LOG)
    # a flat cap on the crow post, a little wider than it, for the rooster's feet
    beam(parts, WOOD, (CROW_POST[0], g + CROW_H - 0.05, CROW_POST[1] - 1.4), (CROW_POST[0], g + CROW_H - 0.05, CROW_POST[1] + 1.4),
         2.8, 0.5, up=(0, 1, 0), seed=78)
    return g + CROW_H + 0.2


def gate(parts, a, b):
    """The gate: a framed panel of boards with a diagonal brace, shut, a hand's width above the grass."""
    ga, gb = ground_y(*a), ground_y(*b)
    a3 = np.array([a[0], ga, a[1]])
    b3 = np.array([b[0], gb, b[1]])
    D = b3 - a3
    D[1] = 0
    L = np.linalg.norm(D)
    D /= L
    s, e = a3 + D * 0.7, b3 - D * 0.7
    for h in (0.9, FENCE_H - 0.6):
        beam(parts, WOOD, s + [0, h, 0], e + [0, h, 0], 0.8, 0.6, seed=int(h * 10))
    for f in (0.0, 1.0):
        q = s + (e - s) * f
        beam(parts, WOOD, q + [0, 0.5, 0], q + [0, FENCE_H - 0.2, 0], 0.8, 0.6, up=(0, 0, 1), seed=40 + int(f))
    n = 6
    for i in range(n):
        q = s + (e - s) * ((i + 0.5) / n) + np.array([D[2], 0, -D[0]]) * 0.35
        beam(parts, WOOD, q + [0, 0.6, 0], q + [0, FENCE_H - 0.3, 0], 1.0, 0.25, up=(-D[2], 0, D[0]), seed=50 + i)
    beam(parts, WOOD, s + [0, 1.1, 0] + np.array([-D[2], 0, D[0]]) * 0.45, e + [0, FENCE_H - 0.8, 0] + np.array([-D[2], 0, D[0]]) * 0.45,
         0.7, 0.35, seed=60)


def coop(parts):
    """A little hen house on four legs: plank walls, a gable roof of the airship's yellow planks, a door and a ramp."""
    cx, cz = COOP
    g = min(ground_y(cx + sx * COOP_W / 2, cz + sz * COOP_D / 2) for sx in (-1, 1) for sz in (-1, 1))
    floor = g + COOP_LEGS
    hw, hd = COOP_W / 2, COOP_D / 2
    for sx in (-1, 1):
        for sz in (-1, 1):
            x, z = cx + sx * (hw - 0.7), cz + sz * (hd - 0.7)
            beam(parts, WOOD, (x, ground_y(x, z) - 0.8, z), (x, floor + COOP_WALL, z), 1.3, 1.3, up=(0, 0, 1), seed=90 + sx + 3 * sz)
    p = parts.setdefault(WOOD[0], Part(WOOD[0]))
    top = floor + COOP_WALL
    ridge = top + 4.2
    # the box: four walls of boards (outside faces) and the floor's underside
    corners = [np.array([cx - hw, 0, cz - hd]), np.array([cx + hw, 0, cz - hd]), np.array([cx + hw, 0, cz + hd]), np.array([cx - hw, 0, cz + hd])]
    for k in range(4):
        a, b = corners[k], corners[(k + 1) % 4]
        L = np.linalg.norm(b - a)
        boards = max(2, int(L / 2.2))
        for i in range(boards):
            s0, s1 = a + (b - a) * (i / boards), a + (b - a) * ((i + 1) / boards)
            lo, hi = floor, top
            uv = region(WOOD[1], *_strip(k * 13 + i, 0.22), 0.05, 0.9)
            p.quad(s0 + [0, lo, 0], s1 + [0, lo, 0], s1 + [0, hi, 0], s0 + [0, hi, 0], uv)
    # gables front and back (the ridge runs along x, so the gables are the left and right ends)
    for sx in (-1, 1):
        x = cx + sx * hw
        a, b, t = np.array([x, top, cz - hd]), np.array([x, top, cz + hd]), np.array([x, ridge, cz])
        if sx < 0:
            a, b = b, a
        p.quad(a, b, t, t, region(WOOD[1], 0.3, 0.1, 0.6, 0.35))
    # the roof: two slopes of yellow planks, overhanging all round
    over = 1.4
    y = parts.setdefault(YELLOW[0], Part(YELLOW[0]))
    for sz in (-1, 1):
        e0 = np.array([cx - hw - over, top - 0.9, cz + sz * (hd + over)])
        e1 = np.array([cx + hw + over, top - 0.9, cz + sz * (hd + over)])
        r0 = np.array([cx - hw - over, ridge + 0.3, cz])
        r1 = np.array([cx + hw + over, ridge + 0.3, cz])
        quad = (e0, e1, r1, r0) if sz < 0 else (e1, e0, r0, r1)
        y.quad(*quad, region(YELLOW[1], 0.0, 0.0, 1.0, 1.0))
        under = [q - [0, 0.45, 0] for q in quad][::-1]
        p.quad(*under, region(WOOD[1], 0.1, 0.1, 0.5, 0.5))
        rim = [quad[0], quad[1], quad[1] - [0, 0.45, 0], quad[0] - [0, 0.45, 0]]
        p.quad(rim[3], rim[2], rim[1], rim[0], region(WOOD[1], 0.1, 0.1, 0.6, 0.15))
    beam(parts, LOG, (cx - hw - over - 0.4, ridge + 0.45, cz), (cx + hw + over + 0.4, ridge + 0.45, cz), 0.9, 0.9, seed=99)
    # the floor's underside
    p.quad(corners[3] + [0, floor, 0], corners[2] + [0, floor, 0], corners[1] + [0, floor, 0], corners[0] + [0, floor, 0],
           region(WOOD[1], 0.1, 0.1, 0.9, 0.6))
    # the door: a dark opening a little proud of the front wall, framed
    dx0, dx1, dy0, dy1 = cx - 2.0, cx + 2.0, floor + 0.3, floor + 4.6
    fz = cz - hd - 0.06
    s = parts.setdefault(SHADOW[0], Part(SHADOW[0]))
    s.quad(np.array([dx0, dy0, fz]), np.array([dx1, dy0, fz]), np.array([dx1, dy1, fz]), np.array([dx0, dy1, fz]), region(SHADOW[1], 0, 0, 1, 1))
    for (ax, ay), (bx, by) in (((dx0, dy0), (dx0, dy1 + 0.4)), ((dx1, dy0), (dx1, dy1 + 0.4)), ((dx0 - 0.4, dy1 + 0.2), (dx1 + 0.4, dy1 + 0.2))):
        beam(parts, WOOD, (ax, ay, fz - 0.25), (bx, by, fz - 0.25), 0.6, 0.45, seed=int(ax * 3 + ay))
    # the ramp from the door down to the grass, with cleats
    rx = cx
    top_r = np.array([rx, floor + 0.15, cz - hd - 0.3])
    bz = cz - hd - 8.0
    bot_r = np.array([rx, ground_y(rx, bz) + 0.15, bz])
    for o in (-1.3, -0.45, 0.45, 1.3):
        beam(parts, WOOD, top_r + [o, 0, 0], bot_r + [o, 0, 0], 0.85, 0.3, seed=int(o * 10) + 120)
    for i in range(1, 6):
        q = top_r + (bot_r - top_r) * (i / 6.0) + [0, 0.3, 0]
        beam(parts, WOOD, q - [1.9, 0, 0], q + [1.9, 0, 0], 0.35, 0.3, seed=130 + i)
    return {'door': [cx, floor + 0.2, cz - hd - 0.3], 'ramp_foot': [rx, float(bot_r[1]), bz], 'roof': [cx, ridge + 0.9, cz]}


def trough(parts):
    """A water trough of four boards on two log feet."""
    x, z = TROUGH
    g = ground_y(x, z)
    L, W, H = 8.0, 2.6, 1.9
    for sx in (-1, 1):
        beam(parts, LOG, (x + sx * (L / 2 - 1), g + 0.4, z - W / 2 - 0.6), (x + sx * (L / 2 - 1), g + 0.4, z + W / 2 + 0.6), 1.0, 1.0, seed=140 + sx)
    for sz in (-1, 1):
        beam(parts, WOOD, (x - L / 2, g + 0.9 + H / 2, z + sz * W / 2), (x + L / 2, g + 0.9 + H / 2, z + sz * W / 2), H, 0.3, up=(0, 1, 0), seed=150 + sz)
    beam(parts, WOOD, (x - L / 2, g + 0.95, z), (x + L / 2, g + 0.95, z), W, 0.3, seed=160)
    for sx in (-1, 1):
        beam(parts, WOOD, (x + sx * L / 2, g + 0.9 + H / 2, z - W / 2), (x + sx * L / 2, g + 0.9 + H / 2, z + W / 2), H, 0.3, seed=170 + sx)
    return [x, g, z]


def straw_shade(x, z):
    """Trodden, thinner straw (darker) in drifts across the run and round its edges and the coop's ramp."""
    drift = 0.5 + 0.25 * math.sin(x * 0.21 + 1.3) * math.cos(z * 0.17 - 0.4) + 0.25 * math.sin((x + z) * 0.09 + 2.1)
    edge = min(x - X0, X1 - x, z - Z0, Z1 - z)
    trod = math.exp(-((x - COOP[0]) ** 2 + (z - (COOP[1] - 14)) ** 2) / 60.0)
    v = 0.50 + 0.22 * drift - 0.10 * math.exp(-edge / 3.0) - 0.12 * trod
    return [v, v * 0.97, v * 0.9, 1.0]


def floor(parts):
    """The run's straw over the ground: the texture once over each 2 x 2 tiles, shaded through vertex colours."""
    p = parts.setdefault(STRAW[0], Part(STRAW[0]))
    nx, nz = 12, 10
    xs, zs = np.linspace(X0, X1, nx + 1), np.linspace(Z0, Z1, nz + 1)
    y = [[ground_y(x, z) + FLOOR_LIFT for x in xs] for z in zs]
    for k in range(nz):
        for i in range(nx):
            a = np.array([xs[i], y[k][i], zs[k]])
            b = np.array([xs[i], y[k + 1][i], zs[k + 1]])
            c = np.array([xs[i + 1], y[k + 1][i + 1], zs[k + 1]])
            d = np.array([xs[i + 1], y[k][i + 1], zs[k]])
            s0, t0 = (k % 2) * 0.5, 0.5 - (i % 2) * 0.5  # region's s runs along z, t back along x: so neighbours meet
            p.quad(a, b, c, d, region(STRAW[1], s0, t0, s0 + 0.5, t0 + 0.5))  # a b c d counter-clockwise from above
            p.C += [straw_shade(v[0], v[2]) for v in (a, b, c, d)]


def build():
    parts = {}
    floor(parts)
    perch = fence(parts)
    spots = coop(parts)
    spots['trough'] = trough(parts)
    spots['perch'] = [CROW_POST[0], perch, CROW_POST[1]]
    spots['pen'] = [X0, Z0, X1, Z1]
    spots['coop_box'] = [COOP[0] - COOP_W / 2 - 1.5, COOP[1] - COOP_D / 2 - 1.5, COOP[0] + COOP_W / 2 + 1.5, COOP[1] + COOP_D / 2 + 1.5]
    spots['trough_box'] = [TROUGH[0] - 5.5, TROUGH[1] - 3.0, TROUGH[0] + 5.5, TROUGH[1] + 3.0]
    # the ground's height inside the pen, for farmyard.cpp: [x0, z0, step, nx, nz, then nz rows of nx heights]
    step, nx, nz = 4.0, int((X1 - X0) / 4.0) + 2, int((Z1 - Z0) / 4.0) + 2
    spots['ground'] = [X0, Z0, step, nx, nz] + [ground_y(X0 + i * step, Z0 + k * step) + FLOOR_LIFT for k in range(nz) for i in range(nx)]
    return list(parts.values()), spots


def normals(P, T):
    N = np.zeros_like(P)
    tri = T.reshape(-1, 3)
    f = np.cross(P[tri[:, 1]] - P[tri[:, 0]], P[tri[:, 2]] - P[tri[:, 0]])
    for k in range(3):
        np.add.at(N, tri[:, k], f)
    n = np.linalg.norm(N, axis=1, keepdims=True)
    return np.where(n > 1e-12, N / np.maximum(n, 1e-12), [0, 1, 0])


def write(parts, spots, out_dir):
    blob = bytearray()
    accessors, views, prims, materials = [], [], [], []

    def add(arr, comp, typ, target, minmax=False):
        while len(blob) % 4:
            blob.append(0)
        views.append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': arr.nbytes, 'target': target})
        blob.extend(arr.tobytes())
        acc = {'bufferView': len(views) - 1, 'componentType': comp, 'count': len(arr), 'type': typ}
        if minmax:
            acc['min'] = arr.min(0).tolist()
            acc['max'] = arr.max(0).tolist()
        accessors.append(acc)
        return len(accessors) - 1

    for p in parts:
        P = (np.asarray(p.P, np.float64) - PART).astype(np.float32)  # the scene's own space
        T = np.asarray(p.T, np.uint32)
        N = normals(P.astype(np.float64), T).astype(np.float32)
        UV = np.asarray(p.UV, np.float32)
        materials.append({'name': p.material, 'pbrMetallicRoughness': {'baseColorFactor': [1, 1, 1, 1], 'metallicFactor': 0}})
        prims.append({'attributes': {'POSITION': add(P, 5126, 'VEC3', 34962, True), 'NORMAL': add(N, 5126, 'VEC3', 34962),
                                     'TEXCOORD_0': add(UV, 5126, 'VEC2', 34962),
                                     **({'COLOR_0': add(np.asarray(p.C, np.float32), 5126, 'VEC4', 34962)} if p.C else {})},
                      'indices': add(T, 5125, 'SCALAR', 34963), 'material': len(materials) - 1})
    base = f'scene.scn.offset_{SCENE}.mod.gltf'
    doc = {'asset': {'version': '2.0', 'generator': 'Norune Farmyard make_pen.py'},
           'scene': 0, 'scenes': [{'nodes': [0]}], 'nodes': [{'name': 'farm_pen', 'mesh': 0}],
           'meshes': [{'name': 'farm_pen', 'primitives': prims}], 'materials': materials,
           'accessors': accessors, 'bufferViews': views, 'buffers': [{'uri': base + '.bin', 'byteLength': len(blob)}]}
    os.makedirs(out_dir, exist_ok=True)
    put(os.path.join(out_dir, base + '.bin'), bytes(blob))
    put(os.path.join(out_dir, base), json.dumps(doc, indent=1).encode())
    add_doc = {'version': 1, 'objects': [{'scene': SCENE, 'copy': 'nuki__A7F', 'name': 'farm_pen', 'mesh': 'farm_pen',
                                          'matrix': [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]}]}
    put(os.path.join(out_dir, 'scene.scn.add.json'), json.dumps(add_doc, indent=1).encode())
    put(os.path.join(out_dir, 'farmyard.pen.json'), json.dumps({k: [round(float(v), 2) for v in s] for k, s in spots.items()}, indent=1).encode())
    return sum(len(p.T) // 3 for p in parts)


def put(path, data):
    """A new file in place of the old (the deployed folders hard-link the mod's files: never write one in place)."""
    tmp = path + '.new'
    with open(tmp, 'wb') as f:
        f.write(data)
    os.replace(tmp, path)


def check():
    parts, spots = build()
    for p in parts:
        uv = np.asarray(p.UV)
        assert len(uv) == len(p.P) and uv.min() >= -1e-6 and uv.max() <= 1 + 1e-6, p.material
        assert len(p.T) % 3 == 0 and max(p.T) < len(p.P)
    P = np.concatenate([np.asarray(p.P) for p in parts])
    assert P[:, 0].min() > X0 - 3 and P[:, 0].max() < X1 + 3, 'inside the pen in x'
    assert P[:, 2].min() > min(Z0, spots['ramp_foot'][2]) - 3 and P[:, 2].max() < Z1 + 3, 'inside the pen in z'
    assert X0 < spots['ramp_foot'][0] < X1 and Z0 < spots['ramp_foot'][2] < Z1, 'the ramp lands inside the pen'
    print('make_pen: ok,', sum(len(p.T) // 3 for p in parts), 'triangles; spots', {k: [round(v, 1) for v in s] for k, s in spots.items()})


if __name__ == '__main__':
    if sys.argv[1:] == ['--check']:
        check()
    else:
        mod = sys.argv[1] if len(sys.argv) > 1 else MOD
        parts, spots = build()
        n = write(parts, spots, os.path.join(mod, 'data', 'gedit', 'e01'))
        print('farm_pen:', n, 'triangles ->', os.path.join(mod, 'data', 'gedit', 'e01'))
