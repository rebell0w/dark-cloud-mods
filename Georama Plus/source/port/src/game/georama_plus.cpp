// Georama Plus mod: a friendlier Georama (town building) mode.
//
// - Zoom: the mouse wheel and the right stick (up / down) zoom smoothly; B steps through near / middle / far. Retail had the
//   three distances in MoveEditCursor but nothing ever switched them.
// - The mouse is the pointer while you build: moving it moves the hand over the ground, left click places / picks
//   up, right click turns the part you hold (or puts the part under the hand away), the middle button held turns
//   the view. Stick, keys and pad work as before.
// - A part that cannot go where you click says so (sound + text) instead of doing nothing.
// - Ctrl+Z (R3 on a pad; L2 / R2 turn the part) undoes the last part you placed, picked up or put away (while you are in Georama mode).
// - A grid of the plots around the hand, turned on and off with G (L3 on a pad), flashing red when a part is refused.
//
// Hooks (patches/georama_plus.patch): editloop.cpp MoveEditCursor / MoveCamera / MainEditMode / EditMainDraw,
// editmenu.cpp EditMenuLoop. The mouse belongs to Georama Plus (InputSetMenuMouse) only while the Georama field
// runs; every other mode gives it back.

#include "common.h"

#include <libvu0.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "camerafollow.hpp"
#include "edit.hpp"
#include "editarea.hpp"
#include "editground.hpp"
#include "editloop.hpp"
#include "editmapscript.hpp"
#include "editmenu.hpp"
#include "editpartsinfo.hpp"
#include "gamepad.hpp"
#include "main.hpp"
#include "mainselect.hpp"
#include "mapparts.hpp"
#include "mathconst.h"
#include "menu_draw.hpp"
#include "mglib.hpp"
#include "platform/input.hpp"
#include "render/draw2d.hpp"
#include "render/draw3d.hpp"
#include "render/gs_state.hpp"
#include "snd.hpp"
#include "ui/framework.hpp"

namespace dc::game {

using namespace dc::render;

namespace {

// Zoom stops: z = -1 (closer than retail allowed), 0 / 1 / 2 = retail's three camera distances.
constexpr std::array<float, 4> kDistance = {500.0f, 1000.0f, 2000.0f, 4000.0f};
constexpr std::array<float, 4> kHeight = {600.0f, 1000.0f, 1400.0f, 2000.0f};
constexpr std::array<float, 4> kCursor = {0.8f, 1.0f, 1.2f, 1.5f};
constexpr float                kZoomMin = -1.0f, kZoomMax = 2.0f;

constexpr std::uint32_t kButtonMiddle = 4;
constexpr int kUndoMax = 64;
constexpr int kSoundBuild = 13, kSoundBuildRobot = 333; // what MoveEditCursor plays for a placed part

struct Action {
    bool  placed; // true: a part was put down (undo takes it away); false: one came off (undo puts it back)
    int   parts_no, rot_y;
    float pos[3]; // the part's own position, as the Georama save keeps it
};

struct State {
    bool                mouse = false; // the mouse is ours (InputSetMenuMouse)
    std::uint32_t       buttons = 0, pressed = 0;
    float               zoom = 0.0f, zoom_goal = 0.0f;
    bool                undo_key = false, zoom_key = false;
    bool                grid = true, grid_key = false;
    std::vector<Action> undo;
    int                 undo_map = -1;
    std::string         message;
    int                 message_frames = 0;
    bool                message_bad = false;
    int                 refused_frames = 0;
} S;

float Stop(const std::array<float, 4> &table, float z) {
    const float t = std::clamp(z, kZoomMin, kZoomMax) - kZoomMin; // 0..3
    const int   i = std::min(static_cast<int>(t), 2);
    return table[i] + (table[i + 1] - table[i]) * (t - static_cast<float>(i));
}

bool Held(const char *key) { return InputBindSourceHeld(key); }

bool CtrlHeld() { return Held("Left_Ctrl") || Held("Right_Ctrl"); }

// A controller was the last thing used (the pad state the game reads has keys and mouse buttons folded in: R3 is
// also the middle mouse button and B).
bool UsingPad() { return InputActiveGlyphFamily() != InputGlyphFamily::Keyboard; }

// A controller button pressed this frame. CGamePad::Down never reports L3 / R3 outside debug mode, so read the raw
// edge; with Select held they stay debug mode's (Select + L2 + L3 / R3: editor overlay, debug menu).
bool PadPressed(int button) {
    return UsingPad() && (GamePad.GetPadDown() & button) != 0 && (GamePad.GetPadOn() & PAD_SELECT) == 0;
}

void Say(std::string text, bool bad) {
    S.message = std::move(text);
    S.message_frames = 90;
    S.message_bad = bad;
    if (bad) {
        S.refused_frames = 30;
    }
}

#if !__has_include("dev_console.hpp") // Dev Tools tells whether a menu has the mouse; without it, what this file asked for last
[[maybe_unused]] bool InputMenuMouseOn() { return S.mouse; }
#endif

void TakeMouse(bool on) {
    if (on) {
        if (!S.mouse) {
            InputTakeMenuMouse(); // drop motion gathered before
            S.buttons = 0;
        }
        // checked every frame: another screen (options) may have handed it back meanwhile. Only switched when off:
        // InputSetMenuMouse drops the motion and wheel gathered so far, so calling it each frame would eat them.
        if (!InputMenuMouseOn()) {
            InputSetMenuMouse(true);
        }
        S.mouse = true;
    } else if (S.mouse) {
        InputSetMenuMouse(false);
        S.mouse = false;
        S.buttons = S.pressed = 0;
    }
}

CMapParts *PartAt(const float *pos) {
    return pEditGround != nullptr ? pEditGround->GetParts(pos[0], pos[1], pos[2]) : nullptr;
}

void Remember(const Action &action) {
    if (S.undo_map != MapNo) {
        S.undo.clear();
        S.undo_map = MapNo;
    }
    if (static_cast<int>(S.undo.size()) >= kUndoMax) {
        S.undo.erase(S.undo.begin());
    }
    S.undo.push_back(action);
}

void Undo() {
    if (pEditGround == nullptr || S.undo.empty() || S.undo_map != MapNo) {
        Say("Nothing to undo", true);
        SndSePlay(MENU_SOUND_REFUSE, -1, 0);
        return;
    }
    if (pEditGround->CheckEffect() != 0) {
        return; // a part is still landing: try again once it is down
    }
    const Action action = S.undo.back();
    S.undo.pop_back();
    const float x = action.pos[0] + 1.0f, y = action.pos[1], z = action.pos[2] + 1.0f; // as CEditGround::Load re-places

    if (action.placed) {
        int parts_no = 0, rot_y = 0;
        if (pEditGround->DeleteMapParts(&parts_no, &rot_y, x, y, z) < 0) {
            Say("Can't undo that", true);
            SndSePlay(MENU_SOUND_REFUSE, -1, 0);
            return;
        }
        EdSePlay(static_cast<ED_SOUND_ID>(0xE), -1); // MoveEditCursor's sound for a part put away
    } else {
        // A part held in the hand after it was picked up goes back where it came from, so the hand is emptied.
        if (EditMenuStatus.mode == EDIT_MENU_MODE_REPLACE) {
            EditMenuStatus.mode = EDIT_MENU_MODE_MOVE;
            NowSelectParts = -1;
            NowSelectAngle = 0;
        }
        const int plot = pEditGround->SetMapParts(action.parts_no, x, y, z, action.rot_y);
        if (plot < 0) {
            Say("Can't undo: something is in the way", true);
            SndSePlay(MENU_SOUND_REFUSE, -1, 0);
            return;
        }
        pEditGround->SetBuildEffect(plot);
        SndSePlay(MapNo == TOWN_YELLOW_DROPS ? kSoundBuildRobot : kSoundBuild, -1, 0);
    }
    Say("Undone", false);
}

// The line drawing of DrawLine (edit.cpp), batched: ends are MGRotTransPers's GS window coordinates.
void DrawLines(std::vector<gfx::Vertex2D> &lines) {
    if (lines.empty()) {
        return;
    }
    sceGsTest test = mgPixelTest;
    test.bits.ate = 0;
    test.bits.aref = 0;
    test.bits.atst = SCE_GS_ALWAYS;
    test.bits.zte = 1;
    test.bits.ztst = SCE_GS_ALWAYS;

    gfx::DrawState state = MGPortDrawState();
    MGPortApplyTest(state, test);
    MGPortApplyZbuf(state, mgZBuffer);
    state.blend = true;
    state.fog = false;
    draw2d::DrawUntextured(gfx::Primitive::Lines, lines, state);
    MGPortCurrent().test = mgPixelTest;
    MGPortCurrent().zbuf = mgZBuffer;
}

void AddLine(std::vector<gfx::Vertex2D> &lines, float *from, float *to, u_char r, u_char g, u_char b, u_char a) {
    int s0[4], s1[4];
    if (MGRotTransPers(s0, from, 0) == 0 || MGRotTransPers(s1, to, 0) == 0) {
        return;
    }
    lines.push_back(draw2d::Vertex(MGPortLogicalX(s0[0] & 0xFFFF), MGPortLogicalY(s0[1] & 0xFFFF),
                                   MGPortDepth(static_cast<unsigned>(s0[2]) & 0xFFFFFF), 0.0f, 0.0f, r, g, b, a));
    lines.push_back(draw2d::Vertex(MGPortLogicalX(s1[0] & 0xFFFF), MGPortLogicalY(s1[1] & 0xFFFF),
                                   MGPortDepth(static_cast<unsigned>(s1[2]) & 0xFFFFFF), 0.0f, 0.0f, r, g, b, a));
}

// The plots within a few cells of the hand: each cell's outline at its own height, fading with distance.
void DrawGrid() {
    if (pEditGround == nullptr || ECursorFrame == nullptr) {
        return;
    }
    const float *hand = ECursorFrame->position;
    const int    code = pEditGround->GetAreaCode(hand[0], hand[1], hand[2]);
    if (code < 0 || code >= 4 || pEditGround->areas[code] == nullptr) {
        return;
    }
    CEditArea  *area = pEditGround->areas[code];
    const float unit = area->unit_size;
    if (unit <= 0.0f) {
        return;
    }
    const int   hx = static_cast<int>((hand[0] - area->offset_x) / unit);
    const int   hz = static_cast<int>((hand[2] - area->offset_z) / unit);
    const bool  red = S.refused_frames > 0;
    const u_char r = 255, g = red ? 70 : 255, b = red ? 70 : 255;
    constexpr int kReach = 6;

    std::vector<gfx::Vertex2D> lines;
    lines.reserve((2 * kReach + 1) * (2 * kReach + 1) * 8);
    for (int x = std::max(0, hx - kReach); x <= std::min(area->width - 1, hx + kReach); x++) {
        for (int z = std::max(0, hz - kReach); z <= std::min(area->height - 1, hz + kReach); z++) {
            if (area->GetCode(x, z) == 0x81) {
                continue; // not buildable (retail's grid leaves these out too)
            }
            const float dist = std::hypot(static_cast<float>(x - hx), static_cast<float>(z - hz));
            const float fade = std::clamp(1.0f - dist / (kReach + 0.5f), 0.0f, 1.0f);
            if (fade <= 0.0f) {
                continue;
            }
            const u_char a = static_cast<u_char>((red ? 110.0f : 60.0f) * fade);
            const float  x0 = area->offset_x + x * unit, z0 = area->offset_z + z * unit;
            const float  y = pEditGround->GetAlt(x0 + unit * 0.5f, hand[1], z0 + unit * 0.5f) + 3.0f;
            float c[4][4] = {{x0, y, z0, 1.0f}, {x0 + unit, y, z0, 1.0f}, {x0 + unit, y, z0 + unit, 1.0f}, {x0, y, z0 + unit, 1.0f}};
            for (int e = 0; e < 4; e++) {
                AddLine(lines, c[e], c[(e + 1) % 4], r, g, b, a);
            }
        }
    }
    DrawLines(lines);
}

} // namespace

// MainEditMode (every town mode but the menus) and EditMenuLoop: outside the Georama field the mouse goes back to
// the game; leaving Georama altogether forgets the undo list.
// Norune's ground model has a sand slab under the town ("cube2__f") whose corners stick out past the hills; walking
// never sees them, the Georama view does. Hidden while building (draw_on 2 = not drawn), drawn again when walking.
static void ShowSlab(CFrame *frame, bool show) {
    for (; frame != nullptr; frame = frame->brother) {
        if (std::strcmp(frame->name, "cube2__f") == 0) {
            frame->attr.draw_on = show ? 1 : 2;
        }
        ShowSlab(frame->child, show);
    }
}

void GeoramaPlusIdle() {
    if (pEditGround != nullptr && pEditGround->map_no == TOWN_NORUNE) {
        const bool building = GameMode == ED_MODE_GEORAMA || GameMode == ED_MODE_GEORAMA_MENU_INIT ||
                              GameMode == ED_MODE_GEORAMA_MENU || GameMode == ED_MODE_RETURN_MENU_GEORAMA;
        for (CFrame *frame : pEditGround->fixed_parts[0].frame) {
            ShowSlab(frame, !building);
        }
    }
    if (GameMode != ED_MODE_GEORAMA) {
        TakeMouse(false);
    }
    if (GameMode != ED_MODE_GEORAMA && GameMode != ED_MODE_GEORAMA_MENU_INIT && GameMode != ED_MODE_GEORAMA_MENU) {
        S.undo.clear();
    }
}

// MoveEditCursor, once a frame in the Georama field, before the hand moves: mouse, zoom, undo. *step_x / *step_z
// are the hand's move this frame in world units (the stick's, or one plot for the D-pad when stepped is true).
void GeoramaPlusCursor(float *step_x, float *step_z, float camera_angle, bool stepped) {
    TakeMouse(true);
    const InputMenuMouse mouse = InputTakeMenuMouse();
    S.pressed = mouse.buttons & ~S.buttons;
    S.buttons = mouse.buttons;

    // zoom: the wheel and the right stick up / down (smooth; MoveCamera's height from that stick is overridden by
    // GeoramaPlusCamera anyway), and B (the three retail stops). L1 / R1 and the stick's sides turn the view.
    const float stick = GamePad.GetRYf();
    const float pad_zoom = std::abs(stick) > 0.2f ? stick * 0.04f : 0.0f;
    S.zoom_goal = std::clamp(S.zoom_goal - mouse.wheel * 0.25f + pad_zoom, kZoomMin, kZoomMax);
    const bool zoom_key = Held("B");
    if (zoom_key && !S.zoom_key) {
        S.zoom_goal = S.zoom_goal < 0.5f ? 1.0f : S.zoom_goal < 1.5f ? 2.0f : 0.0f;
    }
    S.zoom_key = zoom_key;
    S.zoom += (S.zoom_goal - S.zoom) * 0.2f;

    if (!stepped) {
        // the stick's speed grows with the zoom as retail's three stops made it
        const float speed = Stop(kCursor, S.zoom);
        *step_x *= speed;
        *step_z *= speed;
    }

    // middle button held: the mouse turns the view
    if ((S.buttons & kButtonMiddle) != 0) {
        EditCamera.AddAngle(-mouse.dx * 0.005f);
    } else if (!stepped && (mouse.dx != 0.0f || mouse.dy != 0.0f)) {
        // the hand follows the mouse over the ground, faster the further out the camera is
        const float per_pixel = 0.0012f * std::hypot(Stop(kDistance, S.zoom), Stop(kHeight, S.zoom)) *
                                (MapNo == TOWN_YELLOW_DROPS ? 0.3f : 1.0f);
        const float right = mouse.dx * per_pixel, forward = mouse.dy * per_pixel;
        *step_x += right * std::cos(camera_angle) + forward * std::sin(camera_angle);
        *step_z += forward * std::cos(camera_angle) - right * std::sin(camera_angle);
    }

    // G / L3: the grid on or off
    const bool grid_key = Held("G");
    if ((grid_key && !S.grid_key) || PadPressed(PAD_L3)) {
        S.grid = !S.grid;
        Say(S.grid ? "Grid on" : "Grid off", false);
        SndSePlay(MENU_SOUND_CURSOR, -1, 0);
    }
    S.grid_key = grid_key;

    const bool undo_key = CtrlHeld() && Held("Z");
    if ((undo_key && !S.undo_key) || PadPressed(PAD_R3)) { // R3: the pad's undo (L2 / R2 turn the part)
        Undo();
    }
    S.undo_key = undo_key;

    if (S.message_frames > 0) {
        S.message_frames--;
    }
    if (S.refused_frames > 0) {
        S.refused_frames--;
    }
}

// MoveEditCursor, after retail set the camera for its stop: the zoomed distance and height, and the hand's size.
void GeoramaPlusCamera(CCameraFollow *camera, CFrame *hand) {
    float distance = Stop(kDistance, S.zoom), height = Stop(kHeight, S.zoom), scale = Stop(kCursor, S.zoom);
    if (MapNo == TOWN_YELLOW_DROPS) { // retail: the robot is small, its camera much closer
        distance *= 0.2f;
        height *= 0.6f;
        scale *= 0.36f; // retail shrank the hand by 0.6 twice there
    }
    camera->SetDistance(distance);
    camera->SetHeight(height);
    hand->SetScale(scale, scale, scale);
}

// A mouse button pressed this frame: 1 left, 2 right, 4 middle.
bool GeoramaPlusClick(int button) { return S.mouse && (S.pressed & static_cast<std::uint32_t>(button)) != 0; }

// Ctrl held: MoveCamera leaves L1 / R1 (Z / F keys) alone, so Ctrl+Z does not turn the view.
bool GeoramaPlusCtrl() { return S.mouse && CtrlHeld(); }

// MoveEditCursor, after SetMapParts for the part in the hand: remember it for undo, or say why it was refused.
void GeoramaPlusPlaced(int plot, int parts_no) {
    if (pEditGround == nullptr) {
        return;
    }
    if (plot >= 0 && plot < 128) {
        Action action{.placed = true, .parts_no = parts_no, .rot_y = 0, .pos = {}};
        float  pos[4];
        pEditGround->parts[plot].GetPosition(pos);
        std::copy_n(pos, 3, action.pos);
        Remember(action);
        return;
    }
    if (pEditGround->CheckEffect() != 0) {
        return; // the last part is still landing: retail ignores the press, so do we
    }
    EDITPARTS_INFO *info = EditPartsInfo.GetPartsInfo(parts_no);
    if (info != nullptr && info->stock > 0 && info->placed >= info->stock) {
        Say("None of those left to place", true);
    } else {
        Say("That doesn't fit there", true);
    }
    SndSePlay(MENU_SOUND_REFUSE, -1, 0);
}

// MoveEditCursor's DeleteMapParts (pick up, put away), remembering what came off for undo.
int GeoramaPlusDelete(int *parts_no, int *rot_y, float *pos) {
    Action     action{.placed = false, .parts_no = 0, .rot_y = 0, .pos = {}};
    CMapParts *part = PartAt(pos);
    if (part != nullptr) {
        float at[4];
        part->GetPosition(at);
        std::copy_n(at, 3, action.pos);
        action.rot_y = part->GetRotY();
    }
    const int id = pEditGround->DeleteMapParts(parts_no, rot_y, pos[0], pos[1], pos[2]);
    if (id >= 0 && part != nullptr) {
        action.parts_no = *parts_no;
        Remember(action);
    }
    return id;
}

// EditMainDraw, after the part's stock bar: the grid, the controls and the last message.
void GeoramaPlusDraw() {
    if (GameMode != ED_MODE_GEORAMA) {
        return;
    }
    const bool holding = EditMenuStatus.mode == EDIT_MENU_MODE_PLACE || EditMenuStatus.mode == EDIT_MENU_MODE_REPLACE;
    if (S.grid) {
        DrawGrid();
    }
    // left of the compass (top right)
    const InputGlyphFamily family = InputActiveGlyphFamily();
    const char *pad_hint = family == InputGlyphFamily::Xbox || family == InputGlyphFamily::SteamDeck ||
                                   family == InputGlyphFamily::SteamController || family == InputGlyphFamily::Switch
                               ? "Right stick zoom   LS grid   RS undo"
                               : "Right stick zoom   L3 grid   R3 undo";
    const char *hint = UsingPad() ? pad_hint
                     : holding ? "Click place   Right-click turn   Wheel zoom   Middle-drag view   G grid   Ctrl+Z undo"
                     : EditMenuStatus.mode == EDIT_MENU_MODE_MOVE
                         ? "Click pick up   Right-click put away   Wheel zoom   Middle-drag view   G grid   Ctrl+Z undo"
                         : "Wheel zoom   Middle-drag view   G grid   Ctrl+Z undo";
    ui::Label(hint, ui::ColorWhite, ui::Alignment::Left, true, 0.55f).Draw(12, 8);
    if (S.message_frames > 0) {
        ui::Label label(S.message, ui::ColorWhite, ui::Alignment::Center, true, 0.85f);
        if (S.message_bad) {
            label.SetCustomRgb(255, 120, 110);
        }
        label.Draw(320, 300);
    }
}

// CEditGround::Draw, after each placed part: in Norune, when both road plots just below the Mayor's gate steps are
// road, the two plots are drawn again over themselves, their road bent up to the steps (they stand on the seam
// between the two plots), after both plots so they lie on top. Then the east plot is drawn once more, shifted over the
// seam and faded out on both sides: the two plots have different pictures, and a hard join showed as a line.
// georama_plus_road.cpp does the bending and the fade.
bool GeoramaPlusRoadActive = false; // drawing the bent copies
bool GeoramaPlusRoadOverlay = false; // drawing the shifted, faded one over the seam
void GeoramaPlusStepsRoad(CEditGround *ground, int id, float time, float *lod_distance, int lowest, int highest) {
    constexpr float kStepsX = 0.0f, kStepsZ = 500.0f; // foot of the steps
    if (ground->map_no != TOWN_NORUNE || ground->areas[0] == nullptr || ground->road_parts == nullptr ||
        ground->area_visible[0] == 0 || id < 0 || id >= 128 || ground->parts[id].subtype != MAP_PARTS_SUBTYPE_ROAD) {
        return;
    }
    CEditArea  *area = ground->areas[0];
    const float half = area->GetUnitSize() * 0.5f;
    CVector3_i_ left{}, right{};
    area->GetPos(&left, kStepsX - half, 0.0f, kStepsZ - half);
    area->GetPos(&right, kStepsX + half, 0.0f, kStepsZ - half);
    if (area->GetPartsExtra(left.x, left.z) != MAP_PARTS_SUBTYPE_ROAD ||
        area->GetPartsExtra(right.x, right.z) != MAP_PARTS_SUBTYPE_ROAD) {
        return;
    }
    // Only after the last of the two is drawn: the later draw pass (1, then 2), then the later in the parts list.
    const int a_id = area->GetPartsID(left.x, left.z), b_id = area->GetPartsID(right.x, right.z);
    if (a_id < 0 || a_id >= 128 || b_id < 0 || b_id >= 128) {
        return;
    }
    const int a_pass = ground->parts[a_id].category_no, b_pass = ground->parts[b_id].category_no;
    const int last = a_pass != b_pass ? (a_pass > b_pass ? a_id : b_id) : std::max(a_id, b_id);
    if (id != last) {
        return;
    }
    static CMapParts copy;
    auto draw = [&](int part, float lift, bool overlay) {
        memcpy(static_cast<void *>(&copy), &ground->parts[part], sizeof(CMapParts));
        sceVu0FVECTOR position;
        ground->parts[part].GetPosition(position);
        position[1] += lift; // over the plots' own road, not fighting it
        copy.SetPosition(position);
        GeoramaPlusRoadActive = true;
        GeoramaPlusRoadOverlay = overlay;
        copy.DrawParts(time, lod_distance, lowest, highest, nullptr);
        GeoramaPlusRoadActive = GeoramaPlusRoadOverlay = false;
    };
    draw(a_id, 0.05f, false);
    draw(b_id, 0.05f, false);
    draw(b_id, 0.10f, true);
}

} // namespace dc::game
