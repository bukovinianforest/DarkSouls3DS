#pragma once
#include <cstdint>
namespace ds::ui {
struct TitleConfigurationPaths {const char* first;const char* second;};
// No filesystem or platform dependency. Verified standalone title IDs; no change to the runner's
// existing D100/D200/D300/global override contract. Failure to identify prefers bundled config.
constexpr TitleConfigurationPaths titleConfigurationPaths(uint64_t id,bool identified) {
    constexpr const char* bundled="romfs:/config.ini";
    constexpr const char* shared="sdmc:/3ds/DarkSouls3DS/config.ini";
    if(!identified)return {bundled,shared};
    if(id==0x000400000D53E100ULL)
        return {"sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/renderlab/config.ini",bundled};
    if(id==0x000400000D53D400ULL)
        return {"sdmc:/3ds/DarkSouls3DS/titles/000400000D53D400/config.ini",bundled};
    if(id==0x000400000D53D500ULL)
        return {"sdmc:/3ds/DarkSouls3DS/titles/000400000D53D500/config.ini",bundled};
    return {shared,bundled};
}
}
