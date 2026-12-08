"""Builds the Backrooms prize sword into the mod: Toan's unused weapon slot (item 277, model number 20, c01w20).

    blender -b --factory-startup -P make_sword.py -- <game data folder> <mod folder> [preview folder]

The game has no c01w20 model files, so the Wise Owl Sword's (c01w04) are copied under that name:
  commenu/weapon/c01w20.chr       the pack Toan holds (and the menus show); its member files renamed c01w20.* in the
                                  pack's file table and in its .cfg (the game finds them by those names), the model
                                  data unchanged (so the index's crc32 still matches)
  dun/item/main_wep/c01w20.*      the loose model a chest holds up
  btw_sword.models.json           indexes both copies
  textures/.../c01w20*.json       their texture documents, under the copies' source tags, pointing at the new picture
The detailed model (sword_model.py) is baked onto a plain copy of itself (sword_model.LOW): colour, wear and the
light of a soft sky, into one 1024 picture (textures/commenu/weapon/c01w20_0.png and the chest's copy), and the
plain copy is written as each copy's replacement (<file>.mod.gltf; node c01w04__m, material c01w04, the names the
copied model has).
Item 277's name, stats and the Stilt's chest are elsewhere: lang/*.json, datapack/gameplay/items/weapons.json,
backrooms.cpp (BackroomsMonsterDied).
"""
import json
import os
import shutil
import sys

import bpy

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sword_model as SM  # noqa: E402

BASE, SLOT = 'c01w04', 'c01w20'
SIZE = 1024


def source_tag(alias):
    """The engine's Dc1SourceTag: FNV-1a 64 of a texture's source path, which names its baked documents."""
    h = 0xcbf29ce484222325
    for b in alias.encode():
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return f'{h:016x}'


def copy_bundle(data, out, folder):
    """<folder>/c01w04.gltf, .gltf.bin, .game.json -> c01w20.* (the glTF's buffer renamed with it)."""
    src, dst = os.path.join(data, *folder.split('/')), os.path.join(out, *folder.split('/'))
    os.makedirs(dst, exist_ok=True)
    shutil.copyfile(os.path.join(src, BASE + '.gltf.bin'), os.path.join(dst, SLOT + '.gltf.bin'))
    shutil.copyfile(os.path.join(src, BASE + '.game.json'), os.path.join(dst, SLOT + '.game.json'))
    with open(os.path.join(src, BASE + '.gltf'), encoding='utf-8') as f:
        doc = json.load(f)
    for buf in doc.get('buffers', []):
        if buf.get('uri') == BASE + '.gltf.bin':
            buf['uri'] = SLOT + '.gltf.bin'
    with open(os.path.join(dst, SLOT + '.gltf'), 'w', encoding='utf-8') as f:
        json.dump(doc, f, separators=(',', ':'))
    return dst


def copy_files(data, out):
    # the pack Toan holds: rename its members (file table and .cfg), keep their data
    dst = copy_bundle(data, out, 'commenu/weapon')
    with open(os.path.join(data, 'commenu', 'weapon', BASE + '.chr'), 'rb') as f:
        raw = f.read()
    new = raw
    for ext in (b'.img', b'.mds', b'.cfg'):
        new = new.replace(BASE.encode() + ext, SLOT.encode() + ext)
    new = new.replace(b'//' + BASE.encode(), b'//' + SLOT.encode())
    assert len(new) == len(raw) and new.count(SLOT.encode()) == 6, new.count(SLOT.encode())
    with open(os.path.join(dst, SLOT + '.chr'), 'wb') as f:
        f.write(new)
    # the chest's loose model
    dst = copy_bundle(data, out, 'dun/item/main_wep')
    for ext in ('.mds', '.img'):
        shutil.copyfile(os.path.join(data, 'dun', 'item', 'main_wep', BASE + ext), os.path.join(dst, SLOT + ext))
    # index
    with open(os.path.join(data, 'models.json'), encoding='utf-8') as f:
        index = json.load(f)
    added = {}
    for old, newkey, bundle in (
            (f'commenu/weapon/{BASE}.chr/{BASE}.mds', f'commenu/weapon/{SLOT}.chr/{SLOT}.mds', f'commenu/weapon/{SLOT}.gltf'),
            (f'dun/item/main_wep/{BASE}.mds', f'dun/item/main_wep/{SLOT}.mds', f'dun/item/main_wep/{SLOT}.gltf')):
        entry = dict(index[old])
        entry['bundle'] = bundle
        added[newkey] = entry
    with open(os.path.join(out, 'btw_sword.models.json'), 'w', encoding='utf-8') as f:
        json.dump(added, f, indent=1, sort_keys=True)
    # texture documents under the copies' names
    docs = []
    old_tag = source_tag(f'commenu/weapon/{BASE}.chr/{BASE}.img')
    new_tag = source_tag(f'commenu/weapon/{SLOT}.chr/{SLOT}.img')
    docs.append((f'textures/commenu/weapon/{BASE}-{BASE}_img-{old_tag}.json',
                 f'textures/commenu/weapon/{SLOT}-{SLOT}_img-{new_tag}.json', f'{BASE}_0.png', f'{SLOT}_0.png'))
    docs.append((f'textures/dun/item/main_wep/{BASE}_img.json', f'textures/dun/item/main_wep/{SLOT}_img.json',
                 f'{BASE}_img_0.png', f'{SLOT}_img_0.png'))
    pictures = []
    for src, dst, old_png, new_png in docs:
        with open(os.path.join(data, *src.split('/')), encoding='utf-8') as f:
            text = f.read()
        assert old_png in text, (src, old_png)
        path = os.path.join(out, *dst.split('/'))
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'w', encoding='utf-8') as f:
            f.write(text.replace(old_png, new_png).replace(old_tag, new_tag))
        pictures.append(os.path.join(os.path.dirname(path), new_png))
    return pictures


# ---------- bake ----------
def objects_now():
    return set(bpy.context.scene.objects)


def bake_ready(mats):
    """Bake light, not reflections: every surface diffuse (metal keeps its colour), no gloss or coat."""
    for mt in bpy.data.materials:
        if not mt.node_tree:
            continue
        for n in mt.node_tree.nodes:
            if n.type == 'BSDF_PRINCIPLED':
                n.inputs['Metallic'].default_value = 0.0
                for k in ('Specular IOR Level', 'Coat Weight', 'Sheen Weight'):
                    n.inputs[k].default_value = 0.0
                for link in list(n.inputs['Metallic'].links):
                    mt.node_tree.links.remove(link)


def sky():
    sc = bpy.context.scene
    w = bpy.data.worlds.new('sky')
    sc.world = w
    nt = w.node_tree
    bg = nt.nodes['Background']
    tc = nt.nodes.new('ShaderNodeTexCoord')
    sep = nt.nodes.new('ShaderNodeSeparateXYZ')
    ramp = nt.nodes.new('ShaderNodeValToRGB')
    ramp.color_ramp.elements[0].color = (0.45, 0.43, 0.4, 1)   # below
    ramp.color_ramp.elements[1].color = (1.15, 1.13, 1.08, 1)  # above
    nt.links.new(tc.outputs['Generated'], sep.inputs['Vector'])
    nt.links.new(sep.outputs['Z'], ramp.inputs['Fac'])
    nt.links.new(ramp.outputs['Color'], bg.inputs['Color'])
    bg.inputs['Strength'].default_value = 1.0
    bpy.ops.object.light_add(type='SUN', location=(0, 0, 10))
    sun = bpy.context.object
    sun.data.energy = 1.2
    sun.data.angle = 0.6
    sun.rotation_euler = (0.6, -0.35, 0.3)


def make(data, mod, preview=None):
    mod_data = os.path.join(mod, 'data')
    pictures = copy_files(data, mod_data)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    SM.TEX = os.path.join(mod_data, 'textures', 'backrooms')
    mats = SM.materials()
    SM.LOW = False
    SM.build(mats)
    high = objects_now()
    SM.LOW = True
    SM.build(mats)
    low = objects_now() - high
    SM.LOW = False
    # curves to meshes (the bake reads meshes)
    for o in list(high):
        if o.type == 'CURVE':
            bpy.ops.object.select_all(action='DESELECT')
            bpy.context.view_layer.objects.active = o
            o.select_set(True)
            bpy.ops.object.convert(target='MESH')
    # the game copy: one mesh, one material, unwrapped into one atlas
    bpy.ops.object.select_all(action='DESELECT')
    for o in low:
        o.select_set(True)
        for md in list(o.modifiers):
            o.modifiers.remove(md)
    game = next(iter(low))
    bpy.context.view_layer.objects.active = game
    bpy.ops.object.join()
    game.name = BASE + '__m'
    game.data.name = BASE + '__m'
    game.data.materials.clear()
    for uv in list(game.data.uv_layers):
        game.data.uv_layers.remove(uv)
    game.data.uv_layers.new(name='UVMap')
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.mesh.quads_convert_to_tris()
    bpy.ops.uv.smart_project(angle_limit=1.15, island_margin=0.004, area_weight=0.0, scale_to_bounds=False)
    bpy.ops.object.mode_set(mode='OBJECT')
    img = bpy.data.images.new('c01w20_bake', SIZE, SIZE, alpha=False)
    bake_mat = bpy.data.materials.new(BASE)
    node = bake_mat.node_tree.nodes.new('ShaderNodeTexImage')
    node.image = img
    bake_mat.node_tree.nodes.active = node
    bsdf = bake_mat.node_tree.nodes['Principled BSDF']
    bake_mat.node_tree.links.new(node.outputs['Color'], bsdf.inputs['Base Color'])
    bsdf.inputs['Roughness'].default_value = 0.6
    game.data.materials.append(bake_mat)
    for k in ('visible_camera', 'visible_diffuse', 'visible_glossy', 'visible_shadow', 'visible_transmission',
              'visible_volume_scatter'):
        setattr(game, k, False)   # it must not shade the detailed model it is baked from
    bake_ready(mats)
    sky()
    sc = bpy.context.scene
    sc.render.engine = 'CYCLES'
    sc.cycles.device = 'CPU'
    sc.cycles.samples = 96
    bk = sc.render.bake
    bk.use_selected_to_active = True
    bk.cage_extrusion = 0.07
    bk.max_ray_distance = 0.2
    bk.margin = 6
    bpy.ops.object.select_all(action='DESELECT')
    for o in high:
        if o.type == 'MESH':
            o.select_set(True)
    game.select_set(True)
    bpy.context.view_layer.objects.active = game
    bpy.ops.object.bake(type='COMBINED', pass_filter={'DIRECT', 'INDIRECT', 'DIFFUSE', 'EMIT'})
    img.filepath_raw = pictures[0]
    img.file_format = 'PNG'
    img.save()
    shutil.copyfile(pictures[0], pictures[1])
    print('baked', pictures[0])
    # write the replacement (the game's axes: no y-up conversion), once for each copy
    for o in list(bpy.context.scene.objects):
        if o is not game:
            o.select_set(False)
    game.select_set(True)
    for k in ('visible_camera', 'visible_diffuse', 'visible_glossy', 'visible_shadow'):
        setattr(game, k, True)
    tmp = os.path.join(mod_data, 'commenu', 'weapon', '_sword_tmp.glb')
    kw = dict(filepath=tmp, export_format='GLB', use_selection=True, export_yup=False, export_apply=True,
              export_materials='EXPORT', export_texcoords=True, export_normals=True)
    try:
        bpy.ops.export_scene.gltf(export_image_format='NONE', **kw)
    except TypeError:
        bpy.ops.export_scene.gltf(**kw)
    for folder in (('commenu', 'weapon'), ('dun', 'item', 'main_wep')):
        shutil.copyfile(tmp, os.path.join(mod_data, *folder, SLOT + '.mod.gltf'))
    os.remove(tmp)
    print('game model:', len(game.data.vertices), 'points,', len(game.data.polygons), 'triangles')
    if preview:
        shoot_preview(game, img, high, preview)


def shoot_preview(game, img, high, folder):
    """The game copy as its picture shows it (lit flat), beside nothing else."""
    os.makedirs(folder, exist_ok=True)
    for o in high:
        o.hide_render = True
    mt = game.data.materials[0]
    nt = mt.node_tree
    em = nt.nodes.new('ShaderNodeEmission')
    nt.links.new(nt.nodes['Image Texture'].outputs['Color'], em.inputs['Color'])
    nt.links.new(em.outputs['Emission'], nt.nodes['Material Output'].inputs['Surface'])
    sc = bpy.context.scene
    sc.world.node_tree.nodes['Background'].inputs['Strength'].default_value = 0.0
    sc.view_settings.view_transform = 'Standard'
    sc.cycles.samples = 16
    bpy.ops.object.camera_add()
    cam = bpy.context.object
    SM.OUT = folder
    SM.SHOTS = []
    SM.shoot(sc, cam, 'game_full', (0, 0, 3.4), 20, 55, -24, 6, (640, 1100))
    SM.shoot(sc, cam, 'game_hilt', (0, 0, 1.0), 9.5, 55, -20, 10, (880, 1100))


if __name__ == '__main__':
    args = sys.argv[sys.argv.index('--') + 1:]
    make(os.path.abspath(args[0]), os.path.abspath(args[1]), args[2] if len(args) > 2 else None)
    print('make_sword done')
