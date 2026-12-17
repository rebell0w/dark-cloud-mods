#pragma once

// Dev Tools mod, co-op build: the ` console in Dark Cloud Co-op. Its UI is this copy's own (outside the lockstep and the snapshot's
// state set: port/src/devtools is no dc_ps2 object); what it changes in the world (a teleport, give, noclip's flight ...) goes through
// the lockstep as a command (kCmdDevTools), so every copy of the group changes it alike on the same tick. Its free camera is this
// copy's drawing alone: the draws that use it put the tick's view back after the frame, as their own swaps do.
namespace dc::game {
class CCamera;
class CCameraFollow;
} // namespace dc::game

namespace devtools {

void CoopConsoleStep();     // once a frame, before the mode loop: the console's keys, its input line, binds, noclip's flight
void CoopConsoleDraw();     // once a frame, before the frame ends: the console, or a notice over the game
bool CoopConsoleHoldsPad(); // the console has the keyboard, or its camera is on: this copy's own pad sends no press
bool CoopConsoleNoclip();   // noclip on: this copy's own walk, jump, talk and pause keys send no press (its words move the player)
bool CoopConsoleMouse(float dx, float dy, float wheel); // the mouse's motion (co-op's filter): true when the free camera took it
void CoopConsoleTownView(float (*view)[4], float *eye); // a town or room frame's view, after this copy's own (the free camera's, if on)
dc::game::CCamera       *CoopConsoleDrawnCamera();      // the free camera this town frame is drawn from, else nullptr (its sky, its areas)
dc::game::CCameraFollow *CoopConsoleFloorCamera(dc::game::CCameraFollow *shown); // a floor frame: the free camera, else nullptr
int  CoopConsoleTownWarp();     // warp: the map this town is left for on this walking tick, else -1
bool CoopConsoleRoomOut();      // warp asked inside a building: the room is left first
int  CoopConsoleExitMap();      // warp on a floor: where its way out leads in place of the dungeon's town, else -1
bool CoopConsoleHidesHud();     // this screen's HUD is hidden (drawing only)
bool CoopConsoleDepthOfField(); // the console camera's depth of field drawn in place of the game's: true when it was

} // namespace devtools

// coop_town.cpp (Dev Tools mod), run on every copy on a command's tick; nullptr done, else why not.
const char *CoopDevTeleport(int mover, int anchor);    // player mover stands beside player anchor
const char *CoopDevPut(int player, const float *at, const float *facing = nullptr);  // player stands at `at`, still (noclip)
const char *CoopDevLand(int player, const float *start); // noclip off: on the ground under it, or with none at start
void        CoopDevTownViewDrawn();                    // this town frame is drawn from another view: the tick's view back after it
