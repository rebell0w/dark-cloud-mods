// Green Cloud mod: a herb-growing business beside the main story. A wandering merchant (Sage) sets up by each town's
// gate once Norune starts to fill; from him the player grows strains in planters, fills customers' orders, sells,
// buys properties and climbs six ranks. Rare seeds drop in the dungeons. Opening a pouch gives a silly effect.
//
// Progress is the numbers of a quest ("green_cloud", quest/framework.hpp), so it is kept beside each save in
// quests.json and the save file itself is untouched. A save keeps them when the mod is off.
//
// Hooks: editloop.cpp (GreenCloudTownLoad, GreenCloudTown, GreenCloudDraw3D, GreenCloudDraw), dun/gameloop.cpp
// (GreenCloudDungeon), ebattle.cpp + dun/movechara.cpp (GreenCloudStick), randomitem.cpp (GreenCloudCoin),
// itembombeffect.cpp (GreenCloudFood), dngstatusdata.cpp (GreenCloudThirst), dun/gameloop.cpp (GreenCloudGilda).
// Models: tools/make_models.py. Tests: KZ_GREEN_CMD (Command below), KZ_GREEN_CHECK=1 (SelfCheck).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "character.hpp"
#include "collision.hpp"
#include "dataalloc.hpp"
#include "dataread.hpp"
#include "dataset.hpp"
#include "dngstatusdata.hpp"
#include "dun/gameloop.hpp"
#include "editground.hpp"
#include "editloop.hpp"
#include "editloop3.hpp"
#include "editmapscript.hpp"
#include "frameattr.hpp"
#include "gamepad.hpp"
#include "itemdata.hpp"
#include "localize/localize.hpp"
#include "main.hpp"
#include "menu_draw.hpp"
#include "mglib.hpp"
#include "monstorunit.hpp"
#include "quest/framework.hpp"
#include "quest/host.hpp"
#include "render/draw2d.hpp"
#include "render/gs_state.hpp"
#include "savedata.hpp"
#include "texture.hpp"
#include "ui/framework.hpp"

namespace dc::game {

namespace {

using dc::localize::LocalizeFormat;

std::string L(const char *key, const char *english) {
    return dc::localize::LocalizeText(std::string("green.") + key, english);
}

// ---------------------------------------------------------------- the business, as data

enum Effect {
    kNone,
    kMoonwalk,
    kMunchies,
    kHeavyCloud,
    kFairyVision,
    kCosmicThirst,
    kGildaVision,
    kDransWings
};

constexpr std::array<const char *, 8> kEffectNames = {"", "Moonwalking", "Munchies", "Heavy Cloud",
                                                      "Fairy Vision", "Cosmic Thirst", "Gilda Vision", "Dran's Wings"};
constexpr std::array<const char *, 8> kEffectTexts = {"",
                                                      "Feet slide like ice.",
                                                      "Food in a dungeon heals 30 more HP.",
                                                      "Slow steps, but thirst comes half as fast.",
                                                      "Colours swim and sparkle.",
                                                      "Thirst comes twice as fast.",
                                                      "Dropped Gilda looks enormous, and is worth half again.",
                                                      "A pair of wings, just for show."};

constexpr int                                kRegions = 7;
constexpr int                                kShaft = 6; // the last region is the Demon Shaft: no town, so no garden or merchant
constexpr std::array<const char *, kRegions> kRegionNames = {"Norune", "Matataki", "Queens", "Muska Lacka",
                                                             "Brownboo", "Yellow Drops", "Demon Shaft"};

// Where Sage and the garden stand in each town, by where the player comes in and off the ground Georama can build on.
// yaw (degrees, 0 is +z) is the way they face; the planters go left of that and back from x, z, two deep.
struct Site {
    int   map;
    float sage_x, sage_z, sage_yaw;
    float x, z, yaw;
    float top; // look for the ground below this height
};

constexpr std::array<Site, kRegions - 1> kSites = {
    {
     {0, -779.0f, -376.0f, 0.0f, -758.0f, -382.0f, 0.0f, 60.0f},
     {1, -212.0f, -92.0f, 180.0f, -232.0f, -95.0f, 180.0f, 60.0f},
     {2, 1460.0f, -32.0f, -35.0f, 1468.0f, -110.0f, -90.0f, 230.0f},
     {3, 795.0f, 358.0f, -90.0f, 800.0f, 280.0f, -90.0f, 60.0f},
     {14, -257.0f, -80.0f, 72.0f, -258.0f, -98.0f, 72.0f, 60.0f},
     {4, 50.0f, -577.0f, 0.0f, 70.0f, -560.0f, 0.0f, 150.0f},
     }
};

struct Strain {
    const char *name;
    int         region;  // where it is from (and, with a seed price, where Sage sells its seeds)
    int         seed;    // a seed's price, 0: only found in `dungeon`
    int         dungeon; // 0 Divine Beast Cave .. 6 Demon Shaft, -1: not found in one
    int         floor;   // the first floor it drops on
    float       days;    // to ripen
    int         price;   // a pouch's, at home
    Effect      effect;
    float       glow[3]; // light added to its plants
};

// A strain's place in this list is its number in saves: add new ones at the end.
constexpr std::array<Strain, 24> kStrains = {
    {
     {"Norune Green", 0, 15, -1, 0, 0.5f, 30, kMunchies, {0, 0, 0}},
     {"Windmill Haze", 0, 40, -1, 0, 0.8f, 55, kMoonwalk, {30, 30, 0}},
     {"Wise Owl Haze", 1, 60, -1, 0, 0.8f, 80, kHeavyCloud, {0, 10, 35}},
     {"Queen's Kush", 2, 110, -1, 0, 1.0f, 135, kGildaVision, {50, 0, 50}},
     {"Oasis Gold", 3, 160, -1, 0, 1.0f, 190, kCosmicThirst, {75, 45, 0}},
     {"Brownboo Glow", 4, 210, -1, 0, 1.2f, 250, kFairyVision, {0, 70, 75}},
     {"Yellow Drop Dream", 5, 260, -1, 0, 1.2f, 300, kMoonwalk, {85, 75, 0}},
     {"Dran's Breath", 0, 0, 0, 3, 1.0f, 120, kDransWings, {70, 10, 0}},
     {"Treant's Tears", 1, 0, 1, 3, 1.2f, 180, kHeavyCloud, {0, 35, 20}},
     {"La Saia's Frost", 2, 0, 2, 3, 1.2f, 240, kFairyVision, {45, 65, 90}},
     {"Scorpion Sting", 3, 0, 3, 3, 1.4f, 310, kCosmicThirst, {90, 20, 10}},
     {"Lunar Kush", 5, 0, 4, 3, 1.5f, 390, kMoonwalk, {60, 60, 90}},
     {"Seda's Sorrow", 5, 0, 5, 3, 1.6f, 480, kFairyVision, {60, 0, 80}},
     {"Demon Shaft Diesel", kShaft, 0, 6, 1, 1.8f, 600, kHeavyCloud, {80, 0, 25}},
     {"Dark Genie OG", kShaft, 0, 6, 20, 2.0f, 900, kGildaVision, {45, 0, 95}},
     {"Phoenix Plume", 3, 0, 3, 10, 1.6f, 420, kDransWings, {95, 50, 0}},
     {"Garayan Gold", 0, 0, 7, 0, 1.2f, 260, kCosmicThirst, {20, 60, 90}}, // caught fishing
     {"Back Floor Black", kShaft, 0, 8, 0, 1.6f, 520, kHeavyCloud, {30, 0, 60}}, // on Back Floors
     {"Norune Breeze", 0, 0, 9, 0, 0.7f, 85, kMoonwalk, {20, 40, 10}}, // the hybrids (kCrosses)
     {"Elder Owl", 1, 0, 9, 0, 1.1f, 290, kHeavyCloud, {10, 30, 45}},
     {"Frost Queen", 2, 0, 9, 0, 1.2f, 420, kGildaVision, {60, 50, 95}},
     {"Desert Sting", 3, 0, 9, 0, 1.3f, 470, kCosmicThirst, {95, 40, 0}},
     {"Glowfish Kush", 4, 0, 9, 0, 1.3f, 450, kFairyVision, {0, 90, 90}},
     {"Genie's Moon", kShaft, 0, 9, 0, 2.2f, 1300, kGildaVision, {80, 40, 110}},
     }
};
constexpr int kStrainCount = static_cast<int>(kStrains.size());
constexpr int kFishing = 7, kBackFloors = 8, kCrossed = 9; // a strain's "dungeon" when caught fishing, found on Back Floors, bred

// Crossbreeding: two strains ripening in neighbouring planters (front and back, or side by side) may give a seed of
// their hybrid when one of them is cut.
struct Cross {
    int a, b, child;
};

constexpr std::array<Cross, 6> kCrosses = {
    {{0, 1, 18}, {2, 8, 19}, {3, 9, 20}, {4, 10, 21}, {5, 16, 22}, {11, 14, 23}}
};

// Customers are grown-ups passing through; their orders wait in the ledger. A place in the list is a number in saves.
struct Customer {
    const char *name;
    int         region; // orders once that region is open
    int         rank;   // and the business is this well known
    int         likes;  // pays the most for this strain
    Effect      wants;  // and asks for this effect most
};

// The first two order from the start; the others try a free sample first (Schedule 1's way of winning customers).
constexpr std::array<Customer, 11> kCustomers = {
    {
     {"Weary Miller", 0, 0, 0, kMunchies},
     {"Travelling Bard", 0, 0, 1, kMoonwalk},
     {"Woodland Hunter", 1, 1, 2, kHeavyCloud},
     {"Retired Merchant", 2, 1, 3, kGildaVision},
     {"Harbour Captain", 2, 2, 9, kCosmicThirst},
     {"Desert Explorer", 3, 2, 4, kCosmicThirst},
     {"Mushroom Scholar", 4, 2, 5, kFairyVision},
     {"Moon Engineer", 5, 3, 11, kMoonwalk},
     {"Night Watchman", 5, 3, 6, kFairyVision},
     {"Mysterious Collector", kShaft, 4, 14, kGildaVision},
     {"Hooded Stranger", kShaft, 6, 23, kGildaVision}, // the finale's: never heard of, comes once (kStranger)
     }
};
constexpr int kStranger = 10;

struct Rank {
    const char *name;
    int         fame;
};

constexpr std::array<Rank, 6> kRanks = {
    {{"Village Herbalist", 0},
     {"Local Merchant", 40},
     {"Green Trader", 150},
     {"Terra's Finest", 400},
     {"Lunar Mogul", 900},
     {"The Green Genie", 2000}}
};

enum Property {
    kCottage,
    kPlots,
    kShed,
    kGreenhouse,
    kStorefront,
    kWorkshop,
    kLaboratory,
    kRack, // (v0.7: a property's place is its number in saves)
    kSprinklers,
    kPropertyCount
};

struct PropertyDef {
    const char        *name;
    const char        *text;
    int                region; // sold once this region is open
    int                rank;
    std::array<int, 2> price; // of each level (0: no such level)
};

constexpr std::array<PropertyDef, kPropertyCount> kProperties = {
    {
     {"Herbalist's Cottage", "One more order at a time.", 0, 0, {250, 0}},
     {"Garden Plots", "Two more planters in every garden.", 1, 0, {400, 1500}},
     {"Storage Shed", "Keep 30 pouches of a strain, not 10.", 1, 1, {700, 0}},
     {"Greenhouse", "Everything ripens a third sooner.", 2, 1, {2000, 0}},
     {"Merchant Storefront", "Sage pays a quarter more.", 2, 2, {4000, 0}},
     {"Underground Workshop", "Pouches last twice as long.", 3, 3, {7000, 0}},
     {"Lunar Laboratory", "Moon machines water, pick and replant.", 5, 3, {15000, 0}},
     {"Drying Rack", "Hang pouches by Sage for a day: they come down a grade better. Level 2: eight hooks.", 0, 0, {150, 600}},
     {"Copper Sprinklers", "On every planter: they water just right whenever the soil dries.", 2, 1, {3000, 0}},
     }
};

constexpr int kMostPlots = 8;
constexpr int kMostOrders = 4;
constexpr int kTicksPerDay = 1200; // the clock below
constexpr int kEffectFrames = 60 * 180;

// ---------------------------------------------------------------- progress

constexpr const char *kQuest = "green_cloud";

quest::Progress *Progress() {
    if (quest::Find(kQuest) == nullptr) {
        quest::QuestHostSetup();
        quest::Register(quest::Builder(kQuest).Stages({"open"}).Build());
    }
    // The framework hands a quest's numbers only to its conversations; this one runs its own screens.
    return const_cast<quest::Progress *>(quest::FindProgress(kQuest));
}

int Get(const std::string &name) {
    const auto &vars = Progress()->vars;
    const auto  it = vars.find(name);
    return it != vars.end() ? it->second : 0;
}

void Set(const std::string &name, int value) {
    if (value == 0) {
        Progress()->vars.erase(name);
    } else {
        Progress()->vars[name] = value;
    }
}

void Add(const std::string &name, int value) {
    Set(name, Get(name) + value);
}

std::string Key(const char *what, int i) {
    return std::format("{}{}", what, i);
}

std::string PlotKey(int region, int plot, const char *what) {
    return std::format("plot{}.{}.{}", region, plot, what);
}

// The time since the game began, which only goes forward: the Adventure Day turns at 8.5 on the 12-hour dial.
int Clock() {
    const float since = std::fmod(SaveData->GetNowTime() - 8.5f + 12.0f, 12.0f);
    return SaveData->GetDay() * kTicksPerDay + static_cast<int>(since * (kTicksPerDay / 12.0f));
}

int Random(int below) {
    return rand() % 32768 % below; // the game's rand() is the PS2's, up to 2^31 - 1
}

int RankNow() {
    const int fame = Get("fame");
    int       rank = 0;
    while (rank + 1 < static_cast<int>(kRanks.size()) && fame >= kRanks[rank + 1].fame) {
        rank++;
    }
    return rank;
}

int RegionHere() {
    for (int r = 0; r < kShaft; r++) {
        if (kSites[r].map == MapNo) {
            return r;
        }
    }
    return -1;
}

bool RegionOpen(int region) {
    return region == 0 || (region == kShaft ? SaveData->QuestDungeon(6, 0) > 0 : SaveData->VisitMap(kSites[region].map, 0) > 0 || RegionHere() == region);
}

int Level(int property) {
    return Get(Key("own", property));
}

int Plots() {
    return 4 + 2 * Level(kPlots);
}

int StockRoom() {
    return Level(kShed) > 0 ? 30 : 10;
}

int OrderRoom() {
    return 3 + Level(kCottage);
}

int MixBonus(int mix); // (the mixers come with the garden's supplies, further down)

// What Sage pays here for a pouch of a grade (0 Rough .. 3 Heavenly), mixed with a mixer (0: none): more for what
// doesn't grow in this town.
int Price(int strain, int region, int grade, int mix = 0) {
    constexpr std::array<float, 4> kPay = {0.6f, 1.0f, 1.5f, 2.2f}; // (as kGradePay, defined further down)
    const Strain                  &s = kStrains[strain];
    float price = static_cast<float>(s.price) * (s.region == region ? 1.0f : 1.2f) * kPay[grade] * static_cast<float>(100 + MixBonus(mix)) / 100.0f;
    return static_cast<int>(Level(kStorefront) > 0 ? price * 1.25f : price);
}

bool Known(int strain) {
    return Get(Key("known", strain)) != 0;
}

std::vector<std::string> g_toasts;
int                      g_toast_frames = 0;

void Toast(const std::string &text) {
    std::fprintf(stderr, "green cloud: %s\n", text.c_str());
    g_toasts.push_back(text);
}

void Learn(int strain) {
    if (!Known(strain)) {
        Set(Key("known", strain), 1);
        Toast(LocalizeFormat(L("toast.new_strain", "New strain: %1"), {kStrains[strain].name}));
    }
}

void GainFame(int fame) {
    const int before = RankNow();
    Add("fame", fame);
    if (RankNow() > before) {
        Toast(LocalizeFormat(L("toast.rank", "Your business is now known as: %1"), {kRanks[RankNow()].name}));
    }
}

// ---------------------------------------------------------------- the garden

// Supplies, from Sage in any town once their region is open. A supply's place in the list is its number in saves.
enum Supply {
    kGardenSoil,
    kRichSoil,
    kMoonSoil,
    kFertilizer,
    kSpeedGrow,
    kPgr,
    kMint, // the mixers
    kOwlDown,
    kSeaSalt,
    kDesertSugar,
    kGlowcap,
    kGoldLeaf,
    kSupplyCount
};

struct SupplyDef {
    const char *name;
    const char *text;
    int         price;
    int         region;
};

constexpr std::array<SupplyDef, kSupplyCount> kSupplies = {
    {
     {"Garden Soil", "Fills a planter for one crop.", 10, 0},
     {"Rich Soil", "Lasts two crops, and they grow a grade better.", 35, 1},
     {"Moon Soil", "Lasts three crops, a grade better and a fifth quicker.", 90, 4},
     {"Fertilizer", "This crop grows a grade better.", 25, 0},
     {"Speed Grow", "A quarter of the growing done at once.", 30, 1},
     {"PGR", "Two more buds, but a grade worse.", 40, 2},
     {"Mint Leaf", "A mixer: adds Moonwalking, and a quarter to the price.", 6, 0},
     {"Owl Down", "A mixer: adds Heavy Cloud, and 30% to the price.", 12, 1},
     {"Sea Salt", "A mixer: adds Cosmic Thirst, and 35% to the price.", 20, 2},
     {"Desert Sugar", "A mixer: adds Munchies, and 40% to the price.", 30, 3},
     {"Glowcap Dust", "A mixer: adds Fairy Vision, and half again to the price.", 45, 4},
     {"Gold Leaf", "A mixer: adds Gilda Vision, and 60% to the price.", 60, 5},
     }
};

// Mixing (Schedule 1's mixing station): a pouch and a mixer make a mixed pouch, with the mixer's effect as well
// as its own and a better price. A mixer's place in the list is its number in saves (a mix is its place + 1).
struct MixerDef {
    Supply      supply;
    Effect      effect;
    int         bonus; // percent on the price
    const char *word;  // before the strain's name
};

constexpr std::array<MixerDef, 6> kMixers = {
    {{kMint, kMoonwalk, 25, "Minted"},
     {kOwlDown, kHeavyCloud, 30, "Downy"},
     {kSeaSalt, kCosmicThirst, 35, "Salted"},
     {kDesertSugar, kMunchies, 40, "Sugared"},
     {kGlowcap, kFairyVision, 50, "Shimmering"},
     {kGoldLeaf, kGildaVision, 60, "Gilded"}}
};
constexpr int kMixes = 1 + static_cast<int>(kMixers.size()); // none, then each mixer

int MixBonus(int mix) {
    return mix > 0 && mix < kMixes ? kMixers[mix - 1].bonus : 0;
}

// A pouch's name: "Minted Norune Green".
std::string MixName(int strain, int mix) {
    return mix > 0 && mix < kMixes ? std::format("{} {}", L(std::format("mix.word.{}", mix).c_str(), kMixers[mix - 1].word), kStrains[strain].name)
                                   : std::string(kStrains[strain].name);
}
constexpr std::array<int, 3> kSoilUses = {1, 2, 3};
constexpr int                kAddFertilizer = 1, kAddSpeedGrow = 2, kAddPgr = 4; // a plot's "add" bits

constexpr std::array<const char *, 4> kGrades = {"Rough", "Standard", "Premium", "Heavenly"};
constexpr std::array<int, 4>          kGradePay = {60, 100, 150, 220}; // percent of a strain's price

// Moisture: a full planter (kFull) dries out in 0.6 of a day. A plant grows only while its soil is damp; one left
// dry is a grade worse. A watering that ends in the band is "just right": all of a crop's just right is a grade
// better and a bud more.
constexpr int kFull = 100000, kBandLow = 70000, kBandHigh = 95000, kThirsty = 30000;
constexpr int kDrainPerTick = kFull * 10 / (6 * kTicksPerDay);
constexpr int kCareWatered = 1, kCareSloppy = 2, kCareDried = 4; // a plot's "care" bits

int Supplies(int supply) {
    return Get(Key("supply", supply));
}

// Pouches are kept by strain, grade and mix; v0.1/v0.2's "stock<s>" are Standard.
std::string StockKey(int strain, int grade, int mix = 0) {
    return mix > 0 ? std::format("stock{}g{}m{}", strain, grade, mix) : grade == 1 ? Key("stock", strain) : std::format("stock{}g{}", strain, grade);
}

int Stock(int strain, int grade, int mix = 0) {
    return Get(StockKey(strain, grade, mix));
}

struct Pouch {
    int strain, grade, mix;
};

// The effects a pouch gives.
bool Gives(const Pouch &p, int effect) {
    return kStrains[p.strain].effect == effect || (p.mix > 0 && p.mix < kMixes && kMixers[p.mix - 1].effect == effect);
}

// All of a strain's pouches, mixed ones too (the shed's room).
int Stock(int strain) {
    int all = 0;
    for (int g = 0; g < 4; g++) {
        for (int m = 0; m < kMixes; m++) {
            all += Stock(strain, g, m);
        }
    }
    return all;
}

struct Plot {
    int   soil = -1; // kGardenSoil .. kMoonSoil, -1: the frame is empty
    int   uses = 0;  // crops the soil has left, this one too
    int   strain = -1;
    int   moist = 0;
    int   add = 0, care = 0;
    int   cut = 0; // buds snipped from it
    float grown = 0.0f; // 0 .. 1 ripe

    bool Ripe() const { return strain >= 0 && grown >= 1.0f; }
    bool Growing() const { return strain >= 0 && grown < 1.0f; }
    bool Thirsty() const { return Growing() && moist < kThirsty; }
    bool Perfect() const { return (care & kCareWatered) != 0 && (care & (kCareSloppy | kCareDried)) == 0; }
    int  Buds() const { return 4 + ((add & kAddPgr) != 0 ? 2 : 0) + (Perfect() ? 1 : 0); }
    // Good soil, fertilizer and watering just right: all three Heavenly, two Premium; PGR or going dry cost one.
    int Grade() const {
        const int points = (soil >= kRichSoil ? 1 : 0) + ((add & kAddFertilizer) != 0 ? 1 : 0) + (Perfect() ? 1 : 0) -
                           ((add & kAddPgr) != 0 ? 1 : 0) - ((care & kCareDried) != 0 ? 1 : 0);
        return points < 0 ? 0 : points <= 1 ? 1 : points;
    }
};

// Growing time, in hundredths of a clock tick.
int Need(int strain, int soil) {
    return static_cast<int>(kStrains[strain].days * kTicksPerDay * 100.0f * (Level(kGreenhouse) > 0 ? 0.67f : 1.0f) /
                            (soil == kMoonSoil ? 1.2f : 1.0f) * (Get("finale") >= 2 ? 0.8f : 1.0f));
}

// Brings a plot up to the clock: the soil dries, and the plant grows while it was damp.
void Update(int region, int plot) {
    const auto key = [&](const char *what) { return PlotKey(region, plot, what); };
    const int  now = Clock();
    const int  strain = Get(key("strain")) - 1;
    if (strain >= 0 && Get(key("soil")) == 0) { // a v0.1/v0.2 plant: in Garden Soil, damp, grown by its age
        Set(key("soil"), kGardenSoil + 1);
        Set(key("uses"), 1);
        Set(key("grow"), std::max(1, (now - Get(key("since"))) * 100));
        Set(key("moist"), kFull);
        Set(key("at"), now + 1);
        Set(key("since"), 0);
        Set(key("water"), 0);
        return;
    }
    const int stored = Get(key("at")), at = stored - 1; // (stored one up: 0 is "never")
    if (Get(key("soil")) == 0 || (stored != 0 && now <= at)) {
        return;
    }
    Set(key("at"), now + 1);
    if (stored == 0) {
        return;
    }
    const int dt = now - at, moist = Get(key("moist"));
    if (strain >= 0 && strain < kStrainCount) {
        const int need = Need(strain, Get(key("soil")) - 1), grow = Get(key("grow"));
        if (grow < need) {
            const int wet = std::min(dt, moist / kDrainPerTick); // ticks it was damp
            Set(key("grow"), std::min(need, std::max(1, grow + wet * 100)));
            if (wet < dt) {
                Set(key("care"), Get(key("care")) | kCareDried);
            }
        }
    }
    Set(key("moist"), std::max(0, moist - dt * kDrainPerTick));
}

Plot PlotAt(int region, int plot) {
    Update(region, plot);
    const auto key = [&](const char *what) { return PlotKey(region, plot, what); };
    Plot       p;
    const int  soil = Get(key("soil")) - 1;
    if (soil < kGardenSoil || soil > kMoonSoil) {
        return p;
    }
    p.soil = soil;
    p.uses = Get(key("uses"));
    p.moist = Get(key("moist"));
    const int strain = Get(key("strain")) - 1;
    if (strain < 0 || strain >= kStrainCount) {
        return p;
    }
    p.strain = strain;
    p.add = Get(key("add"));
    p.care = Get(key("care"));
    p.cut = Get(key("cut"));
    p.grown = std::clamp(static_cast<float>(Get(key("grow"))) / static_cast<float>(Need(strain, soil)), 0.0f, 1.0f);
    return p;
}

void ClearPlant(int region, int plot) {
    for (const char *what : {"strain", "grow", "add", "care", "cut", "since", "water"}) {
        Set(PlotKey(region, plot, what), 0);
    }
}

// The strain last sown here, -1 for none.
int LastPlanted(int region, int plot) {
    const int s = Get(PlotKey(region, plot, "last")) - 1;
    return s < kStrainCount ? s : -1;
}

// An empty frame filled with a bag of soil.
bool FillSoil(int region, int plot, int soil) {
    if (PlotAt(region, plot).soil >= 0 || soil < kGardenSoil || soil > kMoonSoil || Supplies(soil) <= 0) {
        return false;
    }
    Add(Key("supply", soil), -1);
    Set(PlotKey(region, plot, "soil"), soil + 1);
    Set(PlotKey(region, plot, "uses"), kSoilUses[soil]);
    Set(PlotKey(region, plot, "moist"), kFull / 4);
    Set(PlotKey(region, plot, "at"), Clock() + 1);
    return true;
}

bool Plant(int region, int plot, int strain) {
    const Plot p = PlotAt(region, plot);
    if (p.soil < 0 || p.strain >= 0 || Get(Key("seed", strain)) <= 0) {
        return false;
    }
    Add(Key("seed", strain), -1);
    ClearPlant(region, plot);
    Set(PlotKey(region, plot, "strain"), strain + 1);
    Set(PlotKey(region, plot, "grow"), 1);
    Set(PlotKey(region, plot, "last"), strain + 1); // (kept after picking: what to sow here again)
    return true;
}

// The end of a watering, the soil now this damp: how it went.
enum Pour {
    kSplash,
    kJustRight,
    kSoaked
};

Pour Watered(int region, int plot, int moist) {
    Set(PlotKey(region, plot, "moist"), std::min(kFull, moist));
    const Pour how = moist < kBandLow ? kSplash : moist <= kBandHigh ? kJustRight : kSoaked;
    if (PlotAt(region, plot).Growing()) {
        Set(PlotKey(region, plot, "care"), Get(PlotKey(region, plot, "care")) | kCareWatered | (how == kJustRight ? 0 : kCareSloppy));
    }
    return how;
}

bool CanWater(const Plot &p) {
    return p.soil >= 0 && p.moist < kBandLow;
}

// An additive (kFertilizer .. kPgr) poured on a growing plant, once each a crop.
bool AddTo(int region, int plot, int supply) {
    const Plot p = PlotAt(region, plot);
    const int  bit = supply == kFertilizer ? kAddFertilizer : supply == kSpeedGrow ? kAddSpeedGrow : kAddPgr;
    if (!p.Growing() || (p.add & bit) != 0 || Supplies(supply) <= 0) {
        return false;
    }
    Add(Key("supply", supply), -1);
    Set(PlotKey(region, plot, "add"), p.add | bit);
    if (supply == kSpeedGrow) {
        const int need = Need(p.strain, p.soil);
        Set(PlotKey(region, plot, "grow"), std::min(need, Get(PlotKey(region, plot, "grow")) + need / 4));
    }
    return true;
}

void Chance(std::vector<int> grow, const std::string &tries, int odds, int sure, const std::string &found); // (further down)

// A crop's end in a planter: a neighbour at least three quarters grown with the cross's other strain may give a seed
// of their hybrid, one crop in three; the second such crop at the latest the first time.
void CrossPollinate(int region, int plot, int strain);

// Snips one bud off a ripe plant: a pouch of its grade. The last one ends the crop: seeds back, and the soil
// is used once more (gone when used up). False when there is no room for the pouch.
bool Snip(int region, int plot) {
    const Plot p = PlotAt(region, plot);
    if (!p.Ripe() || Stock(p.strain) >= StockRoom()) {
        return false;
    }
    Add(StockKey(p.strain, p.Grade()), 1);
    Add(Key("grown", p.strain), 1);
    Add(PlotKey(region, plot, "cut"), 1);
    if (p.cut + 1 < p.Buds()) {
        return true;
    }
    const int seeds = 1 + (Random(100) < 25 ? 1 : 0); // enough to sow it again
    Add(Key("seed", p.strain), seeds);
    Add("harvests", 1);
    CrossPollinate(region, plot, p.strain);
    ClearPlant(region, plot);
    Toast(LocalizeFormat(L("toast.harvest", "%1 (%2) x%3, seeds x%4"),
                         {kStrains[p.strain].name, kGrades[p.Grade()], std::to_string(p.Buds()), std::to_string(seeds)}));
    if (p.uses <= 1) {
        for (const char *what : {"soil", "uses", "moist", "at"}) {
            Set(PlotKey(region, plot, what), 0);
        }
        Toast(L("toast.soil_spent", "The soil is spent: the planter needs fresh soil."));
    } else {
        Add(PlotKey(region, plot, "uses"), -1);
    }
    return true;
}

void CrossPollinate(int region, int plot, int strain) {
    for (const Cross &c : kCrosses) {
        const int other = c.a == strain ? c.b : c.b == strain ? c.a : -1;
        for (const int n : {plot ^ 1, plot - 2, plot + 2}) {
            if (other >= 0 && n >= 0 && n < Plots() && PlotAt(region, n).strain == other && PlotAt(region, n).grown >= 0.75f) {
                Chance({c.child}, Key("crossed", c.child), 3, 2, L("toast.hybrid", "Pollen crossed between the planters: a seed of %1!"));
                return;
            }
        }
    }
}

// Every bud at once (Tend all, the laboratory). False when none could be taken.
bool Harvest(int region, int plot) {
    bool any = false;
    while (PlotAt(region, plot).Ripe() && Snip(region, plot)) {
        any = true;
    }
    return any;
}

// The sprinklers and the Lunar Laboratory's machines, in every garden: just-right watering (the sprinklers' too),
// the harvest and the same strain sown again (the laboratory's).
// shortcut: the sprinklers water when a town frame looks, so a plant can go dry in a long dungeon trip; give
// Update a "watered by" flag if that is ever felt.
void Automate() {
    if (Level(kLaboratory) == 0 && Level(kSprinklers) == 0) {
        return;
    }
    for (int r = 0; r < kShaft; r++) {
        for (int i = 0; i < Plots(); i++) {
            const Plot p = PlotAt(r, i);
            if (p.Growing() && CanWater(p)) {
                Watered(r, i, (kBandLow + kBandHigh) / 2);
            }
            if (Level(kLaboratory) == 0) {
                continue;
            }
            if (p.Ripe() && Harvest(r, i) && Plant(r, i, p.strain)) {
                Watered(r, i, (kBandLow + kBandHigh) / 2);
            }
        }
    }
}

// Ripe and thirsty plants in a region's garden.
void Count(int region, int &ripe, int &thirsty) {
    ripe = thirsty = 0;
    for (int i = 0; i < Plots(); i++) {
        const Plot p = PlotAt(region, i);
        ripe += p.Ripe() ? 1 : 0;
        thirsty += p.Thirsty() ? 1 : 0;
    }
}

// ---------------------------------------------------------------- orders

struct Order {
    int customer = -1, strain = 0, count = 0, pay = 0;
    int due = 0;    // the last day (Today()) it can be filled; 0 in v0.1 saves, given one at the next day's turn
    int grade = 0;  // the lowest grade it takes (v0.2 orders: any)
    int effect = 0; // kNone: pouches of the strain, unmixed; else any pouch with this effect (the strain is the pay's measure)
};

int Today() {
    return SaveData->GetDay() + 1; // (0 is "never")
}

constexpr int kNoHurry = 1 << 24; // the finale's order never goes


Order OrderAt(int slot) {
    Order o;
    o.customer = Get(Key("order.who", slot)) - 1;
    o.strain = Get(Key("order.strain", slot));
    o.count = Get(Key("order.count", slot));
    o.pay = Get(Key("order.pay", slot));
    o.due = Get(Key("order.due", slot));
    o.grade = std::clamp(Get(Key("order.grade", slot)) - 1, 0, 3);
    o.effect = std::clamp(Get(Key("order.effect", slot)), 0, static_cast<int>(kDransWings));
    if (o.customer < 0 || o.customer >= static_cast<int>(kCustomers.size()) || o.strain < 0 || o.strain >= kStrainCount || o.count <= 0) {
        return Order{};
    }
    return o;
}

void SetOrder(int slot, const Order &o) {
    Set(Key("order.who", slot), o.customer + 1);
    Set(Key("order.strain", slot), o.strain);
    Set(Key("order.count", slot), o.count);
    Set(Key("order.pay", slot), o.pay);
    Set(Key("order.due", slot), o.due);
    Set(Key("order.grade", slot), o.customer >= 0 ? o.grade + 1 : 0);
    Set(Key("order.effect", slot), o.customer >= 0 ? o.effect : 0);
}

// What an order takes, in the order it takes them: the lowest grades that will do first.
std::vector<Pouch> Takes(const Order &o) {
    std::vector<Pouch> out;
    for (int g = o.grade; g < 4; g++) {
        for (int s = 0; s < kStrainCount; s++) {
            for (int m = 0; m < kMixes; m++) {
                if (o.effect == kNone ? s == o.strain && m == 0 : Gives({s, g, m}, o.effect)) {
                    out.push_back({s, g, m});
                }
            }
        }
    }
    return out;
}

// Pouches good enough for an order.
int Have(const Order &o) {
    int have = 0;
    for (const auto [s, g, m] : Takes(o)) {
        have += Stock(s, g, m);
    }
    return have;
}

using Kept = std::array<std::array<std::array<int, kMixes>, 4>, kStrainCount>;

// What open orders would take now, by strain, grade and mix.
Kept Reserved() {
    Kept taken{};
    for (int i = 0; i < kMostOrders; i++) {
        const Order o = OrderAt(i);
        int         want = o.customer >= 0 ? o.count : 0;
        for (const auto [s, g, m] : Takes(o)) {
            const int take = std::min(want, Stock(s, g, m) - taken[s][g][m]);
            taken[s][g][m] += take;
            want -= take;
        }
    }
    return taken;
}

// A customer is won over by a sample they liked (served ones from before v0.5 count).
bool Won(int customer) {
    return customer < 2 || Get(Key("won", customer)) != 0 || Get(Key("served", customer)) > 0;
}

bool Heard(int customer) {
    return RegionOpen(kCustomers[customer].region) && RankNow() >= kCustomers[customer].rank;
}

bool Orders(int customer) {
    return Heard(customer) && Won(customer);
}

// Customers who have heard of the business and would try a sample.
std::vector<int> Curious() {
    std::vector<int> out;
    for (int c = 0; c < static_cast<int>(kCustomers.size()); c++) {
        if (Heard(c) && !Won(c)) {
            out.push_back(c);
        }
    }
    return out;
}

// The pouch a sample for a customer would be: their strain, else one with their effect, else the best spare one.
bool SampleFor(int customer, Pouch &out) {
    const Customer &c = kCustomers[customer];
    const Kept      kept = Reserved();
    int             best = -1;
    for (int s = 0; s < kStrainCount; s++) {
        for (int g = 0; g < 4; g++) {
            for (int m = 0; m < kMixes; m++) {
                const int score = (s == c.likes && m == 0 ? 200 : 0) + (Gives({s, g, m}, c.wants) ? 100 : 0) + g * 10 - m;
                if (Stock(s, g, m) - kept[s][g][m] > 0 && score > best) {
                    best = score;
                    out = {s, g, m};
                }
            }
        }
    }
    return best >= 0;
}

// A free sample: what they like wins them for sure, anything else maybe (the better the grade, the likelier).
bool GiveSample(int customer) {
    Pouch p;
    if (!SampleFor(customer, p)) {
        Toast(L("toast.no_sample", "No spare pouch to give as a sample."));
        return false;
    }
    const Customer &c = kCustomers[customer];
    Add(StockKey(p.strain, p.grade, p.mix), -1);
    if ((p.strain == c.likes && p.mix == 0) || Gives(p, c.wants) || Random(100) < 40 + 20 * p.grade) {
        Set(Key("won", customer), 1);
        GainFame(3);
        Toast(LocalizeFormat(L("toast.won", "%1 liked it, and will order from you now."), {c.name}));
    } else {
        Toast(LocalizeFormat(L("toast.not_won", "%1 wasn't won over. Something they like might do it."), {c.name}));
    }
    return true;
}

void NewOrder(int slot) {
    std::vector<int> who, what;
    for (int c = 0; c < static_cast<int>(kCustomers.size()); c++) {
        bool waiting = false;
        for (int i = 0; i < kMostOrders; i++) {
            waiting = waiting || OrderAt(i).customer == c;
        }
        if (Orders(c) && !waiting) {
            who.push_back(c);
        }
    }
    for (int s = 0; s < kStrainCount; s++) {
        if (Known(s)) {
            what.push_back(s);
        }
    }
    if (who.empty() || what.empty()) {
        return;
    }
    Order o;
    o.customer = who[Random(static_cast<int>(who.size()))];
    const Customer &c = kCustomers[o.customer];
    const bool      favourite = Known(c.likes) && Random(100) < 65;
    o.strain = favourite ? c.likes : what[Random(static_cast<int>(what.size()))];
    o.count = 2 + Random(3 + RankNow());
    // After the first order, some want an effect, not a strain: the ones they can be made (their strains are known,
    // or their mixer is sold). Paid by the cheapest known strain, but well: a cheap strain mixed fills them.
    std::vector<int> effects;
    int              cheapest = what.front();
    for (int s : what) {
        effects.push_back(kStrains[s].effect);
        cheapest = kStrains[s].price < kStrains[cheapest].price ? s : cheapest;
    }
    for (const MixerDef &m : kMixers) {
        if (RegionOpen(kSupplies[m.supply].region)) {
            effects.push_back(m.effect);
        }
    }
    if (Get("orders") > 0 && Random(100) < 35) {
        o.effect = std::ranges::find(effects, c.wants) != effects.end() && Random(100) < 70 ? c.wants : effects[Random(static_cast<int>(effects.size()))];
        o.strain = cheapest;
    }
    // A customer served before pays better: 3% an order, up to 30%.
    const int loyal = std::min(30, 3 * Get(Key("served", o.customer)));
    // The better known the business, the choosier the customers: some want Premium, a few Heavenly.
    const int choosy = Random(100);
    o.grade = RankNow() >= 4 && choosy < 15 ? 3 : RankNow() >= 2 && choosy < 40 ? 2 : 1;
    const int markup = o.effect != kNone ? 220 : o.strain == c.likes ? 170 : 140;
    o.pay = o.count * kStrains[o.strain].price * (markup + loyal) / 100 * kGradePay[o.grade] / 100;
    o.due = Today() + 2 + Random(2); // two or three days
    SetOrder(slot, o);
}

// At the day's turn: customers kept waiting too long go elsewhere (fame lost), new orders fill the empty places.
// The number of new orders.
int Daily() {
    const int today = Today();
    if (Get("day") == today) {
        return 0;
    }
    Set("day", today);
    // the day's report: what came in since the last morning
    if (const int earned = Get("earned") - Get("earned.morning"), orders = Get("orders") - Get("orders.morning"); earned > 0) {
        Toast(LocalizeFormat(L("toast.report", "Yesterday's takings: %1 G from %2 orders, %3 harvests."),
                             {std::to_string(earned), std::to_string(orders), std::to_string(Get("harvests") - Get("harvests.morning"))}));
    }
    Set("earned.morning", Get("earned"));
    Set("orders.morning", Get("orders"));
    Set("harvests.morning", Get("harvests"));
    // The Green Genie's rank brings the finale: a stranger wants the rarest hybrid, Premium or better, and waits.
    for (int i = 0; i < kMostOrders && RankNow() + 1 == static_cast<int>(kRanks.size()) && Get("finale") == 0; i++) {
        if (OrderAt(i).customer < 0) {
            Order o;
            o.customer = kStranger;
            o.strain = kCustomers[kStranger].likes;
            o.count = 6;
            o.grade = 2;
            o.pay = 30000;
            o.due = kNoHurry;
            SetOrder(i, o);
            Set("finale", 1);
            Toast(L("toast.finale", "A hooded stranger waits by Sage: an order like no other."));
        }
    }
    int added = 0;
    for (int i = 0; i < kMostOrders; i++) {
        Order o = OrderAt(i);
        if (o.customer >= 0 && o.due == 0) {
            o.due = today + 2;
            SetOrder(i, o);
        } else if (o.customer >= 0 && today > o.due) {
            SetOrder(i, Order{});
            Add("fame", -std::min(Get("fame"), 5));
            Toast(LocalizeFormat(L("toast.gave_up", "%1 gave up waiting and went elsewhere."), {kCustomers[o.customer].name}));
        }
        if (i < OrderRoom() && OrderAt(i).customer < 0) {
            NewOrder(i);
            added += OrderAt(i).customer >= 0 ? 1 : 0;
        }
    }
    for (int c : Curious()) {
        if (Get(Key("heard", c)) == 0) {
            Set(Key("heard", c), 1);
            Toast(LocalizeFormat(L("toast.curious", "%1 has heard of you: offer a sample on the Orders page."), {kCustomers[c].name}));
        }
    }
    return added;
}

bool Deliver(int slot) {
    const Order o = OrderAt(slot);
    if (o.customer < 0 || Have(o) < o.count) {
        return false;
    }
    int want = o.count;
    for (const auto [s, g, m] : Takes(o)) {
        const int take = std::min(want, Stock(s, g, m));
        Add(StockKey(s, g, m), -take);
        want -= take;
    }
    quest::Game()->EarnMoney(o.pay);
    Add("earned", o.pay);
    Add("orders", 1);
    Add(Key("served", o.customer), 1);
    SetOrder(slot, Order{});
    Toast(LocalizeFormat(L("toast.paid", "%1 paid %2 Gilda"), {kCustomers[o.customer].name, std::to_string(o.pay)}));
    if (o.customer == kStranger) {
        Set("finale", 2);
        Toast(L("toast.lamp", "The stranger leaves a green lamp: every garden grows a fifth quicker. You are the Green Genie."));
        return true;
    }
    GainFame(5 + o.pay / 40);
    if (Get("orders") == 1) { // the first one brings the next at once
        NewOrder(slot);
    }
    return true;
}

// ---------------------------------------------------------------- the drying rack

// Schedule 1's drying racks: a bundle of pouches hung for a day comes down a grade better. The rack goes with Sage,
// so its hooks are the same in every town.
constexpr int kDryTicks = kTicksPerDay, kBundle = 5;

int Hooks() {
    return Level(kRack) == 0 ? 0 : Level(kRack) >= 2 ? 8 : 4;
}

struct Hung {
    int   strain = -1, grade = 0, count = 0;
    float dry = 0.0f; // 0 .. 1 dry
};

Hung HungAt(int hook) {
    Hung      h;
    const int s = Get(Key("rack.s", hook)) - 1;
    if (s < 0 || s >= kStrainCount) {
        return h;
    }
    h.strain = s;
    h.grade = std::clamp(Get(Key("rack.g", hook)) - 1, 0, 2);
    h.count = Get(Key("rack.n", hook));
    h.dry = std::clamp(static_cast<float>(Clock() - (Get(Key("rack.at", hook)) - 1)) / kDryTicks, 0.0f, 1.0f);
    return h;
}

// A bundle (up to five spare pouches of a strain and grade, unmixed, not Heavenly) hung on an empty hook.
bool Hang(int hook, int strain, int grade) {
    if (hook < 0 || hook >= Hooks() || HungAt(hook).strain >= 0 || grade < 0 || grade >= 3) {
        return false;
    }
    const int count = std::min(kBundle, Stock(strain, grade) - Reserved()[strain][grade][0]);
    if (count <= 0) {
        return false;
    }
    Add(StockKey(strain, grade), -count);
    Set(Key("rack.s", hook), strain + 1);
    Set(Key("rack.g", hook), grade + 1);
    Set(Key("rack.n", hook), count);
    Set(Key("rack.at", hook), Clock() + 1);
    return true;
}

// A bundle taken down: dry, a grade better; before that, as it was.
bool TakeDown(int hook) {
    const Hung h = HungAt(hook);
    if (h.strain < 0) {
        return false;
    }
    const bool dry = h.dry >= 1.0f;
    Add(StockKey(h.strain, dry ? h.grade + 1 : h.grade), h.count);
    for (const char *what : {"rack.s", "rack.g", "rack.n", "rack.at"}) {
        Set(Key(what, hook), 0);
    }
    Toast(dry ? LocalizeFormat(L("toast.dried", "Dried: %1 %2 x%3"), {kStrains[h.strain].name, kGrades[h.grade + 1], std::to_string(h.count)})
              : L("toast.not_dry", "Taken down before it dried: no better than it was."));
    return true;
}

int DryBundles() {
    int dry = 0;
    for (int i = 0; i < Hooks(); i++) {
        dry += HungAt(i).strain >= 0 && HungAt(i).dry >= 1.0f ? 1 : 0;
    }
    return dry;
}

// What can be hung: spare unmixed pouches, below Heavenly.
std::vector<std::pair<int, int>> HangRows() {
    std::vector<std::pair<int, int>> out;
    const Kept                       kept = Reserved();
    for (int s = 0; s < kStrainCount; s++) {
        for (int g = 2; g >= 0; g--) {
            if (Stock(s, g) - kept[s][g][0] > 0) {
                out.emplace_back(s, g);
            }
        }
    }
    return out;
}

// ---------------------------------------------------------------- effects

int EffectNow() {
    const int e = Get("effect");
    return e > kNone && e <= kDransWings && Get("effect.frames") > 0 ? e : kNone;
}

// A mixed pouch's second effect, kNone for none.
int Effect2() {
    const int e = Get("effect2");
    return EffectNow() != kNone && e > kNone && e <= kDransWings ? e : kNone;
}

bool Has(int effect) {
    return SaveData != nullptr && effect != kNone && (EffectNow() == effect || Effect2() == effect);
}

std::string EffectName(int effect) {
    return L(std::format("effect.{}", effect).c_str(), kEffectNames[effect]);
}

std::string EffectText(int effect) {
    return std::format("{}: {}", EffectName(effect), L(std::format("effect.text.{}", effect).c_str(), kEffectTexts[effect]));
}

// A pouch opened: its strain's effect, and a mixer's (the same one twice lasts half again as long).
void OpenPouch(int strain, int grade, int mix = 0) {
    Add(StockKey(strain, grade, mix), -1);
    const int first = kStrains[strain].effect, second = mix > 0 && mix < kMixes ? kMixers[mix - 1].effect : kNone;
    Set("effect", first);
    Set("effect2", second != first ? second : kNone);
    Set("effect.frames", kEffectFrames * (Level(kWorkshop) > 0 ? 2 : 1) * (second == first ? 3 : 2) / 2);
    Toast(EffectText(first));
    if (Effect2() != kNone) {
        Toast(EffectText(second));
    }
}

void EffectStep() {
    if (EffectNow() == kNone) {
        return;
    }
    Add("effect.frames", -1);
    if (Get("effect.frames") <= 0) {
        Set("effect", 0);
        Set("effect2", 0);
        Toast(L("toast.effect_over", "The cloud has blown over."));
    }
}

// Mixes one spare pouch (strain, grade, unmixed) with a mixer. False without either.
bool Mix(int strain, int grade, int mixer) {
    const int supply = kMixers[mixer].supply;
    if (Stock(strain, grade) <= 0 || Supplies(supply) <= 0) {
        return false;
    }
    Add(StockKey(strain, grade), -1);
    Add(Key("supply", supply), -1);
    Add(StockKey(strain, grade, mixer + 1), 1);
    Add("mixed", 1);
    return true;
}

// ---------------------------------------------------------------- Sage, the planters and plants in town

constexpr int kSageBlock = 53;   // texture blocks: 50-53 are only used inside houses (they load again after),
constexpr int kGardenBlock = 52; // villagers have 54-63, other mods 64-71

struct Model {
    CDataAlloc2<1> buffer{-1};
    CCharacter     chara;
    bool           loaded = false;
};

Model                g_sage, g_bed, g_soil, g_bud, g_can, g_sack, g_flask, g_rack, g_table, g_shed, g_sprinkler;
std::array<Model, 3> g_plants;         // sprout, young, ripe
bool                 g_models = false; // loaded for this town
bool                 g_was_inside = false;
float                g_ground[1 + kMostPlots]; // Sage's, then each planter's
bool                 g_ground_known = false;
bool                 g_arrived = false; // the arrival message is given for this town

void Load(Model &m, const char *path, int block, int quads) {
    m.loaded = false;
    SetDataBuffer(&m.buffer, quads);
    m.chara.Initialize();
    char info[] = "info.cfg";
    if (!LoadFile2(const_cast<char *>(path), read_buffer, nullptr, 0)) {
        std::fprintf(stderr, "green cloud: no %s\n", path);
        return;
    }
    m.chara.LoadPackData2(read_buffer, info, &m.buffer, block, &m.buffer, 0);
    if (m.chara.frame == nullptr) {
        std::fprintf(stderr, "green cloud: %s failed to load\n", path);
        return;
    }
    CFrameAttr attr;
    attr.clip_enable = false;
    attr.fog_enable = true;
    m.chara.frame->SetAttr(attr, 1, 4);
    m.loaded = true;
}

void LoadModels() {
    Load(g_sage, "greencloud/gcsage.chr", kSageBlock, 0x10000);
    g_sage.chara.SetMotion(0, 0);
    Load(g_bed, "greencloud/gcbed.chr", kGardenBlock, 0x2000);
    Load(g_plants[0], "greencloud/gcplant1.chr", kGardenBlock, 0x2000);
    Load(g_plants[1], "greencloud/gcplant2.chr", kGardenBlock, 0x2000);
    Load(g_plants[2], "greencloud/gcplant3.chr", kGardenBlock, 0x2000);
    Load(g_soil, "greencloud/gcsoil.chr", kGardenBlock, 0x2000);
    Load(g_bud, "greencloud/gcbud.chr", kGardenBlock, 0x2000);
    Load(g_can, "greencloud/gccan.chr", kGardenBlock, 0x2000);
    Load(g_sack, "greencloud/gcsack.chr", kGardenBlock, 0x2000);
    Load(g_flask, "greencloud/gcflask.chr", kGardenBlock, 0x2000);
    Load(g_rack, "greencloud/gcrack.chr", kGardenBlock, 0x2000);
    Load(g_table, "greencloud/gctable.chr", kGardenBlock, 0x2000);
    Load(g_shed, "greencloud/gcshed.chr", kGardenBlock, 0x2000);
    Load(g_sprinkler, "greencloud/gcsprinkler.chr", kGardenBlock, 0x2000);
    g_models = true;
}

// This town's site; KZ_GREEN_SITE="sage_x sage_z sage_yaw x z yaw top" tries another place.
Site SiteHere() {
    Site               s = kSites[RegionHere()];
    static const char *test = std::getenv("KZ_GREEN_SITE");
    if (test != nullptr) {
        std::sscanf(test, "%f %f %f %f %f %f %f", &s.sage_x, &s.sage_z, &s.sage_yaw, &s.x, &s.z, &s.yaw, &s.top);
    }
    return s;
}

void PlotPlace(const Site &s, int plot, float &x, float &z) {
    constexpr float kStep = 19.0f;
    const float     along = static_cast<float>(plot / 2) * kStep, back = static_cast<float>(plot % 2) * kStep;
    const float     a = s.yaw * 0.01745329f;
    x = s.x + along * std::cos(a) - back * std::sin(a);
    z = s.z - along * std::sin(a) - back * std::cos(a);
}

float GroundUnder(float x, float z, float top);

// Where the business's own things stand by Sage: the drying rack, the mixing table, the shed.
enum Prop {
    kPropRack,
    kPropTable,
    kPropShed,
    kProps
};

constexpr std::array<float, kProps> kPropRoom = {6.5f, 5.0f, 7.0f}; // how far round each it needs

struct Spot {
    float x = 0.0f, z = 0.0f, ground = 0.0f, yaw = 0.0f;
    bool  ok = false;
};

std::array<Spot, kProps> g_spots;

// Each the first spot round Sage, beside or behind him, on ground about as high as his and level over its room,
// clear of him, every planter there could be and the others. Found once a town, with the ground.
// shortcut: level ground is all it looks for (no walls, no house corners); seen only in Norune; a town where a
// prop stands wrong wants its own spots in kSites.
void FindSpots(const Site &s, float sage_ground) {
    constexpr std::array<float, 12> kTurns = {90.0f, -90.0f, 135.0f, -135.0f, 180.0f, 60.0f, -60.0f, 160.0f, -160.0f, 30.0f, -30.0f, 0.0f};
    for (int k = 0; k < kProps; k++) {
        Spot &spot = g_spots[k];
        spot = Spot{};
        for (const float level : {1.2f, 2.5f}) {
            for (const float far : {14.0f, 21.0f, 28.0f, 35.0f, 42.0f, 49.0f, 56.0f}) {
                for (const float turn : kTurns) {
                    if (spot.ok) {
                        break;
                    }
                    const float a = (s.sage_yaw + turn) * 0.01745329f, x = s.sage_x + far * std::sin(a), z = s.sage_z + far * std::cos(a);
                    const float room = kPropRoom[k], ground = GroundUnder(x, z, s.top);
                    bool        ok = ground != 0.0f && std::abs(ground - sage_ground) < level && std::hypot(x - s.sage_x, z - s.sage_z) > 5.0f + room;
                    for (const auto &[dx, dz] : {std::pair{room, room}, {-room, room}, {room, -room}, {-room, -room}}) {
                        ok = ok && std::abs(GroundUnder(x + dx * 0.8f, z + dz * 0.8f, s.top) - ground) < level;
                    }
                    for (int i = 0; i < kMostPlots && ok; i++) {
                        float px, pz;
                        PlotPlace(s, i, px, pz);
                        ok = std::hypot(x - px, z - pz) > 8.0f + room;
                    }
                    for (int j = 0; j < k && ok; j++) {
                        ok = !g_spots[j].ok || std::hypot(x - g_spots[j].x, z - g_spots[j].z) > kPropRoom[j] + room + 1.0f;
                    }
                    if (ok) {
                        spot = {x, z, ground, std::atan2(s.sage_x - x, s.sage_z - z), true};
                    }
                }
            }
        }
        std::fprintf(stderr, "green cloud: prop %d %s at %.0f %.0f\n", k, spot.ok ? "stands" : "has no room", spot.x, spot.z);
    }
}

// Whether a prop stands here now: the rack once bought, the table from Sage's first words, the shed once bought.
bool Standing(int prop) {
    return g_spots[prop].ok && Get("intro") != 0 && (prop == kPropRack ? Level(kRack) > 0 : prop == kPropShed ? Level(kShed) > 0 : true);
}

// The ground's collision under (x, z), the highest below top; 0 where there is none.
float GroundUnder(float x, float z, float top) {
    static std::vector<CCPoly> polys(1200);
    CBoxVu0                    box;
    box.min[0] = x - 1.0f, box.min[1] = top - 400.0f, box.min[2] = z - 1.0f, box.min[3] = 1.0f;
    box.max[0] = x + 1.0f, box.max[1] = top, box.max[2] = z + 1.0f, box.max[3] = 1.0f;
    const int count = std::min(pEditGround->PickUpPoly(polys.data(), box, 0), static_cast<int>(polys.size()));
    float     best = -1e9f;
    for (int i = 0; i < count; i++) {
        const float *a = polys[i].vertex[0], *b = polys[i].vertex[1], *c = polys[i].vertex[2];
        const float  d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]);
        if (std::abs(d) < 1e-6f) {
            continue; // a wall
        }
        const float u = ((b[2] - c[2]) * (x - c[0]) + (c[0] - b[0]) * (z - c[2])) / d;
        const float v = ((c[2] - a[2]) * (x - c[0]) + (a[0] - c[0]) * (z - c[2])) / d;
        const float h = u * a[1] + v * b[1] + (1.0f - u - v) * c[1];
        if (u >= -0.001f && v >= -0.001f && u + v <= 1.001f && h <= top) {
            best = std::max(best, h);
        }
    }
    return best > -1e8f ? best : 0.0f;
}

// Sage comes once Norune starts to fill: three parts of any kind stand there.
bool Started() {
    if (Get("intro") != 0) {
        return true;
    }
    int parts = 0;
    for (int i = 0; i < 24; i++) {
        parts += quest::Game()->PartPlaced(0, i);
    }
    return parts >= 3;
}

bool GeoramaMode() {
    return GameMode == ED_MODE_GEORAMA || GameMode == ED_MODE_GEORAMA_MENU_INIT || GameMode == ED_MODE_GEORAMA_MENU ||
           GameMode == ED_MODE_RETURN_MENU_GEORAMA;
}

bool Showing() {
    return Chara != nullptr && RegionHere() >= 0 && EdInteriorFlag == 0 && Started();
}

// ---------------------------------------------------------------- the ledger

enum Tab {
    kGarden,
    kStock,
    kMix,
    kOrders,
    kShop,
    kStrainsTab,
    kBusiness,
    kTabs
};

bool                     g_open = false;
bool                     g_by_sage = false; // opened by talking to Sage (a planter opens the garden page)
int                      g_tab = kGarden;
std::array<int, kTabs>   g_sel{};
int                      g_planting = -1; // the planter a seed is being picked for
int                      g_pick = 0;
int                      g_mixer = 0; // the mixer chosen on the mix page, of those there are
int                      g_frame = 0;
std::vector<std::string> g_talk; // what Sage is saying, a page at a time

// The planter being tended by hand (its panel), and what is in hand.
int   g_panel = -1;
int   g_panel_sel = 0;
int   g_hold = 0;           // frames Cross has been held on a pour
int   g_pour_moist = -1;    // the soil's moisture while watering, -1 when not
float g_fill = 0.0f;        // soil poured into the empty frame, 0 .. 1
int   g_snip_frames = 0;    // the green flecks of the last bud snipped, and which bud it was
int   g_snip_bud = 0;
int   g_test_hold = 0, g_test_hold_at = 0; // the "hold" test command: Cross held this many frames from this frame

// A ripe plant's buds, where gcplant3 grows them (x, y, z in its space, and a size); the first are cut first.
constexpr std::array<std::array<float, 4>, 7> kBudSpots = { // (tools/make_models.py prints its branch tips)
    {{0.0f, 13.1f, 0.0f, 1.2f},
     {0.86f, 11.1f, 0.4f, 0.75f},
     {-0.77f, 11.1f, -0.38f, 0.75f},
     {0.59f, 9.67f, -0.81f, 0.7f},
     {-0.51f, 9.67f, 0.84f, 0.7f},
     {1.06f, 8.23f, 0.4f, 0.65f},
     {-0.95f, 8.23f, -0.43f, 0.65f}}
};

std::vector<int> Owned(const char *what) {
    std::vector<int> out;
    for (int s = 0; s < kStrainCount; s++) {
        if (Get(Key(what, s)) > 0) {
            out.push_back(s);
        }
    }
    return out;
}

// The shop's rows: this town's seeds (a strain), then the supplies (100 + a supply).
std::vector<int> ShopRows() {
    std::vector<int> out;
    for (int s = 0; s < kStrainCount; s++) {
        if (kStrains[s].seed > 0 && kStrains[s].region == RegionHere()) {
            out.push_back(s);
        }
    }
    for (int i = 0; i < kSupplyCount; i++) {
        if (RegionOpen(kSupplies[i].region)) {
            out.push_back(100 + i);
        }
    }
    return out;
}

// The pouches page's rows: what is in stock, unmixed ones only for the mix page.
std::vector<Pouch> StockRows(bool unmixed = false) {
    std::vector<Pouch> out;
    for (int s = 0; s < kStrainCount; s++) {
        for (int g = 3; g >= 0; g--) {
            for (int m = 0; m < (unmixed ? 1 : kMixes); m++) {
                if (Stock(s, g, m) > 0) {
                    out.push_back({s, g, m});
                }
            }
        }
    }
    return out;
}

// The mixers there are (a mixer's place in kMixers).
std::vector<int> MixersHeld() {
    std::vector<int> out;
    for (int i = 0; i < static_cast<int>(kMixers.size()); i++) {
        if (Supplies(kMixers[i].supply) > 0) {
            out.push_back(i);
        }
    }
    return out;
}

std::vector<int> OpenOrders() {
    std::vector<int> out;
    for (int i = 0; i < kMostOrders; i++) {
        if (OrderAt(i).customer >= 0) {
            out.push_back(i);
        }
    }
    return out;
}

int Rows(int tab) {
    switch (tab) {
        case kGarden:
            return Plots();
        case kStock:
            return static_cast<int>(StockRows().size());
        case kMix:
            return static_cast<int>(StockRows(true).size());
        case kOrders:
            return static_cast<int>(OpenOrders().size() + Curious().size());
        case kShop:
            return static_cast<int>(ShopRows().size());
        case kStrainsTab:
            return kStrainCount;
        default:
            return kPropertyCount;
    }
}

// What to do next, until the first order is filled.
std::string Hint() {
    if (Get("orders") > 0) {
        return {};
    }
    const int region = RegionHere();
    bool      planted = false, ripe = false, dry = false, bare = false, empty = false;
    for (int i = 0; i < Plots(); i++) {
        const Plot p = PlotAt(region, i);
        planted = planted || p.strain >= 0;
        ripe = ripe || p.Ripe();
        dry = dry || p.Thirsty();
        bare = bare || (p.soil >= 0 && p.strain < 0);
        empty = empty || p.soil < 0;
    }
    for (int slot : OpenOrders()) {
        if (Have(OrderAt(slot)) >= OrderAt(slot).count) {
            return L("hint.deliver", "You can fill an order: Orders page.");
        }
    }
    return ripe      ? L("hint.harvest", "A plant is ripe: snip its buds at the planter.")
           : dry     ? L("hint.water", "A plant is thirsty: hold Cross at its planter to water, and stop in the green.")
           : bare    ? L("hint.sow", "Sow a seed in the fresh soil.")
           : planted ? L("hint.wait", "Plants grow while their soil is damp, in dungeons too.")
           : empty   ? L("hint.soil", "Fill a planter with soil: Cross at it.")
                     : L("hint.plant", "Sow your seeds in the planters.");
}

void Text(const std::string &text, int x, int y, u32 colour = ui::ColorWhite, float scale = 0.68f, int alpha = 0x80) {
    ui::Label(text, colour, ui::Alignment::Left, true, scale).Draw(x, y, alpha);
}

// The game's dark window, drawn as high as asked (DrawDark makes what is over 44 of it 22/16 as high).
void Window(int x, int y, int w, int h, int alpha) {
    ui::TrackerWindow::DrawDark(x, y, w, h <= 44 ? h : 44 + (h - 44) * 8 / 11, alpha);
}

constexpr int kX = 44, kY = 34, kTop = kY + 58, kRow = 24;

std::string PlotState(const Plot &p) {
    return p.soil < 0     ? L("plot.empty", "Empty frame")
           : p.strain < 0 ? LocalizeFormat(L("plot.soil", "%1, ready to sow"), {kSupplies[p.soil].name})
           : p.Ripe()     ? LocalizeFormat(L("plot.ripe", "%1  %2, %3 buds, ripe!"), {kStrains[p.strain].name, kGrades[p.Grade()], std::to_string(p.Buds() - p.cut)})
                          : std::format("{}  {}%{}", kStrains[p.strain].name, static_cast<int>(p.grown * 100.0f),
                                        p.Thirsty() ? "  " + L("plot.thirsty", "thirsty") : "");
}

// Row i of a page, drawn on line `line` (-1: line i; a page longer than 9 rows scrolls).
void Row(int tab, int i, const std::string &left, const std::string &right, bool dim = false, int line = -1) {
    const bool on = g_sel[tab] == i && g_planting < 0;
    const int  y = kTop + (line >= 0 ? line : i) * kRow;
    Text(left, kX + 8, y, on ? ui::ColorYellow : ui::ColorWhite, 0.68f, dim && !on ? 0x50 : 0x80);
    ui::Label(right, on ? ui::ColorYellow : ui::ColorWhite, ui::Alignment::Right, true, 0.68f).Draw(kX + 546, y, dim && !on ? 0x50 : 0x80);
}

void Note(const std::string &text, int line = 0) {
    Text(text, kX + 8, kY + 288 + line * 20, ui::ColorWhite, 0.62f, 0x78);
}

void DrawStrain(int s) {
    const Strain &d = kStrains[s];
    Note(LocalizeFormat(L("strain.about", "From %1.  Ripens in %2 days.  Worth %3 G at home."),
                        {kRegionNames[d.region], std::format("{:.1f}", d.days * (Level(kGreenhouse) > 0 ? 0.67f : 1.0f)), std::to_string(d.price)}));
    Note(std::format("{}:  {}", L(std::format("effect.{}", static_cast<int>(d.effect)).c_str(), kEffectNames[d.effect]),
                     L(std::format("effect.text.{}", static_cast<int>(d.effect)).c_str(), kEffectTexts[d.effect])),
         1);
}

void DrawTalk() {
    Window(60, 300, 520, 112, 0xD0);
    Text(L("sage", "Sage"), 78, 310, ui::ColorGold, 0.8f);
    ui::Label(g_talk.front(), ui::ColorWhite, ui::Alignment::Left, true, 0.7f).DrawWrapped(78, 336, 484, 20);
    ui::Label("{cross}", ui::ColorWhite, ui::Alignment::Right, true, 0.66f).Draw(566, 386, 0x80);
}

void DrawLedger() {
    const int region = RegionHere();
    Window(kX - 14, kY - 18, 580, 430, 0xD0);
    Text(L("title", "GREEN LEDGER"), kX, kY, ui::ColorGold, 0.9f);
    ui::Label(LocalizeFormat(L("header", "%1   %2 G"), {kRanks[RankNow()].name, std::to_string(quest::Game()->Money())}), ui::ColorWhite,
              ui::Alignment::Right, true, 0.66f)
        .Draw(kX + 552, kY + 4, 0x80);
    const std::array<std::string, kTabs> tabs = {L("tab.garden", "Garden"), L("tab.stock", "Pouches"), L("tab.mix", "Mix"), L("tab.orders", "Orders"),
                                                 L("tab.shop", "Shop"), L("tab.strains", "Strains"), L("tab.business", "Business")};
    Text("{left}", kX + 2, kY + 28, ui::ColorWhite, 0.6f, 0x70);
    for (int i = 0; i < kTabs; i++) {
        Text(tabs[i], kX + 34 + i * 73, kY + 28, i == g_tab ? ui::ColorYellow : ui::ColorWhite, 0.6f, i == g_tab ? 0x80 : 0x50);
    }
    Text("{right}", kX + 540, kY + 28, ui::ColorWhite, 0.6f, 0x70);

    std::string controls = L("controls", "{up} {down} Select   {left} {right} Page   {circle} Close");
    const int   sel = g_sel[g_tab];
    if (g_planting >= 0) {
        const std::vector<int> seeds = Owned("seed");
        for (int i = 0; i < static_cast<int>(seeds.size()); i++) { // (16 strains at most: two columns)
            const int s = seeds[i];
            Text(std::format("{} x{}", kStrains[s].name, Get(Key("seed", s))), kX + 8 + i / 10 * 270, kTop + i % 10 * kRow,
                 i == g_pick ? ui::ColorYellow : ui::ColorWhite);
        }
        if (g_pick < static_cast<int>(seeds.size())) {
            DrawStrain(seeds[g_pick]);
        }
        controls = L("controls.plant", "{up} {down} Select   {cross} Plant   {circle} Back");
    } else if (g_tab == kGarden) {
        for (int i = 0; i < Plots(); i++) {
            Row(kGarden, i, LocalizeFormat(L("plot.name", "%1 planter %2"), {kRegionNames[region], std::to_string(i + 1)}), PlotState(PlotAt(region, i)));
        }
        const Plot p = PlotAt(region, std::clamp(sel, 0, Plots() - 1));
        if (p.strain >= 0) {
            DrawStrain(p.strain);
        }
        std::string elsewhere;
        for (int r = 0; r < kShaft; r++) {
            int ripe, thirsty;
            Count(r, ripe, thirsty);
            if (r != region && ripe + thirsty > 0) {
                elsewhere += std::format("{}{}: {}", elsewhere.empty() ? "" : ",  ", kRegionNames[r],
                                         ripe > 0 ? LocalizeFormat(L("garden.ripe", "%1 ripe"), {std::to_string(ripe)})
                                                  : LocalizeFormat(L("garden.thirsty", "%1 thirsty"), {std::to_string(thirsty)}));
            }
        }
        if (!elsewhere.empty()) {
            Note(LocalizeFormat(L("garden.elsewhere", "Other gardens:  %1"), {elsewhere}), 2);
        }
        controls = L("controls.garden", "{square} Tend all, quickly   {left} {right} Page   {circle} Close");
    } else if (g_tab == kStock) {
        const auto stock = StockRows();
        const auto kept = Reserved();
        for (int i = 0; i < std::min(9, static_cast<int>(stock.size())); i++) {
            const auto [s, g, m] = stock[std::max(0, sel - 8) + i];
            const int  y = kTop + i * kRow;
            const u32  colour = std::max(0, sel - 8) + i == sel ? ui::ColorYellow : ui::ColorWhite;
            Text(std::format("{}  {} x{}", MixName(s, m), kGrades[g], Stock(s, g, m)), kX + 8, y, colour);
            ui::Label(std::format("{} G", Price(s, region, g, m)), colour, ui::Alignment::Right, true, 0.68f).Draw(kX + 546, y, 0x80);
        }
        if (sel < static_cast<int>(stock.size())) {
            const auto [s, g, m] = stock[sel];
            DrawStrain(s);
            if (const int promised = kept[s][g][m]; promised > 0) {
                Note(LocalizeFormat(L("stock.promised", "%1 of these are wanted by orders: Sell spare keeps them."), {std::to_string(promised)}), 2);
            } else if (m > 0) {
                Note(LocalizeFormat(L("stock.mixed", "Mixed with %1: also %2."), {kSupplies[kMixers[m - 1].supply].name, EffectText(kMixers[m - 1].effect)}), 2);
            }
        } else {
            Note(L("stock.none", "No pouches yet: snip the buds of ripe plants."));
        }
        controls = L("controls.stock", "{cross} Sell one   {square} Sell spare   {triangle} Open one   {circle} Close");
    } else if (g_tab == kMix) {
        const std::vector<int> held = MixersHeld();
        const auto             rows = StockRows(true);
        const int              mixer = held.empty() ? -1 : held[g_mixer % held.size()];
        Text(mixer < 0 ? L("mix.no_mixer", "No mixers: Sage's shop sells them.")
                       : LocalizeFormat(L("mix.with", "Mixing in:  %1  x%2"), {kSupplies[kMixers[mixer].supply].name, std::to_string(Supplies(kMixers[mixer].supply))}),
             kX + 8, kTop, ui::ColorGold, 0.68f);
        const int first = std::max(0, sel - 7);
        for (int i = first; i < std::min(first + 8, static_cast<int>(rows.size())); i++) {
            const auto [s, g, m] = rows[i];
            Row(kMix, i, std::format("{}  {} x{}", kStrains[s].name, kGrades[g], Stock(s, g)),
                mixer < 0 ? std::format("{} G", Price(s, region, g)) : std::format("{} G  >  {} G", Price(s, region, g), Price(s, region, g, mixer + 1)), mixer < 0,
                1 + i - first);
        }
        if (mixer >= 0 && sel < static_cast<int>(rows.size())) {
            const int s = rows[sel].strain;
            Note(LocalizeFormat(L("mix.makes", "Makes: %1"), {MixName(s, mixer + 1)}));
            Note(std::format("{}  +  {}", EffectText(kStrains[s].effect), EffectName(kMixers[mixer].effect)), 1);
        } else if (rows.empty()) {
            Note(L("mix.no_pouches", "Nothing to mix: snip some buds first."));
        }
        Note(L("mix.about", "A mixed pouch sells for more, and opening it gives both effects."), 2);
        controls = L("controls.mix", "{cross} Mix one   {triangle} Mix all   {square} Mixer   {circle} Close");
    } else if (g_tab == kOrders) {
        const std::vector<int> orders = OpenOrders(), curious = Curious();
        const int              count = static_cast<int>(orders.size() + curious.size()), first = std::max(0, sel - 8);
        for (int i = first; i < std::min(first + 9, count); i++) {
            if (i >= static_cast<int>(orders.size())) {
                const int c = curious[i - orders.size()];
                Row(kOrders, i, LocalizeFormat(L("order.curious", "%1:  would try a sample"), {kCustomers[c].name}), L("order.free", "free"), false, i - first);
                continue;
            }
            const Order o = OrderAt(orders[i]);
            const int   have = Have(o);
            const int   days = o.due - Today() + 1; // (today counts)
            const auto  due = o.due == 0      ? std::string()
                              : o.due == kNoHurry ? L("order.no_hurry", "waits")
                              : days <= 1         ? L("order.today", "today")
                                                  : LocalizeFormat(L("order.days", "%1 days"), {std::to_string(days)});
            const auto  what = o.effect != kNone ? LocalizeFormat(L("order.any", "anything %1"), {EffectName(o.effect)}) : std::string(kStrains[o.strain].name);
            Row(kOrders, i, std::format("{}:  {} x{}{}", kCustomers[o.customer].name, what, o.count, o.grade >= 2 ? std::format("  {}+", kGrades[o.grade]) : ""),
                std::format("{} G   {}/{}   {}", o.pay, have, o.count, due), have < o.count, i - first);
        }
        const int customer = sel < static_cast<int>(orders.size()) ? OrderAt(orders[sel]).customer : sel < count ? curious[sel - orders.size()] : -1;
        if (customer >= 0) {
            const Customer &c = kCustomers[customer];
            const int       served = Get(Key("served", customer));
            Note(LocalizeFormat(L("order.customer2", "Likes %1 and %2.  Served %3 times%4."),
                                {Known(c.likes) ? kStrains[c.likes].name : "???", EffectName(c.wants), std::to_string(served),
                                 served >= 3 ? LocalizeFormat(L("order.regular", ": a regular, pays %1% more"), {std::to_string(std::min(30, 3 * served))}) : ""}));
        }
        if (sel < static_cast<int>(orders.size())) {
            const Order o = OrderAt(orders[sel]);
            Note(o.due == kNoHurry                     ? L("order.stranger", "Bred where Dark Genie OG and Lunar Kush ripen side by side. He will wait.")
                 : o.due != 0 && o.due - Today() <= 0 ? L("order.last_day", "Today is the last day. Kept waiting, a customer goes elsewhere and word gets round.")
                 : o.due == 0                         ? L("order.due_soon", "A date comes with the next morning's orders.")
                                                      : LocalizeFormat(L("order.due", "Wants it within %1 days."), {std::to_string(o.due - Today() + 1)}),
                 1);
            if (o.effect != kNone) {
                Note(L("order.any_note", "Any pouch with it will do, mixed ones too."), 2);
            }
        } else if (customer >= 0) {
            Pouch p;
            Note(SampleFor(customer, p) ? LocalizeFormat(L("order.sample", "{cross} gives them: %1  %2"), {MixName(p.strain, p.mix), kGrades[p.grade]})
                                        : L("order.no_sample", "No spare pouch to give."),
                 1);
            Note(L("order.sample_note", "What they like wins them for sure; anything else, maybe."), 2);
        } else {
            Note(L("orders.none", "No orders today. New ones come each morning."));
        }
        controls = sel >= static_cast<int>(orders.size()) && sel < count ? L("controls.sample", "{cross} Give a sample   {left} {right} Page   {circle} Close")
                                                                        : L("controls.orders", "{cross} Deliver   {square} Turn down   {left} {right} Page   {circle} Close");
    } else if (g_tab == kShop) {
        const std::vector<int> rows = ShopRows();
        const int              first = std::max(0, sel - 8);
        for (int i = first; i < std::min(first + 9, static_cast<int>(rows.size())); i++) {
            const int  row = rows[i];
            const bool supply = row >= 100;
            const int  price = supply ? kSupplies[row - 100].price : kStrains[row].seed;
            Row(kShop, i,
                std::format("{}{}  ({} {})", supply ? kSupplies[row - 100].name : kStrains[row].name, supply ? "" : " " + L("shop.seed", "seed"),
                            L("shop.have", "you have"), supply ? Supplies(row - 100) : Get(Key("seed", row))),
                std::format("{} G", price), quest::Game()->Money() < price, i - first);
        }
        if (sel < static_cast<int>(rows.size()) && rows[sel] >= 100) {
            Note(kSupplies[rows[sel] - 100].text);
        } else if (sel < static_cast<int>(rows.size())) {
            DrawStrain(rows[sel]);
        }
        Note(L("shop.rare", "Rarer seeds are only found in the dungeons, on fallen monsters."), 2);
        controls = L("controls.shop", "{cross} Buy one   {left} {right} Page   {circle} Close");
    } else if (g_tab == kStrainsTab) {
        for (int i = 0; i < kStrainCount; i++) {
            const bool known = Known(i);
            Text(known ? kStrains[i].name : "???", kX + 8 + i / 8 * 184, kTop + i % 8 * kRow, i == sel ? ui::ColorYellow : ui::ColorWhite, 0.64f,
                 known || i == sel ? 0x80 : 0x50);
        }
        Text(LocalizeFormat(L("strains.found", "Found %1 of %2"), {std::to_string(Owned("known").size()), std::to_string(kStrainCount)}), kX + 8,
             kTop + 8 * kRow + 6, ui::ColorGold, 0.66f);
        if (Known(sel)) {
            DrawStrain(sel);
            Note(LocalizeFormat(L("strain.grown", "Pouches grown: %1"), {std::to_string(Get(Key("grown", sel)))}), 2);
        } else {
            constexpr std::array<const char *, 7> kDungeons = {"the Divine Beast Cave", "Wise Owl Forest", "the Shipwreck", "the Sun & Moon Temple",
                                                               "the Moon Sea", "the Gallery of Time", "the Demon Shaft"};
            const Strain                         &s = kStrains[sel];
            Note(s.seed > 0                 ? LocalizeFormat(L("strain.sold", "Sage sells its seeds in %1."), {kRegionNames[s.region]})
                 : s.dungeon == kFishing    ? L("strain.fishing", "Now and then it tangles on a fishing line.")
                 : s.dungeon == kBackFloors ? L("strain.back_floors", "Found on the Back Floors, of any dungeon.")
                 : s.dungeon == kCrossed    ? [&] {
                       const auto c = std::ranges::find(kCrosses, sel, &Cross::child);
                       return LocalizeFormat(L("strain.bred", "Bred where %1 and %2 ripen side by side."),
                                             {Known(c->a) ? kStrains[c->a].name : "???", Known(c->b) ? kStrains[c->b].name : "???"});
                   }()
                                            : LocalizeFormat(L("strain.found", "Found in %1, floor %2 or deeper."), {kDungeons[s.dungeon], std::to_string(s.floor)}));
            if (s.dungeon < kFishing) {
                Note(L("strain.boss", "Its dungeon's boss guards a pouch of its seeds."), 1);
            }
        }
    } else {
        for (int i = 0; i < kPropertyCount; i++) {
            const PropertyDef &p = kProperties[i];
            const int          level = Level(i);
            const bool         full = level >= 2 || p.price[level] == 0;
            const bool         locked = !RegionOpen(p.region) || RankNow() < p.rank;
            Row(kBusiness, i, p.name + std::string(level > 0 && p.price[1] > 0 ? std::format("  {}/2", level) : ""),
                full ? L("property.owned", "Yours") : locked ? L("property.locked", "Not yet")
                                                             : std::format("{} G", p.price[level]),
                locked && !full);
        }
        const PropertyDef &p = kProperties[std::clamp(sel, 0, kPropertyCount - 1)];
        Note(p.text);
        if (Level(std::clamp(sel, 0, kPropertyCount - 1)) == 0 && (!RegionOpen(p.region) || RankNow() < p.rank)) {
            Note(LocalizeFormat(L("property.needs", "Needs: %1 reached, rank %2."), {kRegionNames[p.region], kRanks[p.rank].name}), 1);
        }
        const int rank = RankNow();
        Note(rank + 1 < static_cast<int>(kRanks.size())
                 ? LocalizeFormat(L("business.fame2", "Fame %1 of %2 for %3.   Orders filled %4, earned %5 G."),
                                  {std::to_string(Get("fame")), std::to_string(kRanks[rank + 1].fame), kRanks[rank + 1].name, std::to_string(Get("orders")),
                                   std::to_string(Get("earned"))})
                 : LocalizeFormat(L("business.top2", "Fame %1: none stands higher.   Orders filled %2, earned %3 G."),
                                  {std::to_string(Get("fame")), std::to_string(Get("orders")), std::to_string(Get("earned"))}),
             2);
        controls = L("controls.business", "{cross} Buy   {left} {right} Page   {circle} Close");
    }
    const std::string line = !g_toasts.empty() ? g_toasts.front() : g_planting < 0 ? Hint()
                                                                                   : "";
    if (!line.empty()) {
        Text(line, kX + 8, kY + 352, ui::ColorGold, 0.66f);
    }
    ui::Label(controls, ui::ColorWhite, ui::Alignment::Center, true, 0.62f).Draw(320, kY + 377, 0x80);
}

// Opens the seed list for a planter, on what grew there last. False when there are no seeds.
bool PickSeed(int region, int plot) {
    const std::vector<int> seeds = Owned("seed");
    if (seeds.empty()) {
        Toast(L("toast.no_seeds", "No seeds. Sage sells some."));
        return false;
    }
    g_open = true;
    g_by_sage = false;
    g_tab = kGarden;
    g_sel[kGarden] = plot;
    g_planting = plot;
    const auto last = std::ranges::find(seeds, LastPlanted(region, plot));
    g_pick = last != seeds.end() ? static_cast<int>(last - seeds.begin()) : std::clamp(g_pick, 0, static_cast<int>(seeds.size()) - 1);
    return true;
}

// Square on the garden page: the quick, careless way. Every growing plant soaked (no "just right"), the ripe ones
// cut, and what grew in each planter sown again while its soil and the seeds last.
bool TendAll(int region) {
    bool done = false;
    for (int i = 0; i < Plots(); i++) {
        const Plot p = PlotAt(region, i);
        if (p.Growing() && CanWater(p)) {
            Watered(region, i, kFull);
            done = true;
        }
        done = (p.Ripe() && Harvest(region, i)) || done;
        if (const int last = LastPlanted(region, i); last >= 0 && Plant(region, i, last)) {
            Watered(region, i, kFull);
            done = true;
        }
    }
    return done;
}

void Sell(int strain, int grade, int mix, int count) {
    const int pay = count * Price(strain, RegionHere(), grade, mix);
    Add(StockKey(strain, grade, mix), -count);
    quest::Game()->EarnMoney(pay);
    Add("earned", pay);
    Toast(LocalizeFormat(L("toast.sold", "Sold for %1 Gilda"), {std::to_string(pay)}));
}

bool Buy(int property) {
    const PropertyDef &p = kProperties[property];
    const int          level = Level(property);
    if (level >= 2 || p.price[level] == 0 || !RegionOpen(p.region) || RankNow() < p.rank || !quest::Game()->SpendMoney(p.price[level])) {
        return false;
    }
    Set(Key("own", property), level + 1);
    g_ground_known = false; // new planters
    Toast(LocalizeFormat(L("toast.bought", "Yours now: %1"), {p.name}));
    return true;
}

// The ledger's buttons, one frame.
void LedgerInput() {
    const int region = RegionHere();
    if (!g_talk.empty()) {
        if (GamePad.Down(PAD_CROSS | PAD_CIRCLE) != 0) {
            g_talk.erase(g_talk.begin());
            ComMenuSePlay(MENU_SOUND_CURSOR);
        }
        return;
    }
    const bool up = GamePad.Down(PAD_UP) != 0, down = GamePad.Down(PAD_DOWN) != 0;
    if (g_planting >= 0) {
        const std::vector<int> seeds = Owned("seed");
        const int              count = static_cast<int>(seeds.size());
        if (GamePad.Down(PAD_CIRCLE) != 0 || count == 0) {
            g_planting = -1;
            g_open = g_by_sage; // from the planter itself: straight back to the garden
            ComMenuSePlay(MENU_SOUND_REFUSE);
        } else if (up || down) {
            g_pick = (g_pick + (up ? count - 1 : 1)) % count;
            ComMenuSePlay(MENU_SOUND_CURSOR);
        } else if (GamePad.Down(PAD_CROSS) != 0) {
            Plant(region, g_planting, seeds[std::clamp(g_pick, 0, count - 1)]);
            g_planting = -1;
            g_panel_sel = 0; // (the planter's panel: water it next)
            g_open = g_by_sage;
            ComMenuSePlay(MENU_SOUND_CONFIRM);
        }
        return;
    }
    int      &sel = g_sel[g_tab];
    const int rows = Rows(g_tab);
    sel = std::clamp(sel, 0, std::max(0, rows - 1));
    const bool cross = GamePad.Down(PAD_CROSS) != 0, square = GamePad.Down(PAD_SQUARE) != 0;
    if (GamePad.Down(PAD_CIRCLE) != 0) {
        g_open = false;
        ComMenuSePlay(MENU_SOUND_REFUSE);
    } else if (GamePad.Down(PAD_LEFT | PAD_RIGHT) != 0) {
        g_tab = (g_tab + (GamePad.Down(PAD_LEFT) != 0 ? kTabs - 1 : 1)) % kTabs;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    } else if ((up || down) && rows > 0) {
        sel = (sel + (up ? rows - 1 : 1)) % rows;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    } else if (rows > 0 && (cross || square || GamePad.Down(PAD_TRIANGLE) != 0)) {
        bool done = false;
        if (g_tab == kGarden && cross) {
            Toast(L("toast.go_tend", "Tend a planter at the planter itself: Cross by it."));
        } else if (g_tab == kGarden && square) {
            done = TendAll(region);
        } else if (g_tab == kStock) {
            const auto [s, g, m] = StockRows()[sel];
            const int spare = Stock(s, g, m) - Reserved()[s][g][m];
            if (square && spare <= 0) {
                Toast(L("toast.promised", "These are all promised to orders."));
            } else if (cross || square) {
                Sell(s, g, m, cross ? 1 : spare);
                done = true;
            } else {
                OpenPouch(s, g, m);
                done = true;
            }
        } else if (g_tab == kMix) {
            const std::vector<int> held = MixersHeld();
            const auto [s, g, m] = StockRows(true)[sel];
            const int spare = Stock(s, g) - Reserved()[s][g][0];
            if (held.empty()) {
                Toast(L("toast.no_mixer", "No mixers. Sage's shop sells them."));
            } else if (square) {
                g_mixer = (g_mixer + 1) % static_cast<int>(held.size());
                done = true;
            } else if (spare <= 0) {
                Toast(L("toast.promised", "These are all promised to orders."));
            } else {
                const int mixer = held[g_mixer % held.size()];
                int       made = 0;
                while (made < (cross ? 1 : spare) && Mix(s, g, mixer)) {
                    made++;
                }
                Toast(LocalizeFormat(L("toast.mixed", "Mixed: %1 x%2"), {MixName(s, mixer + 1), std::to_string(made)}));
                done = made > 0;
            }
        } else if (g_tab == kOrders && sel >= static_cast<int>(OpenOrders().size())) {
            done = cross && GiveSample(Curious()[sel - OpenOrders().size()]);
        } else if (g_tab == kOrders && cross) {
            done = Deliver(OpenOrders()[sel]);
        } else if (g_tab == kOrders && square) { // (the stranger's order can't be turned down: it would never come back)
            done = OrderAt(OpenOrders()[sel]).customer != kStranger;
            if (done) {
                SetOrder(OpenOrders()[sel], Order{});
            }
        } else if (g_tab == kShop && cross) {
            const int row = ShopRows()[sel];
            if (row >= 100 && quest::Game()->SpendMoney(kSupplies[row - 100].price)) {
                Add(Key("supply", row - 100), 1);
                done = true;
            } else if (row < 100 && quest::Game()->SpendMoney(kStrains[row].seed)) {
                Add(Key("seed", row), 1);
                Learn(row);
                done = true;
            }
        } else if (g_tab == kBusiness && cross) {
            done = Buy(sel);
        }
        ComMenuSePlay(done ? MENU_SOUND_CONFIRM : MENU_SOUND_REFUSE);
    }
}

void MeetSage() {
    g_open = g_by_sage = true;
    g_planting = -1;
    const int region = RegionHere();
    if (Get("intro") == 0) {
        Set("intro", 1);
        Add(Key("seed", 0), 3);
        Add(Key("supply", kGardenSoil), 4);
        Set("soilgift", 1);
        Learn(0);
        g_tab = kGarden;
        Set("day", 0);
        Daily();
        g_talk = {L("intro.1", "Easy there, friend. They call me Sage. I walk the length of Terra trading in rare herbs."),
                  L("intro.2", "A village coming back to life needs a grower. These planters are yours, and so are three seeds of Norune Green."),
                  L("intro.3", "Fill a planter with soil, sow, and water it: not too little, not too much. Here are four bags of soil to start."),
                  L("intro.3b", "Keep the soil damp and they grow, even while you are down in a dungeon. Snip the buds when they ripen."),
                  L("intro.4", "My customers leave their orders in this ledger. Grown folk only, mind. Fill a few and word will spread."),
                  L("intro.5", "I set up by the gate of every town you reach. Each has seeds of its own, and the rarest hide in the dungeons.")};
    } else if (Get(Key("met", region)) == 0 && region > 0) {
        g_talk = {LocalizeFormat(L("met", "So you made it to %1! The garden here is yours too. Have a look at the local seeds."), {kRegionNames[region]})};
        g_tab = kShop;
    } else {
        int ripe, thirsty;
        Count(region, ripe, thirsty);
        bool can_fill = false;
        for (int slot : OpenOrders()) {
            can_fill = can_fill || Have(OrderAt(slot)) >= OrderAt(slot).count;
        }
        g_tab = can_fill ? kOrders : ripe + thirsty > 0 ? kGarden : g_tab;
        static const std::array<const char *, 8> kWords = {
            "Business is blooming, friend.",
            "Word of your harvests gets around.",
            "Mind the monsters down there, and the plants up here.",
            "A good grower talks to the plants. Not too loud.",
            "The Mayor asked what I sell. I said tea.",
            "Customers ask for you by name now.",
            "Rare seeds turn up where the monsters are thickest.",
            "Water them young and they pay you back.",
        };
        const int w = Random(static_cast<int>(kWords.size()));
        Toast(std::format("{}: {}", L("sage", "Sage"), L(std::format("words.{}", w).c_str(), kWords[w])));
    }
    Set(Key("met", region), 1);
}

// Coming into a town: what waits in the gardens and the ledger, once.
void Arrival() {
    int ripe = 0, thirsty = 0, can_fill = 0;
    for (int r = 0; r < kShaft; r++) {
        int a, b;
        Count(r, a, b);
        ripe += a, thirsty += b;
    }
    for (int slot : OpenOrders()) {
        can_fill += Have(OrderAt(slot)) >= OrderAt(slot).count ? 1 : 0;
    }
    std::vector<std::string> parts;
    if (ripe > 0) {
        parts.push_back(LocalizeFormat(L("arrive.ripe", "ripe: %1"), {std::to_string(ripe)}));
    }
    if (thirsty > 0) {
        parts.push_back(LocalizeFormat(L("arrive.thirsty", "thirsty: %1"), {std::to_string(thirsty)}));
    }
    if (can_fill > 0) {
        parts.push_back(LocalizeFormat(L("arrive.orders", "orders ready: %1"), {std::to_string(can_fill)}));
    }
    if (const int dry = DryBundles(); dry > 0) {
        parts.push_back(LocalizeFormat(L("arrive.dry", "dried on the rack: %1"), {std::to_string(dry)}));
    }
    std::string text;
    for (const std::string &part : parts) {
        text += (text.empty() ? "" : ",  ") + part;
    }
    if (!text.empty()) {
        Toast(LocalizeFormat(L("arrive", "Your gardens  %1"), {text}));
    }
}

// ---------------------------------------------------------------- drawing over the world

// Messages, one after another, in a window at y (0: the ledger is open and shows them in its own last line).
void DrawToasts(int y) {
    if (g_toasts.empty()) {
        return;
    }
    if (g_toast_frames <= 0) {
        g_toast_frames = g_toasts.size() > 2 ? 60 : 150; // (a queue goes by faster)
    }
    if (y > 0) {
        Window(110, y, 420, 34, std::min(0xC0, g_toast_frames * 6));
        ui::Label(g_toasts.front(), ui::ColorGold, ui::Alignment::Center, true, 0.7f).Draw(320, y + 8, std::min(0x80, g_toast_frames * 4));
    }
    if (--g_toast_frames <= 0) {
        g_toasts.erase(g_toasts.begin());
    }
}

// over: on top of everything; otherwise behind what is nearer.
void DrawQuads(std::vector<gfx::Vertex2D> &quads, bool over) {
    if (quads.empty()) {
        return;
    }
    gfx::DrawState state = render::draw2d::Get().draw_state();
    state.blend = true;
    state.fog = false;
    state.cull = gfx::CullMode::None;
    state.depth_write = false;
    if (over) {
        state.depth_test = gfx::DepthTest::Always;
    }
    render::draw2d::DrawUntextured(gfx::Primitive::Quads, quads, state);
}

// Fairy Vision: the screen washed in a slowly turning colour, with twinkling motes. And what is on, at the bottom.
void DrawEffect() {
    const int effect = EffectNow();
    if (effect == kNone) {
        return;
    }
    const float t = static_cast<float>(g_frame);
    if (Has(kFairyVision)) {
        std::vector<gfx::Vertex2D> quads;
        for (const auto &[x, y, phase] : {
                 std::array{0.0f,   0.0f,   0.0f},
                 {640.0f, 0.0f,   1.6f},
                 {640.0f, 480.0f, 3.1f},
                 {0.0f,   480.0f, 4.7f}
        }) {
            const auto wave = [&](float hue) { return static_cast<u_char>(70.0f + 70.0f * std::sin(t * 0.025f + phase + hue)); };
            quads.push_back(render::draw2d::Vertex(x, y, 0.0f, 0.0f, 0.0f, wave(0.0f), wave(2.1f), wave(4.2f), 0x30));
        }
        for (int i = 0; i < 40; i++) {
            const float x = std::fmod(static_cast<float>(i) * 97.3f + 20.0f * std::sin(t * 0.01f + static_cast<float>(i)) + 640.0f, 640.0f);
            const float y = 448.0f - std::fmod(static_cast<float>(i) * 61.7f + t * (0.3f + 0.02f * static_cast<float>(i % 7)), 448.0f);
            const float r = 1.5f + 1.5f * std::sin(t * 0.1f + static_cast<float>(i) * 1.7f);
            if (r <= 0.2f) {
                continue;
            }
            const u_char red = i % 3 == 0 ? 0xFF : 0xA0, green = i % 3 == 1 ? 0xFF : 0xC0, blue = i % 3 == 2 ? 0xFF : 0xB0;
            for (const auto &[dx, dy] : {
                     std::pair{0.0f, -r * 2},
                     {r,    0.0f  },
                     {0.0f, r * 2 },
                     {-r,   0.0f  }
            }) {
                quads.push_back(render::draw2d::Vertex(x + dx, y + dy, 0.0f, 0.0f, 0.0f, red, green, blue, 0x70));
            }
        }
        DrawQuads(quads, true);
    }
    const int left = Get("effect.frames") / 60;
    ui::Label(std::format("{}{}  {}:{:02}", EffectName(effect), Effect2() != kNone ? " + " + EffectName(Effect2()) : "", left / 60, left % 60), ui::ColorGold,
              ui::Alignment::Center, true, 0.62f)
        .Draw(320, 424, 0x70);
}

// Dran's Wings: two feathered wings at the back of whoever walks, flat shapes in the world.
void DrawWings(CCharacter *who) {
    if (!Has(kDransWings) || who == nullptr) {
        return;
    }
    float at[4] = {}, rot[4] = {};
    who->GetPosition(at);
    who->GetRotation(rot);
    const float                fx = std::sin(rot[1]), fz = std::cos(rot[1]);
    const float                flap = 0.3f * std::sin(static_cast<float>(g_frame) * 0.09f);
    std::vector<gfx::Vertex2D> quads;
    const auto                 point = [&](float side, float up, float back, const std::array<float, 3> &colour, gfx::Vertex2D &out) {
        float p[4] = {at[0] + fz * side - fx * back, at[1] + up, at[2] - fx * side - fz * back, 1.0f};
        int   s[4];
        if (MGRotTransPers(s, p, 0) == 0) {
            return false;
        }
        out = render::draw2d::Vertex(render::MGPortLogicalX(s[0] & 0xFFFF), render::MGPortLogicalY(s[1] & 0xFFFF),
                                     render::MGPortDepth(static_cast<unsigned>(s[2]) & 0xFFFFFF), 0.0f, 0.0f, static_cast<u_char>(colour[0]),
                                     static_cast<u_char>(colour[1]), static_cast<u_char>(colour[2]), 0x80);
        return true;
    };
    // One feather from the wing's arm: a bent blade with a round tip, over a slightly wider dark one (its outline).
    const auto feather = [&](float side, float root, float up, float lift, float length, float width, const std::array<float, 3> &colour) {
        constexpr std::array<float, 6> kAlong = {0.0f, 0.3f, 0.65f, 0.86f, 0.96f, 1.0f}, kWide = {0.5f, 0.9f, 1.0f, 0.8f, 0.45f, 0.1f};
        for (const bool outline : {true, false}) {
            gfx::Vertex2D before[2], now[2];
            for (int i = 0; i < 6; i++) {
                const float          t = kAlong[i], bend = lift - 0.45f * t, wide = width * kWide[i] + (outline ? 0.16f : 0.0f);
                const float          reach = length * t + (outline && i == 5 ? 0.2f : 0.0f);
                const float          x = root + reach * std::cos(bend), y = up + reach * std::sin(bend);
                const float          tone = outline ? 0.25f : 0.62f + 0.38f * t;
                std::array<float, 3> c = {colour[0] * tone, colour[1] * tone, colour[2] * tone};
                const float          nx = -std::sin(bend) * wide, ny = std::cos(bend) * wide, back = 2.0f + 2.5f * t * std::cos(lift);
                if (!point(side * (x + nx), y + ny, back, c, now[0]) || !point(side * (x - nx), y - ny, back, c, now[1])) {
                    return;
                }
                if (i > 0) {
                    quads.insert(quads.end(), {before[0], now[0], now[1], before[1]});
                }
                before[0] = now[0], before[1] = now[1];
            }
        }
    };

    struct FeatherRow { // the long ones, then the shorter rows over their roots
        int                  count;
        float                length, width;
        std::array<float, 3> colour;
    };

    constexpr std::array<FeatherRow, 3> kFeathers = {
        {{8, 11.5f, 0.95f, {205, 200, 185}}, {7, 7.2f, 0.95f, {190, 160, 110}}, {6, 4.0f, 0.95f, {150, 85, 45}}}
    };
    for (const float side : {-1.0f, 1.0f}) {
        for (const FeatherRow &row : kFeathers) {
            for (int i = row.count - 1; i >= 0; i--) { // (the top ones last, over the others)
                const float f = static_cast<float>(i) / static_cast<float>(row.count - 1);
                feather(side, 0.8f + 2.2f * (1.0f - f), 12.5f - 2.5f * f, 1.15f + flap - 1.7f * f, row.length * (1.0f - 0.45f * f), row.width, row.colour);
            }
        }
    }
    DrawQuads(quads, false);
}

// ---------------------------------------------------------------- tending a planter by hand

enum ActKind {
    kActSoil, // arg: the soil
    kActSow,
    kActWater,
    kActAdd, // arg: the additive
    kActSnip
};

struct Act {
    ActKind kind;
    int     arg = 0;
};

constexpr int kSoilFrames = 90, kAddFrames = 45, kWaterFrames = 120; // to pour a bag, an additive, a full can

std::vector<Act> Acts(const Plot &p) {
    std::vector<Act> out;
    if (p.soil < 0) {
        for (int s = kGardenSoil; s <= kMoonSoil; s++) {
            if (Supplies(s) > 0) {
                out.push_back({kActSoil, s});
            }
        }
        return out;
    }
    if (p.Ripe()) {
        out.push_back({kActSnip});
    }
    if (p.strain < 0) {
        out.push_back({kActSow});
    }
    out.push_back({kActWater});
    if (p.Growing()) {
        for (int a = kFertilizer; a <= kPgr; a++) {
            const int bit = a == kFertilizer ? kAddFertilizer : a == kSpeedGrow ? kAddSpeedGrow : kAddPgr;
            if (Supplies(a) > 0 && (p.add & bit) == 0) {
                out.push_back({kActAdd, a});
            }
        }
    }
    return out;
}

// The panel's row for what the planter wants most: buds to cut, a seed to sow, water.
int Suggested(const Plot &p) {
    const std::vector<Act> acts = Acts(p);
    for (int i = 0; i < static_cast<int>(acts.size()); i++) {
        if (acts[i].kind == kActSnip || acts[i].kind == kActSow || (acts[i].kind == kActWater && p.Thirsty())) {
            return i;
        }
    }
    return 0;
}

std::string ActName(const Act &a, const Plot &p) {
    switch (a.kind) {
        case kActSoil:
            return LocalizeFormat(L("act.soil", "Pour in %1  (x%2)"), {kSupplies[a.arg].name, std::to_string(Supplies(a.arg))});
        case kActSow:
            return L("act.sow", "Sow a seed");
        case kActWater:
            return L("act.water", "Water  (hold)");
        case kActAdd:
            return LocalizeFormat(L("act.add", "Add %1  (x%2)"), {kSupplies[a.arg].name, std::to_string(Supplies(a.arg))});
        default:
            return LocalizeFormat(L("act.snip", "Snip a bud  (%1 left)"), {std::to_string(p.Buds() - p.cut)});
    }
}

// Where a planter's tool is held: between him and the planter, over its near edge.
void ToolPlace(float px, float pz, float &x, float &z, float &yaw) {
    float at[4] = {};
    Chara->GetPosition(at);
    const float dx = px - at[0], dz = pz - at[2], d = std::max(0.01f, std::hypot(dx, dz));
    x = px - dx / d * 4.0f;
    z = pz - dz / d * 4.0f;
    yaw = std::atan2(dx, dz);
}

void OpenPanel(int region, int plot, float px, float pz) {
    g_panel = plot;
    g_panel_sel = Suggested(PlotAt(region, plot));
    g_hold = 0;
    g_fill = 0.0f;
    g_pour_moist = -1;
    float x, z, yaw; // he turns to it
    ToolPlace(px, pz, x, z, yaw);
    Chara->SetRotation(0.0f, yaw, 0.0f);
}

// The panel's buttons, one frame.
void PanelInput(int region) {
    const int              plot = g_panel;
    const Plot             p = PlotAt(region, plot);
    const std::vector<Act> acts = Acts(p);
    const int              count = static_cast<int>(acts.size());
    g_panel_sel = std::clamp(g_panel_sel, 0, std::max(0, count - 1));
    const bool test = g_frame >= g_test_hold_at && g_frame < g_test_hold_at + g_test_hold;
    const bool held = GamePad.On(PAD_CROSS) != 0 || test, pressed = GamePad.Down(PAD_CROSS) != 0 || (test && g_frame == g_test_hold_at);

    if (g_pour_moist >= 0) { // watering: the can pours while Cross is held
        if (held) {
            g_pour_moist += kFull / kWaterFrames;
            Set(PlotKey(region, plot, "moist"), std::min(kFull, g_pour_moist));
            return;
        }
        const Pour how = Watered(region, plot, g_pour_moist);
        g_pour_moist = -1;
        Toast(how == kJustRight ? L("toast.just_right", "Just right.")
              : how == kSplash  ? L("toast.splash", "Only a splash: the soil wants more.")
                                : L("toast.soaked", "Soaked! The extra runs off."));
        ComMenuSePlay(how == kJustRight ? MENU_SOUND_CONFIRM : MENU_SOUND_REFUSE);
        g_panel_sel = Suggested(PlotAt(region, plot));
        return;
    }
    if (count > 0 && held && (acts[g_panel_sel].kind == kActSoil || acts[g_panel_sel].kind == kActAdd)) {
        const Act a = acts[g_panel_sel];
        g_hold++;
        if (a.kind == kActSoil) {
            g_fill = std::min(1.0f, static_cast<float>(g_hold) / kSoilFrames);
        }
        if (g_hold >= (a.kind == kActSoil ? kSoilFrames : kAddFrames)) {
            const bool done = a.kind == kActSoil ? FillSoil(region, plot, a.arg) : AddTo(region, plot, a.arg);
            if (done) {
                Toast(LocalizeFormat(a.kind == kActSoil ? L("toast.soil", "Fresh %1 in the planter.") : L("toast.added", "%1 worked into the soil."),
                                     {kSupplies[a.arg].name}));
            }
            ComMenuSePlay(done ? MENU_SOUND_CONFIRM : MENU_SOUND_REFUSE);
            g_hold = 0;
            g_fill = 0.0f;
            g_panel_sel = Suggested(PlotAt(region, plot));
        }
        return;
    }
    if (!held) {
        g_hold = 0; // (a bag of soil keeps what was poured until the panel closes)
    }
    if (GamePad.Down(PAD_CIRCLE) != 0) {
        g_panel = -1;
        g_fill = 0.0f;
        ComMenuSePlay(MENU_SOUND_REFUSE);
    } else if (GamePad.Down(PAD_UP | PAD_DOWN) != 0 && count > 1) {
        g_panel_sel = (g_panel_sel + (GamePad.Down(PAD_UP) != 0 ? count - 1 : 1)) % count;
        g_hold = 0;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    } else if (pressed && count == 0) {
        Toast(L("toast.no_soil", "No soil to fill it with. Sage sells some."));
        ComMenuSePlay(MENU_SOUND_REFUSE);
    } else if (pressed && acts[g_panel_sel].kind == kActWater) {
        if (CanWater(p)) {
            g_pour_moist = p.moist;
        } else {
            Toast(L("toast.damp", "The soil is still damp."));
            ComMenuSePlay(MENU_SOUND_REFUSE);
        }
    } else if (pressed && acts[g_panel_sel].kind == kActSow) {
        ComMenuSePlay(PickSeed(region, plot) ? MENU_SOUND_CONFIRM : MENU_SOUND_REFUSE);
    } else if (pressed && acts[g_panel_sel].kind == kActSnip) {
        if (Snip(region, plot)) {
            ComMenuSePlay(MENU_SOUND_CURSOR);
            g_snip_frames = 24;
            g_snip_bud = p.cut;
        } else {
            Toast(L("toast.full", "No room for more of these pouches."));
            ComMenuSePlay(MENU_SOUND_REFUSE);
        }
        g_panel_sel = Suggested(PlotAt(region, plot));
    }
}

void DrawPanel(int region) {
    const int              plot = g_panel;
    const Plot             p = PlotAt(region, plot);
    const std::vector<Act> acts = Acts(p);
    constexpr int          kPx = 352, kPy = 30, kPw = 268;
    Window(kPx, kPy, kPw, 196 + 20 * std::max(1, static_cast<int>(acts.size())), 0xC8);
    int y = kPy + 12;
    Text(LocalizeFormat(L("plot.name", "%1 planter %2"), {kRegionNames[region], std::to_string(plot + 1)}), kPx + 14, y, ui::ColorGold, 0.72f);
    y += 26;
    Text(p.soil < 0 ? L("panel.no_soil", "An empty frame.")
                    : LocalizeFormat(L("panel.soil", "%1: %2 crops left"), {kSupplies[p.soil].name, std::to_string(p.uses)}),
         kPx + 14, y, ui::ColorWhite, 0.62f);
    y += 20;
    Text(p.strain < 0 ? (p.soil < 0 ? "" : L("panel.unsown", "Nothing sown."))
         : p.Ripe()   ? LocalizeFormat(L("panel.ripe", "%1, ripe: %2 buds"), {kStrains[p.strain].name, std::to_string(p.Buds() - p.cut)})
                      : LocalizeFormat(L("panel.growing", "%1, grown %2%"), {kStrains[p.strain].name, std::to_string(static_cast<int>(p.grown * 100.0f))}),
         kPx + 14, y, ui::ColorWhite, 0.62f);
    y += 22;
    // the soil's moisture, the just-right band in green
    if (p.soil >= 0) {
        const int   moist = g_pour_moist >= 0 ? g_pour_moist : p.moist;
        const float bx = kPx + 76.0f, bw = 176.0f, by = static_cast<float>(y) + 4.0f, bh = 10.0f;
        Text(L("panel.water", "Water"), kPx + 14, y, ui::ColorWhite, 0.62f);
        std::vector<gfx::Vertex2D> quads;
        const auto                 box = [&](float x0, float x1, u_char r, u_char g, u_char b, u_char a) {
            for (const auto &[x, yy] : {
                     std::pair{x0, by},
                     {x1, by     },
                     {x1, by + bh},
                     {x0, by + bh}
            }) {
                quads.push_back(render::draw2d::Vertex(x, yy, 0.0f, 0.0f, 0.0f, r, g, b, a));
            }
        };
        box(bx - 1, bx + bw + 1, 0x10, 0x10, 0x10, 0x70);
        box(bx + bw * kBandLow / kFull, bx + bw * kBandHigh / kFull, 0x30, 0x80, 0x30, 0x60);
        const float f = std::clamp(static_cast<float>(moist) / kFull, 0.0f, 1.0f);
        const bool  over = moist > kBandHigh;
        box(bx, bx + bw * f, over ? 0x70 : 0x30, over ? 0x60 : 0x70, over ? 0x40 : 0xC0, 0x78);
        if (g_pour_moist > kFull) { // spilling over: the bar's end flickers
            box(bx + bw - 6, bx + bw + 4, 0xA0, 0xC0, 0xFF, static_cast<u_char>(0x40 + 0x30 * (g_frame / 4 % 2)));
        }
        DrawQuads(quads, true);
        y += 22;
    }
    if (p.strain >= 0) {
        std::string adds;
        for (int a = kFertilizer; a <= kPgr; a++) {
            const int bit = a == kFertilizer ? kAddFertilizer : a == kSpeedGrow ? kAddSpeedGrow : kAddPgr;
            if ((p.add & bit) != 0) {
                adds += (adds.empty() ? "" : ", ") + std::string(kSupplies[a].name);
            }
        }
        Text(adds.empty() ? L("panel.no_adds", "No additives.") : LocalizeFormat(L("panel.adds", "Added: %1"), {adds}), kPx + 14, y, ui::ColorWhite, 0.6f, 0x70);
        y += 20;
        const std::string care = (p.care & kCareDried) != 0 ? L("panel.dried", "It went dry once.")
                                 : p.Perfect()              ? L("panel.perfect", "Watered just right so far.")
                                 : (p.care & kCareSloppy)   ? L("panel.sloppy", "Not always watered just right.")
                                                            : L("panel.unwatered", "Not watered yet.");
        Text(care, kPx + 14, y, ui::ColorWhite, 0.6f, 0x70);
        y += 20;
        Text(LocalizeFormat(L("panel.grade", "Grade: %1"), {kGrades[p.Grade()]}), kPx + 14, y, ui::ColorGold, 0.64f);
    }
    y = kPy + 176;
    for (int i = 0; i < static_cast<int>(acts.size()); i++) {
        const bool on = i == g_panel_sel;
        Text(ActName(acts[i], p), kPx + 22, y + i * 20, on ? ui::ColorYellow : ui::ColorWhite, 0.64f, on ? 0x80 : 0x60);
        if (on && g_hold > 0 && (acts[i].kind == kActSoil || acts[i].kind == kActAdd)) { // how much is poured
            const int total = acts[i].kind == kActSoil ? kSoilFrames : kAddFrames;
            Text(std::string(static_cast<size_t>(1 + 9 * g_hold / total), '.'), kPx + 200, y + i * 20, ui::ColorYellow, 0.64f);
        }
    }
    if (acts.empty()) {
        Text(L("panel.need_soil", "No soil in your bags. Sage sells some."), kPx + 22, y, ui::ColorWhite, 0.62f, 0x70);
    }
    ui::Label(L("controls.panel", "{cross} Do   {circle} Done"), ui::ColorWhite, ui::Alignment::Center, true, 0.6f)
        .Draw(kPx + kPw / 2, y + 20 * std::max(1, static_cast<int>(acts.size())) + 6, 0x78);
}

// ---------------------------------------------------------------- the drying rack's panel

bool g_rack_open = false;
int  g_rack_sel = 0, g_rack_pick = 0;

void RackInput() {
    const auto rows = HangRows();
    const int  hooks = Hooks(), count = static_cast<int>(rows.size());
    g_rack_sel = std::clamp(g_rack_sel, 0, std::max(0, hooks - 1));
    if (GamePad.Down(PAD_CIRCLE) != 0) {
        g_rack_open = false;
        ComMenuSePlay(MENU_SOUND_REFUSE);
    } else if (GamePad.Down(PAD_UP | PAD_DOWN) != 0 && hooks > 0) {
        g_rack_sel = (g_rack_sel + (GamePad.Down(PAD_UP) != 0 ? hooks - 1 : 1)) % hooks;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    } else if (GamePad.Down(PAD_LEFT | PAD_RIGHT) != 0 && count > 0) {
        g_rack_pick = (g_rack_pick + (GamePad.Down(PAD_LEFT) != 0 ? count - 1 : 1)) % count;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    } else if (GamePad.Down(PAD_CROSS) != 0) {
        const bool done = HungAt(g_rack_sel).strain >= 0 ? TakeDown(g_rack_sel)
                          : count > 0                     ? Hang(g_rack_sel, rows[g_rack_pick % count].first, rows[g_rack_pick % count].second)
                                                          : false;
        ComMenuSePlay(done ? MENU_SOUND_CONFIRM : MENU_SOUND_REFUSE);
    }
}

void DrawRack() {
    const auto    rows = HangRows();
    const int     hooks = Hooks();
    constexpr int kPx = 332, kPy = 30, kPw = 288;
    Window(kPx, kPy, kPw, 104 + 20 * hooks, 0xC8);
    Text(L("rack.title", "Drying rack"), kPx + 14, kPy + 12, ui::ColorGold, 0.72f);
    Text(L("rack.about", "A day on a hook: a grade better."), kPx + 14, kPy + 38, ui::ColorWhite, 0.6f, 0x70);
    for (int i = 0; i < hooks; i++) {
        const Hung  h = HungAt(i);
        const bool  on = i == g_rack_sel;
        const int   y = kPy + 64 + i * 20;
        std::string text;
        if (h.strain >= 0) {
            text = std::format("{}  {} x{}   {}", kStrains[h.strain].name, kGrades[h.grade], h.count,
                               h.dry >= 1.0f ? L("rack.dry", "dry!") : std::format("{}%", static_cast<int>(h.dry * 100.0f)));
        } else if (on && !rows.empty()) {
            const auto [s, g] = rows[g_rack_pick % rows.size()];
            text = std::format("{{left}} {}  {}  {{right}}", kStrains[s].name, kGrades[g]);
        } else {
            text = L("rack.empty", "An empty hook");
        }
        Text(text, kPx + 22, y, on ? ui::ColorYellow : ui::ColorWhite, 0.62f, on ? 0x80 : h.strain >= 0 ? 0x70 : 0x50);
    }
    const bool hung = HungAt(g_rack_sel).strain >= 0;
    ui::Label(hung ? L("controls.rack_take", "{cross} Take down   {circle} Done")
                   : L("controls.rack_hang", "{cross} Hang five   {left} {right} Which   {circle} Done"),
              ui::ColorWhite, ui::Alignment::Center, true, 0.6f)
        .Draw(kPx + kPw / 2, kPy + 74 + 20 * hooks, 0x78);
}

// ---------------------------------------------------------------- the planter in the world

void DrawModel(Model &m, float x, float y, float z, float pitch, float yaw, float size) {
    m.chara.SetScale(size, size, size);
    m.chara.SetPosition(x, y, z);
    m.chara.SetRotation(pitch, yaw, 0.0f);
    m.chara.Draw();
}

// A point of a model's space, turned as SetRotation(pitch, yaw, 0) turns it (about x, then about y), then moved.
void Turn(const float local[3], float pitch, float yaw, const float at[3], float out[3]) {
    const float y = local[1] * std::cos(pitch) - local[2] * std::sin(pitch), z = local[1] * std::sin(pitch) + local[2] * std::cos(pitch);
    out[0] = at[0] + local[0] * std::cos(yaw) + z * std::sin(yaw);
    out[1] = at[1] + y;
    out[2] = at[2] - local[0] * std::sin(yaw) + z * std::cos(yaw);
}

void BudPlace(float x, float ground, float z, float yaw, int bud, float out[3]) {
    const float local[3] = {kBudSpots[bud][0], kBudSpots[bud][1], kBudSpots[bud][2]}, at[3] = {x, ground, z};
    Turn(local, 0.0f, yaw, at, out);
}

// A spot of colour on the screen where a point of the world is, size pixels across; false when it is behind.
bool Dot(const float at[3], float size, u_char r, u_char g, u_char b, u_char a, std::vector<gfx::Vertex2D> &quads) {
    float p[4] = {at[0], at[1], at[2], 1.0f};
    int   s[4];
    if (MGRotTransPers(s, p, 0) == 0) {
        return false;
    }
    const float x = render::MGPortLogicalX(s[0] & 0xFFFF), y = render::MGPortLogicalY(s[1] & 0xFFFF);
    const float depth = render::MGPortDepth(static_cast<unsigned>(s[2]) & 0xFFFFFF);
    for (const auto &[dx, dy] : {
             std::pair{0.0f, -size},
             {size,  0.0f },
             {0.0f,  size },
             {-size, 0.0f }
    }) {
        quads.push_back(render::draw2d::Vertex(x + dx, y + dy * 0.8f, depth, 0.0f, 0.0f, r, g, b, a));
    }
    return true;
}

// ---------------------------------------------------------------- the tool in his hands

// What he holds over the planter, from ToolStep to DrawTool: the model, where it is and how far it is tipped.
struct Held {
    Model *model = nullptr;
    int    kind = 0;      // 0 the can, 1 a sack of soil, 2 a flask
    float  blend = 0.0f;  // his arms coming up to it, 0 .. 1
    float  tip = 0.0f;    // 0 .. 1, tipped over to pour
    float  at[3] = {};    // its origin in the world
    float  pitch = 0.0f, yaw = 0.0f;
};
Held g_held;

using Vec = std::array<float, 3>;

Vec   Row(const float m[4][4], int r) { return {m[r][0], m[r][1], m[r][2]}; }
Vec   Sub(Vec a, Vec b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec   Plus(Vec a, Vec b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec   Times(Vec a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
float DotV(Vec a, Vec b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec   CrossV(Vec a, Vec b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
float Length(Vec a) { return std::sqrt(DotV(a, a)); }
Vec   Unit(Vec a) { return Length(a) > 1e-6f ? Times(a, 1.0f / Length(a)) : Vec{0, 0, 0}; }

// A point or direction of a frame's space in the world (row vectors: p * m).
Vec Apply(const float m[4][4], Vec p, bool point) {
    Vec out{};
    for (int c = 0; c < 3; c++) {
        out[c] = p[0] * m[0][c] + p[1] * m[1][c] + p[2] * m[2][c] + (point ? m[3][c] : 0.0f);
    }
    return out;
}

void Multiply(const float a[4][4], const float b[4][4], float out[4][4]) {
    float r[4][4];
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            r[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + a[i][3] * b[3][j];
        }
    }
    std::memcpy(out, r, sizeof(r));
}

// v turned by the rotation that takes direction from onto direction to.
Vec Turned(Vec v, Vec from, Vec to) {
    from = Unit(from);
    to = Unit(to);
    Vec         axis = CrossV(from, to);
    const float s = Length(axis), c = std::clamp(DotV(from, to), -1.0f, 1.0f);
    if (s < 1e-6f) {
        return v;
    }
    axis = Times(axis, 1.0f / s);
    return Plus(Plus(Times(v, c), Times(CrossV(axis, v), s)), Times(axis, DotV(axis, v) * (1.0f - c)));
}

bool Invert(const float m[4][4], float out[4][4]) {
    const float det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                      m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    if (std::fabs(det) < 1e-12f) {
        return false;
    }
    float r[4][4] = {};
    r[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) / det;
    r[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) / det;
    r[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) / det;
    r[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) / det;
    r[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) / det;
    r[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) / det;
    r[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) / det;
    r[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) / det;
    r[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) / det;
    for (int c = 0; c < 3; c++) {
        r[3][c] = -(m[3][0] * r[0][c] + m[3][1] * r[1][c] + m[3][2] * r[2][c]);
    }
    r[3][3] = 1.0f;
    std::memcpy(out, r, sizeof(r));
    return true;
}

// A joint turned about its own origin in the world by the rotation taking from onto to; world becomes its new matrix.
void TurnJoint(CFrame *joint, float world[4][4], Vec from, Vec to) {
    for (int r = 0; r < 3; r++) {
        const Vec axis = Turned(Row(world, r), from, to);
        for (int c = 0; c < 3; c++) {
            world[r][c] = axis[c];
        }
    }
    float parent[4][4], inverse[4][4];
    joint->parent->GetLWMatrix(parent);
    if (Invert(parent, inverse)) {
        Multiply(world, inverse, joint->local);
    }
    joint->world_valid = false;
}

CFrame *Joint(CFrame *body, const char *name) {
    char text[16];
    std::snprintf(text, sizeof(text), "%s", name);
    return body->SearchFrame(text);
}

// One arm (0 his left, 1 his right) reaching its wrist for a place in the world, blend of the way from the game's
// pose; the elbow bends toward pole (his root space), as Instruments' arms do.
void Reach(CFrame *body, int side, Vec goal, Vec pole_root, float blend) {
    static constexpr const char *kArm[2][3] = {{"jnt9_1", "jnt9_2", "jnt10_1"}, {"jnt17_1", "jnt17_2", "jnt18_1"}};
    CFrame *upper = Joint(body, kArm[side][0]), *elbow = Joint(body, kArm[side][1]), *wrist = Joint(body, kArm[side][2]);
    if (upper == nullptr || elbow == nullptr || wrist == nullptr || upper->parent == nullptr) {
        return;
    }
    float root[4][4], upper_world[4][4], elbow_world[4][4], wrist_world[4][4];
    body->GetLWMatrix(root);
    upper->GetLWMatrix(upper_world);
    elbow->GetLWMatrix(elbow_world);
    wrist->GetLWMatrix(wrist_world);
    const Vec   s = Row(upper_world, 3), e = Row(elbow_world, 3), w = Row(wrist_world, 3);
    const Vec   target = Plus(w, Times(Sub(goal, w), blend));
    const float a = Length(Sub(e, s)), b = Length(Sub(w, e));
    const Vec   to_target = Sub(target, s);
    const float d = std::clamp(Length(to_target), std::fabs(a - b) + 0.01f, a + b - 0.01f);
    const Vec   u = Unit(to_target);
    Vec         pole = Apply(root, pole_root, false);
    pole = Unit(Sub(pole, Times(u, DotV(pole, u))));
    if (Length(pole) < 0.5f) {
        return;
    }
    const float c = std::clamp((a * a + d * d - b * b) / (2.0f * a * d), -1.0f, 1.0f);
    const Vec   new_e = Plus(s, Times(Plus(Times(u, c), Times(pole, std::sqrt(1.0f - c * c))), a));
    const Vec   moved_w = Plus(s, Turned(Sub(w, s), Sub(e, s), Sub(new_e, s)));
    TurnJoint(upper, upper_world, Sub(e, s), Sub(new_e, s));
    Multiply(elbow->local, upper_world, elbow_world);
    TurnJoint(elbow, elbow_world, Sub(moved_w, new_e), Sub(Plus(s, Times(u, d)), new_e));
}

// Each frame the planter's panel is open (the game steps him not): he breathes, and while a pour is held his arms
// bring the can, the sack or the flask up over the planter and tip it.
void ToolStep(int region) {
    const std::vector<Act> acts = Acts(PlotAt(region, g_panel));
    const int              sel = std::clamp(g_panel_sel, 0, std::max(0, static_cast<int>(acts.size()) - 1));
    const bool             watering = g_pour_moist >= 0;
    const bool             bag = !watering && g_hold > 0 && !acts.empty() && (acts[sel].kind == kActSoil || acts[sel].kind == kActAdd);
    if (watering || bag) {
        g_held.kind = watering ? 0 : acts[sel].kind == kActSoil ? 1 : 2;
        g_held.model = g_held.kind == 0 ? &g_can : g_held.kind == 1 ? &g_sack : &g_flask;
    }
    const bool pouring = watering || bag;
    g_held.blend = std::clamp(g_held.blend + (pouring ? 0.12f : -0.12f), 0.0f, 1.0f);
    g_held.tip = pouring && g_held.blend >= 1.0f ? std::min(1.0f, g_held.tip + 0.07f) : std::max(0.0f, g_held.tip - 0.12f);
    if (Chara->motion_no != 0) {
        Chara->SetMotion(0, 4);
    }
    Chara->Step();
    Chara->ShadowStep();
    Chara->ClothStep(0);
    CFrame *body = Chara->frame;
    if (body == nullptr || g_held.blend <= 0.0f) {
        return;
    }
    float root[4][4];
    body->GetLWMatrix(root);
    const Vec ahead = Unit(Row(root, 2));
    // Its origin in his root space (+x his left, +y up, +z ahead), how far it tips, and where his wrists take it.
    struct Grip {
        Vec   at;
        float tip;
        Vec   right, left; // in the tool's own space; left {0,0,0}: one hand
    };
    // (the grips and mouths are tools/make_models.py's: garden_blender.py's can, sack and flask)
    static constexpr Grip kGrips[3] = {
        {{-1.0f, 7.0f, 4.4f}, 0.8f, {0.0f, 2.21f, -0.13f}, {0.0f, 0.17f, -1.74f}}, // the can: top handle, back handle
        {{0.0f, 8.0f, 4.2f}, 1.85f, {-1.6f, 0.1f, 0.0f}, {1.6f, 0.1f, 0.0f}},     // the sack, held by its sides
        {{-1.0f, 8.4f, 4.2f}, 2.1f, {-0.95f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}},    // the flask, in his right hand
    };
    const Grip &grip = kGrips[g_held.kind];
    const float ease = g_held.tip * g_held.tip * (3.0f - 2.0f * g_held.tip);
    g_held.pitch = grip.tip * ease;
    g_held.yaw = std::atan2(ahead[0], ahead[2]);
    const Vec at = Apply(root, grip.at, true);
    for (int a = 0; a < 3; a++) {
        g_held.at[a] = at[a];
    }
    const auto in_world = [&](Vec local) { // where his wrist goes: over the grip, his hand hanging down onto it
        float out[3];
        const float l[3] = {local[0], local[1], local[2]};
        Turn(l, g_held.pitch, g_held.yaw, g_held.at, out);
        return Vec{out[0], out[1] + 0.8f, out[2]};
    };
    // shortcut: the arms are turned right after our own Step, over the idle motion's keys; a joint it doesn't key would
    // keep the turn and add to it each frame (none of the arm's do); use Instruments' Take/Put if one ever shows.
    Reach(body, 1, in_world(grip.right), {-1.0f, -0.5f, -0.6f}, g_held.blend);
    if (Length(grip.left) > 0.0f) {
        Reach(body, 0, in_world(grip.left), {1.0f, -0.5f, -0.6f}, g_held.blend);
    }
}

// The tool in his hands, and what runs out of it once it is tipped.
void DrawTool(float px, float ground, float pz) {
    if (g_held.blend <= 0.0f || g_held.model == nullptr) {
        return;
    }
    if (g_held.model->loaded) {
        DrawModel(*g_held.model, g_held.at[0], g_held.at[1], g_held.at[2], g_held.pitch, g_held.yaw, 1.0f);
    }
    if (g_held.tip < 0.85f) {
        return;
    }
    static constexpr float kMouth[3][3] = {{0.0f, 1.8f, 3.48f}, {0.0f, 2.0f, 0.0f}, {0.0f, 1.8f, 0.0f}};
    float mouth[3];
    Turn(kMouth[g_held.kind], g_held.pitch, g_held.yaw, g_held.at, mouth);
    const float floor_y = ground + 2.6f; // the soil's top
    std::vector<gfx::Vertex2D> quads;
    const bool  watering = g_held.kind == 0, soil = g_held.kind == 1;
    const int   n = watering ? 34 : soil ? 22 : 12;
    for (int k = 0; k < n; k++) {
        const float u = std::fmod(static_cast<float>(g_frame) * (watering ? 0.055f : 0.04f) + static_cast<float>(k) / n, 1.0f);
        const float spread = (watering ? 0.5f : 0.25f) * u; // a rose sprays out as it falls
        const float a = static_cast<float>(k) * 2.39996f;
        const float p[3] = {mouth[0] + std::cos(a) * spread, mouth[1] + (floor_y - mouth[1]) * u * u, mouth[2] + std::sin(a) * spread};
        if (watering) {
            Dot(p, 1.9f, 0xB8, 0xD8, 0xFF, 0x70, quads);
        } else if (soil) {
            Dot(p, 2.4f, 0x40, 0x2E, 0x1E, 0x80, quads);
        } else {
            Dot(p, 1.5f, 0xF0, 0xE8, 0xC0, 0x60, quads);
        }
    }
    // where it lands: a few splashes on the soil
    for (int k = 0; k < (watering ? 6 : 0); k++) {
        const float t = std::fmod(static_cast<float>(g_frame) * 0.08f + static_cast<float>(k) / 6.0f, 1.0f);
        const float a = static_cast<float>(k) * 1.7f + static_cast<float>(g_frame / 13);
        const float p[3] = {mouth[0] + std::cos(a) * 0.8f * t, floor_y + 0.6f * std::sin(t * 3.14159f), mouth[2] + std::sin(a) * 0.8f * t};
        Dot(p, 1.2f, 0xC8, 0xE0, 0xFF, static_cast<u_char>(0x60 * (1.0f - t)), quads);
    }
    (void)px, (void)pz;
    DrawQuads(quads, false);
}

// Green flecks where a bud was just cut.

void DrawSnip() {
    if (g_snip_frames <= 0 || g_panel < 0) {
        g_snip_frames = 0;
        return;
    }
    const Site s = SiteHere();
    float      x, z, at[3];
    PlotPlace(s, g_panel, x, z);
    BudPlace(x, g_ground[1 + g_panel], z, static_cast<float>(g_panel) * 1.3f, std::clamp(g_snip_bud, 0, static_cast<int>(kBudSpots.size()) - 1), at);
    std::vector<gfx::Vertex2D> quads;
    const float                t = static_cast<float>(24 - g_snip_frames);
    for (int k = 0; k < 10; k++) {
        const float a = static_cast<float>(k) * 2.4f;
        const float p[3] = {at[0] + std::cos(a) * t * 0.12f, at[1] + 1.2f + t * 0.1f - t * t * 0.012f, at[2] + std::sin(a) * t * 0.12f};
        Dot(p, 1.6f, 0x70, 0xC0, 0x50, static_cast<u_char>(g_snip_frames * 5), quads);
    }
    DrawQuads(quads, false);
    g_snip_frames--;
}

// ---------------------------------------------------------------- tests

void Fallen(int dungeon, int floor, bool back); // (where seeds turn up, further down)
void BossBeaten(int dungeon);
void Caught();

// KZ_GREEN_CMD="intro; money 5000; seed 3 2; fill 0 1; sow 0 3; ...": one a line or between ';'.
void Command(const std::string &line) {
    std::istringstream in(line);
    std::string        word;
    int                a = 0, b = 0;
    in >> word >> a >> b;
    const int region = std::max(0, RegionHere());
    const int need = PlotAt(region, a).strain >= 0 ? Need(PlotAt(region, a).strain, PlotAt(region, a).soil) : 0;
    if (word == "intro") {
        MeetSage();
        g_talk.clear();
        g_open = false;
    } else if (word == "money") {
        quest::Game()->EarnMoney(a);
    } else if (word == "seed" && a >= 0 && a < kStrainCount) {
        Add(Key("seed", a), b);
        Learn(a);
    } else if (word == "stock" && a >= 0 && a < kStrainCount) { // stock STRAIN COUNT [GRADE [MIX]]
        int grade = 1, mix = 0;
        in >> grade >> mix;
        Add(StockKey(a, std::clamp(grade, 0, 3), std::clamp(mix, 0, kMixes - 1)), b);
        Learn(a);
    } else if (word == "supply" && a >= 0 && a < kSupplyCount) {
        Add(Key("supply", a), b);
    } else if (word == "fill") { // planter a gets soil b, from a bag given for it
        Add(Key("supply", b), 1);
        FillSoil(region, a, b);
    } else if (word == "sow" && b >= 0 && b < kStrainCount) {
        Add(Key("seed", b), 1);
        Plant(region, a, b);
    } else if (word == "moist") { // planter a this many percent damp
        Set(PlotKey(region, a, "moist"), kFull * b / 100);
    } else if (word == "age") { // planter a grown this many percent
        Set(PlotKey(region, a, "grow"), std::max(1, need * b / 100));
    } else if (word == "care") {
        Set(PlotKey(region, a, "care"), b);
    } else if (word == "add") {
        Add(Key("supply", b), 1);
        AddTo(region, a, b);
    } else if (word == "fame") {
        GainFame(a);
    } else if (word == "own" && a >= 0 && a < kPropertyCount) {
        Set(Key("own", a), b);
    } else if (word == "effect") {
        Set("effect", a);
        Set("effect.frames", b);
    } else if (word == "unlucky") { // b kills in dungeon a without a seed
        Set(Key("unlucky", a), b);
    } else if (word == "orders") {
        Set("day", 0);
        Daily();
    } else if (word == "morning") { // the day's turn now
        Set("day", 0);
        Daily();
    } else if (word == "order") { // order slot a: customer b, then strain, count, grade, effect
        Order o;
        o.customer = b;
        in >> o.strain >> o.count >> o.grade >> o.effect;
        o.pay = o.count * 100;
        o.due = Today() + 2;
        SetOrder(a, o);
    } else if (word == "cut") { // every bud of planter a
        Harvest(region, a);
    } else if (word == "caught") {
        for (int i = 0; i < a; i++) {
            Caught();
        }
    } else if (word == "boss") {
        BossBeaten(a);
    } else if (word == "fallen") { // fallen DUNGEON FLOOR BACK
        int back = 0;
        in >> back;
        Fallen(a, b, back != 0);
    } else if (word == "hang") { // hang HOOK STRAIN GRADE (the pouches given for it)
        int grade = 1;
        in >> grade;
        Add(StockKey(b, grade), kBundle);
        Hang(a, b, grade);
    } else if (word == "dryfor") { // hook a has hung b percent of its day
        Set(Key("rack.at", a), Clock() + 1 - kDryTicks * b / 100);
    } else if (word == "rack") {
        g_rack_open = true;
        g_rack_sel = a;
    } else if (word == "won") {
        Set(Key("won", a), b);
    } else if (word == "due") { // order slot a is due in b days (-1: late)
        Order o = OrderAt(a);
        o.due = Today() + b;
        SetOrder(a, o);
    } else if (word == "open") {
        g_open = g_by_sage = true;
        g_tab = std::clamp(a, 0, kTabs - 1);
        g_sel[g_tab] = b;
    } else if (word == "panel" && RegionHere() >= 0) { // he stands in front of planter a, its panel open
        const Site  s = SiteHere();
        const float yaw = s.yaw * 0.01745329f;
        float       x, z;
        PlotPlace(s, a, x, z);
        const float fx = x + std::sin(yaw) * 11.0f, fz = z + std::cos(yaw) * 11.0f;
        Chara->SetPosition(fx, GroundUnder(fx, fz, s.top), fz);
        OpenPanel(region, a, x, z);
        g_panel_sel = std::clamp(b, 0, 8);
    } else if (word == "hold") { // Cross held a frames, b frames from now, as if on the pad (the free camera takes the pad's)
        g_test_hold = a;
        g_test_hold_at = g_frame + b;
    } else if (word == "talk") {
        MeetSage();
    } else if (!word.empty()) {
        std::fprintf(stderr, "green cloud: no command \"%s\"\n", word.c_str());
    }
}

// KZ_GREEN_CHECK=1: the business played through on numbers alone, the save's own put back after.
void SelfCheck() {
    const quest::Progress kept = *Progress();
    const int             money = quest::Game()->Money();
    int                   failed = 0;
    const auto            expect = [&](bool ok, const char *what) {
        if (!ok) {
            failed++;
            std::fprintf(stderr, "green cloud check: FAILED %s\n", what);
        }
    };
    const auto key = [](int plot, const char *what) { return PlotKey(0, plot, what); };
    Progress()->vars.clear();
    // soil, sowing
    Add(Key("seed", 0), 3);
    expect(!Plant(0, 0, 0), "no sowing without soil");
    expect(!FillSoil(0, 0, kRichSoil), "no soil without a bag");
    Add(Key("supply", kRichSoil), 1);
    expect(FillSoil(0, 0, kRichSoil) && Supplies(kRichSoil) == 0 && PlotAt(0, 0).uses == 2, "a bag fills a planter, for two crops");
    expect(!FillSoil(0, 0, kRichSoil), "a planter is filled once");
    expect(Plant(0, 0, 0) && Get(Key("seed", 0)) == 2 && !Plant(0, 0, 0), "a seed sown, once");
    // water: the soil dries, and a dry plant stops growing
    expect(CanWater(PlotAt(0, 0)) && Watered(0, 0, 80000) == kJustRight, "a watering in the band is just right");
    expect(!CanWater(PlotAt(0, 0)), "damp soil takes no more");
    const int need = Need(0, kRichSoil);
    Set(key(0, "at"), Clock() + 1 - 200); // 200 ticks ago: still damp after
    Update(0, 0);
    const Plot damp = PlotAt(0, 0);
    expect(damp.moist == 80000 - 200 * kDrainPerTick && Get(key(0, "grow")) >= 200 * 100, "it dries as it grows");
    Set(key(0, "at"), Clock() + 1 - 2000); // long gone dry
    const int grown_before = Get(key(0, "grow"));
    Update(0, 0);
    const Plot dried = PlotAt(0, 0);
    expect(dried.moist == 0 && (dried.care & kCareDried) != 0, "left too long it goes dry");
    expect(Get(key(0, "grow")) - grown_before <= damp.moist / kDrainPerTick * 100 + 100, "and grows only while damp");
    // additives and grade
    Set(key(0, "care"), kCareWatered);
    Add(Key("supply", kFertilizer), 1);
    expect(AddTo(0, 0, kFertilizer) && !AddTo(0, 0, kFertilizer), "fertilizer once a crop");
    expect(PlotAt(0, 0).Grade() == 3 && PlotAt(0, 0).Buds() == 5, "rich soil, fertilizer, just right: Heavenly, a bud more");
    Add(Key("supply", kPgr), 1);
    expect(AddTo(0, 0, kPgr) && PlotAt(0, 0).Grade() == 2 && PlotAt(0, 0).Buds() == 7, "PGR: two buds more, a grade less");
    Watered(0, 0, 99000);
    expect(PlotAt(0, 0).Grade() == 1 && PlotAt(0, 0).Buds() == 6, "soaked: no more just right");
    // snipping
    expect(!Snip(0, 0), "no snipping before it is ripe");
    Set(key(0, "grow"), need);
    const Plot ripe = PlotAt(0, 0);
    expect(ripe.Ripe() && Snip(0, 0) && Stock(0, 1) == 1 && PlotAt(0, 0).cut == 1, "a bud is a pouch of its grade");
    while (Snip(0, 0)) {
    }
    expect(Stock(0, 1) == 6 && PlotAt(0, 0).strain < 0 && PlotAt(0, 0).uses == 1 && PlotAt(0, 0).soil == kRichSoil, "all cut: the soil has a crop left");
    expect(Get(Key("seed", 0)) >= 3, "seeds come back");
    expect(Plant(0, 0, 0), "sown again in the same soil");
    Set(key(0, "grow"), need);
    expect(Harvest(0, 0) && PlotAt(0, 0).soil < 0, "the last crop spends the soil");
    // the shed's room
    Set(StockKey(0, 2), StockRoom() - Stock(0) + Stock(0, 2));
    Add(Key("supply", kGardenSoil), 1);
    FillSoil(0, 1, kGardenSoil);
    Plant(0, 1, 0);
    Set(key(1, "grow"), Need(0, kGardenSoil));
    expect(!Snip(0, 1) && PlotAt(0, 1).Ripe(), "a full shed leaves the buds on");
    // orders: grades
    Progress()->vars.erase(StockKey(0, 2));
    Set(StockKey(0, 1), 4);
    Set(StockKey(0, 2), 3);
    SetOrder(0, Order{0, 0, 5, 100, 0, 2});
    expect(!Deliver(0), "a Premium order takes no Standard");
    SetOrder(0, Order{0, 0, 3, 100, 0, 2});
    SetOrder(1, Order{1, 0, 4, 100, 0, 1});
    const auto kept_for = Reserved();
    expect(kept_for[0][2][0] == 3 && kept_for[0][1][0] == 4, "orders keep what they would take");
    const int before = quest::Game()->Money();
    expect(Deliver(1) && Stock(0, 1) == 0 && Stock(0, 2) == 3, "lowest grade that will do goes first");
    expect(quest::Game()->Money() == std::min(0xFFFF, before + 100), "and pays");
    SetOrder(0, Order{});
    // the day's turn
    Set("fame", 20);
    Set(Key("known", 0), 1);
    SetOrder(1, Order{1, 0, 2, 50, -1}); // (-1: late on any day; 0 would be an old save's)
    Set("day", 0);
    expect(Daily() >= 0 && Get("fame") == 15 && OrderAt(1).due >= Today() + 2, "a late order goes, costs fame, and a new one comes");
    SetOrder(2, Order{2, 0, 2, 50, 0});
    Set("day", 0);
    Daily();
    expect(OrderAt(2).due == Today() + 2, "an old save's order gets a date");
    // the laboratory, and an old save's plant
    Progress()->vars.clear();
    Add(Key("seed", 0), 1);
    Set(Key("own", kLaboratory), 1);
    Set(key(2, "strain"), 1);
    Set(key(2, "since"), Clock() - 10 * kTicksPerDay);
    expect(PlotAt(0, 2).soil == kGardenSoil && PlotAt(0, 2).Ripe(), "a v0.2 plant comes in Garden Soil, as grown as it was");
    Automate();
    expect(Stock(0, 1) > 0 && PlotAt(0, 2).soil < 0, "the laboratory cuts it (and the soil was for one crop)");
    for (const Customer &c : kCustomers) {
        expect(c.likes < kStrainCount && (c.rank < static_cast<int>(kRanks.size()) || &c == &kCustomers[kStranger]), "customers like a strain there is");
    }
    // mixing
    Progress()->vars.clear();
    Set(StockKey(3, 2), 2);
    expect(!Mix(3, 2, 0), "no mixing without a mixer");
    Add(Key("supply", kMint), 3);
    expect(Mix(3, 2, 0) && Mix(3, 2, 0) && !Mix(3, 2, 0) && Stock(3, 2, 1) == 2 && Supplies(kMint) == 1 && Stock(3) == 2, "a pouch and a mixer make a mixed pouch");
    expect(Price(3, 0, 2, 1) == Price(3, 0, 2) * 125 / 100, "a mixed pouch sells for more");
    OpenPouch(3, 2, 1);
    expect(Has(kGildaVision) && Has(kMoonwalk) && !Has(kMunchies) && Stock(3, 2, 1) == 1, "and gives both effects");
    Set(StockKey(1, 1, 1), 1);
    OpenPouch(1, 1, 1);
    expect(Has(kMoonwalk) && Effect2() == kNone && Get("effect.frames") == kEffectFrames * 3 / 2, "the same effect twice lasts longer");
    // effect orders, and samples
    Progress()->vars.clear();
    Set(StockKey(0, 1), 2);    // Norune Green: Munchies
    Set(StockKey(3, 0, 4), 1); // Sugared Queen's Kush, Rough: Munchies too, but too rough
    Set(StockKey(3, 2, 4), 1); // Sugared Queen's Kush, Premium
    Order want{1, 0, 3, 100, Today() + 2, 1, kMunchies};
    SetOrder(0, want);
    expect(Have(OrderAt(0)) == 3 && Reserved()[3][2][4] == 1, "an effect order takes any pouch with it, mixed ones too");
    expect(Deliver(0) && Stock(0) == 0 && Stock(3, 2, 4) == 0 && Stock(3, 0, 4) == 1, "and takes them");
    Set("fame", kRanks[1].fame);
    Set(Key("known", 2), 1);
    expect(!Orders(2) && (!Heard(2) || std::ranges::contains(Curious(), 2)), "a new customer wants a sample first");
    Set(StockKey(2, 0), 1); // what the Woodland Hunter likes, Rough
    Pouch offer;
    expect(SampleFor(2, offer) && offer.strain == 2 && GiveSample(2) && Won(2) && Stock(2) == 0, "what they like wins them");
    Set(StockKey(3, 0, 4), 0);
    expect(!GiveSample(3), "no sample without a spare pouch");
    // seeds from fishing, Back Floors and bosses
    Progress()->vars.clear();
    Set("unlucky.fish", 7);
    Caught();
    expect(Known(16) && Get(Key("seed", 16)) == 1, "the eighth catch brings the fishing strain at the latest");
    Set(Key("unlucky", 1), 24);
    Fallen(1, 0, false);
    expect(Owned("seed").size() == 1, "no seed for a front floor's top floors before the strain's floor");
    Set(Key("unlucky", 1), 24);
    Fallen(1, 0, true);
    expect(Known(17), "a Back Floor's strain on a Back Floor");
    BossBeaten(0);
    BossBeaten(0);
    expect(Get(Key("seed", 7)) == 2 && Known(7), "a boss guards two seeds of its dungeon's strain, once");
    // balance: a mixer pays for itself on every basic strain of its own town, Standard grade
    for (int m = 1; m < kMixes; m++) {
        const SupplyDef &mixer = kSupplies[kMixers[m - 1].supply];
        for (int s = 0; s < 7; s++) {
            if (kStrains[s].region == mixer.region) {
                expect(Price(s, mixer.region, 1, m) - Price(s, mixer.region, 1) > mixer.price, "a mixer pays for itself");
            }
        }
    }
    expect(std::ranges::any_of(kCrosses, [](const Cross &c) { return c.child == kCustomers[kStranger].likes && c.a == 11 && c.b == 14; }),
           "the finale's strain is bred as its note says");
    // the morning report and the finale
    Progress()->vars.clear();
    Set("earned", 500);
    Set("orders", 3);
    Set("fame", kRanks.back().fame);
    Daily();
    expect(Get("earned.morning") == 500 && Get("finale") == 1, "the morning reports, and the Green Genie's rank brings the finale");
    int finale = -1;
    for (int i = 0; i < kMostOrders; i++) {
        finale = OrderAt(i).customer == kStranger ? i : finale;
    }
    expect(finale >= 0 && OrderAt(finale).due == kNoHurry && !Heard(kStranger), "the stranger waits, and never orders otherwise");
    const int slow = Need(0, kGardenSoil);
    Add(StockKey(23, 3), 6);
    expect(Deliver(finale) && Get("finale") == 2 && Need(0, kGardenSoil) < slow, "the finale's lamp: a fifth quicker");
    Set("day", 0);
    Daily();
    for (int i = 0; i < kMostOrders; i++) {
        expect(OrderAt(i).customer != kStranger, "the finale comes once");
    }
    // crossbreeding
    Progress()->vars.clear();
    for (const auto &[plot, strain] : {std::pair{0, 0}, {1, 1}}) {
        Add(Key("supply", kGardenSoil), 1);
        FillSoil(0, plot, kGardenSoil);
        Add(Key("seed", strain), 1);
        Plant(0, plot, strain);
    }
    Set(key(0, "grow"), Need(0, kGardenSoil));
    Set(key(1, "grow"), Need(1, kGardenSoil) / 2);
    Set(Key("crossed", 18), 1);
    Harvest(0, 0);
    expect(!Known(18), "no hybrid while the neighbour is half grown");
    Add(Key("supply", kGardenSoil), 1);
    FillSoil(0, 0, kGardenSoil);
    Plant(0, 0, 0);
    Set(key(0, "grow"), Need(0, kGardenSoil));
    Set(key(1, "grow"), Need(1, kGardenSoil) * 8 / 10);
    Harvest(0, 0);
    expect(Known(18) && Get(Key("seed", 18)) == 1, "neighbours nearly ripe together breed their hybrid");
    for (const Cross &c : kCrosses) {
        expect(kStrains[c.child].dungeon == kCrossed && kStrains[c.child].price > std::max(kStrains[c.a].price, kStrains[c.b].price) / 2,
               "a hybrid is bred, and worth growing");
    }
    // the sprinklers
    Progress()->vars.clear();
    Add(Key("supply", kGardenSoil), 1);
    FillSoil(0, 0, kGardenSoil);
    Add(Key("seed", 0), 1);
    Plant(0, 0, 0);
    Set(key(0, "moist"), kThirsty);
    Automate();
    expect(PlotAt(0, 0).moist == kThirsty, "no sprinklers, no watering");
    Set(Key("own", kSprinklers), 1);
    Automate();
    expect(PlotAt(0, 0).moist >= kBandLow && PlotAt(0, 0).Perfect(), "sprinklers water just right");
    // the drying rack
    Progress()->vars.clear();
    Set(StockKey(0, 1), 7);
    expect(!Hang(0, 0, 1), "no hanging without a rack");
    Set(Key("own", kRack), 1);
    expect(Hang(0, 0, 1) && Stock(0, 1) == 2 && HungAt(0).count == 5 && !Hang(0, 0, 1), "a bundle of five on a hook, one bundle a hook");
    Set(StockKey(0, 3), 1);
    expect(!Hang(1, 0, 3) && !Hang(4, 0, 1), "no Heavenly on the rack, and four hooks at first");
    expect(TakeDown(0) && Stock(0, 1) == 7 && Stock(0, 2) == 0, "taken down early: as it was");
    Hang(0, 0, 1);
    Set(Key("rack.at", 0), Clock() + 1 - kDryTicks);
    expect(DryBundles() == 1 && TakeDown(0) && Stock(0, 2) == 5 && HungAt(0).strain < 0, "a day on the hook: a grade better");
    SetOrder(0, Order{0, 0, 2, 100, Today() + 2, 1});
    expect(!Hang(1, 0, 1) && Stock(0, 1) == 2, "what orders want stays in the pouches");
    const auto vars = Progress()->vars;
    expect(quest::LoadJson(quest::SaveJson()) && Progress()->vars == vars, "a save keeps it all");
    *Progress() = kept;
    g_toasts.clear();
    if (const int now = quest::Game()->Money(); now > money) {
        quest::Game()->SpendMoney(now - money);
    }
    std::fprintf(stderr, "green cloud check: %s\n", failed == 0 ? "ok" : "FAILED");
}

void Tests() {
    static bool done = false;
    if (done || g_frame < 90) { // (the town puts him down first)
        return;
    }
    done = true;
    if (std::getenv("KZ_GREEN_CHECK") != nullptr) {
        SelfCheck();
    }
    if (const char *commands = std::getenv("KZ_GREEN_CMD"); commands != nullptr) {
        std::istringstream all(commands);
        for (std::string one; std::getline(all, one, ';');) {
            Command(one);
        }
    }
}

// A seed maybe, from a monster's fall or a catch: one try in `odds`; a strain not found yet turns up by the `sure`th
// try at the latest, and first. `tries` counts them.
void Chance(std::vector<int> grow, const std::string &tries, int odds, int sure, const std::string &found) {
    if (grow.empty()) {
        return;
    }
    const bool new_one = std::ranges::any_of(grow, [](int s) { return !Known(s); });
    Add(tries, 1);
    if (Random(odds) != 0 && !(new_one && Get(tries) >= sure)) {
        return;
    }
    if (new_one) {
        std::erase_if(grow, [](int s) { return Known(s); });
    }
    const int s = grow[Random(static_cast<int>(grow.size()))];
    Set(tries, 0);
    Add(Key("seed", s), 1);
    Toast(LocalizeFormat(found, {kStrains[s].name}));
    Learn(s);
}

// A monster fallen on a floor (counted from 0) of a dungeon; back: on a Back Floor, where seeds come thrice as often.
void Fallen(int dungeon, int floor, bool back) {
    std::vector<int> grow;
    for (int s = 0; s < kStrainCount; s++) {
        if ((kStrains[s].dungeon == dungeon && floor + 1 >= kStrains[s].floor) || (back && kStrains[s].dungeon == kBackFloors)) {
            grow.push_back(s);
        }
    }
    Chance(grow, Key("unlucky", dungeon), back ? 10 : 30, 25, L("toast.found", "Found a rare seed: %1"));
}

// A dungeon's boss beaten, once: two seeds of its strains, one not found yet first, else its dearest.
void BossBeaten(int dungeon) {
    if (Get(Key("boss", dungeon)) != 0) {
        return;
    }
    Set(Key("boss", dungeon), 1);
    int best = -1;
    for (int s = 0; s < kStrainCount; s++) {
        if (kStrains[s].dungeon == dungeon && (best < 0 || (!Known(s) && Known(best)) || (Known(s) == Known(best) && kStrains[s].price > kStrains[best].price))) {
            best = s;
        }
    }
    if (best >= 0) {
        Add(Key("seed", best), 2);
        Toast(LocalizeFormat(L("toast.boss", "The boss guarded a pouch of seeds: %1 x2"), {kStrains[best].name}));
        Learn(best);
    }
}

// A fish caught (the fishing points went up).
void Caught() {
    std::vector<int> grow;
    for (int s = 0; s < kStrainCount; s++) {
        if (kStrains[s].dungeon == kFishing) {
            grow.push_back(s);
        }
    }
    Chance(grow, "unlucky.fish", 6, 8, L("toast.fish_seed", "Something tangled on the line: a seed of %1"));
}

// The planter he stands at (0 ..), -2 for Sage, -3 for the drying rack, -1 for none.
int Near() {
    const Site s = SiteHere();
    float      at[4] = {};
    Chara->GetPosition(at);
    const float to_sage = std::hypot(at[0] - s.sage_x, at[2] - s.sage_z);
    int         best = to_sage < 18.0f ? -2 : -1;
    float       nearest = std::min(to_sage, 18.0f);
    for (int k = 0; k < kProps; k++) { // -3 the rack, -4 the table, -5 the shed
        if (const Spot &p = g_spots[k]; Standing(k) && std::hypot(at[0] - p.x, at[2] - p.z) < std::min(nearest, kPropRoom[k] + 6.5f)) {
            nearest = std::hypot(at[0] - p.x, at[2] - p.z);
            best = -3 - k;
        }
    }
    for (int i = 0; i < Plots(); i++) {
        float x, z;
        PlotPlace(s, i, x, z);
        if (const float d = std::hypot(at[0] - x, at[2] - z); d < nearest) {
            nearest = d;
            best = i;
        }
    }
    return best;
}

// He walks round Sage and the planters (the town's collision doesn't know them).
void KeepOut(float x, float z, float radius) {
    float at[4] = {};
    Chara->GetPosition(at);
    const float dx = at[0] - x, dz = at[2] - z, d = std::hypot(dx, dz);
    if (d < radius && d > 0.01f) {
        Chara->SetPosition(x + dx / d * radius, at[1], z + dz / d * radius);
    }
}

} // namespace

// ---------------------------------------------------------------- hooks

// editloop.cpp, a town being loaded (its arenas are new).
void GreenCloudTownLoad() {
    g_models = g_ground_known = g_open = g_arrived = false;
    g_planting = g_panel = g_pour_moist = -1;
    g_rack_open = false;
    g_spots = {};
    g_talk.clear();
    if (RegionHere() >= 0) {
        LoadModels();
    }
}

// editloop.cpp, MainMode: a frame of walking in town. True while he should stand still (the ledger is open).
bool GreenCloudTown() {
    g_frame++;
    if (GameMode != ED_MODE_WALK || SaveData == nullptr || Chara == nullptr) {
        g_open = g_rack_open = false;
        g_panel = g_pour_moist = -1;
        return false;
    }
    Tests();
    EffectStep();
    if (RegionHere() < 0 || !Started()) {
        g_open = false;
        return false;
    }
    if (Get("intro") != 0) {
        if (Get("soilgift") == 0) { // a v0.1/v0.2 business: planters now take soil
            Set("soilgift", 1);
            Add(Key("supply", kGardenSoil), 6);
            Toast(L("toast.soilgift", "Sage left you six bags of Garden Soil: planters now need soil."));
        }
        Automate();
        const int added = Daily();
        if (!g_arrived) {
            g_arrived = true;
            Arrival();
        }
        if (added > 0) {
            Toast(LocalizeFormat(L("toast.new_orders", "New orders in the Green Ledger: %1"), {std::to_string(added)}));
        }
    }
    if (g_open) {
        LedgerInput();
        return true; // (the frame it closes too: its button isn't also his)
    }
    if (g_rack_open) {
        RackInput();
        return true;
    }
    if (g_panel >= 0) {
        PanelInput(RegionHere());
        if (g_panel >= 0) {
            ToolStep(RegionHere());
        } else {
            g_held = Held{};
        }
        return true;
    }
    const Site s = SiteHere();
    KeepOut(s.sage_x, s.sage_z, 5.0f);
    for (int i = 0; i < Plots(); i++) {
        float x, z;
        PlotPlace(s, i, x, z);
        KeepOut(x, z, 9.5f);
    }
    for (int k = 0; k < kProps; k++) {
        if (Standing(k)) {
            KeepOut(g_spots[k].x, g_spots[k].z, kPropRoom[k] * 0.8f);
        }
    }
    if (GamePad.Down(PAD_CROSS) != 0) {
        const int near = Near();
        if (near <= -3) { // he turns to it: the rack's hooks, the table's Mix page, the shed's pouches
            const Spot &p = g_spots[-3 - near];
            float       at[4] = {};
            Chara->GetPosition(at);
            Chara->SetRotation(0.0f, std::atan2(p.x - at[0], p.z - at[2]), 0.0f);
            if (near == -3) {
                g_rack_open = true;
            } else {
                g_open = g_by_sage = true;
                g_planting = -1;
                g_tab = near == -4 ? kMix : kStock;
            }
            ComMenuSePlay(MENU_SOUND_CONFIRM);
            return true;
        }
        if (near == -2) {
            MeetSage();
            ComMenuSePlay(MENU_SOUND_CONFIRM);
            return true;
        }
        if (near >= 0 && Get("intro") != 0) {
            float x, z;
            PlotPlace(s, near, x, z);
            OpenPanel(RegionHere(), near, x, z);
            ComMenuSePlay(MENU_SOUND_CONFIRM);
            return true;
        }
    }
    return false;
}

// editloop.cpp, the town's 3D pass, after the characters.
void GreenCloudDraw3D() {
    if (EdInteriorFlag != 0) {
        g_was_inside = true;
        return;
    }
    if (g_was_inside && ReadBGSync() == 0) { // a house used the texture blocks
        g_was_inside = false;
        if (RegionHere() >= 0) {
            LoadModels();
        }
    }
    if (GameMode == ED_MODE_WALK || GameMode == ED_MODE_FISHING) {
        DrawWings(Chara);
    }
    if (!g_models || g_was_inside || GeoramaMode() || !Showing()) {
        return;
    }
    const Site s = SiteHere();
    const int  plots = Plots();
    if (!g_ground_known) {
        g_ground_known = true;
        g_ground[0] = GroundUnder(s.sage_x, s.sage_z, s.top);
        for (int i = 0; i < plots; i++) {
            float x, z;
            PlotPlace(s, i, x, z);
            g_ground[1 + i] = GroundUnder(x, z, s.top);
        }
        FindSpots(s, g_ground[0]);
    }
    if (g_sage.loaded) {
        float at[4] = {};
        Chara->GetPosition(at);
        const bool   near = std::hypot(at[0] - s.sage_x, at[2] - s.sage_z) < 40.0f;
        const float  want = near ? std::atan2(at[0] - s.sage_x, at[2] - s.sage_z) : s.sage_yaw * 0.01745329f;
        static float yaw = 0.0f;
        yaw += std::remainder(want - yaw, 6.2831853f) * 0.08f;
        const int motion = g_open && !g_talk.empty() ? 3 : 0; // talk, idle
        if (g_sage.chara.motion_no != motion) {
            g_sage.chara.SetMotion(motion, 4);
        }
        g_sage.chara.SetPosition(s.sage_x, g_ground[0], s.sage_z);
        g_sage.chara.SetRotation(0.0f, yaw, 0.0f);
        g_sage.chara.Step();
        TexManager.ReloadTexture(Vif1Packet, kSageBlock);
        g_sage.chara.Draw();
    }
    TexManager.ReloadTexture(Vif1Packet, kGardenBlock);
    const int   region = RegionHere();
    const float bed_yaw = s.yaw * 0.01745329f;
    if (const Spot &t = g_spots[kPropTable]; Standing(kPropTable) && g_table.loaded) {
        DrawModel(g_table, t.x, t.ground, t.z, 0.0f, t.yaw, 1.0f);
    }
    if (const Spot &h = g_spots[kPropShed]; Standing(kPropShed) && g_shed.loaded) {
        DrawModel(g_shed, h.x, h.ground, h.z, 0.0f, h.yaw, 1.0f);
    }
    if (const Spot &r = g_spots[kPropRack]; Standing(kPropRack) && g_rack.loaded) {
        DrawModel(g_rack, r.x, r.ground, r.z, 0.0f, r.yaw, 1.0f);
        // the bundles, hung upside down, browning as they dry (the hooks as tools/make_models.py prints them)
        constexpr std::array<int, 8> kHookAt = {2, 3, 4, 5, 1, 6, 0, 7};
        for (int i = 0; i < Hooks() && g_bud.loaded; i++) {
            const Hung h = HungAt(i);
            if (h.strain < 0) {
                continue;
            }
            const float local[3] = {-3.85f + 1.1f * static_cast<float>(kHookAt[i]), 7.1f, 0.0f}, at0[3] = {r.x, r.ground, r.z};
            float       at[3];
            Turn(local, 0.0f, r.yaw, at0, at);
            const float d = h.dry;
            g_bud.chara.ambient_offset[0] = kStrains[h.strain].glow[0] * 0.4f * (1.0f - d) + 10.0f * d;
            g_bud.chara.ambient_offset[1] = kStrains[h.strain].glow[1] * 0.4f * (1.0f - d) - 18.0f * d;
            g_bud.chara.ambient_offset[2] = kStrains[h.strain].glow[2] * 0.4f * (1.0f - d) - 28.0f * d;
            for (int b = 0; b < 3; b++) { // a bunch of three, tied at the hook
                const float side = (static_cast<float>(b) - 1.0f) * 0.32f, sway = 0.06f * std::sin(static_cast<float>(g_frame) * 0.03f + static_cast<float>(i));
                const float bunch[3] = {side, -0.15f * static_cast<float>(b % 2), 0.25f * static_cast<float>(b % 2)};
                float       hang[3];
                Turn(bunch, 0.0f, r.yaw, at, hang);
                g_bud.chara.SetScale(1.05f, 1.05f, 1.05f);
                g_bud.chara.SetPosition(hang[0], hang[1], hang[2]);
                g_bud.chara.SetRotation(3.14159f + sway, r.yaw + static_cast<float>(i + b), side * 0.5f);
                g_bud.chara.Draw();
            }
        }
    }
    for (int i = 0; i < plots; i++) {
        float x, z;
        PlotPlace(s, i, x, z);
        const float ground = g_ground[1 + i];
        if (g_bed.loaded) {
            DrawModel(g_bed, x, ground, z, 0.0f, bed_yaw, 1.0f);
        }
        if (Level(kSprinklers) > 0 && g_sprinkler.loaded) { // in its back left corner, the rose over the soil
            const float corner[3] = {-4.9f, 0.0f, -4.9f}, at0[3] = {x, ground, z};
            float       at[3];
            Turn(corner, 0.0f, bed_yaw, at0, at);
            DrawModel(g_sprinkler, at[0], at[1], at[2], 0.0f, bed_yaw - 0.785f, 1.0f);
        }
        const Plot p = PlotAt(region, i);
        // the soil, risen as it is poured in, darker the damper it is
        const float fill = p.soil >= 0 ? 1.0f : g_panel == i ? g_fill : 0.0f;
        if (fill > 0.0f && g_soil.loaded) {
            const int   moist = g_panel == i && g_pour_moist >= 0 ? g_pour_moist : p.moist;
            const float damp = std::clamp(static_cast<float>(moist) / kFull, 0.0f, 1.0f);
            for (int k = 0; k < 3; k++) {
                g_soil.chara.ambient_offset[k] = 14.0f - 52.0f * damp;
            }
            DrawModel(g_soil, x, ground - 2.4f * (1.0f - fill), z, 0.0f, bed_yaw, 1.0f);
        }
        if (g_panel == i) {
            DrawTool(x, ground, z);
        }
        if (p.strain < 0) {
            continue;
        }
        const int stage = p.grown >= 1.0f ? 2 : p.grown >= 0.4f ? 1
                                                                : 0;
        Model    &m = g_plants[stage];
        if (!m.loaded) {
            continue;
        }
        // Within a stage it keeps growing toward the next one's size.
        const float within = stage == 2 ? 1.0f : stage == 1 ? 0.8f + 0.5f * (p.grown - 0.4f) / 0.6f
                                                            : 1.1f + 0.7f * p.grown / 0.4f;
        const bool thirsty = p.Thirsty();
        for (int k = 0; k < 3; k++) {
            m.chara.ambient_offset[k] = thirsty ? -28.0f : kStrains[p.strain].glow[k] * (stage == 2 ? 0.3f : 0.2f);
        }
        m.chara.SetScale(within, within, within);
        m.chara.SetPosition(x, ground + 2.7f * (1.0f - within), z); // (its roots are 2.7 up, in the soil)
        const float sway = 0.03f * std::sin(static_cast<float>(g_frame) * 0.02f + static_cast<float>(i));
        const float yaw = static_cast<float>(i) * 1.3f;
        m.chara.SetRotation(thirsty ? 0.22f : sway, yaw, thirsty ? 0.12f : 0.0f); // (thirsty: it droops)
        m.chara.Draw();
        if (stage == 2 && g_bud.loaded) { // the buds still on it; the next to be cut swells while the shears are out
            for (int b = p.cut; b < std::min(p.Buds(), static_cast<int>(kBudSpots.size())); b++) {
                float at[3];
                BudPlace(x, ground, z, yaw, b, at);
                const bool  next = g_panel == i && b == p.cut;
                const float size = kBudSpots[b][3] * (next ? 1.12f + 0.08f * std::sin(static_cast<float>(g_frame) * 0.2f) : 1.0f);
                for (int k = 0; k < 3; k++) {
                    g_bud.chara.ambient_offset[k] = kStrains[p.strain].glow[k] * 0.5f + (next ? 26.0f : 0.0f);
                }
                DrawModel(g_bud, at[0], at[1], at[2], 0.0f, yaw + static_cast<float>(b), size);
            }
        }
    }
    DrawSnip();
}

// editloop.cpp, the town's 2D pass.
void GreenCloudDraw() {
    if (SaveData == nullptr || EdInteriorFlag != 0 || (GameMode != ED_MODE_WALK && GameMode != ED_MODE_FISHING)) {
        return;
    }
    static int points = -1; // (here: the town's 2D pass runs while fishing, its walking frame doesn't)
    if (GameMode == ED_MODE_FISHING && Get("intro") != 0) {
        if (points >= 0 && SaveData->GetFishingPoint() > points) {
            Caught();
        }
        points = SaveData->GetFishingPoint();
    } else {
        points = -1;
    }
    DrawEffect();
    if (GameMode == ED_MODE_WALK && Showing()) {
        if (g_open) {
            g_talk.empty() ? DrawLedger() : DrawTalk();
        } else if (g_rack_open) {
            DrawRack();
        } else if (g_panel >= 0) {
            DrawPanel(RegionHere());
        } else if (const int near = Near(); near != -1 && (near == -2 || Get("intro") != 0)) {
            const Plot  p = near >= 0 ? PlotAt(RegionHere(), near) : Plot{};
            std::string text = near == -2   ? L("prompt.sage", "{cross} Talk to Sage")
                               : near == -3 ? LocalizeFormat(L("prompt.rack", "{cross} Drying rack:  %1 dry"), {std::to_string(DryBundles())})
                               : near == -4 ? L("prompt.table", "{cross} Mixing table")
                               : near == -5 ? L("prompt.shed", "{cross} Storage shed")
                                            : LocalizeFormat(L("prompt.tend", "{cross} Tend:  %1"), {PlotState(p)});
            ui::Label(text, ui::ColorWhite, ui::Alignment::Center, true, 0.7f).Draw(320, 396, 0x78);
        }
    }
    DrawToasts(g_open && g_talk.empty() ? 0 : g_panel >= 0 || g_rack_open ? 392 : 40);
}

// dun/gameloop.cpp, a dungeon floor's 2D pass: rare seeds on fallen monsters, and the effects.
void GreenCloudDungeon() {
    static int floor_before = -1, alive_before = 0;
    if (SaveData == nullptr || UserStatus == nullptr || NowMonstorUnit == nullptr || quest::Game() == nullptr) {
        return;
    }
    g_frame++;
    Tests();
    const int dungeon = selectMapNo, floor = UserStatus->cur_floor, here = dungeon * 1000 + floor, alive = NowMonstorUnit->alive_count;
    if (here == floor_before && alive < alive_before && Get("intro") != 0 && dungeon >= 0 && dungeon < 7) {
        for (int kill = 0; kill < std::min(3, alive_before - alive); kill++) { // (more at once is the floor being cleared away)
            Fallen(dungeon, floor, NowMonstorUnit->back_dungeon != 0);
        }
        // shortcut: the boss is taken as the last floor's monsters all down (each dungeon's last floor is its boss's,
        // as the floor board names them); not yet seen in a real boss fight, only through the "boss" test command.
        if (alive == 0 && floor + 1 >= maxFloorTbl__3[dungeon] && NowMonstorUnit->back_dungeon == 0) {
            BossBeaten(dungeon);
        }
    }
    floor_before = here;
    alive_before = alive;

    if (BtEventMode != 0) {
        return;
    }
    EffectStep();
    DrawWings(&CharaMain);
    DrawEffect();
    DrawToasts(60);
}

// ebattle.cpp and dun/movechara.cpp: the left stick as the effect leaves it.
void GreenCloudStick(float *x, float *y) {
    static float slide_x = 0.0f, slide_y = 0.0f;
    if (Has(kHeavyCloud)) {
        *x *= 0.55f, *y *= 0.55f;
    }
    if (Has(kMoonwalk)) { // he keeps going the way he was, and turns late
        slide_x += (*x - slide_x) * 0.035f, slide_y += (*y - slide_y) * 0.035f;
        *x = std::abs(slide_x) < 0.02f ? 0.0f : slide_x;
        *y = std::abs(slide_y) < 0.02f ? 0.0f : slide_y;
        return;
    }
    slide_x = *x, slide_y = *y;
}

// randomitem.cpp: how big dropped Gilda is drawn.
float GreenCloudCoin() {
    return Has(kGildaVision) ? 3.0f : 1.0f;
}

// itembombeffect.cpp: how many HP more food gives.
int GreenCloudFood() {
    return Has(kMunchies) ? 30 : 0;
}

// dngstatusdata.cpp: how much faster water runs out.
float GreenCloudThirst() {
    return (Has(kCosmicThirst) ? 2.0f : 1.0f) * (Has(kHeavyCloud) ? 0.5f : 1.0f);
}

// dun/gameloop.cpp: the Gilda just picked up on a floor.
int GreenCloudGilda(int gilda) {
    return Has(kGildaVision) ? gilda * 3 / 2 : gilda;
}

} // namespace dc::game
