// Open World: treasure in the land. The chests are the towns' own, opened as the game opens them; where one stands is
// looked for once round about a place on the world map: on a top, in a hollow, by the water or under the trees, never by
// a road. Which are open is kept beside each save as the numbers of a quest (quest/framework.hpp).
#include "open_world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <libvu0.h>

#include "character.hpp"
#include "ebattle.hpp"
#include "edit.hpp"
#include "editloop.hpp"
#include "editloop3.hpp"
#include "editmapscript.hpp"
#include "frame.hpp"
#include "framevu1.hpp"
#include "gamepad.hpp"
#include "gameutil.hpp"
#include "itemdata.hpp"
#include "localize/localize.hpp"
#include "main.hpp"
#include "menu_save.hpp"
#include "mglib.hpp"
#include "quest/framework.hpp"
#include "quest/host.hpp"
#include "snd.hpp"
#include "sound_effect.h"
#include "sysmes.hpp"
#include "texture.hpp"

namespace dc::game::openworld {

namespace {

enum Lie { kTop, kHollow, kShore, kWood };

struct Chest {
    Lie   lie;
    float px, pz; // about there on the world map (1018 x 1022)
    int   item, count = 1;
    int   town = -1; // its people left it there, once all they wished for is done
};
// A chest's place in this list is its number in saves: new ones go to the end.
constexpr Chest kChests[] = {
    // round Norune
    {kTop, 500, 300, ITEM_STAMINA_DRINK, 2}, {kWood, 470, 385, ITEM_CARROT_COOKIE, 3}, {kShore, 560, 280, ITEM_REPAIR_POWDER, 3},
    {kTop, 622, 335, ITEM_FRUIT_OF_EDEN}, {kHollow, 600, 425, ITEM_TREASURE_KEY, 2},
    // the Wise Owl Forest and the north-west
    {kWood, 395, 402, ITEM_GRASS_CAKE, 2}, {kWood, 422, 492, ITEM_POWERUP_POWDER}, {kHollow, 382, 480, ITEM_REVIVAL_POWDER, 2},
    {kTop, 432, 520, ITEM_ATTACH_PLANT_BUSTER}, {kTop, 342, 310, ITEM_ATTACH_TURQUOISE}, {kShore, 268, 225, ITEM_GOURD},
    // Matataki
    {kWood, 458, 582, ITEM_GRASS_CAKE, 3}, {kTop, 562, 602, ITEM_ATTACH_EMERALD}, {kHollow, 540, 652, ITEM_TASTY_WATER, 5}, {kWood, 468, 660, ITEM_FRUIT_OF_EDEN},
    // the coast of Queens
    {kShore, 215, 300, ITEM_ATTACH_AQUAMARINE}, {kShore, 242, 558, ITEM_FISH_CANDY, 3}, {kTop, 292, 402, ITEM_ATTACH_SEA_KILLER}, {kHollow, 302, 562, ITEM_GOLD_BULLION},
    // the desert
    {kHollow, 350, 782, ITEM_PREMIUM_WATER, 3}, {kTop, 482, 800, ITEM_ATTACH_SUN}, {kHollow, 562, 782, ITEM_SCORPION_JERKY, 3}, {kShore, 300, 832, ITEM_ATTACH_TOPAZ},
    // the Demon Shaft
    {kTop, 690, 472, ITEM_ATTACH_DIAMOND}, {kHollow, 642, 542, ITEM_MIGHTY_HEALING, 2},
    // under the Dark Heaven Castle
    {kTop, 762, 652, ITEM_WEAPON_7BRANCH_SWORD}, {kHollow, 780, 742, ITEM_FRUIT_OF_EDEN}, {kShore, 858, 700, ITEM_ATTACH_RUBY},
    // the villages' thanks
    {kTop, 575, 375, ITEM_FRUIT_OF_EDEN, 1, 0}, {kTop, 530, 575, ITEM_POWERUP_POWDER, 2, 1}, {kTop, 295, 470, ITEM_GOLD_BULLION, 2, 2}, {kTop, 430, 725, ITEM_ATTACH_DIAMOND, 1, 3},
};
constexpr int   kCount = static_cast<int>(std::size(kChests));
constexpr float kAbout = 900.0f;  // looked for this far round
constexpr float kOffRoad = 250.0f;
constexpr float kSeen = 1800.0f;  // and drawn from this far
constexpr float kOpens = 20.0f, kSolid = 9.0f;

struct Spot {
    float pos[3]{}, yaw = 0.0f;
    bool  there = false, open = false;
};
Spot spots[kCount];
bool found = false;
int  at = -1; // the one he stands before

bool Stands(int i) { return spots[i].there && (kChests[i].town < 0 || Rebuilt(kChests[i].town) >= 1.0f); }

constexpr const char *kQuest = "open_world";
quest::Progress      *Kept() {
    if (quest::Find(kQuest) == nullptr) {
        quest::QuestHostSetup();
        quest::Register(quest::Builder(kQuest).Stages({"open"}).Build());
    }
    return const_cast<quest::Progress *>(quest::FindProgress(kQuest)); // the framework hands it only to a quest's own talks
}

bool ByTown(float x, float z) {
    return std::ranges::any_of(Places(), [&](const Place &p) { return std::hypot(x - p.x, z - p.z) < p.reach + 100.0f; });
}

// How well (x, z) is such a place; kNowhere: no chest can stand there.
float Suits(Lie lie, float x, float z) {
    if (RoadAway(x, z) < kOffRoad || ByTown(x, z)) {
        return kNowhere;
    }
    const float y = LandHeight(x, z);
    const float gx = (LandHeight(x + 25.0f, z) - LandHeight(x - 25.0f, z)) / 50.0f, gz = (LandHeight(x, z + 25.0f) - LandHeight(x, z - 25.0f)) / 50.0f;
    if (y < kSea + 22.0f || std::hypot(gx, gz) > 0.3f || InPit(x, z) > -400.0f || Coast(x, z) < 60.0f) {
        return kNowhere;
    }
    static std::vector<float> trees;
    const float clear = lie == kWood ? 70.0f : 130.0f; // of trunks, the camera behind him too
    TreesNear(x, z, lie == kWood ? 220.0f : clear, trees);
    float woods = 0.0f;
    for (std::size_t t = 0; t + 5 < trees.size(); t += 6) {
        woods += trees[t + 5];
        if (std::hypot(trees[t] - x, trees[t + 2] - z) < (trees[t + 5] > 0.0f ? clear : 40.0f + trees[t + 3])) { // a lone rock only if it is in the way
            return kNowhere;
        }
    }
    float around = 0.0f;
    for (int k = 0; k < 8; k++) {
        around += LandHeight(x + 200.0f * std::sin(0.785f * k), z + 200.0f * std::cos(0.785f * k)) / 8.0f;
    }
    switch (lie) {
        case kTop:
            return y - around + 0.2f * y;
        case kHollow:
            return around - y;
        case kShore:
            return -Coast(x, z);
        default:
            return woods;
    }
}

void Look() {
    constexpr int kSteps = 18;
    for (int i = 0; i < kCount; i++) {
        const Chest &c = kChests[i];
        const float  cx = (c.px - 540.0f) * 45.0f, cz = (c.pz - 420.0f) * 45.0f;
        float        best = kNowhere;
        for (int k = -kSteps; k <= kSteps; k++) {
            for (int j = -kSteps; j <= kSteps; j++) {
                const float x = cx + j * kAbout / kSteps, z = cz + k * kAbout / kSteps, suits = Suits(c.lie, x, z);
                if (suits > best) {
                    best = suits;
                    spots[i].pos[0] = x, spots[i].pos[1] = LandHeight(x, z), spots[i].pos[2] = z;
                    spots[i].there = true; // (.open is the save's)
                }
            }
        }
        Spot &s = spots[i];
        s.yaw = std::atan2(LandHeight(s.pos[0] - 40.0f, s.pos[2]) - LandHeight(s.pos[0] + 40.0f, s.pos[2]),
                           LandHeight(s.pos[0], s.pos[2] - 40.0f) - LandHeight(s.pos[0], s.pos[2] + 40.0f)); // its front down the slope
        if (std::getenv("KZ_WORLD_LOG") != nullptr) {
            std::fprintf(stderr, "openworld: chest %d %s at %.0f %.0f %.0f\n", i, s.there ? "stands" : "has NO place", s.pos[0], s.pos[1], s.pos[2]);
        }
    }
    found = true;
}

void Unlock(int i) {
    const Chest &c = kChests[i];
    if (const int refused = EdCheckGetItem(c.item); refused != 0) {
        DontGetItemMes(refused);
        SndSePlay(SE_BOX_OPEN, -1, 0);
        return;
    }
    const int attach = GetAddAttachItem(c.item) != 0 ? 3 : -1; // out here the best of them
    Kept()->vars["chest" + std::to_string(i)] = 1;
    spots[i].open = true;
    if (std::getenv("KZ_WORLD_LOG") != nullptr) {
        std::fprintf(stderr, "openworld: FIND chest %d opened, item %d x%d\n", i, c.item, c.count);
    }
    EdGetItem(c.item, c.count, attach);
    EdItemGetMes(c.item, c.count, attach, 40);
    sceVu0FVECTOR pos = {spots[i].pos[0] - Here()->x, spots[i].pos[1], spots[i].pos[2] - Here()->z, 1.0f}, rot = {0.0f, spots[i].yaw, 0.0f, 0.0f};
    EdSetOpenItemBox(pos, rot);
    SndSePlay(SE_BOX_OPEN, -1, 0);
}

} // namespace

std::string Rumour(float x, float z) {
    const Spot *next = nullptr;
    Lie         lie = kTop;
    int         from = -1; // the town whose thanks it is: those are told of first
    float       least = 1.0e9f;
    for (int i = 0; i < kCount; i++) {
        const float away = std::hypot(spots[i].pos[0] - x, spots[i].pos[2] - z);
        if (const int town = kChests[i].town; Stands(i) && !spots[i].open && (town >= 0) >= (from >= 0) && (away < least || (town >= 0) > (from >= 0))) {
            least = away, next = &spots[i], lie = kChests[i].lie, from = town;
        }
    }
    if (next == nullptr) {
        return {};
    }
    static constexpr const char *kWhere[][2] = {{"world.rumour.top", "up on a hilltop"}, {"world.rumour.hollow", "down in a hollow"},
                                                {"world.rumour.shore", "by the water"}, {"world.rumour.wood", "deep under the trees"}};
    static constexpr const char *kWay[][2] = {{"world.rumour.s", "south"}, {"world.rumour.se", "southeast"}, {"world.rumour.e", "east"}, {"world.rumour.ne", "northeast"},
                                              {"world.rumour.n", "north"}, {"world.rumour.nw", "northwest"}, {"world.rumour.w", "west"}, {"world.rumour.sw", "southwest"}};
    static constexpr const char *kFar[][2] = {{"world.rumour.near", "just a little way"}, {"world.rumour.walk", "a good walk"}, {"world.rumour.far", "a long way"}};
    const auto say = [](const char *const line[2]) { return localize::LocalizeText(line[0], line[1]); };
    const int  way = static_cast<int>(std::lround(std::atan2(next->pos[0] - x, next->pos[2] - z) / 0.7853982f) + 8) % 8;
    if (from >= 0) {
        static constexpr const char *kTown[] = {"Norune", "Matataki", "Queens", "Muska Lacka"};
        return localize::LocalizeFormat(localize::LocalizeText("world.rumour.thanks", "The people of %1 left a chest out for you, as thanks for all you did: %2 to the %3 of here."),
                                        {kTown[from], say(kFar[least < 1300.0f ? 0 : least < 4000.0f ? 1 : 2]), say(kWay[way])});
    }
    return localize::LocalizeFormat(localize::LocalizeText("world.rumour", "They say there's an old chest %1 to the %2 of here, %3."),
                                    {say(kFar[least < 1300.0f ? 0 : least < 4000.0f ? 1 : 2]), say(kWay[way]), say(kWhere[lie])});
}

bool ShoreNear(float x, float z, float out[4]) {
    float least = 1500.0f;
    for (float dz = -1500.0f; dz <= 1500.0f; dz += 50.0f) {
        for (float dx = -1500.0f; dx <= 1500.0f; dx += 50.0f) {
            const float y = LandHeight(x + dx, z + dz), away = std::hypot(dx, dz);
            if (away < least && y > kSea + 24.0f && y < kSea + 45.0f && RoadAway(x + dx, z + dz) > 80.0f && !ByTown(x + dx, z + dz)) {
                least = away;
                out[0] = x + dx, out[1] = y, out[2] = z + dz;
            }
        }
    }
    if (least >= 1500.0f) {
        return false;
    }
    out[3] = std::atan2(Coast(out[0] - 60.0f, out[2]) - Coast(out[0] + 60.0f, out[2]), Coast(out[0], out[2] - 60.0f) - Coast(out[0], out[2] + 60.0f)); // out to sea
    return true;
}

bool ChestNear() { return at >= 0; }

bool FishFrom(float angler[4], float swim[2], float water[2], CCharacter *who) {
    who = who == nullptr ? Chara : who;
    if (Here() == nullptr || who == nullptr || InsideTown(who->pos[0] + Here()->x, who->pos[2] + Here()->z) ||
        (who == Chara && (at >= 0 || FolkNear() || DranIsBy() || ShipUnderWay()))) {
        return false;
    }
    float rot[4]{};
    who->GetRotation(rot);
    const float fx = std::sin(rot[1]), fz = std::cos(rot[1]), x0 = who->pos[0] + Here()->x, z0 = who->pos[2] + Here()->z;
    const auto  height = [&](float on) { return LandHeight(x0 + fx * on, z0 + fz * on); };
    float       to = 0.0f;
    while (to < 48.0f && height(to) > kSea + 2.0f) { // he steps up to the water, since the cast is short
        to += 4.0f;
    }
    const float y = height(to);
    if (y > kSea + 2.0f || y < kSea - 8.0f || std::fabs(who->pos[1] - height(0.0f)) > 6.0f) {
        return false;
    }
    for (const float out : {35.0f, 65.0f, 85.0f}) {
        if (height(to + out) > kSea - 8.0f) {
            return false;
        }
    }
    angler[0] = x0 + fx * to - Here()->x, angler[1] = y, angler[2] = z0 + fz * to - Here()->z, angler[3] = rot[1];
    swim[0] = angler[0] + fx * 55.0f, swim[1] = angler[2] + fz * 55.0f;
    water[0] = kSea - y, water[1] = kSea - 9.0f - y;
    return true;
}

int CoastOf(CCharacter *who) {
    who = who == nullptr ? Chara : who;
    const Place *next = nullptr;
    for (const Place &p : Places()) {
        const auto away = [&](const Place &q) { return std::hypot(who->pos[0] + Here()->x - q.x, who->pos[2] + Here()->z - q.z); };
        next = next == nullptr || away(p) < away(*next) ? &p : next;
    }
    return next->map;
}

void FindsLoad() {
    at = -1;
    if (PlaceOf(MapNo) != nullptr) {
        const auto &kept = Kept()->vars;
        for (int i = 0; i < kCount; i++) {
            spots[i].open = kept.contains("chest" + std::to_string(i));
        }
    }
}

void FindsReady() {
    if (!found) {
        Look();
    }
}

void FindsStep(bool flying) {
    at = -1;
    if (flying || GameMode != ED_MODE_WALK || Chara == nullptr) {
        return;
    }
    float x = Chara->pos[0] + Here()->x, z = Chara->pos[2] + Here()->z;
    if (LampBy(x, z, 5.0f)) {
        Chara->SetPosition(x - Here()->x, Chara->pos[1], z - Here()->z);
    }
    for (int i = 0; i < kCount; i++) {
        const Spot &s = spots[i];
        const float dx = x - s.pos[0], dz = z - s.pos[2], away = std::hypot(dx, dz);
        if (!Stands(i) || s.open || away > kOpens || std::fabs(Chara->pos[1] - s.pos[1]) > 20.0f) {
            continue;
        }
        if (away < kSolid && away > 0.01f) {
            Chara->SetPosition(s.pos[0] + dx / away * kSolid - Here()->x, Chara->pos[1], s.pos[2] + dz / away * kSolid - Here()->z);
        }
        at = i;
        EdEventInfo.draw_exclamation_mark = true;
        if (EdMoveCharaInfo.key_lock == 0 && EdSystemMesCheck() == 0 && EdCheckViewMode() == 0 && EdPadDown(PAD_CROSS, 1) != 0) {
            Unlock(i);
        }
        return;
    }
}

int FindsKeepOff(float pos[3]) {
    float x = pos[0] + Here()->x, z = pos[2] + Here()->z;
    LampBy(x, z, 5.0f);
    int by = -1;
    for (int i = 0; i < kCount && by < 0; i++) {
        const float dx = x - spots[i].pos[0], dz = z - spots[i].pos[2], away = std::hypot(dx, dz);
        if (away > kOpens || !Stands(i) || spots[i].open || std::fabs(pos[1] - spots[i].pos[1]) > 20.0f) {
            continue;
        }
        if (away < kSolid && away > 0.01f) {
            x = spots[i].pos[0] + dx / away * kSolid, z = spots[i].pos[2] + dz / away * kSolid;
        }
        by = i;
    }
    pos[0] = x - Here()->x, pos[2] = z - Here()->z;
    return by;
}

void FindsOpen(int chest) {
    if (EdMoveCharaInfo.key_lock == 0 && EdSystemMesCheck() == 0 && GameMode == ED_MODE_WALK) {
        Unlock(chest);
    }
}

void FindsDraw() {
    const Place *here = Here();
    if (here == nullptr || !found || TreasureCursor == nullptr || Chara == nullptr) {
        return;
    }
    TexManager.ReloadTexture(Vif1Packet, 20); // the box's, as EdDrawSysCursor has it
    for (int i = 0; i < kCount; i++) {
        const Spot &s = spots[i];
        const float x = s.pos[0] - here->x, z = s.pos[2] - here->z;
        if (Stands(i) && !s.open && std::hypot(x - Chara->pos[0], z - Chara->pos[2]) < kSeen) {
            TreasureCursor->SetPosition(x, s.pos[1], z);
            TreasureCursor->SetRotation(0.0f, s.yaw, 0.0f);
            MGDraw(TreasureCursor);
        }
    }
}

} // namespace dc::game::openworld
