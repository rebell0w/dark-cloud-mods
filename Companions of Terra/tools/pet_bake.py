"""Blender side of a sculpted companion (pet_shapes.py): previews, then the game model: the fine sculpt thinned to a
budget, unwrapped, its paint baked into one picture and its creases' shade (ambient occlusion) into another.

usage: blender -b --python pet_bake.py -- <hi.npz> <out dir> [preview|bake] [triangles]
preview: <out>/look_side.png, look_front.png, look_face.png, look_back.png from the fine sculpt's paint.
bake:    <out>/albedo.png, ao.png (1024) and lo.npz (points in game space, normals, uv, triangles), plus
         <out>/game_*.png previews of the thinned model with its pictures.
"""
import math
import os
import sys

import bpy
import numpy as np
from mathutils import Vector

args = sys.argv[sys.argv.index('--') + 1:]
HI, OUT = args[0], args[1]
MODE = args[2] if len(args) > 2 else 'preview'
BUDGET = int(args[3]) if len(args) > 3 else 7000
SIZE = 1024
os.makedirs(OUT, exist_ok=True)


def to_blender(P):  # game: y up, +z forward -> Blender: z up, -y forward
    return np.stack([P[:, 0], -P[:, 2], P[:, 1]], 1)


def to_game(P):
    return np.stack([P[:, 0], P[:, 2], -P[:, 1]], 1)


def linear(c):
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
d = np.load(HI)
V, T, C = to_blender(d['points'].astype(np.float64)), d['triangles'], d['colour']
me = bpy.data.meshes.new('hi')
me.vertices.add(len(V))
me.vertices.foreach_set('co', V.astype(np.float32).ravel())
me.loops.add(len(T) * 3)
me.loops.foreach_set('vertex_index', T.astype(np.int32).ravel())
me.polygons.add(len(T))
me.polygons.foreach_set('loop_start', np.arange(0, len(T) * 3, 3, dtype=np.int32))
me.update()
me.validate()
me.polygons.foreach_set('use_smooth', np.ones(len(me.polygons), bool))
attr = me.color_attributes.new('Color', 'FLOAT_COLOR', 'POINT')
attr.data.foreach_set('color', np.c_[linear(C), np.ones(len(C))].astype(np.float32).ravel())
me.color_attributes.active_color = attr
hi = bpy.data.objects.new('hi', me)
sc.collection.objects.link(hi)


def frame_of(objs, pick=None):
    pts = np.concatenate([np.array([o.matrix_world @ v.co for v in o.data.vertices]) for o in objs])
    if pick is not None:
        pts = pick(pts)
    return pts.min(0), pts.max(0)


def render(path, objs, view, colour='VERTEX', size=640):
    for o in sc.objects:
        o.hide_render = o.type == 'MESH' and o not in objs
    if view == 'face':  # the front of the head
        lo, hi_ = frame_of(objs, lambda p: p[p[:, 1] < p[:, 1].min() + 1.9])
        lo[2] = max(lo[2], hi_[2] - 1.9)
    else:
        lo, hi_ = frame_of(objs)
    lo, hi_ = Vector(lo), Vector(hi_)
    mid = (lo + hi_) / 2
    span = max(hi_ - lo) * (1.25 if view == 'face' else 1.1)
    cam = bpy.data.cameras.new('cam')
    cam.type = 'ORTHO'
    cam.ortho_scale = span
    co = bpy.data.objects.new('cam', cam)
    sc.collection.objects.link(co)
    way = {'side': Vector((1.5, -0.05, 0.12)), 'front': Vector((0.95, -1.3, 0.45)), 'face': Vector((0.55, -1.5, 0.25)),
           'back': Vector((-0.8, 1.4, 0.6))}[view]
    co.location = mid + way.normalized() * span * 3
    co.rotation_euler = (mid - co.location).to_track_quat('-Z', 'Y').to_euler()
    cam.clip_end = span * 10
    sc.camera = co
    sc.render.engine = 'BLENDER_WORKBENCH'
    sc.display.shading.light = 'STUDIO'
    sc.display.shading.color_type = colour
    sc.display.shading.show_cavity = False
    sc.view_settings.view_transform = 'Standard'
    sc.world = sc.world or bpy.data.worlds.new('w')
    sc.world.color = (0.45, 0.5, 0.55)
    sc.render.resolution_x = sc.render.resolution_y = size
    sc.render.filepath = path
    bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(co)


if MODE == 'preview':
    for view in ('side', 'front', 'face', 'back'):
        render(os.path.join(OUT, 'look_%s.png' % view), [hi], view)
    sys.exit(0)

# ---- the game model: thinned, unwrapped, baked ------------------------------------------------------------------
lo_me = me.copy()
lo = bpy.data.objects.new('lo', lo_me)
sc.collection.objects.link(lo)
mod = lo.modifiers.new('thin', 'DECIMATE')
mod.decimate_type = 'COLLAPSE'
mod.ratio = min(1.0, BUDGET / len(lo_me.polygons))
mod.use_symmetry = False
bpy.context.view_layer.objects.active = lo
bpy.ops.object.select_all(action='DESELECT')
lo.select_set(True)
bpy.ops.object.modifier_apply(modifier='thin')
for c in list(lo_me.color_attributes):
    lo_me.color_attributes.remove(c)
bpy.ops.object.mode_set(mode='EDIT')
bpy.ops.mesh.select_all(action='SELECT')
bpy.ops.uv.smart_project(angle_limit=math.radians(60), island_margin=0.004, area_weight=0.0, scale_to_bounds=False)
bpy.ops.uv.pack_islands(rotate=True, margin=0.004)
bpy.ops.object.mode_set(mode='OBJECT')

sc.render.engine = 'CYCLES'
prefs = bpy.context.preferences.addons['cycles'].preferences
for kind in ('OPTIX', 'CUDA'):
    try:
        prefs.compute_device_type = kind
        prefs.get_devices()
        if any(dv.type == kind for dv in prefs.devices):
            for dv in prefs.devices:
                dv.use = dv.type == kind
            sc.cycles.device = 'GPU'
            break
    except TypeError:
        continue


def target_image(name):
    img = bpy.data.images.new(name, SIZE, SIZE, alpha=False)
    m = bpy.data.materials.new('lo_' + name)
    m.use_nodes = True
    n = m.node_tree.nodes.new('ShaderNodeTexImage')
    n.image = img
    m.node_tree.nodes.active = n
    lo_me.materials.clear()
    lo_me.materials.append(m)
    return img


# the paint: the fine sculpt's colours, shining, onto the thinned model
src = bpy.data.materials.new('paint')
src.use_nodes = True
nt = src.node_tree
nt.nodes.clear()
a = nt.nodes.new('ShaderNodeVertexColor')
a.layer_name = 'Color'
e = nt.nodes.new('ShaderNodeEmission')
o = nt.nodes.new('ShaderNodeOutputMaterial')
nt.links.new(a.outputs['Color'], e.inputs['Color'])
nt.links.new(e.outputs['Emission'], o.inputs['Surface'])
me.materials.append(src)
img = target_image('albedo')
sc.cycles.samples = 4
bpy.ops.object.select_all(action='DESELECT')
hi.select_set(True)
lo.select_set(True)
bpy.context.view_layer.objects.active = lo
bpy.ops.object.bake(type='EMIT', use_selected_to_active=True, cage_extrusion=0.06, max_ray_distance=0.15, margin=16,
                    use_clear=True)
img.filepath_raw = os.path.join(OUT, 'albedo.png')
img.file_format = 'PNG'
img.save()
# the creases' shade, on the thinned model alone
hi.hide_render = True
ao = target_image('ao')
sc.cycles.samples = 128
sc.world = sc.world or bpy.data.worlds.new('w')
bpy.ops.object.select_all(action='DESELECT')
lo.select_set(True)
bpy.ops.object.bake(type='AO', margin=16, use_clear=True)
ao.filepath_raw = os.path.join(OUT, 'ao.png')
ao.file_format = 'PNG'
ao.save()

# the model out, one point a corner's (point, uv), smooth normals
lo_me.calc_loop_triangles() if hasattr(lo_me, 'calc_loop_triangles') else None
tris = lo_me.loop_triangles
nt_ = len(tris)
loops = np.zeros(nt_ * 3, np.int32)
tris.foreach_get('loops', loops)
vi = np.zeros(len(lo_me.loops), np.int32)
lo_me.loops.foreach_get('vertex_index', vi)
uv = np.zeros(len(lo_me.loops) * 2, np.float32)
lo_me.uv_layers.active.data.foreach_get('uv', uv)
uv = uv.reshape(-1, 2)
co = np.zeros(len(lo_me.vertices) * 3, np.float32)
lo_me.vertices.foreach_get('co', co)
co = co.reshape(-1, 3)
vn = np.zeros(len(lo_me.vertices) * 3, np.float32)
lo_me.vertices.foreach_get('normal', vn)
vn = vn.reshape(-1, 3)
key = np.c_[vi[loops], np.round(uv[loops] * 65536).astype(np.int64)]
uniq, first, inv = np.unique(key, axis=0, return_index=True, return_inverse=True)
corner = loops[first]
np.savez(os.path.join(OUT, 'lo.npz'), points=to_game(co[vi[corner]].astype(np.float64)).astype(np.float32),
         normals=to_game(vn[vi[corner]].astype(np.float64)).astype(np.float32),
         uv=np.c_[uv[corner, 0], 1 - uv[corner, 1]].astype(np.float32), triangles=inv.reshape(-1, 3).astype(np.int32),
         welded=vi[corner].astype(np.int32))
print('lo: %d triangles, %d points (%d welded)' % (nt_, len(uniq), len(lo_me.vertices)))
