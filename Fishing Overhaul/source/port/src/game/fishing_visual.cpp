// Fishing Overhaul: the block a frame's built model is registered under (render::Draw3DFindVisual), for cutting a
// pond's bank where a river meets it (fishing_overhaul.cpp). Its own file: visual.hpp and editground.hpp clash.

#include "framevu1.hpp"
#include "visual.hpp"

namespace dc::game {

const void *FishingFrameBlock(CFrame *frame) {
    const CVisualVu1 *visual = static_cast<CFrameVu1 *>(frame)->visual;
    return visual != nullptr ? visual->vu_data : nullptr;
}

} // namespace dc::game
