// Avatars mod: people made in the Avatar Creator live in the towns, and Toan can wear them as outfits, changed while
// playing. tools: ModManager/avatar_game.py writes what is read here: avatars/avatars.json (who there is), each
// person's files under avatars/, and each outfit's under looks/<id>/ (read before the normal files: DataReadSetLook).
//
// Where they live and what he wears are the numbers of a quest ("avatars", quest/framework.hpp), so they are kept
// beside each save in quests.json and the save file itself is untouched.
//
// Hooks: editloop.cpp (AvatarsTownLoad, AvatarsTown, AvatarsDraw3D, AvatarsDraw), hot_reload.cpp (HotReloadTown),
// data/data_read.cpp (DataReadSetLook). Test: KZ_AVATARS_CMD (Command below).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "character.hpp"
#include "collision.hpp"
#include "data/data_read.hpp"
#include "dataalloc.hpp"
#include "dataread.hpp"
#include "dataset.hpp"
#include "edit.hpp"
#include "editground.hpp"
#include "editloop.hpp"
#include "editloop3.hpp"
#include "editmapscript.hpp"
#include "frameattr.hpp"
#include "gamepad.hpp"
#include "hot_reload.hpp"
#include "localize/localize.hpp"
#include "main.hpp"
#include "menu_draw.hpp"
#include "mglib.hpp"
#include "platform/input.hpp"
#include "quest/framework.hpp"
#include "quest/host.hpp"
#include "savedata.hpp"
#include "texture.hpp"
#include "ui/framework.hpp"

namespace dc::data {
void DataReadSetLook(const std::string &look); // data_read.cpp
}

namespace dc::game {

void HotReloadTown(); // hot_reload.cpp

namespace {

using dc::localize::LocalizeFormat;

std::string L(const char *key, const char *english) {
    return dc::localize::LocalizeText(std::string("avatars.") + key, english);
}

constexpr int   kBlock = 50;     // texture block: 50-53 are only used inside houses, and Green Cloud has 52 and 53
constexpr int   kMost = 8;       // in one town; each has one texture, all in the one block
constexpr float kReach = 18.0f;  // to talk to one
constexpr float kRoam = 45.0f;   // how far from home they stroll
constexpr float kStep = 0.22f;   // a stroll, a frame
constexpr int   kRows = 10;      // of the menu

// ---------------------------------------------------------------- who there is, and where

struct Avatar {
    std::string              id, name, file; // file: the townsperson, empty when only an outfit was made
    std::vector<std::string> lines;
    std::array<float, 3>     scale{1.0f, 1.0f, 1.0f};
    int                      idle = 0, walk = 0, talk = 0;
    bool                     outfit = false;
};

struct Person {
    CDataAlloc2<1> buffer{-1};
    CCharacter     chara;
    bool           loaded = false; // for this town
    float          yaw = 0.0f;
    float          goal_x = 0.0f, goal_z = 0.0f;
    bool           going = false;
    int            wait = 0;
};

std::vector<Avatar>           g_cast;
std::map<std::string, Person> g_people; // by id; never thrown away (the engine keeps pointers into them)
bool                          g_was_inside = false;
int                           g_frame = 0; // since the town loaded

void ReadCast() {
    g_cast.clear();
    std::vector<std::uint8_t> bytes;
    if (!dc::data::DataReadReadFile("avatars/avatars.json", bytes)) {
        return;
    }
    const auto doc = nlohmann::json::parse(bytes, nullptr, false);
    if (!doc.is_object()) {
        std::fprintf(stderr, "avatars: avatars.json can't be read\n");
        return;
    }
    try {
        for (const auto &a : doc.value("avatars", nlohmann::json::array())) {
            g_cast.push_back({.id = a.at("id"), .name = a.at("name"), .file = a.value("file", ""), .lines = a.value("lines", std::vector<std::string>{}), .scale = a.value("scale", std::array<float, 3>{1.0f, 1.0f, 1.0f}), .idle = a.value("idle", 0), .walk = a.value("walk", 0), .talk = a.value("talk", 0), .outfit = a.value("outfit", false)});
        }
    } catch (const nlohmann::json::exception &error) {
        std::fprintf(stderr, "avatars: avatars.json: %s\n", error.what());
    }
}

quest::Progress *Progress() {
    if (quest::Find("avatars") == nullptr) {
        quest::QuestHostSetup();
        quest::Register(quest::Builder("avatars").Stages({"open"}).Build());
    }
    return const_cast<quest::Progress *>(quest::FindProgress("avatars")); // (as Green Cloud keeps its numbers)
}

int Get(const Avatar &a, const char *what) {
    const auto &vars = Progress()->vars;
    const auto  it = vars.find(a.id + "." + what);
    return it != vars.end() ? it->second : 0;
}

void Set(const Avatar &a, const char *what, int value) {
    if (value == 0) {
        Progress()->vars.erase(a.id + "." + what);
    } else {
        Progress()->vars[a.id + "." + what] = value;
    }
}

bool LivesHere(const Avatar &a) {
    return !a.file.empty() && Get(a, "town") == MapNo + 1;
}

float Home(const Avatar &a, const char *axis) {
    return static_cast<float>(Get(a, axis)) / 10.0f;
}

// ---------------------------------------------------------------- what he wears

const Avatar *Worn() {
    for (const Avatar &a : g_cast) {
        if (a.outfit && Get(a, "wear") != 0) {
            return &a;
        }
    }
    return nullptr;
}

void ApplyLook() {
    const Avatar *worn = Worn();
    dc::data::DataReadSetLook(worn != nullptr ? "looks/" + worn->id + "/" : "");
}

std::string g_say; // once the town stands again

void Wear(const Avatar *a) {
    for (const Avatar &other : g_cast) {
        Set(other, "wear", &other == a ? 1 : 0);
    }
    ApplyLook();
    HotReloadTown();
    g_say = a != nullptr ? LocalizeFormat(L("wears", "Toan wears %1."), {a->name}) : L("wears.own", "Toan wears his own clothes.");
}

// ---------------------------------------------------------------- the ground

// Whether a person can stand at (x, z), near height y: solid ground there (its height out) and no wall within reach.
bool Ground(float x, float y, float z, float &height) {
    static std::vector<CCPoly> polys(1200);
    CBoxVu0                    box;
    box.min[0] = x - 3.0f, box.min[1] = y - 30.0f, box.min[2] = z - 3.0f, box.min[3] = 1.0f;
    box.max[0] = x + 3.0f, box.max[1] = y + 14.0f, box.max[2] = z + 3.0f, box.max[3] = 1.0f;
    const int count = std::min(pEditGround->PickUpPoly(polys.data(), box, 0), static_cast<int>(polys.size()));
    height = -1e9f;
    for (int i = 0; i < count; i++) {
        const float *a = polys[i].vertex[0], *b = polys[i].vertex[1], *c = polys[i].vertex[2];
        const float  d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]);
        if (std::abs(d) < 1e-6f) {
            continue; // a wall
        }
        const float u = ((b[2] - c[2]) * (x - c[0]) + (c[0] - b[0]) * (z - c[2])) / d;
        const float v = ((c[2] - a[2]) * (x - c[0]) + (a[0] - c[0]) * (z - c[2])) / d;
        const float h = u * a[1] + v * b[1] + (1.0f - u - v) * c[1];
        if (u >= -0.001f && v >= -0.001f && u + v <= 1.001f && h <= y + 6.0f) {
            height = std::max(height, h);
        }
    }
    if (height < -1e8f) {
        return false;
    }
    for (int i = 0; i < count; i++) { // steep, and standing over the ground there
        const auto  &p = polys[i].vertex;
        const float  e[3] = {p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]}, f[3] = {p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2]};
        const float  nx = e[1] * f[2] - e[2] * f[1], ny = e[2] * f[0] - e[0] * f[2], nz = e[0] * f[1] - e[1] * f[0];
        const float  top = std::max({p[0][1], p[1][1], p[2][1]}), bottom = std::min({p[0][1], p[1][1], p[2][1]});
        if (std::abs(ny) > 0.6f * std::sqrt(nx * nx + ny * ny + nz * nz) || top < height + 2.0f || bottom > height + 14.0f) {
            continue;
        }
        for (int k = 0; k < 3; k++) { // (a wall from above is its edges)
            const float *a = p[k], *b = p[(k + 1) % 3];
            const float  dx = b[0] - a[0], dz = b[2] - a[2];
            const float  t = std::clamp(((x - a[0]) * dx + (z - a[2]) * dz) / std::max(dx * dx + dz * dz, 1e-6f), 0.0f, 1.0f);
            if (std::hypot(x - a[0] - t * dx, z - a[2] - t * dz) < 3.0f) {
                return false;
            }
        }
    }
    return true;
}

// The straight way from where they stand is open and even.
bool Open(const float *from, float x, float z) {
    const float length = std::hypot(x - from[0], z - from[2]);
    float       y = from[1], next = 0.0f;
    for (float at = 4.0f; at < length + 4.0f; at += 4.0f) {
        const float t = std::min(at / length, 1.0f);
        if (!Ground(from[0] + (x - from[0]) * t, y, from[2] + (z - from[2]) * t, next) || std::abs(next - y) > 2.5f) {
            return false;
        }
        y = next;
    }
    return true;
}

// ---------------------------------------------------------------- the people in this town

void Load(const Avatar &a, bool first) {
    Person &p = g_people[a.id];
    p.loaded = p.going = false;
    p.wait = 200;
    SetDataBuffer(&p.buffer, 0x18000);
    p.chara.Initialize();
    char        info[] = "info.cfg";
    std::string path = a.file;
    if (!dc::data::DataFileExists(path)) {
        std::fprintf(stderr, "avatars: no %s\n", path.c_str());
        return;
    }
    LoadFile(path.data(), read_buffer, nullptr);
    p.chara.LoadPackData3(read_buffer, info, &p.buffer, kBlock, &p.buffer, first ? 0 : 1, 0);
    if (p.chara.frame == nullptr) {
        std::fprintf(stderr, "avatars: %s failed to load\n", path.c_str());
        return;
    }
    CFrameAttr attr;
    attr.clip_enable = false;
    attr.fog_enable = true;
    p.chara.frame->SetAttr(attr, 1, 4);
    p.chara.SetMotion(a.idle, 0);
    p.chara.SetScale(a.scale[0], a.scale[1], a.scale[2]);
    p.chara.SetPosition(Home(a, "x"), Home(a, "y"), Home(a, "z"));
    p.yaw = static_cast<float>(Get(a, "yaw")) / 1000.0f;
    p.loaded = true;
    std::fprintf(stderr, "avatars: %s lives here\n", a.name.c_str());
}

int Loaded() {
    return static_cast<int>(std::ranges::count_if(g_people, [](const auto &p) { return p.second.loaded; }));
}

void LoadPeople() {
    for (auto &[id, p] : g_people) {
        p.loaded = false;
    }
    for (const Avatar &a : g_cast) {
        if (LivesHere(a) && Loaded() < kMost) {
            Load(a, Loaded() == 0);
        }
    }
}

Person *Here(const Avatar &a) {
    const auto it = g_people.find(a.id);
    return it != g_people.end() && it->second.loaded && LivesHere(a) ? &it->second : nullptr;
}

const Avatar *g_talking = nullptr;
std::size_t   g_line = 0;

void Motion(Person &p, int motion) {
    if (p.chara.motion_no != motion) {
        p.chara.SetMotion(motion, 6);
    }
}

// One frame of somebody's day: standing about, strolling near home, or turned to whoever comes close.
void Live(const Avatar &a, Person &p) {
    float at[4] = {}, toan[4] = {};
    p.chara.GetPosition(at);
    Chara->GetPosition(toan);
    float want = p.yaw;
    if (&a == g_talking || std::hypot(toan[0] - at[0], toan[2] - at[2]) < kReach) {
        want = std::atan2(toan[0] - at[0], toan[2] - at[2]);
        p.going = false;
        p.wait = std::max(p.wait, 60);
        Motion(p, &a == g_talking ? a.talk : a.idle);
    } else if (p.going) {
        const float dx = p.goal_x - at[0], dz = p.goal_z - at[2], left = std::hypot(dx, dz);
        float       y = 0.0f;
        if (left <= kStep || !Ground(at[0] + dx / left * kStep, at[1], at[2] + dz / left * kStep, y)) {
            p.going = false;
            p.wait = 150 + rand() % 400;
        } else {
            want = std::atan2(dx, dz);
            p.chara.SetPosition(at[0] + dx / left * kStep, y, at[2] + dz / left * kStep);
            Motion(p, a.walk);
        }
    } else {
        Motion(p, a.idle);
        if (a.walk != a.idle && --p.wait <= 0) {
            const float angle = static_cast<float>(rand() % 6283) / 1000.0f, reach = 12.0f + static_cast<float>(rand() % 1000) / 1000.0f * (kRoam - 12.0f);
            p.goal_x = Home(a, "x") + reach * std::sin(angle);
            p.goal_z = Home(a, "z") + reach * std::cos(angle);
            p.going = Open(at, p.goal_x, p.goal_z);
            p.wait = 10; // (another way, if that one was closed)
        }
    }
    p.yaw += std::remainder(want - p.yaw, 6.2831853f) * 0.1f;
    p.chara.SetRotation(0.0f, p.yaw, 0.0f);
    p.chara.Step();
}

const Avatar *Near() {
    float at[4] = {};
    Chara->GetPosition(at);
    const Avatar *best = nullptr;
    float         nearest = kReach;
    for (const Avatar &a : g_cast) {
        if (Person *p = Here(a); p != nullptr) {
            float there[4] = {};
            p->chara.GetPosition(there);
            const float d = std::hypot(at[0] - there[0], at[2] - there[2]);
            if (d < 4.5f && d > 0.01f) { // the town's collision doesn't know them
                Chara->SetPosition(there[0] + (at[0] - there[0]) / d * 4.5f, at[1], there[2] + (at[2] - there[2]) / d * 4.5f);
            }
            if (d < nearest && std::abs(at[1] - there[1]) < 12.0f) {
                nearest = d;
                best = &a;
            }
        }
    }
    return best;
}

// Gives them a home where he stands, a few steps in front of him. False when there is no room or the town is full.
bool Settle(const Avatar &a) {
    float at[4] = {}, rot[4] = {}, y = 0.0f;
    Chara->GetPosition(at);
    Chara->GetRotation(rot);
    const float x = at[0] + 14.0f * std::sin(rot[1]), z = at[2] + 14.0f * std::cos(rot[1]);
    const auto  it = g_people.find(a.id);
    const bool  again = it != g_people.end() && it->second.loaded; // sent away since the town loaded: their files are still in
    if ((!again && Loaded() >= kMost) || !Open(at, x, z) || !Ground(x, at[1], z, y)) {
        return false;
    }
    Set(a, "town", MapNo + 1);
    Set(a, "x", static_cast<int>(std::lround(x * 10.0f)));
    Set(a, "y", static_cast<int>(std::lround(y * 10.0f)));
    Set(a, "z", static_cast<int>(std::lround(z * 10.0f)));
    Set(a, "yaw", static_cast<int>(std::lround((rot[1] + 3.1415927f) * 1000.0f)));
    if (!again) {
        Load(a, Loaded() == 0);
    } else {
        it->second.chara.SetPosition(x, y, z);
        it->second.yaw = rot[1] + 3.1415927f;
        it->second.going = false;
        it->second.wait = 200;
    }
    return Here(a) != nullptr;
}

void SendAway(const Avatar &a) {
    for (const char *what : {"town", "x", "y", "z", "yaw"}) {
        Set(a, what, 0);
    }
}

// ---------------------------------------------------------------- the menu

bool        g_open = false;
int         g_sel = 0;
std::string g_note;

// F7, or the left stick held in for half a second.
bool Called() {
    static bool held = false;
    static int  stick = 0;
    const bool  key = InputBindSourceHeld("F7"), now = key && !held;
    held = key;
    stick = GamePad.On(PAD_L3) != 0 && GamePad.On(PAD_R3) == 0 ? stick + 1 : 0; // (both: the Instruments mod)
    return now || stick == 30;
}

void MenuInput() {
    const int count = static_cast<int>(g_cast.size());
    if (GamePad.Down(PAD_CIRCLE) != 0 || Called()) {
        g_open = false;
        ComMenuSePlay(MENU_SOUND_REFUSE);
        return;
    }
    if (count == 0) {
        return;
    }
    if (GamePad.Down(PAD_UP | PAD_DOWN) != 0) {
        g_sel = (g_sel + (GamePad.Down(PAD_UP) != 0 ? count - 1 : 1)) % count;
        g_note.clear();
        ComMenuSePlay(MENU_SOUND_CURSOR);
        return;
    }
    const Avatar &a = g_cast[g_sel];
    if (GamePad.Down(PAD_CROSS) != 0) {
        bool done = !a.file.empty();
        if (!done) {
            g_note = LocalizeFormat(L("no.person", "%1 is only an outfit. Make them a townsperson in the Avatar Creator."), {a.name});
        } else if (Get(a, "town") != 0) {
            SendAway(a);
            g_note = LocalizeFormat(L("left", "%1 has moved out."), {a.name});
        } else if (Settle(a)) {
            g_open = false;
        } else {
            done = false;
            g_note = Loaded() >= kMost ? L("full", "This town is full.") : L("no.room", "No room here. Face open, level ground.");
        }
        ComMenuSePlay(done ? MENU_SOUND_CONFIRM : MENU_SOUND_REFUSE);
    } else if (GamePad.Down(PAD_SQUARE) != 0) {
        if (a.outfit) {
            Wear(Worn() == &a ? nullptr : &a);
            g_open = false;
        } else {
            g_note = LocalizeFormat(L("no.outfit", "Make %1 an outfit for Toan in the Avatar Creator first."), {a.name});
        }
        ComMenuSePlay(a.outfit ? MENU_SOUND_CONFIRM : MENU_SOUND_REFUSE);
    }
}

void Text(const std::string &text, int x, int y, u32 colour = ui::ColorWhite, float scale = 0.68f, int alpha = 0x80) {
    ui::Label(text, colour, ui::Alignment::Left, true, scale).Draw(x, y, alpha);
}

// The game's dark window, as high as asked (as Green Cloud's ledger draws it).
void Window(int x, int y, int w, int h) {
    ui::TrackerWindow::DrawDark(x, y, w, h <= 44 ? h : 44 + (h - 44) * 8 / 11, 0xD0);
}

void DrawMenu() {
    const int rows = std::clamp(static_cast<int>(g_cast.size()), 1, kRows), height = 112 + rows * 24, y = 224 - height / 2;
    Window(80, y, 480, height);
    Text(L("title", "AVATARS"), 100, y + 14, ui::ColorGold, 0.9f);
    if (g_cast.empty()) {
        Text(L("none", "Nobody yet. Make someone in the Avatar Creator."), 100, y + 48);
    }
    const int first = std::clamp(g_sel - kRows / 2, 0, std::max(0, static_cast<int>(g_cast.size()) - kRows));
    for (int i = first; i < std::min(first + kRows, static_cast<int>(g_cast.size())); i++) {
        const Avatar &a = g_cast[i];
        const u32     colour = i == g_sel ? ui::ColorYellow : ui::ColorWhite;
        const int     line = y + 48 + (i - first) * 24;
        std::string   state = LivesHere(a) ? L("here", "lives here") : Get(a, "town") != 0 ? L("elsewhere", "lives in another town") : "";
        if (Worn() == &a) {
            state += (state.empty() ? "" : ", ") + L("worn", "worn by Toan");
        }
        Text(a.name, 108, line, colour);
        ui::Label(state, colour, ui::Alignment::Right, true, 0.62f).Draw(544, line, 0x80);
    }
    if (!g_note.empty()) {
        Text(g_note, 100, y + height - 52, ui::ColorGold, 0.6f);
    }
    std::string keys = L("controls", "{circle} Close");
    if (!g_cast.empty()) {
        const Avatar &a = g_cast[g_sel];
        keys = (Get(a, "town") != 0 ? L("controls.away", "{cross} Move out") : L("controls.live", "{cross} Live here")) + "   " +
               (Worn() == &a ? L("controls.off", "{square} Take off") : L("controls.wear", "{square} Wear")) + "   " + keys;
    }
    ui::Label(keys, ui::ColorWhite, ui::Alignment::Center, true, 0.62f).Draw(320, y + height - 26, 0x80);
}

std::string Line(const Avatar &a) {
    return a.lines.empty() ? L("hello", "Hello there!") : a.lines[std::min(g_line, a.lines.size() - 1)];
}

void DrawTalk() {
    Window(60, 300, 520, 112);
    Text(g_talking->name, 78, 310, ui::ColorGold, 0.8f);
    ui::Label(Line(*g_talking), ui::ColorWhite, ui::Alignment::Left, true, 0.7f).DrawWrapped(78, 336, 484, 20);
    ui::Label("{cross}", ui::ColorWhite, ui::Alignment::Right, true, 0.66f).Draw(566, 386, 0x80);
}

bool Outdoors() {
    return SaveData != nullptr && Chara != nullptr && pEditGround != nullptr && EdInteriorFlag == 0;
}

// Test: KZ_AVATARS_CMD="live 0; wear 1; own; talk 0; menu 2; away 0; house 0; where 0": one a line or between ';'.
void Command(const std::string &line) {
    std::istringstream in(line);
    std::string        word;
    std::size_t        i = 0;
    in >> word >> i;
    if (word.empty() || i >= g_cast.size()) {
        return;
    }
    const Avatar &a = g_cast[i];
    if (word == "live") {
        std::fprintf(stderr, "avatars: live %s: %s\n", a.name.c_str(), Settle(a) ? "ok" : "no room");
    } else if (word == "away") {
        SendAway(a);
    } else if (word == "wear") {
        Wear(&a);
    } else if (word == "own") {
        Wear(nullptr);
    } else if (word == "talk") {
        g_talking = Near();
    } else if (word == "menu") {
        g_open = true;
        g_sel = static_cast<int>(i);
    } else if (word == "house") { // as if just back from one
        g_was_inside = true;
    } else if (word == "where") {
        for (const Avatar &one : g_cast) {
            if (Person *p = Here(one); p != nullptr) {
                float at[4] = {};
                p->chara.GetPosition(at);
                std::fprintf(stderr, "avatars: %s at %.1f %.1f %.1f, %s\n", one.name.c_str(), at[0], at[1], at[2], p->going ? "walking" : "standing");
            }
        }
    }
}

// KZ_AVATARS_CMD's lines start with the frame (of this town) they run at: "100 live 0; 160 wear 1".
void Tests() {
    static const char *commands = std::getenv("KZ_AVATARS_CMD");
    static std::size_t done = 0;
    if (commands == nullptr) {
        return;
    }
    std::istringstream all(commands);
    std::size_t        n = 0;
    for (std::string one; std::getline(all, one, ';'); n++) {
        std::istringstream in(one);
        int                frame = 0;
        in >> frame;
        if (n == done && g_frame >= frame) {
            done++;
            std::string rest;
            std::getline(in, rest);
            Command(rest);
            return; // (one a frame: a new town starts the count again)
        }
    }
}

} // namespace

// ---------------------------------------------------------------- hooks

// editloop.cpp, a town being loaded, before Toan is: what he wears, and who lives here.
void AvatarsTownLoad() {
    g_open = g_was_inside = false;
    g_talking = nullptr;
    g_note.clear();
    g_frame = 0;
    ReadCast();
    g_sel = std::clamp(g_sel, 0, std::max(0, static_cast<int>(g_cast.size()) - 1));
    ApplyLook();
    LoadPeople();
}

// editloop.cpp, MainMode: a frame of walking in town. True while he should stand still.
bool AvatarsTown() {
    if (GameMode != ED_MODE_WALK || !Outdoors()) {
        g_open = false;
        g_talking = nullptr;
        return false;
    }
    g_frame++;
    Tests();
    if (!g_say.empty() && g_frame > 10) { // (over the reload's own message)
        HotReloadSay(g_say);
        g_say.clear();
    }
    if (g_open) {
        MenuInput();
        return true; // (the frame it closes too: its button isn't also his)
    }
    if (g_talking != nullptr) {
        if (GamePad.Down(PAD_CROSS | PAD_CIRCLE) != 0) {
            ComMenuSePlay(MENU_SOUND_CURSOR);
            if (++g_line >= g_talking->lines.size()) {
                g_talking = nullptr;
            }
        }
        return true;
    }
    if (Called()) {
        g_open = true;
        g_note.clear();
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        return true;
    }
    if (const Avatar *near = Near(); near != nullptr && GamePad.Down(PAD_CROSS) != 0) {
        g_talking = near;
        g_line = 0;
        ComMenuSePlay(MENU_SOUND_CONFIRM);
        return true;
    }
    return false;
}

// editloop.cpp, the town's 3D pass, after the characters.
void AvatarsDraw3D() {
    if (EdInteriorFlag != 0) {
        g_was_inside = true;
        return;
    }
    if (g_was_inside && ReadBGSync() == 0) { // a house used the texture block
        g_was_inside = false;
        LoadPeople();
    }
    if (g_was_inside || !Outdoors() || GameMode == ED_MODE_EVENT || GameMode == ED_MODE_GEORAMA || Loaded() == 0) {
        return;
    }
    for (const Avatar &a : g_cast) {
        if (Person *p = Here(a); p != nullptr) {
            Live(a, *p);
        }
    }
    // their shadows, as EdDrawCharacter (edit.cpp) draws the villagers'
    sceVu0FMATRIX light, low, colour;
    MGGetPLight(light, colour);
    sceVu0CopyMatrix(low, light);
    EdLimitShadowLight(low, 3.0f);
    MGSetPLight(low, colour);
    TexManager.ReloadTexture(Vif1Packet, 22);
    if (CTexture *shadow = TexManager.GetTexture(const_cast<char *>("shadow_buff"), -1); shadow != nullptr) {
        MGBeginDrawShadow(*reinterpret_cast<sceGsTex0 *>(&shadow->tex0));
        for (const Avatar &a : g_cast) {
            if (Person *p = Here(a); p != nullptr) {
                p->chara.DrawShadow();
            }
        }
        MGEndDrawShadow(0x34);
    }
    MGSetPLight(light, colour);
    TexManager.ReloadTexture(Vif1Packet, kBlock);
    for (const Avatar &a : g_cast) {
        if (Person *p = Here(a); p != nullptr) {
            p->chara.Draw();
        }
    }
}

// editloop.cpp, the town's 2D pass.
void AvatarsDraw() {
    if (!Outdoors() || GameMode != ED_MODE_WALK) {
        return;
    }
    if (g_open) {
        DrawMenu();
    } else if (g_talking != nullptr) {
        DrawTalk();
    } else if (const Avatar *near = Near(); near != nullptr) {
        ui::Label(LocalizeFormat(L("prompt", "{cross} Talk to %1"), {near->name}), ui::ColorWhite, ui::Alignment::Center, true, 0.7f).Draw(320, 396, 0x78);
    }
}

} // namespace dc::game
