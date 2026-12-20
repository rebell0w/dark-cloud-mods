"""detail.py OUT.jpg ids.. : the original's and the remaster's front view large, one under the other, two weapons side by side, to look for painted details that were lost."""
import sys, os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from PIL import Image, ImageDraw
from names import NAMES
from paths import ROOT as R
W = 1000; ids = sys.argv[2:]; cells = []
for x in ids:
    A = [Image.open(f'{R}/work/build/{x}/front_{k}.png') for k in ('old', 'new')]; H = [round(a.height*W/a.width) for a in A]; c = Image.new('RGB', (W, sum(H)+26), (46, 48, 54)); y = 22
    for a, h in zip(A, H): a = a.resize((W, h), Image.LANCZOS); c.paste(a, (0, y), a); y += h
    ImageDraw.Draw(c).text((4, 4), f'{x} {NAMES[x][1]}', fill='yellow'); cells.append(c)
cols = [[], []]; hs = [0, 0]
for c in cells: k = 0 if hs[0] <= hs[1] else 1; cols[k].append((hs[k], c)); hs[k] += c.height
S = Image.new('RGB', (2*W, max(hs)))
for k in (0, 1):
    for y, c in cols[k]: S.paste(c, (k*W, y))
S.save(sys.argv[1], quality=92); print(S.size)
