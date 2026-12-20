"""py pack.py [id..] : out/maps + work/build -> data/weapons/<id>.dcw, _a.bct, _b.bct (game size), then weapons.dcwi over every weapon that is there.
a: colour, alpha = how open the point is (over one half) or its glow (under). b: normal xy, roughness, metal."""
import sys, os, json, pickle, struct, time
import numpy as np, cv2
from scipy.spatial import cKDTree
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import origlib as O
from paths import ROOT, OUT
W6 = np.array([0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64], np.float32) / 64


def bc7(a):
    """BC7 mode 6 blocks of an RGBA picture (0..1)."""
    h, w = a.shape[:2]; a = np.pad(a, [(0, -h % 4), (0, -w % 4), (0, 0)], 'edge'); h, w = a.shape[:2]
    X = (np.clip(a, 0, 1).astype(np.float32) * 255).reshape(h // 4, 4, w // 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 4)
    m = X.mean(1, keepdims=True); D = X - m; cov = np.einsum('nij,nik->njk', D, D); ax = np.ones((len(X), 4), np.float32)
    for _ in range(6): ax = np.einsum('nij,nj->ni', cov, ax); ax /= np.maximum(np.linalg.norm(ax, axis=1, keepdims=True), 1e-6)
    t = np.einsum('nij,nj->ni', D, ax); e = [m[:, 0] + t.min(1)[:, None] * ax, m[:, 0] + t.max(1)[:, None] * ax]; best = None
    for _ in range(3):
        q = []
        for v in e:
            v = np.clip(v, 0, 255); opts = [(np.clip(np.round((v - p) / 2), 0, 127), p) for p in (0, 1)]; err = [((o * 2 + p - v) ** 2).sum(1) for o, p in opts]
            p = (err[1] < err[0]).astype(int); q.append((np.where(p[:, None] == 1, opts[1][0], opts[0][0]).astype(int), p))
        E = [(v * 2 + p[:, None]).astype(np.float32) for v, p in q]; d = E[1] - E[0]; s = np.einsum('nij,nj->ni', X - E[0][:, None], d) / np.maximum((d * d).sum(1), 1e-3)[:, None]
        idx = np.abs(s[..., None] - W6).argmin(-1); w_ = W6[idx]; err = ((E[0][:, None] + w_[..., None] * d[:, None] - X) ** 2).sum((1, 2)); new = [q[0][0], q[0][1], q[1][0], q[1][1], idx, err]
        if best is None: best = new
        else:
            up = err < best[5]
            for k, v in enumerate(new): best[k][up] = v[up]
        aa, ab, bb = ((1 - w_) ** 2).sum(1), ((1 - w_) * w_).sum(1), (w_ ** 2).sum(1); xa, xb = np.einsum('ni,nij->nj', 1 - w_, X), np.einsum('ni,nij->nj', w_, X); det = aa * bb - ab * ab; ok = det > 1e-3; det = np.where(ok, det, 1)[:, None]
        e = [np.where(ok[:, None], (xa * bb[:, None] - xb * ab[:, None]) / det, E[0]), np.where(ok[:, None], (xb * aa[:, None] - xa * ab[:, None]) / det, E[1])]
    v0, p0, v1, p1, idx, _ = best; flip = idx[:, 0] >= 8; v0, v1 = np.where(flip[:, None], v1, v0), np.where(flip[:, None], v0, v1); p0, p1 = np.where(flip, p1, p0), np.where(flip, p0, p1); idx = np.where(flip[:, None], 15 - idx, idx)
    lo, hi, at = np.full(len(X), 64, np.uint64), np.zeros(len(X), np.uint64), 7
    def put(v, n):
        nonlocal lo, hi, at
        v = v.astype(np.uint64)
        if at < 64:
            lo |= v << np.uint64(at)
            if at + n > 64: hi |= v >> np.uint64(64 - at)
        else: hi |= v << np.uint64(at - 64)
        at += n
    for ch in range(4): put(v0[:, ch], 7); put(v1[:, ch], 7)
    put(p0, 1); put(p1, 1)
    for k in range(16): put(idx[:, k], 3 if k == 0 else 4)
    assert at == 128
    return np.stack([lo, hi], 1).astype('<u8').tobytes()


def write(path, data):
    open(path + '.new', 'wb').write(data); os.replace(path + '.new', path)


def picture(path, a, normal=False):
    h, w = a.shape[:2]; out, n = [], 0
    while True:
        out.append(bc7(a)); n += 1
        if min(a.shape[:2]) <= 4: break
        a = a.reshape(a.shape[0] // 2, 2, a.shape[1] // 2, 2, -1).mean((1, 3))
        if normal: pass  # (a shortened normal only flattens, and the shader takes the rest as z)
    write(path, b'BCT1' + struct.pack('<4I', w, h, n, 7) + b''.join(out))


def controls(id, mi):
    """The original's points in a mesh's own space."""
    m = O.load(id)[mi]; key = {}
    for p in np.round(m['L'], 3): key.setdefault(tuple(p), len(key))
    return m, np.array(list(key), np.float32)


def follow(m, V):
    """Each fine point goes with the nearest place on the game's own surface: that triangle's three points and how much of each."""
    key = {}; at = np.array([key.setdefault(tuple(p), len(key)) for p in np.round(m['L'], 3)]); T = at[m['T']]; C = np.array(list(key)); T = T[np.linalg.norm(np.cross(C[T[:, 1]] - C[T[:, 0]], C[T[:, 2]] - C[T[:, 0]]), axis=1) > 1e-7]
    A, B, D = C[T[:, 0]], C[T[:, 1]] - C[T[:, 0]], C[T[:, 2]] - C[T[:, 0]]; bb, bd, dd = (B * B).sum(1), (B * D).sum(1), (D * D).sum(1); den = bb * dd - bd * bd; I, W = np.zeros((len(V), 4), int), np.zeros((len(V), 4))
    for s in range(0, len(V), 1000):
        q = V[s:s+1000, None] - A; qb, qd = (q * B).sum(2), (q * D).sum(2); v, w = (dd * qb - bd * qd) / den, (bb * qd - bd * qb) / den; inn = (v >= 0) & (w >= 0) & (v + w <= 1); t1, t2 = (qb / bb).clip(0, 1), (qd / dd).clip(0, 1); E = D - B; t3 = (((q - B) * E).sum(2) / (E * E).sum(1)).clip(0, 1); z = 0 * t1
        c = np.stack([np.stack([np.where(inn, v, 9), np.where(inn, w, 9)], 2), np.stack([t1, z], 2), np.stack([z, t2], 2), np.stack([1 - t3, t3], 2)]); d = np.linalg.norm(q[None] - c[..., :1] * B - c[..., 1:] * D, axis=3); d[0] = np.where(inn, d[0], 1e9); d = np.where(np.isfinite(d), d, 1e9); k = d.transpose(1, 0, 2).reshape(len(q), -1).argmin(1); e, f = k // len(T), k % len(T); u = c[e, np.arange(len(q)), f]
        I[s:s+1000, :3] = T[f]; W[s:s+1000, :3] = np.column_stack([1 - u.sum(1), u])
    assert np.allclose(W.sum(1), 1) and W.min() > -1e-6
    return I, W


HIDE = {('c04w08', 1), ('c01w21', 1), ('c01w22', 1), ('c01w23', 1)}  # sub-meshes whose parts were remade inside another one: the game's own must not show as well


def weapon(id):
    t0 = time.time(); d = pickle.load(open(f'{ROOT}/work/build/{id}/a.pkl', 'rb')); b = np.load(f'{ROOT}/work/build/{id}/b.npz'); os.makedirs(OUT, exist_ok=True); rd = lambda n: cv2.imread(f'{ROOT}/out/maps/{id}_{n}.png', cv2.IMREAD_UNCHANGED).astype(np.float32) / 255
    base, orm, nrm = rd('base'), rd('orm'), rd('nrm'); half = lambda a: a.reshape(a.shape[0] // 2, 2, a.shape[1] // 2, 2, -1).mean((1, 3)); col = half(base[..., [2, 1, 0]] ** 2.2) ** (1 / 2.2); glow, ao = half(base[..., 3:]), half(orm[..., 2:]); alpha = np.where(glow > .02, .48 - glow * .48, .52 + ao * .48)
    picture(f'{OUT}/{id}_a.bct', np.dstack([col, alpha])); picture(f'{OUT}/{id}_b.bct', np.dstack([half(nrm[..., [2, 1]]), half(orm[..., 1:2]), half(orm[..., 0:1])]))
    meshes = O.load(id); out = [b'DCW1', struct.pack('<I', len(meshes))]; used = []
    for mi, m in enumerate(meshes):
        inv = np.linalg.inv(m['M']); nm = m['M'][:3, :3].T; _, ctl = controls(id, mi); any_ = (b['E0'] == mi).any(); used.append(bool(any_) or (id, mi) in HIDE); flip = np.linalg.det(inv[:3, :3]) < 0
        for l in range(3):
            V, N, U, F = b[f'V{l}'], b[f'N{l}'], b[f'U{l}'], b[f'F{l}'][b[f'E{l}'] == mi]
            if not any_: V, N, U, F = np.zeros((1, 3), 'f4'), np.zeros((1, 3), 'f4'), np.zeros((1, 2), 'f4'), np.zeros((0, 3), int)
            ids, F = np.unique(F, return_inverse=True) if len(F) else (np.zeros(1, int), F); F = np.asarray(F).reshape(-1, 3); V, N, U = V[ids] @ inv[:3, :3].T + inv[:3, 3], N[ids] @ nm.T, U[ids]; N = N / np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-9)
            k = np.round(np.column_stack([V * 4000, N * 250, U * 16384])).astype(np.int64); _, a, iv = np.unique(k, axis=0, return_index=True, return_inverse=True); F = iv.reshape(-1)[F]; V, N, U = V[a], N[a], U[a]; F = F[(F[:, 0] != F[:, 1]) & (F[:, 1] != F[:, 2]) & (F[:, 0] != F[:, 2])] if len(F) else F
            if not len(F) and used[-1]: F = np.zeros((1, 3), int)  # (one triangle of no size: nothing to see)
            if flip: F = F[:, ::-1]
            assert len(V) < 65536, id
            rec = np.zeros(len(V), np.dtype([('p', '<f4', 3), ('n', '<i2', 4), ('u', '<u2', 2)])); rec['p'] = V; rec['n'][:, :3] = np.round(N * 32767); rec['u'] = np.round(U.clip(0, 1) * 65535); bend = int(bool(m['skin'])); out += [struct.pack('<3I', len(V), F.size, bend), rec.tobytes()]
            if bend: I, w = follow(m, V); out += [I.astype('<u2').tobytes(), w.astype('<f4').tobytes()]
            out.append(F.astype('<u2').tobytes() + (b'\0\0' if F.size % 2 else b''))
    write(f'{OUT}/{id}.dcw', b''.join(out)); json.dump(used, open(f'{ROOT}/work/build/{id}/used.json', 'w')); print(f'PACKED {id} {sum(os.path.getsize(f"{OUT}/{id}{e}") for e in (".dcw", "_a.bct", "_b.bct"))//1024} KB {time.time()-t0:.1f}s', flush=True)


# The game's other cuts of a weapon (lying in a chest) -> (file in the game's data, node, weapon, mesh).
# Left alone on purpose: main_wep/c01w40, c01w41 and gedit/s78's c01w41 (a blue sword of another design under that name), gedit/e03's c01w12 (the Macho Sword flexing in its scene).
ALSO = [('dun/item/main_wep/c01w15.gltf', 'w15', 'c01w15', 1), ('dun/item/main_wep/c01w25.gltf', 'c01w25__m2', 'c01w25', 0)]


def index():
    """weapons.dcwi: which texture and which points belong to which of our meshes."""
    import extract as X
    out, n = [], 0; pad = lambda s: s.encode().ljust(16, b'\0')
    def add(id, texture, mi, bends, c): out.append(pad(id) + pad(texture) + struct.pack('<3I', mi, bends, len(c)) + np.asarray(c, '<f4').tobytes())
    for f in sorted(os.listdir(OUT)):
        if not f.endswith('.dcw'): continue
        id = f[:-4]; used = json.load(open(f'{ROOT}/work/build/{id}/used.json')); named = {(m['node'] or m['mesh']): m['prims'][0]['mat'] for m in json.load(open(f'{ROOT}/work/orig/{id}.json'))['meshes'] if m['prims']}
        for mi, m in enumerate(O.load(id)):
            if used[mi]: add(id, named[m['name']], mi, int(bool(m['skin'])), controls(id, mi)[1])
        for file, node, w, mi in ALSO:
            if w != id or not used[mi]: continue
            m = next(m for m in X.read(X.D / file)['meshes'] if m['node'] == node); add(id, m['prims'][0]['mat'], mi, 0, np.unique(np.round(np.array([v for q in m['prims'] for v in q['p']]), 3), axis=0))
    write(f'{OUT}/weapons.dcwi', b'DCWI' + struct.pack('<I', len(out)) + b''.join(out)); print('INDEX', len(out), 'meshes')


if __name__ == '__main__':
    for id in sys.argv[1:]: weapon(id)
    index()
