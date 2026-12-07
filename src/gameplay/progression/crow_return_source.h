#pragma once
#include <cstdint>
// Generated from original MSB and EMEVD by dsconv.gameplay.crow_return.
namespace ds::gameplay::crow_return_source {
struct Region { uint32_t map,entity; float x,y,z,yaw,width,height,depth; };
inline constexpr Region kNests[]={
    {1002,1022120,-43.360000610f,-31.350000381f,-101.129997253f,-0.000000000f,2.000000000f,1.000000000f,2.000000000f},
    {1801,1812001,2.670000076f,212.000000000f,96.180000305f,-0.000000000f,2.000000000f,2.000000000f,2.000000000f},
};
inline constexpr Region kDestinations[]={
    {1002,1022121,-43.560001373f,-30.850000381f,-100.849998474f,2.617993878f,0.100000001f,1.000000000f,0.100000001f},
    {1801,1812110,3.269999981f,209.839996338f,83.480003357f,-3.141592654f,0.100000001f,1.000000000f,0.100000001f},
};
}
