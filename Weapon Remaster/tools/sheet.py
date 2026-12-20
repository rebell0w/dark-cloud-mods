"""sheet.py OUT.jpg COLS img.. : a labelled contact sheet."""
import sys, os
sys.path.insert(0, os.path.dirname(__file__))
from names import NAMES
from PIL import Image, ImageDraw, ImageFont
out, cols, fs = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
ims = [Image.open(f).convert('RGB') for f in fs]; w, h = ims[0].size; rows = -(-len(ims)//cols)
S = Image.new('RGB', (w*cols, h*rows)); d = ImageDraw.Draw(S); F = ImageFont.truetype('arial.ttf', 22)
for i, im in enumerate(ims):
    x, y = i % cols*w, i//cols*h; S.paste(im, (x, y)); n = os.path.basename(fs[i])[:6]; d.text((x+6, y+4), f'{n} {NAMES.get(n, ("", ""))[1]}', fill='white', font=F)
S.save(out, quality=88)
