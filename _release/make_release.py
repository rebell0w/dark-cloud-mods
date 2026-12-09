"""Build the download zips for a dark-cloud-mods release and bring README.md's mod table up to date.

    py _release\\make_release.py OUT_DIR          (from the mods folder)

- one zip per mod tracked in git (the Mod Manager's own "pack", so it is checked first), named like the README links
- All-Dark-Cloud-Mods.zip = every tracked mod folder plus README.txt / MODDING_GUIDE.md, to unzip into mods\\
- README.md: each row's version from its mod.json; a mod with no row gets one (description: its mod.json's first
  sentence; edit it by hand after). Big texture mods (untracked) are released separately, see pack_textures.py.
Then: gh release create vYYYY.MM.DD OUT_DIR/*.zip --repo rebell0w/dark-cloud-mods
"""
import json, os, re, subprocess, sys, zipfile

MODS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DCMOD = os.path.join(os.path.dirname(MODS), 'ModManager', 'dcmod.py')
URL = 'https://github.com/rebell0w/dark-cloud-mods/releases/latest/download/'


def asset(name):
    return re.sub(r'-+', '-', re.sub(r'[^A-Za-z0-9]+', '-', name)).strip('-') + '.zip'


def tracked_mods():
    files = subprocess.run(['git', 'ls-files'], cwd=MODS, capture_output=True, text=True, check=True).stdout.split('\n')
    return sorted({f.split('/')[0] for f in files if '/' in f and os.path.isfile(os.path.join(MODS, f.split('/')[0], 'mod.json'))})


def drop_untracked(path, tracked):
    """dcmod pack takes every file in the mod folder; a release ships only what git has (not a player's own made
    files, e.g. Model Swap's data/ and swaps/ made from third-party models)."""
    with zipfile.ZipFile(path) as z:
        keep = [(i, z.read(i)) for i in z.infolist() if i.filename in tracked]
        dropped = len(z.infolist()) - len(keep)
    if dropped:
        with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED) as z:
            for i, data in keep:
                z.writestr(i, data)
        print(f'  {dropped} file(s) not in git left out')


def main(out):
    os.makedirs(out, exist_ok=True)
    mods = tracked_mods()
    metas = {m: json.load(open(os.path.join(MODS, m, 'mod.json'), encoding='utf-8')) for m in mods}
    files = subprocess.run(['git', 'ls-files'], cwd=MODS, capture_output=True, text=True, check=True).stdout.split('\n')
    for m in mods:
        r = subprocess.run([sys.executable, DCMOD, 'pack', m, os.path.join(out, asset(m))], cwd=MODS,
                           capture_output=True, text=True)
        print(r.stdout.strip().splitlines()[-1] if r.stdout.strip() else r.stderr.strip())
        if r.returncode:
            sys.exit(f'{m}: pack failed')
        drop_untracked(os.path.join(out, asset(m)), set(files))
    keep = [f for f in files if f and (f.split('/')[0] in mods or f in ('README.txt', 'MODDING_GUIDE.md'))]
    with zipfile.ZipFile(os.path.join(out, 'All-Dark-Cloud-Mods.zip'), 'w', zipfile.ZIP_DEFLATED) as z:
        for f in keep:
            z.write(os.path.join(MODS, f), f)
    print(f'All-Dark-Cloud-Mods.zip: {len(keep)} files')

    readme = os.path.join(MODS, 'README.md')
    text = open(readme, encoding='utf-8').read()
    rows = {}
    for m in mods:
        name, ver = metas[m].get('name', m), str(metas[m].get('version', ''))
        pat = re.compile(r'^\| \[' + re.escape(name) + r'\]\([^)]*\) \| [^|]* \|', re.M)
        new_head = f'| [{name}]({URL}{asset(m)}) | {ver} |'
        if pat.search(text):
            text = pat.sub(lambda _: new_head, text)
        else:
            desc = re.split(r'(?<=\.)\s', metas[m].get('description', '').replace('|', '/'))[0]
            rows[name] = f'{new_head} {desc} |'
            print(f'README: added a row for {name} - check its description')
    if rows:  # put new rows in, keeping the table sorted by name
        lines = text.split('\n')
        table = [i for i, l in enumerate(lines) if l.startswith('| [')]
        body = sorted([lines[i] for i in table] + list(rows.values()), key=lambda l: l[3:].lower())
        lines[table[0]:table[-1] + 1] = body
        text = '\n'.join(lines)
    open(readme, 'w', encoding='utf-8', newline='\n').write(text)


if __name__ == '__main__':
    main(sys.argv[1])
