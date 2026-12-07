#include "runtime/hellkite_integration.h"
#include "runtime/actor_integration.h"
#include "gameplay/progression/save_queue.h"
#include <cassert>
#include <cstdio>
#include <memory>
#include <filesystem>
#include <vector>
#include <unistd.h>
using namespace ds;using namespace ds::gameplay;using namespace ds::runtime;
static ProgressionState roundtrip(const ProgressionState& p) {
    AsylumSaveData save,decoded;save.progression=p.snapshot();std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);
    const auto n=AsylumSaveCodec::encode(save,bytes.data(),bytes.size());assert(n&&AsylumSaveCodec::decode(bytes.data(),n,&decoded));
    ProgressionState result;assert(result.restore(decoded.progression));return result;
}
static void transactions() {
    using Phase=HellkiteBattle::Phase;
    ProgressionState p;p.newGame(7);assert(p.enterMap(1001));assert(p.setFlag(hellkite_source::kEntrySeen));
    HellkiteBattle b;b.reset(p);assert(b.hp()==2208&&!b.tailSevered());
    // Source weak head/proximal tail multiply HP, but do not reduce the cut part.
    assert(b.receive(20,62)==30&&b.tailHp()==200);assert(b.receive(20,4)==30&&b.tailHp()==200);
    assert(b.descend(p));b.advance(hellkite_source::kDescentSeconds);assert(b.phaseReady());b.finishPhase(p);assert(b.ground());
    b.protect(true);assert(b.receive(100,14)==150&&b.tailHp()==50);b.receive(40,20);assert(b.tailHp()==0&&!b.resolve(p));
    b.protect(false);assert(!b.resolve(p)); // source requires a player attack after the suppression window
    b.receive(1,0);assert(b.resolve(p)==8010);assert(b.severAtSignal(p));assert(!b.severAtSignal(p));
    assert(settleEventLot(p,hellkite_source::kTailSevered,hellkite_source::kTailLot)==ProgressionState::LotResult::Awarded);
    assert(p.quantity(ItemKind::Weapon,211000)==1&&p.flag(51010980));
    assert(settleEventLot(p,hellkite_source::kTailSevered,hellkite_source::kTailLot)==ProgressionState::LotResult::AlreadyAwarded);
    const float hp=b.hp();assert(!b.receive(500,48)&&b.hp()==hp);b.finishPhase(p);assert(b.phase()==Phase::Ground);
    auto continued=roundtrip(p);continued.resetEnemyDefeats();b.reset(continued);assert(b.ground()&&b.tailSevered());
    b.returnToPerch();b.advance(hellkite_source::kReturnSeconds);assert(b.phaseReady());b.finishPhase(continued);assert(!continued.flag(11015311));
    assert(b.descend(continued));b.advance(hellkite_source::kDescentSeconds);b.finishPhase(continued);
    b.receive(10000,0);assert(b.resolve(continued)==2200&&continued.souls()==10000&&continued.flag(11010900));
    assert(!b.resolve(continued)&&!b.receive(100,0));
    // Player-death receipt moves exactly these souls to the bloodstain, without
    // clearing the dragon's defeat/tail/item receipt. Unload during death is safe.
    assert(continued.loseSouls({1,2,3}));continued=roundtrip(continued);continued.resetEnemyDefeats();b.reset(continued);
    assert(b.phase()==Phase::Defeated&&continued.souls()==0&&continued.quantity(ItemKind::Weapon,211000)==1);
    assert(!finishSoulEvent(continued,11010900,10000));
    ProgressionState perched;perched.newGame(3);perched.setFlag(hellkite_source::kEntrySeen);b.reset(perched);
    b.receive(10000,0);assert(b.resolve(perched)==7007&&perched.flag(11015310)&&!perched.flag(11010900)&&perched.souls()==0);
    perched=roundtrip(perched);b.reset(perched);assert(b.phase()==Phase::Dying&&b.deathAtSignal(perched));
    assert(perched.souls()==10000&&!b.deathAtSignal(perched));b.finishPhase(perched);assert(b.phase()==Phase::Defeated);
    ProgressionState full;full.newGame(1);assert(full.setFlag(11015301));
    for(unsigned i=0;full.snapshot().goods_count<ProgressionState::kMaxGoods;++i)assert(full.add(900000+i,1));
    assert(settleEventLot(full,11015301,34310000)==ProgressionState::LotResult::Capacity);assert(!full.flag(51010980));
    full=roundtrip(full);full.resetEnemyDefeats();assert(full.consume(900000));
    assert(settleEventLot(full,11015301,34310000)==ProgressionState::LotResult::Awarded);
    assert(full.quantity(ItemKind::Weapon,211000)==1&&full.flag(51010980));
    char directory[]="/tmp/ds-hellkite-save-XXXXXX";assert(mkdtemp(directory));
    const std::string parent=std::string(directory)+"/missing",path=parent+"/state.bin";
    ProgressionSaveQueue queue;assert(queue.init(path.c_str()));AsylumSaveData save;save.progression=full.snapshot();
    assert(queue.submit(save,full.revision())&&queue.serviceOne());assert(queue.failures()==1&&!queue.writtenRevision());
    std::filesystem::create_directory(parent);assert(queue.submit(save,full.revision())&&queue.serviceOne());
    assert(queue.writtenRevision()==full.revision());AsylumSaveData loaded;assert(AsylumSaveCodec::loadFile(path.c_str(),&loaded));
    ProgressionState restored;assert(restored.restore(loaded.progression));assert(restored.quantity(ItemKind::Weapon,211000)==1&&restored.flag(51010980));
    assert(settleEventLot(restored,11015301,34310000)==ProgressionState::LotResult::AlreadyAwarded);
    std::filesystem::remove_all(directory);
    std::puts("HOST transactions PASS: parts/head/tail, capacity retry, same-snapshot write failure/retry, player-death receipt, rest/Continue/unload");
}
static void sourceAndContacts(const char* root) {
    auto owned=std::make_unique<Actors>();auto& a=*owned;CharacterData model;
    const std::string path=std::string(root)+"/maps/m10_01_00_00/chars/c3430/c3430.dsa";
    assert(loadCharacter(path.c_str(),&model)==LoadError::None);assert(model.body_volume_count==64);
    assert(a.anim.init()&&a.world.init(&a.anim)&&a.combat.init(8,16));
    const int id=a.world.addModel(&model,"c3430");assert(id>=0&&a.hellkite_boss.spawn(&a.world,&a.anim,&a.combat,id,{0,0,0},0,2));
    a.hellkite_actor=a.hellkite_boss.handle();assert(a.hellkite_boss.playClip(0,true,0));
    a.anim.update(.016f);a.anim.evaluate();BossMoveInput move;move.root_motion=false;a.hellkite_boss.update(nullptr,{},move);
    const BodyPart* parts;assert(a.hellkite_boss.bodyParts(&parts)==64);
    const int attacker=a.combat.add({.1f,.2f,0},{0,0,0});const int swing=a.combat.beginSwing(attacker);
    const auto target=parts[48];assert(a.combat.sweepTarget(swing,a.hellkite_boss.combatant(),target.a,target.b,target.a,target.b,.01f)>0);
    assert(!a.combat.sweepTarget(swing,a.hellkite_boss.combatant(),target.a,target.b,target.a,target.b,.01f));
    HitEvent hits[8];const auto count=a.combat.takeHits(hits,8);assert(count==1);assert(a.hellkite_boss.bodyPartSource(hits[0].part)>=0);
    // Exercise the production receiving dispatcher, not just PartDamage's math.
    // Native presentation remains a separate acceptance channel.
    ProgressionState receiving;receiving.newGame(9);assert(receiving.enterMap(1001));
    assert(receiving.setFlag(hellkite_source::kEntrySeen)&&receiving.setFlag(hellkite_source::kGroundFlag));
    a.hellkite_battle.reset(receiving);a.player_combat=attacker;
    CharacterController player;StaticWorldCollision unused_floor;DeferredLog log;
    a.combat.endSwing(swing);
    ProjectileSpec shot;shot.speed=shot.max_speed=10;shot.lifetime=1;shot.range=20;shot.radius=.02f;
    shot.source_physical=400;shot.attribute=3;
    const auto tail_point=(parts[20].a+parts[20].b)*.5f;
    assert(a.projectiles.spawn(a.combat,attacker,tail_point,{1,0,0},shot));
    assert(a.combat.sweepTarget(a.projectiles.shots()[0].swing,a.hellkite_boss.combatant(),tail_point,tail_point,tail_point,tail_point,.01f)==1);
    applyHits(&a,&player,receiving,unused_floor,1,&log);
    std::printf("receiving witness visible=%d hp=%.3f tail=%.3f log=%s\n",a.world.visible(a.hellkite_actor),a.hellkite_battle.hp(),a.hellkite_battle.tailHp(),log.text);
    assert(a.hellkite_battle.hp()<hellkite_source::kHp&&a.hellkite_battle.tailHp()<200);
    const float received_hp=a.hellkite_battle.hp();
    applyHits(&a,&player,receiving,unused_floor,2,&log);assert(a.hellkite_battle.hp()==received_hp);
    assert(a.hellkite_battle.phase()==HellkiteBattle::Phase::CutGround&&a.hellkite_boss.clipState().anim_id==8010);
    assert(a.hellkite_battle.severAtSignal(receiving));a.hellkite_battle.finishPhase(receiving);
    assert(a.hellkite_boss.playClip(0,true,0));
    a.projectiles.reset(a.combat);shot.source_physical=10000;
    const auto core=(parts[0].a+parts[0].b)*.5f;
    assert(a.projectiles.spawn(a.combat,attacker,core,{1,0,0},shot));
    assert(a.combat.sweepTarget(a.projectiles.shots()[0].swing,a.hellkite_boss.combatant(),core,core,core,core,.01f)==1);
    applyHits(&a,&player,receiving,unused_floor,3,&log);
    assert(receiving.flag(hellkite_source::kDead)&&receiving.souls()==10000&&a.hellkite_boss.clipState().anim_id==2200);
    applyHits(&a,&player,receiving,unused_floor,4,&log);assert(receiving.souls()==10000);
    std::puts("HOST production applyHits PASS: real source body20 -> sever reaction8010; body0 -> death2200 and souls exactly once");
    a.hellkite_boss.setHittable(true);
    applyHellkiteTailMask(a);a.hellkite_boss.update(nullptr,{},move);assert(a.hellkite_boss.bodyParts(&parts)==60);
    for(unsigned i=0;i<60;++i)assert(!(hellkite_source::kTailVolumes&(uint64_t{1}<<a.hellkite_boss.bodyPartSource(i))));
    unsigned windows=0;
    for(unsigned i=0;i<model.anim_count;++i)for(unsigned j=0;j<model.anims[i].event_count;++j) {
        // Intro/flyby have no direct attack admission in the preserved runtime.
        if(model.anims[i].id==7005 || model.anims[i].id==7012)continue;
        const auto& e=model.events[model.anims[i].first_event+j];if(e.type!=1)continue;
        uint32_t judge;memcpy(&judge,e.params+8,4);const auto* attack=findAttack(model,judge);
        if(!attack || !hellkite_source::groundAttack(attack->ref_id))
            std::fprintf(stderr,"unbound test window clip=%u judge=%u attack=%u\n",model.anims[i].id,judge,attack?attack->ref_id:0);
        assert(attack&&hellkite_source::groundAttack(attack->ref_id));++windows;
    }
    assert(windows>20);cancelHellkiteAttacks(a);const TaeAttackDriver::Window* active;assert(!a.hellkite_boss.activeAttacks(&active));
    assert(a.original_ai.load((std::string(root)+"/ai/original.dai").c_str(),1));
    assert(a.original_ai.loadData((std::string(root)+"/ai/original.aip").c_str(),"m10_01_00_00"));
    SourceBossProfile profile;profile.hp=hellkite_source::kHp;profile.point_body_radius=hellkite_source::kBodyRadius;profile.source_only=true;
    assert(a.hellkite_controller.configureSource(profile));assert(a.hellkite_ai.attachSource(a.original_ai,a.hellkite_controller,"m10_01_00_00",1010300,343000,343000));
    a.hellkite_controller.reset();a.hellkite_controller.enterEncounter();assert(a.hellkite_controller.resumeSourceEncounter());
    AsylumDemonInput input;input.dt=1.f/30;input.boss_feet={9.144f,9.f,48.007f};input.player_feet={0.f,9.f,70.f};
    input.source_home_known=true;input.source_home=input.boss_feet;input.known_parts=1;input.health_ratio=.8f;
    // One short original-Lua sequence, then source return and severed-tail replan.
    for(unsigned i=0;i<90;++i) {
        if(i==30){input.broken_parts=1;a.hellkite_ai.replan();a.hellkite_controller.replanSource();}
        if(i==60){input.source_event_request=1;a.hellkite_ai.replan();a.hellkite_controller.replanSource();}
        a.hellkite_ai.advance(input.dt);const auto cmd=a.hellkite_controller.update(input);
        if(cmd.play_clip){assert(a.hellkite_boss.hasClip(cmd.clip_id));input.clip_id=cmd.clip_id;input.clip_time=0;}
        input.clip_time+=input.dt;input.clip_finished=input.clip_time>=.4f;
        if(a.hellkite_ai.error())std::fprintf(stderr,"AI error: %s\n",a.hellkite_ai.error());assert(!a.hellkite_ai.error());
    }
    // Native ground-2 reached Act17 in the overlap of these source regions.
    // It tests POINT_EVENT, not the player; both facing branches must retain
    // the chosen event point on the queued Turn goal.
    OriginalAiInput directional;directional.positions_valid=true;directional.known_parts=1;
    Vec3 first,second,event;const auto* data=a.original_ai.data();
    assert(data->point(1012750,first)&&data->point(1012751,second)&&data->point(1012711,event));
    directional.feet=(first+second)*.5f;directional.player=directional.feet+Vec3(0,0,2);
    directional.home=directional.feet;directional.distance=2;
    bool inside=false;assert(data->contains(1012750,directional.feet,inside)&&inside);
    assert(data->contains(1012751,directional.feet,inside)&&inside);
    for(unsigned facing=0;facing<2;++facing) {
        a.original_ai.reset(0);const Vec3 delta=event-directional.feet;
        directional.yaw=std::atan2(delta.x,delta.z)+float(facing)*3.14159265359f;
        bool reached=false;
        for(unsigned attempt=0;attempt<32&&!reached;++attempt) {
            OriginalGoalPlan plan;assert(a.original_ai.decide(0,directional,plan));
            for(unsigned i=0;i<plan.count;++i)if(plan.goals[i].count&&plan.goals[i].params[0]==102) {
                assert(plan.goals[i].event_target==(facing?1012710u:1012711u));reached=true;
            }
        }
        assert(reached);
    }
    printf("HOST source/contact PASS: windows=%u 64->60 bodies, source AI decisions=%u Act17 POINT_EVENT both directions PASS size Actors=%zu BossActor=%zu OriginalGoal=%zu\n",windows,a.hellkite_ai.decisions(),sizeof(Actors),sizeof(BossActor),sizeof(OriginalGoal));
    a.hellkite_boss.release();a.world.shutdown();a.anim.shutdown();a.original_ai.shutdown();freeCharacter(&model);
}
int main(int argc,char** argv){setvbuf(stdout,nullptr,_IONBF,0);assert(argc==2);transactions();sourceAndContacts(argv[1]);}
