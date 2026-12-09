"""Every model the game has, for Model Swap to pick from: party members, enemies and bosses, villagers, weapons,
items, furniture, buildings, dungeon pieces. Each entry is one model and every place the game keeps a copy of it
(Toan alone has ~26: dungeon, town, fishing, menu, each story scene).

usage: py catalog.py [search words]      lists the models that match (all of them with no words)

A model is one scene of a published glTF (the game's MDS). Copies are found by their shape: the same objects with
the same point counts, or for a character the same skeleton and mostly the same parts (story scenes drop a few).
The list is cached in tools/.cache/catalog.json and rebuilt when the game's models.json changes.
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
CACHE = os.path.join(HERE, '.cache', 'catalog.json')
VERSION = 8

PARTY = {'c01d': 'Toan', 'c04b': 'Xiao', 'c06b': 'Goro', 'c05a': 'Ruby', 'c10b': 'Ungaga', 'c18a': 'Osmond'}
CHARA_CODE = {'TOAN': 'c01', 'XIAO': 'c04', 'GORO': 'c06', 'RUBY': 'c05', 'UNGAGA': 'c10', 'OSMOND': 'c18'}
TOWNS = {'e01': 'Norune', 'e02': 'Matataki', 'e03': 'Queens', 'e04': 'Muska Lacka', 'e05': 'Yellow Drops',
         'e06': 'Dark Heaven Castle'}
DUNGEONS = {'d01': 'Divine Beast Cave', 'd02': 'Wise Owl Forest', 'd03': 'Shipwreck', 'd04': 'Sun and Moon Temple',
            'd05': 'Moon Sea', 'd06': 'Gallery of Time', 'd07': 'Demon Shaft'}


def chronicle_root(data):
    return os.path.normpath(os.path.join(data, '..', '..', '..'))


def weapon_names(data):
    """{'c01w01': 'Dagger', ...} from the engine's weapon table (itemdata.cpp: model number, then the name)."""
    src = os.path.join(chronicle_root(data), 'port', 'src', 'game', 'itemdata.cpp')
    out = {}
    if not os.path.isfile(src):
        return out
    for line in open(src, encoding='utf-8', errors='replace'):
        m = re.match(r'\s*\{.*CHARA_(\w+),.*,\s*(\d+),\s*\d+\s*\},\s*/\*\s*(.+?)\s*\*/', line)
        if not m or m.group(1) not in CHARA_CODE:
            continue
        code = '%sw%02d' % (CHARA_CODE[m.group(1)], int(m.group(2)))
        name = re.sub(r'\[broken\d*\]', '', m.group(3)).strip()
        if name and name not in out.get(code, []):
            out.setdefault(code, []).append(name)
    return {k: ' / '.join(v) for k, v in out.items()}


def monster_names():
    path = os.path.join(HERE, '..', '..', '..', 'ModManager', 'dcscript_names.json')
    try:
        return json.load(open(path, encoding='utf-8')).get('monster_scripts', {})
    except OSError:
        return {}


def kind_of(rel, skinned, rigid_parts):
    r = rel.replace('\\', '/')
    if 'weapon' in r or '/main_wep/' in r or re.search(r'(^|/)c\d\dw\d|wep', r):
        return 'weapon'
    if '/mainchara/' in r or r.startswith('chara/'):
        return 'party'
    if '/monstor/' in r:
        return 'enemy'
    if '/item/' in r:
        return 'item'
    if '/chara/' in r:
        return 'character'
    if '/mpd_pack/' in r or r.startswith('dun/'):
        return 'dungeon'
    if r.startswith('gedit/'):
        return 'town'
    if r.startswith(('opdat/', 'rmdat/', 'normalized/')):
        return 'story'
    return 'other'


def place_of(rel):
    r = rel.replace('\\', '/')
    m = re.search(r'gedit/(e0\d)', r)
    if m:
        return TOWNS.get(m.group(1), m.group(1))
    m = re.search(r'(d0\d)', r)
    if m and r.startswith('dun/'):
        return DUNGEONS.get(m.group(1), m.group(1))
    return ''


# the towns' villagers by model: the port's EditCharaData lists (editmapscript.cpp) in the order the game numbers them
# (Fishing Overhaul's table of names), checked against renders of the models
VILLAGERS = {
    'p12a': 'Claude', 'p07a': 'Komacho', 'p01a': 'Macho', 'p13a': 'Hag', 'p06a': 'Pike', 'p09a': 'Paige', 'p08a': 'Carl',
    'p05a': 'Alnet', 'p03a': 'Gina', 'p04a': 'Laura', 'p02a': 'Gaffer', 'p10a': 'Renee', 'p14a': 'Mayor',
    'p30a': 'Bunbuku', 'p29a': 'Kululu', 'p28a': 'Cacao', 'p31a': 'Couscous', 'p25a': 'Gob', 'p59a': 'Mr. Mustache',
    'p24a': 'Pao', 'p26a': 'Kye', 'p23a': 'Momo', 'p21a': 'Ro', 'p22a': 'Annie',
    'p49a': 'Jack', 'p35a': 'Ruty', 'p37a': 'Lana', 'p36a': 'Suzy', 'p41a': 'Joker', 'p39a': 'Basker', 'p33a': 'King',
    'p40a': 'Stu', 'p43a': 'Jake', 'p45a': 'Yaya', 'p44a': 'Wilder', 'p34a': 'Sam', 'p42a': 'Phil',
    'p48a': 'Chief Bonka', 'p46a': 'Jibubu', 'p50a': 'Zabo', 'p51a': 'Mikara', 'p52a': 'Nagita', 'p53a': 'Devia',
    'p54a': 'Enga', 'p55a': 'Brooke', 'p56a': 'Gron', 'p57a': 'Toto', 'p58a': 'Gosuke',
    'p64a': 'Amuleo', 'p62a': 'Gotch', 'p63a': 'Tomahon', 'p61a': 'Boon',
}


def nice_name(scene, rel, kind, monsters, weapons):
    base = re.sub(r'^\d+', '', scene)
    stem = re.sub(r'\.gltf$', '', os.path.basename(rel))
    for code, who in PARTY.items():
        if kind != 'party' and scene != code:
            continue
        if scene == code or stem == code and len(scene) == 4 and scene[3] != 's':
            return who
        if scene[:3] == code[:3] and not re.match(r'c\d\dw', scene):
            return '%s (%s)' % (who, scene)
    m = re.search(r'p(\d\d)([a-z])$', scene)
    if m and 'p%sa' % m.group(1) in VILLAGERS:
        who = VILLAGERS['p%sa' % m.group(1)]
        return who if m.group(2) == 'a' else '%s (%s)' % (who, scene)
    for key in (scene, stem, scene[:-1] + 'a' if scene[-1:].isalpha() else scene):
        if key in monsters and monsters[key] and not monsters[key].startswith('('):  # '(DG effect ...)': not a name
            return monsters[key]
    for key in (scene, stem):
        if key in weapons:
            return weapons[key]
    place = place_of(rel)
    return ('%s %s %s' % (place, kind, scene)).strip() if place else '%s %s' % (kind, scene)


def models_of(path):
    """[(scene index, scene name, mesh objects [(name, points, skinned)], skin joints of the biggest skin)]."""
    g = json.load(open(path, encoding='utf-8', errors='replace'))
    nodes = g.get('nodes', [])
    out = []
    scenes = g.get('scenes') or [{'nodes': list(range(len(nodes))), 'name': os.path.basename(path)[:-5]}]
    for si, s in enumerate(scenes):
        todo, seen = list(s.get('nodes', [])), []
        while todo:
            i = todo.pop()
            if i < len(nodes) and i not in seen:
                seen.append(i)
                todo += nodes[i].get('children', [])
        meshes, skin, pics = [], [], set()
        for i in sorted(seen):
            n = nodes[i]
            if 'mesh' not in n:
                continue
            for p in g['meshes'][n['mesh']].get('primitives', []):
                try:
                    tex = g['materials'][p['material']]['pbrMetallicRoughness']['baseColorTexture']['index']
                    uri = g['images'][g['textures'][tex]['source']]['uri']
                    pics.add(os.path.normpath(os.path.join(os.path.dirname(path), uri)))
                except (KeyError, IndexError):
                    pass
            count = sum(g['accessors'][p['attributes']['POSITION']]['count']
                        for p in g['meshes'][n['mesh']].get('primitives', []) if 'POSITION' in p.get('attributes', {}))
            meshes.append((re.sub(r'\.\d{3}$', '', n.get('name', '')), count, 'skin' in n))
            if 'skin' in n:
                joints = [nodes[j].get('name', '') for j in g['skins'][n['skin']]['joints']]
                if len(joints) > len(skin):
                    skin = joints
        if meshes:
            out.append((si, s.get('name') or os.path.basename(path)[:-5], meshes, skin, pics))
    return out


def villager_no(scene):
    """'14' for the Mayor's e02p14a / p14a: villagers share one skeleton and part names, so only this tells them apart."""
    m = re.search(r'p(\d\d)[a-z]$', scene)
    return m.group(1) if m else None


def build(data):
    monsters, weapons = monster_names(), weapon_names(data)
    groups = {}  # signature -> entry
    order = []
    for root, _, files in os.walk(data):
        for f in sorted(files):
            if not f.endswith('.gltf') or f.endswith('.mod.gltf'):
                continue
            path = os.path.join(root, f)
            rel = os.path.relpath(path, data).replace('\\', '/')
            try:
                models = models_of(path)
            except (ValueError, KeyError, OSError):
                continue
            for si, name, meshes, skin, pics in models:
                pics = sorted(os.path.relpath(p, data).replace(os.sep, '/') for p in pics)
                sig = json.dumps(sorted(meshes))
                if sig not in groups:
                    groups[sig] = {'scene': name, 'skin': skin, 'meshes': sorted({m[0] for m in meshes}),
                                   'points': sum(m[1] for m in meshes), 'skinned': any(m[2] for m in meshes),
                                   'copies': [], 'pictures': set()}
                    order.append(sig)
                groups[sig]['copies'].append([rel, si])
                groups[sig]['pictures'].update(pics)
    # characters: copies with the same skeleton and mostly the same parts are the same character (a story scene
    # may leave out a bag or a hand)
    merged = []
    for sig in order:
        e = groups[sig]
        home = None
        if e['skin']:
            for m in merged:
                if m['skin'] == e['skin'] and villager_no(m['scene']) == villager_no(e['scene']):
                    a, b = set(m['meshes']), set(e['meshes'])
                    if len(a & b) >= 0.6 * max(len(a), len(b)):
                        home = m
                        break
        if home:
            home['copies'] += e['copies']
            home['pictures'] |= e['pictures']
            home['meshes'] = sorted(set(home['meshes']) | set(e['meshes']))
        else:
            merged.append(e)
    entries = []
    for e in merged:
        rel0 = primary_copy(e['copies'])[0]
        kind = kind_of(rel0, e['skinned'], e['meshes'])
        name = nice_name(e['scene'], rel0, kind, monsters, weapons)
        entries.append({'id': '', 'name': name, 'scene': e['scene'], 'kind': kind, 'skinned': e['skinned'],
                        'points': e['points'], 'parts': len(e['meshes']), 'copies': e['copies'],
                        'pictures': sorted(e['pictures']), 'skin': e['skin']})
    # ids: the scene name, made unique (a scene name repeats across towns and dungeons)
    seen = {}
    for e in sorted(entries, key=lambda e: (-len(e['copies']), e['copies'][0][0])):
        base = re.sub(r'[^A-Za-z0-9_]+', '_', e['scene']).strip('_') or 'model'
        n = seen.get(base, 0)
        seen[base] = n + 1
        e['id'] = base if n == 0 else '%s_%d' % (base, n + 1)
    entries.sort(key=lambda e: (['party', 'enemy', 'character', 'weapon', 'item', 'story', 'town', 'dungeon',
                                 'other'].index(e['kind']), e['name'].lower()))
    return entries


def primary_copy(copies):
    """The copy to fit against: the dungeon/main one if there is one (it has the full skeleton and every part)."""
    rank = lambda c: (0 if c[0].startswith(('dun/', 'chara/')) else 1, c[0].count('/'), c[0], c[1])
    return min(copies, key=rank)


def load(data, rebuild=False):
    stamp = os.path.getmtime(os.path.join(data, 'models.json')) if os.path.exists(os.path.join(data, 'models.json')) else 0
    if not rebuild and os.path.exists(CACHE):
        try:
            c = json.load(open(CACHE, encoding='utf-8'))
            if c.get('version') == VERSION and c.get('stamp') == stamp and c.get('data') == data:
                return c['models']
        except (ValueError, OSError):
            pass
    print('reading every model the game has (once; about a minute)...')
    models = build(data)
    os.makedirs(os.path.dirname(CACHE), exist_ok=True)
    json.dump({'version': VERSION, 'stamp': stamp, 'data': data, 'models': models}, open(CACHE, 'w', encoding='utf-8'))
    return models


def search(models, words):
    """Models matching every word (in the name, id, kind or a copy's file); an exact id or name wins outright."""
    q = ' '.join(words).strip().lower()
    if not q:
        return models
    for field in ('id', 'name', 'scene'):  # an exact id, else name (the main one: most copies), else scene name
        exact = [m for m in models if m[field].lower() == q]
        if exact:
            return [max(exact, key=lambda m: len(m['copies']))]
    ws = q.split()
    hay = lambda m: ' '.join([m['name'], m['id'], m['kind']] + [c[0] for c in m['copies'][:3]]).lower()
    return [m for m in models if all(w in hay(m) for w in ws)]


def line(m):
    return '%-24s %-34s %-9s %s, %d part%s, %d cop%s' % (
        m['id'], m['name'][:34], m['kind'], 'bends' if m['skinned'] else 'rigid', m['parts'],
        '' if m['parts'] == 1 else 's', len(m['copies']), 'y' if len(m['copies']) == 1 else 'ies')


def main():
    sys.path.insert(0, HERE)
    from model_swap import game_data
    models = load(game_data(), rebuild='--rebuild' in sys.argv)
    found = search(models, [a for a in sys.argv[1:] if not a.startswith('--')])
    for m in found:
        print(line(m))
    print('%d of %d models' % (len(found), len(models)))


if __name__ == '__main__':
    main()
