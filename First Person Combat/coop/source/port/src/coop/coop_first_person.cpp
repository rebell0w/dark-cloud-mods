#include "coop/coop_first_person.hpp"

#include <libvu0.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <vector>

#include "btactstatus.hpp"
#include "camerafollow.hpp"
#include "charaheight.hpp"
#include "character.hpp"
#include "coop/coop_camera.hpp"
#include "coop/coop_combat.hpp"
#include "coop/coop_core.hpp"
#include "coop/coop_player.hpp"
#include "coop/coop_state.hpp"
#include "coop/netplay.hpp"
#include "dun/gameloop.hpp"
#include "frame.hpp"
#include "framevu1.hpp"
#include "gamemode.hpp"
#include "gamepad.hpp"
#include "input/mouse_look.hpp"
#include "main.hpp"
#include "mathconst.h"
#include "monstorunit.hpp"
#include "platform/config.hpp"
#include "userstatus.hpp"

namespace dc::game {
extern coop::FirstPerson fpCombat; // the game's player's (movechara.cpp: in the state set with that file's statics)
} // namespace dc::game

namespace coop {

namespace {

// The eye sits this far ahead of the body's centre, so the body is behind the near plane while the arms and weapon swinging forward
// stay in view.
constexpr float kFpAhead = 2.5f;

struct View {
    bool  on = false;
    float yaw = 0.0f;
    float pitch = 0.0f; // above 0 looks down, as the game's viewAngleV
    float height = 0.0f; // the follow camera's as the view opened, put back behind him as it closes
};
View g_first_view;
COOP_LOCAL(g_first_view, "this copy's own player's look (its screen; the step reads the steer row made from it)");
float g_first_aim_mouse[2] = {};
COOP_LOCAL(g_first_aim_mouse, "the mouse's turn not yet sent as the right stick (this copy's own pad)");

// Options' Invert First Person: this copy's own player's taste, so it turns the pad before it is sent and never the step.
float PitchSign() {
    return dc::platform::ConfigGet().first_person_invert_y ? -1.0f : 1.0f;
}

// The head's place, worked out on copies of its frames: GetWorldPosition on the real ones would leave their world matrices current on
// this copy alone, and the next step takes its hit points from those (the copies parted in the middle of a fight).
void HeadPosition(const CFrame *head, float *out) {
    std::vector<CFrame> chain;

    for (const CFrame *frame = head; frame != nullptr; frame = frame->parent) {
        chain.push_back(*frame);
    }
    for (std::size_t i = 0; i < chain.size(); i++) {
        chain[i].parent = i + 1 < chain.size() ? &chain[i + 1] : nullptr;
        chain[i].child = nullptr;
        chain[i].world_valid = false;
    }

    sceVu0FVECTOR origin = {0.0f, 0.0f, 0.0f, 1.0f};

    chain[0].GetWorldPosition(out, origin);
}

// This copy's own player is a body (players 2-6 linked), not the game's player.
bool OwnIsBody() {
    return OwnSlot() > 0 && OwnSlot() != ResidentPlayer() - 1;
}

struct Own {
    bool  on = false;
    bool  aim = false; // the retail aiming view opened from it
    float yaw = 0.0f;
    float pitch = 0.0f;
};

Own OwnState() {
    if (mode != GAME_MODE_DUNGEON) {
        return {};
    }
    if (OwnIsBody()) {
        BodyScope     body(OwnSlot());
        const Combat &c = CurCombat();

        if (c.fp.on == 0 || CurBody().chara == nullptr || CurBody().chara->frame == nullptr) {
            return {};
        }
        return c.aiming ? Own{true, true, c.aim_yaw, -c.aim_pitch} : Own{true, false, c.fp.yaw, 0.0f};
    }
    if (fpCombat.on == 0 || CharaFrame == nullptr) {
        return {};
    }
    return viewMode__2 != 0 ? Own{true, true, viewAngleH__2, viewAngleV__2} : Own{true, false, fpCombat.yaw, 0.0f};
}

int OwnPort() {
    return OwnIsBody() ? 1 : 0;
}

} // namespace

void FirstPersonOn(FirstPerson &fp, float yaw, int who) {
    fp.on = 1;
    fp.yaw = std::remainder(yaw, TWO_PI);
    fp.pitch = 0.0f;
    fp.wait = 120;
    fp.who = who;
}

constexpr float kPitchSteps = 1024.0f; // a radian's steps in the row

std::int32_t FirstPersonRow(std::int32_t steer) {
    const Own own = OwnState();

    if (!own.on || own.aim || !g_first_view.on) {
        return steer;
    }
    return (std::int32_t) std::lround(g_first_view.pitch * kPitchSteps) * 65536 + (std::int16_t) steer;
}

float FirstPersonStep(FirstPerson &fp, float steer, int port) {
    // (a row of exactly 0 is a pad at rest for its player: a menu, a join. The heading stays.)
    if (steer != 0.0f) {
        const float row = std::remainder(steer - PI, TWO_PI);

        // The rows on their way as the view opened are the old camera's: the first by the view starts on the heading it opened with.
        if (fp.wait > 0 && std::fabs(std::remainder(row - fp.yaw, TWO_PI)) > 0.2f) {
            fp.wait--;
        } else {
            const std::int32_t sent = NetplaySteer(port);

            fp.wait = 0;
            fp.yaw = row;
            fp.pitch = sent == kInputNoSteer ? g_first_view.pitch : std::clamp((float) ((sent - (std::int16_t) sent) / 65536) / kPitchSteps, -1.0f, 0.65f);
        }
    }
    return fp.yaw + PI;
}

bool FirstPersonViewOn() {
    return OwnState().on;
}

bool FirstPersonTakesLook(int port) {
    return port == OwnPort() && OwnState().on;
}

float FirstPersonCameraAngle(float camera) {
    return g_first_view.on && OwnState().on ? g_first_view.yaw + PI : camera;
}

void FirstPersonViewTick() {
    const Own own = OwnState();
    View     &view = g_first_view;

    if (own.on != view.on) {
        std::fprintf(stderr, "coop: first person combat: this copy's view %s at link tick %lld, heading %.2f\n", own.on ? "on" : "off",
                     (long long) NetplayLinkTick(), own.on ? own.yaw : view.yaw);
    }
    if (!own.on) {
        view.on = false;
        return;
    }

    std::optional<BodyScope> body;

    if (OwnIsBody()) {
        body.emplace(OwnSlot());
    }

    CCameraFollow *camera = OwnIsBody() ? CoopCameraObject() : &MainCamera__4;

    if (!view.on) {
        view = {true, own.yaw, 0.0f, camera->height};
    }

    if (own.aim) {
        view.yaw = own.yaw;
        view.pitch = own.pitch;
    } else {
        const int    lock = OwnIsBody() ? CurCombat().lock : lockOnTargetFlag != 0 ? lockOnTargetNo : -1;
        const float *at = OwnIsBody() ? CurBody().pos : CharaFrame->position;

        if (lock >= 0 && NowMonstorUnit != nullptr) { // a lock-on turns the view to the target instead
            sceVu0FVECTOR target;

            NowMonstorUnit->chara[lock][0].GetPosition(target);

            const float x = target[0] - at[0];
            const float z = target[2] - at[2];
            const float pitch = std::atan2(at[1] + 14.5f - (target[1] + 8.0f), std::max(std::hypot(x, z), 1.0f));

            view.yaw += 0.3f * std::remainder(std::atan2(x, z) - view.yaw, TWO_PI);
            view.pitch += 0.3f * (std::clamp(pitch, -1.0f, 0.65f) - view.pitch);
        } else {
            InputPadState pad;
            const int     port = OwnPort();
            const bool    live = NetplayCameraPad(port, pad); // linked: this copy's controller as read now, not the agreed pad
            float         yaw = 0.0f;
            float         tilt = 0.0f;

            NetplayCameraMouse(port, 1.0f, yaw, tilt);
            view.yaw -= 0.045f * (live ? Stick(pad.right_x) : port == 0 ? GamePad.GetRXf() : 0.0f) + yaw;
            view.pitch += 0.035f * PitchSign() * (live ? Stick(pad.right_y) : port == 0 ? GamePad.GetRYf() : 0.0f); // up looks up
            view.pitch = std::clamp(view.pitch + 0.04f * tilt, -1.0f, 0.65f);
            view.yaw = dc::input::MouseLookEyeAngleH(view.yaw); // (none while linked)
            view.pitch = dc::input::MouseLookEyeAngleV(view.pitch);
        }
    }
    view.yaw = std::remainder(view.yaw, TWO_PI);

    // The follow camera waits behind the look, for the way out.
    camera->SetAngleSoon(view.yaw + PI);
    camera->SetHeight(view.height);
}

bool FirstPersonEye(float *eye, float *ref) {
    const Own own = OwnState();

    if (!own.on || own.aim || !g_first_view.on) {
        return false;
    }

    std::optional<BodyScope> body;

    if (OwnIsBody()) {
        body.emplace(OwnSlot());
    }

    CFrame       *frame = OwnIsBody() ? (CFrame *) CurBody().chara->frame : (CFrame *) CharaFrame;
    sceVu0FVECTOR at;

    if (OwnIsBody()) {
        PartnerEyeView(at, ref); // (her eye's height; its look is the aim's)
    } else {
        sceVu0CopyVector(at, CharaFrame->position);
        at[1] += CharaHeight(UserStatus) - 1.5f + BtActStatus.camera_shake_offset;
    }

    const float side[2] = {std::sin(g_first_view.yaw), std::cos(g_first_view.yaw)};

    // Running leans him forward and his head with it: the eye keeps the clearance it has standing ahead of his head (jnt12_1; without
    // it, or past 2x, the fixed spot).
    float ahead = kFpAhead;

    if (CFrame *head = frame->SearchFrame((char *) "jnt12_1")) {
        sceVu0FVECTOR head_at;

        HeadPosition(head, head_at);
        ahead = std::clamp(kFpAhead + (head_at[0] - at[0]) * side[0] + (head_at[2] - at[2]) * side[1], kFpAhead, 2.0f * kFpAhead);
    }

    const float flat = std::cos(g_first_view.pitch);

    eye[0] = at[0] + ahead * side[0];
    eye[1] = at[1];
    eye[2] = at[2] + ahead * side[1];
    eye[3] = 1.0f;
    ref[0] = eye[0] + 10.0f * flat * side[0];
    ref[1] = eye[1] - 10.0f * std::sin(g_first_view.pitch);
    ref[2] = eye[2] + 10.0f * flat * side[1];
    ref[3] = 1.0f;
    return true;
}

void FirstPersonAimPad(InputPadState &pad, int port) {
    float yaw = 0.0f;
    float tilt = 0.0f;

    if (!OwnState().aim) {
        g_first_aim_mouse[0] = g_first_aim_mouse[1] = 0.0f;
        return;
    }
    if (PitchSign() < 0.0f) {
        pad.right_y = (std::uint8_t) std::min(256 - pad.right_y, 255);
    }
    NetplayCameraMouse(port, 1.0f, yaw, tilt);
    g_first_aim_mouse[0] += yaw;
    g_first_aim_mouse[1] += 0.04f * tilt; // (tilt: -pitch / 0.04)

    // The aiming view turns 0.02 a tick at full stick: what does not fit goes out on the next ticks.
    std::uint8_t *axes[2] = {&pad.right_x, &pad.right_y};

    for (int i = 0; i < 2; i++) {
        const float had = Stick(*axes[i]);
        const float want = std::clamp(had + g_first_aim_mouse[i] / 0.02f, -1.0f, 1.0f);
        const int   step = (int) std::lround(std::fabs(want) * 78.0f);

        if (g_first_aim_mouse[i] == 0.0f || step == 0) {
            continue;
        }
        *axes[i] = (std::uint8_t) std::clamp(want > 0.0f ? 128 + 49 + step : 128 - 50 - step, 0, 255); // (past AxisCalibration's dead zone)
        g_first_aim_mouse[i] -= 0.02f * (Stick(*axes[i]) - had);
    }
}

} // namespace coop
