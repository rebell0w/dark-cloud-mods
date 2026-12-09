"""A companion's body sculpted from scratch on its frame (pet_frame.py): smooth shapes (balls, egg shapes, round
cones, rings) placed on the posed joints and melted together, meshed by surface nets, each point painted by the
species' coat. Nothing comes from Xiao's mesh: only the skeleton it moves on.

usage: python pet_shapes.py <frame.json> <out.npz> [variant]      (variant: bandana, for the Inseparable dog)
out.npz: points (game space, posed as the frame), triangles, colour (sRGB 0..1 a point).
pet_write.py imports parts() to weigh the final points to their bones.
"""
import json
import math
import sys

import numpy as np


def unit(v):
    v = np.asarray(v, float)
    return v / np.linalg.norm(v)


# ---- shapes: each a signed distance (outside +) and a bounding box --------------------------------------------
class Shape:
    lo = hi = None

    def box(self):
        return self.lo, self.hi


class Ball(Shape):
    def __init__(self, c, r):
        self.c, self.r = np.asarray(c, float), float(r)
        self.lo, self.hi = self.c - r, self.c + r

    def d(self, P):
        return np.linalg.norm(P - self.c, axis=-1) - self.r


class Egg(Shape):
    """An ellipsoid: centre, radii along the frame's axes (R columns: its x, y, z)."""

    def __init__(self, c, radii, R=np.eye(3)):
        self.c, self.r, self.R = np.asarray(c, float), np.asarray(radii, float), np.asarray(R, float)
        ext = np.abs(self.R) @ self.r
        self.lo, self.hi = self.c - ext, self.c + ext

    def d(self, P):
        q = (P - self.c) @ self.R
        k0 = np.linalg.norm(q / self.r, axis=-1)
        k1 = np.linalg.norm(q / (self.r * self.r), axis=-1)
        return k0 * (k0 - 1.0) / np.maximum(k1, 1e-9)


class Cone(Shape):
    """A round cone: a ball of ra at a swept to a ball of rb at b (Inigo Quilez's sdRoundCone)."""

    def __init__(self, a, b, ra, rb):
        self.a, self.b, self.ra, self.rb = np.asarray(a, float), np.asarray(b, float), float(ra), float(rb)
        self.lo = np.minimum(self.a - ra, self.b - rb)
        self.hi = np.maximum(self.a + ra, self.b + rb)

    def d(self, P):
        ba = self.b - self.a
        l2 = ba @ ba
        rr = self.ra - self.rb
        a2 = l2 - rr * rr
        il2 = 1.0 / l2
        pa = P - self.a
        y = pa @ ba
        z = y - l2
        xv = pa * l2 - y[..., None] * ba
        x2 = np.einsum('...i,...i->...', xv, xv)
        y2 = y * y * l2
        z2 = z * z * l2
        k = np.sign(rr) * rr * rr * x2
        out = (np.sqrt(np.maximum(x2 * a2 * il2, 0)) + y * rr) * il2 - self.ra
        m1 = np.sign(z) * a2 * z2 > k
        m2 = np.sign(y) * a2 * y2 < k
        out = np.where(m1, np.sqrt(np.maximum(x2 + z2, 0)) * il2 - self.rb, out)
        out = np.where(m2 & ~m1, np.sqrt(np.maximum(x2 + y2, 0)) * il2 - self.ra, out)
        return out


class Ring(Shape):
    """A torus: centre, the axis it goes round, its radius and its tube's."""

    def __init__(self, c, axis, R, r):
        self.c, self.n, self.R, self.r = np.asarray(c, float), unit(axis), float(R), float(r)
        e = R + r
        self.lo, self.hi = self.c - e, self.c + e

    def d(self, P):
        q = P - self.c
        h = q @ self.n
        rad = np.linalg.norm(q - h[..., None] * self.n, axis=-1)
        return np.sqrt((rad - self.R) ** 2 + h * h) - self.r


class Squash(Shape):
    """A shape pressed flat across a plane through c (normal n) to `factor` of its thickness: an ear, a lip."""

    def __init__(self, shape, c, n, factor):
        self.s, self.c, self.n, self.f = shape, np.asarray(c, float), unit(n), float(factor)
        self.lo, self.hi = shape.lo, shape.hi

    def d(self, P):
        h = (P - self.c) @ self.n
        return self.s.d(P + (1.0 / self.f - 1.0) * h[..., None] * self.n) * self.f


def smin(a, b, k):
    h = np.clip(0.5 + 0.5 * (b - a) / k, 0, 1)
    return b + (a - b) * h - k * h * (1 - h)


def smax(a, b, k):
    return -smin(-a, -b, k)


class Part:
    """A shape in the sculpt: how it joins (melt width k; 'cut' carves), its paint tag and the bones it may move with."""

    def __init__(self, shape, tag, bones, k=0.1, op='add'):
        self.shape, self.tag, self.bones, self.k, self.op = shape, tag, list(bones), float(k), op


# ---- meshing ------------------------------------------------------------------------------------------------
def field(parts, h):
    lo = np.min([p.shape.lo - p.k for p in parts if p.op == 'add'], 0) - 4 * h
    hi = np.max([p.shape.hi + p.k for p in parts if p.op == 'add'], 0) + 4 * h
    n = np.ceil((hi - lo) / h).astype(int) + 1
    F = np.full(n, 1e3, np.float32)
    for p in parts:
        blo = np.floor((p.shape.lo - p.k - 2 * h - lo) / h).astype(int)
        bhi = np.ceil((p.shape.hi + p.k + 2 * h - lo) / h).astype(int) + 1
        blo, bhi = np.clip(blo, 0, n), np.clip(bhi, 0, n)
        if np.any(bhi <= blo):
            continue
        axes = [lo[i] + h * np.arange(blo[i], bhi[i]) for i in range(3)]
        P = np.stack(np.meshgrid(*axes, indexing='ij'), -1)
        d = p.shape.d(P).astype(np.float32)
        sl = tuple(slice(blo[i], bhi[i]) for i in range(3))
        F[sl] = smin(F[sl], d, p.k) if p.op == 'add' else smax(F[sl], -d, p.k)
    return F, lo


def surface_nets(F, lo, h):
    """Points (one a cell the surface crosses, the mean of its edge crossings) and the triangles between them."""
    inside = F < 0
    nx, ny, nz = F.shape
    acc = np.zeros((nx - 1, ny - 1, nz - 1, 3))
    cnt = np.zeros((nx - 1, ny - 1, nz - 1))
    quads = []
    for ax in range(3):
        a = [slice(None)] * 3
        b = [slice(None)] * 3
        a[ax], b[ax] = slice(0, -1), slice(1, None)
        f0, f1 = F[tuple(a)], F[tuple(b)]
        cross = inside[tuple(a)] != inside[tuple(b)]
        idx = np.argwhere(cross)
        t = f0[cross] / (f0[cross] - f1[cross])
        pos = idx.astype(float)
        pos[:, ax] += t
        pos = lo + pos * h
        o1, o2 = [i for i in range(3) if i != ax]
        # the four cells round this edge
        cells = []
        for d1, d2 in ((0, 0), (1, 0), (1, 1), (0, 1)):
            c = idx.copy()
            c[:, o1] -= d1
            c[:, o2] -= d2
            cells.append(c)
        ok = np.all([(c >= 0).all(1) & (c[:, 0] < nx - 1) & (c[:, 1] < ny - 1) & (c[:, 2] < nz - 1) for c in cells], 0)
        for c in cells:
            np.add.at(acc, (c[ok, 0], c[ok, 1], c[ok, 2]), pos[ok])
            np.add.at(cnt, (c[ok, 0], c[ok, 1], c[ok, 2]), 1)
        flip = inside[tuple(a)][cross][ok]  # inside at the low end: the surface faces +ax
        quads.append((np.stack([c[ok] for c in cells], 1), flip, ax))
    has = cnt > 0
    vid = np.full(cnt.shape, -1, np.int64)
    vid[has] = np.arange(has.sum())
    V = acc[has] / cnt[has][:, None]
    tris = []
    for cells, flip, ax in quads:
        q = vid[cells[..., 0], cells[..., 1], cells[..., 2]]  # (m, 4)
        # the winding that faces +ax for the order (0,0),(1,0),(1,1),(0,1) in (o1, o2): o1 x o2 = +ax when (o1, o2, ax)
        # is a cyclic order of (x, y, z)
        o1, o2 = [i for i in range(3) if i != ax]
        cyclic = (o1 - ax) % 3 == 1
        q = np.where((flip == cyclic)[:, None], q, q[:, ::-1])
        d02 = np.linalg.norm(V[q[:, 0]] - V[q[:, 2]], axis=1)
        d13 = np.linalg.norm(V[q[:, 1]] - V[q[:, 3]], axis=1)
        s = d02 <= d13
        tris.append(np.where(s[:, None], q[:, [0, 1, 2]], q[:, [0, 1, 3]]))
        tris.append(np.where(s[:, None], q[:, [0, 2, 3]], q[:, [1, 2, 3]]))
    T = np.concatenate(tris)
    return V, T


def onto_surface(V, parts, steps=3, eps=1e-3):
    """Each point moved onto the melted surface (Newton steps on the field)."""
    def f(P):
        d = np.full(len(P), 1e3)
        for p in parts:
            m = np.all((P >= p.shape.lo - p.k - 0.1) & (P <= p.shape.hi + p.k + 0.1), 1)
            if not m.any():
                continue
            dd = p.shape.d(P[m])
            d[m] = smin(d[m], dd, p.k) if p.op == 'add' else smax(d[m], -dd, p.k)
        return d
    for _ in range(steps):
        d = f(V)
        g = np.stack([(f(V + e) - d) / eps for e in np.eye(3) * eps], 1)
        gl = np.maximum((g * g).sum(1), 1e-6)
        step = g * (d / gl)[:, None]
        n = np.linalg.norm(step, axis=1)
        step *= np.minimum(1, 0.02 / np.maximum(n, 1e-9))[:, None]
        V = V - step
    return V


def tag_distances(V, parts):
    """The distance from every point to each paint tag's shapes (the nearest of them)."""
    tags = sorted(set(p.tag for p in parts))
    D = np.full((len(V), len(tags)), 1e3)
    for p in parts:
        m = np.all((V >= p.shape.lo - 0.3) & (V <= p.shape.hi + 0.3), 1)
        if m.any():
            j = tags.index(p.tag)
            d = p.shape.d(V[m])
            # a point inside a shape lies on a cut into it: the cut paints what it carved
            D[m, j] = np.minimum(D[m, j], np.maximum(d, 0) if p.op == 'add' else np.abs(d) - 0.01)
    return tags, D


def smooth(V, T, rounds=4, lam=0.5, mu=-0.53):
    """Taubin smoothing (no shrink): surface nets leaves a faint terrace on gentle slopes."""
    n = len(V)
    e = np.concatenate([T[:, [0, 1]], T[:, [1, 2]], T[:, [2, 0]]])
    e = np.concatenate([e, e[:, ::-1]])
    deg = np.bincount(e[:, 0], minlength=n).astype(float)
    for _ in range(rounds):
        for f in (lam, mu):
            s = np.zeros_like(V)
            np.add.at(s, e[:, 0], V[e[:, 1]])
            V = V + f * (s / np.maximum(deg, 1)[:, None] - V)
    return V


# ---- the frame ------------------------------------------------------------------------------------------------
class Frame:
    def __init__(self, path):
        d = json.load(open(path))
        self.species = d['species']
        self.M = {n: np.array(m) for n, m in d['joints'].items()}
        self.parent = d['parent']

    def J(self, n):
        return self.M[n][:3, 3].copy()

    def X(self, n):  # the bone's own x (Xiao's bones point down it)
        return unit(self.M[n][:3, 0])

    hs = 1.0  # the head's scale (a species sets it before sculpting)

    def head(self):
        """The head's frame (forward to the mouth, up, left) and a point maker in it (in head units, times hs)."""
        K = self.J('kao')
        hs = self.hs
        F = unit(self.J('kuti') - K)
        U = unit(np.array([0, 1.0, 0]) - F[1] * F)
        S = np.cross(U, F)  # +x is Xiao's left (hidari)
        R = np.stack([S, U, F], 1)
        return K, R, (lambda f, u, s=0.0: K + hs * (f * F + u * U + s * S))


def side(name, s):
    return name + ('_hidari' if s > 0 else '_migi')


def paw(fr, joint, s, length, width, up=0.13, toes=True, tag='paw', k=0.05):
    """A paw from the wrist (te) or the toe joint, lying along that bone, its sole on the ground."""
    W = fr.J(joint)
    X = fr.X(joint)
    X = unit(X - 0.6 * min(X[1], 0) * np.array([0, 1, 0]))
    D = unit(np.cross([1.0, 0, 0], X))  # down, across the paw
    S = np.cross(X, D) * -1  # sideways (+x)
    R = np.stack([S, -D, X], 1)
    c = W + X * length * 0.55 + D * 0.06
    out = [Part(Egg(c, (width, up, length), R), tag, [joint], k)]
    if toes:
        for o in (-0.62, -0.21, 0.21, 0.62):
            t = c + X * length * 0.72 + S * o * width * 0.95 + D * up * 0.25
            out.append(Part(Ball(t, width * 0.42), tag, [joint], 0.04))
    return out


# ---- the dog ----------------------------------------------------------------------------------------------------
TAN = np.array([0.80, 0.54, 0.27])
WHITE = np.array([0.97, 0.94, 0.87])
SADDLE = np.array([0.25, 0.17, 0.11])
EAR = np.array([0.58, 0.35, 0.17])
NOSE = np.array([0.06, 0.05, 0.05])
COLLAR = np.array([0.13, 0.33, 0.72])
BRASS = np.array([0.88, 0.70, 0.30])
RED = np.array([0.80, 0.13, 0.11])
IRIS = np.array([0.20, 0.11, 0.05])


def thigh(U, L, s, r0, r1):
    """A hind thigh: flat-sided muscle from inside the croup to the stifle. The hip joint stands wide of the body
    (Xiao's rig), so its top is tucked in under the croup instead of bulging out from it as a ball."""
    top = U + np.array([-0.28 * s, 0.08, 0.0])
    return Squash(Cone(top, L, r0, r1), (top + L) / 2, np.array([1.0, 0.0, 0.0]), 0.72)


def upper_arm(A, E, s, r0, r1):
    """An upper arm from the shoulder blade to the elbow, its top tucked in against the chest (the shoulder joint
    stands wide of the body, as the hip does) and flat-sided."""
    top = A + np.array([-0.2 * s, -0.05, 0.0])
    return Squash(Cone(top, E, r0, r1), (top + E) / 2, np.array([1.0, 0.0, 0.0]), 0.78)


# Eye centres in the head's frame (forward, up, side), shared by the sculpt and its paint.
def DOG_EYE(H, s):
    return H(0.44, 0.1, 0.25 * s)


def FOX_EYE(H, s):
    return H(0.38, 0.1, 0.21 * s)


def HARE_EYE(H, s):
    return H(0.2, 0.1, 0.34 * s)


def ss(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0, 1)
    return t * t * (3 - 2 * t)


def dog(fr, variant=''):
    parts = []
    add = parts.append
    fr.hs = 1.3
    K, HR, H = fr.head()
    z = fr.hs

    def Eg(c, r):  # an egg in the head's frame, its radii in head units
        return Egg(c, np.array(r) * z, HR)
    spine = ['sebone1', 'sebone2', 'kosibone']
    # body: deep chest, withers, the ribs running back into a tucked waist, a rounded croup
    add(Part(Egg([0, 2.86, 1.2], (0.72, 0.88, 0.8)), 'fur', ['sebone2', 'arm_hidari', 'arm_migi'], 0.25))
    add(Part(Egg([0, 3.42, 0.95], (0.4, 0.26, 0.5)), 'fur', ['sebone2', 'sebone1'], 0.25))
    add(Part(Cone([0, 2.98, 0.7], [0, 3.22, -0.95], 0.7, 0.5), 'fur', spine, 0.25))
    add(Part(Egg([0, 3.22, -1.45], (0.78, 0.6, 0.74)), 'fur', ['kosibone', 'upleg_hidari', 'upleg_migi'], 0.3))
    # neck up to the head
    n0, n1 = np.array([0, 3.25, 1.25]), H(-0.28, -0.22)
    add(Part(Cone(n0, n1, 0.56, 0.4), 'fur', ['sebone2', 'kao'], 0.2))
    # head: skull, brows over a clear stop, a long muzzle with hanging lips, a jaw, a black nose
    add(Part(Eg(H(0.0, 0.12), (0.47, 0.45, 0.5)), 'fur', ['kao'], 0.14 * z))
    for s in (1, -1):
        add(Part(Eg(H(0.34, 0.22, 0.16 * s), (0.15, 0.11, 0.15)), 'fur', ['kao'], 0.12 * z))  # brows
        add(Part(Eg(H(0.24, -0.1, 0.28 * s), (0.17, 0.19, 0.22)), 'fur', ['kao'], 0.14 * z))  # cheeks
    # a soft, rounded muzzle (not a box): an egg running out from a gentle stop
    add(Part(Eg(H(0.68, -0.14), (0.27, 0.22, 0.4)), 'fur', ['kao', 'kuti'], 0.16 * z))
    for s in (1, -1):  # the upper lips round over the jaw
        add(Part(Eg(H(0.78, -0.27, 0.13 * s), (0.13, 0.12, 0.22)), 'fur', ['kao', 'kuti'], 0.1 * z))
    add(Part(Cone(H(0.36, -0.33), H(0.85, -0.36), 0.16 * z, 0.1 * z), 'fur', ['kuti', 'kao'], 0.1 * z))
    add(Part(Eg(H(1.06, -0.07), (0.12, 0.085, 0.085)), 'nose', ['kao', 'kuti'], 0.05 * z))
    for s in (1, -1):
        add(Part(Ball(H(1.14, -0.1, 0.05 * s), 0.026 * z), 'nose', ['kao'], 0.015, 'cut'))
    fr.eyes = [(DOG_EYE(H, s), 0.095 * z) for s in (1, -1)]
    for s in (1, -1):  # big round eyes set in under the brows, looking forward
        add(Part(Ball(DOG_EYE(H, s), 0.095 * z), 'eye', ['kao'], 0.015))
    # floppy ears: thin, wide leaves from the top of the skull, lying against the cheeks
    for s in (1, -1):
        top, tip = H(-0.08, 0.36, 0.32 * s), H(0.06, -0.48, 0.46 * s)
        leaf = Cone(top, tip, 0.2 * z, 0.3 * z)
        n = unit(HR[:, 0] * s * 0.92 + HR[:, 2] * 0.1)
        add(Part(Squash(leaf, (top + tip) / 2, n, 0.17), 'ear', ['kao', side('mimi', s)], 0.06))
    # legs: shoulders and upper arms, straight forearms, neat paws
    for s in (1, -1):
        A, E, W = fr.J(side('arm', s)), fr.J(side('farm', s)), fr.J(side('te', s))
        add(Part(Egg(A + [-0.16 * s, -0.22, 0], (0.24, 0.45, 0.34)), 'fur', [side('arm', s), 'sebone2'], 0.35))
        add(Part(upper_arm(A, E, s, 0.34, 0.24), 'fur', [side('arm', s)], 0.25))
        add(Part(Cone(E, W, 0.23, 0.165), 'fur', [side('farm', s)], 0.12))
        parts.extend(paw(fr, side('te', s), s, 0.29, 0.19))
        U, L, Fo, T = (fr.J(side(n, s)) for n in ('upleg', 'leg', 'foot', 'toe'))
        add(Part(thigh(U, L, s, 0.44, 0.26), 'fur', [side('upleg', s), 'kosibone'], 0.38))
        add(Part(Cone(L, Fo, 0.25, 0.165), 'fur', [side('leg', s)], 0.15))
        add(Part(Cone(Fo, T, 0.165, 0.15), 'fur', [side('foot', s)], 0.1))
        parts.extend(paw(fr, side('toe', s), s, 0.28, 0.18))
    # tail: thick at the root, tapering, carried up
    o = ['o%d' % i for i in range(1, 8)]
    pts = [fr.J(n) for n in o]
    add(Part(Cone([0, 3.42, -1.75], pts[0], 0.3, 0.21), 'tail', ['kosibone', 'o1'], 0.2))
    for i in range(6):
        r0, r1 = 0.21 - 0.025 * i, 0.21 - 0.025 * (i + 1)
        add(Part(Cone(pts[i], pts[i + 1], r0, r1), 'tail', [o[i], o[min(i + 1, 6)]], 0.12))
    # collar round the neck, a brass tag at the throat
    c = n0 + (n1 - n0) * 0.42
    axis = unit(n1 - n0)
    rad = 0.56 + (0.4 - 0.56) * 0.42 - 0.02
    fest = variant == 'bandana'  # Inseparable: the festival collar (red, gold studs, a gold medal), not the everyday one
    add(Part(Ring(c, axis, rad + (0.01 if fest else 0), 0.08 if fest else 0.065), 'bandana' if fest else 'collar',
             ['sebone2', 'kao'], 0.015))
    down = unit(np.array([0, -1.0, 0.25]) - (np.array([0, -1.0, 0.25]) @ axis) * axis)
    face = unit(down * 0.3 + np.cross(axis, [1.0, 0, 0]))
    tag = c + down * (rad + (0.15 if fest else 0.12))
    add(Part(Squash(Ball(tag, 0.15 if fest else 0.11), tag, face, 0.3), 'tag', ['sebone2', 'kao'], 0.01))
    if fest:
        across = unit(np.cross(axis, down))
        for a in np.radians([-110, -70, -35, 35, 70, 110, 180]):  # studs round the collar (the medal hangs at 0)
            d = down * math.cos(a) + across * math.sin(a)
            add(Part(Ball(c + d * (rad + 0.07), 0.04), 'tag', ['sebone2', 'kao'], 0.005))
    return parts


def surface(parts, p, way, step=0.01, far=3.0):
    """Where a ray from p (inside the body) along way first leaves it."""
    way = unit(way)
    ts = np.arange(0, far, step)
    P = p + ts[:, None] * way
    d = np.full(len(P), 1e3)
    for q in parts:
        if q.op == 'add':
            d = smin(d, q.shape.d(P), q.k)
    assert d[0] < 0, 'surface(): the ray starts outside the body'
    return P[np.argmax(d > 0)]


def dog_paint(fr, P, tag):
    """The coat: tan, a dark saddle on the back, white muzzle, blaze, chest, belly, legs and tail tip."""
    K, HR, H = fr.head()
    n = len(P)
    if tag == 'nose':
        return np.tile(NOSE, (n, 1))
    if tag == 'mouth':
        return np.tile(NOSE * 2, (n, 1))
    if tag == 'collar':
        return np.tile(COLLAR, (n, 1))
    if tag in ('tag', ):
        return np.tile(BRASS, (n, 1))
    if tag == 'bandana':
        return np.tile(RED, (n, 1))
    if tag == 'eye':
        out = np.tile(IRIS, (n, 1))
        for s in (1, -1):
            c = DOG_EYE(H, s)  # the eye's centre (as dog() puts it)
            v = P - c
            v /= np.maximum(np.linalg.norm(v, axis=1, keepdims=True), 1e-9)
            look = unit(HR[:, 2] * 0.8 + HR[:, 0] * 0.55 * s)
            pupil = ss(0.86, 0.92, v @ look)
            out = out * (1 - pupil[:, None] * 0.85)
            glint = ss(0.9, 0.95, v @ unit(look + HR[:, 1] * 0.9 + HR[:, 0] * 0.2 * s))
            out = out + (np.array([0.95, 0.95, 0.9]) - out) * glint[:, None]
        return out
    q = (P - K) @ HR / fr.hs  # head coordinates: s, u, f
    rgb = np.tile(TAN, (n, 1))
    if tag == 'ear':
        edge = ss(0.0, 0.25, -(q[:, 1] + 0.1))
        return EAR * (1 - 0.25 * edge[:, None])
    # saddle: the back from the withers to the croup
    y, z = P[:, 1], P[:, 2]
    sad = ss(3.1, 3.4, y) * ss(-2.05, -1.7, z) * (1 - ss(0.55, 0.85, z))
    if tag == 'tail':
        sad[:] = 0  # the tail's own bands: dog_tail_paint
    rgb = rgb + (SADDLE - rgb) * sad[:, None]
    white = np.zeros(n)
    # muzzle and the blaze up the middle of the face
    white = np.maximum(white, ss(0.5, 0.68, q[:, 2]) * (1 - ss(-0.15, 0.05, q[:, 1] - 0.25 * (q[:, 2] - 0.5))))
    white = np.maximum(white, ss(0.6, 0.7, q[:, 2]))
    white = np.maximum(white, (1 - ss(0.05, 0.11, np.abs(q[:, 0]))) * ss(-0.1, 0.15, q[:, 2]) * ss(0.0, 0.1, q[:, 1]))
    white = np.maximum(white, ss(-0.25, -0.38, q[:, 1]) * ss(0.2, 0.45, q[:, 2]))  # under the jaw
    # throat, chest and belly (the underside), legs below the elbow and hock, paws
    white = np.maximum(white, ss(2.75, 2.35, y) * ss(-1.2, -0.6, z))
    throat = ss(0.25, 0.1, np.abs(P[:, 0]) - 0.0) * ss(2.8, 3.6, y) * ss(1.45, 1.9, z) * (1 - ss(-0.1, 0.25, q[:, 2]))
    white = np.maximum(white, throat)
    chest = ss(0.42, 0.2, np.abs(P[:, 0])) * ss(1.55, 1.85, z) * ss(3.4, 2.6, y)
    white = np.maximum(white, chest)
    white = np.maximum(white, ss(1.55, 1.25, y))
    if tag == 'paw':
        white[:] = 1
    rgb = rgb + (WHITE - rgb) * white[:, None]
    if tag == 'tail':
        return dog_tail_paint(fr, P, np.tile(TAN, (n, 1)))
    # the mouth: a dark line where the lips close over the jaw, curving up at the corners
    lip = -0.385 + 0.1 * ss(0.62, 0.42, q[:, 2])
    mouth = (1 - ss(0.012, 0.03, np.abs(q[:, 1] - lip))) * ss(0.36, 0.42, q[:, 2]) * (1 - ss(1.08, 1.16, q[:, 2]))
    rgb = rgb + (NOSE * 2.5 - rgb) * mouth[:, None]
    return rgb


def dog_tail_paint(fr, P, rgb):
    o1, o7 = fr.J('o1'), fr.J('o7')
    t = ((P - o1) @ (o7 - o1)) / ((o7 - o1) @ (o7 - o1))
    rgb = rgb + (SADDLE - rgb) * (ss(0.0, 0.1, t) * (1 - ss(0.55, 0.7, t)))[:, None] * 0.9
    return rgb + (WHITE - rgb) * ss(0.68, 0.8, t)[:, None]


def tail_t(fr, P):
    """How far along the tail (0 root .. 1 tip) each point is."""
    o1, o7 = fr.J('o1'), fr.J('o7')
    return ((P - o1) @ (o7 - o1)) / ((o7 - o1) @ (o7 - o1))


def eye_paint(fr, P, centre, iris, look_side=0.55):
    """A round eye: iris, a big dark pupil looking forward, one glint."""
    K, HR, H = fr.head()
    out = np.tile(iris, (len(P), 1))
    for s in (1, -1):
        c = centre(s)
        v = P - c
        v /= np.maximum(np.linalg.norm(v, axis=1, keepdims=True), 1e-9)
        look = unit(HR[:, 2] * 0.8 + HR[:, 0] * look_side * s)
        near = (np.linalg.norm(P - c, axis=1) < 0.25 * fr.hs)
        pupil = ss(0.84, 0.9, v @ look) * near
        out = out * (1 - pupil[:, None] * 0.88)
        glint = ss(0.9, 0.95, v @ unit(look + HR[:, 1] * 0.9 + HR[:, 0] * 0.2 * s)) * near
        out = out + (np.array([0.97, 0.97, 0.93]) - out) * glint[:, None]
    return out


# ---- the fox: a slim canine with a narrow pointed snout, enormous ears and a bushy tail ------------------------------
SAND = np.array([0.93, 0.78, 0.53])
GINGER = np.array([0.88, 0.63, 0.36])
CREAM = np.array([0.98, 0.93, 0.82])
DARK = np.array([0.22, 0.14, 0.09])
AMBER = np.array([0.72, 0.45, 0.12])
PINK = np.array([0.93, 0.72, 0.66])


def fox(fr, variant=''):
    parts = []
    add = parts.append
    fr.hs = 1.25
    K, HR, H = fr.head()
    z = fr.hs

    def Eg(c, r):
        return Egg(c, np.array(r) * z, HR)
    spine = ['sebone1', 'sebone2', 'kosibone']
    sh = fr.J('sebone2')
    hip = (fr.J('upleg_hidari') + fr.J('upleg_migi')) / 2
    # a slim body: chest, ribs into a narrow waist, small haunches
    add(Part(Egg(sh + [0, -0.22, 0.45], (0.66, 0.86, 0.78)), 'fur', ['sebone2', 'arm_hidari', 'arm_migi'], 0.3))
    add(Part(Cone(sh + [0, -0.12, 0.1], hip + [0, 0.1, 0.45], 0.7, 0.56), 'fur', spine, 0.3))
    add(Part(Egg(hip + [0, 0.12, -0.05], (0.72, 0.6, 0.68)), 'fur', ['kosibone', 'upleg_hidari', 'upleg_migi'], 0.32))
    # neck, a fluffy ruff at the throat
    n0, n1 = sh + [0, 0.12, 0.6], H(-0.3, -0.2)
    add(Part(Cone(n0, n1, 0.52, 0.4), 'fur', ['sebone2', 'kao'], 0.22))
    ruff = (n0 + n1) / 2 + [0, -0.22, 0.12]
    add(Part(Egg(ruff, (0.36, 0.42, 0.32)), 'fur', ['sebone2', 'kao'], 0.2))
    for x in (-0.22, -0.08, 0.08, 0.22):  # the ruff's soft points hanging over the chest
        root = ruff + [x, -0.2, 0.18 - 0.3 * x * x]
        add(Part(Cone(root, root + [x * 0.4, -0.32, 0.1], 0.13, 0.025), 'fur', ['sebone2'], 0.09))
    # head: a round skull, fluffy cheeks swept back, a long narrow snout ending in a small black nose
    add(Part(Eg(H(0.0, 0.08), (0.4, 0.36, 0.42)), 'fur', ['kao'], 0.12 * z))
    for s in (1, -1):
        add(Part(Cone(H(0.1, -0.1, 0.2 * s), H(-0.18, -0.18, 0.36 * s), 0.16 * z, 0.06 * z), 'fur', ['kao'], 0.16 * z))
        add(Part(Eg(H(0.3, 0.14, 0.15 * s), (0.13, 0.1, 0.14)), 'fur', ['kao'], 0.08 * z))
    for s in (1, -1):  # cheek and brow fill round the eyes, so they sit in the face, not on its sides
        add(Part(Eg(H(0.26, -0.04, 0.15 * s), (0.12, 0.11, 0.15)), 'fur', ['kao'], 0.1 * z))
    snout = Cone(H(0.3, -0.08), H(1.08, -0.2), 0.25 * z, 0.09 * z)
    add(Part(Squash(snout, H(0.7, -0.14), HR[:, 0], 0.85), 'fur', ['kao'], 0.12 * z))
    add(Part(Cone(H(0.28, -0.26), H(0.92, -0.29), 0.13 * z, 0.05 * z), 'fur', ['kuti', 'kao'], 0.06 * z))
    add(Part(Eg(H(1.1, -0.19), (0.075, 0.06, 0.06)), 'nose', ['kao'], 0.03 * z))
    fr.eyes = [(FOX_EYE(H, s), 0.085 * z) for s in (1, -1)]
    for s in (1, -1):  # almond eyes, set forward and a little up, sunk into the face
        add(Part(Squash(Ball(FOX_EYE(H, s), 0.085 * z), FOX_EYE(H, s), HR[:, 1], 0.75), 'eye', ['kao'], 0.012))
    # enormous ears standing up and out, cupped to the front
    for s in (1, -1):
        base, tip = H(-0.1, 0.24, 0.25 * s), H(-0.26, 1.42, 0.72 * s)
        n = unit(HR[:, 2] * 0.85 + HR[:, 0] * 0.4 * s)
        mid = (base + tip) / 2
        add(Part(Squash(Cone(base, tip, 0.32 * z, 0.04 * z), mid, n, 0.36), 'ear', ['kao', side('mimi', s)], 0.06 * z))
        ax = tip - base
        hollow = Cone(base + ax * 0.12 + n * 0.07, tip - ax * 0.07 + n * 0.04, 0.22 * z, 0.02 * z)
        add(Part(Squash(hollow, mid + n * 0.06, n, 0.25), 'earin', ['kao', side('mimi', s)], 0.025, 'cut'))
    # slender legs, small neat paws
    for s in (1, -1):
        A, E, W = fr.J(side('arm', s)), fr.J(side('farm', s)), fr.J(side('te', s))
        add(Part(Egg(A + [-0.22 * s, -0.25, 0], (0.18, 0.34, 0.22)), 'fur', [side('arm', s), 'sebone2'], 0.4))
        add(Part(upper_arm(A, E, s, 0.27, 0.18), 'fur', [side('arm', s)], 0.22))
        add(Part(Cone(E, W, 0.18, 0.13), 'leg', [side('farm', s)], 0.1))
        parts.extend(paw(fr, side('te', s), s, 0.24, 0.15, tag='legpaw'))
        U, L, Fo, T = (fr.J(side(n, s)) for n in ('upleg', 'leg', 'foot', 'toe'))
        add(Part(thigh(U, L, s, 0.36, 0.21), 'fur', [side('upleg', s), 'kosibone'], 0.36))
        add(Part(Cone(L, Fo, 0.22, 0.135), 'leg', [side('leg', s)], 0.12))
        add(Part(Cone(Fo, T, 0.135, 0.125), 'leg', [side('foot', s)], 0.08))
        parts.extend(paw(fr, side('toe', s), s, 0.24, 0.145, tag='legpaw'))
    # the brush: thick and soft, widest past its middle
    o = ['o%d' % i for i in range(1, 8)]
    pts = [fr.J(n) for n in o]
    add(Part(Cone(hip + [0, 0.35, -0.45], pts[0], 0.24, 0.22), 'tail', ['kosibone', 'o1'], 0.2))
    radii = [0.22, 0.3, 0.36, 0.4, 0.38, 0.3, 0.1]
    for i in range(6):
        add(Part(Cone(pts[i], pts[i + 1], radii[i], radii[i + 1]), 'tail', [o[i], o[i + 1]], 0.35))
    return parts


def fox_paint(fr, P, tag):
    """Sand, gingery along the back, cream underneath; dark tear marks, a black nose and tail tip."""
    K, HR, H = fr.head()
    n = len(P)
    if tag == 'nose':
        return np.tile(NOSE, (n, 1))
    if tag == 'eye':
        return eye_paint(fr, P, lambda s: FOX_EYE(H, s), AMBER, 0.6)
    q = (P - K) @ HR / fr.hs
    y = P[:, 1]
    back = ss(2.9, 3.5, y)
    rgb = SAND + (GINGER - SAND) * back[:, None]
    if tag == 'ear':
        tipd = ss(0.75, 1.05, q[:, 1])
        return rgb + (DARK - rgb) * (tipd * 0.85)[:, None]
    if tag == 'tail':
        t = tail_t(fr, P)
        return rgb + (DARK - rgb) * ss(0.84, 0.92, t)[:, None]
    cream = np.zeros(n)
    cream = np.maximum(cream, ss(-0.05, -0.18, q[:, 1]) * ss(-0.3, 0.0, q[:, 2]))  # lower face, cheeks, jaw
    cream = np.maximum(cream, ss(0.7, 0.95, q[:, 2]) * ss(-0.08, -0.16, q[:, 1]))
    cream = np.maximum(cream, ss(2.7, 2.3, y))  # chest and belly
    throat = (1 - ss(0.2, 0.35, np.abs(P[:, 0]))) * (1 - ss(-0.1, 0.2, q[:, 2])) * ss(2.4, 2.8, y)
    cream = np.maximum(cream, throat * ss(-0.2, -0.45, q[:, 1] - 0.0))
    chest = (1 - ss(0.15, 0.32, np.abs(P[:, 0]))) * ss(fr.J('sebone2')[2] + 0.5, fr.J('sebone2')[2] + 0.85, P[:, 2]) * ss(3.6, 2.8, y)
    cream = np.maximum(cream, chest)
    if tag in ('leg', 'legpaw'):
        cream = cream * 0.25  # legs in the coat, only a pale inside
    rgb = rgb + (CREAM - rgb) * cream[:, None]
    if tag == 'earin':
        return PINK
    # tear marks: from the eye's inner corner down along the snout
    for s in (1, -1):
        a, b = np.array([0.43, 0.04, 0.15 * s]), np.array([0.75, -0.2, 0.11 * s])
        ab = b - a
        t = np.clip(((q - a) @ ab) / (ab @ ab), 0, 1)
        d = np.linalg.norm(q - (a + t[:, None] * ab), axis=1)
        mark = (1 - ss(0.03, 0.055, d)) * (np.sign(q[:, 0]) == s) * (np.abs(q[:, 0]) > 0.04)
        rgb = rgb + (DARK - rgb) * (mark * 0.85)[:, None]
    if tag in ('leg', 'legpaw'):  # a little darker towards the paws
        rgb = rgb * (1 - 0.18 * ss(1.4, 0.3, y))[:, None]
    return rgb


# ---- the hare: a hunched egg of a body, big hind legs, a short round face, long ears ---------------------------------
SILVER = np.array([0.80, 0.82, 0.88])
SLATE = np.array([0.60, 0.62, 0.71])
SNOW = np.array([0.97, 0.97, 0.99])
LILAC = np.array([0.90, 0.72, 0.80])
ROSE = np.array([0.86, 0.52, 0.60])
GOLD = np.array([0.99, 0.82, 0.28])
INK = np.array([0.08, 0.07, 0.11])


def hare(fr, variant=''):
    parts = []
    add = parts.append
    fr.hs = 1.6
    K, HR, H = fr.head()
    z = fr.hs

    def Eg(c, r):
        return Egg(c, np.array(r) * z, HR)
    sh = fr.J('sebone2')
    hip = (fr.J('upleg_hidari') + fr.J('upleg_migi')) / 2
    # body: a compact loaf: a full chest, a round back rising to a big rump, a soft belly between
    add(Part(Egg(sh + [0, -0.2, 0.3], (0.72, 0.8, 0.78)), 'fur', ['sebone2', 'arm_hidari', 'arm_migi'], 0.4))
    add(Part(Cone(sh + [0, 0.05, 0.0], hip + [0, 0.15, 0.2], 0.8, 0.92), 'fur', ['sebone1', 'sebone2', 'kosibone'], 0.45))
    add(Part(Egg(hip + [0, -0.02, -0.12], (0.84, 0.95, 0.86)), 'fur', ['kosibone', 'upleg_hidari', 'upleg_migi'], 0.4))
    add(Part(Egg((sh + hip) / 2 + [0, -0.45, 0], (0.7, 0.55, 0.8)), 'fur', ['sebone1', 'kosibone'], 0.4))
    add(Part(Egg(sh + [0, -0.5, 0.75], (0.48, 0.5, 0.42)), 'fur', ['sebone2'], 0.3))  # a fluffy chest ruff
    # no long neck: a thick scruff joins the head straight onto the shoulders
    back_of_head = H(-0.28, -0.05)
    add(Part(Egg((sh + [0, 0.3, 0.55] + back_of_head) / 2, (0.56, 0.6, 0.55)), 'fur', ['sebone2', 'kao'], 0.35))
    # head: a round skull, full cheeks, a short soft muzzle of two whisker pads, a small nose and chin
    add(Part(Eg(H(0.0, 0.06), (0.48, 0.46, 0.5)), 'fur', ['kao'], 0.16 * z))
    for s in (1, -1):
        add(Part(Eg(H(0.12, -0.14, 0.27 * s), (0.25, 0.24, 0.28)), 'fur', ['kao'], 0.16 * z))  # cheeks
        add(Part(Eg(H(0.42, -0.15, 0.1 * s), (0.13, 0.12, 0.13)), 'fur', ['kao'], 0.08 * z))  # whisker pads
        add(Part(Eg(H(0.2, 0.2, 0.2 * s), (0.12, 0.08, 0.14)), 'fur', ['kao'], 0.1 * z))  # brows over the eyes
    add(Part(Eg(H(0.3, -0.06), (0.22, 0.2, 0.22)), 'fur', ['kao'], 0.14 * z))
    add(Part(Eg(H(0.52, -0.06), (0.06, 0.045, 0.04)), 'nose', ['kao'], 0.025 * z))
    add(Part(Eg(H(0.36, -0.3), (0.09, 0.06, 0.09)), 'fur', ['kuti', 'kao'], 0.06 * z))
    fr.eyes = [(HARE_EYE(H, s), 0.125 * z) for s in (1, -1)]
    for s in (1, -1):
        add(Part(Ball(HARE_EYE(H, s), 0.125 * z), 'eye', ['kao'], 0.015))
    # long leaf ears: each one smooth ellipsoid leaf (slim root, broad past the middle, round tip), hollowed in front
    for s in (1, -1):
        root, tip = H(-0.12, 0.28, 0.22 * s), H(-0.42, 1.78, 0.44 * s)
        along = unit(tip - root)
        n = unit(HR[:, 2] * 0.85 + HR[:, 0] * 0.45 * s)
        n = unit(n - (n @ along) * along)
        R = np.stack([np.cross(along, n), along, n], 1)
        L = np.linalg.norm(tip - root)
        ear = [side('mimi', s), 'kao']
        c = root + along * L * 0.56
        add(Part(Egg(c, (0.2 * z, L * 0.56, 0.075 * z), R), 'ear', ear, 0.03 * z))
        add(Part(Cone(root - along * 0.1, root + along * 0.4, 0.1 * z, 0.12 * z), 'ear', ear, 0.08 * z))
        add(Part(Egg(c + along * 0.05 + n * 0.07 * z, (0.13 * z, L * 0.44, 0.05 * z), R), 'earin', ear, 0.02, 'cut'))
    # short sturdy front legs, round forepaws
    for s in (1, -1):
        A, E, W = fr.J(side('arm', s)), fr.J(side('farm', s)), fr.J(side('te', s))
        add(Part(Cone(A + [-0.12 * s, 0.1, 0], E, 0.34, 0.23), 'fur', [side('arm', s)], 0.25))
        add(Part(Cone(E, W, 0.22, 0.18), 'fur', [side('farm', s)], 0.12))
        parts.extend(paw(fr, side('te', s), s, 0.26, 0.19, toes=False, tag='paw'))
        # big round haunches that hide the thigh down to the hock, long hind feet flat on the ground
        U, L, Fo, T = (fr.J(side(n, s)) for n in ('upleg', 'leg', 'foot', 'toe'))
        add(Part(Egg((U + L) / 2 + [0.1 * s, 0.05, -0.05], (0.42, 0.78, 0.9)), 'fur', [side('upleg', s), 'kosibone'], 0.35))
        add(Part(Cone(L + [0.04 * s, 0.05, 0], Fo, 0.32, 0.22), 'fur', [side('leg', s)], 0.2))
        add(Part(Cone(Fo, T, 0.21, 0.18), 'fur', [side('foot', s)], 0.12))
        parts.extend(paw(fr, side('toe', s), s, 0.48, 0.2, toes=False, tag='paw'))
    # a cotton tail on the rump
    rump = hip + [0, 0.3, -1.05]
    add(Part(Ball(rump, 0.3), 'tail', ['o1', 'kosibone'], 0.12))
    return parts


def hare_paint(fr, P, tag):
    """Moonlit silver, slate along the back, snow underneath; rose nose, dark eyes, a gold crescent on the brow."""
    K, HR, H = fr.head()
    n = len(P)
    if tag == 'nose':
        return np.tile(ROSE, (n, 1))
    if tag == 'eye':
        return eye_paint(fr, P, lambda s: HARE_EYE(H, s), INK * 2, 0.9)
    if tag == 'earin':
        return LILAC
    if tag == 'tail':
        return np.tile(SNOW, (n, 1))
    q = (P - K) @ HR / fr.hs
    y = P[:, 1]
    rgb = SILVER + (SLATE - SILVER) * ss(2.9, 3.6, y)[:, None] * (q[:, 2] < 0.1)[:, None]
    if tag == 'ear':
        return rgb + (SLATE * 0.6 - rgb) * ss(1.3, 1.6, q[:, 1])[:, None]
    snow = np.maximum(ss(2.2, 1.7, y) * (1 - ss(-0.2, 0.2, q[:, 2] + 2)), 0)
    snow = np.maximum(snow, ss(-0.12, -0.26, q[:, 1]) * ss(0.0, 0.25, q[:, 2]))  # chin, muzzle
    snow = np.maximum(snow, ss(0.32, 0.42, q[:, 2]) * ss(0.05, -0.05, q[:, 1]))
    if tag == 'paw':
        snow[:] = np.maximum(snow, 0.8)
    rgb = rgb + (SNOW - rgb) * snow[:, None]
    # the crescent on the brow: a disc with another taken out of it, seen from the front
    front = ss(0.15, 0.3, q[:, 2])
    a = np.hypot(q[:, 0], q[:, 1] - 0.3)
    b = np.hypot(q[:, 0] - 0.06, q[:, 1] - 0.34)
    moon = (1 - ss(0.12, 0.14, a)) * ss(0.1, 0.12, b) * front
    return rgb + (GOLD - rgb) * moon[:, None]


# ---- fur: fine strands lying the way the coat runs, and a rim round each eye ----------------------------------------
RIM = {'dog': np.array([0.16, 0.10, 0.06]), 'fox': DARK, 'hare': SNOW}
BARE = ('eye', 'nose', 'mouth', 'collar', 'tag', 'bandana')  # no strands on these


def vnoise(P):
    """Smooth value noise (0..1) on the integer lattice."""
    i = np.floor(P).astype(np.int64)
    f = P - i
    f = f * f * (3 - 2 * f)
    out = np.zeros(len(P))
    for dx in (0, 1):
        for dy in (0, 1):
            for dz in (0, 1):
                h = ((i[:, 0] + dx) * 73856093) ^ ((i[:, 1] + dy) * 19349663) ^ ((i[:, 2] + dz) * 83492791)
                h = (h ^ (h >> 13)) * 1274126177
                r = ((h >> 8) & 0xffff) / 65535.0
                w = (f[:, 0] if dx else 1 - f[:, 0]) * (f[:, 1] if dy else 1 - f[:, 1]) * (f[:, 2] if dz else 1 - f[:, 2])
                out += w * r
    return out


def strands(P, along):
    """Strand noise, long along `along` and fine across it."""
    a = unit(along)
    b = unit(np.cross(a, [0.3, 1.0, 0.2]))
    c = np.cross(a, b)
    Q = np.stack([P @ a * 3.0, P @ b * 15.0, P @ c * 15.0], 1)
    return 0.65 * vnoise(Q) + 0.35 * vnoise(Q * 2.1 + 17.0)


def fur(fr, P, tag, rgb):
    """Strands in the coat (backwards on the body and head, down the legs, along the tail) and eye rims."""
    K, HR, H = fr.head()
    y = P[:, 1]
    elbow = fr.J('farm_hidari')[1]
    w_head = 1 - ss(0.55 * fr.hs, 0.85 * fr.hs, np.linalg.norm(P - K, axis=1))
    w_leg = ss(elbow + 0.3, elbow - 0.15, y) * (1 - w_head)
    w_tail = (tag == 'tail').astype(float)
    w_body = np.clip(1 - w_head - w_leg - w_tail, 0, 1)
    n = (w_head * strands(P, -HR[:, 2]) + w_leg * strands(P, [0, 1.0, 0]) + w_body * strands(P, [0, 0.25, -1.0])
         + w_tail * strands(P, fr.J('o7') - fr.J('o1'))) / np.maximum(w_head + w_leg + w_tail + w_body, 1e-6)
    amp = np.where(np.isin(tag, BARE), 0.0, np.where(tag == 'earin', 0.05, 0.16))
    rgb = rgb * (1 + amp * (n - 0.5) * 2)[:, None]
    rim = np.zeros(len(P))
    for c, r in getattr(fr, 'eyes', []):
        rim = np.maximum(rim, 1 - ss(0.0, 0.05 * fr.hs, np.linalg.norm(P - c, axis=1) - r))
    rim *= ~np.isin(tag, ('eye', ))
    return rgb + (RIM[fr.species] - rgb) * (0.85 * rim)[:, None]


SPECIES = {'dog': (dog, dog_paint), 'fox': (fox, fox_paint), 'hare': (hare, hare_paint)}


def parts(fr, variant=''):
    return SPECIES[fr.species][0](fr, variant)


def paint(fr, P, parts_):
    """Each point's colour: the paint of the tags it is nearest, blended softly across a seam."""
    tags, D = tag_distances(P, parts_)
    best = D.min(1, keepdims=True)
    W = np.exp(-(D - best) / 0.012)
    W[D > best + 0.08] = 0
    out = np.zeros((len(P), 3))
    for j, t in enumerate(tags):
        m = W[:, j] > 1e-4
        if not m.any():
            continue
        c = SPECIES[fr.species][1](fr, P[m], t)
        out[m] += W[m, j, None] * c
    out = out / W.sum(1, keepdims=True)
    return np.clip(fur(fr, P, np.array(tags)[D.argmin(1)], out), 0, 1)


def main():
    frame, out = sys.argv[1:3]
    variant = sys.argv[3] if len(sys.argv) > 3 else ''
    fr = Frame(frame)
    ps = parts(fr, variant)
    h = 0.024
    F, lo = field(ps, h)
    V, T = surface_nets(F, lo, h)
    V = onto_surface(V, ps)
    V = smooth(V, T, 2)
    C = paint(fr, V, ps)
    np.savez(out, points=V.astype(np.float32), triangles=T.astype(np.int32), colour=C.astype(np.float32))
    print('%s: grid %s, %d points, %d triangles, box %s %s' % (fr.species, F.shape, len(V), len(T), V.min(0).round(2), V.max(0).round(2)))


if __name__ == '__main__':
    main()
