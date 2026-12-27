#pragma once

#include <functional>
#include <string_view>

// Ride Dran: the guardian of Divine Beast Cave rests in Norune once freed, and carries Toan over it (dran_ride.cpp).
namespace dc::game {
class CCamera;
class CCameraFollow;
}
namespace dc::render {
struct PortDecodedTexture;
}

namespace dc::game::dranride {

void TownLoad(); // after the town and Toan are loaded
void TownStep(); // once a frame in town, before Toan moves
bool Ride();     // in Toan's step: true when Dran carried him, so the town does not walk him
bool Riding();   // from getting on to standing beside Dran again
/** Co-op: whether a player other than Toan sits behind him; puts pos and rot there. Whoever stands by as Toan climbs on comes along. */
bool Seat(int player, float pos[3], float rot[3]);
/** A rider's camera follows him, turned by that player's right stick. rest: the frames since it was. */
void Watch(CCameraFollow *camera, float rx, float ry, int &rest);
void CameraOut(CCamera *camera); // the town's camera, once it has moved: kept out of him
void TownDraw(); // with the town's characters
void HintDraw(); // with the HUD

constexpr int kHorn = 214;    // Dran's Horn: an item the original game has the name, picture and model of, and never gives
void Blow();                  // put on Toan in a town's item menu
bool Blown();                 // the menu closes all the way for it
bool Gives();                 // he gave the horn just now, once: its scene is to run
bool Carry(int map);          // a place chosen on the menu's world map: true when they fly and he takes Toan there, else the game does
bool Scene();                 // on the way there: no keys and no clock
int  Leaves();                // the picture has gone black on it: the map to go to, once; else -1
void PaintHorn(std::string_view name, render::PortDecodedTexture &sheet); // its picture into the items' sheet as that loads

/** A soft round shadow on the ground about x, z: how far it goes to each side and ahead of yaw, and how dark it is (of 128). */
void Shadow(float x, float z, float across, float along, float yaw, float dark, const std::function<float(float, float)> &ground);

} // namespace dc::game::dranride
