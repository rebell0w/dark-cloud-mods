// World Restoration mod: the outsides the game's towns never had. Each region is one model, data/restoration/<name>.gltf,
// drawn wherever the region is in sight: in its own town, from a map that shares its coordinates, and in Open World's land.
#pragma once

#include <vector>

#include "gfx/gfx.hpp"

namespace dc::game {

class CCPoly;
class CBoxVu0;

namespace restoration {

/** After the sky, before the town. */
void Draw();

/** Adds what of it stands about pos to polys[count, capacity). Returns the new count. */
int WalkPolys(CCPoly *polys, int count, int capacity, const float *pos);
/** The same for what the camera may not go through. */
int CameraPolys(const CBoxVu0 &box, std::vector<CCPoly> &polys, int count);

/** One of the town's own scenes (its event.stb program) starts. */
void SceneStarts(int program);

/** Queens' canal goes out under the docks' steps: where the west edge of its sheet, which follows the camera, may be. */
float PastDocks(float west);

// For Open World (patches/with); coordinates of the region's own town.
constexpr float kNothing = -1.0e9f;
/** The highest of it at (x, z), for whoever flies over. */
float Top(int map, float x, float z);
// Something to walk on within a step of there, higher than `level`.
bool Stands(int map, float x, float z, float level);
/** Reads where the land makes room; on the game's own thread, before Shape. */
void  Shapes();
/** The land's height there once it makes room: level under what is built, low where water stands. Trees go from it too. */
void  Shape(int map, float x, float z, float &height, float &trees);

} // namespace restoration

} // namespace dc::game
