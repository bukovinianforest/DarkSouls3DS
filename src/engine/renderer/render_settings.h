#pragma once
#include <cstdint>
#include "fog_curve.h"
#include "engine/assets/dsm_format.h"

namespace ds {
// Projection/streaming contract retained from Renderer, with identical defaults.
struct RenderSettings {
    float fovy_deg=55, znear=.15f, zfar=160, background_far=7000;
    float fog_near=25, fog_far=80;
    bool fog=true;
    FogDepthMode fog_depth=FogDepthMode::Perspective;
    bool distance_fog=false; // optional Full distance profile; defaults preserve accepted presentation
    bool fog_wall=false; // with distance_fog: opaque at fog_far (fogWallCurve), cleared to the world fog colour
    float fog_wall_clear=0; // > 0: the wall's ramp starts here (source cinematics, Renderer::setViewRange)
    float stereo_eye=0; // signed camera-space eye offset; presentation only, metres
};
namespace renderlab {
constexpr const char* kRenderer="standard-full-pica-r1";
constexpr unsigned kSchema=1;
enum class Param : uint8_t {
    WorldLight, CharacterLight, KeyLight, FogAmount, FogRed, FogGreen, FogBlue,
    RgbGain, AlphaCutoff, TwoSided, Filter, Lightmaps, Count
};
constexpr unsigned kParams=unsigned(Param::Count);
struct Parameter {const char* key; const char* label; float minimum,maximum,step,original; bool material;};
const Parameter& parameter(Param p);
bool finite(float f);
bool validMap(const char* s);
bool validAsset(const char* s);
struct Values {
    float v[kParams]={1,1,1,1,0,0,0,1,-1,-1,-1,1};
    float get(Param p)const{return v[unsigned(p)];}
    bool set(Param p,float value);
    bool valid()const;
    bool original()const;
};
struct Override {
    char map[16]{};
    uint64_t material=0; // zero: map; nonzero: source-derived material binding key
    uint16_t mask=0;
    Values values;
};
struct Preset {
    static constexpr unsigned kMaps=8,kMaterials=64;
    char asset[41]{};
    Values global;
    Override maps[kMaps],materials[kMaterials];
    unsigned map_count=0,material_count=0;
    bool valid()const;
};
enum class Scope : uint8_t { Global, Map, Material };
// One authoritative CPU owner shared by Full and RenderLab. Mutations stage changes;
// beginFrame() is called only after the renderer has waited for the prior GPU frame.
class Owner {
public:
    bool configure(const char* asset);
    bool replace(const Preset& preset);
    bool set(Scope scope,Param param,float value,const char* map=nullptr,uint64_t material=0);
    void reset(Scope scope,const char* map=nullptr,uint64_t material=0);
    void setOriginal(bool original);
    bool comparingOriginal()const{return original_;}
    bool setMap(const char* map);
    bool beginFrame();
    const Values& active()const{return active_;}
    Values resolve(const char* map,uint64_t material=0,bool original=false)const;
    Values material(uint64_t id)const{return resolve(map_,id,original_);}
    const Preset& preset()const{return preset_;}
    const char* map()const{return map_;}
    uint32_t revision()const{return revision_;}
private:
    Preset preset_;
    char map_[16]{};
    Values active_;
    bool original_=false,dirty_=true;
    uint32_t revision_=0;
};
// Content key, qualified by source resource model ("world" or CharInfo.model).
// Texture source stems, not texture table positions, are hashed. Exact asset identity
// is required by presets; this is deliberately not a claim about original DSR param IDs.
uint64_t materialKey(const char* model,const dsf::Material& material,
                     const dsf::TextureEntry* textures,uint32_t texture_count);
float fogVisibility(float visibility,const Values& values);
float fogColor(float source,unsigned channel,const Values& values);
struct MaterialState {float gain=1; int cutoff=127; bool two_sided=false,nearest=false,lightmaps=true,inherit_filter=true;};
MaterialState materialState(const dsf::Material& source,const Values& values,bool source_nearest=false);
// materialState(source, Values()) for the per-draw path when no preset is bound.
inline MaterialState untunedMaterialState(const dsf::Material& source){MaterialState r;r.two_sided=source.cull!=0;return r;}
} // namespace renderlab
} // namespace ds
