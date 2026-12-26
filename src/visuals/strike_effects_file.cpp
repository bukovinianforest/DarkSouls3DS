#include "strike_effects_file.h"
#include "engine/core/finite.h"
#include <cstdlib>
#include <cstring>

namespace ds::visuals {
void freeStrikes(StrikesData* d){free(d->bytes);*d=StrikesData();}
int findStrikeBook(const StrikesData& d,uint32_t source,bool loop) {
    for(uint32_t i=0;i<d.book_count;++i)if(d.books[i].source==source && bool(d.books[i].flags&kStrikeLoop)==loop)return int(i);
    return -1;
}
const StrikeBullet* findStrikeBullet(const StrikesData& d,int32_t id) {
    uint32_t lo=0,hi=d.bullet_count;
    while(lo<hi) {
        const uint32_t mid=lo+(hi-lo)/2;
        if(d.bullets[mid].id<id)lo=mid+1;else hi=mid;
    }
    return lo<d.bullet_count && d.bullets[lo].id==id ? &d.bullets[lo] : nullptr;
}
LoadError loadStrikes(const char* path,StrikesData* out) {
    *out=StrikesData();
    FILE* f=fopen(path,"rb");if(!f)return LoadError::FileNotFound;
    StrikesHeader h{};LoadError error=readAt(f,0,&h,sizeof(h));
    if(error==LoadError::None && memcmp(h.magic,"DFA1",4))error=LoadError::BadMagic;
    if(error==LoadError::None && h.version!=1)error=LoadError::BadVersion;
    if(error==LoadError::None && (!h.books || h.books>kMaxStrikeBooks || h.bullets>kMaxStrikeBullets))
        error=LoadError::BadSectionTable;
    if(error!=LoadError::None){fclose(f);return error;}
    const uint32_t size=h.books*sizeof(StrikeBook)+h.bullets*sizeof(StrikeBullet);
    uint8_t* bytes=static_cast<uint8_t*>(malloc(size));
    if(!bytes){fclose(f);return LoadError::OutOfMemory;}
    error=readAt(f,sizeof(h),bytes,size);
    if(error==LoadError::None && fgetc(f)!=EOF)error=LoadError::BadSectionTable;
    fclose(f);
    if(error==LoadError::None && crc32(bytes,size)!=h.crc)error=LoadError::CrcMismatch;
    StrikesData d;d.bytes=bytes;d.book_count=h.books;d.bullet_count=h.bullets;
    d.books=reinterpret_cast<const StrikeBook*>(bytes);
    d.bullets=reinterpret_cast<const StrikeBullet*>(d.books+h.books);
    const auto within=[](float v,float lo,float hi){return isFinite(v) && v>=lo && v<=hi;};
    for(uint32_t i=0;error==LoadError::None && i<h.books;++i) {
        const auto& b=d.books[i];
        if(!within(b.width,.001f,200) || !within(b.height,.001f,200) || !within(b.bottom,-200,200) || !within(b.seconds,.1f,60) ||
           !within(b.brightness,.001f,1) || !b.frames || !b.columns || !b.rows || b.frames>b.columns*b.rows ||
           (b.pixels!=32 && b.pixels!=64) || b.columns*b.pixels>256 || b.rows*b.pixels>256 || (b.flags&~kStrikeLoop) || b.blend>1 || b.reserved)
            error=LoadError::BadReference;
    }
    for(uint32_t i=0;error==LoadError::None && i<h.bullets;++i) {
        const auto& b=d.bullets[i];
        if(b.flight<-1 || b.hit<-1 || b.flight>=int(h.books) || b.hit>=int(h.books) || (b.flight<0 && b.hit<0) || !within(b.size,.01f,100))
            error=LoadError::BadReference;
        if(error==LoadError::None && i && d.bullets[i-1].id>=b.id)error=LoadError::BadSectionTable;
    }
    if(error!=LoadError::None){free(bytes);return error;}
    *out=d;return LoadError::None;
}
} // namespace ds::visuals
