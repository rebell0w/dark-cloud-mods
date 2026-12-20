"""Ungaga's staves and spears: long turned shafts, forged heads."""
from common import *
W, weapon = registry()
def shaft(w, name, prof, mat, **k): return w.lathe(name, prof, mat, **{'seg': 20, 'art': 'near', **k})
def collar(w, x, r, mat, wd=.2, out=.08, **k):
    """A turned metal ring on a shaft of radius r: a bead between two fillets."""
    return w.lathe(f'collar{x}', [(x-wd/2, r*.9), (x-wd/2, r+out*.45), (x-wd*.36, r+out*.5), (x-wd*.24, r+out*.9), (x, r+out), (x+wd*.24, r+out*.9), (x+wd*.36, r+out*.5), (x+wd/2, r+out*.45), (x+wd/2, r*.9)], mat, **{'seg': 22, **k})
def cone(w, name, a0, a1, r, mat, n=4, rb=None, neck=.0, **k):
    """A forged point: a0 base, a1 tip."""
    return w.lathe(name, [(a0, r*.5), (a0, r*.86), (a0+(a1-a0)*.06, r), (a1, 0)], mat, **{'n': n, 'seg': max(16, n*4), 'flat': (rb or r)/r, **k})

def stick(w, x0, wd, ivory, red, dark, blk, cord_, **k):
    """Painted zones along the staff; x0 = position of its middle."""
    p = wd; x = p.X-x0; ax = np.abs(x); out = (ax > 4.12) & (ax < 8.12); p.paint(out, red); z = p.dark(52, 1.6) & out; p.lower(p.tidy(z, .03), .03, .03, mat=blk); mid = (ax >= 2.15) & (ax <= 4.12); p.paint(mid, dark); p.paint(ax < 2.15, ivory); p.paint(ax > 8.12, dark)
    for s in (1, -1):
        for q in (2.2, 2.5, 2.75, 3.45, 3.7, 3.95): p.ring(x0+s*q, .13, .03, mat=cord_)
        p.ring(x0+s*3.1, .4, .02, mat=dark)
    u = (x*1.0/.46+p.TH/(2*np.pi)) % 1; p.h += np.where(ax < 2.1, .03*u-.015, 0); return p
@weapon('c10w01')
def fighting_stick(w):
    """A training staff: carved chevrons in red lacquer, cord bindings, linen at the grip, ivory caps."""
    iv = bone((.8, .7, .58), paint=.3); ln = cloth((.78, .67, .55), paint=.3); red = lacquer((.84, .32, .03), paint=.1, rough=.42, sheen=0, edgek=.1); dk = leather((.16, .13, .12), paint=0); bl = lacquer((.04, .03, .025), paint=0); co = cord((.66, .55, .42), paint=0)
    stick(w, 0, shaft(w, 'staff', [(-8.6, .28), (8.6, .28)], dk, seg=22), ln, red, dk, bl, co)
    for s in (1, -1): w.lathe(f'cap{s}', [(s*8.42, .27), (s*8.46, .33), (s*8.56, .34), (s*9.5, .42), (s*9.58, .39), (s*9.6, .28), (s*9.6, 0)][::s], iv, seg=24, n=0).ring(s*8.62, .09, .03, mat=cord((.3, .22, .16), paint=0))
@weapon('c10w00')
def broken_stick(w):
    """The staff bent and split: one end burst open, linen torn, paint knocked off in patches."""
    iv = bone((.72, .62, .5), paint=.5, rough=.6); ln = cloth((.66, .56, .45), paint=.6); red = lacquer((.72, .27, .03), paint=.2, rough=.6, sheen=0, edgek=.1); dk = leather((.16, .13, .12), paint=0); bl = lacquer((.05, .035, .03), paint=0, rough=.5); co = cord((.5, .41, .31), paint=0); raw = wood((.5, .36, .2), paint=.3, rough=.8, gk=1.6)
    p = rod(w, 'staff', -8.7, 8.1, dk, n=15, seg=22, mask=w.mask(piece=[0]), bend=True, art='near', rc=[1.]); x0 = 8.74; stick(w, x0, p, ln, red, dk, bl, co); b = p.near((75, 55, 25), 34, clean=.1); p.lower(b, .07, .06, mat=raw)
    for c in ([(4.0, 1.0), (5.2, 1.06), (6.4, .98)], [(11.3, .5), (12.6, .56), (13.4, .5)], [(8.2, 1.3), (8.5, 1.05), (9.0, 1.1), (9.4, .8)]): p.line(c, .06, .09, taper=.3, mat=wood((.1, .06, .03), paint=0), smooth=False)
    w.lathe('cap', [(-9.4, 0), (-9.4, .27), (-9.37, .37), (-9.28, .4), (-8.5, .3), (-8.46, .26)], iv, ctr=(-.08, 0), seg=24)
    for nm, P, r in (('up', [(7.9, -.12, 0), (8.5, .0, .03), (9.12, .2, .05)], .3), ('down', [(7.9, -.2, 0), (8.45, -.36, -.04), (9.1, -.62, -.06)], .22)): q = w.tube('split.'+nm, P, [(0, r*.95, r), (.5, r*.9, r*1.02), (.93, r, r*1.1), (1, r*.5, r*.6)], iv, seg=20); q.paint(q.X < .55, red); q.flutes(5, .05, pow=3)
    for k, (b0, c0) in enumerate(((-.05, .1), (-.2, -.12), (-.3, .05), (-.12, -.02))): w.tube(f'splinter{k}', [(7.9, -.18, c0*.5), (8.5+.1*k, b0*.9-.04, c0), (8.95+.07*k, b0-.06, c0*1.3)], [(0, .09), (.6, .05), (1, 0)], raw, n=3, seg=9)

@weapon('c10w02')
def javelin(w):
    """A fisher's trident: oiled mahogany, a forged steel fork pinned with gold, gold pommel and a red wrist cord."""
    wd = wood((.29, .13, .1), paint=.4, rough=.4); st = steel((.66, .7, .76), paint=.3); bl = blade((.8, .84, .9), paint=.5); au = gold((.95, .76, .26)); rd = cord((.55, .04, .03), paint=0)
    shaft(w, 'shaft', [(-8.75, .28), (-8.7, .29), (0, .3), (7.6, .29)], wd); collar(w, -8.85, .29, au, .26, .05); w.lathe('neck', [(-9.1, .2), (-9.08, .27), (-8.95, .27), (-8.92, .2)], rd, seg=20); w.lathe('pommel', [(-9.76, 0), (-9.74, .12), (-9.62, .28), (-9.38, .36), (-9.15, .28), (-9.06, .2)], au, n=8, seg=24)
    L = [(-9.0, -.2, 0), (-9.25, -.5, .04), (-9.6, -.94, .05), (-9.86, -1.0, 0), (-10.02, -.78, -.04), (-9.8, -.58, -.05), (-9.4, -.46, -.03), (-9.02, -.22, 0)]; w.tube('cord', L, (.045,)*5, rd, seg=8)
    w.lathe('socket', [(6.3, .02), (6.5, .31), (7.4, .345), (8.0, .4), (8.1, .4)], st, seg=24, n=0, flat=.9); c = w.plate('yoke', w.poly([(8.62, 0), (8.6, .36), (8.49, .56), (8.5, 1.1), (8.5, 1.52), (8.0, 1.6), (8.02, 1.1), (8.03, .56), (7.94, .36), (7.9, 0)], corner=50, mirror=True), .29, st); c.round(.08); c.line([(8.26, -1.4), (8.26, -.45)], .07, .025); c.line([(8.26, 1.4), (8.26, .45)], .07, .025)
    w.rivets('pins', [(8.26, 0), (8.26, 1.28), (8.26, -1.28)], .13, au, c=.28, h=.1); w.rivets('pins2', [(6.95, 0), (7.45, 0)], .1, au, c=.31, h=.07)
    for nm, b, tip, hw, t in (('mid', 0, 12.35, .45, .2), ('left', 1.2, 11.64, .29, .15), ('right', -1.2, 11.64, .29, .15)):
        x = tip-hw*2.8; w0 = .37 if nm == 'mid' else .29; w.lathe(f'shank.{nm}', [(8.4, w0), (8.62, w0*1.05), (8.7, w0*.95), (x+.2, hw*.6)], st, n=4, seg=16, ctr=(b, 0), flat=.6); p = w.plate(f'point.{nm}', w.poly([(x-.12, b+hw*.3), (x, b+hw*.5), (x+.16, b+hw), (tip, b), (x+.16, b-hw), (x, b-hw*.5), (x-.12, b-hw*.3)], corner=34), t, bl); p.bevel(hw*.94, .01, lambda a, b, na, nb: a > x+.1); p.round(.05, lambda a, b, na, nb: a < x+.1); p.line([(x-.1, b), (tip-.4, b)], .07, -.02, taper=.4)

@weapon('c10w03')
def halbert(w):
    """A guard's halberd: steel shaft, oxblood grip, midnight blue axe inlaid with gold suns, bright crescent edge."""
    sh = steel((.66, .67, .68), paint=.2, rough=.3); au = gold((.95, .78, .22)); nv = dyed((.15, .18, .38), metal=.65, rough=.28); bl = blade((.88, .88, .87), paint=.4)
    shaft(w, 'shaft', [(-8.2, .27), (5.1, .27)], sh); g = shaft(w, 'grip', [(-3.35, .285), (1.5, .285)], leather((.42, .06, .06), paint=.2)); g.wrap(.42, .03, kind='spiral', gap=.06, over=.4, under=leather((.14, .02, .02))); [collar(w, x, .28, au, .24, .08) for x in (-3.45, 1.6)]
    w.lathe('butt', [(-10.06, 0), (-9.15, .39), (-8.95, .36), (-8.72, .2)], bl, n=4, seg=20); w.lathe('butt.ring', [(-8.8, .16), (-8.76, .2), (-8.6, .22), (-8.46, .19), (-8.4, .24), (-8.16, .31), (-8.1, .3), (-8.08, .26)], au, seg=22)
    s = w.lathe('socket', [(4.8, .27), (4.95, .37), (5.1, .38), (9.5, .36), (9.6, .3)], sh, n=8, seg=32); collar(w, 5.0, .36, au, .28, .08); collar(w, 7.17, .37, au, .18, .05); w.lathe('crown', [(9.45, .34), (9.5, .4), (9.72, .46), (9.78, .42), (9.8, .25)], au, n=8, seg=32)
    p = blade_of(w, w.mask(piece=[1]) | w.mask(a=(7.3, 9.1), b=(-1, 1)), nv, T=.1, sharp=lambda a, b, na, nb: (b < -1.2) & (np.hypot(a-8.1, b+.2) > 1.75) | (b > .9), grind=.5, edge=.07, corner=30, e=.012)
    cr = (p.B < -1.2) & (p.near((215, 212, 205), 50, clean=.1) | (p.near((90, 95, 120), 20))) & (np.hypot(p.A-8.1, (p.B+.1)*1.05) > 1.72); p.lower(p.tidy(cr, .3), -.02, .04, mat=bl); p.lower(p.near((235, 180, 30), 62, clean=.03) & (np.abs(p.B) > .4), -.05, .04, mat=au); [p.line(q, .06, .03, taper=.2) for q in ([(7.55, -.5), (7.45, -1.0), (7.15, -1.35)], [(8.65, -.5), (8.75, -1.0), (9.05, -1.35)], [(7.6, .5), (7.65, 1.0), (7.3, 1.55)])]
    w.rivets('pins', [(7.6, 0), (8.6, 0)], .11, au, c=.35, h=.07); t = w.lathe('tip.base', [(9.7, .2), (9.95, .24), (10.15, .34), (10.4, .2), (10.7, .3), (10.95, .42)], nv, n=4, seg=20, flat=.75); q = w.plate('tip', w.poly([(10.45, 0), (10.75, .55), (12.25, 0)], corner=20, mirror=True, smooth=False), lambda a, b: .33*np.clip(1.02-np.abs(b)/np.maximum(np.interp(a, [10.45, 10.75, 12.25], [.2, .55, .015]), .01), .03, 1)*np.interp(a, [10.4, 10.8, 12.25], [.7, 1, .05])+.01, bl); q.lower(q.near((40, 45, 90), 50, clean=.1) & (q.A < 11.5), .0, .03, mat=nv)

@weapon('c10w04')
def de_sanga(w):
    """A court spear: midnight lacquer, ivory cups banded in black and gold, gold orbs under twin ivory points, a blue ribbon."""
    nv = lacquer((.17, .28, .52), paint=.35, rough=.2, sheen=.4); iv = bone((.88, .8, .58), paint=.3, rough=.22, gk=.4, sheen=.4); au = gold((.97, .77, .16), gk=.4); bk = enamel((.03, .03, .03)); rb = cloth((.12, .2, .42), paint=.5)
    shaft(w, 'shaft', [(-8.6, .2), (-6, .25), (-2, .32), (1, .3), (4.5, .19)], nv, smooth=True); [w.lathe(f'bead{x}', [(x-.18, .1), (x-.14, .22), (x, .27), (x+.14, .22), (x+.18, .1)], au, smooth=True, seg=22) for x in (-8.66, 4.46)]
    w.lathe('pommel', [(-9.46, 0), (-9.42, .16), (-9.25, .32), (-9.05, .39), (-8.95, .39)], iv, smooth=True, seg=26); w.lathe('pommel.ring', [(-9.06, .38), (-9.04, .43), (-8.94, .43), (-8.92, .36), (-8.86, .32), (-8.78, .2)], au, seg=26)
    h = w.lathe('cup', [(4.5, .1), (4.62, .22), (5.0, .34), (5.5, .43), (5.6, .42), (6.2, .36), (6.9, .26), (7.4, .21), (8.0, .28), (8.35, .24)], iv, smooth=True, seg=28)
    for x, r in ((5.5, .42), (6.2, .36), (6.92, .26)): h.ring(x-.05, .12, .02, mat=bk); collar(w, x+.05, r, au, .14, .05)
    for s in (1, -1):
        w.tube(f'arm{s}', [(7.9, .06*s, 0), (8.35, .4*s, 0), (8.65, .72*s, 0), (9.0, .78*s, 0), (9.6, .78*s, 0)], [(0, .2), (.4, .17), (1, .13)], iv, seg=18)
        w.lathe(f'orb{s}', [(9.78+.39*math.sin(t), .39*math.cos(t)) for t in np.linspace(-math.pi/2, math.pi/2, 15)], au, ctr=(.78*s, 0), smooth=True, seg=26); w.lathe(f'cup{s}', [(9.26, .12), (9.32, .2), (9.44, .24), (9.47, .18)], iv, ctr=(.78*s, 0), seg=22); w.lathe(f'cup2{s}', [(10.07, .18), (10.1, .24), (10.16, .22), (10.18, .17)], iv, ctr=(.78*s, 0), seg=22)
        w.lathe(f'point{s}', [(9.95, .16), (10.12, .18), (10.62, .37), (12.41, 0)], blade((.9, .86, .72), paint=.4, rough=.2), n=4, seg=20, ctr=(.78*s, 0))
    ribbon(w, 'ribbon', [(-8.75, .12), (-9.1, .35), (-9.45, .8), (-9.9, .95), (-10.25, 1.06)], .2, rb, -.2, .03, .3); ribbon(w, 'ribbon2', [(-8.75, .1), (-9.0, .3), (-9.4, .62), (-9.75, .7)], .2, rb, -.05, .03, .3)

@weapon('c10w05')
def scorpion(w):
    """Black iron wrapped in pale hide, a night creature's head for an axe, its red face burning, crescent jaw of steel."""
    bk = steel((.21, .21, .22), rough=.42, metal=.6, edge=(.5, .5, .52)); hd = leather((.68, .6, .4), paint=.2); au = gold((.95, .74, .16)); bl = blade((.84, .85, .9), paint=.5); rd = gem((.9, .08, .03), glow=.6)
    shaft(w, 'shaft', [(-8.0, .22), (-4, .25), (6.7, .27)], lacquer((.1, .1, .1), paint=0, rough=.35));
    for a0, a1 in ((-6.6, -2.95), (1.75, 5.0)): g = shaft(w, f'wrap{a0}', [(a0, .27), (a1, .285)], hd, fine=.06); g.wrap(.3, .035, kind='spiral', gap=.05, over=.5, under=leather((.2, .15, .08))); [collar(w, x, .27, bk, .12, .06) for x in (a0, a1)]
    w.lathe('tail', [(-10.06, 0), (-9.15, .33), (-8.75, .18)], bk, n=4, seg=20); w.lathe('tail.knot', [(-8.85, .12), (-8.8, .18), (-8.62, .22), (-8.45, .18), (-8.35, .24), (-8.2, .24), (-8.15, .18)], au, seg=20); [collar(w, x, .26, au, .16, .06) for x in (-8.1, 6.65, 7.12)]; w.lathe('neck', [(6.7, .22), (7.2, .22), (7.4, .27), (8.1, .37), (8.6, .3), (9.2, .1)], bk, n=8, seg=24)
    p = blade_of(w, w.mask(piece=[1]), bk, T=lambda a, b: np.interp(a, [8.8, 9.6, 11.8, 12.6, 16.2], [.16, .2, .18, .14, .05]), sharp=lambda a, b, na, nb: (nb < -.4) & (b < -1.2) | (a > 12.9), back=lambda a, b, na, nb: ~((nb < -.4) & (b < -1.2) | (a > 12.9)), grind=.4, edge=.07, corner=26, rnd=.07)
    m = p.near((215, 215, 225), 62, clean=.2) & ((p.B < -.9) | (p.A > 12.3)); p.lower(m, -.02, .04, mat=bl); r = p.near((205, 45, 35), 66, clean=.02) & (np.abs(p.B) < .5) & (p.A < 12); p.lower(r, .03, .03, mat=rd)
    for s in (1, -1): p.line([(10.4+s*.35, -.35), (10.4+s*1.0, -.5), (10.4+s*1.6, -.85)], .09, -.03, taper=.25); p.line([(10.4+s*1.2, .4), (10.4+s*1.35, 1.0), (10.4+s*1.0, 1.6)], .09, .03, taper=.25)
    p.line([(13.2, 0), (15.9, 0)], .06, -.03, taper=.3)

@weapon('c10w06')
def partisan(w):
    """Vermilion lacquer ringed in gold; a long pale steel head split by two dark channels, a faceted steel counterweight."""
    rd = lacquer((.62, .12, .1), paint=.3, rough=.18, sheen=.4); au = gold((.93, .74, .32)); st = blade((.76, .82, .83), paint=.4, rough=.24); bk = steel((.035, .035, .04), rough=.3)
    shaft(w, 'shaft', [(-6.65, .4), (-4.5, .36), (0, .2), (4.5, .34), (6.5, .4)], rd, smooth=True, seg=24); r_ = lambda x: float(np.interp(abs(x), [0, 4.5, 6.6], [.2, .35, .4])); [collar(w, x, r_(x), au, .36, .035) for x in (-4.72, -4.12, -.94, -.3, 3.35, 4.1)]
    w.lathe('counter', [(-11.37, 0), (-10.02, .42), (-9.48, .2), (-9.08, .56), (-8.4, .56), (-7.88, .2), (-6.72, .42), (-6.62, .36)], st, n=6, seg=30); w.lathe('cup', [(6.4, .36), (6.46, .46), (6.62, .56), (6.78, .5), (6.9, .38)], au, n=8, seg=32); w.lathe('neck', [(6.8, .4), (9.2, .3), (9.7, .32), (10, .2)], st, n=6, seg=30)
    p = blade_of(w, w.mask(piece=[0], a=(9.2, None)), st, T=lambda a, b: np.interp(a, [9.2, 14, 15.2], [.22, .16, .05])+.07*np.clip(1-np.abs(b)/.3, 0, 1)*np.clip((14.6-a)/2, 0, 1), sharp=lambda a, b, na, nb: (np.abs(b) > .05) & (na > -.3), grind=.3, edge=.06, corner=30)
    for s in (1, -1): t = (p.A > 9.85) & (p.A < 14.35) & (p.B*s > .12) & (p.B*s < .12+np.interp(p.A, [9.85, 10.05, 14.35], [.35, .55, .06])); p.lower(t, .12, .05, mat=bk)
    for s in (1, -1): p.line([(9.45, 1.0*s), (9.7, .75*s), (9.6, .3*s)], .07, .03, taper=.2)

@weapon('c10w07')
def mirage(w):
    """A long glaive: blade tempered twilight blue with a white edge, indigo shaft in gold rings, scarlet cord grip and streamer."""
    nv = lacquer((.04, .17, .36), paint=.3, rough=.16, sheen=.4); au = gold((1, .74, .14)); rd = cord((.6, .12, .1), paint=.1); sv = steel((.62, .62, .63)); ed = blade((.88, .9, .93), paint=.3); bl = dyed((.06, .25, .52), metal=.45, rough=.24, paint=.7)
    shaft(w, 'shaft', [(-1.3, .28), (7.6, .28)], nv); [collar(w, x, .28, au, .16, .05) for x in (-1.2, 2.35, 3.62, 4.88, 6.18)]; collar(w, 7.45, .28, au, .28, .08); g = shaft(w, 'grip', [(-8.15, .3), (-4, .33), (-1.2, .3)], rd, fine=.06); g.wrap(.27, .06, kind='spiral', gap=.06, over=.2, under=cloth((.08, .02, .02)))
    w.lathe('butt', [(-9.82, 0), (-9.1, .4), (-9.02, .4)], sv, n=8, seg=24); w.lathe('butt.ring', [(-9.1, .38), (-9.08, .52), (-8.8, .5), (-8.76, .4)], au, seg=28); w.lathe('butt.cone', [(-8.8, .42), (-8.2, .33), (-8.05, .31), (-8.02, .26)], sv, seg=24); w.lathe('knob', [(7.5, .18), (7.55, .28), (7.7, .33), (7.85, .28), (7.95, .18)], sv, smooth=True, seg=22)
    p = blade_of(w, w.mask(piece=[2]), bl, T=lambda a, b: np.interp(a, [7.8, 8.6, 14.8], [.3, .24, .1]), sharp=lambda a, b, na, nb: nb < -.3, back=lambda a, b, na, nb: nb > -.3, grind=.42, edge=.07, corner=32, rnd=.07); d = p.edges(lambda a, b, na, nb: nb < -.3); wv = .36+.05*np.sin(p.A*2.6)+.03*np.sin(p.A*6.3+1); p.paint(d < wv, ed); p.h -= .005*sm((wv+.015-d)/.015); p.line([(8.6, .12), (10.2, .42), (11.8, .46), (13.4, .2), (14.4, -.1)], .09, .035, taper=.12)
    ribbon(w, 'streamer', [(7.2, -.3), (6.4, -.42), (5.4, -.5), (4.5, -.46), (3.9, -.38)], .22, cloth((.6, .09, .08), paint=.2), .0, .04, .35)

@weapon('c10w08')
def terra_sword(w):
    """An anchor of gold holding the deep sea: navy enamel, scarlet runes, a shaft of vermilion and ivory with carved cuffs."""
    au = gold((.9, .74, .36), gk=.5, paint=.4); nv = enamel((.07, .18, .37), paint=.5, rough=.14, sheen=.3); rd = lacquer((.52, .11, .07), paint=.3, rough=.2, sheen=.3); iv = leather((.83, .75, .68), paint=.2); ro = gem((.86, .1, .04), glow=.55); og = wood((.6, .3, .06), paint=.4)
    shaft(w, 'shaft', [(-8.0, .4), (-4.6, .38), (0, .27), (2.6, .34), (7.0, .4)], rd, smooth=True, seg=24); g = shaft(w, 'grip', [(-3.35, .345), (0, .295), (1.5, .32)], iv, smooth=True, seg=22); g.wrap(.36, .025, kind='spiral', gap=.04, over=.5)
    for a0, a1 in ((-4.55, -3.35), (1.5, 2.65)):
        q = shaft(w, f'cuff{a0}', [(a0, .38), (a1, .37)], og, seg=24); z = np.abs(((q.TH/(2*np.pi)*8) % 1)-.5)*2; m = (q.X-a0-.25)/(a1-a0-.5); q.lower((np.abs(m-z) < .12) & (m > 0) & (m < 1), .03, .03, mat=lacquer((.04, .03, .02))); [collar(w, x, .38, au, .2, .05) for x in (a0+.06, a1-.06)]
    w.lathe('finial', [(-9.95, 0), (-9.1, .42), (-8.95, .36), (-8.75, .2), (-8.6, .26), (-8.45, .24), (-8.1, .46), (-7.75, .46), (-7.7, .36)], au, n=8, seg=32); w.lathe('head', [(5.95, .36), (6.0, .44), (6.4, .42), (6.8, .34), (7.0, .28), (7.1, .34), (7.45, .6), (7.75, .52), (7.95, .26)], au, n=8, seg=32); w.lathe('neck', [(7.8, .22), (8.0, .28), (9.0, .42), (9.5, .36)], nv, seg=26).flutes(6, .04, pow=3, twist=.5)
    p = blade_of(w, w.mask(piece=[3]), au, T=lambda a, b: np.interp(a, [8.9, 10, 13.5, 15.8], [.34, .32, .22, .05])*np.clip(1-.12*np.abs(b), .6, 1), sharp=lambda a, b, na, nb: (a > 10.9) | (np.abs(b) > 1.4), back=lambda a, b, na, nb: (a < 10.9) & (np.abs(b) < 1.4), grind=.3, edge=.06, corner=32, rnd=.08)
    r = p.near((165, 40, 25), 62, clean=.03) & (np.abs(p.B) < .6); m = p.tidy(p.near((30, 45, 85), 52, clean=.06) | r, .1) & (p.d > .12); p.lower(m, .07, .06, mat=nv); p.lower(r & (p.sdf(m) > .03), -.035, .035, mat=ro)
    w.tube('string', [(6.95, .3, .1), (6.5, .55, .18), (5.95, .7, .16), (5.75, .68, .1)], (.04, .04, .04), cord((.5, .12, .08), paint=0), seg=8); t = w.tube('tassel', [(5.85, .7, .12), (5.6, .7, .02), (5.14, .72, -.02)], [(0, .06), (.15, .12), (.8, .2), (1, .17)], cloth((.6, .52, .45), paint=0, grain='twist'), seg=18); t.flutes(14, .05)

@weapon('c10w09')
def hercules(w):
    """Gold and royal blue: two great crescents swept from a carved palm leaf, faceted bosses down the shaft, a long gold spike."""
    au = gold((.94, .74, .24), paint=.4, gk=.5); pa = gold((1., .86, .56), paint=0, rough=.24, grain=None, low=.02, metal=.8); nv = lacquer((.02, .09, .34), paint=.3, rough=.14, sheen=.5); og = enamel((.62, .35, .04), rough=.2); k8 = dict(n=8, seg=32)
    shaft(w, 'shaft', [(-5.8, .34), (5.7, .33)], nv, seg=24)
    for a0, a1 in ((-3.5, -1.8), (2.0, 3.7)):
        q = shaft(w, f'cuff{a0}', [(a0, .37), (a1, .37)], au, seg=24); z = np.abs(((q.TH/(2*np.pi)*4) % 1)-.5)*2; m = (q.X-a0-.3)/(a1-a0-.6); q.lower((z > 1-m) & (m > 0) & (m < 1) & (z > .06), .035, .04, mat=og); [collar(w, x, .37, au, .2, .06) for x in (a0+.08, a1-.08)]
    w.lathe('tail', [(-10.05, 0), (-7.7, .28), (-7.35, .16)], pa, n=4, seg=20); w.lathe('boss1', [(-7.4, .1), (-7.3, .2), (-6.82, .6), (-6.34, .2), (-6.2, .2), (-5.82, .4), (-5.66, .4), (-5.62, .32)], au, **k8); w.lathe('boss2', [(5.6, .32), (5.64, .4), (6.4, .44), (6.8, .2), (6.95, .2), (7.3, .6), (7.75, .22), (7.9, .24), (8.2, .41), (8.6, .3), (8.8, .2)], au, **k8)
    p = blade_of(w, w.mask(piece=[5]), au, T=lambda a, b: np.interp(np.abs(b), [0, 1.2, 1.8, 2.8], [.34, .26, .2, .04]), sharp=lambda a, b, na, nb: np.abs(b) > 2.05, back=lambda a, b, na, nb: np.abs(b) < 1.9, grind=.5, edge=.07, corner=28, rnd=.07); cr = np.abs(p.B) > np.interp(p.A, [6.3, 8.2, 9.2, 10.5, 11.5, 12.6], [2.05, 1.95, 1.75, 1.5, 1.45, 1.4]); p.lower(cr, -.03, .05, mat=pa); c = p.tidy(p.dark(88, 1.6), .04) & ~cr & (p.A > 8.9); p.lower(c, .07, .05, mat=gold((.45, .25, .05), rough=.5)); p.line([(8.9, 0), (10.6, 0)], .1, -.04, taper=.4)
    for s in (1, -1): p.line([(6.9, 2.35*s), (8.4, 2.35*s), (10, 2.2*s), (11.8, 1.8*s)], .08, .03, taper=.25)
    w.lathe('spike', [(10.1, .2), (10.5, .28), (11.15, .5), (11.5, .28), (13.7, .18), (14.4, .36), (15.75, 0)], pa, n=4, seg=24, flat=.7)

@weapon('c10w10')
def babel(w):
    """A pillar of the old tower: pale bronze cut like stone, turquoise windows, a spiked drum, a shaft bound in inscribed linen."""
    br = bronze((.74, .56, .34), paint=.5, rough=.36, edge=(.98, .84, .6)); tq = gem((.06, .66, .78), glow=.35, paint=.2); ln = cloth((.76, .67, .56), paint=.7); dk = leather((.28, .24, .21), paint=0)
    w.lathe('tail', [(-9.6, 0), (-7.45, .56), (-7.1, .34), (-6.95, .34), (-6.45, .9), (-5.95, .32), (-5.75, .32)], br, n=8, seg=32); s = shaft(w, 'shaft', [(-5.8, .36), (-5.15, .47), (-2.5, .4), (-.2, .3), (3.0, .34), (4.0, .42)], ln, seg=24, smooth=True, fine=.07); s.wrap(.46, .04, kind='spiral', gap=.05, over=.45, under=dk, span=(-5.1, 3.0)); s.lower(s.tidy(s.dark(62, 1.4) & (np.abs(s.X+1) < 4), .03), .03, .03, mat=dk); s.paint((s.X > -.6) & (s.X < .4), dk); w.lathe('foot', [(-5.9, .32), (-5.8, .44), (-5.3, .52), (-5.05, .52), (-5.0, .44)], br, n=8, seg=32)
    w.lathe('neck', [(3.0, .34), (3.06, .42), (4.8, .58), (5.0, .56), (5.55, .34), (5.7, .34)], br, n=8, seg=32); c = w.lathe('capital', [(5.45, .36), (5.65, .66), (5.95, .8), (6.1, .98), (6.22, .98), (7.95, .68), (8.0, .5)], br, n=8, seg=48, pw=3.); z = np.abs(((c.TH/(2*np.pi)*8) % 1)-.5); c.lower((z < .34) & (c.X > 6.36) & (c.X < 7.8), .07, .05, mat=tq); c.ring(5.8, .07, -.04); c.ring(6.02, .05, -.03)
    d = w.lathe('drum', [(7.8, .4), (7.8, 1.14), (7.88, 1.26), (8.76, 1.26), (8.85, 1.14), (8.85, .4)], br, seg=48, n=0); d.h -= .03*(np.abs(np.abs(d.X-8.325)-.36) < .03)
    for e in range(6):
        t = e*math.pi/3; n = np.array([0, math.cos(t), math.sin(t)]); P = lambda r: tuple(np.array([8.325, 0, 0])+n*r); w.tube(f'spike{e}', [P(1.12), P(1.92)], [(0, .38), (.1, .38), (1, 0)], br, n=4, smooth=False, seg=16); w.tube(f'seat{e}', [P(1.1), P(1.3)], [(0, .42), (.5, .42), (1, .3)], br, seg=20, smooth=False)
    w.lathe('throat', [(8.8, .4), (9.0, .28), (9.5, .26), (9.9, .34)], br, n=4, seg=24); p = w.lathe('head', [(9.6, .25), (10.65, 1.15), (11.0, 1.08), (16.04, 0)], br, n=4, seg=32, pw=2); q = np.abs(((p.TH/(2*np.pi)*4) % 1)-.5); p.h -= .16*np.clip(p.rb, 0, 1)*sm((.3-np.abs(q-.0))/.25)*(p.X > 10.4); p.h += .05*np.exp(-(q/.03)**2)*(p.X > 10.6)*np.clip(p.rb*2, 0, 1)

@weapon('c10w12')
def five_foot_nail(w):
    """A shipwright's nail grown to a spear: hammered square head, ribbed grip, forged flats, rust creeping from the middle."""
    ir = iron((.29, .26, .235), rough=.62, spot=.15, paint=.5, gk=.5, low=.06, edge=(.42, .4, .37), edgek=.4); ru = rust((.27, .17, .12), paint=.6, spot=.5)
    h = w.lathe('head', [(-9.57, 0), (-9.57, .68), (-9.54, .75), (-9.46, .78), (-9.4, .78), (-9.35, .72), (-9.3, .5), (-9.05, .33)], ir, seg=34); h.h += .02*np.sin(h.TH*3+1)+.014*np.sin(h.TH*7); s = shaft(w, 'shank', [(-9.15, .33), (-8.9, .32), (8.0, .3)], ir, seg=22, n=0, fine=.07)
    for a0, a1 in ((-9.0, -7.3), (-3.9, -.5)): on = sm((s.X-a0)/.2)*sm((a1-s.X)/.4); s.h -= on*.028*np.maximum(np.abs(np.sin((s.X*3.4+s.TH*1.0)*1.5))**8, 0); s.h -= on*.018*np.abs(np.sin((s.X*3.4-s.TH*1.0)*1.5))**10
    s.paint(s.near((85, 50, 38), 19, clean=.1), ru); s.h += .012*np.sin(s.X*2.3+np.sin(s.TH*2))*np.cos(s.TH*2+s.X*.7); w.lathe('point', [(7.9, .29), (8.05, .34), (8.15, .33), (9.34, 0)], ir, n=4, seg=20)

@weapon('c10w13')
def cactus(w):
    """A barrel cactus on a pole: ribbed living flesh, yellow thorns in woolly pads, zebra-hide grip, a wine-red shaft."""
    gr = plant((.24, .58, .22), hue=.5, paint=.6, rough=.34, sheen=.3); th = horn((.72, .66, .1), paint=0, rough=.3, edge=(.95, .9, .5)); wn = lacquer((.34, .04, .13), paint=.2, rough=.2); au = gold((.85, .78, .14)); wool = cloth((.8, .78, .6), paint=0, rough=.95)
    shaft(w, 'shaft', [(-9.3, .26), (5.1, .29)], wn)
    for a0, a1 in ((-8.4, -3.1), (1.6, 3.95)):
        z = shaft(w, f'zebra{a0}', [(a0, .3), (a1, .31)], hide((.82, .81, .79), paint=.2, rough=.7), seg=22); v = np.sin(z.X*5.2+1.1*np.sin(z.TH+z.X*.6)+.6*np.sin(z.TH*2)); z.lower(v > .25, .012, .04, mat=hide((.05, .05, .055), paint=0, rough=.6)); [collar(w, x, .3, au, .18, .05) for x in (a0, a1)]
    w.lathe('tail', [(-9.7, 0), (-9.7, .3), (-9.64, .34), (-9.35, .34), (-9.3, .28)], wn, seg=22); w.lathe('tail2', [(-9.32, .28), (-9.25, .3), (-8.95, .16), (-8.85, .16), (-8.5, .3), (-8.45, .28)], gr, seg=22); collar(w, -8.9, .16, au, .16, .05)
    w.lathe('disc', [(4.38, .3), (4.38, 1.28), (4.44, 1.38), (4.49, 1.4), (4.54, 1.38), (4.6, 1.28), (4.6, .3)], au, seg=48)
    b = w.lathe('flesh', [(7.14-2.2*math.cos(t), max(1.98*math.sin(t)**.82, 0)) for t in np.linspace(0, math.pi, 25)], gr, smooth=True, seg=64, art='near'); r = np.cos(b.TH*12); b.h += .13*(np.abs(np.cos(b.TH*6))-.6)*np.clip(b.rb/1.2, 0, 1)
    for k, q in enumerate(w.ps):
        if len(q['F']) != 3: continue
        F, V = q['F'], q['abc']; n = np.bincount(F.ravel(), minlength=len(V)); t = int(np.argmax(n)); m = V[[i for i in range(len(V)) if i != t]].mean(0); d = V[t]-m; w.tube(f'thorn{k}', [tuple(m-d*.1), tuple(m+d*.45), tuple(V[t])], [(0, .2), (.15, .17), (.6, .08), (1, 0)], th, seg=12, art=False); w.tube(f'pad{k}', [tuple(m-d*.08), tuple(m+d*.14)], [(0, .3), (.6, .27), (1, .16)], wool, seg=14, art=False)
    w.lathe('tip.neck', [(9.2, .3), (9.3, .24), (9.6, .2), (9.65, .24)], wn, seg=22); w.lathe('tip', [(9.6, .2), (9.65, .26), (10.35, .44), (10.45, .4), (10.8, .32), (10.86, .28), (11.71, 0)], gr, n=8, seg=24); collar(w, 10.62, .34, au, .42, .05)
