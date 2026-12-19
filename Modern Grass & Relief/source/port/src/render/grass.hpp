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
 * While on, visuals finished are drawn bare at first, and their plants grow on threads of their own (the Open World mod,
 * going over to a town still far off). Off, they are grown as they are finished.
 */
void GrassLater(bool on);

/**
 * A visual was remade from its model data `ground` (its vertices `moved` in place, or not): its plants grow again if
 * the shape changed. The town's ground is one such grid; a river or a pond squashes the cells it digs, so no plants
 * stand in the water. Nothing if it grows none. (Roads, rugs and yards lying on it hide the plants under their solid
 * parts when they are drawn.)
 */
void GrassRecapture(Draw3DVisual &visual, const void *ground, bool moved);

/**
 * Draws the grass of strips [first_strip, first_strip + strip_count) of `visual` right after they drew, with
 * their constants, texture and state (the transform gives the camera and the model).
 */
void GrassDraw(const Draw3DVisual &visual, std::size_t first_strip, std::size_t strip_count,
               const gfx::MeshConstants &constants, const gfx::TextureBinding &texture, const gfx::DrawState &state,
               const gfx::MeshTransform &transform);

/** Where the player stands (world), once a tick while walking: blades part around it. */
void GrassSetPlayer(const float world[3]);

/**
 * Weather mod (weather_birds.patch): called each frame it rains hard, storms or blows sand in the town. The town
 * birds leave and none come down until a second after it stops being called.
 */
void GrassSetFoulWeather(bool foul);

} // namespace dc::render
