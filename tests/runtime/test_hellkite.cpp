#include "gameplay/boss/hellkite_encounter.h"
#include "gameplay/combat/npc_source.h"
#include "engine/anim/pose.h"
#include "engine/anim/animation.h"
#include "engine/scene/character_world.h"
#include "engine/combat/combat_world.h"
#include "gameplay/combat/equipment_combat.h"
#include <cassert>
#include <cstdio>
#include <vector>
#include <string>
#include <limits>
using namespace ds;using namespace ds::gameplay;
static void perchChoices() {
    HellkitePerch perch;
    // Ladder not released: A/C are inactive. B/D remain source triggers.
    perch.observe(0,1|4,false);assert(!perch.ready());
    perch.observe(0,1,true);assert(perch.ready());
    unsigned count[5]{};
    for(unsigned ticket=0;ticket<20;++ticket) {
        const auto* c=perch.choice(ticket);assert(c);
        const uint32_t ids[]={7004,7008,7009,7011,7006};
        for(unsigned i=0;i<5;++i)if(c->action==ids[i])++count[i];
    }
    assert(count[0]==6&&count[1]==6&&count[2]==2&&count[3]==4&&count[4]==2);
    assert(!perch.choice(20));
    assert(perch.begin(perch.choice(18))&&perch.clip()==7006);
    perch.observe(1,0,false);assert(perch.active()&&!perch.ready());
    assert(!perch.advance(std::numeric_limits<float>::infinity()));
    assert(!perch.advance(-1)&&!perch.advance(2.99f));
    assert(perch.advance(.02f)&&!perch.active());
    perch.observe(0,2,false);assert(perch.choice(3)->action==7009&&perch.choice(4)->action==7006);
    assert(perch.begin(perch.choice(0)));assert(!perch.advance(5.99f));assert(perch.advance(.02f));
    perch.observe(0,8,false);assert(perch.choice(18)->action==7010);
    assert(!perch.begin(perch.choice(18)));perch.defer();assert(!perch.ready());
    perch.observe(10,8,false);assert(!perch.ready()); // no ground reroll
    perch.observe(0,0,false);perch.observe(0,8,false);assert(perch.ready());
    perch.reset();perch.observe(19.9f,1u<<5,true);assert(!perch.ready());
    perch.observe(0,0,true);perch.observe(.2f,1u<<5,true);assert(!perch.ready());
    perch.observe(19.9f,1u<<5,true);assert(perch.choice(0)->action==7010);
    perch.reset();assert(!perch.active()&&!perch.ready());
    perch.observe(0,1|2,true);assert(!perch.choice(0)); // conflicting event results stay OPEN
}
int main(int argc,char**argv) {
    setvbuf(stdout,nullptr,_IONBF,0);
    assert(argc==2);perchChoices();ProgressionState p;p.newGame(17);assert(p.enterMap(1001));
    HellkiteEncounter e;e.reset(p);using State=HellkiteEncounter::State;
    assert(e.state()==State::WaitingFlyby&&!e.beginEntry(p,true,false));
    assert(!e.beginFlyby(p,false)&&e.beginFlyby(p,true));assert(p.flag(11010790));
    e.finishFlyby();assert(e.state()==State::WaitingBridge&&!e.beginEntry(p,true,true));
    assert(e.beginEntry(p,true,false));assert(p.flag(11010791)&&p.flag(11010780));e.finishEntry();
    AsylumSaveData save,decoded;save.progression=p.snapshot();
    std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);
    const auto n=AsylumSaveCodec::encode(save,bytes.data(),bytes.size());assert(n);
    assert(AsylumSaveCodec::decode(bytes.data(),n,&decoded));assert(p.restore(decoded.progression));
    p.resetEnemyDefeats();e.reset(p);assert(e.state()==State::Perched);
    assert(!e.beginEntry(p,true,false));assert(p.setFlag(11010900));e.reset(p);assert(e.state()==State::Absent);
    // Source ordinary bridge kills use the existing visit dedup/reset contract.
    static_assert(sizeof(burg_encounter::kBridgeKeys)/sizeof(uint32_t)==10);
    for(uint32_t key:burg_encounter::kBridgeKeys) {
        const auto* npc=burg_encounter::byKey(key);assert(npc && !npc->profile.no_respawn);
        const auto before=p.souls();assert(p.defeatEnemy(key)==npc->souls);
        assert(!p.defeatEnemy(key) && p.souls()==before+npc->souls);
    }
    p.resetEnemyDefeats();for(uint32_t key:burg_encounter::kBridgeKeys)assert(!p.enemyDefeated(key));
    CharacterData c;assert(loadCharacter(argv[1],&c)==LoadError::None);
    AnimationSystem anim;assert(anim.init());const int m=anim.registerModel(&c);assert(m>=0);
    int entry=-1;for(unsigned i=0;i<c.anim_count;++i) {
        if(c.anims[i].id==7005)entry=int(i);
        std::vector<Mat34> a(c.bone_count),b(c.bone_count),skin(c.bone_count);
        evaluatePose(c,int(i),0,a.data(),skin.data());evaluatePose(c,int(i),c.anims[i].duration*.6f,b.data(),skin.data());
        float difference=0;for(unsigned k=0;k<c.bone_count;++k)for(unsigned r=0;r<3;++r)for(unsigned s=0;s<4;++s)
            difference=std::fmax(difference,std::fabs(a[k].m[r][s]-b[k].m[r][s]));
        assert(difference>.000001f);printf("Hellkite keyed clip%u motion=%.7f\n",c.anims[i].id,difference);
    }
    assert(entry>=0);const auto* origin=&hellkite_source::kRegions[0];const hellkite_source::Region* perch=nullptr;
    for(const auto& r:hellkite_source::kRegions){if(r.id==1012302)origin=&r;if(r.id==1012310)perch=&r;}
    assert(perch);Vec3 delta;assert(rootMotionDelta(c,unsigned(entry),0,c.anims[entry].duration,&delta));
    const float cs=std::cos(origin->yaw),sn=std::sin(origin->yaw);
    const Vec3 end=origin->point+Vec3(cs*delta.x+sn*delta.z,delta.y,-sn*delta.x+cs*delta.z);
    printf("Source7005 root endpoint=(%.7f %.7f %.7f) destination1012310=(%.7f %.7f %.7f) error=%.7f\n",end.x,end.y,end.z,perch->point.x,perch->point.y,perch->point.z,length(end-perch->point));
    // Event11010791 explicitly Move()s to1012310 after395frames. Its authoring
    // anchor is distinct from the extracted root endpoint; do not invent a
    // trajectory correction to make those two points equal.
    assert(std::fabs(c.anims[entry].duration-395.f/30)<.00001f);
    assert(rootMotionDelta(c,unsigned(entry),0,hellkite_source::kBreathTime,&delta));
    CharTransform world;world.position=origin->point+Vec3(cs*delta.x+sn*delta.z,delta.y,-sn*delta.x+cs*delta.z);quatFromYaw(origin->yaw,world.rotation);
    std::vector<Mat34> pose(c.bone_count),skin(c.bone_count);evaluatePose(c,entry,hellkite_source::kBreathTime,pose.data(),skin.data());
    PoseSource source;source.model=pose.data();Vec3 mouth;bool found=false;
    for(unsigned i=0;i<c.dummy_count;++i)if(c.dummies[i].ref_id==10)found=dummyWorldPosition(c,i,source,transformMatrix(world),&mouth);
    assert(found);HellkiteFire fire;assert(fire.start(mouth,origin->yaw));
    printf("Source fire mouth=(%.7f %.7f %.7f) dummies=%u paths=%u\n",mouth.x,mouth.y,mouth.z,fire.selectedDummies(),fire.pathCount());
    CombatWorld combat;assert(combat.init(4,8));
    const auto& first=burg_encounter::kNpcs[31];
    const std::string dragon_path=argv[1];const auto chars=dragon_path.rfind("/chars/");assert(chars!=std::string::npos);
    CharacterData hollow;assert(loadCharacter((dragon_path.substr(0,chars)+"/chars/c2550/c2550.dsa").c_str(),&hollow)==LoadError::None);
    Vec3 upper;bool placed=false;
    for(unsigned i=0;i<hollow.instance_count;++i)if(!std::strcmp(hollow.instances[i].name,first.part)) {upper=vec3(hollow.instances[i].pos);placed=true;}
    assert(placed);freeCharacter(&hollow);
    const int owner=combat.add({.01f,.02f,2},mouth);
    const int exposed=combat.add({first.radius,first.height,0},upper);
    // Vertical-cover probe uses the source lower-route floor height at the
    // same XZ: it is a test capsule, never a runtime placement or fixture NPC.
    const int below=combat.add({first.radius,first.height,0},{upper.x,4.56f,upper.z});
    assert(owner>=0&&exposed>=0&&below>=0);const int swing=combat.beginSwing(owner);assert(swing>=0);
    Vec3 initial;assert(fire.sample(1,0,initial));assert(length(initial-Vec3(mouth.x,hellkite_source::kHeight,mouth.z))<.00001f);
    unsigned samples=0,exposed_hits=0,below_hits=0;for(unsigned tick=0;tick<600 && fire.active();++tick) {
        const float previous=fire.time();
        fire.advance(1.f/30);
        for(unsigned path=0;path<fire.pathCount();++path) {Vec3 point,old;
            const bool live=fire.sample(path,fire.time(),point),was=fire.sample(path,previous,old);
            if(!live&&!was)continue;
            if(!live)point=old;
            if(!was)old=point;
            assert(std::isfinite(point.x)&&std::isfinite(point.y)&&std::isfinite(point.z));++samples;
            combat.sweep(swing,old,old,point,point,hellkite_source::kRadius);
        }
        HitEvent hit[8];const unsigned hits=combat.takeHits(hit,8);
        for(unsigned i=0;i<hits;++i){exposed_hits+=hit[i].target==exposed;below_hits+=hit[i].target==below;}
    }
    assert(samples>0&&!fire.active()&&exposed_hits==1&&!below_hits&&!combat.dropped());
    const float applied=damageAfterDefense(hellkite_source::kFire.fire,first.profile.defense[5]);
    assert(applied>=first.profile.hp); // Same source5200 receiving damage used by native integration.
    CharacterController player;
    player.damage(99.f);assert(player.health()>0);
    const auto hit=sourceNpcHit(5200,mouth,kNpcPhysicalScale,&player.combatSettings());
    assert(hit.damage>player.health());
    player.hit(hit);assert(player.health()==0&&player.state()==CharacterState::Dead);
    combat.endSwing(swing);assert(!combat.swingActive(swing));fire.reset();assert(!fire.active()&&!fire.pathCount());
    printf("Hellkite focused source/state/contact tests PASS bridge=%u path_samples=%u exposed=%u below=%u damage=%.5f\n",unsigned(sizeof(burg_encounter::kBridgeKeys)/sizeof(uint32_t)),samples,exposed_hits,below_hits,applied);
    // The four actual new HKX/TAE clips, direct volume bindings and distinct
    // propagation profiles. Synthetic capsules isolate repeat dedup and cover;
    // they are not native placements or proof of a travelled route.
    for(const auto& profile:hellkite_source::kPerchBreaths) {
        int clip=-1;for(unsigned i=0;i<c.anim_count;++i)if(c.anims[i].id==profile.clip)clip=int(i);
        assert(clip>=0);CharTransform transform;transform.position=perch->point;quatFromYaw(perch->yaw,transform.rotation);
        std::vector<Mat34> model(c.bone_count),skin(c.bone_count);
        evaluatePose(c,clip,profile.trigger,model.data(),skin.data());PoseSource pose;pose.model=model.data();
        Vec3 origin;bool bound=false;
        for(unsigned i=0;i<c.dummy_count;++i)if(c.dummies[i].ref_id==10)bound=dummyWorldPosition(c,i,pose,transformMatrix(transform),&origin);
        assert(bound&&fire.start(origin,perch->yaw,profile));
        Vec3 target;assert(fire.sample(1,.6f,target));
        combat.setPosition(exposed,{target.x,hellkite_source::kHeight-1,target.z});
        combat.setPosition(below,{target.x,4.56f,target.z});
        unsigned repeat_hits=0,cover_hits=0;
        for(unsigned repeat=0;repeat<2;++repeat) {
            assert(fire.start(origin,perch->yaw,profile));const int serial=combat.beginSwing(owner,3);
            for(unsigned tick=0;tick<900&&fire.active();++tick) {
                const float old=fire.time();fire.advance(1.f/30);
                for(unsigned path=0;path<fire.pathCount();++path) {
                    Vec3 a,b;const bool was=fire.sample(path,old,a),live=fire.sample(path,fire.time(),b);
                    if(!was&&!live)continue;if(!was)a=b;if(!live)b=a;
                    combat.sweep(serial,a,a,b,b,profile.radius);
                }
                HitEvent hits[8];const unsigned n=combat.takeHits(hits,8);
                for(unsigned i=0;i<n;++i){assert(hits[i].swing==serial);repeat_hits+=hits[i].target==exposed;cover_hits+=hits[i].target==below;}
            }
            assert(!fire.active());combat.endSwing(serial);assert(!combat.swingActive(serial));
        }
        assert(repeat_hits==2&&!cover_hits&&!combat.dropped());
        TaeAttackDriver driver;unsigned direct_hits=0;
        // Bind a target to an actual volume sampled at its authored window.
        const dsf::CharAttack* attack=nullptr;float t0=0,t1=0;
        const auto& a=c.anims[clip];
        for(unsigned i=0;i<a.event_count;++i) {
            const auto& event=c.events[a.first_event+i];if(event.type!=1)continue;
            uint32_t judge=0;std::memcpy(&judge,event.params+8,4);
            for(unsigned k=0;k<c.attack_count;++k)if(c.attacks[k].behavior_judge_id==judge)attack=&c.attacks[k];
            t0=event.start;t1=event.end;
        }
        assert(attack&&hellkite_source::attack(attack->ref_id));
        evaluatePose(c,clip,(t0+t1)*.5f,model.data(),skin.data());BodyPart volume[4];
        assert(attackVolumes(c,*attack,pose,transformMatrix(transform),volume));
        combat.setPosition(exposed,volume[0].a);combat.setEnabled(below,false);
        driver.update(combat,owner,c,clip,t0,(t0+t1)*.5f,pose,transformMatrix(transform));
        HitEvent hits[8];unsigned n=combat.takeHits(hits,8);
        for(unsigned i=0;i<n;++i){assert(driver.attackOfSwing(hits[i].swing)==attack);direct_hits+=hits[i].target==exposed;}
        assert(direct_hits==1);driver.endAll(combat);driver=TaeAttackDriver{};
        for(unsigned i=0;i<n;++i)assert(!driver.attackOfSwing(hits[i].swing)&&!combat.swingActive(hits[i].swing));
        combat.setEnabled(below,true);fire.reset();
        printf("Perch clip=%u propagation=%u direct=%u lower=%u lifecycle-cleared=1\n",profile.clip,repeat_hits,direct_hits,cover_hits);
    }
    printf("Hellkite repeat focused PASS\n");anim.shutdown();freeCharacter(&c);
}
