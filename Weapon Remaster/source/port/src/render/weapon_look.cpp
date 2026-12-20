// Weapon Remaster mod: the weapons of the six who play, drawn from meshes modelled anew with real materials.
//
// The game still owns every weapon: what it does, where the hand holds it, how it swings. When the game builds a model
// whose points and texture are those of a weapon (data/weapons/weapons.dcwi knows them all), the fine one
// (data/weapons/<id>.dcw, made in Blender, with <id>_a.bct and _b.bct) is drawn in its place, so every copy is found:
// in the hand, the menu, the shops, scenes. A model another mod changed has other points and is left alone. Nothing here is
// read back by the game: hits, speeds, saves and co-op see no change.
//
// KZ_WEAPONS=0 turns it off, KZ_WEAPONS_LOG=1 says what was found, KZ_WEAPONS_LOD=0..2 holds one level.

#include "render/weapon_look.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "platform/config.hpp"
#include "platform/paths.hpp"
#include "platform/vfs.hpp"
#include "renderinfo.hpp"

namespace dc::render {

using dc::game::RenderInfo;
using dc::platform::ConfigGet;

namespace {

constexpr int kLevels = 3;

struct Known { // one mesh of a weapon as the game has it
    std::string                       weapon, texture;
    std::uint32_t                     mesh = 0;
    bool                              bends = false; // a slingshot's cord
    std::vector<std::array<float, 3>> points;
};

struct Level {
    std::vector<gfx::Vertex3D>                vertices;
    std::vector<std::uint32_t>                indices;
    std::vector<std::array<std::uint16_t, 4>> follows; // which of the game's points each vertex goes with, when it bends
    std::vector<std::array<float, 4>>         share;
    gfx::MeshHandle                           mesh = gfx::kNullMesh; // one that never bends serves every copy
};
using Fine = std::array<Level, kLevels>;

struct Picture {
    std::uint32_t                          width = 0, height = 0;
    std::vector<std::vector<std::uint8_t>> mips; // RGBA
};

struct Maps {
    std::array<gfx::TextureHandle, 2>                    handle{};
    std::array<std::future<std::unique_ptr<Picture>>, 2> coming;
    int                                                  size = 0;
    std::uint32_t                                        used = 0;
};

std::unordered_map<std::string, Maps>              g_maps;
std::unordered_map<std::string, std::vector<Fine>> g_fine;
std::uint32_t                                      g_frame = 1, g_loaded = 0;

bool Log() {
    static const bool on = std::getenv("KZ_WEAPONS_LOG") != nullptr;
    return on;
}

bool Off() {
    static const bool off = [] {
        const char *text = std::getenv("KZ_WEAPONS");
        return text != nullptr && std::strcmp(text, "0") == 0;
    }();
    return off;
}

bool ReadFile(const std::string &name, std::vector<std::uint8_t> &bytes) {
    auto mount = vfs::Base();
    if (!mount) {
        static const auto folder = vfs::OpenDirectory(PathsDataRoot()); // looking through it takes a fifth of a second: once
        mount = folder;
    }
    return vfs::Read(vfs::Find(mount, "weapons/" + name), bytes, std::size_t{1} << 27);
}

// Takes values out of a file's bytes; `good` goes false at the first that is not there.
struct Reader {
    const std::vector<std::uint8_t> &bytes;
    std::size_t                      at = 0;
    bool                             good = true;

    template <class T> std::vector<T> Take(std::size_t count) {
        std::vector<T> out;
        if (!good || count > (bytes.size() - at) / sizeof(T)) {
            good = false;
            return out;
        }
        out.resize(count);
        std::memcpy(out.data(), bytes.data() + at, count * sizeof(T));
        at += count * sizeof(T);
        return out;
    }
    std::uint32_t Number() {
        const auto one = Take<std::uint32_t>(1);
        return good ? one[0] : 0;
    }
    std::string Text(std::size_t size) {
        const auto text = Take<char>(size);
        return good ? std::string(text.data(), strnlen(text.data(), size)) : std::string();
    }
};

// By the texture they wear.
const std::unordered_map<std::string, std::vector<Known>> &AllKnown() {
    static const std::unordered_map<std::string, std::vector<Known>> known = [] {
        std::unordered_map<std::string, std::vector<Known>> all;
        std::vector<std::uint8_t>                           bytes;
        if (Off() || !ReadFile("weapons.dcwi", bytes)) {
            return all;
        }
        Reader in{bytes};
        in.good = in.Text(4) == "DCWI";
        for (std::uint32_t k = 0, count = in.Number(); k < count && in.good; k++) {
            Known one;
            one.weapon = in.Text(16);
            one.texture = in.Text(16);
            one.mesh = in.Number();
            one.bends = in.Number() != 0;
            one.points = in.Take<std::array<float, 3>>(in.Number());
            if (in.good && !one.points.empty()) {
                all[one.texture].push_back(std::move(one));
            }
        }
        if (!in.good) {
            std::fprintf(stderr, "weapons: weapons.dcwi is damaged; the weapons keep the game's models\n");
            all.clear();
        }
        if (Log()) {
            std::fprintf(stderr, "weapons: %zu textures known\n", all.size());
        }
        return all;
    }();
    return known;
}

struct Packed { // tools/pack.py VERTEX
    float         position[3];
    std::int16_t  normal[4];
    std::uint16_t uv[2];
};
static_assert(sizeof(Packed) == 24);

std::vector<Fine> *FineOf(const std::string &weapon) {
    auto [found, fresh] = g_fine.try_emplace(weapon);
    if (!fresh) {
        return found->second.empty() ? nullptr : &found->second;
    }
    std::vector<std::uint8_t> bytes;
    if (!ReadFile(weapon + ".dcw", bytes)) {
        return nullptr;
    }
    Reader            in{bytes};
    std::vector<Fine> meshes;
    in.good = in.Text(4) == "DCW1";
    for (std::uint32_t m = 0, count = in.Number(); m < count && in.good; m++) {
        Fine fine;
        for (Level &level : fine) {
            const std::uint32_t vertices = in.Number(), indices = in.Number(), bends = in.Number();
            const auto          packed = in.Take<Packed>(vertices);
            if (bends != 0) {
                level.follows = in.Take<std::array<std::uint16_t, 4>>(vertices);
                level.share = in.Take<std::array<float, 4>>(vertices);
            }
            const auto list = in.Take<std::uint16_t>(std::size_t{indices} + indices % 2);
            in.good = in.good && vertices > 0 && indices % 3 == 0 && std::ranges::all_of(list, [&](std::uint16_t i) { return i < vertices; });
            if (!in.good) {
                break;
            }
            level.indices.assign(list.begin(), list.begin() + indices);
            level.vertices.resize(vertices);
            for (std::uint32_t v = 0; v < vertices; v++) {
                gfx::Vertex3D &out = level.vertices[v];
                std::memcpy(out.position, packed[v].position, sizeof(out.position));
                for (int a = 0; a < 3; a++) {
                    out.normal[a] = static_cast<float>(packed[v].normal[a]) / 32767.0f;
                }
                for (int a = 0; a < 2; a++) {
                    out.uv[a] = static_cast<float>(packed[v].uv[a]) / 65535.0f;
                }
                std::memset(out.color, 0x80, sizeof(out.color));
            }
        }
        meshes.push_back(std::move(fine));
    }
    if (!in.good) {
        std::fprintf(stderr, "weapons: %s.dcw is damaged; it keeps the game's model\n", weapon.c_str());
        return nullptr;
    }
    found->second = std::move(meshes);
    return found->second.empty() ? nullptr : &found->second;
}

// BC7 blocks of mode 6, the only one tools/pack.py writes, back to RGBA: no device needs to know the format.
void Block(const std::uint8_t *in, std::uint8_t *out, std::size_t stride, std::uint32_t w, std::uint32_t h) {
    std::uint64_t low, high;
    std::memcpy(&low, in, 8);
    std::memcpy(&high, in + 8, 8);
    auto bits = [&](int at, int count) {
        const std::uint64_t value = at >= 64 ? high >> (at - 64) : at + count <= 64 ? low >> at : (low >> at) | (high << (64 - at));
        return static_cast<int>(value & ((1u << count) - 1u));
    };
    int end[2][4];
    for (int c = 0; c < 4; c++) {
        end[0][c] = bits(7 + c * 14, 7) << 1 | bits(63, 1);
        end[1][c] = bits(14 + c * 14, 7) << 1 | bits(64, 1);
    }
    constexpr int kWeight[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
    std::uint8_t  shade[16][4];
    for (int i = 0; i < 16; i++) {
        for (int c = 0; c < 4; c++) {
            shade[i][c] = static_cast<std::uint8_t>((end[0][c] * (64 - kWeight[i]) + end[1][c] * kWeight[i] + 32) >> 6);
        }
    }
    for (std::uint32_t i = 0; i < 16; i++) {
        if (i % 4 < w && i / 4 < h) {
            std::memcpy(out + (i / 4) * stride + (i % 4) * 4, shade[i == 0 ? bits(65, 3) : bits(64 + static_cast<int>(i) * 4, 4)], 4);
        }
    }
}

std::unique_ptr<Picture> LoadPicture(const std::string &name, int skip) {
    std::vector<std::uint8_t> bytes;
    std::uint32_t             head[4] = {};
    if (!ReadFile(name, bytes) || bytes.size() < 20 || std::memcmp(bytes.data(), "BCT1", 4) != 0) {
        return nullptr;
    }
    std::memcpy(head, bytes.data() + 4, sizeof(head));
    const std::uint32_t width = head[0], height = head[1], mips = head[2];
    auto                picture = std::make_unique<Picture>();
    std::size_t         at = 20;
    for (std::uint32_t m = 0; width <= 8192 && height <= 8192 && m < mips && m < 14; m++) {
        const std::uint32_t w = std::max(width >> m, 1u), h = std::max(height >> m, 1u), across = (w + 3) / 4, down = (h + 3) / 4;
        const std::size_t   size = std::size_t{across} * down * 16;
        if (size > bytes.size() - at) {
            std::fprintf(stderr, "weapons: %s is damaged\n", name.c_str());
            return nullptr;
        }
        if (static_cast<int>(m) >= skip) {
            std::vector<std::uint8_t> mip(std::size_t{w} * h * 4);
            for (std::uint32_t y = 0; y < down; y++) {
                for (std::uint32_t x = 0; x < across; x++) {
                    Block(bytes.data() + at + (std::size_t{y} * across + x) * 16, mip.data() + (std::size_t{y} * 4 * w + x * 4) * 4, std::size_t{w} * 4,
                          w - x * 4, h - y * 4);
                }
            }
            if (picture->mips.empty()) {
                picture->width = w;
                picture->height = h;
            }
            picture->mips.push_back(std::move(mip));
        }
        at += size;
    }
    return picture->mips.empty() ? nullptr : std::move(picture);
}

// A weapon's two pictures, or null while they are still coming. Read on the side, one a frame to the graphics card.
Maps *MapsOf(const std::string &weapon) {
    Maps &maps = g_maps[weapon];
    maps.used = g_frame;
    const bool loading = maps.coming[0].valid() || maps.coming[1].valid();
    if (const int size = std::clamp(ConfigGet().weapon_models, 1, 2); maps.size != size && !loading) {
        maps.size = size;
        maps.coming[0] = std::async(std::launch::async, LoadPicture, weapon + "_a.bct", 2 - size);
        maps.coming[1] = std::async(std::launch::async, LoadPicture, weapon + "_b.bct", 2 - size);
    }
    for (int m = 0; m < 2 && g_loaded != g_frame; m++) {
        if (!maps.coming[m].valid() || maps.coming[m].wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            continue;
        }
        const std::unique_ptr<Picture> picture = maps.coming[m].get();
        if (!picture) {
            std::fprintf(stderr, "weapons: %s has no usable picture, the game's model stays\n", weapon.c_str());
            continue;
        }
        g_loaded = g_frame;
        if (maps.handle[m] != gfx::kNullTexture) {
            gfx::DestroyTexture(maps.handle[m]);
        }
        gfx::TextureDesc desc;
        desc.width = picture->width;
        desc.height = picture->height;
        desc.mip_levels = static_cast<std::uint32_t>(picture->mips.size());
        maps.handle[m] = gfx::CreateTexture(desc);
        for (std::uint32_t mip = 0; mip < desc.mip_levels; mip++) {
            gfx::UpdateTextureNow(maps.handle[m], mip, 0, 0, std::max(desc.width >> mip, 1u), std::max(desc.height >> mip, 1u), picture->mips[mip].data());
        }
    }
    if (Log() && !loading && maps.coming[0].valid()) {
        std::fprintf(stderr, "weapons: %s pictures asked for at frame %u\n", weapon.c_str(), g_frame);
    }
    if (Log() && loading && !maps.coming[0].valid() && !maps.coming[1].valid()) {
        std::fprintf(stderr, "weapons: %s pictures here at frame %u\n", weapon.c_str(), g_frame);
    }
    return maps.handle[0] != gfx::kNullTexture && maps.handle[1] != gfx::kNullTexture ? &maps : nullptr;
}

} // namespace

struct WeaponLook {
    std::string                       weapon;
    std::vector<Fine>                *file = nullptr;
    std::uint32_t                     mesh = 0;
    bool                              bends = false;
    std::vector<int>                  map; // each of the known points among the visual's vertices
    std::vector<std::array<float, 3>> rest, now;
    std::array<bool, kLevels>         stale{};
    std::array<Draw3DVisual, kLevels> levels;
    int                               level = 0;

    WeaponLook() = default;
    WeaponLook(const WeaponLook &) = delete;
    WeaponLook &operator=(const WeaponLook &) = delete;
    ~WeaponLook() {
        for (Draw3DVisual &visual : levels) {
            if (bends && visual.mesh != gfx::kNullMesh) {
                gfx::DestroyMesh(visual.mesh);
            }
        }
    }
};

void WeaponLookFound(Draw3DVisual &visual) {
    if (visual.strips.empty() || visual.strips[0].texture_name.empty() || visual.vertices.size() < 8) {
        return;
    }
    const auto found = AllKnown().find(visual.strips[0].texture_name);
    if (found == AllKnown().end()) {
        return;
    }
    for (const Known &known : found->second) {
        // Every one of the known points must be there (within what the game's own copies differ by), and no others.
        constexpr float  reach = 0.03f;
        std::vector<int> map;
        auto             close = [&](const float *p, const std::array<float, 3> &q) {
            return std::fabs(p[0] - q[0]) < reach && std::fabs(p[1] - q[1]) < reach && std::fabs(p[2] - q[2]) < reach;
        };
        for (const auto &point : known.points) {
            int   best = -1;
            float nearest = 1.0f;
            for (std::size_t v = 0; v < visual.vertices.size(); v++) {
                const float *p = visual.vertices[v].position;
                if (close(p, point)) {
                    const float d = std::fabs(p[0] - point[0]) + std::fabs(p[1] - point[1]) + std::fabs(p[2] - point[2]);
                    if (d < nearest) {
                        nearest = d;
                        best = static_cast<int>(v);
                    }
                }
            }
            if (best < 0) {
                break;
            }
            map.push_back(best);
        }
        if (map.size() != known.points.size() || !std::ranges::all_of(visual.vertices, [&](const gfx::Vertex3D &v) {
                return std::ranges::any_of(known.points, [&](const auto &q) { return close(v.position, q); });
            })) {
            continue;
        }
        std::vector<Fine> *file = FineOf(known.weapon);
        if (file == nullptr || known.mesh >= file->size()) {
            return;
        }
        auto look = std::make_shared<WeaponLook>();
        look->weapon = known.weapon;
        look->file = file;
        look->mesh = known.mesh;
        look->bends = known.bends;
        look->map = std::move(map);
        look->rest = known.points;
        look->now = known.points;
        for (int l = 0; l < kLevels; l++) {
            Level        &level = (*file)[known.mesh][l];
            Draw3DVisual &fine = look->levels[l];
            if (level.mesh == gfx::kNullMesh && !known.bends) {
                level.mesh = gfx::CreateMesh(level.vertices, level.indices);
            }
            fine.mesh = known.bends ? gfx::CreateMesh(level.vertices, level.indices) : level.mesh;
            fine.strips = {visual.strips[0]};
            fine.strips[0].first_index = 0;
            fine.strips[0].index_count = static_cast<std::uint32_t>(level.indices.size());
            fine.weapon_look = look.get();
        }
        if (Log()) {
            std::fprintf(stderr, "weapons: %s mesh %u found, %zu points -> %zu triangles\n", known.weapon.c_str(), known.mesh, known.points.size(),
                         (*file)[known.mesh][0].indices.size() / 3);
        }
        visual.weapon = std::move(look);
        return;
    }
    if (Log()) {
        std::fprintf(stderr, "weapons: a model with the texture %s is none of ours (%zu vertices)\n", visual.strips[0].texture_name.c_str(),
                     visual.vertices.size());
    }
}

const Draw3DVisual &WeaponLookPick(const Draw3DVisual &visual, const float model[4][4], const RenderInfo &info) {
    WeaponLook *look = visual.weapon.get();
    if (look == nullptr || ConfigGet().weapon_models == 0 || !gfx::WeaponMapsSupported() || MapsOf(look->weapon) == nullptr) {
        return visual;
    }
    float d = 0.0f;
    for (int a = 0; a < 3; a++) {
        const float e = info.view_position[a] - model[3][a];
        d += e * e;
    }
    d = std::sqrt(d);
    // Where each level gives way to the next, in the game's units (a character is about 17 tall); no flicker at the line.
    constexpr float  kFar[kLevels - 1] = {130.0f, 420.0f};
    static const int held = [] {
        const char *text = std::getenv("KZ_WEAPONS_LOD");
        return text != nullptr ? std::clamp(std::atoi(text), 0, kLevels - 1) : -1;
    }();
    int level = 0;
    while (level < kLevels - 1 && d > kFar[level] * (look->level > level ? 0.92f : 1.0f)) {
        level++;
    }
    look->level = level = held >= 0 ? held : level;
    Draw3DVisual      &fine = look->levels[level];
    Draw3DStrip       &strip = fine.strips[0];
    const Draw3DStrip &from = visual.strips[0]; // the game may fade it
    std::memcpy(strip.diffuse, from.diffuse, sizeof(strip.diffuse));
    std::memcpy(strip.ambient, from.ambient, sizeof(strip.ambient));
    std::memcpy(strip.specular, from.specular, sizeof(strip.specular));
    if (look->bends) {
        bool moved = false;
        for (std::size_t i = 0; i < look->map.size(); i++) {
            const float *p = visual.vertices[look->map[i]].position;
            moved = moved || std::memcmp(p, look->now[i].data(), sizeof(float) * 3) != 0;
            std::memcpy(look->now[i].data(), p, sizeof(float) * 3);
        }
        if (moved) {
            look->stale.fill(true);
        }
        if (look->stale[level]) {
            static std::vector<gfx::Vertex3D> posed; // kept for its memory
            const Level                      &at_rest = (*look->file)[look->mesh][level];
            posed = at_rest.vertices;
            for (std::size_t v = 0; v < posed.size() && v < at_rest.follows.size(); v++) {
                for (int k = 0; k < 4; k++) {
                    const std::uint16_t c = at_rest.follows[v][k];
                    for (int a = 0; a < 3 && c < look->now.size(); a++) {
                        posed[v].position[a] += at_rest.share[v][k] * (look->now[c][a] - look->rest[c][a]);
                    }
                }
            }
            gfx::UpdateMeshVertices(fine.mesh, 0, posed);
            look->stale[level] = false;
        }
    }
    return fine;
}

void WeaponLookStrip(const Draw3DVisual &visual, gfx::MeshConstants &constants, gfx::TextureBinding &binding, const float model[4][4],
                     const RenderInfo &info) {
    const WeaponLook *look = visual.weapon_look;
    const Maps       *maps = look != nullptr ? MapsOf(look->weapon) : nullptr;
    if (maps == nullptr) {
        return;
    }
    binding.filter = gfx::Filter::Linear;
    constants.flags = (constants.flags & ~(kMeshRelief | 7u << kMeshReliefShift | 1u << 24)) | gfx::kMeshWeapon; // (no relief, no snow)
    constants.pad[0] = (maps->handle[0] & 0xFFFFu) | (maps->handle[1] & 0xFFFFu) << 16; // a handle's low half is its slot
    float eye[4] = {0.0f, 0.0f, 0.0f, gfx::WeaponPacked() ? 1.0f : 0.0f};               // the camera in the model's space, for what shines
    for (int a = 0; a < 3; a++) {
        const float size = model[a][0] * model[a][0] + model[a][1] * model[a][1] + model[a][2] * model[a][2];
        for (int k = 0; k < 3 && size > 1e-8f; k++) {
            eye[a] += model[a][k] * (info.view_position[k] - model[3][k]) / size;
        }
    }
    std::memcpy(constants.world_uv[1], eye, sizeof(eye));
}

void WeaponLookFrame() {
    g_frame++;
    if (g_frame % 64 != 0 || g_maps.size() <= 8) {
        return;
    }
    std::erase_if(g_maps, [](auto &entry) { // pictures nobody has held for half a minute leave the graphics card
        Maps &maps = entry.second;
        if (g_frame - maps.used < 1800 || maps.coming[0].valid() || maps.coming[1].valid()) {
            return false;
        }
        for (const gfx::TextureHandle handle : maps.handle) {
            if (handle != gfx::kNullTexture) {
                gfx::DestroyTexture(handle);
            }
        }
        return true;
    });
}

} // namespace dc::render
