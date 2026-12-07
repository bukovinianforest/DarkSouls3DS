#include "original_ai_data.h"
#include "engine/assets/scene_file.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace ds::gameplay {
namespace {
uint32_t u32(const uint8_t* p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
bool named(const char* name,size_t n){return name[0]&&std::memchr(name,0,n);}
bool finite(const float* p,size_t n){for(size_t i=0;i<n;++i)if(!std::isfinite(p[i]))return false;return true;}
}
void OriginalAiData::shutdown(){std::free(thinks_);std::free(bindings_);std::free(regions_);thinks_=nullptr;bindings_=nullptr;regions_=nullptr;think_count_=binding_count_=region_count_=0;}
bool OriginalAiData::load(const char* path,const char* map) {
    shutdown();error_[0]=0;FILE* file=path?std::fopen(path,"rb"):nullptr;
    auto fail=[&](const char* message){std::snprintf(error_,sizeof(error_),"%s",message);if(file)std::fclose(file);shutdown();return false;};
    if(!file||!map)return fail("AI profile file/map missing");
    const uint32_t endian=1;if(*reinterpret_cast<const uint8_t*>(&endian)!=1)return fail("DSAP requires little-endian host");
    uint8_t h[64];if(std::fread(h,1,64,file)!=64||std::memcmp(h,"DSAP",4)||u32(h+4)!=1||u32(h+8)!=64)return fail("DSAP header/version invalid");
    const uint32_t size=u32(h+12),nt=u32(h+16),nb=u32(h+20),nr=u32(h+24);
    const uint64_t bo=64+uint64_t(nt)*148,ro=bo+uint64_t(nb)*192,end=ro+uint64_t(nr)*104;
    if(nt>4096||nb>16384||nr>32768||end!=size||u32(h+28)!=64||u32(h+32)!=bo||u32(h+36)!=ro||
       u32(h+40)!=148||u32(h+44)!=192||u32(h+48)!=104||u32(h+56)||u32(h+60))return fail("DSAP bounds/strides invalid");
    if(std::fseek(file,0,SEEK_END)||std::ftell(file)!=long(size)||std::fseek(file,64,SEEK_SET))return fail("DSAP size mismatch");
    uint8_t bytes[4096];uint32_t crc=0;
    for(uint32_t left=size-64;left;) {
        const uint32_t n=left<sizeof(bytes)?left:sizeof(bytes);
        if(std::fread(bytes,1,n,file)!=n)return fail("DSAP truncated");
        crc=ds::crc32(bytes,n,crc);left-=n;
    }
    if(crc!=u32(h+52))return fail("DSAP checksum mismatch");
    thinks_=static_cast<OriginalThink*>(std::malloc(size_t(nt)*sizeof(OriginalThink)));
    bindings_=static_cast<OriginalBinding*>(std::malloc(size_t(nb)*sizeof(OriginalBinding)));
    regions_=static_cast<OriginalRegion*>(std::malloc(size_t(nr)*sizeof(OriginalRegion)));
    if((nt&&!thinks_)||(nb&&!bindings_)||(nr&&!regions_))return fail("DSAP allocation failed");
    if(std::fseek(file,64,SEEK_SET)||std::fread(thinks_,sizeof(OriginalThink),nt,file)!=nt)return fail("DSAP think data truncated");
    think_count_=nt;
    for(uint32_t i=0;i<nt;++i)if(!finite(thinks_[i].distance,4)||!finite(thinks_[i].excel,23)||!finite(thinks_[i].sense,6)||(i&&thinks_[i-1].id>=thinks_[i].id))return fail("DSAP think values/order invalid");
    for(uint32_t i=0;i<nb;++i) {
        OriginalBinding b;
        if(std::fread(&b,1,sizeof(b),file)!=sizeof(b)||!named(b.map,32)||!named(b.part,32)||!named(b.model,16)||!finite(b.position,3)||
           !std::isfinite(b.hp)||!std::isfinite(b.stamina)||!std::isfinite(b.radius)||!std::isfinite(b.height)||!std::isfinite(b.yaw))return fail("DSAP binding invalid");
        if(!std::strcmp(map,b.map))bindings_[binding_count_++]=b;
    }
    for(uint32_t i=0;i<nr;++i) {
        OriginalRegion r;
        if(std::fread(&r,1,sizeof(r),file)!=sizeof(r)||!named(r.map,32)||r.shape>5||!finite(r.position,3)||!finite(r.inverse,9)||
           !std::isfinite(r.radius)||!std::isfinite(r.width)||!std::isfinite(r.depth)||!std::isfinite(r.height)||
           r.radius<0||r.width<0||r.depth<0||r.height<0)return fail("DSAP region invalid");
        // Proper inverse rotation (reflection included), independent of region-local yaw.
        for(unsigned axis=0;axis<3;++axis) {
            Vec3 a(r.inverse[axis*3],r.inverse[axis*3+1],r.inverse[axis*3+2]);
            if(std::fabs(dot(a,a)-1)>0.002f)return fail("DSAP region basis invalid");
            for(unsigned other=0;other<axis;++other) {
                Vec3 b(r.inverse[other*3],r.inverse[other*3+1],r.inverse[other*3+2]);
                if(std::fabs(dot(a,b))>0.002f)return fail("DSAP region basis not orthogonal");
            }
        }
        if(!std::strcmp(map,r.map))regions_[region_count_++]=r;
    }
    std::fclose(file);file=nullptr;
    if(binding_count_) {auto* p=static_cast<OriginalBinding*>(std::realloc(bindings_,binding_count_*sizeof(OriginalBinding)));if(p)bindings_=p;}
    else {std::free(bindings_);bindings_=nullptr;}
    if(region_count_) {auto* p=static_cast<OriginalRegion*>(std::realloc(regions_,region_count_*sizeof(OriginalRegion)));if(p)regions_=p;}
    else {std::free(regions_);regions_=nullptr;}
    return true;
}
const OriginalThink* OriginalAiData::think(uint32_t id)const {
    uint32_t lo=0,hi=think_count_;while(lo<hi){const uint32_t m=lo+(hi-lo)/2;if(thinks_[m].id<id)lo=m+1;else hi=m;}
    return lo<think_count_&&thinks_[lo].id==id?thinks_+lo:nullptr;
}
const OriginalBinding* OriginalAiData::binding(uint32_t entity)const {if(!entity||entity==0xffffffffu)return nullptr;for(uint32_t i=0;i<binding_count_;++i)if(bindings_[i].entity==entity)return bindings_+i;return nullptr;}
const OriginalBinding* OriginalAiData::bindingByPart(const char* part)const {if(!part)return nullptr;for(uint32_t i=0;i<binding_count_;++i)if(!std::strcmp(bindings_[i].part,part))return bindings_+i;return nullptr;}
const OriginalThink* OriginalAiData::thinkByGoal(uint32_t goal)const {for(uint32_t i=0;i<think_count_;++i)if(thinks_[i].goal==goal)return thinks_+i;return nullptr;}
const OriginalBinding* OriginalAiData::bindingByGoal(uint32_t goal)const {for(uint32_t i=0;i<binding_count_;++i)if(bindings_[i].goal==goal)return bindings_+i;return nullptr;}
const OriginalRegion* OriginalAiData::region(uint32_t id)const {for(uint32_t i=0;i<region_count_;++i)if(regions_[i].id==id)return regions_+i;return nullptr;}
bool OriginalAiData::point(uint32_t id,Vec3& out)const {const auto* r=region(id);if(!r)return false;out=Vec3(r->position[0],r->position[1],r->position[2]);return true;}
bool OriginalAiData::contains(uint32_t id,Vec3 world,bool& inside)const {
    const auto* r=region(id);if(!r||!std::isfinite(world.x)||!std::isfinite(world.y)||!std::isfinite(world.z))return false;
    const Vec3 d=world-Vec3(r->position[0],r->position[1],r->position[2]);
    const Vec3 p(dot(d,Vec3(r->inverse[0],r->inverse[1],r->inverse[2])),dot(d,Vec3(r->inverse[3],r->inverse[4],r->inverse[5])),dot(d,Vec3(r->inverse[6],r->inverse[7],r->inverse[8])));
    inside=false;
    switch(r->shape) {
        case 0: return false; // source Point has no supported volume; still valid as a destination
        case 1: return false; // no guessed vertical extent for a 2D Circle
        case 2: inside=dot(p,p)<=r->radius*r->radius;break;
        case 3: inside=p.x*p.x+p.z*p.z<=r->radius*r->radius && p.y>=0 && p.y<=r->height;break;
        case 4: return false; // no guessed vertical extent for a 2D Rect
        case 5: inside=std::fabs(p.x)<=r->width*0.5f&&std::fabs(p.z)<=r->depth*0.5f&&p.y>=0&&p.y<=r->height;break;
    }
    return true;
}
}
