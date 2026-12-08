// nlohmann comes before the game headers, whose macros it trips on.
#include "platform/native_config.hpp"

#include "extra_dungeons.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <memory>
#include <stdexcept>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <map>
#include <print>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "dun/gameloop.hpp"
#include "dungeon.h"
#include "gamemode.hpp"
#include "localize/localize.hpp"
#include "main.hpp"
#include "mainselect.hpp"
#include "platform/files.hpp"
#include "platform/paths.hpp"
#include "platform/vfs.hpp"
#include "savedata.hpp"
#include "ui/framework.hpp"
#include "userstatus.hpp"

namespace dc::game {

namespace {

using Json = nlohmann::json;

constexpr std::string_view kFolder = "dun/extra";
constexpr const char      *kSaveFile = "dungeons.json";
constexpr int              kSaveSchema = 1;
// atra_grid, atra_registry and kills hold the first six dungeons only (Demon Shaft has no Atla).
constexpr int kDungeonsWithKills = 6;

using Kills = std::array<s16, std::size(CUserStatus{}.kills[0])>;

/** What one extra dungeon keeps between visits. */
struct Progress {
    s8    floor_reached = 0; // never -1: that would make the game rebuild the base's Atla list
    Kills kills{};
};

/** The base dungeon's own progress, set aside while an extra dungeon stands in its slots. */
struct Aside {
    s8    floor_reached = 0;
    Kills kills{};
};

std::map<std::string, Progress> g_progress;
std::string                     g_pending;
int                             g_entrance_floor = -1; // ExtraDungeonEnter's floor, until the entrance asks
const ExtraDungeon             *g_active = nullptr;
Aside                           g_aside;

void Report(std::string_view where, std::string_view message) {
    std::println(stderr, "more dungeons: {}: {}", where, message);
}

std::shared_ptr<const vfs::Mount> DataMount() {
    auto mount = vfs::Base();
    return mount ? mount : vfs::OpenDirectory(PathsDataRoot());
}

std::string OptionalString(const Json &object, const char *key) {
    const auto found = object.find(key);
    if (found == object.end()) {
        return {};
    }
    if (!found->is_string()) {
        throw std::runtime_error(std::format("{} must be text", key));
    }
    return found->get<std::string>();
}

ExtraDungeon Parse(std::string id, const std::vector<std::uint8_t> &bytes) {
    const Json root = Json::parse(bytes.begin(), bytes.end());
    if (!root.is_object()) {
        throw std::runtime_error("expected a JSON object");
    }
    const auto base = root.find("base");
    if (base == root.end() || !base->is_number_integer() || *base < 0 || *base >= DUNGEON_COUNT) {
        throw std::runtime_error(std::format("base must be a dungeon number 0-{}", DUNGEON_COUNT - 1));
    }
    ExtraDungeon dungeon;
    dungeon.name = OptionalString(root, "name");
    dungeon.id = std::move(id);
    if (dungeon.name.empty()) {
        dungeon.name = dungeon.id;
    }
    dungeon.base = base->get<int>();
    dungeon.script = OptionalString(root, "script");
    dungeon.messages = OptionalString(root, "messages");
    if (const auto escape = root.find("escape"); escape != root.end()) {
        if (!escape->is_boolean()) {
            throw std::runtime_error("escape must be true or false");
        }
        dungeon.escape = escape->get<bool>();
    }
    if (const auto town = root.find("town"); town != root.end()) {
        if (!town->is_number_integer() || *town < 0 || *town >= DUNGEON_MAP_BASE) {
            throw std::runtime_error("town must be a town map number (0 Norune, 1 Matataki, ...)");
        }
        dungeon.town = town->get<int>();
    }
    return dungeon;
}

// Every data/dun/extra/<id>.json of every turned-on mod (the Mod Manager merges their data folders).
const std::vector<ExtraDungeon> &Registry() {
    static const std::vector<ExtraDungeon> registry = [] {
        std::vector<ExtraDungeon> found;
        const auto                mount = DataMount();
        for (const vfs::Member &member : mount->List(kFolder)) {
            const std::string_view name = member.name;
            if (member.directory || !name.ends_with(".json")) {
                continue;
            }
            const std::string path = std::format("{}/{}", kFolder, name);
            std::vector<std::uint8_t> bytes;
            if (!vfs::Read(vfs::Find(mount, path), bytes, 1 << 20)) {
                Report(path, "cannot be read; skipped");
                continue;
            }
            try {
                found.push_back(Parse(std::string(name.substr(0, name.size() - 5)), bytes));
                std::println("more dungeons: {} \"{}\" runs on dungeon {}", found.back().id, found.back().name, found.back().base);
            } catch (const std::exception &error) {
                Report(path, std::format("{}; skipped", error.what()));
            }
        }
        return found;
    }();
    return registry;
}

Progress Live(const ExtraDungeon &dungeon, const CUserStatus &status) {
    Progress progress;
    progress.floor_reached = std::max<s8>(status.floor_reached[dungeon.base], 0);
    if (dungeon.base < kDungeonsWithKills) {
        std::ranges::copy(status.kills[dungeon.base], progress.kills.begin());
    }
    return progress;
}

void PutAside(const ExtraDungeon &dungeon, const CUserStatus &status) {
    g_aside.floor_reached = status.floor_reached[dungeon.base];
    if (dungeon.base < kDungeonsWithKills) {
        std::ranges::copy(status.kills[dungeon.base], g_aside.kills.begin());
    }
}

void PutBack(const ExtraDungeon &dungeon, CUserStatus &status) {
    status.floor_reached[dungeon.base] = g_aside.floor_reached;
    if (dungeon.base < kDungeonsWithKills) {
        std::ranges::copy(g_aside.kills, std::begin(status.kills[dungeon.base]));
    }
}

void PutIn(const ExtraDungeon &dungeon, const Progress &progress, CUserStatus &status) {
    status.floor_reached[dungeon.base] = progress.floor_reached;
    if (dungeon.base < kDungeonsWithKills) {
        std::ranges::copy(progress.kills, std::begin(status.kills[dungeon.base]));
    }
}

} // namespace

const ExtraDungeon *ExtraDungeonFind(std::string_view id) {
    const auto &registry = Registry();
    const auto  found = std::ranges::find(registry, id, &ExtraDungeon::id);
    return found == registry.end() ? nullptr : &*found;
}

const ExtraDungeon *ExtraDungeonActive() {
    return g_active;
}

bool ExtraDungeonSetPending(std::string_view id) {
    if (ExtraDungeonFind(id) == nullptr) {
        Report(id, "no such extra dungeon (data/dun/extra/<id>.json)");
        return false;
    }
    g_pending = id;
    return true;
}

bool ExtraDungeonEnter(std::string_view id, int floor) {
    const ExtraDungeon *dungeon = ExtraDungeonFind(id);
    if (dungeon == nullptr || !ExtraDungeonSetPending(id)) {
        return false;
    }
    g_entrance_floor = floor;
    ExtraDungeonsLeave(); // from one extra dungeon straight into another
    selectMapNo = dungeon->base;
    main_select_menu_no = dungeon->base;
    MapJump(DUNGEON_MAP_BASE + dungeon->base, -1);
    return true;
}

int ExtraDungeonTakeEntranceFloor() {
    const int floor = ExtraDungeonActive() != nullptr ? g_entrance_floor : -1;
    g_entrance_floor = -1;
    return floor;
}

void ExtraDungeonsStart() {
    if (g_active != nullptr) {
        return; // already in place: the same dungeon started again (a floor restart)
    }
    if (g_pending.empty()) {
        return;
    }
    const ExtraDungeon *dungeon = ExtraDungeonFind(g_pending);
    g_pending.clear();
    if (dungeon == nullptr || dungeon->base != selectMapNo) {
        return; // the player went somewhere else
    }
    CUserStatus &status = *SaveData->GetDngStatus();
    PutAside(*dungeon, status);
    PutIn(*dungeon, g_progress[dungeon->id], status);
    g_active = dungeon;
    std::println("more dungeons: entered {} (on dungeon {}, deepest floor {})", dungeon->id, dungeon->base,
                 g_progress[dungeon->id].floor_reached + 1);
}

void ExtraDungeonsLeave() {
    if (g_active == nullptr) {
        return;
    }
    CUserStatus &status = *SaveData->GetDngStatus();
    g_progress[g_active->id] = Live(*g_active, status);
    PutBack(*g_active, status);
    std::println("more dungeons: left {}", g_active->id);
    g_active = nullptr;
}

void ExtraDungeonsPrepareImage(void *save_copy) {
    if (g_active != nullptr) {
        PutBack(*g_active, *static_cast<CSaveData *>(save_copy)->GetDngStatus());
    }
}

bool ExtraDungeonsSave(const std::filesystem::path &save_directory) {
    std::map<std::string, Progress> progress = g_progress;
    if (g_active != nullptr) {
        progress[g_active->id] = Live(*g_active, *SaveData->GetDngStatus());
    }
    const std::filesystem::path file = save_directory / kSaveFile;
    if (progress.empty()) {
        std::error_code error;
        std::filesystem::remove(file, error);
        return true;
    }
    Json dungeons = Json::object();
    for (const auto &[id, entry] : progress) {
        dungeons[id] = {
            {"floor_reached", entry.floor_reached},
            {"kills",         entry.kills        },
        };
    }
    const Json root = {
        {"schema_version", kSaveSchema                            },
        {"inside",         g_active != nullptr ? g_active->id : ""},
        {"dungeons",       dungeons                               },
    };
    const std::string text = root.dump(2);
    if (FilesWrite(file, text.data(), text.size(), true) != FilesResult::kWritten) {
        Report(PathsDisplay(file), "could not be written");
        return false;
    }
    return true;
}

void ExtraDungeonsLoad(const std::filesystem::path &save_directory) {
    // The loaded save replaced the status: nothing is set aside any more.
    ExtraDungeonsNewGame();
    const std::filesystem::path file = save_directory / kSaveFile;
    std::ifstream               stream(file, std::ios::binary);
    if (!stream) {
        return;
    }
    const Json root = Json::parse(stream, nullptr, false);
    const auto dungeons = root.is_object() ? root.find("dungeons") : root.end();
    if (!root.is_object() || root.value("schema_version", 0) != kSaveSchema || dungeons == root.end() ||
        !dungeons->is_object()) {
        Report(PathsDisplay(file), "not an extra dungeons file; their progress starts again");
        return;
    }
    for (const auto &[id, entry] : dungeons->items()) {
        Progress progress;
        if (entry.is_object()) {
            progress.floor_reached = static_cast<s8>(std::clamp(entry.value("floor_reached", 0), 0, 127));
            const auto kills = entry.find("kills");
            for (std::size_t i = 0; kills != entry.end() && kills->is_array() && i < kills->size() && i < progress.kills.size(); i++) {
                progress.kills[i] = static_cast<s16>((*kills)[i].is_number_integer() ? (*kills)[i].get<int>() : 0);
            }
        }
        g_progress[id] = progress;
    }
    // Saved inside one (the floor autosave): the resumed floor enters it again. Without its mod the
    // player wakes up in the base dungeon.
    const std::string inside = root.value("inside", "");
    if (!inside.empty() && IsDungeonMap(SaveData->GetMapNo())) {
        ExtraDungeonSetPending(inside);
    }
}

void ExtraDungeonsDelete(const std::filesystem::path &save_directory) {
    std::error_code error;
    std::filesystem::remove(save_directory / kSaveFile, error);
}

void ExtraDungeonsNewGame() {
    g_progress.clear();
    g_pending.clear();
    g_active = nullptr;
}

namespace {
int g_refused_frames = 0; // frames left of "Nothing happened..."
} // namespace

void ExtraDungeonEscapeRefused() {
    g_refused_frames = 120;
}

void ExtraDungeonsOverlayDraw() {
    if (g_refused_frames <= 0) {
        return;
    }
    const int alpha = std::min(0x80, g_refused_frames * 8); // fades out over the last 16 frames
    g_refused_frames--;
    ui::TrackerWindow::DrawStoneBanner(ui::Rect(170, 196, 300, 40), alpha, 0x80,
                                       localize::LocalizeText("more_dungeons.no_escape", "Nothing happened..."));
}

bool ExtraDungeonEscapeAllowed() {
    return g_active == nullptr || g_active->escape;
}

int ExtraDungeonExitMap(int fallback) {
    return g_active != nullptr && g_active->town >= 0 ? g_active->town : fallback;
}

std::string ExtraDungeonScriptPath(std::string fallback) {
    return g_active != nullptr && !g_active->script.empty() ? g_active->script : fallback;
}

std::string ExtraDungeonMessagesPath(std::string fallback) {
    if (g_active == nullptr || g_active->messages.empty()) {
        return fallback;
    }
    std::string path = g_active->messages;
    if (const auto at = path.find("{lang}"); at != std::string::npos) {
        path.replace(at, 6, std::to_string(LanguageCode));
    }
    return path;
}

} // namespace dc::game
