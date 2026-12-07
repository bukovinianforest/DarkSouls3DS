// Synthetic Lua fixtures validate the native adapter contract, not original combat acceptance.
static int testConditionalGoals() {
    OriginalAi vm;
    char tmp[]="/tmp/ds-ai-if-XXXXXX";CHECK(mkdtemp(tmp));
    const auto path=std::string(tmp)+"/conditional.dai";
    auto load=[&](const char* code){
        const auto data=probePack(code,"m18_01_00_00");
        {std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<const char*>(data.data()),data.size());}
        return vm.load(path.c_str());
    };
    auto setup=[&](OriginalHollow& source,HollowAiSettings& settings){
        settings.reaction_delay=0;settings.melee=HollowMeleePolicy::Sword;
        if(!source.attach(vm,1810201,123456,1,2))return false;
        source.configure(settings);settings.source_body_radius=.25f;return true;
    };
    // Explicit touching synthetic bodies satisfy distType0 without inventing a hit.
    HollowAiInput input;input.player=ds::Vec3(0,0,0.5f);input.player_radius=.25f;input.dt=1.f/30;input.line_of_sight=true;
    HollowMeleePlan plan;
    CHECK(load(R"(
REGISTER_GOAL(123456,"Probe")
function Probe_Activate(ai,goal)
 goal:AddSubGoal(2100,10,3000,0,0)
 goal:AddSubGoal(1000,15,2)
 goal:AddSubGoal(2000,5)
end
function OnIf_123456(ai,goal,code)
 if code~=2 or goal:GetSubGoalNum()~=1 then ai:BadConditionalArguments() end
 goal:AddSubGoal(2000,7)
 goal:AddSubGoal_Front(2000,9)
end
function Probe_Interupt(ai,goal) return false end
)"));
    {
        OriginalHollow source;HollowAiSettings settings;CHECK(setup(source,settings));
        CHECK(settings.source_plan(settings.source_context,input,plan)&&plan.count==1&&plan.clips[0]==3000);
        CHECK(source.ifCalls()==0); // no callback at attack selection/start
        CHECK(settings.source_plan(settings.source_context,input,plan)&&plan.count==0&&plan.duration==9);
        CHECK(source.ifCalls()==1&&source.ifFailures()==0);
        CHECK(settings.source_plan(settings.source_context,input,plan)&&plan.duration==5);
        CHECK(settings.source_plan(settings.source_context,input,plan)&&plan.duration==7);
        CHECK(settings.source_plan(settings.source_context,input,plan)&&plan.count==1);
        settings.source_reset(settings.source_context,false);
        CHECK(settings.source_plan(settings.source_context,input,plan)&&plan.count==1&&source.ifCalls()==1);
        settings.source_reset(settings.source_context,true);
        CHECK(settings.source_plan(settings.source_context,input,plan)&&plan.count==1&&source.ifCalls()==1);
        // Real FSM must not request the next source goal before the active clip ends.
        HollowAiController controller;CHECK(controller.init(settings));
        for(int i=0;i<10&&controller.state()!=HollowAiState::Approach;++i)controller.update(input);
        CHECK(controller.state()==HollowAiState::Approach&&source.ifCalls()==1);
        input.attack_active=true;
        for(int i=0;i<10;++i)controller.update(input);
        CHECK(controller.state()==HollowAiState::Attack&&source.ifCalls()==1);
        input.attack_active=false;input.attack_finished=true;controller.update(input);
        input.attack_finished=false;
        for(int i=0;i<10&&source.ifCalls()==1;++i)controller.update(input);
        CHECK(source.ifCalls()==2&&controller.state()==HollowAiState::Tactic);
    }
    CHECK(load(R"(
REGISTER_GOAL(123456,"Probe")
function Probe_Activate(ai,goal) goal:AddSubGoal(1000,15,0);goal:AddSubGoal(2000,5) end
function OnIf_123456(ai,goal,code)
 goal:ClearSubGoal()
 if goal:GetSubGoalNum()~=0 then ai:StaleConditionalTail() end
 goal:AddSubGoal(2000,7);goal:AddSubGoal_Front(2000,9)
end
)"));
    {
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));
        CHECK(s.source_plan(s.source_context,input,plan)&&plan.duration==9);
        CHECK(s.source_plan(s.source_context,input,plan)&&plan.duration==7);
        CHECK(source.ifCalls()==1);
    }
    CHECK(load(R"(
REGISTER_GOAL(123456,"Probe")
function Probe_Activate(ai,goal) goal:AddSubGoal(1000,15,0);goal:AddSubGoal(2000,4) end
function OnIf_123456(ai,goal,code) ai:SetTimer(0,30) end
)"));
    {
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));
        CHECK(s.source_plan(s.source_context,input,plan)&&plan.duration==4&&source.ifCalls()==1);
    }
    CHECK(load(R"(
REGISTER_GOAL(123456,"Probe")
function Probe_Activate(ai,goal)
 if not ai:IsFinishTimer(0) then ai:FalseHealSuccess() end
 goal:AddSubGoal(2100,10,3200,0,0);goal:AddSubGoal(1000,15,0)
end
function OnIf_123456(ai,goal,code) ai:SetTimer(0,30) end
)"));
    {
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));
        for(int i=0;i<3;++i)CHECK(s.source_plan(s.source_context,input,plan)&&plan.unsupported_action==3200&&source.ifCalls()==0);
        CHECK(source.unsupported()==3&&!source.error());
    }
    CHECK(load(R"(
REGISTER_GOAL(123456,"Probe")
function Probe_Activate(ai,goal) goal:AddSubGoal(1000,15,0) end
function OnIf_123456(ai,goal,code) goal:AddSubGoal(1000,15,0) end
)"));
    {
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));
        CHECK(!s.source_plan(s.source_context,input,plan));
        CHECK(source.ifCalls()==24&&source.ifFailures()==1&&std::strstr(source.error(),"budget"));
        CHECK(!s.source_plan(s.source_context,input,plan)&&source.ifFailures()==1);
    }
    CHECK(load(R"(
REGISTER_GOAL(123456,"Probe")
function Probe_Activate(ai,goal)
 goal:AddSubGoal(1000,15,0)
 for i=1,22 do goal:AddSubGoal(2000,1) end
end
function OnIf_123456(ai,goal,code)
 for i=1,3 do goal:AddSubGoal(2000,1) end
end
)"));
    {
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));
        CHECK(!s.source_plan(s.source_context,input,plan)&&source.ifFailures()==1&&std::strstr(source.error(),"capacity"));
    }
    for(const char* arg:{"nil","true","0.5","2147483648"}){
        const auto code=std::string("REGISTER_GOAL(123456,'Probe')\nfunction Probe_Activate(ai,goal) goal:AddSubGoal(1000,15,")+arg+") end\nfunction OnIf_123456(ai,goal,code) end\n";
        CHECK(load(code.c_str()));OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));
        CHECK(!s.source_plan(s.source_context,input,plan)&&source.ifCalls()==0&&source.ifFailures()==1);
    }
    CHECK(load("REGISTER_GOAL(123456,'Probe')\nfunction Probe_Activate(ai,goal) goal:AddSubGoal(1000,15,0) end\n"));
    {
        OriginalHollow source;HollowAiSettings s;CHECK(setup(source,s));
        CHECK(!s.source_plan(s.source_context,input,plan)&&source.ifCalls()==1&&std::strstr(source.error(),"missing"));
    }
    // Successful children expose their result to OnIf. The established conservative
    // failure policy abandons dependent callbacks, so a failed movement/attack must
    // never report a success-only reward/heal cooldown via its old tail.
    auto resultScenario=[&](const char* goal,int expected,bool attack,bool failNav,bool timeout)->bool {
        const auto code=std::string("REGISTER_GOAL(123456,'Probe')\nfunction Probe_Activate(ai,goal) ")+goal+
            ";goal:AddSubGoal(1000,15,0) end\nfunction OnIf_123456(ai,goal,code) "
            "if goal:GetLastSubGoalResult()~="+std::to_string(expected)+
            " then ai:WrongSubGoalResult() end;goal:AddSubGoal(2000,100) end\n";
        if(!load(code.c_str()))return false;
        OriginalHollow source;HollowAiSettings settings;if(!setup(source,settings))return false;
        HollowAiController controller;if(!controller.init(settings))return false;
        // Movement failure/timeout must start outside its 0.1 m surface reach.
        // The touching .25 m bodies used by attacks already satisfy Approach.
        HollowAiInput in;in.player=ds::Vec3(0,0,attack?0.5f:1.5f);in.player_radius=.25f;in.dt=0.1f;in.line_of_sight=true;
        for(int i=0;i<10&&controller.state()!=(attack?HollowAiState::Approach:HollowAiState::Tactic);++i)controller.update(in);
        if(source.lastGoalResult()!=0||source.ifCalls()!=0)return false;
        if(attack) {
            in.attack_active=true;controller.update(in);
            if(controller.state()!=HollowAiState::Attack)return false;
            in.attack_finished=expected==1;controller.update(in);
            in.attack_finished=false;in.attack_active=false;
        } else if(failNav) {
            // The first tick starts this goal's navigation request; any failure
            // from the previous child is intentionally stale on that tick.
            controller.update(in);in.navigation_failed=true;
        }
        else if(!timeout)in.feet=in.player; // reach source Approach target before its deadline
        controller.update(in);in.navigation_failed=false;
        const unsigned callbacks=expected==1?1:0;
        for(int i=0;i<20&&source.ifCalls()==0;++i)controller.update(in);
        if(source.ifCalls()!=callbacks||source.ifFailures()!=0||source.error()||source.lastGoalResult()!=expected)return false;
        for(int i=0;i<5;++i)controller.update(in);
        if(source.ifCalls()!=callbacks||source.lastGoalResult()!=expected)return false;
        settings.source_reset(settings.source_context,false);
        if(source.lastGoalResult()!=-1)return false;
        controller.reset(ds::Vec3());
        return source.lastGoalResult()==0;
    };
    CHECK(resultScenario("goal:AddSubGoal(2100,10,3000,0,0)",1,true,false,false));
    CHECK(resultScenario("goal:AddSubGoal(2100,10,3000,0,0)",-1,true,false,false));
    CHECK(resultScenario("goal:AddSubGoal(2000,0.05)",1,false,false,true));
    CHECK(resultScenario("goal:AddSubGoal(2015,10,0,0.1,0,0,0)",1,false,false,false));
    CHECK(resultScenario("goal:AddSubGoal(2015,10,0,0.1,0,0,0)",-1,false,true,false));
    CHECK(resultScenario("goal:AddSubGoal(2015,0.05,0,0.1,0,0,0)",-1,false,false,true));
    std::filesystem::remove_all(tmp);
    std::puts("Source If goals: queue order, clear, animation boundary, reset, unsupported dependencies, malformed and bounded callbacks passed");
    return 0;
}
