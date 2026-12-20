"""Finds the copies of a character (scenes, menus) whose parts are cut differently from the main model's, for bl_build.py to
build too: py variants.py <work> [who...]  writes <work>/<who>_v1.npz/.json, _v2 ... each naming the parts only it has (`only`)."""
import json, os, re, sys
import numpy as np
import charlib as L

MATERIAL = {'toan': 'c01d0', 'xiao': 'c04b0', 'goro': 'c06a0', 'ruby': 'c05a0', 'ungaga': 'c10a0', 'osmond': 'c18a0'}


def raw(rel, scene):
    """{part: its points in its own space}"""
    t, out = L.swap_fit.Target(L.DATA, rel, scene), {}
    for i in t.meshes:
        P = [t.acc(p['attributes']['POSITION']).astype(float) for p in t.g['meshes'][t.g['nodes'][i]['mesh']]['primitives'] if 'POSITION' in p['attributes']]
        out[t.names[i].split('__')[0]] = np.unique(np.round(np.concatenate(P), 2), axis=0)
    return out


def same(a, b):
    return len(a) == len(b) and np.abs(a - b).max() < .03


def files(mark):
    """Every glTF of the game that draws with the character's pictures."""
    want = re.compile(rb'"name": ?"' + mark.encode() + rb'\d')
    for d, _, names in os.walk(L.DATA):
        for n in names:
            if n.endswith('.gltf'):
                p = os.path.join(d, n)
                with open(p, 'rb') as f:
                    if want.search(f.read()):
                        yield os.path.relpath(p, L.DATA).replace('\\', '/')


def main(work, who):
    known = {k: [v] for k, v in raw(*L.CAST[who][1:]).items()}
    home, found, copies = L.CAST[who], 0, 0
    for old in range(1, 20):
        for ext in ('.npz', '.json'):
            p = os.path.join(work, '%s_v%d%s' % (who, old, ext))
            if os.path.exists(p):
                os.remove(p)
    for rel in sorted(files(MATERIAL[who])):
        for scene in range(len(json.load(open(os.path.join(L.DATA, rel), encoding='utf-8')).get('scenes', [0]))):
            try:
                o = raw(rel, scene)
            except (Exception, SystemExit):  # a scene without a figure
                continue
            if rel.startswith('dun/mainchara/') and scene:
                continue  # the plain figure their shadow is cast from
            if sum(any(same(o[k], v) for v in known[k]) for k in o if k in known) < 3:
                continue  # another figure, or the plain one its shadow is cast from
            copies += 1
            new = [k for k in o if k in known and not any(same(o[k], v) for v in known[k])]
            if not new:
                continue
            found += 1
            L.CAST[who] = (home[0], rel, scene)
            L.save_npz(who, os.path.join(work, '%s_v%d' % (who, found)))
            p = os.path.join(work, '%s_v%d.json' % (who, found))
            meta = json.load(open(p))
            meta['only'] = new
            json.dump(meta, open(p, 'w'))
            for k in new:
                known[k].append(o[k])
            print('%s_v%d: %s scene %d: %s' % (who, found, rel, scene, ', '.join(new)))
    L.CAST[who] = home
    print('%s: %d copies, %d with parts of their own' % (who, copies, found))


if __name__ == '__main__':
    for w in sys.argv[2:] or list(L.CAST):
        main(sys.argv[1], w)
