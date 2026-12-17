Dev Tools console for Dark Cloud Co-op, built by the Mod Manager's co-op build (ModManager\dccoop.py stages coop\source and
applies coop\devtools.patch to the co-op source).
coop\source adds port/src/devtools/dev_console_coop.cpp (outside the lockstep snapshot: its UI and free camera are this copy's own).
devtools.patch hooks app/gameloop.cpp (step, draw), coop/netplay.cpp (OwnInput: neutral pad while typing or with the free camera on,
walk/jump/talk/pause keys off during noclip; the mouse filter feeds the free camera; NetplayCommandsWaiting), game/gamepad.cpp,
game/editloop.cpp + game/edit_in.cpp (a town or room frame drawn from the free camera), coop/coop_camera.cpp CoopViewBegin (a floor
frame drawn from it; ViewEnd puts the tick's view back), command kind kCmdDevTools = 60 in coop/netplay_cmd.hpp, and at the end of
coop/coop_town.cpp CoopDevPut / CoopDevTeleport / CoopDevTownViewDrawn (CoopTownSkyCamera takes the free camera too).
World changes (everything but the camera, the HUD, items and the log) go through the lockstep as commands,
applied on every copy on the same tick; none needs debug_mode (0.19). noclip sends the player's spot every tick (half units);
noclip off sends kNoclipLand: every copy's CoopDevLand puts the player on the ground under it (probe stepped down to -100), or back where
noclip began (a floor spot with no ground ran retail's fell-below-the-floor script over and over and killed the player).
To change it: copy the touched files from a built tree (out\build\src) into a scratch git repo, reverse this patch, commit,
apply it, edit, git diff > devtools.patch, rebuild. Test: two linked headless copies (DC_NETPLAY=1/2), DC_COOP_TEST_DRAW_TWICE=15
on a floor checks the draw changes nothing.
0.20: console_hooks.patch lets the console warp (editloop's town exit, the dungeon's way out, a room's exit, main.cpp's MapJump) and hides
the HUD / sets the depth of field on this screen. A player off on their own (link down) runs the same commands on their own copy at
once: Alone(), Self() and Seat() in dev_console_coop.cpp map their session number to the game's player 1 there. warp never takes
the others along, except to the floor list of the dungeon everyone already stands in (the game's own rule).
