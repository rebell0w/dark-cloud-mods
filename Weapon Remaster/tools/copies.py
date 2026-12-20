"""py copies.py : every copy of every weapon in the game's data, matched the way the game does it (weapon_look.cpp, WeaponLookFound): all known points are there within .03, and no others. Prints the copies that would keep the old look."""
import sys, os, collections; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pathlib import Path
from concurrent.futures import ProcessPoolExecutor
import numpy as np, extract as X, origlib as O
from names import NAMES
HERO = ('c01w', 'c04w', 'c06w', 'c05w', 'c10w', 'c18w'); REACH = .03
IDS = [k for k in NAMES if (X.O/f'{k}.json').exists() and k != 'c01w20']
def known():
    out = collections.defaultdict(list)
    for k in IDS:
        for mi, m in enumerate(O.load(k)): out[k].append((mi, np.unique(np.round(m['L'], 3), axis=0)))
    return out
def same(P, Q):
    d = np.abs(P[:, None]-Q[None]).max(2) < REACH; return d.any(0).all() and d.any(1).all()
K = None
def check(f):
    global K
    K = K or known(); p = Path(f); row = []
    try: r = X.read(p)
    except Exception as e: return f, [('unreadable', str(e)[:60])]
    for m in r['meshes']:
        if not m['prims']: continue
        t = m['prims'][0]['mat'] or ''; names = {t.rsplit('_', 1)[0], t, p.stem}; A = [v for q in m['prims'] for v in q['p']]; P = np.unique(np.round(np.array(A), 3), axis=0); ids = [k for k in IDS if k in names] or [k for k in IDS if k in t]
        if not ids or len(A) < 8 or (m['node'] or '') in O.SHADOW or (m['node'] or '') == p.stem+'s' or (m['node'] or '').startswith('bmerge'): continue
        row.append((m['node'], t, len(P), [(k, mi) for k in ids for mi, Q in K[k] if same(P, Q)]))
    return f, row
if __name__ == '__main__':
    files = [str(p) for h in HERO for p in X.D.rglob(h+'*.gltf') if 'normalized' not in p.parts]; seen = collections.Counter(); bad = []
    with ProcessPoolExecutor(4) as ex:
        for f, row in ex.map(check, files, chunksize=8):
            for node, *rest in row:
                if rest[0] == 'unreadable' or not rest[-1]: bad.append((os.path.relpath(f, X.D).replace('\\', '/'), node, *rest))
                else: seen[rest[-1][0][0]] += 1
    print(len(files), 'files;', sum(seen.values()), 'pieces take the new model; weapons never met:', [k for k in IDS if not seen[k]]); [print('keeps the old look:', *b) for b in bad]
