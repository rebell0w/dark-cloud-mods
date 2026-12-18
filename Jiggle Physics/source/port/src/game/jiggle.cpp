// Jiggle Physics mod: soft and hanging parts of a model (bellies, ears, tails, hair, beards, capes, trinkets) trail
// behind its motion on a small damped spring. SetMotionEX (gameutil.cpp) calls it once the motion has posed the bones
// and before the skin bends from them, so it works for every model in the game that has a bone for the part.
// KZ_JIGGLE=0 turns it off, KZ_JIGGLE=2 doubles it; KZ_JIGGLE_LOG=1 lists the parts found and how far they swing.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "frame.hpp"
#include "framevu1.hpp"

namespace dc::game {

namespace {

struct Kind {
    const char *name;
    float       hz;      // how fast it swings
    float       damping; // 1 = no overshoot
    float       degrees; // the furthest it bends
    float       gain = 1.0f; // how much of the swing shows
};

constexpr Kind kBelly{"belly", 1.5f, 0.12f, 8.0f, 2.5f};
constexpr Kind kEar{"ear", 4.0f, 0.30f, 10.0f};
constexpr Kind kTail{"tail", 2.5f, 0.30f, 14.0f};
constexpr Kind kHair{"hair", 3.0f, 0.35f, 6.0f};
constexpr Kind kBeard{"beard", 2.8f, 0.30f, 10.0f};
constexpr Kind kCape{"cape", 1.8f, 0.40f, 10.0f};
constexpr Kind kTrinket{"trinket", 2.5f, 0.18f, 16.0f};
// Kept subtle on purpose: a few degrees, quick and well damped.
constexpr Kind kChest{"chest", 3.5f, 0.45f, 3.0f, 0.8f};
constexpr Kind kHip{"hip", 3.0f, 0.50f, 2.5f, 0.8f};

struct Part {
    std::string_view stem; // the bone's name without its number and (unless the row has it) its l_ / r_
    const Kind      *kind;
};

// The game's bone names are Japanese: mimi ear, sippo tail, kami hair, hige beard, suzu bell, himo string, hara belly.
constexpr Part kParts[] = {
    {"belly", &kBelly},     {"hara", &kBelly},      {"mimi", &kEar},       {"mimi_l", &kEar},       {"mimi_r", &kEar},
    {"mimi_hidari", &kEar}, {"mimi_migi", &kEar},   {"sippo", &kTail},     {"shippo", &kTail},      {"tail", &kTail},
    {"tails", &kTail},      {"kami", &kHair},       {"maegami", &kHair},   {"hair", &kHair},        {"b_hair", &kHair},
    {"f_hair", &kHair},     {"hige", &kBeard},      {"l_mant", &kCape},    {"r_mant", &kCape},      {"c_mant", &kCape},
    {"suzu", &kTrinket},    {"himo", &kTrinket},    {"ribon", &kTrinket},  {"earring", &kTrinket},  {"neckless", &kTrinket},
    {"neckress", &kTrinket}, {"kubikaazri", &kTrinket},
};

std::string_view FrameName(const CFrame &frame) {
    std::string_view name(frame.name, strnlen(frame.name, sizeof(frame.name)));
    return name.substr(0, name.find("__"));
}

const Kind *KindOf(const CFrame &frame) {
    // The Dark Genie's belly bone has only a number in most of his models; his navel (heso) hangs from it.
    for (const CFrame *child = frame.child; child != nullptr; child = child->brother) {
        if (FrameName(*child).starts_with("heso") && FrameName(frame).starts_with("jnt")) {
            return &kBelly;
        }
    }
    // Ruby's front locks (null11, null14) and ponytail (null16) have only numbers too, and a second bone each.
    const auto lock = [](const CFrame *f) {
        const std::string_view name = f != nullptr && f->parent != nullptr && FrameName(*f->parent) == "face" ? FrameName(*f) : "";
        return name == "null11" || name == "null14" || name == "null16";
    };
    if (lock(&frame) || (lock(frame.parent) && FrameName(frame).starts_with("null"))) {
        return &kHair;
    }
    std::string_view stem = FrameName(frame);
    stem = stem.substr(0, stem.find_last_not_of("0123456789_") + 1);
    const std::string_view bare = stem.starts_with("l_") || stem.starts_with("r_") ? stem.substr(2) : stem;
    for (const Part &part : kParts) {
        if (part.stem == stem || part.stem == bare) {
            return part.kind;
        }
    }
    return nullptr;
}

struct Spring {
    int         frame;
    const Kind *kind;
    float       limit; // radians
    float       tip[3];         // a point out along the part, in the bone's own space
    float       posed[3][4]{};  // the rotation the motion gave
    float       bent[3][4]{};   // and the one put in its place
    float       at[3]{};        // where the motion had the tip last step, in the world
    float       speed[3]{};
    float       off[3]{};       // how far behind the spring holds it
    float       off_speed[3]{};
    int         steps = 0;
    float       most = 0.0f;
};

struct Model {
    std::size_t         names = 0;
    std::vector<Spring> springs;
};

std::mutex                                  g_mutex;
std::unordered_map<const CFrame *, Model> g_models;

float Strength() {
    static const float strength = [] {
        const char *value = std::getenv("KZ_JIGGLE");
        return value != nullptr ? std::clamp(static_cast<float>(std::atof(value)), 0.0f, 3.0f) : 1.0f;
    }();
    return strength;
}

bool Logs() {
    static const bool logs = std::getenv("KZ_JIGGLE_LOG") != nullptr;
    return logs;
}

void Find(Model &model, CFrameVu1 *frames, int count) {
    model.springs.clear();
    // Chest (mune) and hip (sokei) bones only on a model with chest bones: in the game data that is Ruby alone. The Dark
    // Genie has hip bones too and his stay stiff.
    const bool woman = std::any_of(frames, frames + count, [](const CFrame &f) { return FrameName(f) == "l_mune"; });
    for (int i = 1; i < count; i++) { // the root is the whole model
        const std::string_view name = FrameName(frames[i]);
        const Kind *kind = !woman                                ? KindOf(frames[i])
                         : name == "l_mune" || name == "r_mune"   ? &kChest
                         : name == "l_sokei" || name == "r_sokei" ? &kHip
                                                                  : KindOf(frames[i]);
        if (kind == nullptr || frames[i].parent == nullptr) {
            continue;
        }
        CFrameVu1 &frame = frames[i];
        Spring     spring{.frame = i, .kind = kind, .limit = kind->degrees * 3.14159265f / 180.0f, .tip = {}};
        if (frame.GetVisual() != nullptr) {
            spring.limit *= 0.5f; // a stiff piece of its own: its edge must not come off the body
        }
        // The tip: the next bone along, else as far out along the bone (its x) as it stands from its parent.
        float longest = 0.5f;
        for (const CFrame *child = frame.child; child != nullptr; child = child->brother) {
            const float length = std::hypot(child->local[3][0], child->local[3][1], child->local[3][2]);
            if (length > longest) {
                longest = length;
                std::copy_n(child->local[3], 3, spring.tip);
            }
        }
        if (longest == 0.5f) {
            spring.tip[0] = std::clamp(std::hypot(frame.local[3][0], frame.local[3][1], frame.local[3][2]), 1.5f, 12.0f);
        }
        if (Logs()) {
            std::fprintf(stderr, "jiggle: %.32s: %.32s is a %s\n", frames[0].name, frame.name, kind->name);
        }
        model.springs.push_back(spring);
    }
}

void Step(CFrameVu1 *frames, Spring &spring) {
    CFrameVu1 &frame = frames[spring.frame];
    // A bone the motion does not turn still stands as it was bent last step: start from its own pose again.
    if (spring.steps > 0 && std::memcmp(frame.local, spring.bent, sizeof(spring.bent)) == 0) {
        std::memcpy(frame.local, spring.posed, sizeof(spring.posed));
        frame.world_valid = false;
    }
    std::memcpy(spring.posed, frame.local, sizeof(spring.posed));

    sceVu0FMATRIX world;
    sceVu0FMATRIX above;
    frame.GetLWMatrix(world);
    frame.parent->GetLWMatrix(above);

    float at[3];
    float speed[3];
    float turn = 0.0f; // how much its speed changed
    float length = 0.0f;
    for (int i = 0; i < 3; i++) {
        const float arm = world[0][i] * spring.tip[0] + world[1][i] * spring.tip[1] + world[2][i] * spring.tip[2];
        at[i] = arm + world[3][i];
        speed[i] = spring.steps > 0 ? at[i] - spring.at[i] : 0.0f;
        turn += (speed[i] - spring.speed[i]) * (speed[i] - spring.speed[i]);
        length += arm * arm;
    }
    length = std::sqrt(length);
    if (!std::isfinite(length) || !std::isfinite(turn) || length < 0.001f) {
        spring.steps = 0;
        return;
    }
    if (spring.steps < 2) { // just made: at rest
        std::fill_n(spring.off, 3, 0.0f);
        std::fill_n(spring.off_speed, 3, 0.0f);
    } else {
        const bool  cut = std::sqrt(turn) > length * 0.4f; // a scene cut or a jump in the motion put it there, no push
        const float reach = length * spring.limit * 1.5f / spring.kind->gain; // past this the bend hardly grows
        // shortcut: one step per motion step at the game's 60 a second, scale by the tick if that ever changes
        const float w = 2.0f * 3.14159265f * spring.kind->hz / 60.0f;
        for (int i = 0; i < 3; i++) {
            spring.off_speed[i] += -w * w * spring.off[i] - 2.0f * spring.kind->damping * w * spring.off_speed[i] - (cut ? 0.0f : speed[i] - spring.speed[i]);
            spring.off[i] += spring.off_speed[i];
            if (std::abs(spring.off[i]) > reach) {
                spring.off[i] = std::copysign(reach, spring.off[i]);
                spring.off_speed[i] = 0.0f;
            }
        }
    }
    std::copy_n(at, 3, spring.at);
    std::copy_n(speed, 3, spring.speed);
    spring.steps = std::min(spring.steps + 1, 2);

    // The bone turns, in its parent's space, from its tip's posed direction to where the spring has the tip.
    float from[3];
    float to[3];
    for (int i = 0; i < 3; i++) {
        from[i] = frame.local[0][i] * spring.tip[0] + frame.local[1][i] * spring.tip[1] + frame.local[2][i] * spring.tip[2];
        const float size = above[i][0] * above[i][0] + above[i][1] * above[i][1] + above[i][2] * above[i][2];
        to[i] = from[i] + (size > 0.0f ? (above[i][0] * spring.off[0] + above[i][1] * spring.off[1] + above[i][2] * spring.off[2]) / size : 0.0f);
    }
    float       axis[3] = {from[1] * to[2] - from[2] * to[1], from[2] * to[0] - from[0] * to[2], from[0] * to[1] - from[1] * to[0]};
    const float across = std::hypot(axis[0], axis[1], axis[2]);
    if (across > 1e-6f) {
        const float limit = spring.limit * Strength();
        const float gain = spring.kind->gain * Strength();
        const float angle = limit * std::tanh(std::atan2(across, from[0] * to[0] + from[1] * to[1] + from[2] * to[2]) * gain / limit);
        const float c = std::cos(angle);
        const float s = std::sin(angle);
        for (float &a : axis) {
            a /= across;
        }
        for (int row = 0; row < 3; row++) {
            const float *p = spring.posed[row];
            const float  along = (axis[0] * p[0] + axis[1] * p[1] + axis[2] * p[2]) * (1.0f - c);
            const float  side[3] = {axis[1] * p[2] - axis[2] * p[1], axis[2] * p[0] - axis[0] * p[2], axis[0] * p[1] - axis[1] * p[0]};
            for (int i = 0; i < 3; i++) {
                frame.local[row][i] = p[i] * c + side[i] * s + axis[i] * along;
            }
        }
        frame.world_valid = false;
        if (Logs() && angle > spring.most * 1.25f + 0.002f) {
            spring.most = angle;
            std::fprintf(stderr, "jiggle: %.32s: %.32s swings %.1f degrees\n", frames[0].name, frame.name, angle * 180.0f / 3.14159265f);
        }
    }
    std::memcpy(spring.bent, frame.local, sizeof(spring.bent));
}

} // namespace

void JigglePose(CFrame *frame) {
    if (frame == nullptr || Strength() <= 0.0f) {
        return;
    }
    auto     *frames = static_cast<CFrameVu1 *>(frame); // a model's frames stand in one array, parents first
    const int count = frame->GetFrameNum();
    // Models come and go at the same addresses: the names tell when this is another one.
    std::size_t names = static_cast<std::size_t>(count);
    for (int i = 0; i < count; i++) {
        names = names * 1099511628211u ^ std::hash<std::string_view>{}(FrameName(frames[i]));
    }
    std::lock_guard lock(g_mutex);
    Model          &model = g_models[frame];
    if (model.names != names) {
        model.names = names;
        Find(model, frames, count);
    }
    for (Spring &spring : model.springs) {
        Step(frames, spring);
    }
}

} // namespace dc::game
