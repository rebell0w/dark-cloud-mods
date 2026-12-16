"""Makes a farmyard bird end to end: frame (bird_rig.py), sculpt (bird_shapes.py), bake (the Companions' pet_bake.py
in Blender), game model (bird_write.py), and with --install puts it in the mod's data as its own copy of the cat
(<name>.chr, bundle, sidecar, textures, farmyard.models.json), as the Companions' install_dog.py does for the dog.

usage: python make_bird.py <rooster|hen> <name> <work dir> [--variant white] [--install] [--preview]
       e.g. python make_bird.py rooster c04rst %TEMP%/birds --install
The farmyard's birds: rooster c04rst, hen c04hen, hen --variant white c04hnw.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
MOD = os.path.dirname(HERE)
DATA = os.environ.get('DC_DATA') or os.path.join(os.path.dirname(os.path.dirname(MOD)), 'Chronicle', 'port', 'run', 'data')
COT_TOOLS = os.path.join(os.path.dirname(MOD), 'Companions of Terra', 'tools')
BLENDER = r'C:\Program Files\Blender Foundation\Blender 5.3\blender.exe'
CHARA = 'gedit/e01/chara'


def run(*cmd):
    print('>', ' '.join(os.path.basename(str(c)) for c in cmd[:3]), '...')
    subprocess.run([str(c) for c in cmd], check=True)


def fnv(text):
    h = 0xcbf29ce484222325
    for b in text.encode():
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return f'{h:016x}'


def put(source, dest):
    """A new file at dest, never written in place (the deployed data folders hard-link the mod's files)."""
    tmp = dest + '.new'
    shutil.copyfile(source, tmp)
    os.replace(tmp, dest)


def put_json(obj, dest, **kw):
    tmp = dest + '.new'
    with open(tmp, 'w', encoding='utf-8') as f:
        json.dump(obj, f, **kw)
    os.replace(tmp, dest)


def install(built, name):
    out = os.path.join(MOD, 'data')
    os.makedirs(os.path.join(out, CHARA), exist_ok=True)
    os.makedirs(os.path.join(out, 'textures', CHARA), exist_ok=True)

    def src(*p):
        return os.path.join(DATA, *p)
    assert fnv(f'{CHARA}/c04cat.chr/c04cat.img') == '46933437010df2fb'
    put(src(CHARA, 'c04cat.chr'), os.path.join(out, CHARA, f'{name}.chr'))
    put(src(CHARA, 'c04cat.game.json'), os.path.join(out, CHARA, f'{name}.game.json'))
    sys.path.insert(0, COT_TOOLS)
    import rig_shape
    rig_shape.point_sidecar(os.path.join(out, CHARA, f'{name}.game.json'), f'{CHARA}/{name}.chr/c04cat.mot')
    put(src(CHARA, 'c04cat.gltf.bin'), os.path.join(out, CHARA, f'{name}.gltf.bin'))
    bundle = json.load(open(src(CHARA, 'c04cat.gltf'), encoding='utf-8'))
    bundle['buffers'][0]['uri'] = f'{name}.gltf.bin'
    for image in bundle.get('images', []):
        image['uri'] = image['uri'].replace('/c04cat_', f'/{name}_')
    put_json(bundle, os.path.join(out, CHARA, f'{name}.gltf'))
    for f in (f'{name}.mod.gltf', f'{name}.mod.gltf.bin'):
        put(os.path.join(built, f), os.path.join(out, CHARA, f))
    doc_name = f'c04cat-c04cat_img-{fnv(f"{CHARA}/c04cat.chr/c04cat.img")}.json'
    doc = json.load(open(src('textures', CHARA, doc_name), encoding='utf-8'))
    for entry in doc['entries']:
        for picture in entry['pictures']:
            picture['levels'] = [level.replace('c04cat_', f'{name}_') for level in picture['levels']]
    put_json(doc, os.path.join(out, 'textures', CHARA, f'{name}-c04cat_img-{fnv(f"{CHARA}/{name}.chr/c04cat.img")}.json'), indent=2)
    for i in range(5):
        put(os.path.join(built, f'{name}_{i}.png'), os.path.join(out, 'textures', CHARA, f'{name}_{i}.png'))
    index = json.load(open(src('models.json'), encoding='utf-8'))
    added = {}
    for alias, entry in index.items():
        if alias.startswith(f'{CHARA}/c04cat.chr/'):
            e = dict(entry)
            e['bundle'] = f'{CHARA}/{name}.gltf'
            added[alias.replace('/c04cat.chr/', f'/{name}.chr/')] = e
    assert len(added) == 4, added
    path = os.path.join(out, 'farmyard.models.json')  # its own index: the Companions' is companions.models.json
    known = json.load(open(path, encoding='utf-8')) if os.path.isfile(path) else {}
    known.update(added)
    put_json(dict(sorted(known.items())), path, indent=2)
    print('installed', name)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('kind')
    ap.add_argument('name')
    ap.add_argument('work')
    ap.add_argument('--variant', default='')
    ap.add_argument('--install', action='store_true')
    ap.add_argument('--preview', action='store_true')
    ap.add_argument('--triangles', type=int, default=9000)
    a = ap.parse_args()
    work = os.path.join(a.work, a.name)
    os.makedirs(work, exist_ok=True)
    frame, hi = os.path.join(work, 'frame.json'), os.path.join(work, 'hi.npz')
    py = sys.executable
    run(py, os.path.join(HERE, 'bird_rig.py'), DATA, a.kind, frame)
    run(py, os.path.join(HERE, 'bird_shapes.py'), frame, hi, *([a.variant] if a.variant else []))
    bake = os.path.join(COT_TOOLS, 'pet_bake.py')
    if a.preview:
        run(BLENDER, '-b', '--python', bake, '--', hi, work, 'preview')
    run(BLENDER, '-b', '--python', bake, '--', hi, work, 'bake', a.triangles)
    out = os.path.join(work, 'out')
    run(py, os.path.join(HERE, 'bird_write.py'), DATA, a.kind, work, out, a.name, *([a.variant] if a.variant else []))
    if a.install:
        install(out, a.name)


if __name__ == '__main__':
    main()
