// Shader packs: what lights a room besides its fires, told to the pack each tick (gfx::ShaderPackWindow, ShaderPackLight).
// The rooms' models mark what shines by itself with the 'c' name flag ("mado__C"): the window panes by day, the lamp
// shades by night. Panes are flat and face into the room; the rest are lamps. The towns' houses do the same from outside:
// after dark the game swaps their "win1", "light1" for a shining "win2__C", "light2__C".
#include "room_light.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <type_traits>
#include <vector>

#include "editground.hpp"
#include "framevu1.hpp"
#include "gfx/gfx.hpp"
#include "mapparts.hpp"
#include "objanime.hpp"
#include "render/draw3d.hpp"
#include "vu0_ops.hpp"

namespace dc::game {

const void *ShineFrameBlock(CFrame *frame); // room_light_visual.cpp

namespace {

constexpr float kJoin = 0.3f;        // corners this near are one patch of glass
constexpr float kLampReach = 7.0f;   // pieces this near are one lamp
constexpr float kLampSize = 16.0f;   // wider than this is no lamp (a painted sky)

struct Vec {
    float x, y, z;
    Vec operator+(const Vec &o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec operator-(const Vec &o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec operator*(float s) const { return {x * s, y * s, z * s}; }
};
float Dot(const Vec &a, const Vec &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec   Cross(const Vec &a, const Vec &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Length(const Vec &a) { return std::sqrt(Dot(a, a)); }

struct Lamp {
    Vec   low, high;
    float area;
};

struct Shine {
    std::vector<gfx::ShaderPackPane> panes;
    std::vector<Lamp>                lamps;
    std::size_t                      seen = 0; // what it was read from
};

Shine              s_pack_shine; // the room's
std::string        s_pack_room;  // whose they are
std::vector<Shine> s_pack_town;  // a town's, part by part
int                s_pack_town_no = -1, s_pack_next = 0;

// The model's triangles in the world. The renderer lets go of their indices once they are on the GPU; the corners stay,
// in order. A stretch of them is a strip or single triangles: those of one face name a corner twice.
void Triangles(CFrame *frame, const render::Draw3DVisual &model, std::vector<std::array<Vec, 3>> &out) {
    sceVu0FMATRIX matrix;
    frame->GetLWMatrix(matrix);
    std::vector<Vec> corners;
    for (const gfx::Vertex3D &vertex : model.vertices) {
        const float point[4] = {vertex.position[0], vertex.position[1], vertex.position[2], 1.0f};
        float       world[4];
        vu0::Apply(world, matrix, point);
        corners.push_back({world[0], world[1], world[2]});
    }
    std::size_t listed = 0, stripped = 0, first = 0;
    for (const render::Draw3DStrip &strip : model.strips) {
        listed += strip.index_count;
        stripped += strip.index_count / 3 + 2;
    }
    for (const render::Draw3DStrip &strip : model.strips) {
        const std::size_t count = strip.index_count / 3;
        bool              single = listed == corners.size();
        if (!single && stripped != corners.size() && count > 1 && first + 3 < corners.size()) {
            for (std::size_t k = 0; k < 3; k++) {
                single |= Length(corners[first + 3] - corners[first + k]) < 1e-3f;
            }
        }
        const std::size_t used = single ? count * 3 : count + 2;
        if (first + used > corners.size()) {
            out.clear();
            return;
        }
        for (std::size_t k = 0; k < count; k++) {
            const std::size_t a = first + (single ? k * 3 : k), odd = single ? 0 : k & 1;
            out.push_back({corners[a], corners[a + 1 + odd], corners[a + 2 - odd]});
        }
        first += used;
    }
    if (first != corners.size()) {
        out.clear();
    }
}

void AddLamp(std::vector<Lamp> &lamps, Lamp lamp) {
    for (std::size_t i = 0; i < lamps.size();) {
        const Lamp &o = lamps[i];
        const Vec   gap = {std::max({lamp.low.x - o.high.x, o.low.x - lamp.high.x, 0.0f}), std::max({lamp.low.y - o.high.y, o.low.y - lamp.high.y, 0.0f}),
                           std::max({lamp.low.z - o.high.z, o.low.z - lamp.high.z, 0.0f})};
        if (Length(gap) > kLampReach) {
            i++;
            continue;
        }
        lamp = {{std::min(lamp.low.x, o.low.x), std::min(lamp.low.y, o.low.y), std::min(lamp.low.z, o.low.z)},
                {std::max(lamp.high.x, o.high.x), std::max(lamp.high.y, o.high.y), std::max(lamp.high.z, o.high.z)},
                lamp.area + o.area};
        lamps.erase(lamps.begin() + static_cast<std::ptrdiff_t>(i));
        i = 0;
    }
    lamps.push_back(lamp);
}

void AddPatch(Shine &out, const std::vector<std::array<Vec, 3>> &patch, bool town) {
    Vec   sum = {}, low = patch[0][0], high = low;
    float area = 0.0f;
    for (const auto &t : patch) {
        const Vec n = Cross(t[1] - t[0], t[2] - t[0]);
        sum = sum + n * 0.5f;
        area += Length(n) * 0.5f;
        for (const Vec &v : t) {
            low = {std::min(low.x, v.x), std::min(low.y, v.y), std::min(low.z, v.z)};
            high = {std::max(high.x, v.x), std::max(high.y, v.y), std::max(high.z, v.z)};
        }
    }
    if (Length(high - low) < 0.01f || area < 0.5f) {
        return;
    }
    const Vec  middle = (low + high) * 0.5f;
    const Vec  n = sum * (1.0f / std::max(Length(sum), 1e-4f));
    const bool flat = town ? Length(sum) > 0.8f * area // a round house's windows bend with its wall
                           : Length(sum) > 0.97f * area && std::ranges::all_of(patch, [&](const auto &t) {
                                 return std::ranges::all_of(t, [&](const Vec &v) { return std::fabs(Dot(v - middle, n)) < 0.6f; });
                             });
    if (flat && area > 20.0f && area < 900.0f && std::fabs(n.y) < 0.7f) {
        // The pane's own axes: along the wall, and up it.
        Vec right = Cross({0.0f, 1.0f, 0.0f}, n);
        right = right * (1.0f / Length(right));
        const Vec up = Cross(n, right);
        float     wide = 0.0f, tall = 0.0f;
        for (const auto &t : patch) {
            for (const Vec &v : t) {
                wide = std::max(wide, std::fabs(Dot(v - middle, right)));
                tall = std::max(tall, std::fabs(Dot(v - middle, up)));
            }
        }
        for (const gfx::ShaderPackPane &pane : out.panes) {
            if (Length(middle - Vec{pane.at[0], pane.at[1], pane.at[2]}) < 3.0f) {
                return; // a second layer of the same window
            }
        }
        out.panes.push_back({{middle.x, middle.y, middle.z}, wide, {n.x, n.y, n.z}, tall});
    } else if (Length(high - low) < kLampSize * 1.5f) {
        AddLamp(out.lamps, {low, high, area});
    }
}

// The frames under these that shine now.
std::vector<CFrame *> Shining(std::vector<CFrame *> pending) {
    std::vector<CFrame *> out;
    while (!pending.empty()) {
        CFrame *frame = pending.back();
        pending.pop_back();
        const bool drawn = (frame->attr.draw_on & 1) != 0;
        if (drawn || (frame->attr.draw_on & 2) == 0) {
            for (CFrame *child = frame->child; child != nullptr; child = child->brother) {
                pending.push_back(child);
            }
        }
        if (!drawn || ShineFrameBlock(frame) == nullptr || !frame->attr.use_color || !frame->attr.depth_write) { // without depth: a painted beam
            continue;
        }
        out.push_back(frame);
    }
    return out;
}

void Find(Shine &out, const std::vector<CFrame *> &frames, bool town) {
    out.panes.clear();
    out.lamps.clear();
    for (CFrame *frame : frames) {
        const render::Draw3DVisual *model = render::Draw3DFindVisual(ShineFrameBlock(frame));
        if (model == nullptr || model->strips.empty()) {
            continue;
        }
        std::vector<std::array<Vec, 3>> left;
        Triangles(frame, *model, left);
        if (left.empty() && std::getenv("KZ_SHADERPACK_DEBUG") != nullptr) {
            std::printf("room light: %s is not read\n", frame->name);
        }
        while (!left.empty()) {
            std::vector<std::array<Vec, 3>> patch = {left.back()};
            left.pop_back();
            for (std::size_t seen = 0; seen < patch.size(); seen++) { // shortcut: all against all; the rooms' lamps have some 400 triangles
                const std::array<Vec, 3> t = patch[seen];
                std::erase_if(left, [&](const std::array<Vec, 3> &o) {
                    for (const Vec &a : t) {
                        for (const Vec &b : o) {
                            if (Length(a - b) < kJoin) {
                                patch.push_back(o);
                                return true;
                            }
                        }
                    }
                    return false;
                });
            }
            AddPatch(out, patch, town);
        }
    }
    std::erase_if(out.lamps, [](const Lamp &l) { return l.area < 3.0f || Length(l.high - l.low) > kLampSize * 1.5f; });
    // The widest first, should a room have more than a pack takes.
    std::ranges::sort(out.panes, std::ranges::greater(), [](const gfx::ShaderPackPane &p) { return p.half_width * p.half_height; });
}

void Log(const char *where, const Shine &shine) {
    if (std::getenv("KZ_SHADERPACK_DEBUG") == nullptr) {
        return;
    }
    std::printf("%s: %zu panes, %zu lamps\n", where, shine.panes.size(), shine.lamps.size());
    for (const gfx::ShaderPackPane &p : shine.panes) {
        std::printf("  pane %.1f %.1f %.1f faces %.2f %.2f %.2f half %.1f x %.1f\n", p.at[0], p.at[1], p.at[2], p.facing[0], p.facing[1], p.facing[2], p.half_width, p.half_height);
    }
    for (const Lamp &l : shine.lamps) {
        std::printf("  lamp %.1f %.1f %.1f to %.1f %.1f %.1f area %.1f\n", l.low.x, l.low.y, l.low.z, l.high.x, l.high.y, l.high.z, l.area);
    }
}

void TellLamps(const std::vector<Lamp> &lamps) {
    for (const Lamp &lamp : lamps) {
        const Vec   middle = (lamp.low + lamp.high) * 0.5f;
        const float at[3] = {middle.x, middle.y, middle.z};
        gfx::ShaderPackLight(at, std::clamp(0.5f + lamp.area * 0.006f, 0.5f, 1.3f), 1.0f, 0.66f, 0.36f);
    }
}

// A town's part where it stands now, if what shines of it changed since it was last read.
void ReadPart(Shine &out, CMapParts &part) {
    CFrame *root = part.frame[0];
    if (part.draw_on == 0 || root == nullptr) {
        out = {};
        return;
    }
    const std::vector<CFrame *> frames = Shining({root});
    std::size_t                 seen = 1;
    auto                        mix = [&](std::size_t v) { seen = (seen ^ v) * 1099511628211ull; };
    for (CFrame *frame : frames) {
        mix(reinterpret_cast<std::size_t>(frame));
        mix(reinterpret_cast<std::size_t>(ShineFrameBlock(frame)));
    }
    for (const float v : {part.pos[0], part.pos[1], part.pos[2], part.rotation.x, part.rotation.y, part.rotation.z, part.scale[0]}) {
        mix(std::bit_cast<std::uint32_t>(v));
    }
    if (seen == out.seen) {
        return;
    }
    // Parts of one kind share their model, which stands where the last one was drawn.
    float position[4], rotation[4], scale[4];
    sceVu0CopyVector(position, root->position);
    sceVu0CopyVector(scale, root->scale);
    root->GetRotation(rotation);
    root->SetPosition(part.pos);
    root->SetRotation(part.rotation.x, part.rotation.y, part.rotation.z);
    root->SetScale(part.scale[0], part.scale[1], part.scale[2]);
    Find(out, frames, true);
    for (int i = 0; i < MAP_PARTS_EFFECT_MAX; i++) { // a lamp with the game's own flame in it shines already
        EDIT_EFFECT_INFO *effect = part.effect[i];
        if (part.effect_on[i] == 0 || effect == nullptr || effect->frame == nullptr || effect->kind == EDIT_EFFECT_SMOKE) {
            continue;
        }
        float at[4];
        effect->frame->GetWorldPosition(at, effect->offset);
        std::erase_if(out.lamps, [&](const Lamp &l) { return Length((l.low + l.high) * 0.5f - Vec{at[0], at[1], at[2]}) < 15.0f; });
    }
    root->SetPosition(position);
    root->SetRotation(rotation[0], rotation[1], rotation[2]);
    root->SetScale(scale[0], scale[1], scale[2]);
    out.seen = seen;
    if (!out.panes.empty() || !out.lamps.empty()) {
        Log(root->name, out);
    }
}

} // namespace

void RoomLightTell(const char *room, CMapParts *parts, int count) {
    if (s_pack_room != room) {
        std::vector<CFrame *> roots;
        for (int i = 0; i < count; i++) {
            if (parts[i].frame[0] != nullptr) {
                roots.push_back(parts[i].frame[0]);
            }
        }
        Find(s_pack_shine, Shining(roots), false);
        s_pack_room = room;
        Log(room, s_pack_shine);
    }
    for (const gfx::ShaderPackPane &pane : s_pack_shine.panes) {
        gfx::ShaderPackWindow(pane);
    }
    TellLamps(s_pack_shine.lamps);
}

void TownLightTell(int town, CEditGround &ground, float hour) {
    constexpr int kPlaced = std::extent_v<decltype(ground.parts)>, kParts = kPlaced + std::extent_v<decltype(ground.fixed_parts)>;
    if (town != s_pack_town_no) {
        s_pack_town.assign(kParts, {});
        s_pack_town_no = town;
    }
    if (hour > 7.0f && hour < 17.0f) {
        return; // lost in the sun
    }
    for (int i = 0; i < 8; i++) { // a few parts a tick: the whole town in half a second
        ReadPart(s_pack_town[static_cast<std::size_t>(s_pack_next)], s_pack_next < kPlaced ? ground.parts[s_pack_next] : ground.fixed_parts[s_pack_next - kPlaced]);
        s_pack_next = (s_pack_next + 1) % kParts;
    }
    for (const Shine &shine : s_pack_town) {
        for (const gfx::ShaderPackPane &pane : shine.panes) {
            // A light a little before the glass, which shines only outwards.
            const float at[3] = {pane.at[0] + pane.facing[0] * 4.0f, pane.at[1] + pane.facing[1] * 4.0f, pane.at[2] + pane.facing[2] * 4.0f};
            const float area = pane.half_width * pane.half_height * 4.0f;
            gfx::ShaderPackLight(at, std::clamp(0.35f + area * 0.0025f, 0.35f, 1.0f), 1.0f, 0.70f, 0.38f, pane.facing);
        }
        TellLamps(shine.lamps);
    }
}

} // namespace dc::game
