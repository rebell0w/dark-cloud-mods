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
2. Drag the **Dark Cloud Shaders** folder in this mod's folder (or any shader pack's `.zip`) onto **Dark Cloud Shader Pack.bat** in your Dark Cloud folder.
3. Start the game. To turn packs off again, double-click **Dark Cloud Shader Pack.bat** with nothing dropped on it.

## The Dark Cloud Shaders pack

Made for this game. Pick a look and a quality in **Options > Display** (Shaders, Shader Quality); the new look shows when you close the menu, and **Off** is the game's own picture.

| Look | What it is for |
|---|---|
| Vanilla Plus | The PS2 picture with real shadows |
| Terra Reimagined | Natural light, morning mist, warm evenings (the default) |
| Enchanted Realms | Dreamy colours, more glow and fireflies |
| Forgotten Kingdoms | Moody, with darker dungeons |
| Celestial | Bright moonlight and a sky full of stars |
| Chronicle Cinematic | For screenshots: depth of field, the finest settings |
| Performance Plus | Shadows and colour at the lowest cost |

Rain soaks the ground: stone shines, puddles fill and mirror the houses and lamps, and it all dries about two minutes after the rain stops. Low sun glows through grass and leaves, and the damp floors of the dungeons catch the torches. (Reflections are off at Low quality and in Performance Plus.)

Houses are lit through their windows: soft daylight from every pane, the sun's patch on the floor and its beam in the dusty air. The light follows the clock and the weather, red in the evening, grey in the rain, and after dark the lamps and candles take over. From outside it is the other way round: late at night the lit windows shine on the grass and the paving in front of the house.

In dungeons a soft light goes with the hero. Stones, planks and cracks show their relief in it and in the torches' light, and the far end of a hall falls back into the dark. `hero`, `relief` and `far_dark` in `regions.txt` set how much (0: as before).

Every town and dungeon has its own section in the pack's `regions.txt`; looks are in `styles`, quality levels in `quality.txt`. Save a file and the running game takes it over.

## Good to know

- Ray tracing (RTX): packs with a ray-traced pass get ray-traced sun shadows and ambient occlusion on graphics cards with Vulkan ray queries. Set `KZ_RAYTRACING=0` to turn it off.
- Dungeon torches light the scene: the game hands each torch's position to the pack, so packs made for Dark Cloud light walls, floors and characters from them.
- Needs a rebuild (Build & Play in the Mod Manager).

[Back to all mods](../README.md)
