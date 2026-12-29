// CPU owners and original source assets. HOST placements/death are fixtures,
// never native input or evidence of a defeated boss on a console.
#include "runtime/game_runtime.h"
#include <cassert>
#include <memory>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class RuntimeInputHarness {
    // Water (hit filters 9 and 16) carries nobody: the player stands on the bottom under it. The planes below the cliffs
    // (14, 15) are no floor either, so they have to kill.
    static void waterIsNoFloor(GameRuntime& r) {
        const auto& c=r.map_.coll;unsigned wet=0,held=0;
        for(uint32_t t=0;t<c.triangle_count;++t) {
            const unsigned filter=dsf::collPartSourceFilter(c.parts[c.triangles[t].part].flags);
            if(filter!=9 && filter!=16)continue;
            Vec3 middle{};for(const uint32_t v:c.triangles[t].v)middle=middle+vec3(c.vertices+3*v)*(1/3.f);
            SurfaceHit floor;if(!r.gameplayCollision().ground(middle+Vec3(0,.5f,0),1.5f,&floor))continue;
            ++wet;held+=floor.part==int(c.triangles[t].part);
        }
        std::printf("WATER surfaces with something to stand on=%u, the water itself=%u, lethal triangles=%u\n",wet,held,r.map_.fall_triggers.triangleCount());std::fflush(stdout);
        assert(wet && !held);assert(r.map_.fall_triggers.triangleCount());
        // The flooded room behind the wall the boulder breaks: water at 201.69, its floor 0.27 m lower.
        r.player.setStart({-8.4f,202.f,-19.6f},0,&r.gameplayCollision());
        for(unsigned i=0;i<120;++i)r.player.update({},0,1.f/60,&r.gameplayCollision());
        std::printf("WATER player feet y=%.3f\n",r.player.position().y);
        assert(r.player.grounded() && r.player.position().y<201.55f);
    }
public:
    static int run(const char* assets) {
        ds::app::GameApp app;PersistentSession persistent;
        auto owner=std::make_unique<GameRuntime>(app,persistent);auto& r=*owner;auto& m=r.map_;auto& c=app.config();
        assert(std::strlen(assets)<sizeof(c.data_root));std::strcpy(c.data_root,assets);std::strcpy(c.map,"m18_01_00_00");
        c.async=c.sound=c.ui=c.title_screen=c.anim_lod=false;c.game=true;c.original_ai=true;
        auto& p=persistent.progression;p.newGame(7);assert(p.initializeKnightEquipment());assert(p.enterMap(world_maps::Asylum));
        p.setFlag(11810002);p.setFlag(11810312);p.setFlag(11810090);
        m.lifecycle_.begin();std::strcpy(m.map_id_,c.map);assert(r.loadScene());
        assert(m.player_collision_layers.bindSourceFilters(&m.coll));r.initializeActors();assert(r.initializePlayer());
        waterIsNoFloor(r);
        m.asylum_events.onMapLoad(p,true);r.applyAsylumEffects();
        const Vec3 anchor(3.2f,209.f,35.2f);
        const auto place=[&](Vec3 feet,float yaw){r.player.setStart(feet,yaw,&r.gameplayCollision());for(unsigned i=0;i<120;++i)r.player.update({},0,1.f/60,&r.gameplayCollision());assert(r.player.grounded());};
        const auto press=[&](uint32_t down){GameRuntime::Frame frame{};frame.down=down;frame.dt=1.f/60;r.updateLockAndInteractions(frame);};
        place(anchor,3.14159265f);press(0);
        const auto feet=r.player.position();
        assert(insideAsylumRegion(1812998,feet));assert(!m.asylum_events.fogPromptAvailable(feet,{0,0,1},p));
        assert(m.actors.asylum_route_hint==0);press(KEY_A);assert(r.player.actionClipId()!=7410);
        std::printf("FOG_OLD_FIXTURE feet=(%.7f %.7f %.7f) region=1 yaw=pi facing=+Z admission=0 (away from source plane)\n",feet.x,feet.y,feet.z);
        place(anchor,0);press(0);assert(m.actors.asylum_route_hint==2);
        press(KEY_A);assert(r.player.actionClipId()==7410&&m.asylum_events.fogUsed());r.applyAsylumEffects();
        unsigned ticks=0;while(r.player.actionClipId()==7410&&ticks++<600)r.player.update({},0,1.f/60,&r.gameplayCollision());
        assert(ticks<600&&r.player.actionClipId()==0);
        std::printf("FOG_TRAVERSE clip=7410 completed_ticks=%u end=(%.7f %.7f %.7f)\n",ticks,r.player.position().x,r.player.position().y,r.player.position().z);
        // Death interrupts the action; existing reload owner allows retry.
        place(anchor,0);press(KEY_A);assert(r.player.actionClipId()==7410);r.player.kill();assert(r.player.actionClipId()==0);
        m.asylum_events.onMapLoad(p,false);r.applyAsylumEffects();place(anchor,0);press(0);assert(m.actors.asylum_route_hint==2);
        m.asylum_events.onRest();assert(m.asylum_events.fogPromptAvailable(r.player.position(),{0,0,-1},p));
        assert(asylumFogVisibility(p,0).boss&&!asylumFogVisibility(p,0).cp1);
        { RuntimeFrame frame; r.map_module_.get().prepareVisuals(r,frame);
          assert(frame.fog_gates.count==2 && frame.fog_gates.instances[0].entity==1811991 &&
                 frame.fog_gates.instances[0].enabled && !frame.fog_gates.instances[1].enabled); }
        const auto saved=p.snapshot();assert(p.restore(saved));m.asylum_events.onMapLoad(p,true);r.applyAsylumEffects();
        assert(asylumFogVisibility(p,0).boss&&!asylumFogVisibility(p,0).cp1);
        { RuntimeFrame frame; r.map_module_.get().prepareVisuals(r,frame);
          assert(frame.fog_gates.count==2 && frame.fog_gates.instances[0].entity==1811991 &&
                 frame.fog_gates.instances[0].enabled && !frame.fog_gates.instances[1].enabled); }
        AsylumFrame victory{};victory.boss_dead=true;victory.player_feet=r.player.position();m.asylum_events.update(victory,p);
        assert(p.flag(16)&&!asylumFogVisibility(p,0).boss);assert(!m.asylum_events.fogPromptAvailable(r.player.position(),{0,0,-1},p));
        // Fresh source entrance / CP1 visibility use the same function as draw.
        ProgressionState fresh;fresh.newGame();auto visible=asylumFogVisibility(fresh,0);assert(!visible.boss&&visible.cp1);
        fresh.setFlag(11810310);assert(!asylumFogVisibility(fresh,9060).boss&&asylumFogVisibility(fresh,0).boss);
        fresh.setFlag(11810090);assert(!asylumFogVisibility(fresh,0).cp1);
        // CP1 uses its own two source anchors and event flag, not the boss owner.
        p.setFlag(11810090,false);Vec3 cp;float cp_yaw;
        assert(asylumRegionAnchor(1812600,&cp,&cp_yaw));
        place(cp,std::remainder(cp_yaw+float(M_PI),2*float(M_PI)));press(0);
        assert(m.actors.asylum_route_hint==1&&asylumFogVisibility(p,0).cp1);
        press(KEY_A);assert(r.player.actionClipId()==7410&&p.flag(11810090)&&!asylumFogVisibility(p,0).cp1);
        ticks=0;while(r.player.actionClipId()==7410&&ticks++<600)r.player.update({},0,1.f/60,&r.gameplayCollision());
        assert(ticks<600&&r.player.actionClipId()==0);
        std::printf("CP1_TRAVERSE source1812600 clip7410 completed_ticks=%u visibility=0 flag11810090=1\n",ticks);
        { RuntimeFrame frame;r.map_module_.get().prepareVisuals(r,frame);
          assert(!frame.fog_gates.instances[0].enabled&&!frame.fog_gates.instances[1].enabled);
          r.map_module_.bind(world_maps::Burg);r.map_module_.get().prepareVisuals(r,frame);
          assert(frame.fog_gates.count==6&&frame.fog_gates.instances[0].entity==1011891&&frame.fog_gates.instances[1].entity==1011893);
          assert(frame.fog_gates.instances[0].enabled&&frame.fog_gates.instances[1].enabled);
          assert(!frame.fog_gates.instances[4].enabled&&!frame.fog_gates.instances[5].enabled);
          p.setFlag(11010901);r.map_module_.get().prepareVisuals(r,frame);
          assert(!frame.fog_gates.instances[0].enabled&&!frame.fog_gates.instances[1].enabled);
          const auto victory_saved=p.snapshot();assert(p.restore(victory_saved));r.map_module_.get().prepareVisuals(r,frame);
          assert(!frame.fog_gates.instances[0].enabled&&!frame.fog_gates.instances[1].enabled);
          frame={};r.map_module_.bind(world_maps::Firelink);r.map_module_.get().prepareVisuals(r,frame);assert(frame.fog_gates.count==0);
          r.map_module_.bind(world_maps::Asylum); }
        r.shutdown();puts("PASS production fog interaction/admission/7410 finish/death interruption/rest/reload/victory; HOST fixtures, no native victory");return 0;
    }
};
}
int main(int argc,char**argv){assert(argc==2);return ds::runtime::RuntimeInputHarness::run(argv[1]);}
