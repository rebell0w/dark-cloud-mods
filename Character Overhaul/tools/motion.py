"""The game's own motions on the character files: where every bone, point and fine point stands at a moment of a clip."""
import json, os
import numpy as np
import charlib, dcm, swap_fit


class Figure:
    """A character (work/<who>.npz/.json and <who>.dcm) with its game model's clips."""

    def __init__(self, work, who, dcm_path=None, data=charlib.DATA):
        self.meta = json.load(open(os.path.join(work, who + '.json')))
        self.t = swap_fit.Target(data, self.meta['rel'], self.meta['scene'])
        self.g, self.acc = self.t.g, self.t.acc
        self.id = {self.t.names[i]: i for i in self.t.model}
        self.bind = {b['name']: np.array(b['matrix']) for b in self.meta['bones']}
        self.parts = dcm.read(dcm_path or os.path.join(work, 'dcm', who + '.dcm'))
        self.copies = [p for p in self.parts if '@' in p['name']]  # parts of other files (variants.py): no motions here
        self.parts = [p for p in self.parts if '@' not in p['name']]
        z = np.load(os.path.join(work, who + '.npz'))
        plain = lambda n: n.split('__')[0][:31]
        self.node, self.weights = {}, {}
        for p in self.parts:  # each control takes the weights of the game's point it is
            mine = [k for k, q in enumerate(self.meta['parts']) if plain(q['node']) == p['name']]
            if not mine:
                raise ValueError('%s: the game model has no part %s' % (who, p['name']))
            node = self.meta['parts'][mine[0]]['node']
            names = sorted({x for k in mine for x in self.meta['parts'][k]['groups']})
            P = np.concatenate([z['%d_P' % k] for k in mine])
            R = np.zeros((len(P), len(names)))
            at = 0
            for k in mine:
                w = z['%d_W' % k]
                for c, x in enumerate(self.meta['parts'][k]['groups']):
                    R[at:at + len(w), names.index(x)] += w[:, c]
                at += len(w)
            W = self.bind[node]
            C = p['controls'] @ W[:3, :3].T + W[:3, 3]
            d = np.linalg.norm(C[:, None] - P[None], axis=2)
            i = d.argmin(1)
            p['world'], p['gap'] = C, float(d.min(1).max())
            self.node[p['name']], self.weights[p['name']] = node, (names, R[i])

    def clips(self):
        return [a for a in self.g.get('animations', []) if any(c['target'].get('node') in self.t.model for c in a['channels'])]

    def length(self, clip):
        return max(float(self.acc(s['input']).max()) for s in clip['samplers'])

    def locals(self, clip, time):
        """Each moved node's (translation, rotation, scale) at `time`."""
        out = {}
        for c in clip['channels']:
            n, path = c['target'].get('node'), c['target']['path']
            if n not in self.t.model:
                continue
            s = clip['samplers'][c['sampler']]
            T, V = self.acc(s['input']).astype(float).ravel(), self.acc(s['output']).astype(float)
            k = int(np.clip(np.searchsorted(T, time) - 1, 0, max(len(T) - 2, 0)))
            f = 0. if len(T) < 2 or s.get('interpolation') == 'STEP' else float(np.clip((time - T[k]) / max(T[k + 1] - T[k], 1e-9), 0, 1))
            a, b = V[k], V[min(k + 1, len(V) - 1)]
            if path == 'rotation':
                b = b if a @ b >= 0 else -b
                v = a * (1 - f) + b * f
                v = v / max(np.linalg.norm(v), 1e-9)
            else:
                v = a * (1 - f) + b * f
            out.setdefault(n, {})[path] = v
        return out

    def pose(self, clip=None, time=0.):
        """{bone name: matrix}; the bind pose without a clip."""
        if clip is None:
            return dict(self.bind)
        L, out = self.locals(clip, time), {}

        def w(i):
            if i not in out:
                n = dict(self.g['nodes'][i])
                if i in L:
                    n.pop('matrix', None)
                    n.update({k: v.tolist() for k, v in L[i].items()})
                m = swap_fit.local(n)
                out[i] = (w(self.t.parent[i]) if i in self.t.parent else np.eye(4)) @ m
            return out[i]
        return {self.t.names[i]: w(i) for i in self.t.model}

    def controls(self, part, W):
        names, R = self.weights[part['name']]
        out = np.zeros_like(part['world'])
        for k, n in enumerate(names):
            m = W[n] @ np.linalg.inv(self.bind[n]) if n in self.bind else np.eye(4)
            out += R[:, k:k + 1] * (part['world'] @ m[:3, :3].T + m[:3, 3])
        return out


def rebuild(part, level, C):
    """What the engine does each frame: (positions, normals) of the level's vertices from the controls' places `C`."""
    import bl_frames as F
    l = part['lods'][level]
    rows = np.repeat(np.arange(len(l['start']) - 1), np.diff(l['start'].astype(int)))
    base = np.zeros((len(l['start']) - 1, 3))
    np.add.at(base, rows, l['w'][:, None] * C[l['idx']])
    N = F.normals(base, l['base_tri'].astype(int))
    e = base[l['ref'].astype(int)] - base
    t = F.unit(e - N * np.einsum('ij,ij->i', e, N)[:, None])
    lone = np.linalg.norm(t, axis=1) < .5
    t[lone] = F.unit(np.cross(N[lone], [0.31, .95, .05]))
    b, i = np.cross(N, t), l['v']['base'].astype(int)
    size = 1.0
    lift = lambda v: t[i] * v[:, :1] + b[i] * v[:, 1:2] + N[i] * v[:, 2:]
    return base[i] + size * lift(l['v']['off']), F.unit(lift(l['v']['nrm']))
