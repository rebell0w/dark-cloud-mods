"""backs.py OUT.jpg [ids..] : the original's front | its back (turned over so both lie the same way); without ids: every weapon whose two sides are painted differently, most different first."""
import sys, os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np, cv2
from PIL import Image, ImageDraw
from kit import Kit
from names import NAMES
from paths import ROOT as R
def side(w, s, W=520):
    """The painting seen from +c (s=1) or -c (s=-1), not turned: both pictures cover each other."""
    k = (W-10)/max(w.hi[0]-w.lo[0], w.hi[1]-w.lo[1]); H = int((w.hi[1]-w.lo[1])*k)+10; zb = np.full((H, W), -1e9); im = np.full((H, W, 3), 46, np.uint8); t = np.clip(w.tex, 0, 255).astype(np.uint8)[..., :3]; h, wd = t.shape[:2]
    for p in w.ps:
        for f, uv in zip(p['F'], p['UV']):
            q = p['abc'][f]; x = (q[:, 0]-w.lo[0])*k+5; y = H-5-(q[:, 1]-w.lo[1])*k; z = q[:, 2]*s; d = (x[1]-x[0])*(y[2]-y[0])-(x[2]-x[0])*(y[1]-y[0])
            if abs(d) < 1e-6: continue
            X, Y = np.meshgrid(np.arange(max(0, int(x.min())), min(W, int(x.max())+2)), np.arange(max(0, int(y.min())), min(H, int(y.max())+2))); u = ((X-x[0])*(y[2]-y[0])-(x[2]-x[0])*(Y-y[0]))/d; v = ((x[1]-x[0])*(Y-y[0])-(X-x[0])*(y[1]-y[0]))/d; Z = z[0]+(z[1]-z[0])*u+(z[2]-z[0])*v
            ok = (u >= 0) & (v >= 0) & (u+v <= 1); ok &= Z > zb[Y, X]; Y, X, u, v, Z = (a[ok] for a in (Y, X, u, v, Z)); U = uv[0]+(uv[1]-uv[0])*u[:, None]+(uv[2]-uv[0])*v[:, None]; zb[Y, X] = Z; im[Y, X] = t[np.clip(U[:, 1]*h, 0, h-1).astype(int), np.clip(U[:, 0]*wd, 0, wd-1).astype(int)]
    return im, zb > -1e8
ids = sys.argv[2:]; out = []
for i in ids or sorted(NAMES):
    try: w = Kit(i)
    except Exception as e: print(i, 'not read', e); continue
    (a, m), (b, n) = side(w, 1), side(w, -1); g = lambda q: cv2.GaussianBlur(q.astype(np.float32), (0, 0), 3); d = np.abs(g(a)-g(b)).max(-1)*(m & n); out.append(((d > 45).sum()/max(m.sum(), 1), i, a, b))
if not ids: out = [o for o in sorted(out, key=lambda o: -o[0]) if o[0] > .02]
print(len(out), *[f'{i}:{s:.2f}' for s, i, _, _ in out]); C = 2; hs = [o[2].shape[0]+18 for o in out]; col = [0]*C; pos = []
for h in hs: c = int(np.argmin(col)); pos.append((c*1060, col[c])); col[c] += h
O = Image.new('RGB', (C*1060, max(col))); D = ImageDraw.Draw(O)
for (x, y), (s, i, a, b) in zip(pos, out): O.paste(Image.fromarray(a), (x, y+16)); O.paste(Image.fromarray(b), (x+525, y+16)); D.text((x+4, y+2), f'{i} {NAMES[i][1]} front | back {s:.2f}', fill='yellow')
O.save(sys.argv[1], quality=88); print(O.size)
