"""Queens' ground, its stones and pictures, and the bodies make_queens.py builds its outside from."""
import glob
import json
import math
import os
import sys

import numpy as np

from region import Region, Style, clip, fractal, mix, picture_list, ring, rnd, smooth, square

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = sys.argv[1]
OUT = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, '..', 'data')
PI = math.pi

# ---- the ground -----------------------------------------------------------------------------------------------------
# Open World's land about Queens (its heights, the coast's distance and the road's, every 50 units from -3500, -4000), so that the
# country is the same with that mod and without it. Within the city its values mean nothing: there the nearest outside count.

N, STEP, X0, Z0 = 161, 50.0, -3500.0, -4000.0
land = np.fromfile(os.path.join(HERE, 'queens_land.bin'), '<f4').reshape(N, N, 3)
GX, GZ = np.meshgrid(X0 + STEP * np.arange(N), Z0 + STEP * np.arange(N))
SEA = -20.0

# where the land makes room: x, z, half length, half width, turn, height, blend, kind (0 level, 1 no higher, 2 no lower)
TREES = 4000.0  # kind 1 at this height: only the trees go
SHAPE = [
    (3000, 200, 420, 350, 0, 436, 110, 1), (3000, 200, 640, 560, 0, TREES, 120, 1),     # the palace
    (1965, 490, 190, 165, 0, 187, 110, 0), (1965, 490, 300, 260, 0, TREES, 60, 1),      # the inn
    (1750, 130, 110, 200, 0, 172, 50, 0), (1800, 60, 300, 260, 0, TREES, 60, 1),        # before the gate
    (1570, -260, 90, 80, 0, 162, 70, 0),                                                # the water house
    (2110, -420, 220, 330, 0, TREES, 60, 1),                                            # the old quarter
    (-735, -1480, 185, 350, 0, 14, 45, 2), (-700, -1450, 240, 320, 0, TREES, 60, 1),                                           # the fishermen's
    (950, 1660, 620, 260, 0, TREES, 60, 1), (430, 2080, 300, 220, 0, TREES, 60, 1),     # the gardens, the tombs
    (2050, -900, 880, 60, math.atan2(-1320, 1010), TREES, 60, 1),                       # along the aqueduct
    (1300, -620, 330, 480, 0, TREES, 60, 1),
    (250, 150, 1350, 1240, 0, TREES, 60, 1), (-880, -2110, 90, 90, 0, TREES, 60, 1),    # within the walls, the beacon
    (-550, 300, 90, 130, 0, -60, 30, 1),                                                # a hole in the dock street it rose through
]


def town(x, z, grow=0.0):  # within the walls, the docks or the gate's forecourt
    g = grow
    return (((x > -1300 - g) & (x < 1000 + g) & (z > -1100 - g) & (z < 1400 + g)) | ((x > 900) & (x < 1600 + g) & (z > -150 - g) & (z < 1400 + g)) |
            ((x > 1500) & (x < 1760 + g) & (z > -60 - g) & (z < 340 + g)))


height = land[..., 0].astype(float).copy()
_lost = town(GX, GZ, 60.0) & (GX > -900)
_known = np.argwhere(~_lost)
for _k, _i in np.argwhere(_lost):
    _far = np.abs(_known - (_k, _i)).astype(float)
    _near = _known[np.argmin(_far[:, 0] ** 2 + _far[:, 1] ** 2)]
    height[_k, _i] = height[_near[0], _near[1]]


def shaped(x, z, h):  # as world_restoration.cpp's Shape
    for px, pz, length, width, turn, top, blend, kind in SHAPE:
        dx, dz = x - px, z - pz
        along, across = np.abs(dx * math.cos(turn) + dz * math.sin(turn)), np.abs(dz * math.cos(turn) - dx * math.sin(turn))
        much = 1 - smooth(0, blend, np.hypot(np.maximum(along - length, 0), np.maximum(across - width, 0)))
        use = (kind == 0) | ((kind == 1) & (h > top)) | ((kind == 2) & (h < top))
        h = np.where(use, h + (top - h) * much, h)
    return h


height = shaped(GX, GZ, height)


def G(x, z):
    fx, fz = min(max((x - X0) / STEP, 0), N - 1.001), min(max((z - Z0) / STEP, 0), N - 1.001)
    i, k = int(fx), int(fz)
    u, v = fx - i, fz - k
    p, q, r, s = height[k, i], height[k, i + 1], height[k + 1, i], height[k + 1, i + 1]
    return float(p + (q - p) * u + (r - p) * v if u + v <= 1 else s + (r - s) * (1 - u) + (q - s) * (1 - v))


def grid(x, z, what):  # of the land's record, at the square of (x, z)
    return float(land[int((z - Z0) / STEP), int((x - X0) / STEP), what])


# ---- what it is made of ----------------------------------------------------------------------------------------------

pictures = {**picture_list(DATA, 'e04'), **picture_list(DATA, 'e03')}
pictures['e01b01'] = picture_list(DATA, 'e01')['e01b01']
pictures['s50rock'] = 'textures/gedit/s50/' + os.path.basename(sorted(glob.glob(os.path.join(DATA, 'textures/gedit/s50/s50b01_img*_2.png')))[0])
pictures.update({k: v for k, v in picture_list(DATA, 's09').items() if k in ('s0902', 's0907', 's0908', 's0910', 's0911', 's0912', 's0913', 's0919')})  # the harbour's steps, green and shop
R = Region(G, pictures)

WHITE = (1.0, 0.985, 0.95)
OLD = (0.86, 0.80, 0.70)   # stone nobody has whitened for a hundred years
PLAIN, WORN, PATCH, FOOT = (.53, .57, .97, .97), (.02, .57, .46, .97), (.02, .02, .45, .40), (.515, .01, .95, .48)
plaster = Style('e03b01', [PLAIN, WORN, PATCH], 112, 104, foot=FOOT, tint=WHITE, odds=[.56, .26, .18])
smooth_plaster = Style('e03b01', [PLAIN], 112, 104, tint=WHITE)
old_plaster = Style('e03b01', [PATCH, WORN, PLAIN], 112, 104, foot=FOOT, tint=OLD, odds=[.4, .35, .25])
ashlar = Style('e03b06', [(.005, .13, .245, .99)], 44, 150, tint=(.95, .92, .85))
ledge = Style('e03b01', [(.01, .505, .49, .538)], 92, 10, tint=(.92, .9, .85))
brick = Style('e03b02', [(0, 0, 1, 1)], 110, 110, tint=(.95, .92, .87))
old_brick = brick.tinted((.80, .72, .62))
mason = Style('e03t13', [(.51, .02, .99, .48)], 100, 90, tint=(.98, .93, .84))
courses = Style('e03t13', [(.01, .51, .49, .99)], 120, 120, tint=(.98, .92, .82))
rough = Style('e03t13', [(.01, .06, .49, .49)], 70, 60, tint=(.95, .9, .82))
banded = Style('e03t12', [(.01, .01, .55, .49)], 130, 110, tint=(1.0, .95, .9))
pave = Style('e03b05', [(0, 0, 1, 1)], 80, 80, tint=(.98, .95, .88))
sandy = Style('e03b03', [(0, 0, 1, 1)], 130, 130, tint=(1.0, .95, .85))
mossy = Style('e03b09', [(0, .02, 1, .96)], 110, 90, foot=(0, .02, 1, .96), tint=(1.0, .98, .9))
planks = Style('e03b08', [(0, 0, .5, .49)], 60, 60, tint=(1.25, 1.1, .95))
pale_wood = Style('e03b06', [(.51, .76, .99, .99)], 60, 24, tint=(.8, .74, .66))
grey_wood = Style('e03t13', [(.51, .51, .74, .99)], 34, 80, tint=(1.1, 1.0, .9))
straw = Style('e03b08', [(.5, 0, 1, .48)], 70, 60, tint=(1.0, .95, .85))
iron = planks.tinted((.42, .38, .36))
stone = Style('e03b06', [(.005, .13, .245, .99)], 30, 100, tint=(.95, .92, .85))
sea_rock = Style('s50rock', [(0, 0, .5, .5), (.5, .5, 1, 1)], 60, 60, tint=(.80, .76, .70))
crate = Style('e03b08', [(.0, .5, .25, .75)], 16, 18)
grass = Style('e03b06', [(.28, .555, .47, .715)], 34, 34, tint=(1.15, 1.2, .9))
DARK_WINDOW, LIT_WINDOW = ('e03t02', (.515, .385, .68, .555)), ('e03t02', (.515, .2, .68, .36))
DOOR, OGIVE = ('e03t02', (.325, .66, .485, .965)), ('e03t12', (.775, .30, .975, .0))  # the pointed window hangs upside down there


def worn(p):  # the domes: what the glaze has left of its blue
    blue = float(smooth(.42, .6, fractal(p[0] / 55 + p[1] / 70, p[2] / 55 - p[1] / 60, 9)))
    return mix((.92, .78, .60), (.52, .74, .78), blue)


def own(*names, without=None, folder='e03'):
    """Objects of the town's own, or of another folder (all from the first model that has every one), as (picture, points, normals, uvs, triangles)."""
    for path in sorted(glob.glob(os.path.join(DATA, 'gedit', folder, 'scene.scn.offset_*.gltf'))):
        g = json.load(open(path, encoding='utf-8'))
        nodes = [node for node in g['nodes'] if node.get('name') in names and 'mesh' in node]
        if {node['name'] for node in nodes} != set(names) or 'materials' not in g:  # (or the ground one walks on)
            continue
        above = {c: k for k, node in enumerate(g['nodes']) for c in node.get('children', ())}
        for node in nodes:
            k, world = g['nodes'].index(node), np.eye(4)
            while k is not None:
                world, k = np.reshape(g['nodes'][k].get('matrix', np.eye(4)), (4, 4)).T @ world, above.get(k)
            raw = open(os.path.join(os.path.dirname(path), g['buffers'][0]['uri']), 'rb').read()

            def read(index):
                a = g['accessors'][index]
                v = g['bufferViews'][a['bufferView']]
                kind = np.dtype({5126: '<f4', 5125: '<u4', 5123: '<u2', 5121: 'u1'}[a['componentType']])
                wide = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3}[a['type']]
                at = v.get('byteOffset', 0) + a.get('byteOffset', 0)
                return np.ndarray((a['count'], wide), kind, raw, at, (v.get('byteStride', wide * kind.itemsize), kind.itemsize)).copy()

            for p in g['meshes'][node['mesh']]['primitives']:
                picture = g['materials'][p['material']]['name']
                if picture != without:
                    i = read(p['indices'])[:, 0].tolist() if 'indices' in p else range(g['accessors'][p['attributes']['POSITION']]['count'])
                    if p.get('mode', 4) == 5:  # a strip
                        t = [(i[k], i[k + 1 + k % 2], i[k + 2 - k % 2]) for k in range(len(i) - 2) if len({i[k], i[k + 1], i[k + 2]}) == 3]
                    else:
                        t = [tuple(i[k:k + 3]) for k in range(0, len(i), 3)]
                    at, n, uv = (read(p['attributes'][k]) for k in ('POSITION', 'NORMAL', 'TEXCOORD_0'))
                    n = n @ np.linalg.inv(world[:3, :3])
                    yield picture, at @ world[:3, :3].T + world[:3, 3], n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9), uv, t
        return


# ---- bodies ----------------------------------------------------------------------------------------------------------

def edges(outline):
    """Each side of an outline: its two ends, its length, the way along it and the way out of it."""
    n = len(outline)
    for k in range(n):
        a, b = np.array(outline[k], float), np.array(outline[(k + 1) % n], float)
        length = np.linalg.norm(b - a)
        way = (b - a) / length
        yield k, a, b, length, way, np.array([-way[1], way[0]])


def up3(p, y):
    return (p[0], y, p[1])


def frustum(low, y0, high, y1, style, seed=0, tint=None):
    n = len(low)
    for k in range(n):
        a, b, c, d = low[k], low[(k + 1) % n], high[(k + 1) % n], high[k]
        R.poly([up3(a, y0), up3(b, y0), up3(c, y1), up3(d, y1)], style, seed=(seed, k), tint=tint,
               normal=np.cross((b[0] - a[0], 0, b[1] - a[1]), (d[0] - a[0], y1 - y0, d[1] - a[1])))


def bar(p, q, half, style, tint=None, down=None):
    """A beam from p to q."""
    p, q = np.asarray(p, float), np.asarray(q, float)
    way = q - p
    way /= np.linalg.norm(way)
    side = np.cross(way, (0, 1, 0)) if abs(way[1]) < .95 else np.array([1.0, 0, 0])
    side /= np.linalg.norm(side)
    up = np.cross(side, way)
    side, up = side * half, up * (down or half)
    for a, b in ((side, up), (up, -side), (-side, -up), (-up, side)):
        R.poly([p + a + b, q + a + b, q + a - b, p + a - b], style, u_axis=way, normal=a, tint=tint)
    for end, sign in ((p, -1), (q, 1)):
        R.poly([end + side + up, end - side + up, end - side - up, end + side - up], style, normal=way * sign, tint=tint)


def parapet(a, b, ya, yb, seed=0, gone=0.1, deep=14.0, tint=WHITE, closed=True, gap=None):
    """Along a wall's outer edge from a to b (outside on the right), ya / yb the wall's top there: a ledge, a low wall, merlons. `gap`: where it is open, down to a sill."""
    a, b = np.asarray(a, float), np.asarray(b, float)
    length = np.linalg.norm(b - a)
    if length < 12:
        return
    way = (b - a) / length
    out = np.array([-way[1], way[0]])
    n3 = np.array([out[0], 0, out[1]])

    def at(s, o, y):
        p = a + way * s + out * o
        return (p[0], ya + (yb - ya) * s / length + y, p[1])

    def lump(s0, s1, o0, o1, y0, y1, style, seed2, ends=True):
        R.poly([at(s0, o1, y0), at(s1, o1, y0), at(s1, o1, y1), at(s0, o1, y1)], style, normal=n3, seed=seed2, tint=tint)
        R.poly([at(s1, o0, y0), at(s0, o0, y0), at(s0, o0, y1), at(s1, o0, y1)], style, normal=-n3, seed=seed2, tint=tint)
        R.poly([at(s0, o1, y1), at(s1, o1, y1), at(s1, o0, y1), at(s0, o0, y1)], style, normal=(0, 1, 0), tint=tint)
        if ends:
            for s, d in ((s0, -1), (s1, 1)):
                R.poly([at(s, o0, y0), at(s, o1, y0), at(s, o1, y1), at(s, o0, y1)], style, normal=(way[0] * d, 0, way[1] * d), tint=tint)

    lump(0, length, -2, 9, -22, -12, ledge, seed)
    if gap:
        lump(*gap, 4 - deep, 4, -14, -5.5, ashlar, seed, ends=False)
    for begin, end in ((0, gap[0]), (gap[1], length)) if gap else ((0, length),):
        lump(begin, end, 4 - deep, 4, -14, 20, smooth_plaster, seed, ends=closed or gap)
        count = max(1, round((end - begin) / 50))
        pitch = (end - begin) / count
        for k in range(count):
            luck = rnd(seed, 'merlon', k, round(a[0] + begin), round(a[1]))
            if luck >= gone:
                s0 = begin + pitch * (k + .5) - 14
                lump(s0, s0 + 28, 4 - deep, 4, 20, 20 + (22 if luck > gone * 1.8 else 9 + 8 * rnd(seed, k)), smooth_plaster, (seed, k))


def window(a, n, y, wide, high, picture=DARK_WINDOW, lit=None, frame=True):
    """A window (or a door) in a wall at a (x, z) facing n (x, z)."""
    s = (n[1], -n[0])  # rightwards for who looks at it
    w = wide / 2
    n3 = (n[0], 0, n[1])

    def c(o, u, v):
        return (a[0] + s[0] * u + n[0] * o, v, a[1] + s[1] * u + n[1] * o)

    R.quad(*picture, c(1.2, -w, y), c(1.2, w, y), c(1.2, w, y + high), c(1.2, -w, y + high), tint=(.9, .88, .85), normal=n3)
    kind = R.kind
    if frame:
        R.on('fine')
        for v0, v1 in ((y - 5, y), (y + high, y + high + 5)):
            u, o = w + 4, 5
            R.poly([c(o, -u, v0), c(o, u, v0), c(o, u, v1), c(o, -u, v1)], ledge, normal=n3)
            R.poly([c(0, -u, v1), c(0, u, v1), c(o, u, v1), c(o, -u, v1)], ledge, normal=(0, 1, 0))
            R.poly([c(0, -u, v0), c(0, u, v0), c(o, u, v0), c(o, -u, v0)], ledge, normal=(0, -1, 0))
    if lit is not None and rnd('lit', round(a[0]), round(a[1]), round(y)) < lit:
        R.on('night')
        R.dark = False
        R.quad(*LIT_WINDOW, c(2, -w, y), c(2, w, y), c(2, w, y + high), c(2, -w, y + high), normal=n3, tint=(1.25, 1.1, .9))
        R.dark = True
        R.halo(*c(6, 0, y + high / 2), 22)
    R.on(kind)


def lantern(x, y, z, size=34):
    """An iron basket of fire."""
    kind = R.kind
    R.on('fine')
    R.lathe(x, z, [(0, y - 9), (2, y - 8), (6.5, y - 1), (7.5, y + 3), (6, y + 3), (3, y - 2), (0, y - 2)], 8, iron)
    R.on('night')
    R.dark = False
    for c, s in ((5, 0), (0, 5)):
        R.quad('e03t02', (.33, .51, .48, .58), (x - c, y - 4, z - s), (x + c, y - 4, z + s), (x + c, y + 6, z + s), (x - c, y + 6, z - s), tint=(1.5, 1.2, .8))
    R.dark = True
    R.on(kind)
    R.halo(x, y, z, size)


ONION = [(1.0, 0), (1.14, .16), (1.2, .38), (1.12, .62), (.9, .86), (.6, 1.08), (.32, 1.28), (.14, 1.46), (.07, 1.7), (.07, 1.9), (.0, 2.0)]
BOWL = [(1.0, 0), (.985, .17), (.94, .34), (.866, .5), (.766, .643), (.643, .766), (.5, .866), (.342, .94), (.174, .985), (.06, 1.0), (.05, 1.1), (0, 1.14)]


def dome(x, z, y, r, high, shape=BOWL, sides=16, style=smooth_plaster, colour=None, keep=None, seed=0):
    R.lathe(x, z, [(r * a, y + high * b) for a, b in shape], sides, style, keep=keep, colour=colour, seed=seed)
    if keep is None:  # its finial
        top = y + high * shape[-1][1]
        R.lathe(x, z, [(r * .05 + 1, top - high * .06), (r * .09 + 1.5, top + r * .03), (r * .04 + .5, top + r * .1), (r * .08 + 1, top + r * .18), (0, top + r * .42)], 6, pale_wood, tint=(1.5, 1.2, .7))


def tower(x, z, half, top, turn=0.0, cap=None, seed=0, gone=0.12, style=plaster, low=None, batter=12, tint=None):
    """A wall tower: battered stone foot, plaster above, a ledge and merlons; `cap`: a turret with a dome on it."""
    corners = square(x, z, half, half, turn)
    ground = min(G(*p) for p in corners) if low is None else low
    frustum(square(x, z, half + batter, half + batter, turn), ground - 70, square(x, z, half + 2, half + 2, turn), ground + 46, ashlar, seed, tint=tint)
    R.prism(corners, ground + 40, top, style, sandy, base=ground + 40, seed=(seed, 't'), tint=tint)
    for k, a, b, length, way, n in edges(corners):
        parapet(a, b, top + 8, top + 8, seed=(seed, k), gone=gone, tint=tint or WHITE)
        for y in (top - 62, top - 150):
            if y > ground + 90:
                window((a + b) / 2, n, y, 13, 34, lit=.55 if y > top - 100 else .2)
    if cap is not None:
        r = half * .5
        R.lathe(x, z, [(r, top), (r, top + 46), (r + 5, top + 46), (r + 5, top + 52), (r, top + 52)], 12, smooth_plaster, tint=tint)
        for k in range(4):
            t = turn + k * PI / 2
            window((x + (r - .5) * math.sin(t), z + (r - .5) * math.cos(t)), (math.sin(t), math.cos(t)), top + 10, 14, 26, OGIVE, frame=False)
        dome(x, z, top + 52, r, r * .95, ONION if cap == 'onion' else BOWL, 12, colour=worn if cap == 'onion' else None)
    R.block(square(x, z, half + 4, half + 4, turn), ground - 40, top)


def buttress(x, z, n, y0, y1, wide=26, deep=26, tint=None, seed=0):
    """Against a wall at (x, z) whose outside is n."""
    s = (n[1], -n[0])
    w = wide / 2
    slope = y1 - deep * 1.5

    def p(u, o):
        return (x + s[0] * u + n[0] * o, z + s[1] * u + n[1] * o)

    a, b, c, d = p(-w, 0), p(-w, deep), p(w, deep), p(w, 0)
    for i, j, y2, y3 in ((a, b, y1, slope), (b, c, slope, slope), (c, d, slope, y1)):
        R.wall(i, j, y0, y2, ashlar, y0, y3, base=y0, seed=seed, tint=tint)
    R.poly([up3(b, slope), up3(c, slope), up3(d, y1), up3(a, y1)], ashlar, u_axis=(s[0], 0, s[1]), tint=tint, normal=(n[0], 1 / 1.5, n[1]))


def curtain(a, b, top, seed, where, out=6.0):
    """The city's wall from a to b, which the game left as a thin sheet a hundred units further in, under a bare ledge."""
    R.on('mass', where)
    a, b = np.asarray(a, float), np.asarray(b, float)
    length = np.linalg.norm(b - a)
    way = (b - a) / length
    n = np.array([-way[1], way[0]])
    bays = max(1, round(length / 165))
    a, b = a + n * out, b + n * out
    for k in range(bays):
        p, q = a + way * length * k / bays, a + way * length * (k + 1) / bays
        tp, tq = top(p), top(q)
        base = math.floor(min(G(*(m + n * 30)) for m in (p, (p + q) / 2, q)) / 20) * 20
        foot = [up3(p + n * 22, base - 70), up3(q + n * 22, base - 70)]
        R.poly(foot + [up3(q, base + 44), up3(p, base + 44)], ashlar, normal=(n[0], .19, n[1]), seed=(seed, k))
        R.wall(p, q, base + 36, tp - 6, plaster, base + 36, tq - 6, base=base + 36, seed=(seed, 'w', k))
        R.wall(p + n * 3, q + n * 3, base + 40, base + 50, ledge, base=base + 40)
        R.poly([up3(p + n * 3, base + 50), up3(q + n * 3, base + 50), up3(q, base + 50), up3(p, base + 50)], ledge, normal=(0, 1, 0))
        parapet(p, q, tp, tq, seed=(seed, k), gone=.13, closed=k in (0, bays - 1))
        if k:
            buttress(p[0], p[1], n, base - 70, min(tp - 60, base + 60 + (tp - base) * .62), seed=(seed, k))
        R.solid([up3(p + n * 8, base - 60), up3(q + n * 8, base - 60), up3(q + n * 8, tq), up3(p + n * 8, tp)])


def arch(a, b, y0, spring, r, y1, style, through, base=None, seed=0, soffit=brick):
    """A wall from a to b (outside on the right) with a round-headed way through its middle, `through` deep."""
    a, b = np.asarray(a, float), np.asarray(b, float)
    length = np.linalg.norm(b - a)
    way = (b - a) / length
    n = np.array([-way[1], way[0]])
    n3 = (n[0], 0, n[1])
    mid = length / 2
    base = y0 if base is None else base

    def at(s, o=0.0):
        return a + way * s + n * o

    R.wall(a, at(mid - r), y0, y1, style, base=base, seed=seed)
    R.wall(at(mid + r), b, y0, y1, style, base=base, seed=seed)
    K = 10
    bow = [(mid - r * math.cos(PI * k / K), spring + r * math.sin(PI * k / K)) for k in range(K + 1)]
    for (s0, h0), (s1, h1) in zip(bow, bow[1:]):
        p, q, i, j = at(s0), at(s1), at(s0, -through), at(s1, -through)
        R.poly([up3(p, h0), up3(q, h1), up3(q, y1), up3(p, y1)], style, normal=n3, base=base, seed=seed)
        m = (s0 + s1) / 2 - mid
        R.poly([up3(p, h0), up3(i, h0), up3(j, h1), up3(q, h1)], soffit, u_axis=n3, normal=(-way[0] * m, spring - (h0 + h1) / 2, -way[1] * m), seed=seed)
        o0, o1 = [(mid + (s - mid) * 1.17, spring + (h - spring) * 1.17) for s, h in ((s0, h0), (s1, h1))]  # the ring of stones round it
        R.quad('e03b06', (.02, .34, .24, .5), up3(at(s0, 3), h0), up3(at(s1, 3), h1), up3(at(o1[0], 3), o1[1]), up3(at(o0[0], 3), o0[1]), tint=(1, .97, .9), normal=n3)
    for s, d in ((mid - r, 1), (mid + r, -1)):
        p, i = at(s), at(s, -through)
        R.poly([up3(p, y0), up3(i, y0), up3(i, spring), up3(p, spring)], soffit, normal=(way[0] * d, 0, way[1] * d), seed=seed)
        lo, hi = sorted((s, s - d * r * .17))
        R.poly([up3(at(lo, 3), y0), up3(at(hi, 3), y0), up3(at(hi, 3), spring), up3(at(lo, 3), spring)], ashlar, normal=n3, base=y0)
        R.solid([up3(p, y0 - 20), up3(i, y0 - 20), up3(i, spring), up3(p, spring)])
    for s0, s1, low in ((0, mid - r, y0 - 40), (mid + r, length, y0 - 40), (mid - r, mid + r, spring + r)):
        R.solid([up3(at(s0), low), up3(at(s1), low), up3(at(s1), y1), up3(at(s0), y1)])


def drape(outline, style, lift=1.5, tint=None, seed=0):
    """A flat thing laid on the ground: cut along the ground's own squares and their diagonals."""
    xs, zs = [p[0] for p in outline], [p[1] for p in outline]
    for i in range(int((min(xs) - X0) // STEP), int((max(xs) - X0) // STEP) + 1):
        for k in range(int((min(zs) - Z0) // STEP), int((max(zs) - Z0) // STEP) + 1):
            x, z = X0 + i * STEP, Z0 + k * STEP
            c = [tuple(map(float, p)) for p in outline]
            for axis, at, above in ((0, x, True), (0, x + STEP, False), (1, z, True), (1, z + STEP, False)):
                c = clip(c, axis, at, above)
            for above in (True, False):
                d = clip([(p[0], p[1], p[0] + p[1]) for p in c], 2, x + z + STEP, above)
                pts = np.array([(p[0], G(p[0], p[1]) + lift, p[1]) for p in d])
                if len(d) >= 3:
                    n = sum(np.cross(pts[j] - pts[0], pts[j + 1] - pts[0]) for j in range(1, len(d) - 1))
                    if abs(n[1]) > 1e-3:
                        R.poly(pts, style, u_axis=(1, 0, 0), normal=n * np.sign(n[1]), tint=tint, seed=seed)


def _palm(x, z, high=None, y=None, lean=None, seed=0):
    key = (round(x), round(z), seed)
    kind = R.kind
    R.on('fine')
    R.dark = False
    y = G(x, z) if y is None else y
    high = high or 66 + 46 * rnd(key, 'h')
    turn, lean = 2 * PI * rnd(key, 'w'), (10 + 24 * rnd(key, 'l')) if lean is None else lean
    tone = .85 + .3 * rnd(key, 't')

    def at(t):
        return np.array([x + math.sin(turn) * lean * t * t, y - 6 + (high + 6) * t, z + math.cos(turn) * lean * t * t])

    for k in range(4):
        p, q, r0, r1 = at(k / 4), at((k + 1) / 4), 5.2 - .8 * k, 4.4 - .8 * k
        for s in range(5):
            a0, a1 = 2 * PI * s / 5, 2 * PI * (s + 1) / 5
            e0, e1 = np.array([math.sin(a0), 0, math.cos(a0)]), np.array([math.sin(a1), 0, math.cos(a1)])
            R.quad('e03b04', (.77, .04 + .2 * k, .98, .24 + .2 * k), p + e0 * r0, p + e1 * r0, q + e1 * r1, q + e0 * r1, tint=(tone * .95, tone * .9, tone * .8), normal=e0 + e1)
    top = at(1)
    leaves = 9
    for s in range(leaves):
        a = 2 * PI * (s + .5 * rnd(key, s)) / leaves
        d, side = np.array([math.sin(a), 0, math.cos(a)]), np.array([math.cos(a), 0, -math.sin(a)])
        size, rise = 44 + 14 * rnd(key, s, 'l'), .3 * (.15 + .5 * rnd(key, s, 'r'))
        spine = [top + d * size * o + (0, size * (v + w * rise), 0) for o, v, w in ((0, .04, 0), (.42, .10, .93), (.78, -.12, 1), (1, -.48, 1))]
        width = [5, 15, 14, 4]
        for k in range(3):
            p, q = spine[k], spine[k + 1]
            n = np.cross(side, q - p)
            n = n * np.sign(n[1] or 1)
            R.quad('e03b04', (.02, 1 - (k + 1) / 3, .48, 1 - k / 3), p - side * width[k], p + side * width[k], q + side * width[k + 1], q - side * width[k + 1],
                   tint=(tone, tone * 1.02, tone * .8), normal=(n[0], n[1] + 12, n[2]))
    R.dark = True
    R.on(kind)


def _scrub(x, z, size=16, y=None, tint=(1.1, 1.0, .62)):
    """A tuft of the dry hills."""
    kind = R.kind
    R.on('fine')
    R.dark = False
    y = G(x, z) if y is None else y
    turn, tone = PI * rnd(round(x), round(z)), .8 + .35 * rnd(round(x), round(z), 't')
    for k in range(3):
        c, s = size * math.cos(turn + k * PI / 3), size * math.sin(turn + k * PI / 3)
        R.quad('e03b04', (.505, .245, .735, .02), (x - c, y - 2, z - s), (x + c, y - 2, z + s), (x + c, y + size * 1.1, z + s), (x - c, y + size * 1.1, z - s), normal=(0, 1, 0),
               tint=tuple(tone * v for v in tint))
    R.dark = True
    R.on(kind)


def _town_palm(x, z, y, seed=0):
    """The palm of the town's own yards, a little larger; y(x): the ground under it."""
    kind = R.kind
    R.on('fine')
    R.dark = False
    turn, size = 2 * PI * rnd('town palm', x, seed), 1.25 + .2 * rnd('town palm', x, seed, 's')
    c, s = math.cos(turn), math.sin(turn)
    spin = np.array([[c, 0, -s], [0, 1, 0], [s, 0, c]])
    for picture, p, n, uv, t in own('cyl283__S', 'ha__a7f'):
        R.put(picture, p @ spin * size + (x, y(x) - 2, z), n @ spin, uv, [(128, 128, 128, 128)] * len(p), t)
    R.dark = True
    R.on(kind)


_green = []


def palm(x, z, **how):  # what grows is planted last, clear of what is built
    _green.append((_palm, x, z, how, R.where, 90 if how.get('y') is None else 45))


def town_palm(x, z, **how):
    _green.append((_town_palm, x, z, how, R.where, 45))


def scrub(x, z, *how, **more):
    _green.append((lambda x, z, seed=0, **w: _scrub(x, z, *how, **w), x, z, more, R.where, 0))


def _cuts(a, b):  # whether an edge of triangles a (n, 3, 3) goes through one of b
    p = a.reshape(-1, 3)
    d = a[:, [1, 2, 0]].reshape(-1, 3) - p
    v, e, f = b[:, 0], b[:, 1] - b[:, 0], b[:, 2] - b[:, 0]
    h = np.cross(d[:, None], f[None])
    det = (h * e).sum(-1)
    with np.errstate(divide='ignore', invalid='ignore'):
        s = p[:, None] - v
        u = (s * h).sum(-1) / det
        q = np.cross(s, e[None])
        w = (q * d[:, None]).sum(-1) / det
        t = (q * f).sum(-1) / det
    return bool(((np.abs(det) > 1e-9) & (u >= 0) & (w >= 0) & (u + w <= 1) & (t >= 0) & (t <= 1)).any())


def plant():
    """Each palm and tuft where it was meant to stand, or the nearest spot where no leaf goes through a wall; a tuft in the way is left out."""
    built = []
    for (kind, _), pictures in R.parts.items():
        for picture, (p, _, _, _, t, _) in pictures.items():
            if kind in ('mass', 'fine', 'shut') and picture not in ('e03b04', 's0919'):  # through the green it grows
                built.append(np.array(p, float)[np.array(t)])
    built = np.concatenate(built)
    low, high = built.min(1), built.max(1)
    level = np.abs(np.cross(built[:, 1] - built[:, 0], built[:, 2] - built[:, 0])[:, 1]) > .95 * np.linalg.norm(np.cross(built[:, 1] - built[:, 0], built[:, 2] - built[:, 0]), axis=1)
    moved = gone = 0
    for draw, x, z, how, where, reach in _green:
        tries = [(0, 0, k) for k in range(8 if reach else 1)]
        tries += [(r * math.sin(k * PI / 4), r * math.cos(k * PI / 4), 10 + k) for r in range(15, reach + 1, 15) for k in range(8)]
        for dx, dz, k in tries:
            kept, R.parts = R.parts, {}
            R.on('mass', where)
            draw(x + dx, z + dz, **(how | ({'seed': (how.get('seed', 0), k)} if k else {})))
            made, R.parts = R.parts, kept
            a = np.concatenate([np.array(p, float)[np.array(t)] for pics in made.values() for p, _, _, _, t, _ in pics.values()])
            foot = a[..., 1].min() + 14
            near = (low <= a.max((0, 1)) + 2).all(1) & (high >= a.min((0, 1)) - 2).all(1) & ~(level & (high[:, 1] < foot))  # it does grow through the ground
            if not near.any() or not (_cuts(a, built[near]) or _cuts(built[near], a)):
                for (kind, _), pics in made.items():
                    R.on(kind, where)
                    for picture, (p, n, uv, c, t, _) in pics.items():
                        R.put(picture, p, n, uv, c, t)
                moved += (dx, dz) != (0, 0)
                break
        else:
            gone += 1
    print('planted', len(_green) - gone, 'moved', moved, 'left out', gone)


def rubble(x, z, reach, count, seed=0, y=None, tint=OLD, big=1.0):
    kind = R.kind
    for k in range(count):
        a, r = 2 * PI * rnd(seed, k, 'a'), reach * math.sqrt(rnd(seed, k, 'r'))
        px, pz = x + r * math.sin(a), z + r * math.cos(a)
        s = big * (4 + 11 * rnd(seed, k, 's') ** 2)
        R.on(kind if s > 12 else 'fine')
        g = G(px, pz) if y is None else y
        R.prism(square(px, pz, s, s * (.6 + .5 * rnd(seed, k, 'w')), 2 * PI * rnd(seed, k, 't')), g - 6, g + s * (.5 + .9 * rnd(seed, k, 'h')), stone, stone, tint=tint, seed=k)
    R.on(kind)


def kerb(a, b, y, drawn=True):
    """Along a water's edge, a -> b with the water on the right: a low kerb, over which he does not go (there is no way back up)."""
    a, b = np.asarray(a, float), np.asarray(b, float)
    n = np.array([a[1] - b[1], b[0] - a[0]]) / np.linalg.norm(b - a) * 8
    if drawn:
        R.wall(a, b, y, y + 9, stone, base=y - 60)
        R.wall(b - n, a - n, y, y + 9, stone, base=y - 60)
        R.poly([up3(p, y + 9) for p in (a, b, b - n, a - n)], stone, normal=(0, 1, 0))
    R.solid([up3(a - n, y - 10), up3(b - n, y - 10), up3(b - n, y + 46), up3(a - n, y + 46)])


def cornice(a, b, n, y, inward):  # a ledge along the top of a wall, `inward` deep
    R.wall(a + n * 2, b + n * 2, y - 4, y + 8, ledge, base=y - 4)
    R.wall(b - n * inward, a - n * inward, y, y + 8, ledge, base=y)
    R.poly([up3(p, y + 8) for p in (a + n * 2, b + n * 2, b - n * inward, a - n * inward)], ledge, normal=(0, 1, 0))


def house(x, z, wide, deep, high, turn=0.0, seed=0, roof='flat', lit=.7, door=0):
    """A lived-in house of the region: thick white walls, few windows, a flat roof to sleep on or a low dome."""
    corners = square(x, z, wide / 2, deep / 2, turn)
    ground = [G(*p) for p in corners]
    low, top = min(ground), max(ground) + high
    R.prism(corners, low - 30, top, plaster, sandy, base=top - high - 14, seed=seed)
    R.block(corners, low - 30, top)
    for k, a, b, length, way, n in edges(corners):
        cornice(a, b, n, top, 7)
        at = length * (.35 + .3 * rnd(seed, 'd'))
        if k == door:
            m = a + way * at
            window(m, n, G(*(m + n * 8)), 22, 42, DOOR)
        for c in range(int(length // 62)):
            s = (c + .5) * length / int(length // 62)
            if (k != door or abs(s - at) > 26) and rnd(seed, k, c) > .3:
                window(a + way * s, n, top - 38, 17, 21, lit=lit)
    if roof == 'dome':
        r = min(wide, deep) * .36
        R.lathe(x, z, [(r + 4, top - 2), (r + 4, top + 8), (r, top + 8)], 14, smooth_plaster)
        dome(x, z, top + 8, r, r * .8, BOWL, 14)
    elif roof == 'shade':  # a reed awning on posts
        R.on('fine')
        for px, pz in square(x, z, wide * .34, deep * .34, turn):
            R.box(px, pz, top, top + 34, 4, 4, pale_wood)
        R.on('mass')
        q = square(x, z, wide * .42, deep * .42, turn)
        R.poly([up3(p, top + 35) for p in q], straw, normal=(0, 1, 0))


def ruin(x, z, wide, deep, turn=0.0, seed=0, high=46):
    """What is left of a house: foot walls of uneven height, a doorway, its stones about it."""
    for k, a, b, length, way, n in edges(square(x, z, wide / 2, deep / 2, turn)):
        pieces = max(3, round(length / 15))
        ends = [high * (.3 + .95 * rnd(seed, 'c', c)) for c in (k, (k + 1) % 4)]  # corners stand longest
        sag, tops = (.1 if rnd(seed, 'gap', k) < .35 else .45) * high, []
        for p in range(pieces):  # it breaks along its courses
            f = (p + .5) / pieces
            t = (ends[0] * (1 - f) + ends[1] * f) * (2 * f - 1) ** 2 + sag * (1 - (2 * f - 1) ** 2) + 9 * (rnd(seed, k, p) - .5)
            tops.append(max(round(t / 8) * 8, 2))
        for p in range(pieces):
            s, e = a + way * length * p / pieces, a + way * length * (p + 1) / pieces
            i, j = s - n * 11, e - n * 11
            g0 = G(*((a + b) / 2))
            h0 = h1 = max(g0 + tops[p], G(*s) + 2, G(*e) + 2)
            low = min(G(*s), G(*e)) - 25
            for u, d in ((s, -1), (e, 1)):
                R.poly([up3(u, low), up3(u - n * 11, low), up3(u - n * 11, h0), up3(u, h0)], old_brick, normal=(way[0] * d, 0, way[1] * d), base=low + 22)
            R.wall(s, e, low, h0, old_plaster if tops[p] > high * .6 else old_brick, low, h1, base=low + 22, seed=(seed, k))
            R.wall(j, i, low, h1, old_brick, low, h0, base=low + 22, seed=(seed, k))
            R.poly([up3(s, h0), up3(e, h1), up3(j, h1), up3(i, h0)], stone, normal=(0, 1, 0), tint=OLD)
        R.solid([up3(a, G(*a) - 20), up3(b, G(*b) - 20), up3(b, G(*b) + high * .7), up3(a, G(*a) + high * .7)])
    rubble(x, z, max(wide, deep) * .62, 10, seed=(seed, 'r'))


def rock(x, z, size, low, high, seed=0):
    """A boulder: seven sides, no two alike, narrower above."""
    spin = 2 * PI * rnd(seed, 't')
    rings = []
    for k, (r, y) in enumerate(((1.15, low), (1.0, low + (high - low) * .62), (.55, high))):
        rings.append([(x + size * r * (.75 + .45 * rnd(seed, k, s)) * math.sin(spin + 2 * PI * s / 7), y - (high - low) * .16 * rnd(seed, 'y', k, s) * (k > 0),
                       z + size * r * (.75 + .45 * rnd(seed, k, s)) * math.cos(spin + 2 * PI * s / 7)) for s in range(7)])
    for a, b in zip(rings, rings[1:]):
        for s in range(7):
            t = (s + 1) % 7
            out = (a[s][0] + a[t][0] - 2 * x, 1, a[s][2] + a[t][2] - 2 * z)
            R.poly([a[s], a[t], b[t]], sea_rock, normal=out, seed=s), R.poly([a[s], b[t], b[s]], sea_rock, normal=out, seed=s)
    top = (x, high + size * .12, z)
    for s in range(7):
        R.poly([rings[2][s], rings[2][(s + 1) % 7], top], sea_rock, normal=(0, 1, 0))


def boat(x, z, y, turn, size=1.0, seed=0, tilt=0.0):
    c, s = math.cos(turn), math.sin(turn)

    def at(u, v, w):
        return (x + (u * c + w * s) * size, y + (v + tilt * w) * size, z + (-u * s + w * c) * size)

    ribs = [(-46, 2, 22), (-30, 11, 17), (-10, 14, 15), (12, 13, 15), (32, 9, 18), (48, 1.5, 26)]
    for (u0, w0, h0), (u1, w1, h1) in zip(ribs, ribs[1:]):
        for d in (-1, 1):
            R.poly([at(u0, 0, w0 * .3 * d), at(u1, 0, w1 * .3 * d), at(u1, h1, w1 * d)], planks, u_axis=(c, 0, -s), normal=(s * d, .3, c * d), seed=seed)
            R.poly([at(u0, 0, w0 * .3 * d), at(u1, h1, w1 * d), at(u0, h0, w0 * d)], planks, u_axis=(c, 0, -s), normal=(s * d, .3, c * d), seed=seed)
        R.poly([at(u0, 5, -w0 * .5), at(u1, 5, -w1 * .5), at(u1, 5, w1 * .5), at(u0, 5, w0 * .5)], pale_wood, normal=(0, 1, 0))
    for u in (-18, 6, 26):
        R.poly([at(u, 11, -11), at(u + 6, 11, -11), at(u + 6, 11, 11), at(u, 11, 11)], pale_wood, normal=(0, 1, 0))
