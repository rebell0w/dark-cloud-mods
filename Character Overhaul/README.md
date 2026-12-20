# Character Overhaul

Toan, Xiao, Goro, Ruby, Ungaga and Osmond, drawn again for a modern screen. They are the same people in the same clothes.

Nothing about how they play changes. The motions, weapons, hits, speed and abilities are the game's own.

## What you see

- **Models:** round, smooth heads, hats, hands and limbs in place of corners, and cloth, straps and hair with thickness. About 44,000 to 52,000 triangles each up close, in place of the game's 2,500 or so, and 12,000 to 15,000 farther away. Points and folds that belong there stay sharp: locks of hair, feathers, teeth, buckles.
- **Faces:** the same faces, with the eyes and brows painted again in the game's own drawn style, clean up close. Toan's whole face is painted again. They blink, glance about, wince when hit, and look worn when they are low on health. Osmond's eyes are behind his goggles.
- **Light:** soft light that rounds the shapes, warm on skin, with a quiet shine on metal and leather, in the light of the place they are in. Clothes keep the game's own pictures (and the HD Textures mod's, when it is on).
- **Motion:** they breathe, and loose hair trails behind and stirs in the wind.
- **Weather:** with the Weather mod, rain soaks them in about ten seconds and they dry again in under a minute.

It shows in towns, houses, dungeons, menus and story scenes, with every weapon.

## Options > Display

| Row | What it does |
|---|---|
| Character Models | the fine models |
| Character Textures | the painted faces |
| Character Materials | the soft light; off, the faces do not move either |
| Character Motion | breathing |
| Character Faces | blinking and expressions |
| Hair and Trimmings | loose hair and trimmings |
| Character Weather | getting wet |
| Character Detail | Low, Medium, High or Ultra: how far away the fine models still show |

With Character Models off you have the game's own characters. On a slower PC, try Character Detail at Low first.

Measured on an RTX 4070 Ti Super at 1920 x 1080: up to about 2 ms more a frame, and about 150 to 330 MB more memory.

## Install

1. Turn it on in the Mod Manager.
2. Press **Build & Play**.

It needs no other mod, and works together with Weather, Shader Packs and the rest. A graphics card without BC7 pictures keeps the game's own pictures on the fine models.

To take it out, turn it off and press **Build & Play**. Saves are not touched.

## Co-op

Only the picture changes, so each player can choose their own settings. Like any code mod it needs the same co-op build for every player.

## Making your own changes

The `tools` folder has everything the models and faces were made with: `bl_shape.py` says what stays sharp, `faces.py` is the face painter. It needs [Blender 5.3](https://www.blender.org) and the **Model Swap** mod's folder. Start with:

```
py tools/characters.py
```

| Tool | Command |
|---|---|
| Blender Importer | `import toan toan.blend` |
| Blender Exporter | `export toan toan.blend toan.dcm` |
| Character Validator | `validate` |
| Animation Retargeter | `retarget FROM.gltf CLIP TO.gltf OUT.gltf` |
| LOD Generator | `lod toan.blend out.blend 0.25` |
| Character Previewer | `preview toan out/toan run_1 0.5` |
| Material Converter | `materials` |

Edit the `fine_...` objects however you like: sculpt, add or cut faces, change the uvs. A new object named `fine_boushi.feather` becomes part of Toan's hat and moves with it. You never rig anything. Run `validate` before copying a file into `data/characters`.

[Back to all mods](../README.md)
