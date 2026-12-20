// Open World mod: one land that every town stands in. The land itself is game/open_world_land.cpp, walking, flying and
// going from one town to the next game/open_world.cpp.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gfx/gfx.hpp"

namespace dc::game {

class CCharacter;

class CCPoly;
class CBoxVu0;

namespace openworld {

inline constexpr bool kCoop = false; // true in co-op (coop/): every copy must do the same on the same tick, whatever each one's clock says

// ---- The land ------------------------------------------------------------------------------------------------------
// World coordinates: the game's units, Norune Village's origin at 0, 0; x east, z south, y up.

constexpr float kNowhere = -1.0e9f;
constexpr float kSea = -20.0f;
constexpr float kCeiling = 4700.0f; // as high as anyone flies
constexpr float kPitX = -6975.0f, kPitZ = -2700.0f, kPitRim = 60.0f; // the pit Brownboo Village lies in, and its rim's height
constexpr float kCastle[3] = {9450.0f, 3300.0f, 11700.0f}; // the Dark Heaven Castle's middle

/** One of the towns that stand in the land. */
struct Place {
    int         map;    // the game's map number
    const char *folder; // gedit/<folder>
    float       x, z;   // its origin in the world
    float       reach;  // how far its own ground goes from there
};
std::span<const Place> Places();
const Place              *PlaceOf(int map);

/** Reads the data and starts building the land on a thread; the first call only. */
void LandStart();
/** Waits for it the first time (behind the black a map begins with) and uploads it. Returns whether the land is there. */
bool LandReady();
/** Each frame: has the pictures whose season has come painted anew. */
void SeasonsFollow();
/** Draws it round the town `here`, whose origin is the drawing's origin. */
void LandDraw(const Place &here);

/** Builds the other towns' houses, roads and rivers anew where the save no longer says what they show. */
void PlotsFollow(const Place &here);

/** The land's height, and the height of whatever stands there: land, a town's hills, walls, roofs. */
float LandHeight(float x, float z);
float SurfaceHeight(float x, float z);
/** Whether (x, z) is inside a town, where its own walls and floors hold him, and not on a road out of it. */
bool  InsideTown(float x, float z);
bool  UnderRoof(float x, float y, float z); // something of a town stands well over him there
/** How high the place's own models may stand at (x, z): a road out of it cuts them down. */
float RoadCut(const Place &place, float x, float z);
/** Adds the triangle to out, in pieces small enough for RoadCut where it is near a road. (x, z): where its origin stands. */
void CutTriangle(const Place &place, std::vector<gfx::Vertex3D> &vertices, std::uint32_t i0, std::uint32_t i1, std::uint32_t i2, float x, float z,
                 std::vector<std::uint32_t> &out, int depth = 0);
using Corners = std::array<gfx::Vertex3D, 3>;
/** What closes the open back of the Demon Shaft's tower, out of one of its objects: a triangle's number and its copy turned into the gap. */
std::vector<std::pair<std::size_t, Corners>> TowerBack(const Place &place, std::string_view object, const std::vector<Corners> &triangles);
/** Units from the rim of Brownboo's pit: above 0 over the hole, under 0 on the land round it. */
float InPit(float x, float z);
/** Units to the coast: above 0 on land, under 0 out at sea. */
float Coast(float x, float z);
/** The trees, rocks and posts within `radius`: x, ground, z, how wide, how high, and whether of the woods (1; else it stands alone) each. */
void TreesNear(float x, float z, float radius, std::vector<float> &out);
/** The place that the sign he stands by names; -1: none. */
int  SignBy(float x, float z);

// ---- The journey ---------------------------------------------------------------------------------------------------

/** The town now loaded, if it stands in the land and the land is there; else null. */
const Place *Here();
void         TownLoad(); // EditInit
void         TownStep(); // EditLoop
void         TownDraw(); // after the sky, before the town
void         HintDraw();

/** What he walks on out of town, in place of polys[0, count). Returns the new count. */
int  WalkPolys(CCPoly *polys, int count, int capacity, const float *pos);
/** The same for what the camera may not go through. */
int  CameraPolys(const CBoxVu0 &box, std::vector<CCPoly> &polys, int count);
/** The walking camera's eye kept clear of the land about it. */
void CameraClear();
// The next town's pictures made ready before he is there (open_world_ahead.cpp).
void LoadBegins();                         // a map begins to load
void PictureRead(const std::string &path); // a picture the game read
void Ahead(const Place &town);             // each frame that he is near its land
void AheadQuit();
void Quit(); // the game has ended: its threads stop before what they use is gone
void AheadDone();                          // there, or turned away

/** Dran, left about Brownboo's pit (in the loaded town's own units), waits at its rim, by where one comes up. */
void ByTheRim(float &x, float &z);

/** Whether the loaded town's sheet of water, which goes where the camera goes, is left out: by Brownboo's pit, where it would lie in the hole, and far from the town, where it would lie over the sea. */
bool ByPit();

bool Outside(const float *pos, const CCPoly *polys = nullptr, int count = 0); // whether out there, or on a road out of a town, is where he walks
bool Outside();                 // as it last was
bool Out(int player);           // and whether another of co-op's is, 0 the game's own
int  LandPolys(CCPoly *polys, int count, int capacity, const float *pos); // what is underfoot there, if it is out of town
// Co-op: whose walk it is that asks, 0 the game's own player.
struct Walker {
    explicit Walker(int player);
    ~Walker();
};
void OtherStep(int player, const float *from, float *to, bool cross); // the others' steps, after the town's walls
void ShipKeepOff(float pos[3]);
void FolkKeepOff(float pos[3]);
int  FindsKeepOff(float pos[3]); // gives back the chest beside it, or -1
void FindsOpen(int chest);
bool Mine();                            // whether this screen is the player's who leads: his words show here alone

/** How he goes on in the next place. */
struct Arrival {
    int   map = -1;
    bool  carry = false; // he is put at pos; else the place receives him as it always does
    float pos[4]{}, rot[4]{};
    float camera = 0.0f, distance = 0.0f, height = 0.0f, time = 0.0f;
    bool  others = false; // co-op: the other players were round him, and still are
};
/** The main loop: whether he has come to another place, and how. Once. */
bool TakeArrival(Arrival &out);

// For whoever flies (patches/with/Ride Dran); coordinates of the loaded town.
bool  MayFly(float x, float z);
float Surface(float x, float z);
void  Flying(bool flying);  // each frame of it
void  DranBy(bool by);       // Cross is Dran's: no fishing then
bool  DranIsBy();
bool  AtHand();              // something else before him is what Cross is for: a door, a cave, a chest, somebody
bool  ChestNear();
bool  Travel(bool pressed); // a place to set down at is near: pressed goes there
bool  OnLand(float x, float z, float &height); // whether he could stand there out of town, and how high
/** Eases a colour from what it last was in the town he came from to this one's, slot by slot. */
void  Settle(int slot, float *rgb);
/** Whether this event of the ground's is a town's gate to the world map (the pause menu still has that): here he walks on. */
bool  Gate(int event, bool leads = true);

// ---- What is to be found out there (game/open_world_finds.cpp) ----------------------------------------------------
void  FindsLoad();              // a map begins
void  FindsReady();             // the land is there
void  FindsStep(bool flying);   // each frame that he is out of town
void  FindsDraw();              // with the place's own chests
float RoadAway(float x, float z); // how far the next road is, good to about 340 units
std::string Rumour(float x, float z);               // of the nearest chest still shut; empty: none is
bool  ShoreNear(float x, float z, float out[4]);    // x, height, z and heading (out to sea) of dry sand
// Fishing (patches/with/Fishing Overhaul), coordinates of the loaded town. angler: where he stands, and his heading; swim: the
// fishes' middle, x and z; water: its level and its floor from his feet.
bool  FishFrom(float angler[4], float swim[2], float water[2], CCharacter *who = nullptr);
int   CoastOf(CCharacter *who = nullptr); // the town whose coast it is
bool  RoadSide(int road, float along, float off, float out[4]); // the same by a road, 0 to 1 of the way along it, facing it

// ---- Who is to be met there (game/open_world_folk.cpp) --------------------------------------------------------------
void FolkLoad();            // a map begins
void FolkReady();           // the land is there
void FolkStep(bool flying); // each frame in a town's land
bool FolkTalks();           // in his step: true while he talks, so the place does not walk him
bool FolkTalking();
bool FolkNear(); // Cross is theirs
void FolkDraw();            // with the place's own chests
void FolkWords();           // with the HUD

// ---- Caves in the land: small dungeons through the More Dungeons mod (game/open_world_caves.cpp) --------------------
struct Cave {
    const char *id;  // data/dun/extra/<id>.json
    int         flag; // the game's, set when its treasure is taken
    int         last, item; // its last floor, from 0, and that treasure, as tools/make_caves.py has them
    int         town; // the one it belongs to: it opens with it, and its way out leads to that town's land
    int         road; // and lies beside this road: so much of the way along it, so far off it
    float       along, off;
    const char *key, *text;
};
const std::vector<Cave> &Caves();                  // those that are there: none without that mod
int                      CaveBy(float x, float z); // whose mouth he stands before; -1: none's
bool                     CaveFront(int cave, float out[4]); // x, height, z before it and the heading out of it
bool                     CaveStep(const char *&key, const char *&text); // each frame on foot out of town: whether he goes in; else what to say
void                     CaveWatch(std::string_view id); // each frame in a dungeon of that mod's
void                     CaveLeft(std::string_view id); // a dungeon of that mod's is left
struct Arrival;
bool                     CaveBack(Arrival &out); // a town begins: whether he comes out of a cave into its land

// ---- What he has rebuilt ------------------------------------------------------------------------------------------
float Rebuilt(int map);                          // of a town's wishes, how many are met: 0 to 1
bool  LampBy(float &x, float &z, float radius);  // a lantern by a road stands in the way: x, z moved out of it

// ---- The moon ship (game/open_world_ship.cpp) ----------------------------------------------------------------------
void ShipLoad();  // EditInit
void ShipStep();  // EditLoop
bool ShipSails(); // in his step: true while it carries him, so the place does not walk him
bool ShipUnderWay();
void ShipDraw();  // with the place's characters
void ShipHint();  // with the HUD
bool Open(int map); // whether the world map offers it
void Sail(int map); // to another place, which receives him as it always does

/** In his step: whether something out here has him (the ship, a talk), so the place does not walk him. */
bool  HoldsHim();
/** The same for the keys: no menu, no events. */
bool  Busy();

bool  Crossed(); // he came here over the land, rather than by the world map or a load

} // namespace openworld
} // namespace dc::game
