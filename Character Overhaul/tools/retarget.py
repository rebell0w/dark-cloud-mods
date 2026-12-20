"""Animation retargeter: one character's motion on another's skeleton.
py retarget.py FROM.gltf[:scene] "CLIP" TO.gltf[:scene] OUT.gltf [--name NEW]      (paths inside the game's data)
Body parts are matched by Model Swap's skeleton reader, turns are carried over from the bind pose (both stand in a T), the hips'
travel is scaled by leg length. OUT is TO with the motion added as a new clip; TO itself is never written."""
import json, os, struct, sys
import numpy as np
import charlib, swap_fit


def q_of(m):
    """Quaternion x y z w of a turn."""
    k = np.array([[m[0, 0] - m[1, 1] - m[2, 2], 0, 0, 0], [m[0, 1] + m[1, 0], m[1, 1] - m[0, 0] - m[2, 2], 0, 0],
                  [m[0, 2] + m[2, 0], m[1, 2] + m[2, 1], m[2, 2] - m[0, 0] - m[1, 1], 0],
                  [m[2, 1] - m[1, 2], m[0, 2] - m[2, 0], m[1, 0] - m[0, 1], m[0, 0] + m[1, 1] + m[2, 2]]]) / 3
    q = np.linalg.eigh(k)[1][:, -1]
    return q if q[3] >= 0 else -q


def turn(m):
    u, _, v = np.linalg.svd(m[:3, :3])
    return u @ np.diag([1, 1, np.linalg.det(u @ v)]) @ v


def worlds(t, clip, time):
    from motion import Figure
    f = Figure.__new__(Figure)
    f.t, f.g, f.acc = t, t.g, t.acc
    L, out = f.locals(clip, time), {}

    def w(i):
        if i not in out:
            n = dict(t.g['nodes'][i])
            if i in L:
                n.pop('matrix', None)
                n.update({k: v.tolist() for k, v in L[i].items()})
            out[i] = (w(t.parent[i]) if i in t.parent else np.eye(4)) @ swap_fit.local(n)
        return out[i]
    return {i: w(i) for i in t.model}


def apart(s, S, ls, fs, t, T, lt, ft):
    """The worst angle between what the two bodies' arms and legs have turned through, in degrees."""
    flip, worst = np.diag([fs * ft, 1., fs * ft]), 0.
    for limb in ('l_upper_arm', 'r_upper_arm', 'l_upper_leg', 'r_upper_leg'):
        A = flip @ turn(S[ls[limb]]) @ turn(s.W[ls[limb]]).T @ flip
        B = turn(T[lt[limb]]) @ turn(t.W[lt[limb]]).T
        worst = max(worst, np.degrees(np.arccos(np.clip((np.trace(A.T @ B) - 1) / 2, -1, 1))))
    return worst


def check(src, clip, dst, out, name, data=charlib.DATA):
    """The written file read back as the game reads one, its new clip played beside the original. The bind pose is the game
    model's (it lies in a file beside that model, not beside OUT)."""
    s, t = swap_fit.Target(data, *src), swap_fit.Target(data, *dst)
    n = swap_fit.Target(os.path.dirname(os.path.abspath(out)), os.path.basename(out), dst[1])
    (ls, fs), (lt, ft) = swap_fit.label(s), swap_fit.label(t)
    new = [c for c in n.g['animations'] if c.get('name') == name][-1]
    times = np.unique(np.concatenate([s.acc(x['input']).astype(float).ravel() for x in clip['samplers']]))
    return max(apart(s, worlds(s, clip, x), ls, fs, t, worlds(n, new, x), lt, ft) for x in times)


def retarget(src, clip_name, dst, data=charlib.DATA):
    """(to, {node: {'rotation': (times, quats), 'translation': ...}}, clip, worst angle between the two bodies' limbs)"""
    s, t = swap_fit.Target(data, *src), swap_fit.Target(data, *dst)
    ls, fs = swap_fit.label(s)
    lt, ft = swap_fit.label(t)
    if ls is None or lt is None:
        raise SystemExit('no human skeleton found in ' + (src[0] if ls is None else dst[0]))
    clip = next((c for c in s.g.get('animations', []) if clip_name in c.get('name', '') and any(x['target'].get('node') in s.model for x in c['channels'])), None)
    if clip is None:
        raise SystemExit('no motion called ' + clip_name)
    times = np.unique(np.concatenate([s.acc(x['input']).astype(float).ravel() for x in clip['samplers']]))
    flip = np.diag([fs * ft, 1., fs * ft])  # one may face the other way
    leg = lambda q, l: np.linalg.norm(q.pos(l['l_upper_leg']) - q.pos(l['l_foot']))
    size = leg(t, lt) / max(leg(s, ls), 1e-6)
    drive = {}
    for k in swap_fit.KEYS:  # several parts may share a joint: the first keeps it
        drive.setdefault(lt[k], ls[k])
    order = sorted(t.model, key=lambda i: sum(1 for _ in iter_up(t, i)))
    rest = {i: swap_fit.local(t.g['nodes'][i]) for i in t.model}  # joints the clip leaves alone stand as the file has them, not as in the bind pose
    tracks = {n: {'rotation': [], 'translation': []} for n in drive}
    hips, worst = lt['hips'], 0.
    for time in times:
        S, T = worlds(s, clip, time), {}
        for i in order:
            up = T.get(t.parent.get(i), np.eye(4))
            m = up @ rest[i]
            if i in drive:
                j = drive[i]
                R = flip @ turn(S[j]) @ turn(s.W[j]).T @ flip @ turn(t.W[i])
                scale = np.linalg.norm(m[:3, :3], axis=0)
                m = m.copy()
                m[:3, :3] = R * scale
                if i == hips:
                    m[:3, 3] = t.pos(i) + flip @ (S[j][:3, 3] - s.W[j][:3, 3]) * size
                l = np.linalg.inv(up) @ m
                tracks[i]['rotation'].append(q_of(turn(l)))
                tracks[i]['translation'].append(l[:3, 3])
            T[i] = m
        worst = max(worst, apart(s, S, ls, fs, t, T, lt, ft))
    for v in tracks.values():  # the short way round from key to key
        for k in range(1, len(v['rotation'])):
            if v['rotation'][k] @ v['rotation'][k - 1] < 0:
                v['rotation'][k] = -v['rotation'][k]
    return t, {n: {p: (times, np.array(x)) for p, x in v.items() if p == 'rotation' or n == hips} for n, v in tracks.items()}, clip, worst


def iter_up(t, i):
    while i in t.parent:
        i = t.parent[i]
        yield i


def save(t, tracks, name, out, data=charlib.DATA):
    """TO's glTF with one more clip; all its numbers in one file beside OUT (the game and the tools read one), pictures stay where they are."""
    g = json.loads(json.dumps(t.g))
    here, home = os.path.dirname(os.path.abspath(out)), os.path.dirname(os.path.join(data, t.rel))
    if len(g['buffers']) != 1:
        raise SystemExit('%s keeps its numbers in %d files' % (t.rel, len(g['buffers'])))
    with open(os.path.join(home, g['buffers'][0]['uri']), 'rb') as f:
        blob = bytearray(f.read())
    blob.extend(bytes(-len(blob) % 4))
    for x in g.get('images', []):
        if x.get('uri') and not x['uri'].startswith('data:'):
            x['uri'] = os.path.relpath(os.path.join(home, x['uri']), here).replace('\\', '/')

    def put(a, kind):
        a = np.asarray(a, '<f4')
        g['bufferViews'].append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': a.nbytes})
        blob.extend(a.tobytes())
        acc = {'bufferView': len(g['bufferViews']) - 1, 'componentType': 5126, 'count': len(a), 'type': kind}
        if kind == 'SCALAR':
            acc.update(min=[float(a.min())], max=[float(a.max())])
        g['accessors'].append(acc)
        return len(g['accessors']) - 1
    clip, at = {'name': name, 'channels': [], 'samplers': []}, None
    for n, v in tracks.items():
        for path, (times, x) in v.items():
            at = put(times, 'SCALAR') if at is None else at
            clip['samplers'].append({'input': at, 'interpolation': 'LINEAR', 'output': put(x, 'VEC4' if path == 'rotation' else 'VEC3')})
            clip['channels'].append({'sampler': len(clip['samplers']) - 1, 'target': {'node': n, 'path': path}})
    g.setdefault('animations', []).append(clip)
    g['buffers'] = [{'uri': os.path.basename(out) + '.bin', 'byteLength': len(blob)}]
    with open(out + '.bin', 'wb') as f:
        f.write(blob)
    with open(out, 'w') as f:
        json.dump(g, f)


def place(text):
    rel, _, scene = text.partition('.gltf:')
    return (rel + '.gltf' if scene else text, int(scene or 0))


if __name__ == '__main__':
    a = [x for x in sys.argv[1:] if not x.startswith('--')]
    name = sys.argv[sys.argv.index('--name') + 1] if '--name' in sys.argv else None
    a = [x for x in a if x != name]
    src, dst = place(a[0]), place(a[2])
    t, tracks, clip, _ = retarget(src, a[1], dst)
    save(t, tracks, name or clip['name'], a[3])
    worst = check(src, clip, dst, a[3], name or clip['name'])
    print('%s: %d keys on %d joints; read back, limbs within %.2f degrees of the original' % (a[3], len(next(iter(tracks.values()))['rotation'][0]), len(tracks), worst))
    sys.exit(int(worst > 1))
