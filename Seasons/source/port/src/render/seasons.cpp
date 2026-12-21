// Seasons mod: a calendar that runs on the save's Adventure Days, and season versions of the towns' textures.
// Spring is the game's own look. Summer deepens the greens, autumn turns them orange and red, winter covers
// them with snow (and dusts the ground). Norune, Matataki, Queens and Muska Lacka change (e01-e04 pictures), and so
// do Goro's clearing, Treant's clearing (dead and flooded) and Wise Owl Forest (see Turns): Yellow Drops on the
// moon, interiors and the other dungeons (the Dark Heaven Castle too) stay as they are.

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "data/data_read.hpp"
#include "editloop.hpp"
#include "gfx/gfx.hpp"
#include "language.h"
#include "mainselect.hpp"
#include "mglib.hpp"
#include "platform/png_image.hpp"
#include "rect.hpp"
#include "render/draw2d.hpp"
#include "savedata.hpp"
#include "snd.hpp"
#include "texture.hpp"
#include "textureanime.hpp"

namespace dc::game {
extern CTextureAnime TexAnime; // editloop.cpp: the town's texture animation
}

namespace dc::render {

namespace {

using Json = nlohmann::json;

constexpr int kDaysPerSeason = 10; // Adventure Days; a town day is 3-6 minutes, a dungeon floor an hour of it

enum Season { kSpring, kSummer, kAutumn, kWinter };

// Snow builds up over winter's first days and melts over spring's, in eighths. A picture's "look" is a plain season
// (0-3), or season + 4 * (eighths + 1) in winter and while spring's snow melts (LookNow).
constexpr int kSnowSteps = 8;

float SnowDepthNow();

struct Made {
    int                season = -1;
    std::string        document;
    gfx::TextureHandle texture = gfx::kNullTexture;
};

using Levels = std::vector<std::string>; // a picture's PNGs, biggest first

// Texture name -> the document its picture was last loaded from (SeasonSource, from texture.cpp). Names repeat
// between places with different pictures (Treant's clearing has its own e01b23 and d02b01), so the picture is
// always read from the document the place loaded.
std::unordered_map<std::string, std::string>                               g_document;
std::unordered_map<std::string, std::unordered_map<std::string, Levels>>   g_pictures; // document -> name -> levels
std::unordered_map<std::string, Made>                                      g_made;
std::uint64_t                                                              g_generation = ~0ull;

std::string Lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return std::tolower(c); });
    return out;
}

void ForgetJobs();

void Forget() {
    for (auto &[name, made] : g_made) {
        if (made.texture != gfx::kNullTexture) {
            gfx::DestroyTexture(made.texture);
        }
    }
    g_made.clear();
    g_pictures.clear();
    ForgetJobs();
}

void Refresh() {
    if (g_generation != dc::data::DataReadGeneration()) { // first use, or a live reload changed the data
        g_generation = dc::data::DataReadGeneration();
        Forget();
    }
}

const Levels *PictureLevels(const std::string &document, const std::string &name) {
    auto [pictures, fresh] = g_pictures.try_emplace(document);
    if (fresh) {
        std::vector<std::uint8_t> bytes;
        const Json json = dc::data::DataReadReadFile(document, bytes) ? Json::parse(bytes.begin(), bytes.end(), nullptr, false)
                                                                      : Json();
        if (json.is_object() && json.contains("entries") && json["entries"].is_array()) {
            for (const Json &entry : json["entries"]) {
                if (!entry.is_object() || !entry.contains("pictures") || !entry["pictures"].is_array() ||
                    entry["pictures"].empty() || !entry["pictures"][0].is_object()) {
                    continue;
                }
                Levels levels;
                for (const Json &level : entry["pictures"][0].value("levels", Json::array())) {
                    if (level.is_string()) {
                        levels.push_back(level.get<std::string>());
                    }
                }
                if (!levels.empty()) {
                    pictures->second[Lower(entry.value("name", ""))] = std::move(levels);
                }
            }
        }
    }
    const auto found = pictures->second.find(name);
    return found == pictures->second.end() ? nullptr : &found->second;
}

enum Turn { kStays, kTurns, kDeadTurns };

// Which pictures change with the season, by the place they were loaded for. Yellow Drops (e05), interiors
// (gedit/interior), figures (chara/), effects, skies and every other dungeon stay as they are.
Turn Turns(const std::string &name, const std::string &document) {
    if (name.size() < 4 || name[3] == 's') { // e01s.., s03s..: skies
        return kStays;
    }
    // e01b.. ground and backdrop, e01t.. the town's parts (houses, trees), wherever a map draws with them (Brownboo)
    const bool town_name =
        name[0] == 'e' && name[1] == '0' && name[2] >= '1' && name[2] <= '4' && (name[3] == 'b' || name[3] == 't');
    const std::size_t slash = document.rfind('/');
    if (document.starts_with("textures/gedit/") && document.find('/', 15) == slash) { // a map's own folder
        if (document.starts_with("textures/gedit/s04/")) { // Brownboo: a village in a cave, no weather reaches it
            return kStays;
        }
        if (town_name) {
            return kTurns;
        }
        const std::string_view map = std::string_view(document).substr(15, slash - 15);
        const std::string_view file = std::string_view(document).substr(slash + 1);
        if (file.starts_with("effect") || file.starts_with("lensfler")) {
            return kStays;
        }
        if (map == "s01" || map == "s47" || map == "s03") { // Goro's clearing, Treant's clearing once flooded
            return kTurns;
        }
        if (map == "s23") { // Treant's clearing before the water comes back: dead wood and dry earth
            return kDeadTurns;
        }
        return kStays;
    }
    // Wise Owl Forest, the one dungeon under the open sky: its floors' own pictures
    if (dc::game::MapNo == 201 && document.starts_with("textures/dun/mpd_pack/d02")) {
        return kTurns;
    }
    return kStays;
}

Turn TurnsNow(std::string_view texture_name, std::string &name) {
    name = Lower(texture_name);
    const auto document = g_document.find(name);
    return document == g_document.end() ? kStays : Turns(name, document->second);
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

// Autumn on bare earth: a fallen leaf in about a third of the cells of a 20 x 20 grid over the picture (whole cells,
// so it still tiles and every mip level has the same leaves). u, v: 0..1 across the picture. True with its colour.
bool FallenLeaf(float u, float v, float out[3]) {
    constexpr float kCells = 20.0f;
    const float     gx = u * kCells, gy = v * kCells;
    const int       cx = static_cast<int>(gx), cy = static_cast<int>(gy);
    if (Lattice(cx, cy + 4099) >= 0.35f) {
        return false;
    }
    const float angle = 6.2831853f * Lattice(cx + 5, cy + 9);
    const float dx = gx - cx - (0.3f + 0.4f * Lattice(cx + 17, cy)), dy = gy - cy - (0.3f + 0.4f * Lattice(cx, cy + 31));
    const float a = dx * std::cos(angle) + dy * std::sin(angle), b = dy * std::cos(angle) - dx * std::sin(angle);
    const float r = a * a / (0.2f * 0.2f) + b * b / (0.1f * 0.1f); // an oval leaf, inside its cell
    if (r >= 1.0f) {
        return false;
    }
    const float t = Lattice(cx + 3, cy + 7); // rust red to gold
    FromHsv(8 + 34 * t, 0.78f, (0.48f + 0.3f * t) * (0.85f + 0.15f * (1 - r)), out);
    return true;
}

// One level of a picture (rgba, w x h, renderer alpha) in place. `ground`: an e0Nb texture. `desert`: Muska Lacka,
// whose palms and agaves stay as they are all year (only the sand gets a winter dusting). `earth`: the packed earth
// of Norune's house mounds (e01t03), which turns as a whole: drier in summer, fallen leaves in autumn, snow in winter.
// `dead`: Treant's clearing before the flood, nothing green to turn: sun-bleached in summer, damp and dark in
// autumn (no leaves: its trees have none), snow in winter like any other place.
// `look`: the season, or with the snow's depth (LookNow); a plain winter takes the depth lying now.
void Paint(std::vector<std::uint8_t> &rgba, int w, int h, int look, bool ground, bool desert, bool earth, bool dead) {
    const int   season = look % 4;
    const float depth = look >= 4 ? static_cast<float>(look / 4 - 1) / kSnowSteps : season == kWinter ? SnowDepthNow() : 0.0f;
    const bool  snowy = season == kWinter || depth > 0.0f;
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
            float       amount = earth || dead ? 1.0f : leaf;
            // Winter starts from autumn's colours, which fade under the snow as it deepens; spring's snow melts off the
            // game's own colours.
            const int   colours = season == kWinter ? kAutumn : season;
            if (snowy) {
                for (int i = 0; i < 3; i++) {
                    out[i] = c[i];
                }
            }
            if (snowy && colours == kSpring) {
                amount = 0.0f;
            } else if ((earth || dead) && colours == kSummer) {
                FromHsv(hue - 5, sat * 0.72f, std::min(1.0f, val * 1.1f), out); // sun-baked: paler, drier
            } else if ((earth || dead) && colours == kAutumn) {
                if (dead || !FallenLeaf((x + 0.5f) / w, (y + 0.5f) / h, out)) {
                    FromHsv(hue - 6, std::min(1.0f, sat * 1.1f), val * 0.92f, out); // damp, a little darker
                }
            } else if (colours == kSummer) {
                FromHsv(hue + 6, std::min(1.0f, sat * 1.25f), val * 0.86f, out); // deeper, lusher green
            } else if (colours == kAutumn) {
                const float n = Noise(x * patch, y * patch);
                // trees: red to gold; ground grass: dry tan to rust
                FromHsv(ground ? 26 + 16 * n : 8 + 38 * n, std::min(1.0f, sat * (ground ? 0.85f : 1.15f)), val, out);
            }
            if (snowy) {
                float base[3];
                for (int i = 0; i < 3; i++) {
                    base[i] = c[i] + (out[i] - c[i]) * amount * (1.0f - depth);
                }
                const float l = 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2];
                const float shade = std::clamp(0.86f + 0.7f * (l - average), 0.62f, 1.0f);
                const float snow[3] = {0.84f, 0.87f, 0.93f};
                for (int i = 0; i < 3; i++) {
                    out[i] = snow[i] * shade;
                }
                if (earth) { // the mound under snow, thinner where the wind takes it
                    amount = 0.6f + 0.35f * Noise(x * patch * 2, y * patch * 2);
                } else if (!ground) { // evergreens keep their green under patches of snow; walls, roofs and trunks frost over
                    const float n = Noise(x * patch * 2, y * patch * 2);
                    amount = std::max(leaf * (0.25f + 0.4f * n), 0.14f + 0.2f * n);
                } else { // a dusting on paths and soil too, thicker in drifts
                    amount = std::max(leaf, 0.2f + 0.3f * Noise(x * patch * 2, y * patch * 2));
                }
                // It settles in patches first (the low spots of a broad noise), thin, and lies whole and full when deep;
                // the first patches to settle are the last to melt.
                const float spot = 0.7f * Noise(x * patch * 0.5f, y * patch * 0.5f) + 0.3f * Noise(x * patch * 2, y * patch * 2);
                amount *= Smooth(0.0f, 0.12f, depth * 1.6f - 0.05f - spot) * (0.55f + 0.45f * depth);
                for (int i = 0; i < 3; i++) {
                    c[i] = base[i];
                }
            }
            for (int i = 0; i < 3; i++) {
                p[i] = static_cast<std::uint8_t>(std::clamp(c[i] + (out[i] - c[i]) * amount, 0.0f, 1.0f) * 255 + 0.5f);
            }
        }
    }
}

// A picture being repainted. Its files are read on the game's own thread, as all files are; hands unpack and paint it
// while the place still loads, so the frame that first draws it only uploads it.
struct Level {
    std::vector<std::uint8_t> png, rgba; // the file, or the picture already painted
    int                       w = 0, h = 0;
};

struct Job {
    int                                    season = 0;
    std::string                            name, document;
    bool                                   dead = false;
    std::size_t                            bytes = 0; // about what it holds
    std::vector<Level>                     files;
    std::vector<std::vector<std::uint8_t>> levels;
    int                                    width = 0, height = 0;
    bool                                   done = false; // under Work::mutex
};

struct Work {
    std::mutex                       mutex;
    std::condition_variable          more, finished;
    std::deque<std::shared_ptr<Job>> jobs;
    int                              hands = 0;
};
Work &g_work = *new Work; // never freed: the game may quit while they paint

std::unordered_map<std::string, std::shared_ptr<Job>> g_jobs; // by picture name, until drawn
std::deque<std::shared_ptr<Job>>                      g_order; // the same, oldest first
std::size_t                                           g_held = 0;
constexpr std::size_t                                 kHeldBytes = std::size_t{512} << 20; // a place's pictures, painted

void Run(Job &job) {
    for (auto &[png, rgba, w, h] : job.files) {
        const bool painted = !rgba.empty();
        if (!painted && !dc::platform::PngDecodeRgba(png, w, h, rgba)) {
            break;
        }
        if (job.levels.empty()) {
            job.width = w;
            job.height = h;
        } else if (w != std::max(1, job.width >> job.levels.size()) || h != std::max(1, job.height >> job.levels.size())) {
            break; // an HD level 0 over old-size mips: the HD levels are enough
        }
        if (!painted) {
            Paint(rgba, w, h, job.season, job.name[3] == 'b', job.name.starts_with("e04"), job.name == "e01t03", job.dead);
        }
        job.levels.push_back(std::move(rgba));
    }
    job.files.clear();
}

void Hand() {
    for (;;) {
        std::shared_ptr<Job> job;
        {
            std::unique_lock lock(g_work.mutex);
            g_work.more.wait(lock, [] { return !g_work.jobs.empty(); });
            job = std::move(g_work.jobs.front());
            g_work.jobs.pop_front();
        }
        Run(*job);
        const std::lock_guard lock(g_work.mutex);
        job->done = true;
        g_work.finished.notify_all();
    }
}

void Drop(const std::shared_ptr<Job> job) { // a copy: the lists below hold the caller's
    g_held -= job->bytes;
    std::erase(g_order, job);
    g_jobs.erase(job->name);
    const std::lock_guard lock(g_work.mutex);
    std::erase(g_work.jobs, job);
}

void ForgetJobs() {
    while (!g_order.empty()) {
        Drop(g_order.front());
    }
}

// The job that paints this picture for the season, started now if none is.
std::shared_ptr<Job> Start(const std::string &name, const std::string &document, int season, bool dead) {
    if (const auto found = g_jobs.find(name); found != g_jobs.end()) {
        if (found->second->season == season && found->second->document == document) {
            return found->second;
        }
        Drop(found->second);
    }
    const Levels *levels = PictureLevels(document, name);
    if (levels == nullptr) {
        return nullptr;
    }
    auto job = std::make_shared<Job>();
    job->season = season;
    job->name = name;
    job->document = document;
    job->dead = dead;
    const std::string folder = document.substr(0, document.rfind('/') + 1);
    for (const std::string &level : *levels) {
        Level file;
        if (!dc::data::DataReadReadFile(folder + level, file.png)) {
            break;
        }
        if (file.png.size() > 24) { // width and height, from the PNG's header
            const auto word = [&](int at) { return std::size_t{file.png[at + 2]} << 8 | file.png[at + 3]; };
            job->bytes += word(16) * word(20) * 4;
        }
        job->files.push_back(std::move(file));
    }
    while (!g_order.empty() && g_held + job->bytes > kHeldBytes) {
        Drop(g_order.front()); // loaded but not drawn: painted again if it ever is
    }
    g_held += job->bytes;
    g_order.push_back(job);
    g_jobs[name] = job;
    const std::lock_guard lock(g_work.mutex);
    g_work.jobs.push_back(job);
    if (g_work.hands < 6) {
        g_work.hands++;
        std::thread(Hand).detach();
    }
    g_work.more.notify_one();
    return job;
}

bool Finished(const Job &job) {
    const std::lock_guard lock(g_work.mutex);
    return job.done;
}

gfx::TextureHandle Make(const std::shared_ptr<Job> &job, const gfx::TextureInfo &original) {
    {
        std::unique_lock lock(g_work.mutex);
        if (const auto waiting = std::ranges::find(g_work.jobs, job); waiting != g_work.jobs.end()) {
            g_work.jobs.erase(waiting); // wanted now: next in line
            g_work.jobs.push_front(job);
        }
        g_work.finished.wait(lock, [&] { return job->done; });
    }
    if (job->levels.empty()) {
        return gfx::kNullTexture;
    }
    gfx::TextureDesc desc;
    desc.width = static_cast<std::uint32_t>(job->width);
    desc.height = static_cast<std::uint32_t>(job->height);
    desc.mip_levels = static_cast<std::uint32_t>(job->levels.size());
    desc.has_alpha = original.has_alpha;
    if (original.width != desc.width || original.height != desc.height) {
        desc.logical_width = original.width;
        desc.logical_height = original.height;
    }
    const gfx::TextureHandle texture = gfx::CreateTexture(desc);
    for (std::size_t i = 0; texture != gfx::kNullTexture && i < job->levels.size(); i++) {
        gfx::UpdateTextureNow(texture, static_cast<std::uint32_t>(i), 0, 0, std::max(1, job->width >> i),
                              std::max(1, job->height >> i), job->levels[i].data());
    }
    return texture;
}

// The town's texture animation (texanime.cfg: Matataki's waterfall and streams, Norune's river) copies into these
// every frame; a still season copy drawn in their place would freeze the water.
bool Animated(std::string_view texture_name) {
    std::string               name(texture_name);
    const dc::game::CTexture *texture = dc::game::TexManager.GetTexture(name.data(), -1);
    if (texture == nullptr) {
        return false;
    }
    for (const dc::game::CTexAnimeData *record : dc::game::TexAnime.first) {
        for (; record != nullptr; record = record->next) {
            if ((record->second_texture.tex0 & 0x3FFF) == (texture->tex0 & 0x3FFF)) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

int SeasonNow();

namespace {

// KZ_SEASON=spring|summer|autumn|winter (or 0-3) holds one season, to look at it, as it stands in its middle (deep snow
// in winter, none left in spring); KZ_SNOW_DEPTH=0..1 holds the snow's depth too. Asked for every part drawn and reading
// the environment is slow, so they are read again ten times a second (Dev Tools' season command changes them in play).
struct Held {
    int   season = -1; // -1: the calendar's
    float depth = -1.0f;
};

const Held &HeldNow() {
    using Clock = std::chrono::steady_clock;
    thread_local Clock::time_point read;
    thread_local Held              held;
    if (const auto now = Clock::now(); read == Clock::time_point() || now - read > std::chrono::milliseconds(100)) {
        const char            *forced = std::getenv("KZ_SEASON");
        const std::string_view s(forced != nullptr ? forced : "");
        const char            *depth = std::getenv("KZ_SNOW_DEPTH");
        read = now;
        held.season = s.empty() ? -1 : s == "summer" || s == "1" ? kSummer : s == "autumn" || s == "fall" || s == "2" ? kAutumn : s == "winter" || s == "3" ? kWinter : kSpring;
        held.depth = depth != nullptr && *depth != '\0' ? std::clamp(static_cast<float>(std::atof(depth)), 0.0f, 1.0f) : -1.0f;
    }
    return held;
}

// Days into the season, with the time of day: the Adventure Day turns at 3 am (the save's clock runs 0-12 over a day,
// and turns the day at 8.5).
float SeasonTime() {
    const float since = std::fmod(dc::game::SaveData->GetNowTime() - 8.5f + 24.0f, 12.0f) / 12.0f;
    return static_cast<float>(dc::game::SaveData->GetDay() % kDaysPerSeason) + since;
}

// How deep the snow lies, 0..1: none on the first morning of winter, building over its first three days while it keeps
// snowing (the Weather mod makes sure it does), lying whole from the fourth; it melts over spring's first two and a half.
float SnowDepthNow() {
    const Held &held = HeldNow();
    if (held.depth >= 0.0f) {
        return held.depth;
    }
    const int season = SeasonNow();
    if (held.season >= 0 || dc::game::SaveData == nullptr) {
        return season == kWinter ? 1.0f : 0.0f;
    }
    const float t = SeasonTime();
    return season == kWinter ? Smooth(0.15f, 3.5f, t) : season == kSpring ? 1.0f - Smooth(0.0f, 2.5f, t) : 0.0f;
}

// The look the places show now (see kSnowSteps): kSpring is the game's own.
int LookNow() {
    const int season = SeasonNow();
    if (season != kWinter && season != kSpring) {
        return season;
    }
    const int step = static_cast<int>(std::lround(SnowDepthNow() * kSnowSteps));
    return season == kSpring && step == 0 ? kSpring : season + 4 * (step + 1);
}

} // namespace

int SeasonNow() {
    if (const int held = HeldNow().season; held >= 0) {
        return held;
    }
    if (dc::game::SaveData == nullptr) {
        return kSpring;
    }
    return dc::game::SaveData->GetDay() / kDaysPerSeason % 4;
}

// Modern Grass & Relief, Weather: how deep the snow lies now, 0..1.
float SeasonSnowDepth() {
    return SnowDepthNow();
}

// Weather: how surely it snows now, 0..1. Winter's first snow begins a few hours into its first day and keeps falling
// while it builds, to the fourth day; after that the weather is the season's own again.
float SeasonSnowFalling() {
    if (SeasonNow() != kWinter || HeldNow().season >= 0 || HeldNow().depth >= 0.0f || dc::game::SaveData == nullptr) {
        return 0.0f;
    }
    const float t = SeasonTime();
    return Smooth(0.05f, 0.3f, t) * (1.0f - Smooth(3.0f, 3.6f, t));
}

// The picture of `texture_name` is the one `document` describes (textures/gedit/s23/s2302_img-....json), unless a place
// loaded one of that name itself: towns share e01b24, and a second one would be painted while the game waits.
void SeasonSource(std::string_view texture_name, std::string_view document) {
    g_document.try_emplace(Lower(texture_name), document);
}

// texture.cpp: it was just loaded for the place coming up. Its painting starts now, on threads.
void SeasonLoaded(std::string_view texture_name, std::string_view document) {
    g_document[Lower(texture_name)] = std::string(document);
    const int season = LookNow();
    if (season == kSpring) {
        return;
    }
    Refresh();
    const std::string from(document);
    std::string       key;
    const Turn        turn = TurnsNow(texture_name, key);
    const auto        made = g_made.find(key);
    if (turn != kStays && (made == g_made.end() || made->second.season != season || made->second.document != from)) {
        Start(key, from, season, turn == kDeadTurns);
    }
}

void SeasonBinding(std::string_view texture_name, gfx::TextureBinding &binding) {
    // KZ_SEASON_BANNER=1 shows the "Adventure Day" banner over and over, to look at the season line under it.
    static const bool banner = std::getenv("KZ_SEASON_BANNER") != nullptr;
    if (banner && dc::game::draw_day_flag == 0) {
        dc::game::EdStartDrawDay();
    }
    const int season = LookNow(); // with the snow's depth
    if (season == kSpring) {
        return;
    }
    std::string name;
    const Turn  turn = TurnsNow(texture_name, name);
    if (turn == kStays) {
        return;
    }
    if (name.starts_with("e04") && season % 4 == kSpring) { // Muska Lacka: its night frost is gone by spring
        return;
    }
    if (season % 4 == kWinter && name.starts_with("e04")) { // Muska Lacka: frost only on desert nights (19:00-6:00)
        const float hour = dc::game::EdGetClock();
        if (hour >= 6.0f && hour < 19.0f) {
            return;
        }
    }
    Refresh();
    const std::string &document = g_document[name];
    Made              &made = g_made[name];
    if (made.season != season || made.document != document) {
        const auto original = gfx::GetTextureInfo(binding.texture);
        const auto job = original && !Animated(texture_name) ? Start(name, document, season, turn == kDeadTurns) : nullptr;
        // The season turned while he stands here: the old look stays until the new one is painted.
        if (job == nullptr || made.season < 0 || made.document != document || Finished(*job)) {
            if (made.texture != gfx::kNullTexture) {
                gfx::DestroyTexture(made.texture);
            }
            made.texture = job != nullptr ? Make(job, *original) : gfx::kNullTexture;
            made.season = season;
            made.document = document;
            if (job != nullptr) {
                Drop(job);
            }
        }
    }
    if (made.texture != gfx::kNullTexture) {
        binding.texture = made.texture;
        binding.palette = gfx::kNullTexture;
    }
}

// Winter: snow lies on whatever faces the sky in the places that turn (not Muska Lacka): roofs, ledges, treetops. The
// shader whitens a surface by how much it faces up (mesh.vert and draw_body.glsl, patched by
// patches/with/Modern Grass & Relief/winter_snow.patch, which builds on that mod's per-pixel normal). The draw's
// specular carries "up" in the object's own space and the snow's depth: mesh.vert never reads specular otherwise
// (prog0 draws have their own constants). The towns' ground (e0Nb) keeps the dusting of its season texture, Muska
// Lacka (e04) gets none, and figures (Toan, villagers) are never named e0N.
void SeasonSnow(std::string_view texture_name, const float model[4][4], gfx::MeshConstants &constants) {
    constexpr std::uint32_t kMeshSnow = 1u << 24; // mesh.vert kSnow
    std::string             name;
    // A lamp's light lying on the ground is drawn without fog, at full brightness: snow there would shine in the night.
    const float             depth = (constants.flags & gfx::kMeshFog) != 0 ? SnowDepthNow() : 0.0f;
    if (depth <= 0.0f || TurnsNow(texture_name, name) == kStays || name[3] == 'b' || name.starts_with("e04")) {
        return;
    }
    // model is column-major (model[column][row]): the world height of an object-space normal n is
    // model[0][1]*n.x + model[1][1]*n.y + model[2][1]*n.z, so that row is the sky's direction in object space.
    const float up[3] = {model[0][1], model[1][1], model[2][1]};
    const float length = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
    if (length < 1e-6f) {
        return;
    }
    for (int axis = 0; axis < 3; axis++) {
        constants.specular[axis] = up[axis] / length;
    }
    constants.specular[3] = depth; // the shader lets it settle in patches first (winter_snow.patch)
    constants.flags |= kMeshSnow;
}

} // namespace dc::render

namespace dc::game {

// Seasons mod: "Summer • Day 3" under the "Adventure Day" banner, in its lettering. The season names come
// from data/textures/seasons/season_words.png (rows of 32 texels, made by tools/season_words.py); the dot,
// digits and "Day" from the banner's own sheet.
// center_x/top in the 640x448 UI, scale of the banner sheet's size.
void SeasonDayLineAt(CTexture *sheet, int alpha, int center_x, int top, float scale) {
    struct Words {
        gfx::TextureHandle texture = gfx::kNullTexture;
        int                width[5] = {}; // logical texels of each row: Spring, Summer, Autumn, Winter, Day
    };
    static const Words words = [] {
        Words w;
        std::vector<std::uint8_t> bytes, rgba;
        int                       width = 0, height = 0;
        if (!dc::data::DataReadReadFile("textures/seasons/season_words.png", bytes) ||
            !dc::platform::PngDecodeRgba(bytes, width, height, rgba) || width < 256 || height < 5 * width / 8) {
            std::fprintf(stderr, "seasons: textures/seasons/season_words.png missing, no season under the day\n");
            return w;
        }
        const int scale = width / 256, row = 32 * scale;
        for (int r = 0; r < 5; r++) {
            for (int y = r * row; y < (r + 1) * row; y++) {
                for (int x = width - 1; x >= 0; x--) {
                    if (rgba[(static_cast<std::size_t>(y) * width + x) * 4 + 3] > 8) {
                        w.width[r] = std::max(w.width[r], x / scale + 1);
                        break;
                    }
                }
            }
        }
        gfx::TextureDesc desc;
        desc.width = static_cast<std::uint32_t>(width);
        desc.height = static_cast<std::uint32_t>(height);
        desc.logical_width = 256;
        desc.logical_height = static_cast<std::uint32_t>(height / scale);
        w.texture = gfx::CreateTexture(desc);
        if (w.texture != gfx::kNullTexture) {
            gfx::UpdateTextureNow(w.texture, 0, 0, 0, desc.width, desc.height, rgba.data());
        }
        return w;
    }();
    if (words.texture == gfx::kNullTexture || SaveData == nullptr || alpha <= 0) {
        return;
    }

    const float     kScale = scale;
    const int       kTop = top;
    const int       season = dc::render::SeasonNow();
    const int       day = SaveData->GetDay() % dc::render::kDaysPerSeason + 1;
    const bool      english = LanguageCode == LANG_ENGLISH_US || LanguageCode == LANG_ENGLISH_UK;
    const CRect_i_  dot(0x64, 0x40, 0x10, 0x18);
    const CRect_i_  sheet_day(0xDD, 0x62, 0x22, 0x20); // the banner's own "Day" (English sheets only)
    const int       day_width = english ? sheet_day.width : words.width[4];
    const int       digits = day >= 10 ? 2 : 1;
    const int       width = words.width[season] + 12 + dot.width + day_width + 0xC + digits * 0x18;
    auto            px = [&](int v) { return static_cast<int>(static_cast<float>(v) * kScale + 0.5f); };
    int             x = center_x - px(width) / 2;
    const auto      a = static_cast<std::uint8_t>(std::clamp(alpha, 0, 0x80));

    auto word = [&](int row) { // a row of season_words.png at x
        const float x0 = static_cast<float>(x), x1 = x0 + static_cast<float>(px(words.width[row]));
        const float y0 = static_cast<float>(kTop) * render::draw2d::RowScale();
        const float y1 = static_cast<float>(kTop + px(0x20)) * render::draw2d::RowScale();
        const float v0 = static_cast<float>(row * 32), v1 = v0 + 32.0f, u1 = static_cast<float>(words.width[row]);
        const gfx::Vertex2D quad[4] = {
            render::draw2d::Vertex(x0, y0, 0.0f, 0.0f, v0, 0x80, 0x80, 0x80, a),
            render::draw2d::Vertex(x1, y0, 0.0f, u1, v0, 0x80, 0x80, 0x80, a),
            render::draw2d::Vertex(x1, y1, 0.0f, u1, v1, 0x80, 0x80, 0x80, a),
            render::draw2d::Vertex(x0, y1, 0.0f, 0.0f, v1, 0x80, 0x80, 0x80, a),
        };
        gfx::TextureBinding binding;
        binding.texture = words.texture;
        gfx::Draw2D(gfx::Primitive::Quads, quad, binding, render::draw2d::SpriteState());
        render::draw2d::RestoreTestZbuf();
        x += px(words.width[row]);
    };
    auto sprite = [&](const CRect_i_ &texel, int y) { // a cell of the banner's sheet at x
        set2DSprite(GetVif1Packet(), sheet, CRect_i_(x, kTop + px(y), px(texel.width), px(texel.height)), texel, a);
        x += px(texel.width);
    };

    word(season);
    x += px(6); // the dot sits between words here, not after a digit's own margin
    sprite(dot, 0);
    x += px(6);
    if (english) {
        sprite(sheet_day, 0);
    } else {
        word(4);
    }
    x += px(0xC);
    for (int n = digits - 1; n >= 0; n--) {
        const int v = n == 1 ? day / 10 : day % 10;
        sprite(CRect_i_(0x18 * (v % 5), 0x20 * (v / 5), 0x18, 0x20), -2);
    }
}

// Under the Adventure Day banner, a little smaller: it reads as its subtitle.
void SeasonDayLine(CTexture *sheet, int alpha) { SeasonDayLineAt(sheet, alpha, 0x140, 0x106, 0.8f); }

} // namespace dc::game
