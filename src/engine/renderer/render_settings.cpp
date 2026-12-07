#include "render_settings.h"
#include "../core/finite.h"
#include <cstring>
#include <cstdio>
namespace ds::renderlab {
static constexpr Parameter parameters[]={
    {"world_light","World light",0,2,.02f,1,false},
    {"character_light","Character light",0,2,.02f,1,false},
    {"key_light","Key light",0,2,.02f,1,false},
    {"fog_amount","Fog amount",0,2,.02f,1,false},
    {"fog_red","Fog red bias",-.5f,.5f,.01f,0,false},
    {"fog_green","Fog green bias",-.5f,.5f,.01f,0,false},
    {"fog_blue","Fog blue bias",-.5f,.5f,.01f,0,false},
    {"rgb_gain","RGB gain",0,2,.02f,1,true},
    {"alpha_cutoff","Cutoff (-1 source)",-1,255,1,-1,true},
    {"two_sided","Cull (-1 source)",-1,1,1,-1,true},
    {"filter","Filter (-1 source)",-1,1,1,-1,true},
    {"lightmaps","Lightmaps",0,1,1,1,false},
};
static_assert(sizeof(parameters)/sizeof(parameters[0])==kParams,"parameter table");
const Parameter& parameter(Param p){return parameters[unsigned(p)<kParams?unsigned(p):0];}
bool finite(float f){return isFinite(f);}
bool validMap(const char* s){
    if(!s || std::strlen(s)!=12 || s[0]!='m')return false;
    for(unsigned i=1;i<12;++i)if(i==3||i==6||i==9){if(s[i]!='_')return false;}
                              else if(s[i]<'0'||s[i]>'9')return false;
    return true;
}
bool validAsset(const char* s){
    if(!s||std::strlen(s)!=40)return false;
    for(unsigned i=0;i<40;++i)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;
    return true;
}
bool Values::set(Param p,float f){
    if(unsigned(p)>=kParams||!finite(f))return false;
    const auto& r=parameter(p);
    if(f<r.minimum||f>r.maximum)return false;
    if((p==Param::AlphaCutoff||p==Param::TwoSided||p==Param::Filter||p==Param::Lightmaps) && f!=float(int(f)))return false;
    v[unsigned(p)]=f;return true;
}
bool Values::valid()const{Values copy;for(unsigned i=0;i<kParams;++i)if(!copy.set(Param(i),v[i]))return false;return true;}
bool Values::original()const{for(unsigned i=0;i<kParams;++i)if(v[i]!=parameters[i].original)return false;return true;}
bool Preset::valid()const{
    if(!validAsset(asset)||!global.valid()||map_count>kMaps||material_count>kMaterials)return false;
    for(unsigned group=0;group<2;++group){
        const auto* list=group?materials:maps;const unsigned count=group?material_count:map_count;
        for(unsigned i=0;i<count;++i){
            const auto& a=list[i];
            if(!validMap(a.map)||!a.values.valid()||!a.mask||(a.mask>>kParams)||bool(a.material)!=bool(group))return false;
            for(unsigned p=0;p<kParams;++p)if(group&&(a.mask&(1u<<p))&&!parameters[p].material)return false;
            for(unsigned j=0;j<i;++j)if(!std::strcmp(a.map,list[j].map)&&a.material==list[j].material)return false;
        }
    }
    return true;
}
bool Owner::configure(const char* asset){if(!validAsset(asset))return false;preset_=Preset();std::memcpy(preset_.asset,asset,41);dirty_=true;original_=false;return true;}
bool Owner::replace(const Preset& p){if(!p.valid()||std::strcmp(p.asset,preset_.asset))return false;preset_=p;dirty_=true;return true;}
static void apply(Values& v,const Override& o){for(unsigned p=0;p<kParams;++p)if(o.mask&(1u<<p))v.v[p]=o.values.v[p];}
Values Owner::resolve(const char* map,uint64_t material,bool original)const{
    if(original)return Values();
    Values v=preset_.global;
    for(unsigned i=0;i<preset_.map_count;++i)if(map&&!std::strcmp(map,preset_.maps[i].map))apply(v,preset_.maps[i]);
    if(material)for(unsigned i=0;i<preset_.material_count;++i)if(preset_.materials[i].material==material&&map&&!std::strcmp(map,preset_.materials[i].map))apply(v,preset_.materials[i]);
    return v;
}
bool Owner::set(Scope scope,Param p,float value,const char* map,uint64_t id){
    Values test;if(!validAsset(preset_.asset)||!test.set(p,value)||unsigned(scope)>2)return false;
    if(scope==Scope::Global){if(preset_.global.v[unsigned(p)]!=value){preset_.global.v[unsigned(p)]=value;dirty_=true;}return true;}
    if(!validMap(map)||(scope==Scope::Material&&(!id||!parameter(p).material)))return false;
    if(scope==Scope::Map)id=0;
    auto* list=scope==Scope::Map?preset_.maps:preset_.materials;
    auto& count=scope==Scope::Map?preset_.map_count:preset_.material_count;
    unsigned at=0;while(at<count&&(std::strcmp(list[at].map,map)||list[at].material!=id))++at;
    if(at==count){if(count==(scope==Scope::Map?Preset::kMaps:Preset::kMaterials))return false;
        auto& o=list[count++];o=Override();std::snprintf(o.map,sizeof(o.map),"%s",map);o.material=id;}
    auto& o=list[at];if(!(o.mask&(1u<<unsigned(p)))||o.values.v[unsigned(p)]!=value){o.values.v[unsigned(p)]=value;o.mask|=1u<<unsigned(p);dirty_=true;}return true;
}
void Owner::reset(Scope s,const char* map,uint64_t id){
    if(unsigned(s)>unsigned(Scope::Material))return;
    if(s==Scope::Global){char asset[41];std::memcpy(asset,preset_.asset,41);preset_=Preset();std::memcpy(preset_.asset,asset,41);}
    else{
        auto* list=s==Scope::Map?preset_.maps:preset_.materials;auto& count=s==Scope::Map?preset_.map_count:preset_.material_count;
        if(s==Scope::Map)id=0;
        for(unsigned i=0;i<count;)if(map&&!std::strcmp(list[i].map,map)&&list[i].material==id){for(unsigned j=i+1;j<count;++j)list[j-1]=list[j];list[--count]=Override();}else ++i;
    }
    dirty_=true;
}
void Owner::setOriginal(bool on){if(original_!=on){original_=on;dirty_=true;}}
bool Owner::setMap(const char* map){if(!validMap(map))return false;if(std::strcmp(map,map_)){std::snprintf(map_,sizeof(map_),"%s",map);dirty_=true;}return true;}
bool Owner::beginFrame(){if(!dirty_)return false;active_=resolve(map_,0,original_);dirty_=false;++revision_;return true;}
uint64_t materialKey(const char* model,const dsf::Material& m,const dsf::TextureEntry* textures,uint32_t n){
    uint64_t h=14695981039346656037ull;
    auto bytes=[&](const void* p,unsigned length){const auto* b=static_cast<const uint8_t*>(p);for(unsigned i=0;i<length;++i)h=(h^b[i])*1099511628211ull;};
    auto text=[&](const char* p,unsigned max){unsigned length=0;while(length<max&&p[length])++length;bytes(p,length);const uint8_t zero=0;bytes(&zero,1);};
    text(model?model:"world",32);text(m.name,sizeof(m.name));
    bytes(&m.type,4); // type, blend, cull, pass are byte fields, no padding
    const uint8_t mask[2]={uint8_t(m.reserved),uint8_t(m.reserved>>8)};bytes(mask,2);
    for(unsigned i=0;i<3;++i){if(textures&&m.tex[i]<n)text(textures[m.tex[i]].file,32);else text("<none>",6);}
    return h?h:1;
}
float fogVisibility(float v,const Values& t){if(t.get(Param::FogAmount)==1)return v;const float r=1-(1-v)*t.get(Param::FogAmount);return r<0?0:r>1?1:r;}
float fogColor(float v,unsigned c,const Values& t){if(c>=3)return v;const float bias=t.v[unsigned(Param::FogRed)+c];if(bias==0)return v;const float r=v+bias;return r<0?0:r>1?1:r;}
MaterialState materialState(const dsf::Material& m,const Values& v,bool source_nearest){
    MaterialState r;r.gain=v.get(Param::RgbGain);r.cutoff=v.get(Param::AlphaCutoff)<0?127:int(v.get(Param::AlphaCutoff));
    r.two_sided=v.get(Param::TwoSided)<0?m.cull!=0:v.get(Param::TwoSided)!=0;
    r.inherit_filter=v.get(Param::Filter)<0;
    r.nearest=r.inherit_filter?source_nearest:v.get(Param::Filter)!=0;r.lightmaps=v.get(Param::Lightmaps)!=0;return r;
}
} // namespace ds::renderlab
