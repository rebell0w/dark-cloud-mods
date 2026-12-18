"""Green Cloud's models, made from the towns' own pictures:

- the garden (gcbed the empty frame, gcsoil its soil, gcplant1 sprout, gcplant2 young, gcplant3 ripe without its
  buds, gcbud one bud, drawn at green_cloud.cpp's kBudSpots so each can be snipped) and the tools held over a planter
  (gccan watering can, gcsack soil sack, gcflask an additive): modelled and baked in Blender by garden_blender.py from
  Norune's own pictures, each packed like Fishing Overhaul's rowboat: a copy of the harbour lamp's pack
  (gedit/e03/chara/e228lamp) with its one object replaced. All share one picture, so one texture block.
  It prints the points green_cloud.cpp must agree with (kBudSpots, the tools' grips and mouths).
- the merchant (gcsage): a copy of a Queens townsman (gedit/e03/chara/p39a), his blue clothes dyed green.

usage: py make_models.py [game data]       (self-check: py make_models.py --check)   Blender: BLENDER=path
"""
import glob
import json
import os
import shutil
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
MOD = os.path.dirname(HERE)
MODS = os.path.dirname(MOD)
sys.path.insert(0, os.path.join(MODS, 'Georama Plus', 'tools'))
import make_props as props  # noqa: E402

DATA = next((a for a in sys.argv[1:] if not a.startswith('--')),
            os.path.join(os.path.dirname(MODS), 'Chronicle', 'port', 'run', 'data'))
DIR = 'greencloud'
LAMP_DIR, LAMP = 'gedit/e03/chara', 'e228lamp'
OBJECT = 'lamp__m'
MAN_DIR, MAN = 'gedit/e03/chara', 'p39a'
BLENDER = os.environ.get('BLENDER') or max(glob.glob(r'C:\Program Files\Blender Foundation\*\blender.exe'), default='blender')
TOWN = 'e01'  # the garden's pictures: Norune's
# the game lights them darker than Blender's bake shows: lifted a little (the vertex colour, 1 = the picture as baked)
LIGHT = {'gcbed': 1.2, 'gcplant1': 1.1, 'gcplant2': 1.1, 'gcplant3': 1.1, 'gcbud': 1.3, 'gccan': 1.35, 'gcsack': 1.2, 'gcflask': 1.25, 'gcrack': 1.2, 'gctable': 1.2,
         'gcshed': 1.2, 'gcsprinkler': 1.35}
NAMES = ['gcbed', 'gcsoil', 'gcplant1', 'gcplant2', 'gcplant3', 'gcbud', 'gccan', 'gcsack', 'gcflask', 'gcrack', 'gctable', 'gcshed',
         'gcsprinkler']


def pictures():
    """Norune's picture names -> their pngs, the HD ones when they're installed."""
    modded = os.path.join(os.path.dirname(DATA), 'data_modded')
    folder = os.path.join(modded if os.path.isdir(modded) else DATA, 'textures', 'gedit', TOWN)
    out = {}
    for f in os.listdir(folder):
        if f.endswith('.json'):
            for e in json.load(open(os.path.join(folder, f), encoding='utf-8'))['entries']:
                png = os.path.join(folder, e['pictures'][0]['levels'][0])
                if os.path.exists(png):
                    out.setdefault(e['name'], png.replace('\\', '/'))
    return out


def build():
    """The garden's meshes and their shared picture, modelled and baked in Blender (garden_blender.py)."""
    work = tempfile.mkdtemp(prefix='greencloud_')
    json.dump(pictures(), open(os.path.join(work, 'pictures.json'), 'w', encoding='utf-8'))
    subprocess.run([BLENDER, '-b', '--factory-startup', '--python-exit-code', '1', '-P', os.path.join(HERE, 'garden_blender.py'), '--',
                    os.path.join(work, 'pictures.json'), work], check=True, stdout=subprocess.DEVNULL)
    out = {}
    for name in NAMES:
        d = np.load(os.path.join(work, name + '.npz'))
        out[name] = [d['P'], d['N'], d['UV'], np.full((len(d['P']), 4), LIGHT.get(name, 1.0), np.float32), d['T']]
    atlas = Image.open(os.path.join(work, 'garden.png')).convert('RGB')
    info = json.load(open(os.path.join(work, 'garden.json'), encoding='utf-8'))
    shutil.rmtree(work, ignore_errors=True)
    return out, atlas, info


def fnv(text):
    h = 0xcbf29ce484222325
    for b in text.encode():
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return f'{h:016x}'


def put_json(obj, dest):
    props.put(dest, json.dumps(obj, indent=1).encode())


def copy_pack(src_dir, src, name, pictures):
    """A copy of a model pack under DIR/name whose textures are `pictures` (the source picture's file -> an Image)."""
    here, data, tex = lambda *p: os.path.join(DATA, *p), os.path.join(MOD, 'data', DIR), os.path.join(MOD, 'data', 'textures', DIR)  # noqa: E731
    for ext in ('.chr', '.game.json', '.gltf.bin'):
        props.put(os.path.join(data, name + ext), open(here(src_dir, src + ext), 'rb').read())
    doc = json.load(open(here(src_dir, src + '.gltf'), encoding='utf-8'))
    doc['buffers'][0]['uri'] = name + '.gltf.bin'
    os.makedirs(tex, exist_ok=True)
    names = {}
    for i, (old, image) in enumerate(pictures.items()):
        names[old] = f'{name}_{i}.png'
        image.save(os.path.join(tex, names[old] + '.new'), 'PNG')
        os.replace(os.path.join(tex, names[old] + '.new'), os.path.join(tex, names[old]))
    for image in doc.get('images', []):
        image['uri'] = f'../textures/{DIR}/{names[os.path.basename(image["uri"])]}'
    put_json(doc, os.path.join(data, name + '.gltf'))
    folder = here('textures', src_dir)
    found = [f for f in os.listdir(folder) if f.startswith(src + '-') and f.endswith('.json')]
    assert len(found) == 1, found
    img = found[0][len(src) + 1:-len('_img-0123456789abcdef.json')]
    assert found[0] == f'{src}-{img}_img-{fnv(f"{src_dir}/{src}.chr/{img}.img")}.json', found
    doc = json.load(open(os.path.join(folder, found[0]), encoding='utf-8'))
    for entry in doc['entries']:
        for picture in entry['pictures']:
            picture['levels'] = [names[level] for level in picture['levels'][:1]]
    put_json(doc, os.path.join(tex, f'{name}-{img}_img-{fnv(f"{DIR}/{name}.chr/{img}.img")}.json'))
    index = json.load(open(here('models.json'), encoding='utf-8'))
    added = {k.replace(f'{src_dir}/{src}.chr/', f'{DIR}/{name}.chr/'): dict(v, bundle=f'{DIR}/{name}.gltf')
             for k, v in index.items() if k.startswith(f'{src_dir}/{src}.chr/')}
    assert added, src
    return added


def dye(path):
    """His blue cloth made green; skin, hair and linen keep their colours."""
    im = Image.open(path).convert('RGBA')
    a = np.asarray(im.convert('RGB').convert('HSV')).astype(int)
    blue = (a[..., 0] > 115) & (a[..., 0] < 190) & (a[..., 1] > 35)
    a[..., 0] = np.where(blue, 78, a[..., 0])
    a[..., 1] = np.where(blue, np.minimum(255, a[..., 1] * 5 // 4), a[..., 1])
    a[..., 2] = np.where(blue, a[..., 2] * 7 // 10, a[..., 2])
    out = Image.fromarray(a.astype(np.uint8), 'HSV').convert('RGBA')
    out.putalpha(im.getchannel('A'))
    return out


def check(meshes):
    for name, (P, N, UV, C, T) in meshes.items():
        assert 0 < len(P) < 65536 and T.max() < len(P), name
        assert np.isfinite(P).all() and np.isfinite(N).all() and 0 <= UV.min() and UV.max() <= 1, name
        low = -2.0 if name in ('gccan', 'gcsack', 'gcflask', 'gcbud') else -0.01  # (tools and the bud are round their middle)
        assert P[:, 1].min() >= low and np.abs(P[:, [0, 2]]).max() < 9, (name, P.min(0), P.max(0))  # one bed's room
    heights = [meshes[n][0][:, 1].max() for n in ('gcplant1', 'gcplant2', 'gcplant3')]
    assert heights == sorted(heights), heights


def main():
    meshes, atlas, info = build()
    check(meshes)
    for name, (P, _, _, _, T) in meshes.items():
        print(name, len(P), 'points', len(T), 'triangles, size', (P.max(0) - P.min(0)).round(1).tolist())
    print('for green_cloud.cpp:', json.dumps(info))
    if '--check' in sys.argv:
        return
    index = {}
    for name, (P, N, UV, C, T) in meshes.items():
        lamp = os.path.basename(json.load(open(os.path.join(DATA, LAMP_DIR, LAMP + '.gltf')))['images'][0]['uri'])
        index |= copy_pack(LAMP_DIR, LAMP, name, {lamp: atlas.convert('RGBA')})
        m = props.Mesh()
        m.parts[LAMP] = {'P': P, 'N': N, 'UV': UV, 'C': C, 'T': T}
        props.write_mesh(m, OBJECT, os.path.join(MOD, 'data', DIR, name + '.mod.gltf'))
    # his clothes, from the HD pictures when they're installed
    modded = os.path.join(os.path.dirname(DATA), 'data_modded', 'textures', MAN_DIR)
    folder = modded if os.path.isdir(modded) else os.path.join(DATA, 'textures', MAN_DIR)
    old = sorted(f for f in os.listdir(os.path.join(DATA, 'textures', MAN_DIR)) if f.startswith(MAN + '_') and f.endswith('.png'))
    index |= copy_pack(MAN_DIR, MAN, 'gcsage', {f: dye(os.path.join(folder, f)) for f in old})
    put_json(dict(sorted(index.items())), os.path.join(MOD, 'data', 'greencloud.models.json'))
    print('wrote', len(index), 'sources')


if __name__ == '__main__':
    main()
