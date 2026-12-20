#pragma once
// Character Overhaul mod: the playable characters' fine meshes, materials and small motions (character_look.cpp).

#include <functional>
#include <memory>
#include <string_view>
#include <utility>

#include "gfx/gfx.hpp"
#include "render/draw3d.hpp"

namespace dc::render {

struct CharacterLook;

/** What a fine mesh's strip takes from the game's model: its material and the scale of its texture coordinates. */
struct CharacterStrip {
    Draw3DStrip strip;
    float       su = 1.0f;
    float       sv = 1.0f;
};
using CharacterStripOf = std::function<CharacterStrip(std::string_view texture)>;

/**
 * The fine mesh of the character part whose points these are, or null: told by the points themselves, so every copy of
 * a character in the game is found and a model another mod changed is left alone.
 */
std::shared_ptr<CharacterLook> CharacterLookMatch(const float (*points)[4], int count, const CharacterStripOf &strip_of);

/** The game moved the points (skin, cloth): the fine mesh follows at its next draw. */
void CharacterLookPose(CharacterLook &look, const float (*points)[4]);

/** The game changed a material (fades). */
void CharacterLookMaterials(CharacterLook &look, const CharacterStripOf &strip_of);

/** The place a game cloth's fine mesh is kept (null: it has none), and whether it is still to be matched: the first time, and when
 *  another cloth has taken the address (its corners at rest differ). Kept here because the game's own statics are co-op state. */
std::pair<std::shared_ptr<CharacterLook> &, bool> CharacterLookCloth(const void *cloth, const float first[3], const float last[3]);
void CharacterLookClothGone(const void *cloth);

/** The visual to draw in place of `visual` at this distance: a fine mesh posed for now, or `visual` itself. */
const Draw3DVisual &CharacterLookPick(const Draw3DVisual &visual, CharacterLook *look, const float model[4][4], const game::RenderInfo &info);

/** Per strip as it draws: the material's maps, the face and how wet it is. */
void CharacterLookStrip(const Draw3DVisual &visual, std::string_view texture, gfx::MeshConstants &constants, gfx::TextureBinding &binding,
                        const float model[4][4], const game::RenderInfo &info);

/** Once a frame: time, and what the characters go through. */
void CharacterLookFrame();

} // namespace dc::render
