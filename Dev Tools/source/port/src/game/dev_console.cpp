// Dev Tools mod: the in-game console (` key). See dev_console.hpp.

#include "dev_console.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <format>
#include <numbers>
#include <print>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app/gameloop.hpp"
#include "audio/mixer.hpp"
#include "btactstatus.hpp"
#include "dngstatusdata.hpp"
#include "camerafollow.hpp"
#include "character.hpp"
#include "frame.hpp"
#include "dun/gameloop.hpp"
#include "dungeon.h"
#include "editarea.hpp"
#include "editground.hpp"
#include "editloop.hpp"
#include "editloop3.hpp"
#include "effectmacro.hpp"
#include "gamemode.hpp"
#include "gamepad.hpp"
#include "editmapscript.hpp"
#include "itemdata.hpp"
#include "main.hpp"
#include "dev_fly_clips.hpp"
#include "menu_dungeon.hpp"
#include "menu_inventory.hpp"
#include "monstorunit.hpp"
#include "weaponlevelup.hpp"
#include "mglib.hpp"
#include "platform/clock.hpp"
#include "platform/input.hpp"
#include "savedata.hpp"
#include "text/gametext.hpp"
#include "ui/framework.hpp"

namespace dc::game {

namespace {

constexpr std::size_t kLogLines = 200;     // kept for scrolling back
constexpr std::size_t kShownLines = 18;    // drawn above the input line
constexpr std::size_t kLineChars = 96;     // a longer printed line wraps
constexpr std::size_t kInputChars = 120;
constexpr std::size_t kHistory = 50;

struct Console {
    bool                     open = false;
    bool                     hold_pad = false; // after closing, until the closing keys are let go
    bool                     menu_mouse_before = false;
    bool                     grave_was = false;
    bool                     escape_was = false;
    bool                     up_was = false;
    bool                     down_was = false;
    bool                     tab_was = false;
    bool                     exec_done = false;    // dev_autoexec.txt run (first town or dungeon)
    bool                     exec_started = false; // DC_CONSOLE_EXEC taken (first town, dungeon or opening)
    std::string              exec_rest;     // DC_CONSOLE_EXEC commands not run yet
    int                      exec_wait = 0; // frames left of its last "wait N"
    bool                     regen = false;
    int                      warp = -1;
    int                      warp_floor = 0; // a mod place's floor word (0: none)
    int                      frames = 0;
    std::string              input;
    std::deque<std::string>  log;
    std::vector<std::string> history;
    std::size_t              history_at = 0; // history.size() while not browsing it
    std::string              printed;        // what the running command printed, for DevConsoleRun
    bool                     hold_monsters = false; // ai off: the floor's monsters stand still
    struct Bind {
        std::string key;
        std::string command;
        bool        was = false;
    };
    std::vector<Bind> binds; // keys that run a command while the console is shut
    std::size_t       cursor = 0;  // where typing goes in input (input.size(): at its end)
    std::size_t       scroll = 0;  // log lines scrolled back from the newest (PgUp / PgDn)
    int               left_held = 0, right_held = 0, home_held = 0, end_held = 0, pgup_held = 0, pgdn_held = 0;
    bool              files_read = false; // dev_binds.txt and dev_history.txt, read once at the start
    bool              quiet = false;      // Print only fills printed (the link's state file)
} C;

constexpr const char *kBindsFile = "dev_binds.txt";     // the binds, kept between runs (bind / unbind write it)
constexpr const char *kHistoryFile = "dev_history.txt"; // the typed commands, kept between runs

// The link: another program (Claude) puts commands in claude_in.txt, reads claude_state.txt and claude_out.txt.
constexpr const char *kLinkIn = "claude_in.txt";       // commands, one a line, as exec runs them; taken when read
constexpr const char *kLinkTaken = "claude_in.taken";  // claude_in.txt while it is read
constexpr const char *kLinkState = "claude_state.txt"; // frame, console state and where, twice a second
constexpr const char *kLinkOut = "claude_out.txt";     // every console line of this run

void Print(std::string_view text) {
    for (std::size_t start = 0; start <= text.size();) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view line = text.substr(start, end - start);
        if (!C.printed.empty()) {
            C.printed += '\n';
        }
        C.printed += line;
        start = end + 1;
        if (C.quiet) {
            continue;
        }
        std::println("console: {}", line);
        static std::ofstream out(kLinkOut, std::ios::trunc); // emptied at each start
        out << line << std::endl;
        do {
            std::size_t cut = line.size();
            if (cut > kLineChars) {
                const std::size_t space = line.rfind(' ', kLineChars);
                cut = space != std::string_view::npos && space > 0 ? space : kLineChars;
            }
            C.log.emplace_back(line.substr(0, cut));
            line.remove_prefix(cut);
            while (!line.empty() && line.front() == ' ') {
                line.remove_prefix(1); // the spaces it broke at
            }
        } while (!line.empty());
    }
    while (C.log.size() > kLogLines) {
        C.log.pop_front();
    }
}

std::string Lower(std::string_view text) {
    std::string out(text);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// Letters and digits only, lower case: "Serpent Sword" and "serpentsword" match.
std::string Squash(std::string_view text) {
    std::string out;
    for (const unsigned char c : text) {
        if (std::isalnum(c) != 0) {
            out += static_cast<char>(std::tolower(c));
        }
    }
    return out;
}

bool ParseInt(std::string_view text, int &value) {
    if (!text.empty() && text.front() == '+') {
        text.remove_prefix(1);
    }
    auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return !text.empty() && error == std::errc{} && end == text.data() + text.size();
}

std::vector<std::string_view> Words(std::string_view line) {
    std::vector<std::string_view> words;
    for (std::size_t at = 0; at < line.size();) {
        const std::size_t start = line.find_first_not_of(" \t", at);
        if (start == std::string_view::npos) {
            break;
        }
        const std::size_t end = std::min(line.find_first_of(" \t", start), line.size());
        words.push_back(line.substr(start, end - start));
        at = end;
    }
    return words;
}

// ---------------------------------------------------------------- items

struct Item {
    int         id;
    std::string name;
};

// A line of a message file, as ClsMes::GetTextLineDataTop finds it; null where it has none.
const short *FindMessage(const short *file, int line) {
    const int    count = file[0];
    const short *body = &file[1];
    for (int i = 0; i < count; i++) {
        if (line == body[i * 2 + 1]) {
            return &body[count] + body[i * 2 + 2];
        }
    }
    return nullptr;
}

// Every item that has a name in the loaded system messages, in the language the game runs in.
const std::vector<Item> &Items() {
    static std::vector<Item> items;
    static const short      *read_from = nullptr;
    if (SystemMes == nullptr || read_from == SystemMes) {
        return items;
    }
    read_from = SystemMes;
    items.clear();
    auto add = [](int id) {
        if (GetCommonItemDataMsg(id) == 0) {
            return;
        }
        const short *codes = FindMessage(SystemMes, GetCommonItemDataSystemMsg(id));
        if (codes == nullptr) {
            return;
        }
        std::string name = text::GameTextDecode(codes);
        std::erase_if(name, [](char c) { return c == '\n' || c == '\r'; });
        if (!Squash(name).empty()) {
            items.push_back({id, std::move(name)});
        }
    };
    for (int id = ITEM_ATTACH_START; id < ITEM_DUNGEON_END; ++id) {
        add(id);
    }
    for (int id = ITEM_WEAPON_START; id < ITEM_WEAPON_END; ++id) {
        add(id);
    }
    return items;
}

const Item *ItemById(int id) {
    for (const Item &item : Items()) {
        if (item.id == id) {
            return &item;
        }
    }
    return nullptr;
}

// An item by number, or by name: an exact name first, else the one name containing the text.
const Item *FindItem(std::string_view text, std::string &why) {
    int id = 0;
    if (ParseInt(text, id)) {
        const Item *item = ItemById(id);
        if (item == nullptr) {
            why = std::format("no item has number {} (try: items <name>)", id);
        }
        return item;
    }
    const std::string want = Squash(text);
    std::vector<const Item *> found;
    for (const Item &item : Items()) {
        const std::string name = Squash(item.name);
        if (name == want) {
            return &item;
        }
        if (name.find(want) != std::string::npos) {
            found.push_back(&item);
        }
    }
    if (found.size() == 1) {
        return found.front();
    }
    why = found.empty() ? std::format("no item is called \"{}\" (try: items <part of a name>)", text)
                        : std::format("\"{}\" matches {} items - use a number (items {})", text, found.size(), text);
    return nullptr;
}

// ---------------------------------------------------------------- places

struct Place {
    std::string_view name;
    int              map;   // MapJump number
    int              floors; // dungeons: floors in its list (MaxFloorTbl), 0 for a town
};

constexpr std::array<Place, 11> kPlaces = {{
    {"norune", 0, 0},
    {"matataki", 1, 0},
    {"queens", 2, 0},
    {"muska", 3, 0},
    {"yellowdrops", 4, 0},
    {"dbc", DUNGEON_MAP_BASE + 0, 15},
    {"wiseowl", DUNGEON_MAP_BASE + 1, 17},
    {"shipwreck", DUNGEON_MAP_BASE + 2, 18},
    {"sunmoon", DUNGEON_MAP_BASE + 3, 18},
    {"moonsea", DUNGEON_MAP_BASE + 4, 15},
    {"gallery", DUNGEON_MAP_BASE + 5, 25},
}};

// What other mods added (DevConsoleAddCommand / DevConsoleAddPlace). Deques: entries never move once added.
struct ModCommand {
    std::string       name;
    std::string       usage;
    DevConsoleCommand run;
};
struct ModPlace {
    std::string   name;
    int           floors;
    DevConsoleWarp go;
};
std::deque<ModCommand> &ModCommands() {
    static std::deque<ModCommand> commands; // filled from other files' start-up code, so made on first use
    return commands;
}
std::deque<ModPlace> &ModPlaces() {
    static std::deque<ModPlace> places;
    return places;
}
constexpr int kModWarp = 10000; // C.warp for mod place n: kModWarp + n

const ModCommand *FindModCommand(std::string_view name) {
    const std::string want = Lower(name);
    for (const ModCommand &command : ModCommands()) {
        if (command.name == want) {
            return &command;
        }
    }
    return nullptr;
}

std::string PlaceNames(bool dungeons_only) {
    std::string out;
    for (const Place &place : kPlaces) {
        if (!dungeons_only || place.floors > 0) {
            out += out.empty() ? "" : " ";
            out += place.name;
        }
    }
    if (!dungeons_only) {
        for (const ModPlace &place : ModPlaces()) {
            out += " " + place.name;
        }
    }
    return out;
}

const Place *FindPlace(std::string_view text) {
    const std::string want = Squash(text);
    for (const Place &place : kPlaces) {
        if (place.name.starts_with(want) && !want.empty()) {
            return &place;
        }
    }
    return nullptr;
}

// ---------------------------------------------------------------- commands

// The opening plays with its own camera and loop (title/opening.cpp); the console's cameras and freeze reach it too.
bool InScene() { return mode == GAME_MODE_OPENING; }

bool HaveSave(bool in_play) {
    if (SaveData == nullptr || !in_play) {
        Print("start or load a game first: this works in a town or a dungeon");
        return false;
    }
    return true;
}

void Heal() {
    CDngStatusData &status = *SaveData->GetDngStatus();
    for (int i = 0; i < 6; ++i) {
        status.SetNextLife(i, status.max_hp[i], 0.0f);
        status.next_hp[i] = status.max_hp[i];
        status.water_now[i] = status.water_max[i];
        status.drink_next[i] = static_cast<s16>(status.water_max[i]);
        status.drink_step[i] = 0;
        status.ailments[i] = 0;
        status.ailment_frames[i] = 0;
    }
}

struct Usage {
    std::string_view names; // the command and its other names, space separated
    std::string_view text;
};

constexpr std::array<Usage, 48> kUsage = {{
    {"help ?", "help [command]: every command, or how one works"},
    {"where", "where: the map, mode, floor and where you stand (in a dungeon also the monsters left)"},
    {"items", "items <part of a name>: item numbers and names, e.g. items sword"},
    {"give", "give <item> [count]: by number or name, e.g. give fruit of eden 3 (Tab fills names)"},
    {"gold gilda money", "gold <0-65535>: sets the party's Gilda"},
    {"heal", "heal: full HP and water for everyone, ailments cured"},
    {"regen god", "regen: on/off, HP and water refilled every frame (a one-hit kill still kills)"},
    {"warp goto", "warp <place> [floor]: go there now, e.g. warp wiseowl 6 (opens the floor list down to it)"},
    {"unlock reach", "unlock <dungeon> <floor>: opens its floor list down to that floor"},
    {"story", "story <1-6>: your save gains what the chapters before it give (flags, party, floors)"},
    {"atla", "atla <town 0-6> <n,n,...>: gives that town's Atla, as the game numbers them (0 = Norune)"},
    {"flag", "flag <0-8191> [0|1]: reads or sets a game flag"},
    {"intflag", "intflag <0-31> [value]: reads or sets an int flag (0 is the story counter)"},
    {"pos tp", "pos <x> <z> [height] [facing]: stand there in this town (where shows numbers to use)"},
    {"camera cam", "camera <angle> [distance] [height]: aims the town camera"},
    {"freecam flycam", "freecam [freeze|live|off]: fly the camera, cutscenes too; mouse looks, WASD, Space/C, Shift, Ctrl"},
    {"orbit", "orbit [freeze|live|off]: circle the player; A/D turn, Space/C tilt, W/S distance"},
    {"freeze pause", "freeze: the world stands still / goes on ('.' steps one frame while frozen)"},
    {"slowmo slow", "slowmo [2-10]: the world runs one frame in that many; slowmo again: off"},
    {"speed", "speed <n>: 2 to 10 runs the game (cutscenes too) n times as fast, -2 to -10 n times slower, 1 normal"},
    {"noclip", "noclip: walk through anything the way the camera looks, Space/C up and down, Shift fast"},
    {"fly", "fly: walk as ever without falling, Space/C rise and sink; walls and floors still stop you"},
    {"flypose", "flypose [joint x y z]: the floating pose's joint angles (degrees); alone: the whole pose"},
    {"fov", "fov [5-150]: the camera's field of view (flying: Z/X)"},
    {"roll", "roll [degrees]: tilts the free camera (flying: Q/E, R resets)"},
    {"dof", "dof <near> [far] [1-4] | auto [s] | off: depth of field"},
    {"smooth", "smooth: the free camera eases in and out (for recording)"},
    {"hud", "hud: hides or shows the HUD (flying: H); with freecam / orbit on, cutscene text boxes too"},
    {"campos", "campos [x z height yaw pitch roll fov]: prints or sets the free camera"},
    {"photo", "photo: freecam with the world frozen and the HUD hidden, in one go; photo again or Esc: back"},
    {"kill killall", "kill: every monster on the floor falls (drops, ABS and kills count)"},
    {"key", "key: the gate key a monster on this floor carries, now"},
    {"map", "map: this floor's map, chests and monsters show"},
    {"ai monsters", "ai: monsters stand still / move again"},
    {"spawn", "spawn [count] [monster]: this floor's monsters beside you (spawn list: which this floor has)"},
    {"stat stats", "stat [who|all|0-5] [hp|water|def <n>]: the party's max HP, water, defense"},
    {"weapon wep", "weapon [fix | abs | level <n> | attack|endurance|speed|magic <n>]: the active character's weapon"},
    {"weather", "weather [clear|cloudy|fog|drizzle|rain|storm|snow|blizzard|sand|auto]: holds one (Weather mod)"},
    {"season", "season [spring|summer|autumn|winter|auto]: holds one (Seasons mod; textures change on the next map)"},
    {"day", "day [n]: the Adventure Day (the Seasons mod's calendar runs from it)"},
    {"exec", "exec <file>: runs its commands, one a line (# comments, wait N); dev_autoexec.txt runs at the start"},
    {"echo", "echo <text>: prints it (for exec files)"},
    {"bind binds", "bind <key> <command>: the key runs it with the console shut; bind alone lists them. Kept in dev_binds.txt"},
    {"unbind", "unbind <key>: takes a bind off"},
    {"clear", "clear: empties this log"},
    {"close exit", "close: shuts the console (` or Esc do too)"},
    {"keys", "Typing: Left/Right, Ctrl+Left/Right a word, Home/End, Backspace/Delete (Ctrl: a word), PgUp/PgDn scroll"},
    {"history", "Up/Down: earlier commands (kept in dev_history.txt)"},
}};

const Usage *FindUsage(std::string_view name) {
    const std::string want = Lower(name);
    for (const Usage &usage : kUsage) {
        for (std::string_view names = usage.names; !names.empty();) {
            const std::size_t gap = std::min(names.find(' '), names.size());
            if (names.substr(0, gap) == want) {
                return &usage;
            }
            names.remove_prefix(std::min(gap + 1, names.size()));
        }
    }
    return nullptr;
}

void Help(const std::vector<std::string_view> &args) {
    if (args.size() > 1) {
        const Usage *usage = FindUsage(args[1]);
        const ModCommand *added = FindModCommand(args[1]);
        Print(usage != nullptr   ? std::string(usage->text)
              : added != nullptr ? added->usage
                                 : std::format("no command \"{}\" - help alone lists them", args[1]));
        return;
    }
    Print("` or Esc closes.   Tab fills in names.   Up / Down: earlier commands.   help <command>: one in full.   help keys");
    Print("give <item> [count]   an item or weapon, by number or name (e.g. give fruit of eden 3)");
    Print("items <text>          find item numbers by name (items sword)");
    Print("gold <amount>         set the party's Gilda (0-65535)");
    Print("heal                  full HP and water, ailments cured");
    Print("regen                 on/off: HP and water refilled every frame (a one-hit kill still kills)");
    Print("warp <place> [floor]  go there now (a dungeon's floor list, opened down to that floor): " + PlaceNames(false));
    Print("unlock <dungeon> <floor>   open its floor list down to that floor: " + PlaceNames(true));
    Print("story <1-6>           your save gains what chapters before it give (flags, party, floors)");
    Print("atla <town 0-6> <n,n>   give Atla of a town (0 = Norune), as the game numbers them");
    Print("flag <n> [0|1]   intflag <n> [value]   read or set a game flag (0-8191) / int flag (0-31)");
    Print("where                 map, mode and floor; in a town where you stand and the camera   clear   empty this log");
    Print("pos <x> <z> [height] [facing]   stand there in this town      camera <angle> [distance] [height]   aim it");
    Print("freecam [freeze]      fly the camera; the world goes on or stands still   orbit [freeze]  circle");
    Print("freeze  stop / restart the world   noclip  through walls   fly  no falling   Esc (shut): all off");
    Print("fov [deg]   roll [deg]   dof <dist> [far] [1-4] | auto | off   smooth   hud   slowmo [2-10]   speed <-10..10>");
    Print("campos [x z height yaw pitch roll fov]   flying: Z/X fov, Q/E roll, R reset, H hud, . a frame");
    Print("Dungeon:  kill  every monster falls (drops, ABS)   key  this floor's key   map  floor map + monsters");
    Print("          ai  monsters stand still / move again");
    Print("stat [who] [hp|water|def <n>]   the party's max HP, water, defense (who: toan..osmond, 0-5, all)");
    Print("weapon [fix | abs | level <n> | attack|endurance|speed|magic <n>]   the active character's weapon");
    Print("exec <file>   run a file of commands (dev_autoexec.txt runs by itself at start)   echo <text>");
    Print("bind <key> <command>   the key runs it with the console shut (bind alone: list)   unbind <key>");
    Print("weather <kind|auto>   season <name|auto>   day [n]   spawn [count] [monster]   photo");
    for (const ModCommand &command : ModCommands()) {
        Print(command.usage); // other mods' commands
    }
}

void Give(const std::vector<std::string_view> &args) {
    if (args.size() < 2) {
        Print("give <item number or name> [count]");
        return;
    }
    int count = 1;
    std::string_view what(args[1].data(), args.back().data() + args.back().size() - args[1].data());
    if (args.size() >= 3 && ParseInt(args.back(), count)) {
        what = std::string_view(args[1].data(), args[args.size() - 2].data() + args[args.size() - 2].size() - args[1].data());
    } else {
        count = 1;
    }
    if (count < 1 || count > 99) {
        Print("count must be 1 to 99");
        return;
    }
    std::string why;
    const Item *item = FindItem(what, why);
    if (item == nullptr) {
        Print(why);
        return;
    }
    CDngStatusData &status = *SaveData->GetDngStatus();
    int given = 0;
    std::string stopped;
    for (; given < count; ++given) {
        if (item->id >= ITEM_WEAPON_START) {
            if (status.CheckWeaponRot(item->id) >= 10) {
                stopped = "that character's weapons are full (10)";
                break;
            }
        } else if (const int full = status.CheckItemGet(item->id); full != 0) {
            stopped = full == 2 ? "attachments are full" : "the item pack is full";
            break;
        }
        if (status.GetItem(item->id, 0) < 0) {
            stopped = "the game would not take it";
            break;
        }
    }
    if (given > 0) {
        Print(std::format("gave {} x {} ({})", given, item->name, item->id));
    }
    if (!stopped.empty()) {
        Print(std::format("stopped: {}", stopped));
    }
}

void ListItems(const std::vector<std::string_view> &args) {
    if (Items().empty()) {
        Print("item names are not loaded yet");
        return;
    }
    const std::string want = args.size() > 1 ? Squash(std::string_view(args[1].data(), args.back().data() + args.back().size() - args[1].data())) : "";
    int shown = 0;
    int total = 0;
    std::string line;
    for (const Item &item : Items()) {
        if (!want.empty() && Squash(item.name).find(want) == std::string::npos) {
            continue;
        }
        ++total;
        if (shown >= 60) {
            continue;
        }
        std::string entry = std::format("{} {}", item.id, item.name);
        if (line.size() + entry.size() + 3 > kLineChars) {
            Print(line);
            line.clear();
        }
        line += line.empty() ? entry : "   " + entry;
        ++shown;
    }
    if (!line.empty()) {
        Print(line);
    }
    if (total == 0) {
        Print("no item names match");
    } else if (total > shown) {
        Print(std::format("... {} more - narrow it down", total - shown));
    }
}

void Gold(const std::vector<std::string_view> &args) {
    int amount = 0;
    if (args.size() != 2 || !ParseInt(args[1], amount) || amount < 0 || amount > 65535) {
        Print("gold <0-65535>");
        return;
    }
    SaveData->GetDngStatus()->money = static_cast<u16>(amount);
    Print(std::format("Gilda set to {}", amount));
}

void Unlock(const std::vector<std::string_view> &args);

// A mod's place by name start (after the game's own), or -1.
int FindModPlace(std::string_view text) {
    const std::string want = Squash(text);
    const auto &places = ModPlaces();
    for (std::size_t i = 0; i < places.size() && !want.empty(); ++i) {
        if (places[i].name.starts_with(want)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void Warp(const std::vector<std::string_view> &args, bool in_play) {
    if (const int n = args.size() == 2 || args.size() == 3 ? FindModPlace(args[1]) : -1;
        n >= 0 && FindPlace(args[1]) == nullptr) {
        const ModPlace &place = ModPlaces()[n];
        int floor = 0;
        if (args.size() == 3 && (place.floors == 0 || !ParseInt(args[2], floor) || floor < 1 || floor > place.floors)) {
            Print(place.floors == 0 ? std::format("warp {}: it has no floors to pick", place.name)
                                    : std::format("warp {} [1-{}]", place.name, place.floors));
            return;
        }
        if (!in_play) {
            Print("warp works from a town or a dungeon");
            return;
        }
        C.warp = kModWarp + n;
        C.warp_floor = floor;
        Print(std::format("warping to {}{}", place.name, floor > 0 ? std::format(" floor {}", floor) : ""));
        return;
    }
    const Place *place = args.size() == 2 || args.size() == 3 ? FindPlace(args[1]) : nullptr;
    if (place == nullptr || (args.size() == 3 && place->floors == 0)) {
        Print("warp <place> [floor]: " + PlaceNames(false));
        return;
    }
    if (args.size() == 3 && in_play) {
        Unlock(args); // warp wiseowl 8: its floor list open down to 8 first
    }
    if (!in_play) {
        Print("warp works from a town or a dungeon");
        return;
    }
    C.warp = place->map;
    Print(std::format("warping to {}{}", place->name, place->floors > 0 ? " (its floor list)" : ""));
}

void Unlock(const std::vector<std::string_view> &args) {
    const Place *place = args.size() == 3 ? FindPlace(args[1]) : nullptr;
    int floor = 0;
    if (place == nullptr || place->floors == 0 || !ParseInt(args[2], floor)) {
        Print("unlock <dungeon> <floor>: " + PlaceNames(true));
        return;
    }
    if (floor < 1 || floor > place->floors) {
        Print(std::format("{} has floors 1 to {}", place->name, place->floors));
        return;
    }
    CDngStatusData &status = *SaveData->GetDngStatus();
    s8 &reached = status.floor_reached[place->map - DUNGEON_MAP_BASE];
    if (reached >= floor - 1) {
        Print(std::format("{} is already open down to floor {}", place->name, reached + 1));
        return;
    }
    reached = static_cast<s8>(floor - 1);
    Print(std::format("{} floor list open down to floor {}", place->name, floor));
}

void Story(const std::vector<std::string_view> &args) {
    int chapter = 0;
    if (args.size() != 2 || !ParseInt(args[1], chapter) || chapter < 1 || chapter > 6) {
        Print("story <1-6>");
        return;
    }
    app::GameApplyStory(chapter);
    Print(std::format("your game now has what the chapters before chapter {} give: story flags, party, earlier floors", chapter));
    Print("(the story counter never goes down; leave the area and come back for towns to notice)");
}

void Atla(const std::vector<std::string_view> &args) {
    int town = 0;
    if (args.size() != 3 || !ParseInt(args[1], town) || town < 0 || town > 6) {
        Print("atla <town 0-6> <n,n,...>  (Atla 40-167 as the game numbers them)");
        return;
    }
    std::vector<int> atla;
    for (std::string_view rest = args[2];;) {
        const std::size_t comma = rest.find(',');
        int number = 0;
        if (!ParseInt(rest.substr(0, comma), number) || number < 0x28 || number >= 0x28 + 128) {
            Print(std::format("\"{}\" is not an Atla number (40-167)", rest.substr(0, comma)));
            return;
        }
        atla.push_back(number);
        if (comma == std::string_view::npos) {
            break;
        }
        rest = rest.substr(comma + 1);
    }
    int given = 0;
    for (const int number : atla) {
        if (GetAtraTipNowHave(number, town) == 0 && SaveData->AtraChipGet(town, number - 0x28) != 0) {
            ++given;
        }
    }
    Print(std::format("gave {} of {} Atla to town {} (the rest were held already)", given, atla.size(), town));
}

void Flag(const std::vector<std::string_view> &args, bool integer) {
    const int last = integer ? 31 : 8191;
    int number = 0;
    int value = 0;
    if (args.size() < 2 || args.size() > 3 || !ParseInt(args[1], number) || number < 0 || number > last ||
        (args.size() == 3 && (!ParseInt(args[2], value) || (!integer && value != 0 && value != 1)))) {
        Print(integer ? "intflag <0-31> [value]" : "flag <0-8191> [0|1]");
        return;
    }
    const std::string_view kind = integer ? "int flag" : "flag";
    if (args.size() == 3) {
        integer ? SaveData->SetGameIntFlag(number, value) : SaveData->SetGameFlag(number, value);
    }
    const int now = integer ? SaveData->GetGameIntFlag(number) : SaveData->GetGameFlag(number);
    Print(std::format("{} {} = {}", kind, number, now));
}

void WhereInTown();

void Where() {
    constexpr std::array<std::string_view, 15> kModes = {"title",  "attract movie",  "town",  "dungeon",    "?",
                                                         "opening", "?",             "developer menu", "?",
                                                         "dungeon loader", "memory check", "trial end", "?", "save",
                                                         "language"};
    const std::string_view what = mode >= 0 && mode < static_cast<int>(kModes.size()) ? kModes[static_cast<std::size_t>(mode)] : "?";
    std::string line = std::format("mode {} ({}), map {}", mode, what, MapNo);
    if (SaveData != nullptr && mode == GAME_MODE_DUNGEON) {
        line += std::format(", floor {}", SaveData->GetDngStatus()->cur_floor + 1);
        if (NowMonstorUnit != nullptr) {
            line += std::format(", {} monsters alive", NowMonstorUnit->alive_count);
        }
        if (CharaFrame != nullptr) {
            line += std::format(", player at {:.0f} {:.0f} {:.0f}", CharaFrame->position[0], CharaFrame->position[1],
                                CharaFrame->position[2]);
        }
    }
    if (SaveData != nullptr) {
        line += std::format(", story counter {}", SaveData->GetGameIntFlag(0));
    }
    Print(line);
    WhereInTown();
}

bool ParseFloat(std::string_view text, float &value) {
    auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size();
}

// Walking about a town (not inside a house, not building): where pos and camera work.
bool InTown() {
    return mode == GAME_MODE_EDIT && EdInteriorFlag == 0 && GameMode == ED_MODE_WALK && Chara != nullptr;
}

// Where the player stands and how the camera looks, in the numbers pos and camera take.
void WhereInTown() {
    if (!InTown()) {
        return;
    }
    sceVu0FVECTOR at{}, turn{};
    Chara->GetPosition(at);
    Chara->GetRotation(turn);
    constexpr float kDegrees = 57.29578f;
    Print(std::format("pos {:.0f} {:.0f} {:.0f} {:.0f}   camera {:.0f} {:.0f} {:.0f}", at[0], at[2], at[1], turn[1] * kDegrees,
                      MainCamera.GetAngle() * kDegrees, MainCamera.GetDistance(), MainCamera.GetHeight()));
    // The building ground under the player: which area and square (cell), and that area's corner in the world, so a
    // square's world place is corner + square * size (cells of mods' grids, roads, rivers count from there).
    for (int i = 0; pEditGround != nullptr && i < 4; i++) {
        CEditArea *area = pEditGround->areas[i];
        if (area == nullptr) {
            continue;
        }
        float corner[4] = {};
        area->GetOffset(corner);
        if (area->CheckArea(at[0], at[1], at[2]) == 0) {
            Print(std::format("ground area {}: corner at {:.0f} {:.0f}, {} x {} squares", i, corner[0], corner[2],
                              area->width, area->height));
            continue;
        }
        CVector3_i_ cell{};
        area->GetPos(&cell, at[0], at[1], at[2]);
        constexpr std::array<std::string_view, 3> kKinds = {"", " (road)", " (river)"};
        const int extra = area->GetPartsExtra(cell.x, cell.z);
        Print(std::format("ground area {} square {} {}{}, the area's corner at {:.0f} {:.0f}", i, cell.x, cell.z,
                          extra >= 0 && extra < 3 ? kKinds[static_cast<std::size_t>(extra)] : "", corner[0], corner[2]));
    }
}

// pos <x> <z> [y] [facing]: the player there (town units, facing in degrees), the camera behind them.
void Pos(const std::vector<std::string_view> &args) {
    float v[4] = {};
    sceVu0FVECTOR at{}, turn{};
    if (InTown()) {
        Chara->GetPosition(at);
        Chara->GetRotation(turn);
    }
    v[2] = at[1];
    v[3] = turn[1] * 57.29578f;
    if (args.size() < 3 || args.size() > 5 || !InTown()) {
        Print(InTown() ? "pos <x> <z> [height] [facing degrees]   (where shows yours)" : "pos: walk about a town first");
        return;
    }
    for (std::size_t i = 1; i < args.size(); i++) {
        if (!ParseFloat(args[i], v[i - 1])) {
            Print(std::format("pos: {} is not a number", args[i]));
            return;
        }
    }
    Chara->SetPosition(v[0], v[2], v[1]);
    Chara->SetRotation(turn[0], v[3] / 57.29578f, turn[2]);
    Chara->ClothStep(-1);
    MainCamera.SetFollow(v[0], 14.0f + v[2], v[1]); // as the town's own reload puts it back
    MainCamera.Step(-1);
    WhereInTown();
}

// camera <angle> [distance] [height]: turn the town's camera about the player (degrees), and pull it back or up.
// The angle stays; the town camera eases distance and height back into its own range over the next frames.
void Camera(const std::vector<std::string_view> &args) {
    float v[3] = {0.0f, MainCamera.GetDistance(), MainCamera.GetHeight()};
    if (args.size() < 2 || args.size() > 4 || !InTown()) {
        Print(InTown() ? "camera <angle degrees> [distance] [height]   (where shows them)" : "camera: walk about a town first");
        return;
    }
    for (std::size_t i = 1; i < args.size(); i++) {
        if (!ParseFloat(args[i], v[i - 1])) {
            Print(std::format("camera: {} is not a number", args[i]));
            return;
        }
    }
    MainCamera.SetAngle(v[0] / 57.29578f);
    MainCamera.SetDistance(v[1]);
    MainCamera.SetHeight(v[2]);
    MainCamera.Step(-1);
    WhereInTown();
}

// ---------------------------------------------------------------- free camera, orbit, freeze, noclip

constexpr float kDegrees = 57.29578f;

struct View {
    int   camera = 0;               // 0 the game's, 1 free (flying), 2 orbit about the player
    bool  frozen = false;           // the town, house or dungeon being walked stands still
    bool  frozen_by_camera = false; // from "freecam freeze" / "orbit freeze": the camera going off ends it
    bool  play = true;              // the last frame drawn walked the player (no cutscene)
    bool  noclip = false;           // the player flies through walls
    bool  fly = false;              // the player walks as the game moves him but does not fall; Space / C rise and sink
    bool  fly_posed = false;        // fly's hover stand took the place of the walk / run
    int   hover_time = 0;           // fly: frames hovered, for the bob; 0 when not hovering
    float hover_shown[3] = {};      // fly: where the hover drew the player last frame
    float hover_turn[3] = {};       // and how it turned him
    float hover_last[4] = {};       // fly: where the game had him then (x y z), and his facing
    float lean = 0.0f;              // fly: tipped forward into his motion, radians
    float bank = 0.0f;              // fly: tipped into a turn, radians
    float pose_weight = 0.0f;       // fly: how far into the floating pose he has come (0-1)
    bool  clips = false;            // fly: a hero posed by the Blender clips (a Viltrumite: steady, sure of himself)
    float plane = 0.0f;             // fly: how far Osmond is into flying as a plane (0-1); his camera rides along it
    float rotor_turn = 0.0f;        // fly: Osmond's rotor, radians
    float prop_dir[3] = {};         // fly: where his rotor points, eased (the plane camera looks along it)
    bool  prop_seen = false;        // prop_dir is set
    bool  plane_shown = false;      // this frame the plane camera is the one shown
    float drift = 0.0f;             // fly: how fast he is carried along (0-1), eased
    float lift = 0.0f;              // fly: rising (+1) or sinking (-1), eased
    bool  start_camera = false;     // take the look of the game's camera at the next frame drawn
    bool  start_body = false;       // noclip: take where the player stands
    bool  pinned = false;           // campos placed the camera: kept through the frames before it is drawn
    bool  mouse = false;            // the mouse is the camera's (InputSetMenuMouse)
    std::uint16_t pad_was = 0;      // the controller's buttons last frame (presses are what is new)
    bool  pad_fast = false;         // L3: the controller flies the camera four times as fast
    bool  pad_used = false;         // the controller moved the camera: its buttons are the ones shown
    bool  smooth = false;           // motion and look ease in and out, for recording
    bool  hud_hidden = false;
    int   place = -1;               // the map the look belongs to
    int   stepped = -1;             // the frame the camera last moved in
    int   slowmo = 1;               // the world runs one frame in this many
    int   fast = 1;                 // speed: the game's clock runs this many times its own rate
    bool  sound_held[audio::kPorts] = {}; // freeze holds this sound port
    bool  music_paused[2] = {};     // ports 0 (music) and 1 (dungeon music / ambience): stopped mid-song by freeze
    int   sound_volume[audio::kPorts] = {}; // the effect ports' volumes before freeze muted them
    double base_rate = 60.0;        // that own rate (the config's tick rate), kept while fast
    int   step_frame = -1;          // frozen: the frame "." lets run
    float eye[3] = {};
    float yaw = 0.0f;               // as the room editor's free camera: the look is (sin yaw, -sin pitch, cos yaw)
    float pitch = 0.0f;
    float yaw_to = 0.0f;            // where smooth eases yaw and pitch to
    float pitch_to = 0.0f;
    float velocity[3] = {};         // the free camera's motion a frame (eased when smooth)
    float roll = 0.0f;              // radians
    float fov = 0.0f;               // degrees across; 0: the game's
    float game_projection = 800.0f; // the game's own projection, kept while ours is set
    float set_projection = 0.0f;    // ours as last set; 0: none
    float speed = 2.0f;             // free camera: units a frame (a town is thousands across, the player 14 tall)
    float distance = 60.0f;         // orbit: from the player's chest
    float body[3] = {};             // noclip: where the player is kept
    float dof_near = 0.0f;          // depth of field: blur beyond this distance; 0 off, below 0 on the player
    float dof_far = 0.0f;           // and more beyond this
    int   dof_strength = 2;         // 1-4
    int   hud_saved[3] = {};        // DebugStatus[10], MonstorNameOff, draw_clock before hud hid them
} V;

CCameraFollow &ConsoleCamera() {
    static CCameraFollow camera(60.0f, 0.0f, 0.0f, 1.0f);
    static const bool still = (camera.FollowOff(), true); // only ever placed by hand
    (void)still;
    return camera;
}

int MapKey() {
    return mode * 4096 + MapNo * 2 + EdInteriorFlag;
}

float KeyDown(const char *key) {
    return InputBindSourceHeld(key) ? 1.0f : 0.0f;
}

// A stick byte of the controller as -1..1, nothing inside a small dead zone (a stick at rest drifts).
float Stick(std::uint8_t byte) {
    constexpr float kDead = 0.18f;
    const float     at = (static_cast<float>(byte) - 128.0f) / 127.0f;
    return std::abs(at) <= kDead ? 0.0f : std::clamp((at - std::copysign(kDead, at)) / (1.0f - kDead), -1.0f, 1.0f);
}

void LookAlong(const float dir[3]) {
    const float length = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (length > 1e-6f) {
        V.yaw = V.yaw_to = std::atan2(dir[0], dir[2]);
        V.pitch = V.pitch_to = std::asin(std::clamp(-dir[1] / length, -1.0f, 1.0f));
    }
}

// Degrees across the 640 wide screen for a projection (the game's is 800 in towns and dungeons: about 44).
float FovOf(float projection) {
    return 2.0f * std::atan(320.0f / projection) * kDegrees;
}

float ProjectionOf(float fov) {
    return 320.0f / std::tan(fov / kDegrees / 2.0f);
}

// The game's projection: what is set now, unless that is ours still standing (a frozen dungeon sets none).
float GameProjection() {
    const float now = MGGetProjection();
    if (V.set_projection == 0.0f || now != V.set_projection) {
        V.game_projection = now;
    }
    return V.game_projection;
}

// Our field of view while a console camera is on; the game's back otherwise.
void ApplyProjection() {
    const float game = GameProjection();
    const bool  ours = V.camera != 0 && V.fov > 0.0f;
    const float want = ours ? ProjectionOf(V.fov) : game;
    if (MGGetProjection() != want) {
        MGSetProjection(want);
    }
    V.set_projection = ours ? want : 0.0f;
}

// The player being walked: in a town or house the character, in a dungeon its frame (what the game moves).
bool PlayerAt(float at[3]) {
    sceVu0FVECTOR here{};
    if (mode == GAME_MODE_EDIT && EdExchangeInfo.player != nullptr) {
        EdExchangeInfo.player->GetPosition(here);
    } else if (mode == GAME_MODE_DUNGEON && CharaFrame != nullptr) {
        std::copy_n(CharaFrame->position, 3, here);
    } else {
        return false;
    }
    std::copy_n(here, 3, at);
    return true;
}

void PlayerPut(const float at[3]) {
    if (mode == GAME_MODE_EDIT && EdExchangeInfo.player != nullptr) {
        EdExchangeInfo.player->SetPosition(at[0], at[1], at[2]);
        EdExchangeInfo.player->GetVelocity()->y = 0.0f; // no fall built up while held in the air
    } else if (mode == GAME_MODE_DUNGEON && CharaFrame != nullptr) {
        CharaFrame->SetPosition(at[0], at[1], at[2]);
        CharaMain.SetPosition(at[0], at[1], at[2]); // the drawn character puts its own place back on the frame
    }
}

// fly: the player's speed up (units a frame) for the game's next step, which then adds no fall.
void PlayerLift(float up) {
    if (mode == GAME_MODE_EDIT && EdExchangeInfo.player != nullptr) {
        EdExchangeInfo.player->GetVelocity()->y = up;
    } else if (mode == GAME_MODE_DUNGEON) {
        velo__2[1] = up;
    }
}

// fly's floating pose: as if he had just come off the ground without meaning to. Arms out for balance, elbows loose,
// legs dangling with the knees bent and toes down, the head looking down at the ground he left, each part drifting at
// its own pace; carried along, his legs trail; rising, his arms go up. Degrees about the joint's own axes (Toan's
// skeleton, the same in towns and dungeons): legs and spine z swings forward, arms y raises them sideways.
struct PoseJoint {
    const char *name;
    float       base[3];  // held
    float       sway[3];  // drifting about it
    float       rate;     // drift speed
    float       phase;
    float       trail[3]; // carried along at full speed
    float       rise[3];  // rising (sinking: the other way)
};

PoseJoint kPose[] = {
    {"jnt2_1", {0, 0, 8}, {0, 3, 3}, 0.019f, 0.0f, {0, 0, 4}, {0, 0, -4}},          // spine: a little hunched
    {"jnt11_1", {0, 0, 5}, {0, 4, 2}, 0.023f, 1.0f, {0, 0, 0}, {0, 0, 4}},          // neck
    {"jnt12_1", {0, 0, 6}, {2, 14, 3}, 0.011f, 2.0f, {0, 0, -4}, {0, 0, 4}},      // head: a slight look down, glancing about (more than ~10 reads as a broken neck)
    {"jnt9_1", {0, -48, 0}, {0, 12, 10}, 0.031f, 0.5f, {0, 10, 0}, {0, -18, 0}},    // left upper arm: out for balance
    {"jnt17_1", {0, 52, 0}, {0, 12, 10}, 0.027f, 2.5f, {0, -10, 0}, {0, 18, 0}},    // right upper arm
    {"jnt9_2", {0, 0, -28}, {0, 0, 12}, 0.037f, 1.7f, {0, 0, 0}, {0, 0, -8}},       // left elbow: loose
    {"jnt17_2", {0, 0, 24}, {0, 0, 12}, 0.033f, 4.1f, {0, 0, 0}, {0, 0, 8}},        // right elbow
    {"jnt10_1", {0, 0, 0}, {10, 0, 12}, 0.043f, 0.3f, {0, 0, 0}, {0, 0, 0}},        // left hand
    {"jnt18_1", {0, 0, 0}, {10, 0, 12}, 0.041f, 3.3f, {0, 0, 0}, {0, 0, 0}},        // right hand
    {"jnt22_1", {0, -5, 14}, {0, 3, 9}, 0.017f, 0.0f, {0, 0, -26}, {0, 0, -6}},     // right thigh: dangling
    {"jnt5_1", {0, 5, 4}, {0, 3, 9}, 0.015f, 3.1f, {0, 0, -22}, {0, 0, -6}},        // left thigh
    {"jnt22_2", {0, 0, -32}, {0, 0, 8}, 0.021f, 0.8f, {0, 0, -18}, {0, 0, 10}},     // right knee: bent
    {"jnt5_2", {0, 0, -20}, {0, 0, 8}, 0.019f, 3.9f, {0, 0, -18}, {0, 0, 10}},      // left knee
    {"jnt23_1", {0, 0, 32}, {0, 0, 6}, 0.025f, 1.2f, {0, 0, 10}, {0, 0, 0}},        // right ankle: toes down
    {"jnt6_1", {0, 0, 28}, {0, 0, 6}, 0.023f, 4.4f, {0, 0, 10}, {0, 0, 0}},         // left ankle
};

struct PosedJoint {
    CFrame *frame = nullptr;
    float   game[4][4] = {}; // the game's pose of it, as its motion left it
    float   ours[4][4] = {}; // ours, as put on it

    void Of(CFrame *now) { // another bone: nothing of the last one's pose is kept
        if (now != frame) {
            *this = {};
            frame = now;
        }
    }
};
PosedJoint g_posed[std::size(kPose)];

// fly for Toan: the clips keyed in Blender (dev_fly_clips.hpp), a Viltrumite's hover, flight and rise.
using Quat4 = std::array<float, 4>;

Quat4 RowsQuat(const float m[3][3]) { // rows: unit axes
    const float trace = m[0][0] + m[1][1] + m[2][2];
    if (trace > 0.0f) {
        const float s = std::sqrt(trace + 1.0f) * 2.0f;
        return {(m[1][2] - m[2][1]) / s, (m[2][0] - m[0][2]) / s, (m[0][1] - m[1][0]) / s, 0.25f * s};
    }
    if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        const float s = std::sqrt(1.0f + m[0][0] - m[1][1] - m[2][2]) * 2.0f;
        return {0.25f * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[1][2] - m[2][1]) / s};
    }
    if (m[1][1] > m[2][2]) {
        const float s = std::sqrt(1.0f + m[1][1] - m[0][0] - m[2][2]) * 2.0f;
        return {(m[0][1] + m[1][0]) / s, 0.25f * s, (m[1][2] + m[2][1]) / s, (m[2][0] - m[0][2]) / s};
    }
    const float s = std::sqrt(1.0f + m[2][2] - m[0][0] - m[1][1]) * 2.0f;
    return {(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25f * s, (m[0][1] - m[1][0]) / s};
}

void QuatRows(const Quat4 &q, float m[3][3]) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float r[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},
                           {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
                           {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)}};
    std::memcpy(m, r, sizeof(r));
}

Quat4 Nlerp(const Quat4 &a, const Quat4 &b, float k) {
    const float sign = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0.0f ? -1.0f : 1.0f;
    Quat4       q{};
    float       length = 0.0f;
    for (int i = 0; i < 4; i++) {
        q[i] = a[i] * (1.0f - k) + sign * b[i] * k;
        length += q[i] * q[i];
    }
    length = std::sqrt(std::max(length, 1e-12f));
    for (float &v : q) {
        v /= length;
    }
    return q;
}

PosedJoint g_clip_posed[64];
PosedJoint g_rotor_posed;

const dev_fly::Hero *FlyHeroOf(CFrame *body) {
    for (const auto &hero : dev_fly::kHeroes) {
        char probe[32] = {};
        std::snprintf(probe, sizeof(probe), "%s", hero.probe);
        if (body->SearchFrame(probe) != nullptr) {
            return &hero;
        }
    }
    return nullptr;
}

// Osmond's rotor spins about its mast (its own y), over whatever the motion gave it.
void SpinRotor(CFrame *body, const char *rotor) {
    char name[32] = {};
    std::snprintf(name, sizeof(name), "%s", rotor);
    PosedJoint &posed = g_rotor_posed;
    posed.Of(body->SearchFrame(name));
    if (posed.frame == nullptr) {
        return;
    }
    if (std::memcmp(posed.frame->local, posed.ours, sizeof(posed.ours)) == 0) {
        std::memcpy(posed.frame->local, posed.game, sizeof(posed.game));
    }
    std::memcpy(posed.game, posed.frame->local, sizeof(posed.game));
    V.rotor_turn = std::remainder(V.rotor_turn + 0.5f * V.pose_weight, 2.0f * std::numbers::pi_v<float>);
    const float c = std::cos(V.rotor_turn), s = std::sin(V.rotor_turn);
    const float r[3][3] = {{c, 0.0f, -s}, {0.0f, 1.0f, 0.0f}, {s, 0.0f, c}};
    for (int k = 0; k < 3; k++) {
        for (int i = 0; i < 3; i++) {
            posed.frame->local[k][i] = r[k][0] * posed.game[0][i] + r[k][1] * posed.game[1][i] + r[k][2] * posed.game[2][i];
        }
    }
    posed.frame->world_valid = false;
    std::memcpy(posed.ours, posed.frame->local, sizeof(posed.ours));
}

// The clips over his joints, each its weight of the way from what the joint had: the hover as he comes off the ground,
// the flight over it as he is carried along, the rise (fist up) over that going up. False: not one of the heroes.
bool PoseClips(CFrame *body, float time) {
    const dev_fly::Hero *hero = FlyHeroOf(body);
    if (hero == nullptr) {
        V.plane = 0.0f;
        return false;
    }
    const float w = V.pose_weight;
    const float carried = V.drift * V.drift * (3.0f - 2.0f * V.drift); // flat out only once really moving
    V.plane = hero->rotor != nullptr ? w * carried : 0.0f;
    if (hero->rotor != nullptr) {
        SpinRotor(body, hero->rotor);
    }
    const struct {
        const dev_fly::Clip &clip;
        float                weight;
    } layers[] = {{hero->hover, w}, {hero->fly, w * carried}, {hero->rise, w * (1.0f - carried) * std::max(V.lift, 0.0f)}};
    const float t = time * 0.5f; // clip frames (30 a second) a step (60 a second)
    for (int j = 0; j < std::min(hero->joints, static_cast<int>(std::size(g_clip_posed))); j++) {
        char name[32] = {};
        std::snprintf(name, sizeof(name), "%s", hero->names[j]);
        PosedJoint &posed = g_clip_posed[j];
        posed.Of(body->SearchFrame(name));
        if (posed.frame == nullptr) {
            continue;
        }
        if (std::memcmp(posed.frame->local, posed.ours, sizeof(posed.ours)) == 0) {
            std::memcpy(posed.frame->local, posed.game, sizeof(posed.game)); // not stepped since: the game's again
        }
        std::memcpy(posed.game, posed.frame->local, sizeof(posed.game));
        float scale[3], rows[3][3];
        for (int r = 0; r < 3; r++) {
            scale[r] = std::hypot(posed.game[r][0], posed.game[r][1], posed.game[r][2]);
            for (int c = 0; c < 3; c++) {
                rows[r][c] = posed.game[r][c] / std::max(scale[r], 1e-6f);
            }
        }
        Quat4 q = RowsQuat(rows);
        for (const auto &layer : layers) {
            if (layer.weight <= 0.0f) {
                continue;
            }
            const float  at = std::fmod(t, static_cast<float>(layer.clip.frames));
            const int    a = static_cast<int>(at), b = (a + 1) % layer.clip.frames;
            const float *qa = layer.clip.turn[a * hero->joints + j], *qb = layer.clip.turn[b * hero->joints + j];
            q = Nlerp(q, Nlerp({qa[0], qa[1], qa[2], qa[3]}, {qb[0], qb[1], qb[2], qb[3]}, at - static_cast<float>(a)),
                      std::min(layer.weight, 1.0f));
        }
        QuatRows(q, rows);
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 3; c++) {
                posed.frame->local[r][c] = rows[r][c] * scale[r];
            }
        }
        posed.frame->world_valid = false;
        std::memcpy(posed.ours, posed.frame->local, sizeof(posed.ours));
    }
    return true;
}

// Turns each joint of the pose by its angles, in its own axes, over the game's pose of it. Run inside his motion step
// (DevConsolePoseMotion), after the motion has set the joints and before it bends his skin by them; a joint no motion
// has written since keeps the game's pose saved, so nothing piles up. Toan takes the Blender clips instead.
void PoseJoints(CCharacter *chara, float time) {
    if (chara->frame == nullptr) {
        return;
    }
    V.clips = PoseClips(chara->frame, time);
    if (V.clips) {
        return;
    }
    for (std::size_t j = 0; j < std::size(kPose); j++) { // looked up at each step: a body loaded anew can stand at the last one's address, its bones elsewhere
        char name[32] = {};
        std::snprintf(name, sizeof(name), "%s", kPose[j].name);
        g_posed[j].Of(chara->frame->SearchFrame(name));
    }
    const float w = V.pose_weight;
    for (std::size_t j = 0; j < std::size(kPose); j++) {
        PosedJoint &posed = g_posed[j];
        if (posed.frame == nullptr) {
            continue;
        }
        if (std::memcmp(posed.frame->local, posed.ours, sizeof(posed.ours)) == 0) {
            std::memcpy(posed.frame->local, posed.game, sizeof(posed.game)); // not stepped since: the game's again
        }
        std::memcpy(posed.game, posed.frame->local, sizeof(posed.game));
        const PoseJoint &p = kPose[j];
        float            angle[3];
        for (int a = 0; a < 3; a++) {
            const float t = time * p.rate * (1.0f + 0.37f * static_cast<float>(a)) + p.phase + 1.3f * static_cast<float>(a);
            const float wander = 0.7f * std::sin(t) + 0.3f * std::sin(2.3f * t + 0.5f); // uneven, never quite repeating
            angle[a] = (p.base[a] + p.sway[a] * wander + p.trail[a] * V.drift + p.rise[a] * V.lift) * w / kDegrees;
        }
        // R = Rz Ry Rx; its rows are where the joint's own axes go, the new local axes are those of the game's pose
        const float cx = std::cos(angle[0]), sx = std::sin(angle[0]);
        const float cy = std::cos(angle[1]), sy = std::sin(angle[1]);
        const float cz = std::cos(angle[2]), sz = std::sin(angle[2]);
        const float r[3][3] = {{cy * cz, cy * sz, -sy},
                               {sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy},
                               {cx * sy * cz + sx * sz, cx * sy * sz - sx * cz, cx * cy}};
        for (int k = 0; k < 3; k++) {
            for (int c = 0; c < 3; c++) {
                posed.frame->local[k][c] = r[k][0] * posed.game[0][c] + r[k][1] * posed.game[1][c] + r[k][2] * posed.game[2][c];
            }
        }
        posed.frame->world_valid = false;
        std::memcpy(posed.ours, posed.frame->local, sizeof(posed.ours));
    }
}

// fly's hover, as drawn: the player floats a little over where the game has him, bobs, wobbles and takes the floating
// pose. Put on right after his motion steps (DevConsoleFlyPose: before his cloth steps, so the poncho goes with him)
// and taken off by UnHover before the next step, so the game never moves or lands him from it. on = false stands him up again; hold: the world stands still, so does he.
void Hover(bool on, float rise_now, bool hold = false) {
    CCharacter *chara = mode == GAME_MODE_EDIT ? EdExchangeInfo.player : mode == GAME_MODE_DUNGEON ? &CharaMain : nullptr;
    if (chara == nullptr) {
        return;
    }
    if (hold) { // his joints keep the pose: no motion steps while the world stands still
        if (V.hover_time > 0) {
            chara->SetPosition(V.hover_shown);
            chara->SetRotation(V.hover_turn);
        }
        return;
    }
    sceVu0FVECTOR pos{}, rot{};
    chara->GetPosition(pos);
    chara->GetRotation(rot);
    float offset[3] = {};
    float tilt[3] = {};
    if (on) {
        float moved = std::hypot(pos[0] - V.hover_last[0], pos[2] - V.hover_last[2]);
        float turn = std::remainder(rot[1] - V.hover_last[3], 2.0f * std::numbers::pi_v<float>);
        if (V.hover_time == 0) {
            moved = turn = 0.0f;
        }
        V.drift += (std::clamp(moved / 1.6f, 0.0f, 1.0f) - V.drift) * 0.06f; // 1.6: a town run a frame
        V.lift += (rise_now - V.lift) * 0.05f;
        V.lean = 0.12f * V.drift;  // carried along, not flying: he hardly leans into it
        V.bank += (std::clamp(turn * 4.0f, -0.25f, 0.25f) - V.bank) * 0.06f;
        V.pose_weight = std::min(1.0f, V.pose_weight + 0.04f); // he comes off the ground into it over half a second
        V.hover_time++;
        const float t = static_cast<float>(V.hover_time);
        // never quite steady: a slow, uneven wobble and turn, and a bob that doesn't repeat (Toan's clips: he means it, far less)
        const float shaky = V.pose_weight * (V.clips ? 0.3f : 1.0f);
        tilt[0] = V.lean + shaky * (0.07f * std::sin(t * 0.021f) + 0.03f * std::sin(t * 0.057f + 1.0f));
        tilt[1] = shaky * (0.10f * std::sin(t * 0.009f + 2.0f) + 0.04f * std::sin(t * 0.031f));
        tilt[2] = V.bank + shaky * (0.08f * std::sin(t * 0.017f + 0.7f) + 0.03f * std::sin(t * 0.049f + 2.2f));
        constexpr float kMiddle = 8.0f; // he tips about his middle, not his feet
        offset[0] = -std::sin(rot[1]) * kMiddle * std::sin(tilt[0]);
        offset[1] = V.pose_weight * 5.0f + shaky * (1.5f * std::sin(t * 0.06f) + 0.6f * std::sin(t * 0.137f + 1.0f)) +
                    kMiddle * (1.0f - std::cos(tilt[0]));
        offset[2] = -std::cos(rot[1]) * kMiddle * std::sin(tilt[0]);
    } else {
        V.lean = V.bank = V.drift = V.lift = V.pose_weight = 0.0f;
        V.hover_time = 0;
    }
    std::copy_n(pos, 3, V.hover_last);
    V.hover_last[3] = rot[1];
    for (int i = 0; i < 3; i++) {
        V.hover_shown[i] = pos[i] + offset[i];
    }
    V.hover_turn[0] = tilt[0];
    V.hover_turn[1] = rot[1] + tilt[1];
    V.hover_turn[2] = tilt[2];
    chara->SetPosition(V.hover_shown);
    chara->SetRotation(V.hover_turn);
}

// At the start of a frame: the player back where the game had him, if he still stands where the hover drew him
// (a warp, an event or another map put him elsewhere: then that stands).
void UnHover() {
    float at[3];
    if (V.hover_time == 0 || !PlayerAt(at)) {
        return;
    }
    for (int i = 0; i < 3; i++) {
        if (std::abs(at[i] - V.hover_shown[i]) > 0.001f) {
            return;
        }
    }
    // where and which way the game had him (the hover's turn is drawn only); not PlayerPut: fly's lift stays
    if (mode == GAME_MODE_EDIT) {
        EdExchangeInfo.player->SetPosition(V.hover_last);
        EdExchangeInfo.player->SetRotation(0.0f, V.hover_last[3], 0.0f);
    } else {
        CharaFrame->SetPosition(V.hover_last[0], V.hover_last[1], V.hover_last[2]);
        CharaFrame->SetRotation(0.0f, V.hover_last[3], 0.0f);
        CharaMain.SetPosition(V.hover_last);
        CharaMain.SetRotation(0.0f, V.hover_last[3], 0.0f);
    }
}

// Where the orbit circles: the player's chest, or what the game's camera looks at.
void OrbitCentre(CCamera *game, float at[3]) {
    if (PlayerAt(at)) {
        at[1] += 12.0f;
        return;
    }
    sceVu0FVECTOR ref{};
    game->GetRef(ref);
    std::copy_n(ref, 3, at);
}

// hud: the dungeon's panel, mini map and monster names and the town's clock, hidden (the developers' own switches).
void ShowHud(bool shown) {
    if (shown == !V.hud_hidden) {
        return;
    }
    if (shown) {
        DebugStatus[10] = V.hud_saved[0];
        MonstorNameOff = V.hud_saved[1];
        draw_clock = V.hud_saved[2];
    } else {
        V.hud_saved[0] = DebugStatus[10];
        V.hud_saved[1] = MonstorNameOff;
        V.hud_saved[2] = draw_clock;
    }
    V.hud_hidden = !shown;
}

// fly, Osmond as a plane: the camera rides behind his rotor and looks the way it points, eased in from the game's as
// he gets going (V.plane). nullptr: not him.
CCamera *PlaneCamera(CCamera *game) {
    CCharacter *chara = mode == GAME_MODE_EDIT ? EdExchangeInfo.player : mode == GAME_MODE_DUNGEON ? &CharaMain : nullptr;
    if (chara == nullptr || chara->frame == nullptr) {
        return nullptr;
    }
    const dev_fly::Hero *hero = FlyHeroOf(chara->frame);
    if (hero == nullptr || hero->rotor == nullptr) {
        return nullptr;
    }
    char name[32] = {};
    std::snprintf(name, sizeof(name), "%s", hero->rotor);
    CFrame *rotor = chara->frame->SearchFrame(name);
    char    pack_name[32] = "backpack"; // the rotor's mast stands on it
    CFrame *pack = chara->frame->SearchFrame(pack_name);
    if (rotor == nullptr || pack == nullptr) {
        return nullptr;
    }
    float world[4][4], base[4][4];
    rotor->GetLWMatrix(world);
    pack->GetLWMatrix(base);
    float mast[3]; // where the rotor points: from the pack up its mast to the hub; its rise kept small (the mast
    for (int i = 0; i < 3; i++) { // leans back on the pack: flat out it still points ~25 degrees up)
        mast[i] = (world[3][i] - base[3][i]) * (i == 1 ? 0.25f : 1.0f);
    }
    const float length = std::hypot(mast[0], mast[1], mast[2]);
    if (length < 1e-6f) {
        return nullptr;
    }
    float norm = 0.0f;
    for (int i = 0; i < 3; i++) {
        const float want = mast[i] / length;
        V.prop_dir[i] = V.prop_seen ? V.prop_dir[i] + (want - V.prop_dir[i]) * 0.12f : want;
        norm += V.prop_dir[i] * V.prop_dir[i];
    }
    norm = std::sqrt(norm);
    V.prop_seen = true;
    const float   k = V.plane * V.plane * (3.0f - 2.0f * V.plane);
    sceVu0FVECTOR from_eye{}, from_ref{};
    game->GetPos(from_eye);
    game->GetRef(from_ref);
    sceVu0FVECTOR eye{0.0f, 0.0f, 0.0f, 1.0f}, ref{0.0f, 0.0f, 0.0f, 1.0f};
    for (int i = 0; i < 3; i++) {
        const float d = V.prop_dir[i] / norm;
        const float chase_eye = world[3][i] - d * 60.0f + (i == 1 ? 18.0f : 0.0f);
        const float chase_ref = world[3][i] + d * 80.0f;
        eye[i] = from_eye[i] + (chase_eye - from_eye[i]) * k;
        ref[i] = from_ref[i] + (chase_ref - from_ref[i]) * k;
    }
    CCameraFollow &camera = ConsoleCamera();
    camera.SetPos(eye);
    camera.SetRef(ref);
    camera.SetRoll(0.0f);
    camera.Step(-1);
    return &camera;
}

// Once a frame, at the mode's draw: noclip puts the player, and the camera on moves from the keys and mouse.
CCamera *ShownCamera(CCamera *game, bool play) {
    V.play = play;
    if (V.hud_hidden) {
        draw_clock = 0; // the town's EdSetFlag sets it again from the config every frame, after DevConsoleStep
    }
    CCameraFollow &camera = ConsoleCamera();
    const int      place = MapKey();
    if (place != V.place || (C.frames - V.stepped > 2 && !V.pinned)) { // another map or room (loading draws nothing)
        V.place = place;
        V.start_camera = V.start_body = true;
        V.pinned = false;
        V.hover_time = 0;
    }
    if (V.stepped == C.frames) {
        return V.camera != 0 || V.plane_shown ? &camera : game;
    }
    V.stepped = C.frames;
    ApplyProjection();
    const bool  keys = !C.open; // while typing, the keys are the console's
    // the controller drives the camera on (the keyboard's bindings left out: those are the keys here); left stick
    // moves, right stick looks, R2 / L2 up and down, L1 / R1 field of view, d-pad left / right roll, R3 resets
    const InputPadState no_pad;
    const InputPadState &pad = keys && V.camera != 0 ? InputGetDevicePad(0) : no_pad;
    const auto  button = [&](int bit) { return (pad.buttons & bit) != 0 ? 1.0f : 0.0f; };
    const float fast = (KeyDown("Left_Shift") > 0.0f ? 4.0f : 1.0f) *
                       (KeyDown("Left_Ctrl") + KeyDown("Right_Ctrl") > 0.0f ? 0.25f : 1.0f) * (V.pad_fast ? 4.0f : 1.0f);
    const float ahead = keys ? std::clamp(KeyDown("W") - KeyDown("S") - Stick(pad.left_y), -1.0f, 1.0f) : 0.0f;
    const float side = keys ? std::clamp(KeyDown("D") - KeyDown("A") + Stick(pad.left_x), -1.0f, 1.0f) : 0.0f;
    const float rise = keys ? std::clamp(KeyDown("Space") - KeyDown("C") + button(kInputR2) - button(kInputL2), -1.0f, 1.0f) : 0.0f;
    const float look_x = Stick(pad.right_x);
    const float look_y = Stick(pad.right_y);
    if (pad.buttons != 0 || Stick(pad.left_x) != 0.0f || Stick(pad.left_y) != 0.0f || look_x != 0.0f || look_y != 0.0f) {
        V.pad_used = true;
    }

    // noclip: the player goes where the keys say, along the camera, through anything; the camera on takes the keys
    if (V.noclip && play) {
        if (V.start_body && PlayerAt(V.body)) {
            V.start_body = false;
        }
        if (!V.start_body) {
            if (V.camera == 0) {
                sceVu0FVECTOR dir{};
                game->GetDir(dir);
                const float yaw = std::atan2(dir[0], dir[2]);
                const float step = 1.5f * fast;
                V.body[0] += (std::sin(yaw) * ahead - std::cos(yaw) * side) * step; // the game's x is mirrored
                V.body[1] += rise * step;
                V.body[2] += (std::cos(yaw) * ahead + std::sin(yaw) * side) * step;
            }
            PlayerPut(V.body);
        }
    }
    // fly: the game walks the player (walls stop him); his fall is taken away, Space / C lift and lower him
    if (V.fly && play) {
        PlayerLift(V.camera == 0 ? rise * 1.5f * fast : 0.0f);
        if (DevConsoleFrozen()) {
            Hover(true, 0.0f, true); // no step put him up this frame (DevConsoleFlyPose): he stays as he was
        }
    } else if (V.hover_time > 0) {
        Hover(false, 0.0f);
    }
    V.plane_shown = false;
    if (V.camera == 0) {
        if (V.fly && play && V.hover_time > 0 && V.plane > 0.0f) {
            if (CCamera *plane = PlaneCamera(game); plane != nullptr) {
                V.plane_shown = true;
                return plane;
            }
        }
        V.prop_seen = false;
        return game;
    }

    if (V.start_camera) {
        sceVu0FVECTOR pos{}, dir{};
        game->GetPos(pos);
        game->GetDir(dir);
        std::copy_n(pos, 3, V.eye);
        LookAlong(dir);
        float centre[3];
        OrbitCentre(game, centre);
        const float away = std::hypot(V.eye[0] - centre[0], V.eye[1] - centre[1], V.eye[2] - centre[2]);
        V.distance = std::clamp(away, 10.0f, 1000.0f);
        std::fill_n(V.velocity, 3, 0.0f);
        V.start_camera = false;
    }
    V.pinned = false;
    const InputMenuMouse mouse = InputTakeMenuMouse();
    if (mouse.dx != 0.0f || mouse.dy != 0.0f) {
        V.pad_used = false; // the mouse again: its keys are the ones shown
    }
    if (keys) {
        V.yaw_to -= mouse.dx * 0.004f + look_x * 0.04f; // the game's x is mirrored: +x is screen left looking along +z
        V.pitch_to = std::clamp(V.pitch_to + mouse.dy * 0.004f + look_y * 0.03f, -1.5f, 1.5f);
        // Z / X narrow and widen the view, Q / E roll it, R puts both back
        const float zoom = KeyDown("X") - KeyDown("Z") + button(kInputR1) - button(kInputL1);
        if (zoom != 0.0f) {
            const float from = V.fov > 0.0f ? V.fov : FovOf(GameProjection());
            V.fov = std::clamp(from * std::pow(1.012f, zoom * fast), 5.0f, 150.0f);
        }
        V.roll += (KeyDown("E") - KeyDown("Q") + button(kInputRight) - button(kInputLeft)) * 0.015f * fast;
        if (KeyDown("R") > 0.0f || button(kInputR3) > 0.0f) {
            V.fov = 0.0f;
            V.roll = 0.0f;
        }
    }
    const float ease = V.smooth ? 0.1f : 1.0f;
    float       ref[3];
    if (V.camera == 1) {
        if (keys) {
            V.speed = std::clamp(V.speed * std::pow(1.25f, mouse.wheel), 0.1f, 60.0f);
        }
        V.yaw += (V.yaw_to - V.yaw) * ease;
        V.pitch += (V.pitch_to - V.pitch) * ease;
        const float look[3] = {std::cos(V.pitch) * std::sin(V.yaw), -std::sin(V.pitch), std::cos(V.pitch) * std::cos(V.yaw)};
        const float right[3] = {-std::cos(V.yaw), 0.0f, std::sin(V.yaw)};
        const float step = V.speed * fast;
        for (int i = 0; i < 3; i++) {
            const float want = (look[i] * ahead + right[i] * side + (i == 1 ? rise : 0.0f)) * step;
            V.velocity[i] += (want - V.velocity[i]) * (V.smooth ? 0.06f : 1.0f);
            V.eye[i] += V.velocity[i];
            ref[i] = V.eye[i] + look[i] * 100.0f;
        }
    } else {
        if (keys) {
            V.yaw_to -= side * 0.03f * fast;
            V.pitch_to = std::clamp(V.pitch_to + rise * 0.02f * fast, -1.5f, 1.5f);
            V.distance *= std::pow(0.8f, mouse.wheel) * (1.0f - ahead * 0.02f * fast);
            V.distance = std::clamp(V.distance, 5.0f, 3000.0f);
        }
        V.yaw += (V.yaw_to - V.yaw) * ease;
        V.pitch += (V.pitch_to - V.pitch) * ease;
        const float look[3] = {std::cos(V.pitch) * std::sin(V.yaw), -std::sin(V.pitch), std::cos(V.pitch) * std::cos(V.yaw)};
        OrbitCentre(game, ref);
        for (int i = 0; i < 3; i++) {
            V.eye[i] = ref[i] - look[i] * V.distance;
        }
    }
    sceVu0FVECTOR eye4 = {V.eye[0], V.eye[1], V.eye[2], 1.0f};
    sceVu0FVECTOR ref4 = {ref[0], ref[1], ref[2], 1.0f};
    camera.SetPos(eye4);
    camera.SetRef(ref4);
    camera.SetRoll(V.roll);
    camera.Step(-1); // its angles, for what reads them
    return &camera;
}

std::string_view WorldWord() {
    return V.frozen ? "the world stands still" : "the world goes on";
}

// freecam / orbit [freeze | live | off]: which 1 or 2. Again with nothing after it: off.
void CameraCommand(int which, const std::vector<std::string_view> &args) {
    const std::string_view name = which == 1 ? "freecam" : "orbit";
    const std::string      how = args.size() == 2 ? Lower(args[1]) : std::string();
    if (args.size() > 2 || (args.size() == 2 && how != "freeze" && how != "live" && how != "off")) {
        Print(std::format("{} [freeze | live | off]", name));
        return;
    }
    if (how == "off" || (how.empty() && V.camera == which)) {
        if (V.camera == which) {
            V.camera = 0;
            if (V.frozen_by_camera) {
                V.frozen = V.frozen_by_camera = false;
            }
        }
        Print(std::format("{} off: the game's camera, {}", name, WorldWord()));
        return;
    }
    if (V.camera == 0) {
        V.start_camera = true; // from the game's view; from free to orbit and back the view is kept
    }
    V.camera = which;
    if (how == "freeze") {
        V.frozen_by_camera = !V.frozen || V.frozen_by_camera;
        V.frozen = true;
    } else if (how == "live") {
        V.frozen = V.frozen_by_camera = false;
    }
    Print(which == 1 ? std::format("free camera, {}: mouse looks, WASD flies, Space / C up and down, Shift fast, Ctrl slow, "
                                   "wheel: speed.  Esc: back to the game", WorldWord())
                     : std::format("orbit camera, {}: mouse or A / D turn about the player, Space / C tilt, W / S or wheel: "
                                   "nearer and farther.  Esc: back to the game", WorldWord()));
    Print("Z / X field of view, Q / E roll, R puts them back, H hides the HUD.  More: fov dof smooth campos");
    Print(which == 1 ? "Controller: left stick flies, right stick looks, R2 / L2 up and down, L3 fast, d-pad up / down speed,"
                     : "Controller: left stick turns and comes nearer, right stick turns and tilts, R2 / L2 tilt,");
    Print("  L1 / R1 field of view, d-pad left / right roll, R3 puts them back, Triangle hides the HUD, Select: back");
    C.open = false; // straight to it
}

bool ReadNumbers(const std::vector<std::string_view> &args, std::size_t from, float *out, std::string_view name) {
    for (std::size_t i = from; i < args.size(); i++) {
        if (!ParseFloat(args[i], out[i - from])) {
            Print(std::format("{}: {} is not a number", name, args[i]));
            return false;
        }
    }
    return true;
}

std::string FovText() {
    const float game = FovOf(GameProjection());
    return V.fov > 0.0f ? std::format("fov {:.0f} (the game's {:.0f})", V.fov, game) : std::format("fov {:.0f}, the game's", game);
}

// fov [degrees | 0]: the view's width while freecam / orbit is on.
void Fov(const std::vector<std::string_view> &args) {
    float v = 0.0f;
    if (args.size() == 2 && ReadNumbers(args, 1, &v, "fov")) {
        if (v != 0.0f && (v < 5.0f || v > 150.0f)) {
            Print("fov: 5 to 150 degrees across, or 0 for the game's");
            return;
        }
        V.fov = v;
    } else if (args.size() != 1) {
        Print("fov [degrees across, 5-150; 0: the game's]");
        return;
    }
    Print(FovText() + (V.camera == 0 ? "   (it shows with freecam or orbit on)" : ""));
}

// roll [degrees]: the view turned about its own axis while freecam / orbit is on.
void Roll(const std::vector<std::string_view> &args) {
    float v = 0.0f;
    if (args.size() == 2 && ReadNumbers(args, 1, &v, "roll")) {
        V.roll = v / kDegrees;
    } else if (args.size() != 1) {
        Print("roll [degrees]");
        return;
    }
    Print(std::format("roll {:.0f}", V.roll * kDegrees));
}

std::string DofText() {
    if (V.dof_near == 0.0f) {
        return "depth of field off";
    }
    return V.dof_near < 0.0f ? std::format("depth of field on the player, strength {}", V.dof_strength)
                             : std::format("depth of field: blur beyond {:.0f}, more beyond {:.0f}, strength {}", V.dof_near,
                                           V.dof_far, V.dof_strength);
}

// dof <distance> [far] [strength 1-4] | auto [strength] | off: the game's own depth of field, on our camera.
void Dof(const std::vector<std::string_view> &args) {
    const std::string how = args.size() >= 2 ? Lower(args[1]) : std::string();
    float             v[3] = {0.0f, 0.0f, static_cast<float>(V.dof_strength)};
    if (how == "off" && args.size() == 2) {
        V.dof_near = 0.0f;
    } else if (how == "auto" && args.size() <= 3) {
        if (args.size() == 3 && !ReadNumbers(args, 2, &v[2], "dof")) {
            return;
        }
        V.dof_near = -1.0f;
    } else if (args.size() >= 2 && args.size() <= 4 && ReadNumbers(args, 1, v, "dof") && v[0] > 0.0f) {
        V.dof_near = v[0];
        V.dof_far = args.size() >= 3 && v[1] > v[0] ? v[1] : v[0] * 2.5f;
    } else if (args.size() != 1) {
        Print("dof <distance> [far distance] [strength 1-4]   dof auto [strength]   dof off");
        return;
    }
    V.dof_strength = std::clamp(static_cast<int>(v[2]), 1, 4);
    Print(DofText() + (V.camera == 0 ? "   (it shows with freecam or orbit on)" : ""));
}

// campos: where the camera is, as a command that comes back to it; campos x z height yaw pitch [roll] [fov]: go
// there (x z height as pos and where give them).
void CamPos(const std::vector<std::string_view> &args) {
    if (args.size() == 1) {
        if (V.camera == 0) {
            Print("campos: turn freecam or orbit on first, or give x z height yaw pitch [roll] [fov]");
            return;
        }
        Print(std::format("campos {:.1f} {:.1f} {:.1f} {:.1f} {:.1f} {:.1f} {:.1f}", V.eye[0], V.eye[2], V.eye[1],
                          V.yaw * kDegrees, V.pitch * kDegrees, V.roll * kDegrees, V.fov));
        return;
    }
    float v[7] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, V.roll * kDegrees, V.fov};
    if (args.size() < 6 || args.size() > 8) {
        Print("campos [x z height yaw pitch [roll] [fov]]   (degrees; alone: where the camera is)");
        return;
    }
    if (!ReadNumbers(args, 1, v, "campos")) {
        return;
    }
    V.camera = 1;
    V.eye[0] = v[0];
    V.eye[1] = v[2];
    V.eye[2] = v[1];
    V.yaw = V.yaw_to = v[3] / kDegrees;
    V.pitch = V.pitch_to = std::clamp(v[4] / kDegrees, -1.5f, 1.5f);
    V.roll = v[5] / kDegrees;
    V.fov = v[6] == 0.0f ? 0.0f : std::clamp(v[6], 5.0f, 150.0f);
    std::fill_n(V.velocity, 3, 0.0f);
    V.start_camera = false;
    V.pinned = true;
    V.place = MapKey();
    Print(std::format("free camera at {:.0f} {:.0f}, height {:.0f}, {}", v[0], v[1], v[2], WorldWord()));
    C.open = false;
}

// Esc with the console shut: the game as it was.
// ---------------------------------------------------------------- dungeon, party, weapons, scripts

constexpr std::array<std::string_view, 6> kCharaNames = {"toan", "xiao", "goro", "ruby", "ungaga", "osmond"};

bool InDungeonFloor() {
    if (mode != GAME_MODE_DUNGEON || NowMonstorUnit == nullptr || UserStatus == nullptr) {
        Print("this works on a dungeon floor");
        return false;
    }
    return true;
}

// kill: every monster on the floor falls the game's own way (death script: drops, ABS, kill count).
void Kill() {
    if (!InDungeonFloor()) {
        return;
    }
    CMonstorUnit &unit = *NowMonstorUnit;
    int marked = 0;
    int near = 0;
    for (MONSTOR &monster : unit.monster) {
        if (monster.state == -1 || monster.hp <= 0) {
            continue;
        }
        // poison counting down to 0 takes a tenth of max_hp: from 1 HP that is the game's own kill (CheckDmg -> script 120)
        monster.max_hp = std::max(monster.max_hp, 10);
        monster.hp = 1;
        monster.poison_timer = 1;
        ++marked;
        near += monster.state == 2 ? 1 : 0; // the game steps (and so kills) only monsters out and near the player
    }
    if (marked == 0) {
        Print("no monsters left on this floor");
    } else {
        Print(std::format("{} near you fall now, {} more once they come out near you{}", near, marked - near,
                          C.hold_monsters ? " (ai is off: when it is back on)" : ""));
    }
}

// key: the gate key(s) a monster on this floor carries, given now.
void Key() {
    if (!InDungeonFloor()) {
        return;
    }
    constexpr std::array<int, 9> kGateKeys = {ITEM_DRAN_S_CREST, ITEM_SHINY_STONE, ITEM_RED_BERRY,
                                              ITEM_HOOK,         ITEM_KING_S_SLATE, ITEM_GUN_POWDER,
                                              ITEM_CLOCK_HANDS,  ITEM_POINTY_CHESTNUT, ITEM_BLACK_KNIGHT_CREST};
    CDngStatusData &status = *SaveData->GetDngStatus();
    int given = 0;
    for (MONSTOR &monster : NowMonstorUnit->monster) {
        if (monster.state == -1 || std::ranges::find(kGateKeys, monster.drop_item) == kGateKeys.end()) {
            continue;
        }
        if (status.GetItem(monster.drop_item, 0) < 0) {
            Print("the item pack is full");
            return;
        }
        const Item *item = ItemById(monster.drop_item);
        Print(std::format("gave {}", item != nullptr ? item->name : std::to_string(monster.drop_item)));
        monster.drop_item = -1; // it no longer drops a second one
        ++given;
    }
    if (given == 0) {
        Print("no monster here carries a key (already taken, lying on the floor, or a floor without one)");
    }
}

// stat [who] [hp|water|def <n>]: read or set a party member's max HP, water and defence.
void Stat(const std::vector<std::string_view> &args) {
    CDngStatusData &status = *SaveData->GetDngStatus();
    std::size_t at = 1;
    int who = status.cur_chara;
    bool all = false;
    if (args.size() > at) {
        const std::string name = Squash(args[at]);
        int n = -1;
        if (name == "all") {
            all = true;
            ++at;
        } else if (ParseInt(args[at], n) && n >= 0 && n < 6) {
            who = n;
            ++at;
        } else if (auto it = std::ranges::find_if(kCharaNames, [&](std::string_view c) { return !name.empty() && c.starts_with(name); });
                   it != kCharaNames.end()) {
            who = static_cast<int>(it - kCharaNames.begin());
            ++at;
        }
    }
    auto show = [&](int c) {
        Print(std::format("{} {}: HP {}/{}   water {:.0f}/{:.0f}   defense {}", c, kCharaNames[static_cast<std::size_t>(c)],
                          status.hp[c], status.max_hp[c], status.water_now[c], status.water_max[c], status.defense[c]));
    };
    if (args.size() == at) {
        for (int c = 0; c < 6; ++c) {
            if (all || args.size() == 1 ? c < std::max<int>(status.party_size, 1) : c == who) {
                show(c);
            }
        }
        return;
    }
    int value = 0;
    const std::string what = Lower(args[at]);
    if (args.size() != at + 2 || !ParseInt(args[at + 1], value) || (what != "hp" && what != "water" && what != "def" && what != "defense")) {
        Print("stat [toan..osmond|0-5|all] [hp|water|def <n>]   alone: the party");
        return;
    }
    const int top = what == "hp" ? 999 : what == "water" ? 9999 : 99;
    if (value < 1 || value > top) {
        Print(std::format("{} must be 1 to {}", what, top));
        return;
    }
    for (int c = 0; c < 6; ++c) {
        if (!(all ? c < std::max<int>(status.party_size, 1) : c == who)) {
            continue;
        }
        if (what == "hp") {
            status.max_hp[c] = static_cast<s16>(value);
            status.SetNextLife(c, static_cast<s16>(value), 0.0f);
            status.next_hp[c] = static_cast<s16>(value);
        } else if (what == "water") {
            status.water_max[c] = status.water_now[c] = static_cast<float>(value);
            status.drink_next[c] = static_cast<s16>(value);
            status.drink_step[c] = 0;
        } else {
            status.defense[c] = value;
        }
        show(c);
    }
}

// weapon [fix | level <n> | abs | attack|endurance|speed|magic <n>]: the active character's equipped weapon.
void Weapon(const std::vector<std::string_view> &args) {
    CDngStatusData &status = *SaveData->GetDngStatus();
    const int c = status.cur_chara;
    const int slot = status.equipped_weapon_slot[c];
    WEAPON_HAVE *weapon = slot >= 0 && slot < 11 ? &status.chara_weapons[c][slot] : nullptr;
    if (weapon == nullptr || weapon->item_no <= 0) {
        Print("the active character has no weapon equipped");
        return;
    }
    const std::string what = args.size() > 1 ? Lower(args[1]) : "";
    int value = 0;
    const bool number = args.size() == 3 && ParseInt(args[2], value);
    if (what == "fix" || what == "repair") {
        weapon->durability_f = weapon->durability;
    } else if (what == "abs" || what == "exp") {
        weapon->experience = static_cast<s16>(GetWeaponMaxExp(weapon)); // full: ready to build up or level
    } else if ((what == "level" || what == "lv") && number && value >= 1 && value <= 99) {
        while (weapon->level < value) { // each level the way Power Up Powder gives it
            WEAPON_HAVE up{};
            WeaponLevelUpValueCalc(weapon, &up, 1, 0);
            std::memcpy(weapon, &up, sizeof(WEAPON_HAVE));
            weapon->level++;
            std::memset(weapon->attach, 0, sizeof(weapon->attach));
        }
    } else if (number && value >= 0 && value <= 999 && (what == "attack" || what == "endurance" || what == "speed" || what == "magic")) {
        s16 &field = what == "attack" ? weapon->attack : what == "endurance" ? weapon->endurance : what == "speed" ? weapon->speed : weapon->magic;
        field = static_cast<s16>(value);
    } else if (!what.empty()) {
        Print("weapon [fix | abs | level <1-99> | attack|endurance|speed|magic <0-999>]   alone: what it has");
        return;
    }
    const Item *item = ItemById(weapon->item_no);
    Print(std::format("{}: {} lv {}  attack {}  endurance {}  speed {}  magic {}  durability {:.0f}/{}  ABS {}/{}",
                      kCharaNames[static_cast<std::size_t>(c)], item != nullptr ? item->name : std::to_string(weapon->item_no),
                      weapon->level, weapon->attack, weapon->endurance, weapon->speed, weapon->magic, weapon->durability_f,
                      weapon->durability, weapon->experience, GetWeaponMaxExp(weapon)));
}

// exec <file>: its lines (or ;-joined commands) run as DC_CONSOLE_EXEC does, before anything still queued.
bool ExecFile(const std::string &path, bool quiet) {
    std::ifstream file(path);
    if (!file) {
        if (!quiet) {
            Print(std::format("no file {} (paths start in {})", path, std::filesystem::current_path().string()));
        }
        return false;
    }
    std::string commands;
    for (std::string line; std::getline(file, line);) {
        std::erase(line, '\r');
        if (const std::size_t start = line.find_first_not_of(" \t"); start != std::string::npos && line[start] != '#') {
            commands += line + ";";
        }
    }
    C.exec_rest = commands + C.exec_rest;
    Print(std::format("running {}", path));
    return true;
}

bool KeyName(std::string_view key) {
    const std::string lower = Lower(key);
    return lower != "grave" && lower != "escape" &&
           (InputScancodeFromName(key) >= 0 || (lower.size() == 6 && lower.starts_with("mouse") && lower[5] >= '1' && lower[5] <= '5'));
}

// bind <key> <command...>: the key runs it while the console is shut.  bind alone: the list.  unbind <key>
void Bind(const std::vector<std::string_view> &args, bool unbind) {
    if (args.size() == 1 && !unbind) {
        for (const auto &bind : C.binds) {
            Print(std::format("{} = {}", bind.key, bind.command));
        }
        Print(C.binds.empty() ? "no keys bound: bind <key> <command>, e.g. bind F5 warp norune" : "unbind <key> takes one off");
        return;
    }
    if (args.size() < (unbind ? 2u : 3u) || !KeyName(args[1])) {
        Print(unbind ? "unbind <key>" : "bind <key> <command>  (keys by name: F5, K, Keypad 1, Mouse4 ...; not ` or Esc)");
        return;
    }
    const std::string key = Lower(args[1]);
    std::erase_if(C.binds, [&](const auto &bind) { return Lower(bind.key) == key; });
    if (unbind) {
        Print(std::format("{} unbound", args[1]));
        return;
    }
    std::string command(args[2].data(), args.back().data() + args.back().size() - args[2].data());
    C.binds.push_back({std::string(args[1]), command, InputBindSourceHeld(args[1])});
    Print(std::format("{} runs: {}", args[1], command));
}

void SaveBinds() {
    std::ofstream file(kBindsFile, std::ios::trunc);
    file << "# Dev Tools console binds (bind / unbind keep this file)\n";
    for (const auto &bind : C.binds) {
        file << bind.key << '\t' << bind.command << '\n';
    }
}

// dev_binds.txt and dev_history.txt, as the last run left them.
void ReadFiles() {
    std::ifstream binds(kBindsFile);
    for (std::string line; std::getline(binds, line);) {
        std::erase(line, '\r');
        const std::size_t tab = line.find('\t');
        if (!line.starts_with("#") && tab != std::string::npos && tab > 0 && KeyName(line.substr(0, tab))) {
            C.binds.push_back({line.substr(0, tab), line.substr(tab + 1), InputBindSourceHeld(line.substr(0, tab))});
        }
    }
    std::ifstream history(kHistoryFile);
    for (std::string line; std::getline(history, line);) {
        std::erase(line, '\r');
        if (!Words(line).empty()) {
            C.history.push_back(line);
        }
    }
    if (C.history.size() > kHistory) {
        C.history.erase(C.history.begin(), C.history.end() - static_cast<std::ptrdiff_t>(kHistory));
    }
    C.history_at = C.history.size();
}

void SaveHistory() {
    std::ofstream file(kHistoryFile, std::ios::trunc);
    for (const std::string &line : C.history) {
        file << line << '\n';
    }
}

// ---- the other mods' switches and the game's own spawn

// KZ_WEATHER / KZ_SEASON: the Weather and Seasons mods read them each frame; empty is "not held".
void SetSwitch(const char *name, const std::string &value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

std::string SwitchNow(const char *name) {
    const char *value = std::getenv(name);
    return value != nullptr && *value != '\0' ? value : "";
}

void WeatherCommand(const std::vector<std::string_view> &args) {
    constexpr std::array<std::string_view, 10> kinds = {"clear", "cloudy", "fog", "drizzle", "rain", "storm", "snow", "blizzard", "sand", "auto"};
    if (args.size() != 2 || std::ranges::find(kinds, Lower(args[1])) == kinds.end()) {
        const std::string now = SwitchNow("KZ_WEATHER");
        Print(std::format("weather [clear|cloudy|fog|drizzle|rain|storm|snow|blizzard|sand|auto]  (now: {}; needs the Weather mod; sand only in Muska Lacka)",
                          now.empty() ? "the forecast's" : "held " + now));
        return;
    }
    const std::string kind = Lower(args[1]);
    SetSwitch("KZ_WEATHER", kind == "auto" ? "" : kind);
    Print(kind == "auto" ? "weather: back to the forecast" : std::format("weather held: {} (weather auto: back to the forecast)", kind));
}

void SeasonCommand(const std::vector<std::string_view> &args) {
    constexpr std::array<std::string_view, 6> names = {"spring", "summer", "autumn", "fall", "winter", "auto"};
    if (args.size() != 2 || std::ranges::find(names, Lower(args[1])) == names.end()) {
        const std::string now = SwitchNow("KZ_SEASON");
        Print(std::format("season [spring|summer|autumn|winter|auto]  (now: {}; needs the Seasons mod)", now.empty() ? "the calendar's" : "held " + now));
        return;
    }
    const std::string name = Lower(args[1]) == "fall" ? "autumn" : Lower(args[1]);
    SetSwitch("KZ_SEASON", name == "auto" ? "" : name);
    Print(name == "auto" ? "season: back to the calendar (day)" : std::format("season held: {}", name));
    Print("town textures change on the next map: warp to this town (or go through a door) to see it");
}

void DayCommand(const std::vector<std::string_view> &args) {
    int day = 0;
    if (args.size() == 2 && ParseInt(args[1], day) && day >= 0 && day <= 99999) {
        SaveData->SetDay(day);
    } else if (args.size() != 1) {
        Print("day [0-99999]: the Adventure Day");
        return;
    }
    Print(std::format("Adventure Day {}", SaveData->GetDay()));
}

std::string MonsterName(const MONSTOR_MODEL &model) {
    // the lock-on cursor's name: line 3000 + name_no of the floor's message file (MonsterNameMake)
    if (const short *codes = DngMes2.buff != nullptr ? FindMessage(DngMes2.buff, 3000 + model.name_no) : nullptr; codes != nullptr) {
        std::string name = text::GameTextDecode(codes);
        std::erase_if(name, [](char c) { return c == '\n' || c == '\r'; });
        if (!Squash(name).empty()) {
            return name;
        }
    }
    return model.model_name[0];
}

// spawn [count] [monster]: the game's own spawn (SetupViewMonstor) of a kind this floor loaded, beside the player.
void Spawn(const std::vector<std::string_view> &args) {
    if (!InDungeonFloor()) {
        return;
    }
    CMonstorUnit &unit = *NowMonstorUnit;
    // an event with its own models (Divine Beast Cave's first-floor tutorial) borrows the monsters' memory
    // (MonstorModelBuffer.used = 0) until BtLoadMonstor reloads them: their scripts are garbage meanwhile
    if (MonstorModelBuffer.used == 0 || BtEventInfo.ext_memory) {
        Print("this floor's monsters aren't loaded right now (an event is using their memory); try again after it");
        return;
    }
    std::vector<int> kinds;
    for (int i = 0; i < unit.model_count && i < 9; ++i) {
        kinds.push_back(i);
    }
    if (args.size() == 2 && Lower(args[1]) == "list") {
        std::string line;
        for (const int i : kinds) {
            line += std::format("{}{} ({})", line.empty() ? "" : ",  ", MonsterName(unit.model[i]), unit.model[i].model_name[0]);
        }
        Print(line.empty() ? "this floor has no monsters loaded" : "this floor's monsters: " + line);
        return;
    }
    std::size_t at = 1;
    int count = 1;
    if (args.size() > at && ParseInt(args[at], count)) {
        ++at;
    }
    if (count < 1 || count > 16) {
        Print("spawn [1-16] [monster]: this floor's monsters beside you (spawn list: which)");
        return;
    }
    if (args.size() > at) {
        const std::string want = Squash(std::string_view(args[at].data(), args.back().data() + args.back().size() - args[at].data()));
        std::erase_if(kinds, [&](int i) {
            return Squash(MonsterName(unit.model[i])).find(want) == std::string::npos && Squash(unit.model[i].model_name[0]) != want;
        });
        if (kinds.empty()) {
            Print("this floor has no such monster (spawn list: which it has)");
            return;
        }
    } else {
        std::erase_if(kinds, [&](int i) { return unit.model[i].kind != MONSTER_KIND_NORMAL; }); // no bosses or mimics unasked
    }
    float here[3];
    if (kinds.empty() || !PlayerAt(here)) {
        Print("nothing to spawn here");
        return;
    }
    int made = 0;
    for (int n = 0; n < count; ++n) {
        const float angle = 6.2831853f * static_cast<float>(n) / static_cast<float>(count) + 0.4f;
        sceVu0FVECTOR at_pos = {here[0] + 70.0f * std::sin(angle), here[1], here[2] + 70.0f * std::cos(angle), 1.0f};
        if (unit.SetupViewMonstor(kinds[static_cast<std::size_t>(n) % kinds.size()], at_pos, -1) == 0) {
            break; // all 16 places taken
        }
        unit.monster[unit.current_monster].palette_alpha = 128.0f; // (an enemy that fell in this place left it faded out)
        unit.monster[unit.current_monster].palette_alpha_step = 0.0f;
        ++made;
    }
    Print(made == 0 ? std::string("the floor already has 16 monsters (kill some first)")
                    : std::format("{} {} beside you{}", made, made == 1 ? "monster" : "monsters", made < count ? " (the floor is full: 16 at most)" : ""));
}

// speed n > 1: the game's clock (every mode's step, cutscenes and the console camera too) runs n times its rate.
void SetSpeed(int n) {
    if (n > 1 && V.fast <= 1) {
        V.base_rate = ClockTickRate();
    }
    if (n > 1 || V.fast > 1) {
        ClockSetTickRate(V.base_rate * std::max(n, 1));
    }
    V.fast = std::max(n, 1);
}

void AllOff() {
    V.camera = 0;
    V.frozen = V.frozen_by_camera = V.noclip = V.fly = false;
    V.slowmo = 1;
    SetSpeed(1);
    ShowHud(true);
}

void Execute(std::string_view line, bool in_play) {
    const std::vector<std::string_view> args = Words(line);
    if (args.empty()) {
        return;
    }
    const std::string command = Lower(args[0]);
    if (command == "help" || command == "?") {
        Help(args);
    } else if (command == "clear") {
        C.log.clear();
    } else if (command == "close" || command == "exit") {
        C.open = false;
    } else if (command == "where") {
        Where();
    } else if (command == "items") {
        ListItems(args);
    } else if (command == "pos" || command == "tp") {
        Pos(args);
    } else if (command == "camera" || command == "cam") {
        Camera(args);
    } else if (command == "fov") {
        Fov(args);
    } else if (command == "roll") {
        Roll(args);
    } else if (command == "dof") {
        Dof(args);
    } else if (command == "smooth") {
        V.smooth = !V.smooth;
        Print(V.smooth ? "smooth: the camera eases in and out (for recording)" : "smooth off");
    } else if (command == "hud") {
        ShowHud(V.hud_hidden);
        Print(V.hud_hidden ? "HUD hidden (hud again or Esc with the console shut: back)" : "HUD shown");
    } else if (command == "campos") {
        CamPos(args);
    } else if (command == "exec") {
        if (args.size() < 2) {
            Print(std::format("exec <file>: runs its commands, one a line (# comments, wait N); paths start in {}",
                              std::filesystem::current_path().string()));
        } else {
            ExecFile(std::string(args[1].data(), args.back().data() + args.back().size() - args[1].data()), false);
        }
    } else if (command == "echo") {
        Print(args.size() > 1 ? std::string_view(args[1].data(), args.back().data() + args.back().size() - args[1].data()) : "");
    } else if (command == "bind" || command == "binds") {
        Bind(args, false);
        SaveBinds();
    } else if (command == "unbind") {
        Bind(args, true);
        SaveBinds();
    } else if (command == "weather") {
        WeatherCommand(args);
    } else if (command == "season") {
        SeasonCommand(args);
    } else if ((command == "freecam" || command == "flycam" || command == "orbit" || command == "freeze" || command == "pause" ||
                command == "slowmo" || command == "slow" || command == "photo" || command == "speed") && !in_play && !InScene()) {
        Print("start or load a game first: the cameras work in a town, a dungeon or the opening");
    } else if (command == "freecam" || command == "flycam") {
        CameraCommand(1, args);
    } else if (command == "orbit") {
        CameraCommand(2, args);
    } else if (command == "freeze" || command == "pause") {
        V.frozen = !V.frozen;
        V.frozen_by_camera = false;
        Print(V.frozen ? "frozen: the town, dungeon or scene stands still (freeze again, or Esc with the console shut, to go on)"
                       : "unfrozen: the world goes on");
    } else if (command == "speed") {
        int n = V.fast > 1 ? V.fast : V.slowmo > 1 ? -V.slowmo : 1;
        if (args.size() > 2 || (args.size() == 2 && (!ParseInt(args[1], n) || n < -10 || n > 10))) {
            Print("speed <n>: 2 to 10 runs the game n times as fast, -2 to -10 n times slower, 1 (or 0, -1): normal");
        } else {
            n = n >= -1 && n <= 1 ? 1 : n;
            SetSpeed(n);
            V.slowmo = n < -1 ? -n : 1;
            Print(n > 1    ? std::format("speed {}: the game runs {} times as fast (speed 1 or Esc: normal)", n, n)
                  : n < -1 ? std::format("speed {}: the game runs {} times slower (speed 1 or Esc: normal)", n, -n)
                           : std::string("speed 1: normal speed"));
        }
    } else if (command == "slowmo" || command == "slow") {
        int n = 1;
        if (args.size() == 2 && !ParseInt(args[1], n)) {
            n = 0;
        }
        if (args.size() > 2 || n < 1 || n > 10) {
            Print("slowmo [2-10]: the world runs one frame in that many; slowmo or slowmo 1: off");
        } else {
            V.slowmo = args.size() == 1 && V.slowmo > 1 ? 1 : args.size() == 1 ? 4 : n;
            if (V.slowmo > 1) {
                SetSpeed(1); // not fast and slow at once
            }
            Print(V.slowmo > 1 ? std::format("slow motion: one frame in {}", V.slowmo) : std::string("slow motion off"));
        }
    } else if (command == "photo") {
        if (V.camera == 1 && V.frozen && V.hud_hidden) {
            AllOff();
            Print("photo off: back to the game");
        } else {
            CameraCommand(1, {"freecam", "freeze"});
            ShowHud(false);
            Print("photo: the world frozen, the HUD hidden, the camera free.  photo again or Esc: back");
        }
    } else if (!HaveSave(in_play)) {
        // the rest change the game being played
    } else if (command == "give") {
        Give(args);
    } else if (command == "gold" || command == "gilda" || command == "money") {
        Gold(args);
    } else if (command == "heal") {
        Heal();
        Print("party healed");
    } else if (command == "noclip") {
        V.noclip = !V.noclip;
        V.fly = false;
        V.start_body = true;
        Print(V.noclip ? "noclip: WASD walks you through anything the way the camera looks, Space / C up and down, Shift "
                         "fast.  noclip or Esc: off"
                       : "noclip off: you drop where you are");
        C.open = !V.noclip && C.open; // on: straight to it
    } else if (command == "flypose") {
        // flypose <joint> <x> <y> <z>: that joint's held angles in fly's floating pose (degrees); alone: the pose
        float n[3];
        if (args.size() == 5 && ReadNumbers(args, 2, n, "flypose")) {
            PoseJoint *joint = nullptr;
            for (PoseJoint &p : kPose) {
                joint = args[1] == p.name ? &p : joint;
            }
            if (joint != nullptr) {
                std::copy_n(n, 3, joint->base);
                Print(std::format("flypose {} {:.0f} {:.0f} {:.0f}", joint->name, n[0], n[1], n[2]));
            } else {
                Print(std::format("flypose: no joint {}", args[1]));
            }
        } else if (args.size() == 1) {
            std::string line;
            for (const PoseJoint &p : kPose) {
                line += std::format("{} {:.0f} {:.0f} {:.0f}   ", p.name, p.base[0], p.base[1], p.base[2]);
                if (line.size() > 70) {
                    Print(line);
                    line.clear();
                }
            }
            if (!line.empty()) {
                Print(line);
            }
        } else {
            Print("flypose <joint> <x> <y> <z>: degrees about the joint's axes; flypose alone: the whole pose");
        }
    } else if (command == "fly") {
        V.fly = !V.fly;
        V.noclip = false;
        Print(V.fly ? "fly: you walk as ever but do not fall; Space / C rise and sink, walls and floors still stop you."
                      "  fly or Esc: off"
                    : "fly off: you drop where you are");
        C.open = !V.fly && C.open;
    } else if (command == "day") {
        DayCommand(args);
    } else if (command == "spawn") {
        Spawn(args);
    } else if (command == "kill" || command == "killall") {
        Kill();
    } else if (command == "key") {
        Key();
    } else if (command == "map") {
        if (InDungeonFloor()) {
            BtEquipMap = BtEquipMasuisyou = 1; // as the floor map and the Magical Crystal give them
            Print("map: this floor's map, chests and monsters show (until the next floor)");
        }
    } else if (command == "ai" || command == "monsters") {
        C.hold_monsters = !C.hold_monsters;
        if (!C.hold_monsters) {
            CMonUnitHold = 0;
        }
        Print(C.hold_monsters ? "ai off: monsters stand still (ai again: back)" : "ai on: monsters move again");
    } else if (command == "stat" || command == "stats") {
        Stat(args);
    } else if (command == "weapon" || command == "wep") {
        Weapon(args);
    } else if (command == "regen" || command == "god") {
        C.regen = !C.regen;
        Print(C.regen ? "regen on: HP and water refilled every frame" : "regen off");
    } else if (command == "warp" || command == "goto") {
        Warp(args, in_play);
    } else if (command == "unlock" || command == "reach") {
        Unlock(args);
    } else if (command == "story") {
        Story(args);
    } else if (command == "atla") {
        Atla(args);
    } else if (const ModCommand *added = FindModCommand(command); added != nullptr) {
        added->run(args); // another mod's command (DevConsoleAddCommand)
    } else if (command == "flag") {
        Flag(args, false);
    } else if (command == "intflag") {
        Flag(args, true);
    } else {
        Print(std::format("unknown command \"{}\" - type help", args[0]));
    }
}

// ---------------------------------------------------------------- auto fill

// The commands Tab offers: Execute's, without their second names.
constexpr std::array<std::string_view, 46> kCommands = {
    "help",   "where",  "items",  "give",  "gold",   "heal",   "regen", "warp",   "unlock", "story",
    "atla",   "flag",   "intflag", "pos",  "camera", "freecam", "orbit", "freeze", "noclip", "fly",   "flypose",
    "fov",    "roll",   "dof",    "smooth", "hud",   "campos", "slowmo", "speed", "clear", "close",
    "kill",   "key",    "map",    "ai",    "stat",   "weapon", "exec",  "echo",   "bind",   "unbind",
    "weather", "season", "day",   "spawn", "photo"};

struct Fill {
    std::string              head;    // the input before the word being filled
    std::string              typed;   // that word (an item name: the rest of the line) as typed so far
    std::vector<std::string> choices; // what it can become, each once
};

bool StartsWithNoCase(std::string_view text, std::string_view start) {
    return text.size() >= start.size() &&
           std::ranges::equal(text.substr(0, start.size()), start,
                              [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
}

// What Tab can fill in at the end of the input: the command, the place of warp / unlock, the item of give / items.
Fill Choices(const std::string &input) {
    Fill fill;
    const std::size_t start = input.find_first_not_of(" \t");
    if (start == std::string::npos) {
        return fill;
    }
    std::vector<std::string_view> pool;
    const std::size_t gap = input.find_first_of(" \t", start);
    if (gap == std::string::npos) {
        fill.head = input.substr(0, start);
        fill.typed = input.substr(start);
        pool.assign(kCommands.begin(), kCommands.end());
        for (const ModCommand &added : ModCommands()) {
            pool.push_back(added.name);
        }
    } else {
        const std::string command = Lower(std::string_view(input).substr(start, gap - start));
        const std::size_t arg = std::min(input.find_first_not_of(" \t", gap), input.size());
        fill.head = input.substr(0, arg);
        fill.typed = input.substr(arg);
        if (command == "give" || command == "items") {
            if (fill.typed.empty()) {
                return fill; // every item: too many to offer
            }
            for (const Item &item : Items()) {
                pool.push_back(item.name);
            }
        } else if (command == "help" || command == "?") {
            for (const std::string_view name : kCommands) {
                pool.push_back(name);
            }
            for (const ModCommand &added : ModCommands()) {
                pool.push_back(added.name);
            }
            pool.push_back("keys");
        } else if (command == "weather") {
            for (const std::string_view name : {"clear", "cloudy", "fog", "drizzle", "rain", "storm", "snow", "blizzard", "sand", "auto"}) {
                pool.push_back(name);
            }
        } else if (command == "season") {
            for (const std::string_view name : {"spring", "summer", "autumn", "winter", "auto"}) {
                pool.push_back(name);
            }
        } else if (command == "warp" || command == "goto" || command == "unlock" || command == "reach") {
            if (fill.typed.find_first_of(" \t") != std::string::npos) {
                return fill; // the place is in; unlock's floor follows
            }
            const bool dungeons = command == "unlock" || command == "reach";
            for (const Place &place : kPlaces) {
                if (!dungeons || place.floors > 0) {
                    pool.push_back(place.name);
                }
            }
            for (const ModPlace &place : ModPlaces()) {
                if (!dungeons) {
                    pool.push_back(place.name);
                }
            }
        } else {
            return fill;
        }
    }
    for (const std::string_view name : pool) {
        const bool known = std::ranges::any_of(fill.choices, [&](const std::string &c) { return Lower(c) == Lower(name); });
        if (StartsWithNoCase(name, fill.typed) && !known) {
            fill.choices.emplace_back(name);
        }
    }
    return fill;
}

// How much of the first choice every choice starts with (letter case aside).
std::size_t CommonStart(const Fill &fill) {
    std::size_t common = fill.choices.front().size();
    for (const std::string &choice : fill.choices) {
        std::size_t n = 0;
        while (n < common && n < choice.size() &&
               std::tolower(static_cast<unsigned char>(choice[n])) == std::tolower(static_cast<unsigned char>(fill.choices.front()[n]))) {
            ++n;
        }
        common = n;
    }
    return common;
}

// What Tab would add, shown dimmed after the input.
std::string Ghost(const Fill &fill) {
    if (fill.choices.empty()) {
        return {};
    }
    const std::string &first = fill.choices.front();
    return fill.choices.size() == 1 ? first.substr(fill.typed.size()) + " " : first.substr(fill.typed.size(), CommonStart(fill) - fill.typed.size());
}

// Tab: one choice is filled in whole; several, as far as they agree, and once they no longer do, listed.
void AutoFill() {
    const Fill fill = Choices(C.input);
    if (fill.choices.empty()) {
        return;
    }
    const std::size_t common = CommonStart(fill);
    if (fill.choices.size() == 1) {
        C.input = fill.head + fill.choices.front() + " ";
        C.cursor = C.input.size();
    } else if (common > fill.typed.size()) {
        C.input = fill.head + fill.choices.front().substr(0, common);
        C.cursor = C.input.size();
    } else {
        std::string line;
        for (std::size_t i = 0; i < fill.choices.size() && i < 40; ++i) {
            if (!line.empty() && line.size() + 3 + fill.choices[i].size() > kLineChars) {
                Print(line);
                line.clear();
            }
            line += line.empty() ? fill.choices[i] : "   " + fill.choices[i];
        }
        Print(line);
        if (fill.choices.size() > 40) {
            Print(std::format("... {} more - type more of it", fill.choices.size() - 40));
        }
    }
    if (C.input.size() > kInputChars) {
        C.input.resize(kInputChars);
    }
    C.cursor = std::min(C.cursor, C.input.size());
    C.history_at = C.history.size();
    std::println("console: Tab -> {}", C.input); // for scripted tests
}

void Run(std::string_view line, bool in_play) {
    C.scroll = 0; // back to the newest lines
    Print(std::format("> {}", line));
    Execute(line, in_play);
}

bool Edge(const char *key, bool &was) {
    const bool now = InputBindSourceHeld(key);
    const bool edge = now && !was;
    was = now;
    return edge;
}

// A held key's presses: once at once, then after a third of a second ten a second (as typing repeats).
bool Repeat(const char *key, int &held) {
    if (!InputBindSourceHeld(key)) {
        held = 0;
        return false;
    }
    ++held;
    return held == 1 || (held > 20 && held % 3 == 0);
}

bool CtrlHeld() {
    return InputBindSourceHeld("Left Ctrl") || InputBindSourceHeld("Right Ctrl");
}

void SetInput(std::string text) {
    C.input = std::move(text);
    C.cursor = C.input.size();
}

std::size_t WordLeft(std::size_t at) {
    while (at > 0 && C.input[at - 1] == ' ') {
        --at;
    }
    while (at > 0 && C.input[at - 1] != ' ') {
        --at;
    }
    return at;
}

std::size_t WordRight(std::size_t at) {
    while (at < C.input.size() && C.input[at] == ' ') {
        ++at;
    }
    while (at < C.input.size() && C.input[at] != ' ') {
        ++at;
    }
    return at;
}

void Open() {
    C.open = true;
    C.menu_mouse_before = InputMenuMouseOn();
    InputSetMenuMouse(true); // no walking on WASD, no mouse look, no mouse buttons as pad buttons
    InputSetTextEntry(true);
    InputTakeText();
    if (C.log.empty()) {
        Print("Dev Tools console - type help");
    }
}

void Close() {
    C.open = false;
    C.hold_pad = true;
    SetInput({});
    C.scroll = 0;
    C.history_at = C.history.size();
    InputSetTextEntry(false);
    InputSetMenuMouse(C.menu_mouse_before);
}

// The link, every 30 frames: claude_in.txt's commands go after what is queued; claude_state.txt is rewritten.
void Link() {
    std::error_code error;
    std::filesystem::rename(kLinkIn, kLinkTaken, error); // fails while missing or still being written: next time
    if (!error) {
        std::ifstream file(kLinkTaken);
        for (std::string line; std::getline(file, line);) {
            std::erase(line, '\r');
            if (const std::size_t at = line.find_first_not_of(" \t"); at != std::string::npos && line[at] != '#') {
                C.exec_rest += line + ";";
            }
        }
        file.close();
        std::filesystem::remove(kLinkTaken, error);
    }
    C.quiet = true;
    std::string printed = std::exchange(C.printed, {});
    Where();
    std::swap(printed, C.printed);
    C.quiet = false;
    std::ofstream state(kLinkState, std::ios::trunc);
    state << std::format("frame {}\nconsole {}, camera {}, frozen {}, noclip {}, fly {}, queued {}\n{}\n", C.frames,
                         C.open ? "open" : "shut", V.camera, V.frozen, V.noclip, V.fly, C.exec_rest.empty() ? "none" : C.exec_rest,
                         printed);
}

} // namespace

void DevConsoleStep(bool in_play) {
    ++C.frames;
    UnHover();
    const bool live = in_play || InScene(); // commands may run
    if (live && !C.exec_started) {
        C.exec_started = true;
        if (const char *exec = std::getenv("DC_CONSOLE_EXEC"); exec != nullptr) {
            C.exec_rest = exec;
        }
        if (!C.files_read) {
            C.files_read = true;
            ReadFiles(); // the last run's binds and typed commands
        }
    }
    if (in_play && !C.exec_done) {
        C.exec_done = true;
        ExecFile("dev_autoexec.txt", true); // the player's own binds and setup, every start
    }
    if (C.frames % 30 == 0) {
        Link();
    }
    if (C.exec_wait > 0) {
        --C.exec_wait;
    }
    // "a; b; wait 60; c": c runs 60 frames later; after a warp the rest wait for the new map
    while (live && C.exec_wait == 0 && C.warp < 0 && !C.exec_rest.empty()) {
        const std::size_t end = C.exec_rest.find(';');
        const std::string one = C.exec_rest.substr(0, end);
        C.exec_rest.erase(0, end == std::string::npos ? end : end + 1);
        const std::vector<std::string_view> words = Words(one);
        int frames = 0;
        if (words.size() == 2 && Lower(words[0]) == "wait" && ParseInt(words[1], frames) && frames > 0) {
            Print(std::format("> wait {}", frames));
            C.exec_wait = frames;
        } else if (!words.empty() && Lower(words[0]) == "type") {
            // for scripted tests: the rest, spaces kept, in the open console's input line as if typed
            if (!C.open) {
                Open();
            }
            const std::size_t at = one.find_first_not_of(" \t", one.find_first_of(" \t", one.find_first_not_of(" \t")));
            SetInput(at == std::string::npos ? std::string() : one.substr(at, kInputChars));
            C.history_at = C.history.size();
        } else if (!words.empty()) {
            Run(std::string_view(words.front().data(), words.back().data() + words.back().size() - words.front().data()), in_play);
        }
    }
    if (C.regen && SaveData != nullptr) {
        Heal();
    }
    if (C.hold_monsters && mode == GAME_MODE_DUNGEON) {
        CMonUnitHold = 1;
    }
    for (auto &bind : C.binds) { // read every frame so a key held while the console was open does not fire on closing
        if (Edge(bind.key.c_str(), bind.was) && !C.open && live && C.exec_wait == 0) {
            Run(bind.command, in_play);
        }
    }
    const bool grave = Edge("Grave", C.grave_was);
    const bool escape = Edge("Escape", C.escape_was);
    // the controller's presses with a console camera on: Select is Esc, Triangle H, Square '.', L3 fast, d-pad speed
    const std::uint16_t pad_now = C.open ? 0 : InputGetDevicePad(0).buttons;
    const std::uint16_t pad_pressed = V.camera != 0 ? pad_now & ~V.pad_was : 0;
    V.pad_was = pad_now;
    if (pad_pressed & kInputL3) {
        V.pad_fast = !V.pad_fast;
    }
    if (V.camera == 1 && (pad_pressed & (kInputUp | kInputDown))) {
        V.speed = std::clamp(V.speed * ((pad_pressed & kInputUp) ? 1.25f : 0.8f), 0.1f, 60.0f);
    }
    if (!C.open && (escape || (pad_pressed & kInputSelect)) && (V.camera != 0 || V.frozen || V.noclip || V.fly || V.slowmo > 1 || V.fast > 1 || V.hud_hidden)) {
        AllOff();
        C.hold_pad = true; // this Esc does not reach the game's pause menu
        Print("back to the game: camera, freeze, speed, noclip and fly off, HUD shown");
    }
    // freeze pauses the music where it is and mutes the effects; afterwards both go on from there (as the opening's
    // own pause does)
    audio::Mixer &mixer = audio::DefaultMixer();
    for (int port = 0; port < audio::kPorts; port++) {
        if (V.frozen && !V.sound_held[port]) {
            V.sound_held[port] = true;
            if (port < 2) {
                V.music_paused[port] = mixer.IsPlaying(port);
                if (V.music_paused[port]) {
                    mixer.Stop(port);
                }
            } else {
                V.sound_volume[port] = mixer.Volume(port);
                mixer.SetVolume(port, 0);
            }
        } else if (!V.frozen && V.sound_held[port]) {
            V.sound_held[port] = false;
            if (port >= 2) {
                mixer.SetVolume(port, V.sound_volume[port]);
            } else if (V.music_paused[port]) {
                mixer.Play(port);
            }
        }
    }
    static bool h_was = false, dot_was = false;
    if ((Edge("H", h_was) || (pad_pressed & kInputTriangle)) && !C.open && V.camera != 0) {
        ShowHud(V.hud_hidden);
    }
    if ((Edge(".", dot_was) || (pad_pressed & kInputSquare)) && !C.open && V.frozen) {
        V.step_frame = C.frames; // this frame runs
    }
    if (V.hud_hidden) { // held every frame: a new floor or town sets its own
        DebugStatus[10] = 1;
        MonstorNameOff = 1;
        draw_clock = 0;
    }
    if (!C.open && V.mouse != (V.camera != 0)) {
        V.mouse = V.camera != 0;
        InputSetMenuMouse(V.mouse); // the mouse looks with the camera, not with the game's
    }
    if (C.hold_pad && !InputBindSourceHeld("Grave") && !InputBindSourceHeld("Escape") && !InputBindSourceHeld("Return") &&
        (pad_now & kInputSelect) == 0) { // Select (camera off) lets go first, else the game takes it as pressed
        C.hold_pad = false;
    }
    if (!C.open) {
        if (grave) {
            Open();
        }
        return;
    }
    if (grave || escape) {
        Close();
        return;
    }
    InputSetTextEntry(true); // it lapses after two pad reads without this
    for (const char c : InputTakeText()) {
        if (c == '`' || c == '~') {
            continue; // the toggle key's own repeats
        }
        C.cursor = std::min(C.cursor, C.input.size());
        if (c == '\b') { // Backspace (Ctrl: the word before)
            const std::size_t from = CtrlHeld() ? WordLeft(C.cursor) : C.cursor > 0 ? C.cursor - 1 : 0;
            C.input.erase(from, C.cursor - from);
            C.cursor = from;
        } else if (c == '\x7f') { // Delete (Ctrl: the word after)
            const std::size_t to = CtrlHeld() ? WordRight(C.cursor) : std::min(C.cursor + 1, C.input.size());
            C.input.erase(C.cursor, to - C.cursor);
        } else if (c == '\r') {
            const std::string line = std::exchange(C.input, {});
            C.cursor = 0;
            if (!Words(line).empty()) {
                if (C.history.empty() || C.history.back() != line) {
                    C.history.push_back(line);
                    if (C.history.size() > kHistory) {
                        C.history.erase(C.history.begin());
                    }
                    SaveHistory();
                }
                Run(line, in_play);
            }
            C.history_at = C.history.size();
            if (!C.open || C.warp >= 0) {
                Close();
                return;
            }
        } else if (C.input.size() < kInputChars) {
            C.input.insert(C.cursor++, 1, c);
        }
    }
    if (Edge("Up", C.up_was) && C.history_at > 0) {
        SetInput(C.history[--C.history_at]);
    }
    if (Edge("Down", C.down_was) && C.history_at < C.history.size()) {
        ++C.history_at;
        SetInput(C.history_at < C.history.size() ? C.history[C.history_at] : std::string());
    }
    const bool ctrl = CtrlHeld();
    C.cursor = std::min(C.cursor, C.input.size());
    if (Repeat("Left", C.left_held) && C.cursor > 0) {
        C.cursor = ctrl ? WordLeft(C.cursor) : C.cursor - 1;
    }
    if (Repeat("Right", C.right_held) && C.cursor < C.input.size()) {
        C.cursor = ctrl ? WordRight(C.cursor) : C.cursor + 1;
    }
    const std::size_t older = C.log.size() > kShownLines ? C.log.size() - kShownLines : 0; // the most it scrolls back
    if (Repeat("Home", C.home_held)) {
        ctrl ? void(C.scroll = older) : void(C.cursor = 0); // Ctrl+Home: the log's oldest line
    }
    if (Repeat("End", C.end_held)) {
        ctrl ? void(C.scroll = 0) : void(C.cursor = C.input.size());
    }
    if (Repeat("PageUp", C.pgup_held)) {
        C.scroll = std::min(C.scroll + kShownLines / 2, older);
    }
    if (Repeat("PageDown", C.pgdn_held)) {
        C.scroll = C.scroll > kShownLines / 2 ? C.scroll - kShownLines / 2 : 0;
    }
    if (Edge("Tab", C.tab_was)) {
        AutoFill();
    }
}

void DevConsoleDraw() {
    if (!C.open) {
        if ((V.camera != 0 || V.frozen || V.noclip || V.fly || V.slowmo > 1 || V.fast > 1) && !V.hud_hidden) {
            std::string state = V.frozen       ? V.camera != 0 && V.pad_used ? "FROZEN (Square: one frame)   " : "FROZEN (. one frame)   "
                                : V.slowmo > 1 ? std::format("SLOW 1/{}   ", V.slowmo)
                                : V.fast > 1   ? std::format("SPEED x{}   ", V.fast)
                                               : "";
            std::string keys;
            if (V.camera != 0) {
                state += std::format("{}   {}   speed {:.1f}   roll {:.0f}   {}{}", V.camera == 1 ? "Free camera" : "Orbit",
                                     FovText(), V.speed, V.roll * kDegrees, DofText(), V.smooth ? "   smooth" : "");
                if (!V.play && !V.frozen) {
                    state += "   Enter: next text";
                }
                if (V.pad_used) {
                    keys = V.camera == 1 ? "L stick fly  R stick look  R2/L2 up/down  L3 fast  Up/Down speed  "
                                         : "Sticks turn  L stick distance  R stick / R2 L2 tilt  ";
                    keys += "L1/R1 fov  Left/Right roll  R3 reset  Triangle hide  Select: back";
                } else {
                    keys = V.camera == 1 ? "Mouse look  WASD  Space/C  Shift/Ctrl  wheel speed  "
                                         : "Mouse or A/D turn  Space/C tilt  W/S or wheel distance  ";
                    keys += "Z/X fov  Q/E roll  R reset  H hide";
                }
            } else if (V.noclip) {
                state += "Noclip";
                keys = "WASD move  Space/C up/down  Shift fast";
            } else if (V.fly) {
                state += "Fly";
                keys = "WASD walk  Space/C rise/sink  Shift fast";
            }
            keys += keys.empty() ? "Esc: back to the game" : V.camera != 0 && V.pad_used ? "" : "   Esc: back";
            const int state_y = mode == GAME_MODE_DUNGEON ? 394 : 434; // above the dungeon's weapon panel
            ui::Label(state, ui::ColorWhite, ui::Alignment::Left, true, 0.62f).Draw(14, state_y, 0x90);
            ui::Label(keys, ui::ColorWhite, ui::Alignment::Left, true, 0.62f).Draw(14, 452, 0x90);
        }
        return;
    }
    constexpr int   kX = 8;
    constexpr int   kY = 8;
    constexpr int   kStep = 18;
    constexpr float kScale = 0.62f;
    constexpr int   kPlate = static_cast<int>(kShownLines + 2) * kStep + 26; // height as drawn: log, input, hints
    // DrawDark (HelpBox) draws each 16 of the height asked for as 22, past its 44 of top and bottom.
    ui::TrackerWindow::DrawDark(kX, kY, 624, 44 + (kPlate - 44) * 16 / 22, 0xC0);
    const std::size_t newest = C.log.size() - std::min(C.scroll, C.log.size()); // past the last line drawn
    const std::size_t first = newest > kShownLines ? newest - kShownLines : 0;
    int y = kY + 6;
    for (std::size_t i = first; i < newest; ++i, y += kStep) {
        const bool typed = C.log[i].starts_with("> ");
        ui::Label(C.log[i], typed ? ui::ColorYellow : ui::ColorWhite, ui::Alignment::Left, true, kScale).Draw(kX + 10, y);
    }
    y = kY + 6 + static_cast<int>(kShownLines) * kStep + 4;
    const bool cursor = (C.frames / 30) % 2 == 0;
    ui::Label typed(std::format("> {}", C.input), ui::ColorGold, ui::Alignment::Left, true, kScale);
    const int typed_x = kX + 10 + typed.GetWidth();
    const bool at_end = C.cursor >= C.input.size();
    const int cursor_x = at_end ? typed_x
                                : kX + 10 + ui::Label(std::format("> {}", C.input.substr(0, C.cursor)), ui::ColorGold, ui::Alignment::Left, true, kScale).GetWidth();
    typed.Draw(kX + 10, y);
    const Fill fill = Choices(C.input);
    if (const std::string ghost = at_end ? Ghost(fill) : std::string(); !ghost.empty()) {
        ui::Label dim(ghost, ui::ColorWhite, ui::Alignment::Left, false, kScale);
        dim.SetCustomRgb(150, 150, 150);
        dim.Draw(typed_x, y, 0x60);
    }
    if (cursor) {
        ui::Label("_", ui::ColorGold, ui::Alignment::Left, true, kScale).Draw(cursor_x, y + (at_end ? 0 : 3)); // under the next letter
    }
    if (C.scroll > 0) {
        ui::Label dim(std::format("scrolled back {} lines - PgDn or Ctrl+End: the newest", std::min(C.scroll, C.log.size())), ui::ColorWhite,
                      ui::Alignment::Left, false, kScale);
        dim.SetCustomRgb(150, 150, 150);
        dim.Draw(kX + 10, y + kStep, 0x60);
    } else if (fill.choices.size() > 1) {
        std::string hint = "Tab:";
        for (const std::string &choice : fill.choices) {
            if (hint.size() + 3 + choice.size() > kLineChars) {
                hint += "  ...";
                break;
            }
            hint += "   " + choice;
        }
        ui::Label dim(hint, ui::ColorWhite, ui::Alignment::Left, false, kScale);
        dim.SetCustomRgb(150, 150, 150);
        dim.Draw(kX + 10, y + kStep, 0x60);
    }
}

// noclip and fly leave the pad to the game, which walks and turns the player; only the console camera and freeze hold it.
bool DevConsoleHoldsPad() { return C.open || C.hold_pad || V.camera != 0 || V.frozen; }

void DevConsoleFlyMotion(CCharacter *player) {
    const bool hover = V.fly && (mode != GAME_MODE_DUNGEON || BtEventMode == 0);
    if (hover) {
        if (player->motion_no == 1 || player->motion_no == 2) { // run, walk: he hovers standing up
            player->SetMotion(0, 0);
        }
        V.fly_posed = true;
    } else if (V.fly_posed) {
        V.fly_posed = false;
        if (mode == GAME_MODE_DUNGEON) {
            BtActStatus.main_motion = -1; // the dungeon hands over its walk / run again
        }
    }
}

void DevConsolePoseMotion(CFrame *frame) {
    CCharacter *player = mode == GAME_MODE_EDIT ? EdExchangeInfo.player : mode == GAME_MODE_DUNGEON ? &CharaMain : nullptr;
    if (V.fly && V.hover_time > 0 && player != nullptr && frame != nullptr && frame == player->frame) {
        PoseJoints(player, static_cast<float>(V.hover_time));
    }
}

void DevConsoleFlyPose(CCharacter *player) {
    if (!V.fly || (mode == GAME_MODE_DUNGEON && BtEventMode != 0) || player == nullptr) {
        return;
    }
    const bool keys = !C.open && V.camera == 0;
    Hover(true, keys ? KeyDown("Space") - KeyDown("C") : 0.0f);
}

int DevConsolePadMask() {
    if (C.open || V.camera != 0 || !(V.noclip || V.fly)) {
        return 0;
    }
    // Space / C lift and lower the player, so they press no cross (talk, attack) or select
    return (InputBindSourceHeld("Space") ? PAD_CROSS : 0) | (InputBindSourceHeld("C") ? PAD_SELECT : 0);
}

int DevConsolePadPass(int buttons) {
    if (C.open || C.hold_pad || V.frozen || V.camera == 0 || V.play) {
        return 0;
    }
    // Space flies the camera up and presses cross, so the keyboard's cross is Enter (start's key; start would pause)
    const int pass = InputBindSourceHeld("Space") ? PAD_CIRCLE : PAD_CIRCLE | PAD_CROSS;
    return (buttons & pass) | (InputBindSourceHeld("Return") ? PAD_CROSS : 0);
}

CCamera *DevConsoleCamera(CCamera *game, bool play) { return ShownCamera(game, play); }

bool DevConsoleFrozen() {
    if (V.frozen) {
        return V.step_frame != C.frames;
    }
    return V.slowmo > 1 && C.frames % V.slowmo != 0;
}

bool DevConsoleHidesText() { return V.hud_hidden && V.camera != 0; }

bool DevConsoleDepthOfField() {
    if (V.camera == 0 || V.dof_near == 0.0f) {
        return false;
    }
    float near = V.dof_near;
    float far = V.dof_far;
    if (near < 0.0f) { // on the player: sharp to just past them
        float at[3];
        float away = V.distance;
        if (PlayerAt(at)) {
            away = std::hypot(at[0] - V.eye[0], at[1] + 12.0f - V.eye[1], at[2] - V.eye[2]);
        }
        near = away + 15.0f;
        far = near + 250.0f;
    }
    constexpr std::array<int, 4> kAlpha = {0x20, 0x40, 0x60, 0x80};
    sceVu0FVECTOR                focus = {near, far, 0.0f, 0.0f};
    DepthOfField(focus, 2, kAlpha[static_cast<std::size_t>(std::clamp(V.dof_strength, 1, 4) - 1)], 0);
    return true;
}

int DevConsoleTakeWarp() { return std::exchange(C.warp, -1); }

void DevConsoleWarpTo(int warp) {
    if (warp >= kModWarp) {
        const ModPlace &place = ModPlaces()[warp - kModWarp];
        if (place.go(std::exchange(C.warp_floor, 0))) {
            return;
        }
        std::println("console: {} would not take the party: to Norune instead", place.name);
        warp = 0; // the map is already shut down, so it has to go somewhere
    }
    if (warp >= DUNGEON_MAP_BASE) {
        selectMapNo = warp - DUNGEON_MAP_BASE;
    }
    MapJump(warp, -1);
}

bool DevConsoleAddCommand(std::string_view name, std::string_view usage, DevConsoleCommand run) {
    const std::string key = Lower(name);
    if (key.empty() || key.find_first_of(" \t") != std::string::npos || FindUsage(key) != nullptr ||
        FindModCommand(key) != nullptr) {
        std::println("console: a mod's command \"{}\" was not added: the name is taken or has a space", name);
        return false;
    }
    ModCommands().push_back({key, std::string(usage), std::move(run)});
    return true;
}

bool DevConsoleAddPlace(std::string_view name, int floors, DevConsoleWarp go) {
    const std::string key = Squash(name);
    const bool taken = std::ranges::any_of(kPlaces, [&](const Place &p) { return p.name == key; }) ||
                       std::ranges::any_of(ModPlaces(), [&](const ModPlace &p) { return p.name == key; });
    if (key.empty() || taken) {
        std::println("console: a mod's warp place \"{}\" was not added: the name is taken", name);
        return false;
    }
    ModPlaces().push_back({key, std::max(floors, 0), std::move(go)});
    return true;
}

void DevConsolePrint(std::string_view text) { Print(text); }

std::string DevConsoleRun(std::string_view line) {
    C.printed.clear();
    Run(line, true);
    return std::exchange(C.printed, {});
}

} // namespace dc::game
