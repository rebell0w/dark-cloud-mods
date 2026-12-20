from common import *
W, weapon = registry()
def dagger_hilt(w, steel=steel, strap=(.5, .27, .1), stone=(.62, .03, .06)):
    g = w.poly([(.57, .0), (.585, .2), (.62, .34), (.68, .46), (.78, .49), (.88, .46), (.935, .34), (.96, .2), (.97, 0)], corner=60, mirror=True)
    iron_ = steel((.34, .42, .52), rough=.34, paint=.5, edge=(.7, .78, .88)); p = w.plate('guard', g, .17, iron_); p.round(.11); p.line([(.63, -.3), (.715, -.12), (.715, .12), (.63, .3)], .075, -.045, taper=.2, mat=steel((.9, .92, .97), paint=0)); p.line([(.94, -.3), (.885, -.12), (.885, .12), (.94, .3)], .06, -.045, taper=.2, mat=steel((.9, .92, .97), paint=0))
    w.gem('drop', (.78, .37, .13), .07, steel((.97, .98, 1), rough=.18, paint=0), h=.075, rb=.085).mirror('b'); w.gem('boss', (.80, 0, .15), .06, steel((.97, .98, 1), rough=.18, paint=0), h=.07, rb=.13); w.gem('tear', (.655, .285, .1), .045, steel((.97, .98, 1), rough=.18, paint=0), h=.06, rb=.04).mirror('b'); w.gem('bead', (.79, .205, .145), .04, steel((.93, .95, 1), rough=.18, paint=0), h=.06, rb=.045).mirror('b')
    p = w.lathe('grip', [(-.6, .235), (-.2, .2), (.2, .165), (.57, .14)], leather(strap, paint=0), flat=.86, seg=20, fine=.035); p.wrap(.4, .036, span=(-.46, .52), kind='cross', gap=.1, over=.1, starts=2, under=leather((.06, .03, .02))); p.ring(-.52, .1, .03)
    w.lathe('collar', [(.49, .15), (.5, .185), (.55, .19), (.58, .16)], steel(), flat=.86, seg=20)
    w.lathe('cap', [(-.66, .2), (-.655, .25), (-.62, .28), (-.57, .28), (-.54, .24)], steel((.5, .56, .66)), flat=.86, seg=20)
    w.lathe('stone', [(-.76, 0), (-.75, .075), (-.7, .165), (-.64, .215), (-.6, .21)], gem((.62, .02, .07), glow=.08), smooth=True, flat=.86, seg=20, art=False)

@weapon('c01w01')
def dagger(w):
    """Curved hunting blade with a horned back, steel guard with round studs, leather grip, red stone in the pommel."""
    out = w.trace(w.mask(a=(.93, None)), corner=42, soft=[(4.2, -.6), (2.8, -.68)], hard=[(1.5, .77), (1.56, .45)])
    p = w.plate('blade', out, w.thick(1.1, 5.9, 9), blade()); edge = lambda a, b, na, nb: (nb < -.25) & (a > 1.05) | (nb < 0) & (a > 4.5); back = lambda a, b, na, nb: (nb > .2) | (na < -.5)
    p.bevel(.42, .02, edge, shape=.8); p.bevel(.06, .004, edge); p.round(.05, back); p.bevel(.16, .055, back, shape=.8)
    p.line([(.95, -.1), (1.6, -.1), (2.5, -.13), (3.4, -.12), (4.3, -.03), (5.2, .16)], .3, .042, taper=.25); p.line([(1.12, -.35), (1.25, .1), (1.4, .42), (1.5, .68)], .16, .03, taper=.35)
    dagger_hilt(w)

@weapon('c01w00')
def dagger_broken(w):
    """The Dagger after its last fight: point gone, edge chipped, cracks running through a dull blade."""
    out = w.trace(w.mask(a=(.93, None)), corner=24, eps=.01); mat = blade((.5, .49, .46), rough=.42, spot=.25, worn=.9, edge=(.8, .78, .74), grain='forge')
    p = w.plate('blade', out, w.thick(1.1, 4.7, 9), mat, step=.05); edge = lambda a, b, na, nb: (nb < -.4) & (a > 1.05); back = lambda a, b, na, nb: (nb > .3) | (na < -.6)
    p.bevel(.42, .03, edge, shape=.8); p.bevel(.07, .01, edge); p.round(.045, back)
    p.line([(.95, -.1), (1.6, -.1), (2.5, -.13), (3.1, -.13)], .3, .04, taper=.25)
    for c in ([(3.45, -.42), (3.42, -.2), (3.5, 0), (3.46, .13), (3.62, .24)], [(3.46, .12), (3.2, .1)], [(3.42, -.2), (3.2, -.13), (2.95, -.2)], [(3.42, -.22), (3.68, -.12), (4.0, .02), (4.4, .05), (4.75, .12)], [(3.42, -.25), (3.2, -.36), (3.1, -.5)], [(3.7, -.45), (4.1, -.4), (4.5, -.24), (4.9, -.2)], [(1.5, .5), (1.62, .38), (1.6, .25)], [(1.55, -.47), (1.6, -.3)]): p.line(c, .05, .055, taper=.5, mat=rust((.16, .12, .09)), smooth=False)
    dagger_hilt(w, steel=lambda tint=None, **k: steel(tint, **{**k, 'rough': .5, 'spot': .35, 'worn': .9}), strap=(.4, .22, .09))

@weapon('c01w02')
def baselard(w):
    """Long pale blade with a hooked back, blue cord grip, faceted pommel with a blue cloth tied behind it."""
    pale = blade((.95, .9, .78), cav=(.6, .47, .22), cavk=.9, edge=(1, .97, .86)); sharp = lambda a, b, na, nb: (nb < -.1) & (a > .85) | (na > .5) & (a > 7) | (nb > .1) & (a > 6.75)
    p = blade_of(w, w.mask(a=(.62, None)), pale, sharp=sharp, back=lambda a, b, na, nb: (a < 6.6) & (nb > .1) | (na < -.5), grind=.4, hard=[(6.5, 1.6), (6.62, .95)], soft=[(1.5, -.48), (5.6, .62), (4.5, -.53)])
    p.line([(.8, -.06), (2, -.1), (3.6, -.1), (5, -.02), (6.1, .2), (7, .55), (7.7, 1.05)], .24, .04, taper=.2); p.line([(5.5, .06), (6.1, .5), (6.42, 1.05), (6.5, 1.45)], .2, .035, taper=.35)
    p = w.lathe('collar', [(.44, .16), (.46, .235), (.56, .25), (.6, .3), (.72, .34), (.8, .31)], bronze((.5, .42, .22)), flat=.62, seg=24); p.ring(.5, .07, .03, mat=gold())
    p = rod(w, 'grip', -.86, .47, cloth((.16, .24, .45), paint=.2), n=7, seg=22, fine=.035); p.wrap(.165, .05, kind='ring', gap=.1, over=0, under=cloth((.05, .08, .2)))
    w.lathe('pommel', [(-1.38, 0), (-1.3, .1), (-1.12, .37), (-1.02, .33), (-.9, .24), (-.85, .2)], pale, n=6, flat=.8, seg=24)
    p = w.plate('tail', w.poly([(-.84, .18), (-.88, .3), (-1.02, .44), (-1.22, .6), (-1.2, .46), (-1.12, .34), (-1.0, .24), (-.92, .14)], corner=60), .045, cloth((.16, .24, .45), paint=0), c0=.1); p.round(.03); p.line([(-.86, .25), (-1.0, .36), (-1.2, .54)], .06, .02); p.line([(-.88, .2), (-1.02, .3), (-1.16, .42)], .05, .018)
    w.tube('knot', [(-.9, .12, .2), (-.88, .24, .12), (-.86, .26, -.04)], (.04, .06, .04), cloth((.16, .24, .45), paint=0), seg=12)

@weapon('c01w03')
def gladius(w):
    """Broad leaf blade of blue steel with a raised spine, banded shoulders, brown leather grip, cut steel pommel."""
    bl = blade((.9, .95, 1.), cav=(.3, .4, .54), paint=.6); st = steel((.62, .73, .86), cav=(.14, .22, .35))
    p = blade_of(w, w.mask(a=(1.12, None)), bl, sharp=lambda a, b, na, nb: a > 1.75, back=lambda a, b, na, nb: a < 1.75, grind=.46, edge=.06, hard=[(7.15, 0)], shape=.9, rnd=.06)
    p.line([(1.75, 0), (3, 0), (4.4, 0), (5.7, 0)], .26, .03, taper=.15, flat=.3); p.line([(1.72, 0), (3, 0), (4.4, 0), (5.6, 0)], .13, -.06, taper=.12, mat=blade((.85, .91, 1), paint=.2))
    for s in (1, -1): p.line([(1.74, .1*s), (1.66, .4*s), (1.5, .72*s), (1.46, .97*s)], .13, .035, taper=.2); p.line([(1.3, .0), (1.3, .5*s), (1.26, .85*s)], .08, .03, taper=.2)
    g = w.plate('shoulder', w.poly([(.72, 0), (.73, .24), (.84, .3), (1.0, .55), (1.22, .88), (1.26, .6), (1.28, 0)], corner=50, mirror=True), .25, st); g.round(.06); g.line([(1.16, -.9), (1.16, 0), (1.16, .9)], .075, .05, mat=steel((.12, .17, .27), paint=0)); g.line([(.86, -.4), (.86, .4)], .05, .025); g.line([(.99, -.6), (.99, 0), (.99, .6)], .05, -.02)
    w.gem('boss', (1.72, 0, .13), .15, steel((.75, .85, 1), rough=.18), h=.11, rb=.15, cut='facet')
    grip(w, -.9, .6, leather((.5, .24, .09), paint=.2), leather((.06, .03, .02)), pitch=.34, depth=.04, gap=.14, start=-.97, to=.74)
    w.lathe('ferrule', [(.62, .2), (.63, .28), (.72, .29), (.76, .26)], st, flat=.75, seg=22); w.lathe('ferrule2', [(-1.02, .2), (-1.01, .27), (-.93, .27), (-.92, .2)], st, flat=.75, seg=22)
    w.lathe('pommel', [(-1.48, 0), (-1.42, .1), (-1.27, .37), (-1.12, .31), (-.99, .22)], st, n=8, flat=.82, seg=24)

@weapon('c01w04')
def wise_owl(w):
    """An owl's head for a guard with its wings spread across it, a feathered blade with a blue cutting edge, oak grip, gold claw pommel."""
    grey = blade((.88, .87, .83), cav=(.42, .41, .39), rough=.28); blue = dyed((.24, .45, .55), metal=.7, rough=.28); br = feather((.68, .64, .58), cav=(.24, .22, .2), paint=.5)
    m = w.mask(a=(1.85, None), poly=[(1.8, -.55), (1.8, .46), (4, .6), (5, 2), (8.2, 2), (8.2, -.9), (2.2, -.6)])
    p = blade_of(w, m, grey, sharp=lambda a, b, na, nb: (nb < -.2) | (a > 7), back=lambda a, b, na, nb: (nb > .1) & (a < 7.2), grind=.2, edge=.05, corner=30, rnd=.04)
    p.lower(p.B < np.interp(p.A, [1.9, 7.4, 8.0], [-.16, -.12, -.2]), -.02, .03, mat=blue)
    for c in ([(4.3, .1), (5, .42), (5.45, .85), (5.52, 1.3)], [(4.2, .02), (5.2, .25), (5.95, .75), (6.25, 1.35)], [(4.3, -.06), (5.5, .1), (6.5, .6), (7.02, 1.4)], [(4.6, -.12), (5.9, -.04), (7, .35), (7.75, 1.15)]): p.line(c, .1, .035, taper=.3)
    for c in ([(4.9, .3), (5.4, .62), (5.7, 1.0)], [(5.3, .18), (6.1, .6), (6.5, 1.15)], [(5.8, .06), (6.8, .5), (7.3, 1.15)]): p.line(c, .05, .015, taper=.4)
    p.line([(1.9, .28), (3.2, .28), (4.4, .3)], .1, .03, taper=.2)
    head = w.plate('head', w.poly([(.76, 0), (.78, .34), (.9, .56), (1.2, .62), (1.5, .56), (1.78, .42), (2.02, .1), (2.03, 0)], corner=50, mirror=True), .27, feather((.2, .36, .44), paint=.15)); head.round(.2)
    for s in (1, -1):
        w.lathe(f'socket{s}', [(-.02, .24), (.05, .225), (.07, .2), (.06, .17)], hide((.12, .2, .26), paint=0), axis='c', org=(1.15, .27*s, .24), art=False, seg=20, smooth=True).mirror('c')
        w.gem(f'eye{s}', (1.16, .27*s, .27), .185, enamel((.96, .95, .9), rough=.1, paint=0, cavk=0), h=.1); w.gem(f'pupil{s}', (1.12, .265*s, .325), .135, gem((.015, .015, .02), glow=0, rough=.04), h=.065)
        f = w.plate(f'brow{s}', w.poly([(1.16, .07*s), (1.0, .23*s), (.84, .36*s), (.69, .44*s), (.8, .6*s), (.9, .78*s), (.94, .6*s), (1.03, .5*s), (1.07, .32*s), (1.13, .13*s)], corner=50), .43, br); f.round(.06); f.line([(1.1, .14*s), (.97, .4*s), (.89, .7*s)], .04, .03); f.line([(1.06, .18*s), (.9, .4*s), (.8, .54*s)], .04, .03)
    b_ = w.plate('beak', w.poly([(1.27, 0), (1.4, .12), (1.54, .155), (1.68, .11), (1.82, .0)], corner=50, mirror=True), .46, gold((.95, .58, .12), rough=.3, metal=.25, paint=0, hue=0)); b_.bevel(.15, .2, shape=.6); b_.line([(1.3, 0), (1.78, 0)], .025, .018)
    wing = w.trace(w.mask(poly=[(.85, 1.8), (1.35, .85), (1.43, .5), (1.4, .25), (1.28, .05), (1.5, .16), (1.72, .3), (1.88, .42), (2.25, .9), (2.2, 1.3), (1.7, 1.75)]), corner=45)
    f = w.plate('wing', wing, (lambda d: lambda a, b: np.maximum(d(a, b), .33*np.clip((.75-np.abs(b))/.3, 0, 1)))(w.depth(.08)), br); f.round(.05)
    for c in ([(1.5, .25), (1.72, .95), (1.5, 1.35), (1.15, 1.52)], [(1.6, .28), (1.85, .95), (1.72, 1.3), (1.48, 1.6)], [(1.7, .34), (1.98, .95), (1.98, 1.25), (1.85, 1.45)], [(1.62, .5), (1.55, .95), (1.35, 1.25), (1.05, 1.45)]): f.line(c, .07, .04, taper=.25)
    f.mirror('b')
    p = rod(w, 'grip', -1.08, .55, wood((.44, .28, .13), paint=.35), n=7, seg=22, to=.74); p.line([(.0, .1), (1.7, .1)], .04, .02); p.ring(-.93, .07, .03, mat=leather((.12, .07, .04)))
    w.lathe('ferrule', [(.6, .2), (.61, .27), (.72, .27), (.76, .2)], gold((.85, .6, .2)), flat=.9, seg=22)
    claw = gold((.86, .6, .22)); p = rod(w, 'pommel', -1.68, -1.12, claw, n=8, seg=24); p.flutes(6, .05, span=(-1.62, -1.2), pow=3); w.lathe('pommel.end', [(-1.72, 0), (-1.71, .09), (-1.66, .13)], claw, seg=16)

@weapon('c01w05')
def crysknife(w):
    """A wavy blade of dark blue crystal in a silver edge, red runes burning in it, a hooked iron guard and a carved horn handle."""
    sil = blade((.7, .74, .84), cav=(.25, .28, .4)); glass_ = gem((.16, .24, .46), rough=.12, glow=.05, hue=1., paint=.9); m = w.mask(piece=[0], a=(1.05, None))
    p = blade_of(w, m, sil, sharp=lambda a, b, na, nb: (np.abs(nb) > .1) & (a > 1.5) | (a > 6), back=lambda a, b, na, nb: a < 1.2, grind=.18, edge=.04, corner=44, shape=.9)
    core = np.where(p.ins, p.near(w.colour(2.9, .35), 60, clean=.08) | (p.d > .22), 0) > 0; p.lower(core & (p.d > .12), .035, .04, mat=glass_)
    red = p.near((210, 20, 45), 75, clean=.02); p.lower(red & core, .03, .03, mat=gem((.92, .02, .16), glow=.6, rough=.3))
    gr = steel((.8, .8, .79), rough=.32); g = w.plate('guard', w.trace(w.mask(piece=[2]), corner=40, eps=.02), .3, gr); g.round(.07); g.line([(.2, -1.36), (.75, -1.2), (1.0, -.85), (1.0, 0), (1.0, .95), (1.45, 1.0)], .07, .04)
    w.rivets('rivet', [(1.0, .97), (1.0, -.72)], .07, steel(), c=.3, h=.05)
    h = form(w, w.mask(piece=[1], a=(None, .56)), horn((.55, .41, .22), paint=.5), 'grip', sig=.07, r=.17, corner=48, least=.05); h.mesh = 1
    for q in ([(-1.7, .35), (-1.35, .1), (-1.2, -.28)], [(-1.45, .5), (-1.05, .2), (-.9, -.28)], [(-.9, .3), (-.65, 0), (-.5, -.28)], [(-.5, .28), (-.25, 0), (-.1, -.26)], [(0, .24), (.2, 0), (.3, -.22)]): h.line(q, .06, .025, taper=.3)
    for nm, pr in (('bolster', [(.46, .17), (.5, .22), (.58, .3), (.66, .22), (.72, .17), (.88, .16)]),): q = w.lathe(nm, pr, gr, flat=.9, seg=22); q.mesh = 1

@weapon('c01w06')
def antique(w):
    """A gilded ceremonial sword: double-flared blade with a dark green panel of raised glyphs, flat cross plate, ringed grip, fan pommel with three dark stones."""
    au = oldgold((.9, .79, .55), edge=(1, .95, .8), cav=(.34, .24, .12)); tan = bronze((.6, .42, .24)); green = enamel((.12, .2, .12), rough=.32)
    p = blade_of(w, w.mask(a=(.84, None)), au, sharp=lambda a, b, na, nb: True, grind=.16, edge=.04, corner=34)
    pan = (p.near(w.colour(3, .0), 40, clean=.1) | p.dark(95)) & (p.d > .12); pan = p.tidy(pan, .15); p.lower(pan, .04, .03, mat=green); gl = p.bright(118, 2) & (p.sdf(pan) > .03); gl = p.tidy(gl, .02); p.lower(gl, -.035, .025, mat=gold((.9, .74, .38)))
    g = w.plate('cross', w.trace(w.mask(a=(.6, .86)), corner=40), .3, au); g.round(.06); g.line([(.75, -2), (.75, 0), (.75, 2)], .05, .03)
    p = rod(w, 'grip', -1.2, .55, tan, n=8, seg=24, pw=3., start=-1.32, to=.66)
    for x in (-1.2, -.92, -.35, .13, .6): p.ring(x, .09, .03, mat=au)
    q = form(w, w.mask(a=(None, -1.28)), au, 'pommel', r=.06); q.rim(.06, .015, .03); gs = gem((.04, .12, .1), glow=.05)
    w.gem('stone', (-1.53, 0, .21), .12, gs, h=.08); [w.gem(f'drop{s}', (-1.53, .31*s, .21), .065, gs, h=.05, rb=.1) for s in (1, -1)]

@weapon('c01w07')
def buster(w):
    """A two-tongued greatsword: the blade is split from the guard to its middle, gold fork guard, red cord, a five-sided ring for a pommel."""
    au = oldgold((.72, .58, .24)); navy = enamel((.05, .08, .28), metal=.5, rough=.25)
    p = blade_of(w, w.mask(a=(.93, None)), blade((.82, .86, .94)), sharp=lambda a, b, na, nb: np.abs(b) > .24, grind=.26, edge=.05, corner=15, e=.03)
    inner = p.edges(lambda a, b, na, nb: np.abs(b) < .24); p.lower((inner < .085) & (p.A < 4.2), .05, .03, mat=navy); p.line([(3.95, 0), (5, 0), (6.05, 0)], .17, .07, taper=.3, mat=navy, flat=.2); p.line([(6.2, 0), (7.2, 0), (8, 0)], .07, -.035, taper=.3)
    for s in (1, -1): p.line([(6.45, .1*s), (6.82, .3*s)], .08, .02, taper=.3)
    g = w.trace(w.mask(a=(.42, .98), cut=(np.abs(w.vb) < .16) & (w.va > .82) | (w.va > .95)), corner=38); g = w.plate('guard', g, .2, au); g.round(.07)
    for s in (1, -1): g.line([(.6, .25*s), (.66, .6*s), (.74, .92*s)], .1, .04, taper=.2); g.line([(.82, .3*s), (.85, .9*s)], .05, -.025, taper=.2)
    w.gem('boss', (.68, 0, .17), .12, au, h=.07); c = w.plate('claws', w.poly([(.6, 0), (.62, .16), (.95, .27), (1.22, .24), (.98, .13), (.84, 0)], corner=50, mirror=True), .215, au); c.round(.05)
    red = cord((.55, .13, .15), paint=0); p = grip(w, -.95, .4, red, cord((.2, .04, .05), paint=0), pitch=.085, depth=.03, kind='ring', gap=.12, over=0, to=.5, seg=20)
    w.lathe('cap', [(-1.07, .13), (-1.06, .19), (-.98, .21), (-.94, .16)], au, seg=20); w.lathe('collar', [(.38, .17), (.4, .23), (.47, .24), (.5, .2)], au, flat=.85, seg=20)
    r = form(w, w.mask(piece=[0]), au, 'ring', r=.05, corner=30); r.rim(.06, .025, .03)

@weapon('c01w08')
def kitchen(w):
    """A butcher's cleaver: black forge scale above, ground steel below, blood from its last job, plain riveted handle with a brass band."""
    st = steel((.62, .66, .73), rough=.34, paint=1., hue=1., metal=.45); scale = iron((.1, .25, .36), rough=.46, paint=1., hue=1., metal=.4, edge=(.5, .58, .66))
    m = w.mask(a=(.8, None)); p = w.plate('blade', w.trace(m, corner=20), .055, st, art=True); p.round(.02, lambda a, b, na, nb: (nb > .3) | (np.abs(na) > .5)); p.bevel(.62, .02, low, shape=.9); p.bevel(.06, .003, low)
    f = p.B-(-.86+.05*np.sin(p.A*2.1)+.035*np.sin(p.A*5.3+1)); p.paint(f > 0, scale); p.line([(.84, .22), (4.22, .22)], .03, .008)
    A = blur(p.art, 2.); red = p.tidy((A[..., 0] > 1.3*np.maximum(A[..., 1], A[..., 2])) & (A[..., 0] > 48), .04); p.lower(red, -.006, .03, mat=enamel((.42, .02, .03), rough=.14, paint=.7, hue=.6, low=.1))
    w.lathe('bolster', [(.7, .14, .09), (.74, .16, .1), (.84, .16, .07)], iron((.2, .24, .3)), seg=18)
    p = rod(w, 'handle', -.95, .42, wood((.42, .26, .13), paint=.2), n=5, pw=3., seg=22, start=-.97); p.ring(.4, .03, -.02); w.lathe('end', [(-1.0, 0), (-.995, .15), (-.96, .205)], wood((.38, .23, .12), paint=0), flat=.82, pw=3., seg=22)
    p = rod(w, 'band', .41, .69, oldgold((.78, .6, .32)), n=3, pw=3., seg=22, grow=1.04); p.ring(.46, .04, .012); p.ring(.65, .04, .012); w.rivets('rivet', [(-.6, 0), (-.2, 0), (.2, 0)], .05, oldgold(), c=.165, h=.03)

@weapon('c01w09')
def tsukikage(w):
    """Moon's shadow, a katana: wavy temper line, iron collar and blue cap with gold moons, teal silk over black skin, a gold disc guard."""
    up = blade((.7, .78, .83), rough=.3, paint=.4); dn = blade((.95, .97, .98), rough=.18, paint=.2)
    p = blade_of(w, w.mask(piece=[4], a=(1.4, None)), up, T=.1, sharp=lambda a, b, na, nb: (nb < -.2) | (a > 9) & (na > .3), back=lambda a, b, na, nb: (nb > .2) & (a < 9.3), grind=.4, edge=.07, corner=40, shape=.9)
    d = p.edges(lambda a, b, na, nb: (nb < -.2) | (a > 9) & (na > .3)); wav = .25+.045*np.sin(p.A*4.1)+.03*np.sin(p.A*9.7+.8)+.015*np.sin(p.A*23); p.paint(d < wav, dn); p.h -= .004*sm((wav+.012-d)/.012); p.line([(1.5, .16), (4, .2), (6.5, .27), (8.4, .42)], .06, .02, taper=.1)
    yl = gold((.95, .74, .2)); bk = lacquer((.05, .05, .055)); nv = lacquer((.04, .13, .27), rough=.2, paint=.1)
    g = w.lathe('tsuba', [(.9, .28), (.9, .86), (.93, .94), (1.03, .94), (1.06, .86), (1.06, .28)], yl, flat=.66, pw=3.4, seg=48); f = (g.rb < .78) & (g.rb > .3); g.lower(f, .035, .03, mat=nv); g.lower(f & (np.abs(np.sin(4*g.TH)) > .9) & (g.rb > .52), -.03, .02, mat=yl)
    h = rod(w, 'habaki', 1.06, 1.5, bk, n=3, pw=5., seg=24, mask=w.mask(piece=[3]), to=1.56); h.ring(1.12, .05, .015, mat=yl); h.ring(1.51, .05, .015, mat=yl)
    for s in (1, -1): q = w.plate(f'moon{s}', w.circle((1.3, 0), .15, 30, rb=.28), .03, yl, c0=.245*s, art=False); q.round(.02); q.lower(((q.A-1.35)/.09)**2+((q.B)/.155)**2 < 1, .025, .015, mat=bk)
    silk = cloth((.03, .33, .42), paint=0, rough=.6); p = rod(w, 'grip', -1.2, .85, silk, n=5, pw=2.6, seg=26, fine=.04, mask=w.mask(piece=[1]), grow=.92, to=.92); p.wrap(.73, .05, kind='cross', gap=.46, over=0, starts=2, under=hide((.84, .9, .92), paint=0, rough=.35, grain='stone', gk=.3)); p.lower(p.sdf(p.wrapk < .3) > .042, .012, .02, mat=lacquer((.02, .12, .15), rough=.25, paint=0))
    k = rod(w, 'kashira', -1.9, -1.22, nv, n=6, pw=4., seg=24, mask=w.mask(piece=[0])); k.ring(-1.25, .06, .02, mat=yl); k.ring(-1.56, .05, .016, mat=yl); w.lathe('kashira.end', [(-2.04, 0), (-2.0, .1, .06), (-1.89, .29, .19)], nv, pw=3., seg=24)
    for x, b in ((-1.4, .17), (-1.41, 0), (-1.4, -.17)):
        for s in (1, -1): q = w.plate(f'm{b}{s}', w.poly(moon(x, b, .07), corner=70), .02, yl, c0=.2*s, art=False); q.round(.012)

@weapon('c01w10')
def sunsword(w):
    """The desert king's sword: gold falcon wings, an eclipsed sun of black and amber glass in a gold ring, blue and gold rays, tiers of bronze reeds in a blue bed down the blade, a carved gold grip band, a lotus pommel."""
    au = gold((1., .81, .44), gk=.25, low=.012, worn=.1); blu = enamel((.035, .15, .31), rough=.2); sky = enamel((.12, .33, .52), rough=.16); red = lacquer((.33, .1, .09), rough=.26); dark = dyed((.12, .115, .07), rough=.4, paint=0); reed = oldgold((.66, .54, .3), rough=.32, paint=0); nie = lacquer((.04, .03, .02), rough=.5); C = 2.1
    th = np.array(w.thick(3.4, 10., 8)); p = blade_of(w, w.mask(a=(2.3, None), b=(-1.25, 1.25)), au, T=lambda a, b: np.interp(a, [2.4, 3.1, *th[1:, 0]], [.19, .22, *th[1:, 1]]), sharp=lambda a, b, na, nb: a > 3, grind=.3, edge=.05, corner=34)
    half = lambda q: inside([w.poly(q, corner=30, mirror=True)[0][0]], p.U, p.V, p.R, p.o)
    c = half([(2.3, 0), (2.3, .84), (2.58, .9), (3.1, .6), (3.6, .55), (4.5, .5), (5.5, .42), (6.5, .36), (7.5, .31), (8.2, .27), (8.55, .16), (8.8, 0)]); p.lower(c, .05, .035, mat=blu); p.lower(half([(2.3, 0), (2.3, .42), (3., .5), (3.6, .49), (4.4, .43), (4.75, .34), (6.4, .3), (6.75, .17), (8.2, .13), (8.68, 0)]), .025, .03, mat=dark)
    for a0, a1, b, hw in ((2.7, 4.72, 0, .12), (2.7, 4.62, .29, .115), (2.7, 4.62, -.29, .115), (4.74, 6.68, .165, .105), (4.74, 6.68, -.165, .105), (6.6, 8.6, 0, .115)):  # (the reeds stand in tiers: three, two, one)
        e = hw*np.clip((p.U-a0)/.14, 0, 1)**.5*np.clip((a1-p.U)/(.5*(a1-a0)), 0, 1)**.6; k = np.abs(p.V-b) < e; p.lower(k, -.012, .016, mat=reed); p.h += .065*np.sqrt(np.clip(1-((p.V-b)/np.maximum(e, 1e-3))**2, 0, 1))
    for g in (1, -1): p.lower(inside([np.array(lens(2.6, g*.56, 2.9, g*.79, .055))], p.U, p.V, p.R, p.o), -.045, .03, mat=au); p.line([(2.5, g*.86), (2.68, g*.98), (2.9, g*1.2)], .09, .06)
    t = np.radians(np.linspace(88, 272, 44)); q = np.radians(np.linspace(-80, 80, 26)); d = w.plate('disc', [np.vstack([np.column_stack([C+1.14*np.cos(t), 1.14*np.sin(t)]), np.column_stack([C+.74*np.cos(q), .74*np.sin(q)])])], .36, au); d.round(.05)
    r = np.hypot(d.A-C, d.B); an = np.degrees(np.arctan2(d.B, C-d.A)); d.lower((r > .7) & (np.abs(an) < 88), .035, .02, mat=blu); R = [s*x for s in (1, -1) for x in (18, 41, 66)]
    for x in R: u = r*np.sin(np.radians(an-x)); d.lower((np.abs(u) < .062+.03*(r-.76)) & (np.abs(an-x) < 40) & (r > .7), -.05, .025, mat=au)
    for x, m in ((0, .13), (29.5, .075), (-29.5, .075), (53.5, .075), (-53.5, .075), (79, .06), (-79, .06)): u = r*np.sin(np.radians(an-x)); k = np.clip(1-((r-.95)/.13)**2-(u/m)**2, 0, 1)*(np.abs(an-x) < 40); d.lower(k > 0, -.004, .01, mat=sky); d.h += .03*np.sqrt(k)
    d.lower(r < .66, .06, .04)
    w.lathe('ring', [(.28, .775), (.39, .77), (.46, .74), (.48, .71), (.44, .695), (.46, .675), (.43, .645), (.28, .63)], au, axis='c', org=(C, 0, 0), smooth=True, art=False, seg=48).mirror('c')
    o = w.plate('sun', w.circle((C, 0), .66, 44), lambda a, b: .29+.25*np.sqrt(np.clip(1-((a-C)**2+b**2)/.66**2, 0, 1)), gem((.9, .6, .2), glow=.04, paint=1., hue=1.)); x, y = o.A-C, o.B  # (the painted sun itself, under a glass dome; its amber half stands a little proud)
    am = y < np.interp(x, [-.68, -.5, -.36, -.18, -.04, .1, .3, .48, .68], [-.06, .09, .1, .03, .01, 0, .07, .07, -.06]); am |= (np.abs(x+.12) < .055*np.clip((.2-y)/.12, 0, 1)**.5) & (y > 0) & (y < .2); o.lower(am, -.03, .025)
    f = form(w, w.mask(poly=[(1.98, .72), (2.42, .72), (2.6, .93), (2.85, 1.2), (3.5, 2), (3.3, 2.9), (2.5, 2.8), (1.9, 1.6)]), au, 'wing', r=.05, corner=34, least=.07)
    for q in ([(2.15, .85), (2.48, 1.8), (2.8, 2.5)], [(2.36, .85), (2.75, 1.7), (2.98, 2.42)], [(2.62, 1.1), (2.95, 1.6), (3.12, 2.05)]): f.line(q, .12, .055, taper=.2)
    f.mirror('b')
    g = rod(w, 'grip', -1.7, .92, red, n=9, seg=32, fine=.02, grow=1.0, to=1.05); X = g.X; g.lower(((X > -1.0) & (X < .12)) | (X > .76), -.02, .025, mat=au)
    for a, b in ((-.87, -.63), (-.33, -.05)): z = np.abs(((g.TH*7/(2*np.pi)) % 1)-.5)*2; g.lower((X > a) & (X < b), .014, .015); g.lower((X > a+.01) & (X < b-.01) & (np.abs((X-a)/(b-a)-.5-(z-.5)*.8) < .12), .02, .012, mat=nie)
    for x in (-1.02, -.89, -.61, -.35, -.03, .74): g.ring(x, .045, -.022, mat=nie)
    w.lathe('ball', [(-1.88, .2), (-1.86, .25), (-1.76, .275), (-1.66, .265), (-1.57, .215), (-1.54, .15)], au, flat=.92, seg=28, smooth=True)
    w.lathe('collar', [(-2.0, .2), (-1.99, .275), (-1.96, .295), (-1.88, .295), (-1.85, .275), (-1.84, .2)], gold((.93, .9, .8), rough=.25), flat=.92, seg=28)
    q = form(w, w.mask(a=(None, -1.9)), au, 'lotus', r=.05); In = lambda *s: inside([np.array(s)], q.U, q.V, q.R, q.o); q.lower(In((-1.95, .2), (-2.25, .33), (-2.5, .45), (-2.58, .25), (-2.62, 0), (-2.58, -.25), (-2.5, -.45), (-2.25, -.33), (-1.95, -.2)), .045, .025, mat=blu)
    for s in (((-1.96, .1), (-2.2, .13), (-2.2, -.13), (-1.96, -.1)), ((-2.64, .13), (-2.36, 0), (-2.64, -.13)), ((-2.62, .2), (-2.52, .42), (-2.32, .22)), ((-2.62, -.2), (-2.52, -.42), (-2.32, -.22))): q.lower(In(*s), -.045, .025, mat=au)
    q.line([(-2.2, .16), (-2.2, -.16)], .03, .02, mat=nie)

@weapon('c01w11')
def serpent(w):
    """A green serpent bites a red scimitar: horned scaled head, open jaw, blue eyes, a tongue of green steel along the blade."""
    gr = hide((.2, .34, .21), paint=.6, rough=.4, edge=(.5, .66, .48)); red = dyed((.66, .15, .15), rough=.28, hue=1., paint=1.); ed = blade((.9, .84, .84), hue=1., paint=1.); gemb = gem((.06, .22, .85), glow=.2, hue=1., paint=.75)
    p = blade_of(w, w.mask(a=(1.75, None), b=(-1.1, 1.1)), red, sharp=lambda a, b, na, nb: (nb < -.1) & (a > 2.4) | (a > 8), back=lambda a, b, na, nb: (nb > .1) & (a < 8), grind=.42, edge=.06, corner=40, shape=.9)
    d = p.edges(lambda a, b, na, nb: (nb < -.1) & (a > 2.4) & (b < -.3) | (a > 8)); p.paint(d < .33+.03*np.sin(p.A*3), ed)
    t = w.plate('tongue', w.poly([(1.5, .25), (2.1, .42), (2.8, .36), (3.5, .1), (4.2, -.18), (5.1, -.38), (4.2, -.34), (3.2, -.2), (2.4, -.12), (1.5, -.2)], corner=60), .25, gr); t.bevel(.16, .14, shape=.6); t.line([(1.6, .12), (2.6, .12), (3.4, -.06), (4.6, -.32)], .06, .035, taper=.2)
    m = w.mask(a=(.42, 2.25)) & ~((w.vb > -.27) & (w.vb < .27) & (w.va < .95)); h = form(w, m, gr, 'head', sig=.06, r=.09, corner=36)
    for k in range(5): h.line([(1.35+.17*k, .62-.05*k), (1.42+.17*k, .3), (1.5+.17*k, .2)], .08, .07, taper=.3); h.line([(1.4+.17*k, -.2), (1.5+.17*k, -.45)], .08, .06, taper=.3)
    h.line([(.62, 1.02), (1.0, .85), (1.25, .5)], .08, .04, taper=.3); h.line([(.75, -.95), (1.0, -.6), (1.3, -.4)], .07, .035, taper=.3)
    for s in (1, -1): w.lathe(f'lid{s}', [(0, .25), (.07, .24), (.11, .18), (.09, .13)], gr, axis='c', org=(1.28, .0, .26), smooth=True, art=False, seg=22).mirror('c') if s > 0 else None
    w.gem('eye', (1.28, 0, .3), .16, gemb, h=.11); w.gem('eye2', (.74, -.87, .1), .1, gemb, h=.07)
    rl = leather((.58, .09, .09), paint=.2); g = rod(w, 'grip', -.55, .36, rl, n=7, bend=True, seg=22, fine=.04, to=.92); g.wrap(.2, .05, gap=.34, under=leather((.8, .58, .55), paint=0)); g.paint((g.wrapk > 0) & (g.wrapk < .12), leather((.2, .02, .03), paint=0))
    q = form(w, w.mask(a=(None, -.55)), gr, 'claw', sig=.05, r=.08); q.line([(-.98, -.95), (-.95, -.6)], .06, .03); w.gem('orb', (-.97, -.19, .12), .25, gemb, h=.2); w.lathe('orb.ring', [(.1, .34), (.17, .33), (.2, .27), (.16, .23)], gr, axis='c', org=(-.97, -.19, 0), smooth=True, art=False, seg=24).mirror('c')

@weapon('c01w12')
def macho(w):
    """A strongman who is a sword: carved hardwood arms and face, bandaged grip with green tape, a painted cream blade on his head."""
    skin = wood((.5, .24, .1), hue=.75, paint=1., rough=.4, gk=.5, grain='bone'); cream = enamel((.93, .84, .7), rough=.35, hue=.2); rose = enamel((.8, .24, .48), rough=.25, hue=.4)
    o = w.organic('man', lambda k, a, b, c: k == 0 and (a > .78 or a < -.92), skin, relief=.07, sub=2, crease=50)
    o.paint(o.near((235, 215, 190), 40, clean=.02), cream); o.paint(o.near((245, 245, 245), 24, clean=.01), enamel((.95, .95, .95), rough=.12))
    p = blade_of(w, w.mask(piece=[1]), cream, sharp=lambda a, b, na, nb: a > 2.2, grind=.22, edge=.05, corner=34, e=.05); m = p.near((190, 30, 95), 62, clean=.05); p.lower(m, .035, .03, mat=rose)
    g = grip(w, -.95, .0, cloth((.82, .74, .6), paint=.3), cloth((.45, .35, .25)), pitch=.3, depth=.04, gap=.1, kind='cross', name='bandage', start=-1.02); t = grip(w, .0, .72, cord((.13, .24, .06), paint=.2), cord((.03, .07, .02)), pitch=.16, depth=.035, kind='ring', over=0, name='tape', to=.86); t.ring(.8, .1, .04, mat=cord((.85, .2, .06), paint=0))

@weapon('c01w13')
def shamshir(w):
    """A deep-curved desert sabre of blue watered steel, pewter wing guard, grip tiled in teal."""
    pw = steel((.62, .62, .62), rough=.36); teal = enamel((.06, .24, .28), rough=.2); bl = dyed((.1, .5, .6), rough=.24, hue=.3); pale = blade((.72, .88, .92), paint=.3)
    p = blade_of(w, w.mask(a=(1.0, None), piece=[3, 1], b=None), bl, sharp=lambda a, b, na, nb: (nb < -.1) & (a > 1.2) | (a > 7), back=lambda a, b, na, nb: (nb > .1) & (a < 7), grind=.3, edge=.07, corner=44, shape=.9)
    d = p.edges(lambda a, b, na, nb: a > 1.2); p.paint(d < .15+.02*np.sin(p.A*5), pale)
    wt = np.sin((p.B*9+np.sin(p.A*1.7)*1.1+np.sin(p.A*4.3+p.B*3)*.6)*np.pi); p.h += .0014*wt; p.line([(1.2, .07), (2.4, .04), (3.6, -.16), (4.9, -.33), (6, -.28), (6.9, .0)], .1, .03, taper=.15)
    g = form(w, w.mask(piece=[2]), pw, 'guard', sig=.04, r=.06, corner=34); g.line([(1.4, 1.08), (1.05, .85), (.92, .4), (.86, 0), (.85, -.4), (.72, -.75), (.6, -.95)], .07, -.035, taper=.1); g.line([(1.2, 1.02), (.98, .75), (.8, .3), (.76, -.3), (.6, -.7)], .05, .03, taper=.1)
    w.gem('boss', (.87, 0, .2), .13, teal, h=.07, cut='facet')
    r = rod(w, 'grip', -.85, .6, pw, n=6, pw=4., seg=26, mask=w.mask(piece=[1]), to=.72); x = ((r.X+.8)/.17) % 1; th = np.abs(((r.TH/(np.pi/2)) % 1)-.5); r.lower((x > .08) & (x < .92) & (th < .33) & (r.X > -.78) & (r.X < .52), .03, .02, mat=teal)
    w.lathe('pommel', [(-1.36, 0), (-1.28, .1), (-1.12, .31), (-.95, .2), (-.9, .12), (-.84, .13)], pw, n=4, phase=0, seg=24, flat=.8)

def leaves(p, at, mat):
    """Small raised leaves in dark sunk beds, as the goldsmith's marks on the originals. at = [(a0, b0, a1, b1, half width)]"""
    for a0, b0, a1, b1, hw in at:
        i = lambda g: inside([np.array(lens(a0-(a1-a0)*g*2, b0-(b1-b0)*g*2, a1+(a1-a0)*g*2, b1+(b1-b0)*g*2, hw+g*.5))], p.U, p.V, p.R, p.o); p.lower(i(.07), .025, .02, mat=lacquer((.1, .05, .02), rough=.5, paint=0)); m = i(0); p.lower(m, -.02, .012, mat=mat); d = p.sdf(m); p.h += np.sqrt(np.clip(d, 0, None))*.11


@weapon('c01w14')
def heavens_cloud(w):
    """A violet blade chased with rising gold clouds, its edge pale as dawn; gold guard pierced with tear shapes, gilt-barred grip."""
    vio = dyed((.44, .22, .64), rough=.28, cav=(.14, .05, .24)); pale = blade((.86, .74, .93), paint=.35, rough=.18); au = gold((.94, .72, .22))
    p = blade_of(w, w.mask(a=(1.5, None)), vio, sharp=lambda a, b, na, nb: (nb < -.2) | (a > 8.4) & (na > .2), back=lambda a, b, na, nb: (nb > .3), grind=.3, edge=.05, corner=30, rnd=.04)
    d = p.edges(lambda a, b, na, nb: (nb < -.2) | (a > 8.4) & (na > .2) & (b < .5)); p.lower(d < .27, .012, .03, mat=pale); v = p.near((205, 150, 25), 70, clean=.03) & (d > .2); p.lower(v, -.04, .035, mat=au)
    g = w.lathe('tsuba', [(.75, .16), (.755, 1.0), (.78, 1.14), (.84, 1.19), (.9, 1.2), (.95, 1.17), (.98, 1.03), (.985, .16)], au, flat=.55, pw=9, seg=48)
    for s_ in (1, -1): g.lower(np.abs(np.abs(g.rb*np.sign(np.sin(g.TH)+1e-9)-.0)-.52-.2*np.cos(3*g.TH+s_)) < .035, .03, .03)
    g.lower((g.rb > .98) & (g.rb < 1.05), .03, .025)
    c = form(w, w.mask(a=(1.0, 1.56), b=(-.62, .62)), au, 'collar', sig=.04, r=.05, corner=34, least=.16); leaves(c, [(1.06, .2, 1.0, .5, .055), (1.16, .14, 1.23, .44, .05), (1.06, -.2, 1.0, -.5, .055), (1.16, -.14, 1.23, -.44, .05), (1.0, 0, 1.16, 0, .07)], au); c.line([(1.42, -.5), (1.4, 0), (1.42, .5)], .05, .03, taper=.1)
    w.lathe('ferrule', [(.5, .2, .16), (.56, .3, .22), (.7, .36, .24), (.77, .36, .24)], au, seg=24)
    r = rod(w, 'grip', -1.45, .62, cloth((.25, .1, .38), paint=.2), n=6, pw=3, seg=26, fine=.05, to=.7); r.wrap(.16, .03, kind='ring', gap=.1, over=0, under=cloth((.09, .03, .15))); bar = np.abs(np.cos(r.TH)) < .42; r.h = np.where(blur(bar, 2) > .5, .055*np.sqrt(np.clip(1-(np.cos(r.TH)/.42)**2, 0, 1)), r.h); r.wrapk = np.where(bar, 0, r.wrapk); r.paint(bar, au)
    for x, s_ in ((-1.43, .1), (-.25, .2), (.6, .12)): r.ring(x, s_, .09, mat=au, shape='flat')
    q = form(w, w.mask(a=(None, -1.5)), au, 'pommel', sig=.04, r=.05, least=.07); leaves(q, [(-2.06, .14, -1.98, .24, .04), (-2.04, .26, -1.94, .42, .045), (-2.06, -.14, -1.98, -.24, .04), (-2.04, -.26, -1.94, -.42, .045), (-2.1, 0, -1.95, 0, .05)], au); w.gem('eye', (-1.7, 0, .08), .09, gold((.4, .22, .04), rough=.4), h=.03)

@weapon('c01w15', drop=())
def lamb(w):
    """The lamb that is a wolf: a sleeping fleece face with ram's horns over a wool-wrapped grip, the blade a curl of carved horn."""
    wool = bone((.78, .7, .52), hue=1., paint=1., rough=.6, gk=.4); hrn = bone((.8, .68, .48), rough=.45, hue=1., paint=1., gk=.4); dark = horn((.22, .17, .14), hue=.6)
    body = lambda m: (lambda k, a, b, c: w.ps[k]['mesh'] == m and a < 3.5 and k not in (6,))
    for m in (0, 1):
        if not any(q['mesh'] == m for q in w.ps): continue
        o = w.organic(f'lamb{m}', body(m), wool, relief=.06, sub=2, crease=30); o.paint(o.near((95, 80, 72), 34, clean=.03), dark); o.paint(o.near((225, 140, 40), 40, clean=.03), cloth((.8, .45, .1), hue=.8, paint=.6)); o.paint(o.near((150, 20, 30), 40, clean=.02), leather((.5, .06, .08), hue=.5))
    for m in (0, 1):
        bl = w.organic(f'blade{m}', lambda k, a, b, c, m=m: w.ps[k]['mesh'] == m and (a >= 3.5 or k == 6), hrn, relief=.03, sub=2, crease=18)

@weapon('c01w16')
def dark_cloud(w):
    """Black claws holding a blade of old bone set with blood-red hearts, a red eye at its root, scaled red grip."""
    bk = steel((.2, .23, .3), rough=.3, edge=(.62, .72, .9), edgek=.85, cav=(.02, .02, .03), paint=.7); ivory = bone((.76, .72, .64), paint=.5, rough=.35); claw = bone((.66, .63, .57), hue=.9, paint=.9, rough=.35, cav=(.26, .34, .48), cavk=.9, low=.2); red = gem((.6, .02, .07), glow=.12, rough=.12)
    p = blade_of(w, w.mask(piece=[8]), bk, sharp=lambda a, b, na, nb: a > 2.6, grind=.2, edge=.045, corner=32)
    bn = p.near((215, 205, 188), 62, clean=.12) | p.near((150, 15, 45), 52, clean=.03); bn = ndi.binary_fill_holes(p.tidy(bn & (np.abs(p.B) < .75) & (p.A > 2.5), .12)); p.lower(bn, -.035, .05, mat=ivory)
    m = p.tidy(p.near((150, 15, 45), 70, soft=1.2), .03) & (p.sdf(bn) > .03)  # the marks are plain red on the bone, as in the original
    p.lower(m, .012, .012, mat=red)
    for s, pc in ((1, [7]), (-1, [6])):
        f = form(w, w.mask(piece=pc), claw, f'claw{s}', sig=.04, r=.05, corner=34, least=.05); f.paint(f.dark(80, 3), bk)
        for q in ([(2.05, .55), (1.75, 1.15), (1.4, 1.65)], [(1.95, .5), (1.7, .75), (1.45, 1.0)], [(1.9, .4), (1.7, .52), (1.5, .6)]): f.line([(a, b*s) for a, b in q], .07, -.03, taper=.3)
    for s, pc in ((1, [3]), (-1, [2])): f = form(w, w.mask(piece=pc), claw, f'finger{s}', sig=.03, r=.04, corner=34, least=.05); f.paint(f.dark(80, 3), bk)
    g = form(w, w.mask(piece=[1]), bk, 'guard', sig=.04, r=.06, corner=34); g.rim(.08, .04, .03)
    d = w.plate('lozenge', w.poly([(.45, 0), (.95, .22), (1.42, .1), (1.85, .2), (2.28, .38), (3.0, 0)], corner=20, mirror=True, smooth=False), lambda a, b: .2+.12*np.clip(1-np.abs(b)/.38, 0, 1)*np.clip((a-1.3)/.6, 0, 1), bk); d.bevel(.1, .14)
    w.lathe('eye.ring', [(0, .2), (.06, .19), (.08, .14), (.05, .1)], bk, axis='c', org=(2.28, 0, .33), smooth=True, art=False, seg=22).mirror('c'); w.gem('eye', (2.28, 0, .34), .18, gem((.75, .03, .08), glow=.5), h=.1); w.gem('pupil', (2.28, 0, .425), .06, gem((.02, .01, .015), glow=0), h=.03)
    r = rod(w, 'grip', -1.35, .55, leather((.74, .05, .15), paint=.6, rough=.4), n=6, pw=2.6, seg=24, fine=.04, mask=w.mask(piece=[0]), to=.75); r.wrap(.3, .022, kind='cross', gap=.08, over=0, starts=2, under=leather((.32, .02, .06)))
    q = rod(w, 'pommel', -2.05, -1.35, bk, n=7, pw=5, seg=20, mask=w.mask(piece=[0]), smooth=False); w.lathe('pommel.end', [(-2.12, 0), (-2.115, .2, .08), (-2.04, .44, .15)], bk, pw=5, seg=20); q.ring(-1.42, .1, .03)

@weapon('c01w17')
def brave_ark(w):
    """A leaf of warm bronze: petal guards opening on four sides, a pale panel written in blue, gold veins at its heart."""
    br = bronze((.78, .5, .25), paint=.7, rough=.36, hue=.7, metal=.7, edge=(1, .82, .55), cav=(.3, .15, .06)); cream = enamel((.9, .76, .46), rough=.4, paint=.4); blu = enamel((.02, .3, .42), rough=.2); au = gold((1, .78, .16), gk=.4); dk = bronze((.5, .27, .08), paint=.3)
    p = blade_of(w, w.mask(poly=[(1.6, -.4), (1.6, .4), (2.1, .6), (4, 1.0), (9, 1.0), (9, -1.0), (4, -1.0), (2.1, -.6)]), br, sharp=lambda a, b, na, nb: a > 2, grind=.24, edge=.045, corner=32, e=.03)
    half = np.interp(p.A, [1.9, 2.0, 3.2, 4, 5, 6, 6.5, 7, 7.3, 7.5], [0, .26, .27, .3, .37, .45, .46, .3, .14, 0]); p.lower(np.abs(p.B) < half, .035, .04, mat=cream); q = blur(p.art @ np.array([.6, .4, -.15]), 1.5); g = (q < .78*np.median(q[np.abs(p.B) < half*.6])) & (p.A > 2.5) & (np.abs(p.B) < half-.05); p.lower(p.tidy(g, .03), .03, .025, mat=blu); p.line([(7.5, 0), (8.5, 0)], .05, -.03, taper=.3)
    M = np.eye(4); M[1:3, 1:3] = [[0, -1], [1, 0]]; four = [np.eye(4), np.diag([1., -1, 1, 1])]; four += [M @ np.diag([1., .7, 1, 1]) @ k for k in four]
    for nm, path, r_ in (('long', [(1.2, .3, 0), (1.14, .75, 0), (.9, 1.18, 0), (.42, 1.55, 0)], .27), ('short', [(1.42, .3, 0), (1.52, .75, 0), (1.66, .98, 0), (1.91, 1.22, 0)], .22)): c = w.tube(f'petal.{nm}', path, [(0, r_, r_*.6), (.35, r_, r_*.55), (.75, r_*.55, r_*.35), (1, 0)], br, n=4, seg=20); c.inst = list(four)
    w.lathe('heart', [(.62, .28, .2), (.85, .4, .26), (1.15, .56, .3), (1.4, .64, .33), (1.65, .56, .3), (1.95, .42, .2)], br, n=8, seg=32)
    for s in (1, -1): q = w.plate(f'facet{s}', w.poly([(.98, .2*s), (1.22, .6*s), (1.5, .72*s), (1.8, .5*s), (1.6, .16*s), (1.3, .34*s)], corner=10, smooth=False), .33, au); q.rim(.05, .035, .03, mat=dk)
    k = w.plate('star', w.poly([(.68, 0), (1.2, .17), (1.4, .1), (1.88, 0)], corner=10, mirror=True, smooth=False), lambda a, b: .36+.14*np.clip(1-np.abs(b)/.17, 0, 1)*np.clip(1-np.abs(a-1.3)/.6, 0, 1), br); k.bevel(.06, .3)
    r = rod(w, 'grip', -1.4, .36, br, n=7, pw=2.6, seg=24, to=.75); [r.ring(x, .07, .02) for x in np.arange(-1.1, .3, .2)]
    w.lathe('bud', [(-1.93, 0), (-1.66, .17), (-1.5, .2), (-1.3, .25)], br, n=4, seg=20); c = w.tube('sepal', [(-1.3, .16, 0), (-1.45, .27, 0), (-1.56, .34, 0), (-1.7, .4, 0)], [(0, .16, .13), (.4, .15, .1), (1, 0)], br, n=4, seg=16); c.inst = [np.eye(4), np.diag([1., -1, 1, 1]), M, M @ np.diag([1., -1, 1, 1])]; w.lathe('cuff', [(-1.4, .22), (-1.36, .3), (-1.26, .3), (-1.22, .24)], au, seg=24)

@weapon('c01w18')
def big_bang(w):
    """A spearhead of blue meteor stone in a gold mount; a window in the hilt shows dunes, a dark sky and a red star."""
    au = gold((.82, .58, .16), rough=.32, paint=.4); blu = gem((.04, .42, .52), rough=.12, glow=.1, hue=1., paint=.85); st = stone((.2, .5, .64), rough=.4, hue=.85, paint=.7, edge=(.62, .84, .94), grain='stone', gk=.3, spot=0)
    p = w.plate('blade', w.poly([(3.3, 0), (3.35, .55), (5.1, 1.38), (11.5, 0)], corner=20, mirror=True, smooth=False), lambda a, b: .4*np.clip(1.06-np.abs(b)/np.maximum(np.interp(a, [3.3, 5.1, 11.5], [.75, 1.4, .03]), .02), 0.03, 1)*np.interp(a, [3.3, 5.1, 11.5], [.85, 1, .06])+.012, st); p.mesh = 1; p.line([(6.9, 0), (11, 0)], .05, -.02, taper=.2)
    i = w.plate('inset', w.poly([(4.12, 0), (4.7, .5), (6.72, 0)], corner=10, mirror=True, smooth=False), lambda a, b: .44*np.interp(a, [4, 5.1, 11.5], [.98, 1, .06])+.02, au); i.mesh = 1; i.rim(.12, .07, .04, mat=blu)
    d = w.plate('case', w.poly([(.88, .4), (1.05, .78), (1.5, 1.1), (2.2, 1.1), (2.62, .78), (2.76, .4), (2.76, -.4), (2.62, -.78), (2.2, -1.1), (1.5, -1.1), (1.05, -.78), (.88, -.4)], smooth=False), .44, au); d.round(.1); r = np.hypot(d.A-1.82, d.B); d.lower(r < .8, .07, .05)
    s_ = w.plate('window', w.circle((1.82, 0), .78, 44), .39, gem((.03, .05, .07), glow=.05, rough=.08, hue=1., paint=1.)); L = blur(s_.art[..., 0], 1.5); s_.lower(s_.tidy(L > 90, .05), -.03, .03); s_.lower(s_.near((150, 10, 20), 55, clean=.03), -.025, .02, mat=gem((.75, .02, .05), glow=.2, hue=1., paint=.9)); s_.lower(s_.near((15, 110, 140), 50, clean=.04) & (s_.B > .1), -.02, .02, mat=gem((.1, .5, .8), glow=.2, hue=1., paint=.9))
    w.lathe('case.ring', [(.4, .92), (.48, .9), (.5, .84), (.45, .78)], au, axis='c', org=(1.82, 0, 0), smooth=True, art=False, seg=40).mirror('c')
    a = form(w, w.mask(piece=[3], b=(.95, None)), au, 'arm', sig=.04, r=.05, corner=36, least=.08); a.lower(a.tidy(a.near((15, 70, 110), 45) | a.dark(60, 2), .1) & (a.d > .06) & (a.B > 1.6), .05, .03, mat=blu); a.line([(1.75, 1.0), (1.78, 1.6)], .05, .02); a.mirror('b')
    m = form(w, w.mask(piece=[5], a=(2.55, None)), au, 'mount', sig=.04, r=.06, least=.2); m.line([(3.12, -.9), (3.12, .9)], .06, .03); v = w.plate('tongue', w.poly([(2.5, .5), (2.9, .42), (4.2, 0), (2.9, -.42), (2.5, -.5)], corner=10, smooth=False), .43, au); v.rim(.1, .06, .03, mat=blu)
    b = form(w, w.mask(piece=[0], a=(None, .95)), au, 'grip', sig=.06, r=.1, corner=34); b.lower(b.tidy(b.near((15, 70, 110), 45) | b.dark(60, 2), .1) & (b.d > .07), .05, .03, mat=blu)
    for x in (.0, .2, .4, .6): b.line([(x, -.5), (x, .5)], .05, .025)

@weapon('c01w19')
def almighty(w):
    """Flame and water: an orange sail of steel over a deep blue edge, a sun of curling flames round a blue orb."""
    org = dyed((.86, .42, .22), rough=.32, metal=.55, hue=.8, paint=.8); blu = dyed((.02, .27, .46), rough=.22, metal=.7, hue=.25); dk = dyed((.55, .12, .04), rough=.45, metal=.4); yl = gold((.9, .58, .16)); wh = enamel((.87, .91, .9), rough=.25)
    p = blade_of(w, w.mask(piece=[2], a=(2.0, None)), org, sharp=lambda a, b, na, nb: (nb < -.15) & (b < .4) | (a > 8.8) & (na > .3), back=lambda a, b, na, nb: nb > .2, grind=.3, edge=.06, corner=36, shape=.9)
    b = p.near((5, 80, 125), 62, clean=.12) & (p.B < 1.2); p.lower(b, .03, .06, mat=blu); t = p.near((165, 45, 12), 34, clean=.05) & (p.A > 4.5) & (p.d > .08); p.lower(t, .05, .03, mat=dk)
    f = form(w, w.mask(piece=[1]), org, 'sun', sig=.05, r=.06, corner=38, least=.05); m = f.near((215, 140, 35), 44, clean=.04) & (f.d > .03); f.lower(m, .035, .03, mat=yl)
    w.lathe('orb.ring', [(.26, .62), (.38, .6), (.43, .53), (.38, .46)], wh, axis='c', org=(1.45, 0, 0), smooth=True, art=False, seg=40).mirror('c'); w.gem('orb', (1.45, 0, .34), .48, gem((.04, .36, .5), glow=.1, hue=1., paint=.8), h=.2)
    for x, s in ((.78, -1), (2.12, 1)): q = w.plate(f'thorn{s}', w.poly([(x-.12*s, 0), (x+.02*s, .13), (x+.34*s, 0), (x+.02*s, -.13)], corner=10, smooth=False), .36, yl); q.bevel(.1, .24)
    r = rod(w, 'grip', -1.35, .7, blu, n=7, pw=3, seg=26, mask=w.mask(piece=[0]), to=.85); bd = (r.X > -1.3) & (r.X < -.3); r.lower(bd, -.02, .03, mat=org); [r.ring(x, .08, .03, mat=wh) for x in (-1.33, -.28)]; w.lathe('link', [(.0, .42), (.06, .4), (.08, .33), (.04, .27)], wh, axis='c', org=(-.8, 0, .2), scale=(1, .52), smooth=True, art=False, seg=28).mirror('c')
    w.lathe('pommel', [(-2.9, 0), (-2.5, .24), (-2.2, .46), (-1.85, .24), (-1.45, .22), (-1.35, .24)], blu, n=4, seg=24, flat=.8)

def mardan(w, s, bodyc, edgec, trim, spike):
    """The Mardan swords: a laughing genie's head for a guard, his one great eye open in the blade."""
    pur = enamel((.48, .2, .6), hue=.6, paint=.5, rough=.3); au = gold((.93, .74, .2)); rose = gem((.62, .12, .28), glow=.06)
    o = w.organic('genie', lambda k, a, b, c: k in (1, 2, 3), hide((.6, .3, .6), hue=1., paint=1., rough=.42, gk=.4), relief=.06, sub=2, crease=50); o.paint(o.near((235, 200, 40), 40, clean=.02), au); o.paint(o.near((240, 225, 225), 26, clean=.02), bone((.93, .9, .85), rough=.25))
    g = rod(w, 'grip', -1.0*s, .5*s, pur, n=6, seg=24, mask=w.mask(piece=[0]), to=.74*s); g.flutes(8, .03*s, span=(-1.0*s, .3*s), pow=2)
    for x in (-.98*s, .33*s): g.ring(x, .12*s, .035*s, mat=au)
    w.lathe('pommel', [(-1.34*s, 0), (-1.28*s, .15*s, .1*s), (-1.12*s, .29*s, .2*s), (-.99*s, .28*s, .2*s)], rose, n=10, seg=20)
    c = w.card(5, 'curl', .11*s, enamel((.72, .42, .82), hue=1., paint=.95, rough=.3)); c.round(.1*s)
    for k in (6, 7): h = w.card(k, f'antler{k}', .06*s, horn((.8, .55, .35), hue=.7, paint=.8)); h.round(.055*s)
    return o
def mardan_eye(w, at, outline, trim, r=.05):
    """His eye as the original draws it, almond-shaped, under a polished dome on both faces, in a gold rim."""
    T = float(np.interp(at, *zip(*w.thick(at-.3, at+.3, 5, 90)))); e = w.plate('eye', w.poly(outline, corner=70), T-.01, gem((.3, .15, .4), rough=.04, glow=.05, hue=1., paint=1.)); e.h += .14*np.sqrt(np.clip(1-(1-np.clip(e.d/.38, 0, 1))**2, 0, 1))
    w.tube('lid', [(a, b, T+.015) for a, b in outline+outline[:1]], (r, r*1.3, r*1.1, r), trim, seg=12).mirror('c')


@weapon('c01w21', drop=(5, 6, 7), step=.05)
def mardan1(w):
    """Mardan Eins: pearl and violet blade, bronze back."""
    br = gold((.7, .46, .16)); vio = dyed((.78, .66, .95), rough=.24, hue=1., paint=1., metal=.5); mardan(w, 1., None, None, br, None)
    p = blade_of(w, w.mask(piece=[4], a=(1.95, None)), vio, sharp=lambda a, b, na, nb: (nb < -.2) & (a > 3.9), back=lambda a, b, na, nb: nb > .1, grind=.4, edge=.06, corner=40)
    d = p.edges(lambda a, b, na, nb: (nb < -.2) & (a > 3.9)); p.paint(d < .6, blade((.98, .9, .94), paint=1., hue=1.)); inlay(p, p.near((125, 78, 15), 48, clean=.04), br, depth=-.035)
    for q in ((3.22, .01, .13), (3.8, -.05, .17)): w.gem(f'bead{q[0]}', (q[0], q[1], .13), q[2], gem((.86, .6, .9), glow=.08, hue=1., paint=1.), h=.06)
    mardan_eye(w, 4.6, [(4.07, -.1), (4.2, .2), (4.45, .37), (4.75, .44), (5.0, .38), (5.06, .1), (5.0, -.22), (4.84, -.5), (4.6, -.7), (4.36, -.73), (4.15, -.5)], br)

@weapon('c01w22', drop=(5, 6, 7))
def mardan2(w):
    """Mardan Twei: blood-red blade with gold briar along the back."""
    au = gold((.82, .62, .18)); red = dyed((.82, .09, .05), rough=.24, hue=1., paint=1., metal=.5); mardan(w, 1.12, None, None, au, None)
    p = blade_of(w, w.mask(piece=[4], a=(2.2, None)), red, sharp=lambda a, b, na, nb: (nb < -.2) & (a > 4), back=lambda a, b, na, nb: nb > .1, grind=.4, edge=.06, corner=40)
    inlay(p, p.near((45, 20, 110), 48, clean=.06), dyed((.13, .08, .34), metal=.5), depth=-.025); inlay(p, p.near((190, 160, 60), 50, clean=.03), au, depth=-.04)
    mardan_eye(w, 5.25, [(4.73, -.3), (4.8, .0), (5.0, .3), (5.25, .47), (5.53, .49), (5.76, .42), (5.73, .1), (5.6, -.2), (5.4, -.45), (5.15, -.56), (4.9, -.5)], au)

@weapon('c01w23', drop=(5, 6, 7))
def mardan3(w):
    """Arise Mardan: royal violet blade with a rose edge, red fin and gold scrollwork, the eye wide open."""
    au = gold((.92, .7, .14)); vio = dyed((.3, .12, .7), rough=.22, hue=1., paint=1., metal=.6); mardan(w, 1.42, None, None, au, None)
    p = blade_of(w, w.mask(piece=[4], a=(2.6, None)), vio, sharp=lambda a, b, na, nb: (nb < -.2) & (a > 5), back=lambda a, b, na, nb: nb > .1, grind=.5, edge=.07, corner=40)
    inlay(p, p.near((215, 115, 215), 50, clean=.12), blade((.9, .62, .9), paint=1., hue=1.), depth=.015); inlay(p, p.near((175, 15, 40), 46, clean=.08), enamel((.62, .04, .12), metal=.4), depth=-.02); inlay(p, p.near((215, 165, 20), 60, clean=.035), au, depth=-.045)
    mardan_eye(w, 6.4, [(5.72, -.2), (5.76, .15), (5.95, .45), (6.2, .62), (6.5, .67), (6.8, .56), (6.98, .33), (6.98, .05), (6.9, -.2), (6.7, -.42), (6.42, -.54), (6.1, -.53), (5.85, -.42)], au)

@weapon('c01w24')
def agas(w):
    """Aga's Sword: sky-blue flame-cut blade with a gold thread, red-jointed gold hilt, coloured stones."""
    au = gold((.96, .72, .1)); red = enamel((.68, .05, .04), rough=.2); sky = dyed((.56, .83, .97), rough=.2, metal=.7, paint=.5)
    p = blade_of(w, w.mask(piece=[5], a=(1.4, None)), sky, sharp=lambda a, b, na, nb: a > 1.9, grind=.3, edge=.06, corner=36)
    inlay(p, p.near((240, 190, 20), 62, clean=.02) & (p.A > 1.75) & (p.d > .05), au, depth=-.035); p.line([(2, .25), (4, .2), (5.2, .45), (6, .6)], .08, .015, taper=.3)
    g = form(w, w.mask(piece=[1, 2, 3, 4], a=(None, 1.66)), au, 'guard', sig=.05, r=.06, corner=32, least=.1); inlay(g, g.near((190, 10, 10), 48, clean=.04), red, depth=.03); inlay(g, g.near((250, 242, 215), 48, clean=.03) & (g.A > 1.22) & (np.abs(g.B) < .62), enamel((.95, .93, .87), paint=.6), depth=-.02); [g.line([(1.0, .72*s), (1.03, .98*s), (1.5, 1.1*s)], .05, .035, taper=.15) for s in (1, -1)]
    w.gem('green', (.67, .02, .3), .12, gem((.05, .6, .25), glow=.2), h=.07)
    for q in ((.88, .27), (.88, -.27)): w.gem(f'ruby{q[1]}', (*q, .28), .1, gem((.8, .04, .05), glow=.2), h=.07)
    h = form(w, w.mask(piece=[0]), au, 'grip', sig=.05, r=.07, corner=30, least=.08); inlay(h, h.near((185, 10, 10), 46, clean=.04), red, depth=.03); h.line([(-1.35, 0), (-.95, 0), (-.9, .02), (-.5, .02), (-.45, -.02), (.3, -.02)], .05, .045)
    for x in (-1.0, -.45, .05, .3): h.line([(x, -.4), (x, .4)], .045, .03)
    w.gem('blue', (-1.93, 0, .2), .15, gem((.03, .3, .7), glow=.25), h=.08)

@weapon('c01w25')
def evilcise(w):
    """A wicked black cleaver edged in red, a wound cut through its back, a burning heart bound in gold wire."""
    bk = dyed((.17, .17, .18), rough=.3, metal=.9, edge=(.5, .5, .55)); red = enamel((.46, .03, .03), rough=.28, metal=.4); au = gold((.88, .6, .12))
    p = blade_of(w, w.mask(piece=[3]), bk, sharp=lambda a, b, na, nb: (nb < -.15) & (a > 3.4) | (a > 8), back=lambda a, b, na, nb: (nb > .1) & (a < 8), grind=.5, edge=.06, corner=36, e=.02)
    inlay(p, p.near((110, 8, 12), 44, clean=.05), red, depth=-.02, within=(p.B > -.4) | (p.A > 6.5)); inlay(p, p.near((220, 150, 20), 60, clean=.015), au, depth=-.03, within=p.A > 4.5)
    for q in ([(5.2, -.85), (5.35, -.45), (5.55, -.45), (5.75, -.75), (6.0, -.9)], [(5.95, -.05), (6.3, .0), (6.6, -.15), (6.75, -.5), (7.05, -.6), (7.12, -.25), (6.95, -.2)]): w.tube(f'wire{q[0][0]}', [(a, b, .16) for a, b in q], (.03, .055, .055, .04), au, seg=10).mirror('c')
    w.lathe('setting', [(0, .42), (.07, .41), (.1, .35), (.06, .3)], bk, axis='c', org=(6.1, -.43, .13), smooth=True, art=False, seg=28).mirror('c'); w.gem('heart', (6.1, -.43, .14), .34, gem((.85, .05, .14), glow=.5), h=.16)
    g = form(w, w.mask(piece=[2]), red, 'guard', sig=.04, r=.05, corner=34, least=.07); g.paint(g.near((15, 15, 40), 34, clean=.05), bk); g.line([(1.1, .35), (2, .33), (2.9, .4), (3.3, .75)], .05, -.03, taper=.2)
    r = rod(w, 'grip', -1.5, .75, leather((.45, .03, .03), paint=.2), n=9, bend=True, seg=22, fine=.04, mask=w.mask(piece=[0])); r.wrap(.36, .045, gap=.7, over=0, mat=cloth((.05, .1, .2), paint=0)); r.paint((r.wrapk < .1) & (r.X < .5), leather((.45, .03, .03), paint=.2))
    for k in range(6):
        t = -1.4+.35*k; s_ = section(w, t, t+.01, 2, w.mask(piece=[0]))[0]; [w.gem(f'stud{k}{j}', (t+.03*j, s_[1]+.82*j*s_[2], s_[3]*(.62 if j else 1.04)), .055, au, h=.045, rb=.04) for j in (-1, 0, 1)]
    q = form(w, w.mask(piece=[0], a=(None, -1.45)), bk, 'pommel', sig=.04, r=.06); q.paint(q.A < -2.1, red)

@weapon('c01w26')
def smallsword(w):
    """A ninja's short blade: hooked tip with a round hole, rag-tied to a purple lacquered hilt with a gold diamond."""
    st = blade((.74, .75, .77), rough=.26, paint=.6); pur = lacquer((.2, .08, .36), paint=.3); au = gold((.92, .7, .16)); rag = cloth((.56, .5, .45), paint=.4)
    p = blade_of(w, w.mask(piece=[1]), st, sharp=lambda a, b, na, nb: (nb < -.2) & (a > 1.9) | (na > .4), back=lambda a, b, na, nb: (nb > .2) | (na < -.4), grind=.2, edge=.05, corner=36, rnd=.03); p.lower(np.hypot(p.A-4.93, p.B-.3) < .16, .05, .03, mat=dyed((.8, .81, .84))); p.paint((p.B > -.06+.02*np.sin(p.A*7)+.012*np.sin(p.A*19)) & (p.A > 1.8) & (np.hypot(p.A-4.75, p.B-.5) > .42) & (p.A < 4.75), iron((.2, .2, .21), rough=.38)); p.line([(1.95, -.1), (4.4, -.1)], .03, .012)
    for x in (2.6, 3.3, 4.0): p.line([(x, .3), (x+.02, .1)], .012, .006)
    h = rod(w, 'hilt', -.95, .85, pur, n=4, pw=5, seg=26, mask=w.mask(piece=[0]), to=1.1); h.paint(h.X < -.84, au); h.ring(-.85, .05, .02, mat=au); w.lathe('cap', [(-1.16, 0), (-1.15, .25, .14), (-1.09, .33, .18), (-1.05, .34, .185)], pur, pw=5, seg=26); bd = w.lathe('band', [(-1.08, .3, .16), (-1.075, .37, .2), (-.87, .375, .205), (-.86, .33, .17)], au, pw=5, seg=26); [bd.ring(x, .03, -.015) for x in (-1.03, -.99)]; w.plate('notch', w.poly([(-.97, -.04), (-.86, -.04), (-.86, .15), (-.97, .15)], smooth=False), .212, lacquer((.02, .02, .03), rough=.5, paint=0))
    d = w.plate('diamond', w.poly([(-.7, .05), (-.55, .31), (-.41, .05), (-.55, -.21)], smooth=False), .235, au); d.bevel(.09, .2); w.gem('stone', (-.55, .05, .225), .08, gem((.95, .75, .2), glow=.2), h=.05, cut='facet', rb=.11, n=4)
    for k, (x, t) in enumerate(((.62, .1), (.74, -.12), (.9, .06), (1.02, -.04))): w.lathe(f'rag{k}', [(x-.075, .36, .21), (x-.065, .39, .235), (x-.02, .4, .24), (x+.03, .385, .23), (x+.065, .39, .235), (x+.075, .36, .21)], rag, pw=4, seg=26, art=False).place(np.array([[1, t, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1.]]))
    for a0, b0, a1, b1 in ((1.12, -.3, 1.66, .33), (1.75, -.33, 1.75, .33), (1.24, -.33, 1.24, .33)): w.tube(f'tie{a0}', [(a0, b0, .02), ((a0*.75+a1*.25), b0*.7+b1*.3, .12), ((a0+a1)/2, (b0+b1)/2, .125), (a0*.2+a1*.8, b0*.2+b1*.8, .12), (a1, b1, .02)], [(0, .1, .014), (.5, .1, .016), (1, .1, .014)], rag, seg=14).mirror('c')

@weapon('c01w27')
def sandbreaker(w):
    """A saw-toothed breaker for shell and sandstone: bone-white steel eaten by desert rust, branch-like copper guard, green stones, bamboo grip."""
    bon = blade((.84, .74, .6), rough=.4, hue=1., paint=.8, metal=.5, spot=.3, cav=(.42, .24, .08)); co = copper((.72, .4, .16), paint=.7, hue=.5, metal=.7); gr = gem((.2, .62, .2), glow=.2); bam = wood((.72, .5, .24), hue=.8, paint=.6, grain='bone', rough=.4)
    p = blade_of(w, w.mask(piece=[3]), bon, sharp=lambda a, b, na, nb: (nb < -.3) & (b < -.5) | (a > 8.3), back=lambda a, b, na, nb: nb > .3, grind=.16, edge=.04, corner=30, e=.03); p.lower(p.B > .22, -.02, .03, mat=steel((.78, .78, .78), rough=.3)); p.line([(1.7, -.42), (8.3, -.42)], .05, .03)
    g = form(w, w.mask(piece=[2]), co, 'guard', sig=.05, r=.1, corner=44); g.line([(1.25, .6), (1.3, -.2), (1.28, -1.4)], .05, .02, taper=.3); g.lower(((g.A-1.22)/.17)**2+((g.B-.33)/.23)**2 < 1, .05, .05, mat=lacquer((.05, .03, .02), paint=0)); w.gem('crown', (1.28, .84, .14), .13, gr, h=.1); g.line([(1.35, -.25), (2.1, -.28)], .05, .02, taper=.2)
    w.lathe('eye.ring', [(0, .22), (.06, .21), (.08, .16), (.04, .13)], co, axis='c', org=(1.22, .2, .24), smooth=True, art=False, seg=22).mirror('c'); w.gem('eye', (1.22, .2, .25), .17, gr, h=.1)
    ball(w, 'charm', (.64, -1.13, 0), .24, gr, rb=.15, rc=.09, n=6); w.tube('chain', [(.85, -1.13, 0), (1.0, -1.1, 0)], (.025, .025), co, seg=8)
    h = rod(w, 'grip', -1.6, .75, bam, n=14, seg=24, mask=w.mask(piece=[0])); [h.ring(x, .07, .025, mat=oldgold((.75, .66, .2))) for x in (-1.26, .72)]; w.lathe('cap', [(-2.14, 0), (-2.1, .2, .22), (-1.98, .37, .38), (-1.9, .33, .34), (-1.6, .24, .2), (-1.5, .22, .18)], co, n=6, seg=24)

@weapon('c01w28')
def drainseeker(w):
    """A plant that drinks blood: withered flower, thorn vine creeping down a crimson blade, root for a grip."""
    red = dyed((.62, .04, .12), rough=.22, hue=.3, metal=.6); vine = wood((.3, .2, .1), paint=.5, hue=.4); pet = plant((.66, .56, .56), hue=1., paint=1., rough=.6)
    p = blade_of(w, w.mask(piece=[5]), red, sharp=lambda a, b, na, nb: a > 2.9, grind=.26, edge=.05, corner=36, e=.03); inlay(p, p.near((80, 60, 35), 34, clean=.05), vine, depth=-.05, bev=.05, within=p.A < 6.4); inlay(p, p.near((20, 4, 8), 30, clean=.04), dyed((.1, .01, .03), rough=.5), depth=.03, within=p.A < 6.6); p.line([(6.3, .03), (8, .03), (9.4, .04)], .12, .04, taper=.3)
    f = w.organic('flower', lambda k, a, b, c: k in (2, 3, 4), pet, relief=.045, sub=2, crease=45); f.paint(f.near((150, 15, 35), 44, clean=.03), gem((.6, .03, .1), glow=.1))
    r = w.organic('root', lambda k, a, b, c: k == 1 and a < -1.3 or k == 1 and a > .15, vine, relief=.08, sub=2, crease=50); r.paint(r.near((165, 15, 40), 44, clean=.03), gem((.65, .03, .1), glow=.12))
    h = rod(w, 'grip', -1.65, .2, vine, n=7, seg=22, mask=w.mask(piece=[1]), bend=True, grow=1.03, start=-1.95); h.flutes(5, .02, twist=1.2, pow=2)
    w.tube('thorn', [(-2.5, -.43, 0), (-2.2, -.33, 0), (-1.95, -.2, 0), (-1.85, -.12, 0)], (.005, .07, .1, .08), gem((.7, .04, .1), glow=.12), seg=8, smooth=False)

@weapon('c01w29')
def chopper(w):
    """A moonlit kukri: pale blue damask blade with a long engraved curl, walnut grip inlaid with moons and a star."""
    bl = blade((.74, .87, .97), hue=.5, paint=.8, rough=.24); wd = wood((.27, .19, .12), paint=.4); sil = silver((.76, .84, .94)); au = gold((.9, .78, .25))
    p = blade_of(w, w.mask(piece=[1], a=(1.0, None)), bl, sharp=lambda a, b, na, nb: (nb < -.1) & (a > 1.25), back=lambda a, b, na, nb: nb > .2, grind=.34, edge=.07, corner=40, shape=.9)
    p.h += .0015*np.sin((p.B*7+np.sin(p.A*1.3)*1.4+np.sin(p.A*3.1)*.5)*np.pi); p.line([(1.25, -.45), (1.35, -.25), (1.8, -.15), (2.7, -.12), (3.5, -.22), (4.6, -.35), (5.4, -.3), (5.95, -.1), (6.1, -.22), (5.95, -.36), (5.85, -.26)], .07, .045, taper=.08)
    g = rod(w, 'grip', -.95, .85, wd, n=8, seg=24, pw=2.6, mask=w.mask(piece=[0], b=(-.3, .4)), to=1.0); b = form(w, w.mask(piece=[0], a=(None, -.6)), wd, 'butt', sig=.07, r=.13, corner=48); g.ring(-.66, .07, .03, mat=au)
    for k, x in enumerate((-.45, -.1, .27, .63)):
        for s in (1, -1): q = w.plate(f'moon{k}{s}', w.poly(moon(x+.03, .02, .21-.017*k, cut=.85, turn=-.35), corner=70), .02, sil, c0=s*(.2-.012*k), art=False); q.round(.012)
    q = w.plate('bigmoon', w.poly(moon(-1.36, -.22, .2, turn=.2), corner=70), .225, sil, art=False); q.round(.02); st_ = [(-1.5+r_*math.cos(t), -.63+r_*math.sin(t)) for t, r_ in ((math.pi*(.5+k/5), (.12, .05)[k % 2]) for k in range(10))]; q = w.plate('star', w.poly(st_, smooth=False), .22, au, art=False); q.bevel(.04, .2)
    c = w.plate('collar', w.trace(w.mask(piece=[1], a=(None, 1.1)), corner=30), .2, au); c.round(.05)

@weapon('c01w30')
def choora(w):
    """A straight brass-coloured blade lashed on with dark hide straps, a pale stone in the pommel."""
    br = blade((.93, .84, .46), hue=.45, paint=.6, cav=(.3, .22, .06), edge=(1, .95, .65)); hd = leather((.27, .17, .11), paint=.4); st = leather((.6, .5, .42), paint=0)
    p = blade_of(w, w.mask(piece=[1]), br, sharp=lambda a, b, na, nb: a > 2.75, grind=.22, edge=.05, corner=32, e=.03); p.line([(3.4, -.12), (4.6, -.12), (6.3, -.12)], .34, .035, taper=.15, flat=.5); p.lower(((p.A-5.7)/.12)**2+((p.B+.165)/.05)**2 < 1, .05, .02, mat=iron((.12, .1, .08)))
    for k, (a0, b0, a1, b1) in enumerate(((1.55, .34, 2.75, -.62), (2.02, .3, 1.62, -.32), (2.98, .34, 2.9, -.55))):
        T = .24; m = [(a0, b0, -.02), (a0*.85+a1*.15, b0*.88+b1*.12, T), ((a0+a1)/2, (b0+b1)/2, T+.02), (a0*.15+a1*.85, b0*.12+b1*.88, T-.01), (a1, b1, -.02)]; w.tube(f'strap{k}', m, [(0, .13, .035), (.5, .14, .045), (1, .13, .035)], hd, seg=16).mirror('c')
    g = rod(w, 'grip', -.85, .45, hd, seg=26, fine=.03, mask=w.mask(piece=[0]), start=-.98, to=.55); g.wrap(.46, .03, span=(-.95, .15), kind='cross', gap=.8, over=0); g.paint(g.wrapk > .25, st); c = rod(w, 'socket', .5, 1.4, hd, n=6, seg=24, pw=3, mask=w.mask(piece=[0])); [c.ring(x, .045, .025, mat=st) for x in (.52, .8)]; [c.line([(x, 0), (x+.12, 6)], .05, .03) for x in (1.0, 1.15, 1.28)]
    q = form(w, w.mask(piece=[0], a=(None, -.9)), hd, 'pommel', sig=.06, r=.09, corner=40); q.line([(-1.62, -.42), (-1.15, -.45)], .09, -.03, mat=st); w.lathe('stone.ring', [(0, .23), (.06, .22), (.08, .18), (.04, .15)], st, axis='c', org=(-1.34, -.05, .17), smooth=True, art=False, seg=22).mirror('c'); w.gem('stone', (-1.34, -.05, .18), .18, stone((.6, .58, .4), rough=.45, paint=0), h=.09)

@weapon('c01w31')
def claymore(w):
    """The demon's greatsword: a red horned devil spreads its arms across a pale notched blade; purple lacquer grip."""
    wt = blade((.84, .88, .83), paint=.6); red = enamel((.5, .06, .02), rough=.3, metal=.3, paint=.6); pur = lacquer((.22, .06, .26), paint=.5); au = gold((.86, .72, .12))
    p = blade_of(w, w.mask(piece=[2]), wt, sharp=lambda a, b, na, nb: a > 1.8, grind=.3, edge=.05, corner=24, e=.03); p.line([(1.7, .05), (3, .09), (5, .09), (7.7, .1)], .2, .04, taper=.06, flat=.3); p.line([(1.7, -.02), (5, 0), (7.9, 0)], .04, .015)
    arm = form(w, w.mask(piece=[1], poly=[(.5, .0), (.5, .6), (.7, 1.5), (1, 2.6), (2.7, 2.6), (2.6, 1.5), (1.35, 1.1), (1.3, .0)]), red, 'arm', sig=.06, r=.11, corner=44, least=.07)
    for q in ([(1.05, .3), (1.1, 1.1), (1.35, 1.6), (2.2, 2.2)], [(1.15, .9), (1.6, 1.45), (2.1, 1.7)], [(.95, .6), (.95, 1.2)]): arm.line(q, .09, .04, taper=.25)
    arm.mirror('b'); h = form(w, w.mask(piece=[1], a=(None, 1.62), b=(-.55, .55)), red, 'head', sig=.05, r=.1, corner=44); h.h *= 1.12
    for s in (1, -1): h.line([(1.5, .06*s), (1.3, .12*s), (1.05, .3*s)], .08, -.05, taper=.3); w.gem(f'eye{s}', (1.2, .15*s, .3), .07, gem((.95, .85, .2), glow=.6), h=.04, rb=.045)
    e = w.plate('ears', w.poly([(1.6, 0), (1.5, .3), (1.6, .62), (1.8, 1.0), (1.72, .55), (1.64, .3), (1.7, 0)], corner=40, mirror=True), .3, au); e.round(.06)
    g = rod(w, 'grip', -1.85, .45, pur, n=8, seg=24, mask=w.mask(piece=[0]), to=.6); g.ring(.54, .08, .03, mat=au); g.flutes(8, .015, span=(-1.5, .3), pow=3)
    q = w.lathe('pommel', [(-2.6, 0), (-2.55, .18, .12), (-2.3, .46, .22), (-2.0, .42, .23), (-1.7, .26, .2)], pur, n=8, seg=24)

@weapon('c01w32')
def maneater(w):
    """A sickle-sword with a mouth along its back: blue-green steel lips, red gums, pale teeth and yellow eyes, sand-gold guard."""
    tl = dyed((.1, .34, .4), rough=.26, metal=.8, paint=.6); gum = enamel((.62, .05, .06), rough=.22, paint=.5); tooth = bone((.8, .8, .76), paint=.5, rough=.25); au = oldgold((.84, .6, .28)); eye = gem((.74, .72, .22), glow=.12)
    p = blade_of(w, w.mask(piece=[2]), tl, sharp=lambda a, b, na, nb: (nb < -.1) & (a > 2) & (b < .55) | (na < -.3) & (b < -.1) & (a > 5), back=lambda a, b, na, nb: (nb > .1) | (na > .3), grind=.3, edge=.06, corner=36); g = inside([w.poly([(1.82, .28), (2.0, .34), (2.35, .2), (2.65, .4), (3.0, .7), (3.5, .92), (4.2, 1.03), (4.9, 1.04), (5.5, .93), (6.0, .7), (6.4, .44), (6.48, .12), (6.28, -.0), (6.0, .1), (5.6, .36), (5.0, .56), (4.3, .61), (3.6, .52), (3.1, .34), (2.7, .08), (2.4, .0), (2.0, .04), (1.84, .12)], corner=60)[0][0]], p.U, p.V, p.R, p.o); p.lower(g, .05, .05, mat=enamel((.62, .05, .06), rough=.2, paint=1., hue=1.)); e_ = p.edges(lambda a, b, na, nb: (nb < -.1) & (a > 2) & (b < .55) | (na < -.3) & (b < -.1) & (a > 5)); p.paint(e_ < .17, blade((.55, .74, .76), paint=.5)); [w.gem(f'tooth{k}', (0, 0, .13), x[2], tooth, h=.09, rb=x[3]).place(np.array([[math.cos(x[4]), -math.sin(x[4]), 0, x[0]], [math.sin(x[4]), math.cos(x[4]), 0, x[1]], [0, 0, 1, 0], [0, 0, 0, 1.]])) for k, x in enumerate(((3.68, .72, .09, .17, 0), (4.27, .79, .085, .2, -.05), (5.35, .72, .13, .23, .45), (5.9, .46, .12, .22, .6)))]
    for a, b, r in ((1.97, .2, .1), (3.05, .56, .14), (4.89, .77, .15), (6.27, .2, .15)): w.gem(f'eye{a}', (a, b, .15), r, eye, h=.08)
    gd = form(w, w.mask(piece=[1]), au, 'guard', sig=.05, r=.07, corner=36); gd.line([(.65, -.9), (.95, -.5), (1.05, 0), (1.0, .35), (1.15, .8), (1.35, 1.0)], .1, .03, mat=enamel((.05, .4, .48)))
    h = form(w, w.mask(piece=[0]), tl, 'grip', sig=.08, r=.16, corner=48); g = h.near((175, 25, 30), 56, clean=.06); h.lower(g, .035, .04, mat=gum); w.lathe('peye.ring', [(0, .24), (.06, .23), (.08, .18)], tl, axis='c', org=(-.92, .17, .17), smooth=True, art=False, seg=22).mirror('c'); w.gem('peye', (-.92, .17, .18), .18, eye, h=.1)

@weapon('c01w33')
def bonerapier(w):
    """A thigh bone ground to a rapier: crossed bones and a skull on a spiked collar, red rag round the grip."""
    bn = bone((.6, .58, .56), paint=.7); rot = bone((.26, .14, .07), rough=.8); rag = cloth((.5, .12, .16), paint=.4); li = enamel((.5, .42, .68)); au = gold((.88, .78, .2))
    p = blade_of(w, w.mask(piece=[5]), bn, sharp=lambda a, b, na, nb: a > 7, back=lambda a, b, na, nb: a < 7.6, grind=.14, edge=.04, corner=40, rnd=.08); inlay(p, p.near((85, 48, 25), 44, clean=.03), rot, depth=.05, bev=.04); p.line([(2.1, .02), (5, .0), (8.5, .02)], .05, .02, taper=.2)
    b = form(w, w.mask(piece=[1], poly=[(.2, .2), (.2, 1.2), (1.3, 1.2), (1.4, .45), (1.0, .2)]), bn, 'cross', sig=.05, r=.09, corner=60, least=.05); C = np.eye(4); C[0, 0] = -1; C[0, 3] = 2.73; b.inst = [np.eye(4), C]; b.mirror('b')
    c = w.lathe('collar', [(-.2, .55), (-.2, .62), (.2, .62), (.2, .55)], li, axis='c', org=(1.365, 0, 0), n=8, phase=math.pi/8, seg=32, art=False); w.lathe('collar.face', [(.195, .62), (.215, .55), (.2, .3)], wood((.25, .13, .06)), axis='c', org=(1.365, 0, 0), n=8, phase=math.pi/8, seg=32, art=False).mirror('c')
    t = np.arange(28)*math.pi/14; r_ = np.where(np.arange(28) % 2 == 0, .61, .47); q = w.plate('sun', w.poly(np.column_stack([1.365+r_*np.cos(t), r_*np.sin(t)]), smooth=False), .27, au, art=False); q.bevel(.05, .03)
    s = w.plate('skull', w.poly([(.94, 0), (.96, .19), (1.1, .27), (1.24, .39), (1.48, .41), (1.7, .28), (1.79, 0)], corner=70, mirror=True), .44, bn); s.round(.2)
    for k in (1, -1): s.lower(((s.A-1.23)/.115)**2+((s.B-.165*k)/.1)**2 < 1, .12, .05, mat=enamel((.015, .012, .012), rough=.6, paint=0))
    s.lower(np.abs(s.B) < .05*np.clip((1.13-s.A)/.08, 0, 1)*(s.A > 1.02), .07, .03, mat=enamel((.015, .012, .012), rough=.6, paint=0)); [s.line([(.93, y), (1.02, y)], .025, .03) for y in (-.12, -.06, 0, .06, .12)]
    g = rod(w, 'grip', -1.15, .8, bone((.66, .63, .6), paint=0), n=7, seg=24, fine=.03, mask=w.mask(piece=[0])); g.lower(np.abs(g.X+.98-.13*np.abs(np.cos(g.TH))) < .085, -.025, .025, mat=rag); r = grip(w, -.35, .7, rag, cloth((.2, .04, .05)), pitch=.24, depth=.05, gap=.12, kind='spiral', name='rag', grow=1.02, mask=w.mask(piece=[0]), to=.82)
    k = form(w, w.mask(piece=[0], a=(None, -.85)), bn, 'knuckle', sig=.06, r=.14, corner=60); k.line([(-1.75, 0), (-1.4, 0)], .09, .05, taper=.4)

@weapon('c01w34')
def sax(w):
    """A heavy single-edged sax: silver blade with a green panel, gold rail and red fangs; horn-brown bat-wing hilt lipped in violet."""
    sil = blade((.8, .78, .88), paint=.5); brn = horn((.17, .12, .06), paint=.6, rough=.34); vi = enamel((.28, .25, .66), rough=.22); au = gold((.85, .65, .28)); red = enamel((.42, .04, .05), rough=.2); grn = enamel((.48, .56, .5), rough=.25, hue=.6)
    p = blade_of(w, w.mask(piece=[2]), sil, sharp=lambda a, b, na, nb: (nb < -.3) | (na > .4), back=lambda a, b, na, nb: nb > .6, grind=.16, edge=.05, corner=10, e=.03); pan = inside([np.array([(2.3, .05), (2.9, .4), (7.3, .5), (7.75, .05)])], p.U, p.V, p.R, p.o); p.lower(pan & (p.d > .08), .05, .03, mat=grn)
    p.line([(2.3, .02), (7.8, .02)], .08, -.06, mat=au, flat=.4); p.line([(7.25, .46), (7.8, .02)], .09, -.06, mat=au, flat=.4); p.dots([(2.7+.46*k, -.04) for k in range(11)], .055, .05, mat=au); inlay(p, p.near((120, 20, 22), 46, clean=.08), red, depth=.04)
    h = form(w, w.mask(piece=[1], a=(-1.35, 3.5)), brn, 'hilt', sig=.07, r=.12, corner=46); inlay(h, h.near((95, 85, 190), 50, clean=.04), vi, depth=-.03); [h.line([(x, -.5), (x, .5)], .07, -.04, mat=vi) for x in (1.28, 1.4, 1.52, 1.64)]; h.line([(1.0, -.4), (1.0, .4)], .06, .03)
    for s in (1, -1): h.line([(1.95, .05*s), (2.4, .3*s), (2.9, .75*s), (3.2, 1.05*s)], .07, -.03, taper=.25)
    ball(w, 'jewel', (-1.05, 0, 0), .27, au, rb=.2, rc=.16, n=4)

@weapon('c01w35')
def sevenbranch(w):
    """The seven-branched sword: cast bronze, its branches growing from the blade like a tree's, ring pommel, linen-bound grip."""
    br = bronze((.6, .37, .22), paint=.8, rough=.4, worn=.8); p = w.plate('blade', w.trace(w.mask(a=(1.62, None)), corner=24), w.thick(1.8, 9.6, 8), br); p.bevel(.2, .035, lambda a, b, na, nb: a > 1.95, shape=.8); p.bevel(.05, .01, lambda a, b, na, nb: a > 1.95); p.line([(1.9, 0), (5, 0), (9.2, 0)], .2, .04, taper=.06, flat=.3); p.line([(1.9, 0), (5, 0), (9.2, 0)], .06, -.03, taper=.06)
    for q in ([(2.7, .15), (3.0, .6), (3.3, 1.12), (4.0, 1.2)], [(5.0, .15), (5.4, .6), (5.65, 1.0), (6.35, 1.08)], [(7.2, .15), (7.6, .6), (7.8, 1.0), (8.4, 1.05)], [(3.7, -.15), (4.1, -.6), (4.35, -1.12), (5.1, -1.2)], [(6.2, -.15), (6.5, -.6), (6.7, -1.0), (7.45, -1.1)]): p.line(q, .09, .035, taper=.15)
    g = grip(w, -.72, 1.55, cloth((.5, .5, .51), paint=.7), cloth((.16, .16, .17)), pitch=.42, depth=.045, gap=.12, over=.35, start=-.85, to=1.66, name='linen'); w.lathe('shoulder', [(1.55, .2, .1), (1.62, .3, .16), (1.8, .6, .17), (1.9, .62, .15), (1.95, .4, .1)], br, seg=26)
    r = form(w, w.mask(a=(None, -.8)), br, 'ring', sig=.05, r=.08, corner=60); r.rim(.12, .02, .04)

@weapon('c01w36')
def dusack(w):
    """A blackened sea-hatchet of a sword with a bright wavy edge and a knuckle bow forged in one piece, hide-bound grip."""
    bk = iron((.24, .24, .24), rough=.42, hue=.9, paint=.9, edge=(.6, .6, .62)); br = blade((.56, .57, .58), rough=.24, hue=.9, paint=.9); gy = iron((.4, .41, .43), rough=.36)
    p = blade_of(w, w.mask(a=(1.15, None), b=(-.95, None)) & ~((w.va < 2.4) & (w.vb < -.56)), bk, sharp=lambda a, b, na, nb: (nb < -.1) & (a > 1.3), back=lambda a, b, na, nb: nb > .2, grind=.45, edge=.08, corner=40, shape=.9)
    m = p.bright(112, 2); d = p.edges(lambda a, b, na, nb: (nb < -.1) & (a > 1.3)); m = p.tidy(m | (d < .12), .1); p.lower(m, .012, .04, mat=br); p.line([(1.3, .18), (4, .22), (7, .6)], .07, .03, taper=.15)
    b = form(w, w.mask(a=(None, 2.4), b=(None, .7)) & ~((w.va > -1.35) & (w.vb > -.22)) & ~((w.va > 1.22) & (w.vb > -.5)), gy, 'bow', sig=.05, r=.08, corner=50, least=.06); b.line([(-1.75, -.9), (-1.3, -1.6), (-.4, -1.88), (.5, -1.65), (1.0, -1.0), (1.05, -.6)], .07, .03, taper=.1); b.line([(1.2, -1.15), (1.55, -.75), (2.0, -.8), (2.15, -1.1), (1.85, -1.35)], .06, .03, taper=.2)
    g = grip(w, -1.3, 1.1, leather((.28, .18, .13), paint=.5), leather((.08, .05, .04)), pitch=.3, depth=.05, gap=.12, kind='spiral', mask=w.mask(b=(-.45, .5)), over=.25, to=1.2); w.lathe('collar', [(1.08, .3, .14), (1.1, .44, .2), (1.22, .45, .2), (1.26, .3, .1)], gy, pw=3, seg=24)
    for x in (-1.2, -1.45): w.lathe(f'lash{x}', [(x-.1, .24, .16), (x-.06, .3, .2), (x+.06, .3, .2), (x+.1, .24, .16)], leather((.28, .18, .13)), seg=20, org=(-.35, -.35, 0), art=False)

@weapon('c01w37')
def crosshinder(w):
    """A holy cross of a sword: spring-green gilt over brass, sunk with red enamel, blue window in the grip, a trefoil tip."""
    gg = gold((.9, .93, .62), hue=1., paint=.9, rough=.3, metal=.65, edge=(.97, 1, .8), cav=(.3, .32, .1)); red = enamel((.5, .05, .05), rough=.2); ol = oldgold((.66, .58, .1)); blu = enamel((.04, .2, .55), rough=.15)
    c = w.plate('cross', w.trace(w.mask(a=(.45, None)), corner=34), w.thick(.6, 8.4, 8), gg); c.round(.06, lambda a, b, na, nb: a < 2.3); c.bevel(.2, .055, lambda a, b, na, nb: a > 2.2, shape=.8); c.bevel(.05, .04, lambda a, b, na, nb: a > 2.2)
    m = (np.abs(c.A-1.22) < .19) & (np.abs(c.B) < 1.98) | (np.abs(c.B) < .17) & (c.A > -.1) & (c.A < 7.86); c.lower(m, .05, .03, mat=red); t_ = c.near((175, 160, 20), 40, clean=.1) & (c.A > 7.9) & (c.d > .1); c.lower(t_, .05, .04, mat=ol)
    g = form(w, w.mask(a=(None, .55)), gg, 'grip', sig=.06, r=.07, corner=36); g.lower((np.abs(g.B) < .15) & (g.A > -1.42) & (g.A < -.42), .04, .03, mat=blu); g.lower((np.abs(g.B) < .17) & (g.A > -.12), .05, .03, mat=red); inlay(g, g.near((185, 155, 20), 46, clean=.08), ol, depth=.05, within=g.A < -1.6); inlay(g, g.near((160, 30, 25), 46, clean=.08), red, depth=-.02, within=g.A < -2)

@weapon('c01w38')
def seventhheaven(w):
    """Seventh Heaven: sunset running from ember orange to violet dusk, flames of magenta, green gilt scrolls curling over the blade, a red rose pommel."""
    sun = dyed((.75, .4, .2), hue=1., rough=.24, metal=.6, paint=.6); mag = gem((.55, .04, .38), glow=.1, rough=.15); gr = gold((.66, .74, .5), edge=(.95, 1, .85), cav=(.1, .16, .08)); au = gold((.9, .7, .3)); org = copper((.72, .34, .08), paint=.6)
    p = blade_of(w, w.mask(a=(.95, None)) & ~((w.vb > .45) & (w.va < 1.9)), sun, sharp=lambda a, b, na, nb: (nb < -.15) & (a > .6) | (a > 8.2), back=lambda a, b, na, nb: nb > .25, grind=.4, edge=.06, corner=36)
    inlay(p, p.near((140, 20, 110), 52, clean=.04), mag, depth=-.03, within=p.A < 4); inlay(p, p.near((165, 185, 130), 46, clean=.03), gr, depth=-.06, bev=.05, within=(p.A > 3.8) & (p.d > .1)); inlay(p, p.near((55, 25, 130), 44, clean=.06), dyed((.16, .06, .42)), depth=-.025, within=p.A > 4)
    w.gem('ruby', (6.03, -1.0, .16), .13, gem((.6, .02, .25), glow=.3), h=.09)
    g = form(w, w.mask(a=(.9, 1.9), b=(.2, None)), org, 'horn', sig=.05, r=.08, corner=40); g.line([(1.25, 1.2), (1.4, .9), (1.45, .4)], .08, .04, taper=.2); k = form(w, w.mask(a=(None, 1.3), b=(None, -.5)), org, 'hook', sig=.04, r=.06, corner=40); k.line([(.45, -2.1), (.15, -1.6), (.45, -1.2), (1.1, -.95)], .07, .04, taper=.2)
    r = rod(w, 'grip', -1.6, .9, org, n=8, pw=3, seg=26, mask=w.mask(b=(-.45, .42)), to=1.05); x = (r.X+1.5)/.34; d = np.abs(((x+np.abs(np.sin(r.TH))*.35) % 1)-.5); r.lower((d < .28) & (np.abs(np.sin(r.TH)) > .45) & (r.X > -1.45) & (r.X < .9), .035, .03, mat=mag); r.ring(-1.55, .1, .04, mat=au)
    ro = form(w, w.mask(a=(None, -1.72)), enamel((.6, .03, .06), rough=.2, hue=1., paint=.9), 'rose', sig=.06, r=.12, corner=60); t = np.linspace(.3, 4.2*math.pi, 50); ro.line([(-2.47+.1*q*.32*math.cos(q), -.07+.1*q*.32*math.sin(q)) for q in t], .07, .05, taper=.05); w.lathe('collar', [(-1.92, .16), (-1.88, .3, .22), (-1.72, .34, .25), (-1.64, .24)], au, seg=24, flat=.8)

@weapon('c01w39')
def zeus(w):
    """Zeus' sword: storm-steel flame blade rimmed in burning orange, four thunder-drops held between twin guards, lightning bolts at the hilt."""
    st = blade((.68, .74, .82), paint=.7); org = enamel((.86, .35, .04), rough=.22, metal=.5, glow=.06); nv = steel((.46, .47, .58), rough=.3, hue=.5, paint=.8); gv = steel((.5, .53, .6), rough=.3, paint=.8); pearl = gem((.5, .78, .76), glow=.35)
    p = blade_of(w, w.mask(piece=[8]), st, sharp=lambda a, b, na, nb: a > 2.2, grind=.3, edge=.05, corner=32, e=.03); rim_ = p.edges(lambda a, b, na, nb: a > 2.0); p.paint(rim_ < .075, org); inlay(p, p.near((200, 75, 15), 60, clean=.05), org, depth=.05, within=p.d > .13); p.line([(5.6, 0), (7.4, 0)], .1, -.03, taper=.3)
    for s in (1, -1): p.line([(2.5, .25*s), (4, .22*s), (5.6, .24*s)], .07, .03, taper=.2); p.line([(6.1, .25*s), (7.1, .48*s)], .06, .025, taper=.25)
    for nm, pc, r_ in (('guard1', [2], (.95, 1.35)), ('guard2', [7], (1.6, 2.2))): g = form(w, w.mask(piece=pc, a=r_), gv, nm, sig=.04, r=.06, corner=34, least=.1); g.paint(g.near((190, 75, 20), 46, clean=.04), org); g.line([(sum(r_)/2-.02, -1.2), (sum(r_)/2-.02, 1.2)], .05, .025, taper=.1)
    for b in (.9, .35, -.33, -.89): ball(w, f'drop{b}', (1.48, b, 0), .22, pearl, rb=.13, rc=.13)
    h = w.lathe('grip', [(-1.8, .26, .2), (-1.1, .27, .21), (.6, .3, .23), (1.0, .31, .24)], nv, seg=24); h.ring(-1.1, .13, .04, mat=org); w.lathe('pommel', [(-2.36, 0), (-2.35, .33, .24), (-2.25, .42, .29), (-2.1, .36, .25), (-1.75, .27, .2)], nv, seg=24, n=8).ring(-2.32, .09, .02, mat=org); w.tube('bolt', [(-.05, -.2, .16), (.25, -.05, .2), (.35, .08, .2), (.6, .0, .2), (.85, .2, .14)], (.02, .05, .045, .05, .015), org, seg=10).mirror('c')
    z = w.trace(w.mask(piece=[0, 1]), corner=20); z = w.plate('zigzag', z, .07, org); z.round(.025); w.lathe('band', [(-1.72, .28), (-1.7, .32, .24), (-1.56, .32, .24), (-1.54, .28)], org, seg=24)

def chronicle(w, metal, leaf, core, hiltm, sp, big):
    """The last swords: twin prongs of bright metal clasping a blade of living light, six leaves opening round the hilt."""
    P = dict(side=[10], mid=11, leaves=((4, 3), (2, 1), (8, 7)), under=(6, 5)) if big else dict(side=[7], mid=9, leaves=((3, 4), (1, 2), (5, 6)), under=())
    up = w.mask(piece=P['side']); p = blade_of(w, up, metal, sharp=lambda a, b, na, nb: a > 2.4, grind=.26, edge=.05, corner=28, name='prong', e=.03); inlay(p, p.near(sp[0], 55, clean=.06) & (p.d < .3) & (p.A > 3), core, depth=.03); [p.line(q, .06, .025, taper=.25) for q in ([(2.6, .5+sp[1]), (3.4, .55+sp[1]), (5.2, .3+sp[1])], [(6.0, .3+sp[1]), (7.4, .5+sp[1]), (8.6, .45+sp[1])])]; p.mirror('b')
    for nm, (u, _) in zip(('leaf', 'front', 'rear'), P['leaves']):
        l = form(w, w.mask(piece=[u]), leaf, nm, sig=.04, r=.05, corner=32, least=.05); A = w.ps[u]['abc']; q = [tuple(np.median(A[np.abs(A[:, 1]-b) < .28*np.ptp(A[:, 1])][:, :2], 0)) for b in np.linspace(A[:, 1].min()+.15, A[:, 1].max()-.12, 4)]; l.line(q, .12, -.05, taper=.15); l.line(q, .04, .03, taper=.15); l.mirror('b')
    if P['under']: u = form(w, w.mask(piece=[P['under'][0]]), leaf, 'under', sig=.04, r=.04, corner=32, least=.04); u.rim(.08, .03, .03, mat=dyed((.16, .05, .16), metal=.4)); inlay(u, u.near((20, 120, 15), 55, clean=.03), enamel((.04, .45, .06), rough=.2, glow=.1), depth=-.02); u.mirror('b')
    h = rod(w, 'grip', -2.05, .6, hiltm, n=8, seg=24, mask=w.mask(piece=[0]), to=.8); h.flutes(6, .015, pow=3); h.ring(-1.1, .16, .03, mat=lacquer((.05, .05, .06))); h.ring(-2.0, .1, .03, mat=leaf); w.lathe('pommel', [(-3.02, 0), (-2.95, .04), (-2.4, .45, .34), (-2.2, .3, .24), (-2.08, .16)], leaf, n=4, seg=24)
    c = w.plate('core', w.trace(w.mask(piece=[P['mid']]), corner=26), lambda a, b: w.depth(.06)(a, b)*.96, core); c.bevel(.14, .03, shape=.7); c.mesh = w.ps[P['mid']]['mesh']; c.line([(1.2, 0), (5, 0), (8.2, 0)], .06, .02, taper=.1)

@weapon('c01w40')
def chroniclesword(w):
    """The Chronicle Sword: the white blade the whole journey was for, its gold guard spread like leaves round a green stone."""
    chronicle(w, blade((.9, .9, .86), paint=.5, rough=.16), gold((.86, .81, .42), hue=.35, paint=.7, gk=.4), gem((.14, .82, .22), glow=.5, rough=.08, paint=.5), steel((.62, .74, .8)), ((40, 200, 50), 0), False)
@weapon('c01w41')
def atlamillia(w):
    """Atlamillia: the same leaf-guard sword in gold, a red stone at its heart."""
    chronicle(w, gold((.95, .76, .5), paint=.7, rough=.24, gk=.4), gold((.93, .68, .32), paint=.7, gk=.4), gem((.95, .26, .14), glow=.14, rough=.08, paint=.9, hue=1.), bronze((.42, .18, .12)), ((225, 45, 15), .25), True)
@weapon('c01w42')
def atlamillia_scene(w):
    """The story scene's own copy of Atlamillia (it has no item number): made from the same drawing."""
    atlamillia(w)
