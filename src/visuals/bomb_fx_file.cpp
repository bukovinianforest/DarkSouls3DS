#include "bomb_fx_file.h"
#include "engine/core/finite.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
namespace ds::visuals {
void freeBombFx(BombFxData* d){free(d->bytes);*d=BombFxData{};}
LoadError loadBombFx(const char* path,BombFxData* out) {
    *out=BombFxData{};FILE* f=fopen(path,"rb");if(!f)return LoadError::FileNotFound;
    BombFxHeader h{};auto error=readAt(f,0,&h,sizeof(h));
    if(error==LoadError::None && (h.magic!=dsf::fourcc('B','F','X','1') || h.version!=1 || h.frames!=76 || h.textures!=8 ||
       h.prop_vertices>2048 || h.debris_vertices>2048 || !h.prop_vertices || !h.debris_vertices || h.prop_vertices%3 || h.debris_vertices%3 ||
       h.records>32768))error=LoadError::BadReference;
    if(error!=LoadError::None){fclose(f);return error;}
    const uint32_t size=sizeof(h)+(2*h.frames+1)*4+(h.prop_vertices+h.debris_vertices)*sizeof(SurfaceVertex)+h.records*sizeof(BombFxRecord);
    auto* bytes=static_cast<uint8_t*>(malloc(size));
    if(!bytes){fclose(f);return LoadError::OutOfMemory;}
    error=readAt(f,0,bytes,size);
    if(error==LoadError::None && (memcmp(bytes,&h,sizeof(h)) || fgetc(f)!=EOF))error=LoadError::BadSectionTable;
    fclose(f);
    if(error==LoadError::None && crc32(bytes+sizeof(h),size-sizeof(h))!=h.crc)error=LoadError::CrcMismatch;
    BombFxData d;d.bytes=bytes;d.byte_count=size;d.header=reinterpret_cast<BombFxHeader*>(bytes);
    d.offsets=reinterpret_cast<uint32_t*>(bytes+sizeof(h));d.prop=reinterpret_cast<const SurfaceVertex*>(d.offsets+2*h.frames+1);
    d.debris=d.prop+h.prop_vertices;d.records=reinterpret_cast<const BombFxRecord*>(d.debris+h.debris_vertices);
    if(error==LoadError::None && (d.offsets[0] || d.offsets[2*h.frames]!=h.records))error=LoadError::BadReference;
    for(unsigned i=0;error==LoadError::None && i<2*h.frames;++i) {
        if(d.offsets[i]>d.offsets[i+1] || d.offsets[i+1]>h.records){error=LoadError::BadReference;break;}
        uint32_t vertices=0;
        for(unsigned j=d.offsets[i];j<d.offsets[i+1];++j) {
            const auto& r=d.records[j];
            if(r.texture>=h.textures || r.model>1 || !r.columns || r.columns>8 || !r.rows || r.rows>8 ||
               r.frame>=r.columns*r.rows || (r.blend!=0 && r.blend!=2 && r.blend!=4)){error=LoadError::BadReference;break;}
            for(unsigned k=0;k<3;++k)if(!isFinite(r.position[k]) || !isFinite(r.scale[k]) || !isFinite(r.rotation[k]) ||
                std::fabs(r.position[k])>100 || std::fabs(r.scale[k])>100)error=LoadError::BadReference;
            vertices+=r.model?h.debris_vertices:6;
        }
        d.max_vertices=std::max(d.max_vertices,vertices);
    }
    for(unsigned i=0;error==LoadError::None && i<h.prop_vertices+h.debris_vertices;++i) {
        const auto& v=d.prop[i];
        for(float p:v.position)if(!isFinite(p)||std::fabs(p)>100)error=LoadError::BadReference;
        for(float u:v.uv)if(!isFinite(u)||std::fabs(u)>100)error=LoadError::BadReference;
    }
    if(!isFinite(h.held_start)||!isFinite(h.held_end)||h.held_start<0||h.held_end<h.held_start||h.held_end>5)error=LoadError::BadReference;
    for(const auto& row:h.dummy.m)for(float x:row)if(!isFinite(x)||std::fabs(x)>2)error=LoadError::BadReference;
    for(const auto& p:h.props){for(float x:p.scale)if(!isFinite(x)||x<=0||x>1)error=LoadError::BadReference;
        for(float x:p.color)if(!isFinite(x)||x<0||x>1)error=LoadError::BadReference;}
    if(error!=LoadError::None){free(bytes);return error;}*out=d;return LoadError::None;
}
}
