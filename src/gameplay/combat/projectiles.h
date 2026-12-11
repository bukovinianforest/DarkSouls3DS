#pragma once
#include <cmath>
#include "../../engine/combat/combat_world.h"
#include "../../engine/collision/collision_query.h"
#include "equipment_source_tables.h"

namespace ds::gameplay {
struct ProjectileSpec {
    float speed=0, acceleration=0, max_speed=0, gravity=0, range=0;
    float far_acceleration=0, far_gravity=0, lifetime=0, radius=0, damage=0;
    uint32_t source_bullet=0;
    // Immutable per-shot source attack values. Player arrows must not read whichever
    // melee weapon/action happens to be current when an in-flight projectile hits.
    float source_physical=0,legacy_damage=0,stamina_damage=0;
    uint8_t attribute=4;
    bool unblockable=false;
    uint32_t source_attack=0,hit_bullet=0;
    float minimum_speed=0,source_fire=0,source_poise=0;
    uint8_t damage_level=0;
    float blast_radius=0,blast_max_radius=0,blast_spread=0,blast_lifetime=0;
    // ChainBullet (Bullet.HitBulletID, launchConditionType 255): when this link ends on the
    // map or its life, chain[0] starts where it ended; chain points into a static source table.
    const combat_source::BulletLink* chain=nullptr;
    uint8_t chain_count=0;
    bool penetrate=false; // Bullet.isPenetrate: bodies do not end the link
    // Alluring Skull: an unarmed carrier (no body contacts) whose child, a static unarmed
    // Bullet with the lure SpEffect, lives `lure` seconds where the carrier ended on the map
    // or its life (launchConditionType 255). 0: an ordinary projectile.
    float lure=0;
    // AtkParam row (AtkParam_Pc of a player shot, AtkParam_Npc of an NPC shot) that decides what the shot
    // does to a breakable prop where it stops on the map. 0: use source_attack.
    uint32_t impact_attack=0;
};
// Where a shot stopped on the map, or where a bomb detonated: the input of the breakable props. Filled by
// ProjectilePool::update, drained by takeWorldImpacts.
struct WorldImpact {
    static constexpr uint16_t kNoPart=0xFFFF;  // detonated on a body, no map part involved
    uint16_t part=kNoPart;                     // original MSB collision part the shot stopped at
    int attacker=-1;                           // CombatWorld owner of the shot: the player's combatant (AtkParam_Pc rows) or an NPC (AtkParam_Npc)
    uint32_t atk_param=0;                      // impact_attack, else source_attack
    float blast_radius=0;                      // > 0: the shot detonates here (Bullet blast sphere)
    Vec3 point{},direction{};                  // contact point, unit heading of the shot
};
// Fixed pool. Uses the existing CombatWorld sweep and CollisionQuery sphere sweep. No renderer or
// input ownership. Ballistic integration/aiming are documented approximations of BulletParam.
class ProjectilePool {
public:
    static constexpr unsigned kCapacity=8;
    // World impacts waiting for takeWorldImpacts (fixed ring, no allocation).
    static constexpr unsigned kImpactCapacity=16;
    // Must match CombatWorld's event capacity in the gameplay integration: choose
    // contacts from a complete batch, never from actor-order-dependent chunks.
    static constexpr unsigned kHitBatchCapacity=32;
    struct Shot {
        bool active=false,hit_delivered=false,contacts_complete=true,detonated=false;
        bool luring=false; // the lure child: static, no swing, ends after spec.lure
        bool chained=false; // spawned with chain links; every link shares one swing (isUseSharedHitList)
        uint8_t link=0;
        Vec3 heading{},trail{}; // horizontal chain direction; where the first link ended
        int attacker=-1,swing=-1,channel=0;
        int carrier_swing=-1;
        uint64_t blast_delivered[CombatWorld::kMaxCombatants/64]{}; // combatants the blast has hurt
        Vec3 position{},previous{},direction{},origin{};
        Vec3 contact_from{},contact_to{};
        float speed=0,fall_speed=0,time=0,distance=0;
        ProjectileSpec spec{};
        float radius()const {
            if(!detonated)return spec.radius;
            const float t=spec.blast_spread>0 ? std::fmin(1.f,time/spec.blast_spread) : 1.f;
            return spec.blast_radius+(spec.blast_max_radius-spec.blast_radius)*t;
        }
    };
    bool spawn(CombatWorld& combat,int attacker,Vec3 origin,Vec3 direction,const ProjectileSpec& spec);
    void update(CombatWorld& combat,const CollisionQuery& collision,float dt);
    // Supported arrows are non-penetrating (Bullet 500 / 25000). Retain one
    // contact per shot, ordered by projected contact position on the impact step.
    // A chained shot keeps every contact: its swing already admits each target once.
    // This is a port selection policy, not a new native/engine time-of-impact query.
    // Compacts in place, preserving unrelated melee events and their order. Call
    // with the complete CombatWorld queue before the next spawn/update/reset.
    uint32_t filterHits(HitEvent* hits,uint32_t count);
    // Recheck at delivery: earlier events in the same batch can kill the owner.
    bool liveOwner(const CombatWorld& combat,const HitEvent& hit) const;
    void reset(CombatWorld& combat);
    // Moves up to `capacity` impacts, oldest first, into `out` and returns the count. A full ring drops
    // its oldest impact for a new one (droppedImpacts counts them), so call it every frame.
    uint32_t takeWorldImpacts(WorldImpact* out,uint32_t capacity);
    uint32_t droppedImpacts()const{return dropped_impacts_;}
    const Shot* shotForSwing(int swing) const;
    const Shot* shots() const {return shots_;}
    // The newest live lure (smallest age), or nullptr.
    const Shot* newestLure() const;
    unsigned activeCount() const;
    uint32_t spawned() const {return spawned_;}
    uint32_t worldHits() const {return world_hits_;}
    // Compatibility counter: queued body contacts before filterHits, not HP damage events.
    uint32_t bodyHits() const {return body_hits_;}
    uint32_t rejected() const {return rejected_;}
    uint32_t suppressedContacts() const {return suppressed_contacts_;}
    uint32_t invalidHitBatches() const {return invalid_hit_batches_;}
    uint32_t detonations()const{return detonations_;}
    uint32_t chainLinks()const{return chain_links_;}
    uint32_t lures()const{return lures_;}
    uint32_t occludedBlastContacts()const{return occluded_blast_;}
private:
    void detonate(Shot& shot,CombatWorld& combat);
    void advanceChain(Shot& shot,CombatWorld& combat,const CollisionQuery& collision,float h);
    void nextLink(Shot& shot,const CollisionHit* wall);
    void noteImpact(const Shot& shot,const CollisionHit* wall,bool blast);
    Shot shots_[kCapacity];
    uint32_t spawned_=0,world_hits_=0,body_hits_=0,rejected_=0;
    uint32_t suppressed_contacts_=0,invalid_hit_batches_=0;
    uint32_t detonations_=0,occluded_blast_=0,chain_links_=0,lures_=0;
    const CollisionQuery* collision_=nullptr;
    WorldImpact impacts_[kImpactCapacity];
    uint32_t impact_first_=0,impact_count_=0,dropped_impacts_=0;
};
} // namespace ds::gameplay
