"""Makes a sculpted companion end to end: frame (pet_frame.py), sculpt (pet_shapes.py), bake (pet_bake.py in
Blender), game model (pet_write.py), and with --install puts it in the mod's data (install_dog.py).

usage: python make_pet.py <species> <name> <work dir> [--variant bandana] [--install] [--preview]
       e.g. python make_pet.py dog c04dog %TEMP%/pets --install
"""
import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
MOD = os.path.dirname(HERE)
DATA = os.path.join(os.path.dirname(os.path.dirname(MOD)), 'Chronicle', 'port', 'run', 'data')
BLENDER = r'C:\Program Files\Blender Foundation\Blender 5.3\blender.exe'


def run(*cmd):
    print('>', ' '.join(os.path.basename(str(c)) for c in cmd[:3]), '...')
    subprocess.run([str(c) for c in cmd], check=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('species')
    ap.add_argument('name')
    ap.add_argument('work')
    ap.add_argument('--variant', default='')
    ap.add_argument('--install', action='store_true')
    ap.add_argument('--preview', action='store_true', help='also render the fine sculpt from four sides')
    ap.add_argument('--triangles', type=int, default=10000)
    a = ap.parse_args()
    work = os.path.join(a.work, a.name)
    os.makedirs(work, exist_ok=True)
    frame = os.path.join(work, 'frame.json')
    hi = os.path.join(work, 'hi.npz')
    py = sys.executable
    run(py, os.path.join(HERE, 'pet_frame.py'), DATA, a.species, frame)
    run(py, os.path.join(HERE, 'pet_shapes.py'), frame, hi, *([a.variant] if a.variant else []))
    if a.preview:
        run(BLENDER, '-b', '--python', os.path.join(HERE, 'pet_bake.py'), '--', hi, work, 'preview')
    run(BLENDER, '-b', '--python', os.path.join(HERE, 'pet_bake.py'), '--', hi, work, 'bake', a.triangles)
    out = os.path.join(work, 'out')
    run(py, os.path.join(HERE, 'pet_write.py'), DATA, a.species, frame, work, out, a.name, *([a.variant] if a.variant else []))
    if a.install:
        run(py, os.path.join(HERE, 'install_dog.py'), DATA, out, MOD, a.name)


if __name__ == '__main__':
    main()
