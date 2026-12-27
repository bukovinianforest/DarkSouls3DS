// Compiles and calls the production GameRuntime::pollInput and updatePlayer.
// Only HID/time and non-input platform services are replaced (runtime_input_platform.cpp).
#include "runtime/game_runtime.h"
#include "gameplay/progression/firelink_source_tables.h"
#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <vector>
using namespace ds;using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"line%d %s\n",__LINE__,#x);}}while(0)
namespace ds::runtime {
class RuntimeInputHarness {
    ds::app::GameApp app_;
    PersistentSession persistent_;
    std::unique_ptr<GameRuntime> runtime_;
    FILE* trace_=nullptr;
    FILE* step_trace_=nullptr;
    unsigned jumps_=0,downs_=0,ups_=0,mismatches_=0;
    float minimum_sp_=91;
    u32 previous_physical_=0;
    bool sampled_b_=false;
    AsylumSaveData fixture_envelope_{};
public:
    explicit RuntimeInputHarness(const char* assets,const char* trace,bool route) {
        runtime_hid_host::down=runtime_hid_host::held=runtime_hid_host::up=0;runtime_hid_host::circle={};
        runtime_=std::make_unique<GameRuntime>(app_,persistent_);auto& r=*runtime_;auto& m=r.map_;
        const std::string root=std::string(assets)+"/maps/m10_02_00_00/";
        CHECK(loadCollision((root+"collision.dsc").c_str(),&m.coll)==LoadError::None);
        CHECK(loadCollisionBvh((root+"collision.bvh").c_str(),m.coll,&m.coll_bvh)==LoadError::None);
        CHECK(m.world.init(&m.coll));CHECK(m.fall_triggers.bind(m.world,firelink_source::kFallParts));
        CollisionQueryConfig config;config.bvh=&m.coll_bvh;CHECK(m.col_query.init(&m.world,config));
        CHECK(m.player_collision_layers.bindSourceFilters(&m.coll));CHECK(r.api_collision.bind(&m.col_query));
        CHECK(r.api_collision.setTriangleFilter(PlayerCollisionLayers::accept,&m.player_collision_layers));r.use_api_collision=true;
        persistent_.progression.newGame();CHECK(persistent_.progression.initializeKnightEquipment());
        if(const char* fixture=std::getenv("DS_RUNTIME_INPUT_SAVE")) {
            AsylumSaveData saved{};CHECK(AsylumSaveCodec::loadFile(fixture,&saved));
            CHECK(persistent_.progression.restore(saved.progression));
            CHECK(saved.checkpoint_entity==1022960 && saved.progression.current_map==1002);
            CHECK(saved.checkpoint_valid);fixture_envelope_=saved;
            CHECK(persistent_.progression.flag(11810000) && persistent_.progression.flag(11020001));
            std::printf("INPUT_INITIAL_SAVE path=%s Oscar1062=%u Crest=%u souls=%u checkpoint=%u; initial fixture only\n",
                fixture,unsigned(persistent_.progression.flag(1062)),persistent_.progression.quantity(ItemKind::Weapon,1456000),persistent_.progression.souls(),saved.checkpoint_entity);
        }
        CombatSettings native;applyKnightResources(persistent_.progression.weapon(),persistent_.progression.shield(),&native,persistent_.progression.stats());
        r.player.setResourceMaximums(persistent_.progression.stats().maxHealth(),float(persistent_.progression.stats().maxStamina()));r.player.setCombatSettings(native);
        const auto& start=firelink_source::kCheckpoint;r.player.setStart({start.x,start.y,start.z},start.yaw,&r.gameplayCollision());
        if(!fixture_envelope_.checkpoint_valid) {
            fixture_envelope_.checkpoint_valid=true;fixture_envelope_.checkpoint_entity=1022960;
            fixture_envelope_.checkpoint_position={start.x,start.y,start.z};fixture_envelope_.checkpoint_yaw=start.yaw;
        }
        r.follow.reset(r.player.position(),r.player.yaw(),&r.gameplayCollision());r.game_mode=r.avatar_ready=true;
        r.frame_start=svcGetSystemTick();r.active_respawn_entity=1022960;
        std::snprintf(app_.config().map,sizeof(app_.config().map),"m10_02_00_00");app_.config().dev_crow_input=route?6:0;
        // Actual source action clips; only the initial fixture is configured here.
        CharacterData character{};CHECK(loadCharacter((root+"chars/c0000/c0000.dsa").c_str(),&character)==LoadError::None);
        CharacterController::ActionClip clips[3]{};
        for(unsigned i=0;i<3;++i)for(unsigned j=0;j<character.anim_count;++j)if(character.anims[j].id==7815+i){clips[i].clip_id=7815+i;clips[i].duration=character.anims[j].duration;}
        CHECK(m.crow_nest.configure(clips));freeCharacter(&character);
        if(trace){trace_=std::fopen(trace,"w");CHECK(trace_);if(trace_)std::fputs("frame,ms,raw_down,raw_held,raw_up,down,held,up,b_tracking,b_jump,b_hold,requested_run,requested_jump,state_before,state_after,sp_before,sp_after,x,y,z,grounded,waypoint,phase,steps,nest\n",trace_);}
        if(trace && route) {
            const auto path=std::string(trace)+".steps.csv";step_trace_=std::fopen(path.c_str(),"w");CHECK(step_trace_);
            if(step_trace_)std::fputs("frame,sim_step,step_in_frame,steps,ms,waypoint,phase,phase_seconds,grounded_before,grounded_after,x_before,y_before,z_before,x,y,z,vx,vy,vz,move_x,move_z,run,jump,down,held,up,admitted,sp_before,sp_after,state_before,state_after,requested_run\n",step_trace_);
        }
    }
    ~RuntimeInputHarness(){
        if(trace_)std::fclose(trace_);
        if(step_trace_)std::fclose(step_trace_);
        auto& r=*runtime_;auto& m=r.map_;
        r.api_collision.bind(nullptr);r.legacy_collision.bind(nullptr);m.col_query.shutdown();m.world.shutdown();
        freeCollisionBvh(&m.coll_bvh);freeCollision(&m.coll);
    }
    bool frame(float dt,u32 down=0,u32 held=0,u32 up=0,circlePosition stick={}) {
        auto& r=*runtime_;runtime_hid_host::advance(dt);runtime_hid_host::down=down;runtime_hid_host::held=held;runtime_hid_host::up=up;runtime_hid_host::circle=stick;
        GameRuntime::Frame f;const auto before=r.player.state();const float sp=r.player.stamina();
        const bool context_before=r.device_context_blocked_;const bool running=r.pollInput(f);
        const auto merged_down=f.down,merged_held=f.held,merged_up=f.up;
        CHECK((f.raw_down&KEY_B)==(down&KEY_B));
        CHECK((f.raw_held&KEY_B)==(held&KEY_B));
        CHECK((f.raw_up&KEY_B)==(up&KEY_B));
        // Context transitions deliberately discard gameplay edges after polling.
        if(context_before!=r.device_context_blocked_)CHECK(!(merged_down|merged_held|merged_up));
        else {
            CHECK((merged_down&down&KEY_B)==(down&KEY_B));
            CHECK((merged_held&held&KEY_B)==(held&KEY_B));
            CHECK((merged_up&up&KEY_B)==(up&KEY_B));
        }
        if(running)CHECK(r.updatePlayer(f));
        if(step_trace_)for(unsigned n=0;n<r.development_.crow_step_count;++n) {
            const auto& t=r.development_.crow_steps[n];
            std::fprintf(step_trace_,"%u,%llu,%d,%d,%.6f,%u,%u,%.7f,%u,%u,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%u,%u,%u,%u,%u,%u,%.7f,%.7f,%u,%u,%u\n",
                t.frame,(unsigned long long)t.id,t.index,t.count,t.frame_ms,t.waypoint,t.phase,t.phase_seconds,unsigned(t.grounded_before),unsigned(t.grounded_after),
                t.before.x,t.before.y,t.before.z,t.after.x,t.after.y,t.after.z,t.velocity.x,t.velocity.y,t.velocity.z,t.movement.x,t.movement.z,
                unsigned(t.run),unsigned(t.jump),t.down,t.held,t.up,unsigned(t.admitted),t.sp_before,t.sp_after,unsigned(t.state_before),unsigned(t.state_after),unsigned(t.requested_run));
        }
        const auto after=r.player.state();
        if(r.cfg.dev_crow_input==6) {
            CHECK(r.development_.crow_step_count==unsigned(f.simulation_steps));
            for(unsigned n=0;n<r.development_.crow_step_count;++n) {
                const auto& t=r.development_.crow_steps[n];
                jumps_+=t.admitted;downs_+=t.down!=0;ups_+=t.up!=0;
                CHECK(!(t.down && t.up));CHECK(!t.down || t.held);CHECK(!t.up || !t.held);
                CHECK(!t.admitted || (t.grounded_before && t.jump && t.down));
                if(!((down|held|up)&KEY_B)) {
                    if(t.down)CHECK(!sampled_b_);
                    if(t.up)CHECK(sampled_b_);
                    CHECK(!sampled_b_ || t.held || t.up);
                }
                sampled_b_=t.held!=0;
                minimum_sp_=std::min(minimum_sp_,std::min(t.sp_before,t.sp_after));
                if(!t.requested_run && !(held&KEY_B) && t.state_after==CharacterState::Running)mismatches_++;
            }
        } else {
            jumps_+=before!=CharacterState::Jumping && after==CharacterState::Jumping;
            downs_+=(merged_down&KEY_B)!=0;ups_+=(merged_up&KEY_B)!=0;
        }
        if((down|held|up)&KEY_B)sampled_b_=(held&KEY_B)!=0;
        if(r.paused || r.cfg.dev_crow_input!=6)sampled_b_=r.b_tracking;
        minimum_sp_=std::min(minimum_sp_,r.player.stamina());
        if(trace_)std::fprintf(trace_,"%u,%.6f,%u,%u,%u,%u,%u,%u,%u,%u,%.7f,%u,%u,%u,%u,%.7f,%.7f,%.7f,%.7f,%.7f,%u,%u,%u,%d,%u\n",
            r.frame,f.frame_ms,down,held,up,merged_down,merged_held,merged_up,unsigned(r.b_tracking),unsigned(r.b_jump_press),r.b_held_time,
            unsigned(r.development_.crow_input.run),unsigned(r.development_.crow_input.jump),unsigned(before),unsigned(after),sp,r.player.stamina(),
            r.player.position().x,r.player.position().y,r.player.position().z,unsigned(r.player.grounded()),persistent_.crow_return_input_.world().waypoint(),
            unsigned(persistent_.crow_return_input_.world().phase()),f.simulation_steps,unsigned(CrowNest::inside(1002,r.player.position())));
        ++r.frame;return running;
    }
    void physical(float dt,bool b,bool move=true,u32 extra=0) {
        auto& r=*runtime_;const u32 held=(b?KEY_B:0)|extra;
        circlePosition stick{};
        if(move) {
            // Ordinary Circle Pad feedback in a small circle around the initial
            // checkpoint; never reset/set player position during the test.
            const auto& p=r.player.position();const auto& start=firelink_source::kCheckpoint;
            const Vec3 delta=Vec3(start.x,0,start.z)-Vec3(p.x,0,p.z);
            const Vec3 wish=length(delta)>.7f?delta*(1.f/length(delta)):Vec3(1,0,0);
            const Vec3 forward=forwardFromAngles(r.follow.orbitYaw(),0),right=cross(forward,Vec3(0,1,0));
            stick.dx=s16(std::lround(150*dot(wish,right)));stick.dy=s16(std::lround(150*dot(wish,forward)));
        }
        CHECK(frame(dt,held&~previous_physical_,held,previous_physical_&~held,stick));
        previous_physical_=held;
    }
    static void lifecycle(const char* assets,const char* output) {
        // The physical masks take the unchanged production path through polling,
        // B tracking, fixed-step buffering and the actual CharacterController.
        for(unsigned schedule=0;schedule<4;++schedule) {
            const auto path=std::string(output)+"/lifecycle-"+std::to_string(schedule)+".csv";
            RuntimeInputHarness h(assets,path.c_str(),false);auto& r=*h.runtime_;
            unsigned n=0;const auto dt=[&]() {const float mixed[]={1.f/120,1.f/60,1.f/30,1.f/20,.1f,.2f};return schedule<3?1.f/(schedule==0?60:schedule==1?30:20):mixed[n++%6];};
            const auto wait=[&](float seconds,bool held,bool move=true) {float t=0;while(t<seconds){const float d=dt();h.physical(d,held,move);t+=d;}};
            wait(1,false,false);CHECK(!r.b_tracking);
            // A short press/release outside the run window is an ordinary roll.
            h.physical(1.f/120,true,false);CHECK(r.b_tracking && !r.b_jump_press);
            h.physical(1.f/120,false,false);CHECK(!r.b_tracking && !r.b_jump_press);
            wait(2,false,false);CHECK(h.jumps_==0);
            const auto base_jumps=h.jumps_;
            for(unsigned repeat=0;repeat<3;++repeat) {
                wait(.6f,true);CHECK(r.b_tracking && r.b_held_time>=.2f);
                h.physical(1.f/60,false);CHECK(!r.b_tracking);
                h.physical(1.f/60,true);CHECK(r.b_jump_press); // run -> release -> jump
                wait(1.2f,true); // jump -> hold -> run
                h.physical(1.f/60,false);CHECK(!r.b_tracking && !r.b_jump_press);
                wait(2,false,false);
            }
            CHECK(h.jumps_==base_jumps+3);
            wait(3,true);CHECK(r.b_tracking && r.b_held_time>=.2f); // continuous hold, no repeating downs
            h.physical(1.f/60,false);CHECK(!r.b_tracking);
            const float released_sp=r.player.stamina();
            wait(10,false);CHECK(!r.b_tracking && r.player.state()!=CharacterState::Running);
            CHECK(r.player.stamina()>=released_sp && r.player.stamina()==float(h.persistent_.progression.stats().maxStamina()));
            // Pause cancellation clears the same authoritative runtime input state.
            wait(.5f,true);h.physical(1.f/30,true,true,KEY_START);CHECK(r.paused && !r.b_tracking);
            h.physical(1.f/30,false,false);h.physical(1.f/30,false,false,KEY_START);CHECK(!r.paused && !r.b_tracking);
            h.physical(1.f/30,false,false);CHECK(!r.b_tracking && r.combat_input.command()==CombatInputBuffer::Command::None);
            CHECK(r.player.health()==100);
            std::printf("RUNTIME_LIFECYCLE schedule=%u jumps=%u downs=%u ups=%u sp=%.3f health=%.3f tracking=%u\n",schedule,h.jumps_,h.downs_,h.ups_,r.player.stamina(),r.player.health(),unsigned(r.b_tracking));
        }
        {
            const auto path=std::string(output)+"/virtual-ownership.csv";
            RuntimeInputHarness h(assets,path.c_str(),true);auto& r=*h.runtime_;
            // Observe the press sample before its next fixed-step release.
            // Two samples may now occur inside one 30Hz render frame.
            for(unsigned n=0;n<8000 && h.downs_==0;++n)CHECK(h.frame(1.f/60));
            CHECK(h.downs_==1 && r.b_tracking);
            CHECK(h.frame(1.f/120,KEY_B,KEY_B,0)); // physical owner takes over the virtual hold
            CHECK(h.frame(1.f/120,0,0,KEY_B));CHECK(!r.b_tracking);
            // The development driver may be disabled while an input is buffered;
            // the ordinary pause boundary owns cancellation, then resume stays clear.
            CHECK(h.frame(1.f/30,KEY_START,KEY_START));CHECK(r.paused && !r.b_tracking);
            r.cfg.dev_crow_input=0;
            CHECK(h.frame(1.f/30,0,0,KEY_START));
            CHECK(h.frame(1.f/30,KEY_START,KEY_START));CHECK(!r.paused && !r.b_tracking);
            CHECK(h.frame(1.f/30,0,0,KEY_START));CHECK(!r.b_tracking);
            std::printf("VIRTUAL_RUNTIME_OWNERSHIP raw masks preserved, physical release clears latch, pause/disable cancellation passed\n");
        }
        // Virtual edge queue: presses on release polls, physical ownership and
        // cancellation, including the edges that do not reach a simulation tick.
        QueuedButtonTap tap;unsigned down=0,up=0;
        for(unsigned n=0;n<8;++n){const auto e=tap.tick(true,false);down+=e.down;up+=e.up;}
        for(unsigned n=0;n<10;++n){const auto e=tap.tick(false,false);down+=e.down;up+=e.up;}
        CHECK(down==8 && up==8 && tap.rejected()==0);
        CHECK(!tap.tick(true,true).down);CHECK(!tap.tick(false,true).up);
        CHECK(tap.tick(false,false).down);CHECK(tap.tick(false,false,true).up);CHECK(!tap.tick(false,false).held);
        CHECK(tap.tick(true,false).down);CHECK(!tap.tick(false,true).up); // physical hold takes ownership
        CHECK(!tap.tick(false,true).down);CHECK(!tap.tick(false,false).up); // physical up owns the release
        for(unsigned n=0;n<QueuedButtonTap::kPending+1;++n)tap.tick(true,true);
        CHECK(tap.rejected()==1);tap.tick(false,true,true);CHECK(!tap.tick(false,false).down);
        {
            RuntimeInputHarness h(assets,nullptr,false);auto& r=*h.runtime_;
            // Synthetic event-owner observation only: once the player action
            // ends, a still-playing independent world object cannot own B.
            // This input-only harness normally omits combat animation owners.
            // Native stamina correctly refuses an evade without its source
            // clip. Bind a real source roll before asking for roll admission.
            CharacterData source;const auto path=std::string(assets)+"/maps/m10_02_00_00/chars/c0000/c0000.dsa";
            CHECK(loadCharacter(path.c_str(),&source)==LoadError::None);
            const auto weight=equippedWeightClass(h.persistent_.progression);uint32_t ident=0;
            for(const auto& cls:combat_source::kRollClasses)if(cls.weight_class==weight)ident=cls.clips[0];
            int index=-1;for(uint32_t i=0;i<source.anim_count;++i)if(source.anims[i].id==ident)index=int(i);
            CHECK(index>=0);CharacterController::EvadeClip evade;
            if(index>=0){Vec3 total;evade.clip_id=ident;evade.duration=source.anims[index].duration;
                CHECK(rootMotionDelta(source,unsigned(index),0,evade.duration,&total));const float length_xz=std::sqrt(total.x*total.x+total.z*total.z);
                CHECK(length_xz>.05f);evade.direction=std::atan2(total.x,total.z);evade.count=evade.kMaxSamples;
                evade.source_stamina=true;evade.stamina_cost=player_source::kRollStaminaCost;evade.minimum_stamina=player_source::kRollMinimumStamina;
                CharacterController::ActionClip gates;gates.duration=evade.duration;
                if(sourceActionWindows(source,unsigned(index),&gates,equippedActionInputs(h.persistent_.progression))){
                    evade.source_windows=true;evade.window_count=gates.window_count;evade.stamina=gates.stamina;
                    for(unsigned i=0;i<gates.window_count;++i)evade.windows[i]=gates.windows[i];}
                for(int i=0;i<evade.count;++i){Vec3 sample;CHECK(rootMotionDelta(source,unsigned(index),0,evade.duration*float(i)/float(evade.count-1),&sample));evade.distance[i]=(sample.x*total.x+sample.z*total.z)/length_xz;}
                CHECK(r.player.setEvadeClips(&evade,1)==1);
            }
            freeCharacter(&source);
            CHECK(h.frame(1.f/60)); // First gameplay context transition consumes input.
            CHECK(r.map_.source_object_action.begin());
            std::printf("WORLD_OBJECT_B before state=%u grounded=%u SP=%.3f sinceRun=%.6f\n",unsigned(r.player.state()),unsigned(r.player.grounded()),r.player.stamina(),r.since_run_input);
            h.physical(1.f/60,true,true);CHECK(r.b_tracking);
            std::printf("WORLD_OBJECT_B down state=%u grounded=%u SP=%.3f tracking=%u command=%u\n",unsigned(r.player.state()),unsigned(r.player.grounded()),r.player.stamina(),unsigned(r.b_tracking),unsigned(r.combat_input.command()));
            h.physical(1.f/60,false,true);CHECK(!r.b_tracking);
            std::printf("WORLD_OBJECT_B up state=%u grounded=%u SP=%.3f tracking=%u command=%u\n",unsigned(r.player.state()),unsigned(r.player.grounded()),r.player.stamina(),unsigned(r.b_tracking),unsigned(r.combat_input.command()));
            // The release queues Roll; only an executed fixed step admits it.
            CHECK(r.combat_input.command()==CombatInputBuffer::Command::Roll || r.player.state()==CharacterState::Rolling);
            for(unsigned n=0;n<2 && r.player.state()!=CharacterState::Rolling;++n)h.physical(1.f/60,false,false);
            CHECK(r.player.state()==CharacterState::Rolling);
            std::printf("WORLD_OBJECT_B admitted state=%u SP=%.3f command=%u\n",unsigned(r.player.state()),r.player.stamina(),unsigned(r.combat_input.command()));
            r.map_.source_object_action.load(false);
        }
        {
            RuntimeInputHarness h(assets,nullptr,true);auto& r=*h.runtime_;
            for(unsigned n=0;n<180;++n)CHECK(h.frame(1.f/60));
            const auto tick=r.development_.crow_step_id;const auto feet=r.player.position();
            CHECK(h.frame(0));CHECK(r.development_.crow_step_id==tick && length(r.player.position()-feet)==0);
            CHECK(h.frame(1.f/240));CHECK(r.development_.crow_step_id==tick && length(r.player.position()-feet)==0);
            CHECK(h.frame(1.f/240));CHECK(r.development_.crow_step_id==tick && length(r.player.position()-feet)==0);
            CHECK(h.frame(1.f/120));CHECK(r.development_.crow_step_id==tick+1);
            // The same bounded FixedStep discards overdue whole steps. No
            // follower ticks, commands or movement are queued for dropped time.
            const auto previous=r.development_.crow_step_id;
            CHECK(h.frame(1.f));CHECK(r.development_.crow_step_id==previous+FixedStep::kMaxSteps);
            CHECK(r.fixed_clock.droppedSeconds()>.9);
        }
    }
    static int run(const char* assets,const char* output,bool only_lifecycle) {
        if(only_lifecycle) {
            lifecycle(assets,output);
            std::printf("Runtime HID lifecycle: %u checks, %u failures\n",checks,failures);return failures?1:0;
        }
        const char* labels[]={"60fps","30fps","20fps","legacy-30fps","legacy-mixed-stalls","mixed-60-30-20","100ms-stalls","200ms-stalls","long-gaps"};
        for(unsigned schedule=0;schedule<9;++schedule) {
            const std::string path=std::string(output)+"/route-"+std::to_string(schedule)+".csv";
            RuntimeInputHarness h(assets,path.c_str(),true);auto& r=*h.runtime_;auto& driver=h.persistent_.crow_return_input_;
            const auto revision=h.persistent_.progression.revision();std::array<bool,204> entered{};unsigned frames=0;bool alive=true;
            AsylumSaveData initial=h.fixture_envelope_;initial.progression=h.persistent_.progression.snapshot();
            initial.checkpoint_entity=r.active_respawn_entity;
            std::array<uint8_t,AsylumSaveCodec::kMaxEncodedBytes> initial_bytes{},final_bytes{};
            const auto initial_size=AsylumSaveCodec::encode(initial,initial_bytes.data(),initial_bytes.size());CHECK(initial_size>0);
            for(;frames<20000 && !driver.failed() && !r.map_.crow_nest.departureReady() && alive;++frames) {
                const float mixed[]={1.f/120,1.f/60,1.f/30,1.f/20,.1f,.2f};
                const float standard[]={1.f/60,1.f/30,1.f/20};
                const float stalls100[]={1.f/60,1.f/30,1.f/20,.1f};
                const float stalls200[]={1.f/60,1.f/30,1.f/20,.2f};
                const float gaps[]={1.f/120,1.f/60,.35f,1.f/30,.5f,1.f/20,.75f,1.f};
                const float dt=schedule<3?1.f/(schedule==0?60:schedule==1?30:20):schedule==3?1.f/30:
                    schedule==4?mixed[frames%6]:schedule==5?standard[frames%3]:schedule==6?stalls100[frames%4]:
                    schedule==7?stalls200[frames%4]:gaps[frames%8];
                const unsigned before=driver.world().waypoint();
                alive=h.frame(dt);
                const unsigned after=driver.world().waypoint();
                for(unsigned k=before;k<=after && k<entered.size();++k)entered[k]=true;
            }
            const unsigned visited=std::count(entered.begin(),entered.end(),true);
            std::printf("FULL_RUNTIME_ROUTE schedule=%u frames=%u index=%u visited=%u/204 complete=%u phase=%u reason=%s jumps=%u/%u B_down=%u B_up=%u mismatch=%u sp_min=%.3f hp=%.3f nest=%u departure=%u feet=(%.7f %.7f %.7f)\n",
                schedule,frames,driver.world().waypoint(),visited,unsigned(driver.world().complete()),unsigned(driver.world().phase()),driver.world().reason(),h.jumps_,driver.world().jumps(),h.downs_,h.ups_,h.mismatches_,h.minimum_sp_,r.player.health(),unsigned(CrowNest::inside(1002,r.player.position())),unsigned(r.map_.crow_nest.departureReady()),r.player.position().x,r.player.position().y,r.player.position().z);
            std::printf("ROUTE_SCHEDULE id=%u name=%s simulation_ticks=%llu dropped_last=%.6f checkpoint=%u\n",schedule,labels[schedule],(unsigned long long)r.development_.crow_step_id,r.fixed_clock.droppedSeconds(),r.active_respawn_entity);
            CHECK(driver.world().complete() && !driver.failed());CHECK(visited==204);CHECK(h.jumps_==8 && driver.world().jumps()==8);
            CHECK(h.downs_==8 && h.ups_==8 && h.mismatches_==0);CHECK(r.map_.crow_nest.departureReady());CHECK(r.map_.crow_nest.departureScene()==100230);
            CHECK(r.player.health()==100 && r.player.grounded());CHECK(h.persistent_.progression.revision()==revision);
            CHECK(!h.persistent_.progression.flag(11020300) && !h.persistent_.progression.flag(11020302));
            AsylumSaveData final=initial;final.progression=h.persistent_.progression.snapshot();final.checkpoint_entity=r.active_respawn_entity;
            const auto final_size=AsylumSaveCodec::encode(final,final_bytes.data(),final_bytes.size());
            const bool unchanged=final_size==initial_size && std::equal(initial_bytes.begin(),initial_bytes.begin()+initial_size,final_bytes.begin());
            CHECK(unchanged);
            std::printf("ROUTE_PERSISTENCE schedule=%u Oscar1062=%u Crest=%u souls=%u RNG=%u checkpoint=%u encoded_bytes=%u unchanged=%u\n",
                schedule,unsigned(h.persistent_.progression.flag(1062)),h.persistent_.progression.quantity(ItemKind::Weapon,1456000),
                h.persistent_.progression.souls(),final.progression.loot_rng,r.active_respawn_entity,final_size,unsigned(unchanged));
            if(const char* output_save=std::getenv("DS_RUNTIME_INPUT_OUTPUT_SAVE")) {
                const auto save=std::string(output_save)+"-"+std::to_string(schedule)+".bin";
                FILE* file=std::fopen(save.c_str(),"wb");CHECK(file);
                if(file){CHECK(std::fwrite(final_bytes.data(),1,final_size,file)==final_size);CHECK(std::fclose(file)==0);}
            }
        }
        std::printf("Full runtime HID: %u checks, %u failures\n",checks,failures);return failures?1:0;
    }
};
}
int main(int argc,char** argv){if(argc!=3 && argc!=4)return 2;setvbuf(stdout,nullptr,_IOLBF,0);return ds::runtime::RuntimeInputHarness::run(argv[1],argv[2],argc==4 && std::string(argv[3])=="--lifecycle");}
