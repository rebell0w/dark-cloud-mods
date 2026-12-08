#pragma once

#include <array>
#include <cstddef>
#include <memory>
#include <vector>

#include "gfx/gfx.hpp"

namespace dc::render {

struct Draw3DVisual;
struct Draw3DStrip;

/**
 * Town looks (PC port): plants grown on the ground wherever it is drawn with a texture listed for them (grass,
 * flowers, ferns, weeds, dry tufts, mushrooms), and little things in the air of each town (pollen, fireflies,
 * blowing sand, spores, butterflies). The list is built in; `grass.json` in the data (a mod) changes it (see
 * mods\MODDING_GUIDE.md, "Grass, flowers and the air of a town"). Blades take the ground's texture where they stand
 * unless given a colour; they sway in the wind and part around the player. KZ_GRASS=0 turns it all off.
 */
struct GrassField;

/** A visual is being finished (Draw3DFinishVisual): its triangle-list indices are still there. */
void GrassCapture(Draw3DVisual &visual);

/**
 * A visual was remade from its model data `ground` (its vertices `moved` in place, or not): its plants grow again if
 * the shape or the ground's bare cells changed. The town's ground is one such grid; a river or a pond squashes the
 * cells it digs, so no plants stand in the water. Nothing if it grows none.
 */
void GrassRecapture(Draw3DVisual &visual, const void *ground, bool moved);

/**
 * Where nothing grows on the ground model whose data is `ground`: the cells under its roads, rectangles {x0, z0, x1,
 * z1} in the model's own space. Set each time the town remakes that ground; its plants follow at the next remake.
 */
void GrassSetBare(const void *ground, std::vector<std::array<float, 4>> bare);

/**
 * Draws the grass of strips [first_strip, first_strip + strip_count) of `visual` right after they drew, with
 * their constants, texture and state (the transform gives the camera and the model).
 */
void GrassDraw(const Draw3DVisual &visual, std::size_t first_strip, std::size_t strip_count,
               const gfx::MeshConstants &constants, const gfx::TextureBinding &texture, const gfx::DrawState &state,
               const gfx::MeshTransform &transform);

/** Where the player stands (world), once a tick while walking: blades part around it. */
void GrassSetPlayer(const float world[3]);

} // namespace dc::render
