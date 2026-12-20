"""Blender: pictures of a character as the game draws it, from the .dcm, standing or in any of the game's motions.
blender -b -P bl_preview.py -- <work> <who.dcm> <pictures folder> OUT_PREFIX [clip name part] [0..1 of the clip] [level]
Writes OUT_PREFIX_front/side/back/face.png."""
import bpy, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bl_char as B, bl_import
from motion import Figure

a = B.args()
work, path, folder, out = a[:4]
who = os.path.splitext(os.path.basename(path))[0]
f = Figure(work, who, path)
clip = next((c for c in f.clips() if len(a) > 4 and a[4] in c.get('name', '')), None)
if len(a) > 4 and clip is None:
    raise SystemExit('no such motion; it has: ' + ', '.join(sorted({c.get('name', '') for c in f.clips()}))[:2000])
W = f.pose(clip, f.length(clip) * float(a[5]) if len(a) > 5 else 0) if clip else f.pose()
B.empty()
pts = []
for p in f.parts:
    o = bl_import.fine(p, int(a[6]) if len(a) > 6 else 0, f.controls(p, W), np.eye(4), folder)
    pts.append(np.array([B.g(v.co) for v in o.data.vertices]))
P = np.concatenate(pts)
lo, hi = np.percentile(P, .2, 0), np.percentile(P, 99.8, 0)
mid, size = (lo + hi) / 2, (hi - lo).max() * 1.08
B.stage(900)
for name, yaw in (('front', 15), ('side', 90), ('back', 195)):
    B.shoot('%s_%s.png' % (out, name), mid, size, yaw, 5)
head = next((q for q, p in zip(pts, f.parts) if p['name'] in ('kao', 'faces2', 'face', 'cube37')), P)
B.shoot(out + '_face.png', (head.min(0) + head.max(0)) / 2, 5.2, 20, 0)
print('# ' + out)
