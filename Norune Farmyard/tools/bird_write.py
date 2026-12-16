"""The sculpted bird as the game's model (as the Companions' pet_write.py does it for the pets): the baked mesh
(pet_bake.py lo.npz) weighed to its bones, taken back from the pose it was sculpted in to the cat's bind pose, and
written as <name>.mod.gltf (+ .bin) with the bird's rest pose and its own motions (bird_motion.py), and
<name>_0..4.png (0: the plumage, shaded in its creases; 1-4 the cat's, unused).

usage: python bird_write.py <game data> <rooster|hen> <built dir> <out dir> <name> [variant]
"""
import json
import os
import shutil
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import bird_motion  # noqa: E402
import bird_rig  # noqa: E402
import bird_shapes  # noqa: E402
from pet_shapes import Frame  # noqa: E402  (bird_rig put the Companions' tools on the path)


def main():
    DATA, KIND, BUILT, OUT, NAME = sys.argv[1:6]
    VARIANT = sys.argv[6] if len(sys.argv) > 6 else ''
    os.makedirs(OUT, exist_ok=True)
    rig, game, blob, acc, names = bird_rig.make_rig(DATA, KIND)
    skin = game['skins'][0]
    pose = rig.worlds(rig.rest(True))
    M = np.array([w @ np.linalg.inv(b) for w, b in zip(pose, rig.bind_world)])  # bind -> the sculpt pose, a bone
    J = {n: w[:3, 3] for n, w in zip(names, pose)}

    lo = np.load(os.path.join(BUILT, 'lo.npz'))
    P, N, UV, TRI = (lo[k].astype(np.float64) for k in ('points', 'normals', 'uv', 'triangles'))
    TRI = TRI.astype(np.int64)
    frame = os.path.join(BUILT, 'frame.json')
    bird_rig.frame_json(rig, names, KIND, frame)
    fr = Frame(frame)
    parts = bird_shapes.parts(fr, VARIANT)

    # ---- weights: each point to the bones of the shapes it lies on, the nearest bones most --------------------------
    CHILD = {'sebone1': 'sebone2', 'sebone2': 'kao', 'kao': 'kuti', **{f'{a}_{s}': f'{b}_{s}' for s in ('hidari', 'migi')
             for a, b in (('arm', 'farm'), ('farm', 'te'), ('upleg', 'leg'), ('leg', 'foot'), ('foot', 'toe'))},
             **{'o%d' % i: 'o%d' % (i + 1) for i in range(1, 7)}}
    LEAF = {'kuti': (0, 0.1, 0.6), 'te_hidari': (0, -0.1, -0.8), 'te_migi': (0, -0.1, -0.8), 'toe_hidari': (0, -0.1, 0.8),
            'toe_migi': (0, -0.1, 0.8), 'o7': tuple(J['o7'] - J['o6'])}

    def segment(n):
        a = J[n]
        if n == 'kosibone':  # the rump: back toward the tail's root
            return a, (a + J['o1']) / 2
        return a, J[CHILD[n]] if n in CHILD else a + np.array(LEAF.get(n, (0, 0, 0.3)))

    def seg_dist(P, a, b):
        ab = b - a
        t = np.clip(((P - a) @ ab) / max(ab @ ab, 1e-9), 0, 1)
        return np.linalg.norm(P - (a + t[:, None] * ab), axis=1)

    D = np.stack([p.shape.d(P) for p in parts], 1)
    wing = np.abs(P[:, 0]) > bird_shapes.APART - 0.1
    assert wing.any() and not np.ptp(wing[TRI].astype(int), axis=1).any(), 'the wings grew together with the body'
    P[wing, 0] -= np.sign(P[wing, 0]) * bird_shapes.APART  # home to the shoulders
    best = D.min(1, keepdims=True)
    near = np.exp(-(D - best) / 0.05) * (D < best + 0.2)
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
    weld = lo['welded'].astype(np.int64)
    nw = weld.max() + 1
    Ww = np.zeros((nw, W.shape[1]))
    np.add.at(Ww, weld, W)
    Ww /= np.bincount(weld, minlength=nw)[:, None]
    E = weld[np.concatenate([TRI[:, [0, 1]], TRI[:, [1, 2]], TRI[:, [2, 0]]])]
    E = np.concatenate([E, E[:, ::-1]])
    deg = np.bincount(E[:, 0], minlength=nw).astype(float)
    for _ in range(6):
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

    # ---- back to the bind pose ----------------------------------------------------------------------------------
    Mv = np.einsum('nk,nkij->nij', WT, M[JT.astype(np.int64)])
    Pb = np.einsum('nij,nj->ni', np.linalg.inv(Mv), np.c_[P, np.ones(len(P))])[:, :3]
    Nb = np.einsum('nji,nj->ni', Mv[:, :3, :3], N)
    Nb /= np.maximum(np.linalg.norm(Nb, axis=1, keepdims=True), 1e-9)
    check = rig.skin(Pb, JT.astype(np.int64), WT, rig.rest(True))
    assert np.abs(check - P).max() < 1e-3, np.abs(check - P).max()

    # ---- the plumage picture, shaded in its creases, a little grain ---------------------------------------------
    albedo = np.asarray(Image.open(os.path.join(BUILT, 'albedo.png')).convert('RGB')).astype(np.float64) / 255
    ao = np.asarray(Image.open(os.path.join(BUILT, 'ao.png')).convert('L')).astype(np.float64) / 255
    rng = np.random.default_rng(11)
    size = albedo.shape[0]
    grain = np.zeros((size, size))
    for cells, amp in ((size // 2, 0.025), (size, 0.02)):
        g = rng.standard_normal((cells, cells))
        grain += np.asarray(Image.fromarray(g.astype(np.float32)).resize((size, size), Image.BICUBIC)) * amp
    coat = albedo * (0.55 + 0.45 * ao ** 0.9)[..., None] * (1 + grain)[..., None]
    Image.fromarray((np.clip(coat, 0, 1) * 255).astype(np.uint8), 'RGB').convert('RGBA').save(os.path.join(OUT, f'{NAME}_0.png'))
    tex = os.path.join(DATA, 'textures/gedit/e01/chara')
    for i in range(1, 5):
        shutil.copyfile(os.path.join(tex, f'c04cat_{i}.png'), os.path.join(OUT, f'{NAME}_{i}.png'))

    # ---- the .mod.gltf -------------------------------------------------------------------------------------------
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

    coat_mat = 'c04cat02'  # its picture is png 0 in the cat's texture document
    assert coat_mat in [m['name'] for m in game['materials']]
    attrs = {'POSITION': add(Pb.astype(np.float32), 5126, 'VEC3', 34962, True),
             'NORMAL': add(Nb.astype(np.float32), 5126, 'VEC3', 34962),
             'TEXCOORD_0': add(UV.astype(np.float32), 5126, 'VEC2', 34962),
             'JOINTS_0': add(JT, 5123, 'VEC4', 34962),
             'WEIGHTS_0': add(WT.astype(np.float32), 5126, 'VEC4', 34962)}
    prims = [{'attributes': attrs, 'indices': add(TRI.astype(np.uint32).reshape(-1), 5125, 'SCALAR', 34963), 'material': 0}]
    z = np.zeros((3, 3), np.float32)
    bell = {'attributes': {'POSITION': add(z, 5126, 'VEC3', 34962, True), 'NORMAL': add(np.tile([0, 1, 0], (3, 1)).astype(np.float32), 5126, 'VEC3', 34962),
                           'TEXCOORD_0': add(np.full((3, 2), 0.5, np.float32), 5126, 'VEC2', 34962)},
            'indices': add(np.arange(3, dtype=np.uint32), 5125, 'SCALAR', 34963), 'material': 0}
    a = game['accessors'][skin['inverseBindMatrices']]
    bv = game['bufferViews'][a['bufferView']]
    start = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    ibm = add(np.frombuffer(blob[start: start + 64 * a['count']], np.float32).reshape(-1, 16), 5126, 'MAT4')
    nodes, animations = bird_motion.gltf(rig, KIND, add)
    for node, n in zip(nodes, game['nodes']):
        if n.get('name') == 'skin':
            node.update(mesh=0, skin=0)
        if n.get('name') == 'suzu__m2':
            node.update(mesh=1)
    doc = {'asset': {'version': '2.0', 'generator': 'Norune Farmyard bird_write.py'}, 'scene': 0,
           'scenes': [dict(game['scenes'][0])], 'nodes': nodes,
           'skins': [{'joints': skin['joints'], 'inverseBindMatrices': ibm}], 'animations': animations,
           'meshes': [{'name': KIND, 'primitives': prims}, {'name': 'suzu__m2', 'primitives': [bell]}],
           'materials': [{'name': coat_mat, 'pbrMetallicRoughness': {'metallicFactor': 0, 'roughnessFactor': 1}}],
           'accessors': accs, 'bufferViews': views,
           'buffers': [{'byteLength': len(buf), 'uri': f'{NAME}.mod.gltf.bin'}]}
    open(os.path.join(OUT, f'{NAME}.mod.gltf.bin'), 'wb').write(buf)
    json.dump(doc, open(os.path.join(OUT, f'{NAME}.mod.gltf'), 'w'))
    np.savez(os.path.join(OUT, 'skinned.npz'), bind=Pb, joints=JT, weights=WT, triangles=TRI, uv=UV)  # for previews
    print('%s: %d points, %d triangles -> %s' % (NAME, len(P), len(TRI), OUT))


if __name__ == '__main__':
    main()
