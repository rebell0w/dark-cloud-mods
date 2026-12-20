// OptiFine/Iris-style shader packs, as post passes over the presented frame.
//
// ModManager/dcshaders.py translates a pack's deferred/composite/final programs to Vulkan GLSL and
// compiles them; this file runs them. The pack is the folder KZ_SHADERPACK names, else
// <exe dir>/shaderpack, described by its pack.txt:
//   buffers 0 1 3          colortex buffers the pack uses (0 is always there)
//   clear 1 1 1 1 1        colortexN is cleared to r g b a every frame (default 0 0 0 0)
//   keep 5 6               these buffers are not cleared: they carry over to the next frame
//   pass NAME VERT FRAG T..  a pass writing colortex T.. (gl_FragData[i] -> the i-th listed)
//   final VERT FRAG        the last pass, writing the window's image
//   sunpath DEG            the pack's sunPathRotation
//   shadow SIZE DISTANCE   the pack reads shadowtex: draw the scene's meshes from the sun into a SIZE map
//                          covering DISTANCE blocks (shadowMapResolution, shadowDistance)
//   gbuffers NAME VERT FRAG T..  the pack's lighting, one point per pixel over the frame's surfaces
//   texture BINDING FILE   the pack's own PNG at BINDING: 24 its texture.noise (else noise is random),
//                          31-34 its customTexture samplers (else they read the dummy)
//   raytrace NAME FRAG     with ray tracing on (g.ray_query), pass NAME runs FRAG instead: it reads the scene's
//                          acceleration structure (raytrace.cpp) at binding 35
//   water NAME VERT FRAG T..     its gbuffers_water, one point per water pixel, blended as Iris blends
//                          translucents; from here on depthtex0 includes the water (depthtex1 never does)
//   sunpath game           the sun and moon stand where the game's sky has them (SunFrame's arc)
//   scale INDEX DIV        colortexINDEX is 1/DIV the frame's size (at least one pixel)
//   param NAME V [V V V]   a number the shaders read from dc_p, in the order given; looks set it (below) and it
//                          eases to what the next place asks. "option": the same, but it jumps (sample counts)
//   when PASS NAME         PASS is left out while param NAME is 0 (its targets hold their clear colour)
//   worldonly              leave frames without a ShaderPackPoint (menus, title, films) alone
// Looks: styles/*.txt, regions.txt and quality.txt beside pack.txt hold "NAME V.." lines under [section] headings;
// "NAME *V" scales what stands so far. In order: pack.txt's values, quality.txt's chosen section, regions.txt and the
// chosen style (lines above any heading, then the sections naming this place, as "town" or "norune"), and what the
// console set. All of them are read again when they change; nothing is compiled for it.
// Editing pack.txt reloads the pack within a second, so the tool can rebuild it while the game runs.
//
// Bindings (set 0; dcshaders.py uses the same table): 0 the uniform block (struct Uniforms),
// 1-16 colortex0-15, 17-19 depthtex0-2, 20-23 shadowtex0/1 and shadowcolor0/1, 24 noisetex,
// 25 anything else, 26 the raw depth (the depth pass only), 27 the surfaces' colour without the game's lighting,
// 28 their world normals (w 1 where known; the water's from the water pass on), 29 the frame as the game drew
// it, 30 the surface pass's draws, 31-34 the pack's customTexture images, 35 the scene's acceleration structure
// (only with ray tracing on), 36 the game's light on each surface (w its fog), 37 the water's normals (w 1 on
// water) and 38 depthtex0 with the water in it, whether or not the pack draws the water itself.

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "gfx/context.hpp"
#include "gfx/displaylist.hpp"
#include "kazarov/log.hpp"
#include "platform/imagefile.hpp"
#include "shaders/kz_fullscreen.vert.spv.hpp"
#include "shaders/kz_pack_depth.frag.spv.hpp"
#include "shaders/kz_shadow.frag.spv.hpp"
#include "shaders/kz_shadow.vert.spv.hpp"
#include "shaders/kz_surface.frag.spv.hpp"
#include "shaders/kz_surface.vert.spv.hpp"
#include "shaders/kz_water.frag.spv.hpp"

namespace gfx::detail {

namespace {

namespace fs = std::filesystem;

constexpr uint32_t kColortexCount = 16;
constexpr uint32_t kBindingColortex = 1;
constexpr uint32_t kBindingDepthtex = 17;
constexpr uint32_t kBindingShadow = 20;
constexpr uint32_t kBindingNoise = 24;
constexpr uint32_t kBindingDummy = 25;
constexpr uint32_t kBindingRawDepth = 26;
constexpr uint32_t kBindingAlbedo = 27; // gbuffers passes' gtexture
constexpr uint32_t kBindingSurfaceNormal = 28;
constexpr uint32_t kBindingFrame = 29;
constexpr uint32_t kBindingSurfaceDraws = 30; // a storage buffer
constexpr uint32_t kBindingCustom = 31; // 4 of them
constexpr uint32_t kBindingCount = 35;
constexpr uint32_t kBindingScene = 35; // with g.ray_query only
constexpr uint32_t kBindingLit = 36;
constexpr uint32_t kBindingWater = 37;
constexpr uint32_t kBindingWaterDepth = 38;
constexpr uint32_t kBindingEnd = 39;
bool HasBinding(uint32_t i) { return i != kBindingScene || g.ray_query; }
constexpr uint32_t kMaxParams = 96;
constexpr uint32_t kMeshGrassFade = 1u << 20; // MeshConstants::flags of the Grass mod's clumps (mesh.vert)
constexpr uint32_t kMaxPasses = 64;
constexpr uint32_t kMaxTargets = 8;
constexpr uint32_t kNoiseSize = 256;
// shortcut: every colortex is RGBA16F whatever the pack's colortexNFormat asks; honour formats if a pack needs more.
constexpr VkFormat kBufferFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

// Torches a pack gets (dc_lights), the nearest to the eye.
constexpr uint32_t kPackLights = 32;
// Window panes a pack gets (dc_windows), the nearest to the eye.
constexpr uint32_t kPackPanes = 16;

// std140; dcshaders.py declares the same block (KZ_UNIFORMS), member for member.
struct Uniforms {
    float   gbufferModelView[16], gbufferModelViewInverse[16], gbufferProjection[16], gbufferProjectionInverse[16];
    float   gbufferPreviousModelView[16], gbufferPreviousProjection[16];
    float   shadowModelView[16], shadowModelViewInverse[16], shadowProjection[16], shadowProjectionInverse[16];
    float   cameraPosition[3], near;
    float   previousCameraPosition[3], far;
    float   sunPosition[3], viewWidth;
    float   moonPosition[3], viewHeight;
    float   shadowLightPosition[3], aspectRatio;
    float   upPosition[3], frameTime;
    float   skyColor[3], frameTimeCounter;
    float   fogColor[3], sunAngle;
    float   rainStrength, wetness, centerDepthSmooth, screenBrightness;
    float   nightVision, blindness, eyeAltitude, shadowAngle;
    int32_t frameCounter, worldTime, worldDay, isEyeInWater;
    int32_t moonPhase, hideGUI, heldItemId, heldBlockLightValue;
    int32_t eyeBrightness[2], eyeBrightnessSmooth[2];
    int32_t dc_light_count, dc_light_pad[3];
    float   dc_lights[kPackLights][4]; // torches: the pack's world (camera-relative blocks), w strength
    float   dc_light_color[kPackLights][4];
    float   dc_weather[4];   // overcast, rain, snow, sand
    float   dc_sun[4];       // towards the light the shadow map is drawn from (world); w 1: the moon
    float   dc_key[4];       // the game's strongest light here, and the rest of its light; w 1 where known
    float   dc_ambient[4];
    float   dc_fog_color[4]; // the game's fog; w 1 where known
    float   dc_fog[4];
    float   dc_p[kMaxParams][4];
    float   dc_room[4];                   // in a house: the clock outside, how many panes, and the level way (x, z) its sun shines from
    float   dc_windows[kPackPanes * 2][4]; // a pane: middle (camera-relative blocks) and half its width; facing and half its height
};
static_assert(sizeof(Uniforms) == 1376 + 512 + 96 + kMaxParams * 16 + 16 + kPackPanes * 32, "std140 layout of KZ_UNIFORMS");

struct Pass {
    std::string                                 name;
    VkPipeline                                  pipeline = VK_NULL_HANDLE;
    std::vector<uint32_t>                       targets; // colortex indices; empty for the final pass
    bool                                        final = false;
    // gbuffers: one point per pixel (dcshaders feeds the pack's vertex stage that pixel's surface), drawn
    // over the targets' current halves so pixels without a surface keep what they hold.
    bool                                        points = false;
    bool                                        water = false; // points over the water, blended
    int                                         when = -1;     // the param that switches it
    std::array<VkDescriptorSet, kFramesInFlight> sets = {};
};

struct Param {
    std::string          name;
    std::array<float, 4> value = {};
    bool                 option = false; // jumps
};

// One "NAME V.." line of a look file.
struct LookLine {
    std::string          section;
    uint32_t             param = 0;
    bool                 scale = false;
    int                  count = 0;
    std::array<float, 4> value = {};
};

struct LookFile {
    fs::path                 path;
    fs::file_time_type       stamp;
    std::string              name;
    std::vector<LookLine>    lines;
    std::vector<std::string> sections;
};

struct Pack {
    // Made once.
    bool                                 shared = false;
    VkDescriptorSetLayout                set_layout = VK_NULL_HANDLE;
    VkPipelineLayout                     layout = VK_NULL_HANDLE;
    VkSampler                            linear = VK_NULL_HANDLE, nearest = VK_NULL_HANDLE, repeat = VK_NULL_HANDLE;
    VkPipeline                           depth_pipeline = VK_NULL_HANDLE;
    VkPipelineLayout                     shadow_layout = VK_NULL_HANDLE;
    VkPipeline                           shadow_pipeline = VK_NULL_HANDLE, cutout_pipeline = VK_NULL_HANDLE;
    VkPipeline                           surface_pipeline = VK_NULL_HANDLE, water_pipeline = VK_NULL_HANDLE;
    std::array<Buffer, kFramesInFlight>  surface_draws;
    Image                                dummy, black, noise;
    std::array<Buffer, kFramesInFlight>  ubo;
    // The loaded pack.
    bool                                 loaded = false;
    fs::path                             file;
    fs::file_time_type                   stamp;
    VkDescriptorPool                     pool = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, kFramesInFlight> depth_sets = {}, surface_sets = {};
    std::vector<Pass>                    passes;
    uint32_t                             used = 1; // colortex bit mask
    uint32_t                             keep = 0; // colortex not cleared each frame
    float                                sun_path = 0.0f; // the pack's sunPathRotation, degrees
    bool                                 sun_game = false, world_only = false;
    std::array<uint32_t, kColortexCount> scale = {}; // 0: the frame's size
    std::vector<Param>                   params;
    std::vector<LookFile>                looks; // styles, then regions, then quality
    std::vector<std::array<float, 4>>    target, eased;
    bool                                 fresh = true; // eased jumps to target
    bool                                 off = false;
    uint32_t                             shadow_size = 0;  // 0: the pack reads no shadow map
    float                                shadow_distance = 0.0f;
    std::array<std::array<float, 4>, kColortexCount> clear = {};
    // The pack's own textures: their pixels until the next frame uploads them, then the image.
    struct PackTexture {
        uint32_t             binding = 0;
        Image                image;
        std::vector<uint8_t> pixels;
        int                  width = 0, height = 0;
    };
    std::vector<PackTexture> textures;
    bool                     ray_trace = false; // a pass runs its raytrace variant: build the scene each frame
    // Sized to the presented image.
    uint32_t                             width = 0, height = 0, made_used = 0;
    std::array<std::array<Image, 2>, kColortexCount> buffers;
    std::array<uint8_t, kColortexCount>  current = {};
    Image                                depth_gl, output, albedo, shadow, surface_normal, frame;
    Image                                lit;
    Image                                water_normal, depth_water; // the water pass's (depth_water: depthtex0 with water)
    // This frame: the shadow map is drawn (casters and a pack that reads it), and the game's clip space
    // to the pack's shadow clip space (double: it undoes a perspective projection).
    bool                                 shadow_on = false;
    bool                                 water_seen = false;  // water_normal and depth_water are this frame's
    bool                                 water_drawn = false; // the water pass ran: depthtex0 and binding 28 are the water's
    double                               clip_to_shadow[16] = {};
    double                               clip_to_world[16] = {};
    // Clocks and the previous frame's camera.
    uint32_t                             checks = 0;
    Image                               *shown = nullptr; // the pack's RGBA8 output, when it made the last frame
    int32_t                              frame_counter = 0;
    float                                hour = -1.0f; // from the last ShaderPackPoint; negative = underground
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now(), last = start;
    float                                previous_view[16] = {}, previous_projection[16] = {}, previous_camera[3] = {};
};

Pack p;
bool                       at_point = false; // ShaderPackApply runs from ExecutePackPoint
std::span<const SceneMesh> scene, water; // during ExecutePackPoint's ShaderPackApply

// What the game asked for (any thread).
std::mutex                                              look_mutex;
std::string                                             want_style, want_quality;
std::vector<std::pair<std::string, std::vector<float>>> tweaks;
std::vector<std::string>                                style_names, quality_names, param_names;
std::atomic<uint32_t>                                   look_serial = 1;
std::atomic<float>                                      game_shadows = 1.0f;
std::atomic<bool>                                       pack_on = false; // ShaderPackActive said yes last
uint32_t                                                look_seen = 0;
ShaderPackPlace                                         place, place_seen;

// GPU time per pass (KZ_SHADERPACK_TIMES=1): a line of milliseconds every 240 frames.
struct Times {
    VkQueryPool                                           pool = VK_NULL_HANDLE;
    std::array<std::vector<std::string>, kFramesInFlight> names;
    std::vector<std::pair<std::string, double>>           sums;
    uint32_t                                              frames = 0;
} times;
constexpr uint32_t kTimeQueries = 80;

std::mutex    camera_mutex;
MeshTransform camera;
bool          have_camera = false;
uint64_t      camera_serial = 0;
// gfx::ShaderPackLight's torches (world units, under camera_mutex): the tick being recorded, and the last whole one.
struct PackLight {
    float at[3], strength, color[3], way; // way: 0, 5 the hero, or a window's: 10 + the level angle it faces
};
std::vector<PackLight>      lights_recording, lights;
float ParamNow(std::string_view name, float otherwise);
std::vector<ShaderPackPane> panes_recording, panes; // gfx::ShaderPackWindow, the same way

// ---- Matrices (column-major, m[column * 4 + row]) ----------------------------------------------

void Identity(float m[16]) {
    std::memset(m, 0, sizeof(float) * 16);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

template <typename T> void Multiply(T out[16], const T a[16], const T b[16]) {
    T r[16];
    for (int c = 0; c < 4; c++) {
        for (int row = 0; row < 4; row++) {
            T sum = 0;
            for (int k = 0; k < 4; k++) {
                sum += a[k * 4 + row] * b[c * 4 + k];
            }
            r[c * 4 + row] = sum;
        }
    }
    std::memcpy(out, r, sizeof(r));
}

// General 4x4 inverse; identity when singular.
template <typename T> void Invert(T out[16], const T m[16]) {
    T inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    T det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (std::fabs(det) < T(1e-20)) {
        for (int i = 0; i < 16; i++) {
            out[i] = i % 5 == 0 ? T(1) : T(0);
        }
        return;
    }
    for (int i = 0; i < 16; i++) {
        out[i] = inv[i] / det;
    }
}

void TransformDirection(float out[3], const float m[16], float x, float y, float z, float length) {
    float v[3] = {m[0] * x + m[4] * y + m[8] * z, m[1] * x + m[5] * y + m[9] * z, m[2] * x + m[6] * y + m[10] * z};
    float n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    for (int i = 0; i < 3; i++) {
        out[i] = n > 0.0f ? v[i] / n * length : 0.0f;
    }
}

// Minecraft's spaces from the game's. The game's eye looks down +z with y down; S = diag(1,-1,-1) turns it to
// y up, looking down -z, as packs expect. The game's world is already y up and right-handed (measured: Toan's
// feet sit below his head in it), so world positions only change scale.
// Packs measure in Minecraft blocks: Toan is 17 units tall (CCharacter body_height) and a player 1.8 blocks,
// so about 10 units a block. The ground (y 0) goes to sea level, where packs put their height fog and clouds.
constexpr float kBlocksPerUnit = 0.1f;
constexpr float kGroundLevel = 64.0f;

void FillCamera(Uniforms &u) {
    MeshTransform                     cam;
    bool                              have;
    std::vector<PackLight>            torches;
    std::vector<ShaderPackPane>       glass;
    {
        std::lock_guard lock(camera_mutex);
        cam = camera;
        have = have_camera;
        torches = lights;
        glass = panes;
    }
    if (!have) {
        // No 3D yet (title, menus): a plain 70-degree perspective so packs get sane numbers.
        Identity(cam.view);
        std::memset(cam.projection, 0, sizeof(cam.projection));
        float t = 1.0f / std::tan(35.0f * 3.14159265f / 180.0f);
        cam.projection[0] = t / (u.aspectRatio > 0.0f ? u.aspectRatio : 1.0f);
        cam.projection[5] = t;
        cam.projection[10] = -0.001f; // depth = 1 at z = 1, 0 at z = 1000
        cam.projection[14] = 1.001f;
        cam.projection[11] = 1.0f;
    }
    // Projection: GL depth is 1 - ours, so its z row is w - 2 z.
    float proj[16];
    std::memcpy(proj, cam.projection, sizeof(proj));
    for (int c = 0; c < 4; c++) {
        proj[c * 4 + 2] = cam.projection[c * 4 + 3] - 2.0f * cam.projection[c * 4 + 2];
    }
    float s[16];
    Identity(s);
    s[5] = -1.0f;
    s[10] = -1.0f;
    // View: rotation only (Minecraft's gbufferModelView is camera-relative), then the eye's flip.
    float rotation[16];
    std::memcpy(rotation, cam.view, sizeof(rotation));
    rotation[12] = rotation[13] = rotation[14] = 0.0f;
    float inverse_view[16];
    Invert(inverse_view, cam.view);
    Multiply(u.gbufferModelView, s, rotation);
    Invert(u.gbufferModelViewInverse, u.gbufferModelView);
    // Back to the game's eye before projecting: clip y stays down the image, as the passes' texcoords run.
    // The view space packs see is in blocks, so the projection takes blocks back to game units first.
    float to_units[16];
    Identity(to_units);
    to_units[0] = to_units[5] = to_units[10] = 1.0f / kBlocksPerUnit;
    Multiply(u.gbufferProjection, proj, s);
    Multiply(u.gbufferProjection, u.gbufferProjection, to_units);
    Invert(u.gbufferProjectionInverse, u.gbufferProjection);
    // The game's clip space (what a draw's mvp gives) to the pack's world (camera-relative blocks): the
    // inverse of projection * rotation * to_units. Depth reconstruction goes the same way, so casters
    // and the surfaces they shade agree even when a display frame interpolates the camera.
    double to_clip[16], step[16];
    std::copy(cam.projection, cam.projection + 16, to_clip);
    std::copy(rotation, rotation + 16, step);
    Multiply(to_clip, to_clip, step);
    std::copy(to_units, to_units + 16, step);
    Multiply(to_clip, to_clip, step);
    Invert(p.clip_to_world, to_clip);
    u.cameraPosition[0] = inverse_view[12] * kBlocksPerUnit;
    u.cameraPosition[1] = inverse_view[13] * kBlocksPerUnit + kGroundLevel;
    u.cameraPosition[2] = inverse_view[14] * kBlocksPerUnit;
    // Torches, nearest first, moved into the pack's world: (world - eye) in blocks.
    auto from_eye = [&](const auto &l) {
        float x = l.at[0] - inverse_view[12], y = l.at[1] - inverse_view[13], z = l.at[2] - inverse_view[14];
        return x * x + y * y + z * z;
    };
    if (ParamNow("hero", 0.0f) <= 0.0f) { // only for a pack that knows what it is
        std::erase_if(torches, [](const PackLight &l) { return l.way == 5.0f; });
    }
    std::ranges::sort(torches, {}, from_eye);
    u.dc_light_count = static_cast<int32_t>(std::min<size_t>(torches.size(), kPackLights));
    for (int32_t i = 0; i < u.dc_light_count; i++) {
        for (int k = 0; k < 3; k++) {
            u.dc_lights[i][k] = (torches[i].at[k] - inverse_view[12 + k]) * kBlocksPerUnit;
            u.dc_light_color[i][k] = torches[i].color[k];
        }
        u.dc_lights[i][3] = torches[i].strength;
        u.dc_light_color[i][3] = torches[i].way;
    }
    // The room's windows. Which way the house stands to the sun the game does not say: it stands where it
    // shines in through the most glass, so the light through all of them comes from one side.
    float most = 0.0f;
    for (const ShaderPackPane &way : glass) {
        float in = 0.0f;
        for (const ShaderPackPane &pane : glass) {
            in += std::max(way.facing[0] * pane.facing[0] + way.facing[2] * pane.facing[2], 0.0f) * pane.half_width * pane.half_height;
        }
        if (in > most * 1.001f) {
            most = in;
            u.dc_room[2] = -way.facing[0], u.dc_room[3] = -way.facing[2];
        }
    }
    std::ranges::sort(glass, {}, from_eye);
    const size_t panes_seen = std::min<size_t>(glass.size(), kPackPanes);
    u.dc_room[0] = place.room_hour, u.dc_room[1] = static_cast<float>(panes_seen);
    for (size_t i = 0; i < panes_seen; i++) {
        for (int k = 0; k < 3; k++) {
            u.dc_windows[i * 2][k] = (glass[i].at[k] - inverse_view[12 + k]) * kBlocksPerUnit;
            u.dc_windows[i * 2 + 1][k] = glass[i].facing[k];
        }
        u.dc_windows[i * 2][3] = glass[i].half_width * kBlocksPerUnit;
        u.dc_windows[i * 2 + 1][3] = glass[i].half_height * kBlocksPerUnit;
    }
    // Depth is a + b / z: near where it is 1, far where it is 0.
    float a = cam.projection[10], b = cam.projection[14];
    u.near = (std::fabs(1.0f - a) > 1e-9f && b / (1.0f - a) > 0.0f) ? b / (1.0f - a) : 0.05f;
    u.far = (std::fabs(a) > 1e-9f && -b / a > u.near) ? -b / a : 1000.0f;
    u.near *= kBlocksPerUnit;
    u.far *= kBlocksPerUnit;
    u.eyeAltitude = u.cameraPosition[1];
    static const bool debug = std::getenv("KZ_SHADERPACK_DEBUG") != nullptr;
    if (debug && p.frame_counter % 120 == 0) {
        auto row = [](const float *m, int r) { return std::format("{:.4g} {:.4g} {:.4g} {:.4g}", m[r], m[4 + r], m[8 + r], m[12 + r]); };
        kz::Logf(kz::LogLevel::Info, "gfx", "shaderpack camera: hour {:.2f} pos {:.1f} {:.1f} {:.1f} near {:.3g} far {:.3g} / view {} | {} | {} / proj {} | {} | {} | {}",
                 p.hour, u.cameraPosition[0], u.cameraPosition[1], u.cameraPosition[2], u.near, u.far, row(cam.view, 0), row(cam.view, 1),
                 row(cam.view, 2), row(cam.projection, 0), row(cam.projection, 1), row(cam.projection, 2), row(cam.projection, 3));
    }
}

// ---- Vulkan objects -----------------------------------------------------------------------------

VkShaderModule Module(const uint32_t *code, size_t bytes) {
    VkShaderModuleCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = bytes;
    info.pCode = code;
    VkShaderModule module = VK_NULL_HANDLE;
    if (vkCreateShaderModule(g.device, &info, nullptr, &module) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return module;
}

VkShaderModule ModuleFromFile(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty() || bytes.size() % 4 != 0) {
        Error("shaderpack: cannot read %s", path.string().c_str());
        return VK_NULL_HANDLE;
    }
    std::vector<uint32_t> words(bytes.size() / 4);
    std::memcpy(words.data(), bytes.data(), bytes.size());
    return Module(words.data(), bytes.size());
}

VkPipeline MakePipeline(VkShaderModule vs, VkShaderModule fs_module, const std::vector<VkFormat> &formats,
                        bool points = false, bool blend_alpha = false) {
    VkPipelineShaderStageCreateInfo stages[2] = {};
    for (int i = 0; i < 2; i++) {
        stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[i].pName = "main";
    }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs_module;
    VkPipelineVertexInputStateCreateInfo vertex = {};
    vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo assembly = {};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = points ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport = {};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster = {};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample = {};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    std::vector<VkPipelineColorBlendAttachmentState> blend(formats.size());
    for (auto &attachment : blend) {
        attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                                    VK_COLOR_COMPONENT_A_BIT;
        if (blend_alpha) {
            // Iris's default for translucent gbuffers: SRC_ALPHA, ONE_MINUS_SRC_ALPHA, ONE, ONE_MINUS_SRC_ALPHA.
            attachment.blendEnable = VK_TRUE;
            attachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            attachment.colorBlendOp = VK_BLEND_OP_ADD;
            attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            attachment.alphaBlendOp = VK_BLEND_OP_ADD;
        }
    }
    VkPipelineColorBlendStateCreateInfo blending = {};
    blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blending.attachmentCount = static_cast<uint32_t>(blend.size());
    blending.pAttachments = blend.data();
    VkDynamicState                   dynamic_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic = {};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamic_states;
    VkPipelineRenderingCreateInfo rendering = {};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = static_cast<uint32_t>(formats.size());
    rendering.pColorAttachmentFormats = formats.data();
    VkGraphicsPipelineCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.pNext = &rendering;
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &vertex;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pColorBlendState = &blending;
    info.pDynamicState = &dynamic;
    info.layout = p.layout;
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(g.device, g.pipeline_cache, 1, &info, nullptr, &pipeline) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return pipeline;
}

struct ShadowPush {
    float    to_shadow[16];
    float    bias;
    uint32_t texture, palette, sampler, flags; // kz_shadow.frag
};

// Depth only, from Vertex3D positions; to_shadow and the pack's bias in push constants.
void MakeShadowPipeline() {
    VkPushConstantRange range = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ShadowPush)};
    VkPipelineLayoutCreateInfo layout_info = {};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.pushConstantRangeCount = 1;
    layout_info.pPushConstantRanges = &range;
    if (g.bindless) { // cutouts read their textures where the game's draws do
        layout_info.setLayoutCount = 1;
        layout_info.pSetLayouts = &g.texture_set_layout;
    }
    Check(vkCreatePipelineLayout(g.device, &layout_info, nullptr, &p.shadow_layout), "vkCreatePipelineLayout");
    VkShaderModule                  vs = Module(kz_shadow_vert, sizeof(kz_shadow_vert));
    VkPipelineShaderStageCreateInfo stage = {};
    stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    stage.module = vs;
    stage.pName = "main";
    VkVertexInputBindingDescription   binding = {0, sizeof(Vertex3D), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attribute[2] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
                                                      {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex3D, uv)}};
    VkPipelineVertexInputStateCreateInfo vertex = {};
    vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex.vertexBindingDescriptionCount = 1;
    vertex.pVertexBindingDescriptions = &binding;
    vertex.vertexAttributeDescriptionCount = 2;
    vertex.pVertexAttributeDescriptions = attribute;
    VkPipelineInputAssemblyStateCreateInfo assembly = {};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport = {};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster = {};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample = {};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth = {};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL; // OpenGL's direction: 0 nearest the light
    VkPipelineColorBlendStateCreateInfo blending = {};
    blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    VkDynamicState                   dynamic_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic = {};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamic_states;
    VkPipelineRenderingCreateInfo rendering = {};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
    VkGraphicsPipelineCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.pNext = &rendering;
    info.stageCount = 1;
    info.pStages = &stage;
    info.pVertexInputState = &vertex;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &blending;
    info.pDynamicState = &dynamic;
    info.layout = p.shadow_layout;
    if (vkCreateGraphicsPipelines(g.device, g.pipeline_cache, 1, &info, nullptr, &p.shadow_pipeline) != VK_SUCCESS) {
        Fatal("shaderpack: cannot create the shadow pipeline");
    }
    if (g.bindless) {
        VkShaderModule                  holes = Module(kz_shadow_frag, sizeof(kz_shadow_frag));
        VkPipelineShaderStageCreateInfo stages[2] = {stage, stage};
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = holes;
        info.stageCount = 2;
        info.pStages = stages;
        if (vkCreateGraphicsPipelines(g.device, g.pipeline_cache, 1, &info, nullptr, &p.cutout_pipeline) != VK_SUCCESS) {
            p.cutout_pipeline = VK_NULL_HANDLE; // leaves cast whole cards
        }
        vkDestroyShaderModule(g.device, holes, nullptr);
    }
    vkDestroyShaderModule(g.device, vs, nullptr);
}

void DeferImage(Image &image);
void WriteSet(VkDescriptorSet set, uint32_t slot, VkImageView raw_depth, uint32_t writing, bool surfaces);

// Binds a scene mesh's vertices and indices; false when its mesh is gone.
bool BindSceneMesh(VkCommandBuffer cmd, const SceneMesh &mesh, uint32_t &first, uint32_t &count) {
    if (mesh.mesh != kNullMesh) {
        Mesh *retained = LookupMesh(mesh.mesh);
        if (retained == nullptr || mesh.first_index + mesh.index_count > retained->index_count) {
            return false;
        }
        VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &retained->buffer.buffer, &offset);
        vkCmdBindIndexBuffer(cmd, retained->buffer.buffer, retained->vertex_count * sizeof(Vertex3D), VK_INDEX_TYPE_UINT32);
        first = mesh.first_index;
        count = mesh.index_count;
        return true;
    }
    if (mesh.vertices.empty() || mesh.indices.empty()) {
        return false;
    }
    TransientSpan vertices = AllocateTransient(mesh.vertices.size_bytes(), sizeof(float));
    std::memcpy(vertices.data, mesh.vertices.data(), mesh.vertices.size_bytes());
    TransientSpan indices = AllocateTransient(mesh.indices.size_bytes(), sizeof(uint32_t));
    std::memcpy(indices.data, mesh.indices.data(), mesh.indices.size_bytes());
    vkCmdBindVertexBuffers(cmd, 0, 1, &vertices.buffer, &vertices.offset);
    vkCmdBindIndexBuffer(cmd, indices.buffer, indices.offset, VK_INDEX_TYPE_UINT32);
    first = 0;
    count = static_cast<uint32_t>(mesh.indices.size());
    return true;
}

// The casters from the sun into p.shadow, which is left readable by the passes.
void DrawShadows(VkCommandBuffer cmd) {
    if (p.shadow.width != p.shadow_size) {
        DeferImage(p.shadow);
        p.shadow = CreateImage(p.shadow_size, p.shadow_size, 1, VK_FORMAT_D32_SFLOAT,
                               VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    }
    ToRest(cmd, p.shadow);
    VkRenderingAttachmentInfo attachment = {};
    attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    attachment.imageView = p.shadow.view;
    attachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.clearValue.depthStencil = {1.0f, 0};
    VkRenderingInfo rendering = {};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea = {{0, 0}, {p.shadow_size, p.shadow_size}};
    rendering.layerCount = 1;
    rendering.pDepthAttachment = &attachment;
    vkCmdBeginRendering(cmd, &rendering);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.cutout_pipeline != VK_NULL_HANDLE ? p.cutout_pipeline : p.shadow_pipeline);
    if (p.cutout_pipeline != VK_NULL_HANDLE) {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.shadow_layout, 0, 1, &g.texture_set, 0, nullptr);
    }
    const float size = static_cast<float>(p.shadow_size);
    VkViewport  viewport = {0.0f, 0.0f, size, size, 0.0f, 1.0f};
    VkRect2D    scissor = {{0, 0}, {p.shadow_size, p.shadow_size}};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    ShadowPush push = {};
    // shortcut: BSL/Solas's shadowMapBias (1 - 25.6 / shadowDistance), as kz_shadow.vert's distortion assumes.
    push.bias = 1.0f - 25.6f / p.shadow_distance;
    uint32_t drawn = 0;
    for (const SceneMesh &mesh : scene) {
        if ((mesh.constants->flags & (kMeshGrassFade | kMeshShadow)) != 0) {
            continue; // blades are too fine to show a shadow, and far too many
        }
        double mvp[16], to_shadow[16];
        std::copy(mesh.constants->mvp, mesh.constants->mvp + 16, mvp);
        Multiply(to_shadow, p.clip_to_shadow, mvp);
        for (int i = 0; i < 16; i++) {
            push.to_shadow[i] = static_cast<float>(to_shadow[i]);
        }
        uint32_t first, count;
        if (!BindSceneMesh(cmd, mesh, first, count)) {
            continue;
        }
        bool       texa = false;
        const bool cut = p.cutout_pipeline != VK_NULL_HANDLE && SceneMeshCutout(mesh) &&
                         BindingSlots(mesh.binding, push.texture, push.palette, push.sampler, texa);
        push.flags = texa ? 1u | (mesh.state->texa_aem ? 2u : 0u) : 0u;
        push.flags |= cut ? 0u : 4u;
        vkCmdPushConstants(cmd, p.shadow_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
        vkCmdDrawIndexed(cmd, count, 1, first, 0, 0);
        drawn++;
    }
    vkCmdEndRendering(cmd);
    Transition(cmd, p.shadow, {VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
                               VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    static const bool debug = std::getenv("KZ_SHADERPACK_DEBUG") != nullptr;
    if (debug && p.frame_counter % 120 == 0) {
        kz::Logf(kz::LogLevel::Info, "gfx", "shaderpack shadow: {} of {} casters into {}px, {} blocks; {} water draws",
                 drawn, scene.size(), p.shadow_size, p.shadow_distance, water.size());
    }
}

// kz_surface.vert's SurfaceDraw, std430.
struct SurfaceDraw {
    float    mvp[16];
    float    world_normal[16];
    float    normal_matrix[12];
    float    light_direction[4][4];
    float    light_color[4][4];
    float    ambient[4], ambient_material[4], diffuse[4], fog[4], fog_color[4];
    uint32_t info[4];
};
static_assert(sizeof(SurfaceDraw) == 400, "std430 layout of kz_surface.vert's SurfaceDraw");

// Scene meshes over the frame, kz_surface.vert and a fragment stage writing two images, the pack's layout
// and set: the surfaces (albedo LOAD, normal cleared) or the water (normal cleared, depth LOAD).
VkPipeline MakeSurfacePipeline(const uint32_t *frag, size_t frag_bytes, const std::vector<VkFormat> &formats) {
    VkShaderModule vs = Module(kz_surface_vert, sizeof(kz_surface_vert));
    VkShaderModule fs_module = Module(frag, frag_bytes);
    VkPipelineShaderStageCreateInfo stages[2] = {};
    for (int i = 0; i < 2; i++) {
        stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[i].pName = "main";
    }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs_module;
    VkVertexInputBindingDescription   binding = {0, sizeof(Vertex3D), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attributes[3] = {
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex3D, position)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex3D, normal)},
        {3, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(Vertex3D, color)},
    };
    VkPipelineVertexInputStateCreateInfo vertex = {};
    vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex.vertexBindingDescriptionCount = 1;
    vertex.pVertexBindingDescriptions = &binding;
    vertex.vertexAttributeDescriptionCount = 3;
    vertex.pVertexAttributeDescriptions = attributes;
    VkPipelineInputAssemblyStateCreateInfo assembly = {};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport = {};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster = {};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample = {};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    std::vector<VkPipelineColorBlendAttachmentState> blend(formats.size());
    for (auto &attachment : blend) {
        attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                                    VK_COLOR_COMPONENT_A_BIT;
    }
    VkPipelineColorBlendStateCreateInfo blending = {};
    blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blending.attachmentCount = static_cast<uint32_t>(blend.size());
    blending.pAttachments = blend.data();
    VkDynamicState                   dynamic_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic = {};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamic_states;
    VkPipelineRenderingCreateInfo rendering = {};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = static_cast<uint32_t>(formats.size());
    rendering.pColorAttachmentFormats = formats.data();
    VkGraphicsPipelineCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.pNext = &rendering;
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &vertex;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pColorBlendState = &blending;
    info.pDynamicState = &dynamic;
    info.layout = p.layout;
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(g.device, g.pipeline_cache, 1, &info, nullptr, &pipeline) != VK_SUCCESS) {
        Fatal("shaderpack: cannot create the surface pipeline");
    }
    vkDestroyShaderModule(g.device, vs, nullptr);
    vkDestroyShaderModule(g.device, fs_module, nullptr);
    return pipeline;
}

// Room for this frame's scene in the slot's draw buffer (the old one lives until its frames are done).
void EnsureSurfaceDraws(uint32_t slot) {
    VkDeviceSize need = std::max<size_t>(scene.size() + water.size(), 64) * sizeof(SurfaceDraw);
    Buffer      &buffer = p.surface_draws[slot];
    if (buffer.buffer != VK_NULL_HANDLE && buffer.size >= need) {
        return;
    }
    if (buffer.buffer != VK_NULL_HANDLE) {
        Buffer old = buffer;
        DeferDestroy([old]() mutable { DestroyBuffer(old); });
    }
    buffer = CreateBuffer(need * 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
}

// The scene's solid meshes over the frame: the albedo without the game's lighting and the world normals.
// Pixels no mesh claims keep the frame's colour and an unknown normal.
void DrawSurfaces(VkCommandBuffer cmd, uint32_t slot, VkImageView raw_depth) {
    auto *records = reinterpret_cast<SurfaceDraw *>(p.surface_draws[slot].memory.mapped);
    for (size_t i = 0; i < scene.size() + water.size(); i++) {
        const SceneMesh     &mesh = i < scene.size() ? scene[i] : water[i - scene.size()];
        const MeshConstants &c = *mesh.constants;
        SurfaceDraw         &d = records[i];
        std::memset(&d, 0, sizeof(d));
        std::memcpy(d.mvp, c.mvp, sizeof(d.mvp));
        // Object to the pack's world is clip_to_world * mvp (affine once the projection cancels); normals take
        // its inverse transpose.
        double mvp[16], object_to_world[16], inverse[16];
        std::copy(c.mvp, c.mvp + 16, mvp);
        Multiply(object_to_world, p.clip_to_world, mvp);
        for (int k = 0; k < 3; k++) {
            object_to_world[12 + k] = 0.0;
            object_to_world[k * 4 + 3] = 0.0;
        }
        object_to_world[15] = 1.0;
        Invert(inverse, object_to_world);
        for (int col = 0; col < 3; col++) {
            for (int row = 0; row < 3; row++) {
                d.world_normal[col * 4 + row] = static_cast<float>(inverse[row * 4 + col]);
            }
        }
        std::memcpy(d.normal_matrix, c.normal_matrix, sizeof(d.normal_matrix));
        std::memcpy(d.light_direction, c.light_direction, sizeof(d.light_direction));
        std::memcpy(d.light_color, c.light_color, sizeof(d.light_color));
        std::memcpy(d.ambient, c.ambient, sizeof(d.ambient));
        std::memcpy(d.ambient_material, c.ambient_material, sizeof(d.ambient_material));
        std::memcpy(d.diffuse, c.diffuse, sizeof(d.diffuse));
        std::memcpy(d.fog, c.fog, sizeof(d.fog));
        for (int k = 0; k < 3; k++) {
            d.fog_color[k] = mesh.state->fog_color[k] / 255.0f;
        }
        d.info[0] = c.flags;
        d.info[1] = c.light_count;
        d.info[2] = mesh.state->fog ? 1u : 0u;
    }
    WriteSet(p.surface_sets[slot], slot, raw_depth, 0, true);
    const ImageState attachment = {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                   VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    Image *const images[3] = {&p.albedo, &p.surface_normal, &p.lit};
    std::array<VkRenderingAttachmentInfo, 3> attachments = {};
    for (int i = 0; i < 3; i++) {
        Transition(cmd, *images[i], attachment);
        attachments[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        attachments[i].imageView = images[i]->view;
        attachments[i].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachments[i].loadOp = i == 0 ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
        attachments[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    attachments[2].clearValue.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    VkRenderingInfo rendering = {};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea = {{0, 0}, {p.width, p.height}};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 3;
    rendering.pColorAttachments = attachments.data();
    vkCmdBeginRendering(cmd, &rendering);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.surface_pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout, 0, 1, &p.surface_sets[slot], 0, nullptr);
    VkViewport viewport = {0.0f, 0.0f, static_cast<float>(p.width), static_cast<float>(p.height), 0.0f, 1.0f};
    VkRect2D   scissor = {{0, 0}, {p.width, p.height}};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    for (size_t i = 0; i < scene.size(); i++) {
        uint32_t first, count;
        if (BindSceneMesh(cmd, scene[i], first, count)) {
            vkCmdDrawIndexed(cmd, count, 1, first, 0, static_cast<uint32_t>(i));
        }
    }
    vkCmdEndRendering(cmd);
    for (Image *image : images) {
        ToRest(cmd, *image);
    }
}

// The water in front of the scene: its normals (w 1 on water, cleared elsewhere) and depth_water, the scene's
// OpenGL depth with the water's over it. Reuses DrawSurfaces' set and records (water after the scene's).
void DrawWater(VkCommandBuffer cmd, uint32_t slot) {
    Transition(cmd, p.depth_gl, TransferSrc());
    Transition(cmd, p.depth_water, TransferDst());
    VkImageCopy copy = {};
    copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.extent = {p.width, p.height, 1};
    vkCmdCopyImage(cmd, p.depth_gl.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, p.depth_water.image,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    ToRest(cmd, p.depth_gl);
    const ImageState attachment = {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                   VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    Transition(cmd, p.water_normal, attachment);
    Transition(cmd, p.depth_water, attachment);
    std::array<VkRenderingAttachmentInfo, 2> attachments = {};
    for (int i = 0; i < 2; i++) {
        attachments[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        attachments[i].imageView = (i == 0 ? p.water_normal : p.depth_water).view;
        attachments[i].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachments[i].loadOp = i == 0 ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        attachments[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    VkRenderingInfo rendering = {};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea = {{0, 0}, {p.width, p.height}};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 2;
    rendering.pColorAttachments = attachments.data();
    vkCmdBeginRendering(cmd, &rendering);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.water_pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout, 0, 1, &p.surface_sets[slot], 0, nullptr);
    VkViewport viewport = {0.0f, 0.0f, static_cast<float>(p.width), static_cast<float>(p.height), 0.0f, 1.0f};
    VkRect2D   scissor = {{0, 0}, {p.width, p.height}};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    // shortcut: no depth buffer between water draws, so where two overlap the later one wins (the game draws
    // a river several times over itself, which this suits; water behind water could show the far one).
    for (size_t i = 0; i < water.size(); i++) {
        uint32_t first, count;
        if (BindSceneMesh(cmd, water[i], first, count)) {
            vkCmdDrawIndexed(cmd, count, 1, first, 0, static_cast<uint32_t>(scene.size() + i));
        }
    }
    vkCmdEndRendering(cmd);
    ToRest(cmd, p.water_normal);
    ToRest(cmd, p.depth_water);
}

VkSampler MakeSampler(VkFilter filter, VkSamplerAddressMode mode) {
    VkSamplerCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    info.magFilter = info.minFilter = filter;
    info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    info.addressModeU = info.addressModeV = info.addressModeW = mode;
    info.maxLod = 0.0f;
    VkSampler sampler = VK_NULL_HANDLE;
    Check(vkCreateSampler(g.device, &info, nullptr, &sampler), "vkCreateSampler");
    return sampler;
}

void MakeShared() {
    std::array<VkDescriptorSetLayoutBinding, kBindingEnd> bindings = {};
    uint32_t                                              made = 0;
    for (uint32_t i = 0; i < kBindingEnd; i++) {
        if (!HasBinding(i)) {
            continue;
        }
        VkDescriptorSetLayoutBinding &b = bindings[made++];
        b.binding = i;
        b.descriptorType = i == 0                      ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
                                     : i == kBindingSurfaceDraws ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
                                     : i == kBindingScene        ? VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR
                                                                 : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b.descriptorCount = 1;
        b.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo set_info = {};
    set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    set_info.bindingCount = made;
    set_info.pBindings = bindings.data();
    Check(vkCreateDescriptorSetLayout(g.device, &set_info, nullptr, &p.set_layout), "vkCreateDescriptorSetLayout");
    VkPipelineLayoutCreateInfo layout_info = {};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.setLayoutCount = 1;
    layout_info.pSetLayouts = &p.set_layout;
    Check(vkCreatePipelineLayout(g.device, &layout_info, nullptr, &p.layout), "vkCreatePipelineLayout");

    p.linear = MakeSampler(VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    p.nearest = MakeSampler(VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    p.repeat = MakeSampler(VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_REPEAT);

    VkShaderModule vs = Module(kz_fullscreen_vert, sizeof(kz_fullscreen_vert));
    VkShaderModule fs_module = Module(kz_pack_depth_frag, sizeof(kz_pack_depth_frag));
    p.depth_pipeline = MakePipeline(vs, fs_module, {VK_FORMAT_R32_SFLOAT});
    vkDestroyShaderModule(g.device, vs, nullptr);
    vkDestroyShaderModule(g.device, fs_module, nullptr);
    if (p.depth_pipeline == VK_NULL_HANDLE) {
        Fatal("shaderpack: cannot create the depth pipeline");
    }
    MakeShadowPipeline();
    p.surface_pipeline = MakeSurfacePipeline(kz_surface_frag, sizeof(kz_surface_frag), {kBufferFormat, kBufferFormat, kBufferFormat});
    p.water_pipeline = MakeSurfacePipeline(kz_water_frag, sizeof(kz_water_frag), {kBufferFormat, VK_FORMAT_R32_SFLOAT});

    for (Buffer &ubo : p.ubo) {
        ubo = CreateBuffer(sizeof(Uniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true);
    }
    for (uint32_t slot = 0; slot < kFramesInFlight; slot++) {
        EnsureSurfaceDraws(slot);
    }

    // shadowtex/shadowcolor and unknown samplers read white: lit, no shadow caster.
    p.dummy = CreateImage(1, 1, 1, kColorFormat, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    p.noise = CreateImage(kNoiseSize, kNoiseSize, 1, kColorFormat,
                          VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    p.black = CreateImage(1, 1, 1, kColorFormat, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    Buffer staging = CreateBuffer(kNoiseSize * kNoiseSize * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    std::mt19937 random(1234);
    for (uint32_t i = 0; i < kNoiseSize * kNoiseSize * 4; i++) {
        staging.memory.mapped[i] = static_cast<uint8_t>(random() & 0xFF);
    }
    RunOneShot([&](VkCommandBuffer cmd) {
        Transition(cmd, p.dummy, TransferDst());
        VkClearColorValue       white = {{1.0f, 1.0f, 1.0f, 1.0f}};
        VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cmd, p.dummy.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &white, 1, &range);
        ToRest(cmd, p.dummy);
        Transition(cmd, p.black, TransferDst());
        VkClearColorValue black = {{0.0f, 0.0f, 0.0f, 0.0f}};
        vkCmdClearColorImage(cmd, p.black.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
        ToRest(cmd, p.black);
        Transition(cmd, p.noise, TransferDst());
        VkBufferImageCopy copy = {};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {kNoiseSize, kNoiseSize, 1};
        vkCmdCopyBufferToImage(cmd, staging.buffer, p.noise.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        ToRest(cmd, p.noise);
    });
    DestroyBuffer(staging);
    p.shared = true;
}

void DropPack() {
    if (p.pool != VK_NULL_HANDLE) {
        VkDescriptorPool        pool = p.pool;
        std::vector<VkPipeline> pipelines;
        for (Pass &pass : p.passes) {
            pipelines.push_back(pass.pipeline);
        }
        DeferDestroy([pool, pipelines] {
            for (VkPipeline pipeline : pipelines) {
                vkDestroyPipeline(g.device, pipeline, nullptr);
            }
            vkDestroyDescriptorPool(g.device, pool, nullptr);
        });
    }
    p.pool = VK_NULL_HANDLE;
    p.passes.clear();
    p.loaded = false;
    for (Pack::PackTexture &texture : p.textures) {
        DeferImage(texture.image);
    }
    p.textures.clear();
}

fs::path PackFile() {
    if (const char *dir = std::getenv("KZ_SHADERPACK"); dir && *dir) {
        return fs::path(dir) / "pack.txt";
    }
    const char *base = SDL_GetBasePath();
    return fs::path(base ? base : "") / "shaderpack" / "pack.txt";
}

std::string Lower(std::string text) {
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// The names the player sees: "2 Terra Reimagined.txt" (the number is its place in the list).
std::string StyleName(const fs::path &path) {
    const std::u8string u8 = path.stem().u8string();
    std::string         name(u8.begin(), u8.end());
    return name.substr(std::min(name.find_first_not_of("0123456789 "), name.size()));
}

LookFile ReadLook(const fs::path &path) {
    LookFile        look = {path, {}, StyleName(path), {}, {}};
    std::error_code error;
    look.stamp = fs::last_write_time(path, error);
    std::ifstream in(path);
    std::string   line, section;
    while (std::getline(in, line)) {
        line = line.substr(0, line.find('#'));
        std::istringstream words(line);
        std::string        word;
        if (!(words >> word)) {
            continue;
        }
        if (word[0] == '[') {
            section = line.substr(line.find('[') + 1);
            section = section.substr(0, section.find(']'));
            look.sections.push_back(section);
            section = Lower(section);
            continue;
        }
        LookLine entry;
        entry.section = section;
        auto param = std::ranges::find(p.params, word, &Param::name);
        if (param == p.params.end()) {
            Error("shaderpack: %s: no parameter %s", look.name.c_str(), word.c_str());
            continue;
        }
        entry.param = static_cast<uint32_t>(param - p.params.begin());
        while (entry.count < 4 && words >> word) {
            if (word[0] == '*') {
                entry.scale = true;
                word.erase(0, 1);
            }
            char       *end = nullptr;
            const float value = std::strtof(word.c_str(), &end);
            if (end == word.c_str() || !std::isfinite(value)) {
                Error("shaderpack: %s: %s is not a number", look.name.c_str(), word.c_str());
                entry.count = 0;
                break;
            }
            entry.value[entry.count++] = value;
        }
        if (entry.count > 0) {
            look.lines.push_back(entry);
        }
    }
    return look;
}

void LoadLooks() {
    p.looks.clear();
    const fs::path  dir = p.file.parent_path();
    std::error_code error;
    for (const auto &entry : fs::directory_iterator(dir / "styles", error)) {
        if (entry.path().extension() == ".txt") {
            p.looks.push_back(ReadLook(entry.path()));
        }
    }
    std::ranges::sort(p.looks, {}, &LookFile::path);
    std::lock_guard lock(look_mutex);
    style_names.clear();
    for (const LookFile &look : p.looks) {
        style_names.push_back(look.name);
    }
    for (const char *name : {"regions.txt", "quality.txt"}) {
        p.looks.push_back(ReadLook(dir / name));
    }
    quality_names = p.looks.back().sections;
    param_names.clear();
    for (const Param &param : p.params) {
        param_names.push_back(param.name);
    }
    look_serial++;
}

bool LooksChanged() {
    std::error_code error;
    size_t          styles = 0;
    for (const auto &entry : fs::directory_iterator(p.file.parent_path() / "styles", error)) {
        styles += entry.path().extension() == ".txt";
    }
    if (p.looks.size() != styles + 2) {
        return true;
    }
    return std::ranges::any_of(p.looks, [](const LookFile &look) {
        std::error_code          missing;
        const fs::file_time_type stamp = fs::last_write_time(look.path, missing);
        return !missing && stamp != look.stamp;
    });
}

// The params' values for the chosen style and quality at this place.
void ResolveLook() {
    const uint32_t serial = look_serial;
    if (serial == look_seen && std::strcmp(place.name, place_seen.name) == 0) {
        return;
    }
    std::lock_guard lock(look_mutex);
    p.fresh |= serial != look_seen || std::strstr(place.name, "town") == nullptr || std::strstr(place_seen.name, "town") == nullptr;
    look_seen = serial;
    place_seen = place;
    static const char *test_style = std::getenv("KZ_SHADERS"), *test_quality = std::getenv("KZ_SHADER_QUALITY");
    const std::string  style = Lower(test_style ? test_style : want_style), quality = Lower(test_quality ? test_quality : want_quality);
    p.off = style == "off";
    p.target.resize(p.params.size());
    for (size_t i = 0; i < p.params.size(); i++) {
        p.target[i] = p.params[i].value;
    }
    if (p.looks.size() < 3) {
        return; // a pack without looks: as it is
    }
    std::vector<std::string> here = {""};
    std::istringstream       words(place.name);
    for (std::string word; words >> word;) {
        here.insert(here.begin() + 1, word); // the widest first, so "norune" has the last word over "town"
    }
    auto apply = [&](const LookFile &look, const std::vector<std::string> &sections) {
        for (const std::string &section : sections) {
            for (const LookLine &line : look.lines) {
                if (line.section != section) {
                    continue;
                }
                for (int k = 0; k < 4; k++) {
                    float &v = p.target[line.param][k];
                    if (line.scale) {
                        v *= line.value[std::min(k, line.count - 1)];
                    } else if (k < line.count) {
                        v = line.value[k];
                    }
                }
            }
        }
    };
    const size_t styles = p.looks.size() - 2;
    // A style or quality that is gone: the second style (the flagship) and the third quality.
    size_t chosen = std::min<size_t>(1, styles - 1);
    for (size_t i = 0; i < styles; i++) {
        chosen = Lower(p.looks[i].name) == style ? i : chosen;
    }
    const std::vector<std::string> &qualities = p.looks.back().sections;
    std::string                     level = qualities.empty() ? "" : Lower(qualities[std::min<size_t>(2, qualities.size() - 1)]);
    for (const std::string &name : qualities) {
        level = Lower(name) == quality ? quality : level;
    }
    apply(p.looks[styles + 1], {"", level});
    apply(p.looks[styles], here);
    apply(p.looks[chosen], here);
    for (const auto &[name, values] : tweaks) {
        for (size_t i = 0; i < p.params.size(); i++) {
            for (size_t k = 0; p.params[i].name == name && k < std::min<size_t>(values.size(), 4); k++) {
                p.target[i][k] = values[k];
            }
        }
    }
}

void EaseLook(float seconds) {
    p.fresh |= p.eased.size() != p.target.size();
    const float share = p.fresh ? 1.0f : 1.0f - std::exp(-2.5f * std::min(seconds, 0.1f));
    p.eased.resize(p.target.size());
    for (size_t i = 0; i < p.target.size(); i++) {
        for (int k = 0; k < 4; k++) {
            p.eased[i][k] = p.fresh || p.params[i].option ? p.target[i][k] : p.eased[i][k] + (p.target[i][k] - p.eased[i][k]) * share;
        }
    }
    p.fresh = false;
}

float ParamNow(std::string_view name, float otherwise) {
    for (size_t i = 0; i < p.params.size() && i < p.target.size(); i++) {
        if (p.params[i].name == name) {
            return p.target[i][0];
        }
    }
    return otherwise;
}

// Reads pack.txt and builds its pipelines; false (and the frame passes through) on any error.
bool LoadPack() {
    std::ifstream in(p.file);
    if (!in) {
        return false;
    }
    if (!p.shared) {
        MakeShared();
    }
    fs::path    dir = p.file.parent_path();
    std::string line;
    p.used = 1;
    p.keep = 0;
    p.sun_path = 0.0f;
    p.shadow_size = 0;
    p.clear = {};
    p.ray_trace = false;
    p.sun_game = p.world_only = false;
    p.scale = {};
    p.params.clear();
    p.made_used = 0; // the buffers' sizes may have changed
    std::vector<std::pair<std::string, std::string>> whens;
    std::vector<std::pair<std::string, std::string>> ray_traced; // pass name -> its raytrace fragment stage
    while (std::getline(in, line)) {
        std::istringstream words(line);
        std::string        kind;
        words >> kind;
        if (kind == "buffers") {
            uint32_t index;
            while (words >> index) {
                if (index < kColortexCount) {
                    p.used |= 1u << index;
                }
            }
        } else if (kind == "keep") {
            uint32_t index;
            while (words >> index) {
                if (index < kColortexCount) {
                    p.keep |= 1u << index;
                }
            }
        } else if (kind == "sunpath") {
            std::string how;
            words >> how;
            p.sun_game = how == "game";
            p.sun_path = p.sun_game ? 0.0f : std::strtof(how.c_str(), nullptr);
        } else if (kind == "worldonly") {
            p.world_only = true;
        } else if (kind == "scale") {
            uint32_t index, by;
            if (words >> index >> by && index > 0 && index < kColortexCount && by > 0) {
                p.scale[index] = by;
            }
        } else if (kind == "param" || kind == "option") {
            Param param;
            words >> param.name;
            for (float &v : param.value) {
                if (!(words >> v)) {
                    v = 0.0f;
                }
            }
            param.option = kind == "option";
            if (p.params.size() < kMaxParams) {
                p.params.push_back(param);
            }
        } else if (kind == "when") {
            std::string pass, param;
            if (words >> pass >> param) {
                whens.emplace_back(pass, param);
            }
        } else if (kind == "texture") {
            Pack::PackTexture texture;
            std::string       file;
            words >> texture.binding >> file;
            if (texture.binding != kBindingNoise && (texture.binding < kBindingCustom || texture.binding >= kBindingCount)) {
                Error("shaderpack: no texture binding %u", texture.binding);
            } else if (!imagefile::LoadPng(dir / file, texture.width, texture.height, texture.pixels)) {
                Error("shaderpack: cannot read %s", file.c_str());
            } else {
                p.textures.push_back(std::move(texture));
            }
        } else if (kind == "raytrace") {
            std::string name, frag;
            if (words >> name >> frag) {
                ray_traced.emplace_back(name, frag);
            }
        } else if (kind == "shadow") {
            if (!(words >> p.shadow_size >> p.shadow_distance) || p.shadow_size > 8192 || p.shadow_distance <= 0.0f) {
                p.shadow_size = 0;
            }
        } else if (kind == "clear") {
            uint32_t index;
            std::array<float, 4> colour = {};
            if (words >> index >> colour[0] >> colour[1] >> colour[2] >> colour[3] && index < kColortexCount) {
                p.clear[index] = colour;
            }
        } else if (kind == "pass" || kind == "final" || kind == "gbuffers" || kind == "water") {
            Pass        pass;
            std::string vert, frag;
            pass.final = kind == "final";
            pass.water = kind == "water";
            pass.points = kind == "gbuffers" || pass.water;
            if (pass.final) {
                pass.name = "final";
            } else {
                words >> pass.name;
            }
            words >> vert >> frag;
            uint32_t target;
            while (!pass.final && words >> target) {
                if (target < kColortexCount && pass.targets.size() < kMaxTargets) {
                    pass.targets.push_back(target);
                    p.used |= 1u << target;
                }
            }
            if (!pass.final && pass.targets.empty()) {
                pass.targets.push_back(0);
            }
            std::vector<VkFormat> formats(pass.final ? 1 : pass.targets.size(), pass.final ? kColorFormat : kBufferFormat);
            VkShaderModule        vs = ModuleFromFile(dir / vert);
            bool traced = false;
            for (const auto &[name, rt_frag] : ray_traced) {
                if (g.ray_query && name == pass.name) {
                    frag = rt_frag;
                    traced = true;
                }
            }
            VkShaderModule        fs_module = ModuleFromFile(dir / frag);
            if (vs != VK_NULL_HANDLE && fs_module != VK_NULL_HANDLE) {
                pass.pipeline = MakePipeline(vs, fs_module, formats, pass.points, pass.water);
            }
            if (vs != VK_NULL_HANDLE) {
                vkDestroyShaderModule(g.device, vs, nullptr);
            }
            if (fs_module != VK_NULL_HANDLE) {
                vkDestroyShaderModule(g.device, fs_module, nullptr);
            }
            if (pass.pipeline == VK_NULL_HANDLE) {
                Error("shaderpack: pass %s did not load; it is skipped", pass.name.c_str());
                continue;
            }
            p.ray_trace |= traced;
            for (const auto &[name, param] : whens) {
                for (size_t i = 0; name == pass.name && i < p.params.size(); i++) {
                    if (p.params[i].name == param) {
                        pass.when = static_cast<int>(i);
                    }
                }
            }
            p.passes.push_back(std::move(pass));
            if (p.passes.size() == kMaxPasses || p.passes.back().final) {
                break;
            }
        }
    }

    const uint32_t                      sets = kFramesInFlight * (kMaxPasses + 1);
    const uint32_t                      sets_all = sets + kFramesInFlight; // and the surface pass's
    std::array<VkDescriptorPoolSize, 4> sizes = {{{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, sets_all},
                                                  {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, sets_all},
                                                  {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sets_all * kBindingEnd},
                                                  {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, sets_all}}};
    VkDescriptorPoolCreateInfo          pool_info = {};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = sets_all;
    pool_info.poolSizeCount = g.ray_query ? 4 : 3;
    pool_info.pPoolSizes = sizes.data();
    Check(vkCreateDescriptorPool(g.device, &pool_info, nullptr, &p.pool), "vkCreateDescriptorPool");
    std::array<VkDescriptorSetLayout, kFramesInFlight> layouts;
    layouts.fill(p.set_layout);
    VkDescriptorSetAllocateInfo allocate = {};
    allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorPool = p.pool;
    allocate.descriptorSetCount = kFramesInFlight;
    allocate.pSetLayouts = layouts.data();
    Check(vkAllocateDescriptorSets(g.device, &allocate, p.depth_sets.data()), "vkAllocateDescriptorSets");
    Check(vkAllocateDescriptorSets(g.device, &allocate, p.surface_sets.data()), "vkAllocateDescriptorSets");
    for (Pass &pass : p.passes) {
        Check(vkAllocateDescriptorSets(g.device, &allocate, pass.sets.data()), "vkAllocateDescriptorSets");
    }
    p.loaded = true;
    LoadLooks();
    kz::Logf(kz::LogLevel::Info, "gfx", "shaderpack: {} passes from {}{}", p.passes.size(), dir.string(),
             p.ray_trace ? ", ray traced" : !ray_traced.empty() ? " (ray tracing off: its plain passes)" : "");
    return true;
}

void MaybeReload() {
    if (p.checks++ % 60 != 0) {
        return;
    }
    if (p.file.empty()) {
        p.file = PackFile();
    }
    std::error_code    error;
    fs::file_time_type stamp = fs::last_write_time(p.file, error);
    if (error) {
        if (p.loaded) {
            DropPack();
        }
        p.stamp = {};
        return;
    }
    if (stamp == p.stamp) {
        if (p.loaded && !p.params.empty() && LooksChanged()) {
            LoadLooks();
        }
        return;
    }
    p.stamp = stamp;
    DropPack();
    LoadPack();
}

void DeferImage(Image &image) {
    if (image.image == VK_NULL_HANDLE) {
        return;
    }
    Image old = image;
    DeferDestroy([old]() mutable { DestroyImage(old); });
    image = {};
}

void EnsureTargets(uint32_t width, uint32_t height) {
    if (width == p.width && height == p.height && p.used == p.made_used) {
        return;
    }
    for (auto &pair : p.buffers) {
        DeferImage(pair[0]);
        DeferImage(pair[1]);
    }
    DeferImage(p.depth_gl);
    DeferImage(p.output);
    DeferImage(p.albedo);
    DeferImage(p.surface_normal);
    DeferImage(p.frame);
    DeferImage(p.lit);
    DeferImage(p.water_normal);
    DeferImage(p.depth_water);
    const VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    for (uint32_t i = 0; i < kColortexCount; i++) {
        if (p.used & (1u << i)) {
            const uint32_t by = std::max(p.scale[i], 1u), w = std::max(width / by, 1u), h = std::max(height / by, 1u);
            p.buffers[i][0] = CreateImage(w, h, 1, kBufferFormat, usage);
            p.buffers[i][1] = CreateImage(w, h, 1, kBufferFormat, usage);
        }
        p.current[i] = 0;
    }
    p.depth_gl = CreateImage(width, height, 1, VK_FORMAT_R32_SFLOAT,
                             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    p.depth_water = CreateImage(width, height, 1, VK_FORMAT_R32_SFLOAT,
                                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    p.water_normal = CreateImage(width, height, 1, kBufferFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    p.output = CreateImage(width, height, 1, kColorFormat,
                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                               VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    p.albedo = CreateImage(width, height, 1, kBufferFormat,
                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    p.surface_normal = CreateImage(width, height, 1, kBufferFormat,
                                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    p.lit = CreateImage(width, height, 1, kBufferFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    p.frame = CreateImage(width, height, 1, kColorFormat, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    p.width = width;
    p.height = height;
    p.made_used = p.used;
}

// The light and fog the game draws this scene under, from its first lit mesh (the ground) and first fogged one.
void NoteGameLight(Uniforms &u) {
    for (const SceneMesh &mesh : scene) {
        const MeshConstants &c = *mesh.constants;
        const uint32_t       count = std::min(c.light_count, 4u);
        if (u.dc_key[3] == 0.0f && (c.flags & kMeshLit) != 0 && count > 0) {
            uint32_t best = 0;
            float    most = -1.0f;
            for (uint32_t i = 0; i < count; i++) {
                const float power = c.light_color[i][0] + c.light_color[i][1] + c.light_color[i][2];
                if (power > most) {
                    most = power;
                    best = i;
                }
            }
            for (int k = 0; k < 3; k++) {
                u.dc_key[k] = c.light_color[best][k];
                u.dc_ambient[k] = c.ambient[k];
                for (uint32_t i = 0; i < count; i++) {
                    u.dc_ambient[k] += i == best ? 0.0f : 0.35f * c.light_color[i][k];
                }
            }
            u.dc_key[3] = u.dc_ambient[3] = 1.0f;
        }
        if (u.dc_fog_color[3] == 0.0f && mesh.state->fog && c.fog[1] != 0.0f) {
            for (int k = 0; k < 3; k++) {
                u.dc_fog_color[k] = mesh.state->fog_color[k] / 255.0f;
            }
            std::memcpy(u.dc_fog, c.fog, sizeof(u.dc_fog));
            u.dc_fog_color[3] = 1.0f;
        }
        if (u.dc_key[3] + u.dc_fog_color[3] == 2.0f) {
            break;
        }
    }
}

void UpdateUniforms(Uniforms &u) {
    std::memset(&u, 0, sizeof(u));
    auto  now = std::chrono::steady_clock::now();
    float since = std::chrono::duration<float>(now - p.start).count();
    u.frameTime = std::chrono::duration<float>(now - p.last).count();
    p.last = now;
    u.frameTimeCounter = std::fmod(since, 3600.0f);
    u.frameCounter = p.frame_counter = (p.frame_counter + 1) % 720720;
    u.viewWidth = static_cast<float>(p.width);
    u.viewHeight = static_cast<float>(p.height);
    u.aspectRatio = u.viewWidth / u.viewHeight;
    FillCamera(u);
    // Minecraft's sky from the game's clock: worldTime 0 is 6:00, the sun rises in +x and peaks at 12:00.
    // Underground (hour < 0) keeps a fixed noon. shortcut: no sunPathRotation tilt and clear weather.
    float hour = p.hour < 0.0f ? 12.0f : p.hour;
    u.worldTime = static_cast<int32_t>(std::fmod((hour + 18.0f) * 1000.0f, 24000.0f));
    float day = std::fmod(u.worldTime / 24000.0f + 0.75f, 1.0f); // Minecraft's celestial angle, before its easing
    float celestial = day + (1.0f - (std::cos(day * 3.14159265f) + 1.0f) * 0.5f - day) / 3.0f;
    float turn = celestial * 6.2831853f;
    // Minecraft's Y(-90) Z(sunPathRotation) X(angle) rotations of straight up, as Iris hands packs the sun.
    float tilt = p.sun_path * 3.14159265f / 180.0f;
    float sx = -std::sin(turn), sy = std::cos(turn) * std::cos(tilt), sz = -std::cos(turn) * std::sin(tilt);
    if (p.sun_game) {
        // The game's own arc (SunFrame turns about an axis leant half a radian): up in +x at 6:00, the moon twelve
        // hours behind.
        turn = (hour - 6.0f) / 12.0f * 3.14159265f;
        sx = std::cos(turn), sy = std::sin(turn) * std::cos(0.5f), sz = std::sin(turn) * std::sin(0.5f);
    }
    TransformDirection(u.sunPosition, u.gbufferModelView, sx, sy, sz, 100.0f);
    TransformDirection(u.moonPosition, u.gbufferModelView, -sx, -sy, -sz, 100.0f);
    TransformDirection(u.upPosition, u.gbufferModelView, 0.0f, 1.0f, 0.0f, 100.0f);
    u.sunAngle = celestial < 0.75f ? celestial + 0.25f : celestial - 0.75f;
    u.shadowAngle = u.sunAngle > 0.5f ? u.sunAngle - 0.5f : u.sunAngle;
    std::memcpy(u.shadowLightPosition, u.sunAngle <= 0.5f ? u.sunPosition : u.moonPosition, sizeof(u.sunPosition));
    {
        const bool moon = p.sun_game ? sy < 0.0f : u.sunAngle > 0.5f;
        if (p.sun_game) {
            std::memcpy(u.shadowLightPosition, moon ? u.moonPosition : u.sunPosition, sizeof(u.sunPosition));
        }
        float l[3] = {moon ? -sx : sx, moon ? -sy : sy, moon ? -sz : sz};
        if (p.sun_game) {
            l[1] = std::max(l[1], 0.16f); // at the horizon shadows would run for ever; the pack fades its light there
        }
        const float n = std::sqrt(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]);
        for (int k = 0; k < 3; k++) {
            u.dc_sun[k] = l[k] / n;
        }
        u.dc_sun[3] = moon ? 1.0f : 0.0f;
    }
    u.dc_weather[0] = place.overcast, u.dc_weather[1] = place.rain, u.dc_weather[2] = place.snow, u.dc_weather[3] = place.sand;
    NoteGameLight(u);
    EaseLook(u.frameTime);
    std::memcpy(u.dc_p, p.eased.data(), std::min(sizeof(u.dc_p), p.eased.size() * sizeof(p.eased[0])));
    u.skyColor[0] = 0.5f, u.skyColor[1] = 0.7f, u.skyColor[2] = 1.0f;
    u.fogColor[0] = 0.6f, u.fogColor[1] = 0.7f, u.fogColor[2] = 0.8f;
    u.screenBrightness = 1.0f;
    // shortcut: no GPU readback of the centre depth yet; depth-of-field packs focus at mid range.
    u.centerDepthSmooth = 0.5f;
    // Packs read sky light 0 as "underground" (Solas caveFactor): dungeons and interiors. Block light stays full.
    u.eyeBrightness[0] = u.eyeBrightnessSmooth[0] = 240;
    u.eyeBrightness[1] = u.eyeBrightnessSmooth[1] = p.hour < 0.0f ? 0 : 240;
    if (p.shadow_on) {
        // Iris's shadow camera: 100 blocks out towards the light, looking back at the player, with an
        // orthographic box shadowDistance blocks across each way and 0.05 to 256 deep.
        double l[3] = {u.dc_sun[0], u.dc_sun[1], u.dc_sun[2]};
        double fwd[3] = {-l[0], -l[1], -l[2]};
        double up[3] = {0.0, 1.0, 0.0};
        if (std::fabs(fwd[1]) > 0.99) {
            up[1] = 0.0, up[2] = 1.0;
        }
        double r[3] = {fwd[1] * up[2] - fwd[2] * up[1], fwd[2] * up[0] - fwd[0] * up[2], fwd[0] * up[1] - fwd[1] * up[0]};
        double rn = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
        for (double &v : r) {
            v /= rn;
        }
        double uu[3] = {r[1] * fwd[2] - r[2] * fwd[1], r[2] * fwd[0] - r[0] * fwd[2], r[0] * fwd[1] - r[1] * fwd[0]};
        double eye[3] = {l[0] * 100.0, l[1] * 100.0, l[2] * 100.0};
        auto   dot = [](const double *a, const double *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        double view[16] = {r[0], uu[0], -fwd[0], 0.0, r[1], uu[1], -fwd[1], 0.0, r[2], uu[2], -fwd[2], 0.0,
                           -dot(r, eye), -dot(uu, eye), dot(fwd, eye), 1.0};
        const double n = 0.05, f = 256.0, h = p.shadow_distance;
        if (p.sun_game) {
            // The box moves by whole texels (of its sharp middle) over the world, so edges stand still as the camera moves.
            const double texel = 2.0 * h / p.shadow_size * std::min(1.0, 25.6 / h);
            const double at[3] = {u.cameraPosition[0], u.cameraPosition[1], u.cameraPosition[2]};
            view[12] += std::fmod(dot(r, at), texel);
            view[13] += std::fmod(dot(uu, at), texel);
        }
        double ortho[16] = {1.0 / h, 0, 0, 0, 0, 1.0 / h, 0, 0, 0, 0, -2.0 / (f - n), 0, 0, 0, -(f + n) / (f - n), 1.0};
        for (int i = 0; i < 16; i++) {
            u.shadowModelView[i] = static_cast<float>(view[i]);
            u.shadowProjection[i] = static_cast<float>(ortho[i]);
        }
        Invert(u.shadowModelViewInverse, u.shadowModelView);
        Invert(u.shadowProjectionInverse, u.shadowProjection);
        Multiply(p.clip_to_shadow, ortho, view);
        Multiply(p.clip_to_shadow, p.clip_to_shadow, p.clip_to_world);
    } else {
        Identity(u.shadowModelView);
        Identity(u.shadowModelViewInverse);
        // No shadow map: every lookup lands mid-map at depth 0.5, in front of the dummy's 1.0, so nothing is shadowed.
        std::memset(u.shadowProjection, 0, sizeof(u.shadowProjection));
        u.shadowProjection[15] = 1.0f;
        Identity(u.shadowProjectionInverse);
    }
    if (u.frameCounter == 1) {
        std::memcpy(p.previous_view, u.gbufferModelView, sizeof(p.previous_view));
        std::memcpy(p.previous_projection, u.gbufferProjection, sizeof(p.previous_projection));
        std::memcpy(p.previous_camera, u.cameraPosition, sizeof(p.previous_camera));
    }
    std::memcpy(u.gbufferPreviousModelView, p.previous_view, sizeof(p.previous_view));
    std::memcpy(u.gbufferPreviousProjection, p.previous_projection, sizeof(p.previous_projection));
    std::memcpy(u.previousCameraPosition, p.previous_camera, sizeof(p.previous_camera));
    std::memcpy(p.previous_view, u.gbufferModelView, sizeof(p.previous_view));
    std::memcpy(p.previous_projection, u.gbufferProjection, sizeof(p.previous_projection));
    std::memcpy(p.previous_camera, u.cameraPosition, sizeof(p.previous_camera));
}

// writing: colortex the pass draws into in place, bound as the dummy instead (an image cannot be both);
// surfaces: the surface pass, which draws into the albedo and normal images.
void WriteSet(VkDescriptorSet set, uint32_t slot, VkImageView raw_depth, uint32_t writing = 0, bool surfaces = false) {
    std::array<VkDescriptorImageInfo, kBindingEnd>   images = {};
    std::array<VkWriteDescriptorSet, kBindingEnd>    writes = {};
    VkDescriptorBufferInfo                           ubo = {p.ubo[slot].buffer, 0, sizeof(Uniforms)};
    auto image = [&](uint32_t binding, VkImageView view, VkSampler sampler, VkImageLayout layout) {
        images[binding] = {sampler, view, layout};
    };
    for (uint32_t i = 0; i < kColortexCount; i++) {
        if ((p.used & (1u << i)) && !(writing & (1u << i))) {
            image(kBindingColortex + i, p.buffers[i][p.current[i]].view, p.linear, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        } else {
            image(kBindingColortex + i, p.dummy.view, p.nearest, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
    }
    for (uint32_t i = 0; i < 3; i++) {
        image(kBindingDepthtex + i, (i == 0 && p.water_drawn ? p.depth_water : p.depth_gl).view, p.nearest,
              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    for (uint32_t i = 0; i < 4; i++) {
        image(kBindingShadow + i, p.dummy.view, p.nearest, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    if (p.shadow_on) {
        // shadowtex0 and 1 alike (no translucent casters); shadowcolor stays white.
        for (uint32_t i = 0; i < 2; i++) {
            image(kBindingShadow + i, p.shadow.view, p.nearest, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
        }
    }
    image(kBindingNoise, p.noise.view, p.repeat, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    for (uint32_t i = kBindingCustom; i < kBindingCount; i++) {
        image(i, p.dummy.view, p.nearest, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    for (const Pack::PackTexture &texture : p.textures) {
        if (texture.image.image != VK_NULL_HANDLE) {
            image(texture.binding, texture.image.view, p.repeat, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
    }
    image(kBindingDummy, p.dummy.view, p.nearest, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    image(kBindingRawDepth, raw_depth, p.nearest, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    image(kBindingAlbedo, (surfaces ? p.dummy : p.albedo).view, p.nearest, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    image(kBindingSurfaceNormal, (surfaces ? p.dummy : p.water_drawn ? p.water_normal : p.surface_normal).view, p.nearest,
          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    image(kBindingFrame, p.frame.view, p.nearest, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    image(kBindingLit, (surfaces ? p.dummy : p.lit).view, p.nearest, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const bool sea = p.water_seen && !surfaces;
    image(kBindingWater, (sea ? p.water_normal : p.black).view, p.nearest, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    image(kBindingWaterDepth, (sea ? p.depth_water : p.depth_gl).view, p.nearest, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    VkDescriptorBufferInfo draws = {p.surface_draws[slot].buffer, 0, VK_WHOLE_SIZE};
    for (uint32_t i = 0; i < kBindingEnd; i++) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = set;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        if (i == 0) {
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            writes[i].pBufferInfo = &ubo;
        } else if (i == kBindingSurfaceDraws) {
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[i].pBufferInfo = &draws;
        } else {
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[i].pImageInfo = &images[i];
        }
    }
    VkAccelerationStructureKHR                   scene_as = RayTraceScene();
    VkWriteDescriptorSetAccelerationStructureKHR scene_write = {};
    if (g.ray_query && scene_as != VK_NULL_HANDLE) {
        scene_write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
        scene_write.accelerationStructureCount = 1;
        scene_write.pAccelerationStructures = &scene_as;
        VkWriteDescriptorSet &w = writes[kBindingScene];
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.pNext = &scene_write;
        w.dstSet = set;
        w.dstBinding = kBindingScene;
        w.descriptorCount = 1;
        w.pImageInfo = nullptr;
        w.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    } else {
        writes[kBindingScene] = writes[kBindingDummy]; // nothing to write there: the dummy twice
    }
    vkUpdateDescriptorSets(g.device, kBindingEnd, writes.data(), 0, nullptr);
}

// A pack texture's image, from the pixels LoadPack read.
void UploadPackTexture(VkCommandBuffer cmd, Pack::PackTexture &texture) {
    const auto width = static_cast<uint32_t>(texture.width), height = static_cast<uint32_t>(texture.height);
    texture.image = CreateImage(width, height, 1, kColorFormat, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    Buffer staging = CreateBuffer(texture.pixels.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    std::memcpy(staging.memory.mapped, texture.pixels.data(), texture.pixels.size());
    Transition(cmd, texture.image, TransferDst());
    VkBufferImageCopy copy = {};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {width, height, 1};
    vkCmdCopyBufferToImage(cmd, staging.buffer, texture.image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    ToRest(cmd, texture.image);
    DeferDestroy([staging]() mutable { DestroyBuffer(staging); });
    texture.pixels.clear();
}

void Draw(VkCommandBuffer cmd, VkPipeline pipeline, VkDescriptorSet set, const std::vector<Image *> &targets,
          bool points = false) {
    const ImageState attachment = {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                   VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    std::array<VkRenderingAttachmentInfo, kMaxTargets> attachments = {};
    for (size_t i = 0; i < targets.size(); i++) {
        Transition(cmd, *targets[i], attachment);
        attachments[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        attachments[i].imageView = targets[i]->view;
        attachments[i].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachments[i].loadOp = points ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    VkRenderingInfo rendering = {};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    const uint32_t width = targets[0]->width, height = targets[0]->height;
    rendering.renderArea = {{0, 0}, {width, height}};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = static_cast<uint32_t>(targets.size());
    rendering.pColorAttachments = attachments.data();
    vkCmdBeginRendering(cmd, &rendering);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout, 0, 1, &set, 0, nullptr);
    VkViewport viewport = {0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
    VkRect2D   scissor = {{0, 0}, {width, height}};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdDraw(cmd, points ? p.width * p.height : 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
    for (Image *target : targets) {
        ToRest(cmd, *target);
    }
}


// Marks the end of a pass; null starts the frame (and takes in the slot's last one).
void TimePass(VkCommandBuffer cmd, const char *name) {
    static const bool on = std::getenv("KZ_SHADERPACK_TIMES") != nullptr;
    if (!on) {
        return;
    }
    const uint32_t first = g.frame_slot * kTimeQueries;
    auto          &names = times.names[g.frame_slot];
    if (times.pool == VK_NULL_HANDLE) {
        VkQueryPoolCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        info.queryType = VK_QUERY_TYPE_TIMESTAMP;
        info.queryCount = kTimeQueries * kFramesInFlight;
        Check(vkCreateQueryPool(g.device, &info, nullptr, &times.pool), "vkCreateQueryPool");
    }
    if (name == nullptr) {
        std::vector<uint64_t> at(names.size() + 1);
        if (!names.empty() && vkGetQueryPoolResults(g.device, times.pool, first, static_cast<uint32_t>(at.size()), at.size() * 8,
                                                    at.data(), 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            for (size_t i = 0; i < names.size(); i++) {
                const double ms = static_cast<double>(at[i + 1] - at[i]) * g.properties.limits.timestampPeriod * 1e-6;
                auto         sum = std::ranges::find(times.sums, names[i], &std::pair<std::string, double>::first);
                if (sum == times.sums.end()) {
                    times.sums.emplace_back(names[i], ms);
                } else {
                    sum->second += ms;
                }
            }
            if (++times.frames == 240) {
                std::string line;
                double      all = 0.0;
                for (const auto &[what, sum] : times.sums) {
                    line += std::format(" {} {:.3f}", what, sum / times.frames);
                    all += sum / times.frames;
                }
                kz::Logf(kz::LogLevel::Info, "gfx", "shaderpack times: all {:.3f} ms:{}", all, line);
                times.sums.clear();
                times.frames = 0;
            }
        }
        names.clear();
        vkCmdResetQueryPool(cmd, times.pool, first, kTimeQueries);
        vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, times.pool, first);
        return;
    }
    if (names.size() + 1 < kTimeQueries) {
        names.emplace_back(name);
        vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, times.pool, first + static_cast<uint32_t>(names.size()));
    }
}

} // namespace

void ShaderPackNoteCamera(const MeshTransform &transform, uint64_t serial) {
    // The first perspective mesh of each recorded tick is the scene's camera; menus' own 3D comes later.
    if (transform.projection[11] != 1.0f || serial == camera_serial) {
        return;
    }
    std::lock_guard lock(camera_mutex);
    camera_serial = serial;
    camera = transform;
    have_camera = true;
    // A new tick: the last one's torches are whole.
    lights.swap(lights_recording);
    lights_recording.clear();
    panes.swap(panes_recording);
    panes_recording.clear();
}

Image *ShaderPackApply(VkCommandBuffer cmd, Image &source) {
    MaybeReload();
    p.shown = nullptr;
    if (!p.loaded || p.passes.empty() || source.pack_applied || (p.world_only && !at_point)) {
        return &source;
    }
    ResolveLook();
    if (p.off) {
        return &source;
    }
    Image          &depth = &source == &g.display_color ? g.display_depth : g.main_depth;
    const uint32_t  slot = g.frame_slot;
    EnsureTargets(source.width, source.height);
    for (Pack::PackTexture &texture : p.textures) {
        if (!texture.pixels.empty()) {
            UploadPackTexture(cmd, texture);
        }
    }
    p.shadow_on = p.shadow_size != 0 && !scene.empty() && (!p.sun_game || (p.hour >= 0.0f && ParamNow("shadow_taps", 1.0f) > 0.0f));
    game_shadows = p.sun_game && p.shadow_on ? 0.0f : 1.0f;
    p.water_drawn = p.water_seen = false;
    bool water_pass = false;
    for (const Pass &pass : p.passes) {
        water_pass |= pass.water;
    }
    water_pass &= !water.empty();
    UpdateUniforms(*reinterpret_cast<Uniforms *>(p.ubo[slot].memory.mapped));
    if (const float size = ParamNow("shadow_size", 0.0f); size >= 256.0f) {
        p.shadow_size = static_cast<uint32_t>(std::min(size, 8192.0f));
    }
    TimePass(cmd, nullptr);
    if (p.shadow_on) {
        DrawShadows(cmd);
        TimePass(cmd, "shadow-map");
    }
    if (p.ray_trace) {
        // With no scene (menus), or a look that traces nothing, an empty world: rays all miss.
        RayTraceBuild(cmd, ParamNow("rays", 1.0f) > 0.0f ? scene : std::span<const SceneMesh>(), p.clip_to_world);
        TimePass(cmd, "ray-scene");
    }

    // colortex0 starts as the game's frame; the other buffers start cleared.
    Image &first = p.buffers[0][p.current[0]];
    Transition(cmd, source, TransferSrc());
    Transition(cmd, first, TransferDst());
    VkImageBlit region = {};
    region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.srcOffsets[1] = region.dstOffsets[1] = {static_cast<int32_t>(p.width), static_cast<int32_t>(p.height), 1};
    vkCmdBlitImage(cmd, source.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, first.image,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_NEAREST);
    // gtexture for gbuffers passes: the frame in display colour, as a texture is (packs linearize it themselves);
    // the surface pass then takes the game's lighting out of it. The frame keeps it.
    for (Image *copy : {&p.albedo, &p.frame}) {
        Transition(cmd, *copy, TransferDst());
        vkCmdBlitImage(cmd, source.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, copy->image,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_NEAREST);
        ToRest(cmd, *copy);
    }
    ToRest(cmd, source);
    ToRest(cmd, first);
    for (uint32_t i = 1; i < kColortexCount; i++) {
        if (!(p.used & (1u << i))) {
            continue;
        }
        Image &buffer = p.buffers[i][p.current[i]];
        if ((p.keep & (1u << i)) && buffer.state.layout != VK_IMAGE_LAYOUT_UNDEFINED) {
            continue; // a new kept buffer is still cleared once
        }
        Transition(cmd, buffer, TransferDst());
        VkClearColorValue       colour = {{p.clear[i][0], p.clear[i][1], p.clear[i][2], p.clear[i][3]}};
        VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cmd, buffer.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &colour, 1, &range);
        ToRest(cmd, buffer);
    }

    // depthtex: the frame's depth in OpenGL's direction.
    VkImageViewCreateInfo view_info = {};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = depth.image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = depth.format;
    view_info.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    VkImageView raw_depth = VK_NULL_HANDLE;
    Check(vkCreateImageView(g.device, &view_info, nullptr, &raw_depth), "vkCreateImageView");
    DeferDestroy([raw_depth] { vkDestroyImageView(g.device, raw_depth, nullptr); });
    Transition(cmd, depth, {VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    EnsureSurfaceDraws(slot);
    WriteSet(p.depth_sets[slot], slot, raw_depth);
    Draw(cmd, p.depth_pipeline, p.depth_sets[slot], {&p.depth_gl});
    DrawSurfaces(cmd, slot, raw_depth);
    if (water_pass || (p.sun_game && !water.empty())) {
        DrawWater(cmd, slot);
        p.water_seen = true;
    }
    ToRest(cmd, depth);
    TimePass(cmd, "surfaces");

    // Each pass reads every buffer as it stands and writes its targets' other halves, which then flip.
    Image *shown = nullptr;
    for (Pass &pass : p.passes) {
        if (pass.when >= 0 && static_cast<size_t>(pass.when) < p.eased.size() && p.eased[pass.when][0] <= 0.0f) {
            continue;
        }
        if (pass.water) {
            if (!water_pass) {
                continue; // no water in sight
            }
            p.water_drawn = true;
        }
        if (pass.points) {
            uint32_t             writing = 0;
            std::vector<Image *> targets;
            for (uint32_t target : pass.targets) {
                writing |= 1u << target;
                targets.push_back(&p.buffers[target][p.current[target]]);
            }
            WriteSet(pass.sets[slot], slot, raw_depth, writing);
            Draw(cmd, pass.pipeline, pass.sets[slot], targets, true);
            continue;
        }
        WriteSet(pass.sets[slot], slot, raw_depth);
        std::vector<Image *> targets;
        if (pass.final) {
            targets.push_back(&p.output);
        } else {
            for (uint32_t target : pass.targets) {
                targets.push_back(&p.buffers[target][p.current[target] ^ 1]);
            }
        }
        Draw(cmd, pass.pipeline, pass.sets[slot], targets);
        TimePass(cmd, pass.name.c_str());
        if (pass.final) {
            shown = p.shown = &p.output;
            break;
        }
        for (uint32_t target : pass.targets) {
            p.current[target] ^= 1;
        }
    }
    if (p.shadow_on) {
        ToRest(cmd, p.shadow);
    }
    p.water_drawn = false;
    // Without a final pass the frame is colortex0 as the composites left it.
    return shown ? shown : &p.buffers[0][p.current[0]];
}

Image *ShaderPackShown() { return p.shown; }

void ExecutePackPoint(float hour, const ShaderPackPlace &where, std::span<const SceneMesh> meshes,
                      std::span<const SceneMesh> water_meshes) {
    if (g.target != kMainTarget || !ShaderPackActive()) {
        return;
    }
    // Testing: KZ_SHADERPACK_HOUR pins the clock outdoors.
    static const char *pinned = std::getenv("KZ_SHADERPACK_HOUR");
    p.hour = (pinned && *pinned && hour >= 0.0f) ? std::strtof(pinned, nullptr) : hour;
    place = where;
    EndRendering();
    VkCommandBuffer cmd = DrawCommands();
    Image          &main = MainColorTarget();
    at_point = true;
    scene = meshes;
    water = water_meshes;
    Image          *out = ShaderPackApply(cmd, main);
    scene = water = {};
    at_point = false;
    if (out != &main) {
        Transition(cmd, *out, TransferSrc());
        Transition(cmd, main, TransferDst());
        VkImageBlit region = {};
        region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.srcOffsets[1] = region.dstOffsets[1] = {static_cast<int32_t>(main.width), static_cast<int32_t>(main.height), 1};
        vkCmdBlitImage(cmd, out->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, main.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       1, &region, VK_FILTER_NEAREST);
        ToRest(cmd, *out);
        ToRest(cmd, main);
    }
    main.pack_applied = true;
    p.shown = nullptr; // the HUD is still to come: readbacks take the main image itself
    // The pack bound its own pipeline, set and viewport; the game's draws resume from a clean slate.
    ResetDrawState();
}

bool ShaderPackActive() {
    MaybeReload();
    if (!p.loaded || p.passes.empty()) {
        game_shadows = 1.0f;
        pack_on = false;
        return false;
    }
    ResolveLook();
    if (p.off) {
        game_shadows = 1.0f;
    }
    pack_on = !p.off;
    return !p.off;
}

bool ShaderPackDrawsWater() { return std::ranges::any_of(p.passes, &Pass::water); }

bool SceneMeshCutout(const SceneMesh &mesh) {
    if (mesh.state == nullptr || !(mesh.state->alpha_test || mesh.state->blend) || mesh.binding.texture == kNullTexture) {
        return false;
    }
    const Texture *texture = LookupTexture(mesh.binding.texture);
    return texture != nullptr && (texture->opaque_alpha_mips & 1u) == 0;
}

void ShaderPackCamera(const MeshTransform &transform) {
    std::lock_guard lock(camera_mutex);
    camera = transform;
    have_camera = true;
}

void ShaderPackShutdown() {
    if (!p.shared) {
        return;
    }
    for (Pass &pass : p.passes) {
        vkDestroyPipeline(g.device, pass.pipeline, nullptr);
    }
    if (p.pool != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(g.device, p.pool, nullptr);
    }
    for (auto &pair : p.buffers) {
        DestroyImage(pair[0]);
        DestroyImage(pair[1]);
    }
    for (Image *image : {&p.depth_gl, &p.output, &p.albedo, &p.shadow, &p.surface_normal, &p.frame, &p.lit, &p.water_normal,
                         &p.depth_water, &p.dummy, &p.black, &p.noise}) {
        DestroyImage(*image);
    }
    for (Pack::PackTexture &texture : p.textures) {
        DestroyImage(texture.image);
    }
    for (Buffer &ubo : p.ubo) {
        DestroyBuffer(ubo);
    }
    for (Buffer &draws : p.surface_draws) {
        DestroyBuffer(draws);
    }
    vkDestroyPipeline(g.device, p.depth_pipeline, nullptr);
    vkDestroyPipeline(g.device, p.shadow_pipeline, nullptr);
    if (p.cutout_pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(g.device, p.cutout_pipeline, nullptr);
    }
    if (times.pool != VK_NULL_HANDLE) {
        vkDestroyQueryPool(g.device, times.pool, nullptr);
        times = {};
    }
    vkDestroyPipeline(g.device, p.surface_pipeline, nullptr);
    vkDestroyPipeline(g.device, p.water_pipeline, nullptr);
    vkDestroyPipelineLayout(g.device, p.shadow_layout, nullptr);
    for (VkSampler sampler : {p.linear, p.nearest, p.repeat}) {
        vkDestroySampler(g.device, sampler, nullptr);
    }
    vkDestroyPipelineLayout(g.device, p.layout, nullptr);
    vkDestroyDescriptorSetLayout(g.device, p.set_layout, nullptr);
    RayTraceShutdown();
    p = Pack{};
}

} // namespace gfx::detail

namespace gfx {

void SetShaderPackLook(const std::string &style, const std::string &quality) {
    std::lock_guard lock(detail::look_mutex);
    detail::want_style = style;
    detail::want_quality = quality;
    detail::look_serial++;
}

std::vector<std::string> ShaderPackStyles() {
    std::lock_guard lock(detail::look_mutex);
    return detail::style_names;
}

std::vector<std::string> ShaderPackQualities() {
    std::lock_guard lock(detail::look_mutex);
    return detail::quality_names;
}

bool ShaderPackTweak(const std::string &name, const std::vector<float> &values) {
    std::lock_guard lock(detail::look_mutex);
    if (std::ranges::find(detail::param_names, name) == detail::param_names.end()) {
        return false;
    }
    std::erase_if(detail::tweaks, [&](const auto &tweak) { return tweak.first == name; });
    if (!values.empty()) {
        detail::tweaks.emplace_back(name, values);
    }
    detail::look_serial++;
    return true;
}

float ShaderPackGameShadows() { return detail::game_shadows; }

bool ShaderPackOn() { return detail::pack_on; }

void ShaderPackLight(const float world[3], float strength, float r, float g, float b, const float *facing) {
    std::lock_guard lock(detail::camera_mutex);
    if (detail::lights_recording.size() < 256) { // a tick without 3D never hands them on
        detail::lights_recording.push_back({{world[0], world[1], world[2]}, strength, {r, g, b}, facing != nullptr ? 10.0f + std::atan2(facing[0], facing[2]) : 0.0f});
    }
}

void ShaderPackHero(const float world[3]) {
    std::lock_guard lock(detail::camera_mutex);
    if (detail::lights_recording.size() < 256) {
        detail::lights_recording.push_back({{world[0], world[1], world[2]}, 1.0f, {1.0f, 1.0f, 1.0f}, 5.0f});
    }
}

void ShaderPackWindow(const ShaderPackPane &pane) {
    std::lock_guard lock(detail::camera_mutex);
    if (detail::panes_recording.size() < 64) {
        detail::panes_recording.push_back(pane);
    }
}

void ShaderPackPoint(float hour, const ShaderPackPlace &place) {
    if (detail::RecordingCalls()) {
        detail::RecordEntry(detail::PackPointEntry{hour, place});
        return;
    }
    detail::RunOnRenderThread([hour, place] {
        if (detail::g.in_frame) {
            detail::ExecutePackPoint(hour, place);
        }
    });
}

} // namespace gfx
