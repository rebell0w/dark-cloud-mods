"""Builds the Backrooms' entities: four of the game's monsters copied under their own names (dun/monstor/btw_<name>),
so the real ones elsewhere stay as they are, and every body part of each copy remodelled in Blender. The game keeps
their skeletons, motions, scripts and hit spheres; backrooms.cpp loads the copies on Backrooms levels only.

    blender -b --factory-startup -P make_entities.py -- <game data folder> <mod folder>

  Faceling   the Mummy's body: a plain person, shirt and slacks, no face at all
  Smiler     the Ghost: pitch black, two white eyes and a wide white grin
  Hound      the Werewolf: gaunt, pale and hairless, black eyes and mouth
  the Stilt  Living Armor (the boss, drawn 1.7 times bigger by the game): black limbs as thin as poles, a pale mask

Each part becomes the convex hull of the game's part (thinned across its length for the gaunt ones), coloured by
which bone it hangs from, in vertex colours over a white picture (the parts name their monster's own texture,
which the Backrooms code swaps for textures/backrooms/white.png). Faces are extra triangles on the head's front.
Writes into <mod folder>/data:
  dun/monstor/btw_<name>.chr, .gltf, .gltf.bin, .game.json    the copy
  btw_entities.models.json                                   indexes it
  textures/dun/monstor/btw_<name>-*.json                     its baked texture documents under the copy's tags
  dun/monstor/btw_<name>.mod.gltf                            the remodelled parts
"""
import json
import os
import shutil
import sys

import bmesh
import bpy
import numpy as np
from mathutils import Matrix, Vector

# monster file: (style, thinning across a part's length, the texture name its parts draw with)
ENTITIES = {
    'e50a': ('faceling', 0.7, 'e50a01'),
    'e42a': ('smiler', 1.0, 'e42a01'),
    'e07a': ('hound', 0.7, 'e07a01'),
    'e55a': ('stilt', 0.3, 'e55a01'),
}
PREFIX = 'btw_'
HIDE = {'grid1'}  # the Living Armor's shield
SKIN, PALE = (0.86, 0.74, 0.64), (0.80, 0.77, 0.74)
BLACK, WHITE = (0.04, 0.04, 0.05), (1.0, 1.0, 1.0)
# per style, per body region: a colour, or None to hide the part
COLOURS = {
    'faceling': {'head': SKIN, 'hand': SKIN, 'arm': (0.78, 0.80, 0.84), 'torso': (0.78, 0.80, 0.84),
                 'leg': (0.24, 0.24, 0.27), 'foot': (0.08, 0.07, 0.07), 'other': None},
    'smiler': {'head': BLACK, 'hand': BLACK, 'arm': BLACK, 'torso': BLACK, 'leg': BLACK, 'foot': BLACK,
               'other': BLACK},
    'hound': {'head': PALE, 'hand': (0.55, 0.52, 0.50), 'arm': PALE, 'torso': PALE, 'leg': PALE, 'foot': PALE,
              'other': None},
    'stilt': {'head': (0.88, 0.86, 0.80), 'hand': BLACK, 'arm': BLACK, 'torso': BLACK, 'leg': BLACK, 'foot': BLACK,
              'other': BLACK, 'weapon': None, 'shield': None},
}


def region(ob):
    """The body region a part hangs from, by the nearest bone name above it."""
    p = ob
    while p is not None:
        n = p.name.split('.')[0].lower()
        if n in ('weapon',):
            return 'weapon'
        if n in ('head', 'face', 'jaw', 'ago', 'neck') or n.startswith(('mimi', 'r_mimi', 'l_mimi')):
            return 'head'
        if n.endswith(('hand', '_te')) or n in ('l_te', 'r_te'):
            return 'hand'
        if n.endswith(('_arm', '_farm', '_sdr')):
            return 'arm'
        if n.endswith(('_foot', '_toe')):
            return 'foot'
        if n.endswith(('_leg', '_upleg')) or n == 'hip':
            return 'leg'
        if n in ('spine', 'body', 'tail') or n.startswith(('s_', 'tail')) or n.endswith('skirt'):
            return 'torso'
        p = p.parent
    return 'other'


def copy_monster(data, mod_data, name):
    """The monster's pack, bundle and sidecar under btw_<name>, its index entries and texture documents."""
    src = os.path.join(data, 'dun', 'monstor')
    out = os.path.join(mod_data, 'dun', 'monstor')
    os.makedirs(out, exist_ok=True)
    new = PREFIX + name
    shutil.copyfile(os.path.join(src, name + '.chr'), os.path.join(out, new + '.chr'))
    shutil.copyfile(os.path.join(src, name + '.gltf.bin'), os.path.join(out, new + '.gltf.bin'))
    shutil.copyfile(os.path.join(src, name + '.game.json'), os.path.join(out, new + '.game.json'))
    with open(os.path.join(src, name + '.gltf'), encoding='utf-8') as f:
        doc = json.load(f)
    for buf in doc.get('buffers', []):
        if buf.get('uri') == name + '.gltf.bin':
            buf['uri'] = new + '.gltf.bin'
    with open(os.path.join(out, new + '.gltf'), 'w', encoding='utf-8') as f:
        json.dump(doc, f, separators=(',', ':'))
    with open(os.path.join(data, 'models.json'), encoding='utf-8') as f:
        index = json.load(f)
    old_key, new_key = f'dun/monstor/{name}.chr/', f'dun/monstor/{new}.chr/'
    added = {}
    for key, entry in index.items():
        if key.startswith(old_key):
            entry = dict(entry)
            if entry.get('bundle') == f'dun/monstor/{name}.gltf':
                entry['bundle'] = f'dun/monstor/{new}.gltf'
            added[new_key + key[len(old_key):]] = entry
    tex = os.path.join(data, 'textures', 'dun', 'monstor')
    tex_out = os.path.join(mod_data, 'textures', 'dun', 'monstor')
    os.makedirs(tex_out, exist_ok=True)
    for f in os.listdir(tex):
        if not f.startswith(name + '-') or not f.endswith('.json'):
            continue
        leaf, old = f[len(name) + 1:-5].rsplit('-', 1)
        member, ext = leaf.rsplit('_', 1)
        if source_tag(f'dun/monstor/{name}.chr/{member}.{ext}') != old:
            continue
        tag = source_tag(f'dun/monstor/{new}.chr/{member}.{ext}')
        with open(os.path.join(tex, f), encoding='utf-8') as s:
            text = s.read()
        with open(os.path.join(tex_out, f'{new}-{leaf}-{tag}.json'), 'w', encoding='utf-8') as d:
            d.write(text.replace(old, tag))
    return added


def source_tag(alias):
    """The engine's Dc1SourceTag: FNV-1a 64 of a texture's source path, which names its baked documents."""
    h = 0xcbf29ce484222325
    for b in alias.encode():
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return f'{h:016x}'


def hull(points, thin):
    """The convex hull of points (world), squeezed across its longest axis by thin: (verts, faces)."""
    pts = np.array([tuple(p) for p in points])
    centre = pts.mean(axis=0)
    if thin < 1.0 and len(pts) > 3:
        _, _, vt = np.linalg.svd(pts - centre, full_matrices=False)
        axis = vt[0]
        along = (pts - centre) @ axis
        pts = centre + np.outer(along, axis) + (pts - centre - np.outer(along, axis)) * thin
    bm = bmesh.new()
    for p in pts:
        bm.verts.new(p)
    try:
        bmesh.ops.convex_hull(bm, input=bm.verts)
    except RuntimeError:
        pass
    for v in [v for v in bm.verts if not v.link_faces]:
        bm.verts.remove(v)
    verts = [Vector(v.co) for v in bm.verts]
    idx = {v: i for i, v in enumerate(bm.verts)}
    faces = [[idx[v] for v in f.verts] for f in bm.faces]
    bm.free()
    return verts, faces


def face_marks(style, lo, hi):
    """Triangles (world points, colour) for a head whose box is lo..hi, on its front (-y)."""
    w, h = hi.x - lo.x, hi.z - lo.z
    cx, cz, y = (lo.x + hi.x) / 2, (lo.z + hi.z) / 2, lo.y - 0.15
    tris = []

    def quad(a, b, c, d, col):
        tris.append(((a, b, c), col))
        tris.append(((a, c, d), col))

    def diamond(x, z, rx, rz, col):
        quad(Vector((x - rx, y, z)), Vector((x, y, z - rz)), Vector((x + rx, y, z)), Vector((x, y, z + rz)), col)

    if style == 'smiler':
        for s in (-1, 1):
            diamond(cx + s * w * 0.2, cz + h * 0.15, w * 0.09, h * 0.07, WHITE)
        # a crescent grin: a curved band of quads, wide and thin, corners turned up
        n = 10
        for i in range(n):
            a0, a1 = i / n * 2 - 1, (i + 1) / n * 2 - 1
            pts = []
            for a in (a0, a1):
                x = cx + a * w * 0.38
                z = cz - h * 0.12 + (a * a) * h * 0.18
                pts.append((x, z))
            (x0, z0), (x1, z1) = pts
            t0 = h * 0.07 * (1 - abs(a0) ** 2) + h * 0.01
            t1 = h * 0.07 * (1 - abs(a1) ** 2) + h * 0.01
            quad(Vector((x0, y, z0)), Vector((x1, y, z1)), Vector((x1, y, z1 - t1)), Vector((x0, y, z0 - t0)), WHITE)
    elif style == 'hound':
        for s in (-1, 1):
            diamond(cx + s * w * 0.18, cz + h * 0.18, w * 0.08, h * 0.08, BLACK)
        quad(Vector((cx - w * 0.22, y, cz - h * 0.12)), Vector((cx + w * 0.22, y, cz - h * 0.12)),
             Vector((cx + w * 0.16, y, cz - h * 0.3)), Vector((cx - w * 0.16, y, cz - h * 0.3)), BLACK)
    elif style == 'stilt':
        for s in (-1, 1):
            diamond(cx + s * w * 0.2, cz + h * 0.12, w * 0.11, h * 0.14, BLACK)
        diamond(cx, cz - h * 0.28, w * 0.07, h * 0.12, BLACK)
    return tris


def remodel(style, thin, texture):
    """Every mesh part of the open scene rebuilt in place (same object, same transform)."""
    colours = COLOURS[style]
    mat = bpy.data.materials.new(texture)
    parts = [ob for ob in bpy.context.scene.objects if ob.type == 'MESH']
    heads = [ob for ob in parts if region(ob) == 'head']
    head = max(heads, key=lambda ob: ob.dimensions.length) if heads else None
    stats = {}
    for ob in parts:
        reg = region(ob)
        col = None if ob.name.split('.')[0] in HIDE else colours.get(reg, colours['other'])
        stats[reg] = stats.get(reg, 0) + 1
        world = ob.matrix_world.copy()
        inv = world.inverted()
        me = ob.data
        bm = bmesh.new()
        layer = bm.loops.layers.float_color.new('Color')
        if col is None or not me.vertices:
            # hidden: one speck (a part whose points are the game's would stay the game's)
            vs = [bm.verts.new((0, 0, 0)), bm.verts.new((0.001, 0, 0)), bm.verts.new((0, 0.001, 0))]
            f = bm.faces.new(vs)
            for loop in f.loops:
                loop[layer] = (0, 0, 0, 1)
        else:
            pts = [world @ v.co for v in me.vertices]
            verts, faces = hull(pts, 1.0 if reg in ('head', 'hand') else thin)
            bv = [bm.verts.new(inv @ v) for v in verts]
            for fi in faces:
                try:
                    f = bm.faces.new([bv[i] for i in fi])
                except ValueError:
                    continue
                f.normal_update()
                n = (world.to_3x3() @ f.normal).normalized()
                k = 0.72 + 0.28 * max(0.0, n.z)
                for loop in f.loops:
                    loop[layer] = (col[0] * k, col[1] * k, col[2] * k, 1.0)
            if ob is head:
                lo = Vector([min(p[i] for p in verts) for i in range(3)])
                hi = Vector([max(p[i] for p in verts) for i in range(3)])
                for tri, c in face_marks(style, lo, hi):
                    f = bm.faces.new([bm.verts.new(inv @ p) for p in tri])
                    for loop in f.loops:
                        loop[layer] = (*c, 1.0)
        me.clear_geometry()
        bm.to_mesh(me)
        bm.free()
        me.color_attributes.active_color_name = 'Color'
        me.materials.clear()
        me.materials.append(mat)
        for poly in me.polygons:
            poly.use_smooth = False
    return stats


def preview(path):
    """A three-quarter front view of the open scene, in its vertex colours."""
    sc = bpy.context.scene
    pts = [o.matrix_world @ Vector(c) for o in sc.objects if o.type == 'MESH' for c in o.bound_box]
    lo = Vector([min(p[i] for p in pts) for i in range(3)])
    hi = Vector([max(p[i] for p in pts) for i in range(3)])
    size = max(hi - lo) * 1.2
    cam = bpy.data.cameras.new('preview')
    cam.type = 'ORTHO'
    cam.ortho_scale = size
    co = bpy.data.objects.new('preview', cam)
    sc.collection.objects.link(co)
    mid = (lo + hi) / 2
    co.location = mid + Vector((size * 0.6, -size * 1.5, size * 0.25))
    co.rotation_euler = (mid - co.location).to_track_quat('-Z', 'Y').to_euler()
    sc.camera = co
    sc.render.engine = 'BLENDER_WORKBENCH'
    sc.display.shading.color_type = 'VERTEX'
    sc.render.resolution_x = sc.render.resolution_y = 360
    sc.render.filepath = path
    bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(co)


def main():
    args = sys.argv[sys.argv.index('--') + 1:]
    data, mod_dir = args[0], args[1]
    mod_data = os.path.join(mod_dir, 'data')
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(mod_dir))), 'ModManager'))
    import modelkit
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from glb import shading_first

    index = {}
    temp = os.path.join(bpy.app.tempdir or os.path.dirname(os.path.abspath(__file__)), 'btw_entity.glb')
    for name, (style, thin, texture) in ENTITIES.items():
        index.update(copy_monster(data, mod_data, name))
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.gltf(filepath=os.path.join(mod_data, 'dun', 'monstor', PREFIX + name + '.gltf'))
        bpy.context.view_layer.update()
        stats = remodel(style, thin, texture)
        if os.environ.get('BTW_PREVIEW'):  # a folder: a front view of each entity goes there
            preview(os.path.join(os.environ['BTW_PREVIEW'], name + '.png'))
        bpy.ops.export_scene.gltf(filepath=temp, export_format='GLB', export_yup=True, export_apply=False,
                                  export_texcoords=False, export_normals=True, export_materials='EXPORT',
                                  export_vertex_color='ACTIVE', export_image_format='NONE', export_animations=False,
                                  export_skins=False, export_morph=False, export_extras=False)
        shading_first(temp)
        modelkit.install(mod_data, mod_dir, f'dun/monstor/{PREFIX}{name}.gltf', temp)
        print(f'btw entity {name} ({style}): parts {stats}')
    with open(os.path.join(mod_data, 'btw_entities.models.json'), 'w', encoding='utf-8') as f:
        json.dump(index, f, indent=1, sort_keys=True)
    print(f'btw entities: {len(ENTITIES)} monster(s), {len(index)} index entries')


main()
