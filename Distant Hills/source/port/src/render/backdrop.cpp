// Distant Hills mod: far-off hills and mountains beyond a town's own ring of hills.
//
// A ring of noise terrain, rolling foothills rising to ridged mountains, built once per town around the camera. It
// is drawn right after the game's painted sky (the end of EdDrawSky, editloop3.cpp) and before the town, with no
// depth test, so the town always covers it: it is scenery only, never walked on and never in the way. Its vertices
// sit kVirtual* world units away, but each is drawn on a small sphere around the camera along its own direction, so
// it looks that far off yet never reaches the far plane. It follows the camera across the ground (the way the sky
// does), so it never comes nearer; height stays in the world, so a camera flown high looks down on it.
// Its colour comes from the town's own fog colour (which follows the time of day) and the hour: nearer slopes show
// their grass and rock, the far ranges fade into the haze. The Weather mod draws its overcast after it, so rain and
// snow grey it out with the sky. With the Seasons mod on (patches/with/Seasons) it turns with the season: snow down
// to the foothills in winter, browner grass in autumn. KZ_BACKDROP=0 turns it off.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "editground.hpp"
#include "editloop.hpp"
#include "gfx/gfx.hpp"
#include "mglib.hpp"
#include "render/draw3d.hpp"

namespace dc::render {
int SeasonNow(); // Seasons mod, render/seasons.cpp: called only with that mod on (see SeasonShown)
}

namespace dc::game {

namespace {

// The season (0 spring, 1 summer, 2 autumn, 3 winter); -1 without the Seasons mod. patches/with/Seasons, applied
// while that mod is on, makes this return its SeasonNow().
int SeasonShown() {
    return -1;
}

constexpr int   kRows = 110, kSegments = 1440; // rings outward, steps around
constexpr float kNear = 1500.0f, kFar = 30000.0f; // the nearest row hides behind the town's rim, under the far ones
constexpr float kDrawn = 600.0f; // the sphere around the camera it is drawn on (inside the sky dome)
constexpr float kPi = 3.14159265f;

// How a town's far country looks. Colours are 0-1, lit by day; heights are virtual world units.
struct Style {
    float base;      // world y of the land at its foot (below the town's rim)
    float hills;     // foothill height
    float mountains; // mountain height
    float snow;      // snowline (above it, the peaks are white); 0 none
    float grass[3], rock[3];
    float forest[3]; // woods on the lower slopes; all 0: none
};

const Style *StyleOf(int town) {
    static const Style kNorune{-150.0f, 420.0f, 3000.0f, 2900.0f, {0.36f, 0.50f, 0.30f}, {0.40f, 0.41f, 0.45f}, {0.17f, 0.28f, 0.16f}};
    static const Style kMatataki{-150.0f, 520.0f, 3600.0f, 3400.0f, {0.22f, 0.38f, 0.22f}, {0.36f, 0.38f, 0.40f}, {0.10f, 0.20f, 0.11f}};
    static const Style kMuska{-150.0f, 260.0f, 1700.0f, 0.0f, {0.72f, 0.58f, 0.40f}, {0.66f, 0.46f, 0.32f}, {0.0f, 0.0f, 0.0f}};
    switch (town) {
        case TOWN_NORUNE: return &kNorune;
        case TOWN_MATATAKI: return &kMatataki;
        case TOWN_MUSKA_LACKA: return &kMuska;
        default: return nullptr; // Queens looks out to sea, Yellow Drops is on the moon
    }
}

std::uint32_t Hash(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float Smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Smooth value noise in 0..1.
float Noise(float x, float y, std::uint32_t seed) {
    const float fx = std::floor(x), fy = std::floor(y);
    const float tx = Smooth(0.0f, 1.0f, x - fx), ty = Smooth(0.0f, 1.0f, y - fy);
    const auto  ix = static_cast<std::int32_t>(fx), iy = static_cast<std::int32_t>(fy);
    auto        at = [&](std::int32_t i, std::int32_t j) {
        return static_cast<float>(Hash(static_cast<std::uint32_t>(i) * 73856093u ^ static_cast<std::uint32_t>(j) * 19349663u ^ seed) & 0xFFFF) / 65535.0f;
    };
    const float a = at(ix, iy), b = at(ix + 1, iy), c = at(ix, iy + 1), d = at(ix + 1, iy + 1);
    return a + (b - a) * tx + (c - a) * ty + (a - b - c + d) * tx * ty;
}

// Rolling (ridged = false) or sharp-crested (ridged = true) fractal noise in about 0..1.
float Fractal(float x, float y, std::uint32_t seed, bool ridged) {
    float sum = 0.0f, amp = 0.5f, total = 0.0f;
    for (int octave = 0; octave < 5; octave++) {
        float n = Noise(x, y, seed + static_cast<std::uint32_t>(octave) * 1013u);
        if (ridged) {
            n = 1.0f - std::abs(2.0f * n - 1.0f);
            n *= n;
        }
        sum += amp * n;
        total += amp;
        amp *= 0.5f;
        x *= 2.03f;
        y *= 2.03f;
    }
    return sum / total;
}

// Mountain crests: ridged noise where each finer octave is strongest along the coarser ridges, so spurs and
// gullies branch off the main crests the way eroded ranges do (plain ridged noise looks like smooth blobs).
float Ridges(float x, float y, std::uint32_t seed) {
    float sum = 0.0f, amp = 0.5f, total = 0.0f, weight = 1.0f;
    for (int octave = 0; octave < 8; octave++) {
        float n = 1.0f - std::abs(2.0f * Noise(x, y, seed + static_cast<std::uint32_t>(octave) * 1013u) - 1.0f);
        n *= n * weight;
        weight = std::clamp(n * 1.8f, 0.0f, 1.0f);
        sum += amp * n;
        total += amp;
        amp *= 0.5f;
        x *= 2.07f;
        y *= 2.07f;
    }
    return sum / total;
}

// Height above the foot at a point of the ring (centre 0).
float Height(const Style &s, float x, float z, std::uint32_t seed) {
    const float r = std::hypot(x, z);
    // Warp the ground a little so ranges bend and fork instead of following the noise's grid.
    const float wx = x + 1800.0f * (Noise(x / 7000.0f, z / 7000.0f, seed + 21u) - 0.5f);
    const float wz = z + 1800.0f * (Noise(x / 7000.0f, z / 7000.0f, seed + 37u) - 0.5f);
    const float hills = s.hills * Fractal(wx / 2600.0f, wz / 2600.0f, seed, false) * Smooth(2500.0f, 5000.0f, r);
    // Ranges with gaps between them (a slow noise sets how high each stretch of mountains gets), sharp crests.
    const float mass = Fractal(x / 15000.0f, z / 15000.0f, seed ^ 0x51ed27u, false);
    const float m = Ridges(wx / 8000.0f, wz / 8000.0f, seed ^ 0x9e3779b9u);
    const float mountains = s.mountains * std::pow(m, 1.25f) * 1.7f * Smooth(0.25f, 0.65f, mass) * Smooth(6000.0f, 14000.0f, r);
    // Small knolls and dips everywhere, so no slope is a smooth sheet.
    const float bumps = 60.0f * (Fractal(x / 500.0f, z / 500.0f, seed + 77u, false) - 0.5f) * Smooth(2000.0f, 4000.0f, r);
    return hills + mountains + bumps;
}

// The light of the hour (EdGetClock, 0-24), as the Weather mod lights its clouds: white by day, warm at dawn and
// dusk, dim blue at night.
void HourLight(float out[3]) {
    const float h = EdGetClock();
    const float day = Smooth(4.8f, 7.2f, h) * (1.0f - Smooth(17.2f, 19.6f, h));
    const float glow = std::max(std::exp(-(h - 6.3f) * (h - 6.3f)), std::exp(-(h - 18.4f) * (h - 18.4f)));
    const float night[3] = {0.16f, 0.19f, 0.30f}, warm[3] = {1.0f, 0.70f, 0.50f};
    for (int c = 0; c < 3; c++) {
        out[c] = night[c] + (1.0f - night[c]) * day;
        out[c] += (warm[c] - out[c]) * glow * 0.6f;
    }
}

// One town's ring: where each point is, its own colour by day (before haze) and how hazy it is.
struct Ring {
    int                        town = -1, season = -1;
    std::vector<float>         at;    // x y z per vertex, y in the world
    std::vector<float>         own;   // r g b per vertex, 0-1
    std::vector<float>         haze;  // 0 clear .. 1 all fog colour
    std::vector<std::uint32_t> index; // far rows first: drawn back to front with no depth test
};

void Build(Ring &ring, int town, int season, const Style &s) {
    ring = Ring{};
    ring.town = town;
    ring.season = season;
    const bool winter = season == 3 && s.snow > 0.0f; // the desert keeps its sand
    const auto seed = static_cast<std::uint32_t>(0x5eed + town * 7717);
    auto       radius = [](int row) { // rows closer together near the foot, where the shapes are biggest on screen
        const float t = static_cast<float>(row) / kRows;
        return kNear + (kFar - kNear) * t * t;
    };
    const float light_dir[3] = {-0.45f, 0.75f, 0.48f}; // fixed, from above and to one side: slopes read as shapes
    for (int row = 0; row <= kRows; row++) {
        const float r = radius(row);
        for (int seg = 0; seg <= kSegments; seg++) {
            const float a = 2.0f * kPi * static_cast<float>(seg) / kSegments;
            const float x = r * std::cos(a), z = r * std::sin(a);
            const float h = Height(s, x, z, seed);
            const float e = std::max(20.0f, r * kPi / kSegments); // about the mesh's own step: no detail it can't show
            const float hxm = Height(s, x - e, z, seed), hxp = Height(s, x + e, z, seed);
            const float hzm = Height(s, x, z - e, seed), hzp = Height(s, x, z + e, seed);
            const float nx = hxm - hxp, nz = hzm - hzp;
            const float ny = 2.0f * e;
            const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
            const float lit = std::max((nx * light_dir[0] + ny * light_dir[1] + nz * light_dir[2]) / nl, 0.0f);
            const float slope = 1.0f - ny / nl;
            // Crests catch light, gullies sit in shade (height against the ground about it).
            const float around = 0.25f * (hxm + hxp + hzm + hzp);
            const float crease = std::clamp((h - around) / (15.0f + 0.015f * h), -1.0f, 1.0f);
            const float shade = (0.45f + 0.65f * lit) * (0.88f + 0.22f * crease);
            const float rocky = std::clamp(Smooth(0.25f, 0.6f, slope) + Smooth(900.0f, 2200.0f, h) * 0.6f - 0.25f * (crease < 0.0f ? -crease : 0.0f), 0.0f, 1.0f);
            // Woods in patches on the gentler lower slopes, thinning out up to a tree line.
            const bool  wooded = s.forest[0] + s.forest[1] + s.forest[2] > 0.0f && season != 3;
            const float trees = wooded ? Smooth(0.45f, 0.6f, Noise(x / 1400.0f, z / 1400.0f, seed + 13u)) * (1.0f - Smooth(700.0f, 1300.0f, h))
                                             * (1.0f - Smooth(0.35f, 0.55f, slope))
                                       : 0.0f;
            // Light and dark bands in the rock (strata), and a fine mottle over everything.
            const float strata = 0.9f + 0.2f * Noise(h / 70.0f, (x + z) / 3000.0f, seed + 29u);
            const float mottle = 0.9f + 0.2f * Noise(x / 220.0f, z / 220.0f, seed + 31u);
            float       snow = 0.0f;
            if (s.snow > 0.0f) {
                snow = Smooth(s.snow, s.snow + 350.0f, h + 400.0f * Noise(x / 900.0f, z / 900.0f, seed + 5u)) * (1.0f - Smooth(0.5f, 0.8f, slope));
            }
            if (winter) { // down to the valleys, thinning on steep rock
                snow = std::max(snow, (0.75f + 0.25f * Noise(x / 700.0f, z / 700.0f, seed + 9u)) * (1.0f - Smooth(0.35f, 0.7f, slope)));
            }
            snow *= 1.0f - 0.5f * std::max(crease, 0.0f) * Smooth(0.3f, 0.6f, slope); // wind-blown bare crests, snow lies in the gullies
            for (int c = 0; c < 3; c++) {
                static constexpr float kAutumn[3] = {0.52f, 0.42f, 0.24f};
                const float grass = season == 2 && s.snow > 0.0f ? (s.grass[c] + kAutumn[c]) * 0.5f : s.grass[c];
                const float field = grass + (s.forest[c] - grass) * trees;
                const float ground = (field + (s.rock[c] * strata - field) * rocky) * mottle;
                const float white = 0.95f + (c == 2 ? 0.04f : 0.0f);
                ring.own.push_back((ground + (white - ground) * snow) * shade);
            }
            ring.at.insert(ring.at.end(), {x, s.base + h, z});
            // Aerial haze: more with distance, and a little more low down, where the air is thicker.
            const float far = 1.0f - std::exp(-std::max(r - 3000.0f, 0.0f) / 20000.0f);
            ring.haze.push_back(std::clamp(far + (1.0f - far) * 0.45f * (1.0f - Smooth(0.0f, 500.0f, h)), 0.0f, 0.92f));
        }
    }
    for (int row = kRows - 1; row >= 0; row--) {
        for (int seg = 0; seg < kSegments; seg++) {
            const auto in0 = static_cast<std::uint32_t>(row * (kSegments + 1) + seg), in1 = in0 + 1;
            const auto out0 = in0 + kSegments + 1, out1 = out0 + 1;
            ring.index.insert(ring.index.end(), {out0, out1, in1, out0, in1, in0});
        }
    }
    // Flat land under the camera out to the first row: a Georama camera high above the town otherwise looks past
    // the town's square edges into empty sky.
    const auto centre = static_cast<std::uint32_t>(ring.haze.size());
    ring.at.insert(ring.at.end(), {0.0f, s.base, 0.0f});
    ring.own.insert(ring.own.end(), {s.grass[0], s.grass[1], s.grass[2]});
    ring.haze.push_back(0.45f);
    for (int seg = 0; seg < kSegments; seg++) {
        const auto e0 = static_cast<std::uint32_t>(seg);
        ring.index.insert(ring.index.end(), {centre, e0, e0 + 1});
    }
}

std::uint8_t Byte(float v) {
    return static_cast<std::uint8_t>(std::clamp(v, 0.0f, 255.0f));
}

} // namespace

void BackdropDraw(int town) {
    static const bool off = [] {
        const char *v = std::getenv("KZ_BACKDROP");
        return v != nullptr && v[0] == '0';
    }();
    const Style *style = StyleOf(town);
    if (off || style == nullptr) {
        return;
    }
    static Ring ring;
    if (const int season = SeasonShown(); ring.town != town || ring.season != season) {
        Build(ring, town, season, *style);
    }
    const RenderInfo &info = mgRenderInfo;
    const float       cam[3] = {info.position[0], info.position[1], info.position[2]};
    const float       fog[3] = {static_cast<float>(info.fog_red), static_cast<float>(info.fog_green), static_cast<float>(info.fog_blue)};
    float             light[3];
    HourLight(light);

    static std::vector<gfx::Vertex3D> v;
    const size_t                      count = ring.haze.size();
    v.resize(count);
    for (size_t k = 0; k < count; k++) {
        // The point's direction from the camera, ground-following (x, z relative to the camera already).
        const float d[3] = {ring.at[k * 3], ring.at[k * 3 + 1] - cam[1], ring.at[k * 3 + 2]};
        const float scale = kDrawn / std::max(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), 1.0f);
        gfx::Vertex3D &x = v[k];
        for (int c = 0; c < 3; c++) {
            x.position[c] = cam[c] + d[c] * scale;
            x.normal[c] = c == 1 ? 1.0f : 0.0f;
            const float h = ring.haze[k];
            x.color[c] = Byte(255.0f * ring.own[k * 3 + c] * light[c] * (1.0f - h) + fog[c] * h);
        }
        x.uv[0] = x.uv[1] = 0.0f;
        x.color[3] = 128;
    }

    const float        model[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    gfx::MeshConstants constants{};
    gfx::MeshTransform transform{};
    render::Draw3DSceneConstants(constants, info, model, &transform);
    constants.flags = gfx::kMeshVertexColor;
    for (int d = 0; d < 4; d++) {
        constants.diffuse[d] = constants.ambient_material[d] = 1.0f;
    }
    gfx::DrawState state = render::Draw3DState(info, false);
    state.blend = true;
    state.alpha.a = 0; // (Cs - Cd) * As + Cd with As 1: opaque, whatever the sky left set
    state.alpha.b = 1;
    state.alpha.c = 0;
    state.alpha.d = 1;
    state.depth_test = gfx::DepthTest::Always;
    state.depth_write = false;
    state.alpha_test = false;
    state.cull = gfx::CullMode::None;
    gfx::TextureBinding binding{};
    binding.texture = gfx::kNullTexture;
    gfx::DrawMeshImmediate(v, ring.index, constants, binding, state, &transform);
}

} // namespace dc::game
