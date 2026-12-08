// Weather mod: dynamic weather and a livelier sky over the towns.
//
// Sky (WeatherSky, after the game's painted sky): two drifting cloud layers on a dome around the camera,
// lit by the time of day, thickening into a dark overcast in bad weather, lightning bolts in storms.
// Weather (WeatherDraw, after the town and its effects, before the HUD): rain as 3D streaks around the
// camera that go behind buildings, splashes at Toan's feet, a fine far layer on the screen, overcast
// darkening, lightning flashes with the game's own thunder; sandstorms as 3D gusts and dust clouds.
// Norune, Matataki and Queens get light rain or thunderstorms, Muska Lacka sandstorms, Yellow Drops
// (the moon) nothing. Interiors and dungeons don't call it. The weather comes from the save's play
// time, ten minutes a spell, so nothing is saved.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <vector>

#include "character.hpp"
#include "editground.hpp"
#include "editloop.hpp"
#include "gfx/gfx.hpp"
#include "mglib.hpp"
#include "render/draw3d.hpp"
#include "render/gs_state.hpp"
#include "savedata.hpp"
#include "snd.hpp"
#include "sound_effect.h"

namespace dc::game {

namespace {

enum Kind { kClear, kRain, kStorm, kSand };

constexpr int   kSpell = 60 * 60 * 10; // play-time frames one spell of weather lasts
constexpr int   kRamp = 60 * 45;       // it comes and goes over this many frames
constexpr float kWidth = 640.0f, kHeight = 480.0f;
constexpr float kSkyRadius = 800.0f;   // the cloud dome around the camera (world units; Toan is ~15 tall)

std::uint32_t Hash(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float Unit(std::uint32_t &s) {
    s = Hash(s + 0x9e3779b9u);
    return static_cast<float>(s >> 8) / 16777216.0f;
}

float Wrap(float a, float m) {
    return a - m * std::floor(a / m);
}

float Smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

std::uint8_t Byte(float v) {
    return static_cast<std::uint8_t>(std::clamp(v, 0.0f, 255.0f));
}

// ---- What the weather is ----------------------------------------------------------------------

struct Weather {
    Kind  kind = kClear;
    float amount = 0.0f; // 0..1, coming and going
    int   frame = 0;     // play time
    float wind[2] = {1.0f, 0.0f}; // this spell's wind, xz
};

// What a town has in a spell: 25% light rain and 10% thunderstorm in the green towns, 30% sandstorm
// in the desert, never anything on the moon.
Kind KindOf(int town, std::uint32_t spell) {
    const std::uint32_t roll = Hash(spell * 0x2545f491u + static_cast<std::uint32_t>(town) * 0x9e3779b9u + 0x5eedu) % 100;
    switch (town) {
    case TOWN_NORUNE:
    case TOWN_MATATAKI:
    case TOWN_QUEENS:
        return roll < 25 ? kRain : roll < 35 ? kStorm : kClear;
    case TOWN_MUSKA_LACKA:
        return roll < 30 ? kSand : kClear;
    default:
        return kClear;
    }
}

Weather Current(int town) {
    Weather w;
    if (SaveData == nullptr) {
        return w;
    }
    w.frame = SaveData->GetPlayTime();
    const std::uint32_t spell = static_cast<std::uint32_t>(w.frame / kSpell);
    w.kind = KindOf(town, spell);
    const int into = w.frame % kSpell;
    w.amount = std::clamp(static_cast<float>(std::min(into, kSpell - into)) / kRamp, 0.0f, 1.0f);
    std::uint32_t s = spell * 0x68e31da4u + 0x3u;
    const float   heading = Unit(s) * 6.2831853f;
    w.wind[0] = std::cos(heading);
    w.wind[1] = std::sin(heading);
    // KZ_WEATHER=clear|rain|storm|sand holds one, to look at it (the moon stays clear).
    if (const char *forced = std::getenv("KZ_WEATHER"); forced != nullptr && *forced != '\0') {
        const std::string_view f(forced);
        w.kind = f == "rain" ? kRain : f == "storm" ? kStorm : f == "sand" ? kSand : kClear;
        if ((w.kind == kSand) != (town == TOWN_MUSKA_LACKA)) {
            w.kind = kClear;
        }
        w.amount = 1.0f;
    }
    if (w.kind == kClear) {
        w.amount = 0.0f;
    }
    return w;
}

// Lightning in a storm: in about one 5-second window in three, a double flicker then a fade, with
// the game's own thunder (the rumbles its storm event plays, a clap for the close ones). `bolt` gets
// where in the sky it struck (radians around).
float Lightning(int frame, float *bolt = nullptr) {
    constexpr int kWindow = 300;
    static int    sounded = -1;
    const int     window = frame / kWindow;
    const std::uint32_t h = Hash(static_cast<std::uint32_t>(window) * 0x27d4eb2du + 0x7u);
    if (h % 3 != 0) {
        return 0.0f;
    }
    const int local = frame % kWindow - static_cast<int>((h >> 8) % 240);
    if (local < 0 || local >= 40) {
        return 0.0f;
    }
    if (bolt != nullptr) {
        *bolt = static_cast<float>(h >> 20) / 4096.0f * 6.2831853f;
    }
    if (sounded != window && local < 10) {
        sounded = window;
        SndSePlay(static_cast<int>((h >> 16) % 6) + SE_THUNDER_RUMBLE, -1, 0);
        if ((h >> 24) % 4 == 0) {
            SndSePlay(SE_THUNDER_CLAP, -1, 0);
        }
    }
    return local < 4 ? 1.0f : local < 7 ? 0.15f : local < 11 ? 0.8f : 0.6f * (1.0f - static_cast<float>(local - 11) / 29.0f);
}

// The light of the hour (EdGetClock, 0-24): white by day, warm at dawn and dusk, dim blue at night.
void SkyLight(float out[3]) {
    const float h = EdGetClock();
    const float day = Smooth(4.8f, 7.2f, h) * (1.0f - Smooth(17.2f, 19.6f, h));
    const float glow = std::max(std::exp(-(h - 6.3f) * (h - 6.3f)), std::exp(-(h - 18.4f) * (h - 18.4f)));
    const float night[3] = {0.20f, 0.23f, 0.34f}, warm[3] = {1.0f, 0.66f, 0.46f};
    for (int c = 0; c < 3; c++) {
        out[c] = night[c] + (1.0f - night[c]) * day;
        out[c] += (warm[c] - out[c]) * glow * 0.65f;
    }
}

// ---- Cloud and dust textures, made once ------------------------------------------------------

constexpr int kNoise = 256;

// Tiling fractal noise in 0..1.
std::vector<float> CloudField() {
    std::vector<float> field(kNoise * kNoise, 0.0f);
    float              amp = 1.0f;
    for (int octave = 0; octave < 6; octave++) {
        const int cells = 4 << octave;
        const int step = kNoise / cells;
        auto      lattice = [&](int x, int y) {
            return static_cast<float>(Hash(static_cast<std::uint32_t>((x % cells) * 7919 + (y % cells) * 104729 + octave * 15485863)) & 0xFFFF) / 65535.0f;
        };
        for (int y = 0; y < kNoise; y++) {
            for (int x = 0; x < kNoise; x++) {
                const int   cx = x / step, cy = y / step;
                const float fx = Smooth(0.0f, 1.0f, static_cast<float>(x % step) / step);
                const float fy = Smooth(0.0f, 1.0f, static_cast<float>(y % step) / step);
                const float a = lattice(cx, cy), b = lattice(cx + 1, cy), c = lattice(cx, cy + 1), d = lattice(cx + 1, cy + 1);
                field[y * kNoise + x] += amp * ((a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy);
            }
        }
        amp *= 0.52f;
    }
    float lo = 1e9f, hi = -1e9f;
    for (float v : field) {
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    for (float &v : field) {
        v = (v - lo) / std::max(hi - lo, 1e-6f);
    }
    return field;
}

// A texture from RGBA pixels, with its mip chain box-filtered down (no shimmer at the horizon).
gfx::TextureHandle MakeTexture(std::vector<std::uint8_t> pixels, int size) {
    int levels = 0;
    for (int s = size; s >= 4; s >>= 1) {
        levels++;
    }
    gfx::TextureDesc desc;
    desc.width = desc.height = static_cast<std::uint32_t>(size);
    desc.mip_levels = static_cast<std::uint32_t>(levels);
    desc.has_alpha = true;
    const gfx::TextureHandle texture = gfx::CreateTexture(desc);
    for (int level = 0; texture != gfx::kNullTexture && level < levels; level++) {
        const int s = size >> level;
        gfx::UpdateTextureNow(texture, static_cast<std::uint32_t>(level), 0, 0, static_cast<std::uint32_t>(s), static_cast<std::uint32_t>(s),
                              pixels.data());
        std::vector<std::uint8_t> half(static_cast<std::size_t>(s / 2) * (s / 2) * 4);
        for (int y = 0; y < s / 2; y++) {
            for (int x = 0; x < s / 2; x++) {
                for (int c = 0; c < 4; c++) {
                    const int sum = pixels[((2 * y) * s + 2 * x) * 4 + c] + pixels[((2 * y) * s + 2 * x + 1) * 4 + c] +
                                    pixels[((2 * y + 1) * s + 2 * x) * 4 + c] + pixels[((2 * y + 1) * s + 2 * x + 1) * 4 + c];
                    half[(y * (s / 2) + x) * 4 + c] = static_cast<std::uint8_t>(sum / 4);
                }
            }
        }
        pixels = std::move(half);
    }
    return texture;
}

enum CloudLook { kFair, kGrey, kStormy, kWisps, kLooks };

struct Textures {
    bool               made = false;
    gfx::TextureHandle clouds[kLooks] = {};
    gfx::TextureHandle dust = gfx::kNullTexture;
};

const Textures &Make() {
    static Textures t;
    if (t.made) {
        return t;
    }
    t.made = true;
    const std::vector<float> field = CloudField();
    // How much sky each look covers, how dark its thick parts get, how soft its edges are.
    const float cover[kLooks] = {0.58f, 0.36f, 0.16f, 0.62f};
    const float shade[kLooks] = {0.32f, 0.5f, 0.62f, 0.1f};
    const float soft[kLooks] = {0.3f, 0.35f, 0.4f, 0.5f};
    for (int look = 0; look < kLooks; look++) {
        std::vector<std::uint8_t> px(kNoise * kNoise * 4);
        for (int y = 0; y < kNoise; y++) {
            for (int x = 0; x < kNoise; x++) {
                float n = field[y * kNoise + x];
                if (look == kWisps) { // streaked along x: high cirrus
                    n = 0.5f * n + 0.5f * field[((y * 3) % kNoise) * kNoise + (x / 2 + y / 7) % kNoise];
                }
                const float d = std::clamp((n - cover[look]) / (1.0f - cover[look]), 0.0f, 1.0f);
                // Light thin edges, darker thick cores, and a darker underside where the cloud thickens
                // towards (the light comes from +y in texture space).
                const float below = field[((y + 6) % kNoise) * kNoise + x];
                const float lit = 1.0f - shade[look] * std::pow(d, 0.7f) - 0.18f * std::clamp(below - n, 0.0f, 0.3f) / 0.3f;
                const std::size_t i = (static_cast<std::size_t>(y) * kNoise + x) * 4;
                px[i] = px[i + 1] = Byte(255.0f * lit);
                px[i + 2] = Byte(255.0f * std::min(1.0f, lit * 1.04f));
                px[i + 3] = Byte(255.0f * Smooth(0.0f, soft[look], d));
            }
        }
        t.clouds[look] = MakeTexture(std::move(px), kNoise);
    }
    // A soft, lumpy puff of dust.
    constexpr int kPuff = 64;
    std::vector<std::uint8_t> px(kPuff * kPuff * 4);
    for (int y = 0; y < kPuff; y++) {
        for (int x = 0; x < kPuff; x++) {
            const float dx = (x + 0.5f) / kPuff * 2.0f - 1.0f, dy = (y + 0.5f) / kPuff * 2.0f - 1.0f;
            const float r = std::sqrt(dx * dx + dy * dy);
            const float n = field[(y * 4) * kNoise + x * 4];
            const std::size_t i = (static_cast<std::size_t>(y) * kPuff + x) * 4;
            px[i] = px[i + 1] = px[i + 2] = 255;
            px[i + 3] = Byte(255.0f * (1.0f - Smooth(0.25f, 1.0f, r)) * (0.55f + 0.45f * n));
        }
    }
    t.dust = MakeTexture(std::move(px), kPuff);
    return t;
}

// ---- Drawing in the world ---------------------------------------------------------------------

struct Mesh {
    std::vector<gfx::Vertex3D> v;
    std::vector<std::uint32_t> i;
};

void Vert(Mesh &m, const float p[3], float u, float v, const float rgb[3], float a) {
    gfx::Vertex3D x{};
    x.position[0] = p[0];
    x.position[1] = p[1];
    x.position[2] = p[2];
    x.normal[1] = 1.0f;
    x.uv[0] = u;
    x.uv[1] = v;
    x.color[0] = Byte(rgb[0]);
    x.color[1] = Byte(rgb[1]);
    x.color[2] = Byte(rgb[2]);
    x.color[3] = Byte(a);
    m.v.push_back(x);
}

void QuadIndices(Mesh &m) {
    const auto f = static_cast<std::uint32_t>(m.v.size() - 4);
    m.i.insert(m.i.end(), {f, f + 1, f + 2, f, f + 2, f + 3});
}

// A thin camera-facing ribbon from a to b; alphas at each end. Colours: 255 is full; alpha: 128 is.
void Ribbon(Mesh &m, const float a[3], const float b[3], float width, const float cam[3], const float rgb[3], float alpha_a, float alpha_b) {
    const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float e[3] = {cam[0] - a[0], cam[1] - a[1], cam[2] - a[2]};
    float       s[3] = {d[1] * e[2] - d[2] * e[1], d[2] * e[0] - d[0] * e[2], d[0] * e[1] - d[1] * e[0]};
    const float len = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    if (len < 1e-6f) {
        return;
    }
    for (float &c : s) {
        c *= 0.5f * width / len;
    }
    const float p0[3] = {a[0] - s[0], a[1] - s[1], a[2] - s[2]}, p1[3] = {a[0] + s[0], a[1] + s[1], a[2] + s[2]};
    const float p2[3] = {b[0] + s[0], b[1] + s[1], b[2] + s[2]}, p3[3] = {b[0] - s[0], b[1] - s[1], b[2] - s[2]};
    Vert(m, p0, 0, 0, rgb, alpha_a);
    Vert(m, p1, 1, 0, rgb, alpha_a);
    Vert(m, p2, 1, 1, rgb, alpha_b);
    Vert(m, p3, 0, 1, rgb, alpha_b);
    QuadIndices(m);
}

// Drawn in world space through the camera the town was drawn with: blended, never writing depth,
// tested against the town's depth when `depth` (rain behind a house is hidden).
void DrawWorld(const Mesh &m, gfx::TextureHandle texture, bool depth, bool fog) {
    if (m.i.empty()) {
        return;
    }
    const float model[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    gfx::MeshConstants  constants{};
    gfx::MeshTransform  transform{};
    render::Draw3DSceneConstants(constants, mgRenderInfo, model, &transform);
    constants.flags = gfx::kMeshVertexColor | (fog ? gfx::kMeshFog : 0u);
    for (int d = 0; d < 4; d++) {
        constants.diffuse[d] = constants.ambient_material[d] = 1.0f;
    }
    gfx::DrawState state = render::Draw3DState(mgRenderInfo, fog);
    state.blend = true;
    state.alpha.a = 0; // (Cs - Cd) * As + Cd, whatever the effects before left set
    state.alpha.b = 1;
    state.alpha.c = 0;
    state.alpha.d = 1;
    state.depth_test = depth ? gfx::DepthTest::GEqual : gfx::DepthTest::Always;
    state.depth_write = false;
    state.alpha_test = false;
    state.cull = gfx::CullMode::None;
    gfx::TextureBinding binding{};
    binding.texture = texture;
    binding.wrap_u = binding.wrap_v = gfx::Wrap::Repeat;
    gfx::DrawMeshImmediate(m.v, m.i, constants, binding, state, &transform);
}

struct View {
    float cam[3];
    float forward[3]; // flat, xz
    float right[3], up[3];
    float ground;     // Toan's feet
    float feet[2];    // and where he stands, xz
};

View ViewNow() {
    View v{};
    const RenderInfo &info = mgRenderInfo;
    for (int c = 0; c < 3; c++) {
        v.cam[c] = info.position[c];
        v.right[c] = info.view[c][0];
        v.up[c] = -info.view[c][1]; // eye y runs down the screen
        v.forward[c] = info.view[c][2];
    }
    const float r = std::sqrt(v.right[0] * v.right[0] + v.right[1] * v.right[1] + v.right[2] * v.right[2]);
    const float u = std::sqrt(v.up[0] * v.up[0] + v.up[1] * v.up[1] + v.up[2] * v.up[2]);
    for (int c = 0; c < 3; c++) {
        v.right[c] /= std::max(r, 1e-6f);
        v.up[c] /= std::max(u, 1e-6f);
    }
    v.forward[1] = 0.0f;
    const float f = std::sqrt(v.forward[0] * v.forward[0] + v.forward[2] * v.forward[2]);
    v.forward[0] /= std::max(f, 1e-6f);
    v.forward[2] /= std::max(f, 1e-6f);
    v.ground = v.cam[1] - 20.0f;
    v.feet[0] = v.cam[0] + v.forward[0] * 10.0f;
    v.feet[1] = v.cam[2] + v.forward[2] * 10.0f;
    if (Chara != nullptr) {
        float at[4] = {};
        Chara->GetPosition(at);
        v.ground = at[1];
        v.feet[0] = at[0];
        v.feet[1] = at[2];
    }
    // No Toan near the camera (a flyover, a scene elsewhere): the weather goes in front of the camera instead.
    if (std::hypot(v.feet[0] - v.cam[0], v.feet[1] - v.cam[2]) > 200.0f) {
        v.feet[0] = v.cam[0] + v.forward[0] * 60.0f;
        v.feet[1] = v.cam[2] + v.forward[2] * 60.0f;
        v.ground = v.cam[1] - 25.0f;
    }
    if (std::getenv("KZ_WEATHER_LOG") != nullptr && SaveData != nullptr && SaveData->GetPlayTime() % 120 == 0) {
        std::fprintf(stderr, "weather: cam %.1f %.1f %.1f  feet y %.1f xz %.1f %.1f  fwd %.2f %.2f  up %.2f %.2f %.2f  clock %.2f\n", v.cam[0], v.cam[1], v.cam[2], v.ground,
                     v.feet[0], v.feet[1], v.forward[0], v.forward[2], v.up[0], v.up[1], v.up[2], EdGetClock());
    }
    return v;
}

// ---- The sky ------------------------------------------------------------------------------------

constexpr int kRings = 20, kSegments = 48;

// One layer of the dome. `colour(dir, rgb, alpha)` and uv from the dome direction projected onto a cloud
// plane `scale` across, drifting by `offset`.
template <class Colour>
void Dome(Mesh &m, const float cam[3], float scale, const float offset[2], Colour colour) {
    m.v.clear();
    m.i.clear();
    for (int r = 0; r <= kRings; r++) {
        const float el = -0.06f + (1.5707963f + 0.06f) * static_cast<float>(r) / kRings;
        for (int s = 0; s <= kSegments; s++) {
            const float az = 6.2831853f * static_cast<float>(s) / kSegments;
            const float dir[3] = {std::cos(el) * std::cos(az), std::sin(el), std::cos(el) * std::sin(az)};
            const float p[3] = {cam[0] + dir[0] * kSkyRadius, cam[1] + dir[1] * kSkyRadius, cam[2] + dir[2] * kSkyRadius};
            const float lift = std::max(dir[1], 0.08f);
            float       rgb[3], a;
            colour(dir, rgb, a);
            Vert(m, p, dir[0] / lift * scale + offset[0] + cam[0] / 4000.0f, dir[2] / lift * scale + offset[1] + cam[2] / 4000.0f, rgb, a);
        }
    }
    for (int r = 0; r < kRings; r++) {
        for (int s = 0; s < kSegments; s++) {
            const auto a = static_cast<std::uint32_t>(r * (kSegments + 1) + s), b = a + kSegments + 1;
            m.i.insert(m.i.end(), {a, a + 1, b + 1, a, b + 1, b});
        }
    }
}

void DrawBolt(const float cam[3], float azimuth, float flash, int frame) {
    Mesh          glow, core;
    std::uint32_t s = static_cast<std::uint32_t>(frame / 300) * 0x9e3779b1u;
    float         prev[3] = {};
    const float   white[3] = {235.0f, 240.0f, 255.0f}, blue[3] = {170.0f, 190.0f, 255.0f};
    float         az = azimuth;
    for (int k = 0; k <= 12; k++) {
        const float el = 0.42f * (1.0f - static_cast<float>(k) / 12.0f) - 0.02f;
        az += (Unit(s) - 0.5f) * 0.05f;
        const float r = kSkyRadius * 0.96f;
        const float p[3] = {cam[0] + r * std::cos(el) * std::cos(az), cam[1] + r * std::sin(el), cam[2] + r * std::cos(el) * std::sin(az)};
        if (k > 0) {
            Ribbon(glow, prev, p, kSkyRadius * 0.03f, cam, blue, 28.0f * flash, 28.0f * flash);
            Ribbon(core, prev, p, kSkyRadius * 0.005f, cam, white, 128.0f * flash, 128.0f * flash);
        }
        std::copy(p, p + 3, prev);
    }
    DrawWorld(glow, gfx::kNullTexture, false, false);
    DrawWorld(core, gfx::kNullTexture, false, false);
}

// ---- Rain, splashes, sand -------------------------------------------------------------------------

void DrawRain(const View &view, const Weather &w, const float light[3]) {
    const bool  storm = w.kind == kStorm;
    // The camera sits 70-100 units behind Toan (~15 tall): the drops fill a box around him, not the lens.
    const int   count = static_cast<int>((storm ? 9000.0f : 5000.0f) * w.amount);
    const float half = 75.0f, span = 80.0f;
    const float centre[2] = {view.feet[0] + view.forward[0] * 25.0f, view.feet[1] + view.forward[2] * 25.0f};
    const float top = std::max(view.ground, view.cam[1]) + 45.0f;
    const float slant = storm ? 0.32f : 0.1f;
    const float t = static_cast<float>(w.frame);
    const float rgb[3] = {205.0f * light[0], 215.0f * light[1], 230.0f * light[2]};
    Mesh        m;
    m.v.reserve(static_cast<std::size_t>(count) * 4);
    m.i.reserve(static_cast<std::size_t>(count) * 6);
    for (int i = 0; i < count; i++) {
        std::uint32_t s = static_cast<std::uint32_t>(i) * 0x85ebca6bu + 0x3a11u;
        const float   x0 = Unit(s) * 2.0f * half, z0 = Unit(s) * 2.0f * half, y0 = Unit(s) * span;
        const float   speed = (storm ? 2.1f : 1.6f) * (0.85f + 0.3f * Unit(s)); // world units a frame
        const float   fall = y0 + speed * t;
        const float   drift = fall * slant;
        const float   a[3] = {centre[0] - half + Wrap(x0 + w.wind[0] * drift - (centre[0] - half), 2.0f * half), top - Wrap(fall, span),
                              centre[1] - half + Wrap(z0 + w.wind[1] * drift - (centre[1] - half), 2.0f * half)};
        const float   len = speed * (storm ? 1.7f : 1.4f);
        const float   b[3] = {a[0] + w.wind[0] * slant * len, a[1] - len, a[2] + w.wind[1] * slant * len};
        const float   dx = a[0] - view.cam[0], dy = a[1] - view.cam[1], dz = a[2] - view.cam[2];
        const float   dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float   fade = Smooth(12.0f, 30.0f, dist) * (1.0f - Smooth(140.0f, 190.0f, dist));
        if (fade <= 0.0f) {
            continue;
        }
        const float alpha = (34.0f + 40.0f * Unit(s)) * w.amount * fade;
        Ribbon(m, a, b, 0.03f + dist * 0.0011f, view.cam, rgb, alpha * 0.1f, alpha); // about a pixel wide at any distance
    }
    // Splashes: rings spreading on the ground around Toan, a crown of droplets as each lands.
    const int   splashes = static_cast<int>((storm ? 600.0f : 340.0f) * w.amount);
    const float reach = 45.0f;
    const float px = view.feet[0], pz = view.feet[1];
    const float ring_rgb[3] = {215.0f * light[0], 222.0f * light[1], 235.0f * light[2]};
    for (int i = 0; i < splashes; i++) {
        std::uint32_t s = static_cast<std::uint32_t>(i) * 0xc2b2ae35u + 0x51u;
        const float   period = 16.0f + 22.0f * Unit(s);
        const float   when = t + Unit(s) * period;
        const auto    cycle = static_cast<std::uint32_t>(when / period);
        const float   phase = Wrap(when, period) / period;
        std::uint32_t at = Hash(s ^ (cycle * 0x9e3779b9u));
        const float   cx = px + (Unit(at) * 2.0f - 1.0f) * reach, cz = pz + (Unit(at) * 2.0f - 1.0f) * reach;
        const float   y = view.ground + 0.05f;
        const float   alpha = std::pow(1.0f - phase, 1.6f) * 80.0f * w.amount;
        const float   r1 = 0.3f + 1.4f * phase, r0 = r1 * 0.75f;
        for (int k = 0; k < 10; k++) { // the ring, flat on the ground
            const float a0 = 6.2831853f * k / 10.0f, a1 = 6.2831853f * (k + 1) / 10.0f;
            const float p0[3] = {cx + r0 * std::cos(a0), y, cz + r0 * std::sin(a0)}, p1[3] = {cx + r1 * std::cos(a0), y, cz + r1 * std::sin(a0)};
            const float p2[3] = {cx + r1 * std::cos(a1), y, cz + r1 * std::sin(a1)}, p3[3] = {cx + r0 * std::cos(a1), y, cz + r0 * std::sin(a1)};
            Vert(m, p0, 0, 0, ring_rgb, alpha * 0.3f);
            Vert(m, p1, 0, 0, ring_rgb, alpha);
            Vert(m, p2, 0, 0, ring_rgb, alpha);
            Vert(m, p3, 0, 0, ring_rgb, alpha * 0.3f);
            QuadIndices(m);
        }
        if (phase < 0.3f) { // the crown
            const float up = (1.0f - phase / 0.3f);
            for (int k = 0; k < 4; k++) {
                const float ang = 6.2831853f * (k + Unit(at)) / 4.0f;
                const float base[3] = {cx + 0.2f * std::cos(ang), y, cz + 0.2f * std::sin(ang)};
                const float tip[3] = {cx + (0.3f + 0.9f * phase) * std::cos(ang), y + 1.1f * up + 0.2f, cz + (0.3f + 0.9f * phase) * std::sin(ang)};
                Ribbon(m, base, tip, 0.12f, view.cam, ring_rgb, alpha * 0.9f, alpha * 0.2f);
            }
        }
    }
    DrawWorld(m, gfx::kNullTexture, true, true);
}

void DrawSand(const View &view, const Weather &w, const float light[3], const Textures &tex) {
    const float t = static_cast<float>(w.frame);
    // Gusts: streaks of sand blown low along the ground.
    {
        const int   count = static_cast<int>(4500.0f * w.amount);
        const float half = 80.0f;
        const float centre[2] = {view.feet[0] + view.forward[0] * 25.0f, view.feet[1] + view.forward[2] * 25.0f};
        const float rgb[3] = {232.0f * light[0], 200.0f * light[1], 145.0f * light[2]};
        Mesh        m;
        for (int i = 0; i < count; i++) {
            std::uint32_t s = static_cast<std::uint32_t>(i) * 0x27d4eb2fu + 0x5a4du;
            const float   x0 = Unit(s) * 2.0f * half, z0 = Unit(s) * 2.0f * half;
            const float   speed = 3.2f * (0.6f + 0.8f * Unit(s));
            const float   run = speed * t;
            const float   y = view.ground + 0.3f + 25.0f * Unit(s) * Unit(s) + std::sin(t * 0.04f + Unit(s) * 6.28f) * 1.2f;
            const float   a[3] = {centre[0] - half + Wrap(x0 + w.wind[0] * run - (centre[0] - half), 2.0f * half), y,
                                  centre[1] - half + Wrap(z0 + w.wind[1] * run - (centre[1] - half), 2.0f * half)};
            const float   len = 3.0f + 7.0f * Unit(s);
            const float   b[3] = {a[0] - w.wind[0] * len, a[1] - 0.15f, a[2] - w.wind[1] * len};
            const float   dx = a[0] - view.cam[0], dz = a[2] - view.cam[2];
            const float   dist = std::sqrt(dx * dx + dz * dz);
            const float   fade = Smooth(12.0f, 28.0f, dist) * (1.0f - Smooth(140.0f, 190.0f, dist));
            if (fade > 0.0f) {
                Ribbon(m, a, b, 0.04f + dist * 0.0014f, view.cam, rgb, (30.0f + 40.0f * Unit(s)) * w.amount * fade, 0.0f);
            }
        }
        DrawWorld(m, gfx::kNullTexture, true, true);
    }
    // Dust clouds rolling through: big soft puffs facing the camera.
    {
        const int   count = static_cast<int>(110.0f * w.amount);
        const float half = 140.0f;
        const float centre[2] = {view.feet[0] + view.forward[0] * 60.0f, view.feet[1] + view.forward[2] * 60.0f};
        Mesh        m;
        for (int i = 0; i < count; i++) {
            std::uint32_t s = static_cast<std::uint32_t>(i) * 0x165667b1u + 0x77u;
            const float   x0 = Unit(s) * 2.0f * half, z0 = Unit(s) * 2.0f * half;
            const float   run = 1.4f * (0.7f + 0.6f * Unit(s)) * t;
            const float   p[3] = {centre[0] - half + Wrap(x0 + w.wind[0] * run - (centre[0] - half), 2.0f * half), view.ground + 6.0f + 22.0f * Unit(s),
                                  centre[1] - half + Wrap(z0 + w.wind[1] * run - (centre[1] - half), 2.0f * half)};
            const float   size = 22.0f + 30.0f * Unit(s);
            const float   dx = p[0] - view.cam[0], dz = p[2] - view.cam[2];
            const float   dist = std::sqrt(dx * dx + dz * dz);
            const float   fade = Smooth(30.0f, 60.0f, dist) * (1.0f - Smooth(200.0f, 260.0f, dist));
            if (fade <= 0.0f) {
                continue;
            }
            const float spin = t * 0.004f * (Unit(s) - 0.5f) + Unit(s) * 6.28f;
            const float cs = std::cos(spin) * size, sn = std::sin(spin) * size;
            float       corner[4][3];
            const float ox[4] = {-1, 1, 1, -1}, oy[4] = {-1, -1, 1, 1};
            for (int k = 0; k < 4; k++) {
                const float rx = ox[k] * cs - oy[k] * sn, ry = ox[k] * sn + oy[k] * cs;
                for (int c = 0; c < 3; c++) {
                    corner[k][c] = p[c] + view.right[c] * rx + view.up[c] * ry * 0.6f;
                }
            }
            const float rgb[3] = {205.0f * light[0] * 128.0f / 255.0f, 165.0f * light[1] * 128.0f / 255.0f, 112.0f * light[2] * 128.0f / 255.0f};
            const float alpha = (24.0f + 20.0f * Unit(s)) * w.amount * fade;
            const float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
            for (int k = 0; k < 4; k++) {
                Vert(m, corner[k], uv[k][0], uv[k][1], rgb, alpha);
            }
            QuadIndices(m);
        }
        DrawWorld(m, tex.dust, true, true);
    }
}

// ---- On the screen: the far rain, the haze, the flash ------------------------------------------

void Quad2D(std::vector<gfx::Vertex2D> &out, const float x[4], const float y[4], const std::uint8_t rgb[3], const std::uint8_t a[4]) {
    for (int i = 0; i < 4; i++) {
        gfx::Vertex2D v{};
        v.x = x[i];
        v.y = y[i];
        v.color[0] = rgb[0];
        v.color[1] = rgb[1];
        v.color[2] = rgb[2];
        v.color[3] = a[i];
        v.fog = 0xFF;
        out.push_back(v);
    }
}

// A haze over the whole screen, thicker at the top (the sky and far away) than at the bottom.
void Fill(std::vector<gfx::Vertex2D> &out, const float rgb_in[3], float top, float bottom) {
    const float        x[4] = {-200.0f, kWidth + 200.0f, kWidth + 200.0f, -200.0f}; // past the letterbox
    const float        y[4] = {0.0f, 0.0f, kHeight, kHeight};
    const std::uint8_t rgb[3] = {Byte(rgb_in[0]), Byte(rgb_in[1]), Byte(rgb_in[2])};
    const std::uint8_t at = Byte(std::clamp(top, 0.0f, 1.0f) * 128.0f); // GS alpha: 0x80 is full
    const std::uint8_t ab = Byte(std::clamp(bottom, 0.0f, 1.0f) * 128.0f);
    const std::uint8_t as[4] = {at, at, ab, ab};
    Quad2D(out, x, y, rgb, as);
}

// The far rain: fine streaks on the screen, under the 3D drops.
void AddFarRain(std::vector<gfx::Vertex2D> &out, bool storm, float amount, float t, const float light[3]) {
    const int          count = static_cast<int>((storm ? 220.0f : 120.0f) * amount);
    const float        slant = storm ? 0.3f : 0.1f;
    const std::uint8_t rgb[3] = {Byte(200 * light[0]), Byte(210 * light[1]), Byte(228 * light[2])};
    for (int i = 0; i < count; i++) {
        std::uint32_t s = static_cast<std::uint32_t>(i) * 0x85ebca6bu + 0xa11u;
        const float   x0 = Unit(s) * (kWidth + 200.0f), y0 = Unit(s) * kHeight;
        const float   speed = (storm ? 13.0f : 10.0f) + Unit(s) * 5.0f;
        const float   len = (storm ? 16.0f : 11.0f) + Unit(s) * 10.0f;
        const float   fall = y0 + speed * t;
        const float   y = Wrap(fall, kHeight + len) - len;
        const float   x = Wrap(x0 + slant * fall, kWidth + 200.0f) - 100.0f;
        const float   xs[4] = {x, x + 0.8f, x + 0.8f + slant * len, x + slant * len};
        const float   ys[4] = {y, y, y + len, y + len};
        const std::uint8_t a = Byte((14.0f + Unit(s) * 18.0f) * amount);
        const std::uint8_t as[4] = {static_cast<std::uint8_t>(a / 5), static_cast<std::uint8_t>(a / 5), a, a};
        Quad2D(out, xs, ys, rgb, as);
    }
}

void DrawScreen(const std::vector<gfx::Vertex2D> &quads) {
    if (quads.empty()) {
        return;
    }
    sceGsTest test = mgPixelTest;
    test.bits.ate = 1;
    test.bits.aref = 0;
    test.bits.atst = 1;
    test.bits.zte = 1;
    test.bits.ztst = 1;
    sceGsZbuf zbuf = mgZBuffer;
    zbuf.bits.zmsk = 1;
    render::MGPortRegisters &current = render::MGPortCurrent();
    current.test = test;
    current.zbuf = zbuf;
    gfx::DrawState state = render::MGPortDrawState();
    state.blend = true;
    state.alpha.a = 0; // (Cs - Cd) * As + Cd: plain blending, whatever mode the town's effects left set (Queens: additive)
    state.alpha.b = 1;
    state.alpha.c = 0;
    state.alpha.d = 1;
    state.fog = false;
    gfx::Draw2D(gfx::Primitive::Quads, quads, {}, state);
    current.test = mgPixelTest;
    current.zbuf = mgZBuffer;
}

bool InTown(int town) {
    return SaveData != nullptr && town >= TOWN_NORUNE && town <= TOWN_MUSKA_LACKA;
}

} // namespace

// The sky over the game's painted one: drifting clouds lit by the hour, an overcast in bad weather,
// lightning bolts in storms.
void WeatherSky(int town) {
    if (!InTown(town)) {
        return;
    }
    const Weather   w = Current(town);
    const Textures &tex = Make();
    const View      view = ViewNow();
    float           light[3];
    SkyLight(light);
    const float t = static_cast<float>(w.frame);
    const bool  wet = w.kind == kRain || w.kind == kStorm;
    // How much the weather darkens and covers the sky.
    const float overcast = (w.kind == kStorm ? 1.0f : w.kind == kRain ? 0.85f : w.kind == kSand ? 0.75f : 0.0f) * w.amount;
    const float dim = 1.0f - (w.kind == kStorm ? 0.55f : w.kind == kRain ? 0.32f : 0.0f) * w.amount;
    float       tint[3] = {1.0f, 1.0f, 1.0f};
    if (w.kind == kSand) {
        tint[0] = 1.0f - 0.08f * w.amount;
        tint[1] = 1.0f - 0.22f * w.amount;
        tint[2] = 1.0f - 0.45f * w.amount;
    }
    Mesh m;
    // The overcast: the painted sky goes under a grey (or a sandy haze), lighter at the horizon.
    if (overcast > 0.0f) {
        const float zero[2] = {0.0f, 0.0f};
        Dome(m, view.cam, 1.0f, zero, [&](const float *dir, float *rgb, float &a) {
            const float horizon = 1.0f - Smooth(0.0f, 0.5f, dir[1]);
            for (int c = 0; c < 3; c++) {
                const float grey = w.kind == kSand ? (c == 0 ? 205.0f : c == 1 ? 168.0f : 118.0f) : 118.0f + 40.0f * horizon + (c == 2 ? 8.0f : 0.0f);
                rgb[c] = grey * light[c] * dim;
            }
            a = 128.0f * overcast * (w.kind == kSand ? 0.75f + 0.25f * horizon : 0.92f);
        });
        DrawWorld(m, gfx::kNullTexture, false, false);
    }
    // Two layers of cloud on the wind: high wisps, slow; the main clouds below, faster, thickening
    // from fair-weather puffs to grey rain cloud or a dark storm deck.
    auto layer = [&](int look, float scale, float speed, float alpha, float brightness) {
        if (alpha <= 0.01f) {
            return;
        }
        const float offset[2] = {w.wind[0] * speed * t, w.wind[1] * speed * t};
        Dome(m, view.cam, scale, offset, [&](const float *dir, float *rgb, float &a) {
            for (int c = 0; c < 3; c++) {
                rgb[c] = 128.0f * light[c] * tint[c] * brightness * dim;
            }
            a = 128.0f * alpha * Smooth(0.0f, 0.2f, dir[1]);
        });
        DrawWorld(m, tex.clouds[look], false, false);
    };
    const float heavy = wet ? w.amount : 0.0f;
    layer(kWisps, 0.22f, 0.00004f, 0.55f * (1.0f - overcast), 1.1f);
    layer(kFair, 0.5f, 0.00012f, 0.9f * (1.0f - heavy), 1.0f);
    layer(w.kind == kStorm ? kStormy : kGrey, 0.42f, 0.00022f, heavy, 0.95f);
    // Lightning: the clouds light up and a bolt forks down to the horizon.
    if (w.kind == kStorm) {
        float azimuth = 0.0f;
        if (const float flash = Lightning(w.frame, &azimuth) * w.amount; flash > 0.0f) {
            const float zero[2] = {0.0f, 0.0f};
            Dome(m, view.cam, 1.0f, zero, [&](const float *dir, float *rgb, float &a) {
                rgb[0] = 210.0f;
                rgb[1] = 220.0f;
                rgb[2] = 255.0f;
                a = 128.0f * 0.5f * flash * (0.4f + 0.6f * Smooth(0.0f, 0.4f, dir[1]));
            });
            DrawWorld(m, gfx::kNullTexture, false, false);
            DrawBolt(view.cam, azimuth, flash, w.frame);
        }
    }
}

// The weather in the town, drawn after it and its effects, before the HUD; false while it hides the
// sun (no lens flare then).
bool WeatherDraw(int town) {
    if (!InTown(town)) {
        return true;
    }
    const Weather w = Current(town);
    if (w.kind == kClear || w.amount <= 0.0f) {
        return true;
    }
    const Textures &tex = Make();
    const View      view = ViewNow();
    float           light[3];
    SkyLight(light);
    const float t = static_cast<float>(w.frame);
    std::vector<gfx::Vertex2D> quads;
    if (w.kind == kSand) {
        DrawSand(view, w, light, tex);
        const float haze[3] = {196.0f * light[0], 152.0f * light[1], 92.0f * light[2]};
        Fill(quads, haze, 0.62f * w.amount, 0.3f * w.amount); // the air thick with sand
    } else {
        const bool  storm = w.kind == kStorm;
        const float grey[3] = {28.0f, 34.0f, 46.0f};
        Fill(quads, grey, (storm ? 0.5f : 0.3f) * w.amount, (storm ? 0.38f : 0.2f) * w.amount); // overcast
        DrawScreen(quads);
        quads.clear();
        DrawRain(view, w, light);
        AddFarRain(quads, storm, w.amount, t, light);
        if (storm) {
            if (const float flash = Lightning(w.frame) * w.amount; flash > 0.0f) {
                const float white[3] = {225.0f, 232.0f, 255.0f};
                Fill(quads, white, 0.45f * flash, 0.35f * flash);
            }
        }
    }
    DrawScreen(quads);
    return w.amount < 0.3f;
}

} // namespace dc::game
