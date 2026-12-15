# Model Swap

Any model in the game can look like a model you download: Toan, Xiao, Goro, Ruby, Ungaga and Osmond, enemies and bosses, the villagers of every town, weapons, items and furniture.

**[Download](https://github.com/rebell0w/dark-cloud-mods/releases/latest/download/Model-Swap.zip)**

Needs **HD Texture Loader** (on; HD Textures itself is not needed) and [Blender](https://www.blender.org/) installed.

## Swapping a model

1. Open the Mod Manager's **Model Swap** tab.
2. Pick the model file: FBX (from Mixamo or Sketchfab), GLB/glTF, VRM (from VRoid), OBJ or a `.blend`.
3. Search for the game model it replaces ("Goro", "Skeleton Soldier", "Macho", "Dagger") and press **Swap**.
4. Press **Play**. No rebuild needed.

The tab lists what is swapped and takes swaps off again. You can also drop a model file on **Make Model Swap.bat** in this mod's folder. Several swaps can be on at once.

## How the new model moves

- A rigged humanoid put on one of the game's humanoids (the party, villagers, Skeleton Soldiers, Werewolves...) is fitted limb by limb onto the game's own skeleton, so every walk, attack and cutscene moves the new body, with a fist round the grip of a held weapon.
- Anything else (an animal for a dragon, an egg for a dagger, a model with no skeleton) stands where the game's model is, sized to it, and moves with the nearest parts of the game's model.

## Good to know

- Every copy of the model is replaced (towns, dungeons, menus, story scenes), and the game's other models of the same thing too. Tick **Only this model** for just one.
- Cloth the game simulates (Toan's scarf) is hidden on the new model.
- All the model's materials are baked onto one texture; large models are reduced to 40,000 triangles.
- Your swaps stay on your PC: models you download are never part of this mod.

[Back to all mods](../README.md)
