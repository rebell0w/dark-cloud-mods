// World Restoration mod: see world_restoration.hpp. The models are made by tools/make_<region>.py, in the town's own units
// and from the town's own pictures. Their nodes are named <kind>.<where>; one range is drawn for each picture of a node:
//   mass    always drawn                 fine   small things, left out far away
//   land    the country round the town, where Open World has none of its own
//   shut    as land: what closes the town there
//   night   windows lit and lanterns, after dark     halo   their glow, a quad turned to the eye for each of its points
//   water   drifts
//   sea     to the horizon, drifting: in the town's own map alone, which has none
//   solid   never drawn: what he walks on and against (the game's own collision stays as it is)
// <where> ending in @town or @beside: in that map alone, where the two maps' own ground differs. @parted: as @beside, but not
// while one of the harbour's story scenes plays.
// data/restoration/<name>.json lists where the land makes room: [x, z, half length, half width, turn, height, blend, kind].

#include "world_restoration.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "camera.hpp"
#include "collision.hpp"
#include "data/data_read.hpp"
#include "editground.hpp"
#include "editloop.hpp"
#include "editmapscript.hpp"
#include "main.hpp"
#include "mglib.hpp"
#include "platform/png_image.hpp"
#include "render/draw3d.hpp"

namespace dc::game::restoration {

namespace {

using json = nlohmann::json;

enum Kind : int { kMass, kFine, kLand, kShut, kNight, kHalo, kWater, kSea, kSolid, kKinds };
constexpr std::array<std::string_view, kKinds> kKindNames = {"mass", "fine", "land", "shut", "night", "halo", "water", "sea", "solid"};

constexpr float kFineFar = 2600.0f; // small things are drawn this far
constexpr float kHash = 128.0f;     // squares the solid triangles are looked up by
constexpr int   kLargest = 1024;    // pictures are kept no larger

enum class Only : int { Both, Town, Beside, Parted };

struct Triangle {
    float v[3][3];
    float low[3], high[3];
    Only  only = Only::Both;
};
struct Range {
    Kind          kind = kMass;
    Only          only = Only::Both;
    int           picture = -1;
    std::uint32_t first = 0, count = 0;
    float         at[3]{}, radius = 0.0f;
};
struct Picture {
    std::string        name;
    gfx::TextureHandle texture = gfx::kNullTexture;
};
struct Place { // where the land makes room
    float x, z, length, width, sn, cs, height, blend;
    int   kind; // 0 level, 1 no higher than, 2 no lower than
};
struct Region {
    int                                map;    // the town
    int                                beside; // a map in the same coordinates, or -1
    const char                        *name;
    char                               stopgap[16]; // a piece of the town's that only hid there was nothing behind it
    float                              ours[3]; // between these two x, up to this height, the map beside has this mod's ground in place of its own
    bool                               tried = false, there = false;
    gfx::MeshHandle                    mesh = gfx::kNullMesh;
    std::vector<Range>                 ranges;
    std::vector<Picture>               pictures;
    std::vector<std::array<float, 4>>  halos;
    std::vector<Place>                 places;
    std::vector<Triangle>              solid;
    std::map<int, std::vector<int>>    cells;
};
Region g_regions[] = {{TOWN_QUEENS, 19, "queens", "kabe__s", {-602.0f, -499.0f, 101.0f}}};

bool Log() {
    static const bool log = std::getenv("KZ_RESTORATION_LOG") != nullptr;
    return log;
}

float Smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

int g_scene = 0; // the town's own scene that runs, or 0
bool Here(const Region &region, Only only) {
    // The harbour's story scenes (gedit/s09/event.stb): the arrival, whose people come down the middle of the steps, and those on the quay.
    if (only == Only::Parted && (g_scene == 128 || g_scene == 150 || g_scene >= 300)) {
        return false;
    }
    return only == Only::Both || (only != Only::Town) == (MapNo == region.beside);
}

int Cell(float x, float z) { return (static_cast<int>(std::floor(z / kHash)) + 512) * 1024 + static_cast<int>(std::floor(x / kHash)) + 512; }

// What other mods make of a surface that wears the game's picture `name` (patches/with fill these in).
void SeasonStart(const std::string &name, const std::string &document) { (void)name, (void)document; }
void SeasonLook(const std::string &name, const float model[4][4], gfx::MeshConstants &constants) { (void)name, (void)model, (void)constants; }
void WeatherLook(const std::string &name, const float model[4][4], gfx::MeshConstants &constants) { (void)name, (void)model, (void)constants; }
// Running water as the Water Remaster mod draws it: whether it does.
bool WaterLook(const float model[4][4], gfx::MeshConstants &constants) { return (void)model, (void)constants, false; }
// Whether the region is in sight from the map he is on, and where its origin stands there; `land`: there is land all round already.
bool InSight(const Region &region, float at[3], bool &land) {
    land = false;
    at[0] = at[1] = at[2] = 0.0f;
    return (MapNo == region.map || MapNo == region.beside) && EdInteriorFlag == 0;
}

gfx::TextureHandle Open(const std::string &path) {
    std::vector<std::uint8_t> png, rgba;
    int                       w = 0, h = 0;
    if (!data::DataReadReadFile(path, png) || !dc::platform::PngDecodeRgba(png, w, h, rgba)) {
        std::fprintf(stderr, "restoration: no picture %s\n", path.c_str());
        return gfx::kNullTexture;
    }
    std::vector<std::vector<std::uint8_t>> levels{std::move(rgba)};
    int                                    top = 0;
    for (int lw = w, lh = h; lw >= 2 && lh >= 2; lw /= 2, lh /= 2) { // each half the last
        const std::vector<std::uint8_t> &from = levels.back();
        std::vector<std::uint8_t>        half(static_cast<std::size_t>(lw / 2) * (lh / 2) * 4);
        for (int y = 0; y < lh / 2; y++) {
            for (int x = 0; x < lw / 2; x++) {
                for (int c = 0; c < 4; c++) {
                    const std::size_t n = (static_cast<std::size_t>(2 * y) * lw + 2 * x) * 4 + c, below = n + static_cast<std::size_t>(lw) * 4;
                    half[(static_cast<std::size_t>(y) * (lw / 2) + x) * 4 + c] = static_cast<std::uint8_t>((from[n] + from[n + 4] + from[below] + from[below + 4]) / 4);
                }
            }
        }
        levels.push_back(std::move(half));
    }
    for (; std::max(w, h) > kLargest && top + 1 < static_cast<int>(levels.size()); top++) {
        w /= 2, h /= 2;
    }
    gfx::TextureDesc desc;
    desc.width = static_cast<std::uint32_t>(w), desc.height = static_cast<std::uint32_t>(h);
    desc.mip_levels = static_cast<std::uint32_t>(levels.size()) - top;
    desc.has_alpha = true;
    const gfx::TextureHandle texture = gfx::CreateTexture(desc);
    for (std::uint32_t level = 0; texture != gfx::kNullTexture && level < desc.mip_levels; level++) {
        gfx::UpdateTextureNow(texture, level, 0, 0, desc.width >> level, desc.height >> level, levels[top + level].data());
    }
    return texture;
}

// Reads the region's model, the first time it is asked for.
bool Ready(Region &region) {
    if (region.tried) {
        return region.there;
    }
    region.tried = true;
    const auto                began = std::chrono::steady_clock::now();
    const std::string         folder = "restoration/", path = folder + region.name + ".gltf";
    std::vector<std::uint8_t> text, bin;
    if (!data::DataReadReadFile(path, text)) {
        std::fprintf(stderr, "restoration: no %s\n", path.c_str());
        return false;
    }
    const json g = json::parse(text.begin(), text.end(), nullptr, false);
    if (!g.is_object() || !data::DataReadReadFile(folder + g["buffers"][0].value("uri", ""), bin)) {
        std::fprintf(stderr, "restoration: %s can't be read\n", path.c_str());
        return false;
    }
    // The file is this mod's own: float positions, normals, uvs, byte colours and 32-bit indices, each tightly packed.
    const auto list = [&](int accessor, std::size_t size, std::size_t &count) -> const std::uint8_t * {
        const json &a = g["accessors"][accessor], &v = g["bufferViews"][a["bufferView"].get<int>()];
        const std::size_t at = v.value("byteOffset", std::size_t{0}) + a.value("byteOffset", std::size_t{0});
        count = a["count"].get<std::size_t>();
        return at + count * size <= bin.size() ? bin.data() + at : nullptr;
    };
    std::vector<gfx::Vertex3D> vertices;
    std::vector<std::uint32_t> indices;
    for (const json &image : g.value("images", json::array())) {
        std::string uri = image.value("uri", "");
        while (uri.starts_with("../")) {
            uri.erase(0, 3);
        }
        Picture &picture = region.pictures.emplace_back();
        picture.name = image.value("name", "");
        picture.texture = Open(uri);
        SeasonStart(picture.name, uri.substr(0, uri.rfind('_')) + ".json");
    }
    for (const json &node : g["nodes"]) {
        const std::string name = node.value("name", "");
        const auto        known = std::ranges::find(kKindNames, std::string_view(name).substr(0, name.find('.')));
        if (known == kKindNames.end() || !node.contains("mesh")) {
            continue;
        }
        const Kind kind = static_cast<Kind>(known - kKindNames.begin());
        const Only only = name.ends_with("@town") ? Only::Town : name.ends_with("@beside") ? Only::Beside : name.ends_with("@parted") ? Only::Parted : Only::Both;
        for (const json &p : g["meshes"][node["mesh"].get<int>()]["primitives"]) {
            const json  &has = p["attributes"];
            std::size_t  n = 0, k = 0, same = 0;
            const auto  *position = reinterpret_cast<const float *>(list(has["POSITION"], 12, n));
            const auto  *index = reinterpret_cast<const std::uint32_t *>(list(p["indices"], 4, k));
            if (position == nullptr || index == nullptr || std::any_of(index, index + k, [&](std::uint32_t i) { return i >= n; })) {
                std::fprintf(stderr, "restoration: %s: %s is broken\n", path.c_str(), name.c_str());
                continue;
            }
            if (kind == kHalo) { // one quad a light: its middle, and its size
                const auto *uv = reinterpret_cast<const float *>(list(has["TEXCOORD_0"], 8, same));
                for (std::size_t i = 0; uv != nullptr && i < n; i++) {
                    region.halos.push_back({position[i * 3], position[i * 3 + 1], position[i * 3 + 2], uv[i * 2]});
                }
                continue;
            }
            if (kind == kSolid) {
                for (std::size_t i = 0; i + 2 < k; i += 3) {
                    Triangle t{.only = only};
                    for (int a = 0; a < 3; a++) {
                        for (int c = 0; c < 3; c++) {
                            t.v[c][a] = position[index[i + c] * 3 + a];
                        }
                        t.low[a] = std::min({t.v[0][a], t.v[1][a], t.v[2][a]}), t.high[a] = std::max({t.v[0][a], t.v[1][a], t.v[2][a]});
                    }
                    for (float z = std::floor(t.low[2] / kHash) * kHash; z <= t.high[2]; z += kHash) {
                        for (float x = std::floor(t.low[0] / kHash) * kHash; x <= t.high[0]; x += kHash) {
                            region.cells[Cell(x, z)].push_back(static_cast<int>(region.solid.size()));
                        }
                    }
                    region.solid.push_back(t);
                }
                continue;
            }
            const auto *normal = reinterpret_cast<const float *>(list(has["NORMAL"], 12, same));
            const auto *uv = reinterpret_cast<const float *>(list(has["TEXCOORD_0"], 8, same));
            const auto *colour = list(has["COLOR_0"], 4, same);
            if (normal == nullptr || uv == nullptr || colour == nullptr) {
                continue;
            }
            Range range{.kind = kind, .only = only, .first = static_cast<std::uint32_t>(indices.size()), .count = static_cast<std::uint32_t>(k)};
            if (p.contains("material")) {
                const json &material = g["materials"][p["material"].get<int>()];
                if (const auto look = material.find("pbrMetallicRoughness"); look != material.end() && look->contains("baseColorTexture")) {
                    range.picture = g["textures"][(*look)["baseColorTexture"]["index"].get<int>()].value("source", -1);
                }
            }
            float low[3] = {1e9f, 1e9f, 1e9f}, high[3] = {-1e9f, -1e9f, -1e9f};
            const auto first = static_cast<std::uint32_t>(vertices.size());
            for (std::size_t i = 0; i < n; i++) {
                gfx::Vertex3D &v = vertices.emplace_back();
                std::copy_n(position + i * 3, 3, v.position);
                std::copy_n(normal + i * 3, 3, v.normal);
                std::copy_n(uv + i * 2, 2, v.uv);
                std::copy_n(colour + i * 4, 4, v.color); // 0x80 is the picture as it is
                for (int a = 0; a < 3; a++) {
                    low[a] = std::min(low[a], v.position[a]), high[a] = std::max(high[a], v.position[a]);
                }
            }
            for (int a = 0; a < 3; a++) {
                range.at[a] = 0.5f * (low[a] + high[a]);
            }
            range.radius = 0.5f * std::hypot(high[0] - low[0], high[1] - low[1], high[2] - low[2]);
            std::transform(index, index + k, std::back_inserter(indices), [&](std::uint32_t i) { return first + i; });
            region.ranges.push_back(range);
        }
    }
    std::ranges::stable_sort(region.ranges, {}, [](const Range &r) { return r.kind * 1000 + r.picture; });
    if (!vertices.empty() && !indices.empty()) {
        region.mesh = gfx::CreateMesh(vertices, indices);
    }
    region.there = region.mesh != gfx::kNullMesh;
    std::fprintf(stderr, "restoration: %s, %zu triangles in %zu pieces, %zu solid, %zu pictures, %.0f ms\n", region.name, indices.size() / 3, region.ranges.size(),
                 region.solid.size(), region.pictures.size(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
    return region.there;
}

struct View { // the sides of what is seen
    float plane[5][4]{};
    bool  Sees(const float *at, float radius) const {
        return std::ranges::all_of(plane, [&](const float *p) { return p[0] * at[0] + p[1] * at[1] + p[2] * at[2] + p[3] >= -radius; });
    }
    explicit View(const float *m) {
        for (int p = 0; p < 5; p++) { // left, right, top, bottom, behind
            for (int k = 0; k < 4; k++) {
                plane[p][k] = m[k * 4 + 3] + (p < 4 ? (p % 2 == 0 ? 1.0f : -1.0f) * m[k * 4 + p / 2] : 0.0f);
            }
            const float length = std::max(std::hypot(plane[p][0], plane[p][1], plane[p][2]), 1e-9f);
            for (float &k : plane[p]) {
                k /= length;
            }
        }
    }
};

gfx::TextureHandle Glow() { // a soft round light
    static gfx::TextureHandle texture = gfx::kNullTexture;
    if (texture == gfx::kNullTexture) {
        constexpr int             kSide = 64;
        std::vector<std::uint8_t> rgba(kSide * kSide * 4, 255);
        for (int y = 0; y < kSide; y++) {
            for (int x = 0; x < kSide; x++) {
                const float far = std::hypot(x - 31.5f, y - 31.5f) / 31.5f;
                rgba[(y * kSide + x) * 4 + 3] = static_cast<std::uint8_t>(128.0f * std::pow(std::max(1.0f - far, 0.0f), 2.2f));
            }
        }
        gfx::TextureDesc desc;
        desc.width = desc.height = kSide;
        desc.has_alpha = true;
        texture = gfx::CreateTexture(desc);
        gfx::UpdateTextureNow(texture, 0, 0, 0, kSide, kSide, rgba.data());
    }
    return texture;
}

void Uncover(Region &region) {
    if (MapNo != region.map) {
        return;
    }
    for (const CMapParts &part : pEditGround->fixed_parts) {
        for (CFrame *top : part.frame) {
            if (CFrame *frame = part.handle >= 0 && top != nullptr ? top->SearchFrame(region.stopgap) : nullptr; frame != nullptr) {
                frame->attr.draw_on &= ~1;
            }
        }
    }
}

void DrawRegion(const Region &region, const float at[3], bool land) {
    const RenderInfo  &info = mgRenderInfo;
    const float        model[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {at[0], at[1], at[2], 1}};
    gfx::MeshConstants constants{};
    gfx::MeshTransform transform{};
    render::Draw3DSceneConstants(constants, info, model, &transform);
    const View view(constants.mvp);
    constants.flags = gfx::kMeshLit | gfx::kMeshVertexColor | gfx::kMeshFog;
    std::fill_n(constants.diffuse, 4, 1.0f);
    std::fill_n(constants.ambient_material, 4, 1.0f);
    gfx::DrawState state = render::Draw3DState(info, true);
    state.blend = true;
    state.alpha = {.a = 0, .b = 1, .c = 0, .d = 1, .fix = 0x80}; // (Cs - Cd) * As + Cd
    state.depth_test = gfx::DepthTest::GEqual;
    state.depth_write = true;
    state.alpha_test = true;
    state.alpha_func = gfx::AlphaFunc::GEqual;
    state.alpha_ref = 0x40;
    state.cull = gfx::CullMode::None;
    gfx::TextureBinding binding{};
    binding.filter = gfx::Filter::Linear;
    binding.wrap_u = binding.wrap_v = gfx::Wrap::Repeat;

    sceVu0FVECTOR eye{};
    NowCamera->GetPos(eye);
    for (int a = 0; a < 3; a++) {
        eye[a] -= at[a];
    }
    const float night = Smooth(4.6f, 6.0f, NowTime) * (1.0f - Smooth(9.0f, 10.2f, NowTime)); // a day of 12: day, evening, night, morning
    static int  frame = 0;
    frame = (frame + 1) % 360000;
    int drawn = 0;
    for (const Range &r : region.ranges) {
        const float far = std::hypot(r.at[0] - eye[0], r.at[1] - eye[1], r.at[2] - eye[2]) - r.radius;
        if (!Here(region, r.only) || (r.kind == kFine && far > kFineFar) || ((r.kind == kLand || r.kind == kShut) && land) || (r.kind == kSea && (land || MapNo != region.map)) || (r.kind == kNight && night <= 0.0f) || !view.Sees(r.at, r.radius)) {
            continue;
        }
        gfx::MeshConstants with = constants;
        gfx::DrawState     how = state;
        const bool         has = r.picture >= 0 && r.picture < static_cast<int>(region.pictures.size());
        binding.texture = has ? region.pictures[r.picture].texture : gfx::kNullTexture;
        const bool runs = r.kind == kWater && WaterLook(model, with);
        if (!runs && has && r.kind != kNight) {
            WeatherLook(region.pictures[r.picture].name, model, with);
            SeasonLook(region.pictures[r.picture].name, model, with);
        }
        if (r.kind == kLand) { // one ground laid over another by the points' alpha
            how.alpha_test = false;
        } else if (r.kind == kNight) { // shines by itself
            with.flags &= ~gfx::kMeshLit;
            with.diffuse[3] = night;
            how.alpha_test = false;
            how.depth_write = false;
        } else if (runs) {
            how.alpha_test = false;
        } else if (r.kind == kWater) { // runs on down a fall
            with.flags |= gfx::kMeshWorldUv;
            const float off = std::fmod(0.0022f * static_cast<float>(frame), 1.0f);
            const float rows[2][4] = {{1.0f / 150.0f, 1.0f / 150.0f, 0.0f, off}, {0.0f, 0.0f, 1.0f / 150.0f, 0.0f}};
            std::memcpy(with.world_uv, rows, sizeof(rows));
            how.alpha_test = false;
        }
        for (int way = 0; way < (r.kind == kSea ? 2 : 1); way++) {
            if (r.kind == kSea) { // two sheets across each other
                const float tile = way == 0 ? 700.0f : 430.0f, off = (way == 0 ? 0.12f : -0.08f) * static_cast<float>(frame);
                const float rows[2][4] = {{1.0f / tile, 0.0f, 0.0f, std::fmod(off / tile, 1.0f)}, {0.0f, 0.0f, 1.0f / tile, std::fmod(0.6f * off / tile, 1.0f)}};
                std::memcpy(with.world_uv, rows, sizeof(rows));
                with.flags |= gfx::kMeshWorldUv;
                with.diffuse[3] = way == 0 ? 0.9f : 0.4f;
                how.alpha_test = false;
                how.depth_write = way == 1;
            }
            gfx::DrawMesh(region.mesh, r.first, r.count, with, binding, how, &transform);
        }
        drawn++;
    }
    if (Log() && frame % 120 == 1) {
        std::fprintf(stderr, "restoration: %s, %d of %zu pieces drawn\n", region.name, drawn, region.ranges.size());
    }
    if (night <= 0.0f || region.halos.empty()) {
        return;
    }
    static std::vector<gfx::Vertex3D> quads;
    static std::vector<std::uint32_t> order;
    quads.clear(), order.clear();
    for (const auto &halo : region.halos) {
        float       to[3] = {eye[0] - halo[0], eye[1] - halo[1], eye[2] - halo[2]};
        const float far = std::max(std::hypot(to[0], to[1], to[2]), 1.0f), flat = std::max(std::hypot(to[0], to[2]), 1e-3f);
        const float size = halo[3] + 0.006f * far, before = std::min(8.0f, 0.3f * far); // far ones are still seen, and it lies before its lantern
        if (!view.Sees(halo.data(), size)) {
            continue;
        }
        for (float &t : to) {
            t /= far;
        }
        const float side[3] = {to[2] * far / flat, 0.0f, -to[0] * far / flat};
        const float up[3] = {to[1] * side[2], to[2] * side[0] - to[0] * side[2], -to[1] * side[0]};
        const auto  first = static_cast<std::uint32_t>(quads.size());
        for (int c = 0; c < 4; c++) {
            const float    s = c == 0 || c == 3 ? -1.0f : 1.0f, t = c < 2 ? -1.0f : 1.0f;
            gfx::Vertex3D &v = quads.emplace_back();
            for (int a = 0; a < 3; a++) {
                v.position[a] = halo[a] + to[a] * before + (side[a] * s + up[a] * t) * size;
            }
            v.normal[1] = 1.0f;
            v.uv[0] = 0.5f + 0.5f * s, v.uv[1] = 0.5f + 0.5f * t;
            v.color[0] = 128, v.color[1] = 84, v.color[2] = 40, v.color[3] = 128;
        }
        order.insert(order.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
    }
    if (quads.empty()) {
        return;
    }
    gfx::MeshConstants with = constants;
    with.flags = gfx::kMeshVertexColor;
    with.diffuse[3] = night;
    state.alpha_test = false;
    state.depth_write = false;
    state.alpha = {.a = 0, .b = 2, .c = 0, .d = 1, .fix = 0x80}; // Cs * As + Cd
    binding.texture = Glow();
    binding.wrap_u = binding.wrap_v = gfx::Wrap::Clamp;
    gfx::DrawMeshImmediate(quads, order, with, binding, state, &transform);
}

void Fill(CCPoly &poly, const Triangle &t, const float at[3]) {
    poly = CCPoly{};
    float middle[3];
    for (int k = 0; k < 3; k++) {
        middle[k] = (t.v[0][k] + t.v[1][k] + t.v[2][k]) / 3.0f;
    }
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 3; k++) { // a little larger: on the very line between two he would stand on neither
            poly.vertex[i][k] = at[k] + t.v[i][k] + 0.01f * (t.v[i][k] - middle[k]);
        }
        poly.vertex[i][3] = 1.0f;
    }
    const float u[3] = {t.v[1][0] - t.v[0][0], t.v[1][1] - t.v[0][1], t.v[1][2] - t.v[0][2]}, w[3] = {t.v[2][0] - t.v[0][0], t.v[2][1] - t.v[0][1], t.v[2][2] - t.v[0][2]};
    poly.normal[0] = u[1] * w[2] - u[2] * w[1], poly.normal[1] = u[2] * w[0] - u[0] * w[2], poly.normal[2] = u[0] * w[1] - u[1] * w[0];
    const float length = std::max(std::hypot(poly.normal[0], poly.normal[1], poly.normal[2]), 1e-6f);
    for (int i = 0; i < 3; i++) {
        poly.normal[i] /= length;
    }
}

// Each solid triangle that meets the box, once.
template <class F>
void Near(const Region &region, const float *low, const float *high, F f) {
    static std::vector<int> seen;
    seen.clear();
    for (float z = std::floor(low[2] / kHash) * kHash; z <= high[2]; z += kHash) {
        for (float x = std::floor(low[0] / kHash) * kHash; x <= high[0]; x += kHash) {
            if (const auto cell = region.cells.find(Cell(x, z)); cell != region.cells.end()) {
                seen.insert(seen.end(), cell->second.begin(), cell->second.end());
            }
        }
    }
    std::ranges::sort(seen);
    seen.erase(std::ranges::unique(seen).begin(), seen.end());
    for (const int i : seen) {
        const Triangle &t = region.solid[i];
        if (Here(region, t.only) && t.low[0] <= high[0] && t.high[0] >= low[0] && t.low[1] <= high[1] && t.high[1] >= low[1] && t.low[2] <= high[2] && t.high[2] >= low[2]) {
            f(t);
        }
    }
}

} // namespace

void SceneStarts(int program) { g_scene = program; }

void Shapes() {
    for (Region &region : g_regions) {
        std::vector<std::uint8_t> text;
        if (!region.places.empty() || !data::DataReadReadFile(std::string("restoration/") + region.name + ".json", text)) {
            continue;
        }
        const json g = json::parse(text.begin(), text.end(), nullptr, false);
        for (const json &s : g.is_object() ? g.value("shape", json::array()) : json::array()) {
            region.places.push_back({s[0], s[1], s[2], s[3], std::sin(s[4].get<float>()), std::cos(s[4].get<float>()), s[5], s[6], s[7]});
        }
    }
}

void Draw() {
    static const bool off = [] {
        const char *set = std::getenv("KZ_RESTORATION");
        return set != nullptr && *set == '0';
    }();
    if (GameMode != ED_MODE_EVENT) {
        g_scene = 0;
    }
    for (Region &region : g_regions) {
        float at[3];
        bool  land = false;
        if (!off && NowCamera != nullptr && InSight(region, at, land) && Ready(region)) {
            Uncover(region);
            DrawRegion(region, at, land);
        }
    }
}

float PastDocks(float west) {
    constexpr float kStreet = -699.0f; // the canal's own water ends there, under the street
    return MapNo == TOWN_QUEENS && !g_regions[0].ranges.empty() ? std::max(west, kStreet) : west;
}

// The harbour's old way up to its gate is cut from its picture (Game Fixes mod) but still solid: he climbed on air before the gate,
// and its sides stopped him in the street.
static int WithoutOld(const Region &region, CCPoly *polys, int count) {
    if (MapNo != region.beside) {
        return count;
    }
    return static_cast<int>(std::remove_if(polys, polys + count, [&](const CCPoly &poly) {
        return std::ranges::all_of(poly.vertex, [&](const auto &v) { return v[0] > region.ours[0] && v[0] < region.ours[1] && v[1] < region.ours[2]; });
    }) - polys);
}

int WalkPolys(CCPoly *polys, int count, int capacity, const float *pos) {
    constexpr float kAside = 40.0f, kUp = 90.0f, kDown = 140.0f;
    for (const Region &region : g_regions) {
        float at[3];
        bool  land = false;
        if (!region.there || !InSight(region, at, land)) {
            continue;
        }
        const float low[3] = {pos[0] - at[0] - kAside, pos[1] - at[1] - kDown, pos[2] - at[2] - kAside}, high[3] = {pos[0] - at[0] + kAside, pos[1] - at[1] + kUp, pos[2] - at[2] + kAside};
        count = WithoutOld(region, polys, count);
        Near(region, low, high, [&](const Triangle &t) {
            if (count < capacity) {
                Fill(polys[count++], t, at);
            }
        });
    }
    return count;
}

int CameraPolys(const CBoxVu0 &box, std::vector<CCPoly> &polys, int count) {
    for (const Region &region : g_regions) {
        float at[3];
        bool  land = false;
        if (count < 0 || !region.there || !InSight(region, at, land)) {
            continue;
        }
        const float low[3] = {box.min[0] - at[0], box.min[1] - at[1], box.min[2] - at[2]}, high[3] = {box.max[0] - at[0], box.max[1] - at[1], box.max[2] - at[2]};
        count = WithoutOld(region, polys.data(), count);
        Near(region, low, high, [&](const Triangle &t) {
            if (count >= static_cast<int>(polys.size())) {
                polys.resize(polys.size() + 256);
            }
            Fill(polys[count++], t, at);
        });
    }
    return count;
}

float Top(int map, float x, float z) {
    float top = kNothing;
    for (const Region &region : g_regions) {
        const auto cell = region.cells.find(Cell(x, z));
        if (region.map != map || cell == region.cells.end()) {
            continue;
        }
        for (const int i : cell->second) {
            const auto &v = region.solid[i].v;
            if (region.solid[i].only == Only::Beside || region.solid[i].only == Only::Parted) {
                continue;
            }
            const float d = (v[1][0] - v[0][0]) * (v[2][2] - v[0][2]) - (v[2][0] - v[0][0]) * (v[1][2] - v[0][2]);
            if (std::fabs(d) < 1e-3f) {
                continue;
            }
            const float a = ((x - v[0][0]) * (v[2][2] - v[0][2]) - (v[2][0] - v[0][0]) * (z - v[0][2])) / d, b = ((v[1][0] - v[0][0]) * (z - v[0][2]) - (x - v[0][0]) * (v[1][2] - v[0][2])) / d;
            if (a >= 0.0f && b >= 0.0f && a + b <= 1.0f) {
                top = std::max(top, v[0][1] + a * (v[1][1] - v[0][1]) + b * (v[2][1] - v[0][1]));
            }
        }
    }
    return top;
}

bool Stands(int map, float x, float z, float level) {
    constexpr float kStep = 12.0f; // Open World asks every 8
    for (int i = 0; i < 9; i++) {
        if (Top(map, x + kStep * static_cast<float>(i % 3 - 1), z + kStep * static_cast<float>(i / 3 - 1)) > level) {
            return true;
        }
    }
    return false;
}

void Shape(int map, float x, float z, float &height, float &trees) {
    for (const Region &region : g_regions) {
        for (const Place &p : region.places) {
            if (region.map != map) {
                break;
            }
            const float dx = x - p.x, dz = z - p.z, along = std::fabs(dx * p.cs + dz * p.sn), across = std::fabs(dz * p.cs - dx * p.sn);
            const float away = std::hypot(std::max(along - p.length, 0.0f), std::max(across - p.width, 0.0f));
            if (away >= p.blend) {
                continue;
            }
            const float much = 1.0f - Smooth(0.0f, p.blend, away);
            if (p.kind == 0 || (p.kind == 1 && height > p.height) || (p.kind == 2 && height < p.height)) {
                height += (p.height - height) * much;
            }
            trees *= 1.0f - much;
        }
    }
}

} // namespace dc::game::restoration
