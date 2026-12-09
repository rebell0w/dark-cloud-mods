"""Puts the dog into Companions of Terra's data folder: c04dog.chr (Xiao's pack under the dog's name), its
published bundle and sidecar, the replacement .mod.gltf, the painted textures, and companions.models.json so
the game knows the copy. usage: python install_dog.py <game data> <built dog folder> <mod folder> [name: c04dog, or c04dogb for the bandana]"""
import json
import os
import shutil
import sys

DATA, BUILT, MOD = sys.argv[1:4]
NAME = sys.argv[4] if len(sys.argv) > 4 else 'c04dog'
OUT = os.path.join(MOD, 'data')
CHARA = 'gedit/e01/chara'
os.makedirs(os.path.join(OUT, CHARA), exist_ok=True)
os.makedirs(os.path.join(OUT, 'textures', CHARA), exist_ok=True)


def fnv(text):
    h = 0xcbf29ce484222325
    for b in text.encode():
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return f'{h:016x}'


def put(source, dest):
    """A new file at dest (never written in place: the deployed data folders hard-link the mod's files, and NTFS
    leaves the old size on their directory entries, so the game would read a changed file cut short)."""
    tmp = dest + '.new'
    shutil.copyfile(source, tmp)
    os.replace(tmp, dest)


def put_json(obj, dest, **kw):
    tmp = dest + '.new'
    with open(tmp, 'w', encoding='utf-8') as f:
        json.dump(obj, f, **kw)
    os.replace(tmp, dest)


def src(*p):
    return os.path.join(DATA, *p)


assert fnv(f'{CHARA}/c04cat.chr/c04cat.img') == '46933437010df2fb'  # the texture document tag, as the game makes it

put(src(CHARA, 'c04cat.chr'), os.path.join(OUT, CHARA, f'{NAME}.chr'))
put(src(CHARA, 'c04cat.game.json'), os.path.join(OUT, CHARA, f'{NAME}.game.json'))
# the copy's motion named as the copy's, so the .mod.gltf's animations (rig_shape.py) play for it
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rig_shape  # noqa: E402
rig_shape.point_sidecar(os.path.join(OUT, CHARA, f'{NAME}.game.json'), f'{CHARA}/{NAME}.chr/c04cat.mot')
put(src(CHARA, 'c04cat.gltf.bin'), os.path.join(OUT, CHARA, f'{NAME}.gltf.bin'))
bundle = json.load(open(src(CHARA, 'c04cat.gltf'), encoding='utf-8'))
bundle['buffers'][0]['uri'] = f'{NAME}.gltf.bin'
for image in bundle.get('images', []):
    image['uri'] = image['uri'].replace('/c04cat_', f'/{NAME}_')
put_json(bundle, os.path.join(OUT, CHARA, f'{NAME}.gltf'))
for name in (f'{NAME}.mod.gltf', f'{NAME}.mod.gltf.bin'):
    put(os.path.join(BUILT, name), os.path.join(OUT, CHARA, name))

# Textures: the copy's own document (the tag comes from its path), pointing at the dog's pictures.
doc_name = f'c04cat-c04cat_img-{fnv(f"{CHARA}/c04cat.chr/c04cat.img")}.json'
doc = json.load(open(src('textures', CHARA, doc_name), encoding='utf-8'))
for entry in doc['entries']:
    for picture in entry['pictures']:
        picture['levels'] = [level.replace('c04cat_', f'{NAME}_') for level in picture['levels']]
put_json(doc, os.path.join(OUT, 'textures', CHARA, f'{NAME}-c04cat_img-{fnv(f"{CHARA}/{NAME}.chr/c04cat.img")}.json'), indent=2)
for i in range(5):
    put(os.path.join(BUILT, f'{NAME}_{i}.png'), os.path.join(OUT, 'textures', CHARA, f'{NAME}_{i}.png'))

# The sources of the copy, as models.json has the cat's (same bytes, so the same sizes and checksums).
index = json.load(open(src('models.json'), encoding='utf-8'))
added = {}
for alias, entry in index.items():
    if alias.startswith(f'{CHARA}/c04cat.chr/'):
        e = dict(entry)
        e['bundle'] = f'{CHARA}/{NAME}.gltf'
        added[alias.replace('/c04cat.chr/', f'/{NAME}.chr/')] = e
assert len(added) == 4, added
index_path = os.path.join(OUT, 'companions.models.json')
known = json.load(open(index_path, encoding='utf-8')) if os.path.isfile(index_path) else {}
known.update(added)  # the plain dog and the bandana share the index
put_json(dict(sorted(known.items())), index_path, indent=2)
print('installed', sorted(added))
