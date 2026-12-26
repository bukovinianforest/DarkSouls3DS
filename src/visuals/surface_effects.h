#pragma once
#include <3ds.h>
#include <citro3d.h>
#include "engine/renderer/renderer.h"
#include "engine/collision/collision_query.h"
#include "lighting/lighting_types.h"
#include "water_file.h"
#include "bomb_visuals.h"
#include "fog_gate_visuals.h"
#include "treasure_visuals.h"
#include "contact_shadow.h"
#include "map_effects.h"
#include "strike_visuals.h"
#include "gameplay/character/soul_mass.h"
#include "gameplay/combat/projectiles.h"
#include <algorithm>

namespace ds::visuals {
// The view depth from which nothing shows: past the fog wall everything has the fog's colour, as the backdrop does,
// and a light that only adds has none left.
inline float fogEnd(const RenderSettings& s) {
    const bool wall=s.fog && s.distance_fog && s.fog_wall && s.fog_depth==FogDepthMode::Linear;
    return wall ? std::min(s.zfar,fogCompleteDepth(s.fog_far,s.znear,s.zfar)) : s.zfar;
}
struct SurfaceFrameInfo {
    uint32_t shadow_candidates=0,shadow_casters=0,shadow_ground_misses=0,shadow_rejected_sectors=0;
    uint32_t shadow_vertices=0,water_patches=0,water_lit=0;
    uint32_t shadow_queries=0,shadow_clipped_rays=0;
    uint32_t shadow_receiver_overflows=0;
    uint32_t bonfire_quads=0,effects_shown=0,strikes_shown=0;
    Vec3 first_shadow_ground;
    float first_shadow_alpha=0;
};
// Optional, bounded visual passes. No gameplay/collision mutation; all GPU buffers allocated at load.
class SurfaceEffects {
public:
    static constexpr uint32_t kMaxShadows=5;
    static constexpr float kHumanoidShadowRadius=0.65f;
    bool init(const char* map_dir,bool water=true,bool required_bombs=false,bool required_gates=false);
    void shutdown(); // after Renderer::waitIdle, before C3D_Fini
    void advance(float dt);
    // Stereo's second eye: the draws reuse the vertices the first eye built since advance (same
    // view; only the projection uniform differs) instead of rewriting buffers the GPU may still be
    // reading for the first eye (Renderer::beginRightEye). Inputs passed while replaying are ignored.
    void setReplay(bool replay){replay_=replay;}
    void drawShadows(const ShadowCaster* casters,uint32_t count,const CollisionQuery& collision,const CollisionData& terrain,
                     const Mat4& view,const VisParams& visibility,const RenderSettings& settings,
                     const FogOverride* fog,const float fog_color[3],C3D_Tex* dummy,RenderStats* stats);
    void drawWater(const Mat4& view,const VisParams& visibility,const RenderSettings& settings,
                   const FogOverride* fog,const float fog_color[3],const float sh[3][4],C3D_Tex* dummy,RenderStats* stats);
    void drawBonfires(const dsl::FlameRecord* flames,uint32_t count,uint32_t lit_mask,
                      const Mat4& view,const VisParams& visibility,const RenderSettings& settings,
                      const FogOverride* fog,const float fog_color[3],C3D_Tex* dummy,RenderStats* stats);
    // The effects the map places (MapEffects) and those of attacks, after everything they glow over.
    void drawEffects(const StrikePool* strikes,const Mat4& view,const VisParams& visibility,const RenderSettings& settings,
                     const FogOverride* fog,const float fog_color[3],C3D_Tex* dummy,RenderStats* stats);
    MapEffects& effects(){return effects_;}
    const StrikesData* strikes()const{return strikes_.data();}
    // A shot whose flight has a picture among the attack effects gets no plain glow.
    void drawProjectiles(const gameplay::ProjectilePool& pool,const gameplay::SoulMasses& masses,const Mat4& view,const RenderSettings& settings,
                         const FogOverride* fog,const float fog_color[3],C3D_Tex* dummy,RenderStats* stats);
    BombVisuals& bombs(){return bombs_;}
    bool gatesReady()const{return gates_.ready();}
    float gateAge(unsigned gate)const{return gates_.age(gate);}
    bool treasuresReady()const{return treasures_.ready();}
    void drawTreasures(const TreasureFrame& frame,const Mat4& view,const RenderSettings& settings,
                       const FogOverride* fog,const float fog_color[3],C3D_Tex* dummy,RenderStats* stats,const CoatingFrame& coating={});
    void drawGates(const FogGateFrame& frame,const Mat4& view,const RenderSettings& settings,
                   const FogOverride* fog,const float fog_color[3],C3D_Tex* dummy,RenderStats* stats);
    void drawBombs(const gameplay::ProjectilePool& pool,const Mat4& view,const RenderSettings& settings,
                   const FogOverride* fog,const float fog_color[3],C3D_Tex* dummy,const Mat34* hand,int variant,float time,RenderStats* stats);
    bool ready() const {return dvlb_!=nullptr && shadows_!=nullptr && shadow_scratch_!=nullptr;}
    bool waterReady() const {return water_gpu_ && indices_ && normal_ready_;}
    bool flameReady() const {return flame_ready_ && flames_;}
    LoadError waterError() const {return water_error_;}
    uint32_t waterPatches() const {return water_.header ? water_.header->patches : 0;}
    uint32_t gpuBytes() const;
    const SurfaceFrameInfo& frameInfo() const {return frame_;}
private:
    void setup(const Mat4& view,const RenderSettings& settings,const FogOverride* fog,
               const float fog_color[3],C3D_Tex* dummy);
    static const float* fogTable(const RenderSettings& settings,const FogOverride* fog,const float fog_color[3],
                                 float out[kFogLutEntries]);
    DVLB_s* dvlb_=nullptr;
    shaderProgram_s program_{};
    int mvp_=-1,flow_=-1,uv_scale_=-1;
    BombVisuals bombs_;
    MapEffects effects_;
    StrikeVisuals strikes_;
    FogGateVisuals gates_;
    TreasureVisuals treasures_;
    WaterData water_;
    struct WaterRange { uint32_t first=0,count=0;bool lit=false;Vec3 eye; };
    WaterRange water_ranges_[kMaxWaterPatches];
    float water_sh_[3][4]={};                            // the environment the lit vertices were made with
    LoadError water_error_=LoadError::FileNotFound;
    C3D_Tex normal_{};
    C3D_Tex flame_{};
    bool flame_ready_=false;
    SurfaceVertex* flames_=nullptr;
    SurfaceVertex* projectiles_=nullptr;
    bool normal_ready_=false;
    SurfaceVertex* water_gpu_=nullptr;
    uint16_t* indices_=nullptr;
    SurfaceVertex* shadows_=nullptr;
    ContactShadowScratch* shadow_scratch_=nullptr;
    C3D_FogLut fog_lut_;
    const FogOverride* fog_lut_source_=nullptr;          // what fog_lut_ was made from, since advance
    bool fog_lut_ready_=false;
    float clock_=0;
    SurfaceFrameInfo frame_{};
    bool replay_=false;
    uint32_t shadow_used_=0,projectile_used_=0,flame_used_=0;  // built since advance, for replay
    bool bombs_shown_=false,treasures_shown_=false;            // the first eye had any to draw
};
} // namespace ds::visuals
