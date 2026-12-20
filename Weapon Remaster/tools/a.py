"""py a.py id.. : runs the specs (stage A)."""
import sys, os, time, importlib, traceback
sys.path[:0] = [os.path.dirname(os.path.abspath(__file__)), os.path.dirname(os.path.abspath(__file__))+'/specs']
from kit import Kit
F = {'c01': 'toan', 'c04': 'xiao', 'c06': 'goro', 'c05': 'ruby', 'c10': 'ungaga', 'c18': 'osmond'}
for id in sys.argv[1:]:
    t = time.time(); fn, k = importlib.import_module(F[id[:3]]).W[id]
    try: w = Kit(id, **k); fn(w); w.save(); print(f'DRAWN {id} {len(w.pieces)} pieces {time.time()-t:.1f}s', flush=True)
    except Exception: print('FAILED', id); traceback.print_exc()
