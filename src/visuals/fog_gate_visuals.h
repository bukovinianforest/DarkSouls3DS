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
    void draw(const FogGateFrame& frame,const Mat4& view,RenderStats* stats,int flow,int uv_scale);
private:
    FogGateData data_;C3D_Tex textures_[2]{};unsigned textures_ready_=0;
    SurfaceVertex* vertices_=nullptr;float age_[kMaxFogGates]{};bool visible_[kMaxFogGates]{};bool loaded_=false;
};
}
