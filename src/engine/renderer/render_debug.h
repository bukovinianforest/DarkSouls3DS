#pragma once
#include <cstdint>

namespace ds {
enum class RenderDebugMode : uint8_t { Normal, Unlit, MaterialIds, DrawGroups };
struct RenderDebugSettings {
    RenderDebugMode mode=RenderDebugMode::Normal;
    bool no_cull=false,no_fog=false,no_lightmap=false;
};
// Bright, stable labels; alpha stays in the original material path.
inline uint32_t renderDebugColor(uint32_t id) {
    uint32_t h=(id+1u)*0x9e3779b9u;h^=h>>16;h*=0x85ebca6bu;h^=h>>13;
    return (64u+(h&127u))|((64u+((h>>8)&127u))<<8)|((64u+((h>>16)&127u))<<16)|0xff000000u;
}
} // namespace ds
