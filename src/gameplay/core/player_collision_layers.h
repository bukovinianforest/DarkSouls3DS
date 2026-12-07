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
    void clear(){data_=nullptr;count_=0;}
    unsigned count()const{return count_;}
    bool accepts(uint32_t triangle)const {
        if(!data_ || triangle>=data_->triangle_count)return false;
        const auto part=data_->triangles[triangle].part;
        for(unsigned i=0;i<count_;++i)if(parts_[i]==part)return false;
        return true;
    }
    static bool accept(uint32_t triangle,void* self) {
        return self && static_cast<const PlayerCollisionLayers*>(self)->accepts(triangle);
    }
private:
    const CollisionData* data_=nullptr;
    uint16_t parts_[kMaxParts]{};unsigned count_=0;
};
} // namespace ds::gameplay
