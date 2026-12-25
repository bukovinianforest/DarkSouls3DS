// Private-data HOST fixture. Admit only the actors involved in this event so that
// this checks the map event independently of the shared map residency policy.
#include "runtime/game_runtime.h"
#include "gameplay/progression/parish_gate.h"
#include "gameplay/progression/parish_passage_ambush.h"
#include "gameplay/progression/burg_fire_tables.h"
#include "gameplay/combat/player_bombs.h"
#include <cassert>
#include <memory>
#include <vector>
using namespace ds;
using namespace ds::gameplay;
namespace pg=ds::gameplay::parish_gate;
namespace ds::runtime {
class RuntimeInputHarness {
    static int load(Actors& a,const std::string& path,const char* name) {
        const int i=a.model_count++;
        Model& model=a.models[i];
        std::snprintf(model.name,sizeof(model.name),"%s",name);
        assert(loadCharacter((path+"/"+name+"/"+name+".dsa").c_str(),&model.data)==LoadError::None);
        model.world_model=a.world.addModel(&model.data,name);assert(model.world_model>=0);
        return i;
    }
    static CharHandle instance(Actors& a,int model,const char* part,Actor* actor=nullptr) {
        auto& m=a.models[model];
        for(unsigned i=0;i<m.data.instance_count;++i) {
            const auto& source=m.data.instances[i];if(std::strcmp(part,source.name))continue;
            CharTransform t;t.position=vec3(source.pos);quatFromYaw(source.yaw,t.rotation);
            const auto h=a.world.create(m.world_model,t);assert(h);a.world.setName(h,part);
            if(actor) {
                actor->ch=h;actor->home=t.position;actor->home_yaw=source.yaw;
                actor->entity_id=source.entity_id;actor->instance=int(i);actor->model=model;
                actor->health=actor->max_health=85;actor->combat=a.combat.add({.4f,1.5f,1},t.position);
                actor->visit_enabled=true;
            }
            return h;
        }
        assert(false);return {};
    }
    static void move(Actors& a,int i,Vec3 pos) {
        auto& who=a.actors[i];CharTransform t;assert(a.world.getTransform(who.ch,&t));
        t.position=pos;a.world.setTransform(who.ch,t);a.combat.setPosition(who.combat,pos);
    }
    static std::vector<uint8_t> encode(ProgressionState& p) {
        std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);
        AsylumSaveData d;d.progression=p.snapshot();
        const auto size=AsylumSaveCodec::encode(d,bytes.data(),bytes.size());assert(size);bytes.resize(size);return bytes;
    }
public:
    static std::vector<uint8_t> run(const char* root,const std::vector<uint8_t>& saved,int branch) {
        ds::app::GameApp app;PersistentSession persistent;
        auto owner=std::make_unique<GameRuntime>(app,persistent);auto& r=*owner;auto& m=r.map_;auto& a=m.actors;
        auto& cfg=app.config();auto& p=persistent.progression;
        assert(std::strlen(root)<sizeof(cfg.data_root));std::strcpy(cfg.data_root,root);std::strcpy(cfg.map,"m10_01_00_00");
        cfg.async=cfg.sound=cfg.ui=cfg.title_screen=false;cfg.game=true;
        if(saved.empty()){p.newGame(19);assert(p.enterMap(world_maps::Burg));}
        else {AsylumSaveData d;assert(AsylumSaveCodec::decode(saved.data(),saved.size(),&d));assert(p.restore(d.progression));}
        assert(m.lifecycle_.begin());std::strcpy(m.map_id_,cfg.map);assert(r.loadScene());
        r.map_module_.bind(world_maps::Burg);auto& mod=r.map_module_.get();
        const std::string map=std::string(root)+"/maps/"+cfg.map,chars=map+"/chars",objs=map+"/objs";
        assert(a.anim.init()&&a.world.init(&a.anim)&&a.combat.init(12,32)&&a.doors.init(&a.world,&a.anim,&m.world,4));
        m.actors_acquired_=true;
        const int lever=a.doors.add(instance(a,load(a,objs,"o1200"),"o1200_1000"));
        const int gate=a.doors.add(instance(a,load(a,objs,"o1201"),"o1201_1000"));assert(lever>=0&&gate>=0);
        a.player_model=load(a,chars,"c0000");const int soldier=load(a,chars,"c2550"),boar=load(a,chars,"c3460");
        instance(a,soldier,"c2550_0016",&a.actors[0]);a.actors[0].progression_key=pg::kGuard;
        instance(a,soldier,"c2550_0034",&a.actors[1]);a.actors[1].progression_key=1357083081;
        instance(a,boar,"c3460_0000",&a.actors[2]);a.actors[2].progression_key=pg::kBoar;
        const int hollow=branch>=6?load(a,chars,"c2500"):-1; // the EMEVD11015112 ambusher
        if(hollow>=0){instance(a,hollow,"c2500_0006",&a.actors[3]);a.actors[3].progression_key=ParishPassageAmbush::kSource.entity;}
        a.actor_count=a.enemy_ai_count=hollow>=0?4:3;
        for(int i=0;i<a.actor_count;++i){a.enemy_ai[i].actor=i;assert(acquireEnemyAiAwake(a.enemy_ai[i]));} // as loadActors
        a.player_combat=a.combat.add({.35f,1.7f,0},{});
        assert(a.original_ai.load((std::string(root)+"/ai/original.dai").c_str(),1));
        assert(a.original_ai.loadData((std::string(root)+"/ai/original.aip").c_str(),cfg.map));
        r.api_collision.bind(&m.col_query);r.use_api_collision=true;
        assert(m.player_collision_layers.bind(&m.coll,world_maps::Burg));
        assert(mod.prepareCollision(r));assert(m.parish_gate.present);
        mod.actorsLoaded(r);
        auto tick=[&](float dt) {
            RuntimeFrame f{};f.dt=f.combat_dt=dt;mod.beforeNpcUpdate(r,f);a.anim.update(dt);a.anim.evaluate();
            applyHits(&a,&r.player,p,r.gameplayCollision(),++r.frame,&r.combat_log);
        };
        const Vec3 gate_origin(7.89543676f,19.755859375f,-40.37539673f);
        NavFilter walk;walk.allow_ladder=walk.allow_drop=walk.allow_unknown=false;
        auto verify=[&](bool closed) {
            assert(p.flag(pg::kClosed)==closed && m.navmesh.passable(1130,walk)==!closed && m.navmesh.passable(1131,walk)==!closed);
            CollisionHit hit;
            const bool panel=m.col_query.raycast(gate_origin+Vec3(0,1,-.5f),{0,0,1},1,{},&hit)&&hit.surface.part==m.parish_gate.collision_part;
            assert(panel==closed);
            const auto h=a.world.animation(m.parish_gate.gate);const auto& d=*a.world.modelData(a.world.model(m.parish_gate.gate));
            float height;assert(pg::gateHeight(d,a.anim.clip(h),a.anim.time(h),height));
            assert(std::fabs(height-(closed?0.f:pg::kRaisedHeight))<.02f);
        };
        auto rest=[&] {
            p.resetEnemyDefeats();respawnActors(&a,&p);mod.actorsReset(r);
        };
        if(branch>=6) {
            // EMEVD11015112 at the source regions: the nest trigger enables the AI with nest 1012120
            // and command 10, the wake region clears the command (6); contact alone enables it in
            // place (7). Rest re-arms the wait (RestartOnRest).
            const auto& src=ParishPassageAmbush::kSource;auto& ambusher=a.actors[3];auto& ai=a.enemy_ai[3];
            const auto* data=a.original_ai.data();Vec3 trigger,wake,nest;bool in_trigger=false,in_wake=false;
            assert(data->point(src.nest_trigger,trigger) && data->point(src.wake_region,wake) && data->point(src.nest_region,nest));
            // The wake region covers the trigger's origin: the nest path needs a trigger point outside it.
            bool found=false;const Vec3 origin=trigger;
            for(int k=0;k<81*8 && !found;++k) {
                const Vec3 at=origin+Vec3(float(k%9-4),.1f+float(k/81)*.5f,float(k/9%9-4));
                found=data->contains(src.nest_trigger,at,in_trigger) && in_trigger && data->contains(src.wake_region,at,in_wake) && !in_wake;
                if(found)trigger=at;
            }
            assert(found);
            assert(ambusher.event_controlled && ai.event_request[0]==0 && !ai.nest_set); // DisableAI
            r.player.setStart({5,18,-25},0,nullptr);tick(0);assert(ambusher.event_controlled);
            if(branch==6) {
                r.player.setStart(trigger,0,nullptr);tick(0);
                assert(!ambusher.event_controlled && ai.event_request[0]==src.command && ai.nest_set && length(ai.nest-nest)<.001f);
                tick(1.f/30);assert(ai.event_request[0]==src.command);
                r.player.setStart(wake,0,nullptr);tick(0);
                assert(!ambusher.event_controlled && ai.event_request[0]==-1 && ai.nest_set);
                std::printf("Parish11015112 HOST: nest trigger (%.2f %.2f %.2f) -> AI on, nest (%.2f %.2f %.2f), command 10; wake region (%.2f %.2f %.2f) -> command cleared\n",
                    trigger.x,trigger.y,trigger.z,nest.x,nest.y,nest.z,wake.x,wake.y,wake.z);
            } else {
                ambusher.attacked_by_player=true;tick(0);ambusher.attacked_by_player=false;
                assert(!ambusher.event_controlled && ai.event_request[0]==-1 && !ai.nest_set);
                r.player.setStart(trigger,0,nullptr);tick(0);assert(ai.event_request[0]==-1 && !ai.nest_set); // complete
                rest();assert(ambusher.event_controlled && ai.event_request[0]==0 && !ai.nest_set);
                std::puts("Parish11015112 HOST: contact enables the AI in place; rest re-arms the wait");
            }
            r.shutdown();return {};
        }
        DoorAction use;assert(a.doors.action(lever,&use));verify(branch==2);
        if(branch==1 || branch==0) {
            // Explicit trigger and contact placements, preserving production action/HP checks.
            r.player.setStart({5,18,-25},0,nullptr);tick(0);
            assert(a.enemy_ai[0].object_approach);move(a,0,use.stand);a.actors[0].react=.3f;
            tick(1.f/30);verify(false);
            if(branch==1) {
                p.defeatEnemy(pg::kGuard);a.actors[0].dead=true;tick(1.f/30);rest();
                verify(false);assert(p.enemyDefeated(pg::kGuard)&&!a.enemy_ai[0].object_approach);
            } else {
                a.actors[0].react=0;
                r.player.setStart(gate_origin,0,nullptr);a.combat.setPosition(a.player_combat,gate_origin);
                move(a,1,gate_origin+Vec3(-1.37f,0,0));move(a,2,{8,20,-47});
                const float hp=r.player.health(),npc=a.actors[1].health;
                int first=0,hits=0;float damaged_hp=hp;
                for(int i=1;i<=90;++i) {
                    tick(1.f/30);
                    if(i==1)assert(p.flag(pg::kClosed)&&p.flag(pg::kGuardComplete)&&a.actors[0].event_controlled&&a.enemy_ai[2].event_request[0]==1);
                    if(r.player.health()!=damaged_hp){++hits;damaged_hp=r.player.health();first=i;}
                    if(i<15)assert(!hits&&a.actors[1].health==npc);
                }
                assert(hits==1&&first>=15&&first<=31&&a.actors[1].health<npc&&p.enemyDefeated(a.actors[1].progression_key));
                verify(true);rest();verify(true);
                assert(!a.actors[1].dead && !p.enemyDefeated(a.actors[1].progression_key));
                std::printf("Closing: guard 7100, boar cmd1, hazard player HP %.3f -> %.3f on frame %d; NPC HP %.3f -> 0; Rest respawned soldier.\n",hp,damaged_hp,first,npc);
            }
        } else if(branch==2) {
            // Fresh GameRuntime restored CLOSED via real save codec, at the guard's source nest.
            Vec3 nest;assert(a.original_ai.data()->point(1012201,nest));assert(length(actorFeet(&a,0)-nest)<.01f);
            move(a,2,{8,20,-47});tick(0);assert(a.enemy_ai[2].event_request[0]==1);
            r.player.setStart(use.stand,std::atan2(-use.facing.x,-use.facing.z),&r.gameplayCollision());
            for(int i=0;i<12;++i)r.player.update({},r.player.yaw(),1.f/60,&r.gameplayCollision());
            assert(r.player.grounded());
            RuntimeFrame input{};input.down=KEY_A;mod.interaction(r,input);
            assert(!(input.down&KEY_A)&&r.player.actionClipId()==8000&&!p.flag(pg::kClosed));
            for(int i=0;i<220;++i)tick(1.f/30);
            verify(false);assert(a.enemy_ai[2].event_request[0]==-1);rest();verify(false);
        } else if(branch==4) {
            // Source stand to source ObjAct point through production locomotion, nav and collision.
            r.player.setStart({12,18,-19},0,&r.gameplayCollision());
            a.enemy_ai_count=1;
            auto& ai=a.enemy_ai[0];auto settings=asylumHollowAiSettings(pg::kGuard);
            const auto* source=sourceNpcVariant(pg::kGuard);
            assert(ai.source_ai.attach(a.original_ai,pg::kGuard,source->goal,source->think,settings.attack_range,
                source->admirer,cfg.map,"c2550_0016"));
            ai.source_ai.configure(settings);assert(ai.controller.init(settings));ai.controller.reset(a.actors[0].home);
            tick(0);assert(ai.object_approach);
            unsigned steps=0;
            for(;steps<1800 && !p.flag(pg::kClosed);++steps) {
                updateHollowAi(&a,r.player,1.f/30,r.frame,m.navmesh,m.nav_query,m.col_query,r.gameplayCollision(),false);
                tick(1.f/30);
            }
            const Vec3 pos=actorFeet(&a,0);
            std::fprintf(stderr,"guard route frames=%u end=(%.3f %.3f %.3f) gate=%u\n",steps,pos.x,pos.y,pos.z,unsigned(p.flag(pg::kClosed)));
            assert(p.flag(pg::kClosed)&&p.flag(pg::kGuardComplete)&&steps<1800);
        } else if(branch==5) {
            // EMEVD 11010008 burning corpses and the Alluring Skull lure (port approximation).
            p.defeatEnemy(pg::kGuard);a.actors[0].dead=true;a.combat.setEnabled(a.actors[0].combat,false);
            const auto& fire=burg_fire::kHazards[1];assert(!std::strcmp(fire.part,"o1111_07"));
            // Each hazard carries the region of its visible source VFX (o1111 itself is dummy-only).
            for(const auto& h:burg_fire::kHazards)assert((h.vfx==100101||h.vfx==100102) && length(h.flame-h.point)<1.5f);
            // Player inside the hazard sphere: one source hit per repetition period.
            const Vec3 feet=fire.point-Vec3(0,.5f,0);
            r.player.setStart(feet,0,nullptr);a.combat.setPosition(a.player_combat,feet);
            float hp=r.player.health();unsigned player_hits=0;
            for(int i=0;i<90;++i){tick(1.f/30);if(r.player.health()<hp){++player_hits;hp=r.player.health();}}
            assert(player_hits==3 && r.player.health()>0);
            const Vec3 away(7.89543676f,19.755859375f,-40.37539673f);
            r.player.setStart(away,0,nullptr);a.combat.setPosition(a.player_combat,away);
            // Source boar body and HP; Lua 346000 attached as in production.
            auto& boar=a.actors[2];const auto* variant=sourceNpcVariant(pg::kBoar);const auto* body=sourceEncounter(pg::kBoar);
            assert(variant && body);
            a.combat.remove(boar.combat);boar.combat=a.combat.add({body->radius,body->height,1},boar.home);
            boar.health=boar.max_health=750;
            a.enemy_ai_count=1;auto& ai=a.enemy_ai[0];ai.actor=2;
            auto settings=asylumHollowAiSettings(pg::kBoar);settings.require_source_plan=true;
            assert(ai.source_ai.attach(a.original_ai,pg::kBoar,variant->goal,variant->think,settings.attack_range,
                variant->admirer,cfg.map,"c3460_0000"));
            ai.source_ai.configure(settings);assert(ai.controller.init(settings));ai.controller.reset(boar.home);
            const auto* skull=bomb_source::item(294);assert(skull);
            assert(a.projectiles.spawn(a.combat,a.player_combat,fire.point+Vec3(0,1.5f,0),{0,-1,0},playerBombSpec(*skull)));
            const float tick_damage=damageAfterDefense(burg_fire::kBurn.fire,variant->defense[5]);
            float boar_hp=boar.health,nearest=1e9f;unsigned boar_hits=0,lured_frames=0;bool released=false;Vec3 lure{};
            for(int i=0;i<210;++i) {
                const float dt=1.f/30;
                a.projectiles.update(a.combat,m.col_query,dt);
                if(const auto* shot=a.projectiles.newestLure())lure=shot->position;
                updateHollowAi(&a,r.player,dt,r.frame,m.navmesh,m.nav_query,m.col_query,r.gameplayCollision(),false);
                a.combat.setPosition(boar.combat,actorFeet(&a,2)); // updateNpcs' per-frame body sync
                tick(dt);
                lured_frames+=ai.lured;released|=lured_frames && !ai.lured;
                const Vec3 at=actorFeet(&a,2);nearest=std::fmin(nearest,std::hypot(at.x-fire.point.x,at.z-fire.point.z));
                if(boar.health<boar_hp){++boar_hits;assert(std::fabs(boar_hp-boar.health-tick_damage)<.01f);boar_hp=boar.health;}
            }
            std::fprintf(stderr,"skull lure=(%.3f %.3f %.3f) lured=%u frames nearest=%.3f m boar hits=%u HP=%.1f tick=%.3f released=%u\n",
                lure.x,lure.y,lure.z,lured_frames,nearest,boar_hits,boar.health,tick_damage,unsigned(released));
            assert(a.projectiles.lures()==1 && !a.projectiles.newestLure() && std::hypot(lure.x-fire.point.x,lure.z-fire.point.z)<.3f);
            assert(lured_frames>=140 && released && boar_hits>=2 && nearest<body->radius+fire.radius);
            // Fire alone can finish the boar: source defeat and reward path.
            const Vec3 in=fire.point-Vec3(0,.5f,0);move(a,2,in);boar.health=tick_damage*.5f;boar.react=0;
            for(int i=0;i<40 && !boar.dead;++i)tick(1.f/30);
            assert(boar.dead && p.enemyDefeated(pg::kBoar));
            std::printf("Burg fire: player %u hits in 3 s; skull lured the boar %u frames, %u fire hits; fire defeated the boar.\n",player_hits,lured_frames,boar_hits);
        } else {rest();verify(false);}
        auto bytes=encode(p);r.shutdown();return bytes;
    }
};
}
int main(int argc,char** argv) {
    assert(argc==2);using H=ds::runtime::RuntimeInputHarness;
    H::run(argv[1],{},6);
    H::run(argv[1],{},7);
    H::run(argv[1],{},5);
    H::run(argv[1],{},4);
    H::run(argv[1],{},1);
    const auto closed=H::run(argv[1],{},0);
    const auto open=H::run(argv[1],closed,2);
    H::run(argv[1],open,3);
    std::puts("BurgModule HOST PASS: burning corpses and skull lure, guard interrupted before lever, close/crush, open and closed Rest/Continue, player lever reopening, boar nest restoration, and the passage ambush 11015112.");
}
