"""The sculpted companion as the game's model: the baked mesh (pet_bake.py lo.npz) weighed to its bones, taken back
from the idle pose it was sculpted in to Xiao's bind pose, and written as <name>.mod.gltf (+ .bin) with the frame's
rest pose and Xiao's animations (rig_shape.py), and <name>_0..4.png (0: the coat, shaded in its creases).

usage: python pet_write.py <game data> <species> <frame.json> <built dir> <out dir> <name> [variant]
Then install_dog.py <game data> <out dir> <mod folder> <name>.
"""
import json
import os
import shutil
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pet_frame  # noqa: E402
import pet_motion  # noqa: E402
import pet_shapes  # noqa: E402

DATA, SPECIES, FRAME, BUILT, OUT, NAME = sys.argv[1:7]
VARIANT = sys.argv[7] if len(sys.argv) > 7 else ''
os.makedirs(OUT, exist_ok=True)

game, blob, acc = pet_frame.load(DATA)
rig, *_ = pet_frame.rig_for(SPECIES, game, acc)
skin = game['skins'][0]
names = [game['nodes'][j]['name'] for j in skin['joints']]
pose = rig.worlds(rig.pose(True))
M = np.array([w @ np.linalg.inv(b) for w, b in zip(pose, rig.bind_world)])  # bind -> idle, a bone
J = {n: w[:3, 3] for n, w in zip(names, pose)}
X = {n: w[:3, 0] / np.linalg.norm(w[:3, 0]) for n, w in zip(names, pose)}

lo = np.load(os.path.join(BUILT, 'lo.npz'))
P, N, UV, TRI = (lo[k].astype(np.float64) for k in ('points', 'normals', 'uv', 'triangles'))
TRI = TRI.astype(np.int64)
fr = pet_shapes.Frame(FRAME)
parts = pet_shapes.parts(fr, VARIANT)
assert np.allclose([J[n] for n in names], [fr.J(n) for n in names], atol=1e-4), 'the frame and the rig disagree'

# ---- weights: each point to the bones of the shapes it lies on, the nearest bones most ------------------------
CHILD = {'sebone1': 'sebone2', 'sebone2': 'kao', 'kao': 'kuti', 'arm_hidari': 'farm_hidari', 'arm_migi': 'farm_migi',
         'farm_hidari': 'te_hidari', 'farm_migi': 'te_migi', 'upleg_hidari': 'leg_hidari', 'upleg_migi': 'leg_migi',
         'leg_hidari': 'foot_hidari', 'leg_migi': 'foot_migi', 'foot_hidari': 'toe_hidari', 'foot_migi': 'toe_migi',
         **{'o%d' % i: 'o%d' % (i + 1) for i in range(1, 7)}}


def segment(n):
    a = J[n]
    if n == 'kosibone':  # the hips: back to between the thighs
        return a, (J['upleg_hidari'] + J['upleg_migi']) / 2
    return a, J[CHILD[n]] if n in CHILD else a + X[n] * 0.35


def seg_dist(P, a, b):
    ab = b - a
    t = np.clip(((P - a) @ ab) / max(ab @ ab, 1e-9), 0, 1)
    return np.linalg.norm(P - (a + t[:, None] * ab), axis=1)


D = np.stack([p.shape.d(P) for p in parts], 1)
D[:, [p.op != 'add' for p in parts]] = 1e3
best = D.min(1, keepdims=True)
near = np.exp(-(D - best) / 0.05) * (D < best + 0.2)  # how much each shape claims a point
claim = np.zeros((len(P), len(names)))
for j, p in enumerate(parts):
    for b in p.bones:
        claim[:, names.index(b)] = np.maximum(claim[:, names.index(b)], near[:, j])
W = np.zeros_like(claim)
for k, n in enumerate(names):
    if claim[:, k].any():
        a, b = segment(n)
        W[:, k] = claim[:, k] / (seg_dist(P, a, b) + 0.08) ** 4
W /= np.maximum(W.sum(1, keepdims=True), 1e-12)
# smoothed over the surface (points that share an edge), so a joint bends in a soft curve, not a crease
weld = lo['welded'].astype(np.int64)
nw = weld.max() + 1
Ww = np.zeros((nw, W.shape[1]))
np.add.at(Ww, weld, W)
Ww /= np.bincount(weld, minlength=nw)[:, None]
E = weld[np.concatenate([TRI[:, [0, 1]], TRI[:, [1, 2]], TRI[:, [2, 0]]])]
E = np.concatenate([E, E[:, ::-1]])
deg = np.bincount(E[:, 0], minlength=nw).astype(float)
for _ in range(int(os.environ.get('COT_WEIGHT_SMOOTH', '8'))):
    S = np.zeros_like(Ww)
    np.add.at(S, E[:, 0], Ww[E[:, 1]])
    Ww = 0.5 * Ww + 0.5 * S / np.maximum(deg, 1)[:, None]
W = Ww[weld]
order = np.argsort(-W, 1)[:, :4]
WT = np.take_along_axis(W, order, 1)
WT /= WT.sum(1, keepdims=True)
WT[WT < 0.02] = 0
WT /= WT.sum(1, keepdims=True)
JT = order.astype(np.uint16)
print('weights: bones used', sorted(set(names[i] for i in np.unique(JT[WT > 0]))))

# ---- back to the bind pose ------------------------------------------------------------------------------------
Mv = np.einsum('nk,nkij->nij', WT, M[JT.astype(np.int64)])
Ph = np.c_[P, np.ones(len(P))]
Pb = np.einsum('nij,nj->ni', np.linalg.inv(Mv), Ph)[:, :3]
Nb = np.einsum('nji,nj->ni', Mv[:, :3, :3], N)  # the normal under the inverse's inverse transpose
Nb /= np.maximum(np.linalg.norm(Nb, axis=1, keepdims=True), 1e-9)
check = rig.skin(Pb, JT.astype(np.int64), WT, rig.pose(True))
assert np.abs(check - P).max() < 1e-3, np.abs(check - P).max()

# ---- the pictures: the coat, its creases shaded, a fine fur grain ------------------------------------------------
albedo = np.asarray(Image.open(os.path.join(BUILT, 'albedo.png')).convert('RGB')).astype(np.float64) / 255
ao = np.asarray(Image.open(os.path.join(BUILT, 'ao.png')).convert('L')).astype(np.float64) / 255
rng = np.random.default_rng(7)
size = albedo.shape[0]
grain = np.zeros((size, size))
for cells, amp in ((size // 4, 0.05), (size // 2, 0.035), (size, 0.025)):
    g = rng.standard_normal((cells, cells))
    grain += np.asarray(Image.fromarray(g.astype(np.float32)).resize((size, size), Image.BICUBIC)) * amp
coat = albedo * (0.5 + 0.5 * ao ** 0.9)[..., None] * (1 + grain)[..., None]
Image.fromarray((np.clip(coat, 0, 1) * 255).astype(np.uint8), 'RGB').convert('RGBA').save(os.path.join(OUT, f'{NAME}_0.png'))
tex = os.path.join(DATA, 'textures/gedit/e01/chara')
for i in range(1, 5):  # the cat's other sheets stay as they are (nothing of the new body uses them)
    shutil.copyfile(os.path.join(tex, f'c04cat_{i}.png'), os.path.join(OUT, f'{NAME}_{i}.png'))

# ---- the .mod.gltf ----------------------------------------------------------------------------------------------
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


mat_names = [m['name'] for m in game['materials']]
coat_mat = 'c04cat02'  # its picture is png 0 in the cat's texture document
assert coat_mat in mat_names
attrs = {'POSITION': add(Pb.astype(np.float32), 5126, 'VEC3', 34962, True),
         'NORMAL': add(Nb.astype(np.float32), 5126, 'VEC3', 34962),
         'TEXCOORD_0': add(UV.astype(np.float32), 5126, 'VEC2', 34962),
         'JOINTS_0': add(JT, 5123, 'VEC4', 34962),
         'WEIGHTS_0': add(WT.astype(np.float32), 5126, 'VEC4', 34962)}
prims = [{'attributes': attrs, 'indices': add(TRI.astype(np.uint32).reshape(-1), 5125, 'SCALAR', 34963), 'material': 0}]
# the bell node stays, empty: one triangle of no size (a tag on the collar is part of the body)
z = np.zeros((3, 3), np.float32)
bell = {'attributes': {'POSITION': add(z, 5126, 'VEC3', 34962, True), 'NORMAL': add(np.tile([0, 1, 0], (3, 1)).astype(np.float32), 5126, 'VEC3', 34962),
                       'TEXCOORD_0': add(np.full((3, 2), 0.5, np.float32), 5126, 'VEC2', 34962)},
        'indices': add(np.arange(3, dtype=np.uint32), 5125, 'SCALAR', 34963), 'material': 0}
a = game['accessors'][skin['inverseBindMatrices']]
bv = game['bufferViews'][a['bufferView']]
start = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
ibm = add(np.frombuffer(blob[start: start + 64 * a['count']], np.float32).reshape(-1, 16), 5126, 'MAT4')
nodes, animations = pet_motion.gltf(rig, SPECIES, add, VARIANT)  # its own motions, not the cat's (bed: lying in its bed)
for node, n in zip(nodes, game['nodes']):
    if n.get('name') == 'skin':
        node.update(mesh=0, skin=0)
    if n.get('name') == 'suzu__m2':
        node.update(mesh=1)
doc = {'asset': {'version': '2.0', 'generator': 'Companions of Terra pet_write.py'}, 'scene': 0,
       'scenes': [dict(game['scenes'][0])], 'nodes': nodes,
       'skins': [{'joints': skin['joints'], 'inverseBindMatrices': ibm}], 'animations': animations,
       'meshes': [{'name': SPECIES, 'primitives': prims}, {'name': 'suzu__m2', 'primitives': [bell]}],
       'materials': [{'name': coat_mat, 'pbrMetallicRoughness': {'metallicFactor': 0, 'roughnessFactor': 1}}],
       'accessors': accs, 'bufferViews': views,
       'buffers': [{'byteLength': len(buf), 'uri': f'{NAME}.mod.gltf.bin'}]}
open(os.path.join(OUT, f'{NAME}.mod.gltf.bin'), 'wb').write(buf)
json.dump(doc, open(os.path.join(OUT, f'{NAME}.mod.gltf'), 'w'))
print('%s: %d points, %d triangles, rig pitch %.1f lift %.2f -> %s' % (NAME, len(P), len(TRI), rig.pitch, rig.lift, OUT))
