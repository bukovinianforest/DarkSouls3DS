#pragma once
#include <3ds.h>
#include <citro3d.h>
#include "engine/renderer/renderer.h"
#include "contact_shadow.h"
#include "treasure_presentation.h"
#include "weapon_coating_presentation.h"

namespace ds::visuals {
unsigned treasureVertices(const TreasureFrame& frame,float age,Vec3 right,Vec3 up,SurfaceVertex* vertices,unsigned capacity);
unsigned coatingVertices(const CoatingFrame& frame,Vec3 right,Vec3 up,SurfaceVertex* vertices,unsigned capacity);
unsigned signVertices(const TreasureFrame& frame,float age,SurfaceVertex* vertices,unsigned capacity);
class TreasureVisuals {
public:
    bool init(const char* dir);
    void shutdown(); // existing SurfaceEffects owner has already waited for GPU completion
    bool ready() const {return texture_ready_ && vertices_;}
    uint32_t gpuBytes() const {return (texture_ready_?128*128:0)+(vertices_?kVertices*sizeof(SurfaceVertex):0);}
    // replay: draw the vertices the last non-replay draw built (SurfaceEffects::setReplay); forget clears them.
    void draw(const TreasureFrame& frame,float age,const Mat4& view,RenderStats* stats,const CoatingFrame& coating={},bool replay=false);
    void forget(){used_=0;}
private:
    // Both effects use the same source texture/blend. One upload/draw also
    // prevents overwriting a buffer still referenced by the GPU command list.
    static constexpr unsigned kVertices=(TreasureFrame::kCapacity+CoatingFrame::kCapacity+TreasureFrame::kMaxSigns*TreasureFrame::kSignStrokes)*6;
    C3D_Tex texture_{};
    bool texture_ready_=false;
    SurfaceVertex* vertices_=nullptr;
    unsigned used_=0;
};
} // namespace ds::visuals
