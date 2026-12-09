"""The Backrooms' treasure boxes as wooden shipping crates.

    blender -b --factory-startup -P make_crate.py -- <mod folder> [preview folder]

The map pack btw_main.mpd holds the dungeon's box models: iboxs_0 / iboxs_t (the small box and its lid) and
ibox_0 / ibox_t (the large one). Each gets a replacement (<name>.mod.gltf beside the pack's glTF, node and material
named as the game's: the object's own name, d01t05): a crate of nailed pine planks with corner battens, rails and
braces, stencilled lettering, a straw bed inside, and a lid of planks on two cleats. A detailed copy (bevels, nails,
lettering, a shipping label) is baked in Cycles onto the game copy: wood grain, wear, grime and the light of a soft
sky into one picture, data/textures/backrooms/crate.png, which backrooms.cpp draws in place of d01t05 (the boxes'
texture; nothing else in the Backrooms uses it: make_rooms.py remodels the one temple piece that did).

Units are the game's: the small box is 8 wide and 6 deep, the large 16 by 10; a box stands on y 0 with its front
toward +z, and its lid hinges at the back edge (the lid's own origin; the game puts it at box + (0, lid height,
-depth/2) and tilts it about x). backrooms.cpp BackroomsBoxLid gives the game the crates' heights (BODY_H below).
Built here z-up with the front toward -y, turned to the game's axes when written.
"""
import math
import os
import random
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

SIZE = 2048
# name: (width, depth, body height, lid thickness, plank thickness, batten width, batten thickness, plank rows)
CRATES = {
    'iboxs': (8.0, 6.0, 5.0, 0.7, 0.28, 0.8, 0.22, 3),
    'ibox': (16.0, 10.0, 9.0, 1.0, 0.36, 1.15, 0.3, 5),
}
# where each crate is built for the bake (apart, so they don't shade each other); taken off when written
SPOTS = {'iboxs': Vector((-14, 0, 0)), 'ibox': Vector((10, 0, 0))}
LID_LIFT = 4.0  # the lid floats this far above its box in the bake, closed
GAP = 0.06      # between planks

HIGH, LOW = [], {}
TAGS = random.Random(11)  # detailed pieces; game pieces by game object name


# ============ materials ============
class M:
    def __init__(self, name):
        self.m = bpy.data.materials.new(name)
        self.nt = self.m.node_tree
        self.bsdf = self.nt.nodes['Principled BSDF']

    def n(self, kind, **inputs):
        node = self.nt.nodes.new(kind)
        for k, v in inputs.items():
            if hasattr(node, k) and not k[0].isupper():
                setattr(node, k, v)
            else:
                node.inputs[k].default_value = v
        return node

    def l(self, a, b):
        self.nt.links.new(a, b)

    def coords(self, scale):
        """Each piece's own (unscaled) coordinates, kept on its points (tag) so they survive the join."""
        at = self.n('ShaderNodeAttribute', attribute_name='loc')
        mp = self.n('ShaderNodeMapping')
        mp.inputs['Scale'].default_value = scale
        self.l(at.outputs['Vector'], mp.inputs['Vector'])
        return mp.outputs['Vector']

    def noise(self, scale, detail, vec, rough=0.6, distortion=0.0):
        nz = self.n('ShaderNodeTexNoise')
        nz.inputs['Scale'].default_value = scale
        nz.inputs['Detail'].default_value = detail
        nz.inputs['Roughness'].default_value = rough
        nz.inputs['Distortion'].default_value = distortion
        self.l(vec, nz.inputs['Vector'])
        return nz.outputs['Fac']

    def ramp(self, fac, stops):
        r = self.n('ShaderNodeValToRGB')
        els = r.color_ramp.elements
        while len(els) < len(stops):
            els.new(0.5)
        for el, (pos, col) in zip(els, stops):
            el.position = pos
            el.color = col
        self.l(fac, r.inputs['Fac'])
        return r.outputs['Color']

    def mix(self, fac, a, b, kind='MIX'):
        mx = self.n('ShaderNodeMix', data_type='RGBA', blend_type=kind)
        for sock, v in (('Factor', fac), ('A', a), ('B', b)):
            if isinstance(v, (tuple, float, int)):
                mx.inputs[sock].default_value = v
            else:
                self.l(v, mx.inputs[sock])
        return mx.outputs['Result']

    def math(self, op, a, b=None):
        node = self.n('ShaderNodeMath', operation=op)
        for i, v in enumerate((a, b)):
            if v is None:
                continue
            if isinstance(v, (float, int)):
                node.inputs[i].default_value = v
            else:
                self.l(v, node.inputs[i])
        return node.outputs['Value']

    def bump(self, height, strength, dist=0.02, normal=None):
        b = self.n('ShaderNodeBump')
        b.inputs['Strength'].default_value = strength
        b.inputs['Distance'].default_value = dist
        self.l(height, b.inputs['Height'])
        if normal is not None:
            self.l(normal, b.inputs['Normal'])
        return b.outputs['Normal']

    def ao(self, dist):
        a = self.n('ShaderNodeAmbientOcclusion', samples=16)
        a.inputs['Distance'].default_value = dist
        return a.outputs['AO']

    def grime(self, col, amount=1.0):
        """Cavities and the lower boards darken: damp carpet, dust, years in a corridor."""
        cav = self.ramp(self.ao(0.35), [(0.2, (0.42, 0.36, 0.28, 1)), (0.85, (1, 1, 1, 1))])
        col = self.mix(amount, col, cav, 'MULTIPLY')
        geo = self.n('ShaderNodeNewGeometry')
        sep = self.n('ShaderNodeSeparateXYZ')
        self.l(geo.outputs['Position'], sep.inputs['Vector'])
        low = self.ramp(self.math('DIVIDE', sep.outputs['Z'], 3.0), [(0.0, (0.62, 0.55, 0.42, 1)), (1.0, (1, 1, 1, 1))])
        blotch = self.noise(0.9, 6, self.coords((1, 1, 1)))
        stain = self.ramp(blotch, [(0.45, (1, 1, 1, 1)), (0.7, (0.74, 0.66, 0.5, 1))])
        col = self.mix(amount, col, low, 'MULTIPLY')
        return self.mix(amount * 0.8, col, stain, 'MULTIPLY')


def wood_color(m, base=(0.66, 0.52, 0.34, 1), dark=(0.40, 0.28, 0.16, 1)):
    """Pine along each piece's own x: long streaks of grain, a few knots, each board its own shade."""
    vec = m.coords((0.22, 5.5, 5.5))   # stretched along the board
    warp = m.noise(1.3, 3, m.coords((0.5, 1, 1)))
    grain = m.noise(2.2, 10, vec, 0.62, 1.4)
    fine = m.noise(9.0, 6, m.coords((0.15, 30, 30)), 0.5)
    g = m.math('ADD', m.math('MULTIPLY', grain, 0.75), m.math('MULTIPLY', fine, 0.25))
    g = m.math('ADD', g, m.math('MULTIPLY', warp, 0.15))
    col = m.ramp(g, [(0.38, base), (0.52, (base[0] * 0.86, base[1] * 0.83, base[2] * 0.78, 1)), (0.66, dark)])
    # knots: a rare dark ring
    vor = m.n('ShaderNodeTexVoronoi')
    vor.inputs['Scale'].default_value = 0.55
    m.l(m.coords((0.6, 1.6, 1.6)), vor.inputs['Vector'])
    knot = m.ramp(vor.outputs['Distance'], [(0.035, (0.22, 0.13, 0.06, 1)), (0.09, (0.5, 0.36, 0.22, 1)),
                                            (0.13, (1, 1, 1, 1))])
    col = m.mix(1.0, col, knot, 'MULTIPLY')
    # each board a little lighter or darker, greyer or redder
    info = m.n('ShaderNodeAttribute', attribute_name='rnd')
    tint = m.ramp(info.outputs['Fac'], [(0.0, (0.80, 0.80, 0.82, 1)), (0.5, (1.0, 0.97, 0.92, 1)),
                                           (1.0, (1.08, 0.98, 0.86, 1))])
    col = m.mix(1.0, col, tint, 'MULTIPLY')
    # sun-bleached grey where the weather got at it
    weather = m.noise(1.4, 5, m.coords((1, 1, 1)))
    col = m.mix(m.ramp(weather, [(0.5, (0, 0, 0, 1)), (0.75, (0.45, 0.45, 0.45, 1))]), col, (0.58, 0.55, 0.5, 1))
    return col, g


def wood(name, base=(0.66, 0.52, 0.34, 1), dark=(0.40, 0.28, 0.16, 1)):
    m = M(name)
    col, g = wood_color(m, base, dark)
    m.l(m.grime(col), m.bsdf.inputs['Base Color'])
    m.bsdf.inputs['Roughness'].default_value = 0.85
    dents = m.noise(14, 4, m.coords((1, 1, 1)))
    m.l(m.bump(dents, 0.15, 0.01, m.bump(g, 0.35, 0.02)), m.bsdf.inputs['Normal'])
    return m.m


def stencil(name, paint):
    """Spray paint through a stencil, worn: patchy where it ran thin, the grain showing through."""
    m = M(name)
    col, g = wood_color(m)
    wear = m.noise(3.5, 8, m.coords((1, 1, 1)), 0.7)
    speck = m.noise(40, 3, m.coords((1, 1, 1)))
    cover = m.math('ADD', wear, m.math('MULTIPLY', speck, 0.35))
    fac = m.ramp(cover, [(0.48, (0.25, 0.25, 0.25, 1)), (0.62, (0.95, 0.95, 0.95, 1))])
    bw =m.n('ShaderNodeRGBToBW')
    m.l(fac, bw.inputs['Color'])
    painted = m.mix(bw.outputs['Val'], col, paint)
    m.l(m.grime(painted), m.bsdf.inputs['Base Color'])
    m.bsdf.inputs['Roughness'].default_value = 0.8
    return m.m


def metal(name):
    m = M(name)
    rust = m.noise(18, 6, m.coords((1, 1, 1)))
    col = m.ramp(rust, [(0.4, (0.16, 0.15, 0.14, 1)), (0.62, (0.36, 0.17, 0.07, 1))])
    m.l(col, m.bsdf.inputs['Base Color'])
    m.bsdf.inputs['Roughness'].default_value = 0.6
    return m.m


def straw(name):
    m = M(name)
    strands = m.noise(6, 8, m.coords((1, 22, 1)), 0.7, 2.5)
    col = m.ramp(strands, [(0.3, (0.34, 0.24, 0.11, 1)), (0.5, (0.66, 0.53, 0.28, 1)), (0.7, (0.82, 0.7, 0.42, 1))])
    m.l(m.grime(col, 0.7), m.bsdf.inputs['Base Color'])
    m.bsdf.inputs['Roughness'].default_value = 0.9
    m.l(m.bump(strands, 0.6, 0.03), m.bsdf.inputs['Normal'])
    return m.m


def paper(name):
    m = M(name)
    blot = m.noise(4, 6, m.coords((1, 1, 1)))
    col = m.ramp(blot, [(0.35, (0.84, 0.81, 0.72, 1)), (0.7, (0.66, 0.58, 0.42, 1))])
    m.l(col, m.bsdf.inputs['Base Color'])
    m.bsdf.inputs['Roughness'].default_value = 0.9
    return m.m


def flat(name, rgb):
    m = M(name)
    m.bsdf.inputs['Base Color'].default_value = (*rgb, 1)
    m.bsdf.inputs['Roughness'].default_value = 0.85
    return m.m


# ============ geometry ============
def box_mesh(name, size, bevel):
    """A box centred on its origin, bevelled (one segment) so its edges catch the light."""
    me = bpy.data.meshes.new(name)
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts:
        v.co = Vector((v.co.x * size[0], v.co.y * size[1], v.co.z * size[2]))
    if bevel > 0:
        bmesh.ops.bevel(bm, geom=list(bm.edges), offset=min(bevel, min(size) * 0.3), segments=1, affect='EDGES',
                        profile=0.5)
    bm.to_mesh(me)
    bm.free()
    return me


def place(name, me, loc, rot, mat, game=None, detail=True):
    """An object of the detailed crate; with game, a copy goes into that game object too."""
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    ob.location = loc
    ob.rotation_euler = rot
    me.materials.append(mat)
    if detail:
        tag(ob, TAGS.random())
        HIGH.append(ob)
    if game is not None:
        low = ob.copy()
        low.data = me.copy()
        bpy.context.scene.collection.objects.link(low)
        LOW.setdefault(game, []).append(low)
    return ob


def tag(ob, rnd):
    """Store the piece's own coordinates and a random shade on its points: the detailed pieces are joined into one
    mesh before the bake (baking from hundreds of objects is very slow), and the materials read these instead of
    object coordinates and Object Info's random."""
    me = ob.data
    loc = me.attributes.new('loc', 'FLOAT_VECTOR', 'POINT')
    loc.data.foreach_set('vector', [c for v in me.vertices for c in v.co])
    r = me.attributes.new('rnd', 'FLOAT', 'POINT')
    r.data.foreach_set('value', [rnd] * len(me.vertices))


FACES = {'front': 0.0, 'right': math.pi / 2, 'back': math.pi, 'left': -math.pi / 2}


def on_face(origin, face, half, u, v, size, out, tilt=0.0):
    """Where a piece lying on one of a box's four sides goes: u across the side (to the right seen from outside),
    v up, out away from the side's plane (negative: inside it); size = (along its length, thickness, height)."""
    rz = FACES[face]
    local = Vector((u, -(half + out), v))
    return origin + Matrix.Rotation(rz, 3, 'Z') @ local, (0.0, -tilt, rz)


def crate(key, mats, rng):
    W, D, H, T, th, bw, bt, rows = CRATES[key]
    origin = SPOTS[key]
    body, lid = key + '_0', key + '_t'
    bev = th * 0.18
    halves = {'front': D / 2, 'back': D / 2, 'right': W / 2, 'left': W / 2}
    spans = {'front': W, 'back': W, 'right': D - 2 * th, 'left': D - 2 * th}
    count = [0]

    def piece(face, u, v, size, out, mat, game, tilt=0.0, bevel=None):
        count[0] += 1
        loc, rot = on_face(origin, face, halves[face], u, v, size, out, tilt)
        me = box_mesh(f'{key}_{count[0]}', size, bev if bevel is None else bevel)
        return place(f'{key}_{face}_{count[0]}', me, loc, rot, mat, game)

    def nail(face, u, v, out):
        count[0] += 1
        me = bpy.data.meshes.new(f'{key}_nail{count[0]}')
        bm = bmesh.new()
        bmesh.ops.create_cone(bm, cap_ends=True, segments=10, radius1=0.085 * (W / 8) ** 0.3,
                              radius2=0.07 * (W / 8) ** 0.3, depth=0.05)
        bmesh.ops.rotate(bm, verts=bm.verts, cent=(0, 0, 0), matrix=Matrix.Rotation(math.pi / 2, 3, 'X'))
        bm.to_mesh(me)
        bm.free()
        loc, rot = on_face(origin, face, halves[face], u + rng.uniform(-0.05, 0.05), v + rng.uniform(-0.05, 0.05),
                           None, out + 0.02)
        place(f'{key}_nail{count[0]}', me, loc, rot, mats['nail'])

    # the sides: boards stacked edge to edge, each a little off true
    row_h = (H - GAP * (rows - 1)) / rows
    for face in FACES:
        for r in range(rows):
            v = r * (row_h + GAP) + row_h / 2
            length = spans[face] - rng.uniform(0, 0.08)
            piece(face, rng.uniform(-0.03, 0.03), v, (length, th, row_h - rng.uniform(0, 0.05)), -th / 2,
                  mats['board'], body, tilt=rng.uniform(-0.004, 0.004))
    # the floor boards and the straw on them
    floor_rows = max(3, round(D / 1.7))
    fw = (D - 2 * th - GAP * (floor_rows - 1)) / floor_rows
    for r in range(floor_rows):
        y = -D / 2 + th + fw / 2 + r * (fw + GAP)
        me = box_mesh(f'{key}_floor{r}', (W - 2 * th, fw, th), bev)
        place(f'{key}_floor{r}', me, origin + Vector((0, y, th / 2)), (0, 0, 0), mats['board_in'], body)
    me = bpy.data.meshes.new(f'{key}_straw')
    bm = bmesh.new()
    nx, ny = int(W * 2), int(D * 2)
    bmesh.ops.create_grid(bm, x_segments=nx, y_segments=ny, size=0.5)
    for vtx in bm.verts:
        x, y = vtx.co.x, vtx.co.y
        vtx.co.x, vtx.co.y = x * (W - 2 * th - 0.05), y * (D - 2 * th - 0.05)
        edge = min(abs(abs(x) - 0.5), abs(abs(y) - 0.5))
        vtx.co.z = th + 0.35 + rng.uniform(0, 0.55) * min(1.0, edge * 8) + 0.25 * min(1.0, edge * 8)
    bm.to_mesh(me)
    bm.free()
    place(f'{key}_straw', me, origin + Vector((0, 0, H * 0.18)), (0, 0, 0), mats['straw'], body)
    # the frame: corner battens up each side, rails along top and bottom, braces corner to corner
    rail_h = bw * 0.85
    for face in FACES:
        span = W if face in ('front', 'back') else D
        for s in (-1, 1):
            u = s * (span / 2 - bw / 2)
            if face in ('right', 'left'):
                u = s * (span / 2 + bt - bw / 2)  # round the corner, over the front's battens
            piece(face, u, H / 2, (bw, bt, H), bt / 2, mats['batten'], body)
            for r in range(rows):
                nail(face, u, r * (row_h + GAP) + row_h / 2, bt)
        inner = span - 2 * bw + (2 * bt if face in ('right', 'left') else 0)
        for v in (rail_h / 2, H - rail_h / 2):
            piece(face, 0, v, (inner, bt, rail_h), bt / 2, mats['batten'], body)
            for k in range(-2, 3):
                nail(face, k * inner / 5, v, bt)
        brace = (key == 'ibox' and face == 'back') or (key == 'iboxs' and face in ('right', 'left'))
        if brace:
            w_in, h_in = inner, H - 2 * rail_h
            a = math.atan2(h_in, w_in) * (1 if face != 'left' else -1)
            length = math.hypot(w_in, h_in) - bw * 0.2
            piece(face, 0, H / 2, (length, bt * 0.85, bw * 0.8), bt * 0.85 / 2, mats['batten'], body, tilt=a)
            for t in (-0.3, 0, 0.3):
                nail(face, t * w_in, H / 2 + t * h_in * (1 if a > 0 else -1), bt * 0.85)
    # the lid: boards across on two cleats (a third in the middle of the large one), hinged at its back edge;
    # built here floating LID_LIFT above the box, closed, its origin at the hinge
    lo = origin + Vector((0, D / 2, H + LID_LIFT))
    lt = T * 0.5
    lid_rows = max(3, round(D / 1.6))
    lw = (D - GAP * (lid_rows - 1)) / lid_rows
    for r in range(lid_rows):
        y = -lw / 2 - r * (lw + GAP)
        me = box_mesh(f'{key}_lid{r}', (W - rng.uniform(0, 0.06), lw, lt), bev)
        place(f'{key}_lid{r}', me, lo + Vector((0, y, lt / 2)), (rng.uniform(-0.003, 0.003), 0, 0), mats['board'], lid)
    cleats = [-(W / 2 - bw / 2), W / 2 - bw / 2] + ([0.0] if key == 'ibox' else [])
    for x in cleats:
        me = box_mesh(f'{key}_cleat', (bw, D, T - lt), bev)
        place(f'{key}_cleat', me, lo + Vector((x, -D / 2, lt + (T - lt) / 2)), (0, 0, 0), mats['batten'], lid)
        for r in range(lid_rows):
            count[0] += 1
            me = bpy.data.meshes.new(f'{key}_lnail{count[0]}')
            bm = bmesh.new()
            bmesh.ops.create_cone(bm, cap_ends=True, segments=10, radius1=0.085 * (W / 8) ** 0.3,
                                  radius2=0.07 * (W / 8) ** 0.3, depth=0.05)
            bm.to_mesh(me)
            bm.free()
            place(f'{key}_lnail{count[0]}', me,
                  lo + Vector((x + rng.uniform(-0.06, 0.06), -lw / 2 - r * (lw + GAP), T + 0.02)), (0, 0, 0),
                  mats['nail'])
    # underneath, the cleats that keep it from sliding off the box
    for y in (-th - 0.05 - bw * 0.3, -D + th + 0.05 + bw * 0.3):
        me = box_mesh(f'{key}_keeper', (W - 2 * th - 0.3, bw * 0.6, bt), bev)
        place(f'{key}_keeper', me, lo + Vector((0, y, -bt / 2)), (0, 0, 0), mats['batten'], lid)
    return origin, lo


def letters(text, size, mat, loc, rz, spacing=1.1):
    """Stencil lettering lying flat on a crate's side (a mesh, so the bake paints it in)."""
    cu = bpy.data.curves.new('text', 'FONT')
    cu.body = text
    cu.size = size
    cu.space_character = spacing
    cu.align_x = 'CENTER'
    cu.align_y = 'CENTER'
    ob = bpy.data.objects.new('text', cu)
    bpy.context.scene.collection.objects.link(ob)
    bpy.context.view_layer.objects.active = ob
    for o in bpy.context.scene.objects:
        o.select_set(False)
    ob.select_set(True)
    bpy.ops.object.convert(target='MESH')
    ob = bpy.context.object
    ob.data.materials.clear()
    ob.data.materials.append(mat)
    ob.rotation_euler = (math.pi / 2, 0, rz)
    ob.location = loc
    tag(ob, TAGS.random())
    HIGH.append(ob)
    return ob


def arrow(mat, loc, rz, h):
    me = bpy.data.meshes.new('arrow')
    pts = [(-0.18, 0), (0.18, 0), (0.18, 0.55), (0.42, 0.55), (0, 1.0), (-0.42, 0.55), (-0.18, 0.55)]
    bm = bmesh.new()
    vs = [bm.verts.new((x * h, 0, y * h)) for x, y in pts]
    bm.faces.new(vs)
    bmesh.ops.triangulate(bm, faces=bm.faces)
    bm.to_mesh(me)
    bm.free()
    ob = place('arrow', me, loc, (0, 0, rz), mat)
    return ob


def decorate(mats):
    """Lettering, arrows and a shipping label: on the detailed crate only, painted in by the bake."""
    o, (W, D, H) = SPOTS['iboxs'], CRATES['iboxs'][:3]
    letters('FRAGILE', 1.05, mats['red'], o + Vector((0, -D / 2 - 0.012, H * 0.5)), 0)
    letters('HANDLE WITH CARE', 0.34, mats['black'], o + Vector((0, -D / 2 - 0.012, H * 0.5 - 0.95)), 0, 1.0)
    for x in (-1.2, 1.2):
        arrow(mats['black'], o + Vector((-x, D / 2 + 0.012, H * 0.3)), math.pi, 1.7)
    letters('THIS SIDE UP', 0.42, mats['black'], o + Vector((0, D / 2 + 0.012, H * 0.3 + 2.15)), math.pi)
    o, (W, D, H) = SPOTS['ibox'], CRATES['ibox'][:3]
    letters('SUPPLIES', 1.9, mats['black'], o + Vector((0, -D / 2 - 0.012, H * 0.58)), 0)
    letters('LOT 0-0451    NET 40', 0.62, mats['black'], o + Vector((0, -D / 2 - 0.012, H * 0.58 - 1.85)), 0, 1.0)
    letters('KEEP DRY', 1.2, mats['red'], o + Vector((0, D / 2 + 0.012, H * 0.62)), math.pi)
    for side, rz in ((1, math.pi / 2), (-1, -math.pi / 2)):
        for y in (-1.6, 1.6):
            arrow(mats['black'], o + Vector((side * (W / 2 + 0.012), y * side, H * 0.42)), rz, 2.4)
        letters('THIS SIDE UP', 0.5, mats['black'], o + Vector((side * (W / 2 + 0.012), 0, H * 0.42 - 0.55)), rz)
    # the label: a paper slip stapled on the right side, with a barcode
    lx = o.x + W / 2 + 0.03
    me = box_mesh('label', (0.02, 3.2, 2.0), 0.0)
    place('label', me, Vector((lx, -1.0, H * 0.78)), (0, 0, 0), mats['paper'])
    rng = random.Random(451)
    y = -2.3
    while y < -0.1:
        w = rng.choice((0.04, 0.04, 0.08, 0.12))
        me = box_mesh('bar', (0.01, w, 0.75), 0.0)
        place('bar', me, Vector((lx + 0.015, y + w / 2, H * 0.78 - 0.35)), (0, 0, 0), mats['ink'])
        y += w + rng.choice((0.04, 0.06, 0.1))
    letters('LEVEL 0  >  ???', 0.3, mats['ink'], Vector((lx + 0.015, -1.0, H * 0.78 + 0.5)), math.pi / 2, 1.0)


# ============ bake and write ============
def sky():
    sc = bpy.context.scene
    w = bpy.data.worlds.new('sky')
    sc.world = w
    nt = w.node_tree
    bg = nt.nodes['Background']
    tc = nt.nodes.new('ShaderNodeTexCoord')
    sep = nt.nodes.new('ShaderNodeSeparateXYZ')
    ramp = nt.nodes.new('ShaderNodeValToRGB')
    ramp.color_ramp.elements[0].color = (0.42, 0.4, 0.34, 1)  # below: carpet bounce
    ramp.color_ramp.elements[1].color = (1.1, 1.08, 0.95, 1)  # above: the panels
    nt.links.new(tc.outputs['Generated'], sep.inputs['Vector'])
    nt.links.new(sep.outputs['Z'], ramp.inputs['Fac'])
    nt.links.new(ramp.outputs['Color'], bg.inputs['Color'])
    bg.inputs['Strength'].default_value = 0.9
    bpy.ops.object.light_add(type='SUN', location=(0, 0, 30))
    sun = bpy.context.object
    sun.data.energy = 1.4
    sun.data.angle = 0.5
    sun.rotation_euler = (0.45, -0.3, 0.4)


def use_gpu(sc):
    sc.cycles.device = 'CPU'
    prefs = bpy.context.preferences.addons['cycles'].preferences
    for kind in ('OPTIX', 'CUDA'):
        try:
            prefs.compute_device_type = kind
            prefs.get_devices()
            if any(d.type == kind for d in prefs.devices):
                for d in prefs.devices:
                    d.use = d.type == kind
                sc.cycles.device = 'GPU'
                break
        except TypeError:
            continue
    print('crate: bake on', sc.cycles.device, prefs.compute_device_type, flush=True)


def game_objects():
    """Each game object: its pieces joined into one mesh in world space, one material, unwrapped together."""
    out = {}
    for name, pieces in LOW.items():
        for o in bpy.context.scene.objects:
            o.select_set(False)
        for p in pieces:
            p.select_set(True)
        bpy.context.view_layer.objects.active = pieces[0]
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
        bpy.ops.object.join()
        ob = bpy.context.object
        ob.name = ob.data.name = name
        ob.data.materials.clear()
        out[name] = ob
    return out


def make(mod, preview=None):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    rng = random.Random(7)
    mats = {
        'board': wood('board'),
        'board_in': wood('board_in', (0.56, 0.43, 0.27, 1), (0.34, 0.23, 0.13, 1)),
        'batten': wood('batten', (0.6, 0.46, 0.29, 1), (0.36, 0.24, 0.13, 1)),
        'nail': metal('nail'),
        'straw': straw('straw'),
        'red': stencil('red', (0.42, 0.06, 0.04, 1)),
        'black': stencil('black', (0.05, 0.045, 0.04, 1)),
        'paper': paper('paper'),
        'ink': flat('ink', (0.04, 0.04, 0.04)),
    }
    lids = {}
    for key in CRATES:
        _, lids[key] = crate(key, mats, rng)
    decorate(mats)
    game = game_objects()
    # one atlas for all four
    for o in bpy.context.scene.objects:
        o.select_set(False)
    for ob in game.values():
        for uv in list(ob.data.uv_layers):
            ob.data.uv_layers.remove(uv)
        ob.data.uv_layers.new(name='UVMap')
        ob.select_set(True)
    bpy.context.view_layer.objects.active = next(iter(game.values()))
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.mesh.quads_convert_to_tris()
    bpy.ops.uv.smart_project(angle_limit=1.15, island_margin=0.003, area_weight=0.0, scale_to_bounds=False)
    bpy.ops.uv.pack_islands(rotate=True, margin=0.003)
    bpy.ops.object.mode_set(mode='OBJECT')
    img = bpy.data.images.new('crate_bake', SIZE, SIZE, alpha=False)
    bake_mat = bpy.data.materials.new('d01t05')
    node = bake_mat.node_tree.nodes.new('ShaderNodeTexImage')
    node.image = img
    bake_mat.node_tree.nodes.active = node
    bake_mat.node_tree.links.new(node.outputs['Color'], bake_mat.node_tree.nodes['Principled BSDF'].inputs['Base Color'])
    for ob in game.values():
        ob.data.materials.append(bake_mat)
        for k in ('visible_camera', 'visible_diffuse', 'visible_glossy', 'visible_shadow', 'visible_transmission',
                  'visible_volume_scatter'):
            setattr(ob, k, False)  # it must not shade the detailed crate it is baked from
    for o in bpy.context.scene.objects:
        o.select_set(False)
    for o in HIGH:
        o.select_set(True)
    bpy.context.view_layer.objects.active = HIGH[0]
    bpy.ops.object.join()
    HIGH[:] = [bpy.context.view_layer.objects.active]
    print('crate: detail', len(HIGH[0].data.polygons), 'faces', flush=True)
    sky()
    sc = bpy.context.scene
    sc.render.engine = 'CYCLES'
    use_gpu(sc)
    sc.cycles.samples = 64
    bk = sc.render.bake
    bk.use_selected_to_active = True
    bk.cage_extrusion = 0.06
    bk.max_ray_distance = 0.14
    bk.margin = 8
    for n, ob in enumerate(game.values()):  # selected-to-active bakes onto one target at a time
        bk.use_clear = n == 0  # into the same picture: keep what the others baked
        for o in bpy.context.scene.objects:
            o.select_set(False)
        for o in HIGH:
            o.select_set(True)
        ob.select_set(True)
        bpy.context.view_layer.objects.active = ob
        bpy.ops.object.bake(type='COMBINED', pass_filter={'DIRECT', 'INDIRECT', 'DIFFUSE', 'EMIT'})
        print('crate: baked', ob.name, flush=True)
    picture = os.path.join(mod, 'data', 'textures', 'backrooms', 'crate.png')
    img.filepath_raw = picture
    img.file_format = 'PNG'
    img.save()
    print('crate: wrote', picture)
    # each game object at the game's origin, turned to its axes (z-up, front -y -> y-up, front +z)
    turn = Matrix.Rotation(-math.pi / 2, 4, 'X')
    assets = os.path.join(mod, 'data', 'dun', 'mpd_pack', 'btw_main.mpd.assets')
    for name, ob in game.items():
        key = name.rsplit('_', 1)[0]
        at = lids[key] if name.endswith('_t') else SPOTS[key]
        ob.data.transform(turn @ Matrix.Translation(-at))
        for k in ('visible_camera', 'visible_diffuse', 'visible_glossy', 'visible_shadow'):
            setattr(ob, k, True)
        for o in bpy.context.scene.objects:
            o.select_set(False)
        ob.select_set(True)
        path = os.path.join(assets, name + '.mod.gltf')
        kw = dict(filepath=path + '.glb', export_format='GLB', use_selection=True, export_yup=False,
                  export_apply=True, export_materials='EXPORT', export_texcoords=True, export_normals=True)
        try:
            bpy.ops.export_scene.gltf(export_image_format='NONE', **kw)
        except TypeError:
            bpy.ops.export_scene.gltf(**kw)
        os.replace(path + '.glb', path)
        print('crate:', name, len(ob.data.polygons), 'triangles', [round(c, 2) for c in ob.bound_box[0]],
              [round(c, 2) for c in ob.bound_box[6]])
    if preview:
        shoot(game, img, lids, preview)


def shoot(game, img, lids, folder):
    """The game copies as the game draws them (their picture, unlit): closed, and with the lid up."""
    os.makedirs(folder, exist_ok=True)
    for o in HIGH:
        o.hide_render = True
    mt = bpy.data.materials['d01t05']
    nt = mt.node_tree
    em = nt.nodes.new('ShaderNodeEmission')
    nt.links.new(nt.nodes['Image Texture'].outputs['Color'], em.inputs['Color'])
    nt.links.new(em.outputs['Emission'], nt.nodes['Material Output'].inputs['Surface'])
    sc = bpy.context.scene
    sc.world.node_tree.nodes['Background'].inputs['Strength'].default_value = 0.0
    sc.view_settings.view_transform = 'Standard'
    sc.cycles.samples = 8
    # back to Blender's axes for the shots: boxes side by side, lids on their hinges
    back = Matrix.Rotation(math.pi / 2, 4, 'X')
    for name, ob in game.items():
        ob.data.transform(back)
        key = name.rsplit('_', 1)[0]
        W, D, H = CRATES[key][:3]
        ob.location = Vector((-6 if key == 'iboxs' else 8, 0, 0))
        if name.endswith('_t'):
            ob.location += Vector((0, D / 2, H))
    bpy.ops.object.camera_add()
    cam = bpy.context.object
    sc.camera = cam
    cam.data.lens = 40
    sc.render.resolution_x, sc.render.resolution_y = 1400, 900

    def shot(tag, target, dist, yaw, pitch):
        a, p = math.radians(yaw), math.radians(pitch)
        cam.location = Vector(target) + Vector((math.sin(a) * math.cos(p), -math.cos(a) * math.cos(p),
                                                math.sin(p))) * dist
        cam.rotation_euler = (Vector(target) - cam.location).to_track_quat('-Z', 'Y').to_euler()
        sc.render.filepath = os.path.join(folder, tag + '.png')
        bpy.ops.render.render(write_still=True)

    shot('front', (2, 0, 4), 34, -25, 18)
    shot('back', (2, 0, 4), 34, 155, 18)
    for name, ob in game.items():
        if name.endswith('_t'):
            ob.rotation_euler = (math.radians(-100), 0, 0)  # opened back on its hinge
    shot('open', (2, 0, 5), 30, -15, 40)


if __name__ == '__main__':
    args = sys.argv[sys.argv.index('--') + 1:]
    make(os.path.abspath(args[0]), args[1] if len(args) > 1 else None)
    print('make_crate done')
