"""loose.py [id..] : pieces of a finished weapon that touch nothing else, so they would hang in the air. Prints the piece, where it is and the gap (both in the weapon's own units)."""
import sys, os, glob, pickle; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np
from paths import ROOT
from scipy.sparse import coo_matrix
from scipy.sparse.csgraph import connected_components
from scipy.spatial import cKDTree
def loose(id, gap=.006):
    b = np.load(f'{ROOT}/work/build/{id}/b.npz'); a = pickle.load(open(f'{ROOT}/work/build/{id}/a.pkl', 'rb')); V, F, I = b['V0'], b['F0'], b['I0']; big = np.ptp(V, axis=0).max()
    _, w = np.unique(np.round(V/big, 5), axis=0, return_inverse=True); w = w.ravel(); E = np.vstack([w[F][:, [0, 1]], w[F][:, [1, 2]]]); n = w.max()+1; k = connected_components(coo_matrix((np.ones(len(E)), (E[:, 0], E[:, 1])), (n, n)), directed=False)[1][w[F[:, 0]]]
    T = V[F]; ar = np.linalg.norm(np.cross(T[:, 1]-T[:, 0], T[:, 2]-T[:, 0]), axis=1); r = np.random.default_rng(1); c = r.choice(len(F), 150000, p=ar/ar.sum()); u = r.random((len(c), 2)); u = np.where(u.sum(1, keepdims=True) > 1, 1-u, u); S = T[c, 0]+(T[c, 1]-T[c, 0])*u[:, :1]+(T[c, 2]-T[c, 0])*u[:, 1:]; out = []
    S = np.vstack([S, T.mean(1), V[F[:, 0]]]); K = np.r_[k[c], k, k]
    for q in range(k.max()+1):
        m = K == q; o = ~m
        if not o.any() or not m.any(): continue
        # shortcut: a piece wholly sunk inside another is also named; look at it once
        d = cKDTree(S[o]).query(S[m])[0].min()/big
        if d > gap: f = k == q; C = np.linalg.inv(a['Q'])[:3, :3] @ T[f].reshape(-1, 3).mean(0); out.append((d, np.ptp(T[f].reshape(-1, 3), axis=0).max()/big, C, a['names'][I[f][0]] if len(a['names']) > I[f][0] else I[f][0]))
    return out
if __name__ == '__main__':
    for id in sys.argv[1:] or sorted(os.path.basename(os.path.dirname(f)) for f in glob.glob(f'{ROOT}/work/build/*/b.npz')):
        for d, s, C, nm in loose(id): print(f'{id} {nm} at {C.round(2).tolist()} gap {d:.3f} size {s:.3f} of the length')
