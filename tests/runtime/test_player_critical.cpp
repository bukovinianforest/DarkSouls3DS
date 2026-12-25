// Actual runtime HID/controller/AI/animation/TAE/CombatWorld source integration.
// Initial source-supported near-NPC fixture only; no actor/HP/flag writes in the run.
#include "runtime/game_runtime.h"
#include <memory>
#include <string>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class RuntimeInputHarness {
    static void check(bool ok,const char* why){if(!ok){std::fprintf(stderr,"CRITICAL REQUIRE FAILED: %s\n",why);std::abort();}}
public:
    static int run(const char* assets,const char* map,const char* source_save,uint32_t entity,const char* schedule,const char* output,const char* scenario) {
        const bool parry_contact=std::strncmp(scenario,"parry-contact",13)==0;
        const bool wrong_angle=!std::strcmp(scenario,"wrong-angle");
        ds::app::GameApp app;PersistentSession persistent;auto runtime=std::make_unique<GameRuntime>(app,persistent);
        auto& r=*runtime;auto& m=r.map_;auto& c=app.config();
        check(std::strlen(assets)<sizeof(c.data_root),"HOST asset alias fits the unchanged AppConfig capacity");
        std::snprintf(c.data_root,sizeof(c.data_root),"%s",assets);std::snprintf(c.map,sizeof(c.map),"%s",map);
        c.dev_burg_input=c.dev_crow_input=c.dev_firelink_input=0;c.async=c.sound=c.ui=c.title_screen=false;
        c.combat_log=c.combat_pressure=true;
        AsylumSaveData saved;check(AsylumSaveCodec::loadFile(source_save,&saved),"source-valid initial save codec");
        persistent.save_data=saved;check(persistent.progression.restore(saved.progression),"source progression restoration");
        persistent.progression_save_loaded=true;persistent.checkpoint_ready_=saved.checkpoint_valid;
        std::snprintf(persistent.progression_save_path,sizeof(persistent.progression_save_path),"%s.sav",output);
        persistent.progression_save_enabled=true;
        m.lifecycle_.begin();std::strcpy(m.map_id_,c.map);check(r.loadScene(),"real source map/collision/navigation");
        check(m.player_collision_layers.bind(&m.coll,world_maps::id(c.map)),"source collision filter before initial fixture probe");
        r.initializeActors();int target=-1;
        for(int i=0;i<m.actors.actor_count;++i)if(m.actors.actors[i].progression_key==entity)target=i;
        check(target>=0,"source actor identity");auto& victim=m.actors.actors[target];
        check(victim.aliveForGameplay()&&!victim.interaction_only,"hostile source actor actually present");
        CharTransform transform;check(m.actors.world.getTransform(victim.ch,&transform),"source actor placement");
        const float yaw=2*std::atan2(transform.rotation[1],transform.rotation[3]);
        Vec3 point;bool support=false;GroundHit floor;
        // Read-only placement search BEFORE runtime input. No NPC is moved.
        for(float distance:{1.0f,.9f,.8f,1.2f}) {
            const Vec3 candidate=transform.position+Vec3(std::sin(yaw),0,std::cos(yaw))*distance*(parry_contact?1.f:-1.f);
            CollisionFilter f;f.accept=PlayerCollisionLayers::accept;f.user=&m.player_collision_layers;
            if(m.col_query.groundQuery(candidate,.4f,.8f,.32f,f,&floor) && floor.normal.y>=.65f) {
                point=candidate;point.y=floor.height;support=true;break;
            }
        }
        check(support,"source floor behind NPC");
        r.entry_request_.has_position=true;r.entry_request_.position=point;r.entry_request_.yaw=yaw-(parry_contact?0.f:3.14159265f)+(wrong_angle?3.14159265f:0);
        check(r.initializePlayer(),"ordinary player fixture initialization");
        const float hp=victim.health,sp=r.player.stamina();const uint32_t souls=persistent.progression.souls();
        if(!std::strcmp(scenario,"parry-shields")) {
            // HOST action fixtures, not ordinary-HID or native fight acceptance.
            for(uint32_t shield:{1401000u,1406000u,1410000u,1452000u,1454000u,1456000u}) {
                r.player.setStart(point,r.player.yaw(),&r.gameplayCollision());
                const float before=r.player.stamina();
                check(startPlayerParry(&m.actors,r.player,202000,shield,persistent.progression.stats()),"supported source shield admits parry");
                const float cost=(shield==1406000 || shield==1410000)?14.f:15.f;
                check(r.player.actionClipId()==485100 && r.player.stamina()==before-cost,"actual source parry clip and per-shield debit");
                const float paid=r.player.stamina();
                check(!startPlayerParry(&m.actors,r.player,202000,shield,persistent.progression.stats()) && r.player.stamina()==paid,"closed window rejects repeated request without debit");
                check(!startPlayerAttack(&m.actors,&r.player,202000,false,r.player.yaw(),shield,persistent.progression.stats()),"parry startup cannot chain to sword early");
                for(unsigned tick=0;tick<120 && !r.player.canTransition(CharacterController::ActionClip::Attack);++tick)
                    r.player.update({},0,FixedStep::kStep,&r.gameplayCollision());
                check(startPlayerAttack(&m.actors,&r.player,202000,false,r.player.yaw(),shield,persistent.progression.stats()),"source recovery permits ordinary next attack");
                std::printf("HOST_PARRY_SHIELD id=%u clip=485100 debit=%.0f recovery_attack=%u\n",shield,cost,r.player.actionClipId());
            }
            r.player.setStart(point,r.player.yaw(),&r.gameplayCollision());
            const float before=r.player.stamina();
            check(!startPlayerParry(&m.actors,r.player,202000,202000,persistent.progression.stats()) && r.player.stamina()==before,"sword is not a shield parry binding");
            CharacterStats weak=persistent.progression.stats();weak.values[unsigned(Attribute::Strength)]=1;
            check(!startPlayerParry(&m.actors,r.player,202000,1452000,weak) && r.player.stamina()==before,"insufficient shield requirements reject without debit");
            r.shutdown();check(!m.actors.model_count&&!m.actors.original_ai.memoryBytes(),"parry fixture resource release");
            std::puts("HOST_PARRY_BINDINGS PASS six source shields; no native contact claim");return 0;
        }
        if(parry_contact) {
            // Explicit HOST animation/window fixture. Native acceptance uses HID only.
            auto& A=m.actors;const auto& data=A.models[victim.model].data;
            check(!startPlayerRiposte(&A,r.player,202000,1401000,persistent.progression.stats(),m.col_query,r.gameplayCollision()),"ordinary target is not riposte vulnerable");
            check(!startPlayerBackstab(&A,r.player,202000,1401000,persistent.progression.stats(),m.col_query,r.gameplayCollision()),"frontal target is not backstab eligible");
            const bool ineligible=!std::strcmp(scenario,"parry-contact-ineligible");
            const bool late=!std::strcmp(scenario,"parry-contact-late");
            const auto handle=A.world.animation(victim.ch);AnimPlayParams params;params.loop=AnimLoop::Once;
            check(A.anim.play(handle,animationIndex(data,ineligible?0:3000),params),"source target fixture clip exists");
            check(A.anim.seek(handle,.85f),"source target fixture time");
            check(startPlayerParry(&A,r.player,202000,1401000,persistent.progression.stats()),"source shield parry starts");
            if(late)A.attack.previous.time=.4f;
            A.player_time=late?.5f:.1f;
            updatePlayerParry(&A,r.player,r.gameplayCollision());
            applyHits(&A,&r.player,persistent.progression,r.gameplayCollision(),0,&r.combat_log);
            r.combat_log.flush();
            check(victim.health==hp && persistent.progression.souls()==souls,"parry itself does not damage or reward");
            if(ineligible || late) {
                check(!victim.parried_clip,"ineligible or late window cannot parry");
                check(!startPlayerRiposte(&A,r.player,202000,1401000,persistent.progression.stats(),m.col_query,r.gameplayCollision()),"failed parry cannot admit riposte");
            } else {
                check(victim.parried_clip==2100,"a parried character plays 2100 (native received type 5)");
                check(!startPlayerBackstab(&A,r.player,202000,1401000,persistent.progression.stats(),m.col_query,r.gameplayCollision()),"a parried character takes no backstab");
                check(A.anim.seek(handle,1.9f),"after the riposte window of the clip");
                check(!startPlayerRiposte(&A,r.player,202000,1401000,persistent.progression.stats(),m.col_query,r.gameplayCollision()),"the riposte window ends before the clip");
                check(A.anim.seek(handle,.3f),"inside the riposte window");
                check(startPlayerRiposte(&A,r.player,202000,1401000,persistent.progression.stats(),m.col_query,r.gameplayCollision()),"successful source parry admits frontal riposte");
                check(r.player.actionClipId()==233201 && A.critical.active(),"paired source riposte clips active");
                const unsigned before=A.hits;
                for(unsigned tick=0;tick<480 && A.critical.active();++tick) {
                    r.player.update({},r.player.yaw(),FixedStep::kStep,&r.gameplayCollision());
                    updatePlayerBackstab(&A,r.player,FixedStep::kStep,m.col_query,r.gameplayCollision(),tick);
                    applyHits(&A,&r.player,persistent.progression,r.gameplayCollision(),tick,&r.combat_log);
                }
                check(victim.health<hp && A.hits==before+1,"riposte deals exactly one contact");
                check(!A.critical.active() && !victim.critical_reserved,"source receiver recovery releases pair");
                check(persistent.progression.souls()==souls+(victim.dead?persistent.progression.enemySoulReward(entity):0),"critical reward exactly once");
            }
            r.combat_log.flush();r.shutdown();
            std::printf("HOST_SOURCE_PARRY %s PASS; fixture, not native HID acceptance\n",scenario);return 0;
        }
        if(!std::strcmp(scenario,"wall-blocked")) {
            // Synthetic HOST obstacle only: production source placement/animations
            // and support remain real. The wall crosses the receiver alignment path.
            const Vec3 forward(std::sin(yaw),0,std::cos(yaw)),side(std::cos(yaw),0,-std::sin(yaw));
            const Vec3 center=point+forward*.8f;
            const Vec3 corners[]={center-side*2,center+side*2,center+side*2+Vec3(0,3,0),center-side*2+Vec3(0,3,0)};
            float vertices[12];for(unsigned i=0;i<4;++i){vertices[i*3]=corners[i].x;vertices[i*3+1]=corners[i].y;vertices[i*3+2]=corners[i].z;}
            dsf::CollTriangle triangles[]={{{0,1,2},0,0,0},{{0,2,3},0,0,0}};
            uint32_t indices[]={0,1},offsets[]={0,2};dsf::CollisionInfo info{};
            info.grid_origin[0]=info.grid_origin[1]=-100;info.grid_cell=200;info.grid_nx=info.grid_nz=1;
            CollisionData data{};data.info=&info;data.vertices=vertices;data.vertex_count=4;
            data.triangles=triangles;data.triangle_count=2;data.grid_indices=indices;data.grid_index_count=2;data.grid_offsets=offsets;
            CollisionWorld wall;CollisionQuery query;check(wall.init(&data)&&query.init(&wall),"HOST obstacle query initializes");
            check(!startPlayerBackstab(&m.actors,r.player,202000,1401000,persistent.progression.stats(),query,r.gameplayCollision()),"collision blocks source critical alignment");
            check(r.player.stamina()==sp && victim.health==hp && !victim.critical_reserved,"blocked pair neither debits nor reserves");
            query.shutdown();wall.shutdown();r.shutdown();std::puts("HOST_CRITICAL_WALL PASS synthetic obstacle; no native route claim");return 0;
        }
        if(!std::strcmp(scenario,"missing-animation")) {
            // Explicit resource-failure fixture, not runtime encounter evidence.
            m.actors.anim.destroy(m.actors.world.animation(victim.ch));
            check(!startPlayerBackstab(&m.actors,r.player,persistent.progression.weapon(),persistent.progression.shield(),
                persistent.progression.stats(),m.col_query,r.gameplayCollision()),"invalid animation handle rejects pair");
            check(r.player.stamina()==sp && victim.health==hp && !m.actors.critical.active(),"failed admission has no resource debit");
            check(!m.actors.combat.reserved(victim.combat)&&!m.actors.combat.reserved(m.actors.player_combat),"failed admission leaves no reservations");
            r.shutdown();std::puts("CRITICAL_FAILURE_FIXTURE missing-animation PASS no stamina debit, HP change or reservation");return 0;
        }
        const auto flags=persistent.progression.snapshot();
        const std::string path=output;const uint32_t hits_before=m.actors.hits;
        FILE* trace=std::fopen((path+".csv").c_str(),"w");check(trace,"bounded HOST HID trace file");
        std::fputs("frame,steps,dt,raw_down,raw_held,raw_up,player_x,player_y,player_z,player_yaw,player_clip,player_time,HP,SP,victim_HP,pair,pair_time,victim_clip,victim_time,Lua\n",trace);
        std::printf("SOURCE_INITIAL_FIXTURE entity=%u map=%s NPC=%.8f %.8f %.8f yaw=%.8f player=%.8f %.8f %.8f yaw=%.8f HP=%.8f SP=%.8f souls=%u RNG=%u wrong_angle=%u\n",
            entity,map,transform.position.x,transform.position.y,transform.position.z,yaw,point.x,point.y,point.z,r.player.yaw(),hp,sp,souls,flags.loot_rng,unsigned(wrong_angle));
        r.frame_start=svcGetSystemTick();unsigned previous=0;bool admitted=false,damaged=false,normal=false;float seconds=0;
        uint32_t swing=0;unsigned transitions=0;bool interrupted=false;
        for(unsigned frame=0;seconds<12 && r.player.health()>0;++frame) {
            double dt=!std::strcmp(schedule,"60")?1./60:!std::strcmp(schedule,"20")?1./20:1./30;
            if(!std::strcmp(schedule,"mixed"))dt=frame%3==0?1./60:frame%3==1?1./30:1./20;
            if(!std::strcmp(schedule,"100ms") && frame%31==30)dt=.1;
            if(!std::strcmp(schedule,"200ms") && frame%31==30)dt=.2;
            if(!std::strcmp(schedule,"long-gaps") && frame%47==46)dt=.8;
            const unsigned keys=(seconds>=.12f && seconds<.20f) || (victim.dead && seconds>=7.2f && seconds<7.3f)?KEY_R:0;
            runtime_hid_host::held=keys;runtime_hid_host::down=keys&~previous;runtime_hid_host::up=previous&~keys;previous=keys;
            runtime_hid_host::circle={0,0};runtime_hid_host::advance(dt);seconds+=float(dt);
            GameRuntime::Frame f;check(r.pollInput(f),"ordinary runtime HID poll");check(r.updatePlayer(f),"actual runtime player update");
            r.prepareView(f);r.updateCombat(f);r.saveProgression(false);
            r.combat_log.flush();
            const auto& pair=m.actors.critical;
            if(interrupted && !std::strcmp(scenario,"attacker-interrupt-before-contact"))
                check(!pair.active() && !victim.critical_reserved && !m.actors.combat.reserved(victim.combat),
                    "cancelled attacker releases victim on the next fixed step, before contact");
            if(pair.active() && !admitted){admitted=true;swing=pair.swing;++transitions;}
            if(pair.active() && pair.clock.time>=.35f && !std::strcmp(scenario,"unload-active")) {
                std::fclose(trace);r.shutdown();
                check(!m.actors.critical.active()&&!m.actors.model_count&&!m.actors.original_ai.memoryBytes(),"mid-pair unload releases all owners");
                std::puts("CRITICAL_FAILURE_FIXTURE unload-active PASS no stale paired owner or Lua/model resources");return 0;
            }
            if(pair.active() && pair.clock.time>=.35f && !interrupted && !std::strcmp(scenario,"interrupt-before-contact")) {
                // Fault injection via the real animation API; never labelled ordinary runtime acceptance.
                const auto h=m.actors.world.animation(victim.ch);AnimPlayParams play;
                check(m.actors.anim.play(h,animationIndex(m.actors.models[victim.model].data,0),play),"valid interrupt clip");interrupted=true;
            }
            if(pair.active() && pair.clock.time>=.35f && !interrupted && !std::strcmp(scenario,"attacker-interrupt-before-contact")) {
                // Explicit HOST cancellation fixture; not ordinary native gameplay evidence.
                check(r.player.cancelAction(pair.motion->clip),"actual controller cancels paired attacker action");interrupted=true;
            }
            if(pair.active() && pair.clock.hit && pair.clock.time>=1.1f && !interrupted && !std::strcmp(scenario,"attacker-interrupt-after-contact")) {
                check(r.player.cancelAction(pair.motion->clip),"attacker may exit after the accepted critical contact");interrupted=true;
            }
            if(interrupted && !std::strcmp(scenario,"attacker-interrupt-after-contact") && seconds<2.f)
                check(pair.active() && victim.critical_reserved,"post-contact source receiver recovery retains ownership");
            normal|=r.player.actionClipId()==233000;
            damaged|=victim.health<hp;
            const auto handle=m.actors.world.animation(victim.ch);const int clip=m.actors.anim.clip(handle);
            std::fprintf(trace,"%u,%d,%.6f,%u,%u,%u,%.7f,%.7f,%.7f,%.7f,%u,%.7f,%.7f,%.7f,%.7f,%u,%.7f,%u,%.7f,%u\n",
                frame,f.simulation_steps,dt,f.down,f.held,f.up,r.player.position().x,r.player.position().y,r.player.position().z,r.player.yaw(),
                r.player.actionClipId(),r.player.actionClipTime(),r.player.health(),r.player.stamina(),victim.health,unsigned(pair.active()),pair.clock.time,
                clip>=0?m.actors.models[victim.model].data.anims[clip].id:0,m.actors.anim.time(handle),m.actors.original_ai.memoryBytes());
            if(seconds>8 && admitted && !pair.active())break;
            ++r.frame; // GPU submission/profile timing is outside this HOST boundary
        }
        std::fclose(trace);const int ai=enemyAiForActor(&m.actors,target);
        check(ai>=0 && !m.actors.enemy_ai[ai].source_ai.error(),"Original Lua remained available");
        check(!m.actors.combat.reserved(victim.combat),"victim reservation released");
        check(!m.actors.combat.reserved(m.actors.player_combat),"attacker reservation released");
        check(!m.actors.combat.dropped(),"no lost CombatWorld contacts");
        std::printf("CRITICAL_OUTCOME entity=%u admitted=%u ordinary_R1=%u HP_before=%.8f HP_after=%.8f damage=%u swing=%u transitions=%u dead=%u souls_before=%u souls_after=%u Lua_decisions=%u Lua_error=NONE\n",
            entity,unsigned(admitted),unsigned(normal),hp,victim.health,unsigned(damaged),swing,transitions,unsigned(victim.dead),souls,persistent.progression.souls(),m.actors.enemy_ai[ai].source_ai.decisions());
        const bool fault=!std::strcmp(scenario,"interrupt-before-contact") || !std::strcmp(scenario,"attacker-interrupt-before-contact");
        const bool accepted=fault?admitted&&interrupted&&!damaged:wrong_angle?!admitted&&normal:admitted&&damaged&&transitions==1&&
            (std::strcmp(scenario,"attacker-interrupt-after-contact") || interrupted);
        const uint32_t final_souls=persistent.progression.souls();const auto final=persistent.progression.snapshot();
        if(admitted && !fault) {
            check(m.actors.hits==hits_before+1,"one source critical contact, including repeated R1 after death");
            check(final_souls==souls+(victim.dead?persistent.progression.enemySoulReward(entity):0),"source reward exactly once");
        }
        r.shutdown();check(!m.scene.isOpen()&&!m.actors.model_count&&!m.actors.original_ai.memoryBytes(),"actual scene and Lua cleanup");
        AsylumSaveData reloaded;check(AsylumSaveCodec::loadFile((path+".sav").c_str(),&reloaded),"actual joined save-worker bytes load");
        ProgressionState restored;check(restored.restore(reloaded.progression),"production save restore");
        check(restored.souls()==final_souls && restored.snapshot().loot_rng==final.loot_rng,"saved reward and RNG retained");
        check(reloaded.checkpoint_entity==saved.checkpoint_entity,"source checkpoint preserved");
        std::printf("CRITICAL_SAVE_RELOAD source_checkpoint=%u souls=%u RNG=%u writer=JOINED codec=PRODUCTION\n",reloaded.checkpoint_entity,restored.souls(),restored.snapshot().loot_rng);
        return accepted?0:1;
    }
};
}
#include <vector>
#include "parish_critical_fixture.inc"
int main(int argc,char** argv) {
    if(argc==4) {
        if(!std::strcmp(argv[1],"parish-boar"))return parishReceiving(argv[2],argv[3],1010310,false);
        if(!std::strcmp(argv[1],"parish-boar-r1"))return parishReceiving(argv[2],argv[3],1010310,true);
        if(!std::strcmp(argv[1],"parish-knight-r1"))return parishReceiving(argv[2],argv[3],1010351,true);
        // Task 10b, 30 FPS (owner rule): the legacy single-hit R1 and backstab (singleHitPathUnchanged,
        // compared against the base build), then the two-hit cases (multiHitSwingAppliesEachHitOnce,
        // twoHitBackstabAppliesBothHits).
        if(!std::strcmp(argv[1],"parish-knight-r1-30"))return parishReceiving(argv[2],argv[3],1010351,true,1.f/30);
        if(!std::strcmp(argv[1],"parish-boar-30"))return parishReceiving(argv[2],argv[3],1010310,false,1.f/30);
        if(!std::strcmp(argv[1],"parish-knight-two-hit-30"))
            return parishReceiving(argv[2],argv[3],1010351,true,1.f/30,ParishCase::TwoHitR1);
        if(!std::strcmp(argv[1],"parish-boar-two-hit-30"))
            return parishReceiving(argv[2],argv[3],1010310,false,1.f/30,ParishCase::TwoHitBackstab);
        if(!std::strcmp(argv[1],"parish-boar-loading-30"))
            return parishReceiving(argv[2],argv[3],1010310,false,1.f/30,ParishCase::LoadingRefused);
    }
    if(argc!=8)return 2;
    setvbuf(stdout,nullptr,_IOLBF,0);
    return ds::runtime::RuntimeInputHarness::run(argv[1],argv[2],argv[3],uint32_t(std::strtoul(argv[4],nullptr,10)),argv[5],argv[6],argv[7]);
}
