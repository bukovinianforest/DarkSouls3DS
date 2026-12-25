// Generated from original MoveParam and pinned native_resources. Do not edit.
#pragma once
#include <cstdint>
namespace ds::gameplay::locomotion_source {
// weight: the class of the load, plus kDeepWater while wading, plus kWalkOnly in a disguise. -1: no such movement.
constexpr unsigned kDeepWater=10,kWalkOnly=20;
struct Family { unsigned weight,row; int walk[4],dash[4],sprint; };
constexpr Family kFamilies[]={
    {1,0,{200,201,202,203},{500,501,502,503},510},
    {2,5,{300,301,302,303},{550,551,552,553},760},
    {3,10,{310,311,312,313},{560,561,562,563},770},
    {4,15,{310,311,312,313},{-1,-1,-1,-1},-1},
    {11,40,{300,301,302,303},{-1,-1,-1,-1},550},
    {12,45,{310,311,312,313},{-1,-1,-1,-1},560},
    {13,50,{310,311,312,313},{-1,-1,-1,-1},560},
    {14,55,{310,311,312,313},{-1,-1,-1,-1},-1},
    {21,20,{200,201,202,203},{-1,-1,-1,-1},-1},
    {22,25,{300,301,302,303},{-1,-1,-1,-1},-1},
    {23,30,{310,311,312,313},{-1,-1,-1,-1},-1},
    {24,35,{310,311,312,313},{-1,-1,-1,-1},-1},
};
constexpr float kDashThreshold=0.970000029f;
constexpr float kDashHysteresis=0.010000000f;
constexpr float kSprintInterval=0.100000001f;
constexpr uint32_t kRequiredClips[]={200,201,202,203,300,301,302,303,310,311,312,313,500,501,502,503,550,551,552,553,560,561,562,563,510,760,770,100200,100201,100202,100203,100300,100301,100302,100303,100310,100311,100312,100313,100500,100501,100502,100503,100550,100551,100552,100553,100560,100561,100562,100563,100510,100760,100770};
inline bool additionalClip(uint32_t id) {
    const auto local=id%100000u;
    if((local>=200 && local<=203) || local==500)return false;
    for(auto clip:kRequiredClips)if(id==clip)return true;
    return false;
}
} // namespace ds::gameplay::locomotion_source
