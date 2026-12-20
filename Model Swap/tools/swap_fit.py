"""Fits a downloaded model (read by bl_extract.py) onto any model of the game, so the game's own animations move it.

Two ways, picked by what the two models are:
- Bones: both are humanoid (the downloaded one has a skeleton whose bone names say hips, arms, legs...; the game's
  has two legs, two arms and a head, found from where its joints are). Every limb of the new body is turned and
  stretched onto the game model's limb, so each elbow, knee, shoulder and hip sits on the game's joint. A hand that
  holds the game's weapon frame is closed into a fist round its grip.
- Shape: anything else (a dragon for a bat, a car for a sword, a model with no skeleton). The new model is stood in
  the game model's place at its size, and every point bends with the game part nearest to it (its weights copied
  from the game's own mesh there).

The result goes out in one of two forms, by how the game draws the model:
- a skinned model (party members, most enemies): one bending mesh on the game's skeleton, in place of its skin;
- a model of rigid parts (some enemies, weapons, items, furniture, buildings): the new mesh cut into pieces, each
  drawn in place of the game part it lies on, so it moves as that part moves.
Every other part of the game model is hidden; cloth the game simulates (capes, scarves) is drawn clear.
"""
import json
import os
import re

import numpy as np

# ---- glTF reading ------------------------------------------------------------------------------------------------


def load_gltf(path):
    g = json.load(open(path, encoding='utf-8'))
    blob = open(os.path.join(os.path.dirname(path), g['buffers'][0]['uri']), 'rb').read() if g.get('buffers') else b''

    def acc(i):
        a = g['accessors'][i]
        v = g['bufferViews'][a['bufferView']]
        n = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}[a['type']]
        dt = {5126: np.float32, 5123: np.uint16, 5121: np.uint8, 5125: np.uint32}[a['componentType']]
        size = np.dtype(dt).itemsize * n
        stride = v.get('byteStride', 0) or size
        start = v.get('byteOffset', 0) + a.get('byteOffset', 0)
        raw = np.frombuffer(blob, np.uint8, count=stride * (a['count'] - 1) + size, offset=start)
        rows = np.lib.stride_tricks.as_strided(raw, (a['count'], size), (stride, 1))
        out = np.ascontiguousarray(rows).view(dt).reshape(a['count'], n)
        if a.get('normalized') and dt != np.float32:
            out = out.astype(np.float32) / np.iinfo(dt).max
        return out
    return g, blob, acc


def q2m(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def local(n):
    if 'matrix' in n:
        return np.array(n['matrix'], float).reshape(4, 4).T
    m = np.eye(4)
    m[:3, :3] = q2m(n.get('rotation', [0, 0, 0, 1])) * np.array(n.get('scale', [1, 1, 1]))
    m[:3, 3] = n.get('translation', [0, 0, 0])
    return m


def worlds(g):
    """Each node's matrix in the model's space as the file has it at rest (the bind pose of a skinned model: bind_pose)."""
    parent = {c: i for i, n in enumerate(g['nodes']) for c in n.get('children', [])}
    out = {}

    def w(i):
        if i not in out:
            out[i] = (w(parent[i]) if i in parent else np.eye(4)) @ local(g['nodes'][i])
        return out[i]
    return [w(i) for i in range(len(g['nodes']))], parent


def bind_pose(data, rel, skin_node, joints, ibm, W, parent, model):
    """W with this model's nodes as they stand in the bind pose, the one its skin was made in: the .bbp matrices, chained
    from the skin's parent (MotionProc2). The published nodes may rest in another pose (most villagers: arms down, their
    mesh in a T-pose). A piece hung on a joint (a hand, a face) has none there (identity or zeros): it goes along with its joint. W
    itself when the file has no .bbp for the model."""
    side = os.path.join(data, rel[:-len('.gltf')] + '.game.json')
    if not os.path.exists(side):
        return W
    side = json.load(open(side, encoding='utf-8'))
    # (a file with one model keeps these at the top)
    models = side['models'] if isinstance(side.get('models'), list) else [{'node_offset': 0, 'frames': side.get('frames', [])}]
    poses = side.get('resources', {}).get('bind_poses') or side.get('bind_poses', [])
    m = next((m for m in models if m['node_offset'] <= skin_node < m['node_offset'] + len(m['frames'])), None)
    if m is None:
        return W
    off, frames = m['node_offset'], m['frames']
    skin, top = skin_node - off, frames[skin_node - off]['parent']
    for pose in poses:
        M = [np.array(x, float).reshape(4, 4).T for x in pose['matrices']]
        if skin >= len(M) or any(not 0 <= j - off < len(M) for j in joints):
            continue
        chain = {}

        def bind(i):
            if i not in chain:
                chain[i] = np.eye(4) if i == top or i < 0 else bind(frames[i]['parent']) @ (M[i] if i < len(M) else np.eye(4))
            return chain[i]
        # a file has one .bbp a model: this model's gives the published inverse binds, as the converter first wrote
        # them (each matrix taken for a world one) or repaired (dev/fix_skin_binds.py)
        try:
            mine = any(max(np.abs(ibm[k] - np.linalg.inv(of(j - off)) @ of(skin)).max() for k, j in enumerate(joints)) < 2e-3
                       for of in (lambda i: M[i], bind))
        except np.linalg.LinAlgError:
            continue
        if mine:
            break
    else:
        return W
    out, done = list(W), {top + off} if top >= 0 else set()

    def place(i):
        if i in done or not 0 <= i - off < len(frames):
            return out[i]
        done.add(i)
        up = place(parent[i]) if i in parent else np.eye(4)
        own = i in joints or i == skin_node or i - off < len(M) and M[i - off][3, 3] and np.abs(M[i - off] - np.eye(4)).max() > 1e-5
        out[i] = up @ (M[i - off] if own else np.linalg.inv(W[parent[i]]) @ W[i] if i in parent else W[i])
        return out[i]
    for i in model:
        place(i)
    return out


def game_name(name):
    return re.sub(r'\.\d{3}$', '', name or '')


def subtree(g, roots):
    out, todo = [], list(roots)
    while todo:
        i = todo.pop()
        if i < len(g['nodes']) and i not in out:
            out.append(i)
            todo += g['nodes'][i].get('children', [])
    return out


def triangles_of(p, acc):
    ind = acc(p['indices']).reshape(-1).astype(np.int64) if 'indices' in p else \
        np.arange(acc(p['attributes']['POSITION']).shape[0])
    mode = p.get('mode', 4)
    if mode == 5:
        t = [ind[i:i + 3] if i % 2 == 0 else ind[[i + 1, i, i + 2]] for i in range(len(ind) - 2)]
        return np.array(t, np.int64).reshape(-1, 3) if t else np.zeros((0, 3), np.int64)
    if mode == 6:
        return np.array([[ind[0], ind[i], ind[i + 1]] for i in range(1, len(ind) - 1)], np.int64).reshape(-1, 3)
    if mode != 4:
        return np.zeros((0, 3), np.int64)
    return ind[:len(ind) // 3 * 3].reshape(-1, 3)


# ---- the game's model ----------------------------------------------------------------------------------------------
HELPER = re.compile(r'^(m|b|d)col\d*$|^lockon|^col_|^hit|^null\d|^dummy', re.I)


class Target:
    """One model (one scene) of a published glTF, in its bind pose."""

    def __init__(self, data, rel, scene):
        self.rel, self.scene = rel, scene
        path = os.path.join(data, rel)
        self.g, _, self.acc = load_gltf(path)
        g = self.g
        self.W, self.parent = worlds(g)
        scenes = g.get('scenes') or [{'nodes': [i for i in range(len(g['nodes'])) if i not in worlds(g)[1]]}]
        self.model = subtree(g, scenes[scene]['nodes'])
        self.names = {i: game_name(g['nodes'][i].get('name')) for i in self.model}
        self.meshes = [i for i in self.model if 'mesh' in g['nodes'][i]]
        count = lambda i: sum(self.acc(p['attributes']['POSITION']).shape[0]
                              for p in g['meshes'][g['nodes'][i]['mesh']]['primitives'] if 'POSITION' in p['attributes'])
        skinned = [i for i in self.meshes if 'skin' in g['nodes'][i]]
        self.skin_node = max(skinned, key=count) if skinned else None
        self.joints, self.ibm = [], None
        if self.skin_node is not None:
            sk = g['skins'][g['nodes'][self.skin_node]['skin']]
            self.joints = list(sk['joints'])
            self.ibm = self.acc(sk['inverseBindMatrices']).reshape(-1, 4, 4).transpose(0, 2, 1) \
                if 'inverseBindMatrices' in sk else np.array([np.eye(4)] * len(self.joints))
            self.W = bind_pose(data, rel, self.skin_node, self.joints, self.ibm, self.W, self.parent, self.model)
        self.cloth = self.cloth_frames(data)
        self._samples()
        self.main_material = self._main_material()

    def cloth_frames(self, data):
        """Names of the objects the game moves as cloth (FRAME of each .clo in the file's sidecar)."""
        side = os.path.join(data, self.rel[:-len('.gltf')] + '.game.json')
        out = set()
        if not os.path.exists(side):
            return out
        text = open(side, encoding='utf-8', errors='replace').read()
        if '.clo"' not in text:
            return out

        def walk(x):
            if isinstance(x, dict):
                if str(x.get('source', '')).endswith('.clo'):
                    for c in x.get('commands', []):
                        if c.get('command') == 'FRAME' and c.get('args'):
                            out.add(str(c['args'][0].get('value')))
                for v in x.values():
                    walk(v)
            elif isinstance(x, list):
                for v in x:
                    walk(v)
        walk(json.loads(text))
        return out & set(self.names.values())

    def _samples(self):
        """Points of the game's own meshes (in the bind pose) and, for each, the frames that move it."""
        pts, rows, frames, tris = [], [], [], []
        index = {}

        def col(node):
            if node not in index:
                index[node] = len(frames)
                frames.append(node)
            return index[node]
        g = self.g
        for i in self.meshes:
            n = g['nodes'][i]
            if self.names[i] in self.cloth:
                continue
            for p in g['meshes'][n['mesh']]['primitives']:
                if 'POSITION' not in p['attributes']:
                    continue
                P = self.acc(p['attributes']['POSITION']).astype(float)
                Pw = P @ self.W[i][:3, :3].T + self.W[i][:3, 3]
                base = sum(len(x) for x in pts)
                if 'skin' in n and 'JOINTS_0' in p['attributes'] and 'WEIGHTS_0' in p['attributes']:
                    sk = g['skins'][n['skin']]['joints']
                    J = self.acc(p['attributes']['JOINTS_0']).astype(int)
                    Wt = self.acc(p['attributes']['WEIGHTS_0']).astype(float)
                    r = [{col(sk[j]): w for j, w in zip(J[v], Wt[v]) if w > 0 and j < len(sk)} for v in range(len(P))]
                else:
                    c = col(i)
                    r = [{c: 1.0} for _ in range(len(P))]
                pts.append(Pw)
                rows += r
                tris.append(triangles_of(p, self.acc) + base)
        if not pts:
            raise SystemExit('SWAP-ERROR: this model has no mesh to replace')
        self.sample_points = np.concatenate(pts)
        self.frames = frames
        Wm = np.zeros((len(self.sample_points), len(frames)))
        for v, r in enumerate(rows):
            s = sum(r.values()) or 1.0
            for c, w in r.items():
                Wm[v, c] += w / s
        tri = np.concatenate(tris)
        tri = tri[(tri < len(self.sample_points)).all(1)]
        # triangle middles too: the game's meshes are low on points
        mid = self.sample_points[tri].mean(1)
        self.sample_points = np.concatenate([self.sample_points, mid])
        self.sample_weights = np.concatenate([Wm, Wm[tri].mean(1)])
        lo, hi = self.sample_points.min(0), self.sample_points.max(0)
        self.lo, self.hi = lo, hi
        self.ground = lo[1]

    def _main_material(self):
        """(material name, picture path relative to data) the new body is drawn with: the picture most of the
        model's points use, never one the game's cloth draws with."""
        g = self.g
        cloth = self.cloth_pictures(main=None)
        tally = {}
        for i in self.meshes:
            if self.names[i] in self.cloth:
                continue
            for p in g['meshes'][g['nodes'][i]['mesh']]['primitives']:
                if 'material' not in p or 'POSITION' not in p['attributes']:
                    continue
                m = g['materials'][p['material']]
                pic = self.picture(m)
                if pic and pic not in cloth:
                    key = (game_name(m.get('name')), pic)
                    tally[key] = tally.get(key, 0) + self.acc(p['attributes']['POSITION']).shape[0]
        return max(tally, key=tally.get) if tally else ('', None)

    def _points(self, i):
        return sum(self.acc(p['attributes']['POSITION']).shape[0]
                   for p in self.g['meshes'][self.g['nodes'][i]['mesh']]['primitives'] if 'POSITION' in p['attributes'])

    def picture(self, material):
        tex = material.get('pbrMetallicRoughness', {}).get('baseColorTexture')
        if tex is None:
            return None
        uri = self.g['images'][self.g['textures'][tex['index']]['source']].get('uri')
        return os.path.normpath(os.path.join(os.path.dirname(self.rel), uri)).replace('\\', '/') if uri else None

    def cloth_pictures(self, main=False):
        g, out = self.g, set()
        for i in self.meshes:
            if self.names[i] in self.cloth:
                for p in g['meshes'][g['nodes'][i]['mesh']]['primitives']:
                    if 'material' in p:
                        pic = self.picture(g['materials'][p['material']])
                        if pic:
                            out.add(pic)
        return out if main is None else out - {self.main_material[1]}

    def cloth_materials(self):
        """Names of the materials the game's cloth draws with (not the new body's)."""
        g, out = self.g, set()
        for i in self.meshes:
            if self.names[i] in self.cloth:
                for p in g['meshes'][g['nodes'][i]['mesh']]['primitives']:
                    if 'material' in p:
                        out.add(game_name(g['materials'][p['material']].get('name')))
        return out - {self.main_material[0]}

    def pos(self, i):
        return self.W[i][:3, 3]


# ---- which joint of the game's model is which body part (from where they are) ------------------------------------
KEYS = ['hips', 'spine', 'neck', 'head', 'l_shoulder', 'l_upper_arm', 'l_lower_arm', 'l_hand', 'r_shoulder',
        'r_upper_arm', 'r_lower_arm', 'r_hand', 'l_upper_leg', 'l_lower_leg', 'l_foot', 'l_toes', 'r_upper_leg',
        'r_lower_leg', 'r_foot', 'r_toes']
KPARENT = {'spine': 'hips', 'neck': 'spine', 'head': 'neck', 'l_shoulder': 'spine', 'l_upper_arm': 'l_shoulder',
           'l_lower_arm': 'l_upper_arm', 'l_hand': 'l_lower_arm', 'r_shoulder': 'spine', 'r_upper_arm': 'r_shoulder',
           'r_lower_arm': 'r_upper_arm', 'r_hand': 'r_lower_arm', 'l_upper_leg': 'hips', 'l_lower_leg': 'l_upper_leg',
           'l_foot': 'l_lower_leg', 'l_toes': 'l_foot', 'r_upper_leg': 'hips', 'r_lower_leg': 'r_upper_leg',
           'r_foot': 'r_lower_leg', 'r_toes': 'r_foot'}


def label(t):
    """({body part: node}, facing) for a humanoid game model (two legs to the ground, two arms, a head on top), else
    (None, 1). Joint names are read first (many of the game's rigs say l_arm, r_upleg, neck...), else the joints are
    found from where they are. facing is +1 when the model faces +z (its left at +x, as Toan), -1 when it faces -z."""
    rigid = t.skin_node is None
    F = set(t.joints) if not rigid else set(i for i in t.meshes if t.names[i] not in t.cloth)
    # the frames that carry the rigid pieces (a hand, a face): their own pivots can be anywhere
    F |= {t.parent[i] for i in t.meshes if i in t.parent and t.parent[i] in t.model and t.names[i] not in t.cloth}
    F = {i for i in F if not HELPER.match(t.names[i]) and np.linalg.norm(t.pos(i)) > 1e-4}
    if len(F) < 8:
        return None, 1
    up = {}
    for i in F:
        p = t.parent.get(i)
        while p is not None and p not in F:
            p = t.parent.get(p)
        up[i] = p
    order = sorted(F, key=list(t.model).index)
    lab = None
    hb = humanoid([t.names[i] for i in order], [order.index(up[i]) if up[i] is not None else -1 for i in order],
                  head_optional=True)
    named = bool(hb)
    if hb:
        lab = {k: order[v] for k, v in hb.items() if isinstance(v, int)}
        for k in KEYS:
            if k not in lab:
                lab[k] = lab[{'neck': 'head'}.get(k, KPARENT[k])] if k != 'neck' else lab['head']
    else:
        lab = geometric(t, F, up)
    if lab is None:
        return None, 1
    # which way it faces: named sides say it (left at +x: facing +z); found ones by the toes pointing forward
    P = t.pos
    if named:
        face = 1 if P(lab['l_upper_arm'])[0] - P(lab['r_upper_arm'])[0] >= 0 else -1
    else:
        fwd = sum(P(lab[s + '_toes'])[2] - P(lab[s + '_foot'])[2] for s in 'lr')
        face = -1 if fwd < -1e-3 else 1
        if face < 0:  # the side found at +x is its right
            lab = {(('r' if k[0] == 'l' else 'l') + k[1:]) if k[:2] in ('l_', 'r_') else k: v for k, v in lab.items()}
    h = lambda i: P(i)[1] - t.ground
    if not (h(lab['l_upper_arm']) > h(lab['hips']) and h(lab['r_upper_arm']) > h(lab['hips'])):
        return None, 1
    if len(set(lab[s + p] for s in 'lr' for p in ('_upper_arm', '_lower_arm', '_hand', '_upper_leg', '_lower_leg'))) < 10:
        return None, 1
    return lab, face


def geometric(t, F, up):
    """{body part: node} from where the joints are: the lowest frame on each side is a foot, the hips are where the
    two legs meet, the head is the highest frame above them, an arm is the longest branch off the way up."""
    kids = {}
    for i, p in up.items():
        kids.setdefault(p, []).append(i)

    def chain_up(i):
        out = [i]
        while up.get(out[-1]) is not None:
            out.append(up[out[-1]])
        return out
    H = t.hi[1] - t.ground
    Wd = max(t.hi[0] - t.lo[0], 1e-6)
    P = {i: t.pos(i) for i in F}
    h = lambda i: P[i][1] - t.ground
    mid_x = (t.lo[0] + t.hi[0]) / 2
    feet = {}
    for sd, sign in (('l', 1), ('r', -1)):
        low = [i for i in F if h(i) < 0.22 * H and sign * (P[i][0] - mid_x) > 0.02 * Wd]
        if not low:
            return None
        feet[sd] = max(low, key=lambda i: (len(chain_up(i)), -h(i)))
    cl, cr = chain_up(feet['l']), chain_up(feet['r'])
    common = [i for i in cl if i in cr]
    if common:
        hips = common[0]
    else:  # legs hung from the root on their own (Goro): the hips are the frame between their tops
        m = (P[cl[-1]] + P[cr[-1]]) / 2
        others = [i for i in F if i not in cl and i not in cr and h(i) > 0.2 * H]
        if not others:
            return None
        hips = min(others, key=lambda i: np.linalg.norm(P[i] - m))
        cl, cr = cl + [hips], cr + [hips]
    if h(hips) < 0.2 * H:
        return None
    lab = {'hips': hips}

    def dedupe(ch):
        out = []
        for i in ch:
            if not out or np.linalg.norm(P[i] - P[out[-1]]) > 0.02 * H:
                out.append(i)
        return out
    for sd, ch in (('l', cl), ('r', cr)):
        leg = dedupe(list(reversed(ch[:ch.index(hips)])))  # hip joint .. toe
        if len(leg) < 3:
            return None
        top = leg[0]
        above = [i for i in leg if h(i) > 0.045 * H]
        ankle = above[-1] if len(above) >= 3 else leg[-2] if len(leg) >= 4 else leg[-1]
        between = leg[1:leg.index(ankle)]
        if not between:
            return None
        mid = (h(top) + h(ankle)) / 2
        knee = min(between, key=lambda i: abs(h(i) - mid))
        lab[sd + '_upper_leg'], lab[sd + '_lower_leg'], lab[sd + '_foot'] = top, knee, ankle
        rest = leg[leg.index(ankle) + 1:]
        lab[sd + '_toes'] = rest[0] if rest else ankle
    legs = set(cl[:cl.index(hips)]) | set(cr[:cr.index(hips)])
    above_hips = [i for i in F if hips in chain_up(i)[1:] and i not in legs]
    middle = [i for i in above_hips if abs(P[i][0] - P[hips][0]) < 0.18 * Wd and h(i) > h(hips)]
    if not middle:
        return None
    top = max(middle, key=h)
    spine = list(reversed(chain_up(top)))
    spine = spine[spine.index(hips):]
    arms = {}
    for sd, sign in (('l', 1), ('r', -1)):
        best = None
        for i in above_hips:
            if i in spine or sign * (P[i][0] - P[hips][0]) < 0.08 * Wd:
                continue
            ch = chain_up(i)
            branch = next((j for j in ch if j in spine), None)
            if branch is None or branch == hips:
                continue
            path = list(reversed(ch[:ch.index(branch)]))
            length = sum(np.linalg.norm(P[a] - P[b]) for a, b in zip([branch] + path, path))
            if best is None or length > best[0]:
                best = (length, branch, path)
        if best is None or best[0] < 0.2 * H:
            return None
        arms[sd] = best
    for sd, (_, branch, path) in arms.items():
        path = dedupe(path)
        if len(path) < 3:
            return None
        seg = [np.linalg.norm(P[b] - P[a]) for a, b in zip(path, path[1:])]
        # upper arm and forearm: the two longest bones in a row, of like length
        # (the shoulder joint stands out from the body's middle: a collarbone starts at it)
        ok = [k for k in range(len(seg) - 1) if abs(P[path[k]][0] - P[hips][0]) > 0.06 * Wd] or list(range(len(seg) - 1))
        k = max(ok, key=lambda k: (seg[k] + seg[k + 1]) * (0.5 + min(seg[k], seg[k + 1]) / max(seg[k], seg[k + 1], 1e-9)))
        lab[sd + '_upper_arm'], lab[sd + '_lower_arm'], lab[sd + '_hand'] = path[k], path[k + 1], path[k + 2]
        lab[sd + '_shoulder'] = path[k - 1] if k >= 1 else branch
    branch = arms['l'][1] if spine.index(arms['l'][1]) >= spine.index(arms['r'][1]) else arms['r'][1]
    below = spine[1:spine.index(branch) + 1]
    lab['spine'] = below[0] if below else hips
    over = dedupe(spine[spine.index(branch) + 1:])
    if not over:
        lab['neck'] = lab['head'] = branch
    else:
        lab['neck'] = over[0]
        lab['head'] = over[1] if len(over) > 1 else over[0]
    return lab


# ---- which bone of the downloaded model is which body part (from its name) ------------------------------------------
FINGERS = ('thumb', 'index', 'middle', 'ring', 'pinky')
JUNK = {'mixamorig', 'mixamorig1', 'mixamorig2', 'j', 'bip', 'bip01', 'bip001', 'c', 'def', 'org', 'mch', 'cc',
        'base', 'b', 'armature', 'valvebiped', 'character', 'rig', 'bone', 'l', 'r', 'left', 'right', 'jnt', 'mixamo'}
BAD = ('twist', 'roll', 'helper', 'corrective', 'share', 'adjust', 'null', 'nub', 'end', 'tip', 'top', 'dummy',
       'socket', 'weapon', 'prop', 'attach', 'metacarpal', 'carpal', 'pole', 'target', 'ik', 'ctrl', 'control')


def tokens(name):
    n = re.sub(r'^.*[:|]', '', name)
    n = re.sub(r'([a-z0-9])([A-Z])', r'\1 \2', n)
    n = re.sub(r'([a-zA-Z])(\d)', r'\1 \2', n)
    return [t for t in re.split(r'[^a-z0-9]+', n.lower()) if t]


def classify(name):
    """(part, side, finger) of a bone name, or None. Mixamo, VRoid/VRM, Unity, Unreal, Rigify, 3ds Max Biped..."""
    t = tokens(name)
    side = 'l' if ('left' in t or 'l' in t) else 'r' if ('right' in t or 'r' in t) else ''
    rest = [x for x in t if x not in JUNK]
    k = ''.join(rest)
    if not k or any(b in k for b in BAD):
        return None
    m = re.search(r'(thumb|index|middle|ring|pinky|little|finger)(\d*)', k)
    if m:
        f = m.group(1)
        if f == 'little':
            f = 'pinky'
        if f == 'finger':  # Biped: Finger0 thumb ... Finger4 pinky, Finger01 its second joint
            if not m.group(2):
                return None
            f = FINGERS[min(int(m.group(2)[0]), 4)]
        return ('finger', side, f) if side else None
    # (the game's own rigs too: farm forearm, srd/sdr shoulder, momo thigh, sune shin, tsumasaki toes)
    for part, words in (('toes', ('toe', 'ball', 'tsumasaki')), ('foot', ('foot', 'feet', 'ankle')),
                        ('upper_leg', ('upleg', 'upperleg', 'thigh', 'momo')),
                        ('lower_leg', ('calf', 'shin', 'lowerleg', 'knee', 'leg', 'sune')),
                        ('lower_arm', ('forearm', 'lowerarm', 'elbow', 'farm', 'arm2')),
                        ('upper_arm', ('upperarm', 'uparm', 'arm')),
                        ('shoulder', ('shoulder', 'clavicle', 'collar', 'srd', 'sdr')),
                        ('hand', ('hand', 'wrist', 'palm'))):
        if any(w in k for w in words):
            return (part, side, '') if side else None
    for part, words in (('hips', ('hips', 'pelvis', 'hip', 'kotsuban', 'kosi')), ('neck', ('neck',)), ('head', ('head', 'face')),
                        ('spine', ('spine', 'chest', 'torso', 'abdomen', 'body'))):
        if any(w in k for w in words) and not side and not k.startswith(('null', 'cube', 'obj')):
            return (part, '', '')
    return None


def humanoid(names, parents, head_optional=False):
    """{body part: bone} of a skeleton by its bone names, or None when it isn't a humanoid I can read."""
    if not names:
        return None
    depth = []
    for i in range(len(names)):
        d, p = 0, parents[i]
        while p >= 0:
            d, p = d + 1, parents[p]
        depth.append(d)

    def ancestors(i):
        p = parents[i]
        while p >= 0:
            yield p
            p = parents[p]
    found, fingers = {}, {}
    for i, n in enumerate(names):
        c = classify(n)
        if not c:
            continue
        part, side, f = c
        if part == 'finger':
            fingers.setdefault(side + '_' + f, []).append(i)
            continue
        key = (side + '_' + part) if side else part
        if key not in found or depth[i] < depth[found[key]]:
            found[key] = i
    if 'hips' not in found and 'l_upper_leg' in found:
        found['hips'] = parents[found['l_upper_leg']]
    spines = sorted((i for i, n in enumerate(names) if (classify(n) or ('',))[0] == 'spine'), key=lambda i: depth[i])
    if 'hips' in found:
        below = [i for i in spines if found['hips'] in ancestors(i)]
        if below:
            found['spine'] = below[0]
        elif spines and max(depth) == 0:  # parts side by side under one root (the game's rigid monsters)
            found['spine'] = spines[0]
    if head_optional and 'head' not in found and 'neck' in found:
        found['head'] = found['neck']
    need = ['hips', 'spine', 'head'] + [s + '_' + p for s in 'lr' for p in
                                        ('upper_arm', 'lower_arm', 'hand', 'upper_leg', 'lower_leg', 'foot')]
    if any(k not in found for k in need):
        return None
    for key, idx in fingers.items():  # three joints of each finger, knuckle first, under its hand
        hand = found[key[0] + '_hand']
        chain = sorted((i for i in idx if hand in ancestors(i)), key=lambda i: depth[i])[:3]
        if len(chain) == 3:
            found[key] = chain
    return found


# ---- geometry ------------------------------------------------------------------------------------------------------
def unit(v):
    return v / max(np.linalg.norm(v), 1e-12)


def unit_rows(v):
    return v / np.maximum(np.linalg.norm(v, axis=1, keepdims=True), 1e-12)


def frame(d, s):
    """Columns: d, s made square to d, and their cross."""
    d = unit(d)
    s = unit(s - (s @ d) * d)
    return np.stack([d, s, np.cross(d, s)], 1)


def affine(M, t):
    A = np.eye(4)
    A[:3, :3] = M
    A[:3, 3] = t
    return A


def align(hs, cs, ht, ct, stretch=True):
    """The bone from hs to cs laid along the target's from ht to ct (twist kept: the body's forward stays forward)."""
    ds, dt = cs - hs, ct - ht
    fwd = np.array([0, 0, 1.0])
    side = lambda d: fwd if abs(unit(d) @ fwd) < 0.9 else np.array([0, 1.0, 0])
    R = frame(dt, side(dt)) @ frame(ds, side(ds)).T
    k = np.linalg.norm(dt) / max(np.linalg.norm(ds), 1e-9) if stretch else 1.0
    u = unit(ds)
    M = R @ (np.eye(3) + (k - 1) * np.outer(u, u))
    return affine(M, ht - M @ hs)


def rot_about(axis, point, deg):
    a = np.radians(deg)
    u = unit(axis)
    K = np.array([[0, -u[2], u[1]], [u[2], 0, -u[0]], [-u[1], u[0], 0]])
    R = np.eye(3) + np.sin(a) * K + (1 - np.cos(a)) * K @ K
    return affine(R, point - R @ point)


def circle_centre(pts, axis):
    """Centre of the circle through a curled finger's joints, seen along axis (least squares), at their mean."""
    a = unit(axis)
    u = unit(np.cross(a, [0, 1, 0]) if abs(a[1]) < 0.9 else np.cross(a, [1, 0, 0]))
    v = np.cross(a, u)
    m = np.mean(pts, 0)
    xy = np.array([[(p - m) @ u, (p - m) @ v] for p in pts])
    M = np.c_[2 * xy, np.ones(len(xy))]
    cx, cy, _ = np.linalg.lstsq(M, (xy ** 2).sum(1), rcond=None)[0]
    return m + cx * u + cy * v


# ---- fitting by bones -------------------------------------------------------------------------------------------
GRIP_R = 0.25 / 14.0  # a weapon handle's radius, as a share of the body's height (Toan: 0.25 of 14)
# degrees each finger joint turns, knuckle to tip: a fist round the weapon (grip), a relaxed hand (rest)
CURL = {'grip': {'thumb': (25, 35, 30), 'index': (80, 95, 60), 'middle': (85, 100, 65), 'ring': (88, 100, 65),
                 'pinky': (90, 100, 65)},
        'rest': {'thumb': (10, 15, 10), 'index': (30, 40, 25), 'middle': (35, 45, 25), 'ring': (38, 45, 25),
                 'pinky': (40, 45, 25)}}


def weapon_frame(t, lab):
    """(side of the hand that holds the game's weapon, its frame's world matrix) or (None, None)."""
    for i in t.model:
        if t.names[i] != 'weapon':
            continue
        anc, p = [], t.parent.get(i)
        while p is not None:
            anc.append(p)
            p = t.parent.get(p)
        for sd in 'lr':
            if lab[sd + '_hand'] in anc or lab[sd + '_lower_arm'] in anc:
                return sd, t.W[i]
    return None, None


def spread(WJ, cols, Pf, lab, T, covered, report):
    """Target joints the downloaded model has no bone for (a collarbone, a neck, toes): the points its nearest covered
    joint above holds are shared out with them by how close each point is to each one's bone, so they bend there too."""
    kid = {}
    for k, p in KPARENT.items():
        kid.setdefault(p, k)
    tip = {}
    for k in KEYS:
        c = {'hips': 'spine', 'spine': 'neck', 'neck': 'head'}.get(k) or kid.get(k)
        tip[k] = T[c] if c and np.linalg.norm(T[c] - T[k]) > 1e-6 else T[k] + 0.5 * (T[k] - T[KPARENT.get(k, k)])
    sigma = 0.1 * np.linalg.norm(T['neck'] - T['hips'])
    groups = {}
    for k in KEYS:
        if k in covered or lab[k] == lab[KPARENT.get(k, k)] and k != 'hips':
            continue
        d = k
        while d not in covered and d in KPARENT:
            d = KPARENT[d]
        groups.setdefault(d, [d]).append(k)
    for donor, members in groups.items():
        c0 = cols[lab[donor]]
        rows = WJ[:, c0] > 0
        dist = []
        for k in members:
            a, b = T[k], tip[k]
            ab = b - a
            tt = np.clip((Pf[rows] - a) @ ab / max(ab @ ab, 1e-12), 0, 1)
            dist.append(np.linalg.norm(Pf[rows] - a - tt[:, None] * ab, axis=1))
        dist = np.array(dist)
        f = np.exp(-(dist - dist.min(0)) / max(sigma, 1e-9))
        f /= f.sum(0)
        w = WJ[rows, c0].copy()
        WJ[rows, c0] = 0
        for k, fk in zip(members, f):
            WJ[rows, cols[lab[k]]] += w * fk
    report['shared'] = ', '.join(sorted(m for g in groups.values() for m in g[1:])) or 'none'


def fit_bones(src, meta, t, lab, hb, face=1):
    """The downloaded humanoid fitted limb by limb onto the game's: points (bind pose, model space), normals, and
    weights over the game's frames ({node: column})."""
    names, parents = meta['bones'], meta['parents']
    heads, tails = src['heads'].astype(float), src['tails'].astype(float)
    P, N, W = src['points'].astype(float), src['normals'].astype(float), src['weights'].astype(float)
    T = {k: t.pos(lab[k]) for k in KEYS}
    H = t.hi[1] - t.ground
    wside, WF = weapon_frame(t, lab)

    # ---- the whole model into the target's space: its left +x, up +y, forward +z; feet on the target's ground;
    # shoulders at its height. Above the shoulders it keeps its own proportions.
    top = 'neck' if 'neck' in hb else 'head'
    shoulders = lambda h: (h[hb['l_upper_arm']] + h[hb['r_upper_arm']]) / 2
    lr = heads[hb['l_upper_arm']] + heads[hb['l_upper_leg']] - heads[hb['r_upper_arm']] - heads[hb['r_upper_leg']]
    upv = heads[hb[top]] - heads[hb['hips']]
    x = unit(lr)
    y = unit(upv - (upv @ x) * x)
    R0 = np.stack([x, y, np.cross(x, y)])
    ground = (P @ y).min()
    T_sh = (T['l_upper_arm'] + T['r_upper_arm']) / 2
    s = (T_sh[1] - t.ground) / max(shoulders(heads) @ y - ground, 1e-9)
    o = heads[hb['hips']] - y * (heads[hb['hips']] @ y - ground)

    B = np.diag([face, 1.0, face])  # a model facing -z: turned round

    def G(p):
        return s * (p - o) @ R0.T @ B.T + np.array([T['hips'][0], t.ground, T['hips'][2]])
    P, heads, tails = G(P), G(heads), G(tails)
    N = N @ R0.T @ B.T
    Hs = lambda k: heads[hb[k]]

    A = {}  # body part -> affine taking the model's points (as placed above) onto the target's bind pose
    A['hips'] = A['spine'] = align(Hs('hips'), shoulders(heads), T['hips'], T_sh)
    M = align(Hs('hips'), shoulders(heads), T['hips'], T_sh, stretch=False)[:3, :3]
    A['head'] = affine(M, (A['spine'] @ np.r_[Hs(top), 1])[:3] - M @ Hs(top))
    if top == 'neck':
        A['neck'] = A['head']
    report, bends = {}, {}
    for sd in 'lr':
        k = sd + '_'
        if k + 'shoulder' in hb:
            A[k + 'shoulder'] = align(Hs(k + 'shoulder'), Hs(k + 'upper_arm'), T[k + 'shoulder'], T[k + 'upper_arm']) \
                if np.linalg.norm(T[k + 'upper_arm'] - T[k + 'shoulder']) > 1e-6 else A['spine']
        A[k + 'upper_arm'] = align(Hs(k + 'upper_arm'), Hs(k + 'lower_arm'), T[k + 'upper_arm'], T[k + 'lower_arm'])
        A[k + 'upper_leg'] = align(Hs(k + 'upper_leg'), Hs(k + 'lower_leg'), T[k + 'upper_leg'], T[k + 'lower_leg'])
        A[k + 'lower_leg'] = align(Hs(k + 'lower_leg'), Hs(k + 'foot'), T[k + 'lower_leg'], T[k + 'foot'])
        # feet: their own shape, upright, scaled so the sole is on the ground under the target's ankle
        sf = float(np.clip((T[k + 'foot'][1] - t.ground) / max(Hs(k + 'foot')[1] - t.ground, 1e-6), 0.6, 1.8))
        A[k + 'foot'] = affine(np.eye(3) * sf, T[k + 'foot'] - sf * Hs(k + 'foot'))
        A[k + 'toes'] = A[k + 'foot']

        # ---- the hand: along the forearm, onto the target's wrist; round the weapon's grip if it holds one -------
        wrist = Hs(k + 'hand')
        fing = {f: hb[k + f] for f in FINGERS if k + f in hb}
        d_s = heads[fing['middle'][0]] - wrist if 'middle' in fing else tails[hb[k + 'hand']] - wrist
        palm_len = np.linalg.norm(d_s)
        if 'index' in fing and ('pinky' in fing or 'ring' in fing):
            across = heads[fing['index'][0]] - heads[fing.get('pinky', fing.get('ring'))[0]]
            c = np.cross(unit(d_s), across)
            n_s = c if sd == 'l' else -c
        elif abs(unit(d_s)[1]) > 0.7:  # hanging arm without fingers: the palm faces the thigh
            n_s = np.array([-face if sd == 'l' else face, 0, 0.0])
        else:
            n_s = np.array([0, -1.0, 0])
        wrist_t = T[k + 'hand']
        d_t = unit(T[k + 'hand'] - T[k + 'lower_arm'])
        mirror = np.array([-1.0, 1, 1])
        if WF is not None:
            grip_o = WF[:3, 3] if sd == wside else (WF[:3, 3] - T['hips']) * mirror + T['hips']
            axes = [unit(WF[:3, a]) for a in (2, 0, 1)]
            grip_a = min(axes, key=lambda a: abs(a @ d_t) - (0.05 if a is axes[0] else 0))  # Toan's: its z
            if sd != wside:
                grip_a = unit(grip_a * mirror)
            n_t = unit((grip_o - wrist_t) - ((grip_o - wrist_t) @ d_t) * d_t)
            if np.linalg.norm((grip_o - wrist_t) - ((grip_o - wrist_t) @ d_t) * d_t) < 1e-6:
                n_t = unit(np.cross(d_t, grip_a))
        else:  # nothing to hold: palm down (arms out) or in (arms down)
            n_t = np.array([0, -1.0, 0]) if abs(d_t[1]) < 0.7 else np.array([-face if sd == 'l' else face, 0, 0.0])
            n_t = unit(n_t - (n_t @ d_t) * d_t)
            grip_a = unit(np.cross(d_t, n_t))
            grip_o = None
        Rh = frame(d_t, n_t) @ frame(d_s, n_s).T
        A0 = affine(Rh, wrist_t - Rh @ wrist)
        style = 'grip' if (WF is not None and sd == wside) else 'rest'
        hole = []
        for f, chain in fing.items():
            pts = [(A0 @ np.r_[p, 1])[:3] for p in [heads[i] for i in chain] + [tails[chain[-1]]]]
            Fk = [A0.copy() for _ in chain]
            for j in range(3):
                seg = pts[j + 1] - pts[j]
                sign = 1.0 if np.cross(grip_a, seg) @ n_t > 0 else -1.0
                Q = rot_about(grip_a * sign, pts[j], CURL[style][f][j])
                for m in range(j + 1, 4):
                    pts[m] = (Q @ np.r_[pts[m], 1])[:3]
                for m in range(j, 3):
                    Fk[m] = Q @ Fk[m]
            if f in ('index', 'middle', 'ring'):
                hole.append(circle_centre(pts, grip_a))
            A[('fist', chain[0])] = (chain, Fk)
        if not fing and style == 'grip':  # no finger bones: the hand mesh itself is bent shut round the grip
            hv = W[:, hb[k + 'hand']] > 0.5
            ph = P[hv] @ A0[:3, :3].T + A0[:3, 3] if hv.any() else np.array([wrist_t + d_t * palm_len])
            L = max(np.percentile((ph - wrist_t) @ d_t, 98), 1e-6)
            half = np.percentile(np.abs((ph - wrist_t) @ n_t), 90)
            k0 = 0.45 * L
            rc = half + GRIP_R * H
            bends[sd] = [k0, rc, 3.3, d_t, n_t, wrist_t, hb[k + 'hand']]
            hole.append(wrist_t + d_t * k0 + n_t * rc)
        if style == 'grip':  # the fist's hole (else a palm's width below the palm) onto the grip line
            c = np.mean(hole, 0) if hole else wrist_t + d_t * 0.55 * palm_len + n_t * (0.25 * palm_len + GRIP_R * H)
            v = c - grip_o
            delta = -(v - (v @ grip_a) * grip_a)
        else:
            delta = np.zeros(3)
        move = affine(np.eye(3), delta)
        A[k + 'hand'] = move @ A0
        for chain, Fk in [A.pop(key) for key in [x for x in A if isinstance(x, tuple) and x[0] == 'fist']]:
            for i, F in zip(chain, Fk):
                A[('bone', i)] = move @ F
        if sd in bends:
            bends[sd][5] = wrist_t + delta
        A[k + 'lower_arm'] = align(Hs(k + 'lower_arm'), wrist, T[k + 'lower_arm'], wrist_t + delta)
        report[sd] = ('holds the weapon, wrist %.2f off' % np.linalg.norm(delta)) if style == 'grip' else 'at rest'

    # every bone: its own body part's fit, else the nearest fitted bone above it
    part_of = {idx: key for key, idx in hb.items() if isinstance(idx, int)}
    bone_A, bone_key = [], []
    for i in range(len(names)):
        j = i
        while j >= 0 and ('bone', j) not in A and j not in part_of:
            j = parents[j]
        if j < 0:
            bone_A.append(A['hips'])
            bone_key.append('hips')
        elif ('bone', j) in A:  # a finger: carried by its hand
            bone_A.append(A[('bone', j)])
            bone_key.append(next(k[0] for k, v in hb.items() if isinstance(v, list) and j in v) + '_hand')
        else:
            bone_A.append(A[part_of[j]])
            bone_key.append(part_of[j])
    bone_A = np.array(bone_A)

    loose = W.sum(1) <= 1e-6  # points no bone holds: the nearest bone's
    if loose.any():
        segs = [(heads[i], tails[i]) for i in range(len(names))]
        for v in np.where(loose)[0]:
            p = P[v]
            dist = []
            for a, b in segs:
                ab = b - a
                tt = np.clip((p - a) @ ab / max(ab @ ab, 1e-12), 0, 1)
                dist.append(np.linalg.norm(p - a - tt * ab))
            W[v, int(np.argmin(dist))] = 1.0
    W /= W.sum(1, keepdims=True)

    Ph = np.c_[P, np.ones(len(P))]
    Pf = np.zeros_like(P)
    Nf = np.zeros_like(N)
    for i in np.where(W.sum(0) > 0)[0]:
        w = W[:, i:i + 1]
        Pf += w * (Ph @ bone_A[i].T)[:, :3]
        Nf += w * (N @ np.linalg.inv(bone_A[i][:3, :3]))
    Nf = unit_rows(Nf)

    for k0, rc, cap, d, n, wrist, hand in bends.values():  # fingerless fist: past the knuckles, wrapped round the grip
        ax = unit(np.cross(d, n))
        C = wrist + d * k0 + n * rc
        tt = (Pf - wrist) @ d
        rows = np.where((tt > k0) & (W[:, hand] > 0))[0]
        th = np.clip((tt[rows] - k0) / rc, 0, cap)[:, None]
        v = Pf[rows] - d * (tt[rows] - k0)[:, None] - C
        rot = lambda v: v * np.cos(th) + np.cross(ax, v) * np.sin(th) + np.outer(v @ ax, ax) * (1 - np.cos(th))
        w = W[rows, hand][:, None]
        Pf[rows] += w * (C + rot(v) - Pf[rows])
        Nf[rows] = unit_rows(Nf[rows] + w * (rot(Nf[rows]) - Nf[rows]))

    frames = sorted(set(lab.values()), key=list(t.model).index)
    cols = {f: c for c, f in enumerate(frames)}
    WJ = np.zeros((len(P), len(frames)))
    for i, key in enumerate(bone_key):
        WJ[:, cols[lab[key]]] += W[:, i]
    spread(WJ, cols, Pf, lab, T, {k for k, v in hb.items() if isinstance(v, int) and k in KEYS}, report)
    report['scale'] = s
    return Pf, Nf, frames, WJ, report


# ---- fitting by shape --------------------------------------------------------------------------------------------
BLENDER_TO_GAME = np.array([[1.0, 0, 0], [0, 0, 1], [0, -1, 0]])  # Blender: z up, a character facing -y


def fit_shape(src, t, turn=0.0, size=1.0, long_axis=False):
    """The downloaded model stood where the game's is, at its size: upright, facing the same way, feet on its ground
    (a weapon or item: its longest side along the game model's longest side)."""
    P = src['points'].astype(float) @ BLENDER_TO_GAME.T
    N = src['normals'].astype(float) @ BLENDER_TO_GAME.T
    R = rot_about([0, 1, 0], np.zeros(3), turn)[:3, :3]
    P, N = P @ R.T, N @ R.T
    ext_t = t.hi - t.lo
    if long_axis:
        a_s, a_t = int(np.argmax(np.ptp(P, 0))), int(np.argmax(ext_t))
        if a_s != a_t:
            perm = np.eye(3)
            perm[[a_s, a_t]] = perm[[a_t, a_s]]
            if np.linalg.det(perm) < 0:
                perm[3 - a_s - a_t] *= -1
            P, N = P @ perm.T, N @ perm.T
        s = ext_t.max() / max(np.ptp(P, 0).max(), 1e-9)
    else:
        s = ext_t[1] / max(np.ptp(P[:, 1]), 1e-9)
        # far wider (arms out may be) or longer (a dog's body under a dragon's height) than the game's: fit it in
        over = np.ptp(P, 0)[[0, 2]] * s / np.maximum(ext_t[[0, 2]], 1e-9) / np.array([2.5, 1.25])
        if over.max() > 1:
            s /= over.max()
    s *= size
    lo, hi = P.min(0), P.max(0)
    mid = (t.lo + t.hi) / 2
    off = np.array([mid[0] - s * (lo[0] + hi[0]) / 2, t.ground - s * lo[1], mid[2] - s * (lo[2] + hi[2]) / 2])
    if long_axis:
        off[1] = mid[1] - s * (lo[1] + hi[1]) / 2
    return P * s + off, unit_rows(N), s


def transfer(Pf, t, k=4):
    """Weights over the game's frames for each point: from the game's own mesh points nearest to it."""
    S, SW = t.sample_points, t.sample_weights
    out = np.zeros((len(Pf), SW.shape[1]))
    sn = (S * S).sum(1)
    for a in range(0, len(Pf), 2048):
        p = Pf[a:a + 2048]
        d2 = np.maximum((p * p).sum(1)[:, None] + sn[None, :] - 2 * p @ S.T, 0)
        idx = np.argpartition(d2, min(k, len(S) - 1), axis=1)[:, :k]
        dk = np.take_along_axis(d2, idx, 1)
        w = 1.0 / (dk + 1e-6 * (1 + dk.mean(1, keepdims=True)))
        w /= w.sum(1, keepdims=True)
        out[a:a + 2048] = (SW[idx] * w[:, :, None]).sum(1)
    return t.frames, out


HELD = re.compile(r'knife|sword|shi?e?ld|weapon|wep|axe|spear|lance|bow|staff|club|hammer|mace|blade|gun|rod', re.I)


def held(t):
    """The parts a body holds (a knife, a shield): kept as the game's when the body has other parts."""
    h = {i for i in t.meshes if HELD.search(t.names[i]) and t.names[i] not in t.cloth}
    return h if len(h) < len([i for i in t.meshes if t.names[i] not in t.cloth]) else set()


def keep_limb(WJ, frames, limb, limb_frames, t):
    """WJ over the parts (frames) with each point's weight kept to parts of its own limb: a part belongs to the
    limb frame that is it or its nearest ancestor among limb_frames."""
    col = {f: c for c, f in enumerate(limb_frames)}
    group = []
    for f in frames:
        a = f
        while a is not None and a not in col:
            a = t.parent.get(a)
        group.append(col.get(a, -1))
    keep = np.array(group)[None, :] == limb[:, None]
    W2 = np.where(keep, WJ, 0)
    alone = W2.sum(1) == 0  # the limb has no part of its own: the nearest part of any
    W2[alone] = WJ[alone]
    return W2


def fold_uncovered(WJ, frames, Pf, t, reach=0.06, least=0.25):
    """Parts of the game model the new one has nothing near (a dragon's wings under a dog) would drag its points
    about: their weight goes to the nearest parent part it does fill. Returns (WJ, names of the parts folded)."""
    S, SW = t.sample_points, t.sample_weights
    r2 = (reach * (t.hi - t.lo).max()) ** 2
    pn = (Pf * Pf).sum(1)
    near = np.zeros(len(S), bool)
    for a in range(0, len(S), 512):
        q = S[a:a + 512]
        d2 = (q * q).sum(1)[:, None] + pn[None, :] - 2 * q @ Pf.T
        near[a:a + 512] = d2.min(1) <= r2
    main = SW.argmax(1)
    covered = {}
    for c, f in enumerate(frames):
        mine = main == c
        covered[f] = mine.sum() < 5 or near[mine].mean() >= least
    col = {f: c for c, f in enumerate(frames)}
    W2, folded = WJ.copy(), []
    for c, f in enumerate(frames):
        if covered[f]:
            continue
        a = t.parent.get(f)
        while a is not None and not (a in col and covered[a]):
            a = t.parent.get(a)
        if a is None:  # joints side by side under one root: the nearest one it fills
            near_f = [g for g in frames if covered[g] and g != f]
            if not near_f:
                continue
            a = min(near_f, key=lambda g: np.linalg.norm(t.pos(g) - t.pos(f)))
        W2[:, col[a]] += W2[:, c]
        W2[:, c] = 0
        folded.append(t.names[f])
    return W2, folded


def top4(WJ):
    order = np.argsort(-WJ, 1)[:, :4]
    WT = np.take_along_axis(WJ, order, 1)
    WT[WT < 0.01] = 0
    WT[WT.sum(1) == 0, 0] = 1
    WT /= WT.sum(1, keepdims=True)
    return order, WT


def fit(src, meta, t, mode='auto', turn=0.0, size=1.0):
    """{'kind': 'skinned'|'rigid', ...} the new body as the game will draw it, and a line on how it went."""
    lab, face = label(t) if mode in ('auto', 'bones') else (None, 1)
    hb = humanoid(meta.get('bones', []), meta.get('parents', [])) if lab else None
    if mode == 'bones' and not (lab and hb):
        raise SystemExit('SWAP-ERROR: --fit bones needs a humanoid game model and a downloaded model with a humanoid '
                         'skeleton (%s)' % ('the game model is not humanoid' if not lab else 'no humanoid bone names'))
    long_axis = t.skin_node is None and len([i for i in t.meshes if t.names[i] not in t.cloth]) <= 2
    if lab and hb:
        Pf, Nf, frames, WJ, report = fit_bones(src, meta, t, lab, hb, face)
        frames_b = frames
        how = 'bones: scale %.3f; right hand %s, left hand %s; bends shared to %s' % (
            report['scale'], report['r'], report['l'], report['shared'])
        if t.skin_node is None:  # a model of rigid parts: each point goes with the nearest part of its own limb
            limb = WJ.argmax(1)
            frames, WJ = transfer(Pf, t)
            WJ = keep_limb(WJ, frames, limb, frames_b, t)
    else:
        Pf, Nf, s = fit_shape(src, t, turn, size, long_axis)
        frames, WJ = transfer(Pf, t)
        WJ, folded = fold_uncovered(WJ, frames, Pf, t)
        how = 'shape: scale %.3f%s' % (s, ', longest side along the game model\'s' if long_axis else '')
        if folded:
            how += '; parts it has nothing at stay still: ' + ', '.join(folded[:8]) + (' ...' if len(folded) > 8 else '')
    assert np.isfinite(Pf).all()
    hold = held(t)
    if hold and t.skin_node is None:  # new points go on the body, not on what it holds
        off = np.array([f in hold for f in frames])
        W2 = np.where(off[None, :], 0, WJ)
        ok = W2.sum(1) > 0
        WJ = np.where(ok[:, None], W2, WJ)
    out = {'points': Pf, 'normals': Nf, 'uv': src['uv'], 'triangles': src['triangles']}
    if t.skin_node is not None:
        # skin joints first (as published), then any other frame the points follow (a hand, a rigid head)
        used = [frames[c] for c in np.where(WJ.sum(0) > 1e-6)[0]]
        joints = list(t.joints) + [f for f in used if f not in t.joints]
        col = {f: c for c, f in enumerate(joints)}
        WJ2 = np.zeros((len(Pf), len(joints)))
        for c, f in enumerate(frames):
            if f in col:
                WJ2[:, col[f]] += WJ[:, c]
        JT, WT = top4(WJ2)
        assert np.allclose(WT.sum(1), 1, atol=1e-4)
        out.update(kind='skinned', joints=joints, JT=JT.astype(np.uint16), WT=WT.astype(np.float32))
    else:
        out.update(kind='rigid', owner=np.array([frames[c] for c in WJ.argmax(1)]))
    return out, how


# ---- the replacement documents ------------------------------------------------------------------------------------
class Writer:
    def __init__(self):
        self.buf = bytearray()
        self.views, self.accs = [], []

    def add(self, arr, comp, typ, target=None, minmax=False):
        arr = np.ascontiguousarray(arr)
        while len(self.buf) % 4:
            self.buf.append(0)
        self.views.append({'buffer': 0, 'byteOffset': len(self.buf), 'byteLength': arr.nbytes,
                           **({'target': target} if target else {})})
        self.buf.extend(arr.tobytes())
        a = {'bufferView': len(self.views) - 1, 'componentType': comp, 'count': len(arr), 'type': typ}
        if minmax:
            a['min'], a['max'] = arr.min(0).tolist(), arr.max(0).tolist()
        self.accs.append(a)
        return len(self.accs) - 1

    def prim(self, P, N, UV, TRI, JT=None, WT=None):
        attrs = {'POSITION': self.add(P.astype(np.float32), 5126, 'VEC3', 34962, True),
                 'NORMAL': self.add(N.astype(np.float32), 5126, 'VEC3', 34962),
                 'TEXCOORD_0': self.add(np.c_[UV[:, 0], 1 - UV[:, 1]].astype(np.float32), 5126, 'VEC2', 34962)}
        if JT is not None:
            attrs['JOINTS_0'] = self.add(JT, 5123, 'VEC4', 34962)
            attrs['WEIGHTS_0'] = self.add(WT, 5126, 'VEC4', 34962)
        return {'attributes': attrs, 'indices': self.add(TRI.astype(np.uint32).reshape(-1), 5125, 'SCALAR', 34963),
                'material': 0}


def pieces(body, t):
    """A rigid model's new mesh cut by part: {node name: (points, normals, uv, triangles) in that part's own space}."""
    owner, TRI = body['owner'], body['triangles']
    tri_owner = []
    for a, b, c in owner[TRI]:
        tri_owner.append(b if b == c and a != b else a)
    tri_owner = np.array(tri_owner)
    out = {}
    for node in sorted(set(tri_owner.tolist()), key=list(t.model).index):
        tris = TRI[tri_owner == node]
        used, inv = np.unique(tris, return_inverse=True)
        Wi = np.linalg.inv(t.W[node])
        P = body['points'][used] @ Wi[:3, :3].T + Wi[:3, 3]
        N = unit_rows(body['normals'][used] @ t.W[node][:3, :3])  # by the inverse transpose of the inverse
        out[t.names[node]] = (P, N, body['uv'][used], inv.reshape(-1, 3))
    return out


def mesh_data(body, t):
    """What every copy's document draws: a Writer with the meshes, and {node name: mesh index} (0 = hidden)."""
    w = Writer()
    z = np.zeros((3, 3), np.float32)
    hidden = {'attributes': {'POSITION': w.add(z, 5126, 'VEC3', 34962, True),
                             'NORMAL': w.add(np.tile([0, 1, 0], (3, 1)).astype(np.float32), 5126, 'VEC3', 34962),
                             'TEXCOORD_0': w.add(np.full((3, 2), 0.5, np.float32), 5126, 'VEC2', 34962)},
              'indices': w.add(np.arange(3, dtype=np.uint32), 5125, 'SCALAR', 34963), 'material': 0}
    meshes = [{'name': 'hidden', 'primitives': [hidden]}]
    shows = {}
    skin = None
    if body['kind'] == 'skinned':
        Wi = np.linalg.inv(t.W[t.skin_node])  # points in the skin object's own space
        P = body['points'] @ Wi[:3, :3].T + Wi[:3, 3]
        N = unit_rows(body['normals'] @ t.W[t.skin_node][:3, :3])
        meshes.append({'name': 'skin', 'primitives': [w.prim(P, N, body['uv'], body['triangles'], body['JT'], body['WT'])]})
        shows[t.names[t.skin_node]] = 1
        ibm = []
        for j in body['joints']:
            if j in t.joints:
                ibm.append(t.ibm[t.joints.index(j)])
            else:  # a frame the game's skin hasn't: its rest against the nearest skin joint above it (as the file has it)
                a = t.parent.get(j)
                while a is not None and a not in t.joints:
                    a = t.parent.get(a)
                ibm.append(np.linalg.inv(t.W[j]) @ t.W[a] @ t.ibm[t.joints.index(a)] if a is not None
                           else np.linalg.inv(t.W[j]))
        skin = {'names': [t.names[j] for j in body['joints']],
                'ibm': w.add(np.array([m.T for m in ibm], np.float32).reshape(-1, 16), 5126, 'MAT4')}
    else:
        for name, (P, N, UV, TRI) in pieces(body, t).items():
            meshes.append({'name': name, 'primitives': [w.prim(P, N, UV, TRI)]})
            shows[name] = len(meshes) - 1
    keep = sorted(t.names[i] for i in held(t) if t.names[i] not in shows)
    return w, meshes, shows, skin, keep


def preview(t, body, atlas, out_dir):
    """A plain glTF of the game model's skeleton with its own animations moving the new body (open it in Blender)."""
    g, acc = t.g, t.acc
    os.makedirs(out_dir, exist_ok=True)
    w = Writer()
    nodes = [{k: v for k, v in n.items() if k not in ('mesh', 'skin', 'camera')} for n in g['nodes']]
    meshes, skins = [], []
    roots = [i for i in t.model if t.parent.get(i) not in t.model]
    if body['kind'] == 'skinned':
        ibm = np.array([np.linalg.inv(t.W[j]).T for j in body['joints']], np.float32).reshape(-1, 16)
        meshes.append({'primitives': [w.prim(body['points'], body['normals'], body['uv'], body['triangles'],
                                             body['JT'], body['WT'])]})
        skins.append({'joints': list(body['joints']), 'inverseBindMatrices': w.add(ibm, 5126, 'MAT4')})
        nodes.append({'name': 'new body', 'mesh': 0, 'skin': 0})
        roots.append(len(nodes) - 1)
    else:
        by_name = {t.names[i]: i for i in t.meshes}
        for name, (P, N, UV, TRI) in pieces(body, t).items():
            meshes.append({'primitives': [w.prim(P, N, UV, TRI)]})
            nodes.append({'name': name + ' (new)', 'mesh': len(meshes) - 1})
            nodes[by_name[name]].setdefault('children', []).append(len(nodes) - 1)
    anims = []
    model = set(t.model)
    for a in g.get('animations', []):
        chans, samplers, smap = [], [], {}
        for c in a['channels']:
            if c['target'].get('node') not in model:
                continue
            s = a['samplers'][c['sampler']]
            if c['sampler'] not in smap:
                smap[c['sampler']] = len(samplers)
                samplers.append({'input': w.add(acc(s['input']).astype(np.float32), 5126, 'SCALAR', None, True),
                                 'output': w.add(acc(s['output']).astype(np.float32), 5126, g['accessors'][s['output']]['type']),
                                 'interpolation': s.get('interpolation', 'LINEAR')})
            chans.append({'sampler': smap[c['sampler']], 'target': c['target']})
        if chans:
            anims.append({'name': a.get('name', 'anim'), 'channels': chans, 'samplers': samplers})
    for m in meshes:
        for p in m['primitives']:
            p['material'] = 0
    atlas.save(os.path.join(out_dir, 'atlas.png'))
    doc = {'asset': {'version': '2.0', 'generator': 'Model Swap preview'}, 'scene': 0, 'scenes': [{'nodes': roots}],
           'nodes': nodes, 'meshes': meshes, 'materials': [{'name': 'body', 'pbrMetallicRoughness': {
               'baseColorTexture': {'index': 0}, 'metallicFactor': 0}}],
           'textures': [{'source': 0}], 'images': [{'uri': 'atlas.png'}], 'animations': anims,
           'accessors': w.accs, 'bufferViews': w.views, 'buffers': [{'byteLength': len(w.buf), 'uri': 'preview.bin'}]}
    if skins:
        doc['skins'] = skins
    open(os.path.join(out_dir, 'preview.bin'), 'wb').write(w.buf)
    json.dump(doc, open(os.path.join(out_dir, 'preview.gltf'), 'w'))
    return os.path.join(out_dir, 'preview.gltf'), [a['name'] for a in anims]
