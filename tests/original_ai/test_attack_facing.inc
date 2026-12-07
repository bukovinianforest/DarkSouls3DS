#include "gameplay/ai/common_goal_policy.h"
#include "gameplay/combat/npc_attack.h"

// Synthetic Lua owns the requests, just as the original bytecode does. This drives
// the actual FSM and group admission; it does not claim physical combat acceptance.
static int testAttackFacing() {
    OriginalAi vm;
    constexpr float pi=3.14159265358979323846f,rad=pi/180;
    auto near=[](float a,float b){return std::fabs(a-b)<1e-5f;};
    char tmp[]="/tmp/ds-ai-facing-XXXXXX";CHECK(mkdtemp(tmp));
    const auto path=std::string(tmp)+"/facing.dai";
    auto load=[&](const char* body) {
        const auto code=std::string("REGISTER_GOAL(123456,'Probe')\nfunction Probe_Activate(ai,goal) ")+body+
            " end\nfunction Probe_Interupt(ai,goal) return false end\n";
        const auto bytes=probePack(code.c_str(),"m18_01_00_00");
        {std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());}
        return vm.load(path.c_str());
    };
    auto setup=[&](OriginalHollow& source,HollowAiSettings& settings) {
        settings.reaction_delay=0;settings.melee=HollowMeleePolicy::Sword;
        if(!source.attach(vm,1810201,123456,1,2))return false;
        source.configure(settings);
        settings.source_body_radius=.5f; // explicit synthetic touching bodies, not a source-data fallback
        return true;
    };
    // Mirrors updateNpcAttacks' public boundary, including its eligibility gate.
    auto state=[](const HollowAiOutput& decision,const HollowAiInput& input) {
        NpcState st;st.feet=input.feet;st.yaw=input.yaw;
        st.alive=!input.dead&&input.player_alive;st.busy=input.staggered||!decision.may_attack;
        st.requested_attack=decision.attack_clip>=3000?int(decision.attack_clip-3000):-1;
        st.combo_continue=decision.combo_continue;
        st.source_combo_window=decision.source_combo_window;
        st.source_attack_facing=decision.source_attack_facing;
        st.attack_turn_remaining=decision.attack_turn_remaining;
        st.attack_turn_tolerance=decision.attack_turn_tolerance;return st;
    };
    NpcAttackSettings attacks;attacks.attack_count=3;
    attacks.attack_seconds[0]=attacks.attack_seconds[1]=attacks.attack_seconds[2]=.2f;
    auto input=[]() {HollowAiInput in;in.player=ds::Vec3(0,0,1);in.player_radius=.5f;in.dt=1.f/30;in.line_of_sight=true;return in;};

    // All supported CommonAttack wrappers carry per-child, not per-combo, fields.
    for(unsigned goal:{2100u,2102u,2103u,2104u,2210u,2211u,2220u,2221u,2230u,2231u}) {
        const std::string code="goal:AddSubGoal("+std::to_string(goal)+",10,3000,0,0,-1,-1)";
        CHECK(load(code.c_str()));OriginalHollow source;HollowAiSettings settings;CHECK(setup(source,settings));
        HollowMeleePlan plan;CHECK(settings.source_plan(&source,input(),plan)&&plan.count==1);
        const bool no_turn=goal==2104||goal==2210||goal==2211||goal==2231;
        CHECK(plan.attack_goals[0]==goal&&near(plan.attack_turn_seconds[0],no_turn?0:1.5f));
        CHECK(near(plan.attack_turn_radians[0],(goal==2104?180:no_turn?90:20)*rad));
    }
    CHECK(load("goal:AddSubGoal(2220,10,3000,0,0,.05,7);goal:AddSubGoal(2211,10,3001,0,0)"));
    {
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));HollowMeleePlan plan;
        CHECK(s.source_plan(&source,input(),plan)&&plan.count==2);
        CHECK(near(plan.attack_turn_seconds[0],.05f)&&near(plan.attack_turn_radians[0],7*rad));
        CHECK(plan.attack_turn_seconds[1]==0&&near(plan.attack_turn_radians[1],90*rad));
    }
    CHECK(load("goal:AddSubGoal(2100,10,3000,0,0);goal:AddSubGoal(2104,10,3001,0,0);goal:AddSubGoal(2102,10,3002,0,0);goal:AddSubGoal(2211,10,3000,0,0)"));
    {
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));HollowMeleePlan plan;
        CHECK(s.source_plan(&source,input(),plan)&&plan.count==1&&plan.clips[0]==3000);
        CHECK(near(plan.attack_turn_seconds[0],1.5f));
        CHECK(s.source_plan(&source,input(),plan)&&plan.count==1&&plan.clips[0]==3001&&plan.attack_turn_seconds[0]==0);
        CHECK(s.source_plan(&source,input(),plan)&&plan.count==2&&plan.clips[0]==3002&&plan.clips[1]==3000);
        CHECK(near(plan.attack_turn_seconds[0],1.5f)&&plan.attack_turn_seconds[1]==0);
    }
    for(const char* params:{"",",nil,20",",true,20",",1,nil",",1,false"}) {
        const auto code=std::string("goal:AddSubGoal(2220,10,3000,0,0")+params+")";
        CHECK(load(code.c_str()));OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));HollowMeleePlan p;
        CHECK(s.source_plan(&source,input(),p)&&!p.count&&p.unsupported_action==3000&&source.unsupported()==1);
    }

    // Regression: a zero-turn source attack must not use either generic approach
    // rotation or NpcAttackGroup's legacy 20-degree facing requirement.
    CHECK(load("goal:AddSubGoal(2104,10,3000,0,0)"));
    {
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));HollowAiController ai;CHECK(ai.init(s));
        auto in=input();in.yaw=45*rad;
        HollowAiOutput out;
        for(int i=0;i<8&&out.state!=HollowAiState::Approach;++i)out=ai.update(in);
        CHECK(out.may_attack&&out.source_attack_facing&&!out.face_target&&out.attack_turn_remaining==0);
        NpcAttackGroup group;CHECK(group.init(1,attacks));auto st=state(out,in);NpcCommand cmd;
        group.update(&st,in.player,true,in.dt,&cmd);
        CHECK(cmd.start==0&&cmd.yaw==in.yaw);
        in.attack_active=true;out=ai.update(in);CHECK(out.state==HollowAiState::Attack&&!out.face_target);
        st=state(out,in);group.update(&st,ds::Vec3(1,0,0),true,in.dt,&cmd);
        CHECK(cmd.start==-1&&cmd.yaw==in.yaw); // committed swing does not track the player
        in.dead=true;out=ai.update(in);CHECK(!out.source_attack_facing&&!out.may_attack);
        st=state(out,in);group.update(&st,in.player,false,in.dt,&cmd);CHECK(group.phase(0)==NpcAttackPhase::Idle);
        ai.reset(ds::Vec3());group.reset();in=input();
        out=ai.update(in);CHECK(out.state==HollowAiState::Alert&&!out.source_attack_facing);
    }
    CHECK(load("goal:AddSubGoal(2100,10,3000,0,0)"));
    {
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));HollowAiController ai;CHECK(ai.init(s));
        auto in=input();HollowAiOutput out;
        for(int i=0;i<8&&out.state!=HollowAiState::Approach;++i)out=ai.update(in);
        CHECK(out.attack_turn_remaining>1);
        in.attack_active=true;out=ai.update(in);
        CHECK(out.state==HollowAiState::Attack&&out.source_attack_facing&&out.attack_turn_remaining==0);
        // Even on the group tick that ends the clip and enters cooldown, unused
        // pre-turn time must not resume tracking the player after the committed swing.
        NpcAttackGroup group;CHECK(group.init(1,attacks));NpcState st;NpcCommand cmd;
        st.source_attack_facing=true;group.update(&st,in.player,true,in.dt,&cmd);CHECK(cmd.start==0);
        st=state(out,in);group.update(&st,ds::Vec3(1,0,0),true,.25f,&cmd);
        CHECK(group.phase(0)==NpcAttackPhase::Cooldown&&cmd.yaw==0&&cmd.start==-1);
        in.line_of_sight=false;in.attack_active=false;in.recovering=true;out=ai.update(in);
        CHECK(!out.may_attack&&!out.source_attack_facing);
    }
    CHECK(load("goal:AddSubGoal(2100,10,3000,0,0)"));
    {
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));HollowAiController ai;CHECK(ai.init(s));
        auto in=input();HollowAiOutput out;
        for(int i=0;i<8&&out.state!=HollowAiState::Approach;++i)out=ai.update(in);
        in.yaw=-pi/2;in.player=ds::Vec3(1,0,0);out=ai.update(in);
        CHECK(!out.target_visible&&!out.may_attack&&out.face_target&&out.source_attack_facing);
        CHECK(ai.lastKnownPlayer().x==0&&ai.lastKnownPlayer().z==1);
        // Same production helper as the main loop, aimed at memory instead of the
        // new live target. Busy admission must not become a second yaw writer.
        in.yaw=npcAttackPreTurn(in.yaw,0,out.attack_turn_remaining,out.attack_turn_tolerance,pi,in.dt);
        CHECK(near(in.yaw,-pi/2+pi*in.dt));
        NpcAttackGroup group;CHECK(group.init(1,attacks));auto st=state(out,in);NpcCommand cmd;
        group.update(&st,in.player,true,in.dt,&cmd);CHECK(cmd.start<0&&cmd.yaw==in.yaw);
        in.player=ds::Vec3(0,0,1);
        for(int i=0;i<30&&!out.target_visible;++i) {
            out=ai.update(in);
            if(out.face_target)in.yaw=npcAttackPreTurn(in.yaw,0,out.attack_turn_remaining,out.attack_turn_tolerance,pi,in.dt);
        }
        CHECK(out.target_visible&&out.may_attack&&!out.face_target);
        in.line_of_sight=false;
        for(int i=0;i<60;++i) {out=ai.update(in);CHECK(!out.may_attack);}
        CHECK(out.attack_turn_remaining==0&&!out.face_target);
    }
    // Standard source Attack stops turning at 20 degrees. At an already valid angle
    // it starts immediately without an extra generic-facing adjustment.
    for(float angle:{15.f,45.f,-45.f,179.f,-179.f}) {
        NpcAttackGroup group;CHECK(group.init(1,attacks));NpcState st;NpcCommand cmd;
        st.yaw=angle*rad;st.source_attack_facing=true;st.attack_turn_remaining=1.5f;st.attack_turn_tolerance=20*rad;
        unsigned frames=0;
        do {
            group.update(&st,ds::Vec3(0,0,1),true,1.f/30,&cmd);
            st.yaw=cmd.yaw;st.attack_turn_remaining=std::fmax(0.f,st.attack_turn_remaining-1.f/30);++frames;
        } while(cmd.start<0&&frames<60);
        CHECK(cmd.start==0&&frames<60);
        CHECK(near(st.yaw,(std::fabs(angle)<=20?angle:std::copysign(20.f,angle))*rad));
        CHECK(angle!=15||frames==1);
    }
    // Existing turn speed is bounded by the child's remaining budget, including
    // a partial frame. Expiry permits commitment, not an unlimited target swivel.
    {
        NpcAttackGroup group;auto slow=attacks;slow.turn_rate=1;CHECK(group.init(1,slow));
        NpcState st;NpcCommand cmd;st.yaw=45*rad;st.source_attack_facing=true;
        st.attack_turn_remaining=.01f;st.attack_turn_tolerance=0;
        group.update(&st,ds::Vec3(0,0,1),true,.1f,&cmd);
        CHECK(cmd.start==0&&near(cmd.yaw,45*rad-.01f));
    }
    // Four contenders: an occupied slot does not renew the fourth child's pre-turn
    // clock. Its zero remaining budget cannot rotate it while it waits/retries.
    {
        NpcAttackGroup group;auto long_attacks=attacks;
        for(auto& t:long_attacks.attack_seconds)t=10;
        CHECK(group.init(4,long_attacks));NpcState st[4];NpcCommand cmd[4];
        for(auto& n:st){n.source_attack_facing=true;n.attack_turn_tolerance=20*rad;}
        group.update(st,ds::Vec3(0,0,1),true,1.f/30,cmd);CHECK(group.attackers()==3&&cmd[3].start==-1);
        st[3].yaw=.25f;
        for(int i=0;i<80;++i) {
            const auto player=ds::Vec3(std::sin(i*.3f),0,std::cos(i*.3f));
            group.update(st,player,true,1.f/30,cmd);
            CHECK(group.attackers()==3&&cmd[3].start==-1&&cmd[3].yaw==.25f);
        }
        st[0].alive=false;group.update(st,ds::Vec3(0,0,1),true,1.f/30,cmd);
        CHECK(group.attackers()==3&&cmd[3].start>=0&&cmd[3].yaw==.25f);
    }
    // Original Lua -> FSM -> group: one turn window for the first child, zero-turn
    // Repeat/Final; each child resets its own clock without losing the crowd slot.
    CHECK(load("goal:AddSubGoal(2102,10,3000,0,0);goal:AddSubGoal(2210,10,3001,0,0);goal:AddSubGoal(2211,10,3002,0,0);goal:AddSubGoal(2000,100)"));
    {
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));HollowAiController ai;CHECK(ai.init(s));
        NpcAttackGroup group;CHECK(group.init(1,attacks));auto in=input();in.yaw=45*rad;
        NpcCommand cmd;unsigned starts=0;float committed_yaw=0;bool success=false;
        for(int i=0;i<150;++i) {
            const int clip=group.attack(0);in.attack_active=group.phase(0)==NpcAttackPhase::Attacking;
            in.recovering=group.phase(0)==NpcAttackPhase::Cooldown;
            in.attack_finished=in.attack_active&&group.phaseTime(0)+in.dt>=attacks.attack_seconds[clip];
            if(starts)in.player=ds::Vec3(std::sin(40*rad),0,std::cos(40*rad));
            source.advance(in.dt);const auto out=ai.update(in);
            if(out.goal_result==1)success=true;
            auto st=state(out,in);group.update(&st,in.player,true,in.dt,&cmd);in.yaw=cmd.yaw;
            if(cmd.start>=0) {
                CHECK(unsigned(cmd.start)==starts);++starts;
                if(starts==1)committed_yaw=cmd.yaw;
                else CHECK(near(cmd.yaw,committed_yaw)&&out.combo_continue&&out.attack_turn_remaining==0);
            }
            CHECK(group.attackers()<=1);
        }
        CHECK(starts==3&&success&&source.lastGoalResult()==1&&!source.error());
    }
    // The source GOAL clock expires even if no attack-group slot becomes available.
    CHECK(load("goal:AddSubGoal(2100,.1,3000,0,0)"));
    {
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));HollowAiController ai;CHECK(ai.init(s));auto in=input();
        HollowAiOutput out;
        for(int i=0;i<8&&out.state!=HollowAiState::Approach;++i)out=ai.update(in);
        const float initial=out.attack_turn_remaining;CHECK(near(initial,1.5f));
        out=ai.update(in);CHECK(out.attack_turn_remaining<initial&&!out.face_target);
        for(int i=0;i<5&&out.goal_result!=-1;++i)out=ai.update(in);
        CHECK(out.goal_result==-1&&source.lastGoalResult()==-1&&!out.source_attack_facing&&!out.may_attack);
        ai.reset(ds::Vec3());in=input();
        for(int i=0;i<8&&ai.state()!=HollowAiState::Approach;++i)out=ai.update(in);
        CHECK(near(out.attack_turn_remaining,1.5f));
        in.staggered=true;out=ai.update(in);CHECK(out.state==HollowAiState::Stagger&&!out.source_attack_facing);
    }
    // Invalid public-boundary values fail closed; other actors remain independent.
    for(float bad:{NAN,INFINITY,-1.f}) {
        NpcAttackGroup group;CHECK(group.init(1,attacks));NpcState st;st.source_attack_facing=true;
        st.attack_turn_remaining=bad;NpcCommand cmd;
        group.update(&st,ds::Vec3(0,0,1),true,1.f/30,&cmd);CHECK(cmd.start<0&&cmd.yaw==0);
        st.attack_turn_remaining=0;st.attack_turn_tolerance=bad;
        group.update(&st,ds::Vec3(0,0,1),true,1.f/30,&cmd);CHECK(cmd.start<0&&cmd.yaw==0);
    }
    // A legacy NPC retains its proximity turning, including outside the source clock.
    {
        NpcAttackGroup group;CHECK(group.init(1,attacks));NpcState st;st.yaw=45*rad;NpcCommand cmd;
        group.update(&st,ds::Vec3(0,0,1),true,1.f/30,&cmd);
        CHECK(cmd.start<0&&cmd.yaw<st.yaw&&cmd.yaw>0);
    }
    // Missing geometry bindings still permit the native hit-confirm branch, but
    // never manufacture an unhit distance result. A successor retains one slot.
    for(uint32_t goal:{2102u,2100u}) {
        const auto body="goal:AddSubGoal("+std::to_string(goal)+",10,3000,0,0) goal:AddSubGoal(2211,10,3001,0,0)";
        CHECK(load(body.c_str()));OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));
        s.source_body_radius=-1;
        HollowAiController ai;CHECK(ai.init(s));auto in=input();HollowAiOutput out;
        for(int i=0;i<8&&out.state!=HollowAiState::Approach;++i)out=ai.update(in);
        NpcAttackSettings long_attacks=attacks;long_attacks.attack_seconds[0]=10;long_attacks.attack_seconds[1]=10;
        NpcAttackGroup group;CHECK(group.init(1,long_attacks));auto st=state(out,in);NpcCommand cmd;
        st.requested_attack=0;group.update(&st,in.player,true,in.dt,&cmd);CHECK(cmd.start==0);
        in.attack_active=true;ai.update(in);in.source_combo=true;
        out=ai.update(in);CHECK(!out.combo_continue && !out.source_combo_window);
        in.source_combo=false;in.attack_hit=true;out=ai.update(in);CHECK(!out.combo_continue);
        in.attack_hit=false;in.source_combo=true;out=ai.update(in);
        const bool combo=goal==2102;
        CHECK(out.combo_continue==combo && out.source_combo_window==combo);
        st=state(out,in);st.requested_attack=combo?1:0;
        st.combo_continue=out.combo_continue;st.source_combo_window=out.source_combo_window;
        group.update(&st,in.player,true,in.dt,&cmd);CHECK(cmd.start==(combo?1:-1));
        CHECK(group.attackers()==1 && group.phase(0)==NpcAttackPhase::Attacking);
        out=ai.update(in);CHECK(!out.combo_continue); // old hit never leaks into the next clip
        in.staggered=true;out=ai.update(in);CHECK(!out.combo_continue && !out.source_combo_window);
        ai.reset({});group.reset();
    }
    CHECK(sourceComboAttack(2231));CHECK(!sourceComboAttack(2211));CHECK(sourceComboAttack(2103));
    // Native distance enum mapping, strict unknown handling and float-to-int
    // conversion. These are intentionally distinct from approach admission.
    {
        const float profile[4]={1,2,4,8};float limit=0,distance=0;
        for(int i=1;i<=4;++i){CHECK(sourceAttackLimit(float(-i),profile,limit));CHECK(limit==profile[i-1]);}
        CHECK(sourceAttackLimit(-2.8f,profile,limit)&&limit==2);
        CHECK(sourceAttackLimit(-5,nullptr,limit)&&limit==std::numeric_limits<float>::max());
        CHECK(sourceAttackLimit(3.5f,nullptr,limit)&&limit==3.5f);
        for(float value:{-6.f,-.5f,-1e20f,NAN,INFINITY})CHECK(!sourceAttackLimit(value,profile,limit));
        CHECK(!sourceAttackLimit(-2,nullptr,limit));
        const float invalid[4]={1,NAN,3,4};CHECK(!sourceAttackLimit(-2,invalid,limit));
        CHECK(sourceAttackDistance({0,0,3},.5f,.4f,distance)&&near(distance,2.1f));
        CHECK(sourceAttackDistance({0,0,0},.5f,.4f,distance)&&near(distance,-.5f));
        CHECK(sourceAttackDistance({3,4,0},.5f,1,distance));
        CHECK(near(distance,std::sqrt(2.4f*2.4f+16)-.5f)); // XYZ normalize, XZ radius offset
        CHECK(!sourceAttackDistance({NAN,0,1},.5f,.4f,distance));
        CHECK(!sourceAttackDistance({0,0,1},-1,.4f,distance));
        CHECK(!sourceAttackDistance({0,0,1},.5f,INFINITY,distance));
        CHECK(sourceAttackSuccess(2102,false,true,2,true,2,90*rad));
        CHECK(!sourceAttackSuccess(2102,false,true,2,true,2,91*rad));
        CHECK(sourceAttackSuccess(2230,false,true,2,true,2,179*rad));
        CHECK(sourceAttackSuccess(2102,false,true,2,true,2,450*rad));
        CHECK(!sourceAttackSuccess(2102,false,true,2.01f,true,2,0));
        CHECK(!sourceAttackSuccess(2102,false,false,0,true,2,0));
        CHECK(!sourceAttackSuccess(2102,false,true,0,false,2,0));
        CHECK(!sourceAttackSuccess(2102,false,true,0,true,2,NAN));
        CHECK(sourceAttackSuccess(2102,true,false,0,false,0,0));
    }
    // A real unhit successor at TAE23; a miss outside distance/angle must not
    // advance, including at full clip end. A later callback sees Failed, not Success.
    for(unsigned scenario=0;scenario<6;++scenario) {
        CHECK(load("goal:AddSubGoal(2102,10,3000,0,1) goal:AddSubGoal(2211,10,3001,0,1) goal:AddSubGoal(1000,10,0)"));
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));s.field_of_view_degrees=360;
        HollowAiController ai;CHECK(ai.init(s));auto in=input();HollowAiOutput out;
        for(int i=0;i<8&&out.state!=HollowAiState::Approach;++i)out=ai.update(in);
        NpcAttackSettings long_attacks=attacks;long_attacks.attack_seconds[0]=10;
        NpcAttackGroup group;CHECK(group.init(1,long_attacks));auto st=state(out,in);NpcCommand cmd;
        group.update(&st,in.player,true,in.dt,&cmd);CHECK(cmd.start==0);
        in.attack_active=true;ai.update(in);in.source_combo=true;
        if(scenario==1)in.player=ds::Vec3(0,0,2.1f); // surface distance1.1 > limit1
        if(scenario==2)in.yaw=100*rad;
        if(scenario==3)in.line_of_sight=false;
        if(scenario==4)in.player.y=2; // retain runtime height safety despite source hit success
        if(scenario==5)in.dead=true;
        const bool expected=scenario==0;
        out=ai.update(in);CHECK(out.combo_continue==expected&&out.source_combo_window==expected);
        st=state(out,in);group.update(&st,in.player,true,in.dt,&cmd);
        CHECK(cmd.start==(expected?1:-1));CHECK(group.attackers()<=1);
        if(scenario==1||scenario==2) {
            in.attack_finished=true;out=ai.update(in);CHECK(!out.combo_continue);
            in.attack_finished=false;in.attack_active=false;in.recovering=true;out=ai.update(in);
            CHECK(out.goal_result==-1&&source.lastGoalResult()==-1&&!source.error());
            in.recovering=false;
            for(int i=0;i<4;++i)ai.update(in);
            CHECK(source.ifCalls()==0); // failed parent drops dependent success callback
        }
        ai.reset({});group.reset();in=input();out=ai.update(in);CHECK(!out.combo_continue);
    }
    // A committed source combo uses CommonAttack's success cone / confirmed hit,
    // not the narrower perception cone. Physical LOS remains mandatory.
    for(unsigned scenario=0;scenario<4;++scenario) {
        CHECK(load("goal:AddSubGoal(2102,10,3000,0,1) goal:AddSubGoal(2211,10,3001,0,1)"));
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));s.field_of_view_degrees=60;
        HollowAiController ai;CHECK(ai.init(s));auto in=input();HollowAiOutput out;
        for(int i=0;i<8&&out.state!=HollowAiState::Approach;++i)out=ai.update(in);
        NpcAttackSettings long_attacks=attacks;long_attacks.attack_seconds[0]=10;
        NpcAttackGroup group;CHECK(group.init(1,long_attacks));auto st=state(out,in);NpcCommand cmd;
        group.update(&st,in.player,true,in.dt,&cmd);CHECK(cmd.start==0);
        in.attack_active=true;ai.update(in);in.source_combo=true;
        in.yaw=(scenario==1?40.f:scenario==2?100.f:180.f)*rad;
        in.attack_hit=scenario==0||scenario==3;in.line_of_sight=scenario!=3;
        out=ai.update(in);const bool allowed=scenario<2;
        CHECK(!out.target_visible&&out.combo_continue==allowed&&out.source_combo_window==allowed);
        st=state(out,in);group.update(&st,in.player,true,in.dt,&cmd);
        CHECK(cmd.start==(allowed?1:-1)&&near(cmd.yaw,in.yaw)); // committed successor never swivels
        ai.reset({});in=input();in.yaw=180*rad;
        for(int i=0;i<8;++i)out=ai.update(in);
        CHECK(out.state==HollowAiState::Idle&&!out.may_attack); // no rear acquisition
    }
    // Physical Burg: a long committed combo ends 0.671 m from the target,
    // 1.130 radians outside the 120-degree eye cone, with LOS still clear.
    // Its own valid attack target must not expire before recovery can turn.
    for(bool los:{true,false}) {
        CHECK(load("goal:AddSubGoal(2102,10,3000,0,1)"));
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));s.field_of_view_degrees=120;
        HollowAiController ai;CHECK(ai.init(s));auto in=input();HollowAiOutput out;
        for(int i=0;i<8&&out.state!=HollowAiState::Approach;++i)out=ai.update(in);
        in.attack_active=true;out=ai.update(in);CHECK(out.state==HollowAiState::Attack);
        in.player={0,0,.671f};in.yaw=-1.130f;in.line_of_sight=los;in.dt=.05f;
        for(int i=0;i<90;++i)out=ai.update(in);
        CHECK(!out.target_visible);CHECK(!out.face_target); // no rear vision or committed tracking
        in.attack_active=false;in.recovering=false;out=ai.update(in);out=ai.update(in);
        if(los) {
            CHECK(out.state!=HollowAiState::ReturnHome&&out.state!=HollowAiState::Idle);
            CHECK(near(ai.lastKnownPlayer().z,.671f));CHECK(!out.may_attack);
        } else CHECK(out.state==HollowAiState::ReturnHome||out.state==HollowAiState::Idle);
    }
    // Simultaneous unhit successors keep their existing three crowd slots; a
    // fourth independent controller still cannot start an attack through them.
    CHECK(load("goal:AddSubGoal(2102,10,3000,0,1) goal:AddSubGoal(2211,10,3001,0,1)"));
    {
        OriginalHollow sources[4];HollowAiController controllers[4];HollowAiInput inputs[4];
        NpcState states[4];NpcCommand commands[4];HollowAiOutput outputs[4];
        NpcAttackSettings long_attacks=attacks;
        for(auto& duration:long_attacks.attack_seconds)duration=10;
        NpcAttackGroup group;CHECK(group.init(4,long_attacks));
        for(unsigned i=0;i<4;++i) {
            HollowAiSettings s;CHECK(setup(sources[i],s));CHECK(controllers[i].init(s));inputs[i]=input();
            for(int j=0;j<8&&outputs[i].state!=HollowAiState::Approach;++j)outputs[i]=controllers[i].update(inputs[i]);
            states[i]=state(outputs[i],inputs[i]);
        }
        group.update(states,inputs[0].player,true,inputs[0].dt,commands);CHECK(group.attackers()==3);
        for(unsigned i=0;i<4;++i) {
            CHECK(commands[i].start==(i<3?0:-1));inputs[i].attack_active=i<3;
            controllers[i].update(inputs[i]);inputs[i].source_combo=true;
            outputs[i]=controllers[i].update(inputs[i]);
            CHECK(outputs[i].source_combo_window==(i<3));CHECK(!outputs[i].source_combo_hit);
            states[i]=state(outputs[i],inputs[i]);
        }
        group.update(states,inputs[0].player,true,inputs[0].dt,commands);CHECK(group.attackers()==3);
        for(unsigned i=0;i<4;++i)CHECK(commands[i].start==(i<3?1:-1));
    }
    // CommonAttack activation (native60be80/60bf90): its success distance is
    // evaluated after an attack, not a second proximity gate before the clip.
    // A source-selected attack may miss as the target retreats; legacy range
    // admission must not discard that original decision or its dependent queue.
    CHECK(load("goal:AddSubGoal(2104,10,3000,0,1)"));
    for(float distance:{2.4f,4.f,8.f}) {
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));
        HollowAiController ai;CHECK(ai.init(s));auto in=input();in.player.z=distance;
        HollowAiOutput out;
        for(int i=0;i<8&&out.state!=HollowAiState::Approach;++i)out=ai.update(in);
        CHECK(out.source_attack_facing&&out.may_attack&&!out.move);
        NpcAttackGroup group;CHECK(group.init(1,attacks));auto st=state(out,in);NpcCommand cmd;
        group.update(&st,in.player,true,in.dt,&cmd);CHECK(cmd.start==0);
        in.line_of_sight=false;ai.reset({});
        for(int i=0;i<8;++i)out=ai.update(in);
        CHECK(!out.may_attack); // removing a port range gate cannot remove LOS
        NpcState legacy;legacy.feet=in.feet;legacy.yaw=0;
        group.reset();group.update(&legacy,in.player,true,in.dt,&cmd);CHECK(cmd.start==-1);
    }
    // Source attacks outside crowd_radius still own one of three slots. A
    // far missed swing cannot open a fourth slot, nor survive death/interrupt.
    {
        NpcAttackGroup group;CHECK(group.init(4,attacks));NpcState states[4];NpcCommand commands[4];
        for(auto& st:states){st.source_attack_facing=true;st.source_recovery=true;st.requested_attack=0;st.feet=ds::Vec3(0,0,-8);}
        group.update(states,{},true,1.f/60,commands);CHECK(group.attackers()==3);
        for(int i=0;i<4;++i)CHECK(commands[i].start==(i<3?0:-1));
        group.interrupt(0);states[0].alive=false;
        group.update(states,{},true,1.f/60,commands);CHECK(commands[3].start==0&&group.attackers()==3);
    }
    // A successor requested at TAE23 is not an animation acknowledgement. If
    // group admission defers it, the executor must not skip another combo child.
    CHECK(load("goal:AddSubGoal(2102,10,3000,0,1) goal:AddSubGoal(2210,10,3001,0,1) goal:AddSubGoal(2211,10,3002,0,1)"));
    {
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));HollowAiController ai;CHECK(ai.init(s));
        auto in=input();HollowAiOutput out;
        for(int i=0;i<8&&out.state!=HollowAiState::Approach;++i)out=ai.update(in);
        in.attack_active=true;in.animation=3000;ai.update(in);in.attack_hit=true;in.source_combo=true;
        out=ai.update(in);CHECK(out.combo_continue&&out.attack_clip==3001);
        out=ai.update(in);CHECK(out.combo_continue&&out.attack_clip==3001); // predecessor still playing
        in.animation=3001;in.attack_hit=false;out=ai.update(in);
        CHECK(out.combo_continue&&out.attack_clip==3002); // only after real animation acknowledgement
        in.dead=true;out=ai.update(in);CHECK(!out.combo_continue);
    }
    // Native admission may bypass the old proximity test, never invalid poses.
    for(unsigned bad=0;bad<5;++bad) {
        NpcAttackGroup group;CHECK(group.init(1,attacks));NpcState st;NpcCommand cmd;ds::Vec3 player(0,0,1);
        st.source_attack_facing=true;
        if(bad==0)st.feet.x=NAN;
        if(bad==1)player.z=INFINITY;
        if(bad==2)st.yaw=NAN;
        if(bad==3)st.feet.y=INFINITY;
        if(bad==4)st.feet.x=1e30f; // finite coordinates, overflowing squared distance
        group.update(&st,player,true,1.f/60,&cmd);
        CHECK(cmd.start==-1 && group.phase(0)==NpcAttackPhase::Idle && group.attackers()==0);
    }
    std::filesystem::remove_all(tmp);
    std::puts("Source attack facing/completion: 10 wrappers, distance enums and radii, unhit angle/distance gates, bounded turns, independent combo clocks, group slots, callbacks, death/stagger/reset and legacy policy passed");
    return 0;
}
