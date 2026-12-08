"""The Woodland Owl for Companions of Terra, made from Mr. Moustache (Matataki's owl, gedit/e02/chara/p32a.chr):
his rig, wing-flap motions and mesh under a name of its own (c04owl.chr), tawny feathers instead of blue-grey,
and no moustache, brows or glasses. Also paints the owl's three Atla icons into Matataki's free cells of the
Atla portrait sheet (cells 12-14, which no element of the original game uses).

usage: python derive_owl.py <game data> <mod folder> [preview folder]"""
import colorsys
import json
import os
import shutil
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

DATA, MOD = sys.argv[1:3]
PREVIEW = sys.argv[3] if len(sys.argv) > 3 else None
CHARA = 'gedit/e02/chara'
NAME = 'c04owl'
OUT = os.path.join(MOD, 'data')
HIDDEN = ['mayu', 'mayu4', 'hige', 'hige1', 'megane']  # brows, moustache, glasses


def fnv(text):
    h = 0xcbf29ce484222325
    for b in text.encode():
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return f'{h:016x}'


def src(*p):
    return os.path.join(DATA, *p)


# ---- Feathers: blue-grey to tawny brown ---------------------------------------------------------------------
def tawny(rgba):
    out = rgba.copy()
    h, w = rgba.shape[:2]
    flat = rgba.reshape(-1, 4)
    res = out.reshape(-1, 4)
    for i, (r, g, b, a) in enumerate(flat):
        hh, ss, vv = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)
        cool = 0.40 <= hh <= 0.66  # teal to blue
        if cool and ss > 0.03:
            # darker feathers get a deeper brown, light scallops a pale buff
            hh2 = 0.075 if vv < 0.55 else 0.09
            ss2 = min(0.75, 0.30 + ss * 1.6) * (1.0 - 0.45 * max(0.0, vv - 0.7) / 0.3)
            vv2 = vv * 0.92
            rr, gg, bb = colorsys.hsv_to_rgb(hh2, ss2, vv2)
            res[i, :3] = (int(rr * 255), int(gg * 255), int(bb * 255))
        elif ss <= 0.03 and 0.35 < vv < 0.97:
            # neutral greys (the light wing edges) warm up a little
            rr, gg, bb = colorsys.hsv_to_rgb(0.09, 0.18, vv * 0.95)
            res[i, :3] = (int(rr * 255), int(gg * 255), int(bb * 255))
    return out.reshape(h, w, 4)


tex = np.array(Image.open(src('textures', CHARA, 'p32a_0.png')).convert('RGBA'))
owl_tex = tawny(tex)

# ---- The copy and its mod glTF -------------------------------------------------------------------------------
os.makedirs(os.path.join(OUT, CHARA), exist_ok=True)
os.makedirs(os.path.join(OUT, 'textures', CHARA), exist_ok=True)
shutil.copyfile(src(CHARA, 'p32a.chr'), os.path.join(OUT, CHARA, f'{NAME}.chr'))
shutil.copyfile(src(CHARA, 'p32a.game.json'), os.path.join(OUT, CHARA, f'{NAME}.game.json'))
shutil.copyfile(src(CHARA, 'p32a.gltf.bin'), os.path.join(OUT, CHARA, f'{NAME}.gltf.bin'))
bundle = json.load(open(src(CHARA, 'p32a.gltf'), encoding='utf-8'))
bundle['buffers'][0]['uri'] = f'{NAME}.gltf.bin'
for image in bundle.get('images', []):
    image['uri'] = image['uri'].replace('/p32a_', f'/{NAME}_')
json.dump(bundle, open(os.path.join(OUT, CHARA, f'{NAME}.gltf'), 'w', encoding='utf-8'))

# The parts to take away become one zero-size triangle each (the engine draws a node's mesh from the mod file
# by the node's name; a node the file leaves out keeps the game's mesh).
blob = struct.pack('<9f', *([0.0] * 9)) + struct.pack('<9f', *([0.0, 1.0, 0.0] * 3)) + struct.pack('<6f', *([0.5] * 6))
mod = {
    'asset': {'version': '2.0', 'generator': 'Companions of Terra derive_owl.py'},
    'scene': 0,
    'scenes': [{'name': 'p32a', 'nodes': list(range(len(HIDDEN)))}],
    'nodes': [{'name': n, 'mesh': 0} for n in HIDDEN],
    'meshes': [{'name': 'hidden', 'primitives': [{'attributes': {'POSITION': 0, 'NORMAL': 1, 'TEXCOORD_0': 2}, 'material': 0, 'mode': 4}]}],
    'materials': [{'name': 'p32a01', 'pbrMetallicRoughness': {'metallicFactor': 0, 'roughnessFactor': 1}}],
    'accessors': [
        {'bufferView': 0, 'componentType': 5126, 'count': 3, 'type': 'VEC3', 'min': [0, 0, 0], 'max': [0, 0, 0]},
        {'bufferView': 1, 'componentType': 5126, 'count': 3, 'type': 'VEC3'},
        {'bufferView': 2, 'componentType': 5126, 'count': 3, 'type': 'VEC2'},
    ],
    'bufferViews': [{'buffer': 0, 'byteOffset': 0, 'byteLength': 36}, {'buffer': 0, 'byteOffset': 36, 'byteLength': 36},
                    {'buffer': 0, 'byteOffset': 72, 'byteLength': 24}],
    'buffers': [{'uri': f'{NAME}.mod.gltf.bin', 'byteLength': len(blob)}],
}
json.dump(mod, open(os.path.join(OUT, CHARA, f'{NAME}.mod.gltf'), 'w'), indent=1)
open(os.path.join(OUT, CHARA, f'{NAME}.mod.gltf.bin'), 'wb').write(blob)

assert fnv('gedit/e02/chara/p32a.chr/p32a01.img') == 'ad7f2aa4dda586cf'  # the tag as the game makes it
doc = json.load(open(src('textures', CHARA, 'p32a-p32a01_img-ad7f2aa4dda586cf.json'), encoding='utf-8'))
for entry in doc['entries']:
    for picture in entry['pictures']:
        picture['levels'] = [level.replace('p32a_', f'{NAME}_') for level in picture['levels']]
json.dump(doc, open(os.path.join(OUT, 'textures', CHARA, f'{NAME}-p32a01_img-{fnv(f"{CHARA}/{NAME}.chr/p32a01.img")}.json'), 'w'), indent=2)
Image.fromarray(owl_tex, 'RGBA').save(os.path.join(OUT, 'textures', CHARA, f'{NAME}_0.png'))

index = json.load(open(src('models.json'), encoding='utf-8'))
added = {}
for alias, entry in index.items():
    if alias.startswith(f'{CHARA}/p32a.chr/'):
        e = dict(entry)
        e['bundle'] = f'{CHARA}/{NAME}.gltf'
        added[alias.replace('/p32a.chr/', f'/{NAME}.chr/')] = e
assert len(added) == 4, added
index_path = os.path.join(OUT, 'companions.models.json')
known = json.load(open(index_path, encoding='utf-8')) if os.path.isfile(index_path) else {}
known.update(added)
json.dump(dict(sorted(known.items())), open(index_path, 'w', encoding='utf-8'), indent=2)

# A preview bundle with the hidden parts gone and the new feathers, for Blender.
if PREVIEW:
    os.makedirs(PREVIEW, exist_ok=True)
    prev = json.load(open(src(CHARA, 'p32a.gltf'), encoding='utf-8'))
    prev['buffers'][0]['uri'] = os.path.abspath(src(CHARA, 'p32a.gltf.bin')).replace('\\', '/')
    prev['images'][0]['uri'] = 'owl_0.png'
    for node in prev['nodes']:
        if node.get('name') in HIDDEN:
            node.pop('mesh', None)
    json.dump(prev, open(os.path.join(PREVIEW, 'owl.gltf'), 'w'))
    Image.fromarray(owl_tex, 'RGBA').save(os.path.join(PREVIEW, 'owl_0.png'))

# ---- Atla icons: Matataki's portrait sheet, cells 12 (owl), 13 (nest), 14 (feather) ------------------------
SHEETS = ['textures/commenu/a2_img-a65a3170428b0482_3.png', 'textures/commenu/a_eng/a2_img-875542c07f85fae9_3.png']
FACE = os.environ.get('OWL_FACE')  # a front render of the owl's head, square, from look.py


def cell(n):
    return (n % 7) * 36, (n // 7) * 36


def medallion(sheet, n, art):
    """Puts art (36x36 RGBA) inside the round frame the sheet's portraits use (taken from cell 0)."""
    x0, y0 = cell(0)
    frame = sheet.crop((x0, y0, x0 + 36, y0 + 36))
    fa = np.array(frame)
    alpha = fa[..., 3] > 0
    yy, xx = np.mgrid[0:36, 0:36]
    cy, cx = np.argwhere(alpha).mean(axis=0)
    r = np.sqrt((yy - cy) ** 2 + (xx - cx) ** 2)
    inner = alpha & (r < r[alpha].max() - 2.6)
    out = fa.copy()
    a = np.array(art.convert('RGBA'))
    out[inner] = a[inner]
    out[inner, 3] = 255
    x, y = cell(n)
    sheet.paste(Image.fromarray(out, 'RGBA'), (x, y))


def nest_art():
    im = Image.new('RGBA', (144, 144), (226, 214, 176, 255))
    d = ImageDraw.Draw(im)
    d.ellipse([18, 62, 126, 120], fill=(92, 60, 30, 255))
    d.ellipse([30, 58, 114, 92], fill=(60, 38, 20, 255))
    for k in range(13):  # woven twigs
        y = 70 + (k % 5) * 9
        d.arc([10 + k * 3, y - 14, 134 - k * 2, y + 26], 10, 170, fill=(150, 106, 58, 255), width=4)
    for ex, ey in ((52, 62), (78, 60), (66, 70)):  # eggs
        d.ellipse([ex - 11, ey - 14, ex + 11, ey + 12], fill=(246, 240, 226, 255), outline=(170, 150, 120, 255), width=2)
    return im.filter(ImageFilter.GaussianBlur(0.8)).resize((36, 36), Image.LANCZOS)


def feather_art():
    # A tawny flight feather, tip up and leaning right: a leaf-shaped vane, dark bars across it, a pale shaft.
    im = Image.new('RGBA', (144, 144), (214, 226, 196, 255))
    d = ImageDraw.Draw(im)
    base, tip = np.array([40.0, 128.0]), np.array([100.0, 14.0])
    axis = (tip - base) / np.linalg.norm(tip - base)
    side = np.array([-axis[1], axis[0]])
    ts = np.linspace(0.08, 1.0, 24)
    width = 30 * np.sin(np.pi * ts) ** 0.7
    left = [tuple(base + (tip - base) * t + side * w) for t, w in zip(ts, width)]
    right = [tuple(base + (tip - base) * t - side * w * 0.8) for t, w in zip(ts, width)]
    d.polygon(left + right[::-1], fill=(176, 118, 62, 255), outline=(96, 60, 30, 255))
    for t in np.linspace(0.22, 0.86, 5):  # bars
        c = base + (tip - base) * t
        w = 30 * np.sin(np.pi * t) ** 0.7
        d.line([tuple(c + side * w * 0.95 + axis * 6), tuple(c - side * w * 0.75 + axis * 6)], fill=(104, 64, 30, 255), width=7)
    d.line([tuple(base - axis * 10), tuple(tip)], fill=(246, 236, 210, 255), width=4)
    return im.filter(ImageFilter.GaussianBlur(0.8)).resize((36, 36), Image.LANCZOS)


def owl_art():
    if FACE and os.path.isfile(FACE):
        face = Image.open(FACE).convert('RGBA')
        bg = Image.new('RGBA', face.size, (206, 222, 186, 255))
        bg.alpha_composite(face)
        return bg.resize((36, 36), Image.LANCZOS)
    # fallback: Mr. Moustache's own portrait, recoloured
    sheet = Image.open(src(SHEETS[0])).convert('RGBA')
    x, y = cell(6)
    return Image.fromarray(tawny(np.array(sheet.crop((x, y, x + 36, y + 36)))), 'RGBA')


for rel in SHEETS:
    sheet = Image.open(src(rel)).convert('RGBA')
    medallion(sheet, 12, owl_art())
    medallion(sheet, 13, nest_art())
    medallion(sheet, 14, feather_art())
    dest = os.path.join(OUT, rel)
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    sheet.save(dest)
    print('icons', dest)
print('installed', NAME, sorted(added))
