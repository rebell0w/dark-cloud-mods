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
 * A small treasure box's item: in the Backrooms the supplies a shipping crate holds (Almond Water most of all,
 * Repair Powder, Royal Rations, Moth Jelly, the game's food and cures), picked with the game's rand(); elsewhere item
 * as it is. -1 (nothing) stays -1.
 */
int BackroomsChestItem(int item);

/**
 * How high a treasure box's lid sits on it (kind TREASURE_BOX_LARGE or TREASURE_BOX_SMALL; y the game's): in the
 * Backrooms its boxes are taller shipping crates (tools/make_crate.py); elsewhere y.
 */
float BackroomsBoxLid(int kind, float y);

/**
 * The water gauge's drain, times: 0.6 in the Backrooms, 1 elsewhere.
 */
float BackroomsThirst();

/**
 * The game's item a Backrooms supply is used like from the quick slot (Almond Water as Premium Water, a Royal Ration
 * as Cheese, Moth Jelly as Mighty Healing); any other item itself. Everywhere, since they leave with the party.
 */
int BackroomsItemAs(int item);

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

class CCPoly;

/**
 * After a Backrooms cell's part drew: notes where its shown odd objects stand (world boxes), once per cell a level.
 * They are solid, except one that would shut a corridor or a doorway (it lies across the cell's middle lines there).
 */
void BackroomsCellPropsDrawn(CFrame *const *frames, int count, int cell, int seed);

/**
 * Adds the four sides of the odd objects near pos (feet) as walls to the dungeon's collision triangles, up to capacity;
 * returns the new count. Low ones he steps over, high ones he walks under. Elsewhere nothing is added.
 */
int BackroomsPropWalls(CCPoly *polys, int count, int capacity, const float *pos);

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
 * True on the Backrooms' last level (BTW_LEVEL=18 too, for testing): the Stilt's hall, which dungeonmap.cpp builds in
 * place of rooms (one great room, the way in at its north, the way out across it); no odd objects there, the lights
 * dimmer and stuttering more. Its prize, the Liminal Edge (item 277), is handed over in a scene when the Stilt dies
 * (data/dun/script/backrooms/event.stb.dcs, program 510).
 */
bool BackroomsBossLevel();

/**
 * After a floor's monsters are laid out: on the last Backrooms level, the Stilt stands in the middle of its hall,
 * facing the way in.
 */
void BackroomsPlaceBoss();

/**
 * Just before a dungeon's exit leads to town: from the Backrooms, the town shows Toan falling out of the sky.
 */
void BackroomsLeave();

/**
 * In a town, once it can run an event: the script of the fall out of the sky (data/gedit/btw/fall.stb.dcs, its
 * program 1) the first time after leaving the Backrooms, with Toan's voice loaded for his yell; else nullptr.
 */
char *BackroomsTownScene();

/**
 * The name the soundtrack looks a music sequence up by: in the Backrooms, the BGM port's music becomes btw_boss on
 * the Stilt's level and btw_backrooms elsewhere, and the battle music (m01a_e, on any port) btw_combat, so
 * data/soundtrack/btw_boss.ogg (.flac, .wav) etc. play there in place of the game's music (which plays when there
 * is none); outside, the sequence's own name.
 */
std::string BackroomsMusic(std::string_view sequence, bool bgm_port);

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
