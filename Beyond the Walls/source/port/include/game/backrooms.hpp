#pragma once

#include <string>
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

/**
 * The height an item spot (a treasure box, an atla) from the base dungeon's tables is placed at. The Backrooms'
 * floors are level (tools/make_rooms.py brings the temple's rooms 4 up down to 0), so spots in them come down too;
 * elsewhere it's y as it is.
 */
float BackroomsFloorHeight(float y);

/**
 * True while a Backrooms level is built or played. Its layout comes from the level number, so each level is the same
 * on every visit, it has up to 16 rooms of 3-6 cells a side (the grid's limit), and the mini-map is off.
 */
bool BackroomsBigFixedMap();

/**
 * The seed a Backrooms level is built from: fixed per level (BTW_SEED=N, for testing, builds every level from N).
 */
int BackroomsLevelSeed();

class CFrame;

/**
 * Before a Backrooms cell draws its part: shows at most one of the odd objects (furniture, doors and the like from
 * the towns) that tools/make_rooms.py added to the part's models as objects named btwp<n>, picked from the level's
 * seed and the cell, so a level keeps its objects; about one cell in four has one. Elsewhere nothing happens.
 */
void BackroomsCellProps(CFrame *const *frames, int count, int cell, int seed);

struct BT_ENEMY_FLOOR;
struct MONSTOR_MODEL;
class CCharacter;

/**
 * On a Backrooms level, the entities that live there in place of the temple's monsters (Facelings, Wretches,
 * Smilers, Deathmoths, Hounds, Clumps and Partygoers by depth, the Stilt alone on the last level); elsewhere nullptr.
 */
const BT_ENEMY_FLOOR *BackroomsEnemyFloor();

/**
 * How many monsters a floor lays out: count, or fewer on a Backrooms level (one, the Stilt, on the last).
 */
int BackroomsMonsterCount(int count);

/**
 * When a monster dies at pos (its feet): on the last Backrooms level (the Stilt's), a large treasure box with the
 * prize, the Noclipper (item 277, tools/make_sword.py), unless the party has one already.
 */
void BackroomsMonsterDied(const float *pos);

/**
 * A monster's .chr path: on a Backrooms level, an entity's remodelled copy (tools/make_entities.py) where there is
 * one; elsewhere path as it is.
 */
std::string BackroomsMonsterFile(std::string path);

/**
 * After a kind of monster is loaded on a Backrooms level: an entity's own name, life and size.
 */
void BackroomsMonsterLoaded(MONSTOR_MODEL &model, CCharacter &body);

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
