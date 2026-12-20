// Open World: the land between the towns, built from the player's own game data.
//
// Every town stands where the game's world map has it. Round them is one grid of ground (kStep units a square):
// rolling hills, mountains, a coast and the sea, the roads between the towns, woods. It wears the towns' own ground
// textures, blended from one region to the next. The towns seen from outside are their own ground models (the GROUND
// lines of gedit/<town>/mapinfo.cfg); the one that is loaded is left out, as the game draws it.
//
// Where a town's own ground ends the land meets it at its own height: each town's models are read into a map of how
// high they stand (Town::high), and the land bends to the edge of that. A road leaves a town through a cut in its
// hills or cliffs (RoadCut); open_world.cpp cuts the loaded town's models the same way.
//
// All of it is made once, on a thread, and kept while the game runs. KZ_WORLD_LOG=1 prints what was made.
#include "open_world.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include <nlohmann/json.hpp>

#include "data/data_read.hpp"
#include "camera.hpp"
#include "editarea.hpp"
#include "editground.hpp"
#include "editloop.hpp"
#include "gfx/gfx.hpp"
#include "mapparts.hpp"
#include "mglib.hpp"
#include "platform/png_image.hpp"
#include "render/draw3d.hpp"
#include "savedata.hpp"

namespace dc::game::openworld {

namespace {

using json = nlohmann::json;

constexpr float kPixel = 45.0f; // world units to a pixel of the world map (1018 x 1022)
constexpr float kMapX = 540.0f, kMapZ = 420.0f; // Norune there
constexpr float kStep = 50.0f;
constexpr int   kAcross = 730, kDown = 630; // grid squares
constexpr float kWest = (90.0f - kMapX) * kPixel, kNorth = (190.0f - kMapZ) * kPixel;
constexpr int   kChunk = 30; // squares to a side of what is drawn or left out together
constexpr float kPi = 3.14159265f;
constexpr float kFar = 1.0e9f;

constexpr float MapX(float px) { return (px - kMapX) * kPixel; }
constexpr float MapZ(float pz) { return (pz - kMapZ) * kPixel; }

// ---- The shape of the world ----------------------------------------------------------------------------------------

// How the land meets a town: at the height of the town's own edge, within `low`..`high`.
struct Setting {
    Place place;
    float low, high; // the land at its edge
    float blend;     // over this far it becomes the land round about
    float inside;    // its floor ends this far from its origin, where the land takes over (0: its walls say)
    std::vector<std::string_view> leave; // models (or parts of them) that are scenery for the town's own view only
    float arch[5]{}; // the way through under its gate: x from and to, z from and to, height
};
const std::vector<Setting> &Settings() { // never freed, like all that the thread uses: the game may end before it has
    static const std::vector<Setting> &s = *new std::vector<Setting>{
        {{0, "e01", 0.0f, 0.0f, 1200.0f}, 0.0f, 180.0f, 1000.0f, 0.0f, {"cube2__f"}},
        {{1, "e02", MapX(500), MapZ(600), 1600.0f}, 196.0f, 200.0f, 1000.0f, 0.0f, {"cube4__f"}},
        {{2, "e03", MapX(262), MapZ(480), 1800.0f}, 16.0f, 172.0f, 700.0f, 0.0f, {"kabe__s"}, {1490.0f, 1640.0f, 4.0f, 96.0f, 170.0f}},
        {{3, "e04", MapX(395), MapZ(740), 2100.0f}, 4.0f, 30.0f, 500.0f, 1000.0f, {"cube7__f", "waku__a01t"}},
        {{60, "s50", MapX(665), MapZ(520), 1300.0f}, -2.0f, -2.0f, 700.0f, 800.0f, {"s50s01"}},
    };
    return s;
}
constexpr int kQueens = 2, kMatataki = 1, kShaft = 60; // map numbers

// The coast, on the world map.
constexpr float kCoast[][2] = {
    {165, 240}, {215, 250}, {262, 212}, {310, 240}, {318, 300}, {340, 330}, {385, 295}, {428, 290}, {430, 245}, {500, 262}, {560, 265},
    {620, 285}, {660, 360}, {715, 430}, {790, 480}, {795, 550}, {830, 600}, {872, 690}, {845, 790}, {745, 855}, {640, 800}, {600, 858}, {470, 830},
    {420, 865}, {330, 850}, {268, 805}, {228, 770}, {290, 690}, {330, 650}, {250, 645}, {170, 625}, {118, 600}, {180, 545}, {237, 530}, {238, 440},
    {205, 425}, {215, 365}, {160, 300},
};

enum Layer : int { kGrass, kForest, kDry, kSand, kRock, kRoad, kLayers };

// A region of the world map: what grows there and how it rises.
struct Region {
    float x, z, rx, rz;
    float hills, peaks;
    float bowl; // 1: the peaks stand round its edge
    Layer layer;
    float trees;
    float tint[3];
};
constexpr Region kRegions[] = {
    {540, 355, 135, 130, 150, 1000, 1.0f, kGrass, 0.16f, {1.0f, 1.0f, 1.0f}},  // Norune
    {405, 440, 55, 120, 190, 420, 0.0f, kForest, 0.95f, {1.0f, 1.0f, 1.0f}},   // Wise Owl Forest
    {505, 610, 115, 90, 170, 800, 1.0f, kForest, 0.7f, {1.0f, 1.0f, 1.0f}},    // Matataki
    {270, 450, 120, 210, 150, 520, 0.4f, kDry, 0.03f, {1.12f, 0.98f, 0.82f}},  // Queens
    {430, 760, 210, 85, 120, 260, 0.6f, kSand, 0.0f, {1.0f, 1.0f, 1.0f}},      // Muska Lacka
    {665, 505, 65, 70, 170, 700, 1.0f, kRock, 0.12f, {1.0f, 1.0f, 0.95f}},     // the Demon Shaft
    {765, 690, 105, 150, 260, 1500, 0.0f, kRock, 0.0f, {0.62f, 0.52f, 0.68f}}, // under the Dark Heaven Castle
};

// The roads, on the world map or, with a place, in that town's own units. A road that begins or ends inside a town
// lies under the town's own floor there and comes up out of it before the cut begins.
struct Stop {
    int   place; // index in Settings, -1: the world map's pixels
    float x, z;
};
const std::vector<std::vector<Stop>> &Roads() {
    static const std::vector<std::vector<Stop>> &roads = *new std::vector<std::vector<Stop>>{
        // Norune's east pass, south to Matataki's gorge
        {{0, 715, 150}, {0, 900, 150}, {0, 1250, 190}, {0, 1900, 700}, {-1, 585, 480}, {-1, 560, 520}, {-1, 520, 545}, {1, 60, -1750}, {1, 50, -1480}, {1, 44, -1130}},
        // Norune's gate and the gorge behind it, through the Wise Owl Forest to Queens' gate
        {{0, -850, -345}, {0, -910, -322}, {0, -935, -240}, {0, -985, -168}, {0, -1060, -157}, {0, -1160, -157}, {0, -1450, -60}, {-1, 470, 440}, {-1, 425, 452}, {-1, 370, 450}, {-1, 330, 448}, {2, 2150, 20}, {2, 1750, 50}, {2, 1580, 50}},
        // From the road south, east to the Demon Shaft
        {{-1, 585, 480}, {-1, 620, 500}, {4, -1350, 0}, {4, -1100, 0}},
        // Round Matataki, to the desert
        {{1, 60, -1750}, {1, -900, -1900}, {1, -2100, -900}, {-1, 440, 640}, {-1, 420, 685}, {3, 620, -2750}, {3, 560, -2480}},
        // Queens' gate to the desert
        {{2, 2150, 20}, {-1, 324, 520}, {-1, 330, 575}, {-1, 332, 625}, {-1, 345, 690}, {3, -2500, -900}, {3, -2180, -800}},
        // The desert, east to the castle's land
        {{3, 2180, 200}, {3, 2500, 190}, {-1, 540, 745}, {-1, 610, 735}, {-1, 690, 700}},
        // The Demon Shaft, south to the castle's land
        {{-1, 620, 500}, {-1, 625, 560}, {-1, 660, 620}, {-1, 690, 700}},
        // Off to Brownboo's pit
        {{-1, 425, 452}, {-1, 408, 405}, {-1, 390, 369}},
    };
    return roads;
}
constexpr float kRoadHalf = 42.0f, kRise = 90.0f; // half its width; how far it takes to come out of a town's floor
static_assert(kPitX == MapX(385) && kPitZ == MapZ(360));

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

float Fractal(float x, float y, std::uint32_t seed, int octaves, bool ridged) {
    float sum = 0.0f, amp = 0.5f, total = 0.0f;
    for (int octave = 0; octave < octaves; octave++) {
        float n = Noise(x, y, seed + static_cast<std::uint32_t>(octave) * 1013u);
        if (ridged) {
            n = 1.0f - std::fabs(2.0f * n - 1.0f);
            n *= n;
        }
        sum += amp * n;
        total += amp;
        amp *= 0.5f, x *= 2.03f, y *= 2.03f;
    }
    return sum / total;
}

// ---- What is built -------------------------------------------------------------------------------------------------

struct Picture {
    int                                    w = 0, h = 0;
    std::vector<std::uint8_t>              rgba;
    std::vector<std::vector<std::uint8_t>> smaller; // each half the last (Shrink)
};

struct Triangle {
    gfx::Vertex3D v[3]{};
    int           texture = -1;
    std::string   name; // of its object, after those that one hangs on: "/h01/light/light1__N"
};

struct Mesh { // one draw each range
    struct Range {
        int           texture = -1; // in Work::uri; of the land: the town whose plots it fills, -1 always drawn
        std::uint32_t first = 0, count = 0;
        float         at[3]{}, radius = 0.0f, reach = 0.0f; // reach: drawn from this near only, 0 from anywhere
    };
    std::vector<gfx::Vertex3D> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<Range>         ranges;
    gfx::MeshHandle            handle = gfx::kNullMesh;
};

constexpr float kCell = 8.0f;
constexpr int   kHalf = 400, kSide = 2 * kHalf; // cells of a town's height map, its origin in the middle

enum Cover : char { kOutside, kBuilt, kPlot }; // a cell: open land, the town's ground or walls, a Georama plot

// A part of the Georama, as the town's map lists it.
struct Piece {
    int         type = MAP_PARTS_SUBTYPE_NONE;
    int         id = -1;
    bool        shape = false; // one of the pieces roads or rivers are made of, by its number
    std::string name;
    int         wide = 1, deep = 1; // squares
    std::string gltf;
    struct {
        int         id = -1;
        std::string names; // the objects it stands for
    } element[6];
    std::vector<Triangle> triangles;
};

struct Field { // a ground his parts stand on
    int   id = 0, wide = 0, deep = 0;
    float unit = 100.0f, at[3]{};
};

struct Town {
    const Setting     *set = nullptr;
    std::vector<float> high;  // how high its models stand; kNowhere where it has none
    std::vector<float> away;  // of a cell outside: units to the town's edge; of one inside: minus the units to the outside
    std::vector<float> edge;  // of a cell outside: the height of the edge nearest to it
    std::vector<char>  kind;
    std::vector<char>  floor; // where its own floors hold him
    float              plot = 0.0f; // the plots' height
    Mesh               mesh;
    std::vector<Piece>  kinds;
    std::vector<Field> fields;
    Mesh               plots; // what his save says he built there
    std::vector<float> built; // and that, as it was when they were made
};

int Cell(float v) { return static_cast<int>(std::floor(v / kCell)) + kHalf; }
int Index(float x, float z) {
    const int i = Cell(x), k = Cell(z);
    return i < 0 || k < 0 || i >= kSide || k >= kSide ? -1 : k * kSide + i;
}

struct RoadPoint {
    float x = 0, z = 0, y = 0;
    float from_start = kFar, from_end = kFar; // units to the road's ends, where those are in a town
    int   start = -1, end = -1;               // those towns
};

struct Nearest { // the nearest road
    float away = kFar, y = 0.0f;
    float from_town = kFar; // units along it from its nearer end in a town
    int   town = -1;
};

// A cave's mouth: the game's own vault of rock, steps leading down out of it, under a hill put up over it.
// Its own units: x across, z out of it towards the road, 0 at the vault's end.
struct Mouth {
    float x = 0, z = 0, y = 0, sn = 0, cs = 1;
    Mesh  mesh;
    void  Into(float wx, float wz, float &lx, float &lz) const { lx = (wx - x) * cs - (wz - z) * sn, lz = (wx - x) * sn + (wz - z) * cs; }
};
constexpr const char *kCaveModel = "dun/mpd_pack/d01main_a.mpd.assets/d01o02_0.gltf"; // the Divine Beast Cave's way down
constexpr float kHill = 230.0f;               // all of it lies this near
constexpr float kVault = 78.0f;               // out to here the vault goes
constexpr float kVaultHigh = 66.0f, kOver = 10.0f; // and this much earth lies over it

// Lanterns by the roads: each wish met in a town lights the next ones along the roads out of it, half of the way.
struct Lamp {
    float       x = 0, y = 0, z = 0, along = 0;
    int         map = -1;
    float       at = 1.0f; // lit from this much of the town's wishes on
    std::size_t first = 0, count = 0; // of Work::lamp_mesh's ranges; its pool of light is range n of Work::pools
};
constexpr const char *kLamp = "e01p_lamp"; // Georama Plus' lantern; without that mod there are none
constexpr float       kLampApart = 420.0f, kLampHigh = 27.0f, kPool = 95.0f;

struct Work {
    std::map<std::string, std::vector<std::uint8_t>> files;
    std::vector<std::string>                         uri;  // the textures
    std::vector<std::string>                         name; // what the game calls each
    std::vector<Picture>                             pictures;
    std::vector<gfx::TextureHandle>                  textures;
    std::vector<Town>                                towns;
    Mesh                                             castle;
    std::array<Mesh, 5>                              village;    // Brownboo, by how it is drawn: VillageLook
    std::array<float, 360>                           mouth{};    // its shaft's mouth: units from its origin, degree by degree from +z towards +x
    struct Wear {
        int   texture = -1;
        float tile = 200.0f;
    };
    std::array<Wear, kLayers>       ground;
    std::vector<std::vector<RoadPoint>>            roads;
    std::map<int, std::vector<std::array<int, 2>>> road_cells; // the pieces of road near each square of kLook units
    std::vector<float>              height; // (kAcross + 1) x (kDown + 1)
    std::array<Mesh, kLayers>       land;
    Mesh                            sea, trees;
    std::vector<Mouth>              mouths;  // the caves'
    std::vector<Lamp>               lamps;
    Mesh                            lamp_mesh, pools, halo;
    std::vector<float>              tree_at; // x, y, z, how wide, how high and whether of the woods (1) each: trunks, rocks, posts
    std::vector<std::array<float, 3>> signs; // x, z and the place it names
    std::map<int, std::vector<int>> tree_cells;
    int                             sea_texture = -1, tree_texture = -1;
    int                                              pond = -1; // the picture of the waves on Brownboo's
    std::atomic<bool>               made = false, quit = false; // quit: the game ends, whatever is not done is not needed
    std::thread                     maker;
    bool                            started = false, ready = false;
    std::vector<int>                season; // what each of the textures shows now
    std::set<int>                   evergreen; // textures the seasons leave alone
    std::vector<std::array<std::uint8_t, 6>> lawn; // each point of the land: its shares of grass, forest floor and dry earth, and its tone
    std::map<std::array<int, 2>, std::unique_ptr<render::Draw3DVisual>> meadows; // the squares of land near him, with what grows on them
};
Work &b = *new Work;

// Brownboo Village stands at the bottom of a shaft of 1200; the land opens over it where the shaft is cut off.
enum VillageLook : int { kShaftRock, kLitByIt, kGlowing, kSheet, kShining };
constexpr float kShaftTop = 600.0f;
constexpr float kVillage[3] = {kPitX - 88.0f, kPitRim - 4.0f - kShaftTop, kPitZ + 35.0f}; // its origin: the mouth's middle comes over the pit's

constexpr float kLook = 400.0f;
constexpr std::size_t kStandsIn = 6; // numbers of Work::tree_at to each
int LookCell(float x, float z) { return (static_cast<int>(std::floor(z / kLook)) + 500) * 1000 + static_cast<int>(std::floor(x / kLook)) + 500; }

// ---- The towns' own models -----------------------------------------------------------------------------------------

bool Read(const std::string &path) { // on the game's own thread, as its files are read
    const auto it = b.files.find(path);
    return it != b.files.end() ? !it->second.empty() : dc::data::DataReadReadFile(path, b.files[path]);
}

const std::vector<std::uint8_t> &File(const std::string &path) {
    static const std::vector<std::uint8_t> &none = *new std::vector<std::uint8_t>;
    const auto                             it = b.files.find(path);
    return it == b.files.end() ? none : it->second;
}

json Json(const std::string &path) {
    const auto &text = File(path);
    return text.empty() ? json() : json::parse(text.begin(), text.end(), nullptr, false);
}

// The list of the pictures in the file that a texture came from.
std::string Document(const std::string &uri) { return uri.substr(0, uri.rfind('_')) + ".json"; }

int Texture(std::string uri) {
    while (uri.starts_with("../")) {
        uri.erase(0, 3);
    }
    const auto it = std::ranges::find(b.uri, uri);
    if (it != b.uri.end()) {
        return static_cast<int>(it - b.uri.begin());
    }
    b.uri.push_back(uri);
    return static_cast<int>(b.uri.size()) - 1;
}

// One line of a town's map: a model and where it stands.
struct Part {
    std::string gltf; // its finest model
    std::string name;
    float       pos[3]{}, turn = 0.0f;
    bool        water = false;
    bool        house = false; // a building of the town's own
};

std::uint32_t U32(const std::vector<std::uint8_t> &d, std::size_t at) {
    std::uint32_t v = 0;
    if (at + 4 <= d.size()) {
        std::memcpy(&v, d.data() + at, 4);
    }
    return v;
}

std::string TextAt(const std::vector<std::uint8_t> &d, std::size_t at, std::size_t most) {
    std::string s;
    for (std::size_t i = at; i < at + most && i < d.size() && d[i] != 0; i++) {
        s += static_cast<char>(d[i]);
    }
    return s;
}

std::map<std::string, std::uint32_t> PacksOf(const std::vector<std::uint8_t> &scene) { // where each of a scene's models begins
    std::map<std::string, std::uint32_t> packs;
    for (std::uint32_t i = 0; i < std::min(U32(scene, 4), 4096u); i++) {
        packs[TextAt(scene, 16 + 48 * i, 16)] = U32(scene, 16 + 48 * i + 16);
    }
    return packs;
}

std::string Finest(const std::vector<std::uint8_t> &scene, const std::string &path, std::uint32_t pack) { // of the model's four
    for (int lod = 0; lod < 4; lod++) {
        if (!TextAt(scene, pack + 8 + 16 * lod, 16).empty()) {
            return path + ".offset_" + std::to_string(pack + U32(scene, pack + 72 + 4 * lod)) + ".gltf";
        }
    }
    return {};
}

std::vector<std::string> LinesOf(const std::string &path) { // without its remarks
    const auto              &text = File(path);
    const std::string        all(text.begin(), text.end());
    std::vector<std::string> lines;
    for (std::size_t at = 0; at < all.size();) {
        const std::size_t end = std::min(all.find('\n', at), all.size());
        std::string       line = all.substr(at, end - at);
        at = end + 1;
        if (const auto comment = line.find("//"); comment != std::string::npos) {
            line.resize(comment);
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

std::string InScene(const std::string &folder, std::string_view model) {
    const std::string path = "gedit/" + folder + "/scene.scn";
    const auto       &scene = File(path);
    const auto        packs = PacksOf(scene);
    const auto        pack = packs.find(std::string(model));
    return pack == packs.end() ? std::string() : Finest(scene, path, pack->second);
}

bool ReadModel(const std::string &gltf) {
    if (!Read(gltf)) {
        return false;
    }
    Read(gltf + ".bin");
    const json g = Json(gltf);
    for (const auto &image : g.is_object() ? g.value("images", json::array()) : json::array()) {
        Read(b.uri[Texture(image.value("uri", ""))]);
    }
    return true;
}

// The parts he can build with in a town, and where. Reads their models too.
void KindsOf(const std::string &folder, std::vector<Piece> &kinds, std::vector<Field> &fields) {
    const std::string base = "gedit/" + folder + "/";
    const auto        packs = PacksOf(File(base + "scene.scn"));
    for (const char *list : {"mapinfo.cfg", "mapinfo_plus.cfg"}) { // the second one is the Georama Plus mod's
        if (!dc::data::DataFileExists(base + list) || !Read(base + list)) {
            continue;
        }
        const auto lines = LinesOf(base + list);
        for (std::size_t l = 0; l < lines.size(); l++) {
            char word[32]{}, name[64]{};
            int  id = -1;
            if (std::sscanf(lines[l].c_str(), " %31[A-Z_] %d , \"%63[^\"]", word, &id, name) < 2) {
                continue;
            }
            const std::string_view is = word;
            if (is == "EDITAREA" && l + 2 < lines.size()) {
                Field field{.id = id};
                if (std::sscanf(lines[l + 1].c_str(), " %d , %d , %f", &field.wide, &field.deep, &field.unit) == 3 &&
                    std::sscanf(lines[l + 2].c_str(), " %f , %f , %f", &field.at[0], &field.at[1], &field.at[2]) == 3) {
                    fields.push_back(field);
                }
                continue;
            }
            Piece kind{.id = id, .shape = is == "ROAD" || is == "RIVER", .name = std::string(name).substr(0, std::string(name).find('.'))};
            if (is == "ROAD" || is == "ROAD_PARTS") {
                kind.type = MAP_PARTS_SUBTYPE_ROAD;
            } else if (is == "RIVER" || is == "RIVER_PARTS") {
                kind.type = MAP_PARTS_SUBTYPE_RIVER;
            } else if (is == "BRIDGE_PARTS") {
                kind.type = MAP_PARTS_SUBTYPE_BRIDGE;
            } else if (is == "LAKE_PARTS") {
                kind.type = MAP_PARTS_SUBTYPE_LAKE;
            } else if (is == "ON_RIVER_PARTS") {
                kind.type = MAP_PARTS_SUBTYPE_ON_RIVER;
            } else if (is != "BLD_PARTS" && is != "GRD_PARTS") {
                continue;
            }
            const std::string own = base + name, stem = std::string(name).substr(0, std::string(name).find('.'));
            const auto        pack = packs.find(stem);
            const bool        prop = pack == packs.end() && name[0] != 0 && dc::data::DataFileExists(own) && Read(own); // a file to itself
            if (prop || pack != packs.end()) {
                const auto         &d = File(prop ? own : base + "scene.scn");
                const std::uint32_t at = prop ? 0 : pack->second, head = at + U32(d, at + 4);
                kind.gltf = Finest(d, prop ? own : base + "scene.scn", at);
                if (std::string mod = kind.gltf; prop && dc::data::DataFileExists(mod.insert(mod.size() - 5, ".mod"))) {
                    kind.gltf = mod;
                }
                ReadModel(kind.gltf);
                kind.wide = std::clamp(static_cast<int>(U32(d, head + 8)), 1, 8), kind.deep = std::clamp(static_cast<int>(U32(d, head + 12)), 1, 8);
                for (int e = 0; e < 6; e++) {
                    if (const std::uint32_t names = U32(d, head + 0x58 + 4 * e); names != 0) {
                        kind.element[e] = {static_cast<int>(U32(d, head + 0x40 + 4 * e)), TextAt(d, head + names, 256)};
                    }
                }
            }
            kinds.push_back(std::move(kind));
        }
    }
}

std::vector<Part> PartsOf(const std::string &folder, std::string_view only = {}) {
    std::vector<Part> parts;
    const std::string base = "gedit/" + folder + "/";
    const auto       &scene = File(base + "scene.scn");
    const auto        packs = PacksOf(scene);
    const auto lines = LinesOf(base + "mapinfo.cfg");
    for (std::size_t l = 0; l < lines.size(); l++) {
        std::string line = lines[l];
        const auto word = line.find_first_not_of(" \t");
        if (word == std::string::npos || (line.compare(word, 6, "GROUND") != 0 && line.compare(word, 5, "BUILD") != 0 && line.compare(word, 5, "WATER") != 0) || line.find('"') == std::string::npos) {
            continue;
        }
        for (std::size_t more = l + 1; more < std::min(l + 14, lines.size()); more++) {
            line += lines[more] + " ";
        }
        const auto open = line.find('"'), close = open == std::string::npos ? open : line.find('"', open + 1);
        std::size_t last = close; // of its eight models' names, where its place begins
        for (int quote = 2; quote < 16 && last != std::string::npos; quote++) {
            last = line.find('"', last + 1);
        }
        if (last == std::string::npos) {
            continue;
        }
        Part part;
        part.name = line.substr(open + 1, close - open - 1);
        part.water = line.compare(word, 5, "WATER") == 0;
        part.house = line.compare(word, 5, "BUILD") == 0;
        float       v[6]{};
        const char *p = line.c_str() + last + 1;
        for (float &value : v) {
            while (*p != 0 && std::strchr("-.0123456789", *p) == nullptr) {
                p++;
            }
            char *next = nullptr;
            value = std::strtof(p, &next);
            p = next != nullptr && next != p ? next : p;
        }
        std::copy_n(v, 3, part.pos);
        part.turn = v[4] * kPi / 180.0f;
        const auto pack = packs.find(part.name);
        if (pack == packs.end() || (!only.empty() && part.name != only)) {
            continue;
        }
        part.gltf = Finest(scene, base + "scene.scn", pack->second);
        if (!part.gltf.empty()) {
            parts.push_back(part);
        }
    }
    return parts;
}

// All that the thread will need of a place's models.
void ReadPlace(const std::string &folder, std::string_view only = {}) {
    if (!Read("gedit/" + folder + "/scene.scn") || !Read("gedit/" + folder + "/mapinfo.cfg")) {
        std::fprintf(stderr, "openworld: gedit/%s is missing\n", folder.c_str());
        return;
    }
    for (const Part &part : PartsOf(folder, only)) {
        ReadModel(part.gltf);
    }
}

// A model's triangles in its own space.
std::vector<Triangle> Triangles(const std::string &path) {
    std::vector<Triangle> out;
    const json            g = Json(path);
    const auto           &bin = File(path + ".bin");
    if (!g.is_object() || !g.contains("nodes") || !g.contains("scenes")) {
        return out;
    }
    auto floats = [&](int accessor, int n, std::size_t k, float *to) {
        const auto       &a = g["accessors"][accessor];
        const auto       &view = g["bufferViews"][a.value("bufferView", 0)];
        const std::size_t at = view.value("byteOffset", std::size_t{0}) + a.value("byteOffset", std::size_t{0}) +
                               k * view.value("byteStride", static_cast<std::size_t>(n) * 4);
        if (at + n * 4 > bin.size()) {
            return false;
        }
        std::memcpy(to, bin.data() + at, n * 4);
        return true;
    };
    auto index = [&](int accessor, std::size_t k) {
        const auto       &a = g["accessors"][accessor];
        const auto       &view = g["bufferViews"][a.value("bufferView", 0)];
        const int         type = a.value("componentType", 5123), size = type == 5125 ? 4 : type == 5123 ? 2 : 1;
        const std::size_t at = view.value("byteOffset", std::size_t{0}) + a.value("byteOffset", std::size_t{0}) + k * size;
        std::uint32_t     v = 0;
        if (at + size <= bin.size()) {
            std::memcpy(&v, bin.data() + at, size);
        }
        return v;
    };
    using Matrix = std::array<float, 16>; // column-major
    auto walk = [&](auto &self, int node, const Matrix &above, const std::string &on) -> void {
        const auto       &n = g["nodes"][node];
        const std::string name = on + "/" + n.value("name", "");
        Matrix            m = above;
        if (n.contains("matrix")) {
            for (int c = 0; c < 4; c++) {
                for (int r = 0; r < 4; r++) {
                    m[c * 4 + r] = 0.0f;
                    for (int k = 0; k < 4; k++) {
                        m[c * 4 + r] += above[k * 4 + r] * n["matrix"][c * 4 + k].get<float>();
                    }
                }
            }
        }
        if (n.contains("mesh")) {
            for (const auto &prim : g["meshes"][n["mesh"].get<int>()]["primitives"]) {
                const auto &attr = prim["attributes"];
                const int   pos = attr.value("POSITION", -1), normal = attr.value("NORMAL", -1), uv = attr.value("TEXCOORD_0", -1);
                const int   list = prim.value("indices", -1), mode = prim.value("mode", 4);
                if (pos < 0) {
                    continue;
                }
                int texture = -1;
                if (const int material = prim.value("material", -1); material >= 0) {
                    const json pbr = g["materials"][material].value("pbrMetallicRoughness", json::object());
                    const json base = pbr.value("baseColorTexture", json::object());
                    if (base.contains("index")) {
                        texture = Texture(g["images"][g["textures"][base["index"].get<int>()].value("source", 0)].value("uri", ""));
                    } else if (const auto it = std::ranges::find(b.name, g["materials"][material].value("name", "?")); it != b.name.end()) { // a mod's says which of the game's
                        texture = static_cast<int>(it - b.name.begin());
                    }
                }
                const int count = g["accessors"][list >= 0 ? list : pos].value("count", 0);
                for (int k = 0; k + 2 < count; k += mode == 5 ? 1 : 3) {
                    Triangle t;
                    t.texture = texture;
                    t.name = name;
                    bool ok = true;
                    for (int c = 0; c < 3; c++) {
                        const int           order = mode == 5 && (k & 1) != 0 && c < 2 ? 1 - c : c; // a strip turns every other one
                        const std::uint32_t i = list >= 0 ? index(list, k + order) : static_cast<std::uint32_t>(k + order);
                        float               p[3]{}, q[3] = {0.0f, 1.0f, 0.0f};
                        ok = ok && floats(pos, 3, i, p);
                        if (normal >= 0) {
                            floats(normal, 3, i, q);
                        }
                        if (uv >= 0) {
                            floats(uv, 2, i, t.v[c].uv);
                        }
                        for (int r = 0; r < 3; r++) {
                            t.v[c].position[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r];
                            t.v[c].normal[r] = m[r] * q[0] + m[4 + r] * q[1] + m[8 + r] * q[2];
                        }
                        std::fill_n(t.v[c].color, 4, std::uint8_t{0x80});
                    }
                    const auto same = [&](int c, int d) { return std::memcmp(t.v[c].position, t.v[d].position, sizeof(t.v[c].position)) == 0; };
                    if (ok && !same(0, 1) && !same(1, 2) && !same(0, 2)) { // not a strip's joint
                        out.push_back(std::move(t));
                    }
                }
            }
        }
        for (const auto &child : n.value("children", json::array())) {
            self(self, child.get<int>(), m, name);
        }
    };
    const Matrix one = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (const auto &root : g["scenes"][g.value("scene", 0)]["nodes"]) {
        walk(walk, root.get<int>(), one, "");
    }
    std::erase_if(out, [](const Triangle &t) { // what only shines at night, flames
        const std::string_view object = std::string_view(t.name).substr(t.name.rfind('/') + 1);
        const auto             how = object.find("__");
        return object.starts_with("effect") || (how != std::string_view::npos && object.size() > how + 3 && (object[how + 2] | 32) == 'c' && (object[how + 3] | 32) == 'f');
    });
    return out;
}

void Stand(std::vector<Triangle> &triangles, const Part &part) {
    const float c = std::cos(part.turn), s = std::sin(part.turn);
    for (Triangle &t : triangles) {
        for (gfx::Vertex3D &v : t.v) {
            const float x = v.position[0], z = v.position[2], nx = v.normal[0], nz = v.normal[2];
            v.position[0] = x * c + z * s + part.pos[0];
            v.position[1] += part.pos[1];
            v.position[2] = -x * s + z * c + part.pos[2];
            v.normal[0] = nx * c + nz * s, v.normal[2] = -nx * s + nz * c;
        }
    }
}

void Gather(Mesh &mesh, std::vector<Triangle> &triangles) { // one range a texture
    std::ranges::stable_sort(triangles, {}, &Triangle::texture);
    for (const Triangle &t : triangles) {
        if (mesh.ranges.empty() || mesh.ranges.back().texture != t.texture) {
            mesh.ranges.push_back({.texture = t.texture, .first = static_cast<std::uint32_t>(mesh.indices.size())});
        }
        for (const gfx::Vertex3D &v : t.v) {
            mesh.indices.push_back(static_cast<std::uint32_t>(mesh.vertices.size()));
            mesh.vertices.push_back(v);
        }
        mesh.ranges.back().count += 3;
    }
}

// ---- What he has built in a town -----------------------------------------------------------------------------------

// What the Georama Plus mod keeps beside the save; patches/with fills this in.
void PlacedBesides(int town, std::vector<SV_GRD_PART> &placed) { (void)town, (void)placed; }

// As the town itself puts it up from the save (CEditGround::Load): the roads' and rivers' pieces by what lies beside them.
void Build(Town &town, const std::vector<SV_GRD_PART> &placed) {
    const int  map = town.set->place.map;
    const auto find = [&](int type, int id, bool shape) -> const Piece * {
        const auto it = std::ranges::find_if(town.kinds, [&](const Piece &k) { return k.id == id && k.shape == shape && (type < 0 || k.type == type); });
        return it == town.kinds.end() ? nullptr : &*it;
    };
    std::vector<Triangle> all;
    const auto            stand = [&](const Piece *kind, const SV_GRD_PART &p, int turn, const SV_EDIT_PARTS_INFO *has) {
        std::vector<std::string> hidden;
        for (int e = 0; has != nullptr && e < 6; e++) {
            const auto &element = kind->element[e];
            const bool  on = has->element_enabled[e] != 0;
            for (std::size_t at = 0; element.id >= 0 && element.id < 36 && at < element.names.size();) {
                const std::size_t end = std::min(element.names.find(' ', at), element.names.size());
                std::string       name = element.names.substr(at, end - at);
                const bool        other = name.starts_with('-'); // there as long as the element is not
                if (other || name.starts_with('*')) {
                    name.erase(0, 1);
                }
                if (on == other && !name.empty()) {
                    hidden.push_back("/" + name);
                }
                at = end + 1;
            }
        }
        std::vector<Triangle> triangles = kind->triangles;
        std::erase_if(triangles, [&](const Triangle &t) {
            return std::ranges::any_of(hidden, [&](const std::string &name) {
                const std::size_t at = t.name.find(name), end = at + name.size();
                return at != std::string::npos && (end == t.name.size() || t.name[end] == '/' || t.name.compare(end, 2, "__") == 0);
            });
        });
        Stand(triangles, {.pos = {p.pos_x, p.pos_y, p.pos_z}, .turn = 0.5f * kPi * static_cast<float>(turn)});
        all.insert(all.end(), triangles.begin(), triangles.end());
    };
    const auto areas = std::make_unique<CEditArea[]>(town.fields.size());
    const auto square = [&](std::size_t f, float x, float z) { // of a field: which one this is in
        const Field &field = town.fields[f];
        return std::array{static_cast<int>(std::floor((x - field.at[0]) / field.unit)), static_cast<int>(std::floor((z - field.at[2]) / field.unit))};
    };
    for (std::size_t f = 0; f < town.fields.size(); f++) {
        const Field &field = town.fields[f];
        areas[f].SetMapInfo(map, field.id);
        areas[f].SetSize(std::min(field.wide, 16), std::min(field.deep, 16), field.unit, 1.0f);
        for (const SV_GRD_PART &p : placed) {
            const Piece *kind = find(-1, p.part_id, false);
            if (kind == nullptr) {
                continue;
            }
            const int wide = p.rot_y % 2 != 0 ? kind->deep : kind->wide, deep = p.rot_y % 2 != 0 ? kind->wide : kind->deep;
            for (int i = 0; i < wide; i++) {
                for (int k = 0; k < deep; k++) {
                    const auto at = square(f, p.pos_x + (i - 0.5f * (wide - 1)) * field.unit, p.pos_z + (k - 0.5f * (deep - 1)) * field.unit);
                    areas[f].SetPartsExtra(at[0], at[1], kind->type);
                }
            }
        }
    }
    const Piece *water = find(MAP_PARTS_SUBTYPE_RIVER, 7, true);
    for (const SV_GRD_PART &p : placed) {
        const Piece *kind = find(-1, p.part_id, false);
        if (kind == nullptr) {
            continue;
        }
        const int type = kind->type;
        if (type == MAP_PARTS_SUBTYPE_BRIDGE) {
            kind = find(MAP_PARTS_SUBTYPE_RIVER, 6, true);
        } else if (type == MAP_PARTS_SUBTYPE_ROAD || type == MAP_PARTS_SUBTYPE_RIVER) {
            int code = -1;
            for (std::size_t f = 0; f < town.fields.size() && code < 0; f++) {
                const auto at = square(f, p.pos_x, p.pos_z);
                code = type == MAP_PARTS_SUBTYPE_ROAD ? areas[f].SetRoadParts(at[0], at[1]) : areas[f].SetRiverParts(at[0], at[1]);
            }
            kind = code < 0 ? nullptr : find(type, ((code & 0xFF0) >> 4) - 1, true);
        }
        if (kind != nullptr) {
            stand(kind, p, p.rot_y, p.part_id < 24 && !kind->shape ? SaveData->GetEditPartsInfo(map, p.part_id) : nullptr);
        }
        if (water != nullptr && type == MAP_PARTS_SUBTYPE_LAKE) {
            for (int c = 0; c < 4; c++) {
                SV_GRD_PART corner = p;
                corner.pos_x += c % 2 == 0 ? -50.0f : 50.0f, corner.pos_z += c / 2 == 0 ? -50.0f : 50.0f;
                stand(water, corner, 0, nullptr);
            }
        } else if (water != nullptr && (type == MAP_PARTS_SUBTYPE_RIVER || type == MAP_PARTS_SUBTYPE_BRIDGE || type == MAP_PARTS_SUBTYPE_ON_RIVER)) {
            stand(water, p, 0, nullptr);
        }
    }
    town.plots = Mesh{};
    Gather(town.plots, all);
}

// ---- A town's height map -------------------------------------------------------------------------------------------

template <class F>
void OverTriangle(const Triangle &t, F f) { // each cell whose middle it covers
    const float *p = t.v[0].position, *q = t.v[1].position, *r = t.v[2].position;
    const int    i0 = std::max(0, Cell(std::min({p[0], q[0], r[0]}))), i1 = std::min(kSide - 1, Cell(std::max({p[0], q[0], r[0]})));
    const int    k0 = std::max(0, Cell(std::min({p[2], q[2], r[2]}))), k1 = std::min(kSide - 1, Cell(std::max({p[2], q[2], r[2]})));
    const float  d = (q[2] - r[2]) * (p[0] - r[0]) + (r[0] - q[0]) * (p[2] - r[2]);
    if (std::fabs(d) < 1e-6f) {
        return;
    }
    for (int k = k0; k <= k1; k++) {
        for (int i = i0; i <= i1; i++) {
            const float x = (i - kHalf + 0.5f) * kCell, z = (k - kHalf + 0.5f) * kCell;
            const float u = ((q[2] - r[2]) * (x - r[0]) + (r[0] - q[0]) * (z - r[2])) / d;
            const float v = ((r[2] - p[2]) * (x - r[0]) + (p[0] - r[0]) * (z - r[2])) / d;
            if (u >= -0.02f && v >= -0.02f && u + v <= 1.02f) {
                f(k * kSide + i, u * p[1] + v * q[1] + (1.0f - u - v) * r[1]);
            }
        }
    }
}

// Spreads from the cells already at 0 over those `open` says, eight ways; `from` takes the nearest one's value along.
template <class F>
void Spread(std::vector<float> &away, std::vector<float> *from, F open) {
    using Item = std::pair<float, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
    for (int c = 0; c < kSide * kSide; c++) {
        if (away[c] == 0.0f) {
            queue.emplace(0.0f, c);
        }
    }
    while (!queue.empty()) {
        const auto [d, c] = queue.top();
        queue.pop();
        if (d > away[c]) {
            continue;
        }
        const int i = c % kSide, k = c / kSide;
        for (int way = 0; way < 8; way++) {
            constexpr int di[] = {1, -1, 0, 0, 1, 1, -1, -1}, dk[] = {0, 0, 1, -1, 1, -1, 1, -1};
            const int     ni = i + di[way], nk = k + dk[way], n = nk * kSide + ni;
            if (ni < 0 || nk < 0 || ni >= kSide || nk >= kSide || !open(n)) {
                continue;
            }
            const float there = d + (way < 4 ? kCell : kCell * 1.414f);
            if (there < away[n]) {
                away[n] = there;
                if (from != nullptr) {
                    (*from)[n] = (*from)[c];
                }
                queue.emplace(there, n);
            }
        }
    }
}

// Every cell that `open` lets in from those on the stack, four ways.
template <class Open>
void Flood(std::vector<int> stack, Open open) {
    while (!stack.empty()) {
        const int c = stack.back(), i = c % kSide, k = c / kSide;
        stack.pop_back();
        for (int way = 0; way < 4; way++) {
            const int ni = i + (way == 0) - (way == 1), nk = k + (way == 2) - (way == 3), n = nk * kSide + ni;
            if (ni >= 0 && nk >= 0 && ni < kSide && nk < kSide && open(c, n)) {
                stack.push_back(n);
            }
        }
    }
}

void Blur(std::vector<float> &of, int radius) { // the mean of each square of 2 radius + 1 cells
    std::vector<float> line(kSide);
    for (const int step : {1, kSide}) {
        for (int n = 0; n < kSide; n++) {
            float *at = &of[static_cast<std::size_t>(n) * (step == 1 ? kSide : 1)], sum = 0.0f;
            for (int i = -radius; i <= radius; i++) {
                sum += at[std::clamp(i, 0, kSide - 1) * step];
            }
            for (int i = 0; i < kSide; i++) {
                line[i] = sum / static_cast<float>(2 * radius + 1);
                sum += at[std::min(i + radius + 1, kSide - 1) * step] - at[std::max(i - radius, 0) * step];
            }
            for (int i = 0; i < kSide; i++) {
                at[i * step] = line[i];
            }
        }
    }
}

void Mend(const Place &place, std::vector<Triangle> &triangles) {
    const std::size_t had = triangles.size();
    for (std::size_t first = 0, last = 0; first < had; first = last) { // an object's triangles follow one another
        const std::string    path = triangles[first].name;
        std::vector<Corners> object;
        for (; last < had && triangles[last].name == path; last++) {
            object.push_back({triangles[last].v[0], triangles[last].v[1], triangles[last].v[2]});
        }
        for (const auto &[from, copy] : TowerBack(place, std::string_view(path).substr(path.rfind('/') + 1), object)) {
            Triangle t = triangles[first + from];
            std::ranges::copy(copy, t.v);
            triangles.push_back(std::move(t));
        }
    }
}

void MakeTown(Town &town) {
    const Setting        &set = *town.set;
    constexpr int         kCells = kSide * kSide;
    std::vector<Triangle> all;
    std::vector<int>      houses; // the cells under them
    town.high.assign(kCells, kNowhere);
    const bool walled = set.place.map == kQueens; // its walls stand on no ground, at 0, 70 or 170, under a ledge reaching 100 out
    std::vector<float> foot(kCells, kFar); // the lowest thing there
    for (const Part &part : PartsOf(set.place.folder)) {
        auto triangles = Triangles(part.gltf);
        std::erase_if(triangles, [&](const Triangle &t) {
            return std::ranges::any_of(set.leave, [&](std::string_view name) { return t.name.substr(t.name.rfind('/') + 1) == name || part.name == name; });
        });
        Stand(triangles, part);
        Mend(set.place, triangles);
        const bool bears = !part.water && (part.house || (part.pos[0] == 0.0f && part.pos[2] == 0.0f)); // what stands about is no ground: one walks through a gate
        for (const Triangle &t : bears ? triangles : std::vector<Triangle>{}) {
            OverTriangle(t, [&](int c, float y) {
                town.high[c] = std::max(town.high[c], y), foot[c] = std::min(foot[c], y);
                if (part.house) {
                    houses.push_back(c);
                }
            });
        }
        for (const Triangle &t : bears && walled ? triangles : std::vector<Triangle>{}) { // upright: it covers no cell's middle
            const auto [low, top] = std::ranges::minmax({t.v[0].position[1], t.v[1].position[1], t.v[2].position[1]});
            for (int e = 0; low < 200.0f && top > 230.0f && e < 3; e++) {
                const float *p = t.v[e].position, *q = t.v[(e + 1) % 3].position;
                const float  long_way = std::hypot(q[0] - p[0], q[2] - p[2]);
                for (float along = 0.0f; along <= long_way; along += 4.0f) {
                    const int c = Index(p[0] + (q[0] - p[0]) * along / std::max(long_way, 1.0f), p[2] + (q[2] - p[2]) * along / std::max(long_way, 1.0f));
                    if (c >= 0) {
                        town.high[c] = std::max(town.high[c], top), foot[c] = std::min(foot[c], low);
                    }
                }
            }
        }
        all.insert(all.end(), triangles.begin(), triangles.end());
    }
    if (set.arch[0] < set.arch[1]) {
        for (int c = 0; c < kCells; c++) {
            const float x = (c % kSide - kHalf + 0.5f) * kCell, z = (c / kSide - kHalf + 0.5f) * kCell;
            town.high[c] = x > set.arch[0] && x < set.arch[1] && z > set.arch[2] && z < set.arch[3] ? set.arch[4] : town.high[c];
        }
    }
    const std::vector<float> full = town.high;
    for (int c = 0; walled && c < kCells; c++) {
        town.high[c] = foot[c] > 230.0f && town.high[c] > 230.0f ? kNowhere : town.high[c];
    }
    const std::vector<float> bare = town.high;
    const auto               stands = [&](int c, int step) { // something within 150 that way
        for (int n = c, d = 0; d < 19; d++) {
            n += step;
            if (n >= 0 && n < kCells && bare[n] != kNowhere) {
                return true;
            }
        }
        return false;
    };
    for (int c = 0; walled && c < kCells; c++) {
        if (full[c] != bare[c] && c % kSide < Cell(set.arch[0]) && ((stands(c, 1) && stands(c, -1)) || (stands(c, kSide) && stands(c, -kSide)))) { // between two of its courts, or over its water
            town.high[c] = full[c], foot[c] = kSea - 60.0f;
        }
    }
    if (set.place.map == kShaft) { // an island in the air: its underside is no ground
        for (float &h : town.high) {
            h = h < -40.0f ? kNowhere : h;
        }
    }
    // Outside is what the map's corner reaches without crossing the town; a hole within it is a Georama plot.
    town.kind.assign(kCells, kPlot);
    town.kind[0] = kOutside;
    Flood({0}, [&](int, int n) {
        const bool in = town.kind[n] == kPlot && town.high[n] == kNowhere;
        town.kind[n] = in ? static_cast<char>(kOutside) : town.kind[n];
        return in;
    });
    for (int c = 0; walled && c < kCells; c++) {
        if (town.kind[c] == kPlot && full[c] != bare[c] && town.high[c] == kNowhere) { // and what they close in
            town.high[c] = full[c], foot[c] = kSea - 60.0f;
        }
    }
    for (int c = 0; c < kCells; c++) {
        town.kind[c] = town.high[c] != kNowhere ? static_cast<char>(kBuilt) : town.kind[c];
    }
    std::vector<float> rim;
    for (int k = 1; k < kSide - 1; k++) {
        for (int i = 1; i < kSide - 1; i++) {
            const int c = k * kSide + i;
            if (town.kind[c] == kBuilt && town.high[c] < 100.0f &&
                (town.kind[c - 1] == kPlot || town.kind[c + 1] == kPlot || town.kind[c - kSide] == kPlot || town.kind[c + kSide] == kPlot)) {
                rim.push_back(town.high[c]);
            }
        }
    }
    if (!rim.empty()) {
        std::ranges::nth_element(rim, rim.begin() + static_cast<std::ptrdiff_t>(rim.size() / 2));
        town.plot = rim[rim.size() / 2];
    }
    for (int c = 0; c < kCells; c++) { // each plot lies at its own height
        if (town.kind[c] == kPlot) {
            const float x = (c % kSide - kHalf + 0.5f) * kCell, z = (c / kSide - kHalf + 0.5f) * kCell;
            const auto  in = std::ranges::find_if(town.fields, [&](const Field &f) {
                return x > f.at[0] && z > f.at[2] && x < f.at[0] + f.wide * f.unit && z < f.at[2] + f.deep * f.unit;
            });
            town.high[c] = in == town.fields.end() ? town.plot : in->at[1];
        }
    }
    // How far each cell is from the town's edge, and that edge's height: of the ground a little way in, as the models
    // end in spikes hanging down.
    std::vector<float> out(kCells, kFar), in(kCells, kFar);
    town.edge.assign(kCells, 0.0f);
    std::vector<float> rim_height(kCells, 0.0f);
    for (int k = 1; k < kSide - 1; k++) {
        for (int i = 1; i < kSide - 1; i++) {
            const int c = k * kSide + i;
            if (town.kind[c] != kBuilt || (town.kind[c - 1] != kOutside && town.kind[c + 1] != kOutside && town.kind[c - kSide] != kOutside && town.kind[c + kSide] != kOutside)) {
                rim_height[c] = town.kind[c] == kBuilt ? town.high[c] : town.plot;
                continue;
            }
            float sum = 0.0f, all_weight = 0.0f;
            for (int dk = -14; dk <= 14; dk++) {
                for (int di = -14; di <= 14; di++) {
                    const int ni = i + di, nk = k + dk, n = nk * kSide + ni;
                    if (ni >= 0 && nk >= 0 && ni < kSide && nk < kSide && town.kind[n] == kBuilt) {
                        const float weight = std::exp(0.02f * (town.high[n] - town.high[c])); // the higher ones more
                        sum += weight * town.high[n], all_weight += weight;
                    }
                }
            }
            rim_height[c] = sum / all_weight;
        }
    }
    if (walled) { // the land comes up to the foot of the walls: to the highest hereabouts, for no gap
        auto feet = [&](int c) { return town.kind[c] == kOutside ? kNowhere : town.kind[c] == kPlot ? town.high[c] : std::min(foot[c], town.high[c]); };
        for (int c = 0; c < kCells; c++) {
            rim_height[c] = feet(c);
            for (int d = -8; d <= 8; d++) {
                for (const int n : {c + d, c + d * kSide}) {
                    rim_height[c] = n >= 0 && n < kCells ? std::max(rim_height[c], feet(n)) : rim_height[c];
                }
            }
        }
    }
    for (int c = 0; c < kCells; c++) {
        if (town.kind[c] != kOutside) {
            out[c] = 0.0f, town.edge[c] = std::clamp(rim_height[c], set.low, set.high);
        } else {
            in[c] = 0.0f;
        }
    }
    Spread(out, &town.edge, [&](int c) { return town.kind[c] == kOutside; });
    Spread(in, nullptr, [&](int c) { return town.kind[c] != kOutside; });
    for (int pass = 0; pass < 3; pass++) { // no streaks out from each turn of the edge
        Blur(town.edge, 9);
    }
    for (int c = 0; walled && c < kCells; c++) { // but under the town itself no higher than what is there: an arch's floor
        town.edge[c] = town.kind[c] == kBuilt ? std::min(town.edge[c], foot[c]) : town.edge[c];
    }
    town.away.resize(kCells);
    for (int c = 0; c < kCells; c++) {
        town.away[c] = town.kind[c] == kOutside ? out[c] : -in[c];
    }
    // Its floors: from its plots or its middle, wherever a step leads; and what nobody leaves without a climb (a pool, a
    // street behind its gates), wherever a step or a drop leads.
    auto height = [&](int c) { return town.high[c]; };
    std::vector<float> brim(kCells, set.inside > 0.0f ? kNowhere : kFar); // the lowest way out of each cell
    {
        std::priority_queue<std::pair<float, int>, std::vector<std::pair<float, int>>, std::greater<>> queue;
        for (int c = 0; c < kCells; c++) {
            if (town.kind[c] == kOutside) {
                brim[c] = kNowhere;
                queue.emplace(kNowhere, c);
            }
        }
        while (!queue.empty()) {
            const auto [level, c] = queue.top();
            queue.pop();
            if (level > brim[c]) {
                continue;
            }
            for (const int n : {c % kSide > 0 ? c - 1 : c, c % kSide < kSide - 1 ? c + 1 : c, c >= kSide ? c - kSide : c, c < kCells - kSide ? c + kSide : c}) {
                if (const float over = std::max(level, height(n)); over < brim[n]) {
                    brim[n] = over;
                    queue.emplace(over, n);
                }
            }
        }
    }
    auto deep = [&](int c) { return town.kind[c] == kBuilt && brim[c] > town.high[c] + 25.0f; };
    town.floor.assign(kCells, 0);
    std::vector<int> stack;
    for (int c = 0; c < kCells; c++) {
        if (town.kind[c] == kPlot) {
            town.floor[c] = 1;
            stack.push_back(c);
        }
    }
    for (const int c : houses) {
        town.floor[c] = 1;
        stack.push_back(c);
    }
    if (set.inside > 0.0f) {
        town.floor[kHalf * kSide + kHalf] = 1;
        stack.push_back(kHalf * kSide + kHalf);
    }
    Flood(std::exchange(stack, {}), [&](int c, int n) {
        const bool far = set.inside > 0.0f && std::max(std::abs(n % kSide - kHalf), std::abs(n / kSide - kHalf)) * kCell > set.inside;
        if (town.kind[n] == kOutside || town.floor[n] != 0 || far || std::fabs(height(n) - height(c)) > 9.0f) {
            return false;
        }
        town.floor[n] = 1;
        return true;
    });
    for (int c = kSide + 1; c < kCells - kSide - 1; c++) {
        const auto level = [&](int n) { return deep(n) && std::fabs(height(n) - height(c)) <= 3.0f; };
        if (town.floor[c] != 0 || (level(c) && level(c - 1) && level(c + 1) && level(c - kSide) && level(c + kSide))) {
            town.floor[c] = 1;
            stack.push_back(c);
        }
    }
    Flood(std::move(stack), [&](int c, int n) {
        if (town.floor[n] != 0 || !deep(n) || (height(n) > height(c) + 3.0f && height(n) > town.plot)) { // the side of a pool is as steep as a cliff
            return false;
        }
        town.floor[n] = 1;
        return true;
    });
    if (set.inside > 0.0f) { // all that stands in its middle too
        for (int c = 0; c < kCells; c++) {
            if (std::max(std::abs(c % kSide - kHalf), std::abs(c / kSide - kHalf)) * kCell <= set.inside && town.kind[c] != kOutside) {
                town.floor[c] = 1;
            }
        }
    }
    Gather(town.mesh, all);
}

// What stands of the town itself at (x, z).
float TownHigh(const Town &town, float x, float z) {
    const int c = Index(x - town.set->place.x, z - town.set->place.z);
    return c < 0 || town.kind[c] == kOutside ? kNowhere : town.high[c];
}

// ---- The ground ----------------------------------------------------------------------------------------------------

float CoastAt(float x, float z) {
    const float px = x / kPixel + kMapX + 46.0f * (Fractal(x / 3800.0f, z / 3800.0f, 11u, 5, false) - 0.5f);
    const float pz = z / kPixel + kMapZ + 46.0f * (Fractal(x / 3800.0f, z / 3800.0f, 12u, 5, false) - 0.5f);
    float       best = kFar;
    bool        in = false;
    const int   n = static_cast<int>(std::size(kCoast));
    for (int i = 0, j = n - 1; i < n; j = i++) {
        const float *p = kCoast[j], *q = kCoast[i];
        const float  ex = q[0] - p[0], ez = q[1] - p[1];
        const float  t = std::clamp(((px - p[0]) * ex + (pz - p[1]) * ez) / (ex * ex + ez * ez), 0.0f, 1.0f);
        best = std::min(best, std::hypot(px - p[0] - t * ex, pz - p[1] - t * ez));
        if ((q[1] > pz) != (p[1] > pz) && px < (p[0] - q[0]) * (pz - q[1]) / (p[1] - q[1]) + q[0]) {
            in = !in;
        }
    }
    float sea = (in ? best : -best) * kPixel;
    // The water Queens' docks stand in: from the city's wall west, between the two ends of the dock street.
    const Place &queens = *PlaceOf(kQueens);
    const float  qx = x - queens.x, qz = z - queens.z;
    if (qx < -950.0f && qx > -4000.0f && std::fabs(qz) < 3000.0f) {
        sea = std::min(sea, qx + 950.0f);
    }
    const float dx = std::max(qx + 470.0f, 0.0f), dz = std::max({-1085.0f - qz, qz - 1400.0f, 0.0f});
    const float harbour = dx == 0.0f && dz == 0.0f ? -400.0f : std::hypot(dx, dz) * 4.0f;
    return std::min(sea, harbour);
}

struct Nature {
    float hills = 0, peaks = 0, trees = 0, weight[kLayers]{}, tint[3]{};
};
Nature NatureAt(float x, float z) {
    const float px = x / kPixel + kMapX + 22.0f * (Fractal(x / 2200.0f, z / 2200.0f, 21u, 3, false) - 0.5f);
    const float pz = z / kPixel + kMapZ + 22.0f * (Fractal(x / 2200.0f, z / 2200.0f, 22u, 3, false) - 0.5f);
    Nature      n;
    float       total = 1e-20f;
    for (const Region &r : kRegions) {
        const float dx = (px - r.x) / r.rx, dz = (pz - r.z) / r.rz, e2 = dx * dx + dz * dz;
        const float w = std::exp(-5.0f * e2), bowl = 1.0f - r.bowl * (1.0f - Smooth(0.45f, 1.0f, std::sqrt(e2)));
        total += w;
        n.hills += w * r.hills, n.peaks += w * r.peaks * bowl, n.trees += w * r.trees;
        n.weight[r.layer] += w;
        for (int c = 0; c < 3; c++) {
            n.tint[c] += w * r.tint[c];
        }
    }
    n.hills /= total, n.peaks /= total, n.trees /= total;
    for (float &w : n.weight) {
        w /= total;
    }
    for (float &t : n.tint) {
        t /= total;
    }
    return n;
}

// Brownboo's own models, as its map stands them, without its sky and what of its shaft would stand out of the land.
void MakeVillage() {
    std::array<std::vector<Triangle>, 5> looks;
    std::array<float, 360>               sum{}, count{};
    for (const Part &part : PartsOf("s04")) {
        std::vector<Triangle> triangles = Triangles(part.gltf);
        Stand(triangles, part);
        for (Triangle &t : triangles) {
            const std::string object = t.name.substr(t.name.rfind('/') + 1);
            const auto        at = object.find("__");
            const std::string how = at == std::string::npos ? "" : object.substr(at + 2);
            const auto [low, top] = std::ranges::minmax({t.v[0].position[1], t.v[1].position[1], t.v[2].position[1]});
            if (t.texture < 0 || t.name.find("s04s01") != std::string::npos || low > kShaftTop - 5.0f) {
                continue;
            }
            for (int e = 0; top > kShaftTop - 3.0f && low < kShaftTop - 3.0f && e < 3; e++) { // the mouth
                const float *p = t.v[e].position, *q = t.v[(e + 1) % 3].position;
                if (p[1] > kShaftTop - 3.0f && q[1] > kShaftTop - 3.0f) {
                    for (int n = 0; n <= 200; n++) {
                        const float x = p[0] + (q[0] - p[0]) * n / 200.0f, z = p[2] + (q[2] - p[2]) * n / 200.0f;
                        const int   degree = static_cast<int>(std::atan2(x, z) * 180.0f / kPi + 360.0f) % 360;
                        sum[degree] += std::hypot(x, z), count[degree] += 1.0f;
                    }
                }
            }
            const bool rock = part.name == "s04g01" || part.name == "s04g02";
            const int  look = how.find("app") != std::string::npos ? kShining : how.find("za") != std::string::npos ? kSheet : rock ? kShaftRock : how.find_first_of("cC") != std::string::npos ? kGlowing : kLitByIt;
            for (gfx::Vertex3D &v : t.v) {
                if (look == kShaftRock) { // how much of the day comes down to it
                    v.color[3] = static_cast<std::uint8_t>(128.0f * Smooth(280.0f, kShaftTop, v.position[1]));
                }
                if (look == kShining) {
                    v.color[3] = 64; // its material's
                }
                for (int k = 0; k < 3; k++) {
                    v.position[k] += kVillage[k];
                }
            }
            looks[look].push_back(std::move(t));
        }
    }
    for (int d = 0; d < 360; d++) { // across any degree without a point of it
        int before = 0, after = 0;
        while (before < 360 && count[(d - before + 360) % 360] == 0.0f) {
            before++;
        }
        while (after < 360 && count[(d + after) % 360] == 0.0f) {
            after++;
        }
        const int p = (d - before + 720) % 360, q = (d + after) % 360;
        b.mouth[d] = before == 360 ? 300.0f : before == 0 ? sum[d] / count[d] : (sum[p] / count[p] * after + sum[q] / count[q] * before) / (before + after);
    }
    // Its water, which the game makes as it goes: the sheet its glints lie on, in the colour of its waves.
    for (std::size_t n = 0; b.pond >= 0 && n < looks[kShining].size(); n++) {
        if (Triangle t = looks[kShining][n]; t.name.ends_with("wa01__czapp")) {
            t.texture = b.pond;
            for (gfx::Vertex3D &v : t.v) {
                constexpr std::uint8_t kTeal[4] = {60, 94, 104, 96};
                std::copy_n(kTeal, 4, v.color);
                v.uv[0] = 0.5f, v.uv[1] = 0.03f; // where the waves are thick
                v.position[1] -= 0.5f;
            }
            looks[kSheet].push_back(std::move(t));
        }
    }
    // A lip of its rock round it, just under the land, whose squares cannot follow every corner.
    const auto top = std::ranges::max_element(looks[kShaftRock], {}, [](const Triangle &t) { return t.v[0].position[1]; });
    const int  rock = top != looks[kShaftRock].end() ? top->texture : -1;
    for (int d = 0; rock >= 0 && d < 360; d += 5) {
        gfx::Vertex3D q[4]{};
        for (int c = 0; c < 4; c++) {
            const int   at = (d + (c & 1) * 5) % 360;
            const float far = b.mouth[at] + ((c & 2) != 0 ? 75.0f : -6.0f), a = at * kPi / 180.0f;
            q[c].position[0] = kVillage[0] + std::sin(a) * far, q[c].position[1] = kPitRim - ((c & 2) != 0 ? 6.0f : 4.5f), q[c].position[2] = kVillage[2] + std::cos(a) * far;
            q[c].normal[1] = 1.0f;
            q[c].uv[0] = q[c].position[0] / 300.0f, q[c].uv[1] = q[c].position[2] / 300.0f;
            std::fill_n(q[c].color, 4, std::uint8_t{0x80});
        }
        for (const auto &t : {std::array{0, 2, 1}, std::array{1, 2, 3}}) {
            looks[kShaftRock].push_back({{q[t[0]], q[t[1]], q[t[2]]}, rock, "lip"});
        }
    }
    for (std::size_t l = 0; l < looks.size(); l++) {
        Gather(b.village[l], looks[l]);
    }
}

float MouthAt(float degree) {
    const int   d = static_cast<int>(degree);
    const float t = degree - d;
    return b.mouth[d % 360] * (1.0f - t) + b.mouth[(d + 1) % 360] * t;
}

// The land at a point before the roads. inner: the town whose plot this is, -1 none.
float Ground(float x, float z, float &trees, int &inner) {
    const float  coast = CoastAt(x, z);
    const Nature nature = NatureAt(x, z);
    const float  shore = coast < 0.0f ? std::max(-160.0f, kSea + std::max(coast, -90.0f) * 0.7f + std::min(coast + 90.0f, 0.0f) * 0.12f) : kSea + std::min(coast * 0.1f, 26.0f);
    const float  hills = nature.hills * (1.6f * Fractal(x / 1500.0f, z / 1500.0f, 31u, 4, false) - 0.35f);
    // Mountains in ranges: ridges where a broader noise lets them stand.
    const float range = Smooth(0.42f, 0.62f, Fractal(x / 4200.0f, z / 4200.0f, 41u, 3, false));
    const float ridge = Fractal(x / 2100.0f, z / 2100.0f, 51u, 5, true);
    float       h = shore + (hills + nature.peaks * range * (0.25f + 1.1f * ridge)) * Smooth(150.0f, 1600.0f, coast);
    trees = nature.trees * Smooth(250.0f, 700.0f, coast);
    inner = -1;
    for (std::size_t t = 0; t < b.towns.size(); t++) {
        const Town    &town = b.towns[t];
        const Setting &set = *town.set;
        const float    lx = x - set.place.x, lz = z - set.place.z;
        const int      c = Index(lx, lz);
        if (c < 0) {
            continue;
        }
        const float away = town.away[c];
        if (town.kind[c] == kOutside) {
            if (set.place.map == kQueens && coast < 150.0f) { // its sea
                h = coast < 0.0f ? std::min(h, kSea + std::max(coast, -60.0f)) : h;
                continue;
            }
            const float near = 1.0f - Smooth(0.0f, set.blend, away);
            h += (town.edge[c] - h) * near;
            trees *= set.place.map == kMatataki ? 1.0f : 1.0f - 0.9f * near; // woods right up to Matataki's cliffs
        } else if (town.kind[c] == kPlot) {
            inner = static_cast<int>(t);
            return town.high[c] - 1.5f;
        } else { // under the town's own ground, a little at its edge, well under further in
            trees = 0.0f;
            if (away > -kStep && coast > (set.place.map == kQueens ? 900.0f : 0.0f)) { // nothing stands up in its harbour
                const float top = set.place.map == kQueens ? town.edge[c] : set.high;
                return std::min(town.high[c], top) - 3.0f + away * 0.06f;
            }
            float low = std::min(town.plot, town.high[c]) - 12.0f; // the lowest hereabouts: a square is wider than a ditch
            for (int dk = -6; dk <= 6; dk += 2) {
                for (int di = -6; di <= 6; di += 2) {
                    const int n = Index(lx + di * kCell, lz + dk * kCell);
                    if (n >= 0 && town.kind[n] != kOutside) {
                        low = std::min(low, town.high[n] - 12.0f);
                    }
                }
            }
            return set.place.map == kQueens ? std::min(low, kSea - 60.0f) : low;
        }
    }
    if (const float pit = InPit(x, z); pit > -420.0f) { // Brownboo's: level round it
        h += (kPitRim - h) * (1.0f - Smooth(130.0f, 420.0f, -pit));
        trees *= Smooth(60.0f, 200.0f, -pit);
    }
    return h;
}

float At(int i, int k) { return b.height[static_cast<std::size_t>(std::clamp(k, 0, kDown)) * (kAcross + 1) + std::clamp(i, 0, kAcross)]; }

const Mouth *MouthNear(float x, float z, float within) {
    const auto it = std::ranges::find_if(b.mouths, [&](const Mouth &m) { return std::hypot(x - m.x, z - m.z) < within; });
    return it == b.mouths.end() ? nullptr : &*it;
}

// The hill over a cave, from the level ground about it, in the mouth's own units; before the mouth there is none.
float HillAt(float lx, float lz) {
    if (lz > kVault) {
        return 0.0f;
    }
    const float off = std::hypot(std::max(std::fabs(lx) - 56.0f, 0.0f), std::max(-72.0f - lz, 0.0f));
    const float lumps = Fractal(lx / 75.0f, lz / 75.0f, 91u, 3, false) - 0.5f;
    const float crown = 20.0f * std::max(1.0f - (lx - 12.0f) * (lx - 12.0f) / 6400.0f, 0.0f);
    const float high = std::max(kVaultHigh + kOver + crown + 60.0f * lumps, kVaultHigh + 4.0f);
    return high * (1.0f - Smooth(2.0f, std::min(120.0f + 120.0f * (Noise(lx / 90.0f, lz / 90.0f, 93u) - 0.5f), 165.0f), off));
}

float HeightAt(float x, float z) {
    if (const float pit = InPit(x, z); pit > -60.0f) {
        return pit > 0.0f ? std::max(kPitRim - 6.0f * pit, kVillage[1]) : kPitRim;
    }
    const float fx = (x - kWest) / kStep, fz = (z - kNorth) / kStep;
    if (fx < 0.0f || fz < 0.0f || fx >= kAcross || fz >= kDown) {
        return kSea - 140.0f;
    }
    const int   i = static_cast<int>(fx), k = static_cast<int>(fz);
    const float u = fx - i, v = fz - k, p = At(i, k), q = At(i + 1, k), r = At(i, k + 1), s = At(i + 1, k + 1);
    return u + v <= 1.0f ? p + (q - p) * u + (r - p) * v : s + (r - s) * (1.0f - u) + (q - s) * (1.0f - v); // the square's two triangles
}

// ---- The roads -----------------------------------------------------------------------------------------------------

void MakeRoads() { // a curve through the stops, in short pieces
    for (const auto &stops : Roads()) {
        std::vector<std::array<float, 2>> at;
        for (const Stop &s : stops) {
            const Place *p = s.place >= 0 ? &Settings()[s.place].place : nullptr;
            at.push_back(p != nullptr ? std::array{p->x + s.x, p->z + s.z} : std::array{MapX(s.x), MapZ(s.z)});
        }
        std::vector<RoadPoint> road;
        for (std::size_t i = 0; i + 1 < at.size(); i++) {
            const auto &p0 = at[i == 0 ? 0 : i - 1], &p1 = at[i], &p2 = at[i + 1], &p3 = at[std::min(i + 2, at.size() - 1)];
            const int   n = std::max(1, static_cast<int>(std::hypot(p2[0] - p1[0], p2[1] - p1[1]) / 60.0f));
            for (int k = 0; k < n; k++) {
                const float t = static_cast<float>(k) / n;
                float       c[2];
                for (int d = 0; d < 2; d++) {
                    c[d] = 0.5f * (2.0f * p1[d] + (p2[d] - p0[d]) * t + (2.0f * p0[d] - 5.0f * p1[d] + 4.0f * p2[d] - p3[d]) * t * t +
                                   (3.0f * p1[d] - p0[d] - 3.0f * p2[d] + p3[d]) * t * t * t);
                }
                road.push_back({.x = c[0], .z = c[1]});
            }
        }
        road.push_back({.x = at.back()[0], .z = at.back()[1]});
        auto town_at = [&](const RoadPoint &p) {
            for (std::size_t t = 0; t < b.towns.size(); t++) {
                if (TownHigh(b.towns[t], p.x, p.z) != kNowhere) {
                    return static_cast<int>(t);
                }
            }
            return -1;
        };
        const int start = town_at(road.front()), end = town_at(road.back());
        for (std::size_t i = 0; i < road.size(); i++) {
            road[i].start = start, road[i].end = end;
            if (start >= 0) {
                road[i].from_start = i == 0 ? 0.0f : road[i - 1].from_start + std::hypot(road[i].x - road[i - 1].x, road[i].z - road[i - 1].z);
            }
        }
        for (std::size_t i = road.size(); end >= 0 && i-- > 0;) {
            road[i].from_end = i + 1 == road.size() ? 0.0f : road[i + 1].from_end + std::hypot(road[i].x - road[i + 1].x, road[i].z - road[i + 1].z);
        }
        b.roads.push_back(std::move(road));
    }
}

void LevelRoads() {
    // A road goes the way the land lies, smoothed; at a town's end it comes up out of the town's floor and goes level
    // through the cut.
    for (auto &road : b.roads) {
        for (std::size_t i = 0; i < road.size(); i++) {
            float t = 0.0f;
            int   n = -1;
            road[i].y = std::max(Ground(road[i].x, road[i].z, t, n), 4.0f);
            for (const bool start : {true, false}) {
                const int   town = start ? road[i].start : road[i].end;
                const float along = start ? road[i].from_start : road[i].from_end;
                if (town >= 0 && along < 1500.0f) {
                    const RoadPoint &end = start ? road.front() : road.back();
                    road[i].y += (TownHigh(b.towns[town], end.x, end.z) + 2.0f - road[i].y) * (1.0f - Smooth(600.0f, 1500.0f, along));
                    road[i].y -= 9.0f * (1.0f - Smooth(0.0f, kRise, along));
                }
            }
        }
        for (int pass = 0; pass < 14; pass++) {
            const std::vector<RoadPoint> was = road;
            for (std::size_t i = 1; i + 1 < road.size(); i++) {
                if (std::min(road[i].from_start, road[i].from_end) > 600.0f) {
                    road[i].y = 0.25f * was[i - 1].y + 0.5f * was[i].y + 0.25f * was[i + 1].y;
                }
            }
        }
    }
    // Where roads meet they meet at one height: the later one bends to the one before it.
    for (std::size_t r = 1; r < b.roads.size(); r++) {
        for (const bool start : {true, false}) {
            auto           &road = b.roads[r];
            const RoadPoint end = start ? road.front() : road.back();
            if ((start ? end.start : end.end) >= 0) {
                continue;
            }
            for (std::size_t q = 0; q < r; q++) {
                const auto meet = std::ranges::find_if(b.roads[q], [&](const RoadPoint &p) { return std::hypot(p.x - end.x, p.z - end.z) < 45.0f; });
                if (meet != b.roads[q].end()) {
                    for (RoadPoint &s : road) {
                        s.y += (meet->y - end.y) * (1.0f - Smooth(0.0f, 900.0f, std::hypot(s.x - end.x, s.z - end.z)));
                    }
                    break;
                }
            }
        }
    }
    for (std::size_t r = 0; r < b.roads.size(); r++) {
        for (std::size_t i = 0; i + 1 < b.roads[r].size(); i++) {
            for (int dx = -1; dx <= 1; dx++) {
                for (int dz = -1; dz <= 1; dz++) {
                    b.road_cells[LookCell(b.roads[r][i].x + dx * kLook, b.roads[r][i].z + dz * kLook)].push_back({static_cast<int>(r), static_cast<int>(i)});
                }
            }
        }
    }
}

Nearest RoadAt(float x, float z) { // good to about 340 units
    Nearest    best;
    const auto cell = b.road_cells.find(LookCell(x, z));
    if (cell == b.road_cells.end()) {
        return best;
    }
    for (const auto &[r, i] : cell->second) {
        const RoadPoint &p = b.roads[r][i], &q = b.roads[r][i + 1];
        const float      ex = q.x - p.x, ez = q.z - p.z;
        const float      t = std::clamp(((x - p.x) * ex + (z - p.z) * ez) / std::max(ex * ex + ez * ez, 1e-3f), 0.0f, 1.0f);
        const float      away = std::hypot(x - p.x - t * ex, z - p.z - t * ez);
        if (away < best.away) {
            const float s = p.start < 0 ? kFar : p.from_start + (q.from_start - p.from_start) * t;
            const float e = p.end < 0 ? kFar : p.from_end + (q.from_end - p.from_end) * t;
            best = {.away = away, .y = p.y + (q.y - p.y) * t, .from_town = std::min(s, e), .town = s <= e ? p.start : p.end};
        }
    }
    return best;
}

// ---- The whole land ------------------------------------------------------------------------------------------------

template <class F>
void EachRow(F f) { // on every core but one
    const int                count = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) - 1, 1, 12);
    std::vector<std::thread> threads;
    for (int n = 0; n < count; n++) {
        threads.emplace_back([=] {
            for (int k = n; k <= kDown; k += count) {
                f(k);
            }
        });
    }
    for (std::thread &t : threads) {
        t.join();
    }
}

// ---- What grows and lies about ---------------------------------------------------------------------------------------

// One of the game's own models to be set down anywhere: on its middle, its foot at 0.
struct Plant {
    struct Post { // what of it stands in his way
        float x, z, wide;
    };
    std::vector<gfx::Vertex3D>                v;
    std::map<int, std::vector<std::uint32_t>> list; // by texture
    std::vector<Post>                         posts;
    float                                     high = 0.0f;
};

void Plants(Plant &plant, const std::vector<Triangle> &triangles) { // joins equal corners
    std::map<std::array<float, 8>, std::uint32_t> known;
    for (const Triangle &t : triangles) {
        for (const gfx::Vertex3D &v : t.v) {
            const auto [at, fresh] = known.try_emplace({v.position[0], v.position[1], v.position[2], v.normal[0], v.normal[1], v.normal[2], v.uv[0], v.uv[1]}, static_cast<std::uint32_t>(plant.v.size()));
            if (fresh) {
                plant.v.push_back(v);
            }
            plant.list[t.texture].push_back(at->second);
            plant.high = std::max(plant.high, v.position[1]);
        }
    }
}

enum Apart { kWhole, kBeside, kJoined }; // one model; a plant for what stands clear of the rest; one for what hangs together at its corners

// The objects of one of a town's models whose names begin so (all, if none is given; without those after a !), each plant on its own foot.
std::vector<Plant> PlantsOf(int town, std::string_view model, std::initializer_list<std::string_view> objects, Apart apart) {
    std::vector<Triangle> all;
    for (const Piece &kind : b.towns[town].kinds) {
        if (kind.name == model) {
            all = kind.triangles;
        }
    }
    if (all.empty()) {
        for (const Part &part : PartsOf(Settings()[town].place.folder, model)) {
            all = Triangles(part.gltf);
            break;
        }
    }
    if (all.empty()) { // in its scene, though its map does not list it
        all = Triangles(InScene(Settings()[town].place.folder, model));
    }
    std::erase_if(all, [&](const Triangle &t) {
        const std::string_view object = std::string_view(t.name).substr(t.name.rfind('/') + 1);
        return (objects.size() != 0 && std::ranges::none_of(objects, [&](std::string_view o) { return object.starts_with(o); })) ||
               std::ranges::any_of(objects, [&](std::string_view o) { return o.starts_with('!') && object.starts_with(o.substr(1)); });
    });
    const auto foot = [](const std::vector<Triangle> &of) {
        float low = kFar;
        for (const Triangle &t : of) {
            low = std::min({low, t.v[0].position[1], t.v[1].position[1], t.v[2].position[1]});
        }
        return low;
    };
    if (apart != kJoined) { // not the plate of earth it stands on
        std::erase_if(all, [low = foot(all)](const Triangle &t) { return std::max({t.v[0].position[1], t.v[1].position[1], t.v[2].position[1]}) < low + 2.5f; });
    }
    struct Group {
        float                                box[4]; // x and z from and to
        std::set<std::array<int, 3>>         corners;
        std::vector<Triangle>                of;
    };
    std::vector<Group> groups;
    for (const Triangle &t : all) {
        Group g{.box = {kFar, kFar, -kFar, -kFar}, .of = {t}};
        for (const gfx::Vertex3D &v : t.v) {
            g.box[0] = std::min(g.box[0], v.position[0]), g.box[1] = std::min(g.box[1], v.position[2]);
            g.box[2] = std::max(g.box[2], v.position[0]), g.box[3] = std::max(g.box[3], v.position[2]);
            g.corners.insert({static_cast<int>(std::lround(v.position[0] * 10.0f)), static_cast<int>(std::lround(v.position[1] * 10.0f)), static_cast<int>(std::lround(v.position[2] * 10.0f))});
        }
        for (std::size_t i = 0; i < groups.size();) {
            Group     &o = groups[i];
            const bool one = apart == kJoined ? std::ranges::any_of(g.corners, [&](const auto &c) { return o.corners.contains(c); })
                                              : g.box[0] < o.box[2] && g.box[2] > o.box[0] && g.box[1] < o.box[3] && g.box[3] > o.box[1];
            if (!one) {
                i++;
                continue;
            }
            for (int c = 0; c < 2; c++) {
                g.box[c] = std::min(g.box[c], o.box[c]), g.box[c + 2] = std::max(g.box[c + 2], o.box[c + 2]);
            }
            g.corners.merge(o.corners);
            g.of.insert(g.of.end(), o.of.begin(), o.of.end());
            groups.erase(groups.begin() + static_cast<std::ptrdiff_t>(i));
            i = 0; // it has grown
        }
        groups.push_back(std::move(g));
    }
    std::vector<Plant> plants;
    float              box[4] = {kFar, kFar, -kFar, -kFar};
    for (const Group &g : groups) {
        for (int c = 0; c < 2; c++) {
            box[c] = std::min(box[c], g.box[c]), box[c + 2] = std::max(box[c + 2], g.box[c + 2]);
        }
    }
    for (Group &g : groups) {
        const float *of = apart == kWhole ? box : g.box, x = 0.5f * (of[0] + of[2]), z = 0.5f * (of[1] + of[3]);
        const float  low = foot(apart == kWhole ? all : g.of), up = low + 12.0f;
        float        stem[4] = {kFar, kFar, -kFar, -kFar}; // of what stands near the ground
        for (Triangle &t : g.of) {
            for (gfx::Vertex3D &v : t.v) {
                v.position[0] -= x, v.position[1] -= low, v.position[2] -= z;
                if (v.position[1] < up - low) {
                    stem[0] = std::min(stem[0], v.position[0]), stem[1] = std::min(stem[1], v.position[2]);
                    stem[2] = std::max(stem[2], v.position[0]), stem[3] = std::max(stem[3], v.position[2]);
                }
            }
        }
        if (plants.empty() || apart != kWhole) {
            plants.emplace_back();
        }
        Plants(plants.back(), g.of);
        if (stem[2] > stem[0]) {
            const float wide[2] = {stem[2] - stem[0], stem[3] - stem[1]};
            const int   way = wide[1] > wide[0] ? 1 : 0, posts = std::clamp(static_cast<int>(wide[way] / std::max(wide[1 - way], 1.0f)), 1, 3); // a board: side by side
            for (int n = 0; n < posts; n++) {
                float at[2] = {0.5f * (stem[0] + stem[2]), 0.5f * (stem[1] + stem[3])};
                at[way] += wide[way] * ((static_cast<float>(n) + 0.5f) / static_cast<float>(posts) - 0.5f);
                plants.back().posts.push_back({at[0], at[1], std::clamp(posts > 1 ? 0.5f * wide[way] / static_cast<float>(posts) : 0.5f * wide[1 - way], 2.0f, 60.0f)});
            }
        }
    }
    return plants;
}

// What stands in the land, by where it is, how far off it is drawn and its texture.
using Beds = std::map<std::array<int, 3>, std::vector<std::uint32_t>>;

void SetDown(Beds &beds, const Plant &plant, float x, float z, float size, float turn, const std::array<float, 3> &tone, float sink, int reach = 0, int texture = -1, bool woods = false) {
    const int   chunk = static_cast<int>((z - kNorth) / (kStep * kChunk)) * 100 + static_cast<int>((x - kWest) / (kStep * kChunk));
    const float c = std::cos(turn), s = std::sin(turn), y = HeightAt(x, z) - sink;
    const auto  first = static_cast<std::uint32_t>(b.trees.vertices.size());
    for (gfx::Vertex3D v : plant.v) {
        const float px = v.position[0] * size, pz = v.position[2] * size, nx = v.normal[0], nz = v.normal[2];
        v.position[0] = x + px * c + pz * s, v.position[1] = y + v.position[1] * size, v.position[2] = z - px * s + pz * c;
        v.normal[0] = nx * c + nz * s, v.normal[2] = nz * c - nx * s;
        for (int k = 0; k < 3; k++) {
            v.color[k] = static_cast<std::uint8_t>(std::clamp(128.0f * tone[k], 0.0f, 255.0f));
        }
        b.trees.vertices.push_back(v);
    }
    for (const auto &[own, list] : plant.list) {
        auto &to = beds[{chunk, reach, texture >= 0 ? texture : own}];
        for (const std::uint32_t i : list) {
            to.push_back(first + i);
        }
    }
    for (const Plant::Post &p : plant.posts) {
        const float px = x + size * (p.x * c + p.z * s), pz = z + size * (p.z * c - p.x * s);
        b.tree_cells[LookCell(px, pz)].push_back(static_cast<int>(b.tree_at.size() / kStandsIn));
        b.tree_at.insert(b.tree_at.end(), {px, HeightAt(px, pz), pz, p.wide * size, plant.high * size, woods ? 1.0f : 0.0f});
    }
}

const Plant &One(const std::vector<Plant> &of, float chance) { return of[std::min(static_cast<std::size_t>(chance * static_cast<float>(of.size())), of.size() - 1)]; }

// The signs at the roads' forks and outside the gates: each names where the road behind it goes.
struct Way {
    int road, stop; // of Roads()
    int way;        // 1: on along it, -1: back
    int map;
};
constexpr Way kWays[] = {
    {0, 2, 1, 1},  {0, 4, 1, 1},   {0, 4, -1, 0}, {2, 0, 1, 60}, {0, 7, -1, 0},  {3, 0, 1, 3},   {3, 5, -1, 1},   {1, 6, 1, 2},   {1, 8, 1, 2},  {1, 8, -1, 0},
    {7, 0, 1, 14}, {1, 11, -1, 0}, {4, 0, 1, 3},  {4, 5, -1, 2}, {5, 1, 1, 40},  {2, 1, 1, 60},  {2, 1, -1, 0},   {6, 0, 1, 40},  {5, 4, -1, 3}, {6, 3, -1, 60},
};

void MakeSigns(Beds &beds) {
    const std::vector<Plant> board = PlantsOf(kQueens, "e03h06", {"kanban", "!kanban1"}, kWhole);
    if (board.empty()) {
        return;
    }
    for (const Way &w : kWays) {
        const Stop  &stop = Roads()[w.road][w.stop];
        const Place *of = stop.place >= 0 ? &Settings()[stop.place].place : nullptr;
        const float  sx = of != nullptr ? of->x + stop.x : MapX(stop.x), sz = of != nullptr ? of->z + stop.z : MapZ(stop.z);
        const auto  &road = b.roads[w.road];
        int          i = 0;
        for (int n = 0; n < static_cast<int>(road.size()); n++) {
            i = std::hypot(road[n].x - sx, road[n].z - sz) < std::hypot(road[i].x - sx, road[i].z - sz) ? n : i;
        }
        for (float gone = 0.0f; gone < 150.0f && i + w.way > 0 && i + w.way + 1 < static_cast<int>(road.size()); i += w.way) {
            gone += std::hypot(road[i + w.way].x - road[i].x, road[i + w.way].z - road[i].z);
        }
        i = std::clamp(i, 1, static_cast<int>(road.size()) - 2);
        const float dx = (road[i + 1].x - road[i - 1].x) * static_cast<float>(w.way), dz = (road[i + 1].z - road[i - 1].z) * static_cast<float>(w.way), n = std::max(std::hypot(dx, dz), 1e-3f);
        for (const float side : {-(kRoadHalf + 12.0f), kRoadHalf + 12.0f}) { // on his right, if there is no other road
            const float x = road[i].x + dz / n * side, z = road[i].z - dx / n * side;
            if ((RoadAt(x, z).away < kRoadHalf && side < 0.0f) || std::ranges::any_of(b.signs, [&](const auto &s) { return std::hypot(s[0] - x, s[1] - z) < 40.0f; })) {
                continue;
            }
            SetDown(beds, board.front(), x, z, 1.3f, std::atan2(-dx, -dz), {1.0f, 1.0f, 1.0f}, 2.0f, 1);
            b.signs.push_back({x, z, static_cast<float>(w.map)});
            if (std::getenv("KZ_WORLD_LOG") != nullptr) {
                std::fprintf(stderr, "openworld: a sign to %d at %.0f %.0f %.0f\n", w.map, x, HeightAt(x, z), z);
            }
            break;
        }
    }
}

void MakeTrees(const std::vector<float> &trees, const std::vector<int> &inner, const std::vector<float> &on_road, const std::vector<gfx::Vertex3D> &points) {
    // Matataki's own trees, two crossed pictures each.
    std::vector<Triangle> tree;
    for (const Part &part : PartsOf("e02", "e02g04")) {
        for (Triangle &t : Triangles(part.gltf)) {
            if (t.name.find("/ki1") != std::string::npos && (tree.empty() || t.name == tree.front().name)) {
                tree.push_back(t);
            }
        }
    }
    if (tree.empty()) {
        std::fprintf(stderr, "openworld: no tree in gedit/e02\n");
        return;
    }
    b.tree_texture = tree.front().texture;
    float low[3] = {kFar, kFar, kFar}, high[3] = {-kFar, -kFar, -kFar};
    for (const Triangle &t : tree) {
        for (const gfx::Vertex3D &v : t.v) {
            for (int c = 0; c < 3; c++) {
                low[c] = std::min(low[c], v.position[c]), high[c] = std::max(high[c], v.position[c]);
            }
        }
    }
    const int across = high[0] - low[0] > high[2] - low[2] ? 0 : 2;
    Plant     leafy{.posts = {{0.0f, 0.0f, 6.0f}}};
    for (int cross = 0; cross < 2; cross++) {
        std::vector<Triangle> sheet = tree;
        for (Triangle &t : sheet) {
            for (gfx::Vertex3D &v : t.v) {
                const float side = v.position[across] - 0.5f * (low[across] + high[across]);
                v.position[0] = cross == 0 ? side : 0.0f, v.position[1] -= low[1], v.position[2] = cross == 0 ? 0.0f : side;
                v.normal[0] = v.normal[2] = 0.0f, v.normal[1] = 1.0f;
            }
        }
        Plants(leafy, sheet);
    }
    // The other lands' own: palms, cacti, the desert's bushes and bones, and rocks.
    std::vector<Plant> palms = PlantsOf(kQueens, "e03t01", {}, kWhole);
    for (const auto &[town, model] : {std::pair{kQueens, "e03t02"}, {3, "e04t01"}}) {
        std::ranges::move(PlantsOf(town, model, {}, kWhole), std::back_inserter(palms));
    }
    const std::vector<Plant> cacti = PlantsOf(0, "e01t02", {}, kBeside), ribs = PlantsOf(3, "e04g02", {"obj5__s"}, kWhole);
    const std::vector<Plant> rocks = PlantsOf(3, "e04g02", {"obj10__s"}, kJoined), arch = PlantsOf(3, "e04g02", {"obj10__s"}, kWhole);
    for (const Plant &cactus : cacti) { // Norune's picture, but they stand in the desert
        for (const auto &[texture, list] : cactus.list) {
            b.evergreen.insert(texture);
        }
    }
    std::vector<Plant>       bushes = PlantsOf(3, "e04m01", {"kusa__a40t"}, kBeside);
    for (Plant &bush : bushes) { // he walks through them
        bush.posts.clear();
    }
    if (std::getenv("KZ_WORLD_LOG") != nullptr) {
        std::fprintf(stderr, "openworld: plants: %zu palms, %zu cacti, %zu bushes, %zu rocks, %zu ribs, %zu arch\n", palms.size(), cacti.size(), bushes.size(), rocks.size(), ribs.size(), arch.size());
    }

    Beds beds;
    MakeSigns(beds);
    for (int k = 2; k < kDown * 2; k++) { // a chance every half square
        for (int i = 2; i < kAcross * 2; i++) {
            const std::uint32_t seed = Hash(static_cast<std::uint32_t>(k * 4093 + i) ^ 0x5eedu);
            auto                rnd = [&](std::uint32_t n) { return static_cast<float>(Hash(seed + n) & 0xFFFF) / 65535.0f; };
            const float         x = kWest + (i + rnd(1)) * kStep * 0.5f, z = kNorth + (k + rnd(2)) * kStep * 0.5f;
            const int           pi = static_cast<int>((x - kWest) / kStep), pk = static_cast<int>((z - kNorth) / kStep);
            const std::size_t   p = static_cast<std::size_t>(std::min(pk, kDown)) * (kAcross + 1) + std::min(pi, kAcross);
            constexpr float     kLoose = 0.012f;
            const float         chance = rnd(3), loose = rnd(8) / kLoose, turn = kPi * rnd(5), even = 0.85f + 0.3f * rnd(6);
            const bool          grows = chance < trees[p] * 0.17f;
            if ((!grows && loose > 1.0f) || points[p].normal[1] < 0.78f || inner[p] >= 0 || on_road[p] > 0.0f) {
                continue;
            }
            const float y = HeightAt(x, z);
            if (y < kSea + 30.0f || y > 620.0f) {
                continue;
            }
            const Nature nature = NatureAt(x, z);
            const float  sand = nature.weight[kSand], dry = nature.weight[kDry] + sand;
            if (grows && chance <= trees[p] * Smooth(0.35f, 0.65f, Fractal(x / 1100.0f, z / 1100.0f, 71u, 3, false)) * 0.17f) {
                const float size = 0.8f + 0.7f * rnd(4);
                if (palms.empty() || rnd(7) > Smooth(0.25f, 0.7f, dry)) {
                    SetDown(beds, leafy, x, z, size, turn, {even, even, even}, 4.0f, 0, -1, true);
                } else {
                    SetDown(beds, One(palms, rnd(9)), x, z, 0.8f + 0.6f * rnd(4), 2.0f * turn, {even, even, even}, 2.0f, 0, -1, true);
                }
                continue;
            }
            // What lies about: never by a road or a cave, and clear of the towns.
            if (loose > 1.0f || (trees[p] <= 0.0f && sand < 0.5f) || RoadAt(x, z).away < 130.0f || MouthNear(x, z, kHill + 80.0f) != nullptr || InPit(x, z) > -300.0f ||
                std::ranges::any_of(b.towns, [&](const Town &t) { const int c = Index(x - t.set->place.x, z - t.set->place.z); return c >= 0 && (t.kind[c] != kOutside || t.away[c] < 90.0f); })) {
                continue;
            }
            const auto tone = [&](float shade) { return std::array{nature.tint[0] * even * shade, nature.tint[1] * even * shade, nature.tint[2] * even * shade}; };
            const bool desert = rnd(7) < Smooth(0.35f, 0.65f, sand), barren = desert || rnd(7) < Smooth(0.35f, 0.65f, dry);
            float      pick = loose;
            const auto is = [&](const std::vector<Plant> &of, float share) { return (pick -= share) < 0.0f && pick >= -share && !of.empty(); };
            if (desert && is(cacti, 0.16f)) {
                SetDown(beds, One(cacti, rnd(9)), x, z, 1.0f + 0.9f * rnd(4), 2.0f * turn, {even, even, even}, 1.5f, 1);
            } else if (desert && is(palms, 0.05f)) {
                SetDown(beds, One(palms, rnd(9)), x, z, 0.8f + 0.6f * rnd(4), 2.0f * turn, {even, even, even}, 2.0f);
            } else if (desert && is(ribs, 0.008f)) {
                SetDown(beds, ribs.front(), x, z, 0.7f + 0.5f * rnd(4), 2.0f * turn, {even, even, even}, 12.0f);
            } else if (barren && is(arch, 0.006f)) {
                SetDown(beds, arch.front(), x, z, 0.8f + 0.5f * rnd(4), 2.0f * turn, {even, even, even}, 10.0f);
            } else if (barren && is(bushes, 0.22f)) {
                SetDown(beds, One(bushes, rnd(9)), x, z, 0.5f + 0.5f * rnd(4), 2.0f * turn, {even, even, even}, 2.0f, 1);
            } else if (is(rocks, barren ? 0.12f : 0.1f + 0.15f * nature.weight[kRock])) { // a big one here and there
                const float size = 0.1f + 0.25f * rnd(4) + (rnd(10) > 0.85f ? 0.45f : 0.0f);
                SetDown(beds, One(rocks, rnd(9)), x, z, size, 2.0f * turn, barren ? std::array{even, even, even} : tone(0.8f), 22.0f * size, size > 0.4f ? 0 : 1, barren ? -1 : b.ground[kRock].texture);
            }
        }
    }
    for (const auto &[bed, list] : beds) {
        const float wide = 0.5f * kChunk * kStep;
        Mesh::Range range{.texture = bed[2], .first = static_cast<std::uint32_t>(b.trees.indices.size()), .count = static_cast<std::uint32_t>(list.size())};
        range.at[0] = kWest + static_cast<float>(bed[0] % 100 * kChunk) * kStep + wide, range.at[2] = kNorth + static_cast<float>(bed[0] / 100 * kChunk) * kStep + wide;
        range.at[1] = 250.0f, range.radius = std::hypot(wide, wide, 500.0f), range.reach = bed[1] != 0 ? 5000.0f : 0.0f;
        b.trees.indices.insert(b.trees.indices.end(), list.begin(), list.end());
        b.trees.ranges.push_back(range);
    }
}

void MakeSea() { // a square wherever the land dips under it, and wide ones to the horizon
    auto water = [&](float x0, float z0, float x1, float z1) {
        const auto first = static_cast<std::uint32_t>(b.sea.vertices.size());
        for (const auto &c : {std::array{x0, z0}, std::array{x1, z0}, std::array{x0, z1}, std::array{x1, z1}}) {
            gfx::Vertex3D v{};
            v.position[0] = c[0], v.position[1] = kSea, v.position[2] = c[1];
            v.normal[1] = 1.0f;
            std::fill_n(v.color, 4, std::uint8_t{0x80});
            b.sea.vertices.push_back(v);
        }
        b.sea.indices.insert(b.sea.indices.end(), {first, first + 2, first + 1, first + 3, first + 1, first + 2});
    };
    constexpr int kWater = 5;
    for (int k = 0; k < kDown; k += kWater) {
        for (int i = 0; i < kAcross; i += kWater) {
            bool wet = false;
            for (int dk = 0; dk <= kWater && !wet; dk++) {
                for (int di = 0; di <= kWater && !wet; di++) {
                    wet = At(i + di, k + dk) < kSea && InPit(kWest + (i + di) * kStep, kNorth + (k + dk) * kStep) < 0.0f && CoastAt(kWest + (i + di) * kStep, kNorth + (k + dk) * kStep) < 60.0f;
                }
            }
            if (wet) {
                water(kWest + i * kStep, kNorth + k * kStep, kWest + (i + kWater) * kStep, kNorth + (k + kWater) * kStep);
            }
        }
    }
    // Out from there in frames, each fainter, till the sky shows through: no hard line at the horizon.
    const float e = kWest + kAcross * kStep, s = kNorth + kDown * kStep;
    float       inner = 0.0f, strong = 1.0f;
    for (const auto &[outer, left] : {std::array{6000.0f, 1.0f}, std::array{12000.0f, 0.75f}, std::array{20000.0f, 0.35f}, std::array{34000.0f, 0.0f}}) {
        const float at[4][4] = {{kWest - outer, kNorth - outer, kWest - inner, kNorth - inner}, {e + outer, kNorth - outer, e + inner, kNorth - inner},
                                {e + outer, s + outer, e + inner, s + inner}, {kWest - outer, s + outer, kWest - inner, s + inner}}; // each corner's outer and inner point
        for (int side = 0; side < 4; side++) {
            const float *p = at[side], *q = at[(side + 1) % 4];
            const auto   first = static_cast<std::uint32_t>(b.sea.vertices.size());
            for (const auto &[x, z, alpha] : {std::array{p[0], p[1], left}, std::array{q[0], q[1], left}, std::array{p[2], p[3], strong}, std::array{q[2], q[3], strong}}) {
                gfx::Vertex3D v{};
                v.position[0] = x, v.position[1] = kSea, v.position[2] = z;
                v.normal[1] = 1.0f;
                std::fill_n(v.color, 3, std::uint8_t{0x80});
                v.color[3] = static_cast<std::uint8_t>(128.0f * alpha);
                b.sea.vertices.push_back(v);
            }
            b.sea.indices.insert(b.sea.indices.end(), {first, first + 1, first + 2, first + 3, first + 2, first + 1});
        }
        inner = outer, strong = left;
    }
    b.sea.ranges.push_back({.texture = b.sea_texture, .first = 0, .count = static_cast<std::uint32_t>(b.sea.indices.size())});
}

// A spot `off` units beside a road, `along` of the way: x, height, z and the heading to the road.
bool Beside(int road, float along, float off, float out[4]) {
    if (road < 0 || static_cast<std::size_t>(road) >= b.roads.size() || b.roads[road].size() < 3) {
        return false;
    }
    const auto       &points = b.roads[road];
    const std::size_t i = std::clamp<std::size_t>(static_cast<std::size_t>(along * static_cast<float>(points.size())), 1, points.size() - 2);
    const float       dx = points[i + 1].x - points[i - 1].x, dz = points[i + 1].z - points[i - 1].z, n = std::max(std::hypot(dx, dz), 1e-3f);
    float             least = kFar;
    for (const float side : {-off, off}) { // the side that lies more level with it
        const float x = points[i].x - dz / n * side, z = points[i].z + dx / n * side, y = HeightAt(x, z);
        if (std::fabs(y - points[i].y) < least) {
            least = std::fabs(y - points[i].y);
            out[0] = x, out[1] = y, out[2] = z, out[3] = std::atan2(points[i].x - x, points[i].z - z);
        }
    }
    return true;
}

// Where the caves open: beside a road, looking at it.
void PlaceMouths() {
    for (const Cave &cave : Caves()) {
        float at[4];
        if (!Beside(cave.road, cave.along, cave.off, at)) {
            continue;
        }
        Mouth &m = b.mouths.emplace_back();
        const float road = RoadAt(at[0], at[2]).y;
        m.x = at[0], m.z = at[2], m.y = std::clamp(at[1], road - 8.0f, road + 12.0f), m.sn = std::sin(at[3]), m.cs = std::cos(at[3]);
        if (std::getenv("KZ_WORLD_LOG") != nullptr) {
            std::fprintf(stderr, "openworld: %s opens at %.0f %.0f %.0f (land %.0f, coast %.0f), looking %.0f\n", cave.id, m.x, m.y, m.z, at[1], CoastAt(m.x, m.z), at[3] * 180.0f / kPi);
        }
    }
}

Layer WornAt(const Nature &nature) { return static_cast<Layer>(std::ranges::max_element(nature.weight) - nature.weight); }

std::array<std::uint8_t, 3> ToneAt(float x, float z, const Nature &nature, float shade = 1.0f) {
    shade *= 0.9f + 0.2f * Fractal(x / 900.0f, z / 900.0f, 64u, 3, false);
    std::array<std::uint8_t, 3> tone;
    for (int c = 0; c < 3; c++) {
        tone[c] = static_cast<std::uint8_t>(std::clamp(128.0f * nature.tint[c] * shade, 0.0f, 255.0f));
    }
    return tone;
}

// Bent this way and that, so that the tiles make no rows; more than this stretches them.
void Tile(gfx::Vertex3D &v, float tile) {
    const float x = v.position[0], z = v.position[2];
    v.uv[0] = x / tile + 1.0f * Fractal(x / 1300.0f, z / 1300.0f, 81u, 2, false) + 0.12f * z / tile;
    v.uv[1] = z / tile + 1.0f * Fractal(x / 1300.0f, z / 1300.0f, 82u, 2, false) - 0.12f * x / tile;
}

void MakeMouth(Mouth &m, const std::vector<Triangle> &vault) {
    const Nature          nature = NatureAt(m.x, m.z);
    const Layer           worn = WornAt(nature);
    std::vector<Triangle> all;
    const auto            out = [&](gfx::Vertex3D &v) { // into the world
        const float lx = v.position[0], lz = v.position[2], nx = v.normal[0], nz = v.normal[2];
        v.position[0] = m.x + lx * m.cs + lz * m.sn, v.position[1] += m.y, v.position[2] = m.z - lx * m.sn + lz * m.cs;
        v.normal[0] = nx * m.cs + nz * m.sn, v.normal[2] = -nx * m.sn + nz * m.cs;
    };
    for (Triangle t : vault) {
        for (gfx::Vertex3D &v : t.v) {
            const float *p = v.position; // darker further in, lit by its two fires
            const float  deep = 0.22f + 0.78f * Smooth(-25.0f, kVault, p[2]);
            const float  fire = std::max(0.0f, 1.0f - std::min(std::hypot(p[0] - 29.0f, p[1] - 26.0f, p[2] - 3.0f), std::hypot(p[0] + 29.0f, p[1] - 26.0f, p[2] - 3.0f)) / 42.0f);
            const float  warm[3] = {1.0f, 0.62f, 0.3f};
            for (int c = 0; c < 3; c++) {
                v.color[c] = static_cast<std::uint8_t>(std::clamp(128.0f * (deep * (0.6f + 0.4f * nature.tint[c]) + 1.1f * fire * warm[c]), 0.0f, 255.0f));
            }
            out(v);
        }
        all.push_back(t);
    }
    // The hill and the ground before it, in a net of its own over the land's.
    constexpr int   kAcrossHill = 46, kBack = 31, kFront = 15;
    const float     wide = 2.0f * kHill / kAcrossHill;
    const auto      ground = [&](int i, int k) {
        gfx::Vertex3D v{};
        const float   lx = -kHill + i * wide, lz = k <= kBack ? -kHill + k * (kVault + kHill) / kBack : kVault + (k - kBack) * (kHill - kVault) / kFront;
        const bool    front = k >= kBack; // the last row of the hill is made twice: up on it, and the ground before it
        const auto    high = [&](float ax, float az) { return front ? -3.0f * (1.0f - Smooth(38.0f, 56.0f, std::fabs(ax))) * (1.0f - Smooth(kVault, kVault + 50.0f, az)) : HillAt(ax, az); };
        const float   gx = (high(lx + 6.0f, lz) - high(lx - 6.0f, lz)) / 12.0f, gz = front ? 0.0f : (HillAt(lx, std::min(lz + 6.0f, kVault)) - HillAt(lx, lz - 6.0f)) / 12.0f;
        const float   n = 1.0f / std::sqrt(gx * gx + gz * gz + 1.0f);
        v.position[0] = lx, v.position[1] = high(lx, lz) + 0.5f, v.position[2] = lz;
        v.normal[0] = -gx * n, v.normal[1] = n, v.normal[2] = -gz * n;
        return v;
    };
    const auto dress = [&](gfx::Vertex3D &v, int layer, float shade) {
        out(v);
        Tile(v, b.ground[layer].tile);
        const auto tone = ToneAt(v.position[0], v.position[2], nature, shade);
        std::copy(tone.begin(), tone.end(), v.color);
        v.color[3] = 0x80;
    };
    const auto add = [&](gfx::Vertex3D p, gfx::Vertex3D q, gfx::Vertex3D r, int layer) {
        if (std::min({std::hypot(p.position[0], p.position[2]), std::hypot(q.position[0], q.position[2]), std::hypot(r.position[0], r.position[2])}) > kHill) {
            return;
        }
        Triangle t;
        t.texture = b.ground[layer].texture;
        t.v[0] = p, t.v[1] = q, t.v[2] = r;
        for (gfx::Vertex3D &v : t.v) {
            dress(v, layer, 1.0f);
        }
        all.push_back(t);
    };
    for (int k = 0; k < kBack + kFront; k++) {
        for (int i = 0; i < kAcrossHill; i++) {
            auto p = ground(i, k), q = ground(i + 1, k), r = ground(i, k + 1), s = ground(i + 1, k + 1);
            if (k + 1 == kBack) { // up on the hill
                for (gfx::Vertex3D *v : {&r, &s}) {
                    v->position[1] = HillAt(v->position[0], kVault) + 0.5f;
                }
            }
            add(p, r, q, worn), add(s, q, r, worn);
        }
    }
    // The bank the mouth is in: from the vault's rim, or the ground beside it, up to the hill's edge.
    constexpr float kRim[][2] = {{-52.0f, -4.0f}, {-49.6f, 37.0f}, {-28.0f, 60.0f}, {0.0f, 66.0f}, {28.0f, 60.0f}, {49.6f, 37.0f}, {52.0f, -4.0f}};
    const auto      rim = [&](float lx) {
        if (std::fabs(lx) >= 52.0f) {
            return -4.0f;
        }
        int n = 0;
        while (lx > kRim[n + 1][0]) {
            n++;
        }
        return kRim[n][1] + (kRim[n + 1][1] - kRim[n][1]) * (lx - kRim[n][0]) / (kRim[n + 1][0] - kRim[n][0]);
    };
    std::vector<float> across;
    for (int i = 0; i <= kAcrossHill; i++) {
        across.push_back(-kHill + i * wide);
    }
    for (const auto &r : kRim) {
        across.push_back(r[0]);
    }
    std::ranges::sort(across);
    constexpr int kUp = 6;
    const Layer   bare = worn == kSand || worn == kDry ? kDry : kRock;
    const auto    bank = [&](float lx, int up, bool beside) {
        gfx::Vertex3D v{};
        const float   low = beside ? -4.0f : rim(lx), top = std::max(HillAt(lx, kVault) + 0.5f, low), t = static_cast<float>(up) / kUp;
        v.position[0] = lx, v.position[1] = low + (top - low) * t;
        v.position[2] = kVault + 2.0f + (up == 0 || up == kUp ? (up == 0 ? 0.0f : -2.0f) : 7.0f * Noise(lx / 13.0f, v.position[1] / 11.0f, 92u)); // rough, not a wall
        v.normal[1] = 0.35f, v.normal[2] = 0.94f;
        return v;
    };
    for (std::size_t i = 0; i + 1 < across.size(); i++) {
        const float a = across[i], c = across[i + 1];
        if (c - a < 0.01f || HillAt(0.5f * (a + c), kVault) < 0.5f) {
            continue;
        }
        const bool beside = std::max(std::fabs(a), std::fabs(c)) > 52.01f;
        for (int up = 0; up < kUp; up++) {
            Triangle one, two;
            one.texture = two.texture = b.ground[bare].texture;
            one.v[0] = bank(a, up, beside), one.v[1] = bank(c, up, beside), one.v[2] = bank(a, up + 1, beside);
            two.v[0] = bank(c, up + 1, beside), two.v[1] = one.v[2], two.v[2] = one.v[1];
            for (Triangle *t : {&one, &two}) {
                for (gfx::Vertex3D &v : t->v) {
                    const float lx = v.position[0], ly = v.position[1];
                    dress(v, bare, bare == kDry ? 0.85f : 1.15f);
                    v.uv[0] = lx / 110.0f, v.uv[1] = ly / 110.0f;
                }
                all.push_back(*t);
            }
        }
    }
    Gather(m.mesh, all);
}

void MakeMouths() {
    std::vector<Triangle> vault = b.mouths.empty() ? std::vector<Triangle>{} : Triangles(kCaveModel);
    std::erase_if(vault, [](const Triangle &t) { return t.name.find("/out_door") != std::string::npos || t.name.find("/obj41") != std::string::npos; });
    for (Mouth &m : b.mouths) {
        MakeMouth(m, vault);
    }
}

gfx::Vertex3D Shine(float x, float y, float z, float much) {
    constexpr std::uint8_t kWarm[3] = {128, 84, 36};
    gfx::Vertex3D          v{};
    v.position[0] = x, v.position[1] = y, v.position[2] = z, v.normal[1] = 1.0f;
    std::copy_n(kWarm, 3, v.color);
    v.color[3] = static_cast<std::uint8_t>(128.0f * much);
    return v;
}

template <class F>
void Disc(Mesh &mesh, int rings, int round, F at) { // at(how far out, angle)
    const auto first = static_cast<std::uint32_t>(mesh.vertices.size());
    mesh.ranges.push_back({.first = static_cast<std::uint32_t>(mesh.indices.size()), .count = static_cast<std::uint32_t>(rings * round * 6)});
    for (int r = 0; r <= rings; r++) {
        for (int k = 0; k < round; k++) {
            mesh.vertices.push_back(at(static_cast<float>(r) / rings, 2.0f * kPi * k / round));
            if (r < rings) {
                const std::uint32_t i = first + r * round + k, j = first + r * round + (k + 1) % round, n = round;
                mesh.indices.insert(mesh.indices.end(), {i, j, j + n, i, j + n, i + n});
            }
        }
    }
}

void MakeLamps() {
    std::vector<Triangle> post;
    for (const Town &town : b.towns) {
        for (const Piece &kind : town.kinds) {
            if (post.empty() && kind.gltf.find(kLamp) != std::string::npos) {
                post = kind.triangles;
            }
        }
    }
    if (post.empty()) {
        return;
    }
    for (std::size_t r = 0; r < b.roads.size(); r++) {
        const auto        &road = b.roads[r];
        std::vector<float> gone = {0.0f}; // so far along the road
        for (std::size_t i = 1; i < road.size(); i++) {
            gone.push_back(gone.back() + std::hypot(road[i].x - road[i - 1].x, road[i].z - road[i - 1].z));
        }
        for (const bool start : {true, false}) {
            const int town = (start ? Roads()[r].front() : Roads()[r].back()).place, map = town >= 0 ? Settings()[town].place.map : -1;
            if (map < 0 || map > 3) { // the four he rebuilds down here
                continue;
            }
            float next = 240.0f;
            bool  left = start;
            for (std::size_t n = 1; n + 1 < road.size(); n++) {
                const std::size_t i = start ? n : road.size() - 1 - n;
                const float       along = start ? gone[i] : gone.back() - gone[i];
                if (along < next || along > 0.5f * gone.back() - 0.4f * kLampApart) {
                    continue;
                }
                const float dx = road[i + 1].x - road[i - 1].x, dz = road[i + 1].z - road[i - 1].z, side = (left ? 1.0f : -1.0f) * (kRoadHalf + 14.0f) / std::max(std::hypot(dx, dz), 1e-3f);
                const float x = road[i].x - dz * side, z = road[i].z + dx * side, y = HeightAt(x, z);
                if (y < kSea + 12.0f || RoadAt(x, z).away < kRoadHalf || InPit(x, z) > -120.0f || MouthNear(x, z, kHill) != nullptr ||
                    std::ranges::any_of(b.towns, [&](const Town &t) { return TownHigh(t, x, z) != kNowhere; })) {
                    continue; // a little further on
                }
                next = along + kLampApart, left = !left;
                b.lamps.push_back({.x = x, .y = y, .z = z, .along = along, .map = map});
            }
        }
    }
    std::ranges::stable_sort(b.lamps, [](const Lamp &p, const Lamp &q) { return std::pair(p.map, p.along) < std::pair(q.map, q.along); });
    for (Lamp &lamp : b.lamps) {
        const auto  of = [&](const Lamp &l) { return l.map == lamp.map; };
        const float all = static_cast<float>(std::ranges::count_if(b.lamps, of)), before = static_cast<float>(&lamp - &*std::ranges::find_if(b.lamps, of));
        lamp.at = (before + 1.0f) / all;
        std::vector<Triangle> own = post;
        Stand(own, {.pos = {lamp.x, lamp.y - 0.5f, lamp.z}});
        lamp.first = b.lamp_mesh.ranges.size();
        Mesh one;
        Gather(one, own);
        for (Mesh::Range r : one.ranges) {
            r.first += static_cast<std::uint32_t>(b.lamp_mesh.indices.size());
            b.lamp_mesh.ranges.push_back(r);
        }
        for (const std::uint32_t i : one.indices) {
            b.lamp_mesh.indices.push_back(i + static_cast<std::uint32_t>(b.lamp_mesh.vertices.size()));
        }
        b.lamp_mesh.vertices.insert(b.lamp_mesh.vertices.end(), one.vertices.begin(), one.vertices.end());
        lamp.count = one.ranges.size();
        Disc(b.pools, 8, 20, [&](float out, float angle) {
            const float x = lamp.x + out * kPool * std::sin(angle), z = lamp.z + out * kPool * std::cos(angle);
            return Shine(x, HeightAt(x, z) + 1.2f, z, 0.55f * (1.0f - out) * (1.0f - out));
        });
    }
    Disc(b.halo, 6, 20, [](float out, float angle) { return Shine(std::sin(angle) * out, std::cos(angle) * out, 0.0f, 0.9f * std::pow(1.0f - out, 2.5f)); });
    if (std::getenv("KZ_WORLD_LOG") != nullptr) {
        for (int map = 0; map < 4; map++) {
            std::fprintf(stderr, "openworld: %d lanterns by the roads of town %d\n", static_cast<int>(std::ranges::count_if(b.lamps, [&](const Lamp &l) { return l.map == map; })), map);
        }
    }
}

void MakeLand() {
    constexpr std::size_t kPoints = static_cast<std::size_t>(kAcross + 1) * (kDown + 1);
    std::vector<float>    trees(kPoints), on_road(kPoints);
    std::vector<int>      inner(kPoints);
    b.height.assign(kPoints, 0.0f);
    b.lawn.assign(kPoints, {});
    EachRow([&](int k) {
        for (int i = 0; i <= kAcross; i++) {
            const std::size_t p = static_cast<std::size_t>(k) * (kAcross + 1) + i;
            b.height[p] = Ground(kWest + i * kStep, kNorth + k * kStep, trees[p], inner[p]);
        }
    });
    LevelRoads();
    PlaceMouths();
    for (const Mouth &m : b.mouths) { // level about a cave
        for (int k = std::max(static_cast<int>((m.z - 460.0f - kNorth) / kStep), 0); k <= std::min(static_cast<int>((m.z + 460.0f - kNorth) / kStep), kDown); k++) {
            for (int i = std::max(static_cast<int>((m.x - 460.0f - kWest) / kStep), 0); i <= std::min(static_cast<int>((m.x + 460.0f - kWest) / kStep), kAcross); i++) {
                const std::size_t p = static_cast<std::size_t>(k) * (kAcross + 1) + i;
                const float       away = std::hypot(kWest + i * kStep - m.x, kNorth + k * kStep - m.z);
                b.height[p] += (m.y - b.height[p]) * (1.0f - Smooth(kHill + 60.0f, 450.0f, away));
                trees[p] *= Smooth(kHill, kHill + 60.0f, away);
            }
        }
    }
    EachRow([&](int k) {
        for (int i = 0; i <= kAcross; i++) {
            const std::size_t p = static_cast<std::size_t>(k) * (kAcross + 1) + i;
            const float       x = kWest + i * kStep, z = kNorth + k * kStep, wide = kRoadHalf + 0.5f * kStep;
            const Nearest     road = RoadAt(x, z);
            // Within a town the land stays under its ground, but for the road itself.
            const bool in_town = road.town >= 0 && TownHigh(b.towns[road.town], x, z) != kNowhere;
            if (road.away > 330.0f || InPit(x, z) > -110.0f) {
                continue;
            }
            if (in_town && road.away > wide + 0.5f * kStep) { // and under what the road leaves of its hills (RoadCut)
                b.height[p] = std::min(b.height[p], road.y - 14.0f + std::max(0.0f, road.away - kRoadHalf - 14.0f) * 1.35f);
                continue;
            }
            const float off = std::max(0.0f, road.away - wide);
            b.height[p] = std::clamp(b.height[p], road.y - off * 0.55f, road.y + off * 0.75f);
            on_road[p] = 1.0f - Smooth(kRoadHalf - 18.0f, kRoadHalf + 22.0f, road.away);
            trees[p] *= Smooth(70.0f, 150.0f, road.away);
            inner[p] = off <= 0.0f ? -1 : inner[p];
        }
    });

    // What each point wears.
    std::vector<std::array<float, kLayers>> wears(kPoints);
    std::vector<gfx::Vertex3D>              points(kPoints);
    std::vector<char>                       over_pit(kPoints);
    EachRow([&](int k) {
        for (int i = 0; i <= kAcross; i++) {
            const std::size_t p = static_cast<std::size_t>(k) * (kAcross + 1) + i;
            const float       x = kWest + i * kStep, z = kNorth + k * kStep, h = b.height[p];
            const float       pit = InPit(x, z), gx = pit > -110.0f ? 0.0f : (At(i + 1, k) - At(i - 1, k)) / (2.0f * kStep), gz = pit > -110.0f ? 0.0f : (At(i, k + 1) - At(i, k - 1)) / (2.0f * kStep);
            const float       n = 1.0f / std::sqrt(gx * gx + gz * gz + 1.0f);
            const Nature      nature = NatureAt(x, z);
            gfx::Vertex3D    &v = points[p];
            v = {};
            v.position[0] = x, v.position[1] = h, v.position[2] = z;
            v.normal[0] = -gx * n, v.normal[1] = n, v.normal[2] = -gz * n;
            if (pit > 0.0f) { // drawn out to the rim, a little over it
                const float dx = x - kVillage[0], dz = z - kVillage[2], far = std::max(std::hypot(dx, dz), 1.0f), rim = far + pit - 8.0f;
                v.position[0] = kVillage[0] + dx / far * rim, v.position[1] = kPitRim - 3.0f, v.position[2] = kVillage[2] + dz / far * rim;
                over_pit[p] = 1;
            }
            auto       &w = wears[p];
            const float wet = 1.0f - Smooth(kSea + 18.0f, kSea + 34.0f, h + 14.0f * (Noise(x / 180.0f, z / 180.0f, 61u) - 0.5f));
            const float steep = std::max(Smooth(0.5f, 0.85f, (pit > 0.0f ? 0.9f : std::hypot(gx, gz)) + 0.25f * (Noise(x / 240.0f, z / 240.0f, 62u) - 0.5f)), Smooth(520.0f, 900.0f, h));
            const float bare = (1.0f - wet) * (1.0f - on_road[p]);
            for (int l = 0; l < kLayers; l++) {
                w[l] = nature.weight[l] < 0.04f ? 0.0f : nature.weight[l];
            }
            w[kRoad] += w[kGrass] * 0.8f * Smooth(0.62f, 0.8f, Fractal(x / 700.0f, z / 700.0f, 63u, 3, false)); // bare earth in patches, as in Norune
            for (int l = 0; l < kLayers; l++) {
                w[l] *= bare * (l == kSand ? 1.0f : 1.0f - steep);
            }
            w[kRock] += steep * bare * (1.0f - nature.weight[kSand]);
            w[kSand] += wet * (1.0f - on_road[p]);
            w[kRoad] += on_road[p] * (1.0f - 0.8f * nature.weight[kSand]), w[kSand] += on_road[p] * 0.8f * nature.weight[kSand]; // blown over in the desert
            for (float &one : w) {
                one = one < 0.03f ? 0.0f : one;
            }
            if (const Mouth *m = MouthNear(x, z, kHill + 60.0f); m != nullptr && on_road[p] <= 0.0f) { // one soil, as its hill has; under that well down
                std::ranges::fill(w, 0.0f);
                w[WornAt(NatureAt(m->x, m->z))] = 1.0f;
                v.position[1] -= std::hypot(x - m->x, z - m->z) < kHill - 80.0f ? 90.0f : 0.0f;
            }
            const auto tone = ToneAt(x, z, nature, pit > 0.0f ? 0.75f : 1.0f);
            std::copy(tone.begin(), tone.end(), v.color);
            if (inner[p] < 0 && pit < -110.0f && MouthNear(x, z, kHill) == nullptr) { // grass may stand there
                float all = 1e-6f;
                for (const float one : w) {
                    all += one;
                }
                for (int l = kGrass; l <= kDry; l++) {
                    b.lawn[p][l] = static_cast<std::uint8_t>(255.0f * w[l] / all);
                }
            }
            std::copy(tone.begin(), tone.end(), b.lawn[p].begin() + 3);
        }
    });

    // Chunk by chunk, each layer laid over the ones before it by its share of them all so far.
    std::array<std::vector<int>, kLayers> at;
    for (auto &a : at) {
        a.assign(kPoints, -1);
    }
    auto vertex = [&](int l, std::size_t p) {
        int &to = at[l][p];
        if (to < 0) {
            float so_far = 0.0f;
            for (int m = 0; m <= l; m++) {
                so_far += wears[p][m];
            }
            to = static_cast<int>(b.land[l].vertices.size());
            gfx::Vertex3D v = points[p];
            Tile(v, b.ground[l].tile);
            v.color[3] = static_cast<std::uint8_t>(std::lround(128.0f * (so_far > 0.0f ? wears[p][l] / so_far : 1.0f)));
            b.land[l].vertices.push_back(v);
        }
        return static_cast<std::uint32_t>(to);
    };
    for (int ck = 0; ck < kDown; ck += kChunk) {
        for (int ci = 0; ci < kAcross; ci += kChunk) {
            std::array<std::map<int, std::vector<std::uint32_t>>, kLayers> lists;
            float                                                          low = kFar, high = -kFar;
            for (int k = ck; k < std::min(ck + kChunk, kDown); k++) {
                for (int i = ci; i < std::min(ci + kChunk, kAcross); i++) {
                    const std::size_t p = static_cast<std::size_t>(k) * (kAcross + 1) + i, q = p + 1, r = p + kAcross + 1, s = r + 1;
                    const float       top = std::max({b.height[p], b.height[q], b.height[r], b.height[s]});
                    if (top < kSea - 90.0f && CoastAt(kWest + i * kStep, kNorth + k * kStep) < 0.0f) {
                        continue; // the sea covers it
                    }
                    low = std::min({low, b.height[p], b.height[q], b.height[r], b.height[s]}), high = std::max(high, top);
                    const int town = std::min({inner[p], inner[q], inner[r], inner[s]});
                    for (const auto &t : {std::array{p, r, q}, std::array{s, q, r}}) {
                        if (over_pit[t[0]] + over_pit[t[1]] + over_pit[t[2]] == 3) {
                            continue;
                        }
                        for (int l = 0; l < kLayers; l++) {
                            if (wears[t[0]][l] + wears[t[1]][l] + wears[t[2]][l] > 0.0f) {
                                for (const std::size_t c : t) {
                                    lists[l][town].push_back(vertex(l, c));
                                }
                            }
                        }
                    }
                }
            }
            const float wide = 0.5f * kChunk * kStep;
            for (int l = 0; l < kLayers; l++) {
                for (const auto &[town, list] : lists[l]) {
                    Mesh::Range range{.texture = town, .first = static_cast<std::uint32_t>(b.land[l].indices.size()), .count = static_cast<std::uint32_t>(list.size())};
                    range.at[0] = kWest + ci * kStep + wide, range.at[1] = 0.5f * (low + high), range.at[2] = kNorth + ck * kStep + wide;
                    range.radius = std::hypot(wide, wide, 0.5f * (high - low));
                    b.land[l].indices.insert(b.land[l].indices.end(), list.begin(), list.end());
                    b.land[l].ranges.push_back(range);
                }
            }
        }
    }
    MakeSea();
    MakeMouths();
    MakeTrees(trees, inner, on_road, points);
}

// A town's hills and walls where the roads go through: the pieces near a road made small, then lowered.
void CutTown(Town &town) {
    const Place               &place = town.set->place;
    Mesh                      &mesh = town.mesh;
    std::vector<std::uint32_t> indices;
    for (Mesh::Range &r : mesh.ranges) {
        const auto first = static_cast<std::uint32_t>(indices.size());
        for (std::uint32_t i = r.first; i + 2 < r.first + r.count; i += 3) {
            CutTriangle(place, mesh.vertices, mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2], place.x, place.z, indices);
        }
        r.first = first, r.count = static_cast<std::uint32_t>(indices.size()) - first;
    }
    mesh.indices = std::move(indices);
    for (gfx::Vertex3D &v : mesh.vertices) {
        v.position[1] = std::min(v.position[1], RoadCut(place, place.x + v.position[0], place.z + v.position[2]));
    }
    for (int c = 0; c < kSide * kSide; c++) {
        const float cut = town.kind[c] != kBuilt ? kFar : RoadCut(place, place.x + (c % kSide - kHalf + 0.5f) * kCell, place.z + (c / kSide - kHalf + 0.5f) * kCell);
        if (cut < town.high[c]) {
            town.high[c] = cut;
            town.floor[c] = 0;
        }
    }
}

void NameTextures() {
    b.name.resize(b.uri.size());
    for (std::size_t i = 0; i < b.uri.size(); i++) {
        const std::string file = b.uri[i].substr(b.uri[i].rfind('/') + 1);
        const json        list = Json(Document(b.uri[i]));
        for (const auto &entry : list.is_object() ? list.value("entries", json::array()) : json::array()) {
            for (const auto &picture : entry.value("pictures", json::array())) {
                if (std::ranges::any_of(picture.value("levels", json::array()), [&](const json &level) { return level == file; })) {
                    b.name[i] = entry.value("name", "");
                }
            }
        }
    }
}

// Fades a picture's last eighth, right and bottom, into its first: side by side with itself no edge shows.
void Seamless(Picture &p) {
    const auto fade = [&p](int along, int across, std::size_t step, std::size_t line) {
        const int band = along / 8;
        for (int k = 0; k < across; k++) {
            for (int i = along - band; i < along; i++) {
                const float t = static_cast<float>(i - along + band + 1) / static_cast<float>(band);
                for (int c = 0; c < 3; c++) {
                    std::uint8_t      &to = p.rgba[k * line + i * step + c];
                    const std::uint8_t from = p.rgba[k * line + (along - 1 - i) * step + c];
                    to = static_cast<std::uint8_t>(static_cast<float>(to) + (static_cast<float>(from) - static_cast<float>(to)) * t);
                }
            }
        }
    };
    const std::size_t row = static_cast<std::size_t>(p.w) * 4;
    if (!p.rgba.empty()) {
        fade(p.w, p.h, 4, row);
        fade(p.h, p.w, row, 4);
    }
}

void Shrink(Picture &p, int times = 16) {
    int w = p.w, h = p.h;
    for (const std::vector<std::uint8_t> *from = &p.rgba; times-- > 0 && !from->empty() && w >= 4 && h >= 4; from = &p.smaller.back()) {
        std::vector<std::uint8_t> half(static_cast<std::size_t>(w / 2) * (h / 2) * 4);
        for (int y = 0; y < h / 2; y++) {
            for (int x = 0; x < w / 2; x++) {
                for (int c = 0; c < 4; c++) {
                    const std::size_t at = (static_cast<std::size_t>(2 * y) * w + 2 * x) * 4 + c, below = at + static_cast<std::size_t>(w) * 4;
                    half[(static_cast<std::size_t>(y) * (w / 2) + x) * 4 + c] =
                        static_cast<std::uint8_t>(((*from)[at] + (*from)[at + 4] + (*from)[below] + (*from)[below + 4]) / 4);
                }
            }
        }
        p.smaller.reserve(16); // `from` stays where it is
        p.smaller.push_back(std::move(half));
        w /= 2, h /= 2;
    }
}

// Its light and dark patches evened out, so that it makes no pattern laid side by side a hundred times; the fine grain stays.
void Even(Picture &p) {
    p.smaller.clear();
    Shrink(p);
    int w = p.w, h = p.h;
    std::size_t level = 0;
    for (; level < p.smaller.size() && std::max(w, h) > 16; level++) {
        w /= 2, h /= 2;
    }
    if (level == 0) {
        return;
    }
    const std::vector<std::uint8_t> &rough = p.smaller[level - 1];
    float                            mean[3]{};
    for (std::size_t i = 0; i < rough.size(); i++) {
        if (i % 4 < 3) {
            mean[i % 4] += 4.0f * static_cast<float>(rough[i]) / static_cast<float>(rough.size());
        }
    }
    for (int y = 0; y < p.h; y++) {
        for (int x = 0; x < p.w; x++) {
            const float  fx = (static_cast<float>(x) + 0.5f) * static_cast<float>(w) / static_cast<float>(p.w) + static_cast<float>(w) - 0.5f;
            const float  fy = (static_cast<float>(y) + 0.5f) * static_cast<float>(h) / static_cast<float>(p.h) + static_cast<float>(h) - 0.5f;
            const int    ix = static_cast<int>(fx), iy = static_cast<int>(fy);
            const float  u = fx - static_cast<float>(ix), v = fy - static_cast<float>(iy);
            const auto   at = [&](int i, int k, int c) { return static_cast<float>(rough[(static_cast<std::size_t>(k % h) * w + i % w) * 4 + c]); };
            std::uint8_t *to = &p.rgba[(static_cast<std::size_t>(y) * p.w + x) * 4];
            for (int c = 0; c < 3; c++) {
                const float here = (at(ix, iy, c) * (1.0f - u) + at(ix + 1, iy, c) * u) * (1.0f - v) + (at(ix, iy + 1, c) * (1.0f - u) + at(ix + 1, iy + 1, c) * u) * v;
                to[c] = static_cast<std::uint8_t>(std::clamp(static_cast<float>(to[c]) * (1.0f + 0.85f * (mean[c] / std::max(here, 8.0f) - 1.0f)), 0.0f, 255.0f));
            }
        }
    }
}

// The Seasons mod (patches/with): the season a picture shows now, 0 as the game has it, and that painted on it.
int  SeasonOf(int picture) { return (void)picture, 0; }
void SeasonPaint(int picture, int season, Picture &p) { (void)picture, (void)season, (void)p; }

void Dress(Picture &p, int picture, int season) {
    if (season != 0 && !p.rgba.empty()) {
        SeasonPaint(picture, season, p);
    }
    for (int layer = 0; layer < kLayers; layer++) {
        if (b.ground[layer].texture == picture && (season != 0 || layer == kGrass || layer == kRoad)) { // else it tiles as it is
            Seamless(p);
        }
        if (b.ground[layer].texture == picture && layer <= kForest && !p.rgba.empty()) {
            Even(p);
        }
    }
    p.smaller.clear();
    Shrink(p);
}

Picture Open(const std::vector<std::uint8_t> &png, int picture) {
    Picture p;
    if (!dc::platform::PngDecodeRgba(png, p.w, p.h, p.rgba)) {
        return {};
    }
    const bool near_by = std::ranges::any_of(b.ground, [&](const Work::Wear &w) { return w.texture == picture; }) || picture == b.sea_texture ||
                         picture == b.tree_texture || b.uri[picture].find("gedit/s04/") != std::string::npos || b.uri[picture].find("/d01m01_") != std::string::npos;
    for (; !near_by && std::max(p.w, p.h) > 512; p.w /= 2, p.h /= 2) { // a town is only ever seen from afar: a quarter of the memory
        p.smaller.clear();
        Shrink(p, 1);
        p.rgba = std::move(p.smaller.front());
    }
    return p;
}

// Pictures painted anew on threads of their own when their season comes; until one is done the last stays.
struct Canvas {
    int                       picture = -1, season = 0;
    std::vector<std::uint8_t> png; // or, opened already,
    Picture                   p;
};
struct Painters {
    std::mutex              mutex;
    std::condition_variable more, done;
    std::deque<Canvas>      blank, painted;
    std::vector<std::thread> hands;
    int                     busy = 0; // given out and not yet taken back
};
Painters &g_painters = *new Painters; // never freed: the game may quit while they work

void Paint(Canvas canvas) {
    std::lock_guard lock(g_painters.mutex);
    g_painters.blank.push_back(std::move(canvas));
    g_painters.busy++;
    g_painters.more.notify_one();
    if (static_cast<int>(g_painters.hands.size()) < std::clamp(static_cast<int>(std::thread::hardware_concurrency()) - 2, 1, 12)) {
        g_painters.hands.emplace_back([] {
            for (std::unique_lock lock(g_painters.mutex);;) {
                g_painters.more.wait(lock, [] { return !g_painters.blank.empty() || b.quit; });
                if (b.quit) {
                    return;
                }
                Canvas canvas = std::move(g_painters.blank.front());
                g_painters.blank.pop_front();
                lock.unlock();
                if (!canvas.png.empty()) {
                    canvas.p = Open(canvas.png, canvas.picture);
                }
                Dress(canvas.p, canvas.picture, canvas.season);
                lock.lock();
                g_painters.painted.push_back(std::move(canvas));
                g_painters.done.notify_one();
            }
        });
    }
}

void Make() {
    const auto began = std::chrono::steady_clock::now();
    NameTextures();
    for (Town &town : b.towns) {
        if (b.quit) {
            return;
        }
        MakeTown(town);
        for (Piece &kind : town.kinds) {
            kind.triangles = Triangles(kind.gltf);
        }
    }
    MakeVillage();
    MakeRoads();
    MakeLand();
    for (Town &town : b.towns) {
        if (b.quit) {
            return;
        }
        CutTown(town);
    }
    MakeLamps();
    std::vector<Triangle> castle; // as the game's scene of it seen from afar has it
    for (const Part &part : PartsOf("s14", "s1401")) {
        castle = Triangles(part.gltf);
        Stand(castle, part);
    }
    for (Triangle &t : castle) {
        for (gfx::Vertex3D &v : t.v) {
            constexpr float kSize = 0.42f;
            v.position[0] = kCastle[0] + v.position[0] * kSize, v.position[1] = kCastle[1] + v.position[1] * kSize, v.position[2] = kCastle[2] + (v.position[2] - 1100.0f) * kSize;
        }
    }
    Gather(b.castle, castle);
    b.name.resize(b.uri.size());
    b.pictures.resize(b.uri.size());
    std::atomic<std::size_t> next = 0;
    std::vector<std::thread> threads;
    for (int n = 0; n < 6; n++) {
        threads.emplace_back([&] {
            for (std::size_t i = next++; i < b.uri.size() && !b.quit; i = next++) {
                b.pictures[i] = Open(File(b.uri[i]), static_cast<int>(i));
                Dress(b.pictures[i], static_cast<int>(i), 0);
            }
        });
    }
    for (std::thread &t : threads) {
        t.join();
    }
    if (std::getenv("KZ_WORLD_LOG") != nullptr) {
        std::fprintf(stderr, "openworld: made in %.1f s\n", std::chrono::duration<float>(std::chrono::steady_clock::now() - began).count());
    }
    b.made = true;
}

// ---- Drawing -------------------------------------------------------------------------------------------------------

gfx::TextureHandle Upload(Picture &p) {
    if (p.rgba.empty()) {
        return gfx::kNullTexture;
    }
    gfx::TextureDesc desc;
    desc.width = static_cast<std::uint32_t>(p.w), desc.height = static_cast<std::uint32_t>(p.h);
    desc.mip_levels = static_cast<std::uint32_t>(1 + p.smaller.size());
    desc.has_alpha = true;
    const gfx::TextureHandle texture = gfx::CreateTexture(desc);
    for (std::uint32_t level = 0; texture != gfx::kNullTexture && level < desc.mip_levels; level++) {
        gfx::UpdateTextureNow(texture, level, 0, 0, desc.width >> level, desc.height >> level, (level == 0 ? p.rgba : p.smaller[level - 1]).data());
    }
    p = Picture{};
    return texture;
}

void Upload(Mesh &mesh) {
    if (!mesh.vertices.empty() && !mesh.indices.empty()) {
        mesh.handle = gfx::CreateMesh(mesh.vertices, mesh.indices);
    }
    mesh.vertices = {};
    mesh.indices = {};
}

// What the Weather mod, and the Seasons mod's snow, make of a surface that wears the game's texture `name`.
void SeasonStart() {}
void SeasonLook(const std::string &name, const float model[4][4], gfx::MeshConstants &constants) { (void)name, (void)model, (void)constants; }
void WeatherLook(const std::string &name, const float model[4][4], gfx::MeshConstants &constants) { (void)name, (void)model, (void)constants; }
// The sea as the Water Remaster mod draws water: whether it does.
bool SeaLook(const float model[4][4], gfx::MeshConstants &constants) { return (void)model, (void)constants, false; }

struct View { // the sides of what is seen, in the world's coordinates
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

} // namespace

std::span<const Place> Places() {
    static Place     places[8];
    static const int count = [] {
        int n = 0;
        for (const Setting &s : Settings()) {
            places[n++] = s.place;
        }
        return n;
    }();
    return {places, static_cast<std::size_t>(count)};
}

const Place *PlaceOf(int map) {
    const auto it = std::ranges::find(Places(), map, &Place::map);
    return it == Places().end() ? nullptr : &*it;
}

void Quit() {
    {
        std::lock_guard lock(g_painters.mutex);
        b.quit = true;
    }
    g_painters.more.notify_all();
    for (std::thread &hand : g_painters.hands) {
        hand.join();
    }
    if (b.maker.joinable()) {
        b.maker.join();
    }
    AheadQuit();
}

void LandStart() {
    if (b.started) {
        return;
    }
    b.started = true;
    for (const Setting &s : Settings()) {
        ReadPlace(s.place.folder);
        Town &town = b.towns.emplace_back();
        town.set = &s;
        if (s.place.map < TOWN_COUNT) {
            KindsOf(s.place.folder, town.kinds, town.fields);
        }
    }
    ReadModel(InScene("e01", "e01t02")); // the cacti
    ReadPlace("s14", "s1401");
    ReadPlace("s04");
    if (!Caves().empty()) {
        ReadModel(kCaveModel);
    }
    // A picture of a town's picture file by its number there, whether or not one of the models wears it.
    auto find = [](const std::string &pack, const std::string &number) {
        for (const std::string &uri : b.uri) {
            if (uri.find("/" + pack + "_img-") != std::string::npos) {
                const int t = Texture(uri.substr(0, uri.rfind('_') + 1) + number + ".png");
                Read(b.uri[t]);
                return t;
            }
        }
        return -1;
    };
    // Tiles near the size the towns lay them at, so that the ground does not change its grain at their edge.
    b.ground[kGrass] = {find("e01b01", "13"), 200.0f};
    b.ground[kForest] = {find("e02b01", "1"), 170.0f};
    b.ground[kDry] = {find("e04b01", "4"), 230.0f};
    b.ground[kSand] = {find("e04b01", "0"), 230.0f};
    b.ground[kRock] = {find("s50b01", "2"), 150.0f};
    b.ground[kRoad] = {find("e01b01", "1"), 240.0f};
    b.sea_texture = find("e01b02", "0");
    b.pond = find("s04b02", "2");
    for (const std::string &uri : b.uri) {
        Read(Document(uri));
    }
    b.maker = std::thread(Make);
}

// Puts up what the painters have done, `most` of it.
void Hang(int most) {
    for (; most > 0; most--) {
        Canvas canvas;
        {
            std::lock_guard lock(g_painters.mutex);
            if (g_painters.painted.empty()) {
                return;
            }
            canvas = std::move(g_painters.painted.front());
            g_painters.painted.pop_front();
            g_painters.busy--;
        }
        if (const gfx::TextureHandle made = Upload(canvas.p); made != gfx::kNullTexture) {
            if (b.textures[canvas.picture] != gfx::kNullTexture) {
                gfx::DestroyTexture(b.textures[canvas.picture]);
            }
            b.textures[canvas.picture] = made;
        }
    }
}

void SeasonsFollow() {
    Hang(2);
    static std::size_t next = 0;
    for (int n = 0; n < 8; n++) {
        next = (next + 1) % b.uri.size();
        const int picture = static_cast<int>(next), season = b.evergreen.contains(picture) ? 0 : SeasonOf(picture);
        if (season == b.season[picture]) {
            continue;
        }
        {
            std::lock_guard lock(g_painters.mutex);
            if (g_painters.busy > 8) {
                return;
            }
        }
        b.season[picture] = season;
        Canvas canvas{.picture = picture, .season = season};
        if (dc::data::DataReadReadFile(b.uri[picture], canvas.png)) {
            Paint(std::move(canvas));
        }
        return; // one file a frame
    }
}

bool LandReady() {
    if (b.ready || !b.started) {
        return b.ready;
    }
    while (!b.made) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    SeasonStart();
    b.textures.resize(b.pictures.size(), gfx::kNullTexture);
    b.season.resize(b.pictures.size());
    for (std::size_t i = 0; i < b.pictures.size(); i++) {
        b.season[i] = b.evergreen.contains(static_cast<int>(i)) ? 0 : SeasonOf(static_cast<int>(i));
        if (b.season[i] == 0) {
            b.textures[i] = Upload(b.pictures[i]);
        } else {
            Paint({.picture = static_cast<int>(i), .season = b.season[i], .p = std::move(b.pictures[i])});
        }
    }
    b.pictures = {};
    for (;;) {
        Hang(1000);
        std::unique_lock lock(g_painters.mutex);
        if (g_painters.busy == 0) {
            break;
        }
        g_painters.done.wait(lock, [] { return !g_painters.painted.empty(); });
    }
    if (std::getenv("KZ_WORLD_LOG") != nullptr) {
        std::size_t vertices = 0, triangles = 0;
        for (const Mesh &m : b.land) {
            vertices += m.vertices.size(), triangles += m.indices.size() / 3;
        }
        std::size_t bytes = 0;
        for (const gfx::TextureHandle t : b.textures) {
            const auto info = gfx::GetTextureInfo(t);
            bytes += info ? static_cast<std::size_t>(info->width) * info->height * 16 / 3 : 0;
        }
        std::fprintf(stderr, "openworld: %zu MB of pictures\n", bytes >> 20);
        std::fprintf(stderr, "openworld: land %zu vertices %zu triangles, %zu trees, sea %zu, %zu textures\n", vertices, triangles, b.tree_at.size() / kStandsIn,
                     b.sea.indices.size() / 3, b.textures.size());
        for (const Town &t : b.towns) {
            std::fprintf(stderr, "openworld: %s at %.0f %.0f, %zu triangles, plots at %.1f\n", t.set->place.folder, t.set->place.x, t.set->place.z, t.mesh.indices.size() / 3, t.plot);
        }
    }
    for (Mesh &m : b.land) {
        Upload(m);
    }
    for (Town &t : b.towns) {
        Upload(t.mesh);
    }
    Upload(b.sea), Upload(b.trees), Upload(b.castle);
    for (Mesh &m : b.village) {
        Upload(m);
    }
    for (Mouth &m : b.mouths) {
        Upload(m.mesh);
    }
    Upload(b.lamp_mesh), Upload(b.pools), Upload(b.halo);
    b.files.clear();
    b.ready = true;
    return true;
}

void PlotsFollow(const Place &here) {
    for (Town &town : b.towns) {
        const int map = town.set->place.map;
        if (map == here.map || town.kinds.empty() || SaveData == nullptr) {
            continue;
        }
        int                      count = 0;
        const SV_GRD_PART       *saved = SaveData->GetParts(map, &count);
        std::vector<SV_GRD_PART> placed(saved, saved + (saved != nullptr ? count : 0));
        PlacedBesides(map, placed);
        std::vector<float> now;
        for (const SV_GRD_PART &p : placed) {
            now.insert(now.end(), {static_cast<float>(p.part_id), static_cast<float>(p.rot_y), p.pos_x, p.pos_y, p.pos_z});
        }
        for (int plot = 0; plot < 24; plot++) {
            const SV_EDIT_PARTS_INFO *info = SaveData->GetEditPartsInfo(map, plot);
            for (int e = 0; e < 6; e++) {
                now.push_back(info != nullptr && info->element_enabled[e] != 0 ? 1.0f : 0.0f);
            }
        }
        if (now == town.built) {
            continue;
        }
        town.built = std::move(now);
        if (town.plots.handle != gfx::kNullMesh) {
            gfx::DestroyMesh(town.plots.handle);
        }
        Build(town, placed);
        if (std::getenv("KZ_WORLD_LOG") != nullptr) {
            std::fprintf(stderr, "openworld: %s has %zu parts, %zu triangles\n", town.set->place.folder, placed.size(), town.plots.indices.size() / 3);
        }
        Upload(town.plots);
        if (!kCoop) {
            return; // one a frame
        }
    }
}

float InPit(float x, float z) {
    const float dx = x - kVillage[0], dz = z - kVillage[2], far = std::hypot(dx, dz);
    return far > 1200.0f ? 420.0f - far : MouthAt(std::fmod(std::atan2(dx, dz) * 180.0f / kPi + 360.0f, 360.0f)) - far;
}

// Brownboo lies in its own light, whatever the hour up here, and the day falls in from above.
void VillageDraw(const gfx::MeshConstants &day, const gfx::DrawState &state, gfx::TextureBinding binding, const gfx::MeshTransform &transform) {
    constexpr float    kLights[3][2][3] = {{{0, 1, 0}, {40, 50, 75}}, {{0, -1, 0}, {15, 65, 50}}, {{0, 0, 1}, {65, 65, 15}}}; // gedit/s04/mapinfo.cfg
    constexpr float    kAmbient[3] = {10, 18, 10}, kHaze[4] = {128.0f, 0.0f, 128.0f, 255.0f}; // as thick as it gets down there
    constexpr std::uint8_t kHazeColor[3] = {40, 75, 90};
    gfx::MeshConstants own = day;
    own.light_count = 3;
    std::copy_n(kHaze, 4, own.fog);
    for (int c = 0; c < 3; c++) {
        own.ambient[c] = kAmbient[c] / 128.0f;
        for (int l = 0; l < 3; l++) {
            own.light_direction[l][c] = -kLights[l][0][c], own.light_color[l][c] = kLights[l][1][c] / 128.0f;
        }
    }
    gfx::MeshConstants bright = own;
    bright.flags &= ~static_cast<std::uint32_t>(gfx::kMeshLit);
    gfx::DrawState solid = state, add = state;
    std::copy_n(kHazeColor, 3, solid.fog_color);
    gfx::DrawState rock = solid, sheet = solid;
    rock.blend = false;
    solid.alpha_test = true, solid.alpha_func = gfx::AlphaFunc::GEqual, solid.alpha_ref = 0x40;
    sheet.depth_write = add.depth_write = false;
    add.alpha = {.a = 0, .b = 2, .c = 0, .d = 1, .fix = 0x80}; // Cs * As + Cd
    std::fill_n(add.fog_color, 3, std::uint8_t{0});
    const auto draw = [&](int look, const gfx::MeshConstants &with, const gfx::DrawState &how) {
        for (const Mesh::Range &r : b.village[look].ranges) {
            binding.texture = b.textures[r.texture];
            if (b.village[look].handle != gfx::kNullMesh) {
                gfx::DrawMesh(b.village[look].handle, r.first, r.count, with, binding, how, &transform);
            }
        }
    };
    draw(kShaftRock, own, rock);
    draw(kShaftRock, day, state); // over it, as far as the day reaches
    draw(kLitByIt, own, solid);
    draw(kGlowing, bright, solid);
    draw(kSheet, bright, sheet);
    draw(kShining, bright, add);
}

// The lanterns' light, from dusk to dawn: a pool on the ground and a glow about the glass.
void LampsShine(const Place &here, const std::vector<std::size_t> &lit, const gfx::DrawState &state) {
    const float night = Smooth(4.6f, 6.0f, NowTime) * (1.0f - Smooth(9.0f, 10.2f, NowTime)); // a day of 12: day, evening, night, morning
    if (night <= 0.0f || lit.empty()) {
        return;
    }
    const RenderInfo &info = mgRenderInfo;
    gfx::DrawState    add = state;
    add.depth_write = false;
    add.alpha = {.a = 0, .b = 2, .c = 0, .d = 1, .fix = 0x80}; // Cs * As + Cd
    const auto draw = [&](const Mesh &mesh, const Mesh::Range &r, const float at[4][4]) {
        gfx::MeshConstants with{};
        gfx::MeshTransform transform{};
        render::Draw3DSceneConstants(with, info, at, &transform);
        with.flags = gfx::kMeshVertexColor;
        std::fill_n(with.diffuse, 4, 1.0f);
        std::fill_n(with.ambient_material, 4, 1.0f);
        with.diffuse[3] = night;
        gfx::DrawMesh(mesh.handle, r.first, r.count, with, {}, add, &transform);
    };
    sceVu0FVECTOR eye{};
    NowCamera->GetPos(eye);
    for (const std::size_t n : lit) {
        const Lamp &lamp = b.lamps[n];
        const float ground[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {-here.x, 0, -here.z, 1}};
        draw(b.pools, b.pools.ranges[n], ground);
        constexpr float kGlow = 17.0f;
        const float     at[3] = {lamp.x - here.x, lamp.y + kLampHigh, lamp.z - here.z};
        float           to[3] = {eye[0] - at[0], eye[1] - at[1], eye[2] - at[2]};
        const float     far = std::max(std::hypot(to[0], to[1], to[2]), 1.0f), flat = std::max(std::hypot(to[0], to[2]), 1e-3f);
        for (float &t : to) {
            t /= far;
        }
        const float side[3] = {to[2] * far / flat, 0.0f, -to[0] * far / flat};
        const float up[3] = {to[1] * side[2], to[2] * side[0] - to[0] * side[2], -to[1] * side[0]};
        const float size = kGlow + 0.012f * far, before = std::min(5.0f, 0.3f * far); // far ones are still seen, and it lies before the glass
        const float glow[4][4] = {{side[0] * size, 0, side[2] * size, 0}, {up[0] * size, up[1] * size, up[2] * size, 0}, {to[0], to[1], to[2], 0},
                                  {at[0] + to[0] * before, at[1] + to[1] * before, at[2] + to[2] * before, 1}};
        draw(b.halo, b.halo.ranges.front(), glow);
    }
}

// ---- The meadows -----------------------------------------------------------------------------------------------------

// The Modern Grass mod's grass and flowers, if it is there, on the land near him: grown on its threads, a square at a time.
constexpr bool kMeadows = false;
void Sow(render::Draw3DVisual &ground) { (void)ground; }
void Show(const render::Draw3DVisual &ground, std::size_t strip, const gfx::MeshConstants &with, const gfx::TextureBinding &texture, const gfx::DrawState &state, const gfx::MeshTransform &transform, float reach) {
    (void)ground, (void)strip, (void)with, (void)texture, (void)state, (void)transform, (void)reach;
}

constexpr int   kMeadow = 12, kFiner = 4; // squares of the land to a side of one; how many parts each is cut into
constexpr float kMeadowReach = 1000.0f;   // it has faded out that far from the eye

std::unique_ptr<render::Draw3DVisual> MeadowAt(int ci, int ck) {
    constexpr int kSide = kMeadow * kFiner + 1;
    auto          out = std::make_unique<render::Draw3DVisual>();
    out->vertex_colour = true;
    std::vector<std::array<float, 3>> shares;
    for (int k = 0; k < kSide; k++) {
        for (int i = 0; i < kSide; i++) {
            const float x = kWest + (static_cast<float>(ci) + static_cast<float>(i) / kFiner) * kStep, z = kNorth + (static_cast<float>(ck) + static_cast<float>(k) / kFiner) * kStep;
            const int   pi = std::min(ci + i / kFiner, kAcross - 1), pk = std::min(ck + k / kFiner, kDown - 1);
            const float u = static_cast<float>(i % kFiner) / kFiner, v = static_cast<float>(k % kFiner) / kFiner;
            const auto *of = &b.lawn[static_cast<std::size_t>(pk) * (kAcross + 1) + pi];
            const auto  mix = [&](int c) { return (of[0][c] * (1.0f - u) + of[1][c] * u) * (1.0f - v) + (of[kAcross + 1][c] * (1.0f - u) + of[kAcross + 2][c] * u) * v; };
            gfx::Vertex3D &at = out->vertices.emplace_back();
            at.position[0] = x, at.position[1] = HeightAt(x, z), at.position[2] = z;
            const float gx = (HeightAt(x + 0.5f * kStep, z) - HeightAt(x - 0.5f * kStep, z)) / kStep, gz = (HeightAt(x, z + 0.5f * kStep) - HeightAt(x, z - 0.5f * kStep)) / kStep;
            const float n = 1.0f / std::sqrt(gx * gx + gz * gz + 1.0f);
            at.normal[0] = -gx * n, at.normal[1] = n, at.normal[2] = -gz * n;
            for (int c = 0; c < 3; c++) {
                at.color[c] = static_cast<std::uint8_t>(mix(3 + c));
            }
            at.color[3] = 128;
            const float rough = 0.4f * (Noise(x / 45.0f, z / 45.0f, 91u) - 0.5f); // a ragged edge
            shares.push_back({mix(0) / 255.0f + rough, mix(1) / 255.0f + rough, mix(2) / 255.0f + rough});
        }
    }
    static constexpr const char *kGrows[] = {"e01b02", "e02b02", "e04b13", ""}; // as these of the towns' grounds; the last: bare
    std::array<std::vector<std::uint32_t>, 4> lists;
    for (int k = 0; k + 1 < kSide; k++) {
        for (int i = 0; i + 1 < kSide; i++) {
            const std::uint32_t p = static_cast<std::uint32_t>(k * kSide + i), q = p + 1, o = p + kSide, s = o + 1;
            for (const auto &t : {std::array{p, o, q}, std::array{s, q, o}}) {
                float all[4] = {0.0f, 0.0f, 0.0f, 1.2f}; // of three corners
                for (const std::uint32_t c : t) {
                    for (int l = 0; l < 3; l++) {
                        all[l] += shares[c][l];
                    }
                }
                auto &list = lists[std::ranges::max_element(all) - all];
                list.insert(list.end(), t.begin(), t.end());
            }
        }
    }
    for (std::size_t l = 0; l < lists.size(); l++) {
        render::Draw3DStrip &strip = out->strips.emplace_back();
        strip.texture_name = kGrows[l], strip.ground_world_uv = true; // no look at the town's picture of that name
        strip.first_index = static_cast<std::uint32_t>(out->indices.size()), strip.index_count = static_cast<std::uint32_t>(lists[l].size());
        for (const std::uint32_t c : lists[l]) { // corners of its own: each layer lies its own way
            gfx::Vertex3D v = out->vertices[c];
            if (l < 3) {
                Tile(v, b.ground[l].tile);
            }
            out->indices.push_back(static_cast<std::uint32_t>(out->vertices.size()));
            out->vertices.push_back(v);
        }
    }
    const bool bare = lists[0].empty() && lists[1].empty() && lists[2].empty();
    if (!bare) {
        Sow(*out);
    } else {
        out->strips.clear();
    }
    out->vertices = {}, out->indices = {};
    return out;
}

// Those around the eye made, nearest first, one a call; those left behind dropped.
void MeadowsFollow(float x, float y, float z) {
    constexpr float kWide = kMeadow * kStep;
    const float     over = std::max(0.0f, y - HeightAt(x, z));
    const auto      away = [&](int i, int k) {
        const float west = kWest + static_cast<float>(i) * kStep, north = kNorth + static_cast<float>(k) * kStep;
        return std::hypot(x - std::clamp(x, west, west + kWide), z - std::clamp(z, north, north + kWide), over);
    };
    std::erase_if(b.meadows, [&](const auto &m) { return away(m.first[0], m.first[1]) > kMeadowReach + 500.0f; });
    const int          mi = static_cast<int>(std::floor((x - kWest) / kWide)) * kMeadow, mk = static_cast<int>(std::floor((z - kNorth) / kWide)) * kMeadow;
    std::array<int, 2> next{};
    float              best = kMeadowReach + 200.0f;
    for (int k = mk - 3 * kMeadow; k <= mk + 3 * kMeadow; k += kMeadow) {
        for (int i = mi - 3 * kMeadow; i <= mi + 3 * kMeadow; i += kMeadow) {
            if (i >= 0 && k >= 0 && i + kMeadow < kAcross && k + kMeadow < kDown && away(i, k) < best && !b.meadows.contains({i, k})) {
                best = away(i, k), next = {i, k};
            }
        }
    }
    if (best < kMeadowReach + 200.0f) {
        b.meadows[next] = MeadowAt(next[0], next[1]);
    }
}

void LandDraw(const Place &here) {
    const RenderInfo  &info = mgRenderInfo;
    const float        model[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {-here.x, 0, -here.z, 1}};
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
    state.alpha_test = false;
    state.cull = gfx::CullMode::None;
    gfx::TextureBinding binding{};
    binding.filter = gfx::Filter::Linear;
    binding.wrap_u = binding.wrap_v = gfx::Wrap::Repeat;
    auto draw = [&](const Mesh &mesh, const Mesh::Range &r, const gfx::MeshConstants &with, const gfx::DrawState &how) {
        if (mesh.handle != gfx::kNullMesh && r.count > 0) {
            gfx::DrawMesh(mesh.handle, r.first, r.count, with, binding, how, &transform);
        }
    };
    auto wear = [&](int texture, const float at[4][4], gfx::MeshConstants with) { // binds it; returns how it is lit
        const bool has = texture >= 0 && texture < static_cast<int>(b.textures.size());
        binding.texture = has ? b.textures[texture] : gfx::kNullTexture;
        if (has) {
            WeatherLook(b.name[texture], at, with);
            SeasonLook(b.name[texture], at, with);
        }
        return with;
    };
    for (int l = 0; l < kLayers; l++) {
        const gfx::MeshConstants with = wear(b.ground[l].texture, model, constants);
        for (const Mesh::Range &r : b.land[l].ranges) {
            if ((r.texture < 0 || Places()[r.texture].map != here.map) && view.Sees(r.at, r.radius)) {
                draw(b.land[l], r, with, state);
            }
        }
    }

    sceVu0FVECTOR eye{};
    NowCamera->GetPos(eye);
    if (kMeadows) {
        MeadowsFollow(eye[0] + here.x, eye[1], eye[2] + here.z);
        for (int l = kGrass; l <= kDry; l++) {
            const gfx::MeshConstants with = wear(b.ground[l].texture, model, constants);
            for (const auto &[at, ground] : b.meadows) {
                if (!ground->strips.empty()) {
                    Show(*ground, static_cast<std::size_t>(l), with, binding, state, transform, kMeadowReach);
                }
            }
        }
    }

    // The woods, the other towns and the castle: their pictures' holes left out.
    gfx::DrawState cut = state;
    cut.alpha_test = true;
    cut.alpha_func = gfx::AlphaFunc::GEqual;
    cut.alpha_ref = 0x40;
    for (const Mouth &m : b.mouths) {
        if (const float middle[3] = {m.x, m.y, m.z}; view.Sees(middle, kHill)) {
            for (const Mesh::Range &r : m.mesh.ranges) {
                draw(m.mesh, r, wear(r.texture, model, constants), cut);
            }
        }
    }
    std::vector<std::size_t> lit;
    for (std::size_t n = 0; n < b.lamps.size(); n++) {
        const Lamp &lamp = b.lamps[n];
        const float middle[3] = {lamp.x, lamp.y + 18.0f, lamp.z};
        if (Rebuilt(lamp.map) < lamp.at - 1e-3f || !view.Sees(middle, kPool)) {
            continue;
        }
        lit.push_back(n);
        for (std::size_t r = lamp.first; r < lamp.first + lamp.count; r++) {
            draw(b.lamp_mesh, b.lamp_mesh.ranges[r], wear(b.lamp_mesh.ranges[r].texture, model, constants), cut);
        }
    }
    for (const Mesh::Range &r : b.trees.ranges) {
        if (view.Sees(r.at, r.radius) && (r.reach <= 0.0f || std::hypot(eye[0] + here.x - r.at[0], eye[2] + here.z - r.at[2]) < r.reach)) {
            draw(b.trees, r, wear(r.texture, model, constants), cut);
        }
    }
    for (const Mesh::Range &r : b.castle.ranges) {
        draw(b.castle, r, wear(r.texture, model, constants), cut);
    }

    if (const float middle[3] = {kPitX, kPitRim - 300.0f, kPitZ}; view.Sees(middle, 800.0f)) {
        VillageDraw(constants, state, binding, transform);
    }

    // The sea, drifting: two sheets across each other.
    static int frame = 0;
    frame = (frame + 1) % 360000;
    gfx::MeshConstants sea = constants;
    const bool         fine = SeaLook(model, sea);
    sea.flags |= fine ? 0 : gfx::kMeshWorldUv;
    if (fine) {
        draw(b.sea, b.sea.ranges.front(), sea, state);
    }
    for (int way = 0; way < 2 && !fine; way++) {
        const float tile = way == 0 ? 700.0f : 430.0f, off = (way == 0 ? 0.12f : -0.08f) * static_cast<float>(frame);
        const float rows[2][4] = {{1.0f / tile, 0.0f, 0.0f, std::fmod(off / tile, 1.0f)}, {0.0f, 0.0f, 1.0f / tile, std::fmod(0.6f * off / tile, 1.0f)}};
        std::memcpy(sea.world_uv, rows, sizeof(rows));
        sea.diffuse[3] = way == 0 ? 0.9f : 0.4f;
        gfx::DrawState how = state;
        how.depth_write = way == 1;
        float sky[4];
        MGGetBGColor(sky);
        for (int c = 0; c < 3 && sky[0] + sky[1] + sky[2] > 1.0f; c++) { // its haze is the sky's, not the town's dust
            how.fog_color[c] = static_cast<std::uint8_t>(std::clamp(0.3f * how.fog_color[c] + 0.7f * sky[c], 0.0f, 255.0f));
        }
        binding.texture = b.sea_texture >= 0 ? b.textures[b.sea_texture] : gfx::kNullTexture;
        draw(b.sea, b.sea.ranges.front(), sea, how);
    }

    for (const Town &town : b.towns) {
        const Place &p = town.set->place;
        const float  middle[3] = {p.x, 300.0f, p.z};
        if (p.map == here.map || !view.Sees(middle, p.reach * 1.5f + 1500.0f)) {
            continue;
        }
        const float        stands[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {p.x - here.x, 0, p.z - here.z, 1}};
        gfx::MeshConstants own{};
        render::Draw3DSceneConstants(own, info, stands, &transform);
        own.flags = constants.flags;
        std::fill_n(own.diffuse, 4, 1.0f);
        std::fill_n(own.ambient_material, 4, 1.0f);
        for (const Mesh::Range &r : town.mesh.ranges) {
            draw(town.mesh, r, wear(r.texture, stands, own), cut);
        }
        for (const Mesh::Range &r : town.plots.ranges) {
            draw(town.plots, r, wear(r.texture, stands, own), cut);
        }
    }
    LampsShine(here, lit, state);
}

bool LampBy(float &x, float &z, float radius) {
    for (const Lamp &lamp : b.lamps) {
        const float dx = x - lamp.x, dz = z - lamp.z, away = std::hypot(dx, dz);
        if (b.ready && away < radius && away > 0.01f && Rebuilt(lamp.map) >= lamp.at - 1e-3f) {
            x = lamp.x + dx / away * radius, z = lamp.z + dz / away * radius;
            return true;
        }
    }
    return false;
}

float LandHeight(float x, float z) {
    if (!b.made) {
        return kNowhere;
    }
    float high = HeightAt(x, z);
    if (const Mouth *m = MouthNear(x, z, kHill); m != nullptr) {
        float lx, lz;
        m->Into(x, z, lx, lz);
        high += HillAt(lx, lz);
    }
    return high;
}

int CaveBy(float x, float z) {
    for (std::size_t i = 0; i < b.mouths.size() && b.made; i++) {
        float lx, lz;
        b.mouths[i].Into(x, z, lx, lz);
        if (std::fabs(lx) < 44.0f && lz > kVault - 10.0f && lz < kVault + 50.0f) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool CaveFront(int cave, float out[4]) {
    if (!b.made || cave < 0 || cave >= static_cast<int>(b.mouths.size())) {
        return false;
    }
    const Mouth    &m = b.mouths[cave];
    constexpr float kBefore = kVault + 55.0f;
    out[0] = m.x + kBefore * m.sn, out[1] = m.y, out[2] = m.z + kBefore * m.cs, out[3] = std::atan2(m.sn, m.cs);
    return true;
}

float SurfaceHeight(float x, float z) {
    float h = LandHeight(x, z);
    for (const Town &town : b.towns) {
        h = b.made ? std::max(h, TownHigh(town, x, z)) : h;
    }
    return h;
}

bool InsideTown(float x, float z) {
    if (!b.made) {
        return false;
    }
    for (std::size_t t = 0; t < b.towns.size(); t++) {
        const Town &town = b.towns[t];
        const int   c = Index(x - town.set->place.x, z - town.set->place.z);
        if (c >= 0 && town.floor[c] != 0) {
            const Nearest road = RoadAt(x, z); // the game's own hill stands where a road goes out: from its beginning on he is on that
            return road.town != static_cast<int>(t) || road.away > kRoadHalf + 12.0f || road.from_town < 1.0f;
        }
    }
    return false;
}

bool UnderRoof(float x, float y, float z) {
    return b.made && std::ranges::any_of(b.towns, [&](const Town &town) { return TownHigh(town, x, z) > y + 20.0f; });
}

float RoadCut(const Place &place, float x, float z) {
    const Nearest road = RoadAt(x, z);
    if (road.away > 330.0f || road.town < 0 || Places()[road.town].map != place.map || road.from_town < kRise) {
        return kFar;
    }
    const float cut = road.y - 5.0f + std::max(0.0f, road.away - kRoadHalf - 14.0f) * 1.35f;
    const bool  edge = std::ranges::any_of(std::array{-20.0f, 20.0f}, [&](float d) { // its outer side would be left standing there
        const Town &town = b.towns[road.town];
        return TownHigh(town, x + d, z) == kNowhere || TownHigh(town, x, z + d) == kNowhere || TownHigh(town, x + d, z + d) == kNowhere || TownHigh(town, x + d, z - d) == kNowhere;
    });
    return edge ? std::min(cut, HeightAt(x, z) - 4.0f) : cut;
}

void CutTriangle(const Place &place, std::vector<gfx::Vertex3D> &vertices, std::uint32_t i0, std::uint32_t i1, std::uint32_t i2, float x, float z, std::vector<std::uint32_t> &out, int depth) {
    const std::uint32_t corner[3] = {i0, i1, i2};
    float               longest = 0.0f, at[2] = {x, z};
    int                 edge = 0;
    for (int e = 0; e < 3; e++) {
        const float *p = vertices[corner[e]].position, *q = vertices[corner[(e + 1) % 3]].position;
        const float  length = std::hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]);
        at[0] += p[0] / 3.0f, at[1] += p[2] / 3.0f;
        if (length > longest) {
            longest = length, edge = e;
        }
    }
    const Nearest road = longest > 26.0f && depth < 14 ? RoadAt(at[0], at[1]) : Nearest{};
    if (road.town < 0 || Places()[road.town].map != place.map || road.from_town > 900.0f || road.away > 230.0f + longest) {
        out.insert(out.end(), {i0, i1, i2});
        return;
    }
    const std::uint32_t a = corner[edge], d = corner[(edge + 1) % 3], o = corner[(edge + 2) % 3], m = static_cast<std::uint32_t>(vertices.size());
    gfx::Vertex3D       v = vertices[a];
    const gfx::Vertex3D w = vertices[d];
    for (int k = 0; k < 3; k++) {
        v.position[k] = 0.5f * (v.position[k] + w.position[k]), v.normal[k] = 0.5f * (v.normal[k] + w.normal[k]);
    }
    v.uv[0] = 0.5f * (v.uv[0] + w.uv[0]), v.uv[1] = 0.5f * (v.uv[1] + w.uv[1]);
    for (int k = 0; k < 4; k++) {
        v.color[k] = static_cast<std::uint8_t>((v.color[k] + w.color[k]) / 2);
    }
    vertices.push_back(v);
    CutTriangle(place, vertices, a, m, o, x, z, out, depth + 1);
    CutTriangle(place, vertices, m, d, o, x, z, out, depth + 1);
}

// The tower stands in 24 sides with a pillar every 30 degrees, and has none at the back, up to its fourth ledge: nobody could
// go round it. The sides and pillars next to the gap, turned 30 and 60 degrees on, fill it.
std::vector<std::pair<std::size_t, Corners>> TowerBack(const Place &place, std::string_view object, const std::vector<Corners> &triangles) {
    std::vector<std::pair<std::size_t, Corners>> out;
    if (place.map != kShaft || triangles.empty()) {
        return out;
    }
    constexpr float kMiddle = -216.8f, kDegree = 3.14159265f / 180.0f;
    const auto      round = [](float x, float z) { const float a = std::atan2(x, z - kMiddle) / kDegree; return a < 0.0f ? a + 360.0f : a; };
    using Point = std::array<float, 3>;
    std::vector<Point> middle;
    Point              lo = {kFar, kFar, kFar}, hi = {-kFar, -kFar, -kFar};
    for (const Corners &t : triangles) {
        Point m{};
        for (const gfx::Vertex3D &v : t) {
            const float away = std::hypot(v.position[0], v.position[2] - kMiddle);
            if (v.position[1] > 710.0f || away > 660.0f || away < 150.0f) { // not its lower walls, nor a pillar of them
                return out;
            }
            for (int k = 0; k < 3; k++) {
                m[k] += v.position[k] / 3.0f, lo[k] = std::min(lo[k], v.position[k]), hi[k] = std::max(hi[k], v.position[k]);
            }
        }
        middle.push_back(m);
    }
    const bool  wall = object.starts_with("obj"); // a pillar goes whole
    const float pillar = round(0.5f * (lo[0] + hi[0]), 0.5f * (lo[2] + hi[2]));
    for (const float turn : {30.0f, 60.0f}) {
        const float s = std::sin(turn * kDegree), c = std::cos(turn * kDegree);
        for (std::size_t i = 0; i < triangles.size(); i++) {
            const float from = wall ? round(middle[i][0], middle[i][2]) : pillar, gap = wall ? 157.5f : 160.0f;
            if (from > gap || from + turn < gap || from + turn > 360.0f - gap || (!wall && turn > 30.0f && from + 30.0f > gap)) {
                continue;
            }
            const float x = middle[i][0], z = middle[i][2] - kMiddle;
            const Point to = {x * c + z * s, middle[i][1], z * c - x * s + kMiddle};
            if (wall && std::ranges::any_of(middle, [&](const Point &p) { return std::hypot(p[0] - to[0], p[1] - to[1], p[2] - to[2]) < 5.0f; })) {
                continue; // the wall is there
            }
            Corners copy = triangles[i];
            for (gfx::Vertex3D &v : copy) {
                const float px = v.position[0], pz = v.position[2] - kMiddle, nx = v.normal[0], nz = v.normal[2];
                v.position[0] = px * c + pz * s, v.position[2] = pz * c - px * s + kMiddle;
                v.normal[0] = nx * c + nz * s, v.normal[2] = nz * c - nx * s;
            }
            middle.push_back(to);
            out.emplace_back(i, copy);
        }
    }
    return out;
}

float Coast(float x, float z) { return CoastAt(x, z); }

float RoadAway(float x, float z) { return RoadAt(x, z).away; }

bool RoadSide(int road, float along, float off, float out[4]) { return b.made && Beside(road, along, off, out); }

int SignBy(float x, float z) {
    const auto sign = std::ranges::find_if(b.signs, [&](const auto &s) { return std::hypot(s[0] - x, s[1] - z) < 75.0f; });
    return !b.made || sign == b.signs.end() ? -1 : static_cast<int>((*sign)[2]);
}

void TreesNear(float x, float z, float radius, std::vector<float> &out) {
    out.clear();
    if (!b.made) {
        return;
    }
    radius += 60.0f; // the widest rock
    const int cells[4] = {LookCell(x - radius, z - radius), LookCell(x + radius, z - radius), LookCell(x - radius, z + radius), LookCell(x + radius, z + radius)};
    radius -= 60.0f;
    for (int i = 0; i < 4; i++) {
        const auto cell = b.tree_cells.find(cells[i]);
        if (cell == b.tree_cells.end() || std::find(cells, cells + i, cells[i]) != cells + i) {
            continue;
        }
        for (const int n : cell->second) {
            const float *t = &b.tree_at[static_cast<std::size_t>(n) * kStandsIn];
            if (std::hypot(t[0] - x, t[2] - z) < radius + (t[3] > 8.0f ? t[3] : 0.0f)) {
                out.insert(out.end(), t, t + kStandsIn);
            }
        }
    }
}

} // namespace dc::game::openworld
