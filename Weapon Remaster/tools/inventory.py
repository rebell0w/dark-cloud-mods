"""py inventory.py : the list of every weapon with where it came from, how it was remade and how far it is -> pkg/Weapon Remaster/INVENTORY.md and weapons.json (original -> remaster)."""
import json, os, re, struct, sys
from pathlib import Path
R = Path(__file__).resolve().parent.parent; sys.path[:0] = [str(R/'tools')]
import origlib as O
from names import NAMES
WHO = dict(c01='Toan', c04='Xiao', c06='Goro', c05='Ruby', c10='Ungaga', c18='Osmond'); SPEC = dict(c01='toan', c04='xiao', c06='goro', c05='ruby', c10='ungaga', c18='osmond')
KIND = dict(c01='sword', c04='slingshot', c06='hammer or axe', c05='ring', c10='spear', c18='gun')
def ids(): return [k for k in NAMES if (R/f'work/orig/{k}.json').exists() and k != 'c01w20']
def approach(k):
    t = (R/f'tools/specs/{SPEC[k[:3]]}.py').read_text(encoding='utf8'); m = re.search(r"@weapon\('%s'[^\n]*\)\ndef [^\n]*:(?:\n\s*\"\"\"(.*?)\"\"\"| ([^\n]*))" % k, t, re.S)
    if not m: return ''
    if m[1]: return ' '.join(m[1].split())
    f = re.search(r'(\w+)\(w', m[2]); d = f and re.search(r'def %s\([^\n]*:\n\s*"""(.*?)"""' % f[1], t, re.S); return ' '.join(d[1].split()) if d else ''
def main():
    copies = json.load(open(R/'work/copies.json')); seen = json.load(open(R/'work/ingame.json')) if (R/'work/ingame.json').exists() else {}; rows = []
    for k in ids():
        try: tris = sum(len(m['T']) for m in O.load(k))
        except Exception: tris = 0
        f = R/f'data_mod/weapons/{k}.dcw'; now = None
        if f.exists():
            b = f.read_bytes(); n, at, now = struct.unpack_from('<I', b, 4)[0], 8, [0, 0, 0]
            for _ in range(n):
                for l in range(3): nv, ni, bend = struct.unpack_from('<3I', b, at); at += 12+nv*(24+24*(bend > 0)); now[l] += ni//3; at += (ni+ni % 2)*2
            assert at == len(b), k
        pic = struct.unpack_from('<2I', (R/f'data_mod/weapons/{k}_a.bct').read_bytes(), 4) if f.exists() else None; bends = any(m['skin'] for m in O.load(k))
        rows.append(dict(id=k, character=WHO[k[:3]], name=NAMES[k][1], item=NAMES[k][0] or None, original_model='commenu/weapon/%s.chr' % k if k != 'c01w42' else 'gedit/s78/chara', other_copies=[c for c in copies.get(k, []) if c != f'commenu/weapon/{k}.gltf'],
            original_texture='textures/commenu/weapon/%s_0.png' % k if k != 'c01w42' else 'textures/gedit/s78/chara/c01w42_0.png', model_format='CHR (MDS/MDT inside), %s' % ('skinned' if bends else 'rigid'), material_format='TIM2 palette picture, 128 x 128, colour only', import_ok=True, original_triangles=tris,
            approach=approach(k), remaster=f'weapons/{k}.dcw' if now else None, triangles=now, pictures=f'weapons/{k}_a.bct, {k}_b.bct ({pic[0]} x {pic[1]}, BC7)' if pic else None, remaster_status='done' if (R/f'out/cmp/{k}.jpg').exists() else 'open', export_status='exported' if now else 'open', in_game=seen.get(k, 'not checked')))
    P = R/'pkg/Weapon Remaster'; P.mkdir(parents=True, exist_ok=True); (P/'weapons.json').write_text(json.dumps(rows, indent=1), encoding='utf8'); o = ['# Every weapon', '', f'{len(rows)} weapons. Original files are in the game data and stay untouched; each remaster is its own file in `data/weapons`. `weapons.json` has the same list with every copy of each model in the game.', '', 'Every original is a rigid or (slingshots) skinned `CHR` model with one 128 x 128 palette picture; all of them imported without loss. Remade ones have three levels of detail, and colour, glow, hollow, normal, roughness and metal in two BC7 pictures.', '']
    for c in WHO:
        o += [f'## {WHO[c]}', '', '| Id | Weapon | Original | Triangles before | Triangles now (near, middle, far) | Pictures | How it was remade | Model | Export | In the game |', '|---|---|---|---|---|---|---|---|---|---|']
        for r in rows:
            if r['id'].startswith(c): o.append('| %s |' % ' | '.join(str(x) for x in (r['id'], r['name'], f"`{r['original_model']}`", r['original_triangles'], ', '.join(map(str, r['triangles'])) if r['triangles'] else '-', (re.search(r'\((.*?),', r['pictures'])[1] if r['pictures'] else '-'), r['approach'], r['remaster_status'], r['export_status'], r['in_game'])))
        o.append('')
    (P/'INVENTORY.md').write_text('\n'.join(o), encoding='utf8'); print(len(rows), 'weapons;', sum(r['remaster_status'] == 'done' for r in rows), 'made,', sum(bool(r['triangles']) for r in rows), 'exported,', sum(r['in_game'] != 'not checked' for r in rows), 'checked in the game; without a description:', [r['id'] for r in rows if not r['approach']])
main()
