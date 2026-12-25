// Volleys of enemies' bullets by their real rows: how many leave the muzzle, where to, whom they strike and how often, how
// they follow a target, and what happens when the pool is full or the fight ends in between. 30 frames a second.
#include "engine/combat/combat_world.h"
#include "engine/collision/collision_world.h"
#include "gameplay/combat/npc_projectiles.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
using namespace ds;
using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do {++checks;if(!(x)){++failures;std::printf("FAIL %s:%d: %s\n",__FILE__,__LINE__,#x);}}while(0)
namespace {
constexpr float kStep=1.f/30,kDegree=3.14159265359f/180;
// The records a converted map holds for them (encounters.dse), ascending.
const dsf::EncounterShot kShots[]={
    {27100,27100,27101,30,0,30,0,0,0,0,.5f,1,-45,.02f,.02f,0,.5f,0,1},
    {30900,30900,0,.5f,0,5,7,7,0,40,3,.2f,45,0,0,0,0,0,1},
    {32200,32200,0,.5f,0,5,7,7,0,40,3,.2f,45,0,0,0,0,0,1},
    {32300,32300,0,25,0,25,0,100,0,0,5,.45f,0,0,0,0,0,20,1},
    {32301,32300,0,25,0,25,0,100,0,0,5,.02f,20,0,0,0,0,5,1},
    {32302,32300,0,25,0,25,0,100,0,0,5,.02f,40,0,0,0,0,5,1},
    {32310,32310,0,8,0,8,0,100,0,0,5,.1f,10,0,0,0,0,60,1},
    {32320,32320,32321,15,0,15,0,100,0,0,5,.02f,0,.1f,6,.5f,1,5,1},
    {32700,32700,0,4,2,10,0,15,2,0,.67f,.7f,15,0,0,0,0,5,1},
    {33800,33800,0,2.2f,.5f,3.1f,2,6,0,4,1.1f,.2f,5,0,0,0,0,0,1},
    {34711,34711,34722,1,0,1,0,100,0,0,.2f,.1f,-2,1,1,0,4,90,0},
    {35209,35206,35205,12,5,100,0,100,5,0,1.2f,.5f,0,1.5f,1.5f,0,.5f,0,1},
    {35310,35310,35360,18,0,18,0,1000,0,0,5,1,20,3,3,0,.5f,15,1},
    {52804,52802,0,10,0,25,0,6,-50,0,.6f,1.5f,0,0,0,0,0,0,0},
    {52808,52801,52803,15,0,30,30,20,0,0,5,.1f,30,1.7f,3.6f,16.5f,30,0,1},
    {53901,53901,0,6,20,16,0,2,20,0,3,.6f,-20,0,0,0,0,80,0},
};
// A flat floor 200 m wide, one wall of a height of 20 m at z = -100, another of any height at z = -.7, 6 m long.
struct World {
    float vertices[10*3]={-100,0,-100, -100,0,100, 100,0,100, 100,0,-100, -100,20,-100, 100,20,-100, -3,0,-.7f, 3,0,-.7f, 3,0,-.7f, -3,0,-.7f};
    dsf::CollTriangle triangles[6]={{{0,1,2},0,0,1},{{0,2,3},0,0,1},{{0,3,5},0,0,0},{{0,5,4},0,0,0},{{6,7,8},0,0,0},{{6,8,9},0,0,0}};
    uint32_t indices[6]={0,1,2,3,4,5},offsets[2]={0,4};
    dsf::CollisionInfo info{};CollisionData data;CollisionWorld world;CollisionQuery query;
    CombatWorld combat;ProjectilePool pool;
    int boss=-1,player=-1;
    HitEvent hits[ProjectilePool::kHitBatchCapacity];
    explicit World(float bump=0) {
        info.grid_origin[0]=info.grid_origin[1]=-105;info.grid_cell=210;info.grid_nx=info.grid_nz=1;
        data.info=&info;data.vertices=vertices;data.vertex_count=10;data.triangles=triangles;data.triangle_count=bump>0?6:4;
        data.grid_indices=indices;data.grid_index_count=offsets[1]=data.triangle_count;vertices[8*3+1]=vertices[9*3+1]=bump;data.grid_offsets=offsets;
        CHECK(world.init(&data) && query.init(&world) && combat.init(8,ProjectilePool::kHitBatchCapacity));
        boss=combat.add({1,3,1},{0,0,0});player=combat.add({.35f,1.7f,0},{0,0,-90});
    }
    ~World(){pool.reset(combat);query.shutdown();world.shutdown();}
    unsigned fire(uint32_t bullet,Vec3 from,Vec3 to,int home=-1) {
        ProjectileSpec spec=npcProjectileSpec(bullet);
        if(home>=0)spec.home=home;
        return pool.spawn(combat,boss,from,npcProjectileAim(to-from,bullet,{0,0,-1}),spec);
    }
    // One frame: the homing ones see `feet`, the hits come back.
    unsigned frame(const Vec3* feet=nullptr) {
        if(feet)combat.setPosition(player,*feet);
        for(unsigned s=0;s<ProjectilePool::kCapacity;++s)if(pool.homingTarget(s)>=0) {
            const Vec3 chest=feet?*feet+Vec3(0,1.33f,0):Vec3();
            pool.homingPoint(s,feet?&chest:nullptr);
        }
        pool.update(combat,query,kStep);
        return pool.filterHits(hits,combat.takeHits(hits,ProjectilePool::kHitBatchCapacity));
    }
};
float yawOf(Vec3 d){return std::atan2(d.x,-d.z)/kDegree;}  // to the right of -z
float pitchOf(Vec3 d){return std::atan2(d.y,std::sqrt(d.x*d.x+d.z*d.z))/kDegree;}

// Angles and numbers of the real rows, whatever way the muzzle points.
void fans() {
    const auto& pool=ProjectilePool::volleyDirection;
    const auto expect=[&](uint32_t bullet,std::vector<float> yaws,float pitch) {
        const auto spec=npcProjectileSpec(bullet);
        CHECK(spec.count==yaws.size());
        for(unsigned i=0;i<yaws.size() && i<spec.count;++i) {
            const Vec3 d=pool({0,0,-1},spec,i);
            CHECK(std::fabs(yawOf(d)-yaws[i])<.02f && std::fabs(pitchOf(d)-pitch)<.02f && std::fabs(length(d)-1)<1e-5f);
            // The fan lies in the plane of the muzzle: turned with it, not about the world's up axis.
            const Vec3 forward=normalize(Vec3(.6f,-.5f,.62f)),right=normalize(cross(forward,Vec3(0,1,0))),up=cross(right,forward);
            const Vec3 t=pool(forward,spec,i);
            CHECK(length(t-(right*d.x+up*d.y-forward*d.z))<1e-5f);
        }
    };
    expect(32300,{-20,0,20},0);expect(32301,{-20,0,20},20);expect(32302,{-20,0,20},40);expect(32310,{-20,0,20},10);
    expect(30900,{-6,0,6},45);expect(32200,{-6,0,6},45);expect(33800,{0},5);expect(27100,{0},-45);
    // One above the other.
    for(unsigned i=0;i<6;++i)CHECK(std::fabs(pitchOf(pool({0,0,-1},npcProjectileSpec(53901),i))-(-20+10*float(i)))<.02f);
    CHECK(npcProjectileSpec(53901).count==6);
    // Straight up has no right-hand side; the volley still leaves.
    CHECK(length(pool({0,1,0},npcProjectileSpec(32300),0))>.99f);
    // One with a lock angle turns to its target, one without leaves along its muzzle; the pitch of the row comes on top.
    CHECK(length(npcProjectileAim({1,2,3},32301,{0,0,-1})-Vec3(1,2,3))==0 && length(npcProjectileAim({1,2,3},52804,{0,0,-1})-Vec3(0,0,-1))==0);
}
// The Moonlight Butterfly's fan: bullets 32300, 32301 and 32302 of one moment, and the next nine 0.4 s later.
void butterfly() {
    World w;const Vec3 muzzle(0,1.2f,0);const Vec3 at(0,0,-20);
    unsigned most=0,struck=0;std::vector<const ProjectilePool::Shot*> by;
    for(int f=0;f<200;++f) {
        if(f==0 || f==12)for(uint32_t b:{32300u,32301u,32302u})CHECK(w.fire(b,muzzle,at+Vec3(0,.9f,0),1)==3);
        const unsigned n=w.frame(&at);
        most=std::max(most,w.pool.activeCount());
        if(f==1) {
            // Three rows of three, as far from the muzzle as each other, spread by 20 degrees.
            float low=90,high=-90,left=90,right=-90;
            for(unsigned i=0;i<9;++i) {
                const Vec3 d=w.pool.shots()[i].position-muzzle;
                CHECK(std::fabs(length(d)-25*2*kStep)<.05f);
                low=std::min(low,pitchOf(d));high=std::max(high,pitchOf(d));left=std::min(left,yawOf(d));right=std::max(right,yawOf(d));
            }
            CHECK(std::fabs(low)<3 && std::fabs(high-40)<3 && std::fabs(left+20)<3 && std::fabs(right-20)<3);
        }
        for(unsigned i=0;i<n;++i) {
            const auto* shot=w.pool.shotOf(w.hits[i]);
            CHECK(shot && w.hits[i].target==w.player && shot->attack(ProjectilePool::phaseOf(w.hits[i]))==32300);
            ++struck;for(const auto* s:by)CHECK(s!=shot);
            by.push_back(shot);
        }
    }
    CHECK(most==18 && !w.pool.rejected() && w.pool.spawned()==18);
    CHECK(struck>=2 && struck<=6 && !w.pool.activeCount()); // both middle bolts, and those that homing turns in; each bolt once
    std::printf("butterfly: %u bolts in the air at once, %u strike a man who stands still\n",most,struck);
}
// Homing: a man who runs across is hit by the middle bolt of a fan that would miss him by two metres if it flew straight.
void homing() {
    for(const bool follows:{true,false}) {
        World w;unsigned struck=0;
        ProjectileSpec spec=npcProjectileSpec(32300);spec.home=1;
        if(!follows)spec.homing=0;
        CHECK(w.pool.spawn(w.combat,w.boss,{0,1.2f,0},{0,0,-1},spec)==3);
        for(int f=0;f<150;++f) {
            const Vec3 feet(3.5f*float(f)*kStep,0,-22);
            struck+=w.frame(&feet);
        }
        std::printf("a man who runs across, homing %d: %u hits\n",follows,struck);
        CHECK(struck==(follows?1u:0u));
    }
    // It turns by no more than its degrees a second.
    {
        World w;const Vec3 aside(30,0,0);
        ProjectileSpec spec=npcProjectileSpec(32300);spec.count=1;spec.yaw=0;spec.homing_offset=0;spec.home=1;
        CHECK(w.pool.spawn(w.combat,w.boss,{0,1.33f,0},{0,0,-1},spec)==1);
        for(int f=0;f<30;++f)w.frame(&aside);
        CHECK(std::fabs(yawOf(w.pool.shots()[0].direction)-20)<.8f); // 20 degrees a second for one second
    }
    // The hydra's bolt starts to turn after 5 m and gives up for good nearer than its stop range, wherever the man runs then.
    {
        World w;const auto spec0=npcProjectileSpec(35310);
        CHECK(spec0.homing==15 && spec0.homing_begin==5 && spec0.homing_stop>=15);
        ProjectileSpec spec=spec0;spec.pitch=0;spec.home=1;spec.homing_offset=0;
        CHECK(w.pool.spawn(w.combat,w.boss,{0,3,0},{0,0,-1},spec)==1);
        Vec3 feet(20,1.67f,-40);bool latched=false;Vec3 last;
        for(int f=0;f<80 && w.pool.activeCount();++f) {
            const auto& s=w.pool.shots()[0];const float flown=s.distance,near=length(feet+Vec3(0,1.33f,0)-s.position);
            w.frame(&feet);
            if(flown<=4.3f)CHECK(yawOf(s.direction)==0);
            if(latched)CHECK(length(s.direction-last)<1e-5f);
            else if(near<spec.homing_stop-1.3f){latched=true;last=s.direction;feet=Vec3(-60,1.67f,60);} // far away again
        }
        CHECK(latched && yawOf(last)>5);
    }
    // Each of a volley has its own place beside the target, no further than half of the row's range on each axis.
    {
        World w;const Vec3 at(0,0,-60);
        CHECK(w.fire(32300,{0,1.2f,0},at,1)==3 && w.fire(32300,{0,1.2f,0},at,1)==3);
        const auto* s=w.pool.shots();bool same=true;
        for(unsigned i=0;i<6;++i) {
            CHECK(std::fabs(s[i].aside.x)<=1 && std::fabs(s[i].aside.z)<=1 && s[i].aside.y==0);
            for(unsigned j=0;j<i;++j)same=same && length(s[i].aside-s[j].aside)<1e-4f;
        }
        CHECK(!same);
    }
}
// Bullet.isUseSharedHitList: three bullets with one list strike a target once, three with their own strike it three times.
void hitLists() {
    unsigned struck[2]={};
    for(const bool shared:{true,false}) {
        World w;const Vec3 feet(0,0,-2.2f);
        CHECK(npcProjectileSpec(shared?30900:32200).shared==shared);
        CHECK(w.fire(shared?30900:32200,{0,.6f,0},feet+Vec3(0,.9f,0))==3);
        for(int f=0;f<100;++f)struck[shared]+=w.frame(&feet);
        CHECK(!w.pool.activeCount() && w.pool.spawned()==3);
    }
    std::printf("three bullets of one row: %u hits with one list, %u without\n",struck[true],struck[false]);
    CHECK(struck[true]==1 && struck[false]==3);
}
// How the original moves a bullet (native 0x425980), worked out here on its own: gravity bends the velocity, whose length
// stays between minVellocity and maxVellocity.
Vec3 landing(const dsf::EncounterShot& b,float slowest,Vec3 at,Vec3 way) {
    double v[3]={way.x*b.speed,way.y*b.speed,way.z*b.speed},p[3]={at.x,at.y,at.z},flown=0;
    for(int f=0;f<600 && p[1]>b.radius;++f) {
        const bool far=flown>b.range;const double g=far?b.far_gravity:b.gravity,a=far?b.far_acceleration:b.acceleration;
        double n=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);
        for(int k=0;k<3;++k)v[k]+=v[k]/n*a/60;
        v[1]-=g/60;n=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);
        const double to=std::fmin(std::fmax(n,slowest),std::fmax(b.max_speed,slowest));
        for(int k=0;k<3;++k){v[k]*=to/n;p[k]+=v[k]/60;}
        flown+=to/60;
    }
    return Vec3(float(p[0]),float(p[1]),float(p[2]));
}
void flight() {
    for(const uint32_t bullet:{30900u,33800u}) {
        World w;const auto& row=*map_encounter::shot(bullet);const auto spec=npcProjectileSpec(bullet);
        const Vec3 muzzle(0,1,0);
        ProjectileSpec one=spec;one.count=1;one.yaw=0;one.lifetime=20;   // its life ends in the air: only where it goes
        CHECK(w.pool.spawn(w.combat,w.boss,muzzle,{0,0,-1},one)==1);
        dsf::EncounterShot free=row;
        const Vec3 want=landing(free,spec.minimum_speed,muzzle,ProjectilePool::volleyDirection({0,0,-1},one,0));
        Vec3 last;
        for(int f=0;f<300 && w.pool.activeCount();++f){last=w.pool.shots()[0].position;w.frame();}
        const Vec3 got=w.pool.shots()[0].position;
        CHECK(!w.pool.activeCount() && w.pool.worldHits()==1);
        CHECK(std::fabs(got.z-want.z)<.12f && std::fabs(got.x)<1e-3f);
        std::printf("bullet %u comes down %.2f m away, the original's arithmetic says %.2f\n",bullet,-got.z,-want.z);
        if(bullet==30900)CHECK(-got.z>4);                               // not at its own feet
    }
    CHECK(npcProjectileSpec(33800).speed<2.3f && npcProjectileSpec(33800).minimum_speed>4);
    // Bullet.accelTime: as fast as it left for .8 s, then 20 m/s faster every second up to its limit.
    World w;ProjectileSpec one=npcProjectileSpec(53901);one.count=1;one.pitch=0;one.homing=0;
    CHECK(w.pool.spawn(w.combat,w.boss,{0,5,0},{0,0,-1},one)==1);
    for(int f=1;f<=60;++f) {
        w.frame();
        const float t=float(f)*kStep,want=t<.8f?6:std::fmin(16.f,6+20*(t-.8f));
        CHECK(std::fabs(w.pool.shots()[0].speed-want)<.35f);
    }
}
// A carrier that harms nobody by itself passes a body on its way and strikes with its child where it ends.
void carrier() {
    World w;const Vec3 feet(0,0,-6);
    const auto spec=npcProjectileSpec(27100);                           // the golem's slam: a ring that runs along the ground
    CHECK(spec.own_attacks && spec.hit_bullet==27101 && spec.blast_attack==27100 && !spec.source_attack && spec.blast_max_radius>4 && spec.blast_max_radius<4.2f);
    CHECK(w.fire(27100,{0,1,0},{0,1,-1})==1);
    unsigned struck=0;
    for(int f=0;f<40;++f)struck+=w.frame(&feet);
    CHECK(!struck && !w.pool.activeCount());                            // 6 m away: out of its reach
    const Vec3 near(0,0,-4);
    CHECK(w.fire(27100,{0,1,0},{0,1,-1})==1);
    for(int f=0;f<40;++f)for(unsigned n=w.frame(&near),i=0;i<n;++i) {
        ++struck;CHECK(ProjectilePool::phaseOf(w.hits[i])==ProjectilePool::kBlast);
    }
    CHECK(struck==1);
}
// A bolt that strikes and bursts, each with a hit list of its own (isUseSharedHitList 0): the one it hits is burst upon too.
void burst() {
    World w;const Vec3 feet(0,0,-.5f);
    const auto spec=npcProjectileSpec(34711);
    CHECK(spec.own_attacks && spec.source_attack && spec.blast_attack && !spec.shared && !spec.penetrate);
    CHECK(w.fire(34711,{0,1,0},feet+Vec3(0,1,0))==1);
    unsigned struck[2]={};
    for(int f=0;f<15;++f)for(unsigned n=w.frame(&feet),i=0;i<n;++i)++struck[ProjectilePool::phaseOf(w.hits[i])==ProjectilePool::kBlast];
    CHECK(struck[0]==1 && struck[1]==1);
}
// A stream: a bullet leaves every interval while its muzzle is fed, all with one hit list; they fly on when it ends.
void stream() {
    World w;const Vec3 feet(0,0,-2),muzzle(0,1,0),aim(0,0,-1);
    const auto spec=npcProjectileSpec(32700);
    CHECK(spec.interval>0 && spec.shared && spec.count==1);
    CHECK(w.pool.spawn(w.combat,w.boss,muzzle,aim,spec)==1 && !w.pool.activeCount());
    CHECK(!w.pool.feed(w.boss,32701,muzzle,aim) && !w.pool.feed(w.player,32700,muzzle,aim));
    unsigned most=0,struck=0;float last=-1;
    for(int f=0;f<60;++f) {
        if(f<45)CHECK(w.pool.feed(w.boss,32700,muzzle,aim));
        const unsigned n=w.frame(&feet);
        most=std::max(most,w.pool.activeCount());
        for(unsigned i=0;i<n;++i) {
            if(last>=0)CHECK(float(f)*kStep-last>=spec.hit_record-1.5f*kStep); // many bullets, one contact per record time
            last=float(f)*kStep;++struck;
        }
        if(f==46)CHECK(w.pool.activeCount()>0 && !w.pool.feed(w.boss,32700,muzzle,aim));
    }
    const unsigned total=w.pool.spawned();
    CHECK(most>=3 && struck>=2 && !w.pool.activeCount());
    // 45 frames are 1.5 s; the emitter's timer runs out one frame of the original after its interval.
    CHECK(std::fabs(float(total)-1.5f/(spec.interval+1.f/60))<=1.5f);
    CHECK(!w.pool.rejected());
    // One that would have a bullet leave every .01 s takes no more than its share of the pool.
    const auto dense=npcProjectileSpec(35209);
    CHECK(dense.interval<.02f && w.pool.spawn(w.combat,w.boss,muzzle,aim,dense)==1);
    most=0;
    for(int f=0;f<90;++f){CHECK(w.pool.feed(w.boss,35209,muzzle,aim));w.frame();most=std::max(most,w.pool.activeCount());}
    CHECK(most<=ProjectilePool::kStreamShots+1 && most>=ProjectilePool::kStreamShots-4 && !w.pool.rejected());
}
// The pool's limit: a volley gets the places there are, a pool of lava makes way for what flies, nothing is lost for good.
void limits() {
    World w;
    ProjectileSpec dart=npcProjectileSpec(32300);dart.count=1;dart.homing=0;dart.lifetime=60;dart.speed=dart.max_speed=.01f;
    for(unsigned i=0;i+2<ProjectilePool::kCapacity;++i)CHECK(w.pool.spawn(w.combat,w.boss,{0,5,0},{0,0,-1},dart)==1);
    CHECK(w.fire(32300,{0,5,0},{0,5,-1})==2 && w.pool.rejected()==1 && w.pool.activeCount()==ProjectilePool::kCapacity);
    CHECK(w.fire(32300,{0,5,0},{0,5,-1})==0 && w.pool.rejected()==4);
    w.pool.reset(w.combat);
    CHECK(!w.pool.activeCount());
    ProjectileSpec lava=dart;lava.speed=lava.max_speed=20;lava.hit_bullet=52803;lava.source_attack=52800;lava.blast_attack=52802;
    lava.own_attacks=true;lava.blast_radius=1.7f;lava.blast_max_radius=3.6f;lava.blast_spread=16.5f;lava.blast_lifetime=30;
    // More pools than may lie at once: the oldest dries up.
    for(unsigned i=0;i<ProjectilePool::kLying+3;++i){CHECK(w.pool.spawn(w.combat,w.boss,{float(i),1,0},{0,-1,0},lava)==1);w.frame();w.frame();w.frame();}
    unsigned pools=0;float first=1e9f;
    for(unsigned i=0;i<ProjectilePool::kCapacity;++i)if(w.pool.shots()[i].pool()){++pools;first=std::min(first,w.pool.shots()[i].origin.x);}
    CHECK(pools==ProjectilePool::kLying && first==3);
    // With every other place taken the next bullet gets the one of the oldest pool.
    for(unsigned i=0;i+pools<ProjectilePool::kCapacity;++i)CHECK(w.pool.spawn(w.combat,w.boss,{0,5,0},{0,0,-1},dart)==1);
    const unsigned refused=w.pool.rejected();
    CHECK(w.pool.spawn(w.combat,w.boss,{0,5,0},{0,0,-1},dart)==1 && w.pool.rejected()==refused);
    first=1e9f;
    for(unsigned i=0;i<ProjectilePool::kCapacity;++i)if(w.pool.shots()[i].pool())first=std::min(first,w.pool.shots()[i].origin.x);
    CHECK(first==4);
}
// Lava on the ground (Bullet 52808 and its 52803, whose centre lies 10 cm above the floor) burns whoever stands in it,
// once: also over a bump of the ground, and whoever a wall hid from it at first when he comes round it. That one is looked
// for all the time, and the man beside the pool is still burnt only once.
void lava() {
    for(const float bump:{0.f,.3f,2.5f}) {
        World w(bump);
        CHECK(w.pool.spawn(w.combat,w.boss,{0,1,0},{0,-1,0},[]{auto s=npcProjectileSpec(52808);s.pitch=0;return s;}())==1);
        unsigned behind=0,beside=0,other=0;const int stands=w.combat.add({.35f,1.7f,0},{1.2f,0,.6f});
        const auto burnt=[&](const Vec3* feet) {
            unsigned n=w.frame(feet),mine=0;
            for(unsigned i=0;i<n;++i)(w.hits[i].target==stands?other:mine)++;
            return mine;
        };
        for(int f=0;f<10;++f)burnt(nullptr);
        CHECK(w.pool.activeCount()==1);
        for(unsigned i=0;i<ProjectilePool::kCapacity;++i)if(w.pool.shots()[i].active)CHECK(w.pool.shots()[i].pool() && w.pool.shots()[i].position.y<.15f);
        const Vec3 far(0,0,-1.5f),near(0,0,1.2f);
        for(int f=0;f<30;++f)behind+=burnt(&far);
        for(int f=0;f<30;++f)beside+=burnt(&near);
        CHECK(behind==(bump<1) && beside==(bump>1) && other==1);
    }
}
// A rest, a death or a map change between two volleys: nothing flies on and no hit list stays taken.
void cutShort() {
    World w;const Vec3 muzzle(0,1,0);
    for(int round=0;round<4;++round) {
        for(uint32_t b:{32300u,32301u,32302u,30900u})CHECK(w.fire(b,muzzle,{0,1,-20},1)==3);
        CHECK(w.pool.spawn(w.combat,w.boss,muzzle,{0,0,-1},npcProjectileSpec(32700))==1);
        for(int f=0;f<5;++f){w.pool.feed(w.boss,32700,muzzle,{0,0,-1});w.frame();}
        CHECK(w.pool.activeCount()>12);
        w.pool.reset(w.combat);
        CHECK(!w.pool.activeCount() && !w.pool.feed(w.boss,32700,muzzle,{0,0,-1}));
        const Vec3 feet(0,0,-3);
        for(int f=0;f<30;++f)CHECK(!w.frame(&feet));
    }
    int free[CombatWorld::kFreeSwings];
    for(int& s:free){s=w.combat.beginFreeSwing(w.boss);CHECK(s>=0);}
    for(int s:free)w.combat.endSwing(s);
    // The one who fired dies: its bolts vanish with it, as they always did here, and give their lists back.
    CHECK(w.fire(32300,muzzle,{0,1,-20})==3);w.frame();
    w.combat.setEnabled(w.boss,false);w.frame();CHECK(!w.pool.activeCount());
    w.combat.setEnabled(w.boss,true);
    for(int& s:free){s=w.combat.beginFreeSwing(w.boss);CHECK(s>=0);}
    CHECK(w.combat.beginFreeSwing(w.boss)<0);
    for(int s:free)w.combat.endSwing(s);
}
// Reading a clip: every bullet of a moment, each once however the frames fall, and a stream for as long as its event lasts.
void events() {
    const auto event=[](uint32_t type,float start,float end,int32_t dummy,int32_t judge) {
        dsf::TaeEvent e{};e.type=type;e.start=start;e.end=end;e.param_size=16;
        std::memcpy(e.params,&dummy,4);std::memcpy(e.params+8,&judge,4);return e;
    };
    dsf::TaeEvent list[]={event(2,.5f,.6f,10,100),event(1,.5f,.6f,10,100),event(2,.5f,.6f,10,101),event(2,.5f,.6f,10,102),
                          event(2,.7f,1.2f,11,103),event(2,.7f,.8f,10,104),event(2,.9f,1,99,100)};
    dsf::CharAttack attacks[4]{};const uint32_t bullets[]={32300,32301,32302,32700};
    for(unsigned i=0;i<4;++i){attacks[i].behavior_judge_id=100+i;attacks[i].ref_id=bullets[i];attacks[i].ref_type=dsf::kAttackRefBullet;}
    dsf::CharDummy dummies[]={{10,0,{0,0,0}},{uint16_t(10|dsf::kDummyAhead),0,{0,0,1}},{11,0,{0,0,0}}};
    dsf::CharAnim clip{};clip.id=3010;clip.duration=2;clip.event_count=sizeof(list)/sizeof(list[0]);
    CharacterData c{};c.anims=&clip;c.anim_count=1;c.events=list;c.event_count=clip.event_count;
    c.attacks=attacks;c.attack_count=4;c.dummies=dummies;c.dummy_count=3;
    for(const float at:{0.f,.013f,.031f}) {
        std::vector<uint32_t> out;unsigned fed=0;float from=-1;
        for(float now=at;now<2;now+=kStep) {
            NpcProjectileEvent e;bool flows=false;
            for(uint32_t cursor=0;nextNpcProjectile(c,0,from,now,&cursor,&e,&flows);) {
                if(flows){CHECK(e.bullet==32700 && now<1.2f);++fed;continue;}
                out.push_back(e.bullet);
                CHECK(e.dummy==(e.bullet==32700?2:0) && e.ahead==(e.bullet==32700?-1:1) && e.judge>=100 && e.judge<104);
            }
            from=now;
        }
        CHECK((out==std::vector<uint32_t>{32300,32301,32302,32700}));   // judge 104 and dummy 99 name nothing
        CHECK(fed>=14 && fed<=15);
    }
    NpcProjectileEvent e;bool flows;uint32_t cursor=0;
    CHECK(!nextNpcProjectile(c,-1,-1,2,&cursor,&e,&flows) && !nextNpcProjectile(c,1,-1,2,&cursor,&e,&flows));
}
}
int main() {
    map_encounter::Roster roster;roster.whole=true;roster.shots=kShots;roster.shot_count=sizeof(kShots)/sizeof(kShots[0]);
    map_encounter::g_active=&roster;
    fans();butterfly();homing();hitLists();flight();carrier();burst();stream();limits();lava();cutShort();events();
    map_encounter::g_active=nullptr;
    std::printf("volley_tests: %u checks, %u failures; one shot %zu bytes, the pool %zu\n",checks,failures,sizeof(ProjectilePool::Shot),sizeof(ProjectilePool));
    return failures?1:0;
}
