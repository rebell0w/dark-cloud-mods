"""Blender: writes an edited character back to its .dcm.
blender -b EDITED.blend -P bl_export.py -- <work> <who.dcm as built> <out.dcm>
Edit the `fine_<part>` objects of <who>_fine.blend any way you like (sculpt, retopologise, add or cut faces, new uvs); a new
object called `fine_<part>.something` is added to that part and moves with it. Each point hangs from the nearest place of the
game's own smooth surface, so nothing has to be rigged. The far level of a changed part is made again (bl_lod.py)."""
import bpy, json, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bl_build, bl_char as B, bl_lod, bl_map as M, dcm
from mathutils import kdtree
from motion import rebuild


def hung(l, P, N, ids, uv, tri, runs, fine, old):
    """Level `l` with a new surface on it: the places and the rest all in the part's own space."""
    T = l['base_tri'].astype(int)
    bN, bt, bb, _ = M.frames(fine, T)
    ref = l['ref'].astype(int)
    e = fine[ref] - fine  # the frame as the engine makes it, from the neighbour the file names
    t = M.unit(e - bN * np.einsum('ij,ij->i', e, bN)[:, None])
    lone = np.linalg.norm(t, axis=1) < .5
    t[lone] = bt[lone]
    Fr = np.stack([t, np.cross(bN, t), bN], 1)

    def nearest(of, at):
        k = kdtree.KDTree(len(of))
        for i, p in enumerate(of):
            k.insert(p, i)
        k.balance()
        return np.array([k.find(p)[1] for p in at])
    base, was = nearest(fine, P), nearest(old, P)
    out = {k: l[k] for k in ('start', 'idx', 'w', 'base_tri', 'ref')}
    v = l['v'][was]
    out.update(base=base[ids], off=np.einsum('kij,kj->ki', Fr[base], P - fine[base])[ids], nrm=np.einsum('kij,kj->ki', Fr[base], N)[ids], uv=uv,
               ao=v['ao'][ids], breathe=v['breathe'][ids], sway=v['sway'][ids], tri=tri, runs=runs)
    return out


def main(work, built, dest):
    who = os.path.splitext(os.path.basename(built))[0]
    meta = json.load(open(os.path.join(work, who + '.json')))
    W = {bl_build.plain(b['name']): np.array(b['matrix']) for b in meta['bones']}
    parts = dcm.read(built)
    known = {p['name'] for p in parts}
    for o in bpy.data.objects:
        if o.type == 'MESH' and o.name.startswith('fine_') and o.name[5:].split('.')[0] not in known:
            raise SystemExit('%s: the character has no part %s (it has %s)' % (o.name, o.name[5:], ', '.join(sorted(known))))
    out, changed = [], []
    for p in parts:
        if '@' in p['name']:
            out.append({'name': p['name'], 'controls': p['controls'], 'lods': [{**{n: l[n] for n in ('start', 'idx', 'w', 'base_tri', 'ref', 'tri', 'runs')},
                                                                                **{n: l['v'][n] for n in l['v'].dtype.names}} for l in p['lods']]})
            continue
        objs = [o for o in bpy.data.objects if o.type == 'MESH' and o.name[:5] == 'fine_' and o.name[5:].split('.')[0] == p['name']]
        inv = np.linalg.inv(W[p['name']])
        local = lambda X: B.g(X) @ inv[:3, :3].T + inv[:3, 3]
        olds = [rebuild(p, k, p['controls'])[0] for k in range(len(p['lods']))]
        q = {'name': p['name'], 'controls': p['controls'], 'lods': []}
        me = bl_lod.joined(objs, p['name'])
        tris = M.triangles(me)[0] if me else np.zeros((0, 3), int)
        l = p['lods'][0]
        same = len(tris) == len(l['tri'])
        if same:
            T, uv, _ = M.triangles(me)
            same = np.abs(local(bl_build.R.coords(me))[T] - olds[0][l['tri'].astype(int)]).max() < 1e-3 and np.abs(uv - l['v']['uv'][l['tri'].astype(int)]).max() < 1e-4
        for k, l in enumerate(p['lods']):
            if same:
                q['lods'].append({**{n: l[n] for n in ('start', 'idx', 'w', 'base_tri', 'ref', 'tri', 'runs')}, **{n: l['v'][n] for n in l['v'].dtype.names}})
                continue
            m = me if k == 0 else bl_lod.reduce(me, len(p['lods'][k]['tri']) / max(len(p['lods'][0]['tri']), 1))
            T = M.triangles(m)[0]
            if not len(T):
                raise SystemExit('%s: nothing left to draw' % p['name'])
            P, N = local(bl_build.R.coords(m)), None
            N = M.unit(B.g(M.normals(bl_build.R.coords(m), T)) @ np.linalg.inv(inv[:3, :3]))
            N = -N if np.linalg.det(inv[:3, :3]) < 0 else N
            rows = np.repeat(np.arange(len(l['start']) - 1), np.diff(l['start'].astype(int)))
            fine = np.zeros((len(l['start']) - 1, 3))
            np.add.at(fine, rows, l['w'][:, None] * p['controls'][l['idx']])
            q['lods'].append(hung(l, P, N, *bl_build.corner_mesh(m), fine, olds[k]))
        if not same:
            changed.append(p['name'])
        out.append(q)
    dcm.write(dest, who, out)
    print('# %s written: %s' % (dest, 'changed ' + ', '.join(changed) if changed else 'as built'))


if __name__ == '__main__':
    main(*B.args()[:3])
