#pragma once
#include "actor_state.h"
#include "gameplay/boss/asylum_demon_runtime.h"

// Bell Gargoyle tail cut, shared by the combat path (actor_combat.cpp) and BurgModule
// (maps/bell_gargoyles.cpp). The gargoyle version of hellkite_integration.h's tail mask.
namespace ds::runtime {
// 535000_battle reads GetPartsDmg(PARTS_IDX_TAIL = 0): the one known part, broken after the cut.
inline uint8_t gargoyleBrokenParts(const Actors::BellGargoyle& g) { return g.tail.cut() ? 1 : 0; }

// The default display mask of gargoyle i: its MSB part's NpcParam modelDispMask (the converter's
// instance `reserved`, NpcParam 535000: bits 0 and 1) with bit31 marking an explicit mask.
inline uint32_t gargoyleDisplayMask(const Actors& a, unsigned i) {
    uint32_t mask = 1u << 31;
    const uint32_t entity = i ? gameplay::bell_gargoyle_source::kSecond : gameplay::bell_gargoyle_source::kFirst;
    if (const auto* data = a.gargoyles[i].boss.data())
        for (unsigned k = 0; k < data->instance_count; ++k)
            if (data->instances[k].entity_id == int(entity)) mask |= data->instances[k].reserved;
    return mask;
}

// EMEVD 11015397 after the cut and on every load with its flag: SetDisplayMask(bit 0, Off) and
// SetCollisionMask(bit 1, Off), i.e. the tail mesh and the partsHitMaskNo 1 volumes (kTailVolumes) go.
inline void applyGargoyleTailMask(Actors& a) {
    auto& g = a.gargoyles[0];
    if (!g.boss.active()) return;
    a.world.setDisplayMask(g.boss.handle(), gargoyleDisplayMask(a, 0) & ~1u);
    g.boss.setBodyPartMask(~gameplay::bell_gargoyle_source::kTailVolumes);
}

// EMEVD 11015398: 1010801 has collision bits 1 and 2 off from its first frame (kSecondMasked); its tail is
// never cut.
inline void applyGargoyleSecondMask(Actors& a) {
    a.gargoyles[1].boss.setBodyPartMask(~gameplay::bell_gargoyle_source::kSecondMasked);
}

// A player hit on gargoyle i with `damage` (defended source damage) on source body `volume`
// (BossActor::bodyPartSource, -1 unknown). 1010800's NPC part exists once its event passed flag 11015392
// (the first AI); a tail-volume hit then goes through the part (kTailPart corrections). True when the hit
// starts the gargoyle's death.
inline bool receiveGargoyleHit(Actors& a, unsigned i, float damage, int volume) {
    auto& g = a.gargoyles[i];
    const bool part = i == 0 && a.gargoyle_encounter.firstAi() && g.controller.hp() > 0;
    const float body = part ? g.tail.receive(damage, volume) : damage;
    return applyPlayerDamageToAsylumDemon(g.controller, g.boss, body);
}
}  // namespace ds::runtime
