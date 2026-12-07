#pragma once
#include "engine/math3d.h"
#include <cstdint>
namespace ds::gameplay {
struct OriginalThink {
    uint32_t id,logic,goal,excel_mask;
    float distance[4],excel[23],sense[6];
};
struct OriginalBinding {
    char map[32],part[32],model[16];
    uint32_t entity,npc,think,goal,logic,initial,animation_offset,team;
    float hp,stamina,radius,height,position[3],yaw;
    int32_t effects[8],weapon_right,weapon_left,category_right,category_left;
};
struct OriginalRegion {
    char map[32];uint32_t id,shape;
    float position[3],inverse[9],radius,width,depth,height;
};
static_assert(sizeof(OriginalThink)==148 && sizeof(OriginalBinding)==192 && sizeof(OriginalRegion)==104,"DSAP layouts");
class OriginalAiData {
public:
    ~OriginalAiData(){shutdown();}
    OriginalAiData()=default;
    OriginalAiData(const OriginalAiData&)=delete;
    OriginalAiData& operator=(const OriginalAiData&)=delete;
    bool load(const char* path,const char* map);
    void shutdown();
    const OriginalThink* think(uint32_t id)const;
    const OriginalThink* thinkByGoal(uint32_t goal)const;
    const OriginalBinding* binding(uint32_t entity)const;
    const OriginalBinding* bindingByPart(const char* part)const;
    const OriginalBinding* bindingByGoal(uint32_t goal)const;
    bool point(uint32_t region,Vec3& out)const;
    bool contains(uint32_t region,Vec3 world,bool& inside)const;
    uint32_t bindingCount()const{return binding_count_;}
    uint32_t regionCount()const{return region_count_;}
    const char* error()const{return error_;}
private:
    const OriginalRegion* region(uint32_t id)const;
    OriginalThink* thinks_=nullptr;OriginalBinding* bindings_=nullptr;OriginalRegion* regions_=nullptr;
    uint32_t think_count_=0,binding_count_=0,region_count_=0;
    char error_[128]{};
};
}
