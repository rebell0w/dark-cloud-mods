"""Shared by the character tools: the game's character models read into plain arrays, in their bind pose."""
import json, os, sys
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
PC = os.environ.get('DC_ROOT') or os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))  # the folder that holds mods and ModManager
sys.path.insert(0, os.path.join(PC, 'mods', 'Model Swap', 'tools'))
import swap_fit  # noqa: E402  (Model Swap's reader of the game's glTF: bind poses, cloth, joints)

DATA = os.path.join(PC, 'Chronicle', 'port', 'run', 'data')
# who, the model the others are made from (file, scene)
CAST = {
    'toan': ('Toan', 'dun/mainchara/c01d.gltf', 0), 'xiao': ('Xiao', 'dun/mainchara/c04b.gltf', 0),
    'goro': ('Goro', 'dun/mainchara/c06b.gltf', 0), 'ruby': ('Ruby', 'dun/mainchara/c05a.gltf', 0),
    'ungaga': ('Ungaga', 'dun/mainchara/c10b.gltf', 0), 'osmond': ('Osmond', 'dun/mainchara/c18a.gltf', 0),
}


def read(rel, scene, data=DATA):
    """(Target, parts): every mesh of the model in its bind pose, one part per node and material:
    {node, material, picture, P, N, UV, T, weights {frame name: per point}, cloth, skinned}."""
    t = swap_fit.Target(data, rel, scene)
    g, parts = t.g, []
    for i in t.meshes:
        n, W, by = g['nodes'][i], t.W[i], {}
        for p in g['meshes'][n['mesh']]['primitives']:
            at = p['attributes']
            if 'POSITION' not in at:
                continue
            tri = swap_fit.triangles_of(p, t.acc)
            P = t.acc(at['POSITION']).astype(float)
            m = g['materials'][p['material']] if 'material' in p else {}
            part = by.setdefault(swap_fit.game_name(m.get('name')), {'P': [], 'N': [], 'UV': [], 'T': [], 'J': [], 'W': [],
                                 'picture': t.picture(m) if m else None, 'n': 0})
            part['T'].append(tri + part['n'])
            part['n'] += len(P)
            part['P'].append(P @ W[:3, :3].T + W[:3, 3])
            N = t.acc(at['NORMAL']).astype(float) if 'NORMAL' in at else np.zeros_like(P)
            part['N'].append(swap_fit.unit_rows(N @ np.linalg.inv(W[:3, :3])))
            part['UV'].append(t.acc(at['TEXCOORD_0']).astype(float) if 'TEXCOORD_0' in at else np.zeros((len(P), 2)))
            if 'skin' in n and 'JOINTS_0' in at:
                sk = g['skins'][n['skin']]['joints']
                J, Wt = t.acc(at['JOINTS_0']).astype(int), t.acc(at['WEIGHTS_0']).astype(float)
                R = np.zeros((len(P), len(sk)))
                for k in range(4):
                    R[np.arange(len(P)), np.minimum(J[:, k], len(sk) - 1)] += Wt[:, k]
                names = [t.names[j] for j in sk]
            else:
                R, names = np.ones((len(P), 1)), [t.names[i]]
            part['W'].append((names, R))
        for mat, p in by.items():
            names = sorted({x for ns, _ in p['W'] for x in ns})
            R = np.zeros((p['n'], len(names)))
            at = 0
            for ns, r in p['W']:
                for k, x in enumerate(ns):
                    R[at:at + len(r), names.index(x)] += r[:, k]
                at += len(r)
            parts.append({'node': t.names[i], 'material': mat, 'picture': p['picture'], 'P': np.concatenate(p['P']),
                          'N': np.concatenate(p['N']), 'UV': np.concatenate(p['UV']), 'T': np.concatenate(p['T']),
                          'weights': {x: R[:, k] for k, x in enumerate(names) if R[:, k].max() > 0},
                          'cloth': t.names[i] in t.cloth, 'skinned': 'skin' in n})
    return t, parts


def save_npz(who, out, data=DATA):
    """What bl_import.py reads: `out`.npz + .json."""
    _, rel, scene = CAST[who]
    t, parts = read(rel, scene, data)
    arr, meta = {}, {'who': who, 'rel': rel, 'scene': scene, 'data': data, 'parts': [], 'bones': []}
    for k, p in enumerate(parts):
        for key in ('P', 'N', 'UV', 'T'):
            arr['%d_%s' % (k, key)] = p[key]
        arr['%d_W' % k] = np.array(list(p['weights'].values())).T
        meta['parts'].append({'node': p['node'], 'material': p['material'], 'picture': p['picture'], 'cloth': p['cloth'],
                              'skinned': p['skinned'], 'groups': list(p['weights'])})
    for i in t.model:
        up = t.parent.get(i)
        meta['bones'].append({'name': t.names[i], 'parent': t.names.get(up), 'matrix': t.W[i].tolist(),
                              'joint': i in t.joints, 'mesh': i in t.meshes})
    np.savez_compressed(out + '.npz', **arr)
    json.dump(meta, open(out + '.json', 'w'))
    return t, parts


if __name__ == '__main__':
    for w in sys.argv[2:] or CAST:
        t, parts = save_npz(w, os.path.join(sys.argv[1], w))
        print(w, 'ground %.2f top %.2f' % (t.lo[1], t.hi[1]), 'cloth', sorted(t.cloth), 'joints', len(t.joints))
        for p in parts:
            lo, hi = p['P'].min(0), p['P'].max(0)
            print('   %-12s %-8s v%-5d t%-5d %s x %.1f..%.1f y %.1f..%.1f z %.1f..%.1f %s' % (p['node'], p['material'], len(p['P']), len(p['T']),
                  'skin' if p['skinned'] else '    ', lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], list(p['weights'])[:3]))
