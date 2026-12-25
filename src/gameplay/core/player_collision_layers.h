#pragma once
#include "player_collision_source.h"
#include "engine/assets/scene_file.h"
#include <cstring>

namespace ds::gameplay {
// Borrowed, map-local query admission. Does not alter shared geometry or NPC queries.
class PlayerCollisionLayers {
public:
    static constexpr unsigned kMaxParts=8;
    bool bind(const CollisionData* data,uint32_t map) {
        clear();
        if(!data || !data->data)return false;
        for(const auto& source:player_collision_source::kParts)if(source.map==map) {
            if((source.hit_filter!=11 && source.hit_filter!=19) || count_==kMaxParts){clear();return false;}
            unsigned found=0;uint16_t part=0;
            for(uint32_t p=0;p<data->part_count;++p)if(!std::strcmp(data->parts[p].name,source.name)) {
                ++found;part=uint16_t(p);
            }
            if(found!=1){clear();return false;}
            parts_[count_++]=part;
        }
        data_=data;return true;
    }
    // Whether a map collision part with this MSB hit filter blocks the player. The executable maps the
    // filter to a collision layer (RVA 0x3E29A0) and tests a 64x64 layer matrix (0x29D990, 0x29D7C0): the
    // player's layer 1 collides with the ordinary map layers 27/28 and with 31 (filter 22), and not with
    // water (9, 16), NPC-only (11, 19), or the zone, fall, exit and slide planes (12-15, 17, 20, 21, 23)
    // nor 18. Object parts store no filter (0) and stay solid.
    static constexpr bool solidForPlayer(unsigned filter) { return filter<=8 || filter==10 || filter==22; }
    // The same decision for every part, read from the hit filters stored in collision.dsc: for maps
    // outside the generated table.
    bool bindSourceFilters(const CollisionData* data) {
        clear();
        if(!data || !data->data)return false;
        for(uint32_t p=0;p<data->part_count;++p)
            count_+=!solidForPlayer(dsf::collPartSourceFilter(data->parts[p].flags));
        data_=data;by_filter_=true;return true;
    }
    // Whether the walls and floors borrowed from a neighbour map around a border count (they do, except when
    // MapSeams asks for this map's own floor).
    void setNeighbours(bool on){neighbours_=on;}
    void clear(){by_filter_=false;neighbours_=true;data_=nullptr;count_=0;}
    unsigned count()const{return count_;}
    bool accepts(uint32_t triangle)const {
        if(!data_ || triangle>=data_->triangle_count)return false;
        const auto part=data_->triangles[triangle].part;
        if(!neighbours_ && part<data_->part_count && (data_->parts[part].flags&(dsf::kCollPartNeighbour|dsf::kCollPartOtherZone)))return false;
        if(by_filter_)return part<data_->part_count && solidForPlayer(dsf::collPartSourceFilter(data_->parts[part].flags));
        for(unsigned i=0;i<count_;++i)if(parts_[i]==part)return false;
        return true;
    }
    static bool accept(uint32_t triangle,void* self) {
        return self && static_cast<const PlayerCollisionLayers*>(self)->accepts(triangle);
    }
    // Bullets fly on layer 36: what they do on landing asks for water (0x424620), and no other row of that matrix has it.
    // The map and water stop them; what holds characters only (11, 19, 22) and the zone, fall, exit and slide planes do not.
    static constexpr bool solidForBullets(unsigned filter) { return filter<=10; }
    // A map of the generated table keeps stopping them with everything it has.
    static bool acceptBullet(uint32_t triangle,void* self) {
        const auto* l=static_cast<const PlayerCollisionLayers*>(self);
        if(!l || !l->by_filter_ || triangle>=l->data_->triangle_count)return true;
        const auto part=l->data_->triangles[triangle].part;
        return part>=l->data_->part_count || solidForBullets(dsf::collPartSourceFilter(l->data_->parts[part].flags));
    }
private:
    const CollisionData* data_=nullptr;
    uint16_t parts_[kMaxParts]{};unsigned count_=0;
    bool by_filter_=false,neighbours_=true;
};
} // namespace ds::gameplay
