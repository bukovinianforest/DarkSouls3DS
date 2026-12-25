#include "bomb_visuals.h"
#include <tex3ds.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <initializer_list>
namespace ds::visuals {
namespace {
constexpr unsigned ids[]={991,801,1046,20016,20031,1055,20030,50153};
Vec3 transform(const Mat34& m,Vec3 p){return {dot(Vec3(m.m[0][0],m.m[0][1],m.m[0][2]),p)+m.m[0][3],
    dot(Vec3(m.m[1][0],m.m[1][1],m.m[1][2]),p)+m.m[1][3],dot(Vec3(m.m[2][0],m.m[2][1],m.m[2][2]),p)+m.m[2][3]};}
Vec3 rotate(Vec3 p,const float r[3]) {
    float c=cosf(r[0]),s=sinf(r[0]);p={p.x,c*p.y-s*p.z,s*p.y+c*p.z};
    c=cosf(r[1]);s=sinf(r[1]);p={c*p.x+s*p.z,p.y,-s*p.x+c*p.z};
    c=cosf(r[2]);s=sinf(r[2]);return {c*p.x-s*p.y,s*p.x+c*p.y,p.z};
}
void vertex(SurfaceVertex& v,Vec3 p,const uint8_t c[4],float u,float w){v.position[0]=p.x;v.position[1]=p.y;v.position[2]=p.z;memcpy(v.color,c,4);v.uv[0]=u;v.uv[1]=w;}
}
bool BombVisuals::init(const char* dir) {
    char path[512];snprintf(path,sizeof(path),"%s/bombs.bfx",dir);
    const auto error=loadBombFx(path,&data_);if(error!=LoadError::None){printf("bomb visuals unavailable: data error=%u\n",unsigned(error));return false;}
    vertex_capacity_=data_.max_vertices*BombPresentation::kCapacity+data_.header->prop_vertices*(BombPresentation::kCapacity+1);
    vertices_=static_cast<SurfaceVertex*>(linearAlloc(vertex_capacity_*sizeof(SurfaceVertex)));
    if(!vertices_){shutdown();return false;}
    for(unsigned i=0;i<8;++i) {
        snprintf(path,sizeof(path),"%s/bomb_%u.t3x",dir,ids[i]);FILE* f=fopen(path,"rb");if(!f){shutdown();return false;}
        auto t=Tex3DS_TextureImportStdio(f,&textures_[i],nullptr,false);fclose(f);
        if(!t){shutdown();return false;}Tex3DS_TextureFree(t);++textures_ready_;
        auto& tex=textures_[i];if((tex.width!=128&&tex.width!=256)||tex.height!=tex.width||tex.fmt!=GPU_ETC1A4){shutdown();return false;}
        texture_bytes_+=tex.width*tex.height;C3D_TexSetFilter(&tex,GPU_LINEAR,GPU_LINEAR);C3D_TexSetWrap(&tex,i==0?GPU_REPEAT:GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
    }
    printf("bomb source presentation: CPU=%lu GPU=%lu vertices=%lu\n",(unsigned long)data_.byte_count,(unsigned long)gpuBytes(),(unsigned long)vertex_capacity_);return true;
}
void BombVisuals::shutdown(){if(vertices_)linearFree(vertices_);vertices_=nullptr;vertex_capacity_=0;
    for(unsigned i=0;i<textures_ready_;++i)C3D_TexDelete(&textures_[i]);textures_ready_=0;texture_bytes_=0;freeBombFx(&data_);state_=BombPresentation{};forget();}
void BombVisuals::build(const gameplay::ProjectilePool& pool,const Mat4& view,const Mat34* hand,int variant,float action_time) {
    Batch* batches=batches_;unsigned nb=0,used=0;
    const auto& h=*data_.header;const Vec3 right(view.m[0][0],view.m[0][1],view.m[0][2]),up(view.m[1][0],view.m[1][1],view.m[1][2]);
    for(unsigned tex=0;tex<8;++tex)for(unsigned blend: {0u,2u,4u}) {
        const unsigned first=used;
        if(tex==0 && blend==2) {
            auto prop=[&](Vec3 p,const Mat34* transform_,int type) {
                const auto& source=h.props[type];uint8_t color[4];for(int c=0;c<4;++c)color[c]=uint8_t(source.color[c]*255);
                for(unsigned j=0;j<h.prop_vertices;++j) {
                    const auto& v=data_.prop[j];Vec3 q(v.position[0]*source.scale[0],v.position[1]*source.scale[1],v.position[2]*source.scale[2]);
                    if(transform_)q=transform(*transform_,q);else q+=p;
                    vertex(vertices_[used++],q,color,v.uv[0],v.uv[1]);
                }
            };
            if(hand && variant>=0 && variant<2 && action_time>=h.held_start && action_time<h.held_end){const Mat34 attached=mul34(*hand,h.dummy);prop({},&attached,variant);}
            unsigned flying=0;
            for(unsigned i=0;i<gameplay::ProjectilePool::kCapacity && flying<BombPresentation::kCapacity;++i){const auto& s=pool.shots()[i];const int v=BombPresentation::bombVariant(s.spec.source_bullet);
                if(s.active && !s.detonated && v>=0){prop(s.position,nullptr,v);++flying;}}
        }
        for(const auto& instance:state_.instances) {
            if(instance.variant<0)continue;
            const unsigned fi=unsigned(instance.age*30);if(fi>=h.frames)continue;
            const unsigned index=instance.variant*h.frames+fi;
            for(unsigned n=data_.offsets[index];n<data_.offsets[index+1];++n) {
                const auto& r=data_.records[n];if(r.texture!=tex || r.blend!=blend)continue;
                const Vec3 center=instance.position+vec3(r.position);
                if(r.model)for(unsigned j=0;j<h.debris_vertices;++j) {
                    const auto& v=data_.debris[j];Vec3 q(v.position[0]*r.scale[0],v.position[1]*r.scale[1],v.position[2]*r.scale[2]);
                    vertex(vertices_[used++],center+rotate(q,r.rotation),r.color,v.uv[0],v.uv[1]);
                } else {
                    const float c=cosf(r.rotation[2]),s=sinf(r.rotation[2]);
                    const Vec3 x=(right*c+up*s)*(r.scale[0]*.5f),y=(up*c-right*s)*(r.scale[1]*.5f);
                    const Vec3 p[]={center-x-y,center+x-y,center+x+y,center-x+y};
                    const float width=float(textures_[tex].width),cell=width/r.columns;
                    const float u0=(float(r.frame%r.columns)*cell+.5f)/width,u1=u0+(cell-1)/width;
                    const float v1=1-(float(r.frame/r.columns)*cell+.5f)/width,v0=v1-(cell-1)/width;
                    const float uv[][2]={{u0,v0},{u1,v0},{u1,v1},{u0,v1}};constexpr unsigned ix[]={0,1,2,0,2,3};
                    for(unsigned j:ix)vertex(vertices_[used++],p[j],r.color,uv[j][0],uv[j][1]);
                }
            }
        }
        if(used>first)batches[nb++]={first,used-first,tex,blend};
    }
    batch_count_=nb;
    // One upload; no subsequent writes until the owning frame has completed.
    if(used)GSPGPU_FlushDataCache(vertices_,used*sizeof(SurfaceVertex));
}
void BombVisuals::draw(const gameplay::ProjectilePool& pool,const Mat4& view,const Mat34* hand,int variant,float action_time,uint32_t fog_color,RenderStats* stats,bool replay) {
    if(!ready())return;
    if(!replay)build(pool,view,hand,variant,action_time);
    const unsigned nb=batch_count_;const Batch* batches=batches_;
    if(!nb)return;
    auto* env=C3D_GetTexEnv(0);C3D_TexEnvSrc(env,C3D_Both,GPU_TEXTURE0,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);C3D_TexEnvFunc(env,C3D_Both,GPU_MODULATE);
    auto* buf=C3D_GetBufInfo();BufInfo_Init(buf);BufInfo_Add(buf,vertices_,sizeof(SurfaceVertex),3,0x210);
    for(unsigned i=0;i<nb;++i) {
        const auto& b=batches[i];C3D_TexBind(0,&textures_[b.texture]);
        // Opaque props/debris and source-over smoke use the scene fog colour.
        // Only additive emission fades to black. Applying the latter to the
        // held model makes its original diffuse become a black silhouette.
        C3D_FogColor(b.blend==2?fog_color:0);
        C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,b.blend==2?GPU_ONE_MINUS_SRC_ALPHA:GPU_ONE,GPU_ZERO,GPU_ONE);
        C3D_DrawArrays(GPU_TRIANGLES,b.first,b.count);
        if(stats){++stats->draw_calls;stats->vertices+=b.count;stats->triangles+=b.count/3;++stats->texture_binds;}
    }
    if(stats)++stats->buffer_setups;
}
}
