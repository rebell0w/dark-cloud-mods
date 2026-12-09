"""A sculpted companion's own motions on Xiao's skeleton (rig_shape.Rig, shaped as pet_frame.py frames it): idle,
sit, walk, brace and run made for its species instead of the cat's, written as the .mod.gltf's animations.

Every action is one loop over the time the game gives it (its key range at 30 keys a second: idle 0.33 s, sit 0.33,
walk 0.67, brace 0.33, run 0.53; the game plays them at its own pace). A pose starts from the idle's first frame
(the pose the body was sculpted in), moves the body (root height and tilt, spine), puts each paw where the gait
wants it with two-bone IK (elbows bend back, knees forward, paws flat), then turns head, ears and tail.

Bones not given a channel would take the game's own cat motion, so every bone the cat's motions move gets one.
Used by pet_write.py:  nodes, animations = pet_motion.gltf(rig, species, add)
Self-check / preview:  python pet_motion.py <game data> <species> <out dir>  (OBJ-free: prints paw heights)
"""
import math
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from rig_shape import _m2q, _q2m  # noqa: E402

ACTIONS = {'idle': 10, 'sit': 10, 'walk': 20, 'brace': 10, 'run': 16}  # keys (at 30 a second) each loop takes
SUB = 4  # keys written per game key (the idle plays slowly: companions_town.cpp kCalm)


def unit(v):
    v = np.asarray(v, float)
    n = np.linalg.norm(v)
    return v / n if n > 1e-12 else v


def axis_angle(axis, angle):
    x, y, z = unit(axis)
    c, s = math.cos(angle), math.sin(angle)
    C = 1 - c
    return np.array([[c + x * x * C, x * y * C - z * s, x * z * C + y * s],
                     [y * x * C + z * s, c + y * y * C, y * z * C - x * s],
                     [z * x * C - y * s, z * y * C + x * s, c + z * z * C]])


def between(a, b):
    """The smallest rotation taking direction a to direction b."""
    a, b = unit(a), unit(b)
    v = np.cross(a, b)
    s, c = np.linalg.norm(v), float(a @ b)
    if s < 1e-9:
        return np.eye(3) if c > 0 else axis_angle(np.cross(a, [1, 0, 0]) if abs(a[0]) < 0.9 else np.cross(a, [0, 1, 0]), math.pi)
    return axis_angle(v, math.atan2(s, c))


def ss(x):
    x = min(max(x, 0.0), 1.0)
    return x * x * (3 - 2 * x)


# ---- species: stance and gait ---------------------------------------------------------------------------------
# paw: front contact (x, z offset from the shoulder), hind contact (x, z offset from the hip); wrist/toe heights;
# meta: the hind foot's angle up from the ground (deg); walk/run: stride, lift, stance share, phase of each paw
# (LF, RF, LH, RH), body bob; tail: carriage and wag; ears: 'flop' or 'stand'.
# walk is a trot (diagonal pairs, two beats a loop), run a gallop (a short stance, the body flying between strides);
# the game plays them as fast as the ground goes by (companions_town.cpp Gait, from reach() below), so paws stay put.
SPECIES = {
    'dog': dict(front=(0.42, 0.25), hind=(0.5, -0.1), wrist=0.3, toe=0.17, meta=68,
                walk=dict(stride=1.5, lift=0.38, stance=0.45, phase=(0.0, 0.5, 0.5, 0.0), bob=0.07, pitch=1.2),
                run=dict(stride=2.4, lift=0.6, stance=0.26, phase=(0.5, 0.58, 0.0, 0.08), bob=0.3, pitch=8, flex=16),
                wag=24, wag_idle=26, tail_up=10, ears='flop'),
    'fox': dict(front=(0.36, 0.25), hind=(0.42, -0.12), wrist=0.27, toe=0.15, meta=68,
                walk=dict(stride=1.5, lift=0.34, stance=0.42, phase=(0.0, 0.5, 0.5, 0.0), bob=0.05, pitch=1.0),
                run=dict(stride=2.4, lift=0.6, stance=0.25, phase=(0.5, 0.58, 0.0, 0.08), bob=0.28, pitch=7, flex=15),
                wag=10, wag_idle=8, tail_up=-6, ears='stand'),
    'hare': dict(front=(0.32, 0.3), hind=(0.42, 0.75), wrist=0.24, toe=0.12, meta=7, crouch=0.6, crouch_head=0.85,
                 walk=dict(stride=1.3, lift=0.26, stance=0.42, phase=(0.45, 0.5, 0.0, 0.03), bob=0.18, pitch=-5, flex=7),
                 run=dict(stride=2.2, lift=0.36, stance=0.3, phase=(0.45, 0.52, 0.0, 0.04), bob=0.3, pitch=-7, flex=10),
                 wag=6, wag_idle=4, tail_up=0, ears='stand'),
}


def reach(species, action):
    """How far the body goes in one motion key of a gait (model units): a paw planted for the stance share of the loop
    slides back one stride under it."""
    g = SPECIES[species][action]
    return g['stride'] / (g['stance'] * ACTIONS[action])
LEGS = (('arm_hidari', 'farm_hidari', 'te_hidari', None, 1, True), ('arm_migi', 'farm_migi', 'te_migi', None, -1, True),
        ('upleg_hidari', 'leg_hidari', 'foot_hidari', 'toe_hidari', 1, False),
        ('upleg_migi', 'leg_migi', 'foot_migi', 'toe_migi', -1, False))


class Poser:
    def __init__(self, rig, species, variant=''):
        self.rig, self.sp = rig, SPECIES[species]
        self.species = species
        self.variant = variant  # 'bed': the dog asleep in its bed in Toan's house (the opening), see bed()
        self.n = len(rig.game['nodes'])
        self.idx = rig.index
        self.parent = rig.parent
        self.base = [[t.copy(), r.copy(), s.copy()] for t, r, s in rig.pose(True, 'idle', 0)]
        self.root = rig.root
        if 'crouch' in self.sp:  # rests low on its haunches, its front up on straight legs (the hare)
            W = self.worlds(self.base)
            self.settle(self.base, self.sp['crouch'] * W[self.idx['upleg_hidari']][1, 3], self.sp.get('crouch_head', 0.8))
        W = self.worlds(self.base)
        self.shoulder = {s: W[self.idx['arm_' + s]][:3, 3].copy() for s in ('hidari', 'migi')}
        self.hip = {s: W[self.idx['upleg_' + s]][:3, 3].copy() for s in ('hidari', 'migi')}
        # every bone the cat's motions move gets a channel (else it would take the cat's own motion)
        self.moved = sorted({node for _, chans in rig.anims for node, *_ in chans})

    def worlds(self, trs):
        return self.rig.worlds(trs, list(range(self.n)))

    def P(self, W, name):
        return W[self.idx[name]][:3, 3]

    def turn(self, trs, name, R):
        """Turn a node by R (in the model's space) about its own joint."""
        W = self.worlds(trs)
        i = self.idx[name]
        Rp = W[self.parent[i]][:3, :3] if i in self.parent else np.eye(3)
        new = R @ W[i][:3, :3]
        trs[i][1] = _m2q(Rp.T @ new)
        return trs

    def aim(self, trs, name, child, target):
        W = self.worlds(trs)
        a = self.P(W, name)
        return self.turn(trs, name, between(self.P(W, child) - a, target - a))

    def aim_x(self, trs, name, direction):
        W = self.worlds(trs)
        return self.turn(trs, name, between(W[self.idx[name]][:3, 0], direction))

    def two_bone(self, trs, a, b, c, target, pole):
        W = self.worlds(trs)
        A, B, C = self.P(W, a), self.P(W, b), self.P(W, c)
        l1, l2 = np.linalg.norm(B - A), np.linalg.norm(C - B)
        d = target - A
        dist = np.clip(np.linalg.norm(d), abs(l1 - l2) + 1e-3, (l1 + l2) * 0.999)
        dn = unit(d)
        pn = unit(pole - (pole @ dn) * dn)
        cosA = (l1 * l1 + dist * dist - l2 * l2) / (2 * l1 * dist)
        knee = A + dn * l1 * cosA + pn * l1 * math.sqrt(max(1 - cosA * cosA, 0))
        self.aim(trs, a, b, knee)
        self.aim(trs, b, c, A + dn * dist)
        return trs

    def leg(self, trs, leg, contact, tilt=0.0, meta=None):
        """One leg's paw at contact (on the ground at y 0, or lifted), the paw tipped down by tilt (radians)."""
        a, b, c, d, s, front = leg
        sp = self.sp
        fwd = np.array([0, -math.sin(tilt), math.cos(tilt)])
        if front:
            wrist = contact + np.array([0, sp['wrist'], -0.08])
            self.two_bone(trs, a, b, c, wrist, np.array([0, 0.1, -1.0]))
            self.aim_x(trs, c, fwd)
        else:
            W = self.worlds(trs)
            l3 = np.linalg.norm(self.P(W, d) - self.P(W, c))
            m = math.radians(sp['meta'] if meta is None else meta) + tilt * 0.6
            toe = contact + np.array([0, sp['toe'], 0])
            hock = toe + l3 * np.array([0, math.sin(m), -math.cos(m)])
            self.two_bone(trs, a, b, c, hock, np.array([0, 0.1, 1.0]))
            self.aim(trs, c, d, toe)
            self.aim_x(trs, d, fwd)
        return trs

    def stance(self, leg):
        a, _, _, _, s, front = leg
        side = 'hidari' if s > 0 else 'migi'
        x, dz = self.sp['front' if front else 'hind']
        root = (self.shoulder if front else self.hip)[side]
        return np.array([x * s, 0.0, root[2] + dz])

    # ---- one pose ---------------------------------------------------------------------------------------------
    def pose(self, action, u):
        """The pose at u (0..1) through an action's loop: a list of local TRS, one a node."""
        sp = self.sp
        trs = [[t.copy(), r.copy(), s.copy()] for t, r, s in self.base]
        w = 2 * math.pi * u
        X, Y = np.array([1.0, 0, 0]), np.array([0, 1.0, 0])
        root = self.root
        gait = None
        head_nod = head_turn = 0.0
        tail_lift, wag = 0.0, 0.0
        ear = 0.0
        paws = {}
        if action == 'idle':  # (a slow loop, about 3 s) two breaths, a look off to one side that holds, an ear flick
            trs[root][0] = trs[root][0] + [0, 0.02 * math.sin(2 * w), 0]
            trs = self.turn(trs, 'sebone2', axis_angle(X, math.radians(1.2 * math.sin(2 * w))))
            look = math.sin(w)
            head_turn = 16 * look * abs(look)  # eases into the look and lingers there
            head_nod = 2.5 * math.sin(2 * w + 0.6) - 3 * max(0.0, -look)
            wag = sp['wag_idle'] * 0.6 * math.sin(2 * w)
            ear = 0.6 * math.sin(w + 0.5) + 1.4 * math.exp(-((u - 0.72) / 0.035) ** 2)
            for leg in LEGS:
                paws[leg] = self.stance(leg)
        elif action == 'brace':  # crouched forward, alert: a play bow for the dog, a crouch for the others
            depth = 0.5 + 0.08 * math.sin(w)
            trs = self.turn(trs, 'c', axis_angle(X, math.radians(9 * depth)))
            trs[root][0] = trs[root][0] + [0, -0.45 * depth, 0]
            head_nod = -10
            wag = sp['wag'] * 1.3 * math.sin(2 * w)
            tail_lift = 15
            ear = 1.0
            for leg in LEGS:
                p = self.stance(leg)
                paws[leg] = p + ([0, 0, 0.45] if leg[5] else [0, 0, -0.1])
        elif action == 'sit':
            tail_lift = 1.2 * self.sit(trs, paws, w)  # the tail laid back along the ground, not into it
            head_turn = 5 * math.sin(w)
            wag = sp['wag_idle'] * 0.7 * math.sin(2 * w)
            ear = 0.5 * math.sin(w)
        else:
            gait = sp[action]
            g = gait
            bob = g['bob'] * (math.cos(2 * w) if action == 'walk' and self.species != 'hare' else math.cos(w))
            trs[root][0] = trs[root][0] + [0, bob - g['bob'] * 0.5, 0]
            pitch = g['pitch'] * math.sin(w + (0 if action == 'walk' and self.species != 'hare' else 0.8))
            trs = self.turn(trs, 'c', axis_angle(X, math.radians(pitch)))
            if 'flex' in g:  # the spine curls and stretches with the bound
                trs = self.turn(trs, 'kosibone', axis_angle(X, math.radians(g['flex'] * math.sin(w + 0.4))))
                trs = self.turn(trs, 'sebone2', axis_angle(X, math.radians(-g['flex'] * 0.6 * math.sin(w + 0.4))))
            head_nod = -pitch * 0.7 + (2 if action == 'walk' else 4) * math.sin(2 * w)
            wag = sp['wag'] * math.sin(w)
            tail_lift = 6 if action == 'run' else 0
            ear = (1.6 if action == 'run' else 0.8) * math.sin(2 * w)
            for k, leg in enumerate(LEGS):
                p = (u + g['phase'][k]) % 1.0
                base = self.stance(leg)
                if p < g['stance']:  # planted: slides back under the moving body
                    t = p / g['stance']
                    z, y, tilt = (0.5 - t) * g['stride'], 0.0, -0.25 * max(0, t - 0.7) / 0.3
                else:  # swung forward, lifted, the paw curled
                    t = (p - g['stance']) / (1 - g['stance'])
                    z = (-0.5 + ss(t)) * g['stride']
                    y = g['lift'] * math.sin(math.pi * t)
                    tilt = 0.9 * math.sin(math.pi * min(t * 1.3, 1.0))
                paws[leg] = (base + [0, y, z], tilt)
        # legs
        for leg in LEGS:
            p = paws[leg]
            contact, tilt, *meta = (p if isinstance(p, tuple) else (p, 0.0))
            self.leg(trs, leg, contact, tilt, *meta)
        # head
        if head_nod or head_turn:
            trs = self.turn(trs, 'kao', axis_angle(X, math.radians(head_nod)) @ axis_angle(Y, math.radians(head_turn)))
        # ears
        for s, name in ((1, 'mimi_hidari'), (-1, 'mimi_migi')):
            if sp['ears'] == 'flop':
                trs = self.turn(trs, name, axis_angle(X, math.radians(8 * ear)))
            else:
                trs = self.turn(trs, name, axis_angle([0, 0, 1], math.radians(5 * ear * s)))
        # tail: carried at its height, wagging side to side, each bone a little after the one before
        self.tail(trs, w, action, wag, tail_lift)
        return trs

    def tail(self, trs, w, action, wag, lift):
        X, Y = np.array([1.0, 0, 0]), np.array([0, 1.0, 0])
        rate = 2 if action in ('idle', 'sit', 'brace') else 1
        lift = lift + self.sp['tail_up']
        for k in range(1, 8):
            name = 'o%d' % k
            if name not in self.idx:
                continue
            a = wag / 3.0 * math.sin(rate * w - 0.45 * (k - 1))
            up = lift / 3.0 if k <= 3 else 0.0
            trs = self.turn(trs, name, axis_angle(Y, math.radians(a)) @ axis_angle(X, math.radians(-up)))
        return trs

    def settle(self, trs, hip_y, head=0.7, fold=1.0):
        """Hips set down at hip_y and the body tipped nose-up about them just so far that the straight front legs
        stand on the ground; the head turned back down by `head` of that tip. Returns the tip (degrees)."""
        X = np.array([1.0, 0, 0])
        i = self.root
        W = self.worlds(trs)
        reach = sum(np.linalg.norm(self.P(W, b) - self.P(W, a)) for a, b in (('arm_hidari', 'farm_hidari'), ('farm_hidari', 'te_hidari')))
        shoulder_y = 0.94 * reach * fold + self.sp['wrist']  # fold < 1: front legs bent under the chest
        hip = (self.P(W, 'upleg_hidari') + self.P(W, 'upleg_migi')) / 2
        base = [[t.copy(), r.copy(), s.copy()] for t, r, s in trs]

        def place(tip):
            out = [[t.copy(), r.copy(), s.copy()] for t, r, s in base]
            out = self.turn(out, 'c', axis_angle(X, math.radians(-tip)))
            W2 = self.worlds(out)
            hip2 = (self.P(W2, 'upleg_hidari') + self.P(W2, 'upleg_migi')) / 2
            out[i][0] = out[i][0] + (hip - hip2) + [0, hip_y - hip[1], 0]
            return out, self.P(self.worlds(out), 'arm_hidari')[1]

        lo, hi = -30.0, 75.0
        for _ in range(30):
            mid = (lo + hi) / 2
            lo, hi = (mid, hi) if place(mid)[1] < shoulder_y else (lo, mid)
        tip = (lo + hi) / 2
        trs[:] = place(tip)[0]
        trs[:] = self.turn(trs, 'kao', axis_angle(X, math.radians(tip * head)))
        return tip

    def sit(self, trs, paws, w):
        """On its haunches: rump down near the ground, chest up just so far that the straight front legs stand on
        it, hind paws drawn forward under the thighs, hocks flat. The hare loafs instead: settled lower, its
        forelegs folded with the paws tucked forward under its chin."""
        hare = self.species == 'hare'
        frac = {'dog': 0.42, 'fox': 0.42, 'hare': 0.85}[self.species]
        tip = self.settle(trs, frac * self.hip['hidari'][1], 1.0 if hare else 0.7, 0.55 if hare else 1.0)
        trs[self.root][0] = trs[self.root][0] + [0, 0.02 * math.sin(w), 0]
        W = self.worlds(trs)
        for leg in LEGS:
            p = self.stance(leg)
            if leg[5]:  # under the shoulder, a little ahead
                sh = self.P(W, leg[0])
                paws[leg] = np.array([p[0], 0.0, sh[2] + (0.6 if hare else 0.2)])
            else:  # hock flat on the ground just behind the hip, the paw ahead of it
                hip = self.P(W, leg[0])
                l3 = np.linalg.norm(self.P(W, leg[3]) - self.P(W, leg[2]))
                paws[leg] = (np.array([p[0] + 0.08 * leg[4], 0.0, hip[2] + 0.85 * l3]), 0.0, 6.0)
        return tip

    # ---- the bed (the opening's house scene) ----------------------------------------------------------------------
    # Slots: idle = asleep in a sploot (flat on its belly, chin on its front paws, hind legs stretched out behind like
    # a frog), sit = the "huh?" look at the door: head up and cocked, one ear up, tail thumping. The other three as
    # idle. Model y 0 is the cushion's top (the game stands the dog on it); the dog faces +z.
    BED = dict(belly=0.15, neck=12.0, chin=10.0, sigh=4.0)

    def bed(self, action, u):
        B = self.BED
        trs = [[t.copy(), r.copy(), s.copy()] for t, r, s in self.base]
        w = 2 * math.pi * u
        X, Y, Z = np.eye(3)
        peek = action == 'sit'
        root = self.root
        breath = math.sin(w)
        # flat down: the chest a touch lower than the hips, breathing (a slow sigh asleep)
        trs = self.turn(trs, 'c', axis_angle(X, math.radians(3)))
        trs = self.turn(trs, 'sebone2', axis_angle(X, math.radians((1.0 if peek else B['sigh']) * breath)))
        W = self.worlds(trs)
        low = min(self.P(W, n)[1] for n in ('c', 'kosibone', 'sebone1', 'sebone2'))
        trs[root][0] = trs[root][0] + [0, B['belly'] + 0.9 - low + 0.04 * breath, 0]
        W = self.worlds(trs)
        # front legs flat out ahead, paws side by side; hind legs straight out behind, soles up
        for leg in LEGS:
            a, b, c, d, s, front = leg
            J = self.P(W, a)
            l = sum(np.linalg.norm(self.P(W, q) - self.P(W, p)) for p, q in ((a, b), (b, c)))
            if front:
                paw = np.array([0.45 * s, 0.35, J[2] + 0.62 * l])
                self.two_bone(trs, a, b, c, paw, np.array([0.4 * s, 0.3, -1.0]))
                self.aim_x(trs, c, np.array([0.1 * s, -0.15, 1.0]))
            else:
                twitch = 0.0 if peek or s > 0 else 0.3 * max(0.0, math.sin(2 * w)) ** 8  # a dream twitch
                hock = np.array([J[0] + 0.45 * s, 0.3 + twitch, J[2] - 0.8 * l])
                self.two_bone(trs, a, b, c, hock, np.array([0.4 * s, -1.0, 0.0]))
                l3 = np.linalg.norm(self.P(self.worlds(trs), d) - self.P(self.worlds(trs), c))
                self.aim(trs, c, d, hock + [0.05 * s, 0.12, -l3])
                self.aim_x(trs, d, np.array([0.1 * s, 0.25, -1.0]))
            W = self.worlds(trs)
        if peek:  # head up off the paws, cocked, looking at the door
            trs = self.turn(trs, 'sebone2', axis_angle(X, math.radians(-12)))
            trs = self.turn(trs, 'kao', axis_angle(Z, math.radians(24 + 4 * math.sin(w))) @ axis_angle(X, math.radians(-10)))
        else:  # chin down on the paws, the head a little on its side
            trs = self.turn(trs, 'sebone2', axis_angle(X, math.radians(B['neck'])))
            trs = self.turn(trs, 'kao', axis_angle(Z, math.radians(-12)) @ axis_angle(X, math.radians(B['chin'] + breath)))
        W = self.worlds(trs)
        for s, name in ((1, 'mimi_hidari'), (-1, 'mimi_migi')):
            side = np.sign(self.P(W, name)[0] - self.P(W, 'kao')[0]) or s
            up = peek and s > 0
            tip = np.array([0.25 * side, 1.0, -0.2]) if up else np.array([0.85 * side, -0.7, -0.2 + 0.1 * math.sin(w + s)])
            self.aim_x(trs, name, -tip)  # an ear's x axis runs from its tip to its root
        # the tail flat behind; a slow sweep asleep, thumping while it looks
        wag = 28 * math.sin(3 * w) if peek else 10 * math.sin(w)
        for k in range(1, 8):
            name = 'o%d' % k
            if name in self.idx:
                down = -35 if k == 1 else -4
                trs = self.turn(trs, name, axis_angle(X, math.radians(down)) @ axis_angle(Y, math.radians(wag / 4.0)))
        return trs

    def frames(self, action):
        n = ACTIONS[action] * SUB
        if self.variant == 'bed':
            return [self.bed(action, k / n) for k in range(n + 1)]
        return [self.pose(action, k / n) for k in range(n + 1)]


def gltf(rig, species, add, variant=''):
    """The .mod.gltf's nodes (the rig's shaped rest) and the species' own animations."""
    nodes, _ = rig.gltf(lambda *a, **k: 0)
    poser = Poser(rig, species, variant)
    anims = []
    for action, keys in ACTIONS.items():
        frames = poser.frames(action)
        times = np.arange(len(frames), dtype=np.float32) / (30.0 * SUB)
        samplers, channels = [], []
        inp = add(times, 5126, 'SCALAR', None, True)
        for node in sorted(set(poser.moved) | {poser.root} | {poser.idx[n] for n in poser.idx if n and (n.startswith('o') or n.startswith('mimi'))}):
            q = np.array([f[node][1] / np.linalg.norm(f[node][1]) for f in frames], np.float32)
            for k in range(1, len(q)):  # one hemisphere, so the keys turn the short way
                if q[k] @ q[k - 1] < 0:
                    q[k] = -q[k]
            samplers.append({'input': inp, 'output': add(q, 5126, 'VEC4'), 'interpolation': 'LINEAR'})
            channels.append({'sampler': len(samplers) - 1, 'target': {'node': node, 'path': 'rotation'}})
        tr = np.array([f[poser.root][0] for f in frames], np.float32)
        samplers.append({'input': inp, 'output': add(tr, 5126, 'VEC3'), 'interpolation': 'LINEAR'})
        channels.append({'sampler': len(samplers) - 1, 'target': {'node': poser.root, 'path': 'translation'}})
        anims.append({'name': action, 'samplers': samplers, 'channels': channels})
    return nodes, anims


def main():
    import pet_frame
    data, species = sys.argv[1:3]
    game, _, acc = pet_frame.load(data)
    rig, *_ = pet_frame.rig_for(species, game, acc)
    poser = Poser(rig, species)
    for action in ACTIONS:
        lows = []
        for trs in poser.frames(action):
            W = poser.worlds(trs)
            lows.append([round(float(poser.P(W, n)[1]), 2) for n in ('te_hidari', 'te_migi', 'toe_hidari', 'toe_migi')])
        print(action, 'paw joint heights min', np.min(lows, 0), 'max', np.max(lows, 0))


if __name__ == '__main__':
    main()
