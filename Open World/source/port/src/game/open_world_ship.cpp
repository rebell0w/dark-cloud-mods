// Open World: the moon ship. Once it has flown him to the moon, it waits before the Sun and Moon Temple, and by the
// path where it came down up there; X beside it goes aboard and it carries him across, either way.
//
// It is the game's own ship (gedit/s12/chara/moonship.chr: the hull and, a model of its own, the sails), with the
// motions it has there: sails furled, unfurling, unfurled. Both places are maps with no sky between them, so it rises
// out of one into the black and comes down out of it in the other.
#include "open_world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

#include <libvu0.h>

#include "camerafollow.hpp"
#include "character.hpp"
#include "dataalloc.hpp"
#include "dataread.hpp"
#include "dran_ride.hpp"
#include "ebattle.hpp"
#include "edit.hpp"
#include "editloop.hpp"
#include "editloop3.hpp"
#include "editmapscript.hpp"
#include "frame.hpp"
#include "frameattr.hpp"
#include "gameutil.hpp"
#include "gamepad.hpp"
#include "localize/localize.hpp"
#include "main.hpp"
#include "mainselect.hpp"
#include "mglib.hpp"
#include "savedata.hpp"
#include "snd.hpp"
#include "sound_effect.h"
#include "texture.hpp"
#include "ui/framework.hpp"

namespace dc::game::openworld {

namespace {

// Where it lies: its middle and heading, and where he steps off.
struct Berth {
    int         map, over; // over: where it goes
    float       pos[3], yaw;
    float       off[4]; // x, y, z, heading
    const char *key, *text;
};
constexpr Berth kBerths[] = {
    {42, 23, {430.0f, 96.0f, 1570.0f}, 1.5707963f, {290.0f, 1.0f, 1368.0f, 3.1415927f}, "world.ship_up", "{cross} Sail to the moon"},
    {23, 42, {950.0f, 72.0f, 400.0f}, 2.69f, {790.0f, 25.0f, 700.0f, 3.14f}, "world.ship_down", "{cross} Sail to the Sun and Moon Temple"},
};

constexpr float kScale = 4.0f;               // of the model; the scenes have it at 10
constexpr float kDeck[3] = {0.5f, 17.4f, 33.0f}; // of the model: where the game's own scene stands him, at the bow
constexpr float kWide = 24.0f * kScale, kLong = 42.0f * kScale; // the hull's half
constexpr float kReach = 190.0f;             // he boards from this far from the hull
constexpr int   kBlocks[2] = {66, 67};       // texture blocks, free in both maps (the hens and Dran are in towns)
constexpr int   kAboard = 24, kRise = 330, kFade = 60, kComeDown = 300;
enum : int { kFurled = 0, kUnfurl = 1, kUnfurled = 2 };

enum Mode { kBerthed, kBoards, kRises, kGone, kComes, kLeaves };

struct Ship {
    const Berth   *at = nullptr;
    Mode           mode = kBerthed;
    int            t = 0;
    float          pos[3]{};
    float          sway = 0.0f;
    bool           near = false;
    bool           sails = false; // under way from the other place: set there, taken here
} s;

struct Model {
    CDataAlloc2<1> buffer{-1};
    CCharacter     part[2]; // hull, sails
    const Berth   *of = nullptr; // where it was loaded
} model;

void Enter(Mode mode) { s.mode = mode, s.t = 0; }

// From the hull's side, 0 at it.
float Away(float x, float z, float out[2]) {
    const float sn = std::sin(s.at->yaw), cs = std::cos(s.at->yaw), dx = x - s.pos[0], dz = z - s.pos[2];
    const float across = dx * cs - dz * sn, along = dx * sn + dz * cs;
    const float round = std::max(0.001f, std::hypot(across / kWide, along / kLong)); // 1 on the hull
    const float a = across / round, b = along / round;
    out[0] = s.pos[0] + a * cs + b * sn, out[1] = s.pos[2] - a * sn + b * cs;
    const float far = std::hypot(across - a, along - b);
    return round < 1.0f ? -far : far;
}

void StandOnDeck() {
    const float sn = std::sin(s.at->yaw), cs = std::cos(s.at->yaw);
    auto       *toan = static_cast<CMainChara *>(Chara);
    toan->SetMotion(0, 0);
    toan->SetVelocity(CVector3_f_(0.0f, 0.0f, 0.0f));
    toan->FootSoundEnable(0);
    sceVu0FVECTOR pos = {s.pos[0] + kScale * (kDeck[0] * cs + kDeck[2] * sn), s.pos[1] + kScale * kDeck[1], s.pos[2] + kScale * (kDeck[2] * cs - kDeck[0] * sn), 1.0f};
    toan->SetPosition(pos);
    toan->SetRotation(0.0f, s.at->yaw, 0.0f);
    toan->Step();
    toan->ShadowStep();
    toan->ClothStep(0);
}

void Watch(float distance, float height, float turn) {
    MainCamera.FollowOn();
    MainCamera.SetDistance(distance);
    MainCamera.SetHeight(height);
    MainCamera.SetAngleSoon(s.at->yaw + turn);
    MainCamera.SetFollow(s.pos[0], s.pos[1] + 70.0f, s.pos[2]);
}

void StepOff() {
    const float *off = s.at->off;
    Chara->SetPosition(off[0], off[1], off[2]);
    Chara->SetVelocity(CVector3_f_(0.0f, 0.0f, 0.0f));
    Chara->SetRotation(0.0f, off[3], 0.0f);
    Chara->ClothStep(-1);
    MainCamera.SetDistance(90.0f);
    MainCamera.SetHeight(30.0f);
    MainCamera.SetAngleSoon(off[3] + 3.1415927f);
    MainCamera.SetFollow(off[0], off[1] + 14.0f, off[2]);
    MainCamera.Step(-1);
}

void Sails(int motion, bool again) {
    for (CCharacter &part : model.part) {
        part.SetMotion(motion, again ? 0 : 2);
    }
}

bool LoadModel() {
    SetDataBuffer(&model.buffer, 0x40000);
    char path[] = "gedit/s12/chara/moonship.chr", info[2][16] = {"moonship.cfg", "masut.cfg"};
    LoadFile(path, read_buffer, nullptr);
    for (int i = 0; i < 2; i++) {
        model.part[i].Initialize();
        model.part[i].LoadPackData2(read_buffer, info[i], &model.buffer, kBlocks[i], &model.buffer, 0);
        if (model.part[i].frame == nullptr) {
            std::fprintf(stderr, "openworld: %s failed to load\n", path);
            return false;
        }
        CFrameAttr attr;
        attr.clip_enable = false;
        attr.fog_enable = true;
        model.part[i].frame->SetAttr(attr, 1, 4);
        model.part[i].SetScale(kScale, kScale, kScale);
    }
    model.of = s.at;
    return true;
}

} // namespace

void ShipLoad() {
    s.at = nullptr;
    model.of = nullptr;
    s.near = false;
    for (const Berth &berth : kBerths) {
        if (berth.map == MapNo && StartEventNo < 150) { // the scenes of the story there have their own ship, or none yet
            s.at = &berth;
        }
    }
    const bool sails = std::exchange(s.sails, false) && s.at != nullptr;
    if (s.at == nullptr || (!sails && (!Open(42) || !Open(23)))) {
        s.at = nullptr;
        return;
    }
    if (!LoadModel()) {
        s.at = nullptr;
        return;
    }
    std::copy_n(s.at->pos, 3, s.pos);
    Enter(sails ? kComes : kBerthed);
    Sails(sails ? kUnfurled : kFurled, true);
}

void ShipStep() {
    if (s.at == nullptr || Chara == nullptr || EdInteriorFlag != 0) {
        return;
    }
    if (model.of != s.at && LoadModel()) { // co-op: come into a game where it lies, or sails
        Sails(s.mode == kBerthed || s.mode == kBoards ? kFurled : kUnfurled, true);
    }
    s.t++;
    s.sway += 0.02f;
    const auto ease = [](float f) { f = std::clamp(f, 0.0f, 1.0f); return f * f * (3.0f - 2.0f * f); };
    float      high = 0.0f, ahead = 0.0f; // of its berth
    switch (s.mode) {
        case kRises:
        case kGone: {
            const float f = static_cast<float>(s.mode == kGone ? kRise : s.t) / kRise;
            high = 620.0f * f * f, ahead = 500.0f * f * f * f;
            break;
        }
        case kComes:
            if (GameMode != ED_MODE_WALK) { // the place makes itself ready
                s.t = 0;
                EdFadeIn(-1, 0.0f, 0.0f, 0.0f);
            } else if (s.t == 1) {
                EdFadeIn(kFade, 0.0f, 0.0f, 0.0f);
            }
            high = 420.0f * (1.0f - ease(static_cast<float>(s.t) / kComeDown));
            ahead = -high;
            if (s.t == kComeDown - 60) {
                Sails(kFurled, true);
            }
            break;
        default:
            break;
    }
    s.pos[0] = s.at->pos[0] + ahead * std::sin(s.at->yaw);
    s.pos[1] = s.at->pos[1] + high + 2.5f * std::sin(s.sway);
    s.pos[2] = s.at->pos[2] + ahead * std::cos(s.at->yaw);
    for (CCharacter &part : model.part) {
        part.SetPosition(s.pos[0], s.pos[1], s.pos[2]);
        part.SetRotation(0.02f * std::sin(s.sway * 0.7f), s.at->yaw, 0.015f * std::sin(s.sway * 0.5f));
        if (s.mode == kRises && part.motion_no == kUnfurl && part.GetNowTime() >= 29.0f) {
            part.SetMotion(kUnfurled, 0);
        }
        part.Step();
    }
    s.near = false;
    if (s.mode == kBerthed && GameMode == ED_MODE_WALK) {
        float       side[2];
        const float away = Away(Chara->pos[0], Chara->pos[2], side);
        s.near = away < kReach;
        if (away < 0.0f && Chara->pos[1] < s.pos[1]) {
            Chara->SetPosition(side[0], Chara->pos[1], side[1]);
        }
    }
}

bool ShipSails() {
    if (s.at == nullptr || EdInteriorFlag != 0) {
        return false;
    }
    switch (s.mode) {
        case kBerthed:
            if (!s.near || EdMoveCharaInfo.key_lock != 0 || EdMoveCharaInfo.acted || EdCheckViewMode() != 0 || EdPadDown(PAD_CROSS, 1) == 0) {
                return false;
            }
            Enter(kBoards);
            EdFadeOut(kAboard - 4, 0.0f, 0.0f, 0.0f);
            return true;
        case kBoards:
            static_cast<CMainChara *>(Chara)->SetMotion(0, 0);
            Chara->Step();
            if (s.t >= kAboard) {
                Enter(kRises);
                Sails(kUnfurl, false);
                EdFadeIn(30, 0.0f, 0.0f, 0.0f);
                SndSePlay(SE_RUSH_LOW_BUMP, -1, 0);
            }
            return true;
        case kRises:
            StandOnDeck();
            Watch(430.0f, 60.0f - 0.25f * s.t, 2.5f);
            if (s.t == kRise - kFade) {
                EdFadeOut(kFade - 6, 0.0f, 0.0f, 0.0f);
            }
            if (s.t >= kRise) {
                Enter(kGone);
                s.sails = true;
                Sail(s.at->over);
            }
            return true;
        case kGone:
            StandOnDeck();
            return true;
        case kComes:
            StandOnDeck();
            Watch(430.0f, 130.0f, 2.5f);
            if (s.t == kComeDown) {
                EdFadeOut(20, 0.0f, 0.0f, 0.0f);
            }
            if (s.t >= kComeDown + 24) {
                StepOff();
                EdFadeIn(30, 0.0f, 0.0f, 0.0f);
                Enter(kBerthed);
            }
            return true;
        default:
            return false;
    }
}

void ShipKeepOff(float pos[3]) {
    float side[2];
    if (s.at != nullptr && s.mode == kBerthed && pos[1] < s.pos[1] && Away(pos[0], pos[2], side) < 0.0f) {
        pos[0] = side[0], pos[2] = side[1];
    }
}

bool ShipUnderWay() { return s.at != nullptr && s.mode != kBerthed; }

void ShipDraw() {
    if (s.at == nullptr || model.of != s.at || EdInteriorFlag != 0) {
        return;
    }
    if (s.at->map == 42 && EdMoveCharaInfo.camera != nullptr) { // on the sand, that high there; over the moon's glowing water there is none
        const float high = std::max(0.0f, s.pos[1] - s.at->pos[1]);
        dranride::Shadow(s.pos[0], s.pos[2], 1.2f * kWide, 1.1f * kLong, s.at->yaw, 70.0f / (1.0f + high / 150.0f), [](float, float) { return 30.0f; });
    }
    for (int i = 0; i < 2; i++) {
        TexManager.ReloadTexture(Vif1Packet, kBlocks[i]);
        model.part[i].Draw();
    }
}

void ShipHint() {
    if (s.at != nullptr && s.near && s.mode == kBerthed && GameMode == ED_MODE_WALK) {
        ui::Label(localize::LocalizeText(s.at->key, s.at->text), ui::ColorWhite, ui::Alignment::Center, true, 0.7f).Draw(320, 366, 0x78);
    }
}

} // namespace dc::game::openworld
