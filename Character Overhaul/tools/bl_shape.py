"""Shapes (inside Blender): what stays sharp when a part is smoothed, and the few places where the game's points themselves move.
The moves go into the fine mesh's weights, so they hold in every motion. bl_build.py's RECIPE says which part takes which."""
import math
import bmesh
import numpy as np


def crease(o, kind):
    """What stays sharp on a part when the rest goes round. kind: face, nose, lock, teeth, cap, cap feathers, hair:PICTURES:FROM HEIGHT, gear:PICTURE."""
    bm = bmesh.new(); bm.from_mesh(o.data)
    pt = bm.verts.layers.float.get('crease_vert') or bm.verts.layers.float.new('crease_vert')
    ed = bm.edges.layers.float.get('crease_edge') or bm.edges.layers.float.new('crease_edge')
    part = lambda f: o.data.materials[f.material_index].name.split('.')[0]
    tip = None
    if kind == 'nose' or kind.startswith('hair'): # the tip of the nose: the foremost point in the middle of the face
        mid = [v for v in bm.verts if abs(v.co.x) < .12 and any(part(f)[-2:] == '01' for f in v.link_faces)]
        if mid: # (Xiao's hair is on another part than her face)
            low, high = min(v.co.z for v in mid), max(v.co.z for v in mid)
            mid = [v for v in mid if low + (high - low) * .15 < v.co.z < low + (high - low) * .8]
            tip = min(mid, key=lambda v: v.co.y); tip[pt] = .42
            print('# %s: nose %s' % (o.name, tuple(round(c, 2) for c in tip.co)))
    teeth = 0
    for v in bm.verts: # teeth, claws, horns: all edges leave to one side
        d = [(x.other_vert(v).co - v.co).normalized() for x in v.link_edges if x.calc_length() > 1e-6]
        if len(d) >= 3 and sum(d[1:], d[0].copy()).length / len(d) > .88: v[pt] = 1.; teeth += 1
    if teeth: print('# %s: %d teeth' % (o.name, teeth))
    if kind.startswith('hair'): # hair that is one piece with the rest: its ridges and points only
        _, mat, over = kind.split(':'); n = 0
        for v in bm.verts:
            if v is tip or v.co.z < float(over) or not v.link_faces or any(part(f) not in mat for f in v.link_faces): continue
            e = [x for x in v.link_edges if len(x.link_faces) == 1]
            d = [(x.other_vert(v).co - v.co).normalized() for x in v.link_edges if x.calc_length() > 1e-6]
            sharp = len(e) == 2 and math.degrees((e[0].other_vert(v).co - v.co).angle(e[1].other_vert(v).co - v.co, math.pi)) < 135
            if sharp or len(d) >= 2 and sum(d[1:], d[0].copy()).length / len(d) > .72: v[pt] = 1.; n += 1
        for e in bm.edges:
            if len(e.link_faces) == 2 and all(part(f) in mat for f in e.link_faces) and min(v.co.z for v in e.verts) > float(over):
                e[ed] = max(0., min((math.degrees(e.calc_face_angle(0)) - 25) / 50, .7))
        print('# %s: %d points of hair' % (o.name, n))
    elif kind.startswith('gear'): # straps, buckles, plates: their corners and folds stay
        mats = kind.split(':')[1:]; n = 0
        for v in bm.verts:
            e = [x for x in v.link_edges if len(x.link_faces) == 1]
            if len(e) == 2 and all(part(f) in mats for f in v.link_faces) and math.degrees((e[0].other_vert(v).co - v.co).angle(e[1].other_vert(v).co - v.co, math.pi)) < 140: v[pt] = 1.; n += 1
        for e in bm.edges:
            if all(part(f) in mats for f in e.link_faces):
                if len(e.link_faces) == 2 and e.calc_face_angle(0) > math.radians(38): e[ed] = .85
                elif len(e.link_faces) > 2: e[ed] = 1.
        flat = [v for v in bm.verts if 5.8 < v.co.z < 7.1 and 1 < abs(v.co.x) < 2.2 and v.co.y < -.7 and all(part(f) in mats for f in v.link_faces)]
        for v in flat: # his buckles lie flat on flat straps: rounded, the strap comes through
            v[pt] = 1.
            for e in v.link_edges:
                if e.other_vert(v) in flat: e[ed] = 1.
        print('# %s: %d corners, %d points of buckles' % (o.name, n, len(flat)))
    elif kind.startswith('cap'):
        for v in bm.verts if kind == 'cap feathers' else (): # sharp at their points
            e = [x for x in v.link_edges if len(x.link_faces) == 1]
            if len(e) == 2 and math.degrees((e[0].other_vert(v).co - v.co).angle(e[1].other_vert(v).co - v.co, math.pi)) < 135: v[pt] = 1.
        for e in bm.edges:
            if len(e.link_faces) == 2: e[ed] = min(max(math.degrees(e.calc_face_angle(0)) - 12, 0) / 60, .55)
    elif kind in ('face', 'lock'):
        n = 0
        for v in bm.verts:
            if kind == 'face' and v.co.y < -1.65 and abs(v.co.x) < .02 and v.co.z < 14.47:
                v[pt] = .42; n += 1; continue
            e = [x for x in v.link_edges if len(x.link_faces) == 1]
            if len(e) == 2:
                a, b = (x.other_vert(v).co - v.co for x in e)
                if a.length > 1e-6 and b.length > 1e-6 and math.degrees(a.angle(b)) < 135: v[pt] = 1.; n += 1
            d = [(x.other_vert(v).co - v.co).normalized() for x in v.link_edges if x.calc_length() > 1e-6]
            if not v[pt] and len(d) >= 2 and sum(d[1:], d[0].copy()).length / len(d) > .72: v[pt] = 1.; n += 1
        for e in bm.edges: # a lock's ridge, all along it
            if len(e.link_faces) == 2 and (kind != 'face' or e.link_faces[0].material_index or e.link_faces[1].material_index):
                e[ed] = max(0., min((math.degrees(e.calc_face_angle(0)) - 25) / 50, .7))
        print('# %s: %d points' % (o.name, n))
    bm.to_mesh(o.data); bm.free()


def neighbours(o, P):
    near = [set() for _ in P]
    for e in o.data.edges:
        a, b = e.vertices
        near[a].add(b)
        near[b].add(a)
    return near


def shorter(o, P):
    """Cage to cage: the last stretch of the two long side locks drawn up, so that their points hang clear of the scarf."""
    T, near = np.eye(len(P)), neighbours(o, P)
    for s in (-1, 1):
        tip = min((i for i in range(len(P)) if P[i][0] * s > 0), key=lambda i: P[i][2]); ring = near[tip]
        above = set().union(*(near[i] for i in ring)) - ring - {tip}
        for i in ring: # each towards the point right above it
            u = min(above, key=lambda q: np.hypot(*(P[q] - P[i])[:2])); T[i, i] = .55; T[i, u] += .45
        T[tip, tip] = .5; T[tip, list(above)] += .5 / len(above)
        print('# side lock: tip %s -> %s' % (P[tip].round(2), (T[tip] @ P).round(2)))
    return T


def moved(P, Q, near=None):
    """Cage to cage: points to new places. The head is one stiff piece, so a few far points of it can carry the way."""
    I = np.arange(len(P)) if near is None else near
    far = sorted({int(I[i]) for a in range(3) for i in (P[I, a].argmin(), P[I, a].argmax())}); C = P[far] - P[far].mean(0)
    T = np.eye(len(P)); T[:, far] += (Q - P) @ np.linalg.pinv(C)
    assert np.abs(T @ P - Q).max() < 1e-6 and np.abs(T.sum(1) - 1).max() < 1e-6
    return T


def buckles(o, P):
    """Osmond: the buckles stand a little off the straps, which bulge now that they are round."""
    near = neighbours(o, P)
    here = (P[:, 2] > 5.8) & (P[:, 2] < 7.1) & (np.abs(P[:, 0]) > 1) & (np.abs(P[:, 0]) < 2.2) & (P[:, 1] < -.7)
    wide = (P[:, 2] > 5.5) & (P[:, 2] < 7.5) & (np.abs(P[:, 0]) > .8) & (np.abs(P[:, 0]) < 2.7) & (P[:, 1] < .2)
    shirt = {v for f in o.data.polygons if o.data.materials[f.material_index].name.split('.')[0] != 'c18a02' for v in f.vertices}
    here &= ~np.isin(np.arange(len(P)), list(shirt))
    Q, n = P.copy(), 0 # (a strap runs on, up and down; a buckle's points have only each other)
    for s in (-1, 1):
        c = [i for i in np.flatnonzero(here & (P[:, 0] * s > 0)) if wide[list(near[i])].all()]
        w = P[c].mean(0) * (1, 1, 0); Q[c] += w / np.linalg.norm(w) * .12; n += len(c)
    print('# buckles: %d points' % n); assert 12 <= n <= 24, n
    return moved(P, Q, np.flatnonzero(here))


def features(o, P):
    """Goro's round face keeps its shape; rounding the mesh off had only worn his nose and brow away."""
    x, y, z = P.T; ax = np.abs(x); g = lambda v, c, w: np.exp(-((v - c) / w) ** 2); front = np.clip((-.15 - y) / .5, 0, 1)
    Q = P.copy()
    Q[:, 1] -= .10 * g(z, 11.50, .24) * g(ax, 0, .26) * front + .07 * g(z, 12.02, .17) * np.clip((1.1 - ax) / .5, 0, 1) * front
    return moved(P, Q)
