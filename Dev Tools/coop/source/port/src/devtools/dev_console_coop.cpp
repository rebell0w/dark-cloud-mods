// Dev Tools mod, co-op build: the ` console in Dark Cloud Co-op. See dev_console_coop.hpp.
//
// What it does here: help, where, players (who is in the game and where), tp / tphere / tpall, tpa / tpahere (an ask the other
// player answers with tpaccept / tpdeny), Tab fills commands and the players' names, Up / Down the earlier lines, exec <file>, bind
// <key> <command> (kept in dev_binds.txt), echo; dev_autoexec.txt runs at the start. Asks run out after a minute. give / heal / gold /
// kill / weather / season / day / god / map (anyone's, nobody apart) and noclip go through the lockstep as commands, so every copy
// changes its world alike on the same tick; none needs debug_mode. freecam / orbit are this copy's drawing alone (the step never reads
// them). The other single-player world commands (warp, freeze ...) would change one copy's world alone and part the copies: here they
// only say so.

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
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "camerafollow.hpp"
#include "coop/coop_actor.hpp" // kMaxPlayers
#include "coop/coop_inventory.hpp" // each player's own bag and purse
#include "coop/coop_player.hpp"
#include "coop/coop_whereis.hpp"
#include "coop/coop_worlds.hpp"
#include "coop/netplay.hpp"
#include "coop/netplay_cmd.hpp"
#include "coop/player_no.hpp"
#include "dngstatusdata.hpp"
#include "dun/gameloop.hpp" // NowMonstorUnit
#include "editloop.hpp"     // Chara, EdInteriorFlag (pos)
#include "frame.hpp"
#include "itemdata.hpp"
#include "main.hpp"
#include "monstorunit.hpp"
#include "savedata.hpp"
#include "text/gametext.hpp"
#include "platform/config.hpp"
#include "platform/input.hpp"
#include "ui/framework.hpp"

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
    kPos = 12,  // the host's Toan to a place in the town: b = x + 32768, c = (z + 32768) | facing degrees << 16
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
};

constexpr std::array<std::string_view, 9> kWeathers = {"clear", "cloudy", "drizzle", "rain", "storm", "snow", "blizzard", "sand", "auto"};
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
} C;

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

bool InGame(int player) {
    return player >= 1 && player <= coop::kMaxPlayers && NetplayPlayerInGame(coop::PlayerFromWire(player));
}

std::string Name(int player) {
    return NetplayShownName(coop::PlayerFromWire(player));
}

// The players a name can be (Tab's list): every other player in the game.
std::vector<std::string> OtherNames() {
    std::vector<std::string> names;
    for (int p = 1; p <= coop::kMaxPlayers; ++p) {
        if (p != Me() && InGame(p)) {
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
    if (player == Me()) {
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
        if (item < ITEM_WEAPON_START && player != 1 && coop::PartnerKeeps(player, item)) {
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

// The admin words, on every copy alike: any player's (pos the host's: it moves player 1's Toan), and nobody apart (a copy apart steps
// its own world, which a word from here must not reach). Dev Tools 0.19: no longer behind the session's debug_mode.
bool AdminAllowed(int sender, int op) {
    const char *why = op == kPos && sender != 1            ? "is the host's (player 1's) alone"
                      : Me() != 0 && !CoopWorldsTogether() ? "works while everyone plays together (nobody apart)"
                      : SaveData == nullptr                ? "needs a game"
                                                           : nullptr;
    if (why != nullptr && Me() == sender) {
        Notice(std::format("that {}", why));
    }
    return why == nullptr;
}

void ApplyAdmin(int sender, const NetCommand &command) {
    if (!AdminAllowed(sender, command.a)) {
        return;
    }
    switch (command.a) {
        case kGive: {
            const int item = command.b;
            const int who = static_cast<int>(command.c & 0xFF);
            const int count = std::clamp(static_cast<int>((command.c >> 8) & 0xFF), 1, 99);
            for (int p = 1; p <= coop::kMaxPlayers; ++p) {
                if ((who == 0 || who == p) && InGame(p)) {
                    std::string stopped;
                    const int   given = GiveTo(p, item, count, stopped);
                    std::fprintf(stderr, "console: give: player %d %d x %d (%s)\n", p, given, item, stopped.c_str());
                    if (Me() == p && p != sender && given > 0) {
                        Notice(std::format("{} gave you {} x {}", Name(sender), given, ItemName(item)));
                    }
                    if (Me() == sender) {
                        Print(std::format("{}: {} x {}{}", Name(p), given, ItemName(item), stopped.empty() ? "" : " (stopped: " + stopped + ")"));
                    }
                }
            }
            break;
        }
        case kHeal:
            HealAll();
            if (Me() != 0) {
                Notice(std::format("{} healed the party", Name(sender)));
            } else {
                Print("party healed");
            }
            break;
        case kGold:
            for (int p = 1; p <= coop::kMaxPlayers; ++p) {
                if ((command.b == 0 || command.b == p) && InGame(p)) {
                    coop::PartnerSetGilda(p, static_cast<int>(std::min<std::uint32_t>(command.c, 65535)));
                    if (Me() == sender) {
                        Print(std::format("{}: {} Gilda", Name(p), coop::PartnerGilda(p)));
                    }
                }
            }
            break;
        case kPos: {
            if (mode != GAME_MODE_EDIT || EdInteriorFlag != 0 || Chara == nullptr || Chara->frame == nullptr) {
                if (Me() == sender) {
                    Print("pos works outdoors in a town");
                }
                break;
            }
            float at[4] = {};
            Chara->GetPosition(at);
            at[0] = static_cast<float>(static_cast<int>(command.b) - 32768);
            at[2] = static_cast<float>(static_cast<int>(command.c & 0xFFFF) - 32768);
            Chara->SetPosition(at);
            Chara->frame->SetPosition(at);
            Chara->SetRotation(0.0f, static_cast<float>(command.c >> 16) * 3.14159265f / 180.0f, 0.0f);
            std::fprintf(stderr, "console: pos: Toan to %.0f %.0f %.0f\n", at[0], at[1], at[2]);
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
            if (Me() == sender) {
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
            if (Me() == sender) {
                Print(mode == GAME_MODE_DUNGEON ? "map: this floor's map, chests and monsters show (until the next floor)" : "map works on a dungeon floor");
            }
            break;
        case kKill: {
            const int marked = KillAll();
            if (Me() == sender) {
                Print(marked < 0 ? std::string("kill works on a dungeon floor") : marked == 0 ? std::string("no monsters left on this floor")
                                                                                       : std::format("{} monsters fall as they come near", marked));
            }
            break;
        }
        default:
            break;
    }
}

void Apply(int sender, const NetCommand &command, std::int64_t /*tick*/) {
    if (sender < 1 || sender > coop::kMaxPlayers) {
        return;
    }
    if (command.a == kNoclipAt || command.a == kNoclipLand) {
        const auto half = [](std::uint32_t q) { return static_cast<float>(static_cast<int>(q & 0xFFFF) - 32768) * 0.5f; };
        const float at[3] = {half(command.b), half(command.c >> 16), half(command.c)};
        if (InGame(sender)) {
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

bool Linked(std::string_view what); // (below)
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
    bool  noclip = false;
    bool  body_set = false; // noclip: where it flies is taken
    int   body_place = -1;
    float body[3] = {};
    float body_start[3] = {}; // where noclip began on this map (on ground): a landing with no ground under it goes back here
} V;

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
    if (!coop::PosOf(coop::PlayerFromWire(Me() != 0 ? Me() : 1), here)) {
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
        V.distance = std::clamp(std::hypot(V.eye[0] - centre[0], V.eye[1] - centre[1], V.eye[2] - centre[2]), 10.0f, 1000.0f);
    }
    const bool  keys = !C.open;
    const float fast = Fast();
    const float ahead = keys ? KeyDown("W") - KeyDown("S") : 0.0f;
    const float side = keys ? KeyDown("D") - KeyDown("A") : 0.0f;
    const float rise = keys ? KeyDown("Space") - KeyDown("C") : 0.0f;
    if (keys) { // the game's x is mirrored: +x is screen left looking along +z
        V.yaw -= V.mouse_x * 0.004f + (KeyDown("Right") - KeyDown("Left")) * 0.03f * fast;
        V.pitch = std::clamp(V.pitch + V.mouse_y * 0.004f + (KeyDown("Down") - KeyDown("Up")) * 0.02f * fast, -1.5f, 1.5f);
    }
    float ref[3];
    const float look[3] = {std::cos(V.pitch) * std::sin(V.yaw), -std::sin(V.pitch), std::cos(V.pitch) * std::cos(V.yaw)};
    if (V.camera == 1) {
        if (keys) {
            V.speed = std::clamp(V.speed * std::pow(1.25f, V.wheel), 0.1f, 60.0f);
        }
        const float right[3] = {-std::cos(V.yaw), 0.0f, std::sin(V.yaw)};
        for (int i = 0; i < 3; i++) {
            V.eye[i] += (look[i] * ahead + right[i] * side + (i == 1 ? rise : 0.0f)) * V.speed * fast;
            ref[i] = V.eye[i] + look[i] * 100.0f;
        }
    } else {
        if (keys) {
            V.yaw -= side * 0.03f * fast;
            V.pitch = std::clamp(V.pitch + rise * 0.02f * fast, -1.5f, 1.5f);
            V.distance = std::clamp(V.distance * std::pow(0.8f, V.wheel) * (1.0f - ahead * 0.02f * fast), 5.0f, 3000.0f);
        }
        const float round[3] = {std::cos(V.pitch) * std::sin(V.yaw), -std::sin(V.pitch), std::cos(V.pitch) * std::cos(V.yaw)};
        for (int i = 0; i < 3; i++) {
            ref[i] = centre[i];
            V.eye[i] = centre[i] - round[i] * V.distance;
        }
    }
    V.mouse_x = V.mouse_y = V.wheel = 0.0f;
    float eye4[4] = {V.eye[0], V.eye[1], V.eye[2], 1.0f};
    float ref4[4] = {ref[0], ref[1], ref[2], 1.0f};
    camera.SetPos(eye4);
    camera.SetRef(ref4);
    camera.SetRoll(0.0f);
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
    if (!Linked("noclip") || !InPlay()) {
        if (Me() != 0) {
            Print("noclip works in a town, a building or on a floor");
        }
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
    if (Me() == 0 || !InPlay()) {
        V.noclip = false;
        return;
    }
    float here[4] = {};
    if (!coop::PosOf(coop::PlayerFromWire(Me()), here)) {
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
    if (NetplayCommandsWaiting() != 0) {
        return;
    }
    for (int i = 0; i < 3; i++) { // (kept to what the word can carry)
        V.body[i] = std::clamp(V.body[i], -16384.0f, 16383.0f);
    }
    SendSpot(kNoclipAt, V.body);
}

// noclip off (the command, Esc): one last word, so every copy lands its player alike (CoopDevLand).
void NoclipOff() {
    if (V.noclip && V.body_set && Me() != 0 && InPlay()) {
        SendSpot(kNoclipLand, V.body_start);
    }
    V.noclip = false;
}

// ---------------------------------------------------------------- commands

bool Linked(std::string_view what) {
    if (Me() == 0) {
        Print(std::format("{} needs a co-op game (this copy is not linked)", what));
        return false;
    }
    return true;
}

void Teleport(std::string_view command, const std::vector<std::string_view> &args) {
    if (args.size() < 2) {
        Print(std::format("{} <player name or number>   (players lists them; Tab fills a name)", command));
        return;
    }
    if (!Linked(command)) {
        return;
    }
    std::string why;
    const int other = FindPlayer(Rest(args, 1), why);
    if (other == 0) {
        Print(why);
        return;
    }
    if (other == Me()) {
        Print("that is you");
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

// give / heal / gold / kill ...: checked here for a quick answer, decided by the handler on every copy.
bool Admin(std::string_view what) {
    if (!Linked(what)) {
        return false;
    }
    if (what == "pos" && Me() > 1) {
        Print(std::format("{} is the host's (player 1's) alone", what));
        return false;
    }
    if (SaveData == nullptr) {
        Print("start or load a game first");
        return false;
    }
    return true;
}

// give [player|all] <item> [count]
void GiveCommand(const std::vector<std::string_view> &args) {
    if (args.size() < 2) {
        Print("give [player|all] <item> [count]: e.g. give all fruit of eden 2, give 2 antidote drink (Tab fills names)");
        return;
    }
    if (!Admin("give")) {
        return;
    }
    std::size_t from = 1;
    int         who = Me() != 0 ? Me() : 1;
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
    if (!Admin("gold")) {
        return;
    }
    int who = Me() != 0 ? Me() : 1;
    if (args.size() > 2) {
        std::string why;
        who = Lower(args[1]) == "all" ? 0 : FindPlayer(std::string_view(args[1].data(), args[args.size() - 2].data() + args[args.size() - 2].size() - args[1].data()), why);
        if (who < 0 || (who == 0 && Lower(args[1]) != "all")) {
            Print(why);
            return;
        }
    }
    Send(kGold, who, amount);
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
    if (Me() == 0) {
        Print("not in a co-op game: just you");
        return;
    }
    for (int p = 1; p <= coop::kMaxPlayers; ++p) {
        if (InGame(p)) {
            Print(std::format("{}  {}{}   {}", p, Name(p), p == Me() ? " (you)" : "", PlaceOf(p)));
        }
    }
}

void Where() {
    std::string line = std::format("mode {}, map {}", mode, MapNo);
    if (float at[4]; coop::PosOf(coop::PlayerFromWire(Me() != 0 ? Me() : 1), at)) { // (not linked: this copy's player 1)
        line += std::format(", you stand at {:.0f} {:.0f} {:.0f}", at[0], at[1], at[2]);
    }
    Print(line + (Me() != 0 ? std::format(", player {} of a co-op game", Me()) : std::string(" (not linked)")));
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

constexpr std::array<Usage, 30> kUsage = {{
    {"help ?", "help [command]: every command, or how one works"},
    {"players who", "players: who is in the game, their number and where they are"},
    {"where", "where: your map and where you stand"},
    {"tpa", "tpa <player>: ask to teleport to them; they answer tpaccept or tpdeny within a minute"},
    {"tpahere", "tpahere <player>: ask them to come to you"},
    {"tpaccept", "tpaccept [player]: yes to the last ask (or that player's); Tab offers who asked"},
    {"tpdeny", "tpdeny [player]: no to the last ask (or that player's)"},
    {"tp", "tp <player>: go to them at once"},
    {"tphere", "tphere <player>: bring them to you at once"},
    {"tpall", "tpall: everyone on your map comes to you"},
    {"give", "give [player|all] <item> [count]: anyone's, nobody apart; bag items go to that player's own bag"},
    {"heal", "heal: everyone's life and water full, ailments cured"},
    {"gold", "gold [player|all] <0-65535>: sets purses (player 1's is the party's money)"},
    {"kill", "kill: on a floor: every monster falls the game's way as it comes near"},
    {"weather", "weather [clear|cloudy|drizzle|rain|storm|snow|blizzard|sand|auto]: everyone's weather"},
    {"season", "season [spring|summer|autumn|winter|auto]: everyone's season (textures on the next map)"},
    {"day", "day [0-99999]: the Adventure Day (alone: shows it), everyone's"},
    {"god regen", "god: everyone's life and water stay full until god again"},
    {"map", "map: on a floor: its map, chests and monsters show for everyone"},
    {"freecam flycam", "freecam: your screen's camera flies free (WASD, Space/C up/down, mouse or arrows look, wheel speed, Shift fast); again or Esc: off"},
    {"orbit", "orbit: your screen's camera circles you (A/D round, W/S nearer/farther, Space/C up/down, mouse or arrows); again or Esc: off"},
    {"noclip", "noclip: you fly through anything the way your camera looks (WASD, Space/C up/down, Shift fast), seen by everyone; again or Esc: off"},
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
    Print("                      (everyone's, on every PC at once; nobody may be apart)");
    Print("freecam   orbit       your own screen's camera (nobody else sees it)   noclip   fly through walls (everyone sees you)");
    Print("exec <file>   run a file of commands (dev_autoexec.txt runs at start)   echo <text>   clear");
    Print("bind <key> <command>   the key runs it with the console shut (bind alone: list)   unbind <key>");
    Print("Teleports work between players on the same map (a town, a building, a floor).");
}

constexpr std::array<std::string_view, 31> kCommands = {"help", "players", "where", "tp", "tphere", "tpall", "tpa", "tpahere", "tpaccept", "tpdeny",
                                                        "give", "heal", "gold", "kill", "weather", "season", "day", "god", "regen", "map",
                                                        "freecam", "orbit", "noclip",
                                                        "exec", "echo", "bind", "unbind", "clear", "close", "?", "exit"};
constexpr std::size_t kTabCommands = 29; // (not "?" and "exit")
constexpr std::array<std::string_view, 26> kSinglePlayerOnly = {
    "items", "warp", "goto", "unlock", "reach", "story", "atla", "flag", "intflag", "pos", "camera", "cam",
    "freeze", "pause", "fly", "flypose", "fov", "roll", "dof", "smooth", "hud", "campos", "slowmo", "key", "spawn", "photo"};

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
        if (Admin("heal")) {
            Send(kHeal, 0);
        }
    } else if (command == "gold" || command == "gilda" || command == "money") {
        GoldCommand(args);
    } else if (command == "pos" && args.size() >= 3) { // the host's Toan to x z [facing degrees], every copy alike (tests)
        int x = 0, z = 0, facing = 0;
        const auto num = [](std::string_view s, int &out) { return std::from_chars(s.data(), s.data() + s.size(), out).ec == std::errc{}; };
        if (!num(args[1], x) || !num(args[2], z) || (args.size() >= 4 && !num(args[3], facing))) {
            Print("pos <x> <z> [facing degrees]: whole numbers");
        } else if (Admin("pos")) {
            Send(kPos, std::clamp(x, -32767, 32767) + 32768, (std::clamp(z, -32767, 32767) + 32768) | ((((facing % 360) + 360) % 360) << 16));
        }
    } else if (command == "kill" || command == "killall") {
        if (Admin("kill")) {
            Send(kKill, 0);
        }
    } else if (command == "weather" || command == "season") {
        const bool weather = command == "weather";
        const std::string want = args.size() == 2 ? (Lower(args[1]) == "fall" ? std::string("autumn") : Lower(args[1])) : std::string();
        const auto       &names = weather ? std::span<const std::string_view>(kWeathers) : std::span<const std::string_view>(kSeasons);
        const auto        found = std::ranges::find(names, want);
        if (found == names.end()) {
            Print(weather ? "weather [clear|cloudy|drizzle|rain|storm|snow|blizzard|sand|auto]: everyone's (sand only in Muska Lacka)"
                          : "season [spring|summer|autumn|winter|auto]: everyone's (a town's textures change on the next map)");
        } else if (Admin(command)) {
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
        } else if (Admin("day")) {
            Send(kDay, 0, day);
        }
    } else if (command == "god" || command == "regen") {
        if (Admin(command)) {
            C.regen = !C.regen;
            Print(C.regen ? "regen on: everyone's life and water stay full (again: off)" : "regen off");
        }
    } else if (command == "map") {
        if (Admin("map")) {
            Send(kMap, 0);
        }
    } else if (command == "freecam" || command == "flycam" || command == "orbit") {
        CameraCommand(command == "orbit" ? 2 : 1);
    } else if (command == "noclip") {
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
    } else if (std::ranges::find(kSinglePlayerOnly, command) != kSinglePlayerOnly.end() || command == "ai" || command == "stat" ||
               command == "weapon") {
        Print(std::format("{} is single-player only: in co-op it would change your copy of the world alone and split it from the others' (help lists what works)", command));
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
    if (Me() != 0 && SaveData != nullptr && CoopWorldsTogether()) {
        if (C.frames % 600 == 0 && C.weather_held >= 0) {
            Send(kWeather, 0, C.weather_held);
        }
        if (C.frames % 600 == 300 && C.season_held >= 0) {
            Send(kSeason, 0, C.season_held);
        }
        if (C.regen && C.frames % 20 == 0) {
            Send(kRegen, 0);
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
        if (escape && (V.camera != 0 || V.noclip)) {
            V.camera = 0;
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
    return V.noclip && InPlay() && Me() != 0;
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

} // namespace devtools
