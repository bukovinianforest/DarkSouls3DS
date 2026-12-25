#include "actor_integration.h"
#include "app/app_platform.h"
#include <cstdlib>

namespace ds::runtime {
using namespace ds::app;
namespace {
constexpr float pi=3.14159265358979323846f;
Vec3 rotated(const Vec3& d,float yaw) {
    const float c=std::cos(yaw),s=std::sin(yaw);
    return {c*d.x+s*d.z,d.y,-s*d.x+c*d.z};
}
bool clearMotion(const CollisionQuery& query,const Vec3& from,const Vec3& to,float radius,float height) {
    if(!query.valid() || !criticalFinite(from) || !criticalFinite(to))return false;
    CollisionFilter walls;walls.non_walkable_only=true;
    CollisionHit hit;
    return !query.sweepCapsule(from+Vec3(0,radius,0),from+Vec3(0,height-radius,0),radius,to-from,walls,&hit);
}
}

void cancelPlayerBackstab(Actors* A,CharacterController* player,const char* reason) {
    auto& pair=A->critical;if(!pair.active())return;
    A->combat.releasePair(pair.swing,pair.victim_combat);A->combat.endSwing(pair.swing);
    if(pair.actor<A->actor_count && A->actors[pair.actor].ch==pair.victim && A->world.valid(pair.victim)) {
        auto& a=A->actors[pair.actor];a.critical_reserved=false;
        const auto h=A->world.animation(a.ch);
        const bool owns_pose=A->anim.clip(h)==pair.victim_anim;
        if(a.aliveForGameplay() && owns_pose){a.react=0;playIdle(A,a,.1f);}
        else if(a.dead && !pair.death_reaction) {
            const auto& data=A->models[a.model].data;
            const int clip=animationIndex(data,actorAnimationId(a,data,kTargetDeathClip));
            if(clip>=0){AnimPlayParams p;p.loop=AnimLoop::Once;A->anim.play(h,clip,p);}
        }
        A->anim.resume(h);
    }
    if(player && pair.motion)player->cancelAction(pair.motion->clip);
    if(A->attack.swing==pair.swing){A->attack.swing=-1;A->attack.critical=false;}
    logf("critical release reason=%s swing=%d time=%.4f contact=%u trace=%lu lost=%lu",reason,pair.swing,pair.clock.time,unsigned(pair.clock.hit),
        (unsigned long)pair.trace_count,(unsigned long)pair.trace_lost);
    pair=PlayerCritical{};
}

static bool startCritical(Actors* A,CharacterController& player,uint32_t weapon,uint32_t shield,
        const CharacterStats& stats,const CollisionQuery& query,const WorldCollision& collision,bool riposte) {
    // The weapon's own class pack decides, as for R/Y: a clip shared with another resident pack
    // (233400/233201 in a23, a27 and a28; Solaire's a23 pin) never starts a critical early.
    if(const char* refusal=playerWeaponRefusal(A,weapon)){A->player_admission=refusal;return false;}
    if(A->critical.active() || A->player_model<0 || !player.grounded() || player.guarding() ||
       player.health()<=0 || (player.state()!=CharacterState::Idle && !player.moving() &&
       !(riposte && player.canTransition(CharacterController::ActionClip::Attack))))return false;
    const auto* motion=riposte?riposteMotion(weapon):backstabMotion(weapon);const auto* equipment=supportedEquipment(weapon);
    if(!motion || !equipment || stats.get(Attribute::Strength)<equipment->required_strength ||
       stats.get(Attribute::Dexterity)<equipment->required_dexterity)return false;
    const auto& attacker=playerView(A);
    const int attacker_anim=animationIndex(attacker,motion->clip);
    if(attacker_anim<0 || !A->scratch_model || !A->player_skin)return false;
    const float original_yaw=player.yaw()+pi;
    for(int index=0;index<A->actor_count;++index) {
        auto& a=A->actors[index];
        if(!a.aliveForGameplay() || a.health<=0 || a.interaction_only || (a.event_controlled && !map_encounter::byKey(a.progression_key)) || a.critical_reserved ||
           !A->combat.enabled(a.combat) || !A->world.visible(a.ch))continue;
        const char* name=A->models[a.model].name;
        const uint32_t model=sourceHumanoid(a.progression_key)?0u:
            name[0]=='c'?uint32_t(std::strtoul(name+1,nullptr,10)):~0u;
        const auto* source=riposte?riposteSource(model):backstabSource(model);CharTransform transform;
        // A parried character is open to a riposte alone, and only while its clip says so.
        const auto stance=A->world.animation(a.ch);
        if(throwState(A->models[a.model].data,A->anim.clip(stance),A->anim.time(stance))!=
           (riposte?ThrowState::Riposte:ThrowState::Backstab))continue;
        if(!A->world.getTransform(a.ch,&transform))continue;
        const float victim_yaw=2*std::atan2(transform.rotation[1],transform.rotation[3]);
        if(backstabAdmission(source,player.position(),original_yaw,transform.position,victim_yaw,true)!=CriticalAdmission::Accepted)continue;
        const auto& victim=A->models[a.model].data;
        const auto h=A->world.animation(a.ch);
        if(!A->anim.valid(h))continue;
        const uint32_t victim_id=actorAnimationId(a,victim,source->victim);
        const int victim_anim=animationIndex(victim,victim_id);int dummy=-1;
        const bool victim_anchor=source->victim_dummy!=0;
        const auto& owner=victim_anchor?victim:attacker;
        const auto reference=victim_anchor?source->victim_dummy:source->dummy;
        for(unsigned k=0;k<owner.dummy_count;++k)if(owner.dummies[k].ref_id==reference)dummy=int(k);
        CharacterController::ActionClip action;
        if(victim_anim<0 || dummy<0 || !actionClip(attacker,motion->clip,&action) ||
           !sourceActionWindows(attacker,unsigned(attacker_anim),&action,(A->player_loadout?equippedActionInputs(*A->player_loadout):equippedActionInputs(weapon,shield,stats)))) {
            logf("critical rejected entity=%ld reason=source-resource throw=%lu",long(a.progression_key),(unsigned long)source->id);continue;
        }
        const Vec3 gap=transform.position-player.position();
        const float yaw=victim_anchor?victim_yaw:source->turn?std::atan2(gap.x,gap.z):original_yaw;
        Vec3 stand=player.position(),origin=transform.position;
        if(victim_anchor) {
            // Throw 13460 aligns the attacker to the defender's fixed, forward-facing
            // model dummy. The defender stays in place even when the player is offset.
            const PoseSource pose{&A->anim,h};
            if(!dummyWorldPosition(victim,unsigned(dummy),pose,transformMatrix(transform),&stand))continue;
        } else {
            CharTransform start;start.position=stand;quatFromYaw(yaw,start.rotation);
            evaluatePose(attacker,attacker_anim,0,A->scratch_model,A->player_skin);
            const PoseSource pose{nullptr,{},A->scratch_model};
            if(!dummyWorldPosition(attacker,unsigned(dummy),pose,transformMatrix(start),&origin))continue;
        }
        Vec3& aligned=victim_anchor?stand:origin;
        SurfaceHit support;
        if(!collision.ground(aligned+Vec3(0,source->above,0),source->above+source->below,&support) || support.normal.y<.6f)continue;
        aligned.y=support.point.y;
        const auto* encounter=sourceEncounter(a.progression_key);
        const float radius=encounter?encounter->radius:.35f,height=encounter?encounter->height:1.7f;
        if(!source->skip_cast && !clearMotion(query,transform.position,origin,radius*source->cast_low/100,height)) {
            logf("critical rejected entity=%ld reason=source-alignment-cast throw=%lu",long(a.progression_key),(unsigned long)source->id);continue;
        }
        // A two-hit critical (TAE304 judges j, j+1; task 10b) pays both behaviours once, at admission.
        const auto* second=criticalSecondHit(motion);
        action.stamina_cost=second?motion->stamina+second->stamina:motion->stamina;action.source_stamina=true;
        A->combat.endSwing(A->attack.swing);
        const int swing=A->combat.beginSwing(A->player_combat);
        if(swing<0 || !A->combat.reservePair(swing,a.combat)){A->combat.endSwing(swing);continue;}
        if(!player.startAction(action,stand,yaw-pi)) {
            A->combat.releasePair(swing,a.combat);A->combat.endSwing(swing);return false;
        }
        AnimPlayParams play;play.loop=AnimLoop::Once;play.fade=0;
        if(!A->anim.play(h,victim_anim,play)) {
            player.cancelAction(motion->clip);A->combat.releasePair(swing,a.combat);A->combat.endSwing(swing);return false;
        }
        A->anim.pause(h);A->world.setExternalSkinMatrices(a.ch,nullptr,0);
        endNpcSwing(A,a);A->npc_attacks.interrupt(index);
        const int ai=enemyAiForActor(A,index);
        if(ai>=0) {
            auto& enemy=A->enemy_ai[ai];enemy.controller.beginPairedReaction(player.position());
            enemy.action.cancel();enemy.equipment.cancel();enemy.person_action.cancel();enemy.variant_action.cancel();
            enemy.guard.update(false,true,0);enemy.guard_reacting=false;
        }
        a.critical_reserved=true;a.engaged=true;a.react=0;a.parried_clip=0;
        const float receiving_yaw=yaw+(riposte?pi:0);
        A->world.setPosition(a.ch,origin);A->world.setYaw(a.ch,receiving_yaw);A->combat.setPosition(a.combat,origin);
        auto& pair=A->critical;pair.actor=index;pair.swing=swing;pair.victim_combat=a.combat;pair.victim=a.ch;
        pair.source=source;pair.motion=motion;pair.second=second;pair.attacker_anim=attacker_anim;pair.victim_anim=victim_anim;
        pair.clock.attacker_end=attacker.anims[attacker_anim].duration;pair.clock.victim_end=victim.anims[victim_anim].duration;
        pair.victim_origin=origin;pair.yaw=receiving_yaw;pair.riposte=riposte;
        auto& attack=A->attack;attack=PlayerAttack{};attack.critical=true;attack.weapon=weapon;attack.stats=stats;
        attack.clip=motion->clip;attack.swing=swing;attack.attribute=motion->attribute;attack.unblockable=true;
        attack.modifiers=A->player_loadout?attackModifiers(*A->player_loadout,player.health()/player.maxHealth(),weapon):AttackModifiers();
        if(A->player_loadout)attack.modifiers.rate*=equippedCriticalRate(*A->player_loadout); // TAE event 66 of the ring's clips
        const auto rating=weaponRating(*equipment,stats,false,attack.modifiers);
        attack.source_physical=attack.damage=(rating.channel[0]*motion->physical_correction/100+motion->physical_add)*motion->rate;
        for(unsigned i=0;i<3;++i)attack.element[i]=rating.channel[i+1]*motion->physical_correction/100*motion->rate;
        attack.legacy_damage=attack.damage*kPlayerPhysicalScale;
        if(second) {
            pair.second_damage=(rating.channel[0]*second->physical_correction/100+second->physical_add)*second->rate;
            for(unsigned i=0;i<3;++i)pair.second_element[i]=rating.channel[i+1]*second->physical_correction/100*second->rate;
            logf("critical second hit bound behavior=%lu attack=%lu start=%.4f source_rating=%.4f stamina=%.1f",
                (unsigned long)second->behavior,(unsigned long)second->attack,second->hit_start,pair.second_damage,
                motion->stamina+second->stamina);
        }
        logf("critical admitted type=%s entity=%ld throw=%lu attacker=%lu victim=%lu swing=%d behavior=%lu attack=%lu source_rating=%.4f aligned=%.4f %.4f %.4f yaw=%.4f",
            riposte?"riposte":"backstab",long(a.progression_key),(unsigned long)source->id,(unsigned long)motion->clip,(unsigned long)victim_id,swing,
            (unsigned long)motion->behavior,(unsigned long)motion->attack,attack.damage,origin.x,origin.y,origin.z,yaw);
        return true;
    }
    return false;
}

bool startPlayerBackstab(Actors* a,CharacterController& p,uint32_t w,uint32_t s,const CharacterStats& stats,const CollisionQuery& q,const WorldCollision& c) {
    if(a->player_hands && (a->player_hands->running() || a->player_hands->mode()==HumanoidWeaponMode::RightTwoHand))return false;
    return startCritical(a,p,w,s,stats,q,c,false);
}
bool startPlayerRiposte(Actors* a,CharacterController& p,uint32_t w,uint32_t s,const CharacterStats& stats,const CollisionQuery& q,const WorldCollision& c) {
    if(a->player_hands && (a->player_hands->running() || a->player_hands->mode()==HumanoidWeaponMode::RightTwoHand))return false;
    return startCritical(a,p,w,s,stats,q,c,true);
}

void updatePlayerBackstab(Actors* A,CharacterController& player,float dt,const CollisionQuery& query,
        const WorldCollision&,uint32_t frame) {
    auto& pair=A->critical;if(!pair.active())return;
    if(pair.actor>=A->actor_count || A->actors[pair.actor].ch!=pair.victim || !A->world.valid(pair.victim) || player.health()<=0) {
        cancelPlayerBackstab(A,&player,"actor-unavailable");return;
    }
    // A cancelled windup must release its receiver immediately. After TAE304,
    // the receiver still owns its source recovery even if the attacker exits.
    if(!pair.clock.hit && player.actionClipId()!=pair.motion->clip) {
        cancelPlayerBackstab(A,&player,"attacker-animation-interrupted");return;
    }
    auto& a=A->actors[pair.actor];const auto& data=A->models[a.model].data;
    const auto h=A->world.animation(a.ch);
    if(!pair.death_reaction && A->anim.clip(h)!=pair.victim_anim) {cancelPlayerBackstab(A,&player,"victim-animation-interrupted");return;}
    float advance=dt;
    if(pair.first) {advance=player.actionClipId()==pair.motion->clip?player.actionClipTime()*pair.clock.attacker_end:0;pair.first=false;}
    if(!pair.clock.advance(advance)){cancelPlayerBackstab(A,&player,"invalid-simulation-time");return;}
    const bool riposte_invulnerability_ended=pair.riposte && !sourceActionFlag(
        playerView(A),unsigned(pair.attacker_anim),pair.clock.time,94);
    if(!pair.attacker_released && (pair.clock.time>=pair.clock.attacker_end || player.actionClipId()!=pair.motion->clip || riposte_invulnerability_ended)) {
        A->combat.releasePair(pair.swing,pair.victim_combat,true,false);pair.attacker_released=true;
        if(riposte_invulnerability_ended)logf("critical attacker release type=riposte source_flag=94 time=%.6f",pair.clock.time);
    }
    if(!pair.victim_released && pair.clock.time>0 &&
       !sourceActionFlag(data,unsigned(pair.victim_anim),std::min(pair.clock.time,pair.clock.victim_end),67)) {
        A->combat.releasePair(pair.swing,pair.victim_combat,false,true);pair.victim_released=true;
    }
    if(!pair.death_reaction) {
        Vec3 root;float turn=0;
        if(!rootMotionDelta(data,unsigned(pair.victim_anim),std::min(pair.clock.previous,pair.clock.victim_end),
                            std::min(pair.clock.time,pair.clock.victim_end),&root)) {
            cancelPlayerBackstab(A,&player,"victim-root-unavailable");return;
        }
        Vec3 absolute;
        rootMotionDelta(data,unsigned(pair.victim_anim),0,std::min(pair.clock.time,pair.clock.victim_end),&absolute,&turn);
        CharTransform transform;A->world.getTransform(a.ch,&transform);
        LargeBodyDiagnostics diagnostics;
        const auto moved=moveLargeBody(query,CollisionFilter(),optionalAttackMotionBody(a.progression_key),
            transform.position,rotated(root,pair.yaw),nullptr,0,true,&diagnostics);
        const Vec3 next=moved.feet;
        A->world.setPosition(a.ch,next);A->world.setYaw(a.ch,pair.yaw+turn);A->combat.setPosition(a.combat,next);
        A->anim.seek(h,std::min(pair.clock.time,pair.clock.victim_end));
        if(pair.trace_time<0 || pair.clock.time-pair.trace_time>=.2f || moved.blocked || pair.clock.contactDue(*pair.motion)) {
            pair.trace_time=pair.clock.time;
            if(pair.trace_count<48) {
                ++pair.trace_count;CollisionHit hit;
                for(unsigned k=0;k<diagnostics.sweep_count;++k)if(diagnostics.sweeps[k].contact)hit=diagnostics.sweeps[k].hit;
                logf("critical motion frame=%lu fixed_time=%.4f entity=%ld victim_clip=%lu player=%.4f %.4f %.4f victim=%.4f %.4f %.4f yaw=%.4f root=%.4f %.4f %.4f applied=%.4f %.4f %.4f",
                    (unsigned long)frame,pair.clock.time,long(a.progression_key),(unsigned long)data.anims[pair.victim_anim].id,
                    player.position().x,player.position().y,player.position().z,next.x,next.y,next.z,pair.yaw+turn,
                    diagnostics.requested.x,diagnostics.requested.y,diagnostics.requested.z,diagnostics.applied.x,diagnostics.applied.y,diagnostics.applied.z);
                logf("critical collision frame=%lu fixed_time=%.4f entity=%ld grounded=%u blocked=%u part=%d triangle=%lu normal=%.3f %.3f %.3f HP=%.4f SP=%.4f victim_HP=%.4f",
                    (unsigned long)frame,pair.clock.time,long(a.progression_key),
                    unsigned(moved.on_ground),unsigned(moved.blocked),hit.surface.part,(unsigned long)hit.surface.triangle,hit.normal.x,hit.normal.y,hit.normal.z,
                    player.health(),player.stamina(),a.health);
            } else ++pair.trace_lost;
        }
        if(a.dead && criticalFlagCrossed(data,pair.victim_anim,69,pair.clock.previous,pair.clock.time)) {
            const int death=animationIndex(data,actorAnimationId(a,data,kTargetDeathClip));
            if(death>=0){AnimPlayParams p;p.loop=AnimLoop::Once;A->anim.play(h,death,p);A->anim.resume(h);}
            pair.death_reaction=true;
            logf("critical victim death transition source_flag=69 entity=%ld time=%.4f",long(a.progression_key),pair.clock.time);
        }
    }
    if(pair.clock.contactDue(*pair.motion)) {
        pair.clock.hit=true;
        const bool contact=A->combat.pairContact(pair.swing,pair.victim_combat,actorFeet(A,pair.actor)+Vec3(0,1,0));
        logf("critical TAE304 frame=%lu entity=%ld animation=%lu time=%.4f judge=%u swing=%d contact=%u",
            (unsigned long)frame,long(a.progression_key),(unsigned long)pair.motion->clip,pair.clock.time,pair.riposte?510u:500u,pair.swing,unsigned(contact));
    }
    // Only while the attacker still owns this pair and its attack: a new attack admitted from a source
    // cancel window released the attacker side and replaced A->attack, whose values must stay its own.
    if(pair.second && !pair.attacker_released && A->attack.swing==pair.swing && pair.clock.secondContactDue(*pair.second)) {
        // Hit 1 at its own TAE304 event with its own BehaviorParam/AtkParam row. Hit 0's contact was
        // applied in an earlier frame (the events are >1 s apart), so the attack values switch here.
        pair.clock.second_hit=true;
        auto& attack=A->attack;
        attack.attribute=pair.second->attribute;
        attack.source_physical=attack.damage=pair.second_damage;
        for(unsigned i=0;i<3;++i)attack.element[i]=pair.second_element[i];
        attack.legacy_damage=attack.damage*kPlayerPhysicalScale;
        const bool contact=A->combat.rearmPairContact(pair.swing,pair.victim_combat) &&
            A->combat.pairContact(pair.swing,pair.victim_combat,actorFeet(A,pair.actor)+Vec3(0,1,0));
        logf("critical TAE304 frame=%lu entity=%ld animation=%lu time=%.4f judge=%u swing=%d contact=%u hit=1 attack=%lu",
            (unsigned long)frame,long(a.progression_key),(unsigned long)pair.motion->clip,pair.clock.time,pair.riposte?511u:501u,
            pair.swing,unsigned(contact),(unsigned long)pair.second->attack);
    }
    if(pair.clock.complete())cancelPlayerBackstab(A,nullptr,"source-recovery-complete");
}
} // namespace ds::runtime

#include "gameplay/progression/map_encounters.h"
#include "gameplay/combat/context_source_tables.h"
namespace ds::runtime {
using namespace ds::app;
bool startPlayerParry(Actors* A,CharacterController& player,uint32_t weapon,uint32_t shield,const CharacterStats& stats) {
    A->player_admission=nullptr;  // never a stale refusal reason for the caller's weapon pack message
    if(A->player_hands && (A->player_hands->running() || A->player_hands->mode()==HumanoidWeaponMode::RightTwoHand))return false;
    const auto* source=context_source::parryShield(weaponBase(shield));
    const auto* equipment=supportedEquipment(shield);
    // A left weapon parries from its class pack (a20_5100, a28_5100): refused until it is in the view.
    if(source)if(const char* refusal=playerWeaponRefusal(A,shield)){A->player_admission=refusal;return false;}
    if(!source || !equipment || stats.get(Attribute::Strength)<equipment->required_strength ||
       A->critical.active() || A->player_model<0 || !A->scratch_model || !A->player_skin ||
       !A->combat.enabled(A->player_combat) || !player.grounded() || player.health()<=0)return false;
    const auto& c=playerView(A);const auto id=source->clip;
    const int index=animationIndex(c,id);bool dummy=false;
    for(unsigned k=0;k<c.dummy_count;++k)dummy|=c.dummies[k].ref_id==context_source::kParryDummy;
    CharacterController::ActionClip clip;
    if(index<0 || !dummy || !actionClip(c,id,&clip) ||
       !sourceActionWindows(c,unsigned(index),&clip,(A->player_loadout?equippedActionInputs(*A->player_loadout):equippedActionInputs(weapon,shield,stats))))return false;
    clip.stamina_cost=source->stamina;clip.source_stamina=true;
    clip.success_attack_start=source->success_start;clip.success_attack_end=source->success_end;
    if(!player.startAction(clip,player.position(),player.yaw(),CharacterController::ActionClip::Guard))return false;
    A->combat.endSwing(A->attack.swing);A->attack=PlayerAttack{};
    A->attack.parry=true;A->attack.weapon=shield;A->attack.clip=id;A->attack.swing=A->combat.beginSwing(A->player_combat);
    A->attack.previous={0,player.position(),player.yaw()};
    logf("parry start ESD=1:86 clip=%lu behavior=%lu attack=%lu SP=%.3f window=%.6f/%.6f shield=%lu cost=%.0f",(unsigned long)id,
        (unsigned long)source->behavior,(unsigned long)context_source::kParryAttack,player.stamina(),source->start,source->end,
        (unsigned long)shield,source->stamina);
    return true;
}
bool updatePlayerParry(Actors* A,const CharacterController& player,const WorldCollision& collision) {
    auto& at=A->attack;if(!at.parry || at.swing<0)return false;
    const auto* source=context_source::parryShield(weaponBase(at.weapon));if(!source)return false;
    if(player.actionClipId()!=at.clip || player.health()<=0) {
        A->combat.endSwing(at.swing);at.swing=-1;at.parry=false;return false;
    }
    const auto& c=playerView(A);
    const PlayerMeleeFrame now{A->player_time,player.position(),player.yaw()};
    const float dt=now.time-at.previous.time;
    if(dt<0 || dt>.10001f){at.previous=now;return false;}
    const int clip=animationIndex(c,at.clip);unsigned dummy=c.dummy_count;
    for(unsigned k=0;k<c.dummy_count;++k)if(c.dummies[k].ref_id==context_source::kParryDummy)dummy=k;
    if(clip<0 || dummy==c.dummy_count)return false;
    bool sampled=false;
    const int samples=std::max(1,std::min(6,int(std::ceil(dt*60))));
    for(int sample=0;sample<=samples;++sample) {
        const float u=float(sample)/samples,t=at.previous.time+dt*u;
        if(t<source->start || t>=source->end)continue;
        CharTransform transform;transform.position=at.previous.feet+(now.feet-at.previous.feet)*u;
        quatFromYaw(at.previous.yaw+std::remainder(now.yaw-at.previous.yaw,6.2831853f)*u+3.14159265f,transform.rotation);
        evaluatePose(c,clip,t,A->scratch_model,A->player_skin);sampled=true;Vec3 point;
        if(!dummyWorldPosition(c,dummy,{nullptr,{},A->scratch_model},transformMatrix(transform),&point))continue;
        for(int i=0;i<A->actor_count;++i) {
            const auto& actor=A->actors[i];if(!actor.aliveForGameplay() || actor.critical_reserved || actor.interaction_only || actor.parried_clip)continue;
            const auto h=A->world.animation(actor.ch);const int animation=A->anim.clip(h);
            const auto& victim=A->models[actor.model].data;
            const float enemy_time=A->anim.time(h)-dt*(1-u);
            if(animation<0 || enemy_time<0 || !sourceActionFlag(victim,unsigned(animation),enemy_time,5))continue;
            // The parry source attack is its own sphere, not the player's sword.
            // A source-ineligible target must not consume this swing's identity.
            const Vec3 feet=actorFeet(A,i),target(feet.x,point.y,feet.z),gap=target-point;SurfaceHit wall;
            if(length(gap)>0 && collision.raycast(point,gap*(1.f/length(gap)),length(gap),&wall))continue;
            const unsigned hits=A->combat.sweepTarget(at.swing,actor.combat,point,point,point,point,context_source::kParryRadius);
            if(hits)logf("parry source contact entity=%ld clip=%lu enemy_time=%.6f TAE0=5 player_time=%.6f dummy=131 radius=%.6f point=%.5f %.5f %.5f swing=%d",
                long(actor.progression_key),(unsigned long)victim.anims[animation].id,enemy_time,t,context_source::kParryRadius,point.x,point.y,point.z,at.swing);
        }
    }
    at.previous=now;return sampled;
}
bool applyPlayerParry(Actors* A,CharacterController& player,int index,const WorldCollision&,uint32_t frame) {
    if(index<0 || index>=A->actor_count || !A->attack.parry || player.actionClipId()!=A->attack.clip)return false;
    auto& actor=A->actors[index];if(!actor.aliveForGameplay() || actor.health<=0 || actor.critical_reserved)return false;
    const auto& c=A->models[actor.model].data;
    const uint32_t receiving=actorAnimationId(actor,c,critical_source::kParriedClip);const int clip=animationIndex(c,receiving);
    const auto handle=A->world.animation(actor.ch);
    if(clip<0 || !A->anim.valid(handle)){logf("parry rejected entity=%ld reason=receiving-resource clip=%lu",long(actor.progression_key),(unsigned long)receiving);return false;}
    AnimPlayParams p;p.loop=AnimLoop::Once;p.fade=.2f;
    if(!A->anim.play(handle,clip,p))return false;
    endNpcSwing(A,actor);A->npc_attacks.interrupt(index);actor.react=c.anims[clip].duration;
    actor.parried_clip=receiving;actor.engaged=true;
    const int ai=enemyAiForActor(A,index);
    if(ai>=0) {
        auto& enemy=A->enemy_ai[ai];enemy.controller.beginPairedReaction(player.position());
        enemy.action.cancel();enemy.equipment.cancel();enemy.person_action.cancel();enemy.variant_action.cancel();
        enemy.guard.update(false,true,0);enemy.guard_reacting=false;
    }
    player.markActionSuccess(A->attack.clip);
    logf("parry success frame=%lu entity=%ld received_type=5 source_ESD=%s receiving=%lu duration=%.6f player_HP=%.6f SP=%.6f",
        (unsigned long)frame,long(actor.progression_key),sourceHumanoid(actor.progression_key)?"c0000:0:39":"enemyCommon:0:55",(unsigned long)receiving,actor.react,player.health(),player.stamina());
    return true;
}
bool startPlayerBackstep(Actors* A,CharacterController& player,uint32_t weapon,uint32_t shield,const CharacterStats& stats) {
    if(A->player_model<0 || player.stamina()<=10)return false;
    const unsigned cls=(A->player_loadout?equippedRollClass(*A->player_loadout):equippedWeightClass(weapon,shield,stats));if(!cls || cls>5)return false;
    // MoveParam0/5/10/15 and 16 (kNimbleRollClass).
    const uint32_t id=context_source::kBacksteps[cls-1];const auto& c=playerView(A);
    const int index=animationIndex(c,id);CharacterController::ActionClip clip;
    if(index<0 || !actionClip(c,id,&clip) || !sourceActionWindows(c,unsigned(index),&clip,(A->player_loadout?equippedActionInputs(*A->player_loadout):equippedActionInputs(weapon,shield,stats))))return false;
    clip.stamina_cost=20;clip.source_stamina=true;
    if(!player.startAction(clip,player.position(),player.yaw(),CharacterController::ActionClip::Evade))return false;
    logf("backstep source ESD=1:38 clip=%lu cost=20 SP=%.6f yaw=%.6f",(unsigned long)id,player.stamina(),player.yaw());return true;
}
} // namespace ds::runtime
