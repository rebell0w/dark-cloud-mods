"""py compose.py id.. : paints the pieces, puts them on the weapon's one picture and writes the masters out/maps/<id>_{base,orm,nrm}.png (metal, rough, shade; glow in base alpha)."""
import sys, os, pickle, time
import numpy as np, cv2
from scipy import ndimage as ndi
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mats
from mats import blur, sm, mix
from paths import ROOT
def grads(P, wrap):
    du = np.gradient(P, axis=1); dv = (np.roll(P, -1, 0)-np.roll(P, 1, 0))/2 if wrap else np.gradient(P, axis=0); return du, dv
unit = lambda v: v/np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-9)
def wblur(a, s, wrap):
    if not wrap or s < .3: return blur(a, s)
    n = min(int(s*3)+1, a.shape[0]); b = np.concatenate([a[-n:], a, a[:n]]); return blur(b, s)[n:-n]
def surface(p):
    """True normals, tangents and how sharp the surface turns (edges, hollows) of a grid."""
    R = p['R']; wrap = p['kind'] == 'lathe'; P = p['P']; du, dv = grads(P, wrap); n = np.cross(du, dv); l = np.linalg.norm(n, axis=-1); n = n/np.maximum(l, 1e-12)[..., None]
    if wrap: s = np.sign((n*(P-P.mean(0, keepdims=True))).sum(-1).mean()) or 1; n = n*s
    if p['kind'] == 'wall': n = -n
    return n.astype(np.float32), unit(du).astype(np.float32), unit(dv).astype(np.float32)
def curve(p, N, Tu, Tv):
    R = p['R']; wrap = p['kind'] == 'lathe'; e, v = 0, 0
    for s, w in ((.012, .8), (.03, 1.), (.08, .7)):
        B = np.dstack([wblur(N[..., k], max(s*R, .8), wrap) for k in range(3)]); du, dv = grads(B, wrap); k = ((du*Tu).sum(-1)+(dv*Tv).sum(-1))*R
        if wrap: k = k-np.median(k, axis=0, keepdims=True)*.6  # (roundness of a rod is no edge)
        k = k*s*w; e = np.maximum(e, k); v = np.maximum(v, -k)
    return sm((e-.10)/.55), sm((v-.06)/.5)
def compose(id, size=None, prev=True):
    t0 = time.time(); d = pickle.load(open(f'{ROOT}/work/build/{id}/a.pkl', 'rb')); b = np.load(f'{ROOT}/work/build/{id}/b.npz'); W, H, D = d['atlas']; base = np.zeros((H, W, 3), np.float32); orm = np.zeros((H, W, 3), np.float32); glow = np.zeros((H, W), np.float32); nrm = np.zeros((H, W, 3), np.float32); nrm[..., 2] = 1; got = np.zeros((H, W), bool)
    ao = cv2.resize(b['ao'], (W, H), interpolation=cv2.INTER_LINEAR)
    V, NV, UV, F, I, S = b['V0'], b['N0'], b['U0'], b['F0'], b['I0'], b['S0']; Qi = np.linalg.inv(d['Q'])
    # the mesh's own normals over the picture (first copy of every piece), back in the piece's axes
    Nv = np.zeros((H, W, 3), np.float32); Ta = np.zeros((H, W, 3), np.float32); Tb = np.zeros((H, W, 3), np.float32); hit = np.zeros((H, W), bool); laid = np.zeros((H, W), np.uint8)
    minv = {}
    for i, p in enumerate(d['pieces']): m = (d['Q'] @ p['inst'][0])[:3, :3]; minv[i] = m
    for f in np.nonzero(S)[0]:
        t = F[f]; m = minv[I[f]]; x, y = UV[t, 0]*W-.5, UV[t, 1]*H-.5; dd = (x[1]-x[0])*(y[2]-y[0])-(x[2]-x[0])*(y[1]-y[0])
        if abs(dd) < 1e-5: continue
        x0, x1, y0, y1 = int(np.floor(x.min())), int(np.ceil(x.max())), int(np.floor(y.min())), int(np.ceil(y.max())); x0, y0, x1, y1 = max(x0, 0), max(y0, 0), min(x1, W-1), min(y1, H-1); X, Y = np.meshgrid(np.arange(x0, x1+1), np.arange(y0, y1+1))
        u = ((X-x[0])*(y[2]-y[0])-(x[2]-x[0])*(Y-y[0]))/dd; v = ((x[1]-x[0])*(Y-y[0])-(X-x[0])*(y[1]-y[0]))/dd; ok = (u > -.02) & (v > -.02) & (u+v < 1.02)
        if not ok.any(): continue
        n = NV[t] @ m; P = V[t] @ m; e1, e2 = P[1]-P[0], P[2]-P[0]; a, c = x[1]-x[0], x[2]-x[0]; g, h = y[1]-y[0], y[2]-y[0]
        Nv[Y[ok], X[ok]] = n[0]+(n[1]-n[0])*u[ok][:, None]+(n[2]-n[0])*v[ok][:, None]; Ta[Y[ok], X[ok]] = (e1*h-e2*g)/dd; Tb[Y[ok], X[ok]] = (e2*a-e1*c)/dd; hit[Y[ok], X[ok]] = True
        if d['pieces'][I[f]]['kind'] == 'organic': k = (u > .03) & (v > .03) & (u+v < .97); laid[Y[k], X[k]] = np.minimum(laid[Y[k], X[k]], 200)+1
    if (laid > 1).any(): k = cv2.dilate((laid > 1).astype(np.uint8), np.ones((7, 7))) > 0; ao = np.where(k, blur(ao, W/50), ao)  # paint the original uses in several places cannot carry one place's shadows
    j = ndi.distance_transform_edt(~hit, return_distances=False, return_indices=True); Nv = unit(Nv[j[0], j[1]]); Ta, Tb, ao = Ta[j[0], j[1]], Tb[j[0], j[1]], ao[j[0], j[1]]
    Ta = unit(Ta-Nv*(Ta*Nv).sum(-1, keepdims=True)); Tb = unit(Tb-Nv*(Tb*Nv).sum(-1, keepdims=True))
    for i, p in enumerate(d['pieces']):
        rng = np.random.default_rng(d['seed']*100+i); R = p['R']; sh = p['h'].shape; wrap = p['kind'] == 'lathe'; U, Vv = np.meshgrid((np.arange(sh[1])+.5)/R+p['o'][0], (np.arange(sh[0])+.5)/R+p['o'][1]); art = blur(p['art'].astype(np.float32)/255, max(.8, .012*R)); L = art @ np.array([.299, .587, .114], np.float32); Ls = blur(L, .03*R); tone = Ls/max(np.median(Ls), .12)
        if p['kind'] == 'organic':
            N = None; hh = p['h']; hb = hh-blur(hh, .06*R); lap = blur(hh, .012*R)-blur(hh, .07*R); conv, cave = sm((lap-.0015)/.012), sm((-lap-.0015)/.012)
        else:
            N, Tu, Tv = surface(p)
            if p['kind'] == 'wall': k = max(1., .03*R); N = unit(np.dstack([cv2.GaussianBlur(N[..., q], (0, 0), sigmaX=k, sigmaY=.3) for q in range(3)])); conv, cave = sm(1-p['d']/.028), np.zeros(sh, np.float32)
            else: conv, cave = curve(p, N, Tu, Tv)
            if p['kind'] == 'plate':  # nothing from past the outline
                q = ndi.distance_transform_edt(p['d'] < 1.6/R, return_distances=False, return_indices=True); N, Tu, Tv, conv, cave = (a[q[0], q[1]] for a in (N, Tu, Tv, conv, cave))
        if p.get('wrapk') is not None: cave = np.maximum(cave, sm((.62-p['wrapk'])/.5)*(p['wrapk'] > 0))
        c = dict(U=U.astype(np.float32), V=Vv.astype(np.float32), R=R, conv=conv, cave=cave, art=art, tone=tone, h=p['h'], N=N); out = None; tot = 0
        for k in np.unique(p['m']):
            w = blur((p['m'] == k).astype(np.float32), .9); r = mats.paint(d['mats'][k], {**c, 'here': p['m'] == k, 'wrap': p.get('wrapk') is not None}, rng); w3 = w[..., None]; new = [r[0]*w3, r[1]*w, r[2]*w, r[3]*w, r[4]*w]; out = new if out is None else [a+b for a, b in zip(out, new)]; tot = tot+w
        base_i, ro, me, gl, mic = out; tot = np.maximum(tot, 1e-4); base_i = base_i/tot[..., None]; ro, me, gl, mic = ro/tot, me/tot, gl/tot, mic/tot
        gu, gv = np.gradient(mic if N is not None else mic+hb, axis=1)*R, np.gradient(mic if N is not None else mic+hb, axis=0)*R
        if N is not None: N2 = unit(N-Tu*gu[..., None]-Tv*gv[..., None]).astype(np.float32)
        for ch, pl in zip(p['charts'], p['place']):
            x, y, rot, Dp = pl; cw, chh = ch[2]*Dp, ch[3]*Dp; pad = 9; w, h = (chh, cw) if rot else (cw, chh); X0, X1, Y0, Y1 = max(0, int(x-pad)), min(W, int(x+w+pad)+1), max(0, int(y-pad)), min(H, int(y+h+pad)+1); X, Y = np.meshgrid(np.arange(X0, X1)+.5, np.arange(Y0, Y1)+.5); s, t = ((Y-y), (X-x)) if rot else ((X-x), (Y-y)); qu, qv = s/Dp+ch[0], t/Dp+ch[1]; mx, my = ((qu-p['o'][0])*R-.5).astype(np.float32), ((qv-p['o'][1])*R-.5).astype(np.float32)
            if wrap: my = np.clip(my, -8, sh[0]+7)
            kk = R/Dp; A = cv2.INTER_LINEAR
            def get(a):
                if kk > 1.3: a = blur(a, .45*kk)
                return cv2.remap(np.concatenate([a[-12:], a, a[:12]]), mx, my+12, A, borderMode=cv2.BORDER_REPLICATE) if wrap else cv2.remap(a, mx, my, A, borderMode=cv2.BORDER_REPLICATE)
            sl = np.s_[Y0:Y1, X0:X1]; base[sl] = get(base_i); orm[sl] = np.dstack([ao[sl], get(ro), get(me)]); glow[sl] = get(gl); got[sl] = True
            if N is not None: n = unit(get(N2)); nt = np.dstack([(n*Ta[sl]).sum(-1), (n*Tb[sl]).sum(-1), np.maximum((n*Nv[sl]).sum(-1), .05)])
            else: a, bb = get(gu.astype(np.float32)), get(gv.astype(np.float32)); gx, gy = (bb, a) if rot else (a, bb); nt = np.dstack([-gx, -gy, np.ones_like(gx)])
            nrm[sl] = unit(nt)
    base = base*(mix(.72, 1, np.clip(orm[..., 0]*1.25, 0, 1)))[..., None]; orm[..., 0] = np.clip(orm[..., 0]*1.08, 0, 1)
    os.makedirs(f'{ROOT}/out/maps', exist_ok=True); w = lambda n, a: cv2.imwrite(f'{ROOT}/out/maps/{id}_{n}.png', np.round(a.clip(0, 1)*255).astype(np.uint8), [cv2.IMWRITE_PNG_COMPRESSION, 2])
    w('base', np.dstack([base[..., ::-1], glow])); w('orm', orm[..., ::-1]); w('nrm', (nrm*.5+.5)[..., ::-1]); print(f'PAINTED {id} {W}x{H} {D:.0f} px/unit {time.time()-t0:.1f}s')
if __name__ == '__main__':
    for i in sys.argv[1:]: compose(i)
