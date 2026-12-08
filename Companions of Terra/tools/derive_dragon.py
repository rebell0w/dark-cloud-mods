"""The Abyssal Dragon and its egg for Companions of Terra, made from two Demon Shaft monsters under names of their own:
the little orb-dragon (dun/monstor/e112a.chr: a wyrm coiled round its orb, its wings floating beside it on two small
orbs) as c04drg.chr, in an abyssal coat: midnight scales, ember belly plates, ivory claws, violet eyes and a violet
orb of swirling dark; and the shelled egg-crawler (e57a.chr) with its legs, head and underside taken away as
c04egg.chr: an obsidian egg with glowing violet spots and an ember seam where it will crack.

usage: python derive_dragon.py <game data> <mod folder> [preview folder]"""
import colorsys
import json
import os
import shutil
import sys

import numpy as np
from PIL import Image

DATA, MOD = sys.argv[1:3]
PREVIEW = sys.argv[3] if len(sys.argv) > 3 else None
if PREVIEW:
    os.makedirs(PREVIEW, exist_ok=True)
SMOOTH = int(os.environ.get('COT_SMOOTH', '1'))  # rounding passes
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import smooth_model  # noqa: E402
CHARA = 'dun/monstor'
OUT = os.path.join(MOD, 'data')


def fnv(text):
    h = 0xcbf29ce484222325
    for b in text.encode():
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return f'{h:016x}'


def src(*p):
    return os.path.join(DATA, *p)


def per_pixel(rgba, fn):
    """fn(h, s, v) -> (h, s, v) or None to keep the pixel."""
    out = rgba.astype(np.float64) / 255.0
    flat = out.reshape(-1, 4)
    for i, (r, g, b, a) in enumerate(flat):
        hsv = fn(*colorsys.rgb_to_hsv(r, g, b))
        if hsv is not None:
            flat[i, :3] = colorsys.hsv_to_rgb(*hsv)
    return (np.clip(out, 0, 1) * 255).astype(np.uint8)


# ---- The dragon's coat ------------------------------------------------------------------------------------------
def dragon_body(h, s, v):
    if v < 0.06:
        return None
    if (h < 0.11 or h > 0.97) and s > 0.55 and v > 0.45:        # the orange eye: glowing violet
        return 0.82, 0.65, 1.0
    if 0.11 <= h <= 0.19 and s > 0.5 and v > 0.55:             # claws and teeth: ivory
        return 0.12, 0.12, min(1.0, 0.55 + v * 0.45)
    if 0.12 <= h <= 0.32 and s > 0.12:                           # yellow-green belly plates: ember gold
        return 0.07, 0.78, min(1.0, 0.25 + v * 0.95)
    if s > 0.6 and (h > 0.9 or h < 0.05):                        # the mouth's red: deep crimson
        return 0.97, 0.85, v * 0.7
    return 0.70, 0.30 + s * 0.35, 0.07 + v * 0.42               # scales and wings: midnight


def dragon_orb(h, s, v):
    # the blue swirl turns violet; its dark grows darker, its bright swirls glow pink-white
    return 0.79 - 0.05 * v, min(1.0, s * 0.95), v ** 1.25


# ---- The egg's shell ----------------------------------------------------------------------------------------------
def _soft(x, lo, hi):
    x = np.clip((x - lo) / (hi - lo), 0, 1)
    return x * x * (3 - 2 * x)


def _blur(x, r):
    k = np.exp(-0.5 * (np.arange(-3 * int(np.ceil(r)), 3 * int(np.ceil(r)) + 1) / r) ** 2)
    k /= k.sum()
    out = sum(w * np.roll(x, s - len(k) // 2, 0) for s, w in enumerate(k))
    return sum(w * np.roll(out, s - len(k) // 2, 1) for s, w in enumerate(k))


def egg_paint(rgba):
    """The egg's shell, painted whole with soft masks (no hard colour cut-offs): glossy obsidian keeping the shell's
    own shading, its spots glowing violet with pale hot cores, and an ember glow along the rim where it will crack.
    The shell is the cream patch at the sheet's upper right; its spots are the darker shapes inside it that do not
    reach its edge (found by flooding the dark from the patch's border). Worked at four times the sheet's size."""
    H, W = rgba.shape[:2]
    rgb = rgba[..., :3].astype(np.float64) / 255
    L = rgb.max(-1)
    patch = np.zeros((H, W), bool)
    patch[: int(0.63 * H), int(0.38 * W):] = True
    dark = (L < 0.8) | ~patch
    outer = np.zeros((H, W), bool)
    outer[~patch] = True
    while True:  # the dark joined to outside the patch
        grow = outer.copy()
        grow[1:] |= outer[:-1]
        grow[:-1] |= outer[1:]
        grow[:, 1:] |= outer[:, :-1]
        grow[:, :-1] |= outer[:, 1:]
        grow &= dark
        if (grow == outer).all():
            break
        outer = grow
    spots = dark & ~outer
    shell_m = patch & ~outer

    def up(m, r):
        big = np.asarray(Image.fromarray((m * 255).astype(np.uint8)).resize((W * 4, H * 4), Image.BICUBIC)) / 255.0
        return _blur(big, r)

    big = np.asarray(Image.fromarray(rgba, 'RGBA').resize((W * 4, H * 4), Image.BICUBIC)).astype(np.float64) / 255
    Lb = big[..., :3].max(-1)
    shell = _soft(up(shell_m, 5.0), 0.4, 0.6)
    spot = _soft(up(spots, 3.0), 0.25, 0.6)
    core = _soft(up(spots, 3.0), 0.75, 1.0) * _soft(Lb, 0.45, 0.75)
    rim = _soft(_blur(shell, 7.0), 0.04, 0.45) * (1 - shell)
    shade = np.clip(0.35 + 0.9 * Lb, 0.25, 1.25)[..., None]
    out = np.array([0.10, 0.065, 0.16]) * shade + np.array([0.22, 0.16, 0.36]) * (_soft(Lb, 0.82, 0.97) * shell)[..., None] * 0.7
    out = out * (1 - spot[..., None] * 0.95) + np.array([0.5, 0.26, 0.92]) * spot[..., None] * 0.95
    out = out * (1 - core[..., None] * 0.65) + np.array([0.9, 0.78, 1.0]) * core[..., None] * 0.65
    out = out * (1 - rim[..., None] * 0.8) + np.array([1.0, 0.42, 0.1]) * rim[..., None] * 0.8
    big[..., :3] = np.clip(out, 0, 1)
    return np.asarray(Image.fromarray((big * 255).astype(np.uint8), 'RGBA').resize((W, H), Image.LANCZOS))


egg_paint.whole = True


# ---- The copy -----------------------------------------------------------------------------------------------------
def derive(base, name, hidden, sheets, label):
    """sheets: {suffix: recolour fn}. hidden: node names to hide."""
    bundle = json.load(open(src(CHARA, f'{base}.gltf'), encoding='utf-8'))
    os.makedirs(os.path.join(OUT, CHARA), exist_ok=True)
    os.makedirs(os.path.join(OUT, 'textures', CHARA), exist_ok=True)
    for ext in ('chr', 'game.json', 'gltf.bin'):
        shutil.copyfile(src(CHARA, f'{base}.{ext}'), os.path.join(OUT, CHARA, f'{name}.{ext}'))
    bundle['buffers'][0]['uri'] = f'{name}.gltf.bin'
    for image in bundle.get('images', []):
        image['uri'] = image['uri'].replace(f'/{base}_', f'/{name}_')
    json.dump(bundle, open(os.path.join(OUT, CHARA, f'{name}.gltf'), 'w', encoding='utf-8'))

    painted = {}
    for suffix, fn in sheets.items():
        rgba = np.array(Image.open(src('textures', CHARA, f'{base}_{suffix}.png')).convert('RGBA'))
        painted[suffix] = fn(rgba) if getattr(fn, 'whole', False) else per_pixel(rgba, fn)
        Image.fromarray(painted[suffix], 'RGBA').save(os.path.join(OUT, 'textures', CHARA, f'{name}_{suffix}.png'))

    # Its parts rounded (smooth_model.py: each triangle split in four along its normals' curve), hidden parts one
    # zero-size triangle each; the engine draws a node's mesh from the mod file by the node's name.
    tex = {s: os.path.join(OUT, 'textures', CHARA, f'{name}_{s}.png') for s in sheets}
    smooth_model.write(src(CHARA, f'{base}.gltf'), os.path.join(OUT, CHARA, f'{name}.mod.gltf'), hidden,
                       'Companions of Terra derive_dragon.py', levels=SMOOTH,
                       preview=(os.path.join(PREVIEW, f'{label}.gltf'), tex) if PREVIEW else None)

    img = f'{base}01.img'
    doc = json.load(open(src('textures', CHARA, f'{base}-{base}01_img-{fnv(f"{CHARA}/{base}.chr/{img}")}.json'), encoding='utf-8'))
    for entry in doc['entries']:
        for picture in entry['pictures']:
            picture['levels'] = [level.replace(f'{base}_', f'{name}_') for level in picture['levels']]
    json.dump(doc, open(os.path.join(OUT, 'textures', CHARA, f'{name}-{base}01_img-{fnv(f"{CHARA}/{name}.chr/{img}")}.json'), 'w'), indent=2)

    index = json.load(open(src('models.json'), encoding='utf-8'))
    added = {}
    for alias, entry in index.items():
        if alias.startswith(f'{CHARA}/{base}.chr/'):
            e = dict(entry)
            e['bundle'] = f'{CHARA}/{name}.gltf'
            added[alias.replace(f'/{base}.chr/', f'/{name}.chr/')] = e
    assert added, base
    index_path = os.path.join(OUT, 'companions.models.json')
    known = json.load(open(index_path, encoding='utf-8')) if os.path.isfile(index_path) else {}
    known.update(added)
    json.dump(dict(sorted(known.items())), open(index_path, 'w', encoding='utf-8'), indent=2)

    print('installed', name, 'from', base, 'hidden', len(hidden), sorted(added))


egg_nodes = json.load(open(src(CHARA, 'e57a.gltf'), encoding='utf-8'))['nodes']
EGG_HIDDEN = sorted(n['name'] for n in egg_nodes if 'mesh' in n and not n['name'].startswith('hane'))  # all but the shell halves
assert len(EGG_HIDDEN) == 32, EGG_HIDDEN

derive('e112a', 'c04drg', [], {'1': dragon_body, '0': dragon_orb}, 'dragon')
derive('e57a', 'c04egg', EGG_HIDDEN, {'0': egg_paint, '1': egg_paint}, 'egg')
