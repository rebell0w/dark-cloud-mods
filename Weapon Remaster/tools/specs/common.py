"""Shared parts for the specs: blades, measured grips, wraps. All in the rulers of out/explore."""
import math
import numpy as np
from kit import *
from mats import *
low = lambda a, b, na, nb: nb < 0
high = lambda a, b, na, nb: nb > 0
both = lambda a, b, na, nb: np.abs(nb) > .12
def registry():
    W = {}
    def weapon(id, **k):
        def f(fn): W[id] = (fn, k); return fn
        return f
    return W, weapon
def section(w, a0, a1, n, mask=None, pct=97):
    """Measured cross sections of the original: rows (a, middle b, half b, half c)."""
    m = (w.front[2] >= 0) if mask is None else mask; t = dict(w.thick(a0, a1, n, pct, mask)); out = []
    for a in np.linspace(a0, a1, n):
        c = np.abs(w.va[0]-a) < .012*max(1, w.ext[0]/8); v = w.vb[:, c][m[:, c]]
        if len(v): lo, hi = np.percentile(v, [1, 99]); out.append((a, (lo+hi)/2, (hi-lo)/2, min(t.items(), key=lambda q: abs(q[0]-a))[1]))
    return np.array(out)
def rod(w, name, a0, a1, mat, n=6, grow=1., mask=None, rc=None, bend=False, to=None, start=None, **k):
    """A grip, shaft or pommel as thick as the original's between a0 and a1. Positions are a (or, bent, the length along it)."""
    s = section(w, a0, a1, n, mask); s[:, 2:] *= grow
    to = a1 if to is None and not bend and s[-1, 0] < a1-.01 else to  # (hidden under another part, or just past the slices: it still reaches a1)
    start = a0 if start is None and not bend and s[0, 0] > a0+.01 else start
    if to is not None: s = np.vstack([s, [to, *s[-1, 1:]]])
    if start is not None: s = np.vstack([[start, *s[0, 1:]], s])
    if rc is not None: s[:, 3] = rc if np.isscalar(rc) else s[:, 2]*rc[0]
    if not bend: return w.lathe(name, [(q[0], q[2], q[3]) for q in s], mat, **{'smooth': True, 'ctr': (float(np.median(s[:, 1])), 0), **k})
    L = np.r_[0, np.cumsum(np.hypot(np.diff(s[:, 0]), np.diff(s[:, 1])))]; return w.lathe(name, [(l, q[2], q[3]) for l, q in zip(L, s)], mat, path=[(q[0], q[1], 0) for q in s], **{'smooth': True, **k})
def blade_of(w, mask, mat, T=None, sharp=both, back=None, grind=.3, edge=.05, shape=.85, name='blade', rnd=.05, corner=38, hard=(), soft=(), eps=.014, e=.02, **k):
    """The original's outline as a forged blade: ground towards `sharp`, its back rounded."""
    out = w.trace(mask, corner=corner, hard=hard, soft=soft, eps=eps); a = w.va[mask]; p = w.plate(name, out, T if T is not None else w.thick(a.min()+.08, a.max()-.08, 9), mat, **k)
    p.bevel(grind, e, sharp, shape=shape); p.bevel(edge, .004, sharp)
    if back is not None: p.round(rnd, back)
    return p
def form(w, mask, mat, name='body', sig=.05, r=.05, grow=1., least=.03, corner=38, eps=.014, hard=(), soft=(), **k):
    """The original's outline and thickness as one solid with rounded edges."""
    d = w.depth(sig); return w.plate(name, w.trace(mask, corner=corner, eps=eps, hard=hard, soft=soft), lambda a, b: np.maximum(d(a, b)*grow, least), mat, **k).round(r)
def ball(w, name, at, r, mat, rb=None, rc=None, n=0, **k):
    """A round (or cut, n sides) knob along a."""
    if n: pr = [(-r, 0.001), (-r*.62, r*.62), (0, r), (r*.62, r*.62), (r, .001)]; sm_ = False
    else: pr = [(-r*math.cos(t), max(r*math.sin(t), .001)) for t in np.linspace(0, math.pi, 11)]; sm_ = True
    return w.lathe(name, pr, mat, org=at, n=n, smooth=sm_, art=False, seg=k.pop('seg', 20), scale=((rb or r)/r, (rc or rb or r)/r), **k)
def lens(a0, b0, a1, b1, w0, w1=None, n=12):
    """A leaf outline from one point to another."""
    w1 = w0 if w1 is None else w1; d = np.array([a1-a0, b1-b0]); q = np.array([-d[1], d[0]])/np.linalg.norm(d); t = np.linspace(0, 1, n)[:, None]; M = np.array([a0, b0])+d*t; s = np.sin(np.pi*t); return [tuple(x) for x in np.vstack([M+q*w0*s, (M-q*w1*s)[::-1][1:-1]])]
def grip(w, a0, a1, mat, under=None, pitch=.4, depth=.03, gap=.2, kind='cross', name='grip', over=.12, span=None, **k):
    """A grip as thick as the original's with a strap or cord wound round it."""
    p = rod(w, name, a0, a1, mat, **{'seg': 22, 'fine': .04, **k}); p.wrap(pitch, depth, kind=kind, gap=gap, over=over, under=under, span=span); return p
def inlay(p, rgb, mat, tol=60, depth=.03, bev=.03, clean=.05, within=None):
    """Where the original is painted like rgb (or an image mask): sunk (or raised, depth < 0) and made of mat."""
    m = p.near(rgb, tol, clean=clean) if isinstance(rgb, tuple) else p.tidy(rgb, clean)
    if within is not None: m = m & within
    p.lower(m, depth, bev, mat); return m
def dyed(c, rough=.3, metal=.75, paint=.6, **k):
    """Coloured forged metal."""
    c = np.array(c, float); return blade(tuple(np.round(c, 3)), **{'rough': rough, 'metal': metal, 'paint': paint, 'edge': tuple(np.round(c*.5+.5, 3)), 'cav': tuple(np.round(c*.28, 3)), **k})
def moon(a, b, r, cut=.75, off=.45, n=22, turn=0.):
    """A crescent outline."""
    t = np.linspace(.62, 2*math.pi-.62, n); P = np.column_stack([np.cos(t), np.sin(t)])*r; q = np.linspace(2*math.pi-.62, .62, n); Q = np.column_stack([np.cos(q)*cut*1.02+off*.6, np.sin(q)*.98])*r*np.array([1, .86]); Q[:, 0] += .0; A = np.vstack([P, Q[1:-1]]); c, s = math.cos(turn), math.sin(turn); return [(a+x*c-y*s, b+x*s+y*c) for x, y in A]
def look(w, a, b, m=None, r=.05):
    """(middle c, half thickness) of the original at a point."""
    f, k = w.front[1], w.back[1]; q = (np.abs(w.va-a) < r) & (np.abs(w.vb-b) < r) & (w.front[2] >= 0) & (w.back[2] >= 0)
    if m is not None: q &= m
    if not q.any(): return (0., .0)
    return float(np.median((f[q]-k[q])/2)), float(np.median((f[q]+k[q])/2))
def limb(w, name, pts, mat, m=None, rc=None, **k):
    """A bent round limb through (a, b, radius): its height and depth are the original's."""
    L = [look(w, p[0], p[1], m, .06) for p in pts]; D = [(p[0], p[1], l[0]) for p, l in zip(pts, L)]; d = np.r_[0, np.cumsum(np.linalg.norm(np.diff(np.array(D), axis=0), axis=1))]; d /= d[-1]
    return w.tube(name, D, [(t, p[2], rc(p[2]) if rc else (max(l[1], p[2]*.5) if p[2] > .04 else p[2])) for t, p, l in zip(d, pts, L)], mat, **k)
def prong(w, m, a, side):
    """Middle b, half width, middle c, half depth of a fork's arm at a."""
    q = m & (np.abs(w.va-a) < .03) & (w.vb*side > 0); b = w.vb[q]; lo, hi = b.min(), b.max(); c, h = look(w, a, (lo+hi)/2, m); return (lo+hi)/2, (hi-lo)/2, c, h
def sling(w, m, a0, a1, band, cup, stud, at=(1.89, .125, .24, -1.26), thin=.055, tie=True, studs=.13, ends=None, sides=(1, -1), tiemat=None, ring=.07, under=None):
    """The shot's bands: tied round each arm, drawn back to a leather cup with two studs."""
    for s in sides:
        e = ends[s] if ends else None; (b0, r0, c0, h0), (b1, r1, c1, h1) = (e if isinstance(e, list) else (e, e)) if e else (prong(w, m, a0, s), prong(w, m, a1, s)); bm, rm, cm, hm = [(x+y)/2 for x, y in zip((b0, r0, c0, h0), (b1, r1, c1, h1))]
        if tie: t = w.tube(f'tie{s}', [(a0, b0, c0), (a1, b1, c1)], [(0, r0*.9, h0*.9), (.05, r0+.025, h0+.025), (.95, r1+.025, h1+.025), (1, r1*.9, h1*.9)], tiemat or band, seg=20, fine=.03); t.wrap(ring, .022, kind='ring', gap=.12, over=0, under=under)
        sg = np.sign(at[3]); p = [((a0+a1)/2, bm, cm+sg*hm*.4), ((a0+a1)/2*.6+at[0]*.4, bm*.66+s*at[2]*.8*.34, cm*.66+at[3]*.34), (at[0], s*at[2]*.8, at[3]*.93)]; q = w.tube(f'band{s}', p, [(0, (a1-a0)*.46, .035), (.45, (a1-a0)*.3, .032), (1, thin, .026)], band, seg=16); q.flutes(6, .008, pow=3)
    k = w.lathe('cup', [(-.17, .2), (-.12, .62), (-.04, .97), (.0, 1.0), (.012, .95), (-.02, .7), (-.05, .3), (-.06, 0)], cup, axis='c', org=(at[0], 0, at[3]), scale=(at[1], at[2]), smooth=True, seg=30, hard=(3,))
    if studs and stud is not None:
        for s in sides: w.gem(f'stud{s}', (at[0], s*studs, at[3]-.09), .035, stud, h=.03, both=False); w.gem(f'stud.in{s}', (at[0], s*at[2]*.6, at[3]-.035), .035, stud, h=.04, both=False)
    return k
def ribbon(w, name, pts, width, mat, c=0., thick=.022, taper=.3, n=3):
    """A strip of cloth lying along the points (a, b)."""
    D = [(p[0], p[1], p[2] if len(p) > 2 else c) for p in pts]; q = w.tube(name, D, [(0, width*.6, thick), (.25, width, thick), (.75, width*.8, thick), (1, width*taper, thick*.7)], mat, seg=16); return q
