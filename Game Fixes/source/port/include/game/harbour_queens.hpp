#pragma once

// Game Fixes: the harbour (map 19, gedit/s09) shows Queens' own town up the hill in place of the plain stand-in the
// game drew there (harbour_queens.cpp).
namespace dc::game::harbour_queens {

void Textures(); // with the map's pictures, before its models are built
void Houses();   // once the map's models are built

} // namespace dc::game::harbour_queens
