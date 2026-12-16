"""A chicken's own motions on its frame (bird_rig.py), written as the .mod.gltf's animations in the cat's five slots:

    idle   stands, breathes, looks about in jerks, cocks its head (loops)
    sit    pecks at the ground three times and looks up (starts and ends standing)
    walk   two steps with the head held still and thrust forward each step (loops)
    brace  the rooster crows (flaps, rises, stretches its neck up); a hen scratches (left foot, right foot)
    run    runs flapping hard (a hop up onto the post, or running off) (loops)

Every bone keeps the cat's bind turn (bird_rig.py), so a pose is built as world turns added to those: the body's, then two-bone IK putting
each foot where the gait wants it (knee forward, shank near upright, toes flat or curled in the air), the neck
aimed so the head reaches a point, the wings lifted and spread about the body's own axes, the tail lifted and swayed.

Used by bird_write.py:  nodes, animations = bird_motion.gltf(rig, kind, add)
Self-check:             python bird_motion.py <game data> <rooster|hen>   (feet on the ground, head reach, loops)
"""
import math
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), 'Companions of Terra', 'tools'))
from rig_shape import _m2q  # noqa: E402

ACTIONS = {'idle': 10, 'sit': 10, 'walk': 20, 'brace': 10, 'run': 16}  # keys (30 a second) a loop takes, as the cat's
SUB = 4  # keys written per game key

# per kind: half a walking step, a run's, how high a foot lifts, the head's thrust while walking, the peck's reach
KINDS = {
    'rooster': dict(walk_a=0.5, run_a=0.85, lift=0.45, bob=0.45, peck_z=2.2),
    'hen': dict(walk_a=0.45, run_a=0.75, lift=0.4, bob=0.4, peck_z=1.95),
}
WALK_DUTY, RUN_DUTY = 0.6, 0.42


def rot(axis, deg):
    x, y, z = np.asarray(axis, float) / np.linalg.norm(axis)
    a = math.radians(deg)
    c, s = math.cos(a), math.sin(a)
    C = 1 - c
    return np.array([[c + x * x * C, x * y * C - z * s, x * z * C + y * s],
                     [y * x * C + z * s, c + y * y * C, y * z * C - x * s],
                     [z * x * C - y * s, z * y * C + x * s, c + z * z * C]])


def unit(v):
    v = np.asarray(v, float)
    return v / max(np.linalg.norm(v), 1e-12)


def frame_map(v0, n0, v1, n1):
    """The turn taking direction v0 to v1 while the side n0 goes as near n1 as it can."""
    def basis(v, n):
        a = unit(v)
        b = unit(n - (n @ a) * a)
        return np.stack([a, b, np.cross(a, b)], 1)
    return basis(v1, n1) @ basis(v0, n0).T


def ease(x):
    x = min(max(x, 0.0), 1.0)
    return x * x * (3 - 2 * x)


def keys(u, ks):
    """A value through (u, value) keys, eased between them (ks sorted, first at 0, last at 1)."""
    for (u0, v0), (u1, v1) in zip(ks, ks[1:]):
        if u <= u1:
            f = ease((u - u0) / max(u1 - u0, 1e-9))
            return v0 + (v1 - v0) * f
    return ks[-1][1]


class Poser:
    def __init__(self, rig, kind):
        self.rig, self.kind, self.k = rig, kind, KINDS[kind]
        self.nodes = rig.game['nodes']
        self.n = len(self.nodes)
        self.idx = rig.index
        self.parent = rig.parent
        self.t = [np.array(tr[0], float) for tr in rig.rest(True)]
        self.rest_turn = rig.bird_turns
        self.rest = self.positions({})
        self.ball0 = {s: self.P(self.rest, 'toe_' + s) for s in ('hidari', 'migi')}
        self.len = {}
        for s in ('hidari', 'migi'):
            for a, b in (('upleg', 'leg'), ('leg', 'foot'), ('foot', 'toe')):
                self.len[a + '_' + s] = np.linalg.norm(self.P(self.rest, b + '_' + s) - self.P(self.rest, a + '_' + s))
        self.neck = np.linalg.norm(self.P(self.rest, 'kuti') - self.P(self.rest, 'kao'))
        self.animated = sorted(set(range(1, self.idx['kuti'] + 1)) | {node for _, chans in rig.anims for node, *_ in chans} - {0})

    # ---- the tree -------------------------------------------------------------------------------------------
    def P(self, W, name):
        return W[self.idx[name]][0]

    def positions(self, R, offset=np.zeros(3)):
        """Every node's (world position, turn added to its rest turn) from added turns R by name (a node not in R
        takes its parent's), the root lifted by offset."""
        W = [None] * self.n

        def at(i):
            if W[i] is None:
                name = self.nodes[i].get('name')
                if i in self.parent:
                    pp, pr = at(self.parent[i])
                    p = pp + pr @ self.rest_turn[self.parent[i]] @ self.t[i]
                    r = R.get(name, pr)
                else:
                    p, r = self.t[i].copy(), R.get(name, np.eye(3))
                if name == 'c':
                    p = p + offset
                W[i] = (p, r)
            return W[i]
        for i in range(self.n):
            at(i)
        return W

    # ---- the parts of a pose -----------------------------------------------------------------------------------
    def leg(self, R, W, s, ball, shank_tilt=0.0, curl=0.0):
        """Two-bone IK: hip to hock with the knee forward, the shank from the hock down to the ball (tilted forward
        by shank_tilt degrees), the toes flat (curl: degrees curled under, in the air)."""
        side = np.array([1.0, 0, 0]) * (1 if s == 'hidari' else -1)
        body = R['c']
        hip = self.P(W, 'upleg_' + s)
        r_hip, r_knee, r_hock, r_ball = (self.P(self.rest, n + '_' + s) for n in ('upleg', 'leg', 'foot', 'toe'))
        shank0 = r_ball - r_hock
        shank1 = rot([1, 0, 0], -shank_tilt) @ shank0
        hock = ball - shank1
        lf, lt = self.len['upleg_' + s], self.len['leg_' + s]
        d = np.clip(np.linalg.norm(hock - hip), abs(lf - lt) + 1e-3, lf + lt - 1e-3)
        u = unit(hock - hip)
        hock = hip + u * d
        fwd = body @ np.array([0, 0, 1.0])
        w = unit(fwd - (fwd @ u) * u)
        ca = (lf * lf + d * d - lt * lt) / (2 * lf * d)
        knee = hip + lf * (ca * u + math.sqrt(max(1 - ca * ca, 0)) * w)
        n_world = body @ side
        R['upleg_' + s] = frame_map(r_knee - r_hip, side, knee - hip, n_world)
        R['leg_' + s] = frame_map(r_hock - r_knee, side, hock - knee, n_world)
        R['foot_' + s] = frame_map(shank0, side, ball - hock, n_world)
        heading = rot([0, 1, 0], math.degrees(math.atan2(fwd[0], fwd[2])))
        R['toe_' + s] = heading @ rot([1, 0, 0], curl)

    def aim_neck(self, R, W, target, head_pitch=0.0, head_yaw=0.0, head_roll=0.0):
        """The neck aimed so the head goes toward target; the head turned in the world (pitch +: beak up)."""
        kao = self.P(W, 'kao')
        n0 = self.P(self.rest, 'kuti') - self.P(self.rest, 'kao')
        R['kao'] = frame_map(n0, [1, 0, 0], target - kao, R['c'] @ np.array([1.0, 0, 0]))
        R['kuti'] = rot([0, 1, 0], head_yaw) @ rot([1, 0, 0], -head_pitch) @ rot([0, 0, 1], head_roll)

    def wings(self, R, lift=0.0, spread=0.0, tip=0.0):
        """lift: degrees up about the body's length; spread: the wing swung out from the body; tip: the long
        feathers fanned further out."""
        body = R['sebone2'] if 'sebone2' in R else R['c']
        for s, sign in (('hidari', 1), ('migi', -1)):
            arm = body @ rot([0, 0, 1], lift * sign) @ rot([0, 1, 0], -spread * 0.55 * sign)
            R['arm_' + s] = arm
            R['farm_' + s] = arm @ rot([0, 1, 0], -spread * 0.45 * sign)
            R['te_' + s] = R['farm_' + s] @ rot([0, 1, 0], -tip * sign)

    def tail(self, R, lift=0.0, sway=0.0):
        r = R['c']
        for i in range(1, 8):
            r = r @ rot([1, 0, 0], -lift / 7.0) @ rot([0, 1, 0], sway / 7.0)
            R['o%d' % i] = r

    def body(self, pitch=0.0, roll=0.0, yaw=0.0, chest=0.0):
        """pitch +: nose down."""
        b = rot([0, 1, 0], yaw) @ rot([1, 0, 0], pitch) @ rot([0, 0, 1], roll)
        R = {'c': b, 'kosibone': b, 'sebone1': b, 'sebone2': b @ rot([1, 0, 0], -chest)}
        for s in ('hidari', 'migi'):
            R['mata_' + s] = b
            R['kata_' + s] = R['sebone2']
        return R

    def finish(self, R, offset, feet, head, wings=(0, 0, 0), tail=(0, 0)):
        """feet: per side (ball position, shank tilt, curl); head: (target, pitch, yaw, roll)."""
        self.wings(R, *wings)
        self.tail(R, *tail)
        W = self.positions(R, offset)
        for s, (ball, tilt, curl) in feet.items():
            self.leg(R, W, s, ball, tilt, curl)
        W = self.positions(R, offset)
        self.aim_neck(R, W, *head)
        return R, offset

    def stance(self, s, dz=0.0, lift=0.0):
        b = self.ball0[s].copy()
        b[2] += dz
        b[1] += lift
        return b

    def head_rest(self, dz=0.0, dy=0.0):
        return self.P(self.rest, 'kuti') + [0, dy, dz]

    # ---- actions ------------------------------------------------------------------------------------------------
    def idle(self, u):
        breath = math.sin(2 * math.pi * u)
        yaw = keys(u, [(0, 0), (0.1, 0), (0.14, 32), (0.36, 32), (0.4, 18), (0.58, 18), (0.62, -28), (0.84, -28), (0.88, 0), (1, 0)])
        roll = keys(u, [(0, 0), (0.4, 0), (0.44, 22), (0.56, 22), (0.6, 0), (1, 0)])  # one eye up at something
        dip = keys(u, [(0, 0), (0.62, 0), (0.66, -0.12), (0.84, -0.12), (0.88, 0), (1, 0)])
        R = self.body(pitch=1.5 * breath, chest=1.5 * breath)
        head = self.head_rest(0.05 * breath - 3 * dip, 2.5 * dip + 0.03 * breath)  # a dip leans the neck forward
        ruffle = keys(u, [(0, 0), (0.7, 0), (0.73, 14), (0.76, 0), (1, 0)])
        return self.finish(R, np.array([0, 0.03 * breath, 0]), {s: (self.stance(s), 0, 0) for s in ('hidari', 'migi')},
                           (rot([0, 1, 0], yaw * 0.35) @ (head - self.P(self.rest, 'kao')) + self.P(self.rest, 'kao'), 0, yaw, roll),
                           wings=(ruffle, 0, 0), tail=(2 * breath, 0))

    def sit(self, u):  # the peck
        down = keys(u, [(0, 0), (0.16, 1), (0.66, 1), (0.84, 0), (1, 0)])
        pitch = 48 * down
        drop = -0.5 * down
        k = self.k
        ground = keys(u, [(0, 0.9), (0.16, 0.55), (0.24, 0.38), (0.28, 0.9), (0.36, 0.38), (0.4, 0.9), (0.5, 0.36), (0.55, 0.85), (0.66, 0.85), (1, 0.85)])
        target_down = np.array([0, ground, k['peck_z']])
        R = self.body(pitch=pitch)
        rest_head = self.head_rest()
        target = rest_head + (target_down - rest_head) * down
        shake = keys(u, [(0, 0), (0.86, 0), (0.89, 18), (0.92, -14), (0.95, 0), (1, 0)])
        return self.finish(R, np.array([0, drop, 0]), {s: (self.stance(s), 10 * down, 0) for s in ('hidari', 'migi')},
                           (target, -60 * down, shake, 0), wings=(0, 0, 0), tail=(14 * down, 0))

    def gait(self, u, a, duty, lift, bob, steps=2):
        feet = {}
        for s, ph in (('hidari', 0.0), ('migi', 0.5)):
            p = (u * steps / 2 + ph) % 1.0
            if p < duty:
                dz, up, curl = a - 2 * a * p / duty, 0.0, 0.0
            else:
                q = (p - duty) / (1 - duty)
                dz = -a + 2 * a * ease(q)
                up = lift * math.sin(math.pi * q)
                curl = 55 * math.sin(math.pi * min(q * 1.3, 1.0))
            feet[s] = (self.stance(s, dz, up), 6 * math.sin(2 * math.pi * p), curl)
        # the head held still in the world, then thrust forward: each step
        p = (u * steps) % 1.0
        head_dz = bob * (0.5 - p / 0.75) if p < 0.75 else bob * (-0.5 + (p - 0.75) / 0.25)
        sway = math.sin(2 * math.pi * u * steps / 2)
        return feet, head_dz, sway

    def walk(self, u):
        k = self.k
        feet, head_dz, sway = self.gait(u, k['walk_a'], WALK_DUTY, k['lift'], k['bob'])
        R = self.body(pitch=4, roll=3 * sway, yaw=2 * sway)
        bounce = -0.05 * math.cos(4 * math.pi * u)
        return self.finish(R, np.array([0, bounce, 0]), feet, (self.head_rest(head_dz, -0.05), 0, 0, 0), tail=(3 * math.cos(4 * math.pi * u), 3 * sway))

    def run(self, u):
        k = self.k
        feet, head_dz, sway = self.gait(u, k['run_a'], RUN_DUTY, k['lift'] * 1.4, k['bob'] * 0.3)
        R = self.body(pitch=18, roll=2 * sway)
        flap = math.sin(2 * math.pi * u)  # one beat a loop: the loop is only about 12 frames long, more would strobe
        bounce = -0.08 * math.cos(4 * math.pi * u) + 0.12
        return self.finish(R, np.array([0, bounce, 0]), feet, (self.head_rest(0.35 + head_dz, -0.3), -10, 0, 0),
                           wings=(30 + 48 * flap, 72, 25 + 15 * flap), tail=(-6, 0))

    def brace(self, u):
        if self.kind == 'rooster':
            return self.crow(u)
        return self.scratch(u)

    def crow(self, u):
        flap = keys(u, [(0, 0), (0.03, 1), (0.07, 0.2), (0.11, 1), (0.16, 0), (1, 0)])
        spread = keys(u, [(0, 0), (0.03, 1), (0.16, 1), (0.21, 0), (1, 0)])
        rise = keys(u, [(0, 0), (0.08, 1), (0.84, 1), (0.95, 0), (1, 0)])
        draw = keys(u, [(0, 0), (0.16, 0), (0.24, 1), (0.3, 0), (1, 0)])        # the neck drawn back before the call
        call = keys(u, [(0, 0), (0.26, 0), (0.33, 1), (0.82, 1), (0.92, 0), (1, 0)])
        tremble = math.sin(2 * math.pi * u * 30) * call * 1.5
        R = self.body(pitch=-12 * rise - 6 * call, chest=10 * rise + 8 * call)
        head = self.head_rest(-0.4 * draw + 0.45 * call, 0.35 * rise - 0.2 * draw + 0.15 * call)
        return self.finish(R, np.array([0, 0.22 * rise, 0]), {s: (self.stance(s), -4 * rise, 0) for s in ('hidari', 'migi')},
                           (head, -15 * draw + 38 * call + tremble, 0, 0),
                           wings=(70 * flap + 10 * spread, 75 * spread, 20 * spread), tail=(12 * rise, 0))

    def scratch(self, u):
        feet = {}
        for s, (u0, u1) in (('hidari', (0.0, 0.46)), ('migi', (0.5, 0.96))):
            if u0 <= u <= u1:
                q = min((u - u0) / (u1 - u0) * 2, 1.999) % 1.0  # two rakes
                if q < 0.35:  # up and forward
                    f = q / 0.35
                    dz, up, curl = 0.45 * ease(f), 0.35 * math.sin(math.pi * f), 30 * math.sin(math.pi * f)
                elif q < 0.8:  # raked back along the ground
                    dz, up, curl = 0.45 - 1.15 * ease((q - 0.35) / 0.45), 0.0, 0.0
                else:  # lifted back to its place
                    f = (q - 0.8) / 0.2
                    dz, up, curl = -0.7 + 0.7 * ease(f), 0.25 * math.sin(math.pi * f), 20 * math.sin(math.pi * f)
                feet[s] = (self.stance(s, dz, up), -8 * math.sin(math.pi * q), curl)
            else:
                feet[s] = (self.stance(s), 0, 0)
        R = self.body(pitch=14)
        look = keys(u, [(0, 0), (0.45, 0), (0.48, 1), (0.52, 1), (0.55, 0), (0.95, 0), (0.98, 1), (1, 0)])
        head = self.head_rest(0.2, -0.35 - 0.25 * look)
        return self.finish(R, np.array([0, -0.08, 0]), feet, (head, -25 * look, 0, 0), tail=(4, 0))

    # ---- writing ------------------------------------------------------------------------------------------------
    def trs(self, R, offset):
        """Local TRS of every node (the rest's offsets; turns from the world turns; the root lifted)."""
        W = self.positions(R, offset)
        out = []
        for i in range(self.n):
            name = self.nodes[i].get('name')
            world = W[i][1] @ self.rest_turn[i]
            parent_r = W[self.parent[i]][1] @ self.rest_turn[self.parent[i]] if i in self.parent else np.eye(3)
            local = parent_r.T @ world
            t = self.t[i] + (offset if name == 'c' else 0)
            out.append((t, _m2q(local)))
        return out, W

    def frames(self, action):
        n = ACTIONS[action] * SUB
        return [self.trs(*getattr(self, action)(k / n))[0] for k in range(n + 1)]


def reach(kind, action):
    """How far the body goes in one key of a walk or run (the code plays them as fast as the ground goes by)."""
    k = KINDS[kind]
    a, duty = (k['walk_a'], WALK_DUTY) if action == 'walk' else (k['run_a'], RUN_DUTY)
    return 2 * a / duty / ACTIONS[action]  # each foot's stance (duty of the loop) carries the body 2a


def gltf(rig, kind, add):
    """The .mod.gltf's nodes (the bird's rest) and its own animations."""
    nodes, _ = rig.gltf(lambda *a, **k: 0)
    poser = Poser(rig, kind)
    anims = []
    for action in ACTIONS:
        frames = poser.frames(action)
        times = np.arange(len(frames), dtype=np.float32) / (30.0 * SUB)
        inp = add(times, 5126, 'SCALAR', None, True)
        samplers, channels = [], []
        for node in poser.animated:
            q = np.array([f[node][1] / np.linalg.norm(f[node][1]) for f in frames], np.float32)
            for k in range(1, len(q)):
                if q[k] @ q[k - 1] < 0:
                    q[k] = -q[k]
            samplers.append({'input': inp, 'output': add(q, 5126, 'VEC4'), 'interpolation': 'LINEAR'})
            channels.append({'sampler': len(samplers) - 1, 'target': {'node': node, 'path': 'rotation'}})
        root = poser.idx['c']
        tr = np.array([f[root][0] for f in frames], np.float32)
        samplers.append({'input': inp, 'output': add(tr, 5126, 'VEC3'), 'interpolation': 'LINEAR'})
        channels.append({'sampler': len(samplers) - 1, 'target': {'node': root, 'path': 'translation'}})
        anims.append({'name': action, 'samplers': samplers, 'channels': channels})
    return nodes, anims


def check(rig, kind):
    poser = Poser(rig, kind)
    for action in ACTIONS:
        n = ACTIONS[action] * SUB
        lows, heads, gaps = [], [], []
        for k in range(n + 1):
            R, off = getattr(poser, action)(k / n)
            W = poser.positions(R, off)
            for s in ('hidari', 'migi'):
                lows.append(poser.P(W, 'toe_' + s)[1])
                gaps.append(np.linalg.norm(poser.P(W, 'foot_' + s) - poser.P(W, 'toe_' + s)) - poser.len['foot_' + s])
            heads.append(poser.P(W, 'kuti')[1])
        first, last = poser.frames(action)[0], poser.frames(action)[-1]
        loop = max(float(np.abs(np.abs(a[1] @ b[1]) - 1).max()) for a, b in zip(first, last))
        print('%-6s ball y %.2f..%.2f  head y %.2f..%.2f  loop %.4f  shank %.3f' % (action, min(lows), max(lows), min(heads), max(heads), loop, max(map(abs, gaps))))
        assert min(lows) > poser.ball0['hidari'][1] - 0.05, 'a foot goes under the ground'
        assert loop < 1e-3, 'the action does not end where it starts'
    print('walk reach %.3f, run reach %.3f a key' % (reach(kind, 'walk'), reach(kind, 'run')))


if __name__ == '__main__':
    import bird_rig
    data, kind = sys.argv[1:3]
    rig, *_ = bird_rig.make_rig(data, kind)
    check(rig, kind)
