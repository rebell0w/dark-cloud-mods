"""py cmp.py id.. : puts the rendered views together: left original, right remaster -> out/cmp/<id>.jpg"""
import sys, os
from PIL import Image, ImageDraw, ImageFont
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from names import NAMES
from paths import ROOT as R; F = ImageFont.truetype('arial.ttf', 24); G = ImageFont.truetype('arialbd.ttf', 30)
for id in sys.argv[1:]:
    I = {(v, k): Image.open(f'{R}/work/build/{id}/{v}_{k}.png') for v in ('front', 'turn', 'hilt') for k in ('old', 'new')}; a = I['front', 'old'].size; b = I['turn', 'old'].size; W = max(a[0], 2*b[0])+60; H = 60+2*(a[1]+20)+2*b[1]+60; S = Image.new('RGB', (W, H), (46, 48, 54)); d = ImageDraw.Draw(S)
    d.text((24, 14), f'{NAMES.get(id, ("", ""))[1]}  ({id})', font=G, fill=(240, 225, 190)); x = (W-a[0])//2; y = 60
    for k, t in (('old', 'original'), ('new', 'remaster')): S.paste(I['front', k], (x, y), I['front', k]); d.text((24, y+4), t, font=F, fill=(170, 175, 185)); y += a[1]+20
    for v in ('turn', 'hilt'):
        for j, k in enumerate(('old', 'new')): S.paste(I[v, k], (20+j*(W//2), y), I[v, k])
        y += b[1]+10
    S.save(f'{R}/out/cmp/{id}.jpg', quality=90)
