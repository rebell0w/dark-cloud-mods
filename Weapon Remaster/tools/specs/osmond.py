"""Osmond's guns: barrels turned, bodies built of plates and screws. a runs from muzzle (minus) to stock, b is up, c is the side."""
from common import *
W, weapon = registry()
_steel = steel
def steel(tint=None, **k): return _steel(tint, **{'low': .03, 'gk': .55, **k})  # guns are milled smooth, not cast
HOLE = iron((.03, .03, .035), rough=.75, paint=0, spot=0)
def tubes(w, name, prof, mat, b, c=0., bore=None, n=0, hole=.45, **k):
    """A barrel about (b, c). bore: how far down the hole goes, and how wide (share of the muzzle)."""
    if bore:
        a0 = prof[0][0]; r = prof[0][1]; prof = [(a0+bore, 0), (a0+bore, r*hole), (a0+.03, r*hole), (a0-.005, r*(hole+.12))]+[(a0, r*.94)]+[(a0+.03, r)]+list(prof[1:])
    p = w.lathe(name, prof, mat, ctr=(b, c), n=n, **{'seg': 28, 'art': 'near', **k})
    if bore: p.paint((np.abs(p.rb) < r*(hole+.02)) & (p.X < a0+bore+.02) & (p.X > a0+.02), HOLE)
    return p
def slots(p, n, a0, a1, wd, depth=.08, mat=HOLE, phase=0., round_=True):
    """n long openings cut round a barrel between a0 and a1; wd = share of the way round."""
    t = np.abs(((p.TH/(2*np.pi)*n+phase) % 1)-.5)*2; x = (p.X-a0)/(a1-a0); m = (x > 0) & (x < 1) & (t < wd*(np.clip(1-np.abs(2*x-1)**6, 0, 1)**.5 if round_ else 1)); p.lower(m, depth, .025, mat=mat); return p
def holes(p, rows, n, a0, a1, r, depth=.07, mat=HOLE):
    """Round holes drilled in staggered rings."""
    R = float(np.median(np.abs(p.rb))); m = np.zeros(p.X.shape, bool)
    for j in range(rows):
        x = a0+(a1-a0)*(j+.5)/rows; t = (((p.TH/(2*np.pi)*n+(j % 2)*.5) % 1)-.5)*2*np.pi*R/n; m |= (p.X-x)**2+t**2 < r*r
    p.lower(m, depth, .03, mat=mat); return p
def slab(w, name, pts, T, mat, r=.05, corner=32, smooth=True, c0=0., bevel=False, **k):
    """A flat part cut to an outline, its edges rounded or chamfered."""
    p = w.plate(name, w.poly(pts, corner=corner, smooth=smooth), T, mat, c0=c0, **k); return p.chamfer(r) if bevel else p.round(r)
def part(w, name, piece, mat, r=.05, corner=34, T=None, a=None, b=None, sig=.04, **k):
    """One of the original's flat parts: its outline, its thickness, soft edges."""
    m = w.mask(piece=piece, a=a, b=b); d = w.depth(sig); p = w.plate(name, w.trace(m, corner=corner), T if T is not None else (lambda x, y: np.maximum(d(x, y), .05)), mat, **k); return p.round(r)
def screws(w, name, pts, c, r, mat=None, cut=True):
    """Slotted screws on both cheeks."""
    mat = mat or steel((.78, .8, .84), paint=0)
    for k, (a, b) in enumerate(pts):
        h = w.lathe(f'{name}{k}', [(0, r*1.02), (r*.3, r), (r*.48, r*.8), (r*.5, 0)], mat, axis='c', org=(a, b, c), seg=20, art=False)
        if cut: y = h.rb*np.sin(h.TH+.6+k*1.3); h.h -= np.where(np.abs(y) < r*.17, r*.24, 0); h.paint(np.abs(y) < r*.15, HOLE)
        h.mirror('c')
def vents(p, a0, a1, b0, b1, n, depth=.05, slant=0., mat=HOLE):
    """Slots cut through a plate, one above another."""
    for k in range(n): b = b0+(b1-b0)*(k+.5)/n; p.line([(a0, b), (a1, b+slant)], (b1-b0)/n*.45, depth, mat=mat, smooth=False)
def ribs(p, pts, wd, h=.03):
    for q in pts: p.line(q, wd, h, taper=.15)
def trigger(w, pts, mat, r=.06): return w.tube('trigger', [(*q, 0) for q in pts], [(0, r, r*1.3), (.6, r*.8, r*1.2), (1, r*.55, r*.9)], mat, seg=14)
def hexn(r, a=0., b=0., t0=0.): return [(a+r*math.cos(t0+k*math.pi/3), b+r*math.sin(t0+k*math.pi/3)) for k in range(6)]

# ---- the two machine guns
def machine_gun(w, broken=False):
    wd = wood((.5, .3, .09), paint=.6, hue=.5, rough=.36, gk=1.1); st = steel((.64, .67, .7), paint=.3, rough=.3); dk = steel((.24, .2, .17), rough=.42, paint=.3, edge=(.55, .5, .45)); bk = leather((.17, .105, .07), paint=.3, rough=.5); hi = steel((.82, .84, .87), paint=0)
    b = slab(w, 'frame', [(-2.6, 1.3), (-2.28, .78), (-2.1, .72), (.55, .78), (.72, .98), (1.0, 1.36), (1.3, 1.52), (1.66, 1.6), (1.98, 1.3), (2.2, 1.0), (2.3, 1.02), (2.3, 2.16), (2.1, 2.24), (.5, 2.3), (.3, 1.9), (-2.5, 1.9)], lambda a, b: np.interp(a, [-2.6, .4, .9, 2.3], [.33, .33, .3, .36]), wd, r=.12, art=True); b.line([(-2.2, 1.0), (.3, 1.04)], .06, .03); b.line([(.95, 1.62), (1.7, 1.72), (2.1, 1.5)], .05, .02, taper=.2)
    x = part(w, 'butt', [4], bk, r=.07, a=(2.17, None), b=(.8, None), T=.39); ribs(x, [[(2.32+.03*k, 1.1+.16*k), (2.6, 1.08+.16*k)] for k in range(7)], .05, .025); screws(w, 'butts', [(2.24, 1.32), (2.22, 2.0)], .36, .045)
    f = w.plate('front', w.poly([(-2.82, 1.24), (-1.55, 1.24), (-1.55, 2.17), (-2.82, 2.12)], smooth=False), .4, st); f.chamfer(.08); f.lower((np.abs(f.A+2.08) < .24) & (np.abs(f.B-1.7) < .09), .12, .03, mat=HOLE); w.lathe('dial', [(0, .13), (.05, .13), (.07, .1), (.05, .085), (.05, 0)], hi, axis='c', org=(-2.56, 1.68, .39), seg=26, art=False).mirror('c')
    r = w.plate('cover', w.poly([(-1.62, 1.14), (.6, 1.2), (.6, 2.38), (-1.62, 2.34)], smooth=False), .64, st); r.chamfer(.17); r.line([(-1.5, 2.02), (.48, 2.06)], .04, .03, smooth=False); r.line([(-1.5, 1.4), (.48, 1.44)], .04, .03, smooth=False); r.lower((np.abs(r.A+.1) < .45) & (np.abs(r.B-1.8) < .055), .1, .03, mat=HOLE); w.lathe('bolt', [(0, .06), (.12, .05), (.16, .085), (.22, .085), (.25, 0)], hi, axis='c', org=(-.48, 1.8, .56), seg=18, art=False); screws(w, 'covers', [(-1.42, 1.28), (-1.42, 2.2), (.42, 1.32), (.42, 2.24)], .5, .05)
    sl = w.plate('sight', w.poly([(-.9, 2.3), (-.8, 2.45), (-.1, 2.45), (.05, 2.3)], smooth=False), .13, dk); sl.chamfer(.03)
    g = part(w, 'grip', [4], bk, r=.14, a=(-.62, 1.0), b=(-1.0, .82), T=.3); ribs(g, [[(-.12, .35-.26*k), (.4, .38-.26*k)] for k in range(5)], .1, .055); c = part(w, 'grip.cap', [4], st, r=.05, a=(-.6, 1.1), b=(None, -.97), T=.33); c.lower((np.abs(c.A-.42) < .18) & (np.abs(c.B+1.28) < .05), .05, .02, mat=HOLE)
    gd = slab(w, 'guard', [(-.95, .76), (-.8, .3), (-.2, .16), (-.2, .25), (-.72, .38), (-.82, .76)], .09, dk, r=.03); trigger(w, [(-.5, .82), (-.46, .6), (-.54, .4)], hi, .05)
    m = part(w, 'magazine', [5], dk, r=.06, corner=26, T=.27); ribs(m, [[(-2.12-.035*k*(k > 2), .42-.19*k), (-1.62-.03*k*(k > 2), .47-.19*k)] for k in range(7)], .08, .045); mw = slab(w, 'mag.well', [(-2.36, .82), (-2.34, .56), (-1.38, .6), (-1.36, .84)], .33, st, r=.04)
    return wd, st, dk, hi, r, f, b
@weapon('c18w01')
def mg(w):
    """A trench gun in walnut and grey steel, ribbed bakelite magazine and grip."""
    wd, st, dk, hi, *_ = machine_gun(w); tubes(w, 'barrel', [(-5.2, .16), (-3.7, .18)], hi, 1.58, -.03); h = tubes(w, 'jacket', [(-4.1, .28), (-4.06, .33), (-2.78, .35), (-2.74, .3)], dk, 1.64, -.04); slots(h, 6, -3.95, -3.0, .0, .08); [h.ring(x, .16, -.06, mat=HOLE) for x in (-3.78, -3.42, -3.06)]
    z = tubes(w, 'muzzle', [(-5.63, .28), (-4.82, .27), (-4.77, .2)], dk, 1.57, -.03, bore=.4, hole=.62); slots(z, 6, -5.45, -4.92, .42, .1); w.lathe('front.sight', [(0, .07), (.28, .045), (.3, 0)], dk, axis='b', org=(-4.6, 1.72, -.03), n=4, seg=12, art=False)
@weapon('c18w00')
def mg_broken(w):
    """The gun after it blew up: barrel bent skyward and split, cover torn open, stock scorched."""
    wd, st, dk, hi, r, f, b = machine_gun(w, True); sc = iron((.1, .075, .055), rough=.8, paint=.2, spot=.5); rs = rust((.3, .19, .12), paint=.2)
    t = r.near((95, 70, 48), 25, clean=.04); r.lower(r.tidy(t, .05), .07, .05, mat=rs); r.lower((r.A+.2)**2/.2+(r.B-1.8)**2/.03 < 1, .14, .08, mat=HOLE); ribs(r, [[(-.75, 2.15), (-1.0, 1.95), (-.98, 1.65), (-.6, 1.35)], [(-.45, 1.9), (-.7, 2.1), (-.3, 2.3)], [(.2, 1.7), (.35, 1.5), (.25, 1.25)]], .04, .07); u = f.near((95, 70, 48), 25, clean=.04); f.lower(u, .06, .05, mat=rs); q = b.near((50, 36, 20), 24, clean=.05) & (b.A > .6); b.lower(q, .05, .08, mat=wood((.09, .06, .04), paint=.3, rough=.85))
    w.tube('barrel', [(-3.7, 1.58, -.04), (-4.2, 1.5, -.04), (-4.45, 1.56, -.03), (-4.8, 1.86, -.02)], [(0, .18), (.45, .17), (.6, .2), (1, .17)], hi, seg=24); h = tubes(w, 'jacket', [(-4.1, .28), (-4.06, .33), (-2.78, .35), (-2.74, .3)], dk, 1.6, -.04); [h.ring(x, .16, -.06, mat=HOLE) for x in (-3.78, -3.42, -3.06)]
    D = np.array([-.76, .64, 0]); z = w.tube('muzzle', [tuple(np.array([-4.66, 1.74, -.02])+D*k) for k in (0, .3, .62)], [(0, .2), (.06, .27), (.5, .28), (1, .24)], dk, seg=30); t = np.abs(((z.TH/(2*np.pi)*6) % 1)-.5)*2; x = z.X/z.X.max(); z.lower((t < .1+.5*np.clip((x-.35)/.65, 0, 1)) & (x > .3), .13, .04, mat=sc); z.paint(x > .97, HOLE)
    for k in range(6):
        q = k*math.pi/3; n = np.array([.64*math.cos(q), .76*math.cos(q), math.sin(q)]); o = np.array([-4.66, 1.74, -.02])+D*.6; w.tube(f'petal{k}', [tuple(o+n*.24), tuple(o+n*(.3+.05*(k % 3))+D*.16), tuple(o+n*(.4+.09*(k % 3))+D*(.24+.05*(k % 2)))], [(0, .04, .12), (.6, .03, .09), (1, .01, .02)], sc, n=4, smooth=False, seg=12)

@weapon('c18w02')
def jackal(w):
    """Blued steel and walnut: a silver barrel in a pierced black shroud, half-moon drum on top, a window in the receiver."""
    si = steel((.78, .78, .79), paint=.2, rough=.22); bk = steel((.27, .27, .28), rough=.42, paint=.35, edge=(.55, .55, .57)); wd = wood((.44, .23, .04), paint=.5, hue=.5, rough=.34); wk = wood((.18, .08, .02), paint=.2, rough=.5); br = steel((.2, .15, .11), rough=.42, paint=.2)
    z = tubes(w, 'muzzle', [(-6.38, .36), (-5.6, .2), (-5.5, .16)], si, 1.82, bore=.5, hole=.6); tubes(w, 'barrel', [(-5.6, .2), (-5.57, .27), (-4.95, .24), (-4.9, .19), (-2.75, .19), (-2.7, .24), (-2.42, .29), (-2.38, .2)], si, 1.82)
    s = tubes(w, 'shroud', [(-4.94, .2), (-4.92, .265), (-2.72, .265), (-2.7, .2)], bk, 1.82, fine=.03); u = (s.X+4.92)/.42; t = s.TH/(2*np.pi)*8; d = np.maximum(np.abs(((u+t/2) % 1)-.5), np.abs(((u-t/2) % 1)-.5)); s.lower((d < .34) & (s.X > -4.8) & (s.X < -2.85), .08, .03, mat=HOLE)
    r = slab(w, 'body', [(-2.42, 2.28), (-2.42, 1.22), (-1.9, .7), (-.12, .7), (-.12, 2.3)], .33, bk, r=.06, smooth=False, bevel=True, art=True); r.lower((np.abs(r.A+1.76) < .47) & (np.abs(r.B-1.79) < .3), .05, .03, mat=si); r.rim(.07, -.012); ribs(r, [[(-1.2, 1.14), (-.82, 1.14)], [(-1.55, .88), (-.8, .88)]], .13, .05); screws(w, 'body', [(-1.54, 1.22), (-2.28, 2.15), (-.26, 2.15), (-2.2, 1.28)], .31, .07)
    d = part(w, 'drum', [3], bk, r=.06, corner=30, T=.31, b=(2.2, None)); ribs(d, [[(-1.02, 2.42), (-.92, 2.64), (-.72, 2.68), (-.55, 2.5), (-.5, 2.36)], [(-1.0, 2.86), (-.72, 2.88), (-.42, 2.7), (-.27, 2.44)]], .07, .04); w.lathe('drum.axle', [(0, .12), (.05, .12), (.08, .08), (.08, 0)], si, axis='c', org=(-.76, 2.44, .28), seg=22, art=False).mirror('c')
    g = part(w, 'grip', [5], wd, r=.12, corner=30, T=.36); g.lower((g.sdf(w_poly(g, [(-.02, .5), (.5, .5), (.88, -.98), (.16, -.98)])) > 0), .07, .06, mat=wk); ribs(g, [[(.08+.12*k*.25, .3-.24*k), (.5+.06*k, .3-.24*k)] for k in range(5)], .04, .02); w.lathe('badge', [(.0, .2), (.07, .2), (.1, .17), (.07, .15), (.06, 0)], bk, axis='c', org=(-.3, 1.06, .34), seg=30, art=False).mirror('c'); [w.tube(f'bar{k}', [(-.36+.07*k, 1.0, .405), (-.3+.07*k, 1.13, .405)], [(0, .012), (.2, .024), (.8, .024), (1, .012)], si, seg=10).mirror('c') for k in (-1, 0, 1)]
    trigger(w, [(-.5, .74), (-.5, .5), (-.68, .16)], si, .09); tubes(w, 'sleeve', [(-.16, .2), (-.14, .24), (.56, .24), (.58, .2)], bk, 1.81); tubes(w, 'cuff', [(.56, .2), (.58, .25), (.72, .25), (.74, .18), (1.62, .17), (1.64, .1)], si, 1.81); part(w, 'butt', [8], wd, r=.13, corner=50, T=.2)
    m = w.lathe('magazine', [(0, .42), (.06, .46), (1.3, .46), (1.74, .48), (1.86, .48), (1.9, .42), (1.9, 0)], br, n=4, phase=math.pi/4, seg=28, path=[(-1.72, 1.8, -.2), (-1.74, 1.78, -1.0), (-1.84, 1.75, -1.55), (-2.0, 1.72, -2.02)], art=False, scale=(.78, 1.16)); [m.ring(.35+.2*k, .08, -.045) for k in range(7)]
def w_poly(p, pts):
    """A drawn shape on a plate, as a mask."""
    k = np.zeros(p.A.shape, np.uint8); a0, b0 = p.A[0, 0], p.B[0, 0]; sa, sb = (p.A[0, -1]-a0)/(p.A.shape[1]-1), (p.B[-1, 0]-b0)/(p.A.shape[0]-1); cv2.fillPoly(k, [np.round(np.column_stack([(np.array(pts)[:, 0]-a0)/sa, (np.array(pts)[:, 1]-b0)/sb])).astype(np.int32)], 1); return k > 0

# ---- the launchers: the originals are one flat green and one flat red, so the detail is ours
def paintwork(c): return enamel(c, rough=.38, metal=.35, paint=0, edge=tuple(min(1, x*1.5+.12) for x in c), edgek=.75, cav=tuple(x*.3 for x in c), cavk=.7, worn=.7, grain='cast', gk=.6, low=.05, sheen=0)
@weapon('c18w03')
def launcher(w):
    """A heavy launcher in field green: broad flared muzzle, shell box on top, curved shoulder stock; worn paint over bolted steel."""
    gr = paintwork((.21, .46, .23)); dg = paintwork((.12, .31, .14)); st = steel((.3, .34, .32), rough=.4, paint=0); rb = rubber((.05, .075, .055), paint=0)
    z = tubes(w, 'muzzle', [(-6.34, .62), (-5.7, .56), (-5.0, .44), (-4.4, .4), (-3.0, .42), (-2.8, .4)], gr, 1.07, bore=1.2, hole=.72, seg=40, art=False); [z.ring(x, q, .045, mat=m) for x, q, m in ((-6.18, .2, dg), (-5.0, .16, st), (-4.1, .1, dg), (-3.1, .22, st))]; z.flutes(8, .03, span=(-5.75, -5.15), pow=3)
    for s in (1, -1): k = w.plate(f'sight{s}', w.poly([(-5.92, 1.36), (-5.42, 1.36), (-5.5, 1.72), (-5.62, 1.95), (-5.76, 1.95), (-5.86, 1.7)], corner=40), .045, dg, c0=.24*s, art=False); k.round(.03); k.line([(-5.72, 1.5), (-5.68, 1.78)], .07, .03)
    w.tube('sight.pin', [(-5.68, 1.86, -.26), (-5.68, 1.86, .26)], (.035, .035), st, seg=10)
    b = part(w, 'body', [4, 5], gr, r=.1, corner=30, T=.47, art=False); b.lower(b.sdf(w_poly(b, [(-2.6, .62), (-.75, .62), (-.6, 1.3), (-.75, 2.05), (-2.3, 2.05), (-2.6, 1.6)])) > 0, .05, .04, mat=dg); ribs(b, [[(-2.35, .85+.2*k), (-1.7, .85+.2*k)] for k in range(3)], .08, .05); b.line([(-.95, .5), (-.9, 1.3), (-.95, 2.2)], .035, .025, mat=st); screws(w, 'bolts', [(-2.7, .8), (-2.7, 1.45), (-.52, .72), (-.5, 2.05), (-2.45, 2.2)], .44, .055, st)
    x = w.lathe('box', [(-.76, 0), (-.76, .42), (-.84, .5), (-.8, .6), (-.62, .64), (.62, .64), (.8, .6), (.84, .5), (.76, .42), (.76, 0)], gr, axis='c', org=(-1.56, 2.02, 0), n=8, phase=math.pi/8, seg=40, scale=(.9, 1.28), art=False); [x.ring(q, .12, .04, mat=st) for q in (-.6, .6)]; x.ring(0, .5, .03, mat=dg); screws(w, 'boxs', [(-1.56, 2.02)], .74, .17, st)
    f = part(w, 'foregrip', [3], rb, r=.07, T=.29, art=False); ribs(f, [[(-2.62+.15*k, .22), (-2.58+.15*k, .45)] for k in range(5)], .06, .04); trigger(w, [(-.5, .7), (-.46, .42), (-.62, .1)], st, .075); q = part(w, 'rear.sight', [7], dg, r=.04, T=.12, art=False); q.line([(-.2, 1.9), (.1, 2.15)], .06, .03)
    s = part(w, 'stock', [8], gr, r=.14, corner=36, T=.38, art=False); s.lower(s.A > 3.2, .0, .03, mat=rb); s.lower(np.abs(s.A-3.15) < .06, -.03, .03, mat=st); s.lower((s.B < .1) & (s.A < 1.6), .02, .05, mat=rb); ribs(s, [[(.05+.06*k, -.05-.24*k), (.75+.05*k, -.05-.24*k)] for k in range(6)], .08, .04); s.line([(.1, 1.35), (1.2, 1.3), (2.6, 1.0)], .08, .03, taper=.15); ribs(s, [[(3.35, .3+.2*k), (3.72, .3+.2*k)] for k in range(6)], .07, .035); screws(w, 'stocks', [(0, 1.3), (.35, .62)], .34, .07, st)
@weapon('c18w04')
def launcher2(w):
    """The short version in fire-engine red: twin barrels, long scope, square magazine, hooked stock."""
    rd = paintwork((.72, .075, .04)); dr = paintwork((.38, .045, .03)); st = steel((.36, .35, .36), rough=.36, paint=0); rb = rubber((.06, .045, .045), paint=0); gl = gem((.1, .4, .55), glow=.3)
    z = tubes(w, 'muzzle', [(-4.33, .51), (-3.9, .53), (-3.35, .48), (-2.95, .46), (-2.9, .4)], rd, 1.89, bore=.9, hole=.7, seg=36, art=False); z.ring(-4.18, .18, .05, mat=st); slots(z, 8, -3.95, -3.4, .4, .07, mat=dr); y = tubes(w, 'lower', [(-3.75, .18), (-3.2, .18), (-2.8, .2)], st, 1.28, bore=.4, hole=.6, art=False); y.ring(-3.62, .12, .035, mat=dr)
    b = part(w, 'body', [6], rd, r=.09, corner=30, T=.45, art=False); b.lower(b.sdf(w_poly(b, [(-2.9, 1.55), (-1.2, 1.45), (.5, 1.75), (.5, 2.1), (-2.9, 2.2)])) > 0, .045, .04, mat=dr); ribs(b, [[(-.75+.22*k, 1.72), (-.65+.22*k, 2.05)] for k in range(5)], .09, .05); b.line([(-2.9, 1.42), (-1.1, 1.36), (.6, 1.6)], .03, .02, mat=st); screws(w, 'bolts', [(-2.85, 1.38), (-2.85, 2.35), (.55, 1.65), (-1.0, 1.25)], .42, .055, st)
    for s in (1, -1): q = w.plate(f'cheek{s}', w.poly([(-2.42, 1.44), (-1.25, 1.36), (-1.28, 2.06), (-2.4, 2.02)], smooth=False), .13, dr, c0=.56*s, art=False); q.chamfer(.06); q.rim(.07, -.02); vents(q, -2.2, -1.5, 1.5, 1.95, 3, .05)
    e = tubes(w, 'scope', [(-2.35, .24), (-2.0, .25), (-1.9, .19), (-1.3, .19), (-1.22, .26), (-1.0, .26), (-.98, .2)], rb, 2.8, art=False); w.lathe('lens', [(-2.36, 0), (-2.345, .12), (-2.3, .19)], gl, ctr=(2.8, 0), seg=24, art=False, smooth=True); w.lathe('lens2', [(-1.0, .2), (-.97, .12), (-.95, 0)], gl, ctr=(2.8, 0), seg=24, art=False, smooth=True); [w.lathe(f'mount{k}', [(0, .12), (.28, .1), (.3, 0)], st, axis='b', org=(x, 2.42, 0), n=4, phase=math.pi/4, seg=12, art=False) for k, x in enumerate((-1.95, -1.3))]
    m = w.plate('magazine', w.poly([(-2.42, 1.3), (-2.36, -.24), (-1.36, -.28), (-1.3, 1.34)], smooth=False), .78, rd, art=False); m.chamfer(.1); m.rim(.12, .03, mat=st); ribs(m, [[(-2.15, .15+.26*k), (-1.55, .15+.26*k)] for k in range(4)], .1, .05); trigger(w, [(-.56, .76), (-.5, .5), (-.66, .2)], st, .075); gd = part(w, 'plate', [8], st, r=.04, T=.24, art=False)
    g = part(w, 'grip', [9], rb, r=.1, corner=32, T=.27, art=False); ribs(g, [[(-.15+.13*k, .5-.27*k), (.36+.11*k, .52-.27*k)] for k in range(5)], .09, .045); s = part(w, 'stock', [10], rd, r=.12, corner=36, T=.34, art=False); s.lower(s.A > 2.45, -.02, .03, mat=rb); ribs(s, [[(2.52, .45+.18*k), (2.72, .45+.18*k)] for k in range(8)], .06, .03); s.line([(.95, 1.5), (1.6, 1.55), (2.2, 1.4)], .1, .035, taper=.15, mat=dr); screws(w, 'stocks', [(.85, 1.2), (2.25, .75)], .3, .07, st)

def lantern(w, red, bk, st, au):
    """The Blessing Gun's magazine: a lacquered lantern with a fish cut in it."""
    m = w.lathe('lantern', [(-1.57, 0), (-1.5, .1), (-1.02, .88), (-.98, .9), (-.8, .9), (-.78, .85), (.04, .78), (.06, .83), (.26, .81), (.3, .78), (.86, .34), (.9, .3), (1.1, .26)], bk, axis='b', org=(-3.49, 0, 0), n=6, seg=48, art=False); m.paint((m.X > -.79) & (m.X < .05), red); m.paint(m.X < -1.0, st); m.paint(m.X > .86, st); [m.ring(x, .07, .025, mat=au) for x in (-.79, .05)]; return m
def fish(w, name, a, b, s, c, mat, turn=False):
    """The gun-smith's mark: three black leaves, standing, or lying with turn."""
    for k, q in enumerate(([(-.2, .37), (-.14, .4), (-.04, .385), (.05, .35), (.11, .28), (.02, .305), (-.08, .32), (-.16, .33)], [(-.11, .25), (-.05, .22), (.05, .13), (.14, .03), (.22, -.1), (.25, -.24), (.23, -.35), (.17, -.365), (.09, -.36), (.04, -.28), (.02, -.15), (-.04, .03)], [(-.19, .0), (-.14, -.03), (-.09, -.16), (-.06, -.3), (-.07, -.35), (-.14, -.345), (-.22, -.28), (-.255, -.17), (-.24, -.05)])):
        if turn: q = [(-y, x) for x, y in q]
        p = w.plate(f'{name}{k}', w.poly([(a+x*s, b+y*s) for x, y in q], corner=60), .03, mat, c0=c, art=False, one=True); p.round(.02); p.mirror('c')
@weapon('c18w05')
def blessing(w):
    """Blued drum under twin chrome manifolds, an orange girdle, a red lacquer lantern for a magazine."""
    si = steel((.72, .72, .73), paint=.2, rough=.24); ch = silver((.76, .79, .83), paint=0); bk = steel((.25, .25, .26), rough=.36, paint=.1, edge=(.42, .42, .44)); org_ = enamel((.8, .44, .03), rough=.2, sheen=.4, paint=.2); red = lacquer((.62, .02, .02), rough=.12, sheen=.5, paint=0); au = gold((1, .76, .2)); dk = gem((.02, .14, .18), glow=.1)
    z = tubes(w, 'muzzle', [(-6.43, .41), (-4.86, .23), (-4.82, .18)], si, 1.84, bore=.6, hole=.66); slots(z, 4, -6.28, -5.6, .34, .1, phase=.5, round_=False); tubes(w, 'barrel', [(-4.9, .16), (-4.88, .22), (-3.85, .22)], si, 1.83)
    d = tubes(w, 'drum', [(-3.9, 0), (-3.9, .62), (-3.84, .74), (-3.76, .76), (-.8, .76), (-.72, .74), (-.68, .62), (-.68, 0)], bk, 1.62, seg=48, art=False); d.ring(-2.3, 1.24, .05, mat=org_, shape='flat'); [d.ring(x, .09, .05, mat=ch) for x in (-2.96, -1.64)]; d.ring(-3.5, .05, -.03); d.ring(-1.05, .05, -.03)
    for s in (1, -1):
        c0 = np.array([.0, 0, .0]); P = [(-3.45, 1.86, .62*s), (-3.2, 2.2, .72*s), (-2.8, 2.45, .74*s), (-2.31, 2.52, .74*s), (-1.82, 2.45, .74*s), (-1.42, 2.2, .72*s), (-1.17, 1.86, .62*s)]; h = w.tube(f'manifold{s}', P, [(0, .2, .26), (.08, .25, .34), (.5, .29, .4), (.92, .25, .34), (1, .2, .26)], ch, seg=28, art=False); x = h.X/h.X.max()*11; h.h -= .075*np.exp(-(np.abs((x % 1)-.5)/.1)**2); h.paint(np.abs((x % 1)-.5) < .06, bk)
    part(w, 'hatch', [5], red, r=.05, T=.15); fish(w, 'f', -3.48, -.36, 1., .73, lacquer((.04, .07, .08), paint=0)); lantern(w, red, bk, si, au); w.gem('drop', (-2.28, .74, .15), .07, au, h=.05)
    b = tubes(w, 'block', [(-.72, .4), (-.7, .47), (.64, .47), (.68, .42), (.68, 0)], si, 1.63, seg=44, art=False); holes(b, 5, 6, -.62, .6, .14); g = part(w, 'grip', [7], bk, r=.12, corner=40, T=.28, b=(None, 1.22)); g.lower(g.sdf(w_poly(g, [(0, .0), (.1, .16), (.3, .08), (.55, -.75), (.1, -.75)])) > 0, .07, .07); g.line([(-.42, 1.05), (-.1, .55), (.18, .5), (.4, 1.05)], .08, .04, taper=.2); trigger(w, [(-.7, .98), (-.66, .5), (-.8, .02)], bk, .08)

@weapon('c18w06')
def skunk(w):
    """A flamethrower's temper: chrome rollers between black drums, drilled heat guard, red pressure jar, a brass-orange tail."""
    si = steel((.68, .68, .69), paint=.2, rough=.24); ch = silver((.72, .74, .78), paint=0); bk = steel((.24, .24, .25), rough=.36, paint=.1, edge=(.42, .42, .44)); red = lacquer((.55, .02, .02), rough=.12, sheen=.5, paint=0); au = gold((1, .7, .12)); og = enamel((.66, .31, .08), rough=.26, metal=.5, sheen=.3, paint=.2); wd = wood((.36, .17, .06), paint=.4, rough=.34); dk = gem((.02, .13, .16), glow=.1)
    z = tubes(w, 'muzzle', [(-6.43, .52), (-5.24, .28), (-5.2, .22)], si, 2.19, bore=.7, hole=.7); slots(z, 8, -6.3, -5.55, .42, .1, round_=False); tubes(w, 'barrel', [(-5.25, .2), (-5.22, .25), (-4.4, .21)], si, 2.19)
    for k, (a0, a1) in enumerate(((-4.48, -3.96), (-2.92, -2.34))): q = tubes(w, f'drum{k}', [(a0, 0), (a0, .64), (a0+.05, .72), (a0+.12, .74), (a1-.12, .74), (a1-.05, .72), (a1, .64), (a1, 0)], bk, 2.19, seg=44, art=False); q.ring((a0+a1)/2, .1, -.04); screws(w, f'lug{k}', [((a0+a1)/2, 2.45)], .68, .07, si)
    tubes(w, 'core', [(-4.0, .4), (-2.9, .4)], bk, 2.2, art=False)
    for k in range(8): t = k*math.pi/4; r = w.lathe(f'roller{k}', [(-.5, .1), (-.47, .19), (-.2, .25), (0, .27), (.2, .25), (.47, .19), (.5, .1)], ch, org=(-3.45, 2.24+.5*math.sin(t), .5*math.cos(t)), seg=18, art=False, smooth=True); [r.ring(x, .06, -.04, mat=bk) for x in (-.25, 0, .25)]
    M = np.eye(4); s, c = math.sin(-.09), math.cos(-.09); M[:2, :2] = [[c, -s], [s, c]]; M[:2, 3] = [-3.63, 1.39]; g = w.lathe('guard', [(-.74, .34), (-.73, .5), (-.68, .54), (.68, .54), (.73, .5), (.74, .34)], si, seg=44, art=False, scale=(1, 1.35)); holes(g, 4, 8, -.66, .66, .15); g.place(M); w.lathe('guard.in', [(-.72, 0), (-.7, .42), (.7, .42), (.72, 0)], bk, seg=24, art=False, scale=(1, 1.4)).place(M)
    w.tube('pipe', [(-2.62, 1.55, 0), (-2.62, 1.2, 0), (-2.5, .95, 0), (-2.2, .9, 0), (-.7, .9, 0)], (.19, .19, .19), si, seg=24); [w.lathe(f'nut{k}', [(-.12, .15), (-.1, .25), (.1, .25), (.12, .15)], au, org=(x, .9, 0), n=6, seg=24, art=False) for k, x in enumerate((-2.05, -.86))]
    j = tubes(w, 'jar', [(-2.36, 0), (-2.36, .6), (-2.3, .7), (-2.08, .73), (-2.05, .7), (-.95, .87), (-.9, .9), (-.84, .9), (-.72, .62), (-.7, 0)], bk, 2.2, seg=48, art=False); j.paint((j.X > -2.06) & (j.X < -.97), red); [j.ring(x, .06, .03, mat=ch) for x in (-2.06, -.94)]; M2 = np.eye(4); fish(w, 'f', -1.56, 2.2, .98, .79, lacquer((.04, .07, .08), paint=0), turn=True)
    e = tubes(w, 'collar', [(-.78, 0), (-.78, .84), (-.72, .94), (-.22, .94), (-.15, .86), (-.14, 0)], bk, 2.19, seg=48, art=False, scale=(1.02, .92)); e.ring(-.47, .08, -.04); part(w, 'block', [8], bk, r=.05, T=.3)
    t = tubes(w, 'tail', [(-.2, .84), (-.1, .8), (.02, .6), (.14, .5), (.64, .2), (.7, .2), (1.0, .68), (1.04, .66), (1.57, 0)], og, 2.18, seg=40, smooth=False); [t.ring(x, .07, .03, mat=au) for x in (.67, .1)]; G = part(w, 'grip', [9], wd, r=.17, corner=60, T=.26, sig=.1); ribs(G, [[(.05, .2-.2*k), (.45, .2-.2*k)] for k in range(5)], .06, .03); w.tube('trigger', [(-.45, .75, 0), (-.6, .45, 0), (-.79, .02, 0)], [(0, .13, .11), (.5, .08, .08), (1, .01)], si, seg=14)

@weapon('c18w07')
def crusher(w):
    """A six-barrelled crank gun: black gatling bundle, forest green housing, a moon on the maker's plate."""
    bk = steel((.25, .25, .26), rough=.34, paint=.1, edge=(.5, .5, .52)); gr = paintwork((.19, .4, .21)); si = steel((.72, .73, .74), paint=.2, rough=.26); rb = rubber((.06, .06, .065), paint=.1); au = gold((.95, .62, .1))
    for k in range(6): t = k*math.pi/3+math.pi/6; q = tubes(w, f'barrel{k}', [(-6.3, .155), (-5.9, .155), (-5.85, .14), (-2.8, .14)], bk, 1.865+.37*math.sin(t), .33*math.cos(t), bore=.35, hole=.62, seg=16, art=False)
    w.lathe('axle', [(-6.2, 0), (-6.15, .12), (-2.8, .12)], si, ctr=(1.865, 0), seg=14, art=False); [(q := tubes(w, f'band{k}', [(x-.12, .3), (x-.11, .56), (x-.08, .6), (x+.08, .6), (x+.11, .56), (x+.12, .3)], si, 1.865, seg=44, art=False, scale=(1.03, .9))).lower(np.abs(q.X-x) < .03, .03, .02) for k, x in enumerate((-5.98, -3.2))]
    h = tubes(w, 'housing', [(-2.94, 0), (-2.94, .74), (-2.9, .83), (-2.82, .84), (-1.35, .84), (-1.3, .8), (-1.25, .84), (.12, .84), (.2, .8), (.24, .7), (.24, 0)], gr, 1.865, seg=48, art=False, scale=(1, 1.08)); h.ring(-2.86, .12, .03, mat=si); h.ring(-1.3, .06, -.03, mat=bk); screws(w, 'hs', [(-2.7, 2.3), (-2.7, 1.4), (-1.5, 2.35), (-1.45, 1.4)], .72, .06, si)
    for s in (1, -1): p = w.plate(f'plate{s}', w.poly([(-2.52, 1.5), (-1.66, 1.5), (-1.66, 2.36), (-2.52, 2.36)], smooth=False), .06, bk, c0=.93*s, art=False); p.chamfer(.04); p.rim(.07, -.02); w.plate(f'moon{s}', w.poly([(-2.11, 2.19), (-2.22, 2.17), (-2.31, 2.07), (-2.35, 1.94), (-2.32, 1.82), (-2.25, 1.73), (-2.15, 1.69), (-2.03, 1.7), (-1.94, 1.77), (-1.91, 1.92), (-1.96, 1.83), (-2.05, 1.785), (-2.15, 1.81), (-2.23, 1.89), (-2.26, 2.0), (-2.23, 2.1)], corner=70), .05, au, c0=1.*s, art=False).round(.03); p.line([(-2.4, 1.585), (-1.85, 1.62)], .05, .03, mat=rb); screws(w, f'ps{s}', [(-2.45, 2.29), (-1.73, 2.29)], .98*s, .04, si)
    M = np.eye(4); s, c = math.sin(-.28), math.cos(-.28); M[:2, :2] = [[c, -s], [s, c]]; M[:2, 3] = [-2.0, 2.84]; f = w.plate('hopper', w.poly([(-.6, -.36), (.6, -.1), (.56, .16), (-.56, .16)], smooth=False), .39, si, art=False); f.chamfer(.07); f.place(M); w.plate('mouth', w.poly([(-.4, .1), (.4, .1), (.4, .19), (-.4, .19)], smooth=False), .27, HOLE, art=False).place(M)
    k = tubes(w, 'collar', [(-.84, 0), (-.84, .58), (-.78, .64), (.22, .64), (.29, .58), (.29, 0)], bk, 2.44, seg=40, art=False, scale=(1, 1.55)); k.ring(-.27, .7, -.03); screws(w, 'big', [(-.37, 2.24)], .93, .17, si); part(w, 'well', [1], si, r=.05, T=.39).line([(-2.6, .8), (-1.55, .8)], .06, .03)
    m = part(w, 'magazine', [10], bk, r=.09, corner=30, T=.23); ribs(m, [[(-2.42+x, .5), (-2.46+x, -.2), (-2.72+x*.9, -.75-x*.5), (-3.5, -1.36-x*.75)] for x in (.14, .36, .58)], .09, .05); m.lower(m.A < -3.6, -.03, .03, mat=si)
    g = part(w, 'grip', [6], rb, r=.08, corner=30, T=.23); ribs(g, [[(-.1+.1*j, .0-.24*j), (.42+.09*j, -.02-.24*j)] for j in range(4)], .13, .06); trigger(w, [(-.5, 1.1), (-.46, .8), (-.64, .5)], si, .085); [w.tube(f'strut{j}', [(.1, b0, 0), (1.55, b1, 0)], (.185, .185), si, n=0, seg=18) for j, (b0, b1) in enumerate(((2.36, 2.37), (1.58, 1.45)))]
    u = part(w, 'stock', [9], rb, r=.07, corner=30, T=.37); u.line([(1.62, .9), (1.62, 2.65)], .06, .03); ribs(u, [[(1.85, 1.0+.27*j), (2.3, .98+.27*j)] for j in range(7)], .09, .045); u.lower(u.A < 1.52, -.02, .02, mat=si)

@weapon('c18w08', drop=(15, 16))
def hexa(w):
    """A ray gun from a comic cover: steel needle through two gold dishes, blue body, a glass tank of red shells."""
    si = steel((.76, .76, .77), paint=.1, rough=.2); au = gold((.96, .74, .16)); bl = enamel((.04, .42, .64), rough=.24, metal=.2, sheen=.4, paint=.25); bk = steel((.24, .235, .23), rough=.36, paint=.1); gb = gem((.2, .62, .95), glow=.22, rough=.05); wh = enamel((.92, .93, .95), rough=.12, paint=0); red = gem((.88, .03, .03), glow=.35)
    tubes(w, 'needle', [(-5.1, .06), (-4.9, .07), (-2.4, .2), (-2.3, .27), (-2.1, .27)], si, 1.735); w.lathe('tip', [(-5.35, 0), (-5.33, .1), (-5.1, .31), (-5.04, .31), (-4.78, .12), (-4.76, .07)], si, ctr=(1.735, 0), n=6, seg=30, art=False)
    for k, (a0, a1, r) in enumerate(((-3.97, -3.68, .85), (-3.08, -2.71, 1.07))): d = w.lathe(f'dish{k}', [(a1, 0), (a1, r*.93), (a1-.03, r), (a1-.07, r*.98), (a0+.04, r*.66), (a0, r*.62), (a0, r*.5), (a0+.09, r*.42), (a0+.12, 0)], au, ctr=(1.735, 0), seg=56, art=False); d.ring(a1-.05, .05, .02); w.lathe(f'hub{k}', [(a0-.1, .14), (a0-.06, .24), (a0+.12, .26), (a0+.14, .1)], si, ctr=(1.735, 0), seg=24, art=False)
    o = tubes(w, 'collar', [(-2.18, 0), (-2.18, .82), (-2.1, .92), (-1.74, .92), (-1.65, .82), (-1.64, 0)], bk, 1.545, seg=40, art=False, scale=(1, .4)); o.ring(-1.91, .08, -.04)
    for s in (1, -1): w.tube(f'stalk{s}', [(-1.93, 2.2, .12*s), (-1.95, 2.9, .71*s)], [(0, .085), (1, .04)], si, seg=14); w.lathe(f'sight{s}', [(-.23, 0), (0, .18), (.23, 0)], au, org=(-1.95, 2.895, .71*s), n=4, seg=16, art=False)
    b = part(w, 'body', [11], bl, r=.1, corner=32, T=.27, art=False); ribs(b, [[(-1.55, 2.05), (-1.1, 2.05), (-1.02, 1.98)], [(-1.55, 1.68), (-.95, 1.68)]], .06, .04); b.line([(-.45, .9), (.1, .88), (.42, .6)], .05, .03, taper=.2)
    w.lathe('badge.rim', [(0, .36), (.05, .36), (.08, .33), (.05, .3), (.04, 0)], bk, axis='c', org=(.24, -.26, .25), seg=40, art=False).mirror('c'); yy = w.lathe('badge', [(0, .31), (.045, .3), (.065, .22), (.07, 0)], au, axis='c', org=(.24, -.26, .25), seg=40, art=False); ink = lacquer((.05, .04, .06), paint=0)
    x, y = .24+yy.rb*np.cos(yy.TH), -.26+yy.rb*np.sin(yy.TH); S = np.array([(.37, -.12), (.33, -.065), (.26, -.045), (.18, -.06), (.12, -.12), (.1, -.2), (.12, -.28), (.18, -.34), (.24, -.39), (.27, -.45), (.25, -.51), (.22, -.55)]); D = spline(S, [False]*len(S), .01, False)[0][:, :2]; W_ = np.interp(np.linspace(0, 1, len(D)), [0, .12, .4, .75, 1], [.02, .035, .042, .036, .01]); q = np.zeros(x.shape, bool)
    for (u, v), r in zip(D, W_): q |= (x-u)**2+(y-v)**2 < r*r
    q |= (x-.27)**2+(y+.22)**2 < .054**2; q |= (x-.155)**2+(y+.45)**2 < .034**2; yy.lower(q, .02, .015, mat=ink); yy.mirror('c')
    h = w.plate('housing', w.poly([(-.8, 1.32), (.5, 1.32), (.5, 2.5), (-.8, 2.5)], smooth=False), .52, bk, art=False); h.chamfer(.08); h.rim(.08, -.02); screws(w, 'hs', [(-.66, 1.46), (.37, 1.46)], .5, .055, si)
    t = w.lathe('tank', [(-1.05, 0), (-1.05, .6), (-.98, .68), (-.84, .7), (-.78, .66), (.48, .66), (.54, .7), (.68, .68), (.75, .6), (.75, 0)], gb, ctr=(3.08, 0), seg=48, art=False, scale=(1.08, .9)); t.paint((t.X < -.78) | (t.X > .5), bl); [t.ring(x, .07, .035, mat=si) for x in (-.79, .5)]; z = np.abs(np.abs(t.TH-np.pi/2) % np.pi); t.lower(np.abs(np.sin(t.TH*2-.6)) < .05, .012, .02, mat=wh)
    for k, x in enumerate((-.5, -.13, .22)): w.lathe(f'socket{k}', [(0, .15), (.05, .15), (.07, .12), (.02, .1)], wh, axis='c', org=(x, 2.37, .52), scale=(1, 2.5), seg=28, art=False).mirror('c'); w.gem(f'shell{k}', (x, 2.37, .53), .105, red, h=.1, rb=.3)
    w.lathe('rod', [(-1.7, .11), (-.72, .085)], si, ctr=(.8, 0), seg=16, art=False); trigger(w, [(-.6, 1.0), (-.62, .6), (-.76, .17)], si, .09); p = w.tube('stock', [(.4, 1.8, 0), (.95, 1.82, 0), (1.45, 2.1, 0), (2.06, 2.22, 0)], [(0, .4, .44), (.35, .39, .45), (.75, .44, .5), (.97, .43, .49), (1, .36, .42)], si, seg=34); [p.ring(x, .08, -.035, mat=bk) for x in (.35, 1.45)]

@weapon('c18w09')
def star_breaker(w):
    """Bright as a toy and twice as loud: red shell, navy grips, white flash hiders, a drum of silver screws, swept fins."""
    red = enamel((.68, .1, .08), rough=.22, metal=.15, sheen=.4, paint=.3); nv = enamel((.05, .14, .48), rough=.28, metal=.1, sheen=.3, paint=.3); wh = enamel((.82, .86, .88), rough=.22, metal=.4, paint=.2); si = silver((.8, .82, .85)); bk = HOLE; au = gold((1, .62, .08)); sky = enamel((.06, .22, .56), rough=.14, paint=0)
    for k, (a0, b0, r1) in enumerate(((-6.38, 1.31, .32), (-5.83, 2.07, .32))): z = tubes(w, f'muzzle{k}', [(a0, .38), (a0+1.24, .28), (a0+1.29, .2)], wh, b0, bore=.5, hole=.62); slots(z, 6, a0+.16, a0+1.0, .4, .1, round_=False); tubes(w, f'barrel{k}', [(a0+1.2, .16), (a0+2.0, .16)], si, b0)
    tubes(w, 'reducer', [(-4.58, .2), (-4.55, .28), (-3.96, .37), (-3.9, .3)], wh, 1.31, seg=28); f = part(w, 'front', [5], nv, r=.08, corner=30, T=.4); ribs(f, [[(-3.75, b), (-3.15, b)] for b in (2.1, 1.88, 1.66)], .1, .055); ribs(f, [[(x, 1.3), (x-.02, .95)] for x in (-3.72, -3.5, -3.28)], .09, .05)
    b = part(w, 'body', [9], red, r=.09, corner=28, T=.36); n = p_ = b.sdf(w_poly(b, [(-1.98, 2.32), (-1.72, 1.7), (-.62, 1.7), (-.58, 2.32)])) > 0; b.lower(n, -.03, .04, mat=wh); ribs(b, [[(-1.6, 2.12), (-.85, 2.12)], [(-1.5, 1.9), (-.85, 1.9)]], .08, .04); b.line([(.22, 1.42), (.55, 1.62), (.86, 1.5), (.6, 1.2), (.22, 1.42)], .05, .03, smooth=False); b.line([(-2.75, .98), (-1.9, .78), (-1.25, .66), (-.6, .98)], .06, .03); screws(w, 'bs', [(-.35, 1.9), (-2.7, 2.1), (-.35, 1.2)], .34, .06, si)
    w.lathe('emblem.rim', [(0, .5), (.07, .5), (.1, .46), (.07, .41), (.05, 0)], si, axis='c', org=(-2.28, 1.56, .33), seg=44, art=False).mirror('c'); w.lathe('emblem', [(0, .43), (.078, .42), (.082, 0)], sky, axis='c', org=(-2.28, 1.56, .33), seg=44, art=False).mirror('c')
    for j, q in enumerate(([(-.28, -.22), (-.02, -.28), (.02, .02), (.1, .12), (-.1, .08), (-.14, .28), (-.2, .08), (-.34, .02)], [(.04, -.18), (.24, .24), (.12, .02), (.06, .1)], [(.1, -.2), (.34, .0), (.26, .02), (.16, -.06)])): s_ = w.plate(f'bird{j}', w.poly([(-2.28+x, 1.56+y) for x, y in q], corner=50), .035, au, c0=.405, one=True, art=False); s_.round(.02); s_.mirror('c')
    g = part(w, 'foregrip', [6], nv, r=.08, corner=30, T=.33, b=(None, .62)); ribs(g, [[(-2.68, .4-.27*k), (-2.3, .4-.27*k)] for k in range(5)], .11, .055); w.lathe('foregrip.cap', [(.55, .28), (.58, .34), (.66, .34), (.98, .17), (1.05, .14)], wh, axis='b', org=(-2.45, 0, 0), n=4, phase=math.pi/4, seg=20, art=False)
    part(w, 'guard', [7], red, r=.05, corner=28, T=.2); w.tube('trigger', [(-.6, 1.0, 0), (-.6, .65, 0), (-.53, .3, 0)], [(0, .12, .09), (.6, .08, .07), (1, .01)], wh, seg=14)
    h = part(w, 'grip', [10], nv, r=.11, corner=30, T=.41, b=(-1.0, None)); ribs(h, [[(.0+.02*k, .72-.31*k), (.5+.02*k, .72-.31*k)] for k in range(5)], .14, .06); h.line([(-.2, 1.0), (.4, 1.0), (.66, .6), (.75, -.5), (1.0, -.9)], .04, .02); part(w, 'grip.foot', [10], wh, r=.05, corner=28, T=.43, b=(None, -.97))
    for k in (11, 12): q = part(w, f'fin{k}', [k], nv, r=.05, corner=28, T=lambda a, b, k=k: np.interp(a, [0, 2.2], [.24, .06]) if k == 11 else np.interp(a, [.9, 2.45], [.24, .05])); q.rim(.1, .035)
    w.lathe('drum.foot', [(2.2, .3), (2.28, .4), (2.66, .84), (2.72, .86)], wh, axis='b', org=(-1.3, 0, 0), n=8, phase=math.pi/8, seg=40, art=False); d = w.lathe('drum', [(2.69, 0), (2.69, 1.3), (2.72, 1.39), (2.82, 1.4), (2.84, 1.36), (3.4, 1.36), (3.42, 1.4), (3.54, 1.39), (3.59, 1.3), (3.56, 1.1), (3.52, 1.05), (3.52, 0)], wh, axis='b', org=(-1.3, 0, 0), seg=64, art=False); d.paint((d.X > 2.83) & (d.X < 3.41) & (d.rb > 1.2), red); t = (np.abs(d.rb) < 1.0) & (d.X > 3.3); d.h -= .035*(np.abs(np.sin(d.rb*np.cos(d.TH+.7)*3.2)) < .35)*t
    for k in range(8):
        t = (k+.5)*math.pi/4; n_ = np.array([math.cos(t), 0, math.sin(t)]); u = np.array([-math.sin(t), 0, math.cos(t)]); M = np.eye(4); M[:3, 0], M[:3, 1], M[:3, 2], M[:3, 3] = u, [0, 1, 0], np.cross(u, [0, 1, 0]), np.array([-1.3, 3.12, 0])
        if M[:3, 2] @ n_ < 0: M[:3, 0] = -u; M[:3, 2] = np.cross(-u, [0, 1, 0])
        M[:3, 3] = np.array([-1.3, 3.12, 0])+n_*1.33; s_ = w.lathe(f'screw{k}', [(0, .2), (.06, .2), (.11, .14), (.12, 0)], si, axis='c', seg=24, art=False); y = s_.rb*np.sin(s_.TH+.5+k); s_.h -= np.where(np.abs(y) < .035, .06, 0); s_.paint(np.abs(y) < .03, bk); s_.place(M)

@weapon('c18w10', drop=(18, 19))
def supernova(w):
    """A caged star: gold hoops cut with the old triangles, a sapphire clamp, a four-pointed star where the muzzle should be."""
    au = gold((1., .84, .5), grain=None, low=.02, paint=0, metal=.85); bl = enamel((.12, .52, .74), rough=.2, metal=.2, sheen=.4, paint=.25); bk = enamel((.03, .03, .035), rough=.3, paint=0); si = steel((.62, .63, .65), paint=0, rough=.28); tp = silver((.85, .88, .9)); red = enamel((.4, .03, .05), rough=.15, paint=0)
    w.lathe('star.body', [(-5.73, .18), (-5.5, .4), (-5.26, .46), (-5.02, .4), (-4.79, .2), (-4.3, .26), (-4.28, .2)], au, ctr=(2.02, 0), n=8, phase=math.pi/8, seg=40, art=False)
    S = [((-5.45, 2.02, 0), (-6.48, 2.02, 0)), ((-5.26, 2.25, 0), (-5.26, 2.98, 0)), ((-5.26, 1.78, 0), (-5.26, 1.05, 0)), ((-5.26, 2.02, .23), (-5.26, 2.02, .96)), ((-5.26, 2.02, -.23), (-5.26, 2.02, -.96))]
    for k, (p, q) in enumerate(S): w.tube(f'ray{k}', [p, q], [(0, .24), (.2, .2), (1, .004)], au, n=4, smooth=False, seg=20, art=False)
    for k in range(4): t = math.pi/4+k*math.pi/2; w.lathe(f'stone{k}', [(0, .12), (.05, .1), (.11, 0)], gem((1, .7, .1), glow=.5), axis='c', org=(0, 0, 0), n=4, seg=12, art=False).place(np.array([[1, 0, 0, -5.26], [0, math.cos(t), math.sin(t), 2.02+.43*math.sin(t)], [0, -math.sin(t), math.cos(t), .43*math.cos(t)], [0, 0, 0, 1.]]))
    c = w.lathe('cone', [(-4.53, .24), (-4.52, .4), (-4.46, .44), (-4.14, .66), (-4.08, .68), (-4.02, .66), (-3.86, .34), (-3.8, .32), (-3.66, .42), (-3.2, .42), (-3.18, .34)], bl, ctr=(2.02, 0), seg=44, art=False); [c.ring(x, .06, .03, mat=tp) for x in (-4.08, -3.64, -3.24)]; c.ring(-3.44, .05, .025, mat=tp)
    O0 = np.array([-1.85, 2.04]); arc = lambda t, r=1.65: (O0[0]+r*math.cos(t), O0[1]+r*math.sin(t)*1.0, 0.)
    T0, T1 = math.radians(176), math.radians(-46); h = w.tube('hoop', [arc(t) for t in np.linspace(T0, T1, 29)], (.215, .215), au, n=0, pw=3.2, seg=28, art=False); h_a = h.X; L = h.X.max(); z = h.TH; e = np.sin(z)
    side = np.abs(e) > .72; u = h.X/L*13; c_ = h.rb*np.cos(z); f = (u % 1)-.5; big = np.floor(u) % 2 < 1; out = (c_+.07)/.2; h.lower(np.abs((u % 1)-.5) > .485, .02, .012, mat=bk); tri = side & (out > 0) & (out < 1) & np.where(big, np.abs(f) < .2*(1-out), (np.abs(f) < .13*(1-out)) | (np.abs(np.abs(f)-.27) < .09*(1-out*1.7))); h.lower(tri, .035, .02, mat=bk); h.lower(side & (np.abs(np.abs(c_)-.125) < .012), .02, .012, mat=bk)
    q = w.plate('clamp', w.trace(w.mask(piece=[10]), corner=28), .29, bl, art=True); q.round(.06); k = q.tidy(q.dark(38, 1.2), .05) & (q.d > .06); q.lower(k, .06, .03, mat=bk); q.paint(q.edges(lambda a, b, na, nb: np.abs(na*.9-nb*.42) > .6) < .07, tp)
    R = w.ps[15]['abc']; o = R.mean(0); v = np.linalg.svd(R-o)[2]; n_ = v[2]; rr = np.linalg.norm(R-o, axis=1); r_ = (rr.max()+rr.min())/2; o2 = np.array([-1.86, 2.02, 0]); y1 = v[0]; y2 = np.cross(n_, y1); g = w.tube('hoop2', [tuple(o2+r_*(y1*math.cos(t)+y2*math.sin(t))) for t in np.linspace(0, 2*math.pi, 45)], (.21, .21), au, pw=3.2, seg=26, art=False); c2 = g.rb*np.cos(g.TH); [g.lower((np.abs(g.rb*np.cos(g.TH+f)-s*.12) < .013), .02, .012, mat=bk) for f in (0, np.pi/2) for s in (1, -1)]
    for s in (1, -1):
        b0 = 2.63 if s > 0 else 1.40; w.lathe(f'bolt{s}', [(1.0, .12), (1.36, .12)], si, axis='c', org=(-1.86, b0, 0), seg=18, art=False, scale=(1, 1)).wrap(.07, .02, kind='ring', gap=.3, over=0) if s > 0 else w.lathe(f'bolt{s}', [(-1.36, .12), (-1.0, .12)], si, axis='c', org=(-1.86, b0, 0), seg=18, art=False).wrap(.07, .02, kind='ring', gap=.3, over=0)
        pr = [(1.32, .2), (1.33, .31), (1.38, .34), (1.76, .34), (1.82, .28), (1.83, 0)]; w.lathe(f'nut{s}', pr if s > 0 else [(-x, r) for x, r in pr][::-1], si, axis='c', org=(-1.86, 2.75 if s > 0 else 1.28, 0), n=6, seg=24, art=False)
    g = part(w, 'grip', [12], bl, r=.09, corner=28, T=.28, sig=.05); ax = g.near((225, 170, 60), 64, clean=.06) & ((g.B < -.84) | (g.A+g.B*.0 < .42) & (g.B > .25)); g.lower(ax, -.025, .03, mat=au); fl = (np.array([.37, -.24])); w.lathe('badge.rim', [(0, .41), (.05, .41), (.08, .38), (.05, .34), (.04, 0)], tp, axis='c', org=(*fl, .27), seg=44, art=False).mirror('c'); w.lathe('badge', [(0, .34), (.06, .33), (.065, 0)], red, axis='c', org=(*fl, .27), seg=40, art=False).mirror('c')
    for k in range(8): t = k*math.pi/4; w.plate(f'petal{k}', w.poly(lens(fl[0]+.1*math.cos(t), fl[1]+.1*math.sin(t), fl[0]+.3*math.cos(t), fl[1]+.3*math.sin(t), .055), corner=60, step=.03), .02, au, c0=.335, one=True, art=False).mirror('c')
    w.gem('heart', (*fl, .33), .06, au, h=.04); w.tube('trigger', [(-.6, 1.2, 0), (-.78, .65, 0), (-.9, .05, 0)], [(0, .14, .08), (.5, .09, .07), (1, .01)], si, seg=14)

@weapon('c18w11')
def snail(w):
    """A sea-snail turned pistol: lilac horn with gold whorls, rose shell, scallop cheeks, a lily for a hammer."""
    li = enamel((.5, .38, .7), hue=1., paint=.95, rough=.26, sheen=.4); pk = enamel((.8, .4, .5), hue=1., paint=.95, rough=.24, sheen=.5); sc = enamel((.85, .42, .14), hue=1., paint=.95, rough=.28, sheen=.4); gr = enamel((.07, .16, .5), hue=1., paint=1., rough=.26, sheen=.3); pl = plant((.25, .5, .2), hue=.9, paint=.9); fl = feather((.5, .24, .68), hue=1., paint=.95, rough=.4); mg_ = gem((.8, .05, .45), glow=.25)
    h = w.organic('horn', lambda k, a, b, c: k == 0, li, relief=.06, sub=2, crease=56); y = h.near((225, 190, 60), 62, clean=.03); h.lower(y, -.05, .05, mat=gold((.96, .74, .2)))
    s = w.organic('shell', lambda k, a, b, c: k == 1, pk, relief=.06, sub=2, crease=56); w.organic('scallop', lambda k, a, b, c: k in (3, 4), sc, relief=.08, sub=2, crease=60); w.organic('trigger', lambda k, a, b, c: k == 2, mg_, relief=0, sub=2, crease=70)
    g = w.organic('grip', lambda k, a, b, c: k == 5, gr, relief=.05, sub=2, crease=50); q = g.near((90, 200, 205), 58, clean=.04); g.lower(q, .03, .04, mat=gem((.35, .8, .8), glow=.12, hue=1., paint=1.)); y = g.near((225, 175, 60), 40, clean=.05); g.lower(y, -.02, .04, mat=gold((.95, .74, .24)))
    w.organic('ammonite', lambda k, a, b, c: k in (7, 8), shell(), relief=.07, sub=2, crease=60); f = w.organic('lily', lambda k, a, b, c: k in (6, 9), fl, relief=.06, sub=2, crease=60); f.paint(f.near((90, 150, 60), 60, clean=.04), pl)
def shell(): return bone((.85, .72, .5), hue=1., paint=.95, rough=.28, sheen=.4)

@weapon('c18w12')
def swallow(w):
    """A leather bazooka: stitched hide over a steel tube, belted with red, brass screws, walnut grip, buckles at both ends."""
    hd = leather((.24, .12, .075), paint=.5, rough=.5, gk=.9, low=.06); dk = leather((.25, .12, .08), paint=.4, rough=.48); rd = leather((.42, .1, .075), paint=.4, rough=.46); br = gold((.85, .6, .2)); st = steel((.48, .47, .44), paint=.2, rough=.38); ol = enamel((.3, .29, .17), metal=.5, rough=.42, paint=.4); wd = wood((.48, .29, .1), paint=.4, rough=.36); th = cord((.5, .36, .2), paint=0)
    z = tubes(w, 'muzzle', [(-6.57, .39), (-5.2, .37), (-4.4, .39)], hd, 1.765, bore=.9, hole=.82, seg=36); z.ring(-6.48, .12, .03, mat=dk)
    for k, x in enumerate((-6.0, -5.45)): t = np.arctan2(np.sin(z.TH), np.cos(z.TH)); m = np.zeros(z.X.shape, bool); [m.__ior__((z.X-x)**2+((((z.TH-q+np.pi) % (2*np.pi))-np.pi)*.38)**2 < .13**2) for q in (0, np.pi/2, np.pi, 1.5*np.pi)]; z.lower(m, .07, .03, mat=HOLE)
    w.lathe('liner', [(-6.45, .3), (-6.4, .33), (-4.5, .33)], iron((.1, .09, .085), paint=0), ctr=(1.765, 0), seg=28, art=False)
    b = tubes(w, 'tube', [(-3.8, .56), (1.2, .56)], hd, 1.64, seg=44, scale=(1.06, .92), fine=.07); sm_ = np.abs(b.TH-np.pi*1.5); b.ring(-3.55, .05, -.02); b.ring(.95, .05, -.02)
    for x in (-3.42, .85): b.paint((np.abs(b.X-x) < .02) & (np.sin(b.TH*30) > 0), th)
    for nm, a0, a1, r, m in (('collar', -4.46, -3.69, .81, dk), ('collar2', 1.11, 1.54, .71, dk)): q = tubes(w, nm, [(a0, r*.55), (a0, r*.93), (a0+.07, r), (a1-.07, r), (a1, r*.93), (a1, r*.55)], m, 1.61, seg=48, n=0); [q.ring(x, .05, -.025) for x in (a0+.15, a1-.15)]; [q.paint((np.abs(q.X-x) < .02) & (np.sin(q.TH*34) > 0), th) for x in (a0+.22, a1-.22)]
    rl = w.plate('rail', w.poly([(-3.7, 1.0), (1.1, 1.0), (1.1, 1.26), (-3.7, 1.26)], smooth=False), .2, st, art=False); rl.chamfer(.05); w.rivets('rivets', [(x, 1.13) for x in (-3.25, -1.17, -.38, -.02, .7)], .055, br, h=.05, c=.2)
    m = part(w, 'magazine', [4], dk, r=.07, corner=28, T=.21); ribs(m, [[(-2.9, .4-.29*k), (-2.5, .4-.29*k)] for k in range(7)], .12, .055); m.line([(-2.36, .55), (-2.3, -1.4)], .04, .02); k = w.lathe('belt', [(.62, .4), (.64, .5), (.7, .52), (1.5, .52), (1.58, .5), (1.6, .42)], rd, axis='b', org=(-2.56, 0, 0), n=4, phase=math.pi/4, pw=3, seg=32, art=False, scale=(1.25, .62)); k.ring(.8, .05, -.02); k.ring(1.42, .05, -.02)
    for s in (1, -1): q = w.plate(f'strap{s}', w.poly([(-2.82, .95), (-2.66, .77), (-1.9, 1.5), (-1.92, 1.64), (-2.05, 1.76), (-2.82, 1.08)], corner=36), .05, st, c0=.55*s, art=False); q.round(.035)
    screws(w, 'ss', [(-2.65, .97), (-2.07, 1.56)], .58, .085, br); g = part(w, 'grip', [9], dk, r=.06, corner=28, T=.18); p = w.plate('scales', w.poly([(-.32, .88), (.36, .92), (.42, .8), (.82, -.68), (.74, -.8), (.14, -.86), (.04, -.78)], corner=44), .25, wd, art=True); p.round(.1); screws(w, 'gs', [(.08, .72), (.43, -.42)], .23, .1, br); trigger(w, [(-1.06, 1.02), (-.98, .7), (-1.18, .3)], st, .1)
    h = w.lathe('clasp', [(-.2, .5), (-.18, .6), (.18, .6), (.2, .5)], ol, org=(.53, 1.64, 0), seg=44, art=False, scale=(1.06, .92)); h.place(np.array([[1, -.06, 0, .1], [.06, 1, 0, -.02], [0, 0, 1, 0], [0, 0, 0, 1.]])); screws(w, 'cs', [(.5, 1.78)], .52, .09, br)
    def buckle(nm, at, ry, rz, flat):
        f = lambda u, v: (at[0]+u, at[1]+(0 if flat else v), v if flat else 0.); P = [f(-ry, -rz), f(ry, -rz), f(ry, rz), f(-ry, rz), f(-ry, -rz)]; Q = []
        for i in range(4): p0, p1 = np.array(P[i]), np.array(P[i+1]); Q += [tuple(p0+(p1-p0)*t) for t in (.06, .5, .94)]
        w.tube(nm, Q+[Q[0]], (.05, .05), br, seg=12)
    part(w, 'tab0', [0], dk, r=.03, T=.09); buckle('buckle0', (-5.85, 2.32), .3, .17, True); w.tube('tongue0', [(-6.1, 2.4, 0), (-5.5, 2.26, 0)], (.035, .03), br, seg=10); part(w, 'tab1', [12], dk, r=.03, T=.09); buckle('buckle1', (2.2, 1.45), .15, .3, False); w.tube('tongue1', [(1.7, 1.53, 0), (2.3, 1.5, 0)], (.035, .03), br, seg=10)
