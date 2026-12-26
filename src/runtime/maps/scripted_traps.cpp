// What the event script of a map hurts with by itself (runtime/map_traps.h): dangerous objects, shots nobody fires, and
// objects that wait for a blow.
#include "scripted_map.h"
#include "platform_pose.h"
#include "gameplay/combat/npc_projectiles.h"
#include "gameplay/progression/map_encounters.h"
#include "runtime/actor_integration.h"
#include "runtime/map_session.h"
#include <algorithm>
#include <cmath>
#include <cstring>
namespace ds::runtime {
using namespace ds::app;
using namespace ds::gameplay;
namespace ev=gameplay::events;
using ev::Call;
namespace {
constexpr float kTrapReach=40;       // m from the player: a hazard further away touches nobody
constexpr float kFirstRenewal=1;     // s: native 0x4D0190 starts the renewal timer there whatever the interval is
constexpr float kRadians=0.01745329252f;
Vec3 at(const float* v) { return Vec3(v[0],v[1],v[2]); }
}

// Where a script finds a point of an object, or the object itself without one: the point goes with its bone, so the
// handle of the Archives' stairs (o7230) is on the other side once they have turned.
void ScriptedMap::objectPoint(uint32_t object,const dsf::EventDummy* d,Vec3* point,Vec3* direction) const {
    if(d)return posedPoint(object,*d,point,direction);
    const dsf::EventDummy origin{-1,{0,0,0},{0,0,1},-1};
    *point=dummyPoint(data_.objects[object],origin);*direction=dummyForward(data_.objects[object],origin);
}
// A point of an object where the pose of its bone has it now (native 0x222E30), and its direction. Points without such a
// bone, and those that ride a lift, are dummyPoint's.
void ScriptedMap::posedPoint(uint32_t object,const dsf::EventDummy& d,Vec3* point,Vec3* direction) const {
    const auto& row=data_.objects[object];
    *point=dummyPoint(row,d);*direction=dummyForward(row,d);
    const uint32_t index=uint32_t(&d-data_.dummies.begin());
    if(d.lift>=0 || index>=data_.riders.count || !data_.riders[index].bone[0])return;
    auto& A=s_.map->actors;const Object& o=objects_[object];
    const CharacterData* data=o.ch?A.world.modelData(A.world.model(o.ch)):nullptr;
    const AnimHandle h=o.ch?A.world.animation(o.ch):AnimHandle();
    const int clip=A.anim.valid(h)?A.anim.clip(h):-1;
    const int bone=data && clip>=0?findBone(*data,data_.riders[index].bone):-1;
    Mat34 rest,now;
    if(bone<0 || !boneModel(*data,nullptr,bone,&rest) || !boneModel(*data,clip,A.anim.time(h),bone,&now))return;
    const Vec3 local=turnedBack(rest,at(d.position)-Vec3(rest.m[0][3],rest.m[1][3],rest.m[2][3]));
    CharTransform t;t.position=at(row.position);std::memcpy(t.rotation,row.rotation,sizeof(t.rotation));
    const Mat34 world=transformMatrix(t);
    *point=applyMat34(world,applyMat34(now,local));
    *direction=ev::flatUnit(turned(world,turned(now,turnedBack(rest,at(d.forward)))));
}

// CreateHazard: (its name, a flag number; object; point; behaviour; whom; radius; life; seconds between two hits). With an
// interval it lasts until it is taken away, whatever its life (native 0x7CDF70, 0x4D0320).
void ScriptedMap::createHazard(const Call& c) {
    const uint32_t name=uint32_t(c.i32(0));
    endHazard(name);
    const int o=data_.object(c.i32(4));
    const auto* what=map_encounter::behavior(uint32_t(c.i32(12)));
    const auto* d=o<0?nullptr:data_.dummy(data_.objects[uint32_t(o)],c.i32(8));
    if(!d || !what || !what->attack || !(c.f32(20)>0))return;
    for(int i=0;i<MapTraps::kHazards;++i) {
        Hazard& z=hazards_[i];
        if(z.name)continue;
        z=Hazard();
        z.name=name;z.object=uint16_t(o);z.dummy=uint32_t(d-data_.dummies.begin());
        z.radius=c.f32(20);z.life=c.f32(24);z.interval=c.f32(28);z.wait=kFirstRenewal;
        s_.map->actors.traps.attack[i]=what->attack;
        return;
    }
    logOnce(name,"no room for a dangerous object");
}
void ScriptedMap::endHazard(uint32_t name) {
    auto& A=s_.map->actors;
    for(int i=0;i<MapTraps::kHazards;++i) {
        if(!name || hazards_[i].name!=name)continue;
        if(A.traps.swing[i]>=0)A.combat.endSwing(A.traps.swing[i]);
        A.traps.swing[i]=-1;A.traps.attack[i]=0;hazards_[i]=Hazard();
    }
}
void ScriptedMap::endHazards() {
    if(!s_.map)return;
    for(Hazard& z:hazards_)z=Hazard();
    for(int32_t& w:waiting_)w=0;
    s_.map->actors.traps.release(s_.map->actors.combat);
}
void ScriptedMap::updateHazards(float dt) {
    if(!(dt>0))return;
    auto& A=s_.map->actors;auto& t=A.traps;
    for(int i=0;i<MapTraps::kHazards;++i) {
        Hazard& z=hazards_[i];
        if(!z.name)continue;
        bool renew=t.swing[i]<0;
        if(z.interval>0) {
            if((z.wait-=dt)<=0){z.wait=z.interval;renew=true;}
        } else if(z.life<0){endHazard(z.name);continue;}
        else z.life-=dt;
        const Object& o=objects_[z.object];
        Vec3 now,ahead;
        posedPoint(z.object,data_.dummies[z.dummy],&now,&ahead);
        const Vec3 gap=now-s_.player->position();
        if(!o.present || o.destroyed || !(dot(gap,gap)<=kTrapReach*kTrapReach)){z.placed=false;continue;}
        if(renew) {
            if(t.swing[i]>=0)A.combat.endSwing(t.swing[i]);
            t.swing[i]=A.combat.beginFreeSwing(t.ownerFor(A.combat,true));
        }
        const Vec3 before=z.placed?z.at:now;
        const float way=length(now-before);
        z.at=now;z.placed=true;
        if(t.swing[i]>=0)
            A.combat.sweep(t.swing[i],before,before,now,now,z.radius,std::clamp(int(std::ceil(way/z.radius))+1,1,int(CombatWorld::kMaxSubsteps)));
    }
}

// ShootProjectile: (owner; source; point; behaviour; degrees about x, y and z). It has no target (native 0x488D60), so a
// bullet that homes flies as it left.
void ScriptedMap::shoot(const Call& c) {
    auto& A=s_.map->actors;
    const auto* what=map_encounter::behavior(uint32_t(c.i32(12)));
    if(!what || !what->bullet)return;
    Vec3 from,way;
    const int32_t source=c.i32(4);
    const int o=data_.object(source);
    if(o>=0) {
        const auto& row=data_.objects[uint32_t(o)];
        const auto* d=data_.dummy(row,c.i32(8));
        if(!d)return;
        posedPoint(uint32_t(o),*d,&from,&way);
    } else if(!characterPoint(source,c.i32(8),&from,&way))return;
    // The angles are the map's own, not the source's (0x488D60 takes nothing but the place from it); x is mirrored here.
    const float yaw=-float(c.i32(20))*kRadians,pitch=float(c.i32(16))*kRadians;
    const Vec3 aim(std::sin(yaw)*std::cos(pitch),-std::sin(pitch),std::cos(yaw)*std::cos(pitch));
    ProjectileSpec spec=npcProjectileSpec(what->bullet);
    spec.homing=0;
    const int owner=A.traps.ownerFor(A.combat,what->both!=0);
    const unsigned n=owner<0?0:A.projectiles.spawn(A.combat,owner,from,aim,spec);
    logf("event script: event=%lu shot bullet=%lu from=%ld spawned=%u at=(%.2f %.2f %.2f) way=(%.2f %.2f %.2f)",(unsigned long)c.event,
         (unsigned long)what->bullet,(long)source,n,from.x,from.y,from.z,aim.x,aim.y,aim.z);
}

// IfObjectDamaged. The first question about an object puts something to strike in its place.
bool ScriptedMap::struck(int32_t entity) {
    const int o=data_.object(entity);
    if(o<0 || trial_)return false;
    auto& A=s_.map->actors;auto& t=A.traps;
    int slot=-1;
    for(int i=0;i<MapTraps::kTargets;++i) {
        if(waiting_[i]==entity && A.combat.valid(t.target[i]))return t.struck>>i&1;
        if(slot<0 && (!waiting_[i] || !A.combat.valid(t.target[i])))slot=i;
    }
    if(slot<0)return false;
    const CharacterData* data=objects_[o].ch?A.world.modelData(A.world.model(objects_[o].ch)):nullptr;
    if(!data || !data->info)return false;
    const float *lo=data->info->aabb_min,*hi=data->info->aabb_max;
    const auto& row=data_.objects[uint32_t(o)];
    CharTransform place;place.position=at(row.position);std::memcpy(place.rotation,row.rotation,sizeof(place.rotation));
    Vec3 feet=applyMat34(transformMatrix(place),Vec3((lo[0]+hi[0])*.5f,lo[1],(lo[2]+hi[2])*.5f));
    CombatantDesc shape;
    shape.radius=std::clamp(std::fmin(hi[0]-lo[0],hi[2]-lo[2])*.5f,.1f,2.f);
    shape.height=std::fmax(hi[1]-lo[1],2*shape.radius);shape.team=1;
    feet.y+=(hi[1]-lo[1]-shape.height)*.5f;
    t.target[slot]=A.combat.add(shape,feet);
    waiting_[slot]=t.target[slot]<0?0:entity;
    return false;
}
} // namespace ds::runtime
