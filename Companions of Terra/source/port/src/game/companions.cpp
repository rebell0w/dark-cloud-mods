#include "companions.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <print>
#include <string>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "clsmes.hpp"
#include "dialog/framework.hpp"
#include "dngstatusdata.hpp"
#include "dun/gameloop.hpp"
#include "dungeonmap.hpp"
#include "edit.hpp"
#include "editloop.hpp"
#include "editmapscript.hpp"
#include "gameutil.hpp"
#include "mglib.hpp"
#include "snd.hpp"
#include "text/gametext.hpp"
#include "texture.hpp"
#include "gamepad.hpp"
#include "localize/localize.hpp"
#include "main.hpp"
#include "menu_draw.hpp"
#include "menu_dungeon.hpp"
#include "savedata.hpp"
#include "ui/framework.hpp"
#include "userstatus.hpp"

namespace dc::game::companions {

using namespace dc::localize;

namespace {

// ---- Companion Atla ---------------------------------------------------------------------------

/** One companion Atla: whose it is (roster index), its town (also the dungeon's map_no), the element, the
 *  floor it lies on (from zero), and the registry entry that holds it. Norune's table fills entries 0-78 and
 *  Matataki's 0-87, so 97-99 are free in both. */
struct CompanionAtla {
    int roster;
    int town;
    int atla;
    int floor;
    int registry;
};

// The dog: Childhood Dog, Doghouse, Food Bowl on Divine Beast Cave B5, B7, B10 (Norune keeps Atla off B4, B8, B11).
// The owl: Injured Owl, Owl's Nest, Downy Feather on Wise Owl Forest B3, B6, B11 (clear of its center floor, B9).
// The cat: Harbor Cat, Cat Basket, Sardine Tin on the Shipwreck's B4, B7, B12 (Queens' table fills entries 0-71).
// The fox: Desert Fox, Sandstone Den, Water Gourd on the Sun and Moon Temple's B3, B7, B13 (clear of its center, B10).
// The bot: Bot Head, Bot Core, Bot Wheels on the Moon Sea's B3, B6, B12 (clear of its center, B9).
// The familiar's memories: Moonlit Vow, Golden Bell, The Long Wait on the Gallery of Time's B4, B10, B19 (clear of
// its center, B13; the castle's own table fills entries 0-62).
constexpr std::array<CompanionAtla, 18> kAtla = {{
    {0, 0, 96, 4, 97}, {0, 0, 97, 6, 98}, {0, 0, 98, 9, 99},
    {1, 1, 96, 2, 97}, {1, 1, 97, 5, 98}, {1, 1, 98, 10, 99},
    {3, 2, 96, 3, 97}, {3, 2, 97, 6, 98}, {3, 2, 98, 11, 99},
    {4, 3, 96, 2, 97}, {4, 3, 97, 6, 98}, {4, 3, 98, 12, 99},
    {5, 4, 96, 2, 97}, {5, 4, 97, 5, 98}, {5, 4, 98, 11, 99},
    {6, 5, 96, 3, 97}, {6, 5, 97, 9, 98}, {6, 5, 98, 18, 99},
}};

// ---- Saved state ------------------------------------------------------------------------------

/** What a save slot remembers, kept in the slot's last 64 spare bytes (retail never reads them, and
 *  saving copies the whole slot). The tag tells our record from whatever an old save left there. */
struct Record {
    char tag[4];       // "CoT1"
    u8   reunion;      // the reunion scene has played
    u8   active;       // roster index + 1 of the companion with the party, 0 for none
    u8   met;          // bit per roster index: its arrival scene has played (the dog's is `reunion`)
    u8   quest;        // errands under way: kHareAsked, kHareFound
    char dog_name[16]; // null-terminated
    u8   bond[8];      // bond points per roster index; never go down
    u8   pet_day[8];   // DayStamp() of the last petting that earned a point, 0 for never
    u8   fed_day[8];   // DayStamp() of the last meal
    u8   news_stage;   // bond stage reached that the player has not been told of yet (stage + 1), 0 for none
    u8   news_index;   // roster index the news is about
    u8   named;        // bit per roster index: it has a name of the player's, kept in NameSlot (1.14 on)
    u8   name_due;     // bit per roster index: it joined where it could not be named (the dragon); named in town
};
static_assert(sizeof(Record) <= 64);

constexpr std::array<char, 4> kTag = {'C', 'o', 'T', '1'};

// Record::quest bits: the Brownboo keeper has asked Toan to find the hare; Toan has found it in the forest.
constexpr u8 kHareAsked = 1;
constexpr u8 kHareFound = 2;
constexpr u8 kEggFound = 4; // Toan carries the dragon egg (it has hatched once met bit 7 is set)

constexpr int kDemonShaft = 6; // DUNGEON_DEMON_SHAFT
int           s_egg_floor = 49;   // B50: the egg waits from here down
int           s_hatch_floor = 74; // B75: it hatches from here down
float         s_dragon_reach = 90.0f; // how far its breath reaches (Loyal: a quarter more)

constexpr int kBrownboo = 14; // MapNo of Brownboo Village (gedit/s04)
constexpr int kQueens = 2;    // MapNo of Queens
constexpr int kMuska = 3;     // MapNo of Muska Lacka
constexpr int kYellow = 4;    // MapNo of Yellow Drops
constexpr int                 kSpareBytes = 548;

Record *GetRecord(bool create) {
    if (SaveData == nullptr) {
        return nullptr;
    }
    auto *record = reinterpret_cast<Record *>(SaveData->GetSpareBytes() + kSpareBytes - 64);
    if (std::memcmp(record->tag, kTag.data(), kTag.size()) == 0) {
        return record;
    }
    if (!create) {
        return nullptr;
    }
    std::memset(static_cast<void *>(record), 0, 64);
    std::memcpy(record->tag, kTag.data(), kTag.size());
    return record;
}

// ---- The roster -------------------------------------------------------------------------------

struct Companion {
    const char *id;
    const char *key; // localization key stem
    const char *name;
    const char *home;
    const char *ability;
};

// shortcut: the dog, the owl, the hare, the cat, the fox, the bot and the familiar can join so far; the others come with their own regions (roadmap step 7).
constexpr std::array<Companion, 8> kRoster = {{
    {"dog", "dog", "Childhood Dog", "Toan's house, Norune", "Picks up dropped items from further away."},
    {"owl", "owl", "Woodland Owl", "Tree beside the Wise Owl shop, Matataki", "Spots hidden treasure chests on the map."},
    {"hare", "hare", "Moon Hare", "Small burrow in Brownboo", "More Gilda and a little luck with rare attachments."},
    {"cat", "cat", "Harbor Cat", "Beside the fish merchant, Queens", "Small fishing and bait-saving bonuses."},
    {"fox", "fox", "Desert Fox", "Shaded den, Muska Lacka", "Thirst drops a little more slowly."},
    {"bot", "bot", "Lunar Bot", "The Lookout, Yellow Drops", "Warns when a weapon is wearing thin, and once a dungeon visit stops a break."},
    {"familiar", "familiar", "Lost Familiar", "Dran's Windmill, Norune", "Now and then wards off poison, curses and other ailments."},
    {"dragon", "dragon", "Abyssal Dragon", "The shadows behind Toan's house, Norune", "Now and then breathes abyssal fire at enemies."},
}};

// ---- Bond -------------------------------------------------------------------------------------
// Friendly from the start, Loyal at 30 points, Inseparable at 80 (the design's starting numbers).

constexpr std::array<int, 3> kStagePoints = {0, 30, 80};

int StageFor(int points) {
    int stage = 0;
    while (stage + 1 < static_cast<int>(kStagePoints.size()) && points >= kStagePoints[stage + 1]) {
        stage++;
    }
    return stage;
}

int RosterIndex(const char *id) {
    for (int i = 0; i < static_cast<int>(kRoster.size()); i++) {
        if (std::strcmp(kRoster[i].id, id) == 0) {
            return i;
        }
    }
    return -1;
}

// The in-game day folded into a byte (0 kept for "never"); days 255 apart look the same, which only
// matters to someone who pets the dog exactly 255 days later and never between.
u8 DayStamp() {
    return static_cast<u8>(SaveData->GetDay() % 255 + 1);
}

void AddBond(Record &record, int index, int points) {
    const int before = StageFor(record.bond[index]);
    record.bond[index] = static_cast<u8>(std::min(255, record.bond[index] + points));
    const int after = StageFor(record.bond[index]);
    std::println("companions: {} bond {} (+{})", kRoster[index].id, record.bond[index], points);
    if (after > before) {
        record.news_stage = static_cast<u8>(after + 1);
        record.news_index = static_cast<u8>(index);
    }
}

bool s_floor_picked = false;

std::string Text(std::string_view key, std::string_view english) {
    return LocalizeText(std::string("companions.") + std::string(key), english);
}

std::string RosterText(int index, std::string_view field, std::string_view english) {
    return Text(std::string(kRoster[index].key) + "." + std::string(field), english);
}

// The companions' names, as the name-entry screen writes them (name codes, up to 10), live in the unused end of the
// party's name records (chara_name[6][32], of which a name uses at most 11; the name screen, patched, now clears
// only 0-11): two to a record, at 12-21 and 22-31.
s16 *NameSlot(int index) {
    s16 *name = SaveData != nullptr ? SaveData->GetCharaName(index / 2) : nullptr;
    return name != nullptr ? name + 12 + 10 * (index % 2) : nullptr;
}

std::string NameCodesText(const s16 *codes, int count) {
    std::vector<s16> text;
    for (int i = 0; i < count && codes[i] != 0; ++i) {
        text.push_back(static_cast<s16>(NameRegistCodeJtoE(static_cast<u16>(codes[i]) - 1)));
    }
    text.push_back(MES_CODE_END);
    std::string out = dc::text::GameTextDecode(text.data());
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

// utf8 as name codes (the ones the name screen's keys type), at most max of them; gives back how many.
int TextNameCodes(std::string_view utf8, s16 *out, int max) {
    std::vector<s16> text;
    dc::text::GameTextEncode(utf8, text);
    int count = 0;
    for (const s16 wanted : text) {
        if (wanted == MES_CODE_END || count >= max) {
            break;
        }
        for (int code = 0xA2; code <= 0x142; ++code) {
            if (NameRegistCodeJtoE(code - 1) == wanted) {
                out[count++] = static_cast<s16>(code);
                break;
            }
        }
    }
    return count;
}

std::string DisplayName(int index) {
    const Record *record = GetRecord(false);
    if (record != nullptr && (record->named & (1u << index)) != 0 && NameSlot(index) != nullptr) {
        if (std::string name = NameCodesText(NameSlot(index), 10); !name.empty()) {
            return name;
        }
    }
    if (index == 0 && record != nullptr && record->dog_name[0] != '\0') {
        return record->dog_name;
    }
    return RosterText(index, "name", kRoster[index].name);
}

// Draws text wrapped to width, one label per line; returns the y below it.
int Paragraph(std::string_view text, int x, int y, int width, float scale, u32 color = ui::ColorWhite, int alpha = 0x80) {
    for (const std::string &line : ui::WrapText(text, width, scale)) {
        ui::Label(line, color, ui::Alignment::Left, true, scale).Draw(x, y, alpha);
        y += static_cast<int>(24.0f * scale + 2.0f);
    }
    return y;
}

// ---- Reunion scene ----------------------------------------------------------------------------

// Each companion's name until the player gives it one of their own (the name screen's Default key puts it back).
constexpr std::array<const char *, 8> kDefaultNames = {"Pochi", "Hoot", "Luna", "Salty", "Sandy", "Bolt", "Stella", "Umbra"};

enum Page : int { kBark, kRun, kRenee, kName, kUnlocked, kFairyKing, kPageCount };
enum OwlPage : int { kHoot, kLands, kElder, kJoined, kOwlPageCount };
enum HareAskPage : int { kRustle, kKeeper, kErrand, kHareAskCount };
enum HareJoinPage : int { kWaiting, kThanks, kHareJoined, kHareJoinCount };
enum CatPage : int { kMew, kPier, kXiaoSays, kCatJoined, kCatPageCount };
enum FoxPage : int { kYip, kShade, kUngagaSays, kFoxJoined, kFoxPageCount };
enum BotPage : int { kBeep, kWheels, kOsmondSays, kBotJoined, kBotPageCount };
enum FamiliarPage : int { kChime, kStarlight, kRubySays, kFamiliarJoined, kFamiliarPageCount };
enum NamePage : int { kNamed, kNamePageCount }; // naming one that joined where it could not be named (the dragon)

// The scenes: 0 the dog's reunion, 1 the owl's arrival, 2 the keeper's errand, 3 the hare's arrival, 4 the cat's,
// 5 the fox's, 6 the bot's, 7 the familiar's.
enum Scene : int { kDogScene, kOwlScene, kHareAskScene, kHareJoinScene, kCatScene, kFoxScene, kBotScene, kFamiliarScene, kNameScene };

int PageCount(int scene) {
    switch (scene) {
        case kOwlScene:
            return kOwlPageCount;
        case kHareAskScene:
            return kHareAskCount;
        case kHareJoinScene:
            return kHareJoinCount;
        case kCatScene:
            return kCatPageCount;
        case kFoxScene:
            return kFoxPageCount;
        case kBotScene:
            return kBotPageCount;
        case kFamiliarScene:
            return kFamiliarPageCount;
        case kNameScene:
            return kNamePageCount;
        default:
            return kPageCount;
    }
}

int s_scene = 0;     // whose scene (Scene)
int s_page = -1;     // -1 while the scene is not showing
int s_frames = 0;    // frames on the current page
int s_release = 0;   // frames the town stays locked after the scene, so its last press is not reused
int s_name_who = -1; // kNameScene: whose name is due
bool s_named = false; // the scene's companion has been through the name screen

// The name-entry screen, opened from the town (as the story's NAME_REGISTRY opens it for a party member).
int                   s_naming = -1;      // roster index being named, -1 for none
int                   s_naming_state = 0; // 1 asked for, 2 open
int                   s_naming_frames = 0;
std::array<s16, 32>   s_naming_name{};

// While an arrival's cutscene plays (the town's event.stb program 900 + scene, written by tools/make_scenes.py),
// the scene sits on this page; the closing pages (naming, "has joined") show once the event is over.
constexpr int kEventPage = 90;
int  s_event_program = 0;  // the program to start, handed to the town loop once by TakeSceneEvent
int  s_event_frames = 0;   // frames on kEventPage
bool s_event_seen = false; // the event has been seen running

// The first page to show once the cutscene is over.
int AfterEvent(int scene) {
    switch (scene) {
        case kOwlScene:
            return kJoined;
        case kHareAskScene:
            return kErrand;
        case kHareJoinScene:
            return kHareJoined;
        case kCatScene:
            return kCatJoined;
        case kFoxScene:
            return kFoxJoined;
        case kBotScene:
            return kBotJoined;
        case kFamiliarScene:
            return kFamiliarJoined;
        default:
            return kName;
    }
}

void FinishReunion() {
    Record *record = GetRecord(true);
    if (record != nullptr) {
        record->reunion = 1;
        record->active = 1;
        std::println("companions: reunion done, {} is with the party", DisplayName(0));
    }
    s_page = -1;
    s_release = 10;
}

void FinishOwl() {
    Record *record = GetRecord(true);
    if (record != nullptr) {
        record->met |= 1u << 1;
        std::println("companions: the owl has joined");
    }
    s_page = -1;
    s_release = 10;
}

void FinishHareAsk() {
    Record *record = GetRecord(true);
    if (record != nullptr) {
        record->quest |= kHareAsked;
        std::println("companions: the keeper asks after the hare");
    }
    s_page = -1;
    s_release = 10;
}

void FinishFamiliar() {
    Record *record = GetRecord(true);
    if (record != nullptr) {
        record->met |= 1u << 6;
        std::println("companions: the familiar has joined");
    }
    s_page = -1;
    s_release = 10;
}

void FinishBot() {
    Record *record = GetRecord(true);
    if (record != nullptr) {
        record->met |= 1u << 5;
        std::println("companions: the bot has joined");
    }
    s_page = -1;
    s_release = 10;
}

void FinishFox() {
    Record *record = GetRecord(true);
    if (record != nullptr) {
        record->met |= 1u << 4;
        std::println("companions: the fox has joined");
    }
    s_page = -1;
    s_release = 10;
}

void FinishCat() {
    Record *record = GetRecord(true);
    if (record != nullptr) {
        record->met |= 1u << 3;
        std::println("companions: the cat has joined");
    }
    s_page = -1;
    s_release = 10;
}

void FinishHareJoin() {
    Record *record = GetRecord(true);
    if (record != nullptr) {
        record->met |= 1u << 2;
        std::println("companions: the hare has joined");
    }
    s_page = -1;
    s_release = 10;
}

// ---- Dungeon notice ---------------------------------------------------------------------------

std::string s_notice;
std::string s_notice_next; // a second notice, shown once the first has gone
int         s_notice_frames = 0;
constexpr int kNoticeFrames = 330;

// The item-get box the dungeon's own notices show in (sysmes.cpp's window), with room for two lines.
ClsMes                      s_notice_mes;
dc::text::GameTextFile      s_notice_file;
std::array<char, 0x10000>   s_notice_glyphs{};
bool                        s_notice_ready = false;

// ---- Talk bubble ------------------------------------------------------------------------------

// EditMes1 borrowed from the villagers, as the dialog framework borrows it (dialog/npc.cpp).
short                 *s_bubble_retail = nullptr; // EditMes1's villager messages, put back by BubbleHide
dc::text::GameTextFile s_bubble_file;
std::string            s_bubble_shown;
constexpr float        kBubbleWidth = 380.0f; // about as wide as retail's villager lines run (npc.cpp)

// ---- Journal page -----------------------------------------------------------------------------

int        s_selected = 0;
ui::Cursor s_cursor;
ui::Brackets s_brackets;

constexpr int kListY = 156;
constexpr int kListSpacing = 22;

constexpr const char *kJournalControls = "{up} / {down} Select   {cross} Accompany / Send home   {circle} Return";

} // namespace

bool Recovered(int index) {
    bool any = false;
    for (const CompanionAtla &atla : kAtla) {
        if (atla.roster == index) {
            if (GetAtraTipNowHave(atla.atla, atla.town) == 0) {
                return false;
            }
            any = true;
        }
    }
    return any;
}

void PlaceCompanionAtla(int map_no, int floor) {
    for (const CompanionAtla &atla : kAtla) {
        if (atla.town != map_no || atla.floor != floor || GetAtraTipNowHave(atla.atla, atla.town) != 0) {
            continue;
        }

        ATRA_SAVE &entry = UserStatus->atra_registry[atla.town][atla.registry];
        auto      &slots = UserStatus->atra_grid[atla.town][floor];

        // Already waiting on this floor, or the entry belongs to something else: leave it.
        if (std::ranges::find(slots, atla.registry) != std::end(slots) || (entry.id != -1 && entry.id != atla.atla)) {
            continue;
        }

        // A floor holds eight Atla; a full one just keeps the companion's for later.
        if (static_cast<CDngStatusData *>(UserStatus)->SetGetAtra(atla.town, floor, atla.registry) == -1) {
            continue;
        }

        entry.id = atla.atla;
        entry.floor = atla.floor + 1;
        entry.refcount = 1;
        std::println("companions: {} Atla {} waits on dungeon {} B{}", kRoster[atla.roster].id, atla.atla, map_no, atla.floor + 1);
    }
}

bool Unlocked(int index) {
    if (index == 0) {
        return MenuUnlocked();
    }
    const Record *record = GetRecord(false);
    return index > 0 && index < static_cast<int>(kRoster.size()) && MenuUnlocked() && ((record->met >> index) & 1) != 0;
}

const char *Id(int index) {
    return index >= 0 && index < static_cast<int>(kRoster.size()) ? kRoster[index].id : "";
}

int ActiveIndex() {
    const Record *record = GetRecord(false);
    if (record == nullptr || record->active == 0 || record->active > kRoster.size() || !Unlocked(record->active - 1)) {
        return -1;
    }
    return record->active - 1;
}

bool MenuUnlocked() {
    const Record *record = GetRecord(false);
    return record != nullptr && record->reunion != 0;
}

bool Active(const char *id) {
    const int index = ActiveIndex();
    return index >= 0 && std::strcmp(kRoster[index].id, id) == 0;
}

// ---- Naming ------------------------------------------------------------------------------------
// Each companion is named as the game names a party member who joins: the story's own name-entry screen (the
// keyboard Toan's name is typed on), opened from the town. The screen is patched to take the companion's name
// (NamingBuffer), its default (NamingDefault) and its own face and title (NamingDrawTop).

// The page of a scene that names its companion (its roster index), or -1.
int NamingWho(int scene, int page) {
    switch (scene * 100 + page) {
        case kDogScene * 100 + kName:
            return 0;
        case kOwlScene * 100 + kJoined:
            return 1;
        case kHareJoinScene * 100 + kHareJoined:
            return 2;
        case kCatScene * 100 + kCatJoined:
            return 3;
        case kFoxScene * 100 + kFoxJoined:
            return 4;
        case kBotScene * 100 + kBotJoined:
            return 5;
        case kFamiliarScene * 100 + kFamiliarJoined:
            return 6;
        case kNameScene * 100 + kNamed:
            return s_name_who;
        default:
            return -1;
    }
}

void StartNaming(int index) {
    s_naming = index;
    s_naming_state = 1;
    s_naming_frames = 0;
    s_naming_name.fill(0);
    BubbleHide();
    EdSetNameRegChara(1); // the screen's party-member number: not Toan (0), so it fades over the town like an ally's
    goto_menu = ED_MENU_NAME_REGISTRY;
    std::println("companions: naming {}", kRoster[index].id);
}

// Follows the name screen while it is up; true until it has closed (the name kept) or could not open.
bool NamingStep() {
    if (s_naming < 0) {
        return false;
    }
    ++s_naming_frames;
    if (s_naming_state == 1 && GameMode != ED_MODE_WALK) {
        s_naming_state = 2;
    } else if (s_naming_state == 1 && s_naming_frames > 180) {
        std::println("companions: the name screen did not open; {} keeps its name", kRoster[s_naming].id);
        s_naming = -1;
    } else if (s_naming_state == 2 && GameMode == ED_MODE_WALK) {
        Record *record = GetRecord(true);
        s16    *slot = NameSlot(s_naming);
        if (record != nullptr && slot != nullptr) {
            std::copy_n(s_naming_name.begin(), 10, slot);
            record->named |= static_cast<u8>(1u << s_naming);
            record->name_due &= static_cast<u8>(~(1u << s_naming));
        }
        std::println("companions: {} is named {}", kRoster[s_naming].id, DisplayName(s_naming));
        s_naming = -1;
        s_frames = 0;
    }
    return s_naming >= 0;
}

void ReunionStep(bool can_start) {
    if (NamingStep()) {
        return;
    }
    if (s_page < 0) {
        s_named = false;
        if (s_release > 0) {
            s_release--;
        }
        const Record *due = GetRecord(false);
        if (can_start && s_release == 0 && MapNo == 0 && !MenuUnlocked() && Recovered(0)) {
            s_scene = 0;
            s_page = kBark;
            s_frames = 0;
            std::println("companions: the dog's reunion begins");
        } else if (can_start && s_release == 0 && due != nullptr && (due->name_due & due->met) != 0) {
            s_name_who = std::countr_zero(static_cast<unsigned>(due->name_due & due->met));
            s_scene = kNameScene;
            s_page = kNamed;
            s_frames = 0;
            std::println("companions: {} is due a name", kRoster[s_name_who].id);
        } else if (can_start && s_release == 0 && MapNo == 1 && MenuUnlocked() && !Unlocked(1) && Recovered(1)) {
            s_scene = kOwlScene;
            s_page = kHoot;
            s_frames = 0;
            std::println("companions: the owl's arrival begins");
        } else if (can_start && s_release == 0 && MapNo == kBrownboo && MenuUnlocked() && !Unlocked(2)) {
            const Record *record = GetRecord(false);
            if ((record->quest & kHareAsked) == 0) {
                s_scene = kHareAskScene;
                s_page = kRustle;
                s_frames = 0;
                std::println("companions: the keeper's errand begins");
            } else if ((record->quest & kHareFound) != 0) {
                s_scene = kHareJoinScene;
                s_page = kWaiting;
                s_frames = 0;
                std::println("companions: the hare's arrival begins");
            }
        } else if (can_start && s_release == 0 && MapNo == kQueens && MenuUnlocked() && !Unlocked(3) && Recovered(3)) {
            s_scene = kCatScene;
            s_page = kMew;
            s_frames = 0;
            std::println("companions: the cat's arrival begins");
        } else if (can_start && s_release == 0 && MapNo == kMuska && MenuUnlocked() && !Unlocked(4) && Recovered(4)) {
            s_scene = kFoxScene;
            s_page = kYip;
            s_frames = 0;
            std::println("companions: the fox's arrival begins");
        } else if (can_start && s_release == 0 && MapNo == kYellow && MenuUnlocked() && !Unlocked(5) && Recovered(5)) {
            s_scene = kBotScene;
            s_page = kBeep;
            s_frames = 0;
            std::println("companions: the bot's assembly begins");
        } else if (can_start && s_release == 0 && MapNo == 0 && MenuUnlocked() && !Unlocked(6) && Recovered(6)) {
            s_scene = kFamiliarScene;
            s_page = kChime;
            s_frames = 0;
            std::println("companions: the familiar's arrival begins");
        }
        // Every arrival but the keeper's errand (a request, not an arrival) plays as a cutscene first.
        if (s_page == 0 && s_scene != kHareAskScene && s_scene != kNameScene) {
            s_page = kEventPage;
            s_event_program = 900 + s_scene;
            s_event_frames = 0;
            s_event_seen = false;
        }
        return;
    }

    if (s_page == kEventPage) {
        return;
    }

    // The page that names the companion opens the name screen first; the dog's naming page is then done.
    if (const int who = NamingWho(s_scene, s_page); who >= 0 && !s_named) {
        s_named = true;
        StartNaming(who);
        return;
    }
    if (s_scene == kDogScene && s_page == kName) {
        s_page++;
        s_frames = 0;
    }

    // Hold each page a moment so a button still held from before does not skip it.
    if (++s_frames < 20) {
        return;
    }

    if (GamePad.Down(PAD_CROSS)) {
        if (!BubbleTyped()) {
            BubbleFinish();
            return;
        }
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        s_frames = 0;
        if (++s_page >= PageCount(s_scene)) {
            BubbleHide();
            switch (s_scene) {
                case kOwlScene:
                    FinishOwl();
                    break;
                case kHareAskScene:
                    FinishHareAsk();
                    break;
                case kHareJoinScene:
                    FinishHareJoin();
                    break;
                case kCatScene:
                    FinishCat();
                    break;
                case kFoxScene:
                    FinishFox();
                    break;
                case kBotScene:
                    FinishBot();
                    break;
                case kFamiliarScene:
                    FinishFamiliar();
                    break;
                case kNameScene:
                    s_page = -1;
                    s_release = 10;
                    break;
                default:
                    FinishReunion();
                    break;
            }
        }
    }
}

int TakeSceneEvent() {
    const int program = std::exchange(s_event_program, 0);
    if (program > 0) {
        FaceSceneGround(program);
    }
    return program;
}

void SceneEventState(bool event_running) {
    if (s_page != kEventPage) {
        return;
    }
    s_event_seen = s_event_seen || event_running;
    ++s_event_frames;
    if (s_event_seen && !event_running) {
        s_page = AfterEvent(s_scene);
        s_frames = 0;
        std::println("companions: the cutscene is over");
    } else if (!s_event_seen && s_event_frames > 45) {
        // No cutscene in this town's script (or it did not start): the scene's own pages tell it instead.
        s_page = 0;
        s_frames = 0;
        std::println("companions: no cutscene {}, the pages tell the scene", 900 + s_scene);
    }
}

bool SceneEventActive() {
    return s_page == kEventPage && s_event_seen;
}

bool ReunionShowing() {
    return s_page >= 0 || s_release > 0;
}

bool ReunionDraw() {
    if (s_naming >= 0) {
        return true; // the name screen is up (or about to be): no bubble in the still it is drawn over
    }
    if (s_page < 0 || s_page == kEventPage) {
        return false;
    }

    // A speaker who is not on screen is named on the page's first line.
    auto said = [](const std::string &speaker, const std::string &line) { return "{highlight}" + speaker + "{/color}\n" + line; };
    auto news = [](const std::string &line) { return "{highlight}" + line + "{/color}"; };

    std::string text;
    switch (s_scene * 100 + s_page) {
        case kHareAskScene * 100 + kRustle:
            text = Text("hare.rustle", "A Brownboo hurries over from the Moon Fruit chamber, holding a half-eaten fruit. Our ancestors came down from the moon, it says, and so did one hare.");
            break;
        case kHareAskScene * 100 + kKeeper:
            text = said(Text("speaker.keeper", "Moon Fruit Keeper"),
                        Text("hare.keeper", "Human! Have you seen a hare with a moon on its brow? It ate my Moon Fruits for years, then fled to Wise Owl Forest when the monsters came. Please bring it home!"));
            break;
        case kHareAskScene * 100 + kErrand:
            text = news(Text("hare.errand", "Errand: find the Moon Hare in Wise Owl Forest"));
            break;
        case kHareJoinScene * 100 + kWaiting:
            text = Text("hare.waiting", "A silver hare sits up among the Moon Fruits, ears high. It is the one you found in the forest, home at last.");
            break;
        case kHareJoinScene * 100 + kThanks:
            text = said(Text("speaker.keeper", "Moon Fruit Keeper"),
                        Text("hare.thanks", "You found it! It came home by itself, and look, it follows you. Take it along: Moon Hares bring luck, more Gilda and now and then something rare."));
            break;
        case kHareJoinScene * 100 + kHareJoined:
            text = news(Text("hare.joined", "The Moon Hare has joined your Companions"));
            break;
        case kOwlScene * 100 + kHoot:
            text = Text("owl.hoot", "Hoo... hoo...\nA soft call drifts down from beside the Wise Owl shop.");
            break;
        case kOwlScene * 100 + kLands:
            text = Text("owl.lands", "A small brown owl glides down and lands on your arm. Its wing, hurt when you found it in the forest, has mended, and its nest is safe in Matataki.");
            break;
        case kOwlScene * 100 + kElder:
            text = said(Text("speaker.moustache", "Mr. Moustache"),
                        Text("owl.elder", "Hoo-hoo! That one has been watching for you. Sharp eyes, too: take it along and it will spy out treasure chests you have not found yet."));
            break;
        case kOwlScene * 100 + kJoined:
            text = news(Text("owl.joined", "The Woodland Owl has joined your Companions"));
            break;
        case kCatScene * 100 + kMew:
            text = Text("cat.mew", "Mrrow?\nA meow drifts up from the docks by Ruty's fish store.");
            break;
        case kCatScene * 100 + kPier:
            text = Text("cat.pier", "A slate-grey cat pads up the pier and winds round your legs. The cat from the Shipwreck is home!");
            break;
        case kCatScene * 100 + kXiaoSays:
            text = said(Text("speaker.xiao", "Xiao"),
                        Text("cat.xiao", "Meow! It says it knows every spot where the fish bite. Let's take it with us!"));
            break;
        case kCatScene * 100 + kCatJoined:
            text = news(Text("cat.joined", "The Harbor Cat has joined your Companions"));
            break;
        case kFoxScene * 100 + kYip:
            text = Text("fox.yip", "Yip! Yip!\nA small bark sounds from the shade by the oasis.");
            break;
        case kFoxScene * 100 + kShade:
            text = Text("fox.shade", "A sandy little fox with enormous ears peeks out of the shade. The fox from the temple is home!");
            break;
        case kFoxScene * 100 + kUngagaSays:
            text = said(Text("speaker.ungaga", "Ungaga"),
                        Text("fox.ungaga", "A desert fox always knows where the water is. Take it with you, and the sun won't dry you out."));
            break;
        case kFoxScene * 100 + kFoxJoined:
            text = news(Text("fox.joined", "The Desert Fox has joined your Companions"));
            break;
        case kBotScene * 100 + kBeep:
            text = Text("bot.beep", "Beep... beep-boop!\nA whirring sound comes from the Lookout.");
            break;
        case kBotScene * 100 + kWheels:
            text = Text("bot.wheels", "A little moon robot clanks up, its eye blinking. The parts from the Moon Sea, put back together!");
            break;
        case kBotScene * 100 + kOsmondSays:
            text = said(Text("speaker.osmond", "Osmond"),
                        Text("bot.osmond", "Good as new! It'll watch your weapons and catch one before it breaks."));
            break;
        case kBotScene * 100 + kBotJoined:
            text = news(Text("bot.joined", "The Lunar Bot has joined your Companions"));
            break;
        case kFamiliarScene * 100 + kChime:
            text = Text("familiar.chime", "A soft chime rings out by Dran's Windmill, though no bell hangs there.");
            break;
        case kFamiliarScene * 100 + kStarlight:
            text = Text("familiar.starlight", "Starlight gathers into a two-tailed cat. Its memories restored, it has slipped out of time!");
            break;
        case kFamiliarScene * 100 + kRubySays:
            text = said(Text("speaker.ruby", "Ruby"),
                        Text("familiar.ruby", "A familiar! A mage's friend from long ago. Its starlight wards off curses and other ills."));
            break;
        case kFamiliarScene * 100 + kFamiliarJoined:
            text = news(Text("familiar.joined", "The Lost Familiar has joined your Companions"));
            break;
        case kBark:
            text = Text("reunion.bark", "Woof! Woof!\nBarking rings out from the direction of your house.");
            break;
        case kRun:
            text = Text("reunion.run", "A dog bounds across the square and leaps up at you, tail wagging. It is the dog you grew up with, back from the Atla at last.");
            break;
        case kRenee:
            text = said(Text("speaker.renee", "Renee"),
                        Text("reunion.renee", "It waited for you all this time, dear. Even sealed away, it never stopped looking for you."));
            break;
        case kUnlocked:
            text = news(Text("unlocked", "New system unlocked: Companions"));
            break;
        case kFairyKing:
            text = said(Text("speaker.fairy_king", "Fairy King"),
                        Text("reunion.fairy_king", "A friend at your side lightens the road. Open the Journal and choose Companions to decide who travels with you. Only one may come along at a time."));
            break;
        default:
            break;
    }

    // Once named, it is its name that has joined.
    if (const int who = NamingWho(s_scene, s_page); who >= 0) {
        const Record *record = GetRecord(false);
        if (record != nullptr && (record->named & (1u << who)) != 0) {
            const std::string pattern = s_scene == kNameScene ? Text("named", "Your {species} is called {name}")
                                                                : Text("joined_named", "{name} has joined your Companions");
            text = pattern;
            for (const auto &[key, value] : {std::pair<std::string, std::string>{"{name}", DisplayName(who)},
                                             {"{species}", RosterText(who, "name", kRoster[who].name)}}) {
                if (const size_t at = text.find(key); at != std::string::npos) {
                    text.replace(at, key.size(), value);
                }
            }
            text = news(text);
        }
    }
    if (text.empty()) {
        return true;
    }
    BubbleShow(text);
    return true;
}

std::string Name(int index) {
    return DisplayName(index);
}

s16 *NamingBuffer() {
    return s_naming >= 0 ? s_naming_name.data() : nullptr;
}

int NamingDefault(s16 *name) {
    std::fill_n(name, 32, static_cast<s16>(0));
    if (s_naming < 0) {
        return 0;
    }
    return TextNameCodes(RosterText(s_naming, "default_name", kDefaultNames[s_naming]), name, 10);
}

bool NamingDrawTop(int x, int y, int alpha) {
    if (s_naming < 0) {
        return false;
    }
    (void)x;
    (void)y;
    // Where the screen writes a party member's title: who is being named.
    ui::Label(RosterText(s_naming, "name", kRoster[s_naming].name), ui::ColorWhite, ui::Alignment::Center, true, 0.8f)
        .Draw(290, 81, alpha);
    return true;
}

bool Loyal(const char *id) {
    const Record *record = GetRecord(false);
    const int     index = RosterIndex(id);
    return record != nullptr && index >= 0 && StageFor(record->bond[index]) >= 1;
}

bool Inseparable(const char *id) {
    const Record *record = GetRecord(false);
    const int     index = RosterIndex(id);
    return record != nullptr && index >= 0 && StageFor(record->bond[index]) >= 2;
}

Look LookOf(int index) {
    if (index == 7) {
        // The Demon Shaft's little orb-dragon under a name of its own (c04drg: midnight scales, ember belly plates,
        // violet eyes, a violet orb of swirling dark). It floats coiled round its orb with a faint light of its own.
        // Its own motions: 0 idle, 1 walk (13 attack_1, its breath).
        return {"dun/monstor/c04drg.chr", 0.5f, 0, 0, 1, 1, false, false, true};
    }
    if (index == 6) {
        // Xiao's rig under a name of its own (c04fam.mod.gltf: a spirit cat with two raised tails, a midnight coat of
        // stars, glowing teal stripes and tail tips, gold eyes, a crescent moon on its brow). It glows and floats.
        // Motions: 0 idle, 1 sit, 2 walk, 3 brace, 4 run.
        return {"gedit/e01/chara/c04fam.chr", 1.0f, 0, 1, 2, 4, false, false, true};
    }
    if (index == 5) {
        // The Moon Sea's one-eyed machine under a name of its own (c04bot.mod.gltf: spikes gone, moon-white and brass,
        // a round teal eye). Its own motions: 0 idle, 1 walk (it rolls; the walk serves for running too).
        return {"dun/monstor/c04bot.chr", 0.45f, 0, 0, 1, 1, false};
    }
    if (index == 4) {
        // Xiao's rig under a name of its own (c04fox.mod.gltf: a fennec, big ears, long muzzle, bushy black-tipped
        // tail). Motions: 0 idle, 1 sit, 2 walk, 3 brace, 4 run.
        return {"gedit/e01/chara/c04fox.chr", 1.0f, 0, 1, 2, 4, false, false, false, 0.1786f, 0.6f};
    }
    if (index == 3) {
        // Xiao's rig under a name of its own (c04hcat.mod.gltf: slate tabby, white paws, green eyes, a navy
        // sailor's collar). Motions: 0 idle, 1 sit, 2 walk, 3 brace, 4 run.
        return {"gedit/e01/chara/c04hcat.chr", 1.1f, 0, 1, 2, 4, false};
    }
    if (index == 2) {
        // Xiao's rig under a name of its own (c04hare.mod.gltf: long ears, a puff of a tail, silver with a gold
        // crescent). Motions: 0 idle, 1 sit, 2 walk, 3 brace, 4 run; it hops as it goes.
        return {"gedit/e01/chara/c04hare.chr", 0.95f, 0, 1, 4, 4, false, true, false, 0.4583f, 0.4583f}; // always bounds
    }
    if (index == 1) {
        // Mr. Moustache's rig under a name of its own (c04owl.mod.gltf: tawny, no moustache, brows or glasses).
        // Motions: 0 idle, 1 take off, 2 flapping flight.
        return {"gedit/e02/chara/c04owl.chr", 0.5f, 0, 0, 2, 2, true};
    }
    // Xiao's rig under a name of its own (c04dog.mod.gltf), with the festival bandana once Inseparable.
    // Motions: 0 idle, 1 sit, 2 walk, 3 brace, 4 run.
    return {Inseparable("dog") ? "gedit/e01/chara/c04dogb.chr" : "gedit/e01/chara/c04dog.chr", 1.3f, 0, 1, 2, 4, false, false, false, 0.1667f, 0.5769f};
}

int HomeTown(int index) {
    return index == 0 ? 0 : index == 1 ? 1 : index == 2 ? kBrownboo : index == 3 ? kQueens : index == 4 ? kMuska : index == 5 ? kYellow : index == 6 || index == 7 ? 0 : -1;
}

int CatBaitLoss(int percent) {
    if (!Active("cat")) {
        return percent;
    }
    return Loyal("cat") ? percent / 2 : percent * 2 / 3;
}

bool s_bot_saved = false; // the bot held a weapon together this dungeon visit

float BotWear(float old_whp, float new_whp, float max_whp) {
    if (!Active("bot") || max_whp <= 0.0f) {
        return new_whp;
    }
    if (new_whp <= 0.0f) {
        if (s_bot_saved) {
            return new_whp;
        }
        s_bot_saved = true;
        s_notice = LocalizeFormat(Text("bot.saved", "%1 clamps your weapon together. It holds, just barely!"), {DisplayName(5)});
        s_notice_frames = 0;
        SndSePlay(SE_WEAPON_REPAIR, -1, 0);
        std::println("companions: the bot holds a weapon together");
        return std::min(max_whp, Loyal("bot") ? 5.0f : 1.0f);
    }
    const float warn = max_whp * 0.25f;
    if (old_whp > warn && new_whp <= warn) {
        s_notice = LocalizeFormat(Text("bot.warn", "%1 beeps a warning: your weapon is wearing thin."), {DisplayName(5)});
        s_notice_frames = 0;
        std::println("companions: the bot warns of wear");
    }
    return new_whp;
}

bool FamiliarWards(int ailment) {
    if (!Active("familiar") || NowDngMap == nullptr || NowDngMap->map_type != 1) {
        return false; // no ability on a boss's floor
    }
    if (std::rand() % 100 >= (Loyal("familiar") ? 30 : 20)) {
        return false;
    }
    const char *key = "familiar.ward_strength";
    const char *english = "%1's starlight flares, and your strength holds!";
    if (ailment == AILMENT_POISON) {
        key = "familiar.ward_poison";
        english = "%1's starlight flares, and the poison fades away!";
    } else if (ailment == AILMENT_CURSE) {
        key = "familiar.ward_curse";
        english = "%1's starlight flares, and the curse breaks apart!";
    } else if (ailment == AILMENT_GOO) {
        key = "familiar.ward_goo";
        english = "%1's starlight flares, and the goo melts away!";
    } else if (ailment == AILMENT_FREEZE) {
        key = "familiar.ward_freeze";
        english = "%1's starlight flares, and the frost melts away!";
    }
    s_notice = LocalizeFormat(Text(key, english), {DisplayName(6)});
    s_notice_frames = 0;
    SndSePlay(SE_SPARKLE, -1, 0);
    std::println("companions: the familiar wards off ailment {}", ailment);
    return true;
}

int EggStage() {
    const Record *record = GetRecord(false);
    if (record == nullptr) {
        return 0;
    }
    if (((record->met >> 7) & 1) != 0) {
        return 2;
    }
    return (record->quest & kEggFound) != 0 ? 1 : 0;
}

bool EggWaitsHere(int map_no, int floor) {
    return map_no == kDemonShaft && std::max(floor, 0) >= s_egg_floor && MenuUnlocked() && EggStage() == 0; // -1: not set yet, B1
}

bool EggHatchesHere(int map_no, int floor) {
    return map_no == kDemonShaft && std::max(floor, 0) >= s_hatch_floor && EggStage() == 1;
}

void EggFound() {
    Record *record = GetRecord(false);
    if (record == nullptr || EggStage() != 0) {
        return;
    }
    record->quest |= kEggFound;
    s_notice = Text("dragon.egg_found", "A dark egg, warm to the touch, lies among the rubble. You take it along.");
    s_notice_next = Text("dragon.egg_deeper", "Something stirs inside. Perhaps it longs for the depths below.");
    s_notice_frames = 0;
    SndSePlay(SE_SPARKLE, -1, 0);
    std::println("companions: the dragon egg is found");
}

void EggHatched() {
    Record *record = GetRecord(false);
    if (record == nullptr || EggStage() != 1) {
        return;
    }
    record->met |= 1u << 7;
    record->name_due |= 1u << 7; // named on the next visit to a town
    record->active = 8; // the hatchling will not leave Toan's side; whoever was along goes home
    s_notice = Text("dragon.hatched", "The egg cracks open, and a tiny dragon of the abyss blinks up at you!");
    s_notice_next = Text("dragon.joined", "The Abyssal Dragon has joined your Companions");
    s_notice_frames = 0;
    SndSePlay(SE_SPARKLE, -1, 0);
    std::println("companions: the dragon has hatched");
}

Look EggLook() {
    // The Demon Shaft's egg-crawler's shell alone (c04egg: legs, head and underside hidden; obsidian, glowing violet
    // spots, an ember seam). Its idle (0) only stirs the shell.
    return {"dun/monstor/c04egg.chr", 0.4f, 0, 0, 0, 0, false, false, false};
}

int DragonBreath(int map_no) {
    if (!Active("dragon") || NowDngMap == nullptr || NowDngMap->map_type != 1) {
        return 0; // no breath on a boss's floor
    }
    const int damage = (std::clamp(map_no, 0, kDemonShaft) + 1) * 12; // deeper dungeons, hotter fire (a bomb is x30)
    return Loyal("dragon") ? damage * 3 / 2 : damage;
}

int DragonBreathWait() {
    return Loyal("dragon") ? 480 : 720;
}

float DragonReach() {
    return s_dragon_reach * (Loyal("dragon") ? 1.25f : 1.0f);
}

int CatFishPoints(int points) {
    if (!Active("cat") || points <= 0) {
        return points;
    }
    return points + std::max(1, points * (Loyal("cat") ? 30 : 15) / 100);
}

int HareGilda(int gold) {
    if (gold <= 0 || !Active("hare")) {
        return gold;
    }
    return gold + std::max(1, gold * (Loyal("hare") ? 30 : 15) / 100);
}

int HareLuck() {
    return !Active("hare") ? 0 : Loyal("hare") ? 4 : 2;
}

bool HareInForest(int map_no) {
    const Record *record = GetRecord(false);
    return map_no == 1 && record != nullptr && MenuUnlocked() && (record->quest & kHareAsked) != 0 &&
           (record->quest & kHareFound) == 0;
}

float HareWaitAway() {
    return 80.0f;
}

void HareFound() {
    Record *record = GetRecord(false);
    if (record == nullptr || (record->quest & kHareFound) != 0) {
        return;
    }
    record->quest |= kHareFound;
    s_notice = Text("hare.found", "The Moon Hare! It sniffs your hand, then bounds off home to Brownboo.");
    s_notice_frames = 0;
    std::println("companions: the hare is found");
}

void DungeonNoticeDraw() {
    if (s_notice.empty()) {
        return;
    }
    if (++s_notice_frames > kNoticeFrames) {
        s_notice = std::move(s_notice_next);
        s_notice_next.clear();
        s_notice_frames = 0;
        return;
    }
    if (!s_notice_ready) {
        // As InitSystemMes sets up the item-get window, with two lines.
        s_notice_ready = true;
        s_notice_mes.Preset(MES_PRESET_SYSTEM);
        s_notice_mes.fukidashi = false;
        s_notice_mes.stay_frame = true;
        s_notice_mes.text_rate = 0;
        s_notice_mes.text_rate_set = 0;
        s_notice_mes.page_arrow = false;
        s_notice_mes.fade_speed = 1.0f;
        s_notice_mes.columns = 40;
        s_notice_mes.rows = 2;
        s_notice_mes.centre_rows = false;
        s_notice_mes.style = MES_EDGE_BLACK;
        s_notice_mes.tex_buff = s_notice_glyphs.data();
        s_notice_mes.tex_block = 26;
    }
    if (s_notice_frames == 1) {
        std::string lines;
        for (const std::string &line : dc::dialog::BuildWrappedSlice(s_notice, 300.0f).wrapped_markup_lines) {
            lines += (lines.empty() ? "" : "\n") + line;
        }
        s_notice_file.Set(0, lines);
        s_notice_mes.SetBuff(s_notice_file.Data());
        if (SystemMes != nullptr) {
            s_notice_mes.SetBuff_system(SystemMes);
        }
        s_notice_mes.mes_made = -1;
        s_notice_mes.MakeMesWin(0);
    }
    s_notice_mes.Step();
    TexManager.ReloadTexture(Vif1Packet, s_notice_mes.tex_block);
    setbilinear(0);
    // Centred as SystemMesDraw centres the item-get line, raised by the second line.
    s_notice_mes.text_x = 320 - s_notice_mes.text_columns * 14 / 2;
    s_notice_mes.text_y = 345 - (s_notice_mes.text_rows - 1) * s_notice_mes.char_height;
    s_notice_mes.auto_pos = MES_POS_BOTTOM;
    s_notice_mes.DrawMesWin();
}

void BubbleShow(std::string_view text, std::span<const std::string> choices, int cursor) {
    std::string page;
    int         rows = 0;
    auto        add = [&](std::string_view line) {
        page += rows++ > 0 ? "\n" : "";
        page += line;
    };
    for (const std::string &line : dc::dialog::BuildWrappedSlice(text, kBubbleWidth).wrapped_markup_lines) {
        add(line);
    }
    const int first_choice = rows;
    for (const std::string &choice : choices) {
        add(choice);
    }

    if (page != s_bubble_shown) {
        if (s_bubble_retail == nullptr) {
            s_bubble_retail = EditMes1.buff;
            EditMes1.fade = 0.0f; // grows in as a villager's bubble does
            EditMes1.fade_in = true;
        }
        s_bubble_shown = page;
        s_bubble_file.Set(0, page);
        EditMes1.SetBuff(s_bubble_file.Data());
        // Choices show whole, as retail's prompt does; a page of text types out.
        EditMes1.text_rate = choices.empty() ? EditMes1.text_rate_set : 0.0f;
        EditMes1.mes_made = -1;
        EditMes1.MakeMesWin(0);
    }
    EditMes1.cursor_row = choices.empty() ? -1 : first_choice + cursor;
    ClsMesSetChoiceRows(choices.empty() ? nullptr : &EditMes1, first_choice);

    // Placed as retail places a choice prompt: no tail, at the bottom of the screen.
    int position[4];
    EditMes1.tail_on = false;
    EditMes1.auto_pos = MES_POS_BOTTOM;
    EditMes1.AutoSetSub(Chara, Chara, position);
    EditMes1.AutoSet(position);
}

bool BubbleTyped() {
    return s_bubble_retail != nullptr && EditMes1.State() == CLSMES_SHOWN;
}

void BubbleFinish() {
    EditMes1.text_rate = 0.0f;
}

void BubbleDraw() {
    if (s_bubble_retail == nullptr) {
        return;
    }
    EditMes1.Step();
    TexManager.ReloadTexture(Vif1Packet, EditMes1.tex_block);
    EditMes1.DrawMesWin();
}

void BubbleHide() {
    if (s_bubble_retail == nullptr) {
        return;
    }
    // Left as EdCloseTalkMes leaves it, ready for the next villager.
    EditMes1.SetBuff(s_bubble_retail);
    s_bubble_retail = nullptr;
    s_bubble_shown.clear();
    EditMes1.cursor_row = -1;
    ClsMesSetChoiceRows(nullptr, 0);
    EditMes1.text_rate = EditMes1.text_rate_set;
    EditMes1.mes_made = -1;
    EditMes1.waiting = false;
    EditMes1.fade = 0.0f;
    EditMes1.fade_in = true;
}

bool OwlMarksChest(const float *pos) {
    if (!Active("owl")) {
        return false;
    }
    // Hashed from where the chest stands, so the same chests show on every frame of the map.
    u32 h = static_cast<u32>(static_cast<int>(pos[0])) * 73856093u ^ static_cast<u32>(static_cast<int>(pos[2])) * 19349663u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return h % 100 < (Loyal("owl") ? 65u : 35u);
}

void FloorPicked() {
    s_floor_picked = true;
    s_bot_saved = false; // a new dungeon visit
}

void FloorChanged(int from_floor, int to_floor) {
    const bool picked = s_floor_picked;
    s_floor_picked = false;
    Record *record = GetRecord(false);
    if (picked || record == nullptr || from_floor < 0 || to_floor != from_floor + 1 || record->active == 0 ||
        record->active > kRoster.size() || !Unlocked(record->active - 1)) {
        return;
    }
    AddBond(*record, record->active - 1, 1);
}

bool Pet(int index) {
    Record *record = GetRecord(false);
    if (record == nullptr || !Unlocked(index) || record->pet_day[index] == DayStamp()) {
        return false;
    }
    record->pet_day[index] = DayStamp();
    AddBond(*record, index, 1);
    return true;
}

bool FedToday(int index) {
    const Record *record = GetRecord(false);
    return record != nullptr && index >= 0 && index < static_cast<int>(kRoster.size()) && record->fed_day[index] == DayStamp();
}

void Feed(int index) {
    Record *record = GetRecord(false);
    if (record == nullptr || !Unlocked(index) || record->fed_day[index] == DayStamp()) {
        return;
    }
    record->fed_day[index] = DayStamp();
    AddBond(*record, index, 2);
}

std::string TakeBondNews() {
    Record *record = GetRecord(false);
    if (record == nullptr || record->news_stage == 0 || record->news_index >= kRoster.size()) {
        return {};
    }
    const int stage = record->news_stage - 1;
    const int index = record->news_index;
    record->news_stage = 0;
    if (stage == 2) {
        return LocalizeFormat(Text("bond.news.inseparable", "You and %1 are now Inseparable!"), {DisplayName(index)});
    }
    return LocalizeFormat(Text("bond.news.loyal", "%1 is now Loyal! Its ability is at full strength."), {DisplayName(index)});
}

void SetWithParty(int index, bool with_party) {
    Record *record = Unlocked(index) ? GetRecord(true) : nullptr;
    if (record != nullptr) {
        record->active = with_party ? static_cast<u8>(index + 1) : 0;
    }
}

void JournalOpen() {
    s_selected = 0;
    s_cursor.SnapTo(48.0f, static_cast<float>(kListY - 2));
}

bool JournalKey() {
    const int count = static_cast<int>(kRoster.size());
    if (GamePad.Down(PAD_CIRCLE)) {
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return true;
    }
    if (GamePad.Down(PAD_UP)) {
        s_selected = (s_selected + count - 1) % count;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }
    if (GamePad.Down(PAD_DOWN)) {
        s_selected = (s_selected + 1) % count;
        ComMenuSePlay(MENU_SOUND_CURSOR);
    }
    if (GamePad.Down(PAD_CROSS)) {
        Record *record = Unlocked(s_selected) ? GetRecord(true) : nullptr;
        if (record == nullptr) {
            ComMenuSePlay(MENU_SOUND_REFUSE);
        } else {
            const bool with_party = record->active == s_selected + 1;
            record->active = with_party ? 0 : static_cast<u8>(s_selected + 1);
            ComMenuSePlay(MENU_SOUND_CONFIRM);
        }
    }
    return false;
}

void JournalDraw() {
    constexpr float header_scale = 0.92f;
    constexpr float body_scale = 0.84f;
    constexpr int   left_x = 92;
    constexpr int   divider_x = 300; // clear of the list header's "[ n/ 8]" counter
    constexpr int   right_x = 316;
    constexpr int   right_w = 240;

    ui::TrackerWindow::DrawPaper(64, 91, 512, 262, 0x80);
    ui::TrackerWindow::DrawStoneBanner(ui::Rect(150, 74, 340, 28), 0x80, 0x80, Text("title", "JOURNAL: COMPANIONS"));
    ui::Divider::DrawVertical(divider_x, 132, 338, 0x80);

    int found = 0;
    for (int i = 0; i < static_cast<int>(kRoster.size()); i++) {
        found += Unlocked(i) ? 1 : 0;
    }
    ui::Label(Text("list", "COMPANIONS"), ui::ColorYellow, ui::Alignment::Left, true, header_scale).Draw(left_x, 128, 0x80);
    ui::DrawCounter(left_x + 112, 128, found, static_cast<int>(kRoster.size()), body_scale);

    const Record *record = GetRecord(false);
    const int     active = record != nullptr ? record->active : 0;

    for (int i = 0; i < static_cast<int>(kRoster.size()); i++) {
        const int  row_y = kListY + i * kListSpacing;
        const bool selected = i == s_selected;
        const u32  color = selected ? ui::ColorYellow : ui::ColorWhite;
        const std::string name = Unlocked(i) ? DisplayName(i) : i == 7 && EggStage() == 1 ? Text("dragon.egg", "Dark Egg") : "??????";
        ui::Label(name, color, ui::Alignment::Left, true, body_scale).Draw(left_x, row_y, selected ? 0x80 : 0x58);
        if (active == i + 1) {
            ui::Label("*", ui::ColorGold, ui::Alignment::Left, true, body_scale).Draw(left_x - 14, row_y, 0x80);
        }
    }

    if (s_selected == 7 && EggStage() == 1) {
        // The dragon's egg, carried but not hatched yet.
        ui::Label(Text("dragon.egg", "Dark Egg"), ui::ColorYellow, ui::Alignment::Left, true, header_scale).Draw(right_x, 132, 0x80);
        Paragraph(Text("dragon.egg_about", "Found in the Demon Shaft, and warm to the touch. Something stirs inside whenever you go deeper."),
                  right_x, 166, right_w, body_scale);
    } else if (!Unlocked(s_selected)) {
        ui::Label("??????", ui::ColorYellow, ui::Alignment::Left, true, header_scale).Draw(right_x, 132, 0x80);
        Paragraph(Text("locked", "Not found yet. Each companion waits somewhere in its own region."), right_x, 166, right_w, body_scale);
    } else {
        const int i = s_selected;
        ui::Label(DisplayName(i), ui::ColorYellow, ui::Alignment::Left, true, header_scale).Draw(right_x, 132, 0x80);
        int y = 160;
        // The kind of animal, under a name the player gave it (the dog's); the others go by their kind.
        if (DisplayName(i) != RosterText(i, "name", kRoster[i].name)) {
            ui::Label(RosterText(i, "name", kRoster[i].name), ui::ColorGold, ui::Alignment::Left, true, body_scale).Draw(right_x, y, 0x80);
            y += 28;
        }
        ui::Label(Text("home", "Home"), ui::ColorGold, ui::Alignment::Left, true, body_scale).Draw(right_x, y, 0x80);
        y = Paragraph(RosterText(i, "home", kRoster[i].home), right_x + 70, y, right_w - 70, body_scale);
        y += 4;
        ui::Label(Text("ability", "Ability"), ui::ColorGold, ui::Alignment::Left, true, body_scale).Draw(right_x, y, 0x80);
        y = Paragraph(RosterText(i, "ability", kRoster[i].ability), right_x + 70, y, right_w - 70, body_scale);
        y += 4;
        const int points = record != nullptr ? record->bond[i] : 0;
        const int stage = StageFor(points);
        const std::array<std::string, 3> stages = {Text("bond.friendly", "Friendly"), Text("bond.loyal", "Loyal"),
                                                   Text("bond.inseparable", "Inseparable")};
        std::string bond = stages[stage];
        if (stage + 1 < static_cast<int>(kStagePoints.size())) {
            bond += "  " + std::to_string(points) + "/" + std::to_string(kStagePoints[stage + 1]);
        }
        ui::Label(Text("bond", "Bond"), ui::ColorGold, ui::Alignment::Left, true, body_scale).Draw(right_x, y, 0x80);
        ui::Label(bond, stage > 0 ? ui::ColorYellow : ui::ColorWhite, ui::Alignment::Left, true, body_scale).Draw(right_x + 70, y, 0x80);

        const bool        with_party = active == i + 1;
        const std::string status = with_party ? Text("status.party", "With the party") : Text("status.home", "At home");
        const std::string action = with_party ? Text("action.home", "Send home") : Text("action.party", "Take along");
        const int status_y = std::max(290, y + 30); // below the bond line however far the text above ran
        ui::Label(status, with_party ? ui::ColorYellow : ui::ColorWhite, ui::Alignment::Left, true, body_scale).Draw(right_x, status_y, 0x80);
        ui::BevelButton::Draw(ui::Rect(right_x, status_y + 22, 200, 26), action);
    }

    ui::Label(Text("controls", kJournalControls), ui::ColorWhite, ui::Alignment::Center).Draw(320, 418, 0x80);

    const int sel_y = kListY + s_selected * kListSpacing;
    s_brackets.Draw(ui::Rect(left_x - 4, sel_y - 1, 152, 20), 0x80);
    s_cursor.SetTarget(48.0f, static_cast<float>(sel_y - 2));
    s_cursor.Draw(0x80);
}

void AppendStrings(std::vector<std::pair<std::string, std::string>> &out) {
    const std::array<std::pair<const char *, const char *>, 24> entries = {{
        {"companions.title", "JOURNAL: COMPANIONS"},
        {"companions.list", "COMPANIONS"},
        {"companions.locked", "Not found yet. Each companion waits somewhere in its own region."},
        {"companions.home", "Home"},
        {"companions.ability", "Ability"},
        {"companions.bond", "Bond"},
        {"companions.bond.friendly", "Friendly"},
        {"companions.bond.loyal", "Loyal"},
        {"companions.bond.inseparable", "Inseparable"},
        {"companions.bond.news.loyal", "%1 is now Loyal! Its ability is at full strength."},
        {"companions.bond.news.inseparable", "You and %1 are now Inseparable!"},
        {"companions.status.party", "With the party"},
        {"companions.status.home", "At home"},
        {"companions.action.home", "Send home"},
        {"companions.action.party", "Take along"},
        {"companions.controls", kJournalControls},
        {"companions.unlocked", "New system unlocked: Companions"},
        {"companions.speaker.renee", "Renee"},
        {"companions.speaker.fairy_king", "Fairy King"},
        {"companions.reunion.bark", "Woof! Woof!\nBarking rings out from the direction of your house."},
        {"companions.reunion.run", "A dog bounds across the square and leaps up at you, tail wagging. It is the dog you grew up with, back from the Atla at last."},
        {"companions.reunion.renee", "It waited for you all this time, dear. Even sealed away, it never stopped looking for you."},
        {"companions.reunion.name", "What will you call the dog?"},
        {"companions.reunion.fairy_king", "A friend at your side lightens the road. Open the Journal and choose Companions to decide who travels with you. Only one may come along at a time."},
    }};
    for (const auto &[key, english] : entries) {
        out.emplace_back(key, english);
    }
    const std::array<std::pair<const char *, const char *>, 22> town = {{
        {"companions.town.pet", "Pet"},
        {"companions.town.feed", "Feed"},
        {"companions.town.send_home", "Send home"},
        {"companions.town.take_along", "Take along"},
        {"companions.town.leave", "Leave it be"},
        {"companions.town.dog.fed", "%1 gobbles it up and licks the bowl clean."},
        {"companions.town.dog.no_food", "Nothing %1 would eat. Bread, Cheese or Premium Chicken would do."},
        {"companions.town.dog.not_hungry", "%1 has eaten today and isn't hungry."},
        {"companions.town.dog.petted", "%1 rolls over, tail thumping the ground."},
        {"companions.town.dog.went_home", "%1 trots off toward home."},
        {"companions.town.dog.came_along", "%1 bounds to your side, ready to go."},
        {"companions.town.owl.fed", "%1 snaps it up and fluffs out its feathers."},
        {"companions.town.owl.no_food", "Nothing %1 would eat. A Battan, a Minon or Premium Chicken would do."},
        {"companions.town.owl.not_hungry", "%1 has eaten today and only blinks at you."},
        {"companions.town.owl.petted", "%1 closes its eyes and leans into your hand."},
        {"companions.town.owl.went_home", "%1 flies off toward the Wise Owl shop."},
        {"companions.town.owl.came_along", "%1 hops onto your shoulder, ready to go."},
        {"companions.owl.hoot", "Hoo... hoo...\nA soft call drifts down from beside the Wise Owl shop."},
        {"companions.owl.lands", "A small brown owl glides down and lands on your arm. Its wing, hurt when you found it in the forest, has mended, and its nest is safe in Matataki."},
        {"companions.owl.elder", "Hoo-hoo! That one has been watching for you. Sharp eyes, too: take it along and it will spy out treasure chests you have not found yet."},
        {"companions.owl.joined", "The Woodland Owl has joined your Companions"},
        {"companions.speaker.moustache", "Mr. Moustache"},
    }};
    for (const auto &[key, english] : town) {
        out.emplace_back(key, english);
    }
    const std::array<std::pair<const char *, const char *>, 14> hare = {{
        {"companions.hare.errand", "Errand: find the Moon Hare in Wise Owl Forest"},
        {"companions.hare.joined", "The Moon Hare has joined your Companions"},
        {"companions.hare.rustle", "A Brownboo hurries over from the Moon Fruit chamber, holding a half-eaten fruit. Our ancestors came down from the moon, it says, and so did one hare."},
        {"companions.speaker.keeper", "Moon Fruit Keeper"},
        {"companions.hare.keeper", "Human! Have you seen a hare with a moon on its brow? It ate my Moon Fruits for years, then fled to Wise Owl Forest when the monsters came. Please bring it home!"},
        {"companions.hare.waiting", "A silver hare sits up among the Moon Fruits, ears high. It is the one you found in the forest, home at last."},
        {"companions.hare.thanks", "You found it! It came home by itself, and look, it follows you. Take it along: Moon Hares bring luck, more Gilda and now and then something rare."},
        {"companions.hare.found", "The Moon Hare! It sniffs your hand, then bounds off home to Brownboo."},
        {"companions.town.hare.fed", "%1 nibbles it down to the last crumb, whiskers twitching."},
        {"companions.town.hare.no_food", "Nothing %1 would eat. A Carrot, a Potato Cake or Bread would do."},
        {"companions.town.hare.not_hungry", "%1 has eaten today and only twitches its nose at you."},
        {"companions.town.hare.petted", "%1 flattens its long ears and leans into your hand."},
        {"companions.town.hare.went_home", "%1 bounds off toward its burrow."},
        {"companions.town.hare.came_along", "%1 hops to your side, ready to go."},
    }};
    for (const auto &[key, english] : hare) {
        out.emplace_back(key, english);
    }
    const std::array<std::pair<const char *, const char *>, 11> cat = {{
        {"companions.cat.mew", "Mrrow?\nA meow drifts up from the docks by Ruty's fish store."},
        {"companions.cat.pier", "A slate-grey cat pads up the pier and winds round your legs. The cat from the Shipwreck is home!"},
        {"companions.speaker.xiao", "Xiao"},
        {"companions.cat.xiao", "Meow! It says it knows every spot where the fish bite. Let's take it with us!"},
        {"companions.cat.joined", "The Harbor Cat has joined your Companions"},
        {"companions.town.cat.fed", "%1 wolfs it down and washes its whiskers."},
        {"companions.town.cat.no_food", "Nothing %1 would eat. A Petite Fish, Cheese or Premium Chicken would do."},
        {"companions.town.cat.not_hungry", "%1 has eaten today and only flicks its tail at you."},
        {"companions.town.cat.petted", "%1 purrs and butts its head against your hand."},
        {"companions.town.cat.went_home", "%1 strolls off toward the fish store."},
        {"companions.town.cat.came_along", "%1 trots to your side, tail held high."},
    }};
    for (const auto &[key, english] : cat) {
        out.emplace_back(key, english);
    }
    const std::array<std::pair<const char *, const char *>, 11> fox = {{
        {"companions.fox.yip", "Yip! Yip!\nA small bark sounds from the shade by the oasis."},
        {"companions.fox.shade", "A sandy little fox with enormous ears peeks out of the shade. The fox from the temple is home!"},
        {"companions.speaker.ungaga", "Ungaga"},
        {"companions.fox.ungaga", "A desert fox always knows where the water is. Take it with you, and the sun won't dry you out."},
        {"companions.fox.joined", "The Desert Fox has joined your Companions"},
        {"companions.town.fox.fed", "%1 snaps it up and licks its whiskers."},
        {"companions.town.fox.no_food", "Nothing %1 would eat. Scorpion Jerky, a Battan or Premium Chicken would do."},
        {"companions.town.fox.not_hungry", "%1 has eaten today and only twitches its ears at you."},
        {"companions.town.fox.petted", "%1 flattens its big ears and nuzzles your hand."},
        {"companions.town.fox.went_home", "%1 slips off toward its den by the oasis."},
        {"companions.town.fox.came_along", "%1 pads to your side, ears held high."},
    }};
    for (const auto &[key, english] : fox) {
        out.emplace_back(key, english);
    }
    const std::array<std::pair<const char *, const char *>, 13> bot = {{
        {"companions.bot.beep", "Beep... beep-boop!\nA whirring sound comes from the Lookout."},
        {"companions.bot.wheels", "A little moon robot clanks up, its eye blinking. The parts from the Moon Sea, put back together!"},
        {"companions.speaker.osmond", "Osmond"},
        {"companions.bot.osmond", "Good as new! It'll watch your weapons and catch one before it breaks."},
        {"companions.bot.joined", "The Lunar Bot has joined your Companions"},
        {"companions.bot.saved", "%1 clamps your weapon together. It holds, just barely!"},
        {"companions.bot.warn", "%1 beeps a warning: your weapon is wearing thin."},
        {"companions.town.bot.fed", "%1 takes the powder in a puff and its eye glows bright."},
        {"companions.town.bot.no_food", "Nothing %1 can use. It runs on Repair Powder."},
        {"companions.town.bot.not_hungry", "%1 is fully charged today and only blinks at you."},
        {"companions.town.bot.petted", "%1 beeps happily and spins in a little circle."},
        {"companions.town.bot.went_home", "%1 clanks off toward the Lookout."},
        {"companions.town.bot.came_along", "%1 rolls to your side, eye blinking."},
    }};
    for (const auto &[key, english] : bot) {
        out.emplace_back(key, english);
    }
    const std::pair<const char *, const char *> familiar[] = {
        {"companions.dragon.egg_found", "A dark egg, warm to the touch, lies among the rubble. You take it along."},
        {"companions.dragon.egg_deeper", "Something stirs inside. Perhaps it longs for the depths below."},
        {"companions.dragon.hatched", "The egg cracks open, and a tiny dragon of the abyss blinks up at you!"},
        {"companions.dragon.joined", "The Abyssal Dragon has joined your Companions"},
        {"companions.dragon.egg", "Dark Egg"},
        {"companions.dragon.egg_about", "Found in the Demon Shaft, and warm to the touch. Something stirs inside whenever you go deeper."},
        {"companions.town.dragon.fed", "%1 crunches it up, and embers glow along its belly."},
        {"companions.town.dragon.no_food", "Nothing %1 would eat. A Fire Gem, Bomb Nuts or Premium Chicken would do."},
        {"companions.town.dragon.not_hungry", "%1 has eaten today and only blinks its violet eyes at you."},
        {"companions.town.dragon.petted", "%1 curls its tail round your arm and puffs a warm little cloud of smoke."},
        {"companions.town.dragon.went_home", "%1 glides off toward the shadows behind your house."},
        {"companions.town.dragon.came_along", "%1 coils round its orb and floats to your side."},
        {"companions.familiar.chime", "A soft chime rings out by Dran's Windmill, though no bell hangs there."},
        {"companions.familiar.starlight", "Starlight gathers into a two-tailed cat. Its memories restored, it has slipped out of time!"},
        {"companions.speaker.ruby", "Ruby"},
        {"companions.familiar.ruby", "A familiar! A mage's friend from long ago. Its starlight wards off curses and other ills."},
        {"companions.familiar.joined", "The Lost Familiar has joined your Companions"},
        {"companions.familiar.ward_poison", "%1's starlight flares, and the poison fades away!"},
        {"companions.familiar.ward_curse", "%1's starlight flares, and the curse breaks apart!"},
        {"companions.familiar.ward_goo", "%1's starlight flares, and the goo melts away!"},
        {"companions.familiar.ward_freeze", "%1's starlight flares, and the frost melts away!"},
        {"companions.familiar.ward_strength", "%1's starlight flares, and your strength holds!"},
        {"companions.town.familiar.fed", "%1 laps it up, and stars shimmer along its tails."},
        {"companions.town.familiar.no_food", "Nothing %1 would take. Holy Water, a Fish Candy or Cheese would do."},
        {"companions.town.familiar.not_hungry", "%1 has eaten today and only blinks its golden eyes at you."},
        {"companions.town.familiar.petted", "%1 purrs, and its stripes glow a little brighter."},
        {"companions.town.familiar.went_home", "%1 drifts off toward Dran's Windmill."},
        {"companions.town.familiar.came_along", "%1 floats to your side, both tails curling."},
    };
    for (const auto &[key, english] : familiar) {
        out.emplace_back(key, english);
    }
    for (const Companion &companion : kRoster) {
        const std::string stem = std::string("companions.") + companion.key;
        out.emplace_back(stem + ".name", companion.name);
        out.emplace_back(stem + ".home", companion.home);
        out.emplace_back(stem + ".ability", companion.ability);
    }
}

} // namespace dc::game::companions
