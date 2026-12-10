#pragma once

#include <string>
#include <string_view>

namespace dc::game {

class CCamera;
class CCharacter;
class CFrame;

/**
 * Dev Tools mod: the in-game console, opened and closed with the ` (backquote / tilde) key.
 *
 * Called once a frame before the mode runs. in_play is true in a town or dungeon, the only places a
 * warp may leave. Reads the keyboard while open and runs what is typed; the first frame in a town,
 * dungeon or the opening, it runs the commands in DC_CONSOLE_EXEC ("cmd; cmd").
 */
void DevConsoleStep(bool in_play);

/**
 * Draws the console over the frame while it is open.
 */
void DevConsoleDraw();

/**
 * Whether pad 1 is held still for the console: while it is open, after it closes until the keys that
 * closed it are let go, and while its camera or freeze is on.
 */
bool DevConsoleHoldsPad();

/**
 * Pad 1 buttons to let go of this frame: with noclip or fly on, Space and C lift and lower the player, so the
 * cross and select they are bound to are taken off.
 */
int DevConsolePadMask();

/**
 * The pad 1 buttons left of buttons while DevConsoleHoldsPad holds it: none, but with the console camera on in a
 * cutscene (the opening, a town or dungeon event) the pad's cross and circle, and Enter as cross, so its text pages on.
 */
int DevConsolePadPass(int buttons);

/**
 * Called just before the player's motion steps (town / house EdMoveChara, dungeon motionDrive): with fly on, he
 * hovers in his stand motion instead of walking or running in the air.
 */
void DevConsoleFlyMotion(CCharacter *player);

/**
 * Called just after the player's motion steps, before his cloth steps: with fly on, puts him in the floating pose, a
 * little up off where the game has him (taken off again before the next step).
 */
void DevConsoleFlyPose(CCharacter *player);

/**
 * Called in a motion's step (SetMotionEX), after the motion has set the joints and before the skin is bent by them:
 * with fly on, the player's joints take the floating pose. frame: the motion's character frame.
 */
void DevConsolePoseMotion(CFrame *frame);

/**
 * The map a warp command asked for (a town's map number, or 200 + a dungeon), taken once; -1 for none.
 */
int DevConsoleTakeWarp();

/**
 * Runs one command line as if typed and returns what it printed, lines joined by '\n'.
 */
std::string DevConsoleRun(std::string_view line);

/**
 * The camera a town, house, dungeon or the opening draws its frame with: the console's free or orbit camera while one is
 * on, else game. Called once a frame where the mode sets its view, after its step. play: the player is being
 * walked (no event); noclip puts the player there.
 */
CCamera *DevConsoleCamera(CCamera *game, bool play);

/**
 * Whether the console's freeze holds the world still: the walking or event step of a town, house or dungeon is
 * skipped, and the opening pauses.
 */
bool DevConsoleFrozen();

/**
 * Whether message windows (cutscene and event text) are left undrawn: the HUD hidden (hud, H, photo) with the free or
 * orbit camera on. Their text still runs and pages as if shown.
 */
bool DevConsoleHidesText();

/**
 * Draws the console camera's depth of field (dof) where the mode draws the game's, after the scenery; returns
 * whether it did, in which case the game's own is left out.
 */
bool DevConsoleDepthOfField();

} // namespace dc::game
