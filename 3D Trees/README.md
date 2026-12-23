# 3D Trees

The towns' trees were flat: one picture each, turned to face the camera wherever you stood. With this mod they are real
round trees, with a trunk, branches and a full crown of leaf clusters, and they look different from every side. They
lean a little in a slow wind, in gusts, all together across the town.

The painted tree line that runs all round the town's ledges is real trees too now: two rows of them along it, about 330,
with only the painted wall's dark trunks left low behind them as the shade deep in the wood.

Goro's clearing gets the same: its trees are round, and the painted wood all round the clearing is rows of real trees.
Norune's Georama trees (all four kinds) get round, leafy crowns made from their own leafy-ball pictures.

They are drawn with the game's own pictures: the town's tree (bark, and the painted crown as the shade inside) and the
leaves of Matataki's Georama tree for the leaf clusters. HD Textures and Seasons change them with the rest (autumn's
browns, snow lying brightest on the tops in winter).

With **Open World** on, the trees of its land are round and leafy too. There are thousands of them out there, so they
are a lighter cut than the town's.

With **Waving Cloth** on, its banners and sails still wave, and it leaves these round trees to this mod's sway (bending
thousands of leaf clusters one by one every frame would cost too much).

Needs a rebuild (Build & Play). Works alone; nothing in your save changes. `KZ_TREES3D_SWAY=0` keeps the trees still.

## How it works

- `data/gedit/e02/scene.scn.offset_5360.mod.gltf`, made by `tools/make_trees.py` from the game's published model:
  `py tools/make_trees.py <Chronicle>/port/run/data data`.
  - Each of Matataki's 68 billboard trees (`ki*__byna7f`) gets a round mesh of the same size (5 shapes per size):
    a trunk tube and branches from the picture's bark, lumpy clumps from inside its painted crown (darkened: the
    crown's shade), and 120 crossed leaf clusters spread evenly over the crown, cut from the Georama tree's leafy bush
    (`e02b18`), brightened by their point colours from under the crown to its top.
  - The tree line (`extru2__a40ns`, one painted wall of trunks and canopy) is replaced by the same wall kept to its
    trunks and 60 high, plus two rows of lighter trees along its foot (one on the town's side, one behind), standing on
    the ledge's own ground, kept clear of the billboard trees.
- `data/gedit/s01/scene.scn.offset_7088.mod.gltf` and its copy `s47/...offset_3440`: Goro's clearing, the same way:
  its 24 billboard trees, and the painted wood (`s02e0106` in `ha1__a7ft*`, which also hold hedge leaves, kept) cut to
  its trunks with two rows of trees along it.
- `data/gedit/e01/scene.scn.offset_{2981184,2997504,3006288,3010544}.mod.gltf`: Norune's four Georama tree models.
  Each crown of crossed pictures becomes a round crown filling the same space, from the part of the picture it showed
  (flat shadows on the ground kept); one model's flat trunks become round trunks.
- `data/trees3d/land.gltf`: Open World's light tree (210 points), the same build with fewer, bigger leaf clusters.
- `source/port/src/game/trees3d.cpp` + `patches/trees3d.patch` (one hook in `game/dataset.cpp`): a billboard whose
  mesh a mod made round is not turned to the camera any more, and its bounds are the new mesh's. A whole tree gets
  `w` in place of the billboard code in its name (`ki51__wyna7f`; a bare trunk `r`), and a second hook in
  `game/frame.cpp` leans those (and Norune's round crowns) about their foot as they are drawn: only the picture moves.
- `patches/with/Waving Cloth/trees3d_cloth.patch`: Waving Cloth leaves a model with a modelled crown (over 300 leaf
  triangles) to this mod.
- `patches/with/Open World/trees3d_land.patch`: Open World sets the light tree down instead of its two crossed pictures,
  with its baked shade and its two pictures (found by name; the leaf clusters fall back to the tree picture).
