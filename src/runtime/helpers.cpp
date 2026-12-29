#include "runtime/helpers.h"
#include <algorithm>
#include <cmath>
#include "engine/core/finite.h"
#include "gameplay/combat/people_source.h"
#include "runtime/actor_integration.h"
#include "runtime/gargoyle_integration.h"
#include "runtime/source_boss.h"
namespace ds::runtime {
using namespace ds::app;
using namespace ds::gameplay;
namespace {
constexpr float kChoosing=1.f;                           // seconds between two choices of one AI
constexpr float kEye=1.2f,kTurn=6.283185307f;
constexpr float kGargoyleEye=100;                        // NpcThinkParam 535000 and 535001 eye_dist
constexpr int kRays=4;                                   // sight tests of one choice
struct Eyes {
    int id=kNoFoe;
    bool helper=false,fights=false;                      // fights: it has a target already, so it may look back at it
    Vec3 feet;
    float yaw=0,range=0,vertical=0,cone=0,patience=0;
};
struct Option { int id;float score; };

bool sees(const WorldCollision& world,const Vec3& from,const Vec3& to) {
    const Vec3 way=to-from;const float len=length(way);
    SurfaceHit hit;
    return len<=.05f || !world.raycast(from,way*(1.f/len),len,&hit);
}
bool fightable(const Actor& a) {
    return a.touchable() && a.can_attack && !a.ally() && !a.interaction_only && !a.friendly && !a.held && !a.event_controlled;
}
// The Bell Gargoyles keep a module of their own, beside the bosses from data.
const Actors::BellGargoyle* gargoyleOf(const Actors* A,int id) {
    const int g=gargoyleOfLock(id);
    return g>=0 && A->gargoyles[g].boss.active()?&A->gargoyles[g]:nullptr;
}
Vec3 feetOf(const Actors* A,int id,const CharacterController& player) {
    if(const auto* g=gargoyleOf(A,id))return g->boss.feet();
    if(const auto* b=sourceBossOfLock(A,id))return b->actor.feet();
    return id>=0 && id<A->actor_count?actorGround(A,id):player.position();
}
bool stillThere(const Actors* A,int id,const CharacterController& player) {
    if(id==kPlayerHome)return player.health()>0;
    if(const auto* g=gargoyleOf(A,id))return g->fighting();
    if(const auto* b=sourceBossOfLock(A,id))return b->fighting();
    return id>=0 && id<A->actor_count && (A->actors[id].ally()?A->actors[id].aliveForGameplay():fightable(A->actors[id]));
}
// How many of the other side fight it already.
int rivalsOf(const Actors* A,int id,bool of_helpers) {
    int n=0;
    for(int i=0;i<A->enemy_ai_count;++i) {
        const auto& ai=A->enemy_ai[i];
        if(ai.actor<0 || ai.actor>=A->actor_count || ai.quarrel.foe!=id)continue;
        const Actor& a=A->actors[ai.actor];
        n+=a.ally()==of_helpers && a.aliveForGameplay() && (of_helpers || ai.output.target_visible);
    }
    return n;
}
void choose(const Actors* A,Quarrel& q,const Eyes& eyes,const CharacterController& player,const WorldCollision& world,float dt) {
    for(int k=0;k<2;++k) {
        q.anger[k]=std::fmax(0.f,q.anger[k]-dt);
        if(q.anger[k]<=0)q.hurt_by[k]=kNoFoe;
    }
    q.kept=std::fmax(0.f,q.kept-dt);q.due-=dt;q.lost+=dt;
    const int nobody=eyes.helper?kNoFoe:kPlayerHome;
    if(q.foe!=nobody && !stillThere(A,q.foe,player)){q.foe=int16_t(nobody);q.kept=q.due=0;}
    if(q.due>0)return;
    q.due=kChoosing+.05f*float(uint32_t(eyes.id)%5u);
    Option options[kRays];int count=0;
    const auto offer=[&](int id) {
        const Vec3 gap=feetOf(A,id,player)-eyes.feet;
        const float flat=std::sqrt(gap.x*gap.x+gap.z*gap.z),distance=length(gap);
        if(flat>eyes.range || std::fabs(gap.y)>eyes.vertical)return;
        const float anger=q.angerAt(id);
        const bool known=anger>0 || (eyes.fights && id==q.foe);
        if(!known && std::fabs(std::remainder(std::atan2(gap.x,gap.z)-eyes.yaw,kTurn))>eyes.cone)return;
        const float score=targetScore(distance,eyes.helper?0.f:1.f,anger,rivalsOf(A,id,eyes.helper),id==q.foe?q.kept:0)+(id==kPlayerHome?A->player_priority:0);
        int at=count<kRays?count++:kRays;
        while(at>0 && options[at-1].score<score){if(at<kRays)options[at]=options[at-1];--at;}
        if(at<kRays)options[at]={id,score};
    };
    if(eyes.helper) {
        for(int i=0;i<A->actor_count;++i)if(fightable(A->actors[i]))offer(i);
        for(int i=0;i<A->boss_count;++i)if(!A->bosses[i].prop && A->bosses[i].fighting())offer(kSourceBossLockId+i);
        for(int g=0;g<2;++g)if(A->gargoyles[g].fighting())offer(kGargoyleLockId+g);
    } else {
        if(player.health()>0)offer(kPlayerHome);
        for(int i=0;i<A->helpers.count;++i)offer(A->helpers.actor[i]);
    }
    const Vec3 eye=eyes.feet+Vec3(0,kEye,0);
    for(int k=0;k<count;++k) {
        if(!sees(world,eye,feetOf(A,options[k].id,player)+Vec3(0,kEye,0)))continue;
        if(options[k].id!=q.foe)q.kept=Quarrel::kKeep;
        q.foe=int16_t(options[k].id);q.lost=0;
        return;
    }
    // It has lost sight of the one it fought and still looks for it a while.
    if(q.foe!=nobody && q.lost>eyes.patience){q.foe=int16_t(nobody);q.kept=0;}
}
void release(Actors* A,Actor& a,int id) {
    a.charm=0;A->combat.setTeam(a.combat,1);
    if(const int ai=enemyAiForActor(A,id);ai>=0){A->enemy_ai[ai].quarrel.clear();A->enemy_ai[ai].los_cached=false;}
    logf("charm ends entity=%ld dead=%u",(long)a.progression_key,unsigned(a.dead));
}
// The one that struck or was struck, by its combat volume.
int idOfCombatant(const Actors* A,int combatant) {
    if(const int g=gargoyleOfCombatant(A,combatant);g>=0)return kGargoyleLockId+g;
    if(const auto* b=sourceBossOfCombatant(A,combatant))return kSourceBossLockId+int(b-A->bosses);
    return actorOfCombatant(A,combatant);
}
uint32_t keyOf(const Actors* A,int id) {
    if(const int g=gargoyleOfLock(id);g>=0)return g?bell_gargoyle_source::kSecond:bell_gargoyle_source::kFirst;
    if(const auto* b=sourceBossOfLock(A,id))return b->npc->key;
    return A->actors[id].progression_key;
}
Quarrel* quarrelOf(Actors* A,int id) {
    if(const int g=gargoyleOfLock(id);g>=0)return &A->gargoyles[g].quarrel;
    if(auto* b=sourceBossOfLock(A,id))return &b->quarrel;
    const int ai=id>=0 && id<A->actor_count?enemyAiForActor(A,id):-1;
    return ai>=0?&A->enemy_ai[ai].quarrel:nullptr;
}
} // namespace

float targetScore(float distance,float hit_weight,float anger,int rivals,float kept) {
    const float crowd=std::fmin(float(std::max(0,rivals-1))/16.f,1.f);
    return std::fmax(0.f,1.f-distance/100.f)*(1.f+hit_weight*anger/10.f)*(1.f-.2f*crowd)*(1.f+.1f*kept/Quarrel::kKeep);
}
void Quarrel::hurt(int id) {
    const int k=hurt_by[0]==id || hurt_by[0]==kNoFoe?0:hurt_by[1]==id || hurt_by[1]==kNoFoe || anger[1]<anger[0]?1:0;
    hurt_by[k]=int16_t(id);anger[k]=kAnger;
}

Foe foeOf(const Actors* A,int id,const CharacterController& player,bool player_using_item) {
    Foe f;f.id=id;
    if(const auto* g=gargoyleOf(A,id)) {
        f.feet=g->boss.feet();f.yaw=g->boss.yaw();f.radius=bell_gargoyle_source::kRadius;
        f.health=g->controller.hp()/g->controller.maxHp();f.alive=g->fighting();f.attacking=g->boss.attacksEnabled();
        f.serial=g->command.clip_id;
        return f;
    }
    if(const auto* b=sourceBossOfLock(A,id)) {
        f.feet=b->actor.feet();f.yaw=b->actor.yaw();f.radius=b->npc->radius;
        f.health=b->controller.hp()/b->controller.maxHp();f.alive=b->fighting();f.attacking=b->actor.attacksEnabled();
        f.serial=b->command.clip_id;
        f.addEffect(b->stance);
        for(int i=0;i<b->effect_count;++i)f.addEffect(b->effects[i]);
        if(b->mending)f.addEffect(b->mending->effect);
        return f;
    }
    if(id>=0 && id<A->actor_count) {
        const Actor& a=A->actors[id];
        CharTransform t;
        if(!A->world.getTransform(a.ch,&t))t.position=a.home;
        f.feet=t.position;f.yaw=2.f*std::atan2(t.rotation[1],t.rotation[3]);
        if(const auto* body=sourceEncounter(a.progression_key))f.radius=body->radius;
        f.health=a.max_health>0?a.health/a.max_health:0;f.alive=a.aliveForGameplay();
        const int ai=enemyAiForActor(A,id);
        f.guarding=ai>=0 && A->enemy_ai[ai].guard.active();
        f.attacking=A->npc_attacks.phase(id)==NpcAttackPhase::Attacking;
        f.serial=ai>=0?A->enemy_ai[ai].attack_starts:0;
        f.addEffect(a.stance);
        return f;
    }
    // The player, whom somebody without a target watches too.
    f.feet=player.position();f.yaw=player.yaw();f.radius=player.settings().radius;
    f.health=player.health()/player.maxHealth();f.alive=player.health()>0;
    f.guarding=player.guardUp();f.attacking=A->attack.swing>=0 && player.actionClipId()==A->attack.clip;
    f.using_item=player_using_item;f.serial=A->attack.serial();
    return f;
}

bool AiWorld::query(void* ptr,OriginalAiCall& call) {
    if(!ptr || !call.method)return false;
    auto& w=*static_cast<AiWorld*>(ptr);
    if(OriginalAiWorld::query(static_cast<OriginalAiWorld*>(&w),call))return true;
    using Type=OriginalAiValue::Type;
    const auto& a=call.args;
    Actors* const A=w.actors;
    if(!A)return false;
    if(!std::strcmp(call.method,"ChkNearLowHpFriend")) {
        // Another living one of its side within this many metres, whose share of health is this or less.
        if(call.count!=2 || a[0].type!=Type::Number || a[1].type!=Type::Number)return false;
        const float share=float(a[0].number),reach=float(a[1].number);
        const auto hurt=[&](const Vec3& at,float health,float most){return length(at-w.feet)<=reach && most>0 && health/most<=share;};
        const bool helper=w.self>=0 && w.self<A->actor_count && A->actors[w.self].ally();
        bool found=false;
        for(int i=0;i<A->actor_count && !found;++i) {
            const Actor& f=A->actors[i];
            found=i!=w.self && f.aliveForGameplay() && !f.interaction_only && f.ally()==helper && hurt(actorFeet(A,i),f.health,f.max_health);
        }
        for(int i=0;i<A->boss_count && !helper && !found;++i) {
            const SourceBoss& b=A->bosses[i];
            found=kSourceBossLockId+i!=w.self && !b.prop && b.placed() && !b.dead && hurt(b.actor.feet(),b.controller.hp(),b.controller.maxHp());
        }
        call.result.type=Type::Boolean;call.result.number=found;
        return true;
    }
    if(!std::strcmp(call.method,"SetEventFlag")) {
        if(call.count!=2 || a[0].type!=Type::Number || a[0].number<=0 || a[1].type!=Type::Boolean)return false;
        if(!A->asked_flags.add(uint32_t(a[0].number),a[1].number!=0))logf("AI: no room for event flag %lu",(unsigned long)a[0].number);
        call.result.type=Type::Nil;
        return true;
    }
    return false;
}

int helpersPresent(const Actors* A) {
    int n=0;
    for(int i=0;i<A->actor_count;++i)n+=A->actors[i].helper && A->actors[i].visit_enabled && !A->actors[i].dead;
    return n;
}

void endCharm(Actors* A,int id) { if(A->actors[id].charm>0)release(A,A->actors[id],id); }
bool charm(Actors* A,int id) {
    constexpr float kSeconds=30;                         // SpEffectParam 630.effectEndurance
    if(id<0 || id>=A->actor_count)return false;
    Actor& a=A->actors[id];
    const auto* row=sourceNpcVariant(a.progression_key);
    const int ai=enemyAiForActor(A,id);
    // People keep their minds: how the original treats them is not known.
    if(ai<0 || !row || !lured(row->npc) || sourceHumanoid(a.progression_key) || (!a.charm && (!fightable(a) || A->helpers.count>=kMostAllies)))return false;
    if(!a.charm){A->combat.setTeam(a.combat,0);A->enemy_ai[ai].quarrel.clear();A->enemy_ai[ai].quarrel.foe=kNoFoe;}
    a.charm=kSeconds;
    return true;
}

void updateHelpers(Actors* A,const CharacterController& player,const WorldCollision& world,float dt) {
    auto& h=A->helpers;
    h.count=0;
    for(int i=0;i<A->actor_count;++i) {
        Actor& a=A->actors[i];
        if(a.charm>0 && ((a.charm-=dt)<=0 || a.dead || !a.visit_enabled || player.health()<=0))release(A,a,i);
        if(a.ally() && a.aliveForGameplay() && h.count<kMostAllies)h.actor[h.count++]=int16_t(i);
    }
    if(!h.count) {
        if(!h.any)return;
        h.any=false;
        for(int i=0;i<A->enemy_ai_count;++i)A->enemy_ai[i].quarrel.clear();
        for(int i=0;i<A->boss_count;++i)A->bosses[i].quarrel.clear();
        for(auto& g:A->gargoyles)g.quarrel.clear();
        return;
    }
    if(!h.any) {
        h.any=true;
        for(int i=0;i<h.count;++i)if(auto* q=quarrelOf(A,h.actor[i])){q->clear();q->foe=kNoFoe;}
    }
    for(int i=0;i<A->enemy_ai_count;++i) {
        auto& ai=A->enemy_ai[i];
        if(ai.actor<0 || ai.actor>=A->actor_count)continue;
        const Actor& a=A->actors[ai.actor];
        if(!a.aliveForGameplay() || a.interaction_only || a.event_controlled || a.critical_reserved || a.ai_parked)continue;
        CharTransform t;
        if(!A->world.getTransform(a.ch,&t))continue;
        const auto& s=ai.controller.settings();
        const auto state=ai.controller.state();
        Eyes eyes;
        eyes.id=ai.actor;eyes.helper=a.ally();
        eyes.fights=a.ally()?ai.quarrel.foe!=kNoFoe:state!=HollowAiState::Idle && state!=HollowAiState::ReturnHome;
        eyes.feet=t.position+Vec3(0,a.sunk,0);eyes.yaw=2.f*std::atan2(t.rotation[1],t.rotation[3]);
        eyes.range=s.detection_range;eyes.vertical=s.vertical_range;
        eyes.cone=s.field_of_view_degrees*.5f*float(M_PI)/180.f;eyes.patience=s.lose_target_seconds;
        const int before=ai.quarrel.foe;
        choose(A,ai.quarrel,eyes,player,world,dt);
        if(ai.quarrel.foe==before)continue;
        ai.los_cached=ai.quarrel.foe!=kNoFoe && ai.quarrel.lost<=0;
        logf("AI target entity=%ld %d -> %d",(long)a.progression_key,before,int(ai.quarrel.foe));
    }
    for(int i=0;i<A->boss_count;++i) {
        auto& b=A->bosses[i];
        if(b.prop || !b.fighting())continue;
        Eyes eyes;
        eyes.id=kSourceBossLockId+i;eyes.fights=true;
        eyes.feet=b.actor.feet();eyes.yaw=b.actor.yaw();
        eyes.range=eyes.vertical=b.npc->profile.eye;eyes.cone=float(M_PI);eyes.patience=Quarrel::kKeep;
        const int before=b.quarrel.foe;
        choose(A,b.quarrel,eyes,player,world,dt);
        if(b.quarrel.foe!=before)logf("boss %lu target %d -> %d",(unsigned long)b.npc->key,before,int(b.quarrel.foe));
    }
    for(int i=0;i<2;++i) {
        auto& g=A->gargoyles[i];
        if(!g.fighting())continue;
        Eyes eyes;
        eyes.id=kGargoyleLockId+i;eyes.fights=true;
        eyes.feet=g.boss.feet();eyes.yaw=g.boss.yaw();
        eyes.range=eyes.vertical=kGargoyleEye;eyes.cone=float(M_PI);eyes.patience=Quarrel::kKeep;
        const int before=g.quarrel.foe;
        choose(A,g.quarrel,eyes,player,world,dt);
        if(g.quarrel.foe!=before)logf("Bell Gargoyle %d target %d -> %d",i,before,int(g.quarrel.foe));
    }
}

void applyQuarrelHit(Actors* A,const HitEvent& h,ProgressionState& progression,const WorldCollision& collision,uint32_t frame,DeferredLog* log) {
    const int from=idOfCombatant(A,h.attacker),to=idOfCombatant(A,h.target);
    if(from<0 || to<0 || from==to)return;
    SourceBoss* const striker=sourceBossOfLock(A,from);
    SourceBoss* const struck=sourceBossOfLock(A,to);
    const int gargoyle=gargoyleOfLock(from),torn=gargoyleOfLock(to);   // of the two, or -1
    const int striker_ai=striker || gargoyle>=0?-1:enemyAiForActor(A,from);
    if(!striker && gargoyle<0 && A->actors[from].parried_clip)return;
    // The attack row of the shot or of the blade's window.
    const uint32_t key=keyOf(A,from);
    const auto* shot=A->projectiles.shotOf(h);
    uint32_t id=0,row_key=key;
    Vec3 at=actorFeet(A,from);
    if(shot) {
        const auto by=ProjectilePool::phaseOf(h);
        row_key=bulletOwner(key);
        id=shotAttack(*shot,by,row_key);at=shot->from(by);
    } else {
        const auto* window=striker?striker->actor.attackOfSwing(h.swing):gargoyle>=0?A->gargoyles[gargoyle].boss.attackOfSwing(h.swing):
            striker_ai>=0 && A->enemy_ai[striker_ai].awake?A->enemy_ai[striker_ai].awake->tae_attack_driver.attackOfSwing(h.swing):nullptr;
        if(window)id=window->ref_id;
    }
    const auto* shared=id?sourceNpcAttack(id,row_key):nullptr;
    const uint32_t victim=keyOf(A,to);
    const auto* source=struck?&struck->npc->profile:sourceNpcVariant(victim);
    if(!shared || !source)return;
    const auto owned=ownedAttack(*shared,key);const auto* row=&owned;
    const float physical=damageAfterDefense(row->physical,source->defense[physicalDefenseIndex(row->attribute)]);
    const float element[3]={damageAfterDefense(row->magic,source->defense[4])*elementTaken(victim,0),
                            damageAfterDefense(row->fire,source->defense[5])*elementTaken(victim,1),
                            damageAfterDefense(row->lightning,source->defense[6])*elementTaken(victim,2)};
    float damage=physical+element[0]+element[1]+element[2];
    if(!ds::isFinite(damage) || damage<0)return;
    if(striker)striker->hit=true;
    else if(gargoyle>=0)A->gargoyles[gargoyle].hit=true;
    else if(striker_ai>=0)A->enemy_ai[striker_ai].attack_hit_pending=true;
    if(auto* q=quarrelOf(A,to))q->hurt(from);
    if(struck) {
        const float before=struck->controller.hp();
        const bool killed=struck->hurt(damage,struck->actor.bodyPartSource(h.part));
        log->add("quarrel %lu -> boss %lu attack=%lu HP=%.1f->%.1f dead=%u frame=%lu",(unsigned long)key,(unsigned long)struck->npc->key,
                 (unsigned long)id,before,struck->controller.hp(),unsigned(killed),(unsigned long)frame);
        return;
    }
    if(torn>=0) {
        auto& g=A->gargoyles[torn];
        const float before=g.controller.hp();
        const bool killed=receiveGargoyleHit(*A,unsigned(torn),damage,g.boss.bodyPartSource(h.part));
        log->add("quarrel %lu -> Bell Gargoyle %lu attack=%lu HP=%.1f->%.1f dead=%u frame=%lu",(unsigned long)key,(unsigned long)victim,
                 (unsigned long)id,before,g.controller.hp(),unsigned(killed),(unsigned long)frame);
        return;
    }
    Actor& a=A->actors[to];
    if(!a.touchable())return;
    const int ai_index=enemyAiForActor(A,to);
    auto* ai=ai_index>=0?&A->enemy_ai[ai_index]:nullptr;
    if(npcEvades(A,to)) {
        log->add("quarrel %lu -> %lu evaded frame=%lu",(unsigned long)key,(unsigned long)a.progression_key,(unsigned long)frame);
        return;
    }
    CharTransform t;
    if(!A->world.getTransform(a.ch,&t))return;
    const Vec3 gap=at-t.position;
    const float before=a.health,yaw=2.f*std::atan2(t.rotation[1],t.rotation[3]);
    if(ai && a.react<=0 && A->npc_attacks.phase(to)!=NpcAttackPhase::Attacking) {
        float cuts[3]={};
        npcGuardCuts(*ai,a.progression_key,cuts);
        float guarded=physical*(1-ai->guard.physicalCut()*.01f);
        for(int k=0;k<3;++k)guarded+=element[k]*(1-cuts[k]*.01f);
        bool broken=false;
        if(ai->guard.hit(std::sin(yaw)*gap.x+std::cos(yaw)*gap.z,row->unblockable,row->stamina,&damage,&broken,row->damage_level,-1,guarded)) {
            if(striker)striker->hit=broken;
            else if(gargoyle>=0)A->gargoyles[gargoyle].hit=broken;
            else if(striker_ai>=0 && !broken)A->enemy_ai[striker_ai].blocked_attack_pending=true;
            if(a.health>damage) {
                a.health=a.left(damage);a.engaged=true;
                ai->combat_events_pending|=hollowHitEvents(before,a.health,!broken);
                if(broken || ai->equipment.ready())npcGuardReaction(A,to,row->damage_level,broken);
                log->add("quarrel %lu -> %lu attack=%lu %s HP=%.1f->%.1f SP=%.0f frame=%lu",(unsigned long)key,(unsigned long)a.progression_key,
                         (unsigned long)id,broken?"guard broken":"blocked",before,a.health,ai->guard.stamina(),(unsigned long)frame);
                return;
            }
        }
    }
    if(damage<=0)return;
    const bool falls=before<=damage;
    const bool staggers=a.poise.hit(row->poise,source->poise,combat_source::kPoiseRecoverySeconds*(1+source->poise_recovery)) && !stanceFlag(A,a,24);
    if(falls || staggers) {
        A->world.setExternalSkinMatrices(a.ch,nullptr,0);
        if(ai)ai->guard_reacting=false;
        if(gap.x*gap.x+gap.z*gap.z>1e-4f)A->world.setYaw(a.ch,std::atan2(gap.x,gap.z));
    }
    const auto flinch=!staggers?NpcFlinch::None:row->damage_level<=1 || sourceHumanoid(a.progression_key)?NpcFlinch::Light:NpcFlinch::Heavy;
    const auto blow=receiveNpcBlow(A,to,damage,flinch,progression,collision);
    log->add("quarrel %lu -> %lu attack=%lu HP=%.1f->%.1f clip=%lu dead=%u souls=%lu frame=%lu",(unsigned long)key,(unsigned long)a.progression_key,
             (unsigned long)id,before,a.health,(unsigned long)blow.receiving,unsigned(a.dead),(unsigned long)blow.reward,(unsigned long)frame);
}
} // namespace ds::runtime
