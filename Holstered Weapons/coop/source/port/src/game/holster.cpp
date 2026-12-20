// Holstered Weapons mod: the weapon a character isn't using is on his back or at his belt (a row for each
// character in Options > Display), in towns and houses, and on a dungeon floor while he isn't fighting.
//
// Only the drawing changes: the weapon's frame follows the hand again as soon as it is drawn, so hits, shots and trails
// are the game's own.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <optional>
#include <vector>

#include "coop/coop_core.hpp"
#include "coop/coop_player.hpp"

#include "btactstatus.hpp"
#include "btmisc.hpp"
#include "character.hpp"
#include "cloth.hpp"
#include "data/data_read.hpp"
#include "dataread.hpp"
#include "dngstatusdata.hpp"
#include "dun/gameloop.hpp"
#include "editloop.hpp"
#include "frame.hpp"
#include "framevu1.hpp"
#include "gfx/gfx.hpp"
#include "itemdata.hpp"
#include "mdt.hpp"
#include "mglib.hpp"
#include "npcharacter.hpp"
#include "platform/config.hpp"
#include "render/draw3d.hpp"
#include "renderinfo.hpp"
#include "savedata.hpp"
#include "texture.hpp"
#include "visualvu1.hpp"

int CoopPlayerHolster(int player, int chara); // Holstered Weapons mod (coop/netplay.cpp): that player's own row, -1 not heard yet

namespace dc::game {

namespace {

using dc::platform::ConfigGet;

using Point = std::array<float, 3>;

constexpr int kBlock = 44;       // texture block: no town, house or mod uses 41-44
constexpr int kCalmFrames = 120; // after the last blow, before he puts it away

// Where it hangs, in the body's own directions: x his left, y up, z ahead, from the joint.
struct Holster {
    const char *joint; // null: it stays in the hand
    float       at[3];  // the grip
    float       tip[3]; // where the blade points (the model's z)
    float       out[3]; // the way its flat side faces (the model's y)
};

// Per character: on the back, at the belt.
constexpr Holster kToan[2] = {{"jnt2_1", {-2.0f, 4.0f, -1.9f}, {0.55f, -0.83f, 0.0f}, {0, 0, -1}},
                              {"jnt1_1", {1.5f, 1.2f, 1.0f}, {0.1f, -0.6f, -0.79f}, {1, 0, 0}}}; // against his belt; PlacePouch clears the spot
constexpr Holster kXiao[2] = {{"jnt2_1", {0.0f, 0.6f, -1.2f}, {0, 1, 0}, {1, 0, 0}},
                              {"jnt1_1", {1.35f, 0.4f, -1.45f}, {-0.28f, 0.9f, 0.3f}, {0.72f, 0.0f, 0.69f}}}; // flat on the flare of her dress, behind the arm; DrawXiaoCord holds it
constexpr Holster kGoro[2] = {{"jnt4_1", {-1.6f, 3.0f, -3.6f}, {0.35f, -0.94f, 0.0f}, {0, 0, -1}}, // head down: up, it hides his
                              {"jnt3_1", {3.2f, 1.0f, 0.6f}, {0.0f, -0.5f, -0.87f}, {1, 0, 0}}};
constexpr Holster kUngaga = {"jnt27_1", {0.0f, 0.5f, -2.4f}, {0.5f, 0.87f, 0.0f}, {0, 0, -1}}; // a staff is too long for a belt
constexpr Holster kOsmond = {"hip", {-2.4f, 1.8f, 0.0f}, {0, 0, 1}, {-1, 0, 0}};                // the propeller is on his back
constexpr Holster kHolsters[6][2] = {
    {kToan[0], kToan[1]}, {kXiao[0], kXiao[1]}, {kGoro[0], kGoro[1]}, {}, {kUngaga, kUngaga}, {kOsmond, kOsmond}, // {}: Ruby's ring
};

// A body direction in the joint's own axes. A spine joint's run up, ahead, left; Goro's up, right, ahead.
void ToJoint(int chara, const float *body, float *joint) {
    joint[0] = body[1];
    joint[1] = chara == CHARA_GORO ? -body[0] : body[2];
    joint[2] = chara == CHARA_GORO ? body[2] : body[0];
    joint[3] = 0.0f;
}

// Co-op: a body's weapon is where the player of that body chose (their own Options rows, sent with their other own
// options); a stand-in's (player 0), or one whose row hasn't come yet, as this screen's player chose.
const Holster *Where(int chara, int player) {
    if (chara < 0 || chara >= 6) {
        return nullptr;
    }
    int place = ConfigGet().holster[chara];
    if (const int theirs = player > 0 ? CoopPlayerHolster(player, chara) : -1; theirs >= 0) {
        place = theirs;
    }
    if (const char *force = std::getenv("KZ_HOLSTER"); force != nullptr) {
        place = std::atoi(force);
    }
    if (place < 1 || place > 2 || kHolsters[chara][place - 1].joint == nullptr) {
        return nullptr;
    }
    return &kHolsters[chara][place - 1];
}

// Where the loop of Toan's strap goes round his sword, and how big the sword is there: x across the blade, y the way its
// flat side faces.
struct Grasp {
    float along = 1.5f; // from the grip
    float low[2] = {-0.45f, -0.08f}, high[2] = {0.45f, 0.08f};
};

// Co-op: the same picture for every player's body, as the player at this screen chose it in Options. Nothing here is shared
// between the copies (coop/snapshot-allow.txt): drawing alone.
struct Worn {
    int           calm = kCalmFrames;
    Grasp         grasp;
    float         rest[2] = {};
    const CFrame *last = nullptr;
};
Worn   g_holster_worn[coop::kMaxPlayers + 1]; // by player, 0 a stand-in
Worn  *g_holster_now = &g_holster_worn[1];
CFrame g_holster_frame, g_holster_mirror;

// The step reads the frames' matrices, so after a draw elsewhere they go back to what the game's own draw leaves: alike on
// every copy, whatever its player chose.
class Kept {
    struct One {
        CFrame *frame;
        float   world[4][4], inverse[4][4];
        bool    drawn;
    };
    std::vector<One> all;

    void Add(CFrame *frame) {
        One one{frame, {}, {}, false};
        std::memcpy(one.world, frame->world, sizeof(one.world));
        std::memcpy(one.inverse, frame->inverse, sizeof(one.inverse));
        all.push_back(one);
        for (CFrame *child = frame->child; child != nullptr; child = child->brother) {
            Add(child);
        }
    }

public:
    explicit Kept(CFrame *root) { Add(root); }

    void Drawn() {
        for (One &one : all) {
            one.drawn = one.frame->world_valid != 0;
        }
    }

    void Back() {
        for (One &one : all) { // (parents first)
            one.frame->world_valid = 0;
            if (!one.drawn) {
                std::memcpy(one.frame->world, one.world, sizeof(one.world));
                continue;
            }
            float m[4][4];
            one.frame->GetLWMatrix(m);
            if (std::memcmp(one.frame->inverse, one.inverse, sizeof(one.inverse)) != 0) {
                one.frame->GetInverseMatrix();
            }
        }
    }
};

// Fits the loop to the sword as it hangs: near the grip, but where it is slim, clear of the guard's wings.
void MeasureSword(CFrame *sword, CFrame &holster) {
    Grasp tries[10];
    for (int k = 0; k < 10; k++) {
        tries[k] = {0.9f + 0.25f * static_cast<float>(k), {100.0f, 100.0f}, {-100.0f, -100.0f}};
    }
    float base[4][4];
    holster.GetLWMatrix(base);
    std::vector<CFrame *> pending = {sword};
    std::vector<Point>    points;
    while (!pending.empty()) {
        CFrame *frame = pending.back();
        pending.pop_back();
        for (CFrame *child = frame->child; child != nullptr; child = child->brother) {
            pending.push_back(child);
        }
        CVisualVu1 *visual = static_cast<CFrameVu1 *>(frame)->GetVisual();
        const auto *model = visual != nullptr ? reinterpret_cast<const MDT_HEADER *>(visual->GetMDTDataAddress()) : nullptr;
        if (model == nullptr) {
            continue;
        }
        const auto *bytes = reinterpret_cast<const u_char *>(model);
        const auto *local = reinterpret_cast<const sceVu0FVECTOR *>(bytes + model->vertex_ofs);
        float       world[4][4];
        frame->GetLWMatrix(world);
        points.clear();
        for (int v = 0; v < model->vertex_num; v++) {
            Point p{};
            for (int k = 0; k < 3; k++) {
                const float off = local[v][0] * world[0][k] + local[v][1] * world[1][k] + local[v][2] * world[2][k] + world[3][k] - base[3][k];
                for (int axis = 0; axis < 3; axis++) {
                    p[axis] += off * base[axis][k];
                }
            }
            points.push_back(p);
        }
        // its strips, as cloth.cpp's BodyMesh reads them; in either kind, corners next to each other share an edge
        const auto  *mesh = reinterpret_cast<const u_int *>(bytes + model->mesh_ofs);
        const int    stride = model->colour_ofs > 0 ? 4 : 3;
        const u_int *index = mesh + 4;
        for (u_int strip = 0; strip < mesh[2]; strip++) {
            const u_int count = index[1];
            index += 3;
            for (u_int k = 0; k + 1 < count; k++) {
                for (u_int next = k + 1; next < std::min(count, k + 3); next++) {
                    const u_int i = index[k * stride], j = index[next * stride];
                    if (std::max(i, j) >= points.size()) {
                        continue;
                    }
                    const Point &a = points[i], &b = points[j];
                    for (Grasp &at : tries) {
                        if ((a[2] < at.along) == (b[2] < at.along)) {
                            continue;
                        }
                        const float f = (at.along - a[2]) / (b[2] - a[2]);
                        for (int axis = 0; axis < 2; axis++) {
                            const float v = a[axis] + (b[axis] - a[axis]) * f;
                            at.low[axis] = std::min(at.low[axis], v);
                            at.high[axis] = std::max(at.high[axis], v);
                        }
                    }
                }
            }
            index += count * stride;
        }
    }
    const auto cost = [](const Grasp &at) {
        return at.high[0] < at.low[0] ? 100.0f : at.high[0] - at.low[0] + at.high[1] - at.low[1] + 0.3f * at.along;
    };
    const Grasp &best = *std::min_element(std::begin(tries), std::end(tries), [&](const Grasp &a, const Grasp &b) { return cost(a) < cost(b); });
    if (cost(best) < 100.0f) {
        g_holster_now->grasp = best;
    }
}

// Draws the weapon there. False when this body has no such joint.
bool DrawOn(CCharacter &weapon, CCharacter &body, int chara, const Holster &where) {
    char name[16];
    std::strncpy(name, where.joint, sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    CFrame *joint = body.frame->SearchFrame(name);
    if (joint == nullptr) {
        return false;
    }
    sceVu0FMATRIX m;
    ToJoint(chara, where.tip, m[2]);
    ToJoint(chara, where.out, m[1]);
    sceVu0Normalize(m[2], m[2]);
    sceVu0OuterProduct(m[0], m[1], m[2]);
    m[0][3] = m[1][3] = m[2][3] = 0.0f;
    ToJoint(chara, where.at, m[3]);
    m[3][3] = 1.0f;

    g_holster_frame.SetReference(joint);
    g_holster_frame.SetTransMatrix(m);

    CFrame   *hand = weapon.frame->parent;
    const int followed = weapon.frame->reference;
    Kept      kept(weapon.frame);
    weapon.frame->SetReference(&g_holster_frame);
    weapon.Draw();
    kept.Drawn();
    if (chara == CHARA_TOAN) {
        MeasureSword(weapon.frame, g_holster_frame);
    }
    weapon.frame->parent = hand;
    weapon.frame->reference = followed;
    kept.Back();
    return true;
}

// Toan's pouch ("kaban") is on his left, where his sword goes: at the belt, it is drawn on his right. Mirrored above its own
// matrix, so its motions still swing it; only while he is drawn.
CFrame *FindPouch(CCharacter &body) {
    char    hip_name[] = "jnt1_1", pouch_name[] = "kaban";
    CFrame *hip = body.frame->SearchFrame(hip_name);
    return hip != nullptr ? hip->SearchFrame(pouch_name) : nullptr;
}

// Xiao has no belt: a red cord like her collar goes round her dress, with a loop her slingshot hangs in by its fork.
struct Cord {
    std::vector<gfx::Vertex3D> vertices; // body directions from jnt1_1, in the joint's own axes
    std::vector<std::uint32_t> indices;
};

// A closed cord through these points, two strands twisted.
void AddCord(Cord &cord, const float (*points)[3], int count, float radius, const std::uint8_t (&rgb)[3]) {
    constexpr int kSteps = 8, kSides = 8;
    const int     rings = count * kSteps;
    const auto    first = static_cast<std::uint32_t>(cord.vertices.size());
    const auto    at = [&](int ring, float *out) { // Catmull-Rom
        const int   i = ring / kSteps % count;
        const float t = static_cast<float>(ring % kSteps) / kSteps;
        const float *a = points[(i + count - 1) % count], *b = points[i], *c = points[(i + 1) % count], *d = points[(i + 2) % count];
        for (int k = 0; k < 3; k++) {
            out[k] = 0.5f * (2 * b[k] + (c[k] - a[k]) * t + (2 * a[k] - 5 * b[k] + 4 * c[k] - d[k]) * t * t + (3 * b[k] - a[k] - 3 * c[k] + d[k]) * t * t * t);
        }
    };
    float middle[4] = {};
    for (int i = 0; i < count; i++) {
        for (int k = 0; k < 3; k++) {
            middle[k] += points[i][k] / static_cast<float>(count);
        }
    }
    for (int ring = 0; ring < rings; ring++) {
        sceVu0FVECTOR here{}, before{}, after{}, along{}, away{}, side{};
        at(ring, here);
        at(ring + rings - 1, before);
        at(ring + 1, after);
        for (int k = 0; k < 3; k++) {
            along[k] = after[k] - before[k];
            away[k] = here[k] - middle[k];
        }
        sceVu0Normalize(along, along);
        sceVu0OuterProduct(side, along, away);
        sceVu0Normalize(side, side);
        sceVu0OuterProduct(away, side, along);
        for (int j = 0; j < kSides; j++) {
            const float turn = 6.2831853f * static_cast<float>(j) / kSides;
            const bool  groove = (j + ring) % 4 == 0; // where the strands meet
            float       body[3], normal[3], joint[4];
            for (int k = 0; k < 3; k++) {
                normal[k] = std::cos(turn) * away[k] + std::sin(turn) * side[k];
                body[k] = here[k] + normal[k] * radius * (groove ? 0.8f : 1.0f);
            }
            gfx::Vertex3D v{};
            ToJoint(CHARA_XIAO, body, joint);
            std::memcpy(v.position, joint, sizeof(v.position));
            ToJoint(CHARA_XIAO, normal, joint);
            std::memcpy(v.normal, joint, sizeof(v.normal));
            for (int k = 0; k < 3; k++) {
                v.color[k] = static_cast<std::uint8_t>(groove ? rgb[k] / 2 : rgb[k]);
            }
            v.color[3] = 128;
            cord.vertices.push_back(v);
            const auto a = first + ring * kSides + j, b = first + ring * kSides + (j + 1) % kSides;
            const auto c = first + (ring + 1) % rings * kSides + j, d = first + (ring + 1) % rings * kSides + (j + 1) % kSides;
            for (const auto i : {a, b, c, b, d, c}) {
                cord.indices.push_back(static_cast<std::uint32_t>(i));
            }
        }
    }
}

void DrawCord(const Cord &cord, CFrame *joint) {
    float model[4][4];
    joint->GetLWMatrix(model);
    gfx::MeshConstants constants{};
    gfx::MeshTransform transform{};
    render::Draw3DSceneConstants(constants, mgRenderInfo, model, &transform);
    const float white[4] = {1, 1, 1, 1}, none[4] = {};
    render::Draw3DMaterial(constants, mgRenderInfo, white, white, none);
    constants.flags |= gfx::kMeshLit | gfx::kMeshVertexColor | gfx::kMeshFog;
    gfx::DrawState state = render::Draw3DState(mgRenderInfo, true);
    state.blend = false;
    state.depth_test = gfx::DepthTest::GEqual;
    state.depth_write = true;
    state.alpha_test = false;
    state.cull = gfx::CullMode::None;
    gfx::TextureBinding binding{};
    binding.texture = gfx::kNullTexture;
    gfx::DrawMeshImmediate(cord.vertices, cord.indices, constants, binding, state, &transform);
}

void DrawXiaoCord(CCharacter &body, const Holster &where) {
    char    name[] = "jnt1_1";
    CFrame *joint = body.frame->SearchFrame(name);
    if (joint == nullptr) {
        return;
    }
    static const Cord cord = [&] {
        constexpr float kWaist[8][3] = {{0.0f, 1.0f, 0.95f},  {0.92f, 1.0f, 0.75f},   {1.36f, 1.0f, -0.2f},  {0.95f, 1.0f, -0.93f},
                                        {0.0f, 1.0f, -1.7f}, {-0.95f, 1.0f, -0.93f}, {-1.36f, 1.0f, -0.2f}, {-0.92f, 1.0f, 0.75f}};
        Cord made;
        AddCord(made, kWaist, 8, 0.11f, {178, 20, 26});
        // the loop, round the handle just under the fork
        sceVu0FVECTOR tip{where.tip[0], where.tip[1], where.tip[2], 0}, out{where.out[0], where.out[1], where.out[2], 0}, across{};
        sceVu0Normalize(tip, tip);
        sceVu0OuterProduct(across, out, tip);
        sceVu0Normalize(across, across);
        sceVu0OuterProduct(out, tip, across);
        float loop[6][3];
        for (int i = 0; i < 6; i++) {
            const float turn = 6.2831853f * static_cast<float>(i) / 6;
            for (int k = 0; k < 3; k++) {
                loop[i][k] = where.at[k] + tip[k] * 0.45f + 0.3f * (std::cos(turn) * out[k] + std::sin(turn) * across[k]);
            }
        }
        AddCord(made, loop, 6, 0.1f, {124, 78, 40}); // leather: her slingshot is red too
        return made;
    }();
    DrawCord(cord, joint);
}

// A flat leather band along a closed curve: across is half its width, out (or in) is found from the curve.
void AddBand(Cord &cord, const std::vector<Point> &curve, const Point &across, float thick) {
    const int count = static_cast<int>(curve.size());
    Point     middle{};
    for (const Point &p : curve) {
        for (int k = 0; k < 3; k++) {
            middle[k] += p[k] / static_cast<float>(count);
        }
    }
    const auto first = static_cast<std::uint32_t>(cord.vertices.size());
    for (int i = 0; i < count; i++) {
        const Point  &before = curve[(i + count - 1) % count], &here = curve[i], &after = curve[(i + 1) % count];
        sceVu0FVECTOR along{after[0] - before[0], after[1] - before[1], after[2] - before[2], 0}, wide{across[0], across[1], across[2], 0}, out{};
        sceVu0OuterProduct(out, along, wide);
        sceVu0Normalize(out, out);
        if (out[0] * (here[0] - middle[0]) + out[1] * (here[1] - middle[1]) + out[2] * (here[2] - middle[2]) < 0.0f) {
            for (float &v : out) {
                v = -v;
            }
        }
        // across its outer face: edge, stitched line, middle, stitched line, edge; the edges turn in
        static constexpr float kAcross[6] = {-1.0f, -1.0f, -0.7f, 0.7f, 1.0f, 1.0f};
        for (int j = 0; j < 6; j++) {
            const float lift = j == 0 || j == 5 ? 0.0f : thick;
            float       body[3], normal[3], joint[4];
            for (int k = 0; k < 3; k++) {
                body[k] = here[k] + across[k] * kAcross[j] + out[k] * lift;
                normal[k] = out[k];
            }
            gfx::Vertex3D v{};
            ToJoint(CHARA_TOAN, body, joint);
            std::memcpy(v.position, joint, sizeof(v.position));
            ToJoint(CHARA_TOAN, normal, joint);
            std::memcpy(v.normal, joint, sizeof(v.normal));
            const bool edge = j < 2 || j > 3;
            v.color[0] = edge ? 62 : 112;
            v.color[1] = edge ? 34 : 66;
            v.color[2] = edge ? 18 : 36;
            v.color[3] = 128;
            cord.vertices.push_back(v);
            if (j < 5) {
                const auto a = first + i * 6 + j, b = a + 1, c = first + (i + 1) % count * 6 + j, d = c + 1;
                for (const auto n : {a, b, c, b, d, c}) {
                    cord.indices.push_back(static_cast<std::uint32_t>(n));
                }
            }
        }
    }
}

// Toan's back: a strap over his right shoulder and under his left arm, tight round the poncho as it hangs now, and the
// sword lying on it. False when he wears no poncho (another body).
constexpr float kStrapMiddle[2] = {0.1f, 0.9f}; // from jnt2_1: left, up
constexpr float kStrapDown[2] = {0.6f, -0.8f};  // the way it runs, shoulder to hip
constexpr float kStrapHalf = 0.27f;             // half its width

bool WearStrap(CCharacter &body, Holster &where) {
    char    name[] = "jnt2_1";
    CFrame *joint = body.frame->SearchFrame(name);
    if (joint == nullptr) {
        return false;
    }
    float world[4][4];
    joint->GetLWMatrix(world);
    // The cloth where the strap's plane cuts it: t down the strap, z ahead.
    using Flat = std::array<float, 2>;
    std::vector<Flat> cut;
    for (int c = 0; c < CHARA_CLOTH_MAX; c++) {
        const CCloth *cloth = body.cloth[c];
        if (cloth == nullptr) {
            continue;
        }
        static std::array<std::array<Point, 16>, 16> at; // t, z, and how far beside the strap's middle
        float                                        top = -100.0f;
        for (int i = 0; i < cloth->num_i; i++) {
            for (int j = 0; j < cloth->num_j; j++) {
                float off[3], own[3];
                for (int k = 0; k < 3; k++) {
                    off[k] = cloth->point[i][j][k] - world[3][k];
                }
                for (int k = 0; k < 3; k++) { // the joint's axes: up, ahead, left
                    own[k] = off[0] * world[k][0] + off[1] * world[k][1] + off[2] * world[k][2];
                }
                const float x = own[2] - kStrapMiddle[0], y = own[0] - kStrapMiddle[1];
                at[i][j] = {x * kStrapDown[0] + y * kStrapDown[1], own[1], -x * kStrapDown[1] + y * kStrapDown[0]};
                top = std::max(top, own[0]);
            }
        }
        if (top > 4.0f) { // his hat's tail
            continue;
        }
        const auto edge = [&](const Point &a, const Point &b) {
            for (const float beside : {-kStrapHalf, 0.0f, kStrapHalf}) {
                if ((a[2] < beside) != (b[2] < beside)) {
                    const float f = (beside - a[2]) / (b[2] - a[2]);
                    cut.push_back({a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f});
                }
            }
        };
        for (int i = 0; i < cloth->num_i; i++) {
            for (int j = 0; j < cloth->num_j; j++) {
                if (i + 1 < cloth->num_i) {
                    edge(at[i][j], at[i + 1][j]);
                }
                if (j + 1 < cloth->num_j) {
                    edge(at[i][j], at[i][j + 1]);
                }
            }
        }
    }
    if (cut.size() < 8) {
        return false;
    }
    for (int i = 0; i < 16; i++) { // his own body, where the poncho is open
        const float turn = 6.2831853f * static_cast<float>(i) / 16;
        cut.push_back({1.75f * std::cos(turn), 0.95f * std::sin(turn)});
    }
    // Pulled tight: the hull.
    std::sort(cut.begin(), cut.end());
    std::vector<Flat> hull;
    for (int side = 0; side < 2; side++) {
        const std::size_t start = hull.size();
        for (const Flat &p : cut) {
            while (hull.size() >= start + 2) {
                const Flat &a = hull[hull.size() - 2], &b = hull.back();
                if ((b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]) > 0.0f) {
                    break;
                }
                hull.pop_back();
            }
            hull.push_back(p);
        }
        hull.pop_back();
        std::reverse(cut.begin(), cut.end());
    }
    const auto place = [](float t, float z, float beside) {
        return Point{kStrapMiddle[0] + kStrapDown[0] * t - kStrapDown[1] * beside, kStrapMiddle[1] + kStrapDown[1] * t + kStrapDown[0] * beside, z};
    };
    // Even steps round it, the corners eased.
    const int         count = static_cast<int>(hull.size());
    std::vector<Flat> round;
    for (int i = 0; i < 40; i++) {
        const float turn = 6.2831853f * static_cast<float>(i) / 40, dt = std::cos(turn), dz = std::sin(turn);
        float       reach = 0.0f;
        for (int n = 0; n < count; n++) {
            const Flat &a = hull[n], &b = hull[(n + 1) % count];
            const float et = b[0] - a[0], ez = b[1] - a[1], det = ez * dt - et * dz;
            if (std::abs(det) < 1e-6f) {
                continue;
            }
            const float r = (a[0] * ez - a[1] * et) / det, f = (a[0] * dz - a[1] * dt) / det;
            if (f >= -0.001f && f <= 1.001f) {
                reach = std::max(reach, r);
            }
        }
        round.push_back({dt * (reach + 0.04f), dz * (reach + 0.04f)});
    }
    std::vector<Point> curve;
    for (int i = 0; i < 40; i++) {
        const Flat &a = round[(i + 39) % 40], &b = round[i], &c = round[(i + 1) % 40];
        curve.push_back(place(0.25f * a[0] + 0.5f * b[0] + 0.25f * c[0], 0.25f * a[1] + 0.5f * b[1] + 0.25f * c[1], 0.0f));
    }
    // The sword lies on the back of it: a line that touches and never cuts in.
    const auto back = [&](float t) {
        float z = 0.0f;
        for (int n = 0; n < count; n++) {
            const Flat &a = hull[n], &b = hull[(n + 1) % count];
            if ((a[0] <= t) != (b[0] <= t)) {
                z = std::min(z, a[1] + (b[1] - a[1]) * (t - a[0]) / (b[0] - a[0]));
            }
        }
        return z;
    };
    constexpr float kHigh = -2.4f, kLow = 0.4f, kGrip = -3.2f;
    float           slope = (back(kLow) - back(kHigh)) / (kLow - kHigh);
    float           from = back(kHigh) - slope * kHigh;
    for (const Flat &p : hull) {
        from = std::min(from, p[1] - slope * p[0]);
    }
    from -= 0.16f - g_holster_now->grasp.low[1]; // the strap, a loop, and the blade's near side
    float (&rest)[2] = g_holster_now->rest;
    const CFrame *&last = g_holster_now->last;
    const float          ease = last == joint ? 0.35f : 1.0f; // the cloth shakes more than a sword would
    last = joint;
    rest[0] += (from - rest[0]) * ease;
    rest[1] += (slope - rest[1]) * ease;
    const float long_way = std::sqrt(1.0f + rest[1] * rest[1]);
    const Point tip{kStrapDown[0] / long_way, kStrapDown[1] / long_way, rest[1] / long_way};
    const Point out{kStrapDown[0] * rest[1] / long_way, kStrapDown[1] * rest[1] / long_way, -1.0f / long_way};
    const Point grip = place(kGrip, rest[0] + rest[1] * kGrip, 0.0f);
    where = {"jnt2_1", {grip[0], grip[1], grip[2]}, {tip[0], tip[1], tip[2]}, {out[0], out[1], out[2]}};

    Cord leather;
    AddBand(leather, curve, {-kStrapDown[1] * kStrapHalf, kStrapDown[0] * kStrapHalf, 0.0f}, 0.07f);
    const Point beside{out[1] * tip[2] - out[2] * tip[1], out[2] * tip[0] - out[0] * tip[2], out[0] * tip[1] - out[1] * tip[0]};
    // the loop it is in, from the strap round the blade
    const Grasp &at = g_holster_now->grasp;
    const float t = kGrip + at.along / long_way;
    const float reach = std::min((back(t) - rest[0] - rest[1] * t) * long_way, 0.6f);
    const float low = std::min(at.low[1], -reach) - 0.05f, high = at.high[1] + 0.05f;
    const float middle[2] = {(at.low[0] + at.high[0]) / 2, (low + high) / 2}, half[2] = {(at.high[0] - at.low[0]) / 2 + 0.05f, (high - low) / 2};
    std::vector<Point> loop;
    for (int i = 0; i < 24; i++) {
        const float turn = 6.2831853f * static_cast<float>(i) / 24, c = std::cos(turn), n = std::sin(turn);
        const float w = middle[0] + half[0] * std::copysign(std::pow(std::abs(c), 0.25f), c); // a box with round corners
        const float h = middle[1] + half[1] * std::copysign(std::pow(std::abs(n), 0.25f), n);
        Point       p{};
        for (int k = 0; k < 3; k++) {
            p[k] = grip[k] + tip[k] * at.along + beside[k] * w + out[k] * h;
        }
        loop.push_back(p);
    }
    AddBand(leather, loop, {tip[0] * 0.2f, tip[1] * 0.2f, tip[2] * 0.2f}, 0.05f);
    DrawCord(leather, joint);
    return true;
}

// The town keeps no weapon of its own for Toan's town body: the equipped one is loaded here, into memory of this file's own.
CCharacter     g_holster_weapon;
CDataAlloc2<1> g_holster_buffer{-1};
u_char        *g_holster_memory = nullptr, *g_holster_pack = nullptr;
int            g_holster_loaded = -1; // its item number, 0 for none

void LoadTownWeapon(int item) {
    g_holster_loaded = item;
    g_holster_weapon.Initialize();
    TexManager.DeleteTextureBlock(kBlock);
    if (item < ITEM_WEAPON_START) {
        return;
    }
    char chr[64] = {}, cfg[64] = {};
    BtGetWeaponNamePath3(chr, cfg, item);
    char path[96];
    std::snprintf(path, sizeof(path), "commenu/weapon/%s", chr);
    if (chr[0] == '\0' || !dc::data::DataFileExists(path)) {
        std::fprintf(stderr, "holster: no model for item %d\n", item);
        return;
    }
    constexpr int kQuads = 0x8000;
    if (g_holster_memory == nullptr) {
        g_holster_memory = new (std::align_val_t{64}) u_char[static_cast<std::size_t>(kQuads) * 16];
        g_holster_pack = new (std::align_val_t{64}) u_char[coop::kPackBytes];
    }
    g_holster_buffer.base = g_holster_buffer.buffer = g_holster_memory;
    g_holster_buffer.used = 0;
    g_holster_buffer.limit = kQuads;
    auto *pack = reinterpret_cast<u_int *>(g_holster_pack);
    int   size = 0;
    if (LoadFile(path, pack, &size) == 0 || size <= 0) {
        std::fprintf(stderr, "holster: cannot load %s\n", path);
        return;
    }
    g_holster_weapon.LoadPackData3(pack, cfg, &g_holster_buffer, kBlock, &g_holster_buffer, 0, 0);
    if (g_holster_weapon.frame != nullptr) {
        CFrameAttr attr;
        attr.clip_enable = false;
        attr.fog_enable = true;
        g_holster_weapon.frame->SetAttr(attr, 1, 4);
    }
}

// Goro holds his hammer in both hands, so with it on his back or at his belt his left arm (jnt18_1, the elbow jnt18_2;
// jnt9 is the hammer's) would still reach for it: it hangs at his side instead, eased in, back at once when he fights.
namespace arm {

using Vec = std::array<float, 3>;

Vec Row(const float m[4][4], int r) { return {m[r][0], m[r][1], m[r][2]}; }
Vec Add(Vec a, Vec b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec Scale(Vec a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
float Dot(Vec a, Vec b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec Cross(Vec a, Vec b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
Vec Unit(Vec a) {
    const float l = std::sqrt(Dot(a, a));
    return l > 1e-6f ? Scale(a, 1.0f / l) : Vec{0, 0, 0};
}

// v turned by the rotation that takes direction from onto direction to (Rodrigues), as Instruments' instrument_look.cpp.
Vec Turned(Vec v, Vec from, Vec to) {
    Vec         axis = Cross(from, to);
    const float sin = std::sqrt(Dot(axis, axis)), cos = std::clamp(Dot(from, to), -1.0f, 1.0f);
    if (sin < 1e-6f) {
        return v;
    }
    axis = Scale(axis, 1.0f / sin);
    return Add(Add(Scale(v, cos), Scale(Cross(axis, v), sin)), Scale(axis, Dot(axis, v) * (1.0f - cos)));
}

// Turns a joint about its own origin so its bone (its x axis: the next joint sits along it) runs along to. world: the
// joint's world matrix, made the new one; the local matrix is set from it (row vectors: world = local * parent).
void Aim(CFrame *joint, float world[4][4], Vec to) {
    const Vec from = Unit(Row(world, 0));
    for (int r = 0; r < 3; r++) {
        const Vec axis = Turned(Row(world, r), from, to);
        for (int c = 0; c < 3; c++) {
            world[r][c] = axis[c];
        }
    }
    float parent[4][4];
    joint->parent->GetLWMatrix(parent);
    sceVu0FMATRIX inverse;
    sceVu0InversMatrix(inverse, parent);
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            joint->local[i][j] = world[i][0] * inverse[0][j] + world[i][1] * inverse[1][j] + world[i][2] * inverse[2][j] + world[i][3] * inverse[3][j];
        }
    }
    joint->world_valid = 0;
}

struct Kept {
    CFrame *frame = nullptr;
    float   local[4][4];
};

struct Body {
    const CFrame *root = nullptr;
    float         weight = 0.0f;
};
Body       g_holster_arms[8]; // the Goros drawn with the hammer put away, and how far each arm has come down
std::mutex g_holster_arms_mutex;

float Weight(const CFrame *root) {
    std::lock_guard<std::mutex> lock(g_holster_arms_mutex);
    for (const Body &body : g_holster_arms) {
        if (body.root == root) {
            return body.weight;
        }
    }
    return 0.0f;
}

// From a weapon's draw: whether this Goro's hammer is put away.
void Relax(const CFrame *root, bool relaxed) {
    std::lock_guard<std::mutex> lock(g_holster_arms_mutex);
    Body *free = nullptr;
    for (Body &body : g_holster_arms) {
        if (body.root == root) {
            body.weight = relaxed ? std::min(body.weight + 0.08f, 1.0f) : 0.0f;
            if (body.weight == 0.0f) {
                body.root = nullptr;
            }
            return;
        }
        if (free == nullptr && body.root == nullptr) {
            free = &body;
        }
    }
    if (relaxed && free != nullptr) {
        *free = {root, 0.08f};
    }
}

// Lowers the arm by weight; kept takes what it changed, to put back. False when there is nothing to do.
bool Lower(CFrame *root, float weight, Kept (&kept)[2]) {
    char    upper_name[] = "jnt18_1", elbow_name[] = "jnt18_2", spine_name[] = "jnt4_1";
    CFrame *upper = weight > 0.0f ? root->SearchFrame(upper_name) : nullptr;
    CFrame *elbow = upper != nullptr ? upper->SearchFrame(elbow_name) : nullptr;
    CFrame *spine = upper != nullptr ? root->SearchFrame(spine_name) : nullptr;
    if (elbow == nullptr || spine == nullptr || upper->parent == nullptr || elbow->parent != upper || upper->srt || elbow->srt) {
        return false;
    }
    kept[0].frame = upper;
    kept[1].frame = elbow;
    std::memcpy(kept[0].local, upper->local, sizeof(kept[0].local));
    std::memcpy(kept[1].local, elbow->local, sizeof(kept[1].local));

    float spine_world[4][4], upper_world[4][4], elbow_world[4][4];
    spine->GetLWMatrix(spine_world);
    upper->GetLWMatrix(upper_world);
    auto body = [&](float left, float up, float ahead) { // a direction of his body in the world
        const float b[3] = {left, up, ahead};
        float       j[4];
        ToJoint(CHARA_GORO, b, j);
        return Unit({j[0] * spine_world[0][0] + j[1] * spine_world[1][0] + j[2] * spine_world[2][0],
                     j[0] * spine_world[0][1] + j[1] * spine_world[1][1] + j[2] * spine_world[2][1],
                     j[0] * spine_world[0][2] + j[1] * spine_world[1][2] + j[2] * spine_world[2][2]});
    };
    const auto toward = [weight](Vec now, Vec goal) { return Unit(Add(Scale(Unit(now), 1.0f - weight), Scale(goal, weight))); };
    Aim(upper, upper_world, toward(Row(upper_world, 0), body(0.25f, -1.0f, 0.05f))); // down his side, a little out
    for (int i = 0; i < 4; i++) {                                                     // the elbow, as the turned arm carries it
        for (int j = 0; j < 4; j++) {
            elbow_world[i][j] = elbow->local[i][0] * upper_world[0][j] + elbow->local[i][1] * upper_world[1][j] +
                                elbow->local[i][2] * upper_world[2][j] + elbow->local[i][3] * upper_world[3][j];
        }
    }
    Aim(elbow, elbow_world, toward(Row(elbow_world, 0), body(0.15f, -1.0f, 0.3f))); // the forearm a little forward
    return true;
}

void PutBack(Kept (&kept)[2]) {
    for (Kept &one : kept) {
        if (one.frame != nullptr) {
            std::memcpy(one.frame->local, one.local, sizeof(one.local));
            one.frame->world_valid = 0;
            one.frame = nullptr;
        }
    }
}

} // namespace arm

int Resident() { return coop::ResidentPlayer() > 0 ? coop::ResidentPlayer() : 1; }

thread_local arm::Kept t_holster_lowered[2]; // HolsterPoseMotion's, for HolsterRest

} // namespace

// gameutil.cpp SetMotionEX, before the skin bends: Goro's arm lowered for the skin alone. HolsterRest, once it has bent:
// the bones as the motion left them (the step reads them, so nothing here is shared between the copies).
void HolsterPoseMotion(CFrame *frame) {
    if (frame != nullptr) {
        arm::Lower(frame, arm::Weight(frame), t_holster_lowered);
    }
}

void HolsterRest() {
    arm::PutBack(t_holster_lowered);
}

// editloop.cpp, a town being loaded, and a joiner's state set (netplay_stateset.cpp): the textures went with the last place.
void HolsterTownLoad() {
    g_holster_loaded = -1;
    g_holster_weapon.Initialize();
}

// In place of a body's draw; player: whose body (-1 the game's player on this copy). Goro's lowered arm is drawn lowered too
// (a piece with a mesh of its own), then put back.
void DrawPouched(CCharacter *body, int chara, int player);

void HolsterBodyDraw(CCharacter *body, int chara, int player) {
    arm::Kept           lowered[2];
    std::optional<Kept> arm_kept;
    if (chara == CHARA_GORO && body->frame != nullptr && arm::Lower(body->frame, arm::Weight(body->frame), lowered)) {
        arm_kept.emplace(lowered[0].frame);
    }
    DrawPouched(body, chara, player < 0 ? Resident() : player);
    if (arm_kept) {
        arm_kept->Drawn();
        arm::PutBack(lowered);
        arm_kept->Back();
    }
}

void DrawPouched(CCharacter *body, int chara, int player) {
    CFrame *pouch = chara == CHARA_TOAN && Where(chara, player) == &kHolsters[CHARA_TOAN][1] ? FindPouch(*body) : nullptr;
    if (pouch == nullptr || pouch->parent == nullptr) {
        body->Draw();
        return;
    }
    CFrame   *hip = pouch->parent;
    const int followed = pouch->reference;
    Kept      kept(pouch);
    sceVu0FMATRIX m;
    sceVu0UnitMatrix(m);
    m[2][2] = -1.0f; // the joint's third axis is his left
    g_holster_mirror.SetReference(hip);
    g_holster_mirror.SetTransMatrix(m);
    pouch->SetReference(&g_holster_mirror);
    body->Draw();
    kept.Drawn();
    pouch->parent = hip;
    pouch->reference = followed;
    kept.Back();
}

// edit.cpp, EdDrawCharacter, after the player (always Toan here).
void HolsterTownDraw(CCharacter *player, CNPCharacter *npcs, int npc_count, const ED_EVENT_INFO *event) {
    if (player == nullptr || player->frame == nullptr) {
        return;
    }
    const Holster *where = Where(CHARA_TOAN, Resident());
    if (where == nullptr) {
        return;
    }
    g_holster_now = &g_holster_worn[Resident()];
    Holster on_strap;
    if (where == &kHolsters[CHARA_TOAN][0] && WearStrap(*player, on_strap)) {
        where = &on_strap;
    }
    for (int i = 0; i < npc_count && event != nullptr; i++) { // a scene that puts a sword in his hand
        if (event->npc_draw[i] != 0 && npcs[i].CheckDraw() != 0 && npcs[i].frame != nullptr && std::strncmp(npcs[i].frame->name, "c01w", 4) == 0) {
            return;
        }
    }
    const CUserStatus *party = SaveData->GetDngStatus();
    const int item = party->chara_weapons[CHARA_TOAN][party->equipped_weapon_slot[CHARA_TOAN]].item_no;
    if (item != g_holster_loaded && ReadBGSync() == 0) {
        LoadTownWeapon(item);
    }
    if (g_holster_weapon.frame == nullptr) {
        return;
    }
    TexManager.ReloadTexture(Vif1Packet, kBlock);
    DrawOn(g_holster_weapon, *player, CHARA_TOAN, *where);
}

// In place of a weapon's draw, whoever's (a strap or Xiao's cord stays on while they fight): in the hand while they fight,
// else where it is kept. seen: false for a body left out of its own first-person view.
void HolsterDraw(CCharacter *weapon, CCharacter *body, int chara, int player, bool fighting, bool seen) {
    g_holster_now = &g_holster_worn[player > 0 && player <= coop::kMaxPlayers ? player : 0];
    int &calm = g_holster_now->calm;
    calm = fighting ? 0 : std::min(calm + 1, kCalmFrames);
    const Holster *where = weapon->frame != nullptr && body->frame != nullptr ? Where(chara, player) : nullptr;
    Holster on_strap;
    if (where != nullptr && where == &kHolsters[CHARA_TOAN][0] && seen && WearStrap(*body, on_strap)) {
        where = &on_strap;
    }
    if (where != nullptr && where == &kHolsters[CHARA_XIAO][1] && seen) {
        DrawXiaoCord(*body, *where);
    }
    const bool away = calm >= kCalmFrames && where != nullptr && DrawOn(*weapon, *body, chara, *where);
    if (!away) {
        weapon->Draw();
    }
    if (chara == CHARA_GORO && body->frame != nullptr) {
        arm::Relax(body->frame, away);
    }
}

// dun/gameloop.cpp, the game's player's.
void HolsterDungeonDraw(CCharacter *weapon) {
    const int  player = Resident();
    const bool fighting = BtActStatus.action_on != 0 || BtActStatus.guard_mode != 0 || BtActStatus.recoil_frames > 0 ||
                          lockOnTargetFlag != 0 || CharaMainHandViewFlag != 0;
    HolsterDraw(weapon, &CharaMain, UserStatus->cur_chara, player, fighting, CharaMainHandViewFlag == 0);
}

} // namespace dc::game
