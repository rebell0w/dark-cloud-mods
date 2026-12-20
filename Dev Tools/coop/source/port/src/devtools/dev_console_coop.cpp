// Dev Tools mod, co-op build: the ` console in Dark Cloud Co-op. See dev_console_coop.hpp.
//
// What it does here: help, where, players (who is in the game and where), tp / tphere / tpall, tpa / tpahere (an ask the other
// player answers with tpaccept / tpdeny), Tab fills commands and the players' names, Up / Down the earlier lines, exec <file>, bind
// <key> <command> (kept in dev_binds.txt), echo; dev_autoexec.txt runs at the start. Asks run out after a minute. give / heal / gold /
// kill / weather / season / day / god / map (anyone's, nobody apart) and noclip go through the lockstep as commands, so every copy
// changes its world alike on the same tick; none needs debug_mode. freecam / orbit are this copy's drawing alone (the step never reads
// them). Dev Tools 0.20: warp, unlock, story, atla, flag, key, spawn, ai, stat, weapon and pos too, as lockstep words; a copy that plays
// alone (its friends elsewhere, or nobody linked) runs every word on its own world at once. warp leaves as the town menu's world map and
// the floor's Escape do, so the others stay where they are; tp to a friend elsewhere warps there. Left out: freeze, slowmo and speed (every
// copy's clock is one clock) and flypose.

#include "devtools/dev_console_coop.hpp"

#include "coop/game_ns.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "battle_globals.hpp" // NameDefaultSet
#include "battlemenu.hpp"     // SetInteriorOutFlag, GetDefaultWeaponNo
#include "camerafollow.hpp"
#include "coop/coop_actor.hpp" // kMaxPlayers
#include "coop/coop_inventory.hpp" // each player's own bag and purse
#include "coop/coop_members.hpp" // ShownMember
#include "coop/coop_player.hpp"
#include "coop/coop_whereis.hpp"
#include "coop/coop_worlds.hpp"
#include "coop/netplay.hpp"
#include "coop/netplay_cmd.hpp"
#include "coop/player_no.hpp"
#include "dngstatusdata.hpp"
#include "dun/gameloop.hpp" // NowMonstorUnit
#include "editloop.hpp"     // Chara, EdInteriorFlag (pos)
#include "effectmacro.hpp" // DepthOfField
#include "frame.hpp"
#include "gamemode.hpp"
#include "itemdata.hpp"
#include "main.hpp"
#include "menu_dungeon.hpp" // GetAtraTipNowHave
#include "menu_inventory.hpp"
#include "menu_misc.hpp" // EquipDefaultWeapon
#include "mglib.hpp"
#include "monstorunit.hpp"
#include "savedata.hpp"
#include "text/gametext.hpp"
#include "platform/config.hpp"
#include "platform/input.hpp"
#include "ui/framework.hpp"
#include "weaponlevelup.hpp"

namespace devtools {
namespace {

namespace ui = dc::ui;

constexpr std::size_t kLogLines = 200;
constexpr std::size_t kShownLines = 18;
constexpr std::size_t kLineChars = 96;
constexpr std::size_t kInputChars = 120;
constexpr std::size_t kHistory = 50;
constexpr int         kNoticeFrames = 60 * 10;
constexpr int         kAskFrames = 60 * 60; // a teleport ask runs out after a minute
constexpr const char *kBindsFile = "dev_binds.txt";     // the binds, kept between runs (bind / unbind write it)
constexpr const char *kHistoryFile = "dev_history.txt"; // the typed commands, kept between runs

enum Op : std::uint8_t {
    kAskGo = 1,   // tpa: the sender asks to go to player b
    kAskBring = 2, // tpahere: the sender asks player b to come to it
    kAccept = 3,  // the sender says yes to player b's ask of kind c
    kDeny = 4,    // the sender says no to player b's asks
    kGoNow = 5,   // tp: the sender goes to player b (debug_mode)
    kBringNow = 6, // tphere: player b comes to the sender (debug_mode)
    kBringAll = 7, // tpall: every other player comes to the sender (debug_mode)
    // the host's admin commands (debug_mode, everyone together); each copy applies them on the command's tick
    kGive = 8, // b = item, c = player (0: everyone) | count << 8
    kHeal = 9, // every character's life and water full, ailments cured
    kGold = 10, // b = player (0: everyone), c = Gilda
    kKill = 11, // every monster of the floor falls the game's way
    kPos = 12,  // the sender's player to a place on its map: b = x + 32768, c = (z + 32768) | facing degrees << 16
    // Modded co-op 0.3.1.15: the single-player switches, set on every copy on the command's tick
    kWeather = 13, // c = kWeathers index (the last: back to the forecast); the host sends it again now and then for a joiner
    kSeason = 14,  // c = kSeasons index (the last: back to the calendar); likewise
    kDay = 15,     // c = the Adventure Day
    kRegen = 16,   // god / regen: life and water full, quietly (the host sends it every 20 frames while on)
    kMap = 17,     // this floor's map, chests and monsters show, as the floor map and the Magical Crystal give them
    // Dev Tools 0.19: noclip: the sender's player stands there (b = x, c = z | y << 16, each in half units + 32768), sent every
    // tick it is on, so the copies hold it in the air alike
    kNoclipAt = 18,
    kNoclipLand = 19, // noclip off: the sender lands on the ground under it, or with none back where noclip began (b, c: that spot)
    // Dev Tools 0.20: the rest of the single-player words
    kWarp = 20,    // the sender leaves for map b (a town, or a dungeon's floor list at kDungeonBase on)
    kUnlock = 21,  // dungeon b's floor list open down to floor c (0 up)
    kStory = 22,   // what the chapters before chapter b give
    kAtla = 23,    // town b gets Atla c
    kFlag = 24,    // game flag b = c
    kIntFlag = 25, // game number b = c
    kKey = 26,     // the sender gets the gate keys this floor's monsters carry
    kSpawn = 27,   // b monsters of the kinds c (a bit each) beside the sender
    kAi = 28,      // b = 1: the monsters stand still (sent again every 10 frames while on), 0: let go
    kStat = 29,    // b = character (6: the party) | kStats index << 4, c = the value
    kWeapon = 30,  // b = character | kWeaponWords index << 4, c = the value
};

struct Place {
    std::string_view name;
    int              map;    // MapJump's number
    int              floors; // dungeons: floors in its list, 0 for a town
};

constexpr int                   kDungeonBase = 200;
constexpr std::array<Place, 11> kPlaces = {{{"norune", 0, 0},
                                            {"matataki", 1, 0},
                                            {"queens", 2, 0},
                                            {"muska", 3, 0},
                                            {"yellowdrops", 4, 0},
                                            {"dbc", kDungeonBase + 0, 15},
                                            {"wiseowl", kDungeonBase + 1, 17},
                                            {"shipwreck", kDungeonBase + 2, 18},
                                            {"sunmoon", kDungeonBase + 3, 18},
                                            {"moonsea", kDungeonBase + 4, 15},
                                            {"gallery", kDungeonBase + 5, 25}}};
constexpr std::array<std::string_view, 6> kCharaNames = {"toan", "xiao", "goro", "ruby", "ungaga", "osmond"};
constexpr std::array<std::string_view, 3> kStats = {"hp", "water", "def"};
constexpr std::array<std::string_view, 7> kWeaponWords = {"fix", "abs", "level", "attack", "endurance", "speed", "magic"};

constexpr std::array<std::string_view, 10> kWeathers = {"clear", "cloudy", "fog", "drizzle", "rain", "storm", "snow", "blizzard", "sand", "auto"};
constexpr std::array<std::string_view, 5> kSeasons = {"spring", "summer", "autumn", "winter", "auto"};

// KZ_WEATHER / KZ_SEASON: the Weather and Seasons mods read them each frame; empty is "not held".
void SetSwitch(const char *name, std::string_view value) {
    _putenv_s(name, std::string(value).c_str());
}

struct Bind {
    std::string key;
    std::string command;
    bool        was = false;
};

struct Console {
    bool                     open = false;
    bool                     hold = false; // after closing, until its keys are let go
    bool                     grave_was = false, escape_was = false, up_was = false, down_was = false, tab_was = false;
    bool                     started = false;
    std::string              exec_rest;
    int                      exec_wait = 0;
    int                      frames = 0;
    std::string              input;
    std::deque<std::string>  log;
    std::vector<std::string> history;
    std::size_t              history_at = 0;
    std::vector<Bind>        binds;
    int                      asks[7] = {}; // asks[p]: player p's open ask to this copy's player (kAskGo / kAskBring), 0 none
    int                      ask_frame[7] = {}; // ... and the frame it came
    int                      last_asker = 0;
    std::size_t              cursor = 0; // where typing goes in input
    std::size_t              scroll = 0; // log lines scrolled back (PgUp / PgDn)
    int                      left_held = 0, right_held = 0, home_held = 0, end_held = 0, pgup_held = 0, pgdn_held = 0;
    std::string              notice;
    int                      notice_frames = 0;
    int                      weather_held = -1; // (the host's: what it holds, sent again every 600 frames for a joiner)
    int                      season_held = -1;
    bool                     regen = false;
    bool                     hold_monsters = false;
} C;

// A warp under way, on every copy of the sender's group alike: the town takes it on its next walking tick (CoopConsoleTownWarp), a room is
// left first (CoopConsoleRoomOut), a floor by its Escape (CoopConsoleExitMap).
struct WarpTo {
    int map = -1;
    int player = 1; // who goes
    int from = -1;  // MapNo it was asked on
} g_warp;

void Print(std::string_view text) {
    for (std::size_t start = 0; start <= text.size();) {
        std::size_t end = text.find('\n', start);
        end = end == std::string_view::npos ? text.size() : end;
        std::string_view line = text.substr(start, end - start);
        std::fprintf(stderr, "console: %.*s\n", static_cast<int>(line.size()), line.data());
        do {
            std::size_t cut = line.size();
            if (cut > kLineChars) {
                const std::size_t space = line.rfind(' ', kLineChars);
                cut = space != std::string_view::npos && space > 0 ? space : kLineChars;
            }
            C.log.emplace_back(line.substr(0, cut));
            line.remove_prefix(cut);
            while (!line.empty() && line.front() == ' ') {
                line.remove_prefix(1);
            }
        } while (!line.empty());
        start = end + 1;
    }
    while (C.log.size() > kLogLines) {
        C.log.pop_front();
    }
}

// Printed, and shown over the game for a while when the console is shut (a teleport's ask or its answer).
void Notice(const std::string &text) {
    Print(text);
    C.notice = text;
    C.notice_frames = kNoticeFrames;
}

std::string Lower(std::string_view text) {
    std::string out(text);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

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

std::string_view Rest(const std::vector<std::string_view> &args, std::size_t from) {
    return from < args.size() ? std::string_view(args[from].data(), args.back().data() + args.back().size() - args[from].data()) : std::string_view();
}

// ---------------------------------------------------------------- players

int Me() {
    return NetplayLocalPlayer(); // 0: not linked
}

// Nobody else steps this copy's world: not linked, or its friends are elsewhere. A word then runs here alone, at once.
bool Alone() {
    return !NetplayLinkUp();
}

// The number this copy's player has in the world it steps (alone: the game's own player).
int Self() {
    return !Alone() && Me() != 0 ? Me() : mode == GAME_MODE_DUNGEON ? std::max(1, coop::ResidentPlayer()) : 1;
}

// Its number in the session, kept while apart.
int Seat() {
    const coop::MaybePlayer own = coop::OwnPlayer();
    return own.has() ? own.n() : 1;
}

bool InGame(int player) {
    return player >= 1 && player <= coop::kMaxPlayers && NetplayPlayerInGame(coop::PlayerFromWire(player));
}

bool InGroup(int player) { // in the world this copy steps
    return Alone() ? player == Self() : InGame(player);
}

std::string Name(int player) {
    return NetplayShownName(coop::PlayerFromWire(player));
}

// The players a name can be (Tab's list): every other player in the game.
std::vector<std::string> OtherNames() {
    std::vector<std::string> names;
    for (int p = 1; p <= coop::kMaxPlayers; ++p) {
        if (p != Seat() && InGame(p)) {
            names.push_back(Name(p));
        }
    }
    return names;
}

// A player by name (whole, else the one it starts or contains), by number, or "p2"; 0 none, with why.
int FindPlayer(std::string_view text, std::string &why) {
    int number = 0;
    const std::string want = Squash(text);
    if (ParseInt(text, number) || (want.size() == 2 && want[0] == 'p' && ParseInt(want.substr(1), number))) {
        if (InGame(number)) {
            return number;
        }
        why = std::format("no player {} in this game", number);
        return 0;
    }
    std::vector<int> found;
    for (int p = 1; p <= coop::kMaxPlayers; ++p) {
        if (!InGame(p) || want.empty()) {
            continue;
        }
        const std::string name = Squash(Name(p));
        if (name == want) {
            return p;
        }
        if (name.find(want) != std::string::npos) {
            found.push_back(p);
        }
    }
    if (found.size() == 1) {
        return found.front();
    }
    why = found.empty() ? std::format("nobody called \"{}\" is in this game (players lists them)", text)
                        : std::format("\"{}\" fits {} players: type more of the name, or the number", text, found.size());
    return 0;
}

std::string PlaceOf(int player) {
    if (player == Seat()) {
        return "you";
    }
    coop::Where where;
    if (!CoopWorldsWhere(coop::PlayerFromWire(player), &where)) {
        return "?";
    }
    char text[128] = "";
    coop::WhereText(where, text, sizeof(text));
    return text;
}

struct Item {
    int         id;
    std::string name;
};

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
        std::string name = dc::text::GameTextDecode(codes);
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

std::string ItemName(int id) {
    for (const Item &item : Items()) {
        if (item.id == id) {
            return item.name;
        }
    }
    return std::format("item {}", id);
}

const Item *FindItem(std::string_view text, std::string &why) {
    int id = 0;
    if (ParseInt(text, id)) {
        for (const Item &item : Items()) {
            if (item.id == id) {
                return &item;
            }
        }
        why = std::format("no item has number {}", id);
        return nullptr;
    }
    const std::string         want = Squash(text);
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
    why = found.empty() ? std::format("no item is called \"{}\"", text) : std::format("\"{}\" fits {} items: type more of it, or its number", text, found.size());
    return nullptr;
}

// Player p gets count of item: a bag item into their own bag (players 2-6, while bags are their own), the rest where the game puts it
// for the party (player 1's pack, the characters' weapon lists, the key ring). How many went in, and why it stopped.
int GiveTo(int player, int item, int count, std::string &stopped) {
    CDngStatusData &status = *SaveData->GetDngStatus();
    int             given = 0;
    for (; given < count; ++given) {
        if (item < ITEM_WEAPON_START && !Alone() && player != 1 && coop::PartnerKeeps(player, item)) { // (alone, the game's pack is its own)
            if (const int full = coop::PartnerCheckItemGet(player, item); full != 0) {
                stopped = full == 2 ? "attachments are full" : "the bag is full";
                break;
            }
            if (!coop::PartnerGetItem(player, item, -1, false)) {
                stopped = "the bag would not take it";
                break;
            }
            continue;
        }
        if (item >= ITEM_WEAPON_START) {
            if (status.CheckWeaponRot(item) >= 10) {
                stopped = "that character's weapons are full (10)";
                break;
            }
        } else if (const int full = status.CheckItemGet(item); full != 0) {
            stopped = full == 2 ? "attachments are full" : "the item pack is full";
            break;
        }
        if (status.GetItem(item, 0) < 0) {
            stopped = "the game would not take it";
            break;
        }
    }
    return given;
}

void HealAll() {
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

// As the single-player kill: from 1 HP, poison's count down is the game's own kill (drops, ABS, kill count) when the game steps it.
int KillAll() {
    if (mode != GAME_MODE_DUNGEON || NowMonstorUnit == nullptr) {
        return -1;
    }
    int marked = 0;
    for (MONSTOR &monster : NowMonstorUnit->monster) {
        if (monster.state == -1 || monster.hp <= 0) {
            continue;
        }
        monster.max_hp = std::max(monster.max_hp, 10);
        monster.hp = 1;
        monster.poison_timer = 1;
        ++marked;
    }
    return marked;
}

void Send(Op op, int other, int kind = 0) {
    NetCommand command;
    command.kind = kCmdDevTools;
    command.a = op;
    command.b = static_cast<std::uint16_t>(other);
    command.c = static_cast<std::uint32_t>(kind);
    NetplayQueueCommand(command);
}

// On every copy of the group, on the command's tick: the move itself, then a word to the two players it is about.
void Move(int mover, int anchor) {
    const char *why = CoopDevTeleport(mover, anchor);
    std::fprintf(stderr, "console: tp: player %d to player %d: %s\n", mover, anchor, why == nullptr ? "moved" : why);
    if (Me() == mover) {
        Notice(why == nullptr ? std::format("teleported to {}", Name(anchor)) : std::format("could not teleport to {}: {}", Name(anchor), why));
    } else if (Me() == anchor) {
        Notice(why == nullptr ? std::format("{} teleported to you", Name(mover)) : std::format("{} could not teleport to you: {}", Name(mover), why));
    }
}

// What the chapters before this one give: story flags, the party, earlier towns and dungeons (as the single-player game's --story).
void ApplyStory(int chapter) {
    static const std::array<std::vector<int>, 5> kFlags = {{
        {0, 1, 18, 24, 25, 32, 37, 40, 49, 100, 101, 102, 103, 104, 105, 106}, // 1 Norune, Divine Beast Cave
        {2, 3, 4, 5, 9, 10, 11, 16, 17, 19, 20, 31, 34, 43, 48, 51, 58, 111},   // 2 Matataki, Wise Owl Forest
        {6, 7, 8, 12, 14, 15, 21, 23, 28, 42, 47, 57, 121, 122, 123, 124},      // 3 Queens, Shipwreck
        {26, 27, 38, 44, 52, 53, 54, 55, 130, 131, 132, 133, 134},              // 4 Muska Lacka, Sun and Moon Temple
        {22, 29, 30, 35, 36, 45, 46, 56, 140},                                  // 5 Yellow Drops, Moon Sea
    }};
    constexpr std::array<int, 7> kStory = {0, 0, 100, 100, 300, 400, 500}; // the story counter as each chapter starts
    CDngStatusData              &status = *SaveData->GetDngStatus();
    SaveData->SetGameIntFlag(0, std::max<int>(SaveData->GetGameIntFlag(0), kStory.at(static_cast<std::size_t>(chapter))));
    for (int done = 0; done < chapter - 1; ++done) {
        for (const int flag : kFlags.at(static_cast<std::size_t>(done))) {
            SaveData->SetGameFlag(flag, 1);
        }
        SaveData->VisitMap(done, 1);
        SaveData->QuestDungeon(done, 1);
        status.floor_reached[done] = std::max(status.floor_reached[done], static_cast<s8>(kPlaces[static_cast<std::size_t>(5 + done)].floors - 1));
    }
    while (status.party_size < chapter) {
        const int chara = status.party_size++;
        status.GetItem(GetDefaultWeaponNo(chara) + 1, 0);
        status.equipped_weapon_slot[chara] = 0;
        EquipDefaultWeapon(chara);
        NameDefaultSet(chara);
    }
}

std::string StatText(int c) {
    const CDngStatusData &status = *SaveData->GetDngStatus();
    return std::format("{} {}: HP {}/{}   water {:.0f}/{:.0f}   defense {}", c, kCharaNames[static_cast<std::size_t>(c)], status.hp[c],
                       status.max_hp[c], status.water_now[c], status.water_max[c], status.defense[c]);
}

WEAPON_HAVE *WeaponOf(int chara) {
    CDngStatusData &status = *SaveData->GetDngStatus();
    const int       slot = status.equipped_weapon_slot[chara];
    WEAPON_HAVE    *weapon = slot >= 0 && slot < 11 ? &status.chara_weapons[chara][slot] : nullptr;
    return weapon != nullptr && weapon->item_no > 0 ? weapon : nullptr;
}

std::string WeaponText(int chara) {
    WEAPON_HAVE *weapon = WeaponOf(chara);
    return weapon == nullptr ? std::format("{} has no weapon equipped", kCharaNames[static_cast<std::size_t>(chara)])
                             : std::format("{}: {} lv {}  attack {}  endurance {}  speed {}  magic {}  durability {:.0f}/{}  ABS {}/{}",
                                           kCharaNames[static_cast<std::size_t>(chara)], ItemName(weapon->item_no), weapon->level, weapon->attack,
                                           weapon->endurance, weapon->speed, weapon->magic, weapon->durability_f, weapon->durability,
                                           weapon->experience, GetWeaponMaxExp(weapon));
}

void SetStat(int c, int what, int value) {
    CDngStatusData &status = *SaveData->GetDngStatus();
    if (what == 0) {
        status.max_hp[c] = static_cast<s16>(value);
        status.SetNextLife(c, static_cast<s16>(value), 0.0f);
        status.next_hp[c] = static_cast<s16>(value);
    } else if (what == 1) {
        status.water_max[c] = status.water_now[c] = static_cast<float>(value);
        status.drink_next[c] = static_cast<s16>(value);
        status.drink_step[c] = 0;
    } else {
        status.defense[c] = value;
    }
}

void SetWeapon(WEAPON_HAVE *weapon, int what, int value) {
    switch (what) {
        case 0:
            weapon->durability_f = weapon->durability;
            break;
        case 1:
            weapon->experience = static_cast<s16>(GetWeaponMaxExp(weapon)); // full: ready to build up or level
            break;
        case 2:
            while (weapon->level < std::min(value, 99)) { // each level the way Power Up Powder gives it
                WEAPON_HAVE up{};
                WeaponLevelUpValueCalc(weapon, &up, 1, 0);
                std::memcpy(weapon, &up, sizeof(WEAPON_HAVE));
                weapon->level++;
                std::memset(weapon->attach, 0, sizeof(weapon->attach));
            }
            break;
        case 3:
            weapon->attack = static_cast<s16>(value);
            break;
        case 4:
            weapon->endurance = static_cast<s16>(value);
            break;
        case 5:
            weapon->speed = static_cast<s16>(value);
            break;
        default:
            weapon->magic = static_cast<s16>(value);
            break;
    }
}

// The gate keys this floor's monsters carry, to player. How many.
int GiveKeys(int player) {
    constexpr std::array<int, 9> kGateKeys = {ITEM_DRAN_S_CREST, ITEM_SHINY_STONE,     ITEM_RED_BERRY,         ITEM_HOOK, ITEM_KING_S_SLATE, ITEM_GUN_POWDER,
                                              ITEM_CLOCK_HANDS,  ITEM_POINTY_CHESTNUT, ITEM_BLACK_KNIGHT_CREST};
    int given = 0;
    for (MONSTOR &monster : NowMonstorUnit->monster) {
        std::string stopped;
        if (monster.state != -1 && std::ranges::find(kGateKeys, monster.drop_item) != kGateKeys.end() && GiveTo(player, monster.drop_item, 1, stopped) == 1) {
            monster.drop_item = -1; // it no longer drops a second one
            ++given;
        }
    }
    return given;
}

// An event with its own models borrows the monsters' memory until BtLoadMonstor reloads them: their scripts are garbage meanwhile.
bool MonstersLoaded() {
    return mode == GAME_MODE_DUNGEON && NowMonstorUnit != nullptr && UserStatus != nullptr && MonstorModelBuffer.used != 0 && !BtEventInfo.ext_memory;
}

// count monsters of the kinds marked beside player. How many stood up (the floor holds 16).
int SpawnBeside(int player, int count, unsigned kinds) {
    float            here[4] = {};
    std::vector<int> pick;
    for (int i = 0; MonstersLoaded() && i < NowMonstorUnit->model_count && i < 9; ++i) {
        if ((kinds >> i & 1u) != 0) {
            pick.push_back(i);
        }
    }
    if (pick.empty() || !coop::PosOf(coop::PlayerFromWire(player), here)) {
        return 0;
    }
    int made = 0;
    for (; made < count; ++made) {
        const float   angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(made) / static_cast<float>(count) + 0.4f;
        sceVu0FVECTOR at = {here[0] + 70.0f * std::sin(angle), here[1], here[2] + 70.0f * std::cos(angle), 1.0f};
        if (NowMonstorUnit->SetupViewMonstor(pick[static_cast<std::size_t>(made) % pick.size()], at, -1) == 0) {
            break;
        }
        NowMonstorUnit->monster[NowMonstorUnit->current_monster].palette_alpha = 128.0f; // (an enemy that fell in this place left it faded out)
        NowMonstorUnit->monster[NowMonstorUnit->current_monster].palette_alpha_step = 0.0f;
    }
    return made;
}

// warp, on every copy of the group: the sender leaves by the game's own way out (the others stay), each place its own (see WarpTo).
const char *StartWarp(int player, int map) {
    if (mode == GAME_MODE_EDIT) {
        if (map == MapNo && EdInteriorFlag == 0) {
            return "you are already there";
        }
        g_warp = {map, player, MapNo};
        return nullptr;
    }
    if (mode != GAME_MODE_DUNGEON) {
        return "it works from a town or a dungeon";
    }
    if (BtGameModeFlag == BT_GAME_MODE_ENTRANCE_MENU && Alone()) { // the floor list: nobody stands anywhere yet
        MapJump(map, -1);
        existFlag = 2;
        return nullptr;
    }
    if (BtGameModeFlag != BT_GAME_MODE_PLAY || BtEventMode != 0 || gameTask != GAME_TASK_PLAY) {
        return "a menu, a scene or a floor change is in the way: warp again when you can walk";
    }
    g_warp = {map, player, MapNo};
    CoopWorldsExitBy(player);
    gameTask = GAME_TASK_ESCAPE_INIT;
    return nullptr;
}

// The world's words, on every copy of the group alike (one that is alone: on its own).
void ApplyAdmin(int sender, const NetCommand &command) {
    if (SaveData == nullptr) {
        return;
    }
    const bool mine = Self() == sender;
    switch (command.a) {
        case kGive: {
            const int item = command.b;
            const int who = static_cast<int>(command.c & 0xFF);
            const int count = std::clamp(static_cast<int>((command.c >> 8) & 0xFF), 1, 99);
            for (int p = 1; p <= coop::kMaxPlayers; ++p) {
                if ((who == 0 || who == p) && InGroup(p)) {
                    std::string stopped;
                    const int   given = GiveTo(p, item, count, stopped);
                    std::fprintf(stderr, "console: give: player %d %d x %d (%s)\n", p, given, item, stopped.c_str());
                    if (Me() == p && p != sender && given > 0) {
                        Notice(std::format("{} gave you {} x {}", Name(sender), given, ItemName(item)));
                    }
                    if (mine) {
                        Print(std::format("{}: {} x {}{}", mine && p == sender ? "you" : Name(p), given, ItemName(item), stopped.empty() ? "" : " (stopped: " + stopped + ")"));
                    }
                }
            }
            break;
        }
        case kHeal:
            HealAll();
            if (!Alone()) {
                Notice(std::format("{} healed the party", Name(sender)));
            } else {
                Print("party healed");
            }
            break;
        case kGold:
            for (int p = 1; p <= coop::kMaxPlayers; ++p) {
                if ((command.b == 0 || command.b == p) && InGroup(p)) {
                    coop::PartnerSetGilda(Alone() ? 1 : p, static_cast<int>(std::min<std::uint32_t>(command.c, 65535)));
                    if (mine) {
                        Print(std::format("{}: {} Gilda", p == sender ? "you" : Name(p), coop::PartnerGilda(Alone() ? 1 : p)));
                    }
                }
            }
            break;
        case kPos: {
            const float x = static_cast<float>(static_cast<int>(command.b) - 32768);
            const float z = static_cast<float>(static_cast<int>(command.c & 0xFFFF) - 32768);
            float       here[4] = {};
            const char *why = "you are not standing anywhere right now";
            if (coop::PosOf(coop::PlayerFromWire(sender), here)) {
                const float at[3] = {x, here[1] + 40.0f, z}; // (from a little above: the ground there may be higher)
                const float facing = static_cast<float>(command.c >> 16) * 3.14159265f / 180.0f;
                why = CoopDevPut(sender, at, &facing);
                if (why == nullptr) {
                    CoopDevLand(sender, here);
                }
            }
            if (why == nullptr && sender == 1 && mode == GAME_MODE_EDIT && Chara != nullptr) {
                Chara->SetRotation(0.0f, static_cast<float>(command.c >> 16) * 3.14159265f / 180.0f, 0.0f);
            }
            std::fprintf(stderr, "console: pos: player %d to %.0f %.0f: %s\n", sender, x, z, why == nullptr ? "moved" : why);
            if (mine && why != nullptr) {
                Print(std::format("pos: {}", why));
            }
            break;
        }
        case kWeather:
            if (command.c < kWeathers.size()) {
                SetSwitch("KZ_WEATHER", command.c + 1 == kWeathers.size() ? "" : kWeathers[command.c]);
                std::fprintf(stderr, "console: weather %s\n", std::string(kWeathers[command.c]).c_str());
            }
            break;
        case kSeason:
            if (command.c < kSeasons.size()) {
                SetSwitch("KZ_SEASON", command.c + 1 == kSeasons.size() ? "" : kSeasons[command.c]);
                std::fprintf(stderr, "console: season %s\n", std::string(kSeasons[command.c]).c_str());
            }
            break;
        case kDay:
            SaveData->SetDay(static_cast<int>(std::min<std::uint32_t>(command.c, 99999)));
            if (mine) {
                Print(std::format("Adventure Day {}", SaveData->GetDay()));
            }
            break;
        case kRegen:
            HealAll();
            break;
        case kMap:
            if (mode == GAME_MODE_DUNGEON) {
                BtEquipMap = BtEquipMasuisyou = 1;
            }
            if (mine) {
                Print(mode == GAME_MODE_DUNGEON ? "map: this floor's map, chests and monsters show (until the next floor)" : "map works on a dungeon floor");
            }
            break;
        case kKill: {
            const int marked = KillAll();
            if (mine) {
                Print(marked < 0 ? std::string("kill works on a dungeon floor") : marked == 0 ? std::string("no monsters left on this floor")
                                                                                       : std::format("{} monsters fall as they come near", marked));
            }
            break;
        }
        case kWarp: {
            const char *why = StartWarp(sender, command.b);
            std::fprintf(stderr, "console: warp: player %d to map %d: %s\n", sender, (int) command.b, why == nullptr ? "goes" : why);
            if (mine && why != nullptr) {
                Notice(std::format("warp: {}", why));
            }
            break;
        }
        case kUnlock:
            if (command.b < 7) {
                s8 &reached = SaveData->GetDngStatus()->floor_reached[command.b];
                reached = std::max(reached, static_cast<s8>(std::min<std::uint32_t>(command.c, 99)));
            }
            break;
        case kStory:
            ApplyStory(std::clamp<int>(command.b, 1, 6));
            break;
        case kAtla:
            if (command.b <= 6 && command.c >= 0x28 && command.c < 0x28 + 128 && GetAtraTipNowHave(static_cast<int>(command.c), command.b) == 0) {
                SaveData->AtraChipGet(command.b, static_cast<int>(command.c) - 0x28);
            }
            break;
        case kFlag:
            SaveData->SetGameFlag(command.b, static_cast<int>(command.c));
            break;
        case kIntFlag:
            SaveData->SetGameIntFlag(command.b, static_cast<int>(command.c));
            break;
        case kKey: {
            const int given = MonstersLoaded() ? GiveKeys(sender) : 0;
            if (mine) {
                Print(given > 0 ? std::format("{} gate {} yours", given, given == 1 ? "key is" : "keys are")
                                : std::string("no monster here carries a key (already taken, lying on the floor, or a floor without one)"));
            }
            break;
        }
        case kSpawn: {
            const int made = SpawnBeside(sender, std::clamp<int>(command.b, 1, 16), command.c);
            if (mine) {
                Print(made == 0 ? std::string("nothing could be put here (16 monsters is a floor's most)") : std::format("{} beside you", made));
            }
            break;
        }
        case kAi:
            if (mode == GAME_MODE_DUNGEON) {
                CMonUnitHold = command.b != 0 ? 1 : 0;
            }
            break;
        case kStat:
            for (int c = 0; c < 6 && (command.b >> 4) < kStats.size(); ++c) {
                if ((command.b & 15) == c || ((command.b & 15) == 6 && c < std::max<int>(SaveData->GetDngStatus()->party_size, 1))) {
                    SetStat(c, command.b >> 4, static_cast<int>(command.c));
                    if (mine) {
                        Print(StatText(c));
                    }
                }
            }
            break;
        case kWeapon:
            if (WEAPON_HAVE *weapon = (command.b & 15) < 6 ? WeaponOf(command.b & 15) : nullptr; weapon != nullptr && (command.b >> 4) < kWeaponWords.size()) {
                SetWeapon(weapon, command.b >> 4, static_cast<int>(command.c));
            }
            if (mine) {
                Print(WeaponText(std::min(command.b & 15, 5)));
            }
            break;
        default:
            break;
    }
}

void Apply(int sender, const NetCommand &command, std::int64_t /*tick*/) {
    if (Alone()) { // (a copy apart keeps its session number; its world has its player by another)
        sender = Self();
    }
    if (sender < 1 || sender > coop::kMaxPlayers) {
        return;
    }
    if (command.a == kNoclipAt || command.a == kNoclipLand) {
        const auto half = [](std::uint32_t q) { return static_cast<float>(static_cast<int>(q & 0xFFFF) - 32768) * 0.5f; };
        const float at[3] = {half(command.b), half(command.c >> 16), half(command.c)};
        if (InGroup(sender)) {
            if (command.a == kNoclipAt) {
                CoopDevPut(sender, at); // (not standing here: nothing, on every copy alike)
            } else {
                CoopDevLand(sender, at);
            }
        }
        return;
    }
    if (command.a >= kGive) {
        ApplyAdmin(sender, command);
        return;
    }
    if (command.a == kBringAll) {
        for (int p = 1; p <= coop::kMaxPlayers; ++p) {
            if (p != sender && InGame(p)) {
                Move(p, sender);
            }
        }
        return;
    }
    const int other = command.b;
    if (other < 1 || other > coop::kMaxPlayers || sender == other) {
        return;
    }
    switch (command.a) {
        case kAskGo:
        case kAskBring:
            if (Me() == other) {
                C.asks[sender] = command.a;
                C.ask_frame[sender] = C.frames;
                C.last_asker = sender;
                Notice(command.a == kAskGo ? std::format("{} asks to teleport to you: ` then tpaccept or tpdeny", Name(sender))
                                           : std::format("{} asks you to teleport to them: ` then tpaccept or tpdeny", Name(sender)));
            }
            break;
        case kAccept: // the sender (the asked) says yes to other's ask of kind c
            if (command.c == kAskGo) {
                Move(other, sender);
            } else if (command.c == kAskBring) {
                Move(sender, other);
            }
            break;
        case kDeny:
            if (Me() == other) {
                Notice(std::format("{} said no to your teleport", Name(sender)));
            }
            break;
        case kGoNow:
        case kBringNow:
            command.a == kGoNow ? Move(sender, other) : Move(other, sender);
            break;
        default:
            break;
    }
}

[[maybe_unused]] const bool g_handler = (NetplaySetCommandHandler(kCmdDevTools, Apply), true);

// ---------------------------------------------------------------- free camera, orbit, noclip
//
// freecam / orbit: this copy's screen alone. The town, its rooms and the floors draw from Camera() in place of this copy's own view
// (coop_town.cpp CoopTownView's caller, coop_camera.cpp CoopViewBegin) and put the tick's view back after the frame as their own
// swaps do, so the step never sees it; this copy's player stands while it is on (CoopConsoleHoldsPad). noclip: this copy works out
// where its player flies and sends it as a lockstep word every tick (kNoclipAt), which every copy applies alike (CoopDevPut).

bool InPlay();                       // (below)
void NoclipOff();                    // (below)

struct View {
    int   camera = 0;      // 0 the game's, 1 free (flying), 2 orbit about this copy's player
    bool  start = false;   // take the drawn view at the next frame drawn
    int   place = -1;      // the map the look belongs to
    int   moved = -1;      // the frame the camera last moved in
    int   town_drawn = -1; // the frame a town or room was last drawn from it
    float eye[3] = {};
    float yaw = 0.0f;      // the look is (cos pitch sin yaw, -sin pitch, cos pitch cos yaw)
    float pitch = 0.0f;
    float speed = 2.0f;    // free camera: units a frame
    float distance = 60.0f; // orbit: from the player's chest
    float mouse_x = 0.0f, mouse_y = 0.0f, wheel = 0.0f; // gathered from the co-op's mouse filter (CoopConsoleMouse)
    float look_yaw = 0.0f; // the drawn view's heading (noclip flies along it)
    float fov = 0.0f;        // degrees across while a console camera is on, 0 the game's
    float projection = 0.0f; // the game's, kept while this frame is drawn with ours (0: not swapped)
    float roll = 0.0f;
    float dof_near = 0.0f, dof_far = 0.0f; // depth of field while a console camera is on: 0 off, below 0 on the player
    int   dof_strength = 2;
    bool  smooth = false;
    float velocity[3] = {};               // the free camera's motion a frame (eased when smooth)
    float yaw_to = 0.0f, pitch_to = 0.0f; // where the look goes (yaw and pitch follow it, eased when smooth)
    bool  hud_hidden = false;
    bool  noclip = false;
    bool  body_set = false; // noclip: where it flies is taken
    int   body_place = -1;
    float body[3] = {};
    float body_start[3] = {}; // where noclip began on this map (on ground): a landing with no ground under it goes back here
} V;

constexpr float kDegrees = 57.29578f;

dc::game::CCameraFollow &Camera() {
    static dc::game::CCameraFollow camera(60.0f, 0.0f, 0.0f, 1.0f);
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

float Fast() {
    return (KeyDown("Left Shift") > 0.0f ? 4.0f : 1.0f) * (KeyDown("Left Ctrl") + KeyDown("Right Ctrl") > 0.0f ? 0.25f : 1.0f);
}

// Where this copy's own player stands (the orbit's centre: the chest); false when it does not (centre kept).
bool OwnPlace(float *at) {
    float here[4] = {};
    if (!coop::PosOf(coop::PlayerFromWire(Self()), here)) {
        return false;
    }
    at[0] = here[0], at[1] = here[1] + 12.0f, at[2] = here[2];
    return true;
}

// Once a frame drawn: the camera on moves from the keys, mouse and wheel (the console shut) and is placed. drawn_eye / drawn_look: the
// view the game would draw (a new map's start), centre: the orbit's.
void CameraMove(const float *drawn_eye, const float *drawn_look, const float *centre) {
    dc::game::CCameraFollow &camera = Camera();
    if (MapKey() != V.place || C.frames - V.moved > 2) { // another map or room, or not drawn for a while
        V.place = MapKey();
        V.start = true;
    }
    if (V.moved == C.frames) {
        return; // (drawn twice this frame: placed already)
    }
    V.moved = C.frames;
    if (V.start) {
        V.start = false;
        std::copy_n(drawn_eye, 3, V.eye);
        V.yaw = std::atan2(drawn_look[0], drawn_look[2]);
        V.pitch = std::asin(std::clamp(-drawn_look[1], -1.0f, 1.0f));
        V.yaw_to = V.yaw, V.pitch_to = V.pitch;
        std::fill_n(V.velocity, 3, 0.0f);
        V.distance = std::clamp(std::hypot(V.eye[0] - centre[0], V.eye[1] - centre[1], V.eye[2] - centre[2]), 10.0f, 1000.0f);
    }
    const bool  keys = !C.open;
    const float fast = Fast();
    const float ahead = keys ? KeyDown("W") - KeyDown("S") : 0.0f;
    const float side = keys ? KeyDown("D") - KeyDown("A") : 0.0f;
    const float rise = keys ? KeyDown("Space") - KeyDown("C") : 0.0f;
    if (keys) { // the game's x is mirrored: +x is screen left looking along +z
        V.yaw_to -= V.mouse_x * 0.004f + (KeyDown("Right") - KeyDown("Left")) * 0.03f * fast;
        V.pitch_to += V.mouse_y * 0.004f + (KeyDown("Down") - KeyDown("Up")) * 0.02f * fast;
        if (V.camera == 2) {
            V.yaw_to -= side * 0.03f * fast;
            V.pitch_to += rise * 0.02f * fast;
        }
        V.pitch_to = std::clamp(V.pitch_to, -1.5f, 1.5f);
    }
    V.yaw += (V.yaw_to - V.yaw) * (V.smooth ? 0.1f : 1.0f);
    V.pitch += (V.pitch_to - V.pitch) * (V.smooth ? 0.1f : 1.0f);
    float ref[3];
    const float look[3] = {std::cos(V.pitch) * std::sin(V.yaw), -std::sin(V.pitch), std::cos(V.pitch) * std::cos(V.yaw)};
    if (V.camera == 1) {
        if (keys) {
            V.speed = std::clamp(V.speed * std::pow(1.25f, V.wheel), 0.1f, 60.0f);
        }
        const float right[3] = {-std::cos(V.yaw), 0.0f, std::sin(V.yaw)};
        for (int i = 0; i < 3; i++) {
            const float want = (look[i] * ahead + right[i] * side + (i == 1 ? rise : 0.0f)) * V.speed * fast;
            V.velocity[i] += (want - V.velocity[i]) * (V.smooth ? 0.06f : 1.0f);
            V.eye[i] += V.velocity[i];
            ref[i] = V.eye[i] + look[i] * 100.0f;
        }
    } else {
        if (keys) {
            V.distance = std::clamp(V.distance * std::pow(0.8f, V.wheel) * (1.0f - ahead * 0.02f * fast), 5.0f, 3000.0f);
        }
        for (int i = 0; i < 3; i++) {
            ref[i] = centre[i];
            V.eye[i] = centre[i] - look[i] * V.distance;
        }
    }
    V.mouse_x = V.mouse_y = V.wheel = 0.0f;
    float eye4[4] = {V.eye[0], V.eye[1], V.eye[2], 1.0f};
    float ref4[4] = {ref[0], ref[1], ref[2], 1.0f};
    camera.SetPos(eye4);
    camera.SetRef(ref4);
    camera.SetRoll(V.roll);
    if (V.fov > 0.0f && V.projection == 0.0f) { // the game's back at the frame's end (CoopConsoleDraw)
        V.projection = MGGetProjection();
        MGSetProjection(320.0f / std::tan(V.fov / kDegrees / 2.0f));
    }
}

void CameraCommand(int which) {
    if (!InPlay()) {
        Print("the camera works in a town, a building or on a floor");
        return;
    }
    V.camera = V.camera == which ? 0 : which;
    V.start = true;
    if (V.camera == 0) {
        Print("camera: back to the game's");
        return;
    }
    Print(V.camera == 1 ? "freecam: WASD fly, Space / C up and down, mouse or arrows look, wheel speed, Shift fast, Ctrl slow. "
                          "Your screen only: you stand still meanwhile. freecam or Esc: off"
                        : "orbit: A / D round you, W / S nearer and farther, Space / C up and down, mouse or arrows look. "
                          "Your screen only: you stand still meanwhile. orbit or Esc: off");
    C.open = false; // on: straight to it
}

void NoclipCommand() {
    if (!InPlay()) {
        Print("noclip works in a town, a building or on a floor");
        return;
    }
    if (V.noclip) {
        NoclipOff();
    } else {
        V.noclip = true;
        V.body_set = false;
    }
    Print(V.noclip ? "noclip: WASD flies you through anything the way your camera looks, Space / C up and down, Shift fast. "
                     "Everyone sees you fly. noclip or Esc: off"
                   : "noclip off: you land on the ground under you (none there: back where noclip began)");
    C.open = !V.noclip && C.open;
}

// Once a frame: noclip's flight from the keys, along the drawn view, sent as a lockstep word (one waiting at most: the lockstep takes
// one a tick, the rest of this copy's words go on between).
// A spot as a lockstep word: x, y, z in half units (+32768) in b and c.
void SendSpot(Op op, const float *at) {
    const auto half = [](float v) { return static_cast<std::uint32_t>(std::clamp(static_cast<int>(std::lround(v * 2.0f)), -32768, 32767) + 32768); };
    Send(op, static_cast<int>(half(at[0])), static_cast<int>(half(at[2]) | half(at[1]) << 16));
}

void NoclipStep() {
    if (!V.noclip) {
        return;
    }
    if (!InPlay()) {
        V.noclip = false;
        return;
    }
    float here[4] = {};
    if (!coop::PosOf(coop::PlayerFromWire(Self()), here)) {
        V.body_set = false; // (between places: taken again where it lands)
        return;
    }
    if (!V.body_set || V.body_place != MapKey()) {
        std::copy_n(here, 3, V.body);
        std::copy_n(here, 3, V.body_start);
        V.body_set = true;
        V.body_place = MapKey();
    }
    if (!C.open && V.camera == 0) {
        const float fast = Fast();
        const float ahead = KeyDown("W") - KeyDown("S");
        const float side = KeyDown("D") - KeyDown("A");
        const float rise = KeyDown("Space") - KeyDown("C");
        const float step = 1.5f * fast;
        V.body[0] += (std::sin(V.look_yaw) * ahead - std::cos(V.look_yaw) * side) * step; // the game's x is mirrored
        V.body[1] += rise * step;
        V.body[2] += (std::cos(V.look_yaw) * ahead + std::sin(V.look_yaw) * side) * step;
    }
    if (!Alone() && NetplayCommandsWaiting() != 0) {
        return;
    }
    for (int i = 0; i < 3; i++) { // (kept to what the word can carry)
        V.body[i] = std::clamp(V.body[i], -16384.0f, 16383.0f);
    }
    SendSpot(kNoclipAt, V.body);
}

// noclip off (the command, Esc): one last word, so every copy lands its player alike (CoopDevLand).
void NoclipOff() {
    if (V.noclip && V.body_set && InPlay()) {
        SendSpot(kNoclipLand, V.body_start);
    }
    V.noclip = false;
}

// ---------------------------------------------------------------- commands

bool Linked(std::string_view what) {
    if (Alone()) {
        Print(std::format("{} is for friends on your map, and you are on your own here (tp <player> goes to one elsewhere)", what));
        return false;
    }
    return true;
}

const Place *FindPlace(std::string_view text) {
    const std::string want = Squash(text);
    const auto        found = std::ranges::find_if(kPlaces, [&](const Place &place) { return !want.empty() && place.name.starts_with(want); });
    return found != kPlaces.end() ? &*found : nullptr;
}

std::string PlaceNames(bool dungeons_only) {
    std::string out;
    for (const Place &place : kPlaces) {
        if (!dungeons_only || place.floors > 0) {
            out += (out.empty() ? "" : " ") + std::string(place.name);
        }
    }
    return out;
}

// tp and the rest for a player who plays elsewhere: tp warps to their town or their dungeon's floor list, the others say where they are.
void Elsewhere(std::string_view command, int other, const coop::Where &where) {
    char place[128] = "";
    coop::WhereText(where, place, sizeof(place));
    if (command != "tp") {
        Print(std::format("{} is elsewhere ({}): tp {} takes you there", Name(other), place, Name(other)));
    } else if (where.kind == coop::WhereKind::Town && mode == GAME_MODE_EDIT && where.map == MapNo && EdInteriorFlag == 0) {
        Print(where.room != 0 ? std::format("{} is in a building here ({}): go in at its door", Name(other), place)
                              : std::format("{} is in this town too: you two are together in a moment", Name(other)));
    } else if (where.kind == coop::WhereKind::Town) {
        Send(kWarp, where.map);
        Print(std::format("{} is elsewhere ({}): warping there", Name(other), place));
    } else if (where.kind == coop::WhereKind::Dungeon && where.map >= 0 && where.map < 7) {
        if (where.floor >= 0) {
            Send(kUnlock, where.map, where.floor);
        }
        Send(kWarp, kDungeonBase + where.map);
        Print(std::format("{} is in {}: warping to its floor list{}", Name(other), place,
                          where.floor >= 0 ? std::format(", pick floor {} to join them", where.floor + 1) : std::string()));
    } else {
        Print(std::format("where {} is has not been heard yet (loading, or between places): try again in a moment", Name(other)));
    }
}

void Teleport(std::string_view command, const std::vector<std::string_view> &args) {
    if (args.size() < 2) {
        Print(std::format("{} <player name or number>   (players lists them; Tab fills a name)", command));
        return;
    }
    std::string why;
    const int other = FindPlayer(Rest(args, 1), why);
    if (other == 0) {
        Print(why);
        return;
    }
    if (other == Seat()) {
        Print("that is you");
        return;
    }
    if (coop::Where where; (CoopWorldsWhere(coop::PlayerFromWire(other), &where) && !where.together) || Alone()) {
        Elsewhere(command, other, where);
        return;
    }
    if (command == "tp" || command == "tphere") {
        Send(command == "tp" ? kGoNow : kBringNow, other);
        Print(std::format("{} {}...", command == "tp" ? "teleporting to" : "bringing", Name(other)));
    } else {
        Send(command == "tpa" ? kAskGo : kAskBring, other);
        Print(std::format("asked {} ({}); they answer with tpaccept or tpdeny", Name(other), command == "tpa" ? "you go to them" : "they come to you"));
    }
}

// The character this copy's player is.
int OwnMember() {
    const int chara = Alone() || Self() == 1 ? SaveData->GetDngStatus()->cur_chara : coop::ShownMember(Self());
    return std::clamp(chara, 0, 5);
}

// The world's words need a game being played; what they do is the handler's, on every copy that steps this world.
bool Admin() {
    if (SaveData == nullptr || !InPlay()) {
        Print("start or load a game first");
        return false;
    }
    return true;
}

bool OnFloor() {
    if (mode == GAME_MODE_DUNGEON && NowMonstorUnit != nullptr && UserStatus != nullptr) {
        return true;
    }
    Print("this works on a dungeon floor");
    return false;
}

// Alone, a purse or a bag is this player's own; a friend elsewhere has theirs in another world.
bool Reaches(int &who) {
    if (Alone()) {
        if (who != 0 && who != Self() && who != Seat()) {
            Print(std::format("{} is elsewhere: this reaches friends on your map", Name(who)));
            return false;
        }
        who = Self();
    }
    return true;
}

// unlock <dungeon> <floor>, and warp's own floor.
bool UnlockFloor(const std::vector<std::string_view> &args) {
    const Place *place = args.size() == 3 ? FindPlace(args[1]) : nullptr;
    int          floor = 0;
    if (place == nullptr || place->floors == 0 || !ParseInt(args[2], floor)) {
        Print("unlock <dungeon> <floor>: " + PlaceNames(true));
        return false;
    }
    if (floor < 1 || floor > place->floors) {
        Print(std::format("{} has floors 1 to {}", place->name, place->floors));
        return false;
    }
    Send(kUnlock, place->map - kDungeonBase, floor - 1);
    Print(std::format("{}: floor list open down to floor {}", place->name, floor));
    return true;
}

void Warp(const std::vector<std::string_view> &args) {
    const Place *place = args.size() == 2 || args.size() == 3 ? FindPlace(args[1]) : nullptr;
    if (place == nullptr || (args.size() == 3 && place->floors == 0)) {
        Print("warp <place> [floor]: " + PlaceNames(false));
        return;
    }
    if (!Admin() || (args.size() == 3 && !UnlockFloor(args))) {
        return;
    }
    Send(kWarp, place->map);
    Print(std::format("warping to {}{}{}", place->name, place->floors > 0 ? " (its floor list)" : "", Alone() ? "" : " (your friends stay here)"));
}

void Atla(const std::vector<std::string_view> &args) {
    int              town = 0;
    std::vector<int> atla;
    bool             good = args.size() == 3 && ParseInt(args[1], town) && town >= 0 && town <= 6;
    for (std::string_view rest = good ? args[2] : std::string_view(); good && !rest.empty();) {
        const std::size_t comma = std::min(rest.find(','), rest.size());
        int               number = 0;
        good = ParseInt(rest.substr(0, comma), number) && number >= 0x28 && number < 0x28 + 128;
        atla.push_back(number);
        rest.remove_prefix(std::min(comma + 1, rest.size()));
    }
    if (!good || atla.empty()) {
        Print("atla <town 0-6> <n,n,...>  (Atla 40-167 as the game numbers them)");
        return;
    }
    for (const int number : atla) {
        Send(kAtla, town, number);
    }
    Print(std::format("{} Atla to town {} (any held already stay one)", atla.size(), town));
}

void Flag(const std::vector<std::string_view> &args, bool integer) {
    const int last = integer ? 31 : 8191;
    int       number = 0, value = 0;
    if (args.size() < 2 || args.size() > 3 || !ParseInt(args[1], number) || number < 0 || number > last ||
        (args.size() == 3 && (!ParseInt(args[2], value) || (!integer && value != 0 && value != 1)))) {
        Print(integer ? "intflag <0-31> [value]" : "flag <0-8191> [0|1]");
        return;
    }
    if (args.size() == 3) {
        Send(integer ? kIntFlag : kFlag, number, value);
    } else {
        value = integer ? SaveData->GetGameIntFlag(number) : SaveData->GetGameFlag(number);
    }
    Print(std::format("{} {} = {}", integer ? "int flag" : "flag", number, value));
}

// stat [who] [hp|water|def <n>]
void Stat(const std::vector<std::string_view> &args) {
    const CDngStatusData &status = *SaveData->GetDngStatus();
    std::size_t           at = 1;
    int                   who = args.size() == 1 ? 6 : OwnMember(); // 6: the party
    if (args.size() > 1) {
        const std::string name = Squash(args[1]);
        const auto        found = std::ranges::find_if(kCharaNames, [&](std::string_view c) { return !name.empty() && c.starts_with(name); });
        int               n = -1;
        const bool        number = ParseInt(args[1], n) && n >= 0 && n < 6;
        if (name == "all" || number || found != kCharaNames.end()) {
            who = name == "all" ? 6 : number ? n : static_cast<int>(found - kCharaNames.begin());
            ++at;
        }
    }
    if (args.size() == at) {
        for (int c = 0; c < 6; ++c) {
            if (who == c || (who == 6 && c < std::max<int>(status.party_size, 1))) {
                Print(StatText(c));
            }
        }
        return;
    }
    const std::string word = Lower(args[at]);
    const auto        what = std::ranges::find(kStats, word == "defense" ? std::string_view("def") : std::string_view(word));
    int               value = 0;
    if (args.size() != at + 2 || !ParseInt(args[at + 1], value) || what == kStats.end()) {
        Print("stat [toan..osmond|0-5|all] [hp|water|def <n>]   alone: the party");
        return;
    }
    const int index = static_cast<int>(what - kStats.begin());
    const int top = index == 0 ? 999 : index == 1 ? 9999 : 99;
    if (value < 1 || value > top) {
        Print(std::format("{} must be 1 to {}", *what, top));
        return;
    }
    Send(kStat, who | index << 4, value);
}

// weapon [fix | abs | level <n> | attack|endurance|speed|magic <n>]: the equipped weapon of the character this copy's player is.
void Weapon(const std::vector<std::string_view> &args) {
    const int chara = OwnMember();
    if (args.size() == 1 || WeaponOf(chara) == nullptr) {
        Print(WeaponText(chara));
        return;
    }
    const std::string      word = Lower(args[1]);
    const std::string_view named = word == "repair" ? "fix" : word == "exp" ? "abs" : word == "lv" ? "level" : std::string_view(word);
    const auto             what = std::ranges::find(kWeaponWords, named);
    const int              index = static_cast<int>(what - kWeaponWords.begin());
    int                    value = 0;
    const bool             number = args.size() == 3 && ParseInt(args[2], value) && value >= (index == 2 ? 1 : 0) && value <= (index == 2 ? 99 : 999);
    if (what == kWeaponWords.end() || (index >= 2 && !number)) {
        Print("weapon [fix | abs | level <1-99> | attack|endurance|speed|magic <0-999>]   alone: what it has");
        return;
    }
    Send(kWeapon, chara | index << 4, value);
}

std::string MonsterName(const MONSTOR_MODEL &model) {
    // the lock-on cursor's name: line 3000 + name_no of the floor's message file
    if (const short *codes = DngMes2.buff != nullptr ? FindMessage(DngMes2.buff, 3000 + model.name_no) : nullptr; codes != nullptr) {
        std::string name = dc::text::GameTextDecode(codes);
        std::erase_if(name, [](char c) { return c == '\n' || c == '\r'; });
        if (!Squash(name).empty()) {
            return name;
        }
    }
    return model.model_name[0];
}

// spawn [count] [monster] | list
void Spawn(const std::vector<std::string_view> &args) {
    if (!OnFloor()) {
        return;
    }
    if (!MonstersLoaded()) {
        Print("this floor's monsters aren't loaded right now (an event is using their memory); try again after it");
        return;
    }
    const CMonstorUnit &unit = *NowMonstorUnit;
    const int           models = std::min<int>(unit.model_count, 9);
    if (args.size() == 2 && Lower(args[1]) == "list") {
        std::string line;
        for (int i = 0; i < models; ++i) {
            line += std::format("{}{} ({})", line.empty() ? "" : ",  ", MonsterName(unit.model[i]), unit.model[i].model_name[0]);
        }
        Print(line.empty() ? "this floor has no monsters loaded" : "this floor's monsters: " + line);
        return;
    }
    std::size_t at = 1;
    int         count = 1;
    if (args.size() > at && ParseInt(args[at], count)) {
        ++at;
    }
    if (count < 1 || count > 16) {
        Print("spawn [1-16] [monster]: this floor's monsters beside you (spawn list: which)");
        return;
    }
    const std::string want = args.size() > at ? Squash(Rest(args, at)) : std::string();
    unsigned          kinds = 0;
    for (int i = 0; i < models; ++i) { // no bosses or mimics unasked
        const bool fits = want.empty() ? unit.model[i].kind == MONSTER_KIND_NORMAL
                                       : Squash(MonsterName(unit.model[i])).find(want) != std::string::npos || Squash(unit.model[i].model_name[0]) == want;
        kinds |= fits ? 1u << i : 0u;
    }
    if (kinds == 0) {
        Print("this floor has no such monster (spawn list: which it has)");
        return;
    }
    Send(kSpawn, count, static_cast<int>(kinds));
}

void ListItems(const std::vector<std::string_view> &args) {
    const std::string want = args.size() > 1 ? Squash(Rest(args, 1)) : "";
    int               total = 0;
    std::string       line;
    for (const Item &item : Items()) {
        if ((!want.empty() && Squash(item.name).find(want) == std::string::npos) || ++total > 60) {
            continue;
        }
        const std::string entry = std::format("{} {}", item.id, item.name);
        if (line.size() + entry.size() + 3 > kLineChars) {
            Print(line);
            line.clear();
        }
        line += line.empty() ? entry : "   " + entry;
    }
    if (!line.empty()) {
        Print(line);
    }
    if (total == 0) {
        Print(Items().empty() ? "item names are not loaded yet" : "no item names match");
    } else if (total > 60) {
        Print(std::format("... {} more - narrow it down", total - 60));
    }
}

// ---------------------------------------------------------------- this screen's camera: fov, roll, dof, campos

bool ParseFloat(std::string_view text, float &value) {
    auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return !text.empty() && error == std::errc{} && end == text.data() + text.size();
}

bool ReadNumbers(const std::vector<std::string_view> &args, std::size_t from, float *out) {
    for (std::size_t i = from; i < args.size(); i++) {
        if (!ParseFloat(args[i], out[i - from])) {
            Print(std::format("{}: {} is not a number", args[0], args[i]));
            return false;
        }
    }
    return true;
}

const char *CameraOffNote() {
    return V.camera == 0 ? "   (it shows with freecam or orbit on)" : "";
}

void Fov(const std::vector<std::string_view> &args) {
    float v = V.fov;
    if (args.size() > 2 || (args.size() == 2 && (!ParseFloat(args[1], v) || (v != 0.0f && (v < 5.0f || v > 150.0f))))) {
        Print("fov [degrees across, 5-150; 0: the game's]");
        return;
    }
    V.fov = v;
    Print((v > 0.0f ? std::format("fov {:.0f}", v) : std::string("fov: the game's")) + CameraOffNote());
}

void Roll(const std::vector<std::string_view> &args) {
    float v = V.roll * kDegrees;
    if (args.size() > 2 || (args.size() == 2 && !ParseFloat(args[1], v))) {
        Print("roll [degrees]");
        return;
    }
    V.roll = v / kDegrees;
    Print(std::format("roll {:.0f}{}", v, CameraOffNote()));
}

void Dof(const std::vector<std::string_view> &args) {
    const std::string how = args.size() >= 2 ? Lower(args[1]) : std::string();
    float             v[3] = {0.0f, 0.0f, static_cast<float>(V.dof_strength)};
    if (how == "off" && args.size() == 2) {
        V.dof_near = 0.0f;
    } else if (how == "auto" && args.size() <= 3) {
        if (args.size() == 3 && !ReadNumbers(args, 2, &v[2])) {
            return;
        }
        V.dof_near = -1.0f;
    } else if (args.size() >= 2 && args.size() <= 4) {
        if (!ReadNumbers(args, 1, v)) {
            return;
        }
        V.dof_near = std::max(v[0], 1.0f);
        V.dof_far = args.size() >= 3 && v[1] > v[0] ? v[1] : V.dof_near * 2.5f;
    } else if (args.size() != 1) {
        Print("dof <distance> [far distance] [strength 1-4]   dof auto [strength]   dof off");
        return;
    }
    V.dof_strength = std::clamp(static_cast<int>(v[2]), 1, 4);
    Print((V.dof_near == 0.0f  ? std::string("depth of field off")
           : V.dof_near < 0.0f ? std::format("depth of field on the player, strength {}", V.dof_strength)
                               : std::format("depth of field: blur beyond {:.0f}, more beyond {:.0f}, strength {}", V.dof_near, V.dof_far, V.dof_strength)) +
          CameraOffNote());
}

// campos: where the camera is, as a command that comes back to it; campos x z height yaw pitch [roll] [fov]: go there.
void CamPos(const std::vector<std::string_view> &args) {
    if (args.size() == 1) {
        Print(V.camera == 0 ? std::string("campos: turn freecam or orbit on first, or give x z height yaw pitch [roll] [fov]")
                            : std::format("campos {:.1f} {:.1f} {:.1f} {:.1f} {:.1f} {:.1f} {:.1f}", V.eye[0], V.eye[2], V.eye[1], V.yaw * kDegrees,
                                          V.pitch * kDegrees, V.roll * kDegrees, V.fov));
        return;
    }
    float v[7] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, V.roll * kDegrees, V.fov};
    if (args.size() < 6 || args.size() > 8 || !InPlay()) {
        Print("campos [x z height yaw pitch [roll] [fov]]   (degrees; alone: where the camera is)");
        return;
    }
    if (!ReadNumbers(args, 1, v)) {
        return;
    }
    V.camera = 1;
    V.start = false;
    V.place = MapKey();
    V.moved = C.frames - 1; // (drawn from here at the next frame, not from the game's view)
    V.eye[0] = v[0], V.eye[1] = v[2], V.eye[2] = v[1];
    V.yaw = V.yaw_to = v[3] / kDegrees;
    V.pitch = V.pitch_to = std::clamp(v[4] / kDegrees, -1.5f, 1.5f);
    V.roll = v[5] / kDegrees;
    V.fov = v[6] == 0.0f ? 0.0f : std::clamp(v[6], 5.0f, 150.0f);
    std::fill_n(V.velocity, 3, 0.0f);
    Print(std::format("free camera at {:.0f} {:.0f}, height {:.0f} (freecam or Esc: off)", v[0], v[1], v[2]));
    C.open = false;
}

// give [player|all] <item> [count]
void GiveCommand(const std::vector<std::string_view> &args) {
    if (args.size() < 2) {
        Print("give [player|all] <item> [count]: e.g. give all fruit of eden 2, give 2 antidote drink (Tab fills names)");
        return;
    }
    if (!Admin()) {
        return;
    }
    std::size_t from = 1;
    int         who = Self();
    std::string why;
    if (Lower(args[1]) == "all") {
        who = 0, from = 2;
    } else if (args.size() > 2) { // a player first, if the first word names one (and is not the whole item)
        std::string ignore;
        if (const int p = FindPlayer(args[1], ignore); p != 0) {
            const Item *whole = FindItem(Rest(args, 1), ignore);
            if (whole == nullptr) {
                who = p, from = 2;
            }
        }
    }
    int  count = 1;
    auto end = args.size();
    if (end - from >= 2 && ParseInt(args.back(), count)) {
        --end;
    } else {
        count = 1;
    }
    if (from >= end || count < 1 || count > 99) {
        Print("give [player|all] <item> [1-99]");
        return;
    }
    const std::string_view text(args[from].data(), args[end - 1].data() + args[end - 1].size() - args[from].data());
    const Item            *item = FindItem(text, why);
    if (item == nullptr) {
        Print(why);
        return;
    }
    if (!Reaches(who)) {
        return;
    }
    NetCommand command;
    command.kind = kCmdDevTools;
    command.a = kGive;
    command.b = static_cast<std::uint16_t>(item->id);
    command.c = static_cast<std::uint32_t>(who) | static_cast<std::uint32_t>(count) << 8;
    NetplayQueueCommand(command);
}

// gold [player|all] <amount>
void GoldCommand(const std::vector<std::string_view> &args) {
    int amount = 0;
    if (args.size() < 2 || !ParseInt(args.back(), amount) || amount < 0 || amount > 65535) {
        Print("gold [player|all] <0-65535>: sets a purse (player 1's is the party's money)");
        return;
    }
    if (!Admin()) {
        return;
    }
    int who = Self();
    if (args.size() > 2) {
        std::string why;
        who = Lower(args[1]) == "all" ? 0 : FindPlayer(std::string_view(args[1].data(), args[args.size() - 2].data() + args[args.size() - 2].size() - args[1].data()), why);
        if (who < 0 || (who == 0 && Lower(args[1]) != "all")) {
            Print(why);
            return;
        }
    }
    if (Reaches(who)) {
        Send(kGold, who, amount);
    }
}

void Answer(bool yes, const std::vector<std::string_view> &args) {
    if (!Linked(yes ? "tpaccept" : "tpdeny")) {
        return;
    }
    int asker = C.last_asker;
    if (args.size() > 1) {
        std::string why;
        asker = FindPlayer(Rest(args, 1), why);
        if (asker == 0) {
            Print(why);
            return;
        }
    }
    if (asker < 1 || asker > coop::kMaxPlayers || C.asks[asker] == 0) {
        Print("nobody has asked you for a teleport");
        return;
    }
    if (C.frames - C.ask_frame[asker] > kAskFrames) {
        C.asks[asker] = 0;
        Print(std::format("{}'s ask has run out (asks last a minute): they can ask again", Name(asker)));
        return;
    }
    Send(yes ? kAccept : kDeny, asker, yes ? C.asks[asker] : 0);
    Print(std::format("{} {}", yes ? "said yes to" : "said no to", Name(asker)));
    C.asks[asker] = 0;
    if (asker == C.last_asker) {
        C.last_asker = 0;
    }
}

void Players() {
    if (!NetplayConfigured()) {
        Print("not in a co-op game: just you");
        return;
    }
    for (int p = 1; p <= coop::kMaxPlayers; ++p) {
        if (InGame(p)) {
            Print(std::format("{}  {}{}   {}", p, Name(p), p == Seat() ? " (you)" : "", PlaceOf(p)));
        }
    }
}

void Where() {
    std::string line = std::format("mode {}, map {}", mode, MapNo);
    if (float at[4]; coop::PosOf(coop::PlayerFromWire(Self()), at)) { // (not linked: this copy's player 1)
        line += std::format(", you stand at {:.0f} {:.0f} {:.0f}", at[0], at[1], at[2]);
    }
    if (SaveData != nullptr) {
        line += mode == GAME_MODE_DUNGEON ? std::format(", floor {}", SaveData->GetDngStatus()->cur_floor + 1) : std::string();
        line += std::format(", story counter {}", SaveData->GetGameIntFlag(0));
    }
    Print(line + (!Alone() ? std::format(", player {} of a co-op game", Me()) : std::string(" (on your own here)")));
}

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
    return lower != "grave" && lower != "escape" && InputScancodeFromName(key) >= 0;
}

void BindCommand(const std::vector<std::string_view> &args, bool unbind) {
    if (args.size() == 1 && !unbind) {
        for (const Bind &bind : C.binds) {
            Print(std::format("{} = {}", bind.key, bind.command));
        }
        Print(C.binds.empty() ? "no keys bound: bind <key> <command>, e.g. bind F6 tpaccept" : "unbind <key> takes one off");
        return;
    }
    if (args.size() < (unbind ? 2u : 3u) || !KeyName(args[1])) {
        Print(unbind ? "unbind <key>" : "bind <key> <command>  (keys by name: F5, K, Keypad 1 ...; not ` or Esc)");
        return;
    }
    const std::string key = Lower(args[1]);
    std::erase_if(C.binds, [&](const Bind &bind) { return Lower(bind.key) == key; });
    if (unbind) {
        Print(std::format("{} unbound", args[1]));
        return;
    }
    C.binds.push_back({std::string(args[1]), std::string(Rest(args, 2)), InputBindSourceHeld(args[1])});
    Print(std::format("{} runs: {}", args[1], Rest(args, 2)));
}

void SaveBinds() {
    std::ofstream file(kBindsFile, std::ios::trunc);
    file << "# Dev Tools console binds (bind / unbind keep this file)\n";
    for (const Bind &bind : C.binds) {
        file << bind.key << '\t' << bind.command << '\n';
    }
}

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

struct Usage {
    std::string_view names;
    std::string_view text;
};

constexpr std::array<Usage, 48> kUsage = {{
    {"help ?", "help [command]: every command, or how one works"},
    {"players who", "players: who is in the game, their number and where they are"},
    {"where", "where: your map and where you stand"},
    {"tpa", "tpa <player>: ask to teleport to them; they answer tpaccept or tpdeny within a minute"},
    {"tpahere", "tpahere <player>: ask them to come to you"},
    {"tpaccept", "tpaccept [player]: yes to the last ask (or that player's); Tab offers who asked"},
    {"tpdeny", "tpdeny [player]: no to the last ask (or that player's)"},
    {"tp", "tp <player>: go to them at once; one in another place: warps you to their town or their dungeon's floor list"},
    {"tphere", "tphere <player>: bring them to you at once"},
    {"tpall", "tpall: everyone on your map comes to you"},
    {"give", "give [player|all] <item> [count]: bag items go to that player's own bag"},
    {"heal", "heal: everyone's life and water full, ailments cured"},
    {"gold", "gold [player|all] <0-65535>: sets purses (player 1's is the party's money)"},
    {"kill", "kill: on a floor: every monster falls the game's way as it comes near"},
    {"weather", "weather [clear|cloudy|fog|drizzle|rain|storm|snow|blizzard|sand|auto]: everyone's weather"},
    {"season", "season [spring|summer|autumn|winter|auto]: everyone's season (textures on the next map)"},
    {"day", "day [0-99999]: the Adventure Day (alone: shows it), everyone's"},
    {"god regen", "god: everyone's life and water stay full until god again"},
    {"map", "map: on a floor: its map, chests and monsters show for everyone"},
    {"freecam flycam", "freecam: your screen's camera flies free (WASD, Space/C up/down, mouse or arrows look, wheel speed, Shift fast); again or Esc: off"},
    {"orbit", "orbit: your screen's camera circles you (A/D round, W/S nearer/farther, Space/C up/down, mouse or arrows); again or Esc: off"},
    {"noclip", "noclip: you fly through anything the way your camera looks (WASD, Space/C up/down, Shift fast), seen by everyone; again or Esc: off"},
    {"fly", "fly: noclip by another name"},
    {"warp goto", "warp <place> [floor]: you go to a town or a dungeon's floor list, your friends stay (warp wiseowl 8: its list open to floor 8)"},
    {"unlock reach", "unlock <dungeon> <floor>: its floor list open down to there, for everyone here"},
    {"story", "story <1-6>: what the chapters before that one give: story flags, party, earlier floors (towns notice when you come back)"},
    {"atla", "atla <town 0-6> <n,n,...>: gives a town's Atla (40-167 as the game numbers them)"},
    {"flag", "flag <0-8191> [0|1]: reads or sets a story flag"},
    {"intflag", "intflag <0-31> [value]: reads or sets a story number (0 is the story counter)"},
    {"pos", "pos <x> <z> [facing degrees]: puts you there, on the ground (where shows your spot)"},
    {"key", "key: on a floor: the gate key a monster carries is yours"},
    {"spawn", "spawn [1-16] [monster]: this floor's monsters beside you (spawn list: which)"},
    {"ai", "ai: on a floor: the monsters stand still for everyone; again: they move"},
    {"stat", "stat [toan..osmond|0-5|all] [hp|water|def <n>]: shows or sets them"},
    {"weapon", "weapon [fix | abs | level <n> | attack|endurance|speed|magic <n>]: your character's equipped weapon"},
    {"items", "items [part of a name]: the items give knows, with their numbers"},
    {"fov", "fov [5-150|0]: how wide your freecam or orbit sees (0: the game's)"},
    {"roll", "roll [degrees]: tilts your freecam or orbit"},
    {"dof", "dof <distance> [far] [strength 1-4] | auto | off: blur behind that distance on your freecam or orbit"},
    {"smooth hud campos photo", "smooth: the camera eases (for recording)   hud: hides or shows it   campos: the camera's spot, to come back to   photo: freecam, HUD hidden"},
    {"exec", "exec <file>: runs its commands, one a line (# comments, wait N); dev_autoexec.txt runs at the start"},
    {"echo", "echo <text>: prints it"},
    {"bind binds", "bind <key> <command>: the key runs it with the console shut (e.g. bind F6 tpaccept); kept in dev_binds.txt"},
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
        Print(usage != nullptr ? usage->text : std::format("no command \"{}\" - help alone lists them", args[1]));
        return;
    }
    Print("` or Esc closes.   Tab fills in commands and names.   Up / Down: earlier commands.   help <command>: one in full   (co-op)");
    Print("players               who is in the game, and where      where   your map and spot");
    Print("tpa <player>          ask to teleport to them           tpahere <player>   ask them to come to you");
    Print("tpaccept [player]     yes to the last ask (or theirs)   tpdeny [player]    no");
    Print("tp <player>  tphere <player>  tpall   at once, no asking");
    Print("give [player|all] <item> [n]   heal   gold [player|all] <n>   kill   weather <kind>   season <name>   day <n>   god   map");
    Print("warp <place> [floor]   you go, friends stay   unlock <dungeon> <floor>   story <1-6>   atla <town> <n,n>   flag <n> [0|1]   intflag <n> [v]");
    Print("pos <x> <z>   key   spawn [n] [monster]   ai   stat [who] [hp|water|def <n>]   weapon [fix|abs|level <n>|...]   items [name]");
    Print("                      (with friends on your map: on every PC at once; on your own: in your world)");
    Print("freecam   orbit       your own screen's camera (nobody else sees it)   noclip   fly through walls (everyone sees you)");
    Print("fov <deg>   roll <deg>   dof <distance>   smooth   campos   hud   photo   for freecam and orbit");
    Print("exec <file>   run a file of commands (dev_autoexec.txt runs at start)   echo <text>   clear");
    Print("bind <key> <command>   the key runs it with the console shut (bind alone: list)   unbind <key>");
    Print("tp to a friend in another place warps you there. Tab fills places for warp and unlock.");
}

constexpr std::array<std::string_view, 52> kCommands = {"help", "players", "where", "tp", "tphere", "tpall", "tpa", "tpahere", "tpaccept", "tpdeny",
                                                        "give", "heal", "gold", "kill", "weather", "season", "day", "god", "regen", "map",
                                                        "freecam", "orbit", "noclip", "fly", "warp", "unlock", "story", "atla", "flag", "intflag",
                                                        "pos", "key", "spawn", "ai", "stat", "weapon", "items", "fov", "roll", "dof", "smooth", "hud",
                                                        "campos", "photo",
                                                        "exec", "echo", "bind", "unbind", "clear", "close", "?", "exit"};
constexpr std::size_t kTabCommands = kCommands.size() - 2; // (not "?" and "exit")
void Execute(std::string_view line) {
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
    } else if (command == "players" || command == "who") {
        Players();
    } else if (command == "where") {
        Where();
    } else if (command == "tp" || command == "tphere" || command == "tpa" || command == "tpahere") {
        Teleport(command, args);
    } else if (command == "tpaccept" || command == "tpdeny") {
        Answer(command == "tpaccept", args);
    } else if (command == "tpall") {
        if (Linked("tpall")) {
            Send(kBringAll, 0);
            Print("bringing everyone on your map...");
        }
    } else if (command == "give") {
        GiveCommand(args);
    } else if (command == "heal") {
        if (Admin()) {
            Send(kHeal, 0);
        }
    } else if (command == "gold" || command == "gilda" || command == "money") {
        GoldCommand(args);
    } else if (command == "pos") { // this copy's player to x z [facing degrees: player 1's, in a town]
        int x = 0, z = 0, facing = 0;
        const auto num = [](std::string_view s, int &out) { return std::from_chars(s.data(), s.data() + s.size(), out).ec == std::errc{}; };
        if (args.size() < 3 || !num(args[1], x) || !num(args[2], z) || (args.size() >= 4 && !num(args[3], facing))) {
            Print("pos <x> <z> [facing degrees]: whole numbers");
        } else if (Admin()) {
            Send(kPos, std::clamp(x, -32767, 32767) + 32768, (std::clamp(z, -32767, 32767) + 32768) | ((((facing % 360) + 360) % 360) << 16));
        }
    } else if (command == "kill" || command == "killall") {
        if (Admin()) {
            Send(kKill, 0);
        }
    } else if (command == "weather" || command == "season") {
        const bool weather = command == "weather";
        const std::string want = args.size() == 2 ? (Lower(args[1]) == "fall" ? std::string("autumn") : Lower(args[1])) : std::string();
        const auto       &names = weather ? std::span<const std::string_view>(kWeathers) : std::span<const std::string_view>(kSeasons);
        const auto        found = std::ranges::find(names, want);
        if (found == names.end()) {
            Print(weather ? "weather [clear|cloudy|fog|drizzle|rain|storm|snow|blizzard|sand|auto]: everyone's (sand only in Muska Lacka)"
                          : "season [spring|summer|autumn|winter|auto]: everyone's (a town's textures change on the next map)");
        } else if (Admin()) {
            const int index = static_cast<int>(found - names.begin());
            (weather ? C.weather_held : C.season_held) = index + 1 == static_cast<int>(names.size()) ? -1 : index;
            Send(weather ? kWeather : kSeason, 0, index);
            Print(want == "auto" ? std::format("{}: back to the {}", command, weather ? "forecast" : "calendar") : std::format("{} held: {}", command, want));
        }
    } else if (command == "day") {
        int day = 0;
        if (args.size() == 1 && SaveData != nullptr) {
            Print(std::format("Adventure Day {}", SaveData->GetDay()));
        } else if (args.size() != 2 || !ParseInt(args[1], day) || day < 0 || day > 99999) {
            Print("day [0-99999]: the Adventure Day, everyone's");
        } else if (Admin()) {
            Send(kDay, 0, day);
        }
    } else if (command == "god" || command == "regen") {
        if (Admin()) {
            C.regen = !C.regen;
            Print(C.regen ? "regen on: everyone's life and water stay full (again: off)" : "regen off");
        }
    } else if (command == "map") {
        if (Admin()) {
            Send(kMap, 0);
        }
    } else if (command == "freecam" || command == "flycam" || command == "orbit") {
        CameraCommand(command == "orbit" ? 2 : 1);
    } else if (command == "warp" || command == "goto") {
        Warp(args);
    } else if (command == "unlock" || command == "reach") {
        if (Admin()) {
            UnlockFloor(args);
        }
    } else if (command == "story") {
        int chapter = 0;
        if (args.size() != 2 || !ParseInt(args[1], chapter) || chapter < 1 || chapter > 6) {
            Print("story <1-6>");
        } else if (Admin()) {
            Send(kStory, chapter);
            Print(std::format("the game now has what the chapters before chapter {} give (leave the area and come back for towns to notice)", chapter));
        }
    } else if (command == "atla") {
        if (Admin()) {
            Atla(args);
        }
    } else if (command == "flag" || command == "intflag") {
        if (Admin()) {
            Flag(args, command == "intflag");
        }
    } else if (command == "key") {
        if (Admin() && OnFloor()) {
            Send(kKey, 0);
        }
    } else if (command == "spawn") {
        Spawn(args);
    } else if (command == "ai") {
        if (Admin() && (C.hold_monsters || OnFloor())) {
            C.hold_monsters = !C.hold_monsters;
            Send(kAi, C.hold_monsters ? 1 : 0);
            Print(C.hold_monsters ? "ai off: the monsters stand still (ai again: on)" : "ai on: the monsters move again");
        }
    } else if (command == "stat") {
        if (Admin()) {
            Stat(args);
        }
    } else if (command == "weapon") {
        if (Admin()) {
            Weapon(args);
        }
    } else if (command == "items") {
        ListItems(args);
    } else if (command == "fov") {
        Fov(args);
    } else if (command == "roll") {
        Roll(args);
    } else if (command == "dof") {
        Dof(args);
    } else if (command == "smooth") {
        V.smooth = !V.smooth;
        Print(V.smooth ? "smooth: the camera eases in and out (for recording)" : "smooth off");
    } else if (command == "campos") {
        CamPos(args);
    } else if (command == "hud") {
        V.hud_hidden = !V.hud_hidden;
        Print(V.hud_hidden ? "HUD hidden on your screen (hud again or Esc with the console shut: back)" : "HUD shown");
    } else if (command == "photo") {
        if (V.camera != 1) {
            CameraCommand(1);
        }
        V.hud_hidden = V.camera == 1;
    } else if (command == "freeze" || command == "pause" || command == "slowmo" || command == "slow" || command == "speed" || command == "flypose") {
        Print(std::format("{} stays single player: in co-op every PC runs on one clock. ai stops the monsters; photo is a free camera without the HUD", command));
    } else if (command == "noclip" || command == "fly") {
        NoclipCommand();
    } else if (command == "exec") {
        if (args.size() < 2) {
            Print(std::format("exec <file>: paths start in {}", std::filesystem::current_path().string()));
        } else {
            ExecFile(std::string(Rest(args, 1)), false);
        }
    } else if (command == "echo") {
        Print(Rest(args, 1));
    } else if (command == "bind" || command == "binds") {
        BindCommand(args, false);
        SaveBinds();
    } else if (command == "unbind") {
        BindCommand(args, true);
        SaveBinds();
    } else {
        Print(std::format("unknown command \"{}\" - type help", args[0]));
    }
}

void Run(std::string_view line) {
    C.scroll = 0;
    Print(std::format("> {}", line));
    Execute(line);
}

// ---------------------------------------------------------------- Tab

struct Fill {
    std::string              head;
    std::string              typed;
    std::vector<std::string> choices;
};

bool StartsWithNoCase(std::string_view text, std::string_view start) {
    return text.size() >= start.size() && std::ranges::equal(text.substr(0, start.size()), start, [](unsigned char a, unsigned char b) {
               return std::tolower(a) == std::tolower(b);
           });
}

Fill Choices(const std::string &input) {
    Fill fill;
    const std::size_t start = input.find_first_not_of(" \t");
    if (start == std::string::npos) {
        return fill;
    }
    std::vector<std::string> pool;
    const std::size_t gap = input.find_first_of(" \t", start);
    if (gap == std::string::npos) {
        fill.head = input.substr(0, start);
        fill.typed = input.substr(start);
        for (std::size_t i = 0; i < kTabCommands; ++i) {
            pool.emplace_back(kCommands[i]);
        }
    } else {
        const std::string command = Lower(std::string_view(input).substr(start, gap - start));
        const std::size_t arg = std::min(input.find_first_not_of(" \t", gap), input.size());
        fill.head = input.substr(0, arg);
        fill.typed = input.substr(arg); // (a name may have spaces: the rest of the line)
        if (command == "tp" || command == "tphere" || command == "tpa" || command == "tpahere") {
            pool = OtherNames();
        } else if (command == "tpaccept" || command == "tpdeny") { // who asked, and still may
            for (int p = 1; p <= coop::kMaxPlayers; ++p) {
                if (C.asks[p] != 0 && C.frames - C.ask_frame[p] <= kAskFrames && InGame(p)) {
                    pool.push_back(Name(p));
                }
            }
        } else if (command == "help" || command == "?") {
            for (std::size_t i = 0; i < kTabCommands; ++i) {
                pool.emplace_back(kCommands[i]);
            }
            pool.emplace_back("keys");
        } else if (command == "warp" || command == "goto" || command == "unlock" || command == "reach") {
            for (const Place &place : kPlaces) {
                if (place.floors > 0 || command == "warp" || command == "goto") {
                    pool.emplace_back(place.name);
                }
            }
        } else if (command == "spawn" && MonstersLoaded()) {
            for (int i = 0; i < NowMonstorUnit->model_count && i < 9; ++i) {
                pool.push_back(MonsterName(NowMonstorUnit->model[i]));
            }
            pool.emplace_back("list");
        } else if (command == "stat") {
            pool.assign(kCharaNames.begin(), kCharaNames.end());
            pool.emplace_back("all");
        } else if (command == "weapon") {
            pool.assign(kWeaponWords.begin(), kWeaponWords.end());
        } else if (command == "give" || command == "gold") {
            if (fill.typed.find_first_of(" \t") == std::string::npos) { // the first word: a player, all, or (give) an item
                pool = OtherNames();
                pool.emplace_back("all");
            }
            if (command == "give" && !fill.typed.empty()) {
                for (const Item &item : Items()) {
                    pool.push_back(item.name);
                }
            }
        } else {
            return fill;
        }
    }
    for (const std::string &name : pool) {
        if (StartsWithNoCase(name, fill.typed) && std::ranges::find(fill.choices, name) == fill.choices.end()) {
            fill.choices.push_back(name);
        }
    }
    return fill;
}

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

std::string Ghost(const Fill &fill) {
    if (fill.choices.empty()) {
        return {};
    }
    const std::string &first = fill.choices.front();
    return fill.choices.size() == 1 ? first.substr(fill.typed.size()) + " " : first.substr(fill.typed.size(), CommonStart(fill) - fill.typed.size());
}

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

void AutoFill() {
    const Fill fill = Choices(C.input);
    if (fill.choices.empty()) {
        return;
    }
    const std::size_t common = CommonStart(fill);
    if (fill.choices.size() == 1) {
        SetInput(fill.head + fill.choices.front() + " ");
    } else if (common > fill.typed.size()) {
        SetInput(fill.head + fill.choices.front().substr(0, common));
    } else {
        std::string line;
        for (const std::string &choice : fill.choices) {
            line += line.empty() ? choice : "   " + choice;
        }
        Print(line);
    }
    C.input.resize(std::min(C.input.size(), kInputChars));
    C.cursor = std::min(C.cursor, C.input.size());
    C.history_at = C.history.size();
    std::fprintf(stderr, "console: Tab -> %s\n", C.input.c_str()); // (scripted tests)
}

// ---------------------------------------------------------------- frame

bool Edge(const char *key, bool &was) {
    const bool now = InputBindSourceHeld(key);
    const bool edge = now && !was;
    was = now;
    return edge;
}

void Open() {
    C.open = true;
    InputSetTextEntry(true);
    InputTakeText();
    if (C.log.empty()) {
        Print("Dev Tools console (co-op) - type help");
    }
}

void Close() {
    C.open = false;
    C.hold = true;
    SetInput({});
    C.scroll = 0;
    C.history_at = C.history.size();
    InputSetTextEntry(false);
}

bool InPlay() {
    return mode == GAME_MODE_EDIT || mode == GAME_MODE_DUNGEON;
}

} // namespace

void CoopConsoleStep() {
    ++C.frames;
    // Modded co-op 0.3.1.15: the held switches again for a joiner (the mods' switches are each game's own, not in its state), and god:
    // whoever set them sends them
    if (g_warp.map >= 0 && (MapNo != g_warp.from || (mode == GAME_MODE_DUNGEON && gameTask == GAME_TASK_PLAY))) {
        g_warp.map = -1; // gone, or (on a floor) this copy stayed
    }
    if (SaveData != nullptr && InPlay() && (Alone() || CoopWorldsTogether())) {
        if (C.frames % 600 == 0 && C.weather_held >= 0) {
            Send(kWeather, 0, C.weather_held);
        }
        if (C.frames % 600 == 300 && C.season_held >= 0) {
            Send(kSeason, 0, C.season_held);
        }
        if (C.regen && C.frames % 20 == 0) {
            Send(kRegen, 0);
        }
        if (C.hold_monsters && C.frames % 10 == 0 && mode == GAME_MODE_DUNGEON) { // (the game lets them go at many a task's end)
            Send(kAi, 1);
        }
    }
    if (C.notice_frames > 0) {
        --C.notice_frames;
    }
    if (InPlay() && !C.started) {
        C.started = true;
        if (const char *exec = std::getenv("DC_CONSOLE_EXEC"); exec != nullptr) {
            C.exec_rest = exec;
        }
        ReadFiles(); // the last run's binds and typed commands
        ExecFile("dev_autoexec.txt", true);
    }
    if (C.exec_wait > 0) {
        --C.exec_wait;
    }
    while (InPlay() && C.exec_wait == 0 && !C.exec_rest.empty()) { // "a; wait 60; b": b runs 60 frames later
        const std::size_t end = C.exec_rest.find(';');
        const std::string one = C.exec_rest.substr(0, end);
        C.exec_rest.erase(0, end == std::string::npos ? end : end + 1);
        const std::vector<std::string_view> words = Words(one);
        int frames = 0;
        if (words.size() == 2 && Lower(words[0]) == "wait" && ParseInt(words[1], frames) && frames > 0) {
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
            Run(Rest(words, 0));
        }
    }
    for (Bind &bind : C.binds) {
        if (Edge(bind.key.c_str(), bind.was) && !C.open && InPlay()) {
            Run(bind.command);
        }
    }
    const bool grave = Edge("Grave", C.grave_was);
    const bool escape = Edge("Escape", C.escape_was);
    if (C.hold && !InputBindSourceHeld("Grave") && !InputBindSourceHeld("Escape") && !InputBindSourceHeld("Return")) {
        C.hold = false;
    }
    NoclipStep();
    if (!C.open) {
        if (escape && (V.camera != 0 || V.noclip || V.hud_hidden)) {
            V.camera = 0;
            V.hud_hidden = false;
            NoclipOff();
            Notice("back to the game: free camera and noclip off");
        }
        if (grave && InPlay()) {
            Open();
        }
        return;
    }
    if (grave || escape || !InPlay()) {
        Close();
        return;
    }
    InputSetTextEntry(true);
    for (const char c : InputTakeText()) {
        if (c == '`' || c == '~') {
            continue;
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
                Run(line);
            }
            C.history_at = C.history.size();
            if (!C.open) {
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
    const std::size_t older = C.log.size() > kShownLines ? C.log.size() - kShownLines : 0;
    if (Repeat("Home", C.home_held)) {
        ctrl ? void(C.scroll = older) : void(C.cursor = 0);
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

void CoopConsoleDraw() {
    if (V.projection != 0.0f) { // fov: the game's own back after the frame
        MGSetProjection(std::exchange(V.projection, 0.0f));
    }
    if (!C.open) {
        if (C.notice_frames > 0 && InPlay()) {
            // centred under the top HUD (its portrait, life bar and the co-op name tags sit at the top left)
            const int alpha = std::min(0x80, C.notice_frames * 4);
            ui::Label  text(C.notice, ui::ColorWhite, ui::Alignment::Left, true, 0.7f);
            const int  width = text.GetWidth();
            const int  x = std::max(4, (640 - width) / 2);
            ui::TrackerWindow::DrawDark(x - 12, 84, width + 24, 44, alpha * 3 / 2);
            text.Draw(x, 96, alpha);
        }
        return;
    }
    constexpr int   kX = 8;
    constexpr int   kY = 8;
    constexpr int   kStep = 18;
    constexpr float kScale = 0.62f;
    constexpr int   kPlate = static_cast<int>(kShownLines + 2) * kStep + 26;
    // DrawDark (HelpBox) draws each 16 of the height asked for as 22, past its 44 of top and bottom.
    ui::TrackerWindow::DrawDark(kX, kY, 624, 44 + (kPlate - 44) * 16 / 22, 0xC0);
    const std::size_t newest = C.log.size() - std::min(C.scroll, C.log.size());
    const std::size_t first = newest > kShownLines ? newest - kShownLines : 0;
    int y = kY + 6;
    for (std::size_t i = first; i < newest; ++i, y += kStep) {
        const bool typed = C.log[i].starts_with("> ");
        ui::Label(C.log[i], typed ? ui::ColorYellow : ui::ColorWhite, ui::Alignment::Left, true, kScale).Draw(kX + 10, y);
    }
    y = kY + 6 + static_cast<int>(kShownLines) * kStep + 4;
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
    if ((C.frames / 30) % 2 == 0) {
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

bool CoopConsoleHoldsPad() {
    return C.open || C.hold || (V.camera != 0 && InPlay());
}

bool CoopConsoleNoclip() {
    return V.noclip && InPlay();
}

bool CoopConsoleMouse(float dx, float dy, float wheel) {
    if (V.camera == 0 || C.open || !InPlay()) {
        return false;
    }
    V.mouse_x += dx;
    V.mouse_y += dy;
    V.wheel += wheel;
    return true;
}

void CoopConsoleTownView(float (*view)[4], float *eye) {
    V.look_yaw = std::atan2(view[0][2], view[2][2]); // (the drawn look: noclip goes along it)
    if (V.camera == 0 || mode != GAME_MODE_EDIT) {
        return;
    }
    const float look[3] = {view[0][2], view[1][2], view[2][2]};
    float       centre[3] = {eye[0] + look[0] * 60.0f, eye[1] + look[1] * 60.0f, eye[2] + look[2] * 60.0f};
    OwnPlace(centre);
    CameraMove(eye, look, centre);
    Camera().GetCameraMatrix(view);
    Camera().GetPos(eye);
    V.town_drawn = C.frames;
    CoopDevTownViewDrawn(); // the tick's view back after the frame (CoopTownViewEnd)
}

dc::game::CCamera *CoopConsoleDrawnCamera() {
    return V.camera != 0 && mode == GAME_MODE_EDIT && V.town_drawn == C.frames ? &Camera() : nullptr;
}

dc::game::CCameraFollow *CoopConsoleFloorCamera(dc::game::CCameraFollow *shown) {
    if (shown == nullptr) {
        return nullptr;
    }
    float pos[4], dir[4];
    shown->GetPos(pos);
    shown->GetDir(dir);
    V.look_yaw = std::atan2(dir[0], dir[2]);
    if (V.camera == 0 || mode != GAME_MODE_DUNGEON) {
        return nullptr;
    }
    const float length = std::max(1e-4f, std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]));
    const float look[3] = {dir[0] / length, dir[1] / length, dir[2] / length};
    float       centre[4];
    shown->GetRef(centre);
    OwnPlace(centre);
    CameraMove(pos, look, centre);
    return &Camera();
}

int CoopConsoleTownWarp() {
    if (g_warp.map < 0 || mode != GAME_MODE_EDIT || MapNo != g_warp.from || EdInteriorFlag != 0) {
        return -1;
    }
    if (!Alone() && g_warp.player >= 2) {
        CoopWorldsTownEventBy(g_warp.player);
    }
    std::fprintf(stderr, "console: warp: player %d leaves town for map %d\n", g_warp.player, g_warp.map);
    return std::exchange(g_warp.map, -1);
}

bool CoopConsoleRoomOut() {
    if (g_warp.map < 0 || mode != GAME_MODE_EDIT || MapNo != g_warp.from || EdInteriorFlag == 0) {
        return false;
    }
    SetInteriorOutFlag(1);
    return true;
}

int CoopConsoleExitMap() {
    return g_warp.map >= 0 && mode == GAME_MODE_DUNGEON && gameTask != GAME_TASK_PLAY ? g_warp.map : -1;
}

bool CoopConsoleHidesHud() {
    return V.hud_hidden;
}

bool CoopConsoleDepthOfField() {
    if (V.camera == 0 || V.dof_near == 0.0f) {
        return false;
    }
    float near = V.dof_near;
    float far = V.dof_far;
    if (near < 0.0f) { // on the player: sharp to just past them
        float at[3];
        near = (OwnPlace(at) ? std::hypot(at[0] - V.eye[0], at[1] - V.eye[1], at[2] - V.eye[2]) : V.distance) + 15.0f;
        far = near + 250.0f;
    }
    constexpr std::array<int, 4> kAlpha = {0x20, 0x40, 0x60, 0x80};
    float                        focus[4] = {near, far, 0.0f, 0.0f};
    dc::game::DepthOfField(focus, 2, kAlpha[static_cast<std::size_t>(std::clamp(V.dof_strength, 1, 4) - 1)], 0);
    return true;
}

} // namespace devtools
