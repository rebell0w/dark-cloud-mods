// Fishing Overhaul mod. Hooked fish fight back: a tension meter, runs to steer against, a line that can snap.
// Which fish swim at a spot changes with the time of day (and the weather and season, with those mods on), each
// fishing spot has a rare legend, and a fish guide (triangle at a fishing spot) keeps what you have caught.
// Everything about the fish is data: data\fishing.json changes it (mods\MODDING_GUIDE.md, "Fishing").
// Hooks: game/fishing.cpp (which fish swim), game/ebattle.cpp (the fight, the guide, the catch), game/editloop.cpp
// (drawing). The guide's record lives in the save slot's spare bytes, before Companions of Terra's.

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <map>
#include <span>
#include <unordered_map>
#include <string>
#include <vector>

#include "battlemenu/internal.hpp"
#include "character.hpp"
#include "dataread.hpp"
#include "frameattr.hpp"
#include "texture.hpp"
#include "dun/gameloop.hpp"
#include "dungeonmap.hpp"
#include "monstorunit.hpp"
#include "mglib.hpp"
#include "render/draw2d.hpp"
#include "render/gs_state.hpp"
#include "snd.hpp"
#include "sound_effect.h"
#include "clsmes.hpp"
#include "dialog/framework.hpp"
#include "data/data_read.hpp"
#include "ebattle.hpp"
#include "edit.hpp"
#include "editloop3.hpp"
#include "dataalloc.hpp"
#include "editloop.hpp"
#include "collision.hpp"
#include "editarea.hpp"
#include "editground.hpp"
#include "frame.hpp"
#include "framevu1.hpp"
#include "mapparts.hpp"
#include "mathutil.hpp"
#include "vector3.hpp"
#include "render/draw3d.hpp"
#include "fish.hpp"
#include "fishing.hpp"
#include "fishing_race.hpp"
#include "gamepad.hpp"
#include "itemdata.hpp"
#include "localize/localize.hpp"
#include "menu_draw.hpp"
#include "npcharacter.hpp"
#include "dngstatusdata.hpp"
#include "main.hpp"
#include "editmapscript.hpp"
#include "savedata.hpp"
#include "text/gametext.hpp"
#include "ui/framework.hpp"

namespace dc::game {

// What the Seasons mod says (0 spring .. 3 winter), or -1 without it. patches\with\Seasons fills it in.
int FishingSeason() {
    return -1;
}

// What the Weather mod says (0 clear, 1 rain, 2 storm, 3 snow, 4 sand), or -1 without it. patches\with\Weather.
int FishingWeather() {
    return -1;
}

// The Companions of Terra companion at Toan's side (its roster number: 0 dog, 1 owl, 2 hare, 3 cat, 4 fox, 5 bot,
// 6 familiar, 7 dragon), or -1 without that mod. patches\with\Companions of Terra fills it in.
int FishingPet() {
    return -1;
}

// How many of a Georama Plus part (by its name, e.g. "fishdock") stand in town `town`, or 0 without that mod.
// patches\with\Georama Plus fills it in.
int FishingGeoramaParts(int town, const char *name) {
    (void)town, (void)name;
    return 0;
}

namespace {

using Json = nlohmann::json;
using namespace dc::localize;

constexpr int kHarbour = 19;      // MapNo of Queens' harbour (gedit/s09)
constexpr int kYellowDrops = 23;  // MapNo of Yellow Drops outside the Moon Factory (gedit/s13): the yellow lake

// v0.9: Queens is the anglers' town. The good tackle and every boat are sold only there; simple tackle anywhere.
constexpr int kSimplePrice = 500;
bool InQueens() {
    return MapNo == TOWN_QUEENS || MapNo == kHarbour;
}
bool SoldHere(int price) {
    return price <= kSimplePrice || InQueens();
}

constexpr int kBaits = FISH_FOOD_KIND_COUNT; // esa_info's order
constexpr int kMaxFish = 64;                 // the guide's records have room for this many (46 + 18)
constexpr int kSlots = 6;                    // CFish Fish[6]

constexpr std::array<const char *, kBaits> kBaitNames = {"Evy",         "Mimi",          "Prickly",     "Throbbing Cherry",
                                                         "Gooey Peach", "Bomb Nuts",     "Poisonous Apple", "Mellow Banana",
                                                         "Carrot",      "Potato Cake",   "Minon",       "Battan",
                                                         "Petite Fish"};
constexpr std::array<const char *, 4> kTimes = {"day", "evening", "night", "morning"}; // ED_TIME_* order
constexpr std::array<const char *, 5> kWeathers = {"clear", "rain", "storm", "snow", "sand"};
constexpr std::array<const char *, 4> kSeasons = {"spring", "summer", "autumn", "winter"};

struct FishDef {
    std::string                 name;
    int                         model = -1;      // the game's fish kind whose model and name it borrows (0-17)
    float                       model_size = 20; // the size its model shows at scale 1
    float                       usual = 10, largest = 20;
    int                         points_min = 10, points_max = 30;
    std::array<float, kBaits>   bait{};
    float                       fight = 0.3f; // 0 a minnow .. 1 a legend
    bool                        legend = false;
    std::array<float, 3>        tint{};       // light added to its model when held up (a kind of its own from a borrowed model)
    float                       magic = 0.0f; // 0..1: a rod with less magic cannot hold it
    float                       heft = 12.0f; // kg at 100cm; weight grows with the cube of the length
    int                         rarity = -1;  // kRarities; -1: from how often it swims (Rarity())
};

struct Spawn {
    int                  fish = -1;
    float                weight = 1;
    std::array<float, 4> time{1, 1, 1, 1};
    std::array<float, 5> weather{1, 1, 1, 1, 1};
    std::array<float, 4> season{1, 1, 1, 1};
    std::array<float, 2> tide{1, 1}; // low, high (sea spots: Tide())
    float                full_moon = 1; // at night under a full moon (Moon())
    int                  boat = 0;      // the boat it needs (1 Rowboat .. 5 Deep-Sea Vessel), at Queens' sea
};

// v0.7: a fish's rarity, as the Master Angler design has them (its share of the bites).
constexpr int                               kRarities = 6;
constexpr std::array<const char *, kRarities> kRarityNames = {"Common", "Uncommon", "Rare", "Exceptional", "Legendary", "Mythical"};

// v0.7: the tackle box (kept apart from the game's bag): a reel, line, hook and float go on the rod.
enum GearKind { kReel = 0, kLine, kHook, kFloat, kGearKinds };
constexpr std::array<const char *, kGearKinds> kGearKindNames = {"reel", "line", "hook", "float"};
constexpr int                                  kMaxGear = 8; // of each kind (a byte of bits each in the save)
struct Gear {
    std::string name;
    int         kind = kReel;
    int         price = 0;          // fishing points; -1: only a prize
    float       line = 1.0f;        // times the rod's line strength
    float       reel = 1.0f;        // times its reel speed
    float       sensitivity = 0.0f; // added
    float       control = 0.0f;     // added
    float       magic = 0.0f;       // added
    float       hold = 0.0f;        // a hook: 0..1, a fish must run that much further to throw it
    float       size = 0.0f;        // a hook: -1..1, smaller or bigger fish take it
    float       deep = 0.0f;        // a float: 0..1, set deeper: the strong fighters bite more, the small ones less
};

// v0.7: boats, at Queens: each reaches further out (its fish need it), one more fish swims, and bigger ones.
struct Boat {
    std::string name;
    int         price = 0;   // fishing points
    int         kinds = 0;   // kinds of fish caught before it is sold
    int         legends = 0; // legends caught before it is sold
    float       size = 0.0f; // 0..1 toward a fish's largest
};

// v0.7: a legend fights in stages, like a boss: when its strength falls to `at` it rallies.
struct Stage {
    float       at = 0.5f;
    std::string text;
    float       strength = 1.2f; // its pull times this from now on
    float       rally = 0.2f;    // strength it gets back
};

// Where a spot of the mod's own is ("place" in fishing.json): in a town, by the water. The towns' own five spots
// (0-4) have their boards; a placed one starts with {circle} where the angler stands (data/gedit/fishing/spot.stb).
struct Place {
    int                  town = -1;              // MapNo: 0 Norune, 1 Matataki, 2 Queens, 3 Muska Lacka, 4 the Moon Factory, 23 Yellow Drops
    std::array<float, 4> angler{};               // where he stands: x, y, z, and facing (radians)
    std::array<float, 4> fish_area{};            // where the fish swim: min x, min z, max x, max z
    std::array<float, 2> water{-13.0f, -45.0f}; // the water's level near and far, below the angler (the towns': -13, -30 to -45)
    float                radius = 30.0f;         // how near his place Cross starts fishing
    bool                 river = false;          // anywhere on the bank of this town's Georama rivers: angler, fish_area and
                                                 // water are found where he stands
    bool                 shore = false;          // v0.9: anywhere on the bank of the town's own water (a canal, a lake) at
    float                level = 0.0f;           // this height, inside fish_area: where he stands and the fish swim is found there
    std::vector<int>     joins;                  // spots in a pond (Georama lake) a river reaching it shares its fish with
};

struct Spot {
    std::string        name;
    int                count = 4;
    int                rain_bonus = 0; // one more fish in the rain
    std::vector<Spawn> fish;
    Place              place;
};

// A rod it can grow into, as Dark Cloud's weapons build up: at this +level, once that fish is caught (-1: any).
struct Evolve {
    int rod = -1;
    int level = 5;
    int fish = -1;
};

struct Rod {
    std::string         name;
    int                 price = 0;          // fishing points; -1: not sold (it only grows from another rod)
    float               line = 1.0f;        // how much strain the line takes (the first rod's is 1)
    float               reel = 1.0f;        // how fast it reels in
    float               sensitivity = 0.2f; // 0..1: a wider moment to strike, and the nibble shows
    float               control = 0.0f;     // 0..1: a fish's runs pull less
    float               magic = 0.0f;       // 0..1: holds fish with this much magic
    std::vector<Evolve> evolves;
};

struct Lure {
    std::string                        name;
    float                              legend = 1.0f; // a legend's odds times this
    float                              size = 0.0f;   // 0..1: how far toward its largest size a fish grows
    float                              points = 1.0f; // fishing points times this
    std::vector<std::pair<int, float>> fish;          // these fish's odds times this
};

// A goal and what reaching it gives, once (the save keeps which were given).
struct Prize {
    std::string goal = "kinds"; // kinds, legends, catches, fish, all
    int         count = 1;
    int         fish = -1; // goal "fish": this one
    int         item = 0;  // a game item number
    int         lure = -1;
    int         rod = -1;
    int         points = 0; // fishing points
    int         gear = -1;  // v0.7: a piece of tackle (its number in "gear")
};

struct Rank {
    std::string name;
    int         kinds = 0;    // kinds of fish caught to reach it (more than the guide has: all of them)
    int         legends = 0;  // v0.7: legends caught
    int         contests = 0; // v0.7: contests won
    int         points = 0;   // v0.7: fishing points given on reaching it
};

constexpr int kMaxRods = 12, kMaxLures = 16, kMaxPrizes = 32, kRodLevels = 5;

// A rare colouring: the fish shows tinted when held up, gives more points, and races a tenth better.
struct Mutation {
    std::string          name;
    float                chance = 0.005f; // of each fish landed
    std::array<float, 3> tint{};          // light added to the fish (0-255 each)
    float                points = 2.0f;   // fishing points times this
};

// Something that is not a fish: it takes the bait now and then. It replaces the catch.
struct OddCatch {
    std::string name;
    float       chance = 0.01f; // of each bite
    int         spot = -1;      // -1: anywhere
    int         item = 0;       // a game item number it gives (it needs room in the bag)
    int         points = 0;
    bool        rumour = false; // tells the rumour of a legend not caught yet
};

// The aquarium's five racing figures, as Dark Cloud 2 has them.
constexpr int                            kStats = 5;
constexpr std::array<const char *, kStats> kStatNames = {"boost", "endurance", "tenacity", "stamina", "battle"};

// A bait fed to a fish of the aquarium: what it raises, how much it grows the fish.
struct Food {
    std::array<int, kStats> stat{};
    int                     growth = 1;
    bool                    swap_sex = false; // Dark Cloud 2's carrot
};

// A class of fish race: rival fish around `level` in each figure; won once, the next class opens.
struct RaceClass {
    std::string              name;
    int                      level = 25;
    int                      points = 100; // to the winner
    int                      item = 0;     // to its first winner
    std::vector<std::string> rivals;       // whose fish race
};

// A fishing contest at a spot: `catches` fish landed while it runs, scored by `goal`, against rivals.
struct Contest {
    std::string                                  name;
    int                                          spot = 0;
    std::array<float, 4>                         time{1, 1, 1, 1}; // open at these times of day (more than 0)
    std::string                                  goal = "biggest";  // biggest, length, points, rare
    int                                          catches = 5;
    std::vector<std::pair<std::string, float>>   rivals;            // name, skill 0..1
    int                                          item = 0;          // to its first winner
    int                                          points = 200;      // to each winner
    int                                          needs = 0;         // other contests won before it opens
};

// A villager's request: catch them this fish (at least this big; this colouring, hour or spot if given).
struct Quest {
    std::string giver;
    std::string text;      // what they say
    int         fish = 0;
    int         min_cm = 0;
    int         colour = -1;
    int         time = -1; // kTimes order
    int         spot = -1;
    int         item = 0;
    int         points = 0;
    int         after = -1; // a quest done before this one is offered
    int         town = -1, villager = -1; // who to talk to about it (the dialog framework's map and villager numbers)
};

// The towns' villagers by name (the game's own list, gedit.system.editsys 1000 + 100 * town + villager): a request's
// giver named here is asked about in town, unless the request gives "town" and "villager" itself.
struct Villager {
    const char *name;
    int         town, villager;
};
constexpr Villager kVillagers[] = {
    {"Claude", 0, 1},  {"Komacho", 0, 2}, {"Macho", 0, 3},       {"Hag", 0, 4},          {"Pike", 0, 5},      {"Paige", 0, 6},
    {"Carl", 0, 7},    {"Alnet", 0, 8},   {"Gina", 0, 9},        {"Laura", 0, 10},       {"Gaffer", 0, 11},   {"Renee", 0, 12},
    {"Mayor", 0, 13},  {"Bunbuku", 1, 1}, {"Kululu", 1, 2},      {"Cacao", 1, 3},        {"Couscous", 1, 4},  {"Gob", 1, 5},
    {"Mr. Mustache", 1, 6}, {"Pao", 1, 7}, {"Kye", 1, 8},        {"Momo", 1, 9},         {"Ro", 1, 10},       {"Annie", 1, 11},
    {"Jack", 2, 0},    {"Ruty", 2, 1},    {"Lana", 2, 2},        {"Suzy", 2, 3},         {"Joker", 2, 4},     {"Basker", 2, 5},
    {"King", 2, 6},    {"Stu", 2, 7},     {"Jake", 2, 8},        {"Yaya", 2, 9},         {"Wilder", 2, 10},   {"Sam", 2, 11},
    {"Phil", 2, 12},   {"Chief Bonka", 3, 0}, {"Jibubu", 3, 1},  {"Zabo", 3, 2},         {"Mikara", 3, 3},    {"Nagita", 3, 4},
    {"Devia", 3, 5},   {"Enga", 3, 6},    {"Brooke", 3, 7},      {"Gron", 3, 8},         {"Toto", 3, 9},      {"Gosuke", 3, 10},
    {"Amuleo", 4, 0},  {"Gotch", 4, 1},   {"Tomahon", 4, 2},     {"Boon", 4, 3},
};
constexpr std::array<const char *, 5> kTownNames = {"Norune", "Matataki", "Queens", "Muska Lacka", "Yellow Drops"};

void FindVillager(Quest &q) {
    for (const Villager &v : kVillagers) {
        if (q.giver == v.name) {
            q.town = v.town;
            q.villager = v.villager;
            return;
        }
    }
}

constexpr int kMaxMutations = 7, kMaxOdd = 32, kMaxClasses = 4, kMaxContests = 8, kMaxTank = 10, kMaxQuests = 32;

struct Data {
    bool                  fights = true;
    std::vector<FishDef>  fish;
    std::vector<Spot>     spots;
    std::vector<Rod>      rods;
    std::vector<Lure>     lures;
    std::vector<Prize>    prizes;
    std::vector<Rank>     ranks;
    std::vector<Mutation> mutations;
    std::vector<OddCatch> odd;
    std::array<Food, kBaits> foods{};
    std::vector<RaceClass> races;
    std::vector<Contest>  contests;
    int                   tank = kMaxTank; // fish the aquarium holds
    std::array<int, kRodLevels> rod_levels{10, 30, 60, 100, 160}; // a rod's experience for +1 .. +5
    std::vector<Quest>    quests;
    std::vector<Gear>     gear;   // v0.7
    std::vector<Boat>     boats;  // v0.7
    std::vector<Stage>    stages; // v0.7: every legend's
    std::uint64_t         generation = ~0ull;
};

// ---------------------------------------------------------------- the game's own fish (fish.cpp's table)

FishDef Retail(const char *name, int kind, float model_size, float usual, float largest, int fp0, int fp1,
               std::array<float, kBaits> bait, float fight) {
    FishDef f;
    f.name = name;
    f.model = kind;
    f.model_size = model_size;
    f.usual = usual;
    f.largest = largest;
    f.points_min = fp0;
    f.points_max = fp1;
    f.bait = bait;
    f.fight = fight;
    return f;
}

FishDef Legend(const char *name, const FishDef &like, float usual, float largest, int fp0, int fp1, int bait) {
    FishDef f = like;
    f.name = name;
    f.usual = usual;
    f.largest = largest;
    f.points_min = fp0;
    f.points_max = fp1;
    f.bait = {};
    f.bait[bait] = 1.0f; // a legend takes one bait only
    f.fight = 1.25f; // tested: a careful angler lands a usual one nearly always, a record one about two times in three
    f.legend = true;
    return f;
}

Prize Pz(const char *goal, int count, int item, int lure = -1, int rod = -1, int fish = -1) {
    Prize p;
    p.goal = goal;
    p.count = count;
    p.item = item;
    p.lure = lure;
    p.rod = rod;
    p.fish = fish;
    return p;
}

Spawn Sp(int fish, float weight, std::array<float, 4> time = {1, 1, 1, 1}, std::array<float, 5> weather = {1, 1, 1, 1, 1},
        std::array<float, 4> season = {1, 1, 1, 1}) {
    return Spawn{fish, weight, time, weather, season};
}

// ---------------------------------------------------------------- v0.4: more kinds of fish, rods that grow, quests

// A kind of fish of its own, drawn with a game fish's model and tinted.
FishDef Kind(const char *name, int model, float model_size, float usual, float largest, int fp0, int fp1,
             std::array<float, kBaits> bait, float fight, std::array<float, 3> tint, float magic = 0.0f, float heft = 12.0f) {
    FishDef f = Retail(name, model, model_size, usual, largest, fp0, fp1, bait, fight);
    f.tint = tint;
    f.magic = magic;
    f.heft = heft;
    return f;
}

FishDef Tinted(FishDef f, std::array<float, 3> tint, float magic = 0.0f, float fight = 0.0f) {
    f.tint = tint;
    f.magic = magic;
    if (fight > 0.0f) {
        f.fight = fight;
    }
    return f;
}

// Fish 23-54: 24 kinds and 8 legends, after the Master Angler design: each town's waters get their own.
void MoreFish(Data &d) {
    //                    Evy Mimi Pric Cher Peac Bomb Appl Bana Carr Cake Mino Batt Peti
    constexpr std::array<float, kBaits> kWorm = {1, .5f, 0, .2f, 0, 0, 0, .2f, 0, 0, .3f, .3f, 0};
    constexpr std::array<float, kBaits> kBug = {0, 1, .5f, .2f, .2f, 0, 0, 0, 0, .3f, .6f, .6f, 0};
    constexpr std::array<float, kBaits> kFruit = {0, 0, .3f, 1, .6f, .2f, 0, .6f, 0, .3f, 0, 0, 0};
    constexpr std::array<float, kBaits> kMeat = {.3f, 0, 0, 0, 0, .3f, 0, 0, 0, .5f, .3f, .3f, 1};
    constexpr std::array<float, kBaits> kOdd = {0, 0, 0, 0, .3f, 1, .5f, 0, .3f, 0, 0, 0, 0};
    d.fish.push_back(Kind("Pond Perch", 0, 17.0f, 9, 18, 15, 40, kWorm, 0.25f, {0, 40, 10}));                   // 23
    d.fish.push_back(Kind("Reed Gobbler", 1, 19.5f, 8, 15, 12, 30, kBug, 0.20f, {30, 40, 0}));                  // 24
    d.fish.push_back(Kind("Mud Nonky", 2, 25.5f, 9, 20, 10, 30, kWorm, 0.20f, {40, 20, 0}, 0.0f, 14.0f));       // 25
    d.fish.push_back(Kind("Spring Minnow", 12, 15.0f, 4, 8, 8, 20, kBug, 0.08f, {0, 40, 70}, 0.0f, 8.0f));      // 26
    d.fish.push_back(Kind("Glimmer Gummy", 6, 20.0f, 6, 12, 40, 90, kFruit, 0.20f, {70, 70, 110}, 0.3f));       // 27
    d.fish.push_back(Kind("Rapid Trout", 10, 20.0f, 9, 18, 40, 90, kBug, 0.45f, {60, 60, 70}, 0.0f, 10.0f));    // 28
    d.fish.push_back(Kind("Mossy Baku", 4, 28.0f, 9, 17, 15, 45, kWorm, 0.30f, {0, 60, 10}));                   // 29
    d.fish.push_back(Kind("Stream Piccoly", 11, 20.0f, 6, 12, 20, 45, kBug, 0.25f, {0, 30, 50}));               // 30
    d.fish.push_back(Kind("Owl-eye Den", 15, 20.0f, 8, 18, 30, 70, kMeat, 0.35f, {50, 30, 60}));                // 31
    d.fish.push_back(Kind("Waterfall Kaji", 3, 35.4f, 12, 22, 35, 80, kMeat, 0.50f, {0, 30, 60}));              // 32
    d.fish.push_back(Kind("Lantern Niler", 7, 20.0f, 6, 11, 60, 120, kFruit, 0.25f, {110, 80, 0}, 0.5f));       // 33
    d.fish.push_back(Kind("Bamboo Bon", 12, 15.0f, 6, 11, 15, 35, kWorm, 0.15f, {40, 70, 0}));                  // 34
    d.fish.push_back(Kind("Peanut Gummy", 6, 20.0f, 6, 12, 15, 40, kFruit, 0.15f, {70, 45, 10}));               // 35
    d.fish.push_back(Kind("Harbor Bream", 0, 17.0f, 10, 20, 25, 55, kMeat, 0.35f, {60, 60, 60}));               // 36
    d.fish.push_back(Kind("Reef Hamahama", 13, 21.0f, 10, 20, 40, 85, kMeat, 0.45f, {110, 20, 10}));            // 37
    d.fish.push_back(Kind("Deep Kaji", 3, 35.4f, 14, 26, 50, 100, kMeat, 0.60f, {0, 0, 60}, 0.0f, 15.0f));      // 38
    d.fish.push_back(Kind("Tide Piccoly", 11, 20.0f, 6, 12, 20, 45, kBug, 0.25f, {0, 60, 60}));                 // 39
    d.fish.push_back(Kind("Wreck Heela", 16, 20.0f, 9, 16, 50, 110, kOdd, 0.45f, {30, 30, 30}, 0.2f, 8.0f));    // 40
    d.fish.push_back(Kind("Storm Tarton", 10, 20.0f, 9, 18, 60, 120, kMeat, 0.55f, {40, 40, 90}));              // 41
    d.fish.push_back(Kind("Dune Negie", 14, 21.0f, 8, 16, 20, 50, kOdd, 0.30f, {90, 70, 30}));                  // 42
    d.fish.push_back(Kind("Oasis Den", 15, 20.0f, 8, 20, 25, 55, kFruit, 0.30f, {0, 60, 40}));                  // 43
    d.fish.push_back(Kind("Sun Heela", 16, 20.0f, 8, 15, 40, 90, kFruit, 0.35f, {120, 90, 0}));                 // 44
    d.fish.push_back(Kind("Mirage Nonky", 2, 25.5f, 9, 20, 60, 130, kOdd, 0.30f, {80, 40, 90}, 0.5f));          // 45
    d.fish.push_back(Kind("Scarab Gobbler", 1, 19.5f, 8, 16, 30, 60, kBug, 0.30f, {10, 30, 40}));               // 46
    // Legends: one bait each; the strongest need a better rod, the strangest a rod with magic.
    d.fish.push_back(Tinted(Legend("Old Man Nonky", d.fish[2], 40, 56, 700, 1000, 1), {60, 60, 60}));                   // 47 Mimi
    d.fish.push_back(Tinted(Legend("Ancient Umadakara", d.fish[9], 32, 46, 900, 1300, 8), {40, 60, 0}));                // 48 Carrot
    d.fish.push_back(Tinted(Legend("Lunar Garayan", d.fish[5], 30, 44, 1200, 1700, 6), {60, 70, 130}, 0.5f));           // 49 Apple
    d.fish.push_back(Tinted(Legend("Queen's Leviathan", d.fish[3], 70, 100, 1500, 2200, 12), {0, 40, 90}, 0.0f, 1.4f)); // 50 Petite Fish
    d.fish.push_back(Tinted(Legend("Pharaoh Garayan", d.fish[17], 40, 60, 1600, 2400, 4), {130, 100, 0}));              // 51 Gooey Peach
    d.fish.push_back(Tinted(Legend("Celestial Garayan", d.fish[5], 34, 50, 2000, 3000, 7), {90, 90, 140}, 0.8f));       // 52 Banana
    d.fish.push_back(Tinted(Legend("Eternal Garayan", d.fish[17], 36, 54, 2200, 3200, 11), {120, 120, 120}, 0.8f));     // 53 Battan
    d.fish.push_back(Tinted(Legend("Abyssal Garayan", d.fish[17], 60, 90, 3000, 5000, 10), {40, 0, 60}, 1.0f, 1.5f));   // 54 Minon
    // v0.9: the moon's own, in the yellow lake round the Moon Factory.
    d.fish.push_back(Kind("Crescent Bobo", 0, 17.0f, 10, 20, 40, 80, kFruit, 0.30f, {100, 90, 20}));                 // 55
    d.fish.push_back(Kind("Moondust Gummy", 6, 20.0f, 6, 12, 35, 75, kBug, 0.20f, {90, 90, 100}));                   // 56
    d.fish.push_back(Kind("Comet Piccoly", 11, 20.0f, 7, 14, 60, 120, kBug, 0.50f, {20, 60, 130}, 0.0f, 9.0f));      // 57
    d.fish.push_back(Kind("Crater Negie", 14, 21.0f, 10, 20, 50, 100, kOdd, 0.40f, {50, 45, 55}, 0.0f, 16.0f));      // 58
    d.fish.push_back(Kind("Eclipse Niler", 7, 20.0f, 7, 13, 90, 170, kMeat, 0.35f, {60, 0, 80}, 0.4f));              // 59
    d.fish.push_back(Kind("Starlit Hamahama", 13, 21.0f, 12, 24, 120, 220, kFruit, 0.55f, {70, 90, 140}, 0.5f));     // 60
}

// Where they swim (added to each spot's own list).
std::array<std::vector<Spawn>, 5> MoreSpawns() {
    constexpr std::array<float, 4> kAny = {1, 1, 1, 1};
    constexpr std::array<float, 4> kNight = {0, .5f, 1.5f, 0};
    constexpr std::array<float, 5> kClear = {1, 1, 1, 1, 1};
    return {{
        {Sp(23, 20), Sp(24, 15, {1, 1.5f, 1, 1}), Sp(25, 15, kAny, {1, 2, 2, 1, 1}), Sp(26, 20, {1, 1, 1, 1.5f}), Sp(27, 6, kNight),
         Sp(47, 3, {0, 0, 0, 1}), Sp(53, 2, {0, 0, 1, 0}, kClear, {0, 0, .5f, 1.5f})},
        {Sp(28, 15, {1, 1, 1, 1.5f}), Sp(29, 15), Sp(30, 15), Sp(31, 8, kNight), Sp(48, 3, kAny, {0, 3, 3, 0, 0})},
        {Sp(32, 15), Sp(33, 6, kNight), Sp(34, 15), Sp(35, 15)},
        {Sp(36, 20), Sp(37, 15), Sp(38, 10, {.5f, 1, 1.5f, 1}), Sp(39, 15), Sp(40, 6, {0, 1, 1.5f, 0}),
         Sp(41, 8, kAny, {.5f, 2, 3, 1, 1}), Sp(50, 2, {0, 0, 1, 0}, {.2f, 1, 3, 1, 1}), Sp(54, 1.5f, {0, 0, 1, 0})},
        {Sp(42, 20), Sp(43, 15), Sp(44, 12, {1.5f, 1, 0, 1}), Sp(45, 8, kNight), Sp(46, 12),
         Sp(51, 3, {1, 0, 0, 0}, {1, 1, 1, 1, 3})},
    }};
}

// Rods in families, as the design's evolution tree: freshwater (sensitive), heavy (line and power), magic. The first
// four can be bought (their order is the saves' from v0.2); the rest only grow from another rod at +5 (or +3).
std::vector<Rod> Rods() {
    auto rod = [](const char *name, int price, float line, float reel, float sens, float control, float magic,
                  std::vector<Evolve> evolves = {}) { return Rod{name, price, line, reel, sens, control, magic, std::move(evolves)}; };
    return {
        rod("Old Rod", 0, 1.0f, 1.0f, 0.2f, 0.0f, 0.0f, {{4, 3, -1}, {9, 3, -1}}),     // 0
        rod("Oak Rod", 400, 1.2f, 1.15f, 0.25f, 0.1f, 0.0f, {{2, 5, -1}}),             // 1
        rod("Steel Rod", 1200, 1.45f, 1.3f, 0.25f, 0.15f, 0.0f, {{3, 5, -1}, {6, 5, 21}}), // 2: Ocean Rod once Old Salt is caught
        rod("Master's Rod", 3000, 1.75f, 1.45f, 0.35f, 0.25f, 0.0f, {{11, 5, 53}}),    // 3
        rod("Bamboo Rod", -1, 1.05f, 1.1f, 0.5f, 0.1f, 0.0f, {{5, 5, -1}, {7, 5, 20}}), // 4
        rod("River Rod", -1, 1.3f, 1.3f, 0.65f, 0.3f, 0.0f),                           // 5
        rod("Ocean Rod", -1, 2.0f, 1.4f, 0.3f, 0.35f, 0.0f),                           // 6
        rod("Moonlight Rod", -1, 1.25f, 1.2f, 0.55f, 0.2f, 0.5f, {{8, 5, 49}}),        // 7
        rod("Lunar Rod", -1, 1.5f, 1.3f, 0.6f, 0.3f, 0.8f, {{10, 5, 52}}),             // 8
        rod("Hunter's Rod", -1, 1.25f, 1.2f, 0.35f, 0.5f, 0.0f, {{6, 5, 21}}),        // 9
        rod("Spirit Rod", -1, 1.8f, 1.45f, 0.7f, 0.4f, 1.0f),                          // 10
        rod("Ancient Royal Rod", -1, 2.2f, 1.6f, 0.7f, 0.5f, 1.0f),                    // 11
    };
}

std::vector<Quest> Quests() {
    auto q = [](const char *giver, const char *text, int fish, int min_cm, int colour, int time, int spot, int item, int points,
                int after = -1) { return Quest{giver, text, fish, min_cm, colour, time, spot, item, points, after}; };
    return {
        q("Macho", "Bet you can't land a Gobbler of 150cm. I did, once.", 1, 150, -1, -1, -1, 0, 100),
        q("Laura", "A Spring Minnow for my water bowl? A little one is fine.", 26, 0, -1, -1, -1, ITEM_POTATO_CAKE, 60),
        q("Paige", "They say Glimmer Gummies glow at night. I want to see one!", 27, 0, -1, 2, -1, 0, 200, 1),
        q("Alnet", "Long ago, Old Man Nonky rose at dawn. Is he still there?", 47, 0, -1, -1, -1, ITEM_FRUIT_OF_EDEN, 0, 2),
        q("Pao", "River trout are fast. Bring me one of 160cm or more!", 28, 160, -1, -1, -1, 0, 250),
        q("Gob", "Mossy Baku, any size. It's for the stew.", 29, 0, -1, -1, -1, ITEM_POTATO_CAKE, 150),
        q("Kye", "A Lantern Niler shines like a star at night.", 33, 0, -1, 2, -1, 0, 300, 5),
        q("Toto", "Golden fish bring luck! Any kind, as long as it's golden.", -1, 0, 0, -1, -1, ITEM_GOLD_BULLION, 300),
        q("Sam", "Reef Hamahama, red as a sunset. 180cm, no less.", 37, 180, -1, -1, -1, 0, 350),
        q("Basker", "A Leviathan sleeps under the storms. Wake it.", 50, 0, -1, -1, -1, ITEM_ATTACH_SUN, 500, 8),
        q("Ungaga", "Sun Heela swim in the bright of day.", 44, 0, -1, 0, -1, 0, 300),
        q("Xiao", "A Mirage Nonky... is it even real?", 45, 0, -1, -1, -1, 0, 400, 10),
        q("Ruby", "The Pharaoh Garayan! The king of the oasis!", 51, 0, -1, -1, -1, ITEM_GOLD_BULLION, 600, 11),
        // v0.9: the Queens market, which wants a fish from every town's water (one request after the other)
        q("Jake", "Our market sells fish from all over! Start with a Pond Perch from Norune.", 23, 0, -1, -1, -1, 0, 150),
        q("Jake", "Next, Matataki. A Rapid Trout, 120cm or more. They go fast!", 28, 120, -1, -1, -1, 0, 250, 13),
        q("Jake", "A Scarab Gobbler from the desert. Nobody here believes they exist.", 46, 0, -1, -1, -1, 0, 350, 14),
        q("Jake", "And now... a fish from the MOON. A Comet Piccoly! Can it be done?", 57, 0, -1, -1, -1, ITEM_GOLD_BULLION, 600, 15),
        q("Jake", "One stall left to fill: the Starlit Hamahama. Then Queens has them all!", 60, 0, -1, -1, -1, ITEM_ATTACH_SUN, 1000, 16),
    };
}

std::vector<Quest> QuestsAsked() {
    std::vector<Quest> list = Quests();
    for (Quest &q : list) {
        FindVillager(q);
    }
    return list;
}

// ---------------------------------------------------------------- v0.7: Master Angler

// The tackle box, boats, legend stages, tides and the moon, and the towns' other waters (after the defaults above).
void MasterAngler(Data &d) {
    auto gear = [](const char *name, int kind, int price, float line, float reel, float sens, float control, float magic,
                   float hold = 0, float size = 0, float deep = 0) {
        return Gear{name, kind, price, line, reel, sens, control, magic, hold, size, deep};
    };
    // The first of each kind is yours from the start. Each kind's order is the save's: add new ones at its end.
    d.gear = {
        gear("Wooden Reel", kReel, 0, 1, 1, 0, 0, 0),
        gear("Brass Reel", kReel, 500, 1, 1.2f, 0, 0.05f, 0),
        gear("Saltwater Reel", kReel, 1500, 1.1f, 1.3f, 0, 0.1f, 0),
        gear("Magnetic Reel", kReel, -1, 1.05f, 1.45f, 0.05f, 0.15f, 0),
        gear("Hemp Line", kLine, 0, 1, 1, 0, 0, 0),
        gear("Braided Line", kLine, 400, 1.2f, 1, 0, 0, 0),
        gear("Heavy Line", kLine, 1200, 1.45f, 0.95f, -0.05f, 0, 0),
        gear("Enchanted Line", kLine, 2000, 1.2f, 1, 0, 0, 0.3f),
        gear("Lunar Line", kLine, -1, 1.35f, 1, 0.05f, 0, 0.5f),
        gear("Plain Hook", kHook, 0, 1, 1, 0, 0, 0),
        gear("Barbed Hook", kHook, 300, 1, 1, 0, 0, 0, 0.25f),
        gear("Minnow Hook", kHook, 250, 1, 1, 0.1f, 0, 0, 0, -0.4f),
        gear("Big Game Hook", kHook, 900, 1, 1, -0.05f, 0, 0, 0.15f, 0.35f),
        gear("Spirit Hook", kHook, -1, 1, 1, 0, 0, 0.4f, 0.2f),
        gear("Cork Float", kFloat, 0, 1, 1, 0, 0, 0),
        gear("Feather Float", kFloat, 300, 1, 1, 0.15f, 0, 0),
        gear("Deep Float", kFloat, 700, 1, 1, -0.05f, 0, 0, 0, 0, 0.6f),
        gear("Moon Float", kFloat, -1, 1, 1, 0.1f, 0, 0.2f, 0, 0, 0.3f),
    };
    auto prize = [](const char *goal, int count, int gear_no, int fish = -1) {
        Prize p = Pz(goal, count, 0, -1, -1, fish);
        p.gear = gear_no;
        return p;
    };
    d.prizes.push_back(prize("legends", 3, 3));    // Magnetic Reel
    d.prizes.push_back(prize("kinds", 20, 8));     // Lunar Line
    d.prizes.push_back(prize("fish", 1, 13, 53));  // Spirit Hook, for the Eternal Garayan
    d.prizes.push_back(prize("kinds", 25, 17));    // Moon Float

    d.boats = {{"Rowboat", 300, 5, 0, 0.05f},
               {"Fishing Skiff", 900, 12, 0, 0.1f},
               {"Sailing Boat", 2000, 20, 1, 0.15f},
               {"Merchant Vessel", 3500, 30, 3, 0.22f},
               {"Deep-Sea Vessel", 6000, 40, 5, 0.3f}};
    d.stages = {{0.6f, "It thrashes in a frenzy!", 1.15f, 0.15f}, {0.3f, "Its last stand!", 1.3f, 0.25f}};

    // Queens' sea (spot 3): the deep water's fish need a boat; tides move the small fish and the big ones.
    if (d.spots.size() > 3) {
        for (Spawn &s : d.spots[3].fish) {
            const float fight = s.fish >= 0 && s.fish < static_cast<int>(d.fish.size()) ? d.fish[s.fish].fight : 0.3f;
            s.tide = fight >= 0.45f ? std::array<float, 2>{0.7f, 1.5f} : fight < 0.3f ? std::array<float, 2>{1.3f, 0.8f} : s.tide;
            s.boat = s.fish == 38 || s.fish == 41 ? 1 : s.fish == 50 ? 3 : s.fish == 54 ? 4 : 0;
        }
        // Out past the breakwater, a boat brings up what the dock never sees.
        d.spots[3].fish.push_back(Sp(13, 10)); // more Hamahama offshore
        d.spots[3].fish.back().boat = 2;
        d.spots[3].fish.push_back(Sp(17, 0.6f, {0, 1, 1, 0}));
        d.spots[3].fish.back().boat = 5; // the Baron Garayan, out at sea
    }
    // A full moon at night: the moon's fish and every legend come out.
    for (Spot &spot : d.spots) {
        for (Spawn &s : spot.fish) {
            if (s.fish >= 0 && s.fish < static_cast<int>(d.fish.size()) && (d.fish[s.fish].magic > 0.0f || d.fish[s.fish].legend)) {
                s.full_moon = 2.0f;
            }
        }
    }
    constexpr std::array<float, 4> kNight = {0, .5f, 1.5f, 0};
    // spots 8 and 10: the towns' own water, from any bank (Cross there); 9: the pool in the Sun and Moon Temple (only a
    // dungeon's: kDungeonSpot). Each area keeps its own fish (the game's own are where the game had them).
    auto shore = [&](const char *name, int town, float level, std::array<float, 4> water, std::vector<Spawn> fish) {
        d.spots.push_back({name, 4, 1, std::move(fish)});
        d.spots.back().place.town = town;
        d.spots.back().place.shore = true;
        d.spots.back().place.level = level;
        d.spots.back().place.fish_area = water;
    };
    shore("Queens Canal", TOWN_QUEENS, 30.0f, {-699, -50, 1401, 50},
          {Sp(36, 30), Sp(39, 25), Sp(12, 20), Sp(11, 20, {1.5f, 1, 1, 1}), Sp(37, 10, {1, 1, 2, 1})});
    d.spots.push_back({"Sun and Moon Temple", 4, 0, {Sp(42, 30), Sp(43, 25), Sp(46, 20), Sp(14, 20), Sp(44, 10, {1.5f, 1, 0, 1})}});
    shore("Yellow Drops", kYellowDrops, 0.0f, {-1200, -1200, 1200, 1200},
          {Sp(55, 30), Sp(56, 30), Sp(57, 18, {1, 1.5f, 1, 1.5f}), Sp(58, 18, {1.5f, 1, 1, 1}), Sp(59, 10, kNight), Sp(60, 5, {.3f, 1, 1.5f, .5f}),
           Sp(49, 3, {0, .5f, 1, 0}), Sp(52, 1.5f, {0, 0, 1, 0})});
    d.spots.back().rain_bonus = 0;
    for (Spawn &s : d.spots.back().fish) { // the moon's fish rise with the full moon, its legends most
        s.full_moon = d.fish[s.fish].legend ? 3.0f : d.fish[s.fish].magic > 0.0f ? 2.0f : 1.0f;
    }
}

Data Defaults() {
    Data d;
    // fish.cpp's fish_info, its names (meswin.system 30-49) and a fight for each.
    d.fish = {
        Retail("Bobo", 0, 17.0f, 10, 20, 20, 50, {1, 0, 0, .2f, .2f, .2f, 0, .2f, 0, 0, 0, 0, 0}, 0.30f),
        Retail("Gobbler", 1, 19.5f, 8, 16, 10, 30, {0, .5f, .5f, .2f, .2f, .2f, 0, .2f, 0, 0, .5f, .5f, 1}, 0.20f),
        Retail("Nonky", 2, 25.5f, 8, 19, 8, 25, {0, .5f, .5f, .2f, .2f, .2f, 0, .2f, 0, 1, .5f, .5f, 0}, 0.15f),
        Retail("Kaji", 3, 35.4f, 12, 24, 30, 60, {.5f, 0, 0, .2f, .2f, .2f, 0, .2f, 0, 0, 0, 0, 1}, 0.45f),
        Retail("Baku Baku", 4, 28.0f, 8, 16, 10, 40, {0, .5f, .5f, .2f, .2f, .2f, 0, .2f, 0, 0, .5f, .5f, 1}, 0.30f),
        Retail("Mardan Garayan", 5, 21.0f, 10, 16, 200, 400, {0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0}, 0.60f),
        Retail("Gummy", 6, 20.0f, 6, 12, 15, 40, {0, 1, .5f, .2f, .2f, .2f, 0, .2f, 0, .5f, .5f, .5f, 0}, 0.15f),
        Retail("Niler", 7, 20.0f, 6, 10, 20, 50, {0, .5f, 1, .2f, .2f, .2f, 0, .2f, 0, .5f, .5f, .5f, 0}, 0.20f),
        Retail("Umadakara", 8, 1.0f, 1, 2, 1, 2, {}, 0.05f), // never swims in the game
        Retail("Umadakara", 9, 21.0f, 8, 16, 100, 200, {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0}, 0.55f),
        Retail("Tarton", 10, 20.0f, 8, 16, 40, 80, {0, .5f, .5f, .2f, .2f, .2f, 0, .2f, 0, .5f, 1, .5f, .5f}, 0.40f),
        Retail("Piccoly", 11, 20.0f, 6, 12, 20, 40, {1, .5f, .5f, .2f, .2f, .2f, 0, .2f, 0, 0, .5f, .5f, 0}, 0.20f),
        Retail("Bon", 12, 15.0f, 6, 12, 10, 30, {1, .5f, .5f, .2f, .2f, .2f, 0, .2f, 0, 0, .5f, .5f, 0}, 0.15f),
        Retail("Hamahama", 13, 21.0f, 10, 20, 35, 70, {0, 0, 0, .2f, .2f, .2f, 0, .2f, 0, 0, 0, 0, 1}, 0.40f),
        Retail("Negie", 14, 21.0f, 8, 16, 15, 40, {0, 0, 0, .2f, .2f, .2f, 0, .2f, 0, 1, .5f, .5f, 0}, 0.25f),
        Retail("Den", 15, 20.0f, 8, 20, 20, 40, {0, 0, 0, .2f, .2f, .2f, 0, .2f, 0, .5f, 1, .5f, 0}, 0.30f),
        Retail("Heela", 16, 20.0f, 8, 14, 20, 40, {0, 0, 0, .2f, .2f, .2f, 0, .2f, 0, .5f, .5f, 1, 1}, 0.30f),
        Retail("Baron Garayan", 17, 21.0f, 10, 30, 600, 1000, {0, 0, 0, 0, 0, 0, 0, 0, 0, .5f, 0, 0, 0}, 0.85f),
    };
    // A legend at each spot: much bigger than the fish it looks like, one bait, its own hours.
    d.fish.push_back(Legend("Norune Lord", d.fish[1], 34, 48, 600, 900, 12));    // 18: Petite Fish
    d.fish.push_back(Legend("Mossback", d.fish[4], 30, 42, 700, 1000, 8));       // 19: Carrot
    d.fish.push_back(Legend("Twilight Nonky", d.fish[2], 36, 52, 800, 1100, 3)); // 20: Throbbing Cherry
    d.fish.push_back(Legend("Old Salt", d.fish[3], 50, 70, 900, 1300, 10));      // 21: Minon
    d.fish.push_back(Legend("Sand Sovereign", d.fish[16], 30, 44, 1000, 1500, 5)); // 22: Bomb Nuts
    MoreFish(d);

    constexpr std::array<float, 4> kAny = {1, 1, 1, 1};
    constexpr std::array<float, 5> kClear = {1, 1, 1, 1, 1};
    const auto                     more = MoreSpawns(); // the kinds of fish v0.4 added, by spot
    // FishingLoadFish's odds as weights. Its rare roll (Mardan Garayan 4 in 5, Baron Garayan 1 in 5) is one in
    // 50 by day, 20 in the evening, 35 at night and 25 in the morning: weights by the time of day.
    constexpr std::array<float, 4> kRareHours = {1.0f, 2.5f, 1.4f, 2.0f};
    // spot 0: Norune
    d.spots.push_back({"Norune", 4, 1,
                       {Sp(1, 25, kAny, {1, 1.8f, 1.8f, 1, 1}), Sp(2, 25), Sp(6, 25, {1, 1, .6f, 1.8f}, kClear, {1.6f, 1, 1, .5f}),
                        Sp(7, 25, {1, 1, 2, 1}), Sp(18, 4, {0, .4f, 1, 0}, {1, 3, 3, 1, 1})}});
    d.spots.back().fish.insert(d.spots.back().fish.end(), more[0].begin(), more[0].end());
    // spot 1: Matataki (river)
    d.spots.push_back({"Matataki", 5, 1,
                       {Sp(1, 35), Sp(4, 35, {1, 1, 1, 1.5f}), Sp(9, 10, {1, 1, 1.5f, 1}, {1, 2.5f, 2.5f, 1, 1}),
                        Sp(10, 20, {1, 2, 1, 1}), Sp(19, 4, {0, 0, 0, 1}, kClear, {1, 1, 2, 1})}});
    d.spots.back().fish.insert(d.spots.back().fish.end(), more[1].begin(), more[1].end());
    // spot 2: Matataki (where the Garayans are)
    d.spots.push_back({"Matataki", 5, 1,
                       {Sp(2, 33, {1, 1, 1.8f, 1}), Sp(4, 33), Sp(6, 33, kAny, kClear, {2, 1, 1, .5f}),
                        Sp(5, 1.6f, kRareHours, {1, 2, 2, 1, 1}), Sp(17, 0.4f, kRareHours, {1, 2, 2, 1, 1}),
                        Sp(20, 4, {0, 1, 0, 0}, kClear, {1, 1, 2, 1})}});
    d.spots.back().fish.insert(d.spots.back().fish.end(), more[2].begin(), more[2].end());
    // spot 3: Queens (the sea)
    d.spots.push_back({"Queens", 5, 1,
                       {Sp(0, 20), Sp(3, 20, kAny, {1, 1.5f, 3, 1, 1}), Sp(11, 20, {1.5f, 1, 1, 1}), Sp(12, 20, kAny, kClear, {1, 1.8f, 1, 1}),
                        Sp(13, 20, {1, 1, 2, 1}), Sp(21, 4, {0, 1, 1, 0}, {.3f, 2, 4, 1, 1})}});
    d.spots.back().fish.insert(d.spots.back().fish.end(), more[3].begin(), more[3].end());
    // spot 4: Muska Lacka (the oasis)
    d.spots.push_back({"Muska Lacka", 4, 0,
                       {Sp(14, 40, kAny, {1, 1, 1, 1, 2}), Sp(15, 30, {1.5f, 1, 1, 1}), Sp(16, 30, {1, 1, 2, 1}),
                        Sp(5, 1.6f, kRareHours), Sp(17, 0.4f, kRareHours),
                        Sp(22, 4, {0, 0, 1, 0}, {1, 1, 1, 1, 3}, {1, 2, 1, .5f})}});
    d.spots.back().fish.insert(d.spots.back().fish.end(), more[4].begin(), more[4].end());
    // spot 5: Norune's pond from its south bank, the mod's own placed spot (Cross there): the reedy shallows
    d.spots.push_back({"Norune Pond Bank", 3, 1,
                       {Sp(23, 30), Sp(24, 30, {1, 1.5f, 1, 1}), Sp(25, 25), Sp(26, 25, {1, 1, 1, 1.5f}), Sp(7, 15, {1, 1, 2, 1}),
                        Sp(27, 6, {0, .5f, 1.5f, 0})}});
    d.spots.back().place = {0, {105, 0, 380, 1.571f}, {155, 320, 275, 440}};
    // spot 6: Norune's Georama river, from any bank (Cross there); where it runs into the pond, the pond's fish come too
    constexpr std::array<float, 4> kNight = {0, .5f, 1.5f, 0};
    d.spots.push_back({"Norune River", 4, 1,
                       {Sp(26, 30), Sp(1, 25), Sp(24, 20, {1, 1.5f, 1, 1}), Sp(7, 15, {1, 1, 2, 1}),
                        Sp(25, 10, kAny, {1, 2, 2, 1, 1}), Sp(27, 4, kNight)}});
    d.spots.back().place.town = 0;
    d.spots.back().place.river = true;
    d.spots.back().place.joins = {0, 5};
    // spot 7: Matataki's Georama river, from any bank
    d.spots.push_back({"Matataki Stream", 5, 1,
                       {Sp(28, 30, {1.5f, 1, 1, 1.2f}), Sp(30, 25), Sp(4, 25), Sp(10, 15, {1, 2, 1, 1}), Sp(29, 15),
                        Sp(31, 8, kNight), Sp(9, 6, kAny, {1, 2.5f, 2.5f, 1, 1})}});
    d.spots.back().place.town = 1;
    d.spots.back().place.river = true;

    // Tackle: rods are bought with fishing points at the guide; lures come from prizes.
    d.rods = Rods();
    d.quests = QuestsAsked();
    d.lures = {{"Heavy Spoon", 1.0f, 0.35f, 1.0f, {}},
               {"Glow Lure", 2.5f, 0.0f, 1.0f, {}},
               {"Gold Spinner", 1.0f, 0.0f, 1.5f, {}},
               {"Garayan Fly", 1.0f, 0.0f, 1.0f, {{5, 4.0f}, {17, 4.0f}}}};
    d.prizes = {
        Pz("kinds", 3, 0, 0),                    // Heavy Spoon
        Pz("kinds", 6, ITEM_GOLD_BULLION),
        Pz("kinds", 10, 0, 1),                   // Glow Lure
        Pz("kinds", 15, ITEM_FRUIT_OF_EDEN),
        Pz("legends", 1, 0, 2),                  // Gold Spinner
        Pz("fish", 1, ITEM_FRUIT_OF_EDEN, -1, -1, 18),    // Norune Lord
        Pz("fish", 1, ITEM_ATTACH_SUN, -1, -1, 19),       // Mossback
        Pz("fish", 1, ITEM_FRUIT_OF_EDEN, -1, -1, 20),    // Twilight Nonky
        Pz("fish", 1, ITEM_ATTACH_SUN, -1, -1, 21),       // Old Salt
        Pz("fish", 1, ITEM_FRUIT_OF_EDEN, -1, -1, 22),    // Sand Sovereign
        Pz("catches", 50, 0, 3),                 // Garayan Fly
        Pz("catches", 100, ITEM_GOLD_BULLION),
        Pz("all", 1, ITEM_ATTACH_SUN, -1, 3),    // Master's Rod
    };
    // v0.7: the Master Angler design's ranks (its 10 / 25 / 50 / 75 of 100 kinds, scaled to this many).
    d.ranks = {{"Novice Angler", 0},           {"Apprentice Angler", 10, 0, 0, 100}, {"Journeyman Angler", 22, 0, 1, 300},
               {"Expert Angler", 34, 2, 0, 600}, {"Master Angler", 45, 5, 3, 1500},  {"Living Legend", 999, 0, 0, 3000}};

    // Rare colourings: about one fish in thirty is one of them.
    d.mutations = {{"Golden", 0.006f, {90, 70, 0}, 3.0f},   {"Pale", 0.01f, {110, 110, 110}, 2.0f},
                   {"Crimson", 0.008f, {120, 0, 0}, 2.0f},  {"Azure", 0.008f, {0, 40, 130}, 2.0f},
                   {"Emerald", 0.008f, {0, 110, 30}, 2.0f}};
    auto odd = [](const char *name, float chance, int spot, int item, int points, bool rumour = false) {
        return OddCatch{name, chance, spot, item, points, rumour};
    };
    d.odd = {odd("Old Boot", 0.03f, -1, 0, 1),
             odd("Message in a Bottle", 0.012f, -1, 0, 20, true),
             odd("Old Fishing Rod", 0.005f, 0, 0, 300),
             odd("Treasure Key", 0.008f, 2, ITEM_TREASURE_KEY, 0),
             odd("Rusted Sword", 0.008f, 3, ITEM_WEAPON_ANTIQUE_SWORD, 0),
             odd("Sunken Crown", 0.004f, 3, ITEM_GOLD_BULLION, 0),
             odd("Frozen Tuna", 0.003f, 3, ITEM_WEAPON_FROZEN_TUNA, 0),
             odd("Sand Breaker", 0.003f, 4, ITEM_WEAPON_SAND_BREAKER, 0)};
    // Feeding: each bait raises its own figures (boost, endurance, tenacity, stamina, battle), and grows the fish.
    d.foods = {{
        {{0, 0, 0, 2, 0}, 2},  // Evy
        {{2, 0, 0, 0, 0}, 1},  // Mimi
        {{0, 0, 2, 0, 0}, 1},  // Prickly
        {{0, 3, 0, 0, 0}, 1},  // Throbbing Cherry
        {{1, 1, 1, 1, 0}, 2},  // Gooey Peach
        {{0, 0, 0, 0, 3}, 1},  // Bomb Nuts
        {{0, 0, 0, -2, 4}, 0}, // Poisonous Apple
        {{0, 0, 0, 1, 0}, 4},  // Mellow Banana
        {{1, 0, 0, 0, 0}, 1, true}, // Carrot: a fish that eats it turns into the other sex, as in Dark Cloud 2
        {{0, 2, 1, 0, 0}, 2},  // Potato Cake
        {{3, 1, 0, 0, 0}, 2},  // Minon
        {{0, 0, 3, 0, 1}, 2},  // Battan
        {{0, 0, 0, 3, 2}, 3},  // Petite Fish
    }};
    d.races = {{"Pond Cup", 22, 150, 0, {"Macho", "Laura", "Pike", "Carl", "Hag"}},
               {"River Cup", 38, 400, ITEM_FRUIT_OF_EDEN, {"Pao", "Gob", "Cacao", "Kye", "Toto"}},
               {"Harbour Cup", 56, 900, ITEM_GOLD_BULLION, {"Ruty", "Sam", "Jake", "Basker", "Gaffer"}},
               {"Terra Grand Cup", 76, 2000, ITEM_ATTACH_SUN, {"Xiao", "Goro", "Ruby", "Ungaga", "Osmond"}}};
    auto contest = [](const char *name, int spot, std::array<float, 4> time, const char *goal, int catches,
                      std::vector<std::pair<std::string, float>> rivals, int item, int points, int needs = 0) {
        return Contest{name, spot, time, goal, catches, std::move(rivals), item, points, needs};
    };
    d.contests = {
        contest("Norune Fishing Festival", 0, {0, 0, 0, 1}, "biggest", 5, {{"Macho", 0.3f}, {"Laura", 0.55f}, {"Alnet", 0.8f}},
                ITEM_FRUIT_OF_EDEN, 200),
        contest("Hunter's Challenge", 1, {1, 0, 0, 0}, "length", 5, {{"Gob", 0.35f}, {"Pao", 0.6f}, {"Kye", 0.85f}}, ITEM_GOLD_BULLION, 300),
        contest("Moonlight Festival", 2, {0, 0, 1, 0}, "rare", 6, {{"Toto", 0.3f}, {"Cacao", 0.55f}, {"Momo", 0.8f}},
                ITEM_FRUIT_OF_EDEN, 400),
        contest("Queen's Cup", 3, {0, 1, 0, 0}, "biggest", 5, {{"Sam", 0.4f}, {"Basker", 0.65f}, {"King", 0.9f}}, ITEM_GOLD_BULLION, 500),
        contest("Oasis Challenge", 4, {1, 0, 0, 0}, "points", 5, {{"Xiao", 0.45f}, {"Ruby", 0.7f}, {"Ungaga", 0.9f}}, ITEM_ATTACH_SUN, 600),
        contest("Terra Grand Championship", 3, {1, 1, 1, 1}, "points", 8, {{"Goro", 0.75f}, {"Osmond", 0.9f}, {"Dran", 1.0f}},
                ITEM_ATTACH_SUN, 1500, 3),
        contest("Yellow Lake Derby", 10, {0, 1, 1, 0}, "points", 5, {{"Gotch", 0.5f}, {"Tomahon", 0.7f}, {"Boon", 0.9f}}, ITEM_GOLD_BULLION, 800),
    };
    MasterAngler(d);
    return d;
}

// ---------------------------------------------------------------- data\fishing.json

template <std::size_t N>
void ReadKeyed(const Json &j, const std::array<const char *, N> &keys, std::array<float, N> &out) {
    if (!j.is_object()) {
        return;
    }
    for (const auto &[key, value] : j.items()) {
        for (std::size_t i = 0; i < N; i++) {
            std::string k = key;
            std::ranges::transform(k, k.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            std::string want = keys[i];
            std::ranges::transform(want, want.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (k == want && value.is_number()) {
                out[i] = std::max(0.0f, value.get<float>());
            }
        }
    }
}

void ReadFish(const Json &j, FishDef &f, const std::vector<FishDef> &all) {
    if (j.contains("looks_like") && j["looks_like"].is_number_integer()) {
        const int like = j["looks_like"].get<int>();
        if (like >= 0 && like < 18 && like < static_cast<int>(all.size())) {
            f.model = like;
            f.model_size = all[like].model_size;
        }
    }
    f.name = j.value("name", f.name);
    if (j.contains("size") && j["size"].is_array() && j["size"].size() == 2) {
        f.usual = std::max(0.1f, j["size"][0].get<float>());
        f.largest = std::max(f.usual + 0.1f, j["size"][1].get<float>());
    }
    if (j.contains("points") && j["points"].is_array() && j["points"].size() == 2) {
        f.points_min = std::clamp(j["points"][0].get<int>(), 0, 9999);
        f.points_max = std::clamp(j["points"][1].get<int>(), f.points_min, 9999);
    }
    if (j.contains("bait")) {
        f.bait = {};
        ReadKeyed(j["bait"], kBaitNames, f.bait);
    }
    f.fight = std::clamp(j.value("fight", f.fight), 0.0f, 1.5f);
    f.legend = j.value("legend", f.legend);
    if (j.contains("tint") && j["tint"].is_array() && j["tint"].size() == 3) {
        for (int i = 0; i < 3; i++) {
            f.tint[i] = std::clamp(j["tint"][i].is_number() ? j["tint"][i].get<float>() : 0.0f, 0.0f, 255.0f);
        }
    }
    f.magic = std::clamp(j.value("magic", f.magic), 0.0f, 1.0f);
    f.heft = std::clamp(j.value("heft", f.heft), 0.1f, 1000.0f);
    if (j.contains("rarity") && j["rarity"].is_string()) { // v0.7: "Common" .. "Mythical"; anything else: from its odds
        const auto at = std::ranges::find(kRarityNames, j["rarity"].get<std::string>());
        f.rarity = at != kRarityNames.end() ? static_cast<int>(at - kRarityNames.begin()) : -1;
    }
}

Spawn ReadSpawn(const Json &j) {
    Spawn s;
    s.fish = j.value("fish", -1);
    s.weight = std::max(0.0f, j.value("weight", 1.0f));
    if (j.contains("time")) {
        ReadKeyed(j["time"], kTimes, s.time);
    }
    if (j.contains("weather")) {
        ReadKeyed(j["weather"], kWeathers, s.weather);
    }
    if (j.contains("season")) {
        ReadKeyed(j["season"], kSeasons, s.season);
    }
    if (j.contains("tide") && j["tide"].is_array() && j["tide"].size() == 2) { // v0.7: [low, high]
        s.tide = {std::max(0.0f, j["tide"][0].get<float>()), std::max(0.0f, j["tide"][1].get<float>())};
    }
    s.full_moon = std::max(0.0f, j.value("full_moon", s.full_moon));
    s.boat = std::clamp(j.value("boat", s.boat), 0, 8);
    return s;
}

int Int(const Json &j, const char *key, int fallback) {
    return j.contains(key) && j[key].is_number() ? j[key].get<int>() : fallback;
}

float Num(const Json &j, const char *key, float fallback) {
    return j.contains(key) && j[key].is_number() ? j[key].get<float>() : fallback;
}

// "rods", "lures", "prizes", "ranks": a list in the file takes the place of the default one.
void ReadTackle(const Json &doc, Data &data) {
    if (doc.contains("rods") && doc["rods"].is_array() && !doc["rods"].empty()) {
        data.rods.clear();
        for (const Json &j : doc["rods"]) {
            if (j.is_object() && data.rods.size() < kMaxRods) {
                Rod r{j.value("name", std::string("Rod")), std::clamp(Int(j, "price", 0), -1, 9999),
                      std::clamp(Num(j, "line", 1.0f), 0.5f, 3.0f), std::clamp(Num(j, "reel", 1.0f), 0.5f, 3.0f),
                      std::clamp(Num(j, "sensitivity", 0.2f), 0.0f, 1.0f), std::clamp(Num(j, "control", 0.0f), 0.0f, 1.0f),
                      std::clamp(Num(j, "magic", 0.0f), 0.0f, 1.0f), {}};
                for (const Json &e : j.value("evolves", Json::array())) {
                    if (e.is_object() && r.evolves.size() < 4) {
                        r.evolves.push_back({Int(e, "rod", -1), std::clamp(Int(e, "level", kRodLevels), 0, kRodLevels), Int(e, "fish", -1)});
                    }
                }
                data.rods.push_back(std::move(r));
            }
        }
        if (!data.rods.empty()) {
            data.rods[0].price = 0; // everyone starts with the first
        }
    }
    if (doc.contains("lures") && doc["lures"].is_array()) {
        data.lures.clear();
        for (const Json &j : doc["lures"]) {
            if (!j.is_object() || data.lures.size() >= kMaxLures) {
                continue;
            }
            Lure l;
            l.name = j.value("name", std::string("Lure"));
            l.legend = std::clamp(Num(j, "legend", 1.0f), 0.0f, 20.0f);
            l.size = std::clamp(Num(j, "size", 0.0f), 0.0f, 1.0f);
            l.points = std::clamp(Num(j, "points", 1.0f), 0.0f, 10.0f);
            for (const auto &[key, value] : j.value("fish", Json::object()).items()) {
                if (value.is_number()) {
                    l.fish.emplace_back(std::atoi(key.c_str()), std::clamp(value.get<float>(), 0.0f, 50.0f));
                }
            }
            data.lures.push_back(std::move(l));
        }
    }
    if (doc.contains("prizes") && doc["prizes"].is_array()) {
        data.prizes.clear();
        for (const Json &j : doc["prizes"]) {
            if (!j.is_object() || data.prizes.size() >= kMaxPrizes) {
                continue;
            }
            Prize p;
            p.goal = j.value("goal", p.goal);
            p.count = std::max(1, Int(j, "count", 1));
            p.fish = Int(j, "fish", -1);
            p.item = std::max(0, Int(j, "item", 0));
            p.lure = Int(j, "lure", -1);
            p.rod = Int(j, "rod", -1);
            p.points = std::clamp(Int(j, "points", 0), 0, 9999);
            p.gear = Int(j, "gear", -1);
            data.prizes.push_back(std::move(p));
        }
    }
    if (doc.contains("ranks") && doc["ranks"].is_array() && !doc["ranks"].empty()) {
        data.ranks.clear();
        for (const Json &j : doc["ranks"]) {
            if (j.is_object()) {
                data.ranks.push_back({j.value("name", std::string("?")), std::max(0, Int(j, "kinds", 0)), std::max(0, Int(j, "legends", 0)),
                                      std::max(0, Int(j, "contests", 0)), std::clamp(Int(j, "points", 0), 0, 9999)});
            }
        }
    }
    // v0.7: "gear" (reels, lines, hooks, floats), "boats", "stages": a list given replaces the default one.
    if (doc.contains("gear") && doc["gear"].is_array()) {
        data.gear.clear();
        std::array<int, kGearKinds> per{};
        for (const Json &j : doc["gear"]) {
            const auto kind = j.is_object() ? std::ranges::find(kGearKindNames, j.value("kind", std::string())) : kGearKindNames.end();
            if (kind == kGearKindNames.end() || per[kind - kGearKindNames.begin()] >= kMaxGear) {
                continue;
            }
            Gear g;
            g.kind = static_cast<int>(kind - kGearKindNames.begin());
            per[g.kind]++;
            g.name = j.value("name", std::string("Tackle"));
            g.price = std::clamp(Int(j, "price", 0), -1, 99999);
            g.line = std::clamp(Num(j, "line", 1.0f), 0.5f, 3.0f);
            g.reel = std::clamp(Num(j, "reel", 1.0f), 0.5f, 3.0f);
            g.sensitivity = std::clamp(Num(j, "sensitivity", 0.0f), -1.0f, 1.0f);
            g.control = std::clamp(Num(j, "control", 0.0f), -1.0f, 1.0f);
            g.magic = std::clamp(Num(j, "magic", 0.0f), 0.0f, 1.0f);
            g.hold = std::clamp(Num(j, "hold", 0.0f), 0.0f, 1.0f);
            g.size = std::clamp(Num(j, "size", 0.0f), -1.0f, 1.0f);
            g.deep = std::clamp(Num(j, "deep", 0.0f), 0.0f, 1.0f);
            data.gear.push_back(std::move(g));
        }
    }
    if (doc.contains("boats") && doc["boats"].is_array()) {
        data.boats.clear();
        for (const Json &j : doc["boats"]) {
            if (j.is_object() && data.boats.size() < 8) {
                data.boats.push_back({j.value("name", std::string("Boat")), std::clamp(Int(j, "price", 0), 0, 99999),
                                      std::max(0, Int(j, "kinds", 0)), std::max(0, Int(j, "legends", 0)),
                                      std::clamp(Num(j, "size", 0.0f), 0.0f, 1.0f)});
            }
        }
    }
    if (doc.contains("stages") && doc["stages"].is_array()) {
        data.stages.clear();
        for (const Json &j : doc["stages"]) {
            if (j.is_object() && data.stages.size() < 4) {
                data.stages.push_back({std::clamp(Num(j, "at", 0.5f), 0.05f, 0.95f), j.value("text", std::string()),
                                       std::clamp(Num(j, "strength", 1.2f), 0.5f, 3.0f), std::clamp(Num(j, "rally", 0.2f), 0.0f, 1.0f)});
            }
        }
        std::ranges::sort(data.stages, [](const Stage &a, const Stage &b) { return a.at > b.at; });
    }
}

std::vector<std::string> Names(const Json &j) {
    std::vector<std::string> out;
    for (const Json &n : j.is_array() ? j : Json::array()) {
        if (n.is_string()) {
            out.push_back(n.get<std::string>());
        }
    }
    return out;
}

// "mutations", "odd_catches", "foods", "races", "contests", "tank": as with the tackle, a list given replaces the
// default one; "foods" changes the baits it names.
void ReadQuests(const Json &doc, Data &data) {
    if (doc.contains("rod_levels") && doc["rod_levels"].is_array() && doc["rod_levels"].size() == kRodLevels) {
        int last = 0;
        for (int i = 0; i < kRodLevels; i++) {
            const Json &v = doc["rod_levels"][i];
            last = std::clamp(v.is_number() ? v.get<int>() : last + 1, last + 1, 60000);
            data.rod_levels[i] = last;
        }
    }
    if (doc.contains("quests") && doc["quests"].is_array()) {
        data.quests.clear();
        for (const Json &j : doc["quests"]) {
            if (!j.is_object() || data.quests.size() >= kMaxQuests) {
                continue;
            }
            Quest q;
            q.giver = j.value("giver", std::string("?"));
            q.text = j.value("text", std::string());
            q.fish = Int(j, "fish", 0);
            q.min_cm = std::max(0, Int(j, "min_cm", 0));
            q.colour = Int(j, "colour", -1);
            q.time = std::clamp(Int(j, "time", -1), -1, 3);
            q.spot = Int(j, "spot", -1);
            q.item = std::max(0, Int(j, "item", 0));
            q.points = std::clamp(Int(j, "points", 0), 0, 9999);
            q.after = Int(j, "after", -1);
            FindVillager(q); // by name; "town" and "villager" (0 and up) say who it is instead
            if (Int(j, "town", -1) >= 0 && Int(j, "villager", -1) >= 0) {
                q.town = Int(j, "town", -1);
                q.villager = Int(j, "villager", -1);
            }
            data.quests.push_back(std::move(q));
        }
    }
}

void ReadMore(const Json &doc, Data &data) {
    ReadQuests(doc, data);
    if (doc.contains("mutations") && doc["mutations"].is_array()) {
        data.mutations.clear();
        for (const Json &j : doc["mutations"]) {
            if (!j.is_object() || data.mutations.size() >= kMaxMutations) {
                continue;
            }
            Mutation m;
            m.name = j.value("name", std::string("Odd"));
            m.chance = std::clamp(Num(j, "chance", m.chance), 0.0f, 1.0f);
            if (j.contains("tint") && j["tint"].is_array() && j["tint"].size() == 3) {
                for (int i = 0; i < 3; i++) {
                    m.tint[i] = std::clamp(j["tint"][i].is_number() ? j["tint"][i].get<float>() : 0.0f, 0.0f, 255.0f);
                }
            }
            m.points = std::clamp(Num(j, "points", m.points), 0.0f, 20.0f);
            data.mutations.push_back(std::move(m));
        }
    }
    if (doc.contains("odd_catches") && doc["odd_catches"].is_array()) {
        data.odd.clear();
        for (const Json &j : doc["odd_catches"]) {
            if (!j.is_object() || data.odd.size() >= kMaxOdd) {
                continue;
            }
            OddCatch o;
            o.name = j.value("name", std::string("Something"));
            o.chance = std::clamp(Num(j, "chance", o.chance), 0.0f, 1.0f);
            o.spot = Int(j, "spot", -1);
            o.item = std::max(0, Int(j, "item", 0));
            o.points = std::clamp(Int(j, "points", 0), 0, 9999);
            o.rumour = j.value("rumour", false);
            data.odd.push_back(std::move(o));
        }
    }
    for (const auto &[key, value] : doc.value("foods", Json::object()).items()) {
        for (int b = 0; b < kBaits; b++) {
            if (key == kBaitNames[b] && value.is_object()) {
                Food &f = data.foods[b];
                for (int s = 0; s < kStats; s++) {
                    f.stat[s] = std::clamp(Int(value, kStatNames[s], f.stat[s]), -20, 20);
                }
                f.growth = std::clamp(Int(value, "growth", f.growth), 0, 20);
                f.swap_sex = value.value("swap_sex", f.swap_sex);
            }
        }
    }
    if (doc.contains("races") && doc["races"].is_array() && !doc["races"].empty()) {
        data.races.clear();
        for (const Json &j : doc["races"]) {
            if (!j.is_object() || data.races.size() >= kMaxClasses) {
                continue;
            }
            RaceClass r;
            r.name = j.value("name", std::string("Cup"));
            r.level = std::clamp(Int(j, "level", r.level), 1, 100);
            r.points = std::clamp(Int(j, "points", r.points), 0, 9999);
            r.item = std::max(0, Int(j, "item", 0));
            r.rivals = Names(j.value("rivals", Json::array()));
            data.races.push_back(std::move(r));
        }
    }
    if (doc.contains("contests") && doc["contests"].is_array()) {
        data.contests.clear();
        for (const Json &j : doc["contests"]) {
            if (!j.is_object() || data.contests.size() >= kMaxContests) {
                continue;
            }
            Contest c;
            c.name = j.value("name", std::string("Contest"));
            c.spot = std::clamp(Int(j, "spot", 0), -1, 15);
            if (j.contains("time")) {
                c.time = {0, 0, 0, 0};
                ReadKeyed(j["time"], kTimes, c.time);
            }
            c.goal = j.value("goal", c.goal);
            c.catches = std::clamp(Int(j, "catches", c.catches), 1, 20);
            for (const Json &r : j.value("rivals", Json::array())) {
                if (r.is_object()) {
                    c.rivals.emplace_back(r.value("name", std::string("?")), std::clamp(Num(r, "skill", 0.5f), 0.0f, 1.0f));
                }
            }
            c.item = std::max(0, Int(j, "item", 0));
            c.points = std::clamp(Int(j, "points", c.points), 0, 9999);
            c.needs = std::clamp(Int(j, "needs", 0), 0, kMaxContests);
            data.contests.push_back(std::move(c));
        }
    }
    data.tank = std::clamp(Int(doc, "tank", data.tank), 1, kMaxTank);
}

// The data as fishing.json writes it: KZ_FISHING_EXPORT=<file> writes what the game uses, whole, when it is read.
// The Mod Manager's fishing editor starts from that (mods\Fishing Overhaul\defaults\fishing.json).
double Round(float v) { // 0.2f writes as 0.2, not 0.20000000298
    return std::round(static_cast<double>(v) * 10000.0) / 10000.0;
}

// "place": {"town", "angler": [x, y, z, facing], "fish_area": [min x, min z, max x, max z], "water": [near, far], "radius"}.
template <std::size_t N>
std::array<float, N> Floats(const Json &j, const char *key, std::array<float, N> fallback) {
    if (j.contains(key) && j[key].is_array() && j[key].size() == N) {
        for (std::size_t i = 0; i < N; i++) {
            fallback[i] = j[key][i].is_number() ? j[key][i].get<float>() : fallback[i];
        }
    }
    return fallback;
}

Place ReadPlace(const Json &j) {
    Place p;
    if (!j.is_object()) {
        return p; // null: the spot has no place
    }
    p.town = std::clamp(Int(j, "town", -1), -1, 99);
    p.angler = Floats(j, "angler", p.angler);
    p.fish_area = Floats(j, "fish_area", p.fish_area);
    if (p.fish_area[0] > p.fish_area[2]) {
        std::swap(p.fish_area[0], p.fish_area[2]);
    }
    if (p.fish_area[1] > p.fish_area[3]) {
        std::swap(p.fish_area[1], p.fish_area[3]);
    }
    p.water = Floats(j, "water", p.water);
    p.radius = std::clamp(Num(j, "radius", p.radius), 5.0f, 200.0f);
    p.river = j.value("river", false);
    if (j.contains("shore") && j["shore"].is_number()) { // the height of the town's own water
        p.shore = true;
        p.level = j["shore"].get<float>();
    }
    if (j.contains("joins") && j["joins"].is_array()) {
        for (const Json &s : j["joins"]) {
            if (s.is_number_integer()) {
                p.joins.push_back(s.get<int>());
            }
        }
    }
    return p;
}

template <std::size_t N>
Json Keyed(const std::array<float, N> &values, const std::array<const char *, N> &keys, bool skip_zero) {
    Json out = Json::object();
    for (std::size_t i = 0; i < N; i++) {
        if (!skip_zero || values[i] != 0.0f) {
            out[keys[i]] = Round(values[i]);
        }
    }
    return out;
}

Json ToJson(const Data &d) {
    Json doc = Json::object();
    doc["fights"] = d.fights;
    doc["fish"] = Json::object();
    for (std::size_t id = 0; id < d.fish.size(); id++) {
        const FishDef &f = d.fish[id];
        if (f.model < 0) {
            continue;
        }
        doc["fish"][std::to_string(id)] = {{"name", f.name}, {"looks_like", f.model}, {"size", {Round(f.usual), Round(f.largest)}},
                                           {"points", {f.points_min, f.points_max}}, {"bait", Keyed(f.bait, kBaitNames, true)},
                                           {"fight", Round(f.fight)}, {"legend", f.legend},
                                           {"tint", {Round(f.tint[0]), Round(f.tint[1]), Round(f.tint[2])}}, {"magic", Round(f.magic)},
                                           {"heft", Round(f.heft)}};
        if (f.rarity >= 0 && f.rarity < kRarities) {
            doc["fish"][std::to_string(id)]["rarity"] = kRarityNames[f.rarity];
        }
    }
    doc["spots"] = Json::object();
    for (std::size_t n = 0; n < d.spots.size(); n++) {
        const Spot &spot = d.spots[n];
        Json        fish = Json::array();
        for (const Spawn &s : spot.fish) {
            fish.push_back({{"fish", s.fish}, {"weight", Round(s.weight)}, {"time", Keyed(s.time, kTimes, false)},
                            {"weather", Keyed(s.weather, kWeathers, false)}, {"season", Keyed(s.season, kSeasons, false)},
                            {"tide", {Round(s.tide[0]), Round(s.tide[1])}}, {"full_moon", Round(s.full_moon)}, {"boat", s.boat}});
        }
        doc["spots"][std::to_string(n)] = {{"name", spot.name}, {"count", spot.count}, {"rain_bonus", spot.rain_bonus}, {"fish", fish}};
        if (const Place &p = spot.place; p.town >= 0) {
            auto r = [](auto a) { Json out = Json::array(); for (float v : a) { out.push_back(Round(v)); } return out; };
            Json &out = doc["spots"][std::to_string(n)]["place"];
            out = p.river   ? Json{{"town", p.town}, {"river", true}}
                  : p.shore ? Json{{"town", p.town}, {"shore", Round(p.level)}, {"fish_area", r(p.fish_area)}}
                          : Json{{"town", p.town}, {"angler", r(p.angler)}, {"fish_area", r(p.fish_area)}, {"water", r(p.water)},
                                 {"radius", Round(p.radius)}};
            if (!p.joins.empty()) {
                out["joins"] = p.joins;
            }
        }
    }
    doc["rods"] = Json::array();
    for (const Rod &r : d.rods) {
        Json evolves = Json::array();
        for (const Evolve &e : r.evolves) {
            evolves.push_back({{"rod", e.rod}, {"level", e.level}, {"fish", e.fish}});
        }
        doc["rods"].push_back({{"name", r.name}, {"price", r.price}, {"line", Round(r.line)}, {"reel", Round(r.reel)},
                               {"sensitivity", Round(r.sensitivity)}, {"control", Round(r.control)}, {"magic", Round(r.magic)},
                               {"evolves", evolves}});
    }
    doc["lures"] = Json::array();
    for (const Lure &l : d.lures) {
        Json fish = Json::object();
        for (const auto &[id, times] : l.fish) {
            fish[std::to_string(id)] = Round(times);
        }
        doc["lures"].push_back({{"name", l.name}, {"legend", Round(l.legend)}, {"size", Round(l.size)}, {"points", Round(l.points)}, {"fish", fish}});
    }
    doc["prizes"] = Json::array();
    for (const Prize &p : d.prizes) {
        doc["prizes"].push_back({{"goal", p.goal}, {"count", p.count}, {"fish", p.fish}, {"item", p.item}, {"lure", p.lure},
                                 {"rod", p.rod}, {"points", p.points}, {"gear", p.gear}});
    }
    doc["ranks"] = Json::array();
    for (const Rank &r : d.ranks) {
        doc["ranks"].push_back({{"name", r.name}, {"kinds", r.kinds}, {"legends", r.legends}, {"contests", r.contests}, {"points", r.points}});
    }
    doc["gear"] = Json::array();
    for (const Gear &g : d.gear) {
        doc["gear"].push_back({{"name", g.name}, {"kind", kGearKindNames[g.kind]}, {"price", g.price}, {"line", Round(g.line)},
                               {"reel", Round(g.reel)}, {"sensitivity", Round(g.sensitivity)}, {"control", Round(g.control)},
                               {"magic", Round(g.magic)}, {"hold", Round(g.hold)}, {"size", Round(g.size)}, {"deep", Round(g.deep)}});
    }
    doc["boats"] = Json::array();
    for (const Boat &b : d.boats) {
        doc["boats"].push_back({{"name", b.name}, {"price", b.price}, {"kinds", b.kinds}, {"legends", b.legends}, {"size", Round(b.size)}});
    }
    doc["stages"] = Json::array();
    for (const Stage &st : d.stages) {
        doc["stages"].push_back({{"at", Round(st.at)}, {"text", st.text}, {"strength", Round(st.strength)}, {"rally", Round(st.rally)}});
    }
    doc["mutations"] = Json::array();
    for (const Mutation &m : d.mutations) {
        doc["mutations"].push_back({{"name", m.name}, {"chance", Round(m.chance)}, {"tint", {Round(m.tint[0]), Round(m.tint[1]), Round(m.tint[2])}},
                                    {"points", Round(m.points)}});
    }
    doc["odd_catches"] = Json::array();
    for (const OddCatch &o : d.odd) {
        doc["odd_catches"].push_back({{"name", o.name}, {"chance", Round(o.chance)}, {"spot", o.spot}, {"item", o.item},
                                      {"points", o.points}, {"rumour", o.rumour}});
    }
    doc["foods"] = Json::object();
    for (int b = 0; b < kBaits; b++) {
        Json f = {{"growth", d.foods[b].growth}, {"swap_sex", d.foods[b].swap_sex}};
        for (int s = 0; s < kStats; s++) {
            f[kStatNames[s]] = d.foods[b].stat[s];
        }
        doc["foods"][kBaitNames[b]] = f;
    }
    doc["races"] = Json::array();
    for (const RaceClass &r : d.races) {
        doc["races"].push_back({{"name", r.name}, {"level", r.level}, {"points", r.points}, {"item", r.item}, {"rivals", r.rivals}});
    }
    doc["contests"] = Json::array();
    for (const Contest &c : d.contests) {
        Json rivals = Json::array();
        for (const auto &[name, skill] : c.rivals) {
            rivals.push_back({{"name", name}, {"skill", Round(skill)}});
        }
        doc["contests"].push_back({{"name", c.name}, {"spot", c.spot}, {"time", Keyed(c.time, kTimes, false)}, {"goal", c.goal},
                                   {"catches", c.catches}, {"rivals", rivals}, {"item", c.item}, {"points", c.points},
                                   {"needs", c.needs}});
    }
    doc["tank"] = d.tank;
    doc["rod_levels"] = d.rod_levels;
    doc["quests"] = Json::array();
    for (const Quest &q : d.quests) {
        doc["quests"].push_back({{"giver", q.giver}, {"text", q.text}, {"fish", q.fish}, {"min_cm", q.min_cm}, {"colour", q.colour},
                                 {"time", q.time}, {"spot", q.spot}, {"item", q.item}, {"points", q.points}, {"after", q.after},
                                 {"town", q.town}, {"villager", q.villager}});
    }
    return doc;
}

bool g_fish_reload = false; // the console's "fish reload": read fishing.json again

const Data &FishData() {
    static Data data;
    if (data.generation == dc::data::DataReadGeneration() && !g_fish_reload) {
        return data;
    }
    g_fish_reload = false;
    data = Defaults();
    data.generation = dc::data::DataReadGeneration();
    std::vector<std::uint8_t> bytes;
    if (dc::data::DataFileExists("fishing.json") && dc::data::DataReadReadFile("fishing.json", bytes)) {
        try {
            const Json doc = Json::parse(bytes.begin(), bytes.end());
            data.fights = doc.value("fights", data.fights);
            // "fish": {"<number>": {...}}: a fish the mod has (0-54) changes, a new number (up to 63) is a new fish.
            for (const auto &[key, value] : doc.value("fish", Json::object()).items()) {
                const int id = std::atoi(key.c_str());
                if (id < 0 || id >= kMaxFish || !value.is_object()) {
                    std::fprintf(stderr, "fishing: fishing.json: fish \"%s\" skipped (0 to %d)\n", key.c_str(), kMaxFish - 1);
                    continue;
                }
                if (id >= static_cast<int>(data.fish.size())) {
                    data.fish.resize(id + 1);
                }
                ReadFish(value, data.fish[id], data.fish);
            }
            // "spots": {"<0-4>": {"name", "count", "rain_bonus", "fish": [{"fish", "weight", "time", "weather", "season"}]}}
            for (const auto &[key, value] : doc.value("spots", Json::object()).items()) {
                const int n = std::atoi(key.c_str());
                if (n < 0 || n > 15 || !value.is_object()) {
                    continue;
                }
                if (n >= static_cast<int>(data.spots.size())) {
                    data.spots.resize(n + 1);
                }
                Spot &spot = data.spots[n];
                spot.name = value.value("name", spot.name);
                spot.count = std::clamp(value.value("count", spot.count), 1, kSlots);
                spot.rain_bonus = std::clamp(value.value("rain_bonus", spot.rain_bonus), 0, kSlots);
                if (value.contains("place")) {
                    spot.place = ReadPlace(value["place"]);
                }
                if (value.contains("fish") && value["fish"].is_array()) {
                    spot.fish.clear();
                    for (const Json &s : value["fish"]) {
                        if (s.is_object()) {
                            spot.fish.push_back(ReadSpawn(s));
                        }
                    }
                }
            }
            ReadTackle(doc, data);
            ReadMore(doc, data);
            std::fprintf(stderr, "fishing: fishing.json read (%zu fish, %zu spots, %zu rods, %zu lures, %zu prizes, %zu contests)\n",
                         data.fish.size(), data.spots.size(), data.rods.size(), data.lures.size(), data.prizes.size(),
                         data.contests.size());
        } catch (const std::exception &error) {
            std::fprintf(stderr, "fishing: fishing.json not used: %s\n", error.what());
        }
    }
    // A fish with no model of its own (a new number never given "looks_like") cannot swim.
    for (Spot &spot : data.spots) {
        std::erase_if(spot.fish, [&](const Spawn &s) {
            return s.fish < 0 || s.fish >= static_cast<int>(data.fish.size()) || data.fish[s.fish].model < 0;
        });
    }
    if (const char *path = std::getenv("KZ_FISHING_EXPORT"); path != nullptr && *path != '\0') {
        if (std::FILE *out = std::fopen(path, "wb"); out != nullptr) {
            const std::string text = ToJson(data).dump(2) + "\n";
            std::fwrite(text.data(), 1, text.size(), out);
            std::fclose(out);
            std::fprintf(stderr, "fishing: wrote %s\n", path);
        }
    }
    return data;
}

// ---------------------------------------------------------------- now: time, weather, season

int TimeNow() {
    return SaveData != nullptr ? std::clamp(EdGetTime(SaveData->GetNowTime()), 0, 3) : 0;
}

float LureOdds(int fish);          // the lure on (below)
float MasterOdds(const Spawn &s);  // v0.7: boats, tides, the moon, the float, a companion (below)

float Odds(const Spawn &s) {
    float w = s.weight * s.time[TimeNow()] * LureOdds(s.fish) * MasterOdds(s);
    if (const int weather = FishingWeather(); weather >= 0 && weather < 5) {
        w *= s.weather[weather];
    }
    if (const int season = FishingSeason(); season >= 0 && season < 4) {
        w *= s.season[season];
    }
    return w;
}

bool Wet() {
    const int weather = FishingWeather();
    return weather == 1 || weather == 2;
}

// ---------------------------------------------------------------- the guide's record (save slot)

struct FishCount {
    std::uint16_t caught;
    std::uint16_t best_cm; // as the game shows it: size * 10
};
constexpr int kGuideFish = 46; // fish 0-45 are in the guide's record, 46-63 in MoreRecord

struct GuideRecord {
    char      tag[8];
    FishCount fish[kGuideFish];
};
static_assert(sizeof(GuideRecord) == 192);
constexpr char kTag[8] = {'F', 'I', 'S', 'H', 'O', 'V', '1', 0};

GuideRecord *Rec(bool create) {
    if (SaveData == nullptr) {
        return nullptr;
    }
    auto *r = reinterpret_cast<GuideRecord *>(SaveData->FishingGuideBytes());
    if (std::memcmp(r->tag, kTag, sizeof(kTag)) == 0) {
        return r;
    }
    if (!create) {
        return nullptr;
    }
    std::memset(static_cast<void *>(r), 0, sizeof(GuideRecord));
    std::memcpy(r->tag, kTag, sizeof(kTag));
    return r;
}

// v0.4's record: 112 bytes in the save's unk_5E0 (after the game's fish records; retail never touches it).
struct MoreRecord {
    char          tag[4];
    FishCount     fish[kMaxFish - kGuideFish];
    std::uint8_t  colours[kMaxFish - 48]; // fish 48-63 (the extra record has 0-47)
    std::uint16_t rod_xp[kMaxRods - 8];   // rods 8-11 (the tackle record has 0-7)
    std::uint32_t quests_done;            // a bit per villager request done
    std::uint8_t  boats_owned;            // v0.7: a bit per boat
    std::uint8_t  rank_reached;           // v0.7: the highest rank given its points, plus one
    std::uint8_t  gear_on[2];             // v0.7: per gear kind a nibble: the piece on the rod, its place among its kind
    std::uint8_t  spare[4];
};
static_assert(sizeof(MoreRecord) == 112);
constexpr char kMoreTag[4] = {'F', 'O', 'Y', '1'};

MoreRecord *More(bool create) {
    if (SaveData == nullptr) {
        return nullptr;
    }
    auto *m = reinterpret_cast<MoreRecord *>(SaveData->FishingMoreBytes());
    if (std::memcmp(m->tag, kMoreTag, sizeof(kMoreTag)) == 0) {
        return m;
    }
    if (!create) {
        return nullptr;
    }
    std::memset(static_cast<void *>(m), 0, sizeof(MoreRecord));
    std::memcpy(m->tag, kMoreTag, sizeof(kMoreTag));
    return m;
}

FishCount *Count(int id, bool create) {
    if (id < 0 || id >= kMaxFish) {
        return nullptr;
    }
    if (id < kGuideFish) {
        GuideRecord *r = Rec(create);
        return r != nullptr ? &r->fish[id] : nullptr;
    }
    MoreRecord *m = More(create);
    return m != nullptr ? &m->fish[id - kGuideFish] : nullptr;
}

int Caught(int id) {
    const FishCount *c = Count(id, false);
    return c != nullptr ? c->caught : 0;
}

// Tackle: the rods and lures you have, and the prizes given. 32 bytes just before the guide's record.
struct TackleRecord {
    char          tag[4];
    std::uint8_t  rod;         // the rod in use
    std::uint8_t  rods_owned;  // a bit per rod (the first is always yours)
    std::uint8_t  lure;        // the lure on, plus one (0: none)
    std::uint8_t  rods_owned2; // rods 8-11
    std::uint16_t lures_owned; // a bit per lure
    std::uint16_t unused2;
    std::uint32_t prizes;      // a bit per prize given
    std::uint16_t rod_xp[8];   // each rod's experience (v0.4; zero before)
};
static_assert(sizeof(TackleRecord) == 32);
constexpr char kTackleTag[4] = {'F', 'O', 'T', '1'};

TackleRecord *Tackle(bool create) {
    if (SaveData == nullptr) {
        return nullptr;
    }
    auto *t = reinterpret_cast<TackleRecord *>(SaveData->FishingGuideBytes() - sizeof(TackleRecord));
    if (std::memcmp(t->tag, kTackleTag, sizeof(kTackleTag)) == 0) {
        return t;
    }
    if (!create) {
        return nullptr;
    }
    std::memset(static_cast<void *>(t), 0, sizeof(TackleRecord));
    std::memcpy(t->tag, kTackleTag, sizeof(kTackleTag));
    t->rods_owned = 1;
    return t;
}

bool HasRod(int i) {
    const TackleRecord *t = Tackle(false);
    const unsigned      owned = t != nullptr ? t->rods_owned | t->rods_owned2 << 8 : 1u;
    return i == 0 || (i > 0 && i < kMaxRods && (owned >> i & 1) != 0);
}

void GiveRod(TackleRecord *t, int i) {
    if (i >= 0 && i < 8) {
        t->rods_owned = static_cast<std::uint8_t>(t->rods_owned | 1u << i);
    } else if (i >= 8 && i < kMaxRods) {
        t->rods_owned2 = static_cast<std::uint8_t>(t->rods_owned2 | 1u << (i - 8));
    }
}

std::uint16_t *RodXp(int i, bool create) {
    if (i < 0 || i >= kMaxRods) {
        return nullptr;
    }
    if (i < 8) {
        TackleRecord *t = Tackle(create);
        return t != nullptr ? &t->rod_xp[i] : nullptr;
    }
    MoreRecord *m = More(create);
    return m != nullptr ? &m->rod_xp[i - 8] : nullptr;
}

int RodXpOf(int i) {
    const std::uint16_t *xp = RodXp(i, false);
    return xp != nullptr ? *xp : 0;
}

// A rod's +level (0-5), as a weapon's: from the experience its catches gave it.
int RodLevel(int i) {
    const auto &levels = FishData().rod_levels;
    int         lv = 0;
    while (lv < kRodLevels && RodXpOf(i) >= levels[lv]) {
        lv++;
    }
    return lv;
}

// Rod i as it fishes now: each +level a little stronger, faster and finer.
Rod RodStats(int i) {
    const Data &d = FishData();
    if (i < 0 || i >= static_cast<int>(d.rods.size())) {
        return Rod{};
    }
    Rod         r = d.rods[i];
    const float lv = static_cast<float>(RodLevel(i));
    r.line *= 1.0f + 0.04f * lv;
    r.reel *= 1.0f + 0.04f * lv;
    r.sensitivity = std::min(1.0f, r.sensitivity + 0.04f * lv);
    r.control = std::min(1.0f, r.control + 0.04f * lv);
    return r;
}

// The rod rod i can grow into now (its level reached, its fish caught, not yours yet), or -1.
int GrowsInto(int i) {
    const Data &d = FishData();
    if (i < 0 || i >= static_cast<int>(d.rods.size()) || !HasRod(i)) {
        return -1;
    }
    for (const Evolve &e : d.rods[i].evolves) {
        if (e.rod >= 0 && e.rod < static_cast<int>(d.rods.size()) && !HasRod(e.rod) && RodLevel(i) >= e.level &&
            (e.fish < 0 || Caught(e.fish) > 0)) {
            return e.rod;
        }
    }
    return -1;
}

// The rod that grows into rod `target`, with how ({-1, nullptr}: none).
std::pair<int, const Evolve *> GrowsFrom(int target) {
    const Data &d = FishData();
    for (int i = 0; i < static_cast<int>(d.rods.size()); i++) {
        for (const Evolve &e : d.rods[i].evolves) {
            if (e.rod == target) {
                return {i, &e};
            }
        }
    }
    return {-1, nullptr};
}

bool HasLure(int i) {
    const TackleRecord *t = Tackle(false);
    return t != nullptr && i >= 0 && i < 16 && (t->lures_owned >> i & 1) != 0;
}

int RodIndex() {
    const TackleRecord *t = Tackle(false);
    const int           n = static_cast<int>(FishData().rods.size());
    return t != nullptr && t->rod < n && HasRod(t->rod) ? t->rod : 0;
}

Rod WithGear(Rod r); // v0.7: the reel, line, hook and float on it (below)

Rod RodNow() {
    return WithGear(RodStats(RodIndex()));
}

int LureIndex() {
    const TackleRecord *t = Tackle(false);
    const int           i = t != nullptr ? t->lure - 1 : -1;
    return i >= 0 && i < static_cast<int>(FishData().lures.size()) && HasLure(i) ? i : -1;
}

const Lure *LureNow() {
    const int i = LureIndex();
    return i >= 0 ? &FishData().lures[i] : nullptr;
}

float LureOdds(int fish) {
    const Lure *l = LureNow();
    if (l == nullptr) {
        return 1.0f;
    }
    const Data &d = FishData();
    float       m = fish >= 0 && fish < static_cast<int>(d.fish.size()) && d.fish[fish].legend ? l->legend : 1.0f;
    for (const auto &[id, times] : l->fish) {
        m *= id == fish ? times : 1.0f;
    }
    return m;
}

// The aquarium, races, contests and colourings seen: 256 bytes just before the tackle record (the save slot's
// spare bytes have 260 left there).
struct KeptFish {
    std::uint8_t  kind;      // its number in the data, plus one (0: an empty place)
    std::uint8_t  flags;     // bit 0 female, bits 1-3 its colouring (a mutation, plus one), bits 4-7 race classes won
    std::uint16_t cm;        // its size as the game shows it
    std::uint8_t  stat[kStats];
    std::uint8_t  feeds;     // feedings left before it stops eating
    std::uint8_t  grow;      // food eaten toward its next growth
    std::uint8_t  fatigue;   // races since it rested (each fish caught rests it a little)
    std::uint8_t  bred;      // times it has bred
    std::uint8_t  wins;
    std::uint8_t  races;
    std::uint8_t  traits;    // v0.7: bits 0-3 its temper (0 calm .. 15 fierce), bits 4-5 its age (0 young, 1 grown, 2 old)
};
static_assert(sizeof(KeptFish) == 16);

struct ExtraRecord {
    char          tag[4];
    KeptFish      tank[kMaxTank];
    std::uint8_t  colours[48];       // per fish: a bit per colouring caught
    std::uint32_t odd_found;         // a bit per odd catch found
    std::uint8_t  contest_won[kMaxContests];  // times won
    std::uint16_t contest_best[kMaxContests]; // best score
    std::uint8_t  contest_now;       // the contest under way, plus one
    std::uint8_t  contest_left;      // catches left in it
    std::uint16_t contest_score;
    std::uint8_t  races_won[kMaxClasses];
    std::uint8_t  seed[4];                // the contest rivals' luck (was spare[0..3])
    std::uint8_t  gear_owned[kGearKinds]; // v0.7: of each kind, a bit per piece (the first is always yours)
};
static_assert(sizeof(ExtraRecord) == 256);
constexpr char kExtraTag[4] = {'F', 'O', 'X', '1'};

ExtraRecord *Extra(bool create) {
    if (SaveData == nullptr) {
        return nullptr;
    }
    auto *x = reinterpret_cast<ExtraRecord *>(SaveData->FishingGuideBytes() - sizeof(TackleRecord) - sizeof(ExtraRecord));
    if (std::memcmp(x->tag, kExtraTag, sizeof(kExtraTag)) == 0) {
        return x;
    }
    if (!create) {
        return nullptr;
    }
    std::memset(static_cast<void *>(x), 0, sizeof(ExtraRecord));
    std::memcpy(x->tag, kExtraTag, sizeof(kExtraTag));
    return x;
}

// Per fish: a bit per colouring caught.
std::uint8_t *ColoursOf(int id, bool create) {
    if (id >= 0 && id < 48) {
        ExtraRecord *x = Extra(create);
        return x != nullptr ? &x->colours[id] : nullptr;
    }
    MoreRecord *m = id >= 48 && id < kMaxFish ? More(create) : nullptr;
    return m != nullptr ? &m->colours[id - 48] : nullptr;
}

int ColourOf(const KeptFish &k) {
    return (k.flags >> 1 & 7) - 1; // -1: plain
}

bool Female(const KeptFish &k) {
    return (k.flags & 1) != 0;
}

// ---------------------------------------------------------------- v0.7: the tackle box and boats

// Gear g's place among its kind (the save's bit), or -1.
int GearPlace(int g) {
    const auto &all = FishData().gear;
    if (g < 0 || g >= static_cast<int>(all.size())) {
        return -1;
    }
    int place = 0;
    for (int i = 0; i < g; i++) {
        place += all[i].kind == all[g].kind ? 1 : 0;
    }
    return place < kMaxGear ? place : -1;
}

bool HasGear(int g) {
    const int place = GearPlace(g);
    if (place == 0) {
        return true; // the first of each kind
    }
    const ExtraRecord *x = Extra(false);
    return place > 0 && x != nullptr && (x->gear_owned[FishData().gear[g].kind] >> place & 1) != 0;
}

void GiveGear(int g) {
    const int    place = GearPlace(g);
    ExtraRecord *x = place >= 0 ? Extra(true) : nullptr;
    if (x != nullptr) {
        auto &bits = x->gear_owned[FishData().gear[g].kind];
        bits = static_cast<std::uint8_t>(bits | 1u << place);
    }
}

// The piece of this kind on the rod (its number in the gear list), or -1.
int GearOn(int kind) {
    const auto        &all = FishData().gear;
    const MoreRecord *m = More(false);
    const int         want = m != nullptr ? m->gear_on[kind / 2] >> (kind % 2 * 4) & 15 : 0;
    int                first = -1;
    for (int g = 0; g < static_cast<int>(all.size()); g++) {
        if (all[g].kind != kind) {
            continue;
        }
        first = first < 0 ? g : first;
        if (GearPlace(g) == want && HasGear(g)) {
            return g;
        }
    }
    return first;
}

const Gear *GearNow(int kind) {
    const int g = GearOn(kind);
    return g >= 0 ? &FishData().gear[g] : nullptr;
}

Rod WithGear(Rod r) {
    for (int kind = 0; kind < kGearKinds; kind++) {
        if (const Gear *g = GearNow(kind); g != nullptr) {
            r.line *= g->line;
            r.reel *= g->reel;
            r.sensitivity = std::clamp(r.sensitivity + g->sensitivity, 0.0f, 1.0f);
            r.control = std::clamp(r.control + g->control, 0.0f, 1.0f);
            r.magic = std::clamp(r.magic + g->magic, 0.0f, 1.0f);
        }
    }
    return r;
}

float GearSum(float Gear::*field) {
    float sum = 0.0f;
    for (int kind = 0; kind < kGearKinds; kind++) {
        if (const Gear *g = GearNow(kind); g != nullptr) {
            sum += g->*field;
        }
    }
    return sum;
}

bool HasBoat(int b) {
    const MoreRecord *m = More(false);
    return m != nullptr && b >= 0 && b < 8 && (m->boats_owned >> b & 1) != 0;
}

// The best boat you have, 1 up (0: none). Only Queens' sea has use for one.
int BoatLevel() {
    for (int b = static_cast<int>(FishData().boats.size()) - 1; b >= 0; b--) {
        if (HasBoat(b)) {
            return b + 1;
        }
    }
    return 0;
}

// The tide at the sea, from the town clock (two a day): -1 low, 0 between, 1 high.
int Tide() {
    if (SaveData == nullptr) {
        return 0;
    }
    const float t = std::sin(SaveData->GetNowTime() * (2.0f * 3.14159265f / 6.0f));
    return t > 0.35f ? 1 : t < -0.35f ? -1 : 0;
}

// The moon, by the day count: 0 new .. 4 full .. 7 (an eight-day month). Full: 4.
int Moon() {
    return SaveData != nullptr ? ((SaveData->GetDay() % 8) + 8) % 8 : 0;
}

bool FullMoonNight() {
    const int t = SaveData != nullptr ? std::clamp(EdGetTime(SaveData->GetNowTime()), 0, 3) : 0;
    return Moon() == 4 && t == 2;
}

std::string MoonName() {
    static constexpr std::array<const char *, 8> kNames = {"New moon", "Waxing crescent", "First quarter", "Waxing gibbous",
                                                           "Full moon", "Waning gibbous", "Last quarter", "Waning crescent"};
    return LocalizeText(std::format("fishing.moon.{}", Moon()), kNames[Moon()]);
}

bool SeaSpot(int spot) {
    return spot == 3 || spot == 8;
}

// Out at sea: Queens' dock (spot 3) with a boat to row out in.
bool AtSea(int spot) {
    return spot == 3 && BoatLevel() > 0;
}

// A fish's temper and age (KeptFish::traits) in words.
std::string TraitText(int traits) {
    const int         temper = traits & 15, age = traits >> 4 & 3;
    const std::string t = temper >= 12 ? LocalizeText("fishing.trait.fierce", "Fierce")
                          : temper >= 8 ? LocalizeText("fishing.trait.bold", "Bold")
                          : temper >= 4 ? LocalizeText("fishing.trait.steady", "Steady")
                                        : LocalizeText("fishing.trait.calm", "Calm");
    const std::string a = age == 0 ? LocalizeText("fishing.trait.young", "young")
                          : age == 2 ? LocalizeText("fishing.trait.old", "old")
                                     : LocalizeText("fishing.trait.grown", "grown");
    return t + ", " + a;
}

// A fish's rarity (kRarityNames): its own, or by how much of the bites it takes where it swims most.
int Rarity(int id) {
    const Data &d = FishData();
    if (id < 0 || id >= static_cast<int>(d.fish.size())) {
        return 0;
    }
    const FishDef &f = d.fish[id];
    if (f.rarity >= 0) {
        return f.rarity;
    }
    if (f.legend) {
        return f.magic >= 0.8f || f.fight >= 1.4f ? 5 : 4;
    }
    float share = 0.0f;
    for (const Spot &spot : d.spots) {
        float total = 0.0f, own = 0.0f;
        for (const Spawn &s : spot.fish) {
            total += s.weight;
            own += s.fish == id ? s.weight : 0.0f;
        }
        share = total > 0.0f ? std::max(share, own / total) : share;
    }
    return share >= 0.14f ? 0 : share >= 0.08f ? 1 : share >= 0.03f ? 2 : 3;
}

// ---------------------------------------------------------------- the fight

enum FightEnd { kFighting = 0, kLanded = 1, kSnapped = -1, kEscaped = -2, kSlipped = -3 };

struct Fight {
    float         strength = 0.3f;
    float         line = 1.0f;     // how much line is out: 0 landed, kEscape gone
    float         tension = 0.25f; // 1: the line is at breaking point
    float         stamina = 1.0f;
    bool          running = false;
    int           run_dir = 0; // -1 left, +1 right, 0 straight down
    float         run_power = 0.0f;
    int           timer = 30;
    int           over = 0; // frames at breaking point
    float         pull = 0.0f;
    std::uint32_t rng = 1;
    float         line_strength = 1.0f; // the rod's
    float         reel_speed = 1.0f;
    float         control = 0.0f; // the rod's: its runs pull less
    float         drag = 1.0f;    // L1/R1: high reels faster and tires it, but strains the line; low lets line out
    float         temper = 0.5f;  // v0.7: 0 calm .. 1 fierce: a fierce fish rests less between runs
    float         escape = 1.0f;  // v0.7: a barbed hook: how much further it must run to throw it
};
constexpr float kEscape = 1.6f;
constexpr int   kSnapFrames = 18;

float FightRand(Fight &f) {
    f.rng ^= f.rng << 13;
    f.rng ^= f.rng >> 17;
    f.rng ^= f.rng << 5;
    return static_cast<float>(f.rng >> 8) * (1.0f / 16777216.0f);
}

// One frame (1/60 s). reel: cross held; steer: the left stick, -1 left .. 1 right.
FightEnd FightStep(Fight &f, bool reel, float steer) {
    if (--f.timer <= 0) {
        f.running = !f.running;
        if (f.running) { // a run: hard for a while, to a side or straight down
            f.run_dir = static_cast<int>(FightRand(f) * 3.0f) - 1;
            f.run_power = (0.6f + 0.4f * FightRand(f)) * f.strength;
            f.timer = static_cast<int>(40.0f + FightRand(f) * 70.0f * (0.4f + f.strength));
        } else { // catching its breath: the time to reel in
            f.run_dir = 0;
            f.timer = std::max(25, static_cast<int>((110.0f - 60.0f * std::min(f.strength, 1.2f)) * (0.6f + 0.8f * FightRand(f)) *
                                                    (1.2f - 0.4f * f.temper)));
        }
    }
    const float tired = 0.3f + 0.7f * f.stamina;
    float       pull = f.running ? f.run_power * tired * (1.0f - 0.4f * f.control) : 0.1f * f.strength * tired;
    const bool  countered = f.running && f.run_dir != 0 && steer * static_cast<float>(f.run_dir) < -0.4f;
    const bool  with_it = f.running && f.run_dir != 0 && steer * static_cast<float>(f.run_dir) > 0.4f;
    if (countered) {
        pull *= 0.45f;
    } else if (with_it) {
        pull *= 1.25f;
    }
    f.pull = pull;
    if (reel) {
        f.tension += 0.026f * pull * f.drag / f.line_strength - 0.0025f;
        f.line -= 0.003f * f.reel_speed * (0.5f + 0.5f * f.drag) / (0.7f + f.strength) * std::max(0.0f, 1.0f - 1.1f * pull); // big fish come in slowly
    } else { // the line runs out against the drag: a hard run still strains it
        f.tension += (0.75f * pull * f.drag / f.line_strength - f.tension) * 0.04f;
        f.line += 0.004f * pull / f.drag;
    }
    f.tension = std::clamp(f.tension, 0.0f, 1.0f);
    if (f.running) { // a fish tires running against a held line, faster when steered against
        f.stamina -= (reel ? 0.0022f : 0.0009f) * (countered ? 1.7f : 1.0f) * f.drag / (0.4f + f.strength);
    } else if (!reel) {
        f.stamina += 0.0005f;
    }
    f.stamina = std::clamp(f.stamina, 0.0f, 1.0f);
    if (f.tension >= 0.999f) {
        if (++f.over >= static_cast<int>(kSnapFrames * f.line_strength)) {
            return kSnapped;
        }
    } else {
        f.over = std::max(0, f.over - 2);
    }
    if (f.line <= 0.0f) {
        return kLanded;
    }
    return f.line >= kEscape * f.escape ? kEscaped : kFighting;
}

// ---------------------------------------------------------------- state

int      g_slot[kSlots] = {-1, -1, -1, -1, -1, -1}; // each swimming fish's number in the data
int      g_spot = -1;
int      g_rowed_out = 0; // v0.7: the boat the last "row out" message named
bool     g_in_boat = false; // v0.8: he fishes from the boat this time out (BoardBoat; FishingSpotCount gets him out)
int      g_traits = 0;     // v0.7: the hooked fish's temper and age (KeptFish::traits)
int      g_stage = 0;      // v0.7: a legend's stages passed
int      g_stage_frames = 0;
Fight    g_fight;
bool     g_fighting = false;
int      g_fight_id = -1;
int      g_end = kFighting; // how the last fight ended, for the message after it
int      g_end_frames = 0;
bool     g_guide = false;
int      g_guide_sel = 0;
int      g_guide_top = 0;
int      g_stand_frame = -100; // the last frame the angler stood ready (the guide's hint shows)
int      g_frame = 0;
int      g_banner_id = -1;
int      g_banner_frames = 0;
int      g_banner_cm = 0;
bool     g_banner_new = false;
bool     g_banner_record = false; // bigger than the biggest before
constexpr int kTabs = 7;
int      g_tab = 0; // the guide's page: 0 fish, 1 tackle, 2 prizes, 3 aquarium, 4 contests, 5 requests, 6 tackle box
constexpr std::array<int, kTabs> kTabOrder = {0, 1, 6, 2, 3, 4, 5}; // as shown, left to right
int      g_box_sel = 0; // v0.7: the tackle box page's row
int      g_quest_sel = 0;
// The strike: frames the fish has been on the hook (the game's HOOKED state) before cross; how it went.
int      g_hook_frames = 0;
int      g_strike = 0; // 1 good, 0 fair, -1 late
int      g_strike_frames = 0;
bool     g_slip = false; // its magic is more than the rod's: it slips the hook
constexpr std::array<float, 5> kDrags = {0.6f, 0.8f, 1.0f, 1.2f, 1.4f};
int      g_drag = 2;
int      g_tackle_sel = 0;
int      g_prize_sel = 0;
int      g_prize_top = 0;
std::vector<std::string> g_toasts; // prizes and purchases, shown one at a time at the top
int      g_toast_frames = 0;

// This catch: a colouring, or something odd on the line instead of a fish.
int         g_catch_colour = -1;
int         g_catch_odd = -1;
int         g_banner_colour = -1;
int         g_odd_frames = 0; // the odd catch's banner
int         g_odd_shown = -1;
std::string g_odd_line;
// Keeping the fish just landed: asked once the game's message is read.
bool g_keep_ask = false;
// A kind of the mod's own (a borrowed model): the game's message gets its name, and the game's leaderboard and
// Mardan Garayan count (which go by the model) are put back as they were before the catch.
bool                            g_own_catch = false;
std::array<SV_FISH_DATA, 64>    g_ranks_before{};
int                             g_mardan_before = 0, g_mardan_num_before = 0;
dc::text::GameTextFile          g_catch_text;
bool                            g_catch_overlay = false;
// A placed spot (Place) being fished at, or -1.
int                             g_placed = -1;
// Tests and the console's "fish bite": every fish in the water is this one, or -1.
int                             g_force_fish = -1;
int  g_keep_frames = 0;
int  g_keep_id = -1, g_keep_cm = 0, g_keep_colour = -1, g_fp_before = 0, g_keep_given = 0, g_keep_pick = 0;

// The aquarium and contest pages (tabs 3 and 4).
enum class Mode { kList, kMenu, kFeed, kBreed, kRelease, kRaceClass, kRaceTactics, kRace, kRaceEnd };
Mode g_mode = Mode::kList;
int  g_tank_sel = 0;
int  g_pick = 0;      // the selection in a menu
int  g_race_class = 0;
int  g_contest_sel = 0;

// v0.7: what else changes a fish's odds now, at the spot being fished (g_spot).
float MasterOdds(const Spawn &s) {
    const Data &d = FishData();
    if (s.fish < 0 || s.fish >= static_cast<int>(d.fish.size())) {
        return 1.0f;
    }
    const FishDef &f = d.fish[s.fish];
    float          w = 1.0f;
    if (s.boat > 0 && !(AtSea(g_spot) && BoatLevel() >= s.boat)) {
        return 0.0f; // out of reach from the dock
    }
    if (SeaSpot(g_spot) && Tide() != 0) {
        w *= s.tide[Tide() > 0 ? 1 : 0];
    }
    if (FullMoonNight()) {
        w *= s.full_moon;
    }
    const float deep = GearSum(&Gear::deep);
    w *= f.fight >= 0.45f ? 1.0f + deep : f.fight < 0.3f ? 1.0f - 0.5f * deep : 1.0f;
    switch (FishingPet()) {
    case 2: w *= f.magic > 0.0f ? 1.5f : 1.0f; break;     // the Moon Hare: magical fish
    case 3: w *= f.fight < 0.25f ? 1.3f : 1.0f; break;    // the Harbor Cat: small fish
    case 6: w *= f.magic >= 0.5f ? 1.5f : 1.0f; break;    // the Lost Familiar: spirits
    case 7: w *= f.legend ? 1.5f : 1.0f; break;           // the Abyssal Dragon: the great ones
    default: break;
    }
    return w;
}

int SlotOf(const CFish *fish) {
    if (fish == nullptr || Fish == nullptr) {
        return -1;
    }
    const auto i = fish - Fish;
    return i >= 0 && i < kSlots ? static_cast<int>(i) : -1;
}

float StrengthOf(const FishDef &d, float size) {
    const float big = std::clamp((size - d.usual) / std::max(0.1f, d.largest - d.usual), 0.0f, 1.0f);
    return std::clamp(d.fight * (0.75f + 0.5f * big), 0.04f, 1.5f);
}

// The fish the guide lists: every fish that swims at some spot, in spot order.
std::vector<int> GuideList() {
    const Data      &d = FishData();
    std::vector<int> out;
    for (const Spot &spot : d.spots) {
        for (const Spawn &s : spot.fish) {
            if (s.weight > 0 && std::ranges::find(out, s.fish) == out.end()) {
                out.push_back(s.fish);
            }
        }
    }
    return out;
}

// KZ_FISHING_CHECK=1: plays every fish's fight with a careful angler and a greedy one, many times, and prints how
// each did. A careful angler must land nearly everything; holding reel through a legend's runs must snap the line.
void SelfCheck() {
    const Data &d = FishData();
    std::fprintf(stderr, "fishing check: fish, strength, careful: landed%% avg-seconds, greedy: landed%% snapped%%\n");
    for (std::size_t id = 0; id < d.fish.size(); id++) {
        const FishDef &def = d.fish[id];
        if (def.model < 0) {
            continue;
        }
        for (const float size : {def.usual, def.largest}) {
            int landed[2] = {}, snapped[2] = {}, frames = 0;
            for (int run = 0; run < 200; run++) {
                for (int greedy = 0; greedy < 2; greedy++) {
                    Fight f;
                    f.strength = StrengthOf(def, size);
                    f.rng = 0x9e3779b9u * static_cast<std::uint32_t>(run + 1) + static_cast<std::uint32_t>(id);
                    FightEnd end = kFighting;
                    int      t = 0;
                    for (; t < 60 * 180 && end == kFighting; t++) {
                        const bool  reel = greedy != 0 || f.tension < 0.72f;
                        const float steer = greedy != 0 ? 0.0f : -static_cast<float>(f.run_dir);
                        end = FightStep(f, reel, steer);
                    }
                    landed[greedy] += end == kLanded;
                    snapped[greedy] += end == kSnapped;
                    if (greedy == 0) {
                        frames += t;
                    }
                }
            }
            std::fprintf(stderr, "fishing check: %-16s size %5.1f  strength %.2f  careful %3d%% %5.1fs  greedy %3d%% %3d%%\n",
                         def.name.c_str(), size, StrengthOf(def, size), landed[0] / 2, frames / 200.0f / 60.0f, landed[1] / 2,
                         snapped[1] / 2);
        }
        if (!def.legend) {
            continue;
        }
        // A record legend with each rod: a better rod must land it more often, greedy or careful.
        std::string line;
        for (const Rod &rod : d.rods) {
            int landed[2] = {};
            for (int run = 0; run < 200; run++) {
                for (int greedy = 0; greedy < 2; greedy++) {
                    Fight f;
                    f.strength = StrengthOf(def, def.largest);
                    f.line_strength = rod.line;
                    f.reel_speed = rod.reel;
                    f.control = rod.control;
                    f.rng = 0x85ebca6bu * static_cast<std::uint32_t>(run + 1) + static_cast<std::uint32_t>(id);
                    FightEnd end = kFighting;
                    for (int t = 0; t < 60 * 180 && end == kFighting; t++) {
                        end = FightStep(f, greedy != 0 || f.tension < 0.72f, greedy != 0 ? 0.0f : -static_cast<float>(f.run_dir));
                    }
                    landed[greedy] += end == kLanded;
                }
            }
            line += std::format("  {} {}%/{}%", rod.name, landed[0] / 2, landed[1] / 2);
        }
        std::fprintf(stderr, "fishing check: %-16s largest, careful/greedy by rod:%s\n", def.name.c_str(), line.c_str());
        // By drag, with the first rod: higher drag lands sooner when careful, and snaps more when greedy.
        line.clear();
        for (const float drag : kDrags) {
            int landed = 0, snapped = 0, frames = 0;
            for (int run = 0; run < 200; run++) {
                for (int greedy = 0; greedy < 2; greedy++) {
                    Fight f;
                    f.strength = StrengthOf(def, def.usual);
                    f.drag = drag;
                    f.rng = 0x27d4eb2fu * static_cast<std::uint32_t>(run + 1) + static_cast<std::uint32_t>(id);
                    FightEnd end = kFighting;
                    int      t = 0;
                    for (; t < 60 * 180 && end == kFighting; t++) {
                        end = FightStep(f, greedy != 0 || f.tension < 0.72f, greedy != 0 ? 0.0f : -static_cast<float>(f.run_dir));
                    }
                    landed += greedy == 0 && end == kLanded;
                    snapped += greedy != 0 && end == kSnapped;
                    frames += greedy == 0 ? t : 0;
                }
            }
            line += std::format("  {:.1f}: {}% {:.0f}s {}%", drag, landed / 2, frames / 200.0f / 60.0f, snapped / 2);
        }
        std::fprintf(stderr, "fishing check: %-16s usual, by drag (careful landed, seconds, greedy snapped):%s\n", def.name.c_str(),
                     line.c_str());
    }
}

// ---------------------------------------------------------------- guide text

std::string Join(const std::vector<std::string> &parts, const char *sep = ", ") {
    std::string out;
    for (const std::string &p : parts) {
        out += (out.empty() ? "" : sep) + p;
    }
    return out;
}

std::string Cap(std::string s) {
    if (!s.empty()) {
        s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    }
    return s;
}

// How a fish's odds change over one kind of condition, across the spots it swims at: "Night only", "More at night".
template <std::size_t N>
std::string When(int id, const std::array<const char *, N> &names, std::array<float, N> Spawn::*field, const char *more,
                 const char *only) {
    std::array<float, N> best{};
    bool                 any = false;
    for (const Spot &spot : FishData().spots) {
        for (const Spawn &s : spot.fish) {
            if (s.fish == id) {
                any = true;
                for (std::size_t i = 0; i < N; i++) {
                    best[i] = std::max(best[i], (s.*field)[i]);
                }
            }
        }
    }
    if (!any) {
        return {};
    }
    const float              low = *std::ranges::min_element(best), high = *std::ranges::max_element(best);
    std::vector<std::string> picked;
    if (high <= 0.0f || high - low < 0.05f) {
        return {};
    }
    const bool never = low <= 0.0f;
    for (std::size_t i = 0; i < N; i++) {
        if (never ? best[i] > 0.0f : best[i] >= high - 0.05f) {
            picked.push_back(LocalizeText(std::string("fishing.word.") + names[i], names[i]));
        }
    }
    return LocalizeFormat(LocalizeText(never ? std::string("fishing.only") : std::string("fishing.more"), never ? only : more),
                          {Cap(Join(picked, " / "))});
}

std::string Where(int id) {
    std::vector<std::string> names;
    for (const Spot &spot : FishData().spots) {
        for (const Spawn &s : spot.fish) {
            if (s.fish == id && s.weight > 0 && std::ranges::find(names, spot.name) == names.end()) {
                names.push_back(spot.name);
            }
        }
    }
    return Join(names);
}

std::string Baits(const FishDef &f) {
    std::vector<std::string> loves, likes;
    for (int b = 0; b < kBaits; b++) {
        const std::string name = LocalizeText(std::string("fishing.bait.") + std::to_string(b), kBaitNames[b]);
        if (f.bait[b] >= 0.99f) {
            loves.push_back(name);
        } else if (f.bait[b] >= 0.45f) {
            likes.push_back(name);
        }
    }
    if (loves.empty() && likes.empty()) {
        return LocalizeText("fishing.guide.no_bait", "Hardly ever bites");
    }
    std::string out = Join(loves);
    if (!likes.empty()) {
        out += (out.empty() ? "" : "; also ") + Join(likes);
    }
    return out;
}

// ---------------------------------------------------------------- prizes and ranks

int KindsCaught() {
    int n = 0;
    for (const int id : GuideList()) {
        n += Caught(id) > 0;
    }
    return n;
}

int LegendsCaught() {
    const Data &d = FishData();
    int         n = 0;
    for (const int id : GuideList()) {
        n += d.fish[id].legend && Caught(id) > 0;
    }
    return n;
}

int AllCatches() {
    const GuideRecord *r = Rec(false);
    int                n = 0;
    for (int id = 0; r != nullptr && id < kMaxFish; id++) {
        n += Caught(id);
    }
    return n;
}

// How far a prize's goal has got: {now, needed}.
std::pair<int, int> Progress(const Prize &p) {
    const int all = std::max(1, static_cast<int>(GuideList().size()));
    if (p.goal == "legends") {
        return {LegendsCaught(), p.count};
    }
    if (p.goal == "catches") {
        return {AllCatches(), p.count};
    }
    if (p.goal == "fish") {
        return {Caught(p.fish), p.count};
    }
    if (p.goal == "all") {
        return {KindsCaught(), all};
    }
    return {KindsCaught(), std::min(p.count, all)};
}

std::string FishName(int id) {
    const Data &d = FishData();
    if (id < 0 || id >= static_cast<int>(d.fish.size())) {
        return "?";
    }
    if (Caught(id) > 0) {
        return d.fish[id].name;
    }
    return d.fish[id].legend ? LocalizeFormat(LocalizeText("fishing.guide.legend_of", "the legend of %1"), {Where(id)}) : "???";
}

std::string PrizeText(const Prize &p) {
    const Data              &d = FishData();
    std::vector<std::string> parts;
    if (p.item > 0) {
        parts.push_back(dc::battlemenu::detail::DecodeItemNamePort(p.item, std::format("item {}", p.item)));
    }
    if (p.lure >= 0 && p.lure < static_cast<int>(d.lures.size())) {
        parts.push_back(d.lures[p.lure].name);
    }
    if (p.rod >= 0 && p.rod < static_cast<int>(d.rods.size())) {
        parts.push_back(d.rods[p.rod].name);
    }
    if (p.gear >= 0 && p.gear < static_cast<int>(d.gear.size())) {
        parts.push_back(d.gear[p.gear].name);
    }
    if (p.points > 0) {
        parts.push_back(std::format("{} FP", p.points));
    }
    return Join(parts, " + ");
}

std::string GoalText(const Prize &p) {
    const std::string n = std::to_string(p.count);
    if (p.goal == "legends") {
        return p.count == 1 ? LocalizeText("fishing.goal.legend", "Catch a legend")
                            : LocalizeFormat(LocalizeText("fishing.goal.legends", "Catch %1 legends"), {n});
    }
    if (p.goal == "catches") {
        return LocalizeFormat(LocalizeText("fishing.goal.catches", "Land %1 fish"), {n});
    }
    if (p.goal == "fish") {
        return LocalizeFormat(LocalizeText("fishing.goal.fish", "Catch %1"), {FishName(p.fish)});
    }
    if (p.goal == "all") {
        return LocalizeText("fishing.goal.all", "Fill the fish guide");
    }
    return p.count == 1 ? LocalizeText("fishing.goal.kind", "Catch your first fish")
                        : LocalizeFormat(LocalizeText("fishing.goal.kinds", "Catch %1 kinds of fish"), {n});
}

bool PrizeGiven(int i) {
    const TackleRecord *t = Tackle(false);
    return t != nullptr && i >= 0 && i < kMaxPrizes && (t->prizes >> i & 1) != 0;
}

// Gives every prize whose goal is reached and was not given yet. An item needs room in the bag: without it the
// prize waits for the next catch or the next look at the guide.
void GivePrizes() {
    const Data   &d = FishData();
    TackleRecord *t = d.prizes.empty() ? nullptr : Tackle(true);
    if (t == nullptr) {
        return;
    }
    bool full = false;
    for (int i = 0; i < static_cast<int>(d.prizes.size()) && i < kMaxPrizes; i++) {
        const Prize &p = d.prizes[i];
        const auto [now, need] = Progress(p);
        if (PrizeGiven(i) || now < need) {
            continue;
        }
        if (p.item > 0) {
            CDngStatusData *status = SaveData->GetDngStatus();
            if (status == nullptr || status->CheckItemGet(p.item) != 0) {
                full = true;
                continue;
            }
            status->GetItem(p.item, 0);
        }
        if (p.lure >= 0 && p.lure < kMaxLures) {
            t->lures_owned = static_cast<std::uint16_t>(t->lures_owned | (1u << p.lure));
        }
        GiveRod(t, p.rod);
        GiveGear(p.gear);
        if (p.points > 0) {
            SaveData->AddFishingPoint(p.points);
        }
        t->prizes |= 1u << i;
        g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.prize.got", "Prize!  %1"), {PrizeText(p)}));
        if (std::getenv("KZ_FISHING_LOG") != nullptr) {
            std::fprintf(stderr, "fishing: prize %d given: %s (%s)\n", i, PrizeText(p).c_str(), GoalText(p).c_str());
        }
    }
    if (full) {
        g_toasts.push_back(LocalizeText("fishing.prize.full", "Your bag is full: a prize waits for you"));
    }
}

int RankIndex(); // below

std::string RankName() {
    const int at = RankIndex();
    return at >= 0 ? FishData().ranks[at].name : std::string();
}

// v0.7: the angler's rank goes by kinds, legends and contests won; reaching one gives its points once.
int ContestsWon() {
    const ExtraRecord *x = Extra(false);
    int                won = 0;
    for (int c = 0; x != nullptr && c < kMaxContests; c++) {
        won += x->contest_won[c] > 0 ? 1 : 0;
    }
    return won;
}

int RankIndex() {
    const auto &ranks = FishData().ranks;
    const int   kinds = KindsCaught(), all = static_cast<int>(GuideList().size()), legends = LegendsCaught(), won = ContestsWon();
    int         at = -1;
    for (int r = 0; r < static_cast<int>(ranks.size()); r++) { // in order, lowest first: each needs the one before
        if (kinds < std::min(ranks[r].kinds, all) || legends < ranks[r].legends || won < ranks[r].contests) {
            break;
        }
        at = r;
    }
    return at;
}

void GiveRanks() {
    const auto &ranks = FishData().ranks;
    MoreRecord *m = More(true);
    const int   now = RankIndex();
    if (m == nullptr || now < 0 || now + 1 <= m->rank_reached) {
        return;
    }
    for (int r = std::max<int>(1, m->rank_reached); r <= now; r++) { // the first rank is everyone's from the start
        SaveData->AddFishingPoint(ranks[r].points);
        g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.rank.up", "You are now a %1!  +%2 FP"), {ranks[r].name, std::to_string(ranks[r].points)}));
    }
    m->rank_reached = static_cast<std::uint8_t>(now + 1);
}

std::string Percent(float times) {
    const int change = static_cast<int>(std::lround((times - 1.0f) * 100.0f));
    return change == 0 ? LocalizeText("fishing.tackle.normal", "Normal") : std::format("{:+}%", change);
}

std::string Times(float times) {
    return std::format("{}x", std::round(times * 10.0f) / 10.0f);
}

void PutText(const std::string &text, int x, int y, u32 colour = ui::ColorWhite, float scale = 0.7f, int alpha = 0x80) {
    ui::Label(text, colour, ui::Alignment::Left, true, scale).Draw(x, y, alpha);
}

// ---------------------------------------------------------------- drawing

int TackleRows() {
    const Data &d = FishData();
    return static_cast<int>(d.rods.size() + d.lures.size());
}

std::vector<std::string> Wrap(const std::string &text, std::size_t width); // below

std::string StatText(float v) {
    return std::to_string(std::lround(v * 100.0f));
}

void DrawTackle(int kX, int top) {
    const Data &d = FishData();
    const int   rods = static_cast<int>(d.rods.size()), rows = TackleRows();
    g_tackle_sel = std::clamp(g_tackle_sel, 0, std::max(0, rows - 1));
    const int   row_h = rows > 12 ? 17 : 21; // twelve rods and four lures still fit
    const float row_scale = rows > 12 ? 0.6f : 0.68f;
    int  y = top;
    auto row = [&](int i, const std::string &name, const std::string &state, bool yours) {
        const bool sel = i == g_tackle_sel;
        PutText(name, kX + 20, y, sel ? ui::ColorYellow : ui::ColorWhite, row_scale, yours || sel ? 0x80 : 0x58);
        PutText(state, kX + 160, y + 1, ui::ColorWhite, 0.54f, 0x68);
        y += row_h;
    };
    PutText(LocalizeText("fishing.tackle.rods", "Rods"), kX + 4, y, ui::ColorGold, 0.66f);
    y += row_h + 1;
    for (int i = 0; i < rods; i++) {
        const int lv = HasRod(i) ? RodLevel(i) : 0;
        row(i, lv > 0 ? std::format("{} +{}", d.rods[i].name, lv) : d.rods[i].name,
            i == RodIndex()      ? LocalizeText("fishing.tackle.state_using", "In use")
            : GrowsInto(i) >= 0  ? LocalizeText("fishing.tackle.state_grow", "Can grow!")
            : HasRod(i)          ? LocalizeText("fishing.tackle.state_yours", "Yours")
            : d.rods[i].price < 0 ? LocalizeText("fishing.tackle.state_grows", "Grows")
                                  : std::format("{} FP", d.rods[i].price),
            HasRod(i));
    }
    y += 8;
    PutText(LocalizeText("fishing.tackle.lures", "Lures"), kX + 4, y, ui::ColorGold, 0.66f);
    y += row_h + 1;
    for (int i = 0; i < static_cast<int>(d.lures.size()); i++) {
        row(rods + i, HasLure(i) ? d.lures[i].name : "???",
            i == LureIndex() ? LocalizeText("fishing.tackle.state_on", "On")
            : HasLure(i)     ? LocalizeText("fishing.tackle.state_yours", "Yours")
                             : std::string(),
            HasLure(i));
    }

    // The one picked.
    const int dx = kX + 250;
    int       dy = top;
    auto      line = [&](const std::string &text, u32 colour = ui::ColorWhite, int alpha = 0x80) {
        PutText(text, dx, dy, colour, 0.64f, alpha);
        dy += 22;
    };
    if (g_tackle_sel < rods) {
        const int  i = g_tackle_sel;
        const Rod  r = HasRod(i) ? RodStats(i) : d.rods[i];
        const int  lv = HasRod(i) ? RodLevel(i) : 0;
        PutText(lv > 0 ? std::format("{} +{}", r.name, lv) : r.name, dx, dy, ui::ColorGold, 0.86f);
        dy += 30;
        if (HasRod(i)) {
            line(lv >= kRodLevels ? LocalizeText("fishing.tackle.level_max", "Fully built up")
                                  : LocalizeFormat(LocalizeText("fishing.tackle.level", "Experience:  %1 / %2  to +%3"),
                                                   {std::to_string(RodXpOf(i)), std::to_string(d.rod_levels[lv]), std::to_string(lv + 1)}),
                 ui::ColorWhite, 0x70);
        }
        line(LocalizeFormat(LocalizeText("fishing.tackle.line", "Line strength:  %1"), {Percent(r.line)}));
        line(LocalizeFormat(LocalizeText("fishing.tackle.reel", "Reel speed:  %1"), {Percent(r.reel)}));
        line(LocalizeFormat(LocalizeText("fishing.tackle.sensitivity", "Sensitivity:  %1"), {StatText(r.sensitivity)}));
        line(LocalizeFormat(LocalizeText("fishing.tackle.control", "Control:  %1"), {StatText(r.control)}));
        if (r.magic > 0.0f) {
            line(LocalizeFormat(LocalizeText("fishing.tackle.magic", "Magic:  %1"), {StatText(r.magic)}));
        }
        for (const Evolve &e : r.evolves) {
            if (e.rod >= 0 && e.rod < rods) {
                const std::string text = e.fish >= 0 ? LocalizeFormat(LocalizeText("fishing.tackle.grows_fish", "Grows into the %1 at +%2, after %3"),
                                                                      {d.rods[e.rod].name, std::to_string(e.level), FishName(e.fish)})
                                                     : LocalizeFormat(LocalizeText("fishing.tackle.grows", "Grows into the %1 at +%2"),
                                                                      {d.rods[e.rod].name, std::to_string(e.level)});
                for (const std::string &part : Wrap(text, 40)) { // the page is narrow
                    line(part, ui::ColorWhite, HasRod(e.rod) ? 0x50 : 0x70);
                }
            }
        }
        dy += 6;
        if (const int into = GrowsInto(i); into >= 0) {
            line(LocalizeFormat(LocalizeText("fishing.tackle.grow", "{square} Grow it into the %1"), {d.rods[into].name}), ui::ColorGold);
        }
        if (i == RodIndex()) {
            line(LocalizeText("fishing.tackle.using", "You are fishing with it."), ui::ColorYellow);
        } else if (HasRod(i)) {
            line(LocalizeText("fishing.tackle.use", "{cross} Fish with this rod"), ui::ColorYellow);
        } else if (r.price < 0) {
            if (const auto [from, how] = GrowsFrom(i); how != nullptr) {
                line(LocalizeFormat(LocalizeText("fishing.tackle.grows_from", "Grows from the %1 at +%2"),
                                    {d.rods[from].name, std::to_string(how->level)}),
                     ui::ColorWhite, 0x68);
            }
        } else if (!SoldHere(r.price)) {
            line(LocalizeFormat(LocalizeText("fishing.price", "Price:  %1 FP"), {std::to_string(r.price)}));
            line(LocalizeText("fishing.only_queens", "Sold in Queens, at the anglers' shop."), ui::ColorYellow);
        } else {
            const bool afford = SaveData != nullptr && SaveData->GetFishingPoint() >= r.price;
            line(LocalizeFormat(LocalizeText("fishing.tackle.buy", "{cross} Buy for %1 FP"), {std::to_string(r.price)}),
                 ui::ColorYellow, afford ? 0x80 : 0x50);
            if (!afford) {
                line(LocalizeText("fishing.tackle.earn", "Catch fish to earn fishing points."), ui::ColorWhite, 0x68);
            }
        }
        return;
    }
    const int   i = g_tackle_sel - rods;
    const Lure &l = d.lures[i];
    if (!HasLure(i)) {
        PutText("???", dx, dy, ui::ColorGold, 0.86f);
        dy += 32;
        for (const Prize &p : d.prizes) {
            if (p.lure == i) {
                line(LocalizeText("fishing.tackle.from_prize", "A prize for:"), ui::ColorYellow);
                line(GoalText(p));
                break;
            }
        }
        return;
    }
    PutText(l.name, dx, dy, ui::ColorGold, 0.86f);
    dy += 32;
    if (std::abs(l.legend - 1.0f) > 0.01f) {
        line(LocalizeFormat(LocalizeText("fishing.tackle.lure_legend", "Legends come %1 as often"), {Times(l.legend)}));
    }
    if (l.size > 0.0f) {
        line(LocalizeText("fishing.tackle.lure_size", "Draws bigger fish"));
    }
    if (std::abs(l.points - 1.0f) > 0.01f) {
        line(LocalizeFormat(LocalizeText("fishing.tackle.lure_points", "Fishing points %1"), {Times(l.points)}));
    }
    for (const auto &[id, times] : l.fish) {
        line(LocalizeFormat(LocalizeText("fishing.tackle.lure_fish", "%1 come %2 as often"), {FishName(id), Times(times)}));
    }
    dy += 10;
    line(i == LureIndex() ? LocalizeText("fishing.tackle.lure_off", "{cross} Take it off")
                          : LocalizeText("fishing.tackle.lure_on", "{cross} Put it on"),
         ui::ColorYellow);
    line(LocalizeText("fishing.tackle.lure_when", "The fish answer it from your next visit here."), ui::ColorWhite, 0x68);
}

void DrawPrizes(int kX, int top) {
    const Data   &d = FishData();
    const int     n = static_cast<int>(d.prizes.size());
    constexpr int kRows = 13, kRowH = 21;
    g_prize_sel = std::clamp(g_prize_sel, 0, std::max(0, n - 1));
    g_prize_top = std::clamp(g_prize_top, std::max(0, g_prize_sel - kRows + 1), g_prize_sel);
    PutText(LocalizeText("fishing.prizes.goal", "Goal"), kX + 10, top, ui::ColorGold, 0.62f);
    PutText(LocalizeText("fishing.prizes.prize", "Prize"), kX + 330, top, ui::ColorGold, 0.62f);
    top += 22;
    for (int row = 0; row < kRows && g_prize_top + row < n; row++) {
        const int    i = g_prize_top + row;
        const Prize &p = d.prizes[i];
        const bool   given = PrizeGiven(i), sel = i == g_prize_sel;
        const auto [now, need] = Progress(p);
        const int y = top + row * kRowH;
        const u32 colour = sel ? ui::ColorYellow : given ? ui::ColorGold : ui::ColorWhite;
        PutText(GoalText(p), kX + 10, y, colour, 0.64f, given || sel ? 0x80 : 0x68);
        ui::Label(given ? LocalizeText("fishing.prizes.done", "Done") : std::format("{}/{}", std::min(now, need), need), colour,
                  ui::Alignment::Right, true, 0.6f)
            .Draw(kX + 310, y + 1, given || sel ? 0x80 : 0x68);
        PutText(PrizeText(p), kX + 330, y + 1, colour, 0.6f, given || sel ? 0x80 : 0x68);
    }
    if (g_prize_top + kRows < n) {
        PutText("{down}", kX + 150, top + kRows * kRowH, ui::ColorWhite, 0.6f);
    }
}

// ---------------------------------------------------------------- colourings and odd catches

float Roll01() {
    return static_cast<float>(std::rand() % 32768) / 32768.0f; // the PS2's rand(): see FishingPickFish
}

int RollColour() {
    const auto &m = FishData().mutations;
    float       r = Roll01();
    for (int i = 0; i < static_cast<int>(m.size()) && i < kMaxMutations; i++) {
        if ((r -= m[i].chance) < 0.0f) {
            return i;
        }
    }
    return -1;
}

int RollOdd(int spot) {
    const auto &odd = FishData().odd;
    float       r = Roll01();
    for (int i = 0; i < static_cast<int>(odd.size()) && i < kMaxOdd; i++) {
        if ((odd[i].spot < 0 || odd[i].spot == spot) && (r -= odd[i].chance) < 0.0f) {
            return i;
        }
    }
    return -1;
}

const FishDef *Def(int id) {
    const auto &f = FishData().fish;
    return id >= 0 && id < static_cast<int>(f.size()) ? &f[id] : nullptr;
}

std::string ColourName(int colour) {
    const auto &m = FishData().mutations;
    return colour >= 0 && colour < static_cast<int>(m.size()) ? m[colour].name : std::string();
}

std::string Title(int id, int colour) {
    const FishDef    *f = Def(id);
    const std::string name = f != nullptr ? f->name : "?";
    return colour >= 0 ? LocalizeFormat(LocalizeText("fishing.colour.name", "%1 %2"), {ColourName(colour), name}) : name;
}

// A kind of its own and a colouring both show as light added to the fish's model.
void Tint(CFish *fish, int id, int colour) {
    if (fish == nullptr) {
        return;
    }
    const auto    &m = FishData().mutations;
    const FishDef *f = Def(id);
    for (int i = 0; i < 3; i++) {
        const float add = (f != nullptr ? f->tint[i] : 0.0f) + (colour >= 0 && colour < static_cast<int>(m.size()) ? m[colour].tint[i] : 0.0f);
        fish->angle_model.ambient_offset[i] = std::min(255.0f, add);
    }
}

// Its weight at that length (cm as the game shows it): heft kg at 100cm, growing with the cube of the length.
std::string Weight(int id, int cm) {
    const FishDef *f = Def(id);
    const float    s = static_cast<float>(cm) / 100.0f;
    return std::format("{:.1f}kg", (f != nullptr ? f->heft : 12.0f) * s * s * s);
}

// Share of the catches at its best spot: under one in eight is rare.
bool Rare(int id) {
    const FishDef *f = Def(id);
    if (f == nullptr || f->legend) {
        return f != nullptr;
    }
    float best = 0.0f;
    for (const Spot &spot : FishData().spots) {
        float total = 0.0f, mine = 0.0f;
        for (const Spawn &s : spot.fish) {
            total += s.weight;
            mine += s.fish == id ? s.weight : 0.0f;
        }
        best = std::max(best, total > 0.0f ? mine / total : 0.0f);
    }
    return best < 0.125f;
}

// A legend not caught yet, told as an old note would.
std::string Rumour() {
    for (const int id : GuideList()) {
        const FishDef &f = FishData().fish[id];
        if (f.legend && Caught(id) == 0) {
            std::string when = When(id, kTimes, &Spawn::time, "More in the %1", "%1 only");
            return LocalizeFormat(LocalizeText("fishing.odd.rumour", "A note inside: \"The giant of %1 takes %2. %3.\""),
                                  {Where(id), Baits(f), when.empty() ? LocalizeText("fishing.odd.anytime", "Any time") : when});
        }
    }
    return LocalizeText("fishing.odd.no_rumour", "A note inside: \"Gone fishing.\"");
}

void ContestCatch(int score_cm, int fp, bool rare); // below

// The odd catch landed: it gives what it gives, and the game shows no fish for it.
void GiveOdd(int i) {
    const auto &odd = FishData().odd;
    if (i < 0 || i >= static_cast<int>(odd.size())) {
        return;
    }
    const OddCatch &o = odd[i];
    if (ExtraRecord *x = Extra(true); x != nullptr && i < 32) {
        x->odd_found |= 1u << i;
    }
    std::vector<std::string> got;
    if (o.item > 0) {
        CDngStatusData *status = SaveData->GetDngStatus();
        if (status != nullptr && status->CheckItemGet(o.item) == 0) {
            status->GetItem(o.item, 0);
            got.push_back(dc::battlemenu::detail::DecodeItemNamePort(o.item, o.name));
        } else {
            got.push_back(LocalizeText("fishing.odd.full", "Your bag is full: you throw it back"));
        }
    }
    if (o.points > 0) {
        SaveData->AddFishingPoint(o.points);
        got.push_back(std::format("+{} FP", o.points));
    }
    g_odd_line = o.rumour ? Rumour() : Join(got, "   ");
    g_odd_shown = i;
    g_odd_frames = 420;
    ContestCatch(0, 0, false);
    if (std::getenv("KZ_FISHING_LOG") != nullptr) {
        std::fprintf(stderr, "fishing: odd catch: %s (%s)\n", o.name.c_str(), g_odd_line.c_str());
    }
}

// ---------------------------------------------------------------- the aquarium

constexpr std::array<int, kBaits> kBaitItems = {ITEM_EVY,          ITEM_MIMI,          ITEM_PRICKLY,         ITEM_THROBBING_CHERRY,
                                                ITEM_GOOEY_PEACH,  ITEM_BOMB_NUTS,     ITEM_POISONOUS_APPLE, ITEM_MELLOW_BANANA,
                                                ITEM_CARROT,       ITEM_POTATO_CAKE,   ITEM_MINON,           ITEM_BATTAN,
                                                ITEM_PETITE_FISH}; // fishing.cpp's esa_info order

int TankSize() {
    return std::clamp(FishData().tank, 1, kMaxTank);
}

KeptFish *TankFish(int i) {
    ExtraRecord *x = Extra(false);
    return x != nullptr && i >= 0 && i < TankSize() && x->tank[i].kind != 0 ? &x->tank[i] : nullptr;
}

int TankCount() {
    int n = 0;
    for (int i = 0; i < TankSize(); i++) {
        n += TankFish(i) != nullptr;
    }
    return n;
}

int FishId(const KeptFish &k) {
    return k.kind - 1;
}

// A fish caught: its five figures from how hard its kind fights and how big it is (0-100, as Dark Cloud 2's).
KeptFish NewKept(int id, int cm, int colour) {
    const FishDef *f = Def(id);
    KeptFish       k{};
    k.kind = static_cast<std::uint8_t>(id + 1);
    k.flags = static_cast<std::uint8_t>((std::rand() % 2) | ((colour + 1) & 7) << 1);
    k.cm = static_cast<std::uint16_t>(std::clamp(cm, 1, 65535));
    const float fight = f != nullptr ? std::min(f->fight, 1.25f) / 1.25f : 0.2f;
    const float big = f != nullptr ? std::clamp((cm / 10.0f - f->usual) / std::max(0.1f, f->largest - f->usual), 0.0f, 1.0f) : 0.0f;
    for (std::uint8_t &s : k.stat) {
        s = static_cast<std::uint8_t>(std::clamp(6 + static_cast<int>(30.0f * fight + 8.0f * big) + std::rand() % 9 + (colour >= 0 ? 5 : 0), 1, 100));
    }
    k.feeds = static_cast<std::uint8_t>(f != nullptr && f->legend ? 40 : 30);
    return k;
}

// What letting it go gives: its fishing points by its size, as a catch would.
int ReleasePoints(const KeptFish &k) {
    const FishDef *f = Def(FishId(k));
    if (f == nullptr) {
        return 0;
    }
    const float big = std::clamp((k.cm / 10.0f - f->usual) / std::max(0.1f, f->largest - f->usual), 0.0f, 1.0f);
    const auto &m = FishData().mutations;
    const int   colour = ColourOf(k);
    const float times = colour >= 0 && colour < static_cast<int>(m.size()) ? m[colour].points : 1.0f;
    return static_cast<int>(std::lround((f->points_min + (f->points_max - f->points_min) * big) * times));
}

void GiveBait(int item, const char *key, const char *text) {
    CDngStatusData *status = SaveData != nullptr ? SaveData->GetDngStatus() : nullptr;
    if (item > 0 && status != nullptr && status->CheckItemGet(item) == 0) {
        status->GetItem(item, 0);
        g_toasts.push_back(LocalizeFormat(LocalizeText(key, text), {dc::battlemenu::detail::DecodeItemNamePort(item, "bait")}));
    }
}

// v0.7: after each catch, what a companion or the Georama's fishing buildings do (rand: the game's, as the fish's).
void CatchExtras() {
    auto chance = [](int percent) { return FightRand(g_fight) * 100.0f < percent; }; // the fight's own luck: alike on co-op copies
    const int pet = FishingPet();
    if (pet == 0 && chance(15)) {
        GiveBait(ITEM_EVY, "fishing.pet.dog", "Your dog dug up a %1!");
    } else if (pet == 4 && (g_spot == 4 || g_spot == 9) && chance(20)) {
        GiveBait(ITEM_BOMB_NUTS, "fishing.pet.fox", "Your fox found a %1 in the sand!");
    }
    if (FishingGeoramaParts(1, "wormbed") > 0 && chance(15)) {
        GiveBait(ITEM_EVY, "fishing.georama.worms", "From the worm garden: a %1.");
    }
    if (FishingGeoramaParts(1, "baitbarrel") + FishingGeoramaParts(TOWN_QUEENS, "baitbarrel") > 0 && chance(20)) {
        GiveBait(FishingGetEsaItemNo(), "fishing.georama.barrel", "The bait barrel had a spare %1.");
    }
    if (FishingGeoramaParts(1, "fishpond") > 0) { // the outdoor pond: the aquarium's racers rest better
        if (ExtraRecord *x = Extra(false); x != nullptr) {
            for (KeptFish &k : x->tank) {
                k.fatigue = static_cast<std::uint8_t>(std::max(0, k.fatigue - 1));
            }
        }
    }
}

// The catch's choices: 0 keep, 1 let go, 2 sell, 3 bait; shown in this order.
constexpr std::array<int, 4> kKeepOrder = {0, 2, 3, 1};

// What the fish merchant pays for the catch just landed: by its size and points, more for a rarer one
// (Dark Cloud 2's fish price goes by size and figures).
int SellPrice() {
    const int rarity = Rarity(g_keep_id);
    const int gilda = 10 + g_keep_cm / 20 + g_keep_given / 2;
    const int rack = FishingGeoramaParts(1, "fishrack") > 0 ? 5 : 4; // a drying rack in Matataki: a quarter more
    return gilda * (2 + rarity) / 2 * (g_keep_colour >= 0 ? 2 : 1) * rack / 4;
}

// Keeping needs room in the aquarium; only a small fish (not a legend) makes bait.
bool KeepChoiceOpen(int choice) {
    const Data &d = FishData();
    if (choice == 0) {
        return TankCount() < TankSize();
    }
    if (choice == 3) {
        const bool small = g_keep_id >= 0 && g_keep_id < static_cast<int>(d.fish.size()) && !d.fish[g_keep_id].legend &&
                           d.fish[g_keep_id].fight < 0.35f;
        CDngStatusData *status = SaveData != nullptr ? SaveData->GetDngStatus() : nullptr;
        return small && status != nullptr && status->CheckItemGet(ITEM_PETITE_FISH) == 0;
    }
    return true;
}

int BaitCount(int b) {
    CDngStatusData *status = SaveData != nullptr ? SaveData->GetDngStatus() : nullptr;
    return status != nullptr ? static_cast<int>(std::ranges::count(status->item_pack.item, static_cast<s16>(kBaitItems[b]))) : 0;
}

std::vector<int> BaitsOwned() {
    std::vector<int> out;
    for (int b = 0; b < kBaits; b++) {
        if (BaitCount(b) > 0) {
            out.push_back(b);
        }
    }
    return out;
}

std::string BaitName(int b) {
    return LocalizeText(std::string("fishing.bait.") + std::to_string(b), kBaitNames[b]);
}

std::string StatName(int s) {
    static constexpr std::array<const char *, kStats> kShown = {"Boost", "Endurance", "Tenacity", "Stamina", "Battle"};
    return LocalizeText(std::string("fishing.stat.") + kStatNames[s], kShown[s]);
}

void Feed(KeptFish &k, int b) {
    const Food &food = FishData().foods[b];
    if (k.feeds == 0) {
        g_toasts.push_back(LocalizeText("fishing.tank.full_fed", "It eats no more: it has grown all it will"));
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return;
    }
    CDngStatusData *status = SaveData->GetDngStatus();
    if (status == nullptr || status->LostItem(kBaitItems[b]) < 0) {
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return;
    }
    std::vector<std::string> up;
    for (int s = 0; s < kStats; s++) {
        const int before = k.stat[s];
        k.stat[s] = static_cast<std::uint8_t>(std::clamp(before + food.stat[s], 1, 100));
        if (k.stat[s] != before) {
            up.push_back(std::format("{} {:+}", StatName(s), k.stat[s] - before));
        }
    }
    k.grow = static_cast<std::uint8_t>(k.grow + food.growth);
    if (k.grow > 10) { // it grows, as in Dark Cloud 2: past ten foods' worth
        k.grow = 0;
        k.cm = static_cast<std::uint16_t>(std::min(65535, k.cm + 2 + std::rand() % 5));
        up.push_back(LocalizeText("fishing.tank.grew", "it grew"));
    }
    if (food.swap_sex) {
        k.flags ^= 1u;
        up.push_back(Female(k) ? LocalizeText("fishing.tank.now_female", "now female") : LocalizeText("fishing.tank.now_male", "now male"));
    }
    k.feeds--;
    k.fatigue = static_cast<std::uint8_t>(std::max(0, k.fatigue - 1));
    ComMenuSePlay(MENU_SOUND_CONFIRM);
    g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.tank.ate", "It ate the %1:  %2"),
                                      {BaitName(b), up.empty() ? LocalizeText("fishing.tank.no_change", "no change") : Join(up)}));
}

// Its partners: the same kind, the other sex, both bred fewer than two times; and room for the young.
std::vector<int> Partners(int i) {
    std::vector<int> out;
    const KeptFish  *a = TankFish(i);
    if (a == nullptr || a->bred >= 2 || TankCount() >= TankSize()) {
        return out;
    }
    for (int j = 0; j < TankSize(); j++) {
        const KeptFish *b = TankFish(j);
        if (j != i && b != nullptr && b->kind == a->kind && Female(*b) != Female(*a) && b->bred < 2) {
            out.push_back(j);
        }
    }
    return out;
}

void Breed(int i, int j) {
    ExtraRecord *x = Extra(true);
    KeptFish    *a = TankFish(i), *b = TankFish(j);
    if (x == nullptr || a == nullptr || b == nullptr) {
        return;
    }
    KeptFish young{};
    young.kind = a->kind;
    // Dark Cloud 2's CombineParam: the better parent's figure and a seventh of the other's, to 100.
    for (int s = 0; s < kStats; s++) {
        const int hi = std::max(a->stat[s], b->stat[s]), lo = std::min(a->stat[s], b->stat[s]);
        young.stat[s] = static_cast<std::uint8_t>(std::clamp(hi + lo / 7, 1, 100));
    }
    // Colouring: a parent's, half the time each; one in twenty plain young gets one of its own.
    int colour = std::rand() % 2 == 0 ? ColourOf(*a) : ColourOf(*b);
    if (colour < 0 && std::rand() % 20 == 0 && !FishData().mutations.empty()) {
        colour = std::rand() % std::min<int>(kMaxMutations, static_cast<int>(FishData().mutations.size()));
    }
    young.flags = static_cast<std::uint8_t>((std::rand() % 2) | ((colour + 1) & 7) << 1);
    young.cm = static_cast<std::uint16_t>(std::max(1, (a->cm + b->cm) * 3 / 10)); // young are smaller
    young.feeds = static_cast<std::uint8_t>(std::min(60, std::max<int>(a->feeds, b->feeds) + 20));
    a->bred++;
    b->bred++;
    for (int k = 0; k < TankSize(); k++) {
        if (x->tank[k].kind == 0) {
            x->tank[k] = young;
            g_tank_sel = k;
            break;
        }
    }
    ComMenuSePlay(MENU_SOUND_CONFIRM);
    g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.tank.born", "A young %1 was born!"), {Title(young.kind - 1, colour)}));
}

// ---------------------------------------------------------------- fish races (Dark Cloud 2's simulation)

constexpr int kRaceSteps = 1000; // as Dark Cloud 2's GYORACE_STEP_MAX

struct RaceRun {
    fishrace::grRACE_INFO                                                     info{};
    std::array<std::vector<fishrace::grRACE_PROGRESS>, fishrace::GR_FISH_MAX> record;
    int                                                                       steps = 0;
    float                                                                     time = 0.0f; // simulation steps shown so far
    float                                                                     rate = 0.25f;
    int                                                                       tank = -1; // the aquarium fish racing (entrant 0)
    int                                                                       cls = 0;
    int                                                                       place = 0;
    std::string                                                               news; // the last thing that happened
    int                                                                       news_frames = 0;
    float                                                                     last = 1.0f; // the step the last fish reached the goal
};
RaceRun g_race;

// Dark Cloud 2's item number for a kind of fish (its fish 320-336 are Dark Cloud 1's 0-17 without the unused 8).
int Dc2FishItem(int model) {
    return model < 8 ? 320 + model : 319 + model;
}

constexpr std::array<const char *, 6> kTactics = {"Steady", "Free rein", "Front runner", "Late charge", "Brawler", "Mid push"};
constexpr std::array<const char *, 6> kTacticsHelp = {"Swims its own race; pushes little",
                                                       "Leaves it to the fish",
                                                       "Off fast; tires at the end",
                                                       "Saves itself for the finish",
                                                       "Pushes everyone it meets",
                                                       "Pushes hard in the middle"};

std::string TacticsName(int t) {
    return LocalizeText(std::string("fishing.race.tactics") + std::to_string(t), kTactics[t]);
}

bool ClassOpen(int c) {
    const ExtraRecord *x = Extra(false);
    return c == 0 || (x != nullptr && c > 0 && c <= kMaxClasses && x->races_won[c - 1] > 0);
}

void SetName(char (&out)[0x18], const std::string &name) {
    std::snprintf(out, sizeof(out), "%s", name.c_str());
}

void StartRace(int tank, int cls, int tactics) {
    const Data &d = FishData();
    KeptFish   *k = TankFish(tank);
    if (k == nullptr || cls < 0 || cls >= static_cast<int>(d.races.size())) {
        return;
    }
    const RaceClass &rc = d.races[cls];
    g_race = RaceRun{};
    g_race.tank = tank;
    g_race.cls = cls;
    fishrace::grRACE_INFO &info = g_race.info;
    info.seed = static_cast<std::uint32_t>(std::rand() % 32768) * 32768u + static_cast<std::uint32_t>(std::rand() % 32768) + 1u;
    info.fish_num = fishrace::GR_FISH_MAX;
    info.step_max = kRaceSteps;
    info.after_goal_step = 20;
    std::array<int, fishrace::GR_FISH_MAX> lanes = {0, 1, 2, 3, 4, 5};
    for (int i = 5; i > 0; i--) {
        std::swap(lanes[i], lanes[std::rand() % (i + 1)]);
    }
    // Rival kinds: the game's own fish (not the unused 8, not the legends).
    std::vector<int> kinds;
    for (int id = 0; id < static_cast<int>(d.fish.size()) && id < 18; id++) {
        if (d.fish[id].model >= 0 && d.fish[id].model != 8 && !d.fish[id].legend) {
            kinds.push_back(id);
        }
    }
    for (int e = 0; e < fishrace::GR_FISH_MAX; e++) {
        fishrace::grFISH_PARAM &p = info.fish[e];
        g_race.record[e].assign(kRaceSteps, fishrace::grRACE_PROGRESS{});
        info.progress[e] = g_race.record[e].data();
        p.lane = lanes[e];
        if (e == 0) { // yours, tired by races since it rested (Dark Cloud 2: a tenth of its stamina each)
            const int      id = FishId(*k);
            const FishDef *f = Def(id);
            SetName(p.name, Title(id, ColourOf(*k)));
            p.fish_no = Dc2FishItem(f != nullptr ? f->model : 0);
            p.affinity = ColourOf(*k) >= 0 ? fishrace::grKindAffinity(p.fish_no) : -1;
            p.bonus_type = id % 4;
            p.power = k->stat[4];
            p.stamina = std::max(1, k->stat[3] - k->stat[3] * k->fatigue / 10);
            p.speed[0] = k->stat[0];
            p.speed[1] = k->stat[1];
            p.speed[2] = k->stat[2];
            p.tactics = tactics;
            continue;
        }
        const int         id = kinds.empty() ? 1 : kinds[std::rand() % kinds.size()];
        const std::string owner = e - 1 < static_cast<int>(rc.rivals.size()) ? rc.rivals[e - 1] : std::string("?");
        SetName(p.name, LocalizeFormat(LocalizeText("fishing.race.rival", "%1's %2"), {owner, d.fish[id].name}));
        p.fish_no = Dc2FishItem(d.fish[id].model);
        p.affinity = -1;
        p.bonus_type = std::rand() % 4;
        auto stat = [&] { return std::clamp(rc.level - 8 + std::rand() % 17, 1, 100); };
        p.power = stat();
        p.stamina = stat();
        p.speed[0] = stat();
        p.speed[1] = stat();
        p.speed[2] = stat();
        p.tactics = std::rand() % 6;
    }
    g_race.steps = fishrace::grGyoRaceSimulate(&info);
    // Shown in about twelve seconds, however long the race ran.
    float last = 1.0f;
    for (int e = 0; e < fishrace::GR_FISH_MAX; e++) {
        last = std::max(last, info.goal_time[e]);
    }
    g_race.last = last;
    g_race.rate = std::max(0.05f, last / 720.0f);
    g_race.place = info.rank[0];
    k->fatigue = static_cast<std::uint8_t>(std::min(9, k->fatigue + 1));
    if (std::getenv("KZ_FISHING_LOG") != nullptr) {
        std::fprintf(stderr, "fishing: race %s, %d steps, %s places %d (tactics %d)\n", rc.name.c_str(), g_race.steps,
                     info.fish[0].name, g_race.place, tactics);
    }
}

// The race is over: its prizes.
void EndRace() {
    const Data  &d = FishData();
    ExtraRecord *x = Extra(true);
    KeptFish    *k = TankFish(g_race.tank);
    if (x == nullptr || k == nullptr || g_race.cls >= static_cast<int>(d.races.size())) {
        return;
    }
    const RaceClass &rc = d.races[g_race.cls];
    k->races = static_cast<std::uint8_t>(std::min(255, k->races + 1));
    const int points = g_race.place == 1 ? rc.points : g_race.place == 2 ? rc.points / 4 : g_race.place == 3 ? rc.points / 10 : 0;
    std::vector<std::string> got;
    if (g_race.place == 1) {
        k->wins = static_cast<std::uint8_t>(std::min(255, k->wins + 1));
        k->flags = static_cast<std::uint8_t>(k->flags | (1u << (4 + std::min(g_race.cls, 3))));
        if (x->races_won[g_race.cls] == 0 && rc.item > 0) {
            CDngStatusData *status = SaveData->GetDngStatus();
            if (status != nullptr && status->CheckItemGet(rc.item) == 0) {
                status->GetItem(rc.item, 0);
                got.push_back(dc::battlemenu::detail::DecodeItemNamePort(rc.item, "?"));
            }
        }
        x->races_won[g_race.cls] = static_cast<std::uint8_t>(std::min(255, x->races_won[g_race.cls] + 1));
    }
    if (points > 0) {
        SaveData->AddFishingPoint(points);
        got.push_back(std::format("{} FP", points));
    }
    if (!got.empty()) {
        g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.prize.got", "Prize!  %1"), {Join(got, " + ")}));
    }
}

// ---------------------------------------------------------------- contests

bool ContestOpen(int i) {
    const Data &d = FishData();
    if (i < 0 || i >= static_cast<int>(d.contests.size())) {
        return false;
    }
    const Contest &c = d.contests[i];
    int            won = 0;
    if (const ExtraRecord *x = Extra(false); x != nullptr) {
        for (int k = 0; k < kMaxContests; k++) {
            won += x->contest_won[k] > 0 && k != i;
        }
    }
    return (c.spot < 0 || c.spot == g_spot) && c.time[TimeNow()] > 0.0f && won >= c.needs;
}

int ContestNow() {
    const ExtraRecord *x = Extra(false);
    const int          i = x != nullptr ? x->contest_now - 1 : -1;
    return i >= 0 && i < static_cast<int>(FishData().contests.size()) ? i : -1;
}

// The rivals' luck, kept in the record so their scores stay put through the contest.
std::uint32_t ContestSeed(const ExtraRecord *x) {
    std::uint32_t seed = 0;
    std::memcpy(&seed, x->seed, sizeof(seed));
    return seed;
}

std::string Score(const Contest &c, int score) {
    if (c.goal == "points") {
        return std::format("{} FP", score);
    }
    if (c.goal == "rare") {
        return LocalizeFormat(LocalizeText("fishing.contest.rare_score", "%1 rare"), {std::to_string(score)});
    }
    return std::format("{}cm", score);
}

// A rival's score: `catches` fish of the spot's now, its skill pulling toward the big ones. Same seed, same score.
int RivalScore(const Contest &c, float skill, std::uint32_t seed) {
    const Data &d = FishData();
    const int   spot = c.spot >= 0 ? c.spot : g_spot;
    if (spot < 0 || spot >= static_cast<int>(d.spots.size()) || d.spots[spot].fish.empty()) {
        return 0;
    }
    seed = seed == 0 ? 1u : seed;
    auto rand01 = [&] {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return static_cast<float>(seed >> 8) / 16777216.0f;
    };
    const Spot &s = d.spots[spot];
    float       total = 0.0f;
    for (const Spawn &e : s.fish) {
        total += e.weight * e.time[TimeNow()];
    }
    int score = 0;
    for (int n = 0; n < c.catches && total > 0.0f; n++) {
        float roll = rand01() * total;
        int   id = s.fish.back().fish;
        for (const Spawn &e : s.fish) {
            if ((roll -= e.weight * e.time[TimeNow()]) < 0.0f) {
                id = e.fish;
                break;
            }
        }
        const FishDef &f = d.fish[id];
        const float    big = std::pow(rand01(), 1.0f / (1.0f + 2.0f * skill));
        const int      cm = static_cast<int>((f.usual + (f.largest - f.usual) * big) * 10.0f);
        const int      fp = static_cast<int>(f.points_min + (f.points_max - f.points_min) * big);
        if (c.goal == "biggest") {
            score = std::max(score, cm);
        } else if (c.goal == "length") {
            score += cm;
        } else if (c.goal == "points") {
            score += fp;
        } else {
            score += Rare(id) && rand01() < 0.4f + 0.6f * skill ? 1 : 0;
        }
    }
    return score;
}

int RivalScoreOf(int contest, int rival) {
    const ExtraRecord *x = Extra(false);
    const Contest     &c = FishData().contests[contest];
    return x != nullptr ? RivalScore(c, c.rivals[rival].second, ContestSeed(x) + static_cast<std::uint32_t>(rival) * 7919u) : 0;
}

void StartContest(int i) {
    ExtraRecord   *x = Extra(true);
    const Contest &c = FishData().contests[i];
    if (x == nullptr) {
        return;
    }
    x->contest_now = static_cast<std::uint8_t>(i + 1);
    x->contest_left = static_cast<std::uint8_t>(c.catches);
    x->contest_score = 0;
    const std::uint32_t seed =
        static_cast<std::uint32_t>(std::rand() % 32768) * 65536u + static_cast<std::uint32_t>(std::rand() % 32768) + 1u;
    std::memcpy(x->seed, &seed, sizeof(seed));
    ComMenuSePlay(MENU_SOUND_CONFIRM);
    g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.contest.begins", "The %1 begins!  Land %2 fish."),
                                      {c.name, std::to_string(c.catches)}));
}

void ContestCatch(int score_cm, int fp, bool rare) {
    ExtraRecord *x = Extra(false);
    const int    i = ContestNow();
    if (x == nullptr || i < 0) {
        return;
    }
    const Contest &c = FishData().contests[i];
    if (c.spot >= 0 && c.spot != g_spot) {
        return;
    }
    int score = x->contest_score;
    if (c.goal == "biggest") {
        score = std::max(score, score_cm);
    } else if (c.goal == "length") {
        score += score_cm;
    } else if (c.goal == "points") {
        score += fp;
    } else {
        score += rare ? 1 : 0;
    }
    x->contest_score = static_cast<std::uint16_t>(std::clamp(score, 0, 65535));
    if (x->contest_left > 0 && --x->contest_left > 0) {
        return;
    }
    // Over: the places (a tie goes to the rival).
    int place = 1;
    for (int r = 0; r < static_cast<int>(c.rivals.size()); r++) {
        place += RivalScoreOf(i, r) >= x->contest_score;
    }
    x->contest_best[i] = std::max(x->contest_best[i], x->contest_score);
    x->contest_now = 0;
    g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.contest.over", "%1 over:  you placed %2 of %3 (%4)"),
                                      {c.name, std::to_string(place), std::to_string(c.rivals.size() + 1), Score(c, x->contest_score)}));
    if (std::getenv("KZ_FISHING_LOG") != nullptr) {
        std::fprintf(stderr, "fishing: contest %s over: place %d, score %d\n", c.name.c_str(), place, x->contest_score);
    }
    if (place != 1) {
        return;
    }
    std::vector<std::string> got;
    if (x->contest_won[i] == 0 && c.item > 0) {
        CDngStatusData *status = SaveData->GetDngStatus();
        if (status != nullptr && status->CheckItemGet(c.item) == 0) {
            status->GetItem(c.item, 0);
            got.push_back(dc::battlemenu::detail::DecodeItemNamePort(c.item, "?"));
        }
    }
    if (c.points > 0) {
        SaveData->AddFishingPoint(c.points);
        got.push_back(std::format("{} FP", c.points));
    }
    x->contest_won[i] = static_cast<std::uint8_t>(std::min(255, x->contest_won[i] + 1));
    g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.contest.won", "You won!  Prize: %1"), {Join(got, " + ")}));
}

void DrawGuide();
void DrawTank(int x, int y);
void DrawContests(int x, int y);
void DrawQuests(int x, int y);

void DrawToasts() {
    // Only while the angler stands ready or waits for a bite: the game's catch messages are over then.
    if (g_toasts.empty() || (chara_fishing != ED_FISHING_STAND && chara_fishing != ED_FISHING_WAIT_BITE)) {
        return;
    }
    if (g_toast_frames <= 0) {
        g_toast_frames = 200;
    }
    const int y = g_guide ? 384 : 40; // over the guide: below its lists, clear of its pages
    ui::TrackerWindow::DrawDark(120, y, 400, 34, std::min(0xC0, g_toast_frames * 6));
    ui::Label(g_toasts.front(), ui::ColorGold, ui::Alignment::Center, true, 0.72f).Draw(320, y + 8, std::min(0x80, g_toast_frames * 4));
    if (--g_toast_frames <= 0) {
        g_toasts.erase(g_toasts.begin());
    }
}

// ---------------------------------------------------------------- v0.7: the tackle box page

// A row of the tackle box: a piece of gear or a boat.
struct BoxRow {
    int gear = -1, boat = -1;
};

std::vector<BoxRow> BoxRows() {
    const Data         &d = FishData();
    std::vector<BoxRow> rows;
    for (int kind = 0; kind < kGearKinds; kind++) {
        for (int g = 0; g < static_cast<int>(d.gear.size()); g++) {
            if (d.gear[g].kind == kind) {
                rows.push_back({g, -1});
            }
        }
    }
    for (int b = 0; b < static_cast<int>(d.boats.size()); b++) {
        rows.push_back({-1, b});
    }
    return rows;
}

// A tackle shed built in Queens (or Matataki): its tackle sells for a fifth less.
int Price(int price) {
    return price > 0 && FishingGeoramaParts(1, "fishshed") + FishingGeoramaParts(TOWN_QUEENS, "fishshed") > 0 ? price * 4 / 5 : price;
}

bool BoatOpen(int b) {
    const Boat &boat = FishData().boats[b];
    return KindsCaught() >= boat.kinds && LegendsCaught() >= boat.legends;
}

void DrawBox(int kX, int top) {
    const Data         &d = FishData();
    const auto          rows = BoxRows();
    constexpr int       kRows = 15, kRowH = 18;
    const int           sel = std::clamp(g_box_sel, 0, std::max(0, static_cast<int>(rows.size()) - 1));
    auto                head_of = [&](int r) { return rows[r].gear >= 0 ? d.gear[rows[r].gear].kind : 4; };
    const int           last = std::min(sel + 1, static_cast<int>(rows.size()) - 1); // the row after it shows too
    auto                lines = [&](int from) { // drawn from row `from` to `last`, each kind's head one more
        int n = 0;
        for (int r = from; r <= last; r++) {
            n += r == from || head_of(r) != head_of(r - 1) ? 2 : 1;
        }
        return n;
    };
    int scroll = 0; // (no state kept by the draw: co-op copies compare it)
    while (lines(scroll) > kRows) {
        scroll++;
    }
    static constexpr std::array<const char *, kGearKinds> kHeads = {"Reels", "Lines", "Hooks", "Floats"};
    int y = top, last_head = -2;
    for (int r = scroll; r < static_cast<int>(rows.size()) && y < top + kRows * kRowH; r++) {
        const BoxRow &row = rows[r];
        const int     head = head_of(r);
        if (head != last_head) {
            PutText(head < 4 ? LocalizeText(std::format("fishing.box.{}", kGearKindNames[head]), kHeads[head])
                             : LocalizeText("fishing.box.boats", "Boats (Queens)"),
                    kX + 4, y, ui::ColorGold, 0.6f);
            y += kRowH;
            last_head = head;
        }
        const bool  picked = r == sel;
        std::string name, state;
        bool        yours = false;
        if (row.gear >= 0) {
            const Gear &g = d.gear[row.gear];
            yours = HasGear(row.gear);
            name = yours || g.price >= 0 ? g.name : "???";
            state = GearOn(g.kind) == row.gear ? LocalizeText("fishing.tackle.state_on", "On")
                    : yours                    ? LocalizeText("fishing.tackle.state_yours", "Yours")
                    : g.price < 0              ? LocalizeText("fishing.box.prize", "Prize")
                                               : std::format("{} FP", Price(g.price));
        } else {
            const Boat &b = d.boats[row.boat];
            yours = HasBoat(row.boat);
            name = b.name;
            state = BoatLevel() == row.boat + 1 ? LocalizeText("fishing.box.boat_best", "Sailing")
                    : yours                    ? LocalizeText("fishing.tackle.state_yours", "Yours")
                    : BoatOpen(row.boat)       ? std::format("{} FP", Price(b.price))
                                               : LocalizeText("fishing.box.locked", "Locked");
        }
        PutText(name, kX + 18, y, picked ? ui::ColorYellow : ui::ColorWhite, 0.6f, yours || picked ? 0x80 : 0x58);
        PutText(state, kX + 150, y + 1, ui::ColorWhite, 0.52f, 0x68);
        y += kRowH;
    }
    if (rows.empty()) {
        return;
    }
    // The one picked.
    const int dx = kX + 250;
    int       dy = top;
    auto      line = [&](const std::string &text, u32 colour = ui::ColorWhite, int alpha = 0x80) {
        PutText(text, dx, dy, colour, 0.62f, alpha);
        dy += 21;
    };
    const BoxRow &row = rows[sel];
    if (row.gear >= 0) {
        const Gear &g = d.gear[row.gear];
        PutText(HasGear(row.gear) || g.price >= 0 ? g.name : "???", dx, dy, ui::ColorGold, 0.82f);
        dy += 30;
        if (!HasGear(row.gear) && g.price < 0) {
            for (const Prize &p : d.prizes) {
                if (p.gear == row.gear) {
                    line(LocalizeText("fishing.tackle.from_prize", "A prize for:"), ui::ColorYellow);
                    line(GoalText(p));
                }
            }
            return;
        }
        if (std::abs(g.line - 1.0f) > 0.01f) {
            line(LocalizeFormat(LocalizeText("fishing.tackle.line", "Line strength:  %1"), {Percent(g.line)}));
        }
        if (std::abs(g.reel - 1.0f) > 0.01f) {
            line(LocalizeFormat(LocalizeText("fishing.tackle.reel", "Reel speed:  %1"), {Percent(g.reel)}));
        }
        if (g.sensitivity != 0.0f) {
            line(LocalizeFormat(LocalizeText("fishing.box.sensitivity", "Sensitivity:  %1"), {std::format("{:+}", std::lround(g.sensitivity * 100.0f))}));
        }
        if (g.control != 0.0f) {
            line(LocalizeFormat(LocalizeText("fishing.box.control", "Control:  %1"), {std::format("{:+}", std::lround(g.control * 100.0f))}));
        }
        if (g.magic > 0.0f) {
            line(LocalizeFormat(LocalizeText("fishing.box.magic", "Magic:  %1"), {std::format("{:+}", std::lround(g.magic * 100.0f))}));
        }
        if (g.hold > 0.0f) {
            line(LocalizeText("fishing.box.hold", "Barbed: a fish must run further to throw it"));
        }
        if (g.size > 0.0f) {
            line(LocalizeText("fishing.box.big", "Bigger fish take it"));
        } else if (g.size < 0.0f) {
            line(LocalizeText("fishing.box.small", "Smaller fish take it"));
        }
        if (g.deep > 0.0f) {
            line(LocalizeText("fishing.box.deep", "Sits deep: strong fighters bite more,"));
            line(LocalizeText("fishing.box.deep2", "small fish less"));
        }
        if (g.price == 0 && std::abs(g.line - 1.0f) < 0.01f && std::abs(g.reel - 1.0f) < 0.01f) {
            line(LocalizeText("fishing.box.plain", "Plain tackle, nothing special."), ui::ColorWhite, 0x68);
        }
        dy += 6;
        if (GearOn(g.kind) == row.gear) {
            line(LocalizeText("fishing.box.on", "It is on your rod."), ui::ColorYellow);
        } else if (HasGear(row.gear)) {
            line(LocalizeText("fishing.box.put_on", "{cross} Put it on"), ui::ColorYellow);
        } else if (!SoldHere(g.price)) {
            line(LocalizeText("fishing.only_queens", "Sold in Queens, at the anglers' shop."), ui::ColorYellow);
        } else {
            const bool afford = SaveData != nullptr && SaveData->GetFishingPoint() >= Price(g.price);
            line(LocalizeFormat(LocalizeText("fishing.tackle.buy", "{cross} Buy for %1 FP"), {std::to_string(Price(g.price))}), ui::ColorYellow,
                 afford ? 0x80 : 0x50);
        }
        line(LocalizeText("fishing.box.apart", "Kept in your tackle box, not your bag."), ui::ColorWhite, 0x58);
        return;
    }
    const Boat &b = d.boats[row.boat];
    PutText(b.name, dx, dy, ui::ColorGold, 0.82f);
    dy += 30;
    line(LocalizeText("fishing.box.boat_what", "Row out from Queens' dock:"));
    line(LocalizeFormat(LocalizeText("fishing.box.boat_reach", "reaches deep water (level %1)"), {std::to_string(row.boat + 1)}));
    line(LocalizeText("fishing.box.boat_more", "one more fish, and bigger ones"));
    dy += 6;
    if (HasBoat(row.boat)) {
        line(LocalizeText("fishing.box.boat_yours", "Yours: it waits at the dock."), ui::ColorYellow);
    } else if (!BoatOpen(row.boat)) {
        line(LocalizeFormat(LocalizeText("fishing.box.boat_needs", "Sold once you have caught %1 kinds"), {std::to_string(b.kinds)}), ui::ColorWhite, 0x70);
        if (b.legends > 0) {
            line(LocalizeFormat(LocalizeText("fishing.box.boat_legends", "and %1 legends"), {std::to_string(b.legends)}), ui::ColorWhite, 0x70);
        }
    } else if (!InQueens()) {
        line(LocalizeText("fishing.only_queens", "Sold in Queens, at the anglers' shop."), ui::ColorYellow);
    } else {
        const bool afford = SaveData != nullptr && SaveData->GetFishingPoint() >= Price(b.price);
        line(LocalizeFormat(LocalizeText("fishing.tackle.buy", "{cross} Buy for %1 FP"), {std::to_string(Price(b.price))}), ui::ColorYellow, afford ? 0x80 : 0x50);
    }
    // Out at sea, the tide and the moon matter.
    dy += 10;
    line(LocalizeFormat(LocalizeText("fishing.box.now", "Now: %1, %2"),
                        {Tide() > 0 ? LocalizeText("fishing.tide.high", "high tide") : Tide() < 0 ? LocalizeText("fishing.tide.low", "low tide")
                                                                                              : LocalizeText("fishing.tide.turning", "the tide turning"),
                         MoonName()}),
         ui::ColorWhite, 0x70);
}

void BoxChoose() {
    const Data &d = FishData();
    const auto  rows = BoxRows();
    if (g_box_sel < 0 || g_box_sel >= static_cast<int>(rows.size()) || SaveData == nullptr) {
        return;
    }
    const BoxRow &row = rows[g_box_sel];
    const int     fp = SaveData->GetFishingPoint();
    if (row.gear >= 0) {
        const Gear &g = d.gear[row.gear];
        if (!HasGear(row.gear)) {
            if (g.price < 0 || fp < Price(g.price) || !SoldHere(g.price)) {
                ComMenuSePlay(MENU_SOUND_REFUSE);
                return;
            }
            SaveData->SetFishingPoint(fp - Price(g.price));
            GiveGear(row.gear);
            g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.tackle.bought", "You bought the %1!"), {g.name}));
        }
        if (MoreRecord *m = More(true); m != nullptr) {
            const int shift = g.kind % 2 * 4;
            m->gear_on[g.kind / 2] = static_cast<std::uint8_t>((m->gear_on[g.kind / 2] & ~(15 << shift)) | GearPlace(row.gear) << shift);
        }
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        return;
    }
    if (HasBoat(row.boat) || !BoatOpen(row.boat) || !InQueens() || fp < Price(d.boats[row.boat].price)) {
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return;
    }
    if (MoreRecord *m = More(true); m != nullptr) {
        SaveData->SetFishingPoint(fp - Price(d.boats[row.boat].price));
        m->boats_owned = static_cast<std::uint8_t>(m->boats_owned | 1u << row.boat);
        g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.tackle.bought", "You bought the %1!"), {d.boats[row.boat].name}));
        ComMenuSePlay(MENU_SOUND_CONFIRM);
    }
}

void DrawGuide() {
    const Data            &d = FishData();
    const std::vector<int> list = GuideList();
    if (list.empty()) {
        return;
    }
    g_guide_sel = std::clamp(g_guide_sel, 0, static_cast<int>(list.size()) - 1);
    constexpr int kRows = 13, kRowH = 21, kX = 44, kY = 34, kTop = kY + 56;
    g_guide_top = std::clamp(g_guide_top, std::max(0, g_guide_sel - kRows + 1), g_guide_sel);

    ui::TrackerWindow::DrawDark(kX - 14, kY - 10, 580, 420, 0xD0);
    PutText(LocalizeText("fishing.guide.title", "FISH GUIDE"), kX, kY, ui::ColorGold, 0.9f);
    ui::Label(LocalizeFormat(LocalizeText("fishing.guide.rank", "%1   %2 FP"),
                             {RankName(), std::to_string(SaveData != nullptr ? SaveData->GetFishingPoint() : 0)}),
              ui::ColorWhite, ui::Alignment::Right, true, 0.66f)
        .Draw(kX + 560, kY + 4, 0x80);
    // The pages: {left} Fish  Rods  Tackle Box  Prizes  Aquarium  Contests  Requests {right}
    const std::array<std::string, kTabs> tabs = {LocalizeText("fishing.tab.fish", "Fish"), LocalizeText("fishing.tab.rods", "Rods"),
                                                 LocalizeText("fishing.tab.prizes", "Prizes"), LocalizeText("fishing.tab.aquarium", "Aquarium"),
                                                 LocalizeText("fishing.tab.contests", "Contests"), LocalizeText("fishing.tab.requests", "Requests"),
                                                 LocalizeText("fishing.tab.box", "Tackle Box")};
    PutText("{left}", kX + 2, kY + 26, ui::ColorWhite, 0.6f, 0x70);
    for (int i = 0, x = kX + 28; i < kTabs; i++) {
        const int t = kTabOrder[i];
        PutText(tabs[t], x, kY + 26, t == g_tab ? ui::ColorYellow : ui::ColorWhite, 0.6f, t == g_tab ? 0x80 : 0x50);
        x += t == 6 ? 88 : t == 3 || t == 4 || t == 5 ? 72 : 52;
    }
    PutText("{right}", kX + 546, kY + 26, ui::ColorWhite, 0.6f, 0x70);
    if (g_tab != 0) {
        std::string controls;
        if (g_tab == 6) {
            DrawBox(kX, kTop);
            controls = LocalizeText("fishing.box.controls", "{up} {down} Select   {cross} Buy / Put on   {left} {right} Page   {circle} Close");
        } else if (g_tab == 1) {
            DrawTackle(kX, kTop);
            controls = g_tackle_sel < static_cast<int>(d.rods.size()) && GrowsInto(g_tackle_sel) >= 0
                           ? LocalizeText("fishing.tackle.controls_grow", "{up} {down} Select   {cross} Choose   {square} Grow   {circle} Close")
                           : LocalizeText("fishing.tackle.controls", "{up} {down} Select   {cross} Choose   {left} {right} Page   {circle} Close");
        } else if (g_tab == 2) {
            DrawPrizes(kX, kTop);
            controls = LocalizeText("fishing.prizes.controls", "{up} {down} Select   {left} {right} Page   {circle} Close");
        } else if (g_tab == 3) {
            DrawTank(kX, kTop);
            controls = g_mode == Mode::kList    ? LocalizeText("fishing.tank.controls", "{up} {down} Select   {cross} Choose   {left} {right} Page   {circle} Close")
                       : g_mode == Mode::kRace ? LocalizeText("fishing.race.controls", "{cross} Skip to the finish")
                       : g_mode == Mode::kRaceEnd ? LocalizeText("fishing.race.end_controls", "{cross} Back")
                                                  : LocalizeText("fishing.tank.menu_controls", "{up} {down} Select   {cross} Choose   {circle} Back");
        } else if (g_tab == 5) {
            DrawQuests(kX, kTop);
            controls = LocalizeText("fishing.prizes.controls", "{up} {down} Select   {left} {right} Page   {circle} Close");
        } else {
            DrawContests(kX, kTop);
            controls = ContestNow() >= 0 && ContestNow() == g_contest_sel
                           ? LocalizeText("fishing.contest.controls_give_up", "{up} {down} Select   {cross} Give up   {left} {right} Page   {circle} Close")
                           : LocalizeText("fishing.contest.controls", "{up} {down} Select   {cross} Enter   {left} {right} Page   {circle} Close");
        }
        ui::Label(controls, ui::ColorWhite, ui::Alignment::Center, true, 0.66f).Draw(320, kY + 396, 0x80);
        return;
    }
    ui::Label(LocalizeFormat(LocalizeText("fishing.guide.count_moon", "Caught %1 of %2      %3"),
                             {std::to_string(KindsCaught()), std::to_string(list.size()), MoonName()}),
              ui::ColorWhite, ui::Alignment::Left, true, 0.58f)
        .Draw(kX + 10, kY + 350, 0x78);

    for (int row = 0; row < kRows && g_guide_top + row < static_cast<int>(list.size()); row++) {
        const int      i = g_guide_top + row, id = list[i];
        const FishDef &f = d.fish[id];
        const bool     known = Caught(id) > 0;
        std::string    name = known ? f.name : "???";
        if (f.legend) {
            name += "  *";
        }
        const u32 colour = i == g_guide_sel ? ui::ColorYellow : (f.legend ? ui::ColorGold : ui::ColorWhite);
        PutText(name, kX + 10, kTop + row * kRowH, colour, 0.7f, known || i == g_guide_sel ? 0x80 : 0x58);
    }
    if (g_guide_top > 0) {
        PutText("{up}", kX + 150, kTop - 14, ui::ColorWhite, 0.6f);
    }
    if (g_guide_top + kRows < static_cast<int>(list.size())) {
        PutText("{down}", kX + 150, kTop + kRows * kRowH, ui::ColorWhite, 0.6f);
    }

    // The selected fish. Unknown: only where it swims; an unknown legend also its rumour (when and what bait).
    const int      id = list[g_guide_sel];
    const FishDef &f = d.fish[id];
    const int      n = Caught(id);
    const FishCount *rec = Count(id, false);
    const int      dx = kX + 200;
    int            y = kTop;
    auto           field = [&](const char *key, const char *label, const std::string &value) {
        if (value.empty()) {
            return;
        }
        PutText(LocalizeText(std::string("fishing.guide.") + key, label), dx, y, ui::ColorYellow, 0.66f);
        PutText(value, dx + 92, y, ui::ColorWhite, 0.66f);
        y += 22;
    };
    PutText(n > 0 ? f.name : (f.legend ? LocalizeText("fishing.guide.unknown_legend", "??? (a legend)") : std::string("???")), dx, y,
         f.legend ? ui::ColorGold : ui::ColorWhite, 0.86f);
    y += 30;
    if (f.legend) {
        PutText(n > 0 ? LocalizeText("fishing.guide.legend", "A legend of these waters.")
                   : LocalizeText("fishing.guide.rumour", "Anglers tell of a giant here..."),
             dx, y, ui::ColorGold, 0.62f);
        y += 24;
    }
    field("where", "Where", Where(id));
    if (n > 0 || f.legend) { // v0.7
        field("rarity", "Rarity", LocalizeText(std::format("fishing.rarity.{}", Rarity(id)), kRarityNames[Rarity(id)]));
        int boat = 0;
        for (const Spot &spot : d.spots) {
            for (const Spawn &sp : spot.fish) {
                boat = sp.fish == id && sp.boat > 0 && (boat == 0 || sp.boat < boat) ? sp.boat : boat;
            }
        }
        if (boat > 0 && boat <= static_cast<int>(d.boats.size())) {
            field("boat", "Reach", LocalizeFormat(LocalizeText("fishing.guide.boat", "Out at sea: the %1"), {d.boats[boat - 1].name}));
        }
    }
    if (n > 0 || f.legend) {
        field("bait", "Bait", Baits(f));
        field("time", "When", When(id, kTimes, &Spawn::time, "More in the %1", "%1 only"));
        if (FishingWeather() >= 0 || n > 0) {
            field("weather", "Weather", When(id, kWeathers, &Spawn::weather, "More in %1", "%1 only"));
        }
        if (FishingSeason() >= 0) {
            field("season", "Season", When(id, kSeasons, &Spawn::season, "More in %1", "%1 only"));
        }
    }
    if (n > 0) {
        y += 8;
        field("caught", "Caught", std::to_string(n));
        const int best = rec != nullptr ? rec->best_cm : 0;
        field("best", "Biggest", std::format("{}cm  {}", best, Weight(id, best)));
        field("points", "Points", std::format("{} - {} FP", f.points_min, f.points_max));
        const char *fight = f.fight < 0.25f ? "Gentle" : f.fight < 0.45f ? "Lively" : f.fight < 0.7f ? "Strong" : "Fierce";
        field("fight", "Fight", LocalizeText(std::string("fishing.fight.") + fight, fight));
        std::vector<std::string> colours;
        const std::uint8_t      *bits = ColoursOf(id, false);
        for (int c = 0; bits != nullptr && c < static_cast<int>(d.mutations.size()) && c < 8; c++) {
            if ((*bits >> c & 1) != 0) {
                colours.push_back(d.mutations[c].name);
            }
        }
        field("colours", "Colours", Join(colours));
    }
    if (f.magic > 0.0f && (n > 0 || f.legend)) {
        field("magic", "Magic", LocalizeFormat(LocalizeText("fishing.guide.magic_needs", "%1  (a rod with as much holds it)"),
                                               {std::to_string(std::lround(f.magic * 100.0f))}));
    }
    if (!d.odd.empty()) {
        const ExtraRecord *x = Extra(false);
        const int          found = x != nullptr ? std::popcount(x->odd_found) : 0;
        PutText(LocalizeFormat(LocalizeText("fishing.guide.odd", "Odd finds: %1 of %2"), {std::to_string(found), std::to_string(d.odd.size())}),
                kX + 10, kY + 370, ui::ColorWhite, 0.58f, 0x68);
    }
    ui::Label(LocalizeText("fishing.guide.controls", "{up} {down} Select   {left} {right} Page   {circle} Close"), ui::ColorWhite,
              ui::Alignment::Center, true, 0.66f)
        .Draw(320, kY + 396, 0x80);
}

// ---------------------------------------------------------------- the aquarium and contest pages

std::string SexText(const KeptFish &k) {
    return Female(k) ? LocalizeText("fishing.tank.female", "(F)") : LocalizeText("fishing.tank.male", "(M)");
}

// What raises what: "Boost +2, Stamina +1".
std::string FoodText(int b) {
    const Food              &f = FishData().foods[b];
    std::vector<std::string> parts;
    for (int s = 0; s < kStats; s++) {
        if (f.stat[s] != 0) {
            parts.push_back(std::format("{} {:+}", StatName(s), f.stat[s]));
        }
    }
    if (f.swap_sex) {
        parts.push_back(LocalizeText("fishing.tank.swaps", "turns its sex"));
    }
    return Join(parts);
}

// The rows of the menu open on the aquarium page.
std::vector<std::string> Items() {
    const Data              &d = FishData();
    std::vector<std::string> out;
    switch (g_mode) {
    case Mode::kMenu: {
        static constexpr std::array<const char *, 5> kKeys = {"feed", "breed", "race", "release", "back"};
        static constexpr std::array<const char *, 5> kText = {"Feed", "Breed", "Race", "Let it go", "Back"};
        for (int i = 0; i < 5; i++) {
            out.push_back(LocalizeText(std::string("fishing.tank.") + kKeys[i], kText[i]));
        }
        break;
    }
    case Mode::kFeed:
        for (const int b : BaitsOwned()) {
            out.push_back(std::format("{} x{}:  {}", BaitName(b), BaitCount(b), FoodText(b)));
        }
        break;
    case Mode::kBreed:
        for (const int j : Partners(g_tank_sel)) {
            const KeptFish &k = *TankFish(j);
            out.push_back(std::format("{} {}  {}cm", Title(FishId(k), ColourOf(k)), SexText(k), k.cm));
        }
        break;
    case Mode::kRelease:
        if (const KeptFish *k = TankFish(g_tank_sel); k != nullptr) {
            out.push_back(LocalizeFormat(LocalizeText("fishing.tank.release_yes", "Let it go  (+%1 FP)"), {std::to_string(ReleasePoints(*k))}));
            out.push_back(LocalizeText("fishing.tank.release_no", "Keep it"));
        }
        break;
    case Mode::kRaceClass:
        for (int c = 0; c < static_cast<int>(d.races.size()); c++) {
            out.push_back(ClassOpen(c) ? d.races[c].name
                                       : LocalizeFormat(LocalizeText("fishing.race.locked", "%1  (win the one before)"), {d.races[c].name}));
        }
        break;
    case Mode::kRaceTactics:
        for (int t = 0; t < 6; t++) {
            out.push_back(std::format("{}:  {}", TacticsName(t),
                                      LocalizeText(std::string("fishing.race.tactics_help") + std::to_string(t), kTacticsHelp[t])));
        }
        break;
    default:
        break;
    }
    return out;
}

void Bar(int x, int y, int w, float value, const std::string &label, bool gold = false, bool red = false) {
    ui::ProgressBarStyle style{};
    style.text_scale = 0.56f;
    if (gold || red) {
        style.fill_r = red ? 140 : 110;
        style.fill_g = red ? 30 : 85;
        style.fill_b = red ? 25 : 20;
        style.hi_r = red ? 175 : 145;
        style.hi_g = red ? 55 : 115;
        style.hi_b = red ? 45 : 40;
    }
    ui::ProgressBar::Draw(ui::Rect(x, y, w, 14), std::clamp(value, 0.0f, 1.0f), label, style, 0x80);
}

void DrawRace(int x, int y) {
    const Data &d = FishData();
    const auto &info = g_race.info;
    PutText(g_race.cls < static_cast<int>(d.races.size()) ? d.races[g_race.cls].name : std::string(), x, y, ui::ColorGold, 0.8f);
    const float time = std::clamp(g_race.time, 0.0f, static_cast<float>(std::max(0, g_race.steps - 1)));
    for (int e = 0; e < fishrace::GR_FISH_MAX; e++) {
        fishrace::grRACE_PROGRESS p{};
        if (!fishrace::grGetFishProgress(const_cast<fishrace::grRACE_INFO *>(&info), e, time, &p)) {
            continue;
        }
        const int   row = y + 30 + e * 44; // a row each: fish change lanes, and two in one lane would hide each other
        std::string label = info.fish[e].name;
        if (p.state == fishrace::GR_RACE_STATE_GOAL) {
            label += std::format("  #{}", info.rank[e]);
        } else if (p.battle != 0) {
            label += LocalizeText("fishing.race.push", "  pushing!");
        }
        Bar(x, row, 520, p.pos / static_cast<float>(fishrace::GR_GOAL), label, e == 0, p.battle != 0);
    }
}

void DrawRaceEnd(int x, int y) {
    const Data &d = FishData();
    const auto &info = g_race.info;
    PutText(LocalizeFormat(LocalizeText("fishing.race.result", "%1: results"),
                           {g_race.cls < static_cast<int>(d.races.size()) ? d.races[g_race.cls].name : std::string()}),
            x, y, ui::ColorGold, 0.8f);
    for (int place = 1; place <= fishrace::GR_FISH_MAX; place++) {
        for (int e = 0; e < fishrace::GR_FISH_MAX; e++) {
            if (info.rank[e] == place) {
                PutText(std::format("{}.  {}", place, info.fish[e].name), x + 10, y + 12 + place * 24, e == 0 ? ui::ColorYellow : ui::ColorWhite,
                        0.7f);
            }
        }
    }
    PutText(g_race.place == 1 ? LocalizeText("fishing.race.won", "Your fish won!")
                              : LocalizeFormat(LocalizeText("fishing.race.placed", "Your fish placed %1."), {std::to_string(g_race.place)}),
            x, y + 200, g_race.place == 1 ? ui::ColorGold : ui::ColorWhite, 0.76f);
}

void DrawTank(int x, int y) {
    if (g_mode == Mode::kRace) {
        DrawRace(x, y);
        return;
    }
    if (g_mode == Mode::kRaceEnd) {
        DrawRaceEnd(x, y);
        return;
    }
    const int n = TankSize();
    if (TankCount() == 0) {
        PutText(LocalizeText("fishing.tank.empty", "Your aquarium is empty."), x + 10, y, ui::ColorWhite, 0.7f);
        PutText(LocalizeText("fishing.tank.how", "After a catch, choose to keep the fish and it lives here."), x + 10, y + 26, ui::ColorWhite,
                0.62f, 0x68);
        PutText(LocalizeText("fishing.tank.how2", "Feed it bait to train it, breed it, and race it against the villagers' fish."), x + 10,
                y + 46, ui::ColorWhite, 0.62f, 0x68);
        return;
    }
    g_tank_sel = std::clamp(g_tank_sel, 0, n - 1);
    for (int i = 0; i < n; i++) {
        const KeptFish *k = TankFish(i);
        const u32       colour = i == g_tank_sel ? ui::ColorYellow : (k != nullptr && ColourOf(*k) >= 0 ? ui::ColorGold : ui::ColorWhite);
        PutText(k != nullptr ? std::format("{} {}", Title(FishId(*k), ColourOf(*k)), SexText(*k))
                             : LocalizeText("fishing.tank.free", "- empty -"),
                x + 10, y + i * 21, colour, 0.64f, k != nullptr || i == g_tank_sel ? 0x80 : 0x48);
    }
    const KeptFish *k = TankFish(g_tank_sel);
    if (k == nullptr) {
        return;
    }
    const int dx = x + 250;
    PutText(Title(FishId(*k), ColourOf(*k)), dx, y, ColourOf(*k) >= 0 ? ui::ColorGold : ui::ColorWhite, 0.8f);
    PutText(std::format("{}  {}cm   {} {}/{}", SexText(*k), k->cm, LocalizeText("fishing.tank.wins", "Races won"), k->wins, k->races), dx,
            y + 22, ui::ColorWhite, 0.6f);
    if (k->traits != 0) { // v0.7 (fish kept before it have none)
        ui::Label(TraitText(k->traits), ui::ColorWhite, ui::Alignment::Right, true, 0.54f).Draw(dx + 300, y + 4, 0x68);
    }
    for (int s = 0; s < kStats; s++) {
        Bar(dx, y + 44 + s * 19, 270, k->stat[s] / 100.0f, std::format("{} {}", StatName(s), k->stat[s]));
    }
    PutText(LocalizeFormat(LocalizeText("fishing.tank.state", "Eats %1 more   Tired %2/9"), {std::to_string(k->feeds), std::to_string(k->fatigue)}),
            dx, y + 144, ui::ColorWhite, 0.6f, 0x70);
    if (g_mode == Mode::kList) {
        return;
    }
    const std::vector<std::string> items = Items();
    const int                      my = y + 170;
    if (items.empty()) {
        const char *why = g_mode == Mode::kFeed    ? "You carry no bait to feed it."
                          : g_mode == Mode::kBreed ? "No partner: a fish of its kind and the other sex, bred under twice, and room for the young."
                                                   : "Nothing here.";
        PutText(LocalizeText(g_mode == Mode::kFeed ? "fishing.tank.no_bait" : "fishing.tank.no_partner", why), dx, my, ui::ColorWhite, 0.58f);
        return;
    }
    const int rows = 9;
    const int top = std::clamp(g_pick - rows + 1, 0, std::max(0, static_cast<int>(items.size()) - rows));
    for (int i = top; i < static_cast<int>(items.size()) && i < top + rows; i++) {
        const bool locked = g_mode == Mode::kRaceClass && !ClassOpen(i);
        PutText(items[i], dx, my + (i - top) * 19, i == g_pick ? ui::ColorYellow : ui::ColorWhite, 0.58f, locked ? 0x50 : 0x80);
    }
}

std::string SpotName(int spot) {
    const auto &spots = FishData().spots;
    return spot < 0 ? LocalizeText("fishing.contest.any_spot", "any fishing spot")
                    : spot < static_cast<int>(spots.size()) ? spots[spot].name : std::string("?");
}

std::string GoalName(const Contest &c) {
    if (c.goal == "length") {
        return LocalizeText("fishing.contest.goal_length", "the most length in all");
    }
    if (c.goal == "points") {
        return LocalizeText("fishing.contest.goal_points", "the most fishing points");
    }
    if (c.goal == "rare") {
        return LocalizeText("fishing.contest.goal_rare", "the most rare fish");
    }
    return LocalizeText("fishing.contest.goal_biggest", "the biggest fish");
}

void DrawContests(int x, int y) {
    const Data &d = FishData();
    if (d.contests.empty()) {
        PutText(LocalizeText("fishing.contest.none", "No contests are held."), x + 10, y, ui::ColorWhite, 0.7f);
        return;
    }
    g_contest_sel = std::clamp(g_contest_sel, 0, static_cast<int>(d.contests.size()) - 1);
    const ExtraRecord *x_rec = Extra(false);
    const int          now = ContestNow();
    for (int i = 0; i < static_cast<int>(d.contests.size()); i++) {
        const bool open = ContestOpen(i);
        const bool won = x_rec != nullptr && x_rec->contest_won[i] > 0;
        PutText(d.contests[i].name + (won ? "  *" : ""), x + 10, y + i * 21, i == g_contest_sel ? ui::ColorYellow : ui::ColorWhite,
                0.64f, open || i == g_contest_sel || i == now ? 0x80 : 0x50);
    }
    const Contest &c = d.contests[g_contest_sel];
    const int      dx = x + 250;
    int            dy = y;
    auto           line = [&](const std::string &text, u32 colour = ui::ColorWhite, int alpha = 0x80) {
        PutText(text, dx, dy, colour, 0.6f, alpha);
        dy += 20;
    };
    PutText(c.name, dx, dy, ui::ColorGold, 0.8f);
    dy += 28;
    std::vector<std::string> times;
    for (int t = 0; t < 4; t++) {
        if (c.time[t] > 0.0f) {
            times.push_back(LocalizeText(std::string("fishing.time.") + kTimes[t], kTimes[t]));
        }
    }
    line(LocalizeFormat(LocalizeText("fishing.contest.where", "At %1, in the %2"), {SpotName(c.spot), Join(times, " / ")}));
    line(LocalizeFormat(LocalizeText("fishing.contest.goal", "Land %1 fish: %2 wins"), {std::to_string(c.catches), GoalName(c)}));
    std::vector<std::string> prize;
    if (c.item > 0 && (x_rec == nullptr || x_rec->contest_won[g_contest_sel] == 0)) {
        prize.push_back(dc::battlemenu::detail::DecodeItemNamePort(c.item, "?"));
    }
    if (c.points > 0) {
        prize.push_back(std::format("{} FP", c.points));
    }
    line(LocalizeFormat(LocalizeText("fishing.contest.prize", "Prize: %1"), {Join(prize, " + ")}), ui::ColorYellow);
    if (c.needs > 0) {
        line(LocalizeFormat(LocalizeText("fishing.contest.needs", "Opens once you have won %1 other contests"), {std::to_string(c.needs)}),
             ui::ColorWhite, 0x68);
    }
    if (x_rec != nullptr && x_rec->contest_best[g_contest_sel] > 0) {
        line(LocalizeFormat(LocalizeText("fishing.contest.best", "Your best: %1   Won: %2"),
                            {Score(c, x_rec->contest_best[g_contest_sel]), std::to_string(x_rec->contest_won[g_contest_sel])}));
    }
    dy += 8;
    if (now == g_contest_sel && x_rec != nullptr) {
        line(LocalizeFormat(LocalizeText("fishing.contest.under_way", "Under way: %1 fish left, your score %2"),
                            {std::to_string(x_rec->contest_left), Score(c, x_rec->contest_score)}),
             ui::ColorYellow);
        for (int r = 0; r < static_cast<int>(c.rivals.size()); r++) {
            line(std::format("   {}:  {}", c.rivals[r].first, Score(c, RivalScoreOf(now, r))));
        }
    } else {
        std::vector<std::string> rivals;
        for (const auto &[name, skill] : c.rivals) {
            rivals.push_back(name);
        }
        line(LocalizeFormat(LocalizeText("fishing.contest.rivals", "Against: %1"), {Join(rivals)}));
        if (now >= 0) {
            line(LocalizeFormat(LocalizeText("fishing.contest.busy", "You are in the %1."), {d.contests[now].name}), ui::ColorWhite, 0x68);
        } else if (ContestOpen(g_contest_sel)) {
            line(LocalizeText("fishing.contest.open", "Open now!"), ui::ColorYellow);
        } else {
            line(LocalizeText("fishing.contest.closed", "Not open here, now."), ui::ColorWhite, 0x68);
        }
    }
}

// Cross on the contest page: enter the one chosen, or give up the one under way.
void ContestChoose() {
    ExtraRecord *x = Extra(false);
    const int    now = ContestNow();
    if (now >= 0 && now == g_contest_sel && x != nullptr) {
        x->contest_now = 0;
        ComMenuSePlay(MENU_SOUND_REFUSE);
        g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.contest.left", "You left the %1."), {FishData().contests[now].name}));
        return;
    }
    if (now >= 0 || !ContestOpen(g_contest_sel)) {
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return;
    }
    StartContest(g_contest_sel);
}

// Cross in a menu of the aquarium page.
void TankChoose() {
    KeptFish *k = TankFish(g_tank_sel);
    if (k == nullptr) {
        g_mode = Mode::kList;
        return;
    }
    switch (g_mode) {
    case Mode::kMenu: {
        static constexpr std::array<Mode, 5> kTo = {Mode::kFeed, Mode::kBreed, Mode::kRaceClass, Mode::kRelease, Mode::kList};
        g_mode = kTo[std::clamp(g_pick, 0, 4)];
        g_pick = g_mode == Mode::kRaceClass ? std::max(0, static_cast<int>(FishData().races.size()) - 1) : 0;
        while (g_mode == Mode::kRaceClass && g_pick > 0 && !ClassOpen(g_pick)) {
            g_pick--; // the best class open
        }
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        return;
    }
    case Mode::kFeed: {
        const std::vector<int> baits = BaitsOwned();
        if (baits.empty()) {
            ComMenuSePlay(MENU_SOUND_REFUSE);
            return;
        }
        Feed(*k, baits[std::clamp(g_pick, 0, static_cast<int>(baits.size()) - 1)]);
        return;
    }
    case Mode::kBreed: {
        const std::vector<int> partners = Partners(g_tank_sel);
        if (partners.empty()) {
            ComMenuSePlay(MENU_SOUND_REFUSE);
            return;
        }
        Breed(g_tank_sel, partners[std::clamp(g_pick, 0, static_cast<int>(partners.size()) - 1)]);
        g_mode = Mode::kList;
        return;
    }
    case Mode::kRelease:
        if (g_pick == 0) {
            const int points = ReleasePoints(*k);
            const std::string name = Title(FishId(*k), ColourOf(*k));
            SaveData->AddFishingPoint(points);
            *k = KeptFish{};
            g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.tank.released", "You let the %1 go.  +%2 FP"), {name, std::to_string(points)}));
            g_mode = Mode::kList;
        } else {
            g_mode = Mode::kMenu;
            g_pick = 3;
        }
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        return;
    case Mode::kRaceClass:
        if (!ClassOpen(g_pick)) {
            ComMenuSePlay(MENU_SOUND_REFUSE);
            return;
        }
        g_race_class = g_pick;
        g_mode = Mode::kRaceTactics;
        g_pick = 0;
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        return;
    case Mode::kRaceTactics:
        StartRace(g_tank_sel, g_race_class, std::clamp(g_pick, 0, 5));
        g_mode = Mode::kRace;
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        return;
    default:
        return;
    }
}

// The aquarium page's input while a menu or a race is open (the page's own list is the guide's).
void TankInput() {
    if (g_mode == Mode::kRace) {
        g_race.time += g_race.rate;
        if (GamePad.Down(PAD_CROSS | PAD_CIRCLE) != 0) {
            g_race.time = g_race.last + 61.0f * g_race.rate; // to the end
        }
        if (g_race.time > g_race.last + 60.0f * g_race.rate) {
            g_mode = Mode::kRaceEnd;
            EndRace();
        }
        return;
    }
    if (g_mode == Mode::kRaceEnd) {
        if (GamePad.Down(PAD_CROSS | PAD_CIRCLE) != 0) {
            g_mode = Mode::kList;
            ComMenuSePlay(MENU_SOUND_CONFIRM);
        }
        return;
    }
    const int count = static_cast<int>(Items().size());
    if (GamePad.Down(PAD_CIRCLE | PAD_TRIANGLE) != 0) {
        g_mode = g_mode == Mode::kMenu ? Mode::kList : g_mode == Mode::kRaceTactics ? Mode::kRaceClass : Mode::kMenu;
        g_pick = 0;
        ComMenuSePlay(MENU_SOUND_REFUSE);
    } else if (GamePad.Down(PAD_UP) != 0 && count > 0) {
        g_pick = (g_pick + count - 1) % count;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    } else if (GamePad.Down(PAD_DOWN) != 0 && count > 0) {
        g_pick = (g_pick + 1) % count;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    } else if (GamePad.Down(PAD_CROSS) != 0) {
        TankChoose();
    }
    g_pick = std::clamp(g_pick, 0, std::max(0, static_cast<int>(Items().size()) - 1));
}

// After the game's catch message: keep the fish in the aquarium, or let it go. Drawn by FishingOverhaulDraw.
// ---------------------------------------------------------------- rod experience and villager requests

// Each fish landed builds up the rod that caught it, more for a stronger fish.
void RodExperience(int id) {
    const int      i = RodIndex();
    std::uint16_t *xp = RodXp(i, true);
    const FishDef *f = Def(id);
    if (xp == nullptr) {
        return;
    }
    const Data &d = FishData();
    const int   level = RodLevel(i), could = GrowsInto(i);
    *xp = static_cast<std::uint16_t>(std::min<long>(65535, *xp + 1 + std::lround((f != nullptr ? f->fight : 0.3f) * 10.0f)));
    if (std::getenv("KZ_FISHING_LOG") != nullptr) {
        std::fprintf(stderr, "fishing: rod %d experience %d, +%d, grows into %d\n", i, *xp, RodLevel(i), GrowsInto(i));
    }
    if (RodLevel(i) > level) {
        g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.rod.level", "Your %1 built up to +%2!"),
                                          {d.rods[i].name, std::to_string(RodLevel(i))}));
    }
    if (const int into = GrowsInto(i); into >= 0 && could < 0) {
        g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.rod.can_grow", "Your %1 can grow into the %2 (Tackle page)"),
                                          {d.rods[i].name, d.rods[into].name}));
    }
}

bool QuestDone(int q) {
    const MoreRecord *m = More(false);
    return m != nullptr && q >= 0 && q < 32 && (m->quests_done >> q & 1) != 0;
}

bool QuestOpen(int q) {
    const auto &quests = FishData().quests;
    return q >= 0 && q < static_cast<int>(quests.size()) && !QuestDone(q) && (quests[q].after < 0 || QuestDone(quests[q].after));
}

bool QuestMet(const Quest &q, int id, int cm, int colour) {
    return (q.fish < 0 || q.fish == id) && cm >= q.min_cm && (q.colour < 0 || q.colour == colour) && (q.time < 0 || q.time == TimeNow()) &&
           (q.spot < 0 || q.spot == g_spot);
}

Prize QuestReward(const Quest &q) {
    Prize p;
    p.item = q.item;
    p.points = q.points;
    return p;
}

// A fish landed: every open request it meets is done, and rewarded.
void QuestCatch(int id, int cm, int colour) {
    const auto &quests = FishData().quests;
    for (int q = 0; q < static_cast<int>(quests.size()); q++) {
        if (!QuestOpen(q) || !QuestMet(quests[q], id, cm, colour)) {
            continue;
        }
        if (quests[q].item > 0) {
            CDngStatusData *status = SaveData->GetDngStatus();
            if (status == nullptr || status->CheckItemGet(quests[q].item) != 0) {
                g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.quest.full", "%1 has a reward, but your bag is full"), {quests[q].giver}));
                continue;
            }
            status->GetItem(quests[q].item, 0);
        }
        if (quests[q].points > 0) {
            SaveData->AddFishingPoint(quests[q].points);
        }
        More(true)->quests_done |= 1u << q;
        g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.quest.done", "%1's request done!  %2"),
                                          {quests[q].giver, PrizeText(QuestReward(quests[q]))}));
        if (std::getenv("KZ_FISHING_LOG") != nullptr) {
            std::fprintf(stderr, "fishing: request %d done (%s)\n", q, quests[q].giver.c_str());
        }
    }
}

// Words in lines of at most `width` characters.
std::vector<std::string> Wrap(const std::string &text, std::size_t width) {
    std::vector<std::string> lines(1);
    std::size_t              start = 0;
    while (start < text.size()) {
        std::size_t end = text.find(' ', start);
        end = end == std::string::npos ? text.size() : end;
        const std::string word = text.substr(start, end - start);
        if (!lines.back().empty() && lines.back().size() + 1 + word.size() > width) {
            lines.emplace_back();
        }
        lines.back() += (lines.back().empty() ? "" : " ") + word;
        start = end + 1;
    }
    return lines;
}

void DrawQuests(int kX, int top) {
    const Data &d = FishData();
    const int   n = static_cast<int>(d.quests.size());
    if (n == 0) {
        PutText(LocalizeText("fishing.quest.none", "Nobody has asked for a fish."), kX + 20, top, ui::ColorWhite, 0.66f, 0x70);
        return;
    }
    g_quest_sel = std::clamp(g_quest_sel, 0, n - 1);
    constexpr int kRows = 14, kRowH = 21;
    const int     first = std::clamp(g_quest_sel - kRows + 1, 0, std::max(0, n - kRows));
    for (int row = 0; row < kRows && first + row < n; row++) {
        const int   q = first + row;
        const bool  sel = q == g_quest_sel, done = QuestDone(q), open = QuestOpen(q);
        PutText(open || done ? d.quests[q].giver : std::string("???"), kX + 20, top + row * kRowH, sel ? ui::ColorYellow : ui::ColorWhite, 0.68f,
                open || sel ? 0x80 : 0x58);
        if (done) {
            PutText(LocalizeText("fishing.quest.state_done", "Done"), kX + 150, top + row * kRowH + 2, ui::ColorWhite, 0.56f, 0x60);
        }
    }
    const Quest &q = d.quests[g_quest_sel];
    const int    dx = kX + 220;
    int          dy = top;
    auto         line = [&](const std::string &text, u32 colour = ui::ColorWhite, int alpha = 0x80) {
        PutText(text, dx, dy, colour, 0.62f, alpha);
        dy += 21;
    };
    if (!QuestOpen(g_quest_sel) && !QuestDone(g_quest_sel)) {
        PutText("???", dx, dy, ui::ColorGold, 0.86f);
        dy += 32;
        if (q.after >= 0 && q.after < static_cast<int>(d.quests.size())) {
            line(LocalizeFormat(LocalizeText("fishing.quest.after", "Do %1's request first."), {d.quests[q.after].giver}), ui::ColorWhite, 0x70);
        }
        return;
    }
    PutText(q.giver, dx, dy, ui::ColorGold, 0.86f);
    dy += 30;
    for (const std::string &l : Wrap("\"" + q.text + "\"", 40)) {
        line(l, ui::ColorWhite, 0x78);
    }
    dy += 8;
    line(LocalizeFormat(LocalizeText("fishing.quest.fish", "Wants:  %1"),
                        {q.fish >= 0 && q.fish < static_cast<int>(d.fish.size()) ? d.fish[q.fish].name
                                                                                 : LocalizeText("fishing.quest.any", "any fish")}),
         ui::ColorYellow);
    if (q.min_cm > 0) {
        line(LocalizeFormat(LocalizeText("fishing.quest.size", "At least %1cm"), {std::to_string(q.min_cm)}));
    }
    if (q.colour >= 0) {
        line(LocalizeFormat(LocalizeText("fishing.quest.colour", "Colouring:  %1"), {ColourName(q.colour)}));
    }
    if (q.time >= 0 && q.time < 4) {
        line(LocalizeFormat(LocalizeText("fishing.quest.time", "Caught in the %1"), {kTimes[q.time]}));
    }
    if (q.spot >= 0) {
        line(LocalizeFormat(LocalizeText("fishing.quest.spot", "Caught at %1"), {SpotName(q.spot)}));
    }
    line(LocalizeFormat(LocalizeText("fishing.quest.reward", "Reward:  %1"), {PrizeText(QuestReward(q))}));
    if (q.town >= 0 && q.town < static_cast<int>(kTownNames.size()) && !QuestDone(g_quest_sel)) {
        line(LocalizeFormat(LocalizeText("fishing.quest.where", "Ask %1 about it in %2"), {q.giver, kTownNames[q.town]}), ui::ColorWhite, 0x70);
    }
    dy += 8;
    line(QuestDone(g_quest_sel) ? LocalizeText("fishing.quest.thanks", "Done. They are very pleased.")
                                : LocalizeText("fishing.quest.how", "Land one and it is theirs."),
         ui::ColorYellow, 0x70);
}

void DrawKeep() {
    const bool room = TankCount() < TankSize();
    ui::TrackerWindow::DrawDark(170, 262, 300, 126, 0xC0);
    PutText(LocalizeFormat(LocalizeText("fishing.keep.title", "The %1?"), {Title(g_keep_id, g_keep_colour)}), 184, 270, ui::ColorGold, 0.7f);
    ui::Label(LocalizeText(std::format("fishing.rarity.{}", Rarity(g_keep_id)), kRarityNames[Rarity(g_keep_id)]) + "  " + TraitText(g_traits),
              ui::ColorWhite, ui::Alignment::Right, true, 0.54f)
        .Draw(458, 272, 0x68);
    int y = 294;
    for (const int choice : kKeepOrder) {
        const std::string text =
            choice == 0   ? (room ? LocalizeFormat(LocalizeText("fishing.keep.keep", "Keep it in your aquarium  (-%1 FP)"), {std::to_string(g_keep_given)})
                                  : LocalizeText("fishing.keep.full", "Your aquarium is full"))
            : choice == 2 ? LocalizeFormat(LocalizeText("fishing.keep.sell", "Sell it for %1 Gilda  (-%2 FP)"),
                                           {std::to_string(SellPrice()), std::to_string(g_keep_given)})
            : choice == 3 ? LocalizeText("fishing.keep.bait", "Use it as bait (a Petite Fish)")
                          : LocalizeFormat(LocalizeText("fishing.keep.release_fp", "Let it go  (+%1 FP)"), {std::to_string(g_keep_given)});
        PutText(text, 194, y, g_keep_pick == choice ? ui::ColorYellow : ui::ColorWhite, 0.62f, KeepChoiceOpen(choice) ? 0x80 : 0x48);
        y += 22;
    }
}

void DrawFight() {
    const Data &d = FishData();
    if (g_fight_id < 0 || g_fight_id >= static_cast<int>(d.fish.size())) {
        return;
    }
    const FishDef &f = d.fish[g_fight_id];
    constexpr int  kX = 150, kY = 310, kW = 340;
    ui::TrackerWindow::DrawDark(kX - 12, kY - 8, kW + 24, 120, 0xC0);
    const bool  owl = FishingPet() == 1; // the owl knows every fish by sight
    std::string name = g_catch_odd >= 0                ? LocalizeText("fishing.fight.odd", "Something odd...")
                       : Caught(g_fight_id) > 0 || owl ? f.name
                       : (f.legend ? LocalizeText("fishing.fight.huge", "Something huge!") : "???");
    PutText(name, kX, kY, f.legend ? ui::ColorGold : ui::ColorWhite, 0.76f);
    if (g_catch_odd < 0) { // v0.7: this one's temper and age; the Lunar Bot reads its size too
        std::string about = TraitText(g_traits);
        if (const CFish *fish = FishingGetBattleFish(); FishingPet() == 5 && fish != nullptr) {
            about += std::format("   ~{}cm", static_cast<int>(fish->size * 10.0f));
        }
        ui::Label(about, ui::ColorWhite, ui::Alignment::Right, true, 0.54f).Draw(kX + kW, kY + 13, 0x68);
    }
    if (g_stage_frames > 0) {
        g_stage_frames--;
        const std::string text = g_stage > 0 && g_stage <= static_cast<int>(d.stages.size())
                                     ? LocalizeText(std::format("fishing.stage.{}", g_stage), d.stages[g_stage - 1].text)
                                     : std::string();
        ui::Label(text, ui::ColorGold, ui::Alignment::Center, true, 0.9f).Draw(320, kY - 56, std::min(0x80, g_stage_frames * 3));
    }

    const float          t = g_fight.tension;
    ui::ProgressBarStyle style{};
    style.text_scale = 0.62f;
    const bool danger = t > 0.85f;
    style.fill_r = static_cast<u8>(danger ? 150 : t > 0.6f ? 130 : 30);
    style.fill_g = static_cast<u8>(danger ? 25 : t > 0.6f ? 105 : 90);
    style.fill_b = static_cast<u8>(danger ? 20 : 30);
    style.hi_r = static_cast<u8>(std::min(255, style.fill_r + 40));
    style.hi_g = static_cast<u8>(std::min(255, style.fill_g + 40));
    style.hi_b = static_cast<u8>(std::min(255, style.fill_b + 30));
    const bool blink = danger && (g_frame / 6) % 2 == 0;
    ui::ProgressBar::Draw(ui::Rect(kX, kY + 26, kW, 18), t,
                          danger ? LocalizeText("fishing.fight.straining", "LINE STRAINING!")
                                 : LocalizeText("fishing.fight.tension", "Line tension"), style,
                          blink ? 0x60 : 0x80);
    ui::ProgressBarStyle reel{};
    reel.text_scale = 0.58f;
    const float in = std::clamp(1.0f - g_fight.line / 1.0f, 0.0f, 1.0f);
    ui::ProgressBar::Draw(ui::Rect(kX, kY + 50, kW, 16), in, LocalizeText("fishing.fight.reeled", "Reeled in"), reel, 0x80);
    ui::ProgressBarStyle stamina{};
    stamina.text_scale = 0.54f;
    stamina.fill_r = 40;
    stamina.fill_g = 70;
    stamina.fill_b = 130;
    stamina.hi_r = 80;
    stamina.hi_g = 110;
    stamina.hi_b = 170;
    ui::ProgressBar::Draw(ui::Rect(kX, kY + 70, kW, 13), g_fight.stamina, LocalizeText("fishing.fight.stamina", "Its strength"), stamina, 0x78);
    std::string drag;
    for (int i = 0; i < static_cast<int>(kDrags.size()); i++) {
        drag += i <= g_drag ? "|" : ".";
    }
    ui::Label(LocalizeFormat(LocalizeText("fishing.fight.drag", "{l1} Drag %1 {r1}"), {drag}), ui::ColorWhite, ui::Alignment::Right, true, 0.6f)
        .Draw(kX + kW, kY, 0x78);
    if (g_strike_frames > 0) {
        g_strike_frames--;
        PutText(g_strike > 0 ? LocalizeText("fishing.fight.good_strike", "Good strike!") : LocalizeText("fishing.fight.late_strike", "Late strike: it is lively!"),
                kX, kY - 30, g_strike > 0 ? ui::ColorGold : ui::ColorYellow, 0.62f, std::min(0x80, g_strike_frames * 4));
    }

    std::string hint;
    if (g_fight.running && g_fight.run_dir != 0) {
        hint = g_fight.run_dir > 0 ? LocalizeText("fishing.fight.right", "It runs right!  Steer {left}")
                                   : LocalizeText("fishing.fight.left", "It runs left!  Steer {right}");
    } else if (g_fight.running) {
        hint = LocalizeText("fishing.fight.dive", "It dives!  Ease off when the line strains");
    } else {
        hint = LocalizeText("fishing.fight.reel", "Hold {cross} to reel in");
    }
    if (g_slip) {
        hint = LocalizeText("fishing.fight.slipping", "Its magic pulls at the hook...");
    }
    PutText(hint, kX, kY + 88, g_fight.running || g_slip ? ui::ColorYellow : ui::ColorWhite, 0.66f);
}

// ---------------------------------------------------------------- v0.5: asked in town, placed spots, the console

// What the villager says when asked about their request (the dialog framework's window wraps it).
std::string QuestTalkText(int q) {
    const Data  &d = FishData();
    const Quest &r = d.quests[q];
    const std::string fish = r.fish >= 0 && r.fish < static_cast<int>(d.fish.size()) ? d.fish[r.fish].name : LocalizeText("fishing.quest.any", "any fish");
    if (QuestDone(q)) {
        return LocalizeFormat(LocalizeText("fishing.quest.talk_done", "Thank you again for the %1!"), {r.fish >= 0 ? fish : LocalizeText("fishing.quest.fish_word", "fish")});
    }
    std::string text = r.text + "\n\n" + LocalizeFormat(LocalizeText("fishing.quest.fish", "Wants:  %1"), {fish});
    if (r.min_cm > 0) {
        text += ", " + LocalizeFormat(LocalizeText("fishing.quest.size", "At least %1cm"), {std::to_string(r.min_cm)});
    }
    return text + "\n" + LocalizeFormat(LocalizeText("fishing.quest.reward", "Reward:  %1"), {PrizeText(QuestReward(r))});
}

bool g_shop_asked = false; // a Queens angler's "Fishing shop...": FishingTankView opens it once he walks again
bool g_shop_hooked = false; // editloop.cpp asks FishingTankView (single player)

// Sam and Basker, Queens' two anglers, sell tackle and boats.
void AddShopChoice(const dc::dialog::NpcContext &ctx, std::vector<dc::dialog::ChoiceItem> &out) {
    const auto keeper = [&](const Villager &v) { return v.town == TOWN_QUEENS && v.villager == ctx.npc_id && (v.name == std::string_view("Sam") || v.name == std::string_view("Basker")); };
    if (!g_shop_hooked || ctx.map_no != TOWN_QUEENS || EdCheckItem(185) < 0 || std::ranges::none_of(kVillagers, keeper)) {
        return;
    }
    dc::dialog::ChoiceItem c;
    c.id = "fishing.shop";
    c.label_key = "fishing.shop.talk";
    c.fallback_label = "Fishing shop...";
    c.color = dc::dialog::ChoiceColor::Highlight;
    c.on_select = [](dc::dialog::ISessionController &session) {
        g_shop_asked = true;
        session.Close();
    };
    out.push_back(std::move(c));
}

// A villager with a request (Quest town/villager) gets "About fishing..." in their talk menu.
void RegisterTalk() {
    dc::dialog::RegisterOptionProvider([](const dc::dialog::NpcContext &ctx, std::vector<dc::dialog::ChoiceItem> &out) {
        AddShopChoice(ctx, out);
        const Data &d = FishData();
        int         pick = -1;
        for (int q = 0; q < static_cast<int>(d.quests.size()); q++) {
            const Quest &r = d.quests[q];
            if (r.town != ctx.map_no || r.villager != ctx.npc_id || (!QuestOpen(q) && !QuestDone(q))) {
                continue;
            }
            if (pick < 0 || (QuestOpen(q) && !QuestOpen(pick))) { // the one still open first
                pick = q;
            }
        }
        if (std::getenv("KZ_FISHING_LOG") != nullptr) {
            std::fprintf(stderr, "fishing: talking to town %d villager %d, request %d\n", ctx.map_no, ctx.npc_id, pick);
        }
        if (pick < 0) {
            return;
        }
        dc::dialog::ChoiceItem c;
        c.id = "fishing.request";
        c.label_key = "fishing.quest.talk";
        c.fallback_label = "About fishing...";
        c.color = QuestOpen(pick) ? dc::dialog::ChoiceColor::Highlight : dc::dialog::ChoiceColor::White;
        c.on_select = [pick](dc::dialog::ISessionController &session) { session.PushRawMessage(QuestTalkText(pick)); };
        out.push_back(std::move(c));
    });
}

// The villager (EdVillager) standing within range of the player, or -1.
int NearVillager(float range) {
    float pos[4] = {}, at[4] = {};
    Chara->GetPosition(pos);
    for (int i = 0; i < 10; i++) {
        if (EdVillager[i].draw_enabled != 0) {
            EdVillager[i].GetPosition(at);
            if (std::hypot(pos[0] - at[0], pos[2] - at[2]) <= range) {
                return i;
            }
        }
    }
    return -1;
}

// ---------------------------------------------------------------- v0.6: the rivers, and rivers that reach a pond

// A Georama cell: its area and column, row.
struct Cell {
    int area = -1, x = 0, z = 0;
};

bool RiverKind(int extra) {
    return extra == MAP_PARTS_SUBTYPE_RIVER || extra == MAP_PARTS_SUBTYPE_BRIDGE || extra == MAP_PARTS_SUBTYPE_ON_RIVER;
}

// The water under the Georama's dug rivers and ponds: the sheet that follows the camera. Its level, and whether the
// story has filled it (a river not yet filled is a dry trench).
bool RiverWater(float &level) {
    if (pEditGround == nullptr) {
        return false;
    }
    for (const CGroundWater &surface : pEditGround->water_surfaces) {
        if (surface.water.rows > 0 && surface.parts_no < 0 && (surface.follow[0] != 0 || surface.follow[2] != 0)) {
            level = surface.offset[1];
            return surface.draw != 0 && pEditGround->suppress_water == 0;
        }
    }
    return false;
}

// The river cells joined to `from` (rivers, bridges and what stands on them), and whether they reach a pond.
bool ReachesPond(const Cell &from) {
    CEditArea *area = from.area >= 0 && from.area < 4 && pEditGround != nullptr ? pEditGround->areas[from.area] : nullptr;
    if (area == nullptr) {
        return false;
    }
    std::vector<std::uint8_t> seen(static_cast<std::size_t>(std::max(area->width * area->height, 0)), 0);
    std::vector<Cell>         todo{from};
    while (!todo.empty()) {
        const Cell c = todo.back();
        todo.pop_back();
        if (c.x < 0 || c.z < 0 || c.x >= area->width || c.z >= area->height || seen[c.x + c.z * area->width]++ != 0) {
            continue;
        }
        for (const auto [dx, dz] : std::array<std::pair<int, int>, 4>{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}}) {
            const int extra = area->GetPartsExtra(c.x + dx, c.z + dz);
            if (extra == MAP_PARTS_SUBTYPE_LAKE) {
                return true;
            }
            if (RiverKind(extra)) {
                todo.push_back({c.area, c.x + dx, c.z + dz});
            }
        }
    }
    return false;
}

// Whether any river in this town runs into a pond.
bool AnyRiverInPond() {
    if (pEditGround == nullptr) {
        return false;
    }
    for (int a = 0; a < 4; a++) {
        CEditArea *area = pEditGround->areas[a];
        for (int x = 0; area != nullptr && x < area->width; x++) {
            for (int z = 0; z < area->height; z++) {
                if (area->GetPartsExtra(x, z) == MAP_PARTS_SUBTYPE_LAKE &&
                    std::ranges::any_of(std::array<std::pair<int, int>, 4>{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}},
                                        [&](auto d) { return RiverKind(area->GetPartsExtra(x + d.first, z + d.second)); })) {
                    return true;
                }
            }
        }
    }
    return false;
}

// The river bank the player stands on: the river piece nearest him whose water he faces, as a Place (angler where he
// stands, facing it; the fish in its middle). He must stand on the bank, not in the water.
bool RiverBank(Place &place, Cell &cell) {
    float level = 0.0f;
    if (Chara == nullptr || !RiverWater(level)) {
        return false;
    }
    float pos[4] = {};
    Chara->GetPosition(pos);
    if (pos[1] < level + 8.0f) {
        return false; // in the river (swimming, with Modern Movement)
    }
    constexpr float kNear = 33.0f, kFar = 85.0f; // the trench's walls are 32 from a piece's middle
    float           best = kFar;
    for (CMapParts &part : pEditGround->parts) {
        if (part.handle < 0 || (part.subtype != MAP_PARTS_SUBTYPE_RIVER && part.subtype != MAP_PARTS_SUBTYPE_ON_RIVER) || part.area < 0 ||
            part.area >= 4 || pEditGround->areas[part.area] == nullptr) {
            continue;
        }
        float at[4];
        part.GetPosition(at);
        const float d = std::hypot(at[0] - pos[0], at[2] - pos[2]);
        if (d < kNear || d >= best) {
            continue;
        }
        best = d;
        CVector3_i_ c{};
        pEditGround->areas[part.area]->GetPos(&c, at[0], at[1], at[2]);
        cell = {part.area, c.x, c.z};
        constexpr float kSwim = 25.0f; // the fish keep to the middle of the piece
        place.town = MapNo;
        place.river = true;
        place.angler = {pos[0], pos[1], pos[2], std::atan2(at[0] - pos[0], at[2] - pos[2])};
        place.fish_area = {at[0] - kSwim, at[2] - kSwim, at[0] + kSwim, at[2] + kSwim};
        place.water = {level - pos[1], level - 17.0f - pos[1]};
    }
    return best < kFar;
}

// The town's ground (its collision triangles) under (x, z), the highest no higher than `top`; -1e9 where there is none.
float GroundUnder(float x, float z, float top) {
    static std::vector<CCPoly> polys(1200);
    CBoxVu0 box;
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
    return best;
}

// The bank of the town's own water he stands on, facing it: open water (inside p.fish_area, nothing above its level)
// 35 to 85 ahead.
bool ShoreBank(const Place &p, Place &place) {
    if (Chara == nullptr || pEditGround == nullptr || EdInteriorFlag != 0) {
        return false;
    }
    float pos[4] = {}, rot[4] = {};
    Chara->GetPosition(pos);
    Chara->GetRotation(rot);
    if (pos[1] < p.level + 8.0f || pos[1] > p.level + 60.0f) {
        return false; // in the water, or high above it
    }
    const float fx = std::sin(rot[1]), fz = std::cos(rot[1]);
    // He steps up to the water (the cast is short), but not onto the very rim, where he would slip in: the ground is
    // level before and behind him.
    float back = -20.0f;
    for (; back <= 24.0f; back += 4.0f) {
        const float bx = pos[0] - fx * back, bz = pos[2] - fz * back;
        const float y = GroundUnder(bx, bz, pos[1] + 12.0f);
        if (y > p.level + 8.0f && std::abs(GroundUnder(bx + fx * 8.0f, bz + fz * 8.0f, y + 12.0f) - y) < 2.5f &&
            std::abs(GroundUnder(bx - fx * 8.0f, bz - fz * 8.0f, y + 12.0f) - y) < 2.5f) {
            pos[0] = bx, pos[1] = y, pos[2] = bz;
            break;
        }
    }
    if (back > 24.0f) {
        return false;
    }
    for (const float out : {35.0f, 65.0f, 85.0f}) {
        if (GroundUnder(pos[0] + fx * out, pos[2] + fz * out, pos[1] + 40.0f) > p.level - 2.0f) {
            return false;
        }
    }
    constexpr float kSwim = 30.0f;
    const auto     &w = p.fish_area;
    float           x = pos[0] + fx * 44.0f, z = pos[2] + fz * 44.0f; // round where the float lands
    if (x < w[0] || x > w[2] || z < w[1] || z > w[3]) {
        return false;
    }
    x = std::max(w[0] + kSwim, std::min(x, w[2] - kSwim)); // (max and min: a data file's area may be too small for it)
    z = std::max(w[1] + kSwim, std::min(z, w[3] - kSwim));
    place = p;
    place.angler = {pos[0], pos[1], pos[2], rot[1]};
    place.fish_area = {x - kSwim, z - kSwim, x + kSwim, z + kSwim};
    place.water = {p.level - pos[1], p.level - 10.0f - pos[1]};
    return true;
}

// Where the player is about to fish (NearPlace) and where he is fishing (from the start): a river spot's own.
Place g_near_place, g_placed_place;
Cell  g_near_cell, g_placed_cell;

// The placed spot (Spot::place) the player stands at in this town, or -1; none with a villager close, whom Circle
// talks to. g_near_place is where.
int NearPlace() {
    const Data &d = FishData();
    if (Chara == nullptr || NearVillager(40.0f) >= 0) {
        return -1;
    }
    float pos[4] = {};
    Chara->GetPosition(pos);
    for (int s = 0; s < static_cast<int>(d.spots.size()); s++) {
        const Place &p = d.spots[s].place;
        if (p.town >= 0 && p.town == MapNo && !p.river && !p.shore && !d.spots[s].fish.empty() &&
            std::hypot(pos[0] - p.angler[0], pos[2] - p.angler[2]) <= p.radius) {
            g_near_place = p;
            return s;
        }
    }
    for (int s = 0; s < static_cast<int>(d.spots.size()); s++) {
        const Place &p = d.spots[s].place;
        if (p.town >= 0 && p.town == MapNo && p.river && !d.spots[s].fish.empty() && RiverBank(g_near_place, g_near_cell)) {
            g_near_place.joins = p.joins;
            return s;
        }
        if (p.town >= 0 && p.town == MapNo && p.shore && !d.spots[s].fish.empty() && ShoreBank(p, g_near_place)) {
            return s;
        }
    }
    return -1;
}

// The fish of a river that reaches a pond swim in both: a spot's list with the other's added (FishingSpotCount picks).
std::vector<Spawn> g_joined_fish;
int                g_joined_spot = -1;

void JoinFish(int spot) {
    const Data &d = FishData();
    g_joined_spot = -1;
    if (spot < 0 || spot >= static_cast<int>(d.spots.size())) {
        return;
    }
    std::vector<int> with;
    const Place     &own = d.spots[spot].place;
    if (own.river && spot == g_placed && ReachesPond(g_placed_cell)) {
        with = own.joins; // fishing the river where it reaches the pond
    } else if (!own.river && AnyRiverInPond()) {
        for (int r = 0; r < static_cast<int>(d.spots.size()); r++) {
            const Place &p = d.spots[r].place;
            if (p.river && p.town == MapNo && std::ranges::contains(p.joins, spot)) {
                with.push_back(r); // fishing the pond a river runs into
            }
        }
    }
    g_joined_fish = d.spots[spot].fish;
    for (const int w : with) {
        for (const Spawn &s : w >= 0 && w < static_cast<int>(d.spots.size()) ? d.spots[w].fish : std::vector<Spawn>{}) {
            if (std::ranges::none_of(g_joined_fish, [&](const Spawn &e) { return e.fish == s.fish; })) {
                g_joined_fish.push_back(s);
            }
        }
    }
    if (g_joined_fish.size() > d.spots[spot].fish.size()) {
        g_joined_spot = spot;
        if (std::getenv("KZ_FISHING_LOG") != nullptr) {
            std::fprintf(stderr, "fishing: spot %d's water is joined: %zu kinds of fish swim\n", spot, g_joined_fish.size());
        }
    }
}

// The fish that swim at a spot now.
const std::vector<Spawn> &SpotFish(int spot) {
    return spot == g_joined_spot ? g_joined_fish : FishData().spots[spot].fish;
}

// gedit/fishing/spot.stb with spot s's numbers written over its 91xx stand-ins (see that script).
std::vector<std::uint8_t> g_spot_script, g_spot_run;

bool FillSpot(int s, const Place &p) {
    const Data &d = FishData();
    if (s < 0 || s >= static_cast<int>(d.spots.size()) || d.spots[s].place.town < 0) {
        return false;
    }
    if (g_spot_script.empty() && !dc::data::DataReadReadFile("gedit/fishing/spot.stb", g_spot_script)) {
        std::fprintf(stderr, "fishing: no gedit/fishing/spot.stb, so no placed spots\n");
        return false;
    }
    const auto  &a = p.angler;
    const auto  &f = p.fish_area;
    g_spot_run = g_spot_script;
    bool ok = true;
    auto put = [&](auto stand_in, auto value) {
        static_assert(sizeof(stand_in) == 4 && sizeof(value) == 4);
        std::uint8_t from[4], to[4];
        std::memcpy(from, &stand_in, 4);
        std::memcpy(to, &value, 4);
        const auto at = std::search(g_spot_run.begin(), g_spot_run.end(), from, from + 4);
        ok = ok && at != g_spot_run.end();
        if (at != g_spot_run.end()) {
            std::copy(to, to + 4, at);
        }
    };
    constexpr float kMargin = 100.0f; // the water's area: the fish's and the angler's, with room around (as the towns')
    put(9101, s);
    put(9102.0f, std::min(f[0], a[0]) - kMargin);
    put(9103.0f, std::min(f[1], a[2]) - kMargin);
    put(9104.0f, std::max(f[2], a[0]) + kMargin);
    put(9105.0f, std::max(f[3], a[2]) + kMargin);
    put(9106.0f, a[1] + p.water[0]);
    put(9107.0f, a[1] + p.water[1]);
    put(9108.0f, (f[0] + f[2]) * 0.5f);
    put(9109.0f, a[1]);
    put(9110.0f, (f[1] + f[3]) * 0.5f);
    for (int i = 0; i < 4; i++) {
        put(9111.0f + static_cast<float>(i), f[i]);
        put(9115.0f + static_cast<float>(i), a[i]);
    }
    if (!ok) {
        std::fprintf(stderr, "fishing: gedit/fishing/spot.stb lacks its stand-in numbers, so no placed spots\n");
    }
    return ok;
}

// The fight with one fish (its size) on one rod, as the self-check plays it: careful (reels below 72% tension,
// steers against runs) or greedy (always reels). Out: landed and snapped of `runs`, and the careful's mean seconds.
struct SimResult {
    int   landed = 0, snapped = 0;
    float seconds = 0.0f;
};

// v0.7: a legend rallies as it tires, in stages, like a boss: true when it passed one now (stage counts them).
bool LegendStage(Fight &f, int &stage) {
    const auto &stages = FishData().stages;
    if (stage >= static_cast<int>(stages.size()) || f.stamina > stages[stage].at) {
        return false;
    }
    const Stage &st = stages[stage++];
    f.strength *= st.strength;
    f.stamina = std::min(1.0f, f.stamina + st.rally);
    f.running = false;
    f.timer = 1; // it bursts into a run at once
    return true;
}

SimResult Simulate(const FishDef &def, float size, const Rod &rod, float drag, bool greedy, int runs, std::uint32_t seed) {
    SimResult r;
    int       frames = 0;
    for (int run = 0; run < runs; run++) {
        Fight f;
        f.strength = StrengthOf(def, size);
        f.line_strength = rod.line;
        f.reel_speed = rod.reel;
        f.control = rod.control;
        f.drag = drag;
        f.rng = 0x9e3779b9u * static_cast<std::uint32_t>(run + 1) + seed;
        FightEnd end = kFighting;
        int      t = 0, stage = 0;
        for (; t < 60 * 180 && end == kFighting; t++) {
            end = FightStep(f, greedy || f.tension < 0.72f, greedy ? 0.0f : -static_cast<float>(f.run_dir));
            if (end == kFighting && def.legend) {
                LegendStage(f, stage);
            }
        }
        r.landed += end == kLanded;
        r.snapped += end == kSnapped;
        frames += t;
    }
    r.seconds = runs > 0 ? frames / static_cast<float>(runs) / 60.0f : 0.0f;
    return r;
}

// A fish by number or by the start of its name; -1 for none.
int FindFish(std::string_view word) {
    const Data &d = FishData();
    if (!word.empty() && std::isdigit(static_cast<unsigned char>(word[0]))) {
        const int id = std::atoi(std::string(word).c_str());
        return id >= 0 && id < static_cast<int>(d.fish.size()) && d.fish[id].model >= 0 ? id : -1;
    }
    auto lower = [](std::string s) {
        std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    };
    const std::string want = lower(std::string(word));
    for (int id = 0; id < static_cast<int>(d.fish.size()); id++) {
        if (d.fish[id].model >= 0 && !want.empty() && lower(d.fish[id].name).starts_with(want)) {
            return id;
        }
    }
    return -1;
}

int FindRod(std::string_view word) {
    const Data &d = FishData();
    if (!word.empty() && std::isdigit(static_cast<unsigned char>(word[0]))) {
        const int i = std::atoi(std::string(word).c_str());
        return i >= 0 && i < static_cast<int>(d.rods.size()) ? i : -1;
    }
    for (int i = 0; i < static_cast<int>(d.rods.size()); i++) {
        std::string name = d.rods[i].name;
        std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::string want(word);
        std::ranges::transform(want, want.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (!want.empty() && name.starts_with(want)) {
            return i;
        }
    }
    return -1;
}

// The console's "fish" command (Dev Tools mod); also KZ_FISHING_CMD="cmd; cmd" runs them at the first town frame.
std::string FishCommand(std::string_view args) {
    std::vector<std::string> w;
    for (std::size_t at = 0; at < args.size();) {
        const std::size_t end = std::min(args.find(' ', at), args.size());
        if (end > at) {
            w.emplace_back(args.substr(at, end - at));
        }
        at = end + 1;
    }
    const Data &d = FishData();
    const std::string cmd = w.empty() ? "help" : w[0];
    const std::string rest = w.size() > 1 ? std::string(args.substr(args.find(w[1]))) : std::string();
    auto num = [&](std::size_t i, int fallback) { return i < w.size() ? std::atoi(w[i].c_str()) : fallback; };
    std::size_t after = 2; // the word after the fish's name
    auto fish_arg = [&]() {
        if (w.size() > 1 && !w[1].empty() && std::isdigit(static_cast<unsigned char>(w[1][0]))) {
            return FindFish(w[1]); // a number is one word: the next one is the rod
        }
        for (std::size_t n = w.size(); n > 1; n--) {
            std::string name;
            for (std::size_t i = 1; i < n; i++) {
                name += (i > 1 ? " " : "") + w[i];
            }
            if (const int id = FindFish(name); id >= 0) {
                after = n;
                return id;
            }
        }
        return -1;
    };
    auto lower = [](std::string t) {
        std::ranges::transform(t, t.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return t;
    };
    if (cmd == "list") {
        std::string out;
        for (int id = 0; id < static_cast<int>(d.fish.size()); id++) {
            if (d.fish[id].model >= 0 && (rest.empty() || FindFish(rest) == id || lower(d.fish[id].name).find(lower(rest)) != std::string::npos)) {
                out += std::format("{:2} {}{}  {:.0f}-{:.0f}cm  fight {:.2f}{}\n", id, d.fish[id].name, d.fish[id].legend ? " (legend)" : "",
                                   d.fish[id].usual * 10, d.fish[id].largest * 10, d.fish[id].fight,
                                   d.fish[id].magic > 0 ? std::format("  magic {:.1f}", d.fish[id].magic) : "");
            }
        }
        return out.empty() ? "no such fish" : out;
    }
    if (cmd == "bite") {
        if (rest == "off" || rest.empty()) {
            g_force_fish = -1;
            return "fish bite: off, the spots' own fish again";
        }
        g_force_fish = FindFish(rest);
        return g_force_fish < 0 ? "fish bite: no such fish (fish list)"
                                : std::format("fish bite: every fish is a {}, on any bait, from the next time fishing starts", d.fish[g_force_fish].name);
    }
    if (cmd == "give") {
        const int id = fish_arg();
        FishCount *r = Count(id, true);
        if (id < 0 || r == nullptr) {
            return "fish give <fish> [cm] [colour]: no such fish, or no save loaded";
        }
        const int cm = std::max(1, num(after, static_cast<int>(d.fish[id].usual * 10)));
        const int colour = num(after + 1, -1);
        r->caught = static_cast<std::uint16_t>(std::min(65535, r->caught + 1));
        r->best_cm = static_cast<std::uint16_t>(std::max<int>(r->best_cm, std::min(cm, 65535)));
        if (std::uint8_t *bits = ColoursOf(id, true); bits != nullptr && colour >= 0 && colour < 8) {
            *bits = static_cast<std::uint8_t>(*bits | 1u << colour);
        }
        RodExperience(id);
        QuestCatch(id, cm, colour);
        GivePrizes();
        return std::format("fish give: a {} of {}cm in the guide (requests and prizes checked)", Title(id, colour), cm);
    }
    if (cmd == "rod") {
        const int i = FindRod(rest);
        TackleRecord *t = Tackle(true);
        if (i < 0 || t == nullptr) {
            return "fish rod <rod>: no such rod, or no save loaded";
        }
        GiveRod(t, i);
        t->rod = static_cast<std::uint8_t>(i);
        return std::format("fish rod: the {} is yours and in use", d.rods[i].name);
    }
    if (cmd == "xp") {
        std::uint16_t *xp = RodXp(RodIndex(), true);
        if (xp == nullptr) {
            return "fish xp <n>: no save loaded";
        }
        *xp = static_cast<std::uint16_t>(std::clamp(*xp + num(1, 10), 0, 65535));
        return std::format("fish xp: {} has {} experience, +{}", d.rods[RodIndex()].name, *xp, RodLevel(RodIndex()));
    }
    if (cmd == "boat") { // tests: the boats up to n (0: none)
        if (MoreRecord *m = More(true); m != nullptr) {
            m->boats_owned = static_cast<std::uint8_t>((1u << std::clamp(num(1, 1), 0, 8)) - 1u);
        }
        return std::format("fish boat: best boat {}", BoatLevel());
    }
    if (cmd == "fp") {
        SaveData->SetFishingPoint(std::max(0, num(1, 0)));
        return std::format("fish fp: {} fishing points", SaveData->GetFishingPoint());
    }
    if (cmd == "villagers") {
        if (Chara == nullptr || MapNo < 0 || MapNo > 4) {
            return "fish villagers: stand in a town";
        }
        float pos[4] = {}, at[4] = {};
        Chara->GetPosition(pos);
        std::string out;
        for (int i = 0; i < 10; i++) {
            if (EdVillager[i].draw_enabled == 0) {
                continue;
            }
            const int id = EdVillager[i].villager_id;
            const char *name = "?";
            for (const Villager &v : kVillagers) {
                if (v.town == MapNo && v.villager == id) {
                    name = v.name;
                }
            }
            EdVillager[i].GetPosition(at);
            out += std::format("{} (town {}, villager {}) at {:.0f} {:.0f}, {:.0f} away\n", name, MapNo, id, at[0], at[2],
                               std::hypot(pos[0] - at[0], pos[2] - at[2]));
        }
        return out.empty() ? "no villagers about" : out;
    }
    if (cmd == "quests") {
        std::string out;
        for (int q = 0; q < static_cast<int>(d.quests.size()); q++) {
            const Quest &r = d.quests[q];
            out += std::format("{:2} {:8} {}  {}\n", q, QuestDone(q) ? "done" : QuestOpen(q) ? "open" : "waiting", r.giver,
                               r.town >= 0 && r.town < 5 ? std::format("({} villager {})", kTownNames[r.town], r.villager) : "(not in town)");
        }
        return out.empty() ? "no requests" : out;
    }
    if (cmd == "quest") {
        const int q = num(1, -1);
        MoreRecord *m = More(true);
        if (q < 0 || q >= static_cast<int>(d.quests.size()) || q >= 32 || m == nullptr || w.size() < 3) {
            return "fish quest <n> done|open";
        }
        m->quests_done = w[2] == "done" ? m->quests_done | 1u << q : m->quests_done & ~(1u << q);
        return std::format("fish quest: {}'s request is {}", d.quests[q].giver, QuestDone(q) ? "done" : "not done");
    }
    if (cmd == "sim") {
        const int id = fish_arg();
        const int rod = w.size() > after ? FindRod(w[after]) : RodIndex();
        const float drag = w.size() > after + 1 ? static_cast<float>(std::atof(w[after + 1].c_str())) : 1.0f;
        if (id < 0 || rod < 0) {
            return "fish sim <fish> [rod] [drag]";
        }
        const FishDef &f = d.fish[id];
        std::string out = std::format("{} on the {} (drag {:.1f}), 200 fights each:\n", f.name, d.rods[rod].name, drag);
        for (const float size : {f.usual, f.largest}) {
            const SimResult careful = Simulate(f, size, d.rods[rod], drag, false, 200, static_cast<std::uint32_t>(id));
            const SimResult greedy = Simulate(f, size, d.rods[rod], drag, true, 200, static_cast<std::uint32_t>(id));
            out += std::format("  {}cm: careful lands {}% in {:.0f}s, greedy lands {}%, snaps {}%\n", static_cast<int>(size * 10),
                               careful.landed / 2, careful.seconds, greedy.landed / 2, greedy.snapped / 2);
        }
        if (f.magic > d.rods[rod].magic + 0.01f) {
            out += "  its magic is more than the rod's: it slips the hook\n";
        }
        return out;
    }
    if (cmd == "spot") {
        if (Chara == nullptr) {
            return "fish spot: stand in a town";
        }
        float pos[4] = {}, rot[4] = {};
        Chara->GetPosition(pos);
        Chara->GetRotation(rot);
        // The fish swim ahead of him: 60 to 160 out, 100 wide.
        const float fx = std::sin(rot[1]), fz = std::cos(rot[1]);
        const float cx = pos[0] + fx * 110.0f, cz = pos[2] + fz * 110.0f;
        return std::format("\"place\": {{\"town\": {}, \"angler\": [{:.0f}, {:.0f}, {:.0f}, {:.2f}], \"fish_area\": [{:.0f}, {:.0f}, {:.0f}, {:.0f}], "
                           "\"water\": [-13, -45], \"radius\": 30}}\n(in fishing.json under a spot of 5 to 15; the log has it too)",
                           MapNo, pos[0], pos[1], pos[2], rot[1], cx - 60.0f, cz - 60.0f, cx + 60.0f, cz + 60.0f);
    }
    if (cmd == "reload") {
        g_fish_reload = true;
        const Data &now = FishData();
        return std::format("fish reload: {} fish, {} spots, {} rods, {} requests", now.fish.size(), now.spots.size(), now.rods.size(),
                           now.quests.size());
    }
    return "fish list [name] | bite <fish>|off | give <fish> [cm] [colour] | rod <rod> | xp <n> | fp <n> | quests | quest <n> done|open | villagers\n"
           "     | sim <fish> [rod] [drag] | spot | boat <n> | reload";
}

// Once, the first town frame: the villagers' menus, the console's command, KZ_FISHING_CMD.
void SetUpOnce() {
    static bool done = false;
    if (done) {
        return;
    }
    done = true;
    RegisterTalk();
    if (const char *cmds = std::getenv("KZ_FISHING_CMD"); cmds != nullptr) {
        std::string all = cmds;
        for (std::size_t at = 0; at <= all.size();) {
            std::size_t end = std::min(all.find(';', at), all.size());
            std::string one = all.substr(at, end - at);
            one.erase(0, one.find_first_not_of(' '));
            if (!one.empty()) {
                std::fprintf(stderr, "fishing: fish %s\n%s\n", one.c_str(), FishCommand(one).c_str());
            }
            at = end + 1;
        }
    }
}

} // namespace

// ---------------------------------------------------------------- hooks

// The Dev Tools console's "fish" command (patches/with/Dev Tools/fishing_console.patch).
std::string FishingConsole(std::string_view args) {
    std::string out = FishCommand(args);
    while (!out.empty() && out.back() == '\n') {
        out.pop_back();
    }
    return out;
}

// fishing.cpp, FishingLoadFish: how many fish swim at this spot now (the game's count without data for the spot).
int FishingSpotCount(int spot, int count) {
    static const bool check = std::getenv("KZ_FISHING_CHECK") != nullptr;
    if (check) {
        static const bool done = (SelfCheck(), true);
        (void)done;
    }
    const Data &d = FishData();
    g_spot = spot;
    g_in_boat = false; // BoardBoat puts him in again once he stands ready
    std::ranges::fill(g_slot, -1);
    if (spot < 0 || spot >= static_cast<int>(d.spots.size()) || d.spots[spot].fish.empty()) {
        return count;
    }
    JoinFish(spot);
    const Spot &s = d.spots[spot];
    // v0.7: a boat at Queens' sea and a fishing dock built in Matataki (for its waters) each bring one more fish.
    const bool matataki = spot == 1 || spot == 2 || spot == 7 || s.place.town == 1;
    const int  more = (AtSea(spot) ? 1 : 0) + (matataki && FishingGeoramaParts(1, "fishdock") > 0 ? 1 : 0);
    if (AtSea(spot) && g_rowed_out != BoatLevel()) {
        g_rowed_out = BoatLevel();
        g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.boat.out", "You row out in the %1."), {d.boats[BoatLevel() - 1].name}));
    }
    return std::clamp(s.count + (Wet() ? s.rain_bonus : 0) + more, 1, kSlots);
}

// fishing.cpp: picks the fish for slot `slot` by the spot's odds now. Returns the kind whose model LoadFish loads.
int FishingPickFish(int spot, int slot, int kind) {
    const Data &d = FishData();
    if (slot < 0 || slot >= kSlots) {
        return kind;
    }
    g_slot[slot] = kind;
    if (g_force_fish >= 0 && g_force_fish < static_cast<int>(d.fish.size()) && d.fish[g_force_fish].model >= 0) { // "fish bite"
        g_slot[slot] = g_force_fish;
        return d.fish[g_force_fish].model;
    }
    if (spot < 0 || spot >= static_cast<int>(d.spots.size()) || d.spots[spot].fish.empty()) {
        return kind;
    }
    const std::vector<Spawn> &fish = SpotFish(spot);
    float                     total = 0.0f;
    for (const Spawn &e : fish) {
        total += Odds(e);
    }
    if (total <= 0.0f) {
        g_slot[slot] = -1;
        return -1;
    }
    // The game's rand() is the PS2's (up to 2^31 - 1), not the host's RAND_MAX: so take the low 15 bits, right on both.
    float roll = total * static_cast<float>(std::rand() % 32768) / 32768.0f;
    int   id = fish.back().fish;
    for (const Spawn &e : fish) {
        roll -= Odds(e);
        if (roll < 0.0f) {
            id = e.fish;
            break;
        }
    }
    g_slot[slot] = id;
    if (std::getenv("KZ_FISHING_LOG") != nullptr) {
        std::fprintf(stderr, "fishing: spot %d slot %d: %s (time %s, weather %d, season %d)\n", spot, slot,
                     d.fish[id].name.c_str(), kTimes[TimeNow()], FishingWeather(), FishingSeason());
    }
    return d.fish[id].model;
}

// fishing.cpp, after LoadFish: the fish's size, points and bait from the data, and its size rolled again.
void FishingSetUpFish(CFish *fish, int slot) {
    const Data &d = FishData();
    if (fish == nullptr || fish->fish_kind < 0 || slot < 0 || slot >= kSlots || g_slot[slot] < 0 ||
        g_slot[slot] >= static_cast<int>(d.fish.size())) {
        return;
    }
    const FishDef &f = d.fish[g_slot[slot]];
    fish->info.model_size = f.model_size;
    fish->info.min_size = f.usual;
    fish->info.max_size = f.largest;
    fish->info.min_fp = f.points_min;
    fish->info.max_fp = f.points_max;
    std::ranges::copy(f.bait, fish->info.food_affinity);
    if (g_force_fish >= 0) { // "fish bite": a test fish takes any bait
        std::ranges::fill(fish->info.food_affinity, 1.0f);
    }
    const Lure *lure = LureNow();
    if (lure != nullptr) {
        fish->info.min_fp = static_cast<int>(std::lround(f.points_min * lure->points));
        fish->info.max_fp = static_cast<int>(std::lround(f.points_max * lure->points));
    }
    fish->SetScale();
    // A heavier lure, a big game hook or a boat far out: the fish that take it are bigger (a minnow hook: smaller).
    float bias = (lure != nullptr ? lure->size : 0.0f) + GearSum(&Gear::size);
    if (AtSea(g_spot)) {
        bias += d.boats[BoatLevel() - 1].size;
    }
    if (bias != 0.0f) {
        fish->size += bias > 0.0f ? std::min(bias, 1.0f) * (fish->info.max_size - fish->size)
                                  : std::max(bias, -1.0f) * (fish->size - fish->info.min_size * 0.5f);
        fish->angle_model_scale = fish->size / fish->info.model_size;
        fish->model_scale = fish->size / 25.0f; // as CFish::SetScale
    }
    // Held up after the catch, a legend at full size would hide the game's message: it is shown at most this big.
    fish->angle_model_scale = std::min(fish->angle_model_scale, 1.6f);
}

// ebattle.cpp, ED_FISHING_STAND: triangle opens and closes the fish guide; true while it is open (the angler waits).
namespace {
// The tackle page's cross: buy or use a rod, put a lure on or take it off.
void TackleChoose() {
    const Data   &d = FishData();
    TackleRecord *t = Tackle(true);
    const int     rods = static_cast<int>(d.rods.size());
    if (t == nullptr) {
        return;
    }
    if (g_tackle_sel < rods) {
        const int i = g_tackle_sel;
        if (!HasRod(i)) {
            const int fp = SaveData->GetFishingPoint();
            if (d.rods[i].price < 0 || fp < d.rods[i].price || !SoldHere(d.rods[i].price)) {
                ComMenuSePlay(MENU_SOUND_REFUSE);
                return;
            }
            SaveData->SetFishingPoint(fp - d.rods[i].price);
            GiveRod(t, i);
            g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.tackle.bought", "You bought the %1!"), {d.rods[i].name}));
        }
        t->rod = static_cast<std::uint8_t>(i);
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        return;
    }
    const int i = g_tackle_sel - rods;
    if (!HasLure(i)) {
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return;
    }
    t->lure = static_cast<std::uint8_t>(LureIndex() == i ? 0 : i + 1);
    ComMenuSePlay(MENU_SOUND_CONFIRM);
}

// The tackle page's square: a rod built up far enough grows into the next of its family (it stays yours too).
void TackleGrow() {
    const Data   &d = FishData();
    TackleRecord *t = Tackle(true);
    const int     into = g_tackle_sel < static_cast<int>(d.rods.size()) ? GrowsInto(g_tackle_sel) : -1;
    if (t == nullptr || into < 0) {
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return;
    }
    GiveRod(t, into);
    t->rod = static_cast<std::uint8_t>(into);
    g_tackle_sel = into;
    g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.rod.grew", "It grew into the %1!"), {d.rods[into].name}));
    if (std::getenv("KZ_FISHING_LOG") != nullptr) {
        std::fprintf(stderr, "fishing: rod grew into %d\n", into);
    }
    ComMenuSePlay(MENU_SOUND_CONFIRM);
}

// ---------------------------------------------------------------------------------------------------- v0.8: the boat
// With a boat, fishing from Queens' pier (spot 3, in the harbour) puts Toan in a rowboat on the sea below it, drawn
// by FishingWorldDraw: gedit/fishing/fishboat.chr (tools/make_boat.py), the harbour lamp's pack with a boat for a mesh.
constexpr int   kWorldBlock = 67;       // texture block, free in town (villagers 50-63, Farmyard 64-66, Companions 68-71)
constexpr float kRowOut = 36.0f;        // how far out from where he stands on the pier (the stern clear of its edge)
constexpr float kRowReach = 160.0f;     // how far he may row from where the boat set out
constexpr float kBoatFloor = 0.8f;      // the boards he stands on, from the water (make_boat.py FLOOR_Y)

struct WorldModel {
    CDataAlloc2<1> buffer{-1};
    CCharacter     chara;
    bool           loaded = false;
};
WorldModel g_boat;
float      g_pier[4] = {}; // where he set out from (x, z) and the way out (sin, cos of his facing then)
float      g_pier_floor = 0.0f; // and the pier's height there
float      g_boat_at[4] = {};   // where the boat is (FishingBoatHold keeps him there)
int        g_world_map = -1; // the map the models were loaded for

bool LoadWorldModel(WorldModel &m, const char *path, int block = kWorldBlock) {
    m.loaded = false;
    SetDataBuffer(&m.buffer, 0x8000);
    m.chara.Initialize();
    char info[] = "info.cfg";
    if (!LoadFile2(const_cast<char *>(path), read_buffer, nullptr, 0)) {
        std::fprintf(stderr, "fishing: no %s\n", path);
        return false;
    }
    m.chara.LoadPackData2(read_buffer, info, &m.buffer, block, &m.buffer, 0);
    if (m.chara.frame == nullptr) {
        std::fprintf(stderr, "fishing: %s failed to load\n", path);
        return false;
    }
    CFrameAttr attr;
    attr.clip_enable = false;
    attr.fog_enable = true;
    m.chara.frame->SetAttr(attr, 1, 4);
    m.loaded = true;
    return true;
}

float BoatBob() {
    return 0.15f * std::sin(static_cast<float>(g_frame) * 0.05f);
}

// Each frame he stands ready to fish (FishingGuideStand): the first one, into the boat; it stays where he is after.
void RowLine(const float *from, const float *to);

void BoardBoat() {
    if (g_in_boat || MapNo != kHarbour || !AtSea(g_spot) || Chara == nullptr) {
        return;
    }
    g_in_boat = true;
    float at[4] = {}, rot[4] = {};
    Chara->GetPosition(at);
    Chara->GetRotation(rot);
    g_pier[0] = at[0], g_pier[1] = at[2], g_pier[2] = std::sin(rot[1]), g_pier[3] = std::cos(rot[1]);
    g_pier_floor = at[1];
    const float to[4] = {at[0] + std::sin(rot[1]) * kRowOut, FishingGetWaterLevel() + kBoatFloor, at[2] + std::cos(rot[1]) * kRowOut, 1.0f};
    std::copy(to, to + 4, g_boat_at);
    // A cast lands 58 ahead; outside the spot's own water it is reeled straight back in, so he faces where it stays.
    const auto lands = [&](float yaw) {
        const float x = to[0] + std::sin(yaw) * 58.0f, z = to[2] + std::cos(yaw) * 58.0f;
        return x > fishing_rect.min[0] + 8.0f && x < fishing_rect.max[0] - 8.0f && z > fishing_rect.min[2] + 8.0f && z < fishing_rect.max[2] - 8.0f;
    };
    for (float turn = 0.0f; turn < 3.2f; turn += 0.1f) {
        if (lands(rot[1] + turn) || lands(rot[1] - turn)) {
            Chara->SetRotation(rot[0], rot[1] + (lands(rot[1] + turn) ? turn : -turn), rot[2]);
            break;
        }
    }
    Chara->SetPosition(const_cast<float *>(to));
    RowLine(at, to); // the line from the rod where he is now
    if (std::getenv("KZ_FISHING_LOG") != nullptr) {
        std::fprintf(stderr, "fishing: into the boat at %.0f %.1f %.0f (fishing box x %.0f..%.0f z %.0f..%.0f)\n", to[0], to[1], to[2],
                     fishing_rect.min[0], fishing_rect.max[0], fishing_rect.min[2], fishing_rect.max[2]);
    }
}

// Between casts in the boat the left stick rows it: left/right turn it, up/down row on or back. It stays on the
// spot's own water (the game's fishing box, where its fish swim), well clear of the pier it set out from.
void RowLine(const float *from, const float *to) {
    if (CFrame *rod = Chara->frame != nullptr ? Chara->frame->SearchFrame("sao") : nullptr; rod != nullptr) {
        alignas(16) sceVu0FVECTOR origin = {0.0f, 0.0f, 0.0f, 1.0f};
        alignas(16) sceVu0FVECTOR line{};
        rod->GetWorldPosition(line, origin);
        for (int i = 0; i < 3; i++) {
            line[i] += to[i] - from[i];
        }
        FishLineInit(line);
    }
}

void RowBoat() {
    if (!g_in_boat || Chara == nullptr) {
        return;
    }
    const float lx = GamePad.GetLXf(), ly = GamePad.GetLYf();
    if (std::abs(lx) < 0.2f && std::abs(ly) < 0.2f) {
        return;
    }
    float at[4] = {}, rot[4] = {};
    Chara->GetPosition(at);
    Chara->GetRotation(rot);
    rot[1] -= (std::abs(lx) < 0.2f ? 0.0f : lx) * 0.03f;
    const float pull = std::abs(ly) < 0.2f ? 0.0f : -ly * 0.9f; // up rows forward
    float       to[4] = {at[0] + std::sin(rot[1]) * pull, at[1], at[2] + std::cos(rot[1]) * pull, 1.0f};
    constexpr float kEdge = 30.0f;
    to[0] = std::clamp(to[0], std::min(fishing_rect.min[0] + kEdge, at[0]), std::max(fishing_rect.max[0] - kEdge, at[0]));
    to[2] = std::clamp(to[2], std::min(fishing_rect.min[2] + kEdge, at[2]), std::max(fishing_rect.max[2] - kEdge, at[2]));
    const float out = (to[0] - g_pier[0]) * g_pier[2] + (to[2] - g_pier[1]) * g_pier[3]; // how far out from the pier
    const float from_start = std::hypot(to[0] - g_pier[0] - g_pier[2] * kRowOut, to[2] - g_pier[1] - g_pier[3] * kRowOut);
    // shortcut: a box and a reach, not the harbour's shore; the real shore if a ship or rock turns out to be in reach
    if ((out < kRowOut * 0.8f && out < (at[0] - g_pier[0]) * g_pier[2] + (at[2] - g_pier[1]) * g_pier[3]) ||
        (from_start > kRowReach && from_start > std::hypot(at[0] - g_pier[0] - g_pier[2] * kRowOut, at[2] - g_pier[1] - g_pier[3] * kRowOut))) {
        to[0] = at[0], to[2] = at[2]; // no nearer the pier than he set out
    }
    Chara->SetRotation(rot[0], rot[1], rot[2]);
    Chara->SetPosition(to);
    std::copy(to, to + 4, g_boat_at);
    RowLine(at, to);
    if (g_frame % 40 == 0 && pull != 0.0f) {
        SndSePlay(SE_WATER_SPLASH, -1, 0); // the oars
    }
}

// ----------------------------------------------------------------------------------------------- v0.8: the aquarium
// Queens' Aquarium (Georama Plus' part on plot 24, Fishing Overhaul's fishing_georama.patch) shows the biggest of
// your own kept fish: their models (chara/fNNa.chr) swimming before and behind its water, two lanes deep.
constexpr int kAquariumPlot = 24; // in Queens (Georama Plus tools/make_props.py PROPS_QUEENS)
constexpr int kTankShown = 4;    // texture blocks 64-67: free in Queens (Farmyard is Norune's, the boat the harbour's)
constexpr int kTankBlock = 64;
constexpr std::array<float, 18> kModelSize = {17.0f, 19.5f, 25.5f, 35.4f, 28.0f, 21.0f, 20.0f, 20.0f, 1.0f, // fish.cpp
                                               21.0f, 20.0f, 20.0f, 15.0f, 21.0f, 21.0f, 20.0f, 20.0f, 21.0f}; // fish_info
struct ShownFish {
    WorldModel m;
    int        model = -1; // the game's fish model loaded (-1: none)
};
std::array<ShownFish, kTankShown> g_tank_fish;

constexpr int kShedPlot = 26; // Queens' Tackle Shed there: the shop

// A Georama Plus part in this town (Queens), if one is placed.
const CMapParts *QueensPart(int plot) {
    if (MapNo != TOWN_QUEENS || EdInteriorFlag != 0 || pEditGround == nullptr) {
        return nullptr;
    }
    for (const CMapParts &p : pEditGround->parts) {
        if (p.handle >= 0 && p.parts_no == plot) {
            return &p;
        }
    }
    return nullptr;
}

// He stands by the Tackle Shed (its door is 5 out from its middle).
bool NearShed() {
    static const bool test = std::getenv("KZ_FISHING_SHED_TEST") != nullptr; // tests: one wherever he stands
    if (test) {
        return true;
    }
    const CMapParts *part = Chara != nullptr ? QueensPart(kShedPlot) : nullptr;
    if (part == nullptr) {
        return false;
    }
    float at[4] = {}, me[4] = {};
    const_cast<CMapParts *>(part)->GetPosition(at);
    Chara->GetPosition(me);
    return std::hypot(me[0] - at[0], me[2] - at[2]) < 30.0f && std::abs(me[1] - at[1]) < 20.0f;
}

// He stands by a placed Aquarium (within reach of its middle; the tank is 17 wide).
bool g_tank_view = false;   // the guide's aquarium page is open from the tank, in town (FishingTankView)
bool g_tank_hooked = false; // editloop.cpp asks FishingTankView (single player): the tank's hint shows

bool NearTank() {
    if (const char *test = std::getenv("KZ_FISHING_TANK_TEST"); test != nullptr && *test == '1' && Chara != nullptr) {
        return MapNo == TOWN_QUEENS; // (tests: a tank where he stands)
    }
    const CMapParts *part = Chara != nullptr ? QueensPart(kAquariumPlot) : nullptr;
    if (part == nullptr) {
        return false;
    }
    float at[4] = {}, me[4] = {};
    const_cast<CMapParts *>(part)->GetPosition(at);
    Chara->GetPosition(me);
    return std::hypot(me[0] - at[0], me[2] - at[2]) < 26.0f && std::abs(me[1] - at[1]) < 20.0f;
}

void DrawAquarium() {
    static const char *tank_test = std::getenv("KZ_FISHING_TANK_TEST"); // tests: four fish in a tank where he stands
    const bool         test = tank_test != nullptr && *tank_test == '1' && Chara != nullptr;
    const CMapParts   *part = test ? nullptr : QueensPart(kAquariumPlot);
    const ExtraRecord *x = part != nullptr ? Extra(false) : nullptr;
    if (x == nullptr && !test) {
        return;
    }
    static std::array<KeptFish, 4> samples{};
    std::vector<const KeptFish *> kept;
    for (int i = 0; test && i < 4; i++) {
        samples[i] = KeptFish{};
        samples[i].kind = static_cast<std::uint8_t>(i * 3 + 2);
        samples[i].cm = static_cast<std::uint16_t>(40 + 30 * i);
    }
    for (const KeptFish &k : test ? std::span<const KeptFish>(samples) : std::span<const KeptFish>(x->tank)) {
        const FishDef *f = k.kind != 0 ? Def(k.kind - 1) : nullptr;
        if (f != nullptr && f->model >= 0 && f->model < static_cast<int>(kModelSize.size())) {
            kept.push_back(&k);
        }
    }
    std::ranges::stable_sort(kept, [](const KeptFish *a, const KeptFish *b) { return a->cm > b->cm; });
    float at[4] = {};
    if (test) {
        Chara->GetPosition(at);
        at[1] -= 7.0f; // the tank's water starts 7 up from its feet
        at[2] += 20.0f;
    } else {
        const_cast<CMapParts *>(part)->GetPosition(at);
    }
    const int   quarter = part != nullptr ? part->rot_y : 0;
    const float turn = static_cast<float>(quarter) * 1.5707964f, c = std::cos(turn), sn = std::sin(turn);
    for (int i = 0; i < kTankShown && i < static_cast<int>(kept.size()); i++) {
        ShownFish      &t = g_tank_fish[i];
        const KeptFish &k = *kept[i];
        const int       model = Def(k.kind - 1)->model;
        if (t.model != model || !t.m.loaded) {
            t.model = model;
            if (!LoadWorldModel(t.m, GetFishFileName(model), kTankBlock + i)) {
                continue;
            }
        }
        // a lane each: before the water (z +1.6) or behind it, at its own height, back and forth along the tank
        const float speed = 0.006f + 0.002f * static_cast<float>(i), phase = 1.7f * static_cast<float>(i);
        const float u = static_cast<float>(g_frame) * speed + phase;
        const float length = std::clamp(2.6f + k.cm / 45.0f, 2.6f, 5.4f);
        const float lx = (6.6f - length / 2) * std::sin(u), ly = 8.8f + 1.6f * static_cast<float>(i % 3) + 0.3f * std::sin(u * 2.3f);
        const float lz = i % 2 == 0 ? 1.6f : -1.6f;
        t.m.chara.SetPosition(at[0] + lx * c + lz * sn, at[1] + ly, at[2] - lx * sn + lz * c);
        t.m.chara.SetRotation(0.0f, turn + (std::cos(u) >= 0.0f ? 1.5707964f : -1.5707964f), 0.0f);
        const float scale = length / kModelSize[model];
        t.m.chara.SetScale(scale, scale, scale);
        t.m.chara.Step();
        TexManager.ReloadTexture(Vif1Packet, kTankBlock + i);
        t.m.chara.Draw();
    }
}
} // namespace

// editloop.cpp, the town's 3D pass with the characters: the boat he fishes from (its model ends at the water line, as
// the sea is drawn already), the fish in the aquarium.
void FishingWorldDraw() {
    if (MapNo != g_world_map) {
        g_world_map = MapNo;
        g_boat.loaded = false;
        for (ShownFish &t : g_tank_fish) {
            t.m.loaded = false;
            t.model = -1;
        }
    }
    DrawAquarium();
    static const char *boat_test = std::getenv("KZ_FISHING_BOAT_TEST"); // tests: the boat under him wherever he walks
    if (((g_in_boat && EdMoveCharaInfo.fishing != 0) || (boat_test != nullptr && *boat_test == '1')) && Chara != nullptr) {
        if (!g_boat.loaded && !LoadWorldModel(g_boat, "gedit/fishing/fishboat.chr")) {
            return;
        }
        float at[4] = {}, rot[4] = {};
        Chara->GetPosition(at);
        Chara->GetRotation(rot);
        const float bob = BoatBob();
        const float water = g_in_boat ? FishingGetWaterLevel() : at[1] - kBoatFloor; // (the test: at his feet)
        g_boat.chara.SetPosition(at[0], water + bob, at[2]);
        g_boat.chara.SetRotation(0.0f, rot[1], 0.0f);
        TexManager.ReloadTexture(Vif1Packet, kWorldBlock);
        g_boat.chara.Draw();
    }
}

// ebattle.cpp, EdMoveChara: in the boat the left stick rows (RowBoat), it does not walk him.
bool FishingInBoat() {
    return g_in_boat && EdMoveCharaInfo.fishing != 0;
}

// ebattle.cpp, EdMoveChara, each frame once the town has moved him: the town knows no boat, only the sea bed under it, so
// its fall is undone and he stands on the boards, riding the swell with them. The camera follows `next` and leads by
// `move`, so the town's push (the edge of the fishing box) goes too: it left him out of the picture with his catch.
void FishingBoatHold(CMainChara *chara, float *next, float *move) {
    if (!FishingInBoat()) {
        return;
    }
    next[0] = g_boat_at[0], next[1] = FishingGetWaterLevel() + kBoatFloor + BoatBob(), next[2] = g_boat_at[2];
    std::fill_n(move, 3, 0.0f);
    chara->SetPosition(next);
    chara->SetVelocity(CVector3_f_(0.0f, 0.0f, 0.0f));
    chara->move_info.landed = 1;
}

// editloop3.cpp, EXIT_FISHING (the screen is black): back on the pier he set out from, not left out at sea.
void FishingLeaveBoat() {
    if (!g_in_boat) {
        return;
    }
    g_in_boat = false;
    if (Chara != nullptr) {
        Chara->SetPosition(g_pier[0], g_pier_floor, g_pier[1]);
        Chara->SetRotation(0.0f, std::atan2(g_pier[2], g_pier[3]), 0.0f);
    }
}

// --------------------------------------------------------------------- v0.8: fishing a dungeon floor's water
// Circle by a floor's water with the Fishing Rod and no monster near: the floor holds still, as the pause holds it,
// while Toan fishes it with the towns' fight (Cross strikes and reels, L1/R1 the drag). dun/movechara.cpp runs it
// as its own task (kTaskFishing); dun/gameloop.cpp draws it. Single player: co-op leaves the hooks out.
namespace {
constexpr int kTaskFishing = 0x2BC; // a gameTask of the mod's own (the game's run to 0x226)
// The water of each dungeon has a town spot's fish: Divine Beast Cave the Norune river's, Wise Owl Forest Matataki's
// stream, the Shipwreck Queens' canal, Sun and Moon Temple the oasis, Moon Sea the Moon Channel, Gallery of Time
// the Norune pond, Demon Shaft Matataki's deep pool. shortcut: fixed here, move to fishing.json if modders want it.
constexpr std::array<int, 7> kDungeonSpot = {6, 7, 8, 9, 10, 5, 2};
constexpr float kWaterReach = 45.0f;   // from the edge of a floor's water
constexpr float kCastOut = 28.0f;     // the float lands this far on past the water's edge
constexpr int   kDiveFishBlock = 50;  // texture block of the hooked fish's model (free in a dungeon: Companions' list)
constexpr float kQuietReach = 220.0f;  // no monster nearer than this

enum class Dive { kOff, kCast, kWait, kBite, kFight, kDone };
Dive        g_dive = Dive::kOff;
int         g_dive_frames = 0;
int         g_dive_wait = 0;
float       g_dive_size = 0.0f; // the hooked fish's size (cm / 10)
std::string g_dive_text;
int         g_dive_can = 0;   // DungeonCanFish, looked at every eighth frame for the hint
int         g_dive_look = 0;
// What is seen (v0.8.1): where the float lands, the water's edge he casts from, where the hooked fish swims.
float       g_dive_target[4] = {};
float       g_dive_bank[4] = {};
float       g_dive_fish_at[4] = {};
float       g_dive_water = 0.0f;
float       g_dive_yaw = 0.0f;
float       g_dive_side = 0.0f; // the fish's run across, smoothed
int         g_dive_run = 0;     // its last run direction (a new run splashes)
bool        g_dive_landed = false;
int         g_dive_weapon = 1;  // BtActStatus.weapon_visible before (the sword is put away to fish)
WorldModel  g_dive_fish;        // the hooked fish, held up once landed
struct Ring {
    float c[4];
    float r;
    int   life;
};
std::array<Ring, 8> g_rings{};

void AddRing(const float *at, float radius = 1.5f) {
    for (Ring &g : g_rings) {
        if (g.life <= 0) {
            g = {{at[0], g_dive_water + 0.15f, at[2], 1.0f}, radius, 40};
            return;
        }
    }
}

void Splash(const float *at) {
    float s[4] = {at[0], g_dive_water, at[2], 1.0f};
    Water_Splash.SetPosition(s);
    Water_Splash.SetMotion(0, 6);
    Water_Splash_actFlag = 1;
    SndSePlay(SE_WATER_SPLASH, -1, 0);
    AddRing(s, 3.0f);
}

// The rod in his hands: its butt and its tip (bent towards the fish by the line's tension).
void RodPoints(float *hand, float *tip) {
    const float *at = CharaFrame->position;
    const float  fx = std::sin(g_dive_yaw), fz = std::cos(g_dive_yaw); // forward; right is (fz, -fx)
    const float  bend = g_dive == Dive::kFight ? std::clamp(g_fight.tension, 0.0f, 1.0f) : g_dive == Dive::kBite ? 0.3f : 0.0f;
    const float  across = g_dive == Dive::kFight ? g_dive_side * 0.25f * bend : 0.0f;
    hand[0] = at[0] + fx * 3.0f + fz * 2.0f;
    hand[1] = at[1] + 8.5f;
    hand[2] = at[2] + fz * 3.0f - fx * 2.0f;
    hand[3] = 1.0f;
    tip[0] = hand[0] + fx * (15.0f - 3.0f * bend) + fz * across;
    tip[1] = hand[1] + 11.0f - 6.0f * bend;
    tip[2] = hand[2] + fz * (15.0f - 3.0f * bend) - fx * across;
    tip[3] = 1.0f;
}

// The floor's water nearest to him, within reach: where its edge is nearest (bank) and where a cast lands (target).
bool DungeonWaterAt(const float *at, float *bank, float *target, float *level) {
    if (NowDngMap == nullptr) {
        return false;
    }
    if (static const void *logged = nullptr; std::getenv("KZ_FISHING_LOG") != nullptr && logged != NowDngMap->cells) {
        logged = NowDngMap->cells;
        int water = 0;
        for (const MAP_CELL &cell : NowDngMap->cells) {
            water += cell.parts_no >= 0 && cell.parts_no < 72 && NowDngMap->parts[cell.parts_no].water.used != 0;
        }
        std::fprintf(stderr, "fishing: dungeon %d floor: %d cells with water\n", selectMapNo, water);
    }
    float best = kWaterReach;
    bool  found = false;
    float x0 = 0, x1 = 0, z0 = 0, z1 = 0;
    for (int row = 0; row < 20; row++) {
        for (int col = 0; col < 20; col++) {
            const MAP_CELL &cell = NowDngMap->cells[col + row * 20];
            if (cell.parts_no < 0 || cell.parts_no >= 72 || NowDngMap->parts[cell.parts_no].water.used == 0) {
                continue;
            }
            const PARTS_WATER &w = NowDngMap->parts[cell.parts_no].water; // its corners: 0 near-left .. 3 far-right
            if (std::abs(at[1] - w.vertex[0][1]) >= 60.0f) {
                continue;
            }
            const float ax = 160.0f * static_cast<float>(col) + std::min(w.vertex[0][0], w.vertex[3][0]);
            const float bx = 160.0f * static_cast<float>(col) + std::max(w.vertex[0][0], w.vertex[3][0]);
            const float az = 160.0f * static_cast<float>(row) + std::min(w.vertex[0][2], w.vertex[3][2]);
            const float bz = 160.0f * static_cast<float>(row) + std::max(w.vertex[0][2], w.vertex[3][2]);
            const float nx = std::clamp(at[0], ax, bx), nz = std::clamp(at[2], az, bz);
            const float d = std::hypot(at[0] - nx, at[2] - nz);
            if (d <= best) {
                best = d;
                found = true;
                x0 = ax, x1 = bx, z0 = az, z1 = bz;
                bank[0] = nx, bank[1] = w.vertex[0][1], bank[2] = nz, bank[3] = 1.0f;
                *level = w.vertex[0][1];
            }
        }
    }
    if (!found) {
        return false;
    }
    float dx = bank[0] - at[0], dz = bank[2] - at[2];
    if (const float len = std::hypot(dx, dz); len > 1.0f) {
        dx /= len, dz /= len;
    } else { // standing in it: on the way he faces
        sceVu0FVECTOR rot;
        CharaFrame->GetRotation(rot);
        dx = std::sin(rot[1]), dz = std::cos(rot[1]);
    }
    const auto inside = [](float v, float lo, float hi) { return hi - lo < 8.0f ? (lo + hi) / 2 : std::clamp(v, lo + 4.0f, hi - 4.0f); };
    target[0] = inside(bank[0] + dx * kCastOut, x0, x1);
    target[1] = *level;
    target[2] = inside(bank[2] + dz * kCastOut, z0, z1);
    target[3] = 1.0f;
    return true;
}

bool MonsterNear(const float *at) {
    CMonstorUnit *unit = NowMonstorUnit;
    if (unit == nullptr) {
        return false;
    }
    for (int i = 0; i < 16; i++) {
        if (unit->monster[i].state != 2 || unit->monster[i].hp <= 0) {
            continue;
        }
        sceVu0FVECTOR m;
        unit->chara[i][0].GetPosition(m);
        if ((m[0] - at[0]) * (m[0] - at[0]) + (m[2] - at[2]) * (m[2] - at[2]) < kQuietReach * kQuietReach) {
            return true;
        }
    }
    return false;
}

// Fishing can start here now: 1 yes, 0 no water here, -1 water but a monster too near.
int DungeonCanFish() {
    if (gameTask != GAME_TASK_PLAY || CharaFrame == nullptr || selectMapNo < 0 || selectMapNo >= static_cast<int>(kDungeonSpot.size()) ||
        EdCheckItem(185) < 0) {
        return 0;
    }
    static const char *dive_test = std::getenv("KZ_FISHING_DIVE_TEST"); // tests: any floor counts as water, a short wait
    if (!DungeonWaterAt(CharaFrame->position, g_dive_bank, g_dive_target, &g_dive_water)) {
        if (dive_test == nullptr || *dive_test != '1') {
            return 0;
        }
        sceVu0FVECTOR rot; // (test) pretend water off to his right, a little below his feet (he turns to it)
        CharaFrame->GetRotation(rot);
        rot[1] += 1.5707964f;
        const float *at = CharaFrame->position;
        g_dive_water = at[1] - 3.0f;
        for (int i = 0; i < 2; i++) {
            float *p = i == 0 ? g_dive_bank : g_dive_target;
            const float out = i == 0 ? 10.0f : 10.0f + kCastOut;
            p[0] = at[0] + std::sin(rot[1]) * out, p[1] = g_dive_water, p[2] = at[2] + std::cos(rot[1]) * out, p[3] = 1.0f;
        }
    }
    return MonsterNear(CharaFrame->position) ? -1 : 1;
}

void DiveEnd(const std::string &text) {
    g_dive = Dive::kDone;
    g_dive_frames = 0;
    g_dive_text = text;
    g_fighting = false;
}

// The fish that bites: by the spot's odds now (as FishingPickFish), and its size.
int DiveFish() {
    const Data               &d = FishData();
    const std::vector<Spawn> &fish = SpotFish(g_spot);
    float                     total = 0.0f;
    for (const Spawn &e : fish) {
        total += Odds(e);
    }
    if (total <= 0.0f) {
        return -1;
    }
    float roll = total * static_cast<float>(std::rand() % 32768) / 32768.0f;
    int   id = fish.back().fish;
    for (const Spawn &e : fish) {
        roll -= Odds(e);
        if (roll < 0.0f) {
            id = e.fish;
            break;
        }
    }
    const FishDef &f = d.fish[id];
    const float    r = static_cast<float>(std::rand() % 1000) / 1000.0f;
    const float    bias = std::clamp(GearSum(&Gear::size), -1.0f, 1.0f);
    g_dive_size = f.usual + (f.largest - f.usual) * std::clamp(r * r + bias * 0.3f, 0.0f, 1.0f);
    return id;
}

void DiveFightStart(int id) {
    const Data &d = FishData();
    const auto  rod = RodNow();
    g_fight_id = id;
    g_fight = Fight{};
    g_fight.rng = static_cast<std::uint32_t>(std::rand()) | 1u;
    g_fight.line_strength = rod.line;
    g_fight.reel_speed = rod.reel;
    g_fight.control = rod.control;
    const int temper = static_cast<int>(FightRand(g_fight) * 16.0f) & 15;
    g_traits = temper | (g_dive_size > d.fish[id].usual + (d.fish[id].largest - d.fish[id].usual) * 0.75f ? 2 : 1) << 4;
    g_fight.temper = static_cast<float>(temper) / 15.0f;
    g_fight.strength = StrengthOf(d.fish[id], g_dive_size) * (0.9f + 0.2f * g_fight.temper);
    g_fight.escape = 1.0f + GearSum(&Gear::hold);
    g_stage = 0;
    g_stage_frames = 0;
    g_catch_odd = -1;
    g_catch_colour = RollColour();
    g_catch_colour = g_catch_colour < static_cast<int>(d.mutations.size()) ? g_catch_colour : -1;
    g_slip = d.fish[id].magic > rod.magic + 0.01f + (FishingPet() == 6 ? 0.2f : 0.0f);
    g_fighting = true;
    std::copy_n(g_dive_target, 4, g_dive_fish_at);
    Splash(g_dive_target); // it takes the float under
    if (const int model = d.fish[id].model; model >= 0 && model < static_cast<int>(kModelSize.size())) {
        LoadWorldModel(g_dive_fish, GetFishFileName(model), kDiveFishBlock);
    } else {
        g_dive_fish.loaded = false;
    }
}

// Landed: into the guide's record, its points, and what a catch in town gives (rod, requests, prizes, ranks).
void DiveLanded() {
    const Data    &d = FishData();
    g_dive_landed = true;
    Splash(g_dive_bank);
    const int      id = g_fight_id;
    const FishDef &f = d.fish[id];
    const int      cm = static_cast<int>(g_dive_size * 10.0f);
    if (FishCount *r = Count(id, true); r != nullptr) {
        r->caught = static_cast<std::uint16_t>(std::min(65535, r->caught + 1));
        r->best_cm = static_cast<std::uint16_t>(std::max<int>(r->best_cm, cm));
    }
    if (std::uint8_t *bits = ColoursOf(id, true); bits != nullptr && g_catch_colour >= 0 && g_catch_colour < 8) {
        *bits = static_cast<std::uint8_t>(*bits | 1u << g_catch_colour);
    }
    const float t = std::clamp((g_dive_size - f.usual) / std::max(0.1f, f.largest - f.usual), 0.0f, 1.0f);
    float       points = static_cast<float>(f.points_min) + static_cast<float>(f.points_max - f.points_min) * t;
    if (g_catch_colour >= 0) {
        points *= d.mutations[g_catch_colour].points;
    }
    SaveData->SetFishingPoint(SaveData->GetFishingPoint() + static_cast<int>(points));
    RodExperience(id);
    QuestCatch(id, cm, g_catch_colour);
    GivePrizes();
    GiveRanks();
    DiveEnd(LocalizeFormat(LocalizeText("fishing.dungeon.landed", "Landed a %1, %2 cm! +%3 FP"),
                           {Title(id, g_catch_colour), std::to_string(cm), std::to_string(static_cast<int>(points))}));
    if (std::getenv("KZ_FISHING_LOG") != nullptr) {
        std::fprintf(stderr, "fishing: dungeon %d landed %s (%d cm)\n", selectMapNo, f.name.c_str(), cm);
    }
}
} // namespace

// dun/movechara.cpp, playing (GAME_TASK_PLAY): Circle by a floor's water starts fishing it. True when it did.
bool DungeonFishingStart() {
    if (GamePad.Down(PAD_CIRCLE) == 0) {
        return false;
    }
    const int can = DungeonCanFish();
    if (can == 0) {
        return false;
    }
    if (can < 0) {
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return false;
    }
    g_spot = kDungeonSpot[selectMapNo];
    driveStepHold = 1;
    CMonUnitHold = 1;
    CEffectHold = 1;
    gameTask = kTaskFishing;
    g_dive = Dive::kCast;
    g_dive_frames = 0;
    g_dive_landed = false;
    g_dive_side = 0.0f;
    g_dive_run = 0;
    g_dive_yaw = std::atan2(g_dive_target[0] - CharaFrame->position[0], g_dive_target[2] - CharaFrame->position[2]);
    CharaFrame->SetRotation(0.0f, g_dive_yaw, 0.0f);
    g_dive_weapon = BtActStatus.weapon_visible;
    BtActStatus.weapon_visible = 0;
    g_dive_wait = std::getenv("KZ_FISHING_DIVE_TEST") != nullptr ? 60 : 120 + std::rand() % 360;
    if (std::getenv("KZ_FISHING_LOG") != nullptr) {
        std::fprintf(stderr, "fishing: dungeon %d: fishing (spot %d)\n", selectMapNo, g_spot);
    }
    ComMenuSePlay(MENU_SOUND_CONFIRM);
    return true;
}

// dun/movechara.cpp, its task each frame while fishing.
void DungeonFishingStep() {
    const Data &d = FishData();
    g_dive_frames++;
    switch (g_dive) {
        case Dive::kCast:
            if (g_dive_frames == 30) { // the float lands
                AddRing(g_dive_target, 1.0f);
            }
            if (g_dive_frames > 40) {
                g_dive = Dive::kWait;
                g_dive_frames = 0;
            }
            break;
        case Dive::kWait:
            if (g_dive_frames % 70 == 0) {
                AddRing(g_dive_target, 1.0f);
            }
            if (GamePad.Down(PAD_CIRCLE | PAD_TRIANGLE) != 0) {
                DiveEnd(LocalizeText("fishing.dungeon.reeled", "You reel in your line."));
            } else if (g_dive_frames >= g_dive_wait) {
                g_fight_id = DiveFish();
                if (g_fight_id < 0) {
                    DiveEnd(LocalizeText("fishing.dungeon.none", "Nothing seems to live in this water."));
                    break;
                }
                g_dive = Dive::kBite;
                g_dive_frames = 0;
                GamePad.SetVibration(1, 120, 12);
            }
            break;
        case Dive::kBite: {
            const int window = 12 + static_cast<int>(std::lround(RodNow().sensitivity * 30.0f)) + 24; // the towns' grace too
            if (g_dive_frames % 8 == 1) {
                AddRing(g_dive_target, 1.0f);
            }
            if (GamePad.Down(PAD_CROSS) != 0) {
                DiveFightStart(g_fight_id);
                g_dive = Dive::kFight;
                g_dive_frames = 0;
            } else if (g_dive_frames > window) {
                DiveEnd(LocalizeText("fishing.dungeon.missed", "It stole the bait and got away."));
            }
            break;
        }
        case Dive::kFight: {
            if (GamePad.Down(PAD_L1 | PAD_R1) != 0) {
                g_drag = std::clamp(g_drag + (GamePad.Down(PAD_R1) != 0 ? 1 : -1), 0, static_cast<int>(kDrags.size()) - 1);
                ComMenuSePlay(MENU_SOUND_CURSOR);
            }
            g_fight.drag = kDrags[g_drag];
            static const char *autopilot = std::getenv("KZ_FISHING_AUTOPILOT"); // tests: the careful angler plays it
            const bool          careful = autopilot != nullptr && autopilot[0] == 'c';
            FightEnd            end = FightStep(g_fight, careful ? g_fight.tension < 0.72f : GamePad.On(PAD_CROSS) != 0,
                                                careful ? -static_cast<float>(g_fight.run_dir) : GamePad.GetLXf());
            if (end == kFighting && d.fish[g_fight_id].legend && LegendStage(g_fight, g_stage)) {
                g_stage_frames = 150;
                GamePad.SetVibration(1, 160, 30);
            }
            { // where it swims: out at the float while the line is all out, to the bank as it comes in; across on its runs
                const float out = std::clamp(g_fight.line, 0.0f, 1.3f);
                g_dive_side += (static_cast<float>(g_fight.run_dir) * 10.0f * std::min(out, 1.0f) - g_dive_side) * 0.05f;
                const float rx = std::cos(g_dive_yaw), rz = -std::sin(g_dive_yaw);
                for (int i : {0, 2}) {
                    g_dive_fish_at[i] = g_dive_bank[i] + (g_dive_target[i] - g_dive_bank[i]) * out + (i == 0 ? rx : rz) * g_dive_side;
                }
                g_dive_fish_at[1] = g_dive_water - 2.0f;
                if (g_fight.run_dir != 0 && g_fight.run_dir != g_dive_run) {
                    Splash(g_dive_fish_at);
                }
                g_dive_run = g_fight.run_dir;
                if (g_dive_frames % 14 == 0) {
                    AddRing(g_dive_fish_at, 1.2f);
                }
            }
            if (g_slip && end == kFighting && g_dive_frames > 100) {
                end = kSlipped;
            }
            if (end != kFighting && std::getenv("KZ_FISHING_LOG") != nullptr) {
                std::fprintf(stderr, "fishing: dungeon fight ends: %d\n", static_cast<int>(end));
            }
            if (end == kLanded) {
                DiveLanded();
            } else if (end != kFighting) {
                DiveEnd(end == kSnapped ? LocalizeText("fishing.dungeon.snapped", "The line snapped!")
                        : end == kSlipped ? LocalizeText("fishing.dungeon.slipped", "It slipped the hook: your rod's magic is too weak.")
                                          : LocalizeText("fishing.dungeon.away", "It got away."));
            }
            break;
        }
        case Dive::kDone:
            if (g_dive_frames > 150 || (g_dive_frames > 20 && GamePad.Down(PAD_CROSS | PAD_CIRCLE) != 0)) {
                g_dive = Dive::kOff;
                BtActStatus.weapon_visible = g_dive_weapon;
                driveStepHold = 0;
                CMonUnitHold = 0;
                CEffectHold = 0;
                gameTask = GAME_TASK_PLAY;
            }
            break;
        case Dive::kOff:
            gameTask = GAME_TASK_PLAY; // (not ours: let go)
            break;
    }
}

namespace {
// What one screen point from MGRotTransPers is, as fishing.cpp's line takes it (GS ints into the logical screen).
gfx::Vertex2D ScreenVertex(const int *screen, u_char r, u_char g, u_char b, u_char a) {
    const u_long word = static_cast<u_long>(static_cast<long>(screen[0])) | (static_cast<u_long>(static_cast<long>(screen[1])) << 16) |
                        (static_cast<u_long>(static_cast<long>(screen[2])) << 32);
    return render::draw2d::Vertex(render::MGPortLogicalX(static_cast<int>(word & 0xFFFF)), render::MGPortLogicalY(static_cast<int>((word >> 16) & 0xFFFF)),
                          render::MGPortDepth(static_cast<unsigned>((word >> 32) & 0xFFFFFF)), 0.0f, 0.0f, r, g, b, a);
}

// A strip from a to b, width pixels across on screen (the rod; the line at 1).
void ScreenStrip(std::vector<gfx::Vertex2D> &quads, const float *a, const float *b, float width, u_char r, u_char g, u_char bl) {
    int sa[4], sb[4];
    float pa[4] = {a[0], a[1], a[2], 1.0f}, pb[4] = {b[0], b[1], b[2], 1.0f};
    if (MGRotTransPers(sa, pa, 0) == 0 || MGRotTransPers(sb, pb, 0) == 0) {
        return;
    }
    gfx::Vertex2D va = ScreenVertex(sa, r, g, bl, 0x80), vb = ScreenVertex(sb, r, g, bl, 0x80);
    const float   dx = vb.x - va.x, dy = vb.y - va.y, len = std::max(0.01f, std::hypot(dx, dy));
    const float   nx = -dy / len * width / 2, ny = dx / len * width / 2;
    gfx::Vertex2D q[4] = {va, vb, vb, va};
    q[0].x += nx, q[0].y += ny, q[1].x += nx, q[1].y += ny, q[2].x -= nx, q[2].y -= ny, q[3].x -= nx, q[3].y -= ny;
    quads.insert(quads.end(), q, q + 4);
}
} // namespace

// dun/gameloop.cpp, the 3D pass with the characters: the rod, line and float, rings on the water, the fish held up.
void DungeonFishingDraw3D() {
    for (Ring &g : g_rings) { // (a frame on: the rings fade on after fishing ends)
        if (g.life > 0) {
            g.life--;
            g.r += 0.25f;
        }
    }
    if (std::ranges::any_of(g_rings, [](const Ring &g) { return g.life > 0; })) {
        TexManager.ReloadTexture(Vif1Packet, 6);
        CTexture  *ripple = TexManager.GetTexture("d00e01", -1);
        sceGsAlpha alpha = mgAlpha;
        alpha.bits.a = 0, alpha.bits.b = 2, alpha.bits.c = 0, alpha.bits.d = 1;
        MGSetGsALPHA(&alpha);
        sceGsZbuf zbuf = mgZBuffer;
        zbuf.bits.zmsk = 1;
        MGSetGsZBUF(&zbuf);
        for (const Ring &g : g_rings) {
            if (g.life <= 0 || ripple == nullptr) {
                continue;
            }
            float corner[4][4];
            int   screen[4][4];
            bool  seen = true;
            for (int k = 0; k < 4; k++) {
                corner[k][0] = g.c[0] + (k % 2 == 0 ? -g.r : g.r), corner[k][1] = g.c[1], corner[k][2] = g.c[2] + (k < 2 ? -g.r : g.r);
                corner[k][3] = 1.0f;
                seen = seen && MGRotTransPers(screen[k], corner[k], 0) != 0;
            }
            if (seen) {
                set3DSprite(Vif1Packet, ripple, CRect_i_(0, 64, 64, 64), screen[0], screen[1], screen[2], screen[3],
                            static_cast<unsigned char>(2.8f * static_cast<float>(g.life)));
            }
        }
        MGSetGsALPHA(nullptr);
        MGSetGsZBUF(nullptr);
    }
    if (g_dive == Dive::kOff || CharaFrame == nullptr) {
        return;
    }
    float hand[4], tip[4];
    RodPoints(hand, tip);
    // where the line ends: the float in flight, on the water, pulled under; the fish; the catch held up at the tip
    float       end[4] = {g_dive_target[0], g_dive_water + 0.4f * std::sin(static_cast<float>(g_dive_frames) * 0.08f), g_dive_target[2], 1.0f};
    float       sag = 0.12f;
    const bool  held = g_dive == Dive::kDone && g_dive_landed;
    const bool  float_seen = g_dive == Dive::kCast || g_dive == Dive::kWait || g_dive == Dive::kBite;
    if (g_dive == Dive::kCast) {
        const float k = std::clamp(static_cast<float>(g_dive_frames) / 30.0f, 0.0f, 1.0f);
        for (int i = 0; i < 3; i++) {
            end[i] = tip[i] + (g_dive_target[i] - tip[i]) * k;
        }
        end[1] = std::max(end[1] + 14.0f * std::sin(3.1416f * k), g_dive_water);
        sag = 0.03f;
    } else if (g_dive == Dive::kBite) {
        end[1] = g_dive_water - 1.2f; // pulled under
        end[0] += 0.4f * std::sin(static_cast<float>(g_dive_frames) * 1.3f);
    } else if (g_dive == Dive::kFight) {
        std::copy_n(g_dive_fish_at, 3, end);
        sag = 0.12f * (1.0f - std::clamp(g_fight.tension, 0.0f, 1.0f));
    } else if (g_dive == Dive::kDone) {
        end[0] = tip[0], end[1] = tip[1] - 4.0f, end[2] = tip[2];
        sag = 0.0f;
    }
    std::vector<gfx::Vertex2D> quads;
    ScreenStrip(quads, hand, tip, 2.5f, 0x48, 0x30, 0x1C); // the rod, dark wood
    if (!(g_dive == Dive::kDone && !g_dive_landed)) {
        const float dist = std::hypot(end[0] - tip[0], end[2] - tip[2]);
        float       prev[4] = {tip[0], tip[1], tip[2], 1.0f};
        for (int i = 1; i <= 12; i++) {
            const float t = static_cast<float>(i) / 12.0f;
            float       p[4];
            for (int k = 0; k < 3; k++) {
                p[k] = tip[k] + (end[k] - tip[k]) * t;
            }
            p[1] -= sag * dist * 4.0f * t * (1.0f - t);
            ScreenStrip(quads, prev, p, 0.8f, 0x70, 0x70, 0x68);
            std::copy_n(p, 3, prev);
        }
    }
    if (float_seen) { // the float: red over white
        const float top[4] = {end[0], end[1] + 1.2f, end[2], 1.0f}, mid[4] = {end[0], end[1] + 0.2f, end[2], 1.0f},
                    low[4] = {end[0], end[1] - 0.8f, end[2], 1.0f};
        ScreenStrip(quads, mid, top, 4.0f, 0x80, 0x18, 0x10);
        ScreenStrip(quads, low, mid, 4.0f, 0x78, 0x78, 0x78);
    }
    if (!quads.empty()) {
        const render::draw2d::Services &services = render::draw2d::Get();
        gfx::DrawState          state = services.draw_state();
        state.blend = true;
        state.fog = false;
        state.cull = gfx::CullMode::None;
        render::draw2d::DrawUntextured(gfx::Primitive::Quads, quads, state);
    }
    if (held && g_dive_fish.loaded && g_fight_id >= 0) { // the catch held up on the line, swinging
        const FishDef &f = FishData().fish[g_fight_id];
        const float    length = std::clamp(g_dive_size * 0.7f, 2.5f, 12.0f);
        const float    swing = 0.25f * std::sin(static_cast<float>(g_dive_frames) * 0.12f) * std::max(0.0f, 1.0f - static_cast<float>(g_dive_frames) / 120.0f);
        g_dive_fish.chara.SetPosition(tip[0], tip[1] - 4.0f - length * 0.5f, tip[2]);
        g_dive_fish.chara.SetRotation(-1.5707964f, g_dive_yaw + 1.5707964f, swing);
        const float scale = length / kModelSize[f.model];
        g_dive_fish.chara.SetScale(scale, scale, scale);
        g_dive_fish.chara.Step();
        TexManager.ReloadTexture(Vif1Packet, kDiveFishBlock);
        g_dive_fish.chara.Draw();
    }
}

// dun/gameloop.cpp, the floor's 2D pass: the hint by water, and the fishing.
void DungeonFishingDraw() {
    if (g_dive == Dive::kOff) {
        if (gameTask == GAME_TASK_PLAY && (g_dive_look++ & 7) == 0) {
            g_dive_can = DungeonCanFish();
        }
        if (gameTask == GAME_TASK_PLAY && g_dive_can != 0) {
            ui::Label(g_dive_can > 0 ? LocalizeText("fishing.dungeon.hint", "{circle} Fish")
                                        : LocalizeText("fishing.dungeon.danger", "Too dangerous to fish with monsters near"),
                      ui::ColorWhite, ui::Alignment::Center, true, 0.7f)
                .Draw(320, 392, 0x78);
        }
        return;
    }
    switch (g_dive) {
        case Dive::kCast:
        case Dive::kWait: {
            const std::string dots(static_cast<std::size_t>(g_dive_frames / 30 % 4), '.');
            PutText(LocalizeText("fishing.dungeon.wait", "Waiting for a bite") + dots, 240, 330);
            ui::Label(LocalizeText("fishing.dungeon.quit", "{circle} Reel in"), ui::ColorWhite, ui::Alignment::Center, true, 0.6f)
                .Draw(320, 392, 0x70);
            break;
        }
        case Dive::kBite:
            ui::Label(LocalizeText("fishing.dungeon.bite", "A bite! {cross}"), ui::ColorGold, ui::Alignment::Center, true, 1.0f)
                .Draw(320, 300, (g_dive_frames / 4) % 2 == 0 ? 0x80 : 0x50);
            break;
        case Dive::kFight:
            DrawFight();
            break;
        case Dive::kDone:
            ui::Label(g_dive_text, ui::ColorWhite, ui::Alignment::Center, true, 0.8f).Draw(320, 300, 0x80);
            break;
        case Dive::kOff:
            break;
    }
}

namespace {
bool GuideStep();
} // namespace

bool FishingGuideStand() {
    BoardBoat();
    g_stand_frame = g_frame;
    if (!g_guide) {
        RowBoat();
        if (GamePad.Down(PAD_TRIANGLE) != 0 && !GuideList().empty()) {
            g_guide = true;
            ComMenuSePlay(MENU_SOUND_CONFIRM);
            GivePrizes(); // one that waited for room in the bag
        }
        return g_guide;
    }
    return GuideStep();
}

// editloop.cpp, walking in town (single player): Cross by Queens' Aquarium opens the guide's aquarium page there
// (see your fish, feed them, race them); he stands still while it is open. True while it is.
bool FishingTankView() {
    g_tank_hooked = g_shop_hooked = true;
    if (!g_tank_view) {
        const bool asked = g_shop_asked && GameMode == ED_MODE_WALK;
        const bool pressed = GameMode == ED_MODE_WALK && GamePad.Down(PAD_CROSS) != 0;
        const bool tank = !asked && pressed && NearTank();
        if (!asked && !tank && !(pressed && NearShed())) {
            return false;
        }
        g_shop_asked = false;
        g_tank_view = true;
        g_guide = true;
        g_tab = tank ? 3 : 6; // the aquarium, or the shop's tackle and boats
        g_mode = Mode::kList;
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        return true;
    }
    g_stand_frame = g_frame;
    if (!GuideStep() || !g_guide) {
        g_tank_view = false;
        g_guide = false;
    }
    return true; // (the frame it closes too: its button isn't also his)
}

bool FishingTankViewing() {
    return g_tank_view;
}

namespace {
// The guide open: one frame of its pages' buttons. True while it stays open.
bool GuideStep() {
    if (g_tab == 3 && g_mode != Mode::kList) {
        TankInput();
        return true;
    }
    const int count = g_tab == 0   ? static_cast<int>(GuideList().size())
                      : g_tab == 1 ? TackleRows()
                      : g_tab == 2 ? static_cast<int>(FishData().prizes.size())
                      : g_tab == 3 ? TankSize()
                      : g_tab == 5 ? static_cast<int>(FishData().quests.size())
                      : g_tab == 6 ? static_cast<int>(BoxRows().size())
                                   : static_cast<int>(FishData().contests.size());
    int      &sel = g_tab == 0 ? g_guide_sel : g_tab == 1 ? g_tackle_sel : g_tab == 2 ? g_prize_sel : g_tab == 3 ? g_tank_sel
                  : g_tab == 5 ? g_quest_sel : g_tab == 6 ? g_box_sel : g_contest_sel;
    if (GamePad.Down(PAD_TRIANGLE | PAD_CIRCLE) != 0) {
        g_guide = false;
        ComMenuSePlay(MENU_SOUND_REFUSE);
    } else if (GamePad.Down(PAD_LEFT | PAD_RIGHT) != 0) {
        const int at = static_cast<int>(std::ranges::find(kTabOrder, g_tab) - kTabOrder.begin());
        g_tab = kTabOrder[(at + (GamePad.Down(PAD_LEFT) != 0 ? kTabs - 1 : 1)) % kTabs];
        ComMenuSePlay(MENU_SOUND_CURSOR);
    } else if (GamePad.Down(PAD_UP) != 0 && count > 0) {
        sel = (sel + count - 1) % count;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    } else if (GamePad.Down(PAD_DOWN) != 0 && count > 0) {
        sel = (sel + 1) % count;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    } else if (GamePad.Down(PAD_CROSS) != 0 && g_tab == 1) {
        TackleChoose();
    } else if (GamePad.Down(PAD_SQUARE) != 0 && g_tab == 1) {
        TackleGrow();
    } else if (GamePad.Down(PAD_CROSS) != 0 && g_tab == 3) {
        if (TankFish(g_tank_sel) != nullptr) {
            g_mode = Mode::kMenu;
            g_pick = 0;
            ComMenuSePlay(MENU_SOUND_CONFIRM);
        } else {
            ComMenuSePlay(MENU_SOUND_REFUSE);
        }
    } else if (GamePad.Down(PAD_CROSS) != 0 && g_tab == 4) {
        ContestChoose();
    } else if (GamePad.Down(PAD_CROSS) != 0 && g_tab == 6) {
        BoxChoose();
    }
    return true;
}
} // namespace

// ebattle.cpp, ED_FISHING_BATTLE: one frame of the fight. start: its first frame. 0 fighting, 1 landed, -1 lost
// (snapped or got away). *pull: how hard the fish pulls (0..1.5), for the rumble and the line.
namespace {
int g_fight_frames = 0; // for KZ_FISHING_LOG
} // namespace

int FishingFightStep(bool start, float *pull) {
    const Data &d = FishData();
    *pull = 0.5f;
    if (!d.fights) {
        return 1; // the game's own: it is landed once its model has loaded
    }
    if (start) {
        const CFish *fish = FishingGetBattleFish();
        const int    slot = SlotOf(fish);
        g_fight_id = slot >= 0 ? g_slot[slot] : -1;
        if (g_fight_id < 0 && fish != nullptr) {
            g_fight_id = fish->fish_kind;
        }
        g_fight = Fight{};
        g_fight.rng = static_cast<std::uint32_t>(std::rand()) | 1u;
        const auto rod = RodNow();
        g_fight.line_strength = rod.line;
        g_fight.reel_speed = rod.reel;
        g_fight.control = rod.control;
        g_fight.strength = g_fight_id >= 0 && g_fight_id < static_cast<int>(d.fish.size()) && fish != nullptr
                               ? StrengthOf(d.fish[g_fight_id], fish->size)
                               : 0.3f;
        // v0.7: each fish its own: a temper (fierce ones pull harder and rest less) and an age (from its size).
        {
            const int   temper = static_cast<int>(FightRand(g_fight) * 16.0f) & 15;
            const auto *def = g_fight_id >= 0 && g_fight_id < static_cast<int>(d.fish.size()) ? &d.fish[g_fight_id] : nullptr;
            const float big = def != nullptr && fish != nullptr
                                  ? std::clamp((fish->size - def->usual) / std::max(0.1f, def->largest - def->usual), 0.0f, 1.0f)
                                  : 0.5f;
            const int age = big < 0.2f ? 0 : big < 0.75f ? 1 : 2;
            g_traits = temper | age << 4;
            g_fight.temper = static_cast<float>(temper) / 15.0f;
            g_fight.strength *= (0.9f + 0.2f * g_fight.temper) * (age == 0 ? 0.92f : age == 2 ? 1.08f : 1.0f);
            g_fight.escape = 1.0f + GearSum(&Gear::hold);
            g_stage = 0;
            g_stage_frames = 0;
        }
        // Now and then it is no fish at all, or a fish of a rare colouring (KZ_FISHING_ODD / KZ_FISHING_COLOUR=<n> to try one).
        static const char *force_odd = std::getenv("KZ_FISHING_ODD");
        static const char *force_colour = std::getenv("KZ_FISHING_COLOUR");
        g_catch_odd = force_odd != nullptr && *force_odd != 0 ? std::atoi(force_odd) : RollOdd(g_spot);
        g_catch_odd = g_catch_odd < static_cast<int>(d.odd.size()) ? g_catch_odd : -1;
        g_catch_colour = g_catch_odd >= 0 ? -1 : force_colour != nullptr && *force_colour != 0 ? std::atoi(force_colour) : RollColour();
        g_catch_colour = g_catch_colour < static_cast<int>(d.mutations.size()) ? g_catch_colour : -1;
        if (g_catch_odd >= 0) {
            g_fight.strength = 0.15f; // dead weight
        } else if (CFish *battle = FishingGetBattleFish(); battle != nullptr && g_catch_colour >= 0) {
            const float times = d.mutations[g_catch_colour].points;
            battle->info.min_fp = static_cast<int>(std::lround(battle->info.min_fp * times));
            battle->info.max_fp = static_cast<int>(std::lround(battle->info.max_fp * times));
        }
        // The strike: cross soon after it takes the hook sets it well (a finer rod gives longer); late, it is lively.
        const int window = 12 + static_cast<int>(std::lround(rod.sensitivity * 30.0f));
        static const char *force_strike = std::getenv("KZ_FISHING_STRIKE"); // tests: frames on the hook to count
        const int hooked = force_strike != nullptr && *force_strike != 0 ? std::atoi(force_strike) : g_hook_frames;
        g_strike = hooked <= window ? 1 : hooked > window * 3 ? -1 : 0;
        if (g_strike > 0) {
            g_fight.line = 0.8f;
            g_fight.stamina = 0.85f;
        } else if (g_strike < 0) {
            g_fight.line = 1.15f;
        }
        g_strike_frames = g_strike != 0 ? 100 : 0;
        const FishDef *def = g_fight_id >= 0 && g_fight_id < static_cast<int>(d.fish.size()) ? &d.fish[g_fight_id] : nullptr;
        g_slip = g_catch_odd < 0 && def != nullptr && def->magic > rod.magic + 0.01f + (FishingPet() == 6 ? 0.2f : 0.0f); // the familiar steadies it
        g_fighting = true;
        g_end = kFighting;
        g_fight_frames = 0;
        if (std::getenv("KZ_FISHING_LOG") != nullptr) {
            std::fprintf(stderr, "fishing: fight starts: %s, strength %.2f, colour %d, odd %d, strike %d (%d frames), slips %d\n",
                         g_fight_id >= 0 && g_fight_id < static_cast<int>(d.fish.size()) ? d.fish[g_fight_id].name.c_str() : "?",
                         g_fight.strength, g_catch_colour, g_catch_odd, g_strike, hooked, g_slip ? 1 : 0);
        }
    }
    if (!g_fighting) {
        return 0;
    }
    bool  reel = GamePad.On(PAD_CROSS) != 0;
    float steer = GamePad.GetLXf();
    if (GamePad.Down(PAD_L1 | PAD_R1) != 0) { // the drag: L1 looser, R1 tighter
        const int was = g_drag;
        g_drag = std::clamp(g_drag + (GamePad.Down(PAD_R1) != 0 ? 1 : -1), 0, static_cast<int>(kDrags.size()) - 1);
        if (g_drag != was) {
            ComMenuSePlay(MENU_SOUND_CURSOR);
        }
    }
    g_fight.drag = kDrags[g_drag];
    // KZ_FISHING_AUTOPILOT=careful plays the fight as KZ_FISHING_CHECK's careful angler: to try a fish in the game.
    static const char *autopilot = std::getenv("KZ_FISHING_AUTOPILOT");
    if (autopilot != nullptr && autopilot[0] == 'c') {
        reel = g_fight.tension < 0.72f;
        steer = -static_cast<float>(g_fight.run_dir);
    }
    FightEnd end = FightStep(g_fight, reel, steer);
    *pull = g_fight.pull;
    // v0.7: a legend rallies as it tires, in stages, like a boss.
    if (end == kFighting && g_catch_odd < 0 && g_fight_id >= 0 && g_fight_id < static_cast<int>(d.fish.size()) && d.fish[g_fight_id].legend &&
        LegendStage(g_fight, g_stage)) {
        g_stage_frames = 150;
        GamePad.SetVibration(1, 160, 30);
        if (std::getenv("KZ_FISHING_LOG") != nullptr) {
            std::fprintf(stderr, "fishing: legend stage %d, strength %.2f\n", g_stage, g_fight.strength);
        }
    }
    ++g_fight_frames;
    if (g_slip && end == kFighting && g_fight_frames > 100) {
        end = kSlipped; // the rod's magic is too weak to hold it
    }
    if (end == kFighting) {
        return 0;
    }
    if (std::getenv("KZ_FISHING_LOG") != nullptr) {
        std::fprintf(stderr, "fishing: fight ends after %.1f s: %s\n", g_fight_frames / 60.0f,
                     end == kLanded ? "landed" : end == kSnapped ? "line snapped" : end == kSlipped ? "slipped the hook" : "got away");
    }
    g_fighting = false;
    g_end = end;
    g_end_frames = 150;
    if (end != kLanded) { // the fish goes back to swimming about
        if (CFish *fish = FishingGetBattleFish(); fish != nullptr) {
            fish->action = FISH_ACTION_LEAVE;
        }
        return -1;
    }
    return 1;
}

// ebattle.cpp, ED_FISHING_RESULT: the landed fish goes in the guide. size: as the game shows it (cm). True: it was no
// fish (an odd catch), which the game then neither shows nor scores.
bool FishingCaught(int size_cm) {
    if (g_catch_odd >= 0) {
        const int odd = g_catch_odd;
        g_catch_odd = -1;
        GiveOdd(odd);
        return true;
    }
    const int slot = SlotOf(AngleFish);
    const int id = slot >= 0 ? g_slot[slot] : (AngleFish != nullptr ? AngleFish->fish_kind : -1);
    FishCount *r = Count(id, true);
    if (r == nullptr) {
        return false;
    }
    const int colour = g_catch_colour;
    g_catch_colour = -1;
    Tint(AngleFish, id, colour);
    if (std::uint8_t *bits = ColoursOf(id, true); bits != nullptr && colour >= 0 && colour < 8) {
        *bits = static_cast<std::uint8_t>(*bits | 1u << colour);
    }
    ExtraRecord *x = Extra(true);
    if (x != nullptr) {
        for (KeptFish &k : x->tank) { // each fish caught rests the aquarium's racers a little
            k.fatigue = static_cast<std::uint8_t>(std::max(0, k.fatigue - 1));
        }
    }
    // Asked after the game's message: keep it? The points the catch gives are added after this.
    g_keep_ask = true;
    g_keep_frames = 0;
    g_keep_id = id;
    g_keep_cm = size_cm;
    g_keep_colour = colour;
    g_banner_colour = colour;
    g_banner_new = r->caught == 0;
    g_banner_record = r->caught > 0 && size_cm > r->best_cm;
    r->caught = static_cast<std::uint16_t>(std::min(65535, r->caught + 1));
    r->best_cm = static_cast<std::uint16_t>(std::max<int>(r->best_cm, std::clamp(size_cm, 0, 65535)));
    g_banner_id = id;
    g_banner_cm = size_cm;
    const Data &d = FishData();
    g_own_catch = id >= 0 && id < static_cast<int>(d.fish.size()) && d.fish[id].model != id;
    if (g_own_catch) {
        std::copy_n(SaveData->FishingRanks(), 64, g_ranks_before.begin());
        g_mardan_before = SaveData->FishingMardanCaught();
        g_mardan_num_before = GetFishMardanGarayanNum();
    }
    g_banner_frames = id < static_cast<int>(d.fish.size()) && (d.fish[id].legend || g_banner_new || g_banner_record || colour >= 0) ? 300 : 0;
    RodExperience(id);
    QuestCatch(id, size_cm, colour);
    GivePrizes();
    CatchExtras();
    GiveRanks();
    g_fp_before = SaveData->GetFishingPoint(); // the catch's own points come after this: keeping it gives back only those
    return false;
}

// ebattle.cpp, ED_FISHING_MES_EVALUATE, once the game has scored a catch and set up its message: a kind of the mod's own
// names itself there (the game's message names the model it borrows: "Bon"), and the game's leaderboard and Mardan
// Garayan count, which go by the model, are put back as they were.
void FishingCatchMes() {
    short *mes = EditMes1.GetTextLineDataTop(2000);
    if (!g_own_catch && mes != nullptr) {
        return;
    }
    if (g_own_catch) {
        g_own_catch = false;
        std::copy(g_ranks_before.begin(), g_ranks_before.end(), SaveData->FishingRanks());
        SaveData->FishingMardanCaught() = g_mardan_before;
        if (const int extra = GetFishMardanGarayanNum() - g_mardan_num_before; extra != 0) {
            SetFishMardanGarayanNum(-extra);
        }
    }
    std::vector<std::uint8_t> file; // Queens' streets and Yellow Drops have no fishing text of their own: Matataki's
    ClsMes                    other;
    for (const char *kind : {"talk", ""}) {
        if (mes != nullptr) {
            break;
        }
        const std::string language = LanguageCode > LANG_JAPANESE ? "_" + std::to_string(LanguageCode) : "";
        if (dc::data::DataReadReadFile(("gedit/e02/e02" + std::string(kind) + language + ".mes").c_str(), file) && file.size() > 4) {
            other.SetBuff(reinterpret_cast<short *>(file.data()));
            mes = other.GetTextLineDataTop(2000);
        }
    }
    if (mes == nullptr) {
        std::fprintf(stderr, "fishing: no catch message 2000 to name the %s in\n", FishData().fish[g_keep_id].name.c_str());
        return;
    }
    std::string text = dc::text::GameTextDecode(mes);
    std::string name;
    for (const char c : Title(g_keep_id, g_keep_colour)) {
        name += c == '{' ? std::string("{{") : std::string(1, c);
    }
    bool named = false;
    for (std::size_t at = text.find("{insert1}"); at != std::string::npos; at = text.find("{insert1}", at + name.size())) {
        text.replace(at, 9, name); // {insert1}: the window's first name slot, which holds the model's name
        named = true;
    }
    if (std::getenv("KZ_FISHING_LOG") != nullptr) {
        std::fprintf(stderr, "fishing: catch message: %s\n", text.c_str());
    }
    if (named && g_catch_text.Set(2000, text) >= 0) {
        ClsMesSetMessageOverlay(&EditMes1, g_catch_text.Data());
        g_catch_overlay = true;
    }
}

// The catch message's own text is taken off again once it has been read.
void ClearCatchOverlay() {
    if (g_catch_overlay) {
        ClsMesSetMessageOverlay(nullptr, nullptr);
        g_catch_overlay = false;
    }
}

// editloop.cpp, each frame outside an event: a placed spot's script to run as an event, and its program, or null.
// pending: the event the game is about to start (0x85 quit and 0x86 change bait at a placed spot are the mod's own).
char *FishingSpotScene(int pending, int *program) {
    if ((pending == 0x85 || pending == 0x86) && g_placed >= 0) {
        if (!FillSpot(g_placed, g_placed_place)) {
            return nullptr;
        }
        *program = pending;
        return reinterpret_cast<char *>(g_spot_run.data());
    }
    if (pending > 0 || g_tank_view || GameMode != ED_MODE_WALK || GamePad.Down(PAD_CROSS) == 0 || EdCheckItem(185) < 0 || (g_tank_hooked && NearShed())) {
        return nullptr;
    }
    const int s = NearPlace();
    if (s < 0 || !FillSpot(s, g_near_place)) {
        return nullptr;
    }
    g_placed = s;
    g_placed_place = g_near_place;
    g_placed_cell = g_near_cell;
    *program = 1;
    std::fprintf(stderr, "fishing: fishing at placed spot %d (%s), frame %d\n", s, FishData().spots[s].name.c_str(), g_frame);
    return reinterpret_cast<char *>(g_spot_run.data());
}

// ebattle.cpp, ED_FISHING_MES_DONE: after the catch message, keep the fish or let it go. True while it asks.
bool FishingKeepStep() {
    ClearCatchOverlay();
    if (!g_keep_ask) {
        return false;
    }
    if (g_keep_frames++ == 0) { // the catch is scored now: its points are in
        g_keep_given = std::max(0, SaveData->GetFishingPoint() - g_fp_before);
        g_keep_pick = TankCount() < TankSize() ? 0 : 1;
        ContestCatch(g_keep_cm, g_keep_given, Rare(g_keep_id) || g_keep_colour >= 0);
    }
    const bool room = TankCount() < TankSize();
    static const char *auto_keep = std::getenv("KZ_FISHING_KEEP"); // tests: 1 keeps, 0 lets go, s sells, b baits
    bool choose = false;
    if (auto_keep != nullptr && *auto_keep != 0) {
        g_keep_pick = auto_keep[0] == '1' && room ? 0 : auto_keep[0] == 's' ? 2 : auto_keep[0] == 'b' ? 3 : 1;
        choose = g_keep_frames > 30;
    } else if (g_keep_frames > 10) {
        if (GamePad.Down(PAD_UP | PAD_DOWN) != 0) { // the choices as shown: keep, sell, bait, let go
            const auto at = std::ranges::find(kKeepOrder, g_keep_pick);
            int        i = static_cast<int>(at - kKeepOrder.begin());
            do {
                i = (i + (GamePad.Down(PAD_DOWN) != 0 ? 1 : 3)) % 4;
            } while (!KeepChoiceOpen(kKeepOrder[i]));
            g_keep_pick = kKeepOrder[i];
            ComMenuSePlay(MENU_SOUND_CURSOR);
        } else if (GamePad.Down(PAD_CIRCLE) != 0) {
            g_keep_pick = 1;
            choose = true;
        } else if (GamePad.Down(PAD_CROSS) != 0) {
            choose = true;
        }
    }
    if (!choose) {
        return true;
    }
    if (!KeepChoiceOpen(g_keep_pick)) {
        g_keep_pick = 1;
    }
    g_keep_ask = false;
    ExtraRecord *x = Extra(true);
    if (g_keep_pick == 2) { // sold to the fish merchant: Gilda for it instead of its points
        SaveData->SetFishingPoint(std::max(0, SaveData->GetFishingPoint() - g_keep_given));
        CDngStatusData *status = SaveData->GetDngStatus();
        const int       gilda = SellPrice();
        if (status != nullptr) {
            status->money = static_cast<u16>(std::min(65535, status->money + gilda));
        }
        g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.keep.sold", "Sold the %1 for %2 Gilda."), {Title(g_keep_id, g_keep_colour), std::to_string(gilda)}));
    } else if (g_keep_pick == 3) { // cut up for bait: a Petite Fish, which the big fish take
        SaveData->SetFishingPoint(std::max(0, SaveData->GetFishingPoint() - g_keep_given));
        SaveData->GetDngStatus()->GetItem(ITEM_PETITE_FISH, 0);
        g_toasts.push_back(LocalizeText("fishing.keep.baited", "It will make good bait: a Petite Fish."));
    }
    if (g_keep_pick == 0 && room && x != nullptr) {
        SaveData->SetFishingPoint(std::max(0, SaveData->GetFishingPoint() - g_keep_given));
        for (KeptFish &k : x->tank) {
            if (k.kind == 0) {
                k = NewKept(g_keep_id, g_keep_cm, g_keep_colour);
                k.traits = static_cast<std::uint8_t>(g_traits);
                break;
            }
        }
        g_toasts.push_back(LocalizeFormat(LocalizeText("fishing.keep.kept", "The %1 went into your aquarium."), {Title(g_keep_id, g_keep_colour)}));
        if (std::getenv("KZ_FISHING_LOG") != nullptr) {
            std::fprintf(stderr, "fishing: kept %s (%dcm), %d in the aquarium\n", Title(g_keep_id, g_keep_colour).c_str(), g_keep_cm, TankCount());
        }
    }
    ComMenuSePlay(MENU_SOUND_CONFIRM);
    return false;
}

// editloop.cpp, the town's 2D pass: the guide, the fight, and what just happened.
namespace {
int g_help_mes = -1, g_help_frame = -100; // the help message the game last drew, and when

// The angler stands ready with the game's fishing help showing (messages 200/201: Cast, Change Bait, Quit, bait).
bool StandGuideHint() {
    return chara_fishing == ED_FISHING_STAND && g_frame - g_stand_frame <= 2 && g_frame - g_help_frame <= 2 &&
           (g_help_mes == 200 || g_help_mes == 201) && !GuideList().empty();
}
} // namespace

// edit.cpp EdSystemMesDraw, after the help window: the Fish Guide line, in the row the bait line left (FishingOverhaulDraw).
void FishingHelpMesDrawn(int mes_no) {
    g_help_mes = mes_no;
    g_help_frame = g_frame;
    if (StandGuideHint()) {
        ui::Label(LocalizeText("fishing.guide.hint", "{triangle} Fish Guide"), ui::ColorWhite, ui::Alignment::Left, false, 0.95f)
            .Draw(EditSystemMes.text_x, EditSystemMes.text_y + EditSystemMes.char_height * (EditSystemMes.text_rows - 1), 0x80);
    }
}

namespace {
constexpr float kLinePiece = 1.6666666f; // the game's own (distp)
float           g_line_piece = kLinePiece;
} // namespace

// fishing.cpp, FishLineStep: the length of each of the line's 18 pieces from the rod to the float. (Those from the float
// to the hook stay the game's: the fish bite at that depth only.)
float FishingLinePiece() {
    return g_line_piece;
}

namespace {
// A town's own water has no walls under its surface (the canal's fish swam off below the street): its fish keep to the
// spot's area, and turn back at its edge.
void KeepShoreFish() {
    if (EdMoveCharaInfo.fishing == 0 || g_placed < 0 || !g_placed_place.shore || Fish == nullptr) {
        return;
    }
    const auto &a = g_placed_place.fish_area;
    for (int i = 0; i < FishNum; i++) {
        float at[4] = {};
        Fish[i].GetPosition(at);
        if (Fish[i].fish_kind < 0 || Fish[i].move_mode == FISH_MOVE_ANGLE || (at[0] >= a[0] && at[0] <= a[2] && at[2] >= a[1] && at[2] <= a[3])) {
            continue;
        }
        Fish[i].target_yaw = std::atan2((a[0] + a[2]) * 0.5f - at[0], (a[1] + a[3]) * 0.5f - at[2]);
        at[0] = std::max(a[0], std::min(at[0], a[2]));
        at[2] = std::max(a[1], std::min(at[2], a[3]));
        Fish[i].SetPosition(at);
    }
}
} // namespace

void FishingOverhaulDraw() {
    g_frame++;
    KeepShoreFish();
    SetUpOnce();
    // From a high bank (Queens' canal, the yellow lake) the game's line is too short to reach the water: more is let out
    // while it is cast. (Placed spots are single player only.)
    const float drop = EdMoveCharaInfo.fishing != 0 && g_placed >= 0 && chara_fishing >= ED_FISHING_CASTING && chara_fishing <= ED_FISHING_BATTLE
                           ? -g_placed_place.water[0]
                           : 0.0f;
    g_line_piece += (std::max(kLinePiece, drop > 20.0f ? (drop + 20.0f) / 18.0f : 0.0f) - g_line_piece) * 0.1f;
    if (EdMoveCharaInfo.fishing == 0 && g_tank_view && GameMode == ED_MODE_WALK) {
        DrawGuide(); // the aquarium page, opened at the tank
        DrawToasts();
        return;
    }
    g_tank_view = false;
    if (EdMoveCharaInfo.fishing == 0) {
        ClearCatchOverlay();
        if (GameMode == ED_MODE_WALK) {
            static const char *test_at = std::getenv("KZ_FISHING_AT"); // tests: "x y z facing", where he walks first
            float              at[4] = {};
            static int         test_wait = 40; // (the town puts him down first)
            if (test_at != nullptr && Chara != nullptr && --test_wait < 0 && std::sscanf(test_at, "%f %f %f %f", &at[0], &at[1], &at[2], &at[3]) == 4) {
                Chara->SetPosition(at[0], at[1], at[2]);
                Chara->SetRotation(0.0f, at[3], 0.0f);
                test_at = nullptr;
            }
            g_placed = -1;
            if (g_tank_hooked && NearTank()) {
                ui::Label(LocalizeText("fishing.tank.hint", "{cross} Look at your fish"), ui::ColorWhite, ui::Alignment::Center, true, 0.7f)
                    .Draw(480, 392, 0x78);
            } else if (g_tank_hooked && NearShed()) {
                ui::Label(LocalizeText("fishing.shop.hint", "{cross} Fishing shop"), ui::ColorWhite, ui::Alignment::Center, true, 0.7f)
                    .Draw(480, 392, 0x78);
            } else if (NearPlace() >= 0 && EdCheckItem(185) >= 0) { // a placed spot: fishing starts here
                ui::Label(LocalizeText("fishing.place.hint", "{cross} Fish here"), ui::ColorWhite, ui::Alignment::Center, true, 0.7f)
                    .Draw(480, 392, 0x78); // beside the game's own Edit Mode prompt
            }
        }
        g_guide = false;
        g_fighting = false;
        g_banner_frames = 0;
        g_end_frames = 0;
        g_toasts.clear();
        g_toast_frames = 0;
        g_odd_frames = 0;
        g_keep_ask = false;
        if (g_mode == Mode::kRace) {
            EndRace(); // the race was run: its prize stands
        }
        g_mode = Mode::kList;
        return;
    }
    if (g_guide && g_frame - g_stand_frame <= 2) {
        DrawGuide();
        DrawToasts();
        return;
    }
    g_guide = false;
    if (chara_fishing == ED_FISHING_HOOKED) {
        if (g_hook_frames++ == 0 && std::getenv("KZ_FISHING_LOG") != nullptr) {
            std::fprintf(stderr, "fishing: on the hook (frame %d)\n", g_frame); // tests: when to strike
        }
    } else if (chara_fishing != ED_FISHING_BATTLE) {
        g_hook_frames = 0;
    }
    // A finer rod tells a nibble from a bite: wait through the one, strike at the other.
    const float feel = RodNow().sensitivity;
    if (chara_fishing == ED_FISHING_BITE_CHECK && feel >= 0.45f) {
        ui::Label(LocalizeText("fishing.cue.nibble", "Nibbling... wait"), ui::ColorWhite, ui::Alignment::Center, true, 0.8f).Draw(320, 140, 0x70);
    } else if (chara_fishing == ED_FISHING_HOOKED && feel >= 0.3f && (g_frame / 5) % 3 != 0) {
        ui::Label(LocalizeText("fishing.cue.strike", "STRIKE!  {cross}"), ui::ColorYellow, ui::Alignment::Center, true, 1.0f).Draw(320, 140, 0x80);
    }
    if (g_fighting && chara_fishing == ED_FISHING_BATTLE) {
        DrawFight();
    }
    if (g_end_frames > 0) {
        g_end_frames--;
        const char *text = g_end == kSnapped   ? "The line snapped!"
                           : g_end == kEscaped ? "It got away..."
                           : g_end == kSlipped ? "Its magic slipped the hook!"
                                               : nullptr;
        if (text != nullptr) {
            ui::Label(LocalizeText(g_end == kSnapped ? "fishing.snapped" : g_end == kEscaped ? "fishing.escaped" : "fishing.slipped", text),
                      ui::ColorYellow, ui::Alignment::Center, true, 1.0f)
                .Draw(320, 120, std::min(0x80, g_end_frames * 4));
            if (g_end == kSlipped) {
                ui::Label(LocalizeText("fishing.slipped_why", "A rod with more magic could hold it."), ui::ColorWhite, ui::Alignment::Center, true,
                          0.66f)
                    .Draw(320, 150, std::min(0x80, g_end_frames * 4));
            }
        }
    }
    const Data &d = FishData();
    if (g_banner_frames > 0 && g_banner_id >= 0 && g_banner_id < static_cast<int>(d.fish.size())) {
        g_banner_frames--;
        const FishDef    &f = d.fish[g_banner_id];
        const int         alpha = std::min(0x80, g_banner_frames * 4);
        const std::string name = Title(g_banner_id, g_banner_colour);
        ui::TrackerWindow::DrawDark(170, 380, 300, 62, std::min(0xC0, g_banner_frames * 6));
        PutText(f.legend                ? LocalizeFormat(LocalizeText("fishing.banner.legend", "LEGEND!  %1"), {name})
                : g_banner_colour >= 0 ? LocalizeFormat(LocalizeText("fishing.banner.colour", "RARE COLOUR!  %1"), {name})
                : g_banner_new         ? LocalizeFormat(LocalizeText("fishing.banner.new", "New in the guide:  %1"), {name})
                                       : LocalizeFormat(LocalizeText("fishing.banner.record", "NEW RECORD!  %1"), {name}),
             184, 388, f.legend || g_banner_colour >= 0 ? ui::ColorGold : ui::ColorYellow, 0.8f, alpha);
        PutText(std::format("{}cm   {}", g_banner_cm, Weight(g_banner_id, g_banner_cm)), 184, 412, ui::ColorWhite, 0.7f, alpha);
    }
    if (g_odd_frames > 0 && g_odd_shown >= 0 && g_odd_shown < static_cast<int>(d.odd.size())) {
        g_odd_frames--;
        const int alpha = std::min(0x80, g_odd_frames * 4);
        ui::TrackerWindow::DrawDark(40, 372, 560, 62, std::min(0xC0, g_odd_frames * 6));
        PutText(LocalizeFormat(LocalizeText("fishing.odd.caught", "You fished up: %1!"), {d.odd[g_odd_shown].name}), 54, 380, ui::ColorGold,
                0.8f, alpha);
        PutText(g_odd_line, 54, 406, ui::ColorWhite, 0.6f, alpha);
    }
    if (g_keep_ask && chara_fishing == ED_FISHING_RESULT && g_keep_frames > 0) {
        DrawKeep();
    }
    if (const int c = ContestNow(); c >= 0) { // the contest under way
        const ExtraRecord *x = Extra(false);
        PutText(LocalizeFormat(LocalizeText("fishing.contest.hud", "%1:  %2 left   %3"),
                               {d.contests[c].name, std::to_string(x->contest_left), Score(d.contests[c], x->contest_score)}),
                24, 14, ui::ColorYellow, 0.6f, 0x78);
    }
    DrawToasts();
    if (StandGuideHint()) { // one more row in the game's help window, for the Fish Guide line (FishingHelpMesDrawn)
        ClsMes &mes = EditSystemMes;
        mes.stay_height = mes.char_height * (mes.text_rows + 1) + 0x1C;
        // The bait line goes down a row (the buttons stay together, Fish Guide under Quit); a line moved already is past it.
        int top = 0x7FFF;
        for (int i = 0; i < mes.win_line_num && i < MES_WIN_LINE_MAX; i++) {
            top = std::min<int>(top, mes.win_line[i].y);
        }
        for (int i = 0; i < mes.win_line_num && i < MES_WIN_LINE_MAX && mes.char_height > 0; i++) {
            if ((mes.win_line[i].y - top + mes.char_height / 2) / mes.char_height == mes.text_rows - 1) {
                mes.win_line[i].y = static_cast<s16>(mes.win_line[i].y + mes.char_height);
            }
        }
    }
}


// ---------------------------------------------------------------- v0.6: a river that reaches a pond runs into it
const void *FishingFrameBlock(CFrame *frame); // fishing_visual.cpp
// The game would not let a river touch a pond (editarea.cpp CheckParts; the patch lets it). A river piece beside a
// pond now opens toward it (SetRiverParts), and the pond's dug bank is cut through where the river meets it: its
// drawn and collision vertices there are lowered to the river's own cross-section, so the two are one water (both
// show the same water sheet under the dug ground).

namespace {

constexpr float kOverlap = 20.0f; // a pond's rim reaches this far into the cells round it
constexpr float kInto = 45.0f;    // how far into the pond the trench goes (by then it is as deep as the pond's floor)
constexpr float kDeepen = 30.0f;  // over this far into the pond the trench deepens from the river's floor to the pond's
constexpr float kFine = 4.0f;     // the pond's ground along a channel is cut into triangles this small before it is carved
constexpr float kEdge = 40.0f;    // Norune's pond rim fades from the ground's plain dirt at its edge to its own over this far

// The river's cross-section where it meets the pond: height by distance across (from its middle), as its model has it.
struct Channel {
    float edge[2]; // its middle where river and pond meet
    float in[2];   // into the pond
    float side[2]; // across the river
    float ground;  // the bank's top
    float half;    // half the river's square across
    std::vector<std::pair<float, float>> section;
    // The river's ground this far across (its floor, its banks, its top), or false past its square.
    bool Floor(float u, float &y) const {
        if (section.size() < 2 || u < section.front().first || u > section.back().first) {
            return false;
        }
        auto hi = std::ranges::lower_bound(section, u, {}, &std::pair<float, float>::first);
        if (hi == section.begin()) {
            y = hi->second;
        } else {
            const auto  lo = hi - 1;
            const float k = hi->first > lo->first ? (u - lo->first) / (hi->first - lo->first) : 0.0f;
            y = lo->second + (hi->second - lo->second) * k;
        }
        return true;
    }

    float Along(float x, float z) const { return (x - edge[0]) * in[0] + (z - edge[1]) * in[1]; }
    float Across(float x, float z) const { return (x - edge[0]) * side[0] + (z - edge[1]) * side[1]; }

    // Where a point of the pond at (x, y, z) (as it was built) goes down to; y if nowhere. The river's trench carries on
    // into the pond, deepening to its floor; where the pond's rim reaches into the river's own square it lies just under
    // the river's ground, so the river's model shows there as it does along its whole length.
    float Cut(float x, float y, float z) const {
        const float t = Along(x, z);
        float       floor = 0.0f;
        if (t < -kOverlap - 1.0f || t > kInto || !Floor(Across(x, z), floor)) {
            return y;
        }
        if (t < 0.0f) {
            return std::min(y, floor - 0.6f);
        }
        const float k = std::clamp(t / kDeepen, 0.0f, 1.0f);
        const float deep = floor - ground; // how deep the river is here (0 on its banks)
        return std::min(y, ground + deep * (1.0f + 0.4f * k * k * (3.0f - 2.0f * k)));
    }

    // Whether the point lies over the trench itself (not its banks): what stood there (the pond's fence) is gone.
    bool InTrench(float x, float z, float margin = 0.0f) const {
        const float t = Along(x, z), a = Across(x, z);
        float       floor = 0.0f;
        if (t <= -kOverlap - 1.0f || t >= kInto) {
            return false;
        }
        for (const float u : {a, a - margin, a + margin}) {
            if (Floor(u, floor) && floor < ground - 1.0f) {
                return true;
            }
        }
        return false;
    }
};

// A part's frame placed where that part is (parts of one kind share their frames, placed again for each draw).
void PlaceFrame(CFrame *frame, CMapParts &part) {
    frame->SetPosition(part.pos);
    frame->SetRotation(part.rotation.x, part.rotation.y, part.rotation.z);
    frame->SetScale(part.scale);
}

const void *BuiltBlock(CFrame *frame) {
    return FishingFrameBlock(frame);
}

// Each frame of a tree, with its world matrix.
template <class F>
void EachFrame(CFrame *frame, F &f) {
    for (; frame != nullptr; frame = frame->brother) {
        sceVu0FMATRIX world;
        frame->GetLWMatrix(world);
        f(frame, world);
        EachFrame(frame->child, f);
    }
}

std::vector<uint32_t> StripTriangles(const render::Draw3DVisual &visual);
void RegrowPondGrass(render::Draw3DVisual &built, std::vector<uint32_t> triangles, const float (*world)[4]);

// The pond's models as built, before any cut: put back before cutting again. Keyed by the built block or the
// collision, each checked to be still the pond's before it is written to (a town loaded again has new ones).
struct BuiltCopy {
    render::Draw3DVisual            *visual = nullptr;
    std::vector<gfx::Vertex3D>       vertices;
    std::vector<render::Draw3DStrip> strips;
    std::vector<uint32_t>            indices;                // its triangles as built, when it was carved anew
    gfx::MeshHandle                  carved = gfx::kNullMesh; // the carved mesh it draws instead of its own (freed then)
    float                            cut = 0.0f;             // SumY of the vertices once cut: a town built again has them as built
};
struct CollisionCopy {
    std::vector<CCPolyBox>            polys;
    std::vector<std::array<float, 4>> vertices;
};
std::unordered_map<const void *, BuiltCopy>        g_pond_built;
std::unordered_map<CCollisionMDT *, CollisionCopy> g_pond_collision;
std::string                                        g_pond_key = "none";

float SumY(const std::vector<gfx::Vertex3D> &vertices) {
    float sum = 0.0f;
    for (const gfx::Vertex3D &vertex : vertices) {
        sum += vertex.position[1];
    }
    return sum;
}

// Whether a cut pond was built again since (the town loaded again): its vertices are as built, not as cut.
bool PondsBuiltAgain() {
    return std::ranges::any_of(g_pond_built, [](const auto &entry) {
        const render::Draw3DVisual *now = render::Draw3DFindVisual(entry.first);
        return now != entry.second.visual || SumY(now->vertices) != entry.second.cut;
    });
}

// Every frame of a pond whose vertices a cut changes: its models and collisions; or its water sheet (ripple model).
template <class F>
void EachPondFrame(CMapParts &pond, F f, bool water = false) {
    const std::array<CFrame *, 6> banks = {pond.frame[0], pond.frame[1], pond.frame[2], pond.frame[3], pond.collision_frame, pond.camera_frame};
    for (CFrame *top : water ? std::array<CFrame *, 6>{pond.ripple_frame} : banks) {
        if (top != nullptr) {
            PlaceFrame(top, pond);
            EachFrame(top, f);
        }
    }
}

// A river piece's cross-section at the edge it shares with the pond.
Channel Section(CMapParts &river, Channel c) {
    std::map<float, float> lowest;
    if (river.frame[0] != nullptr) { // its finest model
        PlaceFrame(river.frame[0], river);
        auto take = [&](CFrame *frame, sceVu0FMATRIX world) {
            const render::Draw3DVisual *built = BuiltBlock(frame) != nullptr ? render::Draw3DFindVisual(BuiltBlock(frame)) : nullptr;
            for (std::size_t i = 0; built != nullptr && i < built->vertices.size(); i++) {
                const float  *p = built->vertices[i].position;
                sceVu0FVECTOR at = {p[0], p[1], p[2], 1.0f};
                sceVu0ApplyMatrix(at, world, at);
                const float t = (at[0] - c.edge[0]) * c.in[0] + (at[2] - c.edge[1]) * c.in[1];
                if (t >= -6.0f && t <= 2.0f) {
                    const float u = std::round(2.0f * ((at[0] - c.edge[0]) * c.side[0] + (at[2] - c.edge[1]) * c.side[1])) * 0.5f;
                    auto [it, fresh] = lowest.try_emplace(u, at[1]);
                    it->second = std::min(it->second, at[1]);
                }
            }
        };
        EachFrame(static_cast<CFrame *>(river.frame[0]), take);
    }
    c.section.assign(lowest.begin(), lowest.end());
    return c;
}

void PutBack(CEditGround *ground) {
    std::vector<const void *>    built_still;
    std::vector<CCollisionMDT *> collision_still;
    for (CMapParts &part : ground->parts) {
        if (part.handle >= 0 && part.subtype == MAP_PARTS_SUBTYPE_LAKE) {
            auto still = [&](CFrame *frame, sceVu0FMATRIX) {
                if (const void *block = BuiltBlock(frame); block != nullptr) {
                    built_still.push_back(block);
                }
                int count = 0;
                if (frame->collision != nullptr && frame->collision->GetVertexAddress(&count) != nullptr) {
                    collision_still.push_back(static_cast<CCollisionMDT *>(frame->collision));
                }
            };
            EachPondFrame(part, still);
            EachPondFrame(part, still, true);
        }
    }
    for (auto &[block, copy] : g_pond_built) {
        render::Draw3DVisual *now = render::Draw3DFindVisual(block);
        if (now == nullptr || now != copy.visual || !std::ranges::contains(built_still, block) || SumY(now->vertices) != copy.cut) {
            continue; // built again: the engine has let go of what was cut (a carved mesh with it; its slot may be another's now)
        }
        if (copy.carved != gfx::kNullMesh) {
            if (now->mesh != copy.carved) {
                continue;
            }
            const gfx::MeshHandle own = gfx::CreateMesh(copy.vertices, copy.indices);
            if (own == gfx::kNullMesh) {
                continue; // keeps the carved one rather than none
            }
            gfx::DestroyMesh(copy.carved);
            now->mesh = own;
            now->strips = copy.strips;
            now->vertices = copy.vertices;
            render::Draw3DInvalidateStripRuns(*now);
            RegrowPondGrass(*now, copy.indices, nullptr);
        } else if (now->vertices.size() == copy.vertices.size()) {
            now->vertices = copy.vertices;
            if (now->mesh != gfx::kNullMesh) {
                gfx::UpdateMeshVertices(now->mesh, 0, now->vertices);
            }
            RegrowPondGrass(*now, StripTriangles(*now), nullptr);
        }
    }
    for (auto &[collision, copy] : g_pond_collision) {
        int count = 0;
        if (std::ranges::contains(collision_still, collision) && collision->mesh_count == static_cast<int>(copy.polys.size())) {
            std::ranges::copy(copy.polys, collision->mesh);
            sceVu0FVECTOR *vertex = collision->GetVertexAddress(&count);
            for (int i = 0; i < count && i < static_cast<int>(copy.vertices.size()); i++) {
                std::ranges::copy(copy.vertices[i], vertex[i]);
            }
            collision->CreateBBox();
        }
    }
    g_pond_built.clear();
    g_pond_collision.clear();
}

// How much brighter Norune's pond dirt is drawn at this height of the pond's own (rim 0, water -13, floor -42, its
// fence above 3): the ground's dirt at the top, its own darker wet earth toward the water. At least 129 of 128, which
// marks a model as done (BlendPonds).
std::uint8_t PondColour(float y, int channel) {
    constexpr float kTop[3] = {1.45f, 1.47f, 1.53f}; // the ground's dirt over the pond's, as measured on screen
    const float     t = y > 3.0f ? 0.0f : std::clamp((y + 14.0f) / 12.0f, 0.0f, 1.0f);
    const float     gain = std::max(1.01f, 1.0f + t * t * (3.0f - 2.0f * t) * (kTop[channel] - 1.0f));
    return static_cast<std::uint8_t>(std::min(255.0f, std::round(128.0f * gain)));
}

// The triangles of Norune's dug ground models as they were built (the engine lets go of them once they are on the
// GPU): kept by FishingVisualBuilt, keyed by the visual (built again in the same place, it is kept again).
std::unordered_map<const render::Draw3DVisual *, std::vector<uint32_t>> g_ground_triangles;

// A built model's triangles; empty when they were not kept or no longer fit it.
std::vector<uint32_t> StripTriangles(const render::Draw3DVisual &visual) {
    const auto it = g_ground_triangles.find(&visual);
    if (it == g_ground_triangles.end() || it->second.size() % 3 != 0 || visual.strips.empty() ||
        visual.strips.back().first_index + visual.strips.back().index_count != it->second.size() ||
        std::ranges::any_of(it->second, [&](uint32_t i) { return i >= visual.vertices.size(); })) {
        return {};
    }
    return it->second;
}

// Grows a pond model's grass again from its shape now (`triangles`: its triangle list), none on the dirt strips laid
// over its rim and none at or under the water (with `world`, its transform; nullptr: as built, all of it). Nothing
// without the Modern Grass & Relief mod: patches\with\Modern Grass & Relief fills it in.
void RegrowPondGrass(render::Draw3DVisual &built, std::vector<uint32_t> triangles, const float (*world)[4]) {
    (void)built, (void)triangles, (void)world;
}

// Carves one model of the pond along its channels, as if it had been made that way: its ground near a channel is cut
// into small triangles and lowered into the trench, those lowered are lit for their new slope, and what stood over the
// trench (the fence) is taken away. The carved mesh replaces the model's own; PutBack builds that again. False when the
// model's triangles cannot be known (then only its vertices are moved).
bool CarveModel(render::Draw3DVisual &built, sceVu0FMATRIX world, const std::vector<Channel> &channels, BuiltCopy &copy) {
    std::vector<uint32_t> indices = StripTriangles(built);
    if (indices.empty() || std::fabs(world[1][1]) < 1e-4f) {
        return false;
    }
    auto to_world = [&](const float *p, sceVu0FVECTOR at) {
        sceVu0FVECTOR local = {p[0], p[1], p[2], 1.0f};
        sceVu0ApplyMatrix(at, world, local);
    };
    // The pond's ground square (world): its middle and half its width, for the fade at its edge (below).
    float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
    for (const render::Draw3DStrip &strip : built.strips) {
        for (uint32_t i = strip.first_index; strip.texture_name == "e01b15" && i < strip.first_index + strip.index_count; i++) {
            sceVu0FVECTOR at;
            to_world(built.vertices[indices[i]].position, at);
            lo[0] = std::min(lo[0], at[0]), lo[1] = std::min(lo[1], at[2]), hi[0] = std::max(hi[0], at[0]), hi[1] = std::max(hi[1], at[2]);
        }
    }
    const float centre[2] = {(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f}, outer = std::max(hi[0] - lo[0], hi[1] - lo[1]) * 0.5f;
    auto        in_from_edge = [&](const float *at) { return outer - std::max(std::fabs(at[0] - centre[0]), std::fabs(at[2] - centre[1])); };
    // Whether a triangle (world corners) needs cutting small: near a channel (its trench, banks and the rim the river's
    // square holds), or in the band along the pond's edge where its dirt fades into the ground's.
    auto near = [&](const std::array<std::array<float, 4>, 3> &w) {
        if (std::min({in_from_edge(w[0].data()), in_from_edge(w[1].data()), in_from_edge(w[2].data())}) < kEdge) {
            return true;
        }
        for (const Channel &c : channels) {
            const float half = std::max(std::fabs(c.section.front().first), std::fabs(c.section.back().first)) + 4.0f;
            float       t[3], u[3];
            for (int k = 0; k < 3; k++) {
                t[k] = c.Along(w[k][0], w[k][2]);
                u[k] = c.Across(w[k][0], w[k][2]);
            }
            if (std::max({t[0], t[1], t[2]}) >= -kOverlap - 4.0f && std::min({t[0], t[1], t[2]}) <= kInto + 4.0f &&
                std::max({u[0], u[1], u[2]}) >= -half && std::min({u[0], u[1], u[2]}) <= half) {
                return true;
            }
        }
        return false;
    };
    auto corners = [&](uint32_t a, uint32_t b, uint32_t c) {
        std::array<std::array<float, 4>, 3> w{};
        to_world(built.vertices[a].position, w[0].data());
        to_world(built.vertices[b].position, w[1].data());
        to_world(built.vertices[c].position, w[2].data());
        return w;
    };
    // One number of pieces per edge for every triangle cut, so two triangles sharing an edge cut it alike (no cracks).
    float longest = 0.0f;
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        if (const auto w = corners(indices[i], indices[i + 1], indices[i + 2]); near(w)) {
            for (int k = 0; k < 3; k++) {
                const auto &p = w[k], &q = w[(k + 1) % 3];
                longest = std::max(longest, std::hypot(p[0] - q[0], p[1] - q[1], p[2] - q[2]));
            }
        }
    }
    const int pieces = std::clamp(static_cast<int>(std::ceil(longest / kFine)), 1, 12);

    std::vector<gfx::Vertex3D>       vertices = built.vertices;
    std::vector<render::Draw3DStrip> strips = built.strips;
    std::vector<uint32_t>            carved;
    std::vector<char>                moved(vertices.size(), 0); // 1: in a carved triangle, so it may go down
    std::map<std::tuple<std::size_t, int, int, int, int, int>, uint32_t> made;
    auto mix = [&](std::size_t strip, uint32_t a, uint32_t b, uint32_t c, int i, int j) -> uint32_t { // grid point (i, j) of pieces
        const int k = pieces - i - j;
        if (i == pieces) return a;
        if (j == pieces) return b;
        if (k == pieces) return c;
        const float  fa = static_cast<float>(i) / pieces, fb = static_cast<float>(j) / pieces, fc = static_cast<float>(k) / pieces;
        gfx::Vertex3D v = {};
        const gfx::Vertex3D &va = vertices[a], &vb = vertices[b], &vc = vertices[c];
        for (int n = 0; n < 3; n++) {
            v.position[n] = va.position[n] * fa + vb.position[n] * fb + vc.position[n] * fc;
            v.normal[n] = va.normal[n] * fa + vb.normal[n] * fb + vc.normal[n] * fc;
        }
        for (int n = 0; n < 2; n++) {
            v.uv[n] = va.uv[n] * fa + vb.uv[n] * fb + vc.uv[n] * fc;
        }
        for (int n = 0; n < 4; n++) {
            v.color[n] = static_cast<std::uint8_t>(std::lround(va.color[n] * fa + vb.color[n] * fb + vc.color[n] * fc));
        }
        const auto key = std::make_tuple(strip, static_cast<int>(std::lround(v.position[0] * 64.0f)), static_cast<int>(std::lround(v.position[1] * 64.0f)),
                                         static_cast<int>(std::lround(v.position[2] * 64.0f)), static_cast<int>(std::lround(v.uv[0] * 4096.0f)),
                                         static_cast<int>(std::lround(v.uv[1] * 4096.0f)));
        if (auto it = made.find(key); it != made.end()) {
            return it->second;
        }
        vertices.push_back(v);
        moved.push_back(1);
        return made[key] = static_cast<uint32_t>(vertices.size() - 1);
    };
    for (std::size_t s = 0; s < strips.size(); s++) {
        render::Draw3DStrip &strip = strips[s];
        const uint32_t       from = strip.first_index, to = strip.first_index + strip.index_count;
        const bool           ground = strip.texture_name == "e01b15";
        strip.first_index = static_cast<uint32_t>(carved.size());
        for (uint32_t i = from; i + 2 < to; i += 3) {
            const uint32_t a = indices[i], b = indices[i + 1], c = indices[i + 2];
            const auto     w = corners(a, b, c);
            if (!ground) { // the fence: gone over the trench
                // Corners, edge middles and centre: a long board spanning the trench has its corners and centre on the banks.
                auto over = [&](float x, float z) {
                    return std::ranges::any_of(channels, [&](const Channel &ch) { return ch.InTrench(x, z, 14.0f); });
                };
                bool hit = over((w[0][0] + w[1][0] + w[2][0]) / 3.0f, (w[0][2] + w[1][2] + w[2][2]) / 3.0f);
                for (int k = 0; k < 3 && !hit; k++) {
                    const auto &p = w[k], &q = w[(k + 1) % 3];
                    hit = over(p[0], p[2]) || over((p[0] + q[0]) * 0.5f, (p[2] + q[2]) * 0.5f);
                }
                if (!hit) {
                    carved.insert(carved.end(), {a, b, c});
                }
                continue;
            }
            if (!near(w)) {
                carved.insert(carved.end(), {a, b, c});
                continue;
            }
            moved[a] = moved[b] = moved[c] = 1;
            // Rows of the triangle's grid, each pair of rows a strip of small triangles wound as the big one.
            for (int i0 = 0; i0 < pieces; i0++) {
                for (int j0 = 0; j0 < pieces - i0; j0++) {
                    const uint32_t p = mix(s, a, b, c, pieces - i0 - j0, j0), q = mix(s, a, b, c, pieces - i0 - j0 - 1, j0 + 1),
                                   r = mix(s, a, b, c, pieces - i0 - j0 - 1, j0);
                    carved.insert(carved.end(), {p, q, r});
                    if (j0 + 1 < pieces - i0) {
                        const uint32_t t = mix(s, a, b, c, pieces - i0 - j0 - 2, j0 + 1);
                        carved.insert(carved.end(), {q, t, r});
                    }
                }
            }
        }
        strip.index_count = static_cast<uint32_t>(carved.size()) - strip.first_index;
    }
    // Down into the trench, in the model's own units.
    std::vector<char>  lowered(vertices.size(), 0);
    std::vector<float> drop(vertices.size(), 0.0f); // how far down it went, in world units
    for (std::size_t v = 0; v < vertices.size(); v++) {
        if (!moved[v]) {
            continue;
        }
        sceVu0FVECTOR at;
        to_world(vertices[v].position, at);
        float y = at[1];
        for (const Channel &c : channels) {
            y = std::min(y, c.Cut(at[0], at[1], at[2]));
        }
        if (y < at[1] - 1e-3f) {
            vertices[v].position[1] += (y - at[1]) / world[1][1];
            lowered[v] = 1;
            drop[v] = at[1] - y;
        }
    }
    // Lit for the slope it has now: the faces round each lowered vertex, turned the way its old light faced.
    std::vector<std::array<float, 3>> facing(vertices.size(), {0.0f, 0.0f, 0.0f});
    for (std::size_t i = 0; i + 2 < carved.size(); i += 3) {
        const uint32_t a = carved[i], b = carved[i + 1], c = carved[i + 2];
        if (!lowered[a] && !lowered[b] && !lowered[c]) {
            continue;
        }
        const float *pa = vertices[a].position, *pb = vertices[b].position, *pc = vertices[c].position;
        const float  e1[3] = {pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]}, e2[3] = {pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2]};
        float        n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        const float *old = vertices[a].normal;
        if (n[0] * (old[0] + vertices[b].normal[0] + vertices[c].normal[0]) + n[1] * (old[1] + vertices[b].normal[1] + vertices[c].normal[1]) +
                n[2] * (old[2] + vertices[b].normal[2] + vertices[c].normal[2]) <
            0.0f) {
            n[0] = -n[0], n[1] = -n[1], n[2] = -n[2];
        }
        for (const uint32_t v : {a, b, c}) {
            for (int k = 0; k < 3; k++) {
                facing[v][k] += n[k];
            }
        }
    }
    for (std::size_t v = 0; v < vertices.size(); v++) {
        const auto &n = facing[v];
        if (const float length = std::hypot(n[0], n[1], n[2]); lowered[v] && length > 1e-6f) {
            for (int k = 0; k < 3; k++) {
                vertices[v].normal[k] = n[k] / length;
            }
        }
        if (lowered[v]) { // BlendPonds' colour for the height it has now; dry dirt taken under the water darkens as wet earth
            const float y = vertices[v].position[1];
            const float wet = 1.0f - 0.5f * std::clamp((drop[v] - 4.0f) / 20.0f, 0.0f, 1.0f) * std::clamp((-13.0f - y) / 6.0f, 0.0f, 1.0f);
            for (int k = 0; k < 3; k++) {
                const float dry = built.vertex_colour ? PondColour(y, k) : 128.0f;
                vertices[v].color[k] = static_cast<std::uint8_t>(std::lround(dry * wet));
            }
        }
    }
    built.vertex_colour = true;
    // The ground's plain dirt laid over the pond's rim at its outer edge, fading into the pond's own rocky dirt kEdge in
    // (as the engine blends forest soils: a ground transition strip, drawn over the ground by its vertices' alpha), so the
    // pond sits in the ground rather than on a square of other dirt. The plain dirt is a smooth spot of the dirt picture
    // the colour of a river's flat bank, which is the ground's dirt colour (the bank's own spot is see-through, alpha 0).
    const std::size_t ground_strips = strips.size();
    for (std::size_t s = 0; s < ground_strips && outer > kEdge; s++) {
        if (strips[s].texture_name != "e01b15") {
            continue;
        }
        render::Draw3DStrip over = strips[s];
        over.first_index = static_cast<uint32_t>(carved.size());
        over.ground_transition = true;
        for (uint32_t i = strips[s].first_index; i + 2 < strips[s].first_index + strips[s].index_count; i += 3) {
            std::array<gfx::Vertex3D, 3> corner;
            bool                         shows = false;
            for (int k = 0; k < 3; k++) {
                corner[k] = vertices[carved[i + k]];
                sceVu0FVECTOR at;
                to_world(corner[k].position, at);
                float edge = in_from_edge(at);
                for (const Channel &c : channels) { // along a river the pond shows from under the river's square on
                    if (std::fabs(c.Across(at[0], at[2])) < c.half && c.Along(at[0], at[2]) > -kOverlap) {
                        edge = std::min(edge, std::max(0.0f, c.Along(at[0], at[2])));
                    }
                }
                // Plain dirt, lit flat as the ground is, right at the edge; further in only on the rim's top (its slope
                // keeps its rock), fading out kEdge in.
                const float k1 = std::clamp(edge / kEdge, 0.0f, 1.0f), out = 1.0f - k1 * k1 * (3.0f - 2.0f * k1);
                const float top = std::clamp((corner[k].position[1] + 4.0f) / 3.0f, 0.0f, 1.0f) *
                                  std::clamp((corner[k].normal[1] - 0.6f) / 0.25f, 0.0f, 1.0f);
                const float blend = out * std::max(top, std::clamp(1.0f - edge / 12.0f, 0.0f, 1.0f) * std::clamp((corner[k].position[1] + 8.0f) / 3.0f, 0.0f, 1.0f)); // not down a river's trench
                corner[k].uv[0] = 0.3105f, corner[k].uv[1] = 0.1543f;
                corner[k].position[1] += 0.02f / world[1][1];
                corner[k].color[0] = corner[k].color[1] = corner[k].color[2] = 0x80;
                corner[k].color[3] = static_cast<std::uint8_t>(std::lround(0x80 * blend));
                for (int n = 0; n < 3; n++) {
                    corner[k].normal[n] *= k1;
                }
                corner[k].normal[1] += 1.0f - k1;
                if (const float length = std::hypot(corner[k].normal[0], corner[k].normal[1], corner[k].normal[2]); length > 1e-6f) {
                    for (int n = 0; n < 3; n++) {
                        corner[k].normal[n] /= length;
                    }
                }
                shows = shows || blend > 0.0f;
            }
            if (shows) {
                const auto first = static_cast<uint32_t>(vertices.size());
                vertices.insert(vertices.end(), corner.begin(), corner.end());
                carved.insert(carved.end(), {first, first + 1, first + 2});
            }
        }
        over.index_count = static_cast<uint32_t>(carved.size()) - over.first_index;
        if (over.index_count > 0) {
            strips.push_back(over);
        }
    }
    const gfx::MeshHandle mesh = gfx::CreateMesh(vertices, carved);
    if (mesh == gfx::kNullMesh) {
        return false;
    }
    copy.indices = std::move(indices);
    copy.carved = mesh;
    if (built.mesh != gfx::kNullMesh) {
        gfx::DestroyMesh(built.mesh);
    }
    built.mesh = mesh;
    built.vertices = std::move(vertices);
    built.strips = std::move(strips);
    render::Draw3DInvalidateStripRuns(built);
    RegrowPondGrass(built, std::move(carved), world);
    return true;
}

// Lowers one pond's models and collisions along its channels.
void CutPond(CMapParts &pond, const std::vector<Channel> &channels) {
    auto cut = [&](sceVu0FMATRIX world, float *p) { // a local point, lowered in place
        sceVu0FVECTOR at = {p[0], p[1], p[2], 1.0f};
        sceVu0ApplyMatrix(at, world, at);
        float y = at[1];
        for (const Channel &c : channels) {
            y = std::min(y, c.Cut(at[0], at[1], at[2]));
        }
        if (y < at[1] && std::fabs(world[1][1]) > 1e-4f) {
            p[1] += (y - at[1]) / world[1][1];
        }
    };
    EachPondFrame(pond, [&](CFrame *frame, sceVu0FMATRIX world) {
        if (const void *block = BuiltBlock(frame); block != nullptr && !g_pond_built.contains(block)) {
            if (render::Draw3DVisual *built = render::Draw3DFindVisual(block); built != nullptr) {
                BuiltCopy &copy = g_pond_built[block] = {built, built->vertices, built->strips};
                if (!CarveModel(*built, world, channels, copy)) {
                    for (gfx::Vertex3D &vertex : built->vertices) {
                        cut(world, vertex.position);
                    }
                    if (built->mesh != gfx::kNullMesh) {
                        gfx::UpdateMeshVertices(built->mesh, 0, built->vertices);
                    }
                    RegrowPondGrass(*built, StripTriangles(*built), world);
                }
                if (std::getenv("KZ_FISHING_LOG") != nullptr) {
                    std::fprintf(stderr, "fishing:   pond model %.32s: %s, %zu vertices\n", frame->name,
                                 copy.carved != gfx::kNullMesh ? "carved" : "moved", built->vertices.size());
                }
            }
        }
        int            count = 0;
        sceVu0FVECTOR *vertex = frame->collision != nullptr ? frame->collision->GetVertexAddress(&count) : nullptr;
        auto          *collision = static_cast<CCollisionMDT *>(frame->collision);
        if (vertex == nullptr || g_pond_collision.contains(collision) || channels.empty()) {
            return; // GetVertexAddress: only an MDT collision has vertices
        }
        CollisionCopy &copy = g_pond_collision[collision];
        copy.polys.assign(collision->mesh, collision->mesh + collision->mesh_count);
        for (int i = 0; i < count; i++) {
            copy.vertices.push_back({vertex[i][0], vertex[i][1], vertex[i][2], vertex[i][3]});
            cut(world, vertex[i]);
        }
        for (int i = 0; i < collision->mesh_count; i++) {
            CCPolyBox &box = collision->mesh[i];
            for (auto &corner : box.poly.vertex) {
                cut(world, corner);
            }
            for (int k = 0; k < 3; k++) {
                box.box.min[k] = std::min({box.poly.vertex[0][k], box.poly.vertex[1][k], box.poly.vertex[2][k]});
                box.box.max[k] = std::max({box.poly.vertex[0][k], box.poly.vertex[1][k], box.poly.vertex[2][k]});
            }
            PlaneNormal(box.poly.normal, box.poly.vertex[0], box.poly.vertex[1], box.poly.vertex[2]);
        }
        collision->CreateBBox();
    });
    // The pond's own ripple sheet lies above the water the river shares with it and shows a raised edge across the
    // channel: it goes down out of sight (the shared water below still ripples).
    EachPondFrame(
        pond,
        [&](CFrame *frame, sceVu0FMATRIX world) {
            const void           *block = BuiltBlock(frame);
            if (channels.empty()) {
                return; // no river: its water stays as it is
            }
            render::Draw3DVisual *built = block != nullptr && !g_pond_built.contains(block) ? render::Draw3DFindVisual(block) : nullptr;
            if (built == nullptr || std::fabs(world[1][1]) < 1e-4f) {
                return;
            }
            g_pond_built[block] = {built, built->vertices, built->strips};
            for (gfx::Vertex3D &vertex : built->vertices) {
                vertex.position[1] -= 200.0f / world[1][1];
            }
            if (built->mesh != gfx::kNullMesh) {
                gfx::UpdateMeshVertices(built->mesh, 0, built->vertices);
            }
        },
        true);
    for (auto &[block, copy] : g_pond_built) {
        copy.cut = SumY(copy.visual->vertices);
    }
}

// Norune's pond is drawn from a darker, rockier corner of the dirt picture (e01b15) than its rivers, roads and ground:
// brightened to the ground's dirt at the top, fading back to its own darker wet earth toward the water, in each pond
// model as built (once: a model done already has its colour off 128).
void BlendPonds(CEditGround *ground) {
    if (MapNo != 0) {
        return;
    }
    auto blend = [](CFrame *frame, sceVu0FMATRIX) {
        const void           *block = BuiltBlock(frame);
        render::Draw3DVisual *built = block != nullptr ? render::Draw3DFindVisual(block) : nullptr;
        if (built == nullptr || built->vertices.empty() || built->vertices[0].color[0] != 128 ||
            std::ranges::none_of(built->strips, [](const render::Draw3DStrip &strip) { return strip.texture_name == "e01b15"; })) {
            return;
        }
        for (gfx::Vertex3D &vertex : built->vertices) {
            for (int c = 0; c < 3; c++) {
                vertex.color[c] = PondColour(vertex.position[1], c);
            }
        }
        built->vertex_colour = true;
        if (built->mesh != gfx::kNullMesh) {
            gfx::UpdateMeshVertices(built->mesh, 0, built->vertices);
        }
    };
    for (CMapParts &part : ground->parts) {
        if (part.handle >= 0 && part.subtype == MAP_PARTS_SUBTYPE_LAKE) {
            for (CFrame *top : part.frame) {
                if (top != nullptr) {
                    EachFrame(top, blend);
                }
            }
        }
    }
}

} // namespace

// editground.cpp: a pond placed or taken away. The river pieces round it take their shape again: they open into a
// pond beside them (bridges and what stands on a river keep theirs: reshaping takes those off).
void FishingRiversRound(CEditGround *ground, float x, float y, float z, int width, int height) {
    const int area_no = ground->GetAreaCode(x, y, z);
    if (area_no < 0 || area_no >= 4 || ground->areas[area_no] == nullptr) {
        return;
    }
    CEditArea  *area = ground->areas[area_no];
    CVector3_i_ cell{};
    area->GetPos(&cell, x, y, z);
    for (int i = -1; i <= width; i++) {
        for (int j = -1; j <= height; j++) {
            const int dx = i - (width >> 1), dz = j - (height >> 1);
            if ((i < 0 || i >= width) != (j < 0 || j >= height) && area->GetPartsExtra(cell.x + dx, cell.z + dz) == MAP_PARTS_SUBTYPE_RIVER) {
                ground->SetRiverParts(x, y, z, dx, dz);
            }
        }
    }
}

// editground.cpp, each draw of the Georama ground: the ponds are cut where rivers meet them (again when that changes).
void FishingJoinWater(CEditGround *ground) {
    struct Meet {
        CMapParts *pond;
        CMapParts *river;
        Channel    channel;
    };
    std::string       key;
    std::vector<Meet> meets;
    for (CMapParts &pond : ground->parts) {
        if (pond.handle < 0 || pond.subtype != MAP_PARTS_SUBTYPE_LAKE || pond.area < 0 || pond.area >= 4 || ground->areas[pond.area] == nullptr) {
            continue;
        }
        CEditArea  *area = ground->areas[pond.area];
        const float unit = area->GetUnitSize();
        float       at[4];
        pond.GetPosition(at);
        CVector3_i_ centre{};
        area->GetPos(&centre, at[0] + 1.0f, at[1], at[2] + 1.0f);
        const int width = pond.GetWidth(), height = pond.GetHeight();
        const int left = centre.x - (width >> 1), top = centre.z - (height >> 1);
        key += std::format("p{}:{}:{}:{}:{}:{};", &pond - ground->parts, left, top, width, height, pond.rot_y);
        for (int i = -1; i <= width; i++) {
            for (int j = -1; j <= height; j++) {
                if ((i < 0 || i >= width) == (j < 0 || j >= height) || !RiverKind(area->GetPartsExtra(left + i, top + j))) {
                    continue;
                }
                const int id = area->GetPartsID(left + i, top + j);
                if (id < 0 || id >= 128 || ground->parts[id].handle < 0) {
                    continue;
                }
                CMapParts &river = ground->parts[id];
                key += std::format("r{}:{}:{}:{};", left + i, top + j, river.handle, river.rot_y);
                // The edge they share: the river cell's side toward the pond.
                CVector3_f_ corner{};
                area->GetPos(&corner, left + i, 0, top + j); // the cell's lowest corner
                Channel c{};
                c.in[0] = i < 0 ? 1.0f : i >= width ? -1.0f : 0.0f;
                c.in[1] = j < 0 ? 1.0f : j >= height ? -1.0f : 0.0f;
                c.side[0] = -c.in[1];
                c.side[1] = c.in[0];
                c.edge[0] = corner.x + unit * (c.in[0] > 0 ? 1.0f : c.in[0] < 0 ? 0.0f : 0.5f);
                c.edge[1] = corner.z + unit * (c.in[1] > 0 ? 1.0f : c.in[1] < 0 ? 0.0f : 0.5f);
                c.ground = at[1];
                c.half = unit * 0.5f;
                meets.push_back({&pond, &river, c});
            }
        }
    }
    BlendPonds(ground);
    if (key == g_pond_key && !PondsBuiltAgain()) {
        return;
    }
    g_pond_key = key;
    PutBack(ground);
    std::vector<std::pair<CMapParts *, std::vector<Channel>>> cuts;
    for (Meet &m : meets) {
        Channel c = Section(*m.river, m.channel);
        if (c.section.size() < 2) {
            continue;
        }
        auto pond = std::ranges::find(cuts, m.pond, &std::pair<CMapParts *, std::vector<Channel>>::first);
        if (pond == cuts.end()) {
            pond = cuts.insert(cuts.end(), {m.pond, {}});
        }
        pond->second.push_back(std::move(c));
    }
    for (CMapParts &part : ground->parts) { // Norune's ponds with no river too: their rim fades into the ground (CarveModel)
        if (MapNo == 0 && part.handle >= 0 && part.subtype == MAP_PARTS_SUBTYPE_LAKE && !std::ranges::contains(cuts, &part, &std::pair<CMapParts *, std::vector<Channel>>::first)) {
            cuts.push_back({&part, {}});
        }
    }
    for (auto &[pond, channels] : cuts) {
        CutPond(*pond, channels);
    }
    if (std::getenv("KZ_FISHING_LOG") != nullptr) {
        std::fprintf(stderr, "fishing: ponds and rivers: %zu meeting(s) (%s)\n", meets.size(), key.c_str());
        for (const auto &[pond, channels] : cuts) {
            for (const Channel &c : channels) {
                std::string section;
                for (const auto &[u, y] : c.section) {
                    section += std::format(" {:g}:{:.1f}", u, y);
                }
                std::fprintf(stderr, "fishing:   channel at %.0f %.0f into %+.0f %+.0f:%s\n", c.edge[0], c.edge[1], c.in[0], c.in[1], section.c_str());
            }
        }
    }
}

} // namespace dc::game

namespace dc::render {
// draw3d_visual.cpp Draw3DFinishVisual, before the model goes to the GPU: the triangles of Norune's dug ground (the
// pond's dirt picture) are kept, so a pond can be carved where a river meets it (game::CarveModel).
void FishingVisualBuilt(const Draw3DVisual &visual) {
    if (!visual.immediate && !visual.indices.empty() &&
        std::ranges::any_of(visual.strips, [](const Draw3DStrip &strip) { return strip.texture_name == "e01b15"; })) {
        game::g_ground_triangles[&visual] = visual.indices;
    }
}
} // namespace dc::render
