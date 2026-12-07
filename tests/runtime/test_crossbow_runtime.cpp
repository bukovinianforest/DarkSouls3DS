// Production Burg actors/AI/animation/contact on original collision. Offline HOST
// player placement is explicit and is not evidence of an ordinary native route.
#include "runtime/game_runtime.h"
#include <cassert>
#include <cstdio>
#include <memory>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class RuntimeInputHarness {
public:
    static int run(const char* assets,bool missing) {
        ds::app::GameApp app;PersistentSession persistent;auto owner=std::make_unique<GameRuntime>(app,persistent);
        auto& r=*owner;auto& m=r.map_;auto& cfg=app.config();auto& p=persistent.progression;
        assert(std::strlen(assets)<sizeof(cfg.data_root));std::strcpy(cfg.data_root,assets);std::strcpy(cfg.map,"m10_01_00_00");
        cfg.async=cfg.sound=cfg.ui=cfg.title_screen=cfg.anim_lod=false;cfg.game=cfg.original_ai=true;
        p.newGame(7);assert(p.initializeKnightEquipment());assert(p.enterMap(world_maps::Burg));
        m.lifecycle_.begin();std::strcpy(m.map_id_,cfg.map);assert(r.loadScene());r.initializeActors();const bool placed=r.initializePlayer();
        if(missing){assert(!placed);r.shutdown();std::puts("PASS missing required mode clips rejected before placement");return 0;}
        assert(placed);
        auto& a=m.actors;int target=-1;
        for(int i=0;i<a.actor_count;++i)if(!std::strcmp(a.world.name(a.actors[i].ch),"c2550_0008"))target=i;
        assert(target>=0);const int ai_index=enemyAiForActor(&a,target);assert(ai_index>=0);
        auto& npc=a.actors[target];auto& ai=a.enemy_ai[ai_index];assert(ai.variant_action.ready() && npc.ranged);
        CharTransform transform;assert(a.world.getTransform(npc.ch,&transform));
        const float yaw=2*std::atan2(transform.rotation[1],transform.rotation[3]);
        const Vec3 forward(std::sin(yaw),0,std::cos(yaw));
        const Vec3 desired=transform.position+forward*1.65f;SurfaceHit support;
        assert(r.gameplayCollision().ground(desired+Vec3(0,1,0),2,&support));assert(support.normal.y>=.65f);
        r.player.setStart(support.point,yaw+3.14159265f,&r.gameplayCollision());
        for(unsigned i=0;i<30;++i)r.player.update({},0,1.f/60,&r.gameplayCollision());
        assert(r.player.grounded());r.follow.reset(r.player.position(),yaw+3.14159265f,&r.cameraCollision());
        std::printf("HOST crossbow fixture player=(%.7f %.7f %.7f) source_actor=(%.7f %.7f %.7f) source_floor=%d\n",
            r.player.position().x,r.player.position().y,r.player.position().z,transform.position.x,transform.position.y,transform.position.z,support.part);
        struct Contact {int attacker,target;unsigned count=0;} contact{npc.combat,a.player_combat};
        a.combat.setContactObserver([](const SweepContactWitness& hit,void* user){
            auto& c=*static_cast<Contact*>(user);if(hit.attacker==c.attacker && hit.target==c.target)++c.count;
        },&contact);
        const float hp=r.player.health();bool transition=false,commit=false,melee=false;unsigned tick=0;
        for(;tick<1800 && r.player.health()==hp;++tick) {
            RuntimeFrame f{};f.dt=1.f/60;f.simulation_steps=1;r.frame=tick;
            r.prepareView(f);r.updateCombat(f);
            const auto handle=a.world.animation(npc.ch);const int index=a.anim.clip(handle);
            const uint32_t clip=index>=0?a.models[npc.model].data.anims[index].id:0;
            transition|=clip==3011;commit|=ai.variant_action.effect()==5401;
            melee|=clip>=13000 && clip<=13005;
            assert(ai.variant_action.result()!=NpcVariantAction::Result::Failed);
            if(ai.source_ai.error())std::fprintf(stderr,"source error: %s\n",ai.source_ai.error());
            assert(!ai.source_ai.error());
        }
        assert(transition && commit && melee && contact.count);assert(r.player.health()<hp);
        assert(npc.variant_offset==10000 && !npc.ranged && ai.use_tae_attack_driver);
        std::printf("PASS production crossbow source3011 commit5401 melee contact HP=%.6f->%.6f\n",hp,r.player.health());
        // Find an explicitly logged HOST-only far anchor on the actual rooftop.
        // No collision or AI value is changed to admit a fabricated support.
        bool far_anchor=false;Vec3 far;
        assert(a.world.getTransform(npc.ch,&transform));
        for(float distance:{14.f,12.5f,11.5f})for(unsigned angle=0;angle<24 && !far_anchor;++angle) {
            const float heading=yaw+float(angle)*6.28318530718f/24;
            const Vec3 candidate=transform.position+Vec3(std::sin(heading),0,std::cos(heading))*distance;
            SurfaceHit floor,wall;
            if(!r.gameplayCollision().ground(candidate+Vec3(0,1,0),4,&floor) || floor.normal.y<.65f)continue;
            NavLocateResult located;NavFilter filter;filter.allow_ladder=filter.allow_drop=filter.allow_unknown=false;
            if(locateOnNavmesh(m.navmesh,floor.point,1,1.5f,.1f,filter,&located)==NavLocate::None)continue;
            const Vec3 from=transform.position+Vec3(0,1.2f,0),ray=floor.point+Vec3(0,1.2f,0)-from;
            if(r.gameplayCollision().raycast(from,ray*(1/length(ray)),length(ray),&wall))continue;
            far=floor.point;far_anchor=true;
            std::printf("HOST far anchor=(%.7f %.7f %.7f) source_floor=%d distance=%.4f\n",far.x,far.y,far.z,floor.part,distance);
        }
        if(far_anchor) {
            r.player.setStart(far,yaw,&r.gameplayCollision());
            for(unsigned i=0;i<30;++i)r.player.update({},0,1.f/60,&r.gameplayCollision());
            assert(r.player.grounded());bool reverse=false,ranged=false,shot=false;
            for(unsigned i=0;i<1800 && !shot && r.player.health()>0;++i,++tick) {
                RuntimeFrame f{};f.dt=1.f/60;f.simulation_steps=1;r.frame=tick;r.prepareView(f);r.updateCombat(f);
                const int index=a.anim.clip(a.world.animation(npc.ch));
                const uint32_t clip=index>=0?a.models[npc.model].data.anims[index].id:0;
                reverse|=clip==3010;ranged|=ai.variant_action.effect()==5402;
                shot|=ranged && clip>=23000 && clip<=23003;
                assert(!ai.source_ai.error());
            }
            assert(reverse && ranged && shot && npc.ranged && !ai.use_tae_attack_driver);
            std::puts("PASS production reverse3010 commit5402 ranged shot clip");
        } else std::puts("OPEN production far return: no supported visible navigation anchor at source distance10+");
        respawnActors(&a,&p);assert(ai.variant_action.effect()==0 && npc.ranged && npc.variant_offset==20000);
        assert(!ai.variant_action.running() && !ai.use_tae_attack_driver);
        a.combat.setContactObserver(nullptr);r.shutdown();assert(!m.coll.data && !a.original_ai.memoryBytes());return 0;
    }
};
}
int main(int argc,char** argv){assert(argc==2||argc==3);setvbuf(stdout,nullptr,_IOLBF,0);return ds::runtime::RuntimeInputHarness::run(argv[1],argc==3);}
