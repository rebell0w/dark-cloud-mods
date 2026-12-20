"""Character validator: py validate.py <work> <characters folder> [who...]   exit 1 when something would show in the game.
Reads each .dcm the way the engine does and runs it through the game's own motions."""
import os, struct, sys
import numpy as np
import charlib, dcm, faces
from motion import Figure, rebuild


def check(work, folder, who, poses=60):
    bad, note = [], []
    f = Figure(work, who, os.path.join(folder, who + '.dcm'))
    known = {}
    for q in f.meta['parts']:
        known.setdefault(q['node'].split('__')[0], set()).add(q['material'])
    for n in set(known) - {p['name'] for p in f.parts}:
        bad.append('part %s of the game model is missing: it would stay the old mesh' % n)
    mats, tris = set(), [0, 0]
    for p in f.parts + f.copies:
        if p.get('gap', 0) > 1e-3:
            bad.append('%s: its points are %.4f off the game model, so the game would not know it' % (p['name'], p['gap']))
        for k, l in enumerate(p['lods']):
            tag, v = '%s level %d' % (p['name'], k), l['v']
            n = len(l['start']) - 1
            tris[k] += len(l['tri']) * ('@' not in p['name'])
            s = np.add.reduceat(l['w'], l['start'][:-1].astype(int))
            if np.abs(s - 1).max() > 1e-3:
                bad.append('%s: weights add to %.4f' % (tag, s[np.abs(s - 1).argmax()]))
            if l['idx'].max() >= len(p['controls']) or v['base'].max() >= n or l['tri'].max() >= len(v) or l['ref'].max() >= n or l['base_tri'].max() >= n:
                bad.append(tag + ': points at something that is not there')
                continue
            if not all(np.isfinite(v[x]).all() for x in v.dtype.names):
                bad.append(tag + ': a number that is none')
            if v['uv'].min() < -8 or v['uv'].max() > 8:
                bad.append('%s: uvs run from %.1f to %.1f' % (tag, v['uv'].min(), v['uv'].max()))
            if v['ao'].min() < 0 or v['ao'].max() > 1.001:
                bad.append(tag + ': occlusion out of 0..1')
            for m, first, count in l['runs']:
                mats.add(m)
                if '@' not in p['name'] and m not in known.get(p['name'], ()):
                    bad.append('%s: %s is no picture of this part' % (tag, m))
            if sum(c for _, _, c in l['runs']) != l['tri'].size:
                bad.append(tag + ': triangles without a picture')
            P, _ = rebuild(p, k, p['controls'])
            a, b, c = (P[l['tri'][:, i].astype(int)] for i in range(3))
            thin = int((np.linalg.norm(np.cross(b - a, c - a), axis=1) < 1e-9).sum())
            if thin > len(l['tri']) * .02:
                note.append('%s: %d of %d triangles have no area' % (tag, thin, len(l['tri'])))
    for m in sorted(mats):
        for kind in 'mcfs' if m in faces.LOOK else 'm':
            path = os.path.join(folder, '%s_%s.bct' % (m, kind))
            if not os.path.exists(path):
                bad.append('no ' + os.path.basename(path))
                continue
            with open(path, 'rb') as h:
                d = h.read(20)
            w, h_, mips, fmt = struct.unpack('<4I', d[4:20])
            size = sum(max((w >> i) + 3 >> 2, 1) * max((h_ >> i) + 3 >> 2, 1) * 16 for i in range(mips))
            if d[:4] != b'BCT1' or os.path.getsize(path) != 20 + size:
                bad.append(os.path.basename(path) + ' is damaged')
    # the game's motions: the fine surface may not leave the game's own by more than it does at rest
    clips = [c for c in f.clips()]
    pick = [clips[i] for i in np.unique(np.linspace(0, len(clips) - 1, min(poses, len(clips))).astype(int))]
    worst = (0, '')
    for c in pick:
        W = f.pose(c, f.length(c) * .5)
        for p in f.parts:
            C = f.controls(p, W)
            if not np.isfinite(C).all():
                continue
            P, _ = rebuild(p, 1, C @ np.linalg.inv(W[f.node[p['name']]])[:3, :3].T)  # rigid: turning is all that matters
            Q, _ = rebuild(p, 1, p['controls'])
            T = p['lods'][1]['tri'].astype(int)
            e0, e1 = (np.linalg.norm(X[T[:, 0]] - X[T[:, 1]], axis=1) for X in (Q, P))
            # against how far the game's own points of that corner spread
            s0 = np.linalg.norm(p['controls'][:, None] - p['controls'][None], axis=2).max()
            grow = ((e1 - e0) / s0).max()
            if grow > worst[0]:
                worst = (grow, '%s in %s' % (p['name'], c.get('name')))
    if worst[0] > .5:
        bad.append('an edge grows by %.0f%% of its part: %s' % (worst[0] * 100, worst[1]))
    print('%-7s %2d parts, %d and %d triangles, %d pictures, %d of %d motions tried, most an edge grew %.0f%% of its part (%s)' % (
        who, len(f.parts), tris[0], tris[1], len(mats), len(pick), len(clips), worst[0] * 100, worst[1]))
    for b in bad:
        print('   BAD  ' + b)
    for n in note:
        print('   note ' + n)
    return not bad


if __name__ == '__main__':
    ok = [check(sys.argv[1], sys.argv[2], w) for w in sys.argv[3:] or charlib.CAST]
    sys.exit(0 if all(ok) else 1)
