"""The Companions of Terra Moon Hare, made from Xiao's own model (gedit/e01/chara/c04cat): the same hand-built
mesh, weights and painted fur, reshaped (long upright ears, a puff of a tail, strong haunches, no collar) and
repainted moonlit silver with a gold crescent on the brow.

usage: python derive_dog.py <data folder> <out folder> [--cat | --bandana]   (--cat: the cat as published, no changes;
--bandana: the Inseparable look, written as c04dogb)
Writes c04dog.mod.gltf (+ .bin), c04dog_0..4.png and preview.gltf (+ .bin, unskinned, for Blender).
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
NAME = 'c04hare'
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
HEAD_LIFT = np.array([0.0, 0.0, 0.0]) if AS_CAT else np.array([0.0, 0.3, 0.12])
mat_of_point = np.full(len(P), -1)
for t, m in zip(TRI, MAT):
    mat_of_point[t] = m
face = np.array([mat_names[m] == 'c04cat01' if m >= 0 else False for m in mat_of_point])

if not AS_CAT:
    # No collar on a wild hare: the band stays (without it the seam between head and body shows) but is drawn
    # in close to the neck and painted as fur below, a soft ruff; the bell shrinks to nothing below.
    ruff = np.unique(TRI[np.array([mat_names[m] == 'c04cat05' for m in MAT])].reshape(-1))
    ruff_mid = P0[ruff].mean(0)
    P[ruff] = ruff_mid + (P0[ruff] - ruff_mid) * np.array([0.8, 0.9, 0.8])

    # A blunt little muzzle, the painted nose a touch forward.
    d = np.hypot((UV[:, 0] - 0.5) * 1.1, UV[:, 1] - 0.3)
    pull = np.where(face, smooth(1 - d / 0.24), 0)
    P[:, 2] += 0.42 * pull
    P[:, 1] -= 0.05 * pull

    # Ears: long and upright, laid a little back, a hare's. Each ear is stretched along its own axis (from
    # its base to its tip) and turned to the new one; its width barely changes.
    for side, sx in (('hidari', 1), ('migi', -1)):
        w = weight_of(f'mimi_{side}')
        ear = w > 0.05
        firm = w > 0.5
        base = P0[firm & (P0[:, 1] < 3.72)].mean(0)
        tip = P0[firm][np.argmax(P0[firm, 1])]
        old_axis = (tip - base) / np.linalg.norm(tip - base)
        new_axis = np.array([sx * 0.16, 1.0, -0.34])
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
            # wider through the middle, rounded at the tip
            t = h / max(np.dot(tip - base, old_axis), 1e-6)
            # a cat's ear narrows straight to its point; a hare's keeps its width and rounds off at the tip
            width = 1.0 + 1.25 * min(t, 1.0)
            moved = base + R @ (old_axis * h * 2.35 + q * width)
            P[i] = P0[i] * (1 - a) + moved * a
            N[i] = (R @ N[i]) * a + N[i] * (1 - a)

    # Tail: a round white puff at the base, the cat's long tail folded into it (all of it on the tail's root).
    tail = np.isin(dominant, [f'o{k}' for k in range(1, 8)]) & (P0[:, 2] < -2.3)
    RB = 0.55
    centre = np.array([0.0, 3.3, -2.4 - RB + 0.2])
    for i in np.nonzero(tail)[0]:
        s_ = max(-(P0[i, 2] + 2.4), 0)
        phi = np.pi * min(s_ / 4.8, 1.0)
        dx, dy = P0[i, 0], P0[i, 1] - 3.12
        r0 = max(np.hypot(dx, dy), 1e-6)
        radial = np.array([dx / r0, dy / r0, 0.0])
        P[i] = centre + RB * (np.sin(phi) * radial + np.cos(phi) * np.array([0, 0, 1.0]))
        N[i] = (P[i] - centre) / RB
        set_weights(i, [('o1', 1.0)])

    # Long hind feet: the toes reach forward from the heel.
    for side in ('hidari', 'migi'):
        foot = np.isin(dominant, [f'foot_{side}', f'toe_{side}'])
        heel = P0[foot][np.argmin(P0[foot, 2])]
        P[foot, 2] = heel[2] + (P0[foot, 2] - heel[2]) * 1.7
    # Strong haunches: the hind thighs fuller, the forelegs slimmer.
    for bones, k in ((('upleg',), 1.5), (('leg',), 1.25), (('arm', 'farm'), 0.88)):
        leg_bones = [f'{b}_{s}' for b in bones for s in ('hidari', 'migi')]
        for i in np.nonzero(np.isin(dominant, leg_bones))[0]:
            same = (np.abs(P0[:, 1] - P0[i, 1]) < 0.15) & (dominant == dominant[i])
            mid = P0[same].mean(0)
            P[i, 0] = mid[0] + (P0[i, 0] - mid[0]) * k
            P[i, 2] = mid[2] + (P0[i, 2] - mid[2]) * k

    # A hare's back: the rump raised and rounded over the haunches, the belly lean.
    trunk = np.isin(dominant, ['kosibone', 'sebone1', 'sebone2']) & ~face
    z, y = P0[:, 2], P0[:, 1]
    high = smooth((y - 2.9) / 0.8)
    rump = np.interp(z, [-2.6, -1.8, -1.0, 0.0, 1.0, 2.6], [0.25, 0.42, 0.3, 0.1, 0.0, 0.0])
    low = smooth((2.5 - y) / 1.1)
    lean = np.interp(z, [-2.6, -1.2, 0.2, 1.4, 2.6], [0.05, 0.25, 0.3, 0.1, 0.0])
    P[:, 1] += np.where(trunk, rump * high + lean * low, 0)
    head = weight_of('kao') + weight_of('kuti') + weight_of('mimi_hidari') + weight_of('mimi_migi')
    neck = np.where(np.isin(dominant, ['sebone2']), smooth((z - 1.8) / 1.0) * 0.7, 0)
    lift = np.clip(np.maximum(head, neck), 0, 1)
    P += lift[:, None] * HEAD_LIFT[None, :]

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
# The hare's coat: Xiao's brushwork kept, recoloured by brightness into moonlit silver (slate shadows, a lilac
# grey, near-white), with a white puff of a tail and a gold crescent on the brow.
RAMP_L = np.array([0.0, 0.45, 0.68, 0.84, 1.0])
RAMP_C = np.array([[44, 42, 58], [104, 102, 124], [160, 158, 178], [208, 206, 222], [246, 245, 250]]) / 255.0


def lum(rgb):
    return rgb[..., 0] * 0.3 + rgb[..., 1] * 0.59 + rgb[..., 2] * 0.11


def ramp(L, shift=0.0):
    L = np.clip(L + shift, 0, 1)
    return np.stack([np.interp(L, RAMP_L, RAMP_C[:, k]) for k in range(3)], -1)


def detail(rgb, radius=2.0):
    """The fur strokes: what a small blur takes out, as brightness."""
    im = Image.fromarray((np.clip(rgb, 0, 1) * 255).astype(np.uint8))
    return lum(rgb) - lum(np.asarray(im.filter(ImageFilter.GaussianBlur(radius))) / 255.0)


def row_median(rgb):
    """Each row's typical colour, so marks across it (a cat's bands) go."""
    med = np.median(rgb, axis=1, keepdims=True)
    return np.repeat(med, rgb.shape[1], 1)


pngs = [np.asarray(Image.open(os.path.join(TEX, f'c04cat_{i}.png')).convert('RGBA')).astype(np.float64) / 255 for i in range(5)]
if not AS_CAT:
    body, face_tex, tailpaw, ears, bell = pngs
    rgb = body[..., :3]
    h = rgb.shape[0]
    legs = rgb[: h // 2]
    rgb[: h // 2] = ramp(lum(row_median(legs)) + detail(legs, 1.2) * 0.9, 0.02)
    rgb[h // 2:] = ramp(lum(rgb[h // 2:]), 0.02)
    # The tail's sheet (lower half): the puff, all near-white with its strokes; paws a soft grey.
    rgb = tailpaw[..., :3]
    th = rgb.shape[0]
    rgb[th // 2:] = ramp(0.93 + detail(rgb[th // 2:]) * 1.2)
    rgb[: th // 2] = ramp(lum(rgb[: th // 2]), 0.0)
    # Ears: a shade darker, warm pink at their inner middle, dark tips (the sheet runs base to tip downward).
    er = ears[..., :3]
    eh, ew = er.shape[:2]
    yy, xx = np.mgrid[0:eh, 0:ew] / np.array([eh, ew])[:, None, None]
    base_col = ramp(lum(er) * 0.7 + 0.28)
    pink = np.array([214, 160, 170]) / 255.0
    inner = np.clip(1 - np.hypot((xx - 0.5) / 0.22, (yy - 0.45) / 0.32), 0, 1)[..., None] * 0.55
    er[:] = base_col * (1 - inner) + pink * inner
    tips = smooth((yy - 0.86) / 0.12)[..., None] * 0.35
    er[:] = er * (1 - tips) + np.array([40, 38, 52]) / 255.0 * tips
    face_tex[..., :3] = ramp(lum(face_tex[..., :3]), 0.03)

    S = 512
    big = Image.fromarray((face_tex * 255).astype(np.uint8)).resize((S, S), Image.BICUBIC)
    # The cat's eyes and whisker marks, covered with the fur just beside them (soft-edged patches).
    mask = Image.new('L', (S, S), 0)
    md = ImageDraw.Draw(mask)
    for cx in (0.372, 0.622):
        md.ellipse([(cx - 0.095) * S, (0.447 - 0.09) * S, (cx + 0.095) * S, (0.447 + 0.09) * S], fill=255)
    md.rectangle([0.42 * S, 0.5 * S, 0.59 * S, 0.62 * S], fill=255)
    fur = big.transform((S, S), Image.AFFINE, (1, 0, 0, 0, 1, int(0.2 * S)))
    big = Image.composite(fur, big, mask.filter(ImageFilter.GaussianBlur(6)))
    draw = ImageDraw.Draw(big)
    # Big dark hare eyes set wide, each with a bright glint (the sheet is upside down: +v is up the face).
    for cx in (0.36, 0.635):
        cy, r = 0.452, 0.058
        draw.ellipse([(cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S], fill=(26, 18, 22, 255))
        r1 = r * 0.8
        draw.ellipse([(cx - r1) * S, (cy - r1) * S, (cx + r1) * S, (cy + r1) * S], fill=(92, 52, 34, 255))
        r2 = r * 0.55
        draw.ellipse([(cx - r2) * S, (cy - r2) * S, (cx + r2) * S, (cy + r2) * S], fill=(16, 10, 12, 255))
        hx, hy, hr = cx - 0.018, cy + 0.018, 0.016
        draw.ellipse([(hx - hr) * S, (hy - hr) * S, (hx + hr) * S, (hy + hr) * S], fill=(252, 250, 244, 255))
    # A small pink nose over the cat's.
    draw.ellipse([0.465 * S, 0.33 * S, 0.535 * S, 0.37 * S], fill=(206, 136, 148, 255))
    draw.ellipse([0.488 * S, 0.352 * S, 0.512 * S, 0.362 * S], fill=(236, 190, 196, 255))
    # The crescent moon on the brow, gold: a disc with a second one taken out of it.
    moon = Image.new('L', (S, S), 0)
    mdraw = ImageDraw.Draw(moon)
    mx, my, mr = 0.5 * S, 0.65 * S, 0.12 * S
    mdraw.ellipse([mx - mr, my - mr, mx + mr, my + mr], fill=255)
    mdraw.ellipse([mx - mr + 0.55 * mr, my - mr - 0.25 * mr, mx + mr + 0.55 * mr, my + mr - 0.25 * mr], fill=0)
    moon = moon.filter(ImageFilter.GaussianBlur(1.2))
    gold = Image.new('RGBA', (S, S), (238, 186, 58, 255))
    big = Image.composite(gold, big, moon)
    big = big.filter(ImageFilter.GaussianBlur(0.8))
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
# The ruff (the old collar's sheet): the coat's own colour, with a little of its fur's brushwork.
if not AS_CAT:
    coat = pngs[image_of['c04cat02']]
    fur = np.median(coat[coat[..., 3] > 0.5][:, :3], 0)
    sheet = pngs[image_of['c04cat05']]
    sheet[..., :3] = np.clip(fur * (1 + detail(sheet[..., :3], 1.5)[..., None] * 0.6), 0, 1)
    sheet[..., 3] = 1.0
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

# A hare's frame (rig_shape.py): bone lengths and a carriage of its own on Xiao's skeleton, the body
# lifted and levelled so all four paws stand on the ground; Xiao's animations come along in the .mod.gltf.
import rig_shape  # noqa: E402
RIG = None
if not AS_CAT:
    RIG = rig_shape.Rig(game, acc, lengths={'sebone2': 0.8, 'mata_hidari': 0.85, 'mata_migi': 0.85, 'arm_hidari': 0.95, 'arm_migi': 0.95, 'farm_hidari': 0.94, 'farm_migi': 0.94, 'te_hidari': 0.94, 'te_migi': 0.94, 'leg_hidari': 1.0, 'leg_migi': 1.0, 'foot_hidari': 0.95, 'foot_migi': 0.95, 'toe_hidari': 1.35, 'toe_migi': 1.35},
                         turns={k: float(v) for k, v in (kv.split('=') for kv in os.environ.get(
                             'COT_TURNS', 'kao=-30,sebone2=-4').split(',') if kv)})
    print('rig: pitch %.1f lift %.2f' % RIG.fit(P, JT, WT, names))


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

    # the preview stands as the idle's first frame (with the new frame, or Xiao's: COT_RIG=0)
    shaped = os.environ.get('COT_RIG', '1') == '1' and RIG is not None
    shown = P if skinned else RIG.posed(P, JT, WT, shaped) if RIG else P
    attrs = {'POSITION': add(shown.astype(np.float32), 5126, 'VEC3', 34962, True),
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
    small = BP * (1.0 if AS_CAT else 0.0)  # no bell on a wild hare: shrunk to a point
    if RIG is not None and not skinned:  # the bell where the posed head carries it
        W = RIG.node_world('suzu__m2', shaped)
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
        nodes, animations = RIG.gltf(add) if RIG else ([{k: v for k, v in n.items() if k in ('name', 'children', 'matrix', 'translation', 'rotation', 'scale')}
                                                         for n in game['nodes']], [])
        for node, n in zip(nodes, game['nodes']):
            if n.get('name') == 'skin':
                node.update(mesh=0, skin=0)
            if n.get('name') == 'suzu__m2':
                node.update(mesh=1)
        doc = {'scenes': [dict(game['scenes'][0])], 'nodes': nodes,
               'skins': [{'joints': skin['joints'], 'inverseBindMatrices': ibm}]}
        if animations:
            doc['animations'] = animations
    else:
        for k, m in enumerate(used):
            materials[k]['pbrMetallicRoughness']['baseColorTexture'] = {'index': image_of[mat_names[m]]}
            materials[k]['alphaMode'] = 'MASK'
        doc = {'scenes': [{'nodes': [0, 1]}], 'nodes': [{'name': 'hare', 'mesh': 0}, {'name': 'bell', 'mesh': 1}],
               'images': [{'uri': f'{NAME}_{i}.png'} for i in range(5)],
               'samplers': [{'magFilter': 9729, 'minFilter': 9729}],
               'textures': [{'source': i, 'sampler': 0} for i in range(5)]}
    doc.update(asset={'version': '2.0', 'generator': 'Companions of Terra derive_hare.py'}, scene=0,
               meshes=[{'name': 'dog', 'primitives': prims}, {'name': 'suzu__m2', 'primitives': bell_prims}], materials=materials, accessors=accs, bufferViews=views,
               buffers=[{'byteLength': len(buf), 'uri': os.path.basename(path) + '.bin'}])
    open(path + '.bin', 'wb').write(buf)
    json.dump(doc, open(path, 'w'))


write(os.path.join(OUT, f'{NAME}.mod.gltf'), True)
write(os.path.join(OUT, 'preview.gltf'), False)
print('ok')
