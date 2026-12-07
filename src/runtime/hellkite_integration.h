#pragma once
#include "actor_state.h"

namespace ds::runtime {
inline void cancelHellkiteAttacks(Actors& a) {
    a.hellkite_boss.cancelAttacks();
    if(a.hellkite_fire_swing>=0)a.combat.endSwing(a.hellkite_fire_swing);
    a.hellkite_fire_swing=-1;a.hellkite_fire.reset();a.hellkite_flame_count=0;
    a.hellkite_breath_started=false;
}
inline bool playHellkite(Actors& a,uint32_t clip,bool loop=false) {
    if(!a.hellkite_boss.playClip(clip,loop,0))return false;
    a.hellkite_previous_time=-1;a.hellkite_breath_started=false;return true;
}
// Receiving and the frame lifecycle share cancellation and the source reaction.
// Committing defeat here precedes the runtime's simultaneous player-death latch.
inline uint32_t resolveHellkiteDamage(Actors& a,gameplay::ProgressionState& p) {
    const uint32_t clip=a.hellkite_battle.resolve(p);if(!clip)return 0;
    cancelHellkiteAttacks(a);a.hellkite_perch.reset();a.hellkite_command={};
    a.hellkite_boss.setAttacksEnabled(false);
    a.hellkite_boss.setHittable(a.hellkite_battle.alive());
    playHellkite(a,clip);return clip;
}
inline void applyHellkiteTailMask(Actors& a) {
    // Preserve NpcParam's other display bits. Bit31 marks an explicit mask
    // (CharacterWorld's zero means all meshes, not an empty source mask).
    uint32_t mask=1u<<31;
    if(const auto* data=a.hellkite_boss.data())for(unsigned i=0;i<data->instance_count;++i)
        if(data->instances[i].entity_id==int(gameplay::hellkite_source::kEntity))mask|=data->instances[i].reserved;
    a.world.setDisplayMask(a.hellkite_actor,mask&~1u);
    a.hellkite_boss.setBodyPartMask(~gameplay::hellkite_source::kTailVolumes);
}
}
