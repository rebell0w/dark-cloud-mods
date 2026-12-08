#pragma once

#include <filesystem>
#include <string>
#include <string_view>

// More Dungeons: dungeons beyond the game's seven, each from a mod's data/dun/extra/<id>.json.
//
// An extra dungeon runs on a base dungeon (0-6): its tables (enemies, items, floor count, music,
// textures) are the base's. What it has of its own: its id and name, its event script (which picks the
// floor maps it loads), no Atla, and its own progress (deepest floor, kills). While it is played its
// progress stands in the base's slots of the dungeon status; the base's own values wait aside and are
// what a save file gets, so the save block stays the game's. Extra dungeons' progress is saved beside
// it as dungeons.json.
namespace dc::game {

/**
 * One extra dungeon, as its JSON file describes it.
 */
struct ExtraDungeon {
    std::string id;       /**< File name without .json: what saves and jumps call it. */
    std::string name;     /**< Shown name. */
    int         base = 0; /**< Dungeon whose tables it runs on, 0-6. */
    std::string script;   /**< Event script path, empty for the base's. */
    std::string messages; /**< Event messages path ({lang} = language number), empty for the base's. */
    bool        escape = true; /**< Whether Escape Powder (or the Fairy King) can take the party out. */
    int         town = -1;     /**< Map the dungeon's exit leads to (0 Norune), -1 for the base's town. */
};

/**
 * The extra dungeon with this id, or nullptr. The files are read on first use.
 */
const ExtraDungeon *ExtraDungeonFind(std::string_view id);

/**
 * The extra dungeon being played, or nullptr in a town or one of the game's own dungeons.
 */
const ExtraDungeon *ExtraDungeonActive();

/**
 * Sets the extra dungeon the next dungeon start enters, without jumping (--jump, a loaded save).
 * False for an unknown id.
 */
bool ExtraDungeonSetPending(std::string_view id);

/**
 * Enters an extra dungeon from wherever the player is: what a mod calls. False for an unknown id.
 * floor >= 0 (0 = the first) skips the floor choice and starts there.
 */
bool ExtraDungeonEnter(std::string_view id, int floor = -1);

/**
 * When the dungeon's entrance asks which floor: the floor ExtraDungeonEnter was given (once), else -1
 * for the usual window.
 */
int ExtraDungeonTakeEntranceFloor();

/**
 * At a dungeon's start (GameInit): puts the pending extra dungeon's progress in place.
 */
void ExtraDungeonsStart();

/**
 * Leaving dungeon mode: the base dungeon's progress goes back in place.
 */
void ExtraDungeonsLeave();

/**
 * A save's copy of the save data, made while an extra dungeon may be played: the base's own
 * progress goes into the copy.
 */
void ExtraDungeonsPrepareImage(void *save_copy);

/**
 * dungeons.json beside a save; false when it cannot be written.
 */
bool ExtraDungeonsSave(const std::filesystem::path &save_directory);

/**
 * Reads dungeons.json beside a just-loaded save (none: no progress yet).
 */
void ExtraDungeonsLoad(const std::filesystem::path &save_directory);

/**
 * Deletes dungeons.json beside a save.
 */
void ExtraDungeonsDelete(const std::filesystem::path &save_directory);

/**
 * A new game: no extra dungeon progress.
 */
void ExtraDungeonsNewGame();

/**
 * Whether the party may leave the dungeon being played by Escape Powder (always in the game's own).
 */
bool ExtraDungeonEscapeAllowed();

/**
 * Escape Powder was refused (ExtraDungeonEscapeAllowed false): shows "Nothing happened..." for two seconds.
 */
void ExtraDungeonEscapeRefused();

/**
 * Draws over the dungeon screen (play or menu) what this file shows there: the refusal message.
 */
void ExtraDungeonsOverlayDraw();

/**
 * The town map leaving the dungeon being played leads to, or fallback.
 */
int ExtraDungeonExitMap(int fallback);

/**
 * The script and message paths for BtSystemScriptLoad: the active extra dungeon's where it names
 * them, else these defaults.
 */
std::string ExtraDungeonScriptPath(std::string fallback);
std::string ExtraDungeonMessagesPath(std::string fallback);

} // namespace dc::game
