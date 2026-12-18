// Game Fixes: Queens seen from its harbour.
//
// The harbour (gedit/s09) drew the town up the hill as a cheap stand-in: big flat walls in a blank plaster picture.
// This mod's data cuts that out of the harbour's scene and adds Queens' own models in its place, as both maps share
// one set of coordinates (tools/make_queens_view.py writes gedit/s09/scene.scn.add.json and its .mod.gltf). Here:
// - their pictures, which are Queens' (gedit/e03/img.pak), are entered with the harbour's own;
// - the twelve Georama houses the data adds (qh01..qh12, parked far under the sea) are stood where the save has built
//   them, and their element pieces (qhNNe<slot>: signs, chimneys, upper floors...) shown as the save has them.
#include "harbour_queens.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <string_view>
#include <utility>
#include <vector>

#include "data/data_read.hpp"
#include "dataread.hpp"
#include "editground.hpp"
#include "editloop.hpp"
#include "frame.hpp"
#include "framevu1.hpp"
#include "savedata.hpp"
#include "texture.hpp"

namespace dc::game::harbour_queens {

namespace {

constexpr int   kQueens = 2;           // its Georama number
constexpr int   kHouses = 12;          // its BLD_PARTS 0..11 = e03h01..e03h12
constexpr int   kPalm = 12, kRoad = 13; // its GRD_PARTS e03t01 and ROAD_PARTS
constexpr float kSquare = 100.0f;      // the side of a Georama grid square

bool Here() { return std::string_view(EditDataDir) == "gedit/s09/"; }

// The added frame of that name, in any of the map's fixed parts.
CFrame *Find(const char *name) {
    for (CMapParts &part : pEditGround->fixed_parts) {
        for (CFrameVu1 *level : part.frame) {
            if (level != nullptr) {
                if (CFrame *found = level->SearchFrame(const_cast<char *>(name)); found != nullptr) {
                    return found;
                }
            }
        }
    }
    return nullptr;
}

} // namespace

void Textures() {
    if (!Here()) {
        return;
    }
    static std::vector<u_int> pak; // kept: its pictures were entered from it
    char                      path[] = "gedit/e03/img.pak";
    const auto                size = dc::data::DataFileSize(path);
    if (size == 0) {
        return;
    }
    pak.assign(size / sizeof(u_int) + 1024, 0); // the read fills whole sectors
    if (LoadFile2(path, pak.data(), nullptr, 0) == 0) {
        return;
    }
    // Queens' pictures in the blocks the harbour leaves free: its GRD_IMG and BLD_IMG in block 2 (the harbour's GRD_IMG
    // has 1, and it has no BLD_IMG), its WATER_IMG in 21 as Queens loads them (the harbour has none). The canal's are
    // Norune's, kept in Queens' pack too.
    struct Pack {
        char name[16];
        int  block, mipmap;
    };
    Pack              packs[] = {{"e03b01.img", 2, 1}, {"e03t01.img", 2, 1}, {"e03t02.img", 2, 0},
                                 {"e01b02.img", 21, 0}, {"e01b03.img", 21, 0}, {"e03b02.img", 21, 0}};
    LOADTEXTURE_INFO2 blocks[std::size(packs) + 1] = {};
    int               n = 0;
    for (Pack &pack : packs) {
        if (auto *image = reinterpret_cast<char *>(GetPackFile(pak.data(), pack.name, nullptr)); image != nullptr) {
            blocks[n++] = {image, pack.block, pack.mipmap};
        }
    }
    TexManager.LoadTextureBlock(-1, blocks);
}

// Out of where make_queens_view.py parks it (SetPosition adds to the matrix's own move) onto its square.
static void Stand(CFrame *frame, const SV_GRD_PART &at, int turn) {
    frame->local[3][1] = 0.0f;
    frame->SetScale(1.0f, 1.0f, 1.0f);
    frame->SetRotation(0.0f, 0.5f * PI * static_cast<float>(turn), 0.0f); // as CMapParts::SetRotY
    frame->SetPosition(at.pos_x, at.pos_y, at.pos_z);
}

// A road square's piece (1-6, e03r01-e03r06) and turn from the road squares beside it, as CEditArea::SetRoadParts
// and CEditGround::SetRoadParts work it out in Queens itself.
static std::pair<int, int> RoadPiece(const SV_GRD_PART *parts, int count, const SV_GRD_PART &road) {
    const auto road_at = [&](float dx, float dz) {
        for (int i = 0; i < count && parts[i].part_id >= 0; i++) {
            if (parts[i].part_id == kRoad && std::fabs(parts[i].pos_x - road.pos_x - dx) < 1.0f &&
                std::fabs(parts[i].pos_z - road.pos_z - dz) < 1.0f) {
                return true;
            }
        }
        return false;
    };
    const std::array<bool, 4> side = {road_at(0, -kSquare), road_at(kSquare, 0), road_at(0, kSquare), road_at(-kSquare, 0)};
    int turn = 0, piece = 5; // corner 1, straight 2, three ways 3, four ways 4, alone 5, an end 6
    switch (std::ranges::count(side, true)) {
        case 4:
            piece = 4;
            break;
        case 3:
            piece = 3, turn = std::array{0, 3, 2, 1}[std::ranges::find(side, false) - side.begin()];
            break;
        case 2:
            if ((side[0] && side[2]) || (side[1] && side[3])) {
                piece = 2, turn = side[1] ? 1 : 0;
            } else {
                int first = 3;
                for (int k = 0; k < 3; k++) {
                    if (side[k] && side[k + 1]) {
                        first = k;
                        break;
                    }
                }
                piece = 1, turn = std::array{1, 0, 3, 2}[first];
            }
            break;
        case 1:
            piece = 6, turn = std::array{2, 1, 0, 3}[std::ranges::find(side, true) - side.begin()];
            break;
    }
    return {piece, turn >= 3 ? -1 : turn};
}

void Houses() {
    if (!Here() || pEditGround == nullptr || SaveData == nullptr) {
        return;
    }
    int                count = 0;
    const SV_GRD_PART *parts = SaveData->GetParts(kQueens, &count);
    if (parts == nullptr) {
        count = 0;
    }
    char name[32];
    int  stood = 0, palms = 0, roads = 0;
    for (int i = 0; i < count && parts[i].part_id >= 0; i++) {
        const SV_GRD_PART &part = parts[i];
        CFrame            *frame = nullptr;
        int                turn = part.rot_y;
        if (part.part_id < kHouses) {
            std::snprintf(name, sizeof(name), "qh%02d", part.part_id + 1);
            if ((frame = Find(name)) != nullptr) {
                stood++;
                // Its element pieces are objects of their own (added ones can't hang under added ones): they go with it.
                const SV_EDIT_PARTS_INFO *info = SaveData->GetEditPartsInfo(kQueens, part.part_id);
                for (int slot = 0; slot < 6; slot++) {
                    std::snprintf(name, sizeof(name), "qh%02de%d", part.part_id + 1, slot);
                    if (CFrame *piece = Find(name); piece != nullptr && info != nullptr && info->element_enabled[slot] != 0) {
                        Stand(piece, part, turn);
                    }
                }
            }
        } else if (part.part_id == kPalm) {
            std::snprintf(name, sizeof(name), "qt%02d", palms++);
            frame = Find(name);
        } else if (part.part_id == kRoad) {
            const auto [piece, road_turn] = RoadPiece(parts, count, part);
            std::snprintf(name, sizeof(name), "qr%02d_%d", roads++, piece);
            frame = Find(name);
            turn = road_turn;
        }
        if (frame != nullptr) {
            Stand(frame, part, turn);
        }
    }
    std::fprintf(stderr, "harbour: Queens' town in view, %d of its houses built, %d palms, %d road squares\n", stood,
                 palms, roads);
}

} // namespace dc::game::harbour_queens
