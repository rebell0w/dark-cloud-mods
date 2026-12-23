// Celestial Terra mod: what is in the sky. The renderer's side (gfx/celestial.cpp) draws it.
//
// Everything follows from the save's day and hour: where the sun and the two moons stand, how much of each moon is lit,
// and which of the rare things a night holds. Nothing is kept in the save, so a place loaded anew, another town or the
// other player has the same sky. The weather is the Weather mod's (patches/with/Weather); without it the days are fair.
//
// The colours start from sunlight scattered in air (Scatter) and are drawn towards the game's own for the town and hour
// (Region::low and the map's background colours), so a Norune evening is still the game's orange one.
//
// KZ_SKY="aurora" shows one thing (CelestialShow), KZ_SKY=0 leaves the game's sky, KZ_SKY_LOG=1 tells what is up,
// KZ_SKY_CHECK=1 counts the calendar's events over 3000 days.

#include "render/celestial.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <utility>

#include "character.hpp"
#include "editground.hpp"
#include "editloop.hpp"
#include "frame.hpp"
#include "gfx/celestial.hpp"
#include "mglib.hpp"
#include "platform/config.hpp"
#include "render/draw3d.hpp"
#include "savedata.hpp"
#if __has_include("dev_console.hpp")
#include "dev_console.hpp" // Dev Tools mod (its co-op version has another console)
#endif

namespace dc::game {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kBase = 1900.0f; // shaders/celestial_map.frag kBase

using V3 = std::array<float, 3>;

V3    operator+(const V3 &a, const V3 &b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3    operator*(const V3 &a, const V3 &b) { return {a[0] * b[0], a[1] * b[1], a[2] * b[2]}; }
V3    operator*(const V3 &a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
float Dot(const V3 &a, const V3 &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3    Unit(const V3 &a) { return a * (1.0f / std::max(std::sqrt(Dot(a, a)), 1e-6f)); }
float Angle(const V3 &a, const V3 &b) { return std::acos(std::clamp(Dot(a, b), -1.0f, 1.0f)); }
float Mix(float a, float b, float t) { return a + (b - a) * t; }
V3    Mix(const V3 &a, const V3 &b, float t) { return a * (1.0f - t) + b * t; }
float Light(const V3 &c) { return Dot(c, {0.2126f, 0.7152f, 0.0722f}); }
float Smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
V3 Linear(float r, float g, float b) { return {std::pow(r / 255.0f, 2.2f), std::pow(g / 255.0f, 2.2f), std::pow(b / 255.0f, 2.2f)}; }

std::uint32_t Hash(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}
float Chance(int day, std::uint32_t salt) { // 0..1, one for each day
    return static_cast<float>(Hash(static_cast<std::uint32_t>(day) * 0x9e3779b9u + salt * 0x85ebca6bu) >> 8) / 16777216.0f;
}
float Wander(double x, std::uint32_t salt) { // smooth, 0..1
    const double at = std::floor(x);
    const float  f = static_cast<float>(x - at);
    return Mix(Chance(static_cast<int>(at), salt), Chance(static_cast<int>(at) + 1, salt), f * f * (3.0f - 2.0f * f));
}

// ---- Options ---------------------------------------------------------------------------------------

enum Option { kOn, kClouds, kScatter, kVolume, kStars, kAurora, kWeather, kEvents }; // Config::sky

int Set(Option option) { return dc::platform::ConfigGet().sky[option]; }

// ---- The regions -----------------------------------------------------------------------------------

enum RegionNo { kNone = -1, kNorune, kMatataki, kQueens, kMuska, kMoon };

struct Region { // all floats: Towards() mixes two
    float             mie;                       // haze in the air
    V3                air;                       // tints what the air scatters
    std::array<V3, 4> low;                       // the game's sky low down: noon, evening, night, dawn (its sky textures, averaged)
    float             fair;                      // how cloudy a fair day is
    float             cirrus, ripples, tall;     // the thin high clouds, and how tall the low ones stand
    float             clear_far;                 // how far off clouds can be told apart
    float             mist, mist_always, mist_deep; // chance of a misty morning; mist that never goes; its depth
    float             haze;                      // how soon distance turns to air (a world unit)
    V3                haze_tint;
    float             aurora, stars, shafts, heat, clear_nights;
    float             changing;                  // how far the clouds go from that, day by day
};

const Region &RegionAt(int region) {
    static const Region regions[] = {
        // Norune: open country.
        {1.0f, {1.0f, 1.0f, 1.0f}, {Linear(160, 194, 232), Linear(240, 166, 106), Linear(26, 32, 62), Linear(246, 208, 198)},
         0.36f, 0.45f, 0.35f, 1250.0f, 21000.0f, 0.34f, 0.0f, 34.0f, 0.00003f, {1.0f, 1.0f, 1.0f}, 1.0f, 1.0f, 0.5f, 0.0f, 0.14f, 1.0f},
        // Matataki: damp air, teal light.
        {1.3f, {0.9f, 1.05f, 0.98f}, {Linear(160, 216, 218), Linear(226, 152, 108), Linear(22, 36, 56), Linear(236, 212, 200)},
         0.42f, 0.35f, 0.45f, 1150.0f, 18000.0f, 0.75f, 0.32f, 46.0f, 0.00006f, {0.8f, 1.05f, 0.95f}, 0.75f, 0.9f, 1.0f, 0.0f, 0.1f, 1.0f},
        // Queens: big sea clouds, salt haze.
        {1.8f, {1.02f, 1.0f, 0.98f}, {Linear(178, 204, 230), Linear(250, 158, 104), Linear(28, 34, 66), Linear(250, 206, 192)},
         0.46f, 0.6f, 0.4f, 1550.0f, 25000.0f, 0.4f, 0.0f, 26.0f, 0.00004f, {1.0f, 1.02f, 1.05f}, 0.45f, 0.9f, 0.45f, 0.0f, 0.12f, 1.0f},
        // Muska Lacka: dry air, dust, hardly a cloud, the clearest nights.
        {2.4f, {1.1f, 1.0f, 0.86f}, {Linear(190, 204, 218), Linear(252, 150, 84), Linear(24, 26, 54), Linear(252, 204, 170)},
         0.06f, 0.12f, 0.0f, 1000.0f, 28000.0f, 0.0f, 0.0f, 30.0f, 0.00003f, {1.12f, 0.96f, 0.74f}, 0.0f, 1.5f, 0.35f, 1.0f, 0.4f, 0.3f},
    };
    return regions[std::clamp(region, 0, 3)];
}

void Towards(Region &from, const Region &to, float by) {
    using Floats = std::array<float, sizeof(Region) / sizeof(float)>;
    auto       a = std::bit_cast<Floats>(from);
    const auto b = std::bit_cast<Floats>(to);
    for (std::size_t i = 0; i < a.size(); i++) {
        a[i] += (b[i] - a[i]) * by;
    }
    from = std::bit_cast<Region>(a);
}

// Whose sky a map has. The scene maps name a town's sky, or bring their own (left alone), or have none.
int RegionOf(int town) {
    if (town >= 0 && town <= 3) {
        return town;
    }
    if (EditMapInfo == nullptr) {
        return kNone;
    }
    const char            *name = EditMapInfo->sky_layers[0].name;
    const std::string_view sky(name, strnlen(name, sizeof(EditMapInfo->sky_layers[0].name)));
    if (sky.find("s13s0") != std::string_view::npos) {
        return kMoon;
    }
    const std::size_t at = sky.find("e0");
    if (at == std::string_view::npos || at + 3 >= sky.size() || sky[at + 3] != 's' || sky[at + 2] < '1' || sky[at + 2] > '5') {
        return kNone;
    }
    return sky[at + 2] - '1';
}

// ---- Time ------------------------------------------------------------------------------------------

int   g_shift = 0;     // days on, to look at something (CelestialShow)
float g_clock = 0.0f;  // 0..12 as the game counts: hours = clock * 2 + 10

// Days gone by, whole ones at midnight: the night of day n is the one round n. The game's own number turns at 3h (8.5).
double Days() {
    if (SaveData == nullptr) {
        return 0.0;
    }
    return SaveData->GetDay() + std::fmod(g_clock - 8.5f + 12.0f, 12.0f) / 12.0 - 0.875 + g_shift;
}
int NightOf(double days) { return static_cast<int>(std::floor(days + 0.5)); }

// ---- The calendar ----------------------------------------------------------------------------------

// A rare thing comes once in every `period` steps of `step` days, up to `jitter` steps early or late, and stays
// `nights`. Those of the moons fall on days of their round (step 8, or 24 when both meet), `phase` into it.
enum EventNo { kMeteorShower, kAuroraNight, kVeil, kBloom, kAtlaRain, kFairy, kCometNight, kWandering, kAlignment, kLunarEclipse, kSolarEclipse, kGreatMoon, kVividSunset, kEventCount };
struct Event {
    const char *name;
    int         step, period, jitter, phase, nights;
};
constexpr Event kEventTable[kEventCount] = {
    {"meteor shower", 1, 30, 5, 17, 2}, // 20-40 days apart
    {"aurora", 1, 45, 7, 26, 1},        // 31-59
    {"terra's veil", 1, 160, 25, 98, 1},
    {"celestial bloom", 1, 95, 18, 61, 1},
    {"atla rain", 1, 70, 14, 38, 1},
    {"fairy lights", 1, 52, 12, 21, 1},
    {"comet", 1, 900, 60, 230, 1},
    {"wandering star", 1, 420, 50, 135, 5},
    {"alignment", 24, 4, 0, 3, 1},     // 96, every third one exact: the twin moon eclipse
    {"lunar eclipse", 8, 19, 3, 4, 1}, // 104-200
    {"solar eclipse", 8, 28, 4, 0, 1}, // 160-288
    {"great moon", 8, 6, 1, 4, 1},     // 32-64, at the full
    {"vivid sunset", 1, 4, 0, 1, 1},   // 3-5
};

// The k-th time it comes.
int DayOf(int event, int k) {
    const Event &e = kEventTable[event];
    int          jitter = static_cast<int>(Chance(k, 1000u + event) * static_cast<float>(2 * e.jitter + 1)) - e.jitter;
    if (event == kVividSunset) {
        jitter = Chance(k, 77u) < 0.5f ? 0 : 1;
    }
    return e.phase + (k * e.period + e.period / 2 + jitter) * e.step;
}
// Which of its nights this one is (0 the first), -1 when it isn't there. `which` gets the time it is, counted from 0.
int Comes(int event, int night, int *which = nullptr) {
    const Event &e = kEventTable[event];
    const int    k = static_cast<int>(std::floor(static_cast<double>(night - e.phase) / (e.period * e.step)));
    for (int i = std::max(k - 1, 0); i <= k + 1; i++) {
        const int since = night - DayOf(event, i);
        if (since >= 0 && since < e.nights) {
            if (which != nullptr) {
                *which = i;
            }
            return since;
        }
    }
    return -1;
}

// How often: the option's none, rare, normal, often. Rare leaves out half of the calendar's; often adds a second
// calendar to it, half a round away (not for the moons', whose days are the moons' own).
bool Events() { return Set(kEvents) > 0 || g_shift != 0; }
bool Kept(int event, int k) { return Events() && (Set(kEvents) != 1 || g_shift != 0 || Chance(k, 4000u + event) < 0.5f); }
float Likely(float chance) {
    constexpr float kBy[4] = {0.0f, 0.5f, 1.0f, 2.0f};
    return chance * kBy[std::clamp(Set(kEvents), 0, 3)];
}
bool Tonight(int event, int night, int *since = nullptr) {
    int k = 0, at = Comes(event, night, &k);
    if (at < 0 || !Kept(event, k)) {
        at = Set(kEvents) == 3 && kEventTable[event].step == 1 ? Comes(event, night + kEventTable[event].period / 2) : -1;
    }
    if (since != nullptr) {
        *since = at;
    }
    return at >= 0;
}
// How near an event of the moons is, 0 away .. 1 on the day (at `middle`), so they come to it and leave it over days.
float Nearing(int event, double days, double middle, int *which = nullptr) {
    float best = 0.0f;
    for (int night = NightOf(days) - 3; night <= NightOf(days) + 3; night++) {
        int k = 0;
        if (Comes(event, night, &k) == 0 && Kept(event, k)) {
            const float at = 1.0f - Smooth(0.6f, 2.6f, static_cast<float>(std::fabs(days - (night + middle))));
            if (at > best) {
                best = at;
                if (which != nullptr) {
                    *which = k;
                }
            }
        }
    }
    return best;
}

// What CelestialShow brings that can't be had by going to another day.
enum Forced { kRainbow, kDoubleRainbow, kHalo, kStar, kMist, kClearNight, kSilver, kHeatLightning, kForcedCount };
constexpr const char *kForcedNames[kForcedCount] = {"rainbow", "double rainbow", "halo", "shooting star", "mist", "clear night", "silver night", "heat lightning"};
bool                  g_forced[kForcedCount] = {};

// ---- The weather -----------------------------------------------------------------------------------

struct SkyWeather {
    float wet = 0.0f, storm = 0.0f, snow = 0.0f, sand = 0.0f, cloud = 0.0f, soaked = 0.0f;
    float drift[2] = {};             // how far the wind has carried the clouds (world units)
    float flash = 0.0f, bolt = 0.0f; // lightning, and where (radians)
};

int g_ticks = 0; // times the sky was drawn, 60 a second

SkyWeather ReadWeather([[maybe_unused]] int town) {
    SkyWeather w; // the Weather mod's, with it (patches/with/Weather)
    w.drift[0] = static_cast<float>(g_ticks) * 0.4f;
    w.drift[1] = static_cast<float>(g_ticks) * 0.13f;
    return w;
}

// ---- Where things stand ----------------------------------------------------------------------------

// The game carries its sun round the camera on a tilted wheel (EdDrawSky): where it is at noon, from the sun's model.
V3 g_spoke = {0.0f, 1812.0f, 1009.0f};

// An angle on that wheel (0 highest, a quarter turn at 6h and 18h) and degrees off it, southward.
V3 OnWheel(float angle, float aside) {
    const V3 noon = Unit({0.0f, g_spoke[1], g_spoke[2]});
    return Unit(noon * std::cos(angle) + V3{-std::sin(angle), 0.0f, 0.0f} + V3{0.0f, -noon[2], noon[1]} * std::tan(aside * kPi / 180.0f));
}

void PlaceSun(CFrame **sun, float angle) { // the lens flare and the Weather mod look where these stand
    const float *camera = mgRenderInfo.position;
    for (int i = 0; i < 4; i++) {
        if (sun[i] == nullptr) {
            continue;
        }
        sceVu0FMATRIX wheel;
        sceVu0UnitMatrix(wheel);
        wheel[3][1] = 2100.0f;
        sun[i]->SetTransMatrix(wheel);
        sun[i]->SetPosition(camera[0], camera[1], camera[2]);
        static CFrame *measured = nullptr;
        if (i == 0 && measured != sun[0]) {
            measured = sun[0];
            sun[0]->SetRotation(0.0f, 0.0f, 0.0f);
            sceVu0FVECTOR origin = {0.0f, 0.0f, 0.0f, 1.0f}, place;
            CFrame       *body = sun[0]->SearchFrame(const_cast<char *>("sun1"));
            (body != nullptr ? body : sun[0])->GetWorldPosition(place, origin);
            const V3 spoke = {place[0] - camera[0], place[1] - camera[1], place[2] - camera[2]};
            if (spoke[1] > 100.0f) {
                g_spoke = spoke;
            }
        }
        sun[i]->SetRotation(0.0f, 0.0f, angle);
    }
}

// ---- The air ---------------------------------------------------------------------------------------

// Sunlight through a round world's air (kilometres): what each colour loses on the way, and what comes off it to here.
constexpr float kGround = 6360.0f, kTop = 6420.0f;
constexpr V3    kRayleigh = {0.0058f, 0.0135f, 0.0331f}, kOzone = {0.00065f, 0.00188f, 0.000085f};
constexpr float kMie = 0.004f;

struct Air { // how much lies on a way: air, haze, ozone
    float r = 0.0f, m = 0.0f, o = 0.0f;
    void  Add(float height, float length) {
        height = std::max(height, 0.0f);
        r += length * std::exp(-height / 8.0f);
        m += length * std::exp(-height / 1.2f);
        o += length * std::max(0.0f, 1.0f - std::fabs(height - 25.0f) / 15.0f);
    }
    V3 Left(const Region &region) const {
        V3 out;
        for (int c = 0; c < 3; c++) {
            out[c] = std::exp(-(kRayleigh[c] * r + kMie * region.mie * 1.1f * m + kOzone[c] * o));
        }
        return out;
    }
};

// What is left of the sun at a height, `up` the cosine of its way from straight up; nothing with the ground between.
V3 SunThrough(const Region &region, float height, float up, int steps) {
    const float from = kGround + height, b = from * up;
    if (up < 0.0f && b * b - from * from + kGround * kGround > 0.0f) {
        return {};
    }
    const float way = -b + std::sqrt(b * b - from * from + kTop * kTop);
    Air         air;
    for (int i = 0; i < steps; i++) { // finer near the start, where it is thick
        const float a = static_cast<float>(i) / steps, z = static_cast<float>(i + 1) / steps, t0 = way * a * a, t1 = way * z * z, t = 0.5f * (t0 + t1);
        air.Add(std::sqrt(from * from + t * t + 2.0f * t * b) - kGround, t1 - t0);
    }
    return air.Left(region);
}

// The sky's light along d (y up): scattered once, and a little of what was scattered before.
V3 Scatter(const Region &region, const V3 &d, const V3 &sun, int steps) {
    const float from = kGround + 0.5f, b = from * d[1], way = -b + std::sqrt(b * b - from * from + kTop * kTop);
    const float c = Dot(d, sun), g = 0.76f, round = 0.0597f * (1.0f + c * c);
    const float ahead = 0.1194f * (1.0f - g * g) * (1.0f + c * c) / ((2.0f + g * g) * std::pow(std::max(1.0f + g * g - 2.0f * g * c, 1e-3f), 1.5f));
    Air         air;
    V3          sum = {};
    for (int i = 0; i < steps; i++) {
        const float a = static_cast<float>(i) / steps, z = static_cast<float>(i + 1) / steps, t0 = way * a * a, t1 = way * z * z, t = 0.5f * (t0 + t1), length = t1 - t0;
        const V3    at = {d[0] * t, from + d[1] * t, d[2] * t};
        const float away = std::sqrt(Dot(at, at)), height = std::max(away - kGround, 0.0f), up = Dot(at, sun) / away;
        air.Add(height, 0.5f * length);
        Air here;
        here.Add(height, 1.0f);
        const V3 lit = SunThrough(region, height, up, 5), left = air.Left(region);
        const V3 again = SunThrough(region, 12.0f, std::max(up, -0.02f) + 0.06f, 3) * (0.028f * Smooth(-0.16f, 0.2f, up));
        for (int k = 0; k < 3; k++) {
            const float blue = kRayleigh[k] * here.r, haze = kMie * region.mie * here.m;
            sum[k] += length * left[k] * (lit[k] * (blue * round + haze * ahead * 0.9f) + again[k] * (blue + haze));
        }
        air.Add(height, 0.5f * length);
    }
    return sum;
}

// ---- What there is to see now ----------------------------------------------------------------------

struct Meteor {
    V3    from, to;
    float age = 0.0f, life = 1.0f, bright = 0.0f;
};

// What the sky's colours are worked out from.
struct Palette {
    Region region;
    V3     sun, low, top;        // the game's colours
    V3     grade_low, grade_top; // from the air's to them
    float  day, overcast, sand, snow, storm, eclipse, vivid;
    float  exposure = 1.0f; // the eye opens as the sun goes down
};

struct Now {
    bool                                  drawn = false, seen = false;
    int                                   town = -1, region = kNone, row = 0;
    double                                days = 0.0, meteor_days = 0.0;
    std::chrono::steady_clock::time_point at;
    float                                 cut = 0.0f, seconds = 0.0f;
    Region                                air = {};
    V3                                    sun = {}, moon[2] = {};
    float                                 up[2] = {}; // each moon's light here
    float                                 day = 0.0f, eclipse = 0.0f, moonlight = 0.0f, aurora = 0.0f, mist = 0.0f, flash = 0.0f, red_moon = 0.0f, fog_dim = 1.0f;
    V3                                    sunlight = {}, low = {}, top = {};
    SkyWeather                            weather;
    gfx::SkyLook                          look;
    Palette                               palette;
    std::vector<V3>                       colors, next, to; // the sky's, those being worked out, and those gone over to
    std::vector<Meteor>                   meteors;
} g;

constexpr float kExposure = 21.0f;
// Once set, the sun sinks slower for the sky's colours than it does: the afterglow has time to go through them.
V3 Lingering(const V3 &sun) { return sun[1] < 0.0f ? Unit({sun[0], 0.38f * sun[1], sun[2]}) : sun; }
V3              Tone(const V3 &c) { return {1.0f - std::exp(-c[0]), 1.0f - std::exp(-c[1]), 1.0f - std::exp(-c[2])}; }

void Grade(Palette &p, int steps) {
    const float a = std::atan2(p.sun[0], p.sun[2]) + 0.5f * kPi;
    const V3    side = Scatter(p.region, Unit({std::sin(a), 0.06f, std::cos(a)}), p.sun, steps) * p.region.air;
    p.exposure = kExposure * std::clamp(0.5f / std::max(Light(side) * kExposure, 1e-6f), 1.0f, 60.0f) * Mix(1.0f, 0.2f, Smooth(0.0f, -0.2f, p.sun[1]));
    const V3 low = Tone(side * p.exposure), top = Tone(Scatter(p.region, {0.0f, 1.0f, 0.0f}, p.sun, steps) * p.region.air * p.exposure);
    // At noon the sky is the game's; about sunset the air keeps more of its own, which the game's one colour can't tell.
    const float noon = Smooth(0.0f, 0.45f, p.sun[1]);
    for (int c = 0; c < 3; c++) {
        p.grade_low[c] = std::clamp(std::pow(std::max(p.low[c], 1e-3f) / std::max(low[c], 1e-3f), Mix(0.45f, 0.75f, noon)), 0.3f, 3.0f);
        p.grade_top[c] = std::clamp(std::pow(std::max(p.top[c], 1e-3f) / std::max(top[c], 1e-3f), Mix(0.3f, 0.7f, noon)), 0.35f, 2.6f);
    }
}

V3 SkyColor(const Palette &p, const V3 &d, int steps) {
    const float up = std::sqrt(std::asin(std::clamp(d[1], 0.0f, 1.0f)) / (0.5f * kPi)), high = Smooth(0.05f, 0.85f, up);
    V3          c = p.low; // the night's: the game's own, with the moons in it, whatever is left of the evening
    for (int k = 0; k < 3; k++) {
        constexpr float kMoonlit[3] = {0.012f, 0.018f, 0.033f};
        c[k] = std::min(c[k], p.region.low[2][k] + kMoonlit[k]);
    }
    c = Mix(c, p.top, Smooth(0.0f, 0.75f, up)) * Mix(1.0f, 0.75f, high);
    if (p.day > 0.0f) {
        V3 lit = Scatter(p.region, Unit({d[0], std::max(d[1], 0.008f), d[2]}), p.sun, steps) * p.region.air * p.exposure;
        if (p.vivid > 0.0f) { // dust high up after a fine day: the evening's colours go further
            const float l = Light(lit), glow = p.vivid * Smooth(0.3f, 0.0f, std::fabs(p.sun[1]));
            for (int k = 0; k < 3; k++) {
                lit[k] = std::max(0.0f, l + (lit[k] - l) * (1.0f + 0.7f * glow)) * (1.0f + glow * (k == 0 ? 0.55f : k == 1 ? 0.0f : 0.3f * high));
            }
        }
        // The game's evening colour is the light round the sun; away from it the air keeps its own.
        const float across = Dot(Unit({d[0], 0.0f, d[2]}), Unit({p.sun[0], 0.0f, p.sun[2]})), evening = Smooth(0.3f, 0.05f, p.sun[1]), away = evening * Smooth(0.5f, -0.6f, across);
        V3          sky = Tone(lit) * Mix(Mix(p.grade_low, V3{0.8f, 0.85f, 1.15f}, 0.8f * away), p.grade_top, high);
        // Opposite the sun Terra's own shadow comes up into the air, blue, with a rosy belt over it.
        const float belt = 0.09f - 0.9f * std::min(p.sun[1], 0.0f), e = std::asin(std::clamp(d[1], 0.0f, 1.0f)), shown = away * Smooth(0.12f, 0.0f, p.sun[1]);
        const float over = (e - belt) / 0.11f, l = Light(sky);
        sky = Mix(sky, V3{0.62f, 0.72f, 1.25f} * l, 0.75f * shown * Smooth(belt, belt - 0.12f, e));
        sky = Mix(sky, V3{1.5f, 0.86f, 1.06f} * l, 0.7f * shown * std::exp(-over * over));
        // The blue hour: the air overhead and away from the sun goes blue, and only the rim over it stays warm.
        const float set = Smooth(0.04f, -0.07f, p.sun[1]), rim = Smooth(-0.3f, 0.95f, across) * std::exp(-e / 0.3f);
        sky = Mix(sky, V3{0.42f, 0.72f, 2.1f} * Light(sky), 0.85f * set * (1.0f - rim) * (1.0f - 0.8f * shown * std::exp(-over * over)));
        c = Mix(c, sky, p.day) + p.region.low[p.sun[0] < 0.0f ? 1 : 3] * (0.55f * rim * std::exp(-e / 0.16f) * set * Smooth(-0.33f, -0.06f, p.sun[1]));
    }
    if (p.overcast > 0.0f) {
        const float l = Light(Mix(p.low, p.top, 0.4f)) * Mix(1.0f, 0.5f, p.storm) + 0.5f * Light(c);
        c = Mix(c, Mix({0.82f, 0.92f, 1.06f}, {1.0f, 1.0f, 1.03f}, p.snow) * (l * Mix(0.72f, 1.0f, p.snow)), 0.88f * p.overcast);
    }
    if (p.sand > 0.0f) {
        c = Mix(c, V3{0.95f, 0.6f, 0.28f} * (0.25f * Light(c) + 0.55f * Light(p.low) + 0.01f), 0.9f * p.sand * (1.0f - 0.35f * high));
    }
    // A total eclipse: night overhead at once, with evening all round the horizon.
    const V3 night = V3{0.010f, 0.017f, 0.045f} * (1.0f - 0.5f * high) + V3{0.30f, 0.125f, 0.05f} * Smooth(0.42f, 0.0f, up);
    return Mix(c, night + c * 0.05f, std::pow(p.eclipse, 1.6f));
}

// The look's colours: worked out a few rows at a time, and gone over to smoothly, as the sun moves slowly.
void Colors(const Palette &palette, bool whole) {
    constexpr int kSteps[3] = {8, 14, 24}, kAcross = gfx::kSkyAcross, kUp = gfx::kSkyUp;
    const int     steps = kSteps[std::clamp(Set(kScatter), 0, 2)];
    if (whole) {
        g.row = 0;
    }
    if (g.row == 0) {
        g.next.resize(kUp * kAcross);
        g.palette = palette;
        Grade(g.palette, steps);
    }
    const V3 &sun = g.palette.sun;
    for (const int end = whole ? kUp : std::min(g.row + 3, kUp); g.row < end; g.row++) {
        const float e = 0.5f * kPi * std::pow(static_cast<float>(g.row) / (kUp - 1), 2.0f);
        for (int c = 0; c < kAcross; c++) {
            const float a = std::atan2(sun[0], sun[2]) + kPi * std::pow(static_cast<float>(c) / (kAcross - 1), 2.0f);
            g.next[g.row * kAcross + c] = SkyColor(g.palette, {std::sin(a) * std::cos(e), std::sin(e), std::cos(a) * std::cos(e)}, steps);
        }
    }
    if (g.row == kUp) {
        g.row = 0;
        g.to = g.next;
    }
    if (whole) {
        g.colors = g.to;
    }
    g.low = g.top = {};
    for (int i = 0; i < kUp * kAcross; i++) {
        g.colors[i] = Mix(g.colors[i], g.to[i], 0.16f);
    }
    for (int c = 0; c < kAcross; c++) { // (the columns crowd towards the sun)
        g.low = g.low + g.colors[5 * kAcross + c] * (2.0f * c / (kAcross * (kAcross - 1.0f)));
        g.top = g.top + g.colors[(kUp - 4) * kAcross + c] * (1.0f / kAcross);
    }
}

// The game's colours for an hour: overhead it keeps one for each two hours, low down four for the day.
V3 GameTop(float clock) {
    auto at = [](int i) {
        const float *c = EditMapInfo->background_colour[(i + 12) % 12];
        return Linear(c[0], c[1], c[2]);
    };
    auto above = [&at](int i) { // its one orange sky of the evening is the light low down: above it is between the hours beside
        const V3 c = at(i);
        return c[0] > c[2] ? Mix(at(i - 1), at(i + 1), 0.5f) : c;
    };
    const int i = std::clamp(static_cast<int>(clock), 0, 11);
    return Mix(above(i), above(i + 1), clock - i);
}
V3 GameLow(const Region &region, float clock) {
    constexpr float kAt[7] = {0.0f, 2.4f, 3.9f, 5.0f, 9.0f, 10.0f, 11.4f}; // from where on each is wholly itself
    constexpr int   kWhich[8] = {0, 0, 1, 2, 2, 3, 0, 0};
    int             i = 0;
    while (i < 6 && clock > kAt[i + 1]) {
        i++;
    }
    return i == 6 ? region.low[0] : Mix(region.low[kWhich[i]], region.low[kWhich[i + 1]], Smooth(0.0f, 1.0f, (clock - kAt[i]) / (kAt[i + 1] - kAt[i])));
}

// ---- Shooting stars --------------------------------------------------------------------------------

void Put(float to[4], const V3 &v, float w) { to[0] = v[0], to[1] = v[1], to[2] = v[2], to[3] = w; }

void Launch(std::uint32_t salt, const V3 *radiant) {
    auto        part = [salt](std::uint32_t k) { return Chance(static_cast<int>(salt), 600u + k); };
    const float a = part(0) * 2.0f * kPi, e = (14.0f + 50.0f * part(1)) * kPi / 180.0f;
    Meteor      m;
    m.from = {std::sin(a) * std::cos(e), std::sin(e), std::cos(a) * std::cos(e)};
    V3 way = radiant != nullptr ? m.from + *radiant * -1.0f : V3{part(2) - 0.5f, -0.15f - 0.35f * part(3), part(4) - 0.5f};
    way = Unit(way + m.from * -Dot(way, m.from));
    m.to = Unit(m.from + way * (0.16f + 0.26f * part(5)));
    m.life = (0.35f + 0.55f * part(6)) * 60.0f;
    m.bright = 0.35f + 0.9f * part(7) * part(7);
    if (g.meteors.size() < std::size(g.look.meteor)) {
        g.meteors.push_back(m);
    }
}

void Meteors(double days, int night, bool clear, bool shower, bool fresh) {
    if (fresh) {
        g.meteors.clear();
        g.meteor_days = days;
    }
    const double before = std::exchange(g.meteor_days, days);
    if (clear) { // one, on one clear night in four, at its own moment
        const double at = night - 0.2 + 0.38 * Chance(night, 31u);
        if (Chance(night, 30u) < Likely(0.25f) && before < at && days >= at) {
            Launch(static_cast<std::uint32_t>(night), nullptr);
        }
    }
    if (clear && shower) { // slots of the night, some holding one, so both players see the same; all out of one place
        const int   slot = static_cast<int>(days * 1400.0);
        const float most = 0.75f - 0.5f * static_cast<float>(std::fabs(days - night) / 0.25), a = Chance(night, 9u) * 2.0f * kPi;
        const V3    radiant = {std::sin(a) * 0.7f, 0.7f, std::cos(a) * 0.7f};
        if (slot != static_cast<int>(before * 1400.0) && Chance(slot, 33u) < most) {
            Launch(static_cast<std::uint32_t>(slot), &radiant);
        }
    }
    if (g_forced[kStar] && g_ticks % 70 == 0) {
        Launch(static_cast<std::uint32_t>(g_ticks), nullptr);
    }
    std::erase_if(g.meteors, [](Meteor &m) { return ++m.age > m.life; });
    gfx::SkyLook &k = g.look;
    for (std::size_t i = 0; i < std::size(k.meteor); i++) {
        k.meteor[i][3] = 0.0f;
        if (i < g.meteors.size()) {
            const Meteor &m = g.meteors[i];
            const float   t = m.age / m.life, head = std::min(t * 1.15f, 1.0f), tail = std::max(t * 1.15f - 0.42f, 0.0f);
            Put(k.meteor[i], Unit(Mix(m.from, m.to, head)), m.bright * Smooth(0.0f, 0.15f, t) * (1.0f - Smooth(0.6f, 1.0f, t)));
            Put(k.meteor_tail[i], Unit(Mix(m.from, m.to, std::min(tail, head - 0.01f))), 0.0f);
        }
    }
}

// ---- Putting it together ---------------------------------------------------------------------------

struct Moment {
    double days;
    int    night;
    float  hour; // from that midnight
    bool   fresh;
    void   Ease(float &v, float to, float by) const { v = fresh ? to : v + (to - v) * by; }
};

// The great moon goes round in 8 days and the small one in 12, so they meet every 24. They keep to either side of the
// sun's path, and come onto it for an eclipse.
void Moons(const Moment &now, float angle) {
    gfx::SkyLook &k = g.look;
    int           which = 0;
    const float   meet = Nearing(kAlignment, now.days, 0.0, &which), dusk = Nearing(kLunarEclipse, now.days, -0.04), noon = Nearing(kSolarEclipse, now.days, 0.667);
    const bool    twin = which % 3 == 2, great = Tonight(kGreatMoon, now.night);
    const float   aside[2] = {Mix(Mix(9.5f, 7.6f, meet), 0.0f, std::max(dusk, noon)), Mix(-15.0f, twin ? 7.6f : 3.5f, meet)}; // a meeting stays clear of Terra's shadow
    const float   behind[2] = {static_cast<float>(std::fmod((now.days + 0.04 * dusk - 0.667 * noon) / 8.0, 1.0) * 2.0 * kPi), static_cast<float>(std::fmod(now.days / 12.0 + 0.125, 1.0) * 2.0 * kPi)};
    g.moonlight = g.red_moon = g.eclipse = 0.0f;
    for (int i = 0; i < 2; i++) {
        constexpr float kRadius[2] = {0.047f, 0.0205f}, kDisc = 0.0165f;
        const V3        m = OnWheel(angle - behind[i], aside[i]);
        const float     low = 1.0f - Smooth(0.02f, 0.5f, m[1]); // near the horizon they look larger
        const float     radius = kRadius[i] * (1.0f + (great ? 0.95f : 0.3f) * low) * (1.0f + 0.07f * std::sin(static_cast<float>(now.days) * (i == 0 ? 0.21f : 0.33f)));
        const float     lit = 0.5f - 0.5f * Dot(m, g.sun);
        float           light = lit * lit * Smooth(-0.02f, 0.25f, m[1]) * (i == 0 ? 1.0f : 0.4f);
        if (i == 0) {
            g.red_moon = 1.0f - Smooth(0.03f, 0.1f, kPi - Angle(m, g.sun)); // in Terra's shadow, opposite the sun
            light *= 1.0f - 0.93f * g.red_moon;
            g.eclipse = g.sun[1] > -0.05f ? 1.0f - Smooth(radius - kDisc, radius + kDisc, Angle(m, g.sun)) : 0.0f;
        }
        g.moon[i] = m;
        g.up[i] = light;
        g.moonlight += light;
        Put(k.moon[i], m, m[1] > -0.12f ? radius : 0.0f);
        Put(k.moon_light[i], g.sun, 0.84f);
    }
    if (g_forced[kSilver] || (g.up[0] > 0.72f && g.up[1] > 0.26f && Chance(now.night / 24, 43u) < Likely(0.4f))) {
        g.moonlight *= 1.5f; // a Silver Night: both full and high
    }
}

// What a night may hold.
void NightSky(const Moment &now, float dark, float overcast, bool clear_night) {
    gfx::SkyLook     &k = g.look;
    const Region     &region = g.air;
    const float       seen = std::max(dark, 0.55f * Smooth(0.75f, 1.0f, g.eclipse)) * (1.0f - 0.9f * overcast) * (1.0f - 0.85f * g.weather.sand);
    const float       wash = 1.0f - 0.45f * std::min(g.moonlight, 1.2f); // the moons put the faint stars out
    now.Ease(k.stars[0], seen * region.stars * wash * (clear_night ? 1.5f : 1.0f), 0.1f);
    now.Ease(k.stars[1], (0.75f + 0.35f * region.stars) * wash * (clear_night ? 1.7f : 1.0f), 0.02f);
    k.stars[2] = 0.55f;
    // Rare things come after dusk and are gone before dawn.
    const float deep = Smooth(-4.6f, -2.8f, now.hour) * (1.0f - Smooth(3.6f, 5.2f, now.hour)) * (1.0f - 0.95f * overcast);
    auto        show = [&](int event) { return Tonight(event, now.night) ? deep : 0.0f; };
    now.Ease(k.star_turn[0][3], show(kBloom), 0.05f);
    now.Ease(k.lights[0], show(kAtlaRain), 0.05f);
    now.Ease(k.lights[1], show(kFairy), 0.05f);
    k.lights[2] = k.aurora[3] = k.star_turn[2][3] = k.mist[3] = g.seconds;
    k.lights[3] = 100.0f * Chance(now.night, 73u);
    const bool  veil = Tonight(kVeil, now.night);
    const float swell = 0.62f + 0.38f * std::sin(now.hour * 0.9f + static_cast<float>(now.night)); // it comes and goes
    g.aurora = Set(kAurora) > 0 ? region.aurora * std::max(show(kVeil) * 1.25f, show(kAuroraNight) * 0.95f * swell) : 0.0f;
    now.Ease(k.aurora[0], g.aurora, 0.05f);
    k.aurora[1] = veil ? 1.0f : 0.15f * Chance(now.night, 71u);
    k.aurora[2] = kPi + 1.2f * (Chance(now.night, 72u) - 0.5f); // -z is north (Distant Hills)
    // A comet's tail points away from the sun. The Wandering Star goes a little further each night.
    k.comet[3] = 0.0f;
    int        since = 0;
    const bool wandering = Tonight(kWandering, now.night, &since);
    if (wandering || Tonight(kCometNight, now.night)) {
        const float path = (wandering ? static_cast<float>(since) : 0.0f) + static_cast<float>(now.days - now.night) * (wandering ? 1.0f : 2.0f);
        const float a = kPi * (wandering ? 0.75f : 1.35f) - path * 0.16f, e = (wandering ? 0.42f : 0.55f) + path * (wandering ? 0.03f : -0.1f);
        const V3    head = {std::sin(a) * std::cos(e), std::sin(e), std::cos(a) * std::cos(e)};
        Put(k.comet, head, deep * (wandering ? 0.6f + 0.4f * std::sin(kPi * (static_cast<float>(since) + 0.5f) / 5.0f) : 1.0f) * (1.0f - 0.35f * std::min(g.moonlight, 1.0f)));
        const V3 away = g.sun * -1.0f + V3{0.0f, 0.5f, 0.0f};
        Put(k.comet_tail, Unit(head + Unit(away + head * -Dot(away, head)) * (wandering ? 0.42f : 0.55f)), wandering ? 1.0f : 0.0f);
    }
    const bool halo = g_forced[kHalo] || (Chance(now.night, 81u) < Likely(0.05f) && overcast < 0.4f);
    now.Ease(k.halo[0], halo && std::max(g.up[0], g.up[1] * 1.5f) > 0.2f ? dark : 0.0f, 0.03f);
    Meteors(now.days, now.night, dark > 0.5f && overcast < 0.5f, Tonight(kMeteorShower, now.night), now.fresh);
}

// What the weather and the morning bring.
void Phenomena(const Moment &now, float dark, float overcast) {
    gfx::SkyLook     &k = g.look;
    const Region     &region = g.air;
    const SkyWeather &w = g.weather;
    const bool        lets = Set(kWeather) > 0, volume = Set(kVolume) > 0;
    const float       high = g.sun[1];
    // A rainbow: the rain just gone, the sun out and not too high.
    const int   spell = static_cast<int>(std::floor(now.days * 8.0));
    const float after = Smooth(0.12f, 0.45f, w.soaked) * (1.0f - Smooth(0.05f, 0.35f, w.wet)) * (Chance(spell, 91u) < Likely(0.55f) ? 1.0f : 0.0f);
    const float bow = (g_forced[kRainbow] || g_forced[kDoubleRainbow] ? 1.0f : after) * Smooth(0.02f, 0.1f, high) * (1.0f - Smooth(0.58f, 0.68f, high)) * (1.0f - 0.8f * w.storm) * (1.0f - w.snow);
    now.Ease(k.halo[1], lets ? bow * (1.0f - 0.6f * w.cloud) : 0.0f, 0.012f);
    k.halo[2] = g_forced[kDoubleRainbow] || Chance(spell, 92u) < Likely(0.01f) ? 1.0f : 0.0f;
    // Morning mist on some days, and on most after rain. It lifts as the sun gets to it.
    const float hour = std::fmod(now.hour + 24.0f, 24.0f), morning = Smooth(3.2f, 5.0f, hour) * (1.0f - Smooth(7.0f, 9.6f, hour));
    const int   today = static_cast<int>(std::floor(now.days));
    const float misty = g_forced[kMist] || Chance(today, 95u) < region.mist + 0.4f * w.soaked ? morning * (0.6f + 0.4f * Chance(today, 96u)) : 0.0f;
    now.Ease(g.mist, volume && lets ? std::max({misty, region.mist_always * (1.0f - 0.5f * g.day), 0.45f * w.wet}) : 0.0f, 0.01f);
    sceVu0FVECTOR feet = {0.0f, mgRenderInfo.position[1] - 20.0f, 0.0f, 1.0f};
    if (Chara != nullptr) {
        Chara->GetPosition(feet);
    }
    now.Ease(k.mist[0], feet[1], 0.02f);
    k.mist[1] = g.mist * 0.0026f;
    k.mist[2] = region.mist_deep;
    Put(k.haze, region.haze_tint, volume ? region.haze * g.fog_dim * g.fog_dim * g.fog_dim * (1.0f + 2.5f * w.wet + 4.0f * w.sand) : 0.0f);
    const float slant = Smooth(0.0f, 0.12f, high) * (1.0f - 0.55f * Smooth(0.35f, 0.9f, high));
    k.air[0] = volume ? region.shafts * slant * (1.0f - overcast) * (1.0f - 0.6f * w.sand) * 0.55f : 0.0f;
    k.air[1] = volume && lets ? region.heat * Smooth(0.35f, 0.8f, high) * (1.0f - w.sand) : 0.0f;
    k.halo[3] = volume ? Smooth(-0.02f, 0.08f, high) * (1.0f - 0.6f * Smooth(0.4f, 0.9f, high)) * (1.0f - g.eclipse) * (1.0f - 0.5f * overcast) : 0.0f;
    // Lightning: the storm's own, or on a hot night far off, without a sound.
    float bolt = w.bolt;
    g.flash = w.flash;
    const bool hot = (g.region == kQueens || g.region == kMuska) && dark > 0.5f && overcast < 0.4f && Chance(now.night, 101u) < Likely(0.12f);
    if (g.flash <= 0.0f && lets && (g_forced[kHeatLightning] || hot)) {
        const int   window = g_ticks / 170, at = g_ticks % 170 - static_cast<int>(Chance(window, 102u) * 90.0f);
        const float on = at < 0 ? 0.0f : at < 5 ? 1.0f : at < 9 ? 0.2f : at < 14 ? 0.8f : std::max(0.0f, 1.0f - (at - 14) / 24.0f) * 0.5f;
        g.flash = Chance(window, 103u) < 0.55f ? on * 0.65f : 0.0f;
        bolt = (Chance(now.night, 104u) + 0.12f * (Chance(window, 105u) - 0.5f)) * 2.0f * kPi;
    }
    k.flash[0] = std::sin(bolt), k.flash[1] = g.flash, k.flash[2] = std::cos(bolt);
}

void TownSky(const Moment &now, float angle) {
    gfx::SkyLook &k = g.look;
    const V3     &sun = g.sun;
    Towards(g.air, RegionAt(g.region), now.fresh ? 1.0f : 0.02f); // walking into another town's land
    const Region    &region = g.air;
    SkyWeather      &w = g.weather;
    const SkyWeather read = ReadWeather(g.region);
    SkyWeather       eased = read;
    for (auto part : {&SkyWeather::wet, &SkyWeather::storm, &SkyWeather::snow, &SkyWeather::sand, &SkyWeather::cloud, &SkyWeather::soaked}) {
        eased.*part = w.*part;
        now.Ease(eased.*part, read.*part, 0.02f);
    }
    w = eased;
    const float overcast = std::clamp(w.cloud * (0.8f + 0.2f * w.storm), 0.0f, 1.0f);
    const bool  clear_night = g_forced[kClearNight] || (Events() && Chance(now.night, 41u) < region.clear_nights);
    // Day and night: there is light in the air for a while with the sun gone.
    const float dark = 1.0f - Smooth(-0.56f, -0.2f, sun[1]); // the town keeps its evening light about as long
    const V3 sinking = Lingering(sun);
    g.day = Smooth(-0.3f, 0.02f, sinking[1]);

    Moons(now, angle);

    // What lights the world, the low clouds and the high ones, which have the sun longest.
    const float left = 1.0f - 0.93f * g.eclipse, by_sun = Smooth(-0.3f, -0.02f, sun[1]); // (the low clouds keep a rosy light a while)
    const V3    white = SunThrough(region, 0.6f, std::max(sun[1], -0.01f), 12), low = SunThrough(region, 3.2f, std::max(sun[1], -0.03f) + 0.035f, 12), high = SunThrough(region, 9.0f, std::max(sun[1], -0.1f) + 0.12f, 12);
    // Reddened light keeps its brightness, as the eye opens to the evening.
    auto        glowing = [](const V3 &c, float keep) { const float most = std::max({c[0], c[1], c[2], 1e-4f}); return c * (std::pow(most, keep) / most); };
    const V3    moonshine = V3{0.17f, 0.22f, 0.34f} * (0.5f * std::min(g.moonlight, 1.6f));
    g.sunlight = white * (Smooth(-0.05f, 0.04f, sun[1]) * left);
    Put(k.sun, sun, sun[1] > -0.06f ? 0.0165f * (1.25f - 0.25f * Smooth(0.0f, 0.4f, sun[1])) : 0.0f);
    Put(k.sun_color, white * (Smooth(-0.075f, 0.01f, sun[1]) * (1.0f - 0.94f * g.eclipse) * (1.0f - 0.7f * overcast) * (1.0f - 0.75f * w.sand)), g.day);
    Put(k.light, by_sun > 0.0f ? sun : g.moon[g.up[0] >= g.up[1] ? 0 : 1], Mix(Mix(region.tall, 1500.0f, w.cloud), 2700.0f, w.storm));
    Put(k.light_color, by_sun > 0.0f ? glowing(low, 0.5f) * Mix({1.0f, 1.0f, 1.0f}, {0.6f, 0.42f, 0.24f}, w.sand) * (1.12f * by_sun * left * (1.0f - 0.35f * overcast)) : moonshine, g.eclipse);
    Put(k.high_light, glowing(high, 0.3f) * (0.85f * Smooth(-0.26f, -0.08f, sun[1]) * left) + moonshine * (1.0f - by_sun), region.clear_far * Mix(1.0f, Mix(0.62f, 0.95f, w.storm), overcast));

    // Colours; by night the moons' light is in the air too.
    const bool  vivid = Tonight(kVividSunset, static_cast<int>(std::floor(now.days))) && overcast < 0.5f;
    const float lit = 0.35f * g.moonlight * dark * (1.0f - overcast);
    const V3    below = GameLow(region, g_clock);
    Colors({region, sinking, below + V3{0.02f, 0.03f, 0.055f} * lit, Mix(GameTop(g_clock), region.low[2] * V3{0.4f, 0.5f, 0.75f}, 0.95f * std::sqrt(dark)) + V3{0.012f, 0.019f, 0.042f} * lit, {}, {}, g.day, overcast, w.sand, w.snow, w.storm, g.eclipse, vivid ? 1.0f : 0.0f}, now.fresh);
    for (int i = 0; i < gfx::kSkyUp * gfx::kSkyAcross; i++) {
        Put(k.colors[i / gfx::kSkyAcross][i % gfx::kSkyAcross], g.colors[i], 0.0f);
    }
    const float grey = 0.045f * g.day * left;
    Put(k.ambient_top, g.top * 0.62f + g.low * 0.2f + V3{grey, grey, grey * 1.1f} + moonshine * (0.12f * dark), w.storm);
    Put(k.ambient_low, g.low * 0.5f + g.top * 0.12f + V3{grey, grey, grey}, Set(kWeather) == 0 ? 0.0f : w.wet * (1.0f - 0.5f * w.snow));

    // Clouds: each day its own, changing through it.
    auto        wander = [&](double speed, std::uint32_t salt) { return Wander(now.days * speed, salt + g.region) - 0.5f; };
    bool        rare = false; // a rare night is not hidden by a few thin clouds
    for (int e = 0; e < kEventCount; e++) {
        rare |= e != kSolarEclipse && e != kVividSunset && Tonight(e, now.night);
    }
    const float clear = std::max(clear_night || rare ? dark : 0.0f, Smooth(0.0f, 0.5f, g.eclipse));
    float       cover = std::clamp(region.fair + region.changing * (0.42f * wander(1.7, 51u) + 0.16f * wander(9.0, 55u)), 0.02f, 0.62f);
    cover = Mix(Mix(cover, std::min(cover, 0.12f), clear), 0.74f + 0.12f * w.wet, w.cloud);
    now.Ease(k.cloud[0], Mix(cover, 1.0f, w.storm), 0.02f);
    now.Ease(k.cloud[1], std::clamp(region.cirrus + region.changing * (0.75f * wander(1.3, 61u) + (vivid ? 0.35f : 0.0f)), 0.0f, 1.0f) * (1.0f - 0.85f * clear) * (1.0f - w.storm) * (1.0f - 0.95f * w.sand), 0.02f);
    now.Ease(k.cloud[2], std::clamp(region.ripples + region.changing * (1.1f * wander(1.1, 65u) + (vivid ? 0.4f : 0.0f)), 0.0f, 1.0f) * (1.0f - 0.85f * clear) * (1.0f - 0.5f * w.storm) * (1.0f - 0.95f * w.sand), 0.02f);
    k.cloud[3] = w.sand;
    k.terra[2] = 2.6f * (Wander(now.days * 0.25, 68u) - 0.5f); // which way the high streaks lie, slowly turning over the days
    // Only the wind moves the clouds, never the camera (the user's wish): the map is also made over several frames, and
    // a map made where the camera stood a moment ago slid along with it and then snapped back.
    k.drift[0] = w.drift[0], k.drift[1] = w.drift[1];
    k.drift[2] = w.drift[0] * 1.6f, k.drift[3] = w.drift[1] * 1.6f;

    NightSky(now, dark, overcast, clear_night);
    Phenomena(now, dark, overcast);
}

void Look(CFrame **sun_frames, int town) {
    const auto   wall = std::chrono::steady_clock::now();
    const double days = Days();
    // Another sky altogether: a place loaded from elsewhere, the clock moved on, something to look at.
    const bool   away = g.town != town && (wall - g.at > std::chrono::milliseconds(2500) || (g.region == kMoon) != (g.look.kind[0] > 0.5f));
    const Moment now = {days, NightOf(days), static_cast<float>(days - NightOf(days)) * 24.0f, !g.seen || away || std::fabs(days - g.days) > 0.01};
    g.seen = true;
    g.at = wall;
    g.days = days;
    g.town = town;
    g_ticks++;
    g.seconds = std::fmod(g.seconds + 1.0f / 60.0f, 7200.0f);
    gfx::SkyLook &k = g.look;
    if (now.fresh) {
        k = {};
        g.cut += 1.0f;
    }
    constexpr float kAuroraSteps[4] = {0.0f, 14.0f, 26.0f, 44.0f}, kCloudSteps[4] = {22.0f, 34.0f, 48.0f, 64.0f}, kMany[4] = {0.35f, 0.65f, 0.85f, 1.0f};
    Put(k.kind, {g.region == kMoon ? 1.0f : 0.0f, static_cast<float>(std::clamp(Set(kClouds), 0, 3)), g.cut}, kAuroraSteps[std::clamp(Set(kAurora), 0, 3)]);
    k.air[3] = kCloudSteps[std::clamp(Set(kClouds), 0, 3)];
    k.stars[3] = kMany[std::clamp(Set(kStars), 0, 3)];
    // The stars turn once a day and a fifth of the way on, so no two nights in five show the same ones.
    const float turn = static_cast<float>(std::fmod(g.region == kMoon ? g.seconds / 7200.0 : days * 0.2, 1.0) * 2.0 * kPi), tilt = 0.72f;
    const float c = std::cos(turn), s = std::sin(turn), ct = std::cos(tilt), st = std::sin(tilt);
    Put(k.star_turn[0], {c, s * ct, s * st}, k.star_turn[0][3]);
    Put(k.star_turn[1], {-s, c * ct, c * st}, 1.0f);
    Put(k.star_turn[2], {0.0f, -st, ct}, g.seconds);

    const float angle = static_cast<float>((days - std::floor(days)) * 2.0 * kPi) - kPi; // noon 0
    PlaceSun(sun_frames, angle);
    g.sun = OnWheel(angle, 0.0f);
    if (g.region == kMoon) { // Yellow Drops: no air, and the sun and Terra stand where they stand
        k.stars[0] = 1.15f, k.stars[1] = 1.5f, k.stars[2] = 0.0f;
        Put(k.terra, Unit({-0.35f, 0.62f, 0.85f}), 0.17f);
        Put(k.moon_light[0], Unit({0.5f, -0.55f, -0.75f}), 1.0f);
        Meteors(days, now.night, false, false, now.fresh);
    } else {
        TownSky(now, angle);
    }

    static const bool log = std::getenv("KZ_SKY_LOG") != nullptr;
    if (log && (now.fresh || g_ticks % 600 == 0)) {
        std::string up;
        for (int e = 0; e < kEventCount; e++) {
            up += Tonight(e, now.night) ? std::string(" ") + kEventTable[e].name : "";
        }
        std::fprintf(stderr, "celestial: town %d region %d day %.3f, sun %.2f %.2f %.2f, moons %.2f %.2f %.2f / %.2f %.2f %.2f light %.2f %.2f, cover %.2f cloud %.2f wet %.2f, mist %.2f over %.0f (camera %.0f), eclipse %.2f red %.2f\n", town, g.region, days, g.sun[0], g.sun[1], g.sun[2], g.moon[0][0],
                     g.moon[0][1], g.moon[0][2], g.moon[1][0], g.moon[1][1], g.moon[1][2], g.up[0], g.up[1], k.cloud[0], g.weather.cloud, g.weather.wet, g.mist, k.mist[0], mgRenderInfo.position[1], g.eclipse, g.red_moon);
        std::fprintf(stderr, "celestial: spoke %.0f %.0f %.0f, low %.3f %.3f %.3f top %.3f %.3f %.3f sunlight %.2f %.2f %.2f, night %d:%s\n", g_spoke[0], g_spoke[1], g_spoke[2], g.low[0], g.low[1], g.low[2], g.top[0], g.top[1], g.top[2], g.sunlight[0], g.sunlight[1],
                     g.sunlight[2], now.night, up.c_str());
    }
}

// The look goes to the renderer in a draw's vertices: the display lists then carry it, and the camera, as any other.
void Send(const gfx::SkyLook &look) {
    static std::vector<gfx::Vertex3D> packed;
    packed.assign((sizeof(look) + sizeof(gfx::Vertex3D) - 1) / sizeof(gfx::Vertex3D), {});
    std::memcpy(packed.data(), &look, sizeof(look));
    static const std::vector<std::uint32_t> corner = {0, 0, 0};
    const float                             model[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    gfx::MeshConstants                      constants{};
    gfx::MeshTransform                      transform{};
    render::Draw3DSceneConstants(constants, mgRenderInfo, model, &transform);
    constants.flags = gfx::kMeshSky;
    gfx::DrawState      state = render::Draw3DState(mgRenderInfo, false);
    gfx::TextureBinding binding{};
    state.depth_test = gfx::DepthTest::Always;
    state.depth_write = false;
    binding.texture = gfx::kNullTexture;
    gfx::DrawMeshImmediate(packed, corner, constants, binding, state, &transform);
}

// Counts the calendar over 3000 days against how far apart its events should be.
void Check() {
    for (int e = 0; e < kEventCount; e++) {
        int last = -1, least = 99999, most = 0, count = 0;
        for (int night = 0; night < 3000; night++) {
            if (Comes(e, night) == 0) {
                if (last >= 0) {
                    least = std::min(least, night - last), most = std::max(most, night - last);
                }
                last = night;
                count++;
            }
        }
        const Event &v = kEventTable[e];
        const int    spread = e == kVividSunset ? 1 : 2 * v.jitter * v.step;
        const bool   right = count > 1 && least >= v.period * v.step - spread && most <= v.period * v.step + spread;
        std::fprintf(stderr, "celestial: %-16s %3d in 3000 days, %d-%d apart%s\n", v.name, count, least, most, right ? "" : "  WRONG");
    }
}

void FromEnvironment() {
    static const bool once = [] {
        if (const char *show = std::getenv("KZ_SKY"); show != nullptr && *show != '\0') {
            for (std::string_view rest = show; !rest.empty();) { // "full moon,clear night"
                const std::size_t end = rest.find(',');
                std::fprintf(stderr, "celestial: %s\n", CelestialShow(rest.substr(0, end)).c_str());
                rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
            }
        }
        if (std::getenv("KZ_SKY_CHECK") != nullptr) {
            Check();
        }
        return true;
    }();
    (void)once;
}

bool Here() { return g.seen && g.region != kNone && g.region != kMoon && g.town == NowEditMap && CelestialOn(g.town); }

} // namespace

static bool Enabled() {
    static const bool off = [] {
        const char *text = std::getenv("KZ_SKY");
        return text != nullptr && text[0] == '0';
    }();
    return !off && Set(kOn) != 0 && gfx::Recording();
}

bool CelestialOn(int town) { return Enabled() && RegionOf(town) != kNone; }

// From EdDrawSky: true when the game's own sky is to be left out.
bool CelestialDraw(int town, float clock, CFrame **sun) {
    g.drawn = false;
    if (!CelestialOn(town) || gfx::CurrentRenderTarget() != gfx::kMainTarget || SaveData == nullptr || EditMapInfo == nullptr) {
        return false;
    }
    g_clock = std::fmod(clock + 12.0f, 12.0f);
    FromEnvironment();
    g.region = RegionOf(town);
    Look(sun, town);
    g.drawn = true;
    g.look.air[2] = 0.0f;
    Send(g.look);
    return true;
}

// Brownboo (gedit/s04) lies in a cave, and the Dark Heaven (s40) has its storm built round it: both keep the game's own art,
// and only some light is laid over it.
static void Magic() {
    const bool cave = NowEditMap == 14;
    if ((!cave && NowEditMap != 50) || !Enabled() || Set(kVolume) == 0 || gfx::CurrentRenderTarget() != gfx::kMainTarget) {
        return;
    }
    static int   ticks = 0;
    const float  seconds = static_cast<float>(ticks++ % (60 * 3600)) / 60.0f;
    gfx::SkyLook k = {};
    k.air[2] = 1.0f;
    Put(k.kind, {cave ? 3.0f : 2.0f, static_cast<float>(std::clamp(Set(kClouds), 0, 3)), 0.0f}, 0.0f);
    Put(k.mist, {0.0f, 0.0034f, 13.0f}, seconds); // the lake lies at height 0
    Put(k.haze, cave ? V3{0.25f, 0.85f, 0.62f} : V3{0.34f, 0.2f, 0.62f}, cave ? 1.0f : 0.5f);
    if (!cave) {
        const int   window = ticks / 150, at = ticks % 150 - static_cast<int>(Chance(window, 112u) * 80.0f);
        const float turn = Chance(window, 113u) * 2.0f * kPi;
        const float on = at < 0 ? 0.0f : at < 4 ? 1.0f : at < 8 ? 0.25f : at < 12 ? 0.9f : std::max(0.0f, 1.0f - (at - 12) / 26.0f) * 0.55f;
        Put(k.flash, {std::sin(turn), Chance(window, 114u) < 0.7f ? on : 0.0f, std::cos(turn)}, 0.0f);
    }
    Send(k);
}

// From EditMainDraw, before the desert's heat shimmer bends the far land: the haze on that land must bend with it.
void CelestialFarHaze() {
    if (!g.drawn || g.region != kMuska || g.look.haze[3] <= 0.0f) {
        return;
    }
    gfx::SkyLook k = g.look;
    k.mist[1] = k.air[0] = k.air[1] = 0.0f;
    k.air[2] = 1.0f;
    Send(k);
    g.look.haze[3] = 0.0f; // (made anew each frame)
}

// From EditMainDraw, the world drawn and the HUD not yet.
void CelestialAir() {
    const gfx::SkyLook &k = g.look;
    if (std::exchange(g.drawn, false) && g.region != kMoon && k.mist[1] + k.haze[3] + k.air[0] + k.air[1] > 0.0f) {
        if (g.region == TOWN_QUEENS && g.town == TOWN_QUEENS) { // its open sea is the ground's own model, at this height
            Put(g.look.terra, {-20.4f, g.sun[1] > 0.0f ? 1.0f : std::min(g.moonlight * 1.4f, 1.0f), 0.0f}, 0.0f);
        }
        g.look.air[2] = 1.0f;
        Send(g.look);
    }
    Magic();
}

// From EdSetLightParam, with what it has just set for the hour: the sky's say in it.
// Under closed clouds the clear sky's colour is the clouds' grey, darker in a storm.
static void Overcast(float colour[3]) {
    const float closed = Smooth(0.5f, 0.85f, g.look.cloud[0]), grey = (0.3f * colour[0] + 0.59f * colour[1] + 0.11f * colour[2]) * (0.78f - 0.32f * g.weather.storm);
    for (int c = 0; c < 3; c++) {
        colour[c] = Mix(colour[c], grey * (0.94f + 0.06f * static_cast<float>(c)), closed);
    }
}

void CelestialLight(float (*direction)[4], float (*colour)[4], float *ambient, float fog_near, float fog_far, const float fog[3], float intensity, float exponent) {
    if (!Here()) {
        return;
    }
    const float night = 1.0f - g.day, moon = std::min(g.moonlight, 1.6f);
    // By night the game's blue light is the moons': less of it without them, silver with both. Twilight is light enough as the
    // game has it, darker than its midnight.
    const float deep = Smooth(-0.25f, -0.6f, g.sun[1]);
    const float by_moon = Mix(1.0f, 0.74f + 0.5f * moon, deep), left = 1.0f - 0.78f * g.eclipse;
    const float evening = g.day * Smooth(0.42f, 0.04f, g.sun[1]) * (1.0f - g.weather.cloud), most = std::max({g.sunlight[0], g.sunlight[1], g.sunlight[2], 1e-3f});
    const V3    blood = Mix({1.0f, 1.0f, 1.0f}, {1.0f, 0.55f, 0.45f}, 0.6f * g.red_moon * night);
    sceVu0FMATRIX lights;
    sceVu0FVECTOR around;
    sceVu0CopyMatrix(lights, colour);
    sceVu0CopyVector(around, ambient);
    int   far_color[3];
    // Far land goes into its sky: the sky's colour, and no brighter than about the game's, which its land is lit for.
    float sky[3], of_sky = 0.0f, of_game = 0.0f;
    for (int c = 0; c < 3; c++) {
        constexpr float kEye[3] = {0.3f, 0.59f, 0.11f};
        sky[c] = 255.0f * std::pow(std::max(g.low[c], 0.0f), 1.0f / 2.2f);
        of_game += kEye[c] * fog[c];
        of_sky += kEye[c] * sky[c];
    }
    Overcast(sky);
    const float dim = g.fog_dim = std::min(1.0f, 1.05f * of_game / std::max(of_sky, 1.0f));
    static const bool log = std::getenv("KZ_SKY_LOG") != nullptr;
    if (static int calls = 0; log && calls++ % 120 == 0) {
        std::fprintf(stderr, "celestial: fog %.0f %.0f %.0f, sky %.0f %.0f %.0f x %.2f, light %.0f %.0f %.0f / %.0f %.0f %.0f ambient %.0f %.0f %.0f\n", fog[0], fog[1], fog[2], sky[0], sky[1], sky[2], dim, colour[0][0], colour[0][1], colour[0][2], colour[1][0], colour[1][1], colour[1][2], ambient[0], ambient[1], ambient[2]);
    }
    for (int c = 0; c < 3; c++) {
        constexpr float kGreen[3] = {3.0f, 14.0f, 8.0f}, kViolet[3] = {10.0f, 9.0f, 18.0f}, kBolt[3] = {28.0f, 30.0f, 36.0f};
        const float     warm = Mix(1.0f, std::pow(g.sunlight[c] / most, 0.45f) * 1.12f, 0.6f * evening);
        for (int i = 0; i < 4; i++) {
            lights[i][c] *= by_moon * left * warm * blood[c];
        }
        around[c] = around[c] * Mix(1.0f, 0.88f + 0.22f * moon, deep) * (1.0f - 0.55f * g.eclipse) * blood[c] + g.aurora * Mix(kGreen[c], kViolet[c], g.look.aurora[1]) + g.flash * kBolt[c] * (0.4f + 0.6f * night);
        far_color[c] = static_cast<int>(std::clamp(Mix(fog[c], sky[c] * dim, 0.75f + 0.2f * g.eclipse) * (1.0f - 0.6f * g.eclipse), 0.0f, 255.0f));
    }
    MGSetPLight(direction, lights);
    MGSetAmbient(around);
    MGSetFogParm(fog_near, fog_far, far_color[0], far_color[1], far_color[2], intensity, exponent);
}

// ---- For the other mods ----------------------------------------------------------------------------

bool CelestialLightFrom(float dir[3], bool &moon) {
    moon = g.sun[1] < -0.02f;
    const V3 &from = !moon ? g.sun : g.up[0] >= g.up[1] ? g.moon[0] : g.moon[1];
    std::copy(from.begin(), from.end(), dir);
    return from[1] > 0.02f && (moon ? g.moonlight > 0.02f : g.eclipse < 0.7f);
}

CelestialClouds CelestialCloudsNow() { return {{g.weather.drift[0], g.weather.drift[1]}, g.look.cloud[0], kBase}; }

float CelestialCover(float x, float z, float cover) { // shaders/celestial.glsl Cover, step for step
    auto bits = [](int px, int pz) {
        std::uint32_t h = static_cast<std::uint32_t>(px) * 0x27d4eb2du ^ static_cast<std::uint32_t>(pz) * 0x165667b1u;
        h = (h ^ (h >> 15)) * 0x85ebca6bu;
        h = (h ^ (h >> 13)) * 0xc2b2ae35u;
        return static_cast<float>((h ^ (h >> 16)) & 0xffffu) / 65535.0f;
    };
    auto noise = [&bits](float px, float pz) {
        const int   ix = static_cast<int>(std::floor(px)), iz = static_cast<int>(std::floor(pz));
        const float fx = Smooth(0.0f, 1.0f, px - ix), fz = Smooth(0.0f, 1.0f, pz - iz);
        return Mix(Mix(bits(ix, iz), bits(ix + 1, iz), fx), Mix(bits(ix, iz + 1), bits(ix + 1, iz + 1), fx), fz);
    };
    float n = 0.0f, a = 0.5f, px = x / 2600.0f, pz = z / 2600.0f;
    for (int i = 0; i < 4; i++, a *= 0.5f) {
        n += a / 0.9375f * noise(px, pz);
        const float across = 0.8f * px - 0.6f * pz;
        pz = (0.6f * px + 0.8f * pz) * 2.03f + 7.1f;
        px = across * 2.03f + 7.1f;
    }
    n += 0.5f * (noise(x / 12000.0f + 31.0f, z / 12000.0f + 31.0f) - 0.5f);
    const float lo = Mix(0.78f, 0.12f, cover);
    return Smooth(lo, lo + 0.24f, n);
}

bool CelestialWater(float horizon[3], float zenith[3], float dir[3], float light[3], float &grey) {
    if (!Here()) {
        return false;
    }
    bool       moon = false;
    const bool up = CelestialLightFrom(dir, moon);
    for (int c = 0; c < 3; c++) {
        constexpr float kSilver[3] = {0.62f, 0.72f, 0.9f};
        horizon[c] = std::pow(std::max(g.low[c], 0.0f), 1.0f / 2.2f);
        zenith[c] = std::pow(std::max(g.top[c], 0.0f), 1.0f / 2.2f);
        light[c] = !up ? 0.0f : moon ? kSilver[c] * std::min(g.moonlight, 1.2f) : std::pow(std::max(g.sunlight[c], 0.0f), 1.0f / 2.2f);
    }
    grey = Smooth(0.5f, 0.85f, g.look.cloud[0]) * (0.4f + 0.6f * g.weather.storm);
    Overcast(horizon);
    Overcast(zenith);
    return true;
}

const std::vector<const char *> &CelestialShows() {
    static const std::vector<const char *> names = [] {
        std::vector<const char *> v = {"auto", "twin moons", "full moon", "no moon"};
        v.insert(v.end(), std::begin(kForcedNames), std::end(kForcedNames));
        for (const Event &e : kEventTable) {
            v.push_back(e.name);
        }
        return v;
    }();
    return names;
}

#if __has_include("dev_console.hpp")
// The console's way to see a rare thing.
[[maybe_unused]] const bool g_command = DevConsoleAddCommand("sky", "sky <name>: shows something rare in the sky (sky: the names; sky auto: today's)", [](const std::vector<std::string_view> &args) {
    std::string what;
    for (std::size_t i = 1; i < args.size(); i++) { // args[0] is "sky"
        what += (what.empty() ? "" : " ") + std::string(args[i]);
    }
    DevConsolePrint(CelestialShow(what));
});
#endif

std::string CelestialShow(std::string_view what) {
    const int tonight = static_cast<int>(std::floor(Days() + 0.75)) - g_shift; // this night, or by day the coming one
    auto      moved = [&](int night) {
        g_shift = night - tonight;
        return std::string(what) + ": the sky of " + std::to_string(g_shift) + " days on (sky auto: today's)";
    };
    auto of_round = [&](int day) { return tonight + ((day - tonight) % 24 + 24) % 24; }; // of the moons' 24 days
    g.seen = false;                                                                      // the sky is made anew
    if (what == "auto") {
        g_shift = 0;
        std::fill(std::begin(g_forced), std::end(g_forced), false);
        return "the sky is today's again";
    }
    for (int i = 0; i < kForcedCount; i++) {
        if (what == kForcedNames[i]) {
            g_forced[i] = true;
            return i == kHalo || i == kSilver ? moved(of_round(4)) : std::string(what) + " (sky auto: no more)";
        }
    }
    if (what == "full moon" || what == "no moon") {
        return moved(of_round(what == "full moon" ? 12 : 23));
    }
    if (what.starts_with("day ")) {
        return moved(tonight + std::atoi(std::string(what.substr(4)).c_str()));
    }
    for (int e = 0; e < kEventCount; e++) {
        const bool twin = what == "twin moons" && e == kAlignment;
        for (int night = tonight; (twin || what == kEventTable[e].name) && night < tonight + 3000; night++) {
            int k = 0;
            if (Comes(e, night, &k) == (kEventTable[e].nights > 2 ? kEventTable[e].nights / 2 : 0) && (e != kAlignment || (k % 3 == 2) == twin)) {
                return moved(night + (e == kSolarEclipse || e == kVividSunset ? 1 : 0)); // those are of the day after that midnight
            }
        }
    }
    std::string all = "sky day <n>";
    for (const char *name : CelestialShows()) {
        all += std::string(" | ") + name;
    }
    return all;
}

} // namespace dc::game
