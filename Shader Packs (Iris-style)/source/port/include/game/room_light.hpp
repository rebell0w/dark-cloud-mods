#pragma once

namespace dc::game {

class CEditGround;
class CMapParts;

// Shader packs (room_light.cpp): each drawn tick, a room's windows and lamps for the pack.
void RoomLightTell(const char *room, CMapParts *parts, int count);
// The same for a town's lit windows and lamps after dark.
void TownLightTell(int town, CEditGround &ground, float hour);

} // namespace dc::game
