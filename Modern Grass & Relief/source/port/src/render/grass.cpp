#include "render/grass.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <thread>
#include <deque>
#include <condition_variable>
#include <functional>
#include <numeric>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "data/data_read.hpp"
#include "platform/png_image.hpp"
#include "render/draw3d.hpp"
#include "render/texture_registry.hpp"
#include "texture.hpp"
#include "textureanime.hpp"

namespace dc::game {
extern CTextureAnime TexAnime; // editloop.cpp: the town's texture animation
extern int GameMode; // the town's mode (editmapscript.hpp): 4, 5, 6 and 10 are Georama editing and its menus
extern float NowTime; // the town's clock (editloop.hpp), 0..12; the hour shown is NowTime * 2 + 10 (InvertTime)
}

namespace dc::render {

namespace {

using Json = nlohmann::json;
using Rgb = std::array<float, 3>;

enum Shape { kBlades = 0, kFlowers = 1, kMushrooms = 2 };

/**
 * How one ground texture grows plants: one layer (a texture may have several: grass, and flowers among it). World
 * units (Toan stands about 15 tall).
 */
struct Kind {
    float spacing = 1.9f;  // between clumps, on average
    float height = 4.2f;   // a blade, on average
    float width = 0.34f;   // a blade's base (a flower's head, a mushroom's cap: times 3)
    int   blades = 9;      // a clump's (flowers: stems; mushrooms: how many)
    float spread = 1.7f;   // a clump's radius
    float slope = 0.55f;   // the ground's normal must be this close to straight up (cosine) to grow any
    float base = 0.42f;    // colour at the root (times the ground's), the shade low in the grass
    float tip = 1.02f;     // colour at the tip
    float green = 1.0f;    // how much greener than the ground (0: the ground's colour)
    float sway = 1.0f;     // wind
    float lean = 1.0f;     // how far blades lean out (ferns, dry tufts: more)
    int   shape = kBlades;
    bool  coloured = false;      // drawn in `colour` (and `heads`) instead of the ground's texture
    Rgb   colour = {0.35f, 0.55f, 0.20f};
    std::vector<Rgb> heads;      // flowers' and mushrooms' colours: one picked per clump
    bool  glow = false;          // unlit: as bright in the dark
    float vary = 1.0f;           // tall and short patches, dry and lush drifts (0: even everywhere)
    float patches = 1.0f;        // the share of the ground it grows on, in patches (1: everywhere)
    float patch_size = 40.0f;    // how big those patches are (world units)
    std::vector<std::array<float, 4>> only; // parts of its picture it grows on (u0 v0 u1 v1, 0..1); none: all of it
};

/**
 * Little things in the air around the camera (pollen, fireflies, blowing sand, spores, butterflies, birds high up),
 * and flocks that come down near the player (kFlock: they land on roads, decks and crate tops, hop and peck, and fly
 * off when he comes close; `colours` holds three per look: back, belly, beak and legs; `size` is a bird's length).
 */
enum MoteType { kPollen = 1, kFireflies = 2, kDust = 3, kSpores = 4, kButterflies = 5, kBirds = 6, kFlock = 7 };

struct Motes {
    int              type = kPollen;
    int              count = 200;
    float            size = 0.25f;   // world units
    float            radius = 150.0f; // around the camera
    float            low = 1.0f, high = 40.0f; // above the player's feet
    float            speed = 6.0f;
    std::vector<Rgb> colours = {{1.0f, 0.97f, 0.85f}};
};

struct Clump {
    float         p[3];
    float         n[3];
    float         uv[2];
    std::uint8_t  colour[4];
    std::uint32_t seed;
    bool          normal_known; // from the vertices' normals (else the face's, either way up)
    float         grow = 1.0f;  // its height here: patches of tall and short grass, short by a path
    float         dry = 0.0f;   // 0..1: drifts of drier, yellower grass
};

constexpr int kSub = 6; // a cell is kSub x kSub small squares (the player parts only those near)
constexpr int kSubs = kSub * kSub;

// A square of the grid over the ground (x/z, object space): its clumps, and its blades as meshes while in sight.
struct Cell {
    std::uint32_t            begin = 0, end = 0; // clumps [begin, end)
    float                    y_lo = 1e30f, y_hi = -1e30f;
    mutable gfx::MeshHandle  mesh[2] = {gfx::kNullMesh, gfx::kNullMesh}; // two halves of its blades, swaying apart
    mutable uint32_t         count[2] = {};
    mutable float            detail = 0.0f;
    mutable double           used = -100.0;
    // Fine cells: where each small square's clumps start, and where its blades start in each mesh's indices.
    std::uint32_t            sub[kSubs + 1] = {};
    mutable uint32_t         sub_index[2][kSubs + 1] = {};
};

struct StripGrass {
    std::size_t         strip = 0;
    Kind                kind;
    std::vector<Clump>  clumps; // sorted by grid cell
    float               x0 = 0.0f, z0 = 0.0f, cell = 32.0f;
    int                 columns = 1, rows = 1;
    std::vector<Cell>   cells; // row by row
    mutable std::size_t sweep = 0;
    mutable std::vector<std::uint8_t> hidden; // per clump: under something lying on the ground (not drawn)
    // Further away: squares of kCoarse x kCoarse cells, and far away of kFar x kFar, their clumps as indices in
    // `picks` in a random order (a level of detail takes the first part of them). One mesh each.
    struct Grid {
        int                        columns = 1, rows = 1, factor = 1;
        std::vector<Cell>          cells;
        std::vector<std::uint32_t> picks;
        mutable std::size_t        sweep = 0;
    };
    Grid coarse, far;
};

constexpr int kCoarse = 4, kFar = 12;

// Levels of detail: the share of clumps kept, of blades per clump (times the kind's), blades wider to make up.
struct Level {
    float keep, detail, widen;
};
constexpr Level kLevels[3] = {{1.0f, 1.0f, 1.0f}, {0.5f, 0.45f, 1.5f}, {0.12f, 0.23f, 2.9f}};

void BuildGrid(StripGrass &grass) {
    float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    for (const Clump &c : grass.clumps) {
        lo[0] = std::min(lo[0], c.p[0]);
        lo[1] = std::min(lo[1], c.p[2]);
        hi[0] = std::max(hi[0], c.p[0]);
        hi[1] = std::max(hi[1], c.p[2]);
    }
    grass.x0 = lo[0];
    grass.z0 = lo[1];
    grass.columns = std::clamp(static_cast<int>((hi[0] - lo[0]) / grass.cell) + 1, 1, 4096);
    grass.rows = std::clamp(static_cast<int>((hi[1] - lo[1]) / grass.cell) + 1, 1, 4096);
    auto cell_of = [&](const Clump &c) {
        const int i = std::clamp(static_cast<int>((c.p[0] - grass.x0) / grass.cell), 0, grass.columns - 1);
        const int j = std::clamp(static_cast<int>((c.p[2] - grass.z0) / grass.cell), 0, grass.rows - 1);
        return j * grass.columns + i;
    };
    auto sub_of = [&](const Clump &c) {
        const float x = (c.p[0] - grass.x0) / grass.cell, z = (c.p[2] - grass.z0) / grass.cell;
        const int   i = std::clamp(static_cast<int>((x - std::floor(x)) * kSub), 0, kSub - 1);
        const int   j = std::clamp(static_cast<int>((z - std::floor(z)) * kSub), 0, kSub - 1);
        return j * kSub + i;
    };
    std::stable_sort(grass.clumps.begin(), grass.clumps.end(), [&](const Clump &a, const Clump &b) {
        return cell_of(a) * kSubs + sub_of(a) < cell_of(b) * kSubs + sub_of(b);
    });
    grass.cells.assign(static_cast<std::size_t>(grass.columns) * grass.rows, Cell{});
    for (std::uint32_t at = 0; at < grass.clumps.size(); at++) {
        Cell &cell = grass.cells[cell_of(grass.clumps[at])];
        if (cell.begin == cell.end) {
            cell.begin = at;
        }
        cell.end = at + 1;
        cell.y_lo = std::min(cell.y_lo, grass.clumps[at].p[1]);
        cell.y_hi = std::max(cell.y_hi, grass.clumps[at].p[1]);
    }
    for (Cell &cell : grass.cells) {
        int at = 0;
        for (int sq = 0; sq <= kSubs; sq++) {
            while (cell.begin + at < cell.end && sub_of(grass.clumps[cell.begin + at]) < sq) {
                at++;
            }
            cell.sub[sq] = cell.begin + at;
        }
        cell.sub[kSubs] = cell.end;
    }
    for (StripGrass::Grid *grid : {&grass.coarse, &grass.far}) {
        const int f = grid == &grass.coarse ? kCoarse : kFar;
        grid->factor = f;
        grid->columns = (grass.columns + f - 1) / f;
        grid->rows = (grass.rows + f - 1) / f;
        std::vector<std::vector<std::uint32_t>> lists(static_cast<std::size_t>(grid->columns) * grid->rows);
        for (std::uint32_t at = 0; at < grass.clumps.size(); at++) {
            const int fine = cell_of(grass.clumps[at]);
            lists[static_cast<std::size_t>(fine / grass.columns / f) * grid->columns + fine % grass.columns / f].push_back(at);
        }
        grid->cells.assign(lists.size(), Cell{});
        grid->picks.clear();
        grid->picks.reserve(grass.clumps.size());
        for (std::size_t c = 0; c < lists.size(); c++) {
            auto rank = [&](std::uint32_t at) { return (grass.clumps[at].seed * 2654435761u) ^ 0x5bd1e995u; };
            std::sort(lists[c].begin(), lists[c].end(), [&](std::uint32_t a, std::uint32_t b) { return rank(a) < rank(b); });
            Cell &cell = grid->cells[c];
            cell.begin = static_cast<std::uint32_t>(grid->picks.size());
            for (const std::uint32_t at : lists[c]) {
                grid->picks.push_back(at);
                cell.y_lo = std::min(cell.y_lo, grass.clumps[at].p[1]);
                cell.y_hi = std::max(cell.y_hi, grass.clumps[at].p[1]);
            }
            cell.end = static_cast<std::uint32_t>(grid->picks.size());
        }
    }
}

struct Settings {
    bool                                      enabled = true;
    float                                     distance = 2600.0f; // grass ends here (world units), fading out before
    std::map<std::string, std::vector<Kind>>  kinds;              // texture name (lowercase) -> its layers
    std::map<std::string, std::vector<Motes>> motes;              // a town's main ground texture -> its air
};

std::mutex       g_mutex;
Settings         g_settings;
std::uint64_t    g_settings_generation = ~0ull;
float            g_player[3] = {};
double           g_player_time = -100.0;
float            g_camera[3] = {};    // the last scene pass's camera (world), for a shadow pass's levels
bool             g_camera_known = false;
std::set<std::string> g_logged;

double Now() {
    static const auto start = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

std::string Lower(std::string s) {
    for (char &c : s) {
        c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    return s;
}

// The built-in looks of the five towns.
Settings Defaults() {
    Settings s;
    const Kind meadow;
    Kind       lush = meadow;
    lush.spacing = 1.5f;
    lush.height = 3.8f;
    // Norune: a meadow with wildflowers and butterflies (no pollen: the white dots didn't suit Norune, user 2026-12-08).
    Kind flowers;
    flowers.shape = kFlowers;
    flowers.coloured = true;
    flowers.colour = {0.30f, 0.48f, 0.17f};
    flowers.heads = {{0.97f, 0.96f, 0.90f}, {1.0f, 0.84f, 0.22f}, {0.74f, 0.58f, 0.98f}, {0.98f, 0.60f, 0.72f}};
    flowers.spacing = 4.5f;
    flowers.patches = 0.28f;
    flowers.patch_size = 35.0f;
    flowers.blades = 3;
    flowers.height = 5.0f;
    flowers.width = 0.16f;
    flowers.spread = 1.0f;
    flowers.slope = 0.7f;
    flowers.base = 0.55f;
    flowers.tip = 1.0f;
    flowers.green = 0.0f;
    flowers.sway = 0.8f;
    for (const char *name : {"e01b01", "e01b02", "e01b03", "e01b04", "e01b06", "e01b07"}) {
        s.kinds[name] = {meadow, flowers};
    }
    s.kinds["e01b05"] = {lush, flowers};
    // The flat sandy rim round a pond or river: the meadow runs on over it unbroken (sparse tufts there looked like a
    // bald strip, user 2026-12-11) and thins out before the drop to the water (the drop is a path's edge: too steep).
    Kind rim = meadow;
    rim.slope = 0.8f;
    rim.height = 3.6f;
    // Its picture is a sheet: sand top left and bottom right, also a bridge's planks, a pit's wall and the river bed.
    rim.only = {{0.125f, 0.0f, 0.5f, 0.5f}, {0.5f, 0.7f, 1.0f, 1.0f}};
    s.kinds["e01b15"] = {rim};
    // A house's raised gravel yard: short grass over most of it and down its sides, a few bare patches of gravel (its
    // steps and paths stay clear). Was 60% in clumps: too bare, user 2026-12-11.
    Kind yard = meadow;
    yard.patches = 0.85f;
    yard.patch_size = 12.0f;
    yard.slope = 0.6f;
    yard.height = 3.2f;
    s.kinds["e01t03"] = {yard};
    Motes butterflies;
    butterflies.type = kButterflies;
    butterflies.count = 10;
    butterflies.size = 0.6f;
    butterflies.radius = 90.0f;
    butterflies.low = 8.0f; // over the waist-high meadow, not lost in it
    butterflies.high = 18.0f;
    butterflies.speed = 8.0f;
    // cabbage white, brimstone, a blue, an orange and a brown (lit by the scene, like the flowers)
    butterflies.colours = {{0.93f, 0.92f, 0.84f}, {0.95f, 0.86f, 0.44f}, {0.50f, 0.62f, 0.90f}, {0.90f, 0.55f, 0.24f}, {0.62f, 0.42f, 0.24f}};
    Motes birds; // small flocks wheeling high over the town
    birds.type = kBirds;
    birds.count = 24;
    birds.size = 1.6f;
    birds.radius = 400.0f;
    birds.low = 70.0f;
    birds.high = 130.0f;
    birds.speed = 14.0f;
    birds.colours = {{0.16f, 0.14f, 0.13f}, {0.24f, 0.20f, 0.17f}};
    Motes sparrows; // little flocks that come down on the roads and yards
    sparrows.type = kFlock;
    sparrows.count = 7;
    sparrows.size = 1.5f;
    sparrows.speed = 22.0f;
    sparrows.colours = {{0.46f, 0.33f, 0.21f}, {0.80f, 0.74f, 0.64f}, {0.30f, 0.26f, 0.22f},  // house sparrow
                        {0.52f, 0.42f, 0.30f}, {0.86f, 0.80f, 0.70f}, {0.36f, 0.30f, 0.24f}}; // a paler one
    Motes pigeons = sparrows;
    pigeons.count = 5;
    pigeons.size = 2.3f;
    pigeons.speed = 18.0f;
    pigeons.colours = {{0.48f, 0.50f, 0.56f}, {0.62f, 0.63f, 0.68f}, {0.78f, 0.42f, 0.42f},  // rock dove, pink feet
                       {0.56f, 0.46f, 0.40f}, {0.70f, 0.64f, 0.60f}, {0.76f, 0.44f, 0.42f}}; // a brown one
    s.motes["e01b01"] = {butterflies, birds, sparrows, pigeons};

    // Matataki: a forest floor of grass, ferns and bluebells; fireflies.
    Kind ferns;
    ferns.coloured = true;
    ferns.colour = {0.20f, 0.40f, 0.12f};
    ferns.spacing = 5.0f;
    ferns.patches = 0.25f;
    ferns.patch_size = 26.0f;
    ferns.blades = 8;
    ferns.height = 6.5f;
    ferns.width = 1.3f;
    ferns.spread = 0.5f;
    ferns.lean = 1.9f;
    ferns.base = 0.45f;
    ferns.tip = 1.15f;
    ferns.green = 0.0f;
    ferns.sway = 0.5f;
    Kind bluebells = flowers;
    bluebells.heads = {{0.42f, 0.55f, 1.0f}, {0.92f, 0.94f, 1.0f}};
    bluebells.spacing = 5.0f;
    bluebells.patches = 0.12f;
    bluebells.patch_size = 22.0f;
    for (const char *name : {"e02b01", "e02b02", "e02b03"}) {
        s.kinds[name] = {meadow, ferns, bluebells};
    }
    s.kinds["e02b04"] = {meadow};
    Motes fireflies;
    fireflies.type = kFireflies;
    fireflies.count = 180;
    fireflies.size = 0.35f;
    fireflies.low = 1.0f;
    fireflies.high = 22.0f;
    fireflies.speed = 3.0f;
    fireflies.colours = {{0.78f, 1.0f, 0.35f}};
    Motes finches = sparrows; // small forest finches on the decks and paths
    finches.count = 6;
    finches.size = 1.3f;
    finches.colours = {{0.40f, 0.42f, 0.24f}, {0.84f, 0.74f, 0.36f}, {0.32f, 0.28f, 0.22f},  // greenfinch-ish
                       {0.50f, 0.34f, 0.24f}, {0.86f, 0.56f, 0.40f}, {0.30f, 0.26f, 0.22f}}; // chaffinch-ish
    s.motes["e02b01"] = {fireflies, finches};

    // Queens: a stone port; no plants on its paving. A few butterflies.
    Motes white_butterflies = butterflies;
    white_butterflies.count = 7;
    white_butterflies.colours = {{0.93f, 0.92f, 0.84f}, {0.95f, 0.86f, 0.44f}};
    Motes gulls = birds; // the port's gulls, lower and whiter
    gulls.count = 16;
    gulls.size = 2.0f;
    gulls.low = 40.0f;
    gulls.high = 90.0f;
    gulls.colours = {{0.92f, 0.92f, 0.90f}, {0.80f, 0.82f, 0.84f}};
    Motes harbour_gulls = sparrows; // gulls coming down on the quays
    harbour_gulls.count = 4;
    harbour_gulls.size = 3.2f;
    harbour_gulls.speed = 20.0f;
    harbour_gulls.colours = {{0.66f, 0.70f, 0.76f}, {0.95f, 0.95f, 0.93f}, {0.95f, 0.78f, 0.25f}};
    s.motes["e03b03"] = {white_butterflies, gulls, harbour_gulls, pigeons};

    // Muska Lacka: dry desert tufts; blowing sand.
    Kind tufts;
    tufts.coloured = true;
    tufts.colour = {0.80f, 0.68f, 0.40f};
    tufts.spacing = 8.0f;
    tufts.patches = 0.3f;
    tufts.patch_size = 30.0f;
    tufts.blades = 12;
    tufts.height = 4.0f;
    tufts.width = 0.22f;
    tufts.spread = 0.6f;
    tufts.lean = 1.8f;
    tufts.base = 0.55f;
    tufts.tip = 1.15f;
    tufts.green = 0.0f;
    tufts.sway = 0.7f;
    for (const char *name : {"e04b01", "e04b13"}) {
        s.kinds[name] = {tufts};
    }
    Motes dust;
    dust.type = kDust;
    dust.count = 500;
    dust.size = 0.12f;
    dust.radius = 110.0f;
    dust.low = 0.2f;
    dust.high = 9.0f;
    dust.speed = 45.0f;
    dust.colours = {{0.86f, 0.76f, 0.56f}};
    Motes kites = birds; // a few birds of prey circling wide over the desert
    kites.count = 4;
    kites.size = 2.4f;
    kites.low = 90.0f;
    kites.high = 150.0f;
    kites.speed = 10.0f;
    Motes doves = sparrows; // sandy desert doves
    doves.count = 5;
    doves.size = 2.0f;
    doves.speed = 20.0f;
    doves.colours = {{0.66f, 0.56f, 0.44f}, {0.84f, 0.74f, 0.64f}, {0.70f, 0.40f, 0.38f}};
    s.motes["e04b01"] = {dust, kites, doves};

    // Yellow Drops: glowing mushrooms; spores rising.
    Kind mushrooms;
    mushrooms.shape = kMushrooms;
    mushrooms.coloured = true;
    mushrooms.colour = {0.72f, 0.66f, 0.54f}; // cream stems; caps in the town's own browns and ochres
    mushrooms.heads = {{0.62f, 0.42f, 0.24f}, {0.50f, 0.33f, 0.20f}, {0.74f, 0.56f, 0.30f}, {0.56f, 0.24f, 0.16f}};
    mushrooms.spacing = 3.0f; // in small rings here and there
    mushrooms.patches = 0.025f;
    mushrooms.patch_size = 12.0f;
    mushrooms.blades = 2;
    mushrooms.height = 2.0f;
    mushrooms.width = 0.32f;
    mushrooms.spread = 1.2f;
    mushrooms.slope = 0.8f;
    mushrooms.base = 0.55f;
    mushrooms.tip = 1.0f;
    mushrooms.green = 0.0f;
    mushrooms.sway = 0.0f;
    for (const char *name : {"e05b01", "e05b02"}) {
        s.kinds[name] = {mushrooms};
    }
    Motes spores;
    spores.type = kSpores;
    spores.count = 220;
    spores.size = 0.2f;
    spores.low = 0.0f;
    spores.high = 70.0f;
    spores.speed = 2.5f;
    spores.colours = {{0.40f, 1.0f, 0.90f}, {1.0f, 0.75f, 0.30f}};
    s.motes["e05b01"] = {spores};
    return s;
}

bool ReadRgb(const Json &j, Rgb &out) {
    if (!j.is_array() || j.size() != 3 || !j[0].is_number() || !j[1].is_number() || !j[2].is_number()) {
        return false;
    }
    Rgb  c = {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()};
    const bool bytes = c[0] > 1.0f || c[1] > 1.0f || c[2] > 1.0f; // 0..255 or 0..1, either
    for (float &v : c) {
        v = std::clamp(bytes ? v / 255.0f : v, 0.0f, 2.0f);
    }
    out = c;
    return true;
}

void ReadColours(const Json &j, const char *key, std::vector<Rgb> &out) {
    if (!j.contains(key) || !j[key].is_array()) {
        return;
    }
    std::vector<Rgb> list;
    for (const Json &c : j[key]) {
        Rgb rgb;
        if (ReadRgb(c, rgb)) {
            list.push_back(rgb);
        }
    }
    if (!list.empty()) {
        out = std::move(list);
    }
}

void ReadKind(const Json &j, Kind &k) {
    auto num = [&](const char *key, float &out) {
        if (j.contains(key) && j[key].is_number()) {
            out = j[key].get<float>();
        }
    };
    num("spacing", k.spacing);
    num("height", k.height);
    num("width", k.width);
    num("spread", k.spread);
    num("base", k.base);
    num("tip", k.tip);
    num("sway", k.sway);
    num("slope", k.slope);
    num("green", k.green);
    num("lean", k.lean);
    num("vary", k.vary);
    num("patches", k.patches);
    num("patch_size", k.patch_size);
    k.patches = std::clamp(k.patches, 0.0f, 1.0f);
    k.vary = std::clamp(k.vary, 0.0f, 2.0f);
    k.patch_size = std::max(k.patch_size, 1.0f);
    if (j.contains("blades") && j["blades"].is_number_integer()) {
        k.blades = std::clamp(j["blades"].get<int>(), 1, 16);
    }
    if (j.contains("shape") && j["shape"].is_string()) {
        const std::string shape = j["shape"].get<std::string>();
        k.shape = shape == "flowers" ? kFlowers : shape == "mushrooms" ? kMushrooms : kBlades;
    }
    if (j.contains("colour") && ReadRgb(j["colour"], k.colour)) {
        k.coloured = true;
    }
    ReadColours(j, "heads", k.heads);
    if (j.contains("glow") && j["glow"].is_boolean()) {
        k.glow = j["glow"].get<bool>();
    }
    if (k.shape != kBlades) {
        k.coloured = true; // a flower or a mushroom is never the ground's texture
    }
    k.spacing = std::max(k.spacing, 0.5f);
}

void ReadMotes(const Json &j, Motes &m) {
    if (j.contains("type") && j["type"].is_string()) {
        const std::string type = j["type"].get<std::string>();
        m.type = type == "fireflies" ? kFireflies : type == "dust" ? kDust : type == "spores" ? kSpores
                 : type == "butterflies" ? kButterflies : type == "birds" ? kBirds : type == "flock" ? kFlock : kPollen;
    }
    auto num = [&](const char *key, float &out) {
        if (j.contains(key) && j[key].is_number()) {
            out = j[key].get<float>();
        }
    };
    num("size", m.size);
    num("radius", m.radius);
    num("low", m.low);
    num("high", m.high);
    num("speed", m.speed);
    if (j.contains("count") && j["count"].is_number_integer()) {
        m.count = std::clamp(j["count"].get<int>(), 0, 4000);
    }
    ReadColours(j, "colours", m.colours);
    m.radius = std::clamp(m.radius, 10.0f, 1000.0f);
    m.high = std::max(m.high, m.low + 0.1f);
}

// The built-in list with the data's grass.json over it (read again when the data changes: hot reload).
const Settings &Current() {
    if (g_settings_generation == dc::data::DataReadGeneration()) {
        return g_settings;
    }
    g_settings_generation = dc::data::DataReadGeneration();
    g_settings = Defaults();
    if (const char *env = std::getenv("KZ_GRASS"); env != nullptr && env[0] == '0') {
        g_settings.enabled = false;
    }
    std::vector<std::uint8_t> bytes;
    if (dc::data::DataFileExists("grass.json") && dc::data::DataReadReadFile("grass.json", bytes)) {
        try {
            const Json doc = Json::parse(bytes.begin(), bytes.end());
            if (doc.contains("enabled") && doc["enabled"].is_boolean()) {
                g_settings.enabled = g_settings.enabled && doc["enabled"].get<bool>();
            }
            if (doc.contains("distance") && doc["distance"].is_number()) {
                g_settings.distance = std::clamp(doc["distance"].get<float>(), 10.0f, 8000.0f);
            }
            // A texture: {fields} changes its first layer (grass), [{...}, {...}] gives all its layers, {"off": true} none.
            for (const auto &[name, value] : doc.value("textures", Json::object()).items()) {
                const std::string key = Lower(name);
                if (value.is_object() && value.value("off", false)) {
                    g_settings.kinds.erase(key);
                } else if (value.is_object()) {
                    std::vector<Kind> &layers = g_settings.kinds[key];
                    if (layers.empty()) {
                        layers.emplace_back();
                    }
                    ReadKind(value, layers[0]);
                } else if (value.is_array()) {
                    std::vector<Kind> layers;
                    for (const Json &layer : value) {
                        if (layer.is_object()) {
                            ReadKind(layer, layers.emplace_back());
                        }
                    }
                    g_settings.kinds[key] = std::move(layers);
                }
            }
            // The air of a town, by its main ground texture: [{...}], or {"off": true}.
            for (const auto &[name, value] : doc.value("motes", Json::object()).items()) {
                const std::string key = Lower(name);
                if (value.is_array()) {
                    std::vector<Motes> list;
                    for (const Json &m : value) {
                        if (m.is_object()) {
                            ReadMotes(m, list.emplace_back());
                        }
                    }
                    g_settings.motes[key] = std::move(list);
                } else {
                    g_settings.motes.erase(key);
                }
            }
            std::fprintf(stderr, "grass: grass.json read (%zu ground texture(s), %zu town air(s))\n", g_settings.kinds.size(),
                         g_settings.motes.size());
        } catch (const std::exception &error) {
            std::fprintf(stderr, "grass: grass.json not used: %s\n", error.what());
        }
    }
    return g_settings;
}

std::uint32_t Hash(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float Unit(std::uint32_t &state) { // 0..1
    state = Hash(state + 0x9e3779b9u);
    return static_cast<float>(state >> 8) * (1.0f / 16777216.0f);
}

void Normalize(float v[3]) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-8f) {
        v[0] /= l;
        v[1] /= l;
        v[2] /= l;
    }
}

// Smooth value noise, 0..1 (two octaves), for where patches are.
float Lattice(int x, int z, std::uint32_t salt) {
    return static_cast<float>(Hash(static_cast<std::uint32_t>(x) * 73856093u ^ Hash(static_cast<std::uint32_t>(z) * 19349663u ^ salt)) >> 8) *
           (1.0f / 16777216.0f);
}

float ValueNoise(float x, float z, std::uint32_t salt) {
    const float fx = std::floor(x), fz = std::floor(z);
    const int   ix = static_cast<int>(fx), iz = static_cast<int>(fz);
    float       tx = x - fx, tz = z - fz;
    tx = tx * tx * (3.0f - 2.0f * tx);
    tz = tz * tz * (3.0f - 2.0f * tz);
    const float a = Lattice(ix, iz, salt), b = Lattice(ix + 1, iz, salt), c = Lattice(ix, iz + 1, salt), d = Lattice(ix + 1, iz + 1, salt);
    return (a + (b - a) * tx) * (1.0f - tz) + (c + (d - c) * tx) * tz;
}

float Patchy(float x, float z, float size, std::uint32_t salt) {
    return 0.68f * ValueNoise(x / size, z / size, salt) + 0.32f * ValueNoise(x / size * 2.3f + 17.0f, z / size * 2.3f + 5.0f, salt + 1);
}

// The noise level above which a share `patches` of the ground lies (measured: the noise is not even).
float PatchThreshold(float patches, std::uint32_t salt) {
    std::vector<float> v(4096);
    std::uint32_t      state = salt ^ 0x51ed270bu;
    for (float &n : v) {
        n = Patchy(Unit(state) * 5000.0f, Unit(state) * 5000.0f, 40.0f, salt);
    }
    const std::size_t at = std::min(v.size() - 1, static_cast<std::size_t>((1.0f - patches) * v.size()));
    std::nth_element(v.begin(), v.begin() + at, v.end());
    return v[at];
}

// A ground texture's picture (level 0 of its first picture), read from the data, to keep blades off its dark
// spots and see-through edges: a blade takes the texture's colour where it is rooted.
struct GroundPicture {
    int               width = 0, height = 0;
    std::vector<bool> solid, fit;  // a texel each: not see-through; fit to colour a blade (solid, and not a dark spot: a hole, a shadow painted in)
    bool              dim = false; // nearly all of it dark (DimPicture)
};

float Brightness(const std::uint8_t *p) {
    return 0.30f * p[0] + 0.59f * p[1] + 0.11f * p[2];
}

// Nearly all of it dark: a pool of light added onto the ground (black adds nothing; Gaffer's lantern glow e01t37) or a
// shadow laid on it. Neither hides the grass; a board, a rug or a road has lighter parts.
bool DimPicture(const std::vector<std::uint8_t> &rgba) {
    std::size_t light = 0;
    for (std::size_t i = 0; i + 3 < rgba.size(); i += 4) {
        light += Brightness(&rgba[i]) >= 64.0f;
    }
    return light * 100 < rgba.size() / 4;
}

std::shared_ptr<const GroundPicture> Picture(const std::string &name) {
    // Never freed: the game may quit while plants still grow on a thread of their own (GrassLater).
    static std::mutex                                                  &mutex = *new std::mutex;
    static std::map<std::string, std::shared_ptr<const GroundPicture>> &cache = *new std::map<std::string, std::shared_ptr<const GroundPicture>>;
    static std::vector<std::string>                                    &documents = *new std::vector<std::string>;
    static std::uint64_t                                                generation = ~0ull;
    std::lock_guard                                                     lock(mutex);
    if (generation != dc::data::DataReadGeneration()) {
        generation = dc::data::DataReadGeneration();
        cache.clear();
        documents.clear();
        for (std::string &path : dc::data::DataReadListFiles()) {
            if (path.starts_with("textures/gedit/") && path.ends_with(".json")) {
                documents.push_back(std::move(path));
            }
        }
    }
    if (const auto found = cache.find(name); found != cache.end()) {
        return found->second;
    }
    std::shared_ptr<const GroundPicture> &out = cache[name];
    // The town's documents (textures/gedit/e01/...), not its interiors': the entry of that name.
    const std::string folder = "textures/gedit/" + name.substr(0, std::min<std::size_t>(3, name.size())) + "/";
    for (const std::string &doc : documents) {
        if (!doc.starts_with(folder) || doc.find('/', folder.size()) != std::string::npos) {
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
            if (!entry.is_object() || Lower(entry.value("name", "")) != name || !entry.contains("pictures") ||
                !entry["pictures"].is_array() || entry["pictures"].empty()) {
                continue;
            }
            const Json &levels = entry["pictures"][0].value("levels", Json::array());
            if (levels.empty() || !levels[0].is_string()) {
                continue;
            }
            std::vector<std::uint8_t> png, rgba;
            auto                      picture = std::make_unique<GroundPicture>();
            if (dc::data::DataReadReadFile(folder + levels[0].get<std::string>(), png) &&
                dc::platform::PngDecodeRgba(png, picture->width, picture->height, rgba) && picture->width > 0) {
                std::vector<float> solid;
                for (std::size_t p = 0; p + 3 < rgba.size(); p += 4) {
                    if (rgba[p + 3] >= 128) {
                        solid.push_back(Brightness(&rgba[p]));
                    }
                }
                if (!solid.empty()) {
                    std::nth_element(solid.begin(), solid.begin() + solid.size() / 2, solid.end());
                    const float typical = solid[solid.size() / 2];
                    picture->dim = DimPicture(rgba);
                    picture->solid.resize(rgba.size() / 4);
                    picture->fit.resize(rgba.size() / 4);
                    for (std::size_t t = 0; t < rgba.size() / 4; t++) {
                        const std::uint8_t *p = &rgba[t * 4];
                        picture->solid[t] = p[3] >= 128;
                        picture->fit[t] = p[3] >= 128 && Brightness(p) >= typical * 0.62f && Brightness(p) >= 16.0f;
                    }
                    out = std::move(picture);
                }
            }
            if (std::getenv("KZ_GRASS_LOG") != nullptr) {
                std::fprintf(stderr, "grass: %s picture %s%s\n", name.c_str(), levels[0].get<std::string>().c_str(),
                             out ? "" : " (not read)");
            }
            return out;
        }
    }
    return nullptr;
}

bool Fit(const GroundPicture &picture, int x, int y) {
    x = ((x % picture.width) + picture.width) % picture.width;
    y = ((y % picture.height) + picture.height) % picture.height;
    return picture.fit[static_cast<std::size_t>(y) * picture.width + x];
}

// Moves uv to the nearest fit texel (looking a little way around), or returns false: no grass there.
bool FitUv(const GroundPicture &picture, float uv[2]) {
    const float fx = uv[0] * picture.width, fy = uv[1] * picture.height;
    const int   x = static_cast<int>(std::floor(fx)), y = static_cast<int>(std::floor(fy));
    if (Fit(picture, x, y)) {
        return true;
    }
    const int most = std::max(2, std::max(picture.width, picture.height) / 12);
    for (int r = 1; r <= most; r++) {
        for (int k = 0; k < 8 * r; k++) { // the ring at distance r
            const int side = k / (2 * r), at = k % (2 * r) - r;
            const int dx = side == 0 ? at : side == 1 ? r : side == 2 ? -at : -r;
            const int dy = side == 0 ? -r : side == 1 ? at : side == 2 ? r : -at;
            if (Fit(picture, x + dx, y + dy)) {
                uv[0] = (fx + dx) / picture.width;
                uv[1] = (fy + dy) / picture.height;
                return true;
            }
        }
    }
    return false;
}

// A face of something that can lie on growing ground (a road's dirt, a rug, a yard), in its own space.
struct FlatFace {
    float                                p[3][3];
    float                                uv[3][2];
    std::shared_ptr<const GroundPicture> picture; // its texture, to leave out see-through texels (null: solid)
    bool                                 water = false; // still hides grass, but no bird lands on it
};

// A bird of a flock that comes down near the player (world space).
struct GroundBird {
    enum { kComing, kDown, kGoing, kGone };
    int    state = kComing;
    float  p[3] = {};                // its feet
    float  heading = 0.0f;           // radians, 0 along +x
    float  from[3] = {}, to[3] = {}; // a flight's (or a hop's) ends
    double t0 = 0.0, t1 = 0.0;       // a flight's start and end
    int    move = 0;                 // on the ground: 0 standing, 1 pecking, 2 hopping
    double move_t = 0.0, next = 0.0; // when that move began; when it makes its next
    float  length = 2.0f;            // world units, beak to tail
    float  phase = 0.0f;
};

struct Flock {
    std::vector<GroundBird> birds;
    int           look = 0;          // which three colours
    double        next = -1.0;       // when the next flock comes down (negative: not yet set)
    double        leave = 0.0;       // they go of their own accord then
    std::uint32_t rng = 0x2545f491u;
    float         player[3] = {};
    double        player_time = -100.0;
    float         speed = 0.0f;      // the player's, world units a second
    double        logged = 0.0;
};

} // namespace

struct GrassField {
    std::vector<StripGrass> strips;
    std::size_t             motes_strip = std::numeric_limits<std::size_t>::max(); // drawn with this strip
    std::size_t             cover_strip = std::numeric_limits<std::size_t>::max(); // the first with faces in `flat`
    std::vector<Motes>      motes;
    std::vector<uint32_t>   indices; // the visual's triangles (gone from it after upload), to grow again on a remake
    std::vector<FlatFace> flat; // grows nothing itself: its flat faces, to cover growing ground where it lies
    mutable std::uint64_t cover_epoch = 0; // the covers its plants were last checked against
    mutable std::size_t   cover_seen = 0;
    std::string             motes_name; // the town's main ground texture (its flocks outlive a remake of the ground)
    bool                                      pending = false; // GrassLater: `later` is what grew, once it has `come` (null: nothing)
    bool                                      awaited = false; // what draws it first waits for it, so it is never seen bare
    std::shared_ptr<const GrassField>         before; // what grew on this ground till now, on show meanwhile
    mutable std::atomic<bool>                 come = false;
    mutable std::shared_ptr<const GrassField> later;
    ~GrassField();
};

namespace {

// Where things lie on growing ground (world): no plants under their solid texels. A drawing of a thing (its visual at
// one place) counts once it has stayed put a moment. People, monsters and items never cover (their textures are
// figures'), so no bald spot where someone stood. Georama editing notes none (a part carried about would leave bald
// patches wherever it paused, user 2026-12-11). A drawing whose place is in view near the camera but that is no
// longer drawn there (a part moved or taken away) loses its covers (JudgeCovers); off-screen things are not drawn
// either, so they keep theirs (no grass popping up on roads behind the camera).
struct Cover {
    float                                w[3][3];
    float                                uv[3][2];
    std::shared_ptr<const GroundPicture> picture;
    float                                lo[2], hi[2]; // x/z box
    const void                          *owner;
    std::uint64_t                        key = 0; // its drawing (CoverOwner::placed)
    bool                                 water = false;
};
struct CoverOwner {
    std::set<std::uint64_t>         placed;  // its drawings that cover
    std::map<std::uint64_t, double> pending; // drawings seen once, by when
    std::map<std::uint64_t, double>               seen;  // placed drawings: when last drawn
    std::map<std::uint64_t, std::array<float, 4>> where; // placed drawings: their middle (world) and reach
    std::map<std::uint64_t, float>                unseen; // placed drawings: seconds in view near by, not drawn
    std::map<std::uint64_t, std::array<float, 3>> origin; // placed drawings: where their matrix puts them (world)
};
std::mutex                                 g_cover_mutex; // taken after g_mutex, never before it
std::vector<Cover>                         g_covers;
std::map<const void *, CoverOwner>         g_cover_owners;
std::vector<std::array<float, 4>>          g_cover_events; // x/z boxes where covers came or went
std::uint64_t                              g_cover_epoch = 1;
std::atomic<double>                        g_grass_drawn{-100.0}; // growing ground last drawn (else no covers)
double                                     g_covers_judged = 0.0;
// Lying on the ground or over it lower than the blades reach (a bridge's deck over its bank): this near it.
constexpr float                            kCoverBelow = 1.0f, kCoverAbove = 6.0f;

bool GeoramaEditing() {
    const int mode = dc::game::GameMode;
    return mode == 4 || mode == 5 || mode == 6 || mode == 10;
}

// A scene pass of the ground (its view `planes` and `camera` in its own space, `inverse`: world to it): a drawing
// that covers, whose middle is in view within `near` for half a second without it being drawn there (moved in
// Georama editing, taken away), loses its covers. Off-screen things are not drawn either, so they keep theirs.
void JudgeCovers(const float planes[5][4], const float camera[3], const float *inverse, float scale, float near, double now) {
    std::lock_guard lock(g_cover_mutex);
    if (GeoramaEditing() || now - g_covers_judged < 0.1) {
        return;
    }
    const float dt = static_cast<float>(std::min(0.2, now - g_covers_judged));
    g_covers_judged = now;
    std::array<float, 4> box = {1e30f, 1e30f, -1e30f, -1e30f};
    for (auto &[owner, record] : g_cover_owners) {
        for (auto it = record.where.begin(); it != record.where.end();) {
            const std::uint64_t key = it->first;
            const auto         &w = it->second;
            if (const auto seen = record.seen.find(key); seen != record.seen.end() && now - seen->second < 0.25) {
                record.unseen.erase(key);
                ++it;
                continue;
            }
            float c[3];
            for (int r = 0; r < 3; r++) {
                c[r] = inverse[r] * w[0] + inverse[4 + r] * w[1] + inverse[8 + r] * w[2] + inverse[12 + r];
            }
            const float dx = c[0] - camera[0], dy = c[1] - camera[1], dz = c[2] - camera[2];
            bool        in_view = std::sqrt(dx * dx + dy * dy + dz * dz) < near;
            for (int p = 0; in_view && p < 5; p++) {
                in_view = planes[p][0] * c[0] + planes[p][1] * c[1] + planes[p][2] * c[2] + planes[p][3] > 0.0f;
            }
            float &unseen = record.unseen[key];
            unseen = in_view ? unseen + dt : 0.0f;
            if (unseen < 0.5f) {
                ++it;
                continue;
            }
            const void *const who = owner;
            std::erase_if(g_covers, [&](const Cover &cover) {
                if (cover.owner != who || cover.key != key) {
                    return false;
                }
                box = {std::min(box[0], cover.lo[0]), std::min(box[1], cover.lo[1]), std::max(box[2], cover.hi[0]),
                       std::max(box[3], cover.hi[1])};
                return true;
            });
            record.placed.erase(key);
            record.seen.erase(key);
            record.unseen.erase(key);
            record.origin.erase(key);
            it = record.where.erase(it);
        }
    }
    if (box[0] <= box[2]) {
        g_cover_events.push_back(box);
        if (std::getenv("KZ_GRASS_LOG") != nullptr) {
            std::fprintf(stderr, "grass: covers of something no longer there gone at x %.0f..%.0f z %.0f..%.0f\n", box[0], box[2], box[1], box[3]);
        }
    }
}

void ForgetCovers(const void *owner) { // with g_cover_mutex held
    std::array<float, 4> box = {1e30f, 1e30f, -1e30f, -1e30f};
    std::erase_if(g_covers, [&](const Cover &c) {
        if (c.owner != owner) {
            return false;
        }
        box = {std::min(box[0], c.lo[0]), std::min(box[1], c.lo[1]), std::max(box[2], c.hi[0]), std::max(box[3], c.hi[1])};
        return true;
    });
    if (box[0] <= box[2]) {
        g_cover_events.push_back(box);
    }
    g_cover_owners.erase(owner);
    if (g_covers.empty()) { // the town is gone: start the record afresh
        g_cover_events.clear();
        g_cover_epoch++;
    }
}

// A drawing of a thing that grows nothing at world matrix `m` (column-major): its flat faces cover the ground under
// them once it is seen at the same place again a moment later.
// `f` placed by `m` (nullptr: as it is); false when tiny or not lying flat there.
bool MakeCover(const FlatFace &f, const float *m, Cover &c) {
    for (int v = 0; v < 3; v++) {
        for (int r = 0; r < 3; r++) {
            c.w[v][r] = m ? m[r] * f.p[v][0] + m[4 + r] * f.p[v][1] + m[8 + r] * f.p[v][2] + m[12 + r] : f.p[v][r];
        }
        c.uv[v][0] = f.uv[v][0];
        c.uv[v][1] = f.uv[v][1];
    }
    const float u[3] = {c.w[1][0] - c.w[0][0], c.w[1][1] - c.w[0][1], c.w[1][2] - c.w[0][2]};
    const float v[3] = {c.w[2][0] - c.w[0][0], c.w[2][1] - c.w[0][1], c.w[2][2] - c.w[0][2]};
    const float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
    const float twice = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (twice < 1.0f || std::fabs(n[1]) < 0.85f * twice) {
        return false;
    }
    c.lo[0] = std::min({c.w[0][0], c.w[1][0], c.w[2][0]});
    c.hi[0] = std::max({c.w[0][0], c.w[1][0], c.w[2][0]});
    c.lo[1] = std::min({c.w[0][2], c.w[1][2], c.w[2][2]});
    c.hi[1] = std::max({c.w[0][2], c.w[1][2], c.w[2][2]});
    c.picture = f.picture;
    c.water = f.water;
    return true;
}

void NoteCovers(const GrassField &field, const float *m) {
    const double now = Now();
    if (field.flat.empty() || now - g_grass_drawn.load() > 2.0) {
        return;
    }
    std::uint64_t key = 1469598103934665603ull;
    for (int i = 0; i < 16; i++) {
        key = (key ^ static_cast<std::uint64_t>(static_cast<std::int64_t>(std::lround(m[i] * 64.0f)))) * 1099511628211ull;
    }
    {
        std::lock_guard lock(g_cover_mutex);
        CoverOwner     &owner = g_cover_owners[&field];
        if (owner.placed.contains(key)) {
            owner.seen[key] = now;
            return;
        }
        // Swaying, bobbing or turning in place (a tree, a stall, windmill sails): still the drawing placed there, not
        // a new one (or its covers would go and come again, and the grass under it blink).
        for (const auto &[placed, o] : owner.origin) {
            if (std::fabs(o[0] - m[12]) < 2.0f && std::fabs(o[1] - m[13]) < 2.0f && std::fabs(o[2] - m[14]) < 2.0f) {
                owner.seen[placed] = now;
                return;
            }
        }
        if (GeoramaEditing()) {
            return; // a part carried about, or the editor's view of the town: nothing new covers
        }
        const auto seen = owner.pending.find(key);
        if (seen == owner.pending.end()) {
            std::erase_if(owner.pending, [&](const auto &p) { return now - p.second > 2.0; }); // passed by, never back
            owner.pending[key] = now;
            return;
        }
        if (now - seen->second < 0.3) {
            return;
        }
        owner.pending.erase(seen);
        owner.placed.insert(key);
        owner.seen[key] = now;
        owner.origin[key] = {m[12], m[13], m[14]};
    }
    std::vector<Cover> added;
    for (const FlatFace &f : field.flat) {
        Cover c{};
        if (!MakeCover(f, m, c)) {
            continue;
        }
        c.owner = &field;
        c.key = key;
        added.push_back(std::move(c));
    }
    if (added.empty()) {
        return;
    }
    std::lock_guard lock(g_cover_mutex);
    {
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (const Cover &c : added) {
            for (const auto &w : c.w) {
                for (int r = 0; r < 3; r++) {
                    lo[r] = std::min(lo[r], w[r]);
                    hi[r] = std::max(hi[r], w[r]);
                }
            }
        }
        const float half[3] = {(hi[0] - lo[0]) * 0.5f, (hi[1] - lo[1]) * 0.5f, (hi[2] - lo[2]) * 0.5f};
        g_cover_owners[&field].where[key] = {lo[0] + half[0], lo[1] + half[1], lo[2] + half[2],
                                             std::sqrt(half[0] * half[0] + half[1] * half[1] + half[2] * half[2])};
    }
    // The same thing seen again a hair apart (as the Georama camera draws the town): those faces already cover, and
    // now belong to this drawing (the one seen lately).
    std::erase_if(added, [&](const Cover &c) {
        return std::ranges::any_of(g_covers, [&](Cover &o) {
            if (o.owner != c.owner || std::fabs(o.lo[0] - c.lo[0]) > 0.5f || std::fabs(o.lo[1] - c.lo[1]) > 0.5f) {
                return false;
            }
            for (int v = 0; v < 3; v++) {
                for (int r = 0; r < 3; r++) {
                    if (std::fabs(o.w[v][r] - c.w[v][r]) > 0.5f) {
                        return false;
                    }
                }
            }
            o.key = c.key;
            return true;
        });
    });
    if (added.empty()) {
        return;
    }
    std::array<float, 4> box = {1e30f, 1e30f, -1e30f, -1e30f};
    for (const Cover &c : added) {
        box = {std::min(box[0], c.lo[0]), std::min(box[1], c.lo[1]), std::max(box[2], c.hi[0]), std::max(box[3], c.hi[1])};
    }
    if (std::getenv("KZ_GRASS_LOG") != nullptr) {
        std::fprintf(stderr, "grass: %zu faces lying on the ground at x %.0f..%.0f z %.0f..%.0f (%s)\n", added.size(), box[0], box[2],
                     box[1], box[3], added.front().picture ? "see-through edges kept" : "solid");
    }
    g_covers.insert(g_covers.end(), std::make_move_iterator(added.begin()), std::make_move_iterator(added.end()));
    g_cover_events.push_back(box);
}

// How much of (x, y, z) (world) cover c's solid part hides, lying right on it: 0 (not at all) to 1.
float CoverShare(const Cover &c, float x, float y, float z) {
    if (x < c.lo[0] || x > c.hi[0] || z < c.lo[1] || z > c.hi[1]) {
        return 0.0f;
    }
    const float d = (c.w[1][0] - c.w[0][0]) * (c.w[2][2] - c.w[0][2]) - (c.w[2][0] - c.w[0][0]) * (c.w[1][2] - c.w[0][2]);
    if (std::fabs(d) < 1e-9f) {
        return 0.0f;
    }
    const float a = ((x - c.w[0][0]) * (c.w[2][2] - c.w[0][2]) - (c.w[2][0] - c.w[0][0]) * (z - c.w[0][2])) / d;
    const float b = ((c.w[1][0] - c.w[0][0]) * (z - c.w[0][2]) - (x - c.w[0][0]) * (c.w[1][2] - c.w[0][2])) / d;
    if (a < 0.0f || b < 0.0f || a + b > 1.0f) {
        return 0.0f;
    }
    const float w0 = 1.0f - a - b;
    const float cy = c.w[0][1] * w0 + c.w[1][1] * a + c.w[2][1] * b;
    if (cy < y - kCoverBelow || cy > y + kCoverAbove) {
        return 0.0f;
    }
    if (!c.picture) {
        return 1.0f;
    }
    const GroundPicture &pic = *c.picture;
    const float u = c.uv[0][0] * w0 + c.uv[1][0] * a + c.uv[2][0] * b, v = c.uv[0][1] * w0 + c.uv[1][1] * a + c.uv[2][1] * b;
    // Solid round about (1/64 of the picture each way): a woven rug's little holes still cover; a road's faded edges
    // (wider than that) keep their plants.
    const int tx = static_cast<int>(std::floor(u * pic.width)), ty = static_cast<int>(std::floor(v * pic.height));
    const int rx = std::max(1, pic.width / 64), ry = std::max(1, pic.height / 64);
    int       solid = 0, seen = 0;
    for (int dy = -ry; dy <= ry; dy += ry) {
        for (int dx = -rx; dx <= rx; dx += rx) {
            const int sx = (((tx + dx) % pic.width) + pic.width) % pic.width, sy = (((ty + dy) % pic.height) + pic.height) % pic.height;
            solid += pic.solid[static_cast<std::size_t>(sy) * pic.width + sx];
            seen++;
        }
    }
    return static_cast<float>(solid) / static_cast<float>(seen);
}

// Is (x, y, z) (world) under cover c's solid part (more than half of it)?
bool UnderCover(const Cover &c, float x, float y, float z) {
    return CoverShare(c, x, y, z) > 0.5f;
}

// The covers that came or went since `field` last looked: its plants under them hidden (or shown again), and the
// squares they are in built again. `m`: its world matrix; `inverse`: world to its own space.
void ApplyCovers(const GrassField &field, const float *m, const float *inverse) {
    std::vector<std::array<float, 4>> boxes;
    std::vector<Cover>                covers;
    {
        std::lock_guard lock(g_cover_mutex);
        if (field.cover_epoch != g_cover_epoch) {
            field.cover_epoch = g_cover_epoch;
            field.cover_seen = 0;
        }
        if (field.cover_seen >= g_cover_events.size()) {
            return;
        }
        boxes.assign(g_cover_events.begin() + static_cast<std::ptrdiff_t>(field.cover_seen), g_cover_events.end());
        field.cover_seen = g_cover_events.size();
        // Those near the boxes: a box's cells reach past it (by a cell), and their plants are judged against all of them.
        float reach = 0.0f;
        for (const StripGrass &grass : field.strips) {
            reach = std::max(reach, grass.cell);
        }
        reach *= std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]) * 1.5f;
        for (const Cover &c : g_covers) {
            if (std::ranges::any_of(boxes, [&](const auto &b) {
                    return c.hi[0] >= b[0] - reach && c.lo[0] <= b[2] + reach && c.hi[1] >= b[1] - reach && c.lo[1] <= b[3] + reach;
                })) {
                covers.push_back(c);
            }
        }
    }
    // The covers in 16-unit buckets (world x/z).
    std::map<std::pair<int, int>, std::vector<int>> buckets;
    for (int i = 0; i < static_cast<int>(covers.size()); i++) {
        const Cover &c = covers[i];
        for (int bx = static_cast<int>(std::floor(c.lo[0] / 16.0f)); bx <= static_cast<int>(std::floor(c.hi[0] / 16.0f)); bx++) {
            for (int bz = static_cast<int>(std::floor(c.lo[1] / 16.0f)); bz <= static_cast<int>(std::floor(c.hi[1] / 16.0f)); bz++) {
                buckets[{bx, bz}].push_back(i);
            }
        }
    }
    for (const StripGrass &grass : field.strips) {
        if (grass.hidden.size() != grass.clumps.size()) {
            grass.hidden.assign(grass.clumps.size(), 0);
        }
        std::vector<int>          nearby;
        std::vector<std::uint8_t> marked(grass.cells.size(), 0); // each cell judged once, however many boxes hold it
        for (const auto &b : boxes) {
            float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
            for (int k = 0; k < 4; k++) { // the box's corners in the ground's own space
                const float wx = k & 1 ? b[2] : b[0], wz = k & 2 ? b[3] : b[1];
                const float ox = inverse[0] * wx + inverse[8] * wz + inverse[12], oz = inverse[2] * wx + inverse[10] * wz + inverse[14];
                lo[0] = std::min(lo[0], ox);
                lo[1] = std::min(lo[1], oz);
                hi[0] = std::max(hi[0], ox);
                hi[1] = std::max(hi[1], oz);
            }
            const int i0 = std::max(0, static_cast<int>(std::floor((lo[0] - grass.x0) / grass.cell)));
            const int i1 = std::min(grass.columns - 1, static_cast<int>(std::floor((hi[0] - grass.x0) / grass.cell)));
            const int j0 = std::max(0, static_cast<int>(std::floor((lo[1] - grass.z0) / grass.cell)));
            const int j1 = std::min(grass.rows - 1, static_cast<int>(std::floor((hi[1] - grass.z0) / grass.cell)));
            for (int j = j0; j <= j1; j++) {
                for (int i = i0; i <= i1; i++) {
                    marked[static_cast<std::size_t>(j) * grass.columns + i] = 1;
                }
            }
        }
        for (int j = 0; j < grass.rows; j++) {
            for (int i = 0; i < grass.columns; i++) {
                if (!marked[static_cast<std::size_t>(j) * grass.columns + i]) {
                    continue;
                }
                const Cell &cell = grass.cells[static_cast<std::size_t>(j) * grass.columns + i];
                // The covers anywhere near the cell (its corners in the world, its buckets): most cells have none.
                float wlo[2] = {1e30f, 1e30f}, whi[2] = {-1e30f, -1e30f};
                for (int k = 0; k < 4; k++) {
                    const float ox = grass.x0 + (i + (k & 1)) * grass.cell, oz = grass.z0 + (j + (k >> 1)) * grass.cell;
                    const float wx = m[0] * ox + m[8] * oz + m[12], wz = m[2] * ox + m[10] * oz + m[14];
                    wlo[0] = std::min(wlo[0], wx);
                    wlo[1] = std::min(wlo[1], wz);
                    whi[0] = std::max(whi[0], wx);
                    whi[1] = std::max(whi[1], wz);
                }
                nearby.clear();
                for (int bx = static_cast<int>(std::floor(wlo[0] / 16.0f)); bx <= static_cast<int>(std::floor(whi[0] / 16.0f)); bx++) {
                    for (int bz = static_cast<int>(std::floor(wlo[1] / 16.0f)); bz <= static_cast<int>(std::floor(whi[1] / 16.0f)); bz++) {
                        if (const auto found = buckets.find({bx, bz}); found != buckets.end()) {
                            nearby.insert(nearby.end(), found->second.begin(), found->second.end());
                        }
                    }
                }
                std::ranges::sort(nearby);
                nearby.erase(std::unique(nearby.begin(), nearby.end()), nearby.end());
                bool changed = false;
                for (std::uint32_t at = cell.begin; at < cell.end; at++) {
                    std::uint8_t under = 0;
                    if (!nearby.empty()) {
                        const float *p = grass.clumps[at].p;
                        float        w[3];
                        for (int r = 0; r < 3; r++) {
                            w[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r];
                        }
                        // Two roads' faded edges overlapping at a seam add up to solid dirt: no grass band there.
                        float clear = 1.0f;
                        for (const int c : nearby) {
                            clear *= 1.0f - CoverShare(covers[c], w[0], w[1], w[2]);
                            if (clear < 0.5f) {
                                under = 1;
                                break;
                            }
                        }
                    }
                    changed = changed || grass.hidden[at] != under;
                    grass.hidden[at] = under;
                }
                if (changed) { // built again (with or without them) at its next draw, at every level
                    cell.detail = 0.0f;
                    grass.coarse.cells[static_cast<std::size_t>(j / kCoarse) * grass.coarse.columns + i / kCoarse].detail = 0.0f;
                    grass.far.cells[static_cast<std::size_t>(j / kFar) * grass.far.columns + i / kFar].detail = 0.0f;
                }
            }
        }
    }
}

} // namespace

namespace {

// The towns' water: Norune's river, Queens' sea and canal, Muska Lacka's pond by name (the shader packs' list), and
// anything the town's texture animation moves (texanime.cfg: Matataki's waterfall and streams, Norune's river).
bool WaterTexture(const std::string &name) {
    static constexpr std::string_view kWater[] = {"e01b20", "e01b21", "e01b22", "e01b23", "e03b07",
                                                  "e03b11", "e03b12", "e03b13", "e03b14", "e04b03"};
    if (std::find(std::begin(kWater), std::end(kWater), Lower(name)) != std::end(kWater)) {
        return true;
    }
    std::string               copy(name);
    const dc::game::CTexture *texture = dc::game::TexManager.GetTexture(copy.data(), -1);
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

// A strip's faces lying flat facing up (in the visual's own space), added to `out`.
void FlatFaces(const Draw3DVisual &visual, const Draw3DStrip &strip, bool water, std::vector<FlatFace> &out) {
    std::shared_ptr<const GroundPicture> picture;
    bool                                 read = false; // at its first such face: a sky has none, and large pictures
    if (water && std::getenv("KZ_GRASS_LOG") != nullptr) {
        std::fprintf(stderr, "grass: %s is water: no bird lands on it\n", strip.texture_name.c_str());
    }
    for (uint32_t i = strip.first_index; i + 2 < strip.first_index + strip.index_count && i + 2 < visual.indices.size(); i += 3) {
        FlatFace f{};
        float    up = 0.0f, known = 0.0f; // its normals facing up (a rug's top), not down (a shoe's sole)
        for (int v = 0; v < 3; v++) {
            const gfx::Vertex3D &at = visual.vertices[visual.indices[i + v]];
            std::memcpy(f.p[v], at.position, sizeof(f.p[v]));
            std::memcpy(f.uv[v], at.uv, sizeof(f.uv[v]));
            up += at.normal[1];
            known += std::fabs(at.normal[0]) + std::fabs(at.normal[1]) + std::fabs(at.normal[2]);
        }
        const float u[3] = {f.p[1][0] - f.p[0][0], f.p[1][1] - f.p[0][1], f.p[1][2] - f.p[0][2]};
        const float v[3] = {f.p[2][0] - f.p[0][0], f.p[2][1] - f.p[0][1], f.p[2][2] - f.p[0][2]};
        const float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        const float twice = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (twice < 1.0f || std::fabs(n[1]) < 0.85f * twice || (known > 0.9f && up < 1.5f)) {
            continue;
        }
        if (!read) {
            read = true;
            picture = Picture(Lower(strip.texture_name));
            if (picture && picture->dim) {
                if (std::getenv("KZ_GRASS_LOG") != nullptr) {
                    std::fprintf(stderr, "grass: %s is a light or a shadow laid on the ground: covers nothing\n", strip.texture_name.c_str());
                }
                return;
            }
        }
        f.picture = picture;
        f.water = water;
        out.push_back(std::move(f));
    }
}

// `water`: which strips are water, when that was seen before (the game's textures are the main thread's to look at).
void Grow(Draw3DVisual &visual, const Settings &settings, const std::vector<bool> *water) {
    visual.grass.reset();
    const bool      log = std::getenv("KZ_GRASS_LOG") != nullptr;
    if ((!settings.enabled && !log) || visual.indices.empty()) {
        return;
    }
    auto field = std::make_shared<GrassField>();
    // Where growing ground meets ground that grows nothing (a path, a yard): an edge two strips' triangles share,
    // one listed and one not. Plants grow shorter towards it and none right at it. (Edges with one triangle - a
    // chunk's seam, the world's edge - are not paths.)
    constexpr float kPathTaper = 7.0f;
    std::vector<std::array<float, 4>>                         paths;
    std::map<std::pair<std::int64_t, std::int64_t>, std::vector<int>> path_grid; // 8-unit cells -> segments
    if (settings.enabled) {
        auto key_of = [](const float *p) {
            return std::array<std::int32_t, 3>{static_cast<std::int32_t>(std::lround(p[0] * 20.0f)), static_cast<std::int32_t>(std::lround(p[1] * 20.0f)),
                                               static_cast<std::int32_t>(std::lround(p[2] * 20.0f))};
        };
        std::map<std::array<std::int32_t, 6>, std::pair<int, std::array<float, 4>>> edges; // bit 1: grows, bit 2: does not
        for (const Draw3DStrip &strip : visual.strips) {
            const auto found = settings.kinds.find(Lower(strip.texture_name));
            const bool kind_grows = found != settings.kinds.end();
            for (uint32_t i = strip.first_index; i + 2 < strip.first_index + strip.index_count && i + 2 < visual.indices.size(); i += 3) {
                // Too steep to grow on (a bank's drop to the water) is a path's edge too: the grass thins out before it.
                bool grows = kind_grows;
                if (grows && !strip.ground_transition && !found->second.empty()) {
                    const float *a = visual.vertices[visual.indices[i]].position, *b = visual.vertices[visual.indices[i + 1]].position,
                                *c = visual.vertices[visual.indices[i + 2]].position;
                    const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
                    const float face[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
                    const float length = std::sqrt(face[0] * face[0] + face[1] * face[1] + face[2] * face[2]);
                    grows = length < 1e-6f || std::fabs(face[1]) >= found->second.front().slope * length;
                }
                for (int e = 0; e < 3; e++) {
                    const float *a = visual.vertices[visual.indices[i + e]].position;
                    const float *b = visual.vertices[visual.indices[i + (e + 1) % 3]].position;
                    auto         ka = key_of(a), kb = key_of(b);
                    if (kb < ka) {
                        std::swap(ka, kb);
                    }
                    auto &edge = edges[{ka[0], ka[1], ka[2], kb[0], kb[1], kb[2]}];
                    edge.first |= grows ? 1 : 2;
                    edge.second = {a[0], a[2], b[0], b[2]};
                }
            }
        }
        std::vector<std::array<float, 4>> segments;
        for (const auto &[key, edge] : edges) {
            if (edge.first == 3) {
                segments.push_back(edge.second);
            }
        }
        for (const auto &seg : segments) {
            const int   id = static_cast<int>(paths.size());
            paths.push_back(seg);
            const float lo_x = std::min(seg[0], seg[2]) - kPathTaper, hi_x = std::max(seg[0], seg[2]) + kPathTaper;
            const float lo_z = std::min(seg[1], seg[3]) - kPathTaper, hi_z = std::max(seg[1], seg[3]) + kPathTaper;
            for (std::int64_t gx = static_cast<std::int64_t>(std::floor(lo_x / 8.0f)); gx <= static_cast<std::int64_t>(std::floor(hi_x / 8.0f)); gx++) {
                for (std::int64_t gz = static_cast<std::int64_t>(std::floor(lo_z / 8.0f)); gz <= static_cast<std::int64_t>(std::floor(hi_z / 8.0f)); gz++) {
                    path_grid[{gx, gz}].push_back(id);
                }
            }
        }
    }
    auto path_distance = [&](float x, float z) {
        const auto found = path_grid.find({static_cast<std::int64_t>(std::floor(x / 8.0f)), static_cast<std::int64_t>(std::floor(z / 8.0f))});
        float      best = 1e30f;
        if (found == path_grid.end()) {
            return best;
        }
        for (const int id : found->second) {
            const auto &g = paths[id];
            const float vx = g[2] - g[0], vz = g[3] - g[1], wx = x - g[0], wz = z - g[1];
            const float t = std::clamp((wx * vx + wz * vz) / (vx * vx + vz * vz + 1e-9f), 0.0f, 1.0f);
            const float dx = wx - t * vx, dz = wz - t * vz;
            best = std::min(best, std::sqrt(dx * dx + dz * dz));
        }
        return best;
    };
    bool grows = false; // has growing ground, even if none grows now (all dug): kept to grow again later
    for (std::size_t s = 0; s < visual.strips.size(); s++) {
        const Draw3DStrip &strip = visual.strips[s];
        const std::string  name = Lower(strip.texture_name);
        const auto         kind = settings.kinds.find(name);
        if (log && !name.empty() && strip.index_count >= 3) {
            double area = 0.0;
            float  lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, n[3] = {};
            for (uint32_t i = strip.first_index; i + 2 < strip.first_index + strip.index_count && i + 2 < visual.indices.size(); i += 3) {
                const float *a = visual.vertices[visual.indices[i]].position;
                const float *b = visual.vertices[visual.indices[i + 1]].position;
                const float *c = visual.vertices[visual.indices[i + 2]].position;
                const float  u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
                const float  x[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
                area += 0.5 * std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
                for (int k = 0; k < 3; k++) {
                    lo[k] = std::min({lo[k], a[k], b[k], c[k]});
                    hi[k] = std::max({hi[k], a[k], b[k], c[k]});
                    n[k] += visual.vertices[visual.indices[i]].normal[k];
                }
            }
            if (g_logged.insert(name).second) {
                Normalize(n);
                std::fprintf(stderr, "grass: ground %s%s%s: %u triangles, area %.0f, box (%.0f %.0f %.0f)-(%.0f %.0f %.0f), normal (%.2f %.2f %.2f)%s\n",
                             name.c_str(), strip.ground_world_uv ? " world-uv" : "", strip.ground_transition ? " transition" : "",
                             strip.index_count / 3, area, lo[0], lo[1], lo[2], hi[0], hi[1], hi[2], n[0], n[1], n[2],
                             kind != settings.kinds.end() ? " GRASS" : "");
            }
        }
        if (!settings.enabled) {
            continue;
        }
        if (const auto air = settings.motes.find(name); air != settings.motes.end() && field->motes.empty() && !air->second.empty()) {
            field->motes_strip = s;
            field->motes = air->second;
            field->motes_name = name;
        }
        if (kind == settings.kinds.end() || strip.ground_transition) {
            continue;
        }
        grows = true;
        for (std::size_t layer = 0; layer < kind->second.size(); layer++) {
            StripGrass grass;
            grass.strip = s;
            grass.kind = kind->second[layer];
            if (grass.kind.coloured && grass.kind.heads.empty()) {
                grass.kind.heads = {grass.kind.colour};
            }
            const float          per_area = 1.0f / (grass.kind.spacing * grass.kind.spacing);
            const GroundPicture *picture = strip.ground_world_uv || grass.kind.coloured ? nullptr : Picture(name).get();
            std::size_t          moved = 0, dropped = 0;
            const std::uint32_t  salt = static_cast<std::uint32_t>(layer) * 0x68e31da4u;
            const std::uint32_t  patch_salt = Hash(static_cast<std::uint32_t>(layer) * 0x27d4eb2fu ^ Hash(static_cast<std::uint32_t>(name.size())));
            const bool           patchy = grass.kind.patches < 0.999f;
            const float          threshold = patchy ? PatchThreshold(grass.kind.patches, patch_salt) : 0.0f;
            for (uint32_t i = strip.first_index; i + 2 < strip.first_index + strip.index_count && i + 2 < visual.indices.size(); i += 3) {
                const gfx::Vertex3D &a = visual.vertices[visual.indices[i]];
                const gfx::Vertex3D &b = visual.vertices[visual.indices[i + 1]];
                const gfx::Vertex3D &c = visual.vertices[visual.indices[i + 2]];
                const float u[3] = {b.position[0] - a.position[0], b.position[1] - a.position[1], b.position[2] - a.position[2]};
                const float v[3] = {c.position[0] - a.position[0], c.position[1] - a.position[1], c.position[2] - a.position[2]};
                float face[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
                const float area = 0.5f * std::sqrt(face[0] * face[0] + face[1] * face[1] + face[2] * face[2]);
                Normalize(face);
                if (std::fabs(face[1]) < grass.kind.slope) { // a wall or a steep bank (the ground is y up)
                    continue;
                }
                // The same clumps every time on the same triangle: seeded by where it is.
                std::uint32_t state = Hash(static_cast<std::uint32_t>(std::lround(a.position[0] * 7.0f)) ^
                                           Hash(static_cast<std::uint32_t>(std::lround(a.position[1] * 13.0f)) ^
                                                Hash(static_cast<std::uint32_t>(std::lround(a.position[2] * 17.0f)) + i))) ^ salt;
                const float   wanted = area * per_area;
                int           count = static_cast<int>(wanted);
                count += Unit(state) < wanted - static_cast<float>(count) ? 1 : 0;
                for (int k = 0; k < count && grass.clumps.size() < 600000; k++) {
                    float r1 = Unit(state), r2 = Unit(state);
                    if (r1 + r2 > 1.0f) {
                        r1 = 1.0f - r1;
                        r2 = 1.0f - r2;
                    }
                    const float w0 = 1.0f - r1 - r2;
                    const float keep = Unit(state);
                    if (patchy) { // only in the patches; thinning out at their edges
                        const float x = a.position[0] * w0 + b.position[0] * r1 + c.position[0] * r2;
                        const float z = a.position[2] * w0 + b.position[2] * r1 + c.position[2] * r2;
                        if ((Patchy(x, z, grass.kind.patch_size, patch_salt) - threshold) / 0.06f < keep) {
                            continue;
                        }
                    }
                    Clump       clump{};
                    for (int d = 0; d < 3; d++) {
                        clump.p[d] = a.position[d] * w0 + b.position[d] * r1 + c.position[d] * r2;
                        clump.n[d] = a.normal[d] * w0 + b.normal[d] * r1 + c.normal[d] * r2;
                    }
                    const float length = std::sqrt(clump.n[0] * clump.n[0] + clump.n[1] * clump.n[1] + clump.n[2] * clump.n[2]);
                    clump.normal_known = length > 0.3f;
                    if (clump.normal_known) {
                        Normalize(clump.n);
                    } else {
                        std::memcpy(clump.n, face, sizeof(face));
                    }
                    for (int d = 0; d < 2; d++) {
                        clump.uv[d] = a.uv[d] * w0 + b.uv[d] * r1 + c.uv[d] * r2;
                    }
                    if (picture != nullptr) {
                        const float was[2] = {clump.uv[0], clump.uv[1]};
                        if (!FitUv(*picture, clump.uv)) {
                            dropped++;
                            continue;
                        }
                        moved += was[0] != clump.uv[0] || was[1] != clump.uv[1];
                    }
                    for (int d = 0; d < 4; d++) { // the ground's own colour there (128: as the texture)
                        clump.colour[d] = !visual.vertex_colour ? 128
                                          : static_cast<std::uint8_t>(std::lround(a.color[d] * w0 + b.color[d] * r1 + c.color[d] * r2));
                    }
                    clump.seed = Hash(state);
                    // Its height and dryness here (large soft drifts), and shorter towards a path.
                    const float vary = grass.kind.vary;
                    if (vary > 0.0f) {
                        const float tall = Patchy(clump.p[0], clump.p[2], 45.0f, 0x7a11u);
                        const float dry = Patchy(clump.p[0], clump.p[2], 95.0f, 0xd27u);
                        clump.grow = std::max(0.3f, 1.0f + vary * (tall - 0.5f) * 1.3f);
                        clump.dry = std::clamp(vary * (dry - 0.45f) * 2.2f, 0.0f, 1.0f);
                    }
                    const float edge = path_distance(clump.p[0], clump.p[2]);
                    if (edge < kPathTaper) {
                        if (edge < 0.6f + Unit(state) * 1.2f) {
                            continue; // none right at the path's edge (a ragged line)
                        }
                        const float t = edge / kPathTaper;
                        clump.grow *= 0.2f + 0.8f * t * t * (3.0f - 2.0f * t);
                    }
                    if (!grass.kind.only.empty()) {
                        const float u = clump.uv[0] - std::floor(clump.uv[0]), v = clump.uv[1] - std::floor(clump.uv[1]);
                        if (std::none_of(grass.kind.only.begin(), grass.kind.only.end(),
                                         [&](const auto &b) { return u >= b[0] && u <= b[2] && v >= b[1] && v <= b[3]; })) {
                            continue; // another part of its picture's sheet
                        }
                    }
                    grass.clumps.push_back(clump);
                }
            }
            if (log) {
                std::fprintf(stderr, "grass: %s layer %zu: %zu clumps (%zu moved off dark or clear texels, %zu dropped)\n", name.c_str(),
                             layer, grass.clumps.size(), moved, dropped);
            }
            if (!grass.clumps.empty()) {
                BuildGrid(grass);
                field->strips.push_back(std::move(grass));
            }
        }
    }
    if (!field->strips.empty() || !field->motes.empty() || grows) {
        field->indices = visual.indices;
        visual.grass = std::move(field);
        return;
    }
    // Grows nothing: its flat faces facing up (in its own space; where it lies is seen when drawn), to cover the
    // growing ground under a road's dirt, a rug, a yard or a bridge's deck. A road's see-through edges keep their plants.
    for (const Draw3DStrip &strip : visual.strips) {
        if (!strip.texture_name.empty() && PortTextureIsFigure(strip.texture_name)) {
            return; // someone, or something they carry: walks about
        }
    }
    for (std::size_t i = 0; i < visual.strips.size(); i++) {
        const Draw3DStrip &strip = visual.strips[i];
        if (strip.texture < 0 || strip.ground_transition || strip.texture_name.empty()) {
            continue;
        }
        const std::size_t before = field->flat.size();
        FlatFaces(visual, strip, water != nullptr ? (*water)[i] : WaterTexture(strip.texture_name), field->flat);
        if (field->flat.size() > before && field->cover_strip > i) {
            field->cover_strip = i;
        }
    }
    if (!field->flat.empty() && field->flat.size() <= 1024) { // more: a whole floor or land, not a thing lying on it
        visual.grass = std::move(field);
    }
}

// Plants to grow on a thread of their own: a copy of the ground, and where they go.
struct Seedbed {
    Draw3DVisual                    ground;
    std::vector<bool>               water;
    std::shared_ptr<const Settings> settings;
    std::shared_ptr<GrassField>     field;
};
struct Nursery {
    std::mutex              mutex;
    std::condition_variable more, grown;
    std::deque<Seedbed>     beds;
    int                     hands = 0;
};
Nursery                        &g_nursery = *new Nursery; // never freed, as Picture's
std::shared_ptr<const Settings> g_later;                  // set: plants grow later, with these

void Raise(Seedbed &bed) {
    Grow(bed.ground, *bed.settings, &bed.water);
    bed.field->later = std::move(bed.ground.grass);
    std::lock_guard lock(g_nursery.mutex);
    bed.field->come.store(true, std::memory_order_release);
    g_nursery.grown.notify_all();
}

// It is to be drawn now: grown here if no hand has begun on it, else waited for.
void Await(const GrassField &field) {
    std::unique_lock lock(g_nursery.mutex);
    const auto waiting = std::ranges::find(g_nursery.beds, &field, [](const Seedbed &bed) { return bed.field.get(); });
    if (waiting == g_nursery.beds.end()) {
        g_nursery.grown.wait(lock, [&] { return field.come.load(std::memory_order_acquire); });
        return;
    }
    Seedbed bed = std::move(*waiting);
    g_nursery.beds.erase(waiting);
    lock.unlock();
    Raise(bed);
}

void GrowLater(Seedbed bed) {
    std::lock_guard lock(g_nursery.mutex);
    g_nursery.beds.push_back(std::move(bed));
    g_nursery.more.notify_one();
    if (g_nursery.hands < 4) {
        g_nursery.hands++;
        std::thread([] {
            for (;;) {
                Seedbed bed;
                {
                    std::unique_lock lock(g_nursery.mutex);
                    g_nursery.more.wait(lock, [] { return !g_nursery.beds.empty(); });
                    bed = std::move(g_nursery.beds.front());
                    g_nursery.beds.pop_front();
                }
                if (bed.field.use_count() > 1) { // else the ground is gone already
                    Raise(bed);
                }
            }
        }).detach();
    }
}

void Capture(Draw3DVisual &visual) {
    std::lock_guard lock(g_mutex);
    const Settings &settings = Current();
    // Growing ground always grows on the threads: a town has seconds of it. Nothing else does: it takes no time.
    const bool ground = settings.enabled && std::getenv("KZ_GRASS_LOG") == nullptr &&
                        std::ranges::any_of(visual.strips, [&](const Draw3DStrip &strip) {
                            return !strip.ground_transition && settings.kinds.contains(Lower(strip.texture_name));
                        });
    if ((g_later == nullptr && !ground) || visual.indices.empty()) {
        Grow(visual, settings, nullptr);
        return;
    }
    const auto figure = [](const Draw3DStrip &strip) { return !strip.texture_name.empty() && PortTextureIsFigure(strip.texture_name); };
    if (g_later != nullptr && std::any_of(visual.strips.begin(), visual.strips.end(), figure)) { // someone: remade every frame, and nothing grows there
        visual.grass.reset();
        return;
    }
    static std::shared_ptr<const Settings> current;
    static std::uint64_t                   generation = ~0ull;
    if (generation != g_settings_generation) {
        generation = g_settings_generation;
        current = std::make_shared<const Settings>(settings);
    }
    Seedbed bed{.settings = g_later != nullptr ? g_later : current, .field = std::make_shared<GrassField>()};
    bed.field->awaited = g_later == nullptr;
    if (const auto &old = visual.grass) {
        bed.field->before = !old->pending ? old : old->come.load(std::memory_order_acquire) ? old->later : old->before;
    }
    bed.ground.vertices = visual.vertices;
    bed.ground.indices = visual.indices;
    bed.ground.strips = visual.strips;
    bed.ground.vertex_colour = visual.vertex_colour;
    for (const Draw3DStrip &strip : visual.strips) {
        bed.water.push_back(WaterTexture(strip.texture_name));
    }
    bed.field->pending = true;
    bed.field->indices = visual.indices;
    visual.grass = bed.field;
    GrowLater(std::move(bed));
}

} // namespace

void GrassLater(bool on) {
    std::lock_guard lock(g_mutex);
    const Settings &settings = Current();
    g_later = on && settings.enabled && std::getenv("KZ_GRASS_LOG") == nullptr ? std::make_shared<const Settings>(settings) : nullptr;
}

void GrassCapture(Draw3DVisual &visual) {
    Capture(visual);
}

void GrassRecapture(Draw3DVisual &visual, const void *ground, bool moved) {
    (void)ground;
    if (!moved || !visual.grass || visual.grass->indices.empty() || !visual.indices.empty()) {
        return;
    }
    visual.indices = visual.grass->indices;
    visual.grass.reset(); // it lies elsewhere now: the old plants would float
    Capture(visual);
    visual.indices = {};
    if (std::getenv("KZ_GRASS_LOG") != nullptr) {
        std::fprintf(stderr, "grass: ground reshaped, grown again\n");
    }
}

namespace {

// What moves a blade, off how it was grown: the wind's push at its tip, the player's, a flutter.
struct Motion {
    float wind[3] = {};    // the wind in the ground's plane (object space, unit length or zero)
    float gust = 0.0f;     // how hard, at this place (a negative value: per clump, from `time`)
    float time = 0.0f;
    float scale = 1.0f;    // world units per object unit
    float player[3] = {};
    float push_radius = 0.0f; // 0: no player
    bool  flutter = false;
};

float Gust(float time, const float p[3], const float wind[3], float scale) {
    const float along = (p[0] * wind[0] + p[1] * wind[1] + p[2] * wind[2]) * scale;
    const float across = (p[0] * wind[2] - p[2] * wind[0]) * scale;
    return 0.50f + 0.32f * std::sin(time * 1.25f - along * 0.040f) + 0.12f * std::sin(time * 0.43f + along * 0.011f + across * 0.017f) +
           0.06f * std::sin(time * 2.9f - along * 0.09f + across * 0.05f);
}

gfx::Vertex3D Vert(const float p[3], const float n[3], const Clump &c, const float rgb[3], float f) {
    gfx::Vertex3D v{};
    std::memcpy(v.position, p, sizeof(v.position));
    std::memcpy(v.normal, n, sizeof(v.normal));
    v.uv[0] = c.uv[0];
    v.uv[1] = c.uv[1];
    // The clump's own rank in its uv's low bits (too small to move the texture): mesh.vert's grass fade shows or hides
    // each clump by it, so levels of detail cross over clump by clump instead of square by square.
    const std::uint32_t rank = (c.seed * 2654435761u) >> 16;
    for (int d = 0; d < 2; d++) {
        std::uint32_t bits;
        std::memcpy(&bits, &v.uv[d], sizeof(bits));
        bits = (bits & ~0xFFu) | ((rank >> (8 * d)) & 0xFFu);
        std::memcpy(&v.uv[d], &bits, sizeof(bits));
    }
    for (int d = 0; d < 3; d++) {
        v.color[d] = static_cast<std::uint8_t>(std::clamp(c.colour[d] * f * rgb[d], 0.0f, 255.0f));
    }
    v.color[3] = c.colour[3];
    return v;
}

// A flower's head (a five-petal star, facing up and a little out) or a mushroom's cap (a low dome) at `top`.
void AddHead(const float top[3], float radius, float rise, float tilt_x, float tilt_z, const float lit[3], const Clump &c,
             const float rgb[3], float bright, int petals, std::vector<gfx::Vertex3D> &vertices, std::vector<uint32_t> &indices) {
    const uint32_t centre = static_cast<uint32_t>(vertices.size());
    const float    up[3] = {top[0], top[1] + rise, top[2]};
    const float    centre_rgb[3] = {std::min(1.0f, rgb[0] * 0.6f + 0.45f), std::min(1.0f, rgb[1] * 0.6f + 0.42f), rgb[2] * 0.4f};
    vertices.push_back(Vert(up, lit, c, petals == 5 ? centre_rgb : rgb, bright));
    const int rim = petals * 2;
    for (int k = 0; k < rim; k++) {
        const float a = k * 6.2831853f / rim;
        const float r = petals == 5 ? (k & 1 ? radius * 0.35f : radius) : radius;
        const float p[3] = {top[0] + std::cos(a) * r, top[1] + std::cos(a) * r * tilt_x + std::sin(a) * r * tilt_z, top[2] + std::sin(a) * r};
        vertices.push_back(Vert(p, lit, c, rgb, bright * (petals == 5 ? 1.0f : 0.75f)));
    }
    for (int k = 0; k < rim; k++) {
        indices.insert(indices.end(), {centre, centre + 1 + k, centre + 1 + (k + 1) % rim});
    }
}

// The cosine and sine of an angle from 0 to a full turn, to a millionth.
std::array<float, 2> Turned(float angle) {
    const int   quarter = static_cast<int>(angle * 0.63661977f + 0.5f);
    const float x = angle - quarter * 1.5707963f, xx = x * x;
    const float c = 1.0f - xx * (0.5f - xx * (1.0f / 24.0f - xx * (1.0f / 720.0f - xx / 40320.0f)));
    const float n = x * (1.0f - xx * (1.0f / 6.0f - xx * (1.0f / 120.0f - xx / 5040.0f)));
    switch (quarter & 3) {
    case 0: return {c, n};
    case 1: return {-n, c};
    case 2: return {-c, -n};
    default: return {n, -c};
    }
}

// Appends a clump's blades (those of `group` of two, or all for -1): a few segments up a curve, coloured from the
// ground's colour where it stands (or the kind's own), darker low down; flowers and mushrooms get their heads.
void AddClump(const Clump &c, const Kind &k, const Motion &motion, int group, float detail, float widen, float fade,
              std::vector<gfx::Vertex3D> &vertices, std::vector<uint32_t> &indices) {
    const float n[3] = {0.0f, 1.0f, 0.0f}; // blades grow straight up (the ground is y up)
    float       lit[3] = {c.n[0], c.n[1], c.n[2]};
    if (!c.normal_known || lit[1] < 0.0f) {
        lit[0] = 0.0f;
        lit[1] = 1.0f;
        lit[2] = 0.0f;
    }
    const float scale = motion.scale;
    const float gust = motion.gust >= 0.0f ? motion.gust : Gust(motion.time, c.p, motion.wind, scale);
    float       away[3] = {}, press = 0.0f;
    if (motion.push_radius > 0.0f) {
        const float v[3] = {c.p[0] - motion.player[0], 0.0f, c.p[2] - motion.player[2]};
        const float dist = std::sqrt(v[0] * v[0] + v[2] * v[2]);
        if (dist < motion.push_radius && std::fabs(c.p[1] - motion.player[1]) < motion.push_radius) {
            press = 1.0f - dist / motion.push_radius;
            press *= press * (2.0f - press);
            if (dist > 1e-4f) {
                away[0] = v[0] / dist;
                away[2] = v[2] / dist;
            }
        }
    }
    // A clump's own colour: the ground's (through its texture), or the kind's; heads one of the kind's.
    std::uint32_t pick = c.seed ^ 0xa511e9b3u;
    // (Untextured, a vertex's colour is 255 for full, not 128 as under a texture: the kind's colours count double.)
    const float   unit = k.coloured ? 2.0f : 1.0f;
    const Rgb     own = k.coloured ? Rgb{k.colour[0] * unit, k.colour[1] * unit, k.colour[2] * unit} : Rgb{1.0f, 1.0f, 1.0f};
    Rgb           head = k.heads.empty() ? own : k.heads[static_cast<std::size_t>(Unit(pick) * k.heads.size()) % k.heads.size()];
    if (!k.heads.empty()) {
        head = {head[0] * unit, head[1] * unit, head[2] * unit};
    }
    const bool    simple = detail < 0.75f;
    const int     blades = k.shape == kMushrooms ? std::max(1, static_cast<int>(std::lround(k.blades * std::max(detail, 0.34f))))
                                                 : std::max(1, static_cast<int>(std::lround(k.blades * detail)));
    std::uint32_t state_seed = c.seed;
    for (int blade = 0; blade < blades; blade++) {
        const float angle = Unit(state_seed) * 6.2831853f;
        const float radius = std::sqrt(Unit(state_seed)) * k.spread / scale;
        const float tall = Unit(state_seed);
        const float height = k.height * (0.45f + 0.95f * tall * tall) * fade * c.grow / scale;
        const float width = k.width * (0.7f + 0.6f * Unit(state_seed)) / scale * (simple ? 1.6f : 1.0f) * widen;
        const float facing = Unit(state_seed) * 6.2831853f;
        const float lean_amount = (0.15f + 0.35f * Unit(state_seed)) * k.lean;
        const float lean_angle = k.lean > 1.2f ? angle : Unit(state_seed) * 6.2831853f; // leaning out, a tuft's way
        const float phase = Unit(state_seed) * 6.2831853f;
        const float shade = 0.82f + 0.36f * Unit(state_seed);
        if (group >= 0 && (blade & 1) != group) {
            continue;
        }
        float root[3], side[3], bend[3];
        const auto [root_x, root_z] = Turned(angle);
        root[0] = c.p[0] + root_x * radius;
        root[1] = c.p[1];
        root[2] = c.p[2] + root_z * radius;
        if (k.shape == kMushrooms) { // a tapered stem, a domed cap leaning a little, dark gills under it
            const int   sides = simple ? 5 : 9;
            const float h = height * 0.75f, cap = k.width * 3.0f * (0.7f + 0.6f * tall) / scale * widen;
            const float stem = cap * 0.2f;
            const float tilt_x = (Unit(state_seed) - 0.5f) * 0.35f, tilt_z = (Unit(state_seed) - 0.5f) * 0.35f;
            const float stem_rgb[3] = {own[0] * shade, own[1] * shade, own[2] * shade};
            const float gill_rgb[3] = {head[0] * 0.45f, head[1] * 0.40f, head[2] * 0.38f};
            const float top[3] = {root[0] + tilt_x * h, root[1] + h, root[2] + tilt_z * h};
            auto ring = [&](const float centre[3], float r, float y, float f, const float rgb[3], float ny) {
                const uint32_t at = static_cast<uint32_t>(vertices.size());
                for (int k2 = 0; k2 < sides; k2++) {
                    const float a = (k2 + 0.5f * (blade & 1)) * 6.2831853f / sides, ca = std::cos(a), sa = std::sin(a);
                    const float p[3] = {centre[0] + ca * r + tilt_x * (y - centre[1]), y, centre[2] + sa * r + tilt_z * (y - centre[1])};
                    float       nn[3] = {ca, ny, sa};
                    Normalize(nn);
                    vertices.push_back(Vert(p, nn, c, rgb, f));
                }
                return at;
            };
            auto band = [&](uint32_t lo, uint32_t hi) {
                for (int k2 = 0; k2 < sides; k2++) {
                    const uint32_t a = lo + k2, b = lo + (k2 + 1) % sides, d = hi + k2, e = hi + (k2 + 1) % sides;
                    indices.insert(indices.end(), {a, b, d, b, e, d});
                }
            };
            auto fan = [&](uint32_t rim, const float p[3], const float nn[3], const float rgb[3], float f) {
                const uint32_t centre = static_cast<uint32_t>(vertices.size());
                vertices.push_back(Vert(p, nn, c, rgb, f));
                for (int k2 = 0; k2 < sides; k2++) {
                    indices.insert(indices.end(), {centre, rim + k2, rim + (k2 + 1) % sides});
                }
            };
            // The stem: a little sunk into the ground, wider and darker at its foot.
            const float foot[3] = {root[0], root[1] - h * 0.08f, root[2]};
            const uint32_t s0 = ring(foot, stem * 1.25f, foot[1], k.base, stem_rgb, 0.0f);
            const uint32_t s1 = ring(foot, stem * 0.85f, top[1], k.tip * 0.9f, stem_rgb, 0.0f);
            band(s0, s1);
            // The cap: rim, shoulder, crown; the gills underneath, darker.
            const float  crown[3] = {top[0], top[1] + cap * 0.55f, top[2]};
            const float  cap_rgb[3] = {head[0] * shade, head[1] * shade, head[2] * shade};
            const float  up_n[3] = {0.0f, 1.0f, 0.0f}, down_n[3] = {0.0f, -1.0f, 0.0f};
            const uint32_t rim = ring(top, cap, top[1] - cap * 0.05f, k.tip * 0.8f, cap_rgb, 0.3f);
            const uint32_t shoulder = ring(top, cap * 0.72f, top[1] + cap * 0.38f, k.tip, cap_rgb, 1.2f);
            band(rim, shoulder);
            fan(shoulder, crown, up_n, cap_rgb, k.tip * 1.05f);
            const uint32_t under = ring(top, cap * 0.97f, top[1] - cap * 0.07f, 1.0f, gill_rgb, -1.0f);
            fan(under, top, down_n, gill_rgb, 0.8f);
            continue;
        }
        const auto [face_x, face_z] = Turned(facing);
        const auto [lean_x, lean_z] = Turned(lean_angle);
        side[0] = -face_z * width * 0.5f;
        side[1] = 0.0f;
        side[2] = face_x * width * 0.5f;
        const float flutter = motion.flutter ? 0.10f * std::sin(motion.time * 5.3f + phase) * k.sway : 0.0f;
        for (int d = 0; d < 3; d++) {
            const float lean = (d == 0 ? lean_x : d == 2 ? lean_z : 0.0f) * lean_amount * height;
            bend[d] = lean + motion.wind[d] * height * (gust * 0.55f * k.sway + flutter) + away[d] * press * height * 1.1f;
        }
        const float bend_length = std::sqrt(bend[0] * bend[0] + bend[1] * bend[1] + bend[2] * bend[2]);
        const float rise = height * std::sqrt(std::max(0.15f, 1.0f - (bend_length * bend_length) / (height * height + 1e-6f))) *
                           (1.0f - 0.45f * press);
        auto point = [&](float s, float out[3]) {
            for (int d = 0; d < 3; d++) {
                out[d] = root[d] + n[d] * rise * s + bend[d] * s * s;
            }
        };
        // Dry drifts: yellower and paler; where the wind presses the blades near the camera, a sheen.
        const float dry = c.dry, sheen = motion.flutter ? 1.0f + 0.14f * (gust - 0.5f) * k.sway : 1.0f;
        auto add = [&](const float p[3], float s) {
            const float f = (k.base + (k.tip - k.base) * s) * shade * (1.0f + 0.10f * dry * s) * sheen;
            // A little greener and less yellow than the ground, more so at the tip: living blades.
            const float rgb[3] = {own[0] * (1.0f - 0.10f * k.green * s) * (1.0f + 0.16f * dry),
                                  own[1] * (1.0f + 0.06f * k.green) * (1.0f - 0.03f * dry),
                                  own[2] * (1.0f - 0.22f * k.green) * (1.0f - 0.35f * dry)};
            vertices.push_back(Vert(p, lit, c, rgb, f));
        };
        const uint32_t first = static_cast<uint32_t>(vertices.size());
        const int      levels = simple ? 1 : 3; // pairs below the tip
        for (int level = 0; level < levels; level++) {
            const float s = level == 0 ? 0.0f : level == 1 ? 0.4f : 0.72f;
            const float half = 1.0f - s * 0.85f;
            float       p[3], l[3], r[3];
            point(s, p);
            for (int d = 0; d < 3; d++) {
                l[d] = p[d] - side[d] * half;
                r[d] = p[d] + side[d] * half;
            }
            add(l, s);
            add(r, s);
        }
        float tip[3];
        point(1.0f, tip);
        add(tip, 1.0f);
        for (int level = 0; level + 1 < levels; level++) {
            const uint32_t q = first + static_cast<uint32_t>(level) * 2;
            indices.insert(indices.end(), {q, q + 1, q + 2, q + 1, q + 3, q + 2});
        }
        const uint32_t last = first + static_cast<uint32_t>(levels - 1) * 2;
        indices.insert(indices.end(), {last, last + 1, last + 2});
        if (k.shape == kFlowers) {
            const float r = k.width * 3.5f * (0.8f + 0.4f * tall) / scale * (simple ? 1.3f : 1.0f);
            AddHead(tip, r, r * 0.25f, bend[0] / (height + 1e-6f), bend[2] / (height + 1e-6f), lit, c, head.data(), 1.0f * shade,
                    simple ? 3 : 5, vertices, indices);
        }
    }
}

// m = a * b, column-major 4x4.
void Mul(const float a[16], const float b[16], float m[16]) {
    for (int c = 0; c < 4; c++) {
        for (int r = 0; r < 4; r++) {
            m[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
        }
    }
}

float Wrap(float a, float m) {
    return a - m * std::floor(a / m);
}

// The town's air, around the camera (object space of the ground; `right` and `up` the camera's, scaled by world
// units). Each mote is where its seed and the time put it: nothing is kept between frames.
void AddMotes(const Motes &m, std::size_t index, const GrassField &field, const float camera[3], float ground_y, bool ground_known, const float right[3],
              const float up[3],
              const float wind[3], float scale, float time, std::vector<gfx::Vertex3D> &vertices, std::vector<uint32_t> &indices) {
    const float box = m.radius / scale, low = m.low / scale, span = (m.high - m.low) / scale;
    for (int i = 0; i < m.count; i++) {
        std::uint32_t s = Hash(static_cast<std::uint32_t>(i) * 0x9e3779b9u + static_cast<std::uint32_t>(index) * 0x85ebca6bu + 0x1234u);
        float         u1 = Unit(s), u2 = Unit(s), u3 = Unit(s);
        const float   u4 = Unit(s), u5 = Unit(s);
        float         bird_heading = 0.0f;
        const Rgb    &rgb = m.colours[static_cast<std::size_t>(u5 * m.colours.size()) % m.colours.size()];
        const float   ph = u4 * 6.2831853f;
        float         dx = 0.0f, dz = 0.0f, y = low + span * u3, size = m.size / scale, bright = 1.0f, stretch = 0.0f;
        const float   v = m.speed / scale;
        switch (m.type) {
        case kPollen: // drifting with the wind, bobbing
            dx = wind[0] * v * time + std::sin(time * 0.31f + ph) * 3.0f / scale;
            dz = wind[2] * v * time + std::cos(time * 0.27f + ph * 1.3f) * 3.0f / scale;
            y += std::sin(time * 0.6f + ph) * 1.5f / scale;
            bright = 1.15f;
            break;
        case kFireflies: { // wandering low, blinking
            dx = std::sin(time * 0.21f * (1.0f + u5) + ph) * v * 4.0f + std::sin(time * 0.9f + ph * 2.0f) * v * 0.6f;
            dz = std::cos(time * 0.17f * (1.0f + u4) + ph) * v * 4.0f + std::cos(time * 0.8f + ph * 3.0f) * v * 0.6f;
            y += std::sin(time * 0.5f + ph) * 2.0f / scale;
            const float blink = std::max(0.0f, std::sin(time * (0.9f + u2 * 0.8f) + ph * 3.0f));
            size *= 0.35f + 0.65f * blink * blink;
            bright = 0.6f + 1.4f * blink * blink;
            break;
        }
        case kDust: // streaks blown along the ground
            dx = wind[0] * v * time * (0.7f + 0.6f * u4);
            dz = wind[2] * v * time * (0.7f + 0.6f * u4);
            y += std::sin(time * 2.0f + ph) * 0.4f / scale;
            stretch = 4.0f;
            bright = 1.1f;
            break;
        case kSpores: // rising slowly, starting again below
            y = low + Wrap(span * u3 + v * time * (0.6f + 0.8f * u4), span);
            dx = std::sin(time * 0.4f + ph) * 2.0f / scale;
            dz = std::cos(time * 0.35f + ph) * 2.0f / scale;
            bright = 1.7f;
            break;
        case kButterflies: // loops about a place, zig-zagging and bobbing as it flutters
            dx = std::sin(time * 0.23f * (1.0f + u4) + ph) * v * 2.0f + std::sin(time * 3.1f + ph * 2.0f) * 0.6f / scale;
            dz = std::sin(time * 0.31f * (1.0f + u5) + ph * 1.7f) * v * 2.0f + std::sin(time * 2.7f + ph * 3.0f) * 0.6f / scale;
            y += (std::sin(time * 1.3f + ph) * 1.2f + std::sin(time * 3.7f + ph * 4.0f) * 0.4f) / scale;
            break;
        case kBirds: { // flocks of up to 8 wheeling in wide circles, drifting across the sky
            std::uint32_t f = Hash(static_cast<std::uint32_t>(i / 8) * 0x27d4eb2du + static_cast<std::uint32_t>(index) * 0x165667b1u + 0x77u);
            u1 = Unit(f);
            u2 = Unit(f);
            const float fy = Unit(f), fph = Unit(f) * 6.2831853f, turn = Unit(f) < 0.5f ? -1.0f : 1.0f;
            const float circle = (30.0f + 40.0f * Unit(f)) / scale, w = v / circle * turn; // radians a second
            const float a = time * w + fph, drift = v * 0.3f * time;
            dx = std::cos(a) * circle + std::cos(fph) * drift + (u4 - 0.5f) * 14.0f / scale;
            dz = std::sin(a) * circle + std::sin(fph) * drift + (u5 - 0.5f) * 14.0f / scale;
            y = low + span * (fy * 0.8f + u3 * 0.2f) + std::sin(time * 0.4f + ph) * 2.0f / scale;
            bird_heading = std::atan2(std::cos(a) * w * circle + std::sin(fph) * v * 0.3f, -std::sin(a) * w * circle + std::cos(fph) * v * 0.3f);
            break;
        }
        default:
            break;
        }
        // In a box of 2R around the camera, wrapping, so the air never runs out; over the ground where it is (not at
        // the player's height, or they all rise and fall with him).
        float p[3];
        p[0] = camera[0] - box + Wrap(u1 * 2.0f * box + dx - (camera[0] - box), 2.0f * box);
        p[2] = camera[2] - box + Wrap(u2 * 2.0f * box + dz - (camera[2] - box), 2.0f * box);
        float ground = ground_y;
        bool  over = false;
        for (const StripGrass &grass : m.type == kBirds ? std::span<const StripGrass>{} : std::span<const StripGrass>(field.strips)) { // birds: over the player's ground
            const int i = static_cast<int>(std::floor((p[0] - grass.x0) / grass.cell)), j = static_cast<int>(std::floor((p[2] - grass.z0) / grass.cell));
            if (i >= 0 && j >= 0 && i < grass.columns && j < grass.rows) {
                const Cell &cell = grass.cells[static_cast<std::size_t>(j) * grass.columns + i];
                if (cell.end > cell.begin) {
                    ground = (cell.y_lo + cell.y_hi) * 0.5f;
                    over = true;
                    break;
                }
            }
        }
        if (!over && m.type == kFireflies) { // they keep to the growing ground
            continue;
        }
        if (!over && !ground_known && m.type == kButterflies) { // Georama: no Toan, ground_y is only the camera's height
            continue;
        }
        p[1] = ground + y;
        const float ex = p[0] - camera[0], ez = p[2] - camera[2];
        const float edge = std::clamp((box - std::sqrt(ex * ex + ez * ez)) / (box * 0.25f), 0.0f, 1.0f); // no popping at the box's edge
        size *= edge;
        if (m.type == kButterflies) {
            const float ey = p[1] - camera[1], near = std::sqrt(ex * ex + ey * ey + ez * ez) * scale; // world units
            size *= std::clamp((near - 5.0f) / 8.0f, 0.0f, 1.0f);
            // Fewer the higher the camera over their ground: each gives up somewhere 40-150 up (Georama's is 600+).
            const float above = (camera[1] - ground) * scale, gives_up = 40.0f + 110.0f * Unit(s);
            size *= std::clamp((gives_up - above) / 20.0f, 0.0f, 1.0f);
        }
        if (size <= 1e-5f) {
            continue;
        }
        Clump c{};
        c.colour[0] = c.colour[1] = c.colour[2] = 255; // untextured: 255 is full
        c.colour[3] = 128;
        const float  n[3] = {0.0f, 1.0f, 0.0f};
        const float  lit_rgb[3] = {rgb[0], rgb[1], rgb[2]};
        const uint32_t first = static_cast<uint32_t>(vertices.size());
        if (m.type == kButterflies) { // a thin dark body and four rounded wings, beating, now and then gliding
            const float fx = std::cos(time * 0.23f * (1.0f + u4) + ph) * (1.0f + u4) * 0.23f;
            const float fz = std::cos(time * 0.31f * (1.0f + u5) + ph * 1.7f) * (1.0f + u5) * 0.31f;
            const float heading = std::atan2(fz, fx) + std::sin(time * 2.3f + ph * 3.0f) * 0.35f;
            const float hx = std::cos(heading), hz = std::sin(heading), sx = -hz, sz = hx; // ahead, and its right
            const float glide = std::clamp((std::sin(time * 0.9f + ph * 2.3f) - 0.55f) * 4.0f, 0.0f, 1.0f);
            const float stroke = time * 15.0f + ph * 5.0f;
            // wings from a little below level to nearly closed above; held in a shallow V when gliding
            const float angle = (-0.35f + 1.45f * (0.5f + 0.5f * std::sin(stroke))) * (1.0f - glide) + 0.2f * glide;
            const float ca = std::cos(angle), sa = std::sin(angle);
            const float b[3] = {p[0], p[1] - std::cos(stroke) * size * 0.15f * (1.0f - glide), p[2]}; // lifts on the down-stroke
            const float dark[3] = {0.10f, 0.08f, 0.07f};
            // (along the body, out from it) in sizes: the outline from the root round the tip and back
            // (the hind wing tucks under the fore wing's back edge, as a real one does)
            static constexpr float kFore[7][2] = {{0.12f, 0.06f}, {0.40f, 0.26f}, {0.52f, 0.58f}, {0.46f, 0.90f},
                                                  {0.24f, 1.00f}, {0.00f, 0.84f}, {-0.14f, 0.46f}};
            static constexpr float kHind[7][2] = {{0.10f, 0.36f}, {-0.04f, 0.66f}, {-0.24f, 0.80f}, {-0.46f, 0.70f},
                                                  {-0.54f, 0.42f}, {-0.38f, 0.14f}, {-0.12f, 0.04f}};
            for (int w = -1; w <= 1; w += 2) {
                const float n[3] = {-sx * w * sa, ca, -sz * w * sa}; // the wing's face, for the light
                auto at = [&](float along, float out, float q[3]) {
                    q[0] = b[0] + (hx * along + sx * w * out * ca) * size;
                    q[1] = b[1] + out * sa * size;
                    q[2] = b[2] + (hz * along + sz * w * out * ca) * size;
                };
                for (int hind = 0; hind < 2; hind++) {
                    const float(*outline)[2] = hind ? kHind : kFore;
                    const float root[2] = {hind ? -0.10f : 0.04f, 0.12f};
                    const float tone = hind ? 0.9f : 1.0f, margin = hind ? 0.5f : 0.65f;
                    float rgb_root[3], rgb_mid[3], rgb_rim[3];
                    for (int d = 0; d < 3; d++) { // darker at the root, the colour across the wing, a dark edge
                        rgb_root[d] = rgb[d] * 0.55f * tone;
                        rgb_mid[d] = rgb[d] * tone;
                        rgb_rim[d] = (rgb[d] * (1.0f - margin) + dark[d] * margin) * tone;
                    }
                    const uint32_t f = static_cast<uint32_t>(vertices.size());
                    float q[3];
                    at(root[0], root[1], q);
                    vertices.push_back(Vert(q, n, c, rgb_root, 1.0f));
                    for (int k = 0; k < 7; k++) { // an inner ring, 70% of the way out, then the rim
                        at(root[0] + (outline[k][0] - root[0]) * 0.7f, root[1] + (outline[k][1] - root[1]) * 0.7f, q);
                        vertices.push_back(Vert(q, n, c, rgb_mid, 1.0f));
                        at(outline[k][0], outline[k][1], q);
                        vertices.push_back(Vert(q, n, c, rgb_rim, 1.0f));
                    }
                    for (int k = 0; k < 7; k++) {
                        const uint32_t i0 = f + 1 + k * 2, i1 = f + 1 + (k + 1) % 7 * 2;
                        indices.insert(indices.end(), {f, i0, i1});
                        if (k < 6) { // no edge along the body
                            indices.insert(indices.end(), {i0, i0 + 1, i1 + 1, i0, i1 + 1, i1});
                        }
                    }
                }
            }
            // The body: a thin dark spindle, crossed so it shows from the side too.
            const float up_n[3] = {0.0f, 1.0f, 0.0f};
            const float body = size * 0.06f;
            const float head[3] = {b[0] + hx * size * 0.38f, b[1], b[2] + hz * size * 0.38f};
            const float tail[3] = {b[0] - hx * size * 0.45f, b[1], b[2] - hz * size * 0.45f};
            const float l[3] = {b[0] - sx * body, b[1], b[2] - sz * body}, r[3] = {b[0] + sx * body, b[1], b[2] + sz * body};
            const float t[3] = {b[0], b[1] + body, b[2]}, d[3] = {b[0], b[1] - body, b[2]};
            const uint32_t f = static_cast<uint32_t>(vertices.size());
            for (const float *q : {head, tail, l, r, t, d}) {
                vertices.push_back(Vert(q, up_n, c, dark, 1.0f));
            }
            indices.insert(indices.end(), {f, f + 2, f + 1, f, f + 1, f + 3, f, f + 4, f + 1, f, f + 1, f + 5});
            continue;
        }
        if (m.type == kBirds) { // a dark swept "m" seen from below: two bent wings beating, now and then gliding
            const float hx = std::cos(bird_heading), hz = std::sin(bird_heading), sx = -hz, sz = hx;
            const float glide = std::clamp((std::sin(time * 0.5f + ph * 2.1f) - 0.2f) * 3.0f, 0.0f, 1.0f);
            const float beat = std::sin(time * 9.0f + ph * 7.0f) * (1.0f - glide);
            const float inner = 0.15f + 0.45f * beat, outer = -0.1f + 0.8f * beat; // wing rise, per unit of span
            const float bank = std::sin(time * 0.7f + ph) * 0.15f;
            const float wing_n[3] = {0.0f, 1.0f, 0.0f};
            const float body_rgb[3] = {rgb[0] * 0.8f, rgb[1] * 0.8f, rgb[2] * 0.8f};
            auto at = [&](float along, float out, float rise, float q[3]) {
                q[0] = p[0] + (hx * along + sx * out) * size;
                q[1] = p[1] + (rise + out * bank) * size;
                q[2] = p[2] + (hz * along + sz * out) * size;
            };
            const uint32_t f = static_cast<uint32_t>(vertices.size());
            float q[3];
            at(0.35f, 0.0f, 0.0f, q); // beak
            vertices.push_back(Vert(q, wing_n, c, body_rgb, 1.0f));
            at(-0.45f, 0.0f, 0.0f, q); // tail
            vertices.push_back(Vert(q, wing_n, c, body_rgb, 1.0f));
            for (int side = -1; side <= 1; side += 2) {
                // root front, elbow (swept forward), tip (swept back), root back
                at(0.15f, side * 0.08f, 0.0f, q);
                vertices.push_back(Vert(q, wing_n, c, lit_rgb, 1.0f));
                at(0.12f, side * 0.5f, inner * 0.5f, q);
                vertices.push_back(Vert(q, wing_n, c, lit_rgb, 1.0f));
                at(-0.25f, side * 1.0f, inner * 0.5f + outer * 0.5f, q);
                vertices.push_back(Vert(q, wing_n, c, lit_rgb, 1.0f));
                at(-0.15f, side * 0.08f, 0.0f, q);
                vertices.push_back(Vert(q, wing_n, c, lit_rgb, 1.0f));
            }
            indices.insert(indices.end(), {f, f + 2, f + 1, f, f + 1, f + 6}); // the body
            for (uint32_t w = f + 2; w <= f + 6; w += 4) { // each wing: root, elbow, tip
                indices.insert(indices.end(), {w, w + 1, w + 3, w + 1, w + 2, w + 3});
            }
            continue;
        }
        // A small hexagon facing the camera (a streak along the wind for blown sand).
        const float centre_rgb[3] = {std::min(2.0f, rgb[0] * 1.2f), std::min(2.0f, rgb[1] * 1.2f), std::min(2.0f, rgb[2] * 1.2f)};
        vertices.push_back(Vert(p, n, c, centre_rgb, bright));
        for (int k = 0; k < 6; k++) {
            const float a = k * 1.0471976f, ca = std::cos(a) * size, sa = std::sin(a) * size;
            float       q[3];
            for (int d = 0; d < 3; d++) {
                q[d] = p[d] + right[d] * ca + up[d] * sa + (stretch > 0.0f ? wind[d] * ca * stretch : 0.0f);
            }
            vertices.push_back(Vert(q, n, c, lit_rgb, bright * 0.8f));
        }
        for (int k = 0; k < 6; k++) {
            indices.insert(indices.end(), {first, first + 1 + k, first + 1 + (k + 1) % 6});
        }
    }
}

// ---- Flocks that come down near the player (kFlock) ----

// The height of cover c at world (x, z), if (x, z) is over it.
bool CoverHeight(const Cover &c, float x, float z, float &y) {
    if (x < c.lo[0] || x > c.hi[0] || z < c.lo[1] || z > c.hi[1]) {
        return false;
    }
    const float d = (c.w[1][0] - c.w[0][0]) * (c.w[2][2] - c.w[0][2]) - (c.w[2][0] - c.w[0][0]) * (c.w[1][2] - c.w[0][2]);
    if (std::fabs(d) < 1e-9f) {
        return false;
    }
    const float a = ((x - c.w[0][0]) * (c.w[2][2] - c.w[0][2]) - (c.w[2][0] - c.w[0][0]) * (z - c.w[0][2])) / d;
    const float b = ((c.w[1][0] - c.w[0][0]) * (z - c.w[0][2]) - (x - c.w[0][0]) * (c.w[1][2] - c.w[0][2])) / d;
    if (a < 0.0f || b < 0.0f || a + b > 1.0f) {
        return false;
    }
    y = c.w[0][1] * (1.0f - a - b) + c.w[1][1] * a + c.w[2][1] * b;
    return true;
}

// The top of the solid flat things (roads, decks, crate tops: the covers) at world (x, z) with heights in [lo, hi],
// or NaN, also when that top is water (a river bed under it is no perch). With g_cover_mutex held.
float CoverTopLocked(float x, float z, float lo, float hi) {
    float best = std::numeric_limits<float>::quiet_NaN();
    bool  wet = false;
    for (const Cover &c : g_covers) {
        float y;
        if (CoverHeight(c, x, z, y) && y >= lo && y <= hi && !(y <= best) && UnderCover(c, x, y, z)) {
            best = y;
            wet = c.water;
        }
    }
    return wet ? std::numeric_limits<float>::quiet_NaN() : best;
}

float CoverTop(float x, float z, float lo, float hi) {
    std::lock_guard lock(g_cover_mutex);
    return CoverTopLocked(x, z, lo, hi);
}

// Somewhere for a flock to come down: on a flat solid thing 35-110 from the player, mostly ahead of the camera.
bool PickSpot(Flock &f, const float player[3], const float ahead[2], float out[3]) {
    std::lock_guard lock(g_cover_mutex);
    std::vector<const Cover *> near;
    for (const Cover &c : g_covers) {
        const float cx = (c.lo[0] + c.hi[0]) * 0.5f - player[0], cz = (c.lo[1] + c.hi[1]) * 0.5f - player[2];
        const float d = std::sqrt(cx * cx + cz * cz), dy = c.w[0][1] - player[1];
        if (!c.water && d > 30.0f && d < 115.0f && dy > -12.0f && dy < 40.0f && (c.hi[0] - c.lo[0]) * (c.hi[1] - c.lo[1]) > 4.0f) {
            near.push_back(&c);
        }
    }
    for (int tries = 0; tries < 40 && !near.empty(); tries++) {
        const Cover &c = *near[static_cast<std::size_t>(Unit(f.rng) * near.size()) % near.size()];
        float a = Unit(f.rng), b = Unit(f.rng);
        if (a + b > 1.0f) {
            a = 1.0f - a;
            b = 1.0f - b;
        }
        const float x = c.w[0][0] + (c.w[1][0] - c.w[0][0]) * a + (c.w[2][0] - c.w[0][0]) * b;
        const float z = c.w[0][2] + (c.w[1][2] - c.w[0][2]) * a + (c.w[2][2] - c.w[0][2]) * b;
        const float dx = x - player[0], dz = z - player[2], d = std::sqrt(dx * dx + dz * dz);
        if (d < 35.0f || d > 110.0f || (tries < 28 && (dx * ahead[0] + dz * ahead[1]) < 0.35f * d)) {
            continue;
        }
        const float y = c.w[0][1] * (1.0f - a - b) + c.w[1][1] * a + c.w[2][1] * b;
        const float top = CoverTopLocked(x, z, y - 0.5f, y + 8.0f); // something lying over it: that, then
        if (top != top) {
            continue; // a see-through texel
        }
        out[0] = x;
        out[1] = top;
        out[2] = z;
        return true;
    }
    return false;
}

void StartFlock(Flock &f, const Motes &m, const float player[3], const float ahead[2], double now, bool log) {
    float centre[3];
    if (!PickSpot(f, player, ahead, centre)) {
        f.next = now + 3.0;
        return;
    }
    const int looks = std::max<int>(1, static_cast<int>(m.colours.size() / 3));
    f.look = static_cast<int>(Unit(f.rng) * looks) % looks;
    const int   n = std::clamp(2 + static_cast<int>(Unit(f.rng) * (m.count - 1)), 1, std::max(1, m.count));
    const float from_angle = Unit(f.rng) * 6.2831853f;
    for (int i = 0; i < n; i++) {
        float spot[3] = {centre[0], centre[1], centre[2]};
        if (i > 0) { // spread about the first, on the same level
            bool found = false;
            for (int tries = 0; tries < 8 && !found; tries++) {
                const float a = Unit(f.rng) * 6.2831853f, r = (1.0f + 0.7f * n) * m.size * 0.6f * (0.3f + 0.7f * Unit(f.rng));
                const float x = centre[0] + std::cos(a) * r, z = centre[2] + std::sin(a) * r;
                const float y = CoverTop(x, z, centre[1] - 1.5f, centre[1] + 1.5f);
                bool        crowded = false;
                for (const GroundBird &o : f.birds) {
                    crowded = crowded || (o.to[0] - x) * (o.to[0] - x) + (o.to[2] - z) * (o.to[2] - z) < m.size * m.size * 0.8f;
                }
                if (y == y && !crowded) {
                    spot[0] = x;
                    spot[1] = y;
                    spot[2] = z;
                    found = true;
                }
            }
            if (!found) {
                continue;
            }
        }
        GroundBird b;
        b.length = m.size * (0.88f + 0.24f * Unit(f.rng));
        b.phase = Unit(f.rng) * 6.2831853f;
        const float a = from_angle + (Unit(f.rng) - 0.5f) * 0.5f, far = 75.0f + 25.0f * Unit(f.rng);
        std::memcpy(b.to, spot, sizeof(spot));
        b.from[0] = spot[0] + std::cos(a) * far;
        b.from[1] = spot[1] + 45.0f + 20.0f * Unit(f.rng);
        b.from[2] = spot[2] + std::sin(a) * far;
        std::memcpy(b.p, b.from, sizeof(b.p));
        b.heading = std::atan2(spot[2] - b.from[2], spot[0] - b.from[0]);
        const float dx = spot[0] - b.from[0], dy = spot[1] - b.from[1], dz = spot[2] - b.from[2];
        b.t0 = now + i * 0.22 + Unit(f.rng) * 0.5;
        b.t1 = b.t0 + std::sqrt(dx * dx + dy * dy + dz * dz) / std::max(m.speed, 1.0f);
        f.birds.push_back(b);
    }
    f.leave = now + (std::getenv("KZ_FLOCK_STAY") != nullptr ? 1e9 : 40.0 + 50.0 * Unit(f.rng)); // (a test: they stay till startled)
    if (log) {
        std::fprintf(stderr, "grass: a flock of %zu (size %.1f) coming down at %.0f %.0f %.0f, landing in %.1f s\n", f.birds.size(), m.size,
                     centre[0], centre[1], centre[2], f.birds.empty() ? 0.0 : f.birds.back().t1 - now);
    }
}

void TakeOff(GroundBird &b, Flock &f, float dir_x, float dir_z, double when) {
    const float a = std::atan2(dir_z, dir_x) + (Unit(f.rng) - 0.5f) * 0.9f, far = 110.0f + 40.0f * Unit(f.rng);
    std::memcpy(b.from, b.p, sizeof(b.from));
    b.to[0] = b.p[0] + std::cos(a) * far;
    b.to[1] = b.p[1] + 60.0f + 35.0f * Unit(f.rng);
    b.to[2] = b.p[2] + std::sin(a) * far;
    b.t0 = when;
    b.t1 = when + 3.6 + Unit(f.rng) * 1.2;
    b.state = GroundBird::kGoing;
}

// A town's flocks (one per motes entry, kFlock ones used), kept apart from its ground's visual, which is made again
// now and then: the birds stay where they are. Gone once the town is left a while.
struct TownFlocks {
    std::vector<Flock> flocks;
    double             seen = -100.0;
};
std::mutex                        g_flock_mutex; // taken before g_cover_mutex
std::map<std::string, TownFlocks> g_flocks;
std::atomic<double>               g_foul_weather{-100.0}; // when the Weather mod last said it rains hard here

// No birds about from 20:00 to 04:00 (the game's night is 21:00-03:00), or while the Weather mod says it rains,
// storms or blows sand.
bool BirdsAway(double now) {
    const float clock = dc::game::NowTime;
    return (clock >= 5.0f && clock < 9.0f) || now - g_foul_weather.load() < 1.0;
}

// A tick of a flock (scene passes only): coming down, hopping and pecking, and off when the player comes close.
void UpdateFlock(Flock &f, const Motes &m, const float player[3], bool player_known, const float ahead[2], double now, bool unwelcome) {
    const bool log = std::getenv("KZ_GRASS_LOG") != nullptr;
    if (player_known) {
        const double dt = now - f.player_time;
        if (dt > 0.03) {
            if (dt < 1.0) {
                const float dx = player[0] - f.player[0], dy = player[1] - f.player[1], dz = player[2] - f.player[2];
                f.speed = f.speed * 0.6f + 0.4f * std::sqrt(dx * dx + dy * dy + dz * dz) / static_cast<float>(dt);
            }
            std::memcpy(f.player, player, sizeof(f.player));
            f.player_time = now;
        }
    }
    if (f.birds.empty()) {
        if (f.next < 0.0) {
            f.next = now + 3.0 + 8.0 * Unit(f.rng);
        } else if (now >= f.next && player_known && !unwelcome) {
            StartFlock(f, m, player, ahead, now, log);
        }
        return;
    }
    // Startled within this of the player (further when he runs or jumps at them), or gone of their own accord.
    const float scare = std::clamp(13.0f + f.speed * 0.15f, 13.0f, 34.0f) + m.size * 2.0f;
    bool        spooked = false;
    for (const GroundBird &b : f.birds) {
        const float dx = b.p[0] - f.player[0], dz = b.p[2] - f.player[2];
        spooked = spooked || (b.state == GroundBird::kDown && player_known && dx * dx + dz * dz < scare * scare &&
                              std::fabs(b.p[1] - f.player[1]) < 25.0f);
    }
    const bool leaving = now > f.leave || unwelcome; // in their own time, or at nightfall or as the rain sets in
    float      away[2] = {std::cos(f.look + 1.0f), std::sin(f.look + 1.0f)}; // leaving calmly: all one way
    if (spooked) {
        float cx = 0.0f, cz = 0.0f;
        for (const GroundBird &b : f.birds) {
            cx += b.p[0] / f.birds.size();
            cz += b.p[2] / f.birds.size();
        }
        const float dx = cx - f.player[0], dz = cz - f.player[2], d = std::max(std::sqrt(dx * dx + dz * dz), 1e-3f);
        away[0] = dx / d;
        away[1] = dz / d;
    }
    bool all_gone = true, took_off = false;
    for (GroundBird &b : f.birds) {
        took_off = took_off || ((spooked || leaving) && (b.state == GroundBird::kDown || b.state == GroundBird::kComing));
        switch (b.state) {
        case GroundBird::kComing:
            if (now >= b.t1) {
                b.state = GroundBird::kDown;
                std::memcpy(b.p, b.to, sizeof(b.p));
                b.move = 0;
                b.next = now + 0.3 + 0.8 * Unit(f.rng);
            } else if (spooked || leaving) { // still in the air: turn away at once
                const float s = static_cast<float>(std::clamp((now - b.t0) / (b.t1 - b.t0), 0.0, 1.0));
                const float h = 1.0f - (1.0f - s) * (1.0f - s);
                for (int d = 0; d < 3; d++) {
                    b.p[d] = b.from[d] + (b.to[d] - b.from[d]) * h;
                }
                if (now < b.t0) {
                    b.state = GroundBird::kGone;
                } else {
                    TakeOff(b, f, away[0], away[1], now);
                }
            }
            break;
        case GroundBird::kDown:
            if (b.move == 2 && now >= b.move_t + 0.26) { // a hop lands
                std::memcpy(b.p, b.to, sizeof(b.p));
                b.move = 0;
            }
            if (spooked || leaving) {
                if (b.move == 2) {
                    std::memcpy(b.p, b.to, sizeof(b.p));
                }
                const float dx = b.p[0] - f.player[0], dz = b.p[2] - f.player[2], d = std::sqrt(dx * dx + dz * dz);
                const double delay = spooked ? std::clamp((d - scare * 0.5f) / scare, 0.0f, 1.0f) * 0.35 + Unit(f.rng) * 0.12
                                             : Unit(f.rng) * 2.5;
                TakeOff(b, f, away[0], away[1], now + delay);
                break;
            }
            if (now >= b.next && b.move != 2) {
                const float r = Unit(f.rng);
                b.move_t = now;
                if (r < 0.42f) { // peck, two or three times
                    b.move = 1;
                    b.next = now + 0.4 + 0.35 * Unit(f.rng);
                } else if (r < 0.75f) { // hop on a little, maybe turning
                    const float h = b.heading + (Unit(f.rng) - 0.5f) * 1.6f, step = b.length * (0.4f + 0.6f * Unit(f.rng));
                    const float x = b.p[0] + std::cos(h) * step, z = b.p[2] + std::sin(h) * step;
                    const float y = CoverTop(x, z, b.p[1] - 1.0f, b.p[1] + 1.0f);
                    b.heading = h;
                    if (y == y) {
                        std::memcpy(b.from, b.p, sizeof(b.from));
                        b.to[0] = x;
                        b.to[1] = y;
                        b.to[2] = z;
                        b.move = 2;
                    } else {
                        b.move = 0;
                    }
                    b.next = now + 0.3 + 0.9 * Unit(f.rng);
                } else { // stand and look about
                    b.move = 0;
                    b.heading += (Unit(f.rng) - 0.5f) * 2.4f;
                    b.next = now + 0.6 + 1.6 * Unit(f.rng);
                }
            }
            break;
        case GroundBird::kGoing:
            if (now >= b.t1) {
                b.state = GroundBird::kGone;
            }
            break;
        default:
            break;
        }
        all_gone = all_gone && b.state == GroundBird::kGone;
    }
    if (log && (took_off || all_gone || now - f.logged > 3.0)) {
        int counts[4] = {};
        for (const GroundBird &b : f.birds) {
            counts[std::clamp(b.state, 0, 3)]++;
        }
        std::fprintf(stderr, "grass: flock %p (size %.1f): %d coming, %d down, %d going, %d gone; player %.0f %.0f %.0f moving %.0f%s\n",
                     static_cast<const void *>(&f), m.size, counts[0], counts[1], counts[2], counts[3], f.player[0], f.player[1], f.player[2],
                     f.speed, spooked ? ", startled" : leaving ? ", leaving" : "");
        f.logged = now;
    }
    if (all_gone) {
        f.birds.clear();
        f.next = now + 12.0 + 22.0 * Unit(f.rng);
    }
}

// The flock's birds as small solid figures (world built, drawn in the ground's object space: `inverse`).
void AddFlock(const Flock &f, const Motes &m, double now, const float *inverse, std::vector<gfx::Vertex3D> &vertices,
              std::vector<uint32_t> &indices) {
    if (m.colours.size() < 3) {
        return;
    }
    const std::size_t look = static_cast<std::size_t>(f.look) * 3 % (m.colours.size() / 3 * 3);
    const Rgb &back = m.colours[look], &belly = m.colours[look + 1], &accent = m.colours[look + 2];
    Clump c{};
    c.colour[0] = c.colour[1] = c.colour[2] = 255; // untextured: 255 is full
    c.colour[3] = 128;
    for (const GroundBird &b : f.birds) {
        if (b.state == GroundBird::kGone || (b.state == GroundBird::kComing && now < b.t0)) {
            continue;
        }
        float       base[3] = {b.p[0], b.p[1], b.p[2]};
        float       heading = b.heading, pitch = 0.0f, size = 1.0f, peck = 0.0f, crouch = 0.0f;
        bool        flying = false, legs = true;
        float       beat = 0.0f, spread = 0.0f; // wings: up-down (-1..1), and 0 folded .. 1 spread
        const float time = static_cast<float>(now);
        if ((b.state == GroundBird::kComing || b.state == GroundBird::kGoing) && now >= b.t0) {
            const float s = static_cast<float>(std::clamp((now - b.t0) / (b.t1 - b.t0), 0.0, 1.0));
            const bool  coming = b.state == GroundBird::kComing;
            const float h = coming ? 1.0f - (1.0f - s) * (1.0f - s) : s * std::sqrt(s);       // slowing down / speeding up
            const float v = coming ? h : 1.0f - (1.0f - s) * (1.0f - s);                       // leaving: up steeply first
            base[0] = b.from[0] + (b.to[0] - b.from[0]) * h;
            base[1] = b.from[1] + (b.to[1] - b.from[1]) * v;
            base[2] = b.from[2] + (b.to[2] - b.from[2]) * h;
            heading = std::atan2(b.to[2] - b.from[2], b.to[0] - b.from[0]);
            flying = true;
            spread = 1.0f;
            const float flare = coming ? std::clamp((s - 0.78f) / 0.22f, 0.0f, 1.0f) : 0.0f;
            const float glide = coming ? std::clamp((std::sin(time * 0.8f + b.phase) + 0.2f) * 2.0f, 0.0f, 1.0f) * (1.0f - flare) *
                                             std::clamp((s - 0.15f) * 5.0f, 0.0f, 1.0f)
                                       : 0.0f;
            const float rate = coming ? 11.0f + 8.0f * flare : 15.0f;
            beat = std::sin(time * rate * (6.2831853f / 4.0f) / (b.length * 0.5f + 0.5f) + b.phase) * (1.0f - glide) + 0.25f * glide;
            pitch = coming ? 0.55f * flare : 0.35f * (1.0f - s);
            legs = coming && flare > 0.4f;
            if (coming && s > 0.97f) { // folding up on touching down
                spread = (1.0f - s) / 0.03f;
            }
            if (!coming) {
                size = 1.0f - std::clamp((s - 0.8f) / 0.2f, 0.0f, 1.0f); // far off: gone by the end
                if (s < 0.08f) {
                    spread = s / 0.08f;
                }
            }
        } else { // on the ground
            if (b.state == GroundBird::kGoing) {
                crouch = 1.0f; // about to go
            }
            if (b.move == 1) {
                const float k = static_cast<float>((now - b.move_t) / 0.16);
                peck = k < 2.5f ? std::max(0.0f, std::sin(3.14159265f * k)) : 0.0f;
            } else if (b.move == 2) {
                const float k = static_cast<float>(std::clamp((now - b.move_t) / 0.26, 0.0, 1.0));
                for (int d = 0; d < 3; d++) {
                    base[d] = b.from[d] + (b.to[d] - b.from[d]) * k;
                }
                base[1] += b.length * 0.3f * std::sin(3.14159265f * k);
                crouch = 0.4f * (1.0f - k);
            }
        }
        if (size <= 0.01f) {
            continue;
        }
        const float L = b.length * size;
        const float fx = std::cos(heading), fz = std::sin(heading), sx = -fz, sz = fx; // ahead, and its right
        const float cp = std::cos(pitch), sp = std::sin(pitch);
        const float look_side = flying ? 0.0f : std::sin(time * 1.3f + b.phase) * std::sin(time * 0.53f + b.phase * 2.0f) * 0.6f;
        auto emit = [&](float along, float rise, float out, float na, float nr, float no, const float rgb[3]) {
            // pitched about the body's middle (nose up)
            const float a = along * cp - (rise - 0.42f) * sp, r = 0.42f + along * sp + (rise - 0.42f) * cp - crouch * 0.12f;
            const float w[3] = {base[0] + (fx * a + sx * out) * L, base[1] + r * L, base[2] + (fz * a + sz * out) * L};
            const float nla = na * cp - nr * sp, nlr = na * sp + nr * cp;
            float       n[3] = {fx * nla + sx * no, nlr, fz * nla + sz * no}, p[3], on[3];
            for (int d = 0; d < 3; d++) {
                p[d] = inverse[d] * w[0] + inverse[4 + d] * w[1] + inverse[8 + d] * w[2] + inverse[12 + d];
                on[d] = inverse[d] * n[0] + inverse[4 + d] * n[1] + inverse[8 + d] * n[2];
            }
            Normalize(on);
            vertices.push_back(Vert(p, on, c, rgb, 1.0f));
            return static_cast<uint32_t>(vertices.size() - 1);
        };
        // A rounded lump along the body's axis (poles front and back), darker on top.
        auto blob = [&](float ca, float cr, float co, float ra, float rr, float ro, const Rgb &top, const Rgb &under) {
            const uint32_t first = static_cast<uint32_t>(vertices.size());
            for (int t = 0; t <= 4; t++) {
                const float th = t * 0.78539816f, ct = std::cos(th), st = std::sin(th);
                const int   around = (t == 0 || t == 4) ? 1 : 6;
                for (int k = 0; k < around; k++) {
                    const float ph = k * 1.0471976f, cf = std::cos(ph), sf = std::sin(ph);
                    const float mix = std::clamp(0.5f + 0.7f * cf * st, 0.0f, 1.0f);
                    const float rgb[3] = {under[0] + (top[0] - under[0]) * mix, under[1] + (top[1] - under[1]) * mix,
                                          under[2] + (top[2] - under[2]) * mix};
                    emit(ca + ct * ra, cr + cf * st * rr, co + sf * st * ro, ct / ra, cf * st / rr, sf * st / ro, rgb);
                }
            }
            for (uint32_t k = 0; k < 6; k++) {
                const uint32_t k1 = (k + 1) % 6;
                indices.insert(indices.end(), {first, first + 1 + k, first + 1 + k1});
                for (uint32_t ring = 0; ring < 2; ring++) {
                    const uint32_t a0 = first + 1 + ring * 6, b0 = a0 + 6;
                    indices.insert(indices.end(), {a0 + k, b0 + k, b0 + k1, a0 + k, b0 + k1, a0 + k1});
                }
                indices.insert(indices.end(), {first + 19, first + 13 + k1, first + 13 + k});
            }
        };
        const Rgb dark_back = {back[0] * 0.78f, back[1] * 0.78f, back[2] * 0.78f};
        const Rgb head_top = {back[0] * 0.9f, back[1] * 0.9f, back[2] * 0.9f};
        // body, neck and head (the head goes down and forward to peck, and turns to look about)
        blob(0.0f, 0.42f, 0.0f, 0.42f, 0.2f, 0.17f, back, belly);
        const float ha = 0.34f + 0.2f * peck, hr = 0.66f - 0.48f * peck + (flying ? -0.06f : 0.0f), ho = look_side * 0.04f;
        blob((0.22f + ha) * 0.5f, (0.5f + hr) * 0.5f, ho * 0.5f, 0.12f, 0.1f, 0.1f, back, belly);
        blob(ha, hr, ho, 0.14f, 0.12f, 0.115f, head_top, belly);
        {   // beak: a little cone forward (down when pecking), the way the head looks
            const float da = std::cos(0.15f + peck * 1.1f) * std::cos(look_side), dr = -std::sin(0.15f + peck * 1.1f),
                        dout = std::sin(look_side) * std::cos(0.15f + peck * 1.1f);
            const float bx = ha + da * 0.11f, by = hr + dr * 0.11f, bo = ho + dout * 0.11f, len = 0.13f;
            const float accent_rgb[3] = {accent[0], accent[1], accent[2]};
            const uint32_t tip = emit(bx + da * len, by + dr * len, bo + dout * len, da, dr, dout, accent_rgb);
            const uint32_t q0 = emit(bx, by + 0.035f, bo, 0.0f, 1.0f, 0.0f, accent_rgb);
            const uint32_t q1 = emit(bx, by - 0.025f, bo - 0.03f, 0.0f, -0.3f, -1.0f, accent_rgb);
            const uint32_t q2 = emit(bx, by - 0.025f, bo + 0.03f, 0.0f, -0.3f, 1.0f, accent_rgb);
            indices.insert(indices.end(), {tip, q0, q1, tip, q2, q0, tip, q1, q2});
        }
        {   // eyes: dark dots on the head's sides
            const float eye[3] = {0.05f, 0.04f, 0.04f};
            for (int w = -1; w <= 1; w += 2) {
                const float ea = ha + 0.06f, er = hr + 0.03f, eo = ho + w * 0.105f, e = 0.028f;
                const uint32_t e0 = emit(ea + e, er, eo, 0.0f, 0.0f, static_cast<float>(w), eye);
                const uint32_t e1 = emit(ea, er + e, eo, 0.0f, 0.0f, static_cast<float>(w), eye);
                const uint32_t e2 = emit(ea - e, er, eo, 0.0f, 0.0f, static_cast<float>(w), eye);
                const uint32_t e3 = emit(ea, er - e, eo, 0.0f, 0.0f, static_cast<float>(w), eye);
                indices.insert(indices.end(), {e0, e1, e2, e0, e2, e3});
            }
        }
        {   // tail: a fan out behind, raised a little as the head goes down
            const float lift = 0.1f * peck + (flying ? -0.05f : 0.0f);
            const float tail[3] = {back[0] * 0.72f, back[1] * 0.72f, back[2] * 0.72f};
            const uint32_t t0 = emit(-0.32f, 0.46f, -0.06f, 0.0f, 1.0f, 0.0f, tail), t1 = emit(-0.32f, 0.46f, 0.06f, 0.0f, 1.0f, 0.0f, tail);
            const uint32_t t2 = emit(-0.72f, 0.52f + lift, 0.13f, 0.0f, 1.0f, 0.0f, tail), t3 = emit(-0.72f, 0.52f + lift, -0.13f, 0.0f, 1.0f, 0.0f, tail);
            indices.insert(indices.end(), {t0, t1, t2, t0, t2, t3});
        }
        for (int w = -1; w <= 1; w += 2) { // wings: folded along the back on the ground, spread and beating in the air
            const float s = spread, o = static_cast<float>(w);
            const float rise_elbow = 0.45f * beat * s, rise_tip = (0.45f * beat + 0.4f * beat) * s;
            // root front, elbow (or shoulder), tip, root back; between folded and spread
            const float fold[4][3] = {{0.18f, 0.58f, 0.15f}, {-0.08f, 0.62f, 0.19f}, {-0.6f, 0.52f, 0.08f}, {-0.16f, 0.66f, 0.04f}};
            const float open[4][3] = {{0.14f, 0.52f, 0.12f}, {0.1f, 0.52f + rise_elbow, 0.6f}, {-0.3f, 0.52f + rise_tip, 1.15f},
                                      {-0.2f, 0.52f, 0.12f}};
            uint32_t q[4];
            for (int k = 0; k < 4; k++) {
                const float a = fold[k][0] + (open[k][0] - fold[k][0]) * s, r = fold[k][1] + (open[k][1] - fold[k][1]) * s;
                const float out = (fold[k][2] + (open[k][2] - fold[k][2]) * s) * o;
                const float rgb[3] = {k == 2 ? dark_back[0] * 0.85f : dark_back[0], k == 2 ? dark_back[1] * 0.85f : dark_back[1],
                                      k == 2 ? dark_back[2] * 0.85f : dark_back[2]};
                q[k] = emit(a, r, out, 0.0f, 1.0f, o * 0.3f * (1.0f - s), rgb);
            }
            indices.insert(indices.end(), {q[0], q[1], q[3], q[1], q[2], q[3]});
        }
        if (legs) { // thin legs down to the ground, crossed so they show from any side
            const float leg[3] = {accent[0] * 0.8f, accent[1] * 0.8f, accent[2] * 0.8f};
            for (int w = -1; w <= 1; w += 2) {
                const float o = w * 0.07f, t = 0.022f, foot = crouch * 0.12f; // the feet stay down as it crouches
                const uint32_t a0 = emit(0.0f, 0.26f, o - t, 0.0f, 0.0f, 1.0f, leg), a1 = emit(0.0f, 0.26f, o + t, 0.0f, 0.0f, 1.0f, leg);
                const uint32_t a2 = emit(0.06f, foot, o + t, 0.0f, 0.0f, 1.0f, leg),
                               a3 = emit(0.06f, foot, o - t, 0.0f, 0.0f, 1.0f, leg);
                const uint32_t b0 = emit(-t, 0.26f, o, 1.0f, 0.0f, 0.0f, leg), b1 = emit(t, 0.26f, o, 1.0f, 0.0f, 0.0f, leg);
                const uint32_t b2 = emit(0.06f + t, foot, o, 1.0f, 0.0f, 0.0f, leg),
                               b3 = emit(0.06f - t, foot, o, 1.0f, 0.0f, 0.0f, leg);
                indices.insert(indices.end(), {a0, a1, a2, a0, a2, a3, b0, b1, b2, b0, b2, b3});
            }
        }
    }
}

} // namespace

GrassField::~GrassField() {
    if (!flat.empty()) {
        std::lock_guard lock(g_cover_mutex);
        ForgetCovers(this);
    }
    for (const StripGrass &grass : strips) {
        for (const std::vector<Cell> *cells : {&grass.cells, &grass.coarse.cells, &grass.far.cells}) {
            for (const Cell &cell : *cells) {
                for (int g = 0; g < 2; g++) {
                    if (cell.mesh[g] != gfx::kNullMesh) {
                        gfx::DestroyMesh(cell.mesh[g]);
                    }
                }
            }
        }
    }
}

void GrassSetFoulWeather(bool foul) {
    if (foul) {
        g_foul_weather = Now();
    }
}

void GrassSetPlayer(const float world[3]) {
    std::lock_guard lock(g_mutex);
    if (std::getenv("KZ_GRASS_LOG") != nullptr && Now() - g_player_time > 5.0) {
        std::fprintf(stderr, "grass: player at %.1f %.1f %.1f\n", world[0], world[1], world[2]);
    }
    std::memcpy(g_player, world, sizeof(g_player));
    g_player_time = Now();
}

namespace {

constexpr int kHands = 8; // that grow squares of plants: the one that draws them, and seven more

// What one hand grows of one of a square's two meshes: clumps [from, to), of a fine cell the small squares [sub, sub_to).
struct Bundle {
    std::size_t                want = 0;
    int                        half = 0, sub = 0, sub_to = 0, parts = 0; // parts: how many make the mesh, at its first
    std::uint32_t              from = 0, to = 0;
    std::vector<gfx::Vertex3D> vertices;
    std::vector<std::uint32_t> indices;
};

double g_grown = 0.0, g_grown_at = 0.0; // seconds lately spent growing plants, paid back at half the speed of the clock

// `work`(0) to `work`(kHands - 1) at once; back when all are done. The drawing thread's own.
void Together(const std::function<void(int)> &work) {
    struct Crew {
        std::mutex                      mutex;
        std::condition_variable         more;
        const std::function<void(int)> *work = nullptr;
        std::atomic<int>                next = kHands, left = 0;
    };
    static Crew &crew = *new Crew; // never freed: the hands may outlive the game
    static const auto take = [] { // the next part, done here; false when none is left
        std::unique_lock lock(crew.mutex);
        if (crew.next >= kHands) {
            return false;
        }
        const int part = crew.next++;
        lock.unlock();
        (*crew.work)(part);
        crew.left--;
        return true;
    };
    [[maybe_unused]] static const bool begun = [] {
        for (int hand = 1; hand < kHands; hand++) {
            std::thread([] {
                for (;;) {
                    // Awake for a moment: after a cut the next ground's squares come at once, and waking takes longer than growing them.
                    for (const double until = Now() + 0.0002; crew.next >= kHands && Now() < until;) {
                        std::this_thread::yield();
                    }
                    if (!take()) {
                        std::unique_lock lock(crew.mutex);
                        crew.more.wait(lock, [] { return crew.next < kHands; });
                    }
                }
            }).detach();
        }
        return true;
    }();
    {
        const std::lock_guard lock(crew.mutex);
        crew.work = &work;
        crew.left = kHands;
        crew.next = 0;
    }
    crew.more.notify_all();
    while (take()) {
    }
    while (crew.left > 0) { // the last parts, in other hands
        std::this_thread::yield();
    }
}

} // namespace

void GrassDraw(const Draw3DVisual &visual, std::size_t first_strip, std::size_t strip_count,
               const gfx::MeshConstants &constants, const gfx::TextureBinding &texture, const gfx::DrawState &state,
               const gfx::MeshTransform &transform) {
    std::shared_ptr<const GrassField> shown = visual.grass;
    if (shown && shown->pending) {
        if (!shown->come.load(std::memory_order_acquire) && shown->before) {
            shown = shown->before;
        } else {
            if (!shown->come.load(std::memory_order_acquire)) {
                if (!shown->awaited) {
                    return;
                }
                Await(*shown);
            }
            shown = shown->later; // grown: its own from here on
            const_cast<Draw3DVisual &>(visual).grass = shown;
        }
    }
    if (!shown) {
        return;
    }
    const double started = Now();
    g_grown = std::max(0.0, g_grown - (started - g_grown_at) * 0.5);
    g_grown_at = started;
    float        distance = 0.0f;
    float        player_world[3];
    bool         player_known = false;
    {
        std::lock_guard lock(g_mutex);
        distance = g_settings.distance;
        std::memcpy(player_world, g_player, sizeof(player_world));
        player_known = started - g_player_time < 1.0;
    }
    const GrassField &self = *shown;
    if (self.strips.empty() && self.motes.empty()) { // grows nothing: may lie on growing ground
        // Once a draw, when the piece with the faces is in it (the game may draw a visual's pieces apart).
        if (!self.flat.empty() && self.cover_strip >= first_strip && self.cover_strip < first_strip + strip_count) {
            NoteCovers(self, transform.model);
        }
        return;
    }
    // The camera and the player in the visual's own space.
    float view_inverse[16], model_inverse[16];
    if (!gfx::InvertAffineTransform(transform.view, view_inverse) || !gfx::InvertAffineTransform(transform.model, model_inverse)) {
        return;
    }
    g_grass_drawn = started;
    ApplyCovers(self, transform.model, model_inverse);
    auto to_object = [&](const float w[3], float out[3]) {
        for (int r = 0; r < 3; r++) {
            out[r] = model_inverse[r] * w[0] + model_inverse[4 + r] * w[1] + model_inverse[8 + r] * w[2] + model_inverse[12 + r];
        }
    };
    // Levels of detail go by the scene's camera. A shadow map's pass (an orthographic view, from the sun) uses the
    // last scene pass's camera: by its own, squares would switch level (and be built again) every pass, and blink.
    const float *mvp = constants.mvp;
    const bool   shadow_pass = std::fabs(mvp[3]) + std::fabs(mvp[7]) + std::fabs(mvp[11]) < 1e-6f;
    float        camera_world[3];
    std::memcpy(camera_world, &view_inverse[12], sizeof(camera_world));
    {
        std::lock_guard lock(g_mutex);
        if (!shadow_pass) {
            std::memcpy(g_camera, camera_world, sizeof(g_camera));
            g_camera_known = true;
        } else if (g_camera_known) {
            std::memcpy(camera_world, g_camera, sizeof(camera_world));
        }
    }
    float camera[3], player[3];
    to_object(camera_world, camera);
    to_object(player_world, player);
    const float *m = transform.model;
    const float  scale = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
    if (scale < 1e-6f) {
        return;
    }
    const float  reach = distance / scale; // object units
    const float  time = static_cast<float>(started);
    // The wind blows along world x and a little z, in the ground's plane (y up).
    float wind[3] = {model_inverse[0] * 0.92f + model_inverse[8] * 0.39f, 0.0f, model_inverse[2] * 0.92f + model_inverse[10] * 0.39f};
    Normalize(wind);
    const float push_radius = 9.0f / scale;

    gfx::MeshConstants grass_constants = constants;
    gfx::DrawState     grass_state = state;
    grass_state.cull = gfx::CullMode::None;
    const gfx::TextureBinding untextured{};
    const gfx::TextureBinding *binding = &texture;

    thread_local std::vector<gfx::Vertex3D> near_vertices;
    thread_local std::vector<uint32_t>      near_indices;
    int built = 0, drawn = 0;
    std::size_t near_count = 0;
    // Full blades (and the player parting them) near the camera; further out, the coarse squares at less detail.
    const float fine_reach = 150.0f / scale, mid_reach = 560.0f / scale;
    // Scene passes: levels go by depth along the view (as mesh.vert's grass fade sees it, in clip w), and over the
    // last half of a level's reach its clumps fade out one by one while the next level's fade in. A shadow pass
    // draws each square at one level, as before.
    constexpr uint32_t kGrassFade = 1u << 20, kReliefBits = 0xFu << 16;
    constexpr float    kAlways = 0.0f, kNever = 1e30f;
    constexpr float    kFadeFrom = 0.5f; // a level fades over the last half of its reach, as mesh.vert's grass fade does
    const bool         fade_lod = !shadow_pass;
    const float        depth_row[4] = {mvp[3], mvp[7], mvp[11], mvp[15]};
    const float depth_scale = std::sqrt(depth_row[0] * depth_row[0] + depth_row[1] * depth_row[1] + depth_row[2] * depth_row[2]);
    // The view's side planes and the camera's plane (w = 0), from the mvp's rows, normalised: a square is in
    // view while its sphere (with the blades' height) is not wholly outside one.
    float planes[5][4];
    for (int p = 0; p < 5; p++) {
        const int   row = p < 2 ? 0 : 1;
        const float sign = p == 4 ? 0.0f : (p % 2 == 0 ? 1.0f : -1.0f);
        float       length = 0.0f;
        for (int c = 0; c < 4; c++) {
            planes[p][c] = mvp[c * 4 + 3] + sign * mvp[c * 4 + row];
            length += c < 3 ? planes[p][c] * planes[p][c] : 0.0f;
        }
        length = std::sqrt(std::max(length, 1e-12f));
        for (float &v : planes[p]) {
            v /= length;
        }
    }
    auto in_view = [&](const float centre[3], float half, const Kind &k) {
        const float r = half + k.height * 1.5f / scale;
        for (const float *p : planes) {
            if (p[0] * centre[0] + p[1] * centre[1] + p[2] * centre[2] + p[3] < -r) {
                return false;
            }
        }
        return true;
    };
    if (!shadow_pass) {
        JudgeCovers(planes, camera, model_inverse, scale, fine_reach, started);
    }
    int waits = 0, holes = 0; // squares drawn as before while their level is built; squares with nothing to draw
    const auto detail_of = [](int level) { return static_cast<float>(level + 1); };
    const auto ready = [](const Cell &cell) { return cell.mesh[0] != gfx::kNullMesh || cell.detail != 0.0f; };
    struct Want {
        const Cell          *cell;
        const std::uint32_t *picks;
        int                  level;
    };
    // The squares' two meshes each, built at their levels: in parts, all hands at once, then put together.
    auto grow = [&](const StripGrass &grass, std::span<const Want> wants) {
        const double               from = Now();
        constexpr std::uint32_t    kPart = 128; // clumps
        static std::vector<Bundle> bundles;     // kept: their room is used again
        std::size_t                count = 0;
        for (std::size_t n = 0; n < wants.size(); n++) {
            const Cell         &cell = *wants[n].cell;
            const int           level = wants[n].level;
            const std::uint32_t all = cell.end - cell.begin;
            const std::uint32_t kept = wants[n].picks ? std::max<std::uint32_t>(1, static_cast<std::uint32_t>(std::ceil(all * kLevels[level].keep))) : all;
            const int           parts = std::clamp(static_cast<int>(kept / kPart), 1, kHands);
            for (int half = 0; half < (level == 0 ? 2 : 1); half++) {
                for (int part = 0; part < parts; part++) {
                    if (count == bundles.size()) {
                        bundles.emplace_back();
                    }
                    Bundle &b = bundles[count++];
                    b.want = n;
                    b.half = half;
                    b.parts = part == 0 ? parts : 0;
                    b.sub = kSubs * part / parts;
                    b.sub_to = kSubs * (part + 1) / parts;
                    b.from = wants[n].picks ? cell.begin + kept * part / parts : cell.sub[b.sub];
                    b.to = wants[n].picks ? cell.begin + kept * (part + 1) / parts : cell.sub[b.sub_to];
                }
            }
        }
        Motion rest;
        rest.scale = scale;
        std::atomic<std::size_t> next = 0;
        Together([&](int) {
            for (std::size_t n = next++; n < count; n = next++) {
                Bundle &b = bundles[n];
                const auto &[cell, picks, level] = wants[b.want];
                b.vertices.clear();
                b.indices.clear();
                int sq = b.sub;
                for (std::uint32_t at = b.from; at < b.to; at++) {
                    while (!picks && cell->sub[sq] <= at && sq < b.sub_to) { // a small square starts
                        cell->sub_index[b.half][sq++] = static_cast<std::uint32_t>(b.indices.size());
                    }
                    const std::uint32_t clump = picks ? picks[at] : at;
                    if (!grass.hidden.empty() && grass.hidden[clump]) {
                        continue; // under a road's dirt, a rug, a yard
                    }
                    AddClump(grass.clumps[clump], grass.kind, rest, level == 0 ? b.half : -1, kLevels[level].detail, kLevels[level].widen, 1.0f, b.vertices,
                             b.indices);
                }
                while (sq < b.sub_to) {
                    cell->sub_index[b.half][sq++] = static_cast<std::uint32_t>(b.indices.size());
                }
            }
        });
        next = 0;
        const auto join = [&](int) { // a mesh's later parts behind its first
            for (std::size_t n = next++; n < count; n = next++) {
                Bundle &mesh = bundles[n];
                for (std::size_t part = n + 1; part < n + mesh.parts; part++) {
                    const Bundle &b = bundles[part];
                    const auto    vertex = static_cast<std::uint32_t>(mesh.vertices.size()), index = static_cast<std::uint32_t>(mesh.indices.size());
                    for (int sq = b.sub; sq < b.sub_to; sq++) {
                        wants[b.want].cell->sub_index[b.half][sq] += index;
                    }
                    mesh.vertices.insert(mesh.vertices.end(), b.vertices.begin(), b.vertices.end());
                    for (const std::uint32_t i : b.indices) {
                        mesh.indices.push_back(vertex + i);
                    }
                }
            }
        };
        if (std::any_of(bundles.begin(), bundles.begin() + static_cast<std::ptrdiff_t>(count), [](const Bundle &b) { return b.parts > 1; })) {
            Together(join);
        }
        for (const Want &want : wants) {
            for (gfx::MeshHandle &mesh : want.cell->mesh) {
                if (mesh != gfx::kNullMesh) {
                    gfx::DestroyMesh(mesh);
                    mesh = gfx::kNullMesh;
                }
            }
            want.cell->count[1] = 0;
            want.cell->detail = detail_of(want.level);
            built++;
        }
        for (std::size_t n = 0; n < count; n++) {
            const Bundle &b = bundles[n];
            const Cell   &cell = *wants[b.want].cell;
            if (b.parts > 0) {
                cell.count[b.half] = cell.sub_index[b.half][kSubs] = static_cast<std::uint32_t>(b.indices.size());
                if (!b.indices.empty()) {
                    cell.mesh[b.half] = gfx::CreateMesh(b.vertices, b.indices);
                }
            }
        }
        g_grown += Now() - from;
    };
    const auto busy = [] { return g_grown > 0.008; }; // after a cut to another camera: the ground covered first
    // A cell's (or a coarse square's) two meshes, built at a level when missing or at another level, while there is
    // time left in this draw (`must`: at least one each draw). True when it can be drawn (maybe the old level, or with
    // nothing to show: all under a house).
    auto build = [&](const StripGrass &grass, const Cell &cell, const std::uint32_t *picks, int level, bool must) {
        cell.used = started;
        if (cell.detail != detail_of(level) && ((!busy() && Now() - started <= 0.0025) || (built == 0 && must))) {
            const Want want{&cell, picks, level};
            grow(grass, {&want, 1});
        }
        return ready(cell);
    };
    // Its meshes drawn, leaned by the wind: a shear about the ground height, less where the ground in it slopes (the
    // roots would slide), shorter as they bend, and shrinking into the ground towards the end of the reach.
    // `appear` and `vanish`: where the level fades in and out (object units; kAlways, kNever), with the reach's own.
    auto draw_static = [&](const StripGrass &grass, const Cell &cell, const std::uint32_t *picks, int level, const float centre[3],
                           float dist, int salt, std::uint64_t skip, float appear, float vanish) {
        const Kind &k = grass.kind;
        if (!build(grass, cell, picks, level, true)) {
            holes++;
            return;
        }
        const float fade = fade_lod ? 1.0f : std::clamp((reach - dist) / (reach * 0.3f), 0.0f, 1.0f);
        if (fade < 0.02f) {
            return;
        }
        if (fade_lod) {
            const float appear_w = appear * depth_scale, vanish_w = std::min(vanish, reach) * depth_scale;
            grass_constants.flags |= kGrassFade;
            std::memcpy(&grass_constants.pad[0], &appear_w, sizeof(float));
            std::memcpy(&grass_constants.pad[1], &vanish_w, sizeof(float));
        }
        const float slope_hold = std::min(1.0f, 2.0f / (std::max(0.0f, cell.y_hi - cell.y_lo) * scale + 1e-3f));
        const float gust = Gust(time, centre, wind, scale);
        for (int g = 0; g < 2; g++) {
            if (cell.mesh[g] == gfx::kNullMesh) {
                continue;
            }
            const float flutter = 0.07f * std::sin(time * (g ? 3.1f : 2.3f) + (salt + g * 5) * 0.9f) * std::min(1.0f, k.sway);
            const float amount = (gust * 0.55f * k.sway + flutter) * 0.85f * slope_hold;
            const float sx = wind[0] * amount * fade, sz = wind[2] * amount * fade;
            const float sy = std::sqrt(std::max(0.3f, 1.0f - amount * amount)) * fade;
            const float y = cell.y_lo;
            const float shear[16] = {1, 0, 0, 0, sx, sy, sz, 0, 0, 0, 1, 0, -sx * y, y * (1.0f - sy), -sz * y, 1};
            gfx::MeshTransform leaned = transform;
            std::memcpy(leaned.local, shear, sizeof(shear));
            Mul(constants.mvp, shear, grass_constants.mvp);
            const float sheen = 1.0f + 0.14f * (gust - 0.5f) * std::min(1.0f, k.sway);
            for (int d = 0; d < 3; d++) {
                grass_constants.diffuse[d] = constants.diffuse[d] * sheen;
                grass_constants.ambient_material[d] = constants.ambient_material[d] * sheen;
            }
            if (skip == 0) {
                gfx::DrawMesh(cell.mesh[g], 0, cell.count[g], grass_constants, *binding, grass_state, &leaned);
                drawn++;
                continue;
            }
            for (int sq = 0; sq < kSubs;) { // the runs of small squares the player is not in
                if (skip & (1ull << sq)) {
                    sq++;
                    continue;
                }
                int to = sq;
                while (to < kSubs && !(skip & (1ull << to))) {
                    to++;
                }
                const uint32_t first = cell.sub_index[g][sq], last = cell.sub_index[g][to];
                if (last > first) {
                    gfx::DrawMesh(cell.mesh[g], first, last - first, grass_constants, *binding, grass_state, &leaned);
                    drawn++;
                }
                sq = to;
            }
        }
    };
    for (const StripGrass &grass : self.strips) {
        if (grass.strip < first_strip || grass.strip >= first_strip + strip_count) {
            continue;
        }
        const Kind &k = grass.kind;
        // Coloured plants draw without the ground's texture; glowing ones without the light.
        binding = k.coloured ? &untextured : &texture;
        grass_constants.flags = (constants.flags | gfx::kMeshVertexColor) & ~kReliefBits;
        if (k.coloured) {
            grass_constants.flags &= ~gfx::kMeshWorldUv;
        }
        if (k.glow) {
            grass_constants.flags &= ~gfx::kMeshLit;
        }
        near_vertices.clear();
        near_indices.clear();
        // A square of a grid: its place, size, and whether it is in reach (and in view).
        auto square_at = [&](const Cell &cell, int i, int j, float size, float centre[3], float &dist, float &half, bool view = true) {
            centre[0] = grass.x0 + (i + 0.5f) * size;
            centre[1] = (cell.y_lo + cell.y_hi) * 0.5f;
            centre[2] = grass.z0 + (j + 0.5f) * size;
            const float dx = centre[0] - camera[0], dy = centre[1] - camera[1], dz = centre[2] - camera[2];
            half = size * 0.7072f + (cell.y_hi - cell.y_lo) * 0.5f;
            dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (fade_lod && view) { // depth along the view, as the fade sees it
                dist = (depth_row[0] * centre[0] + depth_row[1] * centre[1] + depth_row[2] * centre[2] + depth_row[3]) / depth_scale;
            }
            return cell.begin != cell.end && dist - half <= reach && (!view || in_view(centre, half, k));
        };
        auto draw_cell = [&](int i, int j, float vanish) {
            const Cell &cell = grass.cells[static_cast<std::size_t>(j) * grass.columns + i];
            float       c[3], d, h;
            if (!square_at(cell, i, j, grass.cell, c, d, h)) {
                return;
            }
            cell.used = started;
            // Around the player: the small squares near built again every tick, the blades parting.
            std::uint64_t skip = 0;
            const float px = c[0] - player[0], pz = c[2] - player[2];
            if (player_known && std::sqrt(px * px + pz * pz) < push_radius + grass.cell * 0.7072f + k.spread / scale) {
                const float step = grass.cell / kSub;
                Motion      motion;
                std::memcpy(motion.wind, wind, sizeof(wind));
                motion.gust = -1.0f;
                motion.time = time;
                motion.scale = scale;
                std::memcpy(motion.player, player, sizeof(player));
                motion.push_radius = push_radius;
                motion.flutter = true;
                for (int sq = 0; sq < kSubs; sq++) {
                    const float sx = grass.x0 + i * grass.cell + (sq % kSub + 0.5f) * step - player[0];
                    const float sz = grass.z0 + j * grass.cell + (sq / kSub + 0.5f) * step - player[2];
                    if (std::sqrt(sx * sx + sz * sz) >= push_radius + step * 0.7072f + k.spread / scale) {
                        continue;
                    }
                    skip |= 1ull << sq;
                    for (std::uint32_t at = cell.sub[sq]; at < cell.sub[sq + 1]; at++) {
                        if (!grass.hidden.empty() && grass.hidden[at]) {
                            continue;
                        }
                        AddClump(grass.clumps[at], k, motion, -1, 1.0f, 1.0f, 1.0f, near_vertices, near_indices);
                    }
                }
            }
            if (skip != (1ull << kSubs) - 1ull) {
                draw_static(grass, cell, nullptr, 0, c, d, i * 7 + j * 13, skip, kAlways, vanish);
            }
        };
        const float far_size = grass.cell * kFar, mid_size = grass.cell * kCoarse;
        const int   per = kFar / kCoarse;
        const float prebuild = 40.0f / scale; // squares this much short of a finer level get its meshes ready
        // A coarse square's fine cells in view (or a far square's coarse squares beyond the fine reach): all built?
        // `make` builds the missing ones while there is time left.
        auto cells_ready = [&](int ci, int cj, bool make) {
            bool all = true;
            for (int j = cj * kCoarse; j < std::min(grass.rows, (cj + 1) * kCoarse); j++) {
                for (int i = ci * kCoarse; i < std::min(grass.columns, (ci + 1) * kCoarse); i++) {
                    const Cell &cell = grass.cells[static_cast<std::size_t>(j) * grass.columns + i];
                    float       c[3], d, h;
                    if (square_at(cell, i, j, grass.cell, c, d, h) && !(make ? build(grass, cell, nullptr, 0, false) : ready(cell))) {
                        all = false;
                    }
                }
            }
            return all;
        };
        auto squares_ready = [&](int fi, int fj, bool make) {
            bool all = true;
            for (int cj = fj * per; cj < std::min(grass.coarse.rows, (fj + 1) * per); cj++) {
                for (int ci = fi * per; ci < std::min(grass.coarse.columns, (fi + 1) * per); ci++) {
                    const Cell &square = grass.coarse.cells[static_cast<std::size_t>(cj) * grass.coarse.columns + ci];
                    float       mc[3], md, mh;
                    if (!square_at(square, ci, cj, mid_size, mc, md, mh) || md - mh < fine_reach) {
                        continue;
                    }
                    if (!(make ? build(grass, square, grass.coarse.picks.data(), 1, false) : ready(square))) {
                        all = false;
                    }
                }
            }
            return all;
        };
        auto draw_cells = [&](int ci, int cj, float vanish) {
            for (int j = cj * kCoarse; j < std::min(grass.rows, (cj + 1) * kCoarse); j++) {
                for (int i = ci * kCoarse; i < std::min(grass.columns, (ci + 1) * kCoarse); i++) {
                    draw_cell(i, j, vanish);
                }
            }
        };
        // A coarse square (fading out at `vanish`) or, near, its fine cells; where the fine cells fade out, both.
        auto draw_square = [&](int ci, int cj, float vanish) {
            const Cell &square = grass.coarse.cells[static_cast<std::size_t>(cj) * grass.coarse.columns + ci];
            float       mc[3], md, mh;
            if (!square_at(square, ci, cj, mid_size, mc, md, mh)) {
                return;
            }
            const std::uint32_t *picks = grass.coarse.picks.data();
            const int            salt = ci * 7 + cj * 13;
            if (md - mh < fine_reach) {
                // Near: its fine cells; until they are all built, the square as it was.
                if (cells_ready(ci, cj, true) || square.mesh[0] == gfx::kNullMesh) {
                    const bool both = fade_lod && md + mh > fine_reach * kFadeFrom && build(grass, square, picks, 1, true);
                    draw_cells(ci, cj, both ? fine_reach : kNever);
                    if (both) {
                        draw_static(grass, square, picks, 1, mc, md, salt, 0, fine_reach, vanish);
                    }
                } else {
                    waits++;
                    draw_static(grass, square, picks, 1, mc, md, salt, 0, kAlways, vanish);
                }
                return;
            }
            if (md - mh < fine_reach + prebuild) {
                cells_ready(ci, cj, true);
            }
            if (build(grass, square, picks, 1, true) || !cells_ready(ci, cj, false)) {
                draw_static(grass, square, picks, 1, mc, md, salt, 0, fine_reach, vanish);
            } else {
                waits++;
                draw_cells(ci, cj, vanish); // not built yet: its fine cells, still there from when it was nearer
            }
        };
        const int fi0 = std::max(0, static_cast<int>(std::floor((camera[0] - reach * 1.6f - grass.x0) / far_size)));
        const int fi1 = std::min(grass.far.columns - 1, static_cast<int>(std::floor((camera[0] + reach * 1.6f - grass.x0) / far_size)));
        const int fj0 = std::max(0, static_cast<int>(std::floor((camera[2] - reach * 1.6f - grass.z0) / far_size)));
        const int fj1 = std::min(grass.far.rows - 1, static_cast<int>(std::floor((camera[2] + reach * 1.6f - grass.z0) / far_size)));
        // After a cut to another camera most squares in view are missing: grown together, nearest first (see the sort), before
        // the loop below comes to them one by one.
        thread_local std::vector<Want>  wants;
        thread_local std::vector<float> aways; // each want's distance from the camera (object units)
        wants.clear();
        aways.clear();
        const auto want = [&](const Cell &cell, const std::uint32_t *picks, int level, float away) {
            if (cell.detail != detail_of(level)) {
                wants.push_back({&cell, picks, level});
                aways.push_back(away);
            }
        };
        for (int fj = fj0; !shadow_pass && fj <= fj1; fj++) {
            for (int fi = fi0; fi <= fi1; fi++) {
                const Cell &far = grass.far.cells[static_cast<std::size_t>(fj) * grass.far.columns + fi];
                float       c[3], d, h;
                if (!square_at(far, fi, fj, far_size, c, d, h)) {
                    continue;
                }
                if (k.shape == kBlades && d + h > mid_reach * kFadeFrom) {
                    want(far, grass.far.picks.data(), 2, d);
                }
                if (d - h >= mid_reach) {
                    continue;
                }
                for (int cj = fj * per; cj < std::min(grass.coarse.rows, (fj + 1) * per); cj++) {
                    for (int ci = fi * per; ci < std::min(grass.coarse.columns, (fi + 1) * per); ci++) {
                        const Cell &square = grass.coarse.cells[static_cast<std::size_t>(cj) * grass.coarse.columns + ci];
                        if (!square_at(square, ci, cj, mid_size, c, d, h)) {
                            continue;
                        }
                        const bool near = d - h < fine_reach, sparse = near && busy() && !cells_ready(ci, cj, false);
                        if (d + h > fine_reach * kFadeFrom || (sparse && square.mesh[0] == gfx::kNullMesh)) {
                            want(square, grass.coarse.picks.data(), 1, d);
                        }
                        if (!near || sparse) {
                            continue;
                        }
                        for (int j = cj * kCoarse; j < std::min(grass.rows, (cj + 1) * kCoarse); j++) {
                            for (int i = ci * kCoarse; i < std::min(grass.columns, (ci + 1) * kCoarse); i++) {
                                const Cell &cell = grass.cells[static_cast<std::size_t>(j) * grass.columns + i];
                                if (square_at(cell, i, j, grass.cell, c, d, h)) {
                                    want(cell, nullptr, 0, d);
                                }
                            }
                        }
                    }
                }
            }
        }
        // Squares that draw nothing yet first, nearest first: a busy grower grows only the first part each draw, and
        // with the far ones first the ground round the player stayed bare for seconds. Then the rest, the wide ones first.
        thread_local std::vector<std::size_t> order;
        order.resize(wants.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::ranges::stable_sort(order, {}, [&](std::size_t n) {
            return ready(*wants[n].cell) ? std::pair{1, -static_cast<float>(wants[n].level)} : std::pair{0, aways[n]};
        });
        thread_local std::vector<Want> sorted;
        sorted.clear();
        for (const std::size_t n : order) {
            sorted.push_back(wants[n]);
        }
        wants.swap(sorted);
        for (std::size_t at = 0; at < wants.size() && (at == 0 || (!busy() && Now() - started < 0.0025)); at += kHands) {
            grow(grass, std::span(wants).subspan(at, std::min<std::size_t>(kHands, wants.size() - at)));
        }
        for (int fj = fj0; fj <= fj1; fj++) {
            for (int fi = fi0; fi <= fi1; fi++) {
                const Cell &far = grass.far.cells[static_cast<std::size_t>(fj) * grass.far.columns + fi];
                float       centre[3], dist, half;
                if (!square_at(far, fi, fj, far_size, centre, dist, half)) {
                    continue;
                }
                const bool blades = k.shape == kBlades; // flowers and mushrooms: too small to see out there
                if (dist - half >= mid_reach) {
                    if (!blades) {
                        continue;
                    }
                    if (dist - half < mid_reach + prebuild * 2.0f) {
                        squares_ready(fi, fj, true);
                    }
                    if (build(grass, far, grass.far.picks.data(), 2, true) || !squares_ready(fi, fj, false)) {
                        draw_static(grass, far, grass.far.picks.data(), 2, centre, dist, fi * 7 + fj * 13, 0, mid_reach, kNever);
                        continue;
                    }
                    waits++; // not built yet: its coarse squares, still there from when it was nearer
                } else if (blades && dist - half >= fine_reach && far.mesh[0] != gfx::kNullMesh && !squares_ready(fi, fj, true)) {
                    waits++; // its coarse squares are not all built yet: drawn as it was
                    draw_static(grass, far, grass.far.picks.data(), 2, centre, dist, fi * 7 + fj * 13, 0, kAlways, kNever);
                    continue;
                }
                // Its coarse squares; where they fade out, the far square fading in (flowers and mushrooms just go).
                const bool far_too = blades && fade_lod && dist - half < mid_reach && dist + half > mid_reach * kFadeFrom &&
                                     build(grass, far, grass.far.picks.data(), 2, true);
                if (far_too) {
                    draw_static(grass, far, grass.far.picks.data(), 2, centre, dist, fi * 7 + fj * 13, 0, mid_reach, kNever);
                }
                const float vanish = far_too || !blades ? mid_reach : kNever;
                for (int cj = fj * per; cj < std::min(grass.coarse.rows, (fj + 1) * per); cj++) {
                    for (int ci = fi * per; ci < std::min(grass.coarse.columns, (fi + 1) * per); ci++) {
                        draw_square(ci, cj, vanish);
                    }
                }
            }
        }
        // Time left over: the squares in reach but out of view built at their level too (and kept), so turning round
        // shows grass at once instead of building it then.
        for (int fj = fj0; fj <= fj1; fj++) {
            for (int fi = fi0; fi <= fi1; fi++) {
                const Cell &far = grass.far.cells[static_cast<std::size_t>(fj) * grass.far.columns + fi];
                float       centre[3], dist, half;
                if (!square_at(far, fi, fj, far_size, centre, dist, half, false)) {
                    continue;
                }
                if (dist - half >= mid_reach) {
                    if (k.shape == kBlades) {
                        build(grass, far, grass.far.picks.data(), 2, false);
                    }
                    continue;
                }
                for (int cj = fj * per; cj < std::min(grass.coarse.rows, (fj + 1) * per); cj++) {
                    for (int ci = fi * per; ci < std::min(grass.coarse.columns, (fi + 1) * per); ci++) {
                        const Cell &square = grass.coarse.cells[static_cast<std::size_t>(cj) * grass.coarse.columns + ci];
                        float       mc[3], md, mh;
                        if (!square_at(square, ci, cj, mid_size, mc, md, mh, false)) {
                            continue;
                        }
                        if (md - mh >= fine_reach) {
                            build(grass, square, grass.coarse.picks.data(), 1, false);
                            continue;
                        }
                        for (int j = cj * kCoarse; j < std::min(grass.rows, (cj + 1) * kCoarse); j++) {
                            for (int i = ci * kCoarse; i < std::min(grass.columns, (ci + 1) * kCoarse); i++) {
                                const Cell &cell = grass.cells[static_cast<std::size_t>(j) * grass.columns + i];
                                float       c[3], d, h;
                                if (square_at(cell, i, j, grass.cell, c, d, h, false)) {
                                    build(grass, cell, nullptr, 0, false);
                                }
                            }
                        }
                    }
                }
            }
        }
        if (!near_indices.empty()) {
            grass_constants.flags &= ~kGrassFade;
            std::memcpy(grass_constants.mvp, constants.mvp, sizeof(grass_constants.mvp));
            std::memcpy(grass_constants.diffuse, constants.diffuse, sizeof(grass_constants.diffuse));
            std::memcpy(grass_constants.ambient_material, constants.ambient_material, sizeof(grass_constants.ambient_material));
            gfx::DrawMeshImmediate(near_vertices, near_indices, grass_constants, *binding, grass_state, &transform);
            near_count += near_vertices.size();
        }
        // Meshes of cells and squares long out of sight go (a few each draw).
        auto sweep = [&](const std::vector<Cell> &cells, std::size_t &next) {
            for (int n = 0; n < 8 && !cells.empty(); n++) {
                const Cell &cell = cells[next++ % cells.size()];
                if (cell.mesh[0] != gfx::kNullMesh && started - cell.used > 3.0) {
                    for (int g = 0; g < 2; g++) {
                        if (cell.mesh[g] != gfx::kNullMesh) {
                            gfx::DestroyMesh(cell.mesh[g]);
                            cell.mesh[g] = gfx::kNullMesh;
                        }
                    }
                    cell.detail = 0.0f;
                }
            }
        };
        sweep(grass.cells, grass.sweep);
        sweep(grass.coarse.cells, grass.coarse.sweep);
        sweep(grass.far.cells, grass.far.sweep);
    }
    // The town's air, once a frame: with the strip of its main ground.
    const GrassField &field = self;
    if (!field.motes.empty() && field.motes_strip >= first_strip && field.motes_strip < first_strip + strip_count) {
        float right[3], up[3];
        for (int r = 0; r < 3; r++) { // the camera's axes, as directions in object space
            right[r] = model_inverse[r] * view_inverse[0] + model_inverse[4 + r] * view_inverse[1] + model_inverse[8 + r] * view_inverse[2];
            up[r] = model_inverse[r] * view_inverse[4] + model_inverse[4 + r] * view_inverse[5] + model_inverse[8 + r] * view_inverse[6];
        }
        Normalize(right);
        Normalize(up);
        const float ground_y = player_known ? player[1] : camera[1] - 20.0f / scale;
        for (int lit = 0; lit < 2; lit++) { // the glowing air, then the butterflies and birds
            near_vertices.clear();
            near_indices.clear();
            for (std::size_t i = 0; i < field.motes.size(); i++) {
                if (field.motes[i].type == kFlock) { // birds coming down near the player: lit, solid
                    if (lit == 1) {
                        std::lock_guard flock_lock(g_flock_mutex);
                        TownFlocks     &town = g_flocks[field.motes_name];
                        if (town.flocks.size() != field.motes.size() || started - town.seen > 5.0) { // (back) in town
                            town.flocks.assign(field.motes.size(), Flock{});
                            for (std::size_t k = 0; k < town.flocks.size(); k++) {
                                town.flocks[k].rng = Hash(static_cast<std::uint32_t>(k) * 0x9e3779b9u + 0x51u); // the same each visit (where they land still varies)
                            }
                        }
                        town.seen = started;
                        if (!shadow_pass) {
                            float ahead[2] = {player_world[0] - camera_world[0], player_world[2] - camera_world[2]};
                            const float length = std::sqrt(ahead[0] * ahead[0] + ahead[1] * ahead[1]);
                            ahead[0] = length > 1e-3f ? ahead[0] / length : 1.0f;
                            ahead[1] = length > 1e-3f ? ahead[1] / length : 0.0f;
                            UpdateFlock(town.flocks[i], field.motes[i], player_world, player_known, ahead, started, BirdsAway(started));
                        }
                        AddFlock(town.flocks[i], field.motes[i], started, model_inverse, near_vertices, near_indices);
                    }
                    continue;
                }
                const bool solid = field.motes[i].type == kButterflies || field.motes[i].type == kBirds;
                if (solid == (lit == 1)) {
                    AddMotes(field.motes[i], i, field, camera, ground_y, player_known, right, up, wind, scale, time, near_vertices, near_indices);
                }
            }
            if (!near_indices.empty()) {
                gfx::MeshConstants air = constants;
                if (lit) { // in the scene's light and the ground's material, as the flowers are
                    air.flags = (constants.flags | gfx::kMeshVertexColor) & ~kReliefBits & ~gfx::kMeshWorldUv;
                } else {
                    air.flags = gfx::kMeshVertexColor | (constants.flags & gfx::kMeshFog);
                    for (int d = 0; d < 4; d++) { // their own colour, not the ground's material
                        air.diffuse[d] = air.ambient_material[d] = 1.0f;
                    }
                }
                gfx::DrawState air_state = state;
                air_state.cull = gfx::CullMode::None;
                air_state.blend = false;
                air_state.alpha_test = false;
                gfx::DrawMeshImmediate(near_vertices, near_indices, air, untextured, air_state, &transform);
            }
        }
    }
    static std::size_t stat_calls = 0, stat_draws = 0, stat_built = 0, stat_near = 0, stat_waits = 0, stat_holes = 0;
    static double      stat_seconds = 0.0, stat_since = Now();
    static std::set<const void *> stat_visuals;
    stat_visuals.insert(&visual);
    stat_calls++;
    stat_draws += drawn;
    stat_built += built;
    stat_near += near_count;
    stat_waits += waits;
    stat_holes += holes;
    stat_seconds += Now() - started;
    if (std::getenv("KZ_GRASS_LOG") != nullptr && Now() - stat_since > 3.0) {
        std::fprintf(stderr,
                     "grass: %zu calls, %zu cell draws, %zu cells built, %zu near vertices, %.1f ms, in %.1f s, %zu visuals, %zu waits, %zu holes\n",
                     stat_calls, stat_draws, stat_built, stat_near, stat_seconds * 1000.0, Now() - stat_since, stat_visuals.size(), stat_waits,
                     stat_holes);
        stat_visuals.clear();
        stat_calls = stat_draws = stat_built = stat_near = stat_waits = stat_holes = 0;
        stat_seconds = 0.0;
        stat_since = Now();
    }
}

} // namespace dc::render
