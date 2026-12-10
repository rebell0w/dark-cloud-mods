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
 * The town event program an arrival scene wants played now (the cutscene in the town's event.stb, from the mod's
 * event.stb.dcs), once; 0 when none. The town loop starts it as it starts its own story events.
 */
int TakeSceneEvent();

/**
 * Told every town frame whether an event script has the screen, so an arrival scene knows when its cutscene is
 * over (then its closing pages show) or never began (then its pages show without one).
 */
void SceneEventState(bool event_running);

/** Whether one of the companions' own arrival cutscenes is playing. */
bool SceneEventActive();

/**
 * Called in an event each frame once its script has moved the actors: an arrival cutscene's actors stand at heights
 * relative to Toan's feet, so the ground under each is added in (no floating over a dip, no sinking into a rise).
 */
void SceneGround();

/**
 * Before arrival cutscene `program` starts: turns Toan to the facing nearest his own in which every spot the scene
 * walks its actors over (laid out relative to his facing) is ground near his height, not a canal, a drop or a wall.
 */
void FaceSceneGround(int program);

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
    bool        glows; // a spirit: a light of its own (it shines in the dark), floating a little above the ground
    // The sculpted pets' own gaits (tools/pet_motion.py reach): ground one key of the walk (a trot) and of the run (a
    // gallop) covers at scale 1, so they are played as fast as the ground goes by. 0: the motions' own pace.
    float walk_reach = 0.0f;
    float run_reach = 0.0f;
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
 * Fishing with the Harbor Cat along (ebattle.cpp): the chance in percent that a fish getting away takes the
 * bait, lowered (two thirds of it, half once Loyal); percent as it is without the cat.
 */
int CatBaitLoss(int percent);

/**
 * A catch's fishing points with the Harbor Cat along: 15% more (30% once Loyal), at least one.
 */
int CatFishPoints(int points);

/**
 * A weapon's WHP after wear with the Lunar Bot along (hitvalue.cpp): a warning as it falls to a quarter of its
 * most; and once a dungeon visit, a hit that would break it leaves it at 1 WHP instead (5 once Loyal).
 */
float BotWear(float old_whp, float new_whp, float max_whp);

/**
 * Whether the Lost Familiar wards off an ailment (an AILMENT_ flag) a monster's hit would give, on a regular
 * dungeon floor: a 20% chance, 30% once Loyal. Shows the dungeon notice when it does.
 */
bool FamiliarWards(int ailment);

/**
 * Where the Abyssal Dragon's egg is in its story: 0 still waiting in the Demon Shaft, 1 carried by Toan, 2 hatched.
 */
int EggStage();

/**
 * Whether the dragon egg waits on this dungeon floor (map_no, floor from zero): the Demon Shaft from B50 down, once
 * Companions is unlocked and until Toan finds it.
 */
bool EggWaitsHere(int map_no, int floor);

/**
 * Whether the carried egg hatches on this floor: the Demon Shaft from B75 down.
 */
bool EggHatchesHere(int map_no, int floor);

/**
 * Toan has found the egg: he takes it along, and the dungeon says so.
 */
void EggFound();

/**
 * The egg has hatched: the Abyssal Dragon joins and comes along at once, and the dungeon says so.
 */
void EggHatched();

/**
 * How the dragon egg is drawn (the egg-crawler's shell, c04egg.chr).
 */
Look EggLook();

/**
 * The Abyssal Dragon's breath on this dungeon (map_no): its fireball's damage, more once Loyal; 0 when it does not
 * breathe (not along, or a boss's floor).
 */
int DragonBreath(int map_no);

/**
 * Frames between two of the dragon's breaths: 12 seconds, 8 once Loyal.
 */
int DragonBreathWait();

/**
 * How far from the dragon a monster may be for it to breathe at: 90, 110 once Loyal.
 */
float DragonReach();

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
 * While a companion is being named in the game's own name-entry screen (battle_globals.cpp): the name being typed
 * (32 name codes, as a party member's), or nullptr when the screen names a party member.
 */
s16 *NamingBuffer();

/**
 * Writes the companion's default name into name (32 name codes); gives back its length.
 */
int NamingDefault(s16 *name);

/**
 * Draws the top of the name-entry screen for the companion being named (in place of a party member's face and
 * title); false when the screen names a party member.
 */
bool NamingDrawTop(int x, int y, int alpha);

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

/**
 * Loads Toan's dog for the opening's house scene (op_b.cpp OpB_InitProcess2), to lie in its bed by the door.
 */
void OpeningDogLoad();

/**
 * Draws the dog in its bed for one frame of the house scene; camera is the script's current camera (51-57).
 */
void OpeningDogDraw(int camera, bool paused);

} // namespace dc::game::companions
