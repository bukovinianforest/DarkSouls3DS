#pragma once
#include "engine/math3d.h"
#include "gameplay/progression/burg_source_tables.h"
#include "gameplay/progression/world_maps.h"
#include <cmath>
namespace ds::gameplay {
// Development HID only, from the accepted source HKX aperture and normal.
// MapManager owns every transition/placement; this state is never serialized.
class SeamResidencyInput {
public:
    struct Input {Vec3 direction{};bool exit=false;};
    Input tick(float dt,uint32_t map,Vec3 feet,bool alive) {
        Input out;
        if(!std::isfinite(dt)||dt<0||dt>.25f || !std::isfinite(feet.x)||!std::isfinite(feet.y)||!std::isfinite(feet.z) || !alive ||
           (map!=world_maps::Firelink && map!=world_maps::Burg)){failed_=true;out.exit=true;return out;}
        elapsed_+=dt;dwell_+=dt;
        if(!map_){map_=map;target_=map==world_maps::Burg?world_maps::Firelink:world_maps::Burg;}
        else if(map!=map_){if(map!=target_)failed_=true;map_=map;++crossings_;dwell_=0;}
        if(elapsed_>180 || failed_){failed_=true;out.exit=true;return out;}
        const Vec3 center=(vec3(burg_source::kSeamA)+vec3(burg_source::kSeamB))*.5f;
        const Vec3 normal=vec3(burg_source::kIntoBurg);
        const float side=dot(feet-center,normal),wanted=target_==world_maps::Burg?2.6f:-2.6f;
        if(map==target_ && std::fabs(side-wanted)<.2f){
            if(crossings_>=6){complete_=true;out.exit=true;return out;}
            if(dwell_>5){target_=map==world_maps::Burg?world_maps::Firelink:world_maps::Burg;dwell_=0;}
            return out;
        }
        if(dwell_<2)return out;
        Vec3 gap=center+normal*wanted-feet;gap.y=0;
        if(length(gap)>.1f)out.direction=normalize(gap);
        return out;
    }
    uint32_t crossings()const{return crossings_;}
    bool complete()const{return complete_;}
    bool failed()const{return failed_;}
private:
    uint32_t map_=0,target_=0,crossings_=0;float elapsed_=0,dwell_=0;bool complete_=false,failed_=false;
};
}
