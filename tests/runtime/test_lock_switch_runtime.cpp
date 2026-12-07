// Real source actors/collision and production input dispatch. HOST fixture placement,
// not an ordinary-HID route or native camera/rasterization claim.
#include "runtime/game_runtime.h"
#include <cassert>
#include <cstdio>
#include <memory>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class RuntimeInputHarness {
public:
    static int run(const char* assets) {
        ds::app::GameApp app;PersistentSession persistent;
        auto runtime=std::make_unique<GameRuntime>(app,persistent);auto& r=*runtime;
        auto& m=r.map_;auto& cfg=app.config();auto& p=persistent.progression;
        assert(std::strlen(assets)<sizeof(cfg.data_root));std::strcpy(cfg.data_root,assets);
        std::strcpy(cfg.map,"m10_01_00_00");cfg.async=cfg.sound=cfg.ui=cfg.title_screen=cfg.anim_lod=false;
        cfg.game=cfg.original_ai=true;p.newGame(7);assert(p.initializeKnightEquipment());assert(p.enterMap(world_maps::Burg));
        m.lifecycle_.begin();std::strcpy(m.map_id_,cfg.map);assert(r.loadScene());r.initializeActors();assert(r.initializePlayer());
        // Beside the existing four c2500 placements, on the loaded source floor.
        const Vec3 proposed{-42.f,-24.59f,46.f};SurfaceHit support;
        assert(r.gameplayCollision().ground(proposed+Vec3(0,.5f,0),1.f,&support));
        assert(support.normal.y>=.65f);
        r.player.setStart(proposed,3.14159265359f,&r.gameplayCollision());
        for(unsigned i=0;i<30;++i)r.player.update({},0,1.f/60,&r.gameplayCollision());
        assert(r.player.grounded());r.follow.reset(r.player.position(),3.14159265359f,&r.cameraCollision());
        auto press=[&](uint32_t down,float axis=0.f){RuntimeFrame f{};f.down=down;f.camera_stick.x=axis;f.dt=1.f/60;
            r.updateLockAndInteractions(f);assert(f.lock_rays<=r.lock.settings().max_rays+1);};
        press(KEY_DUP);assert(r.lock.locked());const int first=r.lock.target();
        assert(r.lock.targetIdentity()==lockIdentity(&m.actors,first));
        press(0);press(KEY_DRIGHT);bool right=r.lock.target()!=first;
        if(!right)press(KEY_DLEFT);
        const int second=r.lock.target();
        assert(second!=first && r.lock.locked());
        assert(r.lock.targetIdentity()==lockIdentity(&m.actors,second));
        assert(r.follow.mode()==CameraMode::LockOn);
        const uint32_t next=right?KEY_DRIGHT:KEY_DLEFT,previous=right?KEY_DLEFT:KEY_DRIGHT;
        const float axis=right?.9f:-.9f;
        press(previous);assert(r.lock.target()==first);
        press(0,axis);assert(r.lock.target()==second);
        for(unsigned i=0;i<100;++i){press(0,axis);assert(r.lock.target()==second);}
        press(0);press(0,-axis);assert(r.lock.target()==first);
        // Entry with a held stick cannot silently switch immediately after acquisition.
        press(KEY_DUP,axis);assert(!r.lock.locked());press(KEY_DUP,axis);assert(r.lock.target()==first);
        press(0,axis);assert(r.lock.target()==first);
        r.paused=true;press(next,axis);assert(r.lock.target()==first);
        r.paused=false;press(0,axis);assert(r.lock.target()==first);press(0);press(0,axis);assert(r.lock.target()==second);
        // Simulate slot reuse without touching assets: restoration occurs before teardown.
        assert(second<m.actors.actor_count && first<m.actors.actor_count);
        const auto original=m.actors.actors[second].ch;
        m.actors.actors[second].ch=m.actors.actors[first].ch;
        press(0);assert(!r.lock.locked() && r.lock.lastLoss()==LockLoss::TargetInactive);
        m.actors.actors[second].ch=original;
        std::printf("PASS production lock switch %s <-> %s; fixture=(%.7f %.7f %.7f), source_support_part=%d\n",
            targetName(&m.actors,first),targetName(&m.actors,second),r.player.position().x,r.player.position().y,r.player.position().z,support.part);
        r.shutdown();return 0;
    }
};
}
int main(int argc,char** argv){assert(argc==2);return ds::runtime::RuntimeInputHarness::run(argv[1]);}
