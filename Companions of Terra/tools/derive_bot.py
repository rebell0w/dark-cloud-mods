"""The Lunar Bot for Companions of Terra, made from the Moon Sea's one-eyed cannon machine (dun/monstor/e154a.chr,
the game's e25a rig): its rig, idle and walk motions and mesh under a name of its own (c04bot.chr), with its spikes
taken away and a friendly coat: moon-white metal, brass where the wood was, teal trim, and a round teal eye
instead of the slit one.

usage: python derive_bot.py <game data> <mod folder> [preview folder]"""
import colorsys
import json
import os
import shutil
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

DATA, MOD = sys.argv[1:3]
PREVIEW = sys.argv[3] if len(sys.argv) > 3 else None
if PREVIEW:
    os.makedirs(PREVIEW, exist_ok=True)
CHARA = 'dun/monstor'
BASE = 'e154a'
NAME = 'c04bot'
OUT = os.path.join(MOD, 'data')


def fnv(text):
    h = 0xcbf29ce484222325
    for b in text.encode():
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return f'{h:016x}'


def src(*p):
    return os.path.join(DATA, *p)


bundle = json.load(open(src(CHARA, f'{BASE}.gltf'), encoding='utf-8'))
HIDDEN = sorted({n['name'] for n in bundle['nodes'] if 'mesh' in n and n.get('name', '').startswith('cone')})  # the spikes
assert len(HIDDEN) >= 10, HIDDEN


# ---- The coat ---------------------------------------------------------------------------------------------------
def recolour(rgba):
    out = rgba.astype(np.float64) / 255.0
    flat = out.reshape(-1, 4)
    for i, (r, g, b, a) in enumerate(flat):
        h, s, v = colorsys.rgb_to_hsv(r, g, b)
        if v < 0.08:
            continue
        if 0.5 <= h <= 0.72 and s < 0.45:      # steel blue-grey: moon-white with a warm tint
            h2, s2, v2 = 0.11, 0.10 + s * 0.15, min(1.0, 0.25 + v * 0.85)
        elif 0.72 < h <= 0.9:                    # purple trim: teal
            h2, s2, v2 = 0.48, min(1.0, s * 1.05), min(1.0, v * 1.1)
        elif 0.03 <= h <= 0.14 and s > 0.25:     # wood: brass
            h2, s2, v2 = 0.125, min(1.0, s * 0.9 + 0.1), min(1.0, v * 1.15)
        else:
            continue
        flat[i, :3] = colorsys.hsv_to_rgb(h2, s2, v2)
    return (np.clip(out, 0, 1) * 255).astype(np.uint8)


tex0 = np.array(Image.open(src('textures', CHARA, f'{BASE}_0.png')).convert('RGBA'))
tex1 = np.array(Image.open(src('textures', CHARA, f'{BASE}_1.png')).convert('RGBA'))
src1 = tex1.copy()
bot0, bot1 = recolour(tex0), recolour(tex1)

# The eye (the white cell at the sheet's lower left): its slit pupil and purple rim become a round teal eye.
H, W = src1.shape[:2]
region = src1[int(0.75 * H):, : int(0.4 * W), :3].astype(int)
white = (region.min(axis=2) > 200)
ys, xs = np.nonzero(white)
cy, cx = ys.mean() + int(0.75 * H), xs.mean()
ry, rx = (ys.max() - ys.min()) / 2, (xs.max() - xs.min()) / 2
print('eye at', round(cx), round(cy), 'radius', round(rx), round(ry))
im = Image.fromarray(bot1, 'RGBA')
d = ImageDraw.Draw(im)
d.ellipse([cx - rx, cy - ry, cx + rx, cy + ry], fill=(246, 244, 236, 255))
ir = min(rx, ry) * 0.85
d.ellipse([cx - ir, cy - ir, cx + ir, cy + ir], fill=(40, 170, 170, 255))
d.ellipse([cx - ir * 0.55, cy - ir * 0.55, cx + ir * 0.55, cy + ir * 0.55], fill=(14, 40, 48, 255))
g = ir * 0.28
d.ellipse([cx - ir * 0.45 - g, cy - ir * 0.45 - g, cx - ir * 0.45 + g, cy - ir * 0.45 + g], fill=(255, 255, 255, 255))
bot1 = np.array(im)

# ---- The copy and its mod glTF -------------------------------------------------------------------------------
os.makedirs(os.path.join(OUT, CHARA), exist_ok=True)
os.makedirs(os.path.join(OUT, 'textures', CHARA), exist_ok=True)
shutil.copyfile(src(CHARA, f'{BASE}.chr'), os.path.join(OUT, CHARA, f'{NAME}.chr'))
shutil.copyfile(src(CHARA, f'{BASE}.game.json'), os.path.join(OUT, CHARA, f'{NAME}.game.json'))
shutil.copyfile(src(CHARA, f'{BASE}.gltf.bin'), os.path.join(OUT, CHARA, f'{NAME}.gltf.bin'))
bundle['buffers'][0]['uri'] = f'{NAME}.gltf.bin'
for image in bundle.get('images', []):
    image['uri'] = image['uri'].replace(f'/{BASE}_', f'/{NAME}_')
json.dump(bundle, open(os.path.join(OUT, CHARA, f'{NAME}.gltf'), 'w', encoding='utf-8'))

# Its parts rounded (smooth_model.py: each triangle split in four along its normals' curve) and the spikes one
# zero-size triangle each; the engine draws a node's mesh from the mod file by the node's name.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import smooth_model  # noqa: E402
smooth_model.write(src(CHARA, f'{BASE}.gltf'), os.path.join(OUT, CHARA, f'{NAME}.mod.gltf'), HIDDEN, 'Companions of Terra derive_bot.py',
                   levels=int(os.environ.get('COT_SMOOTH', '1')),
                   preview=(os.path.join(PREVIEW, 'bot.gltf'), {'0': os.path.join(OUT, 'textures', CHARA, f'{NAME}_0.png'),
                                                              '1': os.path.join(OUT, 'textures', CHARA, f'{NAME}_1.png')}) if PREVIEW else None)

tag = fnv(f'{CHARA}/{BASE}.chr/e25a01.img')
assert tag == 'aa36326a8e2ae687', tag  # the tag as the game makes it
doc = json.load(open(src('textures', CHARA, f'{BASE}-e25a01_img-{tag}.json'), encoding='utf-8'))
for entry in doc['entries']:
    for picture in entry['pictures']:
        picture['levels'] = [level.replace(f'{BASE}_', f'{NAME}_') for level in picture['levels']]
json.dump(doc, open(os.path.join(OUT, 'textures', CHARA, f'{NAME}-e25a01_img-{fnv(f"{CHARA}/{NAME}.chr/e25a01.img")}.json'), 'w'), indent=2)
Image.fromarray(bot0, 'RGBA').save(os.path.join(OUT, 'textures', CHARA, f'{NAME}_0.png'))
Image.fromarray(bot1, 'RGBA').save(os.path.join(OUT, 'textures', CHARA, f'{NAME}_1.png'))

index = json.load(open(src('models.json'), encoding='utf-8'))
added = {}
for alias, entry in index.items():
    if alias.startswith(f'{CHARA}/{BASE}.chr/'):
        e = dict(entry)
        e['bundle'] = f'{CHARA}/{NAME}.gltf'
        added[alias.replace(f'/{BASE}.chr/', f'/{NAME}.chr/')] = e
assert len(added) == 4, added
index_path = os.path.join(OUT, 'companions.models.json')
known = json.load(open(index_path, encoding='utf-8')) if os.path.isfile(index_path) else {}
known.update(added)
json.dump(dict(sorted(known.items())), open(index_path, 'w', encoding='utf-8'), indent=2)

print('installed', NAME, 'hidden', HIDDEN, sorted(added))
