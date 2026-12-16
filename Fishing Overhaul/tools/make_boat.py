"""Fishing Overhaul's rowboat at Queens: a copy of the harbour lamp's pack (gedit/e03/chara/e228lamp) under the name
gedit/fishing/fishboat, its one object (lamp__m) replaced by the rowboat that boat_blender.py models and bakes
in Blender, after the harbour's own ships.
fishing_overhaul.cpp (FishingWorldDraw) draws it on the sea below the Queens pier with Toan standing in it.

Model space: the water line at y 0, the bow toward +z. Toan's feet stand at FLOOR_Y.

usage: py make_boat.py [game data]       (self-check: py make_boat.py --check)
"""
import glob
import json
import os
import shutil
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
MOD = os.path.dirname(HERE)
DATA = next((a for a in sys.argv[1:] if not a.startswith('--')),
            os.path.join(os.path.dirname(os.path.dirname(MOD)), 'Chronicle', 'port', 'run', 'data'))
SRC_DIR, SRC = 'gedit/e03/chara', 'e228lamp'
DIR, NAME = 'gedit/fishing', 'fishboat'
OBJECT, MATERIAL = 'lamp__m', 'e228lamp'
FLOOR_Y = 0.8                          # the boards Toan stands on, from the water line (boat_blender.py FLOOR)
BLENDER = os.environ.get('BLENDER') or max(glob.glob(r'C:\Program Files\Blender Foundation\*\blender.exe'), default='blender')


def fnv(text):
    h = 0xcbf29ce484222325
    for b in text.encode():
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return f'{h:016x}'


def build(out):
    """The model and its picture, made in Blender (boat_blender.py) from the harbour's pictures, HD ones when installed."""
    modded = os.path.join(os.path.dirname(DATA), 'data_modded')
    pictures = os.path.join(modded if os.path.isdir(modded) else DATA, 'textures', 'gedit', 's09')
    subprocess.run([BLENDER, '-b', '--factory-startup', '--python-exit-code', '1', '-P', os.path.join(HERE, 'boat_blender.py'), '--',
                    pictures, out], check=True, stdout=subprocess.DEVNULL)
    d = np.load(os.path.join(out, 'boat.npz'))
    return d['P'], d['N'], d['UV'], d['T']


def check(P, N, UV, T):
    assert 0 < len(P) < 65536 and T.max() < len(P)
    assert np.isfinite(P).all() and np.isfinite(N).all() and 0 <= UV.min() and UV.max() <= 1
    assert np.abs(P[:, 0]).max() < 8 and np.abs(P[:, 2]).max() < 20
    # nothing stands where he does, and nothing hangs below the water (the game draws the sea before the boat)
    feet = P[(np.abs(P[:, 0]) < 1.5) & (np.abs(P[:, 2]) < 2.5), 1]
    assert feet.max(initial=0) < FLOOR_Y + 0.2, feet.max()
    assert P[:, 1].min() > -0.3, P[:, 1].min()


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
    work = tempfile.mkdtemp(prefix='fishboat')
    P, N, UV, T = build(work)
    check(P, N, UV, T)
    if '--check' in sys.argv:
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
    put(os.path.join(work, 'boat.png'), os.path.join(tex, f'{NAME}_0.png'))
    # the copy's sources, as models.json has the lamp's (same bytes)
    index = json.load(open(src('models.json'), encoding='utf-8'))
    added = {k.replace(f'{SRC_DIR}/{SRC}.chr/', f'{DIR}/{NAME}.chr/'): dict(v, bundle=f'{DIR}/{NAME}.gltf')
             for k, v in index.items() if k.startswith(f'{SRC_DIR}/{SRC}.chr/')}
    assert added, 'the lamp is not in models.json'
    put_json(dict(sorted(added.items())), os.path.join(MOD, 'data', 'fishing.models.json'), indent=2)
    print('wrote', NAME, len(P), 'points', len(T), 'triangles;', sorted(added))


if __name__ == '__main__':
    main()
