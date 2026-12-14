// Georama Plus: the two road plots below the Mayor's steps, drawn again by GeoramaPlusStepsRoad (georama_plus.cpp),
// are drawn subdivided here with their road bent north up to the steps, and the east one once more shifted 30 west,
// over the seam, and faded out on both sides, so the seam between the plots' two pictures doesn't show. Their material
// and UVs are the road's own.
#include "render/draw3d.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <unordered_map>

namespace dc::game { extern bool GeoramaPlusRoadActive, GeoramaPlusRoadOverlay; }
namespace dc::render {
namespace {
struct Captured { std::vector<uint32_t> indices; };
std::unordered_map<const Draw3DVisual *, Captured> originals;
struct Key {
    const Draw3DVisual *source;
    std::array<float, 16> model;
    bool overlay;
    bool operator<(const Key &b) const {
        if (source != b.source) return std::less<const Draw3DVisual *>{}(source, b.source);
        if (overlay != b.overlay) return overlay < b.overlay;
        return model < b.model;
    }
};
// Never destroyed: the copies' grass would otherwise be let go after Modern Grass & Relief's own lists, at exit.
std::map<Key, Draw3DVisual> &roads = *new std::map<Key, Draw3DVisual>;
std::mutex g_road_mutex; // visuals are built on the loading thread while the scene draws
float Smooth(float x) { x = std::clamp(x, 0.0f, 1.0f); return x*x*(3.0f-2.0f*x); }
gfx::Vertex3D Mix(const gfx::Vertex3D &a, const gfx::Vertex3D &b, const gfx::Vertex3D &c, float u, float v) {
    gfx::Vertex3D p{};
    const float t = 1.0f-u-v;
    for (int k=0;k<3;k++) {
        p.position[k]=a.position[k]*t+b.position[k]*u+c.position[k]*v;
        p.normal[k]=a.normal[k]*t+b.normal[k]*u+c.normal[k]*v;
    }
    for (int k=0;k<2;k++) p.uv[k]=a.uv[k]*t+b.uv[k]*u+c.uv[k]*v;
    for (int k=0;k<4;k++) p.color[k]=static_cast<uint8_t>(std::clamp(std::lround(a.color[k]*t+b.color[k]*u+c.color[k]*v),0l,255l));
    return p;
}
}
// Modern Grass & Relief, when it is on, takes the joined road as ground that grows nothing, so no grass grows through
// it (patches/with/Modern Grass & Relief/georama_road_grass.patch fills this in).
void GeoramaPlusRoadGrass(Draw3DVisual &road) {
    (void)road;
}
void GeoramaPlusRoadCapture(const Draw3DVisual &visual) {
    // Source addresses can be reused on reload. Invalidate copies before retaining new topology.
    std::lock_guard lock(g_road_mutex);
    originals.erase(&visual);
    std::erase_if(roads,[&](const auto &entry){return entry.first.source==&visual;});
    if (std::ranges::any_of(visual.strips,[](const Draw3DStrip &s){return s.texture_name.starts_with("e01");}))
        originals[&visual].indices=visual.indices;
}
// Draw3DDrawVisual, per strip: the overlay is blended by its vertices' alpha, with no alpha test (the road's own
// state cuts faint texels off at a threshold, which left a hard edge where it fades) and no depth written. Only the
// copies made here are drawn immediate while GeoramaPlusRoadOverlay is set.
void GeoramaPlusRoadState(const Draw3DVisual &visual, gfx::DrawState &state) {
    if (!game::GeoramaPlusRoadOverlay || !visual.immediate) return;
    state.blend = true;
    state.alpha = {.a = 0, .b = 1, .c = 0, .d = 1, .fix = 0x80};
    state.alpha_test = false;
    state.depth_write = false;
}
const Draw3DVisual &GeoramaPlusRoadVisual(const Draw3DVisual &source,const float model[4][4]) {
    if (!game::GeoramaPlusRoadActive || source.immediate) return source;
    std::lock_guard lock(g_road_mutex);
    auto found=originals.find(&source);
    if (found==originals.end() || found->second.indices.empty()) return source;
    const bool overlay=game::GeoramaPlusRoadOverlay;
    Key key{&source,{},overlay};
    for(int c=0;c<4;c++) for(int r=0;r<4;r++) key.model[c*4+r]=model[c][r];
    // The game recomputes a plot's matrix each frame: float noise, and its height wobbles by ~0.01. The copy only
    // uses where the matrix puts x and z (rows 0 and 2), so a copy made for nearly the same x/z is the same copy. (An
    // exact match made a new one almost every frame, which Modern Grass & Relief took for a new thing each time and
    // let grass grow over the road until it had stayed put.)
    for(auto &[k,copy]:roads){
        if(k.source!=&source||k.overlay!=overlay) continue;
        bool near=true;
        for(int i=0;i<16&&near;i++) near=i%4==1||std::fabs(k.model[i]-key.model[i])<0.01f;
        if(near) return copy;
    }
    const float det=model[0][0]*model[2][2]-model[2][0]*model[0][2];
    if (std::fabs(det)<1e-6f) return source;
    if (roads.size()>32) roads.clear();
    Draw3DVisual result;
    result.immediate=true;
    result.vertex_colour=true; // the overlay's fade is in the vertices' alpha
    const auto &indices=found->second.indices;
    constexpr int n=16;
    auto emit=[&](const gfx::Vertex3D &a,const gfx::Vertex3D &b,const gfx::Vertex3D &c,float u,float v){
        auto p=Mix(a,b,c,u,v);
        const float x=model[3][0]+model[0][0]*p.position[0]+model[1][0]*p.position[1]+model[2][0]*p.position[2];
        const float z=model[3][2]+model[0][2]*p.position[0]+model[1][2]*p.position[1]+model[2][2]*p.position[2];
        // The overlay moves 30 west: solid over the seam (x 0, both pictures' edge texels), gone 25 either side.
        const float dx=overlay?-30.0f:0.0f;
        const float keep=overlay?1.0f-Smooth((std::fabs(x+dx)-5.0f)/20.0f):1.0f;
        // The road band (z ~418..484) runs up to the bottom step (~518) across the steps' width, tapering out beside it.
        const float widen=1.0f-Smooth((std::fabs(x+dx)-30.0f)/20.0f);
        const float dz=32.0f*widen*Smooth((z-445.0f)/30.0f);
        if(!source.vertex_colour) p.color[0]=p.color[1]=p.color[2]=p.color[3]=128;
        p.color[3]=static_cast<uint8_t>(std::lround(p.color[3]*keep));
        p.position[0]+=(model[2][2]*dx-model[2][0]*dz)/det;
        p.position[2]+=(model[0][0]*dz-model[0][2]*dx)/det;
        result.indices.push_back(static_cast<uint32_t>(result.vertices.size()));
        result.vertices.push_back(p);
    };
    for(const auto &strip:source.strips){
        if(strip.first_index+strip.index_count>indices.size()) return source;
        auto out=strip;out.first_index=static_cast<uint32_t>(result.indices.size());
        for(uint32_t i=strip.first_index;i+2<strip.first_index+strip.index_count;i+=3){
            if(indices[i]>=source.vertices.size()||indices[i+1]>=source.vertices.size()||indices[i+2]>=source.vertices.size()) return source;
            const auto &a=source.vertices[indices[i]],&b=source.vertices[indices[i+1]],&c=source.vertices[indices[i+2]];
            for(int row=0;row<n;row++) for(int col=0;col<n-row;col++){
                const float u=float(row)/n,v=float(col)/n,h=1.0f/n;
                emit(a,b,c,u,v);emit(a,b,c,u+h,v);emit(a,b,c,u,v+h);
                if(row+col<n-1){emit(a,b,c,u+h,v);emit(a,b,c,u+h,v+h);emit(a,b,c,u,v+h);}
            }
        }
        out.index_count=static_cast<uint32_t>(result.indices.size())-out.first_index;
        result.strips.push_back(out);
    }
    if(std::getenv("KZ_GEORAMA_ROAD_LOG")){
        std::fprintf(stderr,"georama road: joined mesh at %.1f %.1f, %zu triangles, texture %s\n",model[3][0],model[3][2],result.indices.size()/3,result.strips.empty()?"":result.strips[0].texture_name.c_str());
    }
    Draw3DVisual &joined=roads.emplace(key,std::move(result)).first->second;
    GeoramaPlusRoadGrass(joined); // after it is stored: the grass keeps where the drawing lives
    return joined;
}
} // namespace dc::render
