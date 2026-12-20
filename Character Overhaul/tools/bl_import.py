"""Blender: a game character as something to look at and edit.
blender -b -P bl_import.py -- <work> <who.dcm> <pictures folder> OUT.blend
Collection `game_<who>`: the game's own model on its bones (hidden). The `fine_<part>` objects: the mesh the game draws now, with its
pictures as Blender materials. Edit those, save, then bl_export.py."""
import bpy, json, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bl_char as B, dcm
from motion import rebuild


def material(name, folder):
    """Colour, roughness, metal, sheen and normal maps, as the game's shader reads them."""
    m = bpy.data.materials.get('fine_' + name)
    if m:
        return m
    m = bpy.data.materials.new('fine_' + name)
    m.use_nodes = True
    nt, p = m.node_tree, m.node_tree.nodes['Principled BSDF']

    def pic(kind, data):
        path = os.path.abspath(os.path.join(folder, '%s_%s.png' % (name, kind)))
        if not os.path.exists(path):
            return None
        t = nt.nodes.new('ShaderNodeTexImage')
        t.image = bpy.data.images.load(path, check_existing=True)
        if data:
            t.image.colorspace_settings.name = 'Non-Color'
        return t
    c, s, n = pic('c', False), pic('m', True), pic('n', True)
    if c:
        nt.links.new(c.outputs[0], p.inputs['Base Color'])
    if s:
        r = nt.nodes.new('ShaderNodeSeparateColor')
        nt.links.new(s.outputs[0], r.inputs[0])
        for i, to in ((0, 'Roughness'), (1, 'Metallic'), (2, 'Sheen Weight')):
            nt.links.new(r.outputs[i], p.inputs[to])
    if n:  # the file keeps x and y; z is worked out, y runs down the picture
        r, j, k = nt.nodes.new('ShaderNodeSeparateColor'), nt.nodes.new('ShaderNodeCombineColor'), nt.nodes.new('ShaderNodeNormalMap')
        f = nt.nodes.new('ShaderNodeMath')
        f.operation, f.inputs[0].default_value = 'SUBTRACT', 1
        nt.links.new(n.outputs[0], r.inputs[0])
        nt.links.new(r.outputs[0], j.inputs[0])
        nt.links.new(r.outputs[1], f.inputs[1])
        nt.links.new(f.outputs[0], j.inputs[1])
        j.inputs[2].default_value = 1
        nt.links.new(j.outputs[0], k.inputs['Color'])
        nt.links.new(k.outputs[0], p.inputs['Normal'])
    return m


def fine(part, level, C, W, folder):
    """The part's mesh from its controls' places `C`, put in the world by `W`."""
    l = part['lods'][level]
    P, _ = rebuild(part, level, C)
    v = l['v']
    _, first, inv = np.unique(np.c_[v['base'], np.round(v['off'] * 65536).astype(np.int64)], axis=0, return_index=True, return_inverse=True)
    inv = inv.ravel()
    T = l['tri'].astype(int)
    me = bpy.data.meshes.new('fine_' + part['name'])
    me.from_pydata(B.b(P[first] @ W[:3, :3].T + W[:3, 3]).tolist(), [], inv[T].tolist())
    uv = v['uv'][T.ravel()].astype(float)
    uv[:, 1] = 1 - uv[:, 1]
    me.uv_layers.new(name='uv').data.foreach_set('uv', uv.ravel())
    mat = np.zeros(len(T), int)
    for k, (m, a, n) in enumerate(l['runs']):
        x = material(m, folder)
        me.materials.append(x)
        mat[a // 3:(a + n) // 3] = k
    me.polygons.foreach_set('material_index', mat)
    me.polygons.foreach_set('use_smooth', [True] * len(T))
    o = bpy.data.objects.new('fine_' + part['name'], me)
    bpy.context.scene.collection.objects.link(o)
    return o


if __name__ == '__main__':
    work, path, folder, out = B.args()[:4]
    who = os.path.splitext(os.path.basename(path))[0]
    B.empty()
    _, _, meta = B.load(os.path.join(work, who))
    bpy.data.collections['game_' + who].hide_render = True
    bpy.context.view_layer.layer_collection.children['game_' + who].hide_viewport = True
    W = {b['name'].split('__')[0]: np.array(b['matrix']) for b in meta['bones']}
    for p in dcm.read(path):
        if '@' in p['name']:  # a copy's own part: made by bl_build.py, not edited here
            continue
        fine(p, 0, p['controls'], W[p['name']], folder)
    bpy.ops.wm.save_as_mainfile(filepath=os.path.abspath(out))
    print('# %s saved' % out)
