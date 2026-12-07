#include "original_ai_world.h"
#include <cmath>
#include <cstring>
namespace ds::gameplay {
bool OriginalAiWorld::query(void* ptr,OriginalAiCall& call) {
    if(!ptr||!call.method||std::strcmp(call.method,"IsOnNearMeshByPos"))return false;
    auto& w=*static_cast<OriginalAiWorld*>(ptr);
    if(!w.nav||!w.nav->valid()||call.count!=3)return false;
    for(int i=0;i<3;++i)if(call.args[i].type!=OriginalAiValue::Type::Number||!std::isfinite(call.args[i].number))return false;
    const double target=call.args[0].number,dir=call.args[1].number,distance=call.args[2].number;
    if((target!=-1&&target!=0)||dir<0||dir>4||dir!=std::floor(dir)||distance<0||distance>100)return false;
    const Vec3 feet=target==-1?w.feet:w.player;const float yaw=target==-1?w.yaw:w.player_yaw;
    if(!std::isfinite(feet.x)||!std::isfinite(feet.y)||!std::isfinite(feet.z)||!std::isfinite(yaw))return false;
    const float angle=yaw+(dir==2?3.14159265359f:dir==3?-1.57079632679f:dir==4?1.57079632679f:0);
    const Vec3 destination=feet+Vec3(std::sin(angle),0,std::cos(angle))*float(distance);
    NavFilter f;f.allow_ladder=f.allow_drop=f.allow_unknown=false;
    NavPoint start,goal;NavRaycastHit hit;
    // Conservative port contract: on the same walkable floor and a continuous walk-only segment.
    // No expanded vertical tolerance, nearest-floor fallback, A*, or collision bypass.
    const bool supported=w.nav->projectPoint(feet,1,1.5f,f,&start)&&
        w.nav->projectPoint(destination,1,1.5f,f,&goal)&&w.nav->component(start.poly)==w.nav->component(goal.poly)&&
        w.nav->raycast(start,goal.pos,f,&hit,64)&&hit.reached;
    call.result.type=OriginalAiValue::Type::Boolean;call.result.number=supported?1:0;return true;
}
}
