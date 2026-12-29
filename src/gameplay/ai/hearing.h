#pragma once
#include "hearing_source_tables.h"
#include "engine/math3d.h"
#include <cmath>

namespace ds::gameplay {
// The noise the player's animation makes for enemies (TAE 229) and who hears it. docs/HEARING.md holds the native rules.
// Not reproduced: the floor's aiVolumeRate and noises of other characters or of blows (their sources are not reviewed).
struct PlayerNoise {
    Vec3 position{};
    float range=0,life=0;
    // `clip`, `time`: what the player plays now; loudness: CombatSettings::noise.
    void update(uint32_t clip,float time,const Vec3& at,float loudness,float dt) {
        using namespace hearing_source;
        life-=dt;
        range=life>0?range*std::pow(kDecay,dt*60):0; // the native manager's tick is taken as 1/60 s (HYPOTHESIS)
        const Clip* row=find(clip%10000);
        if(!row || time<row->start || time>=row->end+dt)return;
        const float now=kTypes[row->type].range*loudness;
        // Port policy for one maker of noise: a louder one stays until it has faded.
        if(now<=0 || now<range)return;
        position=at;range=now;life=kTypes[row->type].life;
    }
    void clear(){range=life=0;}
    static const hearing_source::Clip* find(uint32_t clip) {
        for(const auto& c:hearing_source::kClips)if(c.clip==clip)return &c;
        return nullptr;
    }
};
// Metres within which an enemy finds its target without seeing it, 0 for most of them.
inline float noseReach(uint32_t think) {
    for(const auto& n:hearing_source::kNoses)if(n.think==think)return float(n.reach);
    return 0;
}
inline const hearing_source::Listener* listener(uint32_t think) {
    using namespace hearing_source;
    unsigned lo=0,hi=sizeof(kListeners)/sizeof(kListeners[0]);
    while(lo<hi){const unsigned mid=(lo+hi)/2;if(kListeners[mid].think==think)return &kListeners[mid];if(kListeners[mid].think<think)lo=mid+1;else hi=mid;}
    return nullptr;
}
// Native 0x621410 for the angles 90/180: a sphere, no walls. The gap is between the bodies.
inline bool hears(const hearing_source::Listener& l,const Vec3& feet,float own_radius,const PlayerNoise& noise,float noise_radius) {
    const float range=noise.range-float(l.cut);
    return noise.life>0 && range>0 && length(noise.position-feet)-own_radius-noise_radius<range+float(l.ear)*.01f;
}
// The skull reaches as far as noise type 9, Aural Decoy as type 10 (native 0x6264A0, 0x626520): each lasts as long as its
// bullet lies. Undead Rapport is taken to work on those whom the skull draws (HYPOTHESIS: the same flag of their rows).
constexpr unsigned kSkullNoise=9,kDecoyNoise=10;
inline bool lured(uint32_t npc) {
    using namespace hearing_source;
    unsigned lo=0,hi=sizeof(kLured)/sizeof(kLured[0]);
    while(lo<hi){const unsigned mid=(lo+hi)/2;if(kLured[mid]==npc/100)return true;if(kLured[mid]<npc/100)lo=mid+1;else hi=mid;}
    return false;
}
} // namespace ds::gameplay
