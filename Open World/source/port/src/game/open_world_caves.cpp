// Open World: caves in the land, small dungeons of three floors each. They are dungeons of the More Dungeons mod
// (data/dun/extra/ow_*.json, their scripts written by tools/make_caves.py): the game's own floors, monsters and gate
// keys, no story, a treasure by the last floor's way out. Their mouths are in open_world_land.cpp.
#include "open_world.hpp"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <string>
#include <utility>

#include <libvu0.h>

#include "character.hpp"
#include "ebattle.hpp"
#include "edit.hpp"
#include "dun/gameloop.hpp"
#include "dungeonmap.hpp"
#include "editloop.hpp"
#include "editloop3.hpp"
#include "editmapscript.hpp"
#include "gamepad.hpp"
#include "gameutil.hpp"
#include "main.hpp"
#include "mainselect.hpp"
#include "savedata.hpp"
#include "itemdata.hpp"
#include "sysmes.hpp"
#include "userstatus.hpp"

namespace dc::game::openworld {

namespace {

// The More Dungeons mod (patches/with): whether it has the dungeon, and the way in; returns the map to go to.
bool CaveThere(const char *id) { return (void)id, false; }
int  CaveEnter(const char *id, bool on) { return (void)id, (void)on, -1; } // on: as deep as he has been, else from the top

char left[24]; // the one he is on the way out of

} // namespace

const std::vector<Cave> &Caves() {
    static const std::vector<Cave> caves = [] {
        std::vector<Cave> there;
        for (const Cave &cave : {Cave{"ow_grotto", 8140, 6, ITEM_TREASURE_KEY, 0, 0, 0.45f, 330.0f, "world.cave.grotto", "{cross} Windmill Grotto"},
                                 Cave{"ow_hollow", 8141, 6, ITEM_FRUIT_OF_EDEN, 1, 3, 0.35f, 330.0f, "world.cave.hollow", "{cross} Hollow of the Old Owl"},
                                 Cave{"ow_smugglers", 8142, 12, ITEM_POWERUP_POWDER, 2, 4, 0.35f, 330.0f, "world.cave.smugglers", "{cross} Smugglers' Cave"},
                                 Cave{"ow_shrine", 8143, 11, ITEM_POWERUP_POWDER, 3, 5, 0.35f, 330.0f, "world.cave.shrine", "{cross} Buried Shrine"}}) {
            if (CaveThere(cave.id)) {
                there.push_back(cave);
            }
        }
        return there;
    }();
    return caves;
}

bool CaveStep(const char *&key, const char *&text) {
    const int at = CaveBy(Chara->pos[0] + Here()->x, Chara->pos[2] + Here()->z);
    if (at < 0 || !Open(Caves()[at].town)) {
        return false;
    }
    const Cave &cave = Caves()[at];
    key = cave.key, text = cave.text;
    if (EdMoveCharaInfo.key_lock == 0 && EdSystemMesCheck() == 0 && EdCheckViewMode() == 0 && EdPadDown(PAD_CROSS, 1) != 0) {
        if (const int map = CaveEnter(cave.id, SaveData->GetGameFlag(cave.flag) == 0); map >= 0) {
            Sail(map);
            return true;
        }
    }
    return false;
}

void CaveWatch(std::string_view id) {
    for (const Cave &cave : Caves()) {
        if (id != cave.id || NowDngMap == nullptr || UserStatus == nullptr || UserStatus->cur_floor != cave.last || SaveData->GetGameFlag(cave.flag) != 0) {
            continue;
        }
        const auto box = std::find_if(std::rbegin(NowDngMap->boxes), std::rend(NowDngMap->boxes), [](const TREASURE_BOX &b) { return b.used != 0; });
        if (box != std::rend(NowDngMap->boxes) && box->closed == 0 && box->item_no == cave.item) { // the script put it there after all the others
            SaveData->SetGameFlag(cave.flag, 1);
        }
    }
}

void CaveLeft(std::string_view id) { std::snprintf(left, sizeof(left), "%.*s", static_cast<int>(id.size()), id.data()); }

bool CaveBack(Arrival &out) {
    const std::string id = left;
    left[0] = 0;
    if (OldMapNo < 200 || OldMapNo >= 300) { // else he gave up in there, and this is another game
        return false;
    }
    for (std::size_t i = 0; i < Caves().size(); i++) {
        float at[4];
        if (id != Caves()[i].id || Caves()[i].town != MapNo || !LandReady() || !CaveFront(static_cast<int>(i), at)) {
            continue;
        }
        const Place &town = *PlaceOf(MapNo);
        out = Arrival{.map = MapNo, .carry = true, .pos = {at[0] - town.x, at[1], at[2] - town.z, 1.0f}, .rot = {0.0f, at[3], 0.0f, 0.0f}};
        out.camera = at[3] + 3.1415927f, out.distance = 90.0f, out.height = 30.0f, out.time = NowTime;
        return true;
    }
    return false;
}

} // namespace dc::game::openworld
