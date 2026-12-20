"""Xiao's slingshots."""
from common import *
W, weapon = registry()
tape = lambda t=(.5, .46, .37): cloth(t, paint=.35, edge=(.74, .7, .6))
cut = lambda w, a0, a1, b: (w.va > a0) & (w.va < a1) & (np.abs(w.vb) < b)

def wooden(w, broken=False):
    red = wood((.33, .028, .022), paint=.6, rough=.4, edge=(.62, .12, .08)); rub = rubber((.74, .68, .45), paint=.35); cup = leather((.12, .12, .13)); st = gold((1, .85, .2))
    return red, rub, cup, st

@weapon('c04w01')
def wooden_slingshot(w):
    """A forked branch stained red, bound in grey linen, cream bands, black leather cup with brass studs."""
    red, rub, cup, st = wooden(w); m = w.mask(a=(.3, None), cut=cut(w, 1.72, 2.05, .56)); f = form(w, m, red, 'fork', sig=.05, r=.14, corner=60, least=.1)
    for q in ([(.4, .08), (.8, .12), (1.1, .42), (1.5, .64)], [(.4, -.08), (.8, -.13), (1.05, -.42), (1.5, -.64)], [(.45, 0), (.85, .02)], [(1.1, .5), (1.4, .68), (1.65, .72)], [(1.2, -.52), (1.5, -.66), (1.68, -.72)]): f.line(q, .05, .025, taper=.2)
    f.dots([(.62, .12), (.6, -.14), (.95, -.3)], .07, .03); g = grip(w, -1.0, .36, tape(), cloth((.2, .18, .16)), pitch=.21, depth=.035, gap=.07, kind='spiral', over=.35, to=.4, start=-1.04)
    q = w.lathe('butt', [(-1.28, 0), (-1.26, .1), (-1.2, .21), (-1.1, .24), (-1.0, .22)], red, seg=22, flat=1.05); [q.ring(x, .05, .02) for x in (-1.16, -1.06)]
    sling(w, m, 1.74, 2.0, rub, cup, st)

@weapon('c04w00', axes=(2, 1, 0))
def broken_slingshot(w):
    """The same slingshot after a hard life: one arm snapped short, linen torn from the grip, a patched crack."""
    red, rub, cup, st = wooden(w); m = w.mask(a=(.85, None), cut=cut(w, 2.5, 2.82, .47) & (w.vb > -.3)); f = form(w, m, red, 'fork', sig=.05, r=.13, corner=55, least=.1)
    for q in ([(.9, .06), (1.4, .1), (1.8, .42), (2.4, .6)], [(.9, -.02), (1.35, 0), (1.7, -.4), (2.3, -.46)], [(1.45, .25), (1.65, .42), (1.95, .52)], [(1.5, -.3), (1.75, -.52), (2.4, -.5)]): f.line(q, .05, .03, taper=.2)
    f.line([(1.55, -.2), (1.62, -.34), (1.75, -.38), (1.78, -.5)], .03, .05, taper=.2, mat=wood((.2, .08, .05)))
    b = rod(w, 'core', -.4, .95, red, n=7, seg=20, bend=True, grow=.95, to=1.1); b.flutes(7, .02, pow=3); t = grip(w, -.28, .5, tape(), cloth((.2, .18, .16)), pitch=.2, depth=.04, gap=.06, kind='spiral', over=.4, bend=True, grow=1.06, art='near'); t.lower(t.near((125, 35, 25), 46, clean=.04), .035, .02, mat=red)
    k = rod(w, 'torn', .5, .98, tape(), n=4, seg=22, bend=True, grow=1.05); k.wrap(.2, .035, gap=.08, over=.4)
    w.tube('rag', [(.55, -.2, .12), (.62, -.32, .1), (.6, -.44, .02)], [(0, .07, .012), (.5, .08, .012), (1, .02, .008)], tape(), seg=12); q = form(w, w.mask(a=(None, -.26)), red, 'butt', sig=.05, r=.1, corner=50)
    for j, (b_, c_, l) in enumerate(((-.36, .05, .13), (-.42, -.04, .1), (-.47, .06, .12), (-.5, -.02, .07))): w.lathe(f'splinter{j}', [(2.74, .05), (2.8, .035), (2.8+l, 0)], wood((.62, .36, .22), paint=0), n=4, seg=8, org=(0, b_, c_), art=False)
    w.lathe('patch', [(0, .0), (.012, .13), (.0, .15)], leather((.08, .05, .03)), axis='b', org=(1.82, .49, .07), n=4, seg=16, art=False)
    sling(w, m, 2.5, 2.78, rub, cup, st, at=(2.66, .125, .24, -1.26))

@weapon('c04w02')
def steel_slingshot(w):
    """Black forged iron with an eye at each tip, linen grip tied off in a knot, red cup with glass studs."""
    ir = iron((.3, .22, .21), rough=.46, hue=.8, paint=.9); rub = rubber((.62, .58, .3), paint=.4); m = w.mask(a=(.3, None), cut=cut(w, 1.6, 2.2, .37)); f = form(w, m, ir, 'fork', sig=.05, r=.1, corner=48, least=.09); f.line([(.4, 0), (.75, .02), (1.05, .42), (1.55, .6)], .05, -.02, taper=.2); f.line([(.4, 0), (.75, -.02), (1.05, -.42), (1.55, -.6)], .05, -.02, taper=.2)
    grip(w, -1.22, .3, tape((.52, .46, .39)), cloth((.14, .12, .11)), pitch=.2, depth=.035, gap=.07, kind='spiral', over=.35, to=.36); w.lathe('butt', [(-1.35, 0), (-1.3, .12), (-1.2, .25), (-1.16, .22)], ir, seg=20); w.lathe('collar', [(.28, .13), (.3, .17), (.38, .17), (.4, .13)], ir, seg=20)
    w.tube('knot', [(.22, .12, .12), (.15, .2, .12), (-.05, .27, .13), (-.12, .22, .14)], [(0, .05, .02), (.5, .07, .02), (1, .06, .014)], tape((.52, .46, .39)), seg=14); ball(w, 'tie', (.22, .14, .1), .075, tape((.52, .46, .39)))
    sling(w, m, 1.8, 2.08, rub, leather((.5, .05, .05)), gem((.7, .9, .95), glow=.3), ends={1: (.48, .085, .0, .11), -1: (-.48, .085, .0, .11)}, studs=.15)

@weapon('c04w03')
def bandit(w):
    """Ivory arms in bronze sockets, slate-blue wound grip, brass spike, the bandit's red scarf."""
    iv = bone((.66, .59, .49), hue=.6, paint=.8); bl = cloth((.28, .36, .5), paint=.6); br = bronze((.62, .42, .18)); au = gold((.86, .7, .26)); red = cloth((.42, .03, .035), paint=.3); rub = rubber((.72, .55, .3), paint=.4)
    m = w.mask(piece=[1], a=(.8, None), cut=cut(w, 1.7, 2.03, .57)); f = form(w, m, iv, 'arms', sig=.05, r=.13, corner=44, least=.09)
    for s in (1, -1): f.line([(2.05, .74*s), (2.3, .78*s), (2.55, .77*s)], .05, -.025, taper=.2)
    b = form(w, w.mask(piece=[1], a=(.4, .97), b=(-.4, .4)), lacquer((.34, .44, .6), paint=.5), 'yoke', sig=.05, r=.12, corner=50)
    for s in (1, -1): q = w.tube(f'socket{s}', [(.68, .26*s, 0), (.88, .33*s+.02*s, 0)], [(0, .12, .13), (.08, .15, .16), (.3, .15, .16), (.4, .13, .14), (.65, .13, .14), (.75, .15, .16), (.95, .15, .16), (1, .11, .12)], br, seg=20)
    g = grip(w, -1.08, .3, bl, cloth((.12, .15, .22)), pitch=.11, depth=.028, gap=.08, kind='ring', over=0, mask=w.mask(piece=[1])); w.lathe('collar', [(.28, .14), (.3, .18), (.36, .16), (.42, .18), (.45, .14)], br, seg=20); w.lathe('band', [(-1.16, .2), (-1.14, .26), (-1.06, .25), (-1.04, .2)], lacquer((.06, .06, .07)), seg=22); w.lathe('spike', [(-1.47, 0), (-1.17, .22), (-1.13, .2)], au, seg=22, n=6)
    ribbon(w, 'scarf', [(.88, -.4, .02), (.6, -.47, -.02), (.25, -.52, -.04), (-.05, -.51, -.02), (-.3, -.46, 0)], .085, red, taper=.1); ball(w, 'knot', (.88, -.38, .08), .1, red, rc=.09)
    sling(w, m, 1.72, 2.0, rub, leather((.11, .11, .12)), enamel((.95, .95, .95), rough=.1), studs=.15)

def steve(w, coat, bands, btn, hair, eyes=(.05, .035, .03)):
    """Steve himself: a rag puppet with a stitched coat, his arms the fork, his braces the bands."""
    fab = cloth((.5, .45, .3), hue=1., paint=1., rough=.8, gk=.7); o = w.organic('steve', lambda k, a, b, c: k == 2, fab, relief=.01, sub=2, crease=78); o.paint((o.V > -9) & o.near((250, 245, 235), 22, clean=.03), cloth((.95, .92, .86), hue=1., paint=1., gk=.12, cavk=.1, edgek=.1)); f = w.organic('boots', lambda k, a, b, c: k in (0, 1), leather((.25, .15, .08), hue=1., paint=1., edgek=.1, rough=.75, gk=.5), relief=.012, sub=2, crease=50)
    u, v = o.U/o.k, o.V/o.k; face = (u > .37) & (u < .65) & (v > .505) & (v < .635); L = o.art.max(-1); ink = face & (blur(L, .6) < blur(L, 14)*.72); o.lower(ink, .007, .008, mat=lacquer(eyes, rough=.35, paint=0, hue=0) if eyes else None); o.paint(ink & ~(o.art[..., 2] > o.art[..., 0]*1.4), lacquer((.05, .035, .03), rough=.4, paint=0))
    m = w.mask(piece=[3]); L = limb(w, 'arm', [(1.3, .1, .09), (1.5, .36, .08), (1.65, .52, .078), (2.05, .68, .07), (2.5, .72, .06), (2.74, .745, .05)], cloth(coat, paint=.3), m, rc=lambda r: r*1.0); L.mirror('b'); c = w.tube('cuff', [(2.84, .75, -.01), (3.03, .772, -.01)], [(0, .05), (.1, .068), (.5, .062), (.9, .068), (1, .04)], cloth((.9, .88, .82)), seg=14).mirror('b')
    for x in (.9, 1.09, 1.28): w.gem(f'button{x}', (x, 0, float(look(w, x, 0)[1])-.015), .055, btn, h=.04)
    h = w.organic('hands', lambda k, a, b, c: w.ps[k]['mesh'] == 1, cloth((.95, .9, .82), hue=1., paint=1., gk=.4), relief=.04, sub=2, crease=50)
    for s in (1, -1): w.tube(f'band{s}', [(2.76, .8*s, 0), (2.79, .62*s, -.35), (2.85, .36*s, -.85), (2.86, .2*s, -1.37)], [(0, .085, .03), (.3, .08, .03), (.7, .06, .03), (1, .05, .026)], bands, seg=16).flutes(6, .008, pow=3)
    w.lathe('cup', [(-.17, .2), (-.12, .62), (-.04, .97), (.0, 1.0), (.012, .95), (-.02, .7), (-.05, .3), (-.06, 0)], leather((.22, .16, .06)), axis='c', org=(2.86, 0, -1.35), scale=(.125, .25), smooth=True, seg=30, hard=(3,))
@weapon('c04w04')
def steve1(w): steve(w, (.5, .45, .3), cloth((.84, .66, .28), paint=.4), horn((.42, .4, .3)), None)
@weapon('c04w13')
def steve2(w): steve(w, (.3, .45, .78), cloth((.5, .68, .4), paint=.4), gold((.95, .85, .2)), None, eyes=(.03, .38, .95))

@weapon('c04w05')
def bone_slingshot(w):
    """Long bones lashed into a fork with rawhide; the red grip rag flies from its end."""
    bn = bone((.86, .83, .7), paint=.35); red = cloth((.42, .015, .02), paint=.4); hd = leather((.22, .18, .12), paint=.3); rub = rubber((.7, .49, .13), paint=.2)
    h = form(w, w.mask(piece=[1]), bn, 'haft', sig=.05, r=.14, corner=60, least=.06); m = w.mask(piece=[2], cut=cut(w, 1.72, 2.03, .57) | cut(w, 1.6, 2.1, .4)); f = form(w, m, bn, 'arms', sig=.05, r=.13, corner=60, least=.1, c0=look(w, 1.2, .45)[0])
    for s in (1, -1): f.line([(1.25, .42*s), (1.7, .7*s)], .05, .02, taper=.3); f.line([(2.0, .8*s), (2.2, .78*s)], .05, .03, taper=.3); f.line([(1.98, .85*s), (2.08, 1.05*s)], .05, .03, taper=.3)
    g = grip(w, -1.0, .22, red, cloth((.2, .02, .02)), pitch=.2, depth=.035, gap=.08, kind='spiral', over=.35, grow=1.04, mask=w.mask(piece=[1]))
    for d in (1, -1):  # rawhide thong, three turns each way over the crossing
        u = np.array([math.cos(1.0*d), math.sin(1.0*d)]); v = np.array([-u[1], u[0]])
        for k in (-1, 0, 1): o = np.array([.83, 0])+v*.085*k; w.tube(f'lash{d}{k}', [(*(o+u*.29*math.cos(q)), .1+(.25+.02*d)*math.sin(q)) for q in np.linspace(0, 2*math.pi, 21)], (.048, .048), hd, seg=12)
    ribbon(w, 'tail', [(-.92, .2, -.1), (-1.15, .26, -.24), (-1.38, .27, -.36), (-1.58, .25, -.43)], .1, red, taper=.6)
    sling(w, m, 1.8, 2.02, rub, enamel((.62, .05, .05), rough=.3), gem((.5, .75, .65), glow=.2), studs=.17, ends={s: [(.705*s, .165, .05, .165), (.8*s, .16, .035, .16)] for s in (1, -1)}); w.plate('emblem', w.circle((1.89, 0), .105, 30), .025, enamel((.9, .9, .9), hue=1., paint=1., rough=.14), c0=-1.295).round(.02)

@weapon('c04w06')
def hardshooter(w):
    """Engineered from grey steel: barrelled arms with flared ends, doubled bands, a red and blue enamelled yoke."""
    st = steel((.64, .65, .67), paint=.3); blu = gem((.03, .22, .62), glow=.12); red = enamel((.8, .06, .03), rough=.16); rub = rubber((.6, .58, .42), paint=.4); m = w.mask(piece=[2])
    c = lambda a, b: look(w, a, b, m, .05)[0]; cs = [c(.8, .25), c(1.1, .47), c(1.4, .7), c(1.52, .74), c(1.94, .74), c(2.38, .73)]
    P = [(.62, .1, 0), (.8, .25, cs[0]), (1.1, .48, cs[1]), (1.42, .72, cs[3]*.96), (1.6, .745, cs[3]), (1.94, .745, cs[4]), (2.46, .745, cs[5])]; L = np.r_[0, np.cumsum(np.linalg.norm(np.diff(np.array(P), axis=0), axis=1))]; t = lambda a: float(np.interp(a, [p[0] for p in P], L/L[-1]))
    w.tube('arm', P, [(0, .08), (t(.8), .11), (t(1.1), .105), (t(1.4), .11), (t(1.5), .155), (t(1.6), .15), (t(1.66), .105), (t(1.84), .105), (t(1.87), .15), (t(1.99), .15), (t(2.05), .105), (t(2.28), .105), (t(2.46), .205), (t(2.459)+.001, .17)], st, seg=24, smooth=False).mirror('b')
    for k, a in enumerate((1.75, 2.16)): w.tube(f'sleeve{k}', [(a-.09, .745, cs[4]), (a+.1, .745, cs[4])], [(0, .1), (.06, .125), (.94, .125), (1, .1)], rub, seg=20).wrap(.06, .015, kind='ring', gap=.1, over=0).mirror('b'); w.tube(f'band{k}', [(a, .68, cs[4]-.05), (a*.6+1.89*.4, .42, -.4), (1.89+.03*(2*k-1), .19, -1.16)], [(0, .085, .03), (.5, .06, .03), (1, .035, .026)], rub, seg=14).mirror('b')
    y = form(w, w.mask(piece=[2], a=(.56, 1.0), b=(-.36, .36)), st, 'yoke', sig=.05, r=.07, corner=44, least=.12); i = y.near((215, 25, 10), 60, clean=.03); y.lower(i, .03, .025, mat=red); w.gem('eye', (.8, 0, look(w, .8, 0)[1]-.02), .05, gem((.05, .3, .6), glow=.3), h=.04)
    grip(w, -1.1, .42, tape((.54, .5, .38)), cloth((.14, .13, .1)), pitch=.2, depth=.035, gap=.07, kind='spiral', over=.35, mask=w.mask(piece=[1])); w.lathe('ring1', [(-1.27, .24), (-1.25, .33), (-1.2, .33), (-1.1, .28), (-1.08, .24)], st, seg=26); w.lathe('ring2', [(.4, .18), (.44, .21), (.55, .25), (.6, .25), (.61, .12)], st, seg=26); w.lathe('stone', [(-1.61, 0), (-1.56, .08), (-1.46, .21), (-1.26, .265)], blu, n=8, seg=24, art=False)
    w.lathe('cup', [(-.17, .2), (-.12, .62), (-.04, .97), (.0, 1.0), (.012, .95), (-.02, .7), (-.05, .3), (-.06, 0)], leather((.42, .04, .05)), axis='c', org=(1.89, 0, -1.26), scale=(.125, .24), smooth=True, seg=30, hard=(3,)); [w.gem(f'stud{s}', (1.89, .15*s, -1.35), .03, steel(), h=.02, both=False) for s in (1, -1)]

@weapon('c04w07')
def double_impact(w):
    """Two shots at once: a brass rod bent like a wave, silver fittings, a pair of blue shot cups on red bands."""
    br = gold((.88, .78, .48), paint=.4, rough=.32, metal=.8); si = silver((.78, .79, .8)); bl = cloth((.24, .29, .5), paint=.45); red = rubber((.45, .03, .03), paint=.4); m = w.mask(piece=[4], cut=cut(w, 1.62, 1.95, .74) | cut(w, 1.6, 2.1, .5))
    P = [(.9, .06, .09), (1.15, .18, .1), (1.28, .275, .11), (1.12, .36, .1), (.85, .44, .1), (.68, .5, .11), (.85, .59, .1), (1.3, .73, .1), (1.7, .86, .1), (1.95, .93, .1)]; w.tube('rod', [(p[0], p[1], 0) for p in P], [(i/(len(P)-1), p[2]) for i, p in enumerate(P)], br, seg=22).mirror('b')
    q = w.tube('tip', [(1.88, .9, 0), (2.22, 1.0, 0)], [(0, .1), (.06, .13), (.12, .13), (.55, .17), (1, 0)], br, seg=20, n=4, smooth=False); q.mirror('b'); w.gem('tipstone', (2.07, 1.0, .1), .05, gem((.95, .9, .75), glow=.2), h=.03).mirror('b')
    grip(w, -1.04, .4, bl, cloth((.08, .1, .2)), pitch=.23, depth=.035, gap=.06, kind='spiral', over=.4, mask=w.mask(piece=[1])); w.lathe('cap', [(-1.45, 0), (-1.42, .07), (-1.32, .175), (-1.21, .15), (-1.19, .19), (-1.05, .205), (-1.02, .17)], si, seg=26, n=8); n = w.lathe('neck', [(.38, .18), (.4, .205), (.53, .205), (.56, .14), (.68, .205), (.82, .17), (.83, .25), (.9, .25), (.91, .1)], si, seg=26)
    for s in (1, -1):
        w.lathe(f'cup{s}', [(-.2, .03), (-.17, .07), (-.06, .11), (.0, .115), (.01, .095), (-.03, .075), (-.08, .06), (-.1, 0)], steel((.3, .42, .6), paint=0), axis='c', org=(1.89, .135*s, -1.26), seg=24)
        a, b = prong(w, m, 1.72, s), prong(w, m, 1.9, s); w.tube(f'tie{s}', [(1.68, a[0], 0), (1.95, b[0], 0)], [(0, .1), (.06, .13), (.94, .13), (1, .1)], red, seg=20).wrap(.08, .02, gap=.1, over=.3); w.tube(f'band{s}', [(1.82, .82*s, -.05), (1.88, .55*s, -.6), (1.89, .2*s, -1.2)], [(0, .12, .035), (.5, .085, .032), (1, .05, .028)], red, seg=16).flutes(6, .01, pow=3)
    w.tube('link', [(1.89, -.06, -1.3), (1.89, .06, -1.3)], (.05, .05), steel((.3, .42, .6)), seg=10)

@weapon('c04w08', drop=(9, 10))
def dragons_y(w):
    """A green dragon curled into a fork: white belly plates, gold mane and tail, clawed feet, a blue pearl under its chin, red lacquer grip."""
    gr = hide((.2, .4, .3), hue=1., paint=1., rough=.38, gk=.7, cavk=.3); red = lacquer((.52, .16, .13), paint=.4); au = gold((.86, .7, .2)); rib = rubber((.6, .05, .16), paint=.3)
    o = w.organic('dragon', lambda k, a, b, c: k in (2, 3, 4, 5, 8), gr, relief=.04, sub=2, crease=50); o.paint(o.near((235, 230, 225), 34, clean=.02), bone((.92, .9, .86), hue=1., paint=1., cavk=.25)); o.paint(o.near((165, 150, 55), 34, clean=.03), feather((.75, .62, .2), hue=1., paint=1., cavk=.3))
    t = w.plate('tail', w.trace(w.mask(piece=[7]), corner=40), .045, feather((.74, .68, .24), hue=1., paint=.9), c0=.2); t.round(.03); [t.line(q, .05, .03, taper=.2) for q in ([(2.5, -1.0), (2.3, -1.25), (1.95, -1.45)], [(2.55, -1.1), (2.4, -1.35), (2.2, -1.55)], [(2.4, -1.05), (2.2, -1.15), (2.02, -1.2)])]
    g = rod(w, 'grip', -1.2, -.02, red, n=7, seg=26, mask=w.mask(piece=[0])); c1 = w.lathe('cap1', [(-1.5, 0), (-1.49, .13), (-1.44, .22), (-1.3, .235), (-1.1, .222), (-1.08, .18)], gold((.86, .7, .2), hue=1., paint=1.), seg=26); z = -1.2+.1*(1-np.abs((c1.TH/(2*np.pi)*4+.5) % 1-.5)*2)**1.5; c1.lower(c1.X > z, .022, .015, mat=red); c1.lower(np.abs(c1.X-z+.025) < .012, .015, .012); c1.lower(c1.near((60, 45, 10), 40) & (c1.X < -1.26), .015, .02); w.lathe('cap2', [(-.05, .19), (-.03, .235), (.03, .22), (.09, .24), (.12, .2)], au, seg=26); ball(w, 'pearl', (.34, 0, -.03), .25, gem((.08, .25, .75), glow=.15), rb=.245, rc=.24)
    for s in (1, -1): c, h = look(w, 1.89, .7 if s > 0 else -.69, w.mask(piece=[5])); b = .7 if s > 0 else -.69; w.tube(f'tie{s}', [(1.79, b, c), (1.99, b, c)], [(0, .1, .16), (.08, .125, .21), (.92, .125, .21), (1, .1, .16)], rib, seg=20).wrap(.07, .015, kind='ring', gap=.1, over=0); w.tube(f'band{s}', [(1.89, .62*s, c-.1), (1.89, .42*s, -.5), (1.89, .2*s, -1.18)], [(0, .085, .03), (.5, .06, .03), (1, .05, .026)], rib, seg=16)
    w.lathe('cup', [(-.14, .2), (-.1, .62), (-.04, .97), (.0, 1.0), (.012, .95), (-.02, .7), (-.04, 0)], au, axis='c', org=(1.89, 0, -1.26), scale=(.11, .21), smooth=True, seg=30, hard=(3,), n=0); w.plate('flower', w.poly([(1.89+.092*math.cos(t), .19*math.sin(t)) for t in np.linspace(0, 2*math.pi, 25)[:-1]], corner=80), .025, enamel((.8, .05, .2), hue=1., paint=1., rough=.2), c0=-1.295).round(.02)
    ht = bone((.74, .74, .7), rough=.4, paint=0)  # antlers and whiskers: the original's two cut-out pictures, (picture corner, its place, one picture step across and down)
    def along(o, u, v, q, s): x = [np.array(o)+np.array(u)*(a-q[0][0])+np.array(v)*(b-q[0][1]) for a, b in q[1]]; return [tuple(np.array([-.003-(m[0] if s > 0 else -.41-m[0]), -.024-m[1], m[2]])[list(w.axes)]) for m in x]
    for s in (1, -1):
        A = lambda *q: along((-.21, -.96, 2.58), (.0059, .0083, -.0038), (.0033, .0026, .011), ((1, 65), q), s); H = lambda *q: along((-.205, -1.38, 2.51), (.0079, .0061, .0007), (-.0005, 0, .0138), ((33, 126), q), s)
        w.tube(f'antler{s}', A((10, 60), (14, 72), (18, 84), (20.5, 97), (20.5, 110), (19, 121), (12, 122.5), (6, 117)), [(0, .052), (.3, .044), (.7, .036), (.92, .026), (1, .006)], ht, seg=14); w.tube(f'tine{s}', A((16, 80), (13.5, 91), (10, 98.5), (5, 95)), [(0, .03), (.6, .025), (1, .005)], ht, seg=12); w.tube(f'twig{s}', A((20, 90), (25, 97), (28, 105)), [(0, .028), (.6, .024), (1, .008)], ht, seg=12)
        w.tube(f'whisker{s}', H((31, 122), (39, 122), (43, 114), (47, 103), (51.5, 100), (56, 104), (60, 115), (65, 121), (70, 119), (73, 110), (77, 103), (82, 101.5), (87, 104), (90, 110)), [(0, .024), (.5, .02), (.9, .012), (1, .002)], au, seg=10)

@weapon('c04w09')
def divine_beast(w):
    """The Divine Beast's own: russet bone arms, a great teal eye, a flame-red brush of hair at its end."""
    rd = horn((.5, .12, .08), paint=.7, rough=.36); teal = gem((.05, .5, .55), glow=.3, hue=1., paint=1.); blu = cloth((.12, .32, .45), paint=.6); hair = feather((.52, .05, .12), hue=.7, paint=.8, rough=.5)
    for k, (pc, s) in enumerate((([4], 1), ([3], -1))): m = w.mask(piece=pc); f = form(w, m, rd, f'arm{k}', sig=.05, r=.12, corner=52, least=.09); f.line([(1.2, .45*s), (1.45, .65*s), (1.75, .68*s)], .05, .025, taper=.2); w.gem(f'knob{k}', (2.5, .83*s, .12), .09, horn((.72, .3, .24)), h=.05)
    m = w.mask(piece=[3, 4]); h = rod(w, 'haft', -.85, .4, rd, n=9, seg=24, mask=w.mask(piece=[1]), start=-.9, to=.42); d = w.plate('disc', w.circle((.79, 0), .49, 48), .17, rd); d.round(.1); w.lathe('rim', [(.13, .42), (.2, .41), (.23, .36), (.2, .3), (.15, .28)], rd, axis='c', org=(.79, 0, 0), smooth=True, seg=40).mirror('c'); w.gem('eye', (.79, 0, .15), .31, teal, h=.12)
    b = form(w, w.mask(piece=[0]), hair, 'brush', sig=.06, r=.17, corner=40); [b.line(q, .045, .035, taper=.15) for q in ([(-.9, .1), (-1.2, .25), (-1.45, .2)], [(-.85, .04), (-1.2, .1), (-1.55, .02)], [(-.9, -.03), (-1.2, -.06), (-1.5, -.07)], [(-.9, -.1), (-1.15, -.17), (-1.35, -.15)], [(-.85, .15), (-1.05, .33)])]
    w.lathe('tie', [(-.9, .2, .16), (-.88, .25, .2), (-.78, .25, .2), (-.76, .2, .16)], blu, seg=20)
    for s in (1, -1):
        a, e = prong(w, m, 1.8, s), prong(w, m, 2.25, s); w.tube(f'wrap{s}', [(1.78, a[0], 0), (2.3, e[0], 0)], [(0, .1), (.04, .125), (.96, .12), (1, .09)], blu, seg=20, fine=.03).wrap(.13, .03, gap=.1, over=.35, under=cloth((.04, .12, .18)))
        w.tube(f'band{s}', [(1.87, .62*s, 0), (1.89, .42*s, -.55), (1.89, .1*s, -1.26)], [(0, .1, .03), (.5, .075, .03), (1, .05, .026)], blu, seg=16)
    w.plate('cup', w.poly([(1.72, 0), (1.84, .2), (1.94, .2), (2.06, 0), (1.94, -.21), (1.84, -.21)], smooth=False), .07, rd, c0=-1.29).bevel(.1, .06)

def angel(w, body, line_, wing, wing2, band, medal):
    """Carved like a temple relief: ribbed wings curling from scroll shells, signs inlaid along the stem, a star medal for a cup."""
    b = form(w, w.mask(piece=[0]), body, 'stem', sig=.05, r=.09, corner=40, least=.1); i = b.near(line_[0], line_[2], clean=.02) & (b.d > .03); b.lower(i, .022, .02, mat=line_[1]); b.bevel(.12, .1, lambda a, b_, na, nb: a < -1.0, shape=.7)
    W = form(w, w.mask(piece=[1], poly=[(1.2, .6), (2.2, .78), (3.6, .5), (3.6, 2), (1.2, 2)]), wing, 'wing', sig=.06, r=.09, corner=34, least=.05)
    if wing2: W.paint((W.B < np.interp(W.A, [1.3, 1.75, 2.1, 3.0, 3.5], [1.02, 1.22, 1.18, 1.21, 1.0])), wing2)
    for q, d in (([(1.5, 1.28), (1.85, 1.28), (2.12, 1.44), (2.4, 1.62)], .06), ([(1.72, 1.24), (2.2, 1.22), (2.6, 1.2), (2.95, 1.18)], .07), ([(1.98, 1.0), (2.5, 1.04), (3.0, .95), (3.35, .72)], .045), ([(1.5, 1.4), (1.8, 1.5), (2.2, 1.7)], .04), ([(1.8, 1.32), (2.4, 1.42), (2.95, 1.45)], .04), ([(2.0, 1.1), (2.6, 1.15), (3.2, 1.0)], .035)): W.line(q, .07, d, taper=.15)
    t = np.linspace(.2, 3.6*math.pi, 40); sp = [(1.67+.022*q*math.cos(-q+1.2)*1.0, .97+.022*q*math.sin(-q+1.2)) for q in t]; W.lower(np.hypot(W.A-1.67, W.B-.97) < .27, -.07, .05); W.line(sp, .065, .05, taper=.05); W.mirror('b')
    for s in (1, -1):
        for k, (a0, a1) in enumerate(((1.66, 1.62), (2.22, 2.2))): w.tube(f'band{s}{k}', [(a0, .76*s, .08), (a1*.75+1.89*.25, .6*s, .4), (a1*.4+1.89*.6, .36*s, .85), (1.89, .17*s, 1.14)], [(0, .06, .035), (.5, .05, .035), (1, .03, .028)], band, seg=14)
    m = w.plate('medal', w.circle((1.89, 0), .2, 36), .06, medal, c0=1.2, art=False); m.round(.02); m.rim(.03, .02, .02); R = np.hypot(m.A-1.89, m.B); T = np.arctan2(m.B, m.A-1.89); q = np.abs(((T/(2*np.pi/5)) % 1)-.5)*2; m.lower(R < .055+.075*q**1.6, .025, .02, mat=bronze((.45, .25, .06)))
@weapon('c04w10')
def angel_shooter(w): clay = enamel((.66, .31, .1), rough=.4, paint=.4, sheen=0); angel(w, bone((.92, .84, .7), paint=.35, rough=.4), ((175, 100, 35), clay, 46), bone((.88, .8, .66), paint=.4, rough=.4), None, rubber((.08, .36, .42), paint=.4), gold((.86, .62, .18)))
@weapon('c04w14')
def angel_gear(w): angel(w, gold((1., .84, .2), paint=.8, metal=.72, rough=.34), ((115, 130, 190), enamel((.62, .65, .84), rough=.2), 60), silver((.74, .76, .84), paint=.8, metal=.75, rough=.34), gold((1., .84, .2), paint=.8, metal=.72, rough=.34), rubber((.2, .17, .16), paint=.4), gold((.86, .62, .18)))

@weapon('c04w11')
def flamingo(w):
    """A sleeping flamingo: its neck and tail the fork, one leg the grip, a brown leather sling between beak and tail feathers."""
    pk = feather((.95, .6, .54), hue=1., paint=1., rough=.5, gk=.5, sat=1.25, cav=(.62, .2, .14), cavk=.4, edge=(1, .86, .8)); o = w.organic('bird', lambda k, a, b, c: k == 2, pk, relief=.045, sub=2, crease=45); o.paint(o.near((180, 180, 25), 40, clean=.02), horn((.72, .74, .1), hue=1.)); o.paint(o.near((70, 35, 25), 34, clean=.01), leather((.28, .14, .1), hue=1.))
    br = leather((.6, .24, .06), hue=.5, paint=.8, gk=.5, low=.02, cavk=.2); l = w.organic('legs', lambda k, a, b, c: k == 1 or (k == 0 and (a < -1.2 or a > -.35)), br, relief=.02, sub=1, crease=50, inflate=.012); grip(w, -1.25, -.3, cloth((.84, .68, .64), paint=.5), cloth((.3, .16, .12)), pitch=.17, depth=.03, gap=.08, kind='spiral', over=.35, mask=w.mask(piece=[0]))
    st = leather((.3, .14, .09), paint=.5)
    for s, b in ((1, .95), (-1, -1.06)): w.tube(f'band{s}', [(1.81, b, 0), (1.81, (b+.24*s)/2, -.58), (1.81, .24*s, -1.14)], [(0, .055, .03), (1, .055, .026)], st, seg=14); w.tube(f'tie{s}', [(1.74, b+.02*s, 0), (1.88, b+.02*s, 0)], [(0, .06), (.1, .12 if s < 0 else .1), (.9, .12 if s < 0 else .1), (1, .06)], st, seg=16) if s < 0 else None
    k = w.lathe('cup', [(-.14, .55), (-.1, .8), (-.03, .98), (.0, 1.0), (.012, .95), (-.02, .7), (-.04, 0)], leather((.32, .15, .07)), axis='c', org=(1.81, -.03, -1.26), scale=(.165, .26), pw=4, seg=30); [w.gem(f'stud{s}', (1.81, .2*s-.03, -1.36), .045, gold((.95, .75, .4)), h=.03, both=False) for s in (1, -1)]

@weapon('c04w12')
def matador(w):
    """A bull's horns set in studded brass, oxblood leather grip, a brass nose ring at its end."""
    hn = horn((.48, .2, .05), paint=.5, hue=.4, rough=.3); ox = leather((.42, .035, .035), paint=.35, rough=.34, gk=.35); br = gold((.74, .72, .22), hue=.2); gn = cloth((.14, .34, .14), paint=.3); m = w.mask(piece=[3])
    h = limb(w, 'horn', [(.8, .3, .25), (.83, .5, .25), (.88, .7, .24), (1.0, .9, .23), (1.2, 1.02, .2), (1.45, .97, .16), (1.7, .88, .125), (1.95, .83, .1), (2.2, .86, .06), (2.45, .93, .008)], hn, m); h.mirror('b'); h.flutes(7, .012, pow=4, span=(.2, 1.1))
    cf = limb(w, 'cuff', [(.79, .3, .27), (.795, .34, .295), (.81, .5, .29), (.825, .58, .29), (.83, .62, .26)], br, m); cf.ring(.05, .05, .02); cf.ring(.27, .05, .02); cf.mirror('b'); c, hh = look(w, .8, .46, m); [w.gem(f'boss{x}', (x, .46, c+hh*.93), .045, br, h=.04).mirror('b') for x in (.66, .8, .94)]
    t = limb(w, 'tie', [(1.88, .84, .1), (1.9, .84, .125), (2.1, .845, .105), (2.12, .845, .08)], gn, m); t.wrap(.06, .02, kind='ring', gap=.1, over=0); t.mirror('b')
    g = rod(w, 'grip', -1.2, .6, ox, n=7, seg=24, mask=w.mask(piece=[1], b=(-.33, .28))); g.flutes(2, .015, pow=6); k = w.lathe('yoke', [(-.36, .16), (-.34, .2), (-.28, .205), (.28, .205), (.34, .2), (.36, .16)], ox, axis='b', org=(.73, -.02, 0), seg=26); [k.ring(x, .06, .02, mat=bronze((.7, .4, .1))) for x in (-.28, .28)]
    r = w.tube('nosering', [(-1.0, .12, 0), (-1.2, .25, 0), (-1.4, .31, 0), (-1.65, .24, 0), (-1.78, 0, 0), (-1.65, -.3, 0), (-1.4, -.37, 0), (-1.2, -.31, 0), (-1.0, -.18, 0)], [(0, .07), (.12, .1), (.5, .12), (.88, .1), (1, .07)], br, seg=20); w.lathe('tip', [(-1.43, 0), (-1.3, .12), (-1.12, .24), (-1.05, .24)], ox, seg=24, flat=.8, ctr=(-.02, 0))
    for s in (1, -1): c, _ = look(w, 1.95, .84*s); w.tube(f'cord{s}', [(1.98, .84*s, c-.05), (1.93, .5*s, (c-1.2)/2), (1.89, .17*s, -1.2)], [(0, .035), (1, .032)], cord((.34, .42, .16), paint=.2), seg=10)
    cp = w.plate('cup', w.poly([(1.69, -.02), (1.73, .11), (1.87, .23), (2.03, .11), (2.14, -.02), (2.03, -.16), (1.87, -.27), (1.73, -.15)], corner=60), .06, enamel((.6, .4, .14), hue=1., paint=1., metal=.5, rough=.3), c0=-1.3); cp.round(.04); w.plate('ruby', w.poly([(1.76, -.02), (1.8, .06), (1.9, .09), (1.98, .05), (2.03, -.02), (1.98, -.1), (1.9, -.13), (1.8, -.1)], corner=80), .05, gem((.5, .1, .09), hue=1., paint=1., glow=.2), c0=-1.26).round(.05); [w.gem(f'knob{b}', (1.87, b, -1.26), .045, br, h=.03) for b in (.125, -.17)]
