"""The shapes the pen is built from (make_pen.py): hewn timbers, logs, flat panels and thatch, drawn with the town's own
pictures, and the soft shade baked into their vertex colours. The game clamps texture coordinates, so every face
stays inside its picture's region; it lights the faces by their normals, and the colours (1 = as painted) multiply that.
"""
import math

import numpy as np


def unit(v):
    v = np.asarray(v, float)
    return v / max(np.linalg.norm(v), 1e-12)


def rand(seed):
    """A repeatable 0..1 number for a seed."""
    return (math.sin(seed * 12.9898 + 4.1414) * 43758.5453) % 1.0


class Mesh:
    """Faces by picture. Points are in the frame set by `at` (turned about y, then moved): a prop is built round its
    own origin and stood in the pen."""

    def __init__(self):
        self.parts = {}
        self.at()

    def at(self, x=0.0, y=0.0, z=0.0, turn=0.0):
        c, s = math.cos(turn), math.sin(turn)
        self.R = np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]])
        self.O = np.array([x, y, z], float)
        return self

    def world(self, p):
        return self.R @ np.asarray(p, float) + self.O

    def face(self, pic, pts, st, tint=1.0, normals=None):
        """A convex polygon, counter-clockwise from its front; st: each corner's place (0..1) in the picture's region.
        tint: one value, an rgb, or one of those a corner."""
        name, (u0, v0, u1, v1) = pic
        p = self.parts.setdefault(name, {'P': [], 'N': [], 'UV': [], 'C': [], 'T': []})
        P = [np.asarray(q, float) for q in pts]
        if normals is None:
            n = np.zeros(3)
            for k in range(1, len(P) - 1):
                n += np.cross(P[k] - P[0], P[k + 1] - P[0])
            normals = [n] * len(P)
        tints = tint if isinstance(tint, list) else [tint] * len(P)
        base = len(p['P'])
        for q, (s, t), n, c in zip(P, st, normals, tints):
            p['P'].append(self.world(q))
            p['N'].append(self.R @ unit(n))
            p['UV'].append((u0 + (u1 - u0) * min(max(s, 0.0), 1.0), v0 + (v1 - v0) * min(max(t, 0.0), 1.0)))
            p['C'].append(np.ones(3) * c)
        for k in range(1, len(P) - 1):
            p['T'].append((base, base + k, base + k + 1))

    def timber(self, pic, stations, w, h, up=(0, 1, 0), seed=0, length=26.0, tint=1.0, across=False, cut=(0.0, 0.0),
               taper=1.0, ends=True):
        """A hewn four-sided timber through `stations` (points along it: bends where they do), w wide and h thick
        (along `up`). The grain runs along the region's s (across: its t), `length` units a region. cut: how far each
        end is sawn aslant. Returns its corner points, a ring a station."""
        S = [np.asarray(p, float) for p in stations]
        n = len(S)
        run = [0.0]
        for k in range(1, n):
            run.append(run[-1] + np.linalg.norm(S[k] - S[k - 1]))
        rings = []
        for k in range(n):
            d = unit(S[min(k + 1, n - 1)] - S[max(k - 1, 0)])
            y = np.asarray(up, float) - (np.asarray(up, float) @ d) * d
            if np.linalg.norm(y) < 1e-6:
                y = np.array([1.0, 0, 0]) - d[0] * d
            y = unit(y)
            z = np.cross(d, y)
            f = 1 + (taper - 1) * k / max(n - 1, 1)
            ring = []
            for c, (sy, sz) in enumerate(((-1, -1), (1, -1), (1, 1), (-1, 1))):
                j = 0.06 * (rand(seed * 17.3 + k * 4.7 + c * 1.9) - 0.5)  # hewn, not planed
                slant = (cut[0] * sy if k == 0 else cut[1] * sy if k == n - 1 else 0.0)
                ring.append(S[k] + y * sy * h * f * (0.5 + j) + z * sz * w * f * (0.5 + j) + d * slant)
            rings.append(ring)
        span = min(run[-1] / length, 1.0)
        for side in range(4):
            i, j = side, (side + 1) % 4
            s0 = rand(seed * 3.7 + side * 2.3) * (1 - span)
            flip = rand(seed * 5.1 + side) > 0.5
            for k in range(n - 1):
                a, b = s0 + run[k] / length, s0 + run[k + 1] / length
                t0, t1 = (1.0, 0.0) if flip else (0.0, 1.0)
                st = [(a, t0), (b, t0), (b, t1), (a, t1)]
                if across:
                    st = [(t, s) for s, t in st]
                self.face(pic, [rings[k][i], rings[k + 1][i], rings[k + 1][j], rings[k][j]], st, tint)
        if ends:
            st = [(0.1, 0.1), (0.1, 0.9), (0.16, 0.9), (0.16, 0.1)]
            if across:
                st = [(t, s) for s, t in st]
            light = np.ones(3) * tint * 1.12  # the sawn ends are paler
            self.face(pic, rings[0][::-1], st, light)
            self.face(pic, rings[-1], st, light)
        return rings

    def tube(self, pic, stations, radii, sides=8, up=(0, 0, 1), grain='s', tint=1.0, repeat=1, length=None, flat=(1.0, 1.0)):
        """A round log (or sack, or mound) through `stations` with a radius at each, smooth round. grain: which way of
        the region runs along it. repeat: how often the region goes round (mirrored, so it meets itself)."""
        S = [np.asarray(p, float) for p in stations]
        n = len(S)
        run = [0.0]
        for k in range(1, n):
            run.append(run[-1] + np.linalg.norm(S[k] - S[k - 1]) + 1e-6)
        total = length or run[-1]
        grid, norm = [], []
        for k in range(n):
            d = unit(S[min(k + 1, n - 1)] - S[max(k - 1, 0)])
            y = unit(np.asarray(up, float) - (np.asarray(up, float) @ d) * d)
            z = np.cross(d, y)
            ka, kb = max(k - 1, 0), min(k + 1, n - 1)
            slope = (radii[kb] - radii[ka]) / max(run[kb] - run[ka], 1e-6)
            row, nrow = [], []
            for i in range(sides + 1):
                a = 2 * math.pi * i / sides
                e = y * math.cos(a) * flat[0] + z * math.sin(a) * flat[1]
                row.append(S[k] + e * radii[k])
                nrow.append(unit(unit(e) - d * slope))
            grid.append(row)
            norm.append(nrow)
        for k in range(n - 1):
            for i in range(sides):
                def st(kk, ii):
                    r = ii / sides * repeat
                    r = 1 - abs((r % 2) - 1) if repeat > 1 else r
                    q = min(run[kk] / total, 1.0)
                    return (q, r) if grain == 's' else (r, q)
                idx = [(k, i), (k + 1, i), (k + 1, i + 1), (k, i + 1)]
                self.face(pic, [grid[a][b] for a, b in idx], [st(a, b) for a, b in idx],
                          [t for t in ([tint[a] for a, _ in idx] if isinstance(tint, list) else [tint] * 4)],
                          [norm[a][b] for a, b in idx])
        return grid

    def weld(self, pic, a, b, c):
        """A sliver hidden where two timbers cross, sharing a corner with each: the Modern Movement mod takes triangles
        that share corners as one piece, and only a piece as tall as a step stops Toan."""
        self.face(pic, [a, b, c], [(0.5, 0.5)] * 3, 0.5)


def box_shade(points, normals, tris, reach=9.0, rays=40, floor=None):
    """How open the sky is over each point (0 shut in .. 1 open): rays over its normal's side against the triangles."""
    P, N = np.asarray(points, float), np.asarray(normals, float)
    key = np.round(np.hstack([P * 20, N * 8])).astype(np.int64)
    _, first, inverse = np.unique(key, axis=0, return_index=True, return_inverse=True)
    inverse = inverse.reshape(-1)
    k = np.arange(rays) + 0.5
    z = 1 - k / rays                       # even over the hemisphere's projected disc: cosine weighted
    r = np.sqrt(np.maximum(0, 1 - z))
    phi = k * math.pi * (3 - math.sqrt(5))
    local = np.stack([r * np.cos(phi), r * np.sin(phi), np.sqrt(np.maximum(z, 0.0))], 1)
    A = np.asarray(tris, float)
    centre = A.mean(1)
    size = np.linalg.norm(A - centre[:, None], axis=2).max(1)
    out = np.ones(len(first))
    for m, i in enumerate(first):
        n = N[i]
        t = unit(np.cross(n, [0.3, 1.0, 0.2] if abs(n[1]) < 0.9 else [1.0, 0, 0.1]))
        b = np.cross(n, t)
        D = local @ np.stack([t, b, n])
        o = P[i] + n * 0.06
        near = np.linalg.norm(centre - o, axis=1) < reach + size
        T = A[near]
        if not len(T):
            continue
        e1, e2, s = T[:, 1] - T[:, 0], T[:, 2] - T[:, 0], o - T[:, 0]
        h = np.cross(D[:, None], e2[None])
        det = (h * e1[None]).sum(2)
        safe = np.where(np.abs(det) < 1e-9, 1.0, det)
        u = (h * s[None]).sum(2) / safe
        q = np.cross(s, e1)
        v = (D @ q.T) / safe
        d = (e2 * q).sum(1)[None] / safe
        hit = (np.abs(det) > 1e-9) & (u >= 0) & (v >= 0) & (u + v <= 1) & (d > 1e-3) & (d < reach)
        dist = np.where(hit, d, np.inf).min(1)
        out[m] = 1 - np.where(np.isfinite(dist), 1 - dist / reach, 0.0).mean()
    return out[inverse]
