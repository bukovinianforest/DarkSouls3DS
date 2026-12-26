#include "map_effects.h"
#include <tex3ds.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ds::visuals {
bool MapEffects::init(const char* dir) {
    char path[512];snprintf(path,sizeof(path),"%s/effects.dfx",dir);
    const LoadError error=loadEffects(path,&data_);
    if(error!=LoadError::None) {
        if(error!=LoadError::FileNotFound)printf("map effects unavailable: data error=%u\n",unsigned(error));
        return false;
    }
    for(uint32_t i=0;i<data_.placed_count;++i)if(data_.placed[i].dummy)put(i,true);      // an object's: its script lights it
    for(uint32_t i=0;i<data_.book_count;++i) {
        char name[24];snprintf(name,sizeof(name),"effect_%lu.t3x",(unsigned long)i);
        C3D_Tex& tex=textures_[i];const auto& b=data_.books[i];
        if(!loadPicture(dir,name,&tex,&texture_bytes_)){shutdown();return false;}
        ++textures_ready_;
        if(tex.width!=b.columns*b.pixels || tex.height!=b.rows*b.pixels){shutdown();return false;}
    }
    // The flip books do without the fields: a map whose mist has no picture keeps its torches.
    mist_ready_=data_.mist_count && loadPicture(dir,"mist.t3x",&mist_picture_,&texture_bytes_);
    lights_ready_=data_.light_count && loadPicture(dir,"lights.t3x",&light_picture_,&texture_bytes_);
    if((data_.mist_count && !mist_ready_) || (data_.light_count && !lights_ready_))printf("map effects: a field has no picture\n");
    mist_start_=data_.placed_count ? kMaxShownEffects*kEffectCardVertices : 0;
    light_start_=mist_start_+(mist_ready_ ? std::min(data_.mist_count,kMaxShownMist)*kMistVertices : 0);
    vertex_count_=light_start_+(lights_ready_ ? kMaxShownLights*kLightVertices : 0);
    vertices_=vertex_count_ ? static_cast<SurfaceVertex*>(linearAlloc(vertex_count_*sizeof(SurfaceVertex))) : nullptr;
    if(!vertices_){shutdown();return false;}
    ready_=true;
    printf("map effects: kinds=%lu placed=%lu mist=%lu lights=%lu GPU=%lu\n",(unsigned long)data_.book_count,(unsigned long)data_.placed_count,
           (unsigned long)data_.mist_count,(unsigned long)data_.light_count,(unsigned long)gpuBytes());
    return true;
}
bool MapEffects::loadPicture(const char* dir,const char* name,C3D_Tex* tex,uint32_t* bytes) {
    char path[512];snprintf(path,sizeof(path),"%s/%s",dir,name);
    FILE* f=fopen(path,"rb");if(!f)return false;
    const Tex3DS_Texture t=Tex3DS_TextureImportStdio(f,tex,nullptr,false);fclose(f);
    if(!t)return false;
    Tex3DS_TextureFree(t);
    if(tex->fmt!=GPU_ETC1A4){C3D_TexDelete(tex);return false;}
    *bytes+=tex->size;
    C3D_TexSetFilter(tex,GPU_LINEAR,GPU_LINEAR);C3D_TexSetWrap(tex,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
    return true;
}
void MapEffects::shutdown() {
    if(vertices_)linearFree(vertices_);
    vertices_=nullptr;
    for(uint32_t i=0;i<textures_ready_;++i)C3D_TexDelete(&textures_[i]);
    if(mist_ready_)C3D_TexDelete(&mist_picture_);
    if(lights_ready_)C3D_TexDelete(&light_picture_);
    ready_=mist_ready_=lights_ready_=false;
    textures_ready_=texture_bytes_=vertex_count_=0;
    for(auto& word:off_)word=0;
    freeEffects(&data_);forget();
}
uint32_t MapEffects::draw(const Mat4& view,const VisParams& vis,const RenderSettings& settings,const float* visibility,const float fog_color[3],float seconds,RenderStats* stats,bool replay) {
    if(!replay) {
        forget();
        FieldView field;field.view=view;field.eye=vis.eye;field.focal=1/std::tan(settings.fovy_deg*float(M_PI)/360);
        field.znear=settings.znear;field.zfar=settings.zfar;field.visibility=visibility;field.depth_mode=settings.fog_depth;
        if(mist_ready_) {
            ShownMist banks[kMaxShownMist];const uint32_t count=pickMist(data_,vis,field,banks,&mist_screens_);
            const float most=.2126f*fog_color[0]+.7152f*fog_color[1]+.0722f*fog_color[2];
            mist_.first=mist_start_;
            for(uint32_t i=0;i<count;++i)if(banks[i].seen>0) {
                mistCard(data_.mist[banks[i].card],banks[i].card,seconds,vis.eye,banks[i].seen,most,vertices_+mist_.first+mist_.count);
                mist_.count+=kMistVertices;
            }
        }
        if(lights_ready_) {
            lights_.first=light_start_;
            for(uint32_t i=0,looked=0;i<data_.light_count;++i)
                lights_.count+=fieldLights(data_.lights[i],i,seconds,vis,field,kMaxShownLights*kLightVertices-lights_.count,&looked,vertices_+light_start_+lights_.count);
        }
        ShownEffect shown[kMaxShownEffects];
        const uint32_t count=pickEffects(data_,off_,vis,shown);
        const Vec3 right(view.m[0][0],0,view.m[0][2]);
        float seen[kMaxShownEffects];EffectFill fill;
        const float focal=.5f/std::tan(settings.fovy_deg*float(M_PI)/360);
        for(uint32_t i=count;i-->0;) {                                                   // the nearest first
            const auto& p=data_.placed[shown[i].placed];const auto& b=data_.books[p.book];
            const float deep=-(view.m[2][0]*p.position[0]+view.m[2][1]*p.position[1]+view.m[2][2]*p.position[2]+view.m[2][3]);
            const float clear=visibility ? fogVisibilityAt(visibility,deep,settings.znear,settings.zfar,settings.fog_depth) : 1.f;
            seen[i]=clear*effectNear(b,p,vis.eye);
            if(seen[i]<.02f)continue;
            if(b.width<=kWideEffect)seen[i]*=fill.take(b,deep,focal,400.f/240.f);
            else {Vec3 corner[4];effectCorners(b,p,vis.eye,right,corner);seen[i]*=fill.take(screenShare(corner,field));}
        }
        uint32_t used=0;
        for(uint32_t book=0;book<data_.book_count;++book) {
            Batch& b=batches_[book];b.first=used;
            for(uint32_t i=0;i<count;++i) {
                const auto& p=data_.placed[shown[i].placed];if(p.book!=book || seen[i]<.02f)continue;
                effectCard(data_.books[book],p,shown[i].placed,seconds,vis.eye,right,seen[i],vertices_+used);
                used+=kEffectCardVertices;
            }
            b.count=used-b.first;
        }
        if(used)GSPGPU_FlushDataCache(vertices_,used*sizeof(SurfaceVertex));
        for(const Batch* b:{&mist_,&lights_})if(b->count)GSPGPU_FlushDataCache(vertices_+b->first,b->count*sizeof(SurfaceVertex));
    }
    uint32_t drawn=0;bool set=false;
    drawBatch(mist_,&mist_picture_,&set,stats);                                          // the others shine through it
    for(uint32_t book=0;book<data_.book_count;++book) {
        drawBatch(batches_[book],&textures_[book],&set,stats);
        drawn+=batches_[book].count/kEffectCardVertices;
    }
    drawBatch(lights_,&light_picture_,&set,stats);
    return drawn;
}
void MapEffects::bindCards(const SurfaceVertex* vertices,RenderStats* stats) {
    // The pictures hold colour already multiplied by its cover: what only adds light has no cover.
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ONE_MINUS_SRC_ALPHA,GPU_ZERO,GPU_ONE);
    auto* env=C3D_GetTexEnv(0);C3D_TexEnvSrc(env,C3D_Both,GPU_TEXTURE0,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);
    C3D_TexEnvFunc(env,C3D_Both,GPU_MODULATE);
    auto* buf=C3D_GetBufInfo();BufInfo_Init(buf);BufInfo_Add(buf,vertices,sizeof(SurfaceVertex),3,0x210);
    if(stats)++stats->buffer_setups;
}
void MapEffects::drawBatch(const Batch& b,C3D_Tex* picture,bool* set,RenderStats* stats) {
    if(!b.count)return;
    if(!*set){bindCards(vertices_,stats);*set=true;}
    C3D_TexBind(0,picture);C3D_DrawArrays(GPU_TRIANGLES,b.first,b.count);
    if(stats){++stats->draw_calls;++stats->texture_binds;stats->vertices+=b.count;stats->triangles+=b.count/3;}
}
} // namespace ds::visuals
