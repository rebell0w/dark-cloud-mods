// Weather mod: dynamic weather and a livelier sky over the towns.
//
// The weather (Current): fronts of cloud, rain and storm that build, peak and clear, from smooth noise over the
// save's play time, so nothing is saved and nothing jumps. Clouds gather before the rain and linger after it,
// drizzle grows into rain and, at a front's peak, a storm. With the Seasons mod on (patches/with/Seasons) it
// follows the season: showery spring, thundery summer, wet autumn, snow and blizzards in winter, and Muska
// Lacka's sandstorms at their worst in summer. The ground soaks in about a minute of rain and dries over a few.
// Sky (WeatherSky, after the game's painted sky): two drifting cloud layers on a dome around the camera, lit by
// the time of day, thickening into a grey or dark storm deck, lightning bolts in storms.
// Weather (WeatherDraw, after the town and its effects, before the HUD): rain as 3D streaks around the camera that
// go behind buildings, splashes and puddles on the Georama ground, snow, sand gusts and dust, the overcast, the
// lightning flash and its thunder, and the sound of rain and wind (made here, looped on the port's mixer).
// Wet ground (WeatherWet, per town draw in render/draw3d_visual.cpp): soaked ground and walls darken.
// Cloud shadows (the same call, CloudShade; the mesh shader in weather_clouds.patch): the sky's clouds shade what the
// sun or moon lights as they pass in front of it, and the lens flare goes while the sun is behind one.
// Norune, Matataki and Queens get rain and snow, Muska Lacka sandstorms, Yellow Drops (the moon) nothing.
// Interiors and dungeons don't call it.
// Fog (WeatherFog, as the town sets the hour's light): spells of it at any hour, on noise of their own. It is the town's
// own distance fog drawn in close, so everything the town draws goes into it, and a veil of its colour over the sky.

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

#include "audio/mixer.hpp"
#include "audio/pcm.hpp"
#include "audio/stream.hpp"
#include "character.hpp"
#include "collision.hpp"
#include "editarea.hpp"
#include "editground.hpp"
#include "editloop.hpp"
#include "platform/config.hpp"
#include "editmapscript.hpp"
#include "clsmes.hpp"
#include "data/data_read.hpp"
#include "dataalloc.hpp"
#include "dataread.hpp"
#include "edit.hpp"
#include "edit_in.hpp"
#include "editloop3.hpp"
#include "frame.hpp"
#include "mainselect.hpp"
#include "gfx/gfx.hpp"
#include "mapparts.hpp"
#include "mglib.hpp"
#include "npcharacter.hpp"
#include "render/draw3d.hpp"
#include "render/gs_state.hpp"
#include "render/texture_registry.hpp"
#include "savedata.hpp"
#include "snd.hpp"
#include "sound_effect.h"

namespace dc::render {
int SeasonNow(); // Seasons mod, render/seasons.cpp: called only with that mod on (see SeasonShown)
float SeasonSnowFalling(); // Seasons mod, render/seasons.cpp: called only with that mod on (see FirstSnow)
void GrassSetFoulWeather(bool foul); // Modern Grass & Relief, render/grass.cpp: called only with that mod on (see BirdsAway)
}

namespace dc::game {

namespace {

constexpr double kFront = 60.0 * 60 * 7; // play-time frames between the front noise's points: fronts of minutes
constexpr double kShower = 60.0 * 150;   // showers and lulls within a front
constexpr double kFlutter = 60.0 * 20;   // the rain getting heavier and lighter for half a minute at a time
constexpr double kWindTurn = 60.0 * 60 * 15;
constexpr float  kPi = 3.14159265f;
constexpr float  kWidth = 640.0f, kHeight = 480.0f;
constexpr float  kSkyRadius = 800.0f; // the cloud dome around the camera (world units; Toan is ~15 tall)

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

// sin within about 0.001, for the per-drop patterns of the rain (thousands a frame).
float FastSin(float x) {
    x -= 2.0f * kPi * std::floor(x / (2.0f * kPi) + 0.5f); // to -pi..pi
    const float y = 4.0f / kPi * x - 4.0f / (kPi * kPi) * x * std::abs(x);
    return y + 0.225f * (y * std::abs(y) - y);
}

float Wrap(float a, float m) {
    return a - m * std::floor(a / m);
}

double WrapD(double a, double m) {
    return a - m * std::floor(a / m);
}

// A falling particle's height in a box of `span` from `bottom` that follows the camera. The particle keeps its world
// height (`fallen` below its start) and only wraps at the box's ends, so a camera that rises or a jump doesn't lift
// all of them with it.
float BoxHeight(double fallen, float bottom, float span) {
    return bottom + static_cast<float>(WrapD(-fallen - bottom, span));
}

float Smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

std::uint8_t Byte(float v) {
    return static_cast<std::uint8_t>(std::clamp(v, 0.0f, 255.0f));
}

// ---- What the weather is ----------------------------------------------------------------------

// Smooth noise in 0..1 along x: hashed values at whole x, joined by a quintic, so neither it nor its slope jumps.
float Lattice(std::int64_t k, std::uint32_t seed) {
    const auto lo = static_cast<std::uint32_t>(k), hi = static_cast<std::uint32_t>(static_cast<std::uint64_t>(k) >> 32);
    return static_cast<float>(Hash(lo * 0x9e3779b1u ^ Hash(hi + seed)) >> 8) / 16777215.0f;
}

float Noise1(double x, std::uint32_t seed) {
    const double cell = std::floor(x);
    const auto   k = static_cast<std::int64_t>(cell);
    const auto   f = static_cast<float>(x - cell);
    const float  u = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
    const float  a = Lattice(k, seed);
    return a + (Lattice(k + 1, seed) - a) * u;
}

// How far along a front the town is: high values are rain, the highest storm.
float Front(double frame, std::uint32_t seed) {
    return 0.7f * Noise1(frame / kFront, seed) + 0.3f * Noise1(frame / kShower, seed ^ 0x51ed27u);
}

// The front value that the front stays under for share p of the time, from its own spread (so "rains 36% of the
// time" holds exactly).
float Quantile(float p) {
    static const std::vector<float> sorted = [] {
        std::vector<float> v(16384);
        for (std::size_t i = 0; i < v.size(); i++) {
            v[i] = Front(static_cast<double>(i) * 1373.31, 0x2a6u);
        }
        std::sort(v.begin(), v.end());
        return v;
    }();
    const float       at = std::clamp(p, 0.0f, 1.0f) * static_cast<float>(sorted.size() - 1);
    const std::size_t i = std::min(static_cast<std::size_t>(at), sorted.size() - 2);
    return sorted[i] + (sorted[i + 1] - sorted[i]) * (at - static_cast<float>(i));
}

enum { kSpring, kSummer, kAutumn, kWinter };

// The season the Seasons mod shows (kSpring..kWinter), or -1 when it is off. patches/with/Seasons, applied only
// while that mod is on, makes this return its SeasonNow().
int SeasonShown() {
    return -1;
}

// How surely it snows now, 0..1, while the Seasons mod's winter snow is still building on the ground (its first days):
// it has to keep falling for the snow to lie. 0 without that mod; patches/with/Seasons makes this ask it.
float FirstSnow() {
    return 0.0f;
}

// Steady rain, a storm or a sandstorm: Modern Grass & Relief's town birds stay away. patches/with/Modern Grass &
// Relief, applied only while that mod is on, makes this tell them (GrassSetFoulWeather).
void BirdsAway(bool foul) {
    (void)foul;
}

struct Odds {
    float wet;   // share of the time it rains (snows in winter)
    float storm; // share of the time it storms (a blizzard in winter): the peaks of the rain
    float sand;  // Muska Lacka: share of the time a sandstorm blows
    float fog;   // share of the time there is fog in Norune (Matataki and Queens get more, Muska Lacka none)
};

Odds OddsFor(int season) {
    switch (season) {
    case kSpring:
        return {0.36f, 0.07f, 0.26f, 0.10f}; // showers
    case kSummer:
        return {0.24f, 0.12f, 0.38f, 0.05f}; // mostly fine, but thunderstorms; the desert at its worst
    case kAutumn:
        return {0.40f, 0.08f, 0.28f, 0.16f}; // the wettest
    case kWinter:
        return {0.32f, 0.08f, 0.16f, 0.10f}; // snow and blizzards
    default:
        return {0.33f, 0.10f, 0.30f, 0.10f}; // no Seasons mod
    }
}

// The weather of a town at one moment of play time, before the season's snow and the ground's wet.
struct Fields {
    float wet = 0.0f, storm = 0.0f, sand = 0.0f, cloud = 0.0f, gust = 0.0f, heading = 0.0f, fog = 0.0f;
};

Fields At(int town, double frame, const Odds &odds) {
    const std::uint32_t seed = static_cast<std::uint32_t>(town) * 0x9e3779b9u + 0x5eedu;
    const float         front = Front(frame, seed);
    Fields              f;
    f.gust = Noise1(frame / 900.0, seed ^ 0x6a09e667u);
    f.heading = Noise1(frame / kWindTurn, seed ^ 0xbb67ae85u) * 4.0f * kPi;
    if (town == TOWN_MUSKA_LACKA) {
        f.sand = Smooth(Quantile(1.0f - odds.sand), Quantile(1.0f - odds.sand * 0.4f), front);
        return f;
    }
    // Clouds gather a while before the rain and are full by the time it falls.
    f.cloud = Smooth(Quantile(1.0f - std::min(odds.wet + 0.2f, 0.95f)), Quantile(1.0f - odds.wet * 0.85f), front);
    f.wet = Smooth(Quantile(1.0f - odds.wet), Quantile(1.0f - odds.wet * 0.35f), front);
    f.wet *= 0.8f + 0.2f * Noise1(frame / kFlutter, seed ^ 0x3c6ef372u);
    f.storm = Smooth(Quantile(1.0f - odds.storm), Quantile(1.0f - odds.storm * 0.4f), front);
    // Winter's first snow: light and steady under a grey sky, whatever the front does (heavier when a front comes).
    if (const float first = FirstSnow(); first > 0.0f) {
        f.wet = std::max(f.wet, first * (0.3f + 0.15f * Noise1(frame / kFlutter, seed ^ 0x510e527fu)));
        f.cloud = std::max(f.cloud, 0.9f * first);
    }
    // Fog comes and goes on its own; the damp forest and the harbour get more. Rain thins it, a storm blows it away.
    const float foggy = odds.fog * (town == TOWN_MATATAKI ? 1.25f : town == TOWN_QUEENS ? 1.5f : 1.0f);
    f.fog = Smooth(Quantile(1.0f - foggy), Quantile(1.0f - foggy * 0.4f), Front(frame, seed ^ 0xa54ff53au)) * (1.0f - 0.5f * f.wet) * (1.0f - f.storm);
    return f;
}

struct Weather {
    int   town = -1;
    float wet = 0.0f;    // rain or snow falling, 0..1
    float storm = 0.0f;  // how stormy: heavier, slanted, lightning (a blizzard when it snows)
    float snow = 0.0f;   // the share of it falling as snow (winter with the Seasons mod; sleet for a minute between)
    float sand = 0.0f;   // Muska Lacka's sandstorm
    float cloud = 0.0f;  // overcast
    float fog = 0.0f;    // how thick the fog is
    float soaked = 0.0f; // how wet the ground is
    float gust = 0.0f;   // wind strength, 0..1
    float wind[2] = {1.0f, 0.0f};
    int   frame = 0;     // play time
};

// Rain over the last twelve minutes, older rain counting less (and snow not at all): about a minute of downpour
// soaks the ground, and once it stops the ground dries in about four minutes, its puddles in one or two (DrawPuddles).
float Soaked(int town, double frame, const Odds &odds, float snow) {
    constexpr int    kSamples = 72;
    constexpr double kStep = 600.0;                 // ten seconds
    constexpr double kDry = 60.0 * 90;              // rain a minute and a half ago counts a third
    constexpr double kFill = 60.0 * 60;             // a minute of full rain soaks it
    double           sum = 0.0;
    for (int k = 0; k < kSamples && frame - k * kStep >= 0.0; k++) {
        sum += At(town, frame - k * kStep, odds).wet * std::exp(-k * kStep / kDry) * kStep / kFill;
    }
    return Smooth(0.08f, 1.0f, static_cast<float>(sum)) * (1.0f - snow);
}

// KZ_WEATHER=clear|cloudy|fog|drizzle|rain|storm|snow|blizzard|sand holds one, to look at it (sand only in Muska
// Lacka, the rest everywhere else). False when it isn't set.
bool Forced(Weather &w) {
    const char *forced = std::getenv("KZ_WEATHER");
    if (forced == nullptr || *forced == '\0') {
        return false;
    }
    const std::string_view f(forced);
    w.wet = w.storm = w.snow = w.sand = w.cloud = w.soaked = w.fog = 0.0f;
    if (w.town == TOWN_MUSKA_LACKA) {
        w.sand = f == "sand" ? 1.0f : 0.0f;
    } else if (f == "cloudy") {
        w.cloud = 1.0f;
    } else if (f == "fog") {
        w.fog = 1.0f;
    } else if (f == "drizzle") {
        w.wet = 0.25f, w.cloud = 0.85f, w.soaked = 0.5f;
    } else if (f == "rain") {
        w.wet = 0.65f, w.cloud = 1.0f, w.soaked = 1.0f;
    } else if (f == "storm") {
        w.wet = w.storm = w.cloud = w.soaked = 1.0f;
    } else if (f == "snow") {
        w.wet = 0.6f, w.snow = w.cloud = 1.0f;
    } else if (f == "blizzard") {
        w.wet = w.storm = w.snow = w.cloud = 1.0f;
    }
    return true;
}

void SelfCheck();

// The weather now (cached for the frame: the town's draws ask for it many times). The season's odds and its snow
// ease in over a minute or so when the day turns, so a front doesn't appear from nothing.
Weather Current(int town) {
    static int     cached_town = -1, cached_frame = -1;
    static Weather cached;
    static Odds    odds{};
    static float   snow = 0.0f;
    static int     eased_town = -1, eased_frame = -1;
    if (SaveData == nullptr) {
        return {};
    }
    static const bool check = std::getenv("KZ_WEATHER_CHECK") != nullptr;
    if (check) {
        static const bool done = (SelfCheck(), true);
        (void)done;
    }
    const int frame = SaveData->GetPlayTime();
    if (town == cached_town && frame == cached_frame) {
        return cached;
    }
    const int   season = SeasonShown();
    const Odds  want = OddsFor(season);
    const float want_snow = season == kWinter && town != TOWN_MUSKA_LACKA ? 1.0f : 0.0f;
    const int   step = frame - eased_frame;
    if (eased_frame < 0 || town != eased_town || step < 0 || step > 120) { // a town just entered or a save loaded
        odds = want;
        snow = want_snow;
    } else if (step > 0) {
        const float k = std::min(1.0f, static_cast<float>(step) / 1800.0f);
        odds.wet += (want.wet - odds.wet) * k;
        odds.storm += (want.storm - odds.storm) * k;
        odds.sand += (want.sand - odds.sand) * k;
        odds.fog += (want.fog - odds.fog) * k;
        snow += std::clamp(want_snow - snow, -static_cast<float>(step) / 5400.0f, static_cast<float>(step) / 5400.0f);
    }
    eased_town = town;
    eased_frame = frame;

    const Fields f = At(town, frame, odds);
    Weather      w;
    w.town = town;
    w.frame = frame;
    w.wet = f.wet;
    w.fog = f.fog;
    w.storm = f.storm;
    w.snow = snow;
    w.sand = f.sand;
    w.cloud = f.cloud;
    w.gust = f.gust;
    w.wind[0] = std::cos(f.heading);
    w.wind[1] = std::sin(f.heading);
    if (!Forced(w)) {
        w.soaked = town == TOWN_MUSKA_LACKA ? 0.0f : Soaked(town, frame, odds, snow);
    }
    w.fog = platform::ConfigGet().weather_fog ? w.fog : 0.0f; // Options > Display
    if (!platform::ConfigGet().weather_rain) { // the same clouds pass without their rain; snow still falls
        const float snowing = Smooth(0.8f, 1.0f, w.snow);
        w.wet *= snowing;
        w.storm *= snowing;
        w.soaked = 0.0f;
    }
    cached = w;
    cached_town = town;
    cached_frame = frame;
    return w;
}

// KZ_WEATHER_CHECK=1: a hundred hours of each season's weather against the odds it must keep, and the most it
// changes in a frame (it must never jump). Printed once, on the first frame in a town.
void SelfCheck() {
    bool all = true;
    for (int season = -1; season < 4; season++) {
        const Odds odds = OddsFor(season);
        for (int town : {static_cast<int>(TOWN_NORUNE), static_cast<int>(TOWN_MUSKA_LACKA)}) {
            constexpr double kStep = 30.0, kEnd = 100.0 * 216000.0;
            const bool       desert = town == TOWN_MUSKA_LACKA;
            double           samples = 0, wet = 0, storm = 0, spells = 0, fog = 0;
            bool             was = false;
            float            jump = 0.0f;
            Fields           prev = At(town, 0.0, odds);
            for (double t = kStep; t < kEnd; t += kStep) {
                const Fields f = At(town, t, odds);
                const bool   on = (desert ? f.sand : f.wet) > 0.0f;
                samples++;
                wet += on;
                storm += f.storm > 0.0f;
                fog += f.fog > 0.0f;
                spells += on && !was;
                was = on;
                jump = std::max({jump, std::abs(f.wet - prev.wet), std::abs(f.sand - prev.sand), std::abs(f.cloud - prev.cloud),
                                 std::abs(f.storm - prev.storm), std::abs(f.fog - prev.fog)});
                prev = f;
            }
            const float want = desert ? odds.sand : odds.wet;
            const float got = static_cast<float>(wet / samples), got_storm = static_cast<float>(storm / samples), got_fog = static_cast<float>(fog / samples);
            const float per_frame = jump / static_cast<float>(kStep);
            const bool  ok = std::abs(got - want) < 0.03f && (desert ? got_fog == 0.0f : std::abs(got_storm - odds.storm) < 0.02f && std::abs(got_fog - odds.fog) < 0.025f) && per_frame < 0.004f;
            all = all && ok;
            std::fprintf(stderr, "weather check: season %2d %-6s %s %4.1f%% (odds %2.0f%%), storm %4.1f%% (odds %2.0f%%), fog %4.1f%% (odds %2.0f%%), %4.1f spells in 10 h, most change a frame %.5f: %s\n",
                         season, desert ? "desert" : "green", desert ? "sand" : "wet ", got * 100.0f, want * 100.0f, got_storm * 100.0f,
                         desert ? 0.0f : odds.storm * 100.0f, got_fog * 100.0f, desert ? 0.0f : odds.fog * 100.0f, spells / 10.0, per_frame, ok ? "ok" : "FAIL");
        }
    }
    std::fprintf(stderr, "weather check: %s\n", all ? "all ok" : "FAILED");
}

// ---- What moves ----------------------------------------------------------------------------------

// Frames drawn in a town, and how far the wind has carried the rain, snow, sand and clouds: integrated a frame at
// a time, because the wind turns (multiplying a changing wind by the time would send everything flying).
struct Motion {
    std::int64_t tick = 0;
    double       rain[2] = {}, snow[2] = {}, sand[2] = {}, cloud[2] = {};
};
Motion g_motion;

float RainSlant(const Weather &w) {
    return 0.06f + 0.1f * w.gust + 0.24f * w.storm;
}

void Advance(const Weather &w) {
    Motion     &m = g_motion;
    const float rain = RainSlant(w);
    const float snow = 0.03f + 0.12f * w.gust + 1.0f * w.storm; // world units a frame the wind carries a flake
    const float sand = 0.6f + 0.8f * w.gust;
    const float cloud = 0.7f + 0.6f * w.gust + 0.9f * w.storm;
    m.tick++;
    for (int c = 0; c < 2; c++) {
        m.rain[c] += w.wind[c] * rain;
        m.snow[c] += w.wind[c] * snow;
        m.sand[c] += w.wind[c] * sand;
        m.cloud[c] += w.wind[c] * cloud;
    }
}

// Lightning in a storm: a five-second window may hold a strike (likelier the stormier), a double flicker then a
// fade. Its thunder follows by how far off it struck: a crack and boom at once when close, a softer rumble up to
// three seconds later when far (made by the mod: see Thunder). `bolt` gets where in the sky it struck (radians around).
void Thunder(float far, int which);

float Lightning(std::int64_t tick, float storm, float *bolt = nullptr) {
    constexpr int       kWindow = 300;
    static std::int64_t sounded = -1;
    if (storm <= 0.25f) {
        return 0.0f;
    }
    const std::int64_t window = tick / kWindow;
    std::uint32_t      s = Hash(static_cast<std::uint32_t>(window) * 0x27d4eb2du + 0x7u);
    if (Unit(s) >= 0.55f * Smooth(0.25f, 0.9f, storm)) {
        return 0.0f;
    }
    const int   start = static_cast<int>(Unit(s) * 120.0f);
    const float far = Unit(s); // 0 overhead .. 1 at the horizon
    const float azimuth = Unit(s) * 2.0f * kPi;
    const int   rumble = static_cast<int>(Unit(s) * 6.0f);
    const int   local = static_cast<int>(tick % kWindow) - start;
    if (sounded != window && local >= static_cast<int>(far * 180.0f)) {
        sounded = window;
        Thunder(far, rumble);
    }
    if (local < 0 || local >= 40) {
        return 0.0f;
    }
    if (bolt != nullptr) {
        *bolt = azimuth;
    }
    const float flash = local < 4 ? 1.0f : local < 7 ? 0.15f : local < 11 ? 0.8f : 0.6f * (1.0f - static_cast<float>(local - 11) / 29.0f);
    return flash * (1.0f - 0.45f * far);
}

// The light of the hour (EdGetClock, 0-24): white by day, warm at dawn and dusk, dim blue at night.
void SkyLight(float out[3]) {
    const float h = EdGetClock();
    const float day = Smooth(4.8f, 7.2f, h) * (1.0f - Smooth(17.2f, 19.6f, h));
    const float glow = std::max(std::exp(-(h - 6.3f) * (h - 6.3f)), std::exp(-(h - 18.4f) * (h - 18.4f)));
    const float night[3] = {0.20f, 0.23f, 0.34f}, warm[3] = {1.0f, 0.66f, 0.46f};
    for (int c = 0; c < 3; c++) {
        out[c] = night[c] + (1.0f - night[c]) * day;
        out[c] += (warm[c] - out[c]) * glow * 0.65f;
    }
}

// ---- Cloud, dust, snowflake and puddle textures, made once ----------------------------------

constexpr int kNoise = 256;

// Tiling fractal noise in 0..1.
std::vector<float> CloudField() {
    std::vector<float> field(kNoise * kNoise, 0.0f);
    float              amp = 1.0f;
    for (int octave = 0; octave < 6; octave++) {
        const int cells = 4 << octave;
        const int step = kNoise / cells;
        auto      lattice = [&](int x, int y) {
            return static_cast<float>(Hash(static_cast<std::uint32_t>((x % cells) * 7919 + (y % cells) * 104729 + octave * 15485863)) & 0xFFFF) / 65535.0f;
        };
        for (int y = 0; y < kNoise; y++) {
            for (int x = 0; x < kNoise; x++) {
                const int   cx = x / step, cy = y / step;
                const float fx = Smooth(0.0f, 1.0f, static_cast<float>(x % step) / step);
                const float fy = Smooth(0.0f, 1.0f, static_cast<float>(y % step) / step);
                const float a = lattice(cx, cy), b = lattice(cx + 1, cy), c = lattice(cx, cy + 1), d = lattice(cx + 1, cy + 1);
                field[y * kNoise + x] += amp * ((a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy);
            }
        }
        amp *= 0.52f;
    }
    float lo = 1e9f, hi = -1e9f;
    for (float v : field) {
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    for (float &v : field) {
        v = (v - lo) / std::max(hi - lo, 1e-6f);
    }
    return field;
}

// CloudField at (u, v) in texture units (any value: it tiles), worked out directly as the ground's cloud shadows do
// in the mesh shader (weather_clouds.patch, draw_body.glsl CloudField: keep the two the same). 0.4133934 and
// 1.7982418 are the field's lowest and highest sums before CloudField scales them.
float FieldAt(float u, float v) {
    const float t[2] = {(u - std::floor(u)) * kNoise, (v - std::floor(v)) * kNoise};
    float       sum = 0.0f, amp = 1.0f;
    for (int octave = 0; octave < 6; octave++) {
        const int cells = 4 << octave;
        auto      lattice = [&](int x, int y) {
            return static_cast<float>(Hash(static_cast<std::uint32_t>((x % cells) * 7919 + (y % cells) * 104729 + octave * 15485863)) & 0xFFFF) / 65535.0f;
        };
        const float s[2] = {t[0] * cells / kNoise, t[1] * cells / kNoise};
        const int   cx = static_cast<int>(std::floor(s[0])), cy = static_cast<int>(std::floor(s[1]));
        const float fx = Smooth(0.0f, 1.0f, s[0] - cx), fy = Smooth(0.0f, 1.0f, s[1] - cy);
        const float a = lattice(cx, cy), b = lattice(cx + 1, cy), c = lattice(cx, cy + 1), d = lattice(cx + 1, cy + 1);
        sum += amp * ((a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy);
        amp *= 0.52f;
    }
    return (sum - 0.4133934f) / (1.7982418f - 0.4133934f);
}

// KZ_WEATHER_CHECK: the shader's cloud field must be the sky's, or shadows fall where no cloud is.
void CloudFieldCheck() {
    const std::vector<float> field = CloudField();
    float                    worst = 0.0f;
    for (int y = 0; y < kNoise; y += 7) {
        for (int x = 0; x < kNoise; x += 5) {
            worst = std::max(worst, std::abs(FieldAt(static_cast<float>(x) / kNoise, static_cast<float>(y) / kNoise) - field[y * kNoise + x]));
        }
    }
    std::fprintf(stderr, "weather check: cloud shadow field differs from the sky's by at most %.5f: %s\n", worst, worst < 1e-3f ? "ok" : "FAIL");
}

// A texture from RGBA pixels, with its mip chain box-filtered down (no shimmer at the horizon).
gfx::TextureHandle MakeTexture(std::vector<std::uint8_t> pixels, int size) {
    int levels = 0;
    for (int s = size; s >= 4; s >>= 1) {
        levels++;
    }
    gfx::TextureDesc desc;
    desc.width = desc.height = static_cast<std::uint32_t>(size);
    desc.mip_levels = static_cast<std::uint32_t>(levels);
    desc.has_alpha = true;
    const gfx::TextureHandle texture = gfx::CreateTexture(desc);
    for (int level = 0; texture != gfx::kNullTexture && level < levels; level++) {
        const int s = size >> level;
        gfx::UpdateTextureNow(texture, static_cast<std::uint32_t>(level), 0, 0, static_cast<std::uint32_t>(s), static_cast<std::uint32_t>(s),
                              pixels.data());
        std::vector<std::uint8_t> half(static_cast<std::size_t>(s / 2) * (s / 2) * 4);
        for (int y = 0; y < s / 2; y++) {
            for (int x = 0; x < s / 2; x++) {
                for (int c = 0; c < 4; c++) {
                    const int sum = pixels[((2 * y) * s + 2 * x) * 4 + c] + pixels[((2 * y) * s + 2 * x + 1) * 4 + c] +
                                    pixels[((2 * y + 1) * s + 2 * x) * 4 + c] + pixels[((2 * y + 1) * s + 2 * x + 1) * 4 + c];
                    half[(y * (s / 2) + x) * 4 + c] = static_cast<std::uint8_t>(sum / 4);
                }
            }
        }
        pixels = std::move(half);
    }
    return texture;
}

enum CloudLook { kFair, kGrey, kStormy, kWisps, kLooks };

struct Textures {
    bool               made = false;
    gfx::TextureHandle clouds[kLooks] = {};
    gfx::TextureHandle dust = gfx::kNullTexture;
    gfx::TextureHandle flake = gfx::kNullTexture;
    gfx::TextureHandle puddle = gfx::kNullTexture; // four shapes, one to a quarter
    gfx::TextureHandle print = gfx::kNullTexture;  // a boot print, toe up (v 0)
    gfx::TextureHandle streak = gfx::kNullTexture; // a falling drop's blur: soft across (u), tail (v 0) to head (v 1)
};

const Textures &Make() {
    static Textures t;
    if (t.made) {
        return t;
    }
    t.made = true;
    const std::vector<float> field = CloudField();
    // How much sky each look covers, how dark its thick parts get, how soft its edges are.
    const float cover[kLooks] = {0.58f, 0.36f, 0.16f, 0.62f};
    const float shade[kLooks] = {0.32f, 0.5f, 0.62f, 0.1f};
    const float soft[kLooks] = {0.3f, 0.35f, 0.4f, 0.5f};
    for (int look = 0; look < kLooks; look++) {
        std::vector<std::uint8_t> px(kNoise * kNoise * 4);
        for (int y = 0; y < kNoise; y++) {
            for (int x = 0; x < kNoise; x++) {
                float n = field[y * kNoise + x];
                if (look == kWisps) { // streaked along x: high cirrus (rows squeezed 3:1; whole steps only, so it still tiles)
                    n = 0.5f * n + 0.5f * field[((y * 3) % kNoise) * kNoise + x];
                }
                const float d = std::clamp((n - cover[look]) / (1.0f - cover[look]), 0.0f, 1.0f);
                // Light thin edges, darker thick cores, and a darker underside where the cloud thickens
                // towards (the light comes from +y in texture space).
                const float below = field[((y + 6) % kNoise) * kNoise + x];
                const float lit = 1.0f - shade[look] * std::pow(d, 0.7f) - 0.18f * std::clamp(below - n, 0.0f, 0.3f) / 0.3f;
                const std::size_t i = (static_cast<std::size_t>(y) * kNoise + x) * 4;
                px[i] = px[i + 1] = Byte(255.0f * lit);
                px[i + 2] = Byte(255.0f * std::min(1.0f, lit * 1.04f));
                px[i + 3] = Byte(255.0f * Smooth(0.0f, soft[look], d));
            }
        }
        t.clouds[look] = MakeTexture(std::move(px), kNoise);
    }
    // A soft, lumpy puff of dust.
    {
        constexpr int             kPuff = 64;
        std::vector<std::uint8_t> px(kPuff * kPuff * 4);
        for (int y = 0; y < kPuff; y++) {
            for (int x = 0; x < kPuff; x++) {
                const float dx = (x + 0.5f) / kPuff * 2.0f - 1.0f, dy = (y + 0.5f) / kPuff * 2.0f - 1.0f;
                const float r = std::sqrt(dx * dx + dy * dy);
                const float n = field[(y * 4) * kNoise + x * 4];
                const std::size_t i = (static_cast<std::size_t>(y) * kPuff + x) * 4;
                px[i] = px[i + 1] = px[i + 2] = 255;
                px[i + 3] = Byte(255.0f * (1.0f - Smooth(0.25f, 1.0f, r)) * (0.55f + 0.45f * n));
            }
        }
        t.dust = MakeTexture(std::move(px), kPuff);
    }
    // A snowflake as it looks in the air: a soft round dot, brightest in the middle.
    {
        constexpr int             kFlake = 32;
        std::vector<std::uint8_t> px(kFlake * kFlake * 4);
        for (int y = 0; y < kFlake; y++) {
            for (int x = 0; x < kFlake; x++) {
                const float dx = (x + 0.5f) / kFlake * 2.0f - 1.0f, dy = (y + 0.5f) / kFlake * 2.0f - 1.0f;
                const float r = std::sqrt(dx * dx + dy * dy);
                const std::size_t i = (static_cast<std::size_t>(y) * kFlake + x) * 4;
                px[i] = px[i + 1] = px[i + 2] = 255;
                px[i + 3] = Byte(255.0f * (1.0f - Smooth(0.15f, 1.0f, r)));
            }
        }
        t.flake = MakeTexture(std::move(px), kFlake);
    }
    // Puddles: four ragged-edged shapes, a little thinner towards their rims.
    {
        constexpr int             kSize = 128, kHalf = kSize / 2;
        std::vector<std::uint8_t> px(kSize * kSize * 4);
        for (int y = 0; y < kSize; y++) {
            for (int x = 0; x < kSize; x++) {
                const int   q = (y / kHalf) * 2 + x / kHalf;
                const float dx = (x % kHalf + 0.5f) / kHalf * 2.0f - 1.0f, dy = (y % kHalf + 0.5f) / kHalf * 2.0f - 1.0f;
                const float r = std::sqrt(dx * dx + dy * dy);
                const float n = field[((y * 2 + q * 61) % kNoise) * kNoise + (x * 2 + q * 97) % kNoise];
                const float edge = 0.62f + 0.32f * (n - 0.5f);
                const std::size_t i = (static_cast<std::size_t>(y) * kSize + x) * 4;
                px[i] = px[i + 1] = px[i + 2] = 255;
                px[i + 3] = Byte(255.0f * (1.0f - Smooth(edge - 0.16f, edge, r)) * (0.8f + 0.2f * Smooth(0.0f, edge, edge - r)));
            }
        }
        t.puddle = MakeTexture(std::move(px), kSize);
    }
    // A boot print, toe at the top: a broad sole and a smaller heel apart from it, soft at the edges, deepest in the
    // middle of each.
    {
        constexpr int             kPrint = 64;
        std::vector<std::uint8_t> px(kPrint * kPrint * 4);
        auto oval = [](float x, float y, float cy, float rx, float ry) {
            const float r = std::sqrt((x / rx) * (x / rx) + ((y - cy) / ry) * ((y - cy) / ry));
            return (1.0f - Smooth(0.55f, 1.0f, r)) * (0.75f + 0.25f * (1.0f - Smooth(0.0f, 0.8f, r)));
        };
        for (int y = 0; y < kPrint; y++) {
            for (int x = 0; x < kPrint; x++) {
                const float dx = (x + 0.5f) / kPrint * 2.0f - 1.0f, dy = (y + 0.5f) / kPrint * 2.0f - 1.0f;
                const std::size_t i = (static_cast<std::size_t>(y) * kPrint + x) * 4;
                px[i] = px[i + 1] = px[i + 2] = 255;
                px[i + 3] = Byte(255.0f * std::max(oval(dx, dy, -0.3f, 0.9f, 0.66f), oval(dx, dy, 0.64f, 0.72f, 0.33f)));
            }
        }
        t.print = MakeTexture(std::move(px), kPrint);
    }
    // A drop's streak as the eye sees it: soft-edged across, faint at its tail, brightest just behind its rounded head.
    {
        constexpr int             kStreak = 32;
        std::vector<std::uint8_t> px(kStreak * kStreak * 4);
        for (int y = 0; y < kStreak; y++) {
            for (int x = 0; x < kStreak; x++) {
                const float across = (x + 0.5f) / kStreak * 2.0f - 1.0f, along = (y + 0.5f) / kStreak;
                const float body = std::exp(-across * across * 5.0f);
                const float run = Smooth(0.0f, 0.8f, along) * (1.0f - Smooth(0.9f, 1.0f, along));
                const std::size_t i = (static_cast<std::size_t>(y) * kStreak + x) * 4;
                px[i] = px[i + 1] = px[i + 2] = 255;
                px[i + 3] = Byte(255.0f * body * run);
            }
        }
        t.streak = MakeTexture(std::move(px), kStreak);
    }
    return t;
}

// KZ_WEATHER_PROF=1: how long each part takes on the game's thread, averaged over 120 calls, to stderr.
struct Prof {
    const char                           *name;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    explicit Prof(const char *n) : name(n) {}
    ~Prof() {
        static const bool on = std::getenv("KZ_WEATHER_PROF") != nullptr;
        if (!on) {
            return;
        }
        static std::unordered_map<std::string_view, std::pair<double, int>> parts;
        auto &[total, n] = parts[name];
        total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        if (++n == 120) {
            std::fprintf(stderr, "weather: %s %.2f ms a frame\n", name, total / n);
            total = 0.0, n = 0;
        }
    }
};

// ---- Drawing in the world ---------------------------------------------------------------------

struct Mesh {
    std::vector<gfx::Vertex3D> v;
    std::vector<std::uint32_t> i;
};

void Vert(Mesh &m, const float p[3], float u, float v, const float rgb[3], float a) {
    gfx::Vertex3D x{};
    x.position[0] = p[0];
    x.position[1] = p[1];
    x.position[2] = p[2];
    x.normal[1] = 1.0f;
    x.uv[0] = u;
    x.uv[1] = v;
    x.color[0] = Byte(rgb[0]);
    x.color[1] = Byte(rgb[1]);
    x.color[2] = Byte(rgb[2]);
    x.color[3] = Byte(a);
    m.v.push_back(x);
}

void QuadIndices(Mesh &m) {
    const auto f = static_cast<std::uint32_t>(m.v.size() - 4);
    m.i.insert(m.i.end(), {f, f + 1, f + 2, f, f + 2, f + 3});
}

// A thin camera-facing ribbon from a to b; alphas at each end. Colours: 255 is full; alpha: 128 is.
void Ribbon(Mesh &m, const float a[3], const float b[3], float width, const float cam[3], const float rgb[3], float alpha_a, float alpha_b) {
    const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float e[3] = {cam[0] - a[0], cam[1] - a[1], cam[2] - a[2]};
    float       s[3] = {d[1] * e[2] - d[2] * e[1], d[2] * e[0] - d[0] * e[2], d[0] * e[1] - d[1] * e[0]};
    const float len = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    if (len < 1e-6f) {
        return;
    }
    for (float &c : s) {
        c *= 0.5f * width / len;
    }
    const float p0[3] = {a[0] - s[0], a[1] - s[1], a[2] - s[2]}, p1[3] = {a[0] + s[0], a[1] + s[1], a[2] + s[2]};
    const float p2[3] = {b[0] + s[0], b[1] + s[1], b[2] + s[2]}, p3[3] = {b[0] - s[0], b[1] - s[1], b[2] - s[2]};
    Vert(m, p0, 0, 0, rgb, alpha_a);
    Vert(m, p1, 1, 0, rgb, alpha_a);
    Vert(m, p2, 1, 1, rgb, alpha_b);
    Vert(m, p3, 0, 1, rgb, alpha_b);
    QuadIndices(m);
}

// A flat ring on the ground, r0 inside to r1 outside, fading towards its inner edge.
void Ring(Mesh &m, float cx, float y, float cz, float r0, float r1, const float rgb[3], float alpha, int step = 1) {
    static const auto turn = [] { // the eleven points round, worked out once
        std::array<std::array<float, 2>, 11> t{};
        for (int k = 0; k <= 10; k++) {
            t[k] = {std::cos(2.0f * kPi * k / 10.0f), std::sin(2.0f * kPi * k / 10.0f)};
        }
        return t;
    }();
    for (int k = 0; k < 10; k += step) { // step 2: five sides, for rings a few pixels wide
        const float c0 = turn[k][0], s0 = turn[k][1], c1 = turn[k + step][0], s1 = turn[k + step][1];
        const float p0[3] = {cx + r0 * c0, y, cz + r0 * s0}, p1[3] = {cx + r1 * c0, y, cz + r1 * s0};
        const float p2[3] = {cx + r1 * c1, y, cz + r1 * s1}, p3[3] = {cx + r0 * c1, y, cz + r0 * s1};
        Vert(m, p0, 0, 0, rgb, alpha * 0.3f);
        Vert(m, p1, 0, 0, rgb, alpha);
        Vert(m, p2, 0, 0, rgb, alpha);
        Vert(m, p3, 0, 0, rgb, alpha * 0.3f);
        QuadIndices(m);
    }
}

// Drawn in world space through the camera the town was drawn with: blended, never writing depth,
// tested against the town's depth when `depth` (rain behind a house is hidden).
void DrawWorld(const Mesh &m, gfx::TextureHandle texture, bool depth, bool fog) {
    if (m.i.empty()) {
        return;
    }
    const float model[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    gfx::MeshConstants  constants{};
    gfx::MeshTransform  transform{};
    render::Draw3DSceneConstants(constants, mgRenderInfo, model, &transform);
    constants.flags = gfx::kMeshVertexColor | (fog ? gfx::kMeshFog : 0u);
    for (int d = 0; d < 4; d++) {
        constants.diffuse[d] = constants.ambient_material[d] = 1.0f;
    }
    gfx::DrawState state = render::Draw3DState(mgRenderInfo, fog);
    state.blend = true;
    state.alpha.a = 0; // (Cs - Cd) * As + Cd, whatever the effects before left set
    state.alpha.b = 1;
    state.alpha.c = 0;
    state.alpha.d = 1;
    state.depth_test = depth ? gfx::DepthTest::GEqual : gfx::DepthTest::Always;
    state.depth_write = false;
    state.alpha_test = false;
    state.cull = gfx::CullMode::None;
    gfx::TextureBinding binding{};
    binding.texture = texture;
    binding.wrap_u = binding.wrap_v = gfx::Wrap::Repeat;
    gfx::DrawMeshImmediate(m.v, m.i, constants, binding, state, &transform);
}

struct View {
    float cam[3];
    float forward[3]; // flat, xz
    float right[3], up[3];
    float ground;     // Toan's feet
    float feet[2];    // and where he stands, xz
};

// The Georama ground of the town at (x, z): its height there and what is built on the cell (MapPartsSubtype, -1
// for nothing). False off the grid. Read straight from the grid, with its bounds checked (the game's own lookup
// reads one cell past the far edges).
struct Cell {
    float y = 0.0f;
    int   built = -1;
    float lift = 0.0f; // the built part's CMapParts::lift
};

// How far the game raises the surface of the part built on a cell at p (CMapParts::DrawLOD, mapparts.cpp): a road
// stands a little above the grid, more the further it is from the eye. Puddles and splashes sit on top of that.
float Raised(const Cell &cell, const float p[3]) {
    if (cell.lift > 1.0f) {
        return 0.1f;
    }
    if (cell.lift <= 0.0f) {
        return 0.0f;
    }
    const auto &m = mgRenderInfo.view_scaled;
    return cell.lift / 1000.0f * std::max(0.0f, m[0][2] * p[0] + m[1][2] * p[1] + m[2][2] * p[2] + m[3][2]);
}

bool GridCell(float x, float z, Cell &out) {
    const CEditGround *ground = pEditGround;
    if (ground == nullptr) {
        return false;
    }
    for (const CEditArea *area : ground->areas) {
        if (area == nullptr) {
            break;
        }
        if (area->unit_size <= 0.0f) {
            continue;
        }
        const float fx = (x - area->offset_x + 0.1f) / area->unit_size, fz = (z - area->offset_z + 0.1f) / area->unit_size;
        if (fx < 0.0f || fz < 0.0f) {
            continue;
        }
        const int ix = static_cast<int>(fx), iz = static_cast<int>(fz);
        if (ix >= std::min(area->width, 16) || iz >= std::min(area->height, 16)) {
            continue;
        }
        const CEditAreaCell &cell = area->grid[ix][iz];
        out.y = area->offset_y + static_cast<float>(cell.altitude) * area->unit_alt;
        out.built = cell.parts_extra;
        out.lift = cell.parts_extra != -1 && cell.parts_id >= 0 && cell.parts_id < 128 ? ground->parts[cell.parts_id].lift : 0.0f;
        return true;
    }
    return false;
}

bool Watery(int built) {
    return built == MAP_PARTS_SUBTYPE_RIVER || built == MAP_PARTS_SUBTYPE_LAKE || built == MAP_PARTS_SUBTYPE_ON_RIVER ||
           built == MAP_PARTS_SUBTYPE_BRIDGE;
}

// Can the camera see a point d (from the camera) give or take `margin`? A wide cone round the view, so it never
// clips what is on screen (wider camera options included); it skips the rain and splashes behind and beside it.
bool InView(const View &v, float dx, float dy, float dz, float margin) {
    const float along = dx * v.forward[0] + dy * v.forward[1] + dz * v.forward[2];
    if (along < -margin) {
        return false;
    }
    const float side = std::abs(dx * v.right[0] + dy * v.right[1] + dz * v.right[2]);
    const float up = std::abs(dx * v.up[0] + dy * v.up[1] + dz * v.up[2]);
    return side <= 1.7f * along + margin && up <= 1.1f * along + margin;
}

View ViewNow() {
    View v{};
    const RenderInfo &info = mgRenderInfo;
    for (int c = 0; c < 3; c++) {
        v.cam[c] = info.position[c];
        v.right[c] = info.view[c][0];
        v.up[c] = -info.view[c][1]; // eye y runs down the screen
        v.forward[c] = info.view[c][2];
    }
    const float r = std::sqrt(v.right[0] * v.right[0] + v.right[1] * v.right[1] + v.right[2] * v.right[2]);
    const float u = std::sqrt(v.up[0] * v.up[0] + v.up[1] * v.up[1] + v.up[2] * v.up[2]);
    for (int c = 0; c < 3; c++) {
        v.right[c] /= std::max(r, 1e-6f);
        v.up[c] /= std::max(u, 1e-6f);
    }
    v.forward[1] = 0.0f;
    const float f = std::sqrt(v.forward[0] * v.forward[0] + v.forward[2] * v.forward[2]);
    v.forward[0] /= std::max(f, 1e-6f);
    v.forward[2] /= std::max(f, 1e-6f);
    v.ground = v.cam[1] - 20.0f;
    v.feet[0] = v.cam[0] + v.forward[0] * 10.0f;
    v.feet[1] = v.cam[2] + v.forward[2] * 10.0f;
    if (Chara != nullptr) {
        float at[4] = {};
        Chara->GetPosition(at);
        v.ground = at[1];
        v.feet[0] = at[0];
        v.feet[1] = at[2];
    }
    // No Toan near the camera (a flyover, a scene elsewhere): the weather goes in front of the camera instead.
    if (std::hypot(v.feet[0] - v.cam[0], v.feet[1] - v.cam[2]) > 200.0f) {
        v.feet[0] = v.cam[0] + v.forward[0] * 60.0f;
        v.feet[1] = v.cam[2] + v.forward[2] * 60.0f;
        v.ground = v.cam[1] - 25.0f;
    }
    if (std::getenv("KZ_WEATHER_LOG") != nullptr && SaveData != nullptr && SaveData->GetPlayTime() % 120 == 0) {
        Cell        cell;
        const bool  grid = GridCell(v.feet[0], v.feet[1], cell);
        std::fprintf(stderr, "weather: cam %.1f %.1f %.1f  feet y %.1f xz %.1f %.1f  grid %s y %.1f built %d  fwd %.2f %.2f  clock %.2f  mode %d\n",
                     v.cam[0], v.cam[1], v.cam[2], v.ground, v.feet[0], v.feet[1], grid ? "on" : "off", cell.y, cell.built,
                     v.forward[0], v.forward[2], EdGetClock(), GameMode);
        static const CEditGround *dumped = nullptr;
        if (pEditGround != nullptr && pEditGround != dumped) {
            dumped = pEditGround;
            for (int a = 0; a < 4 && pEditGround->areas[a] != nullptr; a++) {
                const CEditArea &area = *pEditGround->areas[a];
                std::fprintf(stderr, "weather: grid area %d x %.1f..%.1f z %.1f..%.1f y %.1f (%dx%d cells of %.1f)\n", a, area.offset_x,
                             area.offset_x + area.unit_size * area.width, area.offset_z, area.offset_z + area.unit_size * area.height,
                             area.offset_y, area.width, area.height, area.unit_size);
                // What is built where, a row per z: . nothing, = road, # a part, ~ water, B bridge; the digit is the height.
                for (int z = 0; z < std::min(area.height, 16); z++) {
                    std::string row;
                    for (int x = 0; x < std::min(area.width, 16); x++) {
                        const CEditAreaCell &cell = area.grid[x][z];
                        const int            b = cell.parts_extra;
                        row += b == -1 ? '.' : b == MAP_PARTS_SUBTYPE_ROAD ? '=' : b == MAP_PARTS_SUBTYPE_BRIDGE ? 'B' : Watery(b) ? '~' : '#';
                        row += static_cast<char>('0' + std::clamp(cell.altitude, 0, 9));
                    }
                    std::fprintf(stderr, "weather:   z %2d %s\n", z, row.c_str());
                }
            }
        }
    }
    return v;
}

// ---- What's overhead ----------------------------------------------------------------------------

// Rain stops under an arch, a porch, an overhang: per 3-unit column of the town, the height of the highest of its
// collision triangles there (what Toan walks on and bumps into; the drawn models have no lookup). Rain below that
// is under cover. Worked out a few hundred columns a frame, nearest Toan first, and kept for the town.
constexpr float kCoverCell = 3.0f;

struct CoverMap {
    int                                     town = -1;
    std::unordered_map<std::int64_t, float> top; // column -> highest surface (-1e9: none)
};
CoverMap g_cover;

std::int64_t CoverKey(int cx, int cz) {
    return (static_cast<std::int64_t>(cx) << 32) ^ static_cast<std::uint32_t>(cz);
}

// The highest collision triangle over (x, z), from y - 400 to y + 600; false where there is none.
bool HighestSurface(float x, float y, float z, float &out) {
    static std::vector<CCPoly> polys(4096);
    if (pEditGround == nullptr) {
        return false;
    }
    CBoxVu0 box;
    box.min[0] = x - 0.5f, box.min[1] = y - 400.0f, box.min[2] = z - 0.5f, box.min[3] = 1.0f;
    box.max[0] = x + 0.5f, box.max[1] = y + 600.0f, box.max[2] = z + 0.5f, box.max[3] = 1.0f;
    const int count = std::min(pEditGround->PickUpPoly(polys.data(), box, 0), static_cast<int>(polys.size()));
    bool      found = false;
    for (int i = 0; i < count; ++i) {
        if (polys[i].attr.ignore_mask != 0) {
            continue; // an invisible limit some checks pass through (Norune has a ceiling at 70 over open ground)
        }
        const float *a = polys[i].vertex[0], *b = polys[i].vertex[1], *c = polys[i].vertex[2];
        const float  d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]);
        if (std::abs(d) < 1e-4f) {
            continue; // a wall, edge on from above
        }
        const float u = ((b[2] - c[2]) * (x - c[0]) + (c[0] - b[0]) * (z - c[2])) / d;
        const float v = ((c[2] - a[2]) * (x - c[0]) + (a[0] - c[0]) * (z - c[2])) / d;
        if (u < -0.001f || v < -0.001f || u + v > 1.001f) {
            continue;
        }
        const float h = u * a[1] + v * b[1] + (1.0f - u - v) * c[1];
        if (!found || h > out) {
            out = h;
            found = true;
        }
    }
    return found;
}

// Fill in the columns around Toan, nearest first, `budget` new ones a frame: out to where splashes land, which sit on
// these tops. Forgotten on a new town and while the Georama is being edited (parts move).
void UpdateCover(int town, const View &view, int budget) {
    Prof prof("cover");
    const bool editing = GameMode == ED_MODE_GEORAMA || GameMode == ED_MODE_GEORAMA_MENU_INIT || GameMode == ED_MODE_GEORAMA_MENU ||
                         GameMode == ED_MODE_RETURN_MENU_GEORAMA;
    if (g_cover.town != town || editing || g_cover.top.size() > 400000) {
        g_cover.top.clear();
        g_cover.town = town;
        if (editing) {
            return;
        }
    }
    static std::vector<std::pair<int, int>> order; // column offsets out to the rain's reach, nearest first
    if (order.empty()) {
        constexpr int kR = 46; // 140 units
        for (int dz = -kR; dz <= kR; dz++) {
            for (int dx = -kR; dx <= kR; dx++) {
                if (dx * dx + dz * dz <= kR * kR) {
                    order.emplace_back(dx, dz);
                }
            }
        }
        std::ranges::sort(order, {}, [](const auto &o) { return o.first * o.first + o.second * o.second; });
    }
    const int  fx = static_cast<int>(std::floor(view.feet[0] / kCoverCell)), fz = static_cast<int>(std::floor(view.feet[1] / kCoverCell));
    static int done_x = INT32_MIN, done_z = INT32_MIN; // every column round there known: nothing to look for
    if (fx == done_x && fz == done_z && !g_cover.top.empty()) {
        return;
    }
    done_x = fx, done_z = fz;
    for (const auto &[dx, dz] : order) {
        if (budget <= 0) {
            done_x = INT32_MIN; // more to find next frame
            break;
        }
        const std::int64_t key = CoverKey(fx + dx, fz + dz);
        if (g_cover.top.contains(key)) {
            continue;
        }
        float h = -1e9f;
        HighestSurface((static_cast<float>(fx + dx) + 0.5f) * kCoverCell, view.ground, (static_cast<float>(fz + dz) + 0.5f) * kCoverCell, h);
        g_cover.top.emplace(key, h);
        budget--;
    }
    if (std::getenv("KZ_WEATHER_LOG") != nullptr && SaveData != nullptr && SaveData->GetPlayTime() % 120 == 0) {
        const auto it = g_cover.top.find(CoverKey(fx, fz));
        std::fprintf(stderr, "weather: cover over Toan %.1f (feet %.1f), %zu columns known\n", it == g_cover.top.end() ? -1e9f : it->second,
                     view.ground, g_cover.top.size());
    }
}

// Is (x, y, z) under something, `margin` units or more below its top? Unknown columns count as open sky.
bool Covered(float x, float y, float z, float margin) {
    const auto it = g_cover.top.find(CoverKey(static_cast<int>(std::floor(x / kCoverCell)), static_cast<int>(std::floor(z / kCoverCell))));
    return it != g_cover.top.end() && y + margin < it->second;
}

// KZ_WEATHER_COVERSCAN: once in each town, list where its collision has something over the ground with room to
// stand under it (arches, overhangs, porches), to find them for testing.
void CoverScan(int town, const View &view) {
    static int scanned = -1;
    if (scanned == town || std::getenv("KZ_WEATHER_COVERSCAN") == nullptr || pEditGround == nullptr || SaveData == nullptr) {
        return;
    }
    scanned = town;
    static std::vector<CCPoly> polys(4096);
    int                        found = 0;
    for (float z = -1500.0f; z <= 1500.0f; z += 10.0f) {
        for (float x = -1500.0f; x <= 1500.0f; x += 10.0f) {
            CBoxVu0 box;
            box.min[0] = x - 0.5f, box.min[1] = view.ground - 400.0f, box.min[2] = z - 0.5f, box.min[3] = 1.0f;
            box.max[0] = x + 0.5f, box.max[1] = view.ground + 600.0f, box.max[2] = z + 0.5f, box.max[3] = 1.0f;
            const int          count = std::min(pEditGround->PickUpPoly(polys.data(), box, 0), static_cast<int>(polys.size()));
            std::vector<float> hs;
            std::string        kinds;
            for (int i = 0; i < count; ++i) {
                const float *a = polys[i].vertex[0], *b = polys[i].vertex[1], *c = polys[i].vertex[2];
                const float  d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]);
                if (std::abs(d) < 1e-4f || polys[i].attr.ignore_mask != 0) {
                    continue;
                }
                const float u = ((b[2] - c[2]) * (x - c[0]) + (c[0] - b[0]) * (z - c[2])) / d;
                const float v = ((c[2] - a[2]) * (x - c[0]) + (a[0] - c[0]) * (z - c[2])) / d;
                if (u >= -0.001f && v >= -0.001f && u + v <= 1.001f) {
                    hs.push_back(u * a[1] + v * b[1] + (1.0f - u - v) * c[1]);
                    kinds += std::format(" [{:.1f} g{} f{} a{} m{} n{:.2f}]", hs.back(), polys[i].attr.ground_kind, polys[i].attr.foot_sound,
                                         polys[i].attr.area_kind, polys[i].attr.ignore_mask, polys[i].normal[1]);
                }
            }
            std::ranges::sort(hs);
            for (std::size_t k = 1; k < hs.size(); k++) {
                if (hs[k] - hs[k - 1] > 18.0f && found < 400) { // room for Toan (~15) between two surfaces
                    std::fprintf(stderr, "weather: cover at %.0f %.0f: floor %.1f roof %.1f (%zu surfaces)%s\n", x, z, hs[k - 1], hs[k], hs.size(), kinds.c_str());
                    found++;
                    break;
                }
            }
        }
    }
    std::fprintf(stderr, "weather: cover scan of town %d: %d columns with room under\n", town, found);
}

// ---- The sky ------------------------------------------------------------------------------------

constexpr int kRings = 20, kSegments = 48;

// One layer of the dome. `colour(dir, rgb, alpha)` and uv from the dome direction projected onto a cloud
// plane `scale` across, drifting by `offset`.
template <class Colour>
void Dome(Mesh &m, const float cam[3], float scale, const float offset[2], Colour colour) {
    m.v.clear();
    m.i.clear();
    for (int r = 0; r <= kRings; r++) {
        const float el = -0.06f + (1.5707963f + 0.06f) * static_cast<float>(r) / kRings;
        for (int s = 0; s <= kSegments; s++) {
            const float az = 6.2831853f * static_cast<float>(s) / kSegments;
            const float dir[3] = {std::cos(el) * std::cos(az), std::sin(el), std::cos(el) * std::sin(az)};
            const float p[3] = {cam[0] + dir[0] * kSkyRadius, cam[1] + dir[1] * kSkyRadius, cam[2] + dir[2] * kSkyRadius};
            const float lift = std::max(dir[1], 0.08f);
            float       rgb[3], a;
            colour(dir, rgb, a);
            Vert(m, p, dir[0] / lift * scale + offset[0] + cam[0] / 4000.0f, dir[2] / lift * scale + offset[1] + cam[2] / 4000.0f, rgb, a);
        }
    }
    for (int r = 0; r < kRings; r++) {
        for (int s = 0; s < kSegments; s++) {
            const auto a = static_cast<std::uint32_t>(r * (kSegments + 1) + s), b = a + kSegments + 1;
            m.i.insert(m.i.end(), {a, a + 1, b + 1, a, b + 1, b});
        }
    }
}

void DrawBolt(const float cam[3], float azimuth, float flash, std::int64_t tick) {
    Mesh          glow, core;
    std::uint32_t s = static_cast<std::uint32_t>(tick / 300) * 0x9e3779b1u;
    float         prev[3] = {};
    const float   white[3] = {235.0f, 240.0f, 255.0f}, blue[3] = {170.0f, 190.0f, 255.0f};
    float         az = azimuth;
    for (int k = 0; k <= 12; k++) {
        const float el = 0.42f * (1.0f - static_cast<float>(k) / 12.0f) - 0.02f;
        az += (Unit(s) - 0.5f) * 0.05f;
        const float r = kSkyRadius * 0.96f;
        const float p[3] = {cam[0] + r * std::cos(el) * std::cos(az), cam[1] + r * std::sin(el), cam[2] + r * std::cos(el) * std::sin(az)};
        if (k > 0) {
            Ribbon(glow, prev, p, kSkyRadius * 0.03f, cam, blue, 28.0f * flash, 28.0f * flash);
            Ribbon(core, prev, p, kSkyRadius * 0.005f, cam, white, 128.0f * flash, 128.0f * flash);
        }
        std::copy(p, p + 3, prev);
    }
    DrawWorld(glow, gfx::kNullTexture, false, false);
    DrawWorld(core, gfx::kNullTexture, false, false);
}

// ---- Puddles, rain, splashes, snow, sand ------------------------------------------------------------

// A puddle's place on the town's 10-unit grid, worked out once (DrawPuddles) and looked at again every few seconds
// (the Georama can change under it): where it lies, its shape at full size, the ground under its middle and corners.
struct PuddleSpot {
    bool          ok = false;
    float         x = 0.0f, z = 0.0f, size = 0.0f, stretch = 0.0f, turn = 0.0f;
    int           look = 0;
    std::uint32_t s = 0; // its random stream, on to the drops that ring it
    Cell          centre, edge[4];
    std::int64_t  due = 0; // the tick to look again
};
struct PuddleCache {
    int                                           town = -1;
    std::unordered_map<std::int64_t, PuddleSpot> spots;
};
PuddleCache g_puddles;

constexpr float kPuddleCell = 10.0f;
constexpr float kPuddleCorner[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};

// The puddle of cell (cx, cz) and its random stream, or false: three cells in ten have one.
bool PuddleSeed(int cx, int cz, int town, std::uint32_t &s) {
    s = Hash(static_cast<std::uint32_t>(cx) * 0x8da6b343u ^ static_cast<std::uint32_t>(cz) * 0xd8163841u ^ static_cast<std::uint32_t>(town) * 0xcb1ab31fu);
    return Unit(s) <= 0.3f;
}

// Where the puddle of cell (cx, cz) lies: only where the Georama ground is flat under the whole of it at its largest,
// with nothing built there but road, and nothing over it (a roof, an arch).
PuddleSpot FindPuddle(int cx, int cz, std::uint32_t s) {
    PuddleSpot p;
    p.x = (static_cast<float>(cx) + 0.2f + 0.6f * Unit(s)) * kPuddleCell;
    p.z = (static_cast<float>(cz) + 0.2f + 0.6f * Unit(s)) * kPuddleCell;
    p.size = 2.2f + 3.3f * Unit(s);
    p.stretch = 0.7f + 0.6f * Unit(s);
    p.turn = Unit(s) * kPi;
    p.look = static_cast<int>(Unit(s) * 4.0f) & 3;
    p.s = s;
    p.due = g_motion.tick + 150 + static_cast<std::int64_t>(Unit(s) * 200.0f); // spread out, so few come due at once
    if (!GridCell(p.x, p.z, p.centre) || (p.centre.built != -1 && p.centre.built != MAP_PARTS_SUBTYPE_ROAD)) {
        return p;
    }
    const float ux = std::cos(p.turn) * p.size * p.stretch, uz = std::sin(p.turn) * p.size * p.stretch;
    const float vx = -std::sin(p.turn) * p.size, vz = std::cos(p.turn) * p.size;
    for (int k = 0; k < 4; k++) {
        const float *c = kPuddleCorner[k];
        Cell        &e = p.edge[k];
        if (!GridCell(p.x + 1.35f * (c[0] * ux + c[1] * vx), p.z + 1.35f * (c[0] * uz + c[1] * vz), e) || std::abs(e.y - p.centre.y) >= 0.01f ||
            (e.built != -1 && e.built != MAP_PARTS_SUBTYPE_ROAD)) {
            return p;
        }
    }
    float top = -1e9f;
    p.ok = !(HighestSurface(p.x, p.centre.y, p.z, top) && p.centre.y + 4.0f < top); // dry under an arch or a roof
    return p;
}

// Puddles on open ground across the town while it is wet: fixed spots, as far as the camera sees them (the fog takes
// the far ones). They show the overcast sky, brighter where the view grazes them, grow and fade with the wet, and
// ring with drops while it rains. Spots are found a few hundred a frame and kept, so walking costs nothing new.
void DrawPuddles(const View &view, const Weather &w, float rain, const float light[3], const Textures &tex) {
    Prof prof("puddles");
    if (g_puddles.town != w.town) {
        g_puddles.spots.clear();
        g_puddles.town = w.town;
    }
    // Only on well-soaked ground: they are the first thing to go when the rain stops, the dark ground lasts longer.
    const float wet = Smooth(0.45f, 0.95f, w.soaked);
    if (wet <= 0.0f) {
        return;
    }
    constexpr float kReach = 340.0f, kRings = 150.0f; // from the camera; drops ring them as far as splashes land
    const double    tick = static_cast<double>(g_motion.tick);
    const float     sky[3] = {150.0f * light[0] * 128.0f / 255.0f, 157.0f * light[1] * 128.0f / 255.0f, 170.0f * light[2] * 128.0f / 255.0f};
    const float     ring_rgb[3] = {205.0f * light[0], 212.0f * light[1], 225.0f * light[2]};
    const float     reach_xz = std::sqrt(std::max(0.0f, kReach * kReach - (view.cam[1] - view.ground) * (view.cam[1] - view.ground)));
    if (reach_xz <= 0.0f) {
        return; // the camera is too high over the town (the Georama editor's view) to make them out
    }
    int             budget = 300; // spots found or looked at again this frame
    static Mesh     margin, m, rings; // kept between frames
    margin.v.clear(), margin.i.clear(), m.v.clear(), m.i.clear(), rings.v.clear(), rings.i.clear();
    const int       x0 = static_cast<int>(std::floor((view.cam[0] - reach_xz) / kPuddleCell)), x1 = static_cast<int>(std::floor((view.cam[0] + reach_xz) / kPuddleCell));
    const int       z0 = static_cast<int>(std::floor((view.cam[2] - reach_xz) / kPuddleCell)), z1 = static_cast<int>(std::floor((view.cam[2] + reach_xz) / kPuddleCell));
    for (int cz = z0; cz <= z1; cz++) {
        for (int cx = x0; cx <= x1; cx++) {
            const float mx = (static_cast<float>(cx) + 0.5f) * kPuddleCell - view.cam[0], mz = (static_cast<float>(cz) + 0.5f) * kPuddleCell - view.cam[2];
            if (mx * mx + mz * mz > (reach_xz + kPuddleCell) * (reach_xz + kPuddleCell) || !InView(view, mx, view.ground - view.cam[1], mz, 2.0f * kPuddleCell)) {
                continue; // out of reach or out of sight
            }
            std::uint32_t s;
            if (!PuddleSeed(cx, cz, w.town, s)) {
                continue;
            }
            const std::int64_t key = CoverKey(cx, cz);
            auto               it = g_puddles.spots.find(key);
            if (it == g_puddles.spots.end() || it->second.due <= g_motion.tick) {
                if (budget <= 0) {
                    if (it == g_puddles.spots.end()) {
                        continue; // found on a later frame
                    }
                } else {
                    budget--;
                    it = g_puddles.spots.insert_or_assign(key, FindPuddle(cx, cz, s)).first;
                }
            }
            const PuddleSpot &spot = it->second;
            if (!spot.ok) {
                continue;
            }
            const float x = spot.x, z = spot.z;
            const float at[3] = {x, spot.centre.y, z};
            const float y = spot.centre.y + Raised(spot.centre, at) + 0.06f;
            const float dx = x - view.cam[0], dy = y - view.cam[1], dz = z - view.cam[2];
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > kReach) {
                continue;
            }
            const float size = spot.size * (0.55f + 0.45f * wet);
            const float ux = std::cos(spot.turn) * size * spot.stretch, uz = std::sin(spot.turn) * size * spot.stretch; // the long axis
            const float vx = -std::sin(spot.turn) * size, vz = std::cos(spot.turn) * size;
            const float graze = 1.0f - std::abs(dy) / std::max(dist, 1e-3f);
            const float fresnel = graze * graze * graze;
            const float fade = 1.0f - Smooth(kReach - 100.0f, kReach, dist);
            const float shine = 0.68f + 0.35f * fresnel;
            const float rgb[3] = {sky[0] * shine, sky[1] * shine, sky[2] * shine};
            const float alpha = 128.0f * (0.22f + 0.36f * fresnel) * wet * fade;
            const float u0 = static_cast<float>(spot.look & 1) * 0.5f, v0 = static_cast<float>(spot.look >> 1) * 0.5f;
            const float uv[4][2] = {{u0, v0}, {u0 + 0.5f, v0}, {u0 + 0.5f, v0 + 0.5f}, {u0, v0 + 0.5f}};
            // A darker, soaked margin a little wider than the water, then the water.
            const float margin_rgb[3] = {18.0f, 20.0f, 24.0f};
            for (int k = 0; k < 4; k++) {
                const float *c = kPuddleCorner[k];
                float        p[3] = {x + 1.35f * (c[0] * ux + c[1] * vx), spot.centre.y, z + 1.35f * (c[0] * uz + c[1] * vz)};
                p[1] += Raised(spot.edge[k], p) + 0.05f;
                Vert(margin, p, uv[k][0], uv[k][1], margin_rgb, 128.0f * 0.3f * wet * fade);
            }
            QuadIndices(margin);
            for (int k = 0; k < 4; k++) {
                const float *c = kPuddleCorner[k];
                float        p[3] = {x + c[0] * ux + c[1] * vx, spot.centre.y, z + c[0] * uz + c[1] * vz};
                p[1] += Raised(spot.edge[k], p) + 0.06f; // each corner on its own tile's surface
                Vert(m, p, uv[k][0], uv[k][1], rgb, alpha);
            }
            QuadIndices(m);
            // Drops ringing the water.
            std::uint32_t r = spot.s;
            for (int k = 0; rain > 0.0f && dist < kRings && k < 3; k++) {
                const float   period = 26.0f + 30.0f * Unit(r);
                const double  when = tick + Unit(r) * period;
                const auto    cycle = static_cast<std::uint32_t>(when / period);
                const float   phase = static_cast<float>(WrapD(when, period)) / period;
                std::uint32_t at_drop = Hash(r ^ (cycle * 0x9e3779b9u));
                const float   a = Unit(at_drop) * 2.0f * kPi, rr = std::sqrt(Unit(at_drop)) * size * 0.6f;
                const float   r1 = 0.15f + 0.9f * phase;
                Ring(rings, x + std::cos(a) * rr, y + 0.02f, z + std::sin(a) * rr, r1 * 0.8f, r1, ring_rgb,
                     std::pow(1.0f - phase, 1.4f) * 70.0f * std::min(1.0f, rain * 1.5f) * (1.0f - Smooth(kRings - 35.0f, kRings, dist)));
            }
        }
    }
    if (std::getenv("KZ_WEATHER_LOG") != nullptr && w.frame % 120 == 0) {
        std::fprintf(stderr, "weather: %zu puddles drawn, %zu spots known, wet %.2f\n", m.v.size() / 4, g_puddles.spots.size(), wet);
    }
    DrawWorld(margin, tex.puddle, true, true);
    DrawWorld(m, tex.puddle, true, true);
    DrawWorld(rings, gfx::kNullTexture, true, true);
}

// ---- Footprints ------------------------------------------------------------------------------------

// Toan and the townsfolk leave prints as they walk, gone within twenty seconds: clearer on soaked ground, sand and
// snow; none on water or bridges, none in the air (a jump, a fall: Toan's step has to land). The game keeps no foot
// positions to read, so a print goes down each stride of travel, left and right in turn either side of the path.
struct Footprint {
    float x, y, z;
    float dir[2]; // the way the walker went, xz
    int   born;   // play-time frame
};

struct Walker {
    bool  seen = false;
    float at[3] = {};
    float travelled = 0.0f;
    bool  left = false;
};

constexpr int   kPrintLife = 60 * 20;
constexpr float kStride = 5.5f;     // world units between prints (Toan is about 15 tall)
constexpr float kFootApart = 0.85f; // either side of the path
constexpr int   kWalkers = 1 + 10;  // Toan, EdVillager[10]

std::vector<Footprint> g_prints;
Walker                 g_walkers[kWalkers];

void Walk(Walker &walker, const float at[3], int frame, bool down = true) {
    const float dx = at[0] - walker.at[0], dz = at[2] - walker.at[2];
    const float moved = std::hypot(dx, dz);
    if (!walker.seen || moved > 20.0f) { // new, or carried off (an event, a warp): no trail across
        walker = Walker{};
        walker.seen = true;
        std::copy(at, at + 3, walker.at);
        return;
    }
    if (moved < 1e-3f) {
        return;
    }
    std::copy(at, at + 3, walker.at);
    walker.travelled += moved;
    if (walker.travelled < kStride) {
        return;
    }
    walker.travelled = std::fmod(walker.travelled, kStride);
    if (!down) {
        return; // off the ground: the stride passes in the air
    }
    const float d[2] = {dx / moved, dz / moved};
    const float side = walker.left ? -kFootApart : kFootApart;
    walker.left = !walker.left;
    const Footprint print{at[0] + d[1] * side, at[1], at[2] - d[0] * side, {d[0], d[1]}, frame};
    if (Cell cell; GridCell(print.x, print.z, cell)) {
        const bool open = cell.built == -1 || cell.built == MAP_PARTS_SUBTYPE_ROAD;
        if (Watery(cell.built) || (open && print.y > cell.y + 2.5f)) { // on water, or in the air over open ground
            return;
        }
    }
    g_prints.push_back(print);
}

// KZ_WEATHER_CHECK: a straight walk lays a print each stride, left and right in turn, and a jump across lays none.
// Far off any town grid, so the ground doesn't matter.
void FootprintCheck() {
    g_prints.clear();
    Walker      walker;
    const float start[3] = {5000.0f, 0.0f, 5000.0f};
    Walk(walker, start, 0);
    for (int k = 1; k <= 55; k++) {
        const float at[3] = {5000.0f + static_cast<float>(k), 0.0f, 5000.0f};
        Walk(walker, at, k);
    }
    bool ok = g_prints.size() == 10;
    for (std::size_t i = 0; ok && i < g_prints.size(); i++) {
        ok = std::abs(std::abs(g_prints[i].z - 5000.0f) - kFootApart) < 1e-2f && g_prints[i].dir[0] > 0.99f &&
             (i == 0 || (g_prints[i].z > 5000.0f) != (g_prints[i - 1].z > 5000.0f));
    }
    const float far[3] = {5100.0f, 0.0f, 5000.0f};
    Walk(walker, far, 56);
    ok = ok && g_prints.size() == 10;
    g_prints.clear();
    std::fprintf(stderr, "weather check: footprints %s\n", ok ? "ok" : "FAIL");
}

void DrawFootprints(int town, const Weather &w, const View &view, const float light[3], const Textures &tex) {
    static int last_town = -1, last_frame = -1;
    static const bool check = std::getenv("KZ_WEATHER_CHECK") != nullptr;
    if (check) {
        static const bool done = (FootprintCheck(), true);
        (void)done;
    }
    const int frame = w.frame;
    if (town != last_town || frame < last_frame || frame - last_frame > 120) { // another town, or a save loaded
        g_prints.clear();
        for (Walker &walker : g_walkers) {
            walker = Walker{};
        }
    }
    last_town = town;
    last_frame = frame;
    if (Chara != nullptr) {
        float at[4] = {};
        Chara->GetPosition(at);
        Walk(g_walkers[0], at, frame, static_cast<const CMainChara *>(Chara)->move_info.landed != 0); // the town's player is a CMainChara
    }
    for (int i = 0; i < kWalkers - 1; i++) {
        CNPCharacter &villager = EdVillager[i];
        if (villager.initialized == 0 || villager.draw_enabled == 0) {
            g_walkers[1 + i].seen = false;
            continue;
        }
        float at[4] = {};
        villager.GetPosition(at);
        Walk(g_walkers[1 + i], at, frame);
    }
    std::erase_if(g_prints, [frame](const Footprint &p) { return frame - p.born >= kPrintLife; });
    // Earth brown, a cold blue-grey in snow; plain ground shows them faintly, soft ground more.
    const float soft = std::max({w.soaked, w.snow, town == TOWN_MUSKA_LACKA ? 0.7f : 0.0f});
    const float strength = 0.45f + 0.25f * soft;
    float       rgb[3];
    const float earth[3] = {62.0f, 52.0f, 42.0f}, snow[3] = {118.0f, 128.0f, 150.0f};
    for (int c = 0; c < 3; c++) {
        rgb[c] = (earth[c] + (snow[c] - earth[c]) * w.snow) * light[c] * 128.0f / 255.0f;
    }
    Mesh m;
    for (const Footprint &p : g_prints) {
        const float dist = std::hypot(p.x - view.cam[0], p.z - view.cam[2]);
        const float age = static_cast<float>(frame - p.born) / kPrintLife;
        const float alpha = 128.0f * strength * (1.0f - Smooth(0.3f, 1.0f, age)) * (1.0f - Smooth(130.0f, 170.0f, dist));
        if (alpha <= 0.0f) {
            continue;
        }
        float y = p.y + 0.1f; // just over the ground and a road part's surface
        if (Cell cell; GridCell(p.x, p.z, cell) && cell.built == MAP_PARTS_SUBTYPE_ROAD) {
            const float at[3] = {p.x, p.y, p.z};
            y += Raised(cell, at);
        }
        constexpr float kHalfLength = 1.25f, kHalfWidth = 0.5f;
        const float     fx = p.dir[0] * kHalfLength, fz = p.dir[1] * kHalfLength; // towards the toe
        const float     sx = p.dir[1] * kHalfWidth, sz = -p.dir[0] * kHalfWidth;
        const float     q[4][3] = {{p.x + fx - sx, y, p.z + fz - sz}, {p.x + fx + sx, y, p.z + fz + sz},
                                   {p.x - fx + sx, y, p.z - fz + sz}, {p.x - fx - sx, y, p.z - fz - sz}};
        Vert(m, q[0], 0.0f, 0.0f, rgb, alpha);
        Vert(m, q[1], 1.0f, 0.0f, rgb, alpha);
        Vert(m, q[2], 1.0f, 1.0f, rgb, alpha);
        Vert(m, q[3], 0.0f, 1.0f, rgb, alpha);
        QuadIndices(m);
    }
    if (std::getenv("KZ_WEATHER_LOG") != nullptr && frame % 60 == 0) {
        std::fprintf(stderr, "weather: %zu footprints, %zu drawn\n", g_prints.size(), m.v.size() / 4);
    }
    DrawWorld(m, tex.print, true, true);
}

void DrawRain(const View &view, const Weather &w, float amount, const float light[3], const Textures &tex) {
    Prof prof("rain+splashes");
    const float  storm = w.storm;
    const double tick = static_cast<double>(g_motion.tick);
    const float  slant = RainSlant(w);
    const float  rgb[3] = {205.0f * light[0], 215.0f * light[1], 230.0f * light[2]};
    // Sheets: bands of heavier rain that the wind carries through, so it never falls evenly.
    const float wlen = std::max(std::hypot(w.wind[0], w.wind[1]), 1e-3f);
    const float wx = w.wind[0] / wlen, wz = w.wind[1] / wlen;
    auto        sheets = [&](float x, float z) {
        const float along = (x * wx + z * wz) - static_cast<float>(tick) * (0.5f + 1.2f * storm);
        const float across = -x * wz + z * wx;
        const float n = 0.5f + 0.5f * FastSin(0.035f * along + 1.7f * FastSin(0.013f * across + 0.002f * static_cast<float>(tick)));
        return 0.6f + 0.6f * n * n;
    };
    // Gusts turn the slant: slow, and a little different from place to place.
    auto gust = [&](float x, float z) {
        return 1.0f + 0.35f * FastSin(0.011f * x + 0.017f * z + 0.021f * static_cast<float>(tick)) * (0.4f + w.gust);
    };
    static Mesh m; // kept between frames, so the storm's tens of thousands of vertices don't allocate each time
    m.v.clear();
    m.i.clear();
    // Three layers, each a box of drops falling and drifting with the wind, wrapped around a centre that follows
    // Toan (the camera sits 70-100 behind him, ~15 tall):
    //   near: few, big and blurred, passing right by the lens; main: around him; far: fine, out to the haze, where
    //   the hills hide them.
    struct Layer {
        float          count, half, span, around, len, width, widen, alpha, from, to, fade_in, fade_out;
        std::uint32_t  seed;
    };
    const Layer layers[3] = {
        {260.0f, 22.0f, 40.0f, 0.0f, 2.4f, 0.10f, 0.0f, 16.0f, 2.0f, 6.0f, 22.0f, 30.0f, 0x51edu},          // near the lens
        {4400.0f, 75.0f, 80.0f, 25.0f, 1.0f, 0.05f, 0.0014f, 57.0f, 12.0f, 30.0f, 140.0f, 190.0f, 0x3a11u}, // around Toan
        {2300.0f, 230.0f, 160.0f, 60.0f, 2.6f, 0.05f, 0.0016f, 32.0f, 150.0f, 185.0f, 300.0f, 360.0f, 0x9f3u}, // far: fewer, a little stronger (each drop costs a frame's time)
    };
    for (int l = 0; l < 3; l++) {
        const Layer &L = layers[l];
        const int    count = static_cast<int>(L.count * (0.95f + 0.45f * storm) * amount);
        const float  half = L.half, span = L.span;
        const bool   lens = l == 0;
        const float  centre[2] = {lens ? view.cam[0] + view.forward[0] * 14.0f : view.feet[0] + view.forward[0] * L.around,
                                  lens ? view.cam[2] + view.forward[2] * 14.0f : view.feet[1] + view.forward[2] * L.around};
        const float  top = (lens ? view.cam[1] : std::max(view.ground, view.cam[1])) + span * 0.55f;
        for (int i = 0; i < count; i++) {
            std::uint32_t s = static_cast<std::uint32_t>(i) * 0x85ebca6bu + L.seed;
            const float   x0 = Unit(s) * 2.0f * half, z0 = Unit(s) * 2.0f * half, y0 = Unit(s) * span;
            const float   size = Unit(s);                       // most drops small, a few big
            const float   big = size * size * size;
            const float   speed = (1.6f + 0.5f * storm) * (0.75f + 0.25f * Unit(s) + 0.4f * big); // world units a frame
            const float   drift = 0.8f + 0.4f * Unit(s);       // each drop takes the wind a little differently
            const double  fall = y0 + speed * tick;
            const double  ax = x0 + speed * drift * g_motion.rain[0] - (centre[0] - half), az = z0 + speed * drift * g_motion.rain[1] - (centre[1] - half);
            const float   a[3] = {centre[0] - half + static_cast<float>(WrapD(ax, 2.0f * half)), BoxHeight(fall, top - span, span),
                                  centre[1] - half + static_cast<float>(WrapD(az, 2.0f * half))};
            const float dx = a[0] - view.cam[0], dy = a[1] - view.cam[1], dz = a[2] - view.cam[2];
            if (!InView(view, dx, dy, dz, 12.0f)) {
                continue; // most of the box is behind or beside the camera
            }
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            const float fade = Smooth(L.from, L.to, dist) * (1.0f - Smooth(L.fade_in, L.fade_out, dist));
            if (fade <= 0.0f || (l != 2 && Covered(a[0], a[1], a[2], 0.5f))) { // the far layer lies past the cover map
                continue; // too near or far to show, or under the arch, the porch, the eaves
            }
            const float len = speed * (1.3f + 0.3f * storm) * L.len * (0.6f + 0.8f * Unit(s) + 0.6f * big);
            const float tilt = slant * drift * gust(a[0], a[2]);
            const float b[3] = {a[0] + w.wind[0] * tilt * len, a[1] - len, a[2] + w.wind[1] * tilt * len};
            // Mostly faint, a few catching the light.
            const float glint = Unit(s);
            const float bright = 0.35f + 0.65f * glint * glint;
            const float alpha = L.alpha * bright * (1.0f + 0.6f * big) * std::min(1.0f, 0.4f + amount) * fade * sheets(a[0], a[2]);
            const float width = (L.width + dist * L.widen) * (0.75f + 0.7f * big) * 2.2f; // the soft edge eats about half
            Ribbon(m, a, b, width, view.cam, rgb, alpha, alpha);
        }
    }
    {
        Prof prof_submit("rain submit");
        DrawWorld(m, tex.streak, true, true);
    }
    if (std::getenv("KZ_WEATHER_PROF") != nullptr && w.frame % 120 == 0) {
        std::fprintf(stderr, "weather: %zu rain streaks drawn\n", m.v.size() / 4);
    }
    m.v.clear();
    m.i.clear();
    Prof prof_splash("splashes");
    // Splashes: as each drop lands, a few droplets spray out a few centimetres (Toan is ~15 units, so 1 unit is about
    // 10 cm) and fall back within about six frames, and a faint thin ring spreads and is gone in a fifth of a second.
    // Tinted like the rain and see-through. They land all over the ground the camera sees, at fixed spots on the
    // 3-unit columns of the cover map (two to a column, each at its own pace), so they stay with the ground as Toan
    // walks, fewer far off where they are specks. Each sits on the column's top surface (ground, road, mound, roof);
    // none on water, none where neither is known.
    constexpr float kSplashReach = 150.0f;
    const float     per_slot = std::min(1.0f, (700.0f + 500.0f * storm) * amount * kCoverCell * kCoverCell / (2.0f * 90.0f * 90.0f)); // as thick near as ever
    const float     splash_xz = std::sqrt(std::max(0.0f, kSplashReach * kSplashReach - (view.cam[1] - view.ground) * (view.cam[1] - view.ground)));
    const float     ring_rgb[3] = {rgb[0], rgb[1], rgb[2]};
    constexpr float kGravity = 0.06f;  // world units a frame, a frame
    constexpr float kRingLife = 12.0f; // frames
    const int       gx0 = static_cast<int>(std::floor((view.cam[0] - splash_xz) / kCoverCell)), gx1 = static_cast<int>(std::floor((view.cam[0] + splash_xz) / kCoverCell));
    const int       gz0 = static_cast<int>(std::floor((view.cam[2] - splash_xz) / kCoverCell)), gz1 = static_cast<int>(std::floor((view.cam[2] + splash_xz) / kCoverCell));
    for (int gz = gz0; splash_xz > 0.0f && gz <= gz1; gz++) {
        for (int gx = gx0; gx <= gx1; gx++) {
            const float mx = (static_cast<float>(gx) + 0.5f) * kCoverCell - view.cam[0], mz = (static_cast<float>(gz) + 0.5f) * kCoverCell - view.cam[2];
            const float flat = std::sqrt(mx * mx + mz * mz);
            if (flat > splash_xz || mx * view.forward[0] + mz * view.forward[2] < -6.0f) {
                continue; // out of reach or behind the camera
            }
            if (!InView(view, mx, view.ground - view.cam[1], mz, 6.0f)) {
                continue;
            }
            const float thin = 1.0f - 0.8f * Smooth(100.0f, kSplashReach, flat); // full round Toan (70-100 out)
            float top = -1e9f; // the column's highest collision surface (a mound, a roof), once looked up
            bool  looked = false;
            for (int slot = 0; slot < 2; slot++) {
                std::uint32_t s = Hash(static_cast<std::uint32_t>(gx) * 0x8da6b343u ^ static_cast<std::uint32_t>(gz) * 0xd8163841u ^ (slot + 1u) * 0x51ed27u);
                if (Unit(s) > per_slot * thin) {
                    continue;
                }
                if (!looked) {
                    looked = true;
                    if (const auto it = g_cover.top.find(CoverKey(gx, gz)); it != g_cover.top.end()) {
                        top = it->second;
                    }
                }
                const float   period = 16.0f + 22.0f * Unit(s);
                const double  when = tick + Unit(s) * period;
                const auto    cycle = static_cast<std::uint32_t>(when / period);
                const float   phase = static_cast<float>(WrapD(when, period)) / period;
                std::uint32_t at = Hash(s ^ (cycle * 0x9e3779b9u));
                const float   cx = (static_cast<float>(gx) + Unit(at)) * kCoverCell, cz = (static_cast<float>(gz) + Unit(at)) * kCoverCell;
                // On what stands above the town's ground there (a mound, a roof), else on the ground itself (open ground
                // has no collision of its own), the road as drawn, lifted. Neither known: no splash, rather than one in
                // the air.
                Cell        cell;
                const bool  on_grid = GridCell(cx, cz, cell);
                float       y = top + 0.05f;
                if (on_grid && Watery(cell.built)) {
                    continue;
                }
                if (on_grid && top < cell.y + 0.5f) {
                    const float at_cell[3] = {cx, cell.y, cz};
                    y = cell.y + (cell.built == -1 || cell.built == MAP_PARTS_SUBTYPE_ROAD ? Raised(cell, at_cell) : 0.0f) + 0.05f;
                } else if (top < -1e8f) {
                    continue;
                }
                const float age = phase * period; // frames since this drop landed
                if (age >= kRingLife) {
                    continue;
                }
                const float dx = cx - view.cam[0], dy = y - view.cam[1], dz = cz - view.cam[2];
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                const float strength = std::min(1.0f, 0.4f + amount) * (1.0f - Smooth(120.0f, kSplashReach, dist)); // the camera is 70-100 back
                const float ring_t = age / kRingLife;
                const float r1 = 0.15f + 0.85f * std::sqrt(ring_t);
                Ring(m, cx, y, cz, r1 - 0.06f - 0.04f * ring_t, r1, ring_rgb, (1.0f - ring_t) * (1.0f - ring_t) * 52.0f * strength, 2);
                // The spray: each droplet a short streak along its arc, from where it was a frame ago to where it is now.
                const int drops = 3 + static_cast<int>(Unit(at) * 3.0f);
                for (int k = 0; k < drops; k++) {
                    const float ang = 2.0f * kPi * (static_cast<float>(k) + Unit(at)) / static_cast<float>(drops);
                    const float out = 0.05f + 0.07f * Unit(at), up = 0.11f + 0.08f * Unit(at);
                    const float t1 = age + 0.5f, t0 = std::max(0.0f, t1 - 1.0f);
                    const float h1 = up * t1 - 0.5f * kGravity * t1 * t1, h0 = up * t0 - 0.5f * kGravity * t0 * t0;
                    if (h1 < 0.0f) {
                        continue; // landed again
                    }
                    const float c = std::cos(ang), sn = std::sin(ang);
                    const float a[3] = {cx + c * out * t0, y + h0, cz + sn * out * t0};
                    const float b[3] = {cx + c * out * t1, y + h1, cz + sn * out * t1};
                    Ribbon(m, a, b, 0.025f + dist * 0.0009f, view.cam, ring_rgb, 28.0f * strength, 62.0f * strength);
                }
            }
        }
    }
    if (std::getenv("KZ_WEATHER_PROF") != nullptr && w.frame % 120 == 0) {
        std::fprintf(stderr, "weather: %zu splash quads drawn\n", m.v.size() / 4);
    }
    DrawWorld(m, gfx::kNullTexture, true, true);
}

// Snow: soft flakes drifting down around Toan, swaying, carried by the wind (sideways in a blizzard), and a far
// layer of bigger, fewer ones out to the haze. They go behind buildings like the rain.
void DrawSnow(const View &view, const Weather &w, float amount, const float light[3], const Textures &tex) {
    const double tick = static_cast<double>(g_motion.tick);
    const float  storm = w.storm;
    const float  rgb[3] = {245.0f * light[0] * 128.0f / 255.0f, 248.0f * light[1] * 128.0f / 255.0f, 252.0f * light[2] * 128.0f / 255.0f};
    Mesh         m;
    auto layer = [&](int count, float half, float span, float near0, float near1, float far0, float far1, float size_lo, float size_hi,
                     std::uint32_t salt) {
        const float centre[2] = {view.feet[0] + view.forward[0] * 25.0f, view.feet[1] + view.forward[2] * 25.0f};
        const float top = std::max(view.ground, view.cam[1]) + span * 0.55f;
        for (int i = 0; i < count; i++) {
            std::uint32_t s = static_cast<std::uint32_t>(i) * 0x9e3779b1u + salt;
            const float   x0 = Unit(s) * 2.0f * half, z0 = Unit(s) * 2.0f * half, y0 = Unit(s) * span;
            const float   fall_speed = (0.1f + 0.08f * Unit(s)) * (1.0f + 0.6f * storm);
            const float   carry = 0.7f + 0.6f * Unit(s);
            const float   sway = (0.5f + 1.0f * Unit(s)) * (1.0f - 0.6f * storm);
            const float   rate = 0.015f + 0.03f * Unit(s), phase = Unit(s) * 2.0f * kPi;
            const double  fall = y0 + fall_speed * tick;
            const double  sx = x0 + carry * g_motion.snow[0] + sway * std::sin(tick * rate + phase) - (centre[0] - half);
            const double  sz = z0 + carry * g_motion.snow[1] + sway * std::cos(tick * rate * 0.8 + phase * 1.3) - (centre[1] - half);
            const float   ex = static_cast<float>(WrapD(sx, 2.0f * half)), ez = static_cast<float>(WrapD(sz, 2.0f * half));
            const float   p[3] = {centre[0] - half + ex, BoxHeight(fall, top - span, span), centre[1] - half + ez};
            const float   dx = p[0] - view.cam[0], dy = p[1] - view.cam[1], dz = p[2] - view.cam[2];
            const float   dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            // Flakes are slow: fade them out at the box's sides, top and bottom, so none pop as the box follows Toan.
            const float   edge = std::min({ex, 2.0f * half - ex, ez, 2.0f * half - ez});
            const float   fade = Smooth(near0, near1, dist) * (1.0f - Smooth(far0, far1, dist)) * Smooth(0.0f, 10.0f, edge) *
                               Smooth(0.0f, 6.0f, p[1] - (top - span)) * Smooth(0.0f, 6.0f, top - p[1]);
            if (fade <= 0.0f) {
                continue;
            }
            const float size = std::max(size_lo + (size_hi - size_lo) * Unit(s), dist * 0.0035f); // never under a pixel or so
            const float alpha = (80.0f + 48.0f * Unit(s)) * std::min(1.0f, 0.35f + amount) * fade;
            const float corner[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
            for (int k = 0; k < 4; k++) {
                float q[3];
                for (int c = 0; c < 3; c++) {
                    q[c] = p[c] + (view.right[c] * corner[k][0] + view.up[c] * corner[k][1]) * size;
                }
                Vert(m, q, corner[k][0] * 0.5f + 0.5f, corner[k][1] * 0.5f + 0.5f, rgb, alpha);
            }
            QuadIndices(m);
        }
    };
    layer(static_cast<int>((2400.0f + 3600.0f * storm) * amount), 70.0f, 70.0f, 8.0f, 20.0f, 110.0f, 150.0f, 0.22f, 0.45f, 0x5a0u);
    layer(static_cast<int>((900.0f + 1500.0f * storm) * amount), 170.0f, 120.0f, 110.0f, 150.0f, 230.0f, 280.0f, 0.5f, 0.9f, 0x77f1u);
    DrawWorld(m, tex.flake, true, true);
}

void DrawSand(const View &view, const Weather &w, const float light[3], const Textures &tex) {
    const float amount = w.sand;
    // Gusts: streaks of sand blown low along the ground.
    {
        const int   count = static_cast<int>(4500.0f * amount);
        const float half = 80.0f;
        const float centre[2] = {view.feet[0] + view.forward[0] * 25.0f, view.feet[1] + view.forward[2] * 25.0f};
        const float rgb[3] = {232.0f * light[0], 200.0f * light[1], 145.0f * light[2]};
        const float t = static_cast<float>(g_motion.tick % 1000000);
        Mesh        m;
        for (int i = 0; i < count; i++) {
            std::uint32_t s = static_cast<std::uint32_t>(i) * 0x27d4eb2fu + 0x5a4du;
            const float   x0 = Unit(s) * 2.0f * half, z0 = Unit(s) * 2.0f * half;
            const float   speed = 3.2f * (0.6f + 0.8f * Unit(s));
            const float   y = view.ground + 0.3f + 25.0f * Unit(s) * Unit(s) + std::sin(t * 0.04f + Unit(s) * 6.28f) * 1.2f;
            const double  ax = x0 + speed * g_motion.sand[0] - (centre[0] - half), az = z0 + speed * g_motion.sand[1] - (centre[1] - half);
            const float   a[3] = {centre[0] - half + static_cast<float>(WrapD(ax, 2.0f * half)), y, centre[1] - half + static_cast<float>(WrapD(az, 2.0f * half))};
            const float   len = 3.0f + 7.0f * Unit(s);
            const float   b[3] = {a[0] - w.wind[0] * len, a[1] - 0.15f, a[2] - w.wind[1] * len};
            const float   dx = a[0] - view.cam[0], dz = a[2] - view.cam[2];
            const float   dist = std::sqrt(dx * dx + dz * dz);
            const float   fade = Smooth(12.0f, 28.0f, dist) * (1.0f - Smooth(140.0f, 190.0f, dist));
            if (fade > 0.0f) {
                Ribbon(m, a, b, 0.04f + dist * 0.0014f, view.cam, rgb, (30.0f + 40.0f * Unit(s)) * amount * fade, 0.0f);
            }
        }
        DrawWorld(m, gfx::kNullTexture, true, true);
    }
    // Dust clouds rolling through: big soft puffs facing the camera.
    {
        const int   count = static_cast<int>(110.0f * amount);
        const float half = 140.0f;
        const float centre[2] = {view.feet[0] + view.forward[0] * 60.0f, view.feet[1] + view.forward[2] * 60.0f};
        const float t = static_cast<float>(g_motion.tick % 1000000);
        Mesh        m;
        for (int i = 0; i < count; i++) {
            std::uint32_t s = static_cast<std::uint32_t>(i) * 0x165667b1u + 0x77u;
            const float   x0 = Unit(s) * 2.0f * half, z0 = Unit(s) * 2.0f * half;
            const float   run = 1.4f * (0.7f + 0.6f * Unit(s));
            const double  ax = x0 + run * g_motion.sand[0] - (centre[0] - half), az = z0 + run * g_motion.sand[1] - (centre[1] - half);
            const float   p[3] = {centre[0] - half + static_cast<float>(WrapD(ax, 2.0f * half)), view.ground + 6.0f + 22.0f * Unit(s),
                                  centre[1] - half + static_cast<float>(WrapD(az, 2.0f * half))};
            const float   size = 22.0f + 30.0f * Unit(s);
            const float   dx = p[0] - view.cam[0], dz = p[2] - view.cam[2];
            const float   dist = std::sqrt(dx * dx + dz * dz);
            const float   fade = Smooth(30.0f, 60.0f, dist) * (1.0f - Smooth(200.0f, 260.0f, dist));
            if (fade <= 0.0f) {
                continue;
            }
            const float spin = t * 0.004f * (Unit(s) - 0.5f) + Unit(s) * 6.28f;
            const float cs = std::cos(spin) * size, sn = std::sin(spin) * size;
            float       corner[4][3];
            const float ox[4] = {-1, 1, 1, -1}, oy[4] = {-1, -1, 1, 1};
            for (int k = 0; k < 4; k++) {
                const float rx = ox[k] * cs - oy[k] * sn, ry = ox[k] * sn + oy[k] * cs;
                for (int c = 0; c < 3; c++) {
                    corner[k][c] = p[c] + view.right[c] * rx + view.up[c] * ry * 0.6f;
                }
            }
            const float rgb[3] = {205.0f * light[0] * 128.0f / 255.0f, 165.0f * light[1] * 128.0f / 255.0f, 112.0f * light[2] * 128.0f / 255.0f};
            const float alpha = (24.0f + 20.0f * Unit(s)) * amount * fade;
            const float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
            for (int k = 0; k < 4; k++) {
                Vert(m, corner[k], uv[k][0], uv[k][1], rgb, alpha);
            }
            QuadIndices(m);
        }
        DrawWorld(m, tex.dust, true, true);
    }
}

// ---- On the screen: the far rain, the haze, the flash ------------------------------------------

void Quad2D(std::vector<gfx::Vertex2D> &out, const float x[4], const float y[4], const std::uint8_t rgb[3], const std::uint8_t a[4]) {
    for (int i = 0; i < 4; i++) {
        gfx::Vertex2D v{};
        v.x = x[i];
        v.y = y[i];
        v.color[0] = rgb[0];
        v.color[1] = rgb[1];
        v.color[2] = rgb[2];
        v.color[3] = a[i];
        v.fog = 0xFF;
        out.push_back(v);
    }
}

// A haze over the whole screen, thicker at the top (the sky and far away) than at the bottom.
void Fill(std::vector<gfx::Vertex2D> &out, const float rgb_in[3], float top, float bottom) {
    if (top <= 0.0f && bottom <= 0.0f) {
        return;
    }
    const float        x[4] = {-200.0f, kWidth + 200.0f, kWidth + 200.0f, -200.0f}; // past the letterbox
    const float        y[4] = {0.0f, 0.0f, kHeight, kHeight};
    const std::uint8_t rgb[3] = {Byte(rgb_in[0]), Byte(rgb_in[1]), Byte(rgb_in[2])};
    const std::uint8_t at = Byte(std::clamp(top, 0.0f, 1.0f) * 128.0f); // GS alpha: 0x80 is full
    const std::uint8_t ab = Byte(std::clamp(bottom, 0.0f, 1.0f) * 128.0f);
    const std::uint8_t as[4] = {at, at, ab, ab};
    Quad2D(out, x, y, rgb, as);
}

void DrawScreen(const std::vector<gfx::Vertex2D> &quads) {
    if (quads.empty()) {
        return;
    }
    sceGsTest test = mgPixelTest;
    test.bits.ate = 1;
    test.bits.aref = 0;
    test.bits.atst = 1;
    test.bits.zte = 1;
    test.bits.ztst = 1;
    sceGsZbuf zbuf = mgZBuffer;
    zbuf.bits.zmsk = 1;
    render::MGPortRegisters &current = render::MGPortCurrent();
    current.test = test;
    current.zbuf = zbuf;
    gfx::DrawState state = render::MGPortDrawState();
    state.blend = true;
    state.alpha.a = 0; // (Cs - Cd) * As + Cd: plain blending, whatever mode the town's effects left set (Queens: additive)
    state.alpha.b = 1;
    state.alpha.c = 0;
    state.alpha.d = 1;
    state.fog = false;
    gfx::Draw2D(gfx::Primitive::Quads, quads, {}, state);
    current.test = mgPixelTest;
    current.zbuf = mgZBuffer;
}

// ---- Sound: rain and wind, made here once, looped on the port's mixer ------------------------------------

constexpr int kRate = 48000;

struct Biquad {
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f, z1 = 0.0f, z2 = 0.0f;
    float Run(float x) {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

enum Shape { kLowPass, kHighPass, kBandPass };

// The audio EQ cookbook's filters; the band pass peaks at 0 dB. Retuning keeps the state, for sweeps.
void Tune(Biquad &f, Shape shape, float hz, float q) {
    const float w0 = 2.0f * kPi * hz / kRate, c = std::cos(w0), alpha = std::sin(w0) / (2.0f * q);
    float       b0 = alpha, b1 = 0.0f, b2 = -alpha;
    if (shape == kLowPass) {
        b0 = b2 = (1.0f - c) / 2.0f;
        b1 = 1.0f - c;
    } else if (shape == kHighPass) {
        b0 = b2 = (1.0f + c) / 2.0f;
        b1 = -(1.0f + c);
    }
    const float a0 = 1.0f + alpha;
    f.b0 = b0 / a0;
    f.b1 = b1 / a0;
    f.b2 = b2 / a0;
    f.a1 = -2.0f * c / a0;
    f.a2 = (1.0f - alpha) / a0;
}

Biquad Filter(Shape shape, float hz, float q) {
    Biquad f;
    Tune(f, shape, hz, q);
    return f;
}

struct Stereo {
    std::vector<float> l, r;
    explicit Stereo(std::size_t n) : l(n, 0.0f), r(n, 0.0f) {}
};

float Rms(const Stereo &s) {
    double sum = 0.0;
    for (std::size_t i = 0; i < s.l.size(); i++) {
        sum += static_cast<double>(s.l[i]) * s.l[i] + static_cast<double>(s.r[i]) * s.r[i];
    }
    return static_cast<float>(std::sqrt(sum / std::max<std::size_t>(1, s.l.size() * 2)));
}

// Adds `in` to `out` at `level` times unit loudness.
void Mix(Stereo &out, const Stereo &in, float level) {
    const float k = level / std::max(Rms(in), 1e-9f);
    for (std::size_t i = 0; i < out.l.size(); i++) {
        out.l[i] += in.l[i] * k;
        out.r[i] += in.r[i] * k;
    }
}

// Steady noise between two bands, its own on each side.
Stereo Hiss(std::size_t n, std::mt19937 &rng, float lo_hz, float hi_hz, bool pink) {
    std::uniform_real_distribution<float> white(-1.0f, 1.0f);
    Stereo                                out(n);
    for (std::vector<float> *side : {&out.l, &out.r}) {
        Biquad hp1 = Filter(kHighPass, lo_hz, 0.7f), hp2 = hp1, lp1 = Filter(kLowPass, hi_hz, 0.7f), lp2 = lp1;
        float  p0 = 0.0f, p1 = 0.0f, p2 = 0.0f;
        for (float &v : *side) {
            float x = white(rng);
            if (pink) { // Paul Kellet's economy pink noise
                p0 = 0.99765f * p0 + x * 0.0990460f;
                p1 = 0.96300f * p1 + x * 0.2965164f;
                p2 = 0.57000f * p2 + x * 1.0526913f;
                x = p0 + p1 + p2 + x * 0.1848f;
            }
            v = lp2.Run(lp1.Run(hp2.Run(hp1.Run(x))));
        }
    }
    return out;
}

// Drops: short bursts of noise rung through a band, each its own pitch, size and place left to right; mostly
// small, now and then a fat one.
Stereo Drops(std::size_t n, std::mt19937 &rng, float per_second, float lo_hz, float hi_hz, float lo_ms, float hi_ms) {
    std::uniform_real_distribution<float> u(0.0f, 1.0f), white(-1.0f, 1.0f);
    Stereo                                out(n);
    const int                             count = static_cast<int>(per_second * static_cast<float>(n) / kRate);
    for (int k = 0; k < count; k++) {
        const auto  start = static_cast<std::size_t>(u(rng) * static_cast<float>(n));
        const float hz = lo_hz * std::pow(hi_hz / lo_hz, u(rng));
        Biquad      band = Filter(kBandPass, hz, 1.5f + 3.0f * u(rng));
        const int   length = static_cast<int>((lo_ms + (hi_ms - lo_ms) * u(rng)) * kRate / 1000.0f);
        const float size = std::pow(u(rng), 2.2f);
        const float pan = u(rng) * kPi / 2.0f, gl = std::cos(pan) * size, gr = std::sin(pan) * size;
        const float decay = 4.0f / static_cast<float>(length), attack = 0.0004f * kRate;
        for (int j = 0; j < length && start + static_cast<std::size_t>(j) < n; j++) {
            const float env = std::min(1.0f, static_cast<float>(j) / attack) * std::exp(-static_cast<float>(j) * decay);
            const float v = band.Run(white(rng) * env);
            out.l[start + j] += v * gl;
            out.r[start + j] += v * gr;
        }
    }
    return out;
}

// Wind: deep noise through a band that sweeps slowly up and down, a faint whistle above it, rising and falling in
// gusts; the two sides out of step.
Stereo Wind(std::size_t n, std::mt19937 &rng) {
    std::uniform_real_distribution<float> white(-1.0f, 1.0f);
    Stereo                                out(n);
    const float                           period = static_cast<float>(n) / kRate;
    for (int side = 0; side < 2; side++) {
        std::vector<float> &o = side == 0 ? out.l : out.r;
        Biquad              body, whistle;
        float               deep = 0.0f;
        const float         shift = 0.9f * static_cast<float>(side);
        for (std::size_t i = 0; i < n; i++) {
            const float t = static_cast<float>(i) / kRate, turn = 2.0f * kPi * t / period;
            if (i % 32 == 0) {
                const float sweep = 0.6f * std::sin(turn + shift) + 0.4f * std::sin(2.0f * turn + 1.3f + shift);
                const float hz = 320.0f * std::pow(2.0f, 1.2f * sweep);
                Tune(body, kBandPass, hz, 0.9f);
                Tune(whistle, kBandPass, hz * 2.7f, 9.0f);
            }
            const float gust = 0.6f + 0.4f * (0.6f * std::sin(turn + 0.5f + shift) + 0.4f * std::sin(3.0f * turn + 2.1f + shift));
            const float x = white(rng);
            deep = deep * 0.97f + x * 0.3f;
            o[i] = (body.Run(deep) + 0.25f * whistle.Run(x)) * gust;
        }
    }
    return out;
}

// The finished loop at `rms` loudness: its last `fade` samples blended into its first with equal power, so it
// loops without a seam; peaks (a fat drop now and then) rounded off above 0.6, never reaching full scale.
std::shared_ptr<const audio::PcmTrack> Loop(const Stereo &raw, std::size_t fade, float rms) {
    const std::size_t n = raw.l.size() - fade;
    auto              track = std::make_shared<audio::PcmTrack>();
    track->rate = kRate;
    track->loop = true;
    track->samples.resize(n * 2);
    const float scale = rms / std::max(Rms(raw), 1e-9f);
    auto        limit = [](float v) {
        const float a = std::abs(v);
        return a <= 0.6f ? v : std::copysign(0.6f + 0.3f * std::tanh((a - 0.6f) / 0.3f), v);
    };
    for (std::size_t i = 0; i < n; i++) {
        float l = raw.l[i], r = raw.r[i];
        if (i < fade) {
            const float a = static_cast<float>(i) / static_cast<float>(fade) * kPi / 2.0f;
            l = l * std::sin(a) + raw.l[n + i] * std::cos(a);
            r = r * std::sin(a) + raw.r[n + i] * std::cos(a);
        }
        track->samples[i * 2] = static_cast<std::int16_t>(limit(l * scale) * 32767.0f);
        track->samples[i * 2 + 1] = static_cast<std::int16_t>(limit(r * scale) * 32767.0f);
    }
    return track;
}

// Thunder. The game's own thunder sounds live in a sound set it loads only for its storm scenes, so in a town they
// play nothing: the mod makes its own. Deep noise rolls in swells that fade one after another; a near strike opens
// with a crack and a boom.
Stereo Rumble(std::size_t n, std::mt19937 &rng, bool near) {
    std::uniform_real_distribution<float> u(0.0f, 1.0f), white(-1.0f, 1.0f);
    Stereo                                out(n);
    const float                           seconds = static_cast<float>(n) / kRate;
    const float                           onset = near ? 0.05f : 0.35f + 0.3f * u(rng);
    const int                             rolls = 4 + static_cast<int>(u(rng) * 4.0f);
    std::vector<float>                    at(rolls), size(rolls), width(rolls);
    for (int k = 0; k < rolls; k++) {
        at[k] = k == 0 ? onset : onset + u(rng) * seconds * 0.55f;
        size[k] = k == 0 ? 1.0f : 0.35f + 0.6f * u(rng);
        width[k] = (near && k == 0 ? 0.6f : 0.35f) + 0.7f * u(rng);
    }
    for (int side = 0; side < 2; side++) {
        std::vector<float> &o = side == 0 ? out.l : out.r;
        Biquad              low1 = Filter(kLowPass, near ? 170.0f : 110.0f, 0.7f), low2 = low1;
        Biquad              grit = Filter(kBandPass, near ? 650.0f : 380.0f, 0.8f);
        float               brown = 0.0f;
        for (std::size_t i = 0; i < n; i++) {
            const float t = static_cast<float>(i) / kRate;
            float       env = 0.0f;
            for (int k = 0; k < rolls; k++) {
                const float d = (t - at[k]) / width[k];
                env += size[k] * (d < 0.0f ? std::exp(-d * d * 6.0f) : std::exp(-d * 1.3f));
            }
            env *= 1.0f - Smooth(seconds * 0.7f, seconds, t); // gone by the end
            const float x = white(rng);
            brown = brown * 0.985f + x * 0.12f;
            o[i] = (low2.Run(low1.Run(brown)) * 6.0f + (near ? 0.35f : 0.15f) * grit.Run(x)) * env;
        }
    }
    if (near) { // the crack, then the boom under it
        Stereo crack(n), boom(n);
        for (int side = 0; side < 2; side++) {
            Biquad high = Filter(kHighPass, 1600.0f, 0.7f), low = Filter(kLowPass, 80.0f, 0.7f), low2 = low;
            float  brown = 0.0f;
            for (std::size_t i = 0; i < static_cast<std::size_t>(kRate) * 2 && i < n; i++) {
                const float t = static_cast<float>(i) / kRate;
                const float x = white(rng);
                (side == 0 ? crack.l : crack.r)[i] = high.Run(x) * std::exp(-t / 0.035f) * (0.7f + 0.3f * u(rng));
                brown = brown * 0.99f + x * 0.1f;
                const float b = t < 0.02f ? 0.0f : std::min(1.0f, (t - 0.02f) / 0.012f) * std::exp(-(t - 0.02f) / 0.45f);
                (side == 0 ? boom.l : boom.r)[i] = low2.Run(low.Run(brown)) * b;
            }
        }
        Mix(out, crack, 0.9f * Rms(out));
        Mix(out, boom, 1.4f * Rms(out));
    }
    return out;
}

// A sound played once at `rms` loudness, its peaks rounded off like the loops' and its last 50 ms faded to nothing.
std::shared_ptr<const audio::PcmTrack> Once(const Stereo &raw, float rms) {
    const std::size_t n = raw.l.size();
    auto              track = std::make_shared<audio::PcmTrack>();
    track->rate = kRate;
    track->loop = false;
    track->samples.resize(n * 2);
    const float       scale = rms / std::max(Rms(raw), 1e-9f);
    const std::size_t tail = kRate / 20;
    for (std::size_t i = 0; i < n; i++) {
        const float fade = i + tail > n ? static_cast<float>(n - i) / static_cast<float>(tail) : 1.0f;
        for (int side = 0; side < 2; side++) {
            const float v = (side == 0 ? raw.l[i] : raw.r[i]) * scale * fade, a = std::abs(v);
            const float limited = a <= 0.6f ? v : std::copysign(0.6f + 0.3f * std::tanh((a - 0.6f) / 0.3f), v);
            track->samples[i * 2 + side] = static_cast<std::int16_t>(limited * 32767.0f);
        }
    }
    return track;
}

enum Loops { kLightRain, kHeavyRain, kWindLoop, kIndoorRain, kLoops };
constexpr const char *kLoopNames[kLoops] = {"rain_light", "rain_heavy", "wind", "rain_indoors"};
enum Thunders { kFarThunders = 3, kThunders = 5 }; // three far rumbles, then two near strikes
constexpr const char *kThunderNames[kThunders] = {"thunder_far_1", "thunder_far_2", "thunder_far_3", "thunder_near_1", "thunder_near_2"};

// KZ_WEATHER_SOUND_DUMP=<folder>: the three loops written there as WAVs, to listen to.
void Dump(const audio::PcmTrack &track, const char *name) {
    const char *folder = std::getenv("KZ_WEATHER_SOUND_DUMP");
    if (folder == nullptr || *folder == '\0') {
        return;
    }
    const std::string path = std::string(folder) + "/" + name + ".wav";
    std::FILE        *f = std::fopen(path.c_str(), "wb");
    if (f == nullptr) {
        return;
    }
    const auto  bytes = static_cast<std::uint32_t>(track.samples.size() * 2);
    auto        u32 = [&](std::uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto        u16 = [&](std::uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f);
    u32(36 + bytes);
    std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16);
    u16(1);
    u16(2);
    u32(static_cast<std::uint32_t>(track.rate));
    u32(static_cast<std::uint32_t>(track.rate) * 4);
    u16(4);
    u16(16);
    std::fwrite("data", 1, 4, f);
    u32(bytes);
    std::fwrite(track.samples.data(), 2, track.samples.size(), f);
    std::fclose(f);
}

void MakeLoops(std::shared_ptr<const audio::PcmTrack> out[kLoops]) {
    std::mt19937      rng(0x5ea1u);
    const std::size_t fade = kRate * 6 / 10;
    {   // Light rain: patter on leaves and ground, an occasional drip off a roof, over a thin hiss.
        const std::size_t n = kRate * 7 + fade;
        Stereo            mix(n);
        Mix(mix, Hiss(n, rng, 900.0f, 8000.0f, false), 0.45f);
        Mix(mix, Drops(n, rng, 260.0f, 1200.0f, 5500.0f, 3.0f, 14.0f), 0.85f);
        Mix(mix, Drops(n, rng, 6.0f, 400.0f, 1200.0f, 18.0f, 35.0f), 0.3f);
        out[kLightRain] = Loop(mix, fade, 0.06f);
    }
    {   // Heavy rain: a roar of drops on everything, with a low rumble under it.
        const std::size_t n = kRate * 6 + fade;
        Stereo            mix(n);
        Mix(mix, Hiss(n, rng, 150.0f, 5000.0f, true), 0.85f);
        Mix(mix, Drops(n, rng, 1100.0f, 1500.0f, 7000.0f, 2.0f, 9.0f), 0.5f);
        Mix(mix, Hiss(n, rng, 60.0f, 350.0f, true), 0.3f);
        out[kHeavyRain] = Loop(mix, fade, 0.11f);
    }
    {
        const std::size_t n = kRate * 12 + fade;
        out[kWindLoop] = Loop(Wind(n, rng), fade, 0.08f);
    }
    {   // Rain on the roof, heard from inside a house: a dull, muffled patter, now and then a soft tap close by.
        const std::size_t n = kRate * 8 + fade;
        Stereo            mix(n);
        Mix(mix, Hiss(n, rng, 80.0f, 900.0f, true), 0.6f);
        Mix(mix, Drops(n, rng, 220.0f, 300.0f, 1100.0f, 6.0f, 22.0f), 0.8f);
        Mix(mix, Drops(n, rng, 3.0f, 700.0f, 1600.0f, 10.0f, 30.0f), 0.35f);
        out[kIndoorRain] = Loop(mix, fade, 0.05f);
    }
    for (int k = 0; k < kLoops; k++) {
        Dump(*out[k], kLoopNames[k]);
    }
}

void MakeThunder(std::shared_ptr<const audio::PcmTrack> out[kThunders]) {
    std::mt19937 rng(0x7d0e5u);
    for (int k = 0; k < kThunders; k++) {
        const bool        near = k >= kFarThunders;
        const std::size_t n = static_cast<std::size_t>(kRate) * (near ? 7 : 6);
        out[k] = Once(Rumble(n, rng, near), near ? 0.2f : 0.15f);
        Dump(*out[k], kThunderNames[k]);
    }
}

struct Audio {
    std::mutex                             mutex;
    std::shared_ptr<const audio::PcmTrack> track[kLoops];
    audio::StreamChannel                  *channel[kLoops] = {};
    float                                  volume[kLoops] = {};
    std::shared_ptr<const audio::PcmTrack> thunder[kThunders];
    audio::StreamChannel                  *strike[kThunders] = {}; // one each, so a strike never cuts off another
    float                                  strike_volume[kThunders] = {};
    bool                                   ready = false;
    std::chrono::steady_clock::time_point  beat{};
};

// shortcut: leaked on purpose, like the Backrooms buzz: the mixer and the watcher thread use it until exit.
Audio &Sound() {
    static Audio *audio = new Audio;
    return *audio;
}

// The watcher, on its own thread: makes the loops (so the town doesn't stall), then fades them out whenever the
// town stops drawing (a door, a dungeon, the title, a load), which no call of ours would see.
void Watch(Audio &a) {
    std::shared_ptr<const audio::PcmTrack> made[kLoops], thunder[kThunders];
    MakeLoops(made);
    MakeThunder(thunder);
    {
        std::lock_guard lock(a.mutex);
        for (int k = 0; k < kLoops; k++) {
            a.track[k] = made[k];
        }
        for (int k = 0; k < kThunders; k++) {
            a.thunder[k] = thunder[k];
        }
        a.ready = true;
    }
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::lock_guard lock(a.mutex);
        if (std::chrono::steady_clock::now() - a.beat < std::chrono::milliseconds(300)) {
            continue;
        }
        for (int k = 0; k < kLoops; k++) {
            if (a.channel[k] == nullptr || a.volume[k] <= 0.0f) {
                continue;
            }
            a.volume[k] *= 0.6f;
            if (a.volume[k] <= 0.002f) {
                a.volume[k] = 0.0f;
                a.channel[k]->Stop();
                if (std::getenv("KZ_WEATHER_LOG") != nullptr) {
                    std::fprintf(stderr, "weather: sound %s faded out (the town is not drawn)\n", kLoopNames[k]);
                }
            } else {
                a.channel[k]->SetVolume(a.volume[k], a.volume[k]);
            }
        }
        for (int k = 0; k < kThunders; k++) { // a roll of thunder going on fades with the rest
            if (a.strike[k] == nullptr || a.strike[k]->State() != audio::StreamState::Playing) {
                continue;
            }
            a.strike_volume[k] *= 0.6f;
            if (a.strike_volume[k] <= 0.002f) {
                a.strike[k]->Stop();
            } else {
                a.strike[k]->SetVolume(a.strike_volume[k], a.strike_volume[k]);
            }
        }
    }
}

// A strike's thunder (Lightning picks when): far ones rumble softer, near ones crack and boom. `which` picks among
// the made sounds, and a little of where it sits left to right.
void Thunder(float far, int which) {
    Audio          &a = Sound();
    std::lock_guard lock(a.mutex);
    if (!a.ready) {
        return;
    }
    const bool  near = far < 0.2f;
    const int   k = near ? kFarThunders + which % (kThunders - kFarThunders) : which % kFarThunders;
    const float level = near ? 1.0f : 0.95f - 0.45f * far;
    const float pan = kPi / 4.0f + (static_cast<float>(which % 3) - 1.0f) * 0.25f;
    if (a.strike[k] == nullptr) {
        a.strike[k] = new audio::StreamChannel; // shortcut: leaked with the rest, as above
        a.strike[k]->Open(a.thunder[k]);
        a.strike[k]->SetLoop(false);
        audio::DefaultMixer().AddStreamChannel(a.strike[k]);
    }
    audio::StreamChannel &c = *a.strike[k];
    c.Stop();
    c.Seek(0);
    a.strike_volume[k] = level;
    c.SetVolume(level * std::cos(pan) * 1.4142f, level * std::sin(pan) * 1.4142f);
    c.Play();
    if (std::getenv("KZ_WEATHER_LOG") != nullptr) {
        std::fprintf(stderr, "weather: thunder %s, level %.2f\n", kThunderNames[k], level);
    }
}

// Each drawn frame in a town: the loops follow the weather, gliding to the new levels (no zipper noise).
void SoundStep(const float want[kLoops]) {
    Audio                &a = Sound();
    static std::once_flag started;
    std::call_once(started, [&a] { std::thread(Watch, std::ref(a)).detach(); });
    std::lock_guard lock(a.mutex);
    a.beat = std::chrono::steady_clock::now();
    if (!a.ready) {
        return;
    }
    for (int k = 0; k < kLoops; k++) {
        if (a.channel[k] == nullptr) {
            a.channel[k] = new audio::StreamChannel; // shortcut: leaked with the rest, as above
            a.channel[k]->Open(a.track[k]);
            a.channel[k]->SetLoop(true);
            a.channel[k]->SetVolume(0.0f, 0.0f);
            audio::DefaultMixer().AddStreamChannel(a.channel[k]);
        }
        audio::StreamChannel &c = *a.channel[k];
        const float           v = a.volume[k] + (want[k] - a.volume[k]) * 0.06f;
        if (v <= 0.002f && want[k] <= 0.002f) {
            if (c.State() == audio::StreamState::Playing) {
                c.Stop();
            }
            a.volume[k] = 0.0f;
            continue;
        }
        if (c.State() != audio::StreamState::Playing) {
            const std::int64_t frames = a.track[k]->Frames();
            c.Seek(static_cast<std::int64_t>(Hash(static_cast<std::uint32_t>(g_motion.tick) + k) % static_cast<std::uint32_t>(std::max<std::int64_t>(1, frames))));
            c.Play();
            if (std::getenv("KZ_WEATHER_LOG") != nullptr) {
                std::fprintf(stderr, "weather: sound %s starts\n", kLoopNames[k]);
            }
        }
        c.SetVolume(v, v);
        a.volume[k] = v;
    }
}

void WeatherSound(const Weather &w) {
    const float rain = w.wet * (1.0f - w.snow);
    const float heavy = std::max(Smooth(0.45f, 1.0f, w.wet), w.storm);
    float       want[kLoops];
    want[kLightRain] = Smooth(0.0f, 0.12f, rain) * (0.5f + 0.5f * Smooth(0.0f, 0.5f, rain)) * (1.0f - 0.6f * heavy);
    want[kHeavyRain] = Smooth(0.0f, 0.15f, rain) * heavy * (0.8f + 0.2f * w.storm);
    want[kWindLoop] = std::max({w.sand * 0.85f, w.storm * w.wet * (0.3f + 0.6f * w.snow), w.snow * w.wet * 0.18f, w.cloud * w.gust * 0.1f});
    want[kIndoorRain] = 0.0f;
    SoundStep(want);
}

bool InTown(int town) {
    return SaveData != nullptr && town >= TOWN_NORUNE && town <= TOWN_MUSKA_LACKA;
}

// How soaked the town being drawn is, from WeatherSky (before its world) to WeatherDraw (after it); 0 elsewhere,
// so figures in houses, dungeons and menus keep their look.
float g_figures_soaked = 0.0f;

// Soaked ground and walls darken (render/draw3d_visual.cpp asks for each town surface it draws): the ground, e0Nb..,
// and the Georama parts, e0Nt.., by up to 27% alike. The parts bring their own ground (a house's mound, a tree's plot):
// darkened less than the ground round them, they stood out as pale patches in the rain. Muska Lacka never gets rain.
// Toan and the townsfolk out in it darken by 22%: left bright, they glowed against the dark
// ground once the near grass gave way to it.
void WetShade(std::string_view name, gfx::MeshConstants &constants) {
#if __has_include("render/grass.hpp") // Modern Grass & Relief tells which pictures are people's
    const bool figure = dc::render::PortTextureIsFigure(name);
#else
    const bool figure = false;
#endif
    if (g_figures_soaked > 0.0f && figure) {
        const float keep = 1.0f - g_figures_soaked * 0.22f;
        for (int c = 0; c < 3; c++) {
            constants.diffuse[c] *= keep;
            constants.ambient_material[c] *= keep;
        }
        return;
    }
    if (name.size() < 4 || (name[0] | 0x20) != 'e' || name[1] != '0' || name[2] < '1' || name[2] > '3') {
        return;
    }
    const char kind = static_cast<char>(name[3] | 0x20);
    if (kind != 'b' && kind != 't') {
        return;
    }
    const int town = name[2] - '1';
    if (!InTown(town)) {
        return;
    }
    const float soaked = Current(town).soaked;
    if (soaked <= 0.0f) {
        return;
    }
    const float keep = 1.0f - soaked * 0.27f;
    for (int c = 0; c < 3; c++) {
        constants.diffuse[c] *= keep;
        constants.ambient_material[c] *= keep;
    }
}

} // namespace

// ---- Cloud shadows ---------------------------------------------------------------------------------

// The main cloud layers (WeatherSky): the dome's texture scale and how fast the wind carries them. The dome puts a
// layer of scale s on a plane 4000 s above the camera, where its texture coordinate is world xz / 4000 plus its drift.
constexpr float kFairLayer[2] = {0.5f, 0.00012f}, kRainLayer[2] = {0.42f, 0.00022f};

// The fair-weather puffs, which the desert hasn't: thin high wisps are all it gets.
float FairClouds(int town) {
    return town == TOWN_MUSKA_LACKA ? 0.0f : 1.0f;
}
constexpr std::uint32_t kMeshCloudShadow = 1u << 25; // shaders/mesh.vert kCloudShadow (weather_clouds.patch)

// What the clouds do to the sun's light this frame, from WeatherFigures/WeatherSky until WeatherDraw: each lit
// surface the town draws (WeatherWet) loses the sun's share of its light where a cloud stands between it and the
// sun or moon, the mesh shader working the cloud texture out where the sun's ray through the surface meets the layer.
struct CloudShadow {
    bool  on = false;
    float k[2] = {};             // the ray to the sun: xz across per unit up
    float offset[4] = {};        // the fair layer's texture offset, the rain layers' (texture units)
    float amount[4] = {};        // fair, grey and storm cloud, and how much of the sun's light a cloud takes
    float sun_clear = 1.0f;      // how much of the sun the camera sees past the clouds and the overcast
};
CloudShadow g_shadow;

// Where the game's sun or moon stands (the frames EdDrawLensFlare uses), from `cam`; false while it is down.
bool SunDirection(const float cam[3], float dir[3], bool &moon) {
    const int index = std::clamp(static_cast<int>(NowTime / 3.0f), 0, 3);
    CFrame   *frame = SunFrame[index];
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
    moon = index == 3;
    return dir[1] > 0.02f;
}

// How much of the sun's light reaches the point (x, y, z) past the cloud layers (not the even overcast).
float CloudClear(float x, float y, float z) {
    const float u = (x - g_shadow.k[0] * y) / 4000.0f, v = (z - g_shadow.k[1] * y) / 4000.0f;
    const float rain = FieldAt(u + g_shadow.offset[2], v + g_shadow.offset[3]);
    const float fair = FieldAt(u + g_shadow.offset[0], v + g_shadow.offset[1]);
    auto        cover = [](float n, float c, float soft) { return Smooth(0.0f, soft, std::clamp((n - c) / (1.0f - c), 0.0f, 1.0f)); };
    return (1.0f - g_shadow.amount[0] * cover(fair, 0.58f, 0.3f)) * (1.0f - g_shadow.amount[1] * cover(rain, 0.36f, 0.35f)) *
           (1.0f - g_shadow.amount[2] * cover(rain, 0.16f, 0.4f));
}

void SetCloudShadow(int town) {
    g_shadow = {};
    if (!InTown(town)) {
        return;
    }
    // KZ_WEATHER_TIME=0..12 (the game's clock: 9 to 12 is night): set once on entering town, to look at an hour.
    static const char *hour = std::getenv("KZ_WEATHER_TIME");
    if (hour != nullptr && SaveData != nullptr) {
        NowTime = std::clamp(static_cast<float>(std::atof(hour)), 0.0f, 11.99f);
        SaveData->SetNowTime(NowTime);
        hour = nullptr;
    }
    static bool checked = false;
    if (!checked && std::getenv("KZ_WEATHER_CHECK") != nullptr) {
        checked = true;
        CloudFieldCheck();
    }
    const Weather w = Current(town);
    const View    view = ViewNow();
    float         dir[3];
    bool          moon = false;
    if (!SunDirection(view.cam, dir, moon)) {
        g_shadow.sun_clear = 0.0f;
        return;
    }
    const float overcast = std::max({w.cloud * (0.8f + 0.2f * w.storm), w.sand * 0.75f, w.fog}); // as WeatherSky's
    const float up = std::max(dir[1], 0.2f); // a low sun's shadows would race across the town
    g_shadow.k[0] = dir[0] / up;
    g_shadow.k[1] = dir[2] / up;
    const float *layers[2] = {kFairLayer, kRainLayer};
    for (int l = 0; l < 2; l++) {
        const float height = view.cam[1] + 4000.0f * layers[l][0];
        for (int c = 0; c < 2; c++) {
            g_shadow.offset[l * 2 + c] = Wrap(g_shadow.k[c] * height / 4000.0f + static_cast<float>(WrapD(g_motion.cloud[c] * layers[l][1], 1.0)), 1.0f);
        }
    }
    g_shadow.amount[0] = 0.9f * (1.0f - w.cloud) * FairClouds(town);
    g_shadow.amount[1] = w.cloud * (1.0f - w.storm);
    g_shadow.amount[2] = w.cloud * w.storm;
    // A cloud takes most of the sun's light; under an even overcast there is little left to take.
    g_shadow.amount[3] = (moon ? 0.6f : 0.8f) * Smooth(0.03f, 0.2f, dir[1]) * (1.0f - 0.92f * overcast);
    g_shadow.sun_clear = (1.0f - 0.92f * overcast) * CloudClear(view.cam[0], view.cam[1], view.cam[2]);
    static const bool off = std::string_view(std::getenv("KZ_CLOUD_SHADOWS") ? std::getenv("KZ_CLOUD_SHADOWS") : "") == "0";
    g_shadow.on = g_shadow.amount[3] > 0.01f && !off; // KZ_CLOUD_SHADOWS=0: none (the lens flare still hides)
    if (std::getenv("KZ_WEATHER_LOG") != nullptr && SaveData != nullptr && SaveData->GetPlayTime() % 120 == 0) {
        std::fprintf(stderr, "weather: %s dir %.2f %.2f %.2f, shadow %.2f, sun seen %.2f, clouds %.2f %.2f %.2f\n", moon ? "moon" : "sun", dir[0], dir[1],
                     dir[2], g_shadow.amount[3], g_shadow.sun_clear, g_shadow.amount[0], g_shadow.amount[1], g_shadow.amount[2]);
        // The shade on the ground around Toan, 100 units a character, north up: '#' under cloud, '.' in sun.
        for (int z = 6; z >= -6; z--) {
            std::string row;
            for (int x = -12; x <= 12; x++) {
                const float clear = CloudClear(view.feet[0] + x * 50.0f, view.ground, view.feet[1] + z * 100.0f);
                row += x == 0 && z == 0 ? '@' : clear < 0.5f ? '#' : clear < 0.85f ? '+' : '.';
            }
            std::fprintf(stderr, "weather:   shade %s\n", row.c_str());
        }
    }
}

// Shade one surface's draw (WeatherWet): its object space to the point under the sun's ray at height 0, in the cloud
// texture's units, in the clip-plane rows (these draws never clip), and the layers in the lights' spare w.
void CloudShade(gfx::MeshConstants &constants, const float model[4][4]) {
    if (!g_shadow.on || (constants.flags & (gfx::kMeshShadow | gfx::kMeshClip0 | gfx::kMeshClip1)) != 0) {
        return;
    }
    for (int i = 0; i < 4; i++) {
        constants.clip_plane[0][i] = (model[i][0] - g_shadow.k[0] * model[i][1]) / 4000.0f;
        constants.clip_plane[1][i] = (model[i][2] - g_shadow.k[1] * model[i][1]) / 4000.0f;
        constants.light_direction[i][3] = g_shadow.offset[i];
        constants.light_color[i][3] = g_shadow.amount[i];
    }
    constants.flags |= kMeshCloudShadow;
}

// The lens flare: gone while the sun is behind cloud, back once it is clear (a margin between, so a thin cloud's
// edge doesn't flicker it).
bool SunOut() {
    static bool out = true;
    out = out ? g_shadow.sun_clear > 0.35f : g_shadow.sun_clear > 0.55f;
    return out;
}

float g_fog = 0.0f; // how thick the fog on screen is (WeatherFog)

// For the Open World mod (its patches\with\Weather), which keeps far land in sight through the town's own haze.
float WeatherFogNow() {
    return g_fog;
}

// The town has just set the hour's light and distance fog (editloop.cpp MainEditMode, each frame): draw that fog in, its
// colour a little greyer. Looking down from high up (building, flying) it thins, or the town would be gone.
void WeatherFog(int town) {
    g_fog = 0.0f;
    const float fog = InTown(town) ? Current(town).fog : 0.0f;
    if (fog <= 0.0f) {
        return;
    }
    const CEditArea *base = pEditGround != nullptr ? pEditGround->areas[0] : nullptr; // off its grid the town's own level
    const float     *cam = mgRenderInfo.position;
    Cell             cell;
    const float      above = cam[1] - (GridCell(cam[0], cam[2], cell) ? cell.y : base != nullptr ? base->offset_y : 0.0f);
    g_fog = fog * (1.0f - 0.85f * Smooth(120.0f, 420.0f, above));
    // The thickest: nothing within kClear, kLeft of it by kGone (a share of the picture's own colour, 255 all of it).
    constexpr float kClear = 90.0f, kGone = 1150.0f, kLeft = 28.0f; // the next hill still shows through (under 11 shader packs take it for solid)
    constexpr float kB = (255.0f - kLeft) * kClear * kGone / (kGone - kClear);
    RenderInfo     &info = mgRenderInfo;
    auto            towards = [](float &from, float to) { from += (to - from) * g_fog; };
    towards(info.fog_a, 255.0f - kB / kClear);
    towards(info.fog_b, kB);
    towards(info.fog_near, 255.0f);
    towards(info.fog_far, kLeft);
    const float grey = 0.3f * info.fog_red + 0.59f * info.fog_green + 0.11f * info.fog_blue;
    auto        pale = [&](u_char &c, float tint, float night) { c = Byte(c + (std::max(grey * tint, night) - c) * 0.6f * g_fog); };
    pale(info.fog_red, 0.98f, 44.0f); // by night it still shows, a dim blue grey
    pale(info.fog_green, 1.0f, 50.0f);
    pale(info.fog_blue, 1.03f, 64.0f);
    if (std::getenv("KZ_WEATHER_LOG") != nullptr && SaveData->GetPlayTime() % 120 == 0) {
        std::fprintf(stderr, "weather: fog %.2f, on screen %.2f (camera %.0f up), colour %d %d %d, a %.1f b %.0f\n", fog, g_fog, above, info.fog_red, info.fog_green,
                     info.fog_blue, info.fog_a, info.fog_b);
    }
}

// The sky over the game's painted one: drifting clouds lit by the hour, an overcast in bad weather (pale before
// snow), lightning bolts in storms.
// Before the town's far pass (editloop.cpp), which draws Toan and the townsfolk far from the camera before the sky:
// WeatherSky would be too late for them.
void WeatherFigures(int town) {
    g_figures_soaked = InTown(town) ? Current(town).soaked : 0.0f;
    SetCloudShadow(town);
}

void WeatherSky(int town) {
    g_figures_soaked = 0.0f;
    SetCloudShadow(town);
    if (!InTown(town)) {
        return;
    }
    const Weather   w = Current(town);
    g_figures_soaked = w.soaked;
    const Textures &tex = Make();
    const View      view = ViewNow();
    float           light[3];
    SkyLight(light);
    const float overcast = std::max(w.cloud * (0.8f + 0.2f * w.storm), w.sand * 0.75f);
    const float dim = 1.0f - (0.3f * w.cloud + 0.25f * w.storm) * (1.0f - 0.45f * w.snow);
    const bool  desert = town == TOWN_MUSKA_LACKA;
    float       tint[3] = {1.0f, 1.0f, 1.0f};
    if (desert) {
        tint[0] = 1.0f - 0.08f * w.sand;
        tint[1] = 1.0f - 0.22f * w.sand;
        tint[2] = 1.0f - 0.45f * w.sand;
    }
    Mesh m;
    // The overcast: the painted sky goes under a grey (paler with snow coming, a sandy haze in the desert),
    // lighter at the horizon.
    if (overcast > 0.0f) {
        const float zero[2] = {0.0f, 0.0f};
        Dome(m, view.cam, 1.0f, zero, [&](const float *dir, float *rgb, float &a) {
            const float horizon = 1.0f - Smooth(0.0f, 0.5f, dir[1]);
            for (int c = 0; c < 3; c++) {
                const float rain = 118.0f + 40.0f * horizon + (c == 2 ? 8.0f : 0.0f);
                const float snow = 168.0f + 30.0f * horizon + (c == 2 ? 10.0f : 0.0f);
                const float grey = desert ? (c == 0 ? 205.0f : c == 1 ? 168.0f : 118.0f) : rain + (snow - rain) * w.snow;
                rgb[c] = grey * light[c] * dim;
            }
            a = 128.0f * overcast * (desert ? 0.75f + 0.25f * horizon : 0.92f);
        });
        DrawWorld(m, gfx::kNullTexture, false, false);
    }
    // Two layers of cloud on the wind: high wisps, slow; the main clouds below, faster, thickening from
    // fair-weather puffs to grey rain cloud and on to a dark storm deck.
    auto layer = [&](int look, float scale, float speed, float alpha, float brightness) {
        if (alpha <= 0.01f) {
            return;
        }
        const float offset[2] = {static_cast<float>(WrapD(g_motion.cloud[0] * speed, 1.0)), static_cast<float>(WrapD(g_motion.cloud[1] * speed, 1.0))};
        Dome(m, view.cam, scale, offset, [&](const float *dir, float *rgb, float &a) {
            for (int c = 0; c < 3; c++) {
                rgb[c] = 128.0f * light[c] * tint[c] * brightness * dim;
            }
            a = 128.0f * alpha * (look == kFair ? FairClouds(town) : desert ? 0.6f : 1.0f) * Smooth(0.0f, 0.2f, dir[1]);
        });
        DrawWorld(m, tex.clouds[look], false, false);
    };
    const float bright = 0.95f + 0.15f * w.snow;
    layer(kWisps, 0.22f, 0.00004f, 0.55f * (1.0f - overcast), 1.1f);
    layer(kFair, kFairLayer[0], kFairLayer[1], 0.9f * (1.0f - w.cloud), 1.0f); // CloudShade's shadows follow these three
    layer(kGrey, kRainLayer[0], kRainLayer[1], w.cloud * (1.0f - w.storm), bright);
    layer(kStormy, kRainLayer[0], kRainLayer[1], w.cloud * w.storm, bright);
    // Lightning: the clouds light up and a bolt forks down to the horizon.
    if (w.snow < 0.5f) {
        float azimuth = 0.0f;
        if (const float flash = Lightning(g_motion.tick, w.storm * w.wet, &azimuth); flash > 0.0f) {
            const float zero[2] = {0.0f, 0.0f};
            Dome(m, view.cam, 1.0f, zero, [&](const float *dir, float *rgb, float &a) {
                rgb[0] = 210.0f;
                rgb[1] = 220.0f;
                rgb[2] = 255.0f;
                a = 128.0f * 0.5f * flash * (0.4f + 0.6f * Smooth(0.0f, 0.4f, dir[1]));
            });
            DrawWorld(m, gfx::kNullTexture, false, false);
            DrawBolt(view.cam, azimuth, flash, g_motion.tick);
        }
    }
    if (g_fog > 0.0f) { // the sky and the far hills go into the fog, overhead the least
        const float zero[2] = {0.0f, 0.0f};
        Dome(m, view.cam, 1.0f, zero, [&](const float *dir, float *rgb, float &a) {
            rgb[0] = mgRenderInfo.fog_red;
            rgb[1] = mgRenderInfo.fog_green;
            rgb[2] = mgRenderInfo.fog_blue;
            a = 128.0f * g_fog * (0.92f - 0.3f * Smooth(0.2f, 0.95f, dir[1]));
        });
        DrawWorld(m, gfx::kNullTexture, false, false);
    }
}

bool EdVillagerOnSchedule(int slot); // game/editloop3.cpp (weather_villagers.patch)

// Whether the weather keeps the townsfolk at home: steady rain or a blizzard, not a drizzle or a gentle snowfall.
// The game's own villager schedule asks (EdSelectVillager, through weather_villagers.patch): nobody goes out on the
// daily round, so everyone whose house stands counts as home, and the houses show them as they always do.
bool WeatherKeepsIndoors(int town) {
    if (!InTown(town) || town == TOWN_MUSKA_LACKA) {
        return false;
    }
    const Weather w = Current(town);
    return w.wet * (1.0f - w.snow) >= 0.3f || w.snow * w.storm >= 0.5f;
}

// The spot outside the door of villager slot `slot`'s house, where Toan stands to go in: the house's door event
// point, placed with the house as EdSearchEvent places it.
bool HouseDoor(int slot, float out[4]) {
    const VILLAGER_INFO &info = EdVillagerInfo[slot];
    if (info.character_no < 0 || EditMapInfo == nullptr || pEditGround == nullptr) {
        return false;
    }
    CMapObject *house = pEditGround->GetPartsObject(info.character_no);
    if (house == nullptr) {
        return false;
    }
    ED_EVENT_POINT *point = EditMapInfo->work.events.points;
    for (int k = 0; k < 256; k++, point++) {
        if (point->enabled == 0 || point->event_type != ED_EVENT_POINT_DOOR || point->parts_no != info.character_no) {
            continue;
        }
        sceVu0FVECTOR position, rotation;
        sceVu0CopyVector(position, point->position);
        sceVu0CopyVector(rotation, point->rotation);
        GetPosRot(house, position, rotation);
        sceVu0CopyVector(out, position);
        return true;
    }
    return false;
}

// Villagers running home out of the rain, by slot.
struct Homeward {
    bool  going = false, arrived = false;
    float door[4] = {};
    int   frames = 0;
};
Homeward g_homeward[10];

// Fades villager `villager` a step toward gone (the game's own fade gives back 8 a frame: gone in about 16 frames),
// then drops it as the game drops villagers it no longer draws (editloop.cpp, time change).
void FadeAway(int slot, CNPCharacter &villager) {
    villager.ambient_offset[3] -= 16.0f;
    if (villager.ambient_offset[3] > 0.0f) {
        return;
    }
    villager.ambient_offset[3] = 0.0f;
    villager.initialized = false;
    g_homeward[slot] = Homeward{};
    if (std::getenv("KZ_WEATHER_LOG") != nullptr) {
        std::fprintf(stderr, "weather: villager %d (%s) went home out of the rain\n", slot, EdVillagerInfo[slot].name);
    }
}

// When the rain sets in while Toan is out, those out on their daily round run for their own front door and go in
// (they are home now, and the house shows them when Toan visits); one whose house has no door near fades where they
// stand. Those an event put out stay, and nobody goes in the middle of a talk or a scene. They come out again the
// next time the game picks who is out (a house visit, the time of day) once it has stopped.
void SendHome(int town) {
    static int listed = -1, in_town = 0;
    in_town = listed == town ? in_town : in_town + 1;
    if (in_town == 200 && listed != town && EditMapInfo != nullptr && pEditGround != nullptr && std::getenv("KZ_WEATHER_LOG") != nullptr) {
        listed = town; // the doors, to test with (pos x y z)
        ED_EVENT_POINT *point = EditMapInfo->work.events.points;
        for (int k = 0; k < 256; k++, point++) {
            CMapObject *house = point->parts_no >= 0 ? pEditGround->GetPartsObject(point->parts_no) : nullptr;
            if (point->enabled == 0 || point->event_type != ED_EVENT_POINT_DOOR || house == nullptr) {
                continue;
            }
            sceVu0FVECTOR position, rotation;
            sceVu0CopyVector(position, point->position);
            sceVu0CopyVector(rotation, point->rotation);
            GetPosRot(house, position, rotation);
            std::fprintf(stderr, "weather: door %s (house %d) at %.0f %.0f %.0f turned %.2f\n", point->destination, point->parts_no,
                         position[0], position[1], position[2], rotation[1]);
        }
        for (int i = 0; i < 10; i++) {
            if (EdVillager[i].initialized) {
                std::fprintf(stderr, "weather: villager %d %s house %d schedule %d\n", i, EdVillagerInfo[i].name, EdVillagerInfo[i].character_no,
                             EdVillagerOnSchedule(i) ? 1 : 0);
            }
        }
    }
    const bool rain = GameMode == ED_MODE_WALK && WeatherKeepsIndoors(town);
    for (int i = 0; i < 10; i++) {
        CNPCharacter &villager = EdVillager[i];
        Homeward     &home = g_homeward[i];
        if (!villager.initialized || villager.frame == nullptr) {
            home = Homeward{};
            continue;
        }
        if (!rain || !EdVillagerOnSchedule(i)) {
            continue;
        }
        sceVu0FVECTOR at;
        villager.GetPosition(at);
        if (!home.going) {
            int             index = -1, set = 0;
            tagMOTION_TYPE *walk = villager.GetMotionParam(1, &index, nullptr, nullptr, &set);
            if (walk == nullptr || walk->motion_info == nullptr || !HouseDoor(i, home.door) ||
                std::hypot(home.door[0] - at[0], home.door[2] - at[2]) > 450.0f) {
                FadeAway(i, villager); // no walk, no door, or too far to see them get there
                continue;
            }
            while (villager.CheckSeq() != 0) { // drop their stroll
                villager.NextSeq();
            }
            const float speed = std::max(EdVillagerInfo[i].move_speed, 0.5f) * 2.2f;
            villager.SetSeq(home.door, speed);
            villager.SetWait(60 * 60); // and stay put there, so the game sends them nowhere else while they go in
            EdVillagerInfo[i].initial_motion = 1; // a standing villager walks too (the game pins those to their spot)
            home.going = true;
            home.frames = 0;
            if (std::getenv("KZ_WEATHER_LOG") != nullptr) {
                std::fprintf(stderr, "weather: villager %d (%s) runs home, %.0f away\n", i, EdVillagerInfo[i].name,
                             std::hypot(home.door[0] - at[0], home.door[2] - at[2]));
            }
        }
        home.frames++;
        villager.sequence_enabled = 1;
        int             index = -1, set = 0;
        tagMOTION_TYPE *walk = villager.GetMotionParam(1, &index, nullptr, nullptr, &set);
        if (walk != nullptr && walk->motion_info != nullptr && villager.motion_no == 1) {
            villager.SetMotionSpeed(walk->motion_info[index].speed * 1.8f); // the walk, quickened to a run
        }
        // At the door (or stuck on the way for twelve seconds): in they go.
        const float left = std::hypot(home.door[0] - at[0], home.door[2] - at[2]);
        if (left < 4.0f || home.frames > 60 * 12) {
            if (!home.arrived && std::getenv("KZ_WEATHER_LOG") != nullptr) {
                std::fprintf(stderr, "weather: villager %d at the door after %d frames, %.0f short\n", i, home.frames, left);
            }
            home.arrived = true;
            FadeAway(i, villager);
        }
    }
}

// ---- The townsfolk at home in the rain ----------------------------------------------------------------------
// The game's houses don't seat their residents by themselves, so when Toan steps into a house while the rain keeps
// its people in, the mod seats them in the room (SeatResidents). A house runs its own script, not the town's, so a
// talk to one of them runs the town's (WeatherEventProgram): their own lines, their requests, as out in the street.

// A copy of the town's event script and its message file, kept for talks indoors. 64-byte blocks: the script
// machine and the message window read them in place, as they read the game's own copies.
struct alignas(64) Block {
    std::uint8_t bytes[64];
};
struct TownScript {
    std::string        key; // which town's (data folder + map name + language)
    std::vector<Block> program, messages;
};
TownScript g_town_script;
bool       g_seated[10] = {};         // villager slots the mod seated in this room

// The seated people's models and motions live here, not in the room's villager memory: the house runs its events
// in scratch memory that starts where that ends, and the first one would write over them.
CDataAlloc2<1> &SeatArena() {
    constexpr int kQuads = 16 * 1024 * 1024 / 16; // 16 MiB: a villager takes a few hundred KiB
    static auto  *storage = new Block[kQuads * 16 / sizeof(Block)]; // shortcut: kept for the whole run
    static auto  *arena = new CDataAlloc2<1>(kQuads);
    arena->base = reinterpret_cast<u_char *>(storage);
    arena->limit = kQuads;
    return *arena;
}
short     *g_house_messages = nullptr; // the house's message file while the town's stands in for a talk

// Reads a data file whole into blocks, with room for the language layer's rewrite (it fits the sectors read).
bool ReadBlocks(const std::string &path, std::vector<Block> &out) {
    std::vector<std::uint8_t> raw;
    if (!dc::data::DataReadReadFile(path, raw) || raw.empty()) {
        return false;
    }
    const std::size_t bytes = (raw.size() + 2047) / 2048 * 2048 + 2048;
    out.assign(bytes / sizeof(Block), Block{});
    int size = 0;
    return LoadFile2(const_cast<char *>(path.c_str()), out.data(), &size, 0) != 0 && size > 0 &&
           static_cast<std::size_t>(size) <= bytes;
}

const TownScript *TownScriptNow() {
    const std::string key = std::string(EditDataDir) + "|" + EditMapName + "|" + std::to_string(LanguageCode);
    if (g_town_script.key != key) { // the same files the town's LoadScript (editloop.cpp) reads
        g_town_script = TownScript{};
        const std::string program = std::string(EditDataDir) + "event.stb";
        const std::string messages = std::format("{}{}_{}.mes", EditDataDir, EditMapName, LanguageCode);
        if (!ReadBlocks(program, g_town_script.program)) {
            return nullptr;
        }
        ReadBlocks(messages, g_town_script.messages);
        g_town_script.key = key;
    }
    return g_town_script.program.empty() ? nullptr : &g_town_script;
}

// The house the room belongs to: the town door whose room this is.
int HouseOfRoom() {
    if (EdInInfo == nullptr || EditMapInfo == nullptr) {
        return -1;
    }
    const std::string_view room = EdInInfo->name;
    ED_EVENT_POINT        *point = EditMapInfo->work.events.points;
    for (int k = 0; k < 256; k++, point++) {
        if (point->enabled == 0 || point->event_type != ED_EVENT_POINT_DOOR || point->parts_no < 0 || point->destination[0] == '\0') {
            continue;
        }
        const std::string folder = "/" + std::string(point->destination, strnlen(point->destination, sizeof(point->destination))) + "/";
        if (room.find(folder) != std::string_view::npos) {
            return point->parts_no;
        }
    }
    return -1;
}

// Whether another room of this house (its basement: i01h05 -> i01h051) loads `name` from its own script: the
// llamas live down there, and the game puts them there itself, rain or not.
bool LivesInOtherRoom(std::string_view name) {
    std::string directory = EdInInfo->name; // "gedit/e01/in/i01h05/i01h05e"
    directory.resize(std::min(directory.size(), directory.rfind('/')));
    for (char n = '1'; n <= '9'; n++) {
        std::vector<std::uint8_t> script;
        if (dc::data::DataReadReadFile(directory + n + "/event.stb", script) &&
            std::string_view(reinterpret_cast<const char *>(script.data()), script.size()).find(name) != std::string_view::npos) {
            return true;
        }
    }
    return false;
}

// Seats the house's people who are home out of the rain (the game's own test, EdCheckVillagerIn: their house stands,
// their Atla is in it, no scene has them out), a few steps into the room facing Toan as he comes in; up to three,
// and only while the room's character memory has plenty of room for them (running out would stop the game).
void SeatResidents(int town) {
    for (bool &seated : g_seated) {
        seated = false;
    }
    if (!WeatherKeepsIndoors(town) || EditMapInfo == nullptr || EdExchangeInfo.player == nullptr) {
        return;
    }
    const int house = HouseOfRoom();
    if (house < 0) {
        return;
    }
    SeatArena().used = 0; // this room's people only: the last room's are gone with it
    sceVu0FVECTOR at;
    EdExchangeInfo.player->GetPosition(at);
    const float facing = EdExchangeInfo.player->GetRotation()->y;
    const float ahead[2] = {std::sin(facing), std::cos(facing)}, side[2] = {ahead[1], -ahead[0]};
    int         placed = 0;
    for (int k = 0; k < 16 && placed < 3; k++) {
        VILLAGER_INFO &info = EditMapInfo->villagers[k];
        if (info.name[0] == '\0' || info.character_no != house || EdCheckVillagerIn(k, &info) == 0) {
            continue;
        }
        int slot = -1;
        bool here = false;
        for (int s = 0; s < 10; s++) {
            // already in the room: most houses seat their family themselves, from the house's character pack
            // ("e08p04a.cfg" is p04a), under names the Weather patch keeps (editloop3.cpp)
            here = here || (EdVillager[s].initialized && std::string_view(EdVillager[s].resource_name).find(info.name) != std::string_view::npos);
            if (slot < 0 && !EdVillager[s].initialized) {
                slot = s;
            }
        }
        std::vector<std::uint8_t> chr;
        char directory[64];
        GetEditDataDir(directory);
        if (here || slot < 0 || LivesInOtherRoom(info.name) || !dc::data::DataReadReadFile(std::format("{}chara/{}.chr", directory, info.name), chr)) {
            continue;
        }
        CDataAlloc2<1> &arena = SeatArena();
        const long      need = static_cast<long>(chr.size() / 16) * 2 + 4096; // quadwords, with a wide margin
        if (arena.limit - arena.used < need) {
            if (std::getenv("KZ_WEATHER_LOG") != nullptr) {
                std::fprintf(stderr, "weather: no room to seat %s in the house (%d quads free)\n", info.name, arena.limit - arena.used);
            }
            break;
        }
        CNPCharacter &villager = EdVillager[slot];
        villager.texture_block = slot + 54; // as the game's _LOAD_IN_VILLAGER (editloop3.cpp)
        EdLoadVillager(info.name, &villager, &arena);
        if (!villager.initialized || villager.frame == nullptr) {
            continue;
        }
        std::snprintf(villager.resource_name, sizeof(villager.resource_name), "%s", info.name); // loading clears it
        EdVillagerInfo[slot] = info;
        villager.map_parts_no = info.character_no;
        villager.villager_id = info.index;
        villager.near_camera = true;
        villager.draw_enabled = true;
        villager.event_status = 1;
        villager.ambient_offset[3] = 128.0f;
        const float across = placed == 0 ? 0.0f : (placed == 1 ? 14.0f : -14.0f);
        villager.SetPosition(at[0] + ahead[0] * 30.0f + side[0] * across, at[1], at[2] + ahead[1] * 30.0f + side[1] * across);
        villager.SetRotation(0.0f, facing + kPi, 0.0f);
        villager.SetMotion(0, 0);
        g_seated[slot] = true;
        placed++;
        if (std::getenv("KZ_WEATHER_LOG") != nullptr) {
            std::fprintf(stderr, "weather: %s is home out of the rain, in slot %d\n", info.name, slot);
        }
    }
}

// The program for each event the house starts (game/edit_in.cpp): a talk to one of the people the mod seated runs
// in the town's script, with the town's messages in the event window; anything else in the house's own.
char *WeatherEventProgram(int event_no, char *house) {
    if (g_house_messages != nullptr) { // a talk of theirs before: the house's messages back
        EditEventMes1.SetBuff(g_house_messages);
        g_house_messages = nullptr;
    }
    CNPCharacter *talker = EdNowTalkChara();
    const long    slot = talker == nullptr ? -1 : talker - EdVillager;
    if (slot < 0 || slot >= 10 || !g_seated[slot] || !talker->initialized ||
        (event_no != 0x100 && event_no != EdVillagerInfo[slot].talk_event_no)) {
        return house;
    }
    const TownScript *town = TownScriptNow();
    if (town == nullptr) {
        return house;
    }
    if (!town->messages.empty()) {
        g_house_messages = EditEventMes1.buff;
        EditEventMes1.SetBuff(reinterpret_cast<short *>(const_cast<Block *>(town->messages.data())));
    }
    if (std::getenv("KZ_WEATHER_LOG") != nullptr) {
        std::fprintf(stderr, "weather: talk %d with %s runs the town's script\n", event_no, EdVillagerInfo[slot].name);
    }
    return reinterpret_cast<char *>(const_cast<Block *>(town->program.data()));
}

// Inside a house in a town (each frame of the house loop, game/edit_in.cpp): while it rains outside you hear it on
// the roof, quieter and duller than out in it, louder in a downpour. The town's loops glide out as you come in.
void WeatherIndoors(int town) {
    if (!InTown(town)) {
        return;
    }
    const Weather w = Current(town);
    const float   rain = w.wet * (1.0f - w.snow);
    const float   heavy = std::max(Smooth(0.45f, 1.0f, w.wet), w.storm);
    float         want[kLoops] = {};
    want[kIndoorRain] = Smooth(0.0f, 0.12f, rain) * (0.5f + 0.5f * heavy) * 0.6f;
    SoundStep(want);
    static int seen = -1000, since = 0;
    since = w.frame - seen > 60 ? 0 : since + 1; // frames in this room
    seen = w.frame;
    if (since == 0) {
        g_house_messages = nullptr; // a new room: its own script and messages are in
        for (bool &seated : g_seated) {
            seated = false;
        }
    }
    if (since == 20) { // the house's own start-up has seated its people by now
        SeatResidents(town);
    }
    if (since == 150 && std::getenv("KZ_WEATHER_LOG") != nullptr) { // once a room: who is home
        std::fprintf(stderr, "weather: indoors, keeps indoors %d, home:", WeatherKeepsIndoors(town) ? 1 : 0);
        for (int i = 0; i < 10; i++) {
            if (EdVillager[i].CheckDraw() != 0) {
                std::fprintf(stderr, " %d:%s(house %d, model %s, id %d)", i, EdVillagerInfo[i].name, EdVillagerInfo[i].character_no, EdVillager[i].resource_name, EdVillager[i].villager_id);
            }
        }
        std::fprintf(stderr, "\n");
    }
}

// The weather in the town, drawn after it and its effects, before the HUD; false while it hides the sun (no lens
// flare then).
bool WeatherDraw(int town) {
    Prof prof("all");
    g_figures_soaked = 0.0f; // the town's world is drawn: the HUD's figures stay as they are
    const bool sun_out = !InTown(town) || SunOut();
    g_shadow.on = false;
    if (!InTown(town)) {
        return true;
    }
    const Weather w = Current(town);
    Advance(w);
    WeatherSound(w);
    BirdsAway(w.wet * (1.0f - w.snow) >= 0.3f || w.storm >= 0.5f || w.sand >= 0.4f);
    SendHome(town);
    const Textures &tex = Make();
    const View      view = ViewNow();
    float           light[3];
    SkyLight(light);
    DrawFootprints(town, w, view, light, tex);
    UpdateCover(town, view, 300);
    CoverScan(town, view);
    if (w.wet <= 0.0f && w.sand <= 0.0f && w.cloud <= 0.0f && w.soaked <= 0.0f) {
        return sun_out;
    }
    std::vector<gfx::Vertex2D> quads;
    if (town == TOWN_MUSKA_LACKA) {
        DrawSand(view, w, light, tex);
        const float haze[3] = {196.0f * light[0], 152.0f * light[1], 92.0f * light[2]};
        Fill(quads, haze, 0.62f * w.sand, 0.3f * w.sand); // the air thick with sand
        DrawScreen(quads);
        return sun_out;
    }
    const float rain = w.wet * (1.0f - w.snow), snow = w.wet * w.snow;
    DrawPuddles(view, w, rain, light, tex);
    // The overcast darkens everything (less under snow cloud, which is pale), and a blizzard whites it out.
    const float dark[3] = {28.0f, 34.0f, 46.0f}, pale[3] = {150.0f * light[0], 158.0f * light[1], 172.0f * light[2]};
    float       grey[3];
    for (int c = 0; c < 3; c++) {
        grey[c] = dark[c] + (pale[c] - dark[c]) * w.snow;
    }
    const float thin = 1.0f - 0.35f * w.snow;
    Fill(quads, grey, (0.14f * w.cloud + 0.16f * w.wet + 0.2f * w.storm) * thin, (0.08f * w.cloud + 0.1f * w.wet + 0.2f * w.storm) * thin);
    const float white[3] = {215.0f * light[0], 220.0f * light[1], 230.0f * light[2]};
    Fill(quads, white, 0.42f * w.storm * snow, 0.3f * w.storm * snow);
    DrawScreen(quads);
    quads.clear();
    if (rain > 0.0f) {
        DrawRain(view, w, rain, light, tex);
    }
    if (snow > 0.0f) {
        DrawSnow(view, w, snow, light, tex);
    }
    if (w.snow < 0.5f) {
        if (const float flash = Lightning(g_motion.tick, w.storm * w.wet); flash > 0.0f) {
            const float flash_rgb[3] = {225.0f, 232.0f, 255.0f};
            Fill(quads, flash_rgb, 0.45f * flash, 0.35f * flash);
        }
    }
    DrawScreen(quads);
    return sun_out;
}

} // namespace dc::game

namespace dc::render {

// Asked by render/draw3d_visual.cpp for each lit, textured surface it draws (declared there, at the call).
void WeatherWet(std::string_view texture_name, gfx::MeshConstants &constants, const float model[4][4]) {
    dc::game::WetShade(texture_name, constants);
    dc::game::CloudShade(constants, model);
}

} // namespace dc::render

namespace dc::game {

// The town's sun shadows (editloop.cpp, MGEndDrawShadow's alpha): an overcast hides the sun, so they fade with it, as
// the sky's overcast (WeatherSky) thickens; left at full strength they lay hard dark wedges on the grey wet ground.
unsigned char WeatherShadowAlpha(int town, unsigned char alpha) {
    if (!InTown(town)) {
        return alpha;
    }
    const Weather w = Current(town);
    const float   overcast = std::max({w.cloud * (0.8f + 0.2f * w.storm), w.sand * 0.75f, w.fog}); // as WeatherSky's
    return static_cast<unsigned char>(std::lround(alpha * (1.0f - 0.85f * overcast)));
}

} // namespace dc::game
