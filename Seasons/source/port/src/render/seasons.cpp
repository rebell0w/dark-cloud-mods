// Seasons mod: a calendar that runs on the save's play time, and season versions of the towns' textures.
// Spring is the game's own look. Summer deepens the greens, autumn turns them orange and red, winter covers
// them with snow (and dusts the ground). Only Norune, Matataki, Queens and Muska Lacka change (textures/gedit/
// e01-e04): Yellow Drops on the moon, interiors and every dungeon (the Dark Heaven Castle too) stay as they are.

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "data/data_read.hpp"
#include "editloop.hpp"
#include "gfx/gfx.hpp"
#include "platform/png_image.hpp"
#include "savedata.hpp"

namespace dc::render {

namespace {

using Json = nlohmann::json;

constexpr int kFramesPerSeason = 60 * 60 * 60; // one hour of play (play time counts 60 a second)

enum Season { kSpring, kSummer, kAutumn, kWinter };

struct Source {
    std::string              folder; // textures/gedit/e01/
    std::vector<std::string> levels; // PNGs, biggest first
};

struct Made {
    int               season = -1;
    gfx::TextureHandle texture = gfx::kNullTexture;
};

std::unordered_map<std::string, Source> g_sources; // town texture name -> its picture
std::unordered_map<std::string, Made>   g_made;
std::uint64_t                           g_generation = ~0ull;

void Forget() {
    for (auto &[name, made] : g_made) {
        if (made.texture != gfx::kNullTexture) {
            gfx::DestroyTexture(made.texture);
        }
    }
    g_made.clear();
}

void Index() {
    g_sources.clear();
    for (const std::string &doc : dc::data::DataReadListFiles()) {
        // textures/gedit/e0N/<doc>.json, N 1-4, not sub-folders (chara)
        if (doc.size() < 20 || !doc.starts_with("textures/gedit/e0") || doc[17] < '1' || doc[17] > '4' ||
            doc[18] != '/' || !doc.ends_with(".json") || doc.find('/', 19) != std::string::npos) {
            continue;
        }
        std::vector<std::uint8_t> bytes;
        if (!dc::data::DataReadReadFile(doc, bytes)) {
            continue;
        }
        const Json json = Json::parse(bytes.begin(), bytes.end(), nullptr, false);
        if (json.is_discarded() || !json.contains("entries") || !json["entries"].is_array()) {
            continue;
        }
        for (const Json &entry : json["entries"]) {
            if (!entry.is_object() || !entry.contains("pictures") || !entry["pictures"].is_array() ||
                entry["pictures"].empty() || !entry["pictures"][0].is_object()) {
                continue;
            }
            std::string name = entry.value("name", "");
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::tolower(c); });
            // e01b.. ground and backdrop, e01t.. the town's parts (houses, trees); not e01s.. (sky)
            if (name.size() < 4 || (name[3] != 'b' && name[3] != 't')) {
                continue;
            }
            Source source{doc.substr(0, 19), {}};
            for (const Json &level : entry["pictures"][0].value("levels", Json::array())) {
                if (level.is_string()) {
                    source.levels.push_back(level.get<std::string>());
                }
            }
            if (!source.levels.empty()) {
                g_sources[name] = std::move(source);
            }
        }
    }
}

float Lattice(int x, int y) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
}

float Noise(float x, float y) { // smooth 0..1
    const int   ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    const float fx = x - ix, fy = y - iy;
    const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    const float a = Lattice(ix, iy) + (Lattice(ix + 1, iy) - Lattice(ix, iy)) * sx;
    const float b = Lattice(ix, iy + 1) + (Lattice(ix + 1, iy + 1) - Lattice(ix, iy + 1)) * sx;
    return a + (b - a) * sy;
}

void ToHsv(const float c[3], float &h, float &s, float &v) {
    const float mx = std::max({c[0], c[1], c[2]}), mn = std::min({c[0], c[1], c[2]}), d = mx - mn;
    v = mx;
    s = mx > 0 ? d / mx : 0;
    h = d <= 0 ? 0 : mx == c[0] ? 60 * std::fmod((c[1] - c[2]) / d + 6, 6.0f) : mx == c[1] ? 60 * ((c[2] - c[0]) / d + 2)
                                                                                         : 60 * ((c[0] - c[1]) / d + 4);
}

void FromHsv(float h, float s, float v, float c[3]) {
    for (int i = 0; i < 3; i++) {
        const float k = std::fmod((i == 0 ? 5 : i == 1 ? 3 : 1) + h / 60, 6.0f);
        c[i] = v - v * s * std::clamp(std::min(k, 4 - k), 0.0f, 1.0f);
    }
}

float Smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

// How much a colour is foliage: yellow-green to blue-green, not grey.
float Foliage(float h, float s) {
    return Smooth(0.10f, 0.22f, s) * Smooth(48, 68, h) * (1 - Smooth(160, 185, h));
}

// One level of a picture (rgba, w x h, renderer alpha) in place. `ground`: an e0Nb texture. `desert`: Muska Lacka,
// whose palms and agaves stay as they are all year (only the sand gets a winter dusting).
void Paint(std::vector<std::uint8_t> &rgba, int w, int h, int season, bool ground, bool desert) {
    const std::size_t count = static_cast<std::size_t>(w) * h;
    double            sum = 0;
    std::size_t       solid = 0;
    for (std::size_t i = 0; i < count; i++) {
        if (rgba[i * 4 + 3] >= 128) {
            sum += 0.3 * rgba[i * 4] + 0.59 * rgba[i * 4 + 1] + 0.11 * rgba[i * 4 + 2];
            solid++;
        }
    }
    const float average = solid ? static_cast<float>(sum / solid / 255.0) : 0.4f;
    const float patch = 16.0f / std::max(w, 1); // noise cells: a sixteenth of the picture
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            std::uint8_t *p = &rgba[(static_cast<std::size_t>(y) * w + x) * 4];
            float         c[3] = {p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f}, out[3];
            float         hue, sat, val;
            ToHsv(c, hue, sat, val);
            const float leaf = desert ? 0.0f : Foliage(hue, sat);
            float       amount = leaf;
            if (season == kSummer) {
                FromHsv(hue + 6, std::min(1.0f, sat * 1.25f), val * 0.86f, out); // deeper, lusher green
            } else if (season == kAutumn) {
                const float n = Noise(x * patch, y * patch);
                // trees: red to gold; ground grass: dry tan to rust
                FromHsv(ground ? 26 + 16 * n : 8 + 38 * n, std::min(1.0f, sat * (ground ? 0.85f : 1.15f)), val, out);
            } else {
                const float l = 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2];
                const float shade = std::clamp(0.86f + 0.7f * (l - average), 0.62f, 1.0f);
                const float snow[3] = {0.84f, 0.87f, 0.93f};
                for (int i = 0; i < 3; i++) {
                    out[i] = snow[i] * shade;
                }
                if (!ground) { // evergreens keep their green under patches of snow; walls, roofs and trunks frost over
                    const float n = Noise(x * patch * 2, y * patch * 2);
                    amount = std::max(leaf * (0.25f + 0.4f * n), 0.14f + 0.2f * n);
                } else { // a dusting on paths and soil too, thicker in drifts
                    amount = std::max(leaf, 0.2f + 0.3f * Noise(x * patch * 2, y * patch * 2));
                }
            }
            for (int i = 0; i < 3; i++) {
                p[i] = static_cast<std::uint8_t>(std::clamp(c[i] + (out[i] - c[i]) * amount, 0.0f, 1.0f) * 255 + 0.5f);
            }
        }
    }
}

gfx::TextureHandle Make(const std::string &name, const Source &source, int season,
                        const gfx::TextureInfo &original) {
    std::vector<std::vector<std::uint8_t>> levels;
    int                                    width = 0, height = 0;
    for (const std::string &level : source.levels) {
        std::vector<std::uint8_t> png, rgba;
        int                       w = 0, h = 0;
        if (!dc::data::DataReadReadFile(source.folder + level, png) || !dc::platform::PngDecodeRgba(png, w, h, rgba)) {
            break;
        }
        if (levels.empty()) {
            width = w;
            height = h;
        } else if (w != std::max(1, width >> levels.size()) || h != std::max(1, height >> levels.size())) {
            break; // an HD level 0 over old-size mips: the HD levels are enough
        }
        Paint(rgba, w, h, season, name[3] == 'b', name[2] == '4');
        levels.push_back(std::move(rgba));
    }
    if (levels.empty()) {
        return gfx::kNullTexture;
    }
    gfx::TextureDesc desc;
    desc.width = static_cast<std::uint32_t>(width);
    desc.height = static_cast<std::uint32_t>(height);
    desc.mip_levels = static_cast<std::uint32_t>(levels.size());
    desc.has_alpha = original.has_alpha;
    if (original.width != desc.width || original.height != desc.height) {
        desc.logical_width = original.width;
        desc.logical_height = original.height;
    }
    const gfx::TextureHandle texture = gfx::CreateTexture(desc);
    for (std::size_t i = 0; texture != gfx::kNullTexture && i < levels.size(); i++) {
        gfx::UpdateTextureNow(texture, static_cast<std::uint32_t>(i), 0, 0, std::max(1, width >> i),
                              std::max(1, height >> i), levels[i].data());
    }
    return texture;
}

} // namespace

int SeasonNow() {
    // KZ_SEASON=spring|summer|autumn|winter (or 0-3) holds one season, to look at it.
    if (const char *forced = std::getenv("KZ_SEASON"); forced != nullptr && *forced != '\0') {
        const std::string_view s(forced);
        return s == "summer" || s == "1" ? kSummer : s == "autumn" || s == "fall" || s == "2" ? kAutumn
                                                   : s == "winter" || s == "3"                 ? kWinter
                                                                                               : kSpring;
    }
    if (dc::game::SaveData == nullptr) {
        return kSpring;
    }
    return dc::game::SaveData->GetPlayTime() / kFramesPerSeason % 4;
}

void SeasonBinding(std::string_view texture_name, gfx::TextureBinding &binding) {
    if (texture_name.size() < 4 || texture_name[0] != 'e' || texture_name[1] != '0' || texture_name[2] < '1' ||
        texture_name[2] > '4') {
        return;
    }
    if (g_generation != dc::data::DataReadGeneration()) { // first use, or a live reload changed the data
        g_generation = dc::data::DataReadGeneration();
        Forget();
        Index();
    }
    const int season = SeasonNow();
    if (season == kSpring) {
        return;
    }
    if (season == kWinter && texture_name[2] == '4') { // Muska Lacka: frost only on desert nights (19:00-6:00)
        const float hour = dc::game::EdGetClock();
        if (hour >= 6.0f && hour < 19.0f) {
            return;
        }
    }
    std::string name(texture_name);
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::tolower(c); });
    const auto source = g_sources.find(name);
    if (source == g_sources.end()) {
        return;
    }
    Made &made = g_made[name];
    if (made.season != season) {
        if (made.texture != gfx::kNullTexture) {
            gfx::DestroyTexture(made.texture);
        }
        const auto original = gfx::GetTextureInfo(binding.texture);
        made.texture = original ? Make(name, source->second, season, *original) : gfx::kNullTexture;
        made.season = season;
    }
    if (made.texture != gfx::kNullTexture) {
        binding.texture = made.texture;
        binding.palette = gfx::kNullTexture;
    }
}

} // namespace dc::render
