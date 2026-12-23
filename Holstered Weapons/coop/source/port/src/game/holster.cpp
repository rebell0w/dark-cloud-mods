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
#include "holster_clips.hpp"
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
    float       slide = 2.0f; // how far along its length it slides in as it is put away
};

// Per character: on the back, at the belt.
constexpr Holster kToan[2] = {{"jnt2_1", {-2.0f, 4.0f, -1.9f}, {0.55f, -0.83f, 0.0f}, {0, 0, -1}, 1.2f}, // a short slide: a long one lifts his hand over his head
                              {"jnt1_1", {1.5f, 1.2f, 1.0f}, {0.1f, -0.6f, -0.79f}, {1, 0, 0}}}; // against his belt; PlacePouch clears the spot
constexpr Holster kXiao[2] = {{"jnt2_1", {0.08f, -0.63f, -2.18f}, {-0.05f, 0.98f, 0.20f}, {0.59f, 0.19f, -0.78f}, 1.0f}, // up the middle of her back, where her hand finds it (StowBuild/blend/spot.py)
                              {"jnt1_1", {3.40f, -0.61f, -1.31f}, {-0.42f, -0.23f, 0.88f}, {-0.83f, -0.29f, -0.47f}, 1.0f}}; // level at her side under the hem, where her hanging hand leaves it; DrawXiaoCord ties it to her cord
constexpr Holster kGoro[2] = {{"jnt4_1", {2.43f, 2.81f, -1.57f}, {-0.04f, -0.85f, -0.53f}, {0.60f, 0.40f, -0.70f}}, // head down his back from over his shoulder (StowBuild/blend/spot.py)
                              {"jnt3_1", {3.00f, 0.20f, 0.88f}, {-0.01f, 0.70f, -0.71f}, {-0.70f, 0.50f, 0.51f}}}; // handle in his belt, head up behind his shoulder: how his hanging hand holds it
constexpr Holster kUngaga = {"jnt27_1", {-0.26f, -1.10f, -2.85f}, {0.57f, 0.80f, 0.19f}, {-0.46f, 0.13f, 0.88f}, 0.8f}; // across his back from the small of it, the low end out behind his back flap (blend/tiltspot.py); a staff is too long for a belt
constexpr Holster kOsmond = {"hip", {-2.94f, -0.58f, 0.49f}, {-0.04f, 0.03f, 1.0f}, {-1.0f, -0.01f, -0.04f}, 1.0f}; // the propeller is on his back; where his hanging hand leaves it (StowBuild/blend/spot.py)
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

// Draws the weapon with its frame following at (then back on the hand); measure: Toan's sword hangs on his strap there.
void DrawAt(CCharacter &weapon, CFrame &at, bool measure = false) {
    CFrame   *hand = weapon.frame->parent;
    const int followed = weapon.frame->reference;
    Kept      kept(weapon.frame);
    weapon.frame->SetReference(&at);
    weapon.Draw();
    kept.Drawn();
    if (measure) {
        MeasureSword(weapon.frame, at);
    }
    weapon.frame->parent = hand;
    weapon.frame->reference = followed;
    kept.Back();
}

// The holster's frame on this body (the weapon drawn following it hangs there), or null when it has no such joint.
CFrame *HolsterFrame(CCharacter &body, int chara, const Holster &where) {
    char name[16];
    std::strncpy(name, where.joint, sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    CFrame *joint = body.frame->SearchFrame(name);
    if (joint == nullptr) {
        return nullptr;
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
    return &g_holster_frame;
}

// Draws the weapon there. False when this body has no such joint.
bool DrawOn(CCharacter &weapon, CCharacter &body, int chara, const Holster &where) {
    CFrame *holster = HolsterFrame(body, chara, where);
    if (holster == nullptr) {
        return false;
    }
    DrawAt(weapon, *holster, chara == CHARA_TOAN);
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
        // the strap from the cord down to the loop, when the loop hangs clear of the cord (two thin sides, under her dress)
        float centre[3], best = 1e9f;
        int   tie = 0;
        for (int k = 0; k < 3; k++) {
            centre[k] = where.at[k] + tip[k] * 0.45f;
        }
        for (int i = 0; i < 8; i++) {
            float d = 0;
            for (int k = 0; k < 3; k++) {
                d += (kWaist[i][k] - centre[k]) * (kWaist[i][k] - centre[k]);
            }
            if (d < best) {
                best = d;
                tie = i;
            }
        }
        if (best > 0.25f) {
            float strap[4][3];
            for (int k = 0; k < 3; k++) {
                strap[0][k] = kWaist[tie][k];
                strap[2][k] = centre[k] + 0.3f * out[k];
                strap[1][k] = (strap[0][k] + strap[2][k]) * 0.5f + 0.05f * across[k];
                strap[3][k] = (strap[0][k] + strap[2][k]) * 0.5f - 0.05f * across[k];
            }
            AddCord(made, strap, 4, 0.07f, {124, 78, 40});
        }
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
    where = {"jnt2_1", {grip[0], grip[1], grip[2]}, {tip[0], tip[1], tip[2]}, {out[0], out[1], out[2]}, kToan[0].slide};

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

// Goro's stand holds the hammer up in both hands and Osmond's his gun: with it put away their arms would still hold
// nothing up, so they hang at their sides instead, eased in, and back as the weapon is drawn.
namespace arm {

using Vec = std::array<float, 3>;

Vec Row(const float m[4][4], int r) { return {m[r][0], m[r][1], m[r][2]}; }
Vec Add(Vec a, Vec b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec Sub(Vec a, Vec b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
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

// Whether a joint's local matrix can be set: an "srt" joint (every hero's arm) is rebuilt from it scaled, turned and
// moved, which leaves it as set only with no scale or turn on top.
bool Settable(const CFrame *joint) {
    return !joint->srt || ((joint->rot_type & 1) == 0 && std::fabs(joint->scale[0] - 1.0f) < 1e-3f && std::fabs(joint->scale[1] - 1.0f) < 1e-3f &&
                           std::fabs(joint->scale[2] - 1.0f) < 1e-3f);
}

// Sets a joint's local matrix to local (see Settable): an srt joint's position is added to it again.
void SetLocal(CFrame *joint, const float local[4][4]) {
    std::memcpy(joint->local, local, sizeof(joint->local));
    if (joint->srt) {
        for (int c = 0; c < 3; c++) {
            joint->local[3][c] -= joint->position[c];
        }
    }
    joint->world_valid = 0;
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
    float local[4][4];
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            local[i][j] = world[i][0] * inverse[0][j] + world[i][1] * inverse[1][j] + world[i][2] * inverse[2][j] + world[i][3] * inverse[3][j];
        }
    }
    SetLocal(joint, local);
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
            body.weight = relaxed ? std::min(body.weight + 0.08f, 1.0f) : std::max(body.weight - 0.12f, 0.0f); // back to the hammer as he draws it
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

// The joint a frame hangs from, past the game's chain and effector frames ("chn", "eff").
CFrame *Joint(CFrame *frame) {
    for (frame = frame != nullptr ? frame->parent : nullptr; frame != nullptr; frame = frame->parent) {
        if (std::strncmp(frame->name, "chn", 3) != 0 && std::strncmp(frame->name, "eff", 3) != 0) {
            return frame;
        }
    }
    return nullptr;
}

// One arm down his side by weight, in his root's directions (x his left, y up, z ahead); kept takes what it changed.
bool LowerArm(CFrame *root, CFrame *upper, CFrame *elbow, float weight, Kept *kept) {
    if (upper == nullptr || elbow == nullptr || upper->parent == nullptr || Joint(elbow) != upper || !Settable(upper) || !Settable(elbow)) {
        return false;
    }
    kept[0].frame = upper;
    kept[1].frame = elbow;
    std::memcpy(kept[0].local, upper->local, sizeof(kept[0].local));
    std::memcpy(kept[1].local, elbow->local, sizeof(kept[1].local));

    float root_world[4][4], upper_world[4][4], elbow_world[4][4];
    root->GetLWMatrix(root_world);
    upper->GetLWMatrix(upper_world);
    // his own directions: the root's x left, y up, z ahead, except Goro's root, turned a quarter (z his right, x ahead);
    // which side this arm is on from his chest (the joint both arms hang from), as his root can sit off his body
    Vec         left = Unit(Row(root_world, 0)), ahead = Unit(Row(root_world, 2));
    const Vec   up = Unit(Row(root_world, 1));
    CFrame     *chest = Joint(Joint(upper));
    float       chest_world[4][4];
    if (chest != nullptr) {
        chest->GetLWMatrix(chest_world);
    } else {
        std::memcpy(chest_world, root_world, sizeof(chest_world));
    }
    Vec out = Sub(Row(upper_world, 3), Row(chest_world, 3));
    out = Sub(out, Scale(up, Dot(out, up)));
    if (std::fabs(Dot(out, ahead)) > std::fabs(Dot(out, left))) {
        left = Scale(ahead, -1.0f);
        ahead = Unit(Row(root_world, 0));
    }
    const float side = Dot(out, left) >= 0.0f ? 1.0f : -1.0f; // which arm this is
    auto        body = [&](float l, float u, float a) { return Unit(Add(Add(Scale(left, l * side), Scale(up, u)), Scale(ahead, a))); };
    const auto  toward = [weight](Vec now, Vec goal) { return Unit(Add(Scale(Unit(now), 1.0f - weight), Scale(goal, weight))); };
    Aim(upper, upper_world, toward(Row(upper_world, 0), body(0.6f, -1.0f, 0.1f)));    // down his side, out past his belly
    elbow->GetLWMatrix(elbow_world);                                                  // the elbow, as the turned arm carries it
    Aim(elbow, elbow_world, toward(Row(elbow_world, 0), body(0.25f, -1.0f, 0.15f)));  // the forearm clear of it, a little forward
    return true;
}

// The arms that hang while the weapon is put away, by weight: the one holding it (Goro's hammer, Osmond's gun: their
// stands hold it up) and Goro's other hand (jnt18), which holds the hammer too. kept takes what changed, to put back.
bool Lower(CFrame *root, float weight, Kept *kept) { // kept: 4
    if (weight <= 0.0f) {
        return false;
    }
    char    weapon_name[] = "weapon", upper_name[] = "jnt18_1", elbow_name[] = "jnt18_2";
    CFrame *wrist = Joint(root->SearchFrame(weapon_name)), *elbow = Joint(wrist), *upper = Joint(elbow);
    bool    any = LowerArm(root, upper, elbow, weight, &kept[0]);
    CFrame *other = root->SearchFrame(upper_name);
    if (other != nullptr && other != upper) {
        any |= LowerArm(root, other, other->SearchFrame(elbow_name), weight, &kept[2]);
    }
    return any;
}

// Last first: a joint both lowered and reached goes back to the motion's.
template <int N> void PutBack(Kept (&kept)[N]) {
    for (int i = N - 1; i >= 0; i--) {
        if (Kept &one = kept[i]; one.frame != nullptr) {
            std::memcpy(one.frame->local, one.local, sizeof(one.local));
            one.frame->world_valid = 0;
            one.frame = nullptr;
        }
    }
}

} // namespace arm

// Putting the weapon away and drawing it, instead of it jumping between hand and holster: the arm that holds it reaches
// for the holster, the weapon turns as it goes and slides in along its length, and the arm goes back to what the motion
// has it doing; drawing is the same backwards, quicker (he is already swinging). The arm: two-bone IK of the upper arm
// and elbow, as Instruments' instrument_look.cpp, eased over the motion's pose.
namespace stow {

using arm::Add;
using arm::Cross;
using arm::Dot;
using arm::Row;
using arm::Scale;
using arm::Unit;
using arm::Vec;

Vec   Sub(Vec a, Vec b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
float Length(Vec a) { return std::sqrt(Dot(a, a)); }

// Row vectors, as the game's matrices: v' = v * m.
void Multiply(const float a[4][4], const float b[4][4], float out[4][4]) {
    float r[4][4];
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            r[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + a[i][3] * b[3][j];
        }
    }
    std::memcpy(out, r, sizeof(r));
}

void Inverse(const float m[4][4], float out[4][4]) {
    sceVu0FMATRIX in, inv;
    std::memcpy(in, m, sizeof(in));
    sceVu0InversMatrix(inv, in);
    std::memcpy(out, inv, sizeof(inv));
}

float Ease(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

enum Mode { kHand, kStowing, kAway, kDrawing };
constexpr int   kStowFrames = 40, kDrawFrames = 16;

// How far along each part is: the arm's reach for the holster, the weapon's turn from the hand's way to the holster's,
// its move from the hand to the holster's mouth, and its slide from the mouth in.
struct Pose {
    float reach = 0.0f, turn = 0.0f, grip = 0.0f, slide = 0.0f;
    float frame = -1.0f; // a hand-made clip's frame (holster_clips.hpp), -1 for none
};

// The hand-made put-away for this hero and place, made in Blender on the hero's own bones (holster_clips.hpp).
const holster_clips::Clip *ClipFor(int chara, int place) {
    for (const holster_clips::Clip &clip : holster_clips::kClips) {
        if (clip.chara == chara && clip.place == place) {
            return &clip;
        }
    }
    // Ungaga and Osmond keep their weapon in one spot whichever is picked: the back's clip
    for (const holster_clips::Clip &clip : holster_clips::kClips) {
        if (clip.chara == chara && clip.place == 1 && (chara == 4 || chara == CHARA_OSMOND)) { // 4: Ungaga
            return &clip;
        }
    }
    return nullptr;
}

constexpr int kClipDrawFrames = 24; // drawing plays the put-away backwards, this many frames

// A clip's pose at frame (a put-away's own frame; a draw plays them backwards): how much of the arm is the clip's (eased
// in from the motion and back out), and the weapon in the hand turning to the holster's way, or in the holster.
Pose ClipPose(const holster_clips::Clip &clip, float frame) {
    const int   last = clip.frames - 1;
    frame = std::clamp(frame, 0.0f, static_cast<float>(last));
    const int   k = std::min(static_cast<int>(frame), last - 1);
    const float f = frame - static_cast<float>(k);
    Pose pose;
    pose.frame = frame;
    pose.reach = std::min(Ease(frame / 8.0f), Ease((static_cast<float>(last) - frame) / 10.0f));
    if (frame <= static_cast<float>(clip.release)) {
        pose.turn = clip.weapon_turn[k] + (clip.weapon_turn[k + 1] - clip.weapon_turn[k]) * f;
        pose.grip = 0.0f; // in the hand: the hand takes it where it goes
        pose.slide = 1.0f;
    } else {
        pose.turn = pose.grip = pose.slide = 1.0f; // let go: in the holster
    }
    return pose;
}

Pose At(int mode, int t, float from) {
    const float f = static_cast<float>(t);
    switch (mode) {
    case kStowing: // 0-16 the hand to the mouth, turning it; 16-24 in; 24-40 the arm back
        return {f < 24.0f ? Ease(f / 16.0f) : 1.0f - Ease((f - 24.0f) / 16.0f), Ease(f / 16.0f), Ease((f - 8.0f) / 8.0f), Ease((f - 16.0f) / 8.0f)};
    case kAway:
        return {0.0f, 1.0f, 1.0f, 1.0f};
    case kDrawing: // 0-4 the hand to it; 4-7 out; 7-16 into the swing
        return {f < 7.0f ? from + (1.0f - from) * Ease(f / 4.0f) : 1.0f - Ease((f - 7.0f) / 9.0f), 1.0f - Ease((f - 7.0f) / 7.0f),
                1.0f - Ease((f - 7.0f) / 6.0f), 1.0f - Ease((f - 4.0f) / 3.0f)};
    default:
        return {};
    }
}

struct Body {
    const CFrame *root = nullptr;
    int           mode = kHand, t = 0, back = 0; // back: a put-away the fight broke off, played backwards
    float         from = 0.0f;                   // the reach a draw starts from
    int           chara = -1;
    float         holster[4][4] = {};            // the holster in the root's space, at the last draw
    float         length = 2.0f;                 // its Holster::slide
    bool          known = false;
    Pose          pose;
    float         hinge[3] = {};                 // the elbow's hinge in the upper arm's axes, as a motion last bent it
    bool          hinged = false;
    int           way = 0;                       // which way round the elbow goes this reach (1, -1; 0 not chosen)
    const holster_clips::Clip *clip = nullptr;   // the hand-made put-away, when this hero and place have one
    unsigned      seen = 0;                      // the step it was last stepped
};
Body     g_holster_stow[8];
unsigned g_holster_steps = 0;

Body *Find(const CFrame *root, bool make) {
    if (root == nullptr) {
        return nullptr;
    }
    Body *free = nullptr;
    for (Body &body : g_holster_stow) {
        if (body.root == root) {
            return &body;
        }
        if (free == nullptr && body.root == nullptr) {
            free = &body;
        }
    }
    if (make && free == nullptr) { // full: bodies come and go (towns, joiners), the longest unseen gives way
        free = &g_holster_stow[0];
        for (Body &body : g_holster_stow) {
            free = body.seen < free->seen ? &body : free;
        }
    }
    if (make) {
        *free = {};
        free->root = root;
        return free;
    }
    return nullptr;
}

// From the weapon's draw, once a frame: where it should be now. holster: the holster's frame, null when it has none;
// rest: put away (calm, a holster); snap: straight there, no animation (first person, another character).
Pose Step(CFrame *root, CFrame *holster, float length, bool rest, bool snap, int chara, int place) {
    if (root == nullptr) {
        return rest ? At(kAway, 0, 0) : Pose{};
    }
    std::lock_guard<std::mutex> lock(arm::g_holster_arms_mutex);
    Body *body = Find(root, true);
    body->seen = ++g_holster_steps;
    if (snap || body->chara != chara || holster == nullptr) {
        body->mode = rest ? kAway : kHand;
        body->t = body->back = 0;
    }
    body->chara = chara;
    body->clip = ClipFor(chara, place);
    if (const holster_clips::Clip *clip = body->clip; clip != nullptr) {
        const int last = clip->frames - 1;
        switch (body->mode) {
        case kHand:
            if (rest) {
                body->mode = kStowing;
                body->t = 0;
            }
            break;
        case kStowing:
            if (!rest && body->t > clip->release) { // let go of it already: draw it again from where the arm is
                body->mode = kDrawing;
                body->t = std::max(0, (last - body->t) * kClipDrawFrames / last);
            } else if (!rest) {
                body->t -= 2; // still in the hand: it comes back with it
                if (body->t <= 0) {
                    body->mode = kHand;
                }
            } else if (++body->t >= last) {
                body->mode = kAway;
            }
            break;
        case kAway:
            if (!rest) {
                body->mode = kDrawing;
                body->t = 0;
            }
            break;
        case kDrawing:
            if (rest) {
                body->mode = kStowing;
                body->t = std::clamp(last - body->t * last / kClipDrawFrames, 0, last);
            } else if (++body->t >= kClipDrawFrames) {
                body->mode = kHand;
            }
            break;
        }
        switch (body->mode) {
        case kStowing:
            body->pose = ClipPose(*clip, static_cast<float>(body->t));
            break;
        case kDrawing:
            body->pose = ClipPose(*clip, static_cast<float>(last) * (1.0f - static_cast<float>(body->t) / kClipDrawFrames));
            break;
        default:
            body->pose = At(body->mode, 0, 0.0f);
            break;
        }
    } else {
    switch (body->mode) {
    case kHand:
        if (rest) {
            body->mode = kStowing;
            body->t = 0;
        }
        break;
    case kStowing:
        if (!rest && body->t >= 20) { // in already: draw it again
            body->from = body->pose.reach;
            body->mode = kDrawing;
            body->t = 0;
        } else if (!rest) {
            body->t -= 2; // not in yet: the hand comes back with it
            if (body->t <= 0) {
                body->mode = kHand;
            }
        } else if (++body->t >= kStowFrames) {
            body->mode = kAway;
        }
        break;
    case kAway:
        if (!rest) {
            body->from = 0.0f;
            body->mode = kDrawing;
            body->t = 0;
        }
        break;
    case kDrawing:
        if (rest) {
            body->mode = kStowing;
            body->t = 0;
        } else if (++body->t >= kDrawFrames) {
            body->mode = kHand;
        }
        break;
    }
    body->pose = At(body->mode, body->t, body->from);
    }
    if (holster != nullptr && root != nullptr) {
        float h[4][4], r[4][4], inverse[4][4];
        holster->GetLWMatrix(h);
        root->GetLWMatrix(r);
        Inverse(r, inverse);
        Multiply(h, inverse, body->holster);
        body->length = length;
        body->known = true;
    }
    return body->pose;
}

// Whether the arm is reaching (Reach changes it).
bool Reaching(const CFrame *root) {
    std::lock_guard<std::mutex> lock(arm::g_holster_arms_mutex);
    const Body *body = Find(root, false);
    return body != nullptr && body->known && body->pose.reach > 0.001f;
}

bool Resting(const CFrame *root) {
    std::lock_guard<std::mutex> lock(arm::g_holster_arms_mutex);
    const Body *body = Find(root, false);
    return body != nullptr && (body->mode == kStowing || body->mode == kAway);
}

// The holster's matrix in the world with the weapon slid out of it by (1 - slide) of the way (its length is its z).
void Mouth(const float holster[4][4], float slide, float length, float out[4][4]) {
    std::memcpy(out, holster, sizeof(float) * 16);
    const Vec along = Unit(Row(holster, 2));
    for (int c = 0; c < 3; c++) {
        out[3][c] -= along[c] * length * (1.0f - slide);
    }
}

// Rotation part as a quaternion (x, y, z, w) of a matrix whose rows are unit axes.
std::array<float, 4> Quat(const float m[4][4]) {
    std::array<float, 4> q{};
    const float          trace = m[0][0] + m[1][1] + m[2][2];
    if (trace > 0.0f) {
        const float s = std::sqrt(trace + 1.0f) * 2.0f;
        q = {(m[1][2] - m[2][1]) / s, (m[2][0] - m[0][2]) / s, (m[0][1] - m[1][0]) / s, 0.25f * s};
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        const float s = std::sqrt(1.0f + m[0][0] - m[1][1] - m[2][2]) * 2.0f;
        q = {0.25f * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[1][2] - m[2][1]) / s};
    } else if (m[1][1] > m[2][2]) {
        const float s = std::sqrt(1.0f + m[1][1] - m[0][0] - m[2][2]) * 2.0f;
        q = {(m[0][1] + m[1][0]) / s, 0.25f * s, (m[1][2] + m[2][1]) / s, (m[2][0] - m[0][2]) / s};
    } else {
        const float s = std::sqrt(1.0f + m[2][2] - m[0][0] - m[1][1]) * 2.0f;
        q = {(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25f * s, (m[0][1] - m[1][0]) / s};
    }
    return q;
}

void FromQuat(const std::array<float, 4> &q, float m[4][4]) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float rows[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},
                              {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
                              {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)}};
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            m[r][c] = rows[r][c];
        }
    }
}

// a's way turned toward b's by k (slerp), placed at a's position moved toward b's by grip; scale as a's toward b's.
void Blend(const float a[4][4], const float b[4][4], float k, float grip, float out[4][4]) {
    float ua[4][4] = {}, ub[4][4] = {};
    float sa[3], sb[3];
    for (int r = 0; r < 3; r++) {
        sa[r] = Length(Row(a, r));
        sb[r] = Length(Row(b, r));
        for (int c = 0; c < 3; c++) {
            ua[r][c] = a[r][c] / std::max(sa[r], 1e-6f);
            ub[r][c] = b[r][c] / std::max(sb[r], 1e-6f);
        }
    }
    std::array<float, 4> qa = Quat(ua), qb = Quat(ub);
    float                cos = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
    if (cos < 0.0f) {
        cos = -cos;
        for (float &v : qb) {
            v = -v;
        }
    }
    float wa = 1.0f - k, wb = k;
    if (cos < 0.9995f) {
        const float angle = std::acos(cos), sin = std::sin(angle);
        wa = std::sin((1.0f - k) * angle) / sin;
        wb = std::sin(k * angle) / sin;
    }
    std::array<float, 4> q{};
    for (int i = 0; i < 4; i++) {
        q[i] = qa[i] * wa + qb[i] * wb;
    }
    const float l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (float &v : q) {
        v /= l;
    }
    FromQuat(q, out);
    for (int r = 0; r < 3; r++) {
        const float s = sa[r] + (sb[r] - sa[r]) * k;
        for (int c = 0; c < 3; c++) {
            out[r][c] *= s;
        }
        out[r][3] = 0.0f;
    }
    for (int c = 0; c < 3; c++) {
        out[3][c] = a[3][c] + (b[3][c] - a[3][c]) * grip;
    }
    out[3][3] = 1.0f;
}

CFrame g_holster_between;

// Draws the weapon on its way between the hand (hand: the body's weapon frame) and the holster.
void DrawBetween(CCharacter &weapon, CFrame *hand, CFrame *holster, float length, const Pose &pose) {
    float in_hand[4][4], at[4][4], mouth[4][4];
    hand->GetLWMatrix(in_hand);
    holster->GetLWMatrix(at);
    Mouth(at, pose.slide, length, mouth);
    CFrame &between = g_holster_between;
    between.parent = nullptr;
    between.reference = false;
    float m[4][4];
    Blend(in_hand, mouth, pose.turn, pose.grip, m);
    sceVu0FMATRIX matrix;
    std::memcpy(matrix, m, sizeof(matrix));
    between.SetTransMatrix(matrix);
    DrawAt(weapon, between);
}

// Turns a joint about its own origin, in the world, by the rotation that takes from onto to (world: the joint's world
// matrix, made the new one).
void TurnJoint(CFrame *joint, float world[4][4], Vec from, Vec to) {
    for (int r = 0; r < 3; r++) {
        const Vec axis = arm::Turned(Row(world, r), Unit(from), Unit(to));
        for (int c = 0; c < 3; c++) {
            world[r][c] = axis[c];
        }
    }
    float parent[4][4], inverse[4][4], local[4][4];
    joint->parent->GetLWMatrix(parent);
    Inverse(parent, inverse);
    Multiply(world, inverse, local);
    arm::SetLocal(joint, local);
}

// gameutil.cpp SetMotionEX, before the skin bends: the arm holding the weapon reaches for the holster by the pose's
// reach. The arm is the weapon frame's wrist, elbow and upper arm (every hero's names differ). kept (2) takes what changed.
// A joint's local turn as the clip has it: arm joints take the clip's own, body joints the clip's turn from the idle
// pose on top of the motion's; by weight from the motion's.
void PlayJoint(CFrame *joint, const float clip[4], const float idle[4], bool arm_joint, float weight) {
    if (joint == nullptr || !arm::Settable(joint)) {
        return;
    }
    float now[4][4], want[4][4] = {};
    std::memcpy(now, joint->local, sizeof(now));
    want[3][3] = 1.0f;
    FromQuat({clip[0], clip[1], clip[2], clip[3]}, want);
    if (!arm_joint) { // rows: clip * idle^T * motion
        float idle_m[4][4] = {}, idle_t[4][4] = {}, a[4][4];
        FromQuat({idle[0], idle[1], idle[2], idle[3]}, idle_m);
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 3; c++) {
                idle_t[r][c] = idle_m[c][r];
            }
        }
        idle_t[3][3] = 1.0f;
        float motion[4][4] = {};
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 3; c++) {
                motion[r][c] = now[r][c];
            }
        }
        motion[3][3] = 1.0f;
        Multiply(want, idle_t, a);
        Multiply(a, motion, want);
    }
    float blended[4][4];
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            blended[r][c] = 0.0f;
        }
    }
    Blend(now, want, weight, 0.0f, blended); // the turn only; the joint stays where the motion has it
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            joint->local[r][c] = blended[r][c];
        }
    }
    joint->world_valid = 0;
}

void Play(CFrame *root, const holster_clips::Clip &clip, const Pose &pose) {
    const int   last = clip.frames - 1;
    const float frame = std::clamp(pose.frame, 0.0f, static_cast<float>(last));
    const int   k = std::min(static_cast<int>(frame), last - 1);
    const float f = frame - static_cast<float>(k);
    for (int j = 0; j < 6; j++) {
        char name[16];
        std::strncpy(name, clip.joints[j], sizeof(name) - 1);
        name[sizeof(name) - 1] = '\0';
        CFrame *joint = root->SearchFrame(name);
        // the clip's turn between its two frames
        float a[4][4] = {}, b[4][4] = {}, m[4][4];
        a[3][3] = b[3][3] = 1.0f;
        FromQuat({clip.turn[k][j][0], clip.turn[k][j][1], clip.turn[k][j][2], clip.turn[k][j][3]}, a);
        FromQuat({clip.turn[k + 1][j][0], clip.turn[k + 1][j][1], clip.turn[k + 1][j][2], clip.turn[k + 1][j][3]}, b);
        Blend(a, b, f, 0.0f, m);
        const std::array<float, 4> q = Quat(m);
        const float                turn[4] = {q[0], q[1], q[2], q[3]};
        PlayJoint(joint, turn, clip.idle[j], clip.arm[j], pose.reach);
    }
}

void Reach(CFrame *root, arm::Kept *kept) {
    Pose  pose;
    float local[4][4], length;
    int   chosen;
    const holster_clips::Clip *clip = nullptr;
    {
        std::lock_guard<std::mutex> lock(arm::g_holster_arms_mutex);
        const Body *body = Find(root, false);
        if (body == nullptr || !body->known || body->pose.reach <= 0.001f) {
            return;
        }
        pose = body->pose;
        length = body->length;
        chosen = body->way;
        clip = body->clip;
        std::memcpy(local, body->holster, sizeof(local));
    }
    if (clip != nullptr && pose.frame >= 0.0f) {
        Play(root, *clip, pose);
        return;
    }
    char    weapon_name[] = "weapon";
    CFrame *grip = root->SearchFrame(weapon_name);
    CFrame *wrist = arm::Joint(grip), *elbow = arm::Joint(wrist), *upper = arm::Joint(elbow);
    if (upper == nullptr || upper->parent == nullptr || !arm::Settable(upper) || !arm::Settable(elbow)) {
        return;
    }
    float root_world[4][4], holster[4][4], goal_matrix[4][4];
    root->GetLWMatrix(root_world);
    Multiply(local, root_world, holster);
    Mouth(holster, pose.slide, length, goal_matrix);
    const Vec goal = Row(goal_matrix, 3);

    // which way the elbow would go, in his own directions (the root's: x his left, y up, z ahead; out: away from his middle)
    float upper_world[4][4];
    upper->GetLWMatrix(upper_world);
    const Vec   left = Unit(Row(root_world, 0)), up = Unit(Row(root_world, 1)), ahead = Unit(Row(root_world, 2));
    const auto  mine = [&](Vec v) { return Vec{Dot(v, left), Dot(v, up), Dot(v, ahead)}; };
    const Vec   s_body = mine(Sub(Row(upper_world, 3), Row(root_world, 3))), g_body = mine(Sub(goal, Row(root_world, 3)));
    const float side = s_body[0] >= 0.0f ? 1.0f : -1.0f;
    const auto  his = [&](Vec v) { return Unit(Add(Add(Scale(left, v[0] * side), Scale(up, v[1])), Scale(ahead, v[2]))); }; // v: out, up, ahead
    // Over the shoulder the elbow goes up and ahead, the hand back down behind it; lower, out and back (his own hip, his
    // back from below); across to the other hip, out and ahead. Eased between, so it never jumps as the holster moves.
    const float high = Ease((g_body[1] - s_body[1] + 1.2f) / 1.0f), across = Ease(-g_body[0] * side / 1.0f);
    const Vec   low = Add(Scale(Vec{0.8f, -0.2f, -0.6f}, 1.0f - across), Scale(Vec{0.6f, -0.2f, 0.7f}, across));
    const Vec   pole = his(Add(Scale(low, 1.0f - high), Scale(Vec{0.6f, 0.6f, 0.5f}, high)));
    // How far an upper arm's way is past what a shoulder does: behind him (about 30 degrees held out level, less raised,
    // more as it hangs down), or across his body behind him.
    const auto strain = [&](Vec bone) {
        const float out = Dot(bone, left) * side, rise = Dot(bone, up), front = Dot(bone, ahead);
        return std::max(0.0f, -0.5f - 0.3f * std::max(0.0f, -rise) + 0.3f * std::max(0.0f, rise) - front) + std::max(0.0f, -0.15f - out - std::max(0.0f, front));
    };

    // The elbow is a hinge: the axis it bends about, as the motion bends it now, in the upper arm's own axes (an arm
    // held straight: as one last bent). The arm only ever bends that way, so it never bends back or sideways.
    float hinge_local[3];
    {
        float elbow_world[4][4], wrist_world[4][4];
        elbow->GetLWMatrix(elbow_world);
        wrist->GetLWMatrix(wrist_world);
        const Vec   s = Row(upper_world, 3), e = Row(elbow_world, 3), w = Row(wrist_world, 3);
        const Vec   bent = Cross(Sub(e, s), Sub(w, e));
        const float sin = Length(bent) / std::max(Length(Sub(e, s)) * Length(Sub(w, e)), 1e-6f);
        std::lock_guard<std::mutex> lock(arm::g_holster_arms_mutex);
        Body *body = Find(root, false);
        if (body == nullptr) {
            return;
        }
        if (sin > 0.15f) {
            for (int i = 0; i < 3; i++) {
                body->hinge[i] = Dot(Unit(bent), Unit(Row(upper_world, i)));
            }
            body->hinged = true;
        }
        if (!body->hinged) {
            return; // never seen it bend: no telling which way it may
        }
        std::memcpy(hinge_local, body->hinge, sizeof(hinge_local));
    }

    kept[0].frame = upper;
    kept[1].frame = elbow;
    std::memcpy(kept[0].local, upper->local, sizeof(kept[0].local));
    std::memcpy(kept[1].local, elbow->local, sizeof(kept[1].local));
    // The hand turns with the forearm, so the forearm's bone here runs from the elbow to the grip in the hand: two-bone IK
    // straight onto where the grip should be now.
    {
        float elbow_world[4][4], grip_world[4][4];
        upper->GetLWMatrix(upper_world);
        elbow->GetLWMatrix(elbow_world);
        grip->GetLWMatrix(grip_world);
        const Vec s = Row(upper_world, 3), e = Row(elbow_world, 3), w = Row(grip_world, 3);
        const Vec target = Add(w, Scale(Sub(goal, w), pose.reach));
        const float a = Length(Sub(e, s)), b = Length(Sub(w, e));
        if (a < 1e-3f || b < 1e-3f) {
            return;
        }
        // never folded tighter than 35 degrees at the elbow, never quite straight
        const float folded = std::sqrt(a * a + b * b - 2.0f * a * b * std::cos(0.61f));
        const Vec   to_target = Sub(target, s);
        const float d = std::clamp(Length(to_target), std::min(folded, Length(Sub(w, s))), a + b - 0.01f); // (or as the motion folds it)
        const Vec   u = Unit(to_target);

        // the plane it bends in, by its normal (the hinge's new way): every elbow that reaches lies on a circle about the
        // reach; the one nearest the elbow's way that no shoulder would refuse, come to from the motion's own (the hinge
        // as the motion has it, swung onto the reach) round the way that strains the shoulder least
        Vec hinge = Add(Add(Scale(Unit(Row(upper_world, 0)), hinge_local[0]), Scale(Unit(Row(upper_world, 1)), hinge_local[1])),
                        Scale(Unit(Row(upper_world, 2)), hinge_local[2]));
        const Vec bone = Unit(Sub(e, s));
        hinge = Unit(Sub(hinge, Scale(bone, Dot(hinge, bone))));
        Vec carried = arm::Turned(hinge, Unit(Sub(w, s)), u);
        carried = Unit(Sub(carried, Scale(u, Dot(carried, u))));
        if (Length(carried) < 0.5f) {
            return;
        }
        const Vec   across_u = Unit(Cross(u, carried));
        const float cos = std::clamp((a * a + d * d - b * b) / (2.0f * a * d), -1.0f, 1.0f), sin = std::sqrt(1.0f - cos * cos);
        const auto  normal_at = [&](float turn) { return Add(Scale(carried, std::cos(turn)), Scale(across_u, std::sin(turn))); };
        const auto  bone_at = [&](float turn) { return Add(Scale(u, cos), Scale(Unit(Cross(u, normal_at(turn))), sin)); };
        const auto  cost = [&](float turn) { return 4.0f * strain(bone_at(turn)) - Dot(Unit(Cross(u, normal_at(turn))), pole); };
        constexpr float kTau = 6.2831853f;
        float           best = 0.0f;
        for (int i = 1; i < 72; i++) {
            best = cost(kTau * i / 72.0f) < cost(best) ? kTau * i / 72.0f : best;
        }
        for (float step = kTau / 144.0f; step > 0.002f; step *= 0.5f) { // finer, so it glides as the reach moves
            best = cost(best - step) < cost(best) ? best - step : cost(best + step) < cost(best) ? best + step : best;
        }
        best = std::fmod(best + kTau, kTau);
        float worst[2] = {}, ways[2] = {best, best - kTau};
        for (int k = 0; k < 2; k++) {
            for (int j = 1; j <= 12; j++) {
                worst[k] = std::max(worst[k], strain(bone_at(ways[k] * j / 12.0f)));
            }
        }
        int pick = worst[0] * 10.0f + std::fabs(ways[0]) * 0.01f <= worst[1] * 10.0f + std::fabs(ways[1]) * 0.01f ? 1 : -1;
        if (chosen != 0 && pose.reach > 0.1f) {
            pick = chosen; // kept once it is under way, so the elbow never swaps sides mid-reach
        } else {
            std::lock_guard<std::mutex> lock(arm::g_holster_arms_mutex);
            if (Body *body = Find(root, false); body != nullptr) {
                body->way = pick;
            }
        }
        float way = pick > 0 ? ways[0] : ways[1];
        way = std::fabs(way) > 4.7f ? (pick > 0 ? ways[1] : ways[0]) : way; // (near the motion's own: never round the long way)
        const Vec   normal = normal_at(way * pose.reach); // from the motion's own, as it reaches
        const Vec   bend = Unit(Cross(u, normal));
        const Vec   new_e = Add(s, Scale(Add(Scale(u, cos), Scale(bend, sin)), a));
        const Vec   new_bone = Unit(Sub(new_e, s));

        // the upper arm: its bone onto the new one and its hinge onto the plane's normal, as one turn
        const Vec from[3] = {bone, hinge, Cross(bone, hinge)};
        const Vec to[3] = {new_bone, normal, Cross(new_bone, normal)};
        for (int r = 0; r < 3; r++) {
            const Vec axis = Row(upper_world, r);
            Vec       turned{};
            for (int k = 0; k < 3; k++) {
                turned = Add(turned, Scale(to[k], Dot(axis, from[k])));
            }
            for (int c = 0; c < 3; c++) {
                upper_world[r][c] = turned[c];
            }
        }
        float parent[4][4], inverse[4][4], upper_local[4][4];
        upper->parent->GetLWMatrix(parent);
        Inverse(parent, inverse);
        Multiply(upper_world, inverse, upper_local);
        arm::SetLocal(upper, upper_local);

        // the forearm onto the target, the grip with it
        elbow->GetLWMatrix(elbow_world);
        grip->GetLWMatrix(grip_world);
        TurnJoint(elbow, elbow_world, Sub(Row(grip_world, 3), Row(elbow_world, 3)), Sub(Add(s, Scale(u, d)), Row(elbow_world, 3)));
    }
}

} // namespace stow

// A body's arms as its weapon has them: lowered while it is put away, reaching for the holster; kept takes what changed.
void Pose(CFrame *root, arm::Kept (&kept)[6]) {
    arm::Lower(root, arm::Weight(root), kept);
    stow::Reach(root, &kept[4]);
}

int Resident() { return coop::ResidentPlayer() > 0 ? coop::ResidentPlayer() : 1; }

thread_local arm::Kept           t_holster_lowered[6]; // HolsterPoseMotion's, for HolsterRest
thread_local std::optional<Kept> t_holster_kept;       // the matrices as the motion alone leaves them

// Whether Pose changes this body's arms.
bool Posed(const CFrame *root) { return root != nullptr && (arm::Weight(root) > 0.0f || stow::Reaching(root)); }

} // namespace

// gameutil.cpp SetMotionEX, before the skin bends: the arms lowered and reaching for the holster (Pose) for the skin alone.
// HolsterRest, once it has bent: the bones as the motion left them (the step reads them, so nothing here is shared between
// the copies).
void HolsterPoseMotion(CFrame *frame) {
    if (Posed(frame)) {
        t_holster_kept.emplace(frame);
        Pose(frame, t_holster_lowered);
    }
}

void HolsterRest() {
    if (t_holster_kept) {
        t_holster_kept->Drawn();
        arm::PutBack(t_holster_lowered);
        t_holster_kept->Back();
        t_holster_kept.reset();
    }
}

// editloop.cpp, a town being loaded, and a joiner's state set (netplay_stateset.cpp): the textures went with the last place.
void HolsterTownLoad() {
    g_holster_loaded = -1;
    g_holster_weapon.Initialize();
}

// In place of a body's draw; player: whose body (-1 the game's player on this copy). The arms are drawn as the skin has them
// (Pose: a piece with a mesh of its own, a glove), then put back.
void DrawPouched(CCharacter *body, int chara, int player);

void HolsterBodyDraw(CCharacter *body, int chara, int player) {
    arm::Kept           posed[6];
    std::optional<Kept> arm_kept;
    if (Posed(body->frame)) {
        arm_kept.emplace(body->frame);
        Pose(body->frame, posed);
    }
    DrawPouched(body, chara, player < 0 ? Resident() : player);
    if (arm_kept) {
        arm_kept->Drawn();
        arm::PutBack(posed);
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
// else where it is kept, and put away and drawn by hand in between. seen: false for a body left out of its own
// first-person view.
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
    CFrame *root = body->frame, *holster = where != nullptr ? HolsterFrame(*body, chara, *where) : nullptr;
    // the hand as the body was drawn: posed before the step, as its skin was
    arm::Kept           posed[6];
    std::optional<Kept> arm_kept;
    if (Posed(root)) {
        arm_kept.emplace(root);
        Pose(root, posed);
    }
    const stow::Pose pose = stow::Step(root, holster, where != nullptr ? where->slide : 0.0f, calm >= kCalmFrames && holster != nullptr, !seen, chara,
                                         where == &kHolsters[chara][1] ? 2 : 1);
    if (holster != nullptr && pose.turn >= 1.0f && pose.grip >= 1.0f && pose.slide >= 1.0f) {
        DrawAt(*weapon, *holster, chara == CHARA_TOAN);
    } else if (holster != nullptr && weapon->frame->parent != nullptr && (pose.turn > 0.0f || pose.grip > 0.0f)) {
        stow::DrawBetween(*weapon, weapon->frame->parent, holster, where->slide, pose);
    } else {
        weapon->Draw();
    }
    if (arm_kept) {
        arm_kept->Drawn();
        arm::PutBack(posed);
        arm_kept->Back();
    }
    if (root != nullptr) {
        arm::Relax(root, (chara == CHARA_GORO || chara == CHARA_OSMOND) && stow::Resting(root));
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
