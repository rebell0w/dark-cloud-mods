"""Where a plate gets its points (outline, rows along its bevels and panel edges, a loose grid inside), and how the charts share the picture."""
import numpy as np, contourpy
from scipy.spatial import cKDTree
from scipy.interpolate import LinearNDInterpolator
def resample(L, step):
    s = np.r_[0, np.cumsum(np.linalg.norm(np.diff(L, axis=0), axis=1))]
    if s[-1] < step*1.2: return None
    S = np.linspace(0, s[-1], max(2, int(round(s[-1]/step))+1)); return np.column_stack([np.interp(S, s, L[:, 0]), np.interp(S, s, L[:, 1])])
def coarser(l, tag, step, k):
    """Fewer outline points: corners stay, and bends keep more than straights."""
    n = len(l); keep = [0] if not tag.any() else list(np.nonzero(tag)[0]); out = []
    tol = step*(.012 if k <= 1 else .06 if k < 4 else .25)
    for a, b in zip(keep, keep[1:]+[keep[0]+n]):
        idx = [i % n for i in range(a, b+1)]; stack, use = [(0, len(idx)-1)], {0, len(idx)-1}
        while stack:
            i, j = stack.pop()
            if j-i < 2: continue
            P = l[idx[i:j+1]]; d = P[-1]-P[0]; L = np.linalg.norm(d); e = np.abs((P[:, 0]-P[0, 0])*d[1]-(P[:, 1]-P[0, 1])*d[0])/L if L > 1e-9 else np.linalg.norm(P-P[0], axis=1); m = int(e.argmax())
            if e[m] > tol or (j-i)*step > (3 if k <= 1 else 14)*step*k: m = m if e[m] > tol else (j-i)//2; use.add(i+m); stack += [(i, i+m), (i+m, j)]
        out += [idx[i] for i in sorted(use)[:-1]]
    return np.array(out)
def points(p, k=1):
    st = p.step*k; pts, edges, n, ring = [], [], 0, []
    for l, t in p.loops: i = coarser(l, np.asarray(t), p.step, k); q = l[i]; m = len(q); pts.append(q); edges += [(n+i, n+(i+1) % m) for i in range(m)]; ring.append((n, m)); n += m
    tree = cKDTree(np.vstack(pts)); x, y = p.U[0], p.V[:, 0]; r = max(1, int(p.R*st*.25))
    for f, v in (p.levels if k < 4 else p.levels[:1]):
        g = np.where(p.sd > .2*st, f, np.nan)
        for L in contourpy.contour_generator(x[::1], y, np.ma.masked_invalid(g)).lines(v):
            Q = resample(np.asarray(L), st*1.5)
            if Q is None: continue
            ok = tree.query(Q)[0] > .35*st; idx = np.full(len(Q), -1); c = int(ok.sum())
            if not c: continue
            idx[ok] = np.arange(n, n+c); edges += [(a, b) for a, b in zip(idx[:-1], idx[1:]) if a >= 0 and b >= 0]; pts.append(Q[ok]); n += c; tree = cKDTree(np.vstack(pts))
    g = st*3; A, B = np.meshgrid(np.arange(x[0], x[-1], g), np.arange(y[0], y[-1], g*.87)); A[1::2] += g/2; Q = np.column_stack([A.ravel(), B.ravel()])
    i = np.clip(((Q-p.o)*p.R).astype(int), 0, [p.U.shape[1]-1, p.U.shape[0]-1]); Q = Q[(p.sd[i[:, 1], i[:, 0]] > .4*g)]
    if len(Q): Q = Q[tree.query(Q)[0] > .5*g]; pts.append(Q)
    for _ in range(3 if k < 4 else 1): q = missed(p, np.vstack(pts), st, 40 if k < 4 else 5); pts.append(q)
    return np.vstack(pts), edges, ring
def missed(p, Q, st, most):
    """Ridges and peaks that lie between the points so far (a beak narrower than its bevels): where the drawn surface stands furthest from the flat faces."""
    s = max(1, int(p.R*st*.2)); k = np.nonzero((p.d[::s, ::s] > .15*st) & p.ins[::s, ::s]); G = np.column_stack([p.U[::s, ::s][k], p.V[::s, ::s][k]]); none = np.zeros((0, 2))
    if len(G) < 4 or len(Q) < 4: return none
    i = np.clip(((Q-p.o)*p.R).astype(int), 0, [p.U.shape[1]-1, p.U.shape[0]-1]); e = np.abs(p.h[::s, ::s][k]-np.nan_to_num(LinearNDInterpolator(Q, p.h[i[:, 1], i[:, 0]])(G), nan=1e9)); e[e > 1e8] = 0
    e[cKDTree(Q).query(G)[0] < .3*st] = 0; tol = max(.015, .1*float(np.ptp(p.h[p.ins]))); out = []
    for j in np.argsort(-e):
        if e[j] < tol or len(out) >= most: break
        if not out or min((G[j, 0]-a)**2+(G[j, 1]-b)**2 for a, b in out) > (.8*st)**2: out.append(tuple(G[j]))
    return np.array(out) if out else none
def skyline(rects, W, H):
    sky = [(0, 0, W)]; out = [None]*len(rects)
    for i in sorted(range(len(rects)), key=lambda i: (-max(rects[i]), -min(rects[i]))):
        best = None
        for rot in (0, 1):
            w, h = rects[i][::-1] if rot else rects[i]
            for j in range(len(sky)):
                x = sky[j][0]
                if x+w > W: break
                y, k, left = 0, j, w
                while left > 0: y = max(y, sky[k][1]); left -= sky[k][2]; k += 1
                if y+h <= H:
                    waste = sum(max(0, y-sky[q][1])*min(sky[q][2], x+w-sky[q][0]) for q in range(j, k)); c = (y+h, waste, x)
                    if best is None or c < best[0]: best = (c, x, y, w, h, rot)
        if best is None: return None
        _, x, y, w, h, rot = best; out[i] = (x, y, rot); new = []
        for a, b, l in sky:
            if a+l <= x or a >= x+w: new.append((a, b, l)); continue
            if a < x: new.append((a, b, x-a))
            if a+l > x+w: new.append((x+w, b, a+l-x-w))
        new.append((x, y+h, w)); sky = sorted(new)
    return out
def pack(ps, px=2048, pad=10):
    """Masters hold px*px pixels, square or long. Gives every piece 'place' = [(x, y, rotated, pixels a unit)] a chart."""
    best = None; C = [(i, c) for i, p in enumerate(ps) for c in p['charts']]
    for W, H in ((px, px), (px*2, px//2)):
        lo, hi = 20., 900.
        for _ in range(13):
            D = (lo*hi)**.5; r = [(int(np.ceil(c[2]*D*ps[i]['dens']))+2*pad, int(np.ceil(c[3]*D*ps[i]['dens']))+2*pad) for i, c in C]; s = skyline(r, W, H)
            if s: lo = D; good = s
            else: hi = D
        if best is None or lo > best[0]*1.03: best = (lo, W, H, good)
    D, W, H, s = best
    for p in ps: p['place'] = []
    for (i, c), (x, y, rot) in zip(C, s): ps[i]['place'].append((x+pad, y+pad, rot, D*ps[i]['dens']))
    return W, H, D
