"""Lifts the deck boards of the two ships at Queens' submarine dock out of the sea.

The game models the decks 13 under the sea's surface, so the water (80% solid, drawn last) paints over them and the
ships look hollow. Each corner of the boards goes up along its own inner wall to just above the water.

py make_ship_decks.py DATA     DATA: the game's own data folder (Chronicle/port/run/data); writes this mod's data/
"""
import json
import os
import sys

import numpy as np

NAME = 'gedit/s09/scene.scn.offset_8240'
DECK = 3.0  # the sea is at 0, the lowest crate's lid at 6
TUCK = 1.5  # this much further up the wall's line, so the boards end inside the hull's thickness
# corners of the boards (both ships are the same mesh) and the top of the wall over each
CORNERS = [((-1161, -7, 56), (-1159, 58, 46)), ((-1086, -7, 56), (-1086, 58, 46)),
           ((-1171, -12, 96), (-1184, 49, 86)), ((-1076, -12, 96), (-1062, 49, 86)),
           ((-1187, -13, 183), (-1205, 39, 178)), ((-1059, -13, 183), (-1041, 39, 178)),
           ((-1186, -13, 345), (-1204, 39, 350)), ((-1060, -13, 346), (-1042, 39, 350)),
           ((-1175, -13, 432), (-1186, 27, 440)), ((-1070, -13, 432), (-1059, 27, 440)),
           ((-1143, 0, 520), (-1148, 15, 523)), ((-1102, 0, 520), (-1098, 15, 523))]

src = os.path.join(sys.argv[1], NAME + '.gltf')
game = json.load(open(src, encoding='utf-8'))
raw = open(src + '.bin', 'rb').read()


def read(index):
    a = game['accessors'][index]
    v = game['bufferViews'][a['bufferView']]
    kind = np.dtype({5126: '<f4', 5125: '<u4', 5123: '<u2', 5121: 'u1'}[a['componentType']])
    n = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[a['type']]
    at = v.get('byteOffset', 0) + a.get('byteOffset', 0)
    return np.ndarray((a['count'], n), kind, raw, at, (v.get('byteStride', n * kind.itemsize), kind.itemsize)).copy()


out = {'asset': {'version': '2.0'}, 'scene': 0, 'scenes': [{'nodes': [0, 1]}], 'nodes': [], 'meshes': [],
       'accessors': [], 'bufferViews': [], 'buffers': [],
       'materials': [{'name': m['name'], 'doubleSided': True} for m in game['materials']]}
blob = bytearray()


def write(index, values):
    a = game['accessors'][index]
    out['bufferViews'].append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': values.nbytes})
    new = {'bufferView': len(out['bufferViews']) - 1, 'componentType': a['componentType'], 'count': a['count'],
           'type': a['type']}
    if a['type'] == 'VEC3':
        new |= {'min': values.min(0).tolist(), 'max': values.max(0).tolist()}
    out['accessors'].append(new)
    blob.extend(values.tobytes() + b'\0' * (-values.nbytes % 4))
    return len(out['accessors']) - 1


for ship in ('obj49', 'obj50'):
    node = next(n for n in game['nodes'] if n['name'] == ship)
    moved = set()
    prims = []
    for p in game['meshes'][node['mesh']]['primitives']:
        attributes = {k: read(i) for k, i in p['attributes'].items()}
        for v, n in zip(attributes['POSITION'], attributes['NORMAL']):
            for c, (low, top) in enumerate(CORNERS):
                if n[1] > 0.8 and np.abs(v - low).max() < 1.0:
                    wall = np.subtract(top, v)
                    v += wall * (DECK - v[1]) / wall[1] + np.array([wall[0], 0, wall[2]]) * TUCK / wall[1]
                    moved.add(c)
                    break
        new = {k: v for k, v in p.items() if k in ('mode', 'material')}
        new['attributes'] = {k: write(p['attributes'][k], v) for k, v in attributes.items()}
        if 'indices' in p:
            new['indices'] = write(p['indices'], read(p['indices']))
        prims.append(new)
    assert len(moved) == len(CORNERS), f'{ship}: corners not found: {set(range(len(CORNERS))) - moved}'
    out['nodes'].append({'name': ship, 'mesh': len(out['meshes']), 'matrix': node['matrix']})
    out['meshes'].append({'name': ship, 'primitives': prims})

path = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'data', NAME + '.mod.gltf')
os.makedirs(os.path.dirname(path), exist_ok=True)
out['buffers'].append({'uri': os.path.basename(path) + '.bin', 'byteLength': len(blob)})
open(path + '.bin', 'wb').write(blob)
json.dump(out, open(path, 'w', encoding='utf-8'), separators=(',', ':'))
print('wrote', os.path.normpath(path), len(blob), 'bytes')
