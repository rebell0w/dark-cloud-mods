"""Second half of the Toan swap (plain Python + numpy + Pillow): fits the model bl_extract.py read onto Toan's own
skeleton and writes it as a replacement of every copy of Toan in the game (dungeon, town, fishing, menus,
cutscenes).

How it fits, so Toan's animations and weapons work on it unchanged:
- The model is turned to face where Toan faces and scaled so its neck is as high as his.
- Every limb bone is turned to lie along Toan's bone and stretched to its length, so each elbow, knee, shoulder
  and hip sits exactly on Toan's joint: his animations bend the new body where it bends.
- Each hand is placed so the palm lies on the weapon's grip (Toan's "weapon" frame, where the game puts the
  sword), and the fingers are curled round the grip until they touch it: the sword sits in the fist. The left hand
  closes loosely round the same grip mirrored.
- Feet keep their own shape and stand on the ground; the head keeps its size.
- The skin is weighed to Toan's bones (every bone of the model goes to the Toan bone of the body part it belongs
  to), hands to the hand bones that carry the weapon and items. Toan's own parts (head, hair, hat, hands, feet,
  bag, belt, scarf) are hidden.

usage: py toan_fit.py <extract dir> <game data dir> <mod data dir> [--preview <dir>]
"""
import json
import os
import re
import sys

import numpy as np
from PIL import Image

REF = 'dun/mainchara/c01d.gltf'
JOINTS18 = ['jnt1_1', 'jnt22_1', 'jnt22_2', 'jnt23_1', 'jnt24_1', 'jnt5_1', 'jnt5_2', 'jnt6_1', 'jnt7_1', 'jnt2_1',
            'jnt8_1', 'jnt9_1', 'jnt9_2', 'jnt11_1', 'jnt12_1', 'jnt16_1', 'jnt17_1', 'jnt17_2']
JOINTS = JOINTS18 + ['jnt10_1', 'jnt18_1']  # + the hands (frames the game has, not in the published skin)
TOAN = {'hips': 'jnt1_1', 'spine': 'jnt2_1', 'neck': 'jnt11_1', 'head': 'jnt12_1',
        'l_shoulder': 'jnt8_1', 'l_upper_arm': 'jnt9_1', 'l_lower_arm': 'jnt9_2', 'l_hand': 'jnt10_1',
        'r_shoulder': 'jnt16_1', 'r_upper_arm': 'jnt17_1', 'r_lower_arm': 'jnt17_2', 'r_hand': 'jnt18_1',
        'l_upper_leg': 'jnt5_1', 'l_lower_leg': 'jnt5_2', 'l_foot': 'jnt6_1', 'l_toes': 'jnt7_1',
        'r_upper_leg': 'jnt22_1', 'r_lower_leg': 'jnt22_2', 'r_foot': 'jnt23_1', 'r_toes': 'jnt24_1'}
HIDE = {'r_f', 'l_f', 'l_hand', 'r_hand', 'l_g', 'r_g', 'kao', 'kami1', 'kami2', 'boushi', 'cloth1', 'cloth2',
        'cloth3', 'kaban', 'beruto', 'renzu'}  # renzu: a lens in the left hand, drawn with the skin's picture
# Toan's bandana tail (c01d02) and scarf (c01d05, c01d04) are cloth the game simulates and draws itself, not
# meshes a .mod.gltf can replace: their pictures go clear. The new body is drawn with his skin's picture, c01d03.
CLOTH = ('c01d02', 'c01d04', 'c01d05')
BODY = 'c01d03'
FINGERS = ('thumb', 'index', 'middle', 'ring', 'pinky')
GRIP_R = {'r': 0.25, 'l': 0.25}  # the weapon handles' radius
# degrees each finger joint turns, knuckle to tip: a fist round the sword (right), a relaxed hand (left)
CURL = {'r': {'thumb': (25, 35, 30), 'index': (80, 95, 60), 'middle': (85, 100, 65), 'ring': (88, 100, 65),
              'pinky': (90, 100, 65)},
        'l': {'thumb': (10, 15, 10), 'index': (30, 40, 25), 'middle': (35, 45, 25), 'ring': (38, 45, 25),
              'pinky': (40, 45, 25)}}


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
        return np.ascontiguousarray(rows).view(dt).reshape(a['count'], n)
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
    """Each node's bind (= rest: the published nodes hold the .bbp) matrix in the model's space."""
    parent = {c: i for i, n in enumerate(g['nodes']) for c in n.get('children', [])}
    out = {}

    def w(i):
        if i not in out:
            out[i] = (w(parent[i]) if i in parent else np.eye(4)) @ local(g['nodes'][i])
        return out[i]
    return [w(i) for i in range(len(g['nodes']))], parent


def game_name(name):
    return re.sub(r'\.\d{3}$', '', name or '')


# ---- which bone of the model is which body part ------------------------------------------------------------------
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
    for part, words in (('toes', ('toe', 'ball')), ('foot', ('foot', 'ankle')),
                        ('upper_leg', ('upleg', 'upperleg', 'thigh')),
                        ('lower_leg', ('calf', 'shin', 'lowerleg', 'knee', 'leg')),
                        ('lower_arm', ('forearm', 'lowerarm', 'elbow')),
                        ('upper_arm', ('upperarm', 'uparm', 'arm')),
                        ('shoulder', ('shoulder', 'clavicle', 'collar')), ('hand', ('hand', 'wrist', 'palm'))):
        if any(w in k for w in words):
            return (part, side, '') if side else None
    for part, words in (('hips', ('hips', 'pelvis', 'hip')), ('neck', ('neck',)), ('head', ('head',)),
                        ('spine', ('spine', 'chest', 'torso', 'abdomen'))):
        if any(w in k for w in words) and not side:
            return (part, '', '')
    return None


def humanoid(names, parents):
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
    need = ['hips', 'spine', 'head'] +[s + '_' + p for s in 'lr' for p in
                                                ('upper_arm', 'lower_arm', 'hand', 'upper_leg', 'lower_leg', 'foot')]
    missing = [k for k in need if k not in found]
    if missing:
        raise SystemExit('TOAN-ERROR: not a humanoid skeleton I can read: no bone for %s. Bones: %s'
                         % (', '.join(missing), ', '.join(names[:80])))
    for key, idx in fingers.items():  # three joints of each finger, knuckle first, under its hand
        hand = found[key[0] + '_hand']
        chain = sorted((i for i in idx if hand in ancestors(i)), key=lambda i: depth[i])[:3]
        if len(chain) == 3:
            found[key] = chain
    return found


# ---- fitting -------------------------------------------------------------------------------------------------------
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
    """The bone from hs to cs laid along Toan's from ht to ct (twist kept: the body's forward stays forward)."""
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


TPARENT = {'jnt2_1': 'jnt1_1', 'jnt11_1': 'jnt2_1', 'jnt12_1': 'jnt11_1',
           'jnt8_1': 'jnt2_1', 'jnt9_1': 'jnt8_1', 'jnt9_2': 'jnt9_1', 'jnt10_1': 'jnt9_2',
           'jnt16_1': 'jnt2_1', 'jnt17_1': 'jnt16_1', 'jnt17_2': 'jnt17_1', 'jnt18_1': 'jnt17_2',
           'jnt5_1': 'jnt1_1', 'jnt5_2': 'jnt5_1', 'jnt6_1': 'jnt5_2', 'jnt7_1': 'jnt6_1',
           'jnt22_1': 'jnt1_1', 'jnt22_2': 'jnt22_1', 'jnt23_1': 'jnt22_2', 'jnt24_1': 'jnt23_1'}  # Toan's skeleton


def spread(WJ, Pf, covered, T, report):
    """Toan's joints the model has no bone for (a collarbone, a neck, toes): the points its nearest covered joint
    above holds are shared out with them by how close each point is to each one's bone, so they bend there too."""
    pos = {TOAN[k]: v for k, v in T.items()}
    # each joint's bone: from it to its child (hips: the spine; spine: the neck; the ends: on along their parent's line)
    tip = {p: pos[j] for j, p in TPARENT.items() if p not in ('jnt1_1', 'jnt2_1')}
    tip.update({'jnt1_1': pos['jnt2_1'], 'jnt2_1': pos['jnt11_1']})
    for j in JOINTS:
        if j not in tip:
            tip[j] = pos[j] + 0.5 * (pos[j] - pos[TPARENT[j]])
    sigma = 0.1 * np.linalg.norm(pos['jnt11_1'] - pos['jnt1_1'])
    groups = {}
    for j in JOINTS:
        if j in covered:
            continue
        d = j
        while d not in covered and d in TPARENT:
            d = TPARENT[d]
        groups.setdefault(d, [d]).append(j)
    for donor, members in groups.items():
        rows = WJ[:, JOINTS.index(donor)] > 0
        dist = []
        for j in members:
            a, b = pos[j], tip[j]
            ab = b - a
            t = np.clip((Pf[rows] - a) @ ab / max(ab @ ab, 1e-12), 0, 1)
            dist.append(np.linalg.norm(Pf[rows] - a - t[:, None] * ab, axis=1))
        dist = np.array(dist)
        f = np.exp(-(dist - dist.min(0)) / sigma)
        f /= f.sum(0)
        w = WJ[rows, JOINTS.index(donor)].copy()
        WJ[rows, JOINTS.index(donor)] = 0
        for j, fk in zip(members, f):
            WJ[rows, JOINTS.index(j)] += w * fk
    report['spread'] = ', '.join(sorted(m for g in groups.values() for m in g[1:])) or 'none'


def fit(src, meta, ref_worlds, ref_names):
    names, parents = meta['bones'], meta['parents']
    heads, tails = src['heads'].astype(float), src['tails'].astype(float)
    P, N, W = src['points'].astype(float), src['normals'].astype(float), src['weights'].astype(float)
    hb = humanoid(names, parents)
    T = {k: ref_worlds[ref_names.index(v)][:3, 3] for k, v in TOAN.items()}
    TW = {n: ref_worlds[ref_names.index(n)] for n in ('weapon', 'jnt18_1', 'jnt10_1')}

    # ---- the whole model into Toan's space: his left is +x, up +y, forward +z; feet on y = 0; shoulders at his
    # height. Above the shoulders it keeps its own proportions: Toan's long neck (under his scarf) would otherwise
    # pull a short-necked model's chest tall and thin.
    top = 'neck' if 'neck' in hb else 'head'  # a fighting-game rip may have no neck bone
    shoulders = lambda h: (h[hb['l_upper_arm']] + h[hb['r_upper_arm']]) / 2
    lr = heads[hb['l_upper_arm']] + heads[hb['l_upper_leg']] - heads[hb['r_upper_arm']] - heads[hb['r_upper_leg']]
    up = heads[hb[top]] - heads[hb['hips']]
    x = unit(lr)
    y = unit(up - (up @ x) * x)
    R0 = np.stack([x, y, np.cross(x, y)])
    ground = (P @ y).min()
    T_sh = (T['l_upper_arm'] + T['r_upper_arm']) / 2
    s = T_sh[1] / (shoulders(heads) @ y - ground)
    o = heads[hb['hips']] - y * (heads[hb['hips']] @ y - ground)

    def G(p):
        return s * (p - o) @ R0.T + np.array([T['hips'][0], 0, T['hips'][2]])
    P, heads, tails = G(P), G(heads), G(tails)
    N = N @ R0.T
    H = lambda k: heads[hb[k]]

    A = {}  # body part -> affine taking the model's points (as placed above) onto Toan's bind pose
    # the torso, hips to shoulder line, as one piece (fitting hips and spine apart stretched a short pelvis ~2x)
    A['hips'] = A['spine'] = align(H('hips'), shoulders(heads), T['hips'], T_sh)
    # neck and head: their own size, turned like the torso, on the torso where the model has them
    M = align(H('hips'), shoulders(heads), T['hips'], T_sh, stretch=False)[:3, :3]
    A['head'] = affine(M, (A['spine'] @ np.r_[H(top), 1])[:3] - M @ H(top))
    if top == 'neck':
        A['neck'] = A['head']
    report, bends = {}, {}
    for sd in 'lr':
        k = sd + '_'
        if k + 'shoulder' in hb:
            A[k + 'shoulder'] = align(H(k + 'shoulder'), H(k + 'upper_arm'), T[k + 'shoulder'], T[k + 'upper_arm'])
        A[k + 'upper_arm'] = align(H(k + 'upper_arm'), H(k + 'lower_arm'), T[k + 'upper_arm'], T[k + 'lower_arm'])
        A[k + 'upper_leg'] = align(H(k + 'upper_leg'), H(k + 'lower_leg'), T[k + 'upper_leg'], T[k + 'lower_leg'])
        A[k + 'lower_leg'] = align(H(k + 'lower_leg'), H(k + 'foot'), T[k + 'lower_leg'], T[k + 'foot'])
        # feet: their own shape, upright, scaled so the sole is on the ground under Toan's ankle
        sf = float(np.clip(T[k + 'foot'][1] / max(H(k + 'foot')[1], 1e-6), 0.6, 1.8))
        A[k + 'foot'] = affine(np.eye(3) * sf, T[k + 'foot'] - sf * H(k + 'foot'))
        A[k + 'toes'] = A[k + 'foot']

        # ---- the hand: palm on the grip -----------------------------------------------------------------------
        wrist = H(k + 'hand')
        fing = {f: hb[k + f] for f in FINGERS if k + f in hb}
        if 'middle' in fing:
            d_s = heads[fing['middle'][0]] - wrist
        else:
            d_s = tails[hb[k + 'hand']] - wrist
        palm_len = np.linalg.norm(d_s)
        if 'index' in fing and ('pinky' in fing or 'ring' in fing):
            across = heads[fing['index'][0]] - heads[fing.get('pinky', fing.get('ring'))[0]]
            c = np.cross(unit(d_s), across)
            n_s = c if sd == 'l' else -c
        elif abs(unit(d_s)[1]) > 0.7:  # hanging arm without fingers: the palm faces the thigh
            n_s = np.array([-1.0 if sd == 'l' else 1.0, 0, 0])
        else:
            n_s = np.array([0, -1.0, 0])
        hand_t = TW['jnt18_1' if sd == 'r' else 'jnt10_1']
        wrist_t = hand_t[:3, 3]
        d_t = unit(hand_t[:3, 0])
        mirror = np.array([1.0, 1, 1]) if sd == 'r' else np.array([-1.0, 1, 1])
        grip_o = TW['weapon'][:3, 3] * mirror
        grip_a = unit(TW['weapon'][:3, 2] * mirror)
        n_t = unit((grip_o - wrist_t) - ((grip_o - wrist_t) @ d_t) * d_t)
        Rh = frame(d_t, n_t) @ frame(d_s, n_s).T
        A0 = affine(Rh, wrist_t - Rh @ wrist)  # the hand turned to Toan's, wrist on his wrist
        # fingers: a fist (right) or a loose curl (left), each joint turned about the grip's direction
        hole = []
        for f, chain in fing.items():
            pts = [(A0 @ np.r_[p, 1])[:3] for p in [heads[i] for i in chain] + [tails[chain[-1]]]]
            Fk = [A0.copy() for _ in chain]
            for j in range(3):
                seg = pts[j + 1] - pts[j]
                sign = 1.0 if np.cross(grip_a, seg) @ n_t > 0 else -1.0
                Q = rot_about(grip_a * sign, pts[j], CURL[sd][f][j])
                for m in range(j + 1, 4):
                    pts[m] = (Q @ np.r_[pts[m], 1])[:3]
                for m in range(j, 3):
                    Fk[m] = Q @ Fk[m]
            if f in ('index', 'middle', 'ring'):
                hole.append(circle_centre(pts, grip_a))
            A[('fist', chain[0])] = (chain, Fk)
        if not fing:  # no finger bones: the hand mesh itself is bent shut round the grip past its knuckles
            hv = W[:, hb[k + 'hand']] > 0.5
            ph = P[hv] @ A0[:3, :3].T + A0[:3, 3] if hv.any() else np.array([wrist_t + d_t * palm_len])
            L = max(np.percentile((ph - wrist_t) @ d_t, 98), 1e-6)
            half = np.percentile(np.abs((ph - wrist_t) @ n_t), 90)
            k0 = 0.45 * L
            rc = half + (GRIP_R[sd] if sd == 'r' else 0.25 * L)
            bends[sd] = [k0, rc, 3.3 if sd == 'r' else 1.1, d_t, n_t, wrist_t, hb[k + 'hand']]
            hole.append(wrist_t + d_t * k0 + n_t * rc)  # the bend's axis: where the handle goes
        # the fist's hole (else a palm's width below the palm) onto the grip line
        if sd == 'r':
            c = np.mean(hole, 0) if hole else wrist_t + d_t * 0.55 * palm_len + n_t * (0.25 * palm_len + GRIP_R[sd])
            v = c - grip_o
            delta = -(v - (v @ grip_a) * grip_a)
        else:  # the left hand holds nothing: it rests on Toan's wrist
            delta = np.zeros(3)
        move = affine(np.eye(3), delta)
        A[k + 'hand'] = move @ A0
        for chain, Fk in [A.pop(key) for key in [x for x in A if isinstance(x, tuple) and x[0] == 'fist']]:
            for i, F in zip(chain, Fk):
                A[('bone', i)] = move @ F
        if sd in bends:
            bends[sd][5] = wrist_t + delta
        A[k + 'lower_arm'] = align(H(k + 'lower_arm'), wrist, T[k + 'lower_arm'], wrist_t + delta)
        report[sd] = "wrist %.2f off Toan's" % np.linalg.norm(delta)

    # every bone: its own body part's fit, else the nearest fitted bone above it
    part_of = {}
    for key, idx in hb.items():
        if isinstance(idx, int):
            part_of[idx] = key
    bone_A, bone_joint = [], []
    for i in range(len(names)):
        j = i
        while j >= 0 and ('bone', j) not in A and j not in part_of:
            j = parents[j]
        if j < 0:
            bone_A.append(A['hips'])
            bone_joint.append(TOAN['hips'])
            continue
        if ('bone', j) in A:  # a finger: carried by its hand
            bone_A.append(A[('bone', j)])
            side = next(k[0] for k, v in hb.items() if isinstance(v, list) and j in v)
            bone_joint.append(TOAN[side + '_hand'])
            continue
        key = part_of[j]
        bone_A.append(A[key])
        bone_joint.append(TOAN[key])
    bone_A = np.array(bone_A)

    # points no bone holds (loose parts in the file): the nearest bone's
    loose = W.sum(1) <= 1e-6
    if loose.any():
        segs = [(heads[i], tails[i]) for i in range(len(names))]
        for v in np.where(loose)[0]:
            p = P[v]
            dist = []
            for a, b in segs:
                ab = b - a
                t = np.clip((p - a) @ ab / max(ab @ ab, 1e-12), 0, 1)
                dist.append(np.linalg.norm(p - a - t * ab))
            W[v, int(np.argmin(dist))] = 1.0
    W /= W.sum(1, keepdims=True)

    # the bind pose: each point moved by its bones' fits
    Ph = np.c_[P, np.ones(len(P))]
    Pf = np.zeros_like(P)
    Nf = np.zeros_like(N)
    for i in np.where(W.sum(0) > 0)[0]:
        w = W[:, i:i + 1]
        Pf += w * (Ph @ bone_A[i].T)[:, :3]
        Nf += w * (N @ np.linalg.inv(bone_A[i][:3, :3]))  # normals by the inverse transpose
    Nf = Nf / np.maximum(np.linalg.norm(Nf, axis=1, keepdims=True), 1e-9)

    # fingerless hands: past the knuckles the mesh wraps round an axis on the palm side (a bend, arc length kept)
    for k0, rc, cap, d, n, wrist, hand in bends.values():
        ax = unit(np.cross(d, n))
        C = wrist + d * k0 + n * rc
        t = (Pf - wrist) @ d
        rows = np.where((t > k0) & (W[:, hand] > 0))[0]
        th = np.clip((t[rows] - k0) / rc, 0, cap)[:, None]
        v = Pf[rows] - d * (t[rows] - k0)[:, None] - C
        rot = lambda v: v * np.cos(th) + np.cross(ax, v) * np.sin(th) + np.outer(v @ ax, ax) * (1 - np.cos(th))
        w = W[rows, hand][:, None]
        Pf[rows] += w * (C + rot(v) - Pf[rows])
        Nf[rows] = unit_rows(Nf[rows] + w * (rot(Nf[rows]) - Nf[rows]))

    # weights over Toan's bones, the 4 strongest
    WJ = np.zeros((len(P), len(JOINTS)))
    for i, jn in enumerate(bone_joint):
        WJ[:, JOINTS.index(jn)] += W[:, i]
    spread(WJ, Pf, {TOAN[k] for k, v in hb.items() if isinstance(v, int)}, T, report)
    order = np.argsort(-WJ, 1)[:, :4]
    WT = np.take_along_axis(WJ, order, 1)
    WT[WT < 0.01] = 0
    WT /= WT.sum(1, keepdims=True)
    return Pf, Nf, order.astype(np.uint16), WT.astype(np.float32), report, s


# ---- writing -------------------------------------------------------------------------------------------------------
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


def put_bytes(data, dest):
    """A new file (never written in place: deployed data folders hard-link the mod's files)."""
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    tmp = dest + '.new'
    with open(tmp, 'wb') as f:
        f.write(data)
    os.replace(tmp, dest)


def mesh_buffer(Pf, Nf, UV, TRI, JT, WT, ref_ibm):
    w = Writer()
    attrs = {'POSITION': w.add(Pf.astype(np.float32), 5126, 'VEC3', 34962, True),
             'NORMAL': w.add(Nf.astype(np.float32), 5126, 'VEC3', 34962),
             'TEXCOORD_0': w.add(np.c_[UV[:, 0], 1 - UV[:, 1]].astype(np.float32), 5126, 'VEC2', 34962),
             'JOINTS_0': w.add(JT, 5123, 'VEC4', 34962),
             'WEIGHTS_0': w.add(WT, 5126, 'VEC4', 34962)}
    idx = w.add(TRI.astype(np.uint32).reshape(-1), 5125, 'SCALAR', 34963)
    z = np.zeros((3, 3), np.float32)
    empty = {'attributes': {'POSITION': w.add(z, 5126, 'VEC3', 34962, True),
                            'NORMAL': w.add(np.tile([0, 1, 0], (3, 1)).astype(np.float32), 5126, 'VEC3', 34962),
                            'TEXCOORD_0': w.add(np.full((3, 2), 0.5, np.float32), 5126, 'VEC2', 34962)},
             'indices': w.add(np.arange(3, dtype=np.uint32), 5125, 'SCALAR', 34963), 'material': 0}
    ibm = w.add(ref_ibm.astype(np.float32).reshape(-1, 16), 5126, 'MAT4')
    return w, {'attributes': attrs, 'indices': idx, 'material': 0}, empty, ibm


def find_targets(data):
    """Every published copy of Toan: a skin on his 18 bones in a model that has his parts."""
    out = []
    for root, _, files in os.walk(data):
        for f in files:
            if not f.endswith('.gltf') or f.endswith('.mod.gltf'):
                continue
            path = os.path.join(root, f)
            text = open(path, encoding='utf-8', errors='replace').read()
            if '"r_hand"' not in text or '"jnt17_2"' not in text:
                continue
            g = json.loads(text)
            names = [n.get('name') for n in g['nodes']]
            for si, sk in enumerate(g.get('skins', [])):
                if [names[j] for j in sk['joints']] == JOINTS18:
                    out.append((os.path.relpath(path, data).replace('\\', '/'), si))
                    break
    return sorted(out)


def subtree(g, root):
    out, todo = set(), [root]
    while todo:
        i = todo.pop()
        out.add(i)
        todo += g['nodes'][i].get('children', [])
    return out


def target_doc(g, skin_index, bin_name):
    """The .mod.gltf for one published copy: its nodes, Toan's skin node showing the new body, his parts hidden."""
    nodes = g['nodes']
    skin_node = next(i for i, n in enumerate(nodes) if n.get('skin') == skin_index and 'mesh' in n)
    scene = next((s for s in g.get('scenes', []) if any(skin_node in subtree(g, r) for r in s['nodes'])), None)
    model = set().union(*(subtree(g, r) for r in scene['nodes'])) if scene else set(range(len(nodes)))
    by_name = {}
    for i in model:
        by_name.setdefault(game_name(nodes[i].get('name')), i)
    joints = [by_name[n] for n in JOINTS]
    out = []
    for i, n in enumerate(nodes):
        m = {k: v for k, v in n.items() if k not in ('mesh', 'skin', 'camera')}
        if i == skin_node:
            m.update(mesh=0, skin=0)
        elif i in model and 'mesh' in n and game_name(n.get('name')).split('__')[0] in HIDE:
            m['mesh'] = 1
        out.append(m)
    mats = {m['name']: m for m in g.get('materials', [])}
    skin_mat = g['materials'][g['meshes'][nodes[skin_node]['mesh']]['primitives'][0]['material']]['name']
    mat_name = BODY if BODY in mats else skin_mat
    def image(name):
        tex = mats.get(name, {}).get('pbrMetallicRoughness', {}).get('baseColorTexture')
        return g['images'][g['textures'][tex['index']]['source']]['uri'] if tex is not None else None
    return out, joints, mat_name, image(mat_name), [u for u in map(image, CLOTH) if u]


def write_all(data, mod_data, Pf, Nf, UV, TRI, JT, WT, atlas):
    ref, _, acc = load_gltf(os.path.join(data, REF))
    rw, _ = worlds(ref)
    rnames = [n.get('name') for n in ref['nodes']]
    sk = ref['skins'][0]
    ibm18 = acc(sk['inverseBindMatrices']).reshape(-1, 4, 4).transpose(0, 2, 1)
    hand_ibm = [np.linalg.inv(local(ref['nodes'][rnames.index(n)])) for n in JOINTS[18:]]
    ibm = np.array([m.T for m in list(ibm18) + hand_ibm])  # (column-major as stored)
    w, prim, empty, ibm_acc = mesh_buffer(Pf, Nf, UV, TRI, JT, WT, ibm)
    targets = find_targets(data)
    written, dirs, pictures, bins = [], set(), set(), []
    for rel, si in targets:
        g, _, _ = load_gltf(os.path.join(data, rel))
        nodes, joints, mat_name, image, scarf = target_doc(g, si, 'toan_swap.bin')
        folder = os.path.dirname(rel)
        if folder not in dirs:
            put_bytes(bytes(w.buf), os.path.join(mod_data, folder, 'toan_swap.bin'))
            dirs.add(folder)
            bins.append(folder + '/toan_swap.bin')
        doc = {'asset': {'version': '2.0', 'generator': 'Toan Model Swap toan_fit.py'}, 'scene': 0,
               'scenes': g.get('scenes', [{'nodes': [0]}]), 'nodes': nodes,
               'skins': [{'joints': joints, 'inverseBindMatrices': ibm_acc}],
               'meshes': [{'name': 'skin', 'primitives': [prim]}, {'name': 'hidden', 'primitives': [empty]}],
               'materials': [{'name': mat_name, 'pbrMetallicRoughness': {'metallicFactor': 0, 'roughnessFactor': 1}}],
               'accessors': w.accs, 'bufferViews': w.views,
               'buffers': [{'byteLength': len(w.buf), 'uri': 'toan_swap.bin'}]}
        put_bytes(json.dumps(doc).encode(), os.path.join(mod_data, rel[:-len('.gltf')] + '.mod.gltf'))
        written.append(rel[:-len('.gltf')] + '.mod.gltf')
        for uri in scarf:  # the cloth pieces' pictures, clear
            pic = os.path.normpath(os.path.join(folder, uri)).replace('\\', '/')
            if pic not in pictures and os.path.isfile(os.path.join(data, pic)):
                pictures.add(pic)
                dest = os.path.join(mod_data, pic)
                os.makedirs(os.path.dirname(dest), exist_ok=True)
                Image.new('RGBA', Image.open(os.path.join(data, pic)).size, (0, 0, 0, 0)).save(dest + '.new.png')
                os.replace(dest + '.new.png', dest)
        if image:
            pic = os.path.normpath(os.path.join(folder, image)).replace('\\', '/')
            if pic not in pictures and os.path.isfile(os.path.join(data, pic)):
                pictures.add(pic)
                wd, ht = Image.open(os.path.join(data, pic)).size
                im = atlas.resize((wd * 8, ht * 8), Image.LANCZOS)  # the HD Textures loader takes 2x, 4x or 8x pictures
                dest = os.path.join(mod_data, pic)
                os.makedirs(os.path.dirname(dest), exist_ok=True)
                im.save(dest + '.new.png')
                os.replace(dest + '.new.png', dest)
    return written, bins, sorted(pictures)


def preview(data, out_dir, Pf, Nf, UV, TRI, JT, WT, atlas, actions=('idle_0', 'run_1', 'attack_1_11', 'attack_2_12')):
    """A plain glTF for Blender: Toan's skeleton and a few of his animations driving the new body, a sword in the
    "weapon" frame. Standard inverse binds (the inverse of each joint's bind world), unlike the game's files."""
    ref, blob, acc = load_gltf(os.path.join(data, REF))
    rw, _ = worlds(ref)
    rnames = [n.get('name') for n in ref['nodes']]
    os.makedirs(out_dir, exist_ok=True)
    ibm = np.array([np.linalg.inv(rw[rnames.index(n)]).T for n in JOINTS])
    w, prim, _, ibm_acc = mesh_buffer(Pf, Nf, UV, TRI, JT, WT, ibm)
    prim['material'] = 0
    sw, _, sacc = load_gltf(os.path.join(data, 'dun/mainchara/c01w.pac.assets/c01w00.gltf'))
    sp, si = [], []
    for n in sw['nodes']:
        for p in sw['meshes'][n['mesh']]['primitives'] if 'mesh' in n else []:
            pos = sacc(p['attributes']['POSITION'])
            ind = sacc(p['indices']).reshape(-1) if 'indices' in p else np.arange(len(pos))
            if p.get('mode', 4) == 5:  # strip -> triangles
                ind = np.array([ind[i:i + 3] if i % 2 == 0 else ind[[i + 1, i, i + 2]] for i in range(len(ind) - 2)]).reshape(-1)
            si.append(ind + sum(len(x) for x in sp))
            sp.append(pos)
    sp, si = np.concatenate(sp), np.concatenate(si)
    sword = {'attributes': {'POSITION': w.add(sp.astype(np.float32), 5126, 'VEC3', 34962, True)},
             'indices': w.add(si.astype(np.uint32), 5125, 'SCALAR', 34963), 'material': 1}
    base = len(w.accs)
    nodes = [{k: v for k, v in n.items() if k not in ('mesh', 'skin')} for n in ref['nodes']]
    anims = []
    for a in ref['animations']:
        if a.get('name') not in actions:
            continue
        samplers = []
        for s in a['samplers']:
            ins, outs = acc(s['input']), acc(s['output'])
            samplers.append({'input': w.add(ins.astype(np.float32), 5126, 'SCALAR', None, True),
                             'output': w.add(outs.astype(np.float32), 5126, ref['accessors'][s['output']]['type']),
                             'interpolation': s.get('interpolation', 'LINEAR')})
        anims.append({'name': a['name'], 'channels': a['channels'], 'samplers': samplers})
    skin_node = len(nodes)
    nodes.append({'name': 'body', 'mesh': 0, 'skin': 0})
    nodes.append({'name': 'sword', 'mesh': 1})
    nodes[rnames.index('weapon')].setdefault('children', []).append(skin_node + 1)
    roots = [i for i in ref['scenes'][0]['nodes']] + [skin_node]
    Image.Image.save(atlas, os.path.join(out_dir, 'atlas.png'))
    doc = {'asset': {'version': '2.0'}, 'scene': 0, 'scenes': [{'nodes': roots}], 'nodes': nodes,
           'skins': [{'joints': [rnames.index(n) for n in JOINTS], 'inverseBindMatrices': ibm_acc}],
           'meshes': [{'primitives': [prim]}, {'primitives': [sword]}],
           'materials': [{'name': 'body', 'pbrMetallicRoughness': {'baseColorTexture': {'index': 0}, 'metallicFactor': 0}},
                         {'name': 'steel', 'pbrMetallicRoughness': {'baseColorFactor': [0.8, 0.8, 0.9, 1], 'metallicFactor': 0}}],
           'textures': [{'source': 0}], 'images': [{'uri': 'atlas.png'}], 'animations': anims,
           'accessors': w.accs, 'bufferViews': w.views, 'buffers': [{'byteLength': len(w.buf), 'uri': 'preview.bin'}]}
    open(os.path.join(out_dir, 'preview.bin'), 'wb').write(w.buf)
    json.dump(doc, open(os.path.join(out_dir, 'preview.gltf'), 'w'))
    return os.path.join(out_dir, 'preview.gltf')


def load_and_fit(src_dir, data):
    src = np.load(os.path.join(src_dir, 'source.npz'))
    meta = json.load(open(os.path.join(src_dir, 'source.json')))
    ref, _, _ = load_gltf(os.path.join(data, REF))
    rw, _ = worlds(ref)
    rnames = [n.get('name') for n in ref['nodes']]
    Pf, Nf, JT, WT, report, scale = fit(src, meta, rw, rnames)
    assert np.allclose(WT.sum(1), 1, atol=1e-4) and np.isfinite(Pf).all()  # every point fully on Toan's bones
    color = Image.open(os.path.join(src_dir, 'color.png')).convert('RGB')
    a_path = os.path.join(src_dir, 'alpha.png')
    alpha = Image.open(a_path).convert('L') if os.path.exists(a_path) else Image.new('L', color.size, 255)
    atlas = color.copy()
    atlas.putalpha(alpha)
    print('fit: scale %.3f, %d points, %d triangles; right hand: %s; left hand: %s; bends shared to: %s'
          % (scale, len(Pf), len(src['triangles']), report['r'], report['l'], report['spread']))
    return Pf, Nf, src['uv'], src['triangles'], JT, WT, atlas


def run(src_dir, data, mod_data):
    return write_all(data, mod_data, *load_and_fit(src_dir, data))


def main():
    args = sys.argv[1:]
    prev = None
    if '--preview' in args:
        i = args.index('--preview')
        prev = args[i + 1]
        del args[i:i + 2]
    src_dir, data, mod_data = args
    if prev:
        print('preview:', preview(data, prev, *load_and_fit(src_dir, data)))
    else:
        written, bins, pics = run(src_dir, data, mod_data)
        print('TOAN-OK replaced %d copies of Toan; textures %s' % (len(written), ', '.join(pics)))


if __name__ == '__main__':
    main()
