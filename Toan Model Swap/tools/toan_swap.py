"""Makes Toan look like a character model you downloaded. usage: py toan_swap.py <model .fbx/.glb/.gltf/.vrm/.blend>
(or drop the file on "Make Toan From Model.bat"). Needs Blender (any 4.x/5.x; set BLENDER=<path to blender.exe> if
it isn't in the usual place). Writes the mod's data folder; turn the mod on in the Mod Manager and Play."""
import glob
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
MOD = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import toan_fit  # noqa: E402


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


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    model = os.path.abspath(sys.argv[1])
    data = game_data()
    mod_data = os.path.join(MOD, 'data')
    work = tempfile.mkdtemp(prefix='toan_swap_')
    print('reading', model, '(Blender, a minute or two for a big model)...')
    r = subprocess.run([blender(), '-b', '--factory-startup', '-P', os.path.join(HERE, 'bl_extract.py'), '--', model, work],
                       capture_output=True, text=True, errors='replace')
    lines = [l for l in r.stdout.splitlines() if l.startswith(('TOAN-', 'decimated'))]
    print('\n'.join(lines))
    if not any(l.startswith('TOAN-OK') for l in lines):
        print(r.stdout[-3000:], r.stderr[-2000:])
        raise SystemExit('could not read the model (see above)')
    # the last run's files go first, so nothing of an older model is left
    manifest = os.path.join(mod_data, 'toan_swap.json')
    if os.path.exists(manifest):
        for rel in json.load(open(manifest, encoding='utf-8')):
            p = os.path.join(mod_data, rel)
            if os.path.exists(p):
                os.remove(p)
    written, bins, pics = toan_fit.run(work, data, mod_data)
    toan_fit.put_bytes(json.dumps(sorted(written + bins + pics), indent=1).encode(), manifest)
    shutil.rmtree(work, ignore_errors=True)
    print('done: Toan now looks like %s in %d places (dungeon, town, fishing, menu, cutscenes).'
          % (os.path.basename(model), len(written)))
    print('Turn on "Toan Model Swap" in the Mod Manager (after HD Textures) and press Play.')


if __name__ == '__main__':
    main()
