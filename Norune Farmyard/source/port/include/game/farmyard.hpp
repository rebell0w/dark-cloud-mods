#pragma once

// Norune Farmyard: the rooster and hens in the pen beside the Mayor's airship (farmyard.cpp).
namespace dc::game::farmyard {

void TownLoad(); // after the town and Toan are loaded
void TownStep(); // once a frame in town
void TownDraw(); // with the town's characters

} // namespace dc::game::farmyard
