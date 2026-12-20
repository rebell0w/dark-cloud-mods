"""The character tools, one command each. Needs the Mod Manager, the Model Swap mod, and Blender 5.3 for those marked (B).

py characters.py build WHO...                        (B) the game's model -> the fine one: data/characters/<who>.dcm
py characters.py materials [PICTURE...]                  Material Converter: the game's pictures -> material maps, painted faces
py characters.py import WHO OUT.blend                (B) Importer: the character in Blender, to edit
py characters.py export WHO EDITED.blend OUT.dcm     (B) Exporter: back into the game's file; then validate and copy it yourself
py characters.py validate [WHO...]                       Validator: the files, every motion, what would tear
py characters.py retarget FROM.gltf CLIP TO.gltf OUT.gltf [--name NEW]    Animation Retargeter
py characters.py lod EDITED.blend OUT.blend RATIO... (B) LOD Generator
py characters.py preview WHO OUT [MOTION] [0..1] [LEVEL]   (B) Previewer: front, side, back and face pictures

WHO: toan xiao goro ruby ungaga osmond. Work files go to .work beside the tools (never into the game)."""
import os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.environ.get('DC_CHARACTER_WORK', os.path.join(HERE, '.work'))
DATA = os.environ.get('DC_CHARACTER_DATA', os.path.join(os.path.dirname(HERE), 'data', 'characters'))
BLENDER = os.environ.get('BLENDER', r'C:\Program Files\Blender Foundation\Blender 5.3\blender.exe')
CAST = ('toan', 'xiao', 'goro', 'ruby', 'ungaga', 'osmond')


def py(script, *args):
    return subprocess.run([sys.executable, os.path.join(HERE, script), *args]).returncode


def blender(script, *args, file=None):
    if not os.path.exists(BLENDER):
        sys.exit('Blender is not at %s: set BLENDER to its path' % BLENDER)
    r = subprocess.run([BLENDER, '-b', *([file] if file else []), '--python-exit-code', '1', '-P', os.path.join(HERE, script), '--', *args],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding='utf-8', errors='replace')
    print('\n'.join(l for l in r.stdout.splitlines() if l.startswith('# ') or r.returncode))
    return r.returncode


def prepare(who):
    """The game's own model as plain arrays, with its copies in scenes: what every other tool starts from."""
    os.makedirs(os.path.join(WORK, 'maps'), exist_ok=True)
    if not os.path.exists(os.path.join(WORK, who + '.npz')):
        return py('charlib.py', WORK, who) or py('variants.py', WORK, who)
    return 0


def main(a):
    if not a or a[0] not in ('build', 'materials', 'import', 'export', 'validate', 'retarget', 'lod', 'preview'):
        sys.exit(__doc__)
    do, rest = a[0], a[1:]
    maps, names = os.path.join(WORK, 'maps'), [w for w in rest if w in CAST]
    for who in names or (CAST if do == 'validate' else ()):
        if prepare(who):
            return 1
    dcm = lambda w: os.path.join(DATA, w + '.dcm')
    if do == 'build':
        return max([blender('bl_build.py', WORK, DATA, w) for w in names] or [sys.exit(__doc__)])
    if do == 'materials':
        os.makedirs(maps, exist_ok=True)
        return py('materials.py', maps, *rest, '--png')
    if do == 'import':
        return blender('bl_import.py', WORK, dcm(rest[0]), maps, os.path.abspath(rest[1]))
    if do == 'export':
        return blender('bl_export.py', WORK, dcm(rest[0]), os.path.abspath(rest[2]), file=os.path.abspath(rest[1]))
    if do == 'validate':
        return py('validate.py', WORK, DATA, *names)
    if do == 'retarget':
        return py('retarget.py', *rest)
    if do == 'lod':
        return blender('bl_lod.py', os.path.abspath(rest[1]), *rest[2:], file=os.path.abspath(rest[0]))
    return blender('bl_preview.py', WORK, dcm(rest[0]), maps, os.path.abspath(rest[1]), *rest[2:])


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
