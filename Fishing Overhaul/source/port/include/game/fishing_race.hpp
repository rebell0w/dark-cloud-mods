#pragma once

// Fishing Overhaul mod: Dark Cloud 2's fish race simulation (gyoracesim), brought over from the Chronicle Two
// decompilation (ps2/src/gyoracesim.cpp) with its names kept. The whole race is run ahead of time and every fish's
// place at every step recorded; the race is then shown by reading the record back (grGetFishProgress).

#include <cstdint>

namespace dc::game::fishrace {

// What a racing fish is doing at one simulation step.
enum grRACE_STATE {
    GR_RACE_STATE_NONE = 0,
    GR_RACE_STATE_SWIM = 1,
    GR_RACE_STATE_BATTLE = 2, // pushing against a fish in the next lane
    GR_RACE_STATE_GOAL = 3,
};

// How a fish's speed changes with its place in the race (Dark Cloud 2's commentary calls them clownish,
// competitive, a gambler and moody).
enum grCHARA_BONUS_TYPE {
    GR_CHARA_BONUS_FRONT = 0,
    GR_CHARA_BONUS_BACK = 1,
    GR_CHARA_BONUS_NONE = 2,
    GR_CHARA_BONUS_RANDOM = 3,
};

enum {
    GR_FISH_MAX = 6,       // entrants, and lanes
    GR_DIVISION_NUM = 5,   // parts of the course, each with its own top speed and acceleration
    GR_FISH_KIND_NUM = 18, // kinds of racing fish
    GR_GOAL = 16,          // the goal's distance
};

// One entrant's racing figures, as the race is given them (Dark Cloud 2's fish parameters, 0-100).
struct grFISH_PARAM {
    char name[0x18];
    int  fish_no;    // Dark Cloud 2's item number of its kind (320 + kind; 310 for Haguhagu)
    int  affinity;   // matching the kind's affinity raises every figure by a tenth
    int  bonus_type; // grCHARA_BONUS_TYPE
    int  power;      // battle: strength when pushing another fish
    int  stamina;    // acceleration, shared over the course
    int  speed[3];   // top speed over the start (boost), the middle (endurance) and the end (tenacity)
    int  tactics;    // how it runs its race, 0-5
    int  lane;       // starting lane, from 0
};

// Where one racing fish is at one simulation step.
struct grRACE_PROGRESS {
    float         pos;      // distance swum; the goal is at 16
    int           lane;     // from 0
    float         lane_pos; // the lane as a value that moves smoothly between lanes
    std::uint8_t  state;    // grRACE_STATE
    std::int8_t   battle;   // nonzero while pushing
    std::uint8_t  unk_e[2];
    int           battle_target;
    int           battle_hits;
};

// Entrants, limits and results of one race.
struct grRACE_INFO {
    std::uint32_t    seed; // 0: one made from the entrants
    int              unk_4;
    int              fish_num;
    grFISH_PARAM     fish[GR_FISH_MAX];
    int              step_max; // steps each progress record holds
    grRACE_PROGRESS *progress[GR_FISH_MAX];
    int              after_goal_step;
    int              rank[GR_FISH_MAX];      // place of each entrant, from 1
    float            goal_time[GR_FISH_MAX]; // step (with its fraction) at which each reached the goal
};

// Runs the whole race, filling every entrant's progress record, places and goal times; gives the steps run.
int grGyoRaceSimulate(grRACE_INFO *race);

// Where an entrant is at a time between two steps; false for one or a time with no record.
int grGetFishProgress(grRACE_INFO *race, int fish, float time, grRACE_PROGRESS *out);

// The affinity of a kind of fish (by Dark Cloud 2's item number), or -1: an entrant given it races a tenth better.
int grKindAffinity(int fish_no);

} // namespace dc::game::fishrace
