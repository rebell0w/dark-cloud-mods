# Weapon Remaster

Every weapon of all six heroes, modelled again by hand: Toan's swords, Xiao's slingshots, Goro's hammers and axes, Ruby's rings, Ungaga's spears and Osmond's guns. 112 weapons, the broken ones included.

They are the same weapons, with the same shapes, sizes, colours and signs. Nothing about how they play changes: attack, speed, reach, abilities, Build Up, names and motions are the game's own.

## What you see

- **Shape:** blades with ground edges and real fullers, guards, sockets, rivets, wrapped grips, cut stones, barrels and triggers, in place of a painted picture on a flat model.
- **Material:** steel, gold, bronze, leather, linen, wood, bone, horn, stone and gems each answer the light in their own way, in the light of the place they are in.
- **Character:** a plain weapon stays plain. The Dagger is still a simple dagger and the Chronicle Sword is still the one to dream of. Only what glowed in the original glows.

It shows in the hand, in the menus, on the back with the Holstered Weapons mod, lying on the ground and in story scenes. [INVENTORY.md](INVENTORY.md) lists every weapon.

## Options > Display

| Weapon Models | What you see |
|---|---|
| Original | the game's own weapons |
| Light | the new ones, with less detail, for a slower PC |
| Remade | the new ones in full |

It changes at once, with no restart.

## Install

1. Turn it on in the Mod Manager.
2. Press **Build & Play**.

It needs no other mod, and works together with Shader Packs, Character Overhaul, Holstered Weapons and the rest. It works with or without HD Textures.

To take it out, turn it off and press **Build & Play**. The game's own models and pictures are never touched, and saves are not either.

## Co-op

Only the picture changes, so each player can choose their own setting. Like any code mod it needs the same co-op build for every player.

## Making your own changes

The `tools` folder has everything the weapons were made with. Each weapon is a short description in `tools/specs`, one file per hero, drawn over the original model. It needs [Blender 5.3](https://www.blender.org), and Python with numpy, scipy, opencv and Pillow. From the mod's folder:

```
bash tools/make.sh -p c01w01
py tools/pack.py c01w01
```

The first line makes the Dagger and a picture beside the original in `out/cmp`. The second one puts it in `data/weapons`. Then press **Build & Play**.

## Also good to know

- A model from another mod that takes the place of one of these weapons keeps its own look.
- Three old copies that only lie in the game's files under a weapon's number, but show another design, keep the game's look: the blue sword of one story scene, two unused ones, and the Macho Sword while it flexes in its own scene.
- The tools write BC7 pictures, which the game unpacks itself, so any graphics card will do.

[Back to all mods](../README.md)
