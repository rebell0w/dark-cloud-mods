"""A companion's frame on Xiao's skeleton (rig_shape.py), for sculpt_pet.py: the rig of each species (bone lengths and
turns), fitted so the paws stand on the ground, and its joints as the idle's first frame stands them.

usage: python pet_frame.py <game data> <species> <out.json>     (species: dog, fox, hare)
The json holds every skin joint's world matrix in that pose, its parent joint, and the cat's posed points (for scale).
"""
import json
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rig_shape  # noqa: E402

# Each species' frame: lengths (factor on a bone's offset from its parent) and turns (degrees about the bone's z).
FRAMES = {
    'dog': dict(lengths={'sebone2': 0.78, 'mata_hidari': 0.8, 'mata_migi': 0.8, 'leg_hidari': 1.0, 'leg_migi': 1.0,
                         'foot_hidari': 0.98, 'foot_migi': 0.98, 'farm_hidari': 1.14, 'farm_migi': 1.14,
                         'te_hidari': 1.1, 'te_migi': 1.1},
                turns={'kao': 4, 'sebone2': -16, 'o1': 65, 'upleg_hidari': -12, 'upleg_migi': -12,
                       'leg_hidari': 12, 'leg_migi': 12},
                # the head carried up on a neck; the tail rooted on top of the croup, shorter
                shifts={'kao': (0, 0.85, 0.25), 'o1': (0, 0.8, 0.1)},
                more_lengths={'o%d' % i: 0.62 for i in range(2, 8)}),
    'fox': dict(lengths={'sebone2': 0.84, 'mata_hidari': 0.9, 'mata_migi': 0.9, 'leg_hidari': 0.98, 'leg_migi': 0.98,
                         'foot_hidari': 0.96, 'foot_migi': 0.96, 'farm_hidari': 0.98, 'farm_migi': 0.98,
                         'te_hidari': 0.96, 'te_migi': 0.96},
                turns={'kao': 0, 'sebone2': -12, 'o1': 20},
                shifts={'kao': (0, 0.6, 0.2), 'o1': (0, 0.75, 0.15)},
                more_lengths={'o%d' % i: 0.8 for i in range(2, 8)}),
    'hare': dict(lengths={'sebone2': 0.5, 'mata_hidari': 0.85, 'mata_migi': 0.85, 'arm_hidari': 0.75, 'arm_migi': 0.75,
                          'farm_hidari': 0.6, 'farm_migi': 0.6, 'te_hidari': 0.7, 'te_migi': 0.7,
                          'upleg_hidari': 0.6, 'upleg_migi': 0.6,
                          'leg_hidari': 0.85, 'leg_migi': 0.85, 'foot_hidari': 0.85, 'foot_migi': 0.85,
                          'toe_hidari': 1.35, 'toe_migi': 1.35},
                 turns={'kao': -30, 'sebone2': -4},
                 shifts={'kao': (0, 0.85, -0.7)}),  # the head sits back over the shoulders, no long neck
}


def load(data):
    src = os.path.join(data, 'gedit/e01/chara/c04cat.gltf')
    game = json.load(open(src))
    blob = open(src + '.bin', 'rb').read()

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
    return game, blob, acc


def cat_mesh(game, acc):
    """Xiao's skinned body: points, 4 strongest joints and weights a point."""
    P, JT, WT = [], [], []
    for prim in game['meshes'][1]['primitives']:
        at = prim['attributes']
        j = np.concatenate([acc(at['JOINTS_0']), acc(at['JOINTS_1'])], 1) if 'JOINTS_1' in at else acc(at['JOINTS_0'])
        w = np.concatenate([acc(at['WEIGHTS_0']), acc(at['WEIGHTS_1'])], 1) if 'WEIGHTS_1' in at else acc(at['WEIGHTS_0'])
        order = np.argsort(-w, 1)[:, :4]
        w4 = np.take_along_axis(w, order, 1)
        P.append(acc(at['POSITION']))
        JT.append(np.take_along_axis(j, order, 1))
        WT.append(w4 / np.maximum(w4.sum(1, keepdims=True), 1e-9))
    return np.concatenate(P).astype(np.float64), np.concatenate(JT).astype(np.int64), np.concatenate(WT).astype(np.float64)


def rig_for(species, game, acc):
    f = FRAMES[species]
    rig = rig_shape.Rig(game, acc, lengths={**f['lengths'], **f.get('more_lengths', {})},
                        turns={k: float(v) for k, v in f['turns'].items()}, shifts=f.get('shifts'))
    P, JT, WT = cat_mesh(game, acc)
    names = [game['nodes'][j]['name'] for j in game['skins'][0]['joints']]
    rig.fit(P, JT, WT, names)
    return rig, P, JT, WT, names


def main():
    data, species, out = sys.argv[1:4]
    game, _, acc = load(data)
    rig, P, JT, WT, names = rig_for(species, game, acc)
    pose = rig.pose(True)
    worlds = rig.worlds(pose)
    joints = rig.joints
    parent = {}
    for k, j in enumerate(joints):
        p = rig.parent.get(j)
        while p is not None and p not in joints:
            p = rig.parent.get(p)
        parent[names[k]] = names[joints.index(p)] if p is not None else None
    cat = rig.skin(P, JT, WT, pose)
    json.dump({'species': species, 'pitch': rig.pitch, 'lift': rig.lift,
               'joints': {n: w.tolist() for n, w in zip(names, worlds)}, 'parent': parent,
               'cat': cat.tolist()}, open(out, 'w'))
    lo, hi = cat.min(0), cat.max(0)
    print(species, 'pitch %.1f lift %.2f' % (rig.pitch, rig.lift), 'cat box', lo.round(2), hi.round(2))
    for n, w in zip(names, worlds):
        print('  %-14s %s parent %s' % (n, np.round(w[:3, 3], 2), parent[n]))


if __name__ == '__main__':
    main()
