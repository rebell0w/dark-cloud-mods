"""The Backrooms prize sword (Toan's item 277, "Noclip"): the detailed model, shared by make_sword.py (the game
model and its baked picture) and by its own preview renders:
    blender -b --factory-startup -P sword_model.py -- <backrooms texture dir> <out dir> [shot ...]
A blade etched with the wallpaper's chevrons, torn sideways in a few thin bands (it is still clipping); its guard a
chunk of Level 0 wall in a brass frame that breaks up into cubes at both ends; a leather grip bound with brass
wire; a brass fluorescent-starter pommel. Units and axes are the game's weapon models' (blade along +z, grip
round the origin, as c01w04, the Wise Owl Sword).
LOW = True builds the plain game copy instead (no bevels, few segments, no strap or wire): make_sword.py bakes
the detailed one onto it.
"""
import math
import os
import random
import sys

import bmesh
import bpy
from mathutils import Vector

TEX = None   # the Backrooms texture folder (wallpaper.png, carpet.png); set before building
LOW = False  # True: the plain game copy
SHOTS = []


# ============ materials ============
class M:
    """Node helper for one material."""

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

    def uv(self, scale=(1, 1, 1), kind='UV'):
        tc = self.n('ShaderNodeTexCoord')
        mp = self.n('ShaderNodeMapping')
        mp.inputs['Scale'].default_value = scale
        self.l(tc.outputs[kind], mp.inputs['Vector'])
        return mp.outputs['Vector']

    def mul(self, a, b, kind='MULTIPLY'):
        mx = self.n('ShaderNodeMix', data_type='RGBA', blend_type=kind)
        mx.inputs['Factor'].default_value = 1.0
        for sock, v in (('A', a), ('B', b)):
            if isinstance(v, tuple):
                mx.inputs[sock].default_value = v
            else:
                self.l(v, mx.inputs[sock])
        return mx.outputs['Result']

    def ao_dirt(self, col, dist=0.15, dark=(0.35, 0.3, 0.22, 1)):
        """Darken cavities and creases (wear and grime gather there)."""
        ao = self.n('ShaderNodeAmbientOcclusion', samples=16)
        ao.inputs['Distance'].default_value = dist
        ramp = self.n('ShaderNodeValToRGB')
        ramp.color_ramp.elements[0].color = dark
        ramp.color_ramp.elements[0].position = 0.25
        ramp.color_ramp.elements[1].position = 0.9
        self.l(ao.outputs['AO'], ramp.inputs['Fac'])
        return self.mul(col, ramp.outputs['Color'])

    def bump(self, height, strength, dist=0.01, normal=None):
        b = self.n('ShaderNodeBump')
        b.inputs['Strength'].default_value = strength
        b.inputs['Distance'].default_value = dist
        self.l(height, b.inputs['Height'])
        if normal is not None:
            self.l(normal, b.inputs['Normal'])
        return b.outputs['Normal']

    def noise(self, scale, detail=8, vec=None, rough=0.6):
        nz = self.n('ShaderNodeTexNoise')
        nz.inputs['Scale'].default_value = scale
        nz.inputs['Detail'].default_value = detail
        nz.inputs['Roughness'].default_value = rough
        if vec is not None:
            self.l(vec, nz.inputs['Vector'])
        return nz

    def image(self, name, vec):
        t = self.n('ShaderNodeTexImage')
        t.image = bpy.data.images.load(os.path.join(TEX, name), check_existing=True)
        self.l(vec, t.inputs['Vector'])
        return t


def steel(name, rough=0.22, color=(0.80, 0.81, 0.83, 1), brushed=True):
    m = M(name)
    m.bsdf.inputs['Metallic'].default_value = 1.0
    m.bsdf.inputs['Base Color'].default_value = color
    # brushing: noise stretched along the blade (z) -> roughness variation + fine bump
    vec = m.uv((40, 40, 1.2), 'Object') if brushed else m.uv((8, 8, 8), 'Object')
    nz = m.noise(6, 10, vec)
    r = m.n('ShaderNodeMapRange')
    r.inputs['To Min'].default_value = rough * 0.6
    r.inputs['To Max'].default_value = rough * 1.5
    m.l(nz.outputs['Fac'], r.inputs['Value'])
    m.l(r.outputs['Result'], m.bsdf.inputs['Roughness'])
    scratches = m.noise(220, 2, m.uv((1, 1, 1), 'Object'))
    m.l(m.bump(scratches.outputs['Fac'], 0.05, 0.002), m.bsdf.inputs['Normal'])
    if brushed:
        m.bsdf.inputs['Anisotropic'].default_value = 0.5
    return m.m


def etched_steel(name):
    """The fuller: steel with the wallpaper's chevron-and-stripe pattern etched in, the etching darkened gold."""
    m = M(name)
    m.bsdf.inputs['Metallic'].default_value = 1.0
    tc = m.n('ShaderNodeTexCoord')
    sep = m.n('ShaderNodeSeparateXYZ')
    m.l(tc.outputs['UV'], sep.inputs['Vector'])         # UV = (x, z) in world units (loft)
    ax = m.n('ShaderNodeMath', operation='ABSOLUTE')
    m.l(sep.outputs['X'], ax.inputs[0])
    # chevrons: frac(z*k - |x|*k2) < width
    a = m.n('ShaderNodeMath', operation='MULTIPLY')
    m.l(ax.outputs['Value'], a.inputs[0]); a.inputs[1].default_value = 5.5
    b = m.n('ShaderNodeMath', operation='MULTIPLY')
    m.l(sep.outputs['Y'], b.inputs[0]); b.inputs[1].default_value = 4.4
    c = m.n('ShaderNodeMath', operation='SUBTRACT')
    m.l(b.outputs['Value'], c.inputs[0]); m.l(a.outputs['Value'], c.inputs[1])
    fr = m.n('ShaderNodeMath', operation='FRACT')
    m.l(c.outputs['Value'], fr.inputs[0])
    chev = m.n('ShaderNodeMath', operation='LESS_THAN')
    m.l(fr.outputs['Value'], chev.inputs[0]); chev.inputs[1].default_value = 0.16
    # a thin etched line each side of the fuller (the wallpaper's stripes)
    line = m.n('ShaderNodeMath', operation='COMPARE')
    m.l(ax.outputs['Value'], line.inputs[0]); line.inputs[1].default_value = 0.135; line.inputs[2].default_value = 0.012
    etch = m.n('ShaderNodeMath', operation='MAXIMUM')
    m.l(chev.outputs['Value'], etch.inputs[0]); m.l(line.outputs['Value'], etch.inputs[1])
    col = m.n('ShaderNodeMix', data_type='RGBA')
    m.l(etch.outputs['Value'], col.inputs['Factor'])
    col.inputs['A'].default_value = (0.78, 0.79, 0.80, 1)
    col.inputs['B'].default_value = (0.5, 0.42, 0.24, 1)
    m.l(col.outputs['Result'], m.bsdf.inputs['Base Color'])
    rough = m.n('ShaderNodeMapRange')
    m.l(etch.outputs['Value'], rough.inputs['Value'])
    rough.inputs['To Min'].default_value = 0.2
    rough.inputs['To Max'].default_value = 0.55
    m.l(rough.outputs['Result'], m.bsdf.inputs['Roughness'])
    inv = m.n('ShaderNodeMath', operation='SUBTRACT')
    inv.inputs[0].default_value = 1.0
    m.l(etch.outputs['Value'], inv.inputs[1])
    m.l(m.bump(inv.outputs['Value'], 0.6, 0.004), m.bsdf.inputs['Normal'])
    return m.m


def brass(name, rough=0.3):
    m = M(name)
    m.bsdf.inputs['Metallic'].default_value = 1.0
    nz = m.noise(30, 8, m.uv((1, 1, 1), 'Object'))
    col = m.n('ShaderNodeMix', data_type='RGBA')
    m.l(nz.outputs['Fac'], col.inputs['Factor'])
    col.inputs['A'].default_value = (0.88, 0.66, 0.30, 1)
    col.inputs['B'].default_value = (0.72, 0.52, 0.22, 1)
    m.l(m.ao_dirt(col.outputs['Result'], 0.1, (0.3, 0.22, 0.1, 1)), m.bsdf.inputs['Base Color'])
    r = m.n('ShaderNodeMapRange')
    r.inputs['To Min'].default_value = rough * 0.7
    r.inputs['To Max'].default_value = rough * 1.6
    m.l(nz.outputs['Fac'], r.inputs['Value'])
    m.l(r.outputs['Result'], m.bsdf.inputs['Roughness'])
    return m.m


def wallpaper(name):
    m = M(name)
    t = m.image('wallpaper.png', m.uv((0.42, 0.42, 1)))
    bc = m.n('ShaderNodeBrightContrast')
    bc.inputs['Contrast'].default_value = 0.35
    m.l(t.outputs['Color'], bc.inputs['Color'])
    # damp stains: big soft blotches, browner towards the floor
    nz = m.noise(1.6, 6, m.uv((1, 1, 1), 'Object'))
    ramp = m.n('ShaderNodeValToRGB')
    ramp.color_ramp.elements[0].position = 0.42
    ramp.color_ramp.elements[0].color = (0.72, 0.6, 0.4, 1)
    ramp.color_ramp.elements[1].position = 0.62
    m.l(nz.outputs['Fac'], ramp.inputs['Fac'])
    col = m.mul(bc.outputs['Color'], ramp.outputs['Color'])
    m.l(m.ao_dirt(col, 0.2), m.bsdf.inputs['Base Color'])
    m.bsdf.inputs['Roughness'].default_value = 0.78
    fine = m.noise(90, 4, m.uv((1, 1, 1), 'Object'))
    n1 = m.bump(t.outputs['Color'], 0.25, 0.005)
    m.l(m.bump(fine.outputs['Fac'], 0.15, 0.002, n1), m.bsdf.inputs['Normal'])
    return m.m


def carpet(name):
    m = M(name)
    t = m.image('carpet.png', m.uv((1.4, 1.4, 1)))
    col = m.mul(t.outputs['Color'], (0.42, 0.33, 0.18, 1))
    m.l(m.ao_dirt(col, 0.1), m.bsdf.inputs['Base Color'])
    m.bsdf.inputs['Roughness'].default_value = 1.0
    m.bsdf.inputs['Sheen Weight'].default_value = 0.15
    fib = m.noise(300, 2, m.uv((1, 1, 1), 'Object'))
    m.l(m.bump(fib.outputs['Fac'], 0.6, 0.004, m.bump(t.outputs['Color'], 0.8, 0.01)), m.bsdf.inputs['Normal'])
    return m.m


def leather(name):
    m = M(name)
    vec = m.uv((1, 1, 1), 'Object')
    vor = m.n('ShaderNodeTexVoronoi')
    vor.inputs['Scale'].default_value = 60
    m.l(vec, vor.inputs['Vector'])
    nz = m.noise(4, 6, vec)
    col = m.n('ShaderNodeMix', data_type='RGBA')
    m.l(nz.outputs['Fac'], col.inputs['Factor'])
    col.inputs['A'].default_value = (0.10, 0.05, 0.02, 1)
    col.inputs['B'].default_value = (0.2, 0.11, 0.045, 1)
    m.l(m.ao_dirt(col.outputs['Result'], 0.06, (0.25, 0.2, 0.16, 1)), m.bsdf.inputs['Base Color'])
    m.bsdf.inputs['Roughness'].default_value = 0.55
    m.bsdf.inputs['Coat Weight'].default_value = 0.05
    m.bsdf.inputs['Roughness'].default_value = 0.65
    m.l(m.bump(vor.outputs['Distance'], 0.25, 0.003), m.bsdf.inputs['Normal'])
    return m.m


def plain(name, color, rough=0.5, metal=0.0, emit=0.0, ecol=None):
    m = M(name)
    m.bsdf.inputs['Base Color'].default_value = (*color, 1)
    m.bsdf.inputs['Roughness'].default_value = rough
    m.bsdf.inputs['Metallic'].default_value = metal
    if emit:
        m.bsdf.inputs['Emission Color'].default_value = (*(ecol or color), 1)
        m.bsdf.inputs['Emission Strength'].default_value = emit
    return m.m


def painted_wood(name, color):
    m = M(name)
    nz = m.noise(3, 8, m.uv((1, 1, 6), 'Object'))
    col = m.n('ShaderNodeMix', data_type='RGBA')
    m.l(nz.outputs['Fac'], col.inputs['Factor'])
    col.inputs['A'].default_value = (*color, 1)
    col.inputs['B'].default_value = tuple(c * 0.75 for c in color) + (1,)
    m.l(m.ao_dirt(col.outputs['Result'], 0.08), m.bsdf.inputs['Base Color'])
    m.bsdf.inputs['Roughness'].default_value = 0.35
    m.bsdf.inputs['Coat Weight'].default_value = 0.3
    return m.m


def light_panel(name):
    m = M(name)
    m.bsdf.inputs['Base Color'].default_value = (1, 0.97, 0.88, 1)
    m.bsdf.inputs['Emission Color'].default_value = (1, 0.95, 0.78, 1)
    br = m.n('ShaderNodeTexBrick')
    br.inputs['Scale'].default_value = 18
    br.inputs['Mortar Size'].default_value = 0.05
    br.offset = 0.0
    br.inputs['Color1'].default_value = (1, 1, 1, 1)
    br.inputs['Color2'].default_value = (0.9, 0.9, 0.9, 1)
    br.inputs['Mortar'].default_value = (0.2, 0.2, 0.2, 1)
    m.l(m.uv((1, 1, 1), 'UV'), br.inputs['Vector'])
    s = m.n('ShaderNodeMath', operation='MULTIPLY')
    m.l(br.outputs['Fac'], s.inputs[0])
    s.inputs[1].default_value = 12.0
    m.l(s.outputs['Value'], m.bsdf.inputs['Emission Strength'])
    return m.m


def materials():
    return {
        'edge': steel('edge', 0.08, (0.9, 0.9, 0.9, 1)),
        'steel': steel('steel', 0.24),
        'etch': etched_steel('etch'),
        'brass': brass('brass'),
        'brass_dark': brass('brass_dark', 0.45),
        'paper': wallpaper('wallpaper'),
        'plaster': plain('plaster', (0.6, 0.55, 0.44), 0.9),
        'board': painted_wood('baseboard', (0.2, 0.11, 0.045)),
        'carpet': carpet('carpet'),
        'leather': leather('leather'),
        'panel': light_panel('panel'),
        'void': plain('void', (0.005, 0.005, 0.006), 1.0),
        'seam': plain('seam', (1.0, 0.86, 0.45), 0.4, 0.0, 3.0),
        'amber': plain('amber', (1.0, 0.55, 0.12), 0.05, 0.0, 2.5, (1.0, 0.5, 0.1)),
    }


# ============ geometry helpers ============
def link(name, me, mats=()):
    o = bpy.data.objects.new(name, me)
    bpy.context.collection.objects.link(o)
    for mt in mats:
        o.data.materials.append(mt)
    return o


def select_only(o):
    bpy.ops.object.select_all(action='DESELECT')
    bpy.context.view_layer.objects.active = o
    o.select_set(True)


def smooth_angle(o, deg=35):
    select_only(o)
    bpy.ops.object.shade_smooth_by_angle(angle=math.radians(deg))
    o.select_set(False)


def bevel(o, width, segs=3, angle=40):
    if LOW:
        return None
    b = o.modifiers.new('bevel', 'BEVEL')
    b.width, b.segments = width, segs
    b.limit_method = 'ANGLE'
    b.angle_limit = math.radians(angle)
    b.harden_normals = True
    smooth_angle(o, 60)
    return b


def uv_world(o, s=1.0):
    me = o.data
    uvl = me.uv_layers.active or me.uv_layers.new()
    for p in me.polygons:
        ax = max(range(3), key=lambda i: abs(p.normal[i]))
        for li in p.loop_indices:
            co = o.matrix_world @ me.vertices[me.loops[li].vertex_index].co
            uvl.data[li].uv = ((co.y, co.z) if ax == 0 else (co.x, co.z) if ax == 1 else (co.x, co.y))
            uvl.data[li].uv = (uvl.data[li].uv[0] * s, uvl.data[li].uv[1] * s)


def box(name, size, loc, mat, bev=0.0, segs=3, rot=(0, 0, 0)):
    bpy.ops.mesh.primitive_cube_add(size=1, location=loc, rotation=rot)
    o = bpy.context.object
    o.name = name
    o.scale = size
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    o.data.materials.append(mat)
    uv_world(o)
    if bev:
        bevel(o, bev, segs)
    o.select_set(False)
    return o


def lathe(name, profile, mat, segs=64, loc=(0, 0, 0), smooth=True):
    """Revolve [(r, z)] around z (a profile point with r == 0 closes the end)."""
    if LOW:
        segs = max(8, min(segs, 16))
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new()
    rings = []
    for r, z in profile:
        if r == 0:
            rings.append([bm.verts.new((loc[0], loc[1], loc[2] + z))] * segs)
        else:
            rings.append([bm.verts.new((loc[0] + r * math.cos(a), loc[1] + r * math.sin(a), loc[2] + z))
                          for a in (i * math.tau / segs for i in range(segs))])
    for j, (a, b) in enumerate(zip(rings, rings[1:])):
        for i in range(segs):
            q = [a[i], a[(i + 1) % segs], b[(i + 1) % segs], b[i]]
            q = [v for k, v in enumerate(q) if v not in q[:k]]
            if len(q) < 3:
                continue
            f = bm.faces.new(q)
            for lp in f.loops:
                co = lp.vert.co
                lp[uv].uv = (math.atan2(co.y - loc[1], co.x - loc[0]) / math.tau, co.z)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    o = link(name, me, [mat])
    smooth_angle(o, 50 if smooth else 1)
    return o


def ring_profile(z, r, h, lip=0.02):
    """A rounded collar ring: (r, z) points with filleted edges."""
    return [(0, z), (r - lip, z), (r, z + lip), (r, z + h - lip), (r - lip, z + h), (0, z + h)]


def loft(name, sections, strip_mats, mats):
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new()
    rings = [[bm.verts.new(p) for p in ring] for ring in sections]
    n = len(sections[0])
    for a, b in zip(rings, rings[1:]):
        for k in range(n):
            f = bm.faces.new((a[k], a[(k + 1) % n], b[(k + 1) % n], b[k]))
            f.material_index = strip_mats[k]
            for lp in f.loops:
                lp[uv].uv = (lp.vert.co.x, lp.vert.co.z)
    for ring in (rings[0], rings[-1]):
        try:
            bm.faces.new(ring).material_index = 3 if len(mats) > 3 else strip_mats[1]
        except ValueError:
            pass
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-6)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    return link(name, me, mats)


# ============ the sword ============
_LONG = [  # (z, half width, half thickness, fuller half width) as first drawn
    (0.9, 0.56, 0.15, 0.15), (2.4, 0.58, 0.15, 0.16), (4.4, 0.56, 0.14, 0.15), (6.4, 0.51, 0.13, 0.13),
    (7.7, 0.43, 0.115, 0.09), (8.6, 0.30, 0.085, 0.035), (9.25, 0.16, 0.05, 0.0), (9.62, 0.008, 0.008, 0.0)]
REACH = (8.9 - 2.35) / (9.62 - 2.35)   # the blade above the wall, shortened so the tip is at 8.9
BLADE = [(z if z <= 2.35 else 2.35 + (z - 2.35) * REACH, w, t, f) for z, w, t, f in _LONG]


def blade_at(z):
    for a, b in zip(BLADE, BLADE[1:]):
        if a[0] <= z <= b[0]:
            f = (z - a[0]) / (b[0] - a[0])
            return tuple(a[i] + (b[i] - a[i]) * f for i in range(4))
    return BLADE[-1]


def blade_section(z, w, t, fuller, dx=0.0):
    """Edge bevel, flat, fuller lip, fuller floor ... round both faces. Strips: 0 edge, 1 flat, 2 fuller."""
    b = min(0.17, w * 0.5)
    f = min(fuller, (w - b) * 0.85)
    tf = t * 0.55
    if f < 0.01:  # no fuller near the tip: a plain lens section
        pts = [(-w, 0), (-(w - b), -t), (-0.02, -t), (0, -t), (0.02, -t), (0.02 + 1e-4, -t), (w - b, -t)]
    else:
        pts = [(-w, 0), (-(w - b), -t), (-f, -t), (-f * 0.75, -tf), (f * 0.75, -tf), (f, -t), (w - b, -t)]
    back = [(-x, -y) for x, y in pts]
    return [Vector((dx + x, y, z)) for x, y in pts + back]


STRIPS = [0, 1, 2, 2, 2, 1, 0] * 2


def blade_piece(name, z0, z1, m, dx=0.0, steps=None):
    zs = [z0] + [s[0] for s in BLADE if z0 < s[0] < z1] + [z1]
    secs = [blade_section(z, *blade_at(z)[1:], dx=dx) for z in zs]
    o = loft(name, secs, STRIPS, [m['edge'], m['steel'], m['etch'], m['void']])
    smooth_angle(o, 25)
    return o


def build_blade(m):
    # subtle glitch: a few thin bands torn sideways like scan lines, dark where they are cut
    bands = [(3.0, 0.1, 0.06), (3.12, 0.045, -0.035), (5.3, 0.07, 0.045), (7.3, 0.04, -0.03)]
    z, gap = 0.9, 0.0
    for i, (b0, h, dx) in enumerate(bands):
        blade_piece(f'blade{i}', z, b0, m)
        blade_piece(f'band{i}', b0, b0 + h, m, dx=dx)
        z = b0 + h
    blade_piece('blade_tip', z, BLADE[-1][0], m)
    rnd = random.Random(4)
    for k in range(4):   # pixels shaken loose from the first band
        b0, h, dx = bands[0]
        w = blade_at(b0)[1]
        s = rnd.uniform(0.035, 0.06)
        box(f'pixel{k}', (s, s * 0.6, s), (w + dx + 0.05 + k * rnd.uniform(0.05, 0.09), rnd.uniform(-0.03, 0.03),
                                            b0 + rnd.uniform(-0.04, 0.12)), m['steel'], 0.004, 1)


def peel(name, m, root, direction, length, width, roll_r, seed):
    """A curl of wallpaper lifting off the wall, rolled at the free end (backing shows on the roll)."""
    rnd = random.Random(seed)
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new()
    n = 36
    d = Vector(direction).normalized()
    normal = Vector((0, -1, 0))
    side = d.cross(normal).normalized()
    flat = length * 0.45
    rows = []
    for i in range(n + 1):
        s = length * i / n
        if s <= flat:
            c = Vector(root) + d * s + normal * (0.002 + 0.06 * (s / flat) ** 2)
        else:
            a = (s - flat) / roll_r
            centre = Vector(root) + d * flat + normal * (0.06 + roll_r)
            c = centre + d * (math.sin(a) * roll_r) - normal * (math.cos(a) * roll_r)
        row = [bm.verts.new(c + side * (f * width)) for f in (-0.5, -0.25, 0, 0.25, 0.5)]
        rows.append(row)
    for j in range(5):
        cut = rnd.randint(0, 3)
        for i in range(n - cut, n + 1):
            rows[i][j].co = rows[n - cut][j].co.copy()
    for i, (a, b) in enumerate(zip(rows, rows[1:])):
        for j in range(4):
            try:
                f = bm.faces.new((a[j], a[j + 1], b[j + 1], b[j]))
            except ValueError:
                continue
            for lp in f.loops:
                lp[uv].uv = (lp.vert.co.x, lp.vert.co.z)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    o = link(name, me, [m['paper'], m['plaster']])
    so = o.modifiers.new('thick', 'SOLIDIFY')
    so.thickness = 0.012
    so.material_offset = 1
    so.material_offset_rim = 1
    smooth_angle(o, 60)
    return o


def build_wall(m):
    """The guard: a chunk of Level 0 wall in a brass frame, breaking up into cubes at both ends."""
    rnd = random.Random(21)
    W, D, z0, z1 = 2.1, 0.8, 1.0, 2.35
    zc, H = (z0 + z1) / 2, z1 - z0
    box('wall', (W, D, H - 0.08), (0, 0, z0 + (H - 0.08) / 2), m['paper'], 0.015, 2)
    # moulded baseboard: a tall flat board, a rounded bead on top, a little cove at the floor
    box('board', (W + 0.02, D + 0.06, 0.26), (0, 0, z0 + 0.13), m['board'], 0.02, 3)
    for y in (-(D / 2 + 0.035), D / 2 + 0.035):
        bead = lathe(f'bead{y}', [(0, -W / 2), (0.028, -W / 2), (0.028, W / 2), (0, W / 2)], m['board'], 16)
        bead.rotation_euler = (0, math.pi / 2, 0)
        bead.location = (0, y, z0 + 0.27)
    # carpet floor strip with the wall standing on it
    box('floor', (W + 0.5, D + 0.5, 0.1), (0, 0, z0 - 0.05), m['carpet'], 0.04, 4)
    # brass frame: corner posts with ball finials, top and bottom rails
    for x in (-W / 2 - 0.05, W / 2 + 0.05):
        for y in (-D / 2 - 0.05, D / 2 + 0.05):
            box(f'post{x}{y}', (0.1, 0.1, H + 0.08), (x, y, zc), m['brass'], 0.025)
            lathe(f'fin{x}{y}', [(0, 0), (0.07, 0.01), (0.085, 0.06), (0.06, 0.12), (0.02, 0.16), (0, 0.17)],
                  m['brass'], 32, (x, y, z1 + 0.04))
    for y in (-D / 2 - 0.05, D / 2 + 0.05):
        box(f'rail_top{y}', (W + 0.1, 0.08, 0.07), (0, y, z1 + 0.01), m['brass'], 0.02)
        box(f'rail_bot{y}', (W + 0.1, 0.06, 0.05), (0, y, z0 - 0.08), m['brass_dark'], 0.015)
    # top of the wall: a strip of ceiling with two little lit panels, like the halls' lights, and a brass throat
    box('ceiling', (W, D, 0.06), (0, 0, z1 - 0.12 + 0.03), m['plaster'], 0.01)
    for x in (-0.62, 0.62):
        box(f'panel_frame{x}', (0.5, 0.42, 0.03), (x, 0, z1 - 0.07), m['brass'], 0.01)
        p = box(f'panel{x}', (0.42, 0.34, 0.03), (x, 0, z1 - 0.06), m['panel'])
        uv_world(p, 2.0)
    box('throat', (1.35, 0.42, 0.14), (0, 0, z1 - 0.04), m['brass'], 0.03)
    # wallpaper lifting at one corner
    # the ends break up into wall cubes on a grid, sparser and drifting further out
    cell = 0.2
    for sgn in (-1, 1):
        for k in range(5):
            dens = (0.92, 0.7, 0.42, 0.22, 0.1)[k]
            for iz in range(6):
                for iy in range(4):
                    if rnd.random() > dens:
                        continue
                    drift = Vector((sgn * k * 0.05 * rnd.random(), rnd.uniform(-1, 1) * 0.03 * k,
                                    rnd.uniform(0, 0.08) * k))
                    pos = Vector((sgn * (W / 2 + cell / 2 + k * cell), -D / 2 + cell / 2 + iy * cell,
                                  z0 + 0.3 + cell / 2 + iz * cell)) + drift
                    if pos.z > z1 + 0.25:
                        continue
                    s = cell * (0.96 - 0.1 * k * rnd.random())
                    rot = (rnd.uniform(-1, 1) * 0.06 * k,) * 3
                    c = box(f'cube{sgn}{k}{iz}{iy}', (s, s, s), tuple(pos), m['paper'] if rnd.random() > 0.12 * k else m['void'],
                            0.01, 2, rot)
                    if rnd.random() < 0.06 * k:
                        box(f'glow{sgn}{k}{iz}{iy}', (s * 1.02, s * 1.02, 0.008), tuple(pos), m['seam'])
        # the baseboard and floor break up too, a little behind the wall
        for k in range(3):
            if rnd.random() < 0.8 - 0.25 * k:
                box(f'bcube{sgn}{k}', (cell * 0.9, D + 0.06, 0.26 * (1 - 0.2 * k)),
                    (sgn * (W / 2 + cell / 2 + k * cell * 1.1), 0, z0 + 0.13 + 0.03 * k), m['board'], 0.015)


def build_grip(m):
    z0, z1, r = -1.45, 0.95, 0.24
    lathe('core', [(0, z0), (r, z0), (r * 1.06, (z0 + z1) / 2), (r, z1), (0, z1)], m['leather'], 48)
    if LOW:   # the strap and wire come from the bake: a slightly fatter grip where they are
        lathe('core_wrap', [(0, z0 + 0.03), (r + 0.035, z0 + 0.03), (r * 1.06 + 0.035, (z0 + z1) / 2),
                            (r + 0.035, z1 - 0.03), (0, z1 - 0.03)], m['leather'], 16)
        build_grip_ends(m, z0, z1)
        return
    # leather strap: flat helix ribbon, solidified
    bm = bmesh.new()
    turns, n, width = 8, 8 * 48, 0.27
    prev = None
    for i in range(n + 1):
        a = i / n
        ang = a * turns * math.tau
        z = z0 + 0.06 + (z1 - z0 - 0.12) * a
        rr = r * (1 + 0.06 * math.sin(math.pi * a)) + 0.012
        radial = Vector((math.cos(ang), math.sin(ang), 0))
        c = radial * rr + Vector((0, 0, z))
        lo, hi = c - Vector((0, 0, width / 2)) - radial * 0.006, c + Vector((0, 0, width / 2)) + radial * 0.012
        vs = (bm.verts.new(lo), bm.verts.new(hi))
        if prev:
            bm.faces.new((prev[0], vs[0], vs[1], prev[1]))
        prev = vs
    me = bpy.data.meshes.new('strap')
    bm.to_mesh(me)
    bm.free()
    o = link('strap', me, [m['leather']])
    so = o.modifiers.new('thick', 'SOLIDIFY')
    so.thickness = 0.03
    so.offset = 1
    smooth_angle(o, 70)
    # brass wire in the grooves
    cu = bpy.data.curves.new('wire', 'CURVE')
    cu.dimensions = '3D'
    sp = cu.splines.new('POLY')
    sp.points.add(n)
    for i in range(n + 1):
        a = i / n
        ang = a * turns * math.tau + math.pi * 0.0
        z = z0 + 0.06 + (z1 - z0 - 0.12) * a - (z1 - z0 - 0.12) / turns / 2
        rr = r * (1 + 0.06 * math.sin(math.pi * a)) + 0.03
        sp.points[i].co = (math.cos(ang) * rr, math.sin(ang) * rr, max(z, z0 + 0.03), 1)
    cu.bevel_depth = 0.016
    cu.bevel_resolution = 3
    w = bpy.data.objects.new('wire', cu)
    bpy.context.collection.objects.link(w)
    w.data.materials.append(m['brass'])
    build_grip_ends(m, z0, z1)


def build_grip_ends(m, z0, z1):
    # collars
    lathe('collar_top', [(0, z1 - 0.05), (0.27, z1 - 0.05), (0.3, z1 - 0.02), (0.3, z1 + 0.06), (0.36, z1 + 0.09),
                         (0.36, z1 + 0.16), (0.42, z1 + 0.2), (0.42, z1 + 0.26), (0.3, z1 + 0.3), (0, z1 + 0.3)],
          m['brass'], 64)
    lathe('collar_bot', [(0, z0 + 0.05), (0.27, z0 + 0.05), (0.3, z0 + 0.02), (0.3, z0 - 0.06), (0.36, z0 - 0.09),
                         (0.36, z0 - 0.16), (0.3, z0 - 0.2), (0, z0 - 0.2)], m['brass'], 64)
    # pommel: a fluorescent starter can in brass, ribbed, amber glass end, two prongs
    zt = z0 - 0.2
    prof = [(0, zt), (0.3, zt), (0.33, zt - 0.05)]
    for i in range(5):
        zz = zt - 0.1 - i * 0.12
        prof += [(0.33, zz), (0.355, zz - 0.02), (0.355, zz - 0.05), (0.33, zz - 0.07)]
    prof += [(0.33, zt - 0.78), (0.28, zt - 0.86), (0.2, zt - 0.9), (0, zt - 0.9)]
    lathe('starter', prof, m['brass'], 64)
    lathe('glass', [(0, zt - 0.88), (0.17, zt - 0.88), (0.15, zt - 0.95), (0.08, zt - 0.99), (0, zt - 1.0)],
          m['amber'], 48)
    for x in (-0.22, 0.22):
        lathe(f'prong{x}', [(0, zt - 0.8), (0.04, zt - 0.8), (0.04, zt - 1.05), (0.06, zt - 1.08), (0.06, zt - 1.15),
                            (0.03, zt - 1.18), (0, zt - 1.18)], m['brass_dark'], 24, (x, 0, 0))


def build(m):
    build_blade(m)
    build_wall(m)
    build_grip(m)


# ============ studio and shots ============
def studio():
    sc = bpy.context.scene
    sc.render.engine = 'CYCLES'
    try:
        prefs = bpy.context.preferences.addons['cycles'].preferences
        prefs.compute_device_type = 'NONE'
    except Exception:
        pass
    sc.cycles.device = 'CPU'
    sc.cycles.samples = int(os.environ.get('SWORD_SAMPLES', '160'))
    sc.cycles.use_denoising = True
    sc.view_settings.view_transform = 'AgX'
    sc.view_settings.look = 'AgX - Medium High Contrast'
    sc.view_settings.exposure = -0.6
    w = bpy.data.worlds.new('w')
    sc.world = w
    nt = w.node_tree
    bg = nt.nodes['Background']
    bg.inputs['Color'].default_value = (0.022, 0.022, 0.026, 1)
    refl = nt.nodes.new('ShaderNodeBackground')
    tc = nt.nodes.new('ShaderNodeTexCoord')
    sep = nt.nodes.new('ShaderNodeSeparateXYZ')
    nt.links.new(tc.outputs['Generated'], sep.inputs['Vector'])
    ramp = nt.nodes.new('ShaderNodeValToRGB')
    ramp.color_ramp.elements[0].color = (0.03, 0.03, 0.035, 1)
    ramp.color_ramp.elements[1].color = (1.0, 0.98, 0.95, 1)
    ramp.color_ramp.elements[0].position = 0.45
    nt.links.new(sep.outputs['Z'], ramp.inputs['Fac'])
    nt.links.new(ramp.outputs['Color'], refl.inputs['Color'])
    refl.inputs['Strength'].default_value = 1.0
    lp = nt.nodes.new('ShaderNodeLightPath')
    mix = nt.nodes.new('ShaderNodeMixShader')
    nt.links.new(lp.outputs['Is Camera Ray'], mix.inputs['Fac'])
    nt.links.new(refl.outputs['Background'], mix.inputs[1])
    nt.links.new(bg.outputs['Background'], mix.inputs[2])
    nt.links.new(mix.outputs['Shader'], nt.nodes['World Output'].inputs['Surface'])
    lights = (((-7, -10, 9), 2600, 6, (1, 0.97, 0.92)),     # key, front left, high
              ((9, -7, 4), 900, 5, (0.9, 0.95, 1)),          # fill, front right
              ((-6, 9, 5), 2200, 3, (1, 0.95, 0.85)),        # rim, back left
              ((7, 8, 2), 1800, 3, (0.85, 0.9, 1)),          # rim, back right
              ((0, -6, -7), 400, 6, (1, 0.9, 0.75)))         # floor bounce
    for loc, e, s, col in lights:
        bpy.ops.object.light_add(type='AREA', location=loc)
        L = bpy.context.object
        L.data.energy, L.data.size, L.data.color = e, s, col
        L.rotation_euler = (Vector((0, 0, 3.0)) - Vector(loc)).to_track_quat('-Z', 'Y').to_euler()
    bpy.ops.object.camera_add()
    return sc, bpy.context.object


def shoot(sc, cam, name, target, dist, lens, yaw, pitch, res):
    if SHOTS and name not in SHOTS:
        return
    sc.render.resolution_x, sc.render.resolution_y = res
    a, p = math.radians(yaw), math.radians(pitch)
    cam.location = Vector(target) + Vector((math.sin(a) * math.cos(p), -math.cos(a) * math.cos(p), math.sin(p))) * dist
    cam.rotation_euler = (Vector(target) - cam.location).to_track_quat('-Z', 'Y').to_euler()
    cam.data.lens = lens
    cam.data.dof.use_dof = False
    sc.camera = cam
    sc.render.filepath = os.path.join(OUT, name + '.png')
    bpy.ops.render.render(write_still=True)


if __name__ == '__main__':
    ARGS = sys.argv[sys.argv.index('--') + 1:]
    TEX, OUT = os.path.abspath(ARGS[0]), os.path.abspath(ARGS[1])
    SHOTS = ARGS[2:]
    os.makedirs(OUT, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    mats = materials()
    build(mats)
    sc, cam = studio()
    shoot(sc, cam, 'band', (0.1, 0, 3.1), 3.2, 55, -28, 8, (900, 900))
    shoot(sc, cam, 'full', (0, 0, 3.6), 21, 55, -24, 6, (640, 1100))
    shoot(sc, cam, 'hilt', (0, 0, 1.0), 9.5, 55, -20, 10, (880, 1100))
    shoot(sc, cam, 'guard34', (0, 0, 1.8), 6.0, 55, -42, 18, (1100, 800))
    print('noclipped done')
