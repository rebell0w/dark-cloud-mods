"""Fishing Overhaul's rowboat at Queens: a copy of the harbour lamp's pack (gedit/e03/chara/e228lamp) under the name
gedit/fishing/fishboat, its one object (lamp__m) replaced by a clinker-built rowboat painted on the lamp's own picture.
fishing_overhaul.cpp (FishingWorldDraw) draws it on the sea below the Queens pier with Toan standing in it.

Model space: the water line at y 0, the bow toward +z. Toan's feet stand at FLOOR_Y.

usage: py make_boat.py [game data]       (self-check: py make_boat.py --check)
"""
import json
import math
import os
import shutil
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
MOD = os.path.dirname(HERE)
DATA = next((a for a in sys.argv[1:] if not a.startswith('--')),
            os.path.join(os.path.dirname(os.path.dirname(MOD)), 'Chronicle', 'port', 'run', 'data'))
SRC_DIR, SRC = 'gedit/e03/chara', 'e228lamp'
DIR, NAME = 'gedit/fishing', 'fishboat'
OBJECT, MATERIAL = 'lamp__m', 'e228lamp'
L, BEAM, DEPTH, DRAFT = 34.0, 11.5, 4.4, 1.3  # length, beam, keel to gunwale (amidships), keel below the water
FLOOR_Y = 0.6 - DRAFT                          # the boards Toan stands on, from the water line
# picture regions (u0, v0, u1, v1), glTF uv (v down)
OUTER, INNER, RIM, SEAT = (0, 0, 1, .5), (0, .5, 1, .75), (0, .75, .5, 1), (.5, .75, 1, 1)


def fnv(text):
    h = 0xcbf29ce484222325
    for b in text.encode():
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return f'{h:016x}'


def half_width(z):
    t = min(1.0, abs(2 * z / L))
    pinch = 1.0 if z > 0 else 0.65  # the bow comes to a point, the stern ends in a transom
    return BEAM / 2 * (1 - pinch * t * t) ** 0.55


def sheer(z):
    return DEPTH * (1 + 0.3 * (2 * z / L) ** 2)


class Mesh:
    def __init__(self):
        self.P, self.N, self.UV, self.T = [], [], [], []

    def grid(self, rows, uv, flip=False):
        """rows: list of rows of points; a quad between each two; uv region stretched over the grid."""
        u0, v0, u1, v1 = uv
        base = len(self.P)
        R, C = len(rows), len(rows[0])
        for i, row in enumerate(rows):
            for j, p in enumerate(row):
                self.P.append(p)
                self.UV.append((u0 + (u1 - u0) * j / (C - 1), v0 + (v1 - v0) * i / (R - 1)))
        for i in range(R - 1):
            for j in range(C - 1):
                a, b, c, d = base + i * C + j, base + i * C + j + 1, base + (i + 1) * C + j + 1, base + (i + 1) * C + j
                self.T += [(a, c, b), (a, d, c)] if flip else [(a, b, c), (a, c, d)]

    def finish(self):
        P = np.array(self.P, np.float32)
        N = np.zeros_like(P)
        for a, b, c in self.T:
            n = np.cross(P[b] - P[a], P[c] - P[a])
            N[[a, b, c]] += n
        N /= np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-6)
        return P, N, np.array(self.UV, np.float32), np.array(self.T, np.uint16)


def section(z, k, inset=0.0):
    """Points across the hull at z, gunwale to gunwale through the keel (k+1 of them)."""
    w, top = max(half_width(z) - inset, 0.0), sheer(z)
    pts = []
    for i in range(k + 1):
        a = -math.pi / 2 + math.pi * i / k
        y = top * (1 - abs(math.cos(a)) ** 0.35) + inset * 0.8
        pts.append((w * math.sin(a), y - DRAFT, z))
    return pts


def build():
    m = Mesh()
    zs = [-L / 2 + L * i / 24 for i in range(25)]
    m.grid([section(z, 10) for z in zs], OUTER, flip=True)              # the hull, outside
    m.grid([section(z, 10, 0.35) for z in zs], INNER)                    # and in
    for side in (0, 10):                                                 # the gunwales: outer edge to inner
        m.grid([[section(z, 10)[side], section(z, 10, 0.35)[side]] for z in zs], RIM, flip=side == 0)
    stern = -L / 2                                                       # the transom
    m.grid([section(stern, 10), section(stern, 10, 0.35)], RIM)
    edge = section(stern, 10)                                            # and its board, closed
    mid = (0.0, min(p[1] for p in edge) + 1.4, stern)
    m.grid([edge, [mid] * len(edge)], OUTER)
    m.grid([[(x, y, z + 0.35) for x, y, z in edge], [(mid[0], mid[1], mid[2] + 0.35)] * len(edge)], INNER, flip=True)
    for z, d in ((-10.0, 2.6), (1.0, 2.4), (10.0, 2.0)):                   # three thwarts
        w = half_width(z) - 0.4
        y = sheer(z) * 0.62 - DRAFT
        m.grid([[(-w, y, z - d / 2), (w, y, z - d / 2)], [(-w, y, z + d / 2), (w, y, z + d / 2)]], SEAT)
        m.grid([[(-w, y - 0.5, z - d / 2), (w, y - 0.5, z - d / 2)], [(-w, y, z - d / 2), (w, y, z - d / 2)]], SEAT)
    fw = half_width(0) - 1.0                                             # floor boards where he stands
    m.grid([[(-fw, FLOOR_Y, -9), (fw, FLOOR_Y, -9)], [(-fw, FLOOR_Y, 9), (fw, FLOOR_Y, 9)]], INNER)
    return m.finish()


def paint(path):
    """Weathered blue-grey planks outside, honey wood inside, dark rails, pale seats (128x128, the lamp's size)."""
    rng = np.random.default_rng(7)
    im = Image.new('RGBA', (128, 128))
    d = ImageDraw.Draw(im)

    def planks(box, base, n, seam):
        x0, y0, x1, y1 = box
        h = (y1 - y0) / n
        for i in range(n):
            shade = 1 + rng.uniform(-0.08, 0.08)
            d.rectangle((x0, y0 + i * h, x1, y0 + (i + 1) * h), fill=tuple(int(c * shade) for c in base) + (255,))
            d.line((x0, y0 + (i + 1) * h - 1, x1, y0 + (i + 1) * h - 1), fill=seam + (255,))
    planks((0, 0, 128, 64), (86, 104, 120), 7, (40, 46, 52))   # painted hull, the strakes
    d.rectangle((0, 0, 128, 6), fill=(150, 66, 48, 255))        # red stripe under the gunwale
    planks((0, 64, 128, 96), (160, 118, 72), 4, (92, 64, 36))  # inside
    planks((0, 96, 64, 128), (88, 60, 38), 2, (50, 34, 22))    # rails
    planks((64, 96, 128, 128), (184, 150, 104), 3, (110, 84, 52))  # seats and floor ends
    a = np.asarray(im).astype(np.float32)
    a[..., :3] += rng.normal(0, 6, (128, 1, 1)) + rng.normal(0, 4, (128, 128, 1))  # grain along the planks
    a = np.clip(a, 0, 255)
    Image.fromarray(a.astype(np.uint8)).filter(ImageFilter.SMOOTH).save(path)


def gltf(P, N, UV, T, out):
    blob = b''
    views, accs = [], []

    def add(arr, target, kind, comp, minmax=False):
        nonlocal blob
        data = arr.tobytes()
        views.append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': len(data), 'target': target})
        blob += data + b'\0' * (-len(data) % 4)
        acc = {'bufferView': len(views) - 1, 'componentType': comp, 'count': len(arr), 'type': kind}
        if minmax:
            acc['min'], acc['max'] = arr.min(0).tolist(), arr.max(0).tolist()
        accs.append(acc)
        return len(accs) - 1
    prim = {'attributes': {'POSITION': add(P, 34962, 'VEC3', 5126, True), 'NORMAL': add(N, 34962, 'VEC3', 5126),
                           'TEXCOORD_0': add(UV, 34962, 'VEC2', 5126)},
            'indices': add(T.reshape(-1), 34963, 'SCALAR', 5123), 'material': 0}
    doc = {'asset': {'version': '2.0', 'generator': 'Fishing Overhaul make_boat.py'}, 'scene': 0,
           'scenes': [{'name': NAME, 'nodes': [0]}],
           'nodes': [{'name': OBJECT, 'mesh': 0, 'translation': [0, 0, 0], 'rotation': [0, 0, 0, 1], 'scale': [1, 1, 1]}],
           'meshes': [{'name': OBJECT, 'primitives': [prim]}],
           'materials': [{'name': MATERIAL, 'doubleSided': True, 'pbrMetallicRoughness': {'metallicFactor': 0, 'roughnessFactor': 1}}],
           'accessors': accs, 'bufferViews': views,
           'buffers': [{'byteLength': len(blob), 'uri': f'{NAME}.mod.gltf.bin'}]}
    put_bytes(blob, out + '.bin')
    put_json(doc, out)


def put_bytes(data, dest):
    """A new file (never written in place: data_modded hard-links mod files)."""
    with open(dest + '.new', 'wb') as f:
        f.write(data)
    os.replace(dest + '.new', dest)


def put_json(obj, dest, **kw):
    put_bytes(json.dumps(obj, **kw).encode('utf-8'), dest)


def put(src, dest):
    shutil.copyfile(src, dest + '.new')
    os.replace(dest + '.new', dest)


def main():
    P, N, UV, T = build()
    if '--check' in sys.argv:
        assert len(P) < 65536 and T.max() < len(P)
        assert abs(P[:, 2].max() - L / 2) < 1e-3 and P[:, 1].min() < -DRAFT + 0.01
        assert -DRAFT < FLOOR_Y < 0, FLOOR_Y
        assert 0 <= UV.min() and UV.max() <= 1
        print('ok', len(P), 'points', len(T), 'triangles')
        return
    out = os.path.join(MOD, 'data', DIR)
    tex = os.path.join(MOD, 'data', 'textures', DIR)
    os.makedirs(out, exist_ok=True)
    os.makedirs(tex, exist_ok=True)
    src = lambda *p: os.path.join(DATA, *p)  # noqa: E731
    put(src(SRC_DIR, f'{SRC}.chr'), os.path.join(out, f'{NAME}.chr'))
    put(src(SRC_DIR, f'{SRC}.game.json'), os.path.join(out, f'{NAME}.game.json'))
    put(src(SRC_DIR, f'{SRC}.gltf.bin'), os.path.join(out, f'{NAME}.gltf.bin'))
    bundle = json.load(open(src(SRC_DIR, f'{SRC}.gltf'), encoding='utf-8'))
    bundle['buffers'][0]['uri'] = f'{NAME}.gltf.bin'
    for image in bundle.get('images', []):
        image['uri'] = f'../../textures/{DIR}/{NAME}_0.png'
    put_json(bundle, os.path.join(out, f'{NAME}.gltf'))
    gltf(P, N, UV, T, os.path.join(out, f'{NAME}.mod.gltf'))
    # the picture: the copy's own texture document (its tag comes from its path)
    doc_name = f'{SRC}-{SRC}_img-{fnv(f"{SRC_DIR}/{SRC}.chr/{SRC}.img")}.json'
    doc = json.load(open(src('textures', SRC_DIR, doc_name), encoding='utf-8'))
    for entry in doc['entries']:
        for picture in entry['pictures']:
            picture['levels'] = [f'{NAME}_0.png']
    put_json(doc, os.path.join(tex, f'{NAME}-{SRC}_img-{fnv(f"{DIR}/{NAME}.chr/{SRC}.img")}.json'), indent=2)
    paint(os.path.join(tex, f'{NAME}_0.png'))
    # the copy's sources, as models.json has the lamp's (same bytes)
    index = json.load(open(src('models.json'), encoding='utf-8'))
    added = {k.replace(f'{SRC_DIR}/{SRC}.chr/', f'{DIR}/{NAME}.chr/'): dict(v, bundle=f'{DIR}/{NAME}.gltf')
             for k, v in index.items() if k.startswith(f'{SRC_DIR}/{SRC}.chr/')}
    assert added, 'the lamp is not in models.json'
    put_json(dict(sorted(added.items())), os.path.join(MOD, 'data', 'fishing.models.json'), indent=2)
    print('wrote', NAME, len(P), 'points', len(T), 'triangles;', sorted(added))


if __name__ == '__main__':
    main()
