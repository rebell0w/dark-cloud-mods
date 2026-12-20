#pragma once
// Weapon Remaster mod: every weapon's fine mesh and materials (weapon_look.cpp).

#include "gfx/gfx.hpp"
#include "render/draw3d.hpp"

namespace dc::render {

/** A model has just been built: if it is one of the weapons, its fine mesh goes with it from now on. */
void WeaponLookFound(Draw3DVisual &visual);

/** The visual to draw in place of `visual` from here: its fine mesh, or `visual` itself. */
const Draw3DVisual &WeaponLookPick(const Draw3DVisual &visual, const float model[4][4], const game::RenderInfo &info);

/** A fine mesh's own pictures and the eye, as its strip draws. */
void WeaponLookStrip(const Draw3DVisual &visual, gfx::MeshConstants &constants, gfx::TextureBinding &binding, const float model[4][4],
                     const game::RenderInfo &info);

/** Once a frame. */
void WeaponLookFrame();

} // namespace dc::render
