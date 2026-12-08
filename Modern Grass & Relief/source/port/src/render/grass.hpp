#pragma once

#include <cstddef>
#include <memory>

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
 * A visual's vertices moved in place (a remake): its plants grow again on the new shape. The town's ground is one
 * such grid; a river or a pond squashes the cells it digs, so no plants stand in the water. Nothing if it grows none.
 */
void GrassRecapture(Draw3DVisual &visual);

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
