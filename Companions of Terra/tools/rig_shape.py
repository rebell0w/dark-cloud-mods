"""A companion's own proportions on Xiao's skeleton: bone lengths changed in the model's rest pose and Xiao's
animations given back with it, so the dog, the hare and the fox stop moving in a cat's frame.

Xiao's animations only turn bones (and lift the root 'c'), so a bone's length is its rest offset from its parent.
The engine plays a mod's .mod.gltf animations in place of the game's, taking every bone it animates from the mod's
rest pose (mod_animation.cpp), so a rest pose here with other offsets shapes the creature in every motion. The skin
follows its bones; nothing else changes.

Used by the derive_*.py scripts that start from c04cat:
    rig = rig_shape.Rig(game, acc, lengths={'sebone2': 0.8, ...})
    rig.fit(P, JT, WT, names)            # lift and level the body so the paws stand where Xiao's do
    nodes, animations = rig.gltf(add)    # the skinned .mod.gltf's nodes and animations (add: the writer's)
    P_preview = rig.posed(P, JT, WT)     # the bind shape stood in the idle pose, for the unskinned preview
"""
import os

import numpy as np


def _q2m(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def _m2q(m):
    t = np.trace(m)
    if t > 0:
        s = np.sqrt(t + 1) * 2
        return np.array([(m[2, 1] - m[1, 2]) / s, (m[0, 2] - m[2, 0]) / s, (m[1, 0] - m[0, 1]) / s, s / 4])
    i = int(np.argmax(np.diag(m)))
    j, k = (i + 1) % 3, (i + 2) % 3
    s = np.sqrt(1 + m[i, i] - m[j, j] - m[k, k]) * 2
    q = np.zeros(4)
    q[i] = s / 4
    q[j] = (m[j, i] + m[i, j]) / s
    q[k] = (m[k, i] + m[i, k]) / s
    q[3] = (m[k, j] - m[j, k]) / s
    return q


def _qmul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return np.array([aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
                     aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz])


class Rig:
    def __init__(self, game, acc, lengths=None, lift=0.0, pitch=0.0, turns=None, shifts=None):
        """lengths: bone name -> factor on its offset from its parent; turns: bone name -> degrees about its own z
        (the bend in the body's side plane, as every bone of Xiao's points down its x), added in every motion;
        shifts: bone name -> (x, y, z) moved in the model's space as the shaped rest stands (a joint put elsewhere,
        e.g. a dog's head carried higher on its neck); pitch: degrees, + tips the nose down."""
        self.turns = {}
        for name, deg in (turns or {}).items():
            a = np.radians(deg) / 2
            self.turns[name] = np.array([0, 0, np.sin(a), np.cos(a)])
        self.game, self.acc = game, acc
        nodes = game['nodes']
        self.parent = {c: i for i, n in enumerate(nodes) for c in n.get('children', [])}
        self.trs = []
        for n in nodes:
            if 'matrix' in n:
                m = np.array(n['matrix']).reshape(4, 4).T
                s = np.linalg.norm(m[:3, :3], axis=0)
                self.trs.append([m[:3, 3].copy(), _m2q(m[:3, :3] / s), s])
            else:
                self.trs.append([np.array(n.get('translation', [0, 0, 0]), float), np.array(n.get('rotation', [0, 0, 0, 1]), float),
                                 np.array(n.get('scale', [1, 1, 1]), float)])
        self.index = {n.get('name'): i for i, n in enumerate(nodes)}
        self.lengths = dict(lengths or {})
        self.root = self.index['c']
        self.lift, self.pitch = lift, pitch
        self.shifts = {}
        if shifts:  # each shift into its parent's frame, as the shaped rest (without shifts) has it
            plain = self.worlds(self.rest(True), list(range(len(nodes))))
            for name, d in shifts.items():
                i = self.index[name]
                R = plain[self.parent[i]][:3, :3]
                self.shifts[i] = np.linalg.solve(R, np.array(d, float))
        skin = game['skins'][0]
        self.joints = skin['joints']
        # The published skin's 'inverse binds' are each bone's own bind matrix inverted (the game's .bbp, local to
        # its parent), so the bind pose chains them as the engine does (skin_replacement.cpp); a node between
        # bones (c, mata, kata) binds as it rests.
        ibm = acc(skin['inverseBindMatrices']).reshape(-1, 4, 4).transpose(0, 2, 1)
        bind_local = {j: np.linalg.inv(m) for j, m in zip(self.joints, ibm)}
        rest = self.rest(False)
        self.bind_world = self.worlds(rest, local=lambda i: bind_local.get(i))
        # the first key of each animated channel: the pose the fit is judged in (the idle's first frame)
        self.anims = []
        for a in game.get('animations', []):
            chans = []
            for c in a['channels']:
                s = a['samplers'][c['sampler']]
                chans.append((c['target']['node'], c['target']['path'], acc(s['input']).reshape(-1), acc(s['output']),
                              s.get('interpolation', 'LINEAR')))
            self.anims.append((a.get('name', ''), chans))

    def _turn(self, i, r):
        d = self.turns.get(self.game['nodes'][i].get('name'))
        return _qmul(r, d) if d is not None else r

    # ---- the rest pose ----------------------------------------------------------------------------------------
    def rest(self, shaped=True):
        out = []
        for i, (t, r, s) in enumerate(self.trs):
            t, r = t.copy(), r.copy()
            if shaped:
                t = t * self.lengths.get(self.game['nodes'][i].get('name'), 1.0) + self.shifts.get(i, 0.0)
                r = self._turn(i, r)
                if i == self.root:
                    t[1] += self.lift
                    a = np.radians(self.pitch) / 2
                    r = _qmul(np.array([np.sin(a), 0, 0, np.cos(a)]), r)
            out.append([t, r, s.copy()])
        return out

    def worlds(self, trs, nodes=None, local=lambda i: None):
        W = {}

        def world(i):
            if i not in W:
                m = local(i)
                if m is None:
                    t, r, s = trs[i]
                    m = np.eye(4)
                    m[:3, :3] = _q2m(r) * s
                    m[:3, 3] = t
                W[i] = world(self.parent[i]) @ m if i in self.parent else m
            return W[i]
        return [world(j) for j in (self.joints if nodes is None else nodes)]

    def pose(self, shaped=True, action='idle', key=0):
        """Local TRS of every node at one key of an action (its first by default), in the shaped rest or Xiao's."""
        trs = self.rest(shaped)
        for name, chans in self.anims:
            if name != action:
                continue
            for node, path, times, values, interp in chans:
                v = values[min(key, len(values) - 1) * (3 if interp == 'CUBICSPLINE' else 1) + (1 if interp == 'CUBICSPLINE' else 0)]
                if path == 'translation':
                    v = np.array(v, float)
                    if shaped and node == self.root:
                        v = v + [0, self.lift, 0]
                    trs[node][0] = v
                elif path == 'rotation':
                    r = np.array(v, float)
                    if shaped:
                        r = self._turn(node, r)
                    if shaped and node == self.root:
                        a = np.radians(self.pitch) / 2
                        r = _qmul(np.array([np.sin(a), 0, 0, np.cos(a)]), r)
                    trs[node][1] = r
        return trs

    def skin(self, P, JT, WT, trs):
        mats = np.array([w @ np.linalg.inv(b) for w, b in zip(self.worlds(trs), self.bind_world)])
        Ph = np.c_[P, np.ones(len(P))]
        out = np.zeros((len(P), 3))
        for k in range(JT.shape[1]):
            out += WT[:, k:k + 1] * np.einsum('nij,nj->ni', mats[JT[:, k]], Ph)[:, :3]
        return out

    def posed(self, P, JT, WT, shaped=True):
        """The bind shape stood as the idle's first frame has it (Xiao's bind pose is not its rest pose)."""
        return self.skin(P, JT, WT, self.pose(shaped))

    def node_world(self, name, shaped=True):
        return self.worlds(self.pose(shaped), [self.index[name]])[0]

    def fit(self, P, JT, WT, names, front=('te_hidari', 'te_migi'), hind=('toe_hidari', 'toe_migi'), level=True):
        """Lift (and, with level, tip) the body so both pairs of paws stand where Xiao's stand in the idle pose."""
        dom = np.array([names[j] for j in JT[:, 0]])
        fm, hm = np.isin(dom, front), np.isin(dom, hind)
        ref = self.skin(P, JT, WT, self.pose(False))
        want_f, want_h = ref[fm, 1].min(), ref[hm, 1].min()

        def gap(pitch):
            self.pitch, self.lift = pitch, 0.0
            q = self.skin(P, JT, WT, self.pose(True))
            return (q[fm, 1].min() - want_f) - (q[hm, 1].min() - want_h), q
        if os.environ.get('COT_RIGDEBUG'):
            for a in (-20, -10, 0, 10, 20):
                g, q = gap(a)
                print('fit debug pitch', a, 'front off %.2f hind off %.2f' % (q[fm, 1].min() - want_f, q[hm, 1].min() - want_h))
        if level:
            lo, hi = -25.0, 25.0
            for _ in range(40):  # front paws higher than they should be (gap > 0): tip the nose down
                mid = (lo + hi) / 2
                if gap(mid)[0] > 0:
                    lo = mid
                else:
                    hi = mid
            self.pitch = (lo + hi) / 2
        _, q = gap(self.pitch)
        self.lift = min(want_f - q[fm, 1].min(), want_h - q[hm, 1].min())
        return self.pitch, self.lift

    # ---- writing ------------------------------------------------------------------------------------------------
    def gltf(self, add):
        """The skinned .mod.gltf's nodes (rest pose shaped) and Xiao's animations (the root lifted and tipped)."""
        nodes = []
        for i, (n, (t, r, s)) in enumerate(zip(self.game['nodes'], self.rest(True))):
            node = {k: v for k, v in n.items() if k in ('name', 'children')}
            node.update(translation=[float(x) for x in t], rotation=[float(x) for x in r / np.linalg.norm(r)], scale=[float(x) for x in s])
            nodes.append(node)
        anims = []
        for name, chans in self.anims:
            samplers, channels = [], []
            for node, path, times, values, interp in chans:
                values = np.array(values, np.float32)
                if node == self.root and path == 'translation':
                    values = values + np.array([0, self.lift, 0], np.float32)
                if path == 'rotation' and self.game['nodes'][node].get('name') in self.turns:
                    values = np.array([self._turn(node, v) for v in values], np.float32)
                if node == self.root and path == 'rotation':
                    a = np.radians(self.pitch) / 2
                    values = np.array([_qmul(np.array([np.sin(a), 0, 0, np.cos(a)]), v) for v in values], np.float32)
                inp = add(np.array(times, np.float32), 5126, 'SCALAR', None, True)
                out = add(values, 5126, 'VEC4' if path == 'rotation' else 'VEC3')
                samplers.append({'input': inp, 'output': out, 'interpolation': interp})
                channels.append({'sampler': len(samplers) - 1, 'target': {'node': node, 'path': path}})
            anims.append({'name': name, 'samplers': samplers, 'channels': channels})
        return nodes, anims


def point_sidecar(path, alias):
    """A copied character's sidecar names its motion as the copy's (the engine matches mod animations by it)."""
    import json
    side = json.load(open(path, encoding='utf-8'))
    for a in side.get('resources', {}).get('animations', []):
        a['source'] = alias
    json.dump(side, open(path, 'w', encoding='utf-8'), ensure_ascii=False)
