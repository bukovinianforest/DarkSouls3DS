#pragma once
#include "fog_gate.h"
#include "engine/renderer/renderer.h"
#include <citro3d.h>
namespace ds::visuals {
class FogGateVisuals {
public:
    bool init(const char* dir);
    void shutdown(); // SurfaceEffects owner waits for GPU completion first.
    bool ready()const{return loaded_ && (!data_.count || (vertices_&&textures_ready_==2));}
    float age(uint32_t entity)const{for(unsigned i=0;i<data_.count;++i)if(data_.gates[i].entity==entity)return age_[i];return 0;} // read-only capture witness
    uint32_t gpuBytes()const{return (vertices_?data_.count*kFogGateQuads*6*sizeof(SurfaceVertex):0)+(textures_ready_?128*128:0)+(textures_ready_==2?256*256:0);}
    void advance(float dt);
    // replay: draw the vertices the last non-replay draw built, without updating the gate state
    // (SurfaceEffects::setReplay); forget clears them.
    // `fog_color`: the scene's packed fog colour, for the layers that cover what is behind them.
    void draw(const FogGateFrame& frame,const Mat4& view,float zfar,uint32_t fog_color,RenderStats* stats,int flow,int uv_scale,bool replay=false);
    void forget(){used_=0;}
private:
    FogGateData data_;C3D_Tex textures_[2]{};unsigned textures_ready_=0;
    SurfaceVertex* vertices_=nullptr;float age_[kMaxFogGates]{};bool visible_[kMaxFogGates]{};bool loaded_=false;
    struct VeilDraw { unsigned first; float flow[4]; };
    VeilDraw veils_[kMaxFogGates*5]{};unsigned backing_=0,smoke_=0,used_=0,veil_count_=0;
    void build(const FogGateFrame& frame,const Mat4& view,float zfar);
};
}
