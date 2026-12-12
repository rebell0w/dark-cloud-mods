// Remastered World Map mod: the map's place names show only once that place is unlocked.
//
// The mod's world map pictures (worldmap_11..16, one per story stage) carry no names. Its
// textures/commenu/world_map_labels/labels.json lists, per picture, each name as a small patch cut from the named
// version (dev\world_map_labels.py) and the same spot without it. Before the map is drawn (battlemenu.cpp
// LocalDrawWorldMap) the patches go into the loaded picture: the named one where TownOrDngPos[place].visited > 0,
// the test the map's own X marks use, the plain one elsewhere.

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

#include "data/data_read.hpp"
#include "gfx/gfx.hpp"
#include "platform/png_image.hpp"
#include "render/draw3d.hpp"
#include "texture.hpp"

namespace dc::game {

namespace {

constexpr const char *kFolder = "textures/commenu/world_map_labels/";

struct Patch {
    int                       place = 0;
    int                       x = 0, y = 0, w = 0, h = 0;
    std::vector<std::uint8_t> named, plain; // RGBA
};

std::unordered_map<std::string, std::vector<Patch>> g_patches; // picture name -> its name patches
std::uint32_t                                       g_size = 0; // the pictures' size in pixels (2048)
std::uint64_t                                       g_generation = ~0ull;
gfx::TextureHandle                                  g_done_texture = gfx::kNullTexture;
int                                                 g_done_unlocked = -1;

bool Png(const std::string &file, int &w, int &h, std::vector<std::uint8_t> &rgba) {
    std::vector<std::uint8_t> bytes;
    return dc::data::DataReadReadFile(kFolder + file, bytes) && dc::platform::PngDecodeRgba(bytes, w, h, rgba);
}

void Load() {
    g_patches.clear();
    g_size = 0;
    std::vector<std::uint8_t> bytes;
    if (!dc::data::DataReadReadFile(std::string(kFolder) + "labels.json", bytes)) {
        return; // the mod's data is not there: nothing to do
    }
    const nlohmann::json json = nlohmann::json::parse(bytes.begin(), bytes.end(), nullptr, false);
    if (!json.is_object() || !json.contains("labels") || !json["labels"].is_array()) {
        std::fprintf(stderr, "world map labels: bad labels.json\n");
        return;
    }
    g_size = json.value("size", 0u);
    for (const auto &entry : json["labels"]) {
        Patch      patch;
        const auto file = entry.value("file", std::string());
        patch.place = entry.value("place", -1);
        patch.x = entry.value("x", -1);
        patch.y = entry.value("y", -1);
        int w2 = 0, h2 = 0;
        if (patch.place < 0 || patch.place >= 16 || patch.x < 0 || patch.y < 0 ||
            !Png(file, patch.w, patch.h, patch.named) || !Png(entry.value("plain", std::string()), w2, h2, patch.plain) ||
            w2 != patch.w || h2 != patch.h || patch.x + patch.w > static_cast<int>(g_size) ||
            patch.y + patch.h > static_cast<int>(g_size)) {
            std::fprintf(stderr, "world map labels: skipping %s\n", file.c_str());
            continue;
        }
        g_patches[entry.value("texture", std::string())].push_back(std::move(patch));
    }
}

// Puts one patch into the picture and its smaller mip levels, if it has any.
void Upload(gfx::TextureHandle texture, std::uint32_t mips, const Patch &patch, const std::vector<std::uint8_t> &rgba) {
    std::vector<std::uint8_t> level = rgba;
    int                       x = patch.x, y = patch.y, w = patch.w, h = patch.h;
    for (std::uint32_t mip = 0; mip < mips && w > 0 && h > 0; mip++) {
        gfx::UpdateTextureNow(texture, mip, x, y, w, h, level.data());
        const int                 nw = w / 2, nh = h / 2;
        std::vector<std::uint8_t> half(static_cast<std::size_t>(std::max(nw, 0)) * std::max(nh, 0) * 4);
        for (int j = 0; j < nh; j++) {
            for (int i = 0; i < nw; i++) {
                for (int c = 0; c < 4; c++) {
                    const auto at = [&](int xx, int yy) { return level[(static_cast<std::size_t>(yy) * w + xx) * 4 + c]; };
                    half[(static_cast<std::size_t>(j) * nw + i) * 4 + c] = static_cast<std::uint8_t>(
                        (at(2 * i, 2 * j) + at(2 * i + 1, 2 * j) + at(2 * i, 2 * j + 1) + at(2 * i + 1, 2 * j + 1) + 2) / 4);
                }
            }
        }
        level = std::move(half);
        x /= 2, y /= 2, w = nw, h = nh;
    }
}

} // namespace

// unlocked: bit N = world map place N is unlocked; -1 = the map's pictures were just loaded again.
void WorldMapLabels(int unlocked) {
    if (unlocked < 0) {
        g_done_texture = gfx::kNullTexture;
        return;
    }
    if (g_generation != dc::data::DataReadGeneration()) { // first use, or a live reload changed the data
        g_generation = dc::data::DataReadGeneration();
        g_done_texture = gfx::kNullTexture;
        Load();
    }
    for (const auto &[name, patches] : g_patches) {
        std::string    lookup = name;
        const int      handle = TexManager.GetTextureHandle(lookup.data(), -1);
        const auto ref = handle >= 0 ? dc::render::Draw3DResolveHandle(handle) : dc::render::PortTextureRef{};
        if (!ref.valid) {
            continue;
        }
        const gfx::TextureHandle texture = ref.binding.texture;
        if (texture == g_done_texture && unlocked == g_done_unlocked) {
            return;
        }
        const auto info = gfx::GetTextureInfo(texture);
        if (!info || info->format != gfx::TextureFormat::Rgba8 || info->pixel_width != g_size || info->pixel_height != g_size) {
            return; // not this mod's picture (another map mod, or HD Textures' loader is off)
        }
        for (const Patch &patch : patches) {
            Upload(texture, info->mip_levels, patch, (unlocked >> patch.place) & 1 ? patch.named : patch.plain);
        }
        g_done_texture = texture;
        g_done_unlocked = unlocked;
        return;
    }
}

} // namespace dc::game
