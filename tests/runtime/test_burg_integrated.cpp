// Full CPU world integration. GPU/DSP/APT are explicitly outside this test.
// Production polling, fixed-step player, collision, source actors/AI/events,
// animation/TAE/contacts, save worker and MapSession cleanup are linked unchanged.
#include "runtime/game_runtime.h"
#include "gameplay/progression/burg_source_tables.h"
#include "gameplay/progression/neutral_npc_state.h"
#include "gameplay/progression/world_object_policy.h"
#include "gameplay/testing/taurus_input_test.h"
#include "taurus_victory_input.h"
#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <vector>
namespace host_graphics {size_t liveBytes();size_t peakBytes();}
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class RuntimeInputHarness {
    static void require(bool ok,const char* what){if(!ok){std::fprintf(stderr,"WORLD REQUIRE FAILED: %s\n",what);std::abort();}}
public:
    static int rc31Population(const char* trace_path,const char* schedule,bool missing_clip=false,bool no_diagnostics=false,bool tower_ranged=false);
    static int run(const char* assets,const char* route,const char* trace_path,const char* schedule,const char* behavior) {
#ifdef DS_GAMEAPP_STARTUP_HOST
        if(!std::strcmp(behavior,"rc31-population"))return rc31Population(trace_path,schedule);
        if(!std::strcmp(behavior,"rc31-missing-clip"))return rc31Population(trace_path,schedule,true);
        if(!std::strcmp(behavior,"rc31-no-diagnostics"))return rc31Population(trace_path,schedule,false,true);
        if(!std::strcmp(behavior,"rc31-tower-ranged"))return rc31Population(trace_path,schedule,false,false,true);
#endif
        const bool seam_probe=!std::strcmp(behavior,"seam-hid-probe");
        const bool native_plunge_victory=!std::strcmp(behavior,"plunge-victory-driver"),native_plunge_miss=!std::strcmp(behavior,"plunge-miss-driver");
        const bool native_plunge=!std::strcmp(behavior,"plunge-driver") || native_plunge_victory || native_plunge_miss;
        const bool native_tower=!std::strcmp(behavior,"tower-driver") || native_plunge;
        const bool death_retry=!std::strcmp(behavior,"death-retry-driver");
        const bool world_victory=!std::strcmp(behavior,"world-victory-driver") || death_retry;
        const bool native_victory=!std::strcmp(behavior,"victory-driver") || world_victory;
        {
            BurgWorldTrace ring;
            for(unsigned i=0;i<BurgWorldTrace::kCapacity+7;++i){BurgWorldTrace::Sample sample;sample.frame=i;ring.add(sample);}
            require(ring.count()==BurgWorldTrace::kCapacity && ring.at(0).frame==7 && ring.at(ring.count()-1).frame==BurgWorldTrace::kCapacity+6,"bounded trace wrap ordering");
        }
        const bool schedule_ok=std::string(schedule)=="60" || std::string(schedule)=="30" || std::string(schedule)=="20" ||
            std::string(schedule)=="mixed" || std::string(schedule)=="100ms" || std::string(schedule)=="200ms" || std::string(schedule)=="long-gaps";
        require(schedule_ok,"explicit supported frame schedule");
        ds::app::GameApp app;PersistentSession persistent;auto runtime=std::make_unique<GameRuntime>(app,persistent);auto& r=*runtime;auto& m=r.map_;auto& c=app.config();
#ifdef DS_GAMEAPP_STARTUP_HOST
        require(app.initialize(),"actual GameApp initialization");
        const char* expected=std::getenv("DS_EXPECT_BURG_MODE");const int expected_mode=expected?std::atoi(expected):40;
        require(c.dev_burg_input==expected_mode,"embedded config survived actual GameApp guard");
        require(std::strlen(c.shutdown_run_id)==32,"effective32hex nonce through Config and GameApp");
        if(expected_mode==40)require(c.original_ai && !c.dev_burg_no_npcs && c.game,"actual startup preserves original AI and player");
        std::printf("ACTUAL_GAMEAPP_STARTUP mode=%d nonce=%s assets=%s saves=%s\n",c.dev_burg_input,c.shutdown_run_id,c.data_root,c.save_dir);
        if(!std::strcmp(behavior,"startup-world-check")) {
            require(BurgInputTest::worldInteractionFixture(c.dev_burg_input),"world driver admitted");
            require(persistent.prepare(app),"actual persistent session prepares isolated initial save");
            require(persistent.progression_save_enabled && persistent.progression_save_loaded,"source-valid initial fixture was loaded");
            require(persistent.progression.quantity(2019)==1,"actual initial key reaches world interaction policy");
            std::printf("ACTUAL_WORLD_INITIAL_SAVE map=%u key2019=%u loaded=1 enabled=1 codec=%u/%u\n",persistent.progression.currentMap(),persistent.progression.quantity(2019),AsylumSaveCodec::kVersion,persistent.progression.snapshot().version);
            return 0;
        }
        if(!std::strcmp(behavior,"startup-check"))return 0;
        if(!std::strcmp(behavior,"world-interaction-driver")) {
            require(BurgInputTest::worldInteractionFixture(c.dev_burg_input),"world mode admitted by actual GameApp");
            require(persistent.prepare(app) && persistent.progression_save_loaded && persistent.progression_save_enabled,"actual isolated initial save preparation");
            c.async=false;c.sound=false;c.ui=false; // explicit HOST GPU/DSP/UI boundary, after actual startup guard
            require(m.lifecycle_.begin(),"world map owner begins");std::strcpy(m.map_id_,c.map);
            require(r.loadScene(),"real source map/collision/NVM load");
            r.initializeActors();require(r.initializePlayer(),"actual source player/interaction startup");
            const Vec3 start=r.player.position();const uint32_t initial_revision=persistent.progression.revision();
            const auto schedule_name=std::string(schedule);unsigned n=0;uint64_t steps=0;bool early_a=false,release_a=false;r.frame_start=svcGetSystemTick();
            std::unique_ptr<FILE,int(*)(FILE*)> chest_trace(
                c.dev_burg_input>=96 && c.dev_burg_input<=98 ? std::fopen(trace_path,"wx") : nullptr,std::fclose);
            if(c.dev_burg_input>=96 && c.dev_burg_input<=98) {
                require(bool(chest_trace),"exclusive chest route observation trace");
                std::fprintf(chest_trace.get(),"frame,steps,x,y,z,yaw,grounded,state,clip,driver_phase,door,door_hint,loot_hint,opened,collected,lot,item,quantity,revision\n");
            }
            while(n<20000 && !r.development_.world_input.complete() && !r.development_.world_input.failed()) {
                const float mixed[]={1.f/120,1.f/60,1.f/30,1.f/20,.1f,.2f};
                const double dt=schedule_name=="60"?1./60:schedule_name=="30"?1./30:schedule_name=="20"?1./20:
                    schedule_name=="mixed"?mixed[n%6]:schedule_name=="100ms"?(n%17==0?.1:1./60):
                    schedule_name=="200ms"?(n%23==0?.2:1./60):(n%41==0?.8:1./60);
                runtime_hid_host::down=runtime_hid_host::held=runtime_hid_host::up=0;runtime_hid_host::circle={};
                if(c.dev_burg_input==95 && !early_a && m.source_object_action.phase()==WorldObjectAction::Phase::Playing && r.player.state()==CharacterState::Idle) {
                    runtime_hid_host::down=runtime_hid_host::held=KEY_A;early_a=true;release_a=true;
                }else if(release_a){runtime_hid_host::up=KEY_A;release_a=false;}
                runtime_hid_host::advance(dt);r.frame=n;GameRuntime::Frame frame;
                require(r.pollInput(frame),"ordinary runtime HID poll remains live");
                require(r.updatePlayer(frame),"ordinary production player step");r.prepareView(frame);r.updateCombat(frame);steps+=frame.simulation_steps;++n;
                if(chest_trace) {
                    const auto feet=r.player.position();const int owner=r.development_.world_door;
                    const auto* binding=owner>=0?WorldObjectPolicy::object(world_maps::id(c.map),m.actors.world.name(m.actors.doors.handle(owner))):nullptr;
                    const auto* chest=binding?ChestLifecycle::source(binding->map,binding->entity):nullptr;
                    uint32_t flag=0,item=0,quantity=0;
                    if(chest)for(const auto& row:world_source::kChestLotRows)if(row.lot==chest->lot) {
                        flag=row.flag;const auto& reward=world_source::kChestLotItems[row.first_item];
                        item=reward.item;quantity=persistent.progression.quantity(ItemKind(unsigned(reward.category)),item);
                    }
                    std::fprintf(chest_trace.get(),"%u,%llu,%.9f,%.9f,%.9f,%.9f,%u,%u,%lu,%u,%d,%d,%d,%u,%u,%lu,%lu,%lu,%lu\n",
                        n,(unsigned long long)steps,feet.x,feet.y,feet.z,r.player.yaw(),unsigned(r.player.grounded()),unsigned(r.player.state()),
                        (unsigned long)r.player.actionClipId(),r.development_.world_input.phase(),owner,m.actors.door_hint,m.chest_loot_hint,
                        unsigned(chest && persistent.progression.flag(chest->opened_flag)),unsigned(flag && persistent.progression.flag(flag)),
                        (unsigned long)(chest?chest->lot:0),(unsigned long)item,(unsigned long)quantity,(unsigned long)persistent.progression.revision());
                    std::fflush(chest_trace.get());
                }
                if(early_a && m.source_object_action.active())require(r.player.state()!=CharacterState::Climbing,"A cannot register/use ladder before actual object completion");
            }
            const bool complete=r.development_.world_input.complete();const Vec3 finish=r.player.position();const int mode=c.dev_burg_input;
            std::printf("WORLD_INTERACTION_HID mode=%d schedule=%s complete=%u failed=%u frames=%u steps=%llu start=(%.7f %.7f %.7f) finish=(%.7f %.7f %.7f) HP=%.7f SP=%.7f source11010100=%u door11010191=%u key2019=%u key2010=%u revision=%u->%u reason=%s HOST_GPU_DSP_NOT_MODELED=1\n",
                mode,schedule,unsigned(complete),unsigned(r.development_.world_input.failed()),n,(unsigned long long)steps,start.x,start.y,start.z,finish.x,finish.y,finish.z,r.player.health(),r.player.stamina(),unsigned(persistent.progression.flag(11010100)),unsigned(persistent.progression.flag(11010191)),persistent.progression.quantity(2019),persistent.progression.quantity(2010),initial_revision,persistent.progression.revision(),r.development_.world_input.reason());
            require(complete,"ordinary source world interaction completes under current fixed-step schedule");
            if(mode==91){const auto* binding=WorldObjectPolicy::object(persistent.progression.currentMap(),m.actors.world.name(m.actors.doors.handle(r.development_.world_door)));
                require(binding && WorldObjectPolicy::opened(*binding,persistent.progression),"source door persists with map-qualified original flags");
                if(binding->requirement_type==1)require(persistent.progression.has(binding->requirement)||persistent.progression.has(binding->alternate),"source key retained after opening");}
            if(mode==95)require(early_a && persistent.progression.flag(11010100) && m.source_object_action.complete(),"source kick event and actual object animation complete after earlyA rejection");
            if(mode==94 || mode==90)require(persistent.progression.revision()==initial_revision,"rejected interaction has no persistent side effect");
            if(mode==100 || mode==101) {
                // Explicit HOST component boundary after the real HID/contact
                // sequence: invoke the production bonfire actor-reset owners.
                // This is not a native ordinary-input bonfire acceptance claim.
                const auto souls=persistent.progression.souls();
                persistent.progression.resetEnemyDefeats();respawnActors(&m.actors,&persistent.progression);
                bool found=false;
                for(int i=0;i<m.actors.actor_count;++i) {
                    const auto& actor=m.actors.actors[i];if(actor.progression_key!=neutral_source::kEntity)continue;
                    found=true;
                    if(mode==101)require(NeutralNpcState::dead(persistent.progression) && !actor.aliveForGameplay() &&
                        !m.actors.world.visible(actor.ch) && !m.actors.combat.enabled(actor.combat),"source permanent NPC death survives real actor reset");
                    else require(NeutralNpcState::hostile(persistent.progression) && !NeutralNpcState::dead(persistent.progression) &&
                        !actor.interaction_only && actor.aliveForGameplay() && m.actors.combat.enabled(actor.combat),"hostile NPC remains alive and hostile after actor reset");
                }
                require(found && persistent.progression.souls()==souls,"actor reset never repeats NPC rewards");
                std::printf("HOST_NPC_REST_COMPONENT mode=%d source1461/1462=%u/%u souls=%u; direct production reset after actual HID death/hostility; NOT native rest evidence\n",mode,
                    unsigned(NeutralNpcState::hostile(persistent.progression)),unsigned(NeutralNpcState::dead(persistent.progression)),souls);
            }
            r.shutdown();require(!m.actors.model_count && !m.coll.data && !m.source_object_action.active() && host_graphics::liveBytes()==0,"world action/actor/CPU/GPU owners release");
            return 0;
        }
        require(!std::strcmp(c.data_root,assets) && !std::strcmp(c.map,"m10_01_00_00"),"effective actual config assets/map");
        require(!c.async && !c.sound && !c.ui && !c.title_screen,"explicit HOST-only service boundary config");
#endif
        require(std::strlen(assets)<sizeof(c.data_root),"asset root capacity");std::snprintf(c.data_root,sizeof(c.data_root),"%s",assets);std::strcpy(c.map,"m10_01_00_00");
        const bool reload_mode=!std::strcmp(behavior,"reload-rest"),black_mode=!std::strcmp(behavior,"black-knight-35");c.dev_burg_input=seam_probe?BurgInputTest::kSeamResidency:reload_mode?0:black_mode?35:native_tower?(native_plunge_victory?BurgInputTest::kPlungeVictoryFixture:native_plunge_miss?BurgInputTest::kPlungeMissFixture:native_plunge?BurgInputTest::kPlungeFixture:TaurusTowerInput::kMode):death_retry?BurgInputTest::kTaurusDeathRetry:world_victory?BurgInputTest::kWorldTaurusVictory:native_victory?BurgInputTest::kTaurusVictory:40;c.async=false;c.sound=false;c.ui=false;c.title_screen=false;c.combat_pressure=true;c.combat_log=true;
        // Source-valid checkpoint fixture, before simulation begins. No one-shot
        // Burg object/optional-enemy/Taurus victory flags, no test stat overrides.
        auto& p=persistent.progression;p.newGame(7);require(p.initializeKnightEquipment(),"Knight equipment");require(p.awardLot(1082)==ProgressionState::LotResult::Awarded,"Oscar equipment history");
        require(p.setFlag(16)&&p.setFlag(11810000)&&p.setFlag(11020001)&&p.enterMap(1001),"completed first journey history");
        require(BonfireController().interact(burg_source::kBonfire,p)==BonfireController::Result::Rested,"Burg checkpoint activation");
        if(death_retry)require(p.addSouls(300)==300,"explicit source-valid INITIAL earned/rested souls fixture; never runtime HP/flags injection");
        AsylumSaveData loaded{};
        if(reload_mode) {
            const char* input_save=std::getenv("DS_M75_LOAD_SAVE");require(input_save && AsylumSaveCodec::loadFile(input_save,&loaded),"saved victory input");
            require(p.restore(loaded.progression)&&p.flag(taurus_source::kDefeated),"actual saved Taurus defeat");
        }
        m.lifecycle_.begin();std::strcpy(m.map_id_,c.map);require(r.loadScene(),"source scene/collision/navigation");
        Vec3 spawn;float yaw;require(r.sceneSpawnPoint(burg_source::kCheckpoint,&spawn,&yaw),"source checkpoint transform");
        persistent.save_data.progression=persistent.progression.snapshot();persistent.save_data.checkpoint_valid=true;persistent.save_data.checkpoint_entity=burg_source::kCheckpoint;
        persistent.save_data.checkpoint_position=spawn;persistent.save_data.checkpoint_yaw=yaw;persistent.checkpoint_ready_=true;std::strcpy(persistent.checkpoint_map_,c.map);
        if(reload_mode)persistent.save_data=loaded;
        const uint32_t initial_souls=p.souls(),initial_rng=p.snapshot().loot_rng;
        const std::string save_path=std::string(trace_path)+".sav";
        std::snprintf(persistent.progression_save_path,sizeof(persistent.progression_save_path),"%s",save_path.c_str());
        persistent.progression_save_enabled=true;
        require(AsylumSaveCodec::saveFile((save_path+".initial").c_str(),persistent.save_data),"initial source checkpoint save");
        if(black_mode) {
            // Accepted C1d near-alley INITIAL player fixture. No actor movement,
            // HP/progression mutation during the run; not world-route evidence.
            r.entry_request_.has_position=true;r.entry_request_.position={5.7f,-15.725496f,99.5f};r.entry_request_.yaw=1.3258f;
        }
        if(native_tower || (native_victory && !world_victory))require(c.has_start && !p.flag(taurus_source::kEntranceSeen) && !p.flag(taurus_source::kBattle) && !p.flag(taurus_source::kDefeated),"explicit initial near-arena fixture, source activation unset");
        if(world_victory)require(!c.has_start && !p.flag(taurus_source::kEntranceSeen) && !p.flag(taurus_source::kBattle) && !p.flag(taurus_source::kDefeated),"ordinary world victory has no start override or activated boss");
        r.initializeActors();require(r.initializePlayer(),"live actors/player binding");std::printf("HOST_PLAYER_ADMISSION game=%u avatar=%u paused=%u cfg_game=%u bench=%u UI=%u mode=%d\n",unsigned(r.game_mode),unsigned(r.avatar_ready),unsigned(r.paused),unsigned(c.game),unsigned(r.bench.active),unsigned(r.ui_ready),c.dev_burg_input);require(m.actors.enemy_ai_count>=9,"nine existing source enemies remain enabled");require(reload_mode?!m.actors.taurus_boss.active():m.actors.taurus_boss.active(),"source Taurus residency follows permanent defeat");
        if(seam_probe){
            const Vec3 initial=r.player.position();bool moved=false;unsigned polled=0;r.frame_start=svcGetSystemTick();
            for(unsigned frame=0;frame<150;++frame){
                runtime_hid_host::held=runtime_hid_host::down=runtime_hid_host::up=0;runtime_hid_host::circle={0,0};
                runtime_hid_host::advance(1./30);r.frame=frame;GameRuntime::Frame f;
                require(r.pollInput(f),"seam probe ordinary poll");require(r.updatePlayer(f),"seam probe controller");
                r.prepareView(f);r.updateCombat(f);++polled;
                if(length(r.player.position()-initial)>.5f){moved=true;break;}
            }
            std::printf("SEAM_POST_HID_PROBE moved=%u polls=%u from=(%.7f %.7f %.7f) to=(%.7f %.7f %.7f) rawCircle=0 source_collision=active HOST_ONLY=1\n",unsigned(moved),polled,initial.x,initial.y,initial.z,r.player.position().x,r.player.position().y,r.player.position().z);
            r.shutdown();require(!m.actors.model_count&&!m.coll.data&&host_graphics::liveBytes()==0,"seam probe ownership cleanup");
            require(moved,"seam intent survives both actual HID poll and legacy Burg merge");return 0;
        }
        if(!reload_mode && !black_mode) {
            CollisionFilter filter;filter.accept=PlayerCollisionLayers::accept;filter.user=&m.player_collision_layers;
            for(int x=8;x<=42;x+=2) {
                const Vec3 target(float(x),15.85f,TaurusVictoryInput::bridgeCenterZ(float(x)));
                GroundHit hit;NavPoint nav;
                // These are HID steering targets on a support band, not exact
                // prescribed foot positions. Its min/max midpoint may cross
                // source rubble: verify real walkable floor within one foot
                // radius, rather than assume every median is a flat triangle.
                bool floor=false;Vec3 support=target;
                for(int dx=-1;dx<=1 && !floor;++dx)for(int dz=-1;dz<=1 && !floor;++dz) {
                    if(dx && dz)continue;
                    support=target+Vec3(dx*r.player.settings().radius,0,dz*r.player.settings().radius);
                    floor=m.col_query.groundQuery(support,.6f,.6f,r.player.settings().radius,filter,&hit) && hit.normal.y>=.65f;
                }
                std::printf("INPUT_SUPPORT x=%d target_z=%.7f support_x=%.7f support_z=%.7f normal=%.7f triangle=%u\n",x,target.z,support.x,support.z,hit.normal.y,hit.surface.triangle);
                require(floor,"input strategy band has actual nearby source floor support");
                require(m.navmesh.nearestPoly(support,1,NavFilter(),&nav),"input strategy band projects onto source NVM");
            }
            std::puts("INPUT_STRATEGY_SOURCE_SUPPORT 18 source collision/NVM positions verified; no world mutation");
        }
        std::printf("TAURUS_RESIDENCY active=%u model=%d source_defeat=%u\n",unsigned(m.actors.taurus_boss.active()),m.actors.taurus_model,unsigned(p.flag(taurus_source::kDefeated)));
        if(m.actors.taurus_boss.active())
            require(m.actors.taurus_boss.data() && m.actors.taurus_boss.data()->clip_keys,
                "live Taurus retains source keys on the existing segmented memory owner");
        std::printf("WORLD_START checkpoint=%u pos=(%.7f %.7f %.7f) HP=%.4f SP=%.4f actors=%d AI=%d Lua_bytes=%zu GPU_model=NOT_MODELED\n",burg_source::kCheckpoint,r.player.position().x,r.player.position().y,r.player.position().z,r.player.health(),r.player.stamina(),m.actors.actor_count,m.actors.enemy_ai_count,size_t(m.actors.original_ai.memoryBytes()));
        FILE* points=std::fopen(route,"r");require(points,"route input");std::vector<Vec3> path;Vec3 v;while(std::fscanf(points,"%f %f %f",&v.x,&v.y,&v.z)==3)path.push_back(v);std::fclose(points);require(path.size()>1,"route length");
        require(length(path.front()-spawn)<.15f,"full route begins at source checkpoint");
        require(path.size()==BurgTaurusWorldInput::kCount,"source route count");
        for(unsigned n=0;n<path.size();++n)require(length(path[n]-BurgTaurusWorldInput::kRoute[n])<.00002f,"compiled route identity");
        FILE* trace=std::fopen(trace_path,"w");require(trace,"trace output");
        FILE* boss_trace=std::fopen((std::string(trace_path)+".taurus.csv").c_str(),"w");require(boss_trace,"boss trace output");
        std::fputs("frame,seconds,player_x,player_y,player_z,boss_x,boss_y,boss_z,yaw,state,clip,time,goal,completion,blocked,replans,path_points,destination_x,destination_y,destination_z,distance_to_point,HP,boss_HP,decisions,If_calls\n",boss_trace);
        std::fputs("frame,step,steps,render_ms,target,phase,x,y,z,dx,dy,dz,yaw,state,grounded,HP,SP,raw_down,raw_held,raw_up,down,held,up,stick_x,stick_y,boss_state,boss_HP,boss_decisions,ambush_flag,Lua_bytes,host_cpu_ms,ground_hit,ground_y,ground_triangle,ground_part,ground_material,ground_flags,normal_x,normal_y,normal_z,nav_poly,scene_geometry_bytes\n",trace);
        r.frame_start=svcGetSystemTick();uint64_t steps=0;unsigned previous_keys=0;float seconds=0,arrival=-1;
        double total_dropped=0;bool death_clip_seen=false,estus_consumed=false,ordinary_death=false,natural_respawn=false,route_complete=false,rest_requested=false,rest_verified=false,route_interrupted=false;unsigned roll_admissions=0;TaurusInputTest fight;TaurusVictoryInput victory_input;QueuedButtonTap roll_tap;
        const bool return_mode=!std::strcmp(behavior,"tower-return"),plunge_mode=!std::strcmp(behavior,"plunge");
        const bool tower_mode=!std::strcmp(behavior,"tower")||return_mode||plunge_mode;
        bool ever_climbed=false,tower_reached=false,boss_landed=false,jump_started=false,down_started=false,down_landed=false,falling_started=false,falling_recovered=false,plunge_press_sent=false;
        float fight_dt=FixedStep::kStep,plunge_damage=0,arrival_hp=0;unsigned return_frames=0,arrival_blocks=0;
        const bool center_fight=!std::strcmp(behavior,"fight-center"),safe_fight=!std::strcmp(behavior,"fight-roll")||center_fight;uint32_t roll_attack=0;float roll_time=-1,rolled_window=-1;
        const bool victory_mode=!std::strcmp(behavior,"victory");
        const bool death_estus=!std::strcmp(behavior,"death-after-estus");
        const uint32_t initial_estus=p.quantity(201);
        const bool contacts_mode=!std::strcmp(behavior,"contacts"),fight_mode=!std::strcmp(behavior,"fight")||contacts_mode||safe_fight||victory_mode,roll_mode=!std::strcmp(behavior,"roll"),route_death=!std::strcmp(behavior,"route-death"),death_mode=!std::strcmp(behavior,"death")||route_death||death_estus;
        for(unsigned frame=0;frame<90000 && seconds<(death_retry?1200.f:(victory_mode || native_victory)?900.f:600.f);++frame) {
            r.frame=frame;
            const Vec3 before=r.player.position();Vec3 direction{};unsigned keys=0;
            if(reload_mode) {
                require(!m.actors.taurus_boss.active() && m.actors.taurus_model<0 && p.flag(taurus_source::kDefeated),"defeated boss resources never reload on rest");
                if(rest_requested && frame>120 && p.quantity(201)==p.estusCapacity()) {rest_verified=true;break;}
                const Vec3 bonfire(burg_source::kBonfirePosition[0],burg_source::kBonfirePosition[1],burg_source::kBonfirePosition[2]);
                Vec3 gap=bonfire-before;gap.y=0;if(length(gap)>.01f)direction=normalize(gap);
                if(m.actors.bonfire_hint==int(burg_source::kBonfire) && !rest_requested){keys|=KEY_A;rest_requested=true;direction={};}
                if(rest_requested)direction={};
                if(seconds>20)break;
            }
            if(route_complete) {
                if(!fight_mode && !death_mode && !roll_mode && !tower_mode)break;
                const auto& a=m.actors;TaurusInputTest::View view;
                view.player=before;view.hp=r.player.health();view.grounded=r.player.grounded();view.locked=r.lock.locked();view.stamina=r.player.stamina();view.boss=a.taurus_boss.feet();view.boss_hp=a.taurus_controller.hp();
                view.climbing=r.player.state()==CharacterState::Climbing;
                const auto state=a.taurus_controller.state();view.defeated=state==AsylumDemonState::Defeated;
                view.active=state!=AsylumDemonState::Standby && state!=AsylumDemonState::Entrance && a.taurus_boss.active();
                const auto clip=a.taurus_boss.clipState();view.clip=clip.anim_id;view.clip_time=clip.time;
                if(clip.clip>=0 && a.taurus_boss.data()) {
                    const auto& data=*a.taurus_boss.data();const auto& anim=data.anims[clip.clip];
                    for(unsigned k=0;k<anim.event_count;++k){const auto& e=data.events[anim.first_event+k];if(e.type==1){if(view.first_window<0 || e.start<view.first_window)view.first_window=e.start;view.last_window=std::max(view.last_window,e.end);}}
                }
                auto input=fight.tick(fight_dt,view,tower_mode?24:death_mode?20:roll_mode?23:25);
                if(victory_mode) {
                    const auto player_state=r.player.state();
                    const bool mobile=player_state==CharacterState::Idle || player_state==CharacterState::Moving || player_state==CharacterState::Running;
                    input=victory_input.tick(fight_dt,view,{player_state==CharacterState::Acting,
                        mobile || r.player.canTransition(CharacterController::ActionClip::Item),r.estus_use.active(),p.quantity(201)});
                }
                if(safe_fight) {
                    // HOST HID tactics only. Observe actual source TAE windows,
                    // evade each new impact group and stay on the bridge axis.
                    // No actor, combat, animation, HP/SP or progression mutation.
                    if(clip.anim_id!=roll_attack || clip.time<roll_time)rolled_window=-1;
                    roll_attack=clip.anim_id;roll_time=clip.time;
                    if(clip.clip>=0 && a.taurus_boss.data()) {
                        const auto& data=*a.taurus_boss.data();const auto& animation=data.anims[clip.clip];
                        for(unsigned i=0;i<animation.event_count;++i) {
                            const auto& e=data.events[animation.first_event+i];if(e.type!=1 || e.start<=rolled_window || clip.time<e.start-.13f || clip.time>e.end || view.stamina<=30)continue;
                            input.guard=false;input.attack=false;input.roll=true;
                            input.direction={before.x<4?1.f:before.x>43?-1.f:before.x>view.boss.x?1.f:-1.f,0,0};rolled_window=e.start;break;
                        }
                    }
                    if(before.x<2 && input.direction.x<0){input.direction={1,0,0};input.attack=false;}
                    if(before.x>45 && input.direction.x>0){input.direction={-1,0,0};input.attack=false;}
                    if(center_fight && std::fabs(before.z-119.3f)>.25f) {
                        Vec3 recenter(input.direction.x,0,std::clamp(119.3f-before.z,-1.f,1.f));
                        if(length(recenter)>0)input.direction=normalize(recenter);
                        input.attack=false;
                    }
                }
                if(contacts_mode && a.taurus_controller.hp()<taurus_source::kHp && r.player.health()<arrival_hp && a.blocked>arrival_blocks)break;
                if(tower_mode) {
                    ever_climbed|=r.player.state()==CharacterState::Climbing;bool inside=false;
                    m.actors.original_ai.data()->contains(1012743,before,inside);
                    if(ever_climbed && r.player.grounded() && r.player.state()!=CharacterState::Climbing && inside)tower_reached=true;
                    if(tower_reached && !plunge_mode){input={};input.guard=true;}
                    bool boss_upper=false;m.actors.original_ai.data()->contains(1012743,a.taurus_boss.feet(),boss_upper);
                    jump_started|=clip.anim_id==3009;down_started|=clip.anim_id==3008;
                    if(jump_started && tower_reached && boss_upper && a.taurus_on_ground && clip.anim_id!=3009 && clip.anim_id!=3008 && a.taurus_boss.feet().y>20.8f)boss_landed=true;
                    if(boss_landed && !return_mode && !plunge_mode)break;
                    if(boss_landed && return_mode) {
                        ++return_frames;input={};
                        const Vec3 down(-.976281f,0,.216507f);
                        if(view.climbing)input.direction=down;
                        else if(before.y>22){input.direction=down;if(return_frames%20==5)input.a=true;}
                        else {Vec3 gap=Vec3(42,15.8f,120)-before;gap.y=0;if(length(gap)>.3f)input.direction=normalize(gap);else input.guard=true;}
                        bool bridge=false;m.actors.original_ai.data()->contains(1012742,a.taurus_boss.feet(),bridge);
                        if(down_started && a.taurus_on_ground && bridge && clip.anim_id!=3008 && a.taurus_boss.feet().y<20.8f){down_landed=true;break;}
                    }
                    if(plunge_mode && !plunge_press_sent && tower_reached && !view.grounded && !view.climbing && before.y<23 && before.y>view.boss.y+.7f) {
                        Vec3 gap=view.boss-before;gap.y=0;
                        if(length(gap)<=3.2f){input.attack=true;input.lock=!view.locked;plunge_press_sent=true;}
                    }
                    if(plunge_mode && falling_recovered)break;
                    if(seconds-arrival>180)break;
                }
                if(death_estus && !estus_consumed && frame%20==0 && view.hp>0){input={};input.item=true;}
                direction=input.direction;
                const auto edge=roll_tap.tick(input.roll,false);
                if(edge.held)keys|=KEY_B;
                if(input.a)keys|=KEY_A;
                Vec3 ladder_gap=before-Vec3(48.95f,16,117.10f);ladder_gap.y=0;
                if(tower_mode && !tower_reached && !view.climbing && !input.a && length(ladder_gap)>.6f)keys|=KEY_B;
                if(input.attack)keys|=KEY_R;if(input.guard)keys|=KEY_L;if(input.item)keys|=KEY_DDOWN;if(input.lock)keys|=KEY_DUP;
                if(input.exit || seconds-arrival>(victory_mode?720.f:360.f))break;
            }
            const Vec3 forward=forwardFromAngles(r.follow.orbitYaw(),0),right=cross(forward,Vec3(0,1,0));
            runtime_hid_host::held=keys;runtime_hid_host::down=keys&~previous_keys;runtime_hid_host::up=previous_keys&~keys;previous_keys=keys;
            runtime_hid_host::circle={s16(std::lround(150*dot(direction,right))),s16(std::lround(150*dot(direction,forward)))};
            // The ordinary ladder input is stick up/down, independent of camera
            // yaw. Feeding a world heading here made the20FPS fixture climb down.
            if(tower_mode && r.player.state()==CharacterState::Climbing)runtime_hid_host::circle={0,s16(return_mode && boss_landed?-150:150)};
            double dt=1./30;if(!std::strcmp(schedule,"60"))dt=1./60;else if(!std::strcmp(schedule,"20"))dt=.05;
            else if(!std::strcmp(schedule,"mixed")){const double rates[]={1./60,1./30,.05};dt=rates[frame%3];if(frame%121==120)dt=.1;if(frame%317==316)dt=.2;if(frame%991==990)dt=.6;}
            else if(!std::strcmp(schedule,"100ms")){if(frame%121==120)dt=.1;}
            else if(!std::strcmp(schedule,"200ms")){if(frame%121==120)dt=.2;}
            else if(!std::strcmp(schedule,"long-gaps")){if(frame%97==96)dt=1./120;if(frame%317==316)dt=.6;if(frame%991==990)dt=1.;}
            runtime_hid_host::advance(dt);seconds+=float(dt);const auto begin=std::chrono::steady_clock::now();GameRuntime::Frame f;
            if(!r.pollInput(f)){if(black_mode)break;require(native_victory?(r.development_.victory_input.complete()||r.development_.victory_input.failed()):native_tower?(r.development_.tower_input.complete()||r.development_.tower_input.failed()):(r.development_.burg_world_input.complete()||r.development_.burg_world_input.failed()),"driver exit provenance");break;}
            const u32 merged_down=f.down,merged_held=f.held,merged_up=f.up;
            const auto previous_state=r.player.state();const float boss_hp_before=m.actors.taurus_controller.hp();
            require(r.updatePlayer(f),"updatePlayer");fight_dt=float(f.simulation_steps)*FixedStep::kStep;
            if(previous_state!=CharacterState::Rolling && r.player.state()==CharacterState::Rolling)++roll_admissions;r.prepareView(f);r.updateCombat(f);r.saveProgression(false);total_dropped+=r.fixed_clock.droppedSeconds();
            estus_consumed|=p.quantity(201)<initial_estus;
            death_clip_seen|=m.actors.taurus_boss.clipState().anim_id==2200;
            if(plunge_mode || native_plunge) {
                if(native_plunge)plunge_press_sent|=(merged_down&KEY_R)!=0;
                falling_started|=r.player.fallingAction();
                if(m.actors.attack.falling && m.actors.taurus_controller.hp()<boss_hp_before)plunge_damage+=boss_hp_before-m.actors.taurus_controller.hp();
                falling_recovered|=falling_started && r.player.grounded() && !r.player.fallingAction();
            }
            const auto cpu=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();steps+=f.simulation_steps;if(frame==3)require(steps>0,"HOST input/controller must execute fixed steps; reject stale/inconsistent objects");const Vec3 after=r.player.position(),delta=after-before;
            CollisionFilter filter;filter.accept=PlayerCollisionLayers::accept;filter.user=&m.player_collision_layers;GroundHit ground;
            const bool supported=m.col_query.groundQuery(after,.4f,1,r.player.settings().radius,filter,&ground);
            NavPoint nav;const bool found=m.navmesh.nearestPoly(after,2,NavFilter(),&nav);
            const auto& driver=r.development_.burg_world_input;
            {const auto& a=m.actors;const auto clip=a.taurus_boss.clipState();const auto feet=a.taurus_boss.feet();Vec3 point;const bool target=a.taurus_controller.sourceMovementTarget(after,&point);
             std::fprintf(boss_trace,"%u,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%u,%u,%.7f,%u,%u,%u,%u,%u,%.7f,%.7f,%.7f,%.7f,%.4f,%.4f,%u,%u\n",frame,seconds,after.x,after.y,after.z,feet.x,feet.y,feet.z,a.taurus_boss.yaw(),unsigned(a.taurus_controller.state()),clip.anim_id,clip.time,a.taurus_controller.sourceGoal(),unsigned(a.taurus_command.source_event),unsigned(a.taurus_blocked),a.taurus_replans,a.taurus_nav_path.point_count,point.x,point.y,point.z,target?length(point-feet):-1,r.player.health(),a.taurus_controller.hp(),a.taurus_ai.decisions(),a.taurus_ai.ifCalls());}
            std::fprintf(trace,"%u,%llu,%d,%.7f,%u,%u,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%.7f,%u,%u,%.5f,%.5f,%u,%u,%u,%u,%u,%u,%d,%d,%u,%.5f,%u,%u,%zu,%.7f,%u,%.7f,%u,%s,%u,%u,%.7f,%.7f,%.7f,%d,%u\n",
                frame,(unsigned long long)steps,f.simulation_steps,f.frame_ms,world_victory?r.development_.victory_input.entryWaypoint():driver.waypoint(),unsigned(world_victory?r.development_.victory_input.entryPhase():driver.phase()),after.x,after.y,after.z,delta.x,delta.y,delta.z,r.follow.orbitYaw(),unsigned(r.player.state()),unsigned(r.player.grounded()),r.player.health(),r.player.stamina(),f.raw_down,f.raw_held,f.raw_up,merged_down,merged_held,merged_up,int(f.cp.dx),int(f.cp.dy),unsigned(m.actors.taurus_controller.state()),m.actors.taurus_controller.hp(),m.actors.taurus_ai.decisions(),unsigned(p.flag(61010518)),size_t(m.actors.original_ai.memoryBytes()),cpu,unsigned(supported),supported?ground.height:0,supported?ground.surface.triangle:0,supported?m.coll.parts[ground.surface.part].name:"",supported?ground.surface.material:0,supported?ground.surface.flags:0,supported?ground.normal.x:0,supported?ground.normal.y:0,supported?ground.normal.z:0,found?nav.poly:-1,m.sstats.geometry_bytes);
            if(route_death && !route_interrupted && driver.waypoint()>=12) {
                route_interrupted=true;c.dev_burg_input=0;r.development_.burg_world_pending_exit=false;
                std::printf("ORDINARY_ROUTE_DEATH_INPUT standing_after_ambush=1 waypoint=%u HP=%.5f source_activated=%u\n",driver.waypoint(),r.player.health(),unsigned(p.flag(11010005)));
            }
            if(driver.complete() && !route_complete) {
                route_complete=true;arrival=seconds;arrival_hp=r.player.health();arrival_blocks=m.actors.blocked;c.dev_burg_input=0;r.development_.burg_world_pending_exit=false;
                std::printf("WORLD_ARRIVAL complete=1 ordinary=1 checkpoint=%u source_activated=%u boss_AI_decisions=%u HP=%.5f SP=%.5f time=%.5f\n",r.active_respawn_entity,unsigned(p.flag(11010005)),m.actors.taurus_ai.decisions(),r.player.health(),r.player.stamina(),seconds);
            }
            if(r.player.health()<=0){ordinary_death=true;if(!death_mode && !death_retry)break;}
            if(ordinary_death && r.player.health()>0 && !natural_respawn){
                natural_respawn=true;
                if(death_retry){
                    require(r.active_respawn_entity==burg_source::kCheckpoint && r.player.health()==r.player.maxHealth() && p.quantity(201)==p.estusCapacity() && !p.flag(taurus_source::kDefeated) && m.actors.taurus_controller.hp()==taurus_source::kHp,"real combat death restores checkpoint, resources and undefeated source boss");
                    std::printf("DEATH_RETRY_RESPAWN checkpoint=%u player=(%.7f %.7f %.7f) HP=%.6f estus=%u boss_HP=%.6f entrance=%u battle=%u undefeated=1 souls=%u bloodstain=%u RNG=%u\n",r.active_respawn_entity,r.player.position().x,r.player.position().y,r.player.position().z,r.player.health(),p.quantity(201),m.actors.taurus_controller.hp(),unsigned(p.flag(taurus_source::kEntranceSeen)),unsigned(p.flag(taurus_source::kBattle)),p.souls(),p.recovery().souls,p.snapshot().loot_rng);
                }else break;
            }
            if(driver.failed())break;
            ++r.frame;
        }
        if(victory_mode || native_victory) {
            if(world_victory)require(death_retry?(r.development_.victory_input.firstRouteCompleted() && r.development_.victory_input.entryWaypoint()>BurgTaurusWorldInput::kAfterFog):r.development_.victory_input.entryWaypoint()==BurgTaurusWorldInput::kCount,"first101 ordinary route waypoints and real post-fog retry precede victory");
            require((route_complete || (native_victory && r.development_.victory_input.complete())) && (death_retry?(ordinary_death&&natural_respawn&&r.development_.victory_input.retried()):!ordinary_death) && r.player.health()>0 && p.flag(taurus_source::kDefeated) &&
                m.actors.taurus_controller.hp()<=0 && death_clip_seen &&
                m.actors.taurus_controller.state()==AsylumDemonState::Defeated,"ordinary live victory with completed source death2200");
            require(p.souls()==initial_souls+taurus_source::kSouls,"exact source one-time 3000 souls");
            require(roll_admissions>0,"queued directional B release admits ordinary roll, not neutral backstep");
            require(m.actors.taurus_ai.decisions()>0 && !m.actors.taurus_ai.error(),"Original Lua active through actual death");
            std::printf("VICTORY_SOURCE completed_death2200=1 real_damage=1 source_reward=%u actual_souls=%u rolls=%u guards=%u estus_remaining=%u Lua_decisions=%u\n",
                taurus_source::kSouls,p.souls(),roll_admissions,m.actors.blocked-arrival_blocks,p.quantity(201),m.actors.taurus_ai.decisions());
        }
        if(death_estus) {
            require(estus_consumed && ordinary_death && natural_respawn,"ordinary Estus use followed by actual boss death/respawn");
            require(r.active_respawn_entity==burg_source::kCheckpoint && r.player.health()==r.player.maxHealth() &&
                p.quantity(201)==p.estusCapacity() && !p.flag(taurus_source::kDefeated) &&
                m.actors.taurus_controller.hp()==taurus_source::kHp,"source checkpoint HP/Estus/boss reset");
            std::printf("DEATH_RESPAWN_SOURCE checkpoint=%u HP=%.5f estus=%u/%u boss_HP=%.5f recovery_souls=%u\n",
                r.active_respawn_entity,r.player.health(),p.quantity(201),p.estusCapacity(),m.actors.taurus_controller.hp(),p.recovery().souls);
        }
        if(route_death)require(route_interrupted && natural_respawn && !p.flag(11010005) && p.flag(61010518),"natural ambush death/respawn retains source object but does not activate boss");
        if(roll_mode){require(roll_admissions>0,"ordinary roll admitted against actual Taurus");std::printf("TAURUS_ORDINARY_ROLL admissions=%u iframe_windows=source stamina=%.5f\n",roll_admissions,r.player.stamina());}
        if(black_mode) {
            require(p.flag(11010861) && p.souls()==initial_souls+800 && p.quantity(1030)==1,"accepted mode35 victory/reward regression");
            std::printf("BLACK_KNIGHT_MODE35 source_defeat=%u souls=%u chunk=%u ring=%u runtime_input=production Lua=%zu\n",unsigned(p.flag(11010861)),p.souls(),p.quantity(1030),p.quantity(ItemKind::Accessory,147),size_t(m.actors.original_ai.memoryBytes()));
        }
        if(reload_mode) {
            require(rest_verified && p.souls()==initial_souls && p.snapshot().loot_rng==initial_rng,"ordinary rest retains one-time reward/RNG");
            std::printf("RELOAD_REST_RESULT checkpoint=%u defeat=%u boss_state=%u souls=%u initial_souls=%u estus=%u/%u ordinary_A=%u no_duplicate_reward=1\n",r.active_respawn_entity,unsigned(p.flag(taurus_source::kDefeated)),unsigned(m.actors.taurus_controller.state()),p.souls(),initial_souls,p.quantity(201),p.estusCapacity(),unsigned(rest_requested));
        }
        r.combat_log.flush();r.lock_log.flush();r.saveProgression(true);require(persistent.save_worker.stop(),"save worker joined");require(!persistent.save_worker.failures(),"save worker no write failures");
        AsylumSaveData saved{};require(AsylumSaveCodec::loadFile(save_path.c_str(),&saved),"actual save bytes reload");ProgressionState restored;require(restored.restore(saved.progression),"saved progression restore");
        require(saved.checkpoint_entity==burg_source::kCheckpoint && saved.checkpoint_valid,"Burg checkpoint preserved");
        require(restored.flag(61010518)==p.flag(61010518) && restored.flag(11010005)==p.flag(11010005) && restored.flag(taurus_source::kDefeated)==p.flag(taurus_source::kDefeated),"event persistence");
        require(restored.snapshot().loot_rng==p.snapshot().loot_rng && restored.souls()==p.souls() && restored.quantity(ItemKind::Weapon,1456000)==p.quantity(ItemKind::Weapon,1456000),"souls/inventory unchanged by codec");
        require(!m.actors.original_ai.error()[0]&&!m.actors.taurus_ai.error(),"original Lua remains healthy");
        const auto& driver=r.development_.burg_world_input;
        std::printf("WORLD_RESULT result=%s behavior=%s waypoint=%u/%u reason=%s pos=(%.7f %.7f %.7f) HP=%.5f SP=%.5f boss_state=%u boss_HP=%.5f boss_decisions=%u source_activated=%u defeated=%u ordinary_death=%u natural_respawn=%u souls=%u Lua=%zu seconds=%.5f dropped_seconds=%.7f\n",world_victory?"WORLD_VICTORY":native_victory?"FOCUSED_VICTORY_FIXTURE":native_tower?"FOCUSED_TOWER_FIXTURE":route_death?"ORDINARY_ROUTE_DEATH":black_mode?"FOCUSED_BLACK_KNIGHT":reload_mode?"RELOAD_ONLY":route_complete?"ROUTE_COMPLETE":"ROUTE_FAILED",behavior,world_victory?r.development_.victory_input.entryWaypoint():driver.waypoint(),BurgTaurusWorldInput::kCount,world_victory?r.development_.victory_input.reason():driver.reason(),r.player.position().x,r.player.position().y,r.player.position().z,r.player.health(),r.player.stamina(),unsigned(m.actors.taurus_controller.state()),m.actors.taurus_controller.hp(),m.actors.taurus_ai.decisions(),unsigned(p.flag(11010005)),unsigned(p.flag(taurus_source::kDefeated)),unsigned(ordinary_death),unsigned(natural_respawn),p.souls(),size_t(m.actors.original_ai.memoryBytes()),seconds,total_dropped);
        if(tower_mode)std::printf("TOWER_OUTCOME player_climbed=%u player_upper=%u jump_started=%u boss_landed=%u down_started=%u down_landed=%u If=%u\n",unsigned(ever_climbed),unsigned(tower_reached),unsigned(jump_started),unsigned(boss_landed),unsigned(down_started),unsigned(down_landed),m.actors.taurus_ai.ifCalls());
        if(native_tower)std::printf("NATIVE_TOWER_OUTCOME mode=%d complete=%u failed=%u reason=%s up=%u down=%u upper_attack=%u sword_attempt=%u down_climbed=%u source_activation=%u battle=%u HP=%.7f SP=%.7f boss_HP=%.7f Lua=%u If=%u CPU_fixture=1 full_world_route=0\n",c.dev_burg_input,unsigned(r.development_.tower_input.complete()),unsigned(r.development_.tower_input.failed()),r.development_.tower_input.reason(),unsigned(r.development_.tower_input.upStarted()),unsigned(r.development_.tower_input.downStarted()),unsigned(r.development_.tower_input.upperAttack()),unsigned(r.development_.tower_input.swordAttempted()),unsigned(r.development_.tower_input.downClimbed()),unsigned(p.flag(taurus_source::kEntranceSeen)),unsigned(p.flag(taurus_source::kBattle)),r.player.health(),r.player.stamina(),m.actors.taurus_controller.hp(),m.actors.taurus_ai.decisions(),m.actors.taurus_ai.ifCalls());
        if(plunge_mode || native_plunge)std::printf("ORDINARY_FALLING_OUTCOME input_R=%u action_started=%u contact_damage=%.7f recovered=%u native_paired_throw=UNSUPPORTED\n",unsigned(plunge_press_sent),unsigned(falling_started),plunge_damage,unsigned(falling_recovered));
        if(contacts_mode)std::printf("CONTACT_PIPELINE_OUTCOME player_HP=%.7f arrival_HP=%.7f boss_HP=%.7f guards=%u\n",r.player.health(),arrival_hp,m.actors.taurus_controller.hp(),m.actors.blocked-arrival_blocks);
        if(native_victory)std::printf("NATIVE_VICTORY_OUTCOME mode=%d complete=%u failed=%u reason=%s defeat=%u battle=%u HP=%.7f boss_HP=%.7f souls=%u Lua=%u full_world_route=%u\n",c.dev_burg_input,unsigned(r.development_.victory_input.complete()),unsigned(r.development_.victory_input.failed()),r.development_.victory_input.reason(),unsigned(p.flag(taurus_source::kDefeated)),unsigned(p.flag(taurus_source::kBattle)),r.player.health(),m.actors.taurus_controller.hp(),p.souls(),m.actors.taurus_ai.decisions(),unsigned(world_victory));
        const bool accepted=(native_victory?r.development_.victory_input.complete():native_tower?(native_plunge_miss?(plunge_press_sent && falling_started && plunge_damage==0 && m.actors.taurus_controller.hp()==taurus_source::kHp):(r.development_.tower_input.complete() && (!native_plunge || (plunge_damage>0 && falling_recovered)) && (!native_plunge_victory || p.flag(taurus_source::kDefeated)))):plunge_mode?plunge_damage>0 && falling_recovered:return_mode?down_landed:tower_mode?boss_landed:contacts_mode?m.actors.taurus_controller.hp()<taurus_source::kHp && r.player.health()<arrival_hp && m.actors.blocked>arrival_blocks:fight_mode?p.flag(taurus_source::kDefeated):route_death?natural_respawn:black_mode?p.flag(11010861):reload_mode?rest_verified:route_complete) && (!death_mode || natural_respawn);
        std::fclose(boss_trace);std::fclose(trace);r.shutdown();require(!m.scene.isOpen()&&!m.coll.data&&!m.coll_bvh.data&&!m.col_query.valid()&&!m.actors.model_count&&!m.actors.original_ai.memoryBytes(),"actual map cleanup");require(!r.development_.burg_world_trace,"bounded diagnostic owner cleanup");require(host_graphics::liveBytes()==0,"CPU surrogate geometry cleanup");
        std::printf("HOST_GEOMETRY_SURROGATE peak_payload=%zu live_after_release=%zu GPU=NOT_MEASURED textures=NOT_MEASURED\n",host_graphics::peakBytes(),host_graphics::liveBytes());
        return accepted?0:1;
    }
};
#ifdef DS_GAMEAPP_STARTUP_HOST
#include "rc31_population_fixture.inc"
#endif
}
int main(int argc,char**argv){if(argc!=5&&argc!=6)return 2;setvbuf(stdout,nullptr,_IOLBF,0);return ds::runtime::RuntimeInputHarness::run(argv[1],argv[2],argv[3],argv[4],argc==6?argv[5]:"route");}
