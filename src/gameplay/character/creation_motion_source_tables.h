#pragma once
#include <cstdint>
// Source-resolved dagger, curved-sword and Target Shield clips.
// Numeric resource admission only: all original frames/events remain in the DSA.
namespace ds::gameplay::creation_motion_source {
inline constexpr uint32_t kAdditionalClips[]={
    203000,203001,203002,203100,203201,203400,203500,203600,
    203800,203801,203810,203900,204000,204001,204002,204100,
    204500,204600,204800,204801,204810,204900,283000,283001,
    283002,283100,283300,283301,283500,283600,283800,283801,
    283810,283900,284000,284001,284002,284100,284300,284301,
    284310,284500,284600,284800,284801,284810,284900,723300,
    723301,724300,724301,724310,915100,
};
inline constexpr bool additionalClip(uint32_t id) {
    for(auto clip:kAdditionalClips)if(id==clip)return true;
    return false;
}
}
