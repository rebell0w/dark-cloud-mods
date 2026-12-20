#pragma once

// Celestial Terra mod: the sky drawn by one GPU pass (src/cpp/gfx/celestial.cpp, shaders/celestial_*). The game side
// (port/src/render/celestial.cpp) works out everything that is to be seen and sends it as a SkyLook, packed into the
// vertices of a mesh draw flagged kMeshSky: it then travels through the display lists with the scene's own camera.

#include <cstdint>
#include <span>

#include "gfx/gfx.hpp"

namespace gfx {

inline constexpr uint32_t kMeshSky = 1u << 27; // MeshConstants::flags, beside the flags of gfx.hpp and render/

inline constexpr int kSkyAcross = 17; // the colours of the sky: round from the sun (0) to opposite it,
inline constexpr int kSkyUp = 24;     // and from the horizon to the top

// shaders/celestial.glsl has the same fields in the same order. Directions point from the camera; colours are linear.
struct SkyLook {
    float clip_to_world[16];   // filled in by the renderer
    float world_to_clip[16];   // filled in by the renderer
    float eye[4];              // filled in by the renderer; w: how far from the last cloud map to the next, 0..1
    float sun[4];              // w: radius of its disc (radians), 0 for none
    float sun_color[4];        // w: daylight, 0..1
    float light[4];            // what lights the clouds (the sun, at night the brighter moon); w: top of the clouds
    float light_color[4];      // w: how far a solar eclipse has got, 0..1
    float ambient_top[4];      // w: storm
    float ambient_low[4];      // w: rain
    float cloud[4];            // cover of the low clouds, cirrus, ripples, sand
    float drift[4];            // xy: the low clouds' place (world units), zw the high ones'
    float high_light[4];       // light on the high clouds; w: how far off clouds fade into the haze
    float moon[2][4];          // w: radius (radians)
    float moon_light[2][4];    // where each moon is lit from; w: brightness
    float stars[4];            // brightness, galaxy, twinkle, density
    float star_turn[3][4];     // rows: world to star space; w: bloom, constellations, seconds
    float aurora[4];           // brightness, share of the violet veil, azimuth (radians), seconds
    float halo[4];             // round the moon, rainbow, second rainbow, shafts of sun
    float flash[4];            // xz: where lightning lights the clouds; y: how much; w: seed
    float comet[4];            // w: brightness
    float comet_tail[4];       // where its tail ends; w: gold (the Wandering Star)
    float meteor[8][4];        // w: brightness
    float meteor_tail[8][4];
    float lights[4];           // Atla Rain, Fairy Lights, seconds, seed
    float mist[4];             // ground height, thickness, depth (world units), seconds
    float haze[4];             // a tint of its own; w: thickness per world unit
    float air[4];              // shafts of sun through the trees, heat, 1 for the air pass, cloud steps
    float terra[4];            // Yellow Drops: where Terra hangs; w: radius, 0 for none. Queens, air pass: height of the open sea, light on it; the towns: z turns the high clouds (radians)
    float kind[4];             // 0 Terra's sky, 1 the moon's, 2 the Dark Heaven, 3 Brownboo's cave (both air pass only); map size (0 low..3); cut; aurora steps
    float colors[kSkyUp][kSkyAcross][4];
};

namespace detail {

// Display list replay: draws the look packed into a kMeshSky draw's vertices.
void DrawCelestial(std::span<const Vertex3D> packed, const MeshConstants &constants);

} // namespace detail
} // namespace gfx
