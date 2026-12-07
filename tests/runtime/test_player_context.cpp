// Actual runtime HID/controller/AI/animation/TAE/CombatWorld source integration.
// Initial source-supported near-NPC fixture only; no actor/HP/flag writes in the run.
#include "runtime/game_runtime.h"
#include "gameplay/combat/context_source_tables.h"
#include <memory>
#include <string>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class RuntimeInputHarness {
    static void check(bool ok,const char* why){if(!ok){std::fprintf(stderr,"CRITICAL REQUIRE FAILED: %s\n",why);std::abort();}}
public:
    static int run(const char* assets,const char* map,const char* source_save,uint32_t entity,const char* schedule,const char* output,const char* scenario) {
        const bool wrong_angle=!std::strcmp(scenario,"parry-wrong-facing");
        const bool running_open=!std::strcmp(scenario,"running-open"),rolling_open=!std::strcmp(scenario,"rolling-open");
        const bool backstep_lock_open=!std::strcmp(scenario,"backstep-lock-open");
        const int moveset_mode=std::strncmp(scenario,"moveset-",8)?0:std::atoi(scenario+8);
        check(!moveset_mode || BurgInputTest::movesetFixture(moveset_mode),"explicit moveset mode registry");
        ds::app::GameApp app;PersistentSession persistent;auto runtime=std::make_unique<GameRuntime>(app,persistent);
        auto& r=*runtime;auto& m=r.map_;auto& c=app.config();
#ifdef DS_GAMEAPP_STARTUP_HOST
        check(app.initialize(),"actual moveset GameApp/config startup");
        check(c.dev_burg_input==moveset_mode && c.has_start && c.original_ai,"embedded moveset mode/fixture/OriginalLua survives guard");
        check(!std::strcmp(c.data_root,assets) && !std::strcmp(c.map,map) && !c.sound && !c.async && !c.ui && !c.title_screen,"effective config uses exact source assets and explicit HOST service boundary");
#endif
        check(std::strlen(assets)<sizeof(c.data_root),"HOST asset alias fits the unchanged AppConfig capacity");
#ifndef DS_GAMEAPP_STARTUP_HOST
        std::snprintf(c.data_root,sizeof(c.data_root),"%s",assets);std::snprintf(c.map,sizeof(c.map),"%s",map);
        c.dev_crow_input=c.dev_firelink_input=0;
        c.dev_burg_input=moveset_mode?moveset_mode:running_open?49:rolling_open?48:backstep_lock_open?50:!std::strcmp(scenario,"backstep-lock")?50:!std::strcmp(scenario,"backstep")?47:!std::strcmp(scenario,"rolling")?48:
            !std::strcmp(scenario,"running")?49:!std::strcmp(scenario,"parry-miss")?46:45;c.async=c.sound=c.ui=c.title_screen=false;
        c.combat_log=c.combat_pressure=true;
#endif
        AsylumSaveData saved;check(AsylumSaveCodec::loadFile(source_save,&saved),"source-valid initial save codec");
#ifdef DS_GAMEAPP_STARTUP_HOST
        check(persistent.prepare(app) && persistent.progression_save_loaded,"production fixture save admission and codec");
        check(persistent.save_data.checkpoint_entity==saved.checkpoint_entity && persistent.progression.souls()==saved.progression.souls,"source checkpoint/souls retained by actual session preparation");
#else
        persistent.save_data=saved;check(persistent.progression.restore(saved.progression),"source progression restoration");
        persistent.progression_save_loaded=true;persistent.checkpoint_ready_=saved.checkpoint_valid;
        std::snprintf(persistent.progression_save_path,sizeof(persistent.progression_save_path),"%s.sav",output);
        persistent.progression_save_enabled=true;
#endif
        m.lifecycle_.begin();std::strcpy(m.map_id_,c.map);check(r.loadScene(),"real source map/collision/navigation");
        check(m.player_collision_layers.bind(&m.coll,world_maps::id(c.map)),"source collision filter before initial fixture probe");
        r.initializeActors();
        if(!std::strcmp(scenario,"map-memory-only")) {
            check(m.actors.player_model>=0 && m.actors.models[m.actors.player_model].data.clip_keys,"actual segmented player context owner");
            check(r.initializePlayer(),"source player resource initialization");
            r.shutdown();check(!m.actors.model_count&&!m.actors.original_ai.memoryBytes()&&!m.coll.data&&!m.scene.isOpen(),"complete actor/map resource release");
            std::puts("HOST_MAP_MEMORY source resources released; no native GPU/performance claim");return 0;
        }
        int target=-1;
        for(int i=0;i<m.actors.actor_count;++i)if(m.actors.actors[i].progression_key==entity)target=i;
        check(target>=0,"source actor identity");auto& victim=m.actors.actors[target];
        check(victim.aliveForGameplay()&&!victim.interaction_only,"hostile source actor actually present");
        CharTransform transform;check(m.actors.world.getTransform(victim.ch,&transform),"source actor placement");
        const float yaw=2*std::atan2(transform.rotation[1],transform.rotation[3]);
        Vec3 point;bool support=false;GroundHit floor;
        // Read-only placement search BEFORE runtime input. No NPC is moved.
        const float fixture_distance=moveset_mode==55?3.2f:moveset_mode>=61&&moveset_mode<=65?2.7f:running_open||rolling_open||backstep_lock_open||moveset_mode==58?3.f:1.f;
        for(float distance:{fixture_distance,fixture_distance+.5f,fixture_distance-.2f,1.2f}) {
            const Vec3 candidate=transform.position+Vec3(std::sin(yaw),0,std::cos(yaw))*distance;
            CollisionFilter f;f.accept=PlayerCollisionLayers::accept;f.user=&m.player_collision_layers;
            if(m.col_query.groundQuery(candidate,.4f,.8f,.32f,f,&floor) && floor.normal.y>=.65f) {
                point=candidate;point.y=floor.height;support=true;break;
            }
        }
        check(support,"source floor behind NPC");
#ifndef DS_GAMEAPP_STARTUP_HOST
        r.entry_request_.has_position=true;r.entry_request_.position=point;r.entry_request_.yaw=yaw+((wrong_angle||moveset_mode==58||moveset_mode==62)?3.14159265f:0);
#endif
        check(r.initializePlayer(),"ordinary player fixture initialization");
        if(!std::strcmp(scenario,"semantics-boundaries")){
            const auto& data=m.actors.models[m.actors.player_model].data;unsigned samples=0;
            for(uint32_t source_clip:{700u,710u,720u,730u,680u,690u,695u,696u,697u,2000u,140u,141u,142u}){
                CharacterController::ActionClip motion;const int index=animationIndex(data,source_clip);
                check(index>=0 && actionClip(data,source_clip,&motion) && sourceActionWindows(data,unsigned(index),&motion,equippedActionInputs(202000,1452000,persistent.progression.stats()),true),"real source interval binding");
                float end=-1;for(unsigned i=0;i<motion.window_count;++i)if(motion.windows[i].gate&CharacterController::ActionClip::Invulnerable)end=motion.windows[i].end;
                const float times[]={0.f,end>0?end*.5f:.01f,end>0?end-.00001f:.02f,end>0?end+.00001f:.03f};
                for(float requested:times){
                    CharacterController subject;subject.setStart(r.player.position(),r.player.yaw(),&r.gameplayCollision());
                    check(subject.startAction(motion,subject.position(),subject.yaw()),"HOST source-action fixture admission");
                    while(subject.stateTime()+.0000001f<requested){
                        const float left=requested-subject.stateTime();subject.update({},0,std::fmin(1.f/60,left),&r.gameplayCollision());
                    }
                    bool expected=false;for(unsigned k=0;k<motion.window_count;++k){const auto& q=motion.windows[k];if(q.gate&CharacterController::ActionClip::Invulnerable)expected|=(q.start_exclusive?subject.stateTime()>q.start:subject.stateTime()>=q.start)&&subject.stateTime()<q.end;}
                    const float before=subject.health();HitInfo hit;hit.damage=1;hit.unblockable=true;
                    const float at=subject.stateTime();const bool actual=subject.invulnerable();const auto result=subject.hit(hit);
                    check(actual==expected && (result==HitResult::Ignored)==expected && (subject.health()==before)==expected,"source hurt rejection immediately inside/outside actual half-open TAE interval");
                    std::printf("HOST_SOURCE_IFRAME clip=%u schedule=%s requested=%.8f actual=%.8f end=%.8f expected=%u actual_iframe=%u HP=%.6f/%.6f result=%u source_action_fixture=1\n",source_clip,schedule,requested,at,end,unsigned(expected),unsigned(actual),before,subject.health(),unsigned(result));++samples;
                }
            }
            std::printf("HOST_SOURCE_IFRAME_RESULT samples=%u source_bound=1 direct_unit_actions=1 native_acceptance=0\n",samples);
            r.shutdown();check(!m.actors.model_count&&!m.actors.original_ai.memoryBytes(),"source semantic fixture cleanup");return 0;
        }
#ifdef DS_GAMEAPP_STARTUP_HOST
        check(std::fabs(r.player.position().x-c.start[0])<.02f && std::fabs(r.player.position().z-c.start[2])<.02f,"actual config initial fixture beats saved checkpoint once, before runtime input");
        std::printf("MOVESET_ACTUAL_GAMEAPP mode=%d config_position=(%.6f %.6f %.6f) actual=(%.6f %.6f %.6f) checkpoint=%u\n",moveset_mode,c.start[0],c.start[1],c.start[2],r.player.position().x,r.player.position().y,r.player.position().z,r.active_respawn_entity);
#endif
        const float hp=victim.health,initial_sp=r.player.stamina();
        const std::string path=output;FILE* trace=std::fopen((path+".csv").c_str(),"w");check(trace,"trace open");
        std::fputs("frame,steps,dt,down,held,up,player_x,player_y,player_z,yaw,clip,time,HP,SP,victim_HP,parried,pair,pair_time,victim_clip,victim_time,Lua\n",trace);
        bool parry=false,parried=false,riposte=false,damaged=false,backstep=false,follow=false,fault=false;float elapsed=0;
        uint32_t decisions=0;unsigned previous_clip=0;
        r.frame_start=svcGetSystemTick();
        for(unsigned frame=0;elapsed<(moveset_mode?92.f:16.f) && r.player.health()>0;++frame) {
            double dt=!std::strcmp(schedule,"60")?1./60:!std::strcmp(schedule,"20")?1./20:1./30;
            if(!std::strcmp(schedule,"mixed"))dt=frame%3==0?1./60:frame%3==1?1./30:1./20;
            if(!std::strcmp(schedule,"100ms") && frame%31==30)dt=.1;
            if(!std::strcmp(schedule,"200ms") && frame%31==30)dt=.2;
            if(!std::strcmp(schedule,"long-gaps") && frame%47==46)dt=.8;
            runtime_hid_host::held=runtime_hid_host::down=runtime_hid_host::up=0;runtime_hid_host::circle={0,0};
            runtime_hid_host::advance(dt);elapsed+=float(dt);
            GameRuntime::Frame f;if(!r.pollInput(f)){check(moveset_mode && (r.development_.moveset_input.complete()||r.development_.moveset_input.failed()),"runtime HID exit only after bounded moveset result");break;}check(r.updatePlayer(f),"runtime controller");
            r.prepareView(f);r.updateCombat(f);r.saveProgression(false);r.combat_log.flush();
            const auto id=r.player.actionClipId();const auto& pair=m.actors.critical;
            if(pair.active() && pair.clock.time>=.35f && !fault &&
               (!std::strcmp(scenario,"riposte-interrupt") || !std::strcmp(scenario,"riposte-unload"))) {
                // Explicit HOST fault injection, never native encounter evidence.
                fault=true;
                if(!std::strcmp(scenario,"riposte-unload")) {
                    std::fclose(trace);r.shutdown();
                    check(!m.actors.critical.active()&&!m.actors.model_count&&!m.actors.original_ai.memoryBytes(),"mid-riposte unload releases all owners");
                    std::puts("CONTEXT_FAULT_HOST riposte-unload PASS source parry/HID before injected unload");return 0;
                }
                const auto handle=m.actors.world.animation(victim.ch);AnimPlayParams p;
                check(m.actors.anim.play(handle,animationIndex(m.actors.models[victim.model].data,0),p),"HOST receiving-animation interruption");
            }

            parry|=id==485100;parried|=victim.parried_clip!=0;riposte|=pair.active()&&pair.riposte;damaged|=victim.health<hp;
            for(uint32_t step:context_source::kBacksteps)backstep|=id==step;
            follow|=id==(c.dev_burg_input==48?233900:233500);
            const auto handle=m.actors.world.animation(victim.ch);const int clip=m.actors.anim.clip(handle);
            if(previous_clip!=id){std::printf("CONTEXT_TRANSITION frame=%u id=%u HP=%.6f SP=%.6f victim_HP=%.6f parried=%u pair=%u\n",frame,id,r.player.health(),r.player.stamina(),victim.health,unsigned(victim.parried_clip!=0),unsigned(pair.active()));previous_clip=id;}
            const int ai=enemyAiForActor(&m.actors,target);if(ai>=0)decisions=m.actors.enemy_ai[ai].source_ai.decisions();
            std::fprintf(trace,"%u,%d,%.6f,%u,%u,%u,%.6f,%.6f,%.6f,%.6f,%u,%.6f,%.6f,%.6f,%.6f,%u,%u,%.6f,%u,%.6f,%zu\n",frame,f.simulation_steps,dt,f.down,f.held,f.up,
                r.player.position().x,r.player.position().y,r.player.position().z,r.player.yaw(),id,r.player.actionClipTime(),r.player.health(),r.player.stamina(),victim.health,
                unsigned(victim.parried_clip!=0),unsigned(pair.active()),pair.clock.time,clip>=0?m.actors.models[victim.model].data.anims[clip].id:0,m.actors.anim.time(handle),m.actors.original_ai.memoryBytes());
            ++r.frame;
        }
        std::fclose(trace);
        std::printf("CONTEXT_RESULT scenario=%s schedule=%s parry=%u parried=%u riposte=%u damage=%u backstep=%u follow=%u HP=%.6f victim_HP=%.6f SP=%.6f/%.6f decisions=%u\n",scenario,schedule,parry,parried,riposte,damaged,backstep,follow,r.player.health(),victim.health,initial_sp,r.player.stamina(),decisions);
        const bool ok=moveset_mode?r.development_.moveset_input.complete():!std::strcmp(scenario,"riposte-interrupt")?(fault&&riposte&&!damaged&&!m.actors.critical.active()):c.dev_burg_input==45?(wrong_angle?parry&&!riposte:parry&&parried&&riposte&&damaged):
            c.dev_burg_input==46?parry&&!riposte:(c.dev_burg_input==47 || c.dev_burg_input==50)?backstep&&follow&&(c.dev_burg_input!=50 || r.lock.locked()):follow;
        if(moveset_mode)std::printf("MOVESET_HOST_RESULT mode=%d complete=%u failed=%u phase=%u reason=%s victim_HP=%.6f player_HP=%.6f SP=%.6f blocked=%u hand=%u\n",moveset_mode,unsigned(r.development_.moveset_input.complete()),unsigned(r.development_.moveset_input.failed()),r.development_.moveset_input.phase(),r.development_.moveset_input.reason(),victim.health,r.player.health(),r.player.stamina(),r.player.blockedHitSerial(),unsigned(persistent.player_.hands().mode()));
        r.shutdown();check(!m.actors.critical.active()&&!m.actors.model_count&&!m.actors.original_ai.memoryBytes(),"shutdown owner cleanup");
        check(ok,"source action acceptance");return 0;
    }
};
}
int main(int argc,char** argv){
    if(argc!=8)return 2;
    const unsigned repeats=!std::strcmp(argv[7],"map-memory-only")?5:1;
    for(unsigned i=0;i<repeats;++i) {
        const std::string out=std::string(argv[6])+"-"+std::to_string(i);
        const int result=ds::runtime::RuntimeInputHarness::run(argv[1],argv[2],argv[3],uint32_t(std::strtoul(argv[4],nullptr,10)),argv[5],out.c_str(),argv[7]);
        if(result)return result;
    }
    return 0;
}
