"""Model Swap: any model of the game (Toan, a party member, an enemy or boss, a villager, a weapon, an item, furniture)
looks like a model you downloaded. Several swaps can be on at once.

usage:
  py model_swap.py <model file> [which game model]     swap (asks which one when you don't say; Enter = Toan)
  py model_swap.py --list [words]                       the game's models (search: "skeleton", "dagger", "norune")
  py model_swap.py --swaps                              the swaps that are on
  py model_swap.py --remove <id or name | all>          take a swap off
  py model_swap.py --redo                               write every swap again (after a game update)
options for a swap: --fit auto|bones|shape   --turn <degrees>   --size <times>   --force (a picture other models share)
  --only (just this model: no other models of the same character)
  --preview <folder> (writes a glTF to look at in Blender, with the game's animations on it; swaps nothing)

Model files: .fbx .glb .gltf .vrm .obj .blend (Blender is needed to read them; set BLENDER to its blender.exe if it
isn't in the usual place). A skeleton is only needed for a humanoid fitted limb by limb onto a humanoid of the game;
anything else is fitted by its shape. Swaps are kept in the mod's swaps folder; what the game reads is written to
its data folder. Turn "Model Swap" on in the Mod Manager (after HD Textures) and press Play.
"""
import glob
import json
import os
import shutil
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
MOD = os.path.dirname(HERE)
SWAPS = os.path.join(MOD, 'swaps')
DATA = os.path.join(MOD, 'data')
MANIFEST = os.path.join(DATA, 'model_swap.json')
sys.path.insert(0, HERE)
import catalog  # noqa: E402
import swap_fit  # noqa: E402


def blender():
    found = os.environ.get('BLENDER') or shutil.which('blender')
    if found:
        return found
    cands = glob.glob(r'C:\Program Files\Blender Foundation\Blender*\blender.exe')
    if not cands:
        raise SystemExit('Blender not found: install it from blender.org, or set BLENDER to its blender.exe')
    return sorted(cands, key=lambda p: [int(x) if x.isdigit() else x for x in p.replace('.', ' ').split()])[-1]


def game_data():
    settings = os.path.join(os.path.dirname(os.path.dirname(MOD)), 'ModManager', 'settings.json')
    chronicle = json.load(open(settings, encoding='utf-8'))['chronicle']
    return os.path.join(chronicle, 'port', 'run', 'data')


def put_bytes(data, dest):
    """A new file (never written in place: deployed data folders hard-link the mod's files)."""
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    tmp = dest + '.new'
    with open(tmp, 'wb') as f:
        f.write(data)
    os.replace(tmp, dest)


def put_image(im, dest):
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    im.save(dest + '.new.png')
    os.replace(dest + '.new.png', dest)


# ---- reading the downloaded model ----------------------------------------------------------------------------------
def extract(model):
    work = tempfile.mkdtemp(prefix='model_swap_')
    print('reading', model, '(Blender, a minute or two for a big model)...')
    r = subprocess.run([blender(), '-b', '--factory-startup', '-P', os.path.join(HERE, 'bl_extract.py'), '--', model, work],
                       capture_output=True, text=True, errors='replace')
    lines = [l for l in r.stdout.splitlines() if l.startswith(('SWAP-', 'decimated'))]
    print('\n'.join(lines))
    if not any(l.startswith('SWAP-OK') for l in lines):
        print(r.stdout[-3000:], r.stderr[-2000:])
        raise SystemExit('could not read the model (see above)')
    return work


def load_source(work):
    src = dict(np.load(os.path.join(work, 'source.npz')))
    meta = json.load(open(os.path.join(work, 'source.json')))
    color = Image.open(os.path.join(work, 'color.png')).convert('RGB')
    a_path = os.path.join(work, 'alpha.png')
    alpha = Image.open(a_path).convert('L') if os.path.exists(a_path) else Image.new('L', color.size, 255)
    atlas = color.copy()
    atlas.putalpha(alpha)
    return src, meta, atlas


# ---- the swaps that are on ----------------------------------------------------------------------------------------
def swaps():
    out = []
    for f in sorted(glob.glob(os.path.join(SWAPS, '*', 'swap.json'))):
        try:
            out.append(json.load(open(f, encoding='utf-8')))
        except (ValueError, OSError):
            print('skipped a broken swap:', f)
    return out


def save_swap(info, w, meshes, skin, atlas):
    folder = os.path.join(SWAPS, info['id'])
    if os.path.isdir(folder):
        shutil.rmtree(folder)
    os.makedirs(folder)
    info.update(accessors=w.accs, views=w.views, meshes=meshes, skin=skin)
    put_bytes(bytes(w.buf), os.path.join(folder, 'mesh.bin'))
    atlas.save(os.path.join(folder, 'atlas.png'))
    json.dump(info, open(os.path.join(folder, 'swap.json'), 'w', encoding='utf-8'), indent=1)


# ---- writing what the game reads --------------------------------------------------------------------------------------
def compose(data):
    """Every swap's documents, meshes and pictures into the mod's data folder (what an earlier run wrote goes first)."""
    for old in (MANIFEST, os.path.join(DATA, 'toan_swap.json')):  # toan_swap.json: Toan Model Swap 0.1's
        if os.path.exists(old):
            for rel in json.load(open(old, encoding='utf-8')):
                p = os.path.join(DATA, rel)
                if os.path.exists(p):
                    os.remove(p)
            os.remove(old)
    on = swaps()
    written = []
    bundles = {}
    for s in on:
        for rel, si in s['copies']:
            bundles.setdefault(rel, []).append((s, si))
    bins = set()
    pictures, clears = {}, set()
    for rel, users in sorted(bundles.items()):
        g = json.load(open(os.path.join(data, rel), encoding='utf-8'))
        folder = os.path.dirname(rel)
        doc_nodes = [{k: v for k, v in n.items() if k not in ('mesh', 'skin', 'camera')} for n in g['nodes']]
        doc = {'asset': {'version': '2.0', 'generator': 'Model Swap'}, 'scene': g.get('scene', 0),
               'scenes': g.get('scenes', [{'nodes': [0]}]), 'nodes': doc_nodes, 'skins': [], 'meshes': [],
               'materials': [], 'accessors': [], 'bufferViews': [], 'buffers': []}
        parent = {c: i for i, n in enumerate(g['nodes']) for c in n.get('children', [])}
        for s, si in users:
            scenes = g.get('scenes') or [{'nodes': [i for i in range(len(g['nodes'])) if i not in parent]}]
            model = swap_fit.subtree(g, scenes[si]['nodes'])
            by_name = {}
            for i in model:
                by_name.setdefault(swap_fit.game_name(g['nodes'][i].get('name')), i)
            joints = None
            if s['skin']:
                joints = []
                for n in s['skin']['names']:
                    if n not in by_name:
                        joints = None
                        break
                    joints.append(by_name[n])
                if joints is None:
                    print('  %s: %s#%d lacks a joint of the swap: left as the game has it' % (s['name'], rel, si))
                    continue
            b = len(doc['buffers'])
            binname = 'swap_%s.bin' % s['id']
            doc['buffers'].append({'byteLength': os.path.getsize(os.path.join(SWAPS, s['id'], 'mesh.bin')), 'uri': binname})
            if (folder, s['id']) not in bins:
                bins.add((folder, s['id']))
                dest = os.path.join(DATA, folder, binname)
                os.makedirs(os.path.dirname(dest), exist_ok=True)
                shutil.copyfile(os.path.join(SWAPS, s['id'], 'mesh.bin'), dest + '.new')
                os.replace(dest + '.new', dest)
                written.append(folder + '/' + binname)
            v0, a0, m0 = len(doc['bufferViews']), len(doc['accessors']), len(doc['meshes'])
            doc['bufferViews'] += [dict(v, buffer=b) for v in s['views']]
            doc['accessors'] += [dict(a, bufferView=a['bufferView'] + v0) for a in s['accessors']]
            mat = len(doc['materials'])
            doc['materials'].append({'name': s['material'], 'pbrMetallicRoughness': {'metallicFactor': 0, 'roughnessFactor': 1}})
            for m in s['meshes']:
                prims = []
                for p in m['primitives']:
                    q = {'attributes': {k: i + a0 for k, i in p['attributes'].items()}, 'indices': p['indices'] + a0,
                         'material': mat}
                    prims.append(q)
                doc['meshes'].append({'name': m['name'], 'primitives': prims})
            skin_index = None
            if joints:
                skin_index = len(doc['skins'])
                doc['skins'].append({'joints': joints, 'inverseBindMatrices': s['skin']['ibm'] + a0})
            # this copy's own pictures: the body's (by its material's name) and the cloth's
            for i in model:
                n = g['nodes'][i]
                for p in g['meshes'][n['mesh']]['primitives'] if 'mesh' in n else []:
                    if 'material' not in p:
                        continue
                    mt = g['materials'][p['material']]
                    tex = mt.get('pbrMetallicRoughness', {}).get('baseColorTexture')
                    if tex is None:
                        continue
                    uri = g['images'][g['textures'][tex['index']]['source']].get('uri')
                    pic = os.path.normpath(os.path.join(folder, uri)).replace(os.sep, '/') if uri else None
                    mname = swap_fit.game_name(mt.get('name'))
                    if pic and mname == s['material']:
                        pictures.setdefault(pic, s)
                    elif pic and mname in s.get('clear_materials', []):
                        clears.add(pic)
            for i in model:
                n = g['nodes'][i]
                if 'mesh' not in n:
                    continue
                name = swap_fit.game_name(n.get('name'))
                if name in s['show']:
                    doc_nodes[i]['mesh'] = s['show'][name] + m0
                    if skin_index is not None and 'skin' in n:
                        doc_nodes[i]['skin'] = skin_index
                elif name not in s.get('keep', []):  # (a knife it holds stays the game's)
                    doc_nodes[i]['mesh'] = m0  # hidden
        if not doc['meshes']:
            continue
        for k in ('skins',):
            if not doc[k]:
                del doc[k]
        out = rel[:-len('.gltf')] + '.mod.gltf'
        put_bytes(json.dumps(doc).encode(), os.path.join(DATA, out))
        written.append(out)
    # pictures: the new body's atlas in place of the game's picture (8x: the HD Textures loader takes 2x, 4x or 8x);
    # cloth the game draws itself, clear
    atlases = {}
    for pic, s in sorted(pictures.items()):
        if not os.path.isfile(os.path.join(data, pic)):
            continue
        if s['id'] not in atlases:
            atlases[s['id']] = Image.open(os.path.join(SWAPS, s['id'], 'atlas.png')).convert('RGBA')
        wd, ht = Image.open(os.path.join(data, pic)).size
        put_image(atlases[s['id']].resize((wd * 8, ht * 8), Image.LANCZOS), os.path.join(DATA, pic))
        written.append(pic)
    for pic in sorted(clears - set(pictures)):
        if os.path.isfile(os.path.join(data, pic)):
            put_image(Image.new('RGBA', Image.open(os.path.join(data, pic)).size, (0, 0, 0, 0)), os.path.join(DATA, pic))
            written.append(pic)
    put_bytes(json.dumps(sorted(set(written)), indent=1).encode(), MANIFEST)
    return on, written


# ---- one swap ---------------------------------------------------------------------------------------------------------
def family(models, m):
    """The game's other models of the same thing, swapped with it: same name (the Dagger's four models), and for the
    party the character's other models (Toan's second model c01s, Xiao's hand model)."""
    who = m['name'].split(' (')[0]
    return [x for x in models if x is not m and (x['name'] == m['name'] or m['kind'] == 'party' and m.get('skin') and (
        x['name'] == who or x['kind'] == 'party' and x['name'].split(' (')[0] == who and x.get('skin')
        and set(x['skin']) <= set(m['skin'])))]


def choose(models, words, interactive):
    while True:
        found = catalog.search(models, words) if words else []
        if len(found) == 1:
            return found[0]
        if found:
            print('\n'.join(catalog.line(m) for m in found[:40]))
            print('%d models match%s.' % (len(found), ' (first 40 shown)' if len(found) > 40 else ''))
        elif words:
            print('no model matches "%s".' % ' '.join(words))
        if not interactive:
            raise SystemExit('say which model with its id (the first column) or full name')
        try:
            answer = input('Which game model should it replace? (a name or id, words to search; Enter = Toan): ').strip()
        except EOFError:
            raise SystemExit('say which model with its id (the first column) or full name')
        words = answer.split() if answer else ['Toan']


def swap(model, words, opts, data):
    if not os.path.isfile(model):
        raise SystemExit('no such file: %s' % model)
    models = catalog.load(data)
    target = choose(models, words, sys.stdin.isatty())
    group = [target] + ([] if opts['only'] else family(models, target))
    work = extract(model)
    src, meta, atlas = load_source(work)
    shared = set()
    for m in group:
        rel, si = catalog.primary_copy(m['copies'])
        t = swap_fit.Target(data, rel, si)
        pic = t.main_material[1]
        others = [x for x in models if pic in x.get('pictures', []) and x not in group]
        if others and pic not in shared and not opts['preview']:
            print('  %s draws with %s, a picture %d other model(s) use too (%s): they will show the new '
                  'model\'s colours.' % (m['name'], pic, len(others), ', '.join(x['name'] for x in others[:5])))
            if not opts['force']:
                try:
                    yes = sys.stdin.isatty() and input('  Go on anyway? (y/n) ').strip().lower() == 'y'
                except EOFError:
                    yes = False
                if not yes:
                    raise SystemExit('left as it is (--force to do it anyway)')
        shared.add(pic)
        body, how = swap_fit.fit(src, meta, t, opts['fit'], opts['turn'], opts['size'])
        w, meshes, show, skin, keep = swap_fit.mesh_data(body, t)
        info = {'id': m['id'], 'name': m['name'], 'group': target['id'], 'group_name': target['name'], 'source': model, 'source_key': os.path.abspath(model).lower(),
                'how': how, 'kind': body['kind'], 'copies': m['copies'], 'primary': [rel, si],
                'material': t.main_material[0], 'picture': pic, 'clear_materials': sorted(t.cloth_materials()),
                'show': show, 'keep': keep, 'options': {k: opts[k] for k in ('fit', 'turn', 'size')}}
        if opts['preview']:
            path, actions = swap_fit.preview(t, body, atlas, os.path.join(opts['preview'], m['id']))
            print('%s: %s' % (m['name'], how))
            print('preview (open in Blender; %d of the game animations on it: %s): %s' % (len(actions), ', '.join(actions[:12]), path))
            continue
        save_swap(info, w, meshes, skin, atlas)
        print('%s: %s (%d copies)' % (m['name'], how, len(m['copies'])))
    shutil.rmtree(work, ignore_errors=True)
    if opts['preview']:
        return
    on, written = compose(data)
    print('done: %s now look%s like %s. %d swap(s) on, %d files written.' % (
        ', '.join(m['name'] for m in group), 's' if len(group) == 1 else '', os.path.basename(model), len(on),
        len(written)))
    print('Turn on "Model Swap" in the Mod Manager (after HD Textures) and press Play.')


def main():
    args = sys.argv[1:]
    opts = {'fit': 'auto', 'turn': 0.0, 'size': 1.0, 'force': False, 'only': False, 'preview': None}
    rest = []
    i = 0
    while i < len(args):
        a = args[i]
        if a in ('--fit', '--turn', '--size', '--preview'):
            opts[a[2:]] = args[i + 1] if a in ('--fit', '--preview') else float(args[i + 1])
            i += 2
            continue
        if a in ('--force', '--only'):
            opts[a[2:]] = True
        else:
            rest.append(a)
        i += 1
    data = game_data()
    if not rest:
        raise SystemExit(__doc__)
    if rest[0] == '--list':
        models = catalog.load(data, rebuild='--rebuild' in rest)
        found = catalog.search(models, [w for w in rest[1:] if w != '--rebuild'])
        print('\n'.join(catalog.line(m) for m in found))
        print('%d of %d models' % (len(found), len(models)))
    elif rest[0] == '--swaps':
        on = swaps()
        for s in on:
            print('%-20s %-28s <- %s  [%s]' % (s['id'], s['name'], os.path.basename(s['source']), s['how']))
        print('%d swap(s) on' % len(on))
    elif rest[0] == '--remove':  # an id, a name, the model a group was made for (all its models), several ids, or all
        what = ' '.join(rest[1:]).strip().lower()
        ids = {w.lower() for w in rest[1:]}
        on = swaps()
        gone = [s for s in on if what in ('all', s['id'].lower(), s['name'].lower(), s.get('group', '').lower(),
                                          s.get('group_name', '').lower())]
        if not gone and ids <= {s['id'].lower() for s in on}:
            gone = [s for s in on if s['id'].lower() in ids]
        if not gone:
            raise SystemExit('no swap "%s" (see --swaps)' % what)
        for s in gone:
            shutil.rmtree(os.path.join(SWAPS, s['id']))
            print('removed', s['name'])
        compose(data)
    elif rest[0] == '--redo':
        on, written = compose(data)
        print('%d swap(s), %d files written' % (len(on), len(written)))
    else:
        swap(os.path.abspath(rest[0]), rest[1:], opts, data)


if __name__ == '__main__':
    main()
