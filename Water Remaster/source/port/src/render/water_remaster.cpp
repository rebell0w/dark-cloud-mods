// Water Remaster mod: which of the game's surfaces are water, and what each looks like.
//
// The renderer draws a surface marked here over a copy of the scene (kazarov's gfx/water.cpp and water_remaster.frag).
// The towns' rivers, falls and seas and the dungeons' pools are model strips known by their texture
// (draw3d_visual.cpp); the rippling ponds are CWater (game/water.cpp). KZ_WATER_LOG=1 names each strip once.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "game/editloop.hpp"
#include "game/editmapscript.hpp"
#include "game/savedata.hpp"
#include "game/main.hpp"
#include "game/mainselect.hpp"
#include "gfx/water.hpp"
#include "render/draw3d.hpp"
#include "renderinfo.hpp"
#include "texture.hpp"

namespace dc::render {

using dc::game::RenderInfo;

namespace {

struct Kind {
    std::string_view       texture;
    std::array<uint8_t, 3> shallow, deep;
    float                  clarity, waves;
};

// The colours are the game's own for that water: its texture's light and dark parts.
constexpr Kind kKinds[] = {
    // Not e01b20: the game paints the rivers' beds with it.
    {"e01b22",       {62, 132, 132},  {10, 52, 60},   22.0f, 0.8f }, // the painted current and foam of the towns' rivers
    {"e01b21",       {62, 132, 132},  {10, 52, 60},   22.0f, 0.8f },
    {"e01b23",       {62, 132, 132},  {10, 52, 60},   22.0f, 0.8f },
    {"e02b12",       {66, 138, 126},  {8, 60, 56},    24.0f, 1.0f }, // Matataki's stream and falls
    {"e02b13",       {66, 138, 126},  {8, 60, 56},    24.0f, 1.0f },
    {"e03b07",       {66, 138, 168},  {12, 46, 104},  12.0f, 1.5f }, // the sea at Queens
    {"e03b11",       {70, 150, 136},  {8, 74, 66},    26.0f, 0.9f }, // its canal and falls
    {"e03b12",       {70, 150, 136},  {8, 74, 66},    26.0f, 0.9f },
    {"e03b13",       {70, 150, 136},  {8, 74, 66},    26.0f, 0.9f },
    {"e03b14",       {70, 150, 136},  {8, 74, 66},    26.0f, 0.9f },
    {"e03t16",       {140, 212, 232}, {60, 150, 190}, 30.0f, 0.5f }, // its fountain
    {"d02b16",       {44, 96, 80},    {8, 38, 34},    18.0f, 0.5f }, // Wise Owl Forest
    {"d01b20_a",     {70, 130, 175},  {20, 62, 110},  24.0f, 0.5f },
    {"d01b20_c",     {54, 122, 138},  {12, 54, 74},   22.0f, 0.5f },
    {"d05b16",       {80, 160, 140},  {20, 92, 78},   24.0f, 0.8f },
    {"s0917",        {66, 138, 168},  {12, 46, 104},  12.0f, 1.5f }, // the submarine's sea
    {"i01h04_water", {54, 110, 112},  {12, 46, 50},   16.0f, 0.3f },
    {"s180105",      {62, 132, 132},  {10, 52, 60},   22.0f, 0.6f },
};

// Every layer of a place's water takes one look, or their seams show: the first of these whose texture is loaded.
const Kind &PlaceKind() {
    for (const char *name : {"e03b11", "e02b12", "d02b16"}) {
        if (std::string loaded(name); dc::game::TexManager.GetTextureHandle(loaded.data(), -1) >= 0) {
            return *std::ranges::find(kKinds, std::string_view(name), &Kind::texture);
        }
    }
    return kKinds[0];
}

std::string Lower(std::string_view text) {
    std::string name(text);
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return std::tolower(c); });
    return name;
}

// How soaked the town is with rain, 0..1 (the Weather mod's, patches/with/Weather).
float Soaked() { return 0.0f; }

// How much of the sun the clouds let through, 0..1 (the Weather mod's too).
float SunSeen() { return 1.0f; }

// The tide at Queens, town and docks: how far its sea stands above its usual level, on the hours Fishing Overhaul's fish go
// by (two a day). Six either way: higher floods the docks' low jetties. KZ_TIDE=-1..1 holds it, low to high.
float SeaTide() {
    using namespace dc::game;
    if (mode != GAME_MODE_EDIT || EdInteriorFlag != 0 || (MapNo != 2 && MapNo != 19) || SaveData == nullptr) {
        return 0.0f;
    }
    if (MapNo == 2 && GameMode == ED_MODE_FISHING) { // only the docks are fished at the tide's level
        return 0.0f;
    }
    static const char *held = std::getenv("KZ_TIDE");
    return 6.0f * (held != nullptr && *held != '\0' ? std::clamp(static_cast<float>(std::atof(held)), -1.0f, 1.0f)
                                                    : std::sin(SaveData->GetNowTime() * (2.0f * 3.14159265f / 6.0f)));
}

// Rain washes the banks into rivers and ponds: browner, and nothing shows far down.
void Muddy(gfx::WaterLook &look) {
    constexpr float kShallow[3] = {178.0f, 128.0f, 56.0f}, kDeep[3] = {140.0f, 94.0f, 32.0f};
    const float     mud = Soaked();
    for (int i = 0; i < 3; i++) {
        look.shallow[i] = static_cast<uint8_t>(std::lerp(static_cast<float>(look.shallow[i]), kShallow[i], mud));
        look.deep[i] = static_cast<uint8_t>(std::lerp(static_cast<float>(look.deep[i]), kDeep[i], mud));
    }
    look.clarity *= 1.0f - 0.6f * mud;
}

void Sky(gfx::WaterLook &look, const RenderInfo &info) {
    look.glitter *= SunSeen();
    const bool fog = info.fog_b != 0.0f;
    // shortcut: the sky off the screen is the fog's colour (the horizon the game gives each hour), bluer above, or the
    // room's dim light indoors; read the sky models' own colours if it ever shows.
    const float horizon[3] = {fog ? info.fog_red : info.ambient[0] * 0.5f, fog ? info.fog_green : info.ambient[1] * 0.5f,
                              fog ? info.fog_blue : info.ambient[2] * 0.5f};
    constexpr float kUp[3] = {0.55f, 0.74f, 1.0f};
    for (int i = 0; i < 3; i++) {
        look.horizon[i] = static_cast<uint8_t>(std::clamp(horizon[i], 0.0f, 255.0f));
        look.zenith[i] = static_cast<uint8_t>(look.horizon[i] * (fog ? kUp[i] : 0.7f));
    }
}

// The ground the rivers and ponds drawn since the last sheet lie on: lowest x and z, highest x and z.
constexpr std::array<float, 4> kNowhere = {1e9f, 1e9f, -1e9f, -1e9f};
std::array<float, 4>           g_wet = kNowhere;

// The last open sea drawn: a town sheet level with it lies on the sea, and takes its look (not the canal's teal).
struct Sea {
    const Kind *kind = nullptr;
    float       height = 0.0f;
    int         map = -1;
} g_sea;

} // namespace

// A town's one sheet for all its rivers and ponds goes along with the camera and ends not far from it. The game's faint water
// hides that edge, this one shows it as a line that moves with you: the sheet is drawn out (game/water.cpp) over every river and
// pond just drawn. False when there was none.
bool WaterSheetReach(std::array<float, 4> &reach) {
    reach = std::exchange(g_wet, kNowhere);
    return reach[0] <= reach[2];
}

// The surfaces are drawn by the list's replay, so a picture drawn straight away keeps the game's own water.
bool WaterRemastered() {
    static const bool off = [] {
        const char *text = std::getenv("KZ_WATER");
        return text != nullptr && text[0] == '0';
    }();
    return !off && gfx::Recording() && gfx::CurrentRenderTarget() == gfx::kMainTarget;
}

void WaterStrip(std::string_view texture, gfx::MeshConstants &constants, const float model[4][4], const RenderInfo &info,
                const Draw3DVisual &visual) {
    const std::string name = Lower(texture);
    const Kind *kind = std::ranges::find(kKinds, std::string_view(name), &Kind::texture);
    // Brownboo (map 14) paints its moat's foam, stilt rings and glitter with e02t12-14, which are Matataki's house parts
    // anywhere else: there they are the moat's edging, so the sheet is drawn over the whole moat.
    const bool brownboo = dc::game::MapNo == 14 && (name.starts_with("e02t12") || name.starts_with("e02t13") || name.starts_with("e02t14"));
    if ((kind == std::end(kKinds) && !brownboo) || !WaterRemastered()) {
        return;
    }
    static const bool log = std::getenv("KZ_WATER_LOG") != nullptr;
    if (static std::set<std::pair<std::string, int>> seen; log && seen.emplace(name, static_cast<int>(model[3][0])).second) {
        std::fprintf(stderr, "water: %s at %.0f %.0f %.0f\n", name.c_str(), model[3][0], model[3][1], model[3][2]);
    }
    gfx::WaterLook look;
    if (name.starts_with("e01b2") || brownboo) {
        kind = &PlaceKind();
        look.kind = gfx::WaterLook::Edging;
    }
    // The open sea (big waves) has its own look: stretching the pond sheet over it would paint it the pond's teal.
    if (kind->waves >= 1.4f) {
        g_sea = {kind, model[3][1], dc::game::MapNo};
    }
    for (const gfx::Vertex3D &vertex : visual.vertices) { // (the model's whole, its banks too)
        if (kind->waves >= 1.4f) {
            break;
        }
        const float *at = vertex.position;
        for (int axis : {0, 2}) {
            const float world = model[0][axis] * at[0] + model[1][axis] * at[1] + model[2][axis] * at[2] + model[3][axis];
            g_wet[axis / 2] = std::min(g_wet[axis / 2], world);
            g_wet[axis / 2 + 2] = std::max(g_wet[axis / 2 + 2], world);
        }
    }
    std::ranges::copy(kind->shallow, look.shallow);
    std::ranges::copy(kind->deep, look.deep);
    look.clarity = kind->clarity;
    if (kind->waves < 1.4f && kind->texture != "e03t16") { // not the sea, nor Queens' fountain
        Muddy(look);
    }
    look.waves = kind->waves;
    Sky(look, info);
    gfx::SetWater(constants, model, look);
}

// Moves a strip of the sea with the tide, the game's own water and a shader pack's too, and returns how far it went up. The
// strips of a model (at height y) share constants and transform, so the next one not of the sea goes back.
float WaterLift(std::string_view texture, gfx::MeshConstants &constants, gfx::MeshTransform &transform, float y) {
    float rise = SeaTide();
    if (rise != 0.0f) {
        const Kind *kind = std::ranges::find(kKinds, std::string_view(Lower(texture)), &Kind::texture);
        rise = kind != std::end(kKinds) && kind->waves >= 1.4f ? rise : 0.0f;
    }
    if (const float by = y + rise - transform.model[13]; by != 0.0f) {
        transform.model[13] += by;
        for (int row = 0; row < 4; row++) {
            for (int k = 0; k < 4; k++) {
                constants.mvp[12 + row] += transform.projection[k * 4 + row] * transform.view[4 + k] * by;
            }
        }
    }
    return rise;
}

// A sea another mod lays out to the horizon, as Queens has it (patches/with/World Restoration). False: the game's own water is wanted.
bool WaterWideSea(gfx::MeshConstants &constants, const float model[4][4], const RenderInfo &info) {
    if (!WaterRemastered()) {
        return false;
    }
    const Kind    &kind = *std::ranges::find(kKinds, std::string_view("e03b07"), &Kind::texture);
    gfx::WaterLook look;
    std::ranges::copy(kind.shallow, look.shallow);
    std::ranges::copy(kind.deep, look.deep);
    look.clarity = kind.clarity;
    look.waves = kind.waves;
    look.kind = gfx::WaterLook::Sheet; // it lies on the game's own strips of sea
    Sky(look, info);
    gfx::SetWater(constants, model, look);
    return true;
}

// How far the rivers and ponds stand above their usual level for the rain, or the sea at Queens' docks for the tide. Quarter steps:
// Toan floats on it (patches/with/Modern Movement) and fishes in it, and co-op copies must agree on where he is.
float WaterRise() { return std::round((dc::game::MapNo == 19 ? SeaTide() : Soaked() * 3.0f) * 4.0f) * 0.25f; }

// The same for the picture: smooth, and no rain while fishing, whose float and fish keep to the level the game gave them (the
// sea's is set with the tide, editloop3.cpp, and the clock stands still meanwhile).
float WaterRiseDrawn() {
    if (dc::game::MapNo == 19) {
        return SeaTide();
    }
    return dc::game::GameMode == dc::game::ED_MODE_FISHING ? 0.0f : Soaked() * 3.0f;
}

// A rippling pond (game/water.cpp): the game's teal, tinted as the place tints it (0x80 plain).
void WaterPond(gfx::MeshConstants &constants, const float model[4][4], const RenderInfo &info, const unsigned char tint[4]) {
    static const bool log = std::getenv("KZ_WATER_LOG") != nullptr;
    if (static std::set<int> seen; log && seen.insert(static_cast<int>(model[3][0])).second) {
        std::fprintf(stderr, "water: pond at %.0f %.0f %.0f, tint %d %d %d\n", model[3][0], model[3][1], model[3][2], tint[0], tint[1], tint[2]);
    }
    // The sheet is clear in the game and shows the river's own texture under it, so it takes that water's look.
    const bool     on_sea = g_sea.kind != nullptr && g_sea.map == dc::game::MapNo && std::abs(g_sea.height - model[3][1]) < 4.0f;
    const Kind    &kind = on_sea ? *g_sea.kind : PlaceKind();
    gfx::WaterLook look;
    for (int i = 0; i < 3; i++) {
        look.shallow[i] = static_cast<uint8_t>(std::min(kind.shallow[i] * tint[i] / 128.0f, 255.0f));
        look.deep[i] = static_cast<uint8_t>(std::min(kind.deep[i] * tint[i] / 128.0f, 255.0f));
    }
    look.clarity = kind.clarity;
    look.waves = kind.waves;
    look.kind = gfx::WaterLook::Sheet;
    if (!on_sea) {
        Muddy(look);
    }
    if (char town[] = "water_buff"; dc::game::TexManager.GetTextureHandle(town, -1) < 0) { // no sun in a dungeon
        look.glitter = 0.15f;
    }
    Sky(look, info);
    gfx::SetWater(constants, model, look);
}

} // namespace dc::render

namespace dc::game {

// The tide where Toan begins to fish (editloop3.cpp): only the docks' sea is fished at its level.
float WaterTide() { return MapNo == 19 ? dc::render::WaterRise() : 0.0f; }

} // namespace dc::game
