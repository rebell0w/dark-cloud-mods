"""Queens' outside: writes data/restoration/queens.gltf (+ .bin, .json), from the town's own pictures.

    py make_queens.py DATA [OUT]     DATA: the game's own data (Chronicle/port/run/data); OUT: default this mod's data/

x east, z south, y up, in the units of Queens' own map (gedit/e03); its harbour (gedit/s09) has the same.

What it is, and why each thing stands where it does:
  A hundred years ago Queens was a capital. The scene that opens the story shows it: walled courts behind a harbour, and on the
  height behind them a domed palace among its minarets. The height is there: the hill inland of the east gate.
  - The palace was left when its line ended. Its dome has fallen in on one side, three of its eight towers are down, and for a
    hundred years its stone has been carted off. The stair still climbs to it from the fork of the road.
  - Between the palace and the gate stood the old quarter. Its houses are foot walls now; the stone went into the city walls,
    which is why those are patched.
  - The harbour lives, so the walls were kept: towers where the line turns and within bowshot of each other, higher on the
    land side than on the sea's, a bent gate to the road with two gate towers, one of which lost its dome and has a roof of reeds.
  - The canal's fall by the east gate needs water: an aqueduct brings it down from a spring in the hills to a water house at the
    wall. One pier fell long ago; a wooden trough carries the water over the gap.
  - Before the gate, where the road from Norune meets the one to the desert, travelers stop at the inn, walled like the city.
  - Two moles shelter the docks from the open sea, with a light on one and a chain tower on the other, and a sea wall holds
    the shore beside them. North of it, outside the walls, the fishermen have their houses and pull up their boats.
  - South, above the sea, the sailors' tombs; under the south wall the date gardens, watered by what the canal has left over.
"""
import subprocess

from queens_kit import *  # noqa: F403
from queens_kit import G, N, OUT, PI, R, SEA, SHAPE, STEP, X0, Z0, height, land  # noqa: F401

# ---- the city's walls ------------------------------------------------------------------------------------------------


def low_wall(p):
    return 272.0


def high_wall(p):
    return 372.0


def south_wall(p):
    return 272 + 100 * float(smooth(60, 640, p[0]))


curtain((1000, -1100), (-500, -1100), low_wall, 'n', 'wall_n')
curtain((1000, -150), (1000, -1100), low_wall, 'ne', 'wall_ne')
curtain((1500, -150), (1000, -150), low_wall, 'n2', 'wall_n2')
curtain((1600, -100), (1500, -150), low_wall, 'n3', 'wall_n2')
curtain((1600, 1400), (1600, 360), high_wall, 'e', 'wall_e')
curtain((-500, 1400), (600, 1400), south_wall, 's', 'wall_s')
curtain((600, 1400), (1600, 1400), south_wall, 's2', 'wall_s2')
# Towards the docks the town's map has only the backs of the gateways and the harbour's had a bare sheet: here is the front. The
# warehouses' arches stand where the gateways are, between the two gatehouses; the dock street runs along its foot.
FRONT, WEST = -509.0, (-1.0, 0.0)


def street(z):  # its height at the wall's foot: it rises to the sills of the southern arches
    return float(np.interp(z, (200, 300, 400, 500, 600, 700), (70, 100, 100, 70, 70, 100)))


R.on('mass', 'wall_w')
for z0, z1, way in ((-1030, -950, None), (-950, -750, 70), (-750, -550, 70), (-550, -350, 70), (-350, -150, 70), (-150, -100, None), (100, 252, None), (252, 448, 100),
                    (653, 847, 100), (847, 1053, 100), (1053, 1247, 100), (1247, 1325, None)):
    a, b = (FRONT, z0), (FRONT, z1)
    if way is None:
        R.wall(a, b, 40, 270, plaster, base=min(street(z0), street(z1)) - 5, seed=('w', z0))  # the town's ground is a little lower there
        R.solid([up3(a, 30), up3(b, 30), up3(b, 274), up3(a, 274)])
    else:
        mid = (z0 + z1) / 2
        arch(a, b, way, way + 48, 46, 270, plaster, 10, base=way, seed=('w', z0))
        for c, d in ((z0, mid - 46), (mid + 46, z1)):
            R.wall((FRONT, c), (FRONT, d), 40, way, ashlar, base=way - 150)
        window((FRONT, mid - 46), WEST, 219, 15, 28, lit=.65), window((FRONT, mid + 46), WEST, 219, 15, 28, lit=.65)
    R.wall((FRONT - 3, z0), (FRONT - 3, z1), 206, 215, ledge, base=206)  # a string course along the whole of it
    for y, up in ((215, 1), (206, -1)):
        R.poly([(FRONT - 3, y, z0), (FRONT - 3, y, z1), (FRONT, y, z1), (FRONT, y, z0)], ledge, normal=(0, up, 0))
    parapet(a, b, 274, 274, seed=('w', z0), gone=.12, closed=False)
for z in (-950, -750, -550, -350, -150, 252, 847, 1053, 1247):
    buttress(FRONT, z, WEST, street(z) - 30, 204, wide=24, deep=20, seed=z)
    R.block(square(FRONT - 8, z, 10, 11), street(z) - 30, 170)
for z in (0, 550):  # the gatehouses: plain gables in the game
    for d in (-1, 1):
        bar((-514, 268, z + 106 * d), (-514, 328, z), 6, ledge, down=5)
        R.box(-514, z + 97 * d, 40, 268, 8, 15, ashlar, base=40)
        R.box(-515, z + 53 * d, 40, 172, 6, 13, ashlar, base=40)
        c, e = sorted((z + 46 * d, z + 104 * d))  # beside the way through the game has a niche with neither front nor floor
        R.wall((-512.5, c), (-512.5, e), 30, 176, plaster, base=65, seed=('niche', z, d))
        R.solid([up3((-512.5, c), 30), up3((-512.5, e), 30), up3((-512.5, e), 176), up3((-512.5, c), 176)])
    # over the way through it has no front at all: one saw its roof from within
    R.poly([(-512.5, 176, z - 102), (-512.5, 176, z + 102), (-512.5, 270, z + 102), (-512.5, 325, z), (-512.5, 270, z - 102)], plaster, base=65, normal=(-1, 0, 0), seed=('gable', z))
    R.box(-515, z, 172, 186, 8, 188, ledge)  # from pier to pier
    window((-513.5, z), WEST, 206, 34, 58, OGIVE, frame=False)  # boarded up, so dark at night
    R.box(-515, z, 198, 206, 7, 52, ledge)
    for d in (-1, 1):
        window((-513.5, z + 62 * d), WEST, 214, 14, 28, lit=.7)

# The street between the docks and the wall. The town's map has it only in part, and in the harbour's it was cut away with the
# bare sheet; the two have the docks' green at different heights, so each has its own. A little humped: the town's own ground
# lies under parts of it.
def face(picture, corners, uvs, towards):  # corners in order round it, worn as the game's own ground is: no tint, no shade
    p = np.asarray(corners, float)
    n = np.cross(p[1] - p[0], p[2] - p[0]) + (np.cross(p[2] - p[0], p[3] - p[0]) if len(p) > 3 else 0)
    n = n / max(np.linalg.norm(n), 1e-9)
    n = n if n @ np.asarray(towards, float) >= 0 else -n
    R.put(picture, p, [n] * len(p), uvs, [(128, 128, 128, 128)] * len(p), [(0, k, k + 1) for k in range(1, len(p) - 1)])


def paved(x, z, only, edge):
    low = edge - 3 * (only == '@beside' and (abs(z) <= 50 or 500 <= z <= 600))
    h = low + (70.6 - low) * float(np.interp(x, (-601, -530, -500), (0, .84, 1)))
    if only == '@town' and 400 < z < 500:  # there its ground has a ridge from corner to corner
        f = (x + 600) / 100
        h = max(h, 51.5 + (50 * f if f < (500 - z) / 100 else 20 * f + .3 * (500 - z)))
    elif only == '@town' and z > 600:  # and beside the southern gatehouse it rises to the corner
        h = max(h, 77.3 + .3 * (z - 643) + .5 * (x + 513))
    return h


for only, edge, picture in (('@town', 51, 'e03b05'), ('@beside', 70, 's0902')):
    for c in (*range(-1100, 250, 50), *range(450, 650, 50)):  # elsewhere steps lie on it
        R.on('mass', f'street_{c // 500}{only}')
        fine = only == '@town' and c in (450, 600)
        xs, zs = ((-601, *range(-590, -499, 10)), range(c, c + 51, 10)) if fine else ((-601, -530, -500), (c, c + 50))
        for x0, x1 in zip(xs, xs[1:]):
            for z0, z1 in zip(zs, zs[1:]):
                p, q, i, j = ((x, paved(x, z, only, edge), z) for x, z in ((x0, z0), (x0, z1), (x1, z1), (x1, z0)))
                for t in ((p, q, i), (p, i, j)):
                    face(picture, t, [(.06 + .88 * (x + 601) / 101, (z % 100 or 100 * (z > c)) / 100) for x, _, z in t], (0, 1, 0))
                    R.solid(t)

# The docks' green and steps. The harbour has them; the town's own map, seen from outside in Open World, has bare ground there and
# a cut where the canal comes out. The same pieces, laid on the town's ground at its heights, so he walks where he did. Before the
# great gate the steps part round the canal, which runs down between them: in the town's map into the sea, in the harbour, whose
# quay is whole, over the game's own steps into a basin at their foot.
near = lambda x: float(np.interp(x, (-800, -700), (49, 24)))    # the water's edge
far = lambda x: float(np.interp(x, (-800, -700), (122, 72)))    # the steps' outer edge
# All of it is made as the town's own canal is (gedit/e03): walls of its picture (a row of kerb stones, bare stone, moss by the
# water), kerbs from the edge of its paving, long rounded falls, and the bridge that stands over it.
KERB = 5.0


def laid(picture, p, q, i, j, parts=1, region=(0, 0, 1, 1)):
    """A picture over four corners (as quad), in parts x parts pieces, so that it does not fold along a diagonal."""
    p, q, i, j = (np.asarray(c, float) for c in (p, q, i, j))
    at = lambda s, t: (p * (1 - s) + q * s) * (1 - t) + (j * (1 - s) + i * s) * t
    a, b, c, d = region
    cut = [(s / parts, t / parts) for s in range(parts) for t in range(parts)]
    for s, t in cut:
        ring_ = [(s, t), (s + 1 / parts, t), (s + 1 / parts, t + 1 / parts), (s, t + 1 / parts)]
        face(picture, [at(*c_) for c_ in ring_], [(a + (c - a) * u, d + (b - d) * v) for u, v in ring_], (0, 1, 0))


def flight(x0, x1, y0, y1, z0, z1, n, wide=None):
    """n steps up from x0 to x1 between z0(x) and z1(x), in the harbour's own steps' picture: whole, or in lengths without its kerbs."""
    z0, z1 = (z if callable(z) else lambda x, z=z: float(z) for z in (z0, z1))
    many = 1 if wide is None else round((z1(x0) - z0(x0)) / wide)
    for m in range(many):
        a, b = (lambda x, f=f / many: z0(x) + (z1(x) - z0(x)) * f for f in (m, m + 1))
        u0, u1 = (0, 1) if wide is None else (.06, .94) if m % 2 else (.94, .06)
        for k in range(n):
            s0, s1, h0, h1 = x0 + (x1 - x0) * k / n, x0 + (x1 - x0) * (k + 1) / n, y0 + (y1 - y0) * k / n, y0 + (y1 - y0) * (k + 1) / n
            uv = [(u0, k / n), (u1, k / n), (u1, (k + 1) / n), (u0, (k + 1) / n)]
            face('s0902', [(s0, h0, a(s0)), (s0, h0, b(s0)), (s0, h1, b(s0)), (s0, h1, a(s0))], uv, (-1, 0, 0))
            face('s0902', [(s0, h1, a(s0)), (s0, h1, b(s0)), (s1, h1, b(s1)), (s1, h1, a(s1))], uv, (0, 1, 0))


FEET, FLATS = [], {}


def coping(line, across, inner=None, outer=10.0):
    """Kerb stones on top of a low wall along `line` (x, y, z: its top, on the side of the water), KERB wide towards `across` (x, z).
    inner: the height its face goes down to on the water's side, for each point; outer: how far down on the other."""
    run = 0.0
    for k, (p, q) in enumerate(zip(line, line[1:])):
        p, q = np.asarray(p, float), np.asarray(q, float)
        o = np.array([across[0], 0, across[1]]) * KERB
        far_ = run + float(np.linalg.norm(q - p)) / 100
        face('e03b05', [p, q, q + o, p + o], [(0, run), (0, far_), (.046, far_), (.046, run)], (0, 1, 0))
        FEET.append((R.kind, R.where, p + o, q + o, run, far_, outer, o))
        if inner is not None:
            a, b = (np.array([c[0], y, c[2]]) for c, y in ((p, inner[k]), (q, inner[k + 1])))
            face('e03b09', [p, q, b, a], [(run, 1), (far_, 1), (far_, .3), (run, .3)], -o)
        run = far_


def cap(x, y, z, d, high, way=-1):  # the end of such a wall, towards the sea, or with way 1 towards the town
    FEET.append((R.kind, R.where, np.array([x, y, z], float), np.array([x, y, z + KERB * d], float), 0, .05, high, np.array([way, 0, 0], float)))


def ground(x, z, below, where):
    """The height of what this mod lays at a spot of one map, under `below`; the quay's planks where it lays nothing."""
    best = 20.0 if -900 < x < -800 else -1e9
    only = where.partition('@')[2]
    for (kind, name), pictures in R.parts.items():
        if kind == 'mass' and name.partition('@')[2] in ('', *(('beside', 'parted') if only in ('beside', 'parted') else (only,))):
            for picture, (points, _, _, _, tri, _) in pictures.items():
                if (kind, name, picture) not in FLATS:
                    t = np.array(points, float)[np.array(tri, int)]
                    n = np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0])
                    FLATS[kind, name, picture] = t[np.abs(n[:, 1]) > .5 * np.linalg.norm(n, axis=1)]
                t = FLATS[kind, name, picture]
                a, b, c = t[:, 0], t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]
                d = b[:, 0] * c[:, 2] - c[:, 0] * b[:, 2]
                d = np.where(np.abs(d) < 1e-9, 1e-9, d)
                u, v = ((x - a[:, 0]) * c[:, 2] - c[:, 0] * (z - a[:, 2])) / d, (b[:, 0] * (z - a[:, 2]) - (x - a[:, 0]) * b[:, 2]) / d
                h = (a[:, 1] + u * b[:, 1] + v * c[:, 1])[(u >= 0) & (v >= 0) & (u + v <= 1)]
                best = max([best, *h[h < below]])
    return best


def feet():
    """The outer faces of the low walls, each cut off where it meets the ground: what runs on underneath, a shader pack takes for
    what is seen (it tells surfaces apart by a hundredth of the distance), and it lit the ground at their foot as a bright line."""
    for kind, where, p, q, u0, u1, high, out in FEET:
        R.on(kind, where)
        many = max(int(np.ceil(np.linalg.norm(q - p) / 2.5)), 1)
        line = []
        for k in range(many + 1):
            f = k / many
            x, y, z = at = p + (q - p) * f
            away, along = out / np.linalg.norm(out) * .05, (q - p) / np.linalg.norm(q - p) * (.01 if k == 0 else -.01 if k == many else 0)
            line.append((at, u0 + (u1 - u0) * f, min(high, max(y - ground(*(at + away + along)[[0, 2]], y, where) + .004, 0))))
        if high and abs(out[0]) == 1 and len(line) < 4:  # an end stone: level, as low as it has to go
            line = [(a, u, max(g for _, _, g in line)) for a, u, _ in line]
        k = 1
        while k < len(line) - 1:  # only split where the ground bends: every split can show as a bright dot
            (a, _, g), (b, _, h), (c, _, i) = line[k - 1:k + 2]
            f = np.linalg.norm(b - a) / np.linalg.norm(c - a)
            if abs(g + (i - g) * f - h) < .01:
                del line[k]
            else:
                k += 1
        for (a, u, g), (b, v, h) in zip(line, line[1:]):
            if g > 0 or h > 0:
                face('e03b09', [a, b, b - [0, h, 0], a - [0, g, 0]], [(u, 1), (v, 1), (v, 1 - h / 70), (u, 1 - g / 70)], out)


def stream(points, where, half):  # running water through (x, height); half(x): its half width. Its bends are rounded
    p = np.array(points, float)
    n = np.gradient(p, axis=0)
    n = np.stack([np.abs(n[:, 1]), np.abs(n[:, 0]), 0 * n[:, 0]], 1) * (-1, 1, 1)  # it runs west
    n /= np.linalg.norm(n, axis=1)[:, None]
    along = np.concatenate([[0], np.cumsum(np.hypot(*np.diff(p, axis=0).T))]) / 90
    at, normals, uvs, tri = [], [], [], []
    for k, ((x, y), v) in enumerate(zip(p, along)):
        for s in range(5):  # foam lies at the picture's sides
            at.append((x, y, half(x) * (s / 2 - 1))), normals.append(n[k]), uvs.append((s / 4, 1 - v))
        if k:
            tri += [t for s in range(4) for a in [5 * k + s] for t in ((a - 5, a - 4, a), (a - 4, a + 1, a))]
    R.on('water', where)
    R.put('e03b11', at, normals, uvs, [(128, 128, 128, 128)] * len(at), tri)
    R.on('mass', where)


def fall(x, y0, y1, long=9.0):  # over a lip that ends at x: as the town's, round above and steep below
    return [(x + long * (1 - s), y1 + (y0 - y1) * h) for s, h in ((0, 1), (.22, .97), (.42, .86), (.6, .66), (.76, .42), (.9, .17), (1, 0))]


def cheeks(slope, top, foot, where):
    """The low walls beside the water and at the steps' outer edge; `foot`: where those by the water end, (x, height) pairs."""
    level = float(np.interp(top - 6, (slope(-800), slope(-700)), (-800, -700)))  # along the steps 12 over them, then level with the wall over the mouth
    line = [(-700, top + 6), (level, top + 6), (-750, slope(-750) + 12), (-800, slope(-800) + 12), *foot]
    for d in (-1, 1):
        pts = [(x, y, near(x) * d) for x, y in line]
        coping(pts, (0, d), [slope(x) - 14 if x > -800 else y - 18 for x, y in line], 13)
        coping([(-700, top + 3.8, (far(-700) - 1) * d), (-801, 23.5, (far(-801) - 1) * d)], (0, d), None, 5)
        cap(-801, 23.5, (far(-801) - 1) * d, d, 5)  # the steps' edge to the green
        for (x0, y0, z0), (x1, y1, z1) in zip(pts, pts[1:]):
            R.solid([(x0, y0 - 60, z0 + KERB * d), (x1, y1 - 60, z1 + KERB * d), (x1, y1 + 34, z1 + KERB * d), (x0, y0 + 34, z0 + KERB * d)])
    return line


for top, where in ((50, 'steps@town'), (70, 'steps@parted')):
    R.on('mass', where)
    for d in (-1, 1):
        # beside the steps the green goes up to their slanting edge
        laid('s0919', (-800, 21.2, 200 * d), (-700, top + 1.2, 200 * d), (-700, top + 1.2, far(-700) * d), (-800, 21.2, far(-800) * d), 4)
        laid('s0919', (-700, top + 1.2, 200 * d), (-600, top + 1.2, 200 * d), (-600, top + 1.2, far(-700) * d), (-700, top + 1.2, far(-700) * d))
        edge = [lambda x, d=d: near(x) * d, lambda x, d=d: far(x) * d][::d]
        flight(-800, -700, 20.6, top + .6, *edge, 20)
        (a, b), (c, e) = ([f(x) for f in edge] for x in (-800, -700))
        R.solid([(-800, 20, a), (-800, 20, b), (-700, top, e), (-700, top, c)])
        laid('s0902', (-700, top + .7, near(-700) * d), (-600, top + .7, near(-700) * d), (-600, top + .7, far(-700) * d), (-700, top + .7, far(-700) * d), 1, (.06, 0, .94, .5))
    laid('s0902', (-700, top + .7, -near(-700)), (-600, top + .7, -near(-700)), (-600, top + .7, near(-700)), (-700, top + .7, near(-700)), 1, (.06, .5, .94, 1))
    R.solid([(-700, top, -near(-700)), (-700, top, near(-700)), (-600, top, near(-700)), (-600, top, -near(-700))])

# the town's: under the landing, down to the quay, under a bridge and through the quay into the sea, a little over the game's own bed
where, slope = 'steps@town', lambda x: float(np.interp(x, (-800, -700), (20, 50)))
R.on('mass', where)
cheeks(slope, 50, [(-814, 32)], where)
for d in (-1, 1):  # beside the bridge's posts
    cap(-814, 32, 49 * d, d, 14), cap(-862, 27, 49 * d, d, 14, 1)
coping([(-700, 56, -24), (-700, 56, 24)], (1, 0), [43, 43], 6)  # the wall over its mouth
R.solid([(-697, 43, -30), (-697, 43, 30), (-697, 96, 30), (-697, 96, -30)])
quay = [(-862, 27), (-898, 27)]
for d in (-1, 1):
    coping([(x, y, 49 * d) for x, y in quay], (0, d), [-30, -30], 45)
    cap(-898, 27, 49 * d, d, 60)
    R.solid([(-862, -20, 54 * d), (-898, -20, 54 * d), (-898, 60, 54 * d), (-862, 60, 54 * d)])
bed = lambda x: float(np.interp(x, (-900, -799, -690), (-14, 20.5, 9.6)))  # a little over the game's own, which is grown over
down = [(-690, 31), (-726, 30.6), *fall(-740, 30.4, 26), (-776, 25.7), *fall(-792, 25.6, 22.7), (-799, 22.6), (-803, 22.3), (-812, 19.4), (-830, 13.2), (-857, 3.9), (-880, -4.2), (-893, -8.8), *fall(-907, -11, -30, 9)]
stream(down, where, near)
for (x0, y0), (x1, y1) in zip(down, down[1:]):
    if x0 > -899:
        floor = [(max(x, -899.5), max(y - 5, bed(x)), near(x) * d) for x, y, d in ((x1, y1, -1), (x0, y0, -1), (x0, y0, 1), (x1, y1, 1))]
        R.poly(floor, old_brick, normal=(0, 1, 0), plan=True)
        if x1 >= -806:  # he may swim under the landing
            R.solid(floor)
face('e03b02', [(-899, bed(-899), -49), (-899, bed(-899), 49), (-899, -60, 49), (-899, -60, -49)], [(0, 0), (1, 0), (1, .45), (0, .45)], (-1, 0, 0))
# the bridge over the town's canal, again: its crown 31 here
OVER = np.array([-838 - 800, -48.5, 0.0])
for picture, at, n, uv, t in own('obj40', without='e03b09'):  # less what stands in the water below its springing
    R.put(picture, at + OVER, n, uv, [(128, 128, 128, 128)] * len(at), t)
for d in (-1, 1):  # a row of kerb stones where it begins
    face('e03b05', [(-863, 20.7, 55 * d), (-813, 20.7, 55 * d), (-813, 21.8, 49.5 * d), (-863, 21.8, 49.5 * d)], [(0, 0), (0, .5), (.046, .5), (.046, 0)], (0, 1, 0))
bow = [(-50, 21.5), (-25, 28.2), (0, 30.4), (25, 28.2), (50, 21.5)]
for (z0, y0), (z1, y1) in zip([(-56, 20), *bow, (56, 20)], [*bow, (56, 20)]):
    R.solid([(-863, y0, z0), (-813, y0, z0), (-813, y1, z1), (-863, y1, z1)])
    for x in (-859, -817):
        R.solid([(x, y0 - 5, z0), (x, y1 - 5, z1), (x, y1 + 46, z1), (x, y0 + 46, z0)])

# the harbour's: out of a wall at the landing's edge and over the steps into a basin
where, slope = 'steps@parted', lambda x: float(np.interp(x, (-800, -700), (20, 70)))
R.on('mass', where)
line = cheeks(slope, 70, [(-807, 28), (-833, 28)], where)
MOUTH = -712.0
coping([(MOUTH, 76, -near(MOUTH)), (MOUTH, 76, near(MOUTH))], (1, 0), [71, 71], 6)  # he arrives at x -697, so it keeps clear of there
face('e03b05', [(MOUTH + KERB, 76, -24), (MOUTH + KERB, 76, 24), (-700, 76, 24), (-700, 76, -24)], [(.1, 0), (.1, .5), (.17, .5), (.17, 0)], (0, 1, 0))
face('e03b09', [(-700, 76, -24), (-700, 76, 24), (-700, 70, 24), (-700, 70, -24)], [(0, 1), (.48, 1), (.48, .914), (0, .914)], (1, 0, 0))
R.poly([(MOUTH + 3, 60, -27), (MOUTH + 3, 60, 27), (MOUTH + 3, 76, 27), (MOUTH + 3, 76, -27)], ashlar, normal=(-1, 0, 0), tint=(.13, .15, .14))
R.solid([(-700, 60, -30), (-700, 60, 30), (-700, 116, 30), (-700, 116, -30)])
lips = [MOUTH, -734, -756, -778, -797]
down = [(MOUTH + 3, slope(MOUTH) + 3)]
for x0, x1 in zip(lips, lips[1:]):
    down += fall(x1, slope(x0) + 2.1, slope(x1) + 2.8 if x1 > -797 else 24.6)
    down += [(x1 - 2, down[-1][1] - .1)] if x1 > -797 else []
stream([*down, (-805, 24.5), (-816, 24.5), (-828, 24.5)], where, near)
for (x0, y0), (x1, y1) in zip(down, down[1:]):  # a bed of green stone, as the town's canal's walls, or the game's steps show through as stripes
    face('e03b09', [(x0, y0 - 2, -near(x0)), (x0, y0 - 2, near(x0)), (x1, y1 - 2, near(x1)), (x1, y1 - 2, -near(x1))],
         [(.5 - near(x) / 100 * d, .5 + .22 * (-x - 700) / 100) for x, d in ((x0, 1), (x0, -1), (x1, -1), (x1, 1))], (0, 1, 0))
for d in (-1, 1):
    coping([(-828, 28, 0), (-828, 28, 49 * d)], (-1, 0), [18, 18], 9)
    cap(-833, 28, 49 * d, d, 9)
R.solid([(-828 - KERB, 18, -58), (-828 - KERB, 18, 58), (-828 - KERB, 72, 58), (-828 - KERB, 72, -58)])

ROAD = -622.0  # past the palms: where the green ends before the warehouses and the street goes on
slope = lambda x: float(np.interp(x, (-800, -700), (20, 50)))
for a in (*range(-1100, -200, 100), *range(200, 1400, 100)):  # the rest of the town's green
    b = a + 100
    R.on('mass', f'green_{a // 500}@town')
    if a == 500:
        flight(-800, -700, 20.6, 50.6, a, b, 20)
        laid('s0902', (-700, 50.7, a), (-700, 50.7, b), (-600, 50.7, b), (-600, 50.7, a))
        continue
    for x0, x1 in ((-800, -700), (-700, ROAD if 200 <= a < 1300 else -600)):
        laid('s0919', (x0, slope(x0) + 1.2, b), (x1, slope(x1) + 1.2, b), (x1, slope(x1) + 1.2, a), (x0, slope(x0) + 1.2, a), 1, (0, 0, min((x1 - x0) / 100, 1), 1))
for a, b in (*((z, z + 100) for z in range(-1100, 1400, 100) if z not in (-100, 0)), (-100, -50), (50, 100)):
    R.on('mass', f'green_{a // 500}@town')  # the cobbled walk along their foot; towards the water the quay keeps its planks
    laid('s0902', (-865, 20.6, b), (-800, 20.6, b), (-800, 20.6, a), (-865, 20.6, a), 1, (0, 0, 1, (b - a) / 100))

# The street goes on past the warehouses' bank, between it and the green, so that he need not cross the green to their steps.
for only, high, lawn, picture in (('@town', 51, 51.2, 'e03b05'), ('@beside', 70.3, 70, 's0902')):
    for a in (*range(200, 500, 100), *range(600, 1300, 100)):  # between them lies the landing of the second steps
        R.on('mass', f'street_{a // 500}{only}')
        b, w, top = a + 100, ROAD - KERB, lawn + .5
        corners = [(w, high, a), (w, high, b), (-601, high, b), (-601, high, a)]
        face(picture, corners, [(.06 + .88 * (-601 - x) / 101, (z - a) / 100) for x, _, z in corners], (0, 1, 0))
        R.solid(corners)
        face('e03b05', [(w, top, a), (w, top, b), (ROAD, top, b), (ROAD, top, a)], [(0, 0), (0, 1), (.046, 1), (.046, 0)], (0, 1, 0))
        if a in (200, 1200):
            z0, z1 = (200, 200 + KERB) if a == 200 else (1300 - KERB, 1300)
            face('e03b05', [(ROAD, top, z0), (-601, top, z0), (-601, top, z1), (ROAD, top, z1)], [(0, 0), (0, .31), (.046, .31), (.046, 0)], (0, 1, 0))
# Before the warehouses, whose floors lie higher than the street, the green goes on up to the wall, with a narrow flight to one of the
# northern arches and one of the southern.
for only, edge in (('@town', 51), ('@beside', 70)):
    for z0, z1, door, palms in ((250, 450, 350, ((-590, 278),)), (650, 1395, 950, ((-588, 728), (-592, 1070), (-586, 1225)))):
        R.on('mass', f'street_{z0 // 500}{only}')
        for a, b in ((z0, door - 40), (door + 40, z1)):
            many = round((b - a) / 100)
            for m in range(many):
                c, d = a + (b - a) * m / many, a + (b - a) * (m + 1) / many
                laid('s0919', (-601, edge - .2, d), (-531, 101.2, d), (-531, 101.2, c), (-601, edge - .2, c))  # from under the lawn's edge
                laid('s0919', (-531, 101.2, d), (-499, 101.2, d), (-499, 101.2, c), (-531, 101.2, c), 1, (.64, 0, 1, 1))
        flight(-601, -531, edge - .2, 100.6, door - 40, door + 40, 16)
        laid('s0902', (-531, 100.7, door - 40), (-531, 100.7, door + 40), (-499, 100.7, door + 40), (-499, 100.7, door - 40), 1, (.06, 0, .94, .33))
        for d in (-1, 1):  # kerbs beside it, as beside the steps at the great gate
            line = [(-602, edge + 4.2, door + 40 * d), (-531, 104.2, door + 40 * d), (-500, 104.2, door + 40 * d)]
            coping(line, (0, d), None, 6)
            cap(-602, edge + 4.2, door + 40 * d, d, 6)
            for p, q in zip(line, line[1:]):
                face('e03b09', [p, q, (q[0], q[1] - 4, q[2]), (p[0], p[1] - 4, p[2])], [(0, 1), (.7, 1), (.7, .943), (0, .943)], (0, 0, -d))
        for k, (x, z) in enumerate(palms):
            town_palm(x, z, y=lambda x, edge=edge: float(np.interp(x, (-601, -531), (edge, 100.6))), seed=k)
        R.solid([(-601, edge, z0), (-601, edge, z1), (-531, 100.6, z1), (-531, 100.6, z0)])
        R.solid([(-531, 100.6, z0), (-531, 100.6, z1), (-499, 100.6, z1), (-499, 100.6, z0)])
        for z, d in ((z0, -1), (z1, 1)):
            line = [(-603, edge + 6, z), (-533, 106, z), (-500, 106, z)]
            coping(line, (0, d), [edge - 6, 98, 98], 60)
            cap(-603, edge + 6, z, d, 60)
            for p, q in zip(line, line[1:]):
                R.solid([(p[0], p[1] - 60, z + KERB * d), (q[0], q[1] - 60, z + KERB * d), (q[0], q[1] + 4, z + KERB * d), (p[0], p[1] + 4, z + KERB * d)])

feet()
for k, (x, z, half, top, cap, where) in enumerate((
        (-496, -1096, 74, 352, None, 'wall_n'), (0, -1110, 58, 338, None, 'wall_n'), (500, -1110, 58, 338, 'bowl', 'wall_n'), (1004, -1104, 74, 356, None, 'wall_n'),
        (1010, -620, 58, 338, None, 'wall_ne'), (1250, -160, 50, 340, None, 'wall_n2'),
        (1604, 1404, 80, 462, 'onion', 'wall_e'), (1610, 700, 60, 440, None, 'wall_e'), (1610, 1050, 60, 440, 'bowl', 'wall_e'),
        (1080, 1410, 60, 440, None, 'wall_s2'), (600, 1410, 64, 446, None, 'wall_s2'), (50, 1410, 58, 344, None, 'wall_s'), (-496, 1396, 76, 356, 'bowl', 'wall_s'))):
    R.on('mass', where)
    tower(x, z, half, top, cap=cap, seed=('tower', k), low=22 if x < -400 else None)

# ---- the gate to the land --------------------------------------------------------------------------------------------
# The forecourt the game has behind its gatehouse (a way that turns before it goes out) gets the thick walls it stood for.
R.on('mass', 'gate')
TOP = 372.0
face = [(1600, 362), (1862, 362), (1862, 184), (1764, 184), (1764, -62), (1600, -62)]
for k, (a, b) in enumerate(zip(face, face[1:])):
    if k == 3:  # the way out
        arch(a, (1764, -62), 169, 232, 46, TOP - 6, plaster, 63, base=176, seed='gate')
        R.wall((1778, 184), (1778, -62), 90, 173, ashlar, base=90)
        R.poly([(1764, 173, 184), (1778, 173, 184), (1778, 173, -62), (1764, 173, -62)], pave, normal=(0, 1, 0))
    else:
        low = min(G(*a), G(*b), 168) - 70
        R.wall(a, b, low, TOP - 6, plaster, base=168, seed=('face', k))
        R.solid([up3(a, low), up3(b, low), up3(b, TOP), up3(a, TOP)])
    parapet(a, b, TOP, TOP, seed=('gate', k), gone=.06)
for x0, x1, z0, z1 in ((1701, 1764, -62, 184), (1600, 1701, -62, -1), (1802, 1862, 184, 362), (1600, 1802, 300, 362), (1701, 1802, 184, 201)):
    R.poly([(x0, TOP - 1, z0), (x1, TOP - 1, z0), (x1, TOP - 1, z1), (x0, TOP - 1, z1)], sandy, normal=(0, 1, 0))
    R.solid([(x0, TOP - 1, z0), (x1, TOP - 1, z0), (x1, TOP - 1, z1), (x0, TOP - 1, z1)])
R.poly([(1698, 171, 0), (1764, 173, 0), (1764, 173, 122), (1698, 171, 122)], pave, normal=(0, 1, 0))
R.solid([(1698, 171, 0), (1790, 173, 0), (1790, 173, 122), (1698, 171, 122)])
for s, z in ((0, -52), (1, 174)):  # the gate towers, eight-sided
    x, r, top = 1780, 55, 452
    low = min(G(x + 50, z), 168)
    frustum(ring(x, z, r + 14, 8, PI / 8), low - 70, ring(x, z, r + 2, 8, PI / 8), low + 40, ashlar, seed=('gf', s))
    out = ring(x, z, r, 8, PI / 8)
    R.prism(out, low + 34, top, plaster, sandy, base=low + 34, seed=('gt', s))
    R.block(ring(x, z, r + 5, 8, PI / 8), low - 40, top)
    for k, a, b, length, way, n in edges(out):
        parapet(a, b, top + 6, top + 6, seed=('gtp', s, k), gone=0 if s == 0 else .1)
        if n[0] > .1:
            window((a + b) / 2, n, top - 70, 13, 34, lit=.9)
            window((a + b) / 2, n, top - 165, 13, 34, lit=.3)
    if s == 0:  # still with its dome
        R.lathe(x, z, [(34, top), (34, top + 48), (39, top + 48), (39, top + 55), (34, top + 55)], 16, smooth_plaster)
        for k in range(4):
            t = PI / 4 + k * PI / 2
            window((x + 33.5 * math.sin(t), z + 33.5 * math.cos(t)), (math.sin(t), math.cos(t)), top + 12, 16, 28, OGIVE, frame=False)
        dome(x, z, top + 55, 34, 34, ONION, 16, colour=worn)
    else:  # its dome fell; a roof of reeds on posts keeps the watch dry
        for px, pz in square(x, z, 26, 26):
            R.box(px, pz, top, top + 64, 5, 5, pale_wood)
        R.lathe(x, z, [(54, top + 56), (0, top + 92)], 8, straw, turn=PI / 8, round_=False)
for z in (4, 118):
    R.on('fine', 'gate')
    bar((1766, 262, z), (1792, 262, z), 2.5, planks)
    lantern(1790, 254, z, 42)
R.on('shut', 'gate')  # without Open World the gate leads to the world's map: its doors are closed
for z0, z1 in ((107, 84), (84, 61), (38, 61), (15, 38)):
    R.quad(*DOOR, (1712, 169, z0), (1712, 169, z1), (1712, 279, z1), (1712, 279, z0), normal=(1, 0, 0))

# ---- the road and the old quarter ------------------------------------------------------------------------------------
R.on('mass', 'road')


def road_line(n=40):  # along the road's middle from the gate to the fork
    out = []
    for k in range(n + 1):
        x = 1778 + (2170 - 1778) * k / n
        i = int((x - X0) / STEP)
        f = (x - X0) / STEP - i
        zs = np.arange(-60, 200, 10.0)
        away = [np.interp((z - Z0) / STEP, np.arange(N), land[:, i, 2] * (1 - f) + land[:, i + 1, 2] * f) for z in zs]
        out.append((x, float(zs[int(np.argmin(away))])))
    z = np.convolve([60.0] * 4 + [q for _, q in out] + [out[-1][1]] * 4, np.ones(9) / 9, 'valid')
    return [(x, float(q)) for (x, _), q in zip(out, z)]


line = road_line()
for k, (p, q) in enumerate(zip(line, line[1:])):  # the old paving: whole by the gate, with gaps further on
    for s in range(3):
        if rnd('pave', k, s) > .04 + .5 * (k / len(line)) ** 1.5:
            drape([(p[0], p[1] - 36 + 24 * s), (q[0], q[1] - 36 + 24 * s), (q[0], q[1] - 12 + 24 * s), (p[0], p[1] - 12 + 24 * s)], pave, lift=1.6)
for k in range(3, len(line), 6):
    for s in (-1, 1):
        x, z = line[k][0], line[k][1] + 52 * s
        g = G(x, z)
        if rnd('post', k, s) > .2:
            R.box(x, z, g - 10, g + 26, 10, 10, ashlar, seed=k)
            R.box(x, z, g + 26, g + 31, 14, 14, ashlar, seed=k)
            R.block(square(x, z, 6, 6), g - 10, g + 31)
            if k < 24:
                lantern(x, g + 37, z, 34)

R.on('mass', 'old_quarter')
for i in range(4):
    for j in range(6):  # its streets ran as the city's still do
        x, z, k = 1935 + i * 108, -165 - j * 108, i * 6 + j
        if rnd('old', k) < .15 or min(grid(x, z, 2), grid(x + 50, z + 50, 2)) < 100:
            continue
        ruin(x + 8 * rnd(k, 'x'), z + 8 * rnd(k, 'z'), 62 + 26 * rnd(k, 'w'), 60 + 26 * rnd(k, 'd'), .06 * (rnd(k, 't') - .5), seed=('old', k), high=34 + 34 * rnd(k, 'h'))
        if rnd(k, 'p') > .6:
            palm(x + 50, z + 46, seed=k)
for n, (x, z) in enumerate(((1770, -330), (1800, -520), (1690, -470))):
    ruin(x, z, 80, 66, .1 * n, seed=('west', n), high=44)

# ---- the travelers' inn ----------------------------------------------------------------------------------------------
R.on('mass', 'inn')
ix, iz, iy = 1965, 490, 188.0
hx, hz, deep = 140, 120, 46
outer, inner = square(ix, iz, hx, hz), square(ix, iz, hx - deep, hz - deep)
for (k, a, b, length, way, n), (_, c, d, span, _, _) in zip(edges(outer), edges(inner)):
    if k == 2:  # its gate, to the road
        arch(a, b, iy - 2, iy + 44, 24, iy + 92, plaster, deep - 8, base=iy - 4, seed='inn')
        R.wall(a, b, iy - 80, iy - 2, ashlar)
    else:
        R.wall(a, b, iy - 80, iy + 92, plaster, base=iy - 4, seed=('inn', k))
        R.solid([up3(a, iy - 40), up3(b, iy - 40), up3(b, iy + 92), up3(a, iy + 92)])
    parapet(a, b, iy + 98, iy + 98, seed=('innp', k), gone=.04, deep=10)
    for q in range(4):
        if k != 2 or q in (0, 3):
            window(a + way * length * (q + .5) / 4, n, iy + 52, 15, 22, lit=.8)
    cells = round(span / 48) // 2 * 2 + 1  # arcades round its court
    for q in range(cells):
        p0, p1 = c + way * span * q / cells, c + way * span * (q + 1) / cells
        gate = k == 2 and q == cells // 2
        arch(p1, p0, iy, iy + 44, min(span / cells / 2 - 4, 20), iy + 92, smooth_plaster, 8, seed=('court', k, q))
        if not gate:
            back0, back1 = p0 + n * 22, p1 + n * 22
            R.wall(back1, back0, iy, iy + 80, smooth_plaster, tint=(.6, .54, .47))
            window((back0 + back1) / 2, -n, iy, 18, 38, DOOR, frame=False)
    R.poly([up3(p, iy + 92) for p in (a, b, d, c)], sandy, normal=(0, 1, 0))
    R.solid([up3(p, iy + 92) for p in (a, b, d, c)])
R.poly([up3(p, iy + .5) for p in outer], pave, normal=(0, 1, 0))
R.solid([up3(p, iy + .5) for p in outer])
for k, (x, z) in enumerate(square(ix, iz, hx - 8, hz - 8)):
    R.box(x, z, iy - 70, iy + 112, 50, 50, plaster, base=iy - 4, top=sandy, seed=('it', k))
    R.lathe(x, z, [(23, iy + 112), (23, iy + 118), (20, iy + 118)], 12, smooth_plaster)
    dome(x, z, iy + 118, 20, 18, BOWL, 12)
    R.block(square(x, z, 25, 25), iy - 40, iy + 112)
R.lathe(ix, iz, [(17, iy), (17, iy + 14), (12, iy + 14), (12, iy + 4)], 12, ashlar)  # the well
R.block(square(ix, iz, 17, 17), iy, iy + 14)
R.on('fine', 'inn')
for s in (-1, 1):
    R.box(ix + 14 * s, iz, iy, iy + 44, 4, 4, pale_wood)
    lantern(ix + 32 * s, iy + 62, iz - hz - 6, 38)
bar((ix - 18, iy + 44, iz), (ix + 18, iy + 44, iz), 2.5, pale_wood)
for x, z in ((ix - 60, iz + 46), (ix + 62, iz + 40), (ix - 165, iz - 60), (ix - 170, iz + 70), (ix + 170, iz - 30), (ix + 60, iz - 160), (ix - 62, iz - 165)):
    palm(x, z, y=iy if abs(x - ix) < 100 and abs(z - iz) < 90 else None)
for k, (x, z, cell) in enumerate(((ix - 92, iz - 178, (.02, .10, .46, .26)), (ix + 100, iz - 186, (.02, .42, .32, .62)), (ix - 208, iz + 4, (.64, .40, .98, .66)))):
    g = G(x, z)  # traders' awnings before it
    for px, pz in square(x, z, 32, 22, .2 * k):
        R.box(px, pz, g - 6, g + 46, 4, 4, pale_wood)
    R.quad('e03t04', cell, *[(p[0], g + (40 if i < 2 else 54), p[1]) for i, p in enumerate(square(x, z, 38, 28, .2 * k))], normal=(0, 1, 0))
    R.box(x, z, g - 4, g + 16, 44, 14, planks, turn=.2 * k)
    for m in range(3):
        R.box(x - 26 + 24 * m, z + 34 * (1 if m % 2 else -1), g - 3, g + 15, 16, 16, crate, turn=m)
R.on('mass', 'inn')
for k in range(8):  # the track down to its gate
    za, zb = iz - hz - 4 - 32.5 * k, iz - hz - 4 - 32.5 * (k + 1)
    drape([(ix - 20, zb), (ix + 20, zb), (ix + 20, za), (ix - 20, za)], pave, lift=1.4, tint=(.95, .88, .75))

# ---- the water -------------------------------------------------------------------------------------------------------
R.on('mass', 'aqueduct')
wx, wz = 1566, -250  # the water house, against the wall over the canal's fall
wy = G(wx, wz)
R.box(wx, wz, wy - 70, wy + 30, 150, 150, ashlar, seed='wh')
house_ = square(wx, wz, 66, 66)
R.prism(house_, wy + 20, wy + 128, plaster, sandy, base=wy + 22, seed='wh')
R.block(square(wx, wz, 75, 75), wy - 40, wy + 30)
R.block(house_, wy + 30, wy + 128)
for k, a, b, length, way, n in edges(house_):
    parapet(a, b, wy + 132, wy + 132, seed=('whp', k), gone=.05, deep=9)
    for s in (33, 99):
        window(a + way * s, n, wy + 62, 24, 40, OGIVE)
R.lathe(wx, wz, [(52, wy + 128), (52, wy + 150), (57, wy + 150), (57, wy + 157), (50, wy + 157)], 16, smooth_plaster)
dome(wx, wz, wy + 157, 50, 38, BOWL, 20, colour=worn)
start, end = np.array([wx + 40.0, wz - 66.0]), np.array([2560.0, -1560.0])
length = np.linalg.norm(end - start)
way = (end - start) / length
side = np.array([-way[1], way[0]])
turn = math.atan2(-way[1], way[0])
spans = round(length / 92)
pitch = length / spans
GAP = (7, 8)  # the pier that fell was between these two spans


def bed(s):  # the water's height: it has to run down to the city
    return 292 + 24 * s / length


for k in range(spans + 1):
    m, y = start + way * k * pitch, bed(k * pitch)
    g = min(G(*(m + side * o)) for o in (-16, 16))
    if k == GAP[1]:
        for layer in range(3):
            R.box(*m, g - 20, g + 14 + 5 * layer, 44 - 6 * layer, 36 - 5 * layer, ashlar, turn=turn + .1 * layer, tint=OLD)
        rubble(*m, 70, 26, seed='pier', big=1.3)
    elif y - 20 > g:
        R.box(*m, g - 45, g + 16, 34, 44, ashlar, turn=turn, seed=k)
        R.box(*m, g + 10, y - 14, 24, 30, courses, turn=turn, base=g, seed=k)
        R.block(square(*m, 13, 18, turn), g - 40, y - 14)
for k in range(spans):
    y0, y1 = bed(k * pitch), bed((k + 1) * pitch)
    p0, p1 = start + way * k * pitch, start + way * (k + 1) * pitch
    if k in GAP:  # the wooden trough, on trestles
        for o in (-11, 11):
            bar(up3(p0 + side * o, y0 + 3), up3(p1 + side * o, y1 + 3), 2, grey_wood, down=10)
        R.poly([up3(p0 - side * 11, y0 - 6), up3(p0 + side * 11, y0 - 6), up3(p1 + side * 11, y1 - 6), up3(p1 - side * 11, y1 - 6)], grey_wood, normal=(0, 1, 0))
        for t in ((.3, .65, .95) if k == GAP[0] else (.35, .7)):
            m = p0 + (p1 - p0) * t
            g = min(G(*(m + side * 26)), G(*(m - side * 26)))
            y = y0 + (y1 - y0) * t - 7
            for o in (-1, 1):
                bar(up3(m + side * 26 * o, g - 10), up3(m + side * 9 * o, y), 3, grey_wood)
            for v in (.3, .6):
                bar(up3(m - side * (26 - 17 * v), g + (y - g) * v), up3(m + side * (26 - 17 * v), g + (y - g) * v), 2, grey_wood)
    else:
        r, K = pitch / 2 - 12, 8
        bow = [(pitch / 2 - r * math.cos(PI * q / K), min(y0, y1) - 20 - r * (1 - math.sin(PI * q / K))) for q in range(K + 1)]
        whole = [(0, bow[0][1])] + bow + [(pitch, bow[-1][1])]
        for o in (1, -1):
            n = side * o
            n3 = (n[0], 0, n[1])
            for (u0, v0), (u1, v1) in zip(whole, whole[1:]):
                q0, q1 = p0 + way * u0 + n * 15, p0 + way * u1 + n * 15
                h0, h1 = y0 + (y1 - y0) * u0 / pitch + 14, y0 + (y1 - y0) * u1 / pitch + 14
                R.poly([up3(q0, v0), up3(q1, v1), up3(q1, h1), up3(q0, h0)], courses, normal=n3, base=0, seed=k)
            a, b = p0 + n * 15, p1 + n * 15
            R.poly([up3(a + n * 3, y0 - 8), up3(b + n * 3, y1 - 8), up3(b + n * 3, y1), up3(a + n * 3, y0)], ledge, normal=n3)
            R.poly([up3(a + n * 3, y0), up3(b + n * 3, y1), up3(b, y1), up3(a, y0)], ledge, normal=(0, 1, 0))
            R.poly([up3(a, y0 + 14), up3(b, y1 + 14), up3(b - n * 6, y1 + 14), up3(a - n * 6, y0 + 14)], ledge, normal=(0, 1, 0))
            R.poly([up3(a - n * 6, y0 - 4), up3(b - n * 6, y1 - 4), up3(b - n * 6, y1 + 14), up3(a - n * 6, y0 + 14)], mason, normal=(-n[0], 0, -n[1]))
        for (u0, v0), (u1, v1) in zip(bow, bow[1:]):  # the arch from below
            a, b = p0 + way * u0, p0 + way * u1
            R.poly([up3(a + side * 15, v0), up3(a - side * 15, v0), up3(b - side * 15, v1), up3(b + side * 15, v1)], brick, u_axis=(side[0], 0, side[1]), normal=(way[0] * (pitch / 2 - u0) * .01, -1, way[1] * (pitch / 2 - u0) * .01))
        R.solid([up3(p0 + side * 15, y0 + 14), up3(p1 + side * 15, y1 + 14), up3(p1 - side * 15, y1 + 14), up3(p0 - side * 15, y0 + 14)])
    R.on('water', 'aqueduct')
    R.quad('e03b11', (0, 0, 1, 1), up3(p0 - side * 9.5, y0 + 3), up3(p0 + side * 9.5, y0 + 3), up3(p1 + side * 9.5, y1 + 3), up3(p1 - side * 9.5, y1 + 3), normal=(0, 1, 0))
    R.on('mass', 'aqueduct')
sx, sz = end + way * 34  # the spring
sy = bed(length)
R.prism(square(sx, sz, 44, 44, turn), G(sx, sz) - 60, sy + 52, plaster, sandy, base=sy - 30, seed='spring')
R.lathe(sx, sz, [(34, sy + 52), (34, sy + 60), (30, sy + 60)], 14, smooth_plaster)
dome(sx, sz, sy + 60, 30, 24, BOWL, 14, colour=worn)
for k in range(9):
    a = 2 * PI * k / 9
    palm(sx + (80 + 40 * rnd('sp', k)) * math.sin(a), sz + (80 + 40 * rnd('sq', k)) * math.cos(a), seed=k)

# ---- the old palace --------------------------------------------------------------------------------------------------
px, pz, py = 3000.0, 200.0, 456.0
hx, hz = 400.0, 330.0
zc = 180.0  # the stair's middle
R.on('mass', 'palace_foot')
for k, a, b, length, way, n in edges(square(px, pz, hx, hz)):  # the terrace it stands on
    bays = round(length / 110)
    for q in range(bays):
        c, d = a + way * length * q / bays, a + way * length * (q + 1) / bays
        m = (c + d) / 2
        low = min(G(*(v + n * 60)) for v in (c, m, d)) - 60
        lean = n * (py - low) * .12
        foot = [up3(c + lean, low), up3(d + lean, low), up3(d, py), up3(c, py)]
        R.poly(foot, old_plaster if q % 3 else ashlar, normal=(n[0], .12, n[1]), base=py - 208, seed=('pf', k, q), tint=OLD)
        R.solid(foot)
        if q:
            buttress(*(c + n * 3), n, low, py - 16 - 40 * rnd('pb', k, q), 34, 60, tint=OLD, seed=q)
        if k != 3 or abs(m[1] - zc) > 100:
            if rnd('pp', k, q) > .42:
                parapet(c, d, py + 4, py + 4, seed=('pp', k, q), gone=.5, tint=OLD)
            else:
                rubble(*(m - n * 12), 30, 5, seed=('ppr', k, q), y=py, big=1.1)
R.poly([up3(p, py) for p in square(px, pz, hx, hz)], pave, normal=(0, 1, 0), tint=(.9, .82, .7))
R.solid([up3(p, py) for p in square(px, pz, hx, hz)])
R.on('mass', 'palace_stair')
x0, x1 = 2235.0, px - hx
y0 = G(x0 - 10, zc) - 4
steps = 40
for k in range(steps):
    a, b = x0 + (x1 - x0) * k / steps, x0 + (x1 - x0) * (k + 1) / steps
    y, rise = y0 + (py - y0) * (k + 1) / steps, (py - y0) / steps
    low = min(G(u, zc + v) for u in (a, b) for v in (-80, 80)) - 40
    R.wall((a, zc - 62), (a, zc + 62), y - rise - 2, y, mason, tint=OLD)
    R.poly([(a, y, zc - 62), (b, y, zc - 62), (b, y, zc + 62), (a, y, zc + 62)], pave, normal=(0, 1, 0), tint=(.92, .84, .72))
    if k % 4 == 0:  # its flanks, in bigger steps
        e = min(x1, a + 4 * (b - a))
        top = y + 3 * rise + 12
        for s in (-1, 1):
            c, d = (a, e) if s > 0 else (e, a)
            R.wall((c, zc + 76 * s), (d, zc + 76 * s), low - 30, top, old_plaster, base=py - 416, seed=s, tint=OLD)
            R.wall((d, zc + 62 * s), (c, zc + 62 * s), y - rise, top, mason, tint=OLD)
            R.wall((a, zc + 62 * s) if s > 0 else (a, zc - 76), (a, zc + 76 * s) if s > 0 else (a, zc - 62), y - 5 * rise, top, mason, tint=OLD)
            R.poly([(a, top, zc + 62 * s), (e, top, zc + 62 * s), (e, top, zc + 76 * s), (a, top, zc + 76 * s)], rough, normal=(0, 1, 0), tint=OLD)
R.solid([(x0, y0, zc - 62), (x1, py, zc - 62), (x1, py, zc + 62), (x0, y0, zc + 62)])
for s in (-1, 1):
    R.solid([(x0, y0 - 60, zc + 69 * s), (x1, y0 - 60, zc + 69 * s), (x1, py + 16, zc + 69 * s), (x0, y0 + 20, zc + 69 * s)])
for k, (x, highs) in enumerate(((2250, (120, 64)), (2350, (108, 30)), (2450, (120, 46)), (2550, (76, 120)))):  # pillars along it, most of them broken
    for s, high in zip((-1, 1), highs):
        z = zc + 69 * s
        g = y0 + (py - y0) * (x - x0) / (x1 - x0) + 22
        R.box(x, z, g - 10, g + 14, 24, 24, ashlar, tint=OLD)
        R.lathe(x, z, [(8.5, g + 14), (8, g + high)] + ([(13, g + 4 + high), (13, g + 12 + high), (0, g + 12 + high)] if high > 100 else [(0, g + high - 5)]), 10, courses, tint=OLD)


def minaret(x, z, y, r, high, stands=1.0, seed=0):
    """A slender tower of the palace: `stands` is how much of it still does."""
    sides, cut = 16, high * stands
    R.box(x, z, y - 30, y + high * .16, r * 2.5, r * 2.5, old_plaster, base=y, tint=OLD, seed=seed)
    R.block(square(x, z, r * 1.25, r * 1.25), y - 30, y + high * .16)
    R.block(ring(x, z, r, 8), y + high * .16, y + cut)
    body = [(1.2, .16), (1, .19), (.94, .4), (.9, .6), (1.06, .61), (1.4, .655), (1.4, .685), (1.28, .685), (1.28, .67), (.72, .67), (.70, .86), (.92, .88), (.92, .9), (.74, .9)]
    body = [(r * a, y + high * b) for a, b in body]
    if stands < 1:
        fine = []  # in short pieces, so that it can break anywhere
        for (r0, y0), (r1, y1) in zip(body, body[1:]):
            n = max(1, math.ceil((y1 - y0) / 26))
            fine += [(r0 + (r1 - r0) * k / n, y0 + (y1 - y0) * k / n) for k in range(n)]
        fine = [p for p in fine if p[1] < y + cut + 60]
        edge = [cut + 30 * math.sin(2 * PI * s / sides + 9 * rnd(seed, 'p')) + 34 * (rnd(seed, 'e', s // 2) - .5) for s in range(sides)]
        R.lathe(x, z, fine, sides, courses, keep=lambda s, k: fine[k + 1][1] < y + edge[s], tint=OLD, seed=seed)
        R.lathe(x, z, [(p[0] - 7, p[1]) for p in fine], sides, rough, keep=lambda s, k: fine[k + 1][1] < y + edge[s], tint=(.8, .74, .66), seed=seed)
        R.poly([up3(p, y + cut - 66) for p in ring(x, z, r * .9, 8)], rough, normal=(0, 1, 0), tint=(.4, .36, .3))
        return
    R.lathe(x, z, body, sides, courses, tint=mix(OLD, (1, 1, 1), .35), seed=seed)
    for k in range(4):
        t = k * PI / 2 + PI / 4
        n = (math.sin(t), math.cos(t))
        window((x + r * .7 * n[0], z + r * .7 * n[1]), n, y + high * .70, r * .62, high * .13, OGIVE, frame=False)
        window((x + r * .95 * n[0], z + r * .95 * n[1]), n, y + high * .34, r * .4, high * .05, frame=False)
    dome(x, z, y + high * .9, r * .74, r * .9, ONION, sides, colour=worn)


R.on('mass', 'palace_towers')
for k, (dx, dz, r, high, stands) in enumerate((  # as in the old picture: four about the dome, four at the terrace's corners
        (-215, -205, 34, 420, 1.0), (-215, 205, 34, 420, 1.0), (215, -205, 34, 420, .52), (215, 205, 34, 420, 1.0),
        (-372, -302, 26, 300, 1.0), (-372, 302, 26, 300, .36), (372, -302, 26, 300, 1.0), (372, 302, 26, 300, .62))):
    minaret(px + dx, pz + dz, py, r, high, stands, seed=('min', k))
    if stands < 1:
        rubble(px + dx - 40 * np.sign(dx), pz + dz - 36 * np.sign(dz), 80, 16, seed=('fall', k), y=py, big=1.3)
R.on('mass', 'palace')
half, hall = 165.0, 190.0
top = py + hall


def broke(a):  # > 0 on the side that fell in, to the north-east
    return math.cos(a - 2.2)


corners = square(px, pz, half, half)
for k, a, b, length, way, n in edges(corners):  # the great hall: a deep arch in each side
    arch(a, b, py, py + 78, 52, top, old_plaster, 40, base=py, seed=('hall', k), soffit=old_brick)
    i, j = a + way * (half - 70) - n * 40, a + way * (half + 70) - n * 40
    R.wall(i, j, py, py + 140, old_plaster, base=py, tint=(.6, .55, .48), seed=k)
    window((i + j) / 2, n, py, 52, 92, OGIVE, frame=False)
    for s in (34, 70, 260, 296):
        window(a + way * s, n, py + 38, 20, 52, OGIVE)
        window(a + way * s, n, py + 118, 20, 34)
    parapet(a, b, top + 6, top + 6, seed=('hp', k), gone=.4 if k in (1, 2) else .18, tint=OLD)
    for s in (14, length - 14):
        buttress(*(a + way * s), n, py - 10, top - 18, 36, 20, tint=OLD, seed=k)
R.poly([up3(p, top) for p in corners], sandy, normal=(0, 1, 0), tint=OLD)
R.block(corners, py, top)
for x, z in square(px, pz, half - 34, half - 34):  # small domes over the corners
    if x > px and z < pz:
        rubble(x, z, 40, 9, seed='corner', y=top)
    else:
        dome(x, z, top, 30, 26, BOWL, 12, colour=worn)
r, high, sides = 138.0, 178.0, 40
R.lathe(px, pz, [(r + 8, top), (r + 8, top + 12), (r, top + 12), (r, top + 66), (r + 9, top + 66), (r + 9, top + 76), (r - 2, top + 76)], 32, old_plaster, tint=OLD)
for k in range(16):  # light came in round its foot
    t = 2 * PI * (k + .5) / 16
    window((px + (r - .6) * math.sin(t), pz + (r - .6) * math.cos(t)), (math.sin(t), math.cos(t)), top + 20, 24, 38, OGIVE, frame=False)
bow = [(1.0, 0), (1.03, .1), (1.015, .17), (.968, .34)] + BOWL[3:9]
bow = [((a0 + a1) / 2 if half_ else a0, (b0 + b1) / 2 if half_ else b0) for (a0, b0), (a1, b1) in zip(bow, bow[1:]) for half_ in (0, 1)] + [bow[-1]]
limit = [.40 + .8 * (1 - max(broke(2 * PI * (s + .5) / sides), 0)) ** 1.2 + .2 * (rnd('dome', s) - .5) + .14 * (rnd('dome', s // 4, 'b') - .5) for s in range(sides)]


def keep(s, k):
    return broke(2 * PI * (s + .5) / sides) < .05 or bow[k + 1][1] < limit[s]


whole = [(a * r, top + 76 + b * high) for a, b in bow]
R.lathe(px, pz, whole, sides, smooth_plaster, keep=keep, colour=worn)
R.lathe(px, pz, [(a - 10, b - 4) for a, b in whole], sides, old_brick, keep=keep, tint=(.26, .22, .20))
R.lathe(px, pz, [(a * r, top + 76 + b * high) for a, b in BOWL[8:]], sides, smooth_plaster, keep=lambda s, k: broke(2 * PI * (s + .5) / sides) < .25, colour=worn)
for s in range(20):  # its ribs, some of which stand by themselves
    t = 2 * PI * s / 20
    bare = broke(t) > .05
    if bare and s % 4 == 1:
        continue
    out, across = np.array([math.sin(t), math.cos(t)]), np.array([math.cos(t), -math.sin(t)]) * 4
    for (r0, y0), (r1, y1) in list(zip(whole, whole[1:]))[:8 + int(8 * rnd('rib', s)) if bare else None]:
        def at(o, y, q):
            return (px + out[0] * o + across[0] * q, y, pz + out[1] * o + across[1] * q)
        R.poly([at(r0 + 5, y0, 1), at(r0 + 5, y0, -1), at(r1 + 5, y1, -1), at(r1 + 5, y1, 1)], mason, normal=(out[0], (r0 - r1) / max(y1 - y0, 1), out[1]), tint=OLD)
        for q in (1, -1):
            R.poly([at(r0 + 5, y0, q), at(r1 + 5, y1, q), at(r1 - 12, y1, q), at(r0 - 12, y0, q)], mason, normal=(across[0] * q, 0, across[1] * q), tint=OLD)
rubble(px + 250, pz - 120, 110, 40, seed='dome', y=py, big=1.8)
rubble(px + 60, pz - 60, 70, 18, seed='dome2', y=top, big=1.5)
R.on('mass', 'palace_court')  # the colonnade before the hall
for s in (-1, 1):
    for k in range(6):
        x, z = px - 360 + 34 * k, pz - 20 + 118 * s
        luck = rnd('col', s, k)
        stands = luck > .4
        high = 92 if stands else 92 * luck * 1.8
        R.box(x, z, py, py + 10, 20, 20, ashlar, tint=OLD)
        R.lathe(x, z, [(7.5, py + 10), (6.8, py + 10 + high)] + ([(12, py + 110), (0, py + 110)] if stands else [(0, py + 8 + high)]), 8, courses, tint=OLD)
        R.block(square(x, z, 8, 8), py, py + 10 + high)
        if stands and k < 5 and rnd('col', s, k + 1) > .4:
            R.box(x + 17, z, py + 110, py + 124, 46, 16, mason, tint=OLD, seed=k)
    rubble(px - 290, pz - 20 + 150 * s, 70, 14, seed=('court', s), y=py)
for k in range(30):
    a, f = 2 * PI * rnd('pal', k), .75 + .25 * rnd('pal', k, 'f')
    x, z = px + (hx - 30) * math.sin(a) * f, pz + (hz - 30) * math.cos(a) * f
    if max(abs(x - px), abs(z - pz)) > half + 45:
        scrub(x, z, 18 + 12 * f, y=py)
        if k % 4 == 0:
            palm(x + 20, z, y=py, seed=k)
for k in range(10):
    a = 2 * PI * k / 10 + .3
    x, z = px + (hx + 120) * math.sin(a), pz + (hz + 120) * math.cos(a)
    if abs(z - zc) > 120 or x > px:
        rubble(x, z, 60, 5, seed=('slope', k), big=1.6)
for dz in (-205, 205):  # somebody still keeps a light on the old height
    lantern(px - 215 - 40, py + 420 * .71, pz + dz, 46)

# ---- the harbour -----------------------------------------------------------------------------------------------------


cast = smooth_plaster.tinted((.27, .27, .29))  # iron with a hundred coats of paint
oak = Style('e03b08', [(.01, .01, .49, .48)], 40, 40, tint=(1.25, 1.05, .9))


def cannon(x, z, y, out, shot):
    """A plain iron gun on a ship's carriage of wood, four small wheels under it; it points `out` from (x, z), where its trunnions are.
    `shot`: which side its balls lie on, the pile's width, how many are piled, and where loose ones lie."""
    T = Region(lambda *_: 0, R.pictures)  # made with its barrel along z, then stood in its place
    T.dark = False
    size, away = .85, np.array([out[0], 0, out[1]])
    stand = np.stack([np.array([away[2], 0, -away[0]]), np.array([0, 1, 0]), away])

    def lay(turn, at=(0, 0, 0)):  # what was made since the last time
        for parts in T.parts.values():
            for picture, (points, normals, uvs, colours, triangles, _) in parts.items():
                put = (np.array(points, float) @ np.array(turn, float) + at) * size
                R.put(picture, put @ stand + (x, y, z), np.array(normals, float) @ np.array(turn, float) @ stand, uvs, colours, triangles)
        T.parts = {}

    T.lathe(0, 0, [(0, -23.2), (1.3, -22.9), (2.2, -22.1), (2.6, -20.9), (2.2, -19.6), (1.4, -18.8), (1.4, -18.2), (2.4, -17.5), (6, -17), (7, -16), (7, -13.6), (6.2, -13), (6, -5), (6.5, -4.8), (6.5, -2.8), (5.6, -2.6),
                   (5.1, 8), (5.6, 8.2), (5.6, 10), (4.9, 10.2), (4.2, 23), (4.6, 23.6), (5.6, 26.5), (5.3, 28), (3.1, 28), (2.9, 27.8), (2.9, 20), (0, 20)], 16, cast,
            colour=lambda p: (.03, .03, .03) if p[1] > 19 and math.hypot(p[0], p[2]) < 3 else cast.tint)
    lay([(1, 0, 0), (0, 0, 1), (0, -1, 0)], (0, 14, 0))
    T.lathe(0, 0, [(0, -10.3), (2, -10.3), (2, 10.3), (0, 10.3)], 10, cast)  # trunnions
    lay([(0, -1, 0), (1, 0, 0), (0, 0, 1)], (0, 14, 0))
    for side in (-1, 1):
        for back, front, high in ((-3.5, 11, 14), (-9.5, -3.5, 11), (-15.5, -9.5, 8.5), (-21, -15.5, 6.5)):  # its cheeks go down in steps
            T.box(side * 8, (back + front) / 2, 3.5, high, 3.4, front - back, oak)
        T.box(side * 8, 0, 13.9, 16.5, 3.8, 5.6, cast)  # an iron band holds each trunnion down
    T.box(0, -5, 4.5, 6, 13, 31, oak)
    T.box(0, -13.5, 6, 7.4, 6, 7, oak)  # the wedge under its breech
    for at in (-14, 6.5):
        T.box(0, at, 2.8, 5.8, 27, 3.6, oak)
    lay(np.eye(3))
    for at in (-14, 6.5):
        for side in (-1, 1):
            T.lathe(0, 0, [(0, -1.6), (4.3, -1.6), (4.3, 1.6), (0, 1.6)], 12, oak)
            T.lathe(0, 0, [(0, -2.6), (1.2, -2.6), (1.2, 2.6), (0, 2.6)], 8, cast)
            lay([(0, -1, 0), (1, 0, 0), (0, 0, 1)], (side * 11.6, 4.3, at))
    ball, (side, wide, count, loose) = 2.6, shot
    pile = [(28 - ball * (2 * k + row + layer), ball * (1 + 1.633 * layer), -1.5 - ball * (1.732 * row + .577 * layer))
            for layer in range(wide) for row in range(wide - layer) for k in range(wide - layer - row)]
    for p, h, q in pile[:count] + [(p, ball, q) for p, q in loose]:
        T.lathe(0, 0, [(ball * math.sin(PI * k / 6), -ball * math.cos(PI * k / 6)) for k in range(7)], 10, cast)
        lay(np.eye(3), (side * p, h, q))
    near, far = sorted((side * 15, side * 30))
    R.block([tuple((np.array([p, 0, q]) * size @ stand + (x, 0, z))[[0, 2]]) for p, q in ((near, 1), (far, 1), (far, -12), (near, -12))], y - 4, y + (9 if count > 4 else 4))
    R.block([tuple((np.array([p, 0, q]) * size @ stand + (x, 0, z))[[0, 2]]) for p, q in ((-13, 12), (13, 12), (13, -22), (-13, -22))], y - 4, y + 15)


def mole(points, wide, top, where, seed, guns=()):
    """A stone arm into the sea: battered sides, a walk, a parapet and tipped rocks on the open side (the right); `guns`: the stretches with a cannon, and its shot."""
    R.on('mass', where)
    pts = [np.array(p, float) for p in points]
    ways = [(b - a) / np.linalg.norm(b - a) for a, b in zip(pts, pts[1:])]
    right = []
    for k in range(len(pts)):
        w = ways[min(k, len(ways) - 1)] + ways[max(k - 1, 0)]
        right.append(np.array([-w[1], w[0]]) / np.linalg.norm(w))
    half = wide / 2
    for k, (a, b, na, nb) in enumerate(zip(pts, pts[1:], right, right[1:])):
        for s in (1, -1):
            c = [up3(a + na * s * (half + 30), -130), up3(b + nb * s * (half + 30), -130), up3(b + nb * s * half, top), up3(a + na * s * half, top)]
            R.poly(c, mossy, normal=((na + nb)[0] * s, .4, (na + nb)[1] * s), base=-32, seed=(seed, k))
            R.solid(c)
        walk = [up3(v, top) for v in (a + na * half, b + nb * half, b - nb * half, a - na * half)]
        R.poly(walk, pave, normal=(0, 1, 0), seed=k)
        R.solid(walk)
        p, q = a + na * half, b + nb * half
        long = np.linalg.norm(q - p)
        parapet(p, q, top + 6, top + 6, seed=(seed, k), gone=.22, tint=(.95, .92, .86), gap=(long / 2 - 14, long / 2 + 14) if k in guns else None)
        if k in guns:
            out = np.array([p[1] - q[1], q[0] - p[0]]) / long
            R.on('fine', where + '_guns')
            cannon(*((p + q) / 2 - out * 12), top, out, guns[k])
            R.on('mass', where)
        kerb(a + na * half, b + nb * half, top, drawn=False)
        kerb(b - nb * half, a - na * half, top)
        count = int(np.linalg.norm(b - a) // 34)
        for q in range(count):
            f = (q + rnd(seed, k, q)) / count
            m = a + (b - a) * f + (na + (nb - na) * f) * (half + 24 + 34 * rnd(seed, k, q, 'o'))
            rock(*m, 15 + 17 * rnd(seed, k, q, 's'), -60, -16 + 26 * rnd(seed, k, q, 'h'), (seed, k, q))
        if k % 2 == 1:
            R.lathe(*(b - nb * (half - 10)), [(5, top), (4, top + 12), (6.5, top + 15), (0, top + 17)], 8, ashlar, tint=(.7, .7, .7))


def footing(x, z, r, sides, y, where, seed, way):  # a mole's head; `way`: where the mole comes to it
    R.on('mass', where)
    turn = PI / sides
    frustum(ring(x, z, r + 24, sides, turn), -130, ring(x, z, r, sides, turn), y, mossy, seed=seed)
    R.poly([up3(p, y) for p in ring(x, z, r, sides, turn)], pave, normal=(0, 1, 0))
    R.solid([up3(p, y) for p in ring(x, z, r, sides, turn)])
    R.block(ring(x, z, r + 12, sides, turn), -60, y, lid=False)
    for k, a, b, length, along, n in edges(ring(x, z, r, sides, turn)):
        if n @ way < .9:
            kerb(a, b, y)


mole([(-930, -1140), (-1120, -1180), (-1310, -1190), (-1490, -1165), (-1650, -1100), (-1775, -1000), (-1850, -880)], 78, 34, 'mole_n', 'mn', guns={1: (-1, 3, 10, ()), 2: (1, 2, 4, ((17.2, -6),)), 3: (-1, 3, 7, ())})
mole([(-1865, 965), (-1815, 1095), (-1720, 1205), (-1590, 1285), (-1440, 1330), (-1251, 1350)], 78, 34, 'mole_s', 'ms', guns={1: (1, 1, 1, ((21.8, -9), (17.5, -3))), 2: (-1, 3, 9, ()), 3: (1, 3, 6, ())})
lx, lz, ly = -1868.0, -835.0, 34.0  # the light
footing(lx, lz, 84, 8, ly, 'light', 'light', (0, -1))
R.box(lx, lz, ly, ly + 70, 104, 104, plaster, top=sandy, base=ly, seed='lb')
R.block(square(lx, lz, 52, 52), ly, ly + 70)
for k, a, b, length, way, n in edges(square(lx, lz, 52, 52)):
    parapet(a, b, ly + 76, ly + 76, seed=('lp', k), gone=.05, deep=8)
    if k == 1:
        window((a + b) / 2, n, ly, 22, 42, DOOR)
    else:
        window((a + b) / 2, n, ly + 30, 16, 22, lit=.9)
frustum(ring(lx, lz, 40, 8, PI / 8), ly + 68, ring(lx, lz, 31, 8, PI / 8), ly + 236, banded, seed='ls')
R.block(ring(lx, lz, 37, 8, PI / 8), ly + 70, ly + 236)
for k in range(5):  # a stair winds up in it
    window((lx + (36.2 - k) * math.sin(PI / 4 * k), lz + (36.2 - k) * math.cos(PI / 4 * k)), (math.sin(PI / 4 * k), math.cos(PI / 4 * k)), ly + 96 + 24 * k, 10, 18, frame=False)
R.lathe(lx, lz, [(31, ly + 234), (46, ly + 250), (46, ly + 258), (42, ly + 258), (42, ly + 252), (0, ly + 252)], 16, smooth_plaster)
for k in range(8):
    t = PI / 8 + k * PI / 4
    R.lathe(lx + 24 * math.sin(t), lz + 24 * math.cos(t), [(3.5, ly + 250), (3.2, ly + 296)], 6, courses)
R.lathe(lx, lz, [(0, ly + 294), (33, ly + 294), (33, ly + 304), (27, ly + 304)], 16, smooth_plaster)
dome(lx, lz, ly + 304, 27, 25, ONION, 16, colour=worn)
R.lathe(lx, lz, [(13, ly + 252), (16, ly + 262), (9, ly + 264), (0, ly + 266)], 10, planks)
lantern(lx, ly + 274, lz, 150)
R.halo(lx, ly + 276, lz, 60)
cx, cz = -1875, 925  # the chain tower across from it
footing(cx, cz, 78, 8, 34, 'chain', 'chain', (0, 1))
tower(cx, cz, 44, 176, cap='bowl', low=34, seed='chain', batter=8)
lantern(cx - 20, 232, cz - 40, 50)
R.on('mass', 'sea_wall')
for only, high in (('@town', 50), ('@beside', 70)):  # the dock street ended in the air at both its ends
    R.on('mass', 'sea_wall' + only)
    for z, out, west in ((1404, 1, -1262), (-1104, -1, -1004)):
        prof = [(west, 20), (-800, 20), (-700, high), (-600, high), (-560, high + 20 if out > 0 else 70)]
        for (xa, ya), (xb, yb) in zip(prof, prof[1:]):
            for o, style, low, sign in ((0, mossy, -150, out), (-22 * out, mason, -24, -out)):
                R.poly([(xa, ya + low, z + o), (xb, yb + low, z + o), (xb, yb + 16, z + o), (xa, ya + 16, z + o)], style, normal=(0, 0, sign), base=-32 if o == 0 else None, seed=(out, xa))
            R.poly([(xa, ya + 16, z), (xb, yb + 16, z), (xb, yb + 16, z - 22 * out), (xa, ya + 16, z - 22 * out)], ashlar, normal=(0, 1, 0))
            R.solid([(xa, -60, z - out * 11), (xb, -60, z - out * 11), (xb, yb + 40, z - out * 11), (xa, ya + 40, z - out * 11)])
for (xa, ya), (xb, yb) in (((-1262, 19.5), (-800, 19.5)), ((-800, 19.5), (-700, 69.5)), ((-700, 69.5), (-600, 69.5))):  # the harbour's own map stops a hundred units short
    R.poly([(xa, ya, 1298), (xb, yb, 1298), (xb, yb, 1404), (xa, ya, 1404)], pave, normal=(0, 1, 0))
    R.solid([(xa, ya, 1298), (xb, yb, 1298), (xb, yb, 1404), (xa, ya, 1404)])

# The shop at the docks' south end. The harbour has it, open at the back; in the town's map stood a front and a roof with nothing
# behind them, good for a look from the street. So the harbour's own stands there too, made as large as that stand-in, whose place
# the town's ground and walls still keep, and both have a back.
SHOP = ('cube53_1', 'cyl307', 'cube123', 'hiyoke__a7f', 'win1', 'win2__cf', 'kanban1_1', 'kanban1', 'obj113')
GABLE = [(-1260, 130), (-1240, 140), (-1207, 148), (-1185, 150), (-1163, 148), (-1129, 140), (-1110, 130), (-1110, 119.5), (-1089, 122.5), (-1065, 125.7), (-1042, 122.5), (-1018, 114.1), (-1000, 100)]
YARD = [(-1000, 100, 19.5), (-800, 100, 19.5), (-700, 100, 69.5), (-600, 100, 69.5), (-500, 130, 100)]  # the yard's wall: x, top, ground


def shop_at(p):
    return (np.asarray(p, float) - (-1260, 20, 1000)) * (1.35, 1.25, 1.25) + (-1251, 20, 1000)


def back(a, b, z0, z1, at=lambda p: p):
    """A stretch of wall seen from the sea, from a to b (x, top, foot), and its top, z0 to z1."""
    (xa, ta, fa), (xb, tb, fb) = a, b
    R.poly([at(p) for p in ((xa, fa, z1), (xb, fb, z1), (xb, tb, z1), (xa, ta, z1))], plaster, normal=(0, 0, 1), base=20)
    R.poly([at(p) for p in ((xa, ta + .3, z0), (xb, tb + .3, z0), (xb, tb + .3, z1 + 2), (xa, ta + .3, z1 + 2))], smooth_plaster, normal=(0, 1, 0))


R.dark = False
for name in SHOP:
    R.on({'win1': 'fine', 'obj113': 'fine', 'win2__cf': 'night'}.get(name, 'mass'), 'shop@town')
    for picture, p, n, uv, t in own(name, folder='s09'):
        if picture != 's0912' or name != 'cube53_1' or p[:, 0].min() > -1255:  # its foot in the sea is the quay's
            n = n / (1.35, 1.25, 1.25)
            roof = (n[:, 1] > .5) & (p[:, 0] < -1112) & (p[:, 1] < 115)
            p[p[:, 2] > 1299, 2] = 1306  # up to its back
            p[roof & (p[:, 2] > 1299), 2] = 1250  # but for what lies under the hinder vault
            R.put(picture, shop_at(p), n / np.linalg.norm(n, axis=1, keepdims=True), uv, [(128, 128, 128, 128)] * len(p), t)
R.on('mass', 'shop@town')
R.poly([(-1251, 19.9, 1000), (-900, 19.9, 1000), (-900, 19.9, 1382), (-1251, 19.9, 1382)], pave, normal=(0, 1, 0))  # seen under its doors
for (xa, ta), (xb, tb) in zip(GABLE, GABLE[1:]):
    if xa < xb:
        back((xa, ta, 30), (xb, tb, 30), 1305, 1306, shop_at)
R.poly([(-1251, -150, 900), (-1251, -150, 1383), (-1251, 20, 1383), (-1251, 20, 900)], mossy, normal=(-1, 0, 0), base=-32)
R.solid([(-1251, -60, 951), (-1251, -60, 1400), (-1251, 20, 1400), (-1251, 20, 951)])
R.solid([(-1277, 7, 900), (-1277, 7, 951), (-1251, 20, 951), (-1251, 20, 900)])  # the steps
for picture, p, n, uv, t in own('obj51__s', folder='s09'):  # its quay of planks, and steps down to it from the street's end
    for low, high, along in ((900.5, 1300, 0), (847, 900.5, 50)):
        keep = [k for k in t if low < np.mean([p[i][2] for i in k]) < high and max(p[i][0] for i in k) < -1250
                and (along == 0 or min(p[i][0] for i in k) > -1290 and picture == 's0907' and max(p[i][1] for i in k) > 8)]
        if keep:
            R.put(picture, p + (9, 0, along), n, uv, [(128, 128, 128, 128)] * len(p), keep)
timber = Style('e03b08', [(.01, .01, .49, .48)], 60, 60)  # the sea lies lower here than in the harbour: one sees what the quay stands on
for x, z, wide, deep in ((-1350, 1093, 12, 378), (-1264, 1093, 12, 378), (-1307, 908, 98, 12), (-1307, 1093, 98, 12), (-1307, 1278, 98, 12)):
    R.box(x, z, -4, 5, wide, deep, timber)
for z in (912, 984, 1057, 1130, 1203, 1274):
    R.box(-1350, z, -150, -3, 16, 16, timber)
R.poly([(-1251, -150, 900), (-900, -150, 900), (-900, 19.8, 900), (-1251, 19.8, 900)], mossy, normal=(0, 0, -1), base=-32)  # under the street's end
R.solid([(-1251, -60, 900), (-900, -60, 900), (-900, 12, 900), (-1251, 12, 900)])
R.solid([(-1358, 7, 901), (-1251, 7, 901), (-1251, 7, 1285), (-1358, 7, 1285)])
for only, x in (('@town', 0), ('@beside', -9)):  # boards from the quay to the mole
    R.on('mass', 'boards' + only)
    R.poly([(-1358 + x, 7, 1285), (-1251 + x, 7, 1285), (-1251 + x, 7, 1306 + x / 9), (-1358 + x, 7, 1294.5 + x / 9)], timber, normal=(0, 1, 0), u_axis=(0, 0, 1))
    R.solid([(-1358 + x, 7, 1285), (-1251 + x, 7, 1285), (-1251 + x, 7, 1306), (-1358 + x, 7, 1296)])
R.on('mass', 'shop@beside')
for k in range(3):  # up from the bank's walk to the mole
    R.box(-1246 + 10 * (2 - k) / 2, 1347, 19.5, 24.3 + 4.8 * k, 10 + 10 * (2 - k), 70, ashlar, top=pave)
R.poly([(-1262, 33.9, 1312), (-1246, 33.9, 1312), (-1246, 33.9, 1382), (-1262, 33.9, 1382)], pave, normal=(0, 1, 0))  # its end lies askew
R.poly([(-1246.9, 34, 1311.2), (-1247.7, 34, 1319.2), (-1247.7, 43, 1319.2), (-1246.9, 43, 1311.2)], stone, normal=(1, 0, 0), base=-26)
R.poly([(-1260, -30, 1299), (-1260, -30, 1314), (-1260, 19.5, 1314), (-1260, 19.5, 1299)], mossy, normal=(-1, 0, 0), base=-32)
R.solid([(-1251, 34, 1312), (-1251, 34, 1382), (-1221, 19.5, 1382), (-1221, 19.5, 1312)])
for (xa, ta), (xb, tb) in zip(GABLE, GABLE[1:]):
    if xa < xb:
        back((xa, ta, 19.5), (xb, tb, 19.5), 1299, 1308)
for a, b in zip(YARD, YARD[1:]):
    back(a, b, 1299, 1308)
for x, n in ((-1260, -1), (-1000, 1)):  # where the gable's end shows past the house
    R.poly([(x, 19.5 if n < 0 else 100, 1299), (x, 19.5 if n < 0 else 100, 1308), (x, 130 if n < 0 else 100.1, 1308), (x, 130 if n < 0 else 100.1, 1299)], plaster, normal=(n, 0, 0), base=20)
R.solid([(-1260, 19, 1308), (-500, 19, 1308), (-500, 150, 1308), (-1260, 150, 1308)])
R.dark = True


# The two ships at the docks, in the town's map: each had only the side one sees from the street, and no floor in its hold. Their
# other side is the same one, turned over, and their floor lies where their holds' walls end.
R.dark = False
R.on('mass', 'ships@town')
for name, middle, along in (('obj38__n', -1003, 0), ('obj41__n', -1000, -930)):
    sides = 0
    for picture, p, n, uv, t in own(name):
        if picture == 'e03b08' and uv.max() < .51 and len(t) in (48, 6):  # its hull, and the hold's one wall
            for k in t:
                c = p[list(k)]
                out = np.cross(c[1] - c[0], c[2] - c[0])
                if abs(out[0]) > .5 * np.linalg.norm(out):
                    turn = n[list(k)] * (-1, 1, 1)
                    R.put(picture, c * (-1, 1, 1) + (2 * middle, 0, 0), turn, np.clip(uv[list(k)], .01, .49), [(128, 128, 128, 128)] * 3, [(0, 2, 1)])
                    sides += 1
    assert sides == 24, (name, sides)
    hold = [(50, 5, 70), (59, -7, 150), (59, -7, 300), (50, -7, 380)]
    for (xa, ya, za), (xb, yb, zb) in zip(hold, hold[1:]):
        R.poly([(middle - xa, ya, za + along), (middle + xa, ya, za + along), (middle + xb, yb, zb + along), (middle - xb, yb, zb + along)], planks, normal=(0, 1, 0), u_axis=(0, 0, 1))
R.dark = True


def without_stand_in(name='grid3_4_1_1_1_1_4'):
    """The town's model without the shop's front and roof: a .mod.gltf beside it, with only the objects that change."""
    folder = os.path.join(DATA, 'gedit', 'e03')
    for path in sorted(glob.glob(os.path.join(folder, 'scene.scn.offset_*.gltf'))):
        g = json.load(open(path, encoding='utf-8'))
        if any(node.get('name') == name for node in g['nodes']):
            break
    out = {k: g[k] for k in ('asset', 'materials', 'nodes', 'scene', 'scenes')}
    materials = {m['name']: k for k, m in enumerate(g['materials'])}
    for m in out['materials']:
        m.pop('pbrMetallicRoughness', None)
    blob, views, accessors, meshes, gone = bytearray(), [], [], [], 0

    def add(values, kind, what):
        values = np.asarray(values, what)
        views.append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': values.nbytes})
        accessors.append({'bufferView': len(views) - 1, 'componentType': 5126 if what == '<f4' else 5125, 'count': len(values), 'type': kind})
        if kind == 'VEC3':
            accessors[-1].update(min=values.min(0).tolist(), max=values.max(0).tolist())
        blob.extend(values.tobytes())
        return len(accessors) - 1

    for node in out['nodes']:
        node.pop('mesh', None)
    # grid3 (the plaza's floor and the block on it) is the root: left without a mesh, the loader gives its name to its
    # first child with one (the emptied awning), and the whole floor went. So it goes in whole, the game's own.
    for one in (name, 'hiyoke__a7fn', 'obj35__n', 'win1__cn', 'grid3'):
        node, parts = next(node for node in out['nodes'] if node.get('name') == one), []
        node['matrix'] = np.eye(4).ravel().tolist()
        for picture, p, n, uv, t in own(one):
            t = np.array(t)
            c = p[t]
            old = (c[..., 0] < -899).all(1) & (c[..., 2] > 999).all(1) & ((c[..., 1] > 21).any(1)) if one == name else np.full(len(t), one != 'grid3')
            gone += int(old.sum())
            t = t[~old] if not old.all() else np.zeros((1, 3), int)  # an object needs something to be: a point
            used, t = np.unique(t, return_inverse=True)  # the game's own is drawn as long as the points are the same
            p, n, uv = p[used], n[used], uv[used]
            parts.append({'attributes': {'POSITION': add(p, 'VEC3', '<f4'), 'NORMAL': add(n, 'VEC3', '<f4'), 'TEXCOORD_0': add(uv, 'VEC2', '<f4')},
                          'indices': add(t.ravel(), 'SCALAR', '<u4'), 'material': materials[picture]})
        node['mesh'] = len(meshes)
        meshes.append({'primitives': parts})
    assert gone == 15 + 12 + 8 + 6, gone
    to = os.path.join(OUT, 'gedit', 'e03', os.path.basename(path)[:-5] + '.mod.gltf')
    os.makedirs(os.path.dirname(to), exist_ok=True)
    out.update(meshes=meshes, accessors=accessors, bufferViews=views, buffers=[{'uri': os.path.basename(to) + '.bin', 'byteLength': len(blob)}])
    open(to + '.bin', 'wb').write(blob)
    json.dump(out, open(to, 'w', encoding='utf-8'), separators=(',', ':'))


without_stand_in()



def shore(points, where, seed, top):
    """A low sea wall with a walk along the shore, the sea on its right."""
    R.on('mass', where)
    for k, (a, b) in enumerate(zip(points, points[1:])):
        a, b = np.array(a, float), np.array(b, float)
        way = (b - a) / np.linalg.norm(b - a)
        n = np.array([-way[1], way[0]])
        face_ = [up3(a + n * 16, -130), up3(b + n * 16, -130), up3(b, top), up3(a, top)]
        walk = [up3(a, top), up3(b, top), up3(b - n * 64, top), up3(a - n * 64, top)]
        R.poly(face_, mossy, normal=(n[0], .15, n[1]), base=-32, seed=(seed, k))
        R.poly(walk, pave, normal=(0, 1, 0), seed=k)
        R.solid(face_), R.solid(walk)
        if rnd(seed, k) > .3:
            parapet(a, b, top + 6, top + 6, seed=(seed, k), gone=.35, tint=(.93, .9, .84))
        stage = a[1] < -1540 < b[1]  # the landing stage goes out there
        for c, d in ((a, a + (b - a) * (-1560 - a[1]) / (b[1] - a[1])), (a + (b - a) * (-1520 - a[1]) / (b[1] - a[1]), b)) if stage else ((a, b),):
            kerb(c, d, top, drawn=rnd(seed, k) <= .3)
        for q in range(5):
            m = a + (b - a) * rnd(seed, k, q) + n * (40 + 30 * rnd(seed, k, q, 'o'))
            rock(*m, 15 + 18 * rnd(seed, k, q, 's'), -70, -18 + 24 * rnd(seed, k, q, 'h'), (seed, k, q))


shore([(-985 - 10 * math.sin(k), -1150 - 150 * (6 - k)) for k in range(7)], 'shore_n', 'sn', 34.0)
R.on('mass', 'fishers')
for k, (x, z, w, d, h, t, roof) in enumerate(((-620, -1290, 84, 70, 58, .12, 'flat'), (-745, -1330, 66, 60, 50, -.1, 'dome'), (-640, -1440, 74, 86, 62, .05, 'shade'), (-770, -1490, 70, 62, 52, .2, 'flat'),
                                              (-620, -1590, 80, 66, 56, -.08, 'dome'), (-745, -1650, 64, 74, 54, .1, 'shade'), (-510, -1500, 70, 70, 60, 0, 'flat'), (-500, -1350, 62, 62, 52, .15, 'dome'))):
    house(x, z, w, d, h, t, seed=('fish', k), roof=roof, door=3, lit=.8)
for k, (x, z) in enumerate(((-690, -1385), (-560, -1400), (-700, -1570), (-560, -1655), (-830, -1400), (-840, -1590), (-560, -1235))):
    palm(x, z, seed=k)
R.on('fine', 'fishers')
for k, (x, z, t) in enumerate(((-880, -1330, 1.4), (-870, -1470, 1.7), (-885, -1700, 1.2), (-875, -1800, 1.9))):
    boat(x, z, G(x, z) + 1, t, 1.1, k, tilt=.25 if k % 2 else -.2)
for k, (x, z, t) in enumerate(((-1095, -1420, .4), (-1120, -1620, 1.3), (-1100, -1790, .8))):  # at anchor
    boat(x, z, -24, t, 1.15, k)
for x, z in ((-800, -1415), (-795, -1580)):  # nets hung to dry
    for q in range(3):
        R.box(x, z + 34 * q, G(x, z + 34 * q) - 5, G(x, z + 34 * q) + 34, 3.5, 3.5, pale_wood)
    for q in range(2):
        a, b = z + 34 * q, z + 34 * (q + 1)
        R.quad('e03t04', (.64, .02, .98, .32), (x, G(x, a) + 6, a), (x, G(x, b) + 6, b), (x, G(x, b) + 33, b), (x, G(x, a) + 33, a), normal=(1, 0, 0), tint=(.9, .85, .75))
R.on('mass', 'fishers')
R.box(-1050, -1540, 28, 34, 150, 32, planks)  # their landing stage
for k in range(3):
    for s in (-1, 1):
        R.box(-1020 - 44 * k, -1540 + 13 * s, -120, 46, 5, 5, planks)
for s in (-1, 1):
    bar((-990, 44, -1540 + 13 * s), (-1124, 44, -1540 + 13 * s), 1.5, planks)
R.solid([(-960, 34, -1556), (-1125, 34, -1556), (-1125, 34, -1524), (-960, 34, -1524)])
for a, b in (((-975, -1524), (-1125, -1524)), ((-1125, -1524), (-1125, -1556)), ((-1125, -1556), (-975, -1556))):
    kerb(b, a, 34, drawn=False)
R.box(-1114, -1528, 34, 60, 4, 4, planks)
lantern(-1114, 64, -1528, 36)
R.on('mass', 'beacon')  # a watch tower at the end of the sea wall, from when the coast had to be watched
tower(-880, -2110, 46, G(-880, -2110) + 190, turn=.2, seed='beacon', gone=.55, style=old_plaster, tint=OLD)
rubble(-830, -2090, 80, 20, seed='beacon')

# ---- south: the gardens and the tombs --------------------------------------------------------------------------------
R.on('mass', 'gardens')
for i in range(5):
    for j in range(2):
        x0, z0 = 430 + 210 * i, 1500 + 160 * j
        if i == 0 and j == 1:
            continue
        for k, a, b, length, way, n in edges([(x0, z0 + 140), (x0 + 190, z0 + 140), (x0 + 190, z0), (x0, z0)]):  # dry stone walls; where they have fallen nobody has put them up
            m = int(length // 32)
            for q in range(m):
                if rnd('gw', i, j, k, q) < .12:
                    continue
                s, e = a + (b - a) * q / m, a + (b - a) * (q + 1) / m
                h0, h1 = G(*s) + 13 + 4 * rnd('gh', i, j, k, q), G(*e) + 13 + 4 * rnd('gh', i, j, k, q + 1)
                low = min(G(*s), G(*e)) - 15
                R.wall(s, e, low, h0, brick, low, h1, seed=q)
                R.wall(e - n * 8, s - n * 8, low, h1, brick, low, h0, seed=q)
                R.poly([up3(s, h0), up3(e, h1), up3(e - n * 8, h1), up3(s - n * 8, h0)], stone, normal=(0, 1, 0))
                for m_, h, d in ((s, h0, -1), (e, h1, 1)):
                    R.poly([up3(m_, low), up3(m_ - n * 8, low), up3(m_ - n * 8, h), up3(m_, h)], brick, normal=(way[0] * d, 0, way[1] * d))
        if rnd('crop', i, j) > .4:  # green while the water lasts
            drape([(x0 + 12, z0 + 14), (x0 + 178, z0 + 14), (x0 + 178, z0 + 126), (x0 + 12, z0 + 126)], grass, lift=1.4)
        for p in range(3):
            for q in range(2):
                if rnd('date', i, j, p, q) > .2:
                    palm(x0 + 38 + 58 * p + 8 * rnd(i, j, p, q), z0 + 42 + 60 * q + 8 * rnd(i, j, p, q, 1), seed=(i, j, p, q), lean=8)
house(1530, 1570, 78, 70, 58, .1, seed='gardener', roof='shade', door=3)
R.on('mass', 'tombs')
for k, (x, z, w) in enumerate(((400, 1990, 62), (520, 2030, 48), (330, 2090, 52), (470, 2150, 70), (590, 2130, 44), (280, 2190, 46), (400, 2230, 54), (560, 2240, 50))):
    turn = .08 * (k % 3 - 1)
    c = square(x, z, w / 2, w / 2, turn)
    g, up = min(G(*p) for p in c), max(G(*p) for p in c)
    old, top, r = rnd('tomb', k) < .4, up + w * .82, w * .4
    R.prism(square(x, z, w / 2 + 7, w / 2 + 7, turn), g - 30, up + 8, ashlar, ashlar, seed=k)
    R.prism(c, up, top, old_plaster if old else smooth_plaster, sandy, base=up - 30, seed=k)
    R.block(c, g - 20, top)
    for q, a, b, length, way, n in edges(c):
        window((a + b) / 2, n, up + 8, w * .36, w * .55, OGIVE if q != 3 else DOOR, frame=False)
        cornice(a, b, n, top - 5, 4)
    R.lathe(x, z, [(r + 3, top), (r + 3, top + 8), (r, top + 8)], 14, smooth_plaster)
    dome(x, z, top + 8, r, r * 1.02, BOWL, 14, keep=(lambda s, q: not (s in (3, 4, 5, 6) and q > 2)) if k == 5 else None, colour=worn if old else None)
R.on('fine', 'tombs')
for k in range(34):  # the plain graves about them: a stone each
    x, z = 260 + 380 * rnd('gr', k), 1960 + 320 * rnd('gs', k)
    if grid(x, z, 0) > 60:
        R.box(x, z, G(x, z) - 6, G(x, z) + 15 + 6 * rnd('gt', k), 9, 3.5, mason, turn=.5 * (rnd('gu', k) - .5), tint=OLD, seed=k)

# ---- what grows ------------------------------------------------------------------------------------------------------
for k in range(420):
    x, z = -500 + 3100 * rnd('sx', k), -2300 + 4900 * rnd('sz', k)
    if (town(x, z, 24) or abs(x - px) < hx + 80 and abs(z - pz) < hz + 80 or G(x, z) < 0 or abs(x - ix) < 150 and abs(z - iz) < 130
            or grid(x, z, 2) < 70 or fractal(x / 420, z / 420, 33) < .47):
        continue
    R.on('fine', f'green_{int((x + 500) // 1050)}_{int((z + 2300) // 1250)}')
    for q in range(1 + int(3 * rnd('sn', k))):
        scrub(x + 46 * (rnd(k, q, 'x') - .5), z + 46 * (rnd(k, q, 'z') - .5), 11 + 12 * rnd(k, q, 's'))
R.on('fine', 'green_notch')
for k, (x, z) in enumerate(((1130, -300), (1190, -260), (1090, -390), (1280, -330), (1370, -260), (1160, -470), (1440, -300), (1110, -760), (1170, -840), (1090, -930))):  # damp ground under the water house
    palm(x, z, seed=k)
    scrub(x + 26, z + 14, 18, tint=(1.0, 1.15, .7))

plant()

# ---- the country, where Open World has none of its own --------------------------------------------------------------


def mesh(picture, pts, normals, tile, colours, much, cells, where, chunk):
    """A field of heights: `pts` (rows, columns, 3); `much` 0..1 how solid the picture lies there; `cells(k, i)` which squares there are."""
    rows, columns = pts.shape[:2]
    for ck in range(0, rows - 1, chunk):
        for ci in range(0, columns - 1, chunk):
            at, order, tri = {}, [], []
            for k in range(ck, min(ck + chunk, rows - 1)):
                for i in range(ci, min(ci + chunk, columns - 1)):
                    if not cells[k, i]:
                        continue
                    for t in (((k, i), (k + 1, i), (k, i + 1)), ((k + 1, i + 1), (k, i + 1), (k + 1, i))):
                        if max(much[q] for q in t) < .03:
                            continue
                        for q in t:
                            if q not in at:
                                at[q] = len(order)
                                order.append(q)
                        tri.append(tuple(at[q] for q in t))
            if tri:
                R.on('land', f'{where}_{ck}_{ci}')
                R.put(picture, [tuple(pts[q]) for q in order], [tuple(normals[q]) for q in order], [(pts[q][0] / tile, pts[q][2] / tile) for q in order],
                      [(*np.clip(128 * colours[q], 0, 255), 128 * min(float(much[q]), 1)) for q in order], tri)


def slopes(h, step):
    gz, gx = np.gradient(h, step)
    n = np.stack([-gx, np.ones_like(gx), -gz], -1)
    return n / np.linalg.norm(n, axis=-1, keepdims=True), np.hypot(gx, gz)


def tone(x, z):  # as Open World's land about Queens
    return (.84 + .3 * fractal(x / 900, z / 900, 77))[..., None] * np.array([1.12, .98, .82])


def squares(dead, h):  # which of the grid's squares are drawn
    def all4(m):
        return m[:-1, :-1] & m[1:, :-1] & m[:-1, 1:] & m[1:, 1:]
    return ~all4(dead) & ~all4(h < SEA - 70)


inside = town(GX, GZ, -40.0)
drawn = np.where(inside, np.minimum(height, -60.0), height)
normals, steep = slopes(height, STEP)
n1, n2 = fractal(GX / 180, GZ / 180, 61), fractal(GX / 700, GZ / 700, 63)
wet = 1 - smooth(SEA + 18, SEA + 34, height + 14 * (n1 - .5))
pts, cells = np.stack([GX, drawn, GZ], -1), squares(inside, drawn)
for name, picture, tile, much in (('a_dry', 'e04b05', 230.0, np.ones_like(height)), ('b_sand', 'e04b01', 700.0, np.maximum(wet, .8 * smooth(.58, .75, n2))),
                                  ('c_rock', 's50rock', 260.0, smooth(.55, .9, steep + .25 * (n1 - .5))), ('d_road', 'e01b01', 240.0, (1 - smooth(24, 64, land[..., 2])) * (1 - .25 * n1))):
    mesh(picture, pts, normals, tile, tone(GX, GZ), much, cells, name, 20)
F = 500.0  # further out, coarsely, into the haze
FX, FZ = np.meshgrid(np.arange(-16000, 18001, F), np.arange(-16000, 16001, F))
nx, nz = np.clip(FX, X0, X0 + 7999), np.clip(FZ, Z0, Z0 + 7999)
edge = np.vectorize(G)(nx, nz)
shore_ = [X0 + STEP * np.flatnonzero(np.append(-99, height[k][:-1]) <= SEA).max() for k in (0, N - 1)]  # the coast runs on from where it leaves the record
coast = -900 + 2600 * (fractal(FZ / 5200, 3.3 + 0 * FZ, 12) - .5) - .15 * np.maximum(FZ - 3000, 0)  # the sea lies west
coast = coast + (np.where(FZ < 0, *shore_) - coast) * (1 - smooth(1500, 5000, np.abs(FZ - nz)))
hills = np.where(FX > coast, 130 + 620 * smooth(.35, .75, fractal(FX / 3800, FZ / 3800, 21)), -160)
H = edge + (hills - edge) * smooth(0, 2600, np.hypot(FX - nx, FZ - nz))
middle = (FX >= X0) & (FX <= X0 + 8000) & (FZ >= Z0) & (FZ <= Z0 + 8000)
mesh('e04b05', np.stack([FX, H, FZ], -1), slopes(H, F)[0], 230.0, tone(FX, FZ), np.ones_like(H), squares(middle, H), 'a_far', 17)
R.on('sea', 'sea')
c = np.linspace(-20000, 20000, 11)
pts = [(x, SEA, z) for z in c for x in c]
tri = [t for k in range(10) for i in range(10) for a in [k * 11 + i] for t in ((a, a + 11, a + 1), (a + 12, a + 1, a + 11))]
R.put('e01b20', pts, [(0, 1, 0)] * len(pts), [(0, 0)] * len(pts), [(128, 128, 128, 128)] * len(pts), tri)

R.shape = SHAPE
model = os.path.join(OUT, 'restoration', 'queens.gltf')
R.save(model)
blender = os.environ.get('BLENDER') or max(glob.glob('C:/Program Files/Blender Foundation/*/blender.exe'), default='blender')
subprocess.run([blender, '-b', '--factory-startup', '-P', os.path.join(HERE, 'bake_shade.py'), '--', model], check=True, stdout=subprocess.DEVNULL)
