// Real map registration, actor loop and outgoing TAE contacts. GPU/DSP are the
// existing HOST platform boundary; fixture changes below are not native inputs.
#include "runtime/game_runtime.h"
#include "gameplay/progression/neutral_npc_state.h"
#include <memory>
#include <cstdlib>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
struct OwnerAudioBackend : AudioBackend {
    bool reject=false,uploaded=false;uint32_t sample=~0u,starts=0;float left=0,right=0;
    uint32_t voiceCount()const override{return 16;}
    bool upload(const SoundBankData&)override{return uploaded=true;}
    void release()override{uploaded=false;}
    bool start(uint32_t,uint32_t s,float l,float r)override{if(reject)return false;sample=s;left=l;right=r;++starts;return true;}
    void setGains(uint32_t,float,float)override{}
    void stop(uint32_t)override{}
    bool playing(uint32_t)const override{return false;}
};
class RuntimeInputHarness {
    static void check(bool ok,const char* reason) {
        if(!ok){std::fprintf(stderr,"OWNER_PLAYTEST FAIL: %s\n",reason);std::exit(1);}
    }
public:
    static int run(const char* assets,const char* mode) {
        ds::app::GameApp app;PersistentSession persistent;
        auto owner=std::make_unique<GameRuntime>(app,persistent);auto& r=*owner;auto& m=r.map_;auto& c=app.config();
        check(std::strlen(assets)<sizeof(c.data_root),"asset path fits config");
        std::snprintf(c.data_root,sizeof(c.data_root),"%s",assets);std::strcpy(c.map,"m10_02_00_00");
        c.async=c.sound=c.ui=c.title_screen=c.anim_lod=false;c.game=true;c.original_ai=true;
        persistent.progression.newGame(7);check(persistent.progression.enterMap(world_maps::Firelink),"enter source map");
        check(persistent.progression.initializeKnightEquipment(),"source player equipment");
        m.lifecycle_.begin();std::strcpy(m.map_id_,c.map);check(r.loadScene(),"matching source map");
        check(m.player_collision_layers.bind(&m.coll,world_maps::Firelink),"source player filters");
        r.initializeActors();auto& a=m.actors;int index=-1;
        check(r.initializePlayer(),"production player registration");
        if(!std::strcmp(mode,"--audio")) {
            char path[256];std::snprintf(path,sizeof(path),"%s/maps/m10_02_00_00/sounds.dsb",assets);
            SoundBankData bank;check(loadSoundBank(path,&bank)==LoadError::None,"actual sound bank");
            OwnerAudioBackend backend;AudioSystem audio;check(audio.init(&backend,&bank),"recording DSP boundary upload");
            const auto initial=r.player.position();
            check(startPlayerBackstep(&a,r.player,persistent.progression.weapon(),persistent.progression.shield(),persistent.progression.stats()),"production backstep admission");
            const auto clip=r.player.actionClipId();unsigned cues=0;
            for(unsigned tick=0;tick<100;++tick) {
                r.player.update({},0,1.f/60,&r.gameplayCollision());r.player_animation.update(r.player,1.f/60);
                updatePlayerPose(&a,r.player_animation.request(),r.player_animation.layer());
                queuePlayerSounds(&a,r.player.position());const int count=a.sound_count;
                queuePlayerSounds(&a,r.player.position());check(count==a.sound_count,"same interval never repeats cue");
                audio.setListener(r.player.position()+Vec3(0,1.6f,3),0);
                for(int k=0;k<count;++k)if(a.sounds[k].type==1&&a.sounds[k].id==8000) {
                    ++cues;check(audio.play(1,8000,dsf::kSoundAnyMaterial,a.sounds[k].pos),"actual cue enters backend");
                    std::printf("BACKSTEP clip=%u tick=%u pose_time=%.6f sample=%u name=%s gains=%.7f/%.7f\n",clip,tick,a.player_time,backend.sample,bank.samples[backend.sample].name,backend.left,backend.right);
                }
                a.sound_count=0;audio.update();
            }
            check(cues==1,"full production backstep emits exactly one 8000");
            // Source clip intervals, interruption/reset and next weight variant.
            const auto& cd=a.models[a.player_model].data;
            for(uint32_t id:{680u,690u,695u,696u}) {
                const int ci=animationIndex(cd,id);check(ci>=0,"weight-class source clip present");
                float cue_time=-1;const auto& anim=cd.anims[ci];
                for(unsigned k=0;k<anim.event_count;++k) {
                    const auto& e=cd.events[anim.first_event+k];TaeSoundCue cue;
                    if(decodeTaeSound(e.type,e.params,e.param_size,&cue)&&cue.type==1&&cue.id==8000)cue_time=e.start;
                }
                check(cue_time>0,"variant source movement TAE");
                std::printf("BACKSTEP_VARIANT clip=%u cue_time=%.6f\n",id,cue_time);
                a.player_prev_anim=-1;a.player_prev_time=0;a.sound_count=0;
                updatePlayerPose(&a,{id,cue_time*.5f,false},{});queuePlayerSounds(&a,initial);a.sound_count=0;
                updatePlayerPose(&a,{0,0,false},{});queuePlayerSounds(&a,initial);
                for(int k=0;k<a.sound_count;++k)check(a.sounds[k].id!=8000,"interrupted tail not emitted");
                a.sound_count=0;updatePlayerPose(&a,{id,0,false},{});queuePlayerSounds(&a,initial);a.sound_count=0;
                updatePlayerPose(&a,{id,cue_time+.01f,false},{});queuePlayerSounds(&a,initial);
                unsigned n=0;for(int k=0;k<a.sound_count;++k)n+=a.sounds[k].type==1&&a.sounds[k].id==8000;
                check(n==1,"variant/reset crosses original movement cue");a.sound_count=0;
            }
            backend.reject=true;check(!audio.play(1,8000,dsf::kSoundAnyMaterial,initial)&&audio.lastPlay().result==AudioAdmission::BackendFailed,"backend failure propagated");
            check(!audio.play(1,8000,dsf::kSoundAnyMaterial,initial+Vec3(100,0,0))&&audio.lastPlay().result==AudioAdmission::Culled,"spatial cull propagated");
            check(!audio.play(1,999999,dsf::kSoundAnyMaterial,initial)&&audio.lastPlay().result==AudioAdmission::Missing,"missing event propagated");
            audio.shutdown();check(!backend.uploaded,"sound bank released before free");freeSoundBank(&bank);r.shutdown();
            std::puts("OWNER_AUDIO TAE interval -> original bank -> gains -> backend PASS; physical audibility NOT_VERIFIED");return 0;
        }
        if(!std::strcmp(mode,"--rat")) {
            int rat=-1;for(int i=0;i<a.actor_count;++i)if(a.actors[i].progression_key==1376228227)rat=i;
            check(rat>=0,"source rat instance");const int ri=enemyAiForActor(&a,rat);check(ri>=0,"actual rat provider");
            auto& actor=a.actors[rat];auto& ai=a.enemy_ai[ri];const auto home=actor.home;
            const Vec3 forward(std::sin(actor.home_yaw),0,std::cos(actor.home_yaw));
            const Vec3 anchors[]={{-17.3869f,-33.7849f,-11.8429f},home+forward*2,home-forward*3,home+forward};
            for(unsigned probe=0;probe<4;++probe) {
                respawnActors(&a,&persistent.progression);r.player.setStart(anchors[probe],0,&r.gameplayCollision());
                const auto& s=ai.controller.settings();
                std::printf("RAT probe=%u home=(%.6f %.6f %.6f) yaw=%.6f player=(%.6f %.6f %.6f) range=%.5f fov=%.5f vertical=%.5f flags=%u/%u/%u/%u\n",probe,home.x,home.y,home.z,actor.home_yaw,r.player.position().x,r.player.position().y,r.player.position().z,s.detection_range,s.field_of_view_degrees,s.vertical_range,unsigned(actor.visit_enabled),unsigned(actor.interaction_only),unsigned(actor.event_controlled),unsigned(actor.dead));
                VisParams v;v.eye=r.player.position()+Vec3(0,1.7f,0);v.draw_distance=80;
                for(unsigned tick=0;tick<180;++tick) {
                    updateHollowAi(&a,r.player,1.f/60,tick,m.navmesh,m.nav_query,m.col_query,r.gameplayCollision(),false);
                    updateNpcAttacks(&a,r.player,1.f/60,r.gameplayCollision());updateActors(&a,1.f/60,v,c);
                }
                std::printf("RAT_RESULT probe=%u decisions=%u los=%u visible=%u state=%s error=%s\n",probe,ai.source_ai.decisions(),unsigned(ai.los_cached),unsigned(ai.output.target_visible),hollowAiStateName(ai.output.state),ai.source_ai.error()?ai.source_ai.error():"none");
                check(ai.source_ai.error()==nullptr,"actual rat Lua has no error");
                if(probe<3)check(ai.source_ai.decisions()==0,"source eye admission rejects rear/occluded anchors");
                else check(ai.source_ai.decisions()>0,"actual rat provider executes at visible front anchor");
                SurfaceHit block;const Vec3 from=home+Vec3(0,1.2f,0),to=r.player.position()+Vec3(0,1.2f,0),ray=to-from;
                if(r.gameplayCollision().raycast(from,normalize(ray),length(ray),&block))std::printf("RAT_LOS part=%s point=(%.5f %.5f %.5f) distance=%.6f normal=(%.5f %.5f %.5f)\n",m.coll.parts[block.part].name,block.point.x,block.point.y,block.point.z,block.distance,block.normal.x,block.normal.y,block.normal.z);
            }
            r.shutdown();return 0;
        }
        for(int i=0;i<a.actor_count;++i)if(a.actors[i].progression_key==neutral_source::kEntity)index=i;
        check(index>=0,"Crestfallen registered");auto& npc=a.actors[index];
        check(npc.interaction_only&&npc.friendly&&npc.aliveForGameplay(),"actual neutral initialization");
        const auto h=a.world.animation(npc.ch);const auto& data=a.models[npc.model].data;
        const int idle=animationIndex(data,7810);check(idle>=0&&a.anim.clip(h)==idle,"source seated idle");
        VisParams view;view.eye=actorFeet(&a,index)+Vec3(0,1,2);view.draw_distance=80;
        uint32_t contacts=0;HitEvent hits[32];
        for(unsigned tick=0;tick<600;++tick) {
            updateActors(&a,1.f/30,view,c);updateNpcSwings(&a);
            while(auto n=a.combat.takeHits(hits,32))for(uint32_t k=0;k<n;++k)contacts+=hits[k].attacker==npc.combat;
        }
        std::printf("NEUTRAL_LOOP clip=%u idle=%u outgoing=%u\n",data.anims[a.anim.clip(h)].id,data.anims[idle].id,contacts);
        check(a.anim.clip(h)==idle&&contacts==0,"ordinary actor loop cannot choose demo/attack clips");
        check(m.firelink_events.interact(0,persistent.progression),"neutral talk admission");
        for(unsigned tick=0;tick<300;++tick)updateActors(&a,1.f/30,view,c);
        m.firelink_events.cancel();respawnActors(&a,&persistent.progression);r.map_module_.get().actorsReset(r);
        check(a.anim.clip(h)==idle && npc.interaction_only,"talk/rest retain source neutral pose");
        auto snapshot=persistent.progression.snapshot();check(persistent.progression.restore(snapshot),"neutral restore");
        r.map_module_.get().actorsLoaded(r);check(a.anim.clip(h)==idle&&npc.interaction_only,"source restore owner");
        const int ai_index=enemyAiForActor(&a,index);check(ai_index>=0,"source provider registered");
        auto& ai=a.enemy_ai[ai_index];const auto windows=ai.awake->tae_attack_driver.stats().windows_opened;
        // Adversarial HOST fixture: even an accidentally selected attack clip
        // must not bypass the neutral owner's outgoing gate.
        const int attack=animationIndex(data,233000);check(attack>=0,"actual source attack");
        AnimPlayParams params;params.loop=AnimLoop::Once;a.anim.play(h,attack,params);
        for(unsigned tick=0;tick<120;++tick){updateActors(&a,1.f/60,view,c);updateNpcSwings(&a);}
        check(ai.awake->tae_attack_driver.stats().windows_opened==windows,"neutral cannot open source TAE windows");
        r.map_module_.get().actorsLoaded(r);
        const auto feet=actorFeet(&a,index);const Vec3 forward(std::sin(npc.home_yaw),0,std::cos(npc.home_yaw));
        r.player.setStart(feet+forward*1.f,npc.home_yaw+3.14159265f,&r.gameplayCollision());
        a.combat.setPosition(a.player_combat,r.player.position());
        const float hp=npc.health;
        // Real admitted player action and CombatWorld contact, with a bounded
        // HOST blade path to isolate incoming hurtbox / provocation semantics.
        for(unsigned hit=0;hit<8 && npc.interaction_only;++hit) {
            check(startPlayerAttack(&a,&r.player,201000,false,r.player.yaw(),1450000,persistent.progression.stats()),"legal player attack");
            const Vec3 lo=feet+Vec3(0,.5f,0),hi=feet+Vec3(0,1.3f,0);
            check(a.combat.sweep(a.attack.swing,lo,hi,lo,hi,.1f)==1,"neutral hurtbox accepts real contact");
            applyHits(&a,&r.player,persistent.progression,r.gameplayCollision(),hit,&r.combat_log);
            for(unsigned tick=0;tick<180;++tick){r.player.update({},0,1.f/60,&r.gameplayCollision());updateActors(&a,1.f/60,view,c);}
            a.combat.endSwing(a.attack.swing);a.attack=PlayerAttack();
            for(unsigned tick=0;tick<30;++tick){RuntimeFrame f{};f.dt=1.f/30;f.frame_ms=1000.f/30;f.simulation_steps=2;r.frame=1000+hit*30+tick;r.map_module_.get().interaction(r,f);} // the event script of the map turns him since 282b2e3
        }
        check(npc.health<hp && !npc.interaction_only && NeutralNpcState::hostile(persistent.progression),"real incoming damage reaches source hostility threshold");
        r.player.setStart(feet+forward*1.f,npc.home_yaw+3.14159265f,&r.gameplayCollision());
        a.combat.setPosition(a.player_combat,r.player.position());
        const float player_hp=r.player.health();uint32_t hostile_contacts=0;
        for(unsigned tick=0;tick<900 && hostile_contacts==0;++tick) {
            updateHollowAi(&a,r.player,1.f/60,tick,m.navmesh,m.nav_query,m.col_query,r.gameplayCollision(),false);
            updateNpcAttacks(&a,r.player,1.f/60,r.gameplayCollision());
            updateActors(&a,1.f/60,view,c);
            updateNpcAttackMotion(&a,r.player,m.navmesh,m.col_query,1.f/60);updateNpcSwings(&a);
            const auto before=a.hits_taken;
            applyHits(&a,&r.player,persistent.progression,r.gameplayCollision(),tick,&r.combat_log);
            hostile_contacts+=a.hits_taken-before;
        }
        std::printf("HOSTILE decisions=%u windows=%u contacts=%u HP=%.5f->%.5f\n",ai.source_ai.decisions(),ai.awake->tae_attack_driver.stats().windows_opened,hostile_contacts,player_hp,r.player.health());
        check(ai.source_ai.decisions()>0 && hostile_contacts==1 && r.player.health()<player_hp,"source hostile TAE produces one applied contact");
        npc.critical_reserved=true;updateNpcSwings(&a);check(npc.swing<0,"critical reservation ends outgoing swing");npc.critical_reserved=false;
        npc.react=.2f;updateNpcSwings(&a);check(npc.swing<0,"reaction ends outgoing swing");
        for(unsigned tick=0;tick<60;++tick)updateActors(&a,1.f/60,view,c);
        check(npc.react<=0,"reaction completes through ordinary actor loop");
        r.shutdown();check(!a.model_count&&!a.original_ai.memoryBytes(),"map owner cleanup");
        std::puts("OWNER_PLAYTEST neutral registration/production loop/cleanup PASS");return 0;
    }
};
}
int main(int argc,char** argv){if(argc!=2&&argc!=3)return 2;return ds::runtime::RuntimeInputHarness::run(argv[1],argc==3?argv[2]:"");}
