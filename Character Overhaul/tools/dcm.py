"""The .dcm character file: what the game reads to draw a character's fine mesh from its own points.
little endian: 'DCM1' u32 parts; a part: name[32], u32 controls, u32 lods, controls f32x3; a level:
u32 points, weights, base triangles, vertices, indices, runs; start u32[points+1], idx u16[weights] (padded to 4), w f32[weights],
base triangles u32x3, tangent neighbour u32[points]; vertices 12 x f32/u32: base, offset xyz, normal xyz, uv, occlusion, breathe, sway;
indices u32; runs: material[16], first, count."""
import struct
import numpy as np

VERTEX = np.dtype([('base', '<u4'), ('off', '<f4', 3), ('nrm', '<f4', 3), ('uv', '<f4', 2), ('ao', '<f4'), ('breathe', '<f4'), ('sway', '<f4')])


def write(path, who, parts):
    b = [b'DCM1', struct.pack('<I', len(parts))]
    for p in parts:
        b += [p['name'].encode()[:31].ljust(32, b'\0'), struct.pack('<II', len(p['controls']), len(p['lods'])), np.asarray(p['controls'], '<f4').tobytes()]
        for l in p['lods']:
            v = np.zeros(len(l['base']), VERTEX)
            for k in VERTEX.names:
                v[k] = l[k]
            idx = np.asarray(l['idx'], '<u2').tobytes()
            b += [struct.pack('<6I', len(l['start']) - 1, len(l['idx']), len(l['base_tri']), len(v), l['tri'].size, len(l['runs'])),
                  np.asarray(l['start'], '<u4').tobytes(), idx + b'\0' * (-len(idx) % 4), np.asarray(l['w'], '<f4').tobytes(),
                  np.asarray(l['base_tri'], '<u4').tobytes(), np.asarray(l['ref'], '<u4').tobytes(), v.tobytes(), np.asarray(l['tri'], '<u4').tobytes()]
            b += [m.encode()[:15].ljust(16, b'\0') + struct.pack('<II', f, c) for m, f, c in l['runs']]
    open(path, 'wb').write(b''.join(b))


def read(path):
    d, at = open(path, 'rb').read(), 0

    def take(n):
        nonlocal at
        if at + n > len(d):
            raise ValueError('%s is cut short at byte %d' % (path, at))
        at += n
        return d[at - n:at]

    def arr(t, n):
        t = np.dtype(t)
        return np.frombuffer(take(t.itemsize * n), t).copy()
    if take(4) != b'DCM1':
        raise ValueError('%s is no .dcm file' % path)
    parts = []
    for _ in range(struct.unpack('<I', take(4))[0]):
        name = take(32).rstrip(b'\0').decode()
        nc, nl = struct.unpack('<II', take(8))
        p = {'name': name, 'controls': arr('<f4', nc * 3).reshape(-1, 3), 'lods': []}
        for _ in range(nl):
            n, nw, nt, nv, ni, nr = struct.unpack('<6I', take(24))
            l = {'start': arr('<u4', n + 1), 'idx': arr('<u2', nw)}
            take(-nw * 2 % 4)
            l.update(w=arr('<f4', nw), base_tri=arr('<u4', nt * 3).reshape(-1, 3), ref=arr('<u4', n), v=arr(VERTEX, nv), tri=arr('<u4', ni).reshape(-1, 3))
            l['runs'] = [(take(16).rstrip(b'\0').decode(),) + struct.unpack('<II', take(8)) for _ in range(nr)]
            p['lods'].append(l)
        parts.append(p)
    if at != len(d):
        raise ValueError('%s has %d bytes too many' % (path, len(d) - at))
    return parts
