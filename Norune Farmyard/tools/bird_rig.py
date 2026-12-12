"""A chicken's frame on the cat's skeleton (the village cat c04cat, as the Companions' pets use it): the bones keep
their names but stand where a bird's would. The engine plays a .mod.gltf's animations taking each animated bone's
offset from the mod's rest pose, so the rest pose written here shapes the bird in every motion.

    kosibone, sebone1  the body's middle (the root 'c' carries both)
    upleg/leg/foot/toe hip, knee (in the body), hock, the ball of the foot (toes run forward from it)
    arm/farm/te        the folded wing: shoulder, the wing's middle, the tips of the long feathers
    kao, kuti          the foot of the neck and the head
    o1..o7             the tail: up from the rump and arching back

Every bone keeps its turn from the cat's bind pose (only the joints move), and a motion turns bones on top of
that in the world's own axes: +x the bird's left (the cat's hidari), +y up, +z forward.

usage: python bird_rig.py <game data> <rooster|hen> <frame.json>   (the frame for bird_shapes.py; prints the joints)
"""
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
COT_TOOLS = os.path.join(os.path.dirname(os.path.dirname(HERE)), 'Companions of Terra', 'tools')
sys.path.insert(0, COT_TOOLS)
import pet_frame  # noqa: E402
import rig_shape  # noqa: E402

# Joint positions in the sculpt pose (standing), the left side; the right side mirrors x.
SKELETONS = {
    'rooster': {
        'c': (0, 3.3, 0.0), 'kosibone': (0, 3.3, 0.0), 'sebone1': (0, 3.3, 0.0), 'sebone2': (0, 3.6, 0.95),
        'upleg': (0.48, 2.85, 0.05), 'leg': (0.5, 2.4, 0.45), 'foot': (0.48, 1.42, -0.04), 'toe': (0.45, 0.22, 0.06),
        'arm': (0.9, 3.85, 0.85), 'farm': (1.02, 3.6, -0.35), 'te': (0.92, 3.4, -1.55),
        'kao': (0, 4.05, 1.5), 'kuti': (0, 5.6, 1.72),
        'o1': (0, 4.1, -1.5), 'o2': (0, 4.75, -1.85), 'o3': (0, 5.35, -2.2), 'o4': (0, 5.75, -2.6),
        'o5': (0, 5.85, -3.05), 'o6': (0, 5.6, -3.5), 'o7': (0, 5.05, -3.85),
    },
    'hen': {
        'c': (0, 2.8, 0.0), 'kosibone': (0, 2.8, 0.0), 'sebone1': (0, 2.8, 0.0), 'sebone2': (0, 3.0, 0.85),
        'upleg': (0.44, 2.4, 0.05), 'leg': (0.46, 2.0, 0.4), 'foot': (0.45, 1.18, -0.04), 'toe': (0.42, 0.2, 0.05),
        'arm': (0.86, 3.25, 0.75), 'farm': (0.97, 3.05, -0.3), 'te': (0.88, 2.95, -1.35),
        'kao': (0, 3.4, 1.32), 'kuti': (0, 4.65, 1.52),
        'o1': (0, 3.4, -1.35), 'o2': (0, 3.85, -1.62), 'o3': (0, 4.22, -1.85), 'o4': (0, 4.48, -2.05),
        'o5': (0, 4.62, -2.22), 'o6': (0, 4.66, -2.38), 'o7': (0, 4.6, -2.52),
    },
}
PAIRED = ('upleg', 'leg', 'foot', 'toe', 'arm', 'farm', 'te')


def design(kind):
    """World position of every named node of the cat's tree in the bird's sculpt pose."""
    s = SKELETONS[kind]
    out = {}
    for name, p in s.items():
        if name in PAIRED:
            out[name + '_hidari'] = np.array(p, float)
            out[name + '_migi'] = np.array(p, float) * [-1, 1, 1]
        else:
            out[name] = np.array(p, float)
    for side in ('hidari', 'migi'):  # the in-between nodes sit on the joint they lead to
        out['mata_' + side] = out['upleg_' + side]
        out['kata_' + side] = out['arm_' + side]
        out['mimi_' + side] = out['kao'] + [0.2 if side == 'hidari' else -0.2, 0.3, 0.0]  # unused: the bird has no ears
    return out


def bind_turns(rig):
    """Every node's world turn in the cat's bind pose (joints as the skin binds them, the others as they rest)."""
    skin = rig.game['skins'][0]
    ibm = rig.acc(skin['inverseBindMatrices']).reshape(-1, 4, 4).transpose(0, 2, 1)
    bind_local = {j: np.linalg.inv(m) for j, m in zip(rig.joints, ibm)}
    W = rig.worlds(rig.rest(False), list(range(len(rig.game['nodes']))), local=lambda i: bind_local.get(i))
    out = []
    for w in W:
        r = w[:3, :3] / np.linalg.norm(w[:3, :3], axis=0)
        u, _, vt = np.linalg.svd(r)
        out.append(u @ vt)
    return out


def make_rig(data, kind):
    """The cat's rig with every node moved to the bird's place. Each keeps the turn it has in the cat's bind pose
    (so the skin's bind and the bird's rest differ only by where the joints stand, and the skin blends cleanly);
    bird_motion.py turns bones on top of that."""
    game, blob, acc = pet_frame.load(data)
    rig = rig_shape.Rig(game, acc)
    want = design(kind)
    nodes = game['nodes']
    rig.bird_turns = turns = bind_turns(rig)
    world = {}

    def pos(i):  # a node's world position in the bird: its design, else its parent's (the bell, the skin node)
        if i in world:
            return world[i]
        name = nodes[i].get('name')
        if name in want:
            world[i] = want[name]
        elif i in rig.parent:
            world[i] = pos(rig.parent[i])
        else:
            world[i] = rig.worlds(rig.rest(False), [i])[0][:3, 3]
        return world[i]
    for i, n in enumerate(nodes):
        if i not in rig.parent:
            continue
        p = rig.parent[i]
        rp = turns[p]
        rig.trs[i] = [rp.T @ (pos(i) - pos(p)), rig_shape._m2q(rp.T @ turns[i]), np.ones(3)]
    top = rig.trs[0]
    rig.trs[0] = [top[0], rig_shape._m2q(turns[0]), np.ones(3)]
    names = [nodes[j]['name'] for j in rig.joints]
    return rig, game, blob, acc, names


def frame_json(rig, names, kind, path):
    worlds = rig.worlds(rig.rest(True))
    parent = {}
    for k, j in enumerate(rig.joints):
        p = rig.parent.get(j)
        while p is not None and p not in rig.joints:
            p = rig.parent.get(p)
        parent[names[k]] = names[rig.joints.index(p)] if p is not None else None
    json.dump({'species': kind, 'joints': {n: w.tolist() for n, w in zip(names, worlds)}, 'parent': parent}, open(path, 'w'))
    return worlds


def main():
    data, kind, out = sys.argv[1:4]
    rig, game, blob, acc, names = make_rig(data, kind)
    worlds = frame_json(rig, names, kind, out)
    want = design(kind)
    for n, w in zip(names, worlds):
        assert np.allclose(w[:3, 3], want[n], atol=1e-5), (n, w[:3, 3], want[n])
        assert np.allclose(w[:3, :3], rig.bird_turns[rig.joints[names.index(n)]], atol=1e-4), n
        print('  %-14s %s' % (n, np.round(w[:3, 3], 2)))
    print(kind, 'frame ->', out)


if __name__ == '__main__':
    main()
