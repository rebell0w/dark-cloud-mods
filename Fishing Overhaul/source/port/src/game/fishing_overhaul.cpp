// Fishing Overhaul mod. Hooked fish fight back: a tension meter, runs to steer against, a line that can snap.
// Which fish swim at a spot changes with the time of day (and the weather and season, with those mods on), each
// fishing spot has a rare legend, and a fish guide (triangle at a fishing spot) keeps what you have caught.
// Everything about the fish is data: data\fishing.json changes it (mods\MODDING_GUIDE.md, "Fishing").
// Hooks: game/fishing.cpp (which fish swim), game/ebattle.cpp (the fight, the guide, the catch), game/editloop.cpp
// (drawing). The guide's record lives in the save slot's spare bytes, before Companions of Terra's.

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <string>
#include <vector>

#include "battlemenu/internal.hpp"
#include "data/data_read.hpp"
#include "ebattle.hpp"
#include "edit.hpp"
#include "editloop3.hpp"
#include "fish.hpp"
#include "fishing.hpp"
#include "gamepad.hpp"
#include "localize/localize.hpp"
#include "menu_draw.hpp"
#include "dngstatusdata.hpp"
#include "savedata.hpp"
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

namespace {

using Json = nlohmann::json;
using namespace dc::localize;

constexpr int kBaits = FISH_FOOD_KIND_COUNT; // esa_info's order
constexpr int kMaxFish = 46;                 // the guide's record has room for this many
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
};

struct Spawn {
    int                  fish = -1;
    float                weight = 1;
    std::array<float, 4> time{1, 1, 1, 1};
    std::array<float, 5> weather{1, 1, 1, 1, 1};
    std::array<float, 4> season{1, 1, 1, 1};
};

struct Spot {
    std::string        name;
    int                count = 4;
    int                rain_bonus = 0; // one more fish in the rain
    std::vector<Spawn> fish;
};

struct Rod {
    std::string name;
    int         price = 0;   // fishing points
    float       line = 1.0f; // how much strain the line takes (the first rod's is 1)
    float       reel = 1.0f; // how fast it reels in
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
};

struct Rank {
    std::string name;
    int         kinds = 0; // kinds of fish caught to reach it (more than the guide has: all of them)
};

constexpr int kMaxRods = 8, kMaxLures = 16, kMaxPrizes = 32;

struct Data {
    bool                  fights = true;
    std::vector<FishDef>  fish;
    std::vector<Spot>     spots;
    std::vector<Rod>      rods;
    std::vector<Lure>     lures;
    std::vector<Prize>    prizes;
    std::vector<Rank>     ranks;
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

    constexpr std::array<float, 4> kAny = {1, 1, 1, 1};
    constexpr std::array<float, 5> kClear = {1, 1, 1, 1, 1};
    // FishingLoadFish's odds as weights. Its rare roll (Mardan Garayan 4 in 5, Baron Garayan 1 in 5) is one in
    // 50 by day, 20 in the evening, 35 at night and 25 in the morning: weights by the time of day.
    constexpr std::array<float, 4> kRareHours = {1.0f, 2.5f, 1.4f, 2.0f};
    // spot 0: Norune
    d.spots.push_back({"Norune", 4, 1,
                       {Sp(1, 25, kAny, {1, 1.8f, 1.8f, 1, 1}), Sp(2, 25), Sp(6, 25, {1, 1, .6f, 1.8f}, kClear, {1.6f, 1, 1, .5f}),
                        Sp(7, 25, {1, 1, 2, 1}), Sp(18, 4, {0, .4f, 1, 0}, {1, 3, 3, 1, 1})}});
    // spot 1: Matataki (river)
    d.spots.push_back({"Matataki", 5, 1,
                       {Sp(1, 35), Sp(4, 35, {1, 1, 1, 1.5f}), Sp(9, 10, {1, 1, 1.5f, 1}, {1, 2.5f, 2.5f, 1, 1}),
                        Sp(10, 20, {1, 2, 1, 1}), Sp(19, 4, {0, 0, 0, 1}, kClear, {1, 1, 2, 1})}});
    // spot 2: Matataki (where the Garayans are)
    d.spots.push_back({"Matataki", 5, 1,
                       {Sp(2, 33, {1, 1, 1.8f, 1}), Sp(4, 33), Sp(6, 33, kAny, kClear, {2, 1, 1, .5f}),
                        Sp(5, 1.6f, kRareHours, {1, 2, 2, 1, 1}), Sp(17, 0.4f, kRareHours, {1, 2, 2, 1, 1}),
                        Sp(20, 4, {0, 1, 0, 0}, kClear, {1, 1, 2, 1})}});
    // spot 3: Queens (the sea)
    d.spots.push_back({"Queens", 5, 1,
                       {Sp(0, 20), Sp(3, 20, kAny, {1, 1.5f, 3, 1, 1}), Sp(11, 20, {1.5f, 1, 1, 1}), Sp(12, 20, kAny, kClear, {1, 1.8f, 1, 1}),
                        Sp(13, 20, {1, 1, 2, 1}), Sp(21, 4, {0, 1, 1, 0}, {.3f, 2, 4, 1, 1})}});
    // spot 4: Muska Lacka (the oasis)
    d.spots.push_back({"Muska Lacka", 4, 0,
                       {Sp(14, 40, kAny, {1, 1, 1, 1, 2}), Sp(15, 30, {1.5f, 1, 1, 1}), Sp(16, 30, {1, 1, 2, 1}),
                        Sp(5, 1.6f, kRareHours), Sp(17, 0.4f, kRareHours),
                        Sp(22, 4, {0, 0, 1, 0}, {1, 1, 1, 1, 3}, {1, 2, 1, .5f})}});

    // Tackle: rods are bought with fishing points at the guide; lures come from prizes.
    d.rods = {{"Old Rod", 0, 1.0f, 1.0f}, {"Oak Rod", 400, 1.2f, 1.15f}, {"Steel Rod", 1200, 1.45f, 1.3f},
              {"Master's Rod", 3000, 1.75f, 1.45f}};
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
    d.ranks = {{"Novice", 0}, {"Angler", 3}, {"Skilled Angler", 6}, {"Expert", 10}, {"Master Angler", 15}, {"Living Legend", 999}};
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
                data.rods.push_back({j.value("name", std::string("Rod")), std::clamp(Int(j, "price", 0), 0, 9999),
                                     std::clamp(Num(j, "line", 1.0f), 0.5f, 3.0f), std::clamp(Num(j, "reel", 1.0f), 0.5f, 3.0f)});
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
            data.prizes.push_back(std::move(p));
        }
    }
    if (doc.contains("ranks") && doc["ranks"].is_array() && !doc["ranks"].empty()) {
        data.ranks.clear();
        for (const Json &j : doc["ranks"]) {
            if (j.is_object()) {
                data.ranks.push_back({j.value("name", std::string("?")), std::max(0, Int(j, "kinds", 0))});
            }
        }
    }
}

// The data as fishing.json writes it: KZ_FISHING_EXPORT=<file> writes what the game uses, whole, when it is read.
// The Mod Manager's fishing editor starts from that (mods\Fishing Overhaul\defaults\fishing.json).
double Round(float v) { // 0.2f writes as 0.2, not 0.20000000298
    return std::round(static_cast<double>(v) * 10000.0) / 10000.0;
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
                                           {"fight", Round(f.fight)}, {"legend", f.legend}};
    }
    doc["spots"] = Json::object();
    for (std::size_t n = 0; n < d.spots.size(); n++) {
        const Spot &spot = d.spots[n];
        Json        fish = Json::array();
        for (const Spawn &s : spot.fish) {
            fish.push_back({{"fish", s.fish}, {"weight", Round(s.weight)}, {"time", Keyed(s.time, kTimes, false)},
                            {"weather", Keyed(s.weather, kWeathers, false)}, {"season", Keyed(s.season, kSeasons, false)}});
        }
        doc["spots"][std::to_string(n)] = {{"name", spot.name}, {"count", spot.count}, {"rain_bonus", spot.rain_bonus}, {"fish", fish}};
    }
    doc["rods"] = Json::array();
    for (const Rod &r : d.rods) {
        doc["rods"].push_back({{"name", r.name}, {"price", r.price}, {"line", Round(r.line)}, {"reel", Round(r.reel)}});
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
                                 {"rod", p.rod}, {"points", p.points}});
    }
    doc["ranks"] = Json::array();
    for (const Rank &r : d.ranks) {
        doc["ranks"].push_back({{"name", r.name}, {"kinds", r.kinds}});
    }
    return doc;
}

const Data &FishData() {
    static Data data;
    if (data.generation == dc::data::DataReadGeneration()) {
        return data;
    }
    data = Defaults();
    data.generation = dc::data::DataReadGeneration();
    std::vector<std::uint8_t> bytes;
    if (dc::data::DataFileExists("fishing.json") && dc::data::DataReadReadFile("fishing.json", bytes)) {
        try {
            const Json doc = Json::parse(bytes.begin(), bytes.end());
            data.fights = doc.value("fights", data.fights);
            // "fish": {"<number>": {...}}: a fish the game has (0-22) changes, a new number (up to 45) is a new fish.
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
            std::fprintf(stderr, "fishing: fishing.json read (%zu fish, %zu spots, %zu rods, %zu lures, %zu prizes)\n",
                         data.fish.size(), data.spots.size(), data.rods.size(), data.lures.size(), data.prizes.size());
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

float LureOdds(int fish); // the lure on (below)

float Odds(const Spawn &s) {
    float w = s.weight * s.time[TimeNow()] * LureOdds(s.fish);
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

struct GuideRecord {
    char tag[8];
    struct {
        std::uint16_t caught;
        std::uint16_t best_cm; // as the game shows it: size * 10
    } fish[kMaxFish];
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

int Caught(int id) {
    const GuideRecord *r = Rec(false);
    return r != nullptr && id >= 0 && id < kMaxFish ? r->fish[id].caught : 0;
}

// Tackle: the rods and lures you have, and the prizes given. 32 bytes just before the guide's record.
struct TackleRecord {
    char          tag[4];
    std::uint8_t  rod;         // the rod in use
    std::uint8_t  rods_owned;  // a bit per rod (the first is always yours)
    std::uint8_t  lure;        // the lure on, plus one (0: none)
    std::uint8_t  unused;
    std::uint16_t lures_owned; // a bit per lure
    std::uint16_t unused2;
    std::uint32_t prizes;      // a bit per prize given
    std::uint8_t  spare[16];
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
    return i == 0 || (t != nullptr && i >= 0 && i < 8 && (t->rods_owned >> i & 1) != 0);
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

const Rod &RodNow() {
    static const Rod plain{"", 0, 1.0f, 1.0f};
    const Data &d = FishData();
    return d.rods.empty() ? plain : d.rods[RodIndex()];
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

// ---------------------------------------------------------------- the fight

enum FightEnd { kFighting = 0, kLanded = 1, kSnapped = -1, kEscaped = -2 };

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
            f.timer = std::max(25, static_cast<int>((110.0f - 60.0f * std::min(f.strength, 1.2f)) * (0.6f + 0.8f * FightRand(f))));
        }
    }
    const float tired = 0.3f + 0.7f * f.stamina;
    float       pull = f.running ? f.run_power * tired : 0.1f * f.strength * tired;
    const bool  countered = f.running && f.run_dir != 0 && steer * static_cast<float>(f.run_dir) < -0.4f;
    const bool  with_it = f.running && f.run_dir != 0 && steer * static_cast<float>(f.run_dir) > 0.4f;
    if (countered) {
        pull *= 0.45f;
    } else if (with_it) {
        pull *= 1.25f;
    }
    f.pull = pull;
    if (reel) {
        f.tension += 0.026f * pull / f.line_strength - 0.0025f;
        f.line -= 0.003f * f.reel_speed / (0.7f + f.strength) * std::max(0.0f, 1.0f - 1.1f * pull); // big fish come in slowly
    } else { // the line runs out against the drag: a hard run still strains it
        f.tension += (0.75f * pull / f.line_strength - f.tension) * 0.04f;
        f.line += 0.004f * pull;
    }
    f.tension = std::clamp(f.tension, 0.0f, 1.0f);
    if (f.running) { // a fish tires running against a held line, faster when steered against
        f.stamina -= (reel ? 0.0022f : 0.0009f) * (countered ? 1.7f : 1.0f) / (0.4f + f.strength);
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
    return f.line >= kEscape ? kEscaped : kFighting;
}

// ---------------------------------------------------------------- state

int      g_slot[kSlots] = {-1, -1, -1, -1, -1, -1}; // each swimming fish's number in the data
int      g_spot = -1;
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
int      g_tab = 0; // the guide's page: 0 fish, 1 tackle, 2 prizes
int      g_tackle_sel = 0;
int      g_prize_sel = 0;
int      g_prize_top = 0;
std::vector<std::string> g_toasts; // prizes and purchases, shown one at a time at the top
int      g_toast_frames = 0;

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
        n += r->fish[id].caught;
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
        if (p.rod >= 0 && p.rod < kMaxRods) {
            t->rods_owned = static_cast<std::uint8_t>(t->rods_owned | (1u << p.rod));
        }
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

std::string RankName() {
    const int   kinds = KindsCaught(), all = static_cast<int>(GuideList().size());
    std::string name;
    for (const Rank &r : FishData().ranks) { // in order, lowest first
        if (kinds >= std::min(r.kinds, all)) {
            name = r.name;
        }
    }
    return name;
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

void DrawTackle(int kX, int top) {
    const Data &d = FishData();
    const int   rods = static_cast<int>(d.rods.size()), rows = TackleRows();
    g_tackle_sel = std::clamp(g_tackle_sel, 0, std::max(0, rows - 1));
    int  y = top;
    auto row = [&](int i, const std::string &name, const std::string &state, bool yours) {
        const bool sel = i == g_tackle_sel;
        PutText(name, kX + 20, y, sel ? ui::ColorYellow : ui::ColorWhite, 0.68f, yours || sel ? 0x80 : 0x58);
        PutText(state, kX + 150, y + 2, ui::ColorWhite, 0.58f, 0x68);
        y += 21;
    };
    PutText(LocalizeText("fishing.tackle.rods", "Rods"), kX + 4, y, ui::ColorGold, 0.66f);
    y += 22;
    for (int i = 0; i < rods; i++) {
        row(i, d.rods[i].name,
            i == RodIndex() ? LocalizeText("fishing.tackle.state_using", "In use")
            : HasRod(i)     ? LocalizeText("fishing.tackle.state_yours", "Yours")
                            : std::format("{} FP", d.rods[i].price),
            HasRod(i));
    }
    y += 8;
    PutText(LocalizeText("fishing.tackle.lures", "Lures"), kX + 4, y, ui::ColorGold, 0.66f);
    y += 22;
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
        const Rod &r = d.rods[g_tackle_sel];
        PutText(r.name, dx, dy, ui::ColorGold, 0.86f);
        dy += 32;
        line(LocalizeFormat(LocalizeText("fishing.tackle.line", "Line strength:  %1"), {Percent(r.line)}));
        line(LocalizeFormat(LocalizeText("fishing.tackle.reel", "Reel speed:  %1"), {Percent(r.reel)}));
        dy += 10;
        if (g_tackle_sel == RodIndex()) {
            line(LocalizeText("fishing.tackle.using", "You are fishing with it."), ui::ColorYellow);
        } else if (HasRod(g_tackle_sel)) {
            line(LocalizeText("fishing.tackle.use", "{cross} Fish with this rod"), ui::ColorYellow);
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

void DrawGuide();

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
    // The pages: {left} Fish  Tackle  Prizes {right}
    const std::array<std::string, 3> tabs = {LocalizeText("fishing.tab.fish", "Fish"), LocalizeText("fishing.tab.tackle", "Tackle"),
                                             LocalizeText("fishing.tab.prizes", "Prizes")};
    PutText("{left}", kX + 2, kY + 26, ui::ColorWhite, 0.6f, 0x70);
    for (int i = 0; i < 3; i++) {
        PutText(tabs[i], kX + 30 + i * 90, kY + 26, i == g_tab ? ui::ColorYellow : ui::ColorWhite, 0.72f, i == g_tab ? 0x80 : 0x50);
    }
    PutText("{right}", kX + 300, kY + 26, ui::ColorWhite, 0.6f, 0x70);
    if (g_tab != 0) {
        g_tab == 1 ? DrawTackle(kX, kTop) : DrawPrizes(kX, kTop);
        ui::Label(g_tab == 1 ? LocalizeText("fishing.tackle.controls", "{up} {down} Select   {cross} Choose   {left} {right} Page   {circle} Close")
                             : LocalizeText("fishing.prizes.controls", "{up} {down} Select   {left} {right} Page   {circle} Close"),
                  ui::ColorWhite, ui::Alignment::Center, true, 0.66f)
            .Draw(320, kY + 396, 0x80);
        return;
    }
    ui::Label(LocalizeFormat(LocalizeText("fishing.guide.count", "Caught %1 of %2"),
                             {std::to_string(KindsCaught()), std::to_string(list.size())}),
              ui::ColorWhite, ui::Alignment::Right, true, 0.62f)
        .Draw(kX + 560, kY + 28, 0x80);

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
    const GuideRecord  *rec = Rec(false);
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
        field("best", "Biggest", std::format("{}cm", rec != nullptr ? rec->fish[id].best_cm : 0));
        field("points", "Points", std::format("{} - {} FP", f.points_min, f.points_max));
        const char *fight = f.fight < 0.25f ? "Gentle" : f.fight < 0.45f ? "Lively" : f.fight < 0.7f ? "Strong" : "Fierce";
        field("fight", "Fight", LocalizeText(std::string("fishing.fight.") + fight, fight));
    }
    ui::Label(LocalizeText("fishing.guide.controls", "{up} {down} Select   {left} {right} Page   {circle} Close"), ui::ColorWhite,
              ui::Alignment::Center, true, 0.66f)
        .Draw(320, kY + 396, 0x80);
}

void DrawFight() {
    const Data &d = FishData();
    if (g_fight_id < 0 || g_fight_id >= static_cast<int>(d.fish.size())) {
        return;
    }
    const FishDef &f = d.fish[g_fight_id];
    constexpr int  kX = 150, kY = 322, kW = 340;
    ui::TrackerWindow::DrawDark(kX - 12, kY - 8, kW + 24, 106, 0xC0);
    std::string name = Caught(g_fight_id) > 0 ? f.name : (f.legend ? LocalizeText("fishing.fight.huge", "Something huge!") : "???");
    PutText(name, kX, kY, f.legend ? ui::ColorGold : ui::ColorWhite, 0.76f);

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

    std::string hint;
    if (g_fight.running && g_fight.run_dir != 0) {
        hint = g_fight.run_dir > 0 ? LocalizeText("fishing.fight.right", "It runs right!  Steer {left}")
                                   : LocalizeText("fishing.fight.left", "It runs left!  Steer {right}");
    } else if (g_fight.running) {
        hint = LocalizeText("fishing.fight.dive", "It dives!  Ease off when the line strains");
    } else {
        hint = LocalizeText("fishing.fight.reel", "Hold {cross} to reel in");
    }
    PutText(hint, kX, kY + 74, g_fight.running ? ui::ColorYellow : ui::ColorWhite, 0.66f);
}

} // namespace

// ---------------------------------------------------------------- hooks

// fishing.cpp, FishingLoadFish: how many fish swim at this spot now (the game's count without data for the spot).
int FishingSpotCount(int spot, int count) {
    static const bool check = std::getenv("KZ_FISHING_CHECK") != nullptr;
    if (check) {
        static const bool done = (SelfCheck(), true);
        (void)done;
    }
    const Data &d = FishData();
    g_spot = spot;
    std::ranges::fill(g_slot, -1);
    if (spot < 0 || spot >= static_cast<int>(d.spots.size()) || d.spots[spot].fish.empty()) {
        return count;
    }
    const Spot &s = d.spots[spot];
    return std::clamp(s.count + (Wet() ? s.rain_bonus : 0), 1, kSlots);
}

// fishing.cpp: picks the fish for slot `slot` by the spot's odds now. Returns the kind whose model LoadFish loads.
int FishingPickFish(int spot, int slot, int kind) {
    const Data &d = FishData();
    if (slot < 0 || slot >= kSlots) {
        return kind;
    }
    g_slot[slot] = kind;
    if (spot < 0 || spot >= static_cast<int>(d.spots.size()) || d.spots[spot].fish.empty()) {
        return kind;
    }
    const Spot &s = d.spots[spot];
    float       total = 0.0f;
    for (const Spawn &e : s.fish) {
        total += Odds(e);
    }
    if (total <= 0.0f) {
        g_slot[slot] = -1;
        return -1;
    }
    // The game's rand() is the PS2's (up to 2^31 - 1), not the host's RAND_MAX: so take the low 15 bits, right on both.
    float roll = total * static_cast<float>(std::rand() % 32768) / 32768.0f;
    int   id = s.fish.back().fish;
    for (const Spawn &e : s.fish) {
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
    const Lure *lure = LureNow();
    if (lure != nullptr) {
        fish->info.min_fp = static_cast<int>(std::lround(f.points_min * lure->points));
        fish->info.max_fp = static_cast<int>(std::lround(f.points_max * lure->points));
    }
    fish->SetScale();
    if (lure != nullptr && lure->size > 0.0f) { // a heavier lure: the fish that take it are bigger
        fish->size += lure->size * (fish->info.max_size - fish->size);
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
            if (fp < d.rods[i].price) {
                ComMenuSePlay(MENU_SOUND_REFUSE);
                return;
            }
            SaveData->SetFishingPoint(fp - d.rods[i].price);
            t->rods_owned = static_cast<std::uint8_t>(t->rods_owned | (1u << i));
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
} // namespace

bool FishingGuideStand() {
    g_stand_frame = g_frame;
    if (!g_guide) {
        if (GamePad.Down(PAD_TRIANGLE) != 0 && !GuideList().empty()) {
            g_guide = true;
            ComMenuSePlay(MENU_SOUND_CONFIRM);
            GivePrizes(); // one that waited for room in the bag
        }
        return g_guide;
    }
    const int count = g_tab == 0 ? static_cast<int>(GuideList().size())
                      : g_tab == 1 ? TackleRows()
                                   : static_cast<int>(FishData().prizes.size());
    int      &sel = g_tab == 0 ? g_guide_sel : g_tab == 1 ? g_tackle_sel : g_prize_sel;
    if (GamePad.Down(PAD_TRIANGLE | PAD_CIRCLE) != 0) {
        g_guide = false;
        ComMenuSePlay(MENU_SOUND_REFUSE);
    } else if (GamePad.Down(PAD_LEFT | PAD_RIGHT) != 0) {
        g_tab = (g_tab + (GamePad.Down(PAD_LEFT) != 0 ? 2 : 1)) % 3;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    } else if (GamePad.Down(PAD_UP) != 0 && count > 0) {
        sel = (sel + count - 1) % count;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    } else if (GamePad.Down(PAD_DOWN) != 0 && count > 0) {
        sel = (sel + 1) % count;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    } else if (GamePad.Down(PAD_CROSS) != 0 && g_tab == 1) {
        TackleChoose();
    }
    return true;
}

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
        g_fight.line_strength = RodNow().line;
        g_fight.reel_speed = RodNow().reel;
        g_fight.strength = g_fight_id >= 0 && g_fight_id < static_cast<int>(d.fish.size()) && fish != nullptr
                               ? StrengthOf(d.fish[g_fight_id], fish->size)
                               : 0.3f;
        g_fighting = true;
        g_end = kFighting;
        g_fight_frames = 0;
        if (std::getenv("KZ_FISHING_LOG") != nullptr) {
            std::fprintf(stderr, "fishing: fight starts: %s, strength %.2f\n",
                         g_fight_id >= 0 && g_fight_id < static_cast<int>(d.fish.size()) ? d.fish[g_fight_id].name.c_str() : "?",
                         g_fight.strength);
        }
    }
    if (!g_fighting) {
        return 0;
    }
    bool  reel = GamePad.On(PAD_CROSS) != 0;
    float steer = GamePad.GetLXf();
    // KZ_FISHING_AUTOPILOT=careful plays the fight as KZ_FISHING_CHECK's careful angler: to try a fish in the game.
    static const char *autopilot = std::getenv("KZ_FISHING_AUTOPILOT");
    if (autopilot != nullptr && autopilot[0] == 'c') {
        reel = g_fight.tension < 0.72f;
        steer = -static_cast<float>(g_fight.run_dir);
    }
    const FightEnd end = FightStep(g_fight, reel, steer);
    *pull = g_fight.pull;
    ++g_fight_frames;
    if (end == kFighting) {
        return 0;
    }
    if (std::getenv("KZ_FISHING_LOG") != nullptr) {
        std::fprintf(stderr, "fishing: fight ends after %.1f s: %s\n", g_fight_frames / 60.0f,
                     end == kLanded ? "landed" : end == kSnapped ? "line snapped" : "got away");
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

// ebattle.cpp, ED_FISHING_RESULT: the landed fish goes in the guide. size: as the game shows it (cm).
void FishingCaught(int size_cm) {
    const int slot = SlotOf(AngleFish);
    const int id = slot >= 0 ? g_slot[slot] : (AngleFish != nullptr ? AngleFish->fish_kind : -1);
    GuideRecord   *r = Rec(true);
    if (r == nullptr || id < 0 || id >= kMaxFish) {
        return;
    }
    g_banner_new = r->fish[id].caught == 0;
    r->fish[id].caught = static_cast<std::uint16_t>(std::min(65535, r->fish[id].caught + 1));
    r->fish[id].best_cm = static_cast<std::uint16_t>(std::max<int>(r->fish[id].best_cm, std::clamp(size_cm, 0, 65535)));
    g_banner_id = id;
    g_banner_cm = size_cm;
    const Data &d = FishData();
    g_banner_frames = id < static_cast<int>(d.fish.size()) && (d.fish[id].legend || g_banner_new) ? 300 : 0;
    GivePrizes();
}

// editloop.cpp, the town's 2D pass: the guide, the fight, and what just happened.
void FishingOverhaulDraw() {
    g_frame++;
    if (EdMoveCharaInfo.fishing == 0) {
        g_guide = false;
        g_fighting = false;
        g_banner_frames = 0;
        g_end_frames = 0;
        g_toasts.clear();
        g_toast_frames = 0;
        return;
    }
    if (g_guide && g_frame - g_stand_frame <= 2) {
        DrawGuide();
        DrawToasts();
        return;
    }
    g_guide = false;
    if (g_fighting && chara_fishing == ED_FISHING_BATTLE) {
        DrawFight();
    }
    if (g_end_frames > 0) {
        g_end_frames--;
        const char *text = g_end == kSnapped ? "The line snapped!" : g_end == kEscaped ? "It got away..." : nullptr;
        if (text != nullptr) {
            ui::Label(LocalizeText(g_end == kSnapped ? "fishing.snapped" : "fishing.escaped", text), ui::ColorYellow,
                      ui::Alignment::Center, true, 1.0f)
                .Draw(320, 120, std::min(0x80, g_end_frames * 4));
        }
    }
    const Data &d = FishData();
    if (g_banner_frames > 0 && g_banner_id >= 0 && g_banner_id < static_cast<int>(d.fish.size())) {
        g_banner_frames--;
        const FishDef &f = d.fish[g_banner_id];
        const int      alpha = std::min(0x80, g_banner_frames * 4);
        ui::TrackerWindow::DrawDark(170, 380, 300, 62, std::min(0xC0, g_banner_frames * 6));
        PutText(f.legend ? LocalizeFormat(LocalizeText("fishing.banner.legend", "LEGEND!  %1"), {f.name})
                      : LocalizeFormat(LocalizeText("fishing.banner.new", "New in the guide:  %1"), {f.name}),
             184, 388, f.legend ? ui::ColorGold : ui::ColorYellow, 0.8f, alpha);
        PutText(std::format("{}cm", g_banner_cm), 184, 412, ui::ColorWhite, 0.7f, alpha);
    }
    DrawToasts();
    if (chara_fishing == ED_FISHING_STAND && g_frame - g_stand_frame <= 2 && !GuideList().empty()) {
        ui::Label(LocalizeText("fishing.guide.hint", "{triangle} Fish Guide"), ui::ColorWhite, ui::Alignment::Right, true, 0.62f)
            .Draw(622, 422, 0x70);
    }
}

} // namespace dc::game
