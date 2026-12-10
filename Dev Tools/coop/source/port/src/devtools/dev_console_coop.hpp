#pragma once

// Dev Tools mod, co-op build: the ` console in Dark Cloud Co-op. Its UI is this copy's own (outside the lockstep and the snapshot's
// state set: port/src/devtools is no dc_ps2 object); the one thing it changes in the world, a teleport, goes through the lockstep as a
// command (kCmdDevTools), so every copy of the group moves the same player on the same tick.
namespace devtools {

void CoopConsoleStep();     // once a frame, before the mode loop: the console's keys, its input line, binds
void CoopConsoleDraw();     // once a frame, before the frame ends: the console, or a teleport notice over the game
bool CoopConsoleHoldsPad(); // the console has the keyboard: this copy's own pad sends no press

} // namespace devtools

// coop_town.cpp (Dev Tools mod): player mover stands beside player anchor on this copy; nullptr done, else why not.
const char *CoopDevTeleport(int mover, int anchor);
