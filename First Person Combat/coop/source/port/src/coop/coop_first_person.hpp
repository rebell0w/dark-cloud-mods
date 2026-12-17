#pragma once

// First Person Combat (mod), the co-op side: each player's own R2 first person on a floor.
//
// The step's part is FirstPerson, one a player (the game's player's fpCombat in movechara.cpp, a body's Combat::fp): on, and the heading
// its player looks along. The heading is the steer row every pad already carries (the yaw its player's own view had as the pad was read), so
// every copy walks, faces and strikes by the one heading, and no camera is read in the step. The look's height goes out above the heading's
// 16 bits in the same row (FirstPersonRow), so a shot leaves the way the eyes look on every copy.
// The look itself (both angles, stick and mouse) is this copy's alone and turns at once: FirstPersonViewTick, drawn by CoopViewChoose.

#include "coop/game_ns.hpp"

#include "platform/input.hpp"

namespace coop {

struct FirstPerson {
    int   on = 0;
    float yaw = 0.0f; // the heading looked along (the body's facing)
    float pitch = 0.0f; // how far up or down the eyes look (above 0 looks down, as viewAngleV)
    int   wait = 0;   // ticks the rows sent before the view opened are still passed over
    int   who = 0;    // the game's player's: whose it is (ResidentPlayer)

    bool operator==(const FirstPerson &) const = default;
};

// Opens it (or comes back to it) looking along yaw.
void FirstPersonOn(FirstPerson &fp, float yaw, int who = 0);
// Each tick: takes the player's steer row (port: whose) as the look; returns the angle its stick is turned by (a camera's: behind the look).
float FirstPersonStep(FirstPerson &fp, float steer, int port);
// This copy's own player's steer row, with the look's height above the heading's 16 bits while it is in first person.
std::int32_t FirstPersonRow(std::int32_t steer);

// This copy's own player's view (local: its screen, its stick and mouse).
bool  FirstPersonViewOn();                                 // in first person, its aiming view included
bool  FirstPersonTakesLook(int port);                      // the camera of port gets no look input: the view has it
float FirstPersonCameraAngle(float camera);                // the yaw its stick goes out read by: the view's, else camera
bool  FirstPersonEye(float *eye, float *ref);              // the eye to draw from (false: not in it, or aiming)
void  FirstPersonViewTick();                               // once a floor tick, after every player's step
void  FirstPersonAimPad(InputPadState &pad, int port);     // aiming: the mouse goes out as the pad's right stick

} // namespace coop
