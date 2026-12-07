// Source CommonAttack is already recovered for Hollow. A boss using the same
// ComboAttack/Repeat wrappers must honor TAE23 + hit OR source distance/angle too.
static void asylum_boss_native_combo() {
    struct Source {
        AsylumAttackPlan plan;
        int results[8]{};unsigned completed=0,calls=0;
        static bool select(void* p,const AsylumDemonInput&,AsylumAttackPlan& out) {
            auto& s=*static_cast<Source*>(p);
            if(!s.calls++){out=s.plan;return true;}
            out={};out.original=true;out.kind=AsylumSourceAction::Wait;
            out.seconds=10;out.source_goals[0]=2000;return true;
        }
        static void finish(void* p,int result) {
            auto& s=*static_cast<Source*>(p);
            if(s.completed<8)s.results[s.completed++]=result;
        }
    } source;
    source.plan.original=true;source.plan.count=3;source.plan.act=2;
    source.plan.clips[0]=3002;source.plan.clips[1]=3011;source.plan.clips[2]=3012;
    source.plan.source_goals[0]=2102;source.plan.source_goals[1]=2210;source.plan.source_goals[2]=2211;
    source.plan.attack_distance_known=7;
    for(unsigned i=0;i<3;++i){source.plan.attack_lifetime[i]=10;source.plan.attack_distance[i]=3;}
    AsylumDemonController boss;
    boss.setSourceDecision(&source,Source::select,nullptr);boss.setSourceCompletion(Source::finish);
    auto start=[&]() {
        source.calls=source.completed=0;boss.reset();CHECK(boss.enterEncounter()&&boss.beginEntrance());
        AsylumDemonInput in;in.dt=1.f/60;in.player_feet={0,0,2};
        in.target_distance=1;in.target_distance_known=true;in.clip_id=9060;in.clip_finished=true;
        CHECK(boss.update(in).clip_id==0);in.clip_id=0;in.clip_finished=false;
        CHECK(boss.update(in).clip_id==3002);in.clip_id=3002;return in;
    };
    auto in=start();in.clip_time=1.999f;
    CHECK(!boss.update(in).play_clip&&source.completed==0);
    in.source_combo=true;in.clip_time=2;
    auto cmd=boss.update(in);
    CHECK(cmd.play_clip&&cmd.clip_id==3011&&cmd.source_combo&&!cmd.source_combo_hit);
    CHECK(cmd.stop_attacks&&source.completed==1&&source.results[0]==1);
    in.clip_id=3011;in.clip_time=1.834f;in.target_distance=100;
    CHECK(!boss.update(in).play_clip); // no inherited hit or distance success
    in.attack_hit=true;cmd=boss.update(in);
    CHECK(cmd.clip_id==3012&&cmd.source_combo&&cmd.source_combo_hit&&source.completed==2);
    in.clip_id=3012;in.clip_time=5.167f;in.clip_finished=true;in.attack_hit=false;
    cmd=boss.update(in);
    CHECK(cmd.clip_id==0&&cmd.stop_attacks&&cmd.source_event==AsylumGoalEvent::Failed);
    CHECK(source.completed==3&&source.results[2]==-1); // old child's hit never makes this miss successful

    in=start();in.target_distance=1;in.player_feet={0,0,-2};in.source_combo=true;
    CHECK(!boss.update(in).play_clip); // target behind, outside ComboAttack's success angle
    in.attack_hit=true;in.source_combo=false;CHECK(!boss.update(in).play_clip);
    in.attack_hit=false;in.source_combo=true;cmd=boss.update(in);
    CHECK(cmd.clip_id==3011&&cmd.source_combo_hit); // accepted hit is latched until the literal gate

    in=start();in.clip_id=3008;in.attack_hit=true;in.source_combo=true;in.target_distance=100;
    CHECK(!boss.update(in).play_clip); // a stale clip cannot contribute its hit or gate
    in.clip_id=3002;in.attack_hit=false;CHECK(!boss.update(in).play_clip);
    in.target_distance=-.25f;in.player_feet={0,0,.2f};
    cmd=boss.update(in);CHECK(cmd.clip_id==3011&&!cmd.source_combo_hit); // native overlap distance

    source.plan.attack_distance_known=0;in=start();in.source_combo=true;
    CHECK(!boss.update(in).play_clip); // unknown native limit fails closed
    in.clip_finished=true;cmd=boss.update(in);CHECK(cmd.source_event==AsylumGoalEvent::Failed);
    CHECK(source.completed==1&&source.results[0]==-1);
    source.plan.attack_distance_known=7;source.plan.source_goals[0]=2100;
    in=start();in.source_combo=true;in.attack_hit=true;
    CHECK(!boss.update(in).play_clip); // a normal Attack has no early combo permission
    source.plan.source_goals[0]=2102;in=start();in.attack_hit=true;boss.update(in);
    in.player_alive=false;cmd=boss.update(in);CHECK(cmd.stop_attacks&&!cmd.enable_attacks);
    in=start();in.source_combo=true;in.target_distance=100;
    CHECK(!boss.update(in).play_clip); // death/reset cleared the previous contact
}

// Source decision boundaries and runtime event adapters; no forced runtime rewards or boss deaths.
static void asylum_boss_goals() {
    asylum_boss_native_combo();
    int side=0, step=0, item=0;
    for (uint32_t r=1;r<=100;++r) {
        side+=asylumSideStep(r);
        step+=asylumInterruptPlan(3,AsylumBossInterrupt::FindAttack,r,100).count;
        item+=asylumInterruptPlan(15,AsylumBossInterrupt::UseItem,r,100).count;
        CHECK(asylumInterruptPlan(3.001f,AsylumBossInterrupt::Damaged,r,100).count==0);
        CHECK(asylumInterruptPlan(15.001f,AsylumBossInterrupt::UseItem,r,100).count==0);
    }
    CHECK(side==20 && step==5 && item==15);
    CHECK(!asylumSideStep(0) && !asylumSideStep(101));
    for (float invalid : {NAN,INFINITY,-1.0f})
        CHECK(!asylumInterruptPlan(invalid,AsylumBossInterrupt::UseItem,1,1).count);
    for (auto v : {0u,101u}) CHECK(!asylumInterruptPlan(1,AsylumBossInterrupt::UseItem,v,1).count);
    auto p=asylumInterruptPlan(3,AsylumBossInterrupt::Damaged,5,1);
    CHECK(p.clips[0]==701 && !p.turn && p.count==1);
    p=asylumInterruptPlan(10.5f,AsylumBossInterrupt::UseItem,15,1);
    CHECK(p.clips[0]==3007 && p.count==1 && !p.adjust_space);
    p=asylumInterruptPlan(5.2f,AsylumBossInterrupt::UseItem,15,50);
    CHECK(p.clips[0]==3000 && p.count==1);
    p=asylumInterruptPlan(5.2f,AsylumBossInterrupt::UseItem,15,51);
    CHECK(p.clips[0]==3002 && p.count==1);
    p=asylumInterruptPlan(5.19f,AsylumBossInterrupt::UseItem,15,100);
    CHECK(p.clips[0]==3006 && p.count==1);
    CHECK(asylumBossRegions({3.2f,207,28.5f})&Balcony);
    CHECK(asylumBossRegions({-1,205,31.5f})&IndoorLeft);
    CHECK(asylumBossRegions({7,205,31.5f})&IndoorRight);
    CHECK(!(asylumBossRegions({-1,204.99f,31.5f})&IndoorLeft));
    CHECK(asylumBossRegions({NAN,0,0})==0);
    auto start=[](AsylumDemonController& b) {
        b.reset();CHECK(b.enterEncounter());CHECK(b.beginEntrance());
        AsylumDemonInput i;i.clip_id=9060;i.clip_finished=true;
        CHECK(b.update(i).clip_id==0);
    };
    AsylumDemonController b;start(b);
    AsylumDemonInput in;in.dt=.1f;in.target_distance=10;in.player_feet={0,0,10};
    in.source_regions_valid=in.balcony_clips_available=true;in.regions=Balcony|Arena;
    auto cmd=b.update(in);CHECK(cmd.clip_id==3020 && cmd.source_act==12);
    auto finish=[&]() {
        in.clip_id=cmd.clip_id;in.clip_finished=true;
        cmd=b.update(in);CHECK(cmd.clip_id==0 && b.state()==AsylumDemonState::Recovery);
        in.clip_id=0;in.clip_finished=false;cmd=b.update(in);
    };
    for (int n=0;n<3;++n) {finish();CHECK(cmd.clip_id==3021 && cmd.source_act==13);}
    finish();CHECK(cmd.clip_id==3023 && cmd.source_act==15);
    finish();CHECK(cmd.clip_id==3020 && cmd.source_act==12);
    in.regions=Arena|Ground;finish();CHECK(cmd.clip_id==3022 && cmd.source_act==14);
    in.regions=IndoorLeft|Arena;in.target_distance=7;in.player_feet.z=7;
    finish();CHECK(cmd.clip_id==3014 && cmd.source_act==6);
    // Old bundles do not request unavailable balcony clips.
    start(b);in.regions=Balcony|Arena;in.balcony_clips_available=false;in.clip_id=0;in.clip_finished=false;
    cmd=b.update(in);CHECK(cmd.clip_id!=3020 && cmd.clip_id!=3021);
    // Edges are consumed even when occluded. Holding an item cannot reroll each frame.
    start(b);in={};in.dt=.1f;in.target_distance=5;in.player_feet.z=5;in.player_using_item=true;
    cmd=b.update(in);CHECK(cmd.clip_id==3002 && cmd.interrupt==AsylumBossInterrupt::None);
    in.clip_id=3002;in.target_visible=true;
    for(int n=0;n<100;++n) CHECK(b.update(in).interrupt==AsylumBossInterrupt::None);
    // Same attack serial must not reroll FindAttack; fresh serials can cause a real step.
    start(b);in={};in.dt=.01f;in.target_distance=2;in.player_feet.z=2;in.target_visible=true;
    in.backstep_available=true;in.player_attacking=true;in.player_attack_serial=1;
    cmd=b.update(in);in.clip_id=cmd.clip_id;
    for(int n=0;n<100;++n) CHECK(b.update(in).interrupt==AsylumBossInterrupt::None);
    bool stepped=false;
    for(int n=2;n<202 && !stepped;++n) {
        in.player_attack_serial=n;cmd=b.update(in);
        stepped=cmd.interrupt==AsylumBossInterrupt::FindAttack;
        if(cmd.play_clip)in.clip_id=cmd.clip_id;
    }
    CHECK(stepped && cmd.clip_id==701 && b.state()==AsylumDemonState::BackStepping);
    in.player_attacking=false;in.clip_id=701;in.clip_finished=false;
    CHECK(!b.update(in).play_clip);
    in.movement_blocked=true;cmd=b.update(in);
    CHECK(b.state()!=AsylumDemonState::BackStepping); // collision stops motion, never teleports
    b.resetAfterPlayerDeath();CHECK(b.hp()==813 && b.state()==AsylumDemonState::Idle);
    in={};in.target_distance=5;in.player_feet.z=5;cmd=b.update(in);CHECK(cmd.clip_id==3002);
    // Actual damage produces one event, not persistent immunity or an extra reward.
    CHECK(!b.takeDamage(1) && b.hp()==812);
    in.player_alive=false;cmd=b.update(in);CHECK(!cmd.enable_attacks && cmd.clip_id==0);
    CHECK(b.takeDamage(812));in.clip_id=2200;in.clip_finished=true;
    CHECK(b.update(in).victory);CHECK(!b.update(in).victory);
}
