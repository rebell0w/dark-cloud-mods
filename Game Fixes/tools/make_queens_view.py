"""Puts Queens' own town where the harbour (gedit/s09, map 19) had a plain stand-in of it.

The harbour's scene carries a cheap copy of the town up the hill: big flat walls in a blank plaster picture. Both maps
are made in the same coordinates (the harbour lies west of Queens' gate wall, x -513), so Queens' own models fit in
place as they are:
- every triangle of the harbour's own objects lying wholly east of CUT_X goes (a .mod.gltf replacement of each object it touches);
- Queens' fixed models (the GROUND and WATER lines of gedit/e03/mapinfo.cfg) are added east of CUT_X, each at its
  place (scene.scn.add.json + meshes in the same .mod.gltf);
- the ground of its three Georama fields (the EDITAREA models), at their places;
- each of Queens' twelve Georama houses is added as qhNN (with its element pieces as qhNNe<slot>), parked far under
  the sea: the code (patches/harbour_queens.patch) stands the ones the save has built at their plots and shows the
  pieces their elements have turned on. (Added objects can only hang under the scene's own, so the pieces are moved
  with their house by the code.)
Their pictures are Queens' own; the code loads them on this map.

Reads the ship decks' replacements (make_ship_decks.py) from OUT and keeps them: run that one first.

py make_queens_view.py DATA [OUT]   DATA: the game's own data (Chronicle/port/run/data); OUT: default this mod's data/
"""
import json
import math
import os
import re
import struct
import sys

import numpy as np

CUT_X = -600.0  # the seam: a line of both grids (the harbour's plaza ends here, Queens' bank begins); its gate wall is at -513
KEEP = {'obj58', 'obj59'}  # the torch holders on the gate wall: the harbour's flames (func_fire*) burn on them
DROP = {'kabe__s'}  # the black sheet behind Queens' east gate
COPY = 'obj57'  # a plain harbour object the added ones take their drawing settings from
MOAT_Y, MOAT_Z = 31.0, (-1100, 1300)       # Queens' WATER_SURFACE height; the wall's whole length
MOAT_X = [(-610, -500), (-500, -400)]      # from under the harbour's plaza edge (-600) to under the wall
ABOVE_SEA = 3.0  # the harbour's sea is at 0
PARKED = -100000.0  # where an unbuilt house waits
SCENE = 'gedit/s09/scene.scn.offset_8240'
HOUSES = 12
PALMS = 24  # shortcut: how many palms the save can hold is not known (fixed_parts has 64 places); raise if needed
ROADS = 30  # ROAD_PARTS' PARTS_INFO: at most 30 placed

DATA = sys.argv[1]
OUT = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'data')


# ---- glTF in ------------------------------------------------------------------------------------------------------

class Gltf:
    def __init__(self, path):
        self.g = json.load(open(path, encoding='utf-8'))
        self.raw = open(os.path.join(os.path.dirname(path), self.g['buffers'][0]['uri']), 'rb').read()
        self.parent = {c: i for i, n in enumerate(self.g['nodes']) for c in n.get('children', [])}

    def read(self, index):
        a = self.g['accessors'][index]
        v = self.g['bufferViews'][a['bufferView']]
        kind = np.dtype({5126: '<f4', 5125: '<u4', 5123: '<u2', 5121: 'u1'}[a['componentType']])
        n = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[a['type']]
        at = v.get('byteOffset', 0) + a.get('byteOffset', 0)
        out = np.ndarray((a['count'], n), kind, self.raw, at, (v.get('byteStride', n * kind.itemsize), kind.itemsize)).copy()
        if a.get('normalized') and kind != np.float32:
            out = out.astype(np.float32) / np.iinfo(kind).max
        return out

    @staticmethod
    def local(n):
        if 'matrix' in n:
            return np.array(n['matrix'], float).reshape(4, 4).T
        m = np.eye(4)
        if 'scale' in n:
            m = np.diag(list(n['scale']) + [1]) @ m
        if 'rotation' in n:
            x, y, z, w = n['rotation']
            r = np.eye(4)
            r[:3, :3] = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
            m = r @ m
        if 'translation' in n:
            t = np.eye(4)
            t[:3, 3] = n['translation']
            m = t @ m
        return m

    def world(self, i):
        m = self.local(self.g['nodes'][i])
        while i in self.parent:
            i = self.parent[i]
            m = self.local(self.g['nodes'][i]) @ m
        return m

    def path(self, i):  # "/root/.../name", as the game's parts name their pieces
        names = []
        while True:
            names.append(self.g['nodes'][i].get('name', ''))
            if i not in self.parent:
                return '/' + '/'.join(reversed(names))
            i = self.parent[i]

    def material(self, p):
        return self.g['materials'][p['material']]['name'] if 'material' in p else ''

    def primitives(self, i):  # (material, attributes, triangles) in the node's own space
        n = self.g['nodes'][i]
        for p in self.g['meshes'][n['mesh']]['primitives'] if 'mesh' in n else []:
            att = {k: self.read(a) for k, a in p['attributes'].items() if k in ('POSITION', 'NORMAL', 'TEXCOORD_0', 'COLOR_0')}
            count = len(att['POSITION'])
            order = self.read(p['indices']).ravel() if 'indices' in p else np.arange(count)
            mode = p.get('mode', 4)
            if mode == 5:
                tris = [(order[k], order[k + 1], order[k + 2]) if k % 2 == 0 else (order[k + 1], order[k], order[k + 2])
                        for k in range(len(order) - 2)]
                tris = np.array(tris, np.uint32).reshape(-1, 3)
            elif mode == 4:
                tris = order.reshape(-1, 3).astype(np.uint32)
            else:
                continue
            yield self.material(p), att, tris


# ---- glTF out -----------------------------------------------------------------------------------------------------

class Out:
    def __init__(self):
        self.g = {'asset': {'version': '2.0'}, 'scene': 0, 'scenes': [{'nodes': []}], 'nodes': [], 'meshes': [],
                  'accessors': [], 'bufferViews': [], 'buffers': [], 'materials': []}
        self.blob = bytearray()

    def take(self, path, keep):  # the nodes of an earlier .mod.gltf named in keep, as they are
        if not os.path.exists(path):
            return set()
        old = Gltf(path)
        kept = set()
        for i, n in enumerate(old.g['nodes']):
            if n.get('name') in keep and 'mesh' in n:
                parts = [(m, a, t) for m, a, t in old.primitives(i)]
                self.node(n['name'], parts, n.get('matrix'))
                kept.add(n['name'])
        return kept

    def accessor(self, values, component):
        values = np.ascontiguousarray(values)
        self.g['bufferViews'].append({'buffer': 0, 'byteOffset': len(self.blob), 'byteLength': values.nbytes})
        kind = {1: 'SCALAR', 2: 'VEC2', 3: 'VEC3', 4: 'VEC4'}[values.shape[1] if values.ndim > 1 else 1]
        a = {'bufferView': len(self.g['bufferViews']) - 1, 'componentType': component, 'count': len(values), 'type': kind}
        if kind == 'VEC3':
            a |= {'min': values.min(0).tolist(), 'max': values.max(0).tolist()}
        self.g['accessors'].append(a)
        self.blob.extend(values.tobytes() + b'\0' * (-values.nbytes % 4))
        return len(self.g['accessors']) - 1

    def materialindex(self, name):
        names = [m['name'] for m in self.g['materials']]
        if name not in names:
            self.g['materials'].append({'name': name, 'doubleSided': True})
            names.append(name)
        return names.index(name)

    def node(self, name, parts, matrix=None):
        prims = []
        for material, att, tris in parts:
            if len(tris) == 0:
                continue
            used = np.unique(tris)  # only the corners these triangles use
            remap = np.full(len(att['POSITION']), 0, np.uint32)
            remap[used] = np.arange(len(used), dtype=np.uint32)
            p = {'mode': 4, 'material': self.materialindex(material), 'attributes': {}}
            for k, v in att.items():
                p['attributes'][k] = self.accessor(v[used].astype(np.float32), 5126)
            p['indices'] = self.accessor(remap[tris].reshape(-1).astype(np.uint32), 5125)
            prims.append(p)
        if not prims:  # nothing left: one empty corner, so the object draws nothing rather than its old self
            material, att, _ = parts[0]
            p = {'mode': 4, 'material': self.materialindex(material), 'attributes': {}}
            for k, v in att.items():
                p['attributes'][k] = self.accessor(np.repeat(v[:1].astype(np.float32), 3, 0), 5126)
            p['indices'] = self.accessor(np.array([0, 1, 2], np.uint32), 5125)
            prims.append(p)
        self.g['meshes'].append({'name': name, 'primitives': prims})
        node = {'name': name, 'mesh': len(self.g['meshes']) - 1}
        if matrix is not None:
            node['matrix'] = matrix
        self.g['nodes'].append(node)
        self.g['scenes'][0]['nodes'].append(len(self.g['nodes']) - 1)

    def write(self, path):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        for f in (path, path + '.bin'):  # never write into a hard-linked copy of another file
            if os.path.exists(f):
                os.remove(f)
        self.g['buffers'] = [{'uri': os.path.basename(path) + '.bin', 'byteLength': len(self.blob)}]
        open(path + '.bin', 'wb').write(self.blob)
        json.dump(self.g, open(path, 'w', encoding='utf-8'), separators=(',', ':'))


# ---- moving triangles ---------------------------------------------------------------------------------------------

def moved(att, m):  # positions and normals through a 4x4
    out = dict(att)
    p = att['POSITION'].astype(np.float64)
    out['POSITION'] = (np.c_[p, np.ones(len(p))] @ m.T)[:, :3]
    if 'NORMAL' in att:
        n = att['NORMAL'].astype(np.float64) @ m[:3, :3].T
        out['NORMAL'] = n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
    return out


def placed(pos, turn_degrees):  # a part's place, as the game stands a GROUND line (Open World's Stand)
    a = math.radians(turn_degrees)
    c, s = math.cos(a), math.sin(a)
    m = np.eye(4)
    m[0, 0], m[0, 2], m[2, 0], m[2, 2] = c, s, -s, c
    m[:3, 3] = pos
    return m


def above_sea(att):
    """Queens' ground at height 0 (the ditch under its west wall, the edge of its west field) is where the harbour's
    sea sheet (see1__a01z_1, y 0 to x -100, drawn last) lies, and the sea painted over it: lifted just clear of it."""
    out = dict(att)
    out['POSITION'] = att['POSITION'].copy()
    out['POSITION'][:, 1] = np.maximum(out['POSITION'][:, 1], ABOVE_SEA)
    return out


def centres(att, tris):
    return att['POSITION'][tris].mean(1)


# ---- Queens' map --------------------------------------------------------------------------------------------------

def packs(scene):  # each model of a scene file: where its record starts, and its levels of detail, finest first
    d = open(scene, 'rb').read()
    out = {}
    for i in range(min(struct.unpack_from('<I', d, 4)[0], 4096)):
        name = d[16 + 48 * i:32 + 48 * i].split(b'\0')[0].decode('latin1')
        at = struct.unpack_from('<I', d, 16 + 48 * i + 16)[0]
        out[name] = (at, [at + struct.unpack_from('<I', d, at + 72 + 4 * lod)[0] for lod in range(4) if d[at + 8 + 16 * lod] != 0])
    return out


def fixed_lines(mapinfo):  # GROUND and WATER: kind, name, place, turn about y in degrees
    lines = [l.split('//')[0] for l in open(mapinfo, 'rb').read().decode('latin1').splitlines()]
    out = []
    for k, line in enumerate(lines):
        m = re.match(r'\s*(GROUND|WATER)\s+"([^"]*)"', line)
        if not m:
            continue
        numbers = []  # after its eight models' names: place x y z, then turn x y z
        for more in lines[k + 1:k + 14]:
            if '"' not in more:
                numbers += [float(x) for x in re.findall(r'-?\d+(?:\.\d+)?', more)]
            if len(numbers) >= 6:
                break
        out.append((m.group(1), m.group(2), numbers[:3], numbers[4]))
    return out


def edit_areas(mapinfo):  # the Georama fields' ground models and their grids' corners
    lines = [l.split('//')[0] for l in open(mapinfo, 'rb').read().decode('latin1').splitlines()]
    out = []
    for k, line in enumerate(lines):
        m = re.match(r'\s*EDITAREA\s+\d+\s*,\s*"([^"]+)"', line)
        if m:
            out.append((m.group(1), [float(x) for x in re.findall(r'-?\d+(?:\.\d+)?', lines[k + 2])[:3]]))
    return out


def house_elements(scene, at):  # (slot, names) of a Georama part's elements
    d = open(scene, 'rb').read()
    u = lambda a: struct.unpack_from('<I', d, a)[0]
    head = at + u(at + 4)
    return [(e, d[head + u(head + 0x58 + 4 * e):].split(b'\0')[0].decode('latin1').split())
            for e in range(6) if u(head + 0x58 + 4 * e)]


def in_element(path, names):
    for name in names:
        name = name.lstrip('*-')
        at = path.find('/' + name)
        while at >= 0:
            end = at + 1 + len(name)
            if end == len(path) or path[end] == '/' or path.startswith('__', end):
                return True
            at = path.find('/' + name, at + 1)
    return False


def main():
    e03 = os.path.join(DATA, 'gedit/e03')
    queens = packs(os.path.join(e03, 'scene.scn'))
    out = Out()
    target = os.path.join(OUT, SCENE + '.mod.gltf')
    kept = out.take(target, {'obj49', 'obj50'})  # the ship decks
    print('kept from the ship decks:', sorted(kept))

    # The harbour's objects, cut at the gate wall.
    harbour = Gltf(os.path.join(DATA, SCENE + '.gltf'))
    cut = 0
    for i, n in enumerate(harbour.g['nodes']):
        name = n.get('name', '')
        if 'mesh' not in n or name in kept or name in KEEP:
            continue
        w = harbour.world(i)
        parts, gone = [], 0
        for material, att, tris in harbour.primitives(i):
            east = moved(att, w)['POSITION'][tris][:, :, 0].min(1) > CUT_X - 0.5  # whole squares: no jagged holes
            gone += int(east.sum())
            parts.append((material, att, tris[~east]))
        if gone:
            out.node(name, parts, n.get('matrix'))
            cut += gone
            print(f'  {name}: {gone} triangle(s) gone, {sum(len(t) for _, _, t in parts)} kept')
    print('harbour: triangles gone', cut)

    # Queens' fixed models.
    added = []
    for k, (kind, name, pos, turn) in enumerate(fixed_lines(os.path.join(e03, 'mapinfo.cfg'))):
        if name not in queens or not queens[name][1]:
            print('  no model for', kind, name)
            continue
        model = Gltf(os.path.join(e03, f'scene.scn.offset_{queens[name][1][0]}.gltf'))
        where = placed(pos, turn)
        parts = []
        for i, n in enumerate(model.g['nodes']):
            if n.get('name') in DROP:
                continue
            for material, att, tris in model.primitives(i):
                att = above_sea(moved(att, where @ model.world(i)))
                parts.append((material, att, tris[centres(att, tris)[:, 0] > CUT_X]))
        count = sum(len(t) for _, _, t in parts)
        if count:
            mesh = f'qv{k:02d}_{name}'
            out.node(mesh, parts)
            added.append({'scene': 8240, 'copy': COPY, 'name': mesh, 'mesh': mesh, 'matrix': np.eye(4).ravel().tolist()})
            print(f'  {kind} {name} at {pos} turn {turn}: {count} triangles')

    # The moat along the foot of the west wall: Queens' ground has none there, its WATER_SURFACE sheet (height 31) is what
    # shows between the buttresses; from the harbour the harbour's own sea-level sheet showed through, flat blue. A water
    # sheet at that height in the canal's picture (e01b20; Water Remaster shades it as the canal), from under the
    # harbour's plaza edge to under the wall, in squares as Queens' ground has them.
    corners, uvs = [], []
    for z in range(MOAT_Z[0], MOAT_Z[1], 100):
        for x0, x1 in MOAT_X:
            u, v = (z % 200) / 200, 0.0  # within 0-1: the game's pictures clamp, they don't repeat
            corners += [(x0, MOAT_Y, z), (x0, MOAT_Y, z + 100), (x1, MOAT_Y, z + 100), (x1, MOAT_Y, z)]
            uvs += [(u, v), (u + 0.5, v), (u + 0.5, v + (x1 - x0) / 200), (u, v + (x1 - x0) / 200)]
    n = len(corners) // 4
    sheet = {'POSITION': np.array(corners, float), 'NORMAL': np.tile([0.0, 1.0, 0.0], (4 * n, 1)),
             'TEXCOORD_0': np.array(uvs, float)}
    out.node('qm', [('e01b20', sheet, np.array([[4 * k, 4 * k + 1, 4 * k + 2] for k in range(n)] +
                                                [[4 * k, 4 * k + 2, 4 * k + 3] for k in range(n)]))])
    added.append({'scene': 8240, 'copy': COPY, 'name': 'qm', 'mesh': 'qm', 'matrix': np.eye(4).ravel().tolist()})
    print(f'  moat water under the west wall: {2 * n} triangles')

    # The ground of its Georama fields: a flat sheet each, from the grid's corner.
    for k, (name, corner) in enumerate(edit_areas(os.path.join(e03, 'mapinfo.cfg'))):
        model = Gltf(os.path.join(e03, 'mds.pak.assets', name.replace('.mds', '.gltf')))
        where = placed(corner, 0.0)
        parts = [(material, above_sea(moved(att, where @ model.world(i))), tris)
                 for i in range(len(model.g['nodes'])) for material, att, tris in model.primitives(i)]
        mesh = f'qf{k}'
        out.node(mesh, parts)
        added.append({'scene': 8240, 'copy': COPY, 'name': mesh, 'mesh': mesh, 'matrix': np.eye(4).ravel().tolist()})
        print(f'  EDITAREA {name} at {corner}: {sum(len(t) for _, _, t in parts)} triangles')

    # Queens' Georama houses: BLD_PARTS 0..11 = e03h01..e03h12.
    parked = np.eye(4)
    parked[3, 1] = PARKED  # the game's matrices keep the move in their last row
    for h in range(HOUSES):
        name = f'e03h{h + 1:02d}'
        start, levels = queens[name]
        model = Gltf(os.path.join(e03, f'scene.scn.offset_{levels[0]}.gltf'))
        elements = house_elements(os.path.join(e03, 'scene.scn'), start)
        base, pieces = [], {slot: [] for slot, _ in elements}
        for i, n in enumerate(model.g['nodes']):
            path = model.path(i)
            slot = next((s for s, names in elements if in_element(path, names)), None)
            for material, att, tris in model.primitives(i):
                (base if slot is None else pieces[slot]).append((material, moved(att, model.world(i)), tris))
        house = f'qh{h + 1:02d}'
        out.node(house, base)
        added.append({'scene': 8240, 'copy': COPY, 'name': house, 'mesh': house, 'matrix': parked.ravel().tolist()})
        for slot, parts in pieces.items():
            if parts:
                piece = f'{house}e{slot}'
                out.node(piece, parts)
                added.append({'scene': 8240, 'copy': COPY, 'name': piece, 'mesh': piece, 'matrix': parked.ravel().tolist()})
        print(f'  {house} = {name}: {sum(len(t) for _, _, t in base)} triangles, elements',
              {s: sum(len(t) for _, _, t in p) for s, p in pieces.items()})

    # Palms (GRD_PARTS 12) and road squares (ROAD_PARTS 13, six pieces), as many as the save can place: the code
    # stands the save's own on their squares, road pieces picked by the squares beside them as Queens does.
    for name, mesh, slots in [('e03t01', 'qt', [f'qt{k:02d}' for k in range(PALMS)])] + \
            [(f'e03r0{p}', f'qr{p}', [f'qr{k:02d}_{p}' for k in range(ROADS)]) for p in range(1, 7)]:
        model = Gltf(os.path.join(e03, f'scene.scn.offset_{queens[name][1][0]}.gltf'))
        parts = [(material, moved(att, model.world(i)), tris)
                 for i in range(len(model.g['nodes'])) for material, att, tris in model.primitives(i)]
        out.node(mesh, parts)
        added += [{'scene': 8240, 'copy': COPY, 'name': slot, 'mesh': mesh, 'matrix': parked.ravel().tolist()}
                  for slot in slots]
        print(f'  {mesh} = {name}: {sum(len(t) for _, _, t in parts)} triangles, {len(slots)} places')

    out.write(target)
    add = os.path.join(OUT, 'gedit/s09/scene.scn.add.json')
    if os.path.exists(add):
        os.remove(add)
    json.dump({'version': 1, 'objects': added}, open(add, 'w', encoding='utf-8'), indent=1)
    print('wrote', os.path.normpath(target), len(out.blob), 'bytes;', len(added), 'objects added')


if __name__ == '__main__':
    main()
