// Modern Sky mod: the towns' sky as one smooth dome, in place of the game's painted sky models.
//
// The game's town sky (gedit/eNN/eNNs01-s04: one model per time of day) is a 16-sided band 2800 out whose
// texture repeats four times round (a seam every 90 degrees), a lid whose cloud texture is stretched and covers
// only part of the sky overhead (pale one way, the bare background blue the other), and a ring of cloud cards
// whose texture jumps at their edges. Fine at 480p, poor at today's resolutions. This draws instead, each frame,
// a dome around the camera coloured from the game's own colours for the hour: the town's background colour
// (what showed behind the band and overhead), by day a little paler toward the horizon, and over that
// the game's own horizon band (the morning white, the evening orange...) read from the band's texture and
// averaged all the way round, so it keeps its colours and loses its seams; a soft glow round the sun and stars at
// night. The game's sun and moon still draw on it; the Weather mod's clouds, Distant Hills' far land and the town
// come after. KZ_MODERN_SKY=0 gives the game's sky back.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "data/data_read.hpp"
#include "editground.hpp"
#include "editloop.hpp"
#include "frame.hpp"
#include "gfx/gfx.hpp"
#include "mglib.hpp"
#include "platform/png_image.hpp"
#include "render/draw3d.hpp"

namespace dc::game {

namespace {

constexpr float kRadius = 700.0f; // the dome round the camera (Weather's clouds 800, Distant Hills' land 600 draw over it)
constexpr int   kRings = 40;      // horizon to top (plus kBelow under the horizon)
constexpr int   kBelow = 6;
constexpr int   kSegments = 128;
constexpr int   kStars = 900;

float Smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

std::uint8_t Byte(float v) {
    return static_cast<std::uint8_t>(std::clamp(v, 0.0f, 255.0f) + 0.5f);
}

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

bool On(int town) {
    static const bool off = [] {
        const char *v = std::getenv("KZ_MODERN_SKY");
        return v != nullptr && v[0] == '0';
    }();
    return !off && town >= TOWN_NORUNE && town <= TOWN_MUSKA_LACKA; // Yellow Drops keeps its moon sky
}

// Where the game's sun (or the moon) stands, the frame EdDrawSky draws, as a unit direction from `cam`.
bool SunDirection(const float cam[3], float dir[3]) {
    CFrame *frame = SunFrame[std::clamp(static_cast<int>(NowTime / 3.0f), 0, 3)];
    if (frame == nullptr) {
        return false;
    }
    sceVu0FVECTOR at, origin = {0.0f, 0.0f, 0.0f, 1.0f};
    frame->GetWorldPosition(at, origin);
    float len = 0.0f;
    for (int c = 0; c < 3; c++) {
        dir[c] = at[c] - cam[c];
        len += dir[c] * dir[c];
    }
    len = std::sqrt(len);
    if (len < 1e-3f) {
        return false;
    }
    for (int c = 0; c < 3; c++) {
        dir[c] /= len;
    }
    return true;
}

void Vert(std::vector<gfx::Vertex3D> &v, const float p[3], const float rgb[3], float a) {
    gfx::Vertex3D x{};
    for (int c = 0; c < 3; c++) {
        x.position[c] = p[c];
        x.color[c] = Byte(rgb[c]);
    }
    x.normal[1] = 1.0f;
    x.color[3] = Byte(a);
    v.push_back(x);
}

void Draw(const std::vector<gfx::Vertex3D> &v, const std::vector<std::uint32_t> &i, bool added) {
    if (i.empty()) {
        return;
    }
    const float        model[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    gfx::MeshConstants constants{};
    gfx::MeshTransform transform{};
    render::Draw3DSceneConstants(constants, mgRenderInfo, model, &transform);
    constants.flags = gfx::kMeshVertexColor;
    for (int d = 0; d < 4; d++) {
        constants.diffuse[d] = constants.ambient_material[d] = 1.0f;
    }
    gfx::DrawState state = render::Draw3DState(mgRenderInfo, false);
    state.blend = true;
    state.alpha.a = 0; // (Cs - Cd) * As + Cd, vertex alpha 128 opaque; added: Cs * As + Cd
    state.alpha.b = added ? 2 : 1;
    state.alpha.c = 0;
    state.alpha.d = 1;
    state.depth_test = gfx::DepthTest::Always;
    state.depth_write = false;
    state.alpha_test = false;
    state.cull = gfx::CullMode::None;
    gfx::TextureBinding binding{};
    binding.texture = gfx::kNullTexture;
    gfx::DrawMeshImmediate(v, i, constants, binding, state, &transform);
}

// One time of day's sky model (gedit/eNN/mds/eNNs0K_0.mds), its textures averaged all the way round. The band
// ("sky*__c") row by row: the colour it lays over the sky from the horizon (row 0) up to `top` (radians above the
// horizon). Its other parts (the cloud lid and the ring of cloud cards) each as one colour over the heights they
// span (`washes`): the lid's from its rim up to the top of the sky.
constexpr int   kRows = 64;
constexpr float kBandCover = 3.5f;
constexpr float kWashCover = 1.2f; // the cloud parts' colour only tints: the Weather mod's clouds are the clouds
struct Wash {
    float lo = 0.0f, hi = 0.0f; // radians above the horizon
    float rgba[4] = {};         // r g b premultiplied by alpha (0-255), then alpha (0-1)
};
struct Band {
    bool                         ok = false;
    float                        top = 0.0f;
    std::array<float, kRows * 4> row{}; // as Wash::rgba, per row
    std::vector<Wash>            washes;
};

// `path` (relative to `folder`, may climb with ../) as a data path.
std::string Resolve(std::string folder, std::string path) {
    while (path.starts_with("../")) {
        path.erase(0, 3);
        folder.pop_back();
        folder.erase(folder.find_last_of('/') + 1);
    }
    return folder + path;
}

Band LoadBand(const std::string &mds) {
    Band b;
    // gedit/e01/mds/e01s01_0.mds: the model's export is gedit/e01/mds.pak.assets/e01s01_0.gltf.
    const std::size_t slash = mds.rfind('/'), dot = mds.rfind('.');
    if (slash == std::string::npos || dot == std::string::npos || dot < slash || !mds.substr(0, slash).ends_with("/mds")) {
        return b;
    }
    const std::string         folder = mds.substr(0, slash) + ".pak.assets/";
    const std::string         stem = folder + mds.substr(slash + 1, dot - slash - 1);
    std::vector<std::uint8_t> text, bin;
    if (!dc::data::DataReadReadFile(stem + ".gltf", text)) {
        return b;
    }
    const auto g = nlohmann::json::parse(text.begin(), text.end(), nullptr, false);
    if (g.is_discarded() || !g.contains("buffers") || !dc::data::DataReadReadFile(folder + g["buffers"][0].value("uri", ""), bin)) {
        return b;
    }
    try {
        // A float accessor's n values for element k (the sky exports are plain floats, unstrided).
        auto floats = [&](int accessor, int n, std::size_t k, float *to) {
            const auto       &acc = g["accessors"][accessor];
            const auto       &view = g["bufferViews"][acc["bufferView"].get<int>()];
            const std::size_t at = view.value("byteOffset", std::size_t{0}) + acc.value("byteOffset", std::size_t{0}) + k * n * sizeof(float);
            if (at + n * sizeof(float) > bin.size()) {
                return false;
            }
            std::memcpy(to, bin.data() + at, n * sizeof(float));
            return true;
        };
        for (const auto &node : g.value("nodes", nlohmann::json::array())) {
            const std::string name = node.value("name", "");
            const bool        band = name.starts_with("sky") && name.ends_with("__c");
            if (!node.contains("mesh") || !(band || name.starts_with("sora"))) {
                continue;
            }
            const auto       &prim = g["meshes"][node["mesh"].get<int>()]["primitives"][0];
            const int         texture = g["materials"][prim["material"].get<int>()]["pbrMetallicRoughness"]["baseColorTexture"]["index"];
            const std::string uri = g["images"][g["textures"][texture]["source"].get<int>()].value("uri", "");
            std::vector<std::uint8_t> png, rgba;
            int                       w = 0, h = 0;
            if (uri.empty() || !dc::data::DataReadReadFile(Resolve(folder, uri), png) || !dc::platform::PngDecodeRgba(png, w, h, rgba) || w < 1 ||
                h < kRows) {
                continue;
            }
            // Its vertices placed by the node's matrix (column-major; the parents are plain), as heights above the horizon.
            float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            if (node.contains("matrix")) {
                for (int i = 0; i < 16; i++) {
                    m[i] = node["matrix"][i].get<float>();
                }
            }
            const int         position = prim["attributes"]["POSITION"].get<int>();
            const std::size_t count = g["accessors"][position]["count"].get<std::size_t>();
            float             lo = 2.0f, hi = -2.0f, rim = 0.0f, flat = 0.0f, top = 0.0f;
            std::vector<float> at(count * 3);
            for (std::size_t k = 0; k < count; k++) {
                float p[3];
                if (!floats(position, 3, k, p)) {
                    return b;
                }
                for (int c = 0; c < 3; c++) {
                    at[k * 3 + c] = m[c] * p[0] + m[4 + c] * p[1] + m[8 + c] * p[2] + m[12 + c];
                }
                const float r = std::hypot(at[k * 3], at[k * 3 + 2]), el = std::atan2(at[k * 3 + 1], std::max(r, 1.0f));
                lo = std::min(lo, el);
                hi = std::max(hi, el);
                rim = std::max(rim, r);
                top = std::max(top, at[k * 3 + 1]);
            }
            for (std::size_t k = 0; k + 2 < count; k += 3) { // how level its faces lie: a lid's are, the cards stand up
                const float *p = &at[k * 3];
                const float  e[3] = {p[3] - p[0], p[4] - p[1], p[5] - p[2]}, f[3] = {p[6] - p[0], p[7] - p[1], p[8] - p[2]};
                const float  n[3] = {e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0]};
                const float  len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                flat += len > 1e-3f ? std::fabs(n[1]) / len : 0.0f;
            }
            const bool lid = count >= 3 && flat / static_cast<float>(count / 3) > 0.7f;
            if (band) {
                b.top = std::atan2(top, std::max(rim, 1.0f)); // its top edge seen at its full radius
            }
            double total[4] = {};
            for (int k = 0; k < kRows; k++) {
                double sum[4] = {};
                for (int y = k * h / kRows; y < (k + 1) * h / kRows; y++) {
                    for (int x = 0; x < w; x++) {
                        const std::uint8_t *q = &rgba[(static_cast<std::size_t>(y) * w + x) * 4];
                        const double        a = q[3] / 255.0;
                        sum[0] += q[0] * a;
                        sum[1] += q[1] * a;
                        sum[2] += q[2] * a;
                        sum[3] += a;
                    }
                }
                const double n = static_cast<double>(w) * ((k + 1) * h / kRows - k * h / kRows);
                for (int c = 0; c < 4; c++) {
                    total[c] += sum[c];
                    if (band) {
                        b.row[k * 4 + c] = static_cast<float>(sum[c] / n);
                    }
                }
            }
            if (band) {
                b.ok = true;
            } else if (hi > lo) {
                Wash wash{lo, lid ? 1.5707963f : hi, {}};
                for (int c = 0; c < 4; c++) {
                    wash.rgba[c] = static_cast<float>(total[c] / (static_cast<double>(w) * h));
                }
                b.washes.push_back(wash);
            }
        }
    } catch (const nlohmann::json::exception &) {
    }
    return b;
}

// The four times of day's bands for the town now loaded (reloaded when its sky names change).
const std::array<Band, 4> &Bands() {
    static std::array<Band, 4>       bands;
    static std::array<std::string, 4> names;
    for (int k = 0; k < 4; k++) {
        const std::string name = EditMapInfo->sky_layers[k].name;
        if (name != names[k]) {
            names[k] = name;
            bands[k] = LoadBand(name);
            std::fprintf(stderr, "modern sky: %s band %s, %zu cloud parts\n", name.c_str(), bands[k].ok ? "read" : "not found", bands[k].washes.size());
        }
    }
    return bands;
}

std::vector<std::uint32_t> DomeIndices() {
    std::vector<std::uint32_t> i;
    for (int r = 0; r < kRings + kBelow; r++) {
        for (int s = 0; s < kSegments; s++) {
            const auto a = static_cast<std::uint32_t>(r * (kSegments + 1) + s), b = a + kSegments + 1;
            i.insert(i.end(), {a, a + 1, b + 1, a, b + 1, b});
        }
    }
    return i;
}

// Fixed star directions (above 4 degrees) with a brightness each.
struct Star {
    float dir[3];
    float bright;
    float twinkle;
};

const std::vector<Star> &Stars() {
    static const std::vector<Star> stars = [] {
        std::vector<Star> out;
        std::uint32_t     s = 0x5eed1234u;
        while (static_cast<int>(out.size()) < kStars) {
            const float y = Unit(s), az = 6.2831853f * Unit(s); // uniform on the upper half sphere
            if (y < 0.07f) {
                continue;
            }
            const float r = std::sqrt(1.0f - y * y), b = Unit(s);
            out.push_back({{r * std::cos(az), y, r * std::sin(az)}, 0.25f + 0.75f * b * b * b, 6.2831853f * Unit(s)});
        }
        return out;
    }();
    return stars;
}

} // namespace

// EdDrawSky (editloop3.cpp, patches/modern_sky.patch): true when it drew the sky, so the game's sky models and its
// cloud layer are left out. Called after EdSetLightParam set this hour's background and fog colours.
bool ModernSkyDraw(int town) {
    if (!On(town)) {
        return false;
    }
    float back[4];
    MGGetBGColor(back);
    if (back[0] + back[1] + back[2] < 1.0f) {
        return false; // shortcut: a stopped clock (Matataki) clears to black and has no hour colours; keep the game's sky there
    }
    const RenderInfo &info = mgRenderInfo;
    const float       cam[3] = {info.position[0], info.position[1], info.position[2]};
    const float       fog[3] = {static_cast<float>(info.fog_red), static_cast<float>(info.fog_green), static_cast<float>(info.fog_blue)};
    const float       hour = EdGetClock();

    // Light of the hour (Weather's SkyLight curve): full by day, blue-dark at night, warm at sunrise and sunset.
    const float day = Smooth(4.8f, 7.2f, hour) * (1.0f - Smooth(17.2f, 19.6f, hour));
    const float warm = std::max(std::exp(-(hour - 6.3f) * (hour - 6.3f)), std::exp(-(hour - 18.4f) * (hour - 18.4f)));
    // The town's background colour, as the game showed it all round behind its band; by day paler toward the
    // horizon, part way to the haze blue Distant Hills fades to and the town's fog.
    static constexpr float kHaze[3] = {0.66f, 0.76f, 0.92f};
    float                  top[3], low[3];
    for (int c = 0; c < 3; c++) {
        top[c] = back[c];
        low[c] = back[c] + (0.5f * (255.0f * kHaze[c] + fog[c]) - back[c]) * 0.4f * day;
    }
    float       sun[3] = {0.0f, 1.0f, 0.0f};
    const bool  has_sun = SunDirection(cam, sun);
    const float sun_up = has_sun ? Smooth(-0.12f, 0.05f, sun[1]) * (0.35f + 0.65f * day) : 0.0f; // the moon glows less
    const float glow_rgb[3] = {255.0f, 228.0f - 70.0f * warm, 190.0f - 110.0f * warm};

    // The game's band for this hour, blended into the next one's over the last game hour of each quarter, as
    // EdDrawSky blends its sky models.
    const std::array<Band, 4> &bands = Bands();
    const int                  now = EditMapInfo->time_stop != 0 ? 0 : std::clamp(static_cast<int>(NowTime / 3.0f), 0, 3);
    const int                  next = EditMapInfo->time_stop != 0 ? 0 : (now + 1) % 4;
    const float                blend = EditMapInfo->time_stop != 0 ? 0.0f : std::clamp(NowTime - 3.0f * now - 2.0f, 0.0f, 1.0f);

    static const std::vector<std::uint32_t> index = DomeIndices();
    static std::vector<gfx::Vertex3D>       v;
    v.clear();
    for (int r = -kBelow; r <= kRings; r++) {
        // Rings closer together low down, where the band's colours change fastest.
        const float f = static_cast<float>(r) / kRings;
        const float el = 1.5707963f * (f < 0.0f ? f : std::pow(f, 1.6f));
        const float up = std::max(std::sin(el), 0.0f);
        // Most of the change in the lower sky, like a real one: t 0 at the horizon, 1 at the top.
        const float t = 1.0f - std::pow(1.0f - up, 2.6f);
        float       ring[3], over[4] = {}; // the gradient, then the band's premultiplied colour and cover here
        for (int c = 0; c < 3; c++) {
            ring[c] = low[c] + (top[c] - low[c]) * t;
        }
        for (int k = 0; k < 2; k++) {
            const Band &b = bands[k == 0 ? now : next];
            const float w = k == 0 ? 1.0f - blend : blend;
            if (w <= 0.0f || !b.ok || el < 0.0f || el >= b.top) {
                continue;
            }
            const float  pos = std::tan(el) / std::tan(b.top) * kRows - 0.5f; // the band's height runs up its rows
            const int    i0 = std::clamp(static_cast<int>(std::floor(pos)), 0, kRows - 1), i1 = std::min(i0 + 1, kRows - 1);
            const float  fr = std::clamp(pos - static_cast<float>(i0), 0.0f, 1.0f);
            for (int c = 0; c < 4; c++) {
                over[c] += w * (b.row[i0 * 4 + c] + (b.row[i1 * 4 + c] - b.row[i0 * 4 + c]) * fr);
            }
        }
        // Averaged round, the band's gaps thin it out: give it back about the cover its clouds had, same colour.
        const float cover = std::min(over[3] * kBandCover, 0.95f);
        for (int c = 0; c < 3; c++) {
            const float colour = over[3] > 1e-4f ? over[c] / over[3] : 0.0f;
            ring[c] += (colour - ring[c]) * cover;
        }
        // The lid and the cloud cards over it, softened at their edges.
        for (int k = 0; k < 2; k++) {
            const Band &b = bands[k == 0 ? now : next];
            const float w = k == 0 ? 1.0f - blend : blend;
            for (const Wash &wash : b.washes) {
                const float edge = w * Smooth(wash.lo - 0.05f, wash.lo + 0.08f, el) * (1.0f - Smooth(wash.hi - 0.08f, wash.hi + 0.05f, el));
                const float c = std::min(wash.rgba[3] * kWashCover, 0.6f) * edge;
                for (int i = 0; i < 3 && wash.rgba[3] > 1e-4f; i++) {
                    ring[i] += (wash.rgba[i] / wash.rgba[3] - ring[i]) * c;
                }
            }
        }
        for (int s = 0; s <= kSegments; s++) {
            const float az = 6.2831853f * static_cast<float>(s) / kSegments;
            const float dir[3] = {std::cos(el) * std::cos(az), std::sin(el), std::cos(el) * std::sin(az)};
            const float p[3] = {cam[0] + dir[0] * kRadius, cam[1] + dir[1] * kRadius, cam[2] + dir[2] * kRadius};
            const float toward = std::max(dir[0] * sun[0] + dir[1] * sun[1] + dir[2] * sun[2], 0.0f);
            const float halo = sun_up * (0.5f * std::pow(toward, 48.0f) + 0.15f * std::pow(toward, 6.0f));
            float       rgb[3];
            for (int c = 0; c < 3; c++) {
                rgb[c] = ring[c] + (glow_rgb[c] - ring[c]) * std::min(halo, 0.9f);
            }
            Vert(v, p, rgb, 128.0f);
        }
    }
    Draw(v, index, false);

    // Stars, where the sky is dark enough to show them.
    const float dark = 1.0f - Smooth(0.0f, 0.35f, day + 0.5f * warm);
    if (dark > 0.01f) {
        static std::vector<std::uint32_t> star_index;
        static std::vector<gfx::Vertex3D> sv;
        static int                        frame = 0;
        frame++;
        sv.clear();
        star_index.clear();
        const float size = kRadius * 0.0022f;
        for (const Star &st : Stars()) {
            const float twinkle = 0.75f + 0.25f * std::sin(st.twinkle + 0.05f * static_cast<float>(frame) * (0.6f + st.bright));
            const float a = 128.0f * dark * st.bright * twinkle * Smooth(0.07f, 0.25f, st.dir[1]);
            const float rgb[3] = {235.0f, 240.0f, 255.0f};
            // A small cross of two quads facing the camera: side vectors from the star's direction.
            const float *d = st.dir;
            float        e1[3] = {-d[2], 0.0f, d[0]};
            const float  l1 = std::max(std::sqrt(e1[0] * e1[0] + e1[2] * e1[2]), 1e-4f);
            for (float &c : e1) {
                c /= l1;
            }
            const float e2[3] = {d[1] * e1[2] - d[2] * e1[1], d[2] * e1[0] - d[0] * e1[2], d[0] * e1[1] - d[1] * e1[0]};
            const float s = size * (0.6f + 0.6f * st.bright);
            const float at[3] = {cam[0] + d[0] * kRadius * 0.98f, cam[1] + d[1] * kRadius * 0.98f, cam[2] + d[2] * kRadius * 0.98f};
            const auto  f = static_cast<std::uint32_t>(sv.size());
            for (int k = 0; k < 4; k++) {
                const float sx = (k == 0 || k == 3) ? -s : s, sy = k < 2 ? -s : s;
                const float p[3] = {at[0] + e1[0] * sx + e2[0] * sy, at[1] + e1[1] * sx + e2[1] * sy, at[2] + e1[2] * sx + e2[2] * sy};
                Vert(sv, p, rgb, a);
            }
            star_index.insert(star_index.end(), {f, f + 1, f + 2, f, f + 2, f + 3});
        }
        Draw(sv, star_index, true);
    }
    return true;
}

} // namespace dc::game
