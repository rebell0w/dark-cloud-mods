"""sunk.py [ids..] : pieces whose built shape misses the drawn one: how far (share of the piece's thickness, and units) the surface is off at its worst."""
import sys, os, pickle; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np
from scipy.interpolate import LinearNDInterpolator
from paths import ROOT as R
for id in sys.argv[1:] or sorted(os.listdir(R+'/work/build')):
    try: d = pickle.load(open(f'{R}/work/build/{id}/a.pkl', 'rb')); b = np.load(f'{R}/work/build/{id}/b.npz')
    except Exception: continue
    Q = np.linalg.inv(d['Q'])[:3, :3]; L = np.ptp(b['V0'], axis=0).max(); out = []
    for i, p in enumerate(d['pieces']):
        if p['kind'] != 'plate' or p['frame'] is not None: continue
        M = np.linalg.inv(p['inst'][0]); t = np.unique(b['F0'][(b['I0'] == i)]); v = b['V0'][t] @ Q.T; v = v @ M[:3, :3].T+M[:3, 3]; v = v[v[:, 2] > p['c0']-1e-3]; k = p['d'] > .012
        if len(v) < 4 or not k.any(): continue
        G = p['P'][k]; h = G[:, 2]; top = np.percentile(h, 99); e = top-v[:, 2].max()
        if e > .02 and e > .12*(top-p['c0']): out.append((e/(top-p['c0']), e, p['name'], len(v)))
    if out: print(id, *[f'{n}:{s:.0%}({e:.2f},{c}pts)' for s, e, n, c in sorted(out, reverse=True)][:9], flush=True)
