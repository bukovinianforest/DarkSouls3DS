#pragma once
#include <3ds.h>
#include <citro3d.h>
#include "bomb_fx_file.h"
#include "bomb_presentation.h"
#include "engine/renderer/renderer.h"
namespace ds::visuals {
class BombVisuals {
public:
    bool init(const char* dir);
    void shutdown(); // owning SurfaceEffects releases only after Renderer::waitIdle
    uint32_t gpuBytes()const{return vertex_capacity_*sizeof(SurfaceVertex)+texture_bytes_;}
    bool ready()const{return vertices_ && textures_ready_==8;}
    unsigned update(const gameplay::ProjectilePool& pool,float dt,Vec3* sounds){return state_.update(pool.shots(),dt,sounds);}
    // replay: draw the batches the last non-replay draw built (SurfaceEffects::setReplay); forget clears them.
    void draw(const gameplay::ProjectilePool& pool,const Mat4& view,const Mat34* hand,int variant,float action_time,uint32_t fog_color,RenderStats* stats,bool replay=false);
    void forget(){batch_count_=0;}
    const BombPresentation& state()const{return state_;}
private:
    BombFxData data_{};BombPresentation state_{};
    C3D_Tex textures_[8]{};unsigned textures_ready_=0;
    SurfaceVertex* vertices_=nullptr;uint32_t vertex_capacity_=0,texture_bytes_=0;
    struct Batch{unsigned first,count,texture,blend;};Batch batches_[24]{};unsigned batch_count_=0;
    void build(const gameplay::ProjectilePool& pool,const Mat4& view,const Mat34* hand,int variant,float action_time);
};
}
