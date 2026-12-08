"""The Backrooms' odd objects: furniture, doors and the like from the towns' houses, left in the rooms at odd sizes
and odd angles (stood up, giant, sunk into the floor, tipped over, stuck to the ceiling, half inside a wall).
Used by make_rooms.py (in Blender):

  library(data, mod_data)            the objects' meshes, their textures packed into data/textures/backrooms/props.png
  slots(name, piece, lib, floor)     three posed objects for a room piece, picked from its name (the same every build)
  add_slot(name, prop, pose)         the object as a mesh in the open piece (exported into its .mod.gltf)
  write_additions(...)               data/dun/mpd_pack/btw_main.mpd.add.json: each slot added to its piece's model

The game shows at most one of a cell's slots, picked from the level's seed (backrooms.cpp BackroomsCellProps), so a
level keeps its objects. They draw with the mini-map's texture name, which the Backrooms code swaps for the atlas.
Objects have no collision: you walk through them.
"""
import json
import math
import os
import random
import struct
import zlib

import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Vector

# (name, the town interior's published scene, the object in it)
PROPS = [
    ('door', 'e01/in/i01h01/i01h01n.scn.offset_5376.gltf', 'd0'),
    ('bed', 'e01/in/i01h03/i01h03n.scn.offset_5760.gltf', 'kagu3'),
    ('cupboard', 'e01/in/i01h03/i01h03n.scn.offset_5760.gltf', 'naya'),
    ('bunk', 'e01/in/i01h05/i01h05n.scn.offset_4976.gltf', 'obj3'),
    ('table', 'e01/in/i01h07/i01h07.scn.offset_8432.gltf', 'ha04'),
    ('plank_door', 'e02/in/i02h02/i02h02m.scn.offset_4608.gltf', 'doa2'),
    ('fan', 'e02/in/i02h05/i02h05e.scn.offset_5184.gltf', 'hane2'),
    ('red_bed', 'e02/in/i02h07/i02h07n.scn.offset_4976.gltf', 'obj2'),
    ('machine', 'e02/in/i02h10/i02h10e.scn.offset_4800.gltf', 'obj38'),
    ('bin', 'e02/in/i02h10/i02h10e.scn.offset_4800.gltf', 'gomibako'),
    ('radio', 'e03/in/i03h09/i03h09e.scn.offset_5360.gltf', 'obj1216'),
    ('vase', 'e03/in/i03h09/i03h09e.scn.offset_5360.gltf', 'cyl118'),
    ('desk', 'e03/in/i03h10/i03h10e.scn.offset_4816.gltf', 'obj6'),
]
TEXTURE = 'minimap1'   # the name they draw with (backrooms.cpp Role::kProps)
ATLAS, CELL, PAD = 2048, 256, 8  # atlas side, a picture's cell, the edge repeated around it (no bleeding)
V_FIX = 192 / 256      # undoes UvScale's stretch of minimap1's v (see library)
PER_PIECE = 3
PREFIX = 'btwp'        # their objects' names (BackroomsCellProps looks for it)
GLTF = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, -1, 0, 0), (0, 0, 0, 1)))  # Blender (z up) to glTF (y up)
# how a slot stands, and how often: (mode, weight)
MODES = (('stand', 35), ('giant', 15), ('sunk', 12), ('tipped', 13), ('ceiling', 10), ('wall', 15))


def _picture(mat):
    """The image a material draws with, or its flat colour."""
    if mat is not None and mat.use_nodes:
        for node in mat.node_tree.nodes:
            if node.type == 'TEX_IMAGE' and node.image is not None:
                return node.image
        for node in mat.node_tree.nodes:
            if node.type == 'BSDF_PRINCIPLED':
                return tuple(node.inputs['Base Color'].default_value)
    return (0.6, 0.6, 0.6, 1.0)


def library(data, mod_data):
    """[{'name', 'tris': [((3 points), (3 atlas uvs))], 'size'}]: each object at its own origin (centred, standing
    on z 0), Blender units; writes the atlas."""
    atlas = np.full((ATLAS, ATLAS, 4), 0.5, dtype=np.float32)
    cells = {}
    inner = CELL - 2 * PAD
    per_row = ATLAS // CELL

    def cell_of(key, pixels):
        if key not in cells:
            if len(cells) >= per_row * per_row:
                raise RuntimeError('props: the atlas is full')
            col, row = len(cells) % per_row, len(cells) // per_row
            atlas[row * CELL:(row + 1) * CELL, col * CELL:(col + 1) * CELL] = np.pad(
                pixels, ((PAD, PAD), (PAD, PAD), (0, 0)), mode='edge')
            cells[key] = (col, row)
        return cells[key]

    lib = []
    for name, rel, node in PROPS:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.gltf(filepath=os.path.join(data, 'gedit', *rel.split('/')))
        bpy.context.view_layer.update()
        ob = next((o for o in bpy.context.scene.objects if o.type == 'MESH' and o.name.split('.')[0] == node), None)
        if ob is None:
            raise RuntimeError(f'props: {node} not in {rel}')
        me = ob.data
        me.calc_loop_triangles()
        uvs = me.uv_layers.active
        where = []  # per material: (col, row, textured)
        for mat in me.materials:
            pic = _picture(mat)
            if isinstance(pic, tuple):
                where.append((*cell_of(('colour',) + tuple(round(c, 3) for c in pic[:3]),
                                       np.tile(np.array([*pic[:3], 1.0], np.float32), (inner, inner, 1))), False))
            else:
                if pic.name not in cells:
                    small = pic.copy()
                    small.scale(inner, inner)
                    pixels = np.array(small.pixels[:], dtype=np.float32).reshape(inner, inner, 4)
                    bpy.data.images.remove(small)
                else:
                    pixels = None
                where.append((*cell_of(pic.name, pixels), True))
        tris = []
        for lt in me.loop_triangles:
            col, row, textured = where[lt.material_index] if lt.material_index < len(where) else where[0]
            pts = tuple(ob.matrix_world @ me.vertices[i].co for i in lt.vertices)
            tuv = []
            for li in lt.loops:
                u, v = (uvs.data[li].uv if uvs is not None and textured else (0.5, 0.5))
                u, v = min(max(u, 0.0), 1.0), min(max(v, 0.0), 1.0)
                v = (row * CELL + PAD + v * inner) / ATLAS
                # minimap1 is 128x192 but its TEX0 says 256 high, so the game (UvScale) stretches glTF v (1 - v here)
                # by 256/192: hand it 3/4 of that
                tuv.append(((col * CELL + PAD + u * inner) / ATLAS, 1 - V_FIX * (1 - v)))
            tris.append((pts, tuple(tuv)))
        lo = Vector([min(p[i] for t, _ in tris for p in t) for i in range(3)])
        hi = Vector([max(p[i] for t, _ in tris for p in t) for i in range(3)])
        shift = Vector(((lo.x + hi.x) / 2, (lo.y + hi.y) / 2, lo.z))
        tris = [(tuple(p - shift for p in t), uv) for t, uv in tris]
        lib.append({'name': name, 'tris': tris, 'size': tuple(hi - lo)})
        print(f'btw props: {name}: {len(tris)} triangles, {tuple(round(s, 1) for s in hi - lo)}')
    bpy.ops.wm.read_factory_settings(use_empty=True)
    img = bpy.data.images.new('props', ATLAS, ATLAS, alpha=False)
    img.pixels.foreach_set(atlas.ravel())
    out = os.path.join(mod_data, 'textures', 'backrooms', 'props.png')
    img.filepath_raw = out
    img.file_format = 'PNG'
    img.save()
    print(f'btw props: atlas {len(cells)} cell(s) -> {out}')
    return lib


def _posed(prop, turn):
    """The object's points turned (3x3), lowest and highest z."""
    zs = [(turn @ p).z for t, _ in prop['tris'] for p in t]
    return min(zs), max(zs)


def slots(name, piece, lib, floor):
    """PER_PIECE posed objects for the room piece `name`: [(slot name, prop, 4x4 Blender world matrix)].
    floor: points on its floor (Blender world)."""
    rng = random.Random(zlib.crc32(name.encode()))
    spots = [p for p in floor if abs(p.x) < 70 and abs(p.y) < 70]
    if not spots:
        return []
    out = []
    for k in range(PER_PIECE):
        prop = rng.choice(lib)
        mode = rng.choices([m for m, _ in MODES], [w for _, w in MODES])[0]
        if mode == 'wall' and piece['walls'] is None:
            mode = 'stand'
        height = prop['size'][2]
        scale = rng.uniform(0.9, 1.25)
        if mode == 'giant':
            scale = max(1.3, min(rng.uniform(2.0, 3.2), (piece['top'] - 2.0) / max(height, 1.0)))
        tilt = Matrix.Identity(3)
        if mode == 'tipped':
            tilt = Matrix.Rotation(math.radians(rng.choice((90, -90))), 3, 'X')
        elif mode == 'ceiling':
            tilt = Matrix.Rotation(math.pi, 3, 'X')
        turn = Matrix.Rotation(rng.uniform(0, 2 * math.pi), 3, 'Z') @ tilt @ Matrix.Diagonal((scale,) * 3)
        at = rng.choice(spots).copy()
        if mode == 'wall':
            hit = piece['walls'].find_nearest(Vector((at.x, at.y, piece['floor'] + 10.0)))
            if hit[0] is not None:
                at.x, at.y = hit[0].x, hit[0].y  # its middle on the wall: half of it inside
        low, high = _posed(prop, turn)
        if mode == 'ceiling':
            z = piece['top'] - high + 0.15 * (high - low)  # stuck up into the tiles
        else:
            z = piece['floor'] - low
            if mode == 'sunk':
                z -= rng.uniform(0.3, 0.6) * (high - low)
        pose = Matrix.Translation(Vector((at.x, at.y, z))) @ turn.to_4x4()
        out.append((f'{PREFIX}{k}', prop, pose, mode))
    return out


def add_slot(slot, prop, pose, piece):
    """The object as a mesh at its own origin in the open scene, named `slot`, shaded for where `pose` puts it
    (lit from the ceiling, darker low down) in vertex colours like the rooms."""
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new('UVMap')
    col = bm.loops.layers.float_color.new('Color')
    turn = pose.to_3x3()
    for pts, tuv in prop['tris']:
        try:
            face = bm.faces.new([bm.verts.new(p) for p in pts])
        except ValueError:
            continue
        face.normal_update()
        n = (turn @ face.normal).normalized()
        light = 0.62 + 0.38 * max(0.0, n.z) - 0.12 * max(0.0, -n.z)
        for loop, (u, v) in zip(face.loops, tuv):
            z = (pose @ loop.vert.co).z - piece['floor']
            k = light * (0.7 + 0.3 * min(1.0, max(0.0, z / 6.0)))
            loop[uv].uv = (u, v)
            loop[col] = (k, k * 0.97, k * 0.88, 1.0)
    me = bpy.data.meshes.new(slot)
    bm.to_mesh(me)
    bm.free()
    me.color_attributes.active_color_name = 'Color'
    for poly in me.polygons:
        poly.use_smooth = False
    mat = bpy.data.materials.get(TEXTURE) or bpy.data.materials.new(TEXTURE)
    me.materials.append(mat)
    ob = bpy.data.objects.new(slot, me)
    bpy.context.scene.collection.objects.link(ob)
    return ob


def _members(pack_path):
    """{member name: its data's byte offset in the pack} (the engine's Member(): name[64], data offset, size,
    next, each relative to the entry)."""
    with open(pack_path, 'rb') as f:
        b = f.read()
    out, at = {}, 0
    while at + 80 <= len(b) and b[at] != 0:
        name = b[at:at + 64].split(b'\0')[0].decode('ascii', 'replace')
        offset, _, nxt = struct.unpack_from('<III', b, at + 64)
        if nxt == 0:
            break
        out[name.lower()] = at + offset
        at += nxt
    return out


def _copy_and_root(bundle):
    """The piece model's root object's name and the object an added one copies: a model with nothing under it
    (the engine copies what's under it too) whose name flags (after "__") are none or only s, which the added
    object takes on; one without flags if there is one."""
    with open(bundle, encoding='utf-8') as f:
        doc = json.load(f)
    nodes = doc['nodes']
    children = {c for n in nodes for c in n.get('children', [])}
    root = next(i for i in range(len(nodes)) if i not in children)
    best = None
    for n in nodes:
        name = n.get('name', '')
        flags = name.partition('__')[2]
        if 'mesh' in n and not n.get('children') and set(flags.lower()) <= {'s'} and (best is None or '__' in best):
            best = name
    root_matrix = nodes[root].get('matrix')
    plain = (root_matrix is None or root_matrix == [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]) and \
        not any(k in nodes[root] for k in ('translation', 'rotation', 'scale'))
    return nodes[root]['name'], best, plain


def write_additions(mod_data, pack_name, assets, placed):
    """placed: {piece model name: [(slot, pose)]} -> <pack>.add.json beside the pack."""
    pack = os.path.join(mod_data, 'dun', 'mpd_pack', pack_name)
    members = _members(pack)
    objects = []
    for name, items in sorted(placed.items()):
        scene = members.get(f'{name}.mds')
        root, copy, plain = _copy_and_root(os.path.join(assets, name + '.gltf'))
        if scene is None or copy is None or not plain:
            print(f'btw props: {name}: not added (member {scene}, copy {copy}, plain root {plain})')
            continue
        for slot, pose in items:
            m = GLTF @ pose @ GLTF.inverted()
            objects.append({'scene': scene, 'copy': copy, 'name': slot, 'parent': root, 'mesh': slot,
                            'matrix': [round(m[r][c], 5) for c in range(4) for r in range(4)]})
    out = pack + '.add.json'
    with open(out, 'w', encoding='utf-8') as f:
        json.dump({'version': 1, 'objects': objects}, f, indent=1)
    print(f'btw props: {len(objects)} object(s) in {len(placed)} piece(s) -> {out}')
