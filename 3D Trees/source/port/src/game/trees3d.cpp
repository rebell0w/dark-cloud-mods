// 3D Trees mod: the towns' flat billboard trees become round ones.
//
// The trees themselves are data: beside a scene's published glTF, the mod's .mod.gltf (tools/make_trees.py) gives each
// billboard tree's object a round mesh of the same size, drawn with the game's own tree picture. A billboard is turned
// to face the camera every frame (frame.cpp), which would spin a round tree round with the camera; so a billboard whose
// mesh a mod made round (no longer one flat picture) is a model of its own here: it keeps the turn the scene gives it,
// and its bounds are the new mesh's, so it is not culled where the flat picture would have been off screen.
// The towns read their frames' codes again after loading (SetFrameAttr on the whole scene, edit_in.cpp), so the
// billboard code itself is taken out of the frame's name ("ki51__byna7f" -> "ki51__ryna7f": 'r' is no code).
// A whole round tree (its crown in it, not a bare trunk under a crown of its own) gets 'w' there instead (no code
// either), and sways: as it is drawn (frame.cpp) it leans a little about its foot in one slow wind across the town,
// in gusts. Only the picture moves: walking and the tree's bounds stay. KZ_TREES3D_SWAY=0 keeps the trees still.
// (The name is the mark: the frame's attributes are copied field by field after loading, a spare one not kept.)

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "data/model_gltf.hpp"
#include "framevu1.hpp"

namespace dc::game {

void Trees3DRound(CFrameVu1 *node, const void *model) {
    if (node == nullptr || model == nullptr || node->attr.billboard == 0) {
        return;
    }
    std::vector<dc::data::model_gltf::ReplacementPrimitive> parts;
    if (!dc::data::model_gltf::Replacement(model, parts)) {
        return;
    }
    float low[3] = {1e30f, 1e30f, 1e30f}, high[3] = {-1e30f, -1e30f, -1e30f};
    for (const auto &part : parts) {
        for (std::size_t i = 0; i + 2 < part.positions.size(); i += 3) {
            for (int a = 0; a < 3; a++) {
                low[a] = std::min(low[a], part.positions[i + a]);
                high[a] = std::max(high[a], part.positions[i + a]);
            }
        }
    }
    // A billboard is a picture in its own x-y plane: a mesh with depth is round.
    if (low[0] > high[0] || high[2] - low[2] < 0.1f * std::max(high[0] - low[0], 1.0f)) {
        return;
    }
    node->attr.billboard = 0;
    const bool whole = high[0] - low[0] > 0.4f * (high[1] - low[1]); // a crown, not a bare trunk: sways
    char      *name = node->name;
    int   at = 1;
    while (name[at] != '\0' && !(name[at] == '_' && name[at - 1] == '_')) {
        at++;
    }
    for (; at < 31 && name[at] != '\0'; at++) { // the codes, read as SetFrameAttr reads them
        const char c = name[at] | 0x20;
        if (c == 'a') { // a blend code: two more letters
            at += 2;
            if (at >= 31 || name[at] == '\0' || name[at - 1] == '\0') {
                break;
            }
        } else if (c == 'b' && ((name[at + 1] | 0x20) == 'y' || (name[at + 1] | 0x20) == 'a')) {
            name[at] = whole ? 'w' : 'r';
        }
    }
    if (std::getenv("KZ_TREES3D_LOG") != nullptr) {
        std::fprintf(stderr, "3d trees: %s is round (%.0f x %.0f x %.0f)\n", name, high[0] - low[0], high[1] - low[1], high[2] - low[2]);
    }
    const float *extremes[2] = {low, high};
    for (int a = 0; a < 3; a++) {
        node->min[a] = low[a];
        node->max[a] = high[a];
    }
    for (int corner = 0; corner < 8; corner++) {
        node->corner[corner][0] = extremes[(corner & 1) != 0][0];
        node->corner[corner][1] = extremes[(corner & 2) != 0][1];
        node->corner[corner][2] = extremes[(corner & 4) != 0][2];
        node->corner[corner][3] = 1.0f;
    }
}

// A frame this mod made a swaying tree: "w" with the billboard's second letter in its codes; or one of Norune's
// Georama tree crowns ("nuki2_1__A7FT", "nuki3__A7F"), which this mod's data makes round.
bool Trees3DSways(const char *name) {
    const char *codes = std::strstr(name, "__");
    if (codes == nullptr) {
        return false;
    }
    // exactly "nuki" 1-3, maybe "_" 1-3, "__A7F", maybe "T": others of that name (nuki__A7F, nuki2_1__A7FT1, ...) are
    // other places' and stay the game's
    const auto digit = [](char c) { return c >= '1' && c <= '3'; };
    if (std::strncmp(name, "nuki", 4) == 0 && digit(name[4]) &&
        (codes == name + 5 || (name[5] == '_' && digit(name[6]) && codes == name + 7)) && std::strncmp(codes, "__A7F", 5) == 0 &&
        (codes[5] == '\0' || (codes[5] == 'T' && codes[6] == '\0'))) {
        return true;
    }
    for (const char *c = codes + 2; c[0] != '\0' && c[1] != '\0'; c++) {
        if (c[0] == 'w' && ((c[1] | 0x20) == 'y' || (c[1] | 0x20) == 'a')) {
            return true;
        }
    }
    return false;
}

// The round tree's matrix to the world (row vectors: its axes, then its foot), its axes turned a little about a
// level line across the wind: the tree leans about its foot. Trees further along the wind lean a moment later.
void Trees3DSway(sceVu0FMATRIX matrix) {
    static const bool on = [] {
        const char *v = std::getenv("KZ_TREES3D_SWAY");
        return v == nullptr || v[0] != '0';
    }();
    if (!on) {
        return;
    }
    static const auto start = std::chrono::steady_clock::now();
    const float       t = std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
    constexpr float   wx = 0.8f, wz = 0.6f; // the wind's way
    const float       along = (matrix[3][0] * wx + matrix[3][2] * wz) * 0.004f;
    const float       gust = 0.65f + 0.35f * std::sin(0.23f * t + 0.5f);
    const float       a = 0.016f * gust * (0.55f + 0.45f * std::sin(1.1f * t - along)) + 0.003f * std::sin(2.7f * t + 3.0f * along);
    const float       ux = -wz, uz = wx; // the level line it turns about
    const float       c = std::cos(a), s = std::sin(a), k = 1.0f - c;
    const float       r[3][3] = {{c + ux * ux * k, -uz * s, ux * uz * k}, {uz * s, c, -ux * s}, {ux * uz * k, ux * s, c + uz * uz * k}};
    for (int i = 0; i < 3; i++) {
        const float v[3] = {matrix[i][0], matrix[i][1], matrix[i][2]};
        for (int j = 0; j < 3; j++) {
            matrix[i][j] = r[j][0] * v[0] + r[j][1] * v[1] + r[j][2] * v[2];
        }
    }
}

} // namespace dc::game
