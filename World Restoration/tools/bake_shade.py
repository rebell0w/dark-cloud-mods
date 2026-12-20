"""Run in Blender: blender -b --factory-startup -P bake_shade.py -- MODEL.gltf
Soft shade for a region's model, kept in its points' colours: how much of the sky each point sees past everything that stands there
(under an arch, behind a merlon, at the foot of a wall), from rays cast at the model itself. make_<region>.py runs it last."""
import json
import math
import os
import sys

import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree

RAYS, REACH, DEPTH, OPEN = 48, 220.0, 0.56, 1.14  # beyond REACH nothing darkens; DEPTH: how dark a point is that sees nothing; OPEN: a wall in the open keeps its tone
path = sys.argv[sys.argv.index('--') + 1]
g = json.load(open(path, encoding='utf-8'))
blob = bytearray(open(path + '.bin', 'rb').read())


def view(index, what, width):
    a = g['accessors'][index]
    return np.frombuffer(blob, what, a['count'] * width, g['bufferViews'][a['bufferView']]['byteOffset']).reshape(-1, width)


parts, points, triangles, faces, count = [], [], [], [], 0
for node in g['nodes']:
    kind = node['name'].split('.')[0]
    for p in g['meshes'][node['mesh']]['primitives']:
        if kind not in ('mass', 'fine', 'land', 'shut'):
            continue
        at, index = view(p['attributes']['POSITION'], '<f4', 3), view(p['indices'], '<u4', 1).reshape(-1, 3)
        if kind != 'land' and not node['name'].split('.')[1].startswith(('steps', 'green', 'street')):  # ground keeps the game's plain light, as the ground beside it
            parts.append(p)
        picture = g['materials'][p['material']]['name']
        if picture == 'e03b04' or (kind == 'land' and not node['name'].startswith('land.a_')):
            continue  # leaves let the light through
        points.append(at), triangles.append(index + count), faces.append(view(p['attributes']['NORMAL'], '<f4', 3)[index[:, 0]])
        count += len(at)
tree = BVHTree.FromPolygons(np.concatenate(points).tolist(), np.concatenate(triangles).tolist(), all_triangles=True)
faces = np.concatenate(faces)
rays = []
for k in range(RAYS):  # even over the half sphere, more where the light counts more
    z, a = math.sqrt(1 - (k + .5) / RAYS), k * 2.399963
    rays.append((math.sqrt(1 - z * z) * math.cos(a), math.sqrt(1 - z * z) * math.sin(a), z))
done = {}
for p in parts:
    at, normal = view(p['attributes']['POSITION'], '<f4', 3), view(p['attributes']['NORMAL'], '<f4', 3)
    a = g['accessors'][p['attributes']['COLOR_0']]
    colours = np.frombuffer(blob, 'u1', a['count'] * 4, g['bufferViews'][a['bufferView']]['byteOffset']).reshape(-1, 4)
    out, light = colours.copy(), np.zeros(len(at))
    for i in range(len(at)):
        key = (*at[i].round(1).tolist(), *normal[i].round(1).tolist())
        if key not in done:
            n = Vector(normal[i].tolist()).normalized()
            s = n.orthogonal().normalized()
            t = n.cross(s)
            start = Vector(at[i].tolist()) + n * 0.8
            seen, behind = 0.0, 0
            for x, y, z in rays:
                way = s * x + t * y + n * z
                _, _, face, far = tree.ray_cast(start, way, REACH)
                seen += 1.0 if far is None else (far / REACH) ** 0.6
                behind += face is not None and float(faces[face] @ way) > 0.05
            done[key] = 1 - DEPTH + DEPTH * seen / RAYS if behind < RAYS * 0.4 else None  # None: it lies inside something
        light[i] = done[key] or 0
    index = view(p['indices'], '<u4', 1).reshape(-1, 3)
    for _ in range(4):  # a point inside something takes after those its faces share with it
        if light.all():
            break
        total, near = np.zeros(len(at)), np.zeros(len(at))
        for a_, b_ in ((0, 1), (1, 2), (2, 0), (1, 0), (2, 1), (0, 2)):
            np.add.at(total, index[:, a_], light[index[:, b_]]), np.add.at(near, index[:, a_], light[index[:, b_]] > 0)
        light = np.where(light == 0, total / np.maximum(near, 1), light)
    light[light == 0] = 0.7
    out[:, :3] = np.clip(colours[:, :3] * light[:, None] * OPEN, 0, 255)
    offset = g['bufferViews'][a['bufferView']]['byteOffset']
    blob[offset:offset + out.size] = out.tobytes()
os.remove(path + '.bin')  # never written in place: the live game's data may be a hard link to it
open(path + '.bin', 'wb').write(blob)
print('shade:', len(done), 'points,', sum(v is None for v in done.values()), 'inside something')
