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
    float accel_delay=0; // Bullet.accelTime: no acceleration before it
    // Magic, fire and lightning beside source_physical: an arrow or the bullet of a weapon
    // (EquippedAttack::element), or a player spell at the catalyst's power. Bombs use source_fire above.
    float element[3]={0,0,0};
    uint8_t damage_level=0;
    uint32_t ammo=0; // EquipParamWeapon row of a player's arrow or bolt: what its blow builds up (ailment_source::blow)
    float blast_radius=0,blast_max_radius=0,blast_spread=0,blast_lifetime=0;
    // The bullet does not travel: its blast opens where it was launched (a weapon's shock wave).
    bool blast_at_origin=false;
    // launchConditionType 0: the child also starts where the bullet's life ends in the air.
    bool blast_on_expiry=false;
    // Bullet.homingAngle: degrees per second toward the target the shot was cast at, after homing_begin
    // metres and until homing_stop metres from it. home: the caller's target id, -1 without one; the caller
    // moves the point (ProjectilePool::homingPoint).
    float homing=0,homing_begin=0,homing_stop=0;
    // homing_offset: each bullet homes on a point of its own, up to half of it aside on x and on z (hormingOffsetRange).
    float homing_offset=0;
    int home=-1;
    // ChainBullet (Bullet.HitBulletID, launchConditionType 255): when this link ends on the
    // map or its life, chain[0] starts where it ended; chain points into a static source table.
    const combat_source::BulletLink* chain=nullptr;
    uint8_t chain_count=0;
    bool penetrate=false; // Bullet.isPenetrate: bodies end neither a link nor a plain shot
    // Alluring Skull: an unarmed carrier (no body contacts) whose child, a static unarmed
    // Bullet with the lure SpEffect, lives `lure` seconds where the carrier ended on the map
    // or its life (launchConditionType 255). 0: an ordinary projectile.
    float lure=0;
    // AtkParam row (AtkParam_Pc of a player shot, AtkParam_Npc of an NPC shot) that decides what the shot
    // does to a breakable prop where it stops on the map. 0: use source_attack.
    uint32_t impact_attack=0;
    // In flight the sphere grows from radius to radius_max over radius_spread seconds (0: radius stays).
    float radius_max=0,radius_spread=0;
    // A volley (Bullet.numShoot): `count` bullets leave together, bullet i turned from the launch direction by
    // yaw + i * yaw_step degrees to its right and pitch + i * pitch_step up (shootAngle, shootAngleInterval, shootAngleXZ,
    // shootAngleXInterval). shared: they have one hit list (isUseSharedHitList), else each strikes a target on its own.
    uint8_t count=1;
    bool shared=false;
    float yaw=0,yaw_step=0,pitch=0,pitch_step=0;
    // The flight of the original (native 0x425980): gravity bends the velocity itself, whose length stays between
    // minimum_speed and max_speed. false: the port's own, gravity as a fall beside a constant heading.
    bool native_motion=false;
    // The map does not stop it (Bullet.FollowType 4, native 0x424620): it goes on along the surface and slows down there.
    // slide_memory: how much of the old heading it keeps (prevVelocityDirRate); push: the speed it gains towards where it
    // was fired in every frame of the original (externalForce). Only with native_motion.
    bool slides=false;
    float slide_memory=0,push=0;
    // interval > 0: a stream. While the caller feeds it (ProjectilePool::feed) a volley leaves the muzzle that often.
    // hit_record > 0: a target can be hit again after that many seconds, by a stream or by a bullet that passes bodies.
    // blast_record: the same for the blast.
    float interval=0,hit_record=0,blast_record=0;
    bool through_map=false;
    // A cloud that stays where the blast ended, a Bullet row of its own.
    uint32_t linger_bullet=0;
    float linger_radius=0,linger_life=0,linger_record=0;
    // An enemy's bullet has an attack row of its own in flight, in its blast and in the cloud (ProjectilePool::Shot::attack).
    // own_attacks false: source_attack is the attack of all three, and a bullet that leaves a blast does not strike itself.
    // blast_shares: the blasts go on with the hit list the volley shares; else each has its own.
    bool own_attacks=false,blast_shares=false;
    uint32_t blast_attack=0,linger_attack=0;
    // What an enemy's bullet looks like: 1 magic, 2 fire, 3 lightning; colour (0xRRGGBB) of a mist or cloud without one.
    uint8_t look=0;
    uint32_t colour=0;
    // It hurts nobody: who it touches gets this SpEffectParam row (a mist's poison, Undead Rapport). Its first bullet passes
    // everybody then.
    uint32_t effect=0;
    // A thrown pot with no attack row (Dung Pie, Bullet 151): the blast hurts nobody, but whoever its sphere reaches gets this
    // SpEffectParam build-up. Unlike `effect` the flight still stops at a body and opens the blast.
    uint32_t status=0;
    // From phase `after` on (ProjectilePool::Phase) it strikes with another blow: the lava a fire leaves. 0: the same always.
    struct Blow {
        uint32_t attack=0;
        float physical=0,element[3]={0,0,0},stamina=0,poise=0;
        uint8_t level=0;
    } later;
    uint8_t after=0;
    // From this phase on it lies flat on the floor and a newer one may take its place. 0: a blast that lasts over four seconds.
    uint8_t lies=0;
    // A stream whose bullets start anywhere on the ground around its feet (EmittePosType 1, native 0x420F80), the caller
    // feeds it the feet. Only with blast_at_origin.
    bool placed=false;
    ProjectileSpec afterwards()const {
        ProjectileSpec s=*this;
        s.source_attack=later.attack;s.source_physical=s.damage=later.physical;s.source_fire=0;
        for(int k=0;k<3;++k)s.element[k]=later.element[k];
        s.stamina_damage=later.stamina;s.source_poise=later.poise;s.damage_level=later.level;
        return s;
    }
    bool decoy=false; // a lure that is heard (Aural Decoy), not taken for a target
    // linger_shares: the cloud goes on with the hit list of the blast, which the volley shares.
    bool linger_shares=false;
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
    // The most one attack of the game has in the air: 54 bolts (Bullet 45009-45011 of Manus, c4500), 40 of c5400, 30 of
    // c5290, 27 of Quelaag, 24 of the hydra, 18 of the Moonlight Butterfly.
    static constexpr unsigned kCapacity=56;
    static constexpr unsigned kStreams=8;
    static_assert(kCapacity+kStreams<=unsigned(CombatWorld::kFreeSwings),"every shot and stream may have a hit list of its own");
    // Bullets of one stream in the air at once: the stream slows down to it.
    static constexpr unsigned kStreamShots=24;
    // Pools that lie at once (Shot::pool): a newer one dries up the oldest. Two attacks of Quelaag leave 15. The lava
    // of a Chaos Storm, 32 spots in its two seconds, is gone after one here.
    static constexpr unsigned kLying=16;
    // World impacts waiting for takeWorldImpacts (fixed ring, no allocation).
    static constexpr unsigned kImpactCapacity=16;
    // Must match CombatWorld's event capacity in the gameplay integration: choose
    // contacts from a complete batch, never from actor-order-dependent chunks.
    static constexpr unsigned kHitBatchCapacity=32;
    // The parts of a shot that strike: its flight, the blast it ends in, the cloud that stays after it.
    enum Phase:int {kFlight,kBlast,kCloud};
    static Phase phaseOf(const HitEvent& hit){return Phase(hit.tag>>kPhaseShift);}
    struct Shot {
        bool active=false,hit_delivered=false,contacts_complete=true,detonated=false;
        bool luring=false; // the lure child: static, no swing, ends after spec.lure
        bool chained=false; // spawned with chain links; every link shares one swing (isUseSharedHitList)
        uint8_t link=0;
        Vec3 heading{},trail{}; // horizontal chain direction (of a sliding one, of its launch); where the first link ended
        float settled=0;        // of a sliding one: how much of gravity the ground takes off it
        int attacker=-1,swing=-1;        // the swing is the hit list: bullets of a volley can share it
        int carrier_swing=-1;            // the flight's, once detonated
        bool lingering=false;            // the cloud after the blast
        bool hidden=false;               // of a pool: a wall hid someone from it, who is looked for again
        float since_hit=-1;              // seconds since the first contact of this hit list
        uint64_t blast_delivered[CombatWorld::kMaxCombatants/64]{}; // combatants the blast has hurt
        Vec3 position{},previous{},direction{},origin{};
        Vec3 contact_from{},contact_to{};
        Vec3 home{},aside{};bool homing=false; // where the homing target is this frame; this bullet's own place beside it
        Vec3 ground{},slope{0,1,0};      // of a pool: the floor under it and that floor's normal
        float speed=0,fall_speed=0,time=0,distance=0;
        ProjectileSpec spec{};
        Phase phase()const{return !detonated?kFlight:lingering?kCloud:kBlast;}
        // The Bullet row and the AtkParam row of one phase; attack 0: it harms nobody.
        uint32_t bullet(Phase by)const{return by==kFlight?spec.source_bullet:by==kCloud?spec.linger_bullet:spec.hit_bullet;}
        uint32_t attack(Phase by)const{return !spec.own_attacks || by==kFlight?spec.source_attack:by==kCloud?spec.linger_attack:spec.blast_attack;}
        // What it left lies on the ground for a while: lava, acid.
        bool pool()const{return active && (spec.lies?unsigned(phase())>=spec.lies:detonated && !lingering && spec.blast_lifetime>4);}
        // Seconds of its blast or of the cloud after it.
        float stays()const{return lingering?spec.linger_life:spec.blast_lifetime;}
        Vec3 from(Phase by)const{return by==kFlight?previous:position;}
        float flightRadius(float age)const {
            if(!(spec.radius_max>spec.radius))return spec.radius;
            return spec.radius+(spec.radius_max-spec.radius)*(spec.radius_spread>0?std::fmin(1.f,age/spec.radius_spread):1.f);
        }
        float radius()const {
            if(lingering)return spec.linger_radius;
            if(!detonated)return flightRadius(time);
            const float t=spec.blast_spread>0 ? std::fmin(1.f,time/spec.blast_spread) : 1.f;
            return spec.blast_radius+(spec.blast_max_radius-spec.blast_radius)*t;
        }
    };
    // Where bullet `i` of a volley leaves to (native 0x420D20): turned about the muzzle's own up axis, then up or down.
    // `forward` is a unit vector.
    static Vec3 volleyDirection(Vec3 forward,const ProjectileSpec& spec,unsigned i);
    // Launches a volley and returns how many of its bullets found room, 0: refused. A stream counts as one, its bullets
    // leave from the next update on.
    unsigned spawn(CombatWorld& combat,int attacker,Vec3 origin,Vec3 direction,const ProjectileSpec& spec);
    // Keeps the attacker's stream of `bullet` flowing for the next update from this muzzle. False without a live one.
    // A stream nobody fed since the last update ends; what has left it flies on. volleys: those that left it since it was
    // fed last.
    bool feed(int attacker,uint32_t bullet,Vec3 origin,Vec3 direction,unsigned* volleys=nullptr);
    void update(CombatWorld& combat,const CollisionQuery& collision,float dt);
    // The target id of a flying shot that homes, -1 for none; homingPoint places it for the next update
    // (nullptr: the target is gone, the shot flies straight on).
    int homingTarget(unsigned shot)const {
        return shot<kCapacity && shots_[shot].active && !shots_[shot].detonated && shots_[shot].spec.homing>0?shots_[shot].spec.home:-1;
    }
    void homingPoint(unsigned shot,const Vec3* point) {
        if(shot>=kCapacity)return;
        shots_[shot].homing=point!=nullptr;
        if(point)shots_[shot].home=*point+shots_[shot].aside;else shots_[shot].spec.home=-1;
    }
    // Supported arrows are non-penetrating (Bullet 500 / 25000). Retain one
    // contact per shot, ordered by projected contact position on the impact step.
    // A chained or penetrating shot keeps every contact: its swing already admits each target once.
    // This is a port selection policy, not a new native/engine time-of-impact query.
    // Compacts in place, preserving unrelated melee events and their order. Call
    // with the complete CombatWorld queue before the next spawn/update/reset.
    uint32_t filterHits(HitEvent* hits,uint32_t count);
    // Recheck at delivery: earlier events in the same batch can kill the owner.
    bool liveOwner(const CombatWorld& combat,const HitEvent& hit) const;
    void reset(CombatWorld& combat);
    // What of the map stops a bullet: every triangle until told otherwise. Set at every map load.
    void setMapFilter(const CollisionFilter& filter){map_filter_=filter;}
    const CollisionFilter& mapFilter()const{return map_filter_;}
    // Moves up to `capacity` impacts, oldest first, into `out` and returns the count. A full ring drops
    // its oldest impact for a new one (droppedImpacts counts them), so call it every frame.
    uint32_t takeWorldImpacts(WorldImpact* out,uint32_t capacity);
    uint32_t droppedImpacts()const{return dropped_impacts_;}
    // The bullet that made a contact; nullptr when it was none, or one long gone.
    const Shot* shotOf(const HitEvent& hit) const {const int i=slotOf(hit);return i<0?nullptr:&shots_[i];}
    const Shot* shotForSwing(int swing) const; // the first one of a hit list
    const Shot* shots() const {return shots_;}
    // The newest live lure (smallest age), or nullptr.
    const Shot* newestLure(bool decoy=false) const;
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
    static constexpr int kPhaseShift=6; // HitEvent::tag of a contact: the slot of its shot, the phase above
    static_assert(kCapacity<=1u<<kPhaseShift,"a tag holds every slot");
    // A muzzle that launches a volley every `interval` seconds while its caller feeds it.
    struct Stream {
        bool active=false,fed=false;
        int attacker=-1,swing=-1;        // swing: of a stream whose bullets share it
        float next=0,interval=0,since_hit=-1; // seconds to the next volley and from one to another
        unsigned volleys=0;                   // since it was fed last
        Vec3 origin{},direction{};
        ProjectileSpec spec{};
    };
    // `swing`: the hit list of a stream whose bullets share it, `since` its first contact; -1: the volley takes its own.
    unsigned launch(CombatWorld& combat,int attacker,Vec3 origin,Vec3 direction,const ProjectileSpec& spec,int swing=-1,float since=-1);
    void pour(Stream& stream,CombatWorld& combat,float dt);
    Shot* room(CombatWorld& combat);
    Vec3 somewhere(Vec3 feet);
    void settle(Shot& shot,CombatWorld& combat);
    float scatter();
    int slotOf(const HitEvent& hit) const;
    uint32_t sweep(Shot& shot,CombatWorld& combat,Vec3 to,float radius);
    Vec3 fly(Shot& shot,float h);
    void steer(Shot& shot,Vec3 at,float h);
    void slide(Shot& shot,Vec3 normal,int frames);
    void detonate(Shot& shot,CombatWorld& combat);
    void end(Shot& shot,CombatWorld& combat);
    // A hit list ends with the last one that uses it.
    void leave(int swing,CombatWorld& combat);
    // A fresh hit list for one shot, or for all that share `swing`; they end when there is none.
    bool ownSwing(Shot& shot,CombatWorld& combat);
    void renewSwing(int swing,int attacker,CombatWorld& combat);
    void advanceChain(Shot& shot,CombatWorld& combat,const CollisionQuery& collision,float h);
    void nextLink(Shot& shot,const CollisionHit* wall);
    void noteImpact(const Shot& shot,const CollisionHit* wall,bool blast);
    Shot shots_[kCapacity];
    Stream streams_[kStreams];
    uint32_t scatter_=0;                 // homing_offset: the next place beside the target
    uint32_t spawned_=0,world_hits_=0,body_hits_=0,rejected_=0;
    uint32_t suppressed_contacts_=0,invalid_hit_batches_=0;
    uint32_t detonations_=0,occluded_blast_=0,chain_links_=0,lures_=0;
    const CollisionQuery* collision_=nullptr;
    CollisionFilter map_filter_;
    WorldImpact impacts_[kImpactCapacity];
    uint32_t impact_first_=0,impact_count_=0,dropped_impacts_=0;
};
} // namespace ds::gameplay
