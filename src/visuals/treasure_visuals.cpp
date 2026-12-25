#include "treasure_visuals.h"
#include <tex3ds.h>
#include <cstdio>

namespace ds::visuals {
bool TreasureVisuals::init(const char* dir) {
    char path[512];snprintf(path,sizeof(path),"%s/treasure_1036.t3x",dir);
    FILE* f=fopen(path,"rb");if(!f)return false;
    const auto texture=Tex3DS_TextureImportStdio(f,&texture_,nullptr,false);fclose(f);
    if(!texture)return false;
    Tex3DS_TextureFree(texture);texture_ready_=true;
    if(texture_.width!=128 || texture_.height!=128 || texture_.fmt!=GPU_ETC1A4){shutdown();return false;}
    vertices_=static_cast<SurfaceVertex*>(linearAlloc(kVertices*sizeof(SurfaceVertex)));
    if(!vertices_){shutdown();return false;}
    C3D_TexSetFilter(&texture_,GPU_LINEAR,GPU_LINEAR);C3D_TexSetWrap(&texture_,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
    printf("source treasure core: 99000..99003->99001 own-recovery96 texture1036 GPU_bytes=%lu\n",(unsigned long)gpuBytes());
    return true;
}
void TreasureVisuals::shutdown() {
    if(vertices_)linearFree(vertices_);
    vertices_=nullptr;
    if(texture_ready_)C3D_TexDelete(&texture_);
    texture_ready_=false;
    forget();
}
void TreasureVisuals::draw(const TreasureFrame& frame,float age,const Mat4& view,RenderStats* stats,const CoatingFrame& coating,bool replay) {
    if(!ready())return;
    if(!replay) {
        const Vec3 right(view.m[0][0],view.m[0][1],view.m[0][2]),up(view.m[1][0],view.m[1][1],view.m[1][2]);
        used_=treasureVertices(frame,age,right,up,vertices_,kVertices);
        used_+=coatingVertices(coating,right,up,vertices_+used_,kVertices-used_);
        used_+=signVertices(frame,age,vertices_+used_,kVertices-used_);
        if(used_)GSPGPU_FlushDataCache(vertices_,used_*sizeof(SurfaceVertex));
    }
    const unsigned used=used_;
    if(!used)return;
    auto* env=C3D_GetTexEnv(0);C3D_TexEnvSrc(env,C3D_Both,GPU_TEXTURE0,GPU_PRIMARY_COLOR,GPU_PRIMARY_COLOR);C3D_TexEnvFunc(env,C3D_Both,GPU_MODULATE);
    auto* buf=C3D_GetBufInfo();BufInfo_Init(buf);BufInfo_Add(buf,vertices_,sizeof(SurfaceVertex),3,0x210);
    C3D_TexBind(0,&texture_);
    // Action59 mode0 -> class2 -> preset16 (0x4209), SRC_ALPHA/ONE.
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_SRC_ALPHA,GPU_ONE,GPU_ZERO,GPU_ONE);
    C3D_DrawArrays(GPU_TRIANGLES,0,used);
    if(stats){++stats->draw_calls;++stats->texture_binds;++stats->buffer_setups;stats->vertices+=used;stats->triangles+=used/3;}
}
} // namespace ds::visuals
