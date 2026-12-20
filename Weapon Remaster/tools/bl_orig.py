"""blender -b -P bl_orig.py -- OUTDIR id.. : renders the originals, three views in one scene each."""
import bpy, sys, os, numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import origlib as O
from mathutils import Vector, Matrix
out, ids = sys.argv[sys.argv.index('--')+1], sys.argv[sys.argv.index('--')+2:]
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene; sc.render.engine = 'BLENDER_WORKBENCH'; sh = sc.display.shading; sh.light = 'STUDIO'; sh.color_type = 'TEXTURE'; sh.show_backface_culling = False
sc.render.resolution_x, sc.render.resolution_y = 900, 300; sc.view_settings.view_transform = 'Standard'
sc.world = bpy.data.worlds.new('w'); sc.world.color = (.25, .27, .3)
cam = bpy.data.objects.new('c', bpy.data.cameras.new('c')); sc.collection.objects.link(cam); sc.camera = cam; cam.data.type = 'ORTHO'
for w in ids:
    for o in [o for o in sc.objects if o.type == 'MESH']: bpy.data.objects.remove(o)
    ms = O.load(w); A = np.vstack([m['P'] for m in ms]); lo, hi = A.min(0), A.max(0); c = (lo+hi)/2; e = hi-lo; L = float(np.linalg.norm(e))
    im = bpy.data.images.load(str(O.DATA / f'textures/commenu/weapon/{w}_0.png')) if (O.DATA / f'textures/commenu/weapon/{w}_0.png').exists() else None
    mat = bpy.data.materials.new(w); mat.use_nodes = True; t = mat.node_tree.nodes.new('ShaderNodeTexImage'); t.image = im; mat.node_tree.nodes.active = t
    long = int(np.argmax(e)); thin = int(np.argmin(e)); mid = 3-long-thin
    R = np.zeros((3, 3)); R[0, long] = 1; R[1, mid] = 1; R[2] = np.cross(R[0], R[1])  # long -> x, wide -> y, thin -> z (viewer)
    for k, (a, tilt, y) in enumerate([(0, 0, 0), (90, 0, 0), (35, 25, 0)]):
        Rx = np.array(Matrix.Rotation(np.radians(a), 3, 'X')); Ry = np.array(Matrix.Rotation(np.radians(tilt), 3, 'Y')); Q = Ry @ Rx @ R
        for m in ms:
            me = bpy.data.meshes.new('m'); V = (m['P']-c) @ Q.T / e[long]; V = V + np.array([k*1.1, 0, 0]); me.from_pydata(V.tolist(), [], m['T'].tolist())
            uv = me.uv_layers.new()
            for l in me.loops: u = m['UV'][l.vertex_index]; uv.data[l.index].uv = (u[0], 1-u[1])
            me.materials.append(mat); o = bpy.data.objects.new('m', me); sc.collection.objects.link(o)
    cam.location = (1.1, 0, 10); cam.data.ortho_scale = 3.3; sc.render.filepath = f'{out}/{w}.png'; bpy.ops.render.render(write_still=True)
