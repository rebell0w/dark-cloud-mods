// nlohmann comes before the game headers, whose macros it trips on.
#include "platform/native_config.hpp"

// Georama Plus mod: part kinds 24-39 of each town (retail stops at 24).
//
// - What a plot is (model, cell grid): gedit/eNN/mapinfo_plus.cfg, read after the town's mapinfo.cfg with the
//   same commands (editmapscript.cpp, patches/georama_plus_cap.patch).
// - How many the player may place, its picture and name: gedit/eNN/georama_plus.json
//   {"parts": [{"plot": 24, "max": 10, "stackable": 0, "picture": 0, "name": 0, "kind": 0}]}.
//   The player has these parts from the start (no Atla to find).
// - The player's progress on them and where they stand: georama_plus.json beside each save slot, written and read
//   with the quests' file (quest/host.cpp), so the save keeps only retail plots and still loads without the mod.

#include "georama_plus.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <fstream>
#include <memory>
#include <print>
#include <string>
#include <system_error>
#include <vector>

#include "editpartsdata.hpp"
#include "platform/files.hpp"
#include "platform/paths.hpp"
#include "platform/vfs.hpp"
#include "savedata.hpp"

namespace dc::game {

namespace {

using Json = nlohmann::json;

constexpr const char *kSaveFile = "georama_plus.json";
constexpr int         kSaveSchema = 1;
constexpr int         kTowns = 6;

struct Town {
    bool                                                read = false; // its georama_plus.json was looked for
    std::array<EDIT_PARTS_ATRA, kGeoramaExtraPlots>     atra{};
    std::array<SV_EDIT_PARTS_INFO, kGeoramaExtraPlots>  info{};
    std::vector<SV_GRD_PART>                            placed;
};

std::array<Town, kTowns> g_towns;

void Report(std::string_view where, std::string_view message) {
    std::println(stderr, "georama plus: {}: {}", where, message);
}

EDIT_PARTS_ATRA EmptyAtra() {
    EDIT_PARTS_ATRA atra{};
    atra.tex_no = -1;
    atra.msg_no = -1;

    for (EDIT_CHIP_ATTACH_DATA &element : atra.elements) {
        element.id = -1;
        element.required_element = -1;
        element.npc_no = -1;

        for (char *&name : element.names) {
            name = const_cast<char *>("");
        }
    }

    return atra;
}

SV_EDIT_PARTS_INFO FreshInfo() {
    SV_EDIT_PARTS_INFO info{};
    info.obtained = 1; // the mod's parts need no Atla
    return info;
}

// The town's part definitions, read once.
Town &TownData(int georama) {
    Town &town = g_towns[georama];

    if (town.read) {
        return town;
    }

    town.read = true;
    town.atra.fill(EmptyAtra());
    const std::string path = std::format("gedit/e0{}/georama_plus.json", georama + 1);
    auto              mount = vfs::Base();

    if (!mount) {
        mount = vfs::OpenDirectory(PathsDataRoot());
    }

    std::vector<std::uint8_t> bytes;

    if (!vfs::Read(vfs::Find(mount, path), bytes, 1 << 20)) {
        return town; // no extra parts in this town
    }

    const Json root = Json::parse(bytes.begin(), bytes.end(), nullptr, false);
    const auto parts = root.is_object() ? root.find("parts") : root.end();

    if (!root.is_object() || parts == root.end() || !parts->is_array()) {
        Report(path, "expected {\"parts\": [...]}; no extra parts");
        return town;
    }

    for (const Json &part : *parts) {
        const int plot = part.is_object() ? part.value("plot", -1) : -1;

        if (plot < kGeoramaRetailPlots || plot >= kGeoramaPlots) {
            Report(path, std::format("a part's plot must be {}-{}; skipped", kGeoramaRetailPlots, kGeoramaPlots - 1));
            continue;
        }

        EDIT_PARTS_ATRA &atra = town.atra[plot - kGeoramaRetailPlots];
        atra.max = std::clamp(part.value("max", 1), 0, 99);
        atra.stackable = part.value("stackable", 0);
        atra.tex_no = part.value("picture", 0);
        atra.msg_no = part.value("name", 0);
        atra.kind = part.value("kind", 0);
        std::println("georama plus: {} part {} (up to {})", path, plot, atra.max);
    }

    return town;
}

bool ValidTown(int georama) {
    return georama >= 0 && georama < kTowns;
}

} // namespace

EDIT_PARTS_ATRA *GeoramaPlusExtraAtra(int georama, int plot) {
    if (!ValidTown(georama) || plot < kGeoramaRetailPlots || plot >= kGeoramaPlots) {
        return nullptr;
    }

    return &TownData(georama).atra[plot - kGeoramaRetailPlots];
}

SV_EDIT_PARTS_INFO *GeoramaPlusExtraInfo(int georama, int plot) {
    if (!ValidTown(georama) || plot < kGeoramaRetailPlots || plot >= kGeoramaPlots) {
        return nullptr;
    }

    return &g_towns[georama].info[plot - kGeoramaRetailPlots];
}

void GeoramaPlusExtraPlacedClear(int georama) {
    if (ValidTown(georama)) {
        g_towns[georama].placed.clear();
    }
}

void GeoramaPlusExtraPlacedAdd(int georama, const SV_GRD_PART &record) {
    if (ValidTown(georama)) {
        g_towns[georama].placed.push_back(record);
    }
}

std::span<const SV_GRD_PART> GeoramaPlusExtraPlaced(int georama) {
    if (!ValidTown(georama)) {
        return {};
    }

    return g_towns[georama].placed;
}

void GeoramaPlusNewGame() {
    for (Town &town : g_towns) {
        town.info.fill(FreshInfo());
        town.placed.clear();
    }
}

void GeoramaPlusSaveFile(const std::filesystem::path &save_directory) {
    Json towns = Json::array();

    for (int georama = 0; georama < kTowns; georama++) {
        const Town &town = g_towns[georama];
        Json        parts = Json::object();

        for (int i = 0; i < kGeoramaExtraPlots; i++) {
            const SV_EDIT_PARTS_INFO &info = town.info[i];
            Json                      elements = Json::array();

            for (s16 enabled : info.element_enabled) {
                elements.push_back(enabled);
            }

            parts[std::to_string(i + kGeoramaRetailPlots)] = {
                {"obtained", info.obtained},
                {"done",     info.completion_flags},
                {"placed",   info.placed},
                {"stock",    info.stock},
                {"elements", elements},
            };
        }

        Json placed = Json::array();

        for (const SV_GRD_PART &record : town.placed) {
            placed.push_back({record.part_id, record.rot_y, record.pos_x, record.pos_y, record.pos_z});
        }

        towns.push_back({
            {"parts",  parts },
            {"placed", placed},
        });
    }

    const Json root = {
        {"schema_version", kSaveSchema},
        {"towns",          towns      },
    };
    const std::string           text = root.dump(1);
    const std::filesystem::path file = save_directory / kSaveFile;

    if (FilesWrite(file, text.data(), text.size(), true) != FilesResult::kWritten) {
        Report(file.string(), "could not be written");
    }
}

void GeoramaPlusLoadFile(const std::filesystem::path &save_directory) {
    GeoramaPlusNewGame();
    const std::filesystem::path file = save_directory / kSaveFile;
    std::ifstream               stream(file, std::ios::binary);

    if (!stream) {
        return; // a save from before the mod: every extra part fresh
    }

    const Json root = Json::parse(stream, nullptr, false);
    const auto towns = root.is_object() ? root.find("towns") : root.end();

    if (!root.is_object() || root.value("schema_version", 0) != kSaveSchema || towns == root.end() || !towns->is_array()) {
        Report(file.string(), "not a Georama Plus file; the extra parts start again");
        return;
    }

    for (int georama = 0; georama < kTowns && georama < static_cast<int>(towns->size()); georama++) {
        const Json &source = (*towns)[georama];
        Town       &town = g_towns[georama];

        if (!source.is_object()) {
            continue;
        }

        if (const auto parts = source.find("parts"); parts != source.end() && parts->is_object()) {
            for (const auto &[key, part] : parts->items()) {
                const int plot = std::atoi(key.c_str());

                if (plot < kGeoramaRetailPlots || plot >= kGeoramaPlots || !part.is_object()) {
                    continue;
                }

                SV_EDIT_PARTS_INFO &info = town.info[plot - kGeoramaRetailPlots];
                info.obtained = static_cast<s16>(part.value("obtained", 1));
                info.completion_flags = part.value("done", 0);
                info.placed = static_cast<s16>(part.value("placed", 0));
                info.stock = static_cast<s16>(part.value("stock", 0));

                if (const auto elements = part.find("elements"); elements != part.end() && elements->is_array()) {
                    for (std::size_t e = 0; e < elements->size() && e < std::size(info.element_enabled); e++) {
                        info.element_enabled[e] = static_cast<s16>((*elements)[e].is_number_integer() ? (*elements)[e].get<int>() : 0);
                    }
                }
            }
        }

        if (const auto placed = source.find("placed"); placed != source.end() && placed->is_array()) {
            for (const Json &record : *placed) {
                if (!record.is_array() || record.size() != 5 || !record[0].is_number_integer()) {
                    continue;
                }

                const int plot = record[0].get<int>();

                if (plot < kGeoramaRetailPlots || plot >= kGeoramaPlots) {
                    continue;
                }

                town.placed.push_back({static_cast<s16>(plot), static_cast<s16>(record[1].get<int>()), record[2].get<float>(),
                                       record[3].get<float>(), record[4].get<float>()});
            }
        }
    }
}

void GeoramaPlusDeleteFile(const std::filesystem::path &save_directory) {
    std::error_code error;
    std::filesystem::remove(save_directory / kSaveFile, error);
}

namespace {
// Fresh extra parts before any save is loaded or a game started.
const bool g_fresh = (GeoramaPlusNewGame(), true);
} // namespace

} // namespace dc::game
