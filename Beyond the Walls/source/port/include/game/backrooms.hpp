#pragma once

#include <string_view>

#include "gfx/gfx.hpp"

// Beyond the Walls: the Backrooms, an extra dungeon (More Dungeons, data/dun/extra/backrooms.json) the party
// falls into by pushing against a wall in the wrong place.
namespace dc::game {

/**
 * Called every frame the player walks on a random floor, with the move asked for and the move made. After
 * two seconds of pushing into a wall there is a small chance (1 in 300; BTW_NOCLIP_ODDS=N to change) that the
 * wall starts to hum; pushing on through 1.5 s of it clips the party out of the world (letting go stops it).
 * True when that happened: the caller starts the floor's exit fade.
 */
bool BackroomsWallPush(const float *intended, const float *actual);

/**
 * At the end of the exit fade: true (and the jump into the Backrooms made) when the party is falling.
 */
bool BackroomsTakeFall();

/**
 * After a Backrooms floor's map file applied its lights and fog: fluorescent light and a yellow haze instead.
 */
void BackroomsLighting();

/**
 * True in the Backrooms, where the base dungeon's torches are not drawn (and their crackle is silenced).
 */
bool BackroomsSkipFire();

} // namespace dc::game

namespace dc::render {

/**
 * In the Backrooms, draws the remodelled rooms' wallpaper, carpet, ceiling and baseboard (by the temple texture
 * names they use) repeating in world units, in one opaque neutral material with blending off, and turns the temple's other
 * textures yellow.
 */
void BackroomsBinding(std::string_view texture_name, gfx::TextureBinding &binding, gfx::MeshConstants &constants,
                      gfx::DrawState &state);

} // namespace dc::render
