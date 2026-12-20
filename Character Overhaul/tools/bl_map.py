"""The fine mesh as weights on the game's own points (inside Blender).
The game bends its ~2,000 points a figure itself (bones, cloth, other mods' motion); subdivision is linear, so every fine
point is a fixed mix of those points and follows any pose, smooth at bent joints too, with nothing about bones stored.
Anything modelled on top (thickness, lids, seams) hangs from the nearest fine point in that point's own frame."""
import bpy, bmesh, json, struct
import numpy as np
from bl_frames import normals, unit  # noqa: F401
from mathutils import kdtree
import bl_refine as R

KEEP = 28  # control points kept a fine point


def cage_rings(me, n):
    """For every face of the cage: the points of the faces around it (what a subdivided point in it can depend on)."""
    of = [[] for _ in range(n)]
    for f in me.polygons:
        for v in f.vertices:
            of[v].append(f.index)
    polys = [list(f.vertices) for f in me.polygons]
    out = []
    for p in polys:
        s = set()
        for v in p:
            for f in of[v]:
                s.update(polys[f])
        out.append(sorted(s))
    return out


def subsurf(o, level, boundary='ALL', uv='PRESERVE_BOUNDARIES'):
    m = o.modifiers.new('s', 'SUBSURF')
    m.levels = m.render_levels = level
    m.use_limit_surface, m.uv_smooth, m.boundary_smooth, m.use_creases = True, uv, boundary, True
    return m


def samples(o, P0, level, boundary, K, rng, reach):
    """(controls K x n x 3, results K x m x 3) of random cages through the modifier."""
    n = len(P0)
    m = subsurf(o, level, boundary)
    X, Y = [], []
    for _ in range(K):
        Q = P0 + rng.normal(size=(n, 3)) * reach
        R.set_coords(o.data, Q)
        ev = R.evaluated(o)
        X.append(Q), Y.append(R.coords(ev))
        bpy.data.meshes.remove(ev)
    R.set_coords(o.data, P0)
    o.modifiers.remove(m)
    return np.array(X), np.array(Y)


def linear(o, level, boundary='ALL', seed=1):
    """(m x n dense matrix F, the evaluated mesh): fine points = F @ cage points."""
    me = o.data
    P0 = R.coords(me)
    n = len(P0)
    rng = np.random.default_rng(seed)
    reach = np.ptp(P0, 0).max() * .05
    rings = cage_rings(me, n)
    need = max(len(r) for r in rings) + 6
    K = int(np.ceil(need / 3)) + 4  # three equations a sample (x, y, z share the weights)
    X, Y = samples(o, P0, level, boundary, K, rng, reach)
    mod = subsurf(o, level, boundary)
    fine = R.evaluated(o)
    o.modifiers.remove(mod)
    m = Y.shape[1]
    # which cage face a fine point lies in: Blender's fine faces come face by face, in the cage's order
    per = [len(p.vertices) * 4 ** (level - 1) for p in me.polygons]
    assert sum(per) == len(fine.polygons), 'fine faces do not follow the cage'
    owner = np.full(m, -1)
    fi = 0
    for c, k in enumerate(per):
        for p in fine.polygons[fi:fi + k]:
            for v in p.vertices:
                owner[v] = c
        fi += k
    F = np.zeros((m, n), np.float32)
    X2, Y2 = X.transpose(0, 2, 1).reshape(-1, n), Y.transpose(0, 2, 1).reshape(-1, m)
    bad = 0
    for c in range(len(rings)):
        vs = np.nonzero(owner == c)[0]
        if not len(vs):
            continue
        sol, *_ = np.linalg.lstsq(X2[:, rings[c]], Y2[:, vs], rcond=None)
        bad = max(bad, np.abs(X2[:, rings[c]] @ sol - Y2[:, vs]).max())
        sol[np.abs(sol) < 1e-5] = 0
        F[np.ix_(vs, rings[c])] = sol.T
    if bad > reach * .02:
        print('# warning: subdivision fit error %.4f' % bad)
    return F, fine


def through(o, P0, through_=.9, rounds=5, limit=.35, boundary='ALL'):
    """The cage-to-cage matrix that pulls the smooth surface back through the game's points (so the body keeps its size)."""
    n = len(P0)
    F, fine = linear(o, 1, boundary)
    bpy.data.meshes.remove(fine)
    L = F[:n]  # the first n fine points are the cage's own
    A = np.eye(n)
    for _ in range(rounds):
        A = A + .8 * (np.eye(n) - L @ A)
    E = np.zeros(len(o.data.edges) * 2, int)
    o.data.edges.foreach_get('vertices', E)
    E = E.reshape(-1, 2)
    ln = np.linalg.norm(P0[E[:, 0]] - P0[E[:, 1]], axis=1)
    reach, cnt = np.zeros(n), np.zeros(n)
    for k in (0, 1):
        np.add.at(reach, E[:, k], ln)
        np.add.at(cnt, E[:, k], 1)
    reach = reach / np.maximum(cnt, 1) * limit
    D = A - np.eye(n)
    far = np.linalg.norm(D @ P0, axis=1)
    s = through_ * np.minimum(1, reach / np.maximum(far, 1e-9))
    return np.eye(n) + s[:, None] * D


def prune(S, keep=KEEP):
    """CSR of the `keep` heaviest weights a row, adding to one."""
    start, idx, w = [0], [], []
    order = np.argsort(-np.abs(S), axis=1)[:, :keep]
    for r in range(len(S)):
        k = order[r][np.abs(S[r, order[r]]) > 2e-4]
        v = S[r, k].astype(float)
        v += (1 - v.sum()) * np.abs(v) / np.abs(v).sum()
        idx += list(k)
        w += list(v)
        start.append(len(idx))
    return np.array(start, np.uint32), np.array(idx, np.uint16), np.array(w, np.float32)


def triangles(me):
    """(corner point ids, corner uvs, material index a triangle) of a Blender mesh."""
    me.calc_loop_triangles()
    nt = len(me.loop_triangles)
    V, L_, M = np.zeros(nt * 3, int), np.zeros(nt * 3, int), np.zeros(nt, int)
    me.loop_triangles.foreach_get('vertices', V)
    me.loop_triangles.foreach_get('loops', L_)
    me.loop_triangles.foreach_get('material_index', M)
    uv = np.zeros(len(me.loops) * 2)
    me.uv_layers[0].data.foreach_get('uv', uv)
    uv = uv.reshape(-1, 2)[L_]
    uv[:, 1] = 1 - uv[:, 1]
    return V.reshape(-1, 3), uv.reshape(-1, 3, 2), M


def frames(P, T):
    """(normal, tangent, bitangent, each point's tangent neighbour): the frame the engine works out again in every pose."""
    N = normals(P, T)
    ref = np.full(len(P), -1)
    best = np.zeros(len(P))
    for a, b_ in ((0, 1), (1, 2), (2, 0)):
        for i, j in ((T[:, a], T[:, b_]), (T[:, b_], T[:, a])):
            d = np.linalg.norm(P[j] - P[i], axis=1)
            side = d - np.abs(np.einsum('ij,ij->i', P[j] - P[i], N[i]))  # long and across the normal
            o = np.argsort(side)
            i, j, side = i[o], j[o], side[o]
            up = side > best[i]
            ref[i[up]], best[i[up]] = j[up], side[up]
    ref[ref < 0] = np.arange(len(P))[ref < 0]
    e = P[ref] - P
    t = unit(e - N * np.einsum('ij,ij->i', e, N)[:, None])
    lone = np.linalg.norm(t, axis=1) < .5
    t[lone] = unit(np.cross(N[lone], [0.31, .95, .05]))
    return N, t, np.cross(N, t), ref


def hang(P, N, base_P, base_T):
    """Points (any mesh near the smooth one) as offsets in the frame of their nearest smooth point: (base, offset, normal)."""
    bN, bt, bb, _ = frames(base_P, base_T)
    k = kdtree.KDTree(len(base_P))
    for i, p in enumerate(base_P):
        k.insert(p, i)
    k.balance()
    base = np.array([k.find(p)[1] for p in P])
    F = np.stack([bt[base], bb[base], bN[base]], 1)  # rows: t, b, n
    return base, np.einsum('kij,kj->ki', F, P - base_P[base]), np.einsum('kij,kj->ki', F, N)
