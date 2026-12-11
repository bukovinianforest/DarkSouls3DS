#pragma once
#include "line_action.h"
#include "object_barriers.h"
#include "player_collision_layers.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/character/action_windows.h"
#include "engine/collision/collision_query.h"

namespace ds::gameplay {
// A bounded adaptation of a full-span collision/gravity/body action to the
// supported grounded controller. It borrows the existing query; no new world,
// stamps, geometry mutation, per-frame allocation, or progression ownership.
class GroundedActionPassage {
public:
    enum class End : uint8_t { None, Finished, Interrupted, Recovered, PlacementChanged, BarrierRemoved, RecoveryFailed };
    bool bind(const LineActionSource& source,const ObjectBarriers& barriers,
              const CollisionWorld& world,const CollisionQuery& query,const PlayerCollisionLayers& layers) {
        clear();
        const int part=barriers.part(source.entity);
        if(!world.valid() || !query.valid() || part<0 || uint32_t(part)>=world.data()->part_count)return false;
        source_=&source;barriers_=&barriers;world_=&world;data_=world.data();layers_=&layers;query_=&query;part_=part;
        return view_.bind(&query) && view_.setTriangleFilter(accept,this);
    }
    void clear() {
        if(ownsAction())owner_->cancelAction(source_->clip);
        owner_=nullptr;source_=nullptr;barriers_=nullptr;world_=nullptr;data_=nullptr;layers_=nullptr;query_=nullptr;part_=-1;
        view_.bind(nullptr);
    }
    // Why the last begin() refused: the first failing preflight check and its root sample.
    enum class Refusal : uint8_t { None, Admission, Start, Samples, Ground, Support, Sweep, End };
    Refusal refusal() const { return refusal_; }
    int refusalSample() const { return refusal_sample_; }
    bool active() const { return owner_!=nullptr; }
    const LineActionSource* source() const { return source_; }
    bool bound() const {
        return source_ && barriers_ && world_ && world_->valid() && world_->data()==data_ && query_ && query_->valid() &&
            barriers_->part(source_->entity)==part_;
    }
    bool exempt() const {
        return bound() && ownsAction() && inWindow(source_->collision_start,source_->collision_end);
    }
    bool ignoresBodies() const {
        return exempt() && inWindow(source_->body_start,source_->body_end);
    }
    const WorldCollision& collision() const { return view_; }
    const Vec3& lastSafePosition() const { return safe_; }

    // Validate the actual loaded motion/TAE before both hint and commit. Only a
    // forward-root, full-span source action fits this intentionally narrow path.
    static bool supports(const LineActionSource& s,const CharacterData& data,unsigned animation,
                         const CharacterController::ActionClip& clip) {
        if(animation>=data.anim_count || !data.anims || !data.events || !data.root_motion || !data.root_samples ||
           data.anims[animation].id!=s.clip || clip.clip_id!=s.clip || !(clip.duration>0) ||
           !isFinite(clip.duration) || clip.count<2 || clip.count>clip.kMaxSamples || !clip.source_windows)return false;
        const auto& a=data.anims[animation];
        if(a.first_event>data.event_count || a.event_count>data.event_count-a.first_event)return false;
        const int flags[3]={19,27,39};
        const float starts[3]={s.collision_start,s.gravity_start,s.body_start};
        const float ends[3]={s.collision_end,s.gravity_end,s.body_end};
        for(unsigned k=0;k<3;++k) {
            unsigned count=0;
            if(starts[k]!=0 || ends[k]<clip.duration)return false;
            for(unsigned i=0;i<a.event_count;++i) {
                const auto& e=data.events[a.first_event+i];int32_t flag=-1;
                if(e.type!=0 || e.param_size<4)continue;
                std::memcpy(&flag,e.params,4);
                if(flag!=flags[k])continue;
                if(e.start!=starts[k] || e.end!=ends[k])return false;
                ++count;
            }
            if(count!=1)return false;
        }
        const auto& root=data.root_motion[animation];
        if(root.count<2 || root.first>data.root_sample_count || root.count>data.root_sample_count-root.first)return false;
        for(unsigned i=0;i<root.count;++i) {
            const auto& r=data.root_samples[root.first+i];
            if(r.t[0]!=0 || r.t[1]!=0 || r.yaw!=0 || !isFinite(r.t[2]))return false;
        }
        return true;
    }
    bool admits(const CharacterController& player,const CharacterController::ActionClip& clip,bool controls,
                const WorldCollision& ordinary) const {
        const auto state=player.state();
        return controls && !active() && bound() && world_->partEnabled(uint32_t(part_)) &&
            clip.clip_id==source_->clip && clip.duration>0 && player.health()>0 && player.grounded() && !player.recoiling() &&
            (state==CharacterState::Idle || state==CharacterState::Moving || state==CharacterState::Running) &&
            lineActionGeometry(*source_,player.position(),player.yaw()) &&
            outside(player.position(),player.settings()) && supported(player.position(),player.settings(),ordinary);
    }
    bool begin(CharacterController& player,const CharacterController::ActionClip& clip,bool controls,
               const WorldCollision& ordinary) {
        refusal_=Refusal::Admission;refusal_sample_=-1;
        if(!admits(player,clip,controls,ordinary))return false;
        const Vec3 delta=vec3(source_->face)-player.position();
        if(!(delta.x*delta.x+delta.z*delta.z>0))return false;
        const float yaw=std::atan2(-delta.x,-delta.z);
        // Bounded preflight, on the A edge only. Every existing root sample must
        // have real support, clearance from unrelated walls, and a clear end.
        if(!preflight(player,clip,yaw))return false;
        refusal_=Refusal::Start;
        if(!player.startAction(clip,player.position(),yaw))return false;
        refusal_=Refusal::None;
        owner_=&player;serial_=player.actionSerial();duration_=clip.duration;safe_=player.position();
        return true;
    }
    End synchronize(CharacterController& player,const WorldCollision& ordinary) {
        if(!active())return End::None;
        // setStart/map placement replaces the action identity. Never move or
        // cancel a newly placed actor using a previous passage's cached point.
        if(owner_!=&player || player.actionSerial()!=serial_) {owner_=nullptr;return End::PlacementChanged;}
        if(!bound()) {player.cancelAction(source_?source_->clip:0);owner_=nullptr;return End::RecoveryFailed;}
        if(!world_->partEnabled(uint32_t(part_))) {owner_=nullptr;return End::BarrierRemoved;}
        const Vec3 lead=Vec3(-std::sin(player.yaw()),0,-std::cos(player.yaw()))*player.settings().radius;
        const bool supported_now=player.grounded() && supportedMoving(player.position(),lead,player.settings(),view_,true);
        if(exempt() && supported_now) {
            if(outside(player.position(),player.settings()))safe_=player.position();
            return End::None;
        }
        const bool finished=player.health()>0 && player.state()!=CharacterState::Acting &&
            outside(player.position(),player.settings()) && supported_now;
        const bool recovery=!outside(player.position(),player.settings()) || !supported_now;
        if(ownsAction())player.cancelAction(source_->clip);
        owner_=nullptr;
        if(recovery)return player.recoverSupportedPosition(safe_,&ordinary)?End::Recovered:End::RecoveryFailed;
        return finished?End::Finished:End::Interrupted;
    }
private:
    bool ownsAction() const {
        return owner_ && source_ && owner_->actionSerial()==serial_ && owner_->actionClipId()==source_->clip;
    }
    bool inWindow(float start,float end) const {
        const float time=owner_->stateTime();
        return isFinite(time) && time>=start && time<end && time<duration_;
    }
    bool outside(const Vec3& feet,const MovementSettings& settings) const {
        const auto& p=data_->parts[part_];const float r=settings.radius;
        // The AABB is only a cheap rejection. A capsule standing against a
        // rotated wall may overlap that AABB while clear of the actual box.
        if(feet.x<p.aabb_min[0]-r || feet.x>p.aabb_max[0]+r ||
            feet.z<p.aabb_min[2]-r || feet.z>p.aabb_max[2]+r ||
            feet.y+settings.height<p.aabb_min[1] || feet.y>p.aabb_max[1])return true;
        CollisionFilter filter;filter.accept=acceptBarrier;filter.user=const_cast<GroundedActionPassage*>(this);
        return !query_->anyOverlapCapsule(feet+Vec3(0,r,0),feet+Vec3(0,settings.height-r,0),r,filter);
    }
    static bool supported(const Vec3& feet,const MovementSettings& settings,const WorldCollision& world,
                          const Vec3& lead=Vec3()) {
        SurfaceHit ground;
        if(!world.valid() || !world.groundSupport(feet+lead+Vec3(0,.04f,0),.08f,settings.radius,&ground) ||
           ground.normal.y<.65f || std::fabs(ground.point.y-feet.y)>.04f)return false;
        Vec3 checked=feet;world.resolveCapsule(&checked,settings.radius,settings.height);
        return length(checked-feet)<=.01f; // existing controller separation tolerance
    }
    // CharacterController::move keeps a grounded capsule on the higher walkable support under its
    // centre or its leading edge, and keeps a collision lift of at most one step while the capsule
    // slides off a walkable edge. A walk follows the same rule, so it crosses a walkable sill (m10_01
    // o1403 doorway: 0.27 m up, 0.21 m down). The centre alone stays the first test.
    static bool supportedMoving(const Vec3& feet,const Vec3& lead,const MovementSettings& settings,
                                const WorldCollision& world,bool lift) {
        if(supported(feet,settings,world) || supported(feet,settings,world,lead))return true;
        if(!lift)return false;
        SurfaceHit ground;
        if(!world.valid() || !world.groundSupport(feet+Vec3(0,.04f,0),settings.step_height+.08f,settings.radius,&ground) ||
           ground.normal.y<.65f || feet.y-ground.point.y>settings.step_height+.01f)return false;
        Vec3 checked=feet;world.resolveCapsule(&checked,settings.radius,settings.height);
        return length(checked-feet)<=.01f;
    }
    bool preflight(const CharacterController& player,const CharacterController::ActionClip& clip,float yaw) {
        refusal_=Refusal::Samples;
        if(clip.count<2 || clip.count>clip.kMaxSamples)return false;
        const auto& settings=player.settings();const Vec3 origin=player.position();
        const Vec3 forward(-std::sin(yaw),0,-std::cos(yaw));Vec3 previous=origin;
        const Vec3 lead=forward*settings.radius;
        CollisionFilter filter;filter.accept=accept;filter.user=const_cast<GroundedActionPassage*>(this);
        filter.non_walkable_only=true;
        bool crossing=false;
        for(int i=0;i<clip.count;++i) {
            refusal_sample_=i;refusal_=Refusal::Samples;
            if(!isFinite(clip.distance[i]))return false;
            Vec3 next=origin+forward*clip.distance[i];next.y=previous.y;
            // The controller's support rule: the higher walkable hit under the
            // capsule centre or its leading edge (CharacterController::move).
            const Vec3 above(0,settings.step_height+.04f,0);const float reach=2*settings.step_height+.08f;
            SurfaceHit ground,edge;
            const bool centre=view_.groundSupport(next+above,reach,settings.radius,&ground) && ground.normal.y>=.65f;
            const bool leading=view_.groundSupport(next+lead+above,reach,settings.radius,&edge) && edge.normal.y>=.65f;
            refusal_=Refusal::Ground;
            if(!centre && !leading) {
                // Past the wall the source walk may carry the capsule off the landing (m10_01
                // o1403 from the wall side of 1012998: 0.6 m onto the roof). The checked route
                // ends at the last supported sample; synchronize returns the walker there.
                if(crossing && outside(previous,settings))break;
                return false;
            }
            const float support_y=centre && (!leading || edge.point.y<=ground.point.y)?ground.point.y:edge.point.y;
            next.y=support_y;
            view_.resolveCapsule(&next,settings.radius,settings.height);
            // Walkable stair edges may correct XZ as well as height. Validate
            // the resolved support and swept clearance, not an arbitrary drift.
            // The one-step collision lift is the controller's step down: only where the
            // support chosen for this sample lies below the previous feet, never on a
            // level route or a rise.
            refusal_=Refusal::Support;
            const bool descending=support_y<previous.y-1e-3f;
            if(!supportedMoving(next,lead,settings,view_,descending))return false;
            // Stepping down, the resolved capsule rests on the edge it leaves and
            // grazes that edge's riser: there a 1 cm lifted capsule (inside the
            // support probes' 4 cm skin) must be clear instead.
            refusal_=Refusal::Sweep;
            const auto blocked=[&](float lift) {
                const Vec3 from=previous+Vec3(0,lift,0);
                return query_->sweepCapsule(from+Vec3(0,settings.radius,0),from+Vec3(0,settings.height-settings.radius,0),
                    settings.radius,next-previous,filter,nullptr);
            };
            if(blocked(0) && (!descending || blocked(.01f)))return false;
            if(!crossing && !outside(next,settings))crossing=true;
            previous=next;
        }
        refusal_=Refusal::End;refusal_sample_=-1;
        return outside(previous,settings);
    }
    static bool accept(uint32_t triangle,void* user) {
        const auto& self=*static_cast<const GroundedActionPassage*>(user);
        return self.data_ && triangle<self.data_->triangle_count && self.layers_->accepts(triangle) &&
            self.data_->triangles[triangle].part!=self.part_;
    }
    static bool acceptBarrier(uint32_t triangle,void* user) {
        const auto& self=*static_cast<const GroundedActionPassage*>(user);
        return self.data_ && triangle<self.data_->triangle_count && self.data_->triangles[triangle].part==self.part_;
    }
    const LineActionSource* source_=nullptr;
    const ObjectBarriers* barriers_=nullptr;
    const CollisionWorld* world_=nullptr;
    const CollisionData* data_=nullptr;
    const PlayerCollisionLayers* layers_=nullptr;
    const CollisionQuery* query_=nullptr;
    EngineWorldCollision view_{};
    CharacterController* owner_=nullptr;
    uint32_t serial_=0;
    int part_=-1;
    float duration_=0;
    Refusal refusal_=Refusal::None;
    int refusal_sample_=-1;
    Vec3 safe_{};
};
} // namespace ds::gameplay
