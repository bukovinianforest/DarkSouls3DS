// Production fixed-step input/health path over an explicit synthetic HOST ledge.
// Native route and source-map support are separate acceptance evidence.
#include "runtime/game_runtime.h"
#include "runtime/player_death.h"
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class RuntimeInputHarness {
public:
    static bool drop(float height,unsigned schedule=0,bool tiny=false,bool sacrifice=false,unsigned hurt_gate=0) {
        ds::app::GameApp app;PersistentSession persistent;
        auto runtime=std::make_unique<GameRuntime>(app,persistent);auto& r=*runtime;auto& m=r.map_;
        std::vector<float> vertices;std::vector<dsf::CollTriangle> triangles;
        auto floor=[&](float y,float right) {
            const uint32_t n=vertices.size()/3;
            for(Vec3 p:{Vec3(-90,y,-90),Vec3(-90,y,90),Vec3(right,y,90),Vec3(right,y,-90)})
                vertices.insert(vertices.end(),{p.x,p.y,p.z});
            triangles.push_back({{n,n+1,n+2},0,0,1});triangles.push_back({{n,n+2,n+3},0,0,1});
        };
        floor(height,0);floor(0,90);
        dsf::CollisionInfo info{};info.grid_origin[0]=info.grid_origin[1]=-100;
        info.grid_cell=200;info.grid_nx=info.grid_nz=1;
        uint32_t offsets[]={0,4},indices[]={0,1,2,3};
        m.coll.info=&info;m.coll.vertices=vertices.data();m.coll.vertex_count=vertices.size()/3;
        m.coll.triangles=triangles.data();m.coll.triangle_count=triangles.size();
        m.coll.grid_indices=indices;m.coll.grid_index_count=4;m.coll.grid_offsets=offsets;
        assert(m.world.init(&m.coll) && m.col_query.init(&m.world));
        assert(r.api_collision.bind(&m.col_query));r.use_api_collision=true;
        auto& p=persistent.progression;p.newGame(101);assert(p.initializeKnightEquipment());
        assert(p.enterMap(world_maps::Burg));p.addSouls(1234);
        auto initial=p.snapshot();initial.humanity=3;assert(p.restore(initial));
        if(tiny){assert(p.add(inventoryKey(ItemKind::Accessory,111),1));assert(p.equip(EquipmentSlot::Ring1,111));}
        if(sacrifice){assert(p.add(inventoryKey(ItemKind::Accessory,126),2));assert(p.equip(EquipmentSlot::Ring2,126));}
        r.player.setResourceMaximums(equippedMaxHealth(p),equippedMaxStamina(p));
        r.player.setStart({-1,height,0},0,&r.gameplayCollision());assert(r.player.grounded());
        r.follow.reset(r.player.position(),0,&r.gameplayCollision());r.game_mode=r.avatar_ready=true;
        if(hurt_gate) {
            // Synthetic action resources isolate the source TAE8 gate; this is
            // not a claim that a retail roll remains invulnerable for 4s.
            CharacterController::ActionClip clip;clip.clip_id=999001;clip.duration=4;
            clip.count=2;clip.distance[1]=12;clip.source_windows=true;clip.window_count=1;
            clip.windows[0]={0,hurt_gate==1?4.f:.5f,CharacterController::ActionClip::Invulnerable};
            assert(r.player.startAction(clip,r.player.position(),-1.570796327f));
        }
        const float before=r.player.health();const auto revision=p.revision();
        r.frame_start=svcGetSystemTick();bool airborne=false,landed=false;FixedStep clock;
        for(unsigned step=0;step<600 && !landed;++step) {
            RuntimeFrame f{};f.dt=schedule==0?1.f/60:schedule==1?1.f/30:schedule==2?1.f/20:
                step%17==16?.2f:step%2?1.f/60:1.f/30;
            f.frame_ms=f.dt*1000;f.simulation_steps=clock.advance(f.dt);f.in.move_x=1;
            r.frame=step;assert(r.updatePlayer(f));
            airborne|=!r.player.grounded();landed=airborne && r.player.grounded();
        }
        const float hp=r.player.health();
        std::printf("HOST runtime ledge height=%.6f schedule=%u tiny=%u sacrifice=%u gate=%u airborne=%u landed=%u actualY=%.9f HP=%.9f->%.9f weight=%.9f\n",
            height,schedule,unsigned(tiny),unsigned(sacrifice),hurt_gate,unsigned(airborne),unsigned(landed),r.player.position().y,before,hp,equippedWeight(p));
        bool result=landed && (height<5 || hurt_gate==1 ? hp==before : height>20 ? hp==0 : hp<before);
        if(height==8 && !hurt_gate)assert(std::fabs((before-hp)/kNpcPhysicalScale-float(tiny?88:84))<.0001f);
        assert(p.revision()==revision); // HP history does not own progression
        for(unsigned i=0;i<300;++i) {
            RuntimeFrame f{};f.dt=1.f/60;f.frame_ms=1000.f/60;f.simulation_steps=1;
            assert(r.updatePlayer(f));assert(r.player.health()==hp && r.player.takeLandedHeight()==0);
        }
        if(hp==0) {
            assert(r.player.state()==CharacterState::Dead && !r.player.kill());
            float timer=-1;ProgressionState::DeathResult receipt;
            assert(beginPlayerDeath(p,{0,height,0},timer,&receipt));const auto death_revision=p.revision();
            assert(!beginPlayerDeath(p,{4,0,0},timer,&receipt));assert(p.revision()==death_revision);
            if(sacrifice) {
                assert(receipt==ProgressionState::DeathResult::Sacrifice && p.souls()==1234 && p.humanity()==3);
                assert(p.quantity(ItemKind::Accessory,126)==1 && !p.equipped(EquipmentSlot::Ring2));
            } else {
                assert(receipt==ProgressionState::DeathResult::Bloodstain && !p.souls() && !p.humanity());
                assert(p.recovery().souls==1234 && p.recovery().humanity==3);
            }
        }
        r.api_collision.bind(nullptr);m.col_query.shutdown();m.world.shutdown();m.coll={};
        return result;
    }
};
}
int main(){setvbuf(stdout,nullptr,_IOLBF,0);bool ok=true;
    for(unsigned schedule=0;schedule<4;++schedule)for(float height:{4.f,8.f,21.f})
        ok=ds::runtime::RuntimeInputHarness::drop(height,schedule)&&ok;
    for(float height:{8.f,21.f})ok=ds::runtime::RuntimeInputHarness::drop(height,0,true,true)&&ok;
    for(unsigned gate:{1u,2u})ok=ds::runtime::RuntimeInputHarness::drop(8,0,false,false,gate)&&ok;
    std::puts(ok?"fall damage runtime PASS":"fall damage runtime FAIL: damaging supported landing retained full HP");return ok?0:1;}
