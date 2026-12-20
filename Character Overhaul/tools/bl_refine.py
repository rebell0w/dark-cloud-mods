"""Geometry work shared by the characters (inside Blender): weld, quads, smooth surfaces through the game's own points,
thickness, and a few modelled shapes."""
import bpy, bmesh, math
import numpy as np
from mathutils import Vector, Matrix


def active(o):
    for x in bpy.context.selected_objects:
        x.select_set(False)
    o.select_set(True)
    bpy.context.view_layer.objects.active = o


def coords(me):
    P = np.zeros(len(me.vertices) * 3)
    me.vertices.foreach_get('co', P)
    return P.reshape(-1, 3)


def set_coords(me, P):
    me.vertices.foreach_set('co', np.asarray(P, float).reshape(-1))
    me.update()


def join(objs, name):
    """One object of several (vertex groups merged by name)."""
    objs = [o for o in objs if o]
    for o in bpy.context.selected_objects:
        o.select_set(False)
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    if len(objs) > 1:
        bpy.ops.object.join()
    objs[0].name = objs[0].data.name = name
    return objs[0]


def weld(o, dist=2e-3, quads=True):
    """Doubles gone (the disc splits points at every seam), doubled faces gone, triangles paired into quads, faces turned out."""
    bm = bmesh.new()
    bm.from_mesh(o.data)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=dist)
    bmesh.ops.dissolve_degenerate(bm, edges=bm.edges, dist=1e-4)
    seen, twin = set(), []
    for f in bm.faces:
        k = tuple(sorted(v.index for v in f.verts))
        if k in seen:
            twin.append(f)
        seen.add(k)
    if twin:
        bmesh.ops.delete(bm, geom=twin, context='FACES_ONLY')
    loose = [v for v in bm.verts if not v.link_faces]
    bmesh.ops.delete(bm, geom=loose, context='VERTS')
    if quads:
        bmesh.ops.join_triangles(bm, faces=bm.faces, cmp_seam=False, cmp_sharp=False, cmp_uvs=True, cmp_materials=True,
                                 angle_face_threshold=math.radians(50), angle_shape_threshold=math.radians(65))
    bm.to_mesh(o.data)
    bm.free()
    for p in o.data.polygons:
        p.use_smooth = True
    return o


def evaluated(o):
    dg = bpy.context.evaluated_depsgraph_get()
    e = o.evaluated_get(dg)
    return bpy.data.meshes.new_from_object(e, preserve_all_data_layers=True, depsgraph=dg)


def bake_mods(o):
    me = evaluated(o)
    old = o.data
    o.modifiers.clear()
    o.data = me
    bpy.data.meshes.remove(old)
    return o


def smooth(o, level=2, through=.9, rounds=5, limit=.35, crease=None, uv='PRESERVE_BOUNDARIES'):
    """Subdivided `level` times; the curved surface is pulled back through the points it came from (`through` of the way), so
    the body keeps its size. `limit`: the farthest a point may be moved for that, as a share of its edges' length.
    `crease`: a function (edge) -> 0..1 for edges that stay sharp."""
    me = o.data
    if crease:
        bm = bmesh.new()
        bm.from_mesh(me)
        lay = bm.edges.layers.float.get('crease_edge') or bm.edges.layers.float.new('crease_edge')
        for e in bm.edges:
            e[lay] = crease(e)
        bm.to_mesh(me)
        bm.free()
    P0 = coords(me)
    n = len(P0)
    E = np.zeros(len(me.edges) * 2, int)
    me.edges.foreach_get('vertices', E)
    E = E.reshape(-1, 2)
    L = np.linalg.norm(P0[E[:, 0]] - P0[E[:, 1]], axis=1)
    reach, cnt = np.zeros(n), np.zeros(n)
    for k in (0, 1):
        np.add.at(reach, E[:, k], L)
        np.add.at(cnt, E[:, k], 1)
    reach = reach / np.maximum(cnt, 1) * limit
    m = o.modifiers.new('s', 'SUBSURF')
    m.levels = m.render_levels = 1
    m.use_limit_surface, m.uv_smooth, m.boundary_smooth = True, uv, 'PRESERVE_CORNERS'
    m.use_creases = True
    P = P0.copy()
    for _ in range(rounds):
        ev = evaluated(o)
        S = coords(ev)[:n]
        bpy.data.meshes.remove(ev)
        P = P + (P0 - S) * .8
        d = P - P0
        l = np.linalg.norm(d, axis=1)
        P = P0 + d * np.minimum(1, reach / np.maximum(l, 1e-9))[:, None]
        set_coords(me, P)
    set_coords(me, P0 + (P - P0) * through)
    m.levels = m.render_levels = level
    return bake_mods(o)


def thicken(o, t, offset=-1, rim=True):
    m = o.modifiers.new('t', 'SOLIDIFY')
    m.thickness, m.offset, m.use_rim, m.use_even_offset, m.thickness_clamp = t, offset, rim, True, 1.0
    return bake_mods(o)


def bevel(o, w, seg=2, angle=35):
    m = o.modifiers.new('b', 'BEVEL')
    m.width, m.segments, m.limit_method, m.angle_limit, m.harden_normals = w, seg, 'ANGLE', math.radians(angle), False
    return bake_mods(o)
