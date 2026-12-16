"""The chicken yard on the Mayor's hill in Norune, left of his airship (as you walk up from the gate): a patch of
trodden dirt with a crooked split-rail fence round it and its gate ajar, a thatched hen house on a stone footing, a log
the rooster crows from, a trough, a tub of water and what else lies about a hen yard. It is built as the town's own
houses and their yards are, at their sizes and with their pictures: thatch e01t10, stone, beams and eaves e01t11, doors
and ridge tiles e01t12, planks e01t09, bark e01t20, the roads' dirt e01b14.

Writes the mod's data/gedit/e01/scene.scn.offset_3437888.mod.gltf (+ .bin), whose new nodes the game draws as
objects added to the gate deck's scene (fixed part 6, at 0 0 600) by data/gedit/e01/scene.scn.add.json: farm_pen, the
solid things (a copy of the deck's obj4__S: culled from behind, in the fog), and farm_yard__A7F, the cut-out ones (a copy
of the rail fence nuki__A7F: the dirt's ragged edge, the wheel). Textures are found by name among the
town's loaded ones. The birds are drawn by farmyard.cpp at the spots in farmyard.pen.json, which this writes too.

usage: python make_pen.py [mod folder]      (self-check: python make_pen.py --check)
DC_DATA=<dir>: the game data to read the ground from (default: the port's run/data beside the mods folder)
"""
import glob
import json
import math
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
MOD = os.path.dirname(HERE)
DATA = os.environ.get('DC_DATA') or os.path.join(os.path.dirname(os.path.dirname(MOD)), 'Chronicle', 'port', 'run', 'data')
sys.path.insert(0, HERE)
import ground  # noqa: E402
from pen_mesh import Mesh, box_shade, rand, unit  # noqa: E402

PART = np.array([0.0, 0.0, 600.0])  # where the gate deck's scene stands in the town (no turn)
SCENE = 3437888
GROUND_MODEL = 'scene.scn.offset_3279296.gltf'  # the town ground by day
SOLID, CUT = ('farm_pen', 'obj4__S'), ('farm_yard__A7F', 'nuki__A7F')  # each object's name and the frame it copies

# Where the fence posts stand (x, z), round from the rooster's: along the front (toward the gate deck, -z), the far
# side, the back, and the side toward the airship. The gate hangs on post GATE and shuts on the next.
POSTS = [(133.6, 704.4), (142.4, 701.6), (151.6, 702.8), (163.2, 702.0), (173.8, 701.2), (184.6, 703.2), (194.2, 707.2),
         (200.2, 716.0), (201.8, 727.2), (200.0, 738.4), (196.4, 749.0), (186.8, 755.6), (175.4, 757.8), (163.8, 756.4),
         (152.2, 757.6), (141.8, 752.8), (134.8, 743.6), (132.8, 731.6), (131.6, 718.2)]
GATE = 2
CROW_H = 10.6
COOP, COOP_TURN = (181.5, 739.0), 0.36          # the hen house's middle; it looks toward the gate
TROUGH, TUB = (147.5, 745.5), (166.5, 747.5)
SACK_AT = (170.2, 735.6)
WHEEL = 8                                       # the cart wheel leans on the rails after that post
DIRT_LIFT = 0.35                                # over the meadow's ground, so its little bumps stay under the dirt

# The town's pictures: name and region (u0, v0, u1, v1), v down.
RAIL = ('e01t11', (0.397, 0.068, 0.881, 0.115))     # the yard fences' reddish timber, grain along u
BEAM = ('e01t09', (0.0, 0.570, 1.0, 0.650))         # a dark beam, grain along u
PLANKS = ('e01t09', (0.0, 0.200, 1.0, 0.560))       # the lean-tos' upright boards
BOARD = ('e01t11', (0.897, 0.004, 0.994, 0.490))    # one grey board, grain down v
STONE = ('e01t11', (0.004, 0.10, 0.383, 0.98))      # the houses' rubble wall
PANES = ('e01t11', (0.646, 0.130, 0.886, 0.441))    # a dark window
BROWN = ('e01t11', (0.897, 0.510, 0.994, 0.994))    # under the eaves
FRINGE = ('e01t11', (0.402, 0.003, 0.874, 0.055))   # the eaves' cut straw
THATCH = ('e01t10', (0.0, 0.0, 1.0, 1.0))
TILES = ('e01t12', (0.627, 0.006, 0.814, 0.186))    # the ridge
DOOR = ('e01t12', (0.002, 0.004, 0.222, 0.352))
DARK = ('e01t12', (0.668, 0.232, 0.772, 0.330))
PALE = ('e01t12', (0.915, 0.585, 0.993, 0.990))     # light wood, grain down v
BARK = ('e01t20', (0.035, 0.262, 0.425, 0.492))     # grain along u
CREAM = ('e01t20', (0.245, 0.52, 0.36, 0.73))
STAVES = ('e01t40', (0.06, 0.02, 0.48, 0.98))
GRAIN = ('e01t09_0', (0.380, 0.254, 0.495, 0.370))
SACK = ('e01t09_0', (0.60, 0.09, 0.89, 0.36))
WATER = ('e01b20', (0.2, 0.2, 0.45, 0.45))
DIRT = ('e01b14', (0.0, 0.0, 1.0, 1.0))
SPOKES = ('e01t35', (0.502, 0.002, 0.998, 0.498))

_ground = None


def ground_y(x, z):
    global _ground
    if _ground is None:
        T = ground.load_mesh(os.path.join(DATA, 'gedit/e01', GROUND_MODEL))
        _ground = T[(T[:, :, 0].max(1) > 100) & (T[:, :, 0].min(1) < 230) & (T[:, :, 2].max(1) > 660) & (T[:, :, 2].min(1) < 800)]
    h = ground.heights(_ground, x, z)
    h = h[h < 120]
    return float(h.max()) if len(h) else 49.5


def on_ground(x, z, up=0.0):
    return np.array([x, ground_y(x, z) + up, z])


def jitter(seed, reach):
    return (rand(seed) - 0.5) * 2 * reach


def post_at(i, h):
    """Post i's middle at height h: each leans its own way, but for the rooster's."""
    i %= len(POSTS)
    x, z = POSTS[i]
    lx, lz = (jitter(i * 3.1 + 1, 0.45), jitter(i * 5.3 + 2, 0.45)) if i else (0.0, 0.0)
    return np.array([x + lx * h / 9, ground_y(x, z) + h, z + lz * h / 9])


# --- the fence ------------------------------------------------------------------------------------------------------

def fence(m):
    """Hewn posts with three rails a bay that run past them, as the houses' yards have. The rails of a bay pass the
    posts on one side, the next bay's on the other."""
    n = len(POSTS)
    rings = {}
    for i in range(1, n):
        stout = i in (GATE, GATE + 1)
        tall = 8.9 + jitter(i * 2.7, 0.7) + (0.9 if stout else 0)
        size = 1.75 + jitter(i * 4.9, 0.15) + (0.25 if stout else 0)
        a, b = np.array(POSTS[i - 1]), np.array(POSTS[(i + 1) % n])
        along = unit([b[0] - a[0], 0, b[1] - a[1]])
        rings[i] = m.timber(RAIL, [post_at(i, -1.5), post_at(i, 0.0), post_at(i, tall * 0.5), post_at(i, tall)], size, size * 1.08,
                            up=along, seed=i + 10, length=17, tint=1.22 + jitter(i * 1.7, 0.1), cut=(0, jitter(i * 7.7, 0.22)), taper=0.9)
    crow = [post_at(0, h) for h in (-1.5, 0.0, 1.2, 5.0, CROW_H - 0.25, CROW_H)]
    log = m.tube(BARK, crow, [2.5, 2.15, 1.8, 1.62, 1.6, 1.42], sides=10, repeat=2, flat=(1.0, 0.94))
    disc(m, [log[-1][k] for k in range(10)], 0.95)
    stub = crow[3] + [0, 1.2, 0]   # a sawn-off branch, his step up
    bough = m.tube(BARK, [stub, stub + [1.9, 0.9, 1.7], stub + [2.5, 1.3, 2.2]], [0.62, 0.5, 0.46], sides=6, length=12)
    disc(m, [bough[-1][k] for k in range(6)], 0.95)
    rings[0] = log
    for i in range(n):
        if i == GATE:
            continue
        j = (i + 1) % n
        along = unit(post_at(j, 0) - post_at(i, 0))
        side = np.cross([0, 1, 0], along) * (0.42 if i % 2 else -0.42)
        for r, h in enumerate((1.9, 4.7, 7.3)):
            s = i * 13 + r * 5
            a, b = post_at(i, h + jitter(s, 0.35)) + side, post_at(j, h + jitter(s + 1, 0.35)) + side
            if (i, r) == (13, 2):
                b = post_at(j, 3.6) + side   # this one has slipped at one end
            over = unit(b - a)
            out_a = 0.4 if i == 0 else 1.1 if i == GATE + 1 else 1.5 + 0.9 * rand(s + 2)
            out_b = 0.4 if j == 0 else 1.1 if j == GATE else 1.5 + 0.9 * rand(s + 3)
            mid = (a + b) / 2 + [0, -0.12 - 0.2 * rand(s + 4), 0] + np.cross(over, [0, 1, 0]) * jitter(s + 5, 0.22)
            rail = m.timber(RAIL, [a - over * out_a, a, mid, b, b + over * out_b], 0.72, 1.35 + jitter(s + 6, 0.16), seed=s, length=19,
                            tint=1.32 + jitter(s + 7, 0.14), cut=(jitter(s + 8, 0.35), jitter(s + 9, 0.35)))
            for k, q in ((1, i), (3, j)):
                m.weld(RAIL, rail[k][0], rings[q][0][0], rings[q][0][1])


def disc(m, ring, tint):
    """A sawn end: pale wood across a ring of points, seen from its far side."""
    n = len(ring)
    c = sum(ring) / n
    st = [(0.5 + 0.45 * math.cos(k * 2 * math.pi / n), 0.2 + 0.16 * math.sin(k * 2 * math.pi / n)) for k in range(n)]
    m.face(PALE, ring, st, tint) if np.cross(ring[0] - c, ring[1] - c) @ (c - m_back(ring)) > 0 else m.face(PALE, ring[::-1], st[::-1], tint)


def m_back(ring):
    """Any point behind a ring whose log comes from below or from the log's side (only the two logs here use it)."""
    return sum(ring) / len(ring) - np.array([0.6, 1.0, 0.6])


def gate(m):
    """The gate, hung on its post and left ajar into the yard."""
    hinge, shut = post_at(GATE, 0), post_at(GATE + 1, 0)
    way = shut - hinge
    width = math.hypot(way[0], way[2]) - 2.7
    turn = math.atan2(-way[2], way[0]) - 1.80        # +x along the leaf, swung toward +z (the yard)
    start = hinge + np.array([math.cos(turn), 0, -math.sin(turn)]) * 1.35
    m.at(*start, turn)
    for x, h in ((0.45, 8.2), (width - 0.45, 7.7)):
        m.timber(RAIL, [(x, 0.8, 0), (x, h, 0)], 0.75, 0.9, up=(1, 0, 0), seed=x + 3, length=17, tint=1.25)
    for k, y in enumerate((1.7, 4.4, 7.0)):
        m.timber(RAIL, [(-0.2, y + 0.1, -0.3), (width + 0.25, y - 0.1, -0.3)], 0.5, 1.15, seed=50 + k, length=17, tint=1.36)
    m.timber(RAIL, [(0.5, 1.5, 0.32), (width - 0.5, 7.0, 0.32)], 0.45, 0.95, seed=57, length=17, tint=1.2)
    m.at()


# --- the hen house (its own frame: the front looks to -z, y 0 is the ground at its middle) ------------------------------

W, D = 8.0, 5.6                  # half its width and depth
FOOT, WALL = 2.7, 9.8            # the stone footing's top, the walls' top
DOORWAY = (-5.2, -0.8, 8.0)      # x from, to, and its top
WINDOW = (2.3, 5.3, 4.1, 7.0)
EAVE, RIDGE = 9.1, 16.8
ROOF_A, ROOF_B, RIDGE_A = 10.0, 7.7, 5.8


def brow(x):
    """The rise of the eaves over the door, as over the houses' attic windows."""
    return 1.7 * math.exp(-((x - (DOORWAY[0] + DOORWAY[1]) / 2) / 3.6) ** 2)


def coop(m):
    m.at(COOP[0], ground_y(*COOP), COOP[1], COOP_TURN)
    footing(m)
    walls(m)
    roof(m)
    ramp(m)
    nest_box(m)
    m.at()


def footing(m):
    sides = [((-W, -D), (W, -D), 7), ((W, -D), (W, D), 5), ((W, D), (-W, D), 7), ((-W, D), (-W, -D), 5)]

    def rim(x, z, out, y, s):
        r = out + jitter(s + y, 0.14)
        return np.array([x * (1 + r / W), y + jitter(s * 1.7 + y, 0.1), z * (1 + r / D)])
    used = 0.0
    for a, b, n in sides:
        run = math.hypot(b[0] - a[0], b[1] - a[1])
        for k in range(n):
            q = [(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t) for t in (k / n, (k + 1) / n)]
            keys = [round(x * 3 + z * 7, 2) for x, z in q]
            s0 = (used + run * k / n) % 13 / 16.5
            s1 = s0 + run / n / 16.5
            rows = [(0.75, -3.0, 0.80), (0.62, 0.0, 0.67), (0.45, FOOT * 0.55, 0.615), (0.3, FOOT, 0.565)]
            for (o0, y0, t0), (o1, y1, t1) in zip(rows, rows[1:]):
                m.face(STONE, [rim(*q[1], o0, y0, keys[1]), rim(*q[0], o0, y0, keys[0]), rim(*q[0], o1, y1, keys[0]), rim(*q[1], o1, y1, keys[1])],
                       [(s1, t0), (s0, t0), (s0, t1), (s1, t1)])
            m.face(STONE, [rim(*q[1], 0.3, FOOT, keys[1]), rim(*q[0], 0.3, FOOT, keys[0]), (q[0][0] * 0.9, FOOT + 0.05, q[0][1] * 0.9),
                           (q[1][0] * 0.9, FOOT + 0.05, q[1][1] * 0.9)], [(s1, 0.30), (s0, 0.30), (s0, 0.27), (s1, 0.27)])
        used += run + 1.3


def boards(m, a, b, y0, y1, seed, tops=None):
    """Upright boards from a to b ((x, z)), seen from the side where a is on the left."""
    run = math.hypot(b[0] - a[0], b[1] - a[1])
    s0 = rand(seed) * (1 - run / 28)
    n = max(1, round(run / 2.2))

    def t_of(y):
        return 0.95 - (y - FOOT) / 10.5
    for k in range(n):
        p = [(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t) for t in (k / n, (k + 1) / n)]
        s = [s0 + run * t / 28 for t in (k / n, (k + 1) / n)]
        h = [y1 + (tops(q[0]) if tops else 0) for q in p]
        mid = [(y0 + v) / 2 for v in h]
        for lo, hi in (((y0, y0), mid), (mid, h)):
            m.face(PLANKS, [(p[0][0], lo[0], p[0][1]), (p[1][0], lo[1], p[1][1]), (p[1][0], hi[1], p[1][1]), (p[0][0], hi[0], p[0][1])],
                   [(s[0], t_of(lo[0])), (s[1], t_of(lo[1])), (s[1], t_of(hi[1])), (s[0], t_of(hi[0]))], 1.5)


def walls(m):
    x0, x1, head = DOORWAY
    wx0, wx1, wy0, wy1 = WINDOW
    f = -D
    # the front, round the doorway and the window (from outside +x is on the left, so each stretch runs +x to -x)
    boards(m, (W, f), (wx1, f), FOOT, WALL, 1)
    boards(m, (wx1, f), (wx0, f), FOOT, wy0, 2)
    boards(m, (wx1, f), (wx0, f), wy1, WALL, 3)
    boards(m, (wx0, f), (x1, f), FOOT, WALL, 4, brow)
    boards(m, (x1, f), (x0, f), head, WALL, 5, brow)
    boards(m, (x0, f), (-W, f), FOOT, WALL, 6, brow)
    boards(m, (-W, f), (-W, D), FOOT, WALL, 7)
    boards(m, (-W, D), (W, D), FOOT, WALL, 8)
    boards(m, (W, D), (W, f), FOOT, WALL, 9)
    # the doorway: boards at its sides, straw on its floor and the dark behind
    deep = f + 2.6
    for x, a, b in ((x0, f, deep), (x1, deep, f)):
        m.face(PLANKS, [(x, FOOT, a), (x, FOOT, b), (x, head, b), (x, head, a)], [(0.1, 0.9), (0.0, 0.9), (0.0, 0.4), (0.1, 0.4)],
               [0.62 if v == f else 0.12 for v in (a, b, b, a)])
    m.face(THATCH, [(x1, FOOT + 0.12, f - 0.2), (x0, FOOT + 0.12, f - 0.2), (x0, FOOT + 0.12, deep), (x1, FOOT + 0.12, deep)],
           [(0.3, 0.3), (0.5, 0.3), (0.5, 0.45), (0.3, 0.45)], [0.8, 0.8, 0.15, 0.15])
    m.face(DARK, [(x1, FOOT, deep), (x0, FOOT, deep), (x0, head, deep), (x1, head, deep)], [(0, 1), (1, 1), (1, 0), (0, 0)], 0.5)
    # timbers: the sill, the corner posts, the door's and the window's frames
    for k, (a, b) in enumerate((((x0, f), (-W, f)), ((W, f), (x1, f)), ((-W, f), (-W, D)), ((-W, D), (W, D)), ((W, D), (W, f)))):
        m.timber(BEAM, [(a[0], FOOT + 0.45, a[1]), (b[0], FOOT + 0.45, b[1])], 0.7, 0.95, seed=k + 70, length=28, tint=1.45)
    for k, (x, z) in enumerate(((-W, -D), (W, -D), (W, D), (-W, D))):
        m.timber(BEAM, [(x * 1.01, FOOT - 0.2, z * 1.01), (x * 1.01, WALL + 0.4, z * 1.01)], 1.15, 1.15, up=(0, 0, 1), seed=k + 80, length=28, tint=1.45)
    for k, x in enumerate((x0 - 0.1, x1 + 0.1)):
        m.timber(BEAM, [(x, FOOT, f - 0.12), (x, head + 0.3, f - 0.12)], 0.95, 0.8, up=(1, 0, 0), seed=k + 90, length=28, tint=1.45)
    m.timber(BEAM, [(x0 - 1.0, head + 0.42, f - 0.2), (x1 + 1.0, head + 0.5, f - 0.2)], 1.0, 0.95, seed=93, length=28, tint=1.45)
    m.face(PANES, [(wx1, wy0, f + 0.25), (wx0, wy0, f + 0.25), (wx0, wy1, f + 0.25), (wx1, wy1, f + 0.25)], [(0, 1), (1, 1), (1, 0), (0, 0)], 1.8)
    frame = (((wx0, wy0 - 0.5), (wx0, wy1 + 0.2)), ((wx1, wy0 - 0.5), (wx1, wy1 + 0.2)), ((wx0 - 0.5, wy1 + 0.1), (wx1 + 0.5, wy1 + 0.1)),
             ((wx0 - 0.7, wy0 - 0.1), (wx1 + 0.7, wy0 - 0.1)))
    for k, (a, b) in enumerate(frame):
        m.timber(BEAM, [(a[0], a[1], f - 0.08), (b[0], b[1], f - 0.08)], 0.7 if k < 3 else 1.1, 0.5, up=(0, 1, 0) if k > 1 else (1, 0, 0), seed=k + 95, length=28, tint=1.45)
    # the door, swung open against the wall
    c, s = math.cos(0.42), math.sin(0.42)
    wide, high = 4.0, head - FOOT - 1.0

    def leaf(u, y, out):
        return (x1 + 0.35 + u * c + out * s, FOOT + 0.3 + y, f - 0.55 - u * s + out * c)
    corners = [(0, 0), (wide, 0), (wide, high), (0, high)]
    st = [(0, 1), (1, 1), (1, 0), (0, 0)]
    m.face(DOOR, [leaf(u, y, 0.17) for u, y in corners], st, 1.1)
    m.face(DOOR, [leaf(u, y, -0.17) for u, y in corners][::-1], st[::-1], 1.35)
    for k in range(4):
        (u0, v0), (u1, v1) = corners[k], corners[(k + 1) % 4]
        m.face(BEAM, [leaf(u0, v0, -0.17), leaf(u1, v1, -0.17), leaf(u1, v1, 0.17), leaf(u0, v0, 0.17)], [(0, 0.2), (0.15, 0.2), (0.15, 0.5), (0, 0.5)])


def roof(m):
    """Deep thatch over four slopes: round at its corners, cut straight at the eaves, with a row of ridge tiles."""
    rows = [0.0, 0.10, 0.28, 0.46, 0.64, 0.82, 1.0]

    def rim(side, q, a, b):
        """A point round a rounded rectangle: q -1..1 along that side."""
        f = (abs(q) ** 7 + 1) ** (-1 / 7)
        return {'f': (a * q * f, -b * f), 'r': (a * f, b * q * f), 'b': (-a * q * f, b * f), 'l': (-a * f, -b * q * f)}[side]

    def at(side, q, t):
        (x, z), (rx, rz) = rim(side, q, ROOF_A, ROOF_B), rim(side, q, RIDGE_A, 0.35)
        e = t ** 1.12
        px, pz = x + (rx - x) * e, z + (rz - z) * e
        y = EAVE + (RIDGE - EAVE) * (t + 0.1 * math.sin(math.pi * t))                   # full, as thatch lies
        y += 0.16 * math.sin(px * 0.9 + pz * 0.6 + 1) * math.sin(math.pi * t)           # and not quite even
        y -= 0.35 * max(0.0, 1 - (px / RIDGE_A) ** 2) * t ** 3                          # sagging at the ridge
        if side == 'f':
            y += brow(px) * (1 - t) ** 1.6
        y += 0.12 * math.sin(math.atan2(pz, px) * 9) * (1 - t)
        return np.array([px, y, pz])

    def along(p, side):     # across the thatch's picture: there and back round the roof, so it meets at the eaves' corners
        return 0.5 + {'f': p[0] / 21.5, 'r': -p[2] / 16.5, 'b': -p[0] / 21.5, 'l': p[2] / 16.5}[side]
    for side, n in (('f', 16), ('r', 12), ('b', 16), ('l', 12)):
        qs = [2 * k / n - 1 for k in range(n + 1)]
        grid = [[at(side, q, t) for q in qs] for t in rows]
        norm = [[np.zeros(3) for _ in qs] for _ in rows]
        quads = [[(r, k + 1), (r, k), (r + 1, k), (r + 1, k + 1)] for r in range(len(rows) - 1) for k in range(n)]
        for quad in quads:
            (a, b, c, d) = (grid[i][j] for i, j in quad)
            for i, j in quad:
                norm[i][j] += np.cross(c - a, d - b)
        for quad in quads:
            m.face(THATCH, [grid[i][j] for i, j in quad], [(along(grid[i][j], side), 0.97 - rows[i] * 0.72) for i, j in quad],
                   [0.80 if i == 0 else 0.94 + 0.06 * rows[i] for i, j in quad], [norm[i][j] for i, j in quad])
        for k in range(n):      # the cut straw at the eaves, and the brown underside
            top = [grid[0][k + 1], grid[0][k]]
            foot = [p * [0.955, 1, 0.945] - [0, 1.45 + 0.12 * math.sin(p[0] * 2.1 + p[2] * 1.7), 0] for p in top]
            inner = [np.array([np.clip(p[0], -W, W) * 0.98, p[1] - 0.2, np.clip(p[2], -D, D) * 0.98]) for p in top]
            s = [along(p, side) for p in top]
            cut = [1 - abs((v / (n / 4)) % 2 - 1) for v in (k + 1, k)]      # the strip twice there and back along a side
            m.face(FRINGE, [foot[0], foot[1], top[1], top[0]], [(cut[0], 0.98), (cut[1], 0.98), (cut[1], 0.02), (cut[0], 0.02)], [0.95, 0.95, 1.1, 1.1])
            m.face(BROWN, [inner[0], inner[1], foot[1], foot[0]], [(0.2, s[0]), (0.2, s[1]), (0.9, s[1]), (0.9, s[0])], [0.45, 0.45, 0.8, 0.8])
    # the ridge tiles, sagging with it
    n = 7
    half = [(-1.25, -0.95), (-0.72, 0.12), (0.0, 0.5), (0.72, 0.12), (1.25, -0.95)]

    def cap(k, c):
        x = (2 * k / n - 1) * (RIDGE_A + 0.5)
        z, y = half[c]
        return np.array([x, RIDGE + y + 0.18 - 0.38 * (1 - (x / (RIDGE_A + 0.5)) ** 2) + jitter(k * 3.3 + c, 0.07), z])
    for k in range(n):
        for c in range(4):
            q = [(k, c), (k, c + 1), (k + 1, c + 1), (k + 1, c)]
            m.face(TILES, [cap(*v) for v in q], [(v[0] / n, v[1] / 4) for v in q])
    for k, way in ((0, -1), (n, 1)):
        m.face(TILES, [cap(k, c) for c in range(5)][::way], [(0.1, c / 4) for c in range(5)][::way], 0.8)


def local_ground(m, x, z):
    """The ground's height under a spot of the prop's own frame, in that frame."""
    p = m.world((x, 0, z))
    return ground_y(p[0], p[2]) - m.O[1]


def ramp(m):
    x = (DOORWAY[0] + DOORWAY[1]) / 2
    top, foot = np.array([x, FOOT + 0.05, -D - 0.5]), np.array([x - 0.2, 0, -D - 8.0])
    foot[1] = local_ground(m, foot[0], foot[2]) + 0.25
    way = unit(foot - top)
    for k, o in enumerate((-1.32, 0.0, 1.3)):
        s, e = top + [o, jitter(k + 3, 0.04), 0], foot + [o * 1.04, jitter(k, 0.05), 0] + way * jitter(k * 2.9 + 5, 0.4)
        m.timber(BOARD, [s, (s + e) / 2 + [0, -0.12, 0], e], 1.24, 0.34, seed=k + 110, length=15, across=True, tint=1.9 + jitter(k + 4, 0.2))
    for k in range(6):
        q = top + (foot - top) * ((k + 0.7) / 6.3) + [jitter(k + 8, 0.12), 0.2, 0]
        m.timber(BOARD, [q - [1.85, 0, jitter(k, 0.12)], q + [1.85, 0, jitter(k, 0.12)]], 0.42, 0.3, seed=k + 120, length=15, across=True, tint=1.5)


def nest_box(m):
    """The nest boxes on the side, under a board lid that lifts."""
    x0, x1, z0, z1, y0 = W - 0.2, W + 3.3, -3.4, 3.6, FOOT + 0.3
    hi, lo = 6.0, 4.9
    tops = {x0: hi, x1: lo}
    boards(m, (x1, z1), (x1, z0), y0, lo, 21)
    for z, a, b, seed in ((z0, x1, x0, 22), (z1, x0, x1, 23)):
        s = rand(seed) * 0.8
        m.face(PLANKS, [(a, y0, z), (b, y0, z), (b, tops[b], z), (a, tops[a], z)],
               [(s, 0.9), (s + 0.12, 0.9), (s + 0.12, 0.9 - (tops[b] - y0) / 10.5), (s, 0.9 - (tops[a] - y0) / 10.5)], 1.5)
    m.face(PLANKS, [(x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)], [(0.1, 0.1), (0.3, 0.1), (0.3, 0.6), (0.1, 0.6)], 0.6)
    n, drop = 6, unit([x1 - x0, lo - hi, 0])
    each = (z1 - z0 + 0.7) / n
    for k in range(n):
        a = np.array([x0 - 0.1, hi + 0.22 + jitter(k + 31, 0.05), z0 - 0.35 + each * (k + 0.5)])
        m.timber(BOARD, [a, a + drop * (4.2 + jitter(k + 37, 0.2))], each * 0.97, 0.3, seed=k + 130, length=15, across=True, tint=1.5 + jitter(k + 41, 0.15))
    for z in (z0 + 0.4, z1 - 0.4):
        m.timber(BEAM, [(x1 - 0.4, local_ground(m, x1 - 0.4, z) - 1, z), (x1 - 0.4, y0 + 0.3, z)], 0.85, 0.85, up=(0, 0, 1), seed=z + 140, length=28, tint=1.45)


# --- what lies about ------------------------------------------------------------------------------------------------

def trough(m):
    """A hollowed log on two short cross logs, with grain in it."""
    x, z = TROUGH
    m.at(x, ground_y(x, z), z, 0.5)
    L, R, n, y = 4.6, 1.35, 8, 1.75
    for sx in (-1, 1):
        g = local_ground(m, sx * 2.9, 0) + 0.35
        m.tube(BARK, [(sx * 2.9, g, -2.1), (sx * 2.9 + 0.15, g, 2.0)], [0.62, 0.56], sides=7, up=(0, 1, 0), length=12)
        for a, w in (((sx * 2.9, g, -2.1), -0.02), ((sx * 2.9 + 0.15, g, 2.0), 0.02)):
            m.tube(PALE, [a, (a[0], a[1], a[2] + w)], [0.6, 0.02], sides=7, up=(0, 1, 0), grain='t', length=8)

    def rim(r, k, sx):
        a = math.pi * k / n
        return np.array([sx * L, y - r * math.sin(a), r * math.cos(a)])
    inside = R * 0.74
    for k in range(n):
        s0, s1 = k / n, (k + 1) / n
        m.face(BARK, [rim(R, k + 1, -1), rim(R, k + 1, 1), rim(R, k, 1), rim(R, k, -1)], [(0.1, s1), (0.9, s1), (0.9, s0), (0.1, s0)])
        m.face(PALE, [rim(inside, k, -0.93), rim(inside, k, 0.93), rim(inside, k + 1, 0.93), rim(inside, k + 1, -0.93)], [(s0, 0), (s0, 0.9), (s1, 0.9), (s1, 0)], 0.7)
        for sx in (-1, 1):   # its sawn ends, and the hollow's
            st = [(0.1 + 0.8 * s0, 0.1), (0.1 + 0.8 * s1, 0.1), (0.5, 0.2)]
            q = [rim(R, k, sx), rim(R, k + 1, sx), np.array([sx * L, y, 0])]
            m.face(PALE, q[::sx], st[::sx], 0.85)
            q = [rim(inside, k, sx * 0.93), rim(inside, k + 1, sx * 0.93), np.array([sx * L * 0.93, y, 0])]
            m.face(PALE, q[::-sx], st[::-sx], 0.6)
    for s in (-1, 1):        # the flat of its rim
        q = [(s * L, y, R), (s * L, y, -R), (s * L * 0.93, y, -R), (s * L * 0.93, y, R)]
        m.face(PALE, q[::s], [(0, 0), (1, 0), (1, 0.05), (0, 0.05)], 0.95)
        q = [(-L * 0.93, y, s * R), (L * 0.93, y, s * R), (L * 0.93, y, s * inside), (-L * 0.93, y, s * inside)]
        m.face(PALE, q[::s], [(0, 0), (0, 0.9), (0.2, 0.9), (0.2, 0)][::s], 0.95)
    for k in range(6):       # grain, higher along its middle
        a, b = -L * 0.92 + 1.84 * L * k / 6, -L * 0.92 + 1.84 * L * (k + 1) / 6
        h0, h1 = [y - 0.5 + jitter(v * 3.1 + 2, 0.1) for v in (k, k + 1)]
        s0, s1 = k % 2, (k + 1) % 2
        m.face(GRAIN, [(a, h0, 0.88), (b, h1, 0.88), (b, h1 + 0.12, 0), (a, h0 + 0.12, 0)], [(s0, 0), (s1, 0), (s1, 0.5), (s0, 0.5)])
        m.face(GRAIN, [(a, h0 + 0.12, 0), (b, h1 + 0.12, 0), (b, h1, -0.88), (a, h0, -0.88)], [(s0, 0.5), (s1, 0.5), (s1, 1), (s0, 1)])
    m.at()


def tub(m):
    """A low staved tub of water."""
    x, z = TUB
    m.at(x, ground_y(x, z) + 0.1, z, 0.4)
    n, high = 12, 2.5

    def rim(k, r, y):
        a = 2 * math.pi * k / n
        return np.array([r * math.cos(a), y, r * math.sin(a)])
    for k in range(n):
        s0, s1 = [1 - abs(((v / 4) % 2) - 1) for v in (k, k + 1)]
        around = [rim(k + 1, 1, 0), rim(k, 1, 0), rim(k, 1, 0), rim(k + 1, 1, 0)]
        for (r0, y0, t0), (r1, y1, t1) in (((2.1, -0.6, 1.0), (2.25, 0.9, 0.62)), ((2.25, 0.9, 0.62), (2.4, high, 0.12))):
            m.face(STAVES, [rim(k + 1, r0, y0), rim(k, r0, y0), rim(k, r1, y1), rim(k + 1, r1, y1)], [(s1, t0), (s0, t0), (s0, t1), (s1, t1)], 1.15, around)
        m.face(STAVES, [rim(k + 1, 2.4, high), rim(k, 2.4, high), rim(k, 2.08, high), rim(k + 1, 2.08, high)], [(s1, 0.1), (s0, 0.1), (s0, 0.02), (s1, 0.02)], 1.35)
        m.face(STAVES, [rim(k, 2.08, high), rim(k, 2.02, 1.5), rim(k + 1, 2.02, 1.5), rim(k + 1, 2.08, high)], [(s0, 0.1), (s0, 0.4), (s1, 0.4), (s1, 0.1)], 0.7)
    ring = [rim(k, 2.05, 1.8) for k in range(n)][::-1]
    m.face(WATER, ring, [(0.5 + p[0] / 4.4, 0.5 + p[2] / 4.4) for p in ring], 1.2)
    m.at()


def sack(m):
    """A sack of grain slumped by the hen house, its neck tied."""
    x, z = SACK_AT
    m.at(x, ground_y(x, z), z, 0.9)
    line = [(0, -0.3, 0), (0, 0.35, 0), (0.05, 1.4, 0.24), (0.12, 2.7, 0.6), (0.2, 3.7, 0.96), (0.26, 4.2, 1.08), (0.36, 4.9, 1.2)]
    m.tube(SACK, line, [1.35, 1.75, 1.9, 1.7, 1.0, 0.42, 0.85], sides=9, up=(1, 0, 0), grain='t', repeat=2, flat=(1.0, 0.8), tint=[0.85, 0.9, 1, 1, 1, 0.75, 1])
    m.at()


def straws(m, x, z, reach, count, seed, size=2.6):
    """Loose straws strewn round a spot, flat on the dirt."""
    for k in range(count):
        a, r = 2 * math.pi * rand(seed + k * 1.31), reach * math.sqrt(rand(seed + k * 2.17))
        cx, cz = x + r * math.cos(a), z + r * math.sin(a)
        turn, half = math.pi * rand(seed + k * 3.3), size * (0.35 + 0.4 * rand(seed + k * 0.77))
        dx, dz = math.cos(turn) * half, math.sin(turn) * half
        w = np.array([-math.sin(turn), 0, math.cos(turn)]) * 0.11
        a, b = [on_ground(cx + s * dx, cz + s * dz, DIRT_LIFT + 0.16 + 0.18 * rand(seed + k + s)) for s in (-1, 1)]
        t = 0.1 + 0.7 * rand(seed + k * 4.1)
        m.face(THATCH, [a + w, b + w * 0.6, b - w * 0.6, a - w], [(t + 0.02, 0.55), (t + 0.02, 0.7), (t, 0.7), (t, 0.55)], 1.1, [(0, 1, 0)] * 4)


def heap(m, x, z, r, high, seed, nest=False):
    """A heap of straw with its ends sticking out; or a nest: a ring of it with eggs in its hollow."""
    m.at(x, ground_y(x, z) + DIRT_LIFT, z)
    n = 11
    prof = [(1.0, -0.4), (0.96, 0.25), (0.72, high * 0.85), (0.42, high * 0.45), (0.0, high * 0.35)] if nest else \
           [(1.0, -0.4), (0.92, 0.22 * high), (0.68, 0.62 * high), (0.36, 0.92 * high), (0.0, high)]

    def at(k, j):
        k %= n
        a, (q, y) = 2 * math.pi * k / n, prof[j]
        w = q * r * (1 + jitter(seed + k * 2.1 + j * 0.7, 0.13))
        return np.array([w * math.cos(a), y + (jitter(seed + k * 1.3 + j, 0.12 * high) if 0 < j < 4 else 0), 0.85 * w * math.sin(a)])
    for k in range(n):
        s0, s1 = [(1 - abs(((v / n * 4) % 2) - 1)) * 0.3 + 0.1 for v in (k, k + 1)]
        for j in range(4):
            q = [at(k + 1, j), at(k, j), at(k, j + 1), at(k + 1, j + 1)]
            st = [(s1, 0.9 - j * 0.1), (s0, 0.9 - j * 0.1), (s0, 0.8 - j * 0.1), (s1, 0.8 - j * 0.1)]
            m.face(THATCH, q[:3] if j == 3 else q, st[:3] if j == 3 else st, 1.2)
    for k in range(18 if nest else 44):   # the ends that stick out
        a = 2 * math.pi * rand(seed + k * 1.9)
        out = np.array([math.cos(a), 0, 0.85 * math.sin(a)])
        q = 0.55 + 0.4 * rand(seed + k * 2.7)
        base = out * r * q + [0, high * (1.02 - q) * (1.4 if nest else 0.9), 0]
        tip = base + out * (0.9 + 0.8 * rand(seed + k)) + [jitter(seed + k * 3, 0.5), 0.25 + jitter(seed + k * 4, 0.35), jitter(seed + k * 5, 0.5)]
        side = np.cross(out, [0, 1, 0]) * 0.2
        t = 0.1 + 0.7 * rand(seed + k * 4.1)
        q, st = [base + side, base - side, tip], [(t + 0.04, 0.5), (t, 0.5), (t + 0.02, 0.62)]
        m.face(THATCH, q, st, 1.1, [(0, 1, 0)] * 3)
        m.face(THATCH, q[::-1], st[::-1], 0.8, [(0, 1, 0)] * 3)
    if nest:
        for k, (ex, ez) in enumerate(((-0.42, 0.1), (0.36, 0.28), (0.08, -0.42))):
            c, d = np.array([ex, high * 0.45 + 0.28, ez]), unit([math.cos(k * 2.0), 0.3, math.sin(k * 2.0)])
            m.tube(CREAM, [c + d * v for v in (-0.46, -0.36, -0.1, 0.2, 0.42, 0.52)], [0.02, 0.2, 0.33, 0.3, 0.15, 0.02], sides=7, up=(0, 1, 0.1), tint=1.12)
    m.at()


def wheel(cut, solid):
    """An old cart wheel leaning on the fence inside: its picture front and back, and a rim between."""
    a, b = post_at(WHEEL, 0), post_at(WHEEL + 1, 0)
    along = unit([b[0] - a[0], 0, b[2] - a[2]])
    inward = np.cross(along, [0, 1, 0])
    inward = inward if inward @ ([167, 0, 730] - a) > 0 else -inward
    r = 4.0
    foot = (a + b) / 2 + inward * 3.1
    foot[1] = ground_y(foot[0], foot[2]) + 0.15
    up = unit([0, 1, 0] - inward * 0.32)
    front = np.cross(along, up)
    front = front if front @ inward > 0 else -front
    c = foot + up * r
    for o, shade in ((0.28, 0.95), (-0.28, 0.57)):
        q = [c + (along * s + up * t) * r + front * o for s, t in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
        cut.face(SPOKES, q, [(0, 1), (1, 1), (1, 0), (0, 0)], shade, [front + [0, 0.3, 0]] * 4)
    for k in range(8):
        (p0, p1) = [c + (along * math.cos(t) + up * math.sin(t)) * r * 0.985 for t in (math.pi * (2 * k + 1) / 8, math.pi * (2 * k + 3) / 8)]
        q = [p0 + front * 0.28, p1 + front * 0.28, p1 - front * 0.28, p0 - front * 0.28]
        out = (p0 + p1) / 2 - c
        solid.face(RAIL, q if np.cross(q[1] - q[0], q[2] - q[0]) @ out > 0 else q[::-1], [(0.1, 0.2), (0.3, 0.2), (0.3, 0.8), (0.1, 0.8)], 0.9)


def dirt_alpha():
    """The dirt picture's alpha, by the town's texture lists."""
    from PIL import Image
    base = os.path.join(DATA, 'textures', 'gedit', 'e01')
    for path in sorted(glob.glob(os.path.join(base, 'e01b*_img*.json'))):
        for e in json.load(open(path))['entries']:
            if e['name'] == DIRT[0]:
                return np.asarray(Image.open(os.path.join(base, e['pictures'][0]['levels'][0])).convert('RGBA').getchannel('A'))
    raise SystemExit('no ' + DIRT[0] + ' under ' + base)


def dirt_patch(m, alpha, cx, cz, wide, deep, turn, lift):
    """The roads' round patch of dirt laid over the meadow: its ragged edge is the picture's own. Cells of one grid,
    so two patches' faces lie parallel; those with nothing painted are left out."""
    c, s = math.cos(turn), math.sin(turn)
    step, size = 3.0, max(wide, deep) * 0.75   # (Modern Grass takes no more than 1024 flat faces as lying on the grass)
    high, broad = alpha.shape

    def uv(x, z):
        dx, dz = x - cx, z - cz
        return (c * dx + s * dz) / wide + 0.5, (-s * dx + c * dz) / deep + 0.5
    for k in range(math.floor((cz - size) / step), math.ceil((cz + size) / step)):
        for i in range(math.floor((cx - size) / step), math.ceil((cx + size) / step)):
            q = [(i * step, k * step), (i * step, (k + 1) * step), ((i + 1) * step, (k + 1) * step), ((i + 1) * step, k * step)]
            st = [uv(*p) for p in q]
            if min(map(min, st)) < 0 or max(map(max, st)) > 1:
                continue
            us, vs = [int(v[0] * (broad - 1)) for v in st], [int(v[1] * (high - 1)) for v in st]
            if alpha[min(vs):max(vs) + 1, min(us):max(us) + 1].max() >= 100:
                m.face(DIRT, [on_ground(*p, lift) for p in q], st, [worn(*p) for p in q])


def coop_spot(x, z):
    """A spot in the hen house's frame, in the town's (x, z)."""
    c, s = math.cos(COOP_TURN), math.sin(COOP_TURN)
    return COOP[0] + c * x + s * z, COOP[1] - s * x + c * z


def worn(x, z):
    """The dirt's colour: dry and pale along the path the birds walk, dark and damp by the tub."""
    path = [((POSTS[GATE][0] + POSTS[GATE + 1][0]) / 2, 700.0), (158.0, 716.0), coop_spot(-3.2, -15.0), coop_spot(-3.2, -12.0)]
    p = np.array([x, z])
    near = 1e9
    for a, b in zip(path, path[1:]):
        a, b = np.array(a), np.array(b)
        t = np.clip((p - a) @ (b - a) / ((b - a) @ (b - a)), 0, 1)
        near = min(near, np.linalg.norm(a + (b - a) * t - p))
    v = 0.80 + 0.14 * math.exp(-(near / 5.5) ** 2) + 0.05 * math.sin(x * 0.23 + 1.3) * math.cos(z * 0.19 - 0.4)
    v -= 0.22 * math.exp(-(np.linalg.norm(p - TUB) / 4.2) ** 2) + 0.10 * math.exp(-(np.linalg.norm(p - TROUGH) / 6.0) ** 2)
    return np.array([v, v * 0.97, v * 0.90])


def build():
    solid, cut = Mesh(), Mesh()
    fence(solid)
    gate(solid)
    coop(solid)
    trough(solid)
    tub(solid)
    sack(solid)
    heap(solid, *coop_spot(-11.6, 3.5), 3.0, 2.2, 5)
    heap(solid, *coop_spot(-12.6, -2.6), 1.5, 0.75, 9, nest=True)
    straws(solid, *coop_spot(-3.2, -13.0), 6.5, 70, 100)
    straws(solid, *coop_spot(-11.8, 0.5), 6.0, 45, 300)
    straws(solid, *TROUGH, 6.0, 25, 500)
    wheel(cut, solid)
    gx = (POSTS[GATE][0] + POSTS[GATE + 1][0]) / 2
    alpha = dirt_alpha()
    dirt_patch(cut, alpha, 166.5, 730.4, 99, 84, 0.25, DIRT_LIFT)
    dirt_patch(cut, alpha, gx - 1.0, 698.5, 25, 33, 2.1, DIRT_LIFT + 0.1)
    shade(solid, cut)

    xs, zs = [p[0] for p in POSTS], [p[1] for p in POSTS]
    foot = coop_spot(-3.4, -D - 9.6)
    wx = (post_at(WHEEL, 0) + post_at(WHEEL + 1, 0)) / 2
    # what the birds walk round: x, z, radius of each
    blocks = [(*coop_spot(-4.0, 0.2), 7.4), (*coop_spot(5.2, 0.2), 8.2), (*coop_spot(-3.2, -9.5), 3.4), (*TROUGH, 4.6), (*TUB, 2.9), (*SACK_AT, 2.3),
              (*coop_spot(-11.6, 3.5), 3.6), (*coop_spot(-12.6, -2.6), 2.2), (gx - 7.2, 707.5, 4.6), (wx[0] - 3, wx[2], 3.6)]
    spots = {'pen': [min(xs), min(zs), max(xs), max(zs)], 'outline': [v for p in POSTS for v in p], 'blocks': [v for b in blocks for v in b],
             'perch': post_at(0, CROW_H).tolist(), 'ramp_foot': [foot[0], ground_y(*foot) + DIRT_LIFT, foot[1]]}
    # the ground's height inside the pen, for farmyard.cpp: [x0, z0, step, nx, nz, then nz rows of nx heights]
    step, x0, z0 = 4.0, min(xs), min(zs)
    nx, nz = int((max(xs) - x0) / step) + 2, int((max(zs) - z0) / step) + 2
    spots['ground'] = [x0, z0, step, nx, nz] + [ground_y(x0 + i * step, z0 + k * step) + DIRT_LIFT for k in range(nz) for i in range(nx)]
    return [(SOLID, solid), (CUT, cut)], spots


def shade(solid, cut):
    """Bakes how open the sky is into the colours, so things sit on the ground and in their corners. An upright face sees
    the ground in half its view however clear it stands: that much counts as open."""
    tris = np.concatenate([np.asarray(p['P'])[np.asarray(p['T'])] for p in solid.parts.values()])
    dirt = cut.parts[DIRT[0]]
    flat = np.asarray(dirt['P'])[np.asarray(dirt['T'])]
    for m in (solid, cut):
        for p in m.parts.values():
            lit = box_shade(p['P'], p['N'], tris if p is dirt else np.concatenate([tris, flat]))
            lit = np.clip(lit / (0.70 + 0.30 * np.clip(np.asarray(p['N'])[:, 1], 0, 1)), 0, 1)
            p['C'] = np.asarray(p['C']) * (0.34 + 0.66 * lit ** 1.2)[:, None]


def write(objects, spots, out_dir):
    blob = bytearray()
    accessors, views, meshes, materials = [], [], [], []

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

    for (name, _), m in objects:
        prims = []
        for picture, p in m.parts.items():
            P = (np.asarray(p['P'], np.float64) - PART).astype(np.float32)  # the scene's own space
            C = np.hstack([np.clip(np.asarray(p['C'], np.float32), 0, 2), np.ones((len(P), 1), np.float32)])
            materials.append({'name': picture, 'pbrMetallicRoughness': {'baseColorFactor': [1, 1, 1, 1], 'metallicFactor': 0}})
            prims.append({'attributes': {'POSITION': add(P, 5126, 'VEC3', 34962, True), 'NORMAL': add(np.asarray(p['N'], np.float32), 5126, 'VEC3', 34962),
                                         'TEXCOORD_0': add(np.asarray(p['UV'], np.float32), 5126, 'VEC2', 34962),
                                         'COLOR_0': add(C, 5126, 'VEC4', 34962)},
                          'indices': add(np.asarray(p['T'], np.uint32).reshape(-1), 5125, 'SCALAR', 34963), 'material': len(materials) - 1})
        meshes.append({'name': name, 'primitives': prims})
    base = f'scene.scn.offset_{SCENE}.mod.gltf'
    doc = {'asset': {'version': '2.0', 'generator': 'Norune Farmyard make_pen.py'},
           'scene': 0, 'scenes': [{'nodes': list(range(len(meshes)))}], 'nodes': [{'name': v['name'], 'mesh': k} for k, v in enumerate(meshes)],
           'meshes': meshes, 'materials': materials,
           'accessors': accessors, 'bufferViews': views, 'buffers': [{'uri': base + '.bin', 'byteLength': len(blob)}]}
    os.makedirs(out_dir, exist_ok=True)
    put(os.path.join(out_dir, base + '.bin'), bytes(blob))
    put(os.path.join(out_dir, base), json.dumps(doc, indent=1).encode())
    add_doc = {'version': 1, 'objects': [{'scene': SCENE, 'copy': copy, 'name': name, 'mesh': name,
                                          'matrix': [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]} for (name, copy), _ in objects]}
    put(os.path.join(out_dir, 'scene.scn.add.json'), json.dumps(add_doc, indent=1).encode())
    put(os.path.join(out_dir, 'farmyard.pen.json'), json.dumps({k: [round(float(v), 2) for v in s] for k, s in spots.items()}, indent=1).encode())
    return count(objects)


def count(objects):
    return {name: sum(len(p['T']) for p in m.parts.values()) for (name, _), m in objects}


def put(path, data):
    """A new file in place of the old (the deployed folders hard-link the mod's files: never write one in place)."""
    tmp = path + '.new'
    with open(tmp, 'wb') as f:
        f.write(data)
    os.replace(tmp, path)


def pieces(p):
    """The widths (in x, z) of the pieces a picture's triangles make where they share corners, as the Modern Movement mod
    splits them (to 0.05)."""
    ids = {}
    key = [ids.setdefault(tuple(np.round(q * 20).astype(int)), len(ids)) for q in np.asarray(p['P'])]
    root = list(range(len(ids)))

    def find(a):
        while root[a] != a:
            root[a] = root[root[a]]
            a = root[a]
        return a
    for a, b, c in p['T']:
        root[find(key[a])] = find(key[b])
        root[find(key[b])] = find(key[c])
    out = {}
    for q, k in zip(np.asarray(p['P']), key):
        out.setdefault(find(k), []).append(q)
    return [np.ptp(np.asarray(v), axis=0)[[0, 2]].max() for v in out.values()]


def check():
    objects, spots = build()
    points = []
    for (name, _), m in objects:
        for picture, p in m.parts.items():
            P, N, T, uv, C = (np.asarray(p[k]) for k in ('P', 'N', 'T', 'UV', 'C'))
            assert len(P) == len(N) == len(uv) == len(C) and T.max() < len(P), picture
            assert np.isfinite(P).all() and np.isfinite(C).all() and np.allclose(np.linalg.norm(N, axis=1), 1, atol=1e-3), picture
            assert uv.min() >= -1e-6 and uv.max() <= 1 + 1e-6, picture
            points.append(P)
    P = np.concatenate(points)
    x0, z0, x1, z1 = spots['pen']
    assert P[:, 0].min() > x0 - 14 and P[:, 0].max() < x1 + 10 and P[:, 2].min() > z0 - 20 and P[:, 2].max() < z1 + 8, 'stays by the pen'
    wide = max(pieces(objects[0][1].parts[RAIL[0]]))   # one piece, so Toan can't walk through it; that mod's widest prop is 100
    assert 60 < wide < 100, f'the fence is one piece ({wide:.0f} wide)'
    assert len(objects[1][1].parts[DIRT[0]]['T']) <= 1000, 'few enough faces for the Modern Grass mod to clear the grass under'
    foot = spots['ramp_foot']
    assert all(math.hypot(foot[0] - x, foot[2] - z) > r for x, z, r in np.reshape(spots['blocks'], (-1, 3))), 'the ramp foot is open ground'
    print('make_pen: ok,', count(objects), 'triangles')


if __name__ == '__main__':
    if sys.argv[1:] == ['--check']:
        check()
    else:
        mod = sys.argv[1] if len(sys.argv) > 1 else MOD
        out = os.path.join(mod, 'data', 'gedit', 'e01')
        print(write(*build(), out), '->', out)
