#include "gameplay/character/combat_chords.h"
#include "gameplay/ai/humanoid_equipment.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/testing/player_moveset_input.h"
#include <cstdio>
#include <cmath>
#include <tuple>
using namespace ds::gameplay;
static int checks=0,failed=0;
#define CHECK(x) do{++checks;if(!(x)){++failed;std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);}}while(0)
int main(){
    using C=CombatInputBuffer::Command;CombatChords chord;const CombatChords::Keys keys{1,2,4,8};
    auto e=chord.decode(6,6,0,keys);CHECK(e.command==C::WeaponSwitch && e.consumed==6);
    for(int i=0;i<50;++i)CHECK(chord.decode(0,6,0,keys).command==C::None);
    CHECK(chord.decode(0,2,4,keys).command==C::None);
    CHECK(chord.decode(4,6,0,keys).command==C::None); // release all before another chord
    chord.decode(0,0,6,keys);CHECK(chord.decode(3,3,0,keys).command==C::Kick);
    chord.decode(0,0,3,keys);CHECK(chord.decode(5,5,0,keys).command==C::JumpAttack);
    chord.reset();CHECK(chord.decode(4,15,0,keys).command==C::Parry);
    chord.reset();CHECK(chord.decode(2,2,0,keys).command==C::None); // ordinary R
    CHECK(chord.decode(1,3,0,keys).command==C::Kick);
    { // ZL (bit 16 here) is a dedicated parry button: one press, one parry; Y alone stays heavy.
        CombatChords z;const CombatChords::Keys zk{1,2,4,8,16};
        auto p=z.decode(16,16,0,zk);CHECK(p.command==C::Parry && p.consumed==16);
        CHECK(z.decode(0,16,0,zk).command==C::None);
        CHECK(z.decode(4,4,0,zk).command==C::None);
        CHECK(z.decode(4,4,0,keys).command==C::None);
    }
    chord.reset();CHECK(chord.decode(1,1,0,keys).command==C::None); // ordinary A
    CombatInputBuffer queue;queue.submit(C::WeaponSwitch);for(int i=0;i<24;++i)queue.advance(1.f/60);CHECK(queue.command()==C::None);
    HumanoidEquipment hands;CHECK(hands.configure(.2f,.3f,.4f,.5f));CHECK(hands.mode()==HumanoidWeaponMode::OneHand);
    CHECK(hands.start(8,-1)==91);CHECK(hands.mode()==HumanoidWeaponMode::OneHand);
    CHECK(hands.activeClip()==91);CHECK(hands.sample(91,.4f,true,.4f)==30);CHECK(hands.mode()==HumanoidWeaponMode::RightTwoHand);
    CHECK(hands.sample(30,.5f,true,.5f)==0);CHECK(hands.result()==HumanoidEquipment::Result::Completed);
    CHECK(hands.start(8,-1)==40);CHECK(hands.sample(40,.2f,true,.2f)==86);CHECK(hands.mode()==HumanoidWeaponMode::RightTwoHand);
    CHECK(hands.sample(86,.3f,true,.3f)==0);CHECK(hands.mode()==HumanoidWeaponMode::OneHand);
    CHECK(hands.start(8,-1)==91);hands.cancel();CHECK(hands.mode()==HumanoidWeaponMode::OneHand);
    CharacterStats stats{};const auto one=equippedKnightAttack(202000,233000,stats);const auto two=equippedKnightAttack(202000,234000,stats,true);
    CHECK(one.supported && two.supported);CHECK(two.damage>one.damage);CHECK(two.stamina==30 && one.stamina==20);
    CHECK(!equippedKnightAttack(202000,234000,stats).supported);CHECK(!equippedKnightAttack(202000,233000,stats,true).supported);
    CHECK(equippedKnightAttackClip(202000,false,0,false,true)==234000);
    CHECK(equippedKnightAttackClip(202000,false,234000,true,true)==234001);
    CHECK(equippedKnightAttackClip(202000,false,234001,true,true)==234002);
    CHECK(equippedKnightAttackClip(202000,false,234002,true,true)==234001);
    CHECK(equippedKnightAttackClip(202000,true,234300,true,true)==234310);
    const auto kick=equippedKnightAttack(202000,233100,stats);CHECK(kick.supported && kick.damage==0 && kick.stamina==10 && kick.stamina_damage==70 && kick.damage_level==5);
    const auto jump=equippedKnightAttack(202000,233600,stats);CHECK(jump.supported && jump.stamina==52);
    CombatSettings guard{};applyKnightGuard(202000,&guard,stats,true);CHECK(guard.physical_guard_fraction==.5f);CHECK(guard.source_guard_level==2 && guard.source_guard_requirements_met);
    // In both hands a dagger and a whip block with their own rows although enableGuard is 0 (it asks about the left hand);
    // a crossbow and a caestus have no such stance, and in the left hand neither blocks.
    for(const auto& [id,cut,both]:{std::tuple{100000u,.45f,true},{1600000u,.3f,true},{202000u,.5f,true},{1250000u,0.f,false},{901000u,0.f,false},{1201000u,0.f,false}}) {
        CombatSettings hold{};applyKnightGuard(id,&hold,stats,true);CHECK(hold.physical_guard_fraction==cut && (hold.source_guard_level!=0)==both);
        CHECK(twoHandGuard(supportedEquipment(id))==both);
    }
    CombatSettings left{};applyKnightGuard(100000,&left,stats);CHECK(left.physical_guard_fraction==0 && left.block_stamina_per_damage==1);
    CHECK(!twoHandGuard(nullptr));
    CHECK(equippedWeightClass(202000,1452000,stats)==3);CHECK(equippedWeightClass(202000,1452000,stats)==3); // hand mode never removes shield weight
    for(float dt:{1.f/60,1.f/30,1.f/20}){
        HumanoidEquipment h;CHECK(h.configure(.2f,.3f,.4f,.5f));CHECK(h.start(8,-1)==91);
        float t=0;while(t<.4f){t=std::fmin(.4f,t+dt);const bool end=t>=.4f;const auto next=h.sample(91,t,end,dt);CHECK(end?h.mode()==HumanoidWeaponMode::RightTwoHand:h.mode()==HumanoidWeaponMode::OneHand);if(end)CHECK(next==30);}
        CHECK(h.exitAfterSourceCancel(30));CHECK(h.mode()==HumanoidWeaponMode::RightTwoHand);
        CHECK(h.start(8,-1)==40);CHECK(!h.exitAfterSourceCancel(40));h.cancel();CHECK(h.mode()==HumanoidWeaponMode::RightTwoHand);
        CHECK(h.start(8,-1)==40);CHECK(h.sample(40,.2f,true,.2f)==86);CHECK(h.exitAfterSourceCancel(86));CHECK(h.mode()==HumanoidWeaponMode::OneHand);
        CHECK(h.start(8,-1)==91);CHECK(!h.start(8,-1));CHECK(h.sample(91,.1f,false,.1f)==0);CHECK(h.sample(91,.05f,false,.01f)==0);CHECK(h.result()==HumanoidEquipment::Result::Failed && h.mode()==HumanoidWeaponMode::OneHand);
        CHECK(h.start(8,.1f)==91);h.sample(91,.1f,false,.1f);CHECK(h.result()==HumanoidEquipment::Result::Failed);h.reset();CHECK(h.mode()==HumanoidWeaponMode::OneHand);
    }
    for(auto command:{C::Light,C::Heavy,C::Kick,C::JumpAttack,C::WeaponSwitch,C::Roll,C::Parry}){
        CombatInputBuffer q;q.submit(command);q.advance(.2f);CHECK(q.command()==command);q.advance(.21f);CHECK(q.command()==C::None);
        q.submit(command);q.clear();CHECK(q.command()==C::None);
    }
    {
        PlayerMovesetInput driver;PlayerMovesetInput::View v;v.hp=100;v.sp=91;v.grounded=true;v.target_alive=true;v.target={0,0,1};v.enemy_clip=3003;v.enemy_hit_start=.53333336f;
        for(unsigned attempt=0;attempt<3;++attempt){
            v.state=CharacterState::Idle;v.enemy_time=0;bool requested=driver.tick(67,1.f/60,v).roll;
            for(float time:{.30f,.50f,.55f}){v.enemy_time=time;requested|=driver.tick(67,1.f/60,v).roll;}
            CHECK(requested); // third observation jumps across the whole .02s lead interval
            v.state=CharacterState::Rolling;driver.tick(67,1.f/60,v);v.state=CharacterState::Idle;driver.tick(67,1.f/60,v);
            for(unsigned n=0;n<125;++n)driver.tick(67,1.f/60,v);
        }
        CHECK(driver.complete() && !driver.failed());
    }
    for(bool contact_on_second:{false,true}){
        PlayerMovesetInput driver;PlayerMovesetInput::View v;v.hp=100;v.sp=91;v.target_hp=75;v.target_alive=v.grounded=v.locked=true;v.target={0,0,1};
        unsigned requests=0;
        for(unsigned attempt=0;attempt<(contact_on_second?2u:3u);++attempt){
            bool requested=false;v.state=CharacterState::Idle;v.clip=0;v.sp=91;
            for(unsigned tick=0;tick<90 && !requested;++tick){const auto input=driver.tick(65,1.f/60,v);requested=input.chord==3;}
            CHECK(requested);++requests;
            v.state=CharacterState::Acting;v.clip=233600;v.sp=39;
            if(contact_on_second && attempt==1)v.target_hp=65;
            driver.tick(65,1.f/60,v);v.state=CharacterState::Idle;v.clip=0;driver.tick(65,1.f/60,v);
            if(attempt==0){
                CHECK(!driver.complete() && !driver.failed());
                for(unsigned tick=0;tick<40;++tick){const auto input=driver.tick(65,1.f/60,v);CHECK(input.chord==0 && input.guard);}
            }
        }
        for(unsigned tick=0;tick<130;++tick)driver.tick(65,1.f/60,v);
        CHECK(contact_on_second?driver.complete() && !driver.failed():driver.failed() && !driver.complete());
        CHECK(requests==(contact_on_second?2u:3u));
    }
    // Task 9: left-hand weapon bindings (KB gameplay_semantics 66). Port buttons: L = guard button
    // (L1), L+Y = parry button (L2). The left item's enableGuard/enableParry decide guard, parry or
    // left attack; a shield changes nothing; two-handing never attacks with the left hand.
    {
        const LeftHandRules dagger=leftHandRules(100000),shield=leftHandRules(1452000),sword=leftHandRules(202000);
        const LeftHandRules knife=leftHandRules(103000),scimitar=leftHandRules(400000);
        CHECK(dagger.weapon && !dagger.guard && dagger.parry);                // leftDaggerAttacks
        CHECK(knife.weapon && knife.parry && scimitar.weapon && scimitar.parry);
        CHECK(sword.weapon && sword.guard && !sword.parry);
        CHECK(!shield.weapon);
        CHECK(!leftHandRules(0).weapon && !leftHandRules(1200000).weapon);    // empty hand, bow
        // leftDaggerAttacks: L press attacks, L+Y parries.
        CHECK(leftHandCommand(C::None,true,dagger,false)==C::LeftLight);
        CHECK(leftHandCommand(C::Parry,true,dagger,false)==C::Parry);         // L and Y in one frame: parry only
        CHECK(leftHandCommand(C::None,false,dagger,false)==C::None);
        // leftShieldStillGuards: L guards (no command), L+Y parries, exactly as before.
        CHECK(leftHandCommand(C::None,true,shield,false)==C::None);
        CHECK(leftHandCommand(C::Parry,true,shield,false)==C::Parry);
        CHECK(leftHandCommand(C::WeaponSwitch,false,shield,false)==C::WeaponSwitch);
        // A left sword guards with L and attacks with the parry button.
        CHECK(leftHandCommand(C::None,true,sword,false)==C::None);
        CHECK(leftHandCommand(C::Parry,true,sword,false)==C::LeftLight);
        // twoHandIgnoresLeftAttack: no left attack while two-handing (the parry is refused downstream).
        CHECK(leftHandCommand(C::None,true,dagger,true)==C::None);
        CHECK(leftHandCommand(C::Parry,true,sword,true)==C::Parry);
        // Left clip: 5000 + the RIGHT weapon's wepmotionOneHandId (KB gameplay_semantics 65).
        CHECK(leftAttackClip(100000,202000)==205000 && leftAttackClip(202000,400000)==235000);
        CHECK(leftAttackClip(400000,103000)==285000 && leftAttackClip(100000,0)==205000);
        CHECK(leftAttackClip(1452000,202000)==0 && leftAttackClip(0,202000)==0);
        // The left row: the left weapon's own BehaviorParam/AtkParam, one-handed only, never a right clip.
        const auto left=equippedKnightAttack(100000,205000,stats);
        CHECK(left.supported && left.stamina==14 && left.behavior==102000400);
        CHECK(!equippedKnightAttack(100000,205000,stats,true).supported);
        CHECK(equippedKnightAttackClip(100000,false,205000,true)==203000);   // a left swing never chains R1
        CHECK(equippedKnightAttack(202000,233000,stats).supported && equippedKnightAttack(202000,233000,stats).stamina==20);
    }
    // Fix round 1: L+Y is the port's L2. A parry-capable left weapon's L attack waits for Y.
    {
        const LeftHandRules dagger=leftHandRules(100000),shield=leftHandRules(1452000),sword=leftHandRules(202000);
        const float dt=1.f/30;
        // leftParryWithLThenY: L, then Y two frames later: one Parry, never a LeftLight.
        LeftHandChord w;unsigned lights=0,parries=0;
        auto run=[&](C decoded,bool down,bool held){const C c=w.update(decoded,down,held,dt,dagger,false);lights+=c==C::LeftLight;parries+=c==C::Parry;};
        run(C::None,true,true);run(C::None,false,true);run(C::Parry,false,true);run(C::None,false,true);run(C::None,false,false);
        CHECK(lights==0 && parries==1 && !w.pending());
        // leftAttackAfterChordWindow: L held alone: exactly one LeftLight once the window ends.
        w.reset();lights=parries=0;unsigned first=0;
        for(unsigned f=0;f<12;++f){run(C::None,f==0,true);if(lights && !first)first=f;}
        CHECK(lights==1 && parries==0 && first>=3 && first*dt>=LeftHandChord::kWindow-1e-6f);
        // L released inside the window: the attack at once.
        w.reset();lights=0;run(C::None,true,true);run(C::None,false,false);CHECK(lights==1);
        // Same frame L+Y: Parry.
        w.reset();CHECK(w.update(C::Parry,true,true,dt,dagger,false)==C::Parry && !w.pending());
        // leftShieldGuardImmediate: a shield never waits (L guards at once), L+Y parries.
        w.reset();CHECK(w.update(C::None,true,true,dt,shield,false)==C::None && !w.pending());
        CHECK(w.update(C::Parry,false,true,dt,shield,false)==C::Parry);
        // A guard-capable left sword: L guards, L+Y attacks at once; two-handing never waits.
        w.reset();CHECK(w.update(C::None,true,true,dt,sword,false)==C::None && !w.pending());
        CHECK(w.update(C::Parry,false,true,dt,sword,false)==C::LeftLight);
        w.reset();CHECK(w.update(C::None,true,true,dt,dagger,true)==C::None && !w.pending());
        // Y first (no L): Heavy stays Heavy.
        w.reset();CHECK(w.update(C::None,false,false,dt,dagger,false)==C::None);
    }
    std::printf("player moveset: %d checks, %d failures\n",checks,failed);return failed?1:0;
}
