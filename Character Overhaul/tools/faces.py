"""The faces, painted softly in the game's own drawn style. Toan's is painted whole; the others keep the game's picture, with the
eyes and brows painted anew over it, because they move. Pictures lie with the chin at the top: v grows towards the forehead.
py faces.py OUT.jpg [texture...] : a look at the painted faces."""
import numpy as np

# box: the eye's box u0 u1 v0 v1 (the side with the smaller u). up, lo: the lids, inner corner to outer, in the box's own -1..1 (x away
# from the nose, y up). iris: centre, radii. pupil: radii in the iris. col: the iris dark, middle, light. ink: lines. shade: soft shadow.
# brow: its middle line from the nose out, with widths, in the picture's 0..1. lash: how heavy the lid's line is. lidW: how far past the
# eye the closed lid reaches. lidC, wing: paint on the lid, its line outwards. nose, lip: the shadow under each. was: where the game drew.
LOOK = {'c01d01': {'was': {'box': (.205,.41,.437,.612), 'brow': [(.448,.640),(.40,.664),(.33,.690),(.25,.697),(.168,.672)], 'mouth': [(.5,.247),(.455,.248),(.42,.246),(.398,.243)]},
    'box': (.205, .41, .437, .612),
    'up': [(-.935,.04),(-.74,.546),(-.41,.89),(.02,.99),(.56,.90),(.885,.61),(.94,.42)],
    'lo': [(-.935,.04),(-.85,-.41),(-.63,-.72),(-.36,-.91),(.02,-.91),(.45,-.63),(.745,-.15),(.94,.42)],
    'iris': (-.08,.06,.60,.84), 'pupil': (.46,.50), 'col': ((.10,.055,.035),(.27,.155,.085),(.50,.31,.17)), 'ink': (.10,.055,.04),
    'brow': [(.441,.621),(.395,.652),(.311,.684),(.244,.681),(.172,.652)], 'browW': (.0085,.0145,.0145,.0095,.0010), 'browC': (.155,.09,.06),
    'nose': (.5,.326,.036,.022), 'mouth': [(.5,.252),(.455,.252),(.42,.247),(.402,.240)], 'lip': (.5,.194,.042,.012), 'shade': (.80,.47,.33), 'hair': (.36,.225,.15)},
  # the others keep the game's picture: only the eyes and brows are painted anew
  'c04b01': {'box': (.20,.42,.44,.655), 'up': [(-.955,.07),(-.66,.395),(-.36,.70),(0,.80),(.32,.69),(.64,.535),(.80,.255)],
    'lo': [(-.955,.07),(-.86,-.255),(-.68,-.72),(-.5,-.88),(0,-.925),(.36,-.88),(.59,-.675),(.71,-.44),(.80,.255)],
    'iris': (-.14,-.06,.53,.82), 'pupil': (.32,.60), 'col': ((.22,.12,.03),(.60,.39,.09),(.88,.68,.25)), 'ink': (.09,.045,.035), 'shade': (.72,.50,.38), 'lash': 1.6, 'lidW': 1.20,
    'brow': [(.410,.698),(.394,.715),(.365,.732),(.33,.743),(.30,.746),(.26,.741),(.222,.731)], 'browW': (.0075,.0125,.0145,.0145,.012,.0065,.0008), 'browC': (.17,.085,.06)},
  'c06a01': {'box': (.333,.422,.686,.735), 'up': [(-.88,-.20),(-.62,.36),(-.17,.64),(.28,.46),(.74,-.14)], 'lo': [(-.88,-.20),(-.60,-.74),(-.17,-.90),(.34,-.84),(.74,-.14)],
    'iris': (.06,-.04,.46,.58), 'pupil': (.62,.62), 'col': ((.045,.028,.02),(.11,.065,.04),(.22,.135,.08)), 'ink': (.05,.035,.03), 'shade': (.70,.46,.32), 'lash': 1.5, 'lidW': 1.12, 'fold': 0,
    'brow': [(.412,.764),(.395,.775),(.365,.784),(.335,.786),(.307,.780)], 'browW': (.0100,.0185,.0215,.0180,.0050), 'browC': (.075,.06,.05)},
  'c05a01': {'box': (.262,.430,.525,.672), 'up': [(-.952,0),(-.643,.36),(-.345,.63),(-.048,.77),(.25,.84),(.548,.77),(.786,.565),(.857,.29)],
    'lo': [(-.952,0),(-.94,-.32),(-.76,-.73),(-.464,-.87),(.012,-.92),(.31,-.92),(.607,-.73),(.786,-.32),(.857,.29)],
    'iris': (-.03,-.02,.57,.80), 'pupil': (.38,.50), 'col': ((.02,.12,.075),(.07,.36,.22),(.33,.70,.47)), 'ink': (.05,.03,.035), 'shade': (.45,.26,.20), 'lash': 1.5, 'lidW': 1.45, 'lidC': (.50,.17,.15),
    'wing': [(.35,.86),(.72,.80),(1.0,.86),(1.38,.97)], 'fold': 0,
    'brow': [(.443,.699),(.42,.719),(.39,.745),(.355,.766),(.32,.783),(.28,.793),(.24,.789),(.203,.770)], 'browW': (.0035,.0095,.013,.013,.0115,.0085,.005,.0006), 'browC': (.07,.075,.20), 'browIn': (.36,.45,.76)},
  'c10a01': {'box': (.318,.404,.772,.824), 'up': [(-.86,-.115),(-.674,.50),(-.326,.80),(.14,.84),(.488,.70),(.72,.27),(.79,-.25)], 'lo': [(-.86,-.115),(-.674,-.54),(-.21,-.77),(.37,-.81),(.674,-.70),(.79,-.25)],
    'iris': (-.04,.02,.46,.52), 'pupil': (.50,.50), 'col': ((.09,.045,.025),(.24,.13,.065),(.42,.25,.13)), 'ink': (.07,.035,.025), 'shade': (.40,.20,.13), 'lash': 1.35, 'fold': 0, 'brow': None}}


def curve(points, n=96):
    """A smooth line through the points (centripetal Catmull-Rom)."""
    p = np.asarray(points, float)
    p = np.vstack([2 * p[0] - p[1], p, 2 * p[-1] - p[-2]])
    out = []
    for a, b, c, d in zip(p, p[1:], p[2:], p[3:]):
        t = np.linspace(0, 1, n // (len(p) - 3) + 1)[:-1, None]
        out.append(.5 * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t ** 2 + (3 * b - a - 3 * c + d) * t ** 3))
    return np.vstack(out + [p[-2:-1]])


def step(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


class Canvas:
    """One half of a face at a time: u is mirrored for the other side (`side` -1 or 1), all in pixels of the whole picture."""

    def __init__(self, c):
        self.c, self.n = c, c.shape[0]

    def window(self, u0, u1, v0, v1):
        x0, x1 = max(int(u0 * self.n), 0), min(int(np.ceil(u1 * self.n)), self.n)
        y0, y1 = max(int(v0 * self.n), 0), min(int(np.ceil(v1 * self.n)), self.n)
        v, u = np.mgrid[y0:y1, x0:x1]
        return (slice(y0, y1), slice(x0, x1)), (u + .5) / self.n, (v + .5) / self.n

    def lay(self, at, colour, a):
        self.c[at] += (np.asarray(colour) - self.c[at]) * np.clip(a, 0, 1)[..., None]

    def stroke(self, pts, widths, colour, alpha=1., soft=1.2):
        """A tapering line."""
        pts, w = np.asarray(pts), np.interp(np.linspace(0, 1, len(pts)), np.linspace(0, 1, len(widths)), widths)
        m = w.max() + 6 * soft / self.n
        at, u, v = self.window(pts[:, 0].min() - m, pts[:, 0].max() + m, pts[:, 1].min() - m, pts[:, 1].max() + m)
        best = np.full(u.shape, 9.)
        for k in range(len(pts) - 1):
            a, d = pts[k], pts[k + 1] - pts[k]
            l2 = d @ d
            if l2 == 0:
                continue
            t = np.clip(((u - a[0]) * d[0] + (v - a[1]) * d[1]) / l2, 0, 1)
            e = np.hypot(u - a[0] - t * d[0], v - a[1] - t * d[1])
            best = np.minimum(best, e - (w[k] + (w[k + 1] - w[k]) * t))
        self.lay(at, colour, alpha * (1 - step(-soft, soft, best * self.n)))


def blob(u, v, cu, cv, ru, rv):
    return np.exp(-((u - cu) / ru) ** 2 - ((v - cv) / rv) ** 2)


def clear(c, was, blur):
    """The skin without what was drawn on it: each drawn place filled from the skin round it. `was`: where the game drew it."""
    n = c.shape[0]
    v, u = (np.mgrid[0:n, 0:n] + .5) / n
    l = c @ np.array([.299, .587, .114])
    f = np.abs(u - .5)
    hole = np.zeros((n, n), bool)
    x0, x1, y0, y1 = was['box']
    b = np.array(was['brow'])
    m = np.array(was['mouth'])
    for lo, hi, below, above in ((.5 - x1 - .035, .5 - x0 + .065, y0 - .05, y1 + .045), (.5 - b[:, 0].max() - .04, .5 - b[:, 0].min() + .028, b[:, 1].min() - .05, b[:, 1].max() + .03),
                                 (0, .5 - m[:, 0].min() + .035, m[:, 1].min() - .12, m[:, 1].max() + .055), (0, .075, m[:, 1].max(), y0 + .02)):
        hole |= (f > lo) & (f < hi) & (v > below) & (v < above)
    skin = ~hole & (l > blur(l, 40) * .90) & (l > .45)
    out, w = c.copy(), skin.astype(float)
    est = np.zeros_like(c)
    for s in (200, 90, 40, 18):
        wb = blur(w, s)
        e = blur(c * w[..., None], s) / np.maximum(wb, 1e-4)[..., None]
        est = e if s == 200 else est + (e - est) * step(.10, .45, wb)[..., None]
    soft = blur(hole.astype(float), 26)
    return out + (blur(est, 16) - out) * step(.12, .62, soft)[..., None]


def eye(k, look, side):
    """One eye drawn on `k`: (its window, how far down the lid each point lies 0..1, the part of the ball that turns)"""
    u0,u1,v0,v1 = look['box']; cu,cv,hw,hh = (u0+u1)/2,(v0+v1)/2,(u1-u0)/2,(v1-v0)/2
    if side > 0: cu = 1-cu
    to = lambda p: np.c_[cu+side*np.asarray(p)[:,0]*hw, cv+np.asarray(p)[:,1]*hh]
    up, lo = curve(look['up']), curve(look['lo'])
    at,u,v = k.window(cu-hw*1.6,cu+hw*1.6,cv-hh*1.6,cv+hh*1.8)
    x,y = (u-cu)/hw*side,(v-cv)/hh
    mono = lambda c: c[np.r_[True, np.diff(np.maximum.accumulate(c[:,0])) > 1e-6]]
    U,L = np.interp(x,*mono(up).T,left=-9,right=-9), np.interp(x,*mono(lo).T,left=9,right=9)
    px = hh*k.n; inside = step(-1.,1.,(U-y)*px)*step(-1.,1.,(y-L)*px)
    deep = np.maximum(U-y,0)*hh/hw
    white = np.array([.86,.845,.82]); ball = white+(np.array([.50,.46,.47])-white)*step(.46,.04,deep)[...,None]; ball = ball*(1-.22*step(.55,1.05,np.abs(x)))[...,None]
    ix,iy,rx,ry = look['iris']; ry = ry*hw/hh
    dx,dy = (x-ix)/rx,(y-iy)/ry; r = np.hypot(dx,dy); q = 1.6/(rx*hw*k.n)
    dark,mid,light = (np.array(c) for c in look['col'])
    body = mid+(dark-mid)*step(-.15,.75,dy)[...,None]
    low = np.hypot(dx,(dy+.50)/.62)                                   # the light gathers low in the eye
    body = body+(light-body)*(step(.92,.35,low)*.95)[...,None]
    body = body+(dark*.7-body)*(step(.80,.98,r)*.9)[...,None]          # its rim
    pw,ph = look['pupil']; pu = np.hypot(dx/pw,dy/ph)
    body = body+(dark*.22-body)*step(1+q*2.5,1-q*2.5,pu)[...,None]
    body = body*(1-.50*step(.50,.05,deep))[...,None]
    ball = ball+(body-ball)*step(1+q,1-q,r)[...,None]
    d = np.hypot(dx*side+.30,(dy-.36)*ry*hh/(rx*hw))                    # one light makes both eyes' glints on the same side
    ball = ball+(np.array([.96,.95,.92])-ball)*step(.19+q,.19-q,d)[...,None]
    k.lay(at,ball,inside)
    w,ink = hw*look.get('lash',1),look['ink']
    if 'lidC' in look:                                                  # the colour worn on the lid: most by the nose
        U1 = np.interp(x,*mono(up).T); k.lay(at,look['lidC'],(1-inside)*step(-.05,.04,y-U1)*step(.40,.16,y-U1)*step(-1.02,-.80,x)*step(.55,-.35,x)*.80)
    if 'wing' in look: k.stroke(to(curve(look['wing'],24)),(w*.06,w*.11,w*.07,w*.003),ink,1.,1.3)
    k.stroke(to(up),(w*.035,w*.065,w*.085,w*.095,w*.105,w*.10),ink,1.,1.3)
    k.stroke(to(lo[int(len(lo)*.80):]),(w*.012,w*.05,w*.085),ink,1.,1.3) # down the outer side
    k.stroke(to(lo[int(len(lo)*.30):int(len(lo)*.68)]),(w*.004,w*.030,w*.030,w*.004),ink,.95,1.3)
    fold = up[int(len(up)*.22):int(len(up)*.80)]
    if look.get('fold',1): k.stroke(to(np.c_[fold[:,0],fold[:,1]+(.36 if 'lidC' in look else .27)]),(w*.002,w*.014,w*.016,w*.002),np.array(look['shade'])*.80,.75,1.6)
    U2,L2 = np.interp(x,*mono(up).T),np.interp(x,*mono(lo).T)         # past the corners too: the lid covers every lash
    top,bot = U2+.24,(np.where(x<-.55,np.minimum(L2,np.interp(x+.20,*mono(lo).T)),L2) if 'lidW' in look else L2)-.16; span = np.maximum(top-bot,1e-3)
    out_ = look.get('lidW',.985); ok = (y<top+(.16 if out_>1 else 0))&(y>bot)&(x>-out_)&(x<1.07)
    move = inside*step(.02,.22,U-y)*step(.02,.20,y-L)*step(1.,.66,np.abs(x+.02))*min(1.,hw/.10)   # a small eye glances less far, or skin comes into its corner
    far = .86-.14*step(-.62,-.84,x) if 'lidW' in look else .86           # the outer lashes go under altogether
    return at,np.where(ok,.12+far*np.clip((top-y)/span,0,1),0),move


def wipe(c, look, blur):
    """The picture without its eyes and brows: skin drawn in from round them."""
    n = c.shape[0]; v,u = (np.mgrid[0:n,0:n]+.5)/n; f = np.where(u>.5,1-u,u); l = c@np.array([.299,.587,.114])
    u0,u1,v0,v1 = look['box']; e = .012
    hole = (f>u0-e-(.035 if 'wing' in look else 0))&(f<u1+e)&(v>v0-e-(.022 if 'wing' in look else 0))&(v<v1+e)
    if look['brow']:
        b,w = curve(look['brow'],64),max(look['browW'])+.011
        d = np.full((n,n),9.)
        for p in b[::4]: d = np.minimum(d,np.hypot(f-p[0],v-p[1]))
        hole |= d<w
    skin = (~hole&(l>np.median(l[hole|(blur(hole.astype(float),30)>.02)])*.55)).astype(float)
    est = np.zeros_like(c)
    for s in (120,50,22,10):
        wb = blur(skin,s); q = blur(c*skin[...,None],s)/np.maximum(wb,1e-4)[...,None]; est = q if s==120 else est+(q-est)*step(.08,.40,wb)[...,None]
    return c+(est-c)*step(.15,.75,blur(hole.astype(float),7))[...,None]


def over(c, look, blur):
    """The game's own picture, with the eyes and brows painted anew: they have to move."""
    n = c.shape[0]; c = wipe(blur(c,1.7),look,blur); k = Canvas(c.copy())
    lid,move = np.zeros((n,n)),np.zeros((n,n))
    for s in (-1,1):
        w,d,g = eye(k,look,s); lid[w]=np.maximum(lid[w],d); move[w]=np.maximum(move[w],g)
    if look['brow']:
        b = curve(look['brow'],64)
        for s in (-1,1):
            p = np.c_[b[:,0] if s<0 else 1-b[:,0],b[:,1]]; k.stroke(p,look['browW'],look['browC'],1.,1.4)
            if 'browIn' in look: k.stroke(p,np.maximum(np.array(look['browW'])-.0040,.0),look['browIn'],1.,1.6)
    shut = c.copy()
    if 'lidC' in look: shut += (np.array(look['lidC'])-shut)*(blur(((lid>0)&(move>0).any(0)).astype(float),4)*.6)[...,None]
    return np.clip(k.c,0,1),np.clip(shut,0,1),lid,move


def paint(c, name, blur):
    """(the painted face, its skin with closed eyes, how far down the lid each point lies, the part of the eye that turns)"""
    look,n = LOOK[name],c.shape[0]
    if 'was' not in look: return over(c,look,blur)
    c = clear(c,look['was'],blur); v,u = (np.mgrid[0:n,0:n]+.5)/n
    l = c@np.array([.299,.587,.114])
    m = blur(((l<.47)&(v>.60)).astype(float),n/110); hair = step(.40,.60,blur(m,n/200)) # the hairline: one clean edge
    sk = ((m<.02)&(l>.45)).astype(float); skin = np.zeros_like(c)
    for s in (n/6,n/16,n/30):
        wb = blur(sk,s); e = blur(c*sk[...,None],s)/np.maximum(wb,1e-4)[...,None]; skin = e if s==n/6 else skin+(e-skin)*step(.10,.45,wb)[...,None]
    c = skin+(np.array(look['hair'])-skin)*hair[...,None]
    k = Canvas(c); at,u,v = k.window(0,1,0,1); shade = np.array(look['shade'])
    cu,cv,hw,hh = look['nose']                                          # the shadow under the tip: wide above, a point below
    f = np.abs(u-cu)/hw; k.lay(at,shade,step(.30,-.25,np.maximum(f**1.5-1-(v-cv)/hh*.9, (v-cv)/hh-.55+.5*f))*.80)
    cu,cv,hw,hh = look['lip']; k.lay(at,shade,step(1.3,.5,np.hypot((u-cu)/hw,(v-cv)/hh))*.55)
    for s in (-1,1): k.lay(at,(.93,.50,.38),blob(u,v,.5+s*.235,.365,.10,.06)*.26); k.lay(at,shade,blob(u,v,.5+s*.052,.455,.026,.085)*.30); k.lay(at,shade,blob(u,v,.5+s*.19,.585,.13,.028)*.24)
    q = curve(look['mouth'],64); k.stroke(np.vstack([q[::-1],np.c_[1-q[1:,0],q[1:,1]]]),(.0012,.0034,.0030,.0034,.0012),look['ink'],1.,1.3)
    lid,move,bare = np.zeros((n,n)),np.zeros((n,n)),c.copy()
    for s in (-1,1):
        w,d,g = eye(k,look,s); lid[w]=np.maximum(lid[w],d); move[w]=np.maximum(move[w],g)
    b = curve(look['brow'],64)
    for s in (-1,1): k.stroke(np.c_[b[:,0] if s<0 else 1-b[:,0],b[:,1]],look['browW'],look['browC'],1.,1.3)
    return np.clip(k.c,0,1),np.clip(bare,0,1),lid,move


if __name__ == '__main__':
    import sys
    from PIL import Image
    import materials as M
    names = sys.argv[2:] or list(LOOK)
    out = Image.new('RGB', (900 * len(names), 900))
    for i, nm in enumerate(names):
        a = np.asarray(Image.open(M.find(M.ZONES[nm][0])).convert('RGB').resize((2048, 2048), Image.LANCZOS), float) / 255
        p = paint(a, nm, M.blur)[0]
        out.paste(Image.fromarray(np.uint8(p * 255)).transpose(Image.FLIP_TOP_BOTTOM).resize((900, 900), Image.LANCZOS), (900 * i, 0))
    out.save(sys.argv[1], quality=92)
