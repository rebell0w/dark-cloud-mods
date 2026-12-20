"""Goro's hammers and axes: heavy heads turned round the b axis."""
from common import *
W, weapon = registry()
tape = lambda t=(.8, .72, .62): cloth(t, paint=.4)
def wob(th, k=(5, 11, 17), a=(.5, .35, .25), s=0.): return sum(q*np.sin(n*th+s+n) for n, q in zip(k, a))
def head(w, name, prof, mat, at, **k):
    """A head turned round the b axis."""
    return w.lathe(name, prof, mat, **{'axis': 'b', 'org': (at, 0, 0), 'seg': 40, **k})
def bind(w, a0, a1, mat, under, **k): return grip(w, a0, a1, mat, under, **{'pitch': .42, 'depth': .07, 'gap': .06, 'kind': 'spiral', 'over': .35, 'fine': .09, **k})
def facing(at, t, R, b):
    """Puts something drawn in (a, b) facing c on the side of a head: t round it, R from its axis, b along it."""
    n = (math.cos(t), math.sin(t)); M = np.eye(4); M[:3, 0] = [-n[1], 0, n[0]]; M[:3, 1] = [0, 1, 0]; M[:3, 2] = [n[0], 0, n[1]]; M[:3, 3] = [at+n[0]*R, b, n[1]*R]; return M
FLIP = np.diag([1., -1., 1., 1.])

def trunk(w, name, at, L, r0, r1, bark, pale, broken=False):
    """A sawn length of trunk: bark ridges, torn bark at the ends, year rings on the cut faces."""
    h = head(w, name, [(-L, 0), (-L, r1*.94), (-L+.1, r1*.985), (-L+.42, r1), (-L+.62, r1*.93), (0, r0), (L-.62, r1*.93), (L-.42, r1), (L-.1, r1*.985), (L, r1*.94), (L, 0)], bark, at, seg=44); y = np.abs(h.X); side = h.rb > r1*.8
    jag = L-.48+.1*wob(h.TH, (7, 16, 31))+.05*wob(h.TH, (43, 59), (.6, .4)); ends = (y > jag) | ~side; rid = np.abs(np.sin(h.TH*13+.35*np.sin(h.X*1.7)+.8*np.sin(h.TH*3)))**.6; h.h += np.where(ends, -.05, .07*rid-.02); h.h += np.where(~side, .012*np.sin(h.rb*21+wob(h.TH, (3, 5, 2))*.7), 0); h.paint(ends, pale)
    if broken:
        m = h.tidy(h.dark(36, 1.5), .05) & ~ends; h.lower(m, .13, .06, mat=wood((.1, .06, .03), paint=0)); h.lower(h.near((205, 182, 160), 48, clean=.2) & side, .05, .05, mat=pale); k = h.dark(95, 1.5) & ~side & (h.rb < r1*.6); h.lower(h.tidy(k, .06), .22, .08, mat=wood((.14, .08, .04), paint=0))
    return h

@weapon('c06w01')
def mallet(w):
    """A felled trunk on an ash shaft, hand grip bound in linen."""
    bark = wood((.4, .27, .09), paint=.6, hue=.5, rough=.7, gk=1.); pale = wood((.84, .72, .58), paint=0, rough=.6, gk=.5); trunk(w, 'head', 6.68, 3.37, 1.66, 1.95, bark, pale)
    h = rod(w, 'shaft', -3.1, 4.9, bark, n=8, seg=22, mask=w.mask(piece=[0]), pw=2.6); h.flutes(6, .03, pow=3); w.lathe('butt', [(-3.97, 0), (-3.95, .25), (-3.8, .34), (-3.32, .47), (-2.6, .43), (-2.5, .36)], bark, seg=22, n=8); bind(w, -2.62, .5, tape(), cloth((.25, .18, .12)), mask=w.mask(piece=[0]), grow=1.05)

@weapon('c06w00')
def broken_mallet(w):
    """The same mallet after too many blows: split end to end, knocked askew on its shaft."""
    bark = wood((.36, .24, .08), paint=.6, hue=.5, rough=.74, gk=1.); pale = wood((.82, .7, .57), paint=0, rough=.62, gk=.5); t = math.radians(4.6); c, s = math.cos(t), math.sin(t); h = trunk(w, 'head', 6.5, 3.3, 1.64, 1.96, bark, pale, True); h.place(np.array([[c, -s, 0, 6.48-6.5*c], [s, c, 0, .08-6.5*s], [0, 0, 1, -.03], [0, 0, 0, 1.]]))
    f = rod(w, 'shaft', -2.9, 4.9, bark, n=9, seg=22, mask=w.mask(piece=[0]), bend=True); f.flutes(6, .035, pow=3); f.lower(f.tidy(f.dark(50, 1.5), .04) & (f.X > .6), .06, .04, mat=wood((.1, .06, .03), paint=0)); q = form(w, w.mask(piece=[0], a=(None, -2.4)), bark, 'butt', sig=.1, r=.25, corner=40, least=.12); q.line([(-3.6, .12), (-2.6, .1)], .08, .06)
    bind(w, -2.4, .55, tape(), cloth((.2, .13, .08)), mask=w.mask(piece=[0]), grow=1.05, bend=True, gap=.2); w.tube('rag', [(.4, -.1, .36), (.7, -.35, .42), (.75, -.75, .3)], [(0, .16, .02), (.6, .15, .02), (1, .05, .015)], tape(), seg=14)

@weapon('c06w02')
def steel_hammer(w):
    """A cast iron ball with five square spikes, shaft bound in wire, ivory and cord grip."""
    ir = iron((.27, .27, .27), rough=.42, paint=.6); st = iron((.42, .41, .41), rough=.34, paint=.3, edge=(.78, .78, .78)); at = np.array([6.71, 0, 0])
    b = w.lathe('ball', [(6.71-2.25*math.cos(t), 2.25*math.sin(t)) for t in np.linspace(0, math.pi, 25)], ir, smooth=True, seg=44); b.h += .018*wob(b.TH+b.X*2, (3, 7, 5))
    for k, d in enumerate(((0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1), (1, 0, 0))):
        P = lambda r: tuple(at+np.array(d, float)*r); w.tube(f'spike{k}', [P(2.0), P(3.84)], [(0, 1.15), (.05, 1.15), (.5, .62), (1, 0)], st, n=4, smooth=False, seg=16); w.tube(f'seat{k}', [P(1.9), P(2.14)], [(0, 1.2), (.6, 1.2), (.85, 1.1), (1, .8)], ir, n=4, seg=28, smooth=False)
    s = rod(w, 'shaft', .6, 4.6, leather((.16, .16, .17), rough=.5), n=5, seg=22, mask=w.mask(piece=[0]), fine=.08, to=5.2); s.wrap(.13, .035, kind='spiral', gap=.08, over=.2); rod(w, 'grip', -2.85, .6, bone((.84, .74, .5), paint=.3), n=5, seg=22, mask=w.mask(piece=[0]))
    for a0, a1 in ((-2.6, -1.5), (-.75, .25)): rod(w, f'cord{a0}', a0, a1, cord((.16, .15, .08), paint=0), n=4, seg=22, mask=w.mask(piece=[0]), grow=1.03, fine=.06).wrap(.17, .05, kind='ring', gap=.12, over=0)
    w.lathe('pommel', [(-4.62, 0), (-3.85, .56), (-3.0, .33), (-2.85, .34), (-2.8, .26)], st, n=4, seg=20); w.lathe('neck', [(4.3, .45), (4.4, .62), (4.7, .7), (4.9, .5)], st, seg=26)

@weapon('c06w03')
def magical_hammer(w):
    """A castle tower for a head, red battlements round its rims, blue magic crystal bursting from both ends."""
    sto = stone((.56, .47, .34), hue=.4, paint=.5, rough=.8); red = enamel((.56, .03, .03), rough=.35, paint=.3); cr = gem((.28, .55, .62), glow=.18, rough=.12, paint=.6, hue=.5); tan = bone((.78, .6, .38), hue=.5, paint=.6, rough=.5); tl = wood((.16, .32, .34), hue=.5, paint=.6, rough=.4)
    h = head(w, 'tower', [(-1.8, .9), (-1.8, 1.49), (-1.74, 1.53), (1.71, 1.53), (1.77, 1.49), (1.77, .9)], sto, 6.29, seg=44); row = np.floor((h.X+1.35)/.3); u = h.TH/(2*np.pi)*20+.5*(row % 2); cell = 2*np.pi*1.53/20; du = np.abs((u % 1)-.5)*cell; dv = np.abs((((h.X+1.35)/.3) % 1)-.5)*.3; side = h.rb > 1.45
    d = np.minimum(cell/2-du, .15-dv); rnd = np.sin(np.floor(u)*12.9898+row*78.233)*43758.5453; rnd = rnd-np.floor(rnd); h.h += np.where(side, .05*sm(d/.05)*(.6+.8*rnd)-.02, 0)
    mer = np.abs(((h.TH/(2*np.pi)*12) % 1)-.5) < .25; y = np.abs(h.X); rd = side & ((y > 1.45) | (y > 1.06) & mer); h.h = np.where(rd, 0, h.h); h.lower(rd, -.07, .03, mat=red)
    head(w, 'crystal', [(1.6, .85), (1.75, 1.12), (2.2, 1.28), (2.76, 1.52), (2.76, 1.46), (2.74, .7), (2.8, 0)], cr, 6.29, n=10, seg=40).flutes(20, .05, pow=.6); head(w, 'point', [(-2.95, 0), (-2.55, .8), (-2.1, 1.02), (-1.78, 1.14), (-1.6, .8)], cr, 6.29, n=10, seg=40).flutes(20, .05, pow=.6)
    g = rod(w, 'shaft', -2.95, 2.95, tan, n=9, seg=22, mask=w.mask(piece=[0])); [g.ring(x, .1, .035, mat=wood((.3, .17, .08), paint=0)) for x in (-2.9, -.95, .85, 2.75)]; [g.ring(x, .05, .02) for x in (-2.2, -1.5, -.3, .2, 1.4, 2.0)]; s = rod(w, 'neck', 2.95, 4.85, tl, n=4, seg=22, mask=w.mask(piece=[0])); s.flutes(7, .03, pow=3, twist=.6); w.lathe('butt', [(-3.8, 0), (-3.75, .15), (-3.4, .37), (-2.95, .39), (-2.9, .33)], tl, seg=22, smooth=True)
    w.lathe('collar', [(4.6, .4), (4.62, .55), (4.84, .6), (4.9, .5)], oldgold(), seg=28)

@weapon('c06w04')
def battle_ax(w):
    """A broad steel crescent on a midnight blue cheek, carved silver panels, red leather grip, bell-shaped ferrules."""
    st = blade((.86, .87, .88), paint=.4, rough=.2); nv = dyed((.2, .24, .52), metal=.35, rough=.3); si = silver((.74, .74, .72)); sh = steel((.72, .73, .76), paint=.4); R = lambda a, b: np.hypot(a-7.5, b-.5)
    p = blade_of(w, w.mask(piece=[1]), st, T=lambda a, b: .2-.06*np.clip((b-1.8)/2, 0, 1), sharp=lambda a, b, na, nb: (R(a, b) > 2.95) & (b > 1.5), grind=.75, edge=.08, corner=30, shape=.9)
    m = np.hypot(p.A-7.5, p.B-.55) < 2.17; p.lower(m, -.03, .04, mat=nv); pan = m & (np.abs(p.A-7.6) < .82) & ((p.B > .28) & (p.B < 1.42-.14*np.abs(np.sin((p.A-7.6)*3.8))) | (p.B < -.36) & (p.B > -.86)); p.lower(pan, .05, .03, mat=iron((.4, .39, .33), rough=.45, paint=.3)); p.lower(p.tidy(p.bright(112, 1.2) & pan, .02), -.05, .025, mat=si); p.lower(p.tidy(p.near((225, 115, 45), 70), .02) & m, -.03, .025, mat=enamel((.9, .4, .1), rough=.2, glow=.1))
    p.line([(7.5+2.17*math.cos(t), .55+2.17*math.sin(t)) for t in np.linspace(.62, math.pi-.62, 24)], .09, -.05, taper=.03, mat=si, flat=.3)
    rod(w, 'shaft', 2.0, 5.3, sh, n=5, seg=26, mask=w.mask(piece=[0])); w.lathe('bell', [(5.2, .3), (5.3, .36), (5.62, .56), (5.95, .42), (6.1, .34), (6.3, .36), (8.8, .34), (9.0, .4), (9.5, .6), (9.7, .58), (10.0, .12), (10.0, 0)], sh, seg=30, flat=.9); w.lathe('lip', [(6.1, .3), (6.14, .42), (6.28, .42), (6.32, .3)], si, seg=30, flat=.95)
    bind(w, -2.05, 1.95, leather((.45, .12, .07), paint=.4), leather((.14, .03, .02)), mask=w.mask(piece=[0]), pitch=.55, depth=.06, gap=.05, to=2.05); w.lathe('collar', [(1.95, .28), (1.98, .36), (2.14, .36), (2.2, .28)], si, seg=26, flat=.9); w.lathe('butt', [(-2.94, 0), (-2.93, .2), (-2.7, .4), (-2.35, .28), (-2.25, .36), (-2.1, .35), (-2.05, .28)], sh, seg=26, n=8)
    [w.gem(f'pin{x}', (x, 0, .33), .1, si, h=.05) for x in (6.7, 7.5, 8.3)]

@weapon('c06w05')
def turtle_shell(w):
    """An old turtle's shell, horn plates over a wooden carving with ringed eyes, linen round the branch that holds it."""
    sh = hide((.32, .5, .25), hue=1., paint=1., rough=.34, gk=.5, sheen=.2, sat=1.15); wd = wood((.42, .25, .1), hue=1., paint=.9, rough=.5); m = w.mask(piece=[2], a=(None, 3.2))
    s = w.organic('shell', lambda k, a, b, c: k == 3, sh, relief=-.16, sub=2, crease=60); s.paint(s.near((150, 95, 45), 36, clean=.1), wood((.5, .32, .16), hue=.8)); m_ = s.near((205, 205, 170), 40, clean=.16); s.paint(m_ & ~ndi.binary_opening(m_, iterations=13), bone((.86, .85, .68), hue=.2, paint=.15, rough=.5, cavk=.15))
    w.organic('head', lambda k, a, b, c: k == 2 and a > 9.3, wd, relief=.07, sub=2, crease=50); w.organic('stump', lambda k, a, b, c: k in (0, 1), wd, relief=.05, sub=2, crease=50)
    b = rod(w, 'branch', -2.35, 3.1, wd, n=7, seg=22, mask=m, to=5.5, start=-2.43); b.flutes(5, .03, pow=3); e = b.X < b.X.min()+.05; r = float(b.rb[e].mean()); w.lathe('sawn', [(-2.4, 0), (-2.4, r*.9), (-2.36, r*1.0), (-2.2, r*.9)], wood((.62, .42, .2), paint=0), flat=float(b.rc[e].mean())/r, seg=22, ctr=(float(b.P[..., 1][e].mean()) if hasattr(b, 'P') else 0, 0)); bind(w, -1.5, 1.85, tape((.74, .64, .5)), cloth((.3, .22, .14)), mask=m, grow=1.06)

@weapon('c06w06')
def big_bucks(w):
    """A merchant's treasure cask: oak staves, gold hoops, a gold frame round a purple crest with its red bird, moon on the lids."""
    ok = wood((.4, .3, .12), paint=.4, hue=.4, rough=.45); au = gold((.94, .74, .12), paint=.3, gk=.5); pu = enamel((.26, .06, .38), hue=.7, paint=.6, rough=.3); red = enamel((.68, .1, .08), hue=.6, paint=.5, rough=.25); cream = enamel((.9, .82, .55), hue=.8, rough=.3)
    h = head(w, 'cask', [(-3.17, 0), (-3.12, 1.8), (-3.04, 2.15), (-3.04, 2.2), (-2.55, 2.38), (-1.5, 2.55), (0, 2.6), (1.5, 2.55), (2.55, 2.38), (3.04, 2.2), (3.04, 2.15), (3.12, 1.8), (3.17, 0)], ok, 7.04, seg=44); side = np.abs(h.X) < 3.03; h.h -= np.where(side, .05*np.exp(-(((h.TH/(2*np.pi)*18) % 1-.5)/.035)**2), 0)
    g = h.near((215, 165, 10), 74, clean=.06) & side; p = h.near((75, 15, 115), 64, clean=.06) & side; r = h.near((190, 40, 35), 62, clean=.05) & side; c = h.near((235, 215, 150), 50, clean=.02) & side; fr = h.tidy(g | p | r | c, .2); h.h = np.where(blur(fr & side, 3) > .5, 0, h.h); h.lower(p, .04, .04, mat=pu); h.lower(r, -.05, .06, mat=red); h.lower(c & (blur(p | r, 30) > .1), -.04, .03, mat=cream); h.lower(g, -.08, .05, mat=au)
    v, u = h.rb*np.cos(h.TH), h.rb*np.sin(h.TH); lid = ~side & (h.rb < 2.); oval = lid & ((u/1.42)**2+(v/1.73)**2 < 1); inn = ((u/1.04)**2+((v-.75)/1.5)**2 < 1); ball_ = ((u/.5)**2+((v-1.02)/.58)**2 < 1)
    h.lower(oval, .05, .04, mat=enamel((.05, .02, .07), rough=.4, paint=0)); h.lower(oval & ((u/1.34)**2+(v/1.65)**2 < 1) & ((u/1.1)**2+((v-.75)/1.56)**2 > 1), -.1, .06, mat=gold((.94, .74, .12), paint=0)); h.lower(oval & ((u/1.34)**2+(v/1.65)**2 < 1) & inn, -.03, .03, mat=enamel((.3, .07, .44), paint=0, rough=.3)); h.lower(oval & ball_ & ((u/1.34)**2+(v/1.65)**2 < 1), -.1, .1, mat=enamel((.72, .1, .08), paint=0, rough=.22))
    head(w, 'hoop', [(2.56, 2.3), (2.6, 2.46), (2.98, 2.31), (3.06, 2.24), (3.06, 2.1)], au, 7.04, seg=44).mirror('b')
    f = form(w, w.mask(piece=[0], a=(None, -1.7)), ok, 'fan', sig=.08, r=.12, corner=36); f.lower(f.near((225, 175, 40), 60, clean=.03), -.06, .05, mat=au); f.rim(.1, .02, .04, mat=au); t = form(w, w.mask(piece=[2]), ok, 'crest', sig=.08, r=.12, corner=36); t.lower(t.near((225, 175, 40), 60, clean=.03), -.05, .04, mat=au); t.rim(.1, .02, .04, mat=au)
    rod(w, 'shaft', 1.25, 4.7, ok, n=4, seg=24, to=5.4, mask=w.mask(piece=[0]), pw=4).flutes(3, .03, pow=4, twist=.8); rod(w, 'grip', -1.85, 1.25, cloth((.2, .05, .3), paint=.3), n=4, seg=26, mask=w.mask(piece=[0]), pw=4, fine=.07).wrap(.19, .05, kind='ring', gap=.1, over=0, under=cloth((.06, .01, .1))); [w.lathe(f'ring{x}', [(x-.07, .4, .2), (x-.04, .49, .27), (x+.04, .49, .27), (x+.07, .4, .2)], au, pw=4, seg=24) for x in (-1.88, 1.28)]

@weapon('c06w07')
def frozen_tuna(w):
    """A whole tuna, frozen solid: frosted skin, glazed eyes, rayed fins, rime along its back."""
    fi = hide((.66, .75, .9), hue=1., paint=.9, rough=.16, gk=.3, sheen=.5, sat=1.5, cavk=.35); fn = gem((.62, .74, .84), rough=.18, glow=.03, paint=.7, hue=.6)
    w.organic('tuna', lambda k, a, b, c: k == 8 and a > -1.5, fi, relief=.03, sub=2, crease=60); t = w.plate('tail', w.trace(w.mask(piece=[8], poly=[(-5, -5), (-5, 5), (-1.9, 5), (-1.6, .34), (-1.1, .14), (-1.1, -.14), (-1.6, -.34), (-1.9, -5)]), corner=30), lambda a, b: .05+.3*np.exp(-((a+1.75)/.45)**2)*np.exp(-(b/.7)**2)+.07*np.exp(-(b/2.2)**2), fi); t.round(.06); w.tube('wrist', [(-2.3, 0, 0), (-1.5, 0, 0), (.9, -.02, 0)], [(0, .1, .06), (.3, .4, .3), (.6, .46, .4), (1, .3, .25)], fi, seg=26); [t.line([(-1.3, .25*s), (-2.1, .9*s), (-2.6-.5*q, (1.7+.5*q)*s)], .06, -.02, taper=.3) for s in (1, -1) for q in (0, 1, 2)]; w.organic('sockets', lambda k, a, b, c: k in (14, 15), fi, relief=.04, sub=2, crease=60)
    for k in (0, 1, 2, 3, 4, 5, 6, 7, 9):
        P = w.ps[k]['abc'][:, :2].copy(); s = np.sign(P[:, 1].mean()); P[:, 1] -= .3*s*(np.abs(P[:, 1]) < np.abs(P[:, 1]).min()+.75); c = P.mean(0); big = k > 5; q = w.plate(f'fin{k}', w.poly([tuple(x) for x in P[np.argsort(np.arctan2(*(P-c).T[::-1]))]], corner=24), .1 if big else .07, fn); q.round(.05); tip = P[np.argmax(np.abs(P[:, 1]))]; root = 2*c-tip
        for s in (-.35, -.12, .12, .35) if big else (0,): q.line([tuple(root+np.array([s*1.4, 0])), tuple(c+np.array([s*.6, 0])), tuple(tip)], .05, -.02, taper=.3)
    for k, M in ((10, [[1, 0, 0, 0], [0, 1, 0, 0], [-.33, 0, 1, 1.66+8.96*.33-.02]]), (12, [[1, 0, 0, 0], [0, 1, 0, 0], [0, .5, 1, 1.63+1.83*.5-.02]])):
        q = w.plate(f'side{k}', w.trace(w.mask(piece=[k]), corner=24), .06, fn); q.round(.05); q.place(np.array(M+[[0, 0, 0, 1.]])); q.mirror('c')
    w.gem('iris', (10.42, .82, 1.35), .42, gem((.72, .8, .92), rough=.12, glow=.08), h=.12); w.gem('eye', (10.42, .82, 1.41), .25, gem((.36, .47, .66), rough=.06, glow=.05), h=.1)

@weapon('c06w08')
def gaia(w):
    """Mother earth's face cut in pale sandstone, its eyes in red ochre, steel teeth set in the rock."""
    sd = stone((.84, .75, .55), paint=.3, hue=.2, rough=.68, gk=.35, cavk=.4, edge=(.95, .88, .7)); oc = enamel((.6, .07, .03), rough=.5, paint=.3); st = steel((.64, .65, .67)); lt = leather((.56, .08, .06), paint=.4)
    P = [(-3.99, 0), (-3.99, 1.21), (-3.0, 2.16), (-1.65, 1.15), (-1.1, 1.96), (1.1, 1.96), (1.75, 1.21), (4.0, 3.15), (4.63, 2.19), (4.63, 0)]; h = head(w, 'face', P, sd, 7.42, n=6, seg=48)
    q = (h.TH+np.pi/6) % (np.pi/3)-np.pi/6; e = (np.pi/6-np.abs(q))*h.rb; h.h += .07*np.exp(-(e/.09)**2)
    for x, r_ in P[1:-1]: h.h += .06*np.exp(-((h.X-x)/.07)**2)*(h.rb > .8)
    h.h -= .05*sm((1.5-h.rb)/.1)*(h.X > 4.5); h.lower(h.near((165, 25, 10), 70, clean=.05), .06, .04, mat=oc); h.lower((h.X < -1.75) & (h.X > -2.15) | (h.X < -2.42) & (h.X > -2.64), .03, .03, mat=oc)
    for k, (a0, c0, a1, c1) in enumerate(((6.7, 1.55, 5.8, 2.77), (8.1, 1.55, 8.95, 2.75))): w.tube(f'tooth{k}', [(a0, 0, c0), (a1, 0, c1)], [(0, .64), (.1, .64), (1, 0)], st, n=5, smooth=False, seg=20).mirror('c'); w.tube(f'seat{k}', [(a0, 0, c0), (a0*.78+a1*.22, 0, c0*.78+c1*.22)], [(0, .74), (.8, .74), (.97, .66), (1, .48)], sd, n=5, smooth=False, seg=20).mirror('c')
    w.lathe('horn', [(8.9, .72), (9.15, .72), (9.2, .66), (10.54, 0)], st, n=5, seg=20); rod(w, 'shaft', 1.6, 5.75, sd, n=4, seg=22, mask=w.mask(piece=[4]), pw=3); bind(w, -2.45, 1.1, lt, leather((.16, .02, .02)), mask=w.mask(piece=[2]), pitch=.36)
    for x in (-2.67, 1.42): w.lathe(f'ring{x}', [(x-.3, .3), (x-.2, .38), (x, .5), (x+.2, .38), (x+.3, .3)], st, n=8, seg=24)
    b = w.lathe('butt', [(-4.4, 0), (-4.4, .22), (-3.75, .47), (-2.95, .3)], sd, n=6, seg=24); b.lower((b.X > -3.7+1.1*np.abs(((b.TH*12/(2*np.pi)) % 1)-.5)) & (b.X < -2.95) | (np.abs(b.X+4.12) < .08), .025, .03, mat=oc)

def judgement(w, metal, dark, lit, gp, orn, flame=None):
    """Two great faceted wheels on one axle, sharpened to a knife edge all round, a spearhead before them."""
    for s in (1, -1):
        h = head(w, f'wheel{s}', [(1.3, .3), (1.72, .95), (2.64, 2.96), (2.72, 3.06), (2.8, 2.96), (3.93, .95), (4.2, .3)], dark, 7.33, n=10, phase=math.pi/10, seg=60)
        if flame: h.lower(h.near((215, 40, 35), 74, clean=.05), -.045, .035, mat=flame)
        else: h.lower(np.abs(((h.TH/(2*np.pi)*10+.5) % 1)-.5) < .25, -.06, .05, mat=metal); h.lower(h.rb > 2.82, -.03, .03, mat=metal); h.lower(h.rb < 1.1, -.05, .04, mat=metal)
        if s < 0: h.place(FLIP)
    head(w, 'disc', [(.75, .4), (1.36, 1.5), (1.43, 1.6), (1.5, 1.5), (2.1, .4)], dark, 7.33, n=6, seg=36).mirror('b'); head(w, 'cap', [(3.4, .3), (3.9, .95), (4.36, 1.25), (4.44, 1.3), (4.52, 1.2), (5.26, 0)], dark, 7.33, n=6, seg=36).mirror('b')
    k = head(w, 'heart', [(-1.2, .5), (-1.15, .95), (-.95, 1.05), (0, 1.24), (.95, 1.05), (1.15, .95), (1.2, .5)], lit, 7.33, pw=5, seg=40); mk = k.tidy(k.dark(orn[0], 1.), .03)
    if flame:  # Inferno's painting does not meet at the middle: mirror its upper half (the clean one) onto the lower
        ax = int(np.argmax([np.ptp(k.X, axis=i).max() for i in (0, 1)])); mk = np.where(k.X > 0, mk, np.flip(mk, ax))
    k.lower(mk & (np.abs(k.X) < 1.02), .05, .025, mat=orn[1]); w.gem('eye', (6.58, 0, 1.1), .1, gem((.95, .9, .5), glow=.4), h=.07)
    w.lathe('spear.neck', [(8.4, .5), (8.75, .62), (9.15, .42), (9.3, .42)], dark, n=6, seg=28); w.lathe('spear', [(9.1, .3), (9.2, .62), (9.52, .8), (9.65, .74), (11.7, 0)], dark, n=6, seg=28)
    w.lathe('shaft', [(.4, .28), (.45, .34), (.55, .34), (.6, .27), (4.0, .28), (4.1, .34), (4.3, .4), (4.95, .62), (5.1, .6)], metal, seg=28); t = w.lathe('throat', [(5.0, .6), (5.15, .56), (6.2, .36), (6.3, .3)], lit, seg=28); t.lower(t.tidy(t.dark(orn[0], 1.), .03) & (t.X > 5.12), .03, .02, mat=orn[1]); bind(w, -3.0, .4, gp[0], gp[1], mask=w.mask(piece=[0]), pitch=.5, depth=.05, to=.45); w.lathe('butt', [(-4.0, 0), (-4.0, .52), (-3.94, .58), (-3.4, .36), (-3.25, .28), (-3.2, .36), (-3.05, .36), (-3.0, .28)], lit, seg=28, n=6)
@weapon('c06w09')
def last_judgement(w): judgement(w, steel((.64, .7, .83), paint=.15, metal=.75), steel((.2, .2, .21), rough=.34), steel((.68, .74, .87), paint=.15, metal=.65), (leather((.07, .1, .33), paint=.3), leather((.02, .03, .1))), (104, enamel((.05, .08, .3), rough=.2, hue=1., paint=1.)))
@weapon('c06w15')
def inferno(w): judgement(w, dyed((.72, .08, .07), rough=.28, metal=.5, grain=None), steel((.13, .13, .14), rough=.3), dyed((.72, .08, .07), rough=.28, metal=.5, grain=None), (leather((.2, .13, .23), paint=.3), leather((.06, .03, .07))), (36, enamel((.02, .02, .025), rough=.2)), flame=enamel((.7, .07, .05), rough=.24, glow=.04, paint=.4))

@weapon('c06w10')
def tall_hammer(w):
    """A golden temple on a shaft: lapis walls cut with bright key signs, studded bands, pyramids on every face; a gold grip ringed in lapis."""
    au = gold((.92, .68, .14), paint=.4, gk=.5); la = enamel((.02, .27, .38), rough=.2, paint=.5); gl = gem((.5, .85, .95), glow=.45); k6 = dict(n=6, seg=48, phase=math.pi/6); flat = math.cos(math.pi/6)
    h = head(w, 'temple', [(-5.1, 0), (-3.5, 2.52), (3.5, 2.52), (5.1, 0)], au, 7.0, **k6); h.lower(h.near((10, 75, 100), 60, clean=.08), .05, .04, mat=la)
    for s in (1, -1):
        q = head(w, f'wall{s}', [(1.2, 2.95), (2.5, 2.35), (2.5, 2.2)], la, 7.0, **k6); q.paint(q.X > 2.42, au); q.lower(q.near((150, 215, 235), 74, clean=.015), .03, .02, mat=gl); r = head(w, f'rim{s}', [(.84, 2.5), (.87, 3.06), (.95, 3.1), (1.2, 3.1), (1.28, 3.06), (1.3, 2.5)], au, 7.0, **k6)
        b = head(w, f'band{s}', [(2.48, 2.4), (2.5, 2.62), (2.6, 2.66), (2.66, 2.6), (3.32, 2.6), (3.38, 2.66), (3.47, 2.62), (3.5, 2.4)], au, 7.0, **k6); b.lower((b.X > 2.68) & (b.X < 3.3), .05, .03, mat=la)
        if s < 0: [x.place(FLIP) for x in (q, r, b)]
        for e in range(6):
            for j, o in enumerate((-.78, .78)): M = facing(7.0, e*math.pi/3+math.pi/2, 2.6*flat, s*2.99); M[:3, 3] += M[:3, 0]*o; w.rivets(f'stud{s}{e}{j}', [(0, 0, -.03)], .28, au, h=.13, both=False).place(M)
    head(w, 'drum', [(-.88, 2.5), (-.86, 2.74), (.86, 2.74), (.88, 2.5)], la, 7.0, **k6)
    for e in range(6): t = e*math.pi/3+math.pi/2; n = np.array([math.cos(t), 0, math.sin(t)]); P = lambda r: tuple(np.array([7.0, 0, 0])+n*r); w.tube(f'pyramid{e}', [P(2.62*flat), P(3.22)], [(0, .6), (.12, .6), (1, 0)], au, n=4, smooth=False, seg=16)
    h = w.lathe('shaft', [(-4.6, 0), (-3.2, .64), (-2.6, .31), (-2.0, .5), (.8, .41), (3.4, .32), (3.6, .32), (4.0, .66), (4.5, .5), (5.0, .5)], au, n=8, seg=32); X = h.X
    tl = (X > -1.96) & (X < -1.36) | (X > -1.24) & (X < -.92) | (X > .86) & (X < 1.34) | (X > 1.46) & (X < 1.66) | (X > 1.78) & (X < 3.5); h.lower(tl, .035, .03, mat=la); [h.ring(x, .07, .03) for x in (-1.3, -.88, .82, 1.4, 1.72)]

@weapon('c06w11')
def satan(w):
    """A living axe: a horned red mask bites down behind a lilac crescent, skin and sinew for a shaft, bone thorns along its belly."""
    sk = hide((.6, .5, .62), hue=1., paint=1., rough=.36, gk=.6)
    for m in (0,):
        o = w.organic('body', lambda k, a, b, c: len(w.ps[k]['F']) > 1, sk, relief=.1, sub=2, crease=42); o.paint(o.near((205, 195, 228), 34, clean=.05), blade((.84, .8, .93), hue=.5, paint=.35, metal=.6, rough=.26)); o.paint(o.near((150, 20, 35), 50, clean=.04), hide((.55, .08, .12), hue=1., paint=1., rough=.25, sheen=.3)); o.paint(o.near((45, 35, 30), 34, clean=.03), horn((.2, .16, .13), hue=.8, paint=.9)); o.paint(o.near((180, 160, 60), 40, clean=.03), gold((.82, .7, .28), hue=.6))

@weapon('c06w13')
def plate_hammer(w):
    """Riveted blue plates over a black core, red enamel rings, glowing rivets: built in a forge, not grown."""
    pl = steel((.36, .4, .62), paint=.6, rough=.42, hue=.3, metal=.7); bk = steel((.1, .11, .18), rough=.4); red = enamel((.42, .02, .06), rough=.18); hot = gem((.8, .06, .05), glow=.35)
    h = head(w, 'core', [(-4.42, 0), (-4.2, .95), (-3.75, 1.65), (-2.98, 2.38), (-2.66, 2.28), (-2.6, 2.2), (-1.5, 1.6), (-.8, 1.34), (0, 1.28), (.8, 1.34), (1.5, 1.6), (2.6, 2.2), (2.66, 2.28), (2.98, 2.38), (3.75, 1.65), (4.2, .95), (4.42, 0)], bk, 7.02, seg=50); y = np.abs(h.X); u = np.abs(((h.TH/(2*np.pi)*8+.5) % 1)-.5); e_ = np.minimum((.5-u)*2*np.pi*h.rb/8, 2.52-y); h.lower(e_ > .07, -.1, .07, mat=pl); h.lower(e_ > .2, .02, .05); h.lower((y > 2.66) & (y < 2.98), -.05, .03, mat=red); h.paint((y > 2.6) & (y < 2.73), enamel((.72, .42, .48), rough=.2)); h.lower(y > 3.12, -.04, .08, mat=steel((.16, .18, .3), rough=.3))
    for s in (1, -1):
        for e in range(8):
            for j in (-.22, .22): w.gem(f'r{s}{e}{j}', (0, 0, 0), .1, hot, h=.06, both=False, n=0, rb=.07).place(facing(7.02, e*math.pi/4+j, 2.13, s*2.3))
        for e in range(6): t = e*math.pi/3+math.pi/2; w.gem(f'c{s}{e}', (0, 0, 0), .17, hot, h=.1, both=False).place(np.array([[1, 0, 0, 7.02+1.5*math.cos(t)], [0, 0, s, s*3.86], [0, 1, 0, 1.5*math.sin(t)], [0, 0, 0, 1.]]))
    w.lathe('shaft', [(-1.75, .5), (-1.5, .45), (3.6, .37), (3.7, .4)], pl, seg=28).flutes(4, .04, pow=6); w.lathe('butt', [(-3.32, 0), (-3.25, .4), (-3.1, .66), (-2.72, .92), (-2.66, .84), (-2.2, .56), (-1.95, .52), (-1.7, .5)], bk, seg=28).ring(-2.72, .14, .04, mat=red).ring(-1.85, .14, .06, mat=red); w.lathe('neck', [(3.6, .38), (3.75, .5), (4.2, .74), (4.6, .6), (5.1, .46), (6.0, .46)], bk, seg=28).ring(4.2, .14, .05, mat=red).ring(3.78, .1, .04, mat=red); t = w.lathe('crown', [(8.1, .5), (8.6, .6), (9.35, .85), (9.45, 1.06), (9.8, 1.06), (9.83, .98), (9.83, 0)], bk, seg=28); t.ring(9.62, .16, .04, mat=red); t.flutes(6, .05, span=(8.5, 9.35), pow=4)

@weapon('c06w14')
def trial_hammer(w):
    """Made to spar with: quilted canvas pads over staved oak, a rope ring each side, red sash, laced linen grip."""
    cv = cloth((.74, .7, .62), paint=.3, rough=.85); ok = wood((.36, .25, .12), paint=.4, hue=.3, rough=.6); red = cloth((.42, .12, .15), paint=.3); rp = cord((.66, .64, .5), paint=0)
    h = head(w, 'cask', [(-3.1, 2.2), (-1.0, 1.86), (0, 1.66), (1.0, 1.86), (3.1, 2.2)], ok, 7.14, seg=46); u = np.abs(((h.TH/(2*np.pi)*16) % 1)-.5); h.h -= .07*np.exp(-((.5-u)/.06)**2); y = np.abs(h.X); m = y < .5+.06*np.cos(h.TH*8); h.lower(m, -.09, .06, mat=cv); h.h += np.where(m, .02*np.sin(h.TH*16+3*h.X), 0); h.lower((y > .68) & (y < 1.12), -.08, .08, mat=red)
    p = head(w, 'pad', [(2.45, 2.1), (2.6, 2.34), (3.05, 2.42), (3.5, 2.18), (4.1, 1.55), (4.45, .8), (4.6, 0)], cv, 7.14, smooth=True, seg=46); X, Z = p.rb*np.cos(p.TH), p.rc*np.sin(p.TH); g = np.minimum(*[.5-np.abs((((X+s*Z)/.95) % 1)-.5) for s in (1, -1)]); on = sm((p.X-2.95)/.15); p.h += on*(.09*sm(g/.3)-.05)+(1-on)*.05*np.sin(p.TH*14); p.ring(2.72, .16, .05, mat=rp); p.mirror('b')
    ring = [(.5*math.cos(q), .5*math.sin(q), .06) for q in np.linspace(-.1, 2*math.pi+.1, 22)]
    for e in range(4):
        t = e*math.pi/2+math.pi/2
        for s in (1, -1): M = facing(7.14, t, 1.99, s*1.72); w.tube(f'rope{s}{e}', ring, [(0, .13), (1, .13)], rp, seg=10).wrap(.12, .02, kind='spiral', gap=.1, over=0).place(M); w.tube(f'knot{s}{e}', [(-.36, .86*s, .0), (-.12, .66*s, .1), (.12, .66*s, .1), (.36, .86*s, .0)], (.05, .11, .11, .05), rp, seg=10).place(M)
        for j in (1, -1): w.tube(f'lace{e}{j}', [(-.3, -.3*j, -.05), (0, 0, .06), (.3, .3*j, -.05)], (.06, .07, .06), cord((.3, .2, .08), paint=0), seg=10).place(facing(7.14, t, 1.74, 0))
    rod(w, 'shaft', 1.8, 5.6, ok, n=4, seg=22, mask=w.mask(piece=[0])).flutes(5, .03, pow=4); bind(w, -2.2, 1.9, cv, cloth((.2, .16, .1)), mask=w.mask(piece=[0]), pitch=.8, depth=.08, gap=.05); rod(w, 'lacing', -2.1, 1.8, cv, n=6, seg=22, mask=w.mask(piece=[0])).wrap(1.15, .13, kind='spiral', gap=.82, over=0, mat=leather((.5, .3, .08)))
    w.lathe('butt', [(-3.54, 0), (-3.5, .3), (-3.35, .65), (-3.05, .91), (-2.5, .55), (-2.2, .5), (-2.15, .4)], ok, seg=28, n=10).flutes(10, .05, span=(-3.0, -2.2), pow=2); w.lathe('crown', [(8.2, .35), (8.7, .5), (9.18, .68), (9.4, .4), (9.47, 0)], ok, seg=28, n=10)
