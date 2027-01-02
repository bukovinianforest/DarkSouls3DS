#include "gameplay/character/player_items.h"
#include "gameplay/testing/recovery_input_test.h"
#include "gameplay/testing/route_resume_test.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>
#include <unistd.h>
#include "engine/assets/scene_file.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "engine/anim/character.h"
#include "engine/nav/ladders.h"
#include "engine/nav/navmesh.h"
#include "engine/platform/async_writer.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/character/animation_state.h"
#include "gameplay/combat/npc_attack.h"
#include "gameplay/camera/target_lock.h"
#include "gameplay/camera/third_person_camera.h"
#include "gameplay/core/fixed_step.h"
#include "gameplay/core/gameplay_trace.h"
#include "gameplay/boss/asylum_demon_controller.h"
#include "gameplay/boss/boss_source_tables.h"
#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/asylum_events.h"
#include "gameplay/progression/oscar_controller.h"
#include "gameplay/progression/oscar_dialogue.h"
#include "gameplay/progression/asylum_door_action.h"
#include "gameplay/progression/parish_passage_ambush.h"
#include "gameplay/boss/bell_gargoyle_source_tables.h"

using namespace ds;
using namespace ds::gameplay;
static int checks = 0, failures = 0;
static bool g_engine_api = false;  // run the scenarios through EngineWorldCollision (CollisionQuery)
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; fprintf(stderr, "%s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

struct TestWorld {
    std::vector<float> vertices;
    std::vector<dsf::CollTriangle> triangles;
    std::vector<uint32_t> indices;
    uint32_t offsets[2]{};
    dsf::CollisionInfo info{};
    CollisionData data;
    CollisionWorld engine;
    StaticWorldCollision collision;
    CollisionQuery query;
    EngineWorldCollision engine_collision;
    ~TestWorld() { engine.shutdown(); }
    const WorldCollision* col() const { return g_engine_api ? static_cast<const WorldCollision*>(&engine_collision) : &collision; }
    void quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d) {
        uint32_t n = uint32_t(vertices.size() / 3);
        for (Vec3 p : {a,b,c,d}) { vertices.push_back(p.x); vertices.push_back(p.y); vertices.push_back(p.z); }
        triangles.push_back({{n,n+1,n+2},0,0,1});
        triangles.push_back({{n,n+2,n+3},0,0,1});
    }
    void floor(float y=0, float zmin=-90, float zmax=90) {
        quad({-90,y,zmin},{-90,y,zmax},{90,y,zmax},{90,y,zmin});
    }
    void wall(float z, float lo=0, float hi=4) {
        quad({-10,lo,z},{10,lo,z},{10,hi,z},{-10,hi,z});
    }
    void bind() {
        info.grid_origin[0]=info.grid_origin[1]=-100;
        info.grid_cell=200; info.grid_nx=info.grid_nz=1;
        for (uint32_t i=0;i<triangles.size();i++) indices.push_back(i);
        offsets[1]=uint32_t(indices.size());
        data.info=&info; data.vertices=vertices.data(); data.vertex_count=uint32_t(vertices.size()/3);
        data.triangles=triangles.data(); data.triangle_count=uint32_t(triangles.size());
        data.grid_indices=indices.data(); data.grid_index_count=uint32_t(indices.size()); data.grid_offsets=offsets;
        CHECK(engine.init(&data)); CHECK(collision.bind(&engine));
        CHECK(query.init(&engine)); CHECK(engine_collision.bind(&query));
    }
};

static void movement() {
    TestWorld w; w.floor(); w.wall(-4); w.bind();
    CharacterController p; p.setStart({0,0,0},0,w.col());
    CHECK(p.grounded());
    PlayerInput in; in.move_z=1;
    for(int i=0;i<60;i++) p.update(in,0,FixedStep::kStep,w.col());
    CHECK(std::fabs(p.position().z+2.2f)<0.02f); CHECK(p.moving());
    for(int i=0;i<240;i++) p.update(in,0,FixedStep::kStep,w.col());
    CHECK(p.position().z > -4+p.settings().radius-0.002f);
    CHECK(std::fabs(p.position().y)<0.02f); CHECK(p.grounded()); CHECK(!p.moving());
    p.setStart({0,0,0},0,w.col());
    p.update(in,0,10,w.col()); CHECK(p.position().z > -0.1f);
    in.move_x=in.move_z=1;
    p.setStart({0,0,0},0,w.col());
    for(int i=0;i<30;i++) p.update(in,0,FixedStep::kStep,w.col());
    CHECK(std::fabs(length(p.position())-1.1f)<0.02f);
    p.setStart({0,8,0},0,w.col()); CHECK(!p.grounded());
    for(int i=0;i<240;i++) p.update({},0,FixedStep::kStep,w.col());
    CHECK(p.grounded()); CHECK(std::fabs(p.position().y)<0.02f);
    in.move_x=std::numeric_limits<float>::quiet_NaN(); in.move_z=0;
    p.update(in,0,FixedStep::kStep,w.col()); CHECK(std::isfinite(p.position().x));
    Vec3 before=p.position(); p.update(in,0,std::numeric_limits<float>::infinity(),w.col());
    CHECK(length(p.position()-before)<1e-5f);
}

static void capsule_and_stairs() {
    // A thin beam intersects the middle of the capsule, between the two end spheres.
    TestWorld beam; beam.floor(); beam.wall(-1,0.8f,0.82f); beam.bind();
    Vec3 p(0,0,-0.9f); CHECK(beam.col()->resolveCapsule(&p,0.32f,1.65f)>0);
    CHECK(p.z>=-0.681f);
    TestWorld w; w.floor(); w.floor(0.3f,-5,-1); w.wall(-1,0,0.3f); w.wall(-3,0.3f,1.1f); w.bind();
    CharacterController player; player.setStart({0,0,0},0,w.col());
    PlayerInput in; in.move_z=1;
    for(int i=0;i<65;i++) player.update(in,0,FixedStep::kStep,w.col());
    CHECK(player.position().z < -1.2f); CHECK(std::fabs(player.position().y-0.3f)<0.02f);
    for(int i=0;i<120;i++) player.update(in,0,FixedStep::kStep,w.col());
    CHECK(player.position().z > -3+player.settings().radius-0.01f);
    TestWorld edge; edge.floor(0,-1,3); edge.bind();
    player.setStart({0,0,0},0,edge.col());
    for(int i=0;i<100;i++) player.update(in,0,FixedStep::kStep,edge.col());
    CHECK(!player.grounded()); CHECK(player.position().y < -1);
}

// Stairs of the kind found in the asylum: risers 0.13-0.18 m, treads 0.33 m (corridor) and 0.2 m
// (cell exit, shallower than the capsule radius). Walking climbs both, walking back down descends.
static void stairs_flight(float rise, float tread, int steps) {
    TestWorld w;
    w.floor(0, 0, 90);                                      // lower floor, z >= 0
    for (int k = 0; k < steps; k++) {
        float y = rise * float(k + 1), z0 = -tread * float(k), z1 = z0 - tread;
        w.quad({-10, y - rise, z0}, {10, y - rise, z0}, {10, y, z0}, {-10, y, z0});  // riser facing +z
        if (k + 1 < steps) w.quad({-10, y, z1}, {-10, y, z0}, {10, y, z0}, {10, y, z1});
        else w.quad({-10, y, -90}, {-10, y, z0}, {10, y, z0}, {10, y, -90});           // landing
    }
    w.bind();
    const float top = rise * float(steps), top_z = -tread * float(steps - 1);
    CharacterController p; p.setStart({0, 0, 1.0f}, 0, w.col());
    PlayerInput in; in.move_z = 1;
    int frames = 0;
    for (; frames < 600 && p.position().z > top_z - 1.0f; frames++) p.update(in, 0, FixedStep::kStep, w.col());
    CHECK(p.position().z <= top_z - 1.0f);                  // reached the landing
    CHECK(std::fabs(p.position().y - top) < 0.02f); CHECK(p.grounded());
    CHECK(frames < 60 * 4);                                 // without stalls (walk 2.2 m/s)
    in.move_z = -1;
    for (int i = 0; i < 240 && p.position().z < 0.8f; i++) p.update(in, 0, FixedStep::kStep, w.col());
    for (int i = 0; i < 30; i++) p.update(in, 0, FixedStep::kStep, w.col());
    CHECK(p.position().z > 0.8f); CHECK(std::fabs(p.position().y) < 0.02f); CHECK(p.grounded());
}

// Evades driven by recorded clip motion: a backstep (motion backwards in the model frame) and two
// sidesteps, like the Hollow's 701 / 702 / 703. Distance profile: smooth over the first 0.8 s of a
// 1.6 s clip, 2.4 m in all.
static CharacterController::EvadeClip evadeClip(uint32_t id, float direction) {
    CharacterController::EvadeClip c;
    c.clip_id = id;
    c.duration = 1.6f;
    c.direction = direction;
    c.count = 49;
    for (int i = 0; i < c.count; i++) {
        float t = 1.6f * float(i) / float(c.count - 1), u = std::fmin(1.0f, t / 0.8f);
        c.distance[i] = 2.4f * u * u * (3 - 2 * u);
    }
    return c;
}

static void evades() {
    TestWorld w; w.floor(); w.wall(-12); w.bind();
    const float pi = 3.14159265f;
    CharacterController::EvadeClip clips[3] = {evadeClip(701, pi), evadeClip(702, pi / 2), evadeClip(703, -pi / 2)};
    auto fresh = [&](float yaw) {
        CharacterController p; p.setStart({0, 0, 0}, yaw, w.col());
        CHECK(p.setEvadeClips(clips, 3) == 3);
        return p;
    };
    // no input: backstep, facing kept, 2.4 m backwards, the clip at its natural speed
    CharacterController p = fresh(0);
    PlayerInput roll; roll.roll = true;
    p.update(roll, 0, FixedStep::kStep, w.col());
    CHECK(p.state() == CharacterState::Rolling && p.evadeClipId() == 701 && std::fabs(p.yaw()) < 1e-5f);
    for (int i = 0; i < 30; i++) p.update({}, 0, FixedStep::kStep, w.col());
    CHECK(std::fabs(p.evadeClipTime() - 0.5f / 1.6f) < 0.02f);
    const float u = 0.5f / 0.8f;                             // the profile at 0.5 s
    CHECK(std::fabs(p.position().z - 2.4f * u * u * (3 - 2 * u)) < 0.03f);
    for (int i = 0; i < 40; i++) p.update({}, 0, FixedStep::kStep, w.col());
    CHECK(p.state() == CharacterState::Rolling);              // no input: the clip runs to its end
    CHECK(std::fabs(p.position().z - 2.4f) < 0.02f && std::fabs(p.position().x) < 1e-4f);
    for (int i = 0; i < 40; i++) p.update({}, 0, FixedStep::kStep, w.col());
    CHECK(p.state() == CharacterState::Idle && std::fabs(p.position().z - 2.4f) < 0.02f);
    // sideways input: a sidestep without turning, along the input
    p = fresh(0);
    PlayerInput side; side.move_x = 1; side.roll = true;
    p.update(side, 0, FixedStep::kStep, w.col());
    CHECK(p.evadeClipId() == 702 || p.evadeClipId() == 703);
    CHECK(std::fabs(std::remainder(p.yaw(), 2 * pi)) < 1e-4f);
    side.roll = false;
    for (int i = 0; i < 60; i++) p.update(side, 0, FixedStep::kStep, w.col());
    Vec3 right = cross(forwardFromAngles(0, 0), Vec3(0, 1, 0));
    CHECK(dot(p.position(), right) > 2.3f && std::fabs(p.position().z) < 0.02f);
    // input still held after the motion: the evade ends early, the character walks on
    for (int i = 0; i < 6; i++) p.update(side, 0, FixedStep::kStep, w.col());
    CHECK(p.state() == CharacterState::Moving);
    // forward input: no forward clip, the smallest turn is a quarter turn into a sidestep; it still
    // travels along the input
    p = fresh(0);
    PlayerInput ahead; ahead.move_z = 1; ahead.roll = true;
    p.update(ahead, 0, FixedStep::kStep, w.col());
    CHECK(p.evadeClipId() == 702 || p.evadeClipId() == 703);
    CHECK(std::fabs(std::fabs(std::remainder(p.yaw(), 2 * pi)) - pi / 2) < 1e-4f);
    for (int i = 0; i < 50; i++) p.update({}, 0, FixedStep::kStep, w.col());
    CHECK(std::fabs(p.position().z + 2.4f) < 0.05f && std::fabs(p.position().x) < 0.02f);
    // a wall stops the evade (collision, not the recorded motion, has the last word)
    p = fresh(pi);  // facing +z: a backstep goes towards -z, into the wall at z = -12
    p.setStart({0, 0, -10.5f}, pi, w.col());
    p.update(roll, 0, FixedStep::kStep, w.col());
    for (int i = 0; i < 100; i++) p.update({}, 0, FixedStep::kStep, w.col());
    CHECK(p.position().z > -12 + p.settings().radius - 0.01f && p.position().z < -11.0f);
    // clips without motion are refused, and the legacy roll comes back
    CharacterController::EvadeClip flat = evadeClip(704, 0);
    for (float& d : flat.distance) d = 0;
    CharacterController q; q.setStart({0, 0, 0}, 0, w.col());
    CHECK(q.setEvadeClips(&flat, 1) == 0);
    q.update(roll, 0, FixedStep::kStep, w.col());
    CHECK(q.evadeClipId() == 0 && q.state() == CharacterState::Rolling);
}

// Running carries on down stairs (risers up to 0.21 m, as at the top of the asylum's corridor
// staircase) without leaving the ground, and through a fall off a ledge without turning into walking.
static void running_down() {
    TestWorld w;
    w.floor(0, 0, 90);                                          // upper floor, z >= 0
    const float rise = 0.21f, tread = 0.33f;
    for (int k = 0; k < 8; k++) {                               // steps down towards -z
        float y = -rise * float(k + 1), z0 = -tread * float(k), z1 = z0 - tread;
        w.quad({-10, y + rise, z0}, {-10, y, z0}, {10, y, z0}, {10, y + rise, z0});  // riser facing -z
        if (k < 7) w.quad({-10, y, z1}, {-10, y, z0}, {10, y, z0}, {10, y, z1});
        else w.quad({-10, y, -60}, {-10, y, z0}, {10, y, z0}, {10, y, -60});        // lower landing
    }
    w.floor(-12, -90, -61);                                     // far below: a ledge at z = -60
    w.bind();
    CharacterController p; p.setStart({0, 0, 2.0f}, 0, w.col());
    PlayerInput in; in.move_z = 1; in.run = true;
    int switches = 0, airborne = 0;
    for (int i = 0; i < 90; i++) {
        CharacterState before = p.state();
        p.update(in, 0, FixedStep::kStep, w.col());
        switches += before == CharacterState::Running && p.state() != CharacterState::Running;
        airborne += !p.grounded();
    }
    CHECK(p.position().z < -3.0f && std::fabs(p.position().y + 8 * rise) < 0.02f);  // on the lower landing
    CHECK(switches == 0 && airborne == 0 && p.state() == CharacterState::Running);
    // off the ledge at z = -60: still running while falling, lands and runs on
    p.setStart({0, -8 * rise, -58.0f}, 0, w.col());
    for (int i = 0; i < 12; i++) p.update(in, 0, FixedStep::kStep, w.col());
    CHECK(p.state() == CharacterState::Running);
    bool fell = false;
    for (int i = 0; i < 180; i++) {
        p.update(in, 0, FixedStep::kStep, w.col());
        fell |= !p.grounded();
        CHECK(p.state() == CharacterState::Running);
    }
    CHECK(fell && p.grounded() && std::fabs(p.position().y + 12) < 0.02f);
}

// Running jump: only from a run (or within the window after one), ballistic with the run's speed,
// stopped by a ceiling, costs stamina, and the run continues after landing.
static void jumping() {
    TestWorld w; w.floor(); w.bind();
    CharacterController p; p.setStart({0, 0, 0}, 0, w.col());
    PlayerInput run; run.move_z = 1; run.run = true;
    for (int i = 0; i < 30; i++) p.update(run, 0, FixedStep::kStep, w.col());
    CHECK(p.state() == CharacterState::Running);
    const float z0 = p.position().z, st0 = p.stamina();
    PlayerInput jump = run; jump.jump = true;
    p.update(jump, 0, FixedStep::kStep, w.col());
    CHECK(p.state() == CharacterState::Jumping && !p.grounded() && std::fabs(p.stamina() - (st0 - 15)) < 0.5f);
    float top = 0;
    int frames = 1;
    while (p.state() == CharacterState::Jumping && frames < 120) {
        p.update(run, 0, FixedStep::kStep, w.col());
        top = std::fmax(top, p.position().y);
        frames++;
    }
    const float air = float(frames) / 60.0f, dist = z0 - p.position().z;
    CHECK(top > 0.5f && top < 0.7f);                         // about 0.6 m
    CHECK(air > 0.45f && air < 0.6f && dist > 2.0f && dist < 2.8f);
    CHECK(p.grounded() && std::fabs(p.position().y) < 0.02f);
    p.update(run, 0, FixedStep::kStep, w.col());
    CHECK(p.state() == CharacterState::Running);             // B still held: running on
    // no jump from standing or walking...
    p.setStart({0, 0, 0}, 0, w.col());
    PlayerInput stand; stand.jump = true;
    p.update(stand, 0, FixedStep::kStep, w.col());
    CHECK(p.state() != CharacterState::Jumping);
    PlayerInput walk; walk.move_z = 1;
    for (int i = 0; i < 20; i++) p.update(walk, 0, FixedStep::kStep, w.col());
    walk.jump = true;
    p.update(walk, 0, FixedStep::kStep, w.col());
    CHECK(p.state() != CharacterState::Jumping);
    // ...but within the window after a run (B released, pressed again)
    p.setStart({0, 0, 0}, 0, w.col());
    for (int i = 0; i < 30; i++) p.update(run, 0, FixedStep::kStep, w.col());
    for (int i = 0; i < 10; i++) p.update(walk, 0, FixedStep::kStep, w.col());  // 0.17 s without run
    p.update(jump, 0, FixedStep::kStep, w.col());
    CHECK(p.state() == CharacterState::Jumping);
    p.setStart({0, 0, 0}, 0, w.col());
    for (int i = 0; i < 30; i++) p.update(run, 0, FixedStep::kStep, w.col());
    PlayerInput walk2; walk2.move_z = 1;
    for (int i = 0; i < 30; i++) p.update(walk2, 0, FixedStep::kStep, w.col());  // 0.5 s: too late
    p.update(jump, 0, FixedStep::kStep, w.col());
    CHECK(p.state() != CharacterState::Jumping);
    // a ceiling 2.0 m up stops the rise (the capsule is 1.65 m tall)
    TestWorld low; low.floor(); low.quad({-90, 2.0f, -90}, {90, 2.0f, -90}, {90, 2.0f, 90}, {-90, 2.0f, 90}); low.bind();
    CharacterController c; c.setStart({0, 0, 0}, 0, low.col());
    for (int i = 0; i < 30; i++) c.update(run, 0, FixedStep::kStep, low.col());
    c.update(jump, 0, FixedStep::kStep, low.col());
    float ctop = 0;
    for (int i = 0; i < 90 && c.state() == CharacterState::Jumping; i++) {
        c.update(run, 0, FixedStep::kStep, low.col());
        ctop = std::fmax(ctop, c.position().y);
    }
    CHECK(ctop < 2.0f - 1.65f + 0.01f && c.grounded());
    // not enough stamina: no jump
    CharacterController t; t.setStart({0, 0, 0}, 0, w.col());
    for (int i = 0; i < 295; i++) t.update(run, 0, FixedStep::kStep, w.col());  // ~5 s of running empties it
    t.update(jump, 0, FixedStep::kStep, w.col());
    CHECK(t.stamina() < 15 && t.state() != CharacterState::Jumping);
}

static void clock_and_stamina() {
    TestWorld w; w.floor(); w.bind();
    float positions[3]{};
    int fps[3]={20,30,60};
    for(int k=0;k<3;k++) {
        CharacterController p; p.setStart({0,0,0},0,w.col());
        FixedStep clock; PlayerInput in; in.move_z=1;
        for(int f=0;f<fps[k]*2;f++) for(int n=clock.advance(1.0/fps[k]);n>0;n--)
            p.update(in,0,FixedStep::kStep,w.col());
        positions[k]=p.position().z;
    }
    CHECK(std::fabs(positions[0]-positions[1])<1e-5f); CHECK(std::fabs(positions[0]-positions[2])<1e-5f);
    FixedStep clock; CHECK(clock.advance(1)==4); CHECK(clock.droppedSeconds()>0.9);
    CHECK(clock.advance(0)==0); CHECK(clock.advance(std::numeric_limits<double>::quiet_NaN())==0);
    CharacterController p; p.setStart({0,0,0},0,w.col());
    PlayerInput in; in.move_z=1; in.run=true;
    for(int i=0;i<120;i++) p.update(in,0,FixedStep::kStep,w.col());
    CHECK(p.stamina()<61 && p.stamina()>59); CHECK(p.running());
    for(int i=0;i<600;i++) p.update({},0,FixedStep::kStep,w.col());
    CHECK(p.stamina()==100); CHECK(p.state()==CharacterState::Idle);
    in={}; in.roll=true;
    p.update(in,0,FixedStep::kStep,w.col()); CHECK(p.state()==CharacterState::Rolling);
    CHECK(std::fabs(p.stamina()-75)<0.01f);
    for(int i=0;i<10;i++) p.update({},0,FixedStep::kStep,w.col());
    CHECK(p.invulnerable()); CHECK(!p.damage(25)); CHECK(p.health()==100);
    for(int i=0;i<40;i++) p.update({},0,FixedStep::kStep,w.col());
    CHECK(p.state()==CharacterState::Idle); CHECK(p.damage(25)); CHECK(p.health()==75);
    CHECK(p.state()==CharacterState::Staggered); CHECK(p.damage(200)); CHECK(p.state()==CharacterState::Dead);
    Vec3 before=p.position(); in.move_z=1;
    for(int i=0;i<60;i++) p.update(in,0,FixedStep::kStep,w.col());
    CHECK(length(p.position()-before)<0.01f);
}

static void camera() {
    TestWorld w; w.floor(); w.wall(-4); w.bind();
    ThirdPersonCamera c; Vec3 feet(0,0,-2);
    c.reset(feet,3.14159265f,w.col()); CHECK(c.position().z>-4);
    CHECK(length(c.focus()-(feet+Vec3(0,c.settings().height,0)))<1e-5f);
    OrbitInput input; input.turn=1;
    for(int i=0;i<240;i++) {
        feet.x=0.5f*std::sin(float(i)*0.02f);
        c.update(feet,input,1.0f/60,w.col());
        CHECK(dot(normalize(c.focus()-c.position()),forwardFromAngles(c.yaw(),c.pitch()))>0.999f);
        CHECK(length(c.focus()-(feet+Vec3(0,c.settings().height,0)))<0.2f);  // trails the feet a little
        CHECK(c.position().z>-4);
    }
    c.reset({0,0,-3.9f},3.14159265f,w.col());
    CHECK(c.position().z>=-3.91f); // do not enforce a minimum distance THROUGH an obstructing wall
}

static void real_map(const std::string& path) {
    SceneData s; if(loadScene((path+"/scene.dsm").c_str(),&s)!=LoadError::None) {
        printf("real map: skipped (assets absent)\n"); return;
    }
    CollisionData data; CHECK(loadCollision((path+"/collision.dsc").c_str(),&data)==LoadError::None);
    CollisionWorld engine; CHECK(engine.init(&data)); StaticWorldCollision legacy; CHECK(legacy.bind(&engine));
    CollisionBvh bvh; CollisionQuery query; CollisionQueryConfig cfg;
    if (loadCollisionBvh((path+"/collision.bvh").c_str(),data,&bvh)==LoadError::None) cfg.bvh=&bvh;
    CHECK(query.init(&engine,cfg)); EngineWorldCollision api; CHECK(api.bind(&query));
    const WorldCollision& w = g_engine_api ? static_cast<const WorldCollision&>(api) : legacy;
    for(int direction=0;direction<8;direction++) {
        CharacterController player; player.setStart(vec3(s.info->start_pos)-Vec3(0,1.7f,0),s.info->start_yaw,&w);
        CHECK(player.grounded()); PlayerInput in; in.move_z=1;
        for(int i=0;i<60;i++) {
            player.update(in,direction*0.78539816f,FixedStep::kStep,&w);
            CHECK(std::isfinite(player.position().y));
            Vec3 checked=player.position(); w.resolveCapsule(&checked,player.settings().radius,player.settings().height);
            CHECK(length(checked-player.position())<0.03f);
        }
    }
    query.shutdown(); engine.shutdown(); if (cfg.bvh) freeCollisionBvh(&bvh); freeCollision(&data); freeScene(&s);
    printf("real HKX (%s): eight movement directions at MSB player start checked\n", g_engine_api ? "engine API" : "legacy grid");
}

// Regression for the source-intact breakable slab in the Asylum boss arena. The map HKX has a
// lower surface about 15 m below the encounter floor; MSB object 1811200 (o8510_0000) supplies the
// intact upper surface and EMEVD 11810220 later disables it during the return-to-Asylum collapse.
static void real_asylum_floor(const std::string& path) {
    CollisionData data;
    if (loadCollision((path + "/collision.dsc").c_str(), &data) != LoadError::None) {
        printf("Asylum floor: skipped (gameplay collision absent)\n");
        return;
    }
    uint32_t floor_part = data.part_count, collapse_support_part = data.part_count;
    for (uint32_t p = 0; p < data.part_count; p++) {
        if (!strcmp(data.parts[p].name, "o8510_0000")) floor_part = p;
        if (!strcmp(data.parts[p].name, "o8511_0000")) collapse_support_part = p;
    }
    if (floor_part == data.part_count || collapse_support_part == data.part_count) {
        printf("Asylum floor: skipped (assets predate intact o8510_0000 collision)\n");
        freeCollision(&data);
        return;
    }
    CollisionWorld world;
    CHECK(world.init(&data));
    CollisionBvh bvh;
    CollisionQueryConfig cfg;
    if (loadCollisionBvh((path + "/collision.bvh").c_str(), data, &bvh) == LoadError::None) {
        cfg.broad_phase = CollisionBroadPhase::Bvh;
        cfg.bvh = &bvh;
    } else {
        cfg.broad_phase = CollisionBroadPhase::FileGrid;
    }
    // Independent exact reference: test every walkable triangle in the current collision buffer.
    auto brute_ground = [&](const Vec3& pos, float up, float down, float* y_out, uint32_t* tri_out) {
        bool found = false;
        float best = -std::numeric_limits<float>::infinity();
        for (uint32_t i = 0; i < data.triangle_count; i++) {
            const dsf::CollTriangle& t = data.triangles[i];
            if (!(t.flags & 1)) continue;
            const Vec3 a = vec3(data.vertices + 3 * t.v[0]);
            const Vec3 b = vec3(data.vertices + 3 * t.v[1]);
            const Vec3 c = vec3(data.vertices + 3 * t.v[2]);
            const float den = (b.z - c.z) * (a.x - c.x) + (c.x - b.x) * (a.z - c.z);
            if (std::fabs(den) < 1e-8f) continue;
            const float u = ((b.z - c.z) * (pos.x - c.x) + (c.x - b.x) * (pos.z - c.z)) / den;
            const float v = ((c.z - a.z) * (pos.x - c.x) + (a.x - c.x) * (pos.z - c.z)) / den;
            const float w = 1.0f - u - v;
            if (u < -1e-6f || v < -1e-6f || w < -1e-6f) continue;
            const float y = u * a.y + v * b.y + w * c.y;
            if (y > pos.y + up || y < pos.y - down || y <= best) continue;
            found = true;
            best = y;
            if (tri_out) *tri_out = i;
        }
        if (found && y_out) *y_out = best;
        return found;
    };

    const Vec3 probe(3.1f, 198.5f, 23.0f); // runtime mirror of the EMEVD battle-region center
    float reference_y = 0;
    uint32_t reference_tri = 0;
    CHECK(brute_ground(probe, 0, 2, &reference_y, &reference_tri));
    CHECK(data.triangles[reference_tri].part == floor_part);
    CHECK(reference_y > 197.5f && reference_y < 197.9f);

    CollisionBroadPhase phases[3] = {CollisionBroadPhase::FileGrid, CollisionBroadPhase::Grid,
                                     cfg.broad_phase == CollisionBroadPhase::Bvh ? CollisionBroadPhase::Bvh
                                                                                 : CollisionBroadPhase::FileGrid};
    for (int i = 0; i < 3; i++) {
        CollisionQueryConfig phase;
        phase.broad_phase = phases[i];
        phase.grid_cell = 2.0f;
        phase.bvh = phases[i] == CollisionBroadPhase::Bvh ? cfg.bvh : nullptr;
        CollisionQuery q;
        CHECK(q.init(&world, phase));
        GroundHit hit;
        CHECK(q.groundQuery(probe, 0, 2, 0, &hit));
        CHECK(hit.surface.part == floor_part && std::fabs(hit.height - reference_y) < 0.03f);
    }

    // The dev arena used region-center Y=197.0 as feet, below the intact floor. Raising only this
    // diagnostic spawn to the source-backed slab height must give the CharacterController ground.
    CollisionQueryConfig controller_cfg;
    controller_cfg.broad_phase = cfg.broad_phase;
    controller_cfg.bvh = cfg.bvh;
    CollisionQuery controller_query;
    CHECK(controller_query.init(&world, controller_cfg));
    EngineWorldCollision api;
    CHECK(api.bind(&controller_query));
    StaticWorldCollision legacy;
    CHECK(legacy.bind(&world));
    const WorldCollision& collision = g_engine_api ? static_cast<const WorldCollision&>(api)
                                                    : static_cast<const WorldCollision&>(legacy);
    CharacterController old_region_center;
    old_region_center.setStart(Vec3(3.1f, 197.0f, 23.0f), 0, &collision);
    CHECK(!old_region_center.grounded());
    CharacterController player;
    player.setStart(Vec3(3.1f, 198.0f, 23.0f), 0, &collision);
    CHECK(player.grounded() && std::fabs(player.position().y - reference_y) < 0.03f);
    PlayerInput input; input.move_x = 1;
    for (int i = 0; i < 30; i++) player.update(input, 0, FixedStep::kStep, &collision);
    CHECK(player.grounded() && player.position().y > 197.4f);

    // Model EMEVD 11810220: replace/destroy object 1811200 and disable object 1811202.
    player.setStart(Vec3(3.1f, 198.0f, 23.0f), 0, &collision);
    CHECK(player.grounded());
    CHECK(world.setPartEnabled(floor_part, false));
    CHECK(!world.partEnabled(floor_part));
    CHECK(world.setPartEnabled(collapse_support_part, false));
    CHECK(!world.partEnabled(collapse_support_part));
    for (int i = 0; i < 120; i++) player.update({}, 0, FixedStep::kStep, &collision);
    CHECK(player.grounded() && player.position().y < 185.0f);
    float collapsed_y = 0;
    CHECK(brute_ground(probe, 0, 20, &collapsed_y, nullptr));
    CHECK(collapsed_y < 190.0f);
    for (int i = 0; i < 3; i++) {
        CollisionQueryConfig phase;
        phase.broad_phase = phases[i];
        phase.grid_cell = 2.0f;
        phase.bvh = phases[i] == CollisionBroadPhase::Bvh ? cfg.bvh : nullptr;
        CollisionQuery q;
        CHECK(q.init(&world, phase));
        GroundHit hit;
        CHECK(q.groundQuery(Vec3(probe.x, 198.5f, probe.z), 0, 20, 0, &hit));
        CHECK(std::fabs(hit.height - collapsed_y) < 0.03f && hit.surface.part != floor_part);
    }
    printf("Asylum floor (%s): intact object 1811200 supports arena at %.3f; after source event disables 1811200/1811202, lower ground %.3f\n",
           g_engine_api ? "engine API" : "legacy grid", reference_y, collapsed_y);
    world.setPartEnabled(floor_part, true);
    if (cfg.bvh) freeCollisionBvh(&bvh);
    world.shutdown();
    freeCollision(&data);
}

// The original invisible o8952 physics box blocks the CP1 passage until ActionButton 11810090.
static void real_asylum_cp1_barrier(const std::string& path) {
    CollisionData data;
    if (loadCollision((path + "/collision.dsc").c_str(), &data) != LoadError::None) return;
    uint32_t barrier = data.part_count;
    for (uint32_t p = 0; p < data.part_count; ++p)
        if (!strcmp(data.parts[p].name, "o8952_0000")) barrier = p;
    if (barrier == data.part_count) {
        printf("Asylum CP1: skipped (assets predate source barrier collision)\n");
        freeCollision(&data);
        return;
    }
    CollisionWorld world;
    CHECK(world.init(&data));
    const Vec3 start(6.2f, 203.0f, -19.63f);
    RayHit hit;
    CHECK(world.raycast(start, Vec3(-1, 0, 0), 1.5f, &hit) && hit.part == barrier);
    CHECK(world.setPartEnabled(barrier, false));
    CHECK(!world.partEnabled(barrier));
    CHECK(!world.raycast(start, Vec3(-1, 0, 0), 1.5f, &hit) || hit.part != barrier);
    printf("Asylum CP1: source barrier blocks approach and switches off after flag 11810090\n");
    world.shutdown();
    freeCollision(&data);
}

// Regression for the rubble opening after EMEVD 11810201 disables o8521_0000. The adjacent
// h0013B1 map collision is intentionally retained; a capsule-foot ray used to snap back to the lower
// floor while its leading capsule overlapped the walkable rubble slope, leaving the player wedged.
static void real_asylum_rubble(const std::string& path) {
    CollisionData data;
    if (loadCollision((path + "/collision.dsc").c_str(), &data) != LoadError::None) {
        printf("Asylum rubble: skipped (gameplay collision absent)\n");
        return;
    }
    uint32_t wall_part = data.part_count;
    uint32_t rubble_part = data.part_count;
    for (uint32_t p = 0; p < data.part_count; ++p) {
        if (!strcmp(data.parts[p].name, "o8521_0000")) wall_part = p;
        if (!strcmp(data.parts[p].name, "h0013B1")) rubble_part = p;
    }
    if (wall_part == data.part_count || rubble_part == data.part_count) {
        printf("Asylum rubble: skipped (assets lack breakable wall or h0013B1 collision)\n");
        freeCollision(&data);
        return;
    }
    CollisionWorld world;
    CHECK(world.init(&data));
    CollisionBvh bvh;
    CollisionQueryConfig cfg;
    if (loadCollisionBvh((path + "/collision.bvh").c_str(), data, &bvh) == LoadError::None) {
        cfg.broad_phase = CollisionBroadPhase::Bvh;
        cfg.bvh = &bvh;
    } else {
        cfg.broad_phase = CollisionBroadPhase::FileGrid;
    }
    CollisionQuery query;
    CHECK(query.init(&world, cfg));
    EngineWorldCollision api;
    CHECK(api.bind(&query));
    StaticWorldCollision legacy;
    CHECK(legacy.bind(&world));
    const WorldCollision& collision = g_engine_api ? static_cast<const WorldCollision&>(api)
                                                    : static_cast<const WorldCollision&>(legacy);
    const Vec3 approach(-9.25f, 202.0f, -15.0f); // tested lane immediately before the source wall bounds
    SurfaceHit ground;
    CHECK(collision.ground(approach, 2.0f, &ground) && ground.normal.y >= 0.65f);

    CharacterController blocked;
    blocked.setStart(Vec3(approach.x, ground.point.y, approach.z), 0, &collision);
    CHECK(blocked.grounded());
    PlayerInput forward;
    forward.move_z = 1.0f;
    for (int i = 0; i < 90; ++i) blocked.update(forward, 0, FixedStep::kStep, &collision);
    CHECK(world.partEnabled(wall_part) && blocked.position().z > -17.5f); // intact source wall blocks

    // Source event 11810201 disables only the destructible object collision. The map's rubble mesh
    // remains active and must support the character instead of pushing the feet back through it.
    CHECK(world.setPartEnabled(wall_part, false) && !world.partEnabled(wall_part));
    api.setRubbleFootprintSupport(g_engine_api);
    legacy.setRubbleFootprintSupport(!g_engine_api);
    CharacterController through;
    through.setStart(Vec3(approach.x, ground.point.y, approach.z), 0, &collision);
    CHECK(through.grounded());
    for (int i = 0; i < 120; ++i) through.update(forward, 0, FixedStep::kStep, &collision);
    CHECK(through.grounded() && through.position().z < -18.5f);
    CHECK(std::isfinite(through.position().x) && std::isfinite(through.position().y) &&
          std::isfinite(through.position().z));

    // Nearby intact map geometry still blocks: removing the rubble map part would let this lane through.
    CharacterController beside;
    beside.setStart(Vec3(-8.0f, ground.point.y, approach.z), 0, &collision);
    CHECK(beside.grounded());
    for (int i = 0; i < 120; ++i) beside.update(forward, 0, FixedStep::kStep, &collision);
    CHECK(beside.position().z > -18.5f);
    printf("Asylum rubble (%s): intact wall blocks; destroyed wall opens tested lane; adjacent h0013B1 remains blocking\n",
           g_engine_api ? "engine API" : "legacy grid");
    if (cfg.bvh) freeCollisionBvh(&bvh);
    world.shutdown();
    freeCollision(&data);
}

// The direct NavMesh corner at the fog stair meets a 0.47 m riser in h1400B1,
// above the player's 0.40 m step. The lower edge remains walkable via ordinary
// input and the original collision; this is the diagnostic route used on hardware.
static void real_asylum_fog_stair(const std::string& path) {
    CollisionData data{};
    if (loadCollision((path + "/collision.dsc").c_str(), &data) != LoadError::None) return;
    CollisionWorld world;
    CHECK(world.init(&data));
    CollisionQuery query;
    CHECK(query.init(&world));
    EngineWorldCollision collision;
    CHECK(collision.bind(&query));
    CharacterController direct;
    direct.setStart({1.05f, 208.93f, 36.05f}, 0, &collision);
    PlayerInput east;
    east.move_x = 1;
    for (int i = 0; i < 120; ++i) direct.update(east, 0, FixedStep::kStep, &collision);
    CHECK(direct.position().x < 1.40f);

    CharacterController detour;
    detour.setStart({-5.87f, 208.43f, 34.82f}, 0, &collision);
    struct Point { float x, z; };
    // Original c2500_0009 and c2500_0010 body capsules occupy the short path.
    Body bodies[] = {{{-3.65f, 208.43f, 35.54f}, 0.35f, 1.7f},
                     {{0.55f, 208.933f, 36.46f}, 0.35f, 1.7f}};
    constexpr Point route[] = {{-0.5f,37.5f}, {2.5f,37.5f},
                               {3.2f,36.5f}, {3.2f,36.0f}, {3.2f,35.1f}};
    unsigned waypoint = 0;
    for (int frame = 0; frame < 800 && waypoint < sizeof(route)/sizeof(route[0]); ++frame) {
        const Vec3 p = detour.position();
        const float dx = route[waypoint].x - p.x, dz = route[waypoint].z - p.z;
        const float distance = std::sqrt(dx * dx + dz * dz);
        if (distance < 0.45f) { ++waypoint; continue; }
        PlayerInput input;
        input.move_x = dx / distance;
        input.move_z = -dz / distance; // yaw 0 faces -Z
        input.run = true;
        input.bodies = bodies;
        input.body_count = 2;
        detour.update(input, 0, FixedStep::kStep, &collision);
    }
    CHECK(waypoint == sizeof(route)/sizeof(route[0]));
    CHECK(detour.grounded());
    CHECK(detour.position().x > 2.7f && detour.position().x < 3.7f);
    CHECK(insideAsylumRegion(1812998, detour.position()));
    ProgressionState state;
    AsylumEventCoordinator events;
    events.onMapLoad(state, true);
    CHECK(events.fogPromptAvailable(detour.position(), forwardFromAngles(detour.yaw(), 0), state));
    PlayerInput toward_arena;
    toward_arena.move_z = 1.0f;
    for (int frame = 0; frame < 500 && detour.position().z > 23.5f; ++frame)
        detour.update(toward_arena, 0, FixedStep::kStep, &collision);
    CHECK(detour.grounded());
    CHECK(insideAsylumRegion(1812996, detour.position()));
    query.shutdown();
    world.shutdown();
    freeCollision(&data);
}

// Physical h0008B1 stuck point: normal stick input over uneven ground and back through it.
static void real_asylum_corridor_support(const std::string& path) {
    CollisionData data{};
    CHECK(loadCollision((path+"/collision.dsc").c_str(),&data)==LoadError::None);
    CollisionWorld world;CHECK(world.init(&data));
    CollisionQuery query;CHECK(query.init(&world));
    StaticWorldCollision legacy;CHECK(legacy.bind(&world));
    EngineWorldCollision api;CHECK(api.bind(&query));
    const WorldCollision& collision=g_engine_api ? static_cast<const WorldCollision&>(api) : legacy;
    for(bool run : {false,true}) for(float x : {38.7f,39.0f,39.1f,39.3f,39.5f}) {
        CharacterController p;p.setStart({x,193.4f,6.55f},0,&collision);
        auto reach=[&](float target_z,unsigned budget) {
            for(unsigned i=0;i<budget;++i) {
                const Vec3 before=p.position(),delta(39.0f-before.x,0,target_z-before.z);
                if(length(delta)<0.45f)return true;
                const Vec3 direction=normalize(delta);
                PlayerInput input;input.move_x=direction.x;input.move_z=-direction.z;input.run=run;
                p.update(input,0,FixedStep::kStep,&collision);
                CHECK(std::isfinite(p.position().y));
                CHECK(p.position().y-before.y<=p.settings().step_height+0.02f);
            }
            return false;
        };
        CHECK(reach(2.5f,240) && p.grounded());
        CHECK(reach(9.5f,300) && p.grounded());
    }
    // Execute the actual diagnostic stick driver from the real checkpoint, without NPC bodies.
    RecoveryInputTest driver;RecoveryInputTest::View view;
    CharacterController route;route.setStart({33.9f,193.15f,25.2f},0,&collision);
    view.feet=route.position();view.souls=2040;view.checkpoint=1812961;
    view.estus=4;view.capacity=5;view.alive=view.grounded=view.target_present=true;
    CHECK(driver.begin(view));
    view.estus=5;view.target_alive=true;driver.tick(FixedStep::kStep,view);
    for(unsigned i=0;i<1800 && driver.phase()==RecoveryInputTest::Phase::Approach;++i) {
        view.feet=route.position();view.grounded=route.grounded();
        const auto input=driver.tick(FixedStep::kStep,view);
        CHECK(!input.exit);
        PlayerInput move;move.move_x=input.direction.x;move.move_z=-input.direction.z;
        route.update(move,0,FixedStep::kStep,&collision);
    }
    CHECK(driver.phase()==RecoveryInputTest::Phase::FirstDeath && route.grounded());
    const Vec3 stopped=route.position();
    for(unsigned i=0;i<180;++i)route.update({},0,FixedStep::kStep,&collision);
    const Vec3 settled=route.position();
    printf("Asylum idle support (%s): stopped %.4f %.4f %.4f -> %.4f %.4f %.4f\n",
           g_engine_api ? "engine API" : "legacy grid",stopped.x,stopped.y,stopped.z,settled.x,settled.y,settled.z);
    CHECK(length(settled-stopped)<0.03f && route.grounded());
    printf("Asylum corridor (%s): walk/run over h0008B1 in both directions, including physical stuck point\n",
           g_engine_api ? "engine API" : "legacy grid");
    query.shutdown();world.shutdown();freeCollision(&data);
}

// Actions (door push): align with the stand point and follow source root motion.
static void actions() {
    TestWorld w; w.floor(); w.wall(-12); w.bind();
    const float pi = 3.14159265f;
    CharacterController p; p.setStart({0, 0, 0}, 0, w.col());
    CharacterController::ActionClip push;  // in place, 2 s (like c0000 7110)
    push.clip_id = 7110; push.duration = 2.0f;
    const Vec3 stand(0.3f, 0, -0.4f);
    const float yaw = pi / 2;              // facing -x
    CHECK(p.startAction(push, stand, yaw) && p.state() == CharacterState::Acting && p.actionClipId() == 7110);
    CHECK(!p.startAction(push, stand, yaw));                     // already acting
    PlayerInput busy; busy.move_z = 1; busy.roll = true; busy.jump = true;
    for (int i = 0; i < 15; i++) p.update(busy, 0, FixedStep::kStep, w.col());   // 0.25 s
    CHECK(std::fabs(p.position().x - stand.x) < 0.01f && std::fabs(p.position().z - stand.z) < 0.01f);
    CHECK(std::fabs(std::remainder(p.yaw() - yaw, 2 * pi)) < 1e-3f && p.state() == CharacterState::Acting);
    CHECK(std::fabs(p.actionClipTime() - 0.125f) < 0.01f);
    for (int i = 0; i < 60; i++) p.update(busy, 0, FixedStep::kStep, w.col());   // input ignored
    CHECK(std::fabs(p.position().x - stand.x) < 0.01f && std::fabs(p.position().z - stand.z) < 0.01f &&
          p.state() == CharacterState::Acting && p.stamina() == 100);
    for (int i = 0; i < 46; i++) p.update({}, 0, FixedStep::kStep, w.col());
    CHECK(p.state() == CharacterState::Idle && p.actionClipId() == 0);
    // with recorded motion (like 7120, 1.68 m forward over the clip): it ends that far along the facing
    CharacterController::ActionClip walk;
    walk.clip_id = 7120; walk.duration = 1.0f; walk.count = 11;
    for (int i = 0; i < walk.count; i++) walk.distance[i] = 1.68f * float(i) / 10.0f;
    p.setStart({0, 0, 0}, 0, w.col());
    CHECK(p.startAction(walk, Vec3(0, 0, 0), pi));              // facing +z
    for (int i = 0; i < 70; i++) p.update({}, 0, FixedStep::kStep, w.col());
    CHECK(p.state() == CharacterState::Idle && std::fabs(p.position().z - 1.68f) < 0.03f && std::fabs(p.position().x) < 1e-3f);
    // a wall stops it (collision has the last word)
    p.setStart({0, 0, -10.0f}, pi, w.col());
    CHECK(p.startAction(walk, Vec3(0, 0, -10.0f), 0));          // facing -z, towards the wall at -12
    walk.distance[10] = 0;  // the copy in the controller is unaffected
    for (int i = 0; i < 70; i++) p.update({}, 0, FixedStep::kStep, w.col());
    CHECK(p.position().z > -12 + p.settings().radius - 0.01f && p.position().z < -10.5f);
    // refused: bad clips, airborne, rolling
    CharacterController::ActionClip bad = push;
    bad.duration = 0;
    CHECK(!p.startAction(bad, stand, 0));
    bad = push; bad.count = 1;
    CHECK(!p.startAction(bad, stand, 0));
    CHECK(!p.startAction(push, Vec3(NAN, 0, 0), 0));
    CharacterController q; q.setStart({0, 0, 0}, 0, w.col());
    PlayerInput roll; roll.roll = true;
    q.update(roll, 0, FixedStep::kStep, w.col());
    CHECK(q.state() == CharacterState::Rolling && !q.startAction(push, stand, 0));
    // the animation state plays the action clip by normalized time
    AnimationState anim;
    CharacterController r; r.setStart({0, 0, 0}, 0, w.col());
    CHECK(r.startAction(push, Vec3(0, 0, 0), 0));
    for (int i = 0; i < 30; i++) { r.update({}, 0, FixedStep::kStep, w.col()); anim.update(r, FixedStep::kStep); }
    CHECK(anim.request().id == 7110 && anim.request().normalized && std::fabs(anim.request().time - 0.25f) < 0.01f);

    // Source short Move used by the CP1 light-wall event repositions without healing or refilling.
    CharacterController moved; moved.setStart({0, 0, 0}, 0, w.col());
    HitInfo damage; damage.damage = 17.0f; damage.from = Vec3(0, 0, -1);
    CHECK(moved.hit(damage) == HitResult::Staggered);
    for (int i = 0; i < 120; ++i) moved.update({}, 0, FixedStep::kStep, w.col());
    CharacterController::ActionClip stamina_clip; stamina_clip.clip_id = 7410; stamina_clip.duration = 0.1f;
    stamina_clip.stamina_cost = 12.0f;
    CHECK(moved.startAction(stamina_clip, moved.position(), 0));
    for (int i = 0; i < 8; ++i) moved.update({}, 0, FixedStep::kStep, w.col());
    const float hp_before_move = moved.health(), stamina_before_move = moved.stamina();
    CHECK(moved.shortMove(Vec3(2, 0, 2), 1.0f, w.col()));
    CHECK(std::fabs(moved.position().x - 2.0f) < 1e-3f && std::fabs(moved.position().z - 2.0f) < 1e-3f);
    CHECK(std::fabs(moved.health() - hp_before_move) < 1e-4f &&
          std::fabs(moved.stamina() - stamina_before_move) < 1e-4f);
    const Vec3 before_failed_move = moved.position();
    CHECK(!moved.shortMove(Vec3(100, 10, 100), 0, w.col()));
    CHECK(length(moved.position() - before_failed_move) < 1e-4f);
    CHECK(!moved.shortMove(Vec3(NAN, 0, 0), 0, w.col()));
}

// Jump animation: with jump clips the take-off plays over jump_start_seconds, then the air clip, then
// the start of the landing clip; without them (the Hollow) a run frame is held; clips survive reset().
static void jump_animation() {
    TestWorld w; w.floor(); w.bind();
    AnimationClips clips;
    clips.jump_start = 7060; clips.jump_air = 7061; clips.jump_land = 7062;
    AnimationState anim;
    anim.setClips(clips);
    anim.reset();
    CHECK(anim.clips().jump_start == 7060);
    CharacterController p; p.setStart({0, 0, 0}, 0, w.col());
    PlayerInput run; run.move_z = 1; run.run = true;
    auto step = [&](const PlayerInput& in) { p.update(in, 0, FixedStep::kStep, w.col()); anim.update(p, FixedStep::kStep); };
    for (int i = 0; i < 30; i++) step(run);
    CHECK(anim.request().id == 500);
    PlayerInput jump = run; jump.jump = true;
    step(jump);
    CHECK(p.state() == CharacterState::Jumping && anim.request().id == 7060 && anim.request().normalized);
    for (int i = 0; i < 20; i++) step(run);                                    // 0.35 s
    CHECK(anim.request().id == 7060 && anim.request().time > 0.7f && anim.request().time < 0.85f);
    for (int i = 0; i < 9; i++) step(run);                                     // past 0.45 s, still airborne
    CHECK(p.state() == CharacterState::Jumping && anim.request().id == 7061 && !anim.request().normalized);
    int frames = 0;
    while (p.state() == CharacterState::Jumping && frames++ < 120) step(run);
    CHECK(p.state() == CharacterState::Running && anim.request().id == 7062 && anim.request().normalized &&
          anim.request().time <= clips.land_portion);
    for (int i = 0; i < 20; i++) step(run);                                    // 0.33 s after touch-down
    CHECK(anim.request().id == 500);
    // an evade right after touch-down ends the landing
    for (int i = 0; i < 30; i++) step(run);
    step(jump);
    frames = 0;
    while (p.state() == CharacterState::Jumping && frames++ < 120) step(run);
    PlayerInput roll; roll.roll = true;
    step(roll);
    CHECK(p.state() == CharacterState::Rolling && anim.request().id == 701);
    // the Hollow: no jump clips
    AnimationState hollow;
    CharacterController h; h.setStart({0, 0, 0}, 0, w.col());
    for (int i = 0; i < 30; i++) { h.update(run, 0, FixedStep::kStep, w.col()); hollow.update(h, FixedStep::kStep); }
    h.update(jump, 0, FixedStep::kStep, w.col()); hollow.update(h, FixedStep::kStep);
    CHECK(hollow.request().id == 500 && hollow.request().normalized && hollow.request().time == 0.25f);
}

// Attacks as actions: the swing cannot be interrupted, the recovery is cancelled by moving or an evade,
// a new attack replaces the current one from its chain time (the combo restarts the clock), and each
// attack costs stamina (it needs some left).
static void attack_actions() {
    TestWorld w; w.floor(); w.bind();
    CharacterController p; p.setStart({0, 0, 0}, 0, w.col());
    CharacterController::ActionClip light;
    light.clip_id = 233000; light.duration = 2.5f; light.count = 2;
    light.distance[0] = 0; light.distance[1] = 1.0f;   // a step forward over the clip
    light.cancel_time = 0.97f; light.chain_time = 0.62f; light.stamina_cost = 20;
    CHECK(p.startAction(light, p.position(), 0) && p.stamina() == 80);
    PlayerInput walk; walk.move_z = 1;
    for (int i = 0; i < 30; i++) p.update(walk, 0, FixedStep::kStep, w.col());   // 0.5 s: input ignored
    CHECK(p.state() == CharacterState::Acting && !p.canChain());
    CHECK(!p.startAction(light, p.position(), 0) && p.stamina() == 80);         // too early to chain
    for (int i = 0; i < 9; i++) p.update({}, 0, FixedStep::kStep, w.col());     // 0.65 s
    CHECK(p.canChain());
    CharacterController::ActionClip second = light;
    second.clip_id = 233001;
    const float before = p.stamina();                                           // 80 plus what regenerated
    CHECK(p.startAction(second, p.position(), 0) && p.actionClipId() == 233001 && p.stateTime() == 0 &&
          std::fabs(p.stamina() - (before - 20)) < 1e-4f && before < 82);
    for (int i = 0; i < 59; i++) p.update(walk, 0, FixedStep::kStep, w.col());  // 0.98 s: past the cancel time
    p.update(walk, 0, FixedStep::kStep, w.col());
    CHECK(p.state() == CharacterState::Moving);                                 // walked out of the recovery
    // an evade cancels the recovery too
    CHECK(p.startAction(light, p.position(), 0));
    for (int i = 0; i < 60; i++) p.update({}, 0, FixedStep::kStep, w.col());
    PlayerInput roll; roll.roll = true;
    p.update(roll, 0, FixedStep::kStep, w.col());
    CHECK(p.state() == CharacterState::Rolling);
    // no stamina left: refused; a little left: allowed, down to 0
    CharacterController q; q.setStart({0, 0, 0}, 0, w.col());
    CharacterController::ActionClip heavy = light;
    heavy.stamina_cost = 60;
    heavy.chain_time = -1;
    CHECK(q.startAction(heavy, q.position(), 0) && q.stamina() == 40);
    CharacterController r; r.setStart({0, 0, 0}, 0, w.col());
    CharacterController::ActionClip drain = light;
    drain.stamina_cost = 100; drain.chain_time = 0;
    CHECK(r.startAction(drain, r.position(), 0) && r.stamina() == 0);
    CHECK(!r.startAction(drain, r.position(), 0));                               // chainable, but no stamina
}

// Guard and hits: a raised guard blocks hits from in front for stamina, breaks without enough, never
// blocks from behind or before the raise time; an evade's window ignores hits; reactions take the
// configured times; damage() stays an unblockable hit.
static void guard_and_hits() {
    TestWorld w; w.floor(); w.bind();
    const float dt = FixedStep::kStep;
    CombatSettings cs;
    cs.stagger_time = 0.8f; cs.guard_break_time = 1.5f;
    CharacterController p; p.setCombatSettings(cs); p.setStart({0, 0, 0}, 0, w.col());  // faces -z
    HitInfo front; front.damage = 20; front.from = Vec3(0, 0, -1.5f);
    HitInfo back = front; back.from = Vec3(0, 0, 1.5f);
    PlayerInput guard; guard.guard = true;
    p.update(guard, 0, dt, w.col());
    CHECK(p.guarding() && !p.guardUp());
    CHECK(p.hit(front) == HitResult::Staggered && p.health() == 80);   // raised too late
    CHECK(!p.guarding() && p.state() == CharacterState::Staggered && p.reactionTime() == 0.8f);
    for (int i = 0; i < 47; i++) p.update(guard, 0, dt, w.col());
    CHECK(p.state() == CharacterState::Staggered);                     // 0.78 s of 0.8
    for (int i = 0; i < 2; i++) p.update(guard, 0, dt, w.col());
    CHECK(p.state() == CharacterState::Idle && p.guarding());          // the guard rises again
    for (int i = 0; i < 8; i++) p.update(guard, 0, dt, w.col());
    CHECK(p.guardUp());
    const float st = p.stamina();
    CHECK(p.hit(front) == HitResult::Blocked && p.health() == 80 && std::fabs(p.stamina() - (st - 20)) < 1e-4f);
    CHECK(p.recoiling() && p.lastHit() == HitResult::Blocked);
    PlayerInput guard_walk = guard; guard_walk.move_z = 1;
    const Vec3 at = p.position();
    for (int i = 0; i < 6; i++) p.update(guard_walk, 0, dt, w.col());  // the recoil holds the character
    CHECK(length(p.position() - at) < 1e-4f && p.guardUp());
    for (int i = 0; i < 60; i++) p.update(guard_walk, 0, dt, w.col());
    CHECK(p.state() == CharacterState::Moving && p.guarding());        // walking with the guard up: slower
    CHECK(std::fabs(p.speed() - p.settings().walk_speed * cs.guard_walk_scale) < 0.05f);
    // a hit from 60 degrees off the facing is still blocked, one from behind is not
    HitInfo side = front; side.from = Vec3(-1.3f, 0, -0.75f) + p.position();
    front.from = p.position() + Vec3(0, 0, -1.5f);
    back.from = p.position() + Vec3(0, 0, 1.5f);
    CHECK(p.hit(side) == HitResult::Blocked);
    CHECK(p.hit(back) == HitResult::Staggered && p.health() == 60);
    // guard break: not enough stamina for the hit
    CharacterController q; q.setCombatSettings(cs); q.setStart({0, 0, 0}, 0, w.col());
    for (int i = 0; i < 10; i++) q.update(guard, 0, dt, w.col());
    HitInfo heavy = front; heavy.from = Vec3(0, 0, -1); heavy.damage = 70;
    CHECK(q.hit(heavy) == HitResult::Blocked && std::fabs(q.stamina() - 30) < 1e-3f);
    CHECK(q.hit(heavy) == HitResult::GuardBroken && q.stamina() == 0 && q.health() == 100);
    CHECK(q.state() == CharacterState::Staggered && q.reactionTime() == 1.5f && !q.guarding());
    for (int i = 0; i < 89; i++) q.update(guard, 0, dt, w.col());
    CHECK(q.state() == CharacterState::Staggered);                     // 1.48 s of 1.5
    for (int i = 0; i < 2; i++) q.update(guard, 0, dt, w.col());
    CHECK(q.state() == CharacterState::Idle);
    // running drops the guard; unblockable hits and damage() ignore it
    PlayerInput run = guard; run.move_z = 1; run.run = true;
    for (int i = 0; i < 400; i++) q.update(guard, 0, dt, w.col());
    for (int i = 0; i < 5; i++) q.update(run, 0, dt, w.col());
    CHECK(q.running() && !q.guarding());
    for (int i = 0; i < 20; i++) q.update(guard, 0, dt, w.col());
    HitInfo through = heavy; through.unblockable = true; through.damage = 10;
    CHECK(q.guardUp() && q.hit(through) == HitResult::Staggered && q.health() == 90);
    // an evade's invulnerable window ignores hits; death ends it all
    CharacterController r; r.setCombatSettings(cs); r.setStart({0, 0, 0}, 0, w.col());
    PlayerInput roll; roll.roll = true;
    r.update(roll, 0, dt, w.col());
    for (int i = 0; i < 9; i++) r.update({}, 0, dt, w.col());
    CHECK(r.invulnerable() && r.hit(front) == HitResult::Ignored && r.health() == 100);
    for (int i = 0; i < 60; i++) r.update({}, 0, dt, w.col());
    HitInfo lethal = front; lethal.damage = 150;
    CHECK(r.hit(lethal) == HitResult::Killed && r.state() == CharacterState::Dead && r.lastHit() == HitResult::Killed);
    CHECK(r.hit(front) == HitResult::Ignored && !r.damage(10));
    HitInfo bad = front; bad.damage = std::numeric_limits<float>::quiet_NaN();
    CHECK(p.hit(bad) == HitResult::Ignored);
    // a respawn restores everything
    r.setStart({0, 0, 0}, 0, w.col());
    CHECK(r.health() == 100 && r.stamina() == 100 && r.state() == CharacterState::Idle && !r.guarding() &&
          r.lastHit() == HitResult::Ignored);
}

// The guard layer: the start clip over its length (normalized), then the held clip looping (seconds);
// after the guard drops it fades out on the last pose. Without a start clip the held clip plays from
// the guard's start. Reactions and the death play over the controller's times; a broken guard has its
// own clip.
static void combat_animation() {
    TestWorld w; w.floor(); w.bind();
    const float dt = FixedStep::kStep;
    CombatSettings cs;
    cs.stagger_time = 0.83f; cs.guard_break_time = 1.9f; cs.death_time = 1.33f;
    CharacterController p; p.setCombatSettings(cs); p.setStart({0, 0, 0}, 0, w.col());
    AnimationClips clips;
    clips.guard_start = 100; clips.guard_start_seconds = 0.5f; clips.guard = 1; clips.guard_break = 110;
    clips.death = 6065;
    AnimationClips held_only = clips;
    held_only.guard_start = 0;
    AnimationState a, b; a.setClips(clips); b.setClips(held_only);
    PlayerInput guard; guard.guard = true;
    a.update(p, dt);
    CHECK(a.layer().id == 0 && a.layer().weight == 0);
    p.update(guard, 0, dt, w.col()); a.update(p, dt); b.update(p, dt);
    CHECK(a.layer().id == 100 && a.layer().normalized && a.layer().weight > 0.1f && a.layer().weight < 0.2f &&
          a.layer().time == 0);
    CHECK(b.layer().id == 1 && !b.layer().normalized && b.layer().time == 0);
    for (int i = 0; i < 12; i++) { p.update(guard, 0, dt, w.col()); a.update(p, dt); b.update(p, dt); }
    CHECK(a.layer().id == 100 && a.layer().weight == 1 && std::fabs(a.layer().time - 0.4f) < 0.01f &&
          a.request().id == clips.idle);                                 // coming up
    for (int i = 0; i < 24; i++) { p.update(guard, 0, dt, w.col()); a.update(p, dt); b.update(p, dt); }
    CHECK(a.layer().id == 1 && !a.layer().normalized && std::fabs(a.layer().time - 0.1f) < 0.01f);  // held
    CHECK(b.layer().id == 1 && std::fabs(b.layer().time - 0.6f) < 0.01f && b.layer().weight == 1);
    const float last = a.layer().time;
    for (int i = 0; i < 6; i++) { p.update({}, 0, dt, w.col()); a.update(p, dt); }
    CHECK(a.layer().id == 1 && a.layer().time == last && std::fabs(a.layer().weight - 0.5f) < 0.02f);  // fading
    for (int i = 0; i < 7; i++) { p.update({}, 0, dt, w.col()); a.update(p, dt); }
    CHECK(a.layer().id == 0);
    // a broken guard: its clip over guard_break_time; a plain hit: the stagger clip over stagger_time
    for (int i = 0; i < 10; i++) { p.update(guard, 0, dt, w.col()); a.update(p, dt); }
    HitInfo big; big.damage = 150; big.from = Vec3(0, 0, -1);
    CHECK(p.hit(big) == HitResult::GuardBroken);
    for (int i = 0; i < 57; i++) { p.update(guard, 0, dt, w.col()); a.update(p, dt); }
    CHECK(a.request().id == 110 && std::fabs(a.request().time - 0.5f) < 0.02f && a.request().normalized);
    CHECK(a.layer().id == 0 || a.layer().weight < 1);                   // the guard is down while reeling
    for (int i = 0; i < 400; i++) { p.update({}, 0, dt, w.col()); a.update(p, dt); }
    HitInfo hit = big; hit.damage = 30;
    CHECK(p.hit(hit) == HitResult::Staggered);
    for (int i = 0; i < 25; i++) { p.update({}, 0, dt, w.col()); a.update(p, dt); }
    CHECK(a.request().id == clips.stagger && std::fabs(a.request().time - 0.5f) < 0.03f);
    hit.damage = 200;
    CHECK(p.hit(hit) == HitResult::Killed);
    for (int i = 0; i < 40; i++) { p.update({}, 0, dt, w.col()); a.update(p, dt); }
    CHECK(a.request().id == 6065 && std::fabs(a.request().time - 0.5f) < 0.03f);
    for (int i = 0; i < 200; i++) { p.update({}, 0, dt, w.col()); a.update(p, dt); }
    CHECK(a.request().id == 6065 && a.request().time >= 1.0f);           // held at its end (the app clamps)
}

// The example NPC attack rule: turns to a close player at the turn rate, swings once facing it, keeps
// its facing through the swing, cools down, cycles the attacks; a hit interrupts the swing; no swing
// at a dead player, from a dead NPC or beyond the crowd limit; reset() repeats the same sequence.
static void npc_attacks() {
    const float dt = FixedStep::kStep;
    NpcAttackSettings s;
    s.attack_count = 3; s.attack_seconds[0] = 1.5f; s.attack_seconds[1] = 1.6f; s.attack_seconds[2] = 2.0f;
    NpcAttackGroup g;
    CHECK(!g.init(2, NpcAttackSettings()) && !g.init(NpcAttackGroup::kMaxNpcs + 1, s));
    CHECK(g.init(2, s));
    CHECK(g.setAttackSeconds(1, 0, 0.05f));
    CHECK(!g.setAttackSeconds(2, 0, 0.05f) && !g.setAttackSeconds(1, 0, 0.0f));
    NpcAttackGroup variable_duration;
    CHECK(variable_duration.init(1, s) && variable_duration.setAttackSeconds(0, 0, 0.05f));
    variable_duration.reset();  // per-NPC source duration survives the normal respawn reset
    NpcState short_swing{};
    short_swing.feet = Vec3(0, 0, 0);
    NpcCommand short_cmd{};
    variable_duration.update(&short_swing, Vec3(0, 0, 1.5f), true, dt, &short_cmd);
    CHECK(short_cmd.start == 0 && variable_duration.phase(0) == NpcAttackPhase::Attacking);
    variable_duration.update(&short_swing, Vec3(0, 0, 1.5f), true, dt, &short_cmd);
    variable_duration.update(&short_swing, Vec3(0, 0, 1.5f), true, dt, &short_cmd);
    variable_duration.update(&short_swing, Vec3(0, 0, 1.5f), true, dt, &short_cmd);
    CHECK(variable_duration.phase(0) == NpcAttackPhase::Cooldown);
    NpcState n[2];
    n[0].feet = Vec3(0, 0, 0); n[0].yaw = 0;          // faces +z
    n[1].feet = Vec3(10, 0, 0);
    NpcCommand c[2];
    auto step = [&](const Vec3& player, bool alive) {
        g.update(n, player, alive, dt, c);
        for (int i = 0; i < 2; i++) n[i].yaw = c[i].yaw;
    };
    step(Vec3(0, 0, 5), true);
    CHECK(g.phase(0) == NpcAttackPhase::Idle && c[0].start == -1 && c[0].yaw == 0);
    step(Vec3(0, 3, -1.5f), true);                      // close but on another floor
    CHECK(g.phase(0) == NpcAttackPhase::Idle);
    // behind it within reach: half a turn at 180 deg/s, then attack 0
    const Vec3 behind(0, 0, -1.5f);
    int frames = 0, started = -1;
    while (g.phase(0) != NpcAttackPhase::Attacking && frames < 200) { step(behind, true); frames++; started = c[0].start; }
    CHECK(frames > 45 && frames < 58 && started == 0 && g.attack(0) == 0);  // (pi - 0.35) / pi s
    CHECK(std::fabs(std::remainder(n[0].yaw - 3.14159265f, 6.2831853f)) < 0.36f);
    const float swing_yaw = n[0].yaw;
    const Vec3 aside(1.2f, 0, -1.2f);
    for (int i = 0; i < 88; i++) step(aside, true);
    CHECK(g.phase(0) == NpcAttackPhase::Attacking && n[0].yaw == swing_yaw);  // facing fixed while swinging
    for (int i = 0; i < 3; i++) step(aside, true);
    CHECK(g.phase(0) == NpcAttackPhase::Cooldown && n[0].yaw != swing_yaw);   // turns to the player again
    frames = 0;
    while (g.phase(0) == NpcAttackPhase::Cooldown && frames < 400) { step(aside, true); frames++; }
    CHECK(frames >= 89 && frames <= 151);                                     // 1.5 .. 2.5 s
    while (g.phase(0) != NpcAttackPhase::Attacking && frames < 600) { step(aside, true); frames++; }
    CHECK(g.attack(0) == 1);                                                  // the next attack
    g.interrupt(0);
    CHECK(g.phase(0) == NpcAttackPhase::Cooldown);
    // out of reach: it stops turning; a dead player gets no swing
    for (int i = 0; i < 200; i++) step(Vec3(0, 0, 4), true);
    CHECK(g.phase(0) == NpcAttackPhase::Idle);
    for (int i = 0; i < 200; i++) step(behind, false);
    CHECK(g.phase(0) == NpcAttackPhase::Idle);
    // a busy NPC (reacting) does not turn; a dead one stays idle
    n[0].busy = true;
    const float yaw0 = n[0].yaw;
    for (int i = 0; i < 30; i++) step(Vec3(1.5f, 0, 0.5f), true);
    CHECK(n[0].yaw == yaw0 && g.phase(0) != NpcAttackPhase::Attacking);
    n[0].busy = false; n[0].alive = false;
    for (int i = 0; i < 200; i++) step(behind, true);
    CHECK(g.phase(0) == NpcAttackPhase::Idle && n[0].yaw == yaw0);
    // crowd limit: six NPCs round the player, all facing it, only three swing at once
    NpcAttackGroup crowd;
    CHECK(crowd.init(6, s));
    NpcState ring[6];
    NpcCommand rc[6];
    for (int i = 0; i < 6; i++) {
        const float a = 6.2831853f * float(i) / 6.0f;
        ring[i].feet = Vec3(1.5f * std::sin(a), 0, 1.5f * std::cos(a));
        ring[i].yaw = a + 3.14159265f;                   // facing the centre
    }
    crowd.update(ring, Vec3(0, 0, 0), true, dt, rc);
    int swinging = 0;
    for (int i = 0; i < 6; i++) swinging += crowd.phase(i) == NpcAttackPhase::Attacking;
    CHECK(swinging == 3 && crowd.attackers() == 3);
    CHECK(crowd.attack(0) == 0 && crowd.attack(1) == 1 && crowd.attack(2) == 2);  // starting at index % 3
    // reset() repeats the cooldown sequence exactly
    float cool[2][3];
    for (int pass = 0; pass < 2; pass++) {
        crowd.reset();
        for (int k = 0; k < 3; k++) {
            int f = 0;
            while (crowd.phase(0) != NpcAttackPhase::Cooldown && f < 1000) { crowd.update(ring, Vec3(0, 0, 0), true, dt, rc); f++; }
            f = 0;
            while (crowd.phase(0) == NpcAttackPhase::Cooldown && f < 1000) { crowd.update(ring, Vec3(0, 0, 0), true, dt, rc); f++; }
            cool[pass][k] = float(f);
        }
    }
    CHECK(cool[0][0] == cool[1][0] && cool[0][1] == cool[1][1] && cool[0][2] == cool[1][2]);
    CHECK(cool[0][0] != cool[0][1] || cool[0][1] != cool[0][2]);
}

// Bodies: the player stops at a character's body, slides round it, and a body never pushes the
// player through a wall.
static void bodies() {
    TestWorld w; w.floor(); w.wall(-3.0f); w.bind();
    const float dt = FixedStep::kStep;
    CharacterController p; p.setStart({0, 0, 0}, 0, w.col());
    Body hollow; hollow.feet = Vec3(0, 0, -2.0f);
    PlayerInput in; in.move_z = 1; in.bodies = &hollow; in.body_count = 1;
    for (int i = 0; i < 120; i++) p.update(in, 0, dt, w.col());       // walks straight at it
    const float reach = hollow.radius + p.settings().radius;
    Vec3 off = p.position() - hollow.feet; off.y = 0;
    CHECK(length(off) > reach - 0.01f && p.position().z > -2.0f);
    CHECK(std::fabs(p.position().x) < 0.01f);                          // head-on: no sideways drift
    // a little off the axis it slides past (on to the wall)
    CharacterController q; q.setStart({0.15f, 0, 0}, 0, w.col());
    for (int i = 0; i < 180; i++) q.update(in, 0, dt, w.col());
    off = q.position() - hollow.feet; off.y = 0;
    CHECK(length(off) > reach - 0.01f && q.position().z < -2.0f && q.position().z > -3.0f + p.settings().radius - 0.02f);
    // a body standing against the wall cannot push the player into it
    Body flat; flat.feet = Vec3(0, 0, -2.6f);
    CharacterController r; r.setStart({0, 0, -2.6f + 0.2f}, 0, w.col());
    in.bodies = &flat; in.move_z = 0;
    for (int i = 0; i < 10; i++) r.update(in, 0, dt, w.col());
    CHECK(r.position().z > -3.0f + r.settings().radius - 0.02f);
    off = r.position() - flat.feet; off.y = 0;
    CHECK(length(off) > reach - 0.01f);                                // pushed out along +z instead
    // bodies on another floor, and none at all, change nothing
    Body above; above.feet = Vec3(0, 2.0f, -1.0f);
    CharacterController s; s.setStart({0, 0, 0}, 0, w.col());
    in.bodies = &above; in.move_z = 1;
    for (int i = 0; i < 30; i++) s.update(in, 0, dt, w.col());
    CHECK(s.position().z < -1.0f);
}

// Ladder clips shaped like c0000's (7010-7024): rung 0.5 m, on 0.47 m, off at the top 1.54 m up and
// 0.94 m ahead, on from above 0.95 m ahead, 1.54 m down and half a turn; linear motion.
static void ladderTestClips(CharacterController::LadderClip* c) {
    struct Shape { uint32_t id; float duration, forward, up, turn; };
    static const Shape kShapes[CharacterController::kLadderMoves] = {
        {7010, 0.8f, 0, 0.47f, 0}, {7011, 0.4f, 0, 0.5f, 0}, {7012, 0.4f, 0, 0.5f, 0}, {7013, 1.6f, 0.94f, 1.54f, 0},
        {7014, 1.6f, 0.94f, 1.54f, 0}, {7020, 2.0f, 0.95f, -1.54f, -3.13f}, {7021, 0.4f, 0, -0.5f, 0},
        {7022, 0.4f, 0, -0.5f, 0}, {7023, 1.0f, 0, -0.46f, 0}, {7024, 1.0f, 0, -0.46f, 0}};
    for (int m = 0; m < CharacterController::kLadderMoves; m++) {
        c[m] = CharacterController::LadderClip();
        c[m].clip_id = kShapes[m].id;
        c[m].duration = kShapes[m].duration;
        c[m].count = 9;
        for (int k = 0; k < 9; k++) {
            const float u = float(k) / 8.0f;
            c[m].forward[k] = kShapes[m].forward * u;
            c[m].up[k] = kShapes[m].up * u;
            c[m].turn[k] = kShapes[m].turn * u;
        }
    }
}

// Runs the controller with the stick at `stick` until it stands again (or `seconds` pass); the
// ladder clips it played, in order, each once.
static std::vector<uint32_t> climbFor(CharacterController& p, float stick, float seconds, const WorldCollision* w) {
    std::vector<uint32_t> clips;
    PlayerInput in;
    in.move_z = stick;
    for (int i = 0; i < int(seconds * 60) && p.state() == CharacterState::Climbing; i++) {
        p.update(in, 0.7f, FixedStep::kStep, w);  // the camera's yaw does not matter on a ladder
        CHECK(std::isfinite(p.position().x) && std::isfinite(p.position().y) && std::isfinite(p.position().z));
        if (p.climbClipTime() > 0 && (clips.empty() || clips.back() != p.climbClipId())) clips.push_back(p.climbClipId());
    }
    return clips;
}

// Ladders: on from below, a rung per move while the stick is held, off at the top over the face; on
// from above (turning round), down, off at the bottom; hand poses alternate; refusals.
static void ladders() {
    // the ladder's face at z = 0 (5 m high) between a floor at y 0 (z > 0) and one at y 5 (z < 0)
    TestWorld w; w.floor(0, 0, 90); w.floor(5, -90, 0); w.wall(0, 0, 5); w.bind();
    const float pi = 3.14159265f;
    CharacterController::LadderClip clips[CharacterController::kLadderMoves];
    ladderTestClips(clips);
    CharacterController::LadderSpec ladder;
    ladder.foot = Vec3(0, 0, 0);
    ladder.facing = Vec3(0, 0, -1);
    ladder.top = 5;
    CharacterController p;
    p.setStart({0.2f, 0, 0.9f}, 0.3f, w.col());
    CHECK(!p.startClimb(ladder, false));                        // no ladder clips yet
    CHECK(p.setLadderClips(clips));
    CHECK(p.startClimb(ladder, false) && p.state() == CharacterState::Climbing && p.climbClipId() == 7010);
    CHECK(!p.startClimb(ladder, false));                        // already on it
    CHECK(p.ladderRungs() == 6);                                // (5 - 0.47 - 1.54) / 0.5 = 5.98 -> 6 rungs above rung 0
    for (int i = 0; i < 90; i++) p.update({}, 0, FixedStep::kStep, w.col());  // got on, waits on rung 0
    const float scale = 5.0f / (0.47f + 1.54f + 6 * 0.5f);
    CHECK(p.state() == CharacterState::Climbing && p.ladderRung() == 0 && p.climbClipId() == 7011 && p.climbClipTime() == 0);
    CHECK(std::fabs(p.position().y - 0.47f * scale) < 1e-3f && std::fabs(p.position().z - 0.42f) < 1e-3f &&
          std::fabs(p.position().x) < 1e-3f && std::fabs(std::remainder(p.yaw(), 2 * pi)) < 1e-3f && !p.grounded());
    CHECK(p.damage(10) && p.state() == CharacterState::Climbing && p.health() == 90);  // holds on
    PlayerInput other;  // rolling and jumping do nothing on a ladder
    other.roll = other.jump = true;
    p.update(other, 0, FixedStep::kStep, w.col());
    CHECK(p.state() == CharacterState::Climbing && p.climbClipTime() == 0);
    std::vector<uint32_t> up = climbFor(p, 1.0f, 20, w.col());
    const std::vector<uint32_t> want_up = {7011, 7012, 7011, 7012, 7011, 7012, 7013};
    CHECK(up == want_up);
    CHECK(p.state() == CharacterState::Idle && p.grounded() && std::fabs(p.position().y - 5) < 1e-3f);
    CHECK(std::fabs(p.position().z - (0.42f - 0.94f)) < 0.02f && std::fabs(p.position().x) < 1e-3f);  // over the top
    // down again: on from above facing the drop (+z), turning round to the ladder
    p.setStart({-0.1f, 5, -0.6f}, pi, w.col());
    CHECK(p.grounded() && p.startClimb(ladder, true) && p.climbClipId() == 7020 && p.ladderRung() == 6);
    PlayerInput none;
    for (int i = 0; i < 60; i++) {
        p.update(none, 0, FixedStep::kStep, w.col());
        if (i == 14) CHECK(std::fabs(p.position().z - (0.42f - 0.95f + 0.95f * 0.125f)) < 0.02f);  // on the start, moving
    }
    CHECK(p.position().y < 5 && p.position().y > 3.4f && p.state() == CharacterState::Climbing);
    for (int i = 0; i < 70; i++) p.update(none, 0, FixedStep::kStep, w.col());  // 2.17 s: on the top rung
    CHECK(p.ladderRung() == 6 && p.climbClipId() == 7011 && std::fabs(p.position().y - (0.47f + 3.0f) * scale) < 1e-3f);
    CHECK(std::fabs(std::remainder(p.yaw(), 2 * pi)) < 1e-3f && std::fabs(p.position().z - 0.42f) < 1e-3f);
    std::vector<uint32_t> down = climbFor(p, -1.0f, 20, w.col());
    const std::vector<uint32_t> want_down = {7021, 7022, 7021, 7022, 7021, 7022, 7023};
    CHECK(down == want_down);
    CHECK(p.state() == CharacterState::Idle && p.grounded() && std::fabs(p.position().y) < 1e-3f &&
          std::fabs(p.position().z - 0.42f) < 0.02f);
    // up three rungs (ends in pose B), then down: the step from pose B
    p.setStart({0, 0, 0.6f}, 0, w.col());
    CHECK(p.startClimb(ladder, false));
    for (int i = 0; i < 50; i++) p.update(none, 0, FixedStep::kStep, w.col());
    PlayerInput fwd;
    fwd.move_z = 1;
    for (int i = 0; i < 300 && p.ladderRung() < 3; i++) p.update(fwd, 0, FixedStep::kStep, w.col());
    for (int i = 0; i < 30; i++) p.update(none, 0, FixedStep::kStep, w.col());
    CHECK(p.ladderRung() == 3 && p.climbClipId() == 7012);
    PlayerInput back;
    back.move_z = -1;
    p.update(back, 0, FixedStep::kStep, w.col());
    CHECK(p.climbClipId() == 7022);
    PlayerInput weak;  // a slight push does not climb
    weak.move_z = 0.3f;
    for (int i = 0; i < 30; i++) p.update(none, 0, FixedStep::kStep, w.col());
    const int rung = p.ladderRung();
    for (int i = 0; i < 60; i++) p.update(weak, 0, FixedStep::kStep, w.col());
    CHECK(p.ladderRung() == rung && p.climbClipTime() == 0);
    AnimationState anim;
    anim.update(p, FixedStep::kStep);
    CHECK(anim.request().id == p.climbClipId() && anim.request().normalized);
    // refusals: too short for getting on and off, airborne, bad clips
    CharacterController q;
    q.setStart({0, 0, 0.6f}, 0, w.col());
    CHECK(q.setLadderClips(clips));
    CharacterController::LadderSpec low = ladder;
    low.top = 1.0f;
    CHECK(!q.startClimb(low, false));
    q.setStart({0, 3, 2.0f}, 0, w.col());                       // in the air
    CHECK(!q.grounded() && !q.startClimb(ladder, false));
    CharacterController::LadderClip bad[CharacterController::kLadderMoves];
    ladderTestClips(bad);
    bad[CharacterController::kLadderOnTop].turn[8] = 0.5f;       // getting on from above must turn round
    CHECK(!q.setLadderClips(bad));
    ladderTestClips(bad);
    bad[CharacterController::kLadderDownA].up[8] = 0.5f;          // a step down that climbs
    CHECK(!q.setLadderClips(bad));
    q.setStart({0, 0, 0.6f}, 0, w.col());
    CHECK(!q.startClimb(ladder, false));                        // the refused set turned ladders off
}

// The ladder clips of a converted character, as the app reads them (src/main.cpp ladderClips).
static bool realLadderClips(const CharacterData& c, CharacterController::LadderClip* out) {
    static const uint32_t kIds[CharacterController::kLadderMoves] = {7010, 7011, 7012, 7013, 7014,
                                                                     7020, 7021, 7022, 7023, 7024};
    for (int m = 0; m < CharacterController::kLadderMoves; m++) {
        int ai = -1;
        for (uint32_t i = 0; i < c.anim_count; i++) if (c.anims[i].id == kIds[m]) ai = int(i);
        if (ai < 0) return false;
        out[m] = CharacterController::LadderClip();
        out[m].clip_id = kIds[m];
        out[m].duration = c.anims[ai].duration;
        out[m].count = CharacterController::LadderClip::kMaxSamples;
        for (int k = 0; k < out[m].count; k++) {
            Vec3 d;
            float yaw = 0;
            if (!rootMotionDelta(c, uint32_t(ai), 0, out[m].duration * float(k) / float(out[m].count - 1), &d, &yaw)) return false;
            out[m].forward[k] = d.z;
            out[m].up[k] = d.y;
            out[m].turn[k] = yaw;
        }
    }
    return true;
}

// The asylum's two ladders with the Knight's clips on the real collision: from the floor before the
// foot up onto the top floor, and from there down again; standing clear of the walls at both ends.
static void real_ladders(const std::string& path) {
    CollisionData data;
    CharacterData knight;
    if (loadCollision((path + "/collision.dsc").c_str(), &data) != LoadError::None ||
        loadCharacter((path + "/chars/c0000/c0000.dsa").c_str(), &knight) != LoadError::None) {
        printf("real ladders: skipped (gameplay set absent)\n");
        freeCollision(&data);
        return;
    }
    CollisionWorld engine; CHECK(engine.init(&data)); StaticWorldCollision legacy; CHECK(legacy.bind(&engine));
    CollisionQuery query; CHECK(query.init(&engine)); EngineWorldCollision api; CHECK(api.bind(&query));
    const WorldCollision& w = g_engine_api ? static_cast<const WorldCollision&>(api) : legacy;
    NavMesh nav; CHECK(nav.init(&data));
    LadderSet ladders; CHECK(ladders.build(nav) == 2);
    CharacterController::LadderClip clips[CharacterController::kLadderMoves];
    CHECK(realLadderClips(knight, clips));
    for (uint32_t i = 0; i < ladders.count(); i++) {
        const Ladder& l = ladders.ladder(i);
        CharacterController p;
        CHECK(p.setLadderClips(clips));
        const float face_yaw = std::atan2(-l.facing.x, -l.facing.z);
        p.setStart(l.foot - l.facing * 0.7f, face_yaw, &w);
        const float bottom = p.position().y;  // the collision floor (the navmesh's can be a little off)
        CHECK(p.grounded() && std::fabs(bottom - l.foot.y) < 0.25f);
        bool from_top = true;
        CHECK(ladders.findStart(p.position(), l.facing, &from_top) == int(i) && !from_top);
        CharacterController::LadderSpec spec;
        spec.foot = l.foot; spec.facing = l.facing; spec.top = l.top;
        CHECK(p.startClimb(spec, false, &w));
        climbFor(p, 1.0f, 30, &w);
        Vec3 at = p.position(), checked = at;
        w.resolveCapsule(&checked, p.settings().radius, p.settings().height);
        CHECK(p.state() == CharacterState::Idle && p.grounded() && std::fabs(at.y - l.top) < 0.25f &&
              dot(at - l.foot, l.facing) > 0.3f && length(checked - at) < 0.03f);
        // a few frames standing: still there (it got off onto the floor, no drop at the end; the upper
        // ladder's top edge settles the capsule by 4 cm)
        for (int k = 0; k < 30; k++) p.update({}, 0, FixedStep::kStep, &w);
        CHECK(p.grounded() && length(p.position() - at) < 0.06f);
        // turn back to the drop and climb down
        p.setStart(p.position(), face_yaw + 3.14159265f, &w);
        CHECK(ladders.findStart(p.position(), l.facing * -1.0f, &from_top) == int(i) && from_top);
        CHECK(p.startClimb(spec, true, &w));
        climbFor(p, -1.0f, 30, &w);
        at = p.position();
        checked = at;
        w.resolveCapsule(&checked, p.settings().radius, p.settings().height);
        CHECK(p.state() == CharacterState::Idle && p.grounded() && std::fabs(at.y - bottom) < 0.01f &&
              dot(at - l.foot, l.facing) < -0.2f && length(checked - at) < 0.03f);
        printf("real ladder %u: %d rungs, up to %.2f and down to %.2f (%s)\n", i, p.ladderRungs() + 1, l.top, at.y,
               g_engine_api ? "engine API" : "legacy grid");
    }
    query.shutdown(); engine.shutdown(); freeCharacter(&knight); freeCollision(&data);
}

// --- follow camera and lock-on ---------------------------------------------------------------------

// The app's frame: controller ticks on the fixed clock (the camera's orbit yaw as their camera yaw),
// the lock, then the camera. Records the largest turn of the camera in one frame and checks that the
// eye is never behind geometry: head to focus and focus to eye clear (what the camera guarantees),
// and counts frames whose eye is hidden from the head itself (corners).
struct CameraRig {
    const WorldCollision* w = nullptr;
    CharacterController p;
    ThirdPersonCamera c;
    TargetLock lock;
    FixedStep clock;
    Vec3 target;                 // feet of the lock target (the test moves it)
    LockTargetState target_state = LockTargetState::Active;
    float max_turn = 0, max_view_turn = 0;  // largest orbit / view yaw change in one frame
    int blocked = 0, corners = 0, frames = 0;
    uint32_t lock_rays = 0;
    void start(const WorldCollision* world, Vec3 feet, float yaw) {
        w = world; p.setStart(feet, yaw, w); c.reset(p.position(), yaw, w); clock.reset();
        max_turn = max_view_turn = 0; blocked = corners = frames = 0; lock_rays = 0;
    }
    bool acquire(const LockCandidate* cands, uint32_t n) {
        const int t = lock.acquire(cands, n, p.position(), c.position(), forwardFromAngles(c.yaw(), c.pitch()), w);
        lock_rays += lock.raysLastCall();
        if (t >= 0) c.setLockTarget(lock.targetPoint());
        return t >= 0;
    }
    void frame(PlayerInput in, float dt, OrbitInput orbit = {}) {
        if (lock.locked()) {
            const bool kept = lock.update(target_state, target, p.position(), dt, w);
            lock_rays += lock.raysLastCall();
            if (!kept) c.clearLockTarget();
        }
        const int steps = clock.advance(dt);
        for (int i = 0; i < steps; i++) {
            in.lock_on = lock.locked();
            in.lock_target = lock.targetFeet();
            p.update(in, c.orbitYaw(), FixedStep::kStep, w);
            in.roll = in.jump = false;
        }
        if (lock.locked()) c.setLockTarget(lock.targetPoint());
        CameraSubject s;
        s.feet = p.position();
        s.yaw = p.yaw();
        const CharacterState st = p.state();
        s.moving = st == CharacterState::Moving || st == CharacterState::Running || st == CharacterState::Climbing;
        s.hold = st == CharacterState::Rolling || st == CharacterState::Acting || st == CharacterState::Jumping ||
                 st == CharacterState::Staggered || st == CharacterState::Dead;
        const float oy = c.orbitYaw(), vy = c.yaw();
        c.update(s, orbit, dt, w);
        max_turn = std::fmax(max_turn, std::fabs(std::remainder(c.orbitYaw() - oy, 6.2831853f)));
        max_view_turn = std::fmax(max_view_turn, std::fabs(std::remainder(c.yaw() - vy, 6.2831853f)));
        const Vec3 head = p.position() + Vec3(0, c.settings().height, 0);
        blocked += !clear(head, c.focus()) || !clear(c.focus(), c.position());
        corners += !clear(head, c.position());
        frames++;
    }
    bool clear(const Vec3& a, const Vec3& b) const {
        const Vec3 d = b - a;
        const float len = length(d);
        SurfaceHit hit;
        return len < 1e-3f || !w->raycast(a, d * (1.0f / len), len, &hit) || hit.distance >= len - 0.02f;
    }
    // stick that walks towards a world direction whatever the camera does (a player steering there)
    PlayerInput toward(Vec3 dir, bool run = false) const {
        const Vec3 f = forwardFromAngles(c.orbitYaw(), 0), r = cross(f, Vec3(0, 1, 0));
        PlayerInput in; in.move_z = dot(dir, f); in.move_x = dot(dir, r); in.run = run;
        return in;
    }
    void steer(Vec3 dir, float seconds, float dt, bool run = false) {
        for (float t = 0; t < seconds - 1e-4f; t += dt) frame(toward(dir, run), dt);
    }
    void run(PlayerInput in, float seconds, float dt, OrbitInput orbit = {}) {
        for (float t = 0; t < seconds - 1e-4f; t += dt) frame(in, dt, orbit);
    }
    float behind() const { return std::fabs(std::remainder(c.orbitYaw() - p.yaw(), 6.2831853f)); }  // 0: camera behind
    // a point's angles from the view centre: horizontal and vertical (radians)
    void viewAngles(const Vec3& point, float* h, float* v) const {
        const Vec3 f = forwardFromAngles(c.yaw(), c.pitch()), r = normalize(cross(f, Vec3(0, 1, 0))), u = cross(r, f);
        const Vec3 d = point - c.position();
        *h = std::atan2(dot(d, r), dot(d, f));
        *v = std::atan2(dot(d, u), dot(d, f));
    }
    bool inView(const Vec3& point) const {  // 55 deg vertical fov at 400 / 240: half angles 27.5 and 41.4 deg
        float h, v;
        viewAngles(point, &h, &v);
        return std::fabs(h) < 0.70f && std::fabs(v) < 0.46f;
    }
};

static void follow_camera() {
    const float pi = 3.14159265f, dt = 1.0f / 30;
    const CameraSettings cs;
    const float cap = cs.max_turn_rate * dt + 1e-5f;
    TestWorld w; w.floor(); w.bind();
    CameraRig r;
    // straight ahead: no turn; a 90 degree turn (steering towards +x): behind the character within 4 s,
    // never faster than the cap, and the start waits for nothing (the character never stopped)
    r.start(w.col(), {0, 0, 0}, 0);
    r.steer({0, 0, -1}, 1.0f, dt);
    CHECK(std::fabs(r.c.orbitYaw()) < 1e-4f && r.p.state() == CharacterState::Moving);
    r.steer({1, 0, 0}, 0.2f, dt);
    CHECK(std::fabs(std::remainder(r.p.yaw() + pi / 2, 2 * pi)) < 0.05f);   // the character turned
    CHECK(std::fabs(r.c.orbitYaw()) < 0.25f);                                // the camera only began to
    r.steer({1, 0, 0}, 4.0f, dt);
    CHECK(r.behind() < 0.06f && r.max_turn <= cap && r.blocked == 0 && r.corners == 0);
    // 180 degrees (steering back towards the camera): the camera does not swing round
    r.start(w.col(), {0, 0, 0}, 0);
    r.steer({0, 0, -1}, 1.0f, dt);
    r.steer({0, 0, 1}, 3.0f, dt);
    CHECK(std::fabs(std::remainder(r.p.yaw() - pi, 2 * pi)) < 0.05f);      // walks towards the camera
    CHECK(std::fabs(r.c.orbitYaw()) < 0.35f);                                // camera still looks along -z
    CHECK(r.p.position().z > 4.0f && r.blocked == 0);
    // standing, and turning on the spot by short pushes of the stick: the camera stays
    const float before = r.c.orbitYaw();
    r.run({}, 5.0f, dt);
    CHECK(std::fabs(r.c.orbitYaw() - before) < 1e-5f && r.p.state() == CharacterState::Idle);
    for (int i = 0; i < 6; i++) {
        r.steer(forwardFromAngles(1.1f * float(i), 0), 0.1f, dt);
        r.run({}, 0.6f, dt);
    }
    CHECK(std::fabs(r.c.orbitYaw() - before) < 1e-5f && r.behind() > 0.5f);
    // ... and it stops with the character in the middle of its turn
    r.start(w.col(), {0, 0, 0}, 0);
    r.steer({1, 0, 0}, 1.2f, dt);
    const float turning = r.c.orbitYaw();
    CHECK(std::fabs(turning) > 0.1f && r.behind() > 0.2f);
    r.run({}, 2.0f, dt);
    CHECK(std::fabs(std::remainder(r.c.orbitYaw() - turning, 2 * pi)) < 0.06f);
    // the camera speed of the player works above a full stick too: five times the speed, five times the turn
    for (float speed : {1.0f, 5.0f, 10.0f}) {
        r.start(w.col(), {0, 0, 0}, 0);
        r.run({}, 0.1f, dt, OrbitInput{speed, 0});
        CHECK(std::fabs(r.c.orbitYaw() - speed * cs.manual_turn_rate * 0.1f) < 1e-3f);
    }
    // the orbit buttons turn it; standing still afterwards it stays where it was put
    r.start(w.col(), {0, 0, 0}, 0);
    r.run({}, 0.5f, dt, OrbitInput{1, 0});
    const float put = r.c.orbitYaw();
    r.run({}, 2.0f, dt);
    CHECK(std::fabs(std::remainder(put - r.c.orbitYaw(), 2 * pi)) < 1e-5f && r.behind() > 0.8f);
    // ... until the character walks: then it comes back behind
    r.steer(forwardFromAngles(r.p.yaw(), 0), 4.0f, dt);
    if (r.behind() >= 0.1f) printf("camera after the walk: %.3f rad off\n", double(r.behind()));
    CHECK(r.behind() < 0.1f);
    // running with turns every 1.5 s: smooth, never behind a wall
    r.start(w.col(), {0, 0, 0}, 0);
    r.max_turn = 0;
    for (int leg = 0; leg < 4; leg++) r.steer(forwardFromAngles(0.6f * float(leg) * (leg % 2 ? -1.0f : 1.0f), 0), 1.2f, dt, true);
    CHECK(r.p.state() == CharacterState::Running); CHECK(r.max_turn <= cap); CHECK(r.blocked == 0); CHECK(r.corners == 0);
    // frame-rate independence: the same 3 s walk at 30 and 60 frames per second
    float yaw30 = 0, yaw60 = 0;
    for (int pass = 0; pass < 2; pass++) {
        CameraRig q;
        q.start(w.col(), {0, 0, 0}, 0);
        q.steer({1, 0, -1}, 3.0f, pass ? 1.0f / 60 : 1.0f / 30);
        (pass ? yaw60 : yaw30) = q.c.orbitYaw();
    }
    CHECK(std::fabs(yaw30 - yaw60) < 0.035f);
    // recenter (D-Pad up with no target): behind the facing at the capped rate
    r.start(w.col(), {0, 0, 0}, 0);
    r.run({}, 0.5f, dt, OrbitInput{1, 0});
    r.c.recenter();
    CHECK(r.c.recentering());
    r.max_turn = 0;
    r.run({}, 1.5f, dt);
    CHECK(r.behind() < 0.03f && !r.c.recentering() && r.max_turn <= cap);
}

// Evades, jumps and actions hold the camera's yaw; it resumes recenter_delay after they end.
static void follow_camera_holds() {
    const float pi = 3.14159265f, dt = 1.0f / 30;
    TestWorld w; w.floor(); w.bind();
    CharacterController::EvadeClip clips[3] = {evadeClip(701, pi), evadeClip(702, pi / 2), evadeClip(703, -pi / 2)};
    CameraRig r;
    auto heldDuring = [&](CharacterState state) {
        int frames = 0;
        float yaw = r.c.orbitYaw();
        bool held = true;
        while (r.p.state() == state && frames++ < 200) {
            r.frame({}, dt);
            held &= std::fabs(r.c.orbitYaw() - yaw) < 1e-6f;
            yaw = r.c.orbitYaw();
        }
        return held && frames > 3;
    };
    // backstep and sidestep after a turn the camera has not caught up with
    for (int side = 0; side < 2; side++) {
        r.start(w.col(), {0, 0, 0}, 0);
        CHECK(r.p.setEvadeClips(clips, 3) == 3);
        r.steer({1, 0, 0}, 0.6f, dt);
        PlayerInput roll = side ? r.toward({1, 0, 0}) : PlayerInput();
        roll.roll = true;
        r.frame(roll, dt);
        CHECK(r.p.state() == CharacterState::Rolling);
        CHECK(heldDuring(CharacterState::Rolling));
        const float yaw = r.c.orbitYaw();
        r.run({}, 0.2f, dt);
        CHECK(std::fabs(r.c.orbitYaw() - yaw) < 1e-6f);   // recenter_delay after the evade
        CHECK(r.blocked == 0);
    }
    // running jump
    r.start(w.col(), {0, 0, 0}, 0);
    r.steer({1, 0, 0}, 0.6f, dt, true);
    PlayerInput jump = r.toward({1, 0, 0}, true);
    jump.jump = true;
    r.frame(jump, dt);
    CHECK(r.p.state() == CharacterState::Jumping);
    int frames = 0;
    float yaw = r.c.orbitYaw();
    bool held = true;
    while (r.p.state() == CharacterState::Jumping && frames++ < 100) {
        r.frame(r.toward({1, 0, 0}, true), dt);
        held &= std::fabs(r.c.orbitYaw() - yaw) < 1e-6f || r.p.state() != CharacterState::Jumping;
        yaw = r.c.orbitYaw();
    }
    CHECK(held && frames > 5 && r.blocked == 0);
    // opening a door (an action)
    r.start(w.col(), {0, 0, 0}, 0);
    r.steer({1, 0, 0}, 0.6f, dt);
    CharacterController::ActionClip push;
    push.clip_id = 7110; push.duration = 2.0f;
    CHECK(r.p.startAction(push, r.p.position(), pi));
    CHECK(heldDuring(CharacterState::Acting));
}

// Walls: the eye comes in at once and goes back out gradually; stairs; a narrow corridor.
static void camera_collision() {
    const float dt = 1.0f / 30;
    const CameraSettings cs;
    // a wall 1.5 m behind the character
    TestWorld w; w.floor(); w.wall(1.5f); w.bind();
    CameraRig r;
    r.start(w.col(), {0, 0, 0}, 0);
    CHECK(r.c.collisionDistance() < 1.5f - cs.probe_radius + 0.01f && r.c.position().z < 1.5f);
    float last = r.c.collisionDistance(), max_rise = 0;
    for (int i = 0; i < 120; i++) {
        r.frame(r.toward({0, 0, -1}), dt);
        CHECK(r.c.position().z < 1.5f);
        max_rise = std::fmax(max_rise, r.c.collisionDistance() - last);
        last = r.c.collisionDistance();
    }
    CHECK(std::fabs(r.c.collisionDistance() - cs.distance) < 0.02f);    // back to the full distance
    CHECK(max_rise < 0.25f && r.blocked == 0);                           // gradually (it walked 2.2 m/s)
    // backing up to the wall again pulls the eye in within the frame
    r.run(r.toward({0, 0, 1}), 0.1f, dt);
    r.steer({0, 0, 1}, 3.0f, dt);
    CHECK(r.c.position().z < 1.5f && r.blocked == 0);
    // stairs up and down (12 risers of 0.16 m): the focus rises smoothly, never behind a step
    TestWorld st;
    st.floor(0, 0, 90);
    for (int k = 0; k < 12; k++) {
        float y = 0.16f * float(k + 1), z0 = -0.33f * float(k), z1 = z0 - 0.33f;
        st.quad({-10, y - 0.16f, z0}, {10, y - 0.16f, z0}, {10, y, z0}, {-10, y, z0});
        if (k < 11) st.quad({-10, y, z1}, {-10, y, z0}, {10, y, z0}, {10, y, z1});
        else st.quad({-10, y, -90}, {-10, y, z0}, {10, y, z0}, {10, y, -90});
    }
    st.bind();
    r.start(st.col(), {0, 0, 3.0f}, 0);
    float max_dy = 0, fy = r.c.focus().y, max_feet_dy = 0, feet_y = r.p.position().y;
    auto track = [&]() {
        max_dy = std::fmax(max_dy, std::fabs(r.c.focus().y - fy));
        max_feet_dy = std::fmax(max_feet_dy, std::fabs(r.p.position().y - feet_y));
        fy = r.c.focus().y;
        feet_y = r.p.position().y;
    };
    for (int i = 0; i < 150; i++) {
        r.frame(r.toward({0, 0, -1}), dt);
        track();
    }
    CHECK(std::fabs(r.p.position().y - 1.92f) < 0.03f);
    for (int i = 0; i < 150; i++) {
        r.frame(r.toward({0, 0, 1}), dt);
        track();
    }
    CHECK(std::fabs(r.p.position().y) < 0.03f);
    CHECK(max_dy < 0.08f && max_dy < 0.5f * max_feet_dy);   // the steps' jolts are smoothed out
    CHECK(r.blocked == 0);
    // a corridor 1.6 m wide with a 2.6 m ceiling: the eye stays inside while walking, turning round
    // and swinging the camera into the walls
    TestWorld cor;
    cor.floor();
    cor.quad({-0.8f, 0, -60}, {-0.8f, 0, 60}, {-0.8f, 3, 60}, {-0.8f, 3, -60});
    cor.quad({0.8f, 0, -60}, {0.8f, 3, -60}, {0.8f, 3, 60}, {0.8f, 0, 60});
    cor.quad({-5, 2.6f, -60}, {5, 2.6f, -60}, {5, 2.6f, 60}, {-5, 2.6f, 60});
    cor.bind();
    r.start(cor.col(), {0, 0, 0}, 0);
    bool inside = true;
    auto check_inside = [&]() { inside &= std::fabs(r.c.position().x) < 0.8f && r.c.position().y < 2.6f; };
    for (int i = 0; i < 90; i++) { r.frame(r.toward({0, 0, -1}), dt); check_inside(); }
    for (int i = 0; i < 90; i++) { r.frame(r.toward({0, 0, 1}), dt); check_inside(); }
    float lowest = 0;
    for (int i = 0; i < 120; i++) {
        r.frame({}, dt, OrbitInput{1, 0});
        check_inside();
        lowest = std::fmin(lowest, r.c.orbitPitch());
    }
    CHECK(inside && r.blocked == 0);
    CHECK(r.c.collisionDistance() < 1.0f);   // side-on in a corridor the eye is close ...
    CHECK(lowest < cs.pitch - 0.2f);         // ... and looks down over the head
}

static void lock_on() {
    const float pi = 3.14159265f, dt = 1.0f / 30;
    const CameraSettings cs;
    const float cap = cs.max_turn_rate * dt + 1e-5f;
    // a wall segment (x 4..8 at z = -5) that hides what stands behind it
    TestWorld w; w.floor();
    w.quad({4, 0, -5}, {8, 0, -5}, {8, 4, -5}, {4, 4, -5});
    w.bind();
    TargetLock lock;
    ThirdPersonCamera c;
    c.reset({0, 0, 0}, 0, w.col());
    const Vec3 view = forwardFromAngles(c.yaw(), c.pitch());
    // centre beats off-centre; behind the camera, beyond 12 m and hidden are left out
    LockCandidate a[] = {{1, {3, 0, -6}}, {2, {0, 0, 5}}, {3, {0, 0, -6}}, {4, {0, 0, -13}}, {6, {7, 0, -8}}};
    CHECK(lock.acquire(a, 5, {0, 0, 0}, c.position(), view, w.col()) == 3 && lock.locked());
    CHECK(std::fabs(lock.distance() - 6) < 1e-4f && lock.raysLastCall() == 1 && lock.lastLoss() == LockLoss::None);
    lock.release(LockLoss::Manual);
    CHECK(!lock.locked() && lock.lastLoss() == LockLoss::Manual);
    LockCandidate b[] = {{2, {0, 0, 5}}, {4, {0, 0, -13}}, {6, {7, 0, -8}}};   // hidden one only: none
    CHECK(lock.acquire(b, 3, {0, 0, 0}, c.position(), view, w.col()) == -1 && !lock.locked() && lock.raysLastCall() == 1);
    CHECK(lock.acquire(nullptr, 0, {0, 0, 0}, c.position(), view, w.col()) == -1);
    // the nearer of two in line; mirror images: the lower id, whatever the order
    LockCandidate line[] = {{8, {0, 0, -9}}, {9, {0, 0, -4}}};
    CHECK(lock.acquire(line, 2, {0, 0, 0}, c.position(), view, w.col()) == 9);
    lock.release(LockLoss::Manual);
    LockCandidate mirror[] = {{7, {-2, 0, -6}}, {5, {2, 0, -6}}};
    LockCandidate mirror2[] = {{5, {2, 0, -6}}, {7, {-2, 0, -6}}};
    CHECK(lock.acquire(mirror, 2, {0, 0, 0}, c.position(), view, w.col()) == 5);
    lock.release(LockLoss::Manual);
    CHECK(lock.acquire(mirror2, 2, {0, 0, 0}, c.position(), view, w.col()) == 5);
    lock.release(LockLoss::Manual);
    // many hidden candidates: at most max_rays rays
    LockCandidate hidden[10];
    for (int i = 0; i < 10; i++) hidden[i] = {i, {5.8f + 0.4f * float(i), 0, -7}};
    CHECK(lock.acquire(hidden, 10, {0, 0, 0}, c.position(), view, w.col()) == -1 && lock.raysLastCall() == lock.settings().max_rays);

    // the lock-on view: the camera turns to look past the player at the target, both stay in view
    CameraRig r;
    r.start(w.col(), {0, 0, 0}, 0);
    r.target = {-5, 0, -5};
    LockCandidate t1[] = {{11, r.target}};
    CHECK(r.acquire(t1, 1) && r.c.mode() == CameraMode::LockOn);
    r.run({}, 2.0f, dt);
    const float to_target = std::atan2(5.0f, 5.0f);   // yaw facing (-5, -5)
    CHECK(std::fabs(std::remainder(r.p.yaw() - to_target, 2 * pi)) < 0.02f);           // the player faces it
    CHECK(std::fabs(std::remainder(r.c.orbitYaw() - to_target, 2 * pi)) < 0.02f);      // the camera looks past
    CHECK(r.inView(r.p.position() + Vec3(0, 1.5f, 0)) && r.inView(r.target + Vec3(0, 1.1f, 0)));
    CHECK(r.max_turn <= cap && r.max_view_turn < 0.3f);
    float h0, v_head, v_chest;                         // the target's chest shows above the player's head
    r.viewAngles(r.p.position() + Vec3(0, 1.75f, 0), &h0, &v_head);
    r.viewAngles(r.target + Vec3(0, 1.1f, 0), &h0, &v_chest);
    CHECK(v_chest > v_head + 0.03f && std::fabs(r.c.orbitPitch() - cs.lock_pitch) < 0.01f);
    // strafing round it (stick right): facing the target all the way, both in view, strafe clip
    AnimationState anim;
    AnimationClips clips; clips.walk_back = 201; clips.walk_left = 202; clips.walk_right = 203;
    anim.setClips(clips);
    PlayerInput strafe; strafe.move_x = 1;
    bool facing = true, both = true, right_clip = true;
    for (int i = 0; i < 120; i++) {
        r.frame(strafe, dt);
        anim.update(r.p, dt);
        const Vec3 d = r.target - r.p.position();
        facing &= std::fabs(std::remainder(r.p.yaw() - std::atan2(-d.x, -d.z), 2 * pi)) < 0.12f;
        both &= r.inView(r.p.position() + Vec3(0, 1.5f, 0)) && r.inView(r.target + Vec3(0, 1.1f, 0));
        right_clip &= r.p.strafing() && r.p.walkDirection().x > 0.95f && anim.request().id == 203;
    }
    const float around = length(r.target - r.p.position());
    CHECK(facing && both && right_clip && around > 6.5f && around < 8.5f);
    CHECK(r.max_turn <= cap && r.blocked == 0 && r.lock.locked());
    // walking back: no turn round, the back-step clip, the distance grows
    PlayerInput back; back.move_z = -1;
    facing = true;
    for (int i = 0; i < 45; i++) {
        r.frame(back, dt);
        anim.update(r.p, dt);
        const Vec3 d = r.target - r.p.position();
        facing &= std::fabs(std::remainder(r.p.yaw() - std::atan2(-d.x, -d.z), 2 * pi)) < 0.12f;
    }
    CHECK(facing && r.p.walkDirection().z < -0.95f && anim.request().id == 201 && length(r.target - r.p.position()) > around + 2.5f);
    // running locked on goes where the stick points (no running strafe)
    PlayerInput run; run.move_x = 1; run.run = true;
    r.run(run, 0.5f, dt);
    const Vec3 rf = forwardFromAngles(r.c.orbitYaw(), 0), rr = cross(rf, Vec3(0, 1, 0));
    CHECK(r.p.state() == CharacterState::Running && !r.p.strafing() && dot(forwardFromAngles(r.p.yaw(), 0), rr) > 0.9f);
    // line of sight: about seven checks a second, not every frame
    r.lock_rays = 0;
    r.run({}, 3.0f, dt);
    CHECK(r.lock.locked() && r.lock_rays >= 18 && r.lock_rays <= 21);
    // evading locked on goes along the stick relative to the camera, the facing kept with a sidestep
    CharacterController::EvadeClip ev[3] = {evadeClip(701, pi), evadeClip(702, pi / 2), evadeClip(703, -pi / 2)};
    CHECK(r.p.setEvadeClips(ev, 3) == 3);
    const Vec3 at = r.p.position();
    const Vec3 cam_right = cross(forwardFromAngles(r.c.orbitYaw(), 0), Vec3(0, 1, 0));
    PlayerInput dodge; dodge.move_x = 1; dodge.roll = true;
    const float yaw_before = r.p.yaw();
    r.frame(dodge, dt);
    CHECK(r.p.state() == CharacterState::Rolling && (r.p.evadeClipId() == 702 || r.p.evadeClipId() == 703));
    CHECK(std::fabs(std::remainder(r.p.yaw() - yaw_before, 2 * pi)) < 0.15f);
    r.run({}, 1.6f, dt);
    CHECK(dot(r.p.position() - at, cam_right) > 2.0f);

    // losing it: hidden briefly is kept, hidden for long is released
    r.start(w.col(), {6, 0, 0}, 0);
    r.target = {6, 0, -4};
    LockCandidate t2[] = {{12, r.target}};
    CHECK(r.acquire(t2, 1));
    r.run({}, 0.5f, dt);
    r.target = {6, 0, -7};             // behind the wall segment for 0.4 s
    r.run({}, 0.4f, dt);
    CHECK(r.lock.locked() && r.lock.occluded());
    r.target = {6, 0, -4};
    r.run({}, 0.5f, dt);
    CHECK(r.lock.locked() && !r.lock.occluded() && r.lock.hiddenTime() == 0);
    r.target = {6, 0, -7};
    r.run({}, 0.6f, dt);
    CHECK(r.lock.locked());            // not yet: lost_time is 0.75 s
    r.run({}, 0.5f, dt);
    CHECK(!r.lock.locked() && r.lock.lastLoss() == LockLoss::Occluded && r.c.mode() == CameraMode::Follow);
    // after a release the camera does not jump, and the aim drifts back to the character
    r.max_turn = r.max_view_turn = 0;
    r.run({}, 1.5f, dt);
    CHECK(r.max_turn <= cap && r.max_view_turn < 0.15f && length(r.c.lookPoint() - r.c.focus()) < 0.05f);
    // too far, dead, inactive
    r.start(w.col(), {0, 0, 0}, 0);
    r.target = {0, 0, -10};
    LockCandidate t3[] = {{13, r.target}};
    CHECK(r.acquire(t3, 1));
    r.target = {0, 0, -14.5f};
    r.run({}, 0.2f, dt);
    CHECK(r.lock.locked());
    r.target = {0, 0, -15.5f};
    r.frame({}, dt);
    CHECK(!r.lock.locked() && r.lock.lastLoss() == LockLoss::TooFar);
    r.target = {0, 0, -8};
    LockCandidate t4[] = {{14, r.target}};
    CHECK(r.acquire(t4, 1));
    r.target_state = LockTargetState::Dead;
    r.frame({}, dt);
    CHECK(!r.lock.locked() && r.lock.lastLoss() == LockLoss::TargetDead && r.c.mode() == CameraMode::Follow);
    r.target_state = LockTargetState::Active;
    CHECK(r.acquire(t4, 1));
    r.target_state = LockTargetState::Inactive;
    r.frame({}, dt);
    CHECK(!r.lock.locked() && r.lock.lastLoss() == LockLoss::TargetInactive);
    CHECK(std::string(lockLossName(LockLoss::Occluded)) == "hidden");
    // unlocked again, the player turns with the stick as before
    r.target_state = LockTargetState::Active;
    PlayerInput side; side.move_x = 1;
    r.run(side, 0.5f, dt);
    CHECK(!r.p.strafing() && std::fabs(std::remainder(r.p.yaw() - (r.c.orbitYaw() - pi / 2), 2 * pi)) < 0.2f);
}

// The asylum: walking from the MSB start in eight directions with the follow camera (never behind
// geometry), and locking onto each Hollow from 4 m away (c2500 instances, the real collision).
static void real_camera(const std::string& path) {
    SceneData s;
    CollisionData data;
    CharacterData hollow;
    if (loadScene((path + "/scene.dsm").c_str(), &s) != LoadError::None ||
        loadCollision((path + "/collision.dsc").c_str(), &data) != LoadError::None ||
        loadCharacter((path + "/chars/c2500/c2500.dsa").c_str(), &hollow) != LoadError::None) {
        printf("real camera: skipped (gameplay set absent)\n");
        return;
    }
    CollisionWorld engine; CHECK(engine.init(&data)); StaticWorldCollision legacy; CHECK(legacy.bind(&engine));
    CollisionBvh bvh; CollisionQuery query; CollisionQueryConfig cfg;
    if (loadCollisionBvh((path + "/collision.bvh").c_str(), data, &bvh) == LoadError::None) cfg.bvh = &bvh;
    CHECK(query.init(&engine, cfg)); EngineWorldCollision api; CHECK(api.bind(&query));
    const WorldCollision& w = g_engine_api ? static_cast<const WorldCollision&>(api) : legacy;
    const float dt = 1.0f / 30;
    int blocked = 0, corners = 0, frames = 0;
    for (int direction = 0; direction < 8; direction++) {
        CameraRig r;
        r.start(&w, vec3(s.info->start_pos) - Vec3(0, 1.7f, 0), s.info->start_yaw);
        const float yaw = s.info->start_yaw + 0.785398f * float(direction);
        r.steer(forwardFromAngles(yaw, 0), 3.0f, dt, direction % 2 == 1);
        r.steer(forwardFromAngles(yaw + 1.5f, 0), 2.0f, dt);
        r.run({}, 0.6f, dt, OrbitInput{1, 0});
        blocked += r.blocked; corners += r.corners; frames += r.frames;
    }
    CHECK(blocked == 0);
    // lock-on from 4 m: the first spot round each Hollow where the player stands on the floor in sight of it
    LockCandidate cands[TargetLock::kMaxCandidates];
    uint32_t n = 0;
    for (uint32_t i = 0; i < hollow.instance_count && n < TargetLock::kMaxCandidates; i++)
        cands[n++] = LockCandidate{int(i), vec3(hollow.instances[i].pos)};
    int placed = 0, picked = 0, exact = 0, twins = 0, kept = 0;
    for (uint32_t i = 0; i < n; i++) {
        for (int k = 0; k < 8; k++) {
            const Vec3 off = forwardFromAngles(0.785398f * float(k), 0) * 4.0f;
            CameraRig r;
            r.start(&w, cands[i].feet + off + Vec3(0, 0.3f, 0), std::atan2(off.x, off.z));
            const Vec3 settled = r.p.position();
            if (!r.p.grounded() || std::fabs(settled.y - cands[i].feet.y) > 0.6f ||
                length(settled - (cands[i].feet + off)) > 0.3f ||
                !r.clear(settled + Vec3(0, 1.5f, 0), cands[i].feet + Vec3(0, 1.1f, 0)) || r.blocked)
                continue;
            placed++;
            r.target = cands[i].feet;
            if (!r.acquire(cands, n)) break;
            picked++;
            // that Hollow, or one placed on the same spot (the MSB has four such pairs: a tie, the lower id wins)
            exact += length(cands[r.lock.target()].feet - cands[i].feet) < 0.05f;
            twins += r.lock.target() != int(i);
            r.target = cands[r.lock.target()].feet;
            PlayerInput strafe; strafe.move_x = 1;
            r.run(strafe, 2.0f, dt);
            kept += r.lock.locked();
            blocked += r.blocked;
            break;
        }
    }
    CHECK(placed >= 12); CHECK(picked == placed); CHECK(exact == placed); CHECK(blocked == 0);
    printf("real camera (%s): %d frames, eye never behind geometry, hidden from the head at %d corners; "
           "lock-on at %d Hollows: picked %d (that one %d, its twin on the same spot %d), held while strafing %d\n",
           g_engine_api ? "engine API" : "legacy grid", frames, corners, placed, picked, exact, twins, kept);
    freeCharacter(&hollow);
    query.shutdown(); engine.shutdown(); if (cfg.bvh) freeCollisionBvh(&bvh); freeCollision(&data); freeScene(&s);
}

// The gameplay CSV through the engine's async writer: a row the full queue drops is lost (the writer
// counts and reports it), the trace keeps going and later rows arrive in order.
struct TraceSink : WriterSink {
    std::string data[AsyncWriter::kMaxStreams];
    bool open(int s, const char*) override { data[s].clear(); return true; }
    bool write(int s, const void* d, uint32_t n) override { data[s].append(static_cast<const char*>(d), n); return true; }
    bool flush(int) override { return true; }
    bool close(int) override { return true; }
};

static void trace_through_writer() {
    TraceSink sink; AsyncWriter w;
    CHECK(w.init(4096, &sink));
    const int log = w.open("log", 0);
    setDefaultWriter(&w);
    GameplayTrace trace; CHECK(trace.start("gameplay.csv"));
    TestWorld tw; tw.floor(); tw.bind();
    CharacterController player; player.setStart({0,0,0},0,tw.col());
    GameplayFrame f; f.frame = 1; trace.record(f, player, false);
    while (w.printLine(log, "filler %s", std::string(100, 'f').c_str())) {}
    while (w.printLine(log, "f")) {}
    const uint32_t dropped = w.stats().records_dropped;
    f.frame = 2; trace.record(f, player, false);  // dropped: no room
    CHECK(w.stats().records_dropped == dropped + 1 && trace.active() && !trace.failed());
    w.service(0, true);
    f.frame = 3; trace.record(f, player, false);
    w.service(0, true);
    trace.stop();
    setDefaultWriter(nullptr);
    w.closeAll();
    const std::string& csv = sink.data[1];
    CHECK(csv.compare(0, 6, "frame,") == 0 && csv.find("\n1,") != std::string::npos);
    CHECK(csv.find("\n2,") == std::string::npos && csv.find("\n3,") != std::string::npos);
    w.shutdown();
}

static void asylum_demon_source_policy() {
    // Enumerate all deterministic rolls: exact original ground-band distribution.
    for (const auto& band : boss_source::kBands) {
        int counts[7] = {};
        for (uint32_t roll=1; roll<=100; ++roll) {
            const auto plan = asylumAttackPlan(band.minimum, false, false, roll, 100);
            CHECK(plan.count >= 1 && plan.count <= 3);
            for (int i=0; i<7; ++i)
                for (const auto& action : boss_source::kActions)
                    if (action.act == boss_source::kActs[i] && plan.clips[0] == action.clips[0]) ++counts[i];
        }
        for (int i=0; i<7; ++i) CHECK(counts[i] == band.weights[i]);
    }
    auto p = asylumAttackPlan(5, false, false, 1, 10); CHECK(p.count==1 && p.clips[0]==3002);
    p = asylumAttackPlan(5, false, false, 1, 20); CHECK(p.count==2 && p.clips[1]==3011);
    p = asylumAttackPlan(5, false, false, 1, 21); CHECK(p.count==3 && p.clips[2]==3012);
    p = asylumAttackPlan(5, false, false, 100, 100); CHECK(p.count==2 && p.clips[1]==3013);
    p = asylumAttackPlan(8, false, false, 20, 100); CHECK(p.count==2 && p.clips[1]==3010);
    p = asylumAttackPlan(1, true, true, 15, 1); CHECK(!p.turn && p.clips[0]==3008);
    p = asylumAttackPlan(1, true, true, 16, 1); CHECK(!p.turn && p.clips[0]==3004);
    p = asylumAttackPlan(1, false, true, 16, 1); CHECK(!p.turn && p.clips[0]==3005);
    CHECK(asylumAttackPlan(NAN,false,false,1,1).count==0);
    CHECK(asylumAttackPlan(1,false,false,0,1).count==0);
    AsylumDemonController b; b.reset();b.enterEncounter();b.beginEntrance();
    AsylumDemonInput in;in.dt=.1f;in.clip_id=9060;in.clip_finished=true;b.update(in);
    in.clip_id=0;in.clip_finished=false;in.player_feet={0,0,5};in.target_distance=5;
    auto cmd=b.update(in);CHECK(cmd.play_clip && cmd.clip_id==3002); // seeded roll15, combo28
    in.clip_id=cmd.clip_id;
    for(int i=0;i<30;i++)CHECK(!b.update(in).play_clip); // no frame-driven duplicate restarts
    in.clip_finished=true;cmd=b.update(in);CHECK(cmd.play_clip && cmd.clip_id==3011);
    in.clip_id=cmd.clip_id;cmd=b.update(in);CHECK(cmd.play_clip && cmd.clip_id==3012);
    in.clip_id=cmd.clip_id;cmd=b.update(in);
    // Seeded third roll is in the source 20% SidewayMove branch, not a fixed idle cooldown.
    CHECK((cmd.clip_id==202 || cmd.clip_id==203) && b.state()==AsylumDemonState::SideStepping);
    in.clip_id=cmd.clip_id;in.clip_finished=false;
    for(int i=0;i<24;i++)CHECK(!b.update(in).play_clip);
    for(int i=0;i<4 && b.state()==AsylumDemonState::SideStepping;i++)cmd=b.update(in);
    CHECK(cmd.play_clip && b.state()!=AsylumDemonState::SideStepping);
    b.resetAfterPlayerDeath();in.target_distance=5;cmd=b.update(in);CHECK(cmd.clip_id==3002);
    in.player_alive=false;in.clip_id=3002;cmd=b.update(in);
    CHECK(cmd.play_clip && cmd.clip_id==0 && !cmd.enable_attacks);
    in.player_alive=true;in.clip_id=0;b.resetAfterPlayerDeath();
    cmd=b.update(in);CHECK(cmd.clip_id==3002 && b.hp()==813);
    CHECK(b.takeDamage(813));in.clip_id=2200;in.clip_finished=true;
    CHECK(b.update(in).victory);CHECK(!b.update(in).victory);
    // All first-visit variants have a source profile; return visit is not silently activated.
    int unarmed=0,bow=0,sword=0;
    for(const auto& h : asylum_source::kFirstVisitHollows) {
        unarmed+=h.npc==250020;bow+=h.npc==250021;sword+=h.npc==250022;
        CHECK(h.hp>0 && h.eye_distance>0 && h.fov>0);
    }
    CHECK(unarmed==5 && bow==2 && sword==3);
    CHECK(!asylum_source::firstVisitHollow(1810201));
}

// EMEVD11015112: contact or the wake region enables the AI in place (it wins over the nest
// trigger); the nest trigger enables it with nest and command 10, cleared by the wake region or
// contact; then nothing more until the next load/rest.
static void parish_passage_ambush() {
    using A=ParishPassageAmbush;
    A wait;CHECK(!wait.aiEnabled() && wait.eventRequest()==-1);
    CHECK(wait.tick(false,false,false)==A::None && wait.phase()==A::Phase::Waiting);
    CHECK(wait.tick(false,true,true)==A::EnableAi && wait.phase()==A::Phase::Complete && wait.aiEnabled() && wait.eventRequest()==-1);
    CHECK(wait.tick(true,true,true)==A::None);
    A hit;CHECK(hit.tick(true,false,false)==A::EnableAi && hit.phase()==A::Phase::Complete);
    A nest;CHECK(nest.tick(false,false,true)==(A::EnableAi|A::SetNest) && nest.aiEnabled() && nest.eventRequest()==10);
    CHECK(nest.tick(false,false,true)==A::None && nest.eventRequest()==10);
    CHECK(nest.tick(false,true,false)==A::ClearCommand && nest.phase()==A::Phase::Complete && nest.eventRequest()==-1);
    A nest_hit;nest_hit.tick(false,false,true);CHECK(nest_hit.tick(true,false,false)==A::ClearCommand && nest_hit.eventRequest()==-1);
    nest_hit.reset();CHECK(nest_hit.phase()==A::Phase::Waiting && !nest_hit.aiEnabled());
    CHECK(A::kSource.entity==1010111 && A::kSource.event==11015112 && A::kSource.command==10);
}

static void asylum_demon_controller() {
    AsylumDemonController boss;
    boss.reset();
    CHECK(boss.state() == AsylumDemonState::Inactive && boss.hp() == 813.0f);
    CHECK(boss.enterEncounter() && !boss.enterEncounter());
    AsylumDemonInput in; in.dt = 1.0f / 30.0f;
    AsylumDemonCommand cmd = boss.update(in);
    CHECK(boss.state() == AsylumDemonState::Standby && cmd.play_clip && cmd.clip_id == 9000 && cmd.loop);
    in.clip_id = 9000;
    for (int i = 0; i < 300; ++i) cmd = boss.update(in);
    CHECK(boss.state() == AsylumDemonState::Standby && !cmd.play_clip && !cmd.enable_attacks);
    CHECK(boss.beginEntrance() && boss.state() == AsylumDemonState::Entrance);
    in.clip_id = 9060; in.clip_finished = false;
    cmd = boss.update(in); CHECK(boss.state() == AsylumDemonState::Entrance && !cmd.enable_attacks);
    in.clip_finished = true;
    cmd = boss.update(in);
    CHECK(boss.state() == AsylumDemonState::Idle && cmd.play_clip && cmd.clip_id == 0 && cmd.enable_attacks && cmd.enable_hittable);
    in.clip_finished = false; in.clip_id = 0; in.player_feet = Vec3(0,0,15);
    cmd = boss.update(in);
    CHECK(boss.state() == AsylumDemonState::Approaching && cmd.play_clip && cmd.clip_id == 200);
    in.player_feet = Vec3(0,0,5.2f); in.clip_id = 200;
    cmd = boss.update(in);
    CHECK(boss.state() == AsylumDemonState::Attacking && cmd.play_clip && cmd.clip_id == 3007 && !cmd.loop);
    CHECK(!boss.takeDamage(0) && !boss.takeDamage(std::numeric_limits<float>::infinity()));
    CHECK(!boss.takeDamage(34.0f) && boss.hp() == 779.0f);
    CHECK(boss.takeDamage(779.0f) && boss.state() == AsylumDemonState::Dying);
    CHECK(!boss.takeDamage(1.0f));
    in.clip_id = 2200; in.clip_finished = true;
    cmd = boss.update(in);
    CHECK(boss.state() == AsylumDemonState::Defeated && cmd.victory && cmd.play_clip && cmd.clip_id == 2250);
    cmd = boss.update(in); CHECK(!cmd.victory && !boss.enterEncounter());
    boss.resetAfterPlayerDeath(); CHECK(boss.state() == AsylumDemonState::Defeated);
    boss.reset(false); CHECK(boss.enterEncounter());
    in = AsylumDemonInput(); in.dt = 0.1f; boss.update(in); in.clip_id = 9000;
    for (int i=0;i<25;i++) boss.update(in);
    CHECK(boss.state() == AsylumDemonState::Standby && boss.beginEntrance());
    in.clip_id = 9060; in.clip_finished = true; boss.update(in);
    in.player_alive = false; in.clip_id = 0; in.clip_finished = false;
    cmd = boss.update(in); CHECK(!cmd.enable_attacks && boss.state() == AsylumDemonState::Idle);
    boss.resetAfterPlayerDeath(); CHECK(boss.state() == AsylumDemonState::Idle && boss.hp() == 813.0f);
}

static void asylum_source_progression_basics() {
    ProgressionState state;
    state.newGame();
    CHECK(!state.has(kDungeonCellKey));
    CHECK(state.collectStartingKey(true) == ProgressionState::TreasureResult::Disabled);
    CHECK(state.collectStartingKey(false) == ProgressionState::TreasureResult::Collected);
    CHECK(state.has(kDungeonCellKey) && state.quantity(kDungeonCellKey) == 1);
    CHECK(state.flag(kStartingTreasureFlag));
    CHECK(state.collectStartingKey(false) == ProgressionState::TreasureResult::AlreadyCollected);
    CHECK(state.quantity(kDungeonCellKey) == 1);
    CHECK(!canOpenDoor(kStartingDoorEntity, ProgressionState()));
    CHECK(canOpenDoor(kStartingDoorEntity, state));
    CHECK(!canOpenDoor(1811106, state) && !canOpenDoor(1811110, state));
    CHECK(canOpenDoor(1811111, state)); // source event 11810111 opens the first-visit front gate
    CHECK(state.setFlag(11810112) && !canOpenDoor(1811111, state));
    CHECK(state.setFlag(11810112, false) && state.setFlag(61810105) && !canOpenDoor(1811111, state));
    CHECK(!canOpenDoor(1811100, ProgressionState())); // source constructor disables corridor door activation
    CHECK(!canOpenDoor(1811104, state) && canOpenDoor(999999, state));

    AsylumEncounterBoundary boundary;
    // Balcony region 1812350 participates in source battle notice/music events, but does not trigger
    // event 11810310's 9060 entrance. Only 1812996 is the opening boundary.
    CHECK(boundary.update(msbPointToRuntime(3.2f, 206.8f, -28.5f)) == 0);
    CHECK(boundary.update(msbPointToRuntime(3.1f, 197.0f, -23.0f)) == kAsylumGroundEncounterRegion);

    CHECK(state.setFlag(kAsylumCompletionFlag));
    CHECK(state.collectStartingKey(false) == ProgressionState::TreasureResult::AlreadyCollected);
    ProgressionState completed;
    completed.newGame();
    CHECK(completed.setFlag(kAsylumCompletionFlag));
    CHECK(completed.collectStartingKey(false) == ProgressionState::TreasureResult::Disabled);
    CHECK(asylumCharacterEnabledForVisit(1810101, false));
    CHECK(!asylumCharacterEnabledForVisit(1810101, true));
    CHECK(!asylumCharacterEnabledForVisit(1810201, false));
    CHECK(asylumCharacterEnabledForVisit(1810201, true));
    CHECK(asylumCharacterEnabledForVisit(1810960, false));
    CHECK(asylumCharacterEnabledForVisit(1810960, true));

    ProgressionState rewards;
    rewards.newGame();
    CHECK(rewards.setFlag(50000081)); // source event 11810300 routes the regular gift chain
    CHECK(rewards.setFlag(50001661));
    CHECK(rewards.awardLot(1080) == ProgressionState::LotResult::Awarded);
    CHECK(rewards.quantity(2012) == 1 && rewards.quantity(2011) == 0 && rewards.quantity(201) == 5);
    CHECK(rewards.estusCapacity() == 5);
    CHECK(canOpenDoor(1811106, rewards) && !canOpenDoor(1811110, rewards));
    CHECK(rewards.awardLot(1080) == ProgressionState::LotResult::AlreadyAwarded);
    CHECK(rewards.quantity(2012) == 1 && rewards.quantity(201) == 5);
    CHECK(rewards.consume(201, 3) && rewards.quantity(201) == 2);
    CHECK(!rewards.consume(201, 3));
    CHECK(BonfireController().interact(1811961, rewards) == BonfireController::Result::Rested);
    CHECK(rewards.quantity(201) == 5 && rewards.flag(11810984));
    CHECK(rewards.awardLot(1810000) == ProgressionState::LotResult::Awarded);
    CHECK(rewards.quantity(kDungeonCellKey) == 1 && rewards.flag(kStartingTreasureFlag));
    CHECK(rewards.awardLot(2660) == ProgressionState::LotResult::Awarded); // source flag skips unsupported hammer row
    CHECK(rewards.quantity(2011) == 1 && rewards.flag(50001660) && canOpenDoor(1811110, rewards));

    CharacterController healed;
    healed.setStart(Vec3(), 0, nullptr);
    CHECK(healed.damage(30.0f));
    CHECK(std::fabs(healed.heal(20.0f) - 20.0f) < 1e-5f && std::fabs(healed.health() - 90.0f) < 1e-5f);
    CHECK(std::fabs(healed.heal(50.0f) - 10.0f) < 1e-5f && std::fabs(healed.health() - 100.0f) < 1e-5f);
    CHECK(healed.heal(0.0f) == 0.0f && healed.heal(NAN) == 0.0f);
}

static void f2_east_route_side_action() {
    // Converted o8540_06 ObjAct and collision bounds, in runtime coordinates.
    const float box_min[3] = {-8.643666f, 208.4324f, 8.648347f};
    const float box_max[3] = {-7.165694f, 210.6598f, 8.698369f};
    const DoorAction source{7110, {-8.011f, 208.442f, 9.168f}, {0.0f, 0.0f, -1.0f}};
    DoorAction route;
    const Vec3 feet(-7.87f, 208.43f, 8.33f); // player position at the failed physical interaction
    CHECK(routeSideDoorAction(source, box_min, box_max, 0.6f, 60.0f,
                              feet, {0.2f, 0.0f, 0.98f}, &route));
    CHECK(route.player_anim == 7110 && std::fabs(route.stand.z - 8.178f) < 0.005f);
    CHECK(route.facing.z > 0.99f);
    CHECK(!routeSideDoorAction(source, box_min, box_max, 0.6f, 60.0f,
                               {-7.87f, 208.43f, 9.0f}, {0, 0, 1}, &route));
    CHECK(!routeSideDoorAction(source, box_min, box_max, 0.6f, 60.0f,
                               feet, {0, 0, -1}, &route));
    CHECK(!routeSideDoorAction(source, box_min, box_max, 0.6f, 60.0f,
                               {-7.87f, 208.43f, 7.0f}, {0, 0, 1}, &route));
    CHECK(!routeSideDoorAction(source, box_min, box_max, 0.6f, 60.0f,
                               {-7.87f, 205.0f, 8.33f}, {0, 0, 1}, &route));
    CHECK(!routeSideDoorAction(source, box_min, box_max, 0.6f, 60.0f,
                               feet, {NAN, 0, 1}, &route));
}

static void oscar_gift_and_corpse_flow() {
    {
        ProgressionState fresh;
        OscarController::initializeState(fresh);
        CHECK(fresh.flag(1060));
        const auto revision = fresh.revision();
        OscarController::initializeState(fresh);
        CHECK(fresh.revision() == revision);
        for (uint32_t flag = 1061; flag <= 1089; ++flag) {
            ProgressionState loaded;
            CHECK(loaded.setFlag(flag));
            const auto saved_revision = loaded.revision();
            OscarController::initializeState(loaded);
            CHECK(loaded.flag(flag) && !loaded.flag(1060) && loaded.revision() == saved_revision);
        }
    }
    ProgressionState state;
    state.newGame();
    CHECK(state.setFlag(1060));
    CHECK(state.setFlag(50000081) && state.setFlag(50001661)); // event 11810300 initial reward routing
    OscarController oscar;
    CHECK(oscar.interact(state).action == OscarAction::Dialogue && oscar.talkState() == 10);
    for (int i = 0; i < 6; ++i) oscar.advance(state, 6);
    CHECK(oscar.awaitingChoice() && state.flag(71810050));
    OscarResult accept = oscar.choose(state, 0);
    CHECK(accept.action == OscarAction::Accepted && oscar.talkState() == 21);
    CHECK(state.flag(71810051) && !state.flag(11810590) && state.quantity(201) == 0);
    OscarResult first_gift{};
    for (int i = 0; i < 9; ++i) first_gift = oscar.advance(state, 9);
    CHECK(first_gift.action == OscarAction::EstusGift && first_gift.reward == ProgressionState::LotResult::Awarded);
    CHECK(state.flag(11810590) && state.quantity(201) == 5 && oscar.talkState() == 14);
    OscarResult second_gift = oscar.advance(state, 1);
    CHECK(second_gift.action == OscarAction::KeyGift && second_gift.reward == ProgressionState::LotResult::Awarded);
    CHECK(state.flag(11810591) && state.quantity(2012) == 1 && state.quantity(2011) == 0 && state.quantity(201) == 5);
    for (int i = 0; i < 3; ++i) oscar.advance(state, 3);
    CHECK(!oscar.dialogueActive() && state.flag(71810053));
    const uint32_t estus_after_gifts = state.quantity(201);
    const uint32_t east_key_after_gifts = state.quantity(2012);
    CHECK(oscar.interact(state).talk_state == 25);
    for (int i = 0; i < 3; ++i) oscar.advance(state, 3);
    CHECK(state.quantity(201) == estus_after_gifts && state.quantity(2012) == east_key_after_gifts);

    // Reload after the normal accepted dialogue: both source flags and quantities survive, and a
    // repeat conversation must not duplicate Estus or the F2 East Key.
    AsylumSaveData oscar_save{};
    oscar_save.progression = state.snapshot();
    uint8_t oscar_bytes[AsylumSaveCodec::kMaxEncodedBytes]{};
    AsylumSaveData oscar_loaded{};
    const uint32_t oscar_size = AsylumSaveCodec::encode(oscar_save, oscar_bytes, sizeof(oscar_bytes));
    CHECK(oscar_size && AsylumSaveCodec::decode(oscar_bytes, oscar_size, &oscar_loaded));
    ProgressionState reloaded;
    CHECK(reloaded.restore(oscar_loaded.progression));
    CHECK(reloaded.flag(11810590) && reloaded.flag(11810591) && reloaded.quantity(201) == 5 &&
          reloaded.quantity(2012) == 1 && reloaded.quantity(2011) == 0);
    OscarController after_reload;
    CHECK(after_reload.interact(reloaded).talk_state == 25);
    for (int i = 0; i < 3; ++i) after_reload.advance(reloaded, 3);
    CHECK(reloaded.quantity(201) == 5 && reloaded.quantity(2012) == 1);
    CHECK(!oscar.updateScriptedDeath(state, false));
    CHECK(oscar.updateScriptedDeath(state, true)); // event 11810530: chosen branch + source region
    CHECK(state.flag(1073) && state.flag(11810530) && state.flag(11810520) && !state.flag(1060));
    CHECK(oscar.lootCorpse(state).reward == ProgressionState::LotResult::AlreadyAwarded);

    // If the player leaves Oscar's dialogue after the first source gift, event 11810530 may kill
    // him before state 14 is advanced. The source corpse lot 6020 must still provide the pending
    // F2 East Key, with no duplicate Estus and no premature Big Pilgrim's Key.
    ProgressionState interrupted;
    interrupted.newGame();
    CHECK(interrupted.setFlag(1060));
    CHECK(interrupted.setFlag(50000081) && interrupted.setFlag(50001661));
    OscarController interrupted_oscar;
    CHECK(interrupted_oscar.interact(interrupted).talk_state == 10);
    for (int i = 0; i < 6; ++i) interrupted_oscar.advance(interrupted, 6);
    CHECK(interrupted_oscar.choose(interrupted, 0).talk_state == 21);
    OscarResult interrupted_gift{};
    for (int i = 0; i < 9; ++i) interrupted_gift = interrupted_oscar.advance(interrupted, 9);
    CHECK(interrupted_gift.action == OscarAction::EstusGift && interrupted.quantity(201) == 5 &&
          interrupted.quantity(2012) == 0 && interrupted.flag(11810590) && !interrupted.flag(11810591));
    CHECK(interrupted_oscar.updateScriptedDeath(interrupted, true) && interrupted.flag(1073));
    CHECK(interrupted_oscar.lootCorpse(interrupted).reward == ProgressionState::LotResult::Awarded);
    CHECK(interrupted.quantity(201) == 5 && interrupted.quantity(2012) == 1 && interrupted.quantity(2011) == 0);
    CHECK(interrupted_oscar.lootCorpse(interrupted).reward == ProgressionState::LotResult::AlreadyAwarded);
    CHECK(interrupted.quantity(201) == 5 && interrupted.quantity(2012) == 1);

    ProgressionState refused;
    refused.newGame();
    refused.setFlag(1060); refused.setFlag(50000081); refused.setFlag(50001661);
    OscarController oscar_refused;
    CHECK(oscar_refused.interact(refused).action == OscarAction::Dialogue);
    for (int i = 0; i < 6; ++i) oscar_refused.advance(refused, 6);
    CHECK(oscar_refused.awaitingChoice());
    CHECK(oscar_refused.choose(refused, 1).action == OscarAction::Refused);
    CHECK(refused.flag(71810052) && refused.flag(11810592) && !refused.quantity(201));
    OscarResult refusal_end{};
    for (int i = 0; i < 6; ++i) refusal_end = oscar_refused.advance(refused, 6);
    CHECK(refusal_end.action == OscarAction::Refused && !oscar_refused.dialogueActive());
    CHECK(oscar_refused.interact(refused).action == OscarAction::Refused && oscar_refused.talkState() == 12);
    for (int i = 0; i < 3; ++i) oscar_refused.advance(refused, 3);
    CHECK(!oscar_refused.dialogueActive());
    CHECK(oscar_refused.updateScriptedDeath(refused, true));
    OscarResult corpse = oscar_refused.lootCorpse(refused);
    CHECK(corpse.action == OscarAction::Corpse && corpse.reward == ProgressionState::LotResult::Awarded);
    CHECK(refused.quantity(2012) == 1 && refused.quantity(201) == 5);
    CHECK(oscar_refused.lootCorpse(refused).reward == ProgressionState::LotResult::AlreadyAwarded);

    ProgressionState alternate;
    alternate.newGame();
    alternate.setFlag(1060); alternate.setFlag(50000081); alternate.setFlag(50001661);
    alternate.setFlag(705);  // source ESD selects state 29, then 27/30, without the Estus branch
    OscarController oscar_alternate;
    CHECK(oscar_alternate.interact(alternate).talk_state == 10);
    for (int i = 0; i < 6; ++i) oscar_alternate.advance(alternate, 6);
    CHECK(oscar_alternate.awaitingChoice());
    CHECK(oscar_alternate.choose(alternate, 0).talk_state == 29);
    OscarResult alternate_gift{};
    for (int i = 0; i < 8; ++i) alternate_gift = oscar_alternate.advance(alternate, 8);
    CHECK(alternate_gift.action == OscarAction::KeyGift && alternate_gift.reward == ProgressionState::LotResult::Awarded);
    CHECK(alternate.flag(11810591) && !alternate.flag(11810590) && alternate.quantity(201) == 5);
    CHECK(oscar_alternate.talkState() == 30);
}

static void oscar_dialogue_bank_validation() {
    auto u16 = [](std::vector<uint8_t>& b, uint16_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); };
    auto u32 = [](std::vector<uint8_t>& b, uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (i * 8)));
    };
    std::vector<uint8_t> payload;
    u16(payload, 10); u32(payload, 12000000); u32(payload, 12000000); u32(payload, 812000000);
    u16(payload, 5); payload.insert(payload.end(), {'H','e','l','l','o'});
    u16(payload, 10); u32(payload, 12000001); u32(payload, 12000001); u32(payload, 812000001);
    u16(payload, 3); payload.insert(payload.end(), {'N','o','w'});
    u16(payload, 20); u32(payload, 0); u32(payload, 10020040); u32(payload, 0);
    const char* prompt = "What is your decision?";
    const uint16_t prompt_len = uint16_t(std::strlen(prompt));
    u16(payload, prompt_len); payload.insert(payload.end(), prompt, prompt + prompt_len);
    uint32_t hash = 2166136261u;
    for (uint8_t v : payload) hash = (hash ^ v) * 16777619u;
    std::vector<uint8_t> bytes{'O','D','L','G'};
    u16(bytes, 1); u16(bytes, 3); u32(bytes, uint32_t(payload.size())); u32(bytes, hash);
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    OscarDialogueBank bank;
    CHECK(bank.load(bytes.data(), uint32_t(bytes.size())));
    CHECK(bank.valid() && bank.count() == 3 && bank.lineCount(10) == 2 && bank.lineCount(20) == 1);
    CHECK(bank.line(10, 0) && bank.line(10, 0)->message_id == 12000000 && !std::strcmp(bank.line(10, 0)->text, "Hello"));
    CHECK(bank.line(10, 1) && bank.line(10, 1)->voice_id == 812000001 && !std::strcmp(bank.line(10, 1)->text, "Now"));
    CHECK(bank.line(20, 0) && bank.line(20, 0)->message_id == 10020040 &&
          !std::strcmp(bank.line(20, 0)->text, "What is your decision?"));
    bytes.back() ^= 1;
    CHECK(!bank.load(bytes.data(), uint32_t(bytes.size())) && !bank.valid());
    CHECK(!bank.load(bytes.data(), 8));
}

#include "test_asylum_route.inc"

static void asylum_save_codec() {
    ProgressionState state;
    state.newGame();
    CHECK(state.add(kDungeonCellKey, 1));
    CHECK(state.add(201, 5));
    CHECK(state.setFlag(kStartingTreasureFlag));
    CHECK(state.setFlag(11810002));
    AsylumSaveData source{};
    source.progression = state.snapshot();
    source.checkpoint_valid = true;
    source.checkpoint_entity = 1812960;
    source.checkpoint_position = msbPointToRuntime(33.34f, 193.65f, 26.47f);
    source.checkpoint_yaw = msbYawToRuntime(90.0f);

    uint8_t encoded[AsylumSaveCodec::kMaxEncodedBytes]{};
    uint8_t repeated[AsylumSaveCodec::kMaxEncodedBytes]{};
    const uint32_t size = AsylumSaveCodec::encode(source, encoded, sizeof(encoded));
    CHECK(size > 12 && size <= sizeof(encoded));
    CHECK(AsylumSaveCodec::encode(source, repeated, sizeof(repeated)) == size);
    CHECK(std::memcmp(encoded, repeated, size) == 0);
    AsylumSaveData restored{};
    CHECK(AsylumSaveCodec::decode(encoded, size, &restored));
    ProgressionState loaded;
    CHECK(loaded.restore(restored.progression));
    CHECK(loaded.quantity(kDungeonCellKey) == 1 && loaded.quantity(201) == 5);
    CHECK(loaded.flag(kStartingTreasureFlag) && loaded.flag(11810002));
    CHECK(restored.checkpoint_valid && restored.checkpoint_entity == 1812960);
    CHECK(std::fabs(restored.checkpoint_position.x - source.checkpoint_position.x) < 1e-6f);
    CHECK(std::fabs(restored.checkpoint_position.z - source.checkpoint_position.z) < 1e-6f);
    CHECK(std::fabs(restored.checkpoint_yaw - source.checkpoint_yaw) < 1e-6f);

    char path[] = "/tmp/ds3ds-asylum-save-XXXXXX";
    const int temp_fd = mkstemp(path);
    CHECK(temp_fd >= 0);
    if (temp_fd >= 0) {
        close(temp_fd);
        std::remove(path);
        CHECK(AsylumSaveCodec::saveFile(path, source));
        AsylumSaveData from_file{};
        CHECK(AsylumSaveCodec::loadFile(path, &from_file));
        CHECK(from_file.progression.goods_count == source.progression.goods_count);
        CHECK(from_file.checkpoint_entity == source.checkpoint_entity);
        source.checkpoint_entity = 1812961;
        CHECK(AsylumSaveCodec::saveFile(path, source));
        CHECK(AsylumSaveCodec::loadFile(path, &from_file));
        CHECK(from_file.checkpoint_entity == 1812961);
        // If power is lost after the previous save is moved aside, load the valid backup.
        std::remove(path);
        CHECK(AsylumSaveCodec::loadFile(path, &from_file));
        CHECK(from_file.checkpoint_entity == 1812960);
        FILE* corrupt = std::fopen(path, "wb");
        CHECK(corrupt != nullptr);
        if (corrupt) {
            CHECK(std::fputc(0, corrupt) != EOF);
            CHECK(std::fclose(corrupt) == 0);
            CHECK(AsylumSaveCodec::loadFile(path, &from_file));
            CHECK(from_file.checkpoint_entity == 1812960);
            CHECK(!AsylumSaveCodec::saveFile(path, source)); // preserve the invalid primary for diagnosis
        }
        char backup[sizeof(path) + 4];
        std::snprintf(backup, sizeof(backup), "%s.bak", path);
        std::remove(path);
        std::remove(backup);
    }

    encoded[size - 1] ^= 0x40;
    CHECK(!AsylumSaveCodec::decode(encoded, size, &restored)); // checksum
    CHECK(!AsylumSaveCodec::decode(repeated, size - 1, &restored)); // truncation
    repeated[4] = uint8_t(AsylumSaveCodec::kVersion + 1);
    CHECK(!AsylumSaveCodec::decode(repeated, size, &restored)); // unsupported version
    source.checkpoint_position.y = std::numeric_limits<float>::quiet_NaN();
    CHECK(AsylumSaveCodec::encode(source, encoded, sizeof(encoded)) == 0);
    CHECK(AsylumSaveCodec::encode(source, encoded, 8) == 0);
}


// Envelope 15 / snapshot 16 save written by the code before the breakable-props fields
// (AsylumSaveCodec::encode of: souls 1234, humanity 3, map/recovery map 1001, checkpoint 1812960
// at (1.5, 2.5, -3.5) yaw 0.25, no flags, full HP). Frozen bytes: decode must keep working.
static const uint8_t kStoredV16Save[257] = {
    0x44, 0x53, 0x41, 0x53, 0x0f, 0x00, 0xf5, 0x00, 0x14, 0xb3, 0x36, 0xee, 0x01, 0xe0, 0xa9, 0x1b,
    0x00, 0x00, 0x00, 0xc0, 0x3f, 0x00, 0x00, 0x20, 0x40, 0x00, 0x00, 0x60, 0xc0, 0x00, 0x00, 0x80,
    0x3e, 0x50, 0x47, 0x52, 0x33, 0x10, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0xd0, 0x34, 0xb4,
    0x00, 0xd2, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0xf5, 0x79, 0x2b, 0x6d, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x84, 0x1e, 0x00, 0xe9, 0x03, 0x00, 0x00,
    0xe9, 0x03, 0x00, 0x00, 0x05, 0x00, 0x0e, 0x0a, 0x0a, 0x0b, 0x0b, 0x0a, 0x09, 0x0b, 0x02, 0xe9,
    0x03, 0x00, 0x00, 0xfa, 0x70, 0x0f, 0x00, 0x00, 0xe9, 0x03, 0x00, 0x00, 0xfc, 0x70, 0x0f, 0x00,
    0x00, 0x08, 0x01, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00,
    0x00, 0x05, 0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x00, 0x00, 0x00, 0x09, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x43, 0x68, 0x6f, 0x73,
    0x65, 0x6e, 0x20, 0x55, 0x6e, 0x64, 0x65, 0x61, 0x64, 0x00, 0x00, 0x00, 0x00, 0xb9, 0x0b, 0x00,
    0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0xbf, 0x00,
    0x00
};

static AsylumSaveData breakable_save_source() {
    ProgressionState state;state.newGame();
    AsylumSaveData d{};d.progression=state.snapshot();
    d.checkpoint_valid=true;d.checkpoint_entity=1812960;
    d.checkpoint_position=msbPointToRuntime(33.34f,193.65f,26.47f);d.checkpoint_yaw=msbYawToRuntime(90.0f);
    return d;
}

static bool bitIsSet(const uint8_t* bits,unsigned i){return (bits[i>>3]>>(i&7))&1;}

static void round_trip_v17() {
    ProgressionState state;state.newGame();
    uint32_t n=0;
    uint8_t* a=state.brokenBits(1001,0xA1B2C3D4u,&n);CHECK(a&&n==51);
    a[0]|=1;a[13>>3]|=uint8_t(1u<<(13&7));a[405>>3]|=uint8_t(1u<<(405&7));
    uint8_t* b=state.brokenBits(1801,0x11111111u,&n);CHECK(b&&n==11);b[80>>3]|=uint8_t(1u<<(80&7));
    uint8_t* c=state.brokenBits(1002,0x22222222u,&n);CHECK(c&&n==4);c[24>>3]|=uint8_t(1u<<(24&7));
    AsylumSaveData d=breakable_save_source();d.progression=state.snapshot();
    CHECK(d.progression.version==ProgressionState::Snapshot{}.version);
    uint8_t buf[AsylumSaveCodec::kMaxEncodedBytes]{};
    const uint32_t size=AsylumSaveCodec::encode(d,buf,sizeof(buf));
    CHECK(size>0&&buf[4]==AsylumSaveCodec::kVersion);
    AsylumSaveData r{};CHECK(AsylumSaveCodec::decode(buf,size,&r));
    CHECK(r.progression.version==ProgressionState::Snapshot{}.version);
    CHECK(r.progression.broken_hash[0]==0xA1B2C3D4u&&r.progression.broken_hash[1]==0x11111111u&&r.progression.broken_hash[2]==0x22222222u);
    ProgressionState loaded;CHECK(loaded.restore(r.progression));
    a=loaded.brokenBits(1001,0xA1B2C3D4u,&n);CHECK(a&&n==51);
    for(unsigned i=0;i<406;++i)CHECK(bitIsSet(a,i)==(i==0||i==13||i==405));
    b=loaded.brokenBits(1801,0x11111111u,&n);CHECK(b&&n==11);
    for(unsigned i=0;i<81;++i)CHECK(bitIsSet(b,i)==(i==80));
    c=loaded.brokenBits(1002,0x22222222u,&n);CHECK(c&&n==4);
    for(unsigned i=0;i<25;++i)CHECK(bitIsSet(c,i)==(i==24));
    CHECK(!loaded.brokenBits(1234,1,&n)&&!loaded.brokenBits(0,0,&n));
}

static void v16_save_loads_unbroken() {
    AsylumSaveData r{};
    CHECK(AsylumSaveCodec::decode(kStoredV16Save,sizeof(kStoredV16Save),&r));
    const auto& s=r.progression;
    CHECK(s.version==ProgressionState::Snapshot{}.version);
    for(uint32_t h:s.broken_hash)CHECK(h==0);
    for(uint8_t v:s.broken_m10_01)CHECK(v==0);
    for(uint8_t v:s.broken_m18_01)CHECK(v==0);
    for(uint8_t v:s.broken_m10_02)CHECK(v==0);
    CHECK(s.souls==1234&&s.humanity==3&&s.current_map==1001&&s.recovery_map==1001);
    CHECK(s.estus_capacity==0&&s.goods_count==0&&s.flags_count==0&&s.ammo==2000000);
    CHECK(!std::strcmp(s.character_name,"Chosen Undead")&&s.source_class==3001&&s.hair==0&&s.face==0);
    CHECK(r.checkpoint_valid&&r.checkpoint_entity==1812960);
    CHECK(r.checkpoint_position.x==1.5f&&r.checkpoint_position.y==2.5f&&r.checkpoint_position.z==-3.5f&&r.checkpoint_yaw==0.25f);
    CHECK(r.player_health==-1.f);
    // The first use of a v16 save stores the real table hash and keeps the (zero) bits.
    ProgressionState p;CHECK(p.restore(s)&&p.flag(11810000));uint32_t n=0;   // its one flag is a map script's: kept by id now
    const uint32_t before=p.revision();
    uint8_t* a=p.brokenBits(1001,0xCAFEF00Du,&n);CHECK(a&&n==51);
    for(unsigned i=0;i<n;++i)CHECK(a[i]==0);
    CHECK(p.snapshot().broken_hash[0]==0xCAFEF00Du&&p.revision()!=before);
    // Re-encoding the migrated save yields a current file that decodes to the same values.
    AsylumSaveData d=r;d.progression=p.snapshot();
    uint8_t buf[AsylumSaveCodec::kMaxEncodedBytes]{};
    const uint32_t size=AsylumSaveCodec::encode(d,buf,sizeof(buf));
    // +2 each: the envelope-17 spell tail (no spells), the envelope-18 count of script flag words; the flag in a word of its own (+4).
    // Then what the later ones always add:
    const uint32_t covenants=3+sizeof(ProgressionState::Snapshot::devotion),ailments=21*(ailment_source::kKinds-1)+1,ammo=4*(bow_source::kAmmoKinds-1),kills=2,worn=2;
    CHECK(size==sizeof(kStoredV16Save)+82+4+covenants+ailments+ammo+kills+worn);
    AsylumSaveData again{};CHECK(AsylumSaveCodec::decode(buf,size,&again));
    CHECK(again.progression.souls==1234&&again.progression.broken_hash[0]==0xCAFEF00Du);
}

static void stale_table_hash_drops_bitset() {
    ProgressionState p;p.newGame();uint32_t n=0;
    uint8_t* a=p.brokenBits(1001,0x1234u,&n);CHECK(a&&n==51);
    for(unsigned i=0;i<n;++i)a[i]=0xff;
    uint8_t* b=p.brokenBits(1801,0x5678u,&n);CHECK(b&&n==11);b[3]=0x80;
    a=p.brokenBits(1001,0x1234u,&n);CHECK(a[0]==0xff&&a[50]==0xff);              // same hash keeps bits
    const uint32_t before=p.revision();
    a=p.brokenBits(1001,0x9999u,&n);CHECK(a&&n==51);                                // reconverted table
    for(unsigned i=0;i<n;++i)CHECK(a[i]==0);
    CHECK(p.snapshot().broken_hash[0]==0x9999u&&p.revision()!=before);
    b=p.brokenBits(1801,0x5678u,&n);CHECK(b[3]==0x80);                              // other maps untouched
    // The replacement hash itself survives a save and a reload.
    AsylumSaveData d=breakable_save_source();d.progression=p.snapshot();
    uint8_t buf[AsylumSaveCodec::kMaxEncodedBytes]{};
    const uint32_t size=AsylumSaveCodec::encode(d,buf,sizeof(buf));AsylumSaveData r{};
    CHECK(size&&AsylumSaveCodec::decode(buf,size,&r)&&r.progression.broken_hash[0]==0x9999u);
}

static void max_size_fits() {
    AsylumSaveData d=breakable_save_source();auto& s=d.progression;
    for(auto& h:s.broken_hash)h=0xffffffffu;
    std::memset(s.broken_m10_01,0xff,sizeof(s.broken_m10_01));
    std::memset(s.broken_m18_01,0xff,sizeof(s.broken_m18_01));
    std::memset(s.broken_m10_02,0xff,sizeof(s.broken_m10_02));
    uint8_t buf[AsylumSaveCodec::kMaxEncodedBytes]{};
    const uint32_t base=AsylumSaveCodec::encode(d,buf,sizeof(buf));
    CHECK(base>0&&base<=AsylumSaveCodec::kMaxEncodedBytes);
    // Worst case of the variable-length parts (goods 8 B, flags 4 B, defeated 4 B, loot 28 B, worn items 7 B each),
    // on top of the measured fixed part with every broken bit set.
    const uint32_t worst=base+8u*ProgressionState::kMaxGoods+4u*ProgressionState::kMaxSavedFlags+
        4u*ProgressionState::kMaxDefeatedEnemies+28u*ProgressionState::kMaxSavedEnemyLoot+7u*ProgressionState::kMaxWorn;
    CHECK(worst<=AsylumSaveCodec::kMaxEncodedBytes);
    std::printf("save sizes: all-bits base %u, worst case %u of %u\n",base,worst,AsylumSaveCodec::kMaxEncodedBytes);
}

// Bell Gargoyle death lots (bell_gargoyle_source::kLots 53500000/01/02: 97 nothing / 3 item per row). The
// rows draw from the saved loot_rng with rollEnemyLoot's xorshift32 step; the seeds are found by search.
static uint32_t xorshiftStep(uint32_t x) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
static void bell_gargoyle_weighted_lots() {
    namespace gls = bell_gargoyle_source;
    using LR = ProgressionState::LotResult;
    const uint32_t keys[3] = {inventoryKey(ItemKind::Weapon, 1103000), inventoryKey(ItemKind::Weapon, 1478000),
                              inventoryKey(ItemKind::Protector, 630000)};
    // Expected outcome of one seed by the rule: each row draws once and wins when (x*100)>>32 >= 97.
    auto expected = [](uint32_t seed, bool won[3]) {
        uint32_t x = seed;
        for (unsigned i = 0; i < 3; ++i) { x = xorshiftStep(x); won[i] = uint32_t((uint64_t(x) * 100u) >> 32) >= 97u; }
        return x;
    };
    uint32_t award_seed = 0, none_seed = 0;
    for (uint32_t seed = 1; seed < 100000 && (!award_seed || !none_seed); ++seed) {
        bool won[3]; expected(seed, won);
        if (!award_seed && (won[0] || won[1] || won[2])) award_seed = seed;
        if (!none_seed && !won[0] && !won[1] && !won[2]) none_seed = seed;
    }
    CHECK(award_seed && none_seed);
    for (const uint32_t seed : {award_seed, none_seed}) {
        bool won[3]; const uint32_t after = expected(seed, won);
        ProgressionState p; p.newGame(seed);
        uint32_t item = 12345;
        const LR result = p.awardWeightedLot(gls::kDeathLot[0], &item);
        const bool any = won[0] || won[1] || won[2];
        uint32_t first = 0;
        for (unsigned i = 0; i < 3 && !first; ++i) if (won[i]) first = keys[i];
        std::printf("weighted lot seed=%lu won=%u%u%u result=%u item=%lu rng=%08lx\n", (unsigned long)seed, unsigned(won[0]),
                    unsigned(won[1]), unsigned(won[2]), unsigned(result), (unsigned long)item, (unsigned long)p.snapshot().loot_rng);
        CHECK(result == (any ? LR::Awarded : LR::AlreadyAwarded));
        CHECK(item == (any ? first : 0u));
        for (unsigned i = 0; i < 3; ++i) CHECK(p.quantity(keys[i]) == (won[i] ? 1u : 0u));
        // The RNG advances exactly once per row (three rows), whatever the outcome.
        CHECK(p.snapshot().loot_rng == after);
    }
    // Gargoyle 1's chain has two rows: two draws.
    {
        ProgressionState p; p.newGame(none_seed);
        uint32_t item = 0; p.awardWeightedLot(gls::kDeathLot[1], &item);
        CHECK(p.snapshot().loot_rng == xorshiftStep(xorshiftStep(none_seed)));
        CHECK(p.awardWeightedLot(12345678u, &item) == LR::UnknownLot && item == 0);
        CHECK(p.snapshot().loot_rng == xorshiftStep(xorshiftStep(none_seed)));
    }
    // Capacity: a full inventory with a winning seed adds nothing and keeps the RNG; a retry after space
    // redraws the same values and gives the same award.
    {
        ProgressionState p; p.newGame(award_seed);
        uint32_t filler = 0;
        for (uint32_t id = 9100000; id <= 9100000 + ProgressionState::kMaxGoods && p.add(id, 1); ++id) filler = id;
        CHECK(filler && !p.add(9200000, 1));
        const auto before = p.snapshot();
        uint32_t item = 777;
        CHECK(p.awardWeightedLot(gls::kDeathLot[0], &item) == LR::Capacity);
        const auto after = p.snapshot();
        CHECK(item == 0 && after.loot_rng == before.loot_rng && after.goods_count == before.goods_count);
        CHECK(!std::memcmp(after.goods, before.goods, sizeof(before.goods)) &&
              !std::memcmp(after.quantities, before.quantities, sizeof(before.quantities)));
        for (unsigned i = 0; i < 3; ++i) CHECK(p.quantity(keys[i]) == 0);
        // Space for every win: the retry gives the seed's outcome.
        bool won[3]; const uint32_t rng_after = expected(award_seed, won);
        for (unsigned i = 0; i < 3; ++i) if (won[i]) CHECK(p.consume(filler--, 1));
        CHECK(p.awardWeightedLot(gls::kDeathLot[0], &item) == LR::Awarded);
        for (unsigned i = 0; i < 3; ++i) CHECK(p.quantity(keys[i]) == (won[i] ? 1u : 0u));
        CHECK(p.snapshot().loot_rng == rng_after);
    }
    // The certain rows stay on awardLot: 9020 awards goods 501 and keeps no receipt; 53520000 is untouched.
    {
        ProgressionState p; p.newGame(none_seed);
        CHECK(p.awardLot(gls::kVictoryLot) == LR::Awarded && p.quantity(501) == 1);
        CHECK(p.snapshot().loot_rng == none_seed);
    }
}

#include "test_player_resources.inc"

#include "test_recovery_input.inc"
#include "test_route_resume.inc"
#include "test_boss_goals.inc"

#include "test_leveling.inc"

static void conditional_parry_cancel() {
    TestWorld world;world.floor();world.bind();
    for(float dt:{1.f/60,1.f/30,1.f/20,.1f}) {
        CharacterController player;player.setStart({},0,world.col());
        CharacterController::ActionClip clip;clip.clip_id=485100;clip.duration=2;clip.source_windows=true;
        clip.stamina_cost=15;clip.source_stamina=true;clip.success_attack_start=0;clip.success_attack_end=8.f/30;
        const float before=player.stamina();CHECK(player.startAction(clip,player.position(),player.yaw()));
        CHECK(player.stamina()==before-15);CHECK(!player.canTransition(CharacterController::ActionClip::Attack));
        CHECK(!player.markActionSuccess(233000));CHECK(player.markActionSuccess(485100));
        CHECK(player.canTransition(CharacterController::ActionClip::Attack));
        // The controller deliberately accepts at most one 60Hz tick per call.
        for(unsigned step=0;step<120 && player.stateTime()<.4f;++step)player.update({},0,dt,world.col());
        CHECK(player.stateTime()>=.4f);
        CHECK(!player.canTransition(CharacterController::ActionClip::Attack));CHECK(!player.invulnerable());
        CHECK(player.cancelAction(485100));CHECK(!player.markActionSuccess(485100));
        clip.success_attack_end=std::numeric_limits<float>::quiet_NaN();
        CHECK(!player.startAction(clip,player.position(),player.yaw()));
    }
}

// update() of a list of NPCs, with rest() for the quiet ones left out, against update() of all of them.
static void npc_attack_lists() {
    constexpr int kNpcs = 24;
    NpcAttackSettings settings;
    settings.attack_count = 3;
    for (int i = 0; i < 3; ++i) settings.attack_seconds[i] = 0.4f + 0.3f * float(i);
    static NpcAttackGroup all, listed;
    CHECK(all.init(kNpcs, settings) && listed.init(kNpcs, settings));
    uint32_t seed = 77;
    const auto rnd = [&](uint32_t m) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed % m; };
    NpcState state[kNpcs];
    int rested = 0, started = 0, different = 0;
    for (int frame = 0; frame < 4000; ++frame) {
        const Vec3 player(float(rnd(60)) * 0.1f, 0, float(rnd(60)) * 0.1f);
        const bool player_alive = frame % 700 < 600;
        const float dt = frame % 97 == 0 ? NAN : 1.0f / 30;
        NpcCommand a[kNpcs], b[kNpcs];
        NpcState some[kNpcs];
        int16_t who[kNpcs];
        int n = 0;
        for (int i = 0; i < kNpcs; ++i) {
            NpcState& s = state[i];
            if (rnd(20) == 0) s.feet = Vec3(float(rnd(80)) * 0.1f - 1, float(rnd(3)) * 0.4f, float(rnd(80)) * 0.1f - 1);
            if (rnd(30) == 0) s.alive = rnd(8) != 0;
            if (rnd(9) == 0) s.busy = rnd(2);
            if (rnd(9) == 0) { s.requested_attack = int(rnd(5)) - 1; s.source_attack_facing = rnd(2); s.attack_turn_remaining = float(rnd(10)) * 0.1f; s.attack_turn_tolerance = 0.3f; }
            if (rnd(9) == 0) { s.combo_continue = rnd(2); s.source_combo_window = rnd(2); s.source_recovery = rnd(2); }
            if (rnd(40) == 0) { s.own_target = rnd(4) == 0; s.target_alive = rnd(3) != 0; s.target = s.feet + Vec3(1, 0, 0); }
            if (rnd(50) == 0) { all.interrupt(i); listed.interrupt(i); }
            if (listed.phase(i) == NpcAttackPhase::Idle && s.alive && s.busy) { listed.rest(i, s.source_recovery, dt); ++rested; continue; }
            some[n] = s;
            who[n++] = int16_t(i);
        }
        all.update(state, player, player_alive, dt, a);
        listed.update(who, n, some, player, player_alive, dt, b);
        for (int k = 0; k < n; ++k) {
            const NpcCommand &x = a[who[k]], &y = b[k];
            different += x.start != y.start || x.admission != y.admission || !(x.yaw == y.yaw || (x.yaw != x.yaw && y.yaw != y.yaw));
            started += y.start >= 0;
            if (y.yaw == y.yaw) state[who[k]].yaw = y.yaw;
        }
        different += all.attackers() != listed.attackers();
        for (int i = 0; i < kNpcs; ++i) {
            different += all.phase(i) != listed.phase(i) || all.attack(i) != listed.attack(i) || all.phaseTime(i) != listed.phaseTime(i);
            if (all.phase(i) == NpcAttackPhase::Idle && state[i].alive && state[i].busy) different += a[i].start != -1;  // it had nothing to say
        }
    }
    CHECK(different == 0);
    CHECK(rested > 5000 && started > 200);
}

int main(int argc,char** argv) {
    leveling_regression();
    npc_attack_lists();
    recovery_input_scenario();
    route_resume_scenario();
    player_resources();
    for (int pass = 0; pass < 2; pass++) {  // legacy grid adapter, then the engine's public Collision API
        g_engine_api = pass == 1;
        int before = failures;
        movement(); capsule_and_stairs(); clock_and_stamina(); camera();
        stairs_flight(0.16f, 0.33f, 12); stairs_flight(0.17f, 0.20f, 3); stairs_flight(0.13f, 0.33f, 8);
        evades();conditional_parry_cancel();
        running_down();
        jumping();
        actions();
        attack_actions();
        guard_and_hits();
        combat_animation();
        npc_attacks();
        bodies();
        jump_animation();
        ladders();
        follow_camera();
        follow_camera_holds();
        camera_collision();
        lock_on();
        if(argc>1) real_map(argv[1]);
        if(argc>2) { real_ladders(argv[2]); real_asylum_floor(argv[2]); real_asylum_cp1_barrier(argv[2]); real_asylum_rubble(argv[2]); real_asylum_fog_stair(argv[2]); real_asylum_corridor_support(argv[2]); }
        if(argc>2) real_camera(argv[2]);
        if (failures != before) fprintf(stderr, "(failures above: %s)\n", g_engine_api ? "engine API" : "legacy grid");
    }
    trace_through_writer();
    asylum_demon_source_policy();
    asylum_boss_goals();
    asylum_demon_controller();
    parish_passage_ambush();
    asylum_source_progression_basics();
    f2_east_route_side_action();
    oscar_gift_and_corpse_flow();
    oscar_dialogue_bank_validation();
    asylum_save_codec();
    round_trip_v17();v16_save_loads_unbroken();stale_table_hash_drops_bitset();max_size_fits();
    asylum_route_end_to_end();
    bell_gargoyle_weighted_lots();
    printf("gameplay: %d checks, %d failures\n",checks,failures);
    return failures ? 1 : 0;
}
