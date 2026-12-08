"""Rounded copies of a game model's rigid parts, for Companions of Terra models made from game monsters: each mesh
node's triangles split in four along the curve its normals describe (smooth_mesh.py), written as a mod glTF that
the engine draws in place of the game's mesh of the same node name. Hidden nodes become one zero-size triangle.

    import smooth_model
    smooth_model.write(bundle_path, out_mod_path, hidden=[...], generator='...', preview=(path, {suffix: png}))
"""
import json
import os
import struct

import numpy as np

import smooth_mesh

COMPONENTS = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}
DTYPES = {5126: np.float32, 5123: np.uint16, 5121: np.uint8, 5125: np.uint32}


class _Reader:
    def __init__(self, path):
        self.doc = json.load(open(path, encoding='utf-8'))
        self.blob = open(os.path.join(os.path.dirname(path), self.doc['buffers'][0]['uri']), 'rb').read()

    def acc(self, i):
        a = self.doc['accessors'][i]
        v = self.doc['bufferViews'][a['bufferView']]
        n = COMPONENTS[a['type']]
        dt = DTYPES[a['componentType']]
        size = np.dtype(dt).itemsize * n
        stride = v.get('byteStride', 0) or size
        start = v.get('byteOffset', 0) + a.get('byteOffset', 0)
        raw = np.frombuffer(self.blob, np.uint8, count=stride * (a['count'] - 1) + size, offset=start)
        rows = np.lib.stride_tricks.as_strided(raw, (a['count'], size), (stride, 1))
        return np.ascontiguousarray(rows).view(dt).reshape(a['count'], n)


def _node_mesh(r, mesh):
    """All of a node's primitives as one point set (so the rounding sees their shared edges)."""
    P, N, UV, TRI, MAT = [], [], [], [], []
    base = 0
    for prim in r.doc['meshes'][mesh]['primitives']:
        at = prim['attributes']
        p = r.acc(at['POSITION']).astype(np.float64)
        n = r.acc(at['NORMAL']).astype(np.float64) if 'NORMAL' in at else np.zeros_like(p)
        uv = r.acc(at['TEXCOORD_0']).astype(np.float64) if 'TEXCOORD_0' in at else np.zeros((len(p), 2))
        idx = r.acc(prim['indices']).reshape(-1) if 'indices' in prim else np.arange(len(p))
        if prim.get('mode', 4) == 5:
            tris = [(idx[i], idx[i + 1], idx[i + 2]) if i % 2 == 0 else (idx[i + 1], idx[i], idx[i + 2]) for i in range(len(idx) - 2)]
            tris = [t for t in tris if len(set(t)) == 3]
        else:
            tris = idx.reshape(-1, 3).tolist()
        P.append(p)
        N.append(n)
        UV.append(uv)
        TRI += [[a + base, b + base, c + base] for a, b, c in tris]
        MAT += [prim.get('material', 0)] * len(tris)
        base += len(p)
    return np.concatenate(P), np.concatenate(N), np.concatenate(UV), np.array(TRI, np.int64), np.array(MAT)


def write(bundle_path, out_path, hidden=(), generator='Companions of Terra', levels=1, preview=None):
    r = _Reader(bundle_path)
    mat_names = [m['name'] for m in r.doc['materials']]
    buf = bytearray()
    views, accs, meshes, nodes, used = [], [], [], [], []

    def add(arr, comp, typ, minmax=False):
        arr = np.ascontiguousarray(arr)
        while len(buf) % 4:
            buf.append(0)
        views.append({'buffer': 0, 'byteOffset': len(buf), 'byteLength': arr.nbytes})
        buf.extend(arr.tobytes())
        a = {'bufferView': len(views) - 1, 'componentType': comp, 'count': len(arr), 'type': typ}
        if minmax:
            a['min'], a['max'] = arr.min(0).tolist(), arr.max(0).tolist()
        accs.append(a)
        return len(accs) - 1

    def material(m):
        if m not in used:
            used.append(m)
        return used.index(m)

    rounded = {}
    for node in r.doc['nodes']:
        if 'mesh' not in node or 'skin' in node:
            continue
        name = node['name']
        if name in hidden:
            z = np.zeros((3, 3), np.float32)
            attrs = {'POSITION': add(z, 5126, 'VEC3', True), 'NORMAL': add(z + [0, 1, 0], 5126, 'VEC3'),
                     'TEXCOORD_0': add(np.full((3, 2), 0.5, np.float32), 5126, 'VEC2')}
            first = r.doc['meshes'][node['mesh']]['primitives'][0].get('material', 0)
            meshes.append({'name': 'hidden', 'primitives': [{'attributes': attrs, 'material': material(first), 'mode': 4}]})
        else:
            P, N, UV, TRI, MAT = _node_mesh(r, node['mesh'])
            if len(TRI) == 0:
                continue
            JT = np.zeros((len(P), 4), np.uint16)
            WT = np.zeros((len(P), 4), np.float32)
            P, N, UV, JT, WT, TRI, MAT = smooth_mesh.subdivide(P, N, UV, JT, WT, TRI, MAT, levels=levels)
            attrs = {'POSITION': add(P.astype(np.float32), 5126, 'VEC3', True), 'NORMAL': add(N.astype(np.float32), 5126, 'VEC3'),
                     'TEXCOORD_0': add(UV.astype(np.float32), 5126, 'VEC2')}
            prims = [{'attributes': attrs, 'indices': add(TRI[MAT == m].reshape(-1).astype(np.uint32), 5125, 'SCALAR'),
                      'material': material(int(m)), 'mode': 4} for m in sorted(set(MAT.tolist()))]
            meshes.append({'name': name, 'primitives': prims})
        nodes.append({'name': name, 'mesh': len(meshes) - 1})
        rounded[name] = len(meshes) - 1

    doc = {
        'asset': {'version': '2.0', 'generator': generator},
        'scene': 0,
        'scenes': [{'name': os.path.basename(bundle_path), 'nodes': list(range(len(nodes)))}],
        'nodes': nodes,
        'meshes': meshes,
        'materials': [{'name': mat_names[m], 'pbrMetallicRoughness': {'metallicFactor': 0, 'roughnessFactor': 1}} for m in used],
        'accessors': accs,
        'bufferViews': views,
        'buffers': [{'uri': os.path.basename(out_path) + '.bin', 'byteLength': len(buf)}],
    }
    json.dump(doc, open(out_path, 'w'), indent=1)
    open(out_path + '.bin', 'wb').write(buf)

    if preview:
        # the game's bundle with these meshes in place, its textures swapped, for Blender
        path, images = preview
        prev = json.loads(json.dumps(r.doc))
        prev['buffers'] = [{'uri': os.path.abspath(os.path.join(os.path.dirname(bundle_path), r.doc['buffers'][0]['uri'])).replace('\\', '/'),
                            'byteLength': r.doc['buffers'][0]['byteLength']},
                           {'uri': os.path.abspath(out_path + '.bin').replace('\\', '/'), 'byteLength': len(buf)}]
        shift_a, shift_v, shift_m = len(prev['accessors']), len(prev['bufferViews']), len(prev['meshes'])
        prev['bufferViews'] += [dict(v, buffer=1) for v in views]
        prev['accessors'] += [dict(a, bufferView=a['bufferView'] + shift_v) for a in accs]
        for mesh in meshes:
            prims = []
            for p in mesh['primitives']:
                q = {'attributes': {k: v + shift_a for k, v in p['attributes'].items()}, 'material': mat_names.index(doc['materials'][p['material']]['name']), 'mode': 4}
                if 'indices' in p:
                    q['indices'] = p['indices'] + shift_a
                prims.append(q)
            prev['meshes'].append({'name': mesh['name'], 'primitives': prims})
        for node in prev['nodes']:
            if node.get('name') in rounded:
                node['mesh'] = shift_m + rounded[node['name']]
            if node.get('name') in hidden:
                node.pop('mesh', None)
        for image in prev.get('images', []):
            suffix = image['uri'][-5]
            if suffix in images:
                image['uri'] = os.path.abspath(images[suffix]).replace('\\', '/')
        json.dump(prev, open(path, 'w'))
    return len(nodes)
