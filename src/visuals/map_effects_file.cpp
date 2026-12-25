#include "map_effects_file.h"
#include "engine/core/finite.h"
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace ds::visuals {
void freeEffects(EffectsData* d){free(d->bytes);*d=EffectsData();}
LoadError loadEffects(const char* path,EffectsData* out) {
    *out=EffectsData();
    FILE* f=fopen(path,"rb");if(!f)return LoadError::FileNotFound;
    EffectsHeader h{};LoadError error=readAt(f,0,&h,sizeof(h));
    if(error==LoadError::None && memcmp(h.magic,"DFX1",4))error=LoadError::BadMagic;
    if(error==LoadError::None && h.version!=1 && h.version!=2)error=LoadError::BadVersion;
    // A map may have nothing but mist: then it has neither books nor places for them.
    if(error==LoadError::None && (h.books>kMaxEffectBooks || h.placed>kMaxPlacedEffects || !h.books!=!h.placed ||
       h.mist>kMaxMistCards || h.lights>kMaxLightFields || (h.version==1 ? !h.books || h.mist || h.lights : !h.mist && !h.lights)))
        error=LoadError::BadSectionTable;
    if(error!=LoadError::None){fclose(f);return error;}
    const uint32_t size=h.books*sizeof(EffectBook)+h.placed*sizeof(PlacedEffect)+h.mist*sizeof(MistCard)+h.lights*sizeof(LightField);
    uint8_t* bytes=static_cast<uint8_t*>(malloc(size));
    if(!bytes){fclose(f);return LoadError::OutOfMemory;}
    error=readAt(f,sizeof(h),bytes,size);
    if(error==LoadError::None && fgetc(f)!=EOF)error=LoadError::BadSectionTable;
    fclose(f);
    if(error==LoadError::None && crc32(bytes,size)!=h.crc)error=LoadError::CrcMismatch;
    EffectsData d;d.bytes=bytes;d.book_count=h.books;d.placed_count=h.placed;
    d.books=reinterpret_cast<const EffectBook*>(bytes);d.placed=reinterpret_cast<PlacedEffect*>(bytes+h.books*sizeof(EffectBook));
    d.mist=reinterpret_cast<const MistCard*>(d.placed+h.placed);d.lights=reinterpret_cast<const LightField*>(d.mist+h.mist);
    d.mist_count=h.mist;d.light_count=h.lights;
    const auto within=[](float v,float lo,float hi){return isFinite(v) && v>=lo && v<=hi;};
    for(uint32_t i=0;error==LoadError::None && i<h.books;++i) {
        const auto& b=d.books[i];
        if(!within(b.width,.001f,200) || !within(b.height,.001f,200) || !within(b.bottom,-200,200) || !within(b.seconds,.1f,60) ||
           !within(b.brightness,.001f,1) || !b.frames || !b.columns || !b.rows || b.frames>b.columns*b.rows ||
           (b.pixels!=32 && b.pixels!=64) || b.columns*b.pixels>256 || b.rows*b.pixels>256)error=LoadError::BadReference;
    }
    for(uint32_t i=0;error==LoadError::None && i<h.placed;++i) {
        const auto& p=d.placed[i];
        if(p.book>=h.books || (p.dummy && !p.entity))error=LoadError::BadReference;
        for(float v:p.position)if(!within(v,-100000,100000))error=LoadError::BadReference;
    }
    for(uint32_t i=0;error==LoadError::None && i<h.mist;++i) {
        const auto& m=d.mist[i];
        if(!within(m.width,.1f,40) || !within(m.height,.1f,20) || !within(m.turn,-10,10) || !m.cover || m.reserved)error=LoadError::BadReference;
        for(float v:m.position)if(!within(v,-100000,100000))error=LoadError::BadReference;
    }
    for(uint32_t i=0;error==LoadError::None && i<h.lights;++i) {
        const auto& f=d.lights[i];
        for(float v:f.position)if(!within(v,-100000,100000))error=LoadError::BadReference;
        for(const auto& axis:f.axes)for(float v:axis)if(!within(v,-200,200))error=LoadError::BadReference;
        for(const float* least:{f.size,f.pace,f.speed})
            if(!within(least[0],0,50) || !within(least[1],0,50))error=LoadError::BadReference;
        if(f.size[0]+f.size[1]>2 || !within(f.life,.05f,60) || f.life*f.pace[0]<.05f || !within(f.cone,0,10) ||
           !within(f.fade[0],0,1) || !within(f.fade[1],f.fade[0],1) || !f.count || f.count>kMaxFieldLights || f.reserved)error=LoadError::BadReference;
    }
    if(error!=LoadError::None){free(bytes);return error;}
    *out=d;return LoadError::None;
}
} // namespace ds::visuals
