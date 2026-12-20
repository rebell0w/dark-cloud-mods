"""stale.py [REF] : ids whose painted maps are older than REF (default tools/mats.py) or than their own drawing."""
import os, sys, glob
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from paths import ROOT as R
t = os.path.getmtime(f'{R}/{sys.argv[1] if len(sys.argv) > 1 else "tools/mats.py"}'); m = lambda f: os.path.getmtime(f) if os.path.exists(f) else 0
print(*[i for i in sorted(os.listdir(f'{R}/work/build')) if os.path.exists(f'{R}/work/build/{i}/b.npz') and m(f'{R}/out/maps/{i}_base.png') < max(t, m(f'{R}/work/build/{i}/b.npz'))])
