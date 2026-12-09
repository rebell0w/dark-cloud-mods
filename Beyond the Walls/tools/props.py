"""The Backrooms' odd objects: furniture, doors, barrels, towers and the dungeons' pickups (cheese, bread, a bomb,
a clay figure, swords) from the rest of Dark Cloud, left in the rooms the way Level 0 leaves things: at odd sizes,
half inside walls, sunk into the carpet, stuck to the ceiling, hanging in the air, running up through the tiles,
lined up in rows that shouldn't be there, stacked, or two of them grown into each other.
Used by make_rooms.py (in Blender):

  Atlas()                            the shared picture atlas, data/textures/backrooms/props.png (fixtures.py paints
                                     into it too)
  library(data, atlas)               the objects' meshes, their pictures packed into the atlas
  slots(name, piece, lib, floor)     PER_PIECE posed arrangements for a room piece (the same every build)
  add_slot(slot, parts, piece)       an arrangement as one mesh in the open piece (exported into its .mod.gltf)
  add_mesh(name, faces, materials)   any finished mesh (fixtures.py's too)
  write_additions(...)               data/dun/mpd_pack/btw_main.mpd.add.json: each object added to its piece's model

The game shows a few of a cell's arrangements, picked from the level's seed (backrooms.cpp BackroomsCellProps), so
a level keeps its objects and two cells of the same piece differ. They draw with the mini-map's texture name,
which the Backrooms code swaps for the atlas. Objects have no collision: you walk through them.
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

# name, the published model (under the data folder), its object, the size its longest side gets when it stands
# normally (None: as it is in its town), and its kind (which odd ways it may be left: KINDS)
PROPS = [
    # the towns' houses
    ('door', 'gedit/e01/in/i01h01/i01h01n.scn.offset_5376.gltf', 'd0', None, 'door'),
    ('round_door', 'gedit/e01/in/i01h06/i01h06n.scn.offset_5168.gltf', 'door', None, 'door'),
    ('plank_door', 'gedit/e02/in/i02h02/i02h02m.scn.offset_4608.gltf', 'doa2', None, 'door'),
    ('bed', 'gedit/e01/in/i01h03/i01h03n.scn.offset_5760.gltf', 'kagu3', None, 'furniture'),
    ('cupboard', 'gedit/e01/in/i01h03/i01h03n.scn.offset_5760.gltf', 'naya', None, 'furniture'),
    ('bunk', 'gedit/e01/in/i01h05/i01h05n.scn.offset_4976.gltf', 'obj3', None, 'furniture'),
    ('table', 'gedit/e01/in/i01h07/i01h07.scn.offset_8432.gltf', 'ha04', None, 'furniture'),
    ('wardrobe', 'gedit/e01/in/i01h01/i01h01n.scn.offset_5376.gltf', 'obj68', None, 'furniture'),
    ('fan', 'gedit/e02/in/i02h05/i02h05e.scn.offset_5184.gltf', 'hane2', None, 'furniture'),
    ('ceiling_fan', 'gedit/e03/in/i03h09/i03h09e.scn.offset_5360.gltf', 'hane02', None, 'flat'),
    ('red_bed', 'gedit/e02/in/i02h07/i02h07n.scn.offset_4976.gltf', 'obj2', None, 'furniture'),
    ('cauldron', 'gedit/e02/in/i02h07/i02h07n.scn.offset_4976.gltf', 'obj3', None, 'furniture'),
    ('machine', 'gedit/e02/in/i02h10/i02h10e.scn.offset_4800.gltf', 'obj38', None, 'furniture'),
    ('bin', 'gedit/e02/in/i02h10/i02h10e.scn.offset_4800.gltf', 'gomibako', None, 'furniture'),
    ('gear', 'gedit/e02/in/i02c09/i02c09n.scn.offset_4976.gltf', 'haguruma', None, 'tall'),
    ('radio', 'gedit/e03/in/i03h09/i03h09e.scn.offset_5360.gltf', 'obj1216', None, 'furniture'),
    ('vase', 'gedit/e03/in/i03h09/i03h09e.scn.offset_5360.gltf', 'cyl118', None, 'furniture'),
    ('desk', 'gedit/e03/in/i03h10/i03h10e.scn.offset_4816.gltf', 'obj6', None, 'furniture'),
    ('side_tables', 'gedit/e04/in/i04h03/i04h03n.scn.offset_5744.gltf', 'obj104', None, 'furniture'),
    ('doll', 'gedit/e04/in/i04h06/i04h06m.scn.offset_4784.gltf', 'obj1', 14.0, 'furniture'),
    ('sacks', 'gedit/e01/in/i01h011/i01h011e.scn.offset_4592.gltf', 'obj12', None, 'furniture'),
    # the towns outside
    ('bench', 'gedit/e01/scene.scn.offset_2785440.gltf', 'benchi', None, 'furniture'),
    ('barrels', 'gedit/e01/scene.scn.offset_105488.gltf', 'taru', None, 'furniture'),
    ('crates', 'gedit/e01/scene.scn.offset_827536.gltf', 'hako', None, 'furniture'),
    ('cart', 'gedit/e03/scene.scn.offset_1235840.gltf', 'car2', 40.0, 'furniture'),
    ('chimney', 'gedit/e01/scene.scn.offset_105488.gltf', 'entotu', None, 'tall'),
    ('tower', 'gedit/e03/scene.scn.offset_1031648.gltf', 'entotu__n', 34.0, 'tall'),
    ('totem', 'gedit/e04/scene.scn.offset_203312.gltf', 'totemu', None, 'tall'),
    ('bird_totem', 'gedit/e04/scene.scn.offset_2115040.gltf', 'totemu', None, 'furniture'),
    ('lantern', 'gedit/e01/scene.scn.offset_105488.gltf', 'light1', 9.0, 'item'),
    ('stairs', 'gedit/e01/scene.scn.offset_1249152.gltf', 'kaidan', None, 'stairs'),
    ('water_wheel', 'gedit/e02/scene.scn.offset_2857008.gltf', 'suisya', 44.0, 'tall'),
    # the dungeons' pickups and Toan's swords, far bigger than they should be
    ('clay_figure', 'dun/item/main_data/haniwa.gltf', 'haniwa', 16.0, 'item'),
    ('cheese', 'dun/item/main_data/cheese.gltf', 'cheese', 15.0, 'item'),
    ('bread', 'dun/item/main_data/pan.gltf', 'pan', 16.0, 'item'),
    ('banana', 'dun/item/main_data/banana.gltf', 'revol2', 16.0, 'item'),
    ('drumstick', 'dun/item/main_data/chicken.gltf', 'chicken', 15.0, 'item'),
    ('donut', 'dun/item/main_data/dounut.gltf', 'dounut', 14.0, 'item'),
    ('windup_key', 'dun/item/main_data/orgelnej.gltf', 'orgelnej__m', 16.0, 'item'),
    ('bomb', 'dun/item/main_data/bakudan.gltf', 'bakudan__m', 13.0, 'item'),
    ('magic_lamp', 'dun/item/main_data/mahoranp.gltf', 'mahoranp', 16.0, 'item'),
    ('gourd', 'dun/item/main_data/hyoutan.gltf', 'hyoutan__m', 15.0, 'item'),
    ('save_book', 'dun/item/main_data/savesyo.gltf', 'savesyo', 15.0, 'item'),
    ('carrot', 'dun/item/main_data/ninzin.gltf', 'obj1', 16.0, 'item'),
    ('lollipop', 'dun/item/main_data/candy.gltf', 'candy__m', 15.0, 'item'),
    ('sword', 'dun/item/main_wep/c01w07.gltf', 'c01w07__m', 46.0, 'blade'),
    ('cleaver', 'dun/item/main_wep/c01w01.gltf', 'c01w01__m', 40.0, 'blade'),
    ('cutlass', 'dun/item/main_wep/c01w12.gltf', 'c01w12__m', 44.0, 'blade'),
]
# kind: [(mode, weight)]
KINDS = {
    'furniture': [('stand', 12), ('giant', 11), ('sunk', 10), ('tipped', 9), ('upside', 6), ('ceiling', 8),
                  ('wall', 14), ('float', 7), ('row', 9), ('stack', 6), ('merge', 6), ('tiny', 2)],
    'tall': [('pierce', 40), ('hang', 15), ('sunk', 10), ('tipped', 12), ('wall', 15), ('stand', 8)],
    'flat': [('ceiling', 30), ('wall', 25), ('float', 20), ('stand', 10), ('tipped', 15)],
    'blade': [('impale', 55), ('wall', 25), ('float', 12), ('ceiling', 8)],
    'door': [('stand', 28), ('flush', 25), ('row', 25), ('tipped', 10), ('ceiling', 6), ('float', 6)],
    'item': [('giant', 22), ('sunk', 16), ('wall', 18), ('ceiling', 10), ('float', 14), ('row', 10), ('stack', 6),
             ('merge', 4)],
    'stairs': [('stand', 35), ('pierce', 25), ('hang', 20), ('wall', 20)],
}
# how often each kind is picked for an arrangement
KIND_ODDS = {'furniture': 34, 'item': 24, 'door': 11, 'tall': 10, 'blade': 8, 'stairs': 6, 'flat': 5}
TEXTURE = 'minimap1'    # the name they draw with (backrooms.cpp Role::kProps)
ATLAS, CELL, PAD = 4096, 256, 8  # atlas side, a picture's cell, the edge repeated around it (no bleeding)
V_FIX = 192 / 256       # undoes UvScale's stretch of minimap1's v (see Atlas.uv)
PER_PIECE = 8
PREFIX = 'btwp'         # the arrangements' object names (BackroomsCellProps picks among them)
EDGE = 74.0             # how far from a piece's centre an object may reach (its cell's walls are at about 81)
GLTF = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, -1, 0, 0), (0, 0, 0, 1)))  # Blender (z up) to glTF (y up)


class Atlas:
    """The pictures the props and fixtures draw with: CELL square cells in one ATLAS square, each picture inset by
    PAD with its edge repeated (mipmaps and filtering never reach a neighbour). Pixels are sRGB 0..1, row 0 at
    the bottom (Blender's order)."""

    def __init__(self):
        self.pixels = np.full((ATLAS, ATLAS, 4), 0.5, dtype=np.float32)
        self.cells = {}
        self.inner = CELL - 2 * PAD

    def has(self, key):
        return key in self.cells

    def put(self, key, pixels):
        """Stores `pixels` (inner x inner x 3 or 4, row 0 at the bottom) as `key` once; returns its cell."""
        if key not in self.cells:
            per_row = ATLAS // CELL
            if len(self.cells) >= per_row * per_row:
                raise RuntimeError('props: the atlas is full')
            pixels = np.asarray(pixels, dtype=np.float32)
            if pixels.shape[2] == 3:
                pixels = np.concatenate([pixels, np.ones(pixels.shape[:2] + (1,), np.float32)], axis=2)
            col, row = len(self.cells) % per_row, len(self.cells) // per_row
            self.pixels[row * CELL:(row + 1) * CELL, col * CELL:(col + 1) * CELL] = np.pad(
                np.clip(pixels, 0.0, 1.0), ((PAD, PAD), (PAD, PAD), (0, 0)), mode='edge')
            self.cells[key] = (col, row)
        return self.cells[key]

    def colour(self, rgb):
        """A flat colour's cell key."""
        key = ('colour',) + tuple(round(c, 3) for c in rgb[:3])
        self.put(key, np.tile(np.array([*rgb[:3], 1.0], np.float32), (self.inner, self.inner, 1)))
        return key

    def uv(self, key, u, v):
        """Where (u, v) of `key`'s picture (0..1, v up) is, as the glTF UV the game reads."""
        col, row = self.cells[key]
        u, v = min(max(u, 0.0), 1.0), min(max(v, 0.0), 1.0)
        av = (row * CELL + PAD + v * self.inner) / ATLAS
        # glTF v runs down from the top (1 - av). minimap1 is 128x192 but its TEX0 says 256 high, so the game
        # (visualvu1.cpp UvScale) multiplies glTF v by 256/192: hand it 3/4 of what it should sample
        return (col * CELL + PAD + u * self.inner) / ATLAS, V_FIX * (1 - av)

    def save(self, mod_data):
        img = bpy.data.images.new('props', ATLAS, ATLAS, alpha=False)
        img.pixels.foreach_set(self.pixels.ravel())
        out = os.path.join(mod_data, 'textures', 'backrooms', 'props.png')
        img.filepath_raw = out
        img.file_format = 'PNG'
        img.save()
        bpy.data.images.remove(img)
        print(f'btw props: atlas {len(self.cells)} cell(s) -> {out}')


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


def library(data, atlas):
    """[{'name', 'kind', 'tris': [((3 points), (3 glTF uvs))], 'size', 'base'}]: each object at its own origin
    (centred, standing on z 0), Blender units; base: the scale it stands at normally."""
    lib = []
    for name, rel, node, size, kind in PROPS:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.gltf(filepath=os.path.join(data, *rel.split('/')))
        bpy.context.view_layer.update()
        ob = next((o for o in bpy.context.scene.objects if o.type == 'MESH' and o.name.split('.')[0] == node), None)
        if ob is None:
            raise RuntimeError(f'props: {node} not in {rel}')
        me = ob.data
        me.calc_loop_triangles()
        uvs = me.uv_layers.active
        where = []  # per material: (cell key, textured)
        for mat in me.materials:
            pic = _picture(mat)
            if isinstance(pic, tuple):
                where.append((atlas.colour(pic), False))
            else:
                key = ('picture', pic.name)
                if not atlas.has(key):
                    small = pic.copy()
                    small.scale(atlas.inner, atlas.inner)
                    atlas.put(key, np.array(small.pixels[:], dtype=np.float32).reshape(atlas.inner, atlas.inner, 4))
                    bpy.data.images.remove(small)
                where.append((key, True))
        if not where:
            where.append((atlas.colour((0.6, 0.6, 0.6)), False))
        tris = []
        for lt in me.loop_triangles:
            key, textured = where[lt.material_index] if lt.material_index < len(where) else where[0]
            pts = tuple(ob.matrix_world @ me.vertices[i].co for i in lt.vertices)
            tuv = tuple(atlas.uv(key, *(uvs.data[li].uv if uvs is not None and textured else (0.5, 0.5)))
                        for li in lt.loops)
            tris.append((pts, tuv))
        lo = Vector([min(p[i] for t, _ in tris for p in t) for i in range(3)])
        hi = Vector([max(p[i] for t, _ in tris for p in t) for i in range(3)])
        shift = Vector(((lo.x + hi.x) / 2, (lo.y + hi.y) / 2, lo.z))
        tris = [(tuple(p - shift for p in t), uv) for t, uv in tris]
        dims = hi - lo
        base = size / max(dims) if size else 1.0
        lib.append({'name': name, 'kind': kind, 'tris': tris, 'size': tuple(dims), 'base': base})
        print(f'btw props: {name}: {len(tris)} triangles, {tuple(round(s, 1) for s in dims)} x {base:.2f}')
    bpy.ops.wm.read_factory_settings(use_empty=True)
    return lib


def _bounds(prop, turn):
    """The object's box once turned (3x3): (low corner, high corner)."""
    pts = [turn @ p for t, _ in prop['tris'] for p in t]
    return (Vector([min(p[i] for p in pts) for i in range(3)]), Vector([max(p[i] for p in pts) for i in range(3)]))


def _long_axis(prop):
    """The object's longest side's axis (a unit Vector in its own space)."""
    s = prop['size']
    i = max(range(3), key=lambda k: s[k])
    return Vector([1.0 if k == i else 0.0 for k in range(3)])


def wall_at(piece, at, z, reach=45.0):
    """The nearest wall to `at` at height z: (point, inward horizontal normal, distance) or None."""
    walls = piece['walls']
    if walls is None:
        return None
    hit = walls.find_nearest(Vector((at.x, at.y, z)), reach)
    if hit[0] is None:
        return None
    toward = Vector((at.x - hit[0].x, at.y - hit[0].y, 0.0))
    n = Vector((hit[1].x, hit[1].y, 0.0))  # the wall face's own normal, turned to face `at`
    if n.length < 0.5:
        n = toward
    elif toward.length > 1e-3 and n.dot(toward) < 0:
        n = -n
    if n.length < 1e-3:
        return None
    return hit[0], n.normalized(), hit[3]


def _inside(points, reach=EDGE):
    return all(abs(p.x) <= reach and abs(p.y) <= reach for p in points)


class _Poser:
    """One piece's arrangements: picks spots apart from the ones already used."""

    def __init__(self, piece, floor, rng):
        self.piece, self.rng = piece, rng
        self.spots = [p for p in floor if abs(p.x) < 68 and abs(p.y) < 68]
        self.used = []
        self.top = piece['top']
        self.zf = piece['floor']

    def spot(self, near_wall=None):
        """A floor point far from the ones used (near_wall True: within 30 of a wall; False: away from walls)."""
        best, best_d = None, -1.0
        for _ in range(24):
            p = self.rng.choice(self.spots).copy()
            if near_wall is not None:
                w = wall_at(self.piece, p, self.zf + 10.0)
                d = w[2] if w else 99.0
                if near_wall != (d < 30.0):
                    continue
            d = min(((p - u).length for u in self.used), default=99.0)
            if d > best_d:
                best, best_d = p, d
            if d > 40.0:
                break
        if best is None:
            best = self.rng.choice(self.spots).copy()
        self.used.append(best)
        return best

    def stand(self, prop, turn, at, sink=0.0):
        """turn (3x3) placed with its lowest point `sink` (of its height) below the floor at `at`."""
        lo, hi = _bounds(prop, turn)
        z = self.zf - lo.z - sink * (hi.z - lo.z)
        return Matrix.Translation(Vector((at.x, at.y, z))) @ turn.to_4x4()

    def fits(self, prop, pose):
        """Whether the posed object stays inside the piece."""
        return _inside([pose @ p for t, _ in prop['tris'][::3] for p in t])


def _scale_to(prop, turn, height=None, across=None):
    """A uniform scale giving the turned object `height` (or at most `across` horizontally)."""
    lo, hi = _bounds(prop, turn)
    k = []
    if height is not None:
        k.append(height / max(hi.z - lo.z, 0.5))
    if across is not None:
        k.append(across / max(hi.x - lo.x, hi.y - lo.y, 0.5))
    return min(k)


def _yaw(rng):
    return Matrix.Rotation(rng.uniform(0, 2 * math.pi), 3, 'Z')


def _arrange(mode, prop, lib, poser, rng):
    """[(prop, 4x4 pose)] for one arrangement, or None when it doesn't fit."""
    top, zf = poser.top, poser.zf
    room = top - zf
    s0 = prop['base']
    jitter = rng.uniform(0.9, 1.25)
    S = lambda k: Matrix.Diagonal((k, k, k))
    if mode in ('stand', 'sunk', 'tipped', 'upside', 'tiny'):
        tilt = Matrix.Identity(3)
        if mode == 'tipped':
            tilt = Matrix.Rotation(math.radians(rng.choice((90, -90))), 3, rng.choice('XY'))
        elif mode == 'upside':
            tilt = Matrix.Rotation(math.pi, 3, 'X')
        turn = _yaw(rng) @ tilt @ S(s0 * (0.35 if mode == 'tiny' else jitter))
        lo, hi = _bounds(prop, turn)
        if hi.z - lo.z > room - 2.0:  # too tall to stand: as tall as the room allows
            turn = turn @ S((room - 2.0) / (hi.z - lo.z))
        at = poser.spot(near_wall=True if mode == 'tiny' else None)
        return [(prop, poser.stand(prop, turn, at, rng.uniform(0.3, 0.6) if mode == 'sunk' else 0.0))]
    if mode == 'giant':
        turn = _yaw(rng)
        k = min(_scale_to(prop, turn, height=room * rng.uniform(0.55, 0.85)), _scale_to(prop, turn, across=62.0))
        return [(prop, poser.stand(prop, turn @ S(k), poser.spot(near_wall=True), rng.uniform(0.0, 0.25)))]
    if mode == 'pierce':  # stands on the floor and runs up through the ceiling tiles
        turn = _yaw(rng)
        k = min(_scale_to(prop, turn, height=room * rng.uniform(1.15, 1.6)), _scale_to(prop, turn, across=44.0))
        turn = turn @ S(k)
        lo, hi = _bounds(prop, turn)
        if hi.z - lo.z < room + 3.0:
            return None  # too squat to reach the ceiling at that width
        return [(prop, poser.stand(prop, turn, poser.spot(near_wall=True), rng.uniform(0.0, 0.15)))]
    if mode == 'hang':  # upside down, coming down out of the ceiling, its end hanging over the carpet
        turn = _yaw(rng) @ Matrix.Rotation(math.pi, 3, 'X')
        k = min(_scale_to(prop, turn, height=room * rng.uniform(0.9, 1.3)), _scale_to(prop, turn, across=44.0))
        turn = turn @ S(k)
        lo, hi = _bounds(prop, turn)
        at = poser.spot()
        z = zf + rng.uniform(8.0, 26.0) - lo.z
        if z + hi.z < top + 2.0:
            return None
        return [(prop, Matrix.Translation(Vector((at.x, at.y, z))) @ turn.to_4x4())]
    if mode == 'ceiling':  # upside down, stuck up into the tiles
        turn = _yaw(rng) @ Matrix.Rotation(math.pi, 3, 'X') @ S(s0 * jitter)
        lo, hi = _bounds(prop, turn)
        at = poser.spot()
        z = top - hi.z + rng.uniform(0.1, 0.3) * (hi.z - lo.z)
        return [(prop, Matrix.Translation(Vector((at.x, at.y, z))) @ turn.to_4x4())]
    if mode == 'float':
        axis = Vector((rng.uniform(-1, 1), rng.uniform(-1, 1), rng.uniform(-0.3, 0.3)))
        tilt = Matrix.Rotation(math.radians(rng.uniform(10, 35)), 3, axis.normalized() if axis.length > 0.1 else 'X')
        turn = _yaw(rng) @ tilt @ S(s0 * jitter)
        lo, hi = _bounds(prop, turn)
        at = poser.spot()
        z = zf + rng.uniform(14.0, max(15.0, room - 22.0)) - (lo.z + hi.z) / 2
        if z + hi.z > top - 2.0 or z + lo.z < zf + 4.0:
            return None
        return [(prop, Matrix.Translation(Vector((at.x, at.y, z))) @ turn.to_4x4())]
    if mode in ('wall', 'flush'):
        at = poser.spot(near_wall=True)
        wall = wall_at(poser.piece, at, zf + 12.0)
        if wall is None:
            return None
        point, n, _ = wall
        if mode == 'flush':
            # its thin side along the wall's normal, set into the wall a quarter of its depth out
            thin = min(range(2), key=lambda i: prop['size'][i])
            face = math.atan2(n.y, n.x) - (0.0 if thin == 0 else math.pi / 2)
            turn = Matrix.Rotation(face, 3, 'Z') @ S(s0)
            lo, hi = _bounds(prop, turn)
            depth = abs((hi - lo).dot(n))
            return [(prop, poser.stand(prop, turn, point + n * (0.25 * depth)))]
        tilt = Matrix.Rotation(math.radians(rng.choice((0, 0, 90, -90, 180))), 3, 'X')
        turn = _yaw(rng) @ tilt @ S(s0 * jitter)
        lo, hi = _bounds(prop, turn)
        if hi.z - lo.z > room - 2.0:
            turn = turn @ S((room - 2.0) / (hi.z - lo.z))
        return [(prop, poser.stand(prop, turn, point.copy(), rng.uniform(0.0, 0.2)))]
    if mode == 'impale':  # driven into the floor (or a wall) at an angle, a third of it gone
        long = _long_axis(prop)
        at = poser.spot()
        wall = wall_at(poser.piece, at, zf + 25.0) if rng.random() < 0.35 else None
        if wall is not None:
            point, n, _ = wall
            d = (-n + Vector((0, 0, rng.uniform(-0.5, 0.2)))).normalized()
            tip = Vector((point.x, point.y, zf + rng.uniform(16.0, room - 14.0)))
        else:
            a = math.radians(rng.uniform(15, 50))
            yaw = rng.uniform(0, 2 * math.pi)
            d = Vector((math.sin(a) * math.cos(yaw), math.sin(a) * math.sin(yaw), -math.cos(a)))
            tip = Vector((at.x, at.y, zf))
        k = s0 * rng.uniform(0.85, 1.25)
        aim = long.rotation_difference(d).to_matrix()  # its long axis along the push
        spin = Matrix.Rotation(rng.uniform(0, 2 * math.pi), 3, d)
        turn = spin @ aim @ S(k)
        length = max(prop['size']) * k
        # its middle a sixth of its length out of the surface: a third of it buried
        centre = tip - d * (length * rng.uniform(0.12, 0.22))
        return [(prop, Matrix.Translation(centre) @ turn.to_4x4() @ Matrix.Translation(
            -Vector((0, 0, prop['size'][2] / 2))))]
    if mode == 'row':  # the same object again and again in a dead straight line, all facing the same way
        turn = _yaw(rng) @ S(s0 * rng.uniform(0.9, 1.15))
        lo, hi = _bounds(prop, turn)
        if hi.z - lo.z > room - 2.0:
            return None
        start = poser.spot(near_wall=True)
        wall = wall_at(poser.piece, start, zf + 10.0)
        along = Vector((-wall[1].y, wall[1].x, 0.0)) if wall else Vector((1.0, 0.0, 0.0))
        if wall:
            start = wall[0] + wall[1] * (max(hi.x - lo.x, hi.y - lo.y) / 2 + rng.uniform(2.0, 10.0))
        step = max(hi.x - lo.x, hi.y - lo.y) * rng.uniform(1.15, 1.6)
        out = []
        for i in range(-4, 5):
            pose = poser.stand(prop, turn, start + along * (i * step))
            if poser.fits(prop, pose):
                out.append((prop, pose))
        return out if len(out) >= 3 else None
    if mode == 'stack':  # piled up crooked, the top one into the ceiling
        at = poser.spot()
        out, z = [], zf
        for i in range(rng.randint(3, 6)):
            tilt = Matrix.Rotation(math.radians(rng.uniform(-9, 9)), 3, rng.choice('XY'))
            turn = _yaw(rng) @ tilt @ S(s0 * rng.uniform(0.85, 1.1))
            lo, hi = _bounds(prop, turn)
            off = Vector((rng.uniform(-0.12, 0.12) * (hi.x - lo.x), rng.uniform(-0.12, 0.12) * (hi.y - lo.y), 0.0))
            out.append((prop, Matrix.Translation(Vector((at.x + off.x, at.y + off.y, z - lo.z))) @ turn.to_4x4()))
            z += (hi.z - lo.z) * 0.93
            if z > top:
                break
        return out if len(out) >= 3 else None
    if mode == 'merge':  # two things grown into each other
        other = rng.choice([p for p in lib if p is not prop and p['kind'] in ('furniture', 'item', 'door')])
        at = poser.spot()
        out = []
        for i, p in enumerate((prop, other)):
            tilt = Matrix.Rotation(math.radians(rng.uniform(20, 70) if i else 0.0), 3, rng.choice('XY'))
            turn = _yaw(rng) @ tilt @ S(p['base'] * rng.uniform(0.9, 1.3))
            lo, hi = _bounds(p, turn)
            if hi.z - lo.z > room - 2.0:
                turn = turn @ S((room - 2.0) / (hi.z - lo.z))
            out.append((p, poser.stand(p, turn, at, rng.uniform(0.0, 0.3) if i else 0.0)))
        return out
    raise ValueError(mode)


def slots(name, piece, lib, floor):
    """PER_PIECE arrangements for the room piece `name`: [(slot name, [(prop, 4x4 Blender world pose)], what)].
    floor: points on its floor (Blender world)."""
    rng = random.Random(zlib.crc32(name.encode()))
    poser = _Poser(piece, floor, rng)
    if not poser.spots:
        return []
    kinds = {}
    for p in lib:
        kinds.setdefault(p['kind'], []).append(p)
    out = []
    for k in range(PER_PIECE * 4):
        if len(out) >= PER_PIECE:
            break
        kind = rng.choices(list(KIND_ODDS), list(KIND_ODDS.values()))[0]
        prop = rng.choice(kinds[kind])
        modes = KINDS[prop['kind']]
        mode = rng.choices([m for m, _ in modes], [w for _, w in modes])[0]
        if mode in ('wall', 'flush', 'row') and piece['walls'] is None:
            mode = 'stand'
        parts = _arrange(mode, prop, lib, poser, rng)
        if not parts or not all(poser.fits(p, pose) for p, pose in parts):
            continue
        out.append((f'{PREFIX}{len(out)}', parts, f'{prop["name"]}/{mode}'))
    return out


def add_mesh(name, faces, materials):
    """A mesh object named `name` at its own origin in the open scene. faces: [(points, glTF uvs, colours,
    material index)]; materials: material names."""
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new('UVMap')
    col = bm.loops.layers.float_color.new('Color')
    for pts, tuv, cols, m in faces:
        try:
            face = bm.faces.new([bm.verts.new(p) for p in pts])
        except ValueError:
            continue
        face.material_index = m
        for loop, (u, v), c in zip(face.loops, tuv, cols):
            loop[uv].uv = (u, 1.0 - v)  # Blender's v runs up; the exporter flips it back
            loop[col] = c
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    me.color_attributes.active_color_name = 'Color'
    for poly in me.polygons:
        poly.use_smooth = False
    for m in materials:
        me.materials.append(bpy.data.materials.get(m) or bpy.data.materials.new(m))
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    return ob


def lit(n, z, piece, near=0.0):
    """The baked light on a surface facing n at height z: from the ceiling, darker low down, where it meets the
    ceiling, and where it is tucked against something (near: 0..1)."""
    zf, top = piece['floor'], piece['top']
    k = 0.6 + 0.36 * max(0.0, n.z) - 0.14 * max(0.0, -n.z) + 0.06 * abs(n.x)
    k *= 0.7 + 0.3 * min(1.0, max(0.0, (z - zf) / 6.0))
    k *= 1.0 - 0.25 * math.exp(-max(top - z, 0.0) / 3.0)
    k *= 1.0 - 0.3 * near
    return (k, k * 0.97, k * 0.88, 1.0)


def add_slot(slot, parts, piece):
    """The arrangement's objects as one mesh named `slot` at the first one's place; returns that pose."""
    anchor = parts[0][1]
    inv = anchor.inverted()
    faces = []
    for prop, pose in parts:
        local = inv @ pose
        for pts, tuv in prop['tris']:
            a, b, c = (pose @ p for p in pts)
            n = (b - a).cross(c - a)
            if n.length < 1e-9:
                continue
            n.normalize()
            faces.append(([local @ p for p in pts], tuv, [lit(n, (pose @ p).z, piece) for p in pts], 0))
    add_mesh(slot, faces, [TEXTURE])
    return anchor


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
    """placed: {piece model name: [(object name, pose)]} -> <pack>.add.json beside the pack."""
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
