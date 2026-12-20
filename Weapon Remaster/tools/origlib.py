"""The original weapons as numpy: load(id) -> list of meshes {name, P (points in weapon space), N, UV, T (triangles), M (mesh->weapon 4x4)}."""
import json
from pathlib import Path
import numpy as np
import paths
W = Path(paths.ROOT) / 'work'
DATA = Path(paths.DATA)
def local(n):
    if n.get('matrix'): return np.array(n['matrix'], float).reshape(4, 4).T
    M = np.eye(4)
    if n.get('rotation'):
        x, y, z, w = n['rotation']
        M[:3, :3] = [[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)], [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)], [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]]
    if n.get('scale'): M[:3, :3] = M[:3, :3] * np.array(n['scale'])
    if n.get('translation'): M[:3, 3] = n['translation']
    return M
SHADOW = {'c10w01s', 'w10s', 'w09s', 'w11_2', 'obj73', 'magazin_s'} | {f'{k:02}s' for k in range(13)}  # (solid boxes the game only casts shadows from)
def load(w, shadow=False):
    r = json.load(open(W / 'orig' / f'{w}.json')); nodes = r['nodes']; parent = {c: i for i, n in enumerate(nodes) for c in (n.get('children') or [])}
    def world(i): return (world(parent[i]) if i in parent else np.eye(4)) @ local(nodes[i])
    at = {n['name']: world(i) for i, n in enumerate(nodes)}
    body = [at[m['node']] for m in r['meshes'] if m['skin']]  # a slingshot is kept in its bending mesh's own space, and what else it has goes where it sits on that
    if body: at = {k: np.linalg.inv(body[0]) @ v for k, v in at.items()}
    out = []
    for m in r['meshes']:
        if not shadow and (m['node'] == w + 's' or m['node'] in SHADOW or m['node'].startswith('bmerge')): continue
        P, N, U, T = [], [], [], []; base = 0
        for q in m['prims']:
            P += q['p']; N += q['n']; U += q['uv']; i = q['i']
            if q['mode'] == 5: T += [(base+i[k], base+i[k+1], base+i[k+2]) if k % 2 == 0 else (base+i[k+1], base+i[k], base+i[k+2]) for k in range(len(i)-2)]
            else: T += [(base+i[k], base+i[k+1], base+i[k+2]) for k in range(0, len(i)-2, 3)]
            base += len(q['p'])
        P = np.array(P); M = np.eye(4) if m['skin'] else at[m['node']]
        T = [t for t in T if len({tuple(P[k]) for k in t}) == 3]
        out.append({'name': m['node'], 'L': P, 'P': P @ M[:3, :3].T + M[:3, 3], 'N': np.array(N) @ M[:3, :3].T, 'UV': np.array(U), 'T': np.array(T), 'M': M, 'skin': m['skin']})
    return out
def parts(w):
    """Connected pieces of the original: list of {mesh, V (welded points), F (faces), UV (per face corner), N (per corner), M}. Order: along the weapon."""
    out = []
    for mi, m in enumerate(load(w)):
        key = {}; idx = []
        for p in np.round(m['P'], 3): idx.append(key.setdefault(tuple(p), len(key)))
        V = np.array(list(key)); F = [(idx[a], idx[b], idx[c]) for a, b, c in m['T']]; keep = [k for k, f in enumerate(F) if len(set(f)) == 3]
        up = list(range(len(V)))
        def root(a):
            while up[a] != a: up[a] = up[up[a]]; a = up[a]
            return a
        for k in keep:
            a, b, c = F[k]; up[root(a)] = root(b); up[root(b)] = root(c)
        g = {}
        for k in keep: g.setdefault(root(F[k][0]), []).append(k)
        for ks in g.values():
            used = sorted({i for k in ks for i in F[k]}); at = {i: n for n, i in enumerate(used)}
            seen, fk = set(), []
            for k in ks:
                s = frozenset(F[k])
                if s not in seen: seen.add(s); fk.append(k)
            out.append({'mesh': mi, 'name': m['name'], 'V': V[used], 'F': np.array([[at[i] for i in F[k]] for k in fk]), 'UV': np.array([[m['UV'][i] for i in m['T'][k]] for k in fk]),
                        'N': np.array([[m['N'][i] for i in m['T'][k]] for k in fk]), 'M': m['M'], 'skin': m['skin']})
    long = int(np.argmax(np.ptp(np.vstack([p['V'] for p in out]), axis=0)))
    out.sort(key=lambda p: (p['mesh'], round(p['V'][:, long].mean(), 3)))
    return out
