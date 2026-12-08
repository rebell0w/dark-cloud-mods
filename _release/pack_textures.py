"""Pack a big texture mod into standalone zips under GitHub's 2 GB release-asset limit.

Every part is a complete zip holding some of the mod's files under "<Mod Name>/", so the parts
need no joining: Install-Textures.bat (or Windows "Extract All") unpacks each into mods\\.

    py pack_textures.py "<mods>/HD Textures" <out dir>   ->  HD-Textures-part1-of-N.zip ...
"""
import os, sys, zipfile

LIMIT = 1_900_000_000  # bytes per part; GitHub allows < 2 GiB
SKIP = {'_off'}        # disabled textures kept beside the mod, not shipped


def pack(mod_dir, out_dir, limit=LIMIT):
    mod_dir = os.path.abspath(mod_dir)
    name = os.path.basename(mod_dir)
    files = []
    for root, dirs, fs in os.walk(mod_dir):
        dirs[:] = sorted(d for d in dirs if d not in SKIP)
        files += [os.path.join(root, f) for f in sorted(fs)]
    # mod.json and patches first, so part 1 always carries them
    files.sort(key=lambda p: (not p.endswith(('mod.json', '.patch')), p))
    groups, cur, size = [], [], 0
    for p in files:
        s = os.path.getsize(p) + 200  # + zip header room
        if cur and size + s > limit:
            groups.append(cur); cur, size = [], 0
        cur.append(p); size += s
    if cur:
        groups.append(cur)
    stem = name.replace(' ', '-')
    os.makedirs(out_dir, exist_ok=True)
    outs = []
    for i, g in enumerate(groups, 1):
        out = os.path.join(out_dir, f'{stem}-part{i}-of-{len(groups)}.zip')
        with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=6) as z:
            for p in g:
                arc = name + '/' + os.path.relpath(p, mod_dir).replace(os.sep, '/')
                # PNGs are already compressed: store them
                z.write(p, arc, zipfile.ZIP_STORED if p.lower().endswith('.png') else zipfile.ZIP_DEFLATED)
        outs.append(out)
        print(f'{os.path.basename(out)}: {len(g)} files, {os.path.getsize(out) / 1e9:.2f} GB', flush=True)
    # self-check: every file packed exactly once, every part under the limit
    packed = [n for o in outs for n in zipfile.ZipFile(o).namelist()]
    assert len(packed) == len(set(packed)) == len(files), (len(packed), len(files))
    assert all(os.path.getsize(o) < 2 * 1024 ** 3 for o in outs)
    return outs


if __name__ == '__main__':
    pack(sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else LIMIT)
