// Open World: people of the road. A merchant from Queens, by another road every day, with the game's own shop screen and
// what the next stretch asks for; a hunter by the Wise Owl Forest and a sailor down at the shore. Each has heard of a
// chest out there that is still shut (open_world_finds.cpp), so what is hidden can be asked after, and no map shows it.
#include "open_world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

#include <libvu0.h>

#include "character.hpp"
#include "clsmes.hpp"
#include "dataalloc.hpp"
#include "dataread.hpp"
#include "dialog/framework.hpp"
#include "dran_ride.hpp"
#include "ebattle.hpp"
#include "edit.hpp"
#include "editloop.hpp"
#include "editmapscript.hpp"
#include "frame.hpp"
#include "frameattr.hpp"
#include "gamepad.hpp"
#include "gameutil.hpp"
#include "itemdata.hpp"
#include "localize/localize.hpp"
#include "main.hpp"
#include "menu_draw.hpp"
#include "mglib.hpp"
#include "quest/custom_shop.hpp"
#include "savedata.hpp"
#include "snd.hpp"
#include "sound_effect.h"
#include "text/gametext.hpp"
#include "texture.hpp"

namespace dc::game::openworld {

namespace {

struct Line {
    const char *key, *text;
};
std::string Say(const Line &line) { return localize::LocalizeText(line.key, line.text); }

enum Who { kMerchant, kHunter, kSailor, kFolk };
struct Person {
    const char *model;
    Line        hello[2], bye;
};
constexpr Person kPeople[kFolk] = {
    {"gedit/e03/chara/p38a.chr",
     {{"world.merchant.hello", "Ho there, traveler! Queens has shops enough, so I take mine to the road. Have a look?"},
      {"world.merchant.again", "Still on your feet? Good! A traveler is a customer, as my father used to say."}},
     {"world.merchant.bye", "Safe roads! Tomorrow I'll be somewhere else."}},
    {"gedit/s01/chara/p20a.chr",
     {{"world.hunter.hello", "Quiet. These woods listen. Stay on the road after dark, unless you know your way."},
      {"world.hunter.again", "You walk lightly, for a village boy."}},
     {"world.hunter.bye", "Mind the trees."}},
    {"gedit/s34/chara/e209p77a.chr",
     {{"world.sailor.hello", "No ship, no captain, but plenty of shore! It's not a bad life, you know."},
      {"world.sailor.again", "Back again? The sea isn't going anywhere, and neither am I."}},
     {"world.sailor.bye", "Fair winds, mate!"}},
};
constexpr Line kAsk[] = {{"world.folk.trade", "Let me see your wares"}, {"world.folk.rumour", "Heard anything lately?"}, {"world.folk.leave", "I must be going"}};
constexpr Line kNoRumour = {"world.folk.no_rumour", "Not a thing. If there was ever anything left out there, you've found it."};

// The merchant's stops, one a day: a road (Roads in open_world_land.cpp), how far along it, the towns that must be open,
// and what he has there besides what he always has.
struct Good {
    int item, price;
};
struct Stop {
    int   road;
    float along;
    int   open;
    Good  goods[4];
};
constexpr Stop kStops[] = {
    {0, 0.36f, 0, {{ITEM_ANTIDOTE_DRINK, 90}, {ITEM_BOMB, 90}, {ITEM_STAMINA_DRINK, 330}, {ITEM_CARROT_COOKIE, 1100}}},
    {1, 0.42f, 0, {{ITEM_ANTIDOTE_DRINK, 90}, {ITEM_FIRE_GEM, 110}, {ITEM_TREASURE_KEY, 850}, {ITEM_GRASS_CAKE, 1100}}},
    {0, 0.62f, 1, {{ITEM_HOLY_WATER, 130}, {ITEM_FIRE_GEM, 110}, {ITEM_TREASURE_KEY, 850}, {ITEM_WITCH_PARFAIT, 1100}}},
    {1, 0.78f, 2, {{ITEM_SOAP, 110}, {ITEM_THUNDER_GEM, 110}, {ITEM_MIGHTY_HEALING, 330}, {ITEM_FISH_CANDY, 1100}}},
    {3, 0.55f, 3, {{ITEM_PREMIUM_WATER, 70}, {ITEM_ICE_GEM, 110}, {ITEM_MIGHTY_HEALING, 330}, {ITEM_SCORPION_JERKY, 1100}}},
    {4, 0.50f, 3, {{ITEM_PREMIUM_WATER, 70}, {ITEM_WIND_GEM, 110}, {ITEM_AUTO_REPAIR_POWDER, 220}, {ITEM_FLUFFY_DOUGHNUT, 1100}}},
};
constexpr Good kAlways[] = {{ITEM_BREAD, 25}, {ITEM_TASTY_WATER, 35}, {ITEM_REPAIR_POWDER, 25}, {ITEM_REVIVAL_POWDER, 110}, {ITEM_ESCAPE_POWDER, 25}};

constexpr Good kOfTown[] = {{ITEM_STAMINA_DRINK, 330}, {ITEM_MIGHTY_HEALING, 330}, {ITEM_TREASURE_KEY, 850}, {ITEM_AUTO_REPAIR_POWDER, 220}}; // what each village has to sell again once half of its wishes are met

constexpr int   kBlocks[kFolk] = {41, 42, 43}; // texture blocks that no town, house or mod uses
constexpr float kOffRoad = 62.0f, kNear = 24.0f, kSolid = 8.0f, kSeen = 1500.0f;
constexpr float kBubble = 380.0f;
enum { kIdle = 0, kTalks = 3 };

struct Folk {
    CDataAlloc2<1> buffer{-1};
    CCharacter     chara;
    bool           here = false;
    float          pos[3]{}, home = 0.0f, yaw = 0.0f; // in the loaded town's own units
} folk[kFolk];
int  near_by = -1;
bool looked = false; // for who is about in this map
bool met[kFolk]{};

// What is being said.
struct {
    int  who = -1, then = 0; // then: what follows the words
    char words[512]{};
    bool asks = false, all = false; // all: he did not wait for the end of it
    int  cursor = 0, t = 0;
} talk;
enum { kEnds, kAsks, kTrades };

// His words on this screen; in co-op they are on nobody else's, so nothing is decided by them there.
bool               up = false;
short             *retail = nullptr; // the villagers' messages, put back when the bubble goes
char               shown[1024];
short              bubble[2048]; // as the game's messages are; here, for its window keeps the address

void Bubble(const std::string &said, std::span<const std::string> choices, int cursor, CCharacter *who) {
    if (!Mine()) {
        return;
    }
    std::string page;
    int         rows = 0;
    const auto  add = [&](std::string_view line) { page += rows++ > 0 ? "\n" : "", page += line; };
    for (const std::string &line : dialog::BuildWrappedSlice(said, kBubble).wrapped_markup_lines) {
        add(line);
    }
    const int first = rows;
    for (const std::string &choice : choices) {
        add(choice);
    }
    if (page != shown) {
        if (!up) {
            up = true;
            EditMes1.fade = 0.0f;
            EditMes1.fade_in = true;
        }
        std::snprintf(shown, sizeof(shown), "%s", page.c_str());
        std::vector<s16> codes;
        text::GameTextEncode(page, codes);
        codes.resize(std::min(codes.size(), std::size(bubble) - 4));
        std::ranges::copy(std::array<short, 4>{1, 0, 0, 2}, bubble); // a file of one message, number 0: its text 2 past its own list
        std::ranges::copy(codes, bubble + 4);
        EditMes1.SetBuff(bubble);
        EditMes1.text_rate = choices.empty() ? EditMes1.text_rate_set : 0.0f;
        EditMes1.mes_made = -1;
        EditMes1.MakeMesWin(0);
    }
    EditMes1.cursor_row = choices.empty() ? -1 : first + cursor;
    ClsMesSetChoiceRows(choices.empty() ? nullptr : &EditMes1, first);
    // As the villagers' are: their words over them, the choices at the bottom.
    int at[4];
    EditMes1.tail_on = choices.empty();
    EditMes1.auto_pos = choices.empty() ? MES_POS_AUTO : MES_POS_BOTTOM;
    choices.empty() ? EditMes1.AutoSetSub(who, Chara, at) : EditMes1.AutoSetSub(Chara, who, at);
    EditMes1.AutoSet(at);
}

void BubbleGone() {
    if (EditMes1.buff != bubble) {
        return;
    }
    EditMes1.SetBuff(retail); // left as the game's own talks leave it
    up = false;
    shown[0] = 0;
    EditMes1.cursor_row = -1;
    ClsMesSetChoiceRows(nullptr, 0);
    EditMes1.text_rate = EditMes1.text_rate_set;
    EditMes1.mes_made = -1;
    EditMes1.waiting = false;
    EditMes1.fade = 0.0f;
    EditMes1.fade_in = true;
}

const Stop &Today() {
    std::vector<const Stop *> stops;
    for (const Stop &stop : kStops) {
        if (stop.open == 0 || Open(stop.open)) {
            stops.push_back(&stop);
        }
    }
    return *stops[static_cast<std::size_t>(std::max(SaveData->GetDay(), 0)) % stops.size()];
}

bool SpotOf(int who, float out[4]) { // x, height, z, heading
    switch (who) {
        case kMerchant:
            return RoadSide(Today().road, Today().along, kOffRoad, out);
        case kHunter:
            return RoadSide(7, 0.3f, kOffRoad, out);
        default:
            return ShoreNear(-12900.0f, 5200.0f, out);
    }
}

void Trade() {
    const int         day = std::max(SaveData->GetDay(), 0);
    quest::CustomShop shop{.keeper = kPeople[kMerchant].model};
    for (const Good &g : kAlways) {
        shop.goods.emplace_back(g.item, g.price);
    }
    for (const Good &g : Today().goods) {
        shop.goods.emplace_back(g.item, g.price);
    }
    for (int town = 0; town < 4; town++) {
        const Good &g = kOfTown[town];
        if (Rebuilt(town) >= 0.5f && std::ranges::none_of(Today().goods, [&](const Good &has) { return has.item == g.item; })) {
            shop.goods.emplace_back(g.item, g.price);
        }
    }
    shop.goods.emplace_back(ITEM_ATTACH_GARNET + day % (ITEM_ATTACH_TURQUOISE - ITEM_ATTACH_GARNET + 1), 3600); // a stone a day
    shop.lines[quest::CustomShopLine::Greeting] = Say({"world.shop.greeting", "All of it carried on my own back!"});
    shop.lines[quest::CustomShopLine::Thanks] = Say({"world.shop.thanks", "A fine choice, and a lighter load for me!"});
    shop.lines[quest::CustomShopLine::Goodbye] = Say(kPeople[kMerchant].bye);
    EdSetShopNo(quest::CustomShopBegin(std::move(shop)));
    goto_menu = ED_MENU_SHOP;
}

void Speak(const std::string &words, int then) {
    std::snprintf(talk.words, sizeof(talk.words), "%s", words.c_str());
    talk.asks = talk.all = false, talk.t = 0, talk.then = then;
}

float Pace() { return EditMes1.text_rate_set; } // letters a frame

bool Told() {
    return kCoop ? talk.all || static_cast<float>(talk.t - 12) * Pace() > static_cast<float>(std::strlen(talk.words)) : EditMes1.State() == CLSMES_SHOWN;
}

void Hush() {
    BubbleGone();
    folk[talk.who].chara.SetMotion(kIdle, 4);
    talk.who = -1;
}

std::vector<std::string> Choices() {
    std::vector<std::string> out;
    for (int i = talk.who == kMerchant ? 0 : 1; i < 3; i++) {
        out.push_back(Say(kAsk[i]));
    }
    return out;
}

void Talk() {
    Folk &f = folk[talk.who];
    talk.t++;
    if (talk.asks) {
        const auto choices = Choices();
        const int  n = static_cast<int>(choices.size());
        if (GamePad.Down(PAD_UP) || GamePad.Down(PAD_DOWN)) {
            talk.cursor = (talk.cursor + (GamePad.Down(PAD_UP) ? n - 1 : 1)) % n;
            SndSePlay(MENU_SOUND_CURSOR, -1, 0);
        }
        int pick = GamePad.Down(PAD_CROSS) && talk.t > 8 ? talk.cursor + 3 - n : -1;
        pick = GamePad.Down(PAD_CIRCLE) ? 2 : pick;
        if (pick >= 0) {
            SndSePlay(MENU_SOUND_CONFIRM, -1, 0);
        }
        if (pick == 0) {
            Hush();
            Trade();
            return;
        }
        if (pick == 1) {
            const std::string heard = Rumour(f.pos[0] + Here()->x, f.pos[2] + Here()->z);
            Speak(heard.empty() ? Say(kNoRumour) : heard, kAsks);
        } else if (pick == 2) {
            Speak(Say(kPeople[talk.who].bye), kEnds);
        }
    } else if (GamePad.Down(PAD_CROSS) && talk.t > 8) {
        if (!Told()) {
            talk.all = true;
            if (up) {
                EditMes1.text_rate = 0.0f; // the rest of it at once
            }
        } else {
            if (talk.then == kEnds) {
                Hush();
                return;
            }
            talk.asks = true, talk.cursor = 0, talk.t = 0;
        }
    }
    if (const int motion = talk.asks ? kIdle : kTalks; f.chara.motion_no != motion) {
        f.chara.SetMotion(motion, 4);
    }
    if (talk.asks) {
        Bubble(Say({"world.folk.ask", "Well?"}), Choices(), talk.cursor, &f.chara);
    } else {
        Bubble(talk.words, {}, 0, &f.chara);
    }
}

} // namespace

void FolkLoad() {
    for (Folk &f : folk) {
        f.here = false;
    }
    talk.who = near_by = -1;
    looked = false;
    up = false, retail = nullptr; // a map begins with its own messages
    shown[0] = 0;
}

void FolkReady() {
    const Place *here = Here();
    if (here == nullptr || looked) {
        return;
    }
    looked = true;
    for (int i = 0; i < kFolk; i++) {
        Folk &f = folk[i];
        float at[4];
        if (!SpotOf(i, at) || std::hypot(at[0] - here->x, at[2] - here->z) > here->reach + 4500.0f) {
            continue; // he is met where another town is the one that is loaded
        }
        SetDataBuffer(&f.buffer, 0x18000);
        f.chara.Initialize();
        LoadFile(const_cast<char *>(kPeople[i].model), read_buffer, nullptr);
        std::string info = "info.cfg"; // or named for the model
        if (GetPackFile(read_buffer, info.data(), nullptr) == nullptr) {
            info = kPeople[i].model;
            info = info.substr(info.rfind('/') + 1);
            info.replace(info.size() - 3, 3, "cfg");
        }
        f.chara.LoadPackData2(read_buffer, info.data(), &f.buffer, kBlocks[i], &f.buffer, 0);
        if (f.chara.frame == nullptr) {
            std::fprintf(stderr, "openworld: %s failed to load\n", kPeople[i].model);
            continue;
        }
        CFrameAttr attr;
        attr.clip_enable = false;
        attr.fog_enable = true;
        f.chara.frame->SetAttr(attr, 1, 4);
        f.chara.SetMotion(kIdle, 0);
        f.pos[0] = at[0] - here->x, f.pos[1] = at[1], f.pos[2] = at[2] - here->z, f.home = f.yaw = at[3];
        f.here = true;
        if (std::getenv("KZ_WORLD_LOG") != nullptr) {
            std::fprintf(stderr, "openworld: person %d at %.0f %.0f %.0f of the town\n", i, f.pos[0], f.pos[1], f.pos[2]);
        }
    }
}

void FolkStep(bool flying) {
    near_by = -1;
    if (EditMes1.buff != bubble) {
        retail = EditMes1.buff;
    } else if (!up) { // co-op: come into a game where he talks
        BubbleGone();
    }
    for (int i = 0; i < kFolk; i++) {
        Folk &f = folk[i];
        if (!f.here) {
            continue;
        }
        const float dx = Chara->pos[0] - f.pos[0], dz = Chara->pos[2] - f.pos[2], away = std::hypot(dx, dz);
        if (away > kSeen) {
            continue;
        }
        float turn = std::remainder((away < 60.0f ? std::atan2(dx, dz) : f.home) - f.yaw, 6.2831853f);
        f.yaw += std::clamp(turn, -0.06f, 0.06f);
        f.chara.SetPosition(f.pos[0], f.pos[1], f.pos[2]);
        f.chara.SetRotation(0.0f, f.yaw, 0.0f);
        f.chara.Step();
        if (flying || GameMode != ED_MODE_WALK || std::fabs(Chara->pos[1] - f.pos[1]) > 25.0f) {
            continue;
        }
        if (away < kSolid && away > 0.01f) {
            Chara->SetPosition(f.pos[0] + dx / away * kSolid, Chara->pos[1], f.pos[2] + dz / away * kSolid);
        }
        near_by = away < kNear ? i : near_by;
    }
    if (near_by >= 0 && talk.who < 0) {
        EdEventInfo.draw_exclamation_mark = true;
    }
}

void FolkKeepOff(float pos[3]) {
    for (const Folk &f : folk) {
        const float dx = pos[0] - f.pos[0], dz = pos[2] - f.pos[2], away = std::hypot(dx, dz);
        if (f.here && away < kSolid && away > 0.01f && std::fabs(pos[1] - f.pos[1]) < 25.0f) {
            pos[0] = f.pos[0] + dx / away * kSolid, pos[2] = f.pos[2] + dz / away * kSolid;
        }
    }
}

bool FolkTalks() {
    if (talk.who < 0) {
        if (near_by < 0 || goto_menu != 0 || EdMoveCharaInfo.key_lock != 0 || EdSystemMesCheck() != 0 || EdCheckViewMode() != 0 || EdPadDown(PAD_CROSS, 1) == 0) {
            return false;
        }
        talk.who = near_by;
        Speak(Say(kPeople[talk.who].hello[met[talk.who] ? 1 : 0]), kAsks);
        met[talk.who] = true;
    } else {
        Talk();
    }
    Chara->SetVelocity(CVector3_f_(0.0f, 0.0f, 0.0f));
    static_cast<CMainChara *>(Chara)->SetMotion(0, 0);
    if (talk.who >= 0) {
        Chara->SetRotation(0.0f, std::atan2(folk[talk.who].pos[0] - Chara->pos[0], folk[talk.who].pos[2] - Chara->pos[2]), 0.0f);
    }
    Chara->Step();
    Chara->ShadowStep();
    Chara->ClothStep(0);
    return true;
}

bool FolkTalking() { return talk.who >= 0; }
bool FolkNear() { return near_by >= 0 || talk.who >= 0; }

void FolkDraw() {
    if (Here() == nullptr || Chara == nullptr) {
        return;
    }
    for (int i = 0; i < kFolk; i++) {
        if (folk[i].here && std::hypot(Chara->pos[0] - folk[i].pos[0], Chara->pos[2] - folk[i].pos[2]) < kSeen) {
            dranride::Shadow(folk[i].pos[0], folk[i].pos[2], 6.0f, 6.0f, 0.0f, 60.0f, [](float x, float z) { return LandHeight(x + Here()->x, z + Here()->z); });
            TexManager.ReloadTexture(Vif1Packet, kBlocks[i]);
            folk[i].chara.Draw();
        }
    }
}

void FolkWords() {
    if (up) {
        EditMes1.Step();
        TexManager.ReloadTexture(Vif1Packet, EditMes1.tex_block);
        EditMes1.DrawMesWin();
    }
}

} // namespace dc::game::openworld
