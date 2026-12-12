// Distant Hills mod: far-off hills and mountains beyond a town's own ring of hills.
//
// A ring of noise terrain, rolling foothills rising to ridged mountains, built once per town around the camera. It
// is drawn right after the game's painted sky (the end of EdDrawSky, editloop3.cpp) and before the town, with no
// depth test, so the town always covers it: it is scenery only, never walked on and never in the way. Its vertices
// sit kVirtual* world units away, but each is drawn on a small sphere around the camera along its own direction, so
// it looks that far off yet never reaches the far plane. It follows the camera across the ground (the way the sky
// does), so it never comes nearer; height stays in the world, so a camera flown high looks down on it.
// Its colour comes from the town's own fog colour (which follows the time of day) and the hour: nearer slopes show
// their grass and rock, the far ranges fade into the haze. The Weather mod draws its overcast after it, so rain and
// snow grey it out with the sky. With the Seasons mod on (patches/with/Seasons) it turns with the season: snow down
// to the foothills in winter, browner grass in autumn. KZ_BACKDROP=0 turns it off.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "editground.hpp"
#include "editloop.hpp"
#include "gfx/gfx.hpp"
#include "mglib.hpp"
#include "render/draw3d.hpp"

namespace dc::render {
int SeasonNow(); // Seasons mod, render/seasons.cpp: called only with that mod on (see SeasonShown)
}

namespace dc::game {

bool WeatherOwnsSky(int town); // Weather mod, render/weather.cpp: called only with that mod on (see WeatherDrawsLand)

namespace {

// The season (0 spring, 1 summer, 2 autumn, 3 winter); -1 without the Seasons mod. patches/with/Seasons, applied
// while that mod is on, makes this return its SeasonNow().
int SeasonShown() {
    return -1;
}

// Whether the Weather mod draws this town's sky; patches/with/Weather makes this ask it. It then draws the land
// itself, after its clouds (BackdropDrawLand): drawn before them, the clouds low on the sky showed through the hills
// as pale patches. The castle stays before them (clouds may pass in front of it).
bool WeatherDrawsLand(int town) {
    (void)town;
    return false;
}

constexpr int   kRows = 64, kSegments = 720; // rings outward, steps around (broad shapes need no more)
constexpr float kNear = 1500.0f, kFar = 30000.0f; // the nearest row hides behind the town's rim, under the far ones
constexpr float kDrawn = 600.0f; // the sphere around the camera it is drawn on (inside the sky dome)
constexpr float kPi = 3.14159265f;

// A town's place in the world, and its castle.
struct Style {
    float base;      // world y of the land at its foot (below the town's rim)
    float map[2];    // where the town is on the world map (kRegions' pixels)
    // Where the Dark Heaven Castle hangs, as the game's world map has it: bearing (degrees, north 0, east 90) and
    // distance. East is +x (the sun rises there) and north -z.
    float castle[2];
    bool  land = true; // false: the castle alone (Queens looks out on its sea of cloud)
};

const Style *StyleOf(int town) {
    static const Style kNorune{-150.0f, {520.0f, 400.0f}, {41.0f, 45000.0f}};
    static const Style kMatataki{-150.0f, {500.0f, 600.0f}, {76.0f, 33000.0f}};
    static const Style kMuska{-150.0f, {440.0f, 750.0f}, {106.0f, 41600.0f}};
    static const Style kQueens{-150.0f, {295.0f, 490.0f}, {69.0f, 63000.0f}, false};
    switch (town) {
        case TOWN_NORUNE: return &kNorune;
        case TOWN_MATATAKI: return &kMatataki;
        case TOWN_MUSKA_LACKA: return &kMuska;
        case TOWN_QUEENS: return &kQueens;
        default: return nullptr; // Yellow Drops is on the moon
    }
}

// What the land is like in one part of the world.
struct Terrain {
    float hills;     // rolling hill height
    float mountains; // peak height (each peak 35-100% of it)
    float spread;    // a peak's foot reaches spread x its height
    float sharp;     // flank shape: over 1 concave (pointed), under 1 rounded
    float mesa;      // tops cut flat at this share of the peak (1: not cut)
    float snow;      // snowline (above it the peaks are white); high: none
    float winter;    // 1: it snows here in winter, 0: never (the desert)
    float grass[3], rock[3];
};

// The world as the game's own world map draws it: each region a soft ellipse on that map (pixels of a 1018 x 1022
// copy, x east, y south), the sea round them. One map pixel is kMapScale world units (Norune to the castle, 344
// pixels, is the castle's 45000).
constexpr float kMapScale = 131.0f;
struct Region {
    float   x, y, rx, ry;
    float   edge; // 1: its peaks stand round its edge (a bowl of ranges), 0: all over it
    Terrain t;
};
const Region kRegions[] = {
    // Norune: green farmland in a bowl of jagged blue-grey ranges, snow on their tops (the early concept art).
    {540.0f, 360.0f, 170.0f, 150.0f, 1.0f, {650.0f, 2600.0f, 2.0f, 1.5f, 1.0f, 1750.0f, 1.0f, {0.40f, 0.55f, 0.32f}, {0.42f, 0.47f, 0.62f}}},
    // Matataki: deep green woods, wooded ranges round them.
    {500.0f, 600.0f, 130.0f, 120.0f, 1.0f, {760.0f, 2000.0f, 2.2f, 1.3f, 1.0f, 9000.0f, 1.0f, {0.20f, 0.36f, 0.20f}, {0.30f, 0.36f, 0.30f}}},
    // Queens' land: dry red-brown uplands, flat-topped.
    {280.0f, 460.0f, 130.0f, 220.0f, 0.0f, {500.0f, 1500.0f, 2.4f, 0.8f, 0.7f, 9000.0f, 1.0f, {0.64f, 0.54f, 0.36f}, {0.68f, 0.44f, 0.32f}}},
    // Muska Lacka: sand.
    {470.0f, 760.0f, 230.0f, 100.0f, 0.0f, {300.0f, 700.0f, 4.0f, 1.2f, 1.0f, 9000.0f, 0.0f, {0.78f, 0.64f, 0.44f}, {0.72f, 0.54f, 0.38f}}},
    // The Dark Heaven Castle's land: barren, jagged dark peaks.
    {760.0f, 720.0f, 140.0f, 180.0f, 0.0f, {600.0f, 3000.0f, 1.8f, 1.9f, 1.0f, 9000.0f, 1.0f, {0.30f, 0.27f, 0.31f}, {0.32f, 0.27f, 0.36f}}},
    // Round the Demon Shaft: pale rock.
    {660.0f, 480.0f, 70.0f, 70.0f, 0.0f, {500.0f, 1400.0f, 2.0f, 1.6f, 1.0f, 9000.0f, 1.0f, {0.55f, 0.55f, 0.50f}, {0.62f, 0.60f, 0.58f}}},
};
constexpr float kWater[3] = {0.22f, 0.36f, 0.50f};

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

// Smooth value noise in 0..1.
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

// Rolling (ridged = false) or sharp-crested (ridged = true) fractal noise in about 0..1.
float Fractal(float x, float y, std::uint32_t seed, bool ridged) {
    float sum = 0.0f, amp = 0.5f, total = 0.0f;
    for (int octave = 0; octave < 5; octave++) {
        float n = Noise(x, y, seed + static_cast<std::uint32_t>(octave) * 1013u);
        if (ridged) {
            n = 1.0f - std::abs(2.0f * n - 1.0f);
            n *= n;
        }
        sum += amp * n;
        total += amp;
        amp *= 0.5f;
        x *= 2.03f;
        y *= 2.03f;
    }
    return sum / total;
}

// The regions' terrain at a point of the world map, blended across their borders; `sea` 0 on land .. 1 out at sea.
Terrain Blend(float mx, float my, float &sea) {
    Terrain t{};
    float   total = 0.0f, most = 0.0f;
    for (const Region &g : kRegions) {
        const float dx = (mx - g.x) / g.rx, dy = (my - g.y) / g.ry;
        const float e2 = dx * dx + dy * dy;
        const float near = std::exp(-2.0f * e2); // 1 at the middle, 0.14 at the edge
        const float w = near * near * near;      // the nearest region rules: borders blend over a short way
        const float bowl = g.edge > 0.0f ? Smooth(0.35f, 0.85f, std::sqrt(e2)) : 1.0f;
        most = std::max(most, near);
        total += w;
        t.hills += w * g.t.hills;
        t.mountains += w * g.t.mountains * bowl;
        t.spread += w * g.t.spread;
        t.sharp += w * g.t.sharp;
        t.mesa += w * g.t.mesa;
        t.snow += w * g.t.snow;
        t.winter += w * g.t.winter;
        for (int c = 0; c < 3; c++) {
            t.grass[c] += w * g.t.grass[c];
            t.rock[c] += w * g.t.rock[c];
        }
    }
    sea = 1.0f - Smooth(0.08f, 0.2f, most);
    if (total < 1e-20f) {
        sea = 1.0f;
        return Terrain{0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 9000.0f, 0.0f, {kWater[0], kWater[1], kWater[2]}, {kWater[0], kWater[1], kWater[2]}};
    }
    t.hills /= total;
    t.mountains /= total;
    t.spread /= total;
    t.sharp /= total;
    t.mesa /= total;
    t.snow /= total;
    t.winter /= total;
    for (int c = 0; c < 3; c++) {
        t.grass[c] /= total;
        t.rock[c] /= total;
    }
    return t;
}

// The peaks round one town, on a grid of kCell squares (x, z from the town): each square may hold a mountain, a
// summit with two lower shoulders, as high as the land there has them.
constexpr float kCell = 3000.0f, kExtent = kFar + 7000.0f;
constexpr int   kCells = static_cast<int>(2.0f * kExtent / kCell) + 1;
struct Peak {
    float x = 0.0f, z = 0.0f, h = 0.0f, reach = 0.0f, sharp = 1.0f, mesa = 1.0f, id = 0.0f;
};
struct World {
    float             mx = 0.0f, my = 0.0f; // the town on the world map
    std::uint32_t     seed = 0;
    std::vector<Peak> peaks; // 3 per square
    Terrain           At(float x, float z, float &sea) const { return Blend(mx + x / kMapScale, my + z / kMapScale, sea); }
};

void MakePeaks(World &w) {
    w.peaks.assign(static_cast<std::size_t>(kCells * kCells * 3), Peak{});
    for (int j = 0; j < kCells; j++) {
        for (int i = 0; i < kCells; i++) {
            const auto cell = static_cast<std::uint32_t>(j * kCells + i);
            auto       rnd = [&](std::uint32_t salt) { return static_cast<float>(Hash(w.seed ^ (cell * 2654435761u) ^ salt) & 0xFFFF) / 65535.0f; };
            if (rnd(0x1u) < 0.3f) {
                continue; // gaps between the mountains
            }
            const float x = -kExtent + (static_cast<float>(i) + 0.2f + 0.6f * rnd(0x2u)) * kCell;
            const float z = -kExtent + (static_cast<float>(j) + 0.2f + 0.6f * rnd(0x3u)) * kCell;
            float         sea = 0.0f;
            const Terrain t = w.At(x, z, sea);
            // None close to the town: its own hills stand there.
            const float ph = t.mountains * (0.35f + 0.65f * rnd(0x4u)) * (1.0f - sea) * Smooth(4500.0f, 8500.0f, std::hypot(x, z));
            if (ph < 60.0f) {
                continue;
            }
            const float turn = 2.0f * kPi * rnd(0x5u);
            for (int k = 0; k < 3; k++) {
                const float side = k == 0 ? 0.0f : (k == 1 ? -1.0f : 1.0f) * (0.3f + 0.25f * rnd(0x6u + k));
                const float off = side * ph * t.spread;
                Peak       &p = w.peaks[cell * 3 + k];
                p.h = k == 0 ? ph : ph * (0.5f + 0.3f * rnd(0x8u + k));
                p.x = x + off * std::cos(turn);
                p.z = z + off * std::sin(turn);
                p.reach = p.h * t.spread * (k == 0 ? 1.0f : 0.6f);
                p.sharp = t.sharp;
                p.mesa = t.mesa;
                p.id = static_cast<float>(cell % 997u) + 0.37f * k;
            }
        }
    }
}

// Height above the foot at a point (x, z from the town). Shapes as a painted backdrop has them, the way the game's
// own sky is painted: rolling hills, and mountains with clean flanks (each point takes the highest of the peaks
// near it, so the valleys between them are sharp). Only broad shapes: fine noise on a far mesh reads as smears.
float Height(const World &w, float x, float z) {
    const float   r = std::hypot(x, z);
    float         sea = 0.0f;
    const Terrain t = w.At(x, z, sea);
    const float   hills = t.hills * Fractal(x / 3600.0f, z / 3600.0f, w.seed, false) * Smooth(2000.0f, 4500.0f, r);
    const int     ci = static_cast<int>((x + kExtent) / kCell), cj = static_cast<int>((z + kExtent) / kCell);
    float         peaks = 0.0f;
    for (int j = std::max(cj - 2, 0); j <= std::min(cj + 2, kCells - 1); j++) {
        for (int i = std::max(ci - 2, 0); i <= std::min(ci + 2, kCells - 1); i++) {
            for (int k = 0; k < 3; k++) {
                const Peak &p = w.peaks[static_cast<std::size_t>((j * kCells + i) * 3 + k)];
                if (p.h <= 0.0f) {
                    continue;
                }
                const float dx = x - p.x, dz = z - p.z;
                const float dl = std::max(std::sqrt(dx * dx + dz * dz), 1.0f);
                if (dl > p.reach * 1.4f) {
                    continue;
                }
                // Spurs: the foot reaches further on some sides than others.
                const float d = dl / (p.reach * (0.6f + 0.8f * Noise(3.0f * dx / dl + 5.0f * p.id, 3.0f * dz / dl, w.seed + 3u)));
                if (d < 1.0f) {
                    peaks = std::max(peaks, std::min(p.h * std::pow(1.0f - d, p.sharp), p.h * p.mesa));
                }
            }
        }
    }
    return (hills + peaks) * (1.0f - sea);
}

// The light of the hour (EdGetClock, 0-24), as the Weather mod lights its clouds: white by day, warm at dawn and
// dusk, dim blue at night.
void HourLight(float out[3]) {
    const float h = EdGetClock();
    const float day = Smooth(4.8f, 7.2f, h) * (1.0f - Smooth(17.2f, 19.6f, h));
    const float glow = std::max(std::exp(-(h - 6.3f) * (h - 6.3f)), std::exp(-(h - 18.4f) * (h - 18.4f)));
    const float night[3] = {0.16f, 0.19f, 0.30f}, warm[3] = {1.0f, 0.70f, 0.50f};
    for (int c = 0; c < 3; c++) {
        out[c] = night[c] + (1.0f - night[c]) * day;
        out[c] += (warm[c] - out[c]) * glow * 0.6f;
    }
}

// One town's ring: where each point is, its own colour by day (before haze) and how hazy it is.
struct Ring {
    int                        town = -1, season = -1;
    std::vector<float>         at;    // x y z per vertex, y in the world
    std::vector<float>         own;   // r g b per vertex, 0-1
    std::vector<float>         haze;  // 0 clear .. 1 all fog colour
    std::vector<float>         sky;   // how much of the haze is the sky's blue rather than the fog's (0..1)
    std::vector<std::uint32_t> index; // the land, far rows first: drawn back to front with no depth test
    std::vector<std::uint32_t> castle_index; // the castle's, from ring.castle (its vertices come last)
    std::vector<std::uint8_t>  alpha; // per vertex, 128 opaque (the clouds about the castle fade out at their edges)
    std::size_t                castle = 0, castle_end = 0; // the castle's vertices (it bobs)
    std::vector<float>         bob;   // per castle vertex: how much of the bob it takes (its clouds lag behind)
};

// The Dark Heaven Castle, far off and high in the sky (after the concept art, higher up; where the world map puts it): a floating island of rock
// under a curtain wall, towers and spires. Flat-shaded triangles, sorted far to near from the town (the camera is
// always at the ring's centre, so that order holds) and drawn before the land.
void AddCastle(Ring &ring, const Style &s, std::vector<std::uint32_t> &index) {
    constexpr float kAbove = 22000.0f; // the same height everywhere: ~26 degrees up from Norune, over its peaks
    const float     bearing = s.castle[0] * kPi / 180.0f, away = s.castle[1];
    const float     cx = away * std::sin(bearing), cz = -away * std::cos(bearing), cy = s.base + kAbove;
    const float     light_dir[3] = {-0.45f, 0.75f, 0.48f};
    struct Tri {
        float p[3][3];
        float rgb[3][3];
        float alpha[3] = {1.0f, 1.0f, 1.0f};
        float key = 0.0f; // squared distance from the town: drawn far first
        bool  cloud = false;
    };
    std::vector<Tri> tris;
    auto tri = [&](const float *a, const float *b, const float *c, const float *rgb) {
        Tri t{};
        for (int k = 0; k < 3; k++) {
            t.p[0][k] = a[k];
            t.p[1][k] = b[k];
            t.p[2][k] = c[k];
        }
        const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        float       n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
        const float l = std::max(std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), 1e-6f);
        // Faces are two-sided: light whichever side faces the town.
        const float to_town = -(n[0] * a[0] + n[1] * (a[1] - s.base) + n[2] * a[2]);
        const float sign = to_town < 0.0f ? -1.0f : 1.0f;
        const float lit = std::max(sign * (n[0] * light_dir[0] + n[1] * light_dir[1] + n[2] * light_dir[2]) / l, 0.0f);
        for (int c = 0; c < 3; c++) {
            t.rgb[0][c] = t.rgb[1][c] = t.rgb[2][c] = rgb[c] * (0.45f + 0.65f * lit);
        }
        const float mx = a[0] + b[0] + c[0], mz = a[2] + b[2] + c[2];
        t.key = (mx * mx + mz * mz) / 9.0f;
        tris.push_back(t);
    };
    // A ring of n points at height y, radius r (jagged by `rough`), around (ox, oz).
    auto circle = [&](float ox, float oz, float y, float r, int n, float rough, std::uint32_t seed, std::vector<float> &out) {
        out.clear();
        for (int i = 0; i <= n; i++) {
            const float a = 2.0f * kPi * static_cast<float>(i % n) / n;
            const float rr = r * (1.0f + rough * (Noise(static_cast<float>(i % n) * 0.7f, y * 0.001f, seed) - 0.5f));
            out.insert(out.end(), {cx + ox + rr * std::cos(a), cy + y, cz + oz + rr * std::sin(a)});
        }
    };
    // Band between two rings (same n), or a cone to a point when `top` has one point.
    auto band = [&](const std::vector<float> &lo, const std::vector<float> &hi, const float *rgb) {
        const int n = static_cast<int>(lo.size() / 3) - 1;
        for (int i = 0; i < n; i++) {
            const float *a = &lo[i * 3], *b = &lo[(i + 1) * 3];
            if (hi.size() == 3) {
                tri(a, b, hi.data(), rgb);
            } else {
                const float *c = &hi[(i + 1) * 3], *d = &hi[i * 3];
                tri(a, b, c, rgb);
                tri(a, c, d, rgb);
            }
        }
    };
    static constexpr float kRock[3] = {0.20f, 0.17f, 0.20f}, kWall[3] = {0.19f, 0.16f, 0.27f}, kRoof[3] = {0.30f, 0.09f, 0.24f};
    std::vector<float> lo, hi, top;
    // The island: a jagged rock cone hanging down to a point, its flat top under the wall.
    const float rock[][2] = {{0.0f, 3200.0f}, {-900.0f, 2700.0f}, {-2200.0f, 1700.0f}, {-3600.0f, 700.0f}};
    for (int k = 0; k + 1 < 4; k++) {
        circle(0, 0, rock[k][0], rock[k][1], 20, 0.55f, 101u + k, hi);
        circle(0, 0, rock[k + 1][0], rock[k + 1][1], 20, 0.55f, 102u + k, lo);
        band(lo, hi, kRock);
    }
    top = {cx, cy - 5200.0f, cz};
    band(lo, top, kRock);
    circle(0, 0, 0, 3200.0f, 20, 0.55f, 101u, lo);
    top = {cx, cy, cz};
    band(lo, top, kRock);
    // Towers: (x, z offset, radius, wall height, spire height). The keep in the middle, the rest round the wall.
    const float towers[][5] = {{0, 0, 600, 3600, 1900},      {-1700, 600, 330, 2000, 1100}, {1600, 700, 360, 2400, 1200},
                               {-900, -1500, 300, 1700, 900}, {1100, -1300, 300, 1900, 1000}, {300, 1900, 280, 1500, 800},
                               {-2300, -300, 240, 1300, 700}, {2300, -200, 250, 1400, 750}};
    for (const auto &t : towers) {
        circle(t[0], t[1], 0, t[2], 8, 0.0f, 0, lo);
        circle(t[0], t[1], t[3], t[2], 8, 0.0f, 0, hi);
        band(lo, hi, kWall);
        circle(t[0], t[1], t[3], t[2] * 1.35f, 8, 0.0f, 0, lo); // the spire overhangs the tower a little
        top = {cx + t[0], cy + t[3] + t[4], cz + t[1]};
        band(lo, top, kRoof);
    }
    // The curtain wall between them.
    circle(0, 0, 0, 2400.0f, 16, 0.12f, 55u, lo);
    circle(0, 0, 800.0f, 2400.0f, 16, 0.12f, 55u, hi);
    band(lo, hi, kWall);
    // Dark storm clouds about it: soft puffs (fans, clear at the edge) facing the town, a broken ring round the
    // island and a shelf under it. The ones on the town's side stay low, so the castle shows over them.
    const float   fl = std::max(std::sqrt(cx * cx + cz * cz), 1.0f), fx = cx / fl, fz = cz / fl; // town to castle
    std::uint32_t lcg = 0xc10d5u + static_cast<std::uint32_t>(s.castle[0]);
    auto          rnd = [&lcg] {
        lcg = lcg * 1664525u + 1013904223u;
        return static_cast<float>(lcg >> 8) / 16777216.0f;
    };
    auto puff = [&](float ox, float oy, float oz, float r) {
        static constexpr float kTop[3] = {0.30f, 0.28f, 0.34f}, kUnder[3] = {0.08f, 0.07f, 0.10f};
        constexpr int          kRim = 14;
        const float            p[3] = {cx + ox, cy + oy, cz + oz};
        const float            key = p[0] * p[0] + p[2] * p[2];
        const std::uint32_t    seed = lcg;
        float                  rim[kRim + 1][3];
        for (int i = 0; i <= kRim; i++) {
            const float a = 2.0f * kPi * static_cast<float>(i % kRim) / kRim;
            const float rr = r * (0.7f + 0.6f * Noise(static_cast<float>(i % kRim) * 0.9f, 0.5f, seed));
            const float u = rr * std::cos(a), v = rr * std::sin(a) * 0.6f; // wider than tall
            rim[i][0] = p[0] + u * fz;
            rim[i][1] = p[1] + v;
            rim[i][2] = p[2] - u * fx;
        }
        for (int i = 0; i < kRim; i++) {
            Tri t{};
            t.cloud = true;
            t.key = key;
            const float *q[3] = {p, rim[i], rim[i + 1]};
            for (int k = 0; k < 3; k++) {
                const float lit = std::clamp((q[k][1] - (p[1] - 0.6f * r)) / (1.2f * r), 0.0f, 1.0f); // light on top
                for (int c = 0; c < 3; c++) {
                    t.p[k][c] = q[k][c];
                    t.rgb[k][c] = kUnder[c] + (kTop[c] - kUnder[c]) * lit;
                }
                t.alpha[k] = k == 0 ? 0.85f : 0.0f;
            }
            tris.push_back(t);
        }
    };
    for (int k = 0; k < 34; k++) {
        const float a = 2.0f * kPi * (static_cast<float>(k) + rnd()) / 34.0f;
        const float d = 3200.0f + 3600.0f * rnd();
        const float ox = d * std::cos(a), oz = d * std::sin(a);
        const bool  front = ox * fx + oz * fz < 0.0f; // on the town's side
        const float side = std::fabs(ox * fz - oz * fx) / d; // 1 straight out to the side, 0 in front or behind
        const float oy = front ? -5600.0f + (2800.0f + 3000.0f * side) * rnd() : -4200.0f + 7600.0f * rnd();
        puff(ox, oy, oz, 1100.0f + 1300.0f * rnd());
    }
    for (int k = 0; k < 10; k++) { // the shelf, wide and low under the point of the rock
        const float a = 2.0f * kPi * rnd(), d = 5000.0f * rnd();
        puff(d * std::cos(a), -5800.0f - 900.0f * rnd(), d * std::sin(a), 2400.0f + 1600.0f * rnd());
    }
    std::sort(tris.begin(), tris.end(), [](const Tri &a, const Tri &b) { return a.key > b.key; });
    ring.alpha.resize(ring.haze.size(), 128);
    ring.sky.resize(ring.haze.size(), 0.0f);
    ring.castle = ring.haze.size();
    for (const Tri &t : tris) {
        for (int k = 0; k < 3; k++) {
            index.push_back(static_cast<std::uint32_t>(ring.haze.size()));
            ring.at.insert(ring.at.end(), {t.p[k][0], t.p[k][1], t.p[k][2]});
            ring.own.insert(ring.own.end(), {t.rgb[k][0], t.rgb[k][1], t.rgb[k][2]});
            ring.haze.push_back(std::min(0.3f * away / 45000.0f, 0.6f)); // dark against the sky, paler further off
            ring.alpha.push_back(static_cast<std::uint8_t>(128.0f * t.alpha[k]));
            ring.sky.push_back(0.6f);
            ring.bob.push_back(t.cloud ? 0.35f : 1.0f);
        }
    }
    ring.castle_end = ring.haze.size();
}

void Build(Ring &ring, int town, int season, const Style &s) {
    ring = Ring{};
    ring.town = town;
    ring.season = season;
    const bool winter = season == 3;
    const auto seed = static_cast<std::uint32_t>(0x5eed + town * 7717);
    World      world;
    world.mx = s.map[0];
    world.my = s.map[1];
    world.seed = seed;
    if (s.land) {
        MakePeaks(world);
    }
    auto       radius = [](int row) { // rows closer together near the foot, where the shapes are biggest on screen
        const float t = static_cast<float>(row) / kRows;
        return kNear + (kFar - kNear) * t * t;
    };
    const float light_dir[3] = {-0.45f, 0.75f, 0.48f}; // fixed, from above and to one side: slopes read as shapes
    for (int row = 0; s.land && row <= kRows; row++) {
        const float r = radius(row);
        for (int seg = 0; seg <= kSegments; seg++) {
            const float a = 2.0f * kPi * static_cast<float>(seg) / kSegments;
            const float x = r * std::cos(a), z = r * std::sin(a);
            float         sea = 0.0f;
            const Terrain t = world.At(x, z, sea);
            const float   h = Height(world, x, z);
            const float e = std::max(40.0f, r * kPi / kSegments); // about the mesh's own step
            const float nx = Height(world, x - e, z) - Height(world, x + e, z);
            const float nz = Height(world, x, z - e) - Height(world, x, z + e);
            const float ny = 2.0f * e;
            const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
            const float lit = (nx * light_dir[0] + ny * light_dir[1] + nz * light_dir[2]) / nl;
            const float slope = 1.0f - ny / nl;
            // Two tones, as a painter would: the side to the light and the side away, a soft edge between.
            const float sun = Smooth(0.1f, 0.9f, lit);
            const float shade = 0.55f + 0.45f * sun;
            const float rocky = Smooth(300.0f, 900.0f, h + 900.0f * slope);
            float       snow = 0.0f;
            { // clean caps, the line wavering a little and bare on the steepest faces
                snow = Smooth(t.snow - 120.0f, t.snow + 120.0f, h + 300.0f * (Noise(x / 2500.0f, z / 2500.0f, seed + 5u) - 0.5f) - 500.0f * Smooth(0.6f, 0.85f, slope));
            }
            if (winter) { // not on the desert
                snow = std::max(snow, 0.9f * Smooth(0.4f, 0.8f, t.winter) * (1.0f - Smooth(0.55f, 0.8f, slope)));
            }
            for (int c = 0; c < 3; c++) {
                static constexpr float kAutumn[3] = {0.52f, 0.42f, 0.24f};
                static constexpr float kSnowLit[3] = {0.97f, 0.97f, 1.0f}, kSnowShade[3] = {0.68f, 0.76f, 0.94f}; // shade on snow goes blue
                const float grass = season == 2 ? t.grass[c] + (kAutumn[c] - t.grass[c]) * 0.5f * t.winter : t.grass[c];
                const float ground = (grass + (t.rock[c] - grass) * rocky) * shade;
                const float white = kSnowShade[c] + (kSnowLit[c] - kSnowShade[c]) * sun;
                const float land = ground + (white - ground) * snow;
                ring.own.push_back(land + (kWater[c] - land) * Smooth(0.3f, 0.7f, sea));
            }
            ring.at.insert(ring.at.end(), {x, s.base + h, z});
            // Aerial haze: the land dissolves into pale blue mist with distance, as painted distance does; the peaks
            // stand clearer than their feet.
            const float far = 1.0f - std::exp(-std::max(r - 1500.0f, 0.0f) / 5500.0f);
            ring.haze.push_back((0.1f + 0.75f * far) * (1.0f - 0.4f * Smooth(500.0f, 2500.0f, h)));
            ring.sky.push_back(0.9f * std::max(Smooth(200.0f, 2000.0f, h), Smooth(1500.0f, 5000.0f, r)));
        }
    }
    for (int row = kRows - 1; s.land && row >= 0; row--) {
        for (int seg = 0; seg < kSegments; seg++) {
            const auto in0 = static_cast<std::uint32_t>(row * (kSegments + 1) + seg), in1 = in0 + 1;
            const auto out0 = in0 + kSegments + 1, out1 = out0 + 1;
            ring.index.insert(ring.index.end(), {out0, out1, in1, out0, in1, in0});
        }
    }
    if (s.land) {
        // Flat land under the camera out to the first row: a Georama camera high above the town otherwise looks
        // past the town's square edges into empty sky.
        const auto centre = static_cast<std::uint32_t>(ring.haze.size());
        ring.at.insert(ring.at.end(), {0.0f, s.base, 0.0f});
        float         sea = 0.0f;
        const Terrain t = world.At(0.0f, 0.0f, sea);
        ring.own.insert(ring.own.end(), {t.grass[0], t.grass[1], t.grass[2]});
        ring.haze.push_back(0.45f);
        ring.sky.push_back(0.0f);
        for (int seg = 0; seg < kSegments; seg++) {
            const auto e0 = static_cast<std::uint32_t>(seg);
            ring.index.insert(ring.index.end(), {centre, e0, e0 + 1});
        }
    }
    AddCastle(ring, s, ring.castle_index);
    for (auto &k : ring.castle_index) {
        k -= static_cast<std::uint32_t>(ring.castle);
    }
}

std::uint8_t Byte(float v) {
    return static_cast<std::uint8_t>(std::clamp(v, 0.0f, 255.0f));
}

} // namespace

namespace {

Ring *Ready(int town) {
    static const bool off = [] {
        const char *v = std::getenv("KZ_BACKDROP");
        return v != nullptr && v[0] == '0';
    }();
    const Style *style = StyleOf(town);
    if (off || style == nullptr) {
        return nullptr;
    }
    static Ring ring;
    if (const int season = SeasonShown(); ring.town != town || ring.season != season) {
        Build(ring, town, season, *style);
    }
    return &ring;
}

int g_frame = 0; // counts BackdropDraw calls: the castle's slow bob

// Draws vertices [first, last) of the ring with `index` (counted from first). `veil` (r g b 0-255, a 0-1), if given,
// lays a colour over them: the Weather mod's overcast.
void DrawPart(const Ring &ring, std::size_t first, std::size_t last, const std::vector<std::uint32_t> &index, const float *veil) {
    if (index.empty()) {
        return;
    }
    const RenderInfo &info = mgRenderInfo;
    const float       cam[3] = {info.position[0], info.position[1], info.position[2]};
    const float       fog[3] = {static_cast<float>(info.fog_red), static_cast<float>(info.fog_green), static_cast<float>(info.fog_blue)};
    float             light[3];
    HourLight(light);
    const float drift = 250.0f * std::sin(static_cast<float>(g_frame) * 0.004f);

    static std::vector<gfx::Vertex3D> v;
    v.resize(last - first);
    for (size_t k = first; k < last; k++) {
        // The point's direction from the camera, ground-following (x, z relative to the camera already).
        const float bob = k >= ring.castle && k < ring.castle_end ? ring.bob[k - ring.castle] * drift : 0.0f; // it drifts
        const float d[3] = {ring.at[k * 3], ring.at[k * 3 + 1] + bob - cam[1], ring.at[k * 3 + 2]};
        const float scale = kDrawn / std::max(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]), 1.0f);
        gfx::Vertex3D &x = v[k - first];
        for (int c = 0; c < 3; c++) {
            x.position[c] = cam[c] + d[c] * scale;
            x.normal[c] = c == 1 ? 1.0f : 0.0f;
            static constexpr float kSkyHaze[3] = {0.66f, 0.76f, 0.92f}; // the painted sky's pale blue near the horizon
            const float h = ring.haze[k], b = ring.sky[k];
            const float air = fog[c] + (255.0f * kSkyHaze[c] * light[c] - fog[c]) * b;
            float       rgb = 255.0f * ring.own[k * 3 + c] * light[c] * (1.0f - h) + air * h;
            if (veil != nullptr) {
                rgb += (veil[c] - rgb) * veil[3];
            }
            x.color[c] = Byte(rgb);
        }
        x.uv[0] = x.uv[1] = 0.0f;
        x.color[3] = ring.alpha[k];
    }

    const float        model[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    gfx::MeshConstants constants{};
    gfx::MeshTransform transform{};
    render::Draw3DSceneConstants(constants, info, model, &transform);
    constants.flags = gfx::kMeshVertexColor;
    for (int d = 0; d < 4; d++) {
        constants.diffuse[d] = constants.ambient_material[d] = 1.0f;
    }
    gfx::DrawState state = render::Draw3DState(info, false);
    state.blend = true;
    state.alpha.a = 0; // (Cs - Cd) * As + Cd: the vertex alpha, 128 opaque
    state.alpha.b = 1;
    state.alpha.c = 0;
    state.alpha.d = 1;
    state.depth_test = gfx::DepthTest::Always;
    state.depth_write = false;
    state.alpha_test = false;
    state.cull = gfx::CullMode::None;
    gfx::TextureBinding binding{};
    binding.texture = gfx::kNullTexture;
    gfx::DrawMeshImmediate(v, index, constants, binding, state, &transform);
}

} // namespace

// The end of EdDrawSky (editloop3.cpp): the castle, and the land unless the Weather mod draws it after its clouds.
void BackdropDraw(int town) {
    Ring *ring = Ready(town);
    if (ring == nullptr) {
        return;
    }
    g_frame++;
    DrawPart(*ring, ring->castle, ring->castle_end, ring->castle_index, nullptr);
    if (!WeatherDrawsLand(town)) {
        DrawPart(*ring, 0, ring->castle, ring->index, nullptr);
    }
}

// The Weather mod's sky, after its clouds (patches/with/Weather): the land, under its overcast.
void BackdropDrawLand(int town, const float *veil) {
    if (Ring *ring = Ready(town); ring != nullptr) {
        DrawPart(*ring, 0, ring->castle, ring->index, veil);
    }
}

} // namespace dc::game
