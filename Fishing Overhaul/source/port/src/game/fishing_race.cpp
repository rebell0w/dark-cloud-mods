// Fishing Overhaul mod: Dark Cloud 2's fish race simulation, from the Chronicle Two decompilation
// (port/src/object/subgame/gyoracesim.cpp), kept step for step so races run as they did there. Only its types and
// its random numbers' integer arithmetic (unsigned here, where the original overflowed a signed int) changed.

#include "fishing_race.hpp"

#include <cstring>

namespace dc::game::fishrace {

namespace {

struct RACE_FISH_PARAM {
    float            speed[GR_DIVISION_NUM]; // top speed over each part of the course
    float            accel[GR_DIVISION_NUM]; // acceleration over each part
    float            velocity;               // distance swum in one step
    float            pos;
    int              lane;
    signed char      state;
    signed char      battle;
    int              battle_target;
    int              battle_hits;
    float            power;
    float            aggression;  // how readily it starts pushing a fish beside it
    float            battle_urge; // grows with fish alongside; above 1 a push starts
    float            battle_time; // steps left in the push
    float            boost;       // speed gained or lost from the last push, -1..1, fading
    int              rank;
    float            rank_ratio[GR_FISH_MAX]; // top speed factor at each place
    int              progress_num;
    grRACE_PROGRESS *progress;
};

struct FISH_STATS {
    float pace, low, mid, high, power, aggression;
};

// Kind of fish -> its figures as percentages (Dark Cloud 2's table, by item number).
struct grFISH_DATA {
    int   fish_no;
    float power;
    float stamina;
    float speed[3];
    int   affinity;
};

grFISH_DATA fish_data[GR_FISH_KIND_NUM] = {
    {0x136, 100.0f, 100.0f, {100.0f, 100.0f, 100.0f}, 14},
    {0x140, 98.0f,  102.0f, {98.0f, 102.0f, 100.0f},  1 },
    {0x141, 104.0f, 100.0f, {100.0f, 98.0f, 98.0f},   2 },
    {0x142, 98.0f,  100.0f, {100.0f, 102.0f, 100.0f}, 3 },
    {0x143, 102.0f, 102.0f, {96.0f, 102.0f, 100.0f},  4 },
    {0x144, 102.0f, 98.0f,  {98.0f, 100.0f, 102.0f},  9 },
    {0x145, 100.0f, 104.0f, {100.0f, 100.0f, 102.0f}, 18},
    {0x146, 95.0f,  98.0f,  {100.0f, 98.0f, 100.0f},  5 },
    {0x147, 105.0f, 98.0f,  {98.0f, 98.0f, 98.0f},    16},
    {0x148, 90.0f,  105.0f, {105.0f, 102.0f, 102.0f}, 8 },
    {0x149, 98.0f,  100.0f, {98.0f, 98.0f, 100.0f},   10},
    {0x14A, 96.0f,  100.0f, {105.0f, 95.0f, 98.0f},   11},
    {0x14B, 95.0f,  98.0f,  {98.0f, 96.0f, 102.0f},   12},
    {0x14C, 105.0f, 98.0f,  {102.0f, 98.0f, 100.0f},  13},
    {0x14D, 102.0f, 98.0f,  {102.0f, 100.0f, 96.0f},  17},
    {0x14E, 100.0f, 102.0f, {98.0f, 96.0f, 102.0f},   15},
    {0x14F, 96.0f,  98.0f,  {102.0f, 100.0f, 98.0f},  6 },
    {0x150, 105.0f, 105.0f, {98.0f, 98.0f, 104.0f},   7 },
};

// ---------------------------------------------------------------- random numbers (a subtractive generator)

int jrand;
int ia[56];

void irn55() {
    for (int i = 1; i <= 24; i++) {
        int v = ia[i] - ia[i + 31];
        if (v < 0) {
            v += 1000000000;
        }
        ia[i] = v;
    }
    for (int i = 25; i <= 55; i++) {
        int v = ia[i] - ia[i - 24];
        if (v < 0) {
            v += 1000000000;
        }
        ia[i] = v;
    }
}

void init_rnd(std::uint32_t seed_in) {
    int seed = static_cast<int>(seed_in);
    for (int &v : ia) {
        v = 0;
    }
    ia[55] = seed;
    int j = 1;
    for (int i = 1; i <= 54; i++) {
        ia[21 * i % 55] = j;
        j = static_cast<int>(static_cast<unsigned>(seed) - static_cast<unsigned>(j));
        if (j < 0) {
            j += 1000000000;
        }
        seed = ia[21 * i % 55];
    }
    irn55();
    irn55();
    irn55();
    jrand = 55;
}

int irnd() {
    if (++jrand > 55) {
        irn55();
        jrand = 1;
    }
    return ia[jrand];
}

float rnd() {
    return static_cast<float>(irnd()) / 1000000000.0f;
}

float nrnd() {
    float total = 0.0f;
    for (int sample = 0; sample < 12; ++sample) {
        total += rnd();
    }
    return total - 6.0f;
}

float GetRandomNumber(float mean, float range) {
    return mean + nrnd() * (range / 3.0f);
}

int rand_prob(int percent) {
    return ((irnd() >> 12) % 100) < percent;
}

float Abs(float v) {
    return v < 0.0f ? -v : v;
}

// CRandom::nget: twelve uniform values less six, from a linear congruential generator.
float NGet(std::uint32_t &seed) {
    float sum = 0.0f;
    for (int i = 0; i < 12; i++) {
        seed = seed * 0x5D588B65u + 1u;
        sum += static_cast<float>(seed) / 4294967296.0f;
    }
    return sum - 6.0f;
}

// ---------------------------------------------------------------- the race

grFISH_DATA *GetFishData(int fish_no) {
    for (grFISH_DATA &d : fish_data) {
        if (d.fish_no == fish_no) {
            return &d;
        }
    }
    return nullptr;
}

float FishDist(const RACE_FISH_PARAM *fish, const RACE_FISH_PARAM *other) {
    return (fish->pos + fish->velocity) - (other->pos + other->velocity);
}

int GetRaceDivision(float distance) {
    if (distance < 2.0f) {
        return 0;
    }
    if (distance < 6.0f) {
        return 1;
    }
    if (distance < 10.0f) {
        return 2;
    }
    if (distance < 14.0f) {
        return 3;
    }
    return distance < 16.0f ? 4 : -1;
}

float GetRaceDivisionLength(int division) {
    if (division < 0) {
        return 0.0f;
    }
    return division == 0 || division == 4 ? 2.0f : 4.0f;
}

// Advances one fish and records it at a step; true once it is past the goal.
int StepFish(int index, RACE_FISH_PARAM *fish) {
    if (fish->progress == nullptr || index >= fish->progress_num) {
        return true;
    }
    grRACE_PROGRESS *sample = &fish->progress[index];
    const int        division = GetRaceDivision(fish->pos);
    if (division < 0) {
        fish->velocity -= 0.01f;
        if (fish->velocity < 0.0f) {
            fish->velocity = 0.01f;
        }
        fish->pos += fish->velocity;
    } else {
        float target = 0.1f + 0.00020000001f * fish->speed[division];
        if (fish->rank > 0 && fish->rank < GR_FISH_MAX + 1) {
            target *= fish->rank_ratio[fish->rank - 1];
        }
        float accel = fish->accel[division] - (fish->velocity - target) / 0.016f;
        if (!(fish->boost <= 1.0f)) {
            fish->boost = 1.0f;
        }
        if (fish->boost < -1.0f) {
            fish->boost = -1.0f;
        }
        accel += 1.25f * fish->boost;
        fish->velocity += 0.0016000001f * accel;
        if (fish->velocity < 0.01f) {
            fish->velocity = 0.01f;
        }
        fish->pos += fish->velocity; // GetCourseR is 1 everywhere
        if (fish->boost > 0.0f) {
            fish->boost -= 0.05f;
            if (fish->boost < 0.0f) {
                fish->boost = 0.0f;
            }
        } else if (fish->boost < 0.0f) {
            fish->boost += 0.05f;
            if (fish->boost > 0.0f) {
                fish->boost = 0.0f;
            }
        }
    }
    sample->pos = fish->pos;
    sample->state = static_cast<std::uint8_t>(fish->state);
    sample->battle = fish->battle;
    sample->battle_target = fish->battle_target;
    sample->battle_hits = fish->battle_hits;
    sample->lane = fish->lane;
    sample->lane_pos = static_cast<float>(fish->lane);
    if (!(sample->pos < 16.0f)) {
        sample->state = GR_RACE_STATE_GOAL;
        return true;
    }
    return false;
}

// Lane changes, and pushes between fish side by side.
void LaneBattleStep(RACE_FISH_PARAM *fish, int count) {
    int order[GR_FISH_MAX];
    int lane_fish[GR_FISH_MAX][GR_FISH_MAX];
    int lane_count[GR_FISH_MAX] = {};
    for (int i = 0; i < count; ++i) {
        order[i] = i;
        lane_fish[fish[i].lane][lane_count[fish[i].lane]++] = i;
    }
    for (int i = 0; i < 20; ++i) {
        const int a = (irnd() >> 22) % count;
        const int b = (irnd() >> 22) % count;
        const int swap = order[a];
        order[a] = order[b];
        order[b] = swap;
    }
    for (int i = 0; i < count; ++i) {
        int              crowded[2];
        int              neighbor[2] = {-1, -1};
        float            best_distance[2] = {};
        RACE_FISH_PARAM *current = &fish[order[i]];
        for (int side = 0; side < 2; ++side) {
            crowded[side] = false;
            const int adjacent_lane = current->lane + (side == 0 ? -1 : 1);
            if (adjacent_lane < 0 || adjacent_lane >= GR_FISH_MAX) {
                continue;
            }
            for (int j = 0; j < lane_count[adjacent_lane]; ++j) {
                RACE_FISH_PARAM *other = &fish[lane_fish[adjacent_lane][j]];
                const float      distance = FishDist(other, current);
                const float      magnitude = Abs(distance);
                if (magnitude < 0.075f) {
                    crowded[side] = true;
                }
                if (magnitude < 0.05f && crowded[side] && static_cast<unsigned char>(other->state) != GR_RACE_STATE_BATTLE &&
                    (neighbor[side] < 0 || best_distance[side] < distance)) {
                    neighbor[side] = lane_fish[adjacent_lane][j];
                    best_distance[side] = distance;
                }
            }
        }
        int fish_ahead = false;
        for (int j = 0; j < lane_count[current->lane]; ++j) {
            const float distance = FishDist(&fish[lane_fish[current->lane][j]], current);
            if (!(distance <= 0.0f) && distance < 0.1f) {
                fish_ahead = true;
            }
        }
        if (static_cast<unsigned char>(current->state) == GR_RACE_STATE_BATTLE) {
            RACE_FISH_PARAM *opponent = &fish[current->battle_target];
            current->battle_time -= 1.0f;
            float difference = current->power - opponent->power;
            difference = difference > 30.0f ? 30.0f : difference < -30.0f ? -30.0f : difference;
            int chance = static_cast<int>((difference + 30.0f) / 60.0f * 100.0f);
            chance = chance == 0 ? 1 : chance > 100 ? 100 : chance;
            if (rand_prob(chance)) {
                ++current->battle_hits;
            }
            if (current->battle_time < 0.0f) {
                RACE_FISH_PARAM *winner = current;
                RACE_FISH_PARAM *loser = opponent;
                if (!rand_prob(chance)) {
                    winner = opponent;
                    loser = current;
                }
                winner->boost = 0.5f;
                loser->boost = 0.5f * -winner->boost;
                current->battle_time = 0.0f;
                current->state = GR_RACE_STATE_SWIM;
                current->battle = false;
                opponent->state = GR_RACE_STATE_SWIM;
                opponent->battle = false;
                opponent->battle_time = 0.0f;
            }
        } else {
            const float increment = 0.1f * GetRandomNumber(1.0f, 0.5f);
            float       crowd_effect = 0.0f;
            if (!crowded[0] && !crowded[1]) {
                crowd_effect -= increment;
            }
            if (crowded[0]) {
                crowd_effect += increment;
            }
            if (crowded[1]) {
                crowd_effect += increment;
            }
            current->battle_urge += current->aggression * crowd_effect;
            if (current->battle_urge < 0.0f) {
                current->battle_urge = 0.0f;
            }
        }
        if (static_cast<unsigned char>(current->state) == GR_RACE_STATE_BATTLE) {
            continue;
        }
        if (rand_prob(10) && !crowded[0]) {
            current->lane = current->lane > 0 ? current->lane - 1 : 0;
            continue;
        }
        if (fish_ahead && rand_prob(75)) {
            int change = 0;
            if (!crowded[0]) {
                change = !crowded[1] ? (rand_prob(80) ? 1 : -1) : -1;
            } else if (!crowded[1]) {
                change = 1;
            }
            current->lane += change;
            current->lane = current->lane < 0 ? 0 : current->lane >= GR_FISH_MAX ? GR_FISH_MAX - 1 : current->lane;
            if (change != 0) {
                continue;
            }
        }
        if ((neighbor[0] >= 0 || neighbor[1] >= 0) && current->battle_urge > 1.0f) {
            int target = -1;
            if (crowded[0] && crowded[1]) {
                target = rand_prob(50) ? neighbor[0] : neighbor[1];
            } else {
                if (crowded[0]) {
                    target = neighbor[0];
                }
                if (crowded[1]) {
                    target = neighbor[1];
                }
            }
            if (target >= 0) {
                RACE_FISH_PARAM *other = &fish[target];
                const float      speed = current->velocity < other->velocity ? other->velocity : current->velocity;
                current->state = GR_RACE_STATE_BATTLE;
                current->battle = true;
                current->battle_target = target;
                current->battle_hits = 0;
                current->battle_urge = 0.0f;
                current->battle_time = 5.0f;
                current->velocity = speed;
                other->state = GR_RACE_STATE_BATTLE;
                other->battle = true;
                other->battle_target = order[i];
                other->battle_hits = 0;
                other->battle_urge = 0.0f;
                other->battle_time = 5.0f;
                other->velocity = speed;
            }
        }
    }
}

// Orders the fish and keeps each lane's followers behind their leaders.
void CollisionFish(RACE_FISH_PARAM *fish, int count) {
    int   order[GR_FISH_MAX];
    float distance[GR_FISH_MAX];
    for (int i = 0; i < count; ++i) {
        order[i] = i;
        distance[i] = fish[i].pos - fish[i].velocity;
    }
    for (int i = 0; i < count - 1; ++i) {
        for (int j = i + 1; j < count; ++j) {
            if (distance[i] < distance[j]) {
                const float d = distance[i];
                distance[i] = distance[j];
                distance[j] = d;
                const int o = order[i];
                order[i] = order[j];
                order[j] = o;
            }
        }
    }
    int lane_fish[GR_FISH_MAX][GR_FISH_MAX];
    int lane_count[GR_FISH_MAX] = {};
    for (int i = 0; i < count; ++i) {
        const int lane = fish[order[i]].lane;
        lane_fish[lane][lane_count[lane]++] = order[i];
    }
    for (int i = 0; i < GR_FISH_MAX; ++i) {
        if (lane_count[i] == 0) {
            continue;
        }
        RACE_FISH_PARAM *ahead = &fish[lane_fish[i][0]];
        for (int j = 1; j < lane_count[i]; ++j) {
            RACE_FISH_PARAM *current = &fish[lane_fish[i][j]];
            const float      limit = ahead->pos - 0.05f;
            if (limit < current->pos) {
                current->pos = limit;
            }
            ahead = current;
        }
    }
}

int StepGyoRace(RACE_FISH_PARAM *fish, grRACE_INFO *info) {
    for (int j = 0; j < GR_FISH_MAX; ++j) {
        info->rank[j] = 0;
        info->goal_time[j] = 0.0f;
    }
    int step = 0;
    for (; step < info->step_max; ++step) {
        int finished[GR_FISH_MAX] = {};
        for (int i = 0; i < info->fish_num; ++i) {
            finished[i] = StepFish(step, &fish[i]);
            if (finished[i] && info->goal_time[i] == 0.0f) {
                info->goal_time[i] = static_cast<float>(step) - (fish[i].pos - 16.0f) / fish[i].velocity;
            }
        }
        for (int i = 0; i < info->fish_num; ++i) {
            int rank = 0;
            for (int j = 0; j < info->fish_num; ++j) {
                if (i != j && fish[i].pos < fish[j].pos) {
                    ++rank;
                }
            }
            fish[i].rank = rank + 1;
        }
        CollisionFish(fish, info->fish_num);
        LaneBattleStep(fish, info->fish_num);
        bool all_finished = true;
        for (int i = 0; i < info->fish_num; ++i) {
            all_finished = all_finished && finished[i];
        }
        if (all_finished) {
            break;
        }
    }
    for (int i = 0; i < info->fish_num; ++i) {
        int rank = 0;
        for (int j = 0; j < info->fish_num; ++j) {
            if (i != j && info->goal_time[i] > info->goal_time[j]) {
                ++rank;
            }
        }
        info->rank[i] = rank + 1;
    }
    ++step;
    for (int extra = 0; extra < info->after_goal_step + 1 && step < info->step_max; ++extra, ++step) {
        for (int i = 0; i < info->fish_num; ++i) {
            StepFish(step, &fish[i]);
        }
    }
    return step;
}

// A fish's figures for the race: its kind's percentages, a lean from its name, some luck, and its tactics.
void FishModifyParam(const grFISH_PARAM *source, float *output, float average) {
    output[0] = static_cast<float>(source->stamina);
    for (int i = 0; i < 3; ++i) {
        output[i + 1] = static_cast<float>(source->speed[i]);
    }
    output[4] = static_cast<float>(source->power);
    output[5] = 0.5f;
    if (const grFISH_DATA *kind = GetFishData(source->fish_no); kind != nullptr) {
        output[0] *= kind->stamina / 100.0f;
        for (int i = 0; i < 3; ++i) {
            output[i + 1] *= kind->speed[i] / 100.0f;
        }
        output[4] *= kind->power / 100.0f;
        if (kind->affinity == source->affinity) {
            for (int i = 0; i < GR_DIVISION_NUM; ++i) {
                output[i] *= 1.1f;
            }
        }
    }
    std::uint32_t seed = 1;
    int           shift = 0;
    const int     length = static_cast<int>(std::strlen(source->name));
    for (int i = 0; i < length; ++i) {
        seed += static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<signed char>(source->name[i]))) << shift;
        shift = (shift + 4) % 28;
    }
    if (seed == 0) {
        seed = 1;
    }
    for (int i = 0; i < 1000; ++i) {
        seed = seed * 0x5D588B65u + 1u;
    }
    float ratios[GR_DIVISION_NUM];
    for (float &r : ratios) {
        r = 1.0f + NGet(seed) * 0.03f;
    }
    for (int i = 0; i < GR_DIVISION_NUM; ++i) {
        output[i] *= ratios[i];
    }
    float noise = 25.0f * average / 100.0f;
    if (noise < 6.25f) {
        noise = 6.25f;
    }
    for (int i = 0; i < 4; ++i) {
        output[i] += Abs(noise * nrnd());
        if (output[i] < 0.0f) {
            output[i] = 0.0f;
        }
    }
    output[5] = GetRandomNumber(0.5f, 0.5f);
    switch (source->tactics) {
        case 0: { // steady: less eager to push
            const float factor = GetRandomNumber(1.0f, 0.1f);
            output[5] -= 0.5f;
            for (int i = 1; i <= 3; ++i) {
                output[i] *= factor;
            }
            break;
        }
        case 1: { // leave it to the fish
            const float factor = GetRandomNumber(1.0f, 0.2f);
            for (int i = 1; i <= 3; ++i) {
                output[i] *= factor;
            }
            break;
        }
        case 2: // off fast, fades late
            output[5] -= 0.3f;
            output[1] *= GetRandomNumber(1.5f, 0.2f);
            output[2] *= 0.873f;
            output[3] *= 0.5f;
            break;
        case 3: // saves itself for the finish
            output[5] += 0.2f;
            output[1] *= 0.8f;
            output[2] *= 0.8f;
            output[3] *= GetRandomNumber(1.8f, 0.4f);
            break;
        case 4: { // fight everyone
            const float factor = GetRandomNumber(1.0f, 0.2f);
            output[5] += 0.5f;
            for (int i = 1; i <= 3; ++i) {
                output[i] *= factor;
            }
            break;
        }
        case 5: // push in the middle
            output[5] += 0.1f;
            output[1] *= 0.8f;
            output[2] *= GetRandomNumber(1.3f, 0.3f);
            output[3] *= 0.8f;
            break;
        default:
            break;
    }
    for (int i = 0; i < 4; ++i) {
        if (output[i] < 0.0f) {
            output[i] = 0.0f;
        }
    }
}

void CharacterBonus(const grFISH_PARAM *source, RACE_FISH_PARAM *fish, int count) {
    float front = 1.0f;
    float back = 1.0f;
    switch (source->bonus_type) {
        case GR_CHARA_BONUS_FRONT: {
            const float amount = Abs(GetRandomNumber(0.0f, 0.01f));
            front = 1.0f + amount;
            back = 1.0f - amount;
            break;
        }
        case GR_CHARA_BONUS_BACK: {
            const float amount = Abs(GetRandomNumber(0.0f, 0.01f));
            front = 1.0f - 0.2f * amount;
            back = 1.0f + amount;
            break;
        }
        case GR_CHARA_BONUS_RANDOM:
            front = GetRandomNumber(front, 0.01f);
            back = GetRandomNumber(1.0f, 0.01f);
            break;
        default:
            break;
    }
    for (int i = 0; i < GR_FISH_MAX; ++i) {
        fish->rank_ratio[i] = 1.0f;
    }
    for (int i = 0; i < count; ++i) {
        fish->rank_ratio[i] = front - (static_cast<float>(i) / static_cast<float>(count - 1)) * (front - back);
    }
    fish->rank_ratio[0] = 1.0f;
}

void RndFishParam(RACE_FISH_PARAM *fish) {
    for (int i = 0; i < GR_DIVISION_NUM; ++i) {
        fish->speed[i] *= GetRandomNumber(1.0f, 0.5f);
        if (fish->speed[i] < 0.0f) {
            fish->speed[i] = 0.0f;
        }
        fish->accel[i] *= GetRandomNumber(1.0f, 0.5f);
        if (fish->accel[i] < 0.0f) {
            fish->accel[i] = 0.0f;
        }
    }
}

void SetRaceFishParam(RACE_FISH_PARAM *fish, grRACE_INFO *race) {
    float average = 0.0f;
    for (int i = 0; i < race->fish_num; i++) {
        average += static_cast<float>(race->fish[i].stamina + race->fish[i].speed[0] + race->fish[i].speed[1] + race->fish[i].speed[2]);
    }
    average /= 4.0f * static_cast<float>(race->fish_num);
    for (int i = 0; i < race->fish_num; i++) {
        RACE_FISH_PARAM *slot = &fish[i];
        *slot = RACE_FISH_PARAM{};
        const grFISH_PARAM param = race->fish[i];
        FISH_STATS         stats{};
        FishModifyParam(&param, &stats.pace, average);
        CharacterBonus(&param, slot, race->fish_num);
        const float half = 0.5f * stats.mid;
        slot->speed[0] = stats.low;
        slot->speed[1] = (stats.low + half) / 1.5f;
        slot->speed[2] = stats.mid;
        slot->speed[3] = (stats.high + half) / 1.5f;
        slot->speed[4] = stats.high;
        for (int k = 0; k < GR_DIVISION_NUM; k++) { // GetPaseRatio: an even fifth of the pace for each part
            slot->accel[k] = stats.pace * 0.2f / (10.0f * GetRaceDivisionLength(k));
        }
        slot->power = stats.power;
        slot->aggression = stats.aggression;
        RndFishParam(slot);
        slot->boost = 0;
        slot->velocity = GetRandomNumber(0.02f, 0.02f);
        if (slot->velocity < 0.0f) {
            slot->velocity = 0.0f;
        }
        slot->lane = param.lane;
        slot->state = GR_RACE_STATE_SWIM;
        slot->progress_num = race->step_max;
        slot->progress = race->progress[i];
        std::memset(slot->progress, 0, static_cast<std::size_t>(race->step_max) * sizeof(grRACE_PROGRESS));
    }
}

} // namespace

int grGyoRaceSimulate(grRACE_INFO *race) {
    RACE_FISH_PARAM fish[GR_FISH_MAX];
    std::uint32_t   hash = 0;
    std::uint32_t   state = 0x3526D02Fu;
    auto            mix = [&](int value) {
        state = state * 0x5D588B65u + 1u;
        hash += static_cast<std::uint32_t>(value) * state;
    };
    for (int i = 0; i < race->fish_num; i++) {
        const grFISH_PARAM &entry = race->fish[i];
        const int           length = static_cast<int>(std::strlen(entry.name));
        for (int j = 0; j < length; j++) {
            mix(static_cast<signed char>(entry.name[j]));
        }
        mix(entry.fish_no);
        mix(entry.affinity);
        mix(entry.bonus_type);
        mix(entry.power);
        mix(entry.stamina);
        mix(entry.speed[0]);
        mix(entry.speed[1]);
        mix(entry.speed[2]);
        mix(entry.tactics);
        mix(entry.lane);
    }
    init_rnd(race->seed == 0 ? hash : race->seed);
    SetRaceFishParam(fish, race);
    return StepGyoRace(fish, race);
}

int grGetFishProgress(grRACE_INFO *race, int fish, float time, grRACE_PROGRESS *out) {
    if (fish < 0 || fish >= race->fish_num || race->progress[fish] == nullptr || time < 0.0f) {
        return false;
    }
    const grRACE_PROGRESS *progress = race->progress[fish];
    const int              index = static_cast<int>(time);
    const int              next = index + 1;
    const float            frac = time - static_cast<float>(index);
    if (next >= race->step_max) {
        return false;
    }
    *out = progress[index];
    if (out->state == GR_RACE_STATE_NONE) {
        return false;
    }
    out->pos += frac * (progress[next].pos - out->pos);
    out->lane_pos += frac * (progress[next].lane_pos - out->lane_pos);
    return true;
}

int grKindAffinity(int fish_no) {
    const grFISH_DATA *d = GetFishData(fish_no);
    return d != nullptr ? d->affinity : -1;
}

} // namespace dc::game::fishrace
