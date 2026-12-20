// Open World: walking and flying through the land (game/open_world_land.cpp), and coming from one town into the next.
//
// The game still holds one town at a time. The land and the other towns' outsides are drawn round it; halfway to
// another town that one is loaded instead and he goes on from the same spot of the same land (TakeArrival, the main
// loop). A town he has not been to yet is loaded only at its edge, and receives him with its own arrival scene. One
// the game's world map does not offer yet cannot be reached.
//
// In a town its own walls and floors hold him, as ever. On a road out of it and beyond, he walks on the heights of the
// land (WalkPolys). The loaded town's models are cut where a road goes through (CutModels).
#include "open_world.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>

#include <libvu0.h>

#include "camerafollow.hpp"
#include "character.hpp"
#include "collision.hpp"
#include "ebattle.hpp"
#include "edit.hpp"
#include "editground.hpp"
#include "editloop.hpp"
#include "editloop3.hpp"
#include "editmapscript.hpp"
#include "editpartsinfo.hpp"
#include "frame.hpp"
#include "gamepad.hpp"
#include "localize/localize.hpp"
#include "main.hpp"
#include "mapparts.hpp"
#include "mglib.hpp"
#include "render/draw3d.hpp"
#include "render/texture_registry.hpp"
#include "savedata.hpp"
#include "ui/framework.hpp"

namespace dc::game {

const render::Draw3DVisual *FrameBuiltVisual(CFrame *frame); // visualvu1.cpp (Modern Movement)

namespace openworld {

constexpr int kFreed = 100; // the story counter (game int flag 0) once Divine Beast Cave is done: the world opens

bool Open(int map) { // whether the world map offers it
    if (map >= DUNGEON_MAP_BASE) {
        return SaveData->QuestDungeon(map - DUNGEON_MAP_BASE, 0) > 0;
    }
    return map == 0 || SaveData->VisitMap(map, 0) > 0 || (map == 1 && SaveData->GetGameIntFlag(0) >= kFreed);
}

namespace {

constexpr float kHysteresis = 500.0f; // this much nearer before the next town is loaded
constexpr float kAhead = 3500.0f;     // and this much before that its pictures are read
constexpr int   kSettle = 420;         // frames the last town's light takes to become this one's
constexpr float kShut = 500.0f;       // a town not open yet is not come nearer to than this, from its own edge

// What he can go on to from a spot of the land; a map of 200 and over is a dungeon.
struct Door {
    int         map;
    float       x, z, radius, from_height;
    const char *key, *text;
};
constexpr int   kBrownboo = 14;
constexpr float kWayOut[2] = {-427.0f, -190.0f}; // there, the tunnel out
constexpr Door  kDoors[] = {
    {201, -5175.0f, 1440.0f, 150.0f, kNowhere, "world.wise_owl", "{cross} Wise Owl Forest"},
    {202, -13370.0f, 4260.0f, 150.0f, kNowhere, "world.shipwreck", "{cross} Row out to the Shipwreck"},
    {42, -7555.0f, 12960.0f, 170.0f, kNowhere, "world.temple", "{cross} Sun and Moon Temple"},
};
constexpr Door kSkyDoors[] = {
    {40, kCastle[0], kCastle[2], 2900.0f, 2300.0f, "world.castle", "{square} Land at the Dark Heaven Castle"},
    {23, 0.0f, 0.0f, 1.0e9f, 4300.0f, "world.moon", "{square} Fly on to the moon"},
    {kBrownboo, kPitX, kPitZ, 620.0f, kNowhere, "world.brownboo", "{square} Down to Brownboo Village"},
};

struct Journey {
    const Place *here = nullptr;
    bool         ready = false;   // the land is there
    int          flying = 0;      // frames since he last was not
    bool         gone = false;    // on the way to another place
    Arrival      next;
    bool         arriving = false; // put down here until the town lets him walk
    int          waited = 0;
    bool         crossed = false;
    const Door  *door = nullptr;
    int          shut = -1; // the place he was turned back from
    int          shut_frames = 0;
    bool         cutting = false, uncut = false; // come from afar: its models are cut a few a frame; some are left
} s;

struct Walk { // of each player in co-op
    bool outside = false; // on the land rather than the town's floors
    bool over = false;    // on Norune's hills, or come over them
    float y = 0.0f, fell = 0.0f; // his height; how far he has dropped with no floor of the town's under him
} walk[6];
int who = 0; // that asks

struct Looks { // what only the picture needs
    int   settling = 0; // frames left of the last town's light and sky
    float far = 0.0f;   // 0 in a town, 1 far out or high up: how far the eye reaches
    float fog = 0.0f;   // as it was set last
    std::unordered_map<const void *, gfx::MeshHandle> cut; // the town's models done, by the mesh they had then
} look;

double Clock() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
double g_left = 0.0; // when he left the last town, for the log
double g_cut_began = 0.0;

bool Log() {
    static const bool on = std::getenv("KZ_WORLD_LOG") != nullptr;
    return on;
}

// The town not open yet whose land (x, z) is in, within `more` of where it ends; null: none.
const Place *Shut(float x, float z, float more = 0.0f) {
    for (const Place &p : Places()) {
        if (&p != s.here && std::hypot(x - p.x, z - p.z) < p.reach + kShut + more && !Open(p.map)) {
            return &p;
        }
    }
    return nullptr;
}

// Where he may not go on foot: out to sea, to a town not open yet, into Brownboo's pit before Brownboo is.
bool Barred(float x, float z, float surface) {
    if (surface < kSea - 14.0f && Coast(x, z) < 30.0f) {
        return true;
    }
    return Shut(x, z) != nullptr || (InPit(x, z) > -10.0f && !Open(kBrownboo));
}

void TurnBack(int map) { s.shut = map, s.shut_frames = 150; }

const char *NameOf(int map) {
    switch (map) {
    case 1: return "Matataki Village";
    case 2: return "Queens";
    case 3: return "Muska Lacka";
    case kBrownboo: return "Brownboo Village";
    case 40: return "the Dark Heaven Castle";
    case 42: return "the Sun and Moon Temple";
    case 60: return "the Demon Shaft";
    case 201: return "the Wise Owl Forest";
    case 202: return "the Shipwreck";
    default: return "Norune Village";
    }
}

// ---- The loaded town's models --------------------------------------------------------------------------------------

// The Modern Grass & Relief mod's grass on a model cut anew; patches/with fills it in.
void Regrow(render::Draw3DVisual &built) { (void)built; }
void GrowLater(bool on) { (void)on; } // its plants on threads of their own while the town is far off

// Cuts one model where a road goes through, as CutTown does the same town seen from outside, and closes the Demon Shaft's back.
void CutModel(render::Draw3DVisual &built, const float world[4][4], std::string_view object) {
    const Place               &here = *s.here;
    std::vector<gfx::Vertex3D> vertices = built.vertices;
    const std::size_t          had = vertices.size();
    for (gfx::Vertex3D &v : vertices) { // into the town's space; the frames only turn and move
        const float p[3] = {v.position[0], v.position[1], v.position[2]};
        for (int r = 0; r < 3; r++) {
            v.position[r] = p[0] * world[0][r] + p[1] * world[1][r] + p[2] * world[2][r] + world[3][r];
        }
    }
    std::vector<std::uint32_t>       indices;
    std::vector<render::Draw3DStrip> strips = built.strips;
    std::vector<Corners>             triangles;
    std::vector<std::uint32_t>       at; // each one's place in solid_indices
    for (const render::Draw3DStrip &strip : here.map == 60 ? strips : std::vector<render::Draw3DStrip>{}) {
        for (std::uint32_t i = strip.first_index; i + 2 < strip.first_index + strip.index_count && i + 2 < built.solid_indices.size(); i += 3) {
            const std::uint32_t *t = &built.solid_indices[i];
            if (t[0] < had && t[1] < had && t[2] < had) {
                triangles.push_back({vertices[t[0]], vertices[t[1]], vertices[t[2]]});
                at.push_back(i);
            }
        }
    }
    const auto turn = [&](gfx::Vertex3D &v, bool out) { // its normal into the town's space, or out of it
        const float n[3] = {v.normal[0], v.normal[1], v.normal[2]};
        for (int r = 0; r < 3; r++) {
            v.normal[r] = out ? n[0] * world[r][0] + n[1] * world[r][1] + n[2] * world[r][2] : n[0] * world[0][r] + n[1] * world[1][r] + n[2] * world[2][r];
        }
    };
    for (Corners &t : triangles) {
        for (gfx::Vertex3D &v : t) {
            turn(v, false);
        }
    }
    auto back = TowerBack(here, object, triangles);
    for (render::Draw3DStrip &strip : strips) {
        const auto first = static_cast<std::uint32_t>(indices.size());
        for (std::uint32_t i = strip.first_index; i + 2 < strip.first_index + strip.index_count && i + 2 < built.solid_indices.size(); i += 3) {
            const std::uint32_t *t = &built.solid_indices[i];
            if (t[0] < had && t[1] < had && t[2] < had) {
                CutTriangle(here, vertices, t[0], t[1], t[2], here.x, here.z, indices);
            }
        }
        for (auto &[from, copy] : back) {
            if (at[from] >= strip.first_index && at[from] < strip.first_index + strip.index_count) {
                for (gfx::Vertex3D &v : copy) {
                    turn(v, true);
                    indices.push_back(static_cast<std::uint32_t>(vertices.size()));
                    vertices.push_back(v);
                }
            }
        }
        strip.first_index = first, strip.index_count = static_cast<std::uint32_t>(indices.size()) - first;
    }
    bool lowered = false;
    for (gfx::Vertex3D &v : vertices) {
        const float cut = RoadCut(here, here.x + v.position[0], here.z + v.position[2]);
        lowered = lowered || cut < v.position[1];
        const float p[3] = {v.position[0] - world[3][0], std::min(v.position[1], cut) - world[3][1], v.position[2] - world[3][2]};
        for (int r = 0; r < 3; r++) {
            const float size = world[r][0] * world[r][0] + world[r][1] * world[r][1] + world[r][2] * world[r][2];
            v.position[r] = (p[0] * world[r][0] + p[1] * world[r][1] + p[2] * world[r][2]) / std::max(size, 1e-6f);
        }
    }
    if ((!lowered && back.empty()) || indices.empty()) {
        return;
    }
    const gfx::MeshHandle mesh = gfx::CreateMesh(vertices, indices);
    if (mesh == gfx::kNullMesh) {
        return;
    }
    gfx::DestroyMesh(built.mesh);
    built.mesh = mesh;
    built.vertices = std::move(vertices);
    built.strips = std::move(strips);
    built.solid_indices = std::move(indices);
    render::Draw3DInvalidateStripRuns(built);
    Regrow(built);
}

void EachFrame(CFrame *frame) {
    for (; frame != nullptr; frame = frame->brother) {
        const std::string_view name(frame->name, strnlen(frame->name, 32));
        for (std::string_view scenery : {"cube2__f", "cube4__f", "cube7__f", "waku__a01t", "kabe__s"}) { // the slab under a town, the haze round it, black behind a gate
            if (name == scenery) {
                frame->attr.draw_on &= ~1;
            }
        }
        const render::Draw3DVisual *built = FrameBuiltVisual(frame);
        if (built != nullptr && built->mesh != gfx::kNullMesh && !built->solid_indices.empty()) {
            auto &done = look.cut[built];
            if (done != built->mesh && s.cutting && !kCoop && Clock() - g_cut_began > 0.003) {
                s.uncut = true;
            } else if (done != built->mesh) {
                sceVu0FMATRIX world;
                frame->GetLWMatrix(world);
                CutModel(const_cast<render::Draw3DVisual &>(*built), world, name);
                done = built->mesh;
            }
        }
        EachFrame(frame->child);
    }
}

// The Demon Shaft's sky is one of its models, 5600 wide: out of its town it goes along overhead.
void SkyFollow(CMapParts &part) {
    constexpr float kStill = 1300.0f, kHigh = 300.0f;
    if (part.frame[0] == nullptr || NowCamera == nullptr || Chara == nullptr || part.frame[0]->SearchFrame("sky__c") == nullptr) {
        return;
    }
    sceVu0FVECTOR eye{};
    kCoop ? Chara->GetPosition(eye) : NowCamera->GetPos(eye); // where a part of the town stands is every copy's
    const float out = std::max(std::hypot(eye[0], eye[2]), 1.0f), on = std::max(1.0f - kStill / out, 0.0f);
    part.SetPosition(eye[0] * on, std::max(eye[1] - kHigh, 0.0f), eye[2] * on);
}

void CutModels() {
    s.uncut = false;
    g_cut_began = Clock();
    for (CMapParts &part : pEditGround->fixed_parts) {
        if (part.handle < 0) {
            continue;
        }
        if (MapNo == 60) {
            SkyFollow(part);
        }
        for (CFrame *top : part.frame) {
            if (top != nullptr) {
                top->SetPosition(part.pos);
                top->SetRotation(part.rotation.x, part.rotation.y, part.rotation.z);
                EachFrame(top);
            }
        }
    }
}

// ---- From town to town ---------------------------------------------------------------------------------------------

// The other players, in co-op (coop/): where they are round him kept as he goes, and they put there again as he comes.
void OthersGo() {}
void OthersCome(bool kept) { (void)kept; }

void Go(int map, bool carry) {
    s.gone = true;
    g_left = Clock();
    s.next = Arrival{};
    s.next.map = map;
    s.next.carry = carry;
    if (carry) {
        GrowLater(true);
        OthersGo();
    }
    const Place *there = PlaceOf(map);
    if (carry && there != nullptr) {
        std::copy_n(Chara->pos, 3, s.next.pos);
        s.next.pos[0] += s.here->x - there->x, s.next.pos[2] += s.here->z - there->z;
        sceVu0FVECTOR rot{};
        Chara->GetRotation(rot);
        std::copy_n(rot, 3, s.next.rot);
        s.next.others = true;
        s.next.camera = MainCamera.GetAngle();
        s.next.distance = MainCamera.GetDistance(), s.next.height = MainCamera.GetHeight();
        s.next.time = NowTime;
    }
    if (Log()) {
        std::fprintf(stderr, "openworld: from %d to %d%s at %.0f %.0f %.0f\n", MapNo, map, carry ? ", going on" : "", Chara->pos[0], Chara->pos[1], Chara->pos[2]);
    }
}

// Out of Brownboo's tunnel: he comes up at the rim of its pit, by the path.
void ComeUp() {
    constexpr float kOut[3] = {kPitX + 200.0f, kPitZ + 345.0f, 0.47f}; // the last: the way he looks
    const Place    &town = *PlaceOf(0); // the one Wander would have there
    s.gone = true;
    GrowLater(true);
    g_left = Clock();
    s.next = Arrival{.map = town.map, .carry = true, .pos = {kOut[0] - town.x, kPitRim, kOut[1] - town.z, 1.0f}, .rot = {0.0f, kOut[2], 0.0f, 0.0f}};
    s.next.camera = kOut[2] + 3.1415927f;
    s.next.distance = MainCamera.GetDistance(), s.next.height = MainCamera.GetHeight();
    s.next.time = NowTime;
}

void Wander() {
    const float x = Chara->pos[0] + s.here->x, z = Chara->pos[2] + s.here->z;
    const auto  away = [&](const Place &p) { return std::hypot(x - p.x, z - p.z) - p.reach; };
    const Place *near_by = nullptr;
    for (const Place &p : Places()) {
        if (&p == s.here || !Open(p.map)) {
            continue;
        }
        const bool been = SaveData->VisitMap(p.map, 0) > 0;
        if (been && away(*s.here) - away(p) > kHysteresis - kAhead && (near_by == nullptr || away(p) < away(*near_by))) {
            near_by = &p;
        }
        if (been ? away(*s.here) - away(p) > kHysteresis : away(p) < 300.0f) {
            Go(p.map, been);
            return;
        }
    }
    if (!s.cutting) {
        near_by != nullptr ? Ahead(*near_by) : AheadDone();
    }
    s.door = nullptr;
    if (s.flying != 0) {
        return;
    }
    const float pit = InPit(x, z);
    if (pit > 0.0f && Chara->pos[1] < kPitRim - 360.0f && Open(kBrownboo)) { // down the pit
        Go(kBrownboo, false);
        return;
    }
    if (pit > -45.0f && !Open(kBrownboo)) {
        TurnBack(kBrownboo);
    }
    for (const Door &door : kDoors) {
        if (std::hypot(x - door.x, z - door.z) < door.radius) {
            Open(door.map) ? (void)(s.door = &door) : TurnBack(door.map);
        }
    }
    if (s.door != nullptr && EdMoveCharaInfo.key_lock == 0 && EdPadDown(PAD_CROSS, 1) != 0) {
        Go(s.door->map, false);
        return;
    }
    static Door cave;
    cave = Door{};
    CaveStep(cave.key, cave.text);
    if (cave.text != nullptr) { // gone in too: the press is spent
        s.door = &cave;
    }
}

// Norune's hills are steeper than the game lets him walk: coming over one he would stand wedged between its slope and the
// edge of its cliff; so he would where a town's ground ends a little under the land. Pushing on there for a moment he
// gets on, up it or over the edge.
void Wedged() {
    static float left[2];
    static int   blocked = 0;
    const bool   pushes = std::hypot(EdGetLXf(1), EdGetLYf(1)) > 0.5f && EdMoveCharaInfo.key_lock == 0;
    blocked = pushes && std::hypot(Chara->pos[0] - left[0], Chara->pos[2] - left[1]) < 0.3f ? blocked + 1 : 0;
    if (blocked > 12) {
        sceVu0FVECTOR rot;
        Chara->GetRotation(rot);
        const float dx = std::sin(rot[1]), dz = std::cos(rot[1]), x = Chara->pos[0] + s.here->x, z = Chara->pos[2] + s.here->z;
        const float next = SurfaceHeight(x + 8.0f * dx, z + 8.0f * dz), rise = next - Chara->pos[1];
        const bool  edge = !InsideTown(x + 24.0f * dx, z + 24.0f * dz);
        if ((walk[0].over || edge) && std::fabs(SurfaceHeight(x, z) - Chara->pos[1]) < 12.0f && rise < 14.0f && !Barred(x + 8.0f * dx, z + 8.0f * dz, next)) {
            Chara->SetPosition(Chara->pos[0] + 1.2f * dx, Chara->pos[1] + 0.5f + std::max(0.0f, 0.15f * rise), Chara->pos[2] + 1.2f * dz);
        }
    }
    left[0] = Chara->pos[0], left[1] = Chara->pos[2];
}

// After coming here from another town: he is where he was, whatever the town's own start does, until he may walk.
void Arrive() {
    const Arrival &a = s.next;
    if (GameMode == ED_MODE_EVENT && ++s.waited > 90) { // the town has something to show him first
        s.arriving = false;
        return;
    }
    EdFadeInit();
    const float land = SurfaceHeight(a.pos[0] + s.here->x, a.pos[2] + s.here->z);
    Chara->SetPosition(a.pos[0], std::max(a.pos[1], land + 1.0f), a.pos[2]);
    Chara->SetVelocity(CVector3_f_(0.0f, 0.0f, 0.0f)); // what he fell while the town began
    Chara->SetRotation(a.rot[0], a.rot[1], a.rot[2]);
    Chara->ClothStep(-1);
    NowTime = a.time;
    MainCamera.SetAngleSoon(a.camera);
    MainCamera.SetDistance(a.distance);
    MainCamera.SetHeight(a.height);
    MainCamera.SetFollow(a.pos[0], 14.0f + a.pos[1], a.pos[2]);
    MainCamera.Step(-1);
    OthersCome(a.others);
    if (GameMode == ED_MODE_WALK && loop_counter > 2) {
        if (Log()) {
            std::fprintf(stderr, "openworld: in %d after %.2f s, %d frames\n", MapNo, Clock() - g_left, loop_counter);
        }
        s.arriving = false;
    }
}

// ---- What he walks on ----------------------------------------------------------------------------------------------

void Add(CCPoly &poly, const float *a, const float *b, const float *c) {
    poly = CCPoly{};
    const float *corner[3] = {a, b, c};
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 3; k++) { // a little larger: on the very line between two he would stand on neither
            poly.vertex[i][k] = corner[i][k] + 0.01f * (corner[i][k] - (a[k] + b[k] + c[k]) / 3.0f);
        }
        poly.vertex[i][3] = 1.0f;
    }
    const float u[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    poly.normal[0] = u[1] * v[2] - u[2] * v[1], poly.normal[1] = u[2] * v[0] - u[0] * v[2], poly.normal[2] = u[0] * v[1] - u[1] * v[0];
    const float length = std::max(std::hypot(poly.normal[0], poly.normal[1], poly.normal[2]), 1e-6f);
    for (int i = 0; i < 3; i++) {
        poly.normal[i] /= length;
    }
}

// The land's and the towns' heights as triangles, `step` apart from (x0, z0), in the loaded town's coordinates.
template <class F>
void Heights(float x0, float z0, float step, int nx, int nz, bool barred, F add) {
    static std::vector<std::array<float, 3>> at;
    at.resize(static_cast<std::size_t>(nx + 1) * (nz + 1));
    for (int k = 0; k <= nz; k++) {
        for (int i = 0; i <= nx; i++) {
            const float x = x0 + i * step, z = z0 + k * step, wx = x + s.here->x, wz = z + s.here->z;
            const float y = SurfaceHeight(wx, wz);
            at[static_cast<std::size_t>(k) * (nx + 1) + i] = {x, barred && Barred(wx, wz, y) ? std::max(y, kSea) + 300.0f : y, z};
        }
    }
    for (int k = 0; k < nz; k++) {
        for (int i = 0; i < nx; i++) {
            const auto *p = &at[static_cast<std::size_t>(k) * (nx + 1) + i], *r = p + nx + 1;
            add(p[0].data(), r[0].data(), p[1].data());
            add(r[1].data(), p[1].data(), r[0].data());
        }
    }
}

} // namespace

const Place *Here() { return s.ready && EdInteriorFlag == 0 ? s.here : nullptr; }

bool Outside() { return walk[who].outside; }
bool Out(int player) { return walk[std::clamp(player, 0, 5)].outside; }

Walker::Walker(int player) { who = std::clamp(player, 0, 5); }
Walker::~Walker() { who = 0; }

bool Mine() { return true; }

// The others' steps, in co-op: what keeps him off keeps them off; a place not open yet, and another town than the one that is
// loaded, they do not walk into. Cross opens a chest for them as well.
void OtherStep(int player, const float *from, float *to, bool cross) {
    static int  by[6];
    static bool held[6];
    player = std::clamp(player, 0, 5);
    const bool pressed = cross && !std::exchange(held[player], cross);
    held[player] = cross;
    by[player] = -1;
    if (Here() == nullptr || GameMode != ED_MODE_WALK) {
        return;
    }
    Walker     as(player);
    const bool out = Outside(to);
    const auto shut = [&](const float *p) {
        const float x = p[0] + s.here->x, z = p[2] + s.here->z;
        return Shut(x, z, 60.0f) != nullptr || std::ranges::any_of(Places(), [&](const Place &q) { return &q != s.here && std::hypot(x - q.x, z - q.z) < q.reach; }) ||
               (InPit(x, z) > -45.0f && p[1] < kPitRim + 40.0f);
    };
    if (!out) {
        return;
    }
    if (shut(to) && !shut(from)) {
        to[0] = from[0], to[2] = from[2];
    }
    to[1] = std::max(to[1], SurfaceHeight(to[0] + s.here->x, to[2] + s.here->z) - 40.0f);
    ShipKeepOff(to);
    FolkKeepOff(to);
    by[player] = FindsKeepOff(to);
    if (pressed && by[player] >= 0) {
        FindsOpen(by[player]);
    }
}

void ByTheRim(float &x, float &z) {
    const Place *here = PlaceOf(MapNo);
    if (here != nullptr && std::hypot(x + here->x - kPitX, z + here->z - kPitZ) < kSkyDoors[2].radius) {
        x = kPitX + 430.0f - here->x, z = kPitZ + 525.0f - here->z;
    }
}

bool ByPit() {
    if (Here() == nullptr || NowCamera == nullptr) {
        return false;
    }
    sceVu0FVECTOR eye{};
    NowCamera->GetPos(eye);
    return std::hypot(eye[0], eye[2]) > s.here->reach + 600.0f || InPit(eye[0] + s.here->x, eye[2] + s.here->z) > -500.0f;
}

// Whether one of the polygons is a floor under him, up to a step over his feet.
bool FloorUnder(const CCPoly *polys, int count, const float *pos) {
    return std::any_of(polys, polys + count, [&](const CCPoly &p) {
        const float *a = p.vertex[0], *b = p.vertex[1], *c = p.vertex[2];
        const float  d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]);
        if (std::fabs(d) < 1e-6f || p.normal[1] <= 0.0f) {
            return false;
        }
        const float u = ((b[2] - c[2]) * (pos[0] - c[0]) + (c[0] - b[0]) * (pos[2] - c[2])) / d;
        const float v = ((c[2] - a[2]) * (pos[0] - c[0]) + (a[0] - c[0]) * (pos[2] - c[2])) / d;
        return u >= 0.0f && v >= 0.0f && u + v <= 1.0f && u * a[1] + v * b[1] + (1.0f - u - v) * c[1] <= pos[1] + 8.0f;
    });
}

bool Outside(const float *pos, const CCPoly *polys, int count) {
    const Place *here = Here();
    if (here == nullptr) {
        return walk[who].outside = walk[who].over = false;
    }
    // On Norune's hills, and from there till he is between its plots, he is out of town too: its own bounds stand at their foot.
    const bool plots = std::fabs(pos[0]) < 700.0f && pos[2] > -700.0f && pos[2] < 500.0f;
    walk[who].over = here->map == 0 && !plots && (walk[who].over || (pos[1] > 40.0f && std::fabs(SurfaceHeight(pos[0] + here->x, pos[2] + here->z) - pos[1]) < 12.0f));
    // Come in under a roof of the town he is still in it, though there the land takes the roof for the ground; not where he
    // only falls: he has got under a hill, and is put back on it.
    Walk &w = walk[who];
    if (polys != nullptr) {
        w.fell = FloorUnder(polys, count, pos) ? 0.0f : w.fell + std::max(w.y - pos[1], 0.0f);
        w.y = pos[1];
    }
    const bool roof = !w.outside && w.fell < 40.0f && UnderRoof(pos[0] + here->x, pos[1], pos[2] + here->z);
    return w.outside = w.over || (!roof && !InsideTown(pos[0] + here->x, pos[2] + here->z));
}

void TownLoad() {
    ShipLoad();
    FindsLoad();
    FolkLoad();
    s.here = PlaceOf(MapNo);
    if (kCoop && s.here != nullptr) {
        (void)LandReady(); // waits for it
    }
    s.door = nullptr;
    DranBy(false);
    if (Arrival out; CaveBack(out)) {
        s.gone = true;
        s.next = out;
    }
    s.arriving = s.gone && s.next.map == MapNo && s.next.carry;
    s.crossed = s.arriving;
    s.gone = false;
    std::ranges::fill(walk, Walk{});
    s.waited = s.flying = 0;
    s.door = nullptr;
    s.shut_frames = 0;
    look.settling = s.crossed ? kSettle : 0;
    look.far = s.crossed ? look.far : 0.0f;
    look.cut.clear();
    s.cutting = s.arriving;
    if (!s.arriving) {
        GrowLater(false);
        AheadDone();
    }
}

void TownStep() {
    ShipStep();
    if (s.here != nullptr || MapNo == kBrownboo) {
        LandReady();
    }
    if (MapNo == kBrownboo && Chara != nullptr && EdInteriorFlag == 0 && !s.gone) { // what is up there made ready when he nears the way out
        std::hypot(Chara->pos[0] - kWayOut[0], Chara->pos[2] - kWayOut[1]) < 260.0f ? Ahead(*PlaceOf(0)) : AheadDone();
    }
    if (s.here == nullptr || EdInteriorFlag != 0 || pEditGround == nullptr || Chara == nullptr) {
        walk[0].outside = false;
        return;
    }
    s.ready = LandReady();
    FindsReady();
    FolkReady();
    SeasonsFollow();
    CutModels();
    if (s.arriving) {
        Arrive();
        return;
    }
    if (s.cutting && !s.uncut) {
        s.cutting = false;
        GrowLater(false);
        AheadDone();
    }
    if (!s.cutting) {
        PlotsFollow(*s.here);
    }
    s.flying = std::max(s.flying - 1, 0);
    if (GameMode == ED_MODE_WALK && !s.gone && (!walk[0].outside || walk[0].over) && s.flying == 0) {
        Wedged();
    }
    FolkStep(s.flying != 0);
    if (GameMode != ED_MODE_WALK || s.gone || (!walk[0].outside && s.flying == 0)) {
        return;
    }
    const float x = Chara->pos[0] + s.here->x, z = Chara->pos[2] + s.here->z;
    if (const Place *shut = Shut(x, z, 60.0f); shut != nullptr) {
        TurnBack(shut->map);
    }
    s.shut_frames = std::max(s.shut_frames - 1, 0);
    if (const float land = SurfaceHeight(x, z); s.flying == 0 && Chara->pos[1] < land - 40.0f) { // never under it
        Chara->SetPosition(Chara->pos[0], land + 1.0f, Chara->pos[2]);
        Chara->SetVelocity(CVector3_f_(0.0f, 0.0f, 0.0f));
    }
    FindsStep(s.flying != 0);
    Wander();
    if (Log() && loop_counter % 60 == 0) {
        std::fprintf(stderr, "openworld: at %.0f %.0f %.0f of the world, land %.0f, %s\n", x, Chara->pos[1], z, LandHeight(x, z), s.flying != 0 ? "flying" : "on foot");
    }
}

void TownDraw() {
    if (const Place *here = Here(); here != nullptr) {
        RenderInfo &info = mgRenderInfo;
        float       fog[3] = {static_cast<float>(info.fog_red), static_cast<float>(info.fog_green), static_cast<float>(info.fog_blue)};
        Settle(0, fog);
        info.fog_red = static_cast<u_char>(fog[0]), info.fog_green = static_cast<u_char>(fog[1]), info.fog_blue = static_cast<u_char>(fog[2]);
        Settle(1, info.ambient);
        for (int light = 0; light < 4; light++) {
            Settle(2 + light, info.light_color[light]);
        }
        look.settling = std::max(look.settling - 1, 0);
        // The town's own fog near by; far out and high up the eye reaches further, so that the next town still shows.
        sceVu0FVECTOR eye{};
        NowCamera->GetPos(eye);
        const float out = std::hypot(eye[0], eye[2]) - 0.6f * here->reach;
        look.far += (std::clamp(std::max(out / 1500.0f, (eye[1] - 190.0f) / 450.0f), 0.0f, 1.0f) - look.far) * 0.02f;
        if (info.fog_b != look.fog) { // not twice on what the town set once
            look.fog = info.fog_b *= 1.0f + 4.0f * look.far;
        }
        info.fog_far = std::max(info.fog_far, 105.0f + 40.0f * look.far);
        LandDraw(*here);
    }
}

bool HoldsHim() { return ShipSails() || FolkTalks(); }

bool Busy() { return ShipUnderWay() || FolkTalking(); }

void HintDraw() {
    if (!Mine()) {
        return;
    }
    ShipHint();
    FolkWords();
    if (Here() == nullptr || GameMode != ED_MODE_WALK) {
        return;
    }
    std::string text;
    if (s.door != nullptr) {
        text = localize::LocalizeText(s.door->key, s.door->text);
    } else if (s.shut_frames > 0) {
        text = std::string("The way to ") + NameOf(s.shut) + " is not open yet";
    } else if (const int map = walk[0].outside && s.flying == 0 && Chara != nullptr ? SignBy(Chara->pos[0] + s.here->x, Chara->pos[2] + s.here->z) : -1; map >= 0) {
        text = std::string("To ") + NameOf(map);
    }
    if (!text.empty()) {
        ui::Label(text, ui::ColorWhite, ui::Alignment::Center, true, text.contains('{') ? 0.7f : 1.0f).Draw(320, 366, 0x78); // without a button's picture 0.7 is another, tiny font
    }
}

int WalkPolys(CCPoly *polys, int count, int capacity, const float *pos) { return Outside(pos, polys, count) ? LandPolys(polys, count, capacity, pos) : count; }

int LandPolys(CCPoly *polys, int count, int capacity, const float *pos) {
    const Place *here = Here();
    if (here == nullptr || (!Outside() && InsideTown(pos[0] + here->x, pos[2] + here->z))) {
        return count;
    }
    constexpr float kCell = 8.0f; // a town's height map has them too, from its own origin
    constexpr int   kAround = 3; // 72 of the 128 there is room for: the rest for trunks
    const float     x0 = (std::floor(pos[0] / kCell) - kAround + 0.5f) * kCell, z0 = (std::floor(pos[2] / kCell) - kAround + 0.5f) * kCell;
    int             made = 0;
    const auto      add = [&](const float *a, const float *b, const float *c) {
        if (made < capacity) {
            Add(polys[made++], a, b, c);
        }
    };
    Heights(x0, z0, kCell, 2 * kAround, 2 * kAround, true, add);
    static std::vector<float> trees;
    TreesNear(pos[0] + here->x, pos[2] + here->z, 40.0f, trees);
    for (std::size_t t = 0; t + 5 < trees.size(); t += 6) { // a trunk, a rock: four walls
        const float x = trees[t] - here->x, y = trees[t + 1] - 10.0f, z = trees[t + 2] - here->z, wide = trees[t + 3], high = std::max(90.0f, trees[t + 4] + 30.0f);
        for (int side = 0; side < 4; side++) {
            const float     a = (side + 0.5f) * 1.5707963f, b = a + 1.5707963f;
            const float     p[3] = {x + wide * std::sin(a), y, z + wide * std::cos(a)}, q[3] = {x + wide * std::sin(b), y, z + wide * std::cos(b)};
            const float     r[3] = {p[0], y + high, p[2]}, u[3] = {q[0], y + high, q[2]};
            add(p, q, r), add(u, r, q);
        }
    }
    return made;
}

int CameraPolys(const CBoxVu0 &box, std::vector<CCPoly> &polys, int count) {
    if (Here() == nullptr) {
        return count;
    }
    const float x = 0.5f * (box.min[0] + box.max[0]) + s.here->x, z = 0.5f * (box.min[2] + box.max[2]) + s.here->z;
    if (InsideTown(x, z) || (!walk[0].outside && UnderRoof(x, 0.5f * (box.min[1] + box.max[1]), z))) {
        return count;
    }
    const float wide = std::max(box.max[0] - box.min[0], box.max[2] - box.min[2]);
    const float step = std::max(16.0f, std::ceil(wide / 24.0f));
    const int   nx = static_cast<int>((box.max[0] - box.min[0]) / step) + 2, nz = static_cast<int>((box.max[2] - box.min[2]) / step) + 2;
    count = 0;
    Heights(box.min[0], box.min[2], step, std::min(nx, 26), std::min(nz, 26), false, [&](const float *a, const float *b, const float *c) {
        if (count >= static_cast<int>(polys.size())) {
            polys.resize(polys.size() + 512);
        }
        Add(polys[count++], a, b, c);
    });
    return count;
}

// The arm stops short of the land along its own line only; beside and below it a bank would still cut the picture's corners.
void CameraClear() {
    if (!walk[0].outside || NowCamera != &MainCamera || EdInteriorFlag != 0) {
        return;
    }
    constexpr float kWide = 8.0f, kOver = 7.0f;
    sceVu0FVECTOR   eye{};
    MainCamera.GetPos(eye);
    float low = eye[1];
    for (const auto &[dx, dz] : {std::pair{0.0f, 0.0f}, {kWide, 0.0f}, {-kWide, 0.0f}, {0.0f, kWide}, {0.0f, -kWide}}) {
        low = std::max(low, LandHeight(eye[0] + dx + s.here->x, eye[2] + dz + s.here->z) + kOver);
    }
    if (low > eye[1]) {
        eye[1] = low;
        MainCamera.SetPos(eye);
    }
}

bool TakeArrival(Arrival &out) {
    static bool taken = false;
    if (!s.gone) {
        taken = false;
        return false;
    }
    if (taken) {
        return false;
    }
    taken = true;
    out = s.next;
    return true;
}

bool MayFly(float x, float z) {
    if (Here() == nullptr) {
        return false;
    }
    x += s.here->x, z += s.here->z;
    const auto castle = [](float at_x, float at_z) { return std::hypot(at_x - kCastle[0], 2.0f * (at_z - kCastle[2])); }; // twice as wide as deep
    if (Chara->pos[1] > kCastle[1] - 1300.0f && castle(x, z) < 2300.0f && castle(x, z) < castle(Chara->pos[0] + s.here->x, Chara->pos[2] + s.here->z)) {
        return false;
    }
    const Place *shut = Shut(x, z);
    if (shut != nullptr) {
        TurnBack(shut->map);
    }
    return shut == nullptr && Coast(x, z) > -2600.0f;
}

float Surface(float x, float z) {
    if (Here() == nullptr) {
        return kNowhere;
    }
    x += s.here->x, z += s.here->z;
    static std::vector<float> trees;
    TreesNear(x, z, 30.0f, trees);
    float height = std::max(SurfaceHeight(x, z), kSea);
    for (std::size_t t = 0; t + 5 < trees.size(); t += 6) {
        height = std::max(height, trees[t + 1] + trees[t + 4] + 5.0f);
    }
    return height;
}

bool OnLand(float x, float z, float &height) {
    if (Here() == nullptr || InsideTown(x + s.here->x, z + s.here->z)) {
        return false;
    }
    const float land = SurfaceHeight(x + s.here->x, z + s.here->z);
    if (Barred(x + s.here->x, z + s.here->z, land) || InPit(x + s.here->x, z + s.here->z) > -30.0f) { // Dran fits down no pit
        return false;
    }
    height = land;
    return true;
}

float Rebuilt(int map) {
    if (map < 0 || map > 3 || SaveData == nullptr) {
        return 0.0f;
    }
    const SV_GEORAMA_DATA *kept = SaveData->GetGrdData(map);
    const bool             now = map == MapNo && map == NowEditMap; // the save has it when he leaves the town
    const int              wishes = now ? EditPartsInfo.parts_max : kept != nullptr ? kept->request_count : 0;
    int                    met = 0;
    for (int i = 0; i < std::min(wishes, 24); i++) {
        met += (now ? EditPartsInfo.request[i] : kept->request_complete[i]) != 0;
    }
    return wishes > 0 ? static_cast<float>(met) / static_cast<float>(std::min(wishes, 24)) : 0.0f;
}

static bool dran_by = false;
void DranBy(bool by) { dran_by = by; }
bool DranIsBy() { return dran_by; }

bool AtHand() { return s.door != nullptr || ChestNear() || FolkNear(); }

void Flying(bool flying) {
    s.flying = flying ? 2 : 0;
    walk[0].outside = walk[0].outside && !flying;
}

bool Travel(bool pressed) {
    if (Here() == nullptr || s.flying == 0) {
        return false;
    }
    for (const Door &door : kSkyDoors) {
        if (std::hypot(Chara->pos[0] + s.here->x - door.x, Chara->pos[2] + s.here->z - door.z) < door.radius && Chara->pos[1] > door.from_height) {
            if (!Open(door.map)) {
                if (door.map == kSkyDoors[0].map) { // the moon is no secret to give away
                    TurnBack(door.map);
                }
                continue;
            }
            s.door = &door;
            if (pressed && !s.gone) {
                Go(door.map, false);
            }
            return true;
        }
    }
    return false;
}

bool Gate(int event, bool leads) {
    if (event == 1 && MapNo == kBrownboo && EdInteriorFlag == 0 && LandReady()) {
        if (leads && !s.gone) {
            ComeUp();
        }
        return true;
    }
    return event == 1 && s.here != nullptr && MapNo < TOWN_COUNT && EdInteriorFlag == 0; // program 1 of each town's event.stb
}

void Sail(int map) { Go(map, false); }

bool Crossed() { return s.crossed; }

void Settle(int slot, float *rgb) {
    struct Past {
        float last[3]{}, from[3]{};
        int   town = -1;
    };
    static std::array<Past, 96> past;
    Past                       &p = past[slot];
    if (s.here != nullptr && p.town != s.here->map) {
        std::copy_n(p.last, 3, p.from);
        p.town = s.here->map;
    }
    const float t = static_cast<float>(look.settling) / kSettle, w = t * t * (3.0f - 2.0f * t);
    for (int c = 0; c < 3; c++) {
        p.last[c] = rgb[c] += (p.from[c] - rgb[c]) * w;
    }
}

} // namespace openworld
} // namespace dc::game
