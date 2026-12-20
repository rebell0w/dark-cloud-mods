// Norune Farmyard: a rooster and three hens in the pen beside the Mayor's airship.
//
// The pen itself is data (gedit/e01/scene.scn.add.json + its mesh); its spots and the ground's height inside it are in
// gedit/e01/farmyard.pen.json, written by the mod's tools/make_pen.py. The birds are the mod's own models on Xiao's rig
// (gedit/e01/chara/c04rst, c04hen, c04hnw: motions 0 idle, 1 peck, 2 walk, 3 crow or scratch, 4 run with flapping).
// Hens wander, peck and scratch; at night everyone is in the coop. In the morning the rooster flies onto the corner
// post and crows with the rooster in Norune's morning ambience: the e01a_e sequence (sound set snd0) sounds its crow
// sample at the ticks in kCrowTicks, so the ambient port's song clock says when the next one comes.
#include "farmyard.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <print>
#include <random>
#include <stdexcept>
#include <vector>

#include "audio/mixer.hpp"
#include "character.hpp"
#include "data/data_read.hpp"
#include "dataalloc.hpp"
#include "dataread.hpp"
#include "editground.hpp"
#include "editloop.hpp"
#include "editloop3.hpp"
#include "editmapscript.hpp"
#include "frameattr.hpp"
#include "main.hpp"
#include "mglib.hpp"
#include "savedata.hpp"
#include "sound.hpp"
#include "texture.hpp"

namespace dc::game::farmyard {

namespace {

constexpr int kNorune = 0;

enum Motion { kIdle = 0, kPeck = 1, kWalk = 2, kBrace = 3, kRun = 4 };

// The morning ambience (e01a_e): the crow notes' ticks, and its loop (NRPN 99 = 0 / 1 marks, as the sequencer reads
// them): the first crow plays once, the loop repeats the rest for as long as morning lasts.
constexpr std::array<int, 5> kCrowTicks = {480, 7204, 11784, 18013, 21600};
constexpr int                kLoopStart = 2875;
constexpr int                kLoopEnd = 23985;

constexpr float kCalm = 0.05f;      // keys a frame for idling (a 10-key loop in about 3 s)
constexpr int   kCrowFrames = 234;  // the crow motion played once over 3.9 s: its call (u 0.33-0.82) is the sample's 1.9 s
constexpr float kCrowLead = 1.09f;  // seconds into the crow motion where the call opens, so it starts that early
constexpr int   kHopFrames = 40;    // up onto the post or down from it
constexpr float kHopHeight = 3.0f;  // above the straight line between the two
constexpr float kScare = 13.0f;     // Toan this close sends a bird running
constexpr float kMargin = 4.0f;     // birds keep this far inside the fence
constexpr float kWalkSpeed = 0.055f;
constexpr float kRunSpeed = 0.2f;

enum State { kStand, kPecking, kScratching, kGoing, kFleeing, kToPost, kHopUp, kPerched, kCrowing, kHopDown };

struct Kind {
    const char *model;
    int         block; // texture block: 64-66 are free in town (villagers 50-63, Companions 68-71)
    float       scale;
    float       walk_reach; // ground a walk / run key covers at scale 1 (bird_motion.py reach())
    float       run_reach;
    bool        rooster;
};

constexpr std::array<Kind, 4> kKinds = {{
    {"gedit/e01/chara/c04rst.chr", 64, 0.8f, 0.0833f, 0.2530f, true},
    {"gedit/e01/chara/c04hen.chr", 65, 0.7f, 0.0750f, 0.2232f, false},
    {"gedit/e01/chara/c04hen.chr", 65, 0.66f, 0.0750f, 0.2232f, false}, // two brown hens share a block: drawn one after
    {"gedit/e01/chara/c04hnw.chr", 66, 0.7f, 0.0750f, 0.2232f, false},  // the other, or the second took the white's colours
}};

struct Bird {
    CDataAlloc2<1> buffer{-1};
    CCharacter     chara;
    bool           loaded = false;
    State          state = kStand;
    int            timer = 0;
    float          goal[3]{};
    float          from[3]{};
    float          yaw = 0.0f;
    int            lead = 0; // crowing: frames left before the call opens (played quicker when the crow came late)
};

std::array<Bird, kKinds.size()> s_birds;

// Holds heap memory (outline, blocks, heights), so co-op keeps it out of the shared state: each copy reads it itself (TownStep).
struct Pen {
    bool               ok = false;
    bool               tried = false; // read (or failed) since the last town load
    float              x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    float              perch[3]{};
    float              ramp_foot[3]{};
    std::vector<std::array<float, 2>> outline; // the fence posts (x, z) in order round the pen
    std::vector<std::array<float, 3>> blocks;  // what stands in it: x, z, radius
    float              gx = 0, gz = 0, gstep = 1;
    int                gnx = 0, gnz = 0;
    std::vector<float> heights;
} s_pen;

int  s_period = -1;
int  s_fallback = 0; // frames to the next crow when the ambience gives no clock (a soundtrack recording, sound off)
bool s_shown = false;

// Not rand(): the game's is the PS2's (up to 2^31 - 1), whatever the host's RAND_MAX says. A fixed seed at namespace
// scope: co-op copies step the birds alike, so they must draw the same numbers (and it is carried to a joiner as is).
std::minstd_rand s_rng(20261211);

float Rand(float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(s_rng);
}

bool LoadPen() {
    s_pen.ok = false;
    s_pen.tried = true;
    std::vector<std::uint8_t> bytes;
    if (!dc::data::DataFileExists("gedit/e01/farmyard.pen.json") || !dc::data::DataReadReadFile("gedit/e01/farmyard.pen.json", bytes)) {
        return false;
    }
    try {
        const auto doc = nlohmann::json::parse(bytes.begin(), bytes.end());
        const auto pen = doc.at("pen").get<std::vector<float>>();
        const auto perch = doc.at("perch").get<std::vector<float>>();
        const auto foot = doc.at("ramp_foot").get<std::vector<float>>();
        const auto outline = doc.at("outline").get<std::vector<float>>();
        const auto blocks = doc.at("blocks").get<std::vector<float>>();
        const auto ground = doc.at("ground").get<std::vector<float>>();
        s_pen.x0 = pen.at(0), s_pen.z0 = pen.at(1), s_pen.x1 = pen.at(2), s_pen.z1 = pen.at(3);
        for (int i = 0; i < 3; i++) {
            s_pen.perch[i] = perch.at(i);
            s_pen.ramp_foot[i] = foot.at(i);
        }
        s_pen.outline.clear();
        for (std::size_t i = 0; i + 1 < outline.size(); i += 2) {
            s_pen.outline.push_back({outline[i], outline[i + 1]});
        }
        s_pen.blocks.clear();
        for (std::size_t i = 0; i + 2 < blocks.size(); i += 3) {
            s_pen.blocks.push_back({blocks[i], blocks[i + 1], blocks[i + 2]});
        }
        if (s_pen.outline.size() < 3) {
            throw std::runtime_error("outline");
        }
        s_pen.gx = ground.at(0), s_pen.gz = ground.at(1), s_pen.gstep = ground.at(2);
        s_pen.gnx = static_cast<int>(ground.at(3)), s_pen.gnz = static_cast<int>(ground.at(4));
        s_pen.heights.assign(ground.begin() + 5, ground.end());
        if (s_pen.gnx < 2 || s_pen.gnz < 2 || static_cast<int>(s_pen.heights.size()) != s_pen.gnx * s_pen.gnz) {
            throw std::runtime_error("ground grid size");
        }
    } catch (const std::exception &e) {
        std::println(stderr, "farmyard: farmyard.pen.json: {}", e.what());
        return false;
    }
    s_pen.ok = true;
    return true;
}

// The ground's height inside the pen (the plateau isn't Georama ground, so pEditGround doesn't know it).
float GroundY(float x, float z) {
    const float fx = std::clamp((x - s_pen.gx) / s_pen.gstep, 0.0f, s_pen.gnx - 1.001f);
    const float fz = std::clamp((z - s_pen.gz) / s_pen.gstep, 0.0f, s_pen.gnz - 1.001f);
    const int   i = static_cast<int>(fx), k = static_cast<int>(fz);
    const float u = fx - i, v = fz - k;
    const auto  h = [](int a, int b) { return s_pen.heights[b * s_pen.gnx + a]; };
    return (h(i, k) * (1 - u) + h(i + 1, k) * u) * (1 - v) + (h(i, k + 1) * (1 - u) + h(i + 1, k + 1) * u) * v;
}

// Inside the fence by kMargin, and clear of everything that stands in the pen.
bool Open(float x, float z) {
    bool        inside = false;
    const auto &posts = s_pen.outline;
    for (std::size_t i = 0, j = posts.size() - 1; i < posts.size(); j = i++) {
        const auto [ax, az] = posts[j];
        const auto [bx, bz] = posts[i];
        if ((az > z) != (bz > z) && x < (bx - ax) * (z - az) / (bz - az) + ax) {
            inside = !inside;
        }
        const float dx = bx - ax, dz = bz - az;
        const float t = std::clamp(((x - ax) * dx + (z - az) * dz) / std::max(dx * dx + dz * dz, 1e-6f), 0.0f, 1.0f);
        if (std::hypot(ax + dx * t - x, az + dz * t - z) < kMargin) {
            return false;
        }
    }
    return inside && std::none_of(s_pen.blocks.begin(), s_pen.blocks.end(),
                                  [=](const auto &b) { return std::hypot(x - b[0], z - b[1]) < b[2] + 1.0f; });
}

// A straight walk from (ax, az) to (bx, bz) stays on open ground (birds have no collision).
bool ClearPath(float ax, float az, float bx, float bz) {
    const float length = std::hypot(bx - ax, bz - az);
    const int   steps = std::max(1, static_cast<int>(length / 1.5f));
    for (int s = 1; s <= steps; s++) {
        const float t = static_cast<float>(s) / steps;
        if (!Open(ax + (bx - ax) * t, az + (bz - az) * t)) {
            return false;
        }
    }
    return true;
}

bool Crowded(const Bird &self, float x, float z) {
    for (const Bird &b : s_birds) {
        if (&b != &self && b.loaded && (std::hypot(b.chara.pos[0] - x, b.chara.pos[2] - z) < 5.0f ||
                                        std::hypot(b.goal[0] - x, b.goal[2] - z) < 5.0f)) {
            return true;
        }
    }
    return false;
}

// A spot to wander to: near where the bird is (range), or as far from Toan as the pen allows (away).
bool PickSpot(const Bird &b, float range, const float *away, float out[3]) {
    float best = -1.0f;
    for (int tries = 0; tries < 24; tries++) {
        const float x = std::clamp(b.chara.pos[0] + Rand(-range, range), s_pen.x0, s_pen.x1);
        const float z = std::clamp(b.chara.pos[2] + Rand(-range, range), s_pen.z0, s_pen.z1);
        if (!ClearPath(b.chara.pos[0], b.chara.pos[2], x, z) || Crowded(b, x, z)) {
            continue;
        }
        const float score = away != nullptr ? std::hypot(x - away[0], z - away[2]) : 1.0f;
        if (score > best) {
            best = score;
            out[0] = x, out[1] = GroundY(x, z), out[2] = z;
            if (away == nullptr) {
                break;
            }
        }
    }
    return best >= 0.0f;
}

void Place(Bird &b, float x, float y, float z, float yaw) {
    sceVu0FVECTOR at = {x, y, z, 1.0f};
    b.chara.SetPosition(at);
    b.chara.SetRotation(0.0f, yaw, 0.0f);
    b.yaw = yaw;
}

void Play(Bird &b, int motion, float speed) {
    if (b.chara.motion_no != motion) {
        b.chara.motion_no = motion;
        b.chara.motion_flags = 0;
    }
    b.chara.motion_speed = speed;
}

// The turn `from` brought toward `to` the short way round, by `most` at once.
float Toward(float from, float to, float most) {
    return from + std::clamp(std::remainder(to - from, 6.2831853f), -most, most);
}

// Walks or runs toward the goal over the pen's ground, its feet keeping pace, stepping round first when it lies
// behind; true once there.
bool Go(Bird &b, const Kind &kind, float speed, bool run) {
    const float dx = b.goal[0] - b.chara.pos[0], dz = b.goal[2] - b.chara.pos[2];
    const float distance = std::hypot(dx, dz);
    if (distance <= speed) {
        return true;
    }
    const float way = std::atan2(dx, dz), yaw = Toward(b.yaw, way, run ? 0.24f : 0.07f);
    const float pace = speed * std::max(0.0f, std::cos(way - yaw));
    const float x = b.chara.pos[0] + dx / distance * pace, z = b.chara.pos[2] + dz / distance * pace;
    Place(b, x, GroundY(x, z), z, yaw);
    Play(b, run ? kRun : kWalk, std::clamp(std::max(pace, speed * 0.6f) / ((run ? kind.run_reach : kind.walk_reach) * kind.scale), 0.1f, 2.4f));
    return false;
}

// The corner post: the rooster takes off from inside the pen, beside it, and looks out over the village.
void PostFoot(float out[3]) {
    out[0] = s_pen.perch[0] + 4.5f;
    out[2] = s_pen.perch[2] + 4.5f;
    out[1] = GroundY(out[0], out[2]);
}

constexpr float kPostYaw = -2.36f; // facing out of the corner (toward -x, -z)

// Seconds to the next crow in the morning ambience, or -1 when it plays no sequence to time it by.
float NextCrow() {
    std::uint64_t ticks = 0;
    int           division = 0;
    std::uint32_t tempo = 0;
    if (!audio::DefaultMixer().SongClock(MIDI_PORT_AMBIENT, ticks, division, tempo)) {
        return -1.0f;
    }
    const std::uint64_t body = kLoopEnd - kLoopStart;
    const int           now = ticks < kLoopEnd ? static_cast<int>(ticks) : kLoopStart + static_cast<int>((ticks - kLoopStart) % body);
    int                 wait = -1;
    for (const int tick : kCrowTicks) {
        if (tick >= now && (now < kLoopEnd || tick >= kLoopStart)) {
            wait = tick - now;
            break;
        }
    }
    if (wait < 0) { // past the loop's last crow: the first one after the loop goes back
        wait = (kLoopEnd - now) + (kCrowTicks[1] - kLoopStart);
    }
    return static_cast<float>(wait) * static_cast<float>(tempo) / 1.0e6f / static_cast<float>(division);
}

void Hop(Bird &b, const float to[3], int frame) {
    const float t = std::clamp(static_cast<float>(frame) / kHopFrames, 0.0f, 1.0f);
    const float s = t * t * (3 - 2 * t);
    Place(b, b.from[0] + (to[0] - b.from[0]) * s, b.from[1] + (to[1] - b.from[1]) * s + kHopHeight * std::sin(3.1416f * t),
          b.from[2] + (to[2] - b.from[2]) * s, b.yaw);
}

void Settle(Bird &b) {
    b.state = kStand;
    b.timer = static_cast<int>(Rand(60, 200));
}

// Every bird somewhere in the pen as the time of day changes (the change is a fade, so nobody sees them move).
void Scatter() {
    for (std::size_t i = 0; i < s_birds.size(); i++) {
        Bird &b = s_birds[i];
        if (!b.loaded) {
            continue;
        }
        float spot[3];
        Place(b, s_pen.ramp_foot[0], s_pen.ramp_foot[1], s_pen.ramp_foot[2] - 3.0f, 3.1416f);
        if (kKinds[i].rooster && s_period == ED_TIME_MORNING) {
            PostFoot(spot);
            Place(b, spot[0], spot[1], spot[2], kPostYaw);
            b.state = kToPost;
            continue;
        }
        if (PickSpot(b, 30.0f, nullptr, spot)) {
            Place(b, spot[0], spot[1], spot[2], Rand(-3.1f, 3.1f));
        }
        b.goal[0] = b.chara.pos[0], b.goal[1] = b.chara.pos[1], b.goal[2] = b.chara.pos[2];
        Settle(b);
    }
}

void Think(Bird &b, const Kind &kind) {
    const bool morning = s_period == ED_TIME_MORNING;
    const bool aloft = b.state == kHopUp || b.state == kPerched || b.state == kCrowing || b.state == kHopDown;

    // Toan coming close: run for it (not off the post).
    if (!aloft && Chara != nullptr && b.state != kFleeing &&
        std::hypot(Chara->pos[0] - b.chara.pos[0], Chara->pos[2] - b.chara.pos[2]) < kScare && PickSpot(b, 22.0f, Chara->pos, b.goal)) {
        b.state = kFleeing;
    }

    switch (b.state) {
    case kStand:
    case kPecking:
    case kScratching:
        if (kind.rooster && morning) {
            PostFoot(b.goal);
            b.state = kToPost;
            break;
        }
        Play(b, b.state == kPecking ? kPeck : b.state == kScratching ? kBrace : kIdle, b.state == kStand ? kCalm : 0.065f);
        if (--b.timer > 0) {
            break;
        }
        if (const float roll = Rand(0, 1); roll < 0.4f && PickSpot(b, 16.0f, nullptr, b.goal)) {
            b.state = kGoing;
        } else if (roll < 0.75f) {
            b.state = kPecking;
            b.timer = static_cast<int>(Rand(150, 330));
        } else if (!kind.rooster && roll < 0.9f) {
            b.state = kScratching;
            b.timer = static_cast<int>(Rand(150, 300));
        } else {
            Settle(b);
        }
        break;
    case kGoing:
    case kFleeing:
        if (Go(b, kind, b.state == kFleeing ? kRunSpeed : kWalkSpeed, b.state == kFleeing)) {
            Settle(b);
        }
        break;
    case kToPost:
        if (!morning) {
            Settle(b);
        } else if (Go(b, kind, kWalkSpeed, false)) {
            b.from[0] = b.chara.pos[0], b.from[1] = b.chara.pos[1], b.from[2] = b.chara.pos[2];
            b.yaw = std::atan2(s_pen.perch[0] - b.from[0], s_pen.perch[2] - b.from[2]);
            b.state = kHopUp;
            b.timer = 0;
        }
        break;
    case kHopUp:
        Play(b, kRun, 1.2f); // the run's wingbeats
        Hop(b, s_pen.perch, ++b.timer);
        if (b.timer >= kHopFrames) {
            Place(b, s_pen.perch[0], s_pen.perch[1], s_pen.perch[2], kPostYaw);
            b.state = kPerched;
            s_fallback = static_cast<int>(Rand(60, 240));
        }
        break;
    case kPerched: {
        Play(b, kIdle, kCalm);
        if (!morning) {
            b.from[0] = b.chara.pos[0], b.from[1] = b.chara.pos[1], b.from[2] = b.chara.pos[2];
            PostFoot(b.goal);
            b.state = kHopDown;
            b.timer = 0;
            break;
        }
        const float next = NextCrow();
        if (next >= 0.0f ? next <= kCrowLead : --s_fallback <= 0) {
            // The song clock moves in steps, so the crow can be caught late: then the motion up to the call plays
            // quicker, to open the beak on the sound all the same.
            const float lead = next >= 0.0f ? std::max(next, 0.25f) : kCrowLead;
            b.chara.SetMotion(kBrace, 4, 10.0f / kCrowFrames * kCrowLead / lead); // from its first frame
            b.state = kCrowing;
            b.lead = static_cast<int>(lead * 60.0f);
            b.timer = kCrowFrames - static_cast<int>(kCrowLead * 60.0f) + b.lead;
            s_fallback = static_cast<int>(Rand(420, 720));
        }
        break;
    }
    case kCrowing:
        if (b.lead > 0 && --b.lead == 0) {
            b.chara.SetMotionSpeed(10.0f / kCrowFrames); // the call itself at its own pace, with the sound
        }
        if (--b.timer <= 0) {
            b.chara.SetMotion(kIdle, 0, kCalm);
            b.state = kPerched;
        } else {
            b.chara.motion_flags = 0; // the restart was taken by last frame's Step; play on
        }
        break;
    case kHopDown:
        Play(b, kRun, 1.2f);
        b.yaw = Toward(b.yaw, std::atan2(b.goal[0] - b.from[0], b.goal[2] - b.from[2]), 0.1f); // round as he comes down
        Hop(b, b.goal, ++b.timer);
        if (b.timer >= kHopFrames) {
            Settle(b);
        }
        break;
    }
}

bool Showing() {
    return s_pen.ok && MapNo == kNorune && EdInteriorFlag == 0 && s_period != ED_TIME_NIGHT && GameMode != ED_MODE_GEORAMA &&
           GameMode != ED_MODE_GEORAMA_MENU_INIT && GameMode != ED_MODE_GEORAMA_MENU && GameMode != ED_MODE_RETURN_MENU_GEORAMA;
}

} // namespace

void TownLoad() {
    for (Bird &b : s_birds) {
        b.loaded = false;
    }
    s_period = -1;
    s_pen.tried = false;
    if (MapNo != kNorune || !LoadPen()) {
        return;
    }
    for (std::size_t i = 0; i < s_birds.size(); i++) {
        Bird       &b = s_birds[i];
        const Kind &kind = kKinds[i];
        SetDataBuffer(&b.buffer, 0x10000);
        b.chara.Initialize();
        char info[] = "info.cfg";
        if (!LoadFile2(const_cast<char *>(kind.model), read_buffer, nullptr, 0)) {
            std::println(stderr, "farmyard: no {}", kind.model);
            continue;
        }
        b.chara.LoadPackData2(read_buffer, info, &b.buffer, kind.block, &b.buffer, 0);
        if (b.chara.frame == nullptr) {
            std::println(stderr, "farmyard: {} failed to load", kind.model);
            continue;
        }
        CFrameAttr attr;
        attr.clip_enable = false;
        attr.fog_enable = true;
        b.chara.frame->SetAttr(attr, 1, 4);
        b.chara.SetScale(kind.scale, kind.scale, kind.scale);
        b.chara.SetMotion(kIdle, 0, kCalm);
        b.loaded = true;
    }
    // KZ_FARM_TIME=<0-12>: the town's clock set once on arrival, for testing (8.6 is early morning).
    static bool s_time_set = false;
    if (const char *time = std::getenv("KZ_FARM_TIME"); time != nullptr && !s_time_set) {
        s_time_set = true;
        NowTime = std::clamp(static_cast<float>(std::atof(time)), 0.0f, 11.99f);
        SaveData->SetNowTime(NowTime);
    }
    s_period = EdGetTime(NowTime);
    Scatter();
    // Arriving in the morning, the rooster is already up on his post.
    if (s_period == ED_TIME_MORNING && s_birds[0].loaded) {
        Place(s_birds[0], s_pen.perch[0], s_pen.perch[1], s_pen.perch[2], kPostYaw);
        s_birds[0].state = kPerched;
        s_fallback = 120;
    }
}

void TownStep() {
    if (MapNo == kNorune && !s_pen.tried) {
        LoadPen(); // a co-op joiner: the birds came in the state set, the pen (not carried) is read here
    }
    if (!s_pen.ok || MapNo != kNorune) {
        s_shown = false;
        return;
    }
    if (const int period = EdGetTime(NowTime); period != s_period) {
        // Out of the coop (they were hidden): spread them about. In sight, Think walks them to the new hour's places.
        const bool hidden = s_period < 0 || s_period == ED_TIME_NIGHT;
        s_period = period;
        if (hidden) {
            Scatter();
        }
    }
    s_shown = Showing();
    if (!s_shown) {
        return;
    }
    for (std::size_t i = 0; i < s_birds.size(); i++) {
        Bird &b = s_birds[i];
        if (!b.loaded) {
            continue;
        }
        if (GameMode == ED_MODE_WALK || GameMode == ED_MODE_FISHING) {
            Think(b, kKinds[i]);
        }
        b.chara.Step();
    }
}

void TownDraw() {
    if (!s_shown) {
        return;
    }
    for (std::size_t i = 0; i < s_birds.size(); i++) {
        if (s_birds[i].loaded) {
            TexManager.ReloadTexture(Vif1Packet, kKinds[i].block);
            s_birds[i].chara.Draw();
        }
    }
}

} // namespace dc::game::farmyard
