"""The dog's bed in Toan's house (the opening's house scene, opdat/toan/t0101.mds): a low oval cushion quilted in the
room's own teal patchwork, burlap sides, a burlap bolster along the wall and the tail end and an old striped blanket
over the bolster's corner. Everything is drawn with the house's own pictures (i01t05, i01t06), so it sits in the room
like the rest of the furniture.

Writes the mod's data/opdat/toan/t0101.mod.gltf (+ .bin), whose one new node 'dogbed' the game draws as an object
added to the house by data/opdat/toan/t0101.mds.add.json (a copy of obj60 with this mesh). The dog itself is drawn
on the cushion by companions_town.cpp (OpeningDog*), at BED_CENTER and CUSHION_TOP below.

usage: python make_dogbed.py [mod folder]      (self-check: python make_dogbed.py --check)
"""
import json
import math
import os
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
MOD = os.path.dirname(HERE)
BED_CENTER = (-41.0, 0.0, 1.0)  # game units, the house's own space (floor y 0, the front door at x -47.6, z -14.6)
RX, RZ, CUSHION_TOP = 4.6, 7.0, 0.9  # the cushion's half width (toward the wall), half length, height
# texture regions (u0, v0, u1, v1) of the house's pictures, glTF uv (v down)
TEAL = ('i01t05', (0.27, 0.82, 0.49, 0.99))     # patchwork quilt
BURLAP = ('i01t06', (0.006, 0.88, 0.242, 0.994))  # sacking
BLANKET = ('i01t06', (0.40, 0.01, 0.68, 0.30))   # the bed linen with its red stripe


def ellipse(t, inset=0.0, rx=RX, rz=RZ):
    """Point on the oval at angle t (0: toward the room, +x; pi/2: the tail end, +z), moved inset inward."""
    p = np.array([rx * math.cos(t), 0.0, rz * math.sin(t)])
    n = np.array([math.cos(t) / rx, 0.0, math.sin(t) / rz])
    return p - inset * n / np.linalg.norm(n), n / np.linalg.norm(n)


class Part:
    def __init__(self, material):
        self.material, self.P, self.UV, self.T = material, [], [], []

    def quad(self, a, b, c, d, uv):
        """a b c d counter-clockwise seen from outside; uv: their four texture points."""
        i = len(self.P)
        self.P += [a, b, c, d]
        self.UV += list(uv)
        self.T += [(i, i + 1, i + 2), (i, i + 2, i + 3)]

    def tri(self, a, b, c, uv):
        i = len(self.P)
        self.P += [a, b, c]
        self.UV += list(uv)
        self.T.append((i, i + 1, i + 2))


def region(reg, s0, t0, s1, t1):
    u0, v0, u1, v1 = reg
    return [(u0 + (u1 - u0) * s, v0 + (v1 - v0) * t) for s, t in ((s0, t0), (s1, t0), (s1, t1), (s0, t1))]


def tube_ring(t, a, centre_inset, r, y):
    """Point on the bolster's tube at path angle t, around-angle a (0: outward, pi/2: up)."""
    c, n = ellipse(t, centre_inset)
    return c + n * r * math.cos(a) + np.array([0, y + r * math.sin(a), 0])


def build():
    N = 64
    ts = np.linspace(0, 2 * math.pi, N + 1)
    teal, burlap, blanket = Part(TEAL[0]), Part(BURLAP[0]), Part(BLANKET[0])
    h, r = CUSHION_TOP, 0.45
    # cushion side: from the floor up and over the rounded edge; burlap repeated every 4 segments
    prof = [(0.0, 0.0), (0.0, h - r)] + [(r - r * math.cos(a), h - r + r * math.sin(a)) for a in np.linspace(0, math.pi / 2, 4)[1:]]
    for i in range(N):
        for k in range(len(prof) - 1):
            (d0, y0), (d1, y1) = prof[k], prof[k + 1]
            p00, _ = ellipse(ts[i], d0)
            p10, _ = ellipse(ts[i + 1], d0)
            p01, _ = ellipse(ts[i], d1)
            p11, _ = ellipse(ts[i + 1], d1)
            s0, s1 = (i % 4) / 4, (i % 4 + 1) / 4
            burlap.quad(p00 + [0, y0, 0], p01 + [0, y1, 0], p11 + [0, y1, 0], p10 + [0, y0, 0],
                        [region(BURLAP[1], s0, 1 - k / (len(prof) - 1), s1, 1 - (k + 1) / (len(prof) - 1))[j] for j in (0, 3, 2, 1)])
    # cushion top: rings in to the centre, the quilt laid across it once
    rings = [1.0, 0.7, 0.4, 0.0]
    inner = r
    for k in range(len(rings) - 1):
        for i in range(N):
            pts = []
            for f in (rings[k], rings[k + 1]):
                for t in (ts[i], ts[i + 1]):
                    p = np.array([(RX - inner) * f * math.cos(t), 0.0, (RZ - inner) * f * math.sin(t)])
                    pts.append(p + [0, h + 0.06 * (1 - f), 0])  # plumped a little in the middle
            a, b, c, d = pts[0], pts[1], pts[3], pts[2]
            uv = [(TEAL[1][0] + (TEAL[1][2] - TEAL[1][0]) * (q[0] / (2 * RX) + 0.5),
                   TEAL[1][1] + (TEAL[1][3] - TEAL[1][1]) * (q[2] / (2 * RZ) + 0.5)) for q in (a, b, c, d)]
            if k == len(rings) - 2:
                teal.tri(a, d, b, [uv[0], uv[3], uv[1]])
            else:
                teal.quad(a, d, c, b, [uv[0], uv[3], uv[2], uv[1]])
    # bolster: a burlap tube along the rim from the room-side corner of the tail end, round the wall side
    t0, t1, M, R, inset = math.radians(15), math.radians(255), 40, 1.0, 1.0
    yb = max(h - 0.35, R)  # resting on the floor, standing up round the low cushion
    path = np.linspace(t0, t1, M + 1)
    arounds = np.linspace(-math.pi / 2, 3 * math.pi / 2, 13)
    for i in range(M):
        for j in range(len(arounds) - 1):
            p = [tube_ring(path[i + di], arounds[j + dj], inset, R, yb) for di, dj in ((0, 0), (1, 0), (1, 1), (0, 1))]
            s0, s1 = (i % 3) / 3, (i % 3 + 1) / 3
            burlap.quad(p[0], p[3], p[2], p[1], [region(BURLAP[1], s0, j / 12, s1, (j + 1) / 12)[k] for k in (0, 3, 2, 1)])
    for t, sign in ((t0, -1), (t1, 1)):  # round ends
        c, n = ellipse(t, inset)
        along = np.cross([0, 1, 0], n) * sign
        for j in range(len(arounds) - 1):
            for q in range(4):
                b0, b1 = q * math.pi / 8, (q + 1) * math.pi / 8
                p = []
                for a, b in ((arounds[j], b0), (arounds[j + 1], b0), (arounds[j + 1], b1), (arounds[j], b1)):
                    ring = n * math.cos(a) + np.array([0, 1.0, 0]) * math.sin(a)
                    p.append(c + [0, yb, 0] + R * (ring * math.cos(b) + along * math.sin(b)))
                quad = (p[0], p[3], p[2], p[1]) if sign > 0 else (p[0], p[1], p[2], p[3])
                burlap.quad(*quad, region(BURLAP[1], 0.0, j / 12, 0.25, (j + 1) / 12))
    # the blanket: draped over the bolster at the tail end's wall corner, in soft folds
    bt0, bt1, BM = math.radians(95), math.radians(150), 14
    across = np.linspace(-1.0, 1.0, 9)  # from the cushion (-1) over the bolster's top to the outside (1)
    def drape(t, x):
        c, n = ellipse(t, inset)
        fold = 0.12 * math.sin(7 * t + 2.0 * x)
        if x < -0.5:  # lying on the cushion
            return c + n * (R * 2 * (x + 0.5) - R * 0.6) + [0, h + 0.08 + fold * 0.5, 0]
        a = math.pi / 2 - (x + 0.5) / 1.5 * math.pi * 0.85
        return c + n * (R + 0.1 + fold) * math.cos(a) + [0, max(0.02, yb + (R + 0.1 + fold) * math.sin(a)), 0]  # its hem on the floor
    bp = np.linspace(bt0, bt1, BM + 1)
    for i in range(BM):
        for j in range(len(across) - 1):
            p = [drape(bp[i + di], across[j + dj]) for di, dj in ((0, 0), (0, 1), (1, 1), (1, 0))]
            blanket.quad(*p, region(BLANKET[1], i / BM, j / 8, (i + 1) / BM, (j + 1) / 8))
            blanket.quad(p[0], p[3], p[2], p[1], region(BLANKET[1], i / BM, j / 8, (i + 1) / BM, (j + 1) / 8))  # its back
    return [teal, burlap, blanket]


def normals(P, T):
    """Smooth normals over points at the same place (quads are split per face for their texture)."""
    P = np.asarray(P, float)
    key = np.round(P, 3)
    _, inv = np.unique(key, axis=0, return_inverse=True)
    inv = inv.reshape(-1)
    acc = np.zeros((inv.max() + 1, 3))
    for a, b, c in T:
        n = np.cross(P[b] - P[a], P[c] - P[a])
        for v in (a, b, c):
            acc[inv[v]] += n
    N = acc[inv]
    return N / np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-9)


def merge(parts):
    """Parts with the same picture become one primitive."""
    out = {}
    for p in parts:
        m = out.setdefault(p.material, Part(p.material))
        base = len(m.P)
        m.P += [np.asarray(q, float) for q in p.P]
        m.UV += p.UV
        m.T += [(a + base, b + base, c + base) for a, b, c in p.T]
    return list(out.values())


def write(parts, out_dir):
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

    for p in merge(parts):
        P = np.asarray(p.P, np.float32)
        N = normals(P, p.T).astype(np.float32)
        UV = np.asarray(p.UV, np.float32)
        T = np.asarray(p.T, np.uint32).reshape(-1)
        materials.append({'name': p.material, 'pbrMetallicRoughness': {'baseColorFactor': [1, 1, 1, 1], 'metallicFactor': 0}})
        prims.append({'attributes': {'POSITION': add(P, 5126, 'VEC3', 34962, True), 'NORMAL': add(N, 5126, 'VEC3', 34962),
                                     'TEXCOORD_0': add(UV, 5126, 'VEC2', 34962)},
                      'indices': add(T, 5125, 'SCALAR', 34963), 'material': len(materials) - 1})
    doc = {'asset': {'version': '2.0', 'generator': 'Companions of Terra make_dogbed.py'},
           'scene': 0, 'scenes': [{'nodes': [0]}], 'nodes': [{'name': 'dogbed', 'mesh': 0}],
           'meshes': [{'name': 'dogbed', 'primitives': prims}], 'materials': materials,
           'accessors': accessors, 'bufferViews': views, 'buffers': [{'uri': 't0101.mod.gltf.bin', 'byteLength': len(blob)}]}
    os.makedirs(out_dir, exist_ok=True)
    put(os.path.join(out_dir, 't0101.mod.gltf.bin'), bytes(blob))
    put(os.path.join(out_dir, 't0101.mod.gltf'), json.dumps(doc, indent=1).encode())
    x, y, z = BED_CENTER
    add_doc = {'version': 1, 'objects': [{'scene': 0, 'copy': 'obj60', 'name': 'dogbed', 'mesh': 'dogbed',
                                          'matrix': [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1]}]}
    put(os.path.join(out_dir, 't0101.mds.add.json'), json.dumps(add_doc, indent=1).encode())
    return sum(len(p.T) for p in parts)


def put(path, data):
    """A new file in place of the old (the deployed folders hard-link the mod's files: never write one in place)."""
    tmp = path + '.new'
    with open(tmp, 'wb') as f:
        f.write(data)
    os.replace(tmp, path)


def check():
    parts = build()
    P = np.concatenate([np.asarray(p.P, float) for p in parts])
    assert P[:, 1].min() >= -1e-6, 'nothing under the floor'
    assert abs(P[:, 0]).max() <= RX + 0.5 and abs(P[:, 2]).max() <= RZ + 0.5, 'about its oval'
    for p in parts:
        uv = np.asarray(p.UV)
        assert len(uv) == len(p.P) and uv.min() >= 0 and uv.max() <= 1
    print('make_dogbed: ok,', sum(len(p.T) for p in parts), 'triangles')


if __name__ == '__main__':
    if sys.argv[1:] == ['--check']:
        check()
    else:
        mod = sys.argv[1] if len(sys.argv) > 1 else MOD
        n = write(build(), os.path.join(mod, 'data', 'opdat', 'toan'))
        print('dogbed:', n, 'triangles ->', os.path.join(mod, 'data', 'opdat', 'toan'))
