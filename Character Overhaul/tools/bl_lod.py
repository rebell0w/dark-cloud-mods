"""Blender: level-of-detail meshes. blender -b MODEL.blend -P bl_lod.py -- OUT.blend 0.5 0.25 ... adds <object>_lod1, _lod2 ...
The exporter uses reduce() for the far level of a part that was changed."""
import bpy, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))


def joined(objs, name):
    """One evaluated mesh of these objects, in world space; None when there are none."""
    import bmesh
    if not objs:
        return None
    deps, bm = bpy.context.evaluated_depsgraph_get(), bmesh.new()
    me = bpy.data.meshes.new(name)
    mats = []
    for o in objs:
        m = bpy.data.meshes.new_from_object(o.evaluated_get(deps))
        m.transform(o.matrix_world)
        if not m.uv_layers:
            raise SystemExit('%s has no uv map' % o.name)
        m.uv_layers.active.name = 'uv'
        at = [0] * max(len(m.materials), 1)
        for i, x in enumerate(m.materials):
            key = x.name.split('.')[0].removeprefix('fine_') if x else ''
            if key not in mats:
                mats.append(key)
                me.materials.append(x)
            at[i] = mats.index(key)
        for f in m.polygons:
            f.material_index = at[min(f.material_index, len(at) - 1)]
        if len(objs) == 1:  # as it is: joining drops doubled faces (the two sides of a strap)
            return m
        bm.from_mesh(m)
    bm.to_mesh(me)
    bm.free()
    return me


def reduce(me, ratio):
    """A mesh with about `ratio` of the triangles; uv seams and open edges keep their line."""
    o = bpy.data.objects.new('lod', me.copy())
    bpy.context.scene.collection.objects.link(o)
    m = o.modifiers.new('d', 'DECIMATE')
    m.ratio, m.use_collapse_triangulate = max(min(ratio, 1), .01), True
    out = bpy.data.meshes.new_from_object(o.evaluated_get(bpy.context.evaluated_depsgraph_get()))
    bpy.data.objects.remove(o)
    return out


if __name__ == '__main__':
    a = sys.argv[sys.argv.index('--') + 1:]
    for o in [x for x in bpy.data.objects if x.type == 'MESH' and '_lod' not in x.name]:
        for k, r in enumerate(a[1:], 1):
            me = reduce(joined([o], o.name), float(r))
            n = bpy.data.objects.new('%s_lod%d' % (o.name, k), me)
            bpy.context.scene.collection.objects.link(n)
            print('# %s: %d triangles' % (n.name, len(me.polygons)))
    bpy.ops.wm.save_as_mainfile(filepath=os.path.abspath(a[0]))
