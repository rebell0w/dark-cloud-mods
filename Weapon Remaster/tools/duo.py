"""duo.py OUT.jpg ids.. : original | remaster side by side in equal squares, four weapons to a row (for rings and guns)."""
import sys, os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from PIL import Image, ImageDraw, ImageOps
from names import NAMES
from paths import ROOT as R
S = 480; ids = sys.argv[2:]; n = 2; O = Image.new('RGB', (n*2*S, -(-len(ids)//n)*(S+18)), (46, 48, 54)); d = ImageDraw.Draw(O)
for i, x in enumerate(ids):
    for k, q in enumerate(('old', 'new')): a = ImageOps.contain(Image.open(f'{R}/work/build/{x}/front_{q}.png').convert('RGBA'), (S, S), Image.LANCZOS); O.paste(a, ((i % n*2+k)*S+(S-a.width)//2, i//n*(S+18)+18+(S-a.height)//2), a)
    d.text((i % n*2*S+4, i//n*(S+18)+3), f'{x} {NAMES[x][1]}', fill='yellow')
O.save(sys.argv[1], quality=92); print(O.size)
