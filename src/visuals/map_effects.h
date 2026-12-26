#pragma once
#include <3ds.h>
#include <citro3d.h>
#include "engine/renderer/renderer.h"
#include "map_effects_cards.h"
#include "map_fields.h"

namespace ds::visuals {
// Draws the placed effects of a map, its standing mist and its small lights. All memory is allocated at load; one draw
// per flip book in view, one for the mist and one for the lights.
class MapEffects {
public:
    // A picture of map data (ETC1A4), clamped and filtered; `bytes` grows by its size.
    static bool loadPicture(const char* dir,const char* name,C3D_Tex* tex,uint32_t* bytes);
    // The blend of pictures whose colour is already multiplied by its cover, and the one vertex buffer they are drawn from.
    static void bindCards(const SurfaceVertex* vertices,RenderStats* stats);
    bool init(const char* dir);
    void shutdown();                                   // SurfaceEffects' owner waits for the GPU first
    bool ready()const{return ready_;}
    const EffectsData& data()const{return data_;}
    void move(uint32_t placed,const Vec3& to){if(placed<data_.placed_count){float* p=data_.placed[placed].position;p[0]=to.x;p[1]=to.y;p[2]=to.z;}}
    void put(uint32_t placed,bool out){if(placed<kMaxPlacedEffects){if(out)off_[placed/32]|=1u<<(placed%32);else off_[placed/32]&=~(1u<<(placed%32));}}
    uint32_t gpuBytes()const{return texture_bytes_+vertex_count_*uint32_t(sizeof(SurfaceVertex));}
    // `visibility`: what the fog leaves per LUT position (fog_curve.h), null without fog. Replay draws the last cards again.
    // `fog_color`: the mist is no brighter than it. Returns the flip-book cards drawn.
    uint32_t draw(const Mat4& view,const VisParams& vis,const RenderSettings& settings,const float* visibility,const float fog_color[3],
                  float seconds,RenderStats* stats,bool replay);
    void forget(){for(auto& b:batches_)b={};mist_={};lights_={};mist_screens_=0;}
    // Of the last picture built: banks of mist, the share of the view they cover, small lights.
    uint32_t mistShown()const{return mist_.count/kMistVertices;}
    float mistScreens()const{return mist_screens_;}
    uint32_t lightsShown()const{return lights_.count/kLightVertices;}
private:
    struct Batch { uint32_t first=0,count=0; };
    void drawBatch(const Batch& batch,C3D_Tex* picture,bool* set,RenderStats* stats);
    EffectsData data_{};
    C3D_Tex textures_[kMaxEffectBooks]{};
    C3D_Tex mist_picture_{},light_picture_{};
    uint32_t textures_ready_=0,texture_bytes_=0,off_[kMaxPlacedEffects/32]{};
    SurfaceVertex* vertices_=nullptr;                  // the flip books' cards, then mist, then lights
    uint32_t vertex_count_=0,mist_start_=0,light_start_=0;
    bool ready_=false,mist_ready_=false,lights_ready_=false;
    Batch batches_[kMaxEffectBooks]{},mist_{},lights_{};
    float mist_screens_=0;
};
} // namespace ds::visuals
