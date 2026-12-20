"""The shared material library. Every weapon is painted with these, so one steel is one steel everywhere. Colours are sRGB 0..1.
A material is (name, settings); settings not given come from PRESET. Units are the game's own."""
import numpy as np, cv2
blur = lambda a, s: cv2.GaussianBlur(np.asarray(a, np.float32), (0, 0), max(s, .3)) if s > .3 else np.asarray(a, np.float32)
sm = lambda x: np.clip(x, 0, 1)**2*(3-2*np.clip(x, 0, 1))
mix = lambda a, b, t: a*(1-t)+b*t
BASE = dict(tint=(.6, .6, .6), metal=0., rough=.5, paint=.3, hue=0., low=.08, edge=None, edgek=.6, cav=None, cavk=.6, grain=None, gk=1., worn=.3, glow=0., sheen=0., sat=1., spot=0., tip=None)
PRESET = {
 'steel': dict(tint=(.7, .72, .76), metal=1, rough=.27, edge=(.96, .97, 1), cav=(.2, .21, .26), cavk=.8, grain='cast', low=.08, worn=.45),
 'blade': dict(tint=(.82, .84, .88), metal=.82, rough=.25, edge=(1, 1, 1), cav=(.34, .35, .4), cavk=.65, grain='brush', low=.05, worn=.5, gk=.7, paint=.75),
 'iron': dict(tint=(.45, .46, .5), metal=1, rough=.46, edge=(.83, .84, .88), edgek=.8, cav=(.13, .12, .13), grain='forge', low=.16, worn=.6),
 'rust': dict(tint=(.45, .41, .38), metal=.85, rough=.58, edge=(.72, .7, .68), edgek=.6, cav=(.24, .13, .08), cavk=.9, grain='forge', low=.25, spot=.7, worn=.9),
 'gold': dict(tint=(.93, .74, .36), metal=1, rough=.28, edge=(1, .91, .62), cav=(.32, .18, .07), cavk=.8, grain='cast', low=.07, worn=.3),
 'oldgold': dict(tint=(.78, .64, .38), metal=1, rough=.4, edge=(.98, .88, .6), edgek=.75, cav=(.2, .14, .08), cavk=.85, grain='cast', low=.14, worn=.5),
 'bronze': dict(tint=(.67, .48, .3), metal=1, rough=.38, edge=(.95, .74, .5), edgek=.7, cav=(.17, .12, .08), cavk=.85, grain='cast', low=.14, worn=.5),
 'copper': dict(tint=(.82, .5, .38), metal=1, rough=.33, edge=(1, .76, .62), cav=(.26, .12, .08), cavk=.8, grain='cast', low=.1),
 'silver': dict(tint=(.87, .88, .9), metal=1, rough=.2, edge=(1, 1, 1), cav=(.26, .27, .32), cavk=.8, grain='cast', low=.05, worn=.25),
 'enamel': dict(tint=(.2, .3, .6), metal=0, rough=.2, edge=None, cav=None, cavk=.35, low=.05, worn=.15, sheen=.2, grain='pit'),  # painted or lacquered metal
 'lacquer': dict(tint=(.12, .12, .14), metal=.0, rough=.24, cavk=.4, low=.06, worn=.25, grain='pit'),
 'leather': dict(tint=(.5, .28, .13), metal=0, rough=.58, edge=None, edgek=.45, cavk=.85, grain='leather', low=.16, worn=.5),
 'cloth': dict(tint=(.2, .3, .55), metal=0, rough=.86, edgek=.3, cavk=.7, grain='weave', low=.1, worn=.3),
 'cord': dict(tint=(.6, .2, .2), metal=0, rough=.8, edgek=.35, cavk=.85, grain='twist', low=.08, worn=.3),
 'wood': dict(tint=(.5, .33, .18), metal=0, rough=.52, edgek=.35, cavk=.75, grain='wood', low=.1, worn=.4),
 'bone': dict(tint=(.84, .78, .64), metal=0, rough=.45, edgek=.3, cav=(.38, .27, .16), cavk=.75, grain='bone', low=.1, worn=.4),
 'horn': dict(tint=(.4, .33, .26), metal=0, rough=.36, edgek=.3, cavk=.7, grain='horn', low=.12, worn=.4),
 'stone': dict(tint=(.55, .54, .52), metal=0, rough=.82, edgek=.5, cavk=.7, grain='stone', low=.16, worn=.6),
 'hide': dict(tint=(.4, .5, .3), metal=0, rough=.5, edgek=.35, cavk=.75, grain='leather', low=.12, worn=.3),   # skin, scales, shells
 'feather': dict(tint=(.8, .8, .78), metal=0, rough=.62, edgek=.35, cavk=.7, grain='vane', low=.08, worn=.2),
 'plant': dict(tint=(.35, .55, .25), metal=0, rough=.5, edgek=.4, cavk=.7, grain='bone', low=.12, worn=.2),
 'rubber': dict(tint=(.62, .3, .2), metal=0, rough=.55, edgek=.2, cavk=.5, grain='pit', low=.06, worn=.3),
 'gem': dict(tint=(.1, .35, .9), metal=0, rough=.06, edgek=0, cavk=.0, low=0, worn=0, glow=.12, grain='gem', paint=0),
 'glass': dict(tint=(.6, .8, .9), metal=0, rough=.05, edgek=0, cavk=0, low=0, worn=0, glow=.1, grain='gem', paint=0),
 'plain': dict(),
}
def make(name):
    def f(tint=None, **k):
        d = dict(k)
        if tint is not None: t = tuple(tint); d['tint'] = tuple(x/255 for x in t) if max(t) > 1.01 else t
        return (name, tuple(sorted((a, tuple(b) if isinstance(b, list) else b) for a, b in d.items())))
    return f
M = {n: make(n) for n in PRESET}; globals().update(M)
def noise(shape, R, size, rng, oct=4, gain=.5):
    """Smooth noise about -1..1 with features size = (along u, along v) units."""
    H, W = shape; out = np.zeros(shape, np.float32); a, tot = 1., 0
    for o in range(oct):
        w, h = max(2, int(np.ceil(W/(size[0]*R)*2**o))+3), max(2, int(np.ceil(H/(size[1]*R)*2**o))+3)
        if w > W*1.5 and h > H*1.5: break
        w, h = min(w, W*2), min(h, H*2); out += a*cv2.resize(rng.standard_normal((h, w)).astype(np.float32), (W, H), interpolation=cv2.INTER_CUBIC); tot += a*a; a *= gain
    return out/max(tot, 1e-6)**.5*.8
def cells(shape, R, size, rng):
    """Distance to the nearest of scattered points: pebbled leather, hammer marks."""
    H, W = shape; n = max(4, int(W*H/(size*R)**2)); n = min(n, 200000); im = np.ones(shape, np.uint8); im[rng.integers(0, H, n), rng.integers(0, W, n)] = 0; return np.minimum(cv2.distanceTransform(im, cv2.DIST_L2, 3)/(size*R), 1)
def grain(kind, c, rng, k):
    """(height in units, tone about 0, roughness about 0)"""
    S, R = c['U'].shape, c['R']; z = np.zeros(S, np.float32); n = lambda a, b, o=4: noise(S, R, (a, b), rng, o)
    if kind == 'brush':
        f = n(1.2, .012, 2); g = n(.5, .03, 3); s = scratches(S, R, rng, .9*k); return f*.00007*k-s*.0008, (f*.012+g*.02)*k+s*.06, f*.03*k+g*.05+s*.10
    if kind == 'forge':
        a = cells(S, R, .16, rng); g = n(.25, .25); p = np.clip(n(.05, .05, 3)-.9, 0, 1); return (a*.006+g*.0018-p*.004)*k, g*.06-p*.25, g*.07+p*.2
    if kind == 'cast':
        g = n(.16, .16); p = np.clip(n(.045, .045, 3)-1.1, 0, 1); s = scratches(S, R, rng, .4*k); return g*.0009*k-p*.0025-s*.0008, g*.035-p*.15+s*.05, g*.06+p*.1+s*.08
    if kind == 'pit': g = n(.3, .3); p = np.clip(n(.05, .05, 2)-1.3, 0, 1); s = scratches(S, R, rng, .3*k); return g*.0005*k-p*.0016-s*.0006, g*.02-p*.12+s*.06, g*.04+p*.1+s*.1
    if kind == 'leather':
        a = cells(S, R, .034, rng); b = cells(S, R, .07, rng); g = n(.2, .2); w = np.abs(n(.35, .09, 3)); return (np.minimum(a*1.4, .7)*.0042+b*.0022+np.clip(w*4, 0, .5)*.0015)*k, (np.minimum(a*1.6, .8)-.6)*.14+g*.09-np.clip(.06-w, 0, .06)*1.2, (.5-a)*.1+g*.05
    if kind == 'weave': f = .018; q = np.sin(c['U']/f*np.pi)*np.sin(c['V']/f*np.pi); g = n(.25, .25); return q*.0011*k, q*.05+g*.05, g*.04
    if kind == 'twist': q = np.sin((c['U']+c['V']*.9)/.022*np.pi); g = n(.2, .2); return q*.0016*k, q*.06+g*.05, g*.04
    if kind == 'wood':
        w = n(3., .28, 3); r = np.sin((c['V']/.075+w*2.2)*np.pi); f = n(.9, .012, 2); p = np.clip(n(.35, .014, 2)-1.1, 0, 1); return (r*.0012+f*.0005-p*.003)*k, r*.09+f*.05-p*.25+w*.05, -r*.05+p*.2
    if kind == 'bone': g = n(.7, .1); f = n(.6, .02, 2); p = np.clip(n(.05, .04, 2)-1.2, 0, 1); return (g*.0016-p*.003+f*.0004)*k, g*.06+f*.03-p*.25, g*.05+p*.1
    if kind == 'horn': g = n(.16, 1.); f = n(1., .02, 2); return (g*.0022+f*.0005)*k, g*.09+f*.04, g*.05
    if kind == 'stone': g = n(.3, .3, 5); p = np.clip(n(.06, .06, 3)-.8, 0, 1); cr = np.clip(.05-np.abs(n(.8, .8, 4)), 0, .05)*20; return (g*.005-p*.006-cr*.005)*k, g*.08-p*.15-cr*.25, g*.04
    if kind == 'vane': q = np.sin(c['V']/.02*np.pi+n(.3, .2)*2.5)*np.clip(n(.5, .1)+.6, 0, 1); g = n(.6, .06); return q*.0007*k, q*.035+g*.06, g*.04
    return z, z, z
def scratches(S, R, rng, k):
    """A few long thin marks, mostly along the piece."""
    im = np.zeros(S, np.uint8); H, W = S; area = W*H/R**2; m = int(min(90, area*7*k)+rng.random())
    for _ in range(m):
        x, y = rng.random()*W, rng.random()*H; L = R*(.06+.35*rng.random()**2); t = rng.normal(0, .45)+(np.pi/2 if rng.random() < .25 else 0); cv2.line(im, (int(x*16), int(y*16)), (int((x+np.cos(t)*L)*16), int((y+np.sin(t)*L)*16)), int(90+150*rng.random()), 1, cv2.LINE_AA, 4)
    return blur(im, .6)/255
def paint(mat, c, rng):
    """c: U, V, R, conv (edges 0..1), cave (hollows 0..1), art (0..1 rgb), tone (its light and dark about 1), h. -> base rgb, rough, metal, glow, height."""
    name, over = mat; p = {**BASE, **PRESET[name], **dict(over)}; S = c['U'].shape
    if np.ptp(c['art']) < 1e-3: p['hue'] = p['paint'] = 0  # a piece the original has no picture of
    g, gt, gr = grain(p['grain'], c, rng, p['gk']); t = np.array(p['tint'], np.float32); col = np.broadcast_to(t, S+(3,)).copy(); low = noise(S, c['R'], (.7, .7), rng, 4)
    if p['hue']: L = np.maximum(c['art'].max(-1, keepdims=True), .04); a = c['art']; k = a/c['tone'][..., None].clip(.25, 1.6); col = mix(col, k.clip(0, 1), p['hue'])
    if p['grain'] == 'gem': return _gem(p, c, mix(col, c['art'], min(p['hue'], p['paint'])), rng)
    if p['sat'] != 1: l = (col @ np.array([.3, .59, .11], np.float32))[..., None]; col = l+(col-l)*p['sat']
    light = mix(1, c['tone'].clip(.25, 1.6), p['paint'])[..., None] if p['hue'] < .5 or not p['paint'] else mix(1, c['tone'].clip(.25, 1.6), max(p['paint'], .8))[..., None]
    if p['paint'] and p['hue'] < .5 and not c.get('wrap'): light = carried(c, min(.5+.6*p['paint'], .95))
    col = col*(1+p['low']*low+gt)[..., None]*light
    e = col*1.35+.06 if p['edge'] is None else np.array(p['edge'], np.float32); cv = col*[.34, .3, .3] if p['cav'] is None else np.array(p['cav'], np.float32); wn = noise(S, c['R'], (.3, .3), rng, 4)
    ke = np.clip(c['conv']*(1+p['worn']*wn*1.2), 0, 1)*p['edgek']; kc = np.clip(c['cave']*(1+.35*wn), 0, 1)*p['cavk']; col = mix(col, e, ke[..., None]); col = mix(col, cv, kc[..., None]); rough = p['rough']+gr+p['low']*low*.5-.06*ke+.25*kc*(1 if p['metal'] else .4); metal = np.full(S, p['metal'], np.float32)*(1-.5*kc*(p['metal'] > .5))
    if p['spot']:  # rust or tarnish blooms
        q = sm((noise(S, c['R'], (.55, .4), rng, 6, .62)+c['cave']*.9-1.15+p['spot'])*1.6)*p['spot']; r = mix(np.array([.36, .2, .12]), np.array([.55, .31, .16]), sm(wn*.5+.5)[..., None]); col = mix(col, r, q[..., None]); rough = mix(rough, .85, q); metal = mix(metal, .15, q); g = g+q*.004*wn
    return col.clip(0, 1), rough.clip(.04, 1), metal.clip(0, 1), np.full(S, p['glow'], np.float32), g.astype(np.float32)
def carried(c, much):
    """What the game's own picture does within this material: its painted light, fades, streaks and stains, as a factor on the material's colour (1 at the place's usual colour)."""
    a = np.maximum(np.dstack([blur(c['art'][..., k], .018*c['R']) for k in range(3)]), .02); here = c['here']
    if here.sum() < 60: return np.ones(a.shape[:2]+(1,), np.float32)
    l = a @ np.array([.3, .59, .11], np.float32); top = here & (l >= np.percentile(l[here], 45)); usual = np.median(a[top], axis=0); f = a/usual; m = (l/max(l[top].mean(), .02))[..., None]; f = m*(f/np.maximum(m, .05)).clip(.5, 2)**.4; m = f.max(-1, keepdims=True)
    return (f*np.minimum(1, 1.5/m)).clip(.12, 1.5)**much
def _gem(p, c, col, rng):
    """A cut or polished stone: deep in the middle, light gathered at the far side."""
    n = c['N']; S = c['U'].shape; up = n[..., 1] if n is not None else np.zeros(S, np.float32); z = np.abs(n[..., 2]) if n is not None else np.ones(S, np.float32); k = noise(S, c['R'], (.25, .25), rng, 3)
    deep = mix(.55, 1.25, sm(.5-.75*up))*mix(1.2, .8, sm(z)); lit = sm((-up-.25)*1.6)*(1-z*.5); out = col*deep[..., None]*(1+.07*k[..., None]); out = mix(out, np.minimum(col*1.5+.22, 1), (lit*.75)[..., None]); hot = sm((up-.45)*3)*sm((z-.35)*3)*.0
    return out.clip(0, 1), np.full(S, p['rough'], np.float32), np.full(S, p['metal'], np.float32), (p['glow']*(1+1.5*lit)).astype(np.float32), np.zeros(S, np.float32)
