#include "companions.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>
#include <print>
#include <string>
#include <span>
#include <string_view>
#include <vector>

#include "clsmes.hpp"
#include "dialog/framework.hpp"
#include "dngstatusdata.hpp"
#include "dun/gameloop.hpp"
#include "editloop.hpp"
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
constexpr std::array<CompanionAtla, 6> kAtla = {{
    {0, 0, 96, 4, 97}, {0, 0, 97, 6, 98}, {0, 0, 98, 9, 99},
    {1, 1, 96, 2, 97}, {1, 1, 97, 5, 98}, {1, 1, 98, 10, 99},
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
};
static_assert(sizeof(Record) <= 64);

constexpr std::array<char, 4> kTag = {'C', 'o', 'T', '1'};

// Record::quest bits: the Brownboo keeper has asked Toan to find the hare; Toan has found it in the forest.
constexpr u8 kHareAsked = 1;
constexpr u8 kHareFound = 2;

constexpr int kBrownboo = 14; // MapNo of Brownboo Village (gedit/s04)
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

// shortcut: the dog, the owl and the hare can join so far; the others come with their own regions (roadmap step 7).
constexpr std::array<Companion, 8> kRoster = {{
    {"dog", "dog", "Childhood Dog", "Toan's house, Norune", "Picks up dropped items from further away."},
    {"owl", "owl", "Woodland Owl", "Tree beside the Wise Owl shop, Matataki", "Spots hidden treasure chests on the map."},
    {"hare", "hare", "Moon Hare", "Small burrow in Brownboo", "More Gilda and a little luck with rare attachments."},
    {"cat", "cat", "Harbor Cat", "Beside the fish merchant, Queens", "Small fishing and bait-saving bonuses."},
    {"fox", "fox", "Desert Fox", "Shaded den, Muska Lacka", "Thirst drops a little more slowly."},
    {"bot", "bot", "Lunar Bot", "Moon Factory, Yellow Drops", "Warns when a weapon is about to break."},
    {"familiar", "familiar", "Lost Familiar", "Restored shrine, Norune", "Small chance to resist status effects."},
    {"dragon", "dragon", "Abyssal Dragon", "Cavern near Toan's house", "Now and then breathes magic at enemies."},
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

std::string DisplayName(int index) {
    const Record *record = GetRecord(false);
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

constexpr std::array<const char *, 8> kDogNames = {"Pochi", "Biscuit", "Shiro", "Rocky", "Hachi", "Buddy", "Kuro", "Maple"};

enum Page : int { kBark, kRun, kRenee, kName, kUnlocked, kFairyKing, kPageCount };
enum OwlPage : int { kHoot, kLands, kElder, kJoined, kOwlPageCount };
enum HareAskPage : int { kRustle, kKeeper, kErrand, kHareAskCount };
enum HareJoinPage : int { kWaiting, kThanks, kHareJoined, kHareJoinCount };

// The scenes: 0 the dog's reunion, 1 the owl's arrival, 2 the keeper's errand, 3 the hare's arrival.
enum Scene : int { kDogScene, kOwlScene, kHareAskScene, kHareJoinScene };

int PageCount(int scene) {
    switch (scene) {
        case kOwlScene:
            return kOwlPageCount;
        case kHareAskScene:
            return kHareAskCount;
        case kHareJoinScene:
            return kHareJoinCount;
        default:
            return kPageCount;
    }
}

int s_scene = 0;     // whose scene (Scene)
int s_page = -1;     // -1 while the scene is not showing
int s_frames = 0;    // frames on the current page
int s_release = 0;   // frames the town stays locked after the scene, so its last press is not reused
int s_name = 0;

void FinishReunion() {
    Record *record = GetRecord(true);
    if (record != nullptr) {
        record->reunion = 1;
        record->active = 1;
        std::memset(record->dog_name, 0, sizeof(record->dog_name));
        std::strncpy(record->dog_name, kDogNames[s_name], sizeof(record->dog_name) - 1);
        std::println("companions: reunion done, {} is with the party", record->dog_name);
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

void ReunionStep(bool can_start) {
    if (s_page < 0) {
        if (s_release > 0) {
            s_release--;
        }
        if (can_start && s_release == 0 && MapNo == 0 && !MenuUnlocked() && Recovered(0)) {
            s_scene = 0;
            s_page = kBark;
            s_frames = 0;
            s_name = 0;
            std::println("companions: the dog's reunion begins");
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
        }
        return;
    }

    // Hold each page a moment so a button still held from before does not skip it.
    if (++s_frames < 20) {
        return;
    }

    if (s_scene == 0 && s_page == kName) {
        const int count = static_cast<int>(kDogNames.size());
        if (GamePad.Down(PAD_UP)) {
            s_name = (s_name + count - 1) % count;
            ComMenuSePlay(MENU_SOUND_CURSOR);
        }
        if (GamePad.Down(PAD_DOWN)) {
            s_name = (s_name + 1) % count;
            ComMenuSePlay(MENU_SOUND_CURSOR);
        }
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
                default:
                    FinishReunion();
                    break;
            }
        }
    }
}

bool ReunionShowing() {
    return s_page >= 0 || s_release > 0;
}

bool ReunionDraw() {
    if (s_page < 0) {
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

    if (s_scene == kDogScene && s_page == kName) {
        const std::vector<std::string> names(kDogNames.begin(), kDogNames.end());
        BubbleShow(Text("reunion.name", "What will you call the dog?"), names, s_name);
    } else {
        BubbleShow(text);
    }
    return true;
}

std::string Name(int index) {
    return DisplayName(index);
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
    if (index == 2) {
        // Xiao's rig under a name of its own (c04hare.mod.gltf: long ears, a puff of a tail, silver with a gold
        // crescent). Motions: 0 idle, 1 sit, 2 walk, 3 brace, 4 run; it hops as it goes.
        return {"gedit/e01/chara/c04hare.chr", 0.95f, 0, 1, 2, 4, false, true};
    }
    if (index == 1) {
        // Mr. Moustache's rig under a name of its own (c04owl.mod.gltf: tawny, no moustache, brows or glasses).
        // Motions: 0 idle, 1 take off, 2 flapping flight.
        return {"gedit/e02/chara/c04owl.chr", 0.5f, 0, 0, 2, 2, true};
    }
    // Xiao's rig under a name of its own (c04dog.mod.gltf), with the festival bandana once Inseparable.
    // Motions: 0 idle, 1 sit, 2 walk, 3 brace, 4 run.
    return {Inseparable("dog") ? "gedit/e01/chara/c04dogb.chr" : "gedit/e01/chara/c04dog.chr", 1.3f, 0, 1, 2, 4, false};
}

int HomeTown(int index) {
    return index == 0 ? 0 : index == 1 ? 1 : index == 2 ? kBrownboo : -1;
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
        s_notice.clear();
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
        return LocalizeFormat(Text("bond.news.inseparable", "%1 and you are now Inseparable!"), {DisplayName(index)});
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
        const std::string name = Unlocked(i) ? DisplayName(i) : "??????";
        ui::Label(name, color, ui::Alignment::Left, true, body_scale).Draw(left_x, row_y, selected ? 0x80 : 0x58);
        if (active == i + 1) {
            ui::Label("*", ui::ColorGold, ui::Alignment::Left, true, body_scale).Draw(left_x - 14, row_y, 0x80);
        }
    }

    if (!Unlocked(s_selected)) {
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
        const std::string action = with_party ? Text("action.home", "Send home") : Text("action.party", "Accompany party");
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
        {"companions.bond.news.inseparable", "%1 and you are now Inseparable!"},
        {"companions.status.party", "With the party"},
        {"companions.status.home", "At home"},
        {"companions.action.home", "Send home"},
        {"companions.action.party", "Accompany party"},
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
        {"companions.town.owl.went_home", "%1 flies off toward its tree."},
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
    for (const Companion &companion : kRoster) {
        const std::string stem = std::string("companions.") + companion.key;
        out.emplace_back(stem + ".name", companion.name);
        out.emplace_back(stem + ".home", companion.home);
        out.emplace_back(stem + ".ability", companion.ability);
    }
}

} // namespace dc::game::companions
