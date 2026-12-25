#include "fog_gate_visuals.h"
#include "engine/core/finite.h"
#include <tex3ds.h>
namespace ds::visuals {
bool FogGateVisuals::init(const char* dir) {
    shutdown();
    char path[256];snprintf(path,sizeof(path),"%s/fog_gates.fgx",dir);
    const auto e=loadFogGates(path,&data_);if(e!=LoadError::None){printf("fog gates unavailable: %s\n",loadErrorString(e));return false;}
    loaded_=true;if(!data_.count)return true;
    vertices_=static_cast<SurfaceVertex*>(linearAlloc(data_.count*kFogGateQuads*6*sizeof(SurfaceVertex)));
    if(!vertices_){shutdown();return false;}
    for(unsigned i=0;i<2;++i) {
        snprintf(path,sizeof(path),"%s/fog_%u.t3x",dir,i?fog_source::kSmokeTexture:fog_source::kVeilTexture);FILE* f=fopen(path,"rb");
        if(!f){shutdown();return false;}
        auto t=Tex3DS_TextureImportStdio(f,&textures_[i],nullptr,false);fclose(f);
        if(!t){shutdown();return false;}Tex3DS_TextureFree(t);++textures_ready_;
        const unsigned size=i?256:128;auto& tex=textures_[i];
        if(tex.width!=size||tex.height!=size||tex.fmt!=GPU_ETC1A4||tex.maxLevel!=0||tex.size!=size*size){shutdown();return false;}
        C3D_TexSetFilter(&tex,GPU_LINEAR,GPU_LINEAR);C3D_TexSetWrap(&tex,i?GPU_CLAMP_TO_EDGE:GPU_REPEAT,i?GPU_CLAMP_TO_EDGE:GPU_REPEAT);
    }
    printf("source fog gates: count=%u profiles=%u GPU_bytes=%lu\n",data_.count,data_.profile_count,(unsigned long)gpuBytes());return true;
}
void FogGateVisuals::shutdown(){if(vertices_)linearFree(vertices_);vertices_=nullptr;
    for(unsigned i=0;i<textures_ready_;++i)C3D_TexDelete(&textures_[i]);textures_ready_=0;data_={};loaded_=false;
    for(unsigned i=0;i<kMaxFogGates;++i){age_[i]=0;visible_[i]=false;}forget();}
void FogGateVisuals::advance(float dt){if(isFinite(dt)&&dt>0 && dt<=60)for(unsigned i=0;i<data_.count;++i)if(visible_[i])age_[i]+=dt;}
void FogGateVisuals::build(const FogGateFrame& frame,const Mat4& view,float zfar) {
    bool valid=frame.count<=kMaxFogGates;
    for(unsigned i=0;valid && i<frame.count;++i) {
        if(!frame.instances[i].entity)valid=false;
        for(unsigned j=0;j<i;++j)if(frame.instances[j].entity==frame.instances[i].entity)valid=false;
    }
    for(unsigned i=0;i<data_.count;++i) {
        bool enabled=false;
        for(unsigned j=0;valid && j<frame.count;++j)
            if(frame.instances[j].entity==data_.gates[i].entity)enabled=frame.instances[j].enabled;
        if(!enabled || !visible_[i])age_[i]=0;
        visible_[i]=enabled;
    }
    // A map holds up to six walls and each has 60 puffs of smoke: only those the camera can see are built. The clock
    // of the others runs on.
    bool built[kMaxFogGates];
    for(unsigned i=0;i<data_.count;++i)built[i]=visible_[i] && fogGateInView(data_.gates[i],view,zfar);
    const unsigned cap=data_.count*kFogGateQuads*6;
    const Vec3 right(view.m[0][0],view.m[0][1],view.m[0][2]),up(view.m[1][0],view.m[1][1],view.m[1][2]);
    unsigned used=0;
    for(unsigned i=0;i<data_.count;++i)if(built[i])used+=fogGateVertices(data_.gates[i],age_[i],false,right,{0,1,0},vertices_+used,cap-used);
    backing_=used;veil_count_=0;
    for(unsigned i=0;i<data_.count;++i)if(built[i])for(unsigned layer=0;layer<5;++layer){
        auto& draw=veils_[veil_count_];draw.first=used;
        const unsigned n=fogVeilVertices(data_.gates[i],*data_.profile(data_.gates[i].profile),age_[i],layer,vertices_+used,cap-used,draw.flow);
        if(n){used+=n;++veil_count_;}
    }
    smoke_=used;
    for(unsigned i=0;i<data_.count;++i)if(built[i])used+=fogGateVertices(data_.gates[i],age_[i],true,right,up,vertices_+used,cap-used);
    used_=used;
    if(used)GSPGPU_FlushDataCache(vertices_,used*sizeof(SurfaceVertex));
}
void FogGateVisuals::draw(const FogGateFrame& frame,const Mat4& view,float zfar,uint32_t fog_color,RenderStats* stats,int flow,int uv_scale,bool replay) {
    if(!ready() || !data_.count)return;
    if(!replay)build(frame,view,zfar);
    const unsigned used=used_,backing=backing_,smoke=smoke_,veil_count=veil_count_;const VeilDraw* veils=veils_;
    if(!used)return;
    auto* buf=C3D_GetBufInfo();BufInfo_Init(buf);BufInfo_Add(buf,vertices_,sizeof(SurfaceVertex),3,0x210);
    auto draw=[&](unsigned first,unsigned count){if(!count)return;C3D_DrawArrays(GPU_TRIANGLES,first,count);
        if(stats){++stats->draw_calls;stats->vertices+=count;stats->triangles+=count/3;}};
    auto* env=C3D_GetTexEnv(0);
    // Original917 is uniform RGBA255. Keep its source-over occluding role.
    C3D_TexEnvSrc(env,C3D_Both,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);C3D_TexEnvFunc(env,C3D_Both,GPU_REPLACE);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,GPU_ONE_MINUS_SRC_ALPHA,GPU_ZERO,GPU_ONE);
    // The backing and the smoke cover the scene, so far away they turn into its fog; black fog would leave a black
    // sheet there. The veils only add light and fade out instead.
    C3D_FogColor(fog_color);
    draw(0,backing);
    C3D_FogColor(0);
    // Action70 mode4 -> class2 -> SRC_ALPHA/ONE. Two independent samples of
    // source20032, multiplied with the source colour/alpha in the local TEV.
    // Original HDR/gamma, lighting and soft-depth are outside this finite path.
    C3D_TexBind(0,&textures_[0]);C3D_TexBind(1,&textures_[0]);
    // Draw consumed the dirty bit: reacquire before changing the uploaded TEV.
    env=C3D_GetTexEnv(0);
    C3D_TexEnvSrc(env,C3D_Both,GPU_TEXTURE0,GPU_TEXTURE1,GPU_PRIMARY_COLOR);C3D_TexEnvFunc(env,C3D_Both,GPU_MODULATE);
    auto* color=C3D_GetTexEnv(1);C3D_TexEnvSrc(color,C3D_Both,GPU_PREVIOUS,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);C3D_TexEnvFunc(color,C3D_Both,GPU_MODULATE);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,uv_scale,1,0,0,0);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,GPU_ONE,GPU_ZERO,GPU_ONE);
    for(unsigned i=0;i<veil_count;++i){const auto& v=veils[i];C3D_FVUnifSet(GPU_VERTEX_SHADER,flow,v.flow[0],v.flow[1],v.flow[2],v.flow[3]);draw(v.first,6);}
    // Leave no scrolling or two-texture modulation on smoke or later passes.
    C3D_FVUnifSet(GPU_VERTEX_SHADER,flow,0,0,0,0);C3D_FVUnifSet(GPU_VERTEX_SHADER,uv_scale,.79f,0,0,0);
    C3D_TexEnvInit(C3D_GetTexEnv(1));
    env=C3D_GetTexEnv(0);
    C3D_TexEnvSrc(env,C3D_Both,GPU_TEXTURE0,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);C3D_TexEnvFunc(env,C3D_Both,GPU_MODULATE);
    C3D_TexBind(0,&textures_[1]);C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,GPU_ONE_MINUS_SRC_ALPHA,GPU_ZERO,GPU_ONE);
    C3D_FogColor(fog_color);
    draw(smoke,used-smoke);
    if(stats){++stats->buffer_setups;stats->texture_binds+=3;}
}
}
