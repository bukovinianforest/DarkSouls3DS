#pragma once
#include "bell_gargoyle_source_tables.h"
#include "gameplay/combat/area_strength.h"
#include "engine/core/finite.h"

namespace ds::gameplay {
// The part's health takes the area's strength like the body's (native 0x406B70; the same rate for both gargoyles).
inline constexpr PartDamageProfile kGargoyleTailPart{area_strength::health(bell_gargoyle_source::kTailPart.health,535000),
    bell_gargoyle_source::kTailPart.damage_correction,bell_gargoyle_source::kTailPart.body_damage_correction};
// The tail of Bell Gargoyle 1010800 as an NPC part (EMEVD 11015397 slot 0: CreateNPCPart part_health 65,
// damage_correction 1, body_damage_correction 1 = bell_gargoyle_source::kTailPart). Damage on a tail volume
// (a body whose RagdollParam partsHitMaskNo is 1, bell_gargoyle_source::kTailVolumes) goes to the part and,
// through body_damage_correction, to the body; any other volume hits the body unchanged. The part is cut
// once its HP reaches 0 (IfCharacterPartHealthComparison <= 0); the caller admits the cut only while the
// gargoyle lives (the event returns when its health ratio is <= 0) and then calls finish().
// Pure rule, like HellkiteBattle's tail part; the caller owns the event flag, the clips and the award.
struct GargoyleTail {
    void reset(bool cut, const PartDamageProfile& profile = kGargoyleTailPart) {
        part_.reset(profile, cut);
        pending_ = false;
    }
    // `volume`: the source body index of the hit (BossActor::bodyPartSource), -1 when unknown.
    // Returns the damage the body takes.
    float receive(float damage, int volume) {
        if (!ds::isFinite(damage) || !(damage > 0)) return 0;
        const bool tail = volume >= 0 && volume < 64 &&
                          (bell_gargoyle_source::kTailVolumes & (uint64_t{1} << volume)) != 0;
        if (!tail || part_.broken()) return damage;
        const float body = part_.receive(damage);
        if (part_.health() <= 0) pending_ = true;
        return body;
    }
    bool cutPending() const { return pending_ && !part_.broken(); }
    void finish() {
        part_.finish();
        pending_ = false;
    }
    bool cut() const { return part_.broken(); }
    float health() const { return part_.health(); }

private:
    PartDamage part_;
    bool pending_ = false;
};
}  // namespace ds::gameplay
