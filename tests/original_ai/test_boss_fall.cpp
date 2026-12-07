// Component regression: real BossActor/CollisionQuery/source Taurus resources.
// Explicit initial placements isolate physics; these are not ordinary HID runs.
#include "engine/combat/boss_actor.h"
#include "engine/collision/collision_world.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/core/fixed_step.h"
#include "gameplay/core/map_fall_triggers.h"
#include "gameplay/progression/burg_source_tables.h"
#include "gameplay/boss/taurus_encounter.h"
#include "gameplay/boss/asylum_demon_controller.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>
using namespace ds;
using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do {++checks;if(!(x)){++failures;std::fprintf(stderr,"%s:%d %s\n",__FILE__,__LINE__,#x);}} while(0)

struct Terrain {
    std::vector<float> vertices;
    std::vector<dsf::CollTriangle> triangles;
    std::vector<uint32_t> indices;
    uint32_t offsets[2]{};
    dsf::CollisionInfo info{};
    CollisionData data;
    CollisionWorld world;
    CollisionQuery query;
    ~Terrain(){query.shutdown();world.shutdown();}
    void quad(Vec3 a,Vec3 b,Vec3 c,Vec3 d) {
        const uint32_t n=vertices.size()/3;
        for(auto p:{a,b,c,d}){vertices.push_back(p.x);vertices.push_back(p.y);vertices.push_back(p.z);}
        triangles.push_back({{n,n+1,n+2},0,0,1});triangles.push_back({{n,n+2,n+3},0,0,1});
    }
    void floor(float y,float xmax=90) {quad({-90,y,-90},{-90,y,90},{xmax,y,90},{xmax,y,-90});}
    void bind() {
        info.grid_origin[0]=info.grid_origin[1]=-100;info.grid_cell=200;info.grid_nx=info.grid_nz=1;
        for(unsigned i=0;i<triangles.size();++i)indices.push_back(i);
        offsets[1]=indices.size();data.info=&info;data.vertices=vertices.data();data.vertex_count=vertices.size()/3;
        data.triangles=triangles.data();data.triangle_count=triangles.size();data.grid_indices=indices.data();
        data.grid_index_count=indices.size();data.grid_offsets=offsets;
        CHECK(world.init(&data));CHECK(query.init(&world));
    }
};
struct Actor {
    AnimationSystem anim;
    CharacterWorld world;
    CombatWorld combat;
    BossActor boss;
    explicit Actor(CharacterData& data) {
        CHECK(anim.init());CHECK(world.init(&anim,2,1));CHECK(combat.init(2,16));
        const int model=world.addModel(&data,"c2250");CHECK(model>=0);
        CHECK(boss.spawn(&world,&anim,&combat,model,{0,8,0},0));CHECK(boss.playClip(0,true,0));
        anim.update(1.f/60);anim.evaluate();boss.setAttacksEnabled(false);
    }
    ~Actor(){boss.release();world.shutdown();anim.shutdown();}
};
static BossMoveInput physics(float dt) {
    const MovementSettings settings;
    BossMoveInput in;in.root_motion=false;in.ground_radius=1.5f;
    in.fall_on_unsupported=true;in.fall_dt=dt;in.gravity=settings.gravity;in.terminal_speed=settings.terminal_speed;
    return in;
}
static double frameTime(unsigned schedule,unsigned frame) {
    switch(schedule) {
        case 0:return 1./60;
        case 1:return 1./30;
        case 2:return 1./20;
        case 3:return frame%3==0?1./60:frame%3==1?1./30:1./20;
        case 4:return frame%13==0?.1:1./30;
        case 5:return frame%13==0?.2:1./20;
        default:return frame%13==0?.8:1./30;
    }
}
static void basic(CharacterData& data) {
    Terrain floor;floor.floor(0);floor.bind();Actor a(data);
    BossMoveInput legacy;legacy.root_motion=false;
    for(unsigned n=0;n<120;++n)a.boss.update(&floor.query,{},legacy);
    CHECK(a.boss.feet().y==8 && !a.boss.falling()); // old opt-out policy unchanged
    for(unsigned schedule=0;schedule<7;++schedule) {
        CHECK(a.boss.setPlacement({0,8,0},0));FixedStep clock;bool fell=false,landed=false;
        for(unsigned frame=0;frame<300 && !landed;++frame) {
            const int steps=clock.advance(frameTime(schedule,frame));if(!steps)continue;
            auto r=a.boss.update(&floor.query,{},physics(steps*FixedStep::kStep));
            fell|=r.falling;landed=fell && r.move.on_ground;
            CHECK(a.boss.feet().y>=0);CHECK(a.boss.verticalSpeed()>=-25);
        }
        CHECK(fell && landed && !a.boss.falling());CHECK(std::fabs(a.boss.feet().y)<.02f);
        const Vec3 at=a.boss.feet();a.boss.update(&floor.query,{},physics(1.f/30));
        CHECK(length(a.boss.feet()-at)<.02f);
        std::printf("boss fall landing schedule=%u feetY=%.7f\n",schedule,a.boss.feet().y);
    }
    for(float dt:{0.f,-1.f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity(),1.f}) {
        CHECK(a.boss.setPlacement({0,8,0},0));a.boss.update(&floor.query,{},physics(dt));
        CHECK(a.boss.feet().y==8 && a.boss.verticalSpeed()==0);
    }
    CHECK(a.boss.setPlacement({0,8,0},0));a.boss.update(&floor.query,{},physics(1.f/30));CHECK(a.boss.falling());
    CHECK(a.boss.setPlacement({0,0,0},0));CHECK(!a.boss.falling() && a.boss.verticalSpeed()==0);
    // Authored vertical root action is authoritative even with physics opted in.
    CHECK(a.boss.setPlacement({0,8,0},0));auto authored=physics(1.f/30);authored.follow_ground=false;authored.move.y=2;
    a.boss.update(&floor.query,{},authored);CHECK(a.boss.feet().y==10 && !a.boss.falling());
    // A missing query cannot consume gravity or manufacture a collision result.
    CHECK(a.boss.setPlacement({0,8,0},0));a.boss.update(nullptr,{},physics(1.f/30));CHECK(a.boss.feet().y==8);
    a.boss.update(&floor.query,{},physics(1.f/30));CHECK(a.boss.falling());a.boss.release();a.boss.release();
    CHECK(!a.boss.active() && !a.boss.falling() && a.boss.verticalSpeed()==0);
}
static void departure(CharacterData& data) {
    Terrain ledge;ledge.floor(8,0);ledge.floor(0);ledge.bind();Actor a(data);CHECK(a.boss.setPlacement({-4,8,0},0));
    bool fell=false,landed=false;
    for(unsigned n=0;n<400 && !landed;++n) {
        auto in=physics(1.f/60);if(!fell)in.move.x=.05f;
        const auto r=a.boss.update(&ledge.query,{},in);fell|=r.falling;landed=fell && r.move.on_ground;
    }
    CHECK(fell && landed);CHECK(a.boss.feet().x>1 && std::fabs(a.boss.feet().y)<.02f);
    // The side of a vertical wall must not become an invisible support surface.
    Terrain wall;wall.floor(0);wall.quad({0,0,-10},{0,0,10},{0,20,10},{0,20,-10});wall.bind();
    CHECK(a.boss.setPlacement({1.51f,8,0},0));fell=landed=false;
    for(unsigned n=0;n<240 && !landed;++n) {
        const auto r=a.boss.update(&wall.query,{},physics(1.f/60));fell|=r.falling;landed=fell && r.move.on_ground;
    }
    CHECK(fell && landed);CHECK(std::fabs(a.boss.feet().y)<.02f);
}
static void sourceLethal(CharacterData& data,const std::string& root) {
    CollisionData collision;CHECK(loadCollision((root+"/maps/m10_01_00_00/collision.dsc").c_str(),&collision)==LoadError::None);
    CollisionWorld world;CHECK(world.init(&collision));MapFallTriggers triggers;CHECK(triggers.bind(world,burg_source::kFallParts));
    CollisionQuery query;CHECK(query.init(&world));Actor a(data);
    const Vec3 hover(15.3295612f,15.2949772f,124.7906418f); // captured native failure, not an authored spawn
    GroundHit support;CHECK(!query.groundQuery(hover,.55f,1,1.5f,&support));
    for(unsigned schedule=0;schedule<7;++schedule) {
        CHECK(a.boss.setPlacement(hover,0));AsylumDemonController controller;SourceBossProfile p;
        p.hp=taurus_source::kHp;p.source_only=true;p.standby=9001;p.entrance=9061;
        CHECK(controller.configureSource(p));controller.reset();CHECK(controller.enterEncounter());CHECK(controller.resumeSourceEncounter());
        ProgressionState progression;progression.newGame();const auto before_rng=progression.snapshot().loot_rng;
        FixedStep clock;bool killed=false;unsigned death_starts=0;
        for(unsigned frame=0;frame<300 && !killed;++frame) {
            const int steps=clock.advance(frameTime(schedule,frame));if(!steps)continue;
            const Vec3 before=a.boss.feet();const auto result=a.boss.update(&query,{},physics(steps*FixedStep::kStep));
            const auto hit=triggers.crossing(before,a.boss.feet());
            if(hit.part<0){CHECK(controller.hp()==1215);CHECK(!progression.flag(11010901));continue;}
            CHECK(!std::strcmp(collision.parts[hit.part].name,"h7004B1") && hit.filter==15);
            killed=controller.killByEnvironment();CHECK(killed);CHECK(!controller.killByEnvironment());++death_starts;
            CHECK(controller.hp()==0 && controller.state()==AsylumDemonState::Dying);
            CHECK(progression.souls()==0 && progression.snapshot().loot_rng==before_rng);CHECK(!progression.flag(11010901));
            CHECK(a.boss.playClip(2200,false,0));a.boss.setHittable(false);
            std::printf("source lethal fall schedule=%u part=%s filter=%u fromY=%.7f toY=%.7f velocity=%.7f\n",
                schedule,collision.parts[hit.part].name,unsigned(hit.filter),before.y,a.boss.feet().y,a.boss.verticalSpeed());
            CHECK(result.falling);
        }
        CHECK(killed && death_starts==1);
        AsylumDemonInput in;in.dt=1.f/60;
        bool victory=false;
        for(unsigned tick=0;tick<1200 && !victory;++tick) {
            const auto clip=a.boss.clipState();in.clip_id=clip.anim_id;in.clip_time=clip.time;in.clip_finished=clip.finished;
            const auto cmd=controller.update(in);victory=cmd.victory;
            if(!victory)CHECK(!progression.flag(11010901));
            if(cmd.play_clip)CHECK(a.boss.playClip(cmd.clip_id,cmd.loop,0));
            a.anim.update(in.dt);a.anim.evaluate();
        }
        CHECK(victory);CHECK(!controller.update(in).victory);
        CHECK(finishTaurusEncounter(progression,a.boss.feet()));CHECK(progression.souls()==3000 && progression.flag(11010901));
        CHECK(!finishTaurusEncounter(progression,a.boss.feet()));CHECK(progression.souls()==3000);
        AsylumSaveData save;save.progression=progression.snapshot();uint8_t bytes[16384];
        const auto n=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));CHECK(n>0);AsylumSaveData decoded;
        CHECK(AsylumSaveCodec::decode(bytes,n,&decoded));ProgressionState restored;CHECK(restored.restore(decoded.progression));
        CHECK(restored.flag(11010901) && restored.souls()==3000);CHECK(!finishTaurusEncounter(restored,a.boss.feet()));
        controller.reset(restored.flag(11010901));CHECK(controller.state()==AsylumDemonState::Defeated && !controller.killByEnvironment());
    }
    a.boss.release();query.shutdown();world.shutdown();freeCollision(&collision);
}
int main(int argc,char** argv) {
    if(argc!=2)return 2;CharacterData boss;
    CHECK(loadCharacter((std::string(argv[1])+"/maps/m10_01_00_00/chars/c2250/c2250.dsa").c_str(),&boss)==LoadError::None);
    if(!boss.combat)return 3;
    basic(boss);departure(boss);sourceLethal(boss,argv[1]);freeCharacter(&boss);
    std::printf("Boss fall: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
