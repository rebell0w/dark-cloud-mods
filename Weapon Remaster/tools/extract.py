"""extract.py : every weapon the game has -> work/orig/<id>.json (points, normals, uvs, triangles, materials per mesh, in mesh space) + work/copies.json.
Reads the disc's own data (port/run/data), never a mod's."""
import json, struct, sys, glob, os, collections
from pathlib import Path
import numpy as np
import paths
D = Path(paths.DATA)
W = Path(paths.ROOT) / 'work'; O = W / 'orig'; O.mkdir(parents=True, exist_ok=True)
CT = {5120: 'i1', 5121: 'u1', 5122: '<i2', 5123: '<u2', 5125: '<u4', 5126: '<f4'}
N = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}
def acc(g, b, i):
    a = g['accessors'][i]; v = g['bufferViews'][a['bufferView']]; t = np.dtype(CT[a['componentType']]); n = N[a['type']]
    at = v.get('byteOffset', 0) + a.get('byteOffset', 0); st = v.get('byteStride', t.itemsize * n)
    return np.array([np.frombuffer(b, t, n, at + k * st) for k in range(a['count'])]).reshape(a['count'], n)
def read(p):
    g = json.load(open(p, encoding='utf8')); b = (p.parent / g['buffers'][0]['uri']).read_bytes(); s = json.load(open(str(p)[:-5] + '.game.json', encoding='utf8'))
    out = []
    for ni, n in enumerate(g['nodes']):
        if 'mesh' not in n: continue
        m = g['meshes'][n['mesh']]; prims = []
        for q in m['primitives']:
            A = q['attributes']
            if 'TEXCOORD_0' not in A: continue
            idx = acc(g, b, q['indices']).ravel().tolist() if 'indices' in q else list(range(g['accessors'][A['POSITION']]['count']))
            prims.append({'p': acc(g, b, A['POSITION']).tolist(), 'n': acc(g, b, A['NORMAL']).tolist(), 'uv': acc(g, b, A['TEXCOORD_0']).tolist(), 'i': idx, 'mode': q.get('mode', 4),
                          'mat': g['materials'][q['material']]['name'] if 'material' in q else None})
        out.append({'node': n.get('name'), 'mesh': m.get('name'), 'skin': 'skin' in n, 'prims': prims, 'm': n.get('matrix'), 't': n.get('translation'), 'r': n.get('rotation'), 's': n.get('scale')})
    nodes = [{k: n.get(k) for k in ('name', 'children', 'translation', 'rotation', 'scale', 'matrix', 'mesh')} for n in g['nodes']]
    return {'file': str(p.relative_to(D)).replace('\\', '/'), 'meshes': out, 'nodes': nodes, 'images': [i.get('png') for i in s.get('images', [])], 'kind': s['kind']}
if __name__ == '__main__':
    copies = collections.defaultdict(list)
    for d in ('c01w', 'c04w', 'c06w', 'c05w', 'c10w', 'c18w'):
        for p in D.rglob(d + '*.gltf'): copies[p.stem].append(str(p.relative_to(D)).replace('\\', '/'))
        for p in D.rglob(d + 'tes.gltf'): pass
    json.dump(copies, open(W / 'copies.json', 'w'), indent=1)
    for p in sorted((D / 'commenu/weapon').glob('c*w*.gltf')) + [D / 'gedit/s78/chara/c01w42.gltf']:
        r = read(p); json.dump(r, open(O / (p.stem + '.json'), 'w'))
    print(len(copies), len(list(O.glob('*.json'))))
    r = json.load(open(O / 'c06w00.json')); print([(m['node'], m['mesh'], sum(len(q['p']) for q in m['prims'])) for m in r['meshes']], [(n['name'], n['translation']) for n in r['nodes']])
    r = json.load(open(O / 'c04w00.json')); print([(m['node'], m['mesh'], sum(len(q['p']) for q in m['prims'])) for m in r['meshes']], [(n['name'], n['translation']) for n in r['nodes']], r['images'])
    r = json.load(open(O / 'c18w10.json')); print([(m['node'], m['mesh'], sum(len(q['p']) for q in m['prims'])) for m in r['meshes']], [(n['name'], n['translation'],n['matrix']) for n in r['nodes']], r['images'])
