// nlohmann comes before the game headers, whose macros it trips on.
#include <nlohmann/json.hpp>

#include "backrooms.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <memory>
#include <numbers>
#include <print>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "audio/mixer.hpp"
#include "audio/pcm.hpp"
#include "audio/stream.hpp"
#include "btactstatus.hpp"
#include "camerafollow.hpp"
#include "collision.hpp"
#include "data/data_read.hpp"
#include "dun/gameloop.hpp"
#include "dungeon.h"
#include "dungeonmap.hpp"
#include "extra_dungeons.hpp"
#include "frame.hpp"
#include "itemdata.hpp"
#include "menu_save.hpp"
#include "monstorunit.hpp"
#include "platform/png_image.hpp"
#include "savedata.hpp"
#include "snd.hpp"
#include "userstatus.hpp"

namespace dc::game {

namespace {

constexpr std::string_view kId = "backrooms";
constexpr int              kPushFrames = 120; // two seconds against the wall per roll
constexpr int              kOdds = 300;
constexpr int              kHumFrames = 90; // then the hum swells for 1.5 s: still pushing, the party clips

// The Backrooms' own supplies, in item slots the game left empty (their tables in datapack/gameplay/items, their
// names in lang/): Almond Water quenches thirst and heals a little, a Royal Ration heals, Moth Jelly cures as
// Mighty Healing does.
constexpr int kAlmondWater = 143;
constexpr int kRoyalRation = 144;
constexpr int kMothJelly = 156;

int  g_push_frames = 0;
int  g_hum_frames = 0; // frames of the warning hum left, 0 when none
bool g_falling = false;

// A fluorescent tube's buzz: 120 Hz and its harmonics with a little square-wave edge and flicker, swelling in
// over the warning and dying away after the clip. 2.4 s, made once.
std::shared_ptr<const audio::PcmTrack> HumTrack() {
    static const std::shared_ptr<const audio::PcmTrack> track = [] {
        auto       hum = std::make_shared<audio::PcmTrack>();
        const int  rate = hum->rate;
        const int  frames = rate * 24 / 10;
        hum->loop = false;
        hum->samples.resize(static_cast<std::size_t>(frames) * 2);
        for (int i = 0; i < frames; i++) {
            const float t = static_cast<float>(i) / rate;
            const float phase = 2.0f * std::numbers::pi_v<float> * 120.0f * t;
            float       wave = 0.5f * std::sin(phase) + 0.25f * std::sin(2 * phase) + 0.15f * std::sin(3 * phase) +
                         0.1f * std::sin(4 * phase) + 0.08f * (std::sin(phase) > 0 ? 1.0f : -1.0f);
            wave *= 0.85f + 0.15f * std::sin(2.0f * std::numbers::pi_v<float> * 7.3f * t); // flicker
            const float swell = std::min(1.0f, t / 1.5f);
            const float tail = std::clamp((2.4f - t) / 0.6f, 0.0f, 1.0f);
            const auto  sample = static_cast<std::int16_t>(std::clamp(wave * swell * swell * tail * 0.32f, -1.0f, 1.0f) * 32767.0f);
            hum->samples[static_cast<std::size_t>(i) * 2] = sample;
            hum->samples[static_cast<std::size_t>(i) * 2 + 1] = sample;
        }
        return hum;
    }();
    return track;
}

// shortcut: leaked on purpose so it outlives the mixer at exit, which keeps a pointer to it.
audio::StreamChannel &HumChannel() {
    static audio::StreamChannel *channel = [] {
        auto *made = new audio::StreamChannel;
        audio::DefaultMixer().AddStreamChannel(made);
        return made;
    }();
    return *channel;
}

void StartHum() {
    audio::StreamChannel &channel = HumChannel();
    channel.Open(HumTrack());
    channel.SetLoop(false);
    channel.SetVolume(1.0f, 1.0f);
    channel.Seek(0);
    channel.Play();
}

void StopHum() {
    g_hum_frames = 0;
    HumChannel().Stop();
}

int Odds() {
    if (const char *odds = std::getenv("BTW_NOCLIP_ODDS"); odds != nullptr) {
        return std::max(1, std::atoi(odds));
    }
    return kOdds;
}

// Only once the Shipwreck is behind the party: the Sun and Moon Temple has been entered. BTW_NOCLIP_ODDS
// (testing) opens it at once.
bool Unlocked() {
    return std::getenv("BTW_NOCLIP_ODDS") != nullptr || UserStatus->floor_reached[DUNGEON_SUN_MOON_TEMPLE] >= 0;
}

bool InBackrooms() {
    const ExtraDungeon *active = ExtraDungeonActive();
    return active != nullptr && active->id == kId;
}

// Level 0's light: the lights and haze BackroomsLighting set (saved there, so the flicker can dim from them), the
// fluorescent buzz always there in the background, and now and then the tubes sputter.
struct Lights {
    bool          saved = false;
    sceVu0FMATRIX color[2];
    sceVu0FVECTOR ambient[2];
    u8            haze[2][3];
};
Lights g_lights;
bool   g_buzzing = false;

// The tubes' buzz: 120 Hz with harmonics, an 8 Hz waver and a little fizz; one second, a whole number of every
// cycle in it, so it loops without a seam.
std::shared_ptr<const audio::PcmTrack> BuzzTrack() {
    static const std::shared_ptr<const audio::PcmTrack> track = [] {
        auto         buzz = std::make_shared<audio::PcmTrack>();
        const int    rate = buzz->rate;
        std::mt19937 rng(120);
        buzz->loop = true;
        buzz->samples.resize(static_cast<std::size_t>(rate) * 2);
        for (int i = 0; i < rate; i++) {
            const float t = static_cast<float>(i) / rate;
            const float phase = 2.0f * std::numbers::pi_v<float> * 120.0f * t;
            float wave = 0.45f * std::sin(phase) + 0.3f * std::sin(2 * phase) + 0.12f * std::sin(3 * phase) +
                         0.08f * std::sin(5 * phase) + 0.06f * (std::sin(2 * phase) > 0 ? 1.0f : -1.0f);
            wave *= 0.9f + 0.1f * std::sin(2.0f * std::numbers::pi_v<float> * 8.0f * t);
            wave += 0.04f * std::uniform_real_distribution<float>(-1.0f, 1.0f)(rng);
            const auto sample = static_cast<std::int16_t>(std::clamp(wave * 0.3f, -1.0f, 1.0f) * 32767.0f);
            buzz->samples[static_cast<std::size_t>(i) * 2] = sample;
            buzz->samples[static_cast<std::size_t>(i) * 2 + 1] = sample;
        }
        return buzz;
    }();
    return track;
}

// shortcut: leaked on purpose so it outlives the mixer at exit, which keeps a pointer to it.
audio::StreamChannel &BuzzChannel() {
    static audio::StreamChannel *channel = [] {
        auto *made = new audio::StreamChannel;
        audio::DefaultMixer().AddStreamChannel(made);
        return made;
    }();
    return *channel;
}

void Buzz(float volume) {
    audio::StreamChannel &channel = BuzzChannel();
    if (!g_buzzing) {
        g_buzzing = true;
        channel.Open(BuzzTrack());
        channel.SetLoop(true);
        channel.Seek(0);
        channel.Play();
    }
    channel.SetVolume(volume, volume);
}

void BuzzOff() {
    if (g_buzzing) {
        g_buzzing = false;
        BuzzChannel().Stop();
    }
}

// The Stilt's fight drives its hall's lights: how much life it has left (1 while it isn't fighting, or is dead) and
// whether it is gone (its "lights out", btw_e55a.stb: it sinks into the floor, then follows Toan faded out).
struct StiltState {
    float life = 1.0f;
    bool  under = false;
};

StiltState Stilt() {
    StiltState stilt;
    if (!BackroomsBossLevel() || NowMonstorUnit == nullptr) {
        return stilt;
    }
    for (int i = 0; i < 16; i++) {
        const MONSTOR &monster = NowMonstorUnit->monster[i];
        if (monster.state == -1 || monster.hp <= 0 || monster.max_hp <= 0) {
            continue;
        }
        sceVu0FVECTOR at;
        NowMonstorUnit->chara[i][0].GetPosition(at);
        stilt.life = std::clamp(static_cast<float>(monster.hp) / static_cast<float>(monster.max_hp), 0.0f, 1.0f);
        stilt.under = at[1] < -30.0f || monster.palette_alpha <= 0.0f; // sinking, or faded out stalking Toan
        static const bool log = std::getenv("BTW_LOG") != nullptr; // BTW_LOG=1: each change of its life
        static int        last_hp = -1;
        if (log && monster.hp != last_hp) {
            last_hp = monster.hp;
            std::println("beyond the walls: the Stilt has {}/{} life", monster.hp, monster.max_hp);
        }
        break;
    }
    return stilt;
}

// How lit the tubes are this frame: 1, or during a sputter (every 7-25 s, BTW_FLICKER=N frames apart to test)
// a stutter of dips to 30-65 % lasting a third of a second to a second.
float FlickerLevel() {
    static std::mt19937 rng{std::random_device{}()};
    static const int    every = [] {
        const char *text = std::getenv("BTW_FLICKER");
        return text != nullptr ? std::max(1, std::atoi(text)) : 0;
    }();
    auto        roll = [](int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(rng); };
    static int  wait = every > 0 ? every : roll(420, 1500);
    const bool  hall = BackroomsBossLevel(); // the Stilt's hall: every 2-7 s, down to every 0.5-2 s as it weakens
    static int  left = 0;
    static int  hold = 0;
    static float level = 1.0f;
    if (left == 0) {
        if (--wait > 0) {
            return 1.0f;
        }
        const float life = Stilt().life;
        wait = every > 0 ? every
               : hall    ? roll(30 + static_cast<int>(90.0f * life), 120 + static_cast<int>(300.0f * life))
                         : roll(420, 1500);
        left = roll(20, 60);
        hold = 0;
    }
    if (--hold <= 0) {
        const bool dim = level >= 1.0f;
        level = dim ? std::uniform_real_distribution<float>(0.3f, 0.65f)(rng) : 1.0f;
        hold = dim ? roll(2, 7) : roll(1, 5);
    }
    if (--left == 0) {
        level = 1.0f;
    }
    return level;
}

void Flicker() {
    if (!g_lights.saved) {
        return;
    }
    static float dark = 1.0f; // the tubes die while the Stilt is gone, and come back as it rises
    dark += ((Stilt().under ? 0.15f : 1.0f) - dark) * 0.06f;
    const float level = FlickerLevel() * dark;
    sceVu0FMATRIX *colors[2] = {&main_lightcolor, &sub_lightcolor};
    sceVu0FVECTOR *ambients[2] = {&main_ambientlight, &sub_ambientlight};
    u8            *fogs[2] = {main_fogColor, sub_fogColor};
    u8            *bgs[2] = {main_bgColor, sub_bgColor};
    const float    haze = 0.55f + 0.45f * level; // the haze is lit by the same tubes
    for (int set = 0; set < 2; set++) {
        for (int c = 0; c < 3; c++) {
            (*ambients[set])[c] = g_lights.ambient[set][c] * level;
            for (int light = 0; light < 2; light++) {
                (*colors[set])[light][c] = g_lights.color[set][light][c] * level;
            }
            fogs[set][c] = bgs[set][c] = static_cast<u8>(g_lights.haze[set][c] * haze);
        }
    }
    Buzz(level < 1.0f ? 0.5f : 0.16f); // the tubes crackle as they stutter
}

} // namespace

bool BackroomsWallPush(const float *intended, const float *actual) {
    if (ExtraDungeonActive() != nullptr || gameTask != GAME_TASK_PLAY || BtActStatus.movement_locked != 0 ||
        UserStatus == nullptr || !Unlocked() || UserStatus->cur_floor + 1 >= maxFloorTbl__3[selectMapNo] ||
        ExtraDungeonFind(kId) == nullptr) {
        g_push_frames = 0;
        if (g_hum_frames > 0) {
            StopHum();
        }
        return false;
    }
    const float want = std::hypot(intended[0], intended[2]);
    const float got = std::hypot(actual[0], actual[2]);
    if (want < 0.3f || got > want * 0.25f) {
        g_push_frames = 0;
        if (g_hum_frames > 0) { // let go during the warning: the wall holds after all
            StopHum();
        }
        return false;
    }
    if (g_hum_frames == 0) {
        if (++g_push_frames < kPushFrames) {
            return false;
        }
        g_push_frames = 0;
        if (std::rand() % Odds() != 0) {
            return false;
        }
        g_hum_frames = kHumFrames;
        StartHum();
        std::println("beyond the walls: the wall hums");
        return false;
    }
    if (--g_hum_frames > 0) {
        return false;
    }
    std::println("beyond the walls: noclipped out of dungeon {} floor {}", selectMapNo, UserStatus->cur_floor + 1);
    g_falling = true;
    BtEventInfo.no_status_recover = 1; // the party lands as hurt as it fell
    return true;
}

bool BackroomsTakeFall() {
    if (!g_falling) {
        return false;
    }
    g_falling = false;
    return ExtraDungeonEnter(kId, 0); // land on Level 1, no floor choice
}

bool BackroomsSkipFire() {
    if (!InBackrooms()) {
        return false;
    }
    SndSetSeVol(53, 0, 0); // the nearest torch's crackle, which the fire drawing would set
    Flicker(); // the lights the next frame starts from
    // BTW_LOG=1 prints each level's layout once: the same seed and rooms on every visit.
    static const bool log = std::getenv("BTW_LOG") != nullptr;
    static int        logged_seed = -1;
    if (log && NowDngMap != nullptr && NowDngMap->map_seed != logged_seed) {
        logged_seed = NowDngMap->map_seed;
        int cells = 0;
        for (const auto &cell : NowDngMap->cells) {
            cells += cell.parts_no != MAP_PARTS_NONE;
        }
        std::println("beyond the walls: level {} seed {}: {} rooms, {} cells", UserStatus->cur_floor + 1,
                     NowDngMap->map_seed, NowDngMap->room_num, cells);
    }
    // BTW_NEAR=1 (testing) brings a level's entities into an arc on the party's far side from the camera, turned to
    // face it, once the party has stood still on the floor for a second (it pauses atop the entry stairs, then walks
    // down), so they are seen from the front.
    static const bool pull_near = std::getenv("BTW_NEAR") != nullptr;
    static int        near_seed = -1;
    static int        near_still = 0;  // frames the party has stood still
    static int        near_after = -1; // frames since the pull, -1 before it
    static float      near_last[3] = {};
    if (pull_near && NowDngMap != nullptr && NowMonstorUnit != nullptr) {
        if (NowDngMap->map_seed != near_seed) {
            near_seed = NowDngMap->map_seed;
            near_still = 0;
            near_after = -1;
        }
        sceVu0FVECTOR at;
        CharaMain.GetPosition(at);
        float moved = 0.0f;
        for (int j = 0; j < 3; j++) {
            moved += std::abs(at[j] - near_last[j]);
            near_last[j] = at[j];
        }
        near_still = moved < 0.05f && at[1] <= 4.5f ? near_still + 1 : 0; // make_rooms.py's LEVEL_TOP
        if (near_after < 0 && near_still == 60) {
            near_after = 0;
        }
        int live = 0;
        for (const MONSTOR &monster : NowMonstorUnit->monster) {
            live += monster.state != -1;
        }
        for (int i = 0, k = 0; i < 16 && (near_after == 0 || near_after == 300); i++) {
            if (NowMonstorUnit->monster[i].state == -1) {
                continue;
            }
            if (near_after == 0) {
                // the eye sits at angle a round what it follows, at sin a, cos a (camerafollow.cpp); it swings round
                // to face down the room only once the party lands, hence waiting for that
                const float   eye = NowCamera__3 != nullptr ? NowCamera__3->GetAngle() : 0.0f;
                const float   spread = std::min(0.5f, 2.4f / static_cast<float>(live));
                const float   a = eye + std::numbers::pi_v<float> +
                                spread * (static_cast<float>(k++) - static_cast<float>(live - 1) / 2.0f);
                sceVu0FVECTOR to;
                NowMonstorUnit->chara[i][0].GetPosition(to); // keeps its height (a Deathmoth flies 14 up)
                to[0] = at[0] + 18.0f * std::sin(a);
                to[2] = at[2] + 18.0f * std::cos(a);
                NowMonstorUnit->chara[i][0].SetPosition(to);
                // facing the party (a model faces +z at no turn), so one that waits to be seen shows its face too
                NowMonstorUnit->chara[i][0].SetRotation(0.0f, std::atan2(at[0] - to[0], at[2] - to[2]), 0.0f);
            }
            sceVu0FVECTOR where;
            NowMonstorUnit->chara[i][0].GetPosition(where);
            std::println("beyond the walls: near frame {}: monster {} (state {}, kind {}) at {:.0f} {:.0f} {:.0f}, party at "
                         "{:.0f} {:.0f} {:.0f}, camera angle {:.2f} distance {:.0f}",
                         near_after, i, NowMonstorUnit->monster[i].state, NowMonstorUnit->monster[i].base_model, where[0],
                         where[1], where[2], at[0], at[1], at[2], NowCamera__3 != nullptr ? NowCamera__3->GetAngle() : 0.0f,
                         NowCamera__3 != nullptr ? NowCamera__3->GetDistance() : 0.0f);
        }
        near_after += near_after >= 0;
    }
    // BTW_CRATES=N (testing) gathers a level's crates round the party N frames after the level starts (once its
    // story scene is over): a small one (with Almond Water if one has it) just behind where it stands, so that cross
    // opens it, the rest in an arc in
    // front of it (the far side from the camera), each logged with what it holds.
    static const char *pull_crates = std::getenv("BTW_CRATES");
    static int         crates_seed = -1;
    static int         crates_frames = 0;
    if (pull_crates != nullptr && NowDngMap != nullptr) {
        if (NowDngMap->map_seed != crates_seed) {
            crates_seed = NowDngMap->map_seed;
            crates_frames = 0;
        }
        sceVu0FVECTOR at;
        CharaMain.GetPosition(at);
        if (++crates_frames == std::max(1, std::atoi(pull_crates))) {
            const float eye = NowCamera__3 != nullptr ? NowCamera__3->GetAngle() : 0.0f;
            int feet = -1; // a small one holding Almond Water if there is one, else the first small one
            for (int i = 0; i < 24; i++) {
                const TREASURE_BOX &box = NowDngMap->boxes[i];
                if (box.used != 0 && box.kind == TREASURE_BOX_SMALL && (feet == -1 || box.item_no == kAlmondWater) &&
                    (feet == -1 || NowDngMap->boxes[feet].item_no != kAlmondWater)) {
                    feet = i;
                }
            }
            int k = 0;
            for (int i = 0; i < 24; i++) {
                TREASURE_BOX &box = NowDngMap->boxes[i];
                if (box.used == 0) {
                    continue;
                }
                float to[4] = {at[0], at[1], at[2], 1.0f};
                if (i == feet) {
                    to[2] -= 8.0f; // its event is 8 in front of it (+z): where the party stands
                } else {
                    const float a = eye + std::numbers::pi_v<float> + 0.5f * (static_cast<float>(k++) - 1.5f);
                    to[0] += 34.0f * std::sin(a);
                    to[2] += 34.0f * std::cos(a);
                }
                sceVu0CopyVector(box.pos, to);
                for (DUNGEON_EVENT &event : NowDngMap->events) {
                    if (event.kind == DNG_EVENT_TREASURE_BOX && event.index == i) {
                        event.origin_x = static_cast<int>(to[0]);
                        event.origin_z = static_cast<int>(to[2]);
                        event.pos[0] = to[0];
                        event.pos[1] = to[1];
                        event.pos[2] = to[2] + (box.kind == TREASURE_BOX_LARGE ? 10.0f : 8.0f);
                    }
                }
                std::println("beyond the walls: crate {} ({}) holds item {}, now at {:.0f} {:.0f} {:.0f}", i,
                             box.kind == TREASURE_BOX_LARGE ? "large" : "small", box.item_no, to[0], to[1], to[2]);
            }
        }
    }
    // The rooms' ceiling is 60 up (tools/make_rooms.py) and the eye sits about 13 over the feet plus this height
    // (35 as the camera settles): raising the view past 38 would put the eye through the ceiling.
    constexpr float kMaxCameraHeight = 38.0f;
    if (NowCamera__3 != nullptr && NowCamera__3->GetHeight() > kMaxCameraHeight) {
        NowCamera__3->SetHeight(kMaxCameraHeight);
    }
    return true;
}

float BackroomsFloorHeight(float y) {
    constexpr float kLevelTop = 4.5f; // make_rooms.py's LEVEL_TOP: floors up to here are at 0
    return InBackrooms() && y > 0.0f && y <= kLevelTop ? 0.0f : y;
}

bool BackroomsBigFixedMap() {
    return InBackrooms();
}

namespace {

struct Supply {
    int item;
    int weight;
};

// What a small crate holds: Almond Water above all (no other water turns up here), then Repair Powder for the
// weapons the entities wear down, food and cures.
constexpr Supply kSupplies[] = {
    {kAlmondWater,        30},
    {ITEM_REPAIR_POWDER,  18},
    {kRoyalRation,        12},
    {ITEM_BREAD,          8 },
    {ITEM_CHEESE,         6 },
    {kMothJelly,          6 },
    {ITEM_ANTIDOTE_DRINK, 4 },
    {ITEM_HOLY_WATER,     4 },
    {ITEM_STAMINA_DRINK,  4 },
    {ITEM_SOAP,           3 },
    {ITEM_REVIVAL_POWDER, 3 },
};

} // namespace

int BackroomsChestItem(int item) {
    if (!InBackrooms() || item == -1) { // -1: the game's table had nothing for this box, so it stays empty
        return item;
    }
    int total = 0;
    for (const Supply &supply : kSupplies) {
        total += supply.weight;
    }
    int roll = static_cast<int>((static_cast<float>(total) * static_cast<float>(rand())) / 2147483648.0f);
    for (const Supply &supply : kSupplies) {
        if (roll < supply.weight) {
            return supply.item;
        }
        roll -= supply.weight;
    }
    return kAlmondWater;
}

float BackroomsBoxLid(int kind, float y) {
    if (!InBackrooms()) {
        return y;
    }
    return kind == TREASURE_BOX_LARGE ? 9.0f : 5.0f; // tools/make_crate.py CRATES: the crates' heights
}

float BackroomsThirst() {
    return InBackrooms() ? 0.6f : 1.0f;
}

int BackroomsItemAs(int item) {
    switch (item) {
        case kAlmondWater:
            return ITEM_PREMIUM_WATER;
        case kRoyalRation:
            return ITEM_CHEESE;
        case kMothJelly:
            return ITEM_MIGHTY_HEALING;
        default:
            return item;
    }
}

namespace {

// A well-mixed hash of the level's seed, a map cell and a number: the same every visit, so a level keeps its look.
std::uint32_t CellHash(int seed, int cell, std::uint32_t salt) {
    std::uint32_t h = static_cast<std::uint32_t>(seed) * 2654435761u ^ static_cast<std::uint32_t>(cell) * 2246822519u ^
                      salt * 3266489917u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    h *= 3266489917u;
    h ^= h >> 16;
    return h;
}

} // namespace

void BackroomsCellProps(CFrame *const *frames, int count, int cell, int seed) {
    if (!InBackrooms()) {
        return;
    }
    // make_rooms.py's names: btwp<n> the odd arrangements (tools/props.py), btwf<n> the fittings (tools/fixtures.py)
    constexpr std::string_view kOdd = "btwp";
    constexpr std::string_view kFixture = "btwf";
    constexpr std::uint32_t    kFirstOdd = 60;  // percent of cells with an odd arrangement
    constexpr std::uint32_t    kSecondOdd = 30; // ... and of those, with a second
    constexpr std::uint32_t    kFixtureShown = 65;
    CFrame                    *odd[32];
    int                        n = 0;
    for (int i = 0; i < count; i++) {
        for (CFrame *frame = frames[i] != nullptr ? frames[i]->child : nullptr; frame != nullptr; frame = frame->brother) {
            const std::string_view name(frame->name, strnlen(frame->name, sizeof(frame->name)));
            if (name.starts_with(kFixture)) {
                const auto index = static_cast<std::uint32_t>(std::atoi(frame->name + kFixture.size()));
                frame->attr.draw_on = CellHash(seed, cell, 1000 + index) % 100 < kFixtureShown ? 1 : 2; // 2: not drawn
            } else if (name.starts_with(kOdd) && n < static_cast<int>(std::size(odd))) {
                odd[n++] = frame;
            }
        }
    }
    if (n == 0) {
        return;
    }
    const std::uint32_t a = CellHash(seed, cell, 1), b = CellHash(seed, cell, 2);
    const bool          any = !BackroomsBossLevel(); // the Stilt's hall stays bare
    const int           first = any && a % 100 < kFirstOdd ? static_cast<int>(a / 100 % static_cast<std::uint32_t>(n)) : -1;
    const int           second = first >= 0 && n > 1 && b % 100 < kSecondOdd
                                     ? (first + 1 + static_cast<int>(b / 100 % static_cast<std::uint32_t>(n - 1))) % n
                                     : -1;
    for (int k = 0; k < n; k++) {
        odd[k]->attr.draw_on = k == first || k == second ? 1 : 2;
    }
}

namespace {

// The odd arrangements are solid: each shown one's frames as world boxes, per cell, taken once its piece is drawn
// there (the pieces are shared, so a cell's prop sits where it does only while that cell draws). Kept for the level.
struct PropBox {
    float lo[3], hi[3];
};
std::unordered_map<int, std::vector<PropBox>> g_prop_boxes; // cell -> boxes
int                                           g_prop_seed = 0;

void FrameBoxes(CFrame *frame, std::vector<PropBox> &out) {
    if (frame->max[0] > frame->min[0] && frame->max[2] > frame->min[2]) {
        sceVu0FMATRIX world;
        frame->GetLWMatrix(world);
        PropBox box{{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};
        for (int k = 0; k < 8; k++) {
            sceVu0FVECTOR at = {(k & 1) != 0 ? frame->max[0] : frame->min[0], (k & 2) != 0 ? frame->max[1] : frame->min[1],
                                (k & 4) != 0 ? frame->max[2] : frame->min[2], 1.0f};
            sceVu0ApplyMatrix(at, world, at);
            for (int i = 0; i < 3; i++) {
                box.lo[i] = std::min(box.lo[i], at[i]);
                box.hi[i] = std::max(box.hi[i], at[i]);
            }
        }
        out.push_back(box);
    }
    for (CFrame *child = frame->child; child != nullptr; child = child->brother) {
        FrameBoxes(child, out);
    }
}

} // namespace

void BackroomsCellPropsDrawn(CFrame *const *frames, int count, int cell, int seed) {
    if (!InBackrooms()) {
        return;
    }
    if (seed != g_prop_seed) {
        g_prop_boxes.clear();
        g_prop_seed = seed;
    }
    if (g_prop_boxes.contains(cell)) {
        return;
    }
    std::vector<PropBox> shown;
    for (int i = 0; i < count; i++) {
        for (CFrame *frame = frames[i] != nullptr ? frames[i]->child : nullptr; frame != nullptr; frame = frame->brother) {
            if (std::strncmp(frame->name, "btwp", 4) == 0 && frame->attr.draw_on != 2) { // 2: not shown in this cell
                FrameBoxes(frame, shown);
            }
        }
    }
    // None may shut a way through: the ways run down the cell's middle lines (a corridor's floor, a room's doorways at
    // its walls), so in a corridor or on the stairs a box across either line stays passable, and in a room one that
    // crosses one near the cell's edge.
    constexpr float kLane = 12.0f, kDoorway = 50.0f;
    const float     mid[2] = {160.0f * static_cast<float>(cell % 20), 160.0f * static_cast<float>(cell / 20)};
    const bool      room = frames[0] != nullptr && std::strncmp(frames[0]->name, "d04h", 4) == 0;
    std::vector<PropBox> &boxes = g_prop_boxes[cell];
    for (const PropBox &b : shown) {
        bool in_way = false;
        for (int axis = 0; axis < 2 && !in_way; axis++) { // the line x = mid (a way along z), then z = mid
            const int across = axis == 0 ? 0 : 2, along = axis == 0 ? 2 : 0;
            const float m = mid[axis], n = mid[1 - axis];
            in_way = b.lo[across] < m + kLane && b.hi[across] > m - kLane &&
                     (!room || b.lo[along] < n - kDoorway || b.hi[along] > n + kDoorway);
        }
        if (!in_way) {
            boxes.push_back(b);
        }
    }
    if (std::getenv("BTW_LOG") != nullptr) {
        for (const PropBox &b : boxes) {
            std::println(stderr, "btw: cell {} prop box ({:.0f} {:.0f} {:.0f})-({:.0f} {:.0f} {:.0f})", cell, b.lo[0], b.lo[1], b.lo[2],
                         b.hi[0], b.hi[1], b.hi[2]);
        }
    }
}

int BackroomsPropWalls(CCPoly *polys, int count, int capacity, const float *pos) {
    if (!InBackrooms() || g_prop_boxes.empty()) {
        return count;
    }
    constexpr float kCell = 160.0f;
    constexpr float kReach = 40.0f; // boxes this near his feet (the dungeon gathers walls 20 round him)
    constexpr float kOver = 4.0f;   // lower than this over his feet he steps over it (a sunk prop's top, a tiny one)
    constexpr float kHead = 18.0f;  // higher than this he walks under it (hung from the ceiling)
    // A box's four sides as upright walls, from under the floor to its top (no lid: nothing to stand on).
    auto walls = [&](const PropBox &b) {
        const bool inside = pos[0] > b.lo[0] && pos[0] < b.hi[0] && pos[2] > b.lo[2] && pos[2] < b.hi[2]; // he walks out
        if (inside || b.hi[1] < pos[1] + kOver || b.lo[1] > pos[1] + kHead || b.lo[0] > pos[0] + kReach || b.hi[0] < pos[0] - kReach ||
            b.lo[2] > pos[2] + kReach || b.hi[2] < pos[2] - kReach) {
            return;
        }
        const float y0 = std::min(b.lo[1], pos[1] - 10.0f), y1 = b.hi[1];
        const float side[4][2][2] = {{{b.lo[0], b.lo[2]}, {b.hi[0], b.lo[2]}}, {{b.hi[0], b.lo[2]}, {b.hi[0], b.hi[2]}},
                                     {{b.hi[0], b.hi[2]}, {b.lo[0], b.hi[2]}}, {{b.lo[0], b.hi[2]}, {b.lo[0], b.lo[2]}}};
        const float out[4][2] = {{0.0f, -1.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {-1.0f, 0.0f}};
        for (int s = 0; s < 4 && count + 2 <= capacity; s++) {
            const float *a = side[s][0], *e = side[s][1];
            const float  corner[4][3] = {{a[0], y0, a[1]}, {e[0], y0, e[1]}, {e[0], y1, e[1]}, {a[0], y1, a[1]}};
            for (int t = 0; t < 2; t++) {
                CCPoly &poly = polys[count++];
                poly = CCPoly{};
                const int k[3] = {0, t == 0 ? 1 : 2, t == 0 ? 2 : 3};
                for (int v = 0; v < 3; v++) {
                    poly.vertex[v][0] = corner[k[v]][0], poly.vertex[v][1] = corner[k[v]][1], poly.vertex[v][2] = corner[k[v]][2];
                    poly.vertex[v][3] = 1.0f;
                }
                poly.normal[0] = out[s][0], poly.normal[1] = 0.0f, poly.normal[2] = out[s][1], poly.normal[3] = 0.0f;
            }
        }
    };
    const int col = static_cast<int>(std::lround(pos[0] / kCell)), row = static_cast<int>(std::lround(pos[2] / kCell));
    for (int r = row - 1; r <= row + 1; r++) {
        for (int c = col - 1; c <= col + 1; c++) {
            const auto it = c >= 0 && c < 20 && r >= 0 && r < 20 ? g_prop_boxes.find(c + r * 20) : g_prop_boxes.end();
            if (it != g_prop_boxes.end()) {
                std::ranges::for_each(it->second, walls);
            }
        }
    }
    return count;
}

int BackroomsLevelSeed() {
    static const char *test = std::getenv("BTW_SEED");
    return test != nullptr ? std::atoi(test) : 1009 + 7919 * UserStatus->cur_floor;
}

namespace {

// The Backrooms' entities: monsters whose copies tools/make_entities.py remodelled (dun/monstor/btw_<file>.chr).
// Their names are messages 3000 + name_no, which the mod's lang files add.
struct Entity {
    int              monster_no;
    std::string_view file;
    s16              name_no;
    int              life_times;
    float            size;
    int              first, last; // the levels (cur_floor) it lives on
};
constexpr int    kLastLevel = 17; // cur_floor of the level the Backrooms end on (and repeat)
constexpr Entity kEntities[] = {
    {44, "e50a", 170, 1, 1.0f, 0, 10},             // Faceling: the Mummy
    {3, "e06a", 174, 6, 1.0f, 1, 13},              // Wretch: the Dasher (23 life of its own)
    {36, "e42a", 171, 12, 1.0f, 2, 16},            // Smiler: the Ghost (15)
    {6, "e09a", 175, 4, 1.0f, 3, 16},              // Deathmoth: the Hornet (60)
    {4, "e07a", 172, 2, 1.0f, 5, 16},              // Hound: the Werewolf
    {49, "e57a", 176, 1, 1.0f, 8, 16},             // Clump: the Moon Bug
    {46, "e52a", 177, 1, 1.0f, 11, 16},            // Partygoer: the Curse Dancer
    {47, "e55a", 173, 5, 1.7f, kLastLevel, 1000},  // the Stilt: Living Armor, alone on the last level
};

// The level whose entities load: BTW_LEVEL=N (testing) gives every level level N's.
int EntityLevel() {
    static const char *test = std::getenv("BTW_LEVEL");
    return test != nullptr ? std::atoi(test) - 1 : UserStatus->cur_floor;
}

} // namespace

const BT_ENEMY_FLOOR *BackroomsEnemyFloor() {
    if (!InBackrooms()) {
        return nullptr;
    }
    // each entity on its own run of levels (kEntities); the Stilt alone at the end
    const int             level = std::min(EntityLevel(), kLastLevel);
    static BT_ENEMY_FLOOR floor;
    floor = {};
    std::size_t i = 0;
    static const char *only = std::getenv("BTW_ONLY"); // testing: just this entity (its file, e.g. e09a)
    for (const Entity &entity : kEntities) {
        if (only != nullptr ? entity.file == only : entity.first <= level && level <= entity.last) {
            floor.monster[i++] = {1, entity.monster_no, 0};
        }
    }
    floor.monster[i] = {1, -1, 0}; // at most 6 kinds on a level, of the 9 a floor holds
    return &floor;
}

int BackroomsMonsterCount(int count) {
    if (!InBackrooms()) {
        return count;
    }
    const int level = EntityLevel();
    return level >= kLastLevel ? 1 : std::min(count, 5 + level / 3);
}

bool BackroomsBossLevel() {
    return InBackrooms() && EntityLevel() >= kLastLevel;
}

std::string BackroomsMusic(std::string_view sequence, bool bgm_port) {
    if (!InBackrooms()) {
        return std::string(sequence);
    }
    if (sequence.starts_with("m01a_e")) {
        return "btw_combat.sq"; // the dungeons' battle music, faded in while a monster is near
    }
    if (!bgm_port) {
        return std::string(sequence);
    }
    return BackroomsBossLevel() ? "btw_boss.sq" : "btw_backrooms.sq";
}

void BackroomsPlaceBoss() {
    if (!BackroomsBossLevel() || NowMonstorUnit == nullptr || NowDngMap == nullptr || NowDngMap->room_num < 1) {
        return;
    }
    // the hall is room 0 (dungeonmap.cpp's buildBossHall): the Stilt stands in its middle, facing the way in (north)
    constexpr float  kCellSize = 160.0f;
    const ROOM_INFO &hall = NowDngMap->rooms[0];
    for (int i = 0; i < 16; i++) {
        if (NowMonstorUnit->monster[i].state == -1) {
            continue;
        }
        sceVu0FVECTOR at;
        NowMonstorUnit->chara[i][0].GetPosition(at);
        at[0] = kCellSize * static_cast<float>(hall.x + hall.width / 2);
        at[2] = kCellSize * static_cast<float>(hall.y + hall.height / 2);
        NowMonstorUnit->chara[i][0].SetPosition(at);
        NowMonstorUnit->chara[i][0].SetRotation(0.0f, std::numbers::pi_v<float>, 0.0f);
        std::println("beyond the walls: the Stilt waits at {:.0f} {:.0f} {:.0f}", at[0], at[1], at[2]);
        return;
    }
}

namespace {

bool g_fell_out = false; // left the Backrooms: Toan falls out of the sky into Norune

} // namespace

void BackroomsLeave() {
    g_fell_out = InBackrooms();
}

char *BackroomsTownScene() {
    static bool test = std::getenv("BTW_FALL") != nullptr; // test: the fall plays in the first town reached
    if (test) {
        test = false;
        g_fell_out = true;
    }
    if (!g_fell_out) {
        return nullptr;
    }
    g_fell_out = false;
    static std::vector<std::uint8_t> script;
    if (script.empty() && !dc::data::DataReadReadFile("gedit/btw/fall.stb", script)) {
        std::println("beyond the walls: no gedit/btw/fall.stb, so no fall into town");
        return nullptr;
    }
    SndVoiceLoad(0); // Toan's voice for his yell (towns don't load it)
    std::println("beyond the walls: falling out of the sky into town");
    return reinterpret_cast<char *>(script.data());
}

std::string BackroomsMonsterFile(std::string path) {
    if (InBackrooms()) {
        for (const Entity &entity : kEntities) {
            if (path == std::format("dun/monstor/{}.chr", entity.file)) {
                return std::format("dun/monstor/btw_{}.chr", entity.file);
            }
            if (entity.last == 1000 && path == std::format("dun/monstor/{}.stb", entity.file)) {
                std::println("beyond the walls: the Stilt fights as a boss (btw_{}.stb)", entity.file);
                return std::format("dun/monstor/btw_{}.stb", entity.file); // the Stilt (the one boss) fights as a boss
            }
        }
    }
    return path;
}

void BackroomsMonsterLoaded(MONSTOR_MODEL &model, CCharacter &body) {
    if (!InBackrooms()) {
        return;
    }
    for (const Entity &entity : kEntities) {
        if (std::string_view(model.model_name[0]) != entity.file) {
            continue;
        }
        model.name_no = entity.name_no;
        model.max_hp *= entity.life_times;
        static const char *test_life = std::getenv("BTW_STILT_LIFE"); // test: a short boss fight, N life, no defense
        if (entity.last == 1000 && test_life != nullptr) {
            model.max_hp = std::max(1, std::atoi(test_life));
            model.defense = 0;
        }
        model.collision_radius *= entity.size;
        if (entity.size != 1.0f) {
            body.SetScale(entity.size, entity.size, entity.size);
        }
    }
}

void BackroomsLighting() {
    if (!InBackrooms()) {
        return;
    }
    // Fluorescent panels everywhere: bright, even, slightly warm white light, barely any direction to it, and a
    // faint yellow haze far off.
    // The Stilt's hall: dimmer, a dirtier haze, closer in.
    const float dim = BackroomsBossLevel() ? 0.62f : 1.0f;
    const auto  light = [dim](sceVu0FMATRIX &color, sceVu0FVECTOR &ambient, float (&fog)[4], u8 *fog_color, u8 *bg) {
        ambient[0] = 112.0f * dim;
        ambient[1] = 108.0f * dim;
        ambient[2] = 92.0f * dim;
        color[0][0] = 56.0f * dim;
        color[0][1] = 55.0f * dim;
        color[0][2] = 48.0f * dim;
        color[1][0] = 24.0f * dim;
        color[1][1] = 24.0f * dim;
        color[1][2] = 20.0f * dim;
        fog[0] = dim < 1.0f ? 200.0f : 260.0f; // thick by 470: the dungeon fades pieces out past 480, which the haze hides
        fog[1] = 470.0f;
        fog[2] = 0.0f;
        fog[3] = 255.0f;
        const u8 haze[3] = {static_cast<u8>(196 * dim * 1.15f), static_cast<u8>(186 * dim * 1.15f),
                            static_cast<u8>(132 * dim * 1.15f)};
        std::copy(haze, haze + 3, fog_color);
        std::copy(haze, haze + 3, bg);
    };
    light(main_lightcolor, main_ambientlight, main_fogRate, main_fogColor, main_bgColor);
    light(sub_lightcolor, sub_ambientlight, sub_fogRate, sub_fogColor, sub_bgColor);
    sceVu0CopyMatrix(g_lights.color[0], main_lightcolor);
    sceVu0CopyMatrix(g_lights.color[1], sub_lightcolor);
    sceVu0CopyVector(g_lights.ambient[0], main_ambientlight);
    sceVu0CopyVector(g_lights.ambient[1], sub_ambientlight);
    std::copy(main_fogColor, main_fogColor + 3, g_lights.haze[0]);
    std::copy(sub_fogColor, sub_fogColor + 3, g_lights.haze[1]);
    g_lights.saved = true;
}

} // namespace dc::game

namespace dc::render {

namespace {

using Json = nlohmann::json;

// The Backrooms' rooms (data/dun/mpd_pack/btw_main.mpd.assets/*.mod.gltf, made by tools/make_rooms.py) name their
// surfaces by three of the temple's textures; those draw the mod's pictures instead, repeating in world units.
// The temple's other textures (doors, steps, odd bits left unremodelled) turn yellow.
// The odd objects (tools/make_rooms.py) name the mini-map's picture, which the Backrooms never draws in 3D (and,
// mini-map off, not at all): it draws their atlas, textures/backrooms/props.png, instead.
// The entities (tools/make_entities.py, only loaded here) draw their monster's textures' names as their own
// painted picture, textures/backrooms/btw_<file>.png (white if it is missing), with the monster's own material,
// opaque.
// The treasure boxes (tools/make_crate.py: shipping crates) name their texture, d01t05, and draw the crates'
// picture, textures/backrooms/crate.png.
enum class Role { kWall, kCarpet, kCeiling, kBase, kProps, kEntity, kCrate, kTint };

constexpr std::string_view kPictures[] = {"textures/backrooms/wallpaper.png", "textures/backrooms/carpet.png",
                                          "textures/backrooms/ceiling.png", "textures/backrooms/baseboard.png",
                                          "textures/backrooms/props.png", "textures/backrooms/white.png",
                                          "textures/backrooms/crate.png"};

Role RoleOf(std::string_view name) {
    if (name == "d04b01") {
        return Role::kWall;
    }
    if (name == "d04b02") {
        return Role::kCarpet;
    }
    if (name == "d04b03") {
        return Role::kCeiling;
    }
    if (name == "d04b05") {
        return Role::kBase;
    }
    if (name == "minimap1") {
        return Role::kProps;
    }
    if (name == "d01t05") {
        return Role::kCrate;
    }
    // the entities' parts (tools/make_entities.py) name their monster's textures: vertex colours over white
    for (const game::Entity &entity : game::kEntities) {
        if (name.starts_with(entity.file)) {
            return Role::kEntity;
        }
    }
    return Role::kTint;
}

std::unordered_map<std::string, std::string>        g_sources; // temple texture name: its biggest picture
std::unordered_map<std::string, gfx::TextureHandle> g_made;
std::uint64_t                                       g_generation = ~0ull;

void Forget() {
    for (auto &[name, texture] : g_made) {
        if (texture != gfx::kNullTexture) {
            gfx::DestroyTexture(texture);
        }
    }
    g_made.clear();
}

void Index() {
    g_sources.clear();
    for (const std::string &doc : dc::data::DataReadListFiles()) {
        if (!doc.starts_with("textures/dun/mpd_pack/d04") || !doc.ends_with(".json")) {
            continue;
        }
        std::vector<std::uint8_t> bytes;
        if (!dc::data::DataReadReadFile(doc, bytes)) {
            continue;
        }
        const Json json = Json::parse(bytes.begin(), bytes.end(), nullptr, false);
        if (json.is_discarded() || !json.contains("entries") || !json["entries"].is_array()) {
            continue;
        }
        const std::string folder = doc.substr(0, doc.rfind('/') + 1);
        for (const Json &entry : json["entries"]) {
            if (!entry.is_object() || !entry.contains("pictures") || !entry["pictures"].is_array() ||
                entry["pictures"].empty() || !entry["pictures"][0].is_object()) {
                continue;
            }
            std::string name = entry.value("name", "");
            std::ranges::transform(name, name.begin(), [](unsigned char c) { return std::tolower(c); });
            const Json levels = entry["pictures"][0].value("levels", Json::array());
            if (name.empty() || g_sources.contains(name) || levels.empty() || !levels[0].is_string()) {
                continue;
            }
            g_sources[name] = folder + levels[0].get<std::string>();
        }
    }
}

// The temple's picture in the same sickly yellow.
void Tint(std::vector<std::uint8_t> &rgba) {
    for (std::size_t i = 0; i + 3 < rgba.size(); i += 4) {
        std::uint8_t *p = &rgba[i];
        const float   l = (0.3f * p[0] + 0.59f * p[1] + 0.11f * p[2]) / 255.0f * 1.15f;
        const float   yellow[3] = {l * 1.18f, l * 1.05f, l * 0.58f};
        for (int c = 0; c < 3; c++) {
            const float in = p[c] / 255.0f;
            p[c] = static_cast<std::uint8_t>(std::clamp(in + (yellow[c] - in) * 0.8f, 0.0f, 1.0f) * 255.0f + 0.5f);
        }
    }
}

// The next mip level: each texel the average of four.
std::vector<std::uint8_t> Half(const std::vector<std::uint8_t> &rgba, int w, int h) {
    const int                 hw = std::max(1, w / 2), hh = std::max(1, h / 2);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(hw) * hh * 4);
    for (int y = 0; y < hh; y++) {
        for (int x = 0; x < hw; x++) {
            for (int c = 0; c < 4; c++) {
                int sum = 0;
                for (int dy = 0; dy < 2; dy++) {
                    for (int dx = 0; dx < 2; dx++) {
                        const int sx = std::min(w - 1, x * 2 + dx), sy = std::min(h - 1, y * 2 + dy);
                        sum += rgba[(static_cast<std::size_t>(sy) * w + sx) * 4 + c];
                    }
                }
                out[(static_cast<std::size_t>(y) * hw + x) * 4 + c] = static_cast<std::uint8_t>(sum / 4);
            }
        }
    }
    return out;
}

gfx::TextureHandle Make(Role role, std::string_view path, const gfx::TextureInfo &original) {
    std::vector<std::uint8_t> png, rgba;
    int                       w = 0, h = 0;
    if (!dc::data::DataReadReadFile(std::string(path), png) || !dc::platform::PngDecodeRgba(png, w, h, rgba) || w <= 0 ||
        h <= 0) {
        std::println(stderr, "beyond the walls: cannot read {}", path);
        return gfx::kNullTexture;
    }
    if (role == Role::kTint) {
        Tint(rgba);
    }
    std::vector<std::vector<std::uint8_t>> levels;
    levels.push_back(std::move(rgba));
    for (int lw = w, lh = h; lw > 1 || lh > 1; lw = std::max(1, lw / 2), lh = std::max(1, lh / 2)) {
        levels.push_back(Half(levels.back(), lw, lh));
    }
    gfx::TextureDesc desc;
    desc.width = static_cast<std::uint32_t>(w);
    desc.height = static_cast<std::uint32_t>(h);
    desc.mip_levels = static_cast<std::uint32_t>(levels.size());
    desc.has_alpha = role == Role::kTint && original.has_alpha;
    if (original.width != desc.width || original.height != desc.height) {
        desc.logical_width = original.width;
        desc.logical_height = original.height;
    }
    const gfx::TextureHandle texture = gfx::CreateTexture(desc);
    for (std::size_t i = 0; texture != gfx::kNullTexture && i < levels.size(); i++) {
        gfx::UpdateTextureNow(texture, static_cast<std::uint32_t>(i), 0, 0, std::max(1, w >> i), std::max(1, h >> i),
                              levels[i].data());
    }
    return texture;
}

constexpr float kRoomMaterial = 1.0f;

} // namespace

void BackroomsBinding(std::string_view texture_name, gfx::TextureBinding &binding, gfx::MeshConstants &constants,
                      gfx::DrawState &state) {
    if (!dc::game::InBackrooms()) {
        dc::game::BuzzOff(); // out of the Backrooms (back in town, say): the tubes fall silent
        return;
    }
    // BTW_LOG=1 lists each texture name the Backrooms draws once.
    static const bool log = std::getenv("BTW_LOG") != nullptr;
    if (log) {
        static std::unordered_map<std::string, bool> seen;
        if (seen.emplace(std::string(texture_name), true).second) {
            std::println("beyond the walls: texture {}", texture_name);
        }
    }
    if (g_generation != dc::data::DataReadGeneration()) { // first use, or a live reload changed the data
        g_generation = dc::data::DataReadGeneration();
        Forget();
        Index();
    }
    std::string name(texture_name);
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return std::tolower(c); });
    const Role role = RoleOf(name);
    std::string_view path;
    std::string      painted;
    if (role == Role::kEntity) {
        for (const game::Entity &entity : game::kEntities) {
            if (name.starts_with(entity.file)) {
                painted = std::format("textures/backrooms/btw_{}.png", entity.file);
                break;
            }
        }
        path = painted;
    } else if (role != Role::kTint) {
        path = kPictures[static_cast<int>(role)];
    } else if (const auto source = g_sources.find(name); source != g_sources.end()) {
        path = source->second;
    } else {
        return;
    }
    auto made = g_made.find(name);
    if (made == g_made.end()) {
        const auto original = gfx::GetTextureInfo(binding.texture);
        gfx::TextureHandle texture = original ? Make(role, path, *original) : gfx::kNullTexture;
        if (texture == gfx::kNullTexture && original && role == Role::kEntity) {
            texture = Make(role, kPictures[static_cast<int>(role)], *original); // no painted picture: plain white
        }
        made = g_made.emplace(name, texture).first;
        if (log) {
            std::println("beyond the walls: {} drawn from {} ({})", name, path, made->second != gfx::kNullTexture ? "ok" : "failed");
        }
    }
    if (made->second != gfx::kNullTexture) {
        binding.texture = made->second;
        binding.palette = gfx::kNullTexture;
        // the rooms' UVs run on in world units; the objects' and entities' stay in their atlas cells
        const gfx::Wrap wrap =
            role == Role::kProps || role == Role::kEntity || role == Role::kCrate ? gfx::Wrap::Clamp : gfx::Wrap::Repeat;
        if (role != Role::kTint) {
            binding.wrap_u = wrap;
            binding.wrap_v = wrap;
        }
    }
    if (role != Role::kTint && role != Role::kEntity) {
        // A remodelled surface draws with whichever temple material its piece had (some see-through, each its
        // own tint), which made walls ghostly and pieces differ: one opaque, neutral material for all of them;
        // the shading baked into the rooms' vertex colours does the rest.
        if (log) {
            static bool once = false;
            if (!once) {
                once = true;
                std::println("beyond the walls: a room material was {} {} {} {}", constants.diffuse[0],
                             constants.diffuse[1], constants.diffuse[2], constants.diffuse[3]);
            }
        }
        for (int c = 0; c < 3; c++) {
            constants.diffuse[c] = constants.ambient_material[c] = kRoomMaterial;
        }
        constants.diffuse[3] = constants.ambient_material[3] = 1.0f;
    }
    // Solid surfaces don't blend: whatever alpha reaches them (the temple pictures', the dungeon's distance fade),
    // a wall never shows what's behind it. The temple's leftovers keep the game's blending (cut-outs).
    // shortcut: the entities don't blend either (over white they came out half see-through), so a beaten one
    // vanishes instead of fading; give white.png the game's alpha convention if the fade is wanted.
    state.blend = role == Role::kTint;
}

} // namespace dc::render
