"""Norune's ground height under a point: rays down through the town's published scene models (the town ground and
the fixed parts at their part position). Used by make_pen.py so the posts stand on the grass.

usage: python ground.py <game data> x z [x z ...]    prints the highest surface under each point
"""
import glob
import json
import os
import sys

import numpy as np


def load_mesh(path):
    g = json.load(open(path))
    blob = open(path + '.bin', 'rb').read()

    def acc(i):
        a = g['accessors'][i]
        v = g['bufferViews'][a['bufferView']]
        n = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3}[a['type']]
        dt = {5126: np.float32, 5123: np.uint16, 5125: np.uint32, 5121: np.uint8}[a['componentType']]
        stride = v.get('byteStride', 0) or np.dtype(dt).itemsize * n
        start = v.get('byteOffset', 0) + a.get('byteOffset', 0)
        raw = np.frombuffer(blob, np.uint8, count=stride * (a['count'] - 1) + np.dtype(dt).itemsize * n, offset=start)
        rows = np.lib.stride_tricks.as_strided(raw, (a['count'], np.dtype(dt).itemsize * n), (stride, 1))
        return np.ascontiguousarray(rows).view(dt).reshape(a['count'], n)
    tris = []
    parent = {c: i for i, n in enumerate(g['nodes']) for c in n.get('children', [])}

    def world(i):
        n = g['nodes'][i]
        m = np.array(n['matrix']).reshape(4, 4).T if 'matrix' in n else np.eye(4)
        if 'translation' in n:
            m[:3, 3] = n['translation']
        return world(parent[i]) @ m if i in parent else m
    for i, n in enumerate(g['nodes']):
        if 'mesh' not in n:
            continue
        W = world(i)
        for p in g['meshes'][n['mesh']]['primitives']:
            P = acc(p['attributes']['POSITION']).astype(np.float64)
            P = P @ W[:3, :3].T + W[:3, 3]
            I = acc(p['indices']).reshape(-1) if 'indices' in p else np.arange(len(P))
            if p.get('mode', 4) == 5:  # a strip: every three in a row
                I = np.stack([I[:-2], I[1:-1], I[2:]], 1)
            elif p.get('mode', 4) == 4:
                I = I.reshape(-1, 3)
            else:
                continue
            tris.append(P[I])
    return np.concatenate(tris) if tris else np.zeros((0, 3, 3))


def heights(T, x, z):
    """Every surface height under (x, z) (barycentric test in the ground plane)."""
    a, b, c = T[:, 0], T[:, 1], T[:, 2]
    d = (b[:, 2] - c[:, 2]) * (a[:, 0] - c[:, 0]) + (c[:, 0] - b[:, 0]) * (a[:, 2] - c[:, 2])
    ok = np.abs(d) > 1e-9
    l1 = ((b[:, 2] - c[:, 2]) * (x - c[:, 0]) + (c[:, 0] - b[:, 0]) * (z - c[:, 2])) / np.where(ok, d, 1)
    l2 = ((c[:, 2] - a[:, 2]) * (x - c[:, 0]) + (a[:, 0] - c[:, 0]) * (z - c[:, 2])) / np.where(ok, d, 1)
    l3 = 1 - l1 - l2
    inside = ok & (l1 >= -1e-6) & (l2 >= -1e-6) & (l3 >= -1e-6)
    return (l1 * a[:, 1] + l2 * b[:, 1] + l3 * c[:, 1])[inside]


if __name__ == '__main__':
    data = sys.argv[1]
    pts = [float(v) for v in sys.argv[2:]]
    e01 = os.path.join(data, 'gedit/e01')
    for path in sorted(glob.glob(os.path.join(e01, 'scene.scn.offset_*.gltf'))):
        T = load_mesh(path)
        if not len(T):
            continue
        lo, hi = T.reshape(-1, 3).min(0), T.reshape(-1, 3).max(0)
        if hi[0] - lo[0] < 800:
            continue
        print(os.path.basename(path), 'box', lo.round(0), hi.round(0))
        for x, z in zip(pts[::2], pts[1::2]):
            print('   ', x, z, np.round(np.sort(heights(T, x, z)), 2))
