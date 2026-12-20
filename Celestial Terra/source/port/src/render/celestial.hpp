#pragma once

// Celestial Terra mod (render/celestial.cpp): what the other mods' compatibility patches ask of the sky.

#include <string>
#include <string_view>
#include <vector>

namespace dc::game {

bool CelestialOn(int town); // its sky is drawn there, in place of the game's
void CelestialFarHaze();
void CelestialAir();        // its mist and distance, over the finished world (game/editloop.cpp)

// The sun, or by night the brighter moon, from the camera; false with neither up. moon tells which.
bool CelestialLightFrom(float dir[3], bool &moon);

// The clouds its sky shows, for their shadows: the wind's drift (world units), the cover Cover() of
// shaders/celestial.glsl takes, and how high they lie over the camera.
struct CelestialClouds {
    float drift[2] = {};
    float cover = 0.0f;
    float height = 0.0f;
};
CelestialClouds CelestialCloudsNow();
float           CelestialCover(float x, float z, float cover); // as that Cover()

// The sky's colours low down and overhead, and the light that glitters on water, on the screen's scale (0-1).
bool CelestialWater(float horizon[3], float zenith[3], float dir[3], float light[3], float &grey);

// For looking at one thing: "aurora", "lunar eclipse"... brings the sky of its next day, "auto" today's again. What is
// to be seen on which day never changes. The answer is for the console.
std::string                      CelestialShow(std::string_view what);
const std::vector<const char *> &CelestialShows();

} // namespace dc::game
