"""The Companions of Terra Lost Familiar, made from Xiao's own model (gedit/e01/chara/c04cat): the same hand-built
mesh, weights, motions, collar and bell, made into a spirit cat (tall pointed ears, two tails fanned apart and
raised) and painted as a creature of the night sky: a midnight coat full of stars, Xiao's tabby bands turned to
glowing teal light, starlit paws, glowing tail tips, violet inner ears, luminous gold eyes and a teal crescent moon
on its brow. The game gives it a light of its own, so it shines in the dark.

usage: python derive_familiar.py <data folder> <out folder>
Writes c04fam.mod.gltf (+ .bin), c04fam_0..4.png and preview.gltf (+ .bin, unskinned, for Blender).
"""
import colorsys
import json
import os
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

DATA, OUT = sys.argv[1], sys.argv[2]
AS_CAT = '--cat' in sys.argv
SMOOTH = int(os.environ.get('COT_SMOOTH', '1'))  # rounding passes (each splits every triangle in four)
BANDANA = False
NAME = 'c04fam'
SRC = os.path.join(DATA, 'gedit/e01/chara/c04cat.gltf')
TEX = os.path.join(DATA, 'textures/gedit/e01/chara')
game = json.load(open(SRC))
blob = open(SRC + '.bin', 'rb').read()


def acc(i):
    a = game['accessors'][i]
    v = game['bufferViews'][a['bufferView']]
    n = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}[a['type']]
    dt = {5126: np.float32, 5123: np.uint16, 5121: np.uint8, 5125: np.uint32}[a['componentType']]
    size = np.dtype(dt).itemsize * n
    stride = v.get('byteStride', 0) or size
    start = v.get('byteOffset', 0) + a.get('byteOffset', 0)
    raw = np.frombuffer(blob, np.uint8, count=stride * (a['count'] - 1) + size, offset=start)
    rows = np.lib.stride_tricks.as_strided(raw, (a['count'], size), (stride, 1))
    return np.ascontiguousarray(rows).view(dt).reshape(a['count'], n)


skin = game['skins'][0]
names = [game['nodes'][j]['name'] for j in skin['joints']]
JI = {n: k for k, n in enumerate(names)}

# ---- the cat's skinned mesh, merged per material, 4 strongest weights a point -----------------------------
P, N, UV, JT, WT, MAT, TRI = [], [], [], [], [], [], []
base = 0
for prim in game['meshes'][1]['primitives']:
    at = prim['attributes']
    p = acc(at['POSITION'])
    j = np.concatenate([acc(at['JOINTS_0']), acc(at['JOINTS_1'])], 1) if 'JOINTS_1' in at else acc(at['JOINTS_0'])
    w = np.concatenate([acc(at['WEIGHTS_0']), acc(at['WEIGHTS_1'])], 1) if 'WEIGHTS_1' in at else acc(at['WEIGHTS_0'])
    order = np.argsort(-w, 1)[:, :4]
    j4 = np.take_along_axis(j, order, 1)
    w4 = np.take_along_axis(w, order, 1)
    w4 = w4 / np.maximum(w4.sum(1, keepdims=True), 1e-9)
    idx = acc(prim['indices']).reshape(-1) if 'indices' in prim else np.arange(len(p))
    mode = prim.get('mode', 4)
    if mode == 5:
        tris = [(idx[i], idx[i + 1], idx[i + 2]) if i % 2 == 0 else (idx[i + 1], idx[i], idx[i + 2]) for i in range(len(idx) - 2)]
    else:
        tris = idx.reshape(-1, 3).tolist()
    tris = [t for t in tris if len(set(t)) == 3]
    P.append(p); N.append(acc(at['NORMAL'])); UV.append(acc(at['TEXCOORD_0'])); JT.append(j4); WT.append(w4)
    MAT += [prim['material']] * len(tris)
    TRI += [[a + base, b + base, c + base] for a, b, c in tris]
    base += len(p)
P, N, UV = np.concatenate(P).astype(np.float64), np.concatenate(N), np.concatenate(UV)
JT, WT = np.concatenate(JT).astype(np.uint16), np.concatenate(WT).astype(np.float32)
TRI, MAT = np.array(TRI, np.uint32), np.array(MAT)
dominant = np.array([names[JT[v, 0]] for v in range(len(P))])

# ---- the bell (suzu__m2, the game's own, on the head): its points in its node's space -------------------------
def q2m(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def local(n):
    if 'matrix' in n:
        return np.array(n['matrix']).reshape(4, 4).T
    m = np.eye(4)
    m[:3, :3] = q2m(n.get('rotation', [0, 0, 0, 1])) * np.array(n.get('scale', [1, 1, 1]))
    m[:3, 3] = n.get('translation', [0, 0, 0])
    return m


WORLD = {}


def walk(i, parent):
    WORLD[i] = parent @ local(game['nodes'][i])
    for c in game['nodes'][i].get('children', []):
        walk(c, WORLD[i])


walk(game['scenes'][0]['nodes'][0], np.eye(4))
BELL = next(i for i, n in enumerate(game['nodes']) if n.get('name') == 'suzu__m2')
BP, BN, BUV, BTRI, BMAT = [], [], [], [], []
bbase = 0
for prim in game['meshes'][game['nodes'][BELL]['mesh']]['primitives']:
    at = prim['attributes']
    p = acc(at['POSITION'])
    idx = acc(prim['indices']).reshape(-1) if 'indices' in prim else np.arange(len(p))
    if prim.get('mode', 4) == 5:
        tris = [(idx[i], idx[i + 1], idx[i + 2]) if i % 2 == 0 else (idx[i + 1], idx[i], idx[i + 2]) for i in range(len(idx) - 2)]
    else:
        tris = idx.reshape(-1, 3).tolist()
    tris = [t for t in tris if len(set(t)) == 3]
    BP.append(p); BN.append(acc(at['NORMAL'])); BUV.append(acc(at['TEXCOORD_0']))
    BMAT += [prim['material']] * len(tris)
    BTRI += [[a + bbase, b + bbase, c + bbase] for a, b, c in tris]
    bbase += len(p)
BP, BN, BUV = np.concatenate(BP).astype(np.float64), np.concatenate(BN), np.concatenate(BUV)
BTRI, BMAT = np.array(BTRI, np.uint32), np.array(BMAT)
mat_names = [m['name'] for m in game['materials']]
image_of = {}  # material name -> png index (from the texture document)
doc_path = [f for f in os.listdir(TEX) if f.startswith('c04cat-c04cat_img-') and f.endswith('.json')][0]
tex_doc = json.load(open(os.path.join(TEX, doc_path)))
for e in tex_doc['entries']:
    image_of[e['name']] = int(e['pictures'][0]['levels'][0].split('_')[-1].split('.')[0])
print('points', len(P), 'triangles', len(TRI), 'materials', sorted(set(mat_names[m] for m in MAT)))

# ---- reshaping ----------------------------------------------------------------------------------------------
def weight_of(bone):
    out = np.zeros(len(P))
    for k in range(4):
        out += np.where(JT[:, k] == JI[bone], WT[:, k], 0)
    return out


def smooth(x):
    x = np.clip(x, 0, 1)
    return x * x * (3 - 2 * x)


def rot_z(angle):
    c, s = np.cos(angle), np.sin(angle)
    return np.array([[c, -s, 0], [s, c, 0], [0, 0, 1]])


def rot_x(angle):
    c, s = np.cos(angle), np.sin(angle)
    return np.array([[1, 0, 0], [0, c, -s], [0, s, c]])


def set_weights(v, pairs):
    pairs = sorted(pairs, key=lambda p: -p[1])[:4]
    total = sum(w for _, w in pairs)
    JT[v] = 0
    WT[v] = 0
    for k, (bone, w) in enumerate(pairs):
        JT[v, k] = JI[bone]
        WT[v, k] = w / total


P0 = P.copy()
HEAD_LIFT = np.array([0.0, 0.0, 0.0])
mat_of_point = np.full(len(P), -1)
for t, m in zip(TRI, MAT):
    mat_of_point[t] = m
face = np.array([mat_names[m] == 'c04cat01' if m >= 0 else False for m in mat_of_point])

def rot_y(angle):
    c, s_ = np.cos(angle), np.sin(angle)
    return np.array([[c, 0, s_], [0, 1, 0], [-s_, 0, c]])


if True:
    # Ears: tall and pointed, a touch wider at the base and tipped a little outward: a spirit cat's. Each ear is
    # stretched along its own axis (from its base to its tip) and turned to the new one.
    for side, sx in (('hidari', 1), ('migi', -1)):
        w = weight_of(f'mimi_{side}')
        ear = w > 0.05
        firm = w > 0.5
        base = P0[firm & (P0[:, 1] < 3.72)].mean(0)
        tip = P0[firm][np.argmax(P0[firm, 1])]
        old_axis = (tip - base) / np.linalg.norm(tip - base)
        new_axis = np.array([sx * 0.26, 1.0, -0.04])
        new_axis /= np.linalg.norm(new_axis)
        v = np.cross(old_axis, new_axis)
        c = float(np.dot(old_axis, new_axis))
        K = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
        R = np.eye(3) + K + K @ K / (1 + c)
        for i in np.nonzero(ear)[0]:
            a = w[i]
            off = P0[i] - base
            h = max(float(np.dot(off, old_axis)), 0.0)
            q = off - h * old_axis
            moved = base + R @ (old_axis * h * 1.6 + q * 1.12)
            P[i] = P0[i] * (1 - a) + moved * a
            N[i] = (R @ N[i]) * a + N[i] * (1 - a)

    # Fuller tails: each tail bone's ring pushed out from its own middle, thickest near the root.
    for k, grow in zip(range(1, 8), (1.35, 1.55, 1.6, 1.55, 1.45, 1.35, 1.2)):
        ring = np.nonzero(dominant == f'o{k}')[0]
        for i in ring:
            same = ring[np.abs(P0[ring] - P0[i]).sum(1) < 0.9]
            mid = P0[same].mean(0)
            P[i] = mid + (P0[i] - mid) * grow
    PT = P.copy()  # the thickened tail, as the fan below starts from it

    # Two tails: the tail's own triangles copied (same bones and weights, so the copy sways with it), then the
    # two fanned apart round the tail's root and raised, one a little higher than the other.
    tail = np.isin(dominant, [f'o{k}' for k in range(1, 8)])
    root = np.array([0.0, 3.05, -2.55])
    ttri = np.all(tail[TRI], 1)
    old = np.nonzero(tail)[0]
    remap = np.full(len(P), -1)
    remap[old] = len(P) + np.arange(len(old))
    P, P0, PT, N, UV = (np.concatenate([a, a[old]]) for a in (P, P0, PT, N, UV))
    JT, WT = np.concatenate([JT, JT[old]]), np.concatenate([WT, WT[old]])
    dominant = np.concatenate([dominant, dominant[old]])
    mat_of_point = np.concatenate([mat_of_point, mat_of_point[old]])
    face = np.concatenate([face, face[old]])
    TRI = np.concatenate([TRI, remap[TRI[ttri]].astype(np.uint32)])
    MAT = np.concatenate([MAT, MAT[ttri]])
    # each tail curls up as it goes: the further from the root, the more it is raised
    length = float(root[2] - PT[old, 2].min())
    for points, yaw, pitch in ((old, -0.34, 0.16), (remap[old], 0.34, 0.30)):
        for i in points:
            t = max(float(root[2] - PT[i, 2]), 0.0) / length
            R = rot_y(yaw) @ rot_x(pitch + 0.55 * t * t)
            P[i] = root + R @ (PT[i] - root)
            N[i] = R @ N[i]
    print('two tails:', len(old), 'points and', int(ttri.sum()), 'triangles copied')

    # Normals of the reshaped parts: from the faces, welded across texture seams.
    moved = np.linalg.norm(P - P0, axis=1) > 1e-4
    key = np.round(P / 1e-3).astype(np.int64)
    _, weld = np.unique(key, axis=0, return_inverse=True)
    weld = weld.reshape(-1)
    fn = np.cross(P[TRI[:, 1]] - P[TRI[:, 0]], P[TRI[:, 2]] - P[TRI[:, 0]])
    acc_n = np.zeros((weld.max() + 1, 3))
    for k in range(3):
        np.add.at(acc_n, weld[TRI[:, k]], fn)
    fresh = acc_n[weld]
    fresh /= np.maximum(np.linalg.norm(fresh, axis=1, keepdims=True), 1e-9)
    sense = np.sign(np.sum(fresh[~moved] * N[~moved], 1).mean())
    N[moved] = fresh[moved] * sense
    N /= np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-9)


# ---- the Inseparable bandana (--bandana): the collar becomes a red festival cloth band, with a kerchief over the
# chest that lies on the body and bends with it. Its cloth is painted into the unused right of the bell's sheet.
CLOTH_U = (0.52, 0.98)
CLOTH_V = (0.04, 0.70)
if BANDANA:
    is_collar = np.array([mat_names[m] == 'c04cat05' for m in MAT])
    collar_mat = MAT[is_collar][0]
    cv = np.unique(TRI[is_collar].reshape(-1))
    # The collar band: its knit (u 0.01..0.49, v 0.76..0.98) moved onto the cloth's top strip.
    UV[cv, 0] = CLOTH_U[0] + (UV[cv, 0] - 0.01) / 0.48 * (CLOTH_U[1] - CLOTH_U[0])
    UV[cv, 1] = 0.005 + (UV[cv, 1] - 0.76) / 0.22 * 0.03

    centre = P[cv].mean(0)
    rx = (P[cv, 0].max() - P[cv, 0].min()) / 2 + 0.12
    front = P[cv][np.argmax(P[cv, 2])]
    rz = front[2] - centre[2] + 0.04
    body = np.setdiff1d(np.nonzero(np.isin(dominant, ['sebone1', 'sebone2', 'kao', 'arm_hidari', 'arm_migi']))[0], cv)
    tip = front + np.array([0, -1.55, 0.2])

    def onto_body(p, gap=0.07):
        q = body[np.argmin(np.linalg.norm(P[body] - p, axis=1))]
        n = N[q] / max(np.linalg.norm(N[q]), 1e-9)
        d = np.dot(p - P[q], n)
        return (p + n * (gap - d) if d < gap else p), q, n

    C, R = 9, 5
    grid, near, out_dir, uvs = {}, {}, {}, {}
    for i in range(C):
        th = np.radians(-105 + 210 * i / (C - 1))
        top = centre + np.array([rx * np.sin(th), -0.04 - 0.12 * np.cos(th), rz * np.cos(th)])
        for r in range(R + 1):
            t = r / R
            p = top * (1 - t) + tip * t
            p, q, n = onto_body(p)
            grid[r, i], near[r, i], out_dir[r, i] = p, q, n
            u_top = CLOTH_U[0] + (CLOTH_U[1] - CLOTH_U[0]) * i / (C - 1)
            uvs[r, i] = (u_top * (1 - t) + (CLOTH_U[0] + CLOTH_U[1]) / 2 * t, CLOTH_V[0] + (CLOTH_V[1] - CLOTH_V[0]) * t)
    new_p, new_n, new_uv, new_j, new_w, new_tri = [], [], [], [], [], []
    index = {}
    for side in (1, -1):  # the outside, and the inside a hair under it (the cloth lifts as the dog moves)
        for (r, i), p in grid.items():
            index[side, r, i] = len(P) + len(new_p)
            new_p.append(p - out_dir[r, i] * (0.0 if side > 0 else 0.015))
            new_n.append(out_dir[r, i] * side)
            new_uv.append(uvs[r, i])
            new_j.append(JT[near[r, i]])
            new_w.append(WT[near[r, i]])
        for r in range(R):
            for i in range(C - 1):
                a, b = index[side, r, i], index[side, r, i + 1]
                c, d = index[side, r + 1, i], index[side, r + 1, i + 1]
                for tri in ((a, c, b), (b, c, d)):
                    pa, pb, pc = (np.array(new_p[k - len(P)]) for k in tri)
                    if np.linalg.norm(np.cross(pb - pa, pc - pa)) < 1e-6:
                        continue  # the rows meet at the tip
                    facing = np.dot(np.cross(pb - pa, pc - pa), new_n[tri[0] - len(P)])
                    new_tri.append(tri if facing > 0 else (tri[0], tri[2], tri[1]))
    P = np.concatenate([P, np.array(new_p)])
    N = np.concatenate([N, np.array(new_n)])
    UV = np.concatenate([UV, np.array(new_uv, np.float32)])
    JT = np.concatenate([JT, np.array(new_j, np.uint16)])
    WT = np.concatenate([WT, np.array(new_w, np.float32)])
    TRI = np.concatenate([TRI, np.array(new_tri, np.uint32)])
    MAT = np.concatenate([MAT, np.full(len(new_tri), collar_mat)])
    print('bandana', len(new_p), 'points', len(new_tri), 'triangles')

# ---- textures -----------------------------------------------------------------------------------------------
# The familiar's coat: Xiao's brushwork kept, recoloured by brightness into the midnight sky; her tabby bands (the
# fur darker than what lies around it) become glowing teal light; a faint violet haze and a scatter of stars over
# it all. The game gives the familiar a light of its own, so these colours show even in the dark.
RAMP_L = np.array([0.0, 0.4, 0.62, 0.8, 1.0])
RAMP_C = np.array([[4, 4, 16], [14, 14, 46], [30, 28, 84], [62, 64, 134], [170, 178, 236]]) / 255.0
TEAL = np.array([96, 232, 236]) / 255.0
TEAL_HOT = np.array([214, 255, 252]) / 255.0
VIOLET = np.array([150, 90, 220]) / 255.0
rng = np.random.default_rng(1207)


def lum(rgb):
    return rgb[..., 0] * 0.3 + rgb[..., 1] * 0.59 + rgb[..., 2] * 0.11


def ramp(L, shift=0.0):
    L = np.clip(L + shift, 0, 1)
    return np.stack([np.interp(L, RAMP_L, RAMP_C[:, k]) for k in range(3)], -1)


def night(rgb):
    return ramp(np.clip(lum(rgb), 0, 1) ** 1.25 * 0.85)


def blurred(rgb, radius):
    im = Image.fromarray((np.clip(rgb, 0, 1) * 255).astype(np.uint8))
    return np.asarray(im.filter(ImageFilter.GaussianBlur(radius))) / 255.0


def detail(rgb, radius=2.0):
    """The fur strokes: what a small blur takes out, as brightness."""
    return lum(rgb) - lum(blurred(rgb, radius))


def smooth(x):
    x = np.clip(x, 0, 1)
    return x * x * (3 - 2 * x)


def bands(rgb, radius):
    """How much each texel is a tabby band: darker than the fur around it."""
    return smooth((lum(blurred(rgb, radius)) - lum(rgb) - 0.05) / 0.12)


def glow(rgb, amount, colour=TEAL, hot=TEAL_HOT):
    """Light painted over the coat: the colour, its brightest middle nearly white, a soft halo round it."""
    halo = np.clip(blurred(np.repeat(amount[..., None], 3, -1), 1.6)[..., 0] * 1.3, 0, 1)
    out = rgb * (1 - halo[..., None] * 0.55) + colour * halo[..., None] * 0.55
    core = amount[..., None]
    out = out * (1 - core) + (colour * (1 - core * 0.6) + hot * core * 0.6) * core
    return out


def haze(rgb, strength=0.22, scale=10.0):
    """A faint violet nebula: soft blobs of colour over the coat."""
    h, w = rgb.shape[:2]
    noise = rng.random((max(2, int(h / scale)), max(2, int(w / scale))))
    big = np.asarray(Image.fromarray((noise * 255).astype(np.uint8)).resize((w, h), Image.BICUBIC)) / 255.0
    n = smooth((big - 0.45) / 0.4)[..., None] * strength
    return rgb * (1 - n) + VIOLET * n


def stars(rgb, count, keep=None):
    """A scatter of stars: most a single bright texel, a few with a cross of light round them."""
    h, w = rgb.shape[:2]
    palette = np.array([[255, 255, 255], [210, 246, 255], [255, 238, 196], [226, 214, 255]]) / 255.0
    for _ in range(count):
        y, x = int(rng.integers(0, h)), int(rng.integers(0, w))
        if keep is not None and not keep[y, x]:
            continue
        c = palette[rng.integers(0, len(palette))]
        b = 0.55 + 0.45 * rng.random()
        rgb[y, x] = rgb[y, x] * (1 - b) + c * b
        if rng.random() < 0.22:
            for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
                yy_, xx_ = (y + dy) % h, (x + dx) % w
                rgb[yy_, xx_] = rgb[yy_, xx_] * 0.55 + c * 0.45


pngs = [np.asarray(Image.open(os.path.join(TEX, f'c04cat_{i}.png')).convert('RGBA')).astype(np.float64) / 255 for i in range(5)]
body, face_tex, tailpaw, ears, bell = pngs

# Body: the night sky, haze and stars, Xiao's leg marks lit teal, and spirit stripes of teal light down the
# flanks. On this sheet u runs from the neck to the rump and v from the paws (0) up the flank to the spine (about
# 0.5); the belly lies past it. The stripes are thin wavy chevrons, brightest along the back, fading down the side.
rgb = body[..., :3]
lit = bands(rgb, 3.0) * 0.9
bh_, bw_ = rgb.shape[:2]
vv, uu = np.mgrid[0:bh_, 0:bw_] / np.array([bh_, bw_])[:, None, None]
down = np.clip(0.5 - vv, 0, 1)  # how far down the flank from the spine
for k, uk in enumerate(np.linspace(0.16, 0.88, 7)):
    line = uk + 0.09 * down + 0.01 * np.sin(vv * 46 + k * 1.7)
    width = 0.016 - 0.02 * down
    stripe = smooth(1 - np.abs(uu - line) / np.maximum(width, 0.004)) * smooth((vv - 0.24) / 0.12) * (vv < 0.53)
    lit = np.maximum(lit, stripe * 0.95)
coat = haze(night(rgb) + detail(rgb, 1.4)[..., None] * 0.35)
stars(coat, 420)
rgb[:] = glow(coat, lit)

# Paws (the sheet's top half): starlight, pale and glowing, the pads a soft violet. Tail (bottom half): the coat,
# its bands lit, its tips burning teal-white.
rgb = tailpaw[..., :3]
th, tw = rgb.shape[:2]
paws = rgb[: th // 2]
pad = (paws[..., 0] - paws[..., 1] > 0.3)[..., None]
silver = np.array([206, 212, 255]) / 255.0 * (0.92 + detail(paws)[..., None] * 1.2)
paws[:] = np.where(pad, np.array([150, 136, 222]) / 255.0, silver)
tail_rgb = rgb[th // 2:]
lit = bands(tail_rgb, 6.0) * 0.9
coat = haze(night(tail_rgb) + detail(tail_rgb, 1.2)[..., None] * 0.35, scale=6.0)
stars(coat, 90)
tail_rgb[:] = glow(coat, lit)
tip_pts = np.nonzero(dominant == 'o7')[0]
u0 = float(UV[tip_pts, 0].min())
uu = np.mgrid[0:th, 0:tw][1] / tw
vv = np.mgrid[0:th, 0:tw][0] / th
flame = smooth((uu - u0 + 0.06) / 0.16) * (vv > 0.5)
rgb[:] = glow(rgb, flame)

# Ears: the coat outside, a violet glow within, brightest at its heart.
er = ears[..., :3]
eh, ew = er.shape[:2]
yy, xx = np.mgrid[0:eh, 0:ew] / np.array([eh, ew])[:, None, None]
coat = haze(night(er), scale=6.0)
stars(coat, 30)
inner = np.clip(1 - np.hypot((xx - 0.5) / 0.24, (yy - 0.45) / 0.34), 0, 1)
er[:] = glow(coat, inner * 0.85, VIOLET, np.array([236, 210, 255]) / 255.0)

# The collar (the knit band, the sheet's lower left): deep violet with a gold thread. The bell turns gold.
bh, bw = bell.shape[:2]
knit = bell[int(0.75 * bh):, : bw // 2, :3]
kl = lum(knit)
violet = np.stack([np.interp(kl, [0, 1], [c0, c1]) for c0, c1 in ((30, 110), (12, 60), (60, 170))], -1) / 255.0
ky = np.linspace(0, 1, knit.shape[0])[:, None, None]
stripe = (np.abs(ky - 0.5) < 0.1).astype(np.float64)
knit[:] = violet * (1 - stripe) + np.array([240, 200, 90]) / 255.0 * stripe
upper = bell[: int(0.75 * bh), :, :3]
ul = lum(upper)
upper[:] = np.stack([np.interp(ul, [0, 0.5, 1], [c0, c1, c2]) for c0, c1, c2 in ((70, 214, 255), (44, 160, 244), (10, 50, 170))], -1) / 255.0

# Face: the night sky, a pale starlit muzzle, a teal crescent moon on the brow and big luminous gold eyes with slit
# pupils over Xiao's. The sheet is upside down: +v is up the face.
coat = night(face_tex[..., :3])
face_tex[..., :3] = coat
S = 512
big = Image.fromarray((np.clip(face_tex, 0, 1) * 255).astype(np.uint8)).resize((S, S), Image.BICUBIC)
bib = Image.new('L', (S, S), 0)
ImageDraw.Draw(bib).ellipse([0.36 * S, 0.08 * S, 0.64 * S, 0.38 * S], fill=170)
big = Image.composite(Image.new('RGBA', (S, S), (176, 182, 236, 255)), big, bib.filter(ImageFilter.GaussianBlur(16)))
# a few stars on the cheeks and brow, clear of the eyes and the muzzle
fa = np.asarray(big).astype(np.float64) / 255.0
yy, xx = np.mgrid[0:S, 0:S] / S
clear = np.ones((S, S), bool)
for cx in (0.366, 0.628):
    clear &= np.hypot(xx - cx, (yy - 0.45) * 1.2) > 0.1
clear &= ~((np.abs(xx - 0.5) < 0.17) & (yy < 0.42))
for _ in range(60):
    y, x = int(rng.integers(0, S)), int(rng.integers(0, S))
    if clear[y, x]:
        r = 2 + int(rng.integers(0, 3))
        fa[max(0, y - r):y + r, max(0, x - r):x + r, :3] = fa[max(0, y - r):y + r, max(0, x - r):x + r, :3] * 0.3 + np.array([0.95, 0.97, 1.0]) * 0.7
big = Image.fromarray((np.clip(fa, 0, 1) * 255).astype(np.uint8), 'RGBA')
# the crescent moon: a disc less a disc shifted toward the brow, so its horns point up the face
moon = Image.new('L', (S, S), 0)
md = ImageDraw.Draw(moon)
mx, my, mr = 0.497 * S, 0.66 * S, 0.06 * S
md.ellipse([mx - mr, my - mr, mx + mr, my + mr], fill=255)
md.ellipse([mx - mr * 0.92, my - mr * 0.6, mx + mr * 0.92, my + mr * 1.2], fill=0)
halo = moon.filter(ImageFilter.GaussianBlur(9))
big = Image.composite(Image.new('RGBA', (S, S), tuple(int(c * 255) for c in TEAL) + (255,)), big, halo.point(lambda a: int(a * 0.6)))
big = Image.composite(Image.new('RGBA', (S, S), tuple(int(c * 255) for c in TEAL_HOT) + (255,)), big, moon.filter(ImageFilter.GaussianBlur(1.5)))
draw = ImageDraw.Draw(big)
for cx in (0.366, 0.628):
    cy, rx, ry = 0.45, 0.07, 0.058
    glow_r = Image.new('L', (S, S), 0)
    ImageDraw.Draw(glow_r).ellipse([(cx - rx * 1.5) * S, (cy - ry * 1.5) * S, (cx + rx * 1.5) * S, (cy + ry * 1.5) * S], fill=150)
    big = Image.composite(Image.new('RGBA', (S, S), (255, 196, 80, 255)), big, glow_r.filter(ImageFilter.GaussianBlur(12)))
    draw = ImageDraw.Draw(big)
    draw.ellipse([(cx - rx) * S, (cy - ry) * S, (cx + rx) * S, (cy + ry) * S], fill=(30, 14, 6, 255))
    r1x, r1y = rx * 0.86, ry * 0.86
    draw.ellipse([(cx - r1x) * S, (cy - r1y) * S, (cx + r1x) * S, (cy + r1y) * S], fill=(255, 168, 40, 255))
    r2x, r2y = rx * 0.58, ry * 0.58
    draw.ellipse([(cx - r2x) * S, (cy - r2y) * S, (cx + r2x) * S, (cy + r2y) * S], fill=(255, 226, 110, 255))
    px, py = rx * 0.16, ry * 0.8  # the slit
    draw.ellipse([(cx - px) * S, (cy - py) * S, (cx + px) * S, (cy + py) * S], fill=(16, 8, 20, 255))
    hx, hy, hr = cx - 0.022, cy + 0.022, 0.013
    draw.ellipse([(hx - hr) * S, (hy - hr) * S, (hx + hr) * S, (hy + hr) * S], fill=(255, 255, 250, 255))
big = big.filter(ImageFilter.GaussianBlur(0.6))
pngs[1] = np.asarray(big.resize((face_tex.shape[1], face_tex.shape[0]), Image.LANCZOS)).astype(np.float64) / 255
if BANDANA:
    # The cloth: festival red with cream dots, soft folds, a gold hem down both hanging edges and a rolled band
    # at the top (where the collar maps). Painted 4x and brought down to the sheet's own 128 px.
    sheet = pngs[4]
    H, Wd = sheet.shape[:2]
    K = 4
    big = Image.fromarray((np.clip(sheet, 0, 1) * 255).astype(np.uint8), 'RGBA').resize((Wd * K, H * K), Image.NEAREST)
    x0, x1 = int(0.5 * Wd * K), Wd * K
    y0, y1 = 0, int(0.74 * H * K)
    w, h = x1 - x0, y1 - y0
    yy, xx = np.mgrid[0:h, 0:w] / np.array([h, w])[:, None, None]
    red = np.array([206, 50, 42]) / 255
    fold = 0.85 + 0.15 * np.sin(xx * 9 + yy * 3) * np.sin(yy * 5 + 1)
    cloth = red * fold[..., None] * (1.05 - 0.2 * yy[..., None])
    im = Image.fromarray((np.clip(cloth, 0, 1) * 255).astype(np.uint8)).convert('RGBA')
    d = ImageDraw.Draw(im)
    step = w / 6
    for row in range(int(h / step) + 2):
        for col in range(8):
            cx = (col + 0.5 * (row % 2)) * step
            cy = row * step * 0.9 + step * 0.6
            d.ellipse([cx - step * 0.21, cy - step * 0.21, cx + step * 0.21, cy + step * 0.21], fill=(244, 230, 196, 255))
    # the rolled band at the top (the old collar's place)
    band = int(0.05 * H * K)
    d.rectangle([0, 0, w, band], fill=(120, 22, 24, 255))
    d.line([0, band, w, band], fill=(214, 170, 72, 255), width=3)
    # gold hem down the two hanging edges, from the top corners to the tip
    u0, u1 = (CLOTH_U[0] - 0.5) / 0.5, (CLOTH_U[1] - 0.5) / 0.5
    tip = ((u0 + u1) / 2 * w, CLOTH_V[1] / 0.74 * h)
    for ux in (u0, u1):
        top = (ux * w, CLOTH_V[0] / 0.74 * h)
        d.line([top, tip], fill=(214, 170, 72, 255), width=6)
    im = im.filter(ImageFilter.GaussianBlur(1.2))
    big.paste(im, (x0, y0))
    pngs[4] = np.asarray(big.resize((Wd, H), Image.LANCZOS)).astype(np.float64) / 255
# Painted shading (fur_shade.py): creases, a deeper underside and paws, as the game's own characters have;
# then the mesh rounded (smooth_mesh.py; the shading lies in texture space, which rounding leaves as it is).
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fur_shade  # noqa: E402
import smooth_mesh  # noqa: E402
if not AS_CAT:
    fur_shade.bake(P, N, TRI, MAT, UV, mat_names, image_of, pngs)
    P, N, UV, JT, WT, TRI, MAT = smooth_mesh.subdivide(P, N, UV, JT, WT, TRI, MAT, levels=SMOOTH)
for i, im in enumerate(pngs):
    Image.fromarray((np.clip(im, 0, 1) * 255).astype(np.uint8), 'RGBA').save(os.path.join(OUT, f'{NAME}_{i}.png'))


# ---- writing ------------------------------------------------------------------------------------------------
def write(path, skinned):
    buf = bytearray()
    views, accs = [], []

    def add(arr, comp, typ, target=None, minmax=False):
        arr = np.ascontiguousarray(arr)
        while len(buf) % 4:
            buf.append(0)
        views.append({'buffer': 0, 'byteOffset': len(buf), 'byteLength': arr.nbytes, **({'target': target} if target else {})})
        buf.extend(arr.tobytes())
        a = {'bufferView': len(views) - 1, 'componentType': comp, 'count': len(arr), 'type': typ}
        if minmax:
            a['min'], a['max'] = arr.min(0).tolist(), arr.max(0).tolist()
        accs.append(a)
        return len(accs) - 1

    attrs = {'POSITION': add(P.astype(np.float32), 5126, 'VEC3', 34962, True),
             'NORMAL': add(N.astype(np.float32), 5126, 'VEC3', 34962),
             'TEXCOORD_0': add(UV.astype(np.float32), 5126, 'VEC2', 34962)}
    if skinned:
        attrs['JOINTS_0'] = add(JT, 5123, 'VEC4', 34962)
        attrs['WEIGHTS_0'] = add(WT, 5126, 'VEC4', 34962)
    used = sorted(set(MAT.tolist()) | set(BMAT.tolist()))
    prims = [{'attributes': attrs, 'indices': add(TRI[MAT == m].reshape(-1), 5125, 'SCALAR', 34963), 'material': used.index(m)}
             for m in sorted(set(MAT.tolist()))]
    materials = [{'name': mat_names[m], 'pbrMetallicRoughness': {'metallicFactor': 0, 'roughnessFactor': 1}} for m in used]
    # The bell rides the lifted head: moved by the lift in its own node's space (or placed in the world, unskinned).
    W = WORLD[BELL]
    small = BP  # the bell, kept (painted gold)
    bell_points = small + np.linalg.inv(W[:3, :3]) @ HEAD_LIFT if skinned else (small @ W[:3, :3].T + W[:3, 3] + HEAD_LIFT)
    bell_normals = BN if skinned else BN @ W[:3, :3].T
    battrs = {'POSITION': add(bell_points.astype(np.float32), 5126, 'VEC3', 34962, True),
              'NORMAL': add(bell_normals.astype(np.float32), 5126, 'VEC3', 34962),
              'TEXCOORD_0': add(BUV.astype(np.float32), 5126, 'VEC2', 34962)}
    bell_prims = [{'attributes': battrs, 'indices': add(BTRI[BMAT == m].reshape(-1), 5125, 'SCALAR', 34963), 'material': used.index(m)}
                  for m in sorted(set(BMAT.tolist()))]
    if skinned:
        a = game['accessors'][skin['inverseBindMatrices']]
        bv = game['bufferViews'][a['bufferView']]
        start = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
        ibm = add(np.frombuffer(blob[start: start + 64 * a['count']], np.float32).reshape(-1, 16), 5126, 'MAT4')
        nodes = []
        for n in game['nodes']:
            node = {k: v for k, v in n.items() if k in ('name', 'children', 'matrix', 'translation', 'rotation', 'scale')}
            if n.get('name') == 'skin':
                node.update(mesh=0, skin=0)
            if n.get('name') == 'suzu__m2':
                node.update(mesh=1)
            nodes.append(node)
        doc = {'scenes': [dict(game['scenes'][0])], 'nodes': nodes,
               'skins': [{'joints': skin['joints'], 'inverseBindMatrices': ibm}]}
    else:
        for k, m in enumerate(used):
            materials[k]['pbrMetallicRoughness']['baseColorTexture'] = {'index': image_of[mat_names[m]]}
            materials[k]['alphaMode'] = 'MASK'
        doc = {'scenes': [{'nodes': [0, 1]}], 'nodes': [{'name': 'lost_familiar', 'mesh': 0}, {'name': 'bell', 'mesh': 1}],
               'images': [{'uri': f'{NAME}_{i}.png'} for i in range(5)],
               'samplers': [{'magFilter': 9729, 'minFilter': 9729}],
               'textures': [{'source': i, 'sampler': 0} for i in range(5)]}
    doc.update(asset={'version': '2.0', 'generator': 'Companions of Terra derive_familiar.py'}, scene=0,
               meshes=[{'name': 'dog', 'primitives': prims}, {'name': 'suzu__m2', 'primitives': bell_prims}], materials=materials, accessors=accs, bufferViews=views,
               buffers=[{'byteLength': len(buf), 'uri': os.path.basename(path) + '.bin'}])
    open(path + '.bin', 'wb').write(buf)
    json.dump(doc, open(path, 'w'))


write(os.path.join(OUT, f'{NAME}.mod.gltf'), True)
write(os.path.join(OUT, 'preview.gltf'), False)
print('ok')
