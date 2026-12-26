#pragma once
#include "map_effects.h"
#include "strike_pool.h"

namespace ds::visuals {
// Draws the cards of attack effects (StrikePool) from the flip books of strikes.dfa: one draw per book in use. All memory
// is allocated at load; a map without the file has none.
class StrikeVisuals {
public:
    bool init(const char* dir);
    void shutdown();
    bool ready()const{return vertices_!=nullptr;}
    const StrikesData* data()const{return ready() ? &data_ : nullptr;}
    uint32_t gpuBytes()const{return texture_bytes_+(ready() ? kVertices*uint32_t(sizeof(SurfaceVertex)) : 0);}
    // As MapEffects::draw, whose shader state it needs. Returns the cards drawn.
    uint32_t draw(const StrikePool& cards,const Mat4& view,const VisParams& vis,const RenderSettings& settings,const float* visibility,
                  RenderStats* stats,bool replay);
    void forget(){for(auto& b:batches_)b={};}
private:
    static constexpr uint32_t kVertices=StrikePool::kCards*kEffectCardVertices;
    struct Batch { uint32_t first=0,count=0; };
    StrikesData data_{};
    C3D_Tex textures_[kMaxStrikeBooks]{};
    uint32_t textures_ready_=0,texture_bytes_=0;
    SurfaceVertex* vertices_=nullptr;
    Batch batches_[kMaxStrikeBooks]{};
};
} // namespace ds::visuals
