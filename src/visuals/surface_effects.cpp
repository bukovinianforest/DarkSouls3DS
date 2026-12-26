#include "engine/renderer/world_projection_3ds.h"
#include "surface_effects.h"
#include "bonfire_quad.h"
#include "projectile_proxy.h"
#include "surface_shader_shbin.h"
#include <tex3ds.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>

namespace ds::visuals {
namespace {
constexpr float kWaterRelight=0.02f;             // eye movement, as a share of the distance to the water
constexpr uint32_t kShadowVertices=SurfaceEffects::kMaxShadows*kContactShadowVertices;
float clamp(float v,float lo,float hi){return std::fmax(lo,std::fmin(hi,v));}
Vec3 unit(Vec3 v){const float l=length(v);return l>0.0001f ? v*(1/l) : Vec3(0,1,0);}
uint8_t byte(float v){return uint8_t(clamp(v*255,0,255));}
u32 color(float r,float g,float b,float a=1){return u32(byte(r))|(u32(byte(g))<<8)|(u32(byte(b))<<16)|(u32(byte(a))<<24);}
bool visible(const WaterPatch& p,const VisParams& v) {
    if(v.use_draw_groups) {
        bool any=false,allzero=true;
        for(int i=0;i<4;++i){any|=(p.groups[i]&v.draw_groups[i])!=0;allzero&=p.groups[i]==0;}
        if(!any && !allzero)return false;
    }
    return distanceToAabbSq(v.eye,p.min,p.max)<v.draw_distance*v.draw_distance && v.frustum.intersectsAabb(p.min,p.max);
}
}

bool SurfaceEffects::init(const char* dir,bool water,bool required_bombs,bool required_gates) {
    dvlb_=DVLB_ParseFile((u32*)surface_shader_shbin,surface_shader_shbin_size);
    if(!dvlb_)return false;
    shaderProgramInit(&program_);shaderProgramSetVsh(&program_,&dvlb_->DVLE[0]);
    mvp_=shaderInstanceGetUniformLocation(program_.vertexShader,"mvp");
    flow_=shaderInstanceGetUniformLocation(program_.vertexShader,"flow");
    uv_scale_=shaderInstanceGetUniformLocation(program_.vertexShader,"uvScale");
    shadows_=static_cast<SurfaceVertex*>(linearAlloc(sizeof(SurfaceVertex)*kShadowVertices));
    projectiles_=static_cast<SurfaceVertex*>(linearAlloc(sizeof(SurfaceVertex)*kProjectileVertexBudget));
    shadow_scratch_=new(std::nothrow) ContactShadowScratch;
    if(mvp_<0 || flow_<0 || uv_scale_<0 || !shadows_ || !projectiles_ || !shadow_scratch_){shutdown();return false;}
    char path[512];snprintf(path,sizeof(path),"%s/bonfire_flame.t3x",dir);
    if(FILE* f=fopen(path,"rb")) {
        Tex3DS_Texture t=Tex3DS_TextureImportStdio(f,&flame_,nullptr,false);fclose(f);
        if(t) {
            Tex3DS_TextureFree(t);flame_ready_=true;
            if(flame_.width==256 && flame_.height==256 && flame_.fmt==GPU_ETC1A4) {
                flames_=static_cast<SurfaceVertex*>(linearAlloc(sizeof(SurfaceVertex)*dsl::kMaxFlames*6));
                C3D_TexSetFilter(&flame_,GPU_LINEAR,GPU_LINEAR);C3D_TexSetWrap(&flame_,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
            }
            if(!flames_){C3D_TexDelete(&flame_);flame_ready_=false;}
        }
    }
    const bool bombs_ready=bombs_.init(dir);
    if((required_bombs && !bombs_ready) || (required_gates && !gates_.init(dir))){shutdown();return false;}
    if(!treasures_.init(dir))printf("treasure core unavailable: compatibility markers retained\n");
    effects_.init(dir);                                  // a map without placed effects has none
    strikes_.init(dir);
    if(!water)return true;
    snprintf(path,sizeof(path),"%s/water.dsw",dir);water_error_=loadWater(path,&water_);
    if(water_error_!=LoadError::None)return true; // contact shadows work without optional water assets
    water_gpu_=static_cast<SurfaceVertex*>(linearAlloc(sizeof(SurfaceVertex)*water_.header->vertices));
    indices_=static_cast<uint16_t*>(linearAlloc(2*water_.header->indices));
    if(!water_gpu_ || !indices_){water_error_=LoadError::OutOfMemory;return true;}
    memcpy(indices_,water_.indices,2*water_.header->indices);
    GSPGPU_FlushDataCache(indices_,2*water_.header->indices);
    for(uint32_t i=0;i<water_.header->patches;++i) {     // which vertices a patch uses
        const auto& p=water_.patches[i];
        uint32_t first=0xffff,last=0;
        for(uint32_t n=0;n<p.index_count;++n){const uint32_t v=water_.indices[p.first_index+n];first=std::min(first,v);last=std::max(last,v);}
        water_ranges_[i]={first,last-first+1,false,{}};
    }
    snprintf(path,sizeof(path),"%s/water_normal.t3x",dir);FILE* f=fopen(path,"rb");
    if(!f){water_error_=LoadError::FileNotFound;return true;}
    Tex3DS_Texture t=Tex3DS_TextureImportStdio(f,&normal_,nullptr,false);fclose(f);
    if(!t){water_error_=LoadError::ReadFailed;return true;}
    Tex3DS_TextureFree(t);normal_ready_=true;
    if(normal_.width!=128 || normal_.height!=128){C3D_TexDelete(&normal_);normal_ready_=false;water_error_=LoadError::BadReference;return true;}
    C3D_TexSetFilter(&normal_,GPU_LINEAR,GPU_LINEAR);C3D_TexSetWrap(&normal_,GPU_REPEAT,GPU_REPEAT);
    return true;
}

void SurfaceEffects::shutdown() {
    effects_.shutdown();strikes_.shutdown();
    treasures_.shutdown();
    gates_.shutdown();
    bombs_.shutdown();
    if(projectiles_)linearFree(projectiles_);
    projectiles_=nullptr;
    if(flame_ready_)C3D_TexDelete(&flame_);
    flame_ready_=false;
    if(flames_)linearFree(flames_);
    flames_=nullptr;
    if(normal_ready_)C3D_TexDelete(&normal_);
    normal_ready_=false;
    if(water_gpu_)linearFree(water_gpu_);
    if(indices_)linearFree(indices_);
    if(shadows_)linearFree(shadows_);
    delete shadow_scratch_;shadow_scratch_=nullptr;
    water_gpu_=nullptr;indices_=nullptr;shadows_=nullptr;freeWater(&water_);
    if(dvlb_){shaderProgramFree(&program_);DVLB_Free(dvlb_);dvlb_=nullptr;}
    replay_=false;shadow_used_=projectile_used_=flame_used_=0;
}
uint32_t SurfaceEffects::gpuBytes() const {
    return effects_.gpuBytes()+strikes_.gpuBytes()+treasures_.gpuBytes()+gates_.gpuBytes()+bombs_.gpuBytes()+(shadows_ ? kShadowVertices*sizeof(SurfaceVertex) : 0)+
           (projectiles_ ? kProjectileVertexBudget*sizeof(SurfaceVertex) : 0)+
           (water_gpu_ ? water_.header->vertices*sizeof(SurfaceVertex) : 0)+
           (indices_ ? water_.header->indices*2 : 0)+(normal_ready_ ? 128*128/2 : 0)+
           (flame_ready_ ? 256*256 : 0)+(flames_ ? sizeof(SurfaceVertex)*dsl::kMaxFlames*6 : 0);
}
void SurfaceEffects::advance(float dt) {
    frame_=SurfaceFrameInfo();
    shadow_used_=projectile_used_=flame_used_=0;bombs_.forget();gates_.forget();treasures_.forget();effects_.forget();strikes_.forget();
    bombs_shown_=treasures_shown_=false;fog_lut_ready_=false;
    gates_.advance(dt);
    if(std::isfinite(dt) && dt>=0)clock_=std::fmod(clock_+dt,1000.0f);
}

void SurfaceEffects::drawGates(const FogGateFrame& frame,const Mat4& view,const RenderSettings& settings,
                              const FogOverride* fog,const float fog_color[3],C3D_Tex* dummy,RenderStats* stats) {
    if(!ready()||!gates_.ready())return;
    setup(view,settings,fog,fog_color,dummy);
    const float* c=fog ? fog->color : fog_color;
    gates_.draw(frame,view,fogEnd(settings),color(c[0],c[1],c[2])&0xFFFFFF,stats,flow_,uv_scale_,replay_);
}
void SurfaceEffects::drawTreasures(const TreasureFrame& frame,const Mat4& view,const RenderSettings& settings,
                                  const FogOverride* fog,const float fog_color[3],C3D_Tex* dummy,RenderStats* stats,const CoatingFrame& coating) {
    if(!ready() || !treasures_.ready())return;
    if(!replay_)treasures_shown_=frame.count || frame.sign_count || coating.count;
    if(!treasures_shown_)return;
    setup(view,settings,fog,fog_color,dummy);
    C3D_FogColor(0);treasures_.draw(frame,clock_,view,stats,coating,replay_);
}
// What the fog leaves per LUT position: the override's own table, or the renderer's curve written into `out`.
const float* SurfaceEffects::fogTable(const RenderSettings& settings,const FogOverride* fog,const float fog_color[3],float out[kFogLutEntries]) {
    if(fog)return fog->visibility;
    auto curve=engineFogCurve(settings.fog_near,settings.fog_far,fog_color);
    if(settings.distance_fog)curve=distanceFogCurve(curve);
    if(settings.fog_wall)curve=fogWallCurve(curve,settings.fog_far,settings.fog_wall_clear);
    fogVisibilityLut(curve,settings.znear,settings.zfar,out,settings.fog_depth);
    return out;
}
void SurfaceEffects::setup(const Mat4& view,const RenderSettings& settings,const FogOverride* fog,
                            const float fog_color[3],C3D_Tex* dummy) {
    C3D_BindProgram(&program_);C3D_Mtx projection,v,mvp;
    worldProjection(&projection,settings,settings.znear,settings.zfar);
    for(int i=0;i<4;++i){v.r[i].x=view.m[i][0];v.r[i].y=view.m[i][1];v.r[i].z=view.m[i][2];v.r[i].w=view.m[i][3];}
    Mtx_Multiply(&mvp,&projection,&v);C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,mvp_,&mvp);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,flow_,0,0,0,0);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,uv_scale_,.79f,0,0,0);
    auto* attr=C3D_GetAttrInfo();AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr,0,GPU_FLOAT,3);AttrInfo_AddLoader(attr,1,GPU_UNSIGNED_BYTE,4);AttrInfo_AddLoader(attr,2,GPU_FLOAT,2);
    C3D_CullFace(GPU_CULL_NONE);C3D_AlphaTest(false,GPU_ALWAYS,0);
    C3D_DepthMap(settings.fog_depth==FogDepthMode::Perspective,fogDepthScale(settings.fog_depth,settings.znear),0.0f);
    C3D_DepthTest(true,GPU_GREATER,GPU_WRITE_COLOR);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,GPU_ONE_MINUS_SRC_ALPHA,GPU_SRC_ALPHA,GPU_ONE_MINUS_SRC_ALPHA);
    if(settings.fog) {
        const float* c=fog ? fog->color : fog_color;
        // One table serves every pass of a frame: they all draw in the same fog and depth range.
        if(!fog_lut_ready_ || fog!=fog_lut_source_) {
            float data[256],visibility[kFogLutEntries];
            fogLutArray(fogTable(settings,fog,fog_color,visibility),data);
            FogLut_FromArray(&fog_lut_,data);fog_lut_ready_=true;fog_lut_source_=fog;
        }
        C3D_FogLutBind(&fog_lut_);
        C3D_FogColor(color(c[0],c[1],c[2])&0xFFFFFF);C3D_FogGasMode(GPU_FOG,GPU_PLAIN_DENSITY,false);
    } else C3D_FogGasMode(GPU_NO_FOG,GPU_PLAIN_DENSITY,false);
    for(int i=0;i<6;++i)C3D_TexEnvInit(C3D_GetTexEnv(i));
    for(int i=0;i<3;++i)C3D_TexBind(i,dummy);
}

void SurfaceEffects::drawShadows(const ShadowCaster* casters,uint32_t count,const CollisionQuery& collision,const CollisionData& terrain,
                                  const Mat4& view,const VisParams& vis,const RenderSettings& settings,
                                  const FogOverride* fog,const float fog_color[3],C3D_Tex* dummy,RenderStats* stats) {
    if(!ready() || !collision.valid())return;
    if(!replay_) {
        frame_.shadow_candidates=std::min(count,kMaxShadows);
        uint32_t used=0;
        for(uint32_t i=0;i<std::min(count,kMaxShadows);++i) {
            const auto shadow=buildContactShadow(casters[i],vis.eye,collision,terrain,*shadow_scratch_,shadows_+used,kShadowVertices-used);
            frame_.shadow_queries+=shadow.queries;frame_.shadow_clipped_rays+=shadow.clipped_rays;
            frame_.shadow_receiver_overflows+=shadow.receiver_overflow;
            frame_.shadow_rejected_sectors+=shadow.rejected_sectors;
            if(!shadow.grounded){if(shadow.queries)++frame_.shadow_ground_misses;continue;}
            if(!frame_.shadow_casters){frame_.first_shadow_ground=shadow.ground;frame_.first_shadow_alpha=shadow.alpha;}
            ++frame_.shadow_casters;
            used+=shadow.vertices;
        }
        frame_.shadow_vertices=shadow_used_=used;
        if(used)GSPGPU_FlushDataCache(shadows_,used*sizeof(SurfaceVertex));
    }
    const uint32_t used=shadow_used_;
    if(!used)return;
    setup(view,settings,fog,fog_color,dummy);
    auto* env=C3D_GetTexEnv(0);C3D_TexEnvSrc(env,C3D_Both,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);C3D_TexEnvFunc(env,C3D_Both,GPU_REPLACE);
    auto* buf=C3D_GetBufInfo();BufInfo_Init(buf);BufInfo_Add(buf,shadows_,sizeof(SurfaceVertex),3,0x210);
    C3D_DrawArrays(GPU_TRIANGLES,0,used);
    if(stats){++stats->draw_calls;stats->triangles+=used/3;stats->vertices+=used;++stats->buffer_setups;}
}

void SurfaceEffects::drawProjectiles(const gameplay::ProjectilePool& pool,const gameplay::SoulMasses& masses,const Mat4& view,const RenderSettings& settings,
                                     const FogOverride* fog,const float fog_color[3],C3D_Tex* dummy,RenderStats* stats) {
    if(!ready() || !projectiles_)return;
    if(!replay_) {
        const auto* looks=strikes_.data();
        const auto drawn=[looks](const gameplay::ProjectilePool::Shot& s) {
            const auto* look=looks && !s.detonated ? findStrikeBullet(*looks,int32_t(s.spec.source_bullet)) : nullptr;
            return !(look && look->flight>=0) && projectileGlows(s) && BombPresentation::bombVariant(s.spec.source_bullet)<0;
        };
        uint32_t shots=0,pools=0,count=0;
        for(unsigned i=0;i<gameplay::ProjectilePool::kCapacity;++i)if(const auto& s=pool.shots()[i];drawn(s)){++shots;pools+=s.pool();}
        const uint32_t room=proxyRoom(shots+waitingSoulMasses(masses),pools);
        for(unsigned i=0;i<gameplay::ProjectilePool::kCapacity;++i)if(const auto& s=pool.shots()[i];drawn(s))
            count+=projectileProxy(s,view,projectiles_+count,s.pool()?std::max(room,kProxyDiscVertices):room);
        count+=soulMassProxy(masses,view,projectiles_+count,room);
        projectile_used_=count;
        if(count)GSPGPU_FlushDataCache(projectiles_,count*sizeof(SurfaceVertex));
    }
    const uint32_t count=projectile_used_;
    if(!count)return;
    setup(view,settings,fog,fog_color,dummy);
    auto* env=C3D_GetTexEnv(0);C3D_TexEnvSrc(env,C3D_Both,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);
    C3D_TexEnvFunc(env,C3D_Both,GPU_REPLACE);
    auto* buf=C3D_GetBufInfo();BufInfo_Init(buf);BufInfo_Add(buf,projectiles_,sizeof(SurfaceVertex),3,0x210);
    C3D_DrawArrays(GPU_TRIANGLES,0,count);
    if(stats){++stats->draw_calls;stats->triangles+=count/3;stats->vertices+=count;++stats->buffer_setups;}
}

void SurfaceEffects::drawBombs(const gameplay::ProjectilePool& pool,const Mat4& view,const RenderSettings& settings,
                             const FogOverride* fog,const float fog_color[3],C3D_Tex* dummy,const Mat34* hand,int variant,float time,RenderStats* stats) {
    if(!ready() || !bombs_.ready())return;
    if(!replay_) {
        bombs_shown_=hand!=nullptr;
        for(const auto& s:bombs_.state().instances)bombs_shown_|=s.variant>=0;
        for(unsigned i=0;i<gameplay::ProjectilePool::kCapacity;++i) {
            const auto& s=pool.shots()[i];
            bombs_shown_|=s.active && BombPresentation::bombVariant(s.spec.source_bullet)>=0;
        }
    }
    if(!bombs_shown_)return;
    setup(view,settings,fog,fog_color,dummy);
    const float* c=fog?fog->color:fog_color;
    bombs_.draw(pool,view,hand,variant,time,color(c[0],c[1],c[2])&0xFFFFFF,stats,replay_);
}

void SurfaceEffects::drawBonfires(const dsl::FlameRecord* records,uint32_t count,uint32_t lit_mask,
                                  const Mat4& view,const VisParams& vis,const RenderSettings& settings,
                                  const FogOverride* fog,const float fog_color[3],C3D_Tex* dummy,RenderStats* stats) {
    if(!flameReady() || !records)return;
    if(!replay_) {
        uint32_t used=0;
        for(uint32_t i=0;i<std::min(count,dsl::kMaxFlames);++i) {
            const auto& f=records[i];
            if(!(lit_mask&(1u<<i)) || length(Vec3(f.pos[0],f.pos[1],f.pos[2])-vis.eye)>vis.draw_distance+f.height)continue;
            if(bonfireQuad(f,clock_,Vec3(view.m[0][0],0,view.m[0][2]),flames_+used))used+=6;
        }
        flame_used_=used;
        if(used){frame_.bonfire_quads=used/6;GSPGPU_FlushDataCache(flames_,used*sizeof(SurfaceVertex));}
    }
    const uint32_t used=flame_used_;
    if(!used)return;
    setup(view,settings,fog,fog_color,dummy);
    // Additive emission fades towards zero in fog. Fogging towards the scene
    // colour would illuminate the otherwise black rectangular atlas background.
    C3D_FogColor(0);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,GPU_ONE,GPU_ZERO,GPU_ONE);
    C3D_TexBind(0,&flame_);
    auto* env=C3D_GetTexEnv(0);C3D_TexEnvSrc(env,C3D_Both,GPU_TEXTURE0,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);
    C3D_TexEnvFunc(env,C3D_Both,GPU_MODULATE);
    auto* buf=C3D_GetBufInfo();BufInfo_Init(buf);BufInfo_Add(buf,flames_,sizeof(SurfaceVertex),3,0x210);
    C3D_DrawArrays(GPU_TRIANGLES,0,used);
    if(stats){++stats->draw_calls;stats->triangles+=used/3;stats->vertices+=used;++stats->texture_binds;++stats->buffer_setups;}
}

void SurfaceEffects::drawEffects(const StrikePool* strikes,const Mat4& view,const VisParams& vis,const RenderSettings& settings,
                                 const FogOverride* fog,const float fog_color[3],C3D_Tex* dummy,RenderStats* stats) {
    const bool placed=effects_.ready(),struck=strikes && strikes_.ready() && (replay_ || strikes->live());
    if(!ready() || !(placed || struck))return;
    // Cards add light and cover smoke in one picture, and fog must take both: they fade on the CPU.
    float visibility[kFogLutEntries];
    const float* seen=settings.fog ? fogTable(settings,fog,fog_color,visibility) : nullptr;
    RenderSettings clear=settings;clear.fog=false;
    setup(view,clear,nullptr,fog_color,dummy);
    if(placed)frame_.effects_shown=effects_.draw(view,vis,settings,seen,fog ? fog->color : fog_color,clock_,stats,replay_);
    if(struck)frame_.strikes_shown=strikes_.draw(*strikes,view,vis,settings,seen,stats,replay_);
}

void SurfaceEffects::drawWater(const Mat4& view,const VisParams& vis,const RenderSettings& settings,
                                const FogOverride* fog,const float fog_color[3],const float sh[3][4],
                                C3D_Tex* dummy,RenderStats* stats) {
    if(!waterReady())return;
    uint32_t order[kMaxWaterPatches],count=0;float distances[kMaxWaterPatches];
    for(uint32_t i=0;i<water_.header->patches;++i)if(visible(water_.patches[i],vis)) {
        const auto& p=water_.patches[i];order[count]=i;
        distances[count++]=length(Vec3((p.min[0]+p.max[0])*0.5f,(p.min[1]+p.max[1])*0.5f,(p.min[2]+p.max[2])*0.5f)-vis.eye);
    }
    if(!count)return;
    frame_.water_patches=count;
    // Small stable back-to-front list; no heap allocation or generic per-frame scene sort.
    for(uint32_t i=1;i<count;++i)for(uint32_t j=i;j>0 && distances[j]>distances[j-1];--j){std::swap(order[j],order[j-1]);std::swap(distances[j],distances[j-1]);}
    // Replay keeps the first eye's vertices; the order and per-patch colours below follow the shared view.
    if(!replay_) {
        // Only what is seen, and only when the eye has moved enough to change how it glints: a lake has thousands of
        // vertices, and lighting one costs the console about nine microseconds.
        if(memcmp(water_sh_,sh,sizeof(water_sh_))) {
            memcpy(water_sh_,sh,sizeof(water_sh_));
            for(auto& range:water_ranges_)range.lit=false;
        }
        for(uint32_t k=0;k<count;++k) {
            auto& range=water_ranges_[order[k]];
            const auto& patch=water_.patches[order[k]];
            const float near=std::fmax(std::sqrt(distanceToAabbSq(vis.eye,patch.min,patch.max)),0.5f);
            if(range.lit && length(vis.eye-range.eye)<near*kWaterRelight)continue;
            range.lit=true;range.eye=vis.eye;
            ++frame_.water_lit;
            for(uint32_t i=range.first;i<range.first+range.count;++i) {
                const auto& v=water_.vertices[i];auto& out=water_gpu_[i];
                memcpy(out.position,v.position,12);memcpy(out.uv,v.uv,8);
                const Vec3 n(v.normal[0],v.normal[1],v.normal[2]),eye=unit(vis.eye-Vec3(v.position[0],v.position[1],v.position[2]));
                const float facing=std::fabs(dot(n,eye)),f=1-clamp(facing,0,1),fresnel=f*f*f*f*f;
                const Vec3 reflected=n*(2*dot(n,eye))-eye;
                for(int c=0;c<3;++c){const float light=clamp(2*(sh[c][0]*reflected.x+sh[c][1]*reflected.y+sh[c][2]*reflected.z+sh[c][3]),0,1.5f);
                    out.color[c]=byte((0.025f+0.24f*light)*(float(v.color[c])/255));}
                out.color[3]=byte((0.20f+0.40f*fresnel)*(float(v.color[3])/255));
            }
            GSPGPU_FlushDataCache(water_gpu_+range.first,range.count*sizeof(SurfaceVertex));
        }
    }
    setup(view,settings,fog,fog_color,dummy);
    C3D_TexBind(0,&normal_);C3D_TexBind(1,&normal_);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,flow_,clock_*0.013f,clock_*0.008f,-clock_*0.009f,clock_*0.011f);
    auto* env=C3D_GetTexEnv(0);
    C3D_TexEnvSrc(env,C3D_RGB,GPU_TEXTURE0,GPU_TEXTURE1,GPU_CONSTANT);C3D_TexEnvColor(env,color(0,0,0,0.5f));
    C3D_TexEnvOpRgb(env,GPU_TEVOP_RGB_SRC_COLOR,GPU_TEVOP_RGB_SRC_COLOR,GPU_TEVOP_RGB_SRC_ALPHA);C3D_TexEnvFunc(env,C3D_RGB,GPU_INTERPOLATE);
    // Each stage explicitly preserves authored/Fresnel alpha independently of the glints.
    for(int i=0;i<6;++i){auto* e=C3D_GetTexEnv(i);C3D_TexEnvSrc(e,C3D_Alpha,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);C3D_TexEnvFunc(e,C3D_Alpha,GPU_REPLACE);}
    env=C3D_GetTexEnv(1);C3D_TexEnvSrc(env,C3D_RGB,GPU_PREVIOUS,GPU_CONSTANT,GPU_CONSTANT);C3D_TexEnvFunc(env,C3D_RGB,GPU_DOT3_RGB);
    for(int i=2;i<=3;++i){env=C3D_GetTexEnv(i);C3D_TexEnvSrc(env,C3D_RGB,GPU_PREVIOUS,GPU_PREVIOUS,GPU_PREVIOUS);C3D_TexEnvFunc(env,C3D_RGB,GPU_MODULATE);}
    env=C3D_GetTexEnv(4);C3D_TexEnvSrc(env,C3D_RGB,GPU_PREVIOUS,GPU_CONSTANT,GPU_CONSTANT);C3D_TexEnvFunc(env,C3D_RGB,GPU_MODULATE);
    env=C3D_GetTexEnv(5);C3D_TexEnvSrc(env,C3D_RGB,GPU_PREVIOUS,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);C3D_TexEnvFunc(env,C3D_RGB,GPU_ADD);
    Vec3 light=unit(Vec3(sh[0][0]+sh[1][0]+sh[2][0],std::fabs(sh[0][1]+sh[1][1]+sh[2][1])+0.1f,sh[0][2]+sh[1][2]+sh[2][2]));
    auto* buf=C3D_GetBufInfo();BufInfo_Init(buf);BufInfo_Add(buf,water_gpu_,sizeof(SurfaceVertex),3,0x210);
    for(uint32_t k=0;k<count;++k) {
        const auto& p=water_.patches[order[k]];
        const Vec3 center((p.min[0]+p.max[0])*0.5f,(p.min[1]+p.max[1])*0.5f,(p.min[2]+p.max[2])*0.5f);
        const Vec3 half=unit(unit(vis.eye-center)+light);
        C3D_TexEnvColor(C3D_GetTexEnv(1),color(half.x*0.5f+0.5f,half.z*0.5f+0.5f,half.y*0.5f+0.5f));
        C3D_TexEnvColor(C3D_GetTexEnv(4),color(clamp(sh[0][3]*0.24f,0,0.16f),clamp(sh[1][3]*0.24f,0,0.16f),clamp(sh[2][3]*0.24f,0,0.16f)));
        C3D_DrawElements(GPU_TRIANGLES,p.index_count,C3D_UNSIGNED_SHORT,indices_+p.first_index);
        if(stats){++stats->draw_calls;stats->triangles+=p.index_count/3;}
    }
    if(stats){for(uint32_t k=0;k<count;++k)stats->vertices+=water_ranges_[order[k]].count;stats->texture_binds+=2;++stats->buffer_setups;}
}
} // namespace ds::visuals
