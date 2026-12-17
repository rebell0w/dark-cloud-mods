#pragma once

// Water Remaster mod: water drawn with refraction, reflections, waves and foam over a copy of the scene
// (src/cpp/gfx/water.cpp). A mesh draw asks for it with SetWater; where it cannot be had the draw stays as it was.

#include <cstdint>
#include <span>

#include "gfx/gfx.hpp"

namespace gfx {

inline constexpr uint32_t kMeshWater = 1u << 26; // MeshConstants::flags, beside the flags of gfx.hpp and render/

struct WaterLook {
    uint8_t shallow[3] = {}; // what the water scatters where it is thin
    uint8_t deep[3] = {};    // and where it is deep
    uint8_t zenith[3] = {};  // the sky it reflects where the screen does not show it
    uint8_t horizon[3] = {};
    float   clarity = 20.0f; // world units light gets through
    float   waves = 1.0f;    // height of the waves
    float   glitter = 1.0f;  // of the strongest light on them
    enum Kind : uint8_t {
        Plain,
        Sheet,  // a rippling sheet: the vertex normals (world space) are its ripples
        Edging, // painted foam laid along a sheet's shore: not drawn where there is a sheet
    } kind = Plain;
};

// Marks a draw as water. model is the object to world matrix (column vectors of four). It keeps the look in fields
// plain draws leave unused, and takes the flags that would use them.
void SetWater(MeshConstants &constants, const float model[4][4], const WaterLook &look);

namespace detail {

// Display list replay. QueueWater keeps a water draw for the next FlushWater; false when it must be drawn as it was.
// constants, state, vertices and indices must live until the flush.
bool QueueWater(MeshHandle mesh, uint32_t first_index, uint32_t index_count, std::span<const Vertex3D> vertices,
                std::span<const uint32_t> indices, const MeshConstants &constants, const DrawState &state);
void FlushWater();

} // namespace detail
} // namespace gfx
