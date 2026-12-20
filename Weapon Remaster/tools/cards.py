"""Which pieces of the originals are cut out of their picture by alpha."""
import sys, os, glob; sys.path.insert(0, 'tools'); sys.path.insert(0, 'tools/specs')
import numpy as np, cv2, origlib as O
from paths import DATA; D = DATA+'/textures/commenu/weapon/'
ids = sys.argv[1:] or sorted(os.path.basename(f)[:6] for f in glob.glob(D+'c*_0.png'))
for id in ids:
    try: ps = O.parts(id)
    except Exception as e: print(id, 'x', e); continue
    f = D+id+'_0.png'
    if not os.path.exists(f): continue
    t = cv2.imread(f, -1)
    if t is None or t.ndim < 3 or t.shape[2] < 4: continue
    h, w = t.shape[:2]; g = np.random.default_rng(0)
    for k, p in enumerate(ps):
        U = p['UV']; i = g.integers(0, len(U), 4000); u, v = g.random((2, 4000)); q = u+v > 1; u[q], v[q] = 1-u[q], 1-v[q]; q = U[i, 0]*(1-u-v)[:, None]+U[i, 1]*u[:, None]+U[i, 2]*v[:, None]
        a = t[np.floor(q[:, 1]*h).astype(int) % h, np.floor(q[:, 0]*w).astype(int) % w, 3]; c = (a < 64).mean(); s = ((a >= 64) & (a < 120)).mean()
        if c > .02 or s > .05: V = p['V']; print(id, 'piece', k, 'tris', len(p['F']), f'cut {c:.2f} half {s:.2f}', np.round(V.min(0), 2), np.round(V.max(0), 2))
