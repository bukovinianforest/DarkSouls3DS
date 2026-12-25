// The animation sets a character's effects switch between: rows of section STNC of encounters.dse (dsf::EncounterStance).
// One rule for enemies (Actor) and bosses (SourceBoss): everybody names a clip by its plain id, and the present set's own
// clip (set offset + id) stands for it where the model has one.
#pragma once
#include "engine/anim/character.h"
#include "engine/assets/dsm_format.h"
namespace ds::runtime {
struct AnimationSets {
    uint32_t variant_offset=~0u;          // of the present set; ~0: the NpcParam one
    const dsf::EncounterStance* stances=nullptr;
    uint32_t stance_count=0,stance=0;     // its sets, and the effect of the present one (0: NpcParam's own)
    int stance_clip=-1;                   // the clip and time its TAE effects were last read at
    float stance_time=0;

    const dsf::EncounterStance* set(uint32_t effect) const {
        for(uint32_t i=0;i<stance_count;++i)if(stances[i].effect==effect)return &stances[i];
        return nullptr;
    }
    // Takes the rows of `key` and the set it starts with. `own`: the NpcParam offset.
    void reset(uint32_t key,uint32_t own);
    // The set of one of its effects, 0: the NpcParam one. False: no effect of its sets.
    bool wear(uint32_t effect,uint32_t own);
    // What the clip has passed since the last call: the last effect of its sets that it gave (TAE 66, 67; 0: none), and
    // the parts it left drawn (TAE 233; -1: no word about them).
    struct Passed { uint32_t effect=0;int parts=-1; };
    Passed read(const CharacterData&,int clip,float time);
};
// The clip that stands for `base` in the set of this offset.
uint32_t setClip(const CharacterData&,uint32_t offset,uint32_t base);
} // namespace ds::runtime
