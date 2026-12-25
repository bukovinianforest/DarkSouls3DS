#pragma once
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "engine/assets/scene_file.h"
#include "engine/core/crc32.h"
#include "engine/core/finite.h"
#include "gameplay/core/world_collision.h"
#include "gameplay/core/player_collision_layers.h"
#include "gameplay/progression/world_maps.h"
#include "runtime/player_session.h"
namespace ds::runtime {
// Walking from one map into its neighbour, from the map's own seams.dsw (dsm_format.h). The floors of two maps meet
// edge to edge in one coordinate system. The original keeps both maps loaded there; here each map's collision.dsc
// carries the neighbour's walls and floor around the border (kCollPartNeighbour), so the player never leaves solid
// ground. While this map's own floor holds the feet nothing happens; a step beyond it, on the neighbour's floor, the
// neighbour takes the player over. The way back is the neighbour's own file, so the maps cannot bounce: each keeps
// the player on every floor they share, and a step beyond.
class MapSeams {
public:
    static constexpr float kAbove=PlayerSession::kArriveAbove,kBelow=PlayerSession::kArriveBelow;
    static constexpr float kBeyond=.8f;           // from the last own floor, so a stop on the line changes nothing
    MapSeams()=default;
    ~MapSeams() { unload(); }
    MapSeams(const MapSeams&)=delete;
    MapSeams& operator=(const MapSeams&)=delete;

    // FileNotFound: a map without neighbours, or data from before this file existed.
    LoadError load(const char* path) {
        unload();
        FILE* f=path?std::fopen(path,"rb"):nullptr;
        if(!f)return LoadError::FileNotFound;
        std::fseek(f,0,SEEK_END);const long size=std::ftell(f);std::fseek(f,0,SEEK_SET);
        LoadError e=LoadError::None;
        if(size<long(sizeof(dsf::FileHeader)) || size>long(kMaxFile))e=LoadError::Truncated;
        else if(!(file_=static_cast<uint8_t*>(std::malloc(size_t(size)))))e=LoadError::OutOfMemory;
        else if(std::fread(file_,1,size_t(size),f)!=size_t(size))e=LoadError::ReadFailed;
        std::fclose(f);
        if(e==LoadError::None)e=bind(uint32_t(size));
        if(e!=LoadError::None)unload();
        return e;
    }
    void unload() { std::free(file_);file_=nullptr;seams_=nullptr;triangles_=nullptr;count_=triangle_count_=0;anchored_=false; }
    uint32_t count() const { return count_; }
    // The borders to these maps (world_maps::bit) are closed: update() names no neighbour there and stopped() holds from
    // the first step beyond the own floor.
    void close(uint32_t maps) { closed_=maps; }
    bool stopped() const { return stopped_; }     // of the last update: put the player back to anchor()
    uint32_t triangleCount() const { return triangle_count_; }

    // Once per gameplay frame. Returns the seam whose neighbour now holds the player, or null.
    // `layers` is the filter bound to `collision`: it leaves the borrowed parts out while the own floor is asked for.
    const dsf::MapSeam* update(const Vec3& feet,const gameplay::WorldCollision& collision,gameplay::PlayerCollisionLayers* layers=nullptr) {
        near_=stopped_=false;
        for(uint32_t i=0;i<count_ && !near_;++i)near_=inside(seams_[i],feet);
        if(!near_)return nullptr;
        gameplay::SurfaceHit floor;
        if(layers)layers->setNeighbours(false);
        const bool own=collision.ground(feet+Vec3(0,kAbove,0),kAbove+kBelow,&floor);
        if(layers)layers->setNeighbours(true);
        if(own) {
            if(floor.normal.y>=.65f){anchor_=feet;anchored_=true;}
            return nullptr;
        }
        const dsf::MapSeam* held=nullptr;
        for(uint32_t i=0;i<count_ && !held;++i)if(inside(seams_[i],feet) && holds(seams_[i],feet))held=&seams_[i];
        if(held && (closed_&gameplay::world_maps::bit(held->map))){stopped_=anchored_;return nullptr;}
        if(held && (!anchored_ || length(feet-anchor_)>=kBeyond))return held;
        return nullptr;
    }
    bool near() const { return near_; }          // of the last update: the feet are around some seam
    bool anchored() const { return anchored_; }  // this map held the feet near a seam
    const Vec3& anchor() const { return anchor_; } // the last such place, where a failed change returns the player

private:
    static constexpr uint32_t kMaxFile=256u<<10,kMaxSeams=64;
    static bool inside(const dsf::MapSeam& s,const Vec3& p) {
        return p.x>=s.lo[0] && p.x<=s.hi[0] && p.y>=s.lo[1] && p.y<=s.hi[1] && p.z>=s.lo[2] && p.z<=s.hi[2];
    }
    bool holds(const dsf::MapSeam& s,const Vec3& p) const {
        for(uint32_t i=0;i<s.count;++i) {
            const auto& t=triangles_[s.first+i];
            const float abx=t.b[0]-t.a[0],abz=t.b[2]-t.a[2],acx=t.c[0]-t.a[0],acz=t.c[2]-t.a[2];
            const float det=abx*acz-acx*abz;
            if(std::fabs(det)<1e-9f)continue;
            const float px=p.x-t.a[0],pz=p.z-t.a[2];
            const float u=(px*acz-acx*pz)/det,v=(abx*pz-px*abz)/det;
            if(u<0 || v<0 || u+v>1)continue;
            const float y=t.a[1]+u*(t.b[1]-t.a[1])+v*(t.c[1]-t.a[1]);
            if(y<=p.y+kAbove && y>=p.y-kBelow)return true;
        }
        return false;
    }
    template<class T> bool rows(const dsf::FileHeader& h,uint32_t type,const T** out,uint32_t* n) const {
        const auto* table=reinterpret_cast<const dsf::SectionEntry*>(file_+h.section_table_offset);
        for(uint32_t i=0;i<h.section_count;++i) {
            const auto& s=table[i];
            if(s.type!=type)continue;
            if(s.offset%4 || uint64_t(s.count)*sizeof(T)!=s.size || uint64_t(s.offset)+s.size>h.meta_end)return false;
            *out=reinterpret_cast<const T*>(file_+s.offset);*n=s.count;return true;
        }
        return false;
    }
    LoadError bind(uint32_t size) {
        const auto& h=*reinterpret_cast<const dsf::FileHeader*>(file_);
        if(h.magic!=dsf::kSeamMagic)return LoadError::BadMagic;
        if(h.version!=dsf::kSeamVersion)return LoadError::BadVersion;
        if(h.file_size!=size || h.header_size!=sizeof(h) || h.section_table_offset!=sizeof(h) || h.meta_end>size)return LoadError::Truncated;
        if(h.section_count>64 || sizeof(h)+h.section_count*sizeof(dsf::SectionEntry)>h.meta_end)return LoadError::BadSectionTable;
        if(crc32(file_+sizeof(h),h.meta_end-sizeof(h))!=h.meta_crc32)return LoadError::CrcMismatch;
        if(!rows(h,dsf::kSecSeams,&seams_,&count_) || !rows(h,dsf::kSecSeamTriangles,&triangles_,&triangle_count_))return LoadError::MissingSection;
        if(count_>kMaxSeams)return LoadError::BadReference;
        for(uint32_t i=0;i<count_;++i) {
            const auto& s=seams_[i];
            if(s.first>triangle_count_ || s.count>triangle_count_-s.first)return LoadError::BadReference;
            for(int k=0;k<3;++k)if(!ds::isFinite(s.lo[k]) || !ds::isFinite(s.hi[k]))return LoadError::BadReference;
        }
        for(uint32_t i=0;i<triangle_count_;++i)
            for(int k=0;k<3;++k)if(!ds::isFinite(triangles_[i].a[k]) || !ds::isFinite(triangles_[i].b[k]) || !ds::isFinite(triangles_[i].c[k]))
                return LoadError::BadReference;
        return LoadError::None;
    }
    uint8_t* file_=nullptr;
    const dsf::MapSeam* seams_=nullptr;
    const dsf::SeamTriangle* triangles_=nullptr;
    uint32_t count_=0,triangle_count_=0;
    Vec3 anchor_{};
    bool anchored_=false,near_=false,stopped_=false;
    uint32_t closed_=0;
};
} // namespace ds::runtime
