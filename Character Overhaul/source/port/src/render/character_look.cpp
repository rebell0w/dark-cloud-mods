// Character Overhaul mod: the six playable characters drawn from fine meshes with real materials.
//
// The game still owns every character: it poses the bones, bends the skin and swings the cloth, over about 2,000 points
// a figure. A fine mesh (data/characters/<who>.dcm, made in Blender from the game's own model) is stored as weights on
// those points, so it is the same body in every pose, from every file the game keeps a copy of him in, whatever moves
// it: motions, cloth, other mods. Nothing here is read back by the game: hits, speeds, saves and co-op see no change.
//
// KZ_CHARACTERS=0 turns it off, KZ_CHARACTERS_LOG=1 says what was found and what it costs, KZ_CHARACTERS_LOD=0..2 holds
// one level, KZ_CHARACTERS_FACE="blink brow mouth" holds a face, KZ_CHARACTERS_WET=0..1 holds how wet they are.

#include "render/character_look.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <xmmintrin.h>

#include "game/dun/gameloop.hpp"
#include "game/editloop.hpp"
#include "game/main.hpp"
#include "game/mainselect.hpp"
#include "game/userstatus.hpp"
#include "platform/config.hpp"
#include "platform/paths.hpp"
#include "platform/vfs.hpp"
#include "renderinfo.hpp"
#include "texture.hpp"

namespace dc::render {

using dc::game::RenderInfo;
using dc::platform::ConfigGet;

namespace {

constexpr const char *kWho[] = {"toan", "xiao", "goro", "ruby", "ungaga", "osmond"};
constexpr int         kLevels = 2;

struct Vertex {
    std::uint32_t base;
    float         offset[3], normal[3], uv[2], occlusion, breathe, sway;
};
static_assert(sizeof(Vertex) == 48, "dcm.py VERTEX");

struct Run {
    std::string   material;
    std::uint32_t first, count;
};

struct Level {
    std::vector<std::uint32_t> start;     // each fine point's first weight
    std::vector<std::uint16_t> control;   // weights: which of the game's points
    std::vector<float>         weight;    // and how much
    std::vector<std::uint32_t> triangles; // of the fine points, for their normals
    std::vector<std::uint32_t> across;    // each fine point's neighbour its tangent runs to
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    std::vector<Run>           runs;
    bool                       moves = false; // some of it breathes or trails
};

struct Part {
    std::string                       name;
    int                               who = 0;
    std::vector<std::array<float, 3>> controls;
    float                             low[3], high[3];
    std::array<Level, kLevels>        levels;
};

using Clock = std::chrono::steady_clock;

struct State {
    float             time = 0.0f, step = 0.0f; // seconds
    std::uint32_t     frame = 1;
    Clock::time_point last = Clock::now();
    double            posing = 0.0; // ms since the last log line
    int               posed = 0, frames = 0;
    std::uint32_t     loaded = 0; // the frame the last picture went to the graphics card
    float             wet = 0.0f;                   // how soaked they are, 0..1
    std::array<int, 6>   life{-1, -1, -1, -1, -1, -1}; // last frame's, to see a blow land
    std::array<float, 6> hurt{};                    // seconds of wincing left
} g_state;

// The rain they stand in, 0..1 (the Weather mod's, patches/with/Weather).
float Rain() { return 0.0f; }

// Once a frame: wet through in some ten seconds, dry again in three quarters of a minute.
void Soak() {
    static const float held = [] {
        const char *text = std::getenv("KZ_CHARACTERS_WET");
        return text != nullptr ? static_cast<float>(std::atof(text)) : -1.0f;
    }();
    const float rain = held >= 0.0f ? held : Rain();
    g_state.wet = held >= 0.0f ? held : std::clamp(rain, g_state.wet - g_state.step / 45.0f, g_state.wet + g_state.step / 10.0f);
}

// What happens to them shows: a blow in a dungeon makes them wince, little life left wears them out. Their life is only read.
void Feel() {
    const bool dungeon = dc::game::mode == dc::game::GAME_MODE_DUNGEON && dc::game::UserStatus != nullptr;
    for (int who = 0; who < 6; who++) {
        const int life = dungeon ? dc::game::UserStatus->hp[who] : -1;
        g_state.hurt[who] = life >= 0 && life < g_state.life[who] ? 0.55f : std::max(0.0f, g_state.hurt[who] - g_state.step);
        g_state.life[who] = life;
    }
}

void Face(int who, float &blink, float &brow, float &mouth) {
    if (g_state.life[who] < 0) {
        return;
    }
    if (const float pain = std::min(1.0f, g_state.hurt[who] * 4.0f); pain > 0.0f) {
        blink = std::max(blink, 0.85f * pain);
        brow = -pain;
        mouth = -0.8f * pain;
    } else if (g_state.life[who] * 4 < dc::game::UserStatus->max_hp[who]) {
        brow = 0.7f;
        mouth = -0.6f;
        blink = std::max(blink, 0.22f); // heavy lids
    }
}

// Where they look: straight on for the most part, now and then a quick glance, with the small starts eyes never stop making.
std::array<float, 2> Gaze(int who) {
    auto        roll = [&](float n) { return std::fmod(std::fabs(std::sin(n * 78.233f + static_cast<float>(who) * 12.9898f) * 43758.547f), 1.0f); };
    auto        at = [&](float beat) { // the picture's units: an eye is about 0.2 wide
        const float far = roll(beat) > 0.66f ? 0.020f : 0.005f;
        return std::array<float, 2>{(roll(beat + 0.37f) - 0.5f) * 2.0f * far, (roll(beat + 0.71f) - 0.5f) * far};
    };
    const float t = g_state.time * 0.8f + static_cast<float>(who) * 3.3f, beat = std::floor(t);
    const float x = std::clamp((t - beat) / 0.06f, 0.0f, 1.0f), s = x * x * (3.0f - 2.0f * x);
    const auto  from = at(beat - 1.0f), to = at(beat);
    return {from[0] + (to[0] - from[0]) * s, from[1] + (to[1] - from[1]) * s};
}

bool Log() {
    static const bool on = std::getenv("KZ_CHARACTERS_LOG") != nullptr;
    return on;
}

struct Slow { // says in the log what took long enough to be felt
    const char       *what;
    Clock::time_point begun = Clock::now();
    explicit Slow(const char *name) : what(name) {}
    ~Slow() {
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - begun).count();
        if (Log() && ms > 4.0) {
            std::fprintf(stderr, "characters: %s took %.1f ms\n", what, ms);
        }
    }
};

bool Off() {
    static const bool off = [] {
        const char *text = std::getenv("KZ_CHARACTERS");
        return text != nullptr && std::strcmp(text, "0") == 0;
    }();
    return off;
}

bool ReadFile(const std::string &name, std::vector<std::uint8_t> &bytes) {
    auto mount = vfs::Base();
    if (!mount) {
        mount = vfs::OpenDirectory(PathsDataRoot());
    }
    return vfs::Read(vfs::Find(mount, "characters/" + name), bytes, std::size_t{1} << 28);
}

// Takes values out of a file's bytes; `good` goes false at the first that is not there.
struct Reader {
    const std::vector<std::uint8_t> &bytes;
    std::size_t                      at = 0;
    bool                             good = true;

    template <class T> void Take(std::vector<T> &out, std::size_t count) {
        if (!good || count > (bytes.size() - at) / sizeof(T)) {
            good = false;
            return;
        }
        out.resize(count);
        std::memcpy(out.data(), bytes.data() + at, count * sizeof(T));
        at += count * sizeof(T);
    }
    std::uint32_t Number() {
        std::vector<std::uint32_t> one;
        Take(one, 1);
        return good ? one[0] : 0;
    }
    std::string Text(std::size_t size) {
        std::vector<char> text;
        Take(text, size);
        return good ? std::string(text.data(), strnlen(text.data(), size)) : std::string();
    }
};

bool ReadLevel(Reader &in, std::size_t controls, Level &level) {
    const std::uint32_t points = in.Number(), weights = in.Number(), triangles = in.Number(), vertices = in.Number(), indices = in.Number(),
                        runs = in.Number();
    in.Take(level.start, std::size_t{points} + 1);
    in.Take(level.control, weights);
    if (weights % 2 != 0) {
        std::vector<std::uint16_t> pad;
        in.Take(pad, 1);
    }
    in.Take(level.weight, weights);
    in.Take(level.triangles, std::size_t{triangles} * 3);
    in.Take(level.across, points);
    in.Take(level.vertices, vertices);
    in.Take(level.indices, indices);
    for (std::uint32_t r = 0; r < runs && in.good; r++) {
        Run run;
        run.material = in.Text(16);
        run.first = in.Number();
        run.count = in.Number();
        in.good = in.good && std::size_t{run.first} + run.count <= indices;
        level.runs.push_back(std::move(run));
    }
    // Every index in its range, so posing needs no checks.
    auto below = [](const auto &list, std::size_t end) { return std::ranges::all_of(list, [&](auto v) { return v < end; }); };
    if (!in.good || !below(level.control, controls) || !below(level.triangles, points) || !below(level.across, points) ||
        !below(level.indices, vertices) || !std::ranges::is_sorted(level.start) || level.start.back() != weights ||
        !std::ranges::all_of(level.vertices, [&](const Vertex &v) { return v.base < points; })) {
        return false;
    }
    level.moves = std::ranges::any_of(level.vertices, [](const Vertex &v) { return v.breathe != 0.0f || v.sway != 0.0f; });
    return true;
}

const std::vector<Part> &Parts() {
    static const std::vector<Part> parts = [] {
        std::vector<Part> all;
        for (int who = 0; who < 6 && !Off(); who++) {
            const std::string         name = std::string(kWho[who]) + ".dcm";
            std::vector<std::uint8_t> bytes;
            if (!ReadFile(name, bytes)) {
                continue;
            }
            Reader            in{bytes};
            std::vector<Part> mine;
            in.good = in.Text(4) == "DCM1";
            for (std::uint32_t k = 0, count = in.Number(); k < count && in.good; k++) {
                Part part;
                part.name = in.Text(32);
                part.who = who;
                const std::uint32_t controls = in.Number(), levels = in.Number();
                in.Take(part.controls, controls);
                in.good = in.good && controls > 0 && levels == kLevels;
                for (int l = 0; l < kLevels && in.good; l++) {
                    in.good = ReadLevel(in, controls, part.levels[l]);
                }
                if (in.good) {
                    for (int a = 0; a < 3; a++) {
                        part.low[a] = 1e30f;
                        part.high[a] = -1e30f;
                        for (const auto &p : part.controls) {
                            part.low[a] = std::min(part.low[a], p[a]);
                            part.high[a] = std::max(part.high[a], p[a]);
                        }
                    }
                    mine.push_back(std::move(part));
                }
            }
            if (!in.good) {
                std::fprintf(stderr, "characters: %s is damaged; %s keeps the game's model\n", name.c_str(), kWho[who]);
                continue;
            }
            std::ranges::move(mine, std::back_inserter(all));
        }
        if (Log()) {
            std::fprintf(stderr, "characters: %zu parts read\n", all.size());
        }
        return all;
    }();
    return parts;
}

// Each of the part's points among the model's, or empty when one is missing: then it is another mesh.
std::vector<int> Match(const Part &part, const float (*points)[4], int count) {
    const float reach = 0.006f;
    auto        cell = [&](float v) { return static_cast<std::int64_t>(std::floor(v / (2.0f * reach))); };
    auto        key = [](std::int64_t x, std::int64_t y, std::int64_t z) { return (x * 73856093) ^ (y * 19349663) ^ (z * 83492791); };
    std::unordered_multimap<std::int64_t, int> grid;
    for (int i = 0; i < count; i++) {
        grid.emplace(key(cell(points[i][0]), cell(points[i][1]), cell(points[i][2])), i);
    }
    std::vector<int> map;
    map.reserve(part.controls.size());
    for (const auto &c : part.controls) {
        int   best = -1;
        float nearest = reach * reach;
        for (int n = 0; n < 8; n++) { // the cells within reach of it
            auto side = [&](int a) {
                const float at = c[a] / (2.0f * reach);
                return cell(c[a]) + ((n >> a) & 1 ? (at - std::floor(at) < 0.5f ? -1 : 1) : 0);
            };
            const auto [from, to] = grid.equal_range(key(side(0), side(1), side(2)));
            for (auto it = from; it != to; ++it) {
                const float *p = points[it->second];
                const float  d = (p[0] - c[0]) * (p[0] - c[0]) + (p[1] - c[1]) * (p[1] - c[1]) + (p[2] - c[2]) * (p[2] - c[2]);
                if (d < nearest) {
                    nearest = d;
                    best = it->second;
                }
            }
        }
        if (best < 0) {
            return {};
        }
        map.push_back(best);
    }
    return map;
}

int Detail() { return std::clamp(ConfigGet().character_detail, 0, 3); }

// Maps, by the game's texture name: data/characters/<texture>_m.bct: material (roughness, metal, -, skin), and for a face
// _c, _f, _s.bct: its painted picture, its zones and its closed eyes. The rest wears the game's own pictures.
enum Map { kMaterial, kColour, kFace, kShut, kMaps };

struct Picture {
    std::uint32_t             width = 0, height = 0, mips = 0;
    std::vector<std::uint8_t> bytes;
};

struct Maps {
    std::array<gfx::TextureHandle, kMaps>                    handle{};
    std::array<std::future<std::unique_ptr<Picture>>, kMaps> coming;
    int                                                      detail = -1;
    bool                                                     ready = false; // every picture there is has come once
};
std::unordered_map<std::string, Maps> g_maps;

std::size_t BlockBytes(std::uint32_t width, std::uint32_t height) { return std::size_t{(width + 3) / 4} * ((height + 3) / 4) * 16; }

std::unique_ptr<Picture> LoadPicture(const std::string &name, int skip) {
    std::vector<std::uint8_t> bytes;
    if (!ReadFile(name, bytes) || bytes.size() < 20 || std::memcmp(bytes.data(), "BCT1", 4) != 0) {
        return nullptr;
    }
    std::uint32_t head[4];
    std::memcpy(head, bytes.data() + 4, sizeof(head));
    std::uint32_t width = head[0], height = head[1], mips = head[2];
    std::size_t   at = 20;
    const bool    sane = width > 0 && height > 0 && width <= 8192 && height <= 8192 && mips > 0 && mips <= 14;
    while (sane && skip-- > 0 && mips > 1 && std::max(width, height) > 256) {
        at += BlockBytes(width, height);
        width = std::max(width / 2, 1u);
        height = std::max(height / 2, 1u);
        mips--;
    }
    std::size_t need = at;
    for (std::uint32_t m = 0; sane && m < mips; m++) {
        need += BlockBytes(std::max(width >> m, 1u), std::max(height >> m, 1u));
    }
    if (!sane || need != bytes.size()) {
        std::fprintf(stderr, "characters: %s is damaged\n", name.c_str());
        return nullptr;
    }
    auto picture = std::make_unique<Picture>();
    *picture = {width, height, mips, std::vector<std::uint8_t>(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.end())};
    return picture;
}

const Maps *MapsOf(std::string_view texture) {
    if (!gfx::FigureMapsSupported()) {
        return nullptr;
    }
    Maps      &maps = g_maps[std::string(texture)];
    const bool loading = std::ranges::any_of(maps.coming, [](const auto &c) { return c.valid(); });
    if (const int detail = Detail(); maps.detail != detail && !loading) { // first asked for, or the detail setting changed
        maps.detail = detail;
        constexpr const char *kEnd[kMaps] = {"_m.bct", "_c.bct", "_f.bct", "_s.bct"};
        for (int m = 0; m < kMaps; m++) {
            maps.coming[m] = std::async(std::launch::async, LoadPicture, std::string(texture) + kEnd[m], detail >= 2 ? 0 : 2 - detail);
        }
    }
    for (int m = 0; m < kMaps; m++) {
        if (!maps.coming[m].valid() || maps.coming[m].wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            continue;
        }
        if (g_state.loaded == g_state.frame) {
            break; // one picture a frame, so a character coming in costs no hitch
        }
        const std::unique_ptr<Picture> picture = maps.coming[m].get();
        if (!picture) {
            continue;
        }
        g_state.loaded = g_state.frame;
        const Slow slow("a picture");
        if (maps.handle[m] != gfx::kNullTexture) {
            gfx::DestroyTexture(maps.handle[m]);
        }
        gfx::TextureDesc desc;
        desc.width = picture->width;
        desc.height = picture->height;
        desc.mip_levels = picture->mips;
        desc.format = gfx::TextureFormat::Bc7;
        maps.handle[m] = gfx::CreateTexture(desc);
        std::size_t at = 0;
        for (std::uint32_t mip = 0; mip < picture->mips; mip++) {
            const std::uint32_t w = std::max(picture->width >> mip, 1u), h = std::max(picture->height >> mip, 1u);
            gfx::UpdateTexture(maps.handle[m], mip, 0, 0, w, h, picture->bytes.data() + at);
            at += BlockBytes(w, h);
        }
        break;
    }
    maps.ready |= maps.handle[kMaterial] != gfx::kNullTexture && std::ranges::none_of(maps.coming, [](const auto &c) { return c.valid(); });
    return maps.ready ? &maps : nullptr;
}

} // namespace

struct CharacterLook {
    const Part                       *part = nullptr;
    std::vector<int>                  map;      // each of the part's points in the model
    std::vector<__m128>               controls; // and where it is now
    std::array<Draw3DVisual, kLevels> levels;
    std::array<bool, kLevels>         stale{true, true};
    int                               level = 0;
    std::uint32_t                     posed_frame = 0;
    float                             anchor[3]{}, trail[3]{}, speed[3]{};
    bool                              anchored = false;
    __m128                            drag = _mm_setzero_ps(); // the trail in the node's space, as last drawn
    std::atomic<int>                  job = 0;                 // Crew's
    int                               job_level = 0;
    float                             job_breath = 0.0f;

    CharacterLook() = default;
    CharacterLook(const CharacterLook &) = delete;
    CharacterLook &operator=(const CharacterLook &) = delete;
    ~CharacterLook(); // below Crew
};

namespace {

float Dot(__m128 a, __m128 b) {
    const __m128 s = _mm_mul_ps(a, b);
    return _mm_cvtss_f32(s) + _mm_cvtss_f32(_mm_shuffle_ps(s, s, 1)) + _mm_cvtss_f32(_mm_shuffle_ps(s, s, 2));
}

__m128 Unit(__m128 v) {
    const float d = Dot(v, v);
    return d > 1e-20f ? _mm_mul_ps(v, _mm_set1_ps(1.0f / std::sqrt(d))) : v;
}

__m128 Cross(__m128 a, __m128 b) {
    const __m128 a1 = _mm_shuffle_ps(a, a, _MM_SHUFFLE(3, 0, 2, 1)), b1 = _mm_shuffle_ps(b, b, _MM_SHUFFLE(3, 0, 2, 1));
    const __m128 c = _mm_sub_ps(_mm_mul_ps(a, b1), _mm_mul_ps(a1, b));
    return _mm_shuffle_ps(c, c, _MM_SHUFFLE(3, 0, 2, 1));
}

// The fine mesh from where the game's points are now: fine points, their normals and tangents, then every vertex in
// its point's frame. `breath` pushes along the normal, `trail` (the node's space) drags what hangs.
void Pose(const Level &level, const std::vector<__m128> &controls, float breath, __m128 trail, std::vector<gfx::Vertex3D> &out) {
    static thread_local std::vector<__m128> points, normals, tangents; // kept for their memory
    const std::size_t                       count = level.across.size();
    points.resize(count);
    normals.assign(count, _mm_setzero_ps());
    tangents.resize(count);
    for (std::size_t i = 0; i < count; i++) {
        __m128 p = _mm_setzero_ps();
        for (std::uint32_t k = level.start[i], end = level.start[i + 1]; k < end; k++) {
            p = _mm_add_ps(p, _mm_mul_ps(controls[level.control[k]], _mm_set1_ps(level.weight[k])));
        }
        points[i] = p;
    }
    for (std::size_t t = 0; t + 2 < level.triangles.size(); t += 3) {
        const std::uint32_t a = level.triangles[t], b = level.triangles[t + 1], c = level.triangles[t + 2];
        const __m128        n = Cross(_mm_sub_ps(points[b], points[a]), _mm_sub_ps(points[c], points[a]));
        normals[a] = _mm_add_ps(normals[a], n);
        normals[b] = _mm_add_ps(normals[b], n);
        normals[c] = _mm_add_ps(normals[c], n);
    }
    for (std::size_t i = 0; i < count; i++) {
        normals[i] = Unit(normals[i]);
        const __m128 e = _mm_sub_ps(points[level.across[i]], points[i]);
        tangents[i] = Unit(_mm_sub_ps(e, _mm_mul_ps(normals[i], _mm_set1_ps(Dot(e, normals[i])))));
    }
    const __m128 lift = _mm_set1_ps(breath);
    for (std::size_t v = 0; v < level.vertices.size(); v++) {
        const Vertex &vertex = level.vertices[v];
        const __m128  n = normals[vertex.base], t = tangents[vertex.base], b = Cross(n, t);
        auto          turn = [&](const float *f) {
            return _mm_add_ps(_mm_add_ps(_mm_mul_ps(t, _mm_set1_ps(f[0])), _mm_mul_ps(b, _mm_set1_ps(f[1]))), _mm_mul_ps(n, _mm_set1_ps(f[2])));
        };
        const __m128 normal = turn(vertex.normal);
        __m128       p = _mm_add_ps(points[vertex.base], turn(vertex.offset));
        p = _mm_add_ps(p, _mm_mul_ps(normal, _mm_mul_ps(lift, _mm_set1_ps(vertex.breathe))));
        p = _mm_add_ps(p, _mm_mul_ps(trail, _mm_set1_ps(vertex.sway)));
        alignas(16) float at[4], facing[4];
        _mm_store_ps(at, p);
        _mm_store_ps(facing, normal);
        std::memcpy(out[v].position, at, sizeof(out[v].position));
        std::memcpy(out[v].normal, facing, sizeof(out[v].normal));
    }
}

// Two threads that pose what the game has just moved, while the game goes on. The draw takes what is done, and poses
// itself what nobody has begun. A look is only touched by one of them at a time: from Order to Take it is the crew's.
class Crew {
public:
    static Crew &Get() {
        static Crew &crew = *new Crew; // never taken down: its threads end with the program
        return crew;
    }
    void Order(CharacterLook &look) {
        {
            const std::lock_guard lock(mutex_);
            look.job = kWaiting;
            queue_.push_back(&look);
        }
        wake_.notify_one();
    }
    /** The look is the caller's again; true when it has been posed for its job_level. */
    bool Take(CharacterLook &look) {
        if (look.job == kNone) {
            return false;
        }
        {
            const std::lock_guard lock(mutex_);
            if (look.job == kWaiting) {
                std::erase(queue_, &look);
                look.job = kNone;
                return false;
            }
        }
        look.job.wait(kBegun);
        look.job = kNone;
        return true;
    }

private:
    enum { kNone, kWaiting, kBegun, kDone };
    Crew() {
        for (int i = 0; i < 2; i++) {
            std::thread([this] { Work(); }).detach();
        }
    }
    [[noreturn]] void Work() {
        for (;;) {
            CharacterLook *look = nullptr;
            {
                std::unique_lock lock(mutex_);
                wake_.wait(lock, [&] { return !queue_.empty(); });
                look = queue_.front();
                queue_.pop_front();
                look->job = kBegun;
            }
            Pose(look->part->levels[look->job_level], look->controls, look->job_breath, look->drag, look->levels[look->job_level].vertices);
            look->job = kDone;
            look->job.notify_all();
        }
    }
    std::mutex                  mutex_;
    std::condition_variable     wake_;
    std::deque<CharacterLook *> queue_;
};

float Breath(const CharacterLook &look, const Level &level) { // 17 a minute
    return level.moves && ConfigGet().character_motion ? 0.5f + 0.5f * std::sin((g_state.time + static_cast<float>(look.part->who) * 1.37f) * 1.75f) : 0.0f;
}

// How far what hangs lags behind its node, in the node's own space: a damped spring after the world movement, and a
// little wind of its own.
__m128 Trail(CharacterLook &look, const float model[4][4]) {
    const float dt = g_state.step;
    float       moved = 0.0f;
    for (int a = 0; a < 3; a++) {
        moved += std::fabs(model[3][a] - look.anchor[a]);
    }
    const bool follow = look.anchored && moved < 12.0f; // not its first frame, not a warp
    for (int a = 0; a < 3; a++) {
        look.trail[a] -= follow ? model[3][a] - look.anchor[a] : 0.0f;
        look.anchor[a] = model[3][a];
        look.speed[a] += (-look.trail[a] * 260.0f - look.speed[a] * 22.0f) * dt;
        look.trail[a] = std::clamp(look.trail[a] + look.speed[a] * dt, -1.2f, 1.2f);
    }
    look.anchored = true;
    const float t = g_state.time;
    const float wind = 0.10f * (std::sin(t * 1.7f) + 0.6f * std::sin(t * 2.9f + 1.3f));
    const float world[3] = {look.trail[0] + wind, look.trail[1] * 0.5f, look.trail[2] + wind * 0.6f};
    float       local[3];
    for (int a = 0; a < 3; a++) {
        const float size = model[a][0] * model[a][0] + model[a][1] * model[a][1] + model[a][2] * model[a][2];
        local[a] = size > 1e-8f ? (model[a][0] * world[0] + model[a][1] * world[1] + model[a][2] * world[2]) / size : 0.0f;
    }
    return _mm_setr_ps(local[0], local[1], local[2], 0.0f);
}

void Build(CharacterLook &look, int l, const CharacterStripOf &strip_of) {
    const Slow    slow("a mesh");
    const Level  &level = look.part->levels[l];
    Draw3DVisual &visual = look.levels[l];
    visual.vertices.assign(level.vertices.size(), {});
    for (std::size_t v = 0; v < level.vertices.size(); v++) {
        visual.vertices[v].color[0] = static_cast<std::uint8_t>(std::lround(std::clamp(level.vertices[v].occlusion, 0.0f, 1.0f) * 255.0f));
        visual.vertices[v].color[1] = visual.vertices[v].color[2] = visual.vertices[v].color[3] = 0x80;
    }
    for (const Run &run : level.runs) {
        CharacterStrip strip = strip_of(run.material);
        strip.strip.first_index = run.first;
        strip.strip.index_count = run.count;
        if (strip.strip.texture_name.empty()) {
            strip.strip.texture_name = run.material;
        }
        for (std::uint32_t i = run.first; i < run.first + run.count; i++) { // a vertex belongs to one run (bl_build.py)
            const std::uint32_t v = level.indices[i];
            visual.vertices[v].uv[0] = level.vertices[v].uv[0] * strip.su;
            visual.vertices[v].uv[1] = level.vertices[v].uv[1] * strip.sv;
        }
        visual.strips.push_back(std::move(strip.strip));
    }
    Pose(level, look.controls, 0.0f, _mm_setzero_ps(), visual.vertices);
    visual.mesh = gfx::CreateMesh(visual.vertices, level.indices);
    visual.look = &look;
}

} // namespace

std::shared_ptr<CharacterLook> CharacterLookMatch(const float (*points)[4], int count, const CharacterStripOf &strip_of) {
    if (count <= 0 || Parts().empty()) {
        return nullptr;
    }
    float low[3] = {1e30f, 1e30f, 1e30f}, high[3] = {-1e30f, -1e30f, -1e30f};
    for (int i = 0; i < count; i++) {
        for (int a = 0; a < 3; a++) {
            low[a] = std::min(low[a], points[i][a]);
            high[a] = std::max(high[a], points[i][a]);
        }
    }
    for (const Part &part : Parts()) {
        bool fits = static_cast<std::size_t>(count) >= part.controls.size();
        for (int a = 0; a < 3 && fits; a++) {
            fits = std::fabs(part.low[a] - low[a]) < 0.02f && std::fabs(part.high[a] - high[a]) < 0.02f;
        }
        std::vector<int> map = fits ? Match(part, points, count) : std::vector<int>();
        if (map.empty()) {
            continue;
        }
        auto look = std::make_shared<CharacterLook>();
        look->part = &part;
        look->map = std::move(map);
        look->controls.resize(part.controls.size());
        CharacterLookPose(*look, points);
        for (int l = 0; l < kLevels; l++) {
            Build(*look, l, strip_of);
        }
        if (Log()) {
            std::fprintf(stderr, "characters: %s %s, %d points -> %zu and %zu triangles\n", kWho[part.who], part.name.c_str(), count,
                         part.levels[0].indices.size() / 3, part.levels[1].indices.size() / 3);
        }
        return look;
    }
    return nullptr;
}

namespace {
struct FineCloth {
    std::array<float, 6>           corners{};
    std::shared_ptr<CharacterLook> look;
};
std::unordered_map<const void *, FineCloth> &FineCloths() {
    static std::unordered_map<const void *, FineCloth> cloths;
    return cloths;
}
} // namespace

std::pair<std::shared_ptr<CharacterLook> &, bool> CharacterLookCloth(const void *cloth, const float first[3], const float last[3]) {
    auto [found, fresh] = FineCloths().try_emplace(cloth);
    const std::array<float, 6> corners = {first[0], first[1], first[2], last[0], last[1], last[2]};
    if (fresh || found->second.corners != corners) {
        found->second = {corners, nullptr};
        return {found->second.look, true};
    }
    return {found->second.look, false};
}

void CharacterLookClothGone(const void *cloth) { FineCloths().erase(cloth); }

CharacterLook::~CharacterLook() {
    Crew::Get().Take(*this);
    for (Draw3DVisual &visual : levels) {
        if (visual.mesh != gfx::kNullMesh) {
            gfx::DestroyMesh(visual.mesh);
        }
    }
}

void CharacterLookPose(CharacterLook &look, const float (*points)[4]) {
    Crew::Get().Take(look);
    for (std::size_t i = 0; i < look.map.size(); i++) {
        const float *p = points[look.map[i]];
        look.controls[i] = _mm_setr_ps(p[0], p[1], p[2], 0.0f);
    }
    look.stale.fill(true);
    if (look.posed_frame != 0 && look.posed_frame + 2 >= g_state.frame && look.level < kLevels && ConfigGet().character_models) { // it was just on screen (a new one has no mesh yet)
        look.job_level = look.level;
        look.job_breath = Breath(look, look.part->levels[look.level]);
        Crew::Get().Order(look);
    }
}

void CharacterLookMaterials(CharacterLook &look, const CharacterStripOf &strip_of) {
    for (Draw3DVisual &visual : look.levels) {
        for (Draw3DStrip &strip : visual.strips) {
            const Draw3DStrip now = strip_of(strip.texture_name).strip;
            std::memcpy(strip.diffuse, now.diffuse, sizeof(strip.diffuse));
            std::memcpy(strip.ambient, now.ambient, sizeof(strip.ambient));
            std::memcpy(strip.specular, now.specular, sizeof(strip.specular));
        }
    }
}

const Draw3DVisual &CharacterLookPick(const Draw3DVisual &visual, CharacterLook *look, const float model[4][4], const RenderInfo &info) {
    if (look == nullptr || !ConfigGet().character_models || !gfx::FigureMapsSupported()) {
        return visual;
    }
    // Where each level gives way to the next, by the detail setting, in the game's units (a character is about 17 tall).
    constexpr float kFar[4][kLevels] = {{0.0f, 160.0f}, {110.0f, 400.0f}, {220.0f, 800.0f}, {500.0f, 2000.0f}};
    float           d = 0.0f;
    for (int a = 0; a < 3; a++) {
        const float e = info.view_position[a] - model[3][a];
        d += e * e;
    }
    d = std::sqrt(d);
    static const int held = [] {
        const char *text = std::getenv("KZ_CHARACTERS_LOD");
        return text != nullptr ? std::atoi(text) : -1;
    }();
    int level = 0;
    while (level < kLevels && d > kFar[Detail()][level] * (look->level > level ? 0.92f : 1.0f)) { // no flicker at the line
        level++;
    }
    level = held >= 0 ? std::min(held, kLevels) : level;
    look->level = level;
    if (level >= kLevels) {
        return visual;
    }
    const Level &fine = look->part->levels[level];
    const bool   moves = fine.moves && (ConfigGet().character_motion || ConfigGet().character_sway);
    if (look->stale[level] || (moves && look->posed_frame != g_state.frame)) {
        const auto begun = Clock::now();
        const bool ready = Crew::Get().Take(*look) && look->job_level == level && look->stale[level];
        if (look->posed_frame != g_state.frame) {
            look->drag = fine.moves && ConfigGet().character_sway ? Trail(*look, model) : _mm_setzero_ps(); // a job ordered before has the last frame's
        }
        if (!ready) {
            Pose(fine, look->controls, Breath(*look, fine), look->drag, look->levels[level].vertices);
        }
        gfx::UpdateMeshVertices(look->levels[level].mesh, 0, look->levels[level].vertices);
        look->stale[level] = false;
        look->posed_frame = g_state.frame;
        g_state.posing += std::chrono::duration<double, std::milli>(Clock::now() - begun).count();
        g_state.posed++;
    }
    return look->levels[level];
}

void CharacterLookStrip(const Draw3DVisual &visual, std::string_view texture, gfx::MeshConstants &constants, gfx::TextureBinding &binding,
                        const float model[4][4], const RenderInfo &info) {
    const CharacterLook *look = visual.look;
    if (look == nullptr) {
        return;
    }
    const auto &config = ConfigGet();
    binding.filter = gfx::Filter::Linear;
    const Maps *maps = config.character_materials ? MapsOf(texture) : nullptr;
    if (maps == nullptr) {
        return;
    }
    const bool face = config.character_faces && maps->handle[kFace] != gfx::kNullTexture && maps->handle[kShut] != gfx::kNullTexture;
    auto       slot = [&](Map map) { return gfx::TextureSlot(maps->handle[map]); };
    constants.flags |= gfx::kMeshFigure;
    constants.pad[0] = slot(kMaterial);
    constants.pad[1] = (config.character_textures && maps->handle[kColour] != gfx::kNullTexture ? slot(kColour) : 0u) | (face ? slot(kFace) << 16 : 0u);

    float eye[3] = {}; // the camera in the model's space, for what shines
    for (int a = 0; a < 3; a++) {
        const float size = model[a][0] * model[a][0] + model[a][1] * model[a][1] + model[a][2] * model[a][2];
        for (int k = 0; k < 3 && size > 1e-8f; k++) {
            eye[a] += model[a][k] * (info.view_position[k] - model[3][k]) / size;
        }
    }
    float blink = 0.0f, brow = 0.0f, mouth = 0.0f;
    if (face) {
        // A blink of 0.16 s every few seconds, now and then two in a row.
        const float t = g_state.time + static_cast<float>(look->part->who) * 4.1f;
        const float beat = std::floor(t / 3.7f);
        const float roll = std::fmod(std::fabs(std::sin(beat * 12.9898f) * 437.585f), 1.0f);
        const float since = t - beat * 3.7f - roll * 2.4f;
        for (const float start : {0.0f, roll > 0.8f ? 0.28f : 0.0f}) {
            const float x = (since - start) / 0.16f;
            blink = std::max(blink, x > 0.0f && x < 1.0f ? std::min(1.0f, 1.4f * std::sin(x * 3.1415927f)) : 0.0f);
        }
        Face(look->part->who, blink, brow, mouth);
        static const std::array<float, 4> held = [] {
            std::array<float, 4> set{};
            const char          *text = std::getenv("KZ_CHARACTERS_FACE");
            set[3] = text != nullptr && std::sscanf(text, "%f %f %f", &set[0], &set[1], &set[2]) == 3 ? 1.0f : 0.0f;
            return set;
        }();
        if (held[3] > 0.0f) {
            blink = held[0];
            brow = held[1];
            mouth = held[2];
        }
    }
    const float row0[4] = {blink, brow, mouth, config.character_weather ? g_state.wet : 0.0f};
    const float row1[4] = {eye[0], eye[1], eye[2], gfx::FigurePacked() ? 1.0f : 0.0f};
    std::memcpy(constants.world_uv[0], row0, sizeof(row0));
    std::memcpy(constants.world_uv[1], row1, sizeof(row1));
    constants.specular[0] = std::bit_cast<float>(face ? slot(kShut) : 0u);
    const std::array<float, 2> gaze = face ? Gaze(look->part->who) : std::array<float, 2>{};
    constants.specular[1] = gaze[0];
    constants.specular[2] = gaze[1];
}

void CharacterLookFrame() {
    const auto now = Clock::now();
    g_state.step = std::clamp(std::chrono::duration<float>(now - g_state.last).count(), 0.0f, 0.05f);
    g_state.last = now;
    g_state.time = std::fmod(g_state.time + g_state.step, 3600.0f);
    g_state.frame++;
    static const bool reading = (std::thread([] { Parts(); }).detach(), true); // before anyone comes in
    static_cast<void>(reading);
    Soak();
    Feel();
    if (Log() && ++g_state.frames == 300) {
        std::fprintf(stderr, "characters: %.2f ms a frame posing, %.1f parts\n", g_state.posing / 300.0, g_state.posed / 300.0);
        g_state.posing = 0.0;
        g_state.posed = g_state.frames = 0;
    }
}

} // namespace dc::render
