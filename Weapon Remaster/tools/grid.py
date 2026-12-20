"""grid.py ID a0 a1 b0 b1 OUT.jpg : the original's painted front, large, with the weapon's own coordinates drawn over it (for writing the specs)."""
import sys, os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np, cv2
from kit import Kit
id, (a0, a1, b0, b1), out = sys.argv[1], map(float, sys.argv[2:6]), sys.argv[6]
w = Kit(id); s = min(1500/(a1-a0), 1100/(b1-b0)); A, B = np.meshgrid(np.arange(a0, a1, 1/s), np.arange(b1, b0, -1/s)); im = w.art_ab(A, B).clip(0, 255).astype(np.uint8)[..., ::-1].copy()
f = cv2.remap((w.front[2] >= 0).astype(np.float32), ((A-w.vlo[0])*w.vR).astype(np.float32), ((B-w.vlo[1])*w.vR).astype(np.float32), cv2.INTER_LINEAR); im[f < .5] = 40
st = next(q for q in (.1, .2, .5, 1) if q*s > 55)
for v in np.arange(np.ceil(a0/st)*st, a1, st): x = int((v-a0)*s); cv2.line(im, (x, 0), (x, im.shape[0]), (200, 200, 200), 1); cv2.putText(im, f'{v:.1f}', (x+2, 12), 0, .42, (0, 255, 255), 1)
for v in np.arange(np.ceil(b0/st)*st, b1, st): y = int((b1-v)*s); cv2.line(im, (0, y), (im.shape[1], y), (200, 200, 200), 1); cv2.putText(im, f'{v:.1f}', (2, y-3), 0, .42, (0, 255, 255), 1)
cv2.imwrite(out, im, [1, 92])
