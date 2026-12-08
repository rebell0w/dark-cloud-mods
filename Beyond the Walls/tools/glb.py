"""GLB fix-ups shared by make_rooms.py and make_entities.py."""
import json
import struct


def shading_first(glb):
    """Blender's exporter writes a blank white COLOR_0 beside the mesh's own colours (COLOR_1); the game reads
    COLOR_0, so the baked shading takes its place."""
    with open(glb, 'rb') as f:
        data = f.read()
    length = struct.unpack_from('<I', data, 12)[0]
    doc = json.loads(data[20:20 + length])
    for mesh in doc['meshes']:
        for prim in mesh['primitives']:
            if 'COLOR_1' in prim['attributes']:
                prim['attributes']['COLOR_0'] = prim['attributes'].pop('COLOR_1')
    text = json.dumps(doc, separators=(',', ':')).encode()
    text += b' ' * (-len(text) % 4)
    rest = data[20 + length:]
    out = struct.pack('<III', 0x46546C67, 2, 12 + 8 + len(text) + len(rest)) + struct.pack('<II', len(text), 0x4E4F534A)
    with open(glb, 'wb') as f:
        f.write(out + text + rest)
