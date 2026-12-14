# Shader Packs (Iris-style)

Runs OptiFine/Iris shader packs in Dark Cloud's PC port, in dungeons, towns and interiors: the pack's own per-pixel lighting from the game's real surfaces, real sun shadows from the game's models, the pack's water (waves and reflections) on rivers, canals and ponds, its own sky, clouds and stars, and its screen effects. The town clock drives the sun.

**[Download](https://github.com/rebell0w/dark-cloud-mods/releases/latest/download/Shader-Packs-Iris-style.zip)**

## Pack off and on

<img src="../_media/shader-packs/compare.webp" width="600">

The same walk round Norune with no pack (left) and with a pack (right).

## Sun, shadows and sky

<img src="../_media/shader-packs/town.webp" width="600">

Houses, fences and characters cast real shadows from the sun, and the sun follows the town's time of day.

## Installing a pack

1. Turn the mod on in the Mod Manager and press **Build & Play** once (it rebuilds the game).
2. Drag a shader pack's `.zip` (or its folder) onto **Dark Cloud Shader Pack.bat** in your Dark Cloud folder.
3. Start the game. To turn packs off again, double-click **Dark Cloud Shader Pack.bat** with nothing dropped on it.

## Good to know

- Ray tracing (RTX): packs with a ray-traced pass get ray-traced sun shadows and ambient occlusion on graphics cards with Vulkan ray queries. Set `KZ_RAYTRACING=0` to turn it off.
- Dungeon torches light the scene: the game hands each torch's position to the pack, so packs made for Dark Cloud light walls, floors and characters from them.
- Needs a rebuild (Build & Play in the Mod Manager).

[Back to all mods](../README.md)
