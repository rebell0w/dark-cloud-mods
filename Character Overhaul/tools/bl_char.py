"""Blender side of the character tools (run inside Blender, or import from another script there).
load(base) builds the model charlib.save_npz wrote: one object a part, the game's bones as an armature, weights as vertex
groups. Blender's axes: the game's (x, y, z) is (x, -z, y), so a character stands up and looks along -Y."""
import bpy, json, math, os, sys
import numpy as np
from mathutils import Matrix, Vector

C = Matrix(((1, 0, 0, 0), (0, 0, -1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))


def b(v):
    v = np.asarray(v, float)
    return np.stack([v[..., 0], -v[..., 2], v[..., 1]], -1)


def g(v):
    v = np.asarray(v, float)
    return np.stack([v[..., 0], v[..., 2], -v[..., 1]], -1)


def collection(name):
    c = bpy.data.collections.get(name)
    if not c:
        c = bpy.data.collections.new(name)
        bpy.context.scene.collection.children.link(c)
    return c


def picture_material(name, path, alpha=True):
    m = bpy.data.materials.get(name)
    if m:
        return m
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    n, l = m.node_tree.nodes, m.node_tree.links
    s = n['Principled BSDF']
    s.inputs['Roughness'].default_value = .85
    s.inputs['Specular IOR Level'].default_value = .2
    if path and os.path.exists(path):
        t = n.new('ShaderNodeTexImage')
        t.image = bpy.data.images.load(path, check_existing=True)
        l.new(t.outputs['Color'], s.inputs['Base Color'])
        if alpha:
            l.new(t.outputs['Alpha'], s.inputs['Alpha'])
    return m


def mesh_object(name, P, T, UV=None, mat=None, coll=None, groups=None, W=None):
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(p) for p in b(P)], [], [tuple(int(i) for i in t) for t in T])
    if UV is not None:
        uv = me.uv_layers.new(name='UVMap')
        UV = np.asarray(UV)
        loops = np.zeros(len(me.loops), int)
        me.loops.foreach_get('vertex_index', loops)
        uv.data.foreach_set('uv', np.c_[UV[loops, 0], 1 - UV[loops, 1]].astype(np.float32).reshape(-1))
    if mat:
        me.materials.append(mat)
    o = bpy.data.objects.new(name, me)
    (coll or bpy.context.scene.collection).objects.link(o)
    if groups:
        for k, gname in enumerate(groups):
            vg = o.vertex_groups.new(name=gname)
            for v in np.nonzero(W[:, k] > 1e-4)[0]:
                vg.add([int(v)], float(W[v, k]), 'REPLACE')
    return o


def armature(meta, coll):
    a = bpy.data.armatures.new(meta['who'] + '_bones')
    o = bpy.data.objects.new(meta['who'] + '_bones', a)
    coll.objects.link(o)
    bpy.context.view_layer.objects.active = o
    bpy.ops.object.mode_set(mode='EDIT')
    for e in meta['bones']:
        k = a.edit_bones.new(e['name'])
        M = C @ Matrix(e['matrix'])
        k.head, k.tail = M.translation, M.translation + Vector((0, 0, .4))
        r = M.to_3x3()
        if abs(r.determinant()) > 1e-6:
            r.normalize()
            m = r.to_4x4()
            m.translation = M.translation
            k.matrix = m
            k.length = .4
        if e['parent'] and e['parent'] in a.edit_bones:
            k.parent = a.edit_bones[e['parent']]
    bpy.ops.object.mode_set(mode='OBJECT')
    o.show_in_front = True
    return o


def load(base, textures=None, bones=True):
    """{part key: object}, armature, meta"""
    meta, z = json.load(open(base + '.json')), np.load(base + '.npz')
    coll = collection('game_' + meta['who'])
    out = {}
    root = textures or meta['data']
    for k, p in enumerate(meta['parts']):
        m = picture_material(p['material'], os.path.join(root, p['picture']) if p['picture'] else None)
        out[p['node'] + ':' + p['material']] = mesh_object(p['node'] + ':' + p['material'], z['%d_P' % k], z['%d_T' % k], z['%d_UV' % k], m,
                                                           coll, p['groups'], z['%d_W' % k])
    return out, armature(meta, coll) if bones else None, meta


def stage(size=900, sun=2.6, sky=.75):
    s = bpy.context.scene
    s.render.engine = 'BLENDER_EEVEE'
    s.render.resolution_x = s.render.resolution_y = size
    s.view_settings.view_transform = 'Standard'
    w = bpy.data.worlds.new('w')
    s.world = w
    w.use_nodes = True
    bg = w.node_tree.nodes['Background'].inputs
    bg[0].default_value, bg[1].default_value = (.50, .56, .64, 1), sky
    for rot, power, col in (((48, 0, -38), sun, (1, .95, .86)), ((60, 0, 140), sun * .35, (.7, .8, 1))):
        L = bpy.data.lights.new('sun', 'SUN')
        L.energy, L.color, L.angle = power, col, .05
        o = bpy.data.objects.new('sun', L)
        o.rotation_euler = [math.radians(x) for x in rot]
        s.collection.objects.link(o)
    c = bpy.data.cameras.new('cam')
    c.type = 'ORTHO'
    o = bpy.data.objects.new('cam', c)
    s.collection.objects.link(o)
    s.camera = o
    return s


def shoot(path, centre, size, yaw=0, pitch=0):
    """centre in game space; yaw 0 from the front, 90 from the character's left."""
    s, o = bpy.context.scene, bpy.context.scene.camera
    y, p = math.radians(yaw), math.radians(pitch)
    d = Vector((math.sin(y) * math.cos(p), -math.cos(y) * math.cos(p), math.sin(p)))
    o.location = Vector(b(centre)) + d * 60
    o.rotation_euler = (math.radians(90) - p, 0, y)
    o.data.ortho_scale, o.data.clip_end = size, 200
    s.render.filepath = os.path.abspath(path)
    bpy.ops.render.render(write_still=True)


def args():
    return sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []


def empty():
    bpy.ops.wm.read_factory_settings(use_empty=True)
