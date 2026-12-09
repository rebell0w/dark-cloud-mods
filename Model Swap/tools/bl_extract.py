"""Blender (headless) half of Model Swap: reads a downloaded model (with or without a skeleton), joins its meshes, trims it to a triangle
budget, bakes every material's colour (and alpha) onto one atlas, and writes what swap_fit.py needs.

usage: blender -b --factory-startup -P bl_extract.py -- <model: .fbx .glb .gltf .vrm .obj .blend> <out dir>
env: SWAP_ATLAS (2048), SWAP_MAX_TRIS (40000)
out: source.npz (points, normals, uv, triangles, weights[point, bone], bone heads/tails), source.json (bone names,
parents; none without a skeleton), color.png, alpha.png
"""
import json
import math
import os
import shutil
import sys
import tempfile

import bpy
import numpy as np

args = sys.argv[sys.argv.index('--') + 1:]
SRC, OUT = os.path.abspath(args[0]), os.path.abspath(args[1])
ATLAS = int(os.environ.get('SWAP_ATLAS', os.environ.get('TOAN_ATLAS', '2048')))
MAX_TRIS = int(os.environ.get('SWAP_MAX_TRIS', os.environ.get('TOAN_MAX_TRIS', '40000')))
os.makedirs(OUT, exist_ok=True)


def fail(msg):
    print('SWAP-ERROR: ' + msg)
    sys.exit(2)


# ---- import -----------------------------------------------------------------------------------------------------
ext = os.path.splitext(SRC)[1].lower()
if ext == '.blend':
    bpy.ops.wm.open_mainfile(filepath=SRC)
else:
    bpy.ops.wm.read_factory_settings(use_empty=True)
    if ext == '.fbx':
        try:
            bpy.ops.import_scene.fbx(filepath=SRC, use_anim=False)
        except Exception as e:  # the old add-on can't read some files the new importer can
            print('fbx add-on failed (%s), trying the built-in importer' % e)
            bpy.ops.wm.fbx_import(filepath=SRC)
    elif ext in ('.glb', '.gltf'):
        bpy.ops.import_scene.gltf(filepath=SRC)
    elif ext == '.vrm':  # VRM is a .glb with extra extensions the glTF importer skips
        tmp = os.path.join(tempfile.mkdtemp(), 'model.glb')
        shutil.copyfile(SRC, tmp)
        bpy.ops.import_scene.gltf(filepath=tmp)
    elif ext == '.obj':
        bpy.ops.wm.obj_import(filepath=SRC)
    else:
        fail('unsupported file type %s (use .fbx, .glb, .gltf, .vrm, .obj or .blend)' % ext)
scene = bpy.context.scene
view = bpy.context.view_layer


def lod_copy(name):
    n = name.lower()
    return any(f'lod{k}' in n or f'lod_{k}' in n for k in range(1, 6))


meshes = [o for o in scene.objects if o.type == 'MESH' and not o.hide_render and o.visible_get() and not lod_copy(o.name)
          and len(o.data.polygons) > 0]
if not meshes:
    fail('no visible mesh in the file')
arms = [o for o in scene.objects if o.type == 'ARMATURE']
used = {m.object for o in meshes for m in o.modifiers if m.type == 'ARMATURE' and m.object}
used |= {o.parent for o in meshes if o.parent and o.parent.type == 'ARMATURE'}
arm = max(used or arms, key=lambda a: len(a.data.bones)) if (used or arms) else None
if arm:
    arm.data.pose_position = 'REST'
    root = next(b.name for b in arm.data.bones if b.parent is None)
view.update()

# ---- one mesh in world space, in the skeleton's rest pose, modifiers (but the skin) applied -----------------------
bpy.ops.object.select_all(action='DESELECT')
for o in meshes:
    if o.data.users > 1:
        o.data = o.data.copy()
    if o.data.shape_keys:
        view.objects.active = o
        o.select_set(True)
        bpy.ops.object.shape_key_remove(all=True, apply_mix=True)
        o.select_set(False)
    for m in o.modifiers:
        if m.type == 'ARMATURE':
            m.show_viewport = m.show_render = False
    if arm and o.parent == arm and o.parent_type == 'BONE':  # a part carried by one bone
        g = o.vertex_groups.new(name=o.parent_bone)
        g.add(range(len(o.data.vertices)), 1.0, 'REPLACE')
    elif arm and not any(m.type == 'ARMATURE' for m in o.modifiers) and o.parent == arm:
        g = o.vertex_groups.new(name=root)
        g.add(range(len(o.data.vertices)), 1.0, 'REPLACE')
    uv = o.data.uv_layers
    if len(uv) == 0:
        uv.new(name='UVMap')
    keep = next((l for l in uv if l.active_render), uv[0])
    for l in [l for l in uv if l != keep]:
        uv.remove(l)
    uv[0].name = 'UVMap'
for o in meshes:
    o.select_set(True)
view.objects.active = meshes[0]
bpy.ops.object.convert(target='MESH')  # applies the other modifiers (mirror, subdivision...) and keeps vertex groups
for o in meshes:
    o.parent_type = 'OBJECT'
for o in list(meshes):
    mw = o.matrix_world.copy()
    o.parent = None
    o.matrix_world = mw
bpy.ops.object.join()
body = view.objects.active
bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
for m in list(body.modifiers):
    body.modifiers.remove(m)

tris = sum(len(p.vertices) - 2 for p in body.data.polygons)
if tris > MAX_TRIS:
    d = body.modifiers.new('trim', 'DECIMATE')
    d.ratio = MAX_TRIS / tris
    bpy.ops.object.modifier_apply(modifier=d.name)
    print('decimated %d -> %d triangles' % (tris, sum(len(p.vertices) - 2 for p in body.data.polygons)))


if arm is None:
    print('no skeleton: it will be fitted by its shape (for a humanoid on a humanoid, a rigged copy fits limb by limb: '
          'mixamo.com Auto-Rigger)')
view.update()

# ---- one atlas: every material's colour (and alpha) baked onto a fresh, non-overlapping UV layout -----------------
me = body.data
atlas_uv = me.uv_layers.new(name='atlas', do_init=True)  # starts as a copy of the model's own UVs
me.uv_layers['UVMap'].active_render = True
me.uv_layers.active = atlas_uv
bpy.ops.object.select_all(action='DESELECT')
body.select_set(True)
view.objects.active = body
bpy.ops.object.mode_set(mode='EDIT')
bpy.ops.mesh.select_all(action='SELECT')
bpy.ops.uv.select_all(action='SELECT')
# the artist's islands, kept whole (re-cutting a decimated mesh shatters it into noise), evened out and packed apart
if len({tuple(l.uv) for l in me.uv_layers['UVMap'].data}) < 4:
    bpy.ops.uv.smart_project(angle_limit=math.radians(66), island_margin=0.004)  # the model came with no UVs
bpy.ops.uv.average_islands_scale()
bpy.ops.uv.pack_islands(rotate=True, margin=0.003)
bpy.ops.object.mode_set(mode='OBJECT')

scene.render.engine = 'CYCLES'
scene.cycles.samples = 1
scene.cycles.device = 'CPU'
scene.render.bake.margin = 8
color = bpy.data.images.new('color', ATLAS, ATLAS, alpha=True)
alpha = bpy.data.images.new('alpha', ATLAS, ATLAS, alpha=False)
alpha.colorspace_settings.name = 'Non-Color'
if not me.materials:
    me.materials.append(bpy.data.materials.new('plain'))


def surface_source(mat):
    """(colour socket, alpha socket) of the shader the material's output shows, or None."""
    nt = mat.node_tree
    out = next((n for n in nt.nodes if n.type == 'OUTPUT_MATERIAL' and n.is_active_output), None) or \
        next((n for n in nt.nodes if n.type == 'OUTPUT_MATERIAL'), None)
    if out is None or not out.inputs['Surface'].is_linked:
        return None, None
    todo, seen = [out.inputs['Surface'].links[0].from_node], set()
    while todo:
        n = todo.pop(0)
        if n in seen:
            continue
        seen.add(n)
        for key in ('Base Color', 'Color'):
            if key in n.inputs and n.type not in ('MIX_SHADER', 'ADD_SHADER'):
                return n.inputs[key], n.inputs.get('Alpha')
        todo += [l.from_node for i in n.inputs for l in i.links]
    return None, None


rewire = []
for mat in me.materials:
    if mat is None:
        continue
    if not mat.node_tree:
        mat.use_nodes = True
    nt = mat.node_tree
    out = next((n for n in nt.nodes if n.type == 'OUTPUT_MATERIAL' and n.is_active_output), None) or \
        next((n for n in nt.nodes if n.type == 'OUTPUT_MATERIAL'), None) or nt.nodes.new('ShaderNodeOutputMaterial')
    target = nt.nodes.new('ShaderNodeTexImage')
    nt.nodes.active = target
    em = nt.nodes.new('ShaderNodeEmission')
    col, alp = surface_source(mat)
    rewire.append((mat, nt, out, target, em, col, alp))


def bake_pass(which, image):
    for mat, nt, out, target, em, col, alp in rewire:
        target.image = image
        for l in list(em.inputs['Color'].links):
            nt.links.remove(l)
        sock = col if which == 'color' else alp
        if sock is None:
            v = list(mat.diffuse_color) if which == 'color' else [1, 1, 1, 1]
            em.inputs['Color'].default_value = v if which == 'color' else (1, 1, 1, 1)
        elif sock.is_linked:
            nt.links.new(sock.links[0].from_socket, em.inputs['Color'])
        else:
            v = sock.default_value
            em.inputs['Color'].default_value = list(v) if hasattr(v, '__len__') else (v, v, v, 1)
        nt.links.new(em.outputs['Emission'], out.inputs['Surface'])
    bpy.ops.object.bake(type='EMIT', margin=8, use_clear=True)
    image.filepath_raw = os.path.join(OUT, which + '.png')
    image.file_format = 'PNG'
    image.save()


bake_pass('color', color)
if any(a is not None and (a.is_linked or a.default_value < 0.999) for *_, a in rewire):
    bake_pass('alpha', alpha)
elif os.path.exists(os.path.join(OUT, 'alpha.png')):
    os.remove(os.path.join(OUT, 'alpha.png'))

# ---- the data ----------------------------------------------------------------------------------------------------
atlas_uv = me.uv_layers['atlas']  # (the layer object changes in edit mode)
me.calc_loop_triangles()
n_loops = len(me.loops)
loop_vert = np.zeros(n_loops, np.int64)
me.loops.foreach_get('vertex_index', loop_vert)
uv = np.zeros(n_loops * 2)
atlas_uv.data.foreach_get('uv', uv)
uv = uv.reshape(-1, 2)
nrm = np.zeros(n_loops * 3)
me.corner_normals.foreach_get('vector', nrm)
nrm = nrm.reshape(-1, 3)
co = np.zeros(len(me.vertices) * 3)
me.vertices.foreach_get('co', co)
co = co.reshape(-1, 3)
tri_loops = np.zeros(len(me.loop_triangles) * 3, np.int64)
me.loop_triangles.foreach_get('loops', tri_loops)
tri_loops = tri_loops.reshape(-1, 3)
# a point per (vertex, atlas uv): seams of the atlas split vertices
key = np.c_[loop_vert, np.round(uv * 65536).astype(np.int64)]
uniq, first, inv = np.unique(key, axis=0, return_index=True, return_inverse=True)
inv = inv.reshape(-1)
pv = loop_vert[first]
points = co[pv]
normals = np.zeros((len(uniq), 3))
np.add.at(normals, inv, nrm)
normals /= np.maximum(np.linalg.norm(normals, axis=1, keepdims=True), 1e-9)
uvs = uv[first]
triangles = inv[tri_loops]

bones = [b for b in arm.data.bones] if arm else []
bone_names = [b.name for b in bones]
group_to_bone = {g.index: bone_names.index(g.name) for g in body.vertex_groups if g.name in bone_names}
W = np.zeros((len(me.vertices), len(bones)), np.float32)
for v in me.vertices:
    for g in v.groups:
        b = group_to_bone.get(g.group)
        if b is not None and bones[b].use_deform:
            W[v.index, b] += g.weight
mw = arm.matrix_world if arm else None
heads = np.array([list(mw @ b.head_local) for b in bones]).reshape(-1, 3)
tails = np.array([list(mw @ b.tail_local) for b in bones]).reshape(-1, 3)
np.savez_compressed(os.path.join(OUT, 'source.npz'), vertex=pv, points=points, normals=normals, uv=uvs, triangles=triangles,
                    weights=W[pv], heads=heads, tails=tails)
json.dump({'bones': bone_names, 'parents': [bone_names.index(b.parent.name) if b.parent else -1 for b in bones],
           'deform': [b.use_deform for b in bones], 'source': SRC},
          open(os.path.join(OUT, 'source.json'), 'w'), indent=1)
print('SWAP-OK %d points, %d triangles, %d bones' % (len(points), len(triangles), len(bones)))
