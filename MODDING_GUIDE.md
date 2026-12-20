# Dark Cloud (Chronicle PC port) – Modding Guide

Everything here works with the tools in this folder's parent (`D:\Games\PCSX2\DarkCloudPC`):

| Tool | Start it with | What it is for |
|---|---|---|
| **Mod Manager** | `Dark Cloud Mod Manager.bat` | Turn mods on/off, load order, build and play, **Check Mod**, **Pack as .zip**, **Add 3D Model**, **Add Sound**, **Patch from My Edits**, **Game Log**, the **Textures** tab |
| **Blender** (free, blender.org) | – | Edit the game's 3D models (it opens the game's glTF files) |
| **Creation Kit** | `Dark Cloud Creation Kit.bat` | Items, weapons, attachments, prices, bait, game text |
| **World Editor** | `Dark Cloud World Editor.bat` | Dungeon floor layouts; Towns & Interiors (move furniture) |
| **In-game room editor** | F5 inside any room while playing | Move, turn, raise, copy (Ctrl+D), delete furniture where you stand; Ctrl+S saves into a mod |
| **Scripts** | `py ModManager\dcscript.py` | The game's own event and monster AI scripts as text: edit, no rebuild (section 2) |
| **Shader Pack installer** | `Dark Cloud Shader Pack.bat` | Install an OptiFine/Iris shader pack (zip or folder) |
| **dcmod** (command line) | `py ModManager\dcmod.py help` | Everything the Mod Manager does, for scripts and CI |
| **Live reload** | automatic while the game runs from the Mod Manager; **F6** in the game | Save a mod's file and see it without restarting (section 4) |

The game itself is the Chronicle decompilation of Dark Cloud (NTSC 1.02) built as a native PC program, so a
mod can change the game's data **and** its code.

---

## 1. A mod

One folder in `mods\`. Everything in it is optional:

```
mods\My Mod\
  mod.json        who made it and what it needs (below)
  data\           game files to replace or add, laid out like Chronicle\port\run\data
  datapack\       gameplay tables (items, weapons, prices...) – the Creation Kit writes these
  lang\           changed game text, one <language>.json per language – the Creation Kit writes these
  patches\        code changes: unified diffs against the Chronicle source (*.patch / *.diff)
  source\         code changes: whole source files copied over the Chronicle source (same paths)
```

`mod.json`:

```json
{
  "id": "My Mod",
  "name": "My Mod",
  "version": "1.2",
  "author": "you",
  "tags": ["gameplay"],
  "chronicle": "9418a55",
  "multiplayer": "all",
  "requires": ["HD Texture Loader"],
  "optional": ["Seasons"],
  "versions": { "Seasons": ">=0.5" },
  "load_after": ["Remastered Textures"],
  "incompatible": ["Some Other Mod"],
  "services": ["added_models"],
  "save": "its progress is in the save's quests.json and comes back with the mod",
  "url": "where people get it",
  "description": "What it does, in a sentence or two."
}
```

| Key | What it says | What the tools do with it |
|---|---|---|
| `id` | the mod's folder name; other mods name it by this | Check Mod: an error when the folder is called something else |
| `version` | dotted numbers | compared with other mods' `versions` |
| `requires` | mods it **cannot run without** | turned on with it, turned off with them, applied before it |
| `optional` | mods it does more with when they are on (a `patches\with\<mod>\` folder says so by itself) | shown to the player; never needed |
| `versions` | which versions of those it works with: `>=0.5`, `<1`, `>=0.5, <1` | a required one that does not fit stops the build; an optional one that does not fit counts as off |
| `load_after` | if that mod is on, this one's files and patches go on after it | kept by itself, in every list |
| `incompatible` | mods that must not be on with it | the build refuses, profiles leave one out |
| `chronicle` | the Chronicle commit(s) the code is made for | the build refuses on another |
| `multiplayer` | `client`: only you see it, pictures and sounds - `picture`: changes only the picture, but is code and so in everyone's co-op program - `all`: changes the game, every player needs it - `host` - `none`: single player only | shown in the list; decides what co-op builds take and compare |
| `services` | shared engine pieces it uses (section 3) | go on once, when a mod that is on names them |
| `save` | where it keeps progress and what happens to it without the mod | shown before the mod is turned off |
| `tags` | `fix`, `qol`, `graphics`, `gameplay`, `world`, `tool`, `creation-kit`, `example` | which built-in profiles take it (`tool`: only Multiplayer and Complete; for mods that hold the player's own choices, like Model Swap) |

Names are mod **folder names**, as the Mod Manager lists them.

**Every mod stands alone.** This is the rule all mods here follow (the checks in section 4 hold you to it):

- It works with nothing else on but what it `requires`, and requires only what it cannot run without. "Looks better
  with" is `optional`. Never count on a mod just because it is on for you.
- What it does with another mod goes in `patches\with\<that mod>\`, or asks the engine at run time. The other mod
  missing is normal, never an error.
- Turned off, it leaves nothing running and nothing broken: its code, files and text are out of the next build by
  themselves; what it put in a save must load without it (best in quests.json: the game itself carries that along, even when it saves
  to another slot with the mod off; a file of your own beside the save stays behind in the old slot; never use
  bytes the game reads) and come back with it.
- Two mods need the same engine change: it becomes a service, not a copy in each and not a `requires` between them.

**The list's order** only matters for files two mods both replace (a picture, a model, a text): the lower one wins, and
the Mod Manager marks such mods orange unless `load_after` says it is meant. **Code does not follow the list**: patches
go on in one fixed order (by name, then `requires` and `load_after`), so the same mods always give the same game.

**Profiles** (top of the Mods tab, `dcmod.py profile`): Vanilla, Vanilla+, Remastered, Expanded, Open World, Multiplayer
and Complete are made from the `tags` and `multiplayer` of the mods you have; **Save as...** keeps your own selection.
Build & Play then makes the game for exactly those mods.

**New Mod...** in the Mod Manager makes the folder and a `mod.json` for you.

---

## 2. Content mods (no rebuild needed)

### Replacing game files – `data\`

Put a file at the same path as the game's file under `Chronicle\port\run\data`. Your real game data is never
touched: on Play the Mod Manager builds `port\run\data_modded` from links to the game's files plus your mods'.

### Textures

Textures are PNGs under `data\textures\...`. Easiest way: the Mod Manager's **Textures** tab.

1. Pick your mod at the top (any mod; make one with New Mod first).
2. **Replace any game texture...** – pick the game's PNG, then your picture. Or select one your mod already
   has and use **Replace with my picture...**.
3. Your picture is fitted to exactly 1, 2, 4 or 8 times the game's size, every smaller (mip) level is made
   from it, and the same picture everywhere else in the game (the game keeps copies) is replaced too.
4. **Save a copy to edit...** gives you the current picture to paint over in any paint program.

Rules the game enforces (Check Mod tells you if you break one):

- A replacement is the **same size** as the game's, or **exactly 2, 4 or 8 times** it, same shape.
- Bigger than the game's needs the **HD Texture Loader** mod on (the loader for big textures). Put
  `"requires": ["HD Texture Loader"]` in your `mod.json`.
- Mip levels (`_1.png`, `_2.png`, ... next to `_0.png`, listed together in the folder's `.json`) must each be
  half the one before. The Textures tab makes them for you.

Reviewing a texture pack: the Textures tab shows the game's own, HD Textures' and your mod's picture side by side
for every texture, grouped by place. Space turns one off (it moves to your mod's `_off\` folder, nothing is
deleted) so the one below shows again.

**Relief (depth on places)** comes with the **Modern Grass & Relief** code mod (on by default). It shades the textures of places (towns, dungeons, the title castle) as if
they had depth: brighter is higher, so mortar lines, cracks and roof tiles catch the light from the scene's
strongest light, and hollows sit a little in shadow. Textures in a figure's folder (anything with `chara`,
`monstor`, `item`, `weapon`, `wep`, `effect` or `anime` in its path) are left flat: characters, monsters,
items and effects. Your own textures get it too: paint them with light tops and dark gaps, as real stone looks,
and they pick up the depth for free. It fades out in the distance, where it would only shimmer.
`KZ_RELIEF=0` turns it off, `KZ_RELIEF=1.5` makes it stronger (up to 1.75; default 1). `KZ_RELIEF_LOG=1`
lists each texture drawn once, with `relief` or `figure, none`.

### Grass, flowers and the air of a town – `data\grass.json`

With the **Modern Grass & Relief** code mod on (the default), the PC port grows plants on the towns' ground and puts little things in the air: Norune has a meadow with
wildflowers and butterflies; Matataki grass, ferns, bluebells and fireflies; Queens (a stone port) only
butterflies; Muska Lacka dry tufts and blowing sand; Yellow Drops clusters of earthy mushrooms and rising spores. Grass reaches
the horizon (fewer, wider blades far away), sways in the wind and parts around Toan. Which ground grows what is
decided by the ground's texture name. A mod changes it with one file, `data\grass.json`:

```json
{
  "distance": 2600,
  "textures": {
    "e01b05": { "height": 5.0, "spacing": 1.2 },
    "e02b04": { "off": true },
    "e03b09": [
      { },
      { "shape": "flowers", "colour": [80, 120, 45], "heads": [[250, 210, 60], [255, 255, 255]], "spacing": 5, "patches": 0.3 }
    ]
  },
  "motes": {
    "e03b03": [ { "type": "pollen", "count": 200, "colours": [[255, 250, 230]] } ],
    "e04b01": { "off": true }
  }
}
```

- **textures**: `{fields}` changes the texture's first layer (its grass); a list `[{...}, {...}]` gives all its
  layers (grass, then flowers among it, ...); `{"off": true}` grows nothing there.
- Layer fields (all optional): `spacing` (gap between clumps, smaller = thicker, default 1.9), `height` (4.2),
  `width` (0.34), `blades` per clump (9, 1–16), `spread` (1.7), `base`/`tip` brightness (0.42/1.02), `green` (1.0, how
  much fresher than the ground), `sway` (1.0), `lean` (1.0; more for tufts and ferns that splay out), `slope` (0.55:
  ground steeper than this grows none).
- `patches` (0–1, default 1): the share of the ground it grows on, in patches with bare ground between, and
  `patch_size` (world units, default 40) how big those are. Everything but the grass uses them (flowers 0.28,
  ferns 0.25, desert tufts 0.3, mushrooms 0.025 in clusters of 12): inside a patch `spacing` is the density.
- `vary` (0–2, default 1): how much it changes across the ground: patches of taller and shorter growth and wide
  drifts of drier, yellower grass. 0 makes it even everywhere. Plants also grow shorter towards a path (where
  a texture that grows meets one that does not), and the wind's gusts roll a faint sheen over the field.
- `shape`: `"blades"` (default), `"flowers"` (stems with a five-petal head) or `"mushrooms"` (stem and cap).
- `colour` `[r, g, b]` (0–255, or 0–1): the plant's own colour instead of the ground texture's (flowers and
  mushrooms always use it). `heads`: a list of colours for flower heads and mushroom caps, one picked per clump.
  `glow: true` draws it unlit, as bright in the dark.
- **motes**: by the town's main ground texture (Norune `e01b01`, Matataki `e02b01`, Queens `e03b03`, Muska Lacka
  `e04b01`, Yellow Drops `e05b01`), a list of `{"type": ...}`; `{"off": true}` for none. Types: `pollen`,
  `fireflies`, `dust`, `spores`, `butterflies`, `birds` (flocks wheeling high up), `flock` (birds that fly in, land
  on flat things near Toan such as roads, fences and crate tops, hop and peck, and fly off when he comes close).
  Fields: `count`, `size`, `radius` (around the camera), `low`/`high` (above Toan's feet), `speed`, `colours`. For a
  `flock`: `count` is the most birds in one, `size` a bird's length, `speed` its flight, and `colours` come in threes
  (back, belly, beak and legs), one three per look.
- `distance` is how far grass is drawn (world units; Toan is about 15 tall). With a shader pack each blade is drawn
  about three times (its shadow too), so a lower distance helps a slow machine.
- To find a texture's name: start the game with `KZ_GRASS_LOG=1` set; the log lists every ground texture of the
  place you are in, and what grows on each. Every 3 seconds it also prints the grass's work: meshes built,
  milliseconds, "waits" (patches shown at their old detail while the new one is built) and "holes" (patches
  with nothing ready to draw: normal for a second after a town loads, 0 after that).
- Blades without a `colour` take theirs from the ground texture under them (moved off dark spots and see-through
  edges), so a plain base picture under the grass looks best.
- Live reload picks up changes to `grass.json` with the town. Players can turn all of it off with `KZ_GRASS=0`.

### Fishing – `data\fishing.json`

With the **Fishing Overhaul** code mod on, hooked fish fight (a tension bar, runs to steer against, a line that can
snap), which fish swim at a spot depends on the time of day (and the weather and season with the **Weather** and
**Seasons** mods on), each spot has rare legends, and Triangle at a fishing spot opens the Fish Guide (pages: Fish,
Tackle, Prizes, Aquarium, Contests, Requests). Rods bought with fishing points take harder fights; like Dark Cloud's
weapons they build up from catches (+1 to +5) and grow into the next rod of their family. In the fight, L1/R1 set the
drag, the fish's strength shows, and striking quickly when it takes the hook sets it well. Lures change which fish
come, goals (kinds caught, legends, catches, one fish, the whole guide) give items, lures, rods or points, and
villagers ask for fish (talk to them in town, or see the Requests page), and new fishing spots can be placed by
the water in any town. Now and then
a fish comes in a rare colouring, or the bait catches something that is no fish at all. A fish just caught can be kept
in the aquarium, fed bait to train it, bred, and raced against the villagers' fish (Dark Cloud 2's race, brought over
whole); fishing contests run at set spots and hours. All of it is data. A mod changes it with one file,
`data\fishing.json`; everything left out stays as it is.

**The easy way: the Fishing Editor** (Creation Kit → **Fishing...**, or `pyw ModManager\fishkit.py`). It shows the
fishing data in pages (Fish; Spots, with each fish's chance at each hour; Tackle, with rod experience; Prizes and
Ranks; Aquarium and Races; Colourings, Odd Catches and Contests; Requests; Fight Test, which fights a fish 100 times
with every rod, careful and greedy, and shows how often it lands, snaps and how long it takes), checks it, and
saves the whole file into the mod you pick (**New Mod...** makes one that loads after Fishing Overhaul). Its starting
point is `Fishing Overhaul\defaults\fishing.json`, the mod's built-in data. With the game started from the Mod
Manager, a save reaches the running game: the guide, tackle and prizes at once, the fish in the water at your next
visit to the spot. `py ModManager\fishkit.py --check FILE` checks a file by hand; `py ModManager\fishkit.py --sim
FISH [ROD] [DRAG] [FILE]` prints the fight test.

By hand:

```json
{
  "fights": true,
  "fish": {
    "1":  { "size": [10, 20], "points": [20, 50], "fight": 0.3 },
    "55": { "name": "Ghost Carp", "looks_like": 6, "size": [20, 30], "points": [300, 500],
            "bait": { "Mimi": 1.0, "Evy": 0.5 }, "fight": 0.9, "legend": true }
  },
  "spots": {
    "0": { "name": "Norune", "count": 4, "rain_bonus": 1, "fish": [
      { "fish": 1, "weight": 25 },
      { "fish": 6, "weight": 25, "time": { "night": 0.5, "morning": 2 } },
      { "fish": 55, "weight": 3, "time": { "day": 0, "evening": 0, "morning": 0 },
        "weather": { "rain": 3 }, "season": { "winter": 0 } }
    ] }
  }
}
```

- **Fish** are numbered. 0-17 are the game's own (0 Bobo, 1 Gobbler, 2 Nonky, 3 Kaji, 4 Baku Baku, 5 Mardan Garayan,
  6 Gummy, 7 Niler, 9 Umadakara, 10 Tarton, 11 Piccoly, 12 Bon, 13 Hamahama, 14 Negie, 15 Den, 16 Heela, 17 Baron
  Garayan); 18-22 are the mod's first legends (Norune Lord, Mossback, Twilight Nonky, Old Salt, Sand Sovereign);
  23-46 are the mod's own kinds (five or so for each town's water), 55-60 the moon's, and 47-54 its great legends (Old Man Nonky,
  Ancient Umadakara, Lunar Garayan, Queen's Leviathan, Pharaoh Garayan, Celestial, Eternal and Abyssal Garayan). A new
  number up to 63 is a new fish; it needs `looks_like`, the game fish whose model it uses. The game's catch message
  names the fish itself, and the game's own record board (and its Mardan Garayan count) only counts the game's own
  fish. Fields: `name`, `size` [usual, largest] (the catch shows size × 10 as cm), `points` [smallest, largest
  fish], `bait` (how much it likes each bait, 0-1; a bait left out is 0: Evy, Mimi, Prickly, Throbbing Cherry, Gooey
  Peach, Bomb Nuts, Poisonous Apple, Mellow Banana, Carrot, Potato Cake, Minon, Battan, Petite Fish), `fight` (0 a
  minnow, 1.25 a legend; bigger fish of a kind fight harder), `legend` (the guide marks it and tells its rumour
  before it is caught), `tint` [r, g, b] (light added to its borrowed model when held up, 0-255, so a kind of its own
  looks its own), `magic` (0-1: a rod with less magic cannot hold it, and it slips the hook) and `heft` (its weight
  in kg at 100cm; the guide and the catch show weight from the length, cubed).
- **Spots** are numbered as the towns' scripts load them: 0 Norune, 1 and 2 Matataki, 3 Queens, 4 Muska Lacka. A
  spot you list replaces that spot's `fish` list. `count` is how many fish swim (1-6), `rain_bonus` adds that many in
  the rain. Each entry's `weight` is its share; `time` (day, evening, night, morning), `weather` (clear, rain, storm,
  snow, sand) and `season` (spring, summer, autumn, winter) multiply it (left out: 1; 0: never then). Without the
  Weather or Seasons mod, weather and season don't count.
- **New spots** are 5 to 15, each with its own `fish` and a `place` by the water in a town. The mod's own spot 5,
  Norune Pond Bank, is `"place": {"town": 0, "angler": [105, 0, 380, 1.571], "fish_area": [155, 320, 275, 440],
  "water": [-13, -45], "radius": 30}`. `town` is 0
  Norune, 1 Matataki, 2 Queens, 3 Muska Lacka, 23 Yellow Drops (4 is inside the Moon Factory); `angler` is where Toan stands and which way he faces (x,
  y, z, radians); `fish_area` is where the fish swim (min x, min z, max x, max z); `water` is the water's level near and
  far, below where he stands; within `radius` of his place "Cross Fish here" shows and Cross starts fishing (he needs
  the fishing rod, as at the towns' boards; not with a villager close by). To get the numbers: stand there in the game,
  face the water, and type `fish spot` in the Dev Tools console; it prints the place (the fish area a little ahead of
  him). The mod runs its own script for it (`Fishing Overhaul\data\gedit\fishing\spot.stb.dcs`), so it works in every
  town, and quitting and changing bait work there as at the towns' own spots.
- **River spots** (v0.6) have `"place": {"town": 0, "river": true, "joins": [0, 5]}` and no angler: Cross on any
  bank of that town's rivers (filled with water) fishes there, facing the nearest river piece. The mod's own are 6
  Norune River and 7 Matataki Stream. `joins` names the pond spots the river's water runs into: in a town where a river
  is dug right next to a pond (the mod lets the Georama do that; the bank opens and the water becomes one), the river
  and those pond spots share all their fish.
- **Shore spots** (v0.9) have `"place": {"town": 23, "shore": 0, "fish_area": [-1200, -1200, 1200, 1200]}` and no
  angler, for water that is part of the town itself (a canal, a lake): `shore` is the height of the water and
  `fish_area` is all of it. Cross fishes from any bank 8 to 60 above it, when he faces open water. The mod's own are 8
  Queens Canal and 10 Yellow Drops.
- The guide writes its hints (where, bait, when) from this data, so a new fish documents itself.
- **Rods** (`"rods": [{"name", "price", "line", "reel", "sensitivity", "control", "magic", "evolves": [{"rod",
  "level", "fish"}]}]`, up to 12): bought on the guide's Tackle page with fishing points (`price` -1: never sold);
  the first is everyone's and free. `line` is how much strain the line takes and `reel` how fast it reels in (1 = the
  first rod's; 0.5-3). `sensitivity` (0-1) widens the moment to strike (12 frames + 30 × sensitivity after the fish
  takes the hook) and from 0.3 shows "STRIKE!", from 0.45 also "Nibbling... wait"; `control` (0-1) takes up to 40% off
  a run's pull; `magic` (0-1) holds fish with that much magic. Each fish landed gives the rod in use 1 + fight × 10
  experience; `"rod_levels"` (five numbers, default 10, 30, 60, 100, 160) is the experience for +1 to +5, and each
  level adds 4% line and reel and 0.04 sensitivity and control. `evolves`: at `level`, once `fish` is caught (-1: no
  fish needed), the rod can grow into rod `rod` (Square on the Tackle page); it stays yours too, so a family can
  branch. The default rods: Old, Oak, Steel, Master's (sold) and Bamboo, River, Ocean, Moonlight, Lunar, Hunter's,
  Spirit, Ancient Royal (grown). **Lures** (`"lures": [{"name", "legend", "size", "points", "fish": {"5": 4}}]`, up
  to 16): only won as prizes; one on at a time. `legend` multiplies every legend's odds, `size` (0-1) draws bigger
  fish, `points` multiplies fishing points, `fish` multiplies those fish's odds.
- **Prizes** (`"prizes": [{"goal", "count", "fish", "item", "lure", "rod", "points"}]`, up to 32): `goal` is `kinds`
  (that many kinds caught), `legends`, `catches` (fish landed), `fish` (that fish, `count` times) or `all` (the whole
  guide). Each is given once (the save keeps which): `item` is a game item number (it waits while the bag is full),
  `lure` and `rod` are places in those lists (from 0), `points` adds fishing points. **Ranks**
  (`"ranks": [{"name", "kinds"}]`, fewest first) are the title the guide shows for kinds caught. A list you give
  replaces the whole default list.
- **Colourings** (`"mutations": [{"name", "chance", "tint": [r, g, b], "points"}]`, up to 7): each fish landed has
  `chance` (0.01 = 1%) to come in that colouring: it is held up tinted (light added, 0-255), gives `points` times the
  fishing points, and the guide lists the colourings caught of each fish. A kept one races a tenth better.
- **Odd catches** (`"odd_catches": [{"name", "chance", "spot", "item", "points", "rumour"}]`, up to 32): each bite
  has `chance` to be this instead of a fish, at `spot` (-1 anywhere). It fights weakly, gives a game `item` (if the
  bag has room) and/or `points`, and `"rumour": true` tells where and when a legend not caught yet takes the bait.
- **The aquarium.** After the catch message: keep the fish (it costs the points it just gave) or let it go. Kept fish
  have Dark Cloud 2's five racing figures (boost, endurance, tenacity, stamina, battle; 0-100) from their kind's
  fight and their size. **Foods** (`"foods": {"Mimi": {"boost": 2, "growth": 1}}`, by bait) say what each bait fed to
  a fish raises (the five figures, -20 to 20), how much it grows it (past 10, it gets bigger), and `swap_sex` (Dark
  Cloud 2's carrot). A fish eats about 30 times. Two of a kind and of each sex breed: the young get Dark Cloud 2's
  mix (the better figure and a seventh of the other) and may get a colouring. Letting a kept fish go gives its points.
  `"tank"` is how many it holds (1-10).
- **Races** (`"races": [{"name", "level", "points", "item", "rivals": ["Macho", ...]}]`, up to 4): Dark Cloud 2's
  race simulation, six fish, with its six tactics. Rivals' fish have figures around `level`. The winner gets `points`
  (second a quarter, third a tenth) and the first win `item`; each class opens when the one before is won. Racing
  tires a fish (less stamina); each fish caught and each feeding rests it.
- **Contests** (`"contests": [{"name", "spot", "time": {"morning": 1}, "goal", "catches", "rivals": [{"name",
  "skill"}], "item", "points", "needs"}]`, up to 8): entered on the Contests page at `spot` (-1 any) in those hours.
  The next `catches` fish landed there score by `goal` (`biggest`, `length` in all, `points`, or `rare` fish); the
  rivals' scores (skill 0-1) show while it runs. Winning gives `points`, and `item` the first time; `needs` is how
  many other contests must be won first.
- **Requests** (`"quests": [{"giver", "text", "fish", "min_cm", "colour", "time", "spot", "item", "points",
  "after", "town", "villager"}]`, up to 32): a villager's request. Talking to them in town gives a choice "About
  fishing...", where they say `text` and what they want (and thank you once it is done); the guide's Requests page
  lists them all. A `giver` named as the game names a villager (Laura, Pike, Gob, Basker, Toto, ...) is found by the
  name; `town` (0-4, as for spots) and `villager` (the game's number for them in that town) name someone else (-1:
  by the name). Land `fish` (-1 any) at least `min_cm` long,
  in colouring `colour`, at hour `time` (0 day, 1 evening, 2 night, 3 morning) and at `spot` (each -1: any). The
  first fish that meets it completes it and gives `item` (it waits while the bag is full) and `points`. `after` keeps it
  hidden until that request (its place in the list) is done.
- **The fight.** Hold Cross to reel, steer against runs with the stick, and set the drag with L1 (looser: the line
  runs out and strains less) and R1 (tighter: reels faster and tires the fish, but strains the line). The fish's
  strength bar falls as it runs against the line. A strike soon after the fish takes the hook starts it closer and a
  little tired ("Good strike!"); a late one starts it farther out.
- `"fights": false` brings back the game's own automatic landing.
- **The console** (with the Dev Tools mod on, ` in a town): `fish list [name]` lists the fish by number; `fish bite
  <fish>` makes every fish in the water that one, on any bait, from the next time fishing starts (`fish bite off`);
  `fish give <fish> [cm] [colour]` counts a catch (guide, rod experience, requests, prizes); `fish rod <rod>` gives a
  rod and puts it in use; `fish xp <n>` adds rod experience; `fish fp <n>` sets fishing points; `fish quests` lists the
  requests (open, done, waiting) and who asks where; `fish quest <n> done|open` marks one; `fish villagers` lists who is
  out in this town with the `town` and `villager` numbers a request takes, and how far each stands; `fish sim <fish>
  [rod] [drag]` fights it 200 times with the game's own fight; `fish spot` prints a `place` for where Toan stands; `fish
  reload` reads `fishing.json` again (also without the console: the Fishing Editor's saves and F6 reload it). Fish and
  rods can be given by number or by the start of the name. `KZ_FISHING_CMD="give 26; rod 4"` runs them at the first town
  frame (without the console too).
- To check: `KZ_FISHING_LOG=1` logs each fish picked for a spot and why, how each fight starts and ends, each
  colouring and odd catch, each fish kept, race and contest, each prize given, and each villager talked to (town and
  villager numbers, for a request's `town` and `villager`);
  `KZ_FISHING_CHECK=1` plays every
  fish's fight 200 times with a careful and a greedy test angler and prints how often each lands, snaps or escapes
  (legends with every rod and every drag); `KZ_FISHING_AUTOPILOT=careful` fights in the game as that careful angler;
  `KZ_FISHING_STRIKE=<frames>` counts every strike as that many frames after the hook;
  `KZ_FISHING_ODD=<n>` / `KZ_FISHING_COLOUR=<n>` make every bite that odd catch / colouring (numbers from 0);
  `KZ_FISHING_KEEP=1` keeps every fish (0 lets each go) without asking; `KZ_FISHING_EXPORT=FILE` writes the whole
  data the game uses. The guide's record, the tackle, the aquarium, the contests, rod experience and requests are kept
  in the save slot's spare bytes; turning the mod off leaves the save as it was.

### 3D models – furniture, characters, anything

Every model in the game is also a glTF file next to the file it comes from, for example:

- a room's furniture: `Chronicle\port\run\data\gedit\e01\in\i01h01\i01h01m.scn.offset_5184.gltf` (Toan's house)
- a character: `Chronicle\port\run\data\chara\c01d.gltf` (Toan)

Steps:

1. In Blender: for a character, first set **Output Properties → Frame Rate** to **30** (the game's; Blender's
   24 shifts every key a little). Then **File → Import → glTF 2.0** and pick the game's `.gltf`.
2. Change the meshes however you like: reshape, add or remove triangles, a whole new object. Keep each
   object's **name** (the game matches by name; `kao.001` counts as `kao`), and keep the **material names**
   (each is a game texture, like `i01t04`; Blender's `i01t04.088` is fine; to repaint, replace that texture as
   above). New triangles: give them one of the materials already there.
3. **File → Export → glTF 2.0**, format `.glb`. For a character whose animations you didn't change, open
   **Animation** in the export options and untick it (the game keeps its own, and Blender is much faster). If you
   changed or added animations, first delete the actions you didn't touch (Blender's Outliner → Blender File →
   Actions) and keep Animation ticked. Everything else as Blender has it (tested with Blender 5.3). Don't use
   Object → Apply → Transforms on the game's objects.
4. In the Mod Manager select your mod, press **Add 3D Model...**, pick the game's `.gltf` you started from,
   then your export. It goes into your mod as `data\...\<same name>.mod.gltf`.
5. Press **Check Mod**: it names the objects you changed, new bones, the animations that play, and warns about
   names the game doesn't have.
6. Turn the mod on and Play.

Only objects whose shape you changed are swapped; everything else, including what Blender exported untouched,
stays the game's own.

Limits:

- An object's collision (where you can walk) stays the game's.
- Moving or turning one of the game's objects in Blender is ignored. Move furniture with the room editor (below).
- **A new object** (a new name) in a room's export is added to the room where it stands in Blender, drawn with
  your mesh: Add 3D Model writes it into `<file>.scn.add.json` (below). It has no collision (you walk through it),
  and it goes only into the file you started from (`i01h01m` is the daytime room; `e` evening and `n` night are
  separate files: export from each, or copy it there with the room editor).

Characters:

- **Parts that bend** with the skeleton (Toan's body, `skin`) can be reshaped like anything else; they bend by
  the weights in your export (Blender's vertex groups), so painting weights works. Parts that move as a whole
  (head `kao`, hands, feet, hat, bag, belt) move with their bone.
- **Animations**: an animation (Blender action) named like one of the game's (`run`, `walk`, `idle`, ... – the
  names Blender shows after import) plays in its place, at the same length. Keep its start and end where they
  are; the game decides when each one plays. Ones Blender adds under other names are not played.
- **New bones**: add a bone under one of the game's (Edit Mode, parent it to e.g. `jnt1_1`, the hips), give it
  vertices in a vertex group of its name, and key it in the game's actions. It moves with its parent bone, plus
  how your animation turns it (where none does, it holds the pose you exported).
- Animations of an event (`e28c01d/...` in Toan's file) play from the event's own model: change them in that
  model's file (`dun\d01\event\e28c01d.gltf`); Check Mod tells you which.
- If Toan's body looks torn apart right after importing into Blender, the game's glTF files have old bind
  matrices: run `py dev\fix_skin_binds.py --in-place` once (it changes only the numbers Blender reads, keeps an
  undo, and `--undo` puts them back), then import again.

### Sound effects and music

**Sound effects** (swings, hits, menus, footsteps, voices...): each is a sample in one of the game's sound banks.

1. In the Mod Manager select your mod and press **Add Sound...**. The first time, it exports the game's sounds
   to `ModManager\.sounds` (a few seconds; the game's data isn't changed). Listen to them there:
   `sound\banks\<bank>-<number>.sound\samples\0.wav, 1.wav, ...`. A bank's name hints where it's used: `e01`
   Norune, `e03` Queens, `e04` Muska Lacka, `d01`... the dungeons.
2. Pick the sample you want to replace, then your recording (`.wav`; any length and rate, mono or stereo).
   It goes into your mod at the same path, under `data\`.

The new sound plays wherever the game played that sample, at the same pitches (an instrument sample is played
at many notes). It loops if the game's did. By hand: put your `N.wav` at
`data\sound\banks\<same folder name>\samples\N.wav` in your mod.

**Music**: press **Add Sound...**, pick a track's `.json` in a `sequences` folder of the export (its name is the
track, e.g. `e01a_a`), then your recording (`.ogg`, `.flac` or `.wav`). It goes into your mod as
`data\soundtrack\e01a_a.ogg` and plays instead of that track, whatever the player's Soundtrack option says
(a player's own Custom Soundtrack still wins). An optional `data\soundtrack\e01a_a.json` sets how it plays, in
seconds: `{"gain": 1.0, "loop": true, "loop_start": 12.5, "loop_end": 150.0}`.

**Check Mod** checks the bank, the sample number, the track name and the settings. The game's log names what a
mod replaced (`sound: N sample(s) replaced from ...`, `soundtrack: e01a_a.sq plays ...`).

### Rooms and towns – `.scn` files

Move, turn, raise, copy or delete furniture:

- **In the game:** walk into a room, press **F5**. Mouse look, WASD fly, click to pick up / place, Q/E turn,
  R/F raise/lower, **Ctrl+D copies** the object you aim at (it follows you, click to put it down, right-click
  drops it), Delete removes, Ctrl+Z undo, **Ctrl+S saves** into the mod `Room Edits` (all three times of
  day). Turn `Room Edits` on in the Mod Manager: with it on, a save shows at once (live reload, section 4).
- **World Editor → Towns & Interiors:** moving, turning and deleting in a 3D view, saved into the World Editor
  project's mod (no copying there yet).

A `.scn` must keep the game's exact size (the editors only rewrite object positions). Added objects live
beside it, in `<file>.scn.add.json` in your mod:

```json
{"version": 1, "objects": [
  {"scene": 5184, "copy": "obj60", "name": "obj60_1", "matrix": [1,0,0,0, 0,1,0,0, 0,0,1,0, 10,0,-20,1]},
  {"scene": 5184, "copy": "obj58", "name": "lamp_new", "mesh": "lamp_new", "matrix": [2,0,0,0, 0,2,0,0, 0,0,2,0, 0,12.25,12,1]}
]}
```

- `scene`: which of the file's scenes (the number in its published `<file>.offset_<n>.gltf`).
- `copy`: one of that scene's objects; the new one is a copy of it and everything under it (and its
  collision boxes, when the room editor copied it).
- `name`: up to 31 letters. `parent` (optional): the object to put it under; by default the copied one's parent.
- `matrix`: where it stands in the room, 16 numbers as the game stores them (numbers 13-15 are the position).
- `mesh` (optional): draw it with this object of your mod's `<file>.offset_<n>.mod.gltf` instead of the copy's look.

**Check Mod** checks all of it; the game's log says `rooms: ... N object(s) added to scene ...`.

### Dungeon floors

World Editor → paint a floor layout. It needs the **Dungeon Floors (Creation Kit)** code mod on (it adds the
loader for custom floors).

### New dungeons – `data\dun\extra\<id>.json`

Needs the **More Dungeons** code mod on. A dungeon beyond the game's seven is one file in your mod:

```json
{ "name": "Example Temple", "base": 3,
  "script": "dun/script/mytemple/event.stb", "messages": "dun/script/mytemple/mytemple_{lang}.mes" }
```

- `base` (0-6): the dungeon whose tables it runs on (enemies, items, floor count, music, title banner).
- `script` / `messages` (optional): its own event script, which picks the floor maps it loads (`dun/<map>.cfg`
  plus `dun/mpd_pack/<map>.mpd` in your `data\`). Leave them out to use the base's (its boss and events too).
- `escape` (optional, default `true`): `false` makes Escape Powder (and the Fairy King) do nothing there.
- `town` (optional): the town map number its exit leads to (0 is Norune); left out, the base dungeon's town.
- It has its own progress (deepest floor, kills) and no Atla. Its progress is saved beside the save as
  `dungeons.json`; the save itself is never changed, so old saves and turning the mod off are safe.
- Test it with `--jump dungeon:<id>`. A code mod enters it with `ExtraDungeonEnter("<id>")`
  (`extra_dungeons.hpp`); `ExtraDungeonEnter("<id>", 0)` skips the floor choice and starts on the first
  floor. See the **More Dungeons Example** mod, and **Beyond the Walls** for a dungeon you fall into.

### Scripts: events and monster AI – `.stb.dcs`

The game runs its town events, dungeon events and every monster's behaviour as scripts (`.stb` files for a small
script machine in the engine). dcscript turns them into readable C-like text and back, so you change what
monsters do and what happens in events **without rebuilding the game**:

1. Find the script: `py ModManager\dcscript.py list` (monsters by name: `list skeleton` gives
   `dun/monstor/e03a.stb (Skeleton Soldier)`; town events are `gedit/<town>/event.stb`, a house's
   `gedit/<town>/in/<house>/event.stb`, a dungeon's `dun/script/d0N/event.stb`).
2. `py ModManager\dcscript.py get dun/monstor/e03a.stb "mods\My Mod"` writes
   `My Mod\data\dun\monstor\e03a.stb.dcs`, the game's own script as text (a town's also gets a `.messages`
   file beside it: keep it).
3. Edit it and save. With the mod on, the Mod Manager compiles it into the game's data (a script with an error
   is left out, and the log names the line: the game keeps its own). Live: see section 4.

```c
script monster;                               // which game functions it can call: monster or event
main = program_100;                           // the function run without a program number
program 100 = program_100;                    // monsters: 1 set-up, 50 first seen, 100 behaviour, 110 hit, 120 killed

func program_100() {
    int v0;
    float v1;
    GET_DISTANCE(&v1);                        // game functions fill the variables you pass with &
    if (v1 < 30.0 && v0 == 0) {
        SET_MOTION(8, 0.25, 4 | 2);           // a motion, by number
        v0 = 1;
    }
    while (v0 != 0) {
        wait;                                 // this frame is done: carry on next frame
        CHK_MOTION_FRM(&v0);
    }
    return 0;
}
```

The language: `int`/`float` variables and arrays (`int v2[4];`), `= + - * / % & | == != < <= > >= && || !`,
`(int)`/`(float)`, `sin()`/`cos()`, `if`/`else`, `while`, `break`, `continue`, `return`, `wait;` (the script
pauses until the next frame), `end;` (it stops), `print(...)` (to the game log), your own functions, and the
game's: `py ModManager\dcscript.py names monster` (or `event`) lists them, with the engine's own names
(their C++ is `Chronicle\port\src\game\runscript_opcodes.cpp` for monsters, `editloop3.cpp` and
`btsysscript.cpp` for events: read it to see what a function's arguments are). Variables keep the slot numbers
the game used (`v0`, `v1`; arguments `a0`, ...): rename them as you like. `check` compiles without the game and
names the line of any mistake: `py ModManager\dcscript.py check "mods\My Mod\data\dun\monstor\e03a.stb.dcs"`.
Every one of the game's 285 scripts goes through text and back to exactly the same code (dev\tests).

### Items, weapons, prices – `datapack\`

Use the Creation Kit. It writes `datapack\gameplay\items\*.json` (same shape as the game's own tables, which
`darkcloud.exe --export-gameplay DIR` writes out). Check Mod compares your tables with the game's: same `kind`,
same `schema_version`, same fields and value types.

**Shops** (what each of the 18 shops sells, up to 20 items each) are the Creation Kit's Shops table, written to
`datapack\gameplay\items\shops.json`. They need the **Shops (Creation Kit)** code mod on (Build & Play once, then
"Refresh base data" in the Creation Kit). Prices stay in the Prices table.

**Enemies** (HP, defence, weapon wear, weapon exp, money and its chance, attachment drop weights, steal item,
rare drop, status chance, damage rates, knockback) are the Creation Kit's Enemies table, written to
`datapack\gameplay\items\enemies.json`. They need the **Enemies (Creation Kit)** code mod on, the same way.
A change reaches enemies when a dungeon loads. Models, scripts and attacks stay the game's.

**Chests** (what treasure chests can hold, per dungeon and its back floors: a list for the early floors, one for
the later floors, and a few for single floors) are the Creation Kit's Chests table, written to
`datapack\gameplay\items\chests.json`. They need the **Chests (Creation Kit)** code mod on. Small chests take the
list's items, big chests its weapons; an item listed twice comes up twice as often. The clown's offers and each
item's turn-down chance (ItemSetRateTbl) are not in it.

### Text – `lang\`

`lang\en_us.json` (and other languages) is `{ "message id": "new text" }`. The Creation Kit edits it; all
message ids come from `darkcloud.exe --export-text DIR`. Only the messages you list change; several mods' text
is layered in load order.

---

## 3. Code mods (the game is rebuilt)

The game's C++ source is `Chronicle\port\src` (the PC port), `Chronicle\port\include`, `Chronicle\ps2` (the
decompiled game) and `Chronicle\tools`. Start reading at `Chronicle\docs` (PC.md, ITEM_FRAMEWORK.md,
QUEST_FRAMEWORK.md, DIALOG_FRAMEWORK.md, UI_FRAMEWORK.md, MODEL_FRAMEWORK.md, AUDIO_FRAMEWORK.md).

**The easy way to make a code mod:**

1. In the Mod Manager press **Build only** once (it keeps a copy of the original source to compare with).
2. Edit the source files directly, in any editor.
3. Build and try it (**Build & Play**).
4. Select your mod and press **Patch from My Edits...**. Your edits become `patches\zz-edits-<time>.patch` in the
   mod. If they only fit on top of another enabled code mod, that mod is added to your `requires`; if they fit
   without it too, only to `load_after`.
5. Turn your mod off and on again any time: the Mod Manager takes your edits out of the source and puts them
   back. Nothing you captured is lost.

How patches are applied: before each build the Mod Manager puts the source back to the original, then applies
the `services` in use and every enabled mod's `source\` files and `patches\`, by name and then as `requires` and
`load_after` ask (a mod's patches in file-name order). A hunk
is looked for near its line number if the code moved; if its lines are gone, the build stops and names the
mod, patch, file and line. **Check Mod** tries every patch against the original source without building.

**A patch must fit in one place only.** A hunk whose lines are in the file twice goes to the copy nearest its line
number, which changes with the other mods that are on: the game builds and is wrong. Check Mod reports such a hunk as
an error; give it lines of context until it fits once.

**Services – `ModManager\services\<name>.patch`.** Small engine additions more than one mod builds on. They go on first,
once, and only while a mod that is on names them in `"services"`:

| Service | What it adds |
|---|---|
| `added_models` | `data\*.models.json`: models under new names, beside the game's own |
| `song_clock` | `audio::Mixer::SongClock`: where the playing song is, in beats |

Keep a service's names and meaning as they are once mods use it; add to it, or make a new one.

**Compatibility patches – `patches\with\<other mod>\`.** A change that only makes sense when another mod is on
too goes in a folder named after that mod, e.g. Seasons' `patches\with\Modern Grass & Relief\winter_grass.patch`
(no plants in winter). Those patches go on after every mod's own patches, and only while that mod is on, so the
two mods work alone, together and in any list order. Keep your other hunks' context clear of the other mod's lines
(3 lines of context is the default; fewer is fine).

Prefer `patches\` over `source\`: a whole file in `source\` replaces the file, so another mod's patch to that
file stops applying.

**Editing a file a code mod patches.** You can edit a file that an enabled code mod changes, but the edit is not
part of any mod yet. At the next build the Mod Manager takes your edit as a diff against the file as the mods left
it, puts it onto the original file, then applies the mods on top again: the edit stays and the mods' lines are not
doubled. If your edit touches lines a mod changed (or sits within 3 lines of them), or the file is one a mod adds,
it cannot be moved: the build stops, shows the edit and changes nothing. Either way, make the edit part of a mod
with **Patch from My Edits...** (`py ModManager\dcmod.py capture MOD FILE`) or undo it. `dcmod.py edits` and
`dcmod.py check` warn about such files before you build.

---

## 4. Testing

**Live reload: no restarting.** Start the game from the Mod Manager (Play, or `dcmod.py play`) and keep it
running. When you save a file of a turned-on mod (a texture, a Blender export, an add.json, a sound, a room
edit), the Mod Manager puts it into the game's data within a second or two and the game reloads:

- **the room you stand in is rebuilt** at once, with you where you stood: its furniture, added objects, models
  and textures. Unsaved room-editor edits are kept: then only the file list reloads (save or undo, press F6);
- **the town you walk in is loaded again** (a moment of loading), and you're put back where you stood, facing
  the same way, at the same time of day: its ground, buildings, textures, models, and Toan's model and
  animations. A change made while you're inside a house shows in the town when you walk back out;
- **a dungeon floor** is built again where you stand: same rooms and corridors, you on the same spot, its
  textures, models and monsters from the new files. It is a fresh floor: chests, items and monsters as when
  you came in. A back floor, and a change made during a fight or a cutscene, wait until the next floor;
- **sound effects**: the sound banks loaded now are built again, so a changed, new or deleted sample is
  heard from the next time it plays (a sound playing at that moment stops);
  **Music**: the next time a track starts.
- **scripts**: a town's or house's events with the town or room; a dungeon's events and its monsters' scripts
  with the floor (monsters on the floor start their script again: set-up, then behaviour);
- **F6** reloads by hand (for files changed some other way). The screen says "Mods reloaded".
- Code mods, data tables (Creation Kit) and text still need Play again (code: a build).

- **Check Mod** (Mod Manager) or `py ModManager\dcmod.py check "My Mod"`: everything above, plus what the mod
  does. Exit code 1 on errors, for CI.
- **Game Log**: the Mod Manager writes the game's output to `Chronicle\port\run\logs\latest.log` (the last 10
  runs are kept as `game-<time>.log`). Game Log shows the lines that look like problems and **which mod's file
  each one names**. When the game stops with an error, the Mod Manager says so and shows those lines.
- Start the game straight where you need it (Settings → launch arguments, or `dcmod.py play -- ARGS`):

| Option | What it does |
|---|---|
| `--jump dungeon:0` ... `dungeon:6` | straight into a dungeon (floor select) |
| `--jump e01` / `e03` / `e04` | straight into Norune / Queens / Muska Lacka, populated |
| `--jump room:gedit/e01/in/i01h01/i01h01m` | straight into a room (here: Toan's house, day) |
| `--give 1,2,3` | give the party these item / weapon numbers |
| `--reach 0:10` | with the **Dev Tools** mod on: open a dungeon's floor list down to a floor (dungeon 0-5, floor as the game shows it). Easier: Settings tab → Dev Tools. Saved with the game: use a copy of your save |
| `--fast-load` | skip loading-screen holds and fades |
| `--input FILE` | drive pad 1 from a script (see Chronicle\docs\PC.md) |
| `--frames N --screenshot PATH --offscreen` | run N frames without a window and save a picture: automatic tests |
| `--perf-log` | timings once a second |

With the **Dev Tools** mod on, the console (the <code>`</code> key) also places you, and an automatic test can type
into it: set `DC_CONSOLE_EXEC="wait 30; pos -450 50; camera 90; wait 20; where"` before starting the game, and
the commands run once you're in a town or dungeon (`wait N` = N frames):

| Console | What it does |
|---|---|
| `where` | mode, map, your place, facing and camera; in a town, the ground area and square under you (and whether it is a road or river), and each area's corner, so square (x, z) is at corner + (x, z) × 100 |
| `pos X Z [height] [facing]` | stand there in this town (town units, facing in degrees), the camera behind you |
| `camera ANGLE [distance] [height]` | turn the town camera about you; the angle stays, distance and height ease back into the town's range |

Example: `--jump e01 --frames 260 --offscreen --screenshot road.png` with the line above takes a picture of
Toan on a Norune road.

---

## 5. Sharing

- **Pack as .zip...** (or `dcmod.py pack "My Mod"`): checks the mod first and refuses while it has errors,
  then writes a zip with the mod's folder in it (without `_off\` and other leftovers).
- Others install it with **Install .zip...** in the Mod Manager.
- Ship only your own work: textures, patches, tables and text you made. Never the game's own files or a
  built `darkcloud.exe` – each player needs their own copy of Dark Cloud.

**Ready to release?** All of these, for every mod, every time:

1. `mod.json` says everything in the table of section 1, and `dcmod.py check "My Mod"` has no errors.
2. `dcmod.py test` passes: alone, with each other mod, and all without it.
3. It was **built and played** with only what it requires, not only with everything on, and the game was built and
   played once with everything on but it.
4. A save made with it loads without it, and again with it.
5. Co-op: it was played in step, or `multiplayer` is `none`.

(In the workshop, `dev\compat\matrix.py` does 2 to 4 for you: see its README.)

**Working as a team** (several people, or several tools, on one machine and one git repo):

- **One build at a time.** Every build, apply and "Patch from My Edits" takes a lock on the source
  (`ModManager\.source.lock`). A second one waits and says who is using it ("Waiting for the source: dcmod
  build (process 1234, since 14:02) is using it..."). The lock is the operating system's, so a crashed build
  leaves nothing to clean up.
- **Do the code mods still go together?** `dcmod.py test` puts every code mod's patches on the original source in
  memory: all of them, each alone, all but each one, every two, and every built-in profile (with what they require). A patch that only works
  because of another mod, or two mods changing the same lines, shows up as `FAIL` with the patch and the line.
  Nothing on disk changes; it takes about a minute. Two mods that touch the same lines on purpose: put the
  change that needs both into `patches/with/<other mod>/` (see 3, Code mods).
- **Check what you commit, not your half-done files.** `dcmod.py check --committed` checks the mods as git has
  them (HEAD, or a commit you name) and runs the test above on them. `dcmod.py hooks` installs git hooks that
  run it before every push of the mods repo (and the Mod Manager's self-checks before a push of the Mod
  Manager); `git push --no-verify` skips them once.
- **Releases in one step.** `dcmod.py release` packs every committed mod (`<Mod-Name>.zip`) and
  `All-Dark-Cloud-Mods.zip` into `ModManager\.release\mods`, after the check and the test above; it refuses if
  either finds an error. `dcmod.py release manager` packs `Dark-Cloud-Mod-Manager.zip` (the Mod Manager plus
  the launchers beside it). Add `--upload` to make them the latest GitHub release (needs `gh auth login`): tagged
  `vYYYY.MM.DD`, notes from the commits since the last release, and the download links of the mods' README
  get the new zips.
- **GitHub checks.** Both repos run their checks on every push (`.github/workflows/checks.yml`): the Mod
  Manager its self-checks, the mods repo the mods-together test against the original source the mods are
  made for (`ModManager\base\base.json`).

---

## 6. Command line – `py ModManager\dcmod.py`

```
list                       mods in load order, on/off, problems with the order
check [MOD ...]            check mods (all when none named); exit code 1 if any has errors
check --committed [REV]    check what git has (default HEAD) and try its code mods together
test [--base DIR]          do the code mods go on together? all, each alone, all but each, pairs, profiles
check --on                 the mods that are on, as a set: needs, versions, shared files, code together
info MOD                   what it needs, works with, shares and saves; who needs it in co-op
on MOD | off MOD           turn a mod on (with what it needs) or off (with what needs it)
profile [NAME]             the profiles, or change to one; profile save|delete NAME
pack MOD [OUT.zip]         check, then pack a mod to share
sounds [DIR]               export the game's sounds as WAV files to start from (ModManager\.sounds)
edits                      source files you edited by hand since the last build
capture MOD [FILE ...]     turn those edits into a patch in MOD
build                      apply the code mods and build the game (nothing to do when it is built with these)
play [-- GAME ARGS]        install the content mods and start the game
log [FILE]                 problem lines of the game's last log, with the mods they come from
release [mods|manager] [--upload]   zips for players from what is committed; --upload: a GitHub release
hooks                      git hooks: no push that fails the checks
selftest                   the Mod Manager's own self-checks
```

---

## 7. Not possible yet

- **New** sound effects in new places (only replacing the game's sounds).
- **New actions** (a move the game never plays) and longer or shorter versions of the game's: a mod's animation
  takes the place of one the game has, at its length. A new separate object on a character (a new name) is not
  drawn: make it part of the bending mesh, weighted to its bone.
- **Collision** for objects made in Blender (copies made with Ctrl+D keep theirs) and copying in the World Editor.
- **New game functions for scripts**: scripts call the functions the engine has (375 for events, 91 for
  monsters); a new one is a code mod (C++, a build).
- Quests and conversation choices exist as C++ frameworks (QUEST_FRAMEWORK.md, DIALOG_FRAMEWORK.md), not as data.
