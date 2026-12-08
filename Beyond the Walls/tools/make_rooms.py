"""Builds the Backrooms' map: the Sun and Moon Temple's floor pack copied as btw_main, its rooms remodelled in
Blender into Level 0 (flat wallpapered walls, carpet, a low tiled ceiling).

    blender -b --factory-startup -P make_rooms.py -- <game data folder> <mod folder>

<game data folder> is the published data (Chronicle/port/run/data). Writes into <mod folder>/data:
  dun/btw_main.cfg, dun/mpd_pack/btw_main.mpd    the temple's main floor map under the Backrooms' own name
  dun/mpd_pack/btw_main.mpd.assets/*             its published glTF bundles, copied
  btw.models.json                                indexes the copy (the engine's mod source index)
  textures/dun/mpd_pack/*-<new tag>.*            the pack's baked textures under the copy's path hash
  dun/mpd_pack/btw_main.mpd.assets/*.mod.gltf    the remodelled rooms (drawn in place of the temple's)

Rounded corners and round pillars are squared, in the rooms and the same way in the copied map's collision and
camera volumes (edited pack members are read as they are; squared volumes keep the camera out of squared corners).
The temple's fittings go: sconces, carvings and lanterns, which raised to the ceiling would stretch into wedges and
cones; a vase or statue you bump into becomes a plain pillar where its collision is. The temple's rooms 4 up come
down to the corridors' 0 (rooms, collision, camera volumes, and in the game the item spots), so no room has a ramp
in or out; the stairs and the sunken fountain room keep their heights. Otherwise collision, camera
volumes and the gate's markers stay the temple's, so the rooms keep their walls where they were:
each visual mesh keeps its walls (raised or cut to the ceiling, so rooms close) and floors, loses its overhangs,
ceilings and crenels, and gets a flat ceiling over its floor (a stairway up, a tall shaft over its top step).
Materials say what each surface is, by game texture name (the Backrooms code swaps them): d04b01 wallpaper,
d04b02 carpet, d04b03 ceiling, d04b05 the baseboard along the walls' feet. UVs are in world units, periods
dividing a map cell's 160 units, so textures run on across cells whatever their 90 degree turn. Everything is cut
into a 10 unit grid and aged by its vertex colours: shade where walls meet floor and ceiling, damp patches in the
carpet, water stains on the tiles, grime on the paper, light pooled under the panels, and the odd dead panel (grey,
no glow, no pool under it). Each floor piece also gets three odd objects from the towns' houses (tools/props.py),
of which the game shows at most one per cell.
"""
import itertools
import json
import math
import os
import shutil
import struct
import sys
import zlib

import bmesh
import bpy
from mathutils import Vector
from mathutils.bvhtree import BVHTree

CEIL = 60.0         # ceiling height; the Backrooms keep the dungeon camera's eye below about 52
WALL_PERIOD = 20.0  # wallpaper picture, world units across and up
FLOOR_PERIOD = 40.0
CEIL_PERIOD = 80.0  # 4 x 4 ceiling tiles
CELL_EDGE = 81.0    # a room piece's walls reach this far from its cell's centre
FLOOR_TOP = 25.0    # level faces above this are ledges and wall tops: dropped
BASE = 4.0          # baseboard height
BASE_PERIOD = 40.0
GRID = 10.0         # floors, ceilings and walls cut this fine for their baked shading
MATS = {'wall': 'd04b01', 'floor': 'd04b02', 'ceiling': 'd04b03', 'base': 'd04b05'}
STAIRS_UP, STAIRS_DOWN = 'd04o01', 'd04o02'
SKIP_TEXTURES = ('d04b04',)  # its upright faces are the crenellated wall tops (alpha cut-outs); its level ones floor
LEVEL_TOP = 4.5     # floors up to this high (the temple's raised rooms and the ramps up to them) come down to 0
KEEP_LEVELS = (STAIRS_UP, STAIRS_DOWN, 'd04o03')  # the stairs and the sunken fountain room keep their heights
DECOR = 11.5        # a separate upright part this small across is a fitting (sconce, lantern, vase, statue), not a wall
DEAD_EVERY = 7      # about one ceiling panel in this many is dead

SRC_MAP, NEW_MAP = 'd04main_a', 'btw_main'


def copy_pack(data, mod_data):
    """The temple's main floor map, its bundles and their index entries under the new name."""
    dun = os.path.join(data, 'dun')
    out = os.path.join(mod_data, 'dun')
    os.makedirs(os.path.join(out, 'mpd_pack'), exist_ok=True)
    shutil.copyfile(os.path.join(dun, SRC_MAP + '.cfg'), os.path.join(out, NEW_MAP + '.cfg'))
    shutil.copyfile(os.path.join(dun, 'mpd_pack', SRC_MAP + '.mpd'), os.path.join(out, 'mpd_pack', NEW_MAP + '.mpd'))
    src_assets = os.path.join(dun, 'mpd_pack', SRC_MAP + '.mpd.assets')
    new_assets = os.path.join(out, 'mpd_pack', NEW_MAP + '.mpd.assets')
    os.makedirs(new_assets, exist_ok=True)
    for f in os.listdir(src_assets):
        if not f.endswith('.mod.gltf'):
            shutil.copyfile(os.path.join(src_assets, f), os.path.join(new_assets, f))
    with open(os.path.join(data, 'models.json'), encoding='utf-8') as f:
        index = json.load(f)
    old = f'dun/mpd_pack/{SRC_MAP}.mpd/'
    new = f'dun/mpd_pack/{NEW_MAP}.mpd/'
    added = {}
    for key, entry in index.items():
        if key.startswith(old):
            entry = dict(entry)
            if 'bundle' in entry:
                entry['bundle'] = entry['bundle'].replace(old, new)
            added[new + key[len(old):]] = entry
    with open(os.path.join(mod_data, 'btw.models.json'), 'w', encoding='utf-8') as f:
        json.dump(added, f, indent=1, sort_keys=True)
    return new_assets, sorted(f[:-5] for f in os.listdir(new_assets) if f.endswith('.gltf') and not f.endswith('.mod.gltf'))


def source_tag(alias):
    """The engine's Dc1SourceTag: FNV-1a 64 of a texture's source path, which names its baked documents."""
    h = 0xcbf29ce484222325
    for b in alias.encode():
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return f'{h:016x}'


def copy_textures(data, mod_data):
    """The pack's baked textures (the temple's, the torch fire, the minimap) under the copy's tags: the engine
    finds a pack member's pictures by a hash of the member's path, and stops if they're missing."""
    folder = os.path.join(data, 'textures', 'dun', 'mpd_pack')
    out = os.path.join(mod_data, 'textures', 'dun', 'mpd_pack')
    os.makedirs(out, exist_ok=True)
    copied = 0
    for f in os.listdir(folder):
        stem, _, rest = f.rpartition('-')
        if not rest.endswith('.json') or '_' not in stem:
            continue
        owner, _, leaf = stem.rpartition('-')  # "<owner>-": a picture inside a character pack <owner>.chr
        name, ext = leaf.rsplit('_', 1)
        member = f'{owner}.chr/{name}.{ext}' if owner else f'{name}.{ext}'
        old = rest[:-5]
        if source_tag(f'dun/mpd_pack/{SRC_MAP}.mpd/{member}') != old:
            continue
        new = source_tag(f'dun/mpd_pack/{NEW_MAP}.mpd/{member}')
        with open(os.path.join(folder, f), encoding='utf-8') as src:
            doc = src.read()
        with open(os.path.join(out, f'{stem}-{new}.json'), 'w', encoding='utf-8') as dst:
            dst.write(doc.replace(old, new))
        for png in os.listdir(folder):
            if png.startswith(f'{stem}-{old}_') and png.endswith('.png'):
                shutil.copyfile(os.path.join(folder, png), os.path.join(out, png.replace(old, new)))
        copied += 1
    print(f'btw: {copied} texture document(s) copied')


def level(z, keep):
    """A height with the rooms' floors made level: the temple's rooms 4 up (and the steps and ramps up to them)
    come down to the corridors' 0, so no room has a ramp in or out. The game's item spots there come down too
    (BackroomsFloorHeight). keep: a piece that keeps its heights (KEEP_LEVELS)."""
    return 0.0 if not keep and 0.0 < z <= LEVEL_TOP else z


def fit_center(pts):
    """The whole-unit centre of the small circle through most of the points (the temple's arcs are centred on whole
    units; a wall's end joined to one is not on it), or None (a straight slanted wall, a carving)."""
    best, most = None, 2
    for i, j, k in itertools.combinations(pts, 3):
        (ax, ay), (bx, by), (cx, cy) = i, j, k
        det = 2 * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by))
        if abs(det) < 1e-6:
            continue
        ux = ((ax * ax + ay * ay) * (by - cy) + (bx * bx + by * by) * (cy - ay) + (cx * cx + cy * cy) * (ay - by)) / det
        uy = ((ax * ax + ay * ay) * (cx - bx) + (bx * bx + by * by) * (ax - cx) + (cx * cx + cy * cy) * (bx - ax)) / det
        c = (round(ux), round(uy))
        r = math.dist(c, i)
        if abs(ux - c[0]) > 0.15 or abs(uy - c[1]) > 0.15 or r > 40:
            continue
        on = sum(abs(math.dist(c, p) - r) < 0.25 for p in pts)
        if on > most:
            best, most = c, on
    return best


def square_map(tris):
    """Where each point of a rounded corner or round pillar goes to square it. tris: triangles of (across, along,
    up) points. Each run of upright faces turned off the axes is a piece of circle (the temple's are 16-sided, so
    their points sit every 22.5 degrees); its points move out from the centre onto the square around it, each
    keeping its own radius. Returns {(across, along) rounded to 0.01: (across, along)}."""
    key = lambda p: (round(p[0], 2), round(p[1], 2))
    parent = {}

    def find(k):
        while parent.setdefault(k, k) != k:
            k = parent[k]
        return k

    for t in tris:
        (ax, ay, az), (bx, by, bz), (cx, cy, cz) = t
        ux, uy, uz, vx, vy, vz = bx - ax, by - ay, bz - az, cx - ax, cy - ay, cz - az
        n = (uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx)
        length = math.sqrt(sum(x * x for x in n))
        if length < 1e-6 or abs(n[2]) > 0.7 * length or min(abs(n[0]), abs(n[1])) < 0.05 * length:
            continue
        ks = [key(p) for p in t]
        for k in ks[1:]:
            parent[find(k)] = find(ks[0])
    groups = {}
    for k in list(parent):
        groups.setdefault(find(k), []).append(k)
    out = {}
    for pts in groups.values():
        c = fit_center(pts)
        if c is None:
            continue
        for p in pts:
            dx, dy = p[0] - c[0], p[1] - c[1]
            m = max(abs(dx), abs(dy))
            if m > 1e-6:
                s = math.hypot(dx, dy) / m
                # a corner squared out past the map cell's edge (81) stops there, as the arc did
                out[p] = tuple(max(-lim, min(lim, v)) for v, lim in
                               ((c[0] + dx * s, max(CELL_EDGE, abs(p[0]))), (c[1] + dy * s, max(CELL_EDGE, abs(p[1])))))
    return out


def gltf_triangles(path):
    """{mesh index: [triangles of (x, y, z)]} of a glTF's meshes drawn untransformed (as the pack holds them)."""
    with open(path, encoding='utf-8') as f:
        doc = json.load(f)
    with open(path + '.bin', 'rb') as f:
        blob = f.read()
    parents = {c: i for i, n in enumerate(doc['nodes']) for c in n.get('children', ())}
    ident = [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]

    def still(i):
        while i is not None:
            n = doc['nodes'][i]
            if n.get('matrix', ident) != ident or any(k in n for k in ('translation', 'rotation', 'scale')):
                return False
            i = parents.get(i)
        return True

    def read(i, fmt, width):
        a = doc['accessors'][i]
        bv = doc['bufferViews'][a['bufferView']]
        at = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
        return [struct.unpack_from(fmt, blob, at + width * k) for k in range(a['count'])]

    out = {}
    for i, node in enumerate(doc['nodes']):
        if 'mesh' not in node or not still(i):
            continue
        tris = out.setdefault(node['mesh'], [])
        for prim in doc['meshes'][node['mesh']]['primitives']:
            pts = read(prim['attributes']['POSITION'], '<3f', 12)
            if 'indices' in prim:
                kind = doc['accessors'][prim['indices']]['componentType']
                idx = [k[0] for k in read(prim['indices'], *{5121: ('<B', 1), 5123: ('<H', 2), 5125: ('<I', 4)}[kind])]
            else:
                idx = list(range(len(pts)))
            tris += [[pts[idx[k]], pts[idx[k + 1]], pts[idx[k + 2]]] for k in range(0, len(idx) - 2, 3)]
    return out


def square_collision(assets, pack_path, names, suffix):
    """Squares and levels (level) the rooms' collision (suffix _a) or camera volumes (_v, which keep the camera out
    of the walls) inside the copied map pack, point for point."""
    with open(pack_path, 'rb') as f:
        pack = bytearray(f.read())
    members, at = {}, 0
    while at + 76 <= len(pack) and pack[at] != 0:  # entries: name[64], data offset, size, next entry (model_gltf.cpp)
        name = bytes(pack[at:at + 64]).split(b'\0')[0].decode('latin1')
        offset, size, step = struct.unpack_from('<III', pack, at + 64)
        members[name] = (at + offset, at + offset + size)
        at += step
    moved = missing = 0
    for name in sorted(set(names)):
        if name + suffix + '.mds' not in members:
            continue
        lo, hi = members[name + suffix + '.mds']
        seen = set()  # a point's every copy in the member moves at once (some volumes are drawn twice)
        keep = name.startswith(KEEP_LEVELS)
        for tris in gltf_triangles(os.path.join(assets, name + suffix + '.gltf')).values():
            square = square_map([[(x, z, y) for x, y, z in t] for t in tris])
            for p in (p for t in tris for p in t):
                q = square.get((round(p[0], 2), round(p[2], 2)), (p[0], p[2]))
                y = level(p[1], keep)
                if (q == (p[0], p[2]) and y == p[1]) or p in seen:
                    continue
                seen.add(p)
                old, new = struct.pack('<3f', *p), struct.pack('<3f', q[0], y, q[1])
                i, found = pack.find(old, lo, hi), False
                while i >= 0:
                    pack[i:i + 12] = new
                    found = True
                    i = pack.find(old, i + 12, hi)
                moved += found
                missing += not found
    with open(pack_path, 'wb') as f:
        f.write(pack)
    what = 'collision' if suffix == '_a' else 'camera volume'
    print(f'btw: {moved} {what} point(s) squared or levelled' + (f', {missing} not found in the pack' if missing else ''))


def shading_first(glb):
    """Blender's exporter writes a blank white COLOR_0 beside the mesh's own colours (COLOR_1); the game reads
    COLOR_0, so the baked shading takes its place."""
    with open(glb, 'rb') as f:
        data = f.read()
    length = struct.unpack_from('<I', data, 12)[0]
    doc = json.loads(data[20:20 + length])
    for mesh in doc['meshes']:
        for prim in mesh['primitives']:
            if 'COLOR_1' in prim['attributes']:
                prim['attributes']['COLOR_0'] = prim['attributes'].pop('COLOR_1')
    text = json.dumps(doc, separators=(',', ':')).encode()
    text += b' ' * (-len(text) % 4)
    rest = data[20 + length:]
    out = struct.pack('<III', 0x46546C67, 2, 12 + 8 + len(text) + len(rest)) + struct.pack('<II', len(text), 0x4E4F534A)
    with open(glb, 'wb') as f:
        f.write(out + text + rest)


def material(name):
    mat = bpy.data.materials.get(name)
    return mat if mat is not None else bpy.data.materials.new(name)


def gltf(p):
    """Blender (z up) to glTF (y up) coordinates."""
    return p.x, p.z, -p.y


def piece_setup(name, world):
    """What a room piece's remodel needs from the whole piece: its floor height, its ceiling height, whether it's a
    stairway, and its walls (for the shade along their feet). world: its squared triangles, Blender world points."""
    up = name.startswith(STAIRS_UP)
    stairs = up or name.startswith(STAIRS_DOWN)
    areas, highest, wall_verts, wall_polys = {}, -1e9, [], []
    for t in world:
        a, b, c = (Vector(p) for p in t)
        n = (b - a).cross(c - a)
        if n.length < 1e-6:
            continue
        if abs(n.normalized().z) > 0.7:
            if max(p.z for p in (a, b, c)) < FLOOR_TOP or up:
                h = round((a.z + b.z + c.z) / 3)
                areas[h] = areas.get(h, 0.0) + n.length / 2
                highest = max(highest, h)
        else:
            wall_polys.append(range(len(wall_verts), len(wall_verts) + 3))
            wall_verts += [a, b, c]
    floor = max(areas, key=areas.get) if areas else 0
    # one flat ceiling per piece; a stairway up gets a tall shaft over its top step
    top = highest + CEIL if up else CEIL
    walls = BVHTree.FromPolygons(wall_verts, [list(p) for p in wall_polys]) if wall_polys else None
    salt = zlib.crc32(name.rsplit('_', 1)[0].encode())  # picks the dead panels; a room's parts agree
    return {'stairs': stairs, 'up': up, 'floor': floor, 'top': top, 'walls': walls, 'salt': salt}


def tri_key(t):
    """A triangle's identity across the piece's passes: its squared world points."""
    return tuple(sorted((round(p[0], 2), round(p[1], 2), round(p[2], 2)) for p in t))


def collision_walls(path, keep):
    """The upright faces of a room's collision, squared and levelled like the room: [(x0, y0, x1, y1, z low,
    z high)], Blender world units. keep: as level's."""
    tris = [[(x, -z, level(y, keep)) for x, y, z in t] for ts in gltf_triangles(path).values() for t in ts]
    square = square_map(tris)
    out = []
    for t in tris:
        t = [(*square.get((round(x, 2), round(y, 2)), (x, y)), z) for x, y, z in t]
        a, b, c = (Vector(p) for p in t)
        n = (b - a).cross(c - a)
        if n.length < 1e-6 or abs(n.normalized().z) > 0.7:
            continue
        xs, ys = [p[0] for p in t], [p[1] for p in t]
        out.append((min(xs), min(ys), max(xs), max(ys), min(p[2] for p in t), max(p[2] for p in t)))
    return out


def fittings(world, coll, floor, stairs):
    """The temple's fittings among a piece's upright faces: separate parts under DECOR across. Raised to the
    ceiling they would stretch into wedges, cones and floating cubes. Boxed in means collision faces on all four
    sides of it, running beside it, at its height. One the collision doesn't box in goes if it's detailed or hangs
    off the floor (sconces, carvings, lanterns over nothing); a plain one on the floor stays (a corner block). A
    detailed one it does box in (a vase, a statue) is a plain square pillar instead, from the floor to the ceiling
    where its collision box stands, so it still shows where you can't walk; a plain one (a block by the stairs)
    stays as it is. world: squared triangles, Blender world points; coll: collision_walls; floor, stairs: the
    piece's (a stairway's floor is its landing, so nothing there counts as standing on it).
    Returns (keys of the triangles to drop, [(x0, y0, x1, y1, z low) per pillar])."""
    key = lambda p: (round(p[0], 2), round(p[1], 2), round(p[2], 2))
    parent = {}

    def find(k):
        while parent.setdefault(k, k) != k:
            parent[k] = parent[parent[k]]
            k = parent[k]
        return k

    upright, level = [], []
    for t in world:
        a, b, c = (Vector(p) for p in t)
        n = (b - a).cross(c - a)
        if n.length > 1e-6 and abs(n.normalized().z) > 0.7:
            level.append(t)
        elif n.length > 1e-6:
            upright.append(t)
            ks = [key(p) for p in t]
            for k in ks[1:]:
                parent[find(k)] = find(ks[0])
    parts = {}
    for t in upright:
        parts.setdefault(find(key(t[0])), []).append(t)
    drop, boxes, gone = set(), [], set()
    for part in parts.values():
        pts = [p for t in part for p in t]
        lo = [min(p[i] for p in pts) for i in range(3)]
        hi = [max(p[i] for p in pts) for i in range(3)]
        if max(hi[0] - lo[0], hi[1] - lo[1]) >= DECOR:
            continue
        cx, cy = (lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2
        sides = ([], [], [], [])  # collision faces left, below, right, above it (x or y of each)
        for x0, y0, x1, y1, zl, zh in coll:
            if not (zl < hi[2] + 1 and lo[2] - 1 < zh):
                continue
            if x1 - x0 < 0.5 and y0 < hi[1] and y1 > lo[1]:  # runs along y, beside it
                x = (x0 + x1) / 2
                if lo[0] - 3 <= x < cx:
                    sides[0].append(x)
                elif cx < x <= hi[0] + 3:
                    sides[2].append(x)
            elif y1 - y0 < 0.5 and x0 < hi[0] and x1 > lo[0]:  # runs along x, beside it
                y = (y0 + y1) / 2
                if lo[1] - 3 <= y < cy:
                    sides[1].append(y)
                elif cy < y <= hi[1] + 3:
                    sides[3].append(y)
        boxed = all(sides)
        plain = len(part) <= 8
        if plain and (boxed or (lo[2] <= floor + 1 and not stairs)):
            continue  # a plain block with its own collision, or on a room's floor (not a stairway's landing)
        drop.update(tri_key(t) for t in part)
        gone.update(key(p) for t in part for p in t)
        if boxed and not plain:  # the pillar stands where the collision box does (its outline: some are stacked)
            boxes.append([min(sides[0]), min(sides[1]), max(sides[2]), max(sides[3]), lo[2]])
    drop.update(tri_key(t) for t in level if all(key(p) in gone for p in t))  # a dropped fitting's top and bottom
    # a statue's parts (base, body, arms) make one pillar
    merged = True
    while merged:
        merged = False
        for i, j in itertools.combinations(range(len(boxes)), 2):
            a, b = boxes[i], boxes[j]
            if a[0] <= b[2] + 1 and b[0] <= a[2] + 1 and a[1] <= b[3] + 1 and b[1] <= a[3] + 1:
                boxes[i] = [min(a[0], b[0]), min(a[1], b[1]), max(a[2], b[2]), max(a[3], b[3]), min(a[4], b[4])]
                del boxes[j]
                merged = True
                break
    return drop, [tuple(b) for b in boxes]


def pillar(box, floor, top):
    """A plain square pillar's sides as remodel triangles (outward, floor up to the ceiling)."""
    x0, y0, x1, y1, z0 = box
    z0 = min(z0, floor)
    out = []
    for (ax, ay), (bx, by), (nx, ny) in (((x0, y0), (x1, y0), (0, -1)), ((x1, y0), (x1, y1), (1, 0)),
                                         ((x1, y1), (x0, y1), (0, 1)), ((x0, y1), (x0, y0), (-1, 0))):
        quad = [Vector((ax, ay, z0)), Vector((bx, by, z0)), Vector((bx, by, top)), Vector((ax, ay, top))]
        for t in (quad[:3], [quad[0], quad[2], quad[3]]):
            if (t[1] - t[0]).cross(t[2] - t[0]).dot(Vector((nx, ny, 0))) < 0:
                t = [t[0], t[2], t[1]]
            out.append(('wall', t, z0))
    return out


def noise(u, v, scale):
    """Smooth patches in about 0..1 (a few sines), for stains and damp; continuous across pieces."""
    x, y = u * scale, v * scale
    n = (math.sin(x + 0.3) * math.sin(y * 1.13 + 1.1)
         + 0.6 * math.sin(x * 2.31 + y * 1.7 + 2.0) * math.sin(y * 2.07 - x * 0.6 + 0.4)
         + 0.35 * math.sin(x * 4.7 - 1.0) * math.sin(y * 5.3 + 0.8))
    return max(0.0, n / 1.95)


PANELS = ((1, 0), (3, 2))  # make_textures.py's lit ceiling tiles, cells of the 4 x 4 in one CEIL_PERIOD
PANEL_HALF = 8.0           # half a panel's lit diffuser, world units


def dead(k, m, i, salt):
    """Whether panel i of the ceiling tile period (k, m) is dead; salt (one per room piece) picks which."""
    return ((k * 73856093) ^ (m * 19349663) ^ (i * 83492791) ^ salt) % DEAD_EVERY == 0


def on_dead_panel(p, salt):
    """Whether this ceiling point is on a dead panel's diffuser."""
    gx, gz = p.x, -p.y
    k, m = math.floor(gx / CEIL_PERIOD), math.floor(gz / CEIL_PERIOD)
    cell = CEIL_PERIOD / 4
    return any(dead(k, m, i, salt) and abs(gx - k * CEIL_PERIOD - (cx + 0.5) * cell) <= PANEL_HALF + 0.01
               and abs(gz - m * CEIL_PERIOD - (cy + 0.5) * cell) <= PANEL_HALF + 0.01
               for i, (cx, cy) in enumerate(PANELS))


def panel_edges(lo, hi, axis):
    """Where panel diffusers start and end along Blender x (axis 0) or y (1), between lo and hi: cuts there keep a
    dead panel's darkness on the panel."""
    cell = CEIL_PERIOD / 4
    offsets = sorted({(c[axis] + 0.5) * cell + s * PANEL_HALF for c in PANELS for s in (-1, 1)})
    sign = 1 if axis == 0 else -1  # Blender y is -glTF z
    out = []
    for k in range(math.floor(min(sign * lo, sign * hi) / CEIL_PERIOD) - 1,
                   math.floor(max(sign * lo, sign * hi) / CEIL_PERIOD) + 2):
        out += [sign * (k * CEIL_PERIOD + o) for o in offsets]
    return [v for v in out if lo < v < hi]


def panel_light(role, p, top, salt):
    """How much the fluorescent panels overhead light this point: on the ceiling a glow round each lit panel (1 on
    it), elsewhere pools under them (about 1 straight under a panel, summed over the lit panels near by)."""
    gx, gz = p.x, -p.y  # the ceiling's UVs run in glTF x and z
    cell = CEIL_PERIOD / 4
    total = 0.0
    for k in range(math.floor(gx / CEIL_PERIOD) - 1, math.floor(gx / CEIL_PERIOD) + 2):
        for m in range(math.floor(gz / CEIL_PERIOD) - 1, math.floor(gz / CEIL_PERIOD) + 2):
            for i, (cx, cy) in enumerate(PANELS):
                if dead(k, m, i, salt):
                    continue
                px, pz = k * CEIL_PERIOD + (cx + 0.5) * cell, m * CEIL_PERIOD + (cy + 0.5) * cell
                d = math.hypot(max(abs(gx - px) - PANEL_HALF, 0.0), max(abs(gz - pz) - PANEL_HALF, 0.0))
                if role == 'ceiling':
                    total = max(total, math.exp(-d / 7.0))
                else:
                    total += 1.0 / (1.0 + (d / 22.0) ** 2) * (CEIL / max(top - p.z, CEIL)) ** 2
    return total


def shade(role, p, zf, piece):
    """The vertex colour (1 = as lit) that ages a surface: shade where walls meet floor and ceiling, damp in the
    carpet, water stains on the tiles, grime on the paper; light pooled under the fluorescent panels and glowing
    round them."""
    top = piece['top']
    if role in ('wall', 'base'):
        k = 1.0
        if not piece['stairs']:
            k *= 1.0 - 0.30 * math.exp(-max(p.z - zf, 0.0) / 5.0)
        k *= 1.0 - 0.22 * math.exp(-max(top - p.z, 0.0) / 4.0)
        if role == 'wall':
            k *= 1.0 - 0.14 * noise(p.x + p.y, p.z, 1 / 23.0)
        k *= 0.84 + 0.28 * min(panel_light(role, p, top, piece['salt']), 1.3)
        return (k, k * 0.98, k * 0.92, 1.0)
    walls = piece['walls']
    d = 40.0
    if walls is not None:
        hit = walls.find_nearest(Vector((p.x, p.y, p.z + 4.0 if role == 'floor' else p.z - 4.0)), 40.0)
        if hit[0] is not None:
            d = hit[3]
    if role == 'floor':
        k = (1.0 - 0.35 * math.exp(-d / 4.0)) * (1.0 - 0.24 * noise(p.x, p.y, 1 / 31.0))
        k *= 0.76 + 0.40 * min(panel_light(role, p, top, piece['salt']), 1.3)
        return (k, k * 0.96, k * 0.86, 1.0)
    k = (1.0 - 0.25 * math.exp(-d / 4.0)) * (1.0 - 0.16 * noise(p.x + 17.0, p.y - 5.0, 1 / 27.0))
    glow = panel_light(role, p, top, piece['salt'])
    k *= 1.0 + 0.9 * glow
    if on_dead_panel(p, piece['salt']):
        k *= 0.42  # a dead tube: the diffuser grey
    return (k, k * (0.95 + 0.05 * glow), k * (0.82 + 0.18 * glow), 1.0)


def remodel(ob, square, piece):
    """Replaces the object's mesh with its Backrooms version (same local space), its rounded parts squared by
    `square` (square_map of the room's world points). Returns the face count."""
    me = ob.data
    to_world = ob.matrix_world.copy()
    names = [m.name if m is not None else '' for m in me.materials]
    me.calc_loop_triangles()
    corner_normals = me.corner_normals
    turn = to_world.to_3x3()
    top = piece['top']
    raise_from = 100.0 if piece['up'] else 12.0  # a wall's top (or a low block's): up to the ceiling, so rooms close seamlessly
    tris = []  # (role, [world corners], floor height under it)
    for lt in me.loop_triangles:
        tex = names[lt.material_index] if lt.material_index < len(names) else ''
        a, b, c = (to_world @ me.vertices[i].co for i in lt.vertices)
        a, b, c = (Vector((*square.get((round(p.x, 2), round(p.y, 2)), (p.x, p.y)), level(p.z, piece['keep'])))
                   for p in (a, b, c))
        n = (b - a).cross(c - a)
        if n.length < 1e-6:
            continue
        n.normalize()
        # The PS2 draws both sides, so neither the temple's winding nor its normals reliably say which way a
        # level surface faces: low ones are floors (turned up), higher ones ledges and ceilings (dropped; the
        # flat ceiling over every floor replaces them). Walls face the way their authored normals do (lighting).
        if abs(n.z) > 0.7:
            if n.z < 0:
                b, c = c, b
            if (max(a.z, b.z, c.z) < FLOOR_TOP or piece['up']) and tri_key((a, b, c)) not in piece['drop']:
                tris.append(('floor', [a, b, c], 0.0))
                tris.append(('ceiling', [Vector((p.x, p.y, top)) for p in (a, c, b)], 0.0))
        elif not tex.startswith(SKIP_TEXTURES) and tri_key((a, b, c)) not in piece['drop']:
            authored = sum((turn @ corner_normals[li].vector for li in lt.loops), Vector())
            if authored.length > 1e-6 and n.dot(authored) < 0:
                b, c = c, b
            corners = [Vector((p.x, p.y, top if p.z >= raise_from else min(p.z, top))) for p in (a, b, c)]
            if (corners[1] - corners[0]).cross(corners[2] - corners[0]).length > 1e-4:
                low = min(p.z for p in corners)
                tris.append(('wall', corners, low if low < FLOOR_TOP else piece['floor']))
    tris += [t for box in piece.pop('pillars', ()) for t in pillar(box, piece['floor'], top)]  # once a piece

    bm = bmesh.new()
    zf_layer = bm.faces.layers.float.new('zf')
    slots = list(MATS)
    for role, corners, zf in tris:
        face = bm.faces.new([bm.verts.new(p) for p in corners])
        face.material_index = slots.index(role)
        face[zf_layer] = zf
    # Cut into a 10 unit grid (and bands up the walls) so the shading has points to sit on, and the baseboard
    # its own faces.
    if bm.verts:
        lo = [min(v.co[i] for v in bm.verts) for i in range(2)]
        hi = [max(v.co[i] for v in bm.verts) for i in range(2)]
        planes = [((k * GRID, 0, 0), (1, 0, 0)) for k in range(math.floor(lo[0] / GRID) + 1, math.ceil(hi[0] / GRID))]
        planes += [((0, k * GRID, 0), (0, 1, 0)) for k in range(math.floor(lo[1] / GRID) + 1, math.ceil(hi[1] / GRID))]
        planes += [((x, 0, 0), (1, 0, 0)) for x in panel_edges(lo[0], hi[0], 0)]
        planes += [((0, y, 0), (0, 1, 0)) for y in panel_edges(lo[1], hi[1], 1)]
        if not piece['stairs']:
            for zf in sorted({round(f[zf_layer], 2) for f in bm.faces if f.material_index == 0}):
                planes += [((0, 0, zf + BASE), (0, 0, 1)), ((0, 0, zf + 12.0), (0, 0, 1))]
        planes.append(((0, 0, top - 8.0), (0, 0, 1)))
        for co, no in planes:
            bmesh.ops.bisect_plane(bm, geom=bm.verts[:] + bm.edges[:] + bm.faces[:], dist=1e-4, plane_co=co,
                                   plane_no=no)
    for f in bm.faces:
        if f.material_index == 0 and not piece['stairs']:
            z = f.calc_center_median().z
            if f[zf_layer] - 0.5 < z < f[zf_layer] + BASE:
                f.material_index = slots.index('base')
    # One speck far under the floor: a mesh whose points are the temple's (a wall already below the ceiling)
    # would stay the temple's, stone texture and all.
    speck = bm.faces.new([bm.verts.new(p) for p in ((0, 0, -500), (0.01, 0, -500), (0, 0.01, -500))])
    speck.material_index = 0

    uv = bm.loops.layers.uv.new('UVMap')
    col = bm.loops.layers.float_color.new('Color')  # the name the imported materials read
    bm.normal_update()
    for f in bm.faces:
        role = slots[f.material_index]
        n = f.normal
        zf = f[zf_layer]
        for loop in f.loops:
            p = loop.vert.co
            gx, gy, gz = gltf(p)
            if role == 'floor':
                u, v = gx / FLOOR_PERIOD, gz / FLOOR_PERIOD
            elif role == 'ceiling':
                u, v = gx / CEIL_PERIOD, gz / CEIL_PERIOD
            else:
                along = gz if abs(n.x) >= abs(n.y) else gx  # the horizontal axis the wall runs along
                if role == 'base':
                    u, v = along / BASE_PERIOD, (zf + BASE - gy) / BASE
                else:
                    u, v = along / WALL_PERIOD, (CEIL - gy) / WALL_PERIOD
            loop[uv].uv = (u, 1.0 - v)  # Blender's v runs up; the exporter flips it back
            loop[col] = shade(role, p, zf, piece)
    bm.transform(to_world.inverted())

    new = bpy.data.meshes.new(me.name + '_btw')
    bm.to_mesh(new)
    bm.free()
    new.color_attributes.active_color_name = 'Color'
    for poly in new.polygons:
        poly.use_smooth = False
    for role in slots:
        new.materials.append(material(MATS[role]))
    new.update()
    ob.data = new
    return len(new.polygons)


def main():
    args = sys.argv[sys.argv.index('--') + 1:]
    data, mod_dir = args[0], args[1]
    mod_data = os.path.join(mod_dir, 'data')
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(mod_dir))), 'ModManager'))
    import modelkit
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import props

    assets, models = copy_pack(data, mod_data)
    copy_textures(data, mod_data)
    lib = props.library(data, mod_data)
    placed = {}  # piece model: its odd objects [(slot, pose)]
    rel_assets = f'dun/mpd_pack/{NEW_MAP}.mpd.assets'
    temp = os.path.join(bpy.app.tempdir or os.path.dirname(os.path.abspath(__file__)), 'btw_room.glb')
    done, rooms = 0, []
    for name in models:
        # The temple's room pieces: g corridors, h rooms, o stairs/fountain/gates/pillars, u the hidden side.
        # d04mob (the coffin shooter) moves; items and chests aren't the temple's.
        if not name.startswith(('d04g', 'd04h', 'd04o', 'd04u')) or name.endswith(('_a', '_v')):
            continue
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.gltf(filepath=os.path.join(assets, name + '.gltf'))
        bpy.context.view_layer.update()  # world matrices of nested nodes (the gates' doors) are stale until then
        meshes = [ob for ob in bpy.context.scene.objects if ob.type == 'MESH']
        keep = name.startswith(KEEP_LEVELS)
        world = []
        for ob in meshes:
            ob.data.calc_loop_triangles()
            for lt in ob.data.loop_triangles:
                pts = [ob.matrix_world @ ob.data.vertices[i].co for i in lt.vertices]
                world.append([(p.x, p.y, level(p.z, keep)) for p in pts])
        square = square_map(world)
        squared = [[(*square.get((round(x, 2), round(y, 2)), (x, y)), z) for x, y, z in t] for t in world]
        piece = piece_setup(name, squared)
        piece['keep'] = keep
        coll = os.path.join(assets, name.rsplit('_', 1)[0] + '_a.gltf')
        piece['drop'], piece['pillars'] = fittings(squared, collision_walls(coll, keep) if os.path.exists(coll) else [],
                                                   piece['floor'], piece['stairs'])
        fitted = (f', floor {piece["floor"]}, {len(piece["drop"])} fitting face(s) dropped, '
                  f'{len(piece["pillars"])} pillar(s)')
        count = sum(remodel(ob, square, piece) for ob in meshes)
        if not keep and not piece['stairs']:
            floor_slot = list(MATS).index('floor')
            floor = [ob.matrix_world @ poly.center for ob in meshes for poly in ob.data.polygons
                     if poly.material_index == floor_slot and abs((ob.matrix_world @ poly.center).z - piece['floor']) < 1.0]
            items = props.slots(name, piece, lib, floor)
            for slot, prop, pose, mode in items:
                props.add_slot(slot, prop, pose, piece)
            if items:
                placed[name] = [(slot, pose) for slot, _, pose, _ in items]
                fitted += ', objects ' + ' '.join(f'{prop["name"]}/{mode}' for _, prop, _, mode in items)
        bpy.ops.export_scene.gltf(filepath=temp, export_format='GLB', export_yup=True, export_apply=False,
                                  export_texcoords=True, export_normals=True, export_materials='EXPORT',
                                  export_vertex_color='ACTIVE', export_image_format='NONE', export_animations=False, export_skins=False,
                                  export_morph=False, export_extras=False)
        shading_first(temp)
        modelkit.install(mod_data, mod_dir, f'{rel_assets}/{name}.gltf', temp)
        print(f'btw: {name}: {count} faces, {len(square)} point(s) squared' + fitted)
        done += 1
        rooms.append(name.rsplit('_', 1)[0])  # d04g01_0 draws d04g01, whose collision is d04g01_a
    print(f'btw: {done} room pieces remodelled')
    for suffix in ('_a', '_v'):
        square_collision(assets, os.path.join(mod_data, 'dun', 'mpd_pack', NEW_MAP + '.mpd'), rooms, suffix)
    props.write_additions(mod_data, NEW_MAP + '.mpd', assets, placed)


main()
