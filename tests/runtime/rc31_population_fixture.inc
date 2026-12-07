// HOST component observation, real source world and ordinary polled HID only.
// This does not grant native rendering, complete route or bonfire acceptance.
int RuntimeInputHarness::rc31Population(const char* trace_path,const char* schedule,bool missing_clip,bool no_diagnostics,bool tower_ranged) {
    ds::app::GameApp app;PersistentSession persistent;
    auto owner=std::make_unique<GameRuntime>(app,persistent);auto& r=*owner;auto& m=r.map_;auto& c=app.config();
    require(app.initialize(),"RC31 actual GameApp initialization");
    if(no_diagnostics) {
        require(!app.log().open() && !app.log().threaded() && !app.log().queuedBytes(),"no diagnostic writer needed for gameplay");
        require(!c.log_dir[0] && !c.csv && !c.screenshot_after,"unavailable session creates no replacement output root");
        bool queued=true;require(!openTextOutput("must-not-create.csv",0,&queued) && !queued,"no synchronous file fallback");
    }
    require(c.game && c.original_ai && !c.dev_burg_input && !c.dev_burg_no_npcs && !c.dev_burg_encounter &&
            !c.has_start && !c.title_screen && !c.autoexit,"ordinary checkpoint/HID configuration");
    require(persistent.prepare(app) && persistent.progression_save_loaded && persistent.progression_save_enabled,
            "source-valid copied checkpoint loaded by production codec");
    c.async=false;c.sound=false;c.ui=false; // explicit HOST GPU/DSP/UI boundary
    require(m.lifecycle_.begin(),"source map owner");std::strcpy(m.map_id_,c.map);
    require(r.loadScene(),"real Burg scene/collision/BVH/NVM");r.initializeActors();
    require(m.actors.burg_bindings_ready,"all source NPC dependencies admitted");
    require(r.initializePlayer(),"ordinary Knight/checkpoint startup");
    auto& A=m.actors;unsigned required=0;
    for(const auto& source:burg_encounter::kNpcs) {
        int actor=-1;for(int i=0;i<A.actor_count;++i)if(A.actors[i].progression_key==source.key){require(actor<0,"unique source placement");actor=i;}
        require(actor>=0,"every supported source placement instantiated");const auto& a=A.actors[actor];
        require(!std::strcmp(A.models[a.model].name,source.model) && !std::strcmp(A.world.name(a.ch),source.part) &&
                a.entity_id==source.entity,"original model/part/entity identity");
        require(enemyAiForActor(&A,actor)>=0,"each source placement has original AI/GOAL binding");++required;
    }
    require(A.enemy_ai_count==kMaxEnemyAi,"complete bounded source controller roster");
    std::printf("RC31_ROSTER required=%u AI=%d models=%d actors=%d sizeof_Actors=%zu sizeof_AI=%zu source_codec=%u/%u Lua=%zu\n",
        required,A.enemy_ai_count,A.model_count,A.actor_count,sizeof(Actors),sizeof(EnemyAiRuntime),
        AsylumSaveCodec::kVersion,persistent.progression.snapshot().version,A.original_ai.memoryBytes());
    FILE* trace=std::fopen(trace_path,"wx");require(trace,"exclusive read-only observation trace");
    std::fputs("frame,entity,source_entity,part,model,x,y,z,AI,move,run,clip,time,playing,visible,HP\n",trace);
    if(tower_ranged) {
        // Initial save comes from a verified native bridge pose, before the
        // first simulation step. No actor/AI/animation or runtime player writes.
        unsigned shot_clips=0;double elapsed=0;r.frame_start=svcGetSystemTick();
        for(unsigned frame=0;frame<4000 && elapsed<35 && r.player.health()>0;++frame) {
            const double mixed[]={1./120,1./60,1./30,1./20,.1,.2};
            const double dt=!std::strcmp(schedule,"60")?1./60:!std::strcmp(schedule,"30")?1./30:
                !std::strcmp(schedule,"20")?1./20:!std::strcmp(schedule,"mixed")?mixed[frame%6]:(frame%41==0?.8:1./60);
            elapsed+=dt;runtime_hid_host::down=runtime_hid_host::held=runtime_hid_host::up=0;runtime_hid_host::circle={};
            runtime_hid_host::advance(dt);r.frame=frame;GameRuntime::Frame f;
            require(r.pollInput(f) && r.updatePlayer(f),"ordinary standing player/source tower perception");r.prepareView(f);r.updateCombat(f);
            for(int i=0;i<A.actor_count;++i)if(!std::strcmp(A.world.name(A.actors[i].ch),"c2550_0008") ||
                                               !std::strcmp(A.world.name(A.actors[i].ch),"c2550_0009")) {
                const auto& actor=A.actors[i];const auto& data=A.models[actor.model].data;const auto h=A.world.animation(actor.ch);const int clip=A.anim.clip(h);
                if(clip>=0 && data.anims[clip].id>=23000 && data.anims[clip].id<=23003)
                    shot_clips|=1u<<(data.anims[clip].id-23000);
                const auto feet=actorFeet(&A,i);const int n=enemyAiForActor(&A,i);
                if(frame%15==0)std::fprintf(trace,"%u,%u,%d,%s,%s,%.7f,%.7f,%.7f,%s,0,0,%u,%.6f,%u,%u,%.4f\n",
                    frame,actor.progression_key,actor.entity_id,A.world.name(actor.ch),A.models[actor.model].name,feet.x,feet.y,feet.z,
                    hollowAiStateName(A.enemy_ai[n].output.state),clip>=0?data.anims[clip].id:0,A.anim.time(h),
                    unsigned(A.anim.state(h)==AnimState::Playing),unsigned(A.world.onScreen(actor.ch)),actor.health);
            }
            if((shot_clips&12u)==12u && A.projectiles.spawned()>=2 && A.projectiles.bodyHits()>0 && A.hits_taken>0)break;
        }
        std::fclose(trace);
        std::printf("RC31_SOURCE_TOWER_RANGED schedule=%s seconds=%.6f clip_mask=%u spawned=%u body_contacts=%u player_hits=%u HP=%.6f vertical_gap=SOURCE_MSB scope=HOST_SOURCE_AI_NO_STATE_INJECTION\n",
            schedule,elapsed,shot_clips,A.projectiles.spawned(),A.projectiles.bodyHits(),A.hits_taken,r.player.health());
        require((shot_clips&12u)==12u,"source tower23002/23003 sequence actually plays across height difference");
        require(A.projectiles.spawned()>=2 && A.projectiles.bodyHits()>0 && A.hits_taken>0,"actual original tower ranged projectiles contact and damage player");
        r.shutdown();require(!m.coll.data && !m.actors.model_count && !m.actors.original_ai.memoryBytes(),"ranged map/resource teardown");return 0;
    }
    NavQuery guide;require(guide.init(&m.navmesh,4096),"test driver read-only NVM planner");NavPath path;unsigned waypoint=1;
    const auto* destination=burg_encounter::byPart("c2540_0001");require(destination,"source approach target");
    Vec3 target;for(int i=0;i<A.actor_count;++i)if(A.actors[i].progression_key==destination->key)target=A.actors[i].home;
    Vec3 previous[kMaxActors];for(int i=0;i<A.actor_count;++i)previous[i]=actorFeet(&A,i);
    float previous_time[kMaxActors]{};Mat34 previous_bone[kMaxActors]{};bool sampled[kMaxActors]{};
    unsigned runs=0,motion=0,loops=0,contacts=0,missing_requests=0;double elapsed=0;unsigned frame=0;u32 prior_held=0;
    r.frame_start=svcGetSystemTick();
    for(;frame<4000 && elapsed<20 && r.player.health()>0;++frame) {
        const double mixed[]={1./120,1./60,1./30,1./20,.1,.2};
        const double dt=!std::strcmp(schedule,"60")?1./60:!std::strcmp(schedule,"30")?1./30:
            !std::strcmp(schedule,"20")?1./20:!std::strcmp(schedule,"mixed")?mixed[frame%6]:(frame%41==0?.8:1./60);
        elapsed+=dt;runtime_hid_host::down=runtime_hid_host::held=runtime_hid_host::up=0;runtime_hid_host::circle={};
        NavFilter filter;filter.allow_ladder=filter.allow_drop=filter.allow_unknown=false;
        if(frame%60==0) {
            NavPoint start,goal;
            if(m.navmesh.nearestPoly(r.player.position(),1,filter,&start) && m.navmesh.nearestPoly(target,1,filter,&goal)) {
                guide.findPath(start,goal,filter,&path);waypoint=1;
            }
        }
        float nearest=1e9f;
        for(int i=0;i<A.actor_count;++i)if(A.actors[i].aliveForGameplay() && !A.actors[i].interaction_only) {
            const Vec3 gap=actorFeet(&A,i)-r.player.position();
            if(std::fabs(gap.y)<2)nearest=std::fmin(nearest,std::sqrt(gap.x*gap.x+gap.z*gap.z));
        }
        while(waypoint<path.point_count && length(path.points[waypoint]-r.player.position())<.35f)++waypoint;
        if(nearest>1.9f && waypoint<path.point_count) {
            Vec3 direction=path.points[waypoint]-r.player.position();direction.y=0;direction=normalize(direction);
            const Vec3 forward=forwardFromAngles(r.follow.orbitYaw(),0),right=cross(forward,Vec3(0,1,0));
            runtime_hid_host::circle={s16(std::lround(150*dot(direction,right))),s16(std::lround(150*dot(direction,forward)))};
        }
        // Ordinary camera buttons keep a naturally running source actor in view.
        for(int n=0;n<A.enemy_ai_count;++n)if(A.enemy_ai[n].output.move && A.enemy_ai[n].output.run) {
            const Vec3 gap=actorFeet(&A,A.enemy_ai[n].actor)-r.player.position();
            const float turn=std::remainder(std::atan2(-gap.x,-gap.z)-r.follow.orbitYaw(),6.2831853f);
            if(std::fabs(turn)>.12f)runtime_hid_host::held|=turn>0?KEY_DLEFT:KEY_DRIGHT;
            break;
        }
        if(nearest<3)runtime_hid_host::held|=KEY_L;
        const bool attack=nearest<2.4f && frame%45==0 && r.player.stamina()>25;
        if(attack)runtime_hid_host::held|=KEY_R;
        runtime_hid_host::down=runtime_hid_host::held&~prior_held;
        runtime_hid_host::up=prior_held&~runtime_hid_host::held;prior_held=runtime_hid_host::held;
        runtime_hid_host::advance(dt);r.frame=frame;GameRuntime::Frame f;
        require(r.pollInput(f) && r.updatePlayer(f),"ordinary runtime HID/player update");r.prepareView(f);r.updateCombat(f);
        contacts=A.hits+A.hits_taken;
        for(int n=0;n<A.enemy_ai_count;++n) {
            const auto& ai=A.enemy_ai[n];const auto& a=A.actors[ai.actor];const auto& data=A.models[a.model].data;
            const auto h=A.world.animation(a.ch);const int clip=A.anim.clip(h);const Vec3 feet=actorFeet(&A,ai.actor);
            const bool moved=length(feet-previous[ai.actor])>.0001f;previous[ai.actor]=feet;
            if(missing_clip && ai.output.move && ai.output.run && !std::strcmp(A.models[a.model].name,"c2550") && a.missing_locomotion_count) {
                ++missing_requests;require(!moved,"missing source locomotion never commits movement");
                require(a.missing_locomotion_count==1,"one bounded diagnostic for repeated missing500");
                require(clip>=0 && data.anims[clip].id%10000==0,"missing run uses stationary real source idle");
            }
            // Original GOAL_COMMON_ApproachTarget runs through Tactic as well as
            // Chase. Observe the requested locomotion, retaining the real AI
            // state in the trace rather than injecting a generic Chase state.
            if(moved && ai.output.move && ai.output.run) {
                require(clip>=0 && data.anims[clip].id%10000==500 && A.anim.state(h)==AnimState::Playing,"moving source run uses actual source clip");++runs;
                if(A.anim.time(h)<previous_time[ai.actor])++loops;
                for(uint32_t b=0;b<data.bone_count;++b)if(!std::strcmp(data.bones[b].name,"L Calf")) {
                    Mat34 pose;if(A.anim.boneModelTransform(h,int(b),&pose)) {
                        float changed=0;
                        for(unsigned row=0;row<3;++row)for(unsigned column=0;column<4;++column)
                            changed=std::fmax(changed,std::fabs(pose.m[row][column]-previous_bone[ai.actor].m[row][column]));
                        if(sampled[ai.actor] && changed>.0001f)++motion;
                        previous_bone[ai.actor]=pose;sampled[ai.actor]=true;
                    }break;
                }
            }
            previous_time[ai.actor]=A.anim.time(h);
            if(frame%15==0)std::fprintf(trace,"%u,%u,%d,%s,%s,%.7f,%.7f,%.7f,%s,%u,%u,%u,%.6f,%u,%u,%.4f\n",
                frame,a.progression_key,a.entity_id,A.world.name(a.ch),A.models[a.model].name,feet.x,feet.y,feet.z,
                hollowAiStateName(ai.output.state),unsigned(ai.output.move),unsigned(ai.output.run),clip>=0?data.anims[clip].id:0,
                A.anim.time(h),unsigned(A.anim.state(h)==AnimState::Playing),unsigned(A.world.onScreen(a.ch)),a.health);
        }
    }
    std::fclose(trace);guide.shutdown();
    std::printf("RC31_HID_COMPONENT schedule=%s frames=%u seconds=%.6f actual_run_samples=%u keyed_pose_changes=%u wraps=%u combat_contacts=%u player_HP=%.6f scope=HOST_ROSTER_AND_LOCAL_APPROACH_NOT_FULL_NATIVE_ROUTE\n",
        schedule,frame,elapsed,runs,motion,loops,contacts,r.player.health());
    if(missing_clip){require(missing_requests>10,"negative HOST asset exercises repeated real source run requests");
        std::printf("RC31_NEGATIVE_ASSET stationary_missing_requests=%u bounded_unique_missing_clip=1 NOT_FINAL_BUNDLE=1\n",missing_requests);}
    else require(runs>0 && motion>0,"natural local source run has actual advancing keyed pose");
    r.shutdown();require(!m.coll.data && !m.actors.model_count && !m.actors.original_ai.memoryBytes(),"map/resource teardown");
    return 0;
}
