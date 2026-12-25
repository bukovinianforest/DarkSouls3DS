#include "water_file.h"
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace ds::visuals {
void freeWater(WaterData* d) {free(d->bytes);*d=WaterData();}
LoadError loadWater(const char* path,WaterData* out) {
    *out=WaterData();FILE* f=fopen(path,"rb");if(!f)return LoadError::FileNotFound;
    WaterHeader h{};LoadError error=readAt(f,0,&h,sizeof(h));
    if(error==LoadError::None && h.magic!=dsf::fourcc('D','S','W','1'))error=LoadError::BadMagic;
    if(error==LoadError::None && (h.version!=1 || h.header_size!=sizeof(h)))error=LoadError::BadVersion;
    const uint64_t size=sizeof(h)+uint64_t(h.patches)*sizeof(WaterPatch)+uint64_t(h.vertices)*sizeof(WaterVertex)+uint64_t(h.indices)*2;
    if(error==LoadError::None && (!h.vertices || h.vertices>kMaxWaterVertices || !h.patches || h.patches>kMaxWaterPatches ||
       !h.indices || h.indices>kMaxWaterIndices || h.indices%3 || h.reserved || size!=h.size || h.size>(1u<<20)))error=LoadError::BadSectionTable;
    if(error!=LoadError::None){fclose(f);return error;}
    uint8_t* bytes=static_cast<uint8_t*>(malloc(h.size));
    if(!bytes){fclose(f);return LoadError::OutOfMemory;}
    error=readAt(f,0,bytes,h.size);
    if(error==LoadError::None && memcmp(bytes,&h,sizeof(h)))error=LoadError::BadSectionTable;
    if(error==LoadError::None && fgetc(f)!=EOF)error=LoadError::BadSectionTable;
    if(error==LoadError::None && ferror(f))error=LoadError::ReadFailed;
    fclose(f);
    if(error==LoadError::None && crc32(bytes+sizeof(h),h.size-sizeof(h))!=h.crc)error=LoadError::CrcMismatch;
    WaterData d;d.bytes=bytes;d.header=reinterpret_cast<const WaterHeader*>(bytes);
    d.patches=reinterpret_cast<const WaterPatch*>(bytes+sizeof(h));
    d.vertices=reinterpret_cast<const WaterVertex*>(d.patches+h.patches);
    d.indices=reinterpret_cast<const uint16_t*>(d.vertices+h.vertices);
    uint32_t referenced=0;
    for(uint32_t i=0;error==LoadError::None && i<h.patches;++i) {
        const auto& p=d.patches[i];
        if(!memchr(p.name,0,sizeof(p.name)) || !p.index_count || p.index_count%3 ||
           p.first_index!=referenced || uint64_t(p.first_index)+p.index_count>h.indices)error=LoadError::BadReference;
        referenced+=p.index_count;
        for(int k=0;k<3;++k)if(!std::isfinite(p.min[k]) || !std::isfinite(p.max[k]) || p.min[k]>p.max[k])error=LoadError::BadReference;
        for(uint32_t n=0;error==LoadError::None && n<p.index_count;++n) {
            const auto index=d.indices[p.first_index+n];if(index>=h.vertices){error=LoadError::BadReference;break;}
            for(int k=0;k<3;++k)if(d.vertices[index].position[k]<p.min[k]-0.01f || d.vertices[index].position[k]>p.max[k]+0.01f)error=LoadError::BadReference;
        }
    }
    if(error==LoadError::None && referenced!=h.indices)error=LoadError::BadReference;
    for(uint32_t i=0;error==LoadError::None && i<h.vertices;++i) {
        const auto& v=d.vertices[i];
        for(int k=0;k<3;++k)if(!std::isfinite(v.position[k]) || std::fabs(v.position[k])>100000 || !std::isfinite(v.normal[k]))error=LoadError::BadReference;
        if(!std::isfinite(v.uv[0]) || !std::isfinite(v.uv[1]) || std::fabs(v.uv[0])>100000 || std::fabs(v.uv[1])>100000)error=LoadError::BadReference;
        const float n=v.normal[0]*v.normal[0]+v.normal[1]*v.normal[1]+v.normal[2]*v.normal[2];
        if(!(n>0.9f && n<1.1f))error=LoadError::BadReference;
    }
    if(error!=LoadError::None){free(bytes);return error;}*out=d;return LoadError::None;
}
} // namespace ds::visuals
