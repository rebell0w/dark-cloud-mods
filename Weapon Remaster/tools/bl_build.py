"""blender -b -P bl_build.py -- id.. : meshes the pieces of work/build/<id>/a.pkl, bakes the shade between them and saves the master (blend/<id>.blend) and the levels (b.npz)."""
import bpy, sys, pickle, math, os, time
import numpy as np
from mathutils import Vector, Matrix
from mathutils.geometry import delaunay_2d_cdt
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from paths import ROOT; FAST = os.environ.get('FAST')
def samp(img, o, R, q, wrap=False):
    x, y = (q[..., 0]-o[0])*R-.5, (q[..., 1]-o[1])*R-.5; H, W = img.shape[:2]; x = np.clip(x, 0, W-1.001); y = y % H if wrap else np.clip(y, 0, H-1.001)
    i, j = np.floor(x).astype(int), np.floor(y).astype(int); u, v = x-i, y-j; j2 = (j+1) % H if wrap else j+1; j = j % H
    if img.ndim == 3: u, v = u[..., None], v[..., None]
    return (img[j, i]*(1-u)+img[j, i+1]*u)*(1-v)+(img[j2, i]*(1-u)+img[j2, i+1]*u)*v
def soft(a, s, wrap):
    if s < .5: return a
    n = int(s*3)+1; k = np.exp(-.5*(np.arange(-n, n+1)/s)**2); k /= k.sum()
    for ax in (0, 1):
        p = [(0, 0)]*a.ndim; p[ax] = (n, n); b = np.pad(a, p, 'wrap' if wrap and ax == 0 else 'edge'); c = np.cumsum(np.zeros(1)) ; b = np.moveaxis(b, ax, 0); r = np.zeros_like(np.moveaxis(a, ax, 0))
        for i, w in enumerate(k): r += w*b[i:i+r.shape[0]]
        a = np.moveaxis(r, 0, ax)
    return a
def normals(p):
    """The true normal picture of a surface grid."""
    if p['kind'] == 'organic': return None
    P = p['P'].astype(np.float32); wrap = p['kind'] == 'lathe'
    du = np.gradient(P, axis=1); dv = (np.roll(P, -1, 0)-np.roll(P, 1, 0))/2 if wrap else np.gradient(P, axis=0); n = np.cross(du, dv); l = np.linalg.norm(n, axis=-1, keepdims=True); n = n/np.maximum(l, 1e-12)
    if wrap:
        ax = P.mean(0, keepdims=True); out = P-ax; s = np.sign(np.sum(n*out, -1).mean()); n = n*(s or 1); bad = l[..., 0] < 1e-9
        if bad.any(): n[bad] = [0, 0, 0]
    if p['kind'] == 'wall': n = -n*1.
    return n.astype(np.float32)
def atlas_uv(p, q, chart, A):
    W, H, _ = A; c = np.array(p['charts'])[chart]; pl = np.array(p['place'])[chart]; D = pl[..., 3]; x, y = (q[..., 0]-c[..., 0])*D, (q[..., 1]-c[..., 1])*D; rot = pl[..., 2] > .5
    return np.stack([(pl[..., 0]+np.where(rot, y, x))/W, (pl[..., 1]+np.where(rot, x, y))/H], -1)
def plate(ps, i, lod, A):
    p = ps[i]; pts, edges, ring = p['lod'][lod]; V, E, F, *_ = delaunay_2d_cdt([Vector(x) for x in pts], edges, [], 0, 1e-5); V = np.array([tuple(v) for v in V]); F = np.array([f for f in F if len(f) == 3])
    F = F[samp(p['d'], p['o'], p['R'], V[F].mean(1)) > 0]; cr = (V[F[:, 1]]-V[F[:, 0]]); cr = cr[:, 0]*(V[F[:, 2]]-V[F[:, 0]])[:, 1]-cr[:, 1]*(V[F[:, 2]]-V[F[:, 0]])[:, 0]; F[cr < 0] = F[cr < 0][:, ::-1]; F = F[np.abs(cr) > 1e-9]
    h, hb = samp(p['h'], p['o'], p['R'], V), samp(p['back'], p['o'], p['R'], V); n = len(V); out = []
    N = soft(normals(p), max(1, .3*p['step']*p['R']), False); g = np.stack(np.gradient(p['d']), -1)[..., ::-1]*p['R']; dv = samp(p['d'], p['o'], p['R'], V); nf = samp(N, p['o'], p['R'], V+samp(g, p['o'], p['R'], V)*np.clip(2.5/p['R']-dv, 0, 1)[:, None]); nf /= np.linalg.norm(nf, axis=1, keepdims=True); uv = atlas_uv(p, V, np.zeros(n, int), A)
    out.append((i, 0, np.column_stack([V, h+p['c0']]), F, nf, uv)); 
    if not p['one']: out.append((i, 1, np.column_stack([V, p['c0']-hb]), F[:, ::-1], nf*[1, 1, -1], uv))
    if not p['one']:  # the rim between the two faces
        cnt = {}
        for f in F:
            for a, b in ((f[0], f[1]), (f[1], f[2]), (f[2], f[0])): cnt[(a, b)] = 1
        B = [e for e in cnt if (e[1], e[0]) not in cnt]; w = p['wall']; X, NN, UU, FF = [], [], [], []
        if w is not None:
            q = ps[w]; tab = q['tab']
            def along(m, v):  # arc length of an outline point
                best = (9, 0)
                for k, (l, t) in enumerate(tab):
                    d = l[1:]-l[:-1]; s = np.clip(((v-l[:-1])*d).sum(1)/np.maximum((d*d).sum(1), 1e-12), 0, 1); e = np.linalg.norm(v-l[:-1]-d*s[:, None], axis=1); j = int(e.argmin())
                    if e[j] < best[0]-1e-7: best = (e[j], t[j]+s[j]*(t[j+1]-t[j]), k)
                return best
        for a, b in B:
            if h[a]+hb[a] < .004 and h[b]+hb[b] < .004: pass
            t = V[b]-V[a]; nn = np.array([t[1], -t[0], 0]); nn /= max(np.linalg.norm(nn), 1e-9); k = len(X)
            X += [(*V[a], p['c0']+h[a]), (*V[a], p['c0']-hb[a]), (*V[b], p['c0']-hb[b]), (*V[b], p['c0']+h[b])]; NN += [nn]*4; FF += [(k, k+1, k+2), (k, k+2, k+3)]
            if w is None: UU += [uv[a], uv[a], uv[b], uv[b]]
            else:
                mid = along(None, (V[a]+V[b])/2)[1]; ends = [along(None, V[a]*.98+V[b]*.02)[1], along(None, V[b]*.98+V[a]*.02)[1]]; c = int(np.argmin([max(c[0]-mid, mid-c[0]-c[2]) for c in q['charts']])); cc = q['charts'][c]; ends = np.clip(ends, cc[0], cc[0]+cc[2])
                UU += list(atlas_uv(q, np.array([(ends[0], h[a]), (ends[0], -hb[a]), (ends[1], -hb[b]), (ends[1], h[b])]), np.full(4, c), A))
        X, NN = np.array(X), np.array(NN)  # neighbouring walls share their normal where the outline is smooth
        key = {}
        for k, v in enumerate(np.round(X, 5)): key.setdefault(tuple(v), []).append(k)
        N2 = NN.copy()
        for ks in key.values():
            for k in ks: s = sum(NN[j] for j in ks if NN[j] @ NN[k] > .75); N2[k] = s/np.linalg.norm(s)
        out.append((i if w is None else w, 2, X, np.array(FF), N2, np.array(UU)))
    if p['frame'] is not None:
        M = np.array(p['frame'], float); out = [(a, b, v @ M[:3, :3].T+M[:3, 3], f if np.linalg.det(M[:3, :3]) > 0 else f[:, ::-1], n @ M[:3, :3].T, u) for a, b, v, f, n, u in out]
    return out
def lathe(ps, i, lod, A):
    p = ps[i]; k = (1, 2.4, 6)[lod]; tl = p['charts'][0][2]; st = p['step']*k; fine = (p['fine'] or p['step']*2)*k; corn = np.unique(np.round(p['corn'], 5)); t = [corn[0]]
    for c in corn[1:]:
        n = max(1, int(np.ceil((c-t[-1])/fine))); t += list(np.linspace(t[-1], c, n+1)[1:]) if c-t[-1] > .004 else []
    t = np.array(t); seg = max(6, int(round(p['seg']/(1, 1.7, 3)[lod]))); H = p['charts'][0][3]; v = np.linspace(0, H, seg+1); q = np.stack(np.meshgrid(t, v, indexing='ij'), -1); R = p['R']; h0 = p['P'].shape[0]
    qs = q.copy(); qs[..., 1] *= h0/R/H; X = samp(p['P'], (0, 0), R, qs, True); N = samp(soft(normals(p), max(1, .25*st*R if lod == 0 else 2), True), (0, 0), R, qs, True); l = np.linalg.norm(N, axis=-1, keepdims=True); N = N/np.maximum(l, 1e-6)
    for row in (0, -1):  # shut tips
        if np.ptp(X[row], axis=0).max() < .02: X[row] = X[row].mean(0); a = X[row].mean(0)-X[1 if row == 0 else -2].mean(0); N[row] = N[row]*.2+a/max(np.linalg.norm(a), 1e-9); N[row] /= np.linalg.norm(N[row], axis=-1, keepdims=True)
    n, m = len(t), seg+1; I = np.arange(n*m).reshape(n, m); F = np.concatenate([np.stack([I[:-1, :-1], I[1:, :-1], I[1:, 1:]], -1).reshape(-1, 3), np.stack([I[:-1, :-1], I[1:, 1:], I[:-1, 1:]], -1).reshape(-1, 3)]); X, N = X.reshape(-1, 3), N.reshape(-1, 3)
    cr = np.cross(X[F[:, 1]]-X[F[:, 0]], X[F[:, 2]]-X[F[:, 0]]); ok = np.linalg.norm(cr, axis=1) > 1e-9; F, cr = F[ok], cr[ok]; w = (cr*N[F].mean(1)).sum()
    if w < 0: F = F[:, ::-1]
    return [(i, 0, X, F, N, atlas_uv(p, q.reshape(-1, 2), np.zeros(n*m, int), A))]
def organic(ps, i, lod, A):
    p = ps[i]; me = bpy.data.meshes.new(p['name']); me.from_pydata(p['V0'].tolist(), [], p['F0'].tolist()); ob = bpy.data.objects.new(p['name'], me); bpy.context.scene.collection.objects.link(ob)
    uv = me.uv_layers.new(name='q'); uv.data.foreach_set('uv', p['UV0'].reshape(-1)); import bmesh; bm = bmesh.new(); bm.from_mesh(me); bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    ul = bm.loops.layers.uv.active; cl = bm.edges.layers.float.get('crease_edge') or bm.edges.layers.float.new('crease_edge')
    for e in bm.edges: e[cl] = 0 if len(e.link_faces) != 2 else float(np.clip((math.degrees(e.calc_face_angle())-p['crease'])/30, 0, .9))
    bmesh.ops.join_triangles(bm, faces=bm.faces, angle_face_threshold=math.radians(25), angle_shape_threshold=math.radians(60), cmp_uvs=True); bm.to_mesh(me); bm.free()
    bpy.context.view_layer.objects.active = ob; ob.select_set(True); s = max(0, p['sub']-lod)
    if s: m = ob.modifiers.new('s', 'SUBSURF'); m.levels = m.render_levels = s; m.uv_smooth = 'PRESERVE_BOUNDARIES'; bpy.ops.object.modifier_apply(modifier='s')
    bpy.ops.object.modifier_add(type='TRIANGULATE'); bpy.ops.object.modifier_apply(modifier=ob.modifiers[-1].name); me = ob.data
    n = len(me.vertices); V = np.empty(n*3); me.vertices.foreach_get('co', V); V = V.reshape(-1, 3); F = np.empty(len(me.polygons)*3, int); me.loops.foreach_get('vertex_index', F); F = F.reshape(-1, 3); Q = np.empty(len(F)*6); me.uv_layers[0].data.foreach_get('uv', Q); Q = Q.reshape(-1, 3, 2); bpy.data.objects.remove(ob)
    fn = np.cross(V[F[:, 1]]-V[F[:, 0]], V[F[:, 2]]-V[F[:, 0]]); vn = np.zeros_like(V); [np.add.at(vn, F[:, k], fn) for k in range(3)]; vn /= np.maximum(np.linalg.norm(vn, axis=1, keepdims=True), 1e-9)
    if p['h'].any() or p['inflate']:  # its relief, the same on both sides of a seam
        h = samp(p['h'], p['o'], p['R'], Q); s, c = np.zeros(n), np.zeros(n); [(np.add.at(s, F[:, k], h[:, k]), np.add.at(c, F[:, k], 1)) for k in range(3)]; V = V+vn*(s/np.maximum(c, 1)+p['inflate'])[:, None]
        fn = np.cross(V[F[:, 1]]-V[F[:, 0]], V[F[:, 2]]-V[F[:, 0]])
    fu = fn/np.maximum(np.linalg.norm(fn, axis=1, keepdims=True), 1e-12); adj = [[] for _ in range(n)]
    for k, f in enumerate(F):
        for j in f: adj[j].append(k)
    lim = math.cos(math.radians(p['sharp']+12)); NC = np.zeros((len(F), 3, 3))
    for k, f in enumerate(F):
        for j, v in enumerate(f): a = adj[v]; w = fn[a][(fu[a] @ fu[k]) > lim].sum(0); NC[k, j] = w/max(np.linalg.norm(w), 1e-12)
    ch = np.array(p['charts']); mid = Q.mean(1); c = np.array([int(np.argmin([max(b[0]-x, x-b[0]-b[2], b[1]-y, y-b[1]-b[3]) for b in ch])) for x, y in mid]); U = atlas_uv(p, Q, np.repeat(c[:, None], 3, 1), A)
    return [(i, 0, V[F].reshape(-1, 3), np.arange(len(F)*3).reshape(-1, 3), NC.reshape(-1, 3), U.reshape(-1, 2))]
def weld(V, N, U, F):
    k = np.round(np.column_stack([V*2000, N*200, U*8192])).astype(np.int64); _, a, inv = np.unique(k, axis=0, return_index=True, return_inverse=True); F = inv.reshape(-1)[F]; F = F[(F[:, 0] != F[:, 1]) & (F[:, 1] != F[:, 2]) & (F[:, 0] != F[:, 2])]; return V[a], N[a], U[a], F
def build(id):
    t0 = time.time(); bpy.ops.wm.read_factory_settings(use_empty=True); d = pickle.load(open(f'{ROOT}/work/build/{id}/a.pkl', 'rb')); ps = d['pieces']; A = d['atlas']; Q = d['Q']; res = {}; info = []
    for lod in range(3):
        Vs, Ns, Us, Fs, Pi, Me, First = [], [], [], [], [], [], []; n = 0
        for i, p in enumerate(ps):
            if p['kind'] == 'wall': continue
            for (pi, side, V, F, N, U) in {'plate': plate, 'lathe': lathe, 'organic': organic}[p['kind']](ps, i, lod, A):
                for k, M in enumerate(p['inst']):
                    M = Q @ M; V2 = V @ M[:3, :3].T+M[:3, 3]; m3 = np.linalg.inv(M[:3, :3]).T; N2 = N @ m3.T; N2 /= np.maximum(np.linalg.norm(N2, axis=1, keepdims=True), 1e-9); F2 = F if np.linalg.det(M[:3, :3]) > 0 else F[:, ::-1]
                    Vs.append(V2); Ns.append(N2); Us.append(U); Fs.append(F2+n); n += len(V); Pi += [pi]*len(F); Me += [p['mesh']]*len(F); First += [k == 0 and (side != 1)]*len(F)
        V, N, U, F = np.vstack(Vs), np.vstack(Ns), np.vstack(Us), np.vstack(Fs); res[f'V{lod}'], res[f'N{lod}'], res[f'U{lod}'], res[f'F{lod}'], res[f'I{lod}'], res[f'E{lod}'], res[f'S{lod}'] = V.astype('f4'), N.astype('f4'), U.astype('f4'), F.astype('i4'), np.array(Pi), np.array(Me), np.array(First); info.append(len(F))
    # shade between the pieces
    V, N, U, F, S = (res[k+'0'] for k in 'VNUFS'); me = bpy.data.meshes.new(id); me.from_pydata(V.tolist(), [], F.tolist()); ob = bpy.data.objects.new(id, me); sc = bpy.context.scene; sc.collection.objects.link(ob)
    uv = me.uv_layers.new(name='atlas'); uc = U[F].copy(); uc[..., 1] = 1-uc[..., 1]; uc[~S] += 2; uv.data.foreach_set('uv', uc.reshape(-1)); me.normals_split_custom_set(N[F].reshape(-1, 3).tolist())
    for k, p in enumerate(ps): me.attributes.get('piece') or me.attributes.new('piece', 'INT', 'FACE')
    me.attributes['piece'].data.foreach_set('value', res['I0'].astype('i4')); mat = bpy.data.materials.new('bake'); mat.use_nodes = True; me.materials.append(mat); nt = mat.node_tree; nt.nodes.clear(); o = nt.nodes.new('ShaderNodeOutputMaterial'); em = nt.nodes.new('ShaderNodeEmission'); ao = nt.nodes.new('ShaderNodeAmbientOcclusion'); size = float(np.ptp(V, axis=0).max())
    ao.inputs['Distance'].default_value = size*.09; ao.samples = 8; nt.links.new(ao.outputs['AO'], em.inputs['Color']); nt.links.new(em.outputs[0], o.inputs[0]); W, H = A[0]//2, A[1]//2; im = bpy.data.images.new('ao', W, H, float_buffer=True); tn = nt.nodes.new('ShaderNodeTexImage'); tn.image = im; nt.nodes.active = tn
    sc.render.engine = 'CYCLES'; sc.cycles.samples = 6 if FAST else 24; sc.cycles.device = 'CPU'; sc.render.threads_mode = 'FIXED'; sc.render.threads = int(os.environ.get('TH', 6)); sc.render.bake.margin = 8; bpy.context.view_layer.objects.active = ob; ob.select_set(True); bpy.ops.object.bake(type='EMIT', margin=8)
    a = np.empty(W*H*4, np.float32); im.pixels.foreach_get(a); res['ao'] = a.reshape(H, W, 4)[::-1, :, 0]
    np.savez(f'{ROOT}/work/build/{id}/b.npz', **res); uc[~S] -= 2; uv.data.foreach_set('uv', uc.reshape(-1)); bpy.data.images.remove(im); os.makedirs(f'{ROOT}/blend', exist_ok=True); bpy.ops.wm.save_as_mainfile(filepath=f'{ROOT}/blend/{id}.blend', compress=True)
    print(f'BUILT {id} tris {info} verts {len(V)} atlas {A[0]}x{A[1]} {A[2]:.0f} px/unit {time.time()-t0:.1f}s')
if __name__ == '__main__':
    for id in sys.argv[sys.argv.index('--')+1:]: build(id)
