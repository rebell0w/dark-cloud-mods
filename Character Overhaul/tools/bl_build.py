"""Blender: builds a character's fine meshes from the game's own and writes them as `<who>.dcm` for the game.
blender -b -P bl_build.py -- <work folder with who.npz/.json> <out folder> who...
The cage is the game's mesh, so shapes stay the characters' own; RECIPE holds what differs between them."""
import bmesh, math, os, sys
import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bl_char as B, bl_refine as R, bl_map as M, bl_shape as S, dcm

# hem: how thick an open edge is (game units), by node ('' the rest). crease: nodes whose edges over that angle stay hard.
# thin: where the rim is a hair's breadth (hem()). shape: the part's own moves (bl_shape.py; a crease by name is there too).
# chest: where breathing lifts (bind pose, x y z, radius, how far). sway: nodes that trail behind, from height y0 (still) to y1.
# level: subdivision of the near mesh by node.
RECIPE = {
    'toan': {'hem': {'': .05, 'renzu': 0, 'l_g': 0, 'l_hand': 0, 'boushi': .09, 'kao': .015, 'kami1': .015, 'kami2': .015, 'l_f': .09, 'r_f': .09, 'beruto': .06, 'cloth2': .07, 'cloth3': .07, 'cloth1': .05},
             'crease': {'renzu': 0, 'l_g': 0, 'l_hand': 0, 'r_hand': 0, 'kaban': 70, 'kao': 'face', 'kami1': 'lock', 'kami2': 'lock', 'boushi': 'cap'}, 'shape': {'kami2': S.shorter},
             'chest': ((0, 11.6, .5), 1.7, .045), 'sway': {'kami1': (14.2, 12.6, .5), 'kami2': (14.2, 12.6, .5)}},
    'xiao': {'hem': {'': .05, 'kao': .06, 'r_mimi': .015, 'l_mimi': .015}, 'thin': {'skin': (None, 11.5, 99)},
             'crease': {'suzu': 60, 'kao': 'nose', 'skin': 'hair:c04b03+c04b02:11.5', 'r_mimi': 'lock', 'l_mimi': 'lock'}, 'chest': ((0, 9.6, .4), 1.4, .04), 'sway': {}},
    'goro': {'hem': {'': .08, 'faces2': .10, 'mant': .10}, 'thin': {'faces2': (['c06a02'], 0, 99), 'skin': (None, -9, 3.6)},
             'crease': {'faces2': 'hair:c06a02:0', 'mant': 'cap', 'skin': 'teeth'}, 'shape': {'faces2': S.features}, 'chest': ((0, 7.4, 1.2), 2.6, .07), 'sway': {}},
    'ruby': {'hem': {'': .05, 'cube30': .015, 'cube37': .015, 'cube31_2': .07, 'cube31_3': .07}, 'thin': {'skin': (['c05a02'], 15.2, 99)},
             'crease': {'skin': 'hair:c05a02:15.2', 'cube30': 'lock', 'cube37': 'lock'}, 'chest': ((0, 12.4, .6), 1.4, .04), 'sway': {}},
    'ungaga': {'hem': {'': .06, 'cap': .08, 'cloth1': .07, 'cloth2': .07}, 'thin': {'cap': (None, 19.9, 99)},
               'crease': {'face': 'nose', 'cap': 'cap feathers', 'kubikaazri': 'teeth'}, 'chest': ((0, 15.4, .6), 1.9, .055), 'sway': {}},
    'osmond': {'hem': {'': .06}, 'thin': {'skin': (['c18a02'], 5.8, 7.1, 2.3)}, 'shape': {'skin': S.buckles},
               'crease': {'skin': 'gear:c18a02', 'backpack': 50, 'futa_3': 50, 'lebar2': 50, 'bone4': 50, 'bone5': 50, 'bone6': 50, 'tukene1': 50, 'bag': 60,
                          **{'obj%d' % k: 50 for k in range(35, 44)}}, 'chest': ((0, 5.6, 1.2), 1.9, .06), 'sway': {}},
}


def plain(name):
    return name.split('__')[0]


def crease_edges(o, angle):
    """Hard edges of a hard thing stay hard (crease on every fold over `angle`; 0: the part keeps the game's shape exactly, as Toan's stone)."""
    bm = bmesh.new()
    bm.from_mesh(o.data)
    lay = bm.edges.layers.float.get('crease_edge') or bm.edges.layers.float.new('crease_edge')
    for e in bm.edges:
        if len(e.link_faces) == 2 and e.calc_face_angle(0) > math.radians(angle):
            e[lay] = .75 if angle else 1.
    bm.to_mesh(o.data)
    bm.free()


def hem(me, t, thin=None):
    """Open edges get a rolled rim: out round the thickness and back under, so cloth, hair and leather are never paper.
    `thin`: (materials or None, from height, to height, how far out at most) of hair and ragged ends, whose points a thick rim would fold over."""
    if t <= 0:
        return
    bm = bmesh.new()
    bm.from_mesh(me)
    bm.normal_update()
    uvl = bm.loops.layers.uv.active
    edges = [e for e in bm.edges if len(e.link_faces) == 1]
    N0 = {v.index: v.normal.copy() for e in edges for v in e.verts}
    back = {}  # at each border point, the way into the cloth
    for e in edges:
        f = e.link_faces[0]
        c = f.calc_center_median()
        a, b = e.verts
        d = (b.co - a.co).normalized()
        w = c - a.co
        w = w - d * w.dot(d)
        for v in e.verts:
            back[v.index] = back.get(v.index, Vector()) + w.normalized()
    fine = {v.index for e in edges for v in e.verts if thin and thin[1] < v.co.z < thin[2] and abs(v.co.x) < (*thin, 99)[3] and
            (not thin[0] or me.materials[e.link_faces[0].material_index].name.split('.')[0] in thin[0])}
    ring = [{}, {}, {}]
    for i, b_ in back.items():
        v = bm.verts[i] if bm.verts.ensure_lookup_table() is None else None
        n, k = N0[i], (b_ - N0[i] * b_.dot(N0[i]))
        k = k.normalized() if k.length > 1e-6 else Vector()
        s = min(t, .010) if i in fine else t
        for r, (down, inw) in enumerate(((.25, -.30), (.85, -.12), (1.0, 1.6))):
            ring[r][i] = v.co - n * (s * down) + k * (s * inw)
    new = [{i: bm.verts.new(p) for i, p in r.items()} for r in ring]
    for e in edges:
        f, l = e.link_faces[0], None
        for x in f.loops:
            if x.edge == e:
                l = x
        a, b_ = l.vert, l.link_loop_next.vert
        ua, ub = l[uvl].uv.copy(), l.link_loop_next[uvl].uv.copy()
        # the rim shows the picture just inside the edge
        c = sum((x[uvl].uv for x in f.loops), Vector((0, 0))) / len(f.loops)
        prev = (a, b_)
        for r in range(3):
            q = (new[r][a.index], new[r][b_.index])
            try:
                nf = bm.faces.new((prev[1], prev[0], q[0], q[1]))
            except ValueError:
                prev = q
                continue
            nf.smooth, nf.material_index = True, f.material_index
            s0, s1 = r * .12, (r + 1) * .12
            for lo, (u, s) in zip(nf.loops, ((ub, s0), (ua, s0), (ua, s1), (ub, s1))):
                lo[uvl].uv = u.lerp(c, s)
            prev = q
    bm.to_mesh(me)
    bm.free()


def occlusion(P, N, tree, rays=40, far=2.6):
    """How open each point is to the sky around it, 0..1 (cosine-spread rays against the whole figure)."""
    g, r = (1 + 5 ** .5) / 2, (np.arange(rays) + .5) / rays
    th, ph = np.arcsin(np.sqrt(r)), 2 * np.pi * np.arange(rays) / g
    D = np.stack([np.sin(th) * np.cos(ph), np.sin(th) * np.sin(ph), np.cos(th)], 1)
    out = np.ones(len(P))
    for i, (p, n) in enumerate(zip(P, N)):
        z = Vector(n)
        if z.length < .5:
            continue
        x = z.orthogonal().normalized()
        y = z.cross(x)
        o, hit = Vector(p) + z * .03, 0.
        for d in D:
            h = tree.ray_cast(o, x * d[0] + y * d[1] + z * d[2], far)
            if h[0] is not None:
                hit += 1 - (h[3] / far) ** 1.5
        out[i] = 1 - hit / rays
    return out


def soften(P, T, N, where, rounds=26, keep=.22):
    """A face lit as a face is drawn: its normals smoothed over, so light falls round it and not into every dent."""
    n = N.copy()
    E = np.concatenate([T[:, [0, 1]], T[:, [1, 2]], T[:, [2, 0]]])
    for _ in range(rounds):
        s = n.copy()
        for k in (0, 1):
            np.add.at(s, E[:, k], n[E[:, 1 - k]] * .35)
        n = np.where(where[:, None], M.unit(s), N)
    return np.where(where[:, None], M.unit(n * (1 - keep) + N * keep), N)


def corner_mesh(me):
    """Points split by uv and material: (point ids, uv, triangles sorted by material, runs [(material, first, count)])."""
    T, UV, mat = M.triangles(me)
    key = np.c_[np.repeat(mat, 3), T.reshape(-1), np.round(UV.reshape(-1, 2) * 16384).astype(int)]  # so a point belongs to one run
    _, first, inv = np.unique(key, axis=0, return_index=True, return_inverse=True)
    inv = inv.reshape(-1, 3)
    tri, runs = [], []
    for m in np.unique(mat):
        runs.append((me.materials[m].name.split('.')[0].removeprefix('fine_'), sum(len(x) for x in tri) * 3, int((mat == m).sum()) * 3))
        tri.append(inv[mat == m])
    return key[first, 1], UV.reshape(-1, 2)[first], np.concatenate(tri), runs


def figure(work, who, base):
    """The parts of one model file (`base`: the character or a copy of them), built but not written."""
    rec = RECIPE[who]
    B.empty()
    parts, _, meta = B.load(os.path.join(work, base), bones=False)
    W = {b['name']: np.array(b['matrix']) for b in meta['bones']}
    nodes = {}
    for k, o in parts.items():
        nodes.setdefault(k.split(':')[0], []).append(o)
    made, report = [], []
    for node, objs in nodes.items():
        nm = plain(node)
        o = R.weld(R.join(objs, node))
        if nm in rec['crease']:
            (S.crease if isinstance(rec['crease'][nm], str) else crease_edges)(o, rec['crease'][nm])
        P0 = R.coords(o.data)
        A = M.through(o, P0)
        if nm in rec.get('shape', {}):
            A = A @ rec['shape'][nm](o, P0)
        part = {'name': nm, 'node': node, 'cage': P0, 'lods': []}
        skinned = [k for k, m in enumerate(o.data.materials) if m.name.split('.')[0][-2:] == '01' and who != 'osmond']
        for level in (2, 1):
            F, me = M.linear(o, level)
            W_ = F @ A
            fineP = W_ @ P0
            R.set_coords(me, fineP)
            fineT, _, _ = M.triangles(me)
            n_fine = len(me.vertices)
            csr = M.prune(W_)
            if level == 2:
                got = np.array([csr[2][csr[0][i]:csr[0][i + 1]] @ P0[csr[1][csr[0][i]:csr[0][i + 1]]] for i in range(n_fine)])
                report.append(np.abs(got - fineP).max())
            hem(me, rec['hem'].get(nm, rec['hem'].get('', .05)), rec.get('thin', {}).get(nm))
            P = R.coords(me)
            ids, uv, tri, runs = corner_mesh(me)
            T_, _, mat_ = M.triangles(me)
            N = M.normals(P, T_)
            if skinned:
                on_face = np.zeros(len(P), bool)
                on_face[T_[np.isin(mat_, skinned)].ravel()] = True
                N = soften(P, T_, N, on_face)
            part['lods'].append({'csr': csr, 'fineP': fineP, 'fineT': fineT, 'n': n_fine, 'P': P, 'N': N, 'ids': ids, 'uv': uv, 'tri': tri,
                                 'runs': runs, 'me': me})
        o.hide_render = True
        made.append(part)
    # occlusion of the standing figure, worked out on the near meshes and carried to the far ones
    V, T, at = [], [], 0
    for p in made:
        l = p['lods'][0]
        V.append(l['P']), T.append(M.triangles(l['me'])[0] + at)
        at += len(l['P'])
    tree = BVHTree.FromPolygons(np.concatenate(V).tolist(), np.concatenate(T).tolist())
    cloth = {plain(q['node']) for q in meta['parts'] if q['cloth']}
    c, rad, lift = rec['chest']
    c = B.b(np.array(c, float))
    for p in made:
        inv = np.linalg.inv(W[p['node']])
        local = lambda X: (lambda Y: Y @ inv[:3, :3].T + inv[:3, 3])(B.g(X))
        scale = np.cbrt(abs(np.linalg.det(inv[:3, :3])))
        p['controls'] = local(p['cage'])
        for k, l in enumerate(p['lods']):
            if k == 0:
                l['ao'] = occlusion(l['P'], l['N'], tree)
                if p['name'] in cloth:  # hung by the game, at rest partly inside the body: the side that is open counts
                    l['ao'] = np.maximum(.75, np.maximum(l['ao'], occlusion(l['P'], -l['N'], tree)))
                near = M.kdtree.KDTree(len(l['P']))
                for i, q in enumerate(l['P']):
                    near.insert(q, i)
                near.balance()
                ao0 = l['ao']
            else:
                l['ao'] = np.array([ao0[near.find(q)[1]] for q in l['P']])
            # everything in the node's own space from here, where the game's points are
            fine, P = local(l['fineP']), local(l['P'])
            N = M.unit(B.g(l['N']) @ np.linalg.inv(inv[:3, :3]))
            if np.linalg.det(inv[:3, :3]) < 0:
                N = -N
            n = l['n']
            bN, bt, bb, ref = M.frames(fine, l['fineT'])
            base = np.arange(len(P))
            if len(P) > n:
                base[n:] = M.hang(P[n:], N[n:], fine, l['fineT'])[0]
            Fr = np.stack([bt[base], bb[base], bN[base]], 1)
            off = np.einsum('kij,kj->ki', Fr, P - fine[base])
            off[:n] = 0
            nl = np.einsum('kij,kj->ki', Fr, N)
            d = np.linalg.norm(l['P'] - c, axis=1) / rad
            front = np.clip(-l['N'][:, 1] * .8 + .35, 0, 1)  # the chest and belly more than the back
            breathe = np.exp(-d * d * 1.6) * front if p['name'] in ('skin', 'beruto') or 'cube' in p['name'] or 'body' in p['name'] else np.zeros(len(P))
            sway = np.zeros(len(P))
            if p['name'] in rec['sway']:
                y0, y1, s = rec['sway'][p['name']]
                sway = np.clip((l['P'][:, 2] - y0) / (y1 - y0), 0, 1) ** 1.5 * s
            i = l['ids']
            l['out'] = {'start': l['csr'][0], 'idx': l['csr'][1], 'w': l['csr'][2], 'base_tri': l['fineT'], 'ref': ref, 'base': base[i], 'off': off[i],
                        'nrm': nl[i], 'uv': l['uv'], 'ao': l['ao'][i], 'breathe': breathe[i] * lift * scale, 'sway': sway[i] * scale, 'tri': l['tri'], 'runs': l['runs']}
    only = meta.get('only')
    return [p for p in made if only is None or p['name'] in only], meta, report


def build(work, who, out):
    """<who>.dcm: the character, and the parts their copies in scenes and menus have cut their own way (variants.py)."""
    made, _, worst = figure(work, who, who)
    ready = lambda ps, tag: [{'name': p['name'] + tag, 'controls': p['controls'], 'lods': [l['out'] for l in p['lods']]} for p in ps]
    parts, tris = ready(made, ''), [sum(len(p['lods'][k]['tri']) for p in made) for k in (0, 1)]
    k = 1
    while os.path.exists(os.path.join(work, '%s_v%d.json' % (who, k))):
        more, _, w = figure(work, who, '%s_v%d' % (who, k))
        parts, worst, k = parts + ready(more, '@%d' % k), worst + w, k + 1
    dcm.write(os.path.join(out, who + '.dcm'), who, parts)
    print('# %s: %d parts (and %d of copies), triangles near %d, far %d, worst weight loss %.4f' % (who, len(made), len(parts) - len(made), *tris, max(worst)))


if __name__ == '__main__':
    a = B.args()
    for who in a[2:] or RECIPE:
        build(a[0], who, a[1])
