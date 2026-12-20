"""What every World Restoration region is made with: surfaces cut to the game's own pictures, towers, domes, walls, palms, and
the glTF that game/world_restoration.cpp reads (node names and shape list: see there)."""
import json
import math
import os
import struct

import numpy as np

# ---- noise ---------------------------------------------------------------------------------------------------------

def rnd(*key):  # 0..1, the same each time for the same key
    h = 2166136261
    for k in key:
        for b in str(k).encode():
            h = (h ^ b) * 16777619 & 0xFFFFFFFF
    h ^= h >> 15
    h = h * 0x2C1B3C6D & 0xFFFFFFFF
    h ^= h >> 12
    return (h & 0xFFFFFF) / 0x1000000


def _lattice(i, j, seed):
    h = (np.asarray(i, np.int64) * 73856093 ^ np.asarray(j, np.int64) * 19349663 ^ seed * 83492791) & 0xFFFFFFFF
    h = (h ^ h >> 16) * 0x7FEB352D & 0xFFFFFFFF
    h = (h ^ h >> 15) * 0x46CA68B & 0xFFFFFFFF
    return ((h ^ h >> 16) & 0xFFFF) / 65535.0


def noise(x, y, seed=1):
    i, j = np.floor(x), np.floor(y)
    u, v = x - i, y - j
    u, v = u * u * (3 - 2 * u), v * v * (3 - 2 * v)
    a, b, c, d = (_lattice(i + p, j + q, seed) for p, q in ((0, 0), (1, 0), (0, 1), (1, 1)))
    return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v


def fractal(x, y, seed=1, octaves=4):
    return sum(noise(x * 2.03 ** k, y * 2.03 ** k, seed + k * 17) * 0.5 ** k for k in range(octaves)) / sum(0.5 ** k for k in range(octaves))


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def mix(a, b, t):
    return tuple(p + (q - p) * t for p, q in zip(a, b))


# ---- surfaces ------------------------------------------------------------------------------------------------------

class Style:
    """How a face is covered: cells `wide` x `high` of one picture, each wearing one of `cells` (u0, v0, u1, v1) by chance.
    Every other cell is mirrored, so that a part of a picture runs on without a seam. `foot` lies along the bottom row."""

    def __init__(self, picture, cells, wide, high, foot=None, tint=(1, 1, 1), odds=None, swap=False):
        self.picture, self.cells, self.wide, self.high, self.foot, self.tint, self.swap = picture, cells, wide, high, foot, tint, swap
        self.odds = odds or [1 / len(cells)] * len(cells)

    def tinted(self, tint):
        return Style(self.picture, self.cells, self.wide, self.high, self.foot, tint, self.odds, self.swap)

    def at(self, i, j, seed):
        if j == 0 and self.foot is not None:
            return self.foot, True
        if len(self.cells) == 1:
            return self.cells[0], False
        r, n = rnd(seed, i, j), 0
        while n + 1 < len(self.cells) and r > self.odds[n]:
            r -= self.odds[n]
            n += 1
        return self.cells[n], False


def clip(poly, axis, at, keep_above):
    out = []
    for k, p in enumerate(poly):
        q = poly[(k + 1) % len(poly)]
        a, b = (p[axis] - at) * (1 if keep_above else -1), (q[axis] - at) * (1 if keep_above else -1)
        if a >= 0:
            out.append(p)
        if a * b < 0:
            t = a / (a - b)
            out.append(tuple(p[c] + (q[c] - p[c]) * t for c in range(len(p))))
    return out


class Region:
    def __init__(self, ground, pictures):
        self.ground, self.pictures = ground, pictures  # height(x, z); name -> uri
        self.parts = {}
        self.kind, self.where = 'mass', 'city'
        self.halos, self.shape = [], []
        self.tint = (1.0, 1.0, 1.0)
        self.dark = True  # darker towards the ground

    def on(self, kind, where=None):
        self.kind, self.where = kind, where or self.where
        return self

    def put(self, picture, points, normals, uvs, colours, triangles):
        part = self.parts.setdefault((self.kind, self.where), {}).setdefault(picture, [[], [], [], [], [], 0])
        base = part[5]
        part[0].extend(points), part[1].extend(normals), part[2].extend(uvs), part[3].extend(colours)
        part[4].extend(tuple(base + i for i in t) for t in triangles)
        part[5] += len(points)

    def colour(self, p, tint, alpha=1.0):
        x, y, z = p
        wear = 0.90 + 0.16 * float(noise(x / 70 + y / 160, z / 70 - y / 190, 5))  # stone is never one tone
        if self.dark:
            wear *= 0.86 + 0.14 * float(smooth(-8, 55, y - self.ground(x, z)))
        c = [min(max(128 * wear * t * s, 0), 255) for t, s in zip(tint, self.tint)]
        return (*c, 128 * alpha)

    def poly(self, points, style, u_axis=None, normal=None, base=None, seed=0, offset=0.0, tint=None, alpha=None, plan=False):
        """A flat polygon in space covered by `style`; its picture stands upright (or along u_axis on level ground).
        `base`: the height its rows are counted from (walls: the ground there)."""
        pts = [np.asarray(p, float) for p in points]
        true = sum(np.cross(pts[k] - pts[0], pts[k + 1] - pts[0]) for k in range(1, len(pts) - 1))
        normal = true if normal is None or true @ np.asarray(normal, float) >= 0 else -true  # what is given only says which side
        length = np.linalg.norm(normal)
        if length < 1e-9:
            return
        normal = normal / length
        if u_axis is None:
            u_axis = (1, 0, 0) if abs(normal[1]) > 0.92 else (normal[2], 0, -normal[0])
        u = np.asarray(u_axis, float)
        u = u - normal * (u @ normal)
        u /= np.linalg.norm(u)
        v = np.cross(normal, u)
        if v[1] < -1e-6 or (abs(v[1]) <= 1e-6 and v[2] > 0):
            v = -v
        flat = [(p @ u, p @ v) for p in pts]
        if plan:  # laid from above: the picture runs on from one slope to the next
            u, v = np.array([1, -normal[0] / normal[1], 0]), np.array([0, normal[2] / normal[1], -1])
            flat = [(p[0], -p[2]) for p in pts]
        v0 = 0 if plan else min(q[1] for q in flat) if base is None else base * v[1] + min(p @ v - p[1] * v[1] for p in pts)
        u0 = offset
        origin = pts[0] - u * flat[0][0] - v * flat[0][1]
        tint = tint or style.tint
        lo = [min(q[k] for q in flat) for k in (0, 1)]
        hi = [max(q[k] for q in flat) for k in (0, 1)]
        for i in range(math.floor((lo[0] - u0) / style.wide + 1e-6), math.ceil((hi[0] - u0) / style.wide - 1e-6)):
            strip = clip(clip(flat, 0, u0 + i * style.wide, True), 0, u0 + (i + 1) * style.wide, False)
            if len(strip) < 3:
                continue
            for j in range(math.floor((lo[1] - v0) / style.high + 1e-6), math.ceil((hi[1] - v0) / style.high - 1e-6)):
                cell = clip(clip(strip, 1, v0 + j * style.high, True), 1, v0 + (j + 1) * style.high, False)
                if len(cell) < 3:
                    continue
                (a, b, c, d), foot = style.at(i, j, seed)
                uvs, where = [], []
                for q in cell:
                    s, t = (q[0] - u0) / style.wide - i, (q[1] - v0) / style.high - j
                    s = min(max(1 - s if i % 2 else s, 0), 1)
                    t = min(max(t if foot or j % 2 else 1 - t, 0), 1)  # a foot's picture hangs upside down
                    uvs.append((a + (c - a) * (t if style.swap else s), b + (d - b) * (s if style.swap else t)))
                    where.append(origin + u * q[0] + v * q[1])
                self.put(style.picture, where, [normal] * len(cell), uvs,
                         [self.colour(w, tint, 1.0 if alpha is None else alpha(w)) for w in where], [(0, k, k + 1) for k in range(1, len(cell) - 1)])

    def quad(self, picture, region, p0, p1, p2, p3, tint=(1, 1, 1), normal=None, turn=0):
        """One picture stretched over four corners: p0 its bottom left, p1 bottom right, p2 top right, p3 top left."""
        pts = [np.asarray(p, float) for p in (p0, p1, p2, p3)]
        n = np.cross(pts[1] - pts[0], pts[3] - pts[0]) if normal is None else np.asarray(normal, float)
        n = n / max(np.linalg.norm(n), 1e-9)
        a, b, c, d = region
        uv = [(a, d), (c, d), (c, b), (a, b)]
        self.put(picture, pts, [n] * 4, uv[turn:] + uv[:turn], [self.colour(p, tint) for p in pts], [(0, 1, 2), (0, 2, 3)])

    # ---- bodies ----

    def wall(self, a, b, y0, y1, style, y0b=None, y1b=None, base=None, seed=0, offset=0.0, tint=None):
        """An upright face from a to b (x, z), seen from the right of that way; heights may differ at b."""
        self.poly([(a[0], y0, a[1]), (b[0], y0 if y0b is None else y0b, b[1]), (b[0], y1 if y1b is None else y1b, b[1]), (a[0], y1, a[1])],
                  style, base=base, seed=seed, offset=offset, tint=tint, normal=(-(b[1] - a[1]), 0, b[0] - a[0]))

    def prism(self, outline, y0, y1, side, top=None, base=None, seed=0, tint=None):
        """Walls round an outline (x, z) that runs so that the outside is on the right, and its lid."""
        n = len(outline)
        for k in range(n):
            self.wall(outline[k], outline[(k + 1) % n], y0, y1, side, base=base, seed=(seed, k), tint=tint)
        if top is not None:
            self.poly([(x, y1, z) for x, z in outline], top, normal=(0, 1, 0), seed=seed, tint=tint)

    def box(self, x, z, y0, y1, wide, deep, style, turn=0.0, top=None, base=None, seed=0, tint=None):
        self.prism(square(x, z, wide / 2, deep / 2, turn), y0, y1, style, top or style, base=base, seed=seed, tint=tint)

    def lathe(self, x, z, profile, sides, style, keep=None, turn=0.0, tint=None, seed=0, round_=True, colour=None):
        """(radius, height) pairs turned about (x, z); keep(side, ring) leaves pieces out."""
        tint = tint or style.tint
        rings = []
        along = 0.0
        for k, (r, y) in enumerate(profile):
            if k:
                along += math.hypot(r - profile[k - 1][0], y - profile[k - 1][1])
            rings.append((r, y, along))
        reach = max(r for r, _ in profile)
        across = max(1, round(2 * math.pi * reach / style.wide / 2)) * 2  # cells round it, an even number
        per = max(1, round(sides / across))
        for k in range(len(rings) - 1):
            (r0, y0, s0), (r1, y1, s1) = rings[k], rings[k + 1]
            slope = math.atan2(r0 - r1, y1 - y0)
            for i in range(sides):
                if keep is not None and not keep(i, k):
                    continue
                a0, a1 = (turn + 2 * math.pi * (i + d) / sides for d in (0, 1))
                cell = i // per
                (a, b, c, d), _ = style.at(cell, int(s0 / style.high) + 1, seed)
                pts, normals, uvs = [], [], []
                middle = (a0 + a1) / 2
                for ang, r, y, s, e in ((a0, r0, y0, s0, i), (a1, r0, y0, s0, i + 1), (a1, r1, y1, s1, i + 1), (a0, r1, y1, s1, i)):
                    f = e / per - cell
                    f = 1 - f if cell % 2 else f
                    t = s / style.high % 2
                    t = 2 - t if t > 1 else t
                    if s1 - s0 > style.high * 0.98 and s == s1 and t < 0.02:
                        t = 1.0
                    pts.append((x + r * math.sin(ang), y, z + r * math.cos(ang)))
                    look = ang if round_ else middle
                    normals.append((math.cos(slope) * math.sin(look), math.sin(slope), math.cos(slope) * math.cos(look)))
                    uvs.append((a + (c - a) * f, d - (d - b) * t))
                cols = [self.colour(p, tint if colour is None else colour(p)) for p in pts]
                tris = [(0, 1, 2), (0, 2, 3)] if r1 > 1e-3 and r0 > 1e-3 else [(0, 1, 2)] if r1 <= 1e-3 else [(0, 2, 3)]
                self.put(style.picture, pts, normals, uvs, cols, tris)

    def solid(self, points):  # a convex face he meets
        kind, where = self.kind, self.where
        self.on('solid')
        n = len(points)
        self.put('', [tuple(map(float, p)) for p in points], [(0, 1, 0)] * n, [(0, 0)] * n, [(128, 128, 128, 128)] * n, [(0, k, k + 1) for k in range(1, n - 1)])
        self.on(kind, where)

    def block(self, outline, y0, y1, lid=True):
        n = len(outline)
        for k in range(n):
            (ax, az), (bx, bz) = outline[k], outline[(k + 1) % n]
            self.solid([(ax, y0, az), (bx, y0, bz), (bx, y1, bz), (ax, y1, az)])
        if lid:
            self.solid([(x, y1, z) for x, z in outline])

    def halo(self, x, y, z, size):
        self.halos.append((x, y, z, size))

    # ---- out ----

    def save(self, path):
        g = {'asset': {'version': '2.0', 'generator': 'World Restoration'}, 'scene': 0, 'scenes': [{'nodes': []}], 'nodes': [], 'meshes': [], 'accessors': [],
             'bufferViews': [], 'buffers': [], 'materials': [], 'textures': [], 'images': []}
        blob = bytearray()
        number = {}

        def add(data, kind, what, span=None):
            g['bufferViews'].append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': len(data)})
            blob.extend(data)
            blob.extend(b'\0' * (-len(blob) % 4))
            count = len(data) // {'VEC3': 12, 'VEC2': 8, 'SCALAR': 4, 'VEC4': 4}[kind]
            a = {'bufferView': len(g['bufferViews']) - 1, 'componentType': what, 'count': count, 'type': kind}
            if kind == 'VEC4':
                a['normalized'] = True
            if span is not None:
                a['min'], a['max'] = span
            g['accessors'].append(a)
            return len(g['accessors']) - 1

        triangles = {}
        for (kind, where), pictures in sorted(self.parts.items()):
            primitives = []
            for picture, (p, n, uv, c, t, _) in sorted(pictures.items()):
                p = np.array(p, '<f4')
                index = np.array(t, '<u4').ravel()
                # points that are the same are kept once
                row = np.concatenate([p, np.array(n, '<f4').round(3), np.array(uv, '<f4').round(5), np.array(c, '<f4').round()], 1)
                _, first, back = np.unique(row, axis=0, return_index=True, return_inverse=True)
                index = back.ravel()[index].astype('<u4')
                p = p[first]
                attributes = {'POSITION': add(p.tobytes(), 'VEC3', 5126, (p.min(0).tolist(), p.max(0).tolist()))}
                if kind != 'solid':
                    attributes['NORMAL'] = add(np.array(n, '<f4')[first].tobytes(), 'VEC3', 5126)
                    attributes['TEXCOORD_0'] = add(np.array(uv, '<f4')[first].tobytes(), 'VEC2', 5126)
                    attributes['COLOR_0'] = add(np.array(c, float)[first].round().clip(0, 255).astype('u1').tobytes(), 'VEC4', 5121)
                primitive = {'attributes': attributes, 'indices': add(index.tobytes(), 'SCALAR', 5125)}
                if picture:
                    if picture not in number:
                        number[picture] = len(g['images'])
                        g['images'].append({'uri': '../' + self.pictures[picture], 'name': picture})
                        g['textures'].append({'source': number[picture]})
                        g['materials'].append({'name': picture, 'doubleSided': True, 'alphaMode': 'MASK', 'alphaCutoff': 0.25,
                                               'pbrMetallicRoughness': {'baseColorTexture': {'index': number[picture]}, 'metallicFactor': 0}})
                    primitive['material'] = number[picture]
                primitives.append(primitive)
                triangles[kind] = triangles.get(kind, 0) + len(index) // 3
            g['meshes'].append({'primitives': primitives})
            g['nodes'].append({'name': f'{kind}.{where}', 'mesh': len(g['meshes']) - 1})
        if self.halos:
            h = np.array(self.halos, '<f4')
            attributes = {'POSITION': add(h[:, :3].tobytes(), 'VEC3', 5126, (h[:, :3].min(0).tolist(), h[:, :3].max(0).tolist())),
                          'TEXCOORD_0': add(np.stack([h[:, 3], h[:, 3]], 1).astype('<f4').tobytes(), 'VEC2', 5126)}
            g['meshes'].append({'primitives': [{'mode': 0, 'attributes': attributes, 'indices': add(np.arange(len(h), dtype='<u4').tobytes(), 'SCALAR', 5125)}]})
            g['nodes'].append({'name': 'halo.lanterns', 'mesh': len(g['meshes']) - 1})
        g['scenes'][0]['nodes'] = list(range(len(g['nodes'])))
        g['buffers'] = [{'uri': os.path.basename(path) + '.bin', 'byteLength': len(blob)}]
        os.makedirs(os.path.dirname(path), exist_ok=True)
        for name, data in ((path + '.bin', bytes(blob)), (path, json.dumps(g, separators=(',', ':')).encode()),
                           (path[:-5] + '.json', json.dumps({'shape': [[round(float(v), 3) for v in s] for s in self.shape]}).encode())):
            if os.path.exists(name):
                os.remove(name)  # never written in place: the live game's data may be a hard link to it
            open(name, 'wb').write(data)
        print({k: v for k, v in triangles.items()}, len(g['images']), 'pictures', len(blob) // 1024, 'KB')


def square(x, z, a, b, turn=0.0):
    """An outline (outside on the right) round (x, z): half sizes a along x, b along z."""
    c, s = math.cos(turn), math.sin(turn)
    return [(x + p * c + q * s, z - p * s + q * c) for p, q in ((-a, b), (a, b), (a, -b), (-a, -b))]


def ring(x, z, r, sides, turn=0.0):
    return [(x + r * math.sin(turn + 2 * math.pi * k / sides), z + r * math.cos(turn + 2 * math.pi * k / sides)) for k in range(sides)]


def picture_list(data, folder):
    """The game's name of each picture in a town's lists -> the uri of its finest."""
    import glob
    out = {}
    for doc in sorted(glob.glob(os.path.join(data, 'textures', 'gedit', folder, '*_img*.json'))):
        for e in json.load(open(doc, encoding='utf-8')).get('entries', []):
            if e.get('pictures') and e['pictures'][0].get('levels'):
                out.setdefault(e['name'], f"textures/gedit/{folder}/{e['pictures'][0]['levels'][0]}")
    return out


if __name__ == '__main__':  # a cell's corners lie where the polygon's do, and the whole of it is covered
    r = Region(lambda x, z: 0.0, {'p': 'p.png'})
    r.poly([(0, 0, 0), (250, 0, 0), (250, 130, 0), (0, 130, 0)], Style('p', [(0, 0, .5, .5)], 100, 100))
    p = r.parts[('mass', 'city')]['p']
    area = sum(np.linalg.norm(np.cross(np.subtract(p[0][b], p[0][a]), np.subtract(p[0][c], p[0][a]))) / 2 for a, b, c in p[4])
    assert abs(area - 250 * 130) < 1e-6 and all(0 <= u <= .5 and 0 <= v <= .5 for u, v in p[2]) and p[1][0][2] == 1
    o = square(0, 0, 1, 1)
    assert sum(o[k][0] * o[(k + 1) % 4][1] - o[(k + 1) % 4][0] * o[k][1] for k in range(4)) < 0
    print('ok')
