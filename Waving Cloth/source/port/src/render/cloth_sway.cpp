// Waving Cloth mod: cloth that is part of a town's models (Norune's hanging banner, Gaffer's Buggy's covers, the
// sails of the ships at Queens) waves in the wind like Toan's poncho, and the towns' trees sway. When a model's mesh
// is built, the cloth's triangles are taken out of what is drawn (left as empty triangles, still whole for walking)
// and kept, cut finer; each draw puts them back bent by the wind, still along the edge they hang from.
// KZ_CLOTH=0 turns it off; KZ_CLOTH_LOG=1 says which cloths were found.

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "render/draw3d.hpp"
#include "texture.hpp"

namespace dc::render {

using namespace dc::game;

namespace {

enum class Along { U, V, Height };

// Cloth bulges along its normal from a pinned edge. A tree leans as a whole in one wind across the town: a trunk
// more the higher up it is, its crown as much as the trunk's top, and the crown's fronds flutter at their tips.
// Fruit hanging under a crown rides along with it, whole.
enum class Motion { Cloth, Trunk, Crown, Fruit };

// A cloth on a texture sheet: where on the sheet it lies, and which way along it the cloth hangs (the pinned edge
// at `pin_from`, the free edge at `pin_to`, along u, v or the model's height).
struct ClothKind {
    std::string_view texture;
    float            u0, v0, u1, v1;
    Along            along;
    float            pin_from, pin_to;
    float            amplitude; // object units the free edge swings
    float            size;      // times a house cloth's size: longer, slower waves
    int              cuts;      // each triangle becomes cuts * cuts
    Motion           motion = Motion::Cloth;
};

constexpr ClothKind kKinds[] = {
    // Norune: the blue-on-cream banner draped in front of a house (u 0 = the beam it hangs from).
    {"e01t18", 0.0f, 0.0f, 0.502f, 0.252f, Along::U, 0.0f, 0.496f, 3.2f, 1.0f, 6},
    // Norune, Gaffer's Buggy: the canvas covers hanging from its roof (v 0.49 = the roof, v 0 = the ragged hem).
    {"e01t09_0", 0.0f, 0.0f, 0.24f, 0.495f, Along::V, 0.49f, 0.0f, 2.2f, 1.0f, 6},
    // Queens' harbour: the two ships' sails (the picture is mirrored down the sail, so it hangs by height: yard .. hem).
    {"s0909", -0.001f, -0.001f, 1.001f, 1.001f, Along::Height, 331.5f, 59.0f, 28.0f, 5.0f, 2},
    // Trees (amplitude = how far a crown leans). Norune: trunks, and the two leaf sheets.
    {"e01t20", 0.0f, 0.36f, 0.5f, 0.49f, Along::Height, 0.0f, 0.0f, 1.4f, 1.0f, 2, Motion::Trunk},
    {"e01t20", 0.0f, 0.0f, 0.26f, 0.25f, Along::Height, 0.0f, 0.0f, 1.4f, 1.0f, 1, Motion::Crown},
    {"e01t20", 0.5f, 0.0f, 1.0f, 0.5f, Along::Height, 0.0f, 0.0f, 1.4f, 1.0f, 1, Motion::Crown},
    // Queens' palms, in town and at the harbour (one picture layout: fronds left, trunk right).
    {"e03b04", 0.0f, 0.0f, 0.49f, 1.0f, Along::Height, 0.0f, 0.0f, 2.0f, 1.0f, 1, Motion::Crown},
    {"e03b04", 0.74f, 0.0f, 1.0f, 1.0f, Along::Height, 0.0f, 0.0f, 2.0f, 1.0f, 2, Motion::Trunk},
    {"s0904", 0.0f, 0.0f, 0.49f, 1.0f, Along::Height, 0.0f, 0.0f, 2.6f, 1.0f, 1, Motion::Crown},
    {"s0904", 0.74f, 0.0f, 1.0f, 1.0f, Along::Height, 0.0f, 0.0f, 2.6f, 1.0f, 2, Motion::Trunk},
    // Muska Lacka's palms.
    {"e04b04", 0.5f, 0.0f, 1.0f, 1.0f, Along::Height, 0.0f, 0.0f, 3.0f, 1.0f, 2, Motion::Trunk},
    {"e04b10", 0.0f, 0.0f, 1.0f, 1.0f, Along::Height, 0.0f, 0.0f, 3.0f, 1.0f, 1, Motion::Crown},
    {"e04b07", 0.62f, 0.0f, 1.0f, 0.5f, Along::Height, 0.0f, 0.0f, 3.0f, 1.0f, 1, Motion::Fruit}, // coconuts
};

struct Piece {
    std::size_t                strip = 0; // the strip it was taken from
    const ClothKind           *kind = nullptr;
    std::vector<gfx::Vertex3D> rest;      // the cloth at rest, cut finer
    std::vector<float>         weight;    // 0 on the pinned edge .. 1 on the free one (a tree: how much it leans or flutters)
    std::vector<std::array<float, 2>> root; // a tree's: where it stands (x, z), for its share of the wind
    std::vector<uint32_t>      indices;
};

struct Cloth {
    const gfx::Vertex3D *vertices = nullptr; // the visual's vertices it was taken from (another visual at its address has others)
    std::vector<Piece>   pieces;
};

std::mutex                                           g_mutex;
std::unordered_map<const Draw3DVisual *, Cloth>      g_cloths;

bool Enabled() {
    static const bool on = [] {
        const char *text = std::getenv("KZ_CLOTH");
        return text == nullptr || *text != '0';
    }();
    return on;
}

bool Logging() {
    static const bool on = std::getenv("KZ_CLOTH_LOG") != nullptr;
    return on;
}

double Now() {
    static const auto start = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

void Normalize(float v[3]) {
    const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (length > 1e-6f) {
        v[0] /= length;
        v[1] /= length;
        v[2] /= length;
    }
}

bool Inside(const ClothKind &kind, const float uv[2]) {
    return uv[0] >= kind.u0 && uv[0] <= kind.u1 && uv[1] >= kind.v0 && uv[1] <= kind.v1;
}

// The face normals of the cloth's triangles, averaged where corners meet: the mesh's own normals are often one
// normal for a whole house.
std::vector<std::array<float, 3>> SmoothNormals(const std::vector<gfx::Vertex3D> &corners) {
    std::vector<std::array<float, 3>> face(corners.size());
    for (std::size_t t = 0; t + 2 < corners.size(); t += 3) {
        const float *a = corners[t].position, *b = corners[t + 1].position, *c = corners[t + 2].position;
        const float  e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        float        n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        Normalize(n);
        face[t] = face[t + 1] = face[t + 2] = {n[0], n[1], n[2]};
    }
    std::vector<std::array<float, 3>> smooth(corners.size());
    for (std::size_t i = 0; i < corners.size(); i++) {
        float sum[3] = {};
        for (std::size_t j = 0; j < corners.size(); j++) {
            const float *p = corners[i].position, *q = corners[j].position;
            const float  dx = p[0] - q[0], dy = p[1] - q[1], dz = p[2] - q[2];
            // Same point, and facing the same side (a two-sided cloth's back faces stay apart).
            if (dx * dx + dy * dy + dz * dz < 0.01f &&
                face[i][0] * face[j][0] + face[i][1] * face[j][1] + face[i][2] * face[j][2] > 0.0f) {
                for (int d = 0; d < 3; d++) {
                    sum[d] += face[j][d];
                }
            }
        }
        Normalize(sum);
        smooth[i] = {sum[0], sum[1], sum[2]};
    }
    return smooth;
}

Piece Cut(std::size_t strip, const ClothKind &kind, std::span<const gfx::Vertex3D> corners, std::span<const std::array<float, 3>> normals) {
    Piece piece;
    piece.strip = strip;
    piece.kind = &kind;
    const int cuts = kind.cuts;
    for (std::size_t t = 0; t + 2 < corners.size(); t += 3) {
        const uint32_t base = static_cast<uint32_t>(piece.rest.size());
        for (int i = 0; i <= cuts; i++) {
            for (int j = 0; j <= cuts - i; j++) {
                const float   b = static_cast<float>(i) / cuts, c = static_cast<float>(j) / cuts, a = 1.0f - b - c;
                gfx::Vertex3D v{};
                for (int d = 0; d < 3; d++) {
                    v.position[d] = a * corners[t].position[d] + b * corners[t + 1].position[d] + c * corners[t + 2].position[d];
                    v.normal[d] = a * normals[t][d] + b * normals[t + 1][d] + c * normals[t + 2][d];
                }
                Normalize(v.normal);
                for (int d = 0; d < 2; d++) {
                    // At 1 the sail's picture wraps to its ragged, see-through side: a crack along its mirror lines.
                    v.uv[d] = std::fmin(a * corners[t].uv[d] + b * corners[t + 1].uv[d] + c * corners[t + 2].uv[d], 0.99f);
                }
                for (int d = 0; d < 4; d++) {
                    v.color[d] = static_cast<uint8_t>(std::lround(a * corners[t].color[d] + b * corners[t + 1].color[d] +
                                                                  c * corners[t + 2].color[d]));
                }
                const float along = kind.along == Along::U ? v.uv[0] : kind.along == Along::V ? v.uv[1] : v.position[1];
                const float w = std::fabs(kind.pin_to - kind.pin_from) > 1e-6f ? (along - kind.pin_from) / (kind.pin_to - kind.pin_from) : 0.0f;
                piece.rest.push_back(v);
                piece.weight.push_back(std::fmin(std::fmax(w, 0.0f), 1.0f));
            }
        }
        // Row i holds cuts + 1 - i points; the triangles keep the corners' winding.
        auto at = [&](int i, int j) { return base + static_cast<uint32_t>(i * (cuts + 1) - i * (i - 1) / 2 + j); };
        for (int i = 0; i < cuts; i++) {
            for (int j = 0; j < cuts - i; j++) {
                piece.indices.insert(piece.indices.end(), {at(i, j), at(i + 1, j), at(i, j + 1)});
                if (j + 1 < cuts - i) {
                    piece.indices.insert(piece.indices.end(), {at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)});
                }
            }
        }
    }
    return piece;
}

// The trees in one kind's pieces of a model (a trunk's segments may lie in several strips): their triangles joined
// where they touch and where they stand over one another. A trunk leans by its height above its foot, a crown's
// fronds flutter by their reach.
void Plant(std::span<Piece *const> pieces) {
    std::vector<std::pair<Piece *, std::size_t>> all; // every corner: its piece, its place there
    for (Piece *piece : pieces) {
        for (std::size_t i = 0; i < piece->rest.size(); i++) {
            all.emplace_back(piece, i);
        }
    }
    auto position = [&](std::size_t i) { return all[i].first->rest[all[i].second].position; };
    const std::size_t        count = all.size();
    std::vector<std::size_t> up(count);
    for (std::size_t i = 0; i < count; i++) {
        up[i] = i;
    }
    auto top = [&](std::size_t i) {
        while (up[i] != i) {
            i = up[i] = up[up[i]];
        }
        return i;
    };
    std::size_t first = 0;
    for (Piece *piece : pieces) {
        for (std::size_t t = 0; t + 2 < piece->indices.size(); t += 3) {
            up[top(first + piece->indices[t + 1])] = top(first + piece->indices[t]);
            up[top(first + piece->indices[t + 2])] = top(first + piece->indices[t]);
        }
        first += piece->rest.size();
    }
    std::unordered_map<int64_t, std::size_t> at; // corners at one place (to a tenth of a unit) are one
    for (std::size_t i = 0; i < count; i++) {
        const float  *p = position(i);
        const int64_t key = (std::llround(p[0] * 10) & 0x1fffff) | ((std::llround(p[1] * 10) & 0x1fffff) << 21) |
                            ((std::llround(p[2] * 10) & 0x1fffff) << 42);
        const auto [it, fresh] = at.try_emplace(key, i);
        if (!fresh) {
            up[top(i)] = top(it->second);
        }
    }
    struct Box {
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    };
    std::unordered_map<std::size_t, Box> boxes;
    for (std::size_t i = 0; i < count; i++) {
        Box &box = boxes[top(i)];
        for (int d = 0; d < 3; d++) {
            box.lo[d] = std::fmin(box.lo[d], position(i)[d]);
            box.hi[d] = std::fmax(box.hi[d], position(i)[d]);
        }
    }
    // Pieces that stand over one another (seen from above, 2 units apart at most) are one tree.
    for (bool joined = true; joined;) {
        joined = false;
        for (auto a = boxes.begin(); a != boxes.end() && !joined; ++a) {
            for (auto b = std::next(a); b != boxes.end(); ++b) {
                if (a->second.lo[0] - 2 > b->second.hi[0] || b->second.lo[0] - 2 > a->second.hi[0] || a->second.lo[2] - 2 > b->second.hi[2] ||
                    b->second.lo[2] - 2 > a->second.hi[2]) {
                    continue;
                }
                for (int d = 0; d < 3; d++) {
                    a->second.lo[d] = std::fmin(a->second.lo[d], b->second.lo[d]);
                    a->second.hi[d] = std::fmax(a->second.hi[d], b->second.hi[d]);
                }
                up[b->first] = a->first;
                boxes.erase(b);
                joined = true;
                break;
            }
        }
    }
    for (Piece *piece : pieces) {
        piece->root.resize(piece->rest.size());
    }
    for (std::size_t i = 0; i < count; i++) {
        const Box   &box = boxes[top(i)];
        const float *p = position(i);
        Piece       &piece = *all[i].first;
        const float  x = 0.5f * (box.lo[0] + box.hi[0]), z = 0.5f * (box.lo[2] + box.hi[2]);
        piece.root[all[i].second] = {x, z};
        if (piece.kind->motion == Motion::Trunk) {
            const float h = (p[1] - box.lo[1]) / std::fmax(box.hi[1] - box.lo[1], 1.0f);
            piece.weight[all[i].second] = h * h;
        } else {
            const float reach = std::fmax(0.5f * std::fmax(box.hi[0] - box.lo[0], box.hi[2] - box.lo[2]), 1.0f);
            piece.weight[all[i].second] = std::fmin(std::hypot(p[0] - x, p[2] - z) / reach, 1.0f);
        }
    }
}

// How far the cloth stands out from its rest shape at `p` (object space), `w` of the way to its free edge: a slow
// gusting push plus waves that run across and down it, none on the pinned edge.
float Bulge(const float at[3], float w, float time, const ClothKind &kind) {
    const float p[3] = {at[0] / kind.size, at[1] / kind.size, at[2] / kind.size};
    time /= std::sqrt(kind.size); // as a longer pendulum
    const float gust = 0.55f + 0.45f * std::sin(0.23f * time) * std::sin(0.37f * time + 1.1f);
    const float wave = 0.6f * std::sin(1.9f * time - 0.21f * (0.6f * p[0] + 0.8f * p[2]) - 2.2f * w) +
                       0.3f * std::sin(3.1f * time + 0.33f * (0.7f * p[2] - 0.4f * p[0]) - 3.0f * w + 0.8f) +
                       0.1f * std::sin(5.3f * time + 0.5f * (p[0] + p[2]) + 1.9f);
    const float reach = kind.amplitude * std::pow(w, 1.4f);
    const float d = reach * (0.35f * gust + wave * (0.4f + 0.6f * gust));
    // Outward only: every cloth here lies on the wood behind it, so it lifts off and settles back, never through it.
    const float soft = 0.3f * reach;
    return 0.5f * (d + std::sqrt(d * d + soft * soft));
}

void Bend(const Piece &piece, float time, std::vector<gfx::Vertex3D> &out) {
    out = piece.rest;
    constexpr float kStep = 0.5f;
    for (std::size_t k = 0; k < out.size(); k++) {
        const gfx::Vertex3D &rest = piece.rest[k];
        const float          w = piece.weight[k];
        if (w <= 0.0f) {
            continue;
        }
        const float *n = rest.normal;
        const float  d = Bulge(rest.position, w, time, *piece.kind);
        // Two directions along the cloth, to tilt the normal by the bulge's slope.
        float t1[3] = {n[1], -n[0], 0.0f};
        if (std::fabs(n[2]) > 0.9f) {
            t1[0] = 0.0f;
            t1[1] = n[2];
            t1[2] = -n[1];
        }
        Normalize(t1);
        float t2[3] = {n[1] * t1[2] - n[2] * t1[1], n[2] * t1[0] - n[0] * t1[2], n[0] * t1[1] - n[1] * t1[0]};
        float slope[2];
        for (int s = 0; s < 2; s++) {
            const float *t = s == 0 ? t1 : t2;
            const float  a[3] = {rest.position[0] + t[0] * kStep, rest.position[1] + t[1] * kStep, rest.position[2] + t[2] * kStep};
            const float  b[3] = {rest.position[0] - t[0] * kStep, rest.position[1] - t[1] * kStep, rest.position[2] - t[2] * kStep};
            slope[s] = (Bulge(a, w, time, *piece.kind) - Bulge(b, w, time, *piece.kind)) / (2.0f * kStep);
        }
        gfx::Vertex3D &v = out[k];
        for (int i = 0; i < 3; i++) {
            v.position[i] = rest.position[i] + n[i] * d;
            v.normal[i] = n[i] - slope[0] * t1[i] - slope[1] * t2[i];
        }
        Normalize(v.normal);
    }
}

// A tree piece in the wind. `model` is the draw's object-to-world matrix: the wind blows one way across the town, so
// each tree's lean is turned into its own object space, and each tree takes the gust where it stands.
void Sway(const Piece &piece, float time, const float model[16], std::vector<gfx::Vertex3D> &out) {
    out = piece.rest;
    const float *m = model;
    const float  scale = std::fmax(m[0] * m[0] + m[1] * m[1] + m[2] * m[2], 1e-6f);
    auto local = [&](float wx, float wz, float l[3]) {
        l[0] = (m[0] * wx + m[2] * wz) / scale;
        l[1] = (m[4] * wx + m[6] * wz) / scale;
        l[2] = (m[8] * wx + m[10] * wz) / scale;
    };
    float with[3], across[3];
    local(0.8f, 0.6f, with);
    local(-0.6f, 0.8f, across);
    const ClothKind &kind = *piece.kind;
    const float      t = time / std::sqrt(kind.size);
    for (std::size_t k = 0; k < out.size(); k++) {
        const float x = piece.root[k][0], z = piece.root[k][1];
        // Downwind distance in the world: gusts sweep across the trees.
        const float along = 0.8f * (m[0] * x + m[8] * z + m[12]) + 0.6f * (m[2] * x + m[10] * z + m[14]);
        const float gust = 0.55f + 0.45f * std::sin(0.23f * t - 0.002f * along) * std::sin(0.37f * t + 1.1f - 0.003f * along);
        const float lean = kind.amplitude * (0.45f * gust + 0.35f * std::sin(1.3f * t - 0.004f * along) +
                                             0.2f * std::sin(2.7f * t + 1.7f - 0.006f * along));
        const float side = kind.amplitude * 0.25f * std::sin(1.1f * t + 0.5f - 0.005f * along);
        const float w = piece.weight[k];
        const float share = kind.motion == Motion::Trunk ? w : 1.0f;
        const float *p = piece.rest[k].position, *n = piece.rest[k].normal;
        const float  flutter = kind.motion == Motion::Crown
                                   ? kind.amplitude * 0.3f * w * gust * std::sin(4.3f * t + 0.35f * (p[0] + p[2]) - 0.6f * p[1] + 0.01f * along)
                                   : 0.0f;
        for (int i = 0; i < 3; i++) {
            out[k].position[i] = p[i] + share * (lean * with[i] + side * across[i]) + flutter * n[i];
        }
    }
}

} // namespace

// Draw3DFinishVisual, before the mesh is made: takes the cloth out of the visual's triangle list, and keeps the
// list as it was in `whole` (put back after the mesh is made: walking, ladders and seats still find the trees).
void ClothSwayCapture(Draw3DVisual &visual, std::vector<uint32_t> &whole) {
    std::lock_guard lock(g_mutex);
    g_cloths.erase(&visual);
    if (!Enabled()) {
        return;
    }
    Cloth cloth;
    cloth.vertices = visual.vertices.data();
    struct Taken {
        std::size_t      strip;
        const ClothKind *kind;
        std::size_t      first, count; // in corners
    };
    std::vector<Taken>         taken;
    std::vector<gfx::Vertex3D> corners;
    for (std::size_t s = 0; s < visual.strips.size(); s++) {
        const Draw3DStrip &strip = visual.strips[s];
        if (strip.texture < 0) {
            continue;
        }
        const std::string_view name = strip.texture_name.empty() ? std::string_view(TexManager.GetTexture(strip.texture)->name)
                                                                 : std::string_view(strip.texture_name);
        for (const ClothKind &kind : kKinds) {
            if (name != kind.texture) {
                continue;
            }
            const std::size_t first = corners.size();
            const std::size_t end = std::min<std::size_t>(strip.first_index + strip.index_count, visual.indices.size());
            for (std::size_t k = strip.first_index; k + 2 < end; k += 3) {
                uint32_t *tri = &visual.indices[k];
                if (tri[0] >= visual.vertices.size() || tri[1] >= visual.vertices.size() || tri[2] >= visual.vertices.size()) {
                    continue;
                }
                if (!Inside(kind, visual.vertices[tri[0]].uv) || !Inside(kind, visual.vertices[tri[1]].uv) ||
                    !Inside(kind, visual.vertices[tri[2]].uv)) {
                    continue;
                }
                for (int c = 0; c < 3; c++) {
                    corners.push_back(visual.vertices[tri[c]]);
                }
                if (whole.empty()) {
                    whole = visual.indices;
                }
                tri[1] = tri[2] = tri[0]; // an empty triangle: the strip keeps its length
            }
            if (corners.size() > first) {
                taken.push_back({s, &kind, first, corners.size() - first});
                if (Logging()) {
                    std::fprintf(stderr, "cloth: %.*s strip %zu: %zu triangles waving\n", static_cast<int>(name.size()), name.data(), s,
                                 (corners.size() - first) / 3);
                }
            }
        }
    }
    // Normals over all the strips together: a cloth split over two strips would tear open along their seam.
    const auto normals = SmoothNormals(corners);
    for (const Taken &t : taken) {
        cloth.pieces.push_back(Cut(t.strip, *t.kind, std::span(corners).subspan(t.first, t.count), std::span(normals).subspan(t.first, t.count)));
    }
    for (const ClothKind &kind : kKinds) {
        std::vector<Piece *> trees;
        for (Piece &piece : cloth.pieces) {
            if (piece.kind == &kind && kind.motion != Motion::Cloth) {
                trees.push_back(&piece);
            }
        }
        if (!trees.empty()) {
            Plant(trees);
        }
    }
    if (!cloth.pieces.empty()) {
        g_cloths[&visual] = std::move(cloth);
    } else {
        whole.clear();
    }
}

// Draw3DDrawVisual, for strips [first_strip, end_strip) as they draw: the cloth taken from them, bent by the wind,
// with their constants, texture and state.
void ClothSwayDraw(const Draw3DVisual &visual, std::size_t first_strip, std::size_t end_strip, const gfx::MeshConstants &constants,
                   const gfx::TextureBinding &texture, const gfx::DrawState &state, const gfx::MeshTransform &transform) {
    std::vector<gfx::Vertex3D> bent;
    std::lock_guard            lock(g_mutex);
    auto it = g_cloths.find(&visual);
    if (it == g_cloths.end() || it->second.vertices != visual.vertices.data()) {
        return;
    }
    const float time = static_cast<float>(Now());
    for (const Piece &piece : it->second.pieces) {
        if (piece.strip < first_strip || piece.strip >= end_strip) {
            continue;
        }
        if (Logging()) {
            static std::unordered_map<const Piece *, bool> logged;
            if (!logged[&piece]) {
                logged[&piece] = true;
                const float *p = piece.rest[0].position, *m = transform.model;
                std::fprintf(stderr, "cloth: drawn near world %.0f %.0f %.0f\n", m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12],
                             m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13], m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]);
            }
        }
        if (piece.kind->motion == Motion::Cloth) {
            Bend(piece, time, bent);
        } else {
            Sway(piece, time, transform.model, bent);
        }
        // Its own key, its vertices blended between ticks like the characters' cloth.
        Draw3DIdentityScope scope(&piece, 50.0f, true);
        gfx::DrawMeshImmediate(bent, piece.indices, constants, texture, state, &transform);
    }
}

} // namespace dc::render
