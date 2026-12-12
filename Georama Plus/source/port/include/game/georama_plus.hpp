#pragma once

#include <filesystem>
#include <span>

namespace dc::game {

/**
 * @file
 * Georama Plus mod: more part kinds per town. Retail keeps 24 parts per georama (plots 0-23) in a save of fixed
 * size; plots 24-39 are the mod's. Atla numbers 40 and up name elements, so 40 is the most plots a town can have.
 * Everything about plots 24-39 is kept beside the save (georama_plus.json), so the save itself never holds a plot
 * the retail game doesn't know, and turning the mod off leaves a save that still loads.
 */

struct EDIT_PARTS_ATRA;
struct SV_EDIT_PARTS_INFO;
struct SV_GRD_PART;

/** Plots retail saves and scripts know. */
inline constexpr int kGeoramaRetailPlots = 24;

/** Plots a georama can hold with the mod. */
inline constexpr int kGeoramaPlots = 40;

/** Plots after the retail ones. */
inline constexpr int kGeoramaExtraPlots = kGeoramaPlots - kGeoramaRetailPlots;

/** The acquisition limits of a mod plot (24-39), from gedit/eNN/georama_plus.json; an empty part when none. */
EDIT_PARTS_ATRA *GeoramaPlusExtraAtra(int georama, int plot);

/** The player's progress on a mod plot (24-39), kept beside the save. */
SV_EDIT_PARTS_INFO *GeoramaPlusExtraInfo(int georama, int plot);

/** Placements of mod plots on the town map, kept beside the save (the save's own list stays retail). */
void                         GeoramaPlusExtraPlacedClear(int georama);
void                         GeoramaPlusExtraPlacedAdd(int georama, const SV_GRD_PART &record);
std::span<const SV_GRD_PART> GeoramaPlusExtraPlaced(int georama);

/**
 * The part record of a prop: gedit/eNN/<name>.pts in the data, for a part the town's scene.scn doesn't have (null
 * when there is none). Read anew on every call, as the loader edits it in place.
 */
unsigned int *GeoramaPlusPartArchive(const char *name);

/** Draws a mod plot's menu picture ("image" in georama_plus.json) in the 84-square cell at x, y; false: none. */
bool GeoramaPlusDrawPicture(int georama, int plot, int x, int y, int alpha);

/** The first and last name numbers (message 1000 + town * 200 + name) of the parts whose descriptions are
 * meswin.system's, 20 messages after their names. */
inline constexpr int kGeoramaPlusFirstName = 120;
inline constexpr int kGeoramaPlusLastName = 135;
inline constexpr int kGeoramaPlusDescriptionGap = 20;

/** Beside each save slot, called with the quests' file (quest/host.cpp). */
void GeoramaPlusSaveFile(const std::filesystem::path &save_directory);
void GeoramaPlusLoadFile(const std::filesystem::path &save_directory);
void GeoramaPlusDeleteFile(const std::filesystem::path &save_directory);
void GeoramaPlusNewGame();

} // namespace dc::game
