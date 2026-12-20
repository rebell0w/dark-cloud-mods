"""blender -b -P bl_show.py -- id.. : original and remaster with the same camera, light and scale -> out/cmp/<id>.png (wide view above, a slanted view and the hilt below)."""
import bpy, sys, os, math, pickle
import numpy as np
from mathutils import Vector, Matrix
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from paths import ROOT; import origlib as O
HERE = os.environ.get('OUTDIR', ROOT+'/out/cmp'); SPP = int(os.environ.get('SPP', 24)); SC = float(os.environ.get('SCALE', 1))
def tex_mat(name, files, pbr):
    m = bpy.data.materials.new(name); m.use_nodes = True; nt = m.node_tree; b = nt.nodes['Principled BSDF']
    def img(f, data): n = nt.nodes.new('ShaderNodeTexImage'); n.image = bpy.data.images.load(f); n.image.colorspace_settings.name = 'Non-Color' if data else 'sRGB'; n.image.alpha_mode = 'CHANNEL_PACKED'; return n
    if not pbr: t = img(files, False); nt.links.new(t.outputs[0], b.inputs['Base Color']); b.inputs['Roughness'].default_value = 1; b.inputs['Specular IOR Level'].default_value = 0; t.interpolation = 'Linear'; cut = nt.nodes.new('ShaderNodeMath'); cut.operation = 'GREATER_THAN'; cut.inputs[1].default_value = .4; nt.links.new(t.outputs[1], cut.inputs[0]); nt.links.new(cut.outputs[0], b.inputs['Alpha']); return m
    t, o, n = img(files+'_base.png', False), img(files+'_orm.png', True), img(files+'_nrm.png', True); s = nt.nodes.new('ShaderNodeSeparateColor'); nm = nt.nodes.new('ShaderNodeNormalMap'); nm.uv_map = 'atlas'; inv = nt.nodes.new('ShaderNodeSeparateColor'); cmb = nt.nodes.new('ShaderNodeCombineColor'); sub = nt.nodes.new('ShaderNodeMath'); sub.operation = 'SUBTRACT'; sub.inputs[0].default_value = 1
    nt.links.new(o.outputs[0], s.inputs[0]); nt.links.new(s.outputs[1], b.inputs['Roughness']); nt.links.new(s.outputs[2], b.inputs['Metallic']); nt.links.new(n.outputs[0], inv.inputs[0]); nt.links.new(inv.outputs[0], cmb.inputs[0]); nt.links.new(inv.outputs[1], sub.inputs[1]); nt.links.new(sub.outputs[0], cmb.inputs[1]); nt.links.new(inv.outputs[2], cmb.inputs[2]); nt.links.new(cmb.outputs[0], nm.inputs['Color']); nt.links.new(nm.outputs[0], b.inputs['Normal'])
    mul = nt.nodes.new('ShaderNodeMix'); mul.data_type = 'RGBA'; mul.blend_type = 'MULTIPLY'; mul.inputs[0].default_value = .6; nt.links.new(t.outputs[0], mul.inputs[6]); nt.links.new(s.outputs[0], mul.inputs[7]); nt.links.new(mul.outputs[2], b.inputs['Base Color']); nt.links.new(t.outputs[0], b.inputs['Emission Color']); nt.links.new(t.outputs[1], b.inputs['Emission Strength']); return m
def mesh(name, V, F, UV, N, mat):
    me = bpy.data.meshes.new(name); me.from_pydata(V.tolist(), [], F.tolist()); u = me.uv_layers.new(name='atlas'); u.data.foreach_set('uv', UV.reshape(-1)); me.materials.append(mat)
    for p in me.polygons: p.use_smooth = True
    if N is not None: me.normals_split_custom_set(N.reshape(-1, 3).tolist())
    ob = bpy.data.objects.new(name, me); bpy.context.scene.collection.objects.link(ob); return ob
def show(id):
    bpy.ops.wm.read_factory_settings(use_empty=True); sc = bpy.context.scene; d = pickle.load(open(f'{ROOT}/work/build/{id}/a.pkl', 'rb')); b = np.load(f'{ROOT}/work/build/{id}/b.npz'); Q = d['Q'][:3, :3]; lod = int(os.environ.get('LOD', 0))
    A = np.stack([1*Q[:, 0], 1*Q[:, 1], 1*Q[:, 2]]);  # xyz -> abc, then a right, b up, c to the viewer
    to = lambda P: (P @ A.T)[:, [0, 2, 1]]*[1, -1, 1]; det = np.linalg.det(A)*1
    otex = str(O.DATA / f'textures/commenu/weapon/{id}_0.png') if id != 'c01w42' else str(O.DATA / 'textures/gedit/s78/chara/c01w42_0.png'); mo = tex_mat('old', otex, False); mn = tex_mat('new', f'{ROOT}/out/maps/{id}', True)
    P0, F0, U0, N0, n = [], [], [], [], 0
    for m in O.load(id): P0.append(m['P']); F0.append(m['T']+n); n += len(m['P']); U0.append(m['UV']); N0.append(m['N'])
    P0, F0, U0, N0 = np.vstack(P0), np.vstack(F0), np.vstack(U0), np.vstack(N0); fl = lambda F: F if det > 0 else F[:, ::-1]; uv0 = U0.copy(); uv0[:, 1] = 1-uv0[:, 1]; f = fl(F0); old = mesh('old', to(P0), f, uv0[f], to(N0/np.maximum(np.linalg.norm(N0, axis=1, keepdims=True), 1e-9))[f], mo)
    V, N, U, F = (b[k+str(lod)] for k in 'VNUF'); uv = U.copy(); uv[:, 1] = 1-uv[:, 1]; f = fl(F); new = mesh('new', to(V), f, uv[f], to(N)[f], mn)
    X = to(P0); lo, hi = X.min(0), X.max(0); mid = (lo+hi)/2; ext = hi-lo; L = max(ext[0], ext[2]*1.4)
    w = bpy.data.worlds.new('w'); sc.world = w; w.use_nodes = True; nt = w.node_tree; bg = nt.nodes['Background']; g = nt.nodes.new('ShaderNodeTexGradient'); co = nt.nodes.new('ShaderNodeTexCoord'); mp = nt.nodes.new('ShaderNodeMapping'); mp.inputs['Rotation'].default_value = (0, math.radians(90), 0); mp.inputs['Location'].default_value = (.5, 0, 0); mp.inputs['Scale'].default_value = (.5, .5, .5); r = nt.nodes.new('ShaderNodeValToRGB'); nt.links.new(co.outputs['Generated'], mp.inputs[0]); nt.links.new(mp.outputs[0], g.inputs[0]); nt.links.new(g.outputs[0], r.inputs[0]); nt.links.new(r.outputs[0], bg.inputs[0]); e = r.color_ramp.elements; e[0].position = .0; e[0].color = (.10, .09, .085, 1); e[1].position = 1; e[1].color = (.75, .85, 1, 1); q = e.new(.40); q.color = (.22, .20, .19, 1); q = e.new(.5); q.color = (.85, .83, .8, 1); q = e.new(.62); q.color = (1.0, 1.0, 1.0, 1); bg.inputs[1].default_value = .62
    def area(loc, size, e, col=(1, 1, 1)): l = bpy.data.lights.new('a', 'AREA'); l.energy = e*L*L; l.size = size*L; l.color = col; o = bpy.data.objects.new('a', l); o.location = Vector(mid)+Vector(loc)*L; o.rotation_euler = (Vector(mid)-o.location).to_track_quat('-Z', 'Y').to_euler(); sc.collection.objects.link(o)
    area((-.5, -1.1, .9), .5, 26, (1, .96, .9)); area((.9, -.6, .4), .35, 9, (.85, .92, 1)); area((.2, .9, 1.), .6, 10)
    cam = bpy.data.objects.new('c', bpy.data.cameras.new('c')); sc.collection.objects.link(cam); sc.camera = cam; cam.data.type = 'ORTHO'; sc.render.engine = 'CYCLES'; sc.cycles.device = 'CPU'; sc.cycles.samples = SPP; sc.cycles.use_denoising = True; sc.render.threads_mode = 'FIXED'; sc.render.threads = int(os.environ.get('TH', 8)); sc.view_settings.view_transform = 'AgX'; sc.view_settings.look = 'AgX - Medium High Contrast'; sc.render.film_transparent = True; sc.render.image_settings.color_mode = 'RGBA'
    from_dir = lambda y, p: Vector((math.sin(y)*math.cos(p), -math.cos(y)*math.cos(p), math.sin(p))); shots = [('front', 0, 0, mid, L*1.06, 1400, int(1400*max(.16, (ext[2]/ext[0]+.04)/1.06))), ('turn', math.radians(38), math.radians(24), mid, L*.98, 900, 560), ('hilt', math.radians(-24), math.radians(14), Vector((lo[0]+ext[0]*float(os.environ.get('HX', .2)), mid[1], mid[2])), L*.5, 900, 560)]
    if os.environ.get('BACK'): shots = [('back', math.pi, 0, *shots[0][3:])]
    for nm, y, p, at, sz, W, H in shots:
        D = from_dir(y, p); cam.location = Vector(at)+D*L*4; cam.rotation_euler = D.to_track_quat('Z', 'Y').to_euler(); cam.data.ortho_scale = sz*(1 if W >= H else W/H); cam.data.clip_end = L*20; sc.render.resolution_x, sc.render.resolution_y = int(W*SC), int(H*SC); sc.render.resolution_percentage = 100
        for ob, k in ((old, 'old'), (new, 'new')): old.hide_render, new.hide_render = ob is not old, ob is not new; sc.render.filepath = f'{ROOT}/work/build/{id}/{nm}_{k}.png'; bpy.ops.render.render(write_still=True)
    print('SHOWN', id)
for id in sys.argv[sys.argv.index('--')+1:]: show(id)
