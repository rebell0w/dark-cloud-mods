"""Ruby's rings and armlets, drawn ten times their size: hoops about the c axis, stones and plates set round them."""
from common import *
W, weapon = registry()
BIG = dict(scale=10.)
def band(w, name, ri, ro, h, mat, r=.3, **k):
    """A closed hoop: hole ri, outside ro, half height h, its corners rounded by r."""
    q = lambda x, y, t0: [(x+r*math.cos(t), y+r*math.sin(t)) for t in np.linspace(t0, t0-math.pi/2, 5)]
    pts = [(0, ri), *q(-h+r, ri+r, 1.5*math.pi), *q(-h+r, ro-r, math.pi), *q(h-r, ro-r, math.pi/2), *q(h-r, ri+r, 0), (0, ri)]
    return w.lathe(name, pts, mat, **{'axis': 'c', 'seg': 56, 'art': 'near', **k})
def around(t, R, c=0.):
    """Stands something drawn facing c on the outside of a hoop, at angle t."""
    M = np.eye(4); M[:3, 0] = [-math.sin(t), math.cos(t), 0]; M[:3, 1] = [0, 0, 1]; M[:3, 2] = [math.cos(t), math.sin(t), 0]; M[:3, 3] = [R*math.cos(t), R*math.sin(t), c]; return M
def hoop(w, k, mat, name, **kw):
    """A round wire hoop lying where piece k lies."""
    P = w.ps[k]['abc']; c = P.mean(0); n = np.linalg.svd(P-c)[2][2]; d = np.linalg.norm(P-c, axis=1); r, t = (d.max()+d.min())/2, (d.max()-d.min())/2; u = np.linalg.svd(P-c)[2][0]; v = np.cross(n, u)
    at = lambda q, g=1.: tuple(c+g*r*(u*math.cos(q)+v*math.sin(q))); p = w.tube(name, [at(q) for q in np.linspace(0, 2*math.pi, 41)], [(0, t), (1, t)], mat, seg=16, **kw); return p, at, t, (c, u, v)

def gold_ring(w, au, red, em, am, broken=False):
    R = 5.0; h = band(w, 'band', 3.36, R, 2.32, au, r=.28); out = h.rb > R-.1; n = 8; s = h.TH/(2*np.pi)*n; off = math.radians(-31)/(2*np.pi)*n; s = (s-off+.5); k = np.floor(s).astype(int) % n; u = (s % 1-.5)*2*np.pi*R/n; c = h.X
    half = np.where(k % 2 == 0, 1.92-.16*np.abs(c)-.11*c*c, 1.86-.5*np.abs(c)); pan = out & (np.abs(c) < 2.0) & (np.abs(u) > half); h.lower(pan, .16, .08, mat=red); h.lower(out & (np.abs(np.abs(c)-2.12) < .035), .06, .04)
    for e in range(n):
        t = math.radians(-31)+e*2*math.pi/n
        if e % 2 == 0:
            b = w.plate(f'frame{e}', w.poly([(-.98, -1.5), (.98, -1.5), (.98, 1.5), (-.98, 1.5)], smooth=False), .16, au, art=False, one=True); b.round(.1); b.place(around(t, R-.06)); g = w.lathe(f'emerald{e}', [(0, 1.06), (.1, 1.06), (.36, .74), (.36, 0)], em, axis='c', n=4, phase=math.pi/4, seg=16, scale=(1, 1.56), art=False); g.place(around(t, R+.07))
        elif not (broken and e in (3, 7)):
            w.rivets(f'seat{e}', [(0, 0, -.06)], .56, au, h=.2, both=False).place(around(t, R)); w.gem(f'amethyst{e}', (0, 0, .08), .4, am, h=.3, both=False).place(around(t, R))
        else: w.rivets(f'socket{e}', [(0, 0, -.12)], .5, gold((.3, .2, .08), rough=.6), h=.14, both=False).place(around(t, R))
    return h, u, c, out
@weapon('c05w01', **BIG)
def ring(w):
    """A broad gold band, red enamel behind pointed gold shields, emerald and amethyst by turns."""
    gold_ring(w, gold((1, .68, .16), grain=None, low=.02, paint=0), enamel((.68, .17, .03), rough=.16, sheen=.4), gem((.02, .58, .32), glow=.14), gem((.22, .08, .7), glow=.2))
@weapon('c05w00', **BIG)
def ring_broken(w):
    """The same ring worn out: gold gone dull, enamel chalky, two stones lost, the band cracked through."""
    h, u, c, out = gold_ring(w, oldgold((.68, .48, .2), rough=.46, grain=None, low=.05, spot=.1, worn=.6, paint=0), enamel((.42, .2, .12), rough=.55), gem((.12, .38, .3), glow=.03, rough=.25), gem((.2, .12, .42), glow=.05, rough=.2), True)
    dk = iron((.13, .1, .06), rough=.8, paint=0); th = (h.TH+np.pi) % (2*np.pi)-np.pi
    for t0, amp, wd, lo in ((-.93, .09, .035, -9), (2.72, .06, .022, -9), (.5, .07, .02, .4)): z = t0+amp*np.sin(h.X*2.6+t0)+amp*.5*np.sin(h.X*7.1); h.lower((np.abs(th-z) < wd*np.clip(1.3-.2*np.abs(h.X), .3, 1.3)) & (h.X > lo), .55, .1, mat=dk)
    h.h -= .09*np.clip(np.sin(h.TH*5+.7)*np.cos(h.X*1.7+h.TH*2)-.55, 0, 1)*out

@weapon('c05w02', **BIG)
def bandits_ring(w):
    """Two hoops linked, one silver and one gold, with a thief's red scarf knotted where they cross."""
    si = silver((.86, .86, .86), spot=0, grain=None, low=.02, paint=0); au = gold((1, .78, .2), grain=None, low=.02, paint=0); red = cloth((.62, .07, .08), paint=.3); hoop(w, 2, si, 'silver'); hoop(w, 3, au, 'gold')
    w.organic('scarf', lambda k, a, b, c: k in (0, 1), red, relief=.05, sub=2, crease=70, inflate=.05)
    _, at, t, (o, u, v) = hoop(w, 2, si, 'core'); w.pieces.pop(); root = w.ps[0]['abc'][np.argmin(w.ps[0]['abc'][:, 1])]-o; q0 = math.atan2(root @ v, root @ u); knot = w.tube('knot', [at(q) for q in np.linspace(q0-.19, q0+.19, 9)], [(0, t*1.02), (.08, t*1.2), (.92, t*1.2), (1, t*1.02)], cloth((.5, .05, .06), paint=0), seg=22); knot.wrap(.36, .12, kind='spiral', gap=.12, over=.3, under=cloth((.12, .01, .01)))

@weapon('c05w03', **BIG)
def crystal_ring(w):
    """Cut from one block of ice-blue crystal: a faceted hoop growing into a crown of three points."""
    cr = gem((.1, .5, .92), glow=.22, rough=.07, hue=1., paint=1.)
    b = w.lathe('band', [(0, 3.3), (-1.0, 3.35), (-1.3, 3.9), (-.7, 4.5), (0, 4.75), (.7, 4.5), (1.3, 3.9), (1.0, 3.35), (0, 3.3)], cr, axis='c', n=11, seg=44, art='near')
    for nm, p0, p1, r in (('crown', (3.2, 0), (8.6, 0), 1.75), ('left', (2.7, 2.6), (6.15, 4.35), 1.3), ('right', (2.7, -2.6), (6.15, -4.35), 1.3)):
        w.tube(nm, [(*p0, 0), (*p1, 0)], [(0, r*.7, r*.75), (.42, r, r*1.02), (.6, r*.82, r*.84), (1, 0)], cr, n=6, smooth=False, seg=24, art='near')
    for q in w.pieces: q.lower(q.near((185, 225, 235), 40, clean=.1), -.06, .12)

@weapon('c05w04', **BIG)
def platinum_ring(w):
    """Heavy brushed platinum swelling to a pearl the colour of cream, black onyx at either side, all in gold collars."""
    pt = silver((.84, .84, .83), rough=.26, paint=0, grain=None, metal=.9); au = gold((.95, .78, .2)); pe = enamel((.88, .87, .56), rough=.08, sheen=.9, paint=.2, cavk=0); on = gem((.035, .035, .04), glow=0, rough=.05)
    h = band(w, 'band', 3.38, 4.75, 2.35, pt, r=.6, seg=64); f = np.interp(np.cos(h.TH), [-1, -.6, 0, .65, .9, 1], [.36, .45, .64, .95, 1, .92]); h.X = h.X*f; h.rb = h.rb*np.interp(np.cos(h.TH), [-1, 0, 1], [.95, 1.02, 1.1])**np.clip((h.rb-3.4)/1.3, 0, 1); h.rc = h.rb
    def stone(nm, t, R, r, dome, mat, high):
        M = around(t, R); w.lathe(nm+'.collar', [(-.5, r*.9), (-.45, r*1.12), (-.1, r*1.16), (.12, r*1.14), (.24, r*1.04), (.2, r*.94)], au, axis='c', seg=34, art=False).place(M); g = w.lathe(nm, [(-.1, r*.97), (.1, r*1.0), *[(dome*math.sin(q)+.1, r*math.cos(q)) for q in np.linspace(.12, math.pi/2, 10)]], mat, axis='c', seg=34, smooth=True, art=False); g.place(M)
        for e in range(high): q = (e+.5)*2*math.pi/high; w.rivets(f'{nm}.claw{e}', [(r*1.06*math.cos(q), r*1.06*math.sin(q), .16)], .2, au, h=.22, both=False).place(M)
    stone('pearl', 0., 5.2, 1.52, 1.75, pe, 6); stone('onyxA', math.radians(30), 4.72, .9, .72, on, 4); stone('onyxB', math.radians(-30), 4.72, .9, .72, on, 4)

@weapon('c05w05', **BIG)
def goddess(w):
    """A goddess carved in pale marble, her hair lapis folded with ivory that closes round the finger, gold leaves on her brow."""
    mb = stone((.74, .73, .62), paint=.7, hue=.3, rough=.42, gk=.35, sheen=.3, edge=(.92, .91, .82)); o = w.organic('goddess', lambda k, a, b, c: True, mb, relief=.17, sub=2, crease=46, soft=2.2)
    o.paint(o.near((40, 105, 190), 62, clean=.08), enamel((.06, .28, .68), hue=.5, paint=.9, rough=.2)); o.paint(o.near((15, 35, 110), 46, clean=.08), enamel((.04, .1, .4), hue=.5, paint=.6, rough=.25)); g = o.near((225, 175, 20), 60, clean=.03); o.lower(g, -.1, .06, mat=gold((1, .78, .16)))

@weapon('c05w06', **BIG)
def fairys_ring(w):
    """A little folk charm: painted cord-bound hoop, three sea-green turquoise pebbles, blue jay feathers at the sides."""
    P = [(4.15*math.cos(t), 4.75*math.sin(t), 0) for t in np.linspace(-.02, 2*math.pi-.02, 49)]; h = w.tube('hoop', P, [(0, .42, .5), (1, .42, .5)], wood((.2, .15, .05), hue=1., paint=.9, rough=.4), seg=20, art='near')
    h.paint(h.near((215, 45, 25), 66, clean=.05), cord((.7, .1, .05), paint=.2)); g = h.near((45, 165, 130), 60, clean=.03); h.lower(g, -.06, .05, mat=cord((.1, .55, .42), paint=.2)); h.ring(0, .1, .02); tq = stone((.48, .86, .8), paint=.6, rough=.22, gk=.3, sheen=.5, edge=(.8, 1, .95), cav=(.25, .5, .46), cavk=.3)
    w.organic('pebbles', lambda k, a, b, c: k in (5, 6, 7), tq, relief=.0, sub=3, crease=89); fe = feather((.2, .33, .82), hue=.5, paint=.8, cav=(.03, .06, .3)); w.organic('feathers', lambda k, a, b, c: k in (1, 2, 3, 4), fe, relief=.07, sub=2, crease=60, inflate=.03)
    for s in (1, -1):
        for t in (46, 60, 18.5): q = math.radians(t*s); c = np.array([4.15*math.cos(q), 4.75*math.sin(q), 0]); w.tube(f'bind{t}{s}', [tuple(np.array([4.15*math.cos(q+d), 4.75*math.sin(q+d), 0])) for d in (-.045, 0, .045)], [(0, .5, .58), (1, .5, .58)], cord((.16, .1, .05), paint=0), seg=18).wrap(.13, .07, kind='ring', gap=.1, over=0)

@weapon('c05w07', **BIG)
def destruction(w):
    """Storm-blue iron drawn up in horns, old war signs cut deep into it and burning red."""
    o = w.organic('ring', lambda k, a, b, c: True, dyed((.33, .52, .62), rough=.3, hue=.5, paint=.7, metal=.7), relief=.05, sub=2, crease=34, inflate=.04); r = o.tidy(o.near((135, 5, 5), 92), .05); o.lower(r, .1, .05, mat=gem((.8, .02, .02), glow=.45, rough=.15))

@weapon('c05w08', **BIG)
def satans_ring(w):
    """A devil curled round the finger: wine-red hide between gold rims, a horned skull gripping a blood stone."""
    sk = hide((.36, .04, .16), hue=.9, paint=.9, rough=.28, sheen=.3); o = w.organic('devil', lambda k, a, b, c: True, sk, relief=.12, sub=2, crease=44)
    o.paint(o.near((170, 135, 45), 50, clean=.1), gold((.88, .66, .16), hue=.3, grain=None, low=.02)); o.paint(o.near((190, 185, 170), 50, clean=.1), bone((.82, .79, .7), hue=.3, paint=.8)); e = o.near((140, 145, 60), 34, clean=.04) & ~o.near((170, 135, 45), 30); o.paint(e, gem((.45, .6, .1), glow=.35)); o.paint(o.near((235, 150, 25), 50, clean=.03) | o.near((250, 245, 235), 24, clean=.02) & (o.near((235, 150, 25), 90)), gem((1, .6, .08), glow=.5))

@weapon('c05w09', **BIG)
def athena(w):
    """Athena's wings beaten in warm gold, the long feathers closing round the arm, her ivory face at the meeting of them."""
    au = gold((.9, .64, .28), hue=.6, paint=.9, rough=.3, gk=.4, low=.03, edge=(1, .9, .68), cav=(.55, .32, .12)); w.organic('wings', lambda k, a, b, c: k == 0, au, relief=.05, sub=2, crease=44, soft=3.); f = w.organic('face', lambda k, a, b, c: k == 1, bone((.95, .78, .62), hue=.9, paint=.9, rough=.35, gk=.4), relief=.08, sub=2, crease=50); f.paint(f.near((20, 60, 120), 70, clean=.015), gem((.05, .25, .6), glow=.2))

def mobius(w, me, orb, sa, sb):
    """Two hoops twisted through one another, each running past the other's end; an orb in a six-sided seat above and below, a stone either side."""
    w.organic('hoops', lambda k, a, b, c: k in (1, 4), me, relief=.0, sub=3, crease=89)
    for s in (1, -1):
        M = np.array([[1, 0, 0, 0], [0, 0, s, s*4.85], [0, -1, 0, 0], [0, 0, 0, 1.]]) if s > 0 else np.array([[1, 0, 0, 0], [0, 0, -1, -4.85], [0, 1, 0, 0], [0, 0, 0, 1.]])
        w.lathe(f'seat{s}', [(0, 0), (0, 1.5), (.1, 1.66), (.5, 1.66), (.96, 1.4), (1.02, 1.28), (1.02, 1.12), (.86, 1.02), (.8, 0)], me, axis='c', n=6, seg=36, art=False).place(M); w.lathe(f'rim{s}', [(.9, 1.0), (1.12, 1.02), (1.16, 1.1), (1.08, 1.2), (.9, 1.2)], me, axis='c', seg=36, art=False).place(M)
        w.gem(f'orb{s}', (0, 0, .92), 1.02, orb, h=.5, both=False).place(M)
    for k, g in ((0, sa), (5, sb)): w.organic(f'stone{k}', lambda j, a, b, c, k=k: j == k, g, relief=0., sub=1, crease=14)
@weapon('c05w10', **BIG)
def mobius_ring(w): mobius(w, gold((1, .83, .42), grain=None, low=.02, paint=0), gem((.02, .34, .42), glow=.25), gem((.1, .26, .52), glow=.2), gem((.62, .12, .03), glow=.25))
@weapon('c05w14', **BIG)
def secret_armlet(w): mobius(w, silver((.78, .76, .95), grain=None, low=.02, paint=0, cav=(.3, .26, .52)), gem((.72, .12, .68), glow=.4), gem((.04, .56, .4), glow=.25), gem((.72, .64, .04), glow=.25))

@weapon('c05w12', **BIG)
def pocklekul(w):
    """A grinning imp in a yellow hat, tongue out, ears wide, riding a green lacquered hoop with gold bands."""
    b = w.lathe('hoop', [(0, 4.1), (-.7, 4.2), (-.88, 4.6), (-.7, 5.02), (0, 5.12), (.7, 5.02), (.88, 4.6), (.7, 4.2), (0, 4.1)], enamel((.06, .28, .06), rough=.22, sheen=.1, paint=.3), axis='b', smooth=True, seg=56, art='near'); g = b.tidy(b.near((225, 185, 95), 78), .08); b.lower(g, -.09, .06, mat=gold((.95, .78, .34)))
    o = w.organic('imp', lambda k, a, b, c: k == 1, hide((.34, .4, .64), hue=1., paint=.9, rough=.42, sheen=.3), relief=.12, sub=2, crease=50, soft=2.2)
    o.paint(o.near((185, 170, 65), 60, clean=.1), cloth((.74, .68, .26), hue=.4, paint=.9)); o.paint(o.near((165, 60, 50), 52, clean=.06) | o.near((110, 10, 5), 44, clean=.05), hide((.66, .16, .12), hue=.8, paint=.9, rough=.18, sheen=.4)); o.paint(o.near((225, 205, 170), 34, clean=.03), bone((.95, .9, .75), rough=.25)); o.paint(o.near((165, 85, 205), 60, clean=.03), feather((.5, .24, .68), hue=.6, paint=.9)); e = o.near((250, 10, 5), 46, clean=.03); o.lower(e, -.1, .07, mat=gem((1, .04, .03), glow=.65))

@weapon('c05w13', **BIG)
def thorn_armlet(w):
    """Living bramble bent into a ring, one dead root wound about it, long yellow thorns on every side."""
    gr = plant((.27, .45, .2), hue=1., paint=1., rough=.48, gk=.6); bk = wood((.27, .2, .12), hue=.8, paint=.9, rough=.7); o = w.organic('bramble', lambda k, a, b, c: k == 5, gr, relief=.16, sub=2, crease=40); o.paint(o.near((62, 48, 30), 40, clean=.12), bk); th = horn((.6, .62, .16), paint=.2, rough=.3, tip=None)
    for k in range(len(w.ps)):
        if k == 5: continue
        F, V = w.ps[k]['F'], w.ps[k]['abc']; n = np.bincount(F.ravel(), minlength=len(V)); t = int(np.argmax(n)); base = V[[i for i in range(len(V)) if i != t]]; m = base.mean(0); r = float(np.linalg.norm(base-m, axis=1).mean()); d = V[t]-m
        w.tube(f'thorn{k}', [tuple(m-d*.12), tuple(m+d*.4), tuple(V[t])], [(0, r*1.02), (.12, r*.86), (.3, r*.62), (.65, r*.3), (1, 0)], th, seg=18, art=False); w.tube(f'bud{k}', [tuple(m-d*.1), tuple(m+d*.16)], [(0, r*1.2), (.5, r*1.12), (1, r*.8)], plant((.3, .4, .16), paint=0, gk=.5), seg=16, art=False)
