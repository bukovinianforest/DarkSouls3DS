// CPU integration: Drake Sword through the actual HID -> stance -> heavy -> TAE2 -> chain path.
// HOST placement on a level, clear Burg heading; not a console or native-route witness.
#include "runtime/game_runtime.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class RuntimeInputHarness {
public:
    static int run(const char* assets) {
        constexpr uint32_t kDrake=211000;
        ds::app::GameApp app;PersistentSession persistent;auto runtime=std::make_unique<GameRuntime>(app,persistent);
        auto& r=*runtime;auto& m=r.map_;auto& cfg=app.config();auto& p=persistent.progression;
        assert(std::strlen(assets)<sizeof(cfg.data_root));std::strcpy(cfg.data_root,assets);std::strcpy(cfg.map,"m10_01_00_00");
        cfg.async=cfg.sound=cfg.ui=cfg.title_screen=cfg.anim_lod=false;cfg.game=cfg.original_ai=true;cfg.combat_log=true;
        p.newGame(7);assert(p.initializeKnightEquipment());assert(p.enterMap(world_maps::Burg));
        assert(p.add(inventoryKey(ItemKind::Weapon,kDrake),1));assert(p.equip(EquipmentSlot::RightHand1,kDrake));
        m.lifecycle_.begin();std::strcpy(m.map_id_,cfg.map);assert(r.loadScene());r.initializeActors();assert(r.initializePlayer());
        // Read-only search for a heading with 7 m of clear, level, walkable floor. No collision is changed.
        const auto& col=r.gameplayCollision();
        const Vec3 start=r.player.position();float yaw=0;bool open=false;
        for(unsigned angle=0;angle<24 && !open;++angle) {
            yaw=float(angle)*6.28318530718f/24;const Vec3 dir=forwardFromAngles(yaw,0);SurfaceHit hit; // player facing
            if(col.raycast(start+Vec3(0,.5f,0),dir,5.5f,&hit) || col.raycast(start+Vec3(0,1.2f,0),dir,5.5f,&hit))continue;
            open=true;
            for(float d=.5f;d<=5.5f && open;d+=.5f)
                open=col.ground(start+dir*d+Vec3(0,1,0),2,&hit) && hit.normal.y>=.9f && std::fabs(hit.point.y-start.y)<.25f;
        }
        assert(open);r.player.setStart(start,yaw,&col);
        for(unsigned i=0;i<30;++i)r.player.update({},0,1.f/60,&col);
        assert(r.player.grounded());r.follow.reset(r.player.position(),yaw,&r.cameraCollision());
        std::printf("HOST Drake fixture player=(%.7f %.7f %.7f) yaw=%.6f\n",start.x,start.y,start.z,yaw);
        auto& a=m.actors;auto& hands=persistent.player_.hands();unsigned tick=0;
        auto step=[&](uint32_t down,uint32_t held,uint32_t up){
            RuntimeFrame f{};f.dt=1.f/60;f.frame_ms=1000.f/60;f.simulation_steps=1;f.down=down;f.held=held;f.up=up;r.frame=tick++;
            assert(r.updatePlayer(f));r.prepareView(f);r.updateCombat(f);};
        auto press=[&](uint32_t keys){step(keys,keys,0);step(0,0,keys);};
        auto settle=[&]{for(unsigned i=0;i<300 && (r.player.state()!=CharacterState::Idle || hands.running());++i)step(0,0,0);
            assert(r.player.state()==CharacterState::Idle && !hands.running());};
        const float hp=r.player.health();
        // One-handed R2 is a53/3300 with no TAE2 event: no bullet.
        assert(hands.mode()==HumanoidWeaponMode::OneHand);press(KEY_Y);
        assert(r.player.actionClipId()==533300 && !a.attack.bullet);
        for(unsigned i=0;i<120;++i)step(0,0,0);
        assert(a.projectiles.spawned()==0);settle();
        // R+Y is the port's stance chord; the source switch clip commits two-handed mode.
        press(KEY_R|KEY_Y);settle();assert(hands.mode()==HumanoidWeaponMode::RightTwoHand);
        r.player.setStart(start,yaw,&col);for(unsigned i=0;i<10;++i)step(0,0,0);
        press(KEY_Y);assert(r.player.actionClipId()==584300 && a.attack.bullet && a.attack.bullet->bullet==1000);
        Vec3 origin{};float range=0;unsigned links=0,fired_tick=0;bool seen=false;
        for(unsigned i=0;i<240 && r.player.actionClipId()==584300;++i) {
            step(0,0,0);
            for(unsigned s=0;s<ProjectilePool::kCapacity;++s) {
                const auto& shot=a.projectiles.shots()[s];if(!shot.active || !shot.chained)continue;
                if(!seen){seen=true;origin=shot.position;fired_tick=tick;}
                const Vec3 d=shot.position-origin;range=std::fmax(range,std::sqrt(d.x*d.x+d.z*d.z));
                links=links>shot.link?links:shot.link;
            }
        }
        assert(seen && a.attack.bullet_fired && a.projectiles.spawned()==1 && !a.projectiles.activeCount());
        assert(links>=3 && range>=2);assert(r.player.health()==hp);
        std::printf("PASS Drake one-hand R2 533300 no bullet; R+Y stance; two-hand R2 584300 fired once at tick=%u "
                    "links=%u chain_links=%lu range=%.4f world_hits=%lu body_hits=%lu HP=%.3f\n",
                    fired_tick,links,(unsigned long)a.projectiles.chainLinks(),range,
                    (unsigned long)a.projectiles.worldHits(),(unsigned long)a.projectiles.bodyHits(),r.player.health());
        r.shutdown();return 0;
    }
};
}
int main(int argc,char** argv){assert(argc==2);setvbuf(stdout,nullptr,_IOLBF,0);return ds::runtime::RuntimeInputHarness::run(argv[1]);}
