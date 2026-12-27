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
    if(id==0x000400000D53D500ULL)
        return {"sdmc:/3ds/DarkSouls3DS/titles/000400000D53D500/config.ini",bundled};
    return {shared,bundled};
}
// An installer whose own configuration reads the game's data from inside itself is complete: a config.ini an earlier
// build left on the SD card names other data and other settings, so it is not read at all.
constexpr bool bundledDataRoot(const char* data_root) {
    constexpr const char* inside="romfs:/";
    for(const char* p=inside;*p;++p,++data_root)if(*data_root!=*p)return false;
    return true;
}
}
