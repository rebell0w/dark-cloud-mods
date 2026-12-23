"""3D Trees: makes round trees in place of a town's flat billboard trees.

py make_trees.py <game data folder> [out folder]
  e.g. py make_trees.py D:/Games/PCSX2/DarkCloudPC/Chronicle/port/run/data ../data

For each town in SETS: reads the published scene model (gedit/<town>/scene.scn.offset_<n>.gltf), finds its
billboard trees (one picture each, turned to face the camera), and writes beside it a .mod.gltf whose meshes of the
same names are real trees of the same size: a round trunk with branches, a crown of lumpy leaf clumps, and leaf fins
round the clumps for a ragged edge. Everything is drawn with the game's own tree picture (same material name), cut
from it by uv: bark from the trunk, leaves from inside the crown, the crown's own scalloped outline on the fins, so
HD Textures and Seasons change them as they change the old trees. Shade is baked into the point colours (1 = the
game's neutral). The engine (3D Trees' patch) stops turning a billboard to the camera once its mesh is round.

Trees of one size share a handful of meshes (VARIANTS), each node takes one by its name, so no two neighbours match.
Open World's land (with its with-patch) sets thousands of trees down: one light tree, data/trees3d/land.gltf.
"""
import hashlib, json, math, os, re, struct, sys
import numpy as np

# The painted tree picture's layout (u right, v from the foot up: the published uv). Matataki's and Goro's clearing's
# trees are the same picture, and their Georama trees the same leaves.
PAINTED = dict(
    trunk=(0.415, 0.525, 0.0, 0.33),            # u from, to; v from, to
    inside=(0.22, 0.74, 0.47, 0.79),            # leaves only, no edge
    crown_u=(0.0, 1.0), crown_v=(0.40, 1.0),    # the whole crown with its outline
    crown_from=0.36,                            # of the picture's height: where leaves begin
    # leaf clusters from the place's Georama tree (its leafy bush, clean edged), a darker picture brightened by the
    # point colours; Seasons turns it with the rest
    leaf_u=(0.505, 0.995), leaf_v=(0.045, 0.62), leaf_gain=(1.25, 2.2),  # under the crown .. its top
)
# Goro's clearing: the same trees on its ledge, and a painted wood round it (s02e0106, trunks in its lowest seventh)
# in the same objects as the hedges' leaves
GORO = dict(nodes=r'^ki\d*__a\w*by', material='s02e0107', leaf_material='s02e0108',
            wall=r'^ha1__', wall_material='s02e0106', wall_v=0.14, wall_h=40,
            rows=[(-22, 0.0), (24, 0.5)], step=36, sizes=[(48, 66), (56, 80), (64, 94)], keep_off=30)
NORUNE = dict(nodes=r'(?!)', material='e01t20', crowns=r'^nuki\d*(_\d+)?__A7FT?$', detail='norune', crown_fill=0.85)
# Each place: its folder, scene model offset, the billboard trees' node names, their picture's material.
SETS = [
    dict(PAINTED, town='e02', offset=5360, nodes=r'^ki\d*__byna7f', material='e02b011', leaf_material='e02b18', land=True,
         # the painted tree line round the town's ledges: a wall of trunks and canopy (one object). It keeps only its
         # trunks, low, as the shade deep in the wood; rows of real trees stand along it, before and behind
         wall=r'^extru\d*__', wall_material='e02b08', wall_v=0.30, wall_h=60,
         rows=[(-38, 0.0), (42, 0.5)],               # off the wall (- the town's side), start along the row (of a step)
         step=62, sizes=[(92, 104), (110, 128), (128, 146)], keep_off=55),
    # Goro's clearing, and its copy (the same trees)
    dict(PAINTED, **GORO, town='s01', offset=7088),
    dict(PAINTED, **GORO, town='s47', offset=3440),
    # Norune: its few trees are round crowns of the game's own on a flat trunk picture; the trunk made round
    # Norune's Georama trees (four models): crowns of crossed pictures of leafy balls (e01t20), made round from the
    # same balls; one model's trunks are flat pictures too, made round
    dict(NORUNE, town='e01', offset=3006288, nodes=r'^nuki\d*__A\w*BY', kind='trunk', trunk=(0.11, 0.23, 0.5, 0.99)),
    dict(NORUNE, town='e01', offset=2981184),
    dict(NORUNE, town='e01', offset=2997504),
    dict(NORUNE, town='e01', offset=3010544),
]
VARIANTS = 5
# how finely: the towns' few trees are seen close; Open World sets thousands down (one 'land' tree: trees3d/land.gltf)
DETAIL = {
    'town': dict(level=2, rings=[(0.15, 0.62, 5), (-0.35, 0.58, 4)], heart=True, clump=0.38, tufts=120, tuft=0.3, leaf='bush', top=9, dark=0.8, split=True, density=2.0, sides=9, rings_up=7, branches=(4, 6), bsides=6),
    'forest': dict(level=1, rings=[(0.05, 0.55, 4)], heart=False, clump=0.5, tufts=30, tuft=0.42, leaf='bush', top=9, dark=0.85, split=True, density=1.6, sides=5, rings_up=3, branches=(0, 1), bsides=4),
    'far': dict(level=1, rings=[(0.05, 0.55, 4), (-0.4, 0.5, 3)], heart=True, clump=0.5, tufts=40, tuft=0.5, leaf='crown', top=9, dark=0.85, split=True, density=1.6, sides=5, rings_up=4, branches=(2, 3), bsides=4),
    'norune': dict(level=2, rings=[(0.15, 0.62, 5), (-0.35, 0.58, 4)], heart=True, clump=0.38, tufts=90, tuft=0.32, leaf='crown', top=9, dark=0.8, split=True, density=1.4),
    'land': dict(level=0, rings=[(-0.05, 0.42, 3)], heart=False, clump=0.62, tufts=10, tuft=0.52, leaf='bush', top=9, dark=0.62, split=True, density=0.7, sides=5, rings_up=3, branches=(0, 1), bsides=4),
}
LAND = 'trees3d_land'
TUFT_TALL = 0.78  # a leaf cluster's height (of its width)


def icosphere(level):
    t = (1 + 5 ** 0.5) / 2
    v = [(-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0), (0, -1, t), (0, 1, t), (0, -1, -t), (0, 1, -t), (t, 0, -1), (t, 0, 1), (-t, 0, -1), (-t, 0, 1)]
    f = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6), (7, 1, 8),
         (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1)]
    v = [np.array(p, float) / np.linalg.norm(p) for p in v]
    for _ in range(level):
        mid = {}
        def m(a, b):
            k = (min(a, b), max(a, b))
            if k not in mid:
                p = v[a] + v[b]; v.append(p / np.linalg.norm(p)); mid[k] = len(v) - 1
            return mid[k]
        nf = []
        for a, b, c in f:
            ab, bc, ca = m(a, b), m(b, c), m(c, a)
            nf += [(a, ab, ca), (b, bc, ab), (c, ca, bc), (ab, bc, ca)]
        f = nf
    return np.array(v), np.array(f, np.uint32)


SPHERE = icosphere(2)


def unit(a):
    a = np.asarray(a, float)
    n = np.linalg.norm(a, axis=-1, keepdims=True)
    return a / np.maximum(n, 1e-9)


def basis(n):
    n = unit(n)
    t = unit(np.cross(n, [0.0, 1.0, 0.0] if abs(n[1]) < 0.9 else [1.0, 0.0, 0.0]))
    return t, np.cross(n, t)


class Mesh:
    def __init__(self):
        self.p, self.n, self.uv, self.c, self.i = [], [], [], [], []

    def add(self, p, n, uv, c, tri):
        base = sum(len(x) for x in self.p)
        self.p.append(np.asarray(p, float)); self.n.append(unit(n)); self.uv.append(np.asarray(uv, float)); self.c.append(np.asarray(c, float))
        self.i.append(np.asarray(tri, np.uint32) + base)

    def arrays(self):
        return (np.concatenate(self.p).astype(np.float32), np.concatenate(self.n).astype(np.float32), np.concatenate(self.uv).astype(np.float32),
                np.concatenate(self.c).astype(np.float32), np.concatenate(self.i).astype(np.uint32).ravel())


def shade(points, centre, radii):
    """Light baked in: darker low and deep inside the crown, as leaves shade each other."""
    q = (points - centre) / radii
    up = np.clip(q[:, 1] * 0.5 + 0.5, 0, 1)                 # 0 bottom of the crown .. 1 top
    out = np.clip(np.linalg.norm(q, axis=1), 0, 1.2)       # 0 middle .. 1 its outside
    s = 0.74 + 0.30 * up + 0.20 * np.clip(out - 0.35, 0, 1)
    return np.clip(s, 0.6, 1.2)


def tube(mesh, path, radii, sides, set_, w, cx, cr, bark_len):
    """A tapered tube along points `path` (n x 3), bark from the picture's trunk."""
    u0, u1, v0, v1 = set_['trunk']
    rings = []
    along = np.concatenate([[0], np.cumsum(np.linalg.norm(np.diff(path, axis=0), axis=1))])
    for k, (p, r) in enumerate(zip(path, radii)):
        d = unit(path[min(k + 1, len(path) - 1)] - path[max(k - 1, 0)])
        t, b = basis(d)
        rings.append([(p + r * (math.cos(a) * t + math.sin(a) * b), math.cos(a) * t + math.sin(a) * b, a) for a in np.linspace(0, 2 * math.pi, sides + 1)])
    P, N, UV, T = [], [], [], []
    for k, ring in enumerate(rings):
        vv = v0 + (v1 - v0) * ((along[k] / bark_len) % 1.0 if along[k] > bark_len else along[k] / bark_len)
        for j, (p, n, a) in enumerate(ring):
            f = j / sides  # mirrored round the trunk: no seam
            uu = u0 + (u1 - u0) * (1 - abs(2 * f - 1))
            P.append(p); N.append(n); UV.append((uu, vv))
    S = sides + 1
    for k in range(len(rings) - 1):
        for j in range(sides):
            a, b, c, d = k * S + j, k * S + j + 1, (k + 1) * S + j, (k + 1) * S + j + 1
            T += [(a, c, b), (b, c, d)]
    P = np.array(P)
    col = np.minimum(shade(P, cx, cr) * 0.95, 1.0)
    col[P[:, 1] < cx[1] - cr[1]] = np.clip(0.72 + 0.28 * P[P[:, 1] < cx[1] - cr[1], 1] / max(cx[1] - cr[1], 1), 0.6, 1.0)  # under the crown: its shade
    mesh.add(P, N, np.array(UV), np.stack([col, col, col, np.ones_like(col)], 1), T)


def tree(set_, w, h, seed, detail='town'):
    d_ = DETAIL[detail]; level, tufts = d_['level'], d_['tufts']
    rng = np.random.default_rng(seed)
    mesh, leaf = Mesh(), Mesh()  # the tree picture; the leaf clusters' picture
    crown_lo = h * set_['crown_from']
    cy = crown_lo + 0.48 * (h - crown_lo)
    cx = np.array([rng.uniform(-0.03, 0.03) * w, cy, rng.uniform(-0.03, 0.03) * w])
    cr = np.array([0.40 * w, 0.50 * (h - crown_lo), 0.40 * w])
    lean = np.array([rng.uniform(-1, 1), 0, rng.uniform(-1, 1)]) * 0.04 * w

    # trunk: flared foot, a gentle bend, up into the crown
    n = d_['rings_up']
    ys = np.linspace(0, cy + 0.15 * cr[1], n)
    path = np.array([[lean[0] * (y / cy) ** 2 + cx[0] * y / cy, y, lean[2] * (y / cy) ** 2 + cx[2] * y / cy] for y in ys])
    r0 = 0.055 * w
    radii = [r0 * (1.55 if k == 0 else 1.0) * (1 - 0.45 * k / (n - 1)) for k in range(n)]
    tube(mesh, path, radii, d_['sides'], set_, w, cx, cr, crown_lo)

    # branches up and out into the crown
    nb = rng.integers(*d_['branches'])
    for k in range(nb):
        a = 2 * math.pi * (k + rng.uniform(-0.25, 0.25)) / nb
        y0 = crown_lo * rng.uniform(0.85, 1.15)
        s = np.array([cx[0] * y0 / cy, y0, cx[2] * y0 / cy])
        e = cx + np.array([math.cos(a) * cr[0] * 0.62, rng.uniform(-0.1, 0.35) * cr[1], math.sin(a) * cr[2] * 0.62])
        m = (s + e) / 2 + np.array([0, 0.12 * cr[1], 0])
        if detail == 'town':
            tube(mesh, np.array([s, (s + m) / 2, m, (m + e) / 2, e]), [r0 * 0.5, r0 * 0.42, r0 * 0.34, r0 * 0.24, r0 * 0.14], d_['bsides'], set_, w, cx, cr, crown_lo)
        else:
            tube(mesh, np.array([s, m, e]), [r0 * 0.5, r0 * 0.34, r0 * 0.14], d_['bsides'], set_, w, cx, cr, crown_lo)

    crown(set_, w, cx, cr, rng, detail, mesh, leaf)
    return mesh, leaf


def crown(set_, w, cx, cr, rng, detail, mesh, leaf):
    """A round crown about cx, radii cr: clumps of the leaves inside, leaf clusters over them (into mesh, or the
    Georama leaves into leaf)."""
    d_ = DETAIL[detail]; level, tufts = d_['level'], d_['tufts']
    # clumps: one crowning the top, a ring a little below, a ring under, so the crown is round from every side
    spots = [np.array([0, 0.55, 0])]
    for ring, (yy, rad, cnt) in enumerate(d_['rings']):
        off = rng.uniform(0, 2 * math.pi)
        for k in range(cnt):
            a = off + 2 * math.pi * (k + rng.uniform(-0.2, 0.2)) / cnt
            spots.append(np.array([math.cos(a) * rad, yy + rng.uniform(-0.12, 0.12), math.sin(a) * rad]))
    if d_['heart']:
        spots.append(np.array([rng.uniform(-0.15, 0.15), 0.05, rng.uniform(-0.15, 0.15)]))  # the heart, so no hole shows through
    sv, sf = SPHERE if level == 2 else icosphere(level)
    i0, i1, j0, j1 = set_['inside']
    for k, sp in enumerate(spots):
        c = cx + sp * cr
        r = np.array([1.0, 0.95, 1.0]) * d_['clump'] * cr * rng.uniform(0.88, 1.08) * (0.8 if d_['heart'] and k == len(spots) - 1 else 1.0)
        # lumpy: a few bumps on the sphere
        bumps = unit(rng.normal(size=(5, 3)))
        lump = 1 + sum(0.10 * np.clip(sv @ b, 0, 1) ** 3 for b in bumps) - 0.05
        P = c + sv * r * lump[:, None]
        outward = unit(sp if np.linalg.norm(sp) > 0.2 else [0, 1, 0])
        Nn = unit(0.55 * unit(sv * cr / r) + 0.45 * unit((P - cx) / cr))
        col = shade(P, cx, cr) * np.where(sv @ outward < -0.2, 0.85, 1.0) * d_['dark']  # under the clusters: their shade
        # leaves as dense as on the old picture, each face from the side it faces most (no stretching), from inside the crown
        face = sf.ravel()
        mid = sv[sf].mean(1)  # by where the face lies on the round clump: six big patches, few seams
        axis = np.repeat(np.argmax(np.abs(mid), 1), 3)
        if not d_['split']:  # light: all of it seen from its outer side (stretched only on the side it turns in)
            axis[:] = int(np.argmax(np.abs(outward)))
        local = (P[face] - c) * (d_['density'] / w)
        other = np.array([[2, 1], [0, 2], [0, 1]])[axis]  # x faces: z,y; y faces: x,z; z faces: x,y
        room = np.abs(local).max(0)  # a light tree's clump fits in the leaves whole: no fold across its few big faces
        uc = np.array([[rng.uniform(i0, i1), rng.uniform(j0, j1)] if detail == 'town' else
                       [rng.uniform(min(i0 + room.max(), (i0 + i1) / 2), max(i1 - room.max(), (i0 + i1) / 2)),
                        rng.uniform(min(j0 + room.max(), (j0 + j1) / 2), max(j1 - room.max(), (j0 + j1) / 2))] for _ in range(3)])
        UV = uc[axis] + np.stack([local[np.arange(len(face)), other[:, 0]], local[np.arange(len(face)), other[:, 1]]], 1)
        UV[:, 0] = i0 + np.abs((UV[:, 0] - i0) % (2 * (i1 - i0)) - (i1 - i0))  # mirrored inside the leaves: never the edge
        UV[:, 1] = j0 + np.abs((UV[:, 1] - j0) % (2 * (j1 - j0)) - (j1 - j0))
        key = face * 3 + axis  # a point is shared by the faces of one patch
        keys, first, inv = np.unique(key, return_index=True, return_inverse=True)
        pts = face[first]
        mesh.add(P[pts], Nn[pts], UV[first], np.stack([col[pts], col[pts], col[pts], np.ones(len(pts))], 1), inv.reshape(-1, 3))
    # leaf clusters: small copies of the picture's whole crown, its scalloped outline and all, spread evenly over the
    # crown's outside (top down to a little under its middle), facing out, each crossed with a second: from any side
    # the crown is layered leaf clusters with a broken, leafy edge, and the clumps under them its shade
    # (a detail's `top`: above it on the crown the clusters take the tree's own crown picture instead; 9: none)
    golden = math.pi * (3 - 5 ** 0.5)
    for k in range(tufts):
        yk = 1 - 1.6 * (k + 0.5) / tufts
        bush = d_['leaf'] == 'bush' and yk < d_['top']
        lo_u, hi_u = set_['leaf_u' if bush else 'crown_u']; lo_v, hi_v = set_['leaf_v' if bush else 'crown_v']
        tall = (hi_v - lo_v) / (hi_u - lo_u) if bush else set_.get('crown_tall', TUFT_TALL)
        # the bush brightened from under the crown to its top: sunlit above, its shade below (and in winter the
        # snow lies brightest on top)
        gain = set_['leaf_gain'][0] + (set_['leaf_gain'][1] - set_['leaf_gain'][0]) * (yk + 0.6) / 1.6 if bush else 1.0
        a = golden * k + rng.uniform(-0.3, 0.3)
        d = unit(np.array([math.cos(a) * math.sqrt(1 - yk * yk), yk, math.sin(a) * math.sqrt(1 - yk * yk)]) + rng.normal(size=3) * 0.12)
        at = cx + d * cr * rng.uniform(0.80, 0.97)
        nrm = unit(d + rng.normal(size=3) * 0.3)
        up = np.array([0.0, 1.0, 0.0]) - nrm * nrm[1]  # upright as far as it faces out
        if np.linalg.norm(up) < 0.3:
            up = np.array([math.cos(a), 0.0, math.sin(a)])
        b = unit(up); t = np.cross(b, nrm)
        tilt = rng.uniform(-0.45, 0.45)
        t, b = math.cos(tilt) * t + math.sin(tilt) * b, -math.sin(tilt) * t + math.cos(tilt) * b
        size = w * d_['tuft'] * rng.uniform(0.85, 1.15) * (1.0 if bush or d_['leaf'] == 'crown' else 1.25)
        bright = rng.uniform(0.92, 1.08)
        mirror = rng.random() < 0.5
        flip = bush and rng.random() < 0.5  # the bush is pointed at one end: either way up
        for cross in (0, 1):  # two crossed: never only a sliver edge on
            if cross:
                t = unit(nrm * 0.8 + t * 0.2)
            hx, hy = t * size / 2, b * size * tall / 2
            quad = np.array([at - hx - hy, at + hx - hy, at + hx + hy, at - hx + hy])
            uv = np.array([[lo_u, lo_v], [hi_u, lo_v], [hi_u, hi_v], [lo_u, hi_v]])
            if mirror:
                uv[:, 0] = uv[::-1, 0][[1, 0, 3, 2]]
            if flip:
                uv[:, 1] = uv[::-1, 1][[3, 2, 1, 0]]
            n4 = np.repeat(unit((at - cx) / cr * 0.8 + nrm * 0.2)[None], 4, 0)
            col = shade(quad, cx, cr) * bright * gain
            (leaf if bush else mesh).add(quad, n4, uv, np.stack([col, col, col, np.ones_like(col)], 1), [(0, 1, 2), (0, 2, 3)])


def crowns(set_, g, read):
    """The set's crowns of crossed pictures made round: each part fills the space its pictures took, from the part of
    the picture they show (its middle as the clumps' leaves). Flat parts (shadows on the ground) are kept as they are.
    Returns [(node name, [Mesh])]."""
    out = []
    for n in g['nodes']:
        if not re.search(set_['crowns'], n.get('name', '')) or 'mesh' not in n:
            continue
        parts = []
        for k, prim in enumerate(g['meshes'][n['mesh']]['primitives']):
            P = read(prim['attributes']['POSITION']); UV = read(prim['attributes']['TEXCOORD_0']); T = triangles(g, read, prim)
            mesh = Mesh()
            if np.ptp(P[:, 1]) < 1:
                N = read(prim['attributes']['NORMAL']) if 'NORMAL' in prim['attributes'] else np.tile([0.0, 1.0, 0.0], (len(P), 1))
                mesh.add(P, N, UV, np.ones((len(P), 4)), T)
            else:
                (u0, v0), (u1, v1) = UV.min(0), UV.max(0); du, dv = (u1 - u0) / 4, (v1 - v0) / 4
                part = dict(set_, crown_u=(u0, u1), crown_v=(v0, v1), inside=(u0 + du, u1 - du, v0 + dv, v1 - dv), crown_tall=(v1 - v0) / (u1 - u0))
                lo, hi = P.min(0), P.max(0)
                cx, cr = (lo + hi) / 2, (hi - lo) / 2 * set_['crown_fill']
                crown(part, cr[[0, 2]].mean() / 0.40, cx, cr, np.random.default_rng(int(hashlib.md5(f"{n['name']}{k}".encode()).hexdigest()[:8], 16)),
                      set_['detail'], mesh, Mesh())
            parts.append(mesh)
        out.append((n['name'], parts))
    return out


def trunk(set_, w, h, seed):
    """A round trunk the height of the flat one, its bark the picture's column (the game's own crown sits on it)."""
    rng = np.random.default_rng(seed)
    mesh = Mesh()
    n = 6
    lean = rng.uniform(-1, 1, 2) * 0.05 * w
    path = np.array([[lean[0] * (y / h) ** 2, y, lean[1] * (y / h) ** 2] for y in np.linspace(0, h, n)])
    r0 = 0.34 * w
    radii = [r0 * (1.3 if k == 0 else 1.0) * (1 - 0.2 * k / (n - 1)) for k in range(n)]
    tube(mesh, path, radii, 9, set_, w, np.array([0.0, 1.3 * h, 0.0]), np.array([w, 0.25 * h, w]), 1.05 * h)  # all under the "crown": shade at the foot
    return mesh, Mesh()


class Gltf:
    def __init__(self):
        self.g = {'asset': {'version': '2.0', 'generator': '3D Trees make_trees.py'}, 'scene': 0, 'scenes': [{'nodes': []}], 'nodes': [], 'meshes': [],
                  'materials': [], 'accessors': [], 'bufferViews': [], 'buffers': []}
        self.bin = bytearray()

    def view(self, data, target):
        while len(self.bin) % 4:
            self.bin.append(0)
        self.g['bufferViews'].append({'buffer': 0, 'byteOffset': len(self.bin), 'byteLength': len(data), 'target': target})
        self.bin += data
        return len(self.g['bufferViews']) - 1

    def acc(self, a, kind, target):
        comp = 5125 if a.dtype == np.uint32 else 5126
        acc = {'bufferView': self.view(a.tobytes(), target), 'componentType': comp, 'count': len(a) if a.ndim > 1 else a.size, 'type': kind}
        if kind == 'VEC3' and comp == 5126:
            acc['min'] = a.min(0).tolist(); acc['max'] = a.max(0).tolist()
        self.g['accessors'].append(acc)
        return len(self.g['accessors']) - 1

    def mesh(self, m, material):
        return self.meshes([(m, material)])

    def meshes(self, parts):
        prims = []
        for m, material in parts:
            P, N, UV, C, I = m.arrays()
            prims.append({'attributes': {'POSITION': self.acc(P, 'VEC3', 34962), 'NORMAL': self.acc(N, 'VEC3', 34962), 'TEXCOORD_0': self.acc(UV, 'VEC2', 34962),
                                         'COLOR_0': self.acc(C, 'VEC4', 34962)}, 'indices': self.acc(I, 'SCALAR', 34963), 'material': material})
        self.g['meshes'].append({'primitives': prims})
        return len(self.g['meshes']) - 1

    def save(self, path):
        self.g['buffers'] = [{'byteLength': len(self.bin), 'uri': os.path.basename(path) + '.bin'}]
        with open(path + '.bin', 'wb') as f:
            f.write(self.bin)
        with open(path, 'w') as f:
            json.dump(self.g, f, separators=(',', ':'))


def read_gltf(path):
    g = json.load(open(path)); b = open(path + '.bin', 'rb').read()
    def read(i):
        a = g['accessors'][i]; v = g['bufferViews'][a['bufferView']]
        n = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[a['type']]
        fmt = {5126: 'f', 5123: 'H', 5125: 'I', 5121: 'B'}[a['componentType']]
        off = v.get('byteOffset', 0) + a.get('byteOffset', 0); sz = struct.calcsize(fmt); st = v.get('byteStride', sz * n)
        return np.array([struct.unpack_from('<' + fmt * n, b, off + k * st) for k in range(a['count'])])
    return g, read


def triangles(g, read, prim):
    ix = read(prim['indices']).ravel().astype(int) if 'indices' in prim else np.arange(int(g['accessors'][prim['attributes']['POSITION']]['count']))
    if prim.get('mode', 4) == 5:  # a strip
        return np.array([(ix[k], ix[k + 1], ix[k + 2]) if k % 2 == 0 else (ix[k + 1], ix[k], ix[k + 2]) for k in range(len(ix) - 2)])
    return ix.reshape(-1, 3)


def worlds(path):
    """Each node's matrix to the scene (row vectors: p @ M), from the game's frames beside the published glTF."""
    fr = json.load(open(path.replace('.gltf', '.game.json')))['frames']
    out = {}
    def w(i):
        if i not in out:
            m = np.array(fr[i]['local_matrix'], float).reshape(4, 4)
            out[i] = m if fr[i]['parent'] < 0 else m @ w(fr[i]['parent'])
        return out[i]
    return [w(i) for i in range(len(fr))]


def to(points, m):
    return (np.c_[points, np.ones(len(points))] @ m)[:, :3]


def forest(s, g, read, W, path):
    """The tree line: rows of trees along each painted wall's foot, and the walls kept low as the wood's shade.
    Returns [(node name, [(Mesh, material name)], trees)] in each wall object's own space; an object's other parts
    (not the wall picture) are kept as they are."""
    walls = [i for i, n in enumerate(g['nodes']) if re.search(s['wall'], n.get('name', '')) and 'mesh' in n]
    isw = lambda pr: g['materials'][pr['material']]['name'] == s['wall_material']
    key = lambda p: (round(float(p[0])), round(float(p[2])))
    # the ground the trees stand on: the scene's other parts, seen from above
    ground = []
    for i, n in enumerate(g['nodes']):
        if 'mesh' not in n or re.search(s['nodes'], n.get('name', '')):
            continue
        for pr in g['meshes'][n['mesh']]['primitives']:
            if i in walls and isw(pr):
                continue
            q = to(read(pr['attributes']['POSITION']), W[i])
            ground.append(q[triangles(g, read, pr)])
    ground = np.concatenate(ground)
    def height(x, z, below):
        a, b, c = ground[:, 0], ground[:, 1], ground[:, 2]
        v0 = c[:, [0, 2]] - a[:, [0, 2]]; v1 = b[:, [0, 2]] - a[:, [0, 2]]; v2 = np.array([x, z]) - a[:, [0, 2]]
        d00 = (v0 * v0).sum(1); d01 = (v0 * v1).sum(1); d11 = (v1 * v1).sum(1); d20 = (v2 * v0).sum(1); d21 = (v2 * v1).sum(1)
        den = d00 * d11 - d01 * d01; ok = np.abs(den) > 1e-6; den = np.where(ok, den, 1)
        u = (d11 * d20 - d01 * d21) / den; v = (d00 * d21 - d01 * d20) / den
        hit = ok & (u >= 0) & (v >= 0) & (u + v <= 1)
        y = a[:, 1] + u * (c[:, 1] - a[:, 1]) + v * (b[:, 1] - a[:, 1])
        y = y[hit & (y < below)]
        return y.max() if len(y) else None
    taken = [to(np.zeros((1, 3)), W[i])[0] for i, n in enumerate(g['nodes']) if re.search(s['nodes'], n.get('name', '')) and 'mesh' in n]
    kinds = {}
    for k, (w, h) in enumerate(s['sizes']):
        kinds[k] = [[m.arrays() for m in tree(s, w, h, int(hashlib.md5(f"{s['town']}forest{w}{h}{v}".encode()).hexdigest()[:8], 16), 'forest')]
                    for v in range(VARIANTS)]
    rng = np.random.default_rng(11)
    out = []
    for wi in walls:
        trees, leaves, wall = Mesh(), Mesh(), Mesh(); count = 0
        kept = []
        for prim in g['meshes'][g['nodes'][wi]['mesh']]['primitives']:
            P = read(prim['attributes']['POSITION']); UV = read(prim['attributes']['TEXCOORD_0']); T = triangles(g, read, prim)
            if not isw(prim):  # another part of the object: as it is
                m = Mesh()
                N = read(prim['attributes']['NORMAL']) if 'NORMAL' in prim['attributes'] else np.tile([0.0, 1.0, 0.0], (len(P), 1))
                m.add(P, N, UV, np.ones((len(P), 4)), T)
                kept.append((m, g['materials'][prim['material']]['name']))
                continue
            Pw = to(P, W[wi])
            foot = {key(p): p[1] for p, uv in zip(Pw, UV) if uv[1] < 0.01}
            # the wall low: each point at its foot plus its share of the new height, the picture's trunks only
            lowP = np.array([[p[0], foot[key(p)] + uv[1] * s['wall_h'], p[2]] for p, uv in zip(Pw, UV)])
            lowUV = np.c_[UV[:, 0], UV[:, 1] * s['wall_v']]
            nrm = np.zeros_like(lowP)
            for a, b, c in T:
                n = np.cross(lowP[b] - lowP[a], lowP[c] - lowP[a]); nrm[[a, b, c]] += n
            sh = np.full(len(lowP), 0.9)
            wall.add(to(lowP, np.linalg.inv(W[wi])), nrm, lowUV, np.stack([sh, sh, sh, np.ones_like(sh)], 1), T)
            # its foot as paths (one, or a few pieces)
            nbr = {}
            for t in T:
                for a, b in ((t[0], t[1]), (t[1], t[2]), (t[2], t[0])):
                    ka, kb = key(Pw[a]), key(Pw[b])
                    if ka in foot and kb in foot and ka != kb and abs(Pw[a][1] - foot[ka]) < 0.5 and abs(Pw[b][1] - foot[kb]) < 0.5:
                        nbr.setdefault(ka, set()).add(kb); nbr.setdefault(kb, set()).add(ka)
            seen = set()
            while len(seen) < len(nbr):
                ends = [k for k, v in nbr.items() if len(v) == 1 and k not in seen]
                chain = [ends[0] if ends else next(k for k in nbr if k not in seen)]
                while True:
                    nxt = [k for k in nbr[chain[-1]] if k not in chain[-2:-1] and k not in chain]
                    if not nxt:
                        break
                    chain.append(nxt[0])
                seen.update(chain)
                if len(chain) < 2:
                    continue
                C = np.array([[x, foot[(x, z)], z] for x, z in chain], float)
                area = 0.5 * np.sum(C[:, 0] * np.roll(C[:, 2], -1) - np.roll(C[:, 0], -1) * C[:, 2])  # its bend: the town lies inside it
                seg = np.diff(C, axis=0); seglen = np.linalg.norm(seg[:, [0, 2]], axis=1); along = np.concatenate([[0], np.cumsum(seglen)])
                for off, start in s['rows']:
                    at = start * s['step']
                    while at < along[-1]:
                        j = min(np.searchsorted(along, at, side='right') - 1, len(seg) - 1)
                        f = (at - along[j]) / max(seglen[j], 1e-6)
                        p = C[j] + seg[j] * f
                        d = seg[j] / max(seglen[j], 1e-6)
                        inward = np.array([-d[2], 0, d[0]]) * (1 if area > 0 else -1)
                        o = -off + rng.uniform(-8, 8)  # rows are measured out from the town
                        spot = p + inward * o
                        at += s['step'] * rng.uniform(0.85, 1.15)
                        if any(np.hypot(*(spot - q)[[0, 2]]) < s['keep_off'] for q in taken):
                            continue
                        y = height(spot[0], spot[2], p[1] + 40)
                        if y is None or y < p[1] - 25:
                            if off < 0:
                                continue  # the town's side drops away here: no tree over the edge
                            y = p[1]
                        k = rng.integers(len(s['sizes'])); pick = kinds[k][rng.integers(VARIANTS)]
                        yaw = rng.uniform(0, 2 * math.pi); sc = rng.uniform(0.92, 1.08)
                        R = np.array([[math.cos(yaw), 0, math.sin(yaw)], [0, 1, 0], [-math.sin(yaw), 0, math.cos(yaw)]])
                        for into, (P0, N0, UV0, C0, I0) in zip((trees, leaves), pick):
                            q = (P0 * sc) @ R + np.array([spot[0], y - 2, spot[2]])
                            into.add(to(q, np.linalg.inv(W[wi])), N0 @ R, UV0, C0, I0.reshape(-1, 3))
                        count += 1
        parts = [(m, n) for m, n in [(trees, s['material']), (leaves, s['leaf_material']), (wall, s['wall_material'])] + kept if m.p]
        out.append((g['nodes'][wi]['name'], parts, count))
    return out


def main():
    data = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'data')
    for s in SETS:
        rel = f"gedit/{s['town']}/scene.scn.offset_{s['offset']}"
        g, read = read_gltf(os.path.join(data, rel + '.gltf'))
        sizes = {}
        for n in g['nodes']:
            if re.search(s['nodes'], n.get('name', '')) and 'mesh' in n:
                pos = read(g['meshes'][n['mesh']]['primitives'][0]['attributes']['POSITION'])
                w, h = np.ptp(pos[:, 0]), pos[:, 1].max()
                assert np.ptp(pos[:, 2]) < 0.01 and abs(pos[:, 1].min()) < 2, n['name']  # one flat picture on its foot
                sizes.setdefault((round(float(w), 1), round(float(h), 1)), []).append(n['name'])
        mat = next(m for m in g['materials'] if m.get('name') == s['material'])
        out_g = Gltf()
        out_g.g['materials'].append({'name': s['material'], 'alphaMode': 'MASK', 'alphaCutoff': 0.5, 'doubleSided': True,
                                     'pbrMetallicRoughness': {k: v for k, v in mat.get('pbrMetallicRoughness', {}).items() if k != 'baseColorTexture'}})
        if 'leaf_material' in s:
            out_g.g['materials'].append({'name': s['leaf_material'], 'alphaMode': 'MASK', 'alphaCutoff': 0.5, 'doubleSided': True})  # 1: leaf clusters
        tris = pts = 0
        for (w, h), names in sorted(sizes.items()):
            meshes = []
            for k in range(VARIANTS):
                seed = int(hashlib.md5(f"{s['town']}{w}{h}{k}".encode()).hexdigest()[:8], 16)
                m, leaf = trunk(s, w, h, seed) if s.get('kind') == 'trunk' else tree(s, w, h, seed, s.get('detail', 'town'))
                parts = [(x, i) for i, x in enumerate((m, leaf)) if x.p]
                for x, _ in parts:
                    tris += len(x.arrays()[4]) // 3
                    pts += len(x.arrays()[0])
                meshes.append(out_g.meshes(parts))
            for name in names:
                pick = int(hashlib.md5(name.encode()).hexdigest()[:8], 16) % VARIANTS
                out_g.g['nodes'].append({'name': name, 'mesh': meshes[pick]})
                out_g.g['scenes'][0]['nodes'].append(len(out_g.g['nodes']) - 1)
        for name, ms in crowns(s, g, read) if 'crowns' in s else []:
            out_g.g['nodes'].append({'name': name, 'mesh': out_g.meshes([(m, 0) for m in ms])}); out_g.g['scenes'][0]['nodes'].append(len(out_g.g['nodes']) - 1)
            print(f"{rel} {name}: round, {sum(len(m.arrays()[0]) for m in ms)} points")
        if 'wall' in s:
            def mi(name):  # a material by its name, added the first time
                names = [m['name'] for m in out_g.g['materials']]
                if name not in names:
                    out_g.g['materials'].append({'name': name, 'alphaMode': 'MASK', 'alphaCutoff': 0.25 if name == s['wall_material'] else 0.5, 'doubleSided': True})
                    names.append(name)
                return names.index(name)
            for name, parts, count in forest(s, g, read, worlds(os.path.join(data, rel + '.gltf')), rel):
                fm = out_g.meshes([(m, mi(n)) for m, n in parts])
                out_g.g['nodes'].append({'name': name, 'mesh': fm}); out_g.g['scenes'][0]['nodes'].append(len(out_g.g['nodes']) - 1)
                fp = [m.arrays() for m, n in parts[:2]]
                print(f"the tree line ({name}): {count} trees, {sum(len(a[0]) for a in fp)} points, {sum(len(a[4]) for a in fp) // 3} triangles, {len(parts)} parts")
        if s.get('land'):
            # Open World's land: one light tree the size of the first tree it took the crossed pictures from
            first = next(n['name'] for n in g['nodes'] if re.search(s['nodes'], n.get('name', '')) and n['name'].startswith('ki1'))
            (w, h) = next(k for k, v in sizes.items() if first in v)
            land, land_leaves = tree(s, w, h, 7, 'land')
            land_g = Gltf()
            land_g.g['materials'] = out_g.g['materials'][:2]
            land_g.g['nodes'].append({'name': LAND, 'mesh': land_g.meshes([(land, 0), (land_leaves, 1)])})
            land_g.g['scenes'][0]['nodes'].append(0)
            os.makedirs(os.path.join(out, 'trees3d'), exist_ok=True)
            land_g.save(os.path.join(out, 'trees3d/land.gltf'))
            lp = [land.arrays(), land_leaves.arrays()]
            print(f"trees3d/land.gltf (Open World's, as {first}): {sum(len(a[0]) for a in lp)} points, {sum(len(a[4]) for a in lp) // 3} triangles")
        os.makedirs(os.path.join(out, f"gedit/{s['town']}"), exist_ok=True)
        out_g.save(os.path.join(out, rel + '.mod.gltf'))
        print(f"{rel}.mod.gltf: {sum(len(v) for v in sizes.values())} trees, {len(sizes)} sizes, {len(out_g.g['meshes'])} meshes; a town tree {pts // max(len(sizes) * VARIANTS, 1)} points")


if __name__ == '__main__':
    main()
