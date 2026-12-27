// Ride Dran: once he is freed in Divine Beast Cave, Dran rests in Norune. X beside him climbs on; the left stick flies
// him the way the camera looks, X climbs, Circle descends, R1 goes faster, Square lands where there is room for both.
//
// He is the model and motions of the Norune scene where he is freed (gedit/e01/chara/e21c12a.chr): it stands, lies down and
// shivers, where the boss's own (dun/monstor/c12a) only fights. He never runs into the town: a map of how high its
// drawn models stand (ground, roofs, trees; `Town`) keeps him above whatever is under and ahead of him. Riding replaces
// Toan's whole walking step (editloop.cpp MoveChara), so no talk, door, jump or fall happens in the air.
// Dran's Horn is an item the original game has and never gives: Dran gives it before the first ride. Put on Toan in a town's
// item menu, it calls Dran to him from wherever he is, to any town: down beside him, or on the wing where no ground is level.
// A place chosen on the menu's world map while they fly is where he takes Toan (Carry): away over the land, and in over the
// other town, where the player has him again. On foot the map is the game's own.
// KZ_DRAN_LOG=1 prints what he does.
#include "dran_ride.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <numbers>
#include <random>
#include <string_view>
#include <utility>
#include <vector>

#include <libvu0.h>

#include "camerafollow.hpp"
#include "character.hpp"
#include "collision.hpp"
#include "data/data_read.hpp"
#include "dataalloc.hpp"
#include "dataread.hpp"
#include "dngstatusdata.hpp"
#include "dungeon.h"
#include "ebattle.hpp"
#include "edit.hpp"
#include "editground.hpp"
#include "editloop.hpp"
#include "editloop3.hpp"
#include "editmapscript.hpp"
#include "frame.hpp"
#include "frameattr.hpp"
#include "gamepad.hpp"
#include "gameutil.hpp"
#include "localize/localize.hpp"
#include "main.hpp"
#include "mapparts.hpp"
#include "mglib.hpp"
#include "platform/png_image.hpp"
#include "render/draw3d.hpp"
#include "render/texture_registry.hpp"
#include "runscript.hpp"
#include "savedata.hpp"
#include "snd.hpp"
#include "sound_effect.h"
#include "stockitem.hpp"
#include "texture.hpp"
#include "ui/framework.hpp"

namespace dc::game {

const render::Draw3DVisual *FrameBuiltVisual(CFrame *frame); // visualvu1.cpp (Modern Movement)

namespace dranride {

namespace {

constexpr float kPi = std::numbers::pi_v<float>;
constexpr int   kFreed = 100;  // the story counter (game int flag 0) once Divine Beast Cave is done
constexpr int   kBlock = 67;   // texture block, free in Norune (villagers 50-63, Farmyard 64-66, Companions 68-71)
constexpr float kScale = 1.0f; // of the boss's size
constexpr std::array<float, 3> kHome = {-520.0f, 580.0f, 2.4f}; // the meadow beside the Mayor's mound: x, z, heading

// His motions (e21c12a.cfg: fly, lie, a landing from the air to standing, stand, shiver, rear up, roar) and Toan's: standing,
// the jump Modern Movement's town jump plays, and sitting (gedit/e03/chara/e228c01d.chr, its KEY_START is 200).
enum : int { kFlap = 0, kLie = 2, kLand = 3, kStand = 4, kShiver = 6, kRearUp = 7, kRoar = 8 };
constexpr float kTouch = 120.0f, kLanded = 149.0f; // of kLand: his feet reach the ground; he stands
constexpr float kBlend = 0.04f;                    // of a motion into the next a frame: he lies down and gets up slowly
enum : int { kStill = 0, kJump = 8, kSit = 200, kSitLoop = 202 };

constexpr float kCruise = 3.6f;     // a frame; Toan runs 1.6
constexpr float kBoost = 6.5f;
constexpr float kTurn = 0.035f;     // radians a frame at most
constexpr float kClimb = 1.5f;
constexpr float kDive = 1.9f;
constexpr float kClear = 18.0f;     // his feet stay this far over ground and roofs
constexpr float kCeiling = 420.0f;  // over the town's ground where he rests
constexpr float kEdge = 180.0f;     // he turns along the end of the land this far from it
constexpr float kFootprint = 30.0f; // half his length on the ground
constexpr float kFur = 8.0f;        // Toan keeps this far out from his bones
constexpr float kReach = 14.0f;     // and climbs on from this far out
constexpr float kAside = 42.0f;     // he gets down this far to the side of his middle, clear of him lying
// Getting on: he lies down; Toan hops onto his flank, then onto his back, and sits. Getting off: he lies down again and
// Toan jumps down beside him.
constexpr int   kLower = 10, kHop = 16, kPause = 5, kSettle = 10;
constexpr int   kMountFrames = kLower + kHop + kPause + kHop + kSettle;
constexpr int   kLetDown = 24; // frames he lies down before Toan jumps off
constexpr int   kLiftFrames = 70;

enum Posture { kStanding, kLying };
enum Mode { kRest, kMount, kLift, kFly, kDescend, kDismount, kCome, kDepart, kArrive }; // kCome: to Toan, called with the horn; the last two: on the way to another place

constexpr bool kCoop = false; // true in co-op (coop/): every copy must do the same on the same tick

struct Dran {
    bool           loaded = false;
    bool           placed = false; // put on the ground once the town's map has it
    Mode           mode = kRest;
    int            t = 0; // frames in this mode
    float          pos[3]{};
    float          yaw = 0, pitch = 0, bank = 0;
    float          speed = 0, rise = 0;
    float          from[3]{}, to[3]{}; // Toan's way on and off
    bool           near = false;       // Toan stands where he can climb on
    int            refuse = 0;         // frames left of "no room to land"
    bool           gift = false;       // the horn was just given: its scene is to run
    bool           blown = false;      // the horn was blown, the item menu is closing
    bool           called = false;     // he comes to Toan, who gets on as he lands
    float          face = 0;           // called: how he stands beside Toan
    bool           hover = false;      // called: no level ground there, so he stays on the wing and Toan jumps up
    int            bound = -1;         // the place chosen on the world map
    bool           fading = false;     // leaving for it: the picture goes black
    int            arrive = -1;        // the town he comes to with Toan
    int            waited = 0;         // frames behind the black there
    int            look_rest = 0;      // frames since the player turned the camera
    float          saddle[3]{};        // where Toan sits
    bool           aboard[6]{};        // co-op: who sits behind him
    float          beat = 0;           // the flap's or the landing's last time, for its sound
    int            down = 0;           // getting off: the frame his landing ended, or 0
    float          lo[2]{}, hi[2]{};   // round his bones as he stands or lies now, in his frame: across (right), along (ahead)
    float          top = 0.0f;         // and how high over his feet
    Posture        posture = kStanding;
    int            act = kStand;       // the motion he does at rest
    float          breath = 0;         // 0 to 1, in and out
    int            wait = 0;           // frames until he does something else
    std::minstd_rand dice{20011214};
    int            motion = -1;        // how his model stands: the motion, how it goes and its MOTION_STATE up to the camera
    int            going = 0;
    std::array<std::byte, offsetof(MOTION_STATE, camera)> pose{};
} s;

struct Body { // his model
    CDataAlloc2<1> buffer{-1};
    CCharacter     chara;
    bool           loaded = false;
    std::vector<CFrame *> bones; // what Toan keeps out of
} body;

bool Log() {
    static const bool on = std::getenv("KZ_DRAN_LOG") != nullptr;
    return on;
}

// ---- How high the town stands ------------------------------------------------------------------------------------

constexpr float kCell = 8.0f;
constexpr int   kSide = 320; // cells across, centred on the town's origin
constexpr float kNone = -1.0e9f;
constexpr float kSlab = -60.0f; // the flat slab under the whole map, past the hills too, is lower than this: not land

struct Scanned {
    const CFrame *frame = nullptr; // null: not read yet
    float         pos[3]{};
    float         turn = 0;
};

struct Town {
    std::vector<float>       top;
    std::array<Scanned, 192> part{}; // the 128 placed ones, then the 64 fixed ones
} s_town;

void ClearTown() {
    s_town.top.assign(static_cast<std::size_t>(kSide) * kSide, kNone);
    s_town.part = {};
}

int CellOf(float v) { return static_cast<int>(std::floor(v / kCell)) + kSide / 2; }

float Top(float x, float z) {
    const int i = CellOf(x), k = CellOf(z);
    if (i < 0 || k < 0 || i >= kSide || k >= kSide) {
        return kNone;
    }
    const float top = s_town.top[static_cast<std::size_t>(k) * kSide + i];
    if (top > kSlab) {
        return top;
    }
    // A Georama plot's bare ground is no part of the town's: the grid knows its height.
    return pEditGround->GetAreaCode(x, 0.0f, z) >= 0 ? pEditGround->GetAlt(x, 0.0f, z) : kNone;
}

// The highest thing within `radius`.
float TopAround(float x, float z, float radius) {
    float best = Top(x, z);
    for (float dx = -radius; dx <= radius; dx += kCell) {
        for (float dz = -radius; dz <= radius; dz += kCell) {
            best = std::max(best, Top(x + dx, z + dz));
        }
    }
    return best;
}

void Raise(const float *p) {
    const int i = CellOf(p[0]), k = CellOf(p[2]);
    if (i >= 0 && k >= 0 && i < kSide && k < kSide) {
        float &top = s_town.top[static_cast<std::size_t>(k) * kSide + i];
        top = std::max(top, p[1]);
    }
}

// Points all over the triangle, closer together than the cells.
void RaiseTriangle(const float a[3], const float b[3], const float c[3]) {
    const auto flat = [](const float *p, const float *q) { return std::hypot(p[0] - q[0], p[2] - q[2]); };
    const int  n = std::clamp(static_cast<int>(std::max({flat(a, b), flat(b, c), flat(c, a)}) / (kCell * 0.7f)) + 1, 1, 400);
    for (int u = 0; u <= n; u++) {
        for (int v = 0; u + v <= n; v++) {
            const float fu = static_cast<float>(u) / n, fv = static_cast<float>(v) / n, fw = 1.0f - fu - fv;
            const float p[3] = {a[0] * fw + b[0] * fu + c[0] * fv, a[1] * fw + b[1] * fu + c[1] * fv, a[2] * fw + b[2] * fu + c[2] * fv};
            Raise(p);
        }
    }
}

// The drawn triangles of a frame and its children. Returns whether any of its models was built.
bool ReadFrame(CFrame *frame) {
    bool                       any = false;
    const short                on = frame->attr.draw_on;
    const std::string_view     name(frame->name, strnlen(frame->name, 32));
    bool                       solid = (on & 1) != 0;
    for (std::string_view skip : {"light", "effect", "kage", "func_"}) {
        solid = solid && name.find(skip) == std::string_view::npos;
    }
    const render::Draw3DVisual *built = solid ? FrameBuiltVisual(frame) : nullptr;
    if (built != nullptr && !built->solid_indices.empty()) {
        any = true;
        sceVu0FMATRIX world;
        frame->GetLWMatrix(world);
        const auto &index = built->solid_indices;
        for (std::size_t i = 0; i + 2 < index.size(); i += 3) {
            sceVu0FVECTOR v[3];
            bool          valid = true;
            for (int c = 0; c < 3 && valid; c++) {
                valid = index[i + c] < built->vertices.size();
                if (valid) {
                    const float  *p = built->vertices[index[i + c]].position;
                    sceVu0FVECTOR at = {p[0], p[1], p[2], 1.0f};
                    sceVu0ApplyMatrix(v[c], world, at);
                }
            }
            if (valid) {
                RaiseTriangle(v[0], v[1], v[2]);
            }
        }
    }
    if (on & 2) {
        return any;
    }
    for (CFrame *child = frame->child; child != nullptr; child = child->brother) {
        any = ReadFrame(child) || any;
    }
    return any;
}

// Keeps the map up to date, one part a frame: a part's model is there to read once the game has drawn it, and a part
// Georama moved or took away starts the map again.
void ReadTown(bool all = false) {
    const auto at = [](int i) -> CMapParts & { return i < 128 ? pEditGround->parts[i] : pEditGround->fixed_parts[i - 128]; };
    for (int i = 0; i < 192; i++) {
        const Scanned &was = s_town.part[i];
        CMapParts     &part = at(i);
        if (was.frame != nullptr && (part.handle < 0 || part.frame[0] != was.frame || part.rotation.y != was.turn ||
                                     std::memcmp(part.pos, was.pos, sizeof(was.pos)) != 0)) {
            ClearTown();
            break;
        }
    }
    static int next = 0;
    for (int tries = 0; tries < 192; tries++) {
        next = (next + 1) % 192;
        CMapParts &part = at(next);
        if (part.handle < 0 || part.frame[0] == nullptr || s_town.part[next].frame != nullptr) {
            continue;
        }
        for (CFrame *lod : part.frame) {
            if (lod == nullptr) {
                continue;
            }
            lod->SetPosition(part.pos);
            lod->SetRotation(part.rotation.x, part.rotation.y, part.rotation.z);
            if (ReadFrame(lod)) {
                Scanned &now = s_town.part[next];
                now.frame = part.frame[0];
                now.turn = part.rotation.y;
                std::memcpy(now.pos, part.pos, sizeof(now.pos));
                if (!kCoop && !all) {
                    return;
                }
                break;
            }
        }
    }
}

// ---- Where he can fly and land -----------------------------------------------------------------------------------

bool OverLand(float x, float z) {
    for (int way = 0; way < 8; way++) {
        const float a = way * kPi / 4.0f;
        if (TopAround(x + kEdge * std::sin(a), z + kEdge * std::cos(a), kCell) == kNone) {
            return false;
        }
    }
    return true;
}

// The floor Toan would stand on at (x, z), near height y.
bool Floor(float x, float y, float z, float &out) {
    static std::vector<CCPoly> polys(1200);
    CBoxVu0                    box;
    box.min[0] = x - 1.0f, box.min[1] = y - 40.0f, box.min[2] = z - 1.0f, box.min[3] = 1.0f;
    box.max[0] = x + 1.0f, box.max[1] = y + 20.0f, box.max[2] = z + 1.0f, box.max[3] = 1.0f;
    const int     count = std::min(pEditGround->PickUpPoly(polys.data(), box, 0), static_cast<int>(polys.size()));
    sceVu0FVECTOR from = {x, y + 10.0f, z, 1.0f}, hit{};
    if (count <= 0 || CheckHitVertical(polys.data(), count, from, -40.0f, hit, 0) < 0) {
        return false;
    }
    out = hit[1];
    return true;
}

bool Wet(float x, float y, float z) {
    const CMapParts *part = pEditGround->GetAreaCode(x, y, z) >= 0 ? pEditGround->GetParts(x, y, z) : nullptr;
    return part != nullptr && (part->subtype == MAP_PARTS_SUBTYPE_RIVER || part->subtype == MAP_PARTS_SUBTYPE_LAKE);
}

// Room for him, level and dry, with a place beside him for Toan to step down to.
bool CanLand(float x, float z, float yaw, float &ground, float step[3]) {
    ground = Top(x, z);
    if (ground == kNone || Wet(x, ground, z)) {
        return false;
    }
    for (float dx = -kFootprint; dx <= kFootprint; dx += kCell) {
        for (float dz = -kFootprint; dz <= kFootprint; dz += kCell) {
            if (std::fabs(Top(x + dx, z + dz) - ground) > 10.0f) {
                return false;
            }
        }
    }
    float floor = 0.0f;
    if (!Floor(x, ground, z, floor) || std::fabs(floor - ground) > 4.0f) {
        return false;
    }
    sceVu0FVECTOR eye{};
    EdMoveCharaInfo.camera->GetPos(eye);
    const float seen = (eye[0] - x) * std::cos(yaw) - (eye[2] - z) * std::sin(yaw) >= 0.0f ? 1.0f : -1.0f; // the side the player sees
    for (const float side : {seen, -seen}) {
        const float sx = x + side * kAside * std::cos(yaw), sz = z - side * kAside * std::sin(yaw);
        if (std::fabs(Top(sx, sz) - ground) < 6.0f && !Wet(sx, ground, sz) && Floor(sx, ground, sz, floor) && std::fabs(floor - ground) < 6.0f) {
            step[0] = sx, step[1] = floor, step[2] = sz;
            return true;
        }
    }
    return false;
}

// ---- Dran and his rider ------------------------------------------------------------------------------------------

void Enter(Mode mode) {
    if (Log()) {
        std::fprintf(stderr, "dran: mode %d -> %d at %.0f %.0f %.0f (ground %.0f)\n", s.mode, mode, s.pos[0], s.pos[1], s.pos[2], Top(s.pos[0], s.pos[2]));
    }
    s.mode = mode;
    s.t = 0;
}

// Toan sits by the pose of his back, so it belongs to the game's state, not to the model: a friend who joins in mid-air
// has a model of his own that must stand just the same.
MOTION_STATE *PoseOf(int motion) {
    int             index = 0;
    tagMOTION_TYPE *set = body.chara.GetMotionParam(motion, &index, nullptr, nullptr, nullptr);
    return set != nullptr ? &set->state : nullptr;
}

void TakePose() {
    if (MOTION_STATE *state = PoseOf(s.motion); state != nullptr) {
        body.chara.motion_no = s.motion, body.chara.motion_state = s.going;
        std::memcpy(static_cast<void *>(state), s.pose.data(), s.pose.size());
    }
}

void StepPose() {
    body.chara.Step();
    s.motion = body.chara.motion_no, s.going = body.chara.motion_state;
    if (const MOTION_STATE *state = PoseOf(s.motion); state != nullptr) {
        std::memcpy(s.pose.data(), state, s.pose.size());
    }
}

void Place() {
    sceVu0FVECTOR at = {s.pos[0], s.pos[1], s.pos[2], 1.0f};
    body.chara.SetPosition(at);
    body.chara.SetRotation(s.pitch, s.yaw, s.bank);
}

// Where Toan's feet go for him to sit on Dran's back: his sitting motion has his hips 7 over his feet and 4.6 behind.
// His model where he is, its bones as the motion has them now.
CFrame *Posed() {
    body.chara.frame->SetScale(kScale, kScale, kScale);
    body.chara.frame->SetRotation(s.pitch, s.yaw, s.bank);
    body.chara.frame->SetPosition(s.pos[0], s.pos[1], s.pos[2]);
    return body.chara.frame;
}

void Saddle(float out[3]) {
    char    name[] = "spine";
    CFrame *spine = Posed()->SearchFrame(name);
    sceVu0FVECTOR origin = {0.0f, 0.0f, 0.0f, 1.0f}, back{};
    (spine != nullptr ? spine : body.chara.frame)->GetWorldPosition(back, origin);
    sceVu0FMATRIX frame;
    body.chara.frame->GetLWMatrix(frame);
    constexpr float kUp = 18.0f; // the fur over the spine, less his hips' height
    constexpr float kAhead = 4.6f;
    for (int i = 0; i < 3; i++) {
        out[i] = back[i] + (frame[1][i] * kUp + frame[2][i] * kAhead) / kScale;
    }
}

// Round his bones as he stands or lies now (head, neck, back, tail, feet), in his frame, his fur added.
void Bound() {
    Posed();
    const float sn = std::sin(s.yaw), cs = std::cos(s.yaw);
    s.lo[0] = s.lo[1] = 1e9f, s.hi[0] = s.hi[1] = -1e9f, s.top = 0.0f;
    for (CFrame *bone : body.bones) {
        sceVu0FVECTOR origin = {0.0f, 0.0f, 0.0f, 1.0f}, at{};
        bone->GetWorldPosition(at, origin);
        const float dx = at[0] - s.pos[0], dz = at[2] - s.pos[2], local[2] = {dx * cs - dz * sn, dx * sn + dz * cs};
        for (int i = 0; i < 2; i++) {
            s.lo[i] = std::min(s.lo[i], local[i] - kFur), s.hi[i] = std::max(s.hi[i], local[i] + kFur);
        }
        s.top = std::max(s.top, at[1] - s.pos[1] + kFur);
    }
}

// Toan's sitting motions, as Modern Movement's chairs put them on him.
bool SitMotions(CCharacter *chara) {
    if (chara->motion[1] != nullptr && chara->motion_start[1] == kSit) {
        return true;
    }
    static CDataAlloc2<1> arena{-1};
    char                  path[] = "gedit/e03/chara/e228c01d.chr", cfg[] = "e228c01d.cfg";
    SetDataBuffer(&arena, 0x10000);
    if (LoadFile2(path, read_buffer, nullptr, 0) != 0) {
        chara->LoadPackData2(read_buffer, cfg, &arena, 8, &arena, 0);
    }
    return chara->motion[1] != nullptr && chara->motion_start[1] == kSit;
}

void StepToan(const float at[3], float yaw, float pitch, float bank, int motion) {
    auto *toan = static_cast<CMainChara *>(Chara);
    if (motion == kSitLoop && !SitMotions(toan)) {
        motion = kStill;
    }
    toan->SetMotion(motion, motion == kJump ? 2 : 0);
    toan->SetVelocity(CVector3_f_(0.0f, 0.0f, 0.0f));
    toan->move_info.landed = 0;
    toan->FootSoundEnable(0);
    sceVu0FVECTOR pos = {at[0], at[1], at[2], 1.0f};
    toan->SetPosition(pos);
    toan->SetRotation(pitch, yaw, bank);
    toan->Step();
    toan->ShadowStep();
    toan->ClothStep(0);
}

// The camera round him: its angle, how far off and how high over what it looks at.
void Film(float angle, float distance, float height) {
    CCameraFollow *camera = EdMoveCharaInfo.camera;
    camera->FollowOn();
    camera->SetFollow(s.pos[0], s.pos[1] + 43.0f, s.pos[2]);
    camera->SetAngleSoon(std::remainder(angle, 2.0f * kPi));
    camera->SetDistance(distance);
    camera->SetHeight(height);
}

void StepCamera() {
    if (s.mode == kArrive) { // Glide sees to it
        return;
    }
    if (s.mode == kDepart) { // round behind him and a little to the side, then left behind
        CCameraFollow *camera = EdMoveCharaInfo.camera;
        const float    side = std::remainder(camera->GetAngle() - s.yaw - kPi, 2.0f * kPi) < 0.0f ? -0.45f : 0.45f;
        const float    round = std::remainder(s.yaw + kPi + side - camera->GetAngle(), 2.0f * kPi), late = std::max(0.0f, s.t - 40.0f);
        Film(camera->GetAngle() + std::clamp(round * 0.035f, -0.05f, 0.05f), camera->GetDistance() + std::min(late * 0.06f, 5.0f),
             camera->GetHeight() + (25.0f - camera->GetHeight()) * 0.03f);
        return;
    }
    const bool locked = EdMoveCharaInfo.key_lock != 0;
    if (s.mode == kMount || s.mode == kLift) {
        EdMoveCharaInfo.camera->AddHeight((70.0f - EdMoveCharaInfo.camera->GetHeight()) * 0.04f);
    }
    if (s.mode == kDismount && s.down != 0) { // round to the side Toan gets down on, so the town's camera starts out behind him
        CCameraFollow *camera = EdMoveCharaInfo.camera;
        const float    side = std::atan2(s.pos[0] - s.to[0], s.pos[2] - s.to[2]); // the camera's angle is the way it looks
        camera->AddAngle(std::clamp(std::remainder(side - camera->GetAngle(), 2.0f * kPi) * 0.06f, -0.05f, 0.05f));
        camera->AddHeight((40.0f - camera->GetHeight()) * 0.05f);
    }
    Watch(EdMoveCharaInfo.camera, locked ? 0.0f : EdGetRXf(1), locked ? 0.0f : EdGetRYf(1), s.look_rest);
}

void Fly() {
    const bool     locked = EdMoveCharaInfo.key_lock != 0;
    CCameraFollow *camera = EdMoveCharaInfo.camera;
    const float    lx = locked ? 0.0f : EdGetLXf(1), ly = locked ? 0.0f : EdGetLYf(1);
    const float    stick = std::min(1.0f, std::hypot(lx, ly));
    const float    look = camera->GetAngleH();
    float          turn = 0.0f;
    if (stick > 0.1f) {
        const float want = std::atan2(lx * std::cos(look) + ly * std::sin(look), ly * std::cos(look) - lx * std::sin(look));
        turn = std::clamp(std::remainder(want - s.yaw, 2.0f * kPi) * 0.06f, -kTurn, kTurn);
    }
    s.yaw = std::remainder(s.yaw + turn, 2.0f * kPi);
    const bool boost = !locked && EdPadOn(PAD_R1, 1) != 0;
    s.speed += ((stick > 0.1f ? (boost ? kBoost : kCruise) * stick : 0.0f) - s.speed) * 0.03f;

    const bool up = !locked && EdPadOn(PAD_CROSS, 1) != 0, down = !locked && EdPadOn(PAD_CIRCLE, 1) != 0;
    s.rise += ((up ? kClimb : 0.0f) - (down ? kDive : 0.0f) - s.rise) * 0.06f;

    // Along the end of the land, not past it.
    const float dx = std::sin(s.yaw) * s.speed, dz = std::cos(s.yaw) * s.speed;
    if (OverLand(s.pos[0] + dx, s.pos[2] + dz) || !OverLand(s.pos[0], s.pos[2])) {
        s.pos[0] += dx, s.pos[2] += dz;
    } else if (OverLand(s.pos[0] + dx, s.pos[2])) {
        s.pos[0] += dx;
    } else if (OverLand(s.pos[0], s.pos[2] + dz)) {
        s.pos[2] += dz;
    } else {
        s.speed *= 0.9f;
    }

    // Over whatever is under him and coming up: he is lifted in time, and never sinks into it.
    float ahead = kNone;
    for (float d = 0.0f; d <= 24.0f + 22.0f * s.speed; d += kCell) {
        ahead = std::max(ahead, TopAround(s.pos[0] + std::sin(s.yaw) * d, s.pos[2] + std::cos(s.yaw) * d, 2.0f * kCell));
    }
    const float low = ahead + kClear, high = Top(kHome[0], kHome[1]) + kCeiling;
    if (s.pos[1] + s.rise * 12.0f < low) {
        s.rise += (std::clamp((low - s.pos[1]) * 0.06f, 0.0f, 4.5f) - s.rise) * 0.15f;
    }
    const float ceiling = high > kSlab ? high : s.from[1] + kCeiling; // a town with no ground there: over where Toan got on
    if (s.pos[1] + s.rise * 12.0f > ceiling) {
        s.rise += (std::clamp((ceiling - s.pos[1]) * 0.05f, -kDive, 0.0f) - s.rise) * 0.15f;
    }
    s.pos[1] = std::max(s.pos[1] + s.rise, TopAround(s.pos[0], s.pos[2], kCell) + 3.0f);

    s.bank += (std::clamp(-turn * 14.0f, -0.45f, 0.45f) - s.bank) * 0.06f;
    s.pitch += (std::clamp(-s.rise * 0.16f + s.speed * 0.02f, -0.4f, 0.4f) - s.pitch) * 0.06f;
    body.chara.SetMotion(kFlap, 0, up || s.rise > 0.6f ? 0.32f : s.rise < -0.6f ? 0.12f : 0.22f);

    if (s.refuse > 0) {
        s.refuse--;
    }
    if (!locked && EdPadDown(PAD_SQUARE, 1) != 0) {
        float ground = 0.0f;
        if (CanLand(s.pos[0], s.pos[2], s.yaw, ground, s.to)) {
            s.refuse = 0;
            Enter(kDescend);
        } else {
            s.refuse = 120;
            SndSePlay(SE_HIT_NO_DAMAGE, -1, 0);
        }
    }
}

void Level(float by) {
    s.pitch -= s.pitch * by;
    s.bank -= s.bank * by;
}

// ---- Dran's Horn --------------------------------------------------------------------------------------------------
// Not in co-op: he has one place there, the same on every copy.

bool HasHorn() { return SaveData->GetDngStatus()->SearchItemIndexNo(kHorn) >= 0 || SaveData->GetStockItem()->SearchItem(kHorn) != 0; }

// The way the player looks at Toan.
float Look() {
    sceVu0FVECTOR eye{};
    EdMoveCharaInfo.camera->GetPos(eye);
    return std::atan2(Chara->pos[0] - eye[0], Chara->pos[2] - eye[2]);
}

// Where he comes down with Toan at his side (s.to, s.face): beyond Toan as the player looks, else as near to that as there is room.
bool Meet() {
    if (static_cast<CMainChara *>(Chara)->move_info.landed == 0) {
        return false;
    }
    const float look = Look();
    for (int i = 0; i < 16; i++) {
        const float a = look + (i % 2 != 0 ? 1.0f : -1.0f) * static_cast<float>((i + 1) / 2) * kPi / 8.0f;
        const float x = Chara->pos[0] + kAside * std::sin(a), z = Chara->pos[2] + kAside * std::cos(a);
        float       ground = 0.0f, step[3];
        if (CanLand(x, z, a + kPi / 2.0f, ground, step) && std::fabs(ground - Chara->pos[1]) < 10.0f) {
            s.to[0] = x, s.to[1] = ground, s.to[2] = z, s.face = a + kPi / 2.0f;
            s.hover = false;
            return true;
        }
    }
    constexpr float kUp = 40.0f; // as high as Toan jumps up to him
    float           best = Chara->pos[1] + kUp;
    s.hover = false;
    for (int i = 0; i < 16; i++) { // a hillside, a wood: where the least stands in his way
        const float a = look + i * kPi / 8.0f, x = Chara->pos[0] + kAside * std::sin(a), z = Chara->pos[2] + kAside * std::cos(a);
        if (const float top = TopAround(x, z, kCell) + 6.0f; top > kSlab && top < best) {
            best = top;
            s.to[0] = x, s.to[1] = std::max(top, Chara->pos[1]), s.to[2] = z, s.face = a + kPi / 2.0f;
            s.hover = true;
        }
    }
    return s.hover;
}

// Flies him down to s.to; the towns' roofs stay under him.
void Come() {
    const float dx = s.to[0] - s.pos[0], dz = s.to[2] - s.pos[2], left = std::hypot(dx, dz);
    const float turn = std::remainder((left > 30.0f ? std::atan2(dx, dz) : s.face) - s.yaw, 2.0f * kPi);
    s.yaw += std::clamp(turn * 0.08f, -0.06f, 0.06f);
    s.speed += (std::clamp(left * 0.05f, 1.2f, kBoost) - s.speed) * 0.08f;
    if (left > 0.01f) {
        const float go = std::min(1.0f, s.speed / left);
        s.pos[0] += dx * go, s.pos[2] += dz * go;
    }
    const float over = std::max(s.to[1] + 30.0f + std::min(left * 0.4f, 200.0f), TopAround(s.pos[0], s.pos[2], kFootprint) + kClear);
    s.pos[1] += (over - s.pos[1]) * 0.05f;
    body.chara.SetMotion(kFlap, 0, 0.25f);
    Level(0.1f);
    if (left < 1.0f && std::fabs(turn) < 0.1f) {
        s.rise = 0.0f;
        Enter(kDescend);
    }
}

// What he does with himself: he stands breathing, now and then shivers his fur or rears up for a roar, and lies down
// for a while. The once-only motions go back to standing when they end.
void Idle() {
    const auto some = [](int low, int high) { return std::uniform_int_distribution<int>(low, high)(s.dice); }; // frames
    const bool ended = body.chara.motion_no == s.act && body.chara.motion_state == 3;
    if (s.act == kRearUp && ended) {
        s.act = kRoar;
    } else if ((s.act == kShiver || s.act == kRoar) && ended) {
        s.act = kStand;
    }
    body.chara.SetMotion(s.act, s.act == kStand || s.act == kLie ? 0 : 2);
    if (--s.wait > 0) {
        return;
    }
    const int chance = some(0, 99);
    if (s.posture == kLying) {
        s.posture = kStanding, s.act = kStand, s.wait = some(700, 1400);
    } else if (chance < 30) {
        s.posture = kLying, s.act = kLie, s.wait = some(1500, 3600);
    } else if (chance < 80) {
        s.act = kShiver, s.wait = some(500, 1100);
    } else {
        s.act = kRearUp, s.wait = some(700, 1300);
    }
    if (Log()) {
        std::fprintf(stderr, "dran: rest motion %d for %d\n", s.act, s.wait);
    }
}

bool LoadBody() {
    SetDataBuffer(&body.buffer, 0x20000);
    body.chara.Initialize();
    char path[] = "gedit/e01/chara/e21c12a.chr", info[] = "e21c12a.cfg";
    LoadFile(path, read_buffer, nullptr);
    body.chara.LoadPackData2(read_buffer, info, &body.buffer, kBlock, &body.buffer, 0);
    if (body.chara.frame == nullptr) {
        std::fprintf(stderr, "dran: %s failed to load\n", path);
        return false;
    }
    body.chara.motion_type.state.blend_step = kBlend;
    body.bones.clear();
    for (const char *bone : {"face", "jow", "neck", "spine", "hip", "tail_1", "tail_2", "r_arm3", "l_arm3", "r_leg4", "l_leg4", "r_leg1", "l_leg1"}) {
        char name[16];
        std::snprintf(name, sizeof(name), "%s", bone);
        if (CFrame *frame = body.chara.frame->SearchFrame(name); frame != nullptr) {
            body.bones.push_back(frame);
        }
    }
    CFrameAttr attr;
    attr.clip_enable = false;
    attr.fog_enable = true;
    body.chara.frame->SetAttr(attr, 1, 4);
    body.chara.SetScale(kScale, kScale, kScale);
    return body.loaded = true;
}

// The horn was blown and the menu is shut.
void Call() {
    if (Log()) {
        std::fprintf(stderr, "dran: the horn at %.0f %.0f %.0f, top %.0f\n", Chara->pos[0], Chara->pos[1], Chara->pos[2], Top(Chara->pos[0], Chara->pos[2]));
    }
    if ((!s.near && !Meet()) || (!body.loaded && !LoadBody())) {
        s.refuse = 120;
        SndSePlay(SE_HIT_NO_DAMAGE, -1, 0);
        return;
    }
    std::copy_n(Chara->pos, 3, s.from);
    s.speed = s.rise = 0.0f;
    s.look_rest = 0;
    s.bound = -1;
    if (s.near) {
        s.hover = false;
        Enter(kMount);
        return;
    }
    SitMotions(static_cast<CMainChara *>(Chara));
    // From where he rests, or from ahead of the player: never farther than he flies in a few seconds.
    constexpr float kFar = 500.0f, kHigh = 180.0f;
    const float     dx = s.pos[0] - s.to[0], dz = s.pos[2] - s.to[2];
    if (!s.placed || std::hypot(dx, dz) > kFar) {
        const float way = s.placed ? std::atan2(dx, dz) : Look() + 0.5f;
        s.pos[0] = s.to[0] + kFar * std::sin(way), s.pos[2] = s.to[2] + kFar * std::cos(way);
        s.pos[1] = std::max(s.to[1] + kHigh, TopAround(s.pos[0], s.pos[2], kFootprint) + kClear);
        s.yaw = std::remainder(way + kPi, 2.0f * kPi), s.pitch = s.bank = 0.0f;
    }
    if (!s.loaded) {
        s.motion = -1; // a model just read
    }
    s.loaded = s.placed = s.called = true;
    Enter(kCome);
}

// ---- To another place on the map ------------------------------------------------------------------------------------

void Black(int frames) { EdFadeIn(frames, 0.0f, 0.0f, 0.0f); } // under 0: black till it is called again

// Up and away, the camera falling behind him. Cross goes on at once.
void Depart() {
    if (s.t == 1) {
        s.fading = false;
    }
    s.speed += (9.0f - s.speed) * 0.025f;
    s.rise += (2.6f - s.rise) * 0.03f;
    s.pos[0] += std::sin(s.yaw) * s.speed, s.pos[2] += std::cos(s.yaw) * s.speed;
    s.pos[1] = std::max(s.pos[1] + s.rise, TopAround(s.pos[0], s.pos[2], 2.0f * kCell) + kClear);
    s.bank -= s.bank * 0.06f;
    s.pitch += (-0.3f - s.pitch) * 0.04f;
    body.chara.SetMotion(kFlap, 0, 0.32f);
    if (!s.fading && (s.t > 150 || (s.t > 10 && EdPadDown(PAD_CROSS, 1) != 0))) {
        s.fading = true;
        EdFadeOut(45, 0.0f, 0.0f, 0.0f);
    }
}

// In a glide to over the place where they can get down (s.to), the camera coming round from ahead of him to behind.
constexpr float kGlide = 760.0f;

void Glide() {
    const float left = std::hypot(s.to[0] - s.pos[0], s.to[2] - s.pos[2]);
    const bool  skip = s.t > 10 && EdPadDown(PAD_CROSS, 1) != 0;
    const float go = skip ? left : std::min(left, std::clamp(left * 0.025f, 1.0f, 5.0f));
    s.speed = go;
    s.pos[0] += std::sin(s.yaw) * go, s.pos[2] += std::cos(s.yaw) * go;
    const float f = 1.0f - (left - go) / kGlide;
    const float over = std::max(s.to[1] + 75.0f + 200.0f * (1.0f - f), TopAround(s.pos[0], s.pos[2], kFootprint) + kClear);
    const float was = s.pos[1];
    s.pos[1] += (over - s.pos[1]) * (skip ? 1.0f : 0.06f);
    s.pitch += (std::clamp((was - s.pos[1]) * 0.12f, -0.3f, 0.3f) - s.pitch) * 0.06f;
    body.chara.SetMotion(kFlap, 0, 0.2f);
    const float round = f * f * (3.0f - 2.0f * f);
    Film(s.yaw + 0.5f + (kPi - 0.5f) * round, 260.0f - 95.0f * round, 10.0f + 60.0f * round);
    if (left - go < 1.0f) {
        s.pos[0] = s.to[0], s.pos[2] = s.to[2]; // still, right over it: Square lands there
        s.speed = s.rise = 0.0f;
        s.look_rest = 0;
        Enter(kFly);
    }
}

// Come to the town, behind the black: once it lets Toan walk, he is on Dran's back on the way in, to the nearest place with
// room to land ahead of where the town put him. A town with none, or with a scene to show, has him on foot as it always does.
void Arrive() {
    constexpr int kSettled = 12, kPatience = 90, kScene = 35; // towns let him walk by frame 12; one still busy at 35 has a scene to show
    const auto    leave = [] {
        if (Log()) {
            std::fprintf(stderr, "dran: to %d on foot after %d frames\n", MapNo, s.waited);
        }
        s.arrive = -1;
        Black(30);
    };
    if (MapNo != s.arrive || EdInteriorFlag != 0 || pEditGround == nullptr || Chara == nullptr || ++s.waited > (GameMode == ED_MODE_EVENT ? kScene : kPatience) || (!body.loaded && !LoadBody())) {
        return leave();
    }
    Black(-1);
    ReadTown(true);
    if (GameMode != ED_MODE_WALK || loop_counter < kSettled || static_cast<CMainChara *>(Chara)->move_info.landed == 0) {
        return;
    }
    EdMoveCharaInfo.camera = &MainCamera;
    const float yaw = Chara->rotation.y;
    float       step[3], ground = 0.0f;
    bool        room = false;
    for (float far = 60.0f; far <= 480.0f && !room; far += 30.0f) {
        for (int i = 0; i < 9 && !room; i++) { // ahead of him, to a right angle on each side
            const float a = yaw + (i % 2 != 0 ? 1.0f : -1.0f) * static_cast<float>((i + 1) / 2) * kPi / 8.0f;
            const float x = Chara->pos[0] + far * std::sin(a), z = Chara->pos[2] + far * std::cos(a);
            if ((room = CanLand(x, z, yaw, ground, step))) {
                s.to[0] = x, s.to[1] = ground, s.to[2] = z;
            }
        }
    }
    if (!room) {
        return s.waited > kPatience / 2 ? leave() : void(); // some of the town may not have been read yet
    }
    if (Log()) {
        std::fprintf(stderr, "dran: in over %d after %d frames, from %.0f %.0f to %.0f %.0f\n", MapNo, s.waited, Chara->pos[0], Chara->pos[2], s.to[0], s.to[2]);
    }
    s.arrive = s.bound = -1;
    s.hover = s.called = false;
    SitMotions(static_cast<CMainChara *>(Chara));
    std::copy_n(Chara->pos, 3, s.from);
    s.yaw = yaw, s.pitch = s.bank = s.rise = s.speed = 0.0f;
    s.pos[0] = s.to[0] - kGlide * std::sin(yaw), s.pos[2] = s.to[2] - kGlide * std::cos(yaw);
    s.pos[1] = std::max(s.to[1] + 275.0f, TopAround(s.pos[0], s.pos[2], kFootprint) + kClear);
    s.motion = -1;
    s.loaded = s.placed = true;
    Enter(kArrive);
    Film(yaw + 0.5f, 260.0f, 10.0f);
    MainCamera.Step(-1);
    Black(50);
}

} // namespace

bool Riding() { return s.mode != kRest; }

bool Mine() { return true; } // co-op (coop/): whether this screen is the rider's: the hints are his

void Watch(CCameraFollow *camera, float rx, float ry, int &rest) {
    camera->FollowOn();
    camera->SetFollow(s.pos[0], s.pos[1] + 43.0f, s.pos[2]);
    camera->AddDistance((165.0f + 10.0f * s.speed - camera->GetDistance()) * 0.05f);
    camera->SetHeight(std::clamp(camera->GetHeight() - ry, -65.0f, 150.0f));
    if (rx != 0.0f) {
        camera->AddAngle(-0.03f * rx);
    }
    rest = rx != 0.0f || ry != 0.0f ? 0 : rest + 1;
    // Left alone, it comes round behind him.
    if (rest > 60 && s.speed > 1.0f) {
        camera->AddAngle(std::clamp(std::remainder(s.yaw - kPi - camera->GetAngle(), 2.0f * kPi) * 0.03f, -0.02f, 0.02f));
    }
}

// The town's camera once it has moved: an arm through him stops in front of him, as Modern Camera's does at walls.
void CameraOut(CCamera *camera) {
    if (camera != static_cast<CCamera *>(EdMoveCharaInfo.camera) || !s.placed || !body.loaded || s.mode != kRest) {
        return;
    }
    constexpr float kGap = 4.0f, kNear = 12.0f;
    const float     sn = std::sin(s.yaw), cs = std::cos(s.yaw);
    const auto      local = [&](const float *p, float out[3]) {
        const float dx = p[0] - s.pos[0], dz = p[2] - s.pos[2];
        out[0] = dx * cs - dz * sn, out[1] = dx * sn + dz * cs, out[2] = p[1] - s.pos[1];
    };
    float a[3], b[3];
    local(camera->ref, a), local(camera->pos, b);
    // A little inside the box, so Toan standing against him (pushed out to its side) still looks from outside.
    const float lo[3] = {s.lo[0] + 2.0f, s.lo[1] + 2.0f, 0.0f}, hi[3] = {s.hi[0] - 2.0f, s.hi[1] - 2.0f, s.top};
    float       enter = 0.0f, leave = 1.0f;
    for (int i = 0; i < 3; i++) {
        const float d = b[i] - a[i];
        if (std::fabs(d) < 1e-6f) {
            if (a[i] < lo[i] || a[i] > hi[i]) {
                return;
            }
            continue;
        }
        const float t0 = (lo[i] - a[i]) / d, t1 = (hi[i] - a[i]) / d;
        enter = std::max(enter, std::min(t0, t1)), leave = std::min(leave, std::max(t0, t1));
        if (enter > leave) {
            return; // the arm misses him
        }
    }
    const float length = std::hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]);
    if (enter <= 0.0f || length < kNear) {
        return; // what it looks at is in him: nothing to stand in front of
    }
    // shortcut: pulls straight in, no tilt up over Toan as Modern Camera does; add one if close views look cramped.
    const float f = std::max(enter * length - kGap, kNear) / length;
    for (int i = 0; i < 3; i++) {
        camera->pos[i] = camera->ref[i] + (camera->pos[i] - camera->ref[i]) * f;
    }
}

bool Seat(int player, float pos[3], float rot[3]) {
    constexpr float kClimbOn = 130.0f, kApart = 9.0f;
    bool           &on = s.aboard[std::clamp(player, 0, 5)];
    if (!s.placed || s.mode == kRest || (s.mode == kMount && s.t * 2 < kMountFrames)) {
        return on = false;
    }
    on = on || (s.mode == kMount && std::hypot(pos[0] - s.pos[0], pos[2] - s.pos[2]) < kClimbOn && std::fabs(pos[1] - s.pos[1]) < 40.0f);
    if (!on) {
        return false;
    }
    const float back = kApart * static_cast<float>(1 + std::count(s.aboard, s.aboard + std::clamp(player, 0, 5), true));
    if (s.mode == kDismount) { // down beside Toan
        on = false;
        pos[0] = s.to[0] - back * std::sin(s.yaw), pos[1] = s.to[1] + 2.0f, pos[2] = s.to[2] - back * std::cos(s.yaw);
    } else {
        pos[0] = s.saddle[0] - back * std::sin(s.yaw) * std::cos(s.pitch), pos[1] = s.saddle[1] + back * std::sin(s.pitch), pos[2] = s.saddle[2] - back * std::cos(s.yaw) * std::cos(s.pitch);
    }
    rot[0] = s.pitch, rot[1] = s.yaw, rot[2] = s.bank;
    return true;
}

void TownLoad() {
    s.loaded = s.placed = s.near = body.loaded = false;
    s.mode = kRest;
    ClearTown();
    if (MapNo != TOWN_NORUNE || SaveData->GetGameIntFlag(0) < kFreed) {
        return;
    }
    if (!LoadBody()) {
        return;
    }
    s.pos[0] = kHome[0], s.pos[2] = kHome[1];
    s.yaw = kHome[2], s.pitch = s.bank = s.speed = s.rise = 0.0f, s.motion = -1;
    s.posture = kStanding, s.act = kStand, s.wait = 500;
    s.loaded = true;
}

void TownStep() {
    if (s.arrive >= 0) {
        Arrive();
    }
    if (!kCoop && !s.loaded && EdInteriorFlag == 0 && pEditGround != nullptr && HasHorn()) { // a town he may be called to
        ReadTown();
    }
    if (!s.loaded || EdInteriorFlag != 0 || pEditGround == nullptr || Chara == nullptr) {
        return;
    }
    if (!body.loaded && !LoadBody()) { // co-op: come into a game where he is
        return;
    }
    if (!kCoop || !s.placed || s.near || s.mode != kRest) {
        ReadTown();
    }
    if (!s.placed) {
        float floor = 0.0f;
        if (Top(s.pos[0], s.pos[2]) == kNone || !Floor(s.pos[0], Top(s.pos[0], s.pos[2]), s.pos[2], floor)) {
            return;
        }
        s.pos[1] = floor;
        s.placed = true;
        SitMotions(static_cast<CMainChara *>(Chara)); // a fifth of a second: now, behind the black, and not as he climbs on
        if (Log()) {
            std::fprintf(stderr, "dran: rests at %.0f %.1f %.0f\n", s.pos[0], s.pos[1], s.pos[2]);
        }
    }
    s.near = false;
    if (s.mode != kRest) {
        return;
    }
    TakePose();
    Idle();
    Level(0.1f);
    Place();
    const float breath = 1.0f + (s.posture == kLying ? 0.012f : 0.005f) * std::sin(2.0f * kPi * s.breath); // his loops are quite still
    s.breath = std::fmod(s.breath + (s.posture == kLying ? 0.004f : 0.006f), 1.0f);
    body.chara.SetScale(kScale, kScale * breath, kScale * (2.0f - breath));
    StepPose();

    // Toan walks round him, not through him: the box round his bones, in his frame.
    Bound();
    const float sn = std::sin(s.yaw), cs = std::cos(s.yaw), dx = Chara->pos[0] - s.pos[0], dz = Chara->pos[2] - s.pos[2];
    float       across = dx * cs - dz * sn, along = dx * sn + dz * cs;
    const float away = std::max({s.lo[0] - across, across - s.hi[0], s.lo[1] - along, along - s.hi[1]}); // how far out of it he is
    if (std::fabs(Chara->pos[1] - s.pos[1]) < 20.0f) {
        s.near = away < kReach && static_cast<CMainChara *>(Chara)->move_info.landed != 0;
        if (away < 0.0f) { // out by the nearest side
            const float out[4] = {across - s.lo[0], s.hi[0] - across, along - s.lo[1], s.hi[1] - along};
            const int   side = static_cast<int>(std::min_element(out, out + 4) - out);
            (side < 2 ? across : along) = side == 0 ? s.lo[0] : side == 1 ? s.hi[0] : side == 2 ? s.lo[1] : s.hi[1];
            sceVu0FVECTOR at = {s.pos[0] + across * cs + along * sn, Chara->pos[1], s.pos[2] - across * sn + along * cs, 1.0f};
            Chara->SetPosition(at);
        }
    }
}

void Blow() { s.blown = true; }

bool Blown() { return s.blown; }

bool Gives() { return std::exchange(s.gift, false); }

bool Scene() { return s.mode == kDepart || s.mode == kArrive; }

bool Carry(int map) {
    if (kCoop || (s.mode != kMount && s.mode != kLift && s.mode != kFly) || map == MapNo) {
        return false; // the game's own way there
    }
    s.bound = map;
    return true;
}

int Leaves() {
    if (s.mode != kDepart || !s.fading || EdFadeOutCheck() == 0 || s.bound < 0) {
        return -1;
    }
    s.arrive = s.bound < DUNGEON_MAP_BASE ? s.bound : -1;
    s.waited = 0;
    return std::exchange(s.bound, -1);
}

bool Ride() {
    if (s.mode == kRest && s.refuse > 0) {
        s.refuse--;
    }
    if (std::exchange(s.blown, false) && s.mode == kRest) {
        Call();
    }
    if (!s.placed || EdMoveCharaInfo.fishing != 0 || (!body.loaded && !LoadBody())) {
        return false;
    }
    if (s.mode == kRest) {
        if (!s.near || EdMoveCharaInfo.key_lock != 0 || EdMoveCharaInfo.acted || EdCheckViewMode() != 0 || EdPadDown(PAD_CROSS, 1) == 0) {
            return false;
        }
        if (!kCoop && !HasHorn()) { // before the first ride
            EdGetItem(kHorn, 1, 0);
            EventScriptSetItemGet(kHorn);
            s.gift = EdCheckItemOver() == 0; // a full bag: the game's menu to throw something away comes instead
            return true;
        }
        std::copy_n(Chara->pos, 3, s.from);
        s.speed = s.rise = 0.0f;
        s.look_rest = 0;
        s.bound = -1;
        Enter(kMount);
    }
    s.t++;
    TakePose();
    const float ground = s.hover ? s.to[1] : Top(s.pos[0], s.pos[2]);
    switch (s.mode) {
    case kMount: // he lies down for him
        body.chara.SetScale(kScale, kScale, kScale);
        s.hover ? body.chara.SetMotion(kFlap, 0, 0.22f) : body.chara.SetMotion(kLie, 0);
        if (s.t >= kMountFrames) {
            s.hover = false;
            Enter(kLift);
        }
        break;
    case kLift: // up on his feet with a beat of his wings, and he climbs
        body.chara.SetMotion(kFlap, 0, 0.32f);
        if (s.t > 12) {
            s.rise += (1.2f - s.rise) * 0.05f;
            s.pos[1] += s.rise;
        }
        if (s.t >= kLiftFrames) {
            Enter(kFly);
        }
        break;
    case kFly:
        Fly();
        if (s.bound >= 0 && s.mode == kFly) {
            Enter(kDepart);
        }
        break;
    case kDepart:
        Depart();
        break;
    case kArrive:
        Glide();
        break;
    case kCome:
        Come();
        break;
    case kDescend: {
        const float left = s.pos[1] - ground;
        s.speed *= 0.9f;
        s.rise += (-std::clamp(left * 0.04f, 0.35f, 2.0f) - s.rise) * 0.1f;
        s.pos[1] = std::max(ground, s.pos[1] + s.rise);
        body.chara.SetMotion(kFlap, 0, 0.18f); // his feet hang under him: down to the ground, he hovers just over it
        Level(0.08f);
        if (s.pos[1] <= ground) {
            float floor = ground;
            if (!s.hover) {
                Floor(s.pos[0], ground, s.pos[2], floor);
            }
            s.pos[1] = floor;
            s.down = 0;
            Enter(std::exchange(s.called, false) ? kMount : kDismount);
        }
        break;
    }
    case kDismount: { // his landing sets his feet down and stands him up; then he lies down to let Toan off
        const float now = body.chara.GetNowTime();
        if (s.down == 0 && body.chara.motion_no == kLand && now >= kLanded) {
            s.down = s.t;
        }
        body.chara.SetMotion(s.down == 0 ? kLand : kLie, s.down == 0 ? 2 : 0, s.down == 0 ? 0.45f : -1.0f);
        if (body.chara.motion_no == kLand && s.beat < kTouch && now >= kTouch) {
            SndSePlay(SE_RUSH_LOW_BUMP, -1, 0);
        }
        s.beat = now;
        Level(0.2f);
        break;
    }
    case kRest:
        break;
    }
    Place();
    StepPose();
    if (s.mode == kFly || s.mode == kLift || s.mode == kDescend || s.mode == kCome || s.hover || Scene()) { // a wing beat each time the flap comes round
        const float now = body.chara.GetNowTime();
        if (now < s.beat) {
            SndSePlay(SE_THROW, -1, 0);
        }
        s.beat = now;
    }

    float *saddle = s.saddle;
    Saddle(saddle);
    const float heading = s.yaw;
    // A hop of Toan's from a to b, f of the way: his jump's arc, its top `lift` over the straight line.
    const auto hop = [](const float *a, const float *b, float f, float lift, float out[3]) {
        for (int i = 0; i < 3; i++) {
            out[i] = a[i] + (b[i] - a[i]) * f;
        }
        out[1] += 4.0f * lift * f * (1.0f - f);
    };
    const auto facing = [](const float *a, const float *b) { return std::atan2(b[0] - a[0], b[2] - a[2]); };
    if (s.mode == kMount) {
        // His flank, halfway from where Toan stood to the saddle and half as high.
        const float flank[3] = {(s.from[0] + saddle[0]) * 0.5f, s.from[1] + (saddle[1] - s.from[1]) * 0.5f, (s.from[2] + saddle[2]) * 0.5f};
        const int   up = s.t - kLower, on = up - kHop - kPause, sit = on - kHop;
        float       at[3];
        if (up < 0) {
            StepToan(s.from, facing(s.from, flank), 0.0f, 0.0f, kStill);
        } else if (up < kHop) {
            hop(s.from, flank, (up + 1) / static_cast<float>(kHop), 7.0f, at);
            StepToan(at, facing(s.from, flank), 0.0f, 0.0f, kJump);
        } else if (on < 0) {
            StepToan(flank, facing(flank, saddle), 0.0f, 0.0f, kStill);
        } else if (on < kHop) {
            hop(flank, saddle, (on + 1) / static_cast<float>(kHop), 7.0f, at);
            StepToan(at, facing(flank, saddle), 0.0f, 0.0f, kJump);
        } else { // round to face ahead, and down into the saddle
            const float f = std::clamp((sit + 1) / static_cast<float>(kSettle), 0.0f, 1.0f), from = facing(flank, saddle);
            StepToan(saddle, from + std::remainder(heading - from, 2.0f * kPi) * f, 0.0f, 0.0f, kSitLoop);
        }
    } else if (s.mode == kDismount) {
        const int off = s.down == 0 ? -1 : s.t - s.down - kLetDown;
        float     at[3];
        if (s.down == 0) {
            StepToan(saddle, heading, s.pitch, s.bank, kSitLoop);
        } else if (off < 0) { // up on his feet on Dran's back, turned to where he jumps
            const float f = std::clamp((s.t - s.down) / 12.0f, 0.0f, 1.0f), to = facing(saddle, s.to);
            StepToan(saddle, heading + std::remainder(to - heading, 2.0f * kPi) * f, 0.0f, 0.0f, f < 1.0f ? kSitLoop : kStill);
        } else if (off < kHop + 4) {
            hop(saddle, s.to, std::min(1.0f, (off + 1) / static_cast<float>(kHop + 4)), 5.0f, at);
            StepToan(at, facing(saddle, s.to), 0.0f, 0.0f, kJump);
        } else {
            StepToan(s.to, facing(saddle, s.to), 0.0f, 0.0f, kStill);
            Enter(kRest);
            s.posture = kLying, s.act = kLie, s.wait = 90; // he gets up again once Toan is clear
        }
    } else if (s.mode == kCome || (s.mode == kDescend && s.called)) { // he waits, looking at him come
        const float now = Chara->rotation.y;
        StepToan(s.from, now + std::remainder(facing(s.from, s.pos) - now, 2.0f * kPi) * 0.1f, 0.0f, 0.0f, kStill);
        return true; // and the camera stays with him
    } else {
        StepToan(saddle, heading, s.pitch, s.bank, kSitLoop);
    }
    StepCamera();
    if (Log() && s.t % 60 == 0) {
        std::fprintf(stderr, "dran: mode %d at %.0f %.1f %.0f, speed %.2f rise %.2f, ground %.1f, Toan %.0f %.1f %.0f\n", s.mode, s.pos[0], s.pos[1], s.pos[2],
                     s.speed, s.rise, ground, Chara->pos[0], Chara->pos[1], Chara->pos[2]);
    }
    return true;
}

namespace {

// His shadow: a soft round of dark lying on whatever is under him, paler and wider the higher he flies.
} // namespace

void Shadow(float x, float z, float across, float along, float yaw, float dark, const std::function<float(float, float)> &ground) {
    constexpr int kRings = 4, kRound = 20;
    const float   sn = std::sin(yaw), cs = std::cos(yaw);
    sceVu0FVECTOR eye{};
    EdMoveCharaInfo.camera->GetPos(eye);
    std::vector<gfx::Vertex3D> v;
    std::vector<std::uint32_t> index;
    for (int r = 0; r <= kRings; r++) {
        for (int k = 0; k < kRound; k++) {
            const float    f = static_cast<float>(r) / kRings, a = 2.0f * kPi * k / kRound;
            gfx::Vertex3D  p{};
            const float    u = f * across * std::sin(a), w = f * along * std::cos(a);
            p.position[0] = x + u * cs + w * sn;
            p.position[2] = z + w * cs - u * sn;
            p.position[1] = ground(p.position[0], p.position[2]) + 0.8f;
            // Drawn this much nearer the eye, so the grass and the map's coarse steps do not cut into it.
            const float away = std::max(1.0f, std::hypot(eye[0] - p.position[0], eye[1] - p.position[1], eye[2] - p.position[2]));
            for (int d = 0; d < 3; d++) {
                p.position[d] += (eye[d] - p.position[d]) * std::min(0.5f, 14.0f / away);
            }
            p.normal[1] = 1.0f;
            p.color[3] = static_cast<std::uint8_t>(dark * (1.0f - f * f));
            v.push_back(p);
            if (r < kRings) {
                const std::uint32_t i = r * kRound + k, j = r * kRound + (k + 1) % kRound;
                index.insert(index.end(), {i, j, j + kRound, i, j + kRound, i + kRound});
            }
        }
    }
    const float        model[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    gfx::MeshConstants constants{};
    gfx::MeshTransform transform{};
    render::Draw3DSceneConstants(constants, mgRenderInfo, model, &transform);
    constants.flags = gfx::kMeshVertexColor;
    for (int d = 0; d < 4; d++) {
        constants.diffuse[d] = constants.ambient_material[d] = 1.0f;
    }
    gfx::DrawState state = render::Draw3DState(mgRenderInfo, false);
    state.blend = true;
    state.alpha.a = 0; // (Cs - Cd) * As + Cd
    state.alpha.b = 1;
    state.alpha.c = 0;
    state.alpha.d = 1;
    state.depth_test = gfx::DepthTest::GEqual;
    state.depth_write = false;
    state.alpha_test = false;
    state.cull = gfx::CullMode::None;
    gfx::DrawMeshImmediate(v, index, constants, gfx::TextureBinding{}, state, &transform);
}

namespace {

void DrawShadow() {
    const float high = std::max(0.0f, s.pos[1] - Top(s.pos[0], s.pos[2]));
    const float radius = 22.0f + std::min(high, 250.0f) * 0.06f;
    Shadow(s.pos[0], s.pos[2], radius, radius, 0.0f, 60.0f / (1.0f + high / 120.0f), [high](float x, float z) {
        const float top = Top(x, z);
        return top == kNone ? s.pos[1] - high : top;
    });
}

} // namespace

void TownDraw() {
    if (!s.placed || !body.loaded || EdMoveCharaInfo.camera == nullptr) { // a town's first frame has no camera yet
        return;
    }
    DrawShadow();
    TexManager.ReloadTexture(Vif1Packet, kBlock);
    body.chara.Draw();
}

void HintDraw() {
    if ((!s.placed && s.refuse == 0) || !Mine() || GameMode != ED_MODE_WALK) {
        return;
    }
    if (Scene()) { // a film's black bars
        constexpr int kBar = 26, kWide = 0x2800;
        MGFillBox(CRect_i_(0, 0, kWide, kBar * 16), 0, 0, 0, 0x80);
        MGFillBox(CRect_i_(0, (SCREEN_HALF_HEIGHT - kBar) * 16, kWide, kBar * 16), 0, 0, 0, 0x80);
        return;
    }
    const char *key = nullptr, *text = nullptr;
    if ((s.mode == kFly || s.mode == kRest) && s.refuse > 0) {
        key = "dran.no_room", text = "No room to land here";
    } else if (s.mode == kRest && s.near && !kCoop && !HasHorn()) {
        key = "dran.gift", text = "{cross} Dran has something for you";
    } else if (s.mode == kRest && s.near) {
        key = "dran.mount", text = "{cross} Ride Dran";
    } else if (s.mode == kLift || (s.mode == kFly && s.t < 300)) {
        key = "dran.fly", text = "{cross} Climb   {circle} Descend   {r1} Boost   {square} Land";
    }
    if (text != nullptr) {
        ui::Label(localize::LocalizeText(key, text), ui::ColorWhite, ui::Alignment::Center, true, 0.7f).Draw(320, 392, 0x78);
    }
}

// Painted here, not a changed sheet: another mod's sheet, of any size, gets the horn too.
void PaintHorn(std::string_view name, render::PortDecodedTexture &sheet) {
    constexpr unsigned kCellSize = 32, kColumn = 5, kRow = 10; // the horn's place holds only its number, 214
    const unsigned     scale = sheet.width / 256;
    if (name != "itemicon" || scale == 0 || sheet.height < (kRow + 1) * kCellSize * scale || sheet.format != gfx::TextureFormat::Rgba8 || sheet.levels.empty() ||
        sheet.levels[0].size() < static_cast<std::size_t>(sheet.width) * sheet.height * 4) {
        return;
    }
    int                       w = 0, h = 0;
    std::vector<std::uint8_t> file, horn;
    if (!data::DataReadReadFile("commenu/dran_horn.png", file) || !platform::PngDecodeRgba(file, w, h, horn)) {
        return;
    }
    const auto at = [&](int x, int y, int c) { return x < 0 || y < 0 || x >= w || y >= h ? 0.0f : static_cast<float>(horn[(static_cast<std::size_t>(y) * w + x) * 4 + c]); };
    const int  size = static_cast<int>(kCellSize * scale);
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            const float fx = (x + 0.5f) / scale - 0.5f - (static_cast<int>(kCellSize) - w) / 2, fy = (y + 0.5f) / scale - 0.5f - (static_cast<int>(kCellSize) - h) / 2;
            const int   x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
            float       sum[4]{};
            for (int k = 0; k < 4; k++) { // between its four nearest dots, each by how solid it is
                const int   px = x0 + (k & 1), py = y0 + (k >> 1);
                const float part = ((k & 1) != 0 ? fx - x0 : 1.0f - fx + x0) * ((k >> 1) != 0 ? fy - y0 : 1.0f - fy + y0) * at(px, py, 3);
                for (int c = 0; c < 3; c++) {
                    sum[c] += at(px, py, c) * part;
                }
                sum[3] += part;
            }
            std::uint8_t *out = &sheet.levels[0][((static_cast<std::size_t>(kRow) * size + y) * sheet.width + kColumn * size + x) * 4];
            for (int c = 0; c < 3; c++) {
                out[c] = static_cast<std::uint8_t>(sum[3] > 0.0f ? sum[c] / sum[3] + 0.5f : 0.0f);
            }
            out[3] = static_cast<std::uint8_t>(sum[3] + 0.5f);
        }
    }
}

} // namespace dranride
} // namespace dc::game
