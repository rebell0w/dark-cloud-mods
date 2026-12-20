// Companions of Terra: companions in town. Each lives in its own town on a time-of-day routine (the dog
// around Toan's house in Norune, the owl around the Wise Owl shop in Matataki, the hare by its burrow in
// Brownboo), and the one with the party follows the player through any town. They never collide or block anything.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <print>
#include <string>
#include <utility>
#include <vector>

#include "character.hpp"
#include "companions.hpp"
#include "dataalloc.hpp"
#include "dataread.hpp"
#include "collision.hpp"
#include "editground.hpp"
#include "editloop.hpp"
#include "editloop3.hpp"
#include "editmapscript.hpp"
#include "frame.hpp"
#include "frameattr.hpp"
#include "dngstatusdata.hpp"
#include "gamepad.hpp"
#include "localize/localize.hpp"
#include "main.hpp"
#include "mapparts.hpp"
#include "menu_draw.hpp"
#include "mglib.hpp"
#include "npcharacter.hpp"
#include "itemdata.hpp"
#include "savedata.hpp"
#include "texture.hpp"
#include "ui/framework.hpp"

namespace dc::game::companions {

using namespace dc::localize;

namespace {

constexpr float kFollow = 18.0f;
constexpr float kSnap = 160.0f;
constexpr float kTalkReach = 24.0f; // past kFollow, so a companion waiting behind can be reached by turning round
constexpr float kGreetReach = 70.0f; // a Loyal companion at home comes to Toan once he comes this close
constexpr int   kSitAfter = 240;     // frames a Loyal follower stands still before resting
constexpr float kFlyHeight = 9.0f;   // how high a flier follows above the ground
constexpr float kHopHeight = 10.0f;  // the top of a flier's arc between two spots at home
constexpr float kBound = 1.8f;       // a hopper's bound: how high
constexpr float kBoundLength = 7.0f; // and how far
constexpr int   kBrownboo = 14;      // MapNo of Brownboo Village, which has no Georama

/** One companion in town: the one living here, or the one with the party. */
struct TownPet {
    int            index = -1; // roster index, -1 for none
    int            block = 68; // texture block: free in town (villagers use 54-63, interiors 50-54)
    CDataAlloc2<1> buffer{-1};
    CCharacter     chara;
    Look           look{};
    std::string    model;       // the file loaded, to notice the dog putting its bandana on
    bool           loaded = false;
    bool           snap = true;

    // The home routine: where it is heading, and how long it waits once there.
    sceVu0FVECTOR target{};
    bool          has_target = false;
    int           wait = 0;
    int           period = -1;
    float         journey = 0.0f; // a flier's trip: its length (0 between trips) and starting height
    float         from_y = 0.0f;

    int   still = 0;      // frames the follower has stood still
    bool  greeted = false; // a Loyal companion has come to greet Toan this visit
    float lift = 0.0f;    // a flying follower's height above the ground
    float hop = 0.0f;     // a hopper's distance along its bounds
    float bob = 0.0f;     // a spirit's float: its phase
    float pace = 0.0f;    // a follower's speed (a frame), eased so its gait stays steady
};

TownPet s_home;   // the companion who lives in this town, at home
TownPet s_spirit; // a second one living here: the familiar beside the dog in Norune
TownPet s_third;  // and a third: the dragon in Norune
TownPet s_party;  // the one with the party, following

struct Routine {
    float radius;  // how far past its home's walls it roams
    float speed;   // per frame
    int   wait_min;
    int   wait_max; // 0: once there it stays
    bool  roof;     // the owl: asleep on the shop's roof
};

// The hare's home in Brownboo: the grassy bank by the water south-west of the entrance boardwalk, measured in
// game (x, y, z). The first is its burrow up the bank, where it sleeps out the day; it roams between the others
// at dawn, dusk and night. The bank rises evenly, so straight hops between them stay on the grass.
constexpr std::array<std::array<float, 3>, 7> kBurrowSpots = {{
    {-216.3f, 9.0f, -178.0f},
    {-201.1f, 1.3f, -155.0f},
    {-197.6f, 1.3f, -160.8f},
    {-206.2f, 4.6f, -168.6f},
    {-212.3f, 5.5f, -166.9f},
    {-220.9f, 6.6f, -158.3f},
    {-209.3f, 4.5f, -164.6f},
}};

// The dog: morning walks around the house, the day plays outside, evening sits by it, night sleeps there.
// The owl keeps owl hours: asleep on the shop's roof through the day, out and about from evening to morning.
Routine RoutineFor(int index, int period) {
    if (index == 7) {
        // The dragon shuns the daylight: it sleeps in the shadows behind Toan's house through the day and glides
        // about the village after dark.
        switch (period) {
            case ED_TIME_MORNING:
                return {30.0f, 0.4f, 300, 700, false};
            case ED_TIME_DAY:
                return {10.0f, 0.3f, 0, 0, false};
            case ED_TIME_EVENING:
                return {80.0f, 0.6f, 90, 240, false};
            default:
                return {120.0f, 0.7f, 60, 200, false};
        }
    }
    if (index == 6) {
        // The familiar keeps night hours: it dozes by Dran's Windmill through the day and drifts far and wide after
        // dark, when its stars show best.
        switch (period) {
            case ED_TIME_MORNING:
                return {50.0f, 0.45f, 200, 500, false};
            case ED_TIME_DAY:
                return {12.0f, 0.3f, 0, 0, false};
            case ED_TIME_EVENING:
                return {90.0f, 0.6f, 90, 240, false};
            default:
                return {130.0f, 0.65f, 60, 200, false};
        }
    }
    if (index == 5) {
        // The bot patrols around the Lookout by day and powers down beside it at night.
        switch (period) {
            case ED_TIME_MORNING:
                return {60.0f, 0.5f, 200, 500, false};
            case ED_TIME_DAY:
                return {80.0f, 0.6f, 150, 400, false};
            case ED_TIME_EVENING:
                return {40.0f, 0.45f, 300, 700, false};
            default:
                return {8.0f, 0.3f, 0, 0, false};
        }
    }
    if (index == 4) {
        // The fox keeps desert hours: curled up in the den's shade through the heat, out and about from dusk to dawn.
        switch (period) {
            case ED_TIME_MORNING:
                return {40.0f, 0.5f, 240, 600, false};
            case ED_TIME_DAY:
                return {10.0f, 0.35f, 0, 0, false};
            case ED_TIME_EVENING:
                return {100.0f, 0.9f, 60, 200, false};
            default:
                return {110.0f, 0.9f, 60, 180, false};
        }
    }
    if (index == 3) {
        // The cat: waits by the fish store in the morning, naps through the day, prowls at dusk, curls up at night.
        switch (period) {
            case ED_TIME_MORNING:
                return {30.0f, 0.4f, 300, 700, false};
            case ED_TIME_DAY:
                return {20.0f, 0.35f, 600, 1200, false};
            case ED_TIME_EVENING:
                return {90.0f, 0.8f, 90, 240, false};
            default:
                return {10.0f, 0.35f, 0, 0, false};
        }
    }
    if (index == 2) {
        switch (period) {
            case ED_TIME_DAY:
                return {0.0f, 0.7f, 0, 0, false};
            case ED_TIME_MORNING:
                return {0.0f, 0.7f, 200, 500, false};
            default:
                return {0.0f, 0.8f, 90, 300, false};
        }
    }
    if (index == 1) {
        switch (period) {
            case ED_TIME_MORNING:
                return {40.0f, 0.8f, 300, 600, false};
            case ED_TIME_DAY:
                return {0.0f, 0.8f, 0, 0, true};
            case ED_TIME_EVENING:
                return {70.0f, 0.9f, 120, 300, false};
            default:
                return {110.0f, 1.0f, 60, 180, false};
        }
    }
    switch (period) {
        case ED_TIME_MORNING:
            return {80.0f, 0.35f, 120, 300, false};
        case ED_TIME_DAY:
            return {150.0f, 0.9f, 30, 120, false};
        case ED_TIME_EVENING:
            return {45.0f, 0.35f, 0, 0, false};
        default:
            return {12.0f, 0.35f, 0, 0, false}; // asleep against the house
    }
}

// The georama part a companion's home is built around: Norune's plot 0 (Toan's house), Matataki's 14 (the
// Wise Owl shop), Queens' 0 (Ruty's fish store), Muska Lacka's 11 (the oasis), Yellow Drops' 13 (the Lookout),
// and Norune's 8 for the familiar (Dran's Windmill).
int HomePart(int index) {
    return index == 1 ? 14 : index == 4 ? 11 : index == 5 ? 13 : index == 6 ? 8 : 0;
}

// The companion's menu: -1 closed; otherwise the row the cursor is on. A message line shows after a choice.
constexpr int kMenuRows = 4;
int         s_menu = -1;
TownPet        *s_talk = nullptr; // whom the menu is for
int         s_menu_frames = 0;
std::string s_message;
int         s_message_frames = 0;
int         s_release = 0;
TownPet        *s_hint = nullptr;

CMapParts *Home(const TownPet &pet) {
    return pEditGround != nullptr ? pEditGround->GetPartsObject(HomePart(pet.index)) : nullptr;
}

// The hare's home is its spots in Brownboo; the others' is their georama part.
bool HasHome(const TownPet &pet) {
    return pet.index == 2 ? MapNo == kBrownboo && !kBurrowSpots.empty() : Home(pet) != nullptr;
}

bool AtHome(const TownPet &pet) {
    return pet.index >= 0 && Unlocked(pet.index) && ActiveIndex() != pet.index && MapNo == HomeTown(pet.index) &&
           HasHome(pet);
}

bool Shown(const TownPet &pet) {
    if (!pet.loaded || EdInteriorFlag != 0 || GameMode == ED_MODE_GEORAMA || GameMode == ED_MODE_EVENT) {
        return false;
    }
    return &pet == &s_party ? pet.index >= 0 && pet.index == ActiveIndex() : AtHome(pet);
}

float GroundY(float x, float y, float z) {
    if (pEditGround != nullptr && pEditGround->GetAreaCode(x, y, z) >= 0) {
        return pEditGround->GetAlt(x, y, z);
    }
    return y;
}

constexpr float kCalm = 0.05f;   // keys a frame a sculpted pet's idle and rest play at: a loop of about 3 s
constexpr float kTrotMax = 1.1f; // keys a frame a trot plays at most before it breaks into a gallop

void SetMotion(TownPet &pet, int motion) {
    if (pet.chara.motion_no != motion) {
        pet.chara.motion_no = motion;
        pet.chara.motion_flags = 0;
        const bool still = motion == pet.look.idle || motion == pet.look.rest;
        pet.chara.motion_speed = pet.look.walk_reach > 0.0f && still ? kCalm : -1.0f;
    }
}

// Moving step a frame: a sculpted pet's trot or gallop played as fast as the ground goes by, so its paws stay where
// they land (a gallop once a trot would blur); the others take their run above run_above, at the motions' own pace.
void Gait(TownPet &pet, float step, float run_above) {
    const Look &look = pet.look;
    if (look.walk_reach <= 0.0f) {
        SetMotion(pet, step > run_above ? look.run : look.walk);
        return;
    }
    const float trot = look.walk_reach * look.scale;
    const bool  galloping = look.run != look.walk && pet.chara.motion_no == look.run;
    const bool  run = step > trot * (galloping ? kTrotMax * 0.75f : kTrotMax);
    SetMotion(pet, run ? look.run : look.walk);
    pet.chara.motion_speed = std::clamp(step / ((run ? look.run_reach : look.walk_reach) * look.scale), 0.08f, 2.4f);
}

// Moves toward a point at speed along the ground (a flier: at its lift above it); returns true once there.
bool MoveToward(TownPet &pet, const float *goal, float speed) {
    const float dx = goal[0] - pet.chara.pos[0];
    const float dz = goal[2] - pet.chara.pos[2];
    const float distance = std::sqrt(dx * dx + dz * dz);
    if (distance <= speed) {
        return true;
    }
    sceVu0FVECTOR next = {pet.chara.pos[0] + dx / distance * speed, 0.0f, pet.chara.pos[2] + dz / distance * speed, 1.0f};
    next[1] = GroundY(next[0], goal[1], next[2]) + pet.lift;
    pet.chara.SetPosition(next);
    pet.chara.SetRotation(0.0f, std::atan2(dx, dz), 0.0f);
    return false;
}

// A trip between two spots at home: walking for the dog, an arc through the air for the owl (from its
// starting height to the goal's, which may be a roof). Returns true once there.
bool Travel(TownPet &pet, const float *goal, float speed) {
    if (pet.look.hops) {
        // Bound by bound from its starting height to the goal's (Brownboo has no georama ground to follow).
        const float dx = goal[0] - pet.chara.pos[0];
        const float dz = goal[2] - pet.chara.pos[2];
        const float distance = std::sqrt(dx * dx + dz * dz);
        if (pet.journey <= 0.0f) {
            pet.journey = std::max(distance, 1.0f);
            pet.from_y = pet.chara.pos[1];
            pet.hop = 0.0f;
        }
        if (distance <= speed) {
            sceVu0FVECTOR at = {goal[0], goal[1], goal[2], 1.0f};
            pet.chara.SetPosition(at);
            pet.journey = 0.0f;
            return true;
        }
        pet.hop += speed;
        const float   progress = std::clamp(1.0f - (distance - speed) / pet.journey, 0.0f, 1.0f);
        sceVu0FVECTOR next = {pet.chara.pos[0] + dx / distance * speed, 0.0f, pet.chara.pos[2] + dz / distance * speed, 1.0f};
        next[1] = pet.from_y + (goal[1] - pet.from_y) * progress + kBound * std::abs(std::sin(3.1416f * pet.hop / kBoundLength));
        pet.chara.SetPosition(next);
        pet.chara.SetRotation(0.0f, std::atan2(dx, dz), 0.0f);
        return false;
    }
    if (!pet.look.flies) {
        return MoveToward(pet, goal, speed);
    }
    const float dx = goal[0] - pet.chara.pos[0];
    const float dz = goal[2] - pet.chara.pos[2];
    const float distance = std::sqrt(dx * dx + dz * dz);
    if (pet.journey <= 0.0f) {
        pet.journey = std::max(distance, 1.0f);
        pet.from_y = pet.chara.pos[1];
    }
    if (distance <= speed) {
        sceVu0FVECTOR at = {goal[0], goal[1], goal[2], 1.0f};
        pet.chara.SetPosition(at);
        pet.journey = 0.0f;
        return true;
    }
    const float   progress = std::clamp(1.0f - (distance - speed) / pet.journey, 0.0f, 1.0f);
    sceVu0FVECTOR next = {pet.chara.pos[0] + dx / distance * speed, 0.0f, pet.chara.pos[2] + dz / distance * speed, 1.0f};
    next[1] = pet.from_y + (goal[1] - pet.from_y) * progress + kHopHeight * std::sin(3.1416f * progress);
    pet.chara.SetPosition(next);
    pet.chara.SetRotation(0.0f, std::atan2(dx, dz), 0.0f);
    return false;
}

// Eases a flier's height toward up (in the air) or down (landed).
void Lift(TownPet &pet, bool up) {
    if (!pet.look.flies) {
        pet.lift = 0.0f;
        return;
    }
    pet.lift = up ? std::min(kFlyHeight, pet.lift + 0.6f) : std::max(0.0f, pet.lift - 0.25f);
}

// Holds a flier at its lift over the ground under it (it settles as the lift comes down).
void Hover(TownPet &pet, float near_y) {
    if (pet.look.flies) {
        sceVu0FVECTOR at = {pet.chara.pos[0], GroundY(pet.chara.pos[0], near_y, pet.chara.pos[2]) + pet.lift, pet.chara.pos[2], 1.0f};
        pet.chara.SetPosition(at);
    }
}

// A spot on open ground around a companion's home, up to radius past its walls and level with it. The
// georama's own free-cell picker is too coarse here (two cells near Toan's house), so spots are drawn and
// checked. near: its position, to keep the next spot on the same side of the home (it goes straight there,
// with no collision); null for anywhere around it.
bool PickHomeSpot(const TownPet &pet, sceVu0FVECTOR out, float radius, const float *near) {
    CMapParts *home = Home(pet);
    if (home == nullptr) {
        return false;
    }
    const float extent_x = std::max(std::abs(home->bound.max[0]), std::abs(home->bound.min[0]));
    const float extent_z = std::max(std::abs(home->bound.max[2]), std::abs(home->bound.min[2]));
    const float clear = std::sqrt(extent_x * extent_x + extent_z * extent_z) + 4.0f;
    const float base = near != nullptr ? std::atan2(near[0] - home->pos[0], near[2] - home->pos[2]) : 0.0f;
    const float spread = near != nullptr ? 1.2f : 3.1416f;
    for (int attempt = 0; attempt < 24; attempt++) {
        const float angle = base + spread * (static_cast<float>(std::rand() % 2001) / 1000.0f - 1.0f);
        const float reach = clear + radius * static_cast<float>(std::rand() % 1001) / 1000.0f;
        const float x = home->pos[0] + std::sin(angle) * reach;
        const float z = home->pos[2] + std::cos(angle) * reach;
        if (pEditGround->GetAreaCode(x, home->pos[1], z) < 0) {
            continue;
        }
        const float y = pEditGround->GetAlt(x, home->pos[1], z);
        CMapParts *other = pEditGround->GetParts(x, y, z);
        if (std::abs(y - home->pos[1]) > 6.0f || (other != nullptr && other != home)) {
            continue;
        }
        out[0] = x;
        out[1] = y;
        out[2] = z;
        return true;
    }
    return false;
}

// The owl's daytime perch: the top of the shop, over its middle (the roof's ridge).
bool RoofSpot(const TownPet &pet, sceVu0FVECTOR out) {
    CMapParts *home = Home(pet);
    if (home == nullptr) {
        return false;
    }
    out[0] = home->pos[0];
    out[1] = home->pos[1] + home->bound.max[1];
    out[2] = home->pos[2];
    return true;
}

// The hare's next spot: its burrow (the first) to sleep out the day, else one of the others, a new one each time.
bool BurrowSpot(const Routine &routine, sceVu0FVECTOR out, const float *near) {
    if (kBurrowSpots.empty()) {
        return false;
    }
    std::size_t pick = 0;
    if (routine.wait_max != 0 && kBurrowSpots.size() > 1) {
        for (int attempt = 0; attempt < 8; attempt++) {
            pick = 1 + static_cast<std::size_t>(std::rand()) % (kBurrowSpots.size() - 1);
            if (near == nullptr || std::abs(kBurrowSpots[pick][0] - near[0]) + std::abs(kBurrowSpots[pick][2] - near[2]) > 4.0f) {
                break;
            }
        }
    }
    out[0] = kBurrowSpots[pick][0];
    out[1] = kBurrowSpots[pick][1];
    out[2] = kBurrowSpots[pick][2];
    return true;
}

bool PickSpot(const TownPet &pet, const Routine &routine, sceVu0FVECTOR out, const float *near) {
    if (pet.index == 2) {
        return BurrowSpot(routine, out, near);
    }
    return routine.roof ? RoofSpot(pet, out) : PickHomeSpot(pet, out, routine.radius, near);
}

void FollowStep(TownPet &pet, bool walking) {
    sceVu0FVECTOR player;
    sceVu0FVECTOR rotation;
    Chara->GetPosition(player);
    Chara->GetRotation(rotation);

    const float dx = player[0] - pet.chara.pos[0];
    const float dz = player[2] - pet.chara.pos[2];
    const float distance = std::sqrt(dx * dx + dz * dz);

    if (pet.snap || distance > kSnap) {
        const float x = player[0] - std::sin(rotation[1]) * kFollow;
        const float z = player[2] - std::cos(rotation[1]) * kFollow;
        pet.lift = 0.0f;
        sceVu0FVECTOR behind = {x, GroundY(x, player[1], z), z, 1.0f};
        pet.chara.SetPosition(behind);
        pet.chara.SetRotation(0.0f, rotation[1], 0.0f);
        SetMotion(pet, pet.look.idle);
        pet.snap = false;
        return;
    }

    const float excess = distance - kFollow;
    if (!walking || excess <= 0.5f) {
        pet.pace = 0.0f;
        pet.still++;
        // A flier hangs in the air a moment before it lands.
        Lift(pet, pet.still < 20);
        Hover(pet, player[1]);
        if (pet.lift > 0.3f) {
            SetMotion(pet, pet.look.walk);
        } else {
            SetMotion(pet, pet.still > kSitAfter && Loyal(Id(pet.index)) ? pet.look.rest : pet.look.idle);
        }
        return;
    }
    pet.still = 0;
    Lift(pet, true);

    // Close the gap faster the further behind it falls, so it keeps pace with a walking or a running player; the
    // speed eases there (no lurching at a fixed speed), so the gait it plays stays steady.
    pet.pace += (std::min(excess * 0.2f, 3.2f) - pet.pace) * 0.2f;
    const float step = std::min(excess, std::max(pet.pace, 0.05f));
    MoveToward(pet, player, step);
    if (pet.look.hops) {
        pet.hop += step;
        sceVu0FVECTOR at = {pet.chara.pos[0], pet.chara.pos[1] + kBound * std::abs(std::sin(3.1416f * pet.hop / kBoundLength)),
                            pet.chara.pos[2], 1.0f};
        pet.chara.SetPosition(at);
    }
    Gait(pet, step, 1.4f);
}

void HomeStep(TownPet &pet, bool walking) {
    const int     period = EdGetTime(NowTime);
    const Routine routine = RoutineFor(pet.index, period);

    if (pet.snap || period != pet.period) {
        const bool appear = pet.snap;
        pet.period = period;
        pet.has_target = false;
        pet.journey = 0.0f;
        pet.wait = 0;
        pet.snap = false;
        if (appear) {
            sceVu0FVECTOR spot;
            if (!PickSpot(pet, routine, spot, nullptr)) {
                pet.loaded = false; // nowhere to be: stay out of sight this visit
                std::println("companions: {} has nowhere to be at home", Id(pet.index));
                return;
            }
            spot[3] = 1.0f;
            pet.chara.SetPosition(spot);
            pet.chara.SetRotation(0.0f, static_cast<float>(std::rand() % 628) / 100.0f, 0.0f);
            SetMotion(pet, routine.wait_max == 0 ? pet.look.rest : pet.look.idle);
            if (routine.wait_max == 0) {
                pet.wait = -1; // settled for the night (the owl: for the day)
            }
        }
    }

    if (!walking) {
        return;
    }

    // A Loyal companion comes to Toan once a visit, then goes back to its routine.
    if (!pet.greeted && Loyal(Id(pet.index)) && pet.journey <= 0.0f) {
        sceVu0FVECTOR player;
        Chara->GetPosition(player);
        const float dx = player[0] - pet.chara.pos[0];
        const float dz = player[2] - pet.chara.pos[2];
        const float distance = std::sqrt(dx * dx + dz * dz);
        if (distance < kGreetReach && std::abs(player[1] - pet.chara.pos[1]) < 12.0f) {
            if (distance <= kFollow) {
                Lift(pet, false);
                Hover(pet, player[1]);
                if (pet.lift <= 0.0f) {
                    pet.greeted = true;
                    pet.has_target = false;
                    pet.wait = 180;
                    pet.chara.SetRotation(0.0f, std::atan2(dx, dz), 0.0f);
                    SetMotion(pet, pet.look.rest);
                }
            } else {
                Lift(pet, true);
                MoveToward(pet, player, 1.2f);
                Gait(pet, 1.2f, 0.0f);
            }
            return;
        }
    }

    if (!pet.has_target) {
        if (pet.wait < 0) {
            SetMotion(pet, pet.look.rest);
            return;
        }
        if (pet.wait > 0) {
            pet.wait--;
            return;
        }
        if (!PickSpot(pet, routine, pet.target, pet.chara.pos)) {
            pet.wait = 120;
            return;
        }
        pet.has_target = true;
        pet.journey = 0.0f;
    }

    if (Travel(pet, pet.target, routine.speed)) {
        pet.has_target = false;
        pet.lift = 0.0f;
        if (routine.wait_max == 0) {
            pet.wait = -1;
            SetMotion(pet, pet.look.rest);
        } else {
            pet.wait = routine.wait_min + std::rand() % (routine.wait_max - routine.wait_min + 1);
            SetMotion(pet, pet.look.idle);
        }
    } else {
        Gait(pet, routine.speed, 0.6f);
    }
}

// Within reach and in front of Toan (about 60 degrees either side), as villagers are talked to, and not up
// on a roof.
bool InTalkReach(const TownPet &pet) {
    sceVu0FVECTOR player;
    sceVu0FVECTOR rotation;
    Chara->GetPosition(player);
    Chara->GetRotation(rotation);
    const float dx = pet.chara.pos[0] - player[0];
    const float dz = pet.chara.pos[2] - player[2];
    const float distance = std::sqrt(dx * dx + dz * dz);
    if (distance >= kTalkReach || std::abs(pet.chara.pos[1] - player[1]) > 12.0f) {
        return false;
    }
    return distance < 1.0f || (dx * std::sin(rotation[1]) + dz * std::cos(rotation[1])) > 0.5f * distance;
}

std::string Text(const std::string &key, const char *english) {
    return LocalizeText("companions.town." + key, english);
}

// A line in the companion's own voice: "dog.petted", "owl.petted", "hare.petted", "cat.petted", "fox.petted".
std::string Says(const TownPet &pet, const char *what, const char *dog, const char *owl, const char *hare, const char *cat,
                 const char *fox, const char *bot, const char *familiar, const char *dragon) {
    const char *english = pet.index == 7   ? dragon
                          : pet.index == 6 ? familiar
                          : pet.index == 5 ? bot
                          : pet.index == 4 ? fox
                          : pet.index == 3 ? cat
                          : pet.index == 2 ? hare
                          : pet.index == 1 ? owl
                                           : dog;
    return LocalizeFormat(Text(std::string(Id(pet.index)) + "." + what, english), {Name(pet.index)});
}

std::array<std::string, kMenuRows> MenuRows(const TownPet &pet) {
    return {Text("pet", "Pet"), Text("feed", "Feed"),
            &pet == &s_party ? Text("send_home", "Send home") : Text("take_along", "Take along"),
            Text("leave", "Leave it be")};
}

// Shows text, with any bond stage just reached on a line of its own.
void ShowMessage(std::string text) {
    const std::string news = TakeBondNews();
    s_message = news.empty() ? std::move(text) : text + "\n{highlight}" + news + "{/color}";
    s_message_frames = 0;
}

// Takes one of the companion's foods from the backpack: Bread, Cheese or Premium Chicken for the dog, a
// Battan, a Minon (bait bugs) or Premium Chicken for the owl, a Carrot, a Potato Cake or Bread for the hare, a
// Petite Fish, Cheese or Premium Chicken for the cat, Scorpion Jerky, a Battan or Premium Chicken for the fox,
// Repair Powder for the bot, Holy Water, a Fish Candy or Cheese for the familiar, a Fire Gem, Bomb Nuts or Premium
// Chicken for the dragon. False when there is none.
bool TakeFood(int index) {
    CDngStatusData *status = SaveData != nullptr ? SaveData->GetDngStatus() : nullptr;
    if (status == nullptr) {
        return false;
    }
    const std::array<int, 3> food = index == 7   ? std::array<int, 3>{ITEM_FIRE_GEM, ITEM_BOMB_NUTS, ITEM_PREMIUM_CHICKEN}
                                    : index == 6 ? std::array<int, 3>{ITEM_HOLY_WATER, ITEM_FISH_CANDY, ITEM_CHEESE}
                                    : index == 5 ? std::array<int, 3>{ITEM_REPAIR_POWDER, ITEM_REPAIR_POWDER, ITEM_REPAIR_POWDER}
                                    : index == 4 ? std::array<int, 3>{ITEM_SCORPION_JERKY, ITEM_BATTAN, ITEM_PREMIUM_CHICKEN}
                                    : index == 3 ? std::array<int, 3>{ITEM_PETITE_FISH, ITEM_CHEESE, ITEM_PREMIUM_CHICKEN}
                                    : index == 2 ? std::array<int, 3>{ITEM_CARROT, ITEM_POTATO_CAKE, ITEM_BREAD}
                                    : index == 1 ? std::array<int, 3>{ITEM_BATTAN, ITEM_MINON, ITEM_PREMIUM_CHICKEN}
                                                 : std::array<int, 3>{ITEM_BREAD, ITEM_CHEESE, ITEM_PREMIUM_CHICKEN};
    return std::ranges::any_of(food, [status](int item) { return status->LostItem(item) >= 0; });
}

// Loads a companion's model (LookOf: the dog with its bandana once Inseparable) into the pet's own arena.
void LoadModel(TownPet &pet, int index) {
    pet.loaded = false;
    pet.snap = true;
    pet.index = index;
    pet.lift = 0.0f;
    pet.journey = 0.0f;
    pet.chara.ambient_offset[0] = pet.chara.ambient_offset[1] = pet.chara.ambient_offset[2] = 0.0f; // the familiar's glow
    if (index < 0) {
        return;
    }
    pet.look = LookOf(index);
    pet.model = pet.look.model;
    SetDataBuffer(&pet.buffer, 0x10000);
    pet.chara.Initialize();
    char info[] = "info.cfg";
    if (!LoadFile2(const_cast<char *>(pet.look.model), read_buffer, nullptr, 0)) {
        std::println("companions: no {}", pet.look.model);
        return;
    }
    pet.chara.LoadPackData2(read_buffer, info, &pet.buffer, pet.block, &pet.buffer, 0);
    if (pet.chara.frame == nullptr) {
        std::println("companions: {} model failed to load in town", Id(index));
        return;
    }

    CFrameAttr attr;
    attr.clip_enable = false;
    attr.fog_enable = true;
    pet.chara.frame->SetAttr(attr, 1, 4);
    pet.chara.SetScale(pet.look.scale, pet.look.scale, pet.look.scale);
    pet.chara.motion_no = pet.look.idle;
    pet.chara.motion_flags = 0;
    pet.chara.motion_speed = -1.0f;
    pet.loaded = true;
}

// Reloads a pet whose companion or look changed (sent along, or the dog's bandana), keeping it where it is.
void Refresh(TownPet &pet, int index) {
    if (index == pet.index && (index < 0 || std::strcmp(LookOf(index).model, pet.model.c_str()) == 0)) {
        return;
    }
    const bool        keep = index == pet.index && pet.loaded && !pet.snap;
    sceVu0FVECTOR     at = {pet.chara.pos[0], pet.chara.pos[1], pet.chara.pos[2], 1.0f};
    const CVector3_f_ facing = pet.chara.rotation;
    const int         motion = pet.chara.motion_no;
    LoadModel(pet, index);
    if (keep && pet.loaded) {
        pet.chara.SetPosition(at);
        pet.chara.SetRotation(facing);
        SetMotion(pet, motion);
        pet.snap = false;
    }
}

// The companion who lives in this town (nth 0), or a second or third one living here too (nth 1, 2), if any.
int Resident(int nth) {
    for (int i = 0; i < 8; i++) {
        if (HomeTown(i) == MapNo && nth-- == 0) {
            return i;
        }
    }
    return -1;
}

void Reset(TownPet &pet) {
    pet.loaded = false;
    pet.index = -1;
    pet.snap = true;
    pet.has_target = false;
    pet.period = -1;
    pet.still = 0;
    pet.greeted = false;
}

} // namespace

void TownLoad() {
    s_home.block = 68;
    s_party.block = 69;
    s_spirit.block = 70; // free in town too: the dungeon's 70 and 71 are its own
    s_third.block = 71;
    Reset(s_home);
    Reset(s_spirit);
    Reset(s_third);
    Reset(s_party);
    s_menu = -1;
    s_talk = nullptr;
    s_hint = nullptr;
    s_message.clear();

    // The resident is loaded even before it has joined: its Atla can arrive after the town loads, and it
    // appears at home as its arrival scene ends.
    LoadModel(s_home, Resident(0));
    LoadModel(s_spirit, Resident(1));
    LoadModel(s_third, Resident(2));
    LoadModel(s_party, ActiveIndex());
}

void TownStep() {
    Refresh(s_home, Resident(0));
    Refresh(s_spirit, Resident(1));
    Refresh(s_third, Resident(2));
    Refresh(s_party, ActiveIndex());

    const bool walking = GameMode == ED_MODE_WALK && !ReunionShowing();
    for (TownPet *pet : {&s_home, &s_spirit, &s_third, &s_party}) {
        if (!Shown(*pet)) {
            pet->snap = true;
            continue;
        }
        if (pet == &s_party) {
            FollowStep(*pet, walking);
        } else {
            HomeStep(*pet, walking);
        }
        if (pet->loaded) {
            pet->chara.Step();
        }
    }
}

void TownDraw() {
    for (TownPet *pet : {&s_home, &s_spirit, &s_third, &s_party}) {
        if (!Shown(*pet) || pet->snap) {
            continue;
        }
        TexManager.ReloadTexture(Vif1Packet, pet->block);
        if (!pet->look.glows) {
            pet->chara.Draw();
            continue;
        }
        // A spirit floats a little above the ground, bobbing, and shines with a light of its own that swells and
        // fades as it breathes (its own ambient, added to the scene's).
        pet->bob += 0.05f;
        const float ground = pet->chara.pos[1];
        const float shine = 0.42f + 0.1f * std::sin(pet->bob * 0.5f);
        pet->chara.pos[1] = ground + 2.5f + 0.7f * std::sin(pet->bob);
        pet->chara.ambient_offset[0] = shine;
        pet->chara.ambient_offset[1] = shine;
        pet->chara.ambient_offset[2] = shine * 1.15f;
        pet->chara.Draw();
        pet->chara.pos[1] = ground;
    }
}

void TownInput(bool can_act) {
    if (s_release > 0) {
        s_release--;
    }

    if (!s_message.empty()) {
        if (++s_message_frames > 20 && GamePad.Down(PAD_CROSS | PAD_CIRCLE)) {
            if (!BubbleTyped()) {
                BubbleFinish();
                return;
            }
            ComMenuSePlay(MENU_SOUND_CONFIRM);
            s_message.clear();
            s_release = 10;
        }
        return;
    }

    if (s_menu >= 0 && s_talk != nullptr) {
        if (++s_menu_frames < 8) {
            return;
        }
        if (GamePad.Down(PAD_UP)) {
            s_menu = (s_menu + kMenuRows - 1) % kMenuRows;
            ComMenuSePlay(MENU_SOUND_CURSOR);
        }
        if (GamePad.Down(PAD_DOWN)) {
            s_menu = (s_menu + 1) % kMenuRows;
            ComMenuSePlay(MENU_SOUND_CURSOR);
        }
        if (GamePad.Down(PAD_CIRCLE)) {
            ComMenuSePlay(MENU_SOUND_REFUSE);
            s_menu = -1;
            s_release = 10;
        } else if (GamePad.Down(PAD_CROSS)) {
            ComMenuSePlay(MENU_SOUND_CONFIRM);
            TownPet      &pet = *s_talk;
            const int index = pet.index;
            const int choice = s_menu;
            s_menu = -1;
            if (choice == 0) {
                companions::Pet(index); // a bond point once a day; petting again is still welcome
                SetMotion(pet, pet.look.rest);
                ShowMessage(Says(pet, "petted", "%1 rolls over, tail thumping the ground.", "%1 closes its eyes and leans into your hand.",
                                 "%1 flattens its long ears and leans into your hand.",
                                 "%1 purrs and butts its head against your hand.",
                                 "%1 flattens its big ears and nuzzles your hand.",
                                 "%1 beeps happily and spins in a little circle.",
                                 "%1 purrs, and its stripes glow a little brighter.",
                                 "%1 curls its tail round your arm and puffs a warm little cloud of smoke."));
            } else if (choice == 1) {
                if (FedToday(index)) {
                    ShowMessage(Says(pet, "not_hungry", "%1 has eaten today and isn't hungry.", "%1 has eaten today and only blinks at you.",
                                     "%1 has eaten today and only twitches its nose at you.",
                                     "%1 has eaten today and only flicks its tail at you.",
                                     "%1 has eaten today and only twitches its ears at you.",
                                     "%1 is fully charged today and only blinks at you.",
                                     "%1 has eaten today and only blinks its golden eyes at you.",
                                     "%1 has eaten today and only blinks its violet eyes at you."));
                } else if (TakeFood(index)) {
                    Feed(index);
                    SetMotion(pet, pet.look.rest);
                    ShowMessage(Says(pet, "fed", "%1 gobbles it up and licks the bowl clean.", "%1 snaps it up and fluffs out its feathers.",
                                     "%1 nibbles it down to the last crumb, whiskers twitching.",
                                     "%1 wolfs it down and washes its whiskers.",
                                     "%1 snaps it up and licks its whiskers.",
                                     "%1 takes the powder in a puff and its eye glows bright.",
                                     "%1 laps it up, and stars shimmer along its tails.",
                                     "%1 crunches it up, and embers glow along its belly."));
                } else {
                    ShowMessage(Says(pet, "no_food", "Nothing %1 would eat. Bread, Cheese or Premium Chicken would do.",
                                     "Nothing %1 would eat. A Battan, a Minon or Premium Chicken would do.",
                                     "Nothing %1 would eat. A Carrot, a Potato Cake or Bread would do.",
                                     "Nothing %1 would eat. A Petite Fish, Cheese or Premium Chicken would do.",
                                     "Nothing %1 would eat. Scorpion Jerky, a Battan or Premium Chicken would do.",
                                     "Nothing %1 can use. It runs on Repair Powder.",
                                     "Nothing %1 would take. Holy Water, a Fish Candy or Cheese would do.",
                                     "Nothing %1 would eat. A Fire Gem, Bomb Nuts or Premium Chicken would do."));
                }
            } else if (choice == 2) {
                const bool sending_home = &pet == &s_party;
                SetWithParty(index, !sending_home);
                ShowMessage(sending_home ? Says(pet, "went_home", "%1 trots off toward home.", "%1 flies off toward the Wise Owl shop.",
                                                "%1 bounds off toward its burrow.", "%1 strolls off toward the fish store.",
                                                "%1 slips off toward its den by the oasis.",
                                                "%1 clanks off toward the Lookout.",
                                                "%1 drifts off toward Dran's Windmill.",
                                                "%1 glides off toward the shadows behind your house.")
                                         : Says(pet, "came_along", "%1 bounds to your side, ready to go.", "%1 hops onto your shoulder, ready to go.",
                                                "%1 hops to your side, ready to go.", "%1 trots to your side, tail held high.",
                                                "%1 pads to your side, ears held high.",
                                                "%1 rolls to your side, eye blinking.",
                                                "%1 floats to your side, both tails curling.",
                                                "%1 coils round its orb and floats to your side."));
            } else {
                s_release = 10;
            }
        }
        return;
    }

    // A bond stage reached in a dungeon is told once the player is free to read it.
    if (can_act && !ReunionShowing() && MenuUnlocked()) {
        const std::string news = TakeBondNews();
        if (!news.empty()) {
            ComMenuSePlay(MENU_SOUND_CONFIRM);
            s_message = "{highlight}" + news + "{/color}";
            s_message_frames = 0;
            return;
        }
    }

    s_hint = nullptr;
    if (can_act && !ReunionShowing()) {
        for (TownPet *pet : {&s_party, &s_home, &s_spirit, &s_third}) {
            if (Shown(*pet) && !pet->snap && InTalkReach(*pet)) {
                s_hint = pet;
                break;
            }
        }
    }
    if (s_hint != nullptr && s_release == 0 && GamePad.Down(PAD_CROSS)) {
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        s_talk = s_hint;
        s_menu = 0;
        s_menu_frames = 0;
        s_hint = nullptr;
    }
}

bool TownBusy() {
    return ReunionShowing() || s_menu >= 0 || !s_message.empty() || s_release > 0;
}

void TownOverlayDraw() {
    bool shown = ReunionDraw();
    if (!shown && !s_message.empty()) {
        BubbleShow(s_message);
        shown = true;
    } else if (!shown && s_menu >= 0 && s_talk != nullptr) {
        // As a villager's choice prompt: the companion's name, then the choices with the hand.
        const auto rows = MenuRows(*s_talk);
        BubbleShow(Name(s_talk->index), rows, s_menu);
        shown = true;
    }
    if (shown) {
        BubbleDraw();
    } else {
        BubbleHide();
    }
}

// ---- The opening: Toan's dog asleep in its bed in his house ------------------------------------------------------
// The bed is the house model's own added object (data/opdat/toan/t0101.mds.add.json, tools/make_dogbed.py); the dog
// is a copy of its model whose motions are made for the bed (pet_motion.py variant bed): idle asleep in a sploot (flat
// on its belly, chin on its paws, hind legs out behind), sit its head up and cocked at the door, one ear up, wagging.

namespace {

TownPet s_opening;
constexpr float kBedX = -41.0f;      // make_dogbed.py BED_CENTER, in the house model's space
constexpr float kBedZ = 1.0f;
constexpr float kCushionTop = 0.9f;  // make_dogbed.py CUSHION_TOP
constexpr float kBedScale = 1.3f;    // as in town
constexpr float kHeadShift = 0.5f;   // the dog lies this far toward the door from the cushion's middle

} // namespace

void OpeningDogLoad() {
    TownPet &dog = s_opening;
    dog.loaded = false;
    dog.block = 68; // free in the opening too (its scenes use 0-26)
    SetDataBuffer(&dog.buffer, 0x10000);
    dog.chara.Initialize();
    char info[] = "info.cfg";
    if (!LoadFile2(const_cast<char *>("gedit/e01/chara/c04dogbed.chr"), read_buffer, nullptr, 0)) {
        std::println("companions: no gedit/e01/chara/c04dogbed.chr");
        return;
    }
    dog.chara.LoadPackData2(read_buffer, info, &dog.buffer, dog.block, &dog.buffer, 0);
    if (dog.chara.frame == nullptr) {
        std::println("companions: the dog's bed model failed to load in the opening");
        return;
    }
    CFrameAttr attr;
    attr.clip_enable = false;
    dog.chara.frame->SetAttr(attr, 1, 4);
    dog.chara.SetScale(kBedScale, kBedScale, kBedScale);
    dog.chara.SetPosition(kBedX, kCushionTop, kBedZ - kHeadShift); // its head toward the front door (-z)
    dog.chara.SetRotation(0.0f, 3.14159265f, 0.0f);
    dog.chara.motion_type.state.blend_step = 0.05f;
    dog.chara.motion_no = 0;
    dog.chara.motion_flags = 0;
    dog.chara.motion_speed = 0.15f;
    dog.loaded = true;
}

// The town's own floor (its collision triangles, what Toan stands on; not the georama areas GroundY reads) under
// (x, z): the highest walkable triangle at most `climb` above y. False where there is none (a canal, off the map).
bool FloorY(float x, float y, float z, float climb, float &out) {
    static std::vector<CCPoly> polys(1200);
    CBoxVu0 box;
    box.min[0] = x - 1.0f, box.min[1] = y - 60.0f, box.min[2] = z - 1.0f, box.min[3] = 1.0f;
    box.max[0] = x + 1.0f, box.max[1] = y + climb, box.max[2] = z + 1.0f, box.max[3] = 1.0f;
    const int count = std::min(pEditGround->PickUpPoly(polys.data(), box, 0), static_cast<int>(polys.size()));
    bool found = false;
    for (int i = 0; i < count; ++i) {
        const float *a = polys[i].vertex[0], *b = polys[i].vertex[1], *c = polys[i].vertex[2];
        // where (x, z) falls in the triangle seen from above (barycentric), and its height there
        const float d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]);
        if (std::abs(d) < 1e-6f) {
            continue; // a wall, edge on from above
        }
        const float u = ((b[2] - c[2]) * (x - c[0]) + (c[0] - b[0]) * (z - c[2])) / d;
        const float v = ((c[2] - a[2]) * (x - c[0]) + (a[0] - c[0]) * (z - c[2])) / d;
        if (u < -0.001f || v < -0.001f || u + v > 1.001f) {
            continue;
        }
        // walkable: no steeper than about 50 degrees
        const float ex[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, ey[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const float n[3] = {ex[1] * ey[2] - ex[2] * ey[1], ex[2] * ey[0] - ex[0] * ey[2], ex[0] * ey[1] - ex[1] * ey[0]};
        if (std::abs(n[1]) < 0.65f * std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2])) {
            continue;
        }
        const float h = u * a[1] + v * b[1] + (1.0f - u - v) * c[1];
        if (h <= y + climb && (!found || h > out)) {
            out = h;
            found = true;
        }
    }
    return found;
}

void FaceSceneGround(int program) {
    struct Spot {
        float d, s; // along Toan's facing, to his right, as tools/make_scenes.py places them (keep in step with it)
    };
    std::vector<Spot> spots;
    switch (program) {
        case 900: spots = {{40, 3}, {22, 2}, {13, 0}}; break;                                    // the dog's last stretch
        case 901: spots = {{28, -30}, {12, 3}}; break;                                           // the elder, Toan's arm
        case 903: spots = {{52, 0}, {39, 0}, {26, 1}, {13, 1}}; break;                           // the hare's bounds
        case 904: spots = {{-34, 6}, {-25, 4}, {-17, 2}, {-9, 0}, {-6.4f, -6.4f}, {0, -9}, {6.4f, -6.4f}, {9, 0}, {26, -28}};
            break;                                                                               // the cat round his legs
        case 905: spots = {{80, 34}, {56, 20}, {35, 11}, {14, 3}, {28, -30}}; break;             // the fox
        case 906: spots = {{90, 0}, {60, 0}, {30, 0}, {14, 0}, {30, -28}}; break;                // the bot
        case 907: spots = {{40, 0}, {14, 4}, {24, -28}}; break;                                  // the familiar, Ruby
        default: return;
    }
    if (pEditGround == nullptr || Chara == nullptr) {
        return;
    }
    sceVu0FVECTOR feet;
    sceVu0FVECTOR rotation;
    Chara->GetPosition(feet);
    Chara->GetRotation(rotation);
    // How many spots stand on ground near Toan's height (further off, the ground may rise or fall a little more).
    auto on_ground = [&](float yaw) {
        int good = 0;
        for (const Spot &spot : spots) {
            const float x = feet[0] + std::sin(yaw) * spot.d + std::cos(yaw) * spot.s;
            const float z = feet[2] + std::cos(yaw) * spot.d - std::sin(yaw) * spot.s;
            const float reach = 1.5f + 0.06f * std::sqrt(spot.d * spot.d + spot.s * spot.s);
            // the spot and a body length round it: an animal at the very lip of a canal hangs half over the water
            bool solid = true;
            for (const auto [dx, dz] : {std::pair{0.0f, 0.0f}, {4.0f, 0.0f}, {-4.0f, 0.0f}, {0.0f, 4.0f}, {0.0f, -4.0f}}) {
                float floor = 0.0f;
                solid = solid && FloorY(x + dx, feet[1], z + dz, reach, floor) && std::abs(floor - feet[1]) <= reach;
            }
            good += solid ? 1 : 0;
        }
        return good;
    };
    {
        std::string heights; // the ground under each spot at his own facing, against his feet (in the log, for tuning)
        for (const Spot &spot : spots) {
            const float x = feet[0] + std::sin(rotation[1]) * spot.d + std::cos(rotation[1]) * spot.s;
            const float z = feet[2] + std::cos(rotation[1]) * spot.d - std::sin(rotation[1]) * spot.s;
            float floor = 0.0f;
            heights += FloorY(x, feet[1], z, 8.0f, floor) ? std::format(" {:.1f}", floor - feet[1]) : std::string(" none");
        }
        std::println("companions: cutscene {} ground under its spots:{}", program, heights);
    }
    float best_yaw = rotation[1];
    int   best = -1;
    for (int k = 0; k <= 12 && best < static_cast<int>(spots.size()); ++k) { // his own facing, then 15 degrees each way
        for (const int sign : {1, -1}) {
            const float yaw = rotation[1] + sign * k * 0.2618f;
            if (const int good = on_ground(yaw); good > best) {
                best = good;
                best_yaw = yaw;
            }
            if (k == 0 || best == static_cast<int>(spots.size())) {
                break;
            }
        }
    }
    if (best_yaw != rotation[1]) {
        Chara->SetRotation(rotation[0], best_yaw, rotation[2]);
        std::println("companions: cutscene {} turned {:.0f} degrees onto ground ({} of {} spots)", program,
                     (best_yaw - rotation[1]) * 57.3f, best, spots.size());
    }
}

void SceneGround() {
    static float s_put[2] = {-1e9f, -1e9f}; // the height this last put each actor at: unchanged, the script has not moved it
    if (!SceneEventActive() || EdEventInfo.main_character == nullptr) {
        s_put[0] = s_put[1] = -1e9f;
        return;
    }
    const float feet = EdEventInfo.main_character->pos[1];
    for (int i = 0; i < std::min(2, EdEventInfo.npc_count); ++i) {
        CCharacter &actor = EdEventInfo.npcs[i];
        if (actor.frame == nullptr || actor.pos[1] == s_put[i]) {
            continue;
        }
        float floor = feet;
        if (!FloorY(actor.pos[0], feet, actor.pos[2], 8.0f, floor)) {
            floor = feet; // nothing under it: leave the height the scene gave
        }
        sceVu0FVECTOR at = {actor.pos[0], actor.pos[1] + floor - feet, actor.pos[2], 1.0f};
        actor.SetPosition(at);
        s_put[i] = actor.pos[1];
    }
}

void OpeningDogDraw(int camera, bool paused) {
    TownPet &dog = s_opening;
    if (!dog.loaded) {
        return;
    }
    // Asleep through the meal; the knock at the door (camera 52) and Paige's greeting (53) get a cocked-head look
    // and a wag, and it flops back to sleep when Toan's mother speaks (54).
    const bool look = camera == 52 || camera == 53;
    dog.chara.motion_no = look ? 1 : 0;
    dog.chara.motion_speed = look ? 0.22f : 0.15f;
    TexManager.ReloadTexture(Vif1Packet, dog.block);
    if (!paused) {
        dog.chara.Step();
    }
    dog.chara.Draw();
}

} // namespace dc::game::companions
