#pragma once

#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Companions of Terra: the pets the party earns, their saved state, their arrival scenes and the
// Journal's Companions page. Companions are named by id ("dog", "owl", "fox") or by roster index
// (0 dog, 1 owl, 2 hare, 3 cat, 4 fox, 5 bot, 6 familiar, 7 dragon).
namespace dc::game::companions {

/**
 * Whether this companion travels with the party now: unlocked and chosen on the Journal's
 * Companions page (or sent along from its home). The dog is chosen for you when its reunion ends.
 */
bool Active(const char *id);

/**
 * The roster index of the companion with the party, or -1 for none.
 */
int ActiveIndex();

/**
 * The companion's id ("dog", "owl").
 */
const char *Id(int index);

/**
 * Whether the companion has joined: the dog once its reunion has played, the others once their
 * arrival scene has (which needs the dog's first, as the dog unlocks Companions).
 */
bool Unlocked(int index);

/**
 * Whether the player holds all of the companion's Atla (the dog's three from Divine Beast Cave, the
 * owl's three from Wise Owl Forest).
 */
bool Recovered(int index);

/**
 * Puts the companion Atla still to be found on this dungeon floor (both counted from zero) before
 * the floor picks its Atla, so saves started before the mod get them too.
 */
void PlaceCompanionAtla(int map_no, int floor);

/**
 * Whether the dog's reunion has played, which unlocks the Journal's Companions page.
 */
bool MenuUnlocked();

/**
 * Runs the arrival scenes for one town frame: the dog's reunion in Norune, the owl's in Matataki.
 * A scene starts once can_start allows (outdoors, walking) and its companion is recovered.
 */
void ReunionStep(bool can_start);

/**
 * Whether an arrival scene has the screen, so the town takes no input.
 */
bool ReunionShowing();

/**
 * Shows the arrival scene's page in the talk bubble; false when no scene is showing.
 */
bool ReunionDraw();

/**
 * Shows text in the town's talk bubble (EditMes1, the paper speech bubble villagers talk in), borrowed while
 * no villager is talking: wrapped as a villager's page is, then choices with the hand on cursor (none when
 * choices is empty). Placed as retail places a choice prompt. Call each frame it shows, then BubbleDraw.
 */
void BubbleShow(std::string_view text, std::span<const std::string> choices = {}, int cursor = 0);

/**
 * Whether the bubble's text has typed out (Cross then turns the page).
 */
bool BubbleTyped();

/**
 * Shows the rest of the bubble's text at once, as Cross does in a villager's talk.
 */
void BubbleFinish();

/**
 * Steps and draws the bubble, from the town's 2D pass.
 */
void BubbleDraw();

/**
 * Gives the talk bubble back to the villagers.
 */
void BubbleHide();

/**
 * Snaps the cursor when the Companions page opens from the Journal.
 */
void JournalOpen();

/**
 * Handles the pad on the Companions page. Returns true when the player backs out to the Journal.
 */
bool JournalKey();

/**
 * Draws the Companions page.
 */
void JournalDraw();

/**
 * Appends the companion text's localization keys and English defaults to out.
 */
void AppendStrings(std::vector<std::pair<std::string, std::string>> &out);

/**
 * Whether this companion's bond has reached Loyal (30 points), which brings its ability to full
 * strength and its Loyal habits (resting by a player who stands still, greeting Toan at home).
 */
bool Loyal(const char *id);

/**
 * Whether this companion's bond has reached Inseparable (80 points); the dog then wears its festival bandana.
 */
bool Inseparable(const char *id);

/**
 * How a companion is drawn and moves: its model file, scale and motions.
 */
struct Look {
    const char *model;
    float       scale;
    int         idle;
    int         rest;  // sitting (the dog) or settled (the owl)
    int         walk;
    int         run;
    bool        flies; // follows at shoulder height on its wings, landing when the player stands still
    bool        hops;  // bounds along in hops (the hare)
};

/**
 * The look of a companion: the dog (with its bandana once Inseparable), the owl or the hare.
 */
Look LookOf(int index);

/**
 * The town a companion lives in (MapNo: 0 Norune, 1 Matataki, 14 Brownboo), or -1 for one with no home yet.
 */
int HomeTown(int index);

/**
 * The owl's ability: whether it has spotted this treasure chest, so the dungeon map shows it before
 * its room is explored. About one chest in three, two in three once Loyal; the same chests each time.
 */
bool OwlMarksChest(const float *pos);

/**
 * The hare's ability on Gilda dropped in a dungeon: the amount with its share added (15%, 30% once Loyal).
 */
int HareGilda(int gold);

/**
 * The hare's ability on rare drops: percentage points added to a monster's rare-item roll (and three times
 * as many to its element-attachment roll). 0 without the hare, 2, or 4 once Loyal.
 */
int HareLuck();

/**
 * Whether the wild Moon Hare waits on this dungeon's floors: the Brownboo keeper has asked Toan to look for
 * it in Wise Owl Forest and it has not been found yet.
 */
bool HareInForest(int map_no);

/**
 * How far from where Toan starts a floor the wild hare waits, at least.
 */
float HareWaitAway();

/**
 * Toan has reached the wild hare: it bounds off home to Brownboo, and the dungeon says so.
 */
void HareFound();

/**
 * Draws the dungeon's companion notice (the hare found), if one is showing; once per dungeon frame.
 */
void DungeonNoticeDraw();

/**
 * The dungeon moved from floor from_floor to to_floor (both counted from zero): a floor taken in turn
 * earns the companion along one bond point. A floor picked from the entrance list earns nothing.
 */
void FloorChanged(int from_floor, int to_floor);

/**
 * The next floor change comes from the dungeon's entrance list, not from clearing a floor.
 */
void FloorPicked();

/**
 * Pets a companion: one bond point, once per in-game day. Returns whether it earned the point.
 */
bool Pet(int index);

/**
 * Whether the companion has eaten today, so it will not take food until tomorrow.
 */
bool FedToday(int index);

/**
 * Feeds a companion: two bond points, once per in-game day.
 */
void Feed(int index);

/**
 * Takes the news of a bond stage reached since it was last asked ("Biscuit is now Loyal!"), or an
 * empty string.
 */
std::string TakeBondNews();

/**
 * The companion's name: the one the player gave the dog, the roster name for the others.
 */
std::string Name(int index);

/**
 * Sends a companion along with the party (any other goes home), or home.
 */
void SetWithParty(int index, bool with_party);

// ---- In town (companions_town.cpp) ------------------------------------------------------------

/**
 * Loads the town's companions as it loads: the one living here (once it has joined, or while its
 * arrival can still happen), and the one with the party.
 */
void TownLoad();

/**
 * Moves the town's companions for one town frame: home routines, and following the player.
 */
void TownStep();

/**
 * Draws the companions with the town's characters.
 */
void TownDraw();

/**
 * Handles talking to a companion for one town frame; can_act says the player is walking outdoors
 * with no event running.
 */
void TownInput(bool can_act);

/**
 * Whether an arrival scene or a companion's menu has the screen, so the town takes no input.
 */
bool TownBusy();

/**
 * Draws the arrival scene and the companion's menu and lines over the town, in the talk bubble.
 */
void TownOverlayDraw();

} // namespace dc::game::companions
