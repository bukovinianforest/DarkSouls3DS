#include "gameplay/combat/attack_feedback.h"
#include "gameplay/combat/npc_guard.h"
#include "engine/combat/combat_world.h"

// Real CombatWorld sweeps and original bytecode, with synthetic host positions/clocks.
// These prove event delivery/decisions, not a physical gameplay acceptance run.
static int testCombatReactions(const char* pack) {
    OriginalAi vm;
    CHECK(sizeof(AttackWindowFeedback)<=4);
    ds::CombatWorld combat;CHECK(combat.init(4));
    ds::CombatantDesc desc;const int player=combat.add(desc,ds::Vec3());
    desc.team=1;const int enemy=combat.add(desc,ds::Vec3(0,0,0.8f));CHECK(player>=0&&enemy>=0);
    auto window=[&](bool hit)->int {
        const int swing=combat.beginSwing(player);CHECK(swing>=0);
        const ds::Vec3 a(hit?0.f:5.f,0.5f,0.8f),b=a+ds::Vec3(0,1,0);
        AttackWindowFeedback feedback;
        const uint32_t n=combat.sweep(swing,a,b,a,b,0.1f);CHECK(n==unsigned(hit));
        feedback.sample(.2f,.1f,.3f,n);
        CHECK(!feedback.resolveMiss(.3f,.3f));
        const bool missed=feedback.resolveMiss(.31f,.3f);
        CHECK(missed==!hit);CHECK(!feedback.resolveMiss(.5f,.3f));
        // CombatWorld deduplicates contact; a later zero-result sweep must not erase it.
        feedback.sample(.25f,.1f,.3f,combat.sweep(swing,a,b,a,b,.1f));
        CHECK(!feedback.resolveMiss(.6f,.3f));combat.endSwing(swing);
        ds::HitEvent events[4];combat.takeHits(events,4);
        return 0;
    };
    CHECK(window(false)==0);CHECK(window(true)==0);
    AttackWindowFeedback missing,cancelled,invalid;
    CHECK(!missing.resolveMiss(.5f,.3f)); // entire active window skipped/unevaluated
    cancelled.sample(.2f,.1f,.3f,0);cancelled.cancel();CHECK(!cancelled.resolveMiss(.5f,.3f));
    cancelled=AttackWindowFeedback();cancelled.sample(.2f,.1f,.3f,0);CHECK(cancelled.resolveMiss(.5f,.3f));
    invalid.sample(NAN,.1f,.3f,0);invalid.sample(.2f,.4f,.3f,0);
    CHECK(!invalid.resolveMiss(NAN,.3f));CHECK(!invalid.resolveMiss(.5f,-1));CHECK(!invalid.resolveMiss(.5f,.3f));
    AttackWindowFeedback contacts;
    contacts.sample(.2f,.1f,.3f,1);contacts.sample(.25f,.1f,.3f,0);CHECK(!contacts.resolveMiss(.5f,.3f));

    // Exactly the masks emitted by the existing FSM, including visibility and reset boundaries.
    struct Seen {uint32_t mask=0,calls=0;bool handled=false;} seen;
    HollowAiSettings settings;settings.reaction_delay=0;settings.melee=HollowMeleePolicy::Sword;settings.source_context=&seen;
    settings.source_interrupt=[](void* ptr,const HollowAiInput&,uint32_t mask,HollowMeleePlan& out,bool& handled) {
        auto& s=*static_cast<Seen*>(ptr);s.mask=mask;++s.calls;handled=s.handled;
        if(handled){out={};out.count=1;out.clips[0]=3000;out.reach=2;}
        return true;
    };
    HollowAiController controller;CHECK(controller.init(settings));
    HollowAiInput input;input.player=ds::Vec3(0,0,.8f);input.dt=1.f/30;input.line_of_sight=true;
    for(int i=0;i<5;++i)controller.update(input);
    input.combat_events=HollowPlayerMiss;seen.handled=true;
    auto out=controller.update(input);CHECK(seen.mask==HollowPlayerMiss&&out.cancel_attack&&out.attack_clip==3000);
    seen.handled=false;input.combat_events=0;controller.update(input);CHECK(seen.mask==0);
    input.combat_events=HollowPlayerMiss;input.line_of_sight=false;
    out=controller.update(input);CHECK(seen.mask==0&&!out.cancel_attack);
    input.line_of_sight=true;input.yaw=3.14159265f;
    controller.update(input);CHECK(seen.mask==0);input.yaw=0;
    input.line_of_sight=true;input.combat_events=HollowSuccessGuard;
    controller.update(input);CHECK(seen.mask==HollowSuccessGuard);
    input.combat_events=HollowTargetGuardBreak;controller.update(input);CHECK(seen.mask==HollowTargetGuardBreak);
    input.combat_events=HollowTargetShot;controller.update(input);CHECK(seen.mask==HollowTargetShot);
    input.line_of_sight=false;controller.update(input);CHECK(seen.mask==0);
    input.line_of_sight=true;input.combat_events=0;input.player_guarding=true;
    controller.update(input);CHECK(seen.mask==(HollowGuardBegin|HollowTargetIsGuard));
    controller.update(input);CHECK(seen.mask==0); // edge, not an interrupt storm while held
    input.player_guarding=false;controller.update(input);CHECK(seen.mask==HollowGuardFinish);
    input.combat_events=HollowPlayerMiss;input.staggered=true;
    const auto before_stagger=seen.calls;controller.update(input);CHECK(seen.calls==before_stagger);
    input.staggered=false;input.combat_events=0;controller.update(input);CHECK(!(seen.mask&HollowPlayerMiss));
    const auto before=seen.calls;input.dead=true;controller.update(input);CHECK(seen.calls==before);
    controller.reset(ds::Vec3());input.dead=false;input.combat_events=0;controller.update(input);
    CHECK(seen.calls==before); // no stale contact crosses death/respawn

    // After a real receiving reaction, Lua owns the first combat command just
    // as it does after acquisition/recovery. A generic Chase frame can steer
    // sideways to a nav waypoint and lose the still-visible close attacker.
    for(bool visible:{false,true}) {
        unsigned plans=0;HollowAiSettings resumed;resumed.source_context=&plans;
        resumed.source_plan=[](void* ptr,const HollowAiInput&,HollowMeleePlan& plan) {
            ++*static_cast<unsigned*>(ptr);plan={};plan.count=1;
            plan.clips[0]=233000;plan.reach=2;plan.source_attack=true;return true;
        };
        HollowAiController hit;CHECK(hit.init(resumed));
        HollowAiInput receiving;receiving.player={0,0,.8f};receiving.dt=1.f/60;
        receiving.line_of_sight=visible;receiving.staggered=true;
        hit.update(receiving);CHECK(plans==0);
        receiving.staggered=false;const auto resumed_command=hit.update(receiving);
        CHECK(plans==unsigned(visible));
        if(visible)CHECK(resumed_command.attack_clip==233000 && resumed_command.may_attack && !resumed_command.move);
        else CHECK(!resumed_command.may_attack);
    }

    CHECK(vm.load(pack));
    for(uint32_t goal:{250000u,250001u,255001u}) {
        OriginalHollow source;HollowAiSettings s;s.reaction_delay=0;
        s.melee=goal==250000?HollowMeleePolicy::Sword:goal==250001?HollowMeleePolicy::Torch:HollowMeleePolicy::Heavy;
        const uint32_t entity=goal==250000?1810103:goal==250001?1810201:1810113;
        const auto* variant=combat_source::npcVariant(entity);CHECK(variant&&variant->goal==goal);
        s.animation_offset=variant->offset;
        CHECK(source.attach(vm,entity,goal,variant->think,2,variant->admirer));source.configure(s);
        HollowAiController ai;CHECK(ai.init(s));
        HollowAiInput in;in.player=ds::Vec3(0,0,.8f);in.dt=1.f/30;in.line_of_sight=true;
        for(int i=0;i<8;++i)ai.update(in);CHECK(!source.error());
        const uint32_t event=goal==255001?HollowSuccessGuard:HollowPlayerMiss;
        const unsigned first=source.interruptCalls(),responses=source.interruptResponses();
        for(int i=0;i<100;++i) {
            in.combat_events=event;source.advance(in.dt);ai.update(in);
            CHECK(!source.error());
            in.combat_events=0;source.advance(in.dt);ai.update(in);
        }
        CHECK(source.interruptCalls()-first==100);
        CHECK(source.interruptResponses()>responses&&source.interruptResponses()-responses<100);
        const auto count=source.interruptCalls();in.line_of_sight=false;in.combat_events=HollowPlayerMiss;
        ai.update(in);CHECK(source.interruptCalls()==count);
        std::printf("Original combat response goal=%u event=0x%x: %u/100 source reactions\n",goal,event,source.interruptResponses()-responses);
    }

    // Actual non-stagger HP loss now reaches the original Damaged helper. Heavy
    // shield chip can carry Damaged and SuccessGuard in the same source callback.
    for(uint32_t goal:{250000u,250001u,255001u}) {
        OriginalHollow source;HollowAiSettings s;s.reaction_delay=0;
        s.melee=goal==250000?HollowMeleePolicy::Sword:goal==250001?HollowMeleePolicy::Torch:HollowMeleePolicy::Heavy;
        const uint32_t entity=goal==250000?1810103:goal==250001?1810201:1810113;
        const auto* variant=combat_source::npcVariant(entity);CHECK(variant);
        s.animation_offset=variant->offset;
        CHECK(source.attach(vm,entity,goal,variant->think,2,variant->admirer));source.configure(s);
        HollowAiController ai;CHECK(ai.init(s));HollowAiInput in;
        in.player=ds::Vec3(0,0,.8f);in.dt=1.f/30;in.line_of_sight=true;in.damage_events_valid=true;
        for(int i=0;i<8;++i)ai.update(in);
        const unsigned first=source.interruptCalls(),responses=source.interruptResponses();
        for(int i=0;i<100;++i) {
            in.combat_events=hollowHitEvents(100,96,goal==255001);
            source.advance(in.dt);ai.update(in);CHECK(!source.error());
            in.combat_events=0;source.advance(in.dt);ai.update(in);CHECK(!source.error());
        }
        CHECK(source.interruptCalls()-first==100);
        CHECK(source.interruptResponses()>responses&&source.interruptResponses()-responses<100);
        const auto calls=source.interruptCalls();ai.update(in);CHECK(source.interruptCalls()==calls);
        in.dead=true;in.combat_events=HollowDamaged;ai.update(in);CHECK(source.interruptCalls()==calls);
        ai.reset(ds::Vec3());in.dead=false;in.combat_events=0;ai.update(in);CHECK(source.interruptCalls()==calls);
        std::printf("Original non-stagger damage goal=%u: %u/100 source responses\n",goal,source.interruptResponses()-responses);
    }

    // A real source shield block is distinguishable from guard break or an unblockable hit.
    NpcGuard guard;guard.reset(combat_source::npcVariant(1810113));guard.update(true,false,1);
    CHECK(guard.active());float damage=10;bool broken=false;
    CHECK(!guard.hit(-1,false,1,&damage,&broken)&&damage==10);
    CHECK(guard.hit(1,false,1,&damage,&broken)&&!broken&&damage<10);
    damage=10;CHECK(!guard.hit(1,true,1,&damage,&broken)&&damage==10);
    CHECK(guard.hit(1,false,10000,&damage,&broken)&&broken&&!guard.active());
    std::puts("Combat feedback: actual sweep hit/miss, cancellation, one-shot masks, source responses, guard and reset passed");
    return 0;
}
