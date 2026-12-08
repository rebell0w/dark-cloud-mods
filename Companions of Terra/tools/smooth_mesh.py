"""Rounds a low-poly skinned mesh for the Companions of Terra models: every triangle split into four, the new
points lifted onto the curved surface the normals describe (PN triangles), so silhouettes lose their facets while
every original point stays where it was. Texture seams stay closed (positions come from the welded mesh), and new
points take their neighbours' bone weights, so the result bends with the same skeleton.

    import smooth_mesh
    P, N, UV, JT, WT, TRI, MAT = smooth_mesh.subdivide(P, N, UV, JT, WT, TRI, MAT)
"""
import numpy as np


def _weld(P):
    key = np.round(P / 1e-3).astype(np.int64)
    _, weld = np.unique(key, axis=0, return_inverse=True)
    return weld.reshape(-1)


def _blend_weights(JT, WT, i, j):
    w = {}
    for a in (i, j):
        for k in range(JT.shape[1]):
            if WT[a, k] > 0:
                w[int(JT[a, k])] = w.get(int(JT[a, k]), 0.0) + 0.5 * float(WT[a, k])
    top = sorted(w.items(), key=lambda p: -p[1])[:4]
    total = sum(v for _, v in top) or 1.0
    jt = np.zeros(JT.shape[1], JT.dtype)
    wt = np.zeros(WT.shape[1], WT.dtype)
    for k, (bone, v) in enumerate(top):
        jt[k], wt[k] = bone, v / total
    return jt, wt


def subdivide(P, N, UV, JT, WT, TRI, MAT, levels=1, bulge=1.0):
    for _ in range(levels):
        P, N, UV, JT, WT, TRI, MAT = _once(P, N, UV, JT, WT, TRI, MAT, bulge)
    return P, N, UV, JT, WT, TRI, MAT


def _once(P, N, UV, JT, WT, TRI, MAT, bulge):
    TRI = np.asarray(TRI, np.int64)
    weld = _weld(P)
    count = weld.max() + 1
    face = np.cross(P[TRI[:, 1]] - P[TRI[:, 0]], P[TRI[:, 2]] - P[TRI[:, 0]])
    smooth = np.zeros((count, 3))
    for k in range(3):
        np.add.at(smooth, weld[TRI[:, k]], face)
    # keep the side the game's own normals face
    smooth /= np.maximum(np.linalg.norm(smooth, axis=1, keepdims=True), 1e-9)
    wn = smooth[weld]
    flip = np.sign(np.sum(wn * N, 1).mean())
    wn *= flip

    newP, newN, newUV, newJT, newWT = [list(a) for a in (P, N, UV, JT, WT)]
    mid = {}

    def midpoint(i, j):
        key = (min(i, j), max(i, j))
        if key in mid:
            return mid[key]
        p1, p2, n1, n2 = P[i], P[j], wn[i], wn[j]
        w12 = float(np.dot(p2 - p1, n1))
        w21 = float(np.dot(p1 - p2, n2))
        pos = (p1 + p2) / 2 - bulge * (w12 * n1 + w21 * n2) / 8
        n = N[i] + N[j]
        n = n / max(np.linalg.norm(n), 1e-9)
        jt, wt = _blend_weights(JT, WT, i, j)
        newP.append(pos)
        newN.append(n)
        newUV.append((UV[i] + UV[j]) / 2)
        newJT.append(jt)
        newWT.append(wt)
        mid[key] = len(newP) - 1
        return mid[key]

    tris, mats = [], []
    for (a, b, c), m in zip(TRI, MAT):
        ab, bc, ca = midpoint(a, b), midpoint(b, c), midpoint(c, a)
        tris += [(a, ab, ca), (ab, b, bc), (ca, bc, c), (ab, bc, ca)]
        mats += [m] * 4
    return (np.array(newP), np.array(newN), np.array(newUV), np.array(newJT, JT.dtype), np.array(newWT, WT.dtype),
            np.array(tris, np.uint32), np.array(mats, np.asarray(MAT).dtype))
