#include "engine/renderer/render_settings.h"
#include "engine/renderer/render_preset.h"
#include "ui/renderlab_view.h"
#include "ui/ui_input.h"
#include "ui/title_startup.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <limits>
#include <initializer_list>
#include <chrono>
#include <unistd.h>
using namespace ds;using namespace ds::renderlab;
static unsigned checks=0;
static bool watch_allocations=false;
static unsigned allocations=0;
extern "C" void* __real_malloc(size_t);
extern "C" void* __real_calloc(size_t,size_t);
extern "C" void* __real_realloc(void*,size_t);
extern "C" void* __wrap_malloc(size_t n){if(watch_allocations)++allocations;return __real_malloc(n);}
extern "C" void* __wrap_calloc(size_t n,size_t s){if(watch_allocations)++allocations;return __real_calloc(n,s);}
extern "C" void* __wrap_realloc(void* p,size_t n){if(watch_allocations)++allocations;return __real_realloc(p,n);}
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"RenderLab line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static const char* asset="44d6cf261e2042b68db5f58ecb44727395832df1";
static void write(const char* path,const char* s){FILE* f=std::fopen(path,"w");if(!f)std::abort();std::fputs(s,f);if(std::fclose(f))std::abort();}
int main(){
    RenderSettings projection;CHECK(projection.fovy_deg==55&&projection.znear==.15f&&projection.zfar==160&&projection.background_far==7000&&projection.fog_near==25&&projection.fog_far==80&&projection.fog);
    Values defaults;CHECK(defaults.original()&&defaults.valid());Owner owner;CHECK(owner.configure(asset));CHECK(owner.setMap("m10_01_00_00"));CHECK(owner.beginFrame());CHECK(!owner.beginFrame());
    for(unsigned p=0;p<kParams;++p){Values v;const auto& r=parameter(Param(p));CHECK(v.get(Param(p))==r.original);CHECK(v.set(Param(p),r.minimum));CHECK(v.set(Param(p),r.maximum));CHECK(!v.set(Param(p),r.maximum+1));CHECK(!v.set(Param(p),r.minimum-1));
        for(float bad:{std::numeric_limits<float>::infinity(),-std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()})CHECK(!v.set(Param(p),bad));}
    CHECK(!defaults.set(Param::Filter,.5f));CHECK(!defaults.set(Param::Count,1));
    CHECK(owner.set(Scope::Global,Param::WorldLight,1.5f));CHECK(owner.active().get(Param::WorldLight)==1);CHECK(owner.beginFrame());CHECK(owner.active().get(Param::WorldLight)==1.5f);
    CHECK(owner.set(Scope::Map,Param::WorldLight,.5f,"m10_01_00_00"));CHECK(owner.set(Scope::Map,Param::WorldLight,2,"m18_01_00_00"));CHECK(owner.beginFrame());CHECK(owner.active().get(Param::WorldLight)==.5f);
    CHECK(owner.set(Scope::Material,Param::RgbGain,.3f,"m10_01_00_00",0x123));CHECK(!owner.set(Scope::Material,Param::WorldLight,1,"m10_01_00_00",0x123));CHECK(owner.material(0x124).get(Param::RgbGain)==1);CHECK(owner.material(0x123).get(Param::RgbGain)==.3f);
    owner.setOriginal(true);CHECK(owner.beginFrame());CHECK(owner.active().original());CHECK(owner.material(0x123).original());
    owner.setOriginal(false);CHECK(owner.beginFrame());CHECK(owner.material(0x123).get(Param::RgbGain)==.3f);
    CHECK(owner.setMap("m18_01_00_00"));CHECK(owner.beginFrame());CHECK(owner.active().get(Param::WorldLight)==2);CHECK(owner.material(0x123).get(Param::RgbGain)==1);
    CHECK(!owner.setMap("../bad"));CHECK(!owner.set(Scope::Map,Param::WorldLight,1,"bad"));
    dsf::Material m{};m.tex[0]=0;m.tex[1]=m.tex[2]=dsf::kNoTexture;m.lightmap_scale=1;std::strcpy(m.name,"source.mtd");
    dsf::TextureEntry tex[2]{};std::strcpy(tex[0].file,"diffuse");std::strcpy(tex[1].file,"other");
    const auto key=materialKey("world",m,tex,2);CHECK(key&&materialKey("world",m,tex,2)==key);
    dsf::TextureEntry reordered[2]={tex[1],tex[0]};m.tex[0]=1;CHECK(materialKey("world",m,reordered,2)==key);
    CHECK(materialKey("c2250",m,reordered,2)!=key);m.cull=1;CHECK(materialKey("world",m,reordered,2)!=key);
    const auto state=materialState(m,Values());CHECK(state.gain==1&&state.cutoff==127&&state.two_sided&&!state.nearest&&state.lightmaps&&state.inherit_filter);
    for(unsigned cull=0;cull<=255;++cull){dsf::Material variant=m;variant.cull=decltype(variant.cull)(cull);
        const auto full=materialState(variant,Values()),fast=untunedMaterialState(variant);
        CHECK(full.gain==fast.gain&&full.cutoff==fast.cutoff&&full.two_sided==fast.two_sided&&full.nearest==fast.nearest&&
              full.lightmaps==fast.lightmaps&&full.inherit_filter==fast.inherit_filter);}
    for(unsigned i=0;i<=128;++i){const float x=i/128.f;CHECK(fogVisibility(x,Values())==x);for(unsigned c=0;c<3;++c)CHECK(fogColor(x,c,Values())==x);}
    Values fog;CHECK(fog.set(Param::FogAmount,0));CHECK(fogVisibility(.2f,fog)==1);CHECK(fog.set(Param::FogAmount,2));CHECK(fogVisibility(0,fog)==0);CHECK(fog.set(Param::FogRed,.5f));CHECK(fogColor(.9f,0,fog)==1);
    char dir[]="/tmp/renderlab-tests-XXXXXX";CHECK(mkdtemp(dir));char path[192];std::snprintf(path,sizeof(path),"%s/preset.ini",dir);
    CHECK(savePreset(path,owner.preset()).ok());Preset decoded;CHECK(loadPreset(path,asset,&decoded).ok());Owner restored;CHECK(restored.configure(asset));CHECK(restored.replace(decoded));CHECK(restored.setMap("m10_01_00_00"));CHECK(restored.beginFrame());CHECK(restored.material(0x123).get(Param::RgbGain)==.3f);
    CHECK(savePreset(path,owner.preset()).ok()); // real replacement, exact same values
    const auto previous=restored.preset();char corrupt[192];std::snprintf(corrupt,sizeof(corrupt),"%s/bad.ini",dir);
    for(const char* tail:{"[global]\nworld_light=nan\n","[global]\nfilter=0.5\n","[global]\nfog_amount=999\n","[global]\nworld_light=1\nworld_light=2\n","[map:../../]\nfog_amount=1\n","[material:m10_01_00_00,0000000000000123]\nworld_light=1\n","[global]\nfilter=inf\n","[global]\nworld_light=1 garbage\n"}){
        FILE* f=std::fopen(corrupt,"w");CHECK(f);std::fprintf(f,"[renderlab]\nschema=1\nrenderer=%s\nasset=%s\n%s",kRenderer,asset,tail);CHECK(std::fclose(f)==0);
        CHECK(!loadPreset(corrupt,asset,&decoded).ok());CHECK(restored.preset().global.v[0]==previous.global.v[0]);}
    write(corrupt,"[renderlab]\nschema=8\n");CHECK(loadPreset(corrupt,asset,&decoded).error==PresetError::Incompatible);
    CHECK(loadPreset(path,"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",&decoded).error==PresetError::Incompatible);
    CHECK(loadPreset("/no-such-renderlab-file",asset,&decoded).error==PresetError::Missing);
    char data[512];std::snprintf(data,sizeof(data),"[renderlab]\nschema=1\nrenderer=%s\nasset=%s\n[global]\nfuture_knob=5\nworld_light=1.25\n",kRenderer,asset);write(corrupt,data);
    auto result=loadPreset(corrupt,asset,&decoded);CHECK(result.ok()&&result.unknown==1&&decoded.global.get(Param::WorldLight)==1.25f);
    char temp[224];std::snprintf(temp,sizeof(temp),"%s.tmp",path);write(temp,"owned by another save");CHECK(!savePreset(path,owner.preset()).ok());CHECK(loadPreset(path,asset,&decoded).ok());CHECK(std::remove(temp)==0);
    // UI uses the real HID mapper: touch-held drags, release, repeat, tabs, scopes and A/B.
    View view;ds::ui::UiInputMapper input;ViewInfo info;std::strcpy(info.map,"m10_01_00_00");info.material=key;info.material_count=10;
    CHECK(restored.setMap(info.map));restored.beginFrame();
    view.update(input.map(ds::ui::hid::kTouch,ds::ui::hid::kTouch,200,85,.033f),restored,info);CHECK(restored.preset().global.get(Param::WorldLight)>1);
    view.update(input.map(0,ds::ui::hid::kTouch,308,85,.033f),restored,info);CHECK(restored.preset().global.get(Param::WorldLight)==2);
    view.update(input.map(0,0,0,0,.033f),restored,info);CHECK(!view.build(restored,info).overflowed());
    view.update(input.map(ds::ui::hid::kR,0,0,0,.033f),restored,info);CHECK(view.tab()==1);
    for(unsigned i=0;i<6;++i){ds::ui::UIInput touch;touch.touch_pressed=true;touch.touch_x=i*53+2;touch.touch_y=10;view.update(touch,restored,info);CHECK(view.tab()==i);CHECK(view.build(restored,info).count()&& !view.build(restored,info).overflowed());}
    ds::ui::UIInput compare;compare.touch_pressed=true;compare.touch_x=150;compare.touch_y=194;view.update(compare,restored,info);CHECK(restored.comparingOriginal());restored.beginFrame();CHECK(restored.active().original());
    view.update(compare,restored,info);CHECK(!restored.comparingOriginal());
    const auto paths=ds::ui::titleConfigurationPaths(0x000400000D53E100ull,true);CHECK(!std::strcmp(paths.first,"sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/renderlab/config.ini"));
    CHECK(std::strcmp(paths.first,ds::ui::titleConfigurationPaths(0x000400000D53D500ull,true).first));
    // Fixed owners stay bounded even after capacity is reached.
    Owner capped;CHECK(capped.configure(asset));for(unsigned i=0;i<Preset::kMaterials;++i)CHECK(capped.set(Scope::Material,Param::RgbGain,.5f,info.map,i+1));CHECK(!capped.set(Scope::Material,Param::RgbGain,.5f,info.map,999));CHECK(capped.preset().valid());
    const auto t=std::chrono::steady_clock::now();unsigned commands=0;
    watch_allocations=true;
    for(unsigned i=0;i<10000;++i){restored.set(Scope::Global,Param::WorldLight,(i%100)/50.f);restored.beginFrame();commands+=view.build(restored,info).count();}
    watch_allocations=false;CHECK(allocations==0);
    const double us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-t).count()/10000;
    std::printf("HOST_ONLY UI+commit %.3f us/iteration; commands=%u owner=%zu view=%zu tracked_allocations=%u\n",us,commands,sizeof(Owner),sizeof(View),allocations);
    CHECK(std::remove(path)==0);CHECK(std::remove(corrupt)==0);CHECK(rmdir(dir)==0);
    std::printf("RenderLab contracts: %u checks passed\n",checks);return 0;
}
