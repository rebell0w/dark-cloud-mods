"""The modelling kit. A spec draws one weapon as separate pieces: plates (blades, guards, gun bodies), lathes and tubes (grips, shafts, pommels, forks), gems, rivets
and organic pieces. Coordinates are the rulers of out/explore: a = along the weapon, b = up in that picture, c = towards the viewer, in the game's own units.
Every piece is a fine surface P(u,v) on a pixel grid: Blender meshes it (bl_build.py) and compose.py paints it, so shape and normals always agree."""
import os, sys, math, pickle
import numpy as np, cv2
from scipy import ndimage as ndi
from scipy.spatial import cKDTree
from PIL import Image
sys.path.insert(0, os.path.dirname(__file__))
import origlib as O
from paths import HD
blur = lambda a, s: cv2.GaussianBlur(np.asarray(a, np.float32), (0, 0), max(s, .3)) if s > 0 else np.asarray(a, np.float32)
sm = lambda x: np.clip(x, 0, 1)**2*(3-2*np.clip(x, 0, 1))
def lum(c): return c @ np.array([.299, .587, .114], np.float32)
def art_path(w):
    if w == 'c01w42': return str(O.DATA / 'textures/gedit/s78/chara/c01w42_0.png')
    p = f'{HD}/{w}_0.png'; return p if os.path.exists(p) else str(O.DATA / f'textures/commenu/weapon/{w}_0.png')
def raster(ps, tex, R, lo, W, H, flip, bil=True):
    """Straight view of the original along c: colour, depth (c), piece."""
    im = np.zeros((H, W, 3), np.float32); zb = np.full((H, W), -1e9, np.float32); pid = np.full((H, W), -1, np.int16); h, w = tex.shape[:2]
    for k, p in enumerate(ps):
        A = p['abc']; A = np.column_stack([(A[:, 0]-lo[0])*R, (A[:, 1]-lo[1])*R, A[:, 2]*flip])
        for f, uv in zip(p['F'], p['UV']):
            a, b, c = A[f]; d = (b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0])
            if abs(d) < 1e-6: continue
            x0, x1 = int(max(0, np.floor(min(a[0], b[0], c[0])))), int(min(W-1, max(a[0], b[0], c[0])+1)); y0, y1 = int(max(0, np.floor(min(a[1], b[1], c[1])))), int(min(H-1, max(a[1], b[1], c[1])+1))
            if x1 < x0 or y1 < y0: continue
            X, Y = np.meshgrid(np.arange(x0, x1+1), np.arange(y0, y1+1)); u = ((X-a[0])*(c[1]-a[1])-(Y-a[1])*(c[0]-a[0]))/d; v = ((b[0]-a[0])*(Y-a[1])-(b[1]-a[1])*(X-a[0]))/d
            z = a[2]+(b[2]-a[2])*u+(c[2]-a[2])*v; ok = (u >= -1e-4) & (v >= -1e-4) & (u+v <= 1.0001) & (z > zb[Y, X])
            if not ok.any(): continue
            t = uv[0]+(uv[1]-uv[0])*u[..., None]+(uv[2]-uv[0])*v[..., None]
            im[Y[ok], X[ok]] = cv2.remap(tex, (t[..., 0]*w-.5).astype(np.float32), (t[..., 1]*h-.5).astype(np.float32), cv2.INTER_CUBIC if bil else cv2.INTER_NEAREST, borderMode=cv2.BORDER_REPLICATE)[ok]
            zb[Y[ok], X[ok]] = z[ok]; pid[Y[ok], X[ok]] = k
    return im, zb, pid
def spline(P, hard, step, closed=True):
    """Smooth curve through P that keeps the hard corners; evenly spaced points. P: (n,k)."""
    P = np.asarray(P, float); n = len(P); hard = list(hard)
    if closed:
        hs = [i for i in range(n) if hard[i]]
        if not hs:
            runs = [list(range(n))+[0]]; loop = True
        else: runs = [[(hs[j]+k) % n for k in range(((hs[(j+1) % len(hs)]-hs[j]-1) % n)+2)] for j in range(len(hs))]; loop = False
    else:
        hs = sorted({0, n-1} | {i for i in range(n) if hard[i]}); runs = [list(range(hs[j], hs[j+1]+1)) for j in range(len(hs)-1)]; loop = False
    out, tag = [], []
    for r in runs:
        Q = P[r]; m = len(Q)
        if loop: E = np.vstack([Q[-2], Q, Q[1]])
        else: E = np.vstack([2*Q[0]-Q[1], Q, 2*Q[-1]-Q[-2]]) if m > 2 else np.vstack([2*Q[0]-Q[1], Q, 2*Q[-1]-Q[-2]])
        C = []
        for i in range(1, m):
            p0, p1, p2, p3 = E[i-1:i+3]; t1 = max(np.linalg.norm(p1-p0), 1e-6)**.5; t2 = t1+max(np.linalg.norm(p2-p1), 1e-6)**.5; t3 = t2+max(np.linalg.norm(p3-p2), 1e-6)**.5
            t = np.linspace(t1, t2, 25)[:-1, None]
            A1 = (t1-t)/t1*p0+t/t1*p1; A2 = (t2-t)/(t2-t1)*p1+(t-t1)/(t2-t1)*p2; A3 = (t3-t)/(t3-t2)*p2+(t-t2)/(t3-t2)*p3
            B1 = (t2-t)/t2*A1+t/t2*A2; B2 = (t3-t)/(t3-t1)*A2+(t-t1)/(t3-t1)*A3; C.append((t2-t)/(t2-t1)*B1+(t-t1)/(t2-t1)*B2)
        C = np.vstack(C+[Q[-1:]]); s = np.r_[0, np.cumsum(np.linalg.norm(np.diff(C, axis=0), axis=1))]; k = max(1, int(round(s[-1]/step)))
        S = np.linspace(0, s[-1], k+1); D = np.column_stack([np.interp(S, s, C[:, j]) for j in range(C.shape[1])]); out.append(D[:-1]); tag += [True]+[False]*(k-1)
    D = np.vstack(out)
    if not closed: D = np.vstack([D, P[-1:]]); tag.append(True)
    if loop: tag = [False]*len(tag)
    return D, np.array(tag)
def polysd(pts, A, B):
    """Distance from grid points to the segments pts (m,2,2); index of the nearest."""
    S = np.asarray(pts, np.float64); a, d = S[:, 0], S[:, 1]-S[:, 0]; L = np.linalg.norm(d, axis=1); n = np.maximum(2, np.ceil(L/.006).astype(int)+1); own = np.repeat(np.arange(len(S)), n); t = np.concatenate([np.linspace(0, 1, k) for k in n])
    Q = np.column_stack([A.ravel(), B.ravel()]).astype(np.float64); _, j = cKDTree(a[own]+d[own]*t[:, None]).query(Q, k=2, workers=4); best, idx = None, None
    for c in range(2):  # (the two nearest samples, each measured to its whole segment)
        i = own[j[:, c]]; u = np.clip(((Q-a[i])*d[i]).sum(1)/np.maximum((d[i]**2).sum(1), 1e-12), 0, 1); e = np.linalg.norm(Q-a[i]-d[i]*u[:, None], axis=1)
        if best is None: best, idx = e, i+u*.9999
        else: k = e < best; best, idx = np.where(k, e, best), np.where(k, i+u*.9999, idx)
    return best.reshape(A.shape).astype(np.float32), idx.reshape(A.shape)
def inside(loops, A, B, R, lo):
    """Even-odd fill of loops on the grid."""
    sh = 4; im = np.zeros(A.shape, np.uint8); cv2.fillPoly(im, [np.round((l-lo)*R*2**sh).astype(np.int32) for l in loops], 1, cv2.LINE_8, sh); return im > 0

class Piece:
    """One surface grid. u across the image (columns), v down (rows). P = positions in abc, filled by finish()."""
    def __init__(s, w, name, mat): s.w, s.name, s.inst, s.dens, s.mesh, s.h, s.sharp = w, name, [np.eye(4)], 1., 0, None, 40; s.fine = None; s.mat0 = mat; s.ops = []; s.levels = []; s.art_w = 0
    def paint(s, mask, mat): s.m = np.where(mask > .5, s.w.mi(mat), s.m); return s
    def lower(s, mask, depth, bev=.02, mat=None, cut=True):
        """Press (or raise, depth < 0) a masked area with a bevelled wall of width bev, and give it its own material."""
        f = s.sdf(mask); s.h = s.h-depth*sm(f/max(bev, 1e-4)+.5)
        if mat is not None: s.paint(f > 0, mat)
        if cut: s.levels.append((f, -bev/2)); s.levels.append((f, bev/2))
        return s
    def line(s, path, width, depth, closed=False, smooth=True, mat=None, flat=0., taper=0):
        """Engrave (depth > 0) or raise (< 0) a line along path [(u,v)..] in the piece's own units."""
        P = np.array(path, float); P = spline(P, [not smooth]*len(P), .03, closed)[0] if len(P) > 2 or not smooth else P; Q = np.vstack([P, P[:1]]) if closed else P
        seg = np.stack([Q[:-1], Q[1:]], 1); d, i = polysd(seg, s.U, s.V); wd = width
        if taper: t = i/len(seg); wd = width*np.clip(np.minimum(t, 1-t)/taper, .02, 1)**.6
        x = np.clip(d/(wd/2), 0, 1); k = np.where(x <= flat, 1, .5+.5*np.cos(np.pi*(x-flat)/(1-flat+1e-9))); s.h = s.h-depth*k
        if mat is not None: s.paint(x < .8, mat)
        return s
    def dots(s, at, r, height, mat=None):
        for u, v in at:
            d = np.hypot(s.U-u, s.V-v)/r; s.h = s.h+height*np.sqrt(np.clip(1-d*d, 0, 1)); 
            if mat is not None: s.paint(d < 1, mat)
        return s
    def sdf(s, mask):
        m = np.asarray(mask) > .5; f = np.where(m, ndi.distance_transform_edt(m)-.5, .5-ndi.distance_transform_edt(~m)); return blur(f, 1.2)/s.R
    def near(s, rgb, tol=60, soft=2., clean=.0):
        """Where the original's paint is like rgb (0-255)."""
        A = cv2.GaussianBlur(s.art, (0, 0), soft) if soft else s.art; k = cv2.cvtColor((A/255).astype(np.float32), cv2.COLOR_RGB2LAB); t = cv2.cvtColor(np.float32([[np.array(rgb)/255]]), cv2.COLOR_RGB2LAB)[0, 0]
        m = np.linalg.norm(k-t, axis=-1) < tol*.6; return s.tidy(m, clean) if clean else m
    def tidy(s, m, size):
        """Drop specks and fill pin holes smaller than size (units)."""
        n = max(4, (size*s.R)**2); m = np.asarray(m, bool)
        for inv in (False, True):
            l, c = ndi.label(m ^ inv)
            if c: a = ndi.sum_labels(np.ones_like(l), l, np.arange(c+1)); m = np.where((a < n)[l] & (l > 0), inv, m)
        return blur(m, 2) > .5
    def dark(s, t, soft=1.5): return blur(lum(s.art), soft) < t
    def bright(s, t, soft=1.5): return blur(lum(s.art), soft) > t
    def at(s, *pts): s.inst = [np.array([[1, 0, 0, p[0]], [0, 1, 0, p[1]], [0, 0, 1, p[2] if len(p) > 2 else 0], [0, 0, 0, 1.]]) @ M for p in pts for M in s.inst]; return s
    def mirror(s, ax, c=0.):
        M = np.eye(4); k = 'abc'.index(ax); M[k, k] = -1; M[k, 3] = 2*c; s.inst = s.inst+[M @ i for i in s.inst]; return s
    def place(s, M): s.inst = [M @ i for i in s.inst]; return s
    def _grid(s, U0, U1, V0, V1, R):
        s.R = R; W, H = max(8, int(np.ceil((U1-U0)*R))), max(8, int(np.ceil((V1-V0)*R))); s.U, s.V = np.meshgrid((np.arange(W)+.5)/R+U0, (np.arange(H)+.5)/R+V0); s.U = s.U.astype(np.float32); s.V = s.V.astype(np.float32); s.o = np.array([U0, V0]); s.size = (W/R, H/R)
        s.h = np.zeros_like(s.U); s.m = np.full(s.U.shape, s.w.mi(s.mat0), np.int16)

class Plate(Piece):
    kind = 'plate'
    def __init__(s, w, name, loops, T, mat, c0=0., R=None, frame=None, step=None, wall=None, art=True, one=False):
        super().__init__(w, name, mat); R = R or w.R; s.step = step or w.step; s.c0 = c0; s.frame = frame; s.one = one; s.wallmat = wall
        s.hb = None; s.wallf = None; s.loops = [l if isinstance(l, tuple) else (l, np.zeros(len(l), bool)) for l in loops]; A = np.vstack([l for l, _ in s.loops]); lo, hi = A.min(0)-.06, A.max(0)+.06; s._grid(lo[0], hi[0], lo[1], hi[1], R)
        s.A, s.B = s.U, s.V; s.ins = inside([l for l, _ in s.loops], s.U, s.V, R, lo-.5/R+1/R*.5); s.segs = np.vstack([np.stack([l, np.roll(l, -1, 0)], 1) for l, _ in s.loops]); s.d, s.ni = polysd(s.segs, s.U, s.V)
        s.sd = np.where(s.ins, s.d, -s.d); s.T = T if callable(T) else None; s.h = np.full_like(s.U, T) if np.isscalar(T) else (T(s.U, s.V).astype(np.float32) if callable(T) else np.interp(s.U, [t[0] for t in T], [t[1] for t in T]).astype(np.float32))
        s.art = w.art_ab(s.U, s.V) if art and frame is None else np.full(s.U.shape+(3,), 128, np.float32)
    def edges(s, where):
        """Distance to the part of the outline where(a, b, na, nb) holds (n = outward normal)."""
        M = s.segs.mean(1); t = s.segs[:, 1]-s.segs[:, 0]; n = np.column_stack([t[:, 1], -t[:, 0]]); n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9); q = M+n*.015
        k = np.clip(((q-s.o)*s.R).astype(int), 0, [s.U.shape[1]-1, s.U.shape[0]-1]); n[s.ins[k[:, 1], k[:, 0]]] *= -1
        ok = np.broadcast_to(where(M[:, 0], M[:, 1], n[:, 0], n[:, 1]), len(M)); return polysd(s.segs[ok], s.U, s.V)[0] if ok.any() else np.full_like(s.U, 9.)
    def bevel(s, w, e=.012, where=None, shape=1., soft=.0):
        """Grind the edge: thickness falls to e over the width w (number or image). shape > 1 hollow ground, < 1 full."""
        d = s.d if where is None else s.edges(where); x = np.clip(d/np.maximum(w, 1e-4), 0, 1); k = x**shape
        if soft: k = k-soft*.25*np.clip(1-np.abs(x-1)/soft, 0, 1)**2
        s.h = np.minimum(s.h, e+(np.maximum(s.h, e)-e)*k) if np.isscalar(e) else e+(s.h-e)*k
        if np.isscalar(w): s.levels.append((np.where(s.ins, d, -d), w))
        return s
    def round(s, r, where=None):
        d = s.d if where is None else s.edges(where); x = np.clip(d/r, 0, 1); s.h = s.h-r*(1-np.sqrt(np.clip(1-(1-x)**2, 0, 1))); s.levels += [(np.where(s.ins, d, -d), r*.12), (np.where(s.ins, d, -d), r*.45), (np.where(s.ins, d, -d), r)]; return s
    def chamfer(s, r, where=None, k=1.): d = s.d if where is None else s.edges(where); s.h = s.h-k*r*np.clip(1-d/r, 0, 1); s.levels.append((np.where(s.ins, d, -d), r)); return s
    def rim(s, width, height, bev=.03, mat=None, where=None):
        """A raised border of this width; mat goes on the sunk middle."""
        d = s.d if where is None else s.edges(where); f = d-width; s.h = s.h-height*sm(f/bev+.5); s.levels += [(np.where(s.ins, d, -1), width-bev/2), (np.where(s.ins, d, -1), width+bev/2)]
        if mat is not None: s.paint(f > 0, mat)
        return s
    def pillow(s, width, height): x = np.clip(s.d/width, 0, 1); s.h = s.h+height*np.sqrt(np.clip(1-(1-x)**2, 0, 1)); s.levels += [(s.sd, width*.3), (s.sd, width)]; return s

class Lathe(Piece):
    kind = 'lathe'
    def __init__(s, w, name, prof, mat, flat=1., ctr=(0, 0), axis='a', org=(0, 0, 0), n=0, pw=2., twist=0., path=None, seg=24, fine=None, R=None, step=None, hard=None, smooth=False, scale=(1, 1), art=True, phase=0.):
        """prof [(position, radius[, radius c])]; smooth -> curve through the points except hard ones. path [(a,b,c)..] bends it (position = length along the path, 0..1 if rel)."""
        super().__init__(w, name, mat); s.step = step or w.step; s.seg = seg; s.fine = fine; R = R or w.R
        p = np.array([(q[0], q[1], q[2] if len(q) > 2 else q[1]*flat) for q in prof], float); h = [True]*len(p) if not smooth else [i in (hard or []) for i in range(len(p))]
        C, tag = spline(p, h, .25/R*4, closed=False); t = np.r_[0, np.cumsum(np.linalg.norm(np.diff(C[:, :2], axis=0), axis=1))]; s.tl = t[-1]; s.corn = t[tag]
        rm = np.trapezoid((C[:, 1]+C[:, 2])/2, t)/max(t[-1], 1e-6); rm = max(rm, .25*C[:, 1:].max()); circ = 2*np.pi*rm; s.circ = circ; s._grid(0, t[-1], 0, circ, R); s.TH = s.V/s.V.max()*2*np.pi; s.TH = (s.V-s.V[0, 0])/(s.V.shape[0])*s.R*2*np.pi
        s.X = np.interp(s.U, t, C[:, 0]).astype(np.float32); s.rb = np.interp(s.U, t, C[:, 1]).astype(np.float32)*scale[0]; s.rc = np.interp(s.U, t, C[:, 2]).astype(np.float32)*scale[1]
        th = s.TH+twist*(s.X-s.X.min())+phase; s.ang = th; k = np.ones_like(s.U)
        if n: q = (th+np.pi/n) % (2*np.pi/n)-np.pi/n; k = np.cos(np.pi/n)/np.cos(q)
        elif pw != 2.: k = (np.abs(np.cos(th))**pw+np.abs(np.sin(th))**pw)**(-1/pw)
        s.k = k; s.axis, s.org, s.ctr = axis, np.array(org, float), ctr; s.path = None
        if path is not None:
            D = spline(np.array(path, float), [False]*len(path), .02, False)[0] if len(path) > 2 else np.array(path, float); l = np.r_[0, np.cumsum(np.linalg.norm(np.diff(D, axis=0), axis=1))]; s.path = (D, l)
        s.art = None; s.use_art = art; s.P0 = s.pos(); s.art = w.art_near(s.P0) if art == 'near' else w.art_abc(s.P0) if art else np.full(s.U.shape+(3,), 128, np.float32)
    def frames(s, x):
        D, l = s.path; T = np.gradient(D, l, axis=0); T /= np.linalg.norm(T, axis=1, keepdims=True); up = np.array([0, 0, 1.]) if abs(T[0, 2]) < .9 else np.array([0, 1., 0]); N = [np.cross(up, T[0])]; N[0] /= np.linalg.norm(N[0])
        for i in range(1, len(T)): v = N[-1]-T[i]*(N[-1] @ T[i]); N.append(v/np.linalg.norm(v))
        N = np.array(N); B = np.cross(T, N); g = lambda A: np.stack([np.interp(x, l, A[:, j]) for j in range(3)], -1); return g(D), g(N), g(B)
    def pos(s):
        e = 0 if s.h is None else s.h; rb, rc = s.rb*s.k, s.rc*s.k; r = np.sqrt(np.maximum(rb*rc, 1e-8)); b, c = np.cos(s.ang)*rb*(1+e/r), np.sin(s.ang)*rc*(1+e/r)
        ends = np.minimum(s.U-s.U.min(), s.U.max()-s.U)  # (keeps caps shut)
        if s.path is not None: D, N, B = s.frames(s.X); return D+N*b[..., None]+B*c[..., None]
        if s.axis == 'a': P = np.stack([s.X, b+s.ctr[0], c+s.ctr[1]], -1)
        elif s.axis == 'b': P = np.stack([b+s.ctr[0], s.X, c+s.ctr[1]], -1)
        else: P = np.stack([b+s.ctr[0], c+s.ctr[1], s.X], -1)
        return P+s.org
    def wrap(s, pitch, depth, span=None, kind='spiral', gap=.12, starts=1, tilt=1., mat=None, over=.35, under=None):
        """Cord or leather strip wound round the piece. spiral: one strip with overlapping edge; cross: criss-cross; ring: separate turns."""
        x = s.X; lo, hi = span or (x.min(), x.max()); on = sm((x-lo)/(.25*pitch))*sm((hi-x)/(.25*pitch))
        def strip(dirn):
            f = ((x-lo)/pitch+dirn*starts*s.TH/(2*np.pi)*(0 if kind == 'ring' else 1)) % 1.; q = np.abs(f-.5)*2; body = np.sqrt(np.clip(1-(q/(1-gap))**(8 if kind == 'cross' else 3), 0, 1)); return body*(1-over+over*2*f*.5) if over else body, f
        a, f = strip(1); k = a; weave = kind == 'cross' and gap < .3
        if kind == 'cross':
            b, f2 = strip(-1); chk = (np.floor((x-lo)/pitch+s.TH/(2*np.pi)*starts)+np.floor((x-lo)/pitch-s.TH/(2*np.pi)*starts)) % 2; k = np.where(chk > 0, a, b) if weave else np.where(chk > 0, np.maximum(a, b*.72), np.maximum(a*.72, b)); f = np.where(chk > 0, f, f2) if weave else np.where(k == a, f, f2)
        s.h = s.h+depth*(k*on); s.fib = f; s.wrapk = k*on
        if mat is not None: s.paint(on > .5, mat)
        if under is not None: s.paint((on > .5) & (k < .45), under)
        return s
    def ring(s, x, width, height, mat=None, shape='round'):
        q = np.abs(s.X-x)/(width/2); k = np.sqrt(np.clip(1-q*q, 0, 1)) if shape == 'round' else sm((1-q)*3); s.h = s.h+height*k
        if mat is not None: s.paint(q < 1, mat)
        return s
    def flutes(s, n, depth, span=None, pow=1., twist=0.): on = 1. if span is None else sm((s.X-span[0])/.05)*sm((span[1]-s.X)/.05); s.h = s.h-depth*on*np.abs(np.cos(n/2*(s.TH+twist*s.X)))**pow; return s

class Organic(Piece):
    """Faces of the original, rounded by subdivision; its paint becomes relief and materials. Surface grid = the original texture."""
    kind = 'organic'
    def __init__(s, w, name, faces, mat, sub=2, crease=38, relief=0., size=1024, soft=3., inflate=0., crop=True):
        super().__init__(w, name, mat); s.sub, s.crease, s.inflate = sub, crease, inflate; V, F, UV, key, M = [], [], [], {}, 0
        for k, p in enumerate(w.ps):
            c = p['abc'][p['F']].mean(1); keep = [i for i in range(len(p['F'])) if faces(k, *c[i])] if callable(faces) else (range(len(p['F'])) if k in faces else [])
            for i in keep: F.append([key.setdefault(tuple(np.round(p['abc'][j], 3)), len(key)) for j in p['F'][i]]); UV.append(p['UV'][i]); M = p['mesh']
        s.mesh = M; s.V0 = np.array(list(key), float); s.F0 = np.array(F); s.UV0 = np.array(UV); good = [i for i, f in enumerate(s.F0) if len(set(f)) == 3]; s.F0, s.UV0 = s.F0[good], s.UV0[good]
        u0, u1 = s.UV0.min((0, 1)), s.UV0.max((0, 1)); pad = .004; u0, u1 = np.maximum(u0-pad, 0), np.minimum(u1+pad, 1); P = s.V0[s.F0]; a3 = np.linalg.norm(np.cross(P[:, 1]-P[:, 0], P[:, 2]-P[:, 0]), axis=1).sum(); Q = s.UV0; a2 = np.abs((Q[:, 1, 0]-Q[:, 0, 0])*(Q[:, 2, 1]-Q[:, 0, 1])-(Q[:, 1, 1]-Q[:, 0, 1])*(Q[:, 2, 0]-Q[:, 0, 0])).sum()
        s.k = math.sqrt(a3/max(a2, 1e-9)); R = min(w.R, size/(max(u1-u0)*s.k)); s._grid(u0[0]*s.k, u1[0]*s.k, u0[1]*s.k, u1[1]*s.k, R); h, wd = w.tex.shape[:2]
        s.art = cv2.remap(w.tex, (s.U/s.k*wd-.5).astype(np.float32), (s.V/s.k*h-.5).astype(np.float32), cv2.INTER_CUBIC, borderMode=cv2.BORDER_REPLICATE).clip(0, 255)
        if relief: L = blur(lum(s.art), soft); s.h = s.h+relief*(L-blur(L, .18*R))/90

class Kit:
    def __init__(s, id, axes=None, R=None, step=None, budget=9000, drop=(), scale=1.):
        """scale: small things (rings) are drawn this many times larger and shrunk again when built."""
        s.id = id; s.ps = [p for k, p in enumerate(O.parts(id)) if k not in drop]; s.tree = None
        for p in s.ps: p['V'] = p['V']*scale
        A = np.vstack([p['V'] for p in s.ps]); lo, hi = A.min(0), A.max(0); e = hi-lo
        if axes is None: L = int(np.argmax(e)); T = int(np.argmin(e)); axes = (L, 3-L-T, T)
        s.axes = axes; Q = np.zeros((4, 4)); Q[axes[0], 0] = Q[axes[1], 1] = Q[axes[2], 2] = 1/scale; Q[3, 3] = 1; s.Q = Q  # abc -> xyz
        for p in s.ps: p['abc'] = p['V'][:, list(axes)]
        A = A[:, list(axes)]; s.lo, s.hi = A.min(0), A.max(0); s.ext = s.hi-s.lo; s.R = R or min(260, 2000/s.ext[0]); s.step = step or max(.04, s.ext[0]/110); s.budget = budget
        s.tex = np.asarray(Image.open(art_path(id)).convert('RGB')).astype(np.float32); s.pieces, s.mats = [], []; s.vR = min(220, 1800/s.ext[0]); s.vlo = s.lo[:2]-.1; W, H = int((s.ext[0]+.2)*s.vR)+1, int((s.ext[1]+.2)*s.vR)+1
        s.front = raster(s.ps, s.tex, s.vR, s.vlo, W, H, 1); s.back = raster(s.ps, s.tex, s.vR, s.vlo, W, H, -1)
        for v in (s.front, s.back):  # paint runs out past the outline, so edges never pick up nothing
            i = ndi.distance_transform_edt(v[2] < 0, return_distances=False, return_indices=True); v[0][:] = v[0][i[0], i[1]].clip(0, 255)
        s.va, s.vb = np.meshgrid(np.arange(W)/s.vR+s.vlo[0], np.arange(H)/s.vR+s.vlo[1])
    def mi(s, mat):
        if mat not in s.mats: s.mats.append(mat)
        return s.mats.index(mat)
    def art_ab(s, a, b, back=False): v = s.back if back else s.front; return cv2.remap(v[0], ((a-s.vlo[0])*s.vR).astype(np.float32), ((b-s.vlo[1])*s.vR).astype(np.float32), cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
    def art_abc(s, P): f, b = s.art_ab(P[..., 0], P[..., 1]), s.art_ab(P[..., 0], P[..., 1], True); return np.where((P[..., 2] >= P[..., 2].mean())[..., None], f, b)
    def art_near(s, P):
        """The original's paint at the surface point nearest to each P: for sides the front and back pictures miss."""
        if s.tree is None:
            T = np.vstack([p['abc'][p['F']] for p in s.ps]); U = np.vstack([p['UV'] for p in s.ps]); ar = np.linalg.norm(np.cross(T[:, 1]-T[:, 0], T[:, 2]-T[:, 0]), axis=1); g = np.random.default_rng(1); i = g.choice(len(T), 400000, p=ar/ar.sum()); u, v = g.random((2, len(i))); f = u+v > 1; u[f], v[f] = 1-u[f], 1-v[f]; k = np.column_stack([1-u-v, u, v])[..., None]
            q = (U[i]*k).sum(1)*s.tex.shape[1::-1]-.5; s.tree = cKDTree((T[i]*k).sum(1)), cv2.remap(s.tex, q[:, 0].astype(np.float32).reshape(-1, 200), q[:, 1].astype(np.float32).reshape(-1, 200), cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE).reshape(-1, 3)
        z = P[::3, ::3]; j = s.tree[0].query(z.reshape(-1, 3), workers=4)[1]; return cv2.resize(s.tree[1][j].reshape(*z.shape[:2], 3), P.shape[1::-1], interpolation=cv2.INTER_LINEAR)
    def colour(s, a, b, r=.08, back=False, pick='median'):
        A, B = np.meshgrid(np.linspace(a-r, a+r, 15), np.linspace(b-r, b+r, 15)); return tuple(int(x) for x in np.median(s.art_ab(A, B, back).reshape(-1, 3), 0))
    def mask(s, a=None, b=None, piece=None, poly=None, cut=None):
        m = s.front[2] >= 0
        if piece is not None: m = np.isin(s.front[2], piece)
        if a: m = m & (s.va >= (a[0] if a[0] is not None else -99)) & (s.va <= (a[1] if a[1] is not None else 99))
        if b: m = m & (s.vb >= (b[0] if b[0] is not None else -99)) & (s.vb <= (b[1] if b[1] is not None else 99))
        if poly is not None: k = np.zeros(m.shape, np.uint8); cv2.fillPoly(k, [np.round((np.array(poly)-s.vlo)*s.vR).astype(np.int32)], 1); m = m & (k > 0)
        if cut is not None: m = m & ~cut
        return m
    def card(s, k, name, T, mat, corner=60, eps=.02, minsize=.02, **kw):
        """Piece k of the original is a picture cut out by alpha: the same outline as a solid plate, carrying its paint."""
        p = O.parts(s.id)[k]; p['abc'] = p['V'][:, list(s.axes)]; keep = s.vlo; s.vlo = np.minimum(keep, p['abc'].min(0)[:2]-.1); W, H = (int(x) for x in (np.maximum(s.hi[:2], p['abc'].max(0)[:2])+.1-s.vlo)*s.vR+1); a = np.asarray(Image.open(str(O.DATA / f'textures/commenu/weapon/{s.id}_0.png')).convert('RGBA'))[..., 3]; a = np.repeat(a[..., None], 3, 2).astype(np.float32)
        im, zb, pid = raster([p], s.tex, s.vR, s.vlo, W, H, 1); m = raster([p], blur(a, .8), s.vR, s.vlo, W, H, 1)[0][..., 0] > 128; i = ndi.distance_transform_edt(~cv2.erode(m.astype(np.uint8), np.ones((5, 5))).astype(bool), return_distances=False, return_indices=True); im = im[i[0], i[1]].clip(0, 255)
        q = s.plate(name, s.trace(m, corner=corner, eps=eps, minsize=minsize), T, mat, c0=float(p['abc'][:, 2].mean()), **kw); q.art = cv2.remap(im, ((q.A-s.vlo[0])*s.vR).astype(np.float32), ((q.B-s.vlo[1])*s.vR).astype(np.float32), cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE); s.vlo = keep; return q
    def trace(s, mask, corner=38, eps=.014, hard=(), soft=(), holes=True, minsize=.02, step=None):
        """Outline of a mask of the original as smooth curves with its real corners kept."""
        m = cv2.morphologyEx(mask.astype(np.uint8), cv2.MORPH_CLOSE, np.ones((3, 3), np.uint8)); cs, hr = cv2.findContours(m, cv2.RETR_CCOMP, cv2.CHAIN_APPROX_NONE); out = []
        for c, h in zip(cs, hr[0] if hr is not None else []):
            if cv2.contourArea(c) < minsize*s.vR**2 or (h[3] >= 0 and not holes): continue
            q = cv2.approxPolyDP(c, eps*s.vR, True)[:, 0].astype(float)/s.vR+s.vlo
            if len(q) < 3: continue
            e1, e2 = q-np.roll(q, 1, 0), np.roll(q, -1, 0)-q; t = np.degrees(np.abs((np.arctan2(e2[:, 1], e2[:, 0])-np.arctan2(e1[:, 1], e1[:, 0])+np.pi) % (2*np.pi)-np.pi)); k = t > corner
            for l, v in ((hard, True), (soft, False)):
                for p in l: i = np.argmin(((q-np.array(p))**2).sum(1)); k[i] = v if ((q[i]-np.array(p))**2).sum() < .05*s.ext[0]**2 else k[i]
            out.append(spline(q, k, step or s.step))
        return out
    def poly(s, pts, corner=38, smooth=True, step=None, hard=(), mirror=False):
        """A drawn outline [(a,b)..]; mirror doubles the upper half across b = 0."""
        q = np.array(pts, float)
        if mirror: r = q[::-1]*[1, -1]; q = np.vstack([q, r[np.abs(r[:, 1]) > 1e-6]])
        e1, e2 = q-np.roll(q, 1, 0), np.roll(q, -1, 0)-q; t = np.degrees(np.abs((np.arctan2(e2[:, 1], e2[:, 0])-np.arctan2(e1[:, 1], e1[:, 0])+np.pi) % (2*np.pi)-np.pi)); k = t > corner if smooth else np.ones(len(q), bool)
        for i in hard: k[i] = True
        return [spline(q, k, step or s.step)]
    def circle(s, c, r, n=40, rb=None): t = np.linspace(0, 2*np.pi, n, endpoint=False); return [(np.column_stack([c[0]+r*np.cos(t), c[1]+(rb or r)*np.sin(t)]), np.zeros(n, bool))]
    def thick(s, a0, a1, n=12, pct=96, mask=None):
        """[(a, half thickness)] of the original along a span."""
        z = np.where((s.front[2] >= 0) & (s.back[2] >= 0) & (True if mask is None else mask), (s.front[1]+s.back[1])/2, np.nan); out = []
        for a in np.linspace(a0, a1, n):
            c = z[:, np.abs(s.va[0]-a) < .03*max(1, s.ext[0]/10)]; c = c[np.isfinite(c)]; out.append((a, float(np.percentile(c, pct)) if len(c) else np.nan))
        v = np.array(out); ok = np.isfinite(v[:, 1]); v[:, 1] = np.interp(v[:, 0], v[ok, 0], v[ok, 1]); return [tuple(x) for x in v]
    def depth(s, sig=.05):
        """Half thickness image function of the original (smoothed)."""
        z = np.where((s.front[2] >= 0), (s.front[1]+s.back[1])/2, 0); k = blur(s.front[2] >= 0, sig*s.vR); z = blur(z, sig*s.vR)/np.maximum(k, 1e-3); return lambda a, b: cv2.remap(z, ((a-s.vlo[0])*s.vR).astype(np.float32), ((b-s.vlo[1])*s.vR).astype(np.float32), cv2.INTER_LINEAR, borderMode=cv2.BORDER_REPLICATE)
    def add(s, p): s.pieces.append(p); return p
    def plate(s, name, loops, T, mat, **k): return s.add(Plate(s, name, loops, T, mat, **k))
    def lathe(s, name, prof, mat, **k): return s.add(Lathe(s, name, prof, mat, **k))
    def tube(s, name, path, r, mat, **k):
        D = spline(np.array(path, float), [False]*len(path), .02, False)[0] if len(path) > 2 else np.array(path, float); L = np.linalg.norm(np.diff(D, axis=0), axis=1).sum()
        r = r if hasattr(r[0], '__len__') else [(i/(len(r)-1), q) for i, q in enumerate(r)]; return s.lathe(name, [(q[0]*L, *q[1:]) for q in r], mat, path=path, smooth=k.pop('smooth', True), **k)
    def organic(s, name, faces, mat, **k): return s.add(Organic(s, name, faces, mat, **k))
    def gem(s, name, at, r, mat, h=None, cut='round', rb=None, both=True, **k):
        """A stone facing c, its middle at (a,b,c); domed or facet cut."""
        h = h or r*.6; art = k.pop('art', bool(dict(mat[1]).get('hue') and dict(mat[1]).get('paint')))  # (a stone asked to look painted needs the painting)
        if cut == 'round': pr = [(h*math.sin(t), r*math.cos(t)) for t in np.linspace(0, math.pi/2, 9)]; p = s.lathe(name, pr, mat, axis='c', smooth=True, art=art, scale=(1, (rb or r)/r), seg=28, org=at, **k)
        else: p = s.lathe(name, [(0, r), (h*.45, r*.93), (h*.9, r*.55), (h, r*.5), (h, 0)], mat, axis='c', n=k.pop('n', 8), art=art, scale=(1, (rb or r)/r), seg=24, org=at, **k)
        return p.mirror('c') if both else p
    def rivets(s, name, pts, r, mat, h=None, both=True, c=0.):
        h = h or r*.6; p = s.lathe(name, [(-.3*h, r*1.0), (0, r), (h*.5, r*.87), (h*.86, r*.5), (h, 0)], mat, axis='c', smooth=True, art=False, seg=10); p.at(*[(q[0], q[1], q[2] if len(q) > 2 else c) for q in pts]); return p.mirror('c') if both else p
    def save(s):
        from mesh2d import points, pack, coarser
        out = []
        for p in s.pieces:
            st = getattr(p, 'step', s.step); d = dict(name=p.name, kind=p.kind, inst=p.inst, dens=p.dens, mesh=p.mesh, R=p.R, o=p.o, size=p.size, m=p.m, sharp=p.sharp, art=p.art.astype(np.uint8), step=st, fine=getattr(p, 'fine', None), paint=p.art_w)
            if p.kind == 'plate':
                h = np.maximum(p.h, .002).astype(np.float32); d.update(P=np.dstack([p.U, p.V, h+p.c0]).astype(np.float32), h=h, d=p.sd.astype(np.float32), c0=p.c0, frame=p.frame, one=p.one, back=h if p.hb is None else np.maximum(p.hb, .002).astype(np.float32))
                d['lod'] = [points(p, k) for k in (1, 2.4, 6)]; lo, hi = np.vstack([l for l, _ in p.loops]).min(0), np.vstack([l for l, _ in p.loops]).max(0); d['charts'] = [(lo[0], lo[1], hi[0]-lo[0], hi[1]-lo[1])]
                # a side wall with its own picture where the edge is thick enough to be seen
                L = np.vstack([l for l, _ in p.loops]); i = np.clip(((L-p.o)*p.R).astype(int), 0, [p.U.shape[1]-1, p.U.shape[0]-1]); e = h[i[:, 1], i[:, 0]]; d['wall'] = None
                if np.percentile(e, 75) > .045 and not p.one:
                    H = float(e.max()); u, brk, at = 0., [], []
                    for l, _ in p.loops:
                        q = np.vstack([l, l[:1]]); t = np.r_[0, np.cumsum(np.linalg.norm(np.diff(q, axis=0), axis=1))]; k = max(1, int(np.ceil(t[-1]/(s.ext[0]*.55)))); cut = [int(np.argmin(np.abs(t-t[-1]*j/k))) for j in range(k+1)]
                        for j in range(k):
                            if t[cut[j+1]] > t[cut[j]]: brk.append((u+t[cut[j]], -H, t[cut[j+1]]-t[cut[j]], 2*H))
                        at.append((q, t+u)); u += t[-1]+.02
                    R = p.R; W, Hh = int(np.ceil(u*R)), max(6, int(np.ceil(2*H*R))); U, V = np.meshgrid((np.arange(W)+.5)/R, (np.arange(Hh)+.5)/R-H); P = np.zeros(U.shape+(3,), np.float32); P[..., 2] = V+p.c0
                    for q, t in at:
                        c = (U[0] >= t[0]-.011) & (U[0] <= t[-1]+.011); P[:, c, 0] = np.interp(U[0][c], t, q[:, 0]); P[:, c, 1] = np.interp(U[0][c], t, q[:, 1])
                    sign = [1 if 1 else 0]; art = s.art_ab(P[..., 0], P[..., 1]) if p.frame is None else np.full(U.shape+(3,), 128.); d['wall'] = len(out)+1
                    ej = np.interp(U[0], np.concatenate([t for _, t in at]), np.concatenate([np.r_[e[a:a+len(q)-1], e[a]] for a, q in zip(np.r_[0, np.cumsum([len(q)-1 for q, _ in at])[:-1]], [q for q, _ in at])]))
                    w = dict(name=p.name+'.wall', kind='wall', inst=p.inst, dens=p.dens*.8, mesh=p.mesh, R=R, o=np.array([0, -H]), size=(W/R, Hh/R), m=np.full(U.shape, s.mi(p.wallmat or p.mat0), np.int16), P=P, d=(ej-np.abs(V)).astype(np.float32), h=np.zeros(U.shape, np.float32), art=art.astype(np.uint8), charts=brk, tab=at, sharp=40, frame=p.frame, step=st, paint=0)
                    if p.wallf: p.wallf(w, U, V)
                    out.append(d); out.append(w); continue
            elif p.kind == 'lathe': d.update(h=p.h.astype(np.float32), P=p.pos().astype(np.float32), seg=p.seg, corn=p.corn, fib=getattr(p, 'fib', None), wrapk=getattr(p, 'wrapk', None), X=p.X, TH=p.TH, charts=[(0, 0, p.tl, p.circ)])
            else:
                q = p.UV0*p.k; d.update(h=p.h.astype(np.float32), V0=p.V0, F0=p.F0, UV0=q, sub=p.sub, crease=p.crease, inflate=p.inflate); box = [[*t.min(0), *t.max(0)] for t in q]
                while True:  # islands: boxes that touch are one
                    n = len(box); new = []
                    for b in box:
                        for c in new:
                            if b[0] <= c[2]+.01 and c[0] <= b[2]+.01 and b[1] <= c[3]+.01 and c[1] <= b[3]+.01: c[:] = [min(b[0], c[0]), min(b[1], c[1]), max(b[2], c[2]), max(b[3], c[3])]; break
                        else: new.append(list(b))
                    box = new
                    if len(box) == n: break
                d['charts'] = [(b[0], b[1], b[2]-b[0], b[3]-b[1]) for b in box]
            out.append(d)
        atlas = pack(out); os.makedirs(f'{O.W}/build/{s.id}', exist_ok=True)
        pickle.dump(dict(id=s.id, pieces=out, atlas=atlas, mats=s.mats, Q=s.Q, M=[m['M'] for m in O.load(s.id)], names=[m['name'] for m in O.load(s.id)], seed=sum(map(ord, s.id)), lo=s.lo, hi=s.hi), open(f'{O.W}/build/{s.id}/a.pkl', 'wb'), protocol=4); return s
