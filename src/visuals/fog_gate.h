#pragma once
#include "contact_shadow.h"
#include "engine/assets/scene_file.h"
#include "fog_veil_source_tables.h"
namespace ds::visuals {
// Per active map, not a sum of every map's gates. Current maps use at most two;
// four records also bound validation/state scratch without reserving GPU storage.
constexpr unsigned kMaxFogGates=4;
struct FogProfile { uint32_t id,family; fog_source::Veil veil; };
static_assert(sizeof(FogProfile)==28,"FGX2 profile record");
// Stable source key and placement/overrides; gameplay owns enabled state.
struct FogGateSource {
    uint32_t entity,fxr;
    float position[3],yaw;
    float sheet_y,width,height,life,interval,shade;
    float alpha_time[4],alpha_value[4];
    float smoke_y,smoke_size[3],smoke_scale,smoke_life,smoke_interval,smoke_growth[2];
    float smoke_speed[3],smoke_rotation[3],smoke_spin[3],smoke_shade,smoke_alpha_time;
    uint32_t profile;
};
static_assert(sizeof(FogGateSource)==164,"FGX2 instance record");
struct FogGateData {
    unsigned count=0,profile_count=0;
    FogProfile profiles[kMaxFogGates]{};
    FogGateSource gates[kMaxFogGates]{};
    const FogProfile* profile(uint32_t id)const {
        for(unsigned i=0;i<profile_count;++i)if(profiles[i].id==id)return &profiles[i];
        return nullptr;
    }
};
struct FogGateState { uint32_t entity=0; bool enabled=false; };
struct FogGateFrame {
    unsigned count=0;
    FogGateState instances[kMaxFogGates]{};
};
constexpr unsigned kFogGateQuads=66;
// FGX2 only. Legacy FGX1 must be regenerated; never reinterpret its wire layout.
LoadError loadFogGates(const char* path,FogGateData* out);
// Fixed source interval/lifetime; deterministic random distribution is port policy.
unsigned fogGateVertices(const FogGateSource&,float age,bool smoke,Vec3 right,Vec3 up,SurfaceVertex*,unsigned capacity);
// One of five source action70 instances; returns its independently scrolling UVs.
unsigned fogVeilVertices(const FogGateSource&,const FogProfile&,float age,unsigned layer,SurfaceVertex*,unsigned capacity,float flow[4]);
}
