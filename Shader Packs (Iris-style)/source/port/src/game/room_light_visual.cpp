// Shader packs: the block a frame's built model is registered under (render::Draw3DFindVisual), for room_light.cpp. Its own
// file: visual.hpp and editground.hpp clash.
#include "framevu1.hpp"
#include "visual.hpp"

namespace dc::game {

const void *ShineFrameBlock(CFrame *frame) {
    const CVisualVu1 *visual = static_cast<CFrameVu1 *>(frame)->GetVisual();
    return visual != nullptr ? visual->vu_data : nullptr;
}

} // namespace dc::game
