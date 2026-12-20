"""pp.py id.. : pieces with their mesh, size and place (rulers a, b, c)."""
import sys, os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from kit import *
for i in sys.argv[1:]:
    w=Kit(i); print(i,[m['name'] for m in O.load(i)])
    for k,p in enumerate(w.ps): A=p['abc']; print('  %2d mesh %d tris %3d  a %.2f..%.2f b %.2f..%.2f c %.2f..%.2f'%(k,p['mesh'],len(p['F']),*sum(([x,y] for x,y in zip(A.min(0),A.max(0))),[])))
